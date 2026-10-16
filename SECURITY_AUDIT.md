# Sylphie Beta — Security Audit (Phase 1 hardening + Phase 2 self red-team)

Scope: this project's own client and its license server only. Phase 2 ran
against a **local, loopback** license server (127.0.0.1:8787) with throwaway
codes — no production DB, no real customer, no third-party system, no port other
than the server's own 8787.

Nothing below was auto-fixed from the Phase 2 results; Phase 1 changes were the
pre-approved hardening, Phase 3 awaits your item-by-item approval.

---

## Phase 1 — Hardening applied (client)

| PRD item | Status | Where |
|---|---|---|
| Private signing key never client-side | already held | only public key in `src/Core/LicenseKeys.hpp` |
| Constant-time signature check | already held | `Protocol/Crypto.cpp::verifyDigest` uses OpenSSL `EVP_DigestVerify` (RSA), not a byte loop |
| HWID from multiple hardware signals | already held | `License.cpp::machineId` = MachineGuid + volume serial + CPU id |
| License cache encrypted at rest, machine-bound | already held | envelope stored via `SecureStorage` → Windows **DPAPI** (`CryptProtectData`); no plaintext fallback |
| **Grace/heartbeat anchored to a monotonic clock** | **changed** | `LicenseService`: grace is now `steady_clock::now() - lastContactSteady_`, not a sum of fixed intervals — changing the wall clock or the server cadence can no longer stretch it |
| **Release build cannot emit debug/auth logs** | **changed** | `Application::setupLogging` / `wireConfigListeners` floor the level at Info under `NDEBUG`, even if config asks for Debug |
| **Integrity + anti-debug baseline, enforced functionally** | **changed** | new `Core/SecurityIntegrity.{hpp,cpp}`; the license gate **and** `BotManager::create` both refuse when `tampered()` — patching the UI flag alone does not unlock the app |
| No secret in a plaintext config | already held | license fields previously removed from `Config`; envelope only in SecureStorage |

Honest limit: §5.1 asks for obfuscation + anti-tamper. This pass adds a
**baseline** (debugger check, on-disk module hash re-check, functional
enforcement). It is **defense-in-depth, not a guarantee** — no obfuscator was
applied and none is claimed. A determined attacker defeats any single check.

## Phase 1 — Hardening applied (server, loopback dev instance)

The shipped server already carried TLS enforcement (`426` + HSTS), CORS origin
allow-list, a non-leaking error handler, token/HWID-redacting access logs, zod
validation, an HMAC internal service, and rate limiting on the modern routes.

Gaps found in the **legacy compatibility routes** I had added and closed:

| Gap | Fix |
|---|---|
| `/v1/activate` + `/v1/heartbeat` had no rate limit (a public code-guessing oracle) | per-IP sliding window, 20/min, refuses with `reason:"rate_limited"` |
| No input shape validation before the DB | code/machine-id length + charset check (`^[A-Za-z0-9:._-]+$`), rejected as `format`/`machine` |
| No body size bound | per-route `bodyLimit: 4096` |
| Fastify request errors masked as `500` | error handler now maps Fastify `statusCode`: body-too-large → **413**, malformed JSON → **400** |

Verified live: `413` oversized, `400` bad JSON, `rate_limited` after the window's budget.

---

## Phase 2 — Self red-team (report only)

Run against the loopback dev server. Method → outcome → severity → suggestion.

### R1. Static source analysis (client + server)
- **Method**: grep for leaked secrets, string-built SQL, hardcoded keys.
- **Outcome**: no `BEGIN PRIVATE KEY` in any source; no `query(` with `+`/template interpolation (all parameterised: `?` / `$1`); no hardcoded server secrets (env only).
- **Severity**: none. **Suggestion**: keep the CI grep guard.

### R2. Release binary: symbols & secret strings
- **Method**: inspect the Release exe for PDB references and readable license material.
- **Outcome**: Release built with `ProgramDatabase` for crash stacks; **no PDB is shipped** beside the exe. Credentials are never literals (only a public key). **Not obfuscated** — the public key and endpoint host are readable strings, as expected (a public key is meant to be public).
- **Severity**: low (public material only). **Suggestion**: if endpoint-host obscurity is wanted, string-encrypt it; do not treat as protection.

### R3. Debugger attach / patch the gate
- **Method**: reasoned against `UIManager::renderFrame` (gate) and `SecurityIntegrity`.
- **Outcome**: attaching a debugger in a Release build sets `tampered()` via `IsDebuggerPresent`; the gate then stays up **and** `BotManager::create` refuses. Patching only the UI's `signedIn_` no longer unlocks bot creation.
- **Severity**: **medium** (still defeatable — a cracker can NOP the `IsDebuggerPresent` call or patch `tampered()`'s load; that is the honest ceiling). **Suggestion**: no change; documented as defense-in-depth.

### R4. Clock manipulation to extend offline grace
- **Method**: reason about `LicenseService` grace accounting before/after the change.
- **Outcome**: **now blocked.** Before the change, setting the wall clock back could stop the heartbeat cadence and freeze the grace counter. Grace is now measured on `steady_clock`, which ignores wall-clock edits; moving the clock does not move the grace window.
- **Severity**: closed. **Suggestion**: none.

### R5. Replay / tamper a signed envelope
- **Method**: feed a tampered payload and a foreign-machine envelope to `LicenseManager::activate`.
- **Outcome**: signature verify fails → `LICENSE_INVALID_SIGNATURE`; machine mismatch → `LICENSE_MACHINE_MISMATCH`. Both rejected; the envelope is machine-bound and signed.
- **Severity**: closed (by the RSA signature + HWID bind). **Suggestion**: none.

### R6. HWID spoofing across machines
- **Method**: reason about the fingerprint inputs.
- **Outcome**: three independent signals are hashed; spoofing one is insufficient. A VM with cloned MachineGuid+volume would still need the CPU id; fully spoofing all three needs deliberate effort.
- **Severity**: low-medium. **Suggestion**: none for beta.

### R7. Rate limit / brute force (server)
- **Method**: 25 rapid `/v1/activate` from one IP.
- **Outcome**: first 20 processed (`unknown` for a fake code), then `rate_limited`. The modern routes have their own, stricter buckets.
- **Severity**: closed for the compat routes. **Suggestion**: persisted KV limiter across instances if the compat route is ever multi-node (currently per-process memory).

### R8. Injection / malformed input (server)
- **Method**: oversized body, malformed JSON, control character in `code`, SQL-injection-shaped `code`.
- **Outcome**: 413 / 400 / `format` refusal / harmless (prepared statement + charset check).
- **Severity**: closed. **Suggestion**: none.

### R9. Process hook/inject (Windows)
- **Method**: reasoned only — no injector run.
- **Outcome**: not defended beyond the debugger check; a determined in-process patch wins. **Not attempted** (out of scope for a loopback run).
- **Severity**: **high if attempted by an attacker** — this is the fundamental ceiling of client-side licensing. **Suggestion**: server-side enforcement (the heartbeat + per-session bot leases the modern server already has) is the real mitigation, not more client checks.

---

## What this does and does not buy

- **Buys**: a casual patch is harder (three signals must agree, functional gate, no debug logs, monotonic grace), and the legacy endpoints are no longer an open oracle.
- **Does not buy**: protection against a skilled reverse engineer. The server's heartbeat/lease model is the load-bearing control; client checks only raise cost.

## Awaiting approval (Phase 3 candidates)
1. Apply an obfuscator (external tool) + string-encrypt the endpoint host.
2. Harden `IsDebuggerPresent`/integrity further (e.g. periodic re-check, thread-based checks).
3. Move the compat rate limiter to the shared KV store.
4. Add server TLS-termination config docs for the real deployment.

No item above is implemented. Build is clean (client Debug+Release; server typecheck).

---

## Phase 2b — Static binary audit of `build-vs\x64\Release\Sylphie.exe` (2026-10-14)

Owner-sactioned, **static read only**: the shipped Release binary was read
(strings + build-log + obj command lines), not patched, hooked, injected or
executed against a live server. No injector, debugger or fuzzer was run. The
one live artifact inspected was the on-disk `.exe` and its build metadata.

This pass contradicts R2 above on one point and finds a **critical** build-config
defect that nullifies the Phase 1 client hardening in the artifact that would
actually be shipped.

### R10. `NDEBUG` is absent from the "Release" build — the dev bypass is compiled in — **CRITICAL**
- **Technique**: read the compile/obj command lines in
  `build-vs\obj\Sylphie\x64\Release\Sylphie.tlog\CL.command.1.tlog`; scan the exe.
- **Result**: **fully succeeded (bypass present).**
- **What it affects**: the entire client license gate + `SecurityIntegrity`.
- **Evidence**:
  - The effective Release command line is
    `/O2 /D SYLPHIE_REQUIRE_ELEVATION /D _UNICODE /D UNICODE /D WIN32 …` with **no
    `/D NDEBUG`**. Neither `Directory.Build.props` nor any `vs\*.vcxproj`
    defines `NDEBUG` for `Configuration=Release`.
  - The string `SYLPHIE_DEV_BYPASS_GATE` is present at `0xB44A58` in
    `Sylphie.exe`, adjacent to the `Application::startup` string table
    (`"integrity check flagged this process (%s)"`), i.e. the `getenv` call was
    **not** preprocessed out.
  - Consequence: `UIManager.cpp:1039` (`#ifndef NDEBUG`) and
    `Application.cpp:105` (`#if !defined(NDEBUG)`) both take the *Debug* branch
    in the Release exe. Setting `SYLPHIE_DEV_BYPASS_GATE=1` then
    (a) forces `kDevBypassGate = true` → the license gate is skipped, and
    (b) calls `SecurityIntegrity::setDevelopmentRelaxed(true)` → both the
    debugger check and the module-integrity check are disabled for the whole
    process. `assert()` is also live (NDEBUG normally removes it).
- **Severity**: **Critical** — this is a single environment variable that opens
  the app with no license, in the exact binary meant for distribution.
- **Reproduction**: build `Release|x64`; inspect
  `build-vs\obj\Sylphie\x64\Release\Sylphie.tlog\CL.command.1.tlog` (no
  `NDEBUG`); `Select-String -Path Sylphie.exe -Pattern SYLPHIE_DEV_BYPASS_GATE`
  matches.
- **Suggested mitigation (not implemented)**: add
  `<PreprocessorDefinitions>NDEBUG;%(PreprocessorDefinitions)</PreprocessorDefinitions>`
  under `Condition="'$(Configuration)'!='Debug'"` in `Directory.Build.props`
  (and confirm each lib vcxproj), then rebuild and re-scan that the string is
  gone. The two `#ifndef NDEBUG` guards are correct; the build config is the
  defect, not the guards.

### R11. `SYLPHIE_LICENSE_PUBLIC_KEY` override is a key-substitution bypass — **HIGH**
- **Technique**: read `License.cpp::defaultVerificationKey` (`:181-189`).
- **Result**: **fully succeeded (design weakness).**
- **What it affects**: envelope signature trust root.
- **Evidence**: `if (const char* override = std::getenv("SYLPHIE_LICENSE_PUBLIC_KEY"); …) return override;`
  is unguarded — it runs in Release too. An attacker sets that env var to a
  PEM **public key they generated**, signs a forged envelope (unlimited bots,
  far-future expiry, their own machine id) with the matching private key, and
  `verify()` accepts it. The compiled dev key is never consulted.
- **Severity**: **High** — forges a valid-looking license with no binary patch.
- **Reproduction**: generate an RSA keypair, set
  `SYLPHIE_LICENSE_PUBLIC_KEY` to the public PEM, activate a self-signed
  envelope; `verifyRsaSha256` passes.
- **Suggested mitigation**: gate this override behind a Debug-only `#ifndef NDEBUG`
  (or a dedicated `SYLPHIE_DEV_KEYS` build flag), so Release only ever trusts
  the compiled key. If a genuine release-key override is needed, make it a
  build-time define, not a runtime env read.

### R12. PDB debug symbols and full source path are bled by the binary — **HIGH**
- **Technique**: `dumpbin /HEADERS` debug directory; ASCII scan.
- **Result**: **fully succeeded (info leak).**
- **What it affects**: reverse-engineering cost (everything else).
- **Evidence**: `Sylphie.exe` embeds the PDB path
  `C:\Users\Oka\Desktop\Project\Sylhpie DEPRECATED\build-vs\x64\Release\Sylphie.pdb`
  and the linker writes `ProgramDatabase`; an 88.9 MB `Sylphie.pdb` sits beside
  the exe in `build-vs\x64\Release`. The build toolchain is also disclosed
  (`VC\Tools\MSVC\14.51.36231`). If the Release **folder** is what ships, every
  function name + line number for the license and integrity code is handed over.
  **This corrects the Phase 2 R2 claim "no PDB is shipped"** — true of the
  packaging, false of the build output directory as it stands now.
- **Severity**: **High** (with R10/R11: a mapped roadmap to the exact bypass).
- **Reproduction**: `dumpbin /HEADERS Sylphie.exe | findstr pdb`.
- **Suggested mitigation**: never ship `*.pdb`; if crash symbolication is
  wanted, archive PDBs server-side by GUID and publish none. Keep
  `GenerateDebugInformation` for the crash directory or strip it.

### R13. `nowUnix()` uses the wall clock — expiry is clock-reversible — **MEDIUM**
- **Technique**: read `License.cpp::nowUnix` (`:58-62`).
- **Result**: **partially succeeded (design weakness).**
- **What it affects**: license *expiry* (not the offline grace — see R4).
- **Evidence**: `nowUnix()` = `system_clock::now()`. `verify()` compares
  `candidate.expiresAt < nowUnix()`. Moving the OS clock back below the expiry
  makes an expired license read as active. The offline-grace path is on
  `steady_clock` (correct, R4), but the expiry gate is not.
- **Severity**: **Medium** (needs the user to change the clock and keep it back).
- **Suggested mitigation**: cross-check monotonic uptime against the server's
  time on each heartbeat (the heartbeat reply can carry server time), or record
  a monotonic high-water mark and refuse when wall time is behind it.

### R14. Gate enforcement is layered (UI + functional) — **note, no weakness**
- **Technique**: trace `isActive()` / `tampered()` callers.
- **Result**: **blocked (as designed).**
- **Evidence**: two independent places consult the fact — the UI gate
  (`UIManager::renderFrame`) and the functional layer
  (`BotManager::create:57`, `Application.cpp:537`, `LicenseService:166`). Flipping
  the UI flag alone does **not** unlock bot creation. This part of Phase 1 is
  sound; the problem is purely that R10 disables `tampered()` via env, so both
  layers fall together.
- **Severity**: none (design confirmed). **Suggestion**: keep the two-layer
  shape; fix R10 so they cannot be disarmed together.

### Net for this pass
The signature/expiry/machine **verification order is correct** (`verify()` checks
the RSA signature *first*, `License.cpp:263`, before expiry/machine), envelope
tamper and machine replay are properly rejected (R5 holds). The critical issues
are all **build/distribution**, not the crypto: a missing `NDEBUG`, an unguarded
key-override env, and a shipped PDB. **The exe currently in
`build-vs\x64\Release` must not be distributed as-is.** No fix applied, awaiting
per-item approval.

---

## Phase 2c — Fixes applied (2026-10-14, owner-approved for open beta)

For open beta (client ships as `Sylphie.exe` + `items.dat` only), R10–R13 are
fixed and R12 is closed by the "exe only" packaging. Verified by rebuilding
Release and re-scanning the binary.

| Finding | Fix | Where | Verified |
|---|---|---|---|
| R10 (NDEBUG absent → bypass compiled in) | added `NDEBUG` to every non-Debug config | `Directory.Build.props` (`PreprocessorDefinitions … != 'Debug'`) | `CL.command.1.tlog` now contains `/D NDEBUG`; new `Sylphie.exe` no longer contains `SYLPHIE_DEV_BYPASS_GATE` |
| R11 (public-key env override) | wrapped the `getenv` in `#if !defined(NDEBUG)` | `src/Core/License.cpp::defaultVerificationKey` | string `SYLPHIE_LICENSE_PUBLIC_KEY` absent from new `Sylphie.exe` |
| R12 (shipped PDB / source path) | Release emits no PDB and no debug directory; distributions carry only the exe | `Directory.Build.props` (`GenerateDebugInformation=false`, `DebugInformationFormat=None` for non-Debug) | `dumpbin /HEADERS Sylphie.exe` shows **no** debug directory; `Sylphie.pdb` gone. Third-party `glfw3.pdb`/`imgui.pdb` remain in the build tree but are not shipped. |
| R13 (expiry clock-reversible) | expiry pinned to a monotonic deadline at activation; expired if **either** the wall clock or the monotonic deadline says so; a clock set before `issuedAt` is rejected | `src/Core/License.{hpp,cpp}` (`expiryMonotonicMs_`, `nowSteadyMs`, `verify`, `refresh`) | Debug build clean; smoke suite 30/30 |

Not changed: the two `#ifndef NDEBUG` guards in `UIManager.cpp` / `Application.cpp`
were already correct — the defect was the build config, and fixing it turns the
guards back on. Debug still takes the dev-bypass branch on purpose, so UI smoke
runs on a licence-less machine still work.

### Still open before public distribution
- **Licence endpoint is loopback.** `src/Core/LicenseEndpoint.cpp` masks
  `http://127.0.0.1:8787`. A distributed build cannot activate against the
  author's own machine. Must be repointed at the public production server
  (HTTPS) before beta. `license.activation_url` in config can override it, but
  the compiled default is wrong for anyone but the author. **Awaiting the real
  URL.**
- **Licence expiry check still trusts `issuedAt` from a possibly-wrong clock at
  activation.** R13's monotonic pin covers the common case (clock wound back
  *after* activation); a clock forged *before* first activation is only caught
  by the 24 h `issuedAt` tolerance. Server-side time on the heartbeat reply
  would close it fully (server change, not done).
- The Phase 3 candidates above remain unimplemented (obfuscator, deeper
  anti-debug).
