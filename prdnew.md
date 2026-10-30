# Sylphie — Product Requirements Document

Oct 30, 2026 · @gusti oka

## 1. Summary

Sylphie is a Windows x64 desktop application, version `0.1.0` (`src/Core/Version.hpp`, labelled `development`), that runs and manages many Growtopia accounts at once from one machine: it performs the game's own web login, holds an ENet session per account, renders the world from real game data, drives native and Lua-scripted automation, and routes each account's traffic through that account's own SOCKS5 proxy. It ships as one executable with no installer, is sold under a licensed-edition model with a signed activation envelope and periodic heartbeat, and is distributed and supported through a Discord-based storefront.

This PRD describes the product **as built in this repository on 2026-10-30**. It is not a plan for a new product: most of what follows is a specification of existing, shipped behaviour (marked **Existing**), a short list of behaviour that is implemented and tested but never observed against the live Growtopia service (marked **Unverified**), and a small set of items still requiring an owner decision before they can be specified at all (§11).

What changes for whom, relative to no PRD existing today: the **operator** gets a single document stating what Sylphie actually does and does not do, so expectations (bot caps, ban-avoidance behaviour, offline grace) are explicit rather than inferred from the UI. The **scripter** gets a requirements-level description of the Lua surface's guarantees (sandboxing, error handling) without re-deriving them from source. The **product owner** gets an explicit list of commercial and policy decisions that are not yet made (§11) and cannot be answered by reading the code.

## 2. Problem and context

An operator running many Growtopia accounts from one machine faces three compounding risks that an ordinary single-account client does not:

- **Ban exposure from shared network identity.** Many accounts logging in or playing from the same exit IP, in quick succession or on a predictable schedule, is a detectable fleet pattern. Sylphie's premise is that each account should look, network-wise, like an independent player: its own SOCKS5 proxy for both the HTTPS login and the ENet UDP session (§5.6), and a persisted per-bot device identity (`rid`/`mac`/`wk`) so an account does not re-present as a new machine every session (§5.3).
- **Login storms.** Starting or recovering many accounts at once can itself trigger server-side rate limiting or bans, independent of proxy quality. Sylphie serialises and paces every web login through a process-wide gate (§5.3, §6) rather than leaving pacing to the operator's judgement.
- **Operational blindness at scale.** An operator managing one account can watch it; an operator managing sixteen cannot. Sylphie's dashboard, fleet table, console and per-bot wire log (§5.2) exist so that fleet-wide status (how many online, how many in a world, logins/hour) and failures are visible without manually checking each bot.

Context that the PRD records but does not treat as a requirement: every account on the development machine was banned over a 60-day period ending 2026-10-22. The available evidence points at fleet-pattern and one-IP/direct-routing exposure during development, not at any single packet being malformed. This is background for §9 (risks), not a proven root cause and not a specific claim about any shipped behaviour.

## 3. Goals / non-goals

### Goals

1. Keep many Growtopia accounts online and productive from one Windows machine with minimal per-account attention.
2. Give each account an independent, verifiable network identity (its own proxy, device fingerprint, paced login) as a first-class, non-optional safety property, not an advanced setting.
3. Expose fleet-wide and per-bot status, logs and world state clearly enough that failures are diagnosable without attaching a debugger.
4. Give scripters a documented, sandboxed Lua surface to express per-bot behaviour once and run it across the fleet.
5. Enforce the commercial edition/feature/bot-cap model the same way regardless of whether the machine is online (within a 7-day grace window).

### Non-goals

1. **Not a game client for a human to play.** No input focus for the game, no shop UI, no trade UI; chat is limited to a per-bot spammer and the console/wire log.
2. **No payment flow in the client.** Purchase, pricing and fulfilment happen outside the application (Discord bot / license server); the client never shows a purchase link today (§11, Q7 asks whether it ever will).
3. **No Linux or macOS support.** The product is Windows x64 only; there is no cross-platform build target in this release.
4. **No headless mode and no command-line interface.** Every CLI flag exits with usage on stderr; there is no scripted/unattended launch path outside the GUI.
5. **No bypass of the game server beyond what the client already does.** Sylphie automates the same client-visible protocol surface a human player's client would use; it does not claim or pursue server-side exploits, packet forging beyond the documented protocol, or circumvention of anti-cheat/anti-bot systems as a feature.
6. **No invented account telemetry.** Level, account age, gems and similar values are not fabricated when the game does not supply them (§6, NFR on no-dummy-data).

## 4. Personas and jobs

| Persona | Who they are | Job to be done |
| --- | --- | --- |
| Operator / farmer | Runs a fleet of accounts on one Windows machine or a GPU-less Windows VPS | Keep accounts online; farm, collect and rotate worlds; does not babysit any single bot |
| Scripter | Wants Lua access to bots, tiles, inventory and packets without writing a full client | Express a behaviour once in Lua, run it per bot |
| Cautious operator | Primary fear is account bans | A separate exit IP per account, human-looking pacing, no login storms, a visible login budget |

These personas overlap in practice (a single operator is often also the scripter and the cautious operator), but the jobs are distinct enough to drive different requirements: the operator's job drives the dashboard and fleet controls (§6.2), the scripter's drives the Lua API surface (§6.7), and the cautious operator's job drives the proxying, pacing and identity requirements that §3 treats as goals rather than optional settings.

## 5. Scope of this release

Everything in this section is **Existing** and implemented in the repository as of 2026-10-30; `AGENTS.md` is the authoritative citation for each module named below.

### 5.1 Platform, build, packaging — Existing

Windows x64 only, built with the hand-written `Sylphie.sln` / `vs\*.vcxproj` (toolset v145, C++20, `/MT`, vcpkg `x64-windows-static`); no CMake tree. Rendering is D3D11 with a `D3D_DRIVER_TYPE_WARP` software fallback so a GPU-less VPS still draws (GLFW runs `GLFW_NO_API`). Fonts and the 18 tile atlases are embedded resources; `items.dat` stays an external file because the game updates it. Storage root is `%LOCALAPPDATA%\Sylphie`, overridable via `SYLPHIE_HOME`; a `config.json` beside the executable wins when present (portable layout); Lua scripts live in `<exeDir>\scripts`. There is no command line — every flag exits 2 with usage on stderr, and there is no headless mode. Release requires elevation (manifest + runtime token check with a message box); Debug is exempt. Startup never spends a login: saved bots load and stay stopped unless `bots.auto_start` is true.

### 5.2 Pages and UI shell — Existing

Eight pages, `Ctrl+1`..`Ctrl+8` (`src/UI/UIChrome.cpp`): Bots (create form for Legacy/Google/Token, bot table, Start all, fleet counters), List (`FleetPanel`: ID, Name, Level, Ping, Status, Proxy, World, Position — Level/Gems render `-` because no packet carries them), Executor (Lua script list, editor, run/stop, hot reload, unsaved-buffer warning), Console (global log with the game's colour palette, per-bot filter, timestamps, Copy, Export, 5000-line default ring), World (real sprites, click-to-walk, tile inspector, warp), Proxy (pool table with per-row Test and routing modes), Switch (connect/disconnect every bot with the real per-bot proxy path shown), Database (`items.dat` status, asset root browse/apply, atlas count warning). Bot detail (`BotDetailPanel`) is a card grid: Overview, Session (per-bot proxy form), Automation (AutoFarm/AutoPlant/AutoFishing, pacing, chat spammer, world rotation, fleet modules), Logs (per-bot wire view with per-frame-type gates), and a world picture.

### 5.3 Login and session lifecycle — Existing

The real four-step web handshake (`server_data.php` → dashboard → CSRF page → `login/validate` → `checktoken`), cookie jar, KLV hash, protocol 225, game version 5.59 at time of writing (this string goes stale and must be bumped on a "Download Latest Version" response). A 302 with `token=` in `Location` is the success case and must not be followed. A 403 from `server_data` triggers an alternate-host retry on every session path. ENet login is `ServerHello` → `protocol|ltoken|platformID`, optionally redirected once. A process-wide login gate serialises and paces every web login (3 s after a transient failure, 15 s from the third, 8 transient failures before giving up; 60 s after a soft block, 3 soft blocks before giving up — the 60 s is load-bearing because a soft-blocked account retried hard is locked 24 hours). Credentials never enter `bots.json`: Grow ID password, ltoken and proxy password live in `SecureStorage` keyed off the bot name. Three login modes (password, provider token via WebView2 presenting the mobile platform triple `3,1,1`, pasted ltoken); a phone `save.dat` can be imported. A Google account with no Growtopia account stops on the "choose your name" form, which is answered once with a generated player-shaped name (`GrowIdGenerator`); nothing connects until the user presses Start. Login never auto-warps; the world-select menu is answered only when a warp is pending. One persisted device identity (`rid`/`mac`/`wk`) per bot. Session health: `EnteringWorld` 30 s timeout; ban/hold lines classified into `BotState::Banned`; reconnect scheduled once per failure. A `Stop` during login cancels it and spends no login attempt.

### 5.4 World, tiles, rendering — Existing

A world blob parser matching two independent references, 21 CBOR tile ids, with unknown `extraKind` values aborting rather than guessing. Tile actions are two packets (`type=3` request, then `type=0` State carrying the change), verified against a retail-client capture. Reach is derived from `SetCharacterState` (0x14) using pixel position, not tile centres. Multi-attempt dig/break with tile health on the world model. An A\* pathfinder (octile heuristic, no corner cutting) and a real four-way flood-fill `reachable()`; locks open for owner or listed uid. A sprite renderer handling neighbour variants, tinting, flipping and atlas rows, with click-to-walk advancing one step per tick. Avatars composite worn clothing slots; the **layer order is Unverified** (§8).

### 5.5 Automation — Existing

One task at a time per bot (`AutomationManager`): seed-cycle farming, replanting, no-tile farming, auto-collect, a composite AutoFarm with a Chebyshev radius ring, AutoFish (bite = a particle on the bobber tile), a per-bot chat spammer with rotation and its own clock, and world rotation indexed only after a warp actually went out. A presets registry composes tasks with asserted ordering. Fleet-aware modules (`collect`, `spread`) coordinate across bots via a shared `FleetState`. Only items flagged `isSeedItem` may be planted, resolved at task start. Growth readiness uses a `GrowthClock` with a 60 s stand-in when the catalogue has no `growTime`. Action pacing uses five independent, persisted, editable clocks (Walk 500 ms, Tile 110 ms, Chat 900 ms, Inventory 300 ms, Warp 3000 ms) plus 0–250 ms jitter, per bot; a paced refusal is `Waiting`, never a failure, and never advances a queue index.

### 5.6 Proxying — Existing

Per-bot outbound SOCKS5 for both the HTTPS login and the ENet UDP session (UDP ASSOCIATE relay via two loopback sockets and a held-open control connection). **Fail-closed**: a proxy that cannot carry the session refuses the connection — there is no silent direct fallback anywhere. DNS resolves through the proxy (ATYP 0x03). Pool modes `none`/`single`/`per-bot`; assignment `sticky` (default) or round-robin; an entry is marked down after 2 consecutive failures; credentials live in `SecureStorage`; country lookup is on demand. Health columns are TCP, HTTP, UDP, GT (game reachability) and latency; GT checks are on-demand only, because a periodic per-proxy game session is exactly the login-storm pattern the login gate exists to prevent. A fleet start guard (`preflightStartAll`) refuses a Start-all that would log in more than one proxyless bot from this machine's own IP, based on whether the bot actually has a configured proxy socket.

### 5.7 Lua scripting — Existing

Embedded Lua with bindings for bots, world, tiles, inventory, players, sandboxed file access (`scripts/` only), HTTP and events, exposed both as PRD-style globals (`onChat`, `onTileChange`, …) and via `listen("chat")`, plus `bot:dialogReturn`, `bot:warp`, `addBot` and a Lucifer-compatible compatibility layer installed only where a global is otherwise nil. Script names are validated (no path separators, no `..`, no reserved names) so a script cannot escape `scripts/`. `docs/scripting.md` is the authoritative surface reference, including documented no-ops.

### 5.8 Core services — Existing

`Core/AppContext` owns application services; `TaskManager` runs HTTP/disk work off the UI thread; `EventBus` carries typed payloads reached via `dynamic_cast`. `Logger` has a severity floor, file and console sinks, and a bounded UI ring buffer. `Update` checks a release manifest; `DiscordPresence` speaks Discord IPC directly, is silent when Discord is absent, and ships with no placeholder application id. `CrashHandler` installs a `std::terminate` handler only — no SEH, no minidump; a freeze leaves no crash artifact. `SecurityIntegrity` is a functional gate: a tampered build cannot create bots.

### 5.9 Licensing and commercial model — Existing (client); see §8 for full detail

Edition-gated features, a signed RSASSA-PKCS1-v1\_5/SHA-256 license envelope, activation against an external license server, periodic re-validating heartbeats, and a 7-day offline grace period are implemented client-side as described in §8. The license server itself (Node/TypeScript/Fastify + SQLite) is a separate service and out of scope for this client PRD except where the client's behaviour depends on its contract.

## 6. Functional requirements

All requirements below are **Existing** unless marked otherwise. Each is written as an observable result.

### 6.1 Login and identity

- **FR-1.** The client performs the full four-step web login handshake and treats a 302 response carrying `token=` in `Location` as success without following the redirect.
- **FR-2.** On a 403 from `server_data`, the client retries against the alternate host on every login path.
- **FR-3.** Every web login passes through a single process-wide gate that enforces: 3 s backoff after a transient failure, 15 s from the third transient failure, abandonment after 8 transient failures; 60 s backoff after a soft block, abandonment after 3 soft blocks.
- **FR-4.** Grow ID password, ltoken and proxy password are stored only in `SecureStorage`, keyed by bot name, and never written to `bots.json`.
- **FR-5.** A Google-authenticated account with no Growtopia account is presented with the "choose your name" form, which the client fills once with a generated player-shaped name and submits once; no retry loop and no captcha/TOTP automation is performed.
- **FR-6.** A bot does not enter a world on login; the world-select menu is answered only when a warp destination is pending.
- **FR-7.** Each bot has one persisted device identity (`rid`/`mac`/`wk`), generated once and reused on every subsequent session.
- **FR-8.** Pressing `Stop` during an in-progress login cancels it and does not count against the login-gate's failure budget.

### 6.2 Fleet management and UI

- **FR-9.** The Bots page shows live counts: total bots, bots online, bots in a world, and logins/hour.
- **FR-10.** The List page shows, per bot: ID, Name, Level, Ping, Status, Proxy, World, Position; Level and Gems render as `-` when the game has not supplied them (never a fabricated value).
- **FR-11.** `Start all` on the Bots/Switch pages is refused when it would result in more than one proxyless bot logging in from the machine's own IP in that batch.
- **FR-12.** The Console page displays a global, per-bot-filterable log with timestamps and the game's colour palette, supports Copy and Export, and retains the most recent 5000 lines by default (`logging.ui_capacity`).

### 6.3 World and automation

- **FR-13.** Tile actions are sent as the two-packet sequence (`type=3` request, `type=0` state) matching the verified retail-client capture.
- **FR-14.** Reach checks use the pixel position reported by `SetCharacterState` (0x14), not tile-centre coordinates.
- **FR-15.** Automation runs at most one task per bot at a time; starting a new task supersedes the running one through `AutomationManager`, not through concurrent execution.
- **FR-16.** Only items flagged `isSeedItem` may be queued for planting, and the seed is resolved from the bag at task start, not at queue-build time.
- **FR-17.** Every automated walk, tile action, chat message, inventory action and warp is paced by its respective clock (500 ms / 110 ms / 900 ms / 300 ms / 3000 ms, each plus 0–250 ms jitter); a paced refusal reports `Waiting` and does not advance the task's queue position.
- **FR-18.** Fleet modules `collect` and `spread` coordinate bots that are farming or standing on the same tile within one fleet tick via shared `FleetState`, so that bots do not duplicate a claimed drop or stack on one tile.

### 6.4 Proxying (safety requirements)

- **FR-19.** Every outbound connection for a proxy-configured bot — both the HTTPS login and the ENet UDP session — is routed through that bot's own SOCKS5 proxy, including DNS resolution (ATYP 0x03 through the proxy, never local).
- **FR-20.** If a bot's configured proxy cannot carry the session, the connection attempt fails closed; the client never silently falls back to a direct connection.
- **FR-21.** A pool entry is marked down after 2 consecutive failures and is not selected again until it recovers.
- **FR-22.** Game-reachability (GT) health checks run only on explicit user request, never on a periodic schedule.

### 6.5 Scripting

- **FR-23.** Lua scripts can only read or write files under `<exeDir>\scripts`; a script name containing a path separator, `..`, or a reserved name is rejected before execution.
- **FR-24.** Script execution errors are reported with enough detail (message, source location) to debug without reading C++ source.
- **FR-25.** The documented Lua API surface in `docs/scripting.md`, including documented no-ops, is the sole reference for what scripts can do; no undocumented behaviour is promised.

### 6.6 Core platform behaviour

- **FR-26.** On startup, previously saved bots load in a stopped state and do not attempt to log in unless `bots.auto_start` is enabled.
- **FR-27.** Release builds refuse to run without elevation; Debug builds run without it.
- **FR-28.** A build whose integrity check fails cannot create a bot (`SecurityIntegrity`).

### 6.7 Licensing

- **FR-29.** The application validates a signed license envelope (RSASSA-PKCS1-v1\_5 over SHA-256) using only the embedded public key; the private key never ships.
- **FR-30.** The effective bot cap is the stricter of the license's `max_bots` (if present) and the user's configured `bots.max_bots` (default 16); the error shown to the user names which limit bound.
- **FR-31.** The application continues operating for up to 7 days without a successful heartbeat; after 7 days without one, it stops. A heartbeat that is actively refused (not merely absent) locks the application immediately.

Requirement numbers are stable identifiers for this document; they do not correspond to ticket or test IDs in the repository.

## 7. Non-functional requirements

- **Platform.** Windows x64 only; MSBuild (`Sylphie.sln`) is the only supported build path; no CMake tree exists or is planned in this release.
- **Elevation.** Release builds require administrator elevation and fail closed (a message box, no silent degradation) if not elevated; Debug builds are intentionally exempt for developer workflows.
- **Offline behaviour.** The application functions fully offline for up to 7 days since the last successful license heartbeat; beyond that it stops functioning until a heartbeat succeeds. A heartbeat that is actively refused by the server locks the application immediately, regardless of the 7-day window.
- **Performance envelope.** No formal throughput/latency SLA exists in the repository; the practical envelope is bounded by the login gate's pacing (§6.1) and the five automation clocks (§6.3), both of which exist specifically to cap request rate rather than maximise it. Any numeric performance target beyond these paced rates is an owner decision (§11), not a current requirement.
- **Logging and diagnostics.** Every error-worthy event (login failures, proxy failures, script errors, ban detection) is written to the structured `Logger` (file + console + bounded UI ring) with a severity level; credentials and proxy passwords are never written to logs.
- **No-dummy-data.** Every number and status shown in the UI reflects real application or game state. A value the game does not currently provide (level, account age, gems) is rendered as an explicit absent-state (`-`, "not in a world", "not measured") and is never invented or estimated.
- **Minimum window size.** The UI remains usable at the minimum supported window size of 720×480; this PRD does not claim WCAG-level accessibility conformance beyond that minimum-size constraint, which is an owner decision if required (§11).
- **Fail-closed networking.** Any configured network constraint (a bot's proxy) that cannot be satisfied causes the connection attempt to fail rather than silently degrade to a less restrictive path (§6.4, FR-20).

## 8. Licensing and commercial model

Editions are strictly ordered `Free < Pro < Ultimate < Development`, and that order is the permission model itself (`src/Core/Features.hpp`) — a higher edition is a strict superset of a lower one's gated features.

| Edition | Features unlocked |
| --- | --- |
| Free | `core`, `scripting`, `single_bot` |
| Pro | adds `automation`, `world_viewer`, `item_database` |
| Ultimate | adds `multi_bot`, `advanced_scripting`, `world_export`, `priority_support` |
| Development | all of the above, used internally |

**License format.** A license is a signed envelope `{"payload", "signature"}` using RSASSA-PKCS1-v1\_5 over SHA-256; only the public key ships in the client (`src/Core/LicenseKeys.hpp`). The payload carries the edition, an optional `max_bots` cap, and a list of feature names. Retired feature names (`proxy`, `packet_inspector`, `mitm`) are tolerated in old payloads and silently ignored rather than rejected.

**Activation and heartbeat.** The client activates with `POST <activation_url>/v1/activate` using an activation code, then re-validates on a periodic heartbeat, which also re-issues the envelope. The heartbeat is required to check in against the server even for a freshly restored license (it reads the stored code from disk), because a prior defect allowed a restored license to never check in.

**Offline grace.** The client tolerates up to 7 days without a successful heartbeat (`kOfflineLockSeconds`); past that it stops functioning. A heartbeat that is actively refused — as opposed to merely unreachable — locks the application immediately rather than consuming the grace window.

**Bot cap enforcement.** `max_bots` is a hard cap enforced client-side: the effective limit is the stricter of the license's `max_bots` and the user's own `bots.max_bots` setting (default 16), and the error message states which of the two bound.

**Server responsibilities (out of client scope).** The license server is a separate Node/TypeScript/Fastify service backed by SQLite, run from `luminous-license-server`, handling activation codes, machine/HWID binding and history, sessions and session addresses, notes, Discord login, and a `/grant` admin path. Payment processing is manual today. None of this server-side implementation ships inside the client, and its internal design is out of scope for this document.

**What is explicitly not decided here.** Pricing, currency, what each edition includes commercially, payment method, and whether `world_export` and `priority_support` are actually being sold today are business decisions absent from this repository; they are owner decisions (§11), not facts this PRD asserts.

## 9. Data and privacy

| Leaves the machine | Never leaves the machine |
| --- | --- |
| License activation code and heartbeat traffic to the activation/license server | Grow ID password, ltoken, proxy password (stored only in `SecureStorage`, never in `bots.json`) |
| Proxy health-check traffic (TCP/HTTP/UDP/GT) to the proxy itself, and country-lookup queries, both on demand | The game's protocol payload beyond what is needed to reach the licensed server (no separate telemetry upload of gameplay data) |
| Update-check requests to the release manifest endpoint | Discord IPC presence data beyond what Discord's own protocol requires, and only when Discord is running locally and `discord.app_id` is configured |

Credential handling follows directly from §6.1/FR-4: all account secrets are kept in `SecureStorage`, keyed by bot name, and are excluded from both the plaintext config file and application logs. Logging explicitly avoids writing credentials, authentication tokens, or proxy passwords, consistent with the project's security rules.

The license server's own data practices (what it stores about machines, HWIDs, sessions and Discord identities) are governed by that separate service and are out of scope for this client-focused PRD; see §8 for the boundary between client and server responsibility.

## 10. Risks and mitigations

| Risk | Why it matters | Mitigation in this release |
| --- | --- | --- |
| Ban exposure from fleet network patterns | Every account on the development machine was banned over a 60-day period ending 2026-10-22; evidence points at fleet/one-IP/direct-routing exposure, not a single bad packet | Per-bot SOCKS5 proxying (fail-closed), persisted per-bot device identity, process-wide paced login gate, and a fleet-start guard limiting proxyless concurrent logins |
| Stale game version/protocol string | Growtopia version 5.59 and protocol 225 are hardcoded at time of writing and will go stale as the game updates | A "Download Latest Version" server response is the explicit signal to bump the version string; this is an operational/maintenance process, not an automatic mechanism, today |
| Proxy quality variance | A slow, blocked, or misconfigured proxy can look like an application bug if not distinguished from one | Fail-closed behaviour (no silent direct fallback) plus visible per-proxy health columns (TCP/HTTP/UDP/GT, latency) so a bad proxy is diagnosable, not hidden |
| License server outage or unreachability | The client depends on a separate, self-hosted license service for activation and heartbeats | 7-day offline grace period absorbs short outages; a heartbeat that is actively refused (vs. merely unreachable) still locks immediately, which is a deliberate trade-off favouring license integrity over availability during an outage |
| Headless/GPU-less operation | Many operators run on VPS hardware without a GPU | D3D11 falls back to `D3D_DRIVER_TYPE_WARP` software rendering automatically |
| Crash/freeze diagnosability | `CrashHandler` only installs a `std::terminate` handler — no SEH, no minidump | A freeze or unhandled structured exception currently leaves no crash artifact; this is a known gap, not a mitigated risk, and is listed in engineering debt (the brief's §8) rather than resolved here |
| Unverified live behaviours (§7 of the engineering brief) being assumed to work | Several login/world/dialog paths are implemented and unit-tested but never observed against the live Growtopia service | This PRD labels each such item Unverified rather than Existing (see Roadmap, §13), so no commercial or support promise is made against them until verified |

## 11. Open questions and owner decisions

These are not implemented or inferable from the codebase; they need an explicit answer from the product owner before the PRD can be made complete.

- [ ] Q1. Price, currency, and what each edition (Free/Pro/Ultimate) includes commercially — the feature map (§8) is fixed in code; the price is not.
- [ ] Q2. The bot cap per edition — the client enforces whatever `max_bots` value the license carries, but what that number should be per edition is unset.
- [ ] Q3. How the game version/protocol string (currently 5.59 / 225) is tracked going forward, and how fast a stale version must be fixed once detected.
- [ ] Q4. How updates are distributed and signed — a signing step exists but currently fails without `ARVC_PFX_PASSWORD` being set.
- [ ] Q5. Support channel and response-time expectations for the `priority_support` feature.
- [ ] Q6. Whether `world_export` and `priority_support` are actually sold today — both are gateable in code; the storefront/UI needs verifying before either is promised in marketing.
- [ ] Q7. Payment method, and whether the client will ever show a purchase link (today it does not).
- [ ] Q8. Whether Windows-only support and an always-elevated Release build are permanent product decisions or open to revisiting.
- [ ] Q9. Ban policy — what the product promises, and explicitly refuses to promise, about account safety, given the development-machine ban history in §10.
- [ ] Q10. Whether a second fleet-wide feature set built on shared `FleetState` modules is in scope for this release or a later one.

## 12. Acceptance criteria

Each functional requirement in §6 is accepted when its observable result holds under the build and test process below; none is accepted on code inspection alone where an automated suite exists for it.

**Build (the only supported build).**

```powershell
& "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" `
  "Sylphie.sln" /p:Configuration=Release /p:Platform=x64 /m:4
```

`SylphieEngine` must be built before any test suite — a stale `.lib` can make a correct fix appear broken. Any running `Sylphie.exe` must be closed before linking. A member added to a header without a clean rebuild surfaces as an access violation at runtime, not as a compile error. `-m:4` is the parallelism ceiling.

**Test suites.** `vs\GameTests.vcxproj`, `vs\ProtocolTests.vcxproj`, `vs\UITests.vcxproj`, `vs\SmokeTests.vcxproj`, plus `vs\WorldViewTest.vcxproj` as a diagnostic. `CoreTests` and `LicenseTests` have no dedicated runner project and are run through a throwaway clone of `ProtocolTests.vcxproj` with the source swapped in. Latest known per-suite pass counts — GameTests 183 (2026-10-30), UITests 22 (2026-10-30), ProtocolTests 29, SmokeTests 41, CoreTests 41 (2026-10-25), LicenseTests 25 (2026-10-27) — are reported per suite; no single day has run all six together, so these counts must not be presented as one combined run.

**GUI verification.** There is no headless mode: GUI acceptance means launching a Debug build against a throwaway `SYLPHIE_HOME`, posting `WM_CLOSE`, and treating any `imgui-error`, `[ERROR]`, or `[FATAL]` line in the log as a failure. Screen captures for verification require `SetProcessDPIAware()` and must park the OS cursor with `SetCursorPos` before posting synthetic clicks.

**Mapping.** Requirements tied to the login, proxy and automation subsystems (FR-1–FR-22) are primarily verified by GameTests/ProtocolTests/SmokeTests; UI-facing requirements (FR-9–FR-12) by UITests and the GUI verification procedure above; licensing requirements (FR-29–FR-31) by LicenseTests. Any requirement whose underlying behaviour is marked Unverified in §13 (Roadmap) cannot be accepted against a live server by this process alone, regardless of unit-test pass/fail, and must be called out as such in release notes.

## 13. Roadmap

This roadmap contains only (a) behaviour that is implemented and unit-tested but never observed against the live Growtopia service, and (b) items explicitly pending an owner decision in §11. Nothing from the rejected/decided-against list (engineering brief §6), the stale `TODO.md` §1–§3, or the stale "Command line" section of `docs/configuration.md` is carried forward here.

### 13.1 Verify against the live service (Unverified → Existing)

- [ ] The live "Get a GrowID" form: selector match, name acceptance, and the token returned after submission (reachable only via a Google account with no existing Growtopia account).
- [ ] The final live world hop, `SendMapData` → `InWorld`.
- [ ] A live `SetCharacterState` (0x14) arrival and the reach value it reports.
- [ ] A live dialog (lock, vending machine) being read and answered correctly.
- [ ] A live drop/trash confirmation, a live fish bite, and a live collect.
- [ ] The avatar layer-order (currently fixed only against a screenshot reference, not a decoded source).
- [ ] A `save.dat` token being accepted by the live server (two internal references currently disagree on this).
- [ ] The mobile platform triple (`3,1,1`) completing a live token login end to end.
- [ ] A proxy carrying a full live game session end to end.
- [ ] The redirected-ltoken identity fix, verified live.
- [ ] A second heartbeat beat observed on the server's own cadence (only the first, 63 ms after activation, has been proven).
- [ ] `Stop` issued against a live in-progress login; proxy "Apply and reconnect" against a live session; a chat-spammer line actually reaching a live server.
- [ ] Re-check of the Executor-page freeze and the `WM_CLOSE` regression recorded in `TODO.md` §0 before repeating either as a current defect.

### 13.2 Pending owner decisions before scoping further work (§11)

- [ ] Pricing and edition inclusions (Q1), bot caps per edition (Q2), support model for `priority_support` (Q5), and whether `world_export`/`priority_support` are sold today (Q6) all gate any commercial roadmap item.
- [ ] Update distribution/signing (Q4) gates any roadmap item involving shipping a new build to existing users.
- [ ] A second fleet-wide `FleetState` module set (Q10) is explicitly not scoped into this release until approved.

No other feature is implied as upcoming by this document. In particular, level/account-age/gems display, auto-trash, legit mode, auto-rest mode, path check, auto-ban, auto-tutorial, per-tile health/owner display, and an online-player count remain rejected-as-unimplemented per the engineering record and are not on this roadmap.
