# TODO

Working list for this repository. `AGENTS.md` covers how the tree is shaped and
which formats are verified; this file is only "what is done, what is half done,
what is next", so it is the first thing to read when resuming.

Last updated: 2026-10-27.

---

## 0. READ FIRST — open regressions on the current working tree

The tree has **27 modified + 6 untracked files that are NOT committed**. Two
problems are open on it, and neither is explained yet. Do not build more work on
top without deciding what to do with them.

### 0.1 The Executor page freezes the whole app (REPRODUCED, unexplained)

Opening the Executor page (`ScriptPanel`) hangs the window. Reproduced by
forcing `page_ = Page::Executor` as the start page and running Debug with
`SYLPHIE_DEV_BYPASS_GATE=1` and `SYLPHIE_HOME` pointed at a scratch directory:

- `Responding=False`, and **CPU delta 0 s over 3 s**. The frame thread is
  **blocked**, not busy. This rules out every "expensive loop" candidate —
  `parseLuaDiagnostics`, `ScriptEditor::rebuildLines`, and the
  `font->CalcTextSizeA` loop in `columnToOffset` would all burn CPU, not idle.
- The freeze still happens with an **empty `scripts/`** (zero scripts), so it is
  not a running script and not `infos()` returning rows.

Strongest lead, and it violates a rule already written in `AGENTS.md`
(§Threading): `LuaManager::attachToBus()` (`src/Scripting/LuaManager.cpp:453`)
uses `bus_->subscribe(...)` — **immediate**, not `subscribeDeferred`. Immediate
handlers run on the **publishing** thread (`Core/EventBus.hpp:9`). The publisher
is the bot tick thread (`BotManager::startTicking`, `src/Bot/BotManager.cpp:436`).
So `forwardEvent` (`LuaManager.cpp:631`) → `all()` (takes `mutex_`) →
`emitToScript` → **runs Lua on a worker thread**. The frame thread also takes
that same `mutex_` from `ScriptPanel::draw` via `infos()` / `find()`. Two
threads, one mutex, one of them running Lua — a classic deadlock shape.

**Caveat, do not skip it:** the empty-`scripts/` run also froze, and with an
empty map the body of `forwardEvent`'s loop never executes. So this candidate
cannot be the only cause. A second factor is still unfound.

Blocked on **tooling**: this machine has no debugger at all — `procdump`, `cdb`,
`windbg`, `dotnet-dump` are all absent — and the Windows `CrashHandler` installs
only `std::terminate`, no SEH and no minidump, so a freeze leaves no artifact.
Without a stack, more code changes are guesses.

Two ways forward, pick one:

1. Install a debugger (`winget install Microsoft.WinDbg`, or put `cdb.exe` /
   `procdump.exe` on `PATH`) and capture the blocked frame thread's stack.
   One shot, real answer.
2. Debug-only breadcrumbs in `ScriptPanel::draw` around each call (`infos`,
   `find`, `beginPanelPage`, `drawList`, `drawEditor`) plus a thread id in the
   log, then read the last line before the freeze. Slower, names the *call* not
   the *lock*, needs no install.

### 0.2 The app ignores WM_CLOSE (open)

While testing 0.1, posting `WM_CLOSE` to all four top-level windows of the
process left it running. The first smoke run of the session (before the `#19`
change below) exited 0 on `CloseMainWindow()`, so this may be a regression.
Unexplained. Related symptom seen once: `0xC0000005` at ~14 s.

---

## 1. Binary hardening (`app-protector`) — status

Master plan, all 192 answers and the reconstruction live in
`C:\Users\Oka\Desktop\Project\app-protector`:

- `docs/protection/DECISIONS.md` — every Phase 0 answer with Confidence,
  §Final resolutions, §Conflicts, §PARKED, §PHASE 0 EXIT SUMMARY.
- `docs/protection/RECON.md` — binary identity (SHA-256, PE), asset map A1–A6,
  constraints C1–C20, numeric budget, §15 open questions, §16 scope.
- `PRD.md`, `INTAKE-QUESTIONNAIRE.md`.

Phase 0 is **closed** (12/12 rounds, 192/192 questions, exit checklist §3.5
full, `Ready for M1: YES`).

Agreed scope is the **minimal maintainable** one, not the 17–24 dev-week
program. Progress against it:

| Item | State |
| --- | --- |
| Layer 0, full (#1–#3) — instance guard `Local\Sylphie.Instance.0/.1` exit 3, elevation | **done** |
| Embed 18 `.rttex` atlases; runtime download removed | **done** (not hardening, but a distribution prerequisite) |
| M1 #19 — multi-consumer license gate | **~80%: code landed, build exit 0, NOT verified.** Open regression 0.2 may be from it |
| M1 Q5 — read the real IAT with `dumpbin /imports` | **not started** |
| M1 Q6 — weekly monitoring procedure for "no public crack in 6 months" | **not started** |
| `/guard:cf` + `/sdl` | **not started.** `DllCharacteristics 0x8160` still has `GUARD_CF` off |
| Self-signature check (#R6.Q8) | **not started** |
| Layer 5 (#32 / #33 / #35 / #37) | **not started** |
| String encryption (#4) | **not started** |
| Small VM (#28 / #30 / #31) over 6–20 cold functions A1–A4 | **not started** |

Honest landed-and-verified estimate: **~15–20%** of the agreed minimal scope.
`#19` adds ~5% that is landed but must not be counted safe until verified.

Explicitly **out of scope** (superseded or parked): anti-dump suite, groups F/G,
per-build ISA permutation, any T3 claim, the full program. Threat tier target is
T1 full, T2 partial, T3 **not reachable** (reasoned in `RECON.md` §13).

### 1.1 What `#19` actually changed (so it can be judged or reverted)

- `src/Core/License.hpp` — `isActive()` now returns `active_`, not
  `status_ == Active`. `active_` is written only by `evaluateVerdict()`.
- `src/Core/License.cpp` — new `evaluateVerdict()` recomputes the verdict from
  independent facts: `status_ == Active` **and** the monotonic deadline not
  passed **and** the machine binding still matching. Called from `activate()`,
  `refresh()`, and `deactivate()`.
- `src/Core/Application.cpp` — the ~10 s integrity re-check still runs in
  `Application::tick` (lines 390–400). The planned `context_.license.refresh()`
  next to it was **added then removed again** until bug 0.1 is closed.

The planned runtime probe (recompute on the integrity cadence) is therefore
**not wired**. When 0.1 is fixed, re-add `context_.license.refresh()` inside
that `if (now >= nextIntegrityCheckMs_)` block and re-verify — it is the half of
`#19` that catches a running patch, and without it only the startup check holds.

---

## 2. Completed this session (verified, awaiting commit)

Per `AGENTS.md`: four suites have runners now
(`vs\{GameTests,UITests,ProtocolTests,SmokeTests}.vcxproj`, per `AGENTS.md` §1),
so "verified" means those suites are green **and** a Debug smoke run with
`SYLPHIE_DEV_BYPASS_GATE=1` against a scratch `SYLPHIE_HOME` reads a clean log.
Suites that have no runner project (`CoreTests`, `LicenseTests`) still need a
throwaway copy of `vs\ProtocolTests.vcxproj` with its source swapped.

- **World view: scroll, fit, players (2026-10-22).** One knob,
  `WorldCanvasState::minTilePixels`: 4px floor on the World tab (a bigger world
  overflows and the **wheel** scrolls it, clamped by the pure
  `WorldCanvas::scrolledOffset`), 0 on the bot detail page (shrinks until the
  whole world fits top-to-bottom). `zoomFactor` and `WorldPage`'s per-bot
  `Camera` deleted — nothing wrote them. `drawCharacter` composites worn
  clothing slots again (`kDrawOrder`), marker only as fallback.
  Debug + Release clean; smoke 0 `imgui-error`/WARN/ERROR/FATAL.
- **Growtopia text colour codes (2026-10-22).** `src/Game/Text/ColorCodes.*`
  (27-code palette, `colorRuns`) + `UIWidgets::growtopiaText` with hand-rolled
  wrapping; painted in `BotDetailPanel::drawLogs` **and** in the Console page's
  message column. `ColorCodes::colorStripped` is the one way to get the drawn
  text — every log filter, Copy and Export uses it, because matching the raw
  record searches backticks the user cannot see. `growtopiaText(text, base,
  maxWidth)` returns whether it cut, so a one-row table cell clips with `...` and
  tooltips the full line. GameTests 164/164 (5 `ColorCodes.*` cases incl.
  `strippedIsWhatTheViewShowsAndWhatAFilterMustMatch`), UITests 19/19
  (`GrowtopiaText.aClippedMessageStaysOneRowAndReportsTheCut`).
- **Suites green 2026-10-22 (evening): UITests 19, GameTests 164, ProtocolTests
  29, SmokeTests 34 — 0 failed.** `CoreTests`/`LicenseTests` were not re-run and
  no code they cover changed.
- **License server vocabulary (2026-10-22).** `proxy`, `packet_inspector` and
  `mitm` removed from `FEATURE_NAMES` + every tier list in
  `src/domain/tiers.ts`, from the README tier table and from the Premium/VIP
  blurbs in `src/domain/pricing.ts`, so `featuresFor(tier)` is exactly the
  client's ten names. `unit-domain.test.ts` 23/23,
  `integration-legacy-activate.test.ts` **13/13**. Fixing the last one was a real
  defect: `revokeOthersForLicense` binds `id <> $4` against a `uuid` and
  `src/services/internal.ts` passed `''` for `keepSessionId`, so Postgres threw
  `22P02 invalid input syntax for type uuid: ""` and a Discord revoke did not
  revoke (SQLite hid it). The parameter is `string | null` now, predicate
  `($4::uuid IS NULL OR id <> $4)`; pass `null` for "keep nothing". The server's
  suite is still **not green on this machine** — 166 tests, 132 pass, 34 fail —
  and all 34 are in `integration-auth.test.ts` (10) and
  `integration-deposits.test.ts` (24), both unrelated and both carrying other
  people's uncommitted work. Left alone.

- **Per-bot settings over Lua (2026-10-27, implemented — suites green).** Every pacing/farm settable from the Automation tab is now a Lua
  door in `src/Scripting/Bindings/BotAPI.cpp`, all through the same one-door
  write the UI uses (`Bot::setPacing` / `setAutoFarmSettings` /
  `setCollectRangeTiles`, then `BotManager::save()`), so `bot:walkms(500)`
  persists in `bots.json` exactly like the slider:
  `bot:walkms/tilems/chatms/dropms/warpms/jitterms(ms)` (ranges are the sliders'
  own: walk 0..3000, tile 0..2000, chat 0..5000, drop 0..2000, warp 0..30000,
  jitter 0..2000; out-of-range is **refused** with `false, message` naming the
  ceiling, not clamped; `dropms` is the Inventory clock the UI calls
  "drop / wear"), `bot:pacing()` returns the config's own keys, and
  `bot:autofarm(true|false)` is the AutoFarm card's **Enabled** switch from Lua —
  queues the composite `auto-farm` task (refuses without a world), off cancels it;
  disabling when nothing runs is success. `bot:autocollect(bool)`, `bot.auto_farm`
  (read-back = the queue), `bot.auto_collect` and `bot.collect_range` (1..5,
  refused outside) are the config-level writes. Two read-back lies fixed
  (`botIndex`): `auto_collect` was reporting "an automation object exists", and
  `collect_range` was hardcoded `1`; both read their real values now. Tests:
  `BotApi.pacingSetterChangesTheBotAndPersists` and
  `BotApi.autofarmTogglesFilterAndRange` in `tests/ScriptingTests.cpp`
  (`SmokeTests` binary) — persistence is pinned through `bots.json` with
  `Storage::setDefaultRoot` (first test to set it; it resets to `""` after).
  Docs + `all-api.lua` (both copies) updated. Debug builds verified:
  `SylphieEngine`, `SmokeTests`, `GameTests` clean Debug with only the
  pre-existing `C4100`/`C4005`/`C4834` warnings; **SmokeTests 43/43** and
  **GameTests 180/180**, 0 failed. `WorldBuilder` moved out of GameTests into
  the shared `tests/WorldBuilder.hpp` so the two suites' bot fixtures build
  worlds from one definition.

- **License heartbeat after a relaunch (2026-10-27, fixed — LicenseTests 25/25
  + live end-to-end).** The first live run against the localhost server
  activated the license and then sent **zero** `POST /v1/heartbeat` in 336 s:
  `Application::maybeHeartbeatLicense` builds a fresh `LicenseService` per
  beat and a fresh instance's `code_` is empty (`restoreStored`/`signIn`
  filled it only on their own instance), so `heartbeat()` returned
  "still active" silently at its pasted-envelope branch. `heartbeat()` now
  reads `kCodeStorageKey` when `code_` is empty — the read `extendWithKey`
  already did. New test
  `License.aHeartbeatWithoutARestoreStillAsksTheServer` (fresh instance beats,
  `heartbeatCalls() == 1`); live rerun: activation → heartbeat 200, 63 ms
  apart. Full write-up: the `Finished as of 2026-10-27` block in `AGENTS.md`.

- Bot detail has 7 tabs (`Overview | Session | World | Inventory | Players |
  Automation | Logs`), `drawTabRow` wraps automatically.
- Radius grid auto-collect (`collect_range_tiles`, 1..5, default 3) and
  place-and-break (`place_break_up_tiles`, 0..2, default 2).
- `HttpClient` body truncation fix (TLS record boundary).
- 3 renderer bugs fixed → `789 real sprite, 0 flat block`.
- **Corrected 2026-10-22:** avatar cosmetics were *not* kept removed — the
  compositing is restored and the marker is only a fallback (see below).
- 18 atlases embedded via `vs/SylphieAtlases.rc` + `src/UI/Render/EmbeddedAtlases.{hpp,cpp}`
  (3 189 778 bytes).
- Runtime atlas download removed entirely (AssetDownloader, splash, state,
  `assets.tile_base_url`); grep for leftover symbols = 0.
- Instance guard in `src/main.cpp:47-91`, called at `127-138`.
- Font staging `StageFonts` (copy-only) runs in Debug and Release.
- `kOfflineLockSeconds` 1800 → **604800 (7 days)** in
  `src/Network/LicenseService.hpp`; comment + `AGENTS.md` §5.19 synced.
- Phase 0 correction: send size is **20.22 MB**, not 14.81 MB (`items.dat`
  5 670 997 bytes ships too).

**Uncommitted.** 27 modified + 6 untracked. Commit the verified block above
before starting new feature work (`#19` reverted or kept aside — decide with
0.1/0.2).

---

## 3. Held, awaiting a decision or a shared session

- **AutoFarm 10-checkbox panel + storage + Magplant.** Held pending a packet
  debug session with the owner.
- **Q4 remainder — scope of the Lua API restriction.** The owner has said
  `addBot` **stays** in the Lua surface. Which *other* bindings to restrict is
  still undecided. Note the open attack surface: a script in `scripts/` can call
  internal APIs, so a lazy attacker may only need to write a script.
- **Updater wants to run without signing.** Risk: RCE as administrator. Recorded
  recommendation: require signature verification with the RSA key in
  `src/Core/LicenseKeys.hpp` before enabling it.

---

## 4. World renderer — not finished

Carried over from `AGENTS.md` §5; listed here because `AGENTS.md` says to read
this file first.

1. **`tiles_page1.rttex` is not required and tiles are not flat blocks**
   (corrected 2026-10-22). The eighteen `tiles_pageN.rttex` are **embedded**
   (`vs/SylphieAtlases.rc` + `src/UI/Render/EmbeddedAtlases.{hpp,cpp}`), and
   `AtlasTextures::decode` uses the embedded copy whenever `resolvePath` finds no
   file. Measured through `tools/worldview` on the real catalogue: **45009/45009
   tile layers real sprite, 0 flat block**. The tree composite path is verified.
   What is still unverified is a live world blob from the server (item 5).
2. **Avatar layer order is unverified**, documented as such rather than guessed.
   The clothing-slot compositing itself is **restored** (2026-10-22) — it was
   "removed → marker + name" and is not any more. `WorldCanvas::drawCharacter`
   composites `kDrawOrder` back-to-front and falls back to the per-bot marker for
   `blocksOnly`, an empty avatar, or a cosmetic atlas that is not on disk
   (cosmetic pages are not embedded). Only the **order** is unconfirmed.
3. Door/lock open-closed state is not resolved for rendering. Deliberately
   skipped: the wire data was never verified against a capture.
4. Palette is graphite, not the violet of PRD2 §6.2 (owner's request). All of it
   lives in `src/UI/UITheme.hpp`; the one external override is the config key
   `appearance.accent`. Remaining §6.3 motion (toast slide-in, list
   expand/collapse) is not done.
5. **World entry is coded but not verified live end-to-end.** The chain
   `enter_game` → `join_request` → inventory → `OnRequestWorldSelectMenu` →
   `join_request` → `SendMapData` → `InWorld` is implemented and each piece is
   grounded in the references, but the final hop has not been observed live. See
   `AGENTS.md` §5.5d before touching it.

---

## 5. Next move

1. Decide 0.1 / 0.2 (debugger, or breadcrumbs). Nothing else should build on the
   current tree until the freeze is explained.
2. Commit the verified block in §2.
3. Then feature work (owner wants to add features next).
