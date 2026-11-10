# Migration Plan: MSVC → xollvm (Release-only obfuscated toolchain)

**Audience:** This file is written for an autonomous coding agent to execute without a human present. Follow it top to bottom. **Do not skip the safety rules in Section 0.** If any step fails, STOP, write `MIGRATION-REPORT.md` explaining exactly what failed and why, and do not proceed further. Do not attempt to "fix forward" past a failed verification step — a silent miscompile in an obfuscated license/protocol binary is worse than a late build.

Debug configuration is untouched by this entire plan. Only a new `ReleaseXollvm` (or equivalently named) configuration is added, alongside the existing `Release`.

---

## 0. Hard safety rules (non-negotiable)

1. **Create a git branch before touching anything**: `git checkout -b feat/xollvm-release-toolchain`. Commit after every successful phase below so rollback is cheap.
2. **Never delete or modify the existing `Release` configuration.** It must keep building with MSVC exactly as before, as a fallback.
3. **Never sign or ship an obfuscated binary that has not passed the full existing test suite under the `ReleaseXollvm` toolchain.** If the test suite doesn't fully pass under this toolchain, stop and report — do not sign a partially-verified binary.
4. **Never hardcode or commit any license key, signing certificate password, or token** encountered while wiring up signing/integrity steps. If `make-release.ps1` needs a secret, read it from the existing secret source (env var / secure store) the project already uses — do not introduce a new one.
5. **Do not apply obfuscation to third-party code** (ENet, OpenSSL, Lua, GLFW, ImGui, WebView2 loader). Only project-owned source files get obfuscation flags/annotations.
6. **Do not disable `/guard:cf` (Control Flow Guard).** It is natively supported by clang-cl since Clang 10 — keep it in the `ReleaseXollvm` config exactly as it is in `Release`. (A prior internal report claimed clang doesn't support this — that claim is incorrect; verify by running `clang-cl --help | findstr guard` after install and confirm `/guard:cf` is listed.)
7. If at any point a step requires guessing a path, a project name, or a file's current content instead of reading it first — stop and inspect instead of guessing.

---

## 1. Inventory the actual repo before changing anything

Do not assume file names or structure from any prior report. Run and record:

```powershell
# List every project file and the solution
Get-ChildItem -Recurse -Filter *.vcxproj | Select-Object FullName
Get-ChildItem -Recurse -Filter *.sln
Get-ChildItem -Recurse -Filter Directory.Build.props

# Confirm current toolset/runtime per project
Select-String -Path **/*.vcxproj -Pattern "<PlatformToolset>|<RuntimeLibrary>|<ExceptionHandling>|<RuntimeTypeInfo>"
```

Record the actual list of `.vcxproj` files and which ones are:
- **project-owned, sensitive** (license/auth, HWID, integrity checks, protocol/packet parsing, Lua scripting, bot automation) → will be obfuscated
- **project-owned, UI/hot-path** (rendering, D3D11, ImGui glue) → stays plain
- **third-party / vendored** (ENet, OpenSSL, Lua, GLFW, ImGui, vcpkg-managed) → stays plain, never obfuscated

Write this classification to `MIGRATION-REPORT.md` under a "Project classification" section before touching any build file. If a file doesn't clearly fit one category, default it to **plain** (safer) and note it for human review rather than guessing.

---

## 2. Download and install xollvm (no manual confirmation needed)

```powershell
$ErrorActionPreference = "Stop"
$xollvmDir = "C:\xollvm"
New-Item -ItemType Directory -Force -Path $xollvmDir | Out-Null

# Get latest release metadata
$release = Invoke-RestMethod -Uri "https://api.github.com/repos/und3ath/xollvm/releases/latest"
$asset = $release.assets | Where-Object { $_.name -like "xollvm-windows-Release*.7z" }
if (-not $asset) { throw "No Windows release asset found for xollvm. Stop and report." }

Invoke-WebRequest -Uri $asset.browser_download_url -OutFile "$env:TEMP\xollvm.7z"

# Needs 7-Zip; install via winget if missing
if (-not (Get-Command 7z -ErrorAction SilentlyContinue)) {
    winget install --id 7zip.7zip -e --accept-source-agreements --accept-package-agreements
}
7z x "$env:TEMP\xollvm.7z" -o"$xollvmDir" -y

if (-not (Test-Path "$xollvmDir\bin\clang-cl.exe")) {
    throw "clang-cl.exe not found after extraction — extraction or release layout changed. Stop and report."
}

& "$xollvmDir\bin\clang-cl.exe" --version | Tee-Object -Variable clangVersion
& "$xollvmDir\bin\clang-cl.exe" --help | Select-String "guard" | Tee-Object -Variable guardSupport
if (-not $guardSupport) { throw "/guard:cf not found in clang-cl help output — verify CFG support before continuing." }
```

Record `$release.tag_name` (the exact version downloaded) in `MIGRATION-REPORT.md` for reproducibility.

## 3. Install the Visual Studio Clang tooling component (if not present)

```powershell
$vsInstaller = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vs_installer.exe"
$vsPath = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath

& $vsInstaller modify --installPath "$vsPath" `
    --add Microsoft.VisualStudio.Component.VC.Llvm.Clang `
    --add Microsoft.VisualStudio.Component.VC.Llvm.ClangToolset `
    --quiet --norestart --wait
```

If this requires a VS restart or elevation that the environment cannot grant unattended, stop and report rather than retrying indefinitely.

---

## 4. Add the `ReleaseXollvm` configuration

**Read each `.vcxproj` and the `.sln` fully before editing.** Do not template-generate blind diffs.

For **each project-owned `.vcxproj`** (both the "sensitive" and "UI/hot-path" groups from Step 1 — everything project-owned needs the new configuration to exist so the solution builds as a whole, even if a given project isn't obfuscated):

1. Duplicate the existing `Release|x64` `ProjectConfiguration` entry as `ReleaseXollvm|x64`.
2. In the duplicated `PropertyGroup` for `ReleaseXollvm|x64`:
   - `<PlatformToolset>LLVM</PlatformToolset>`
   - `<LLVMInstallDir>C:\xollvm</LLVMInstallDir>` (or the equivalent property your VS/LLVM extension version actually uses — confirm the exact property name by inspecting a project that already has the LLVM toolset applied via the IDE, or by checking the extension's documentation after install; do not guess blindly if the first attempt doesn't build)
   - `<OutDir>$(SolutionDir)build-vs\x64\ReleaseXollvm\</OutDir>`
   - `<IntDir>$(SolutionDir)build-vs\x64\ReleaseXollvm\$(ProjectName)\</IntDir>`
3. Carry over every existing Release compiler/linker setting (`/MT`, `/guard:cf`, `/W4`, include dirs, lib dirs, preprocessor defines) into the new config's `ItemDefinitionGroup` — do not drop settings silently.
4. **Remove `TreatWarningAsError` (or `/WX`) in the `ReleaseXollvm` config only.** clang-cl's warning set differs from MSVC's; leaving warnings-as-error on will likely break the build on warnings that are harmless under clang but didn't exist under MSVC. Leave `Release` untouched.
5. **Only for the "sensitive" project-owned `.vcxproj` files identified in Step 1**, add to Additional Options:
   ```
   /clang:-mllvm /clang:-enable-obfuscation /clang:-mllvm /clang:-obf-seed=1 /clang:-mllvm /clang:-obf-deterministic
   ```
   Do **not** add this to UI/hot-path or third-party projects.

In the `.sln`, add the `ReleaseXollvm|x64` mapping to `ProjectConfigurationPlatforms` for every project (mirroring how `Release|x64` is mapped), and add `ReleaseXollvm = ReleaseXollvm` under `SolutionConfigurationPlatforms`.

Commit after this step if the solution loads correctly (`msbuild -validate` or opening in VS headless check).

---

## 5. Annotate sensitive functions (obfuscated projects only)

Within the project-owned files classified as "sensitive" in Step 1, add function-level annotations. Do not blanket-annotate entire files — annotate the specific functions that are genuinely sensitive (license/HWID validation, key derivation, integrity hash computation, protocol packet parse/serialize, Lua sandboxing checks).

```cpp
// License / HWID / integrity — heaviest protection
[[clang::annotate("obf: vm(hardened=1,useAES=1,regEncrypt=1), strenc")]]
bool ValidateLicense(const std::string& key, const std::string& hwid) { ... }

// Protocol packet parsing — lighter, called often
[[clang::annotate("obf: mba(prob=60), bcf(prob=25), flattening(minBlocks=3)")]]
void ParsePacket(const uint8_t* data, size_t len) { ... }

// String-heavy sensitive code (endpoints, packet format strings) — just encrypt strings
[[clang::annotate("obf: strenc")]]
```

Full annotation grammar reference: `https://github.com/und3ath/xollvm` → `docs/USER.md` and `docs/obf_annotations.h`.

Do **not** apply `vm(...)` to anything called in a tight loop (per-packet ENet receive callback, per-frame UI code) — measure call frequency first if unsure, and default to the lighter `mba`/`bcf`/`substitution` set rather than `vm` when in doubt.

Commit after this step.

---

## 6. Build `ReleaseXollvm`

```powershell
msbuild YourSolution.sln /p:Configuration=ReleaseXollvm /p:Platform=x64 /m
```

(Replace `YourSolution.sln` with the actual filename found in Step 1.)

If the build fails:
- Capture the full MSBuild error log to `MIGRATION-REPORT.md`.
- Do not silently patch around errors by disabling warnings-as-errors further, removing `/guard:cf`, or switching `-fno-rtti`/`-fno-exceptions` — those are known-required-off per the earlier grounding (dynamic_cast and exceptions are used in the codebase).
- If the fix is non-obvious (link errors against third-party `/MT` libs, ABI mismatches), stop and report rather than guessing repeatedly.

---

## 7. Run the full existing test suite against the `ReleaseXollvm` build

Identify however the project currently runs its test suite (CTest, a custom script, individual test `.vcxproj` outputs) and run all of it against the binaries produced in `build-vs\x64\ReleaseXollvm\`, not the MSVC `Release` ones.

**All tests must pass.** If any test that passes under `Release` fails under `ReleaseXollvm`, treat this as a potential obfuscator-induced miscompile:
1. Identify which obfuscated function is implicated.
2. Try removing just that function's annotation and rebuilding — if the test passes, the specific pass/combination on that function is suspect (common culprits: `vm` combined with complex control flow, or `flattening` interacting badly with early returns).
3. Record the finding in `MIGRATION-REPORT.md` and leave that function un-obfuscated (or with a lighter annotation) rather than forcing it. A working unobfuscated license check beats a broken obfuscated one.
4. If more than a handful of functions are affected, stop entirely and report — this may indicate a systemic ABI/runtime issue, not a one-off pass bug.

---

## 8. Functional smoke check

Launch the built application from `ReleaseXollvm` output and confirm it starts, connects, and performs whatever the project's existing manual/automated smoke-check already does (if Sylphie/Zephyr has one). If there is no existing automated smoke check, do not invent destructive end-to-end testing against a live Growtopia server unattended — limit this to local/offline checks (app launches, license dialog renders, no immediate crash) and note in the report that full live-network verification still needs a human.

---

## 9. Signing and release packaging — order matters

1. Obfuscated build completes and passes Step 7 + 8.
2. Run whatever Authenticode signing step the project currently uses, against the `ReleaseXollvm` binary.
3. Recompute the integrity hash (`SecurityIntegrity`'s self-hash) against the **signed** binary — if the integrity check hashes the binary before signing, the shipped (signed) binary will fail self-verification at runtime. If the project's current `make-release.ps1` already does this correctly for the MSVC `Release` path, mirror the exact same order for `ReleaseXollvm`; do not assume.
4. Do not overwrite the existing MSVC `Release` artifacts. Output the `ReleaseXollvm` package to a distinctly named path/file so both can be compared before anyone decides to ship the obfuscated one as the default.

---

## 10. Final report

Write `MIGRATION-REPORT.md` with:
- xollvm version downloaded (tag) and clang-cl version string
- Project classification table from Step 1
- List of `.vcxproj`/`.sln` files modified
- List of annotated functions and the pass combination used on each
- Full build log status (pass/fail) for `ReleaseXollvm`
- Full test suite results, `Release` (MSVC) vs `ReleaseXollvm`, side by side
- Any function where obfuscation was removed/weakened due to a test failure, and why
- Binary size and (if measurable) startup-time delta between `Release` and `ReleaseXollvm`
- Explicit **GO / NO-GO** recommendation on shipping `ReleaseXollvm` as the distributed build, with the reasoning

Do not mark this migration "done" or "ready to ship" unless every box in Steps 6–9 is genuinely checked — not assumed, not partially run. If anything is incomplete, the report must say so plainly rather than implying success.
