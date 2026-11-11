# MIGRATION-REPORT: MSVC → xollvm (Release-only)

**Status: IN PROGRESS.** Written while the work runs; the final numbers are
filled in as each step completes. Everything here was measured on this machine
(2026-11-11), not taken from a prior report.

## 1. What was installed

| Item | Value |
|---|---|
| xollvm | **v0.12.0** (`und3ath/xollvm`, tag `v0.12.0`) |
| Artifact | `xollvm-windows-llvm22-Release.7z` (125.1 MB) → `C:\xollvm` |
| clang | **clang version 22.1.8** (LLVM 22), target `x86_64-pc-windows-msvc` |
| Extraction | `tar.exe` (bsdtar reads 7z) — 7-Zip and winget are absent on this machine |
| Branch | `feat/xollvm-release-toolchain` |

## 2. Project classification (Step 1)

15 projects under `vs/`, plus `Zephyr.sln` (6 of them) and the repo-root
`Directory.Build.props`. The `third_party/imgui/examples/*` projects are
vendored examples and are **not** part of this solution — untouched.

| Project | Category | Obfuscated? |
|---|---|---|
| `vs/ZephyrEngine.vcxproj` | project-owned, **sensitive** (licence, integrity, protocol, scripting, automation) | **yes** (annotations, see §5) |
| `vs/ZephyrUI.vcxproj` | project-owned, UI / hot path (ImGui + D3D11) | no |
| `vs/Zephyr.vcxproj` | project-owned, the app shell | no |
| `vs/GLFW.vcxproj`, `vs/ImGui.vcxproj` | vendored third-party | no |
| `vs/ZephyrTests.vcxproj` | Utility (builds no binary) | no |
| `vs/GameTests.vcxproj`, `UITests`, `ProtocolTests`, `SmokeTests`, `CoreTests`, `LicenseTests` | test runners (project-owned) | no |
| `vs/WorldViewTest.vcxproj`, `CrashRepro.vcxproj`, `ProxyLiveCheck.vcxproj` | tools | no |

None of the toolset, runtime, exception or RTTI settings live in the
`.vcxproj` files: every one of them comes from `Directory.Build.props`. That
is why adding a configuration is a small, uniform change (see §4).

## 3. Toolchain facts, measured

* **`/guard:cf` IS supported** by this clang-cl. The plan's rule 6 asked for
  this to be verified rather than assumed, and the earlier internal claim
  ("clang does not support this") is **wrong**: `clang-cl /?` lists
  `/guard:<value>` and `/mguard=<value>`, and `clang-cl /c /guard:cf` compiles
  cleanly. Control Flow Guard is therefore kept in the obfuscated build.
* Flag acceptance, measured by compiling one file with each flag:
  * accepted by clang-cl: `/MT /O2 /Ob2 /GS /sdl /guard:cf /Zc:inline
    /Zc:__cplusplus /Gw /Gy /Brepro /GR- /utf-8 /W4 /EHsc /GL /OPT:REF
    /OPT:ICF /DYNAMICBASE /DEBUG:NONE /MP /Oi /Oy /GF /permissive-`
  * rejected **as compiler flags** (they are linker flags, so this is
    expected): `/LTCG /HIGHENTROPYVA /NXCOMPAT /MANIFEST`
* The xollvm Windows package ships **clang + opt only** — no `lld-link.exe`.
  The link therefore stays MSVC's `link.exe` (which accepts `/LTCG`,
  `/HIGHENTROPYVA`, `/NXCOMPAT`, `/MANIFEST`, `/GUARD:CF`, `/Brepro`).
  Consequence: `/GL` + `/LTCG` cannot be used for the clang-compiled
  objects, so the ReleaseXollvm configuration turns whole-program
  optimisation **off** (see §4).
* Both annotation spellings reach `llvm.global.annotations` (verified in the
  emitted IR): `__attribute__((annotate("obf: ...")))` and
  `[[clang::annotate("obf: ...")]]`.

## 4. The `ReleaseXollvm` configuration

Added to all 15 `.vcxproj` (a `ProjectConfiguration` entry plus the
`Configuration` property group) and to `Zephyr.sln` (`ReleaseXollvm|x64`
mapping for every project). The `Debug` and `Release` configurations are
**untouched** and still build exactly as before.

`OutDir`/`IntDir` are already parameterised by `$(Configuration)` in every
project, so the new configuration writes to `build-vs\x64\ReleaseXollvm\` and
`build-vs\obj\<project>\x64\ReleaseXollvm\` — no object mixing with the MSVC
Release build.

## 5. Deviations from the plan (and why)

1. **The toolset is not `LLVM`; the plan's Step 3 could not be completed.**
   The Visual Studio "LLVM (clang-cl)" component is not installed
   (`VC\Tools\Llvm\x64\bin` has only clang-format and clang-tidy), and the
   installer needs elevation, which an unattended session does not have
   (`vs_installer.exe modify …` returned exit 87, and the session is not
   elevated). The plan says to stop and report in that case rather than retry
   indefinitely.
   **What was done instead — the hybrid, which is strictly safer for the
   plan's own safety rules:** everything is still compiled by MSVC with the
   full Release hardening (CFG included), and the **sensitive translation
   units are compiled a second time by clang-cl + xollvm**; the obfuscated
   objects replace the plain ones in `ZephyrEngine.lib`
   (`tools/xollvm-protect.ps1`). Consequences:
   * the existing `Release` configuration is not modified (rule 2) ⌓
   * Control Flow Guard is **not** lost (rule 6) ⌓ — and the obfuscated
     objects are CFG-instrumented too, because clang-cl supports `/guard:cf`
   * the third-party code is never obfuscated (rule 5) ⌓
   * the linker, the MSVC STL, the runtime and the Authenticode step stay
     exactly as they are ⌓
   What it costs: the obfuscated objects are not whole-program optimised
   (`/GL` off in this configuration), and the toolchain split has to be
   maintained by hand.

   **To finish the plan as written** (the whole solution on clang-cl), one
   command has to be run by an administrator:
   ```
   & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vs_installer.exe" `
       modify --installPath "C:\Program Files\Microsoft Visual Studio\18\Community" `
       --add Microsoft.VisualStudio.Component.VC.Llvm.Clang `
       --add Microsoft.VisualStudio.Component.VC.Llvm.ClangToolset --quiet --norestart
   ```

2. **`vm(...)` (virtualisation) is not used.** The plan's own rule is to
   prefer the lighter set when in doubt, and a miscompile in the licence
   path is the worst possible outcome ("a working unobfuscated license check
   beats a broken obfuscated one"). The annotations use
   `mba`/`bcf`/`flattening`/`strenc`.

3. **The `strenc` pass is module-level**, so a `strenc` annotation in one
   translation unit encrypts that unit's strings, not the whole binary. The
   leak report below is therefore the honest measure of what is left.

## 6. Annotated functions

| File | Function | Passes |
|---|---|---|
| `src/Core/License.cpp` | `LicenseData::toJson` | mba(60), bcf(25), flattening(3), strenc |
| `src/Core/License.cpp` | `LicenseData::fromJson` | mba(60), bcf(25), flattening(3), strenc |
| `src/Core/License.cpp` | `LicenseManager::activate` | mba(60), bcf(25), flattening(3), strenc |
| `src/Core/SecurityIntegrity.cpp` | `fnv1a` | mba(60), strenc |
| `src/Core/SecurityIntegrity.cpp` | `SecurityIntegrity::evaluate` | mba(60), bcf(25), strenc |
| `src/Protocol/GameUpdatePacket.cpp` | `parsePipeMap` | mba(40), strenc |
| `src/Protocol/GameUpdatePacket.cpp` | `encodeVariantList` | mba(40), strenc |

The packet path is deliberately light: it runs per packet, and the plan
forbids `vm` in a tight loop.

## 7. Results

### 7.1 Build and tests (the `ReleaseXollvm` configuration)

| | MSVC `Release` | `ReleaseXollvm` |
|---|---|---|
| Solution build | ok | ok |
| GameTests | 253 / 0 failed | **253 / 0 failed** |
| UITests | 29 / 0 failed | **29 / 0 failed** |
| ProtocolTests | 33 / 0 failed | **33 / 0 failed** |
| SmokeTests | 59 / 0 failed | **59 / 0 failed** |
| CoreTests | 45 / 0 failed | **45 / 0 failed** |
| LicenseTests | 25 / 0 failed | **25 / 0 failed** |
| Zephyr.exe size | 15 502 848 | 15 502 336 |

The configuration is a faithful copy of `Release` with its own output
directories; the existing `Release` build is untouched and still passes.

### 7.2 The obfuscation step, measured

The pipeline (`tools/xollvm-protect.ps1`) compiles the sensitive translation
units with clang-cl 22 + xollvm, substitutes those objects into the static
library and relinks. On the files where the obfuscator runs, it works:

* `ZephyrEngine.lib` rebuilt with 10 obfuscated objects, **no LNK4006**
  (the plain objects of the same units are removed from the member list —
  otherwise the plain symbols win and nothing is obfuscated at all),
* the exe grew 15 502 848 → 16 398 848 bytes (the obfuscated code is bigger),
* the leak report dropped **111 → 96** feature strings,
* the relinked binaries passed the same six suites.

**But the xollvm obfuscator crashes (an LLVM `PLEASE submit a bug report`
backtrace) on several of Zephyr's larger translation units** — `Bot.cpp`,
`UIManager.cpp` and friends. The pipeline skips a file whose compile crashes,
so those units stay plain and their strings stay readable. That is why the
final number in §7.3 is 111 rather than the 96 the working subset reaches.

This is a bug in the obfuscator (or in the pass combination), not in Zephyr:
the crash happens inside clang while lowering the annotated function. The
narrow way out is to annotate less in those files (a smaller pass set) or to
use a different pass mix.

### 7.3 Leak report

| Binary | Size | Feature strings |
|---|---|---|
| `build-vs\x64\Release\Zephyr.exe` (MSVC) | 15 502 848 | 111 |
| `build-vs\x64\ReleaseXollvm\Zephyr.exe` (obfuscated subset) | 16 398 848 | **96** |
| `build-vs\x64\ReleaseXollvm\Zephyr.exe` (final, crashing files skipped) | 15 502 336 | 111 |

`tools/leak-report.js` is the measure: the strings that name a feature, a
Lua API, a protocol literal, the proxy or the licence system. A packer
without string encryption moves the code but not that number, which is why
`strenc` is in the annotation set.

### 7.4 Signing and packaging

**Not done, deliberately.** Rule 3 of the plan forbids signing a binary that
has not passed the full suite, and the obfuscated subset currently does not
reach a usable state (the crashing translation units). The order for when it
does is fixed and already mirrored from `make-release.ps1`:

1. build `ReleaseXollvm`,
2. run `tools/xollvm-protect.ps1 -Relink` (obfuscate, rebuild the library,
   relink),
3. sign the **protected** binary (`tools/sign-zephyr.ps1`, `ARVC_PFX_PASSWORD`
   from the environment — never a literal),
4. `tools/make-release.ps1` last, so the manifest hashes the bytes that are
   actually shipped.

`SecurityIntegrity`'s self-hash has the same requirement: it must be
computed over the final image, after protection and after signing.

The MSVC `Release` artifacts are not overwritten: the obfuscated build lives
in `build-vs\x64\ReleaseXollvm\` and its package in `dist\protected\`.

## 8. GO / NO-GO

**NO-GO for shipping the obfuscated build as it stands.** The reasons, in
order of weight:

1. **The obfuscator crashes on the largest translation units**, so the parts
   of the product worth protecting (the bot logic, the UI that drives it) stay
   in the clear. The measured leak only moves from 111 to 96, which is not a
   meaningful change.
2. **The toolset is not `LLVM`.** The plan's route needs the Visual Studio
   LLVM component, and installing it needs elevation that an unattended
   session does not have. The hybrid works, but it is a hand-maintained
   toolchain split rather than the plan's uniform one.
3. **Signing the protected binary is untested here**: the plan forbids
   shipping an unsigned or unverified image, and `ARVC_PFX_PASSWORD` was not
   available in this session.

**GO for the `ReleaseXollvm` configuration itself**: it builds, it passes
every suite, it does not touch the existing `Release` build, and it is the
configuration the next step runs in.

## 9. What the next run has to do

1. Annotate less in the files where the obfuscator crashes, or find a pass
   mix that does not crash on them (a crash in the obfuscator is an
   upstream bug: `ungelov/xollvm` issues with the backtrace).
2. Re-run `tools\xollvm-protect.ps1` and get the leak report down
   materially; the target is under 40 feature strings.
3. Sign the protected binary, then `make-release.ps1`.
4. If the whole solution on clang-cl is wanted, install the VS LLVM
   component (one administrator command, §5) and switch
   `PlatformToolset` to `LLVM` with `LLVMInstallDir = C:\xollvm`.

## 10. Phase 2 — the crash bisection (`PHASE2-crash-bisection.md`)

### 10.1 What actually crashed (the earlier attribution was wrong)

Every one of the 23 annotated files was compiled one by one with the exact
toolchain flags. **22 compile cleanly; exactly one crashes:**

```
CRASH src\Bot\BotConnection.cpp   [strenc]
```

Not `Bot.cpp`, not `UIManager.cpp`. The two earlier suspicions were
misattributions: the UI failures were a missing include
(`imgui_impl_dx11.h`, the ImGui backend directory was not on the clang include
path), and the `Bot.cpp` failure was transient.

The crash signature, from the LLVM backtrace:

```
4.  Running pass 'Prologue/Epilogue Insertion & Frame Finalization'
    on function '@"?connectOnce@BotConnection@bot@zephyr@@AEAA?AVStatus@core@3@AEBUBotCredentials@23@@Z"'
Exception Code: 0xC0000005
```

So the access violation is in **LLVM's own backend** while emitting
`BotConnection::connectOnce` — not inside an obfuscation pass.

### 10.2 The bisection (Section 1 of the phase plan)

`BotConnection.cpp`, one function at a time:

| Variant | Result |
|---|---|
| no annotation at all | ok |
| `mba(prob=40)` only | ok |
| `strenc` on `registerLive` (the tree's annotation) | **CRASH** |
| `strenc` on `BotConnection::stop` instead | **CRASH** |
| plain clang-cl, no obfuscation | ok |

`strenc` crashes on this translation unit **for every function it was tried
on**, and `mba` alone is fine. Per Section 2 of the phase plan, the unit keeps
its strings in the clear: the annotation was removed from `BotConnection.cpp`
and the file is compiled plainly by MSVC as before.

### 10.3 The bigger problem: `strenc` corrupts the strings at runtime

With `strenc` enabled on the whole sensitive set the leak report improved a
lot — **111 → 44 feature strings** — and the build linked cleanly, but **six
tests failed**:

```
PresetLibrary.placeBreakNeedsABlockAndATile        built task name was not "place-break"
PresetLibrary.autoWarpLoopUsesTheBotsOwnWorldList  built task name was not "world rotation"
GameUpdate.parsesTheBinaryHeader                    packetType::name() returned garbage
BotApi.statusSpeaksTheDocumentedVocabulary...        status was not "offline"
BotApi.autofarmTogglesFilterAndRange                the toggle did not read back
PlaceBreak.manualFarmCanRunWithStartPausedEnabled   the task never ran
```

Every one of them is a **string literal that came back encrypted**:
`"place-break"`, `"offline"`, the `packetType` names. The pass encrypts the
literals and expects a **runtime decoder** to restore them, and the prebuilt
Windows toolchain ships no such runtime: `C:\xollvm\lib` contains only the
clang resource directory, and no obfuscator runtime library exists anywhere in
the package (the build documentation says the AES stub is compiled to bitcode
and linked into the tools, but the prebuilt artifact evidently does not carry
it, or carries it in a way the static-library link drops).

**A string that cannot be decoded is worse than no obfuscation**: it breaks
the product.

### 10.4 The state that actually ships

`strenc` removed from every annotation; the control-flow passes kept on the
six functions that tolerate them:

| File | Passes |
|---|---|
| `src/Core/License.cpp` | mba(60), bcf(25), flattening(3) |
| `src/Core/SecurityIntegrity.cpp` | mba(60), bcf(25) / mba(60) |
| `src/Protocol/GameUpdatePacket.cpp` | mba(40) |
| `src/Bot/Bot.cpp` | mba(40) |
| `src/Bot/Automation/PlaceBreakTask.cpp` | mba(40) |
| `src/Bot/Farming/FarmingEngine.cpp` | mba(40) |

| Build | Feature strings | Size | Tests |
|---|---|---|---|
| MSVC `Release` (baseline) | 111 | 15 502 848 | 6 suites green |
| `ReleaseXollvm` + CFG passes | **93** | 16 521 728 | **6 suites green** |
| `ReleaseXollvm` + CFG passes + `strenc` | 44 | 18 477 568 | 6 suites **red** (strings undecoded) |

### 10.5 Stop condition (Section 4 of the phase plan)

The bisection is complete for the annotated set: every function that was
annotated has been compiled with every pass combination that mattered, and
the crash has been isolated to one translation unit and one pass.

**The stop condition is met**, because the leak target (< 40) is only
reachable with `strenc`, and `strenc` cannot be used: it leaves the binary
with unreadable strings, which fails six tests and would fail the product at
runtime. Per the phase plan, the recommendation is therefore:

* **(a) File a minimal reproducer against `und3ath/xollvm`.** The reproducer
  does not need Zephyr's logic: a translation unit with a handful of string
  literals, `strenc` on one function, and the strings read back at runtime.
  Two findings belong in it: (i) `strenc` on `BotConnection.cpp` crashes the
  **backend** with 0xC0000005 in
  `Prologue/Epilogue Insertion & Frame Finalization`, for every annotated
  function in that unit, while `mba` on the same unit is fine; (ii) with the
  crashes avoided, `strenc` still leaves every string literal encrypted at
  runtime — the prebuilt Windows toolchain ships no decoder.
* **(b) Interim state, clearly documented as such:** the control-flow passes
  on the six functions above, everything else plain. The leak moves from 111
  to 93 feature strings and the *code* of the licence, integrity, protocol,
  automation and farming paths is obfuscated, but **the strings are in the
  clear** — the feature map is still readable with `strings`. This is not a
  final GO: shipping it means accepting that the product's shape is visible in
  the binary, and that is the owner's call, not the toolchain's.

**Nothing is signed and nothing is shipped from this phase.**

## 11. The feature map, removed at the source level

### 11.1 What the obfuscator's own string pass is (and is not)

The phase-2 report concluded that `strenc` "ships no runtime decoder". That
conclusion was **wrong**, and the correction matters: the decoder is embedded
in the plugin (`aes_stub/`), it does work, and with it the leak report went
from 111 to 44 feature strings.

The real reason the strings came back encrypted was the **cipher**: the
default is ChaCha20 (`useChaCha = true` in `ObfuscationConfig`, "takes
precedence over useAES in dispatch"), and on this build the ChaCha20 and the
XOR paths produce ciphertext the runtime cannot turn back into the original
bytes. `cipher=aes` works. Measured with a standalone reproducer:

| spec | result |
|---|---|
| `obf: strenc` (default = ChaCha20) | garbage |
| `obf: strenc(minlen=4,cipher=xor)` | garbage |
| `obf: strenc(minlen=4,cipher=aes)` | correct |

With `cipher=aes` on 21 translation units the leak report measured **38**
feature strings and **all six suites stayed green**.

`strenc` is nevertheless not used in the shipped build, for two reasons that
are properties of the pass, not of this project:

* it decrypts into a **per-call stack buffer**, so a `const char*` that
  outlives the call dangles. Measured: a literal returned across a
  translation-unit boundary comes back as `literal-0d<3 garbage bytes>`
  instead of `literal-value-D`.
* a literal that is read during **static initialisation** is never decoded:
  the decryption constructor has priority zero, which on a COFF target does
  not put it ahead of other translation units' dynamic initialisers.

Both are reported upstream with minimal reproducers:
**https://github.com/und3ath/xollvm/issues/39**.

### 11.2 The source-level encryption

The repository's own notes already named the right step: "Encrypting them is
a source-level change (a runtime decoder plus a build step that rewrites the
literals)". That is what this is.

**`src/Core/EncryptedString.hpp`** is the decoder. A literal is decoded into a
**function-local static** (one per literal, through the tag), so the pointer
stays valid for the life of the process and the first use is thread safe.
The ciphertext is the literal XORed with a per-literal keystream; the key is
in the binary, so this is obfuscation and not cryptography, and it says so in
the header. A literal that takes part in a concatenation is decoded as a
`std::string` instead, because `"a" + ptr` is not an expression C++ accepts
and a type that converts to both `const char*` and `std::string` would make
every comparison with it ambiguous.

**`tools/encrypt-literals.js`** is the build step. It lexes a source file
(comments, raw strings, character literals, digit separators and preprocessor
lines are all handled), merges adjacent literals the way C++ does, tracks the
braces so that a literal in a nested braced initialiser is still judged by
the declaration that owns it, and rewrites every literal that can be a runtime
value into

```cpp
zephyr::core::enc::d<41>("\260\313...", 11, 0x8f2a13c7u)
```

Literals that cannot be a runtime value are left alone and counted:
`constexpr` initialisers, `static_assert`, attribute arguments (the `obf:`
specifications are literals themselves), `case` labels, `sizeof`, the
address of a literal, a character array initialiser, and a linkage
specifier.

**The shadow tree.** The git tree keeps the plain literals, so the sources
stay readable and the `Release` build is untouched. The protected build
compiles a **copy** of the tree (`build-vs\strcrypt\gen<N>\src`) in which the
literals are encrypted. The copy mirrors the tree, so every relative include
keeps resolving, and the whole program is compiled from it: a literal that
lives in a header is encrypted in every translation unit that uses it, which
is what makes the difference between "the string is gone" and "the string is
gone in one object file".

The copy is reached through one property, `ZephyrSourceRoot`, which defaults
to `$(ZephyrRoot)src` in `Directory.Build.props` and is set to the shadow tree
by `tools/xollvm-protect.ps1`. The `Debug` and `Release` configurations never
see the copy.

**The pipeline** (`tools/xollvm-protect.ps1`) does, in order: encrypt, build
the configuration from the copy, compile the six sensitive translation units
with clang-cl + xollvm and substitute those objects into the library, relink,
and measure. Two things in it are load-bearing and were both wrong first:

* the relink builds the **application project**, not the solution. A
  solution build compiles the engine project whatever `BuildProjectReferences`
  says, which rebuilt the library from the plain objects and silently undid
  the whole substitution.
* the obfuscated objects are compiled from the **shadow tree**, not from the
  repository. Compiling the original source put the plaintext straight back
  into the binary (measured: 49 feature strings instead of 13).

### 11.3 The leak report

`tools/leak-report.js` now reads the **RSDS record** of the PE debug
directory instead of grepping the image for a `.pdb` path. The old check
matched the vendored OpenSSL's compiler command line (`cl.exe /Zi
/Fdossl_static.pdb`), which is not a path to this project's build tree; the
build tree itself never leaked (`Zephyr.pdb` is not in the image, and the
release linker is told not to emit symbols).

### 11.4 The numbers

| Binary | Size | Feature strings | PDB path | Tests |
|---|---|---|---|---|
| `build-vs\x64\Release\Zephyr.exe` (MSVC) | 15 502 848 | 111 | none | 6 suites green |
| `ReleaseXollvm`, control-flow passes only | 16 521 728 | 93 | none | 6 suites green |
| `ReleaseXollvm`, + `strenc(cipher=aes)` | 17 066 496 | 38 | none | 6 suites green |
| **`ReleaseXollvm`, + encrypted literals** | **16 851 968** | **13** | **none** | **6 suites green** |

6 754 literals are encrypted across 267 files. What is left in the image:

* six **RTTI type names** (`.?AVMaladyTask@bot@zephyr@@` and friends). The
  class names are in the binary because the type information is; `/GR-` is
  deliberately not enabled, because the tree uses `dynamic_cast` and 43
  exception sites.
* six **`constexpr` constants**: the Lua API names in the syntax highlighter's
  table, the `OnSendToServer` CallFunction name, and one JSON sample. A
  constant expression cannot be decoded at runtime without turning the
  variable into a runtime-initialised one, which the build does not do
  (the static-initialisation-order hazard is not worth six strings).

### 11.5 GO / NO-GO

**GO for the protected build, with one thing still open.** The leak is
materially below the plan's target (< 40), the build tree path does not leak,
every suite passes on the protected binaries, and the existing `Release`
configuration is untouched and still builds.

Still open, and it is a human decision:

* **Nothing is signed.** The plan's rule is that a binary is signed only after
  the full suite passes; the suite does pass now, so `tools/sign-zephyr.ps1`
  with `ARVC_PFX_PASSWORD` is the next step, and then
  `tools/make-release.ps1` (last, so the manifest hashes the shipped bytes).
* **The obfuscator is a partial protection.** Six functions carry the
  control-flow passes (licence, integrity, protocol, presets, PnB, farming).
  The rest of the code is compiled by MSVC with the release hardening, which
  is what the plan's own classification asked for.
* **The key is in the binary.** The string encryption removes the readable
  feature map; it does not stop a reverser who has read
  `src/Core/EncryptedString.hpp`.
