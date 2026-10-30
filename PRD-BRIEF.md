# Sylphie — PRD Brief (input for another model)

You are being asked to write **one product requirements document** for Sylphie.
This file is the input: what the product is, what already exists, what must not
be invented, and which claims are unproven. It is a brief, not the PRD.

`AGENTS.md` in this repository is the authoritative engineering record and wins
over this file wherever the two disagree. `TODO.md` is **stale** (last updated
2026-10-27, before the newest `AGENTS.md` blocks); treat its "open regressions"
section as unverified history, not current fact.

The PRD is **for the whole product as it exists on 2026-10-30**, not for a
hypothetical greenfield client.

---

## 1. Product in one paragraph

Sylphie is a **Windows desktop application that runs and manages many Growtopia
game accounts at once**: it performs the game's web login itself, holds an ENet
session per account, renders the world map from real game data, drives native and
Lua-scripted automation, and routes every byte of each account through that
account's own SOCKS5 proxy. It is sold as a licensed product with edition tiers,
a signed activation envelope, an online heartbeat and a Discord-based storefront.
One executable, no installer required; `items.dat`, a `scripts/` folder and an
optional `config.json` sit beside it.

Status: version `0.1.0` (`src/Core/Version.hpp`), labelled `development` in the
navigation footer.

---

## 2. Users and jobs

- **The operator/farmer** running a fleet of accounts on one Windows machine or a
  Windows VPS (often no GPU). Job: keep accounts online, farms/collects/rotates
  worlds, does not babysit each one.
- **The scripter** who wants Lua access to bots, tiles, inventory and packets
  without writing a whole client. Job: express a behaviour once, run it per bot.
- **The cautious operator** whose main fear is a ban. Job: separate exit IP per
  account, human-looking pacing, no login storms, a visible login budget.

The product is explicitly **not** a game client for a human to play: there is no
input focus for the game, no shop, no trade, and no chat client UI beyond a
per-bot spammer and console.

---

## 3. Business model and editions

- Editions are ordered `Free < Pro < Ultimate < Development`; the order is the
  permission model (`src/Core/Features.hpp`).
- Ten features gate behaviour: `core`, `scripting`, `single_bot` (Free);
  `automation`, `world_viewer`, `item_database` (Pro); `multi_bot`,
  `advanced_scripting`, `world_export`, `priority_support` (Ultimate).
- A license is a **signed envelope** `{"payload","signature"}`, RSASSA-PKCS1-v1_5
  over SHA-256; only the public key ships (`src/Core/LicenseKeys.hpp`). It carries
  edition, an optional `max_bots` cap and feature names.
- Activation: `POST <activation_url>/v1/activate` with a code, then heartbeats
  re-check entitlement and re-issue the envelope. Offline grace is **7 days**
  (`kOfflineLockSeconds`); past that the app stops.
- `max_bots` is a hard cap: the stricter of the license cap and the user's
  `bots.max_bots` (default 16) wins, and the error says which one bound.
- The license server is a separate Node/TypeScript/Fastify service with SQLite
  (`~/Desktop/Project/luminous-license-server`): codes, machines, sessions,
  session addresses, HWID history, notes, Discord login and a `/grant` admin path.
  Payment is manual. None of that ships in the client.
- Payments/pricing/fulfilment are **business decisions that do not exist in this
  repository**. The PRD must mark them as owner decisions, not as facts.

---

## 4. What exists today (verified engineering facts)

Everything below is implemented in this tree. Cite the file, not this brief, if
you need to be precise.

### 4.1 Platform, build, packaging

- Windows-only, x64. Hand-written `vs\*.vcxproj` (toolset `v145`, C++20, `/MT`,
  vcpkg `x64-windows-static`). **No CMake tree.** Only build: `Sylphie.sln`.
- Renderer **D3D11 with a WARP fallback** (hardware first, `D3D_DRIVER_TYPE_WARP`
  second) so a GPU-less VPS still draws. GLFW runs `GLFW_NO_API`.
- Fonts and the 18 tile atlases are **embedded resources** (`vs\Sylphie*.rc`);
  `items.dat` stays a file because the game updates it.
- `%LOCALAPPDATA%\Sylphie` is the storage root; `SYLPHIE_HOME` overrides it. A
  `config.json` **beside the exe** wins when that file exists (portable layout).
  Lua scripts live in `<exeDir>\scripts`.
- **The command line is gone**: every flag exits 2 with usage on stderr. There is
  no headless mode. (`docs/configuration.md` still has a "Command line" section —
  it is stale.)
- Release requires elevation (`requireAdministrator` manifest + a runtime token
  check with a message box); Debug is exempt so a developer can run it.
- Startup does not spend a login: saved bots load and stay stopped unless
  `bots.auto_start` is true.

### 4.2 Pages (8, `Ctrl+1..8`, `src/UI/UIChrome.cpp`)

| Page | Content |
| --- | --- |
| Bots | create form (Legacy / Google / Token), bot table, Start all, `N bots, N online, N in world, N logins/h` |
| List | fleet table (`FleetPanel`): ID, Name, Level, Ping, Status, Proxy, World, Position, row menu, statistics strip. Level/Gems render `-` because no packet carries them |
| Executor | Lua script list, editor, run/stop, hot reload, unsaved-buffer warning |
| Console | global log with the game's colour palette, per-bot filter, timestamps, Copy, Export, 5000-line default (`logging.ui_capacity`) |
| World | real sprites, click-to-walk, tile inspector, warp |
| Proxy | pool table: IP, Port, User, Password state, Country, Count, Socks5, HTTP, UDP, GT, Latency, Last check; per-row Test; routing modes |
| Switch | connect/disconnect every bot, with the **real** proxy path per bot |
| Database | `items.dat` status, game asset root + Browse/Apply, atlas count warning |

Bot detail (`BotDetailPanel`) is a card grid: Overview (Bot Information,
Movement, Preferences, AutoCollect), Session (per-bot proxy form, Apply /
Apply and reconnect), Automation (AutoFarm, AutoPlant, AutoFishing, action
pacing, chat spammer, world rotation, fleet modules), Logs (All / World / System,
plus a per-bot wire view with per-frame-type gates), and a world picture.

### 4.3 Login and session lifecycle

- The real four-step web handshake (`server_data.php` → dashboard → CSRF page →
  `login/validate` → `checktoken`), cookie jar, KLV hash, protocol 225 and game
  version 5.59 at the time of writing. **The version string goes stale**; a
  "Download Latest Version" answer means bump it.
- A 302 whose `Location` carries `token=` **is** the success case; the client must
  not follow it.
- A 403 from `server_data` is a per-host/IP block: the client retries the
  alternate host (`fetchServerDataWithFallback`). Every session path uses it.
- ENet login is a two-step conversation (`ServerHello` → `protocol|ltoken|
  platformID` text frame), optionally redirected once via `OnSendToServer`.
- A **process-wide login gate** serialises every web login and paces it: 3 s after
  a transient failure, 15 s from the third, 8 transient failures before giving up,
  60 s after a soft block, 3 soft blocks before giving up. The 60 s is load-bearing
  — an account soft-blocked and retried hard is locked for 24 hours.
- Credentials never enter `bots.json`: the Grow ID password, the ltoken and the
  proxy password live in `SecureStorage` under keys derived from the bot name.
- Three login modes: password, provider token (Google/Apple via WebView2, which
  presents the **mobile** platform triple `3,1,1`), and pasted ltoken. A phone's
  `save.dat` can be imported into a credential.
- A Google account with **no Growtopia account** stops on Growtopia's "choose your
  name" form; the pane fills it with a generated player-shaped name
  (`GrowIdGenerator`: two Pascal-case words + 2..99), submits once, reports the
  name back, and the bot is created with that name. Nothing connects until the
  user presses Start.
- Login **does not auto-warp**. The world-select menu is answered only when a
  world is pending (`Bot::pendingWarpWorld_`), which is what a `warp` sets. A
  tutorial refusal ("You must complete the tutorial first!") is recognised,
  logged, and clears the pending destination.
- One device identity (`rid`/`mac`/`wk`) per bot, generated once and persisted, so
  an account does not present as a new machine every session.
- Session health: `EnteringWorld` times out after 30 s; `action|log`, console
  ban lines and `action|logon_fail` are classified into a login hold and
  `BotState::Banned`; a closed socket ends the session; `action|request_token` is
  honoured once per session; reconnect is scheduled once per failure.
- A `Stop` pressed during a login cancels it and spends no attempt.

### 4.4 World, tiles, rendering

- World blob parser (layout identical to two independent references), 21 CBOR
  tile ids, unknown `extraKind` values abort with an error rather than guess.
- Tile actions are **two packets** (a `type=3` request, then a `type=0` State
  carrying `kTileChange|kPunch|kPlace`) and were verified against a retail-client
  capture (`docs/packet-capture.md`).
- Reach comes from `SetCharacterState` (0x14): `jump_count - 126`,
  `animation_type - 126`, measured from the **pixel** position, not tile centres.
  0x14 is mod state and is never read as a position.
- Dig/break a block over several attempts, with tile health on the world model.
- A* pathfinder with the octile heuristic at the right scale, no corner cutting;
  `reachable()` is a real four-way flood fill; a lock opens for its owner or a
  listed uid.
- Sprite renderer: sprite rects, neighbour connection variants, trees from the
  seed's own sprite fields, tinting, `flippedX`, bottom-up atlas rows, 4 px tile
  floor on the World page and fit-to-box on the bot detail picture, wheel scroll
  clamped at the world edge, click-to-walk a destination advanced one step per
  tick.
- Avatars composite the worn clothing slots; the **layer order is unverified**
  (see §7). A missing cosmetic atlas draws a stable-colour marker, which is
  correct, because cosmetic atlases are not embedded.

### 4.5 Automation

- One task at a time per bot (`AutomationManager`): `FarmingTask` (seed cycle),
  `ReplantTask`, `NoTileFarming`, `AutoCollectTask`, `AutoFarmTask` (composite,
  with a Chebyshev radius ring 1..5), `AutoFishTask` (a bite is a particle on the
  bobber tile), `ChatSpamTask` (per-bot rotation, its own stop, paced by the chat
  clock), `WorldRotationTask` (the bot's own `rotation_worlds`, indexed only after
  a warp actually went out).
- Presets registry composes tasks (`auto-farm` queues farm then collect; ordering
  is asserted).
- Fleet-aware modules run inside the tick with a shared `FleetState`:
  `collect` (bots claim different drops) and `spread` (two bots on one tile step
  aside).
- Only seeds (`isSeedItem`) may be planted; the seed in the bag is resolved at
  task start, not when the queue is built.
- Growth readiness uses `GrowthClock`: a seedling flag holds the tile until the
  seed's `growTime` has passed, with a 60 s stand-in when the catalogue has none.
- Action pacing: five clocks (Walk 500 ms, Tile 110 ms, Chat 900 ms, Inventory
  300 ms, Warp 3000 ms) plus jitter 0..250 ms, per bot, persisted, editable. A
  paced refusal is `Waiting`, never a failure, and never advances an index.

### 4.6 Proxying

- Per bot, outbound SOCKS5 for **both halves**: the HTTPS login and the ENet UDP
  session (UDP ASSOCIATE relay with two loopback sockets and a held-open control
  connection).
- **Fail-closed**: a configured proxy that cannot carry the session refuses the
  connect. No silent direct fallback anywhere.
- DNS resolves through the proxy (ATYP 0x03), not locally.
- Pool modes: `none`, `single`, `per-bot`; assignment `sticky` (default) or
  round-robin; entries down after 2 consecutive failures; credentials in
  `SecureStorage`; country lookup on demand.
- Health columns are TCP, HTTP, UDP, GT (game reachability), latency. **GT is on
  demand only**, because a periodic game session per proxy per interval is the
  login-storm pattern the login gate exists to prevent.
- Fleet start guard: `preflightStartAll(includePaused)` refuses a Start all that
  would log more than one **proxyless** bot in from this machine's IP. The rule
  uses `BotConfig::hasProxy()` (the socket, not the mode), and both fleet-start
  doors pass the set they actually start.

### 4.7 Scripting

- Embedded Lua with bindings for bots, world, tiles, inventory, players, files
  (sandboxed to `scripts/`), HTTP and events; both PRD-style globals
  (`onChat`, `onTileChange`, …) and `listen("chat")`; `bot:dialogReturn`,
  `bot:warp`, `addBot`, and the Lucifer-compatible layer installed only where a
  global is still nil.
- Script names are validated (no separators, no `..`, no reserved names) so a
  name cannot escape `scripts/`.
- `docs/scripting.md` documents the real surface, including honest no-ops. It is
  the reference an AI should read before promising scripted behaviour.

### 4.8 Core services

- `Core/AppContext` owns services; `TaskManager` runs HTTP/disk work; `EventBus`
  carries typed payloads and must be reached with `dynamic_cast`
  (`Bot/BotEvents.hpp` and `Core/EventBus.hpp` have the same tags and different
  layouts).
- `Logger` with severity floor (`isEnabled` is `level >= floor`), file + console
  sinks, and a bounded UI ring.
- `Update` checks a release manifest; `DiscordPresence` speaks the Discord IPC
  protocol directly, is silent when Discord is absent, and needs
  `discord.app_id` (empty by default: no placeholder id is compiled in).
- `CrashHandler` installs `std::terminate` only — no SEH, no minidump. A freeze
  leaves no artifact.
- `SecurityIntegrity` is a functional gate: a tampered build cannot create bots.

---

## 5. Hard constraints the PRD must carry

These are engineering requirements already enforced. A PRD that contradicts one
is wrong, not aspirational.

1. **Windows x64 only**, MSBuild only, no CMake, no headless mode, no CLI flags.
2. **Release always elevated.** Debug is exempt, deliberately.
3. **No dummy data, ever.** A number on screen must come from real state; an
   unavailable value is shown as `-`, `not in a world`, `not measured`, or an empty
   state. Do not specify invented levels, account ages, gems or KPIs.
4. **Never hand a `std::string` to an ImGui text widget** — `UIWidgets::textField`,
   `passwordField`, `textArea` copy in and assign back.
5. **`EndTable()` only when `BeginTable()` returned true; `EndChild()` always.**
   Getting this wrong is an intermittent abort.
6. **Never cache a widget/`shared_ptr` that the queue may have erased**; read live
   state (e.g. `hasTaskNamed`) instead.
7. **Threading:** workers never touch Lua or ImGui; they publish and the UI reads a
   snapshot next frame. No `.detach()` on a thread that touches a member.
8. **Fail-closed proxying** and credentials only in `SecureStorage`.
9. **Login pacing** (the numbers in §4.3) is a safety requirement, not a tunable.
10. **7-day offline license grace**, then stop. A refused heartbeat locks at once.
11. **Debug-only gate bypass** (`SYLPHIE_DEV_BYPASS_GATE`) must never ship.
12. **No unsolicited protocol answers.** A server push the client ignores needs no
    reply; answering one nobody asked for is a new packet, not a fix.

---

## 6. Decisions already made — do not reopen in the PRD

- A login does **not** put the bot in a world. Warping is a user action.
- A fleet start is refused above one proxyless bot; `startAll` and the UI pass
  different sets, on purpose.
- The login budget is **shown**, not enforced; no threshold is invented.
- The Google creation name is player-shaped, generated, submitted **once**, and
  only believed when the pane's script answered `submitted`. No retry loop, no
  captcha/TOTP automation.
- The local MITM/capture proxy is deleted (nothing listened on 127.0.0.1:18080
  any more); a bot's own packets are viewed through the existing wire log.
- Rejected as unimplemented, not to be promised: level, account age, auto-trash,
  legit mode, auto-rest mode, path check, auto ban, auto tutorial, per-tile health
  and owner, an online count.
- `runThread`, `addUbiBot` and Lucifer's `bot.auto_*` namespace are deliberately not
  ported. `ltoken` is treated as an opaque server token (the base64-wrapper claim
  is unproven and was rejected).
- Edition order `Free < Pro < Ultimate < Development` is the permission model;
  retired feature names (`proxy`, `packet_inspector`, `mitm`) are tolerated in old
  payloads and ignored.
- The heartbeat must ask the server even on a fresh service instance (it reads the
  code from storage), because a restored license used to never check in.

---

## 7. Unverified — the PRD must label these as open, not as delivered facts

Each of these is implemented and unit-tested but has never been observed against
the live system named:

- The live **"Get a GrowID"** form: selector match, name acceptance, token after
  submit. (Reaching it needs a Google account with no Growtopia account.)
- The final live world hop `SendMapData` → `InWorld`.
- A live `SetCharacterState` (0x14) arrival and the reach it reports.
- A live dialog (lock, vending machine) being read and answered.
- A live drop/trash confirmation, a live fish bite, a live collect.
- The avatar **layer order** (no reference decodes it; fix only against a
  screenshot of a real player).
- A `save.dat` token being accepted by the server (the two references disagree).
- The mobile platform triple opening a live token login end to end.
- A proxy carrying a **live game session** end to end.
- The redirected-ltoken identity fix succeeding live.
- A second heartbeat beat on the server's cadence (the first was proven, 63 ms
  after activation).
- `Stop` against a live login; proxy *Apply and reconnect* against a live session;
  the chat-spammer line reaching a live server.
- The Executor page freeze and the `WM_CLOSE` regression recorded in `TODO.md`
  §0 — re-check before repeating them as current defects.

Context, not a requirement: every account on the development machine was banned
(60 days, 2026-10-22). The evidence points at fleet/one-IP/direct routing, not at
any single packet.

---

## 8. Known engineering debt (verify each before citing it)

`AGENTS.md` §6 lists what was deliberately left open on 2026-10-19. Re-check it
against the tree; some may have been fixed since.

- `PlayerManager` hands out raw `const Player*` from a locked map.
- `EnetSocket` is used from the reactor, the ticker and the UI with no lock.
- `ConnectionSettings` / `session_` are written by a worker and read by the UI.
- Tile reads outside `World::readGuard()` in the pathfinder, walk and farm paths.
- A truncated `https://` response can be reported as success.
- `pipeInt`/`pipeUInt` accept a partial token and narrow without a range check;
  `http.get(url, callback)` ignores the callback; dead one-shot Lua timers are
  never collected; the Google pane's cancel flag is written and never read;
  SOCKS5 sends 16 zero bytes for a literal IPv6 target.

---

## 9. How work is verified here (put this in the PRD's "quality" section)

Build (the only build):

```powershell
& "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" `
  "Sylphie.sln" /p:Configuration=Release /p:Platform=x64 /m:4
```

Suites: `vs\GameTests.vcxproj`, `vs\ProtocolTests.vcxproj`, `vs\UITests.vcxproj`,
`vs\SmokeTests.vcxproj` (+ `vs\WorldViewTest.vcxproj`, a diagnostic).
`CoreTests` and `LicenseTests` have no runner project; they are run through a
throwaway clone of `ProtocolTests.vcxproj` with the source swapped.

Newest per-suite counts (no single day has all six; do not present them as one run):
GameTests **183** (2026-10-30), UITests **22** (2026-10-30), ProtocolTests **29**,
SmokeTests **41**, CoreTests **41** (2026-10-25), LicenseTests **25** (2026-10-27).

Traps worth writing into the PRD's quality section: build `SylphieEngine` before a
suite (a stale `.lib` makes a correct fix look broken); close a running
`Sylphie.exe` before linking; a member added to a header without a clean rebuild
is an access violation, not a compile error; `-m:4` maximum.

GUI verification has no headless mode: launch a Debug build against a throwaway
`SYLPHIE_HOME`, post `WM_CLOSE`, and fail on `imgui-error`, `[ERROR]`, `[FATAL]`.
Captures need `SetProcessDPIAware()` and must park the OS cursor with
`SetCursorPos` before posting clicks.

---

## 10. Rules for the PRD itself

1. Every number, limit and behaviour needs a source in this repository. If it has
   none, either drop it or mark it **owner decision needed**.
2. Label each requirement **Existing** (implemented, cite the module), **Unverified**
   (§7), or **Proposed** (new work). Never blur the three.
3. Requirements must be testable: state the observable result, not the intent.
4. Include explicit **non-goals** (no game client UI, no payment flow in the client,
   no Linux/macOS, no headless, no bypass of the game server beyond what the client
   already does).
5. Treat ban avoidance as a first-class non-functional requirement: one exit IP per
   account, pacing, no login storms, no identity churn.
6. Do not invent marketplace, pricing, SLA or support numbers. Ask (§12).
7. Do not promise anything in §6's rejected list, in `TODO.md` §1–§3 unless you
   verified it, or in the stale `docs/configuration.md` "Command line" section.
8. Where this brief and `AGENTS.md` disagree, `AGENTS.md` wins and the PRD should
   note the discrepancy.
9. Keep the PRD in English, matching the repository's docs.

---

## 11. Required PRD skeleton

1. **Summary** — one paragraph, plus what changes for whom.
2. **Problem and context** — the operator's real risks (bans, IP, login storms).
3. **Goals / non-goals** — with the non-goals from §10.4.
4. **Personas and jobs** — §2.
5. **Scope of this release** — the existing capability set (§4), one subsection per
   subsystem, each marked Existing.
6. **Functional requirements** — numbered, testable, grouped by subsystem; include
   the safety rules (§5) as requirements, not advice.
7. **Non-functional requirements** — platform, elevation, offline behaviour,
   performance envelope, logging/diagnostics, no-dummy-data, accessibility of the
   720x480 minimum window, fail-closed networking.
8. **Licensing and commercial model** — editions, caps, heartbeat, grace, server
   responsibilities, what the client does *not* do.
9. **Data and privacy** — what leaves the machine (license, proxy health, country
   lookup, update check, Discord presence), what never does (credentials, tokens,
   game account data).
10. **Risks and mitigations** — ban exposure, stale game version, proxy quality,
    license server outage, headless/GPU-less operation.
11. **Open questions and owner decisions** — §12.
12. **Acceptance criteria** — per numbered requirement, plus the verification
    section in §9.
13. **Roadmap** — only items that are (a) existing but unverified, or (b) explicitly
    approved by the owner; nothing from the rejected list.

---

## 12. Questions for the owner (ask, do not invent)

1. Price, currency and what each edition includes commercially (the feature map is
   fixed; the price is not).
2. Bot cap per edition (the client enforces whatever the license carries).
3. How the game version is tracked and how fast a stale version must be fixed.
4. How updates are distributed and signed (a signing step exists and currently
   fails without `ARVC_PFX_PASSWORD`).
5. Support channel and response expectations for `priority_support`.
6. Whether `world_export` and `priority_support` are actually sold today (the
   features are gateable; verify the UI before promising either).
7. Payment method and whether the client will ever show a purchase link.
8. Whether Windows-only and elevated-Release are permanent.
9. Ban policy: what the product promises (and refuses to promise) about account
   safety.
10. Whether a second fleet-wide feature set (shared `FleetState` modules) is in
    scope for this release.

---

## 13. Source of truth map

| Topic | File |
| --- | --- |
| Engineering record, newest decisions, traps | `AGENTS.md` (read the newest blocks first) |
| Work state (stale) | `TODO.md` |
| Layering, ownership, threading | `docs/architecture.md` |
| Config keys (ignore the "Command line" section) | `docs/configuration.md` |
| Wire protocol, note format | `docs/protocol.md`, `docs/GROWTOPIA PROTOCOL.md` |
| Retail-client packet capture evidence | `docs/packet-capture.md`, `docs/captures/` |
| Lua surface | `docs/scripting.md` |
| Update mechanism | `docs/updates.md` |
| Login, proxy, pacing, license | `AGENTS.md` §5.9–§5.19 |
| Feature/edition map | `src/Core/Features.{hpp,cpp}` |
| Test suites and counts | `tests/`, `vs\*Tests.vcxproj` |
