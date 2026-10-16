# AGENTS.md

Guidance for coding agents working in this repository. `README.md` covers
usage, `CONTRIBUTING.md` covers style and commit rules, `docs/` covers design.
This file only records what you cannot infer from those.

**If you are resuming the world renderer work, read `TODO.md` first.** It has
the exact list of what is done, what is half done, and what is next.

**Before touching login, proxying or licensing, read section 5.10 onwards.** It
records how the real IP leaks, why a login loop locks an account for 24 hours,
and which parts of the SOCKS5 relay break in which way. Those are the expensive
facts; they are not visible from the code and they are not inferable from the
references.

**Newest work is the block "Finished as of 2026-10-14" just below §0.** It lists
the Google/WebView2 login, the ltoken-only path, Lua `addBot`, the
scripts-beside-the-exe change, and the Add-bot / Switch / Console UI fixes, each
with the file to open. Read it before touching the bot-creation form, the Switch
tab, the inventory parser, or anything WebView2. Two standing traps from this
session: `SYLPHIE_DEV_BYPASS_GATE` is the only way to see a page without a
license (Debug only), and a `BeginTable` given more height than the window has
returns false and silently drops its whole contents — that is what hid the Add
bot form for a while.

**THE COMMAND LINE IS GONE (2026-10-13).** The owner removed every flag:
`--headless`, `--exec`, `--world`, `--no-proxy`, `--no-bots`, `--no-scripts`,
`--config`, `--root`, `--set`, `--version` and `--help` are all rejected, and
`Sylphie.exe <anything>` exits **2** with usage on stderr. There is no exception
for CI.

This was decided because PRD v0.2 §3 requires the app to *always* run elevated,
which rules out a headless mode a job could drive without a UAC prompt, and the
owner preferred removing the automation flags over granting an ADM-4 exemption.
It also overrides PRD v0.2 §6 (F-1/F-2, the portable folder) — **no portable
folder was added**; the storage root stays `%LOCALAPPDATA%\Sylphie`.

Three consequences that are easy to get wrong:

1. **`SYLPHIE_HOME` still works and is now the only override.** It is an
   environment variable, not a flag, and `Storage::defaultRoot()` checks it
   first. Every test run in this file that used `--root <copy>` must now set
   `SYLPHIE_HOME=<copy>` instead, or it will write to the real profile.
2. **`main.cpp` sets `startProxy`/`startBots`/`loadScripts` explicitly.**
   `StartupOptions::startBots` defaults to **false**, and `main.cpp` used to
   derive it from `--no-bots`. Inheriting the default silently skips the entire
   saved-bot path, including the "loaded and NOT started" message.
3. **`main.cpp` is the only translation unit in the app project**
   (`vs/Sylphie.vcxproj:20`), so `SYLPHIE_REQUIRE_ELEVATION` is defined for it
   alone.

**Elevation (PRD v0.2 §3, ADM-1/ADM-2/ADM-3), and the Debug exemption.** Release
carries `UACExecutionLevel=RequireAdministrator` in `vs/Sylphie.vcxproj`, and
`main.cpp` re-checks the process token at startup and exits 1 with a
`MessageBoxA` if it is not elevated. The message box is deliberate: the exe uses
the Windows subsystem, so there is no console and a `stderr` line would be
invisible to exactly the person who needs to read it.

**Debug builds are exempt from both** — no manifest, no runtime check. That is a
deliberate owner decision, not an oversight: this repo has **no working test
runner** (see section 0), so launching the app and reading its log is the only
verification available. A Debug build that refused to start would leave nothing.
Release — the artifact that is sold — is unaffected. Keep the two in sync: if you
change one, change the other, or Debug becomes unusable (it fails with exit 1 and
no log) or Release becomes unelevated.

Two consequences of elevation that are implemented (PRD v0.2 ADM-6/ADM-7):
opening a link goes through **`explorer.exe <url>`** rather than a bare
`ShellExecute`, so the browser does not inherit the elevated token
(`UIManager::openExternalUrl`); and the asset-root field on the Database page has
a **Browse…** button (`UIWidgets::pickFolder`, an `IFileOpenDialog`) because
Windows blocks drag-and-drop from a normal-integrity Explorer onto an elevated
window (UIPI).

Verified: Release refuses to launch from a non-elevated shell
(`The requested operation requires elevation`), the Release manifest contains
`requireAdministrator` while the Debug one does not, every old flag exits 2, and a
Debug run honours `SYLPHIE_HOME`, loads the saved bot and does not connect.

====================================================================
=Also finished as of 2026-10-13 (PRD v0.1 §5 and §12):

- **The Settings page is gone and Console is a page of its own.** `Page::Settings`
  is out of the enum, `SettingsPanel.{hpp,cpp}` is deleted, and the number row is
  `Ctrl+1..8` in navigation order with `kShortcutPages = 8`. `Executor` no longer
  hosts Console as a second tab; its *Console* button sets
  `PanelContext::requestPage` instead, which UIManager resolves after the frame
  draws.
- **The navigation rail has a real footer** (`NavFooter` → `NavResult`):
  `v0.1.0 · development`, an update indicator that is clickable when a check is
  possible, the license summary (licensee, bot cap, offline-grace warning),
  *Sign out*, and the `bit.ly/LuminousHub` link with the full URL in the
  tooltip. `UIManager::openExternalUrl` goes through `ShellExecuteA`, not a
  shell-out to a browser binary.
- **`LicenseDialog` is the replacement for the Settings page's license
  section.** It is a popup, not a tab, and it keeps both paths the gate does not
  have: redeeming a different code, and pasting an envelope for an offline
  install.
- **`signedIn_` is derived from `AppContext::license.isActive()` every frame**,
  OR'd with the gate's own flag. Reading only `loginState_.signedIn` left the
  gate stuck after a popup redeem, because the popup never goes through
  `LoginController`. The heartbeat refusal clamp still runs after this, so a
  revoked license wins over both.
- **`assets.game_asset_root` moved to the Database page** as a *Game assets*
  section showing the resolved root, the atlas directory, the real atlas count
  and a warning when it is zero (which is what makes every tile a flat id
  block). Applying it sets `PanelContext::requestAssetReload`; UIManager
  re-probes and empties the cache, because a panel cannot own a GL texture
  cache.
- **The Console page has a timestamp column and a line limit.** The limit reuses
  the existing documented key `logging.ui_capacity` (default raised 4096 →
  5000) rather than adding a second key that could disagree with it, and is
  floored at 100 in both the config read and the toolbar, because a zero would
  turn the ring buffer off.
- **Bots can warp** (`F-34` follow-on). `Bot::warp(world, remember)` is the
  user-facing form of `joinWorld`; it refuses unless online, refuses the world
  the bot is already in (`BOT_ALREADY_IN_WORLD`), rides a new `ActionKind::Warp`
  pacer clock, and cancels automation. Reachable from the World page toolbar,
  `bots warp <id> <world>` / `bots warp all <world>`, and Lua `bot:warp(name)`.
  See section 5.14b.
- **`WorldRotationTask` no longer warps ungated.** It called `joinWorld`
  directly — bypassing the pacer — and advanced its index *before* the request
  was known to be out, so every refused world was silently skipped. It also sent
  a redundant join on start. All three fixed.
- **The Console is a real multi-bot console** (PRD C-2, C-3, C-4, C-6, C-10).
  `LogRecord` now carries `botId`/`botName`, the page filters to one bot, tags
  every line `[#12 lamla]` with a stable per-bot colour (golden-ratio hue step
  on the id, so a bot keeps its colour across a rename), has Copy and
  Export that share the view's filter, stops auto-scrolling when the user
  scrolls up with an explicit "Jump to latest", and draws through
  `ImGuiListClipper` so only on-screen rows cost anything.
- **Script names are validated (PRD E-5).** `LuaManager::validateScriptName` is
  the single rule set — no separators, no `..`, no control characters, nothing
  Windows-reserved — and it is called from `registerScript`, `loadScript`,
  `saveScript` and `duplicateScript`. It matters most in `saveScript`: a name of
  `../../config/sylphie` would otherwise create a file outside `scripts/`. The
  panel calls the same function, so the New button's disabled reason and the
  manager's refusal cannot drift apart.
- **The Executor warns about unsaved work** (PRD E-10, E-13). Switching scripts
  with a dirty buffer asks (Discard / Save and open), the buffer shows
  `*unsaved`, and Run on an unsaved buffer says in the status line that it ran
  the file rather than the buffer.

**Verification used for the above** (this machine has no test runner — see
below): MSBuild Release + Debug, then repeated launches against a copy of the
real app root, including deliberately small windows (`720x480` is the documented
minimum) because the table-clipping path that caused the `EndTable` abort only
fires at some sizes. 10/10 Debug and 10/10 Release clean at the default size,
8/8 clean across the resize set.

**The CMake tree cannot be configured on this machine**: the whole `cmake/`
module directory is absent (`SylphieCompilerOptions`, `SylphieThirdParty`,
`SylphieTargets`), so `cmake -S . -B build` fails at `include(SylphieTargets)`
and no test binary is produced. The VS solution is the only working build, and
`vs\SylphieTests.vcxproj` builds no binary either, so **the test suites cannot be
run here at all** — this was true before any of the above changed. Verify UI
work by building Release and reading the log; do not claim a suite passed.

====================================================================
=Finished as of 2026-10-14 (session summary — read this first)
====================================================================

Everything below was built (Debug + Release clean) in a long session. Much of it
is **not** covered by the test suites (which cannot run here), and several items
were only verified by *file-probe instrumentation* during a live run, not by
tests. Where a thing is unverified, it says so.

**Debug gate bypass (dev tool, read this before UI work).** `UIManager::renderFrame`
reads `SYLPHIE_DEV_BYPASS_GATE` **in non-NDEBUG builds only** and skips the license
gate when set. Release is unaffected (compiled out). This exists because the
machine has no license, so without it the app never leaves the gate and no page
(`drawPage`) is reached — every UI smoke run in this repo should set it:
`$env:SYLPHIE_DEV_BYPASS_GATE="1"`. **Do not ship anything that relies on it.**

**WebView2 Google sign-in (PRD2 §7.6 follow-on, owner-approved).** A bot can sign
in with a Google account instead of a GrowID+password, and log in from the
resulting ltoken.
- SDK vendored at `third_party/WebView2/` (headers + **static** loader
  `WebView2LoaderStatic.lib`, 13.8 MB, no DLL to ship). Wired in
  `vs\SylphieUI.vcxproj` (`SYLPHIE_HAVE_WEBVIEW2` define + include dir) and
  `vs\Sylphie.vcxproj` (link). The static loader needs `advapi32.lib ole32.lib
  oleaut32.lib user32.lib shlwapi.lib` — already in the link line.
- `src/UI/Login/GoogleSignIn.{hpp,cpp}` — its **own Win32 window + message loop on
  a worker thread** (GLFW's loop must not be blocked). `start(url, email, password)`;
  worker runs, UI polls `result()`. Non-Windows / no-SDK build compiles to a stub
  that reports "no WebView2 support".
- Flow: fetch the live Google URL from the dashboard (`optionChose('Google')`),
  open the pane, auto-type the email (CDP `Input.insertText`, not `value=`, to look
  like typing), click **Next** (`#identifierNext button`, fallback submit), and
  only when the **password page has actually loaded** (URL contains
  `/challenge/pwd`) type the password and click Next again. A blind timer used to
  race the page load; do not reintroduce one.
- **The account chooser is handled** (`chooseAccountOrAddNew`): once a Google
  session exists, `prompt=select_account` lands on a page whose rows are
  `[data-identifier]` and which has **no email field**, so the old code left the
  pane sitting there until the user closed it. It clicks the typed email's row
  when it is listed, otherwise the last `div[role="link"]` without a
  `data-identifier` — that is "Use another account", located structurally because
  its text is translated. With no email typed it does nothing (the sign-in is the
  user's). `tools/check-google-chooser.mjs` runs the script text extracted from
  the C++ against a fake chooser DOM: `node tools/check-google-chooser.mjs`, 4/4.
- **Token contract (VERIFIED live 2026-10-14):** the Growtopia web login after a
  Google sign-in returns a JSON **body**:
  `{"status":"success","message":"Account Validated.","token":"<base64>","accountType":"google","accountAge":2}`.
  The ltoken is the `"token"` field, **not** a cookie. `scrapeTokenFromPage` reads
  `document.body.innerText` and extracts it (unescaping `\/`); the cookie store is
  only a fallback. The pane closes on a captured token. If it ever hangs open
  again, the body scan is the first thing to check.
- The Google password is typed then `SecureZeroMemory`'d; it never enters
  `bots.json`. Manual 2FA/captcha is the user's job in the pane — there is **no**
  TOTP or captcha automation and none should be added without the owner.

**ltoken-only login path.** `BotCredentials::ltoken` + `tokenOnly()`;
`BotConnection::connect` skips the password handshake and goes straight to ENet
(still fetches `server_data` for host/port; the login gate is not used because no
web login happens). `BotConfig::ltokenKey` (a SecureStorage key, never the token)
is persisted in `bots.json`. `BotManager::createFromToken(username, ltoken, cfg)`
stores the token and creates the bot. Entry points: the Add-bot form and Lua
`addBot`.

**Lua `addBot(details)`.** Global registered in
`src/Scripting/Bindings/UtilAPI.cpp`; `details = {name=, ltoken=}` (rid/mac/wk
accepted but unused — the token already carries identity). Calls
`createFromToken`; returns the id or nil+error. `ScriptContext` gained a
`bot::BotManager* bots` field (filled in `LuaManager::buildContext`). A token-list
importer script can `addBot` then `sleep`.

**Scripts folder beside the exe.** `LuaManager` sets `scriptsDir_` to
`<exeDir>/scripts` (via new `Storage::executableDirectory()`), **not** under
`%LOCALAPPDATA%`. `scanScriptsDirectory` creates it on start. Fallback to the
storage root when the exe dir cannot be resolved. The old AppData `scripts/`
folder is **not** migrated automatically.

**Add-bot form rebuilt** (`BotsPanel::drawCreateForm`): login method is a
**combo** (Legacy / Google / Token), only the chosen method's fields show.
GrowID is **optional** in Google/Token modes (falls back to the email or a
derived name). **The whole sidebar used to be invisible** — root cause, and the
fix, are worth knowing:
- The page child was opened with an explicit `GetContentRegionAvail()` size and
  the split was a `BeginTable` given a **forced-minimum** height larger than the
  available room. `BeginTable` then clipped → returned **false** → neither the
  list nor the sidebar drew at all (looked like "Add bot is missing").
- Fix: `beginPanelPage("bots")` (auto-fill), split table height =
  `max(avail.y - 4, 16 lines)`, both cells hold `BeginChild(0,0)`, page child is
  scrollable. The two-column layout is a **table**, not two stacked children — two
  full-height children do not work (the second clips away).

**Switch tab rebuild** (`SwitchPanel.{hpp,cpp}`): migrated to the shared
`DataTable`; toolbar button widths from `CalcTextSize` (the old fixed 130px cut
"Disconnect all" to "Disconnect a"); new **Proxy** column showing the **real**
connection path, not the config. `BotSnapshot` gained `socks5` + `activeProxy`
(from `connection().settings()`, i.e. reality). `src/Bot/BotProxyStatus.{hpp,cpp}`
is the one place the states are resolved: `ProxyLinkState{NotConnected, Proxied,
Direct, ProxyDown}` + `resolveProxyStatus(snapshot, pool)`. **ProxyDown is never
shown as Direct** (fail-closed, F-24). Password never enters the status struct.

**Console / footer / header / textbox fixes.**
- Header no longer shows the status line `sylphie | bots 0/1 | proxy stopped …`
  (`UIManager::renderFrame` passes an empty status to `drawHeader`).
- The page label in `drawHeader` is now **centred**.
- Console column widths (timestamp/bot/level/subsystem) were too narrow and the
  subsystem overflowed into the message; widened and the subsystem is now
  ellipsised. Console is already realtime via `CallbackLogSink`.
- Footer line step now matches the block height (`FontSizeBase + ItemSpacing.y`).
- Textbox contrast: `UITheme.hpp` `surfaceOverlay` raised (#19122A → lighter) so
  frames no longer blend into the panel.
- Database page: the resolved root / atlas dir / atlas count rows are hidden
  (only the "no atlases, tiles render as blocks" warning stays); the field +
  Browse + Apply remain.

**Inventory `ModifyItemInventory` fix (real bug).** `SendInventoryState` is a blob
(`u8, u32 size, u16 count, [u16 id, u8 amount, u8 flag]`) — parser was already
correct. But `ModifyItemInventory` was being fed to the **same** blob reader,
which is wrong: it is a normal `GameUpdatePacket` where `value` = item id,
`jumpCount` = amount, `jumpCount != 0` = remove (reference: Mori
`src/bot/core.rs::on_modify_item_inventory`). New `Bot::applyModifyItemInventory`
handles it. Before the fix every pickup/drop scrambled the inventory.

**World parser re-checked against Mori** (`src/world/mod_impl.rs`): tile layout,
`CBOR_TILE_IDS` (21 ids, identical to `World.cpp::kCborTileIds`), and
`MAP_VERSION_MIN=0x19` all match. The world decode is **not** the source of any
"world looks wrong" report — suspect a missing `tiles_page1.rttex` or the
unverified avatar layer order instead.

**Nav rail never clips.** `UIChrome::drawNavigation` shrinks row height to
`rowsBudget / kPageCount` (floor 20px) so all 8 rows + footer fit at 720×480; the
rail has no scrollbar.

**Laptop restarting (NOT Sylphie).** Investigated 2026-10-14: Windows Event Log
shows `Kernel-Power 41` with `bugcheck=0` (hard reset, not a BSOD) and
`WHEA-Logger 47` (ErrorSource=Memory, 175 events in 14 days, 89 in one day,
different physical addresses, no ECC RAM). That is a **hardware RAM/memory-controller
fault**, not the app. If a user reports reboots, point them at `mdsched.exe`; do
not chase it in code.

====================================================================
0. CURRENT STATE — READ THIS BEFORE BUILDING
=====================================================================

**The tree compiles, the WERROR build is clean, and all seven test suites pass**
(349 tests, verified 2026-10-09).

```sh
cmake --build build -j4 2>&1 | grep error:   # empty
ctest --test-dir build                        # 7/7
```

Test counts: Core 40, Game 150, License 23, Network 71, Protocol 28,
Scripting 27, UI 10.

The whole suite is also clean under ASan and UBSan. That check is not
optional, and section 7 records the two real defects it found that a normal run
did not:

```sh
cmake -B build-asan -DSYLPHIE_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=Debug \
  -DSYLPHIE_WERROR=OFF \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build-asan -j4
# then run each suite several times: the defects were intermittent
for i in 1 2 3 4; do ./build-asan/bin/NetworkTests; done
```

Intermittent defects hide in the first pass. Run each suite at least four
times.

What is finished: the real wire format, the world parser, the items.dat loader,
the RTTEX decoder, the sprite and connection rules, the GPU texture cache, the
sprite based world canvas, the asset root discovery, the top level World tab, the
real ping in the header, and the flipped-X fix. All of section 5 below is
verified against real game files. Read section 5 before touching any parser — it
is the expensive part and it must not be re-derived from memory.

Also finished as of 2026-10-09, and load-bearing now:

- **`third_party/enet` is the Growtopia fork of ENet, not upstream**, and one
  defect inside it was fixed here: the integrity words are now generated per
  datagram instead of once per send pass. Vanilla ENet cannot talk to the game
  server at all (it answers nothing, and the session ends as
  `BOT_DISCONNECTED: the game socket closed during login`); the once-per-pass
  shape left every datagram after the first in a pass to be dropped as a replay,
  which stalled fragmented transfers. See section 5.5c. Replacing this
  directory with upstream v1.3.18 breaks every login — the `EnetSocket` tests in
  `tests/NetworkTests.cpp` fail when either change is reverted, which was
  checked by reverting both.

- **The PRD's Lua event set** (`F-42`): every engine event is first-class and
  definable as a global function with the reference name (`onWorldJoin`,
  `onTileChange`, `onPlayerJoin/Leave`, `onChat`, `onPacket`, `onConnect`,
  `onDisconnect`, `onConsole`) with no `listen()` at all, or via
  `listen("chat")`. Payload fields follow GTBot-JS (`world.name`,
  `player.netId`, `onChat(player, message)`). See
  `TODO.md` §18 and `docs/scripting.md`. The one deliberate gap: `onLogin`
  would have nothing to fire from, so it is rejected loudly.
- **Every bot's web login goes through its own SOCKS5 proxy** (`F-21a`), and its
  ENet traffic goes through the same proxy's UDP association (`F-21`). Before
  this the web steps left the real IP exposed while only ENet was proxied. See
  section 5.10.
- **Fail-closed everywhere** (`F-24`): a configured proxy that cannot carry the
  game refuses the connect. There is no silent fallback to a direct connection
  anywhere in the client.
- **A login gate** (`F-02b`) serialises every web login in the process and paces
  them, because fifty bots starting at once is the traffic pattern that gets an
  account soft-blocked and then hard-locked for 24 hours. See section 5.11.
- **A cookie jar** (`F-02`): the login endpoint answers HTTP 419 without one.
- **Heartbeat** (`L-04`): the server re-checks entitlement, so a revoke takes
  effect while the app is running rather than when the envelope expires.
- **ASCII world render** (`F-06`): kept in `Game/Render/AsciiWorld`, but no longer
  reachable — `--world`/`--headless` were removed with the rest of the CLI. Do not
  mistake it for a live feature.
- **Action pacing** (`F-34`): a per-bot pacer gates every verb the server rate
  limits, with jitter so a fleet is not synchronised. See section 5.14.
- **Presets and auto-collection** (`F-33`): one new task picks up dropped items
  and a registry composes tasks into presets. See section 5.15.
- **A proxy pool** (`F-23`): import a list, assign per bot, passwords in
  SecureStorage and never in the file. See section 5.16.
- **Certificate pinning** (`L-05`): SPKI SHA-256, narrowable but never a
  replacement for chain verification. See section 5.17.
- **One `ClientIdentity`** (`F-14`): the two login packets' fields in one
  struct, overridable from config. See section 5.18.
- **The login card no longer eats a click on its own Login button.** The card's
  "click anywhere to focus the code field" handler called
  `SetKeyboardFocusHere`, whose deferred nav-move request clears a child's
  ActiveId; a default `ImGui::Button` fires on mouse release, so the release
  arrived with the button already deactivated and the click did nothing (Enter
  still worked). The handler is now guarded on `IsItemHovered()` of the code
  field, the button and the banner actions. Pinned by
  `LoginView.aClickOnTheLoginButtonStartsASignIn` in `tests/UITests.cpp`; see
  section 2 for the general ImGui trap.

Also finished as of 2026-10-12, all load-bearing for the world-entry work:

- **A per-bot log** (`Bot::log`, `logRecords()`, `clearLog()`): a bounded ring
  (2000 records) that also forwards to the shared logger — one message, two
  views, so the per-bot view and the console can never disagree.
  `BotConnection` routes its messages through a `LogSink` set by the owning
  `Bot` and falls back to `LUM_*` when there is no owner (a bare connection in
  a test). The log members are declared **before** `connection_` and `~Bot`
  clears the sink first, so connection teardown cannot append to an already
  destroyed ring. Shown in the new **Logs** tab of the bot detail panel
  (severity filter, search, clear, auto-scroll).
- **The bot detail tabs no longer scroll.** `ImGui::BeginTabBar` overflowed at
  six tabs and grew a scrolling tab strip; it is a row of equal-width toggle
  buttons now, switching on the stored `tab_` index.
- **`bots <action> <id>` no longer crashes on a non-numeric id.**
  `std::stoul("test")` threw an unhandled `std::invalid_argument` and the
  process died (0xC0000409). The id parses with `std::from_chars` and a bad
  one is a clean `INVALID_ARGUMENT`.
- **`EnteringWorld` times out.** `Bot::tick` disconnects with a logged reason
  after 30 s in that state (entry time tracked by `stateEnteredAtMs_`, set in
  `publishState`); the check runs even for a paused bot because it is a
  connection-health matter, not automation. Before this, a lost world join
  read as a connected bot doing nothing.
- **`start_paused` now actually prevents the auto-start.**
  `BotManager::startAll` used to start every saved bot on every process
  launch and only the tick honoured the flag, so each debug run burned a
  login — four in an hour soft-limited the test account. `startAll` skips
  `startPaused` bots; they start when the user or a command says so.

What is **not** finished:

1. **`tiles_page1.rttex` is still not downloaded**, so dirt, grass, stone and
   trees render as flat blocks carrying their real item id. Everything else is
   ready: the tree composite path is verified against the real catalogue and
   will draw real trees the moment that file is on disk. See `TODO.md` 4 and 8.
2. The avatar **layer order is unverified** and is documented as such rather
   than guessed at again. See section 5.7.
3. Door/lock open-closed state is not resolved for rendering. Deliberately
   skipped: the wire data was never verified against a capture.
4. The palette is **graphite, not the violet of PRD2 §6.2** (owner's request,
   2026-10-16): near-black surfaces, a grey ramp, a neutral `#D4D4DA` accent, so
   the only colour on screen is a status one. It all lives in
   `src/UI/UITheme.hpp`. The one external override is the config key
   `appearance.accent`, which wins over the token at runtime
   (`UIManager::refreshTheme`): a config that still sets the old green keeps the
   old green, so the code default and that key have to be changed together. The
   metrics live in the same file. The remaining §6.3 motion — toast slide-in and
   the list expand/collapse — is not done.
5. **World entry is coded but not yet verified live end-to-end.** The chain
   `enter_game` → `join_request` → inventory → `OnRequestWorldSelectMenu` →
   `join_request` → `SendMapData` → `InWorld` is implemented and each piece is
   individually grounded in the references, but the one live run that would
   prove it whole was dashboard soft-limited — every debug launch had
   auto-started the bot and spent a login (fixed; see `startPaused` above).
   See section 5.5d before touching any of it.

Two traps specific to the current state:

- `AtlasTextures` must be emptied by `UIManager::shutdown` **before**
  `ImGui_ImplOpenGL3_Shutdown`, because the cache owns GL texture names and the
  context must still be current to delete them. That ordering already exists in
  `UIManager::shutdown`; do not move it.
- The World page follows `PanelContext::selectedBotId`. There is no longer a
  by-name bot selection anywhere; do not reintroduce one.


=====================================================================
1. BUILD AND VERIFY
=====================================================================

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

### Windows / Visual Studio (the working local build)

On this machine the build that runs is the hand-written VS solution, not CMake.
Open `Sylphie.sln`, or from a shell:

```powershell
& "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" `
  "Sylphie.sln" /p:Configuration=Release /p:Platform=x64 /m:4
```

Output is `build-vs\x64\Release\Sylphie.exe`. The `vs\*.vcxproj` are hand-written
and lean on the repo-root `Directory.Build.props` (toolset `v145`, `stdcpp20`,
`/MT`, vcpkg triplet `x64-windows-static`). **Close a running `Sylphie.exe`
before rebuilding** — the link fails on the locked exe.

Two things that surprise people in this tree:

- The CMake tree (CI) and the VS solution are independent; the VS projects do
  not read the CMake files. CMake is what produces `build/bin/*Tests.exe`.
- `vs\SylphieTests.vcxproj` is `ConfigurationType=Utility`: it lists the test
  sources but builds **no** test binary, so you cannot run `tests/*.cpp` from the
  solution as-is. To run one suite under the VS toolchain, build a throwaway
  `Application` vcxproj that `ClCompile`s that single test `.cpp`, defines
  `SYLPHIE_SOURCE_DIR` (some suites read files in the source tree), and links
  `SylphieUI.lib`, `SylphieEngine.lib`, `imgui.lib`, `glfw3.lib` plus the vcpkg
  libs (`lua libssl libcrypto zs` under `vcpkg_installed\x64-windows-static\lib`)
  and the system libs copied from `vs\Sylphie.vcxproj`.

- **Never use `-j` above 4.** Higher counts have crashed the compiler here.
- CI builds with `-DSYLPHIE_WERROR=ON` and `-DSYLPHIE_ENABLE_WARNINGS=ON`, which
  adds `-Wconversion -Wsign-conversion`. Treat every new warning as a build break.
- Sanitizer tree is separate and must stay separate — see `CONTRIBUTING.md`.
- `NetworkTests` segfaults roughly one run in five inside `ctest` but passes
  every time standalone. It is a socket teardown race in the proxy tests, not a
  real failure. Re-run before you believe it.

### Single test

Test binaries take a substring of `Suite.name` as `argv[1]`:

```sh
./build/bin/CoreTests Json
./build/bin/GameTests Bot.appliesInventoryUpdatePackets
ctest --test-dir build -R GameTests
```

Sockets and ports are shared, so every suite is `RUN_SERIAL TRUE` with a 180s
timeout. Tests must not reach the public internet.

### Verifying UI changes

There **is** a UI test suite now: `tests/UITests.cpp` (10 cases). It drives the
real widgets and `LoginView` through a headless ImGui context — build a frame,
focus the widget, type through `AddInputCharactersUTF8`, click through
`AddMousePosEvent` / `AddMouseButtonEvent`, then read the string or state back.
It links `Sylphie::UI`, not `Sylphie::Engine`, and is only built when
`SYLPHIE_BUILD_APP=ON` (see `tests/CMakeLists.txt`). Two things to know before
adding a case:

- ImGui needs a font and a built atlas or `NewFrame` asserts and dereferences a
  null builder. The fixture calls `AddFontDefault` and `GetTexDataAsRGBA32`
  itself; nothing is uploaded because nothing is drawn.
- **Queued characters land two frames after they are queued, not one.** Focusing
  a widget takes a frame to register as active, and only an active widget drains
  the character queue. `typeAndSettle` handles the sequencing; getting it off by
  one makes every case in the file fail at once.

The rest of the UI is still only smoke-checked: CI `.github/workflows/ci.yml`
boots the GUI and fails if the log matches `imgui-error`. `Core/UiSources` greps
`src/UI` for a `.data()` and `.capacity()` near an `InputText` — it catches the
`std::string` buffer bug (section 6), but it cannot prove a widget works, which
is what `UITests` is for. Reproduce the smoke check locally:

```sh
# The CLI is gone; point a run at a copy with the environment variable.
SYLPHIE_HOME=/tmp/lum-test ./build/bin/Sylphie
grep -i imgui-error /tmp/lum-test/logs/*.log
```

On Windows use a Debug build for this: Release demands elevation (see the note at
the top of this file).

`xvfb-run` is used by CI but is not necessarily installed locally; a Wayland or
X11 session is required for the GUI at all. There is no longer a headless mode —
the GUI is the only entry point.

=====================================================================
2. ImGui is 1.93.0 WIP — check the header, not your memory
=====================================================================

`third_party/imgui` tracks a development branch. Most ImGui snippets and docs
online are pre-1.92 and do not compile. Traps that have already bitten here:

| Old | Current |
| --- | --- |
| `ImGui::AddFontFromFileTTF(...)` | `ImGui::GetIO().Fonts->AddFontFromFileTTF(...)`; the `ImFontIO` type is gone |
| `ImFontConfig.FontData = nullptr` on a base font | `config.MergeMode = true` merges into the previously added font |
| `ImGui::PushFont(nullptr)` | the one-arg form survives only as a deprecated overload that keeps the current font; prefer `PushFont(font, size)` and pass a real `ImFont*` |
| `ImGuiInputTextFlags_CallbackRenderLine` | removed — per-line colouring needs a hand-drawn surface |
| `ImGuiStyleVar_CollapsingHeaderRounding`, `ImGuiButtonFlags_Disabled` | gone; use `BeginDisabled()`/`EndDisabled()` |
| `ImGuiTreeNodeFlags_Default` | `ImGuiTreeNodeFlags_None` |
| `glfwGetWindowContentScale(w, int*, int*)` | takes `float*` (GLFW 3.4) |
| `ImGui::Image(tex_id, ...)` takes `ImTextureID` | takes `ImTextureRef`; the implicit ctor from `ImTextureID` still works, so raw GL texture names are fine |
| `ImTextureID` is a scalar, so compare against `ImTextureID_Invalid` | `texture != nullptr` does not compile |
| `ImGui::ColorConvertRGBAToFloat4` | not a function in this tree |

**Textures:** this build uses the OpenGL3 backend, which uploads anything
registered with `ImTextureData` at end of frame. The renderer does not use that
path: `UI/Render/AtlasTextures.cpp` creates `GLuint` handles itself and hands
them to ImGui as `ImTextureID`. That keeps the cache in charge of its own
lifetime and avoids `imgui_internal.h`. Filtering is `GL_NEAREST` +
`GL_CLAMP_TO_EDGE`, which is what keeps pixel art crisp.

**Push/pop trap:** capture the "am I changing the font?" boolean *before*
pushing. `PushFont(bold)` makes `GetFont() == bold`, so a
`bold != GetFont()` check evaluated afterwards is always false and the matching
pop is skipped. `UIChrome.cpp`'s `BoldScope` exists to make this safe; it is
file-local, so copy the pattern if you need it elsewhere.

**`EndTable()` is conditional. `EndChild()` is not.** This is the single
easiest thing to get backwards in this tree, and getting it wrong is an abort
that fires *intermittently*, so it survives a casual test run.

| pair | rule | why |
| --- | --- | --- |
| `BeginChild` / `EndChild` | **always** call `EndChild` | `BeginChildEx` calls `Begin()`, which pushes the window, whatever it returns |
| `BeginTable` / `EndTable` | call `EndTable` **only if `BeginTable` returned true** | `BeginTableEx` has two early-outs that return false *without* pushing a table |

Those two `BeginTableEx` early-outs are the whole story:

- `if (outer_window->SkipItems) return false;`
- the clipped case, `IsClippedEx(outer_rect)`, reachable **only when the table
  uses `ScrollX` or `ScrollY`**

So an unconditional `EndTable()` pops a table that was never pushed, and
`g.CurrentTable` is null:
`Assertion failed: (table != 0) && "EndTable() call should only be done while in
BeginTable() scope!"` In Release that is `abort()` (`0xC0000409`), not a
segfault, which is why it reads as a crash rather than a bug.

The intermittency is the clipped path: it depends on where the table lands in
the window, so it fires on some frames and some window sizes and not others. A
table **without** `ScrollY` cannot hit that path at all, which is why some
screens are stable and others are not. Do not "fix" this by making
`EndTable()` unconditional — that is the bug. Do not "fix" it by disabling the
assertion either.

Every list goes through `UI/Components/DataTable.{hpp,cpp}` now, which makes
the rule structural: `begin()` stores the result in `tableOpen_` and `end()`
only calls `EndTable()` when it is true. A panel using `DataTable` cannot get
this wrong. The raw `BeginTable` sites that remain are the split/layout tables
(no `ScrollY`), and each one has the guard with a comment pointing here.

**A card-wide "click anywhere to focus" handler can eat a child button's
click.** `ImGui::SetKeyboardFocusHere()` does not move focus immediately: it
queues a nav-move request carrying `ImGuiNavMoveFlags_Activate`, and when
`NavMoveRequestApplyResult` resolves it against a child it calls
`ClearActiveID()`. A default `ImGui::Button` fires on mouse *release*, so the
release arrives with the ActiveId already gone and the button never presses —
dead to the mouse while Enter still works. `LoginView`'s card refocus handler is
guarded on `IsItemHovered()` of the code field, the Login button and each banner
action for exactly this reason; do the same if you ever refocus on a card click.

=====================================================================
3. LAYERING
=====================================================================

```
UI/  >  Scripting/  >  Commands/  >  Bot/  >  Proxy/  >  Game/  >  Protocol/  >  Network/  >  Core/
```

Nothing below a layer may include a header from the layer above it; the engine
target must never see an `imgui.h`. The `sylphie_engine` static library is
built from `Core`, `Protocol`, `Network`, `Game`, `Bot`, `Proxy`, `Scripting`,
`Commands` — **no UI**. `sylphie_ui` is a separate target and is the only one
allowed to include ImGui.

Threading rule that is easy to violate: **nothing on a worker thread may touch
Lua or ImGui.** Workers publish an event; the UI reads a snapshot next frame.
Use `EventBus::publishDeferred` for anything that reaches UI or a script.

=====================================================================
4. LAYOUT
=====================================================================

- One executable, `src/main.cpp`. Everything is a static library under `src/`.
- `sylphie_engine` is a single monolithic target.
- `cmake/SylphieTargets.cmake` defines a `sylphie_add_library` helper that is
  **currently unused**. Do not treat it as the pattern to follow.
- Source globs use `CONFIGURE_DEPENDS`, so a new `.cpp` is picked up, but a
  stale glob can still require a reconfigure.
- Runtime state lives under `SYLPHIE_HOME` when it is set, defaulting to the
  platform user-data directory. There is no `--root` flag any more; the
  environment variable is the only override. The GUI looks for fonts in
  `<binary>/assets/fonts`, and a CMake custom target stages them there.

### UI structure

There is **no dynamic tab registry**. `const PageDescriptor kPages[]` lives in
`UIChrome.cpp:20` and the enum in `UIChrome.hpp:22`; the two must stay index
aligned because `pageDescriptor()` and `pageFromIndex()` index the array by enum
value. Dispatch is a `switch` in `UIManager::drawPage`. Adding a tab means
touching **seven** places, not five: the enum, `kPages`, the forward
declaration, the member, `drawPage`, `kShortcutPages` (the Ctrl+digit count) and
any hard coded page count in a log line. The last two break silently: the
startup log now uses `pageCount()`, which is derived from the enum, so it cannot
drift. A glyph needs a constant in `UIIcons.hpp` **and** a codepoint run in
`kRanges` in `UIIcons.cpp`, or it renders as nothing — and the codepoint should
be checked against `assets/fonts/fa-solid-900.ttf` rather than trusted from
memory. (`map` is U+F279 and is present; the UTF-8 is `EF 89 B9`.)

Panels never call `ImGui::Begin`; they call `beginPanelPage()` once.

**There is no Settings page, by design.** PRD v0.1 §5 and §12 removed it, and
Console was promoted out of the Executor's second tab to become a page of its
own, so there are **eight** pages and the whole number row is `Ctrl+1..8` in
navigation order. `kShortcutPages` is 8 and must track the enum. The settings
that were on that page were *relocated*, not dropped: license information and
sign out went to the navigation rail's footer (clicking the license line opens
the `LicenseDialog` popup, which is how a signed-in user redeems a different
code or pastes an offline envelope), and `assets.game_asset_root` went to the
Database page. Everything else is a `config.json` key now.

The footer is drawn from a `NavFooter` struct that `UIManager::buildNavFooter()`
fills from live state each frame; the rail only lays it out and reports clicks
back through `NavResult`. Two things it does that are easy to get wrong:
`signedIn_` is re-derived from `AppContext::license.isActive()` every frame
rather than read from the gate's flag, because a redeem or a sign out from the
popup never passes through `LoginController`; and long strings are ellipsised,
because the rail is a fixed 168px and a licensee name can be arbitrarily long
(G-6).

=====================================================================
5. WORLD RENDERER — REFERENCE FILES AND VERIFIED FORMATS
=====================================================================

Everything in this section was **verified against real captured game data**, not
inferred from documentation. Do not "fix" any of it without a capture to test
against.

### 5.1 Real game files on this machine

| What | Path |
| --- | --- |
| Growtopia install | `~/.wine-growtopia/drive_c/users/oka/AppData/Local/Growtopia/` |
| Real `items.dat` (v26, 16 386 items) | `<install>/cache/items.dat` |
| Real sprite atlases (8 of them) | `<install>/cache/game/*.rttex` |
| Reference implementations | `~/Desktop/GrowNest` (Rust, read only), `~/Desktop/GTPS` (Go, read only) |

The atlas cache only holds what the client has downloaded so far: mostly
`player_cosmetics4`, `player_feet16`, `player_pet`, `particles*` and
`tiles_page17`. **`tiles_page1.rttex` is not there**, and it holds dirt, grass,
stone, trees and every other common block. Until the client is run once more,
a real world will fall back to the placeholder blocks described in 5.7. That is
the single biggest limitation of the renderer right now.

**The install is found automatically** by `src/Game/Render/AssetLocator.cpp`.
It probes, in order: the configured `assets.game_asset_root`; `%LOCALAPPDATA%\Growtopia`;
every `~/.wine*/drive_c/users/*/AppData/Local/Growtopia` (the prefix is
*discovered* by scanning `$HOME`, because whoever made it named it);
`$XDG_DATA_HOME/Growtopia` and `~/.local/share/Growtopia`; `~/Growtopia` and
`~/.growtopia`; `~/Library/Application Support/Growtopia`. A configured root
wins whenever it holds game data, so pinning a second install works. Resolution
happens in `AppContext::refreshGameAssets()`, which also loads `items.dat` from
the same place — the renderer and the item database can never disagree about
which install is in use, because they read the same `AppContext::assets` probe.

**To point the renderer at a different install:** set
`assets.game_asset_root` on the **Database** page (the *Game assets* section at
the top) and press *Apply*. The page sets `PanelContext::requestAssetReload`, and
UIManager re-probes and repoints the GL cache — a panel cannot do that itself,
because the cache belongs to the UI manager and has to be emptied while the
context is still current. Nothing is hard coded to the Wine path and nothing is
downloaded. There is no longer a `--set` to do this from a shell; the page is the
only way, because the command line was removed (see the top of this file).

### 5.2 `items.dat` — VERIFIED against the real v26 file

All 16 386 records parse and the cursor lands on the last byte exactly.

```
u16 version            (26)
u32 count              (16386)
per record:
  u32 id
  u16 flags
  u8  actionType
  u8  material
  u16 len + bytes      name, XOR obfuscated, key "PBG892FXX982ABC*", start at id % 16
  u16 len + bytes      texture file name
  u32 textureHash
  u8  visualEffect
  u32 cookingIngredient
  u8  textureX
  u8  textureY
  u8  renderType
  u8  isStripeyWallpaper
  u8  collisionType
  u8  blockHealth
  u32 dropChanceOrHitReset
  u8  clothingType
  u16 rarity
  u8  maxItem
  ... audio path (string), u32, u32
  ... pet name / prefix / suffix / ability (4 strings)
  u8  seedBaseSprite, seedOverlaySprite, treeBaseSprite, treeOverlaySprite
  u32 baseColor, overlayColor
  u32 ingredient
  u32 growTime
  skip 2
  u16 isRayman
  ... three more strings
  skip 80
  version gated tail: >=11 string, >=12 skip13, >=13 skip4, >=14 skip4,
    >=15 skip25+string, >=16 string, >=17 skip4, >=18 skip4, >=19 skip9,
    >=21 skip2, >=22 string(description), >=23 skip4, >=24 skip1,
    >=25 string+u32, >=26 skip1      (there is no >=20 gate)
```

Reference: `src/Game/Items/ItemDatabase.cpp`, tests in
`tests/GameTests.cpp` (`ItemDatabase.readsTheRealRecordLayout`).

**Colour packing is `0xBBGGRRAA`** — blue in the most significant byte, alpha in
the least. Proof: item 3 (Dirt Seed) stores `0x13345677`, which unpacks to the
brown `r=0x56 g=0x34 b=0x13`. Do not write `0xAABBGGRR` in a comment; that
reading is wrong and has already been caught once.

`actionType` semantics, from GTPS (`MintSource/MintItems/items.go`):
`0` fist, `1` wrench, `2` door, `3` lock, `8` consumable, `0x11` foreground block,
`0x12` background block, `0x13` seed, `0x14` clothing, `0x6B` aura.
`collisionType` is what `World::isWalkable` uses: `0` passable, `2` platform,
`3/10/11` need permission, `4` needs `isOn`, `5` one way, `7` no going up,
`9` passable only when not `isOn`, anything else blocks.

The word at `dropChanceOrHitReset` is genuinely ambiguous: GrowNest calls it
drop chance, GTPS calls it hit reset time. They consume the same four bytes.
The field is named for the ambiguity on purpose.

### 5.3 Sprite atlases (`.rttex`) — VERIFIED against 8 real files

```
RTPACK  32 byte header, then a zlib stream
  0  6  "RTPACK"
  6  1  version
  7  1  reserved
  8  4  compressed size
  12 4  decompressed size
  16 1  compression type (the stream itself is authoritative)
  17 15 reserved
  32 .. zlib stream

RTTXTR  124 byte header, then w*h*4 bytes of RGBA
  0  6  "RTTXTR"
  6  1  version
  7  1  reserved
  8  4  width
  12 4  height
  16 4  format, must be 5121 (GL_RGBA, one byte per channel)
  20 4  original width
  24 4  original height
  28 1  has alpha
  29 1  isCompressed, must be 0
  30 2  reserved flags
  32 4  mipmap count
  36 64 16 x reserved i32
  100 4 mipmap width
  104 4 mipmap height
  108 4 mipmap buffer length (must equal width*height*4)
  112 12 padding
  124 .. pixels
```

**Rows are stored bottom up and must be flipped on decode.** This was confirmed
visually, not assumed: rendering `tiles_page17` without the flip puts every
banner's pole above its cloth. The C++ decoder was additionally checked
byte-for-byte against an independently written Python decoder (FNV-1a over the
whole RGBA buffer matches for `tiles_page17`, `player_cosmetics4`, `player_pet`).

All real atlases are 1024x1024, i.e. a 32 wide grid of 32 pixel sprites.
Reference: `src/Game/Render/Rttex.cpp`, tests `Rttex.*` in `GameTests.cpp`.

### 5.4 World tile stream — two independent references agree byte for byte

GTBot-JS `src/game/world.js` and GrowNest `src/world/mod_impl.rs` have
identical parsers, which is much stronger evidence than either alone.

```
u16 version                must be >= 0x19
u32 flags
u16 nameLen + name bytes
u32 width, u32 height, u32 tileCount
5 reserved bytes
tileCount * Tile
12 reserved bytes
u32 objectCount, u32 lastDroppedUid
objectCount * DroppedItem    (16 bytes each)
u16 baseWeather, 2 reserved, u16 currentWeather
```

```
Tile:  u16 foreground
       u16 background
       u16 parent                 a tile INDEX, not an item id
       u16 flags
       u16 parent                 repeated, only when flags & 0x0002
       u8  extraKind              only when flags & 0x0001
       .. extra payload          layout depends on extraKind
       u32 size + bytes          only for the 21 ids in CBOR_TILE_IDS
```

`flags`: `0x0001` hasExtraData, `0x0002` hasParent, `0x0004` wasSpliced,
`0x0008` willSpawnSeedsToo, `0x0010` isSeedling, `0x0020` flippedX,
`0x0040` isOn, `0x0080` isOpenToPublic, `0x0100` bgIsOn, `0x0200` fgAltMode,
`0x0400` isWet, `0x0800` glued, `0x1000` onFire, `0x2000/0x4000/0x8000` painted
rgb.

`DroppedItem`: `u16 itemId, f32 x, f32 y, u8 count, u8 flags, u32 uid`.
Positions are **world pixels, not divided by 32**; the renderer divides.
Ids 5996 and 1626 are remapped to 0 on read.

`extraKind` layouts for every kind the references decode are in
`World.cpp:readExtra`. **The eleven kinds neither reference handles — 5, 6, 7,
12, 13, 29, 46, 64, 71, 76, 78 — abort the parse with a precise error** rather
than guessing a length, because an unknown length desynchronises the entire
tile stream. That is deliberate.

Reference: `src/Game/World/World.cpp`, tests `World.*` in `GameTests.cpp`.

### 5.5 The wire format — the previous one was invented, not observed

Everything below was wrong until it was read out of the two references and
checked against them. Nothing the game sends matched it, so **no session ever
established**. There were three separate mistakes, and the outer framing was the
least of them.

**The outer frame is a bare `u32` message type.** There is no length prefix, no
16 bit net id and no flags byte:

```
u32  message type (little endian)
...  payload, whose shape the type determines
```

Exactly six types exist. Read from GrowNest `src/protocol/packet.rs` lines 5-10,
and confirmed by GTPS, which writes `binary.LittleEndian.PutUint32(pkt[0:], 4)`
for a game update packet:

| Type | Name | Payload |
| --- | --- | --- |
| 1 | ServerHello | variant list |
| 2 | Text | NUL terminated text |
| 3 | GameMessage | NUL terminated text |
| 4 | GameUpdatePacket | 56 byte header + `extra_data` |
| 6 | Track | NUL terminated text |
| 7 | ClientLogRequest | NUL terminated text |

The old `PacketTypes.hpp` invented fifty of these, and named the inner events
(`PlayerJoined`, `SetItem`, `SetCharacterData`, …) as if they were frame types.
They are not. See the CallFunction note below.

**There is no length prefix because the payload is self delimiting** once the
type is known: a variant list counts its own entries, a string carries a `u32`
length, text is NUL terminated, and a game update declares its extra data size at
offset 52. ENet preserves datagram boundaries anyway, so the length prefix was
never needed on the bot path; `GamePacket::Deframer` is for the TCP proxy, and
it measures per type. An unknown type is *unframeable* on a stream, so the
de-framer resynchronises on the next real one.

**Variants use the game's type numbers**, which the wire does not distinguish
beyond the tag. GrowNest `src/protocol/variant.rs` and GTPS
`MintSource/MintVariant/variant.go` agree exactly:

```
1 float (f32)   2 string (u32 len + bytes)   3 vec2 (2 x f32)
4 vec3 (3 x f32)   5 u32   6 entity   7 component   8 rect   9 i32
```

There is no 8, 16 or 64 bit width and no double on the wire, so a locally wider
value is narrowed on write. A variant list is:

```
u8  count
per entry:  u8 index, u8 type, payload
```

The index byte is the entry's position and is ignored on read. Both the `u8`
count and the index byte were missing: the old code wrote a `u32` count and no
index, so every list was unparseable by the server and by us.

`Variant::operator==` compares the **encoded bytes**, not the local C++
alternative. Comparing alternatives would make every round trip unequal, since a
double comes back as a float and a `uint64` as a `uint32`; comparing tags alone
would call a string equal to a number.

**Gameplay events are CallFunction names, not frame types.** A game update of
`packetType 1` carries a variant list whose first entry is the game's own
function name — `onPlayerJoined`, `onSetLocalPlayerData`, `onItemChangeObject`
and so on, in `callFunction` in `PacketTypes.hpp`. That is where "a player
joined" actually lives.

**Every action the client sends is text**, not a packet with its own type:
`action|<verb>` with pipe separated arguments, as a Text (2) or GameMessage (3)
frame. Verified verbs in GrowNest: `enter_game`, `wrench`, `drop`, `trash`,
`dialog_return`, `input`, `respawn`, `join_request`, `quit_to_exit`, `equip`.
There is no "set character data" or "join request" frame; the old code invented
one and sent a variant list the server cannot parse.

### 5.5b The inner GameUpdatePacket — the 56 byte header the old code did not have

The old implementation modelled the inner packet as a bare variant list, which
meant **no tile update, player move or ping was ever processed**. It is now
real:

```
0  1 packet_type     24 4 vector_x  (world pixels)
1  1 object_type     28 4 vector_y
2  1 jump_count      32 4 vector_x2
3  1 animation_type  36 4 vector_y2
4  4 net_id          40 4 particle_rotation
8  4 target_net_id   44 4 int_x     (tile)
12 4 flags           48 4 int_y     (tile)
16 4 float_variable  52 4 extra_data_size
20 4 value           56 .. extra_data
```

`packetType` values and their numbers are in `GameUpdatePacket.hpp::packetType`
and were taken from GrowNest's `src/protocol/packet.rs`. The ones that matter
here: `0` State (player move), `1` CallFunction, `4` SendMapData, `5` tile
update, `6` tile update multiple, `0x0C` tile tree state, `0x0E` item change
object (drops), `0x15` PingReply, `0x16` PingRequest, `0x22` Npc.

`extra_data` is a variant list for most types but the **raw world blob** for
`SendMapData`, which is why `objectData()` returns an empty list rather than
garbage when the parse fails.

`SendTileUpdateDataMultiple` is `x:u32, y:u32, <one tile record>` repeated, with
`x == 0xFFFFFFFF` terminating the run. There is no count prefix. GrowNest's
comment claims there is one; the code does not read one. Trust the code.

### 5.5c The ENet host, and the order the login happens in

`enet_host_create(address, peerCount, channelLimit, inBandwidth, outBandwidth)`.
The middle two are **counts**. The old code passed the socket buffer byte sizes
there, which asked for 262144 peers, above `ENET_PROTOCOL_MAXIMUM_PEER_ID`
(`0xFFF`), so the call returned `NULL` every single time and the connection never
reached the network. The values that work, matching GrowNest
`src/bot/core.rs::create_host`:

```rust
peer_limit: 1, channel_limit: 2,
compressor: Some(RangeCoder), checksum: Some(crc32), using_new_packet: true
```

**`third_party/enet` is the game's fork, and it carries a patch of ours.**
Upstream ENet (`lsalzman/enet`) has a four byte header
(`peerID`, `sentTime`) and no checksum; Growtopia's server expects the ten byte
`ENetNewProtocolHeader` (`integrity[3]`, `peerID`, `sentTime`) and verifies a
trailing `enet_crc32` on every datagram, so a vanilla host is not slower, it is
*invisible*: nothing is ever answered and the connect just times out. The
`checksum`, range coder and `usingNewPacket` lines above are what makes us
visible at all. `usingNewPacketForServer` must stay 0 on this side — the server
answers with the four byte header (GTProxy's `Server` only sets
`usingNewPacketForServer`, `src/network/server.cpp:45`), so we have to keep
reading that shape.

Two things in this directory are *not* the same as the other copies of the same
fork on this machine (`GTProxy/lib/enet`, `GTPS/enet_linux`,
`GTBot-JS-master/node_modules/gtenet`, `Luminous-Proxy/ThirdParty/enet`):

- `enet_protocol_send_outgoing_commands` builds the integrity words **per
  datagram**, not once per send pass. The receiver stores `integrity[2]` as the
  peer's nonce and discards a datagram that repeats it (the
  `integrity [2] == peer -> nonce` check in `enet_protocol_handle_input`), so
  generating them once per pass threw away every datagram after the first in
  that pass. A payload larger than the 1392 byte MTU leaves several datagrams in
  one pass, which meant its fragments were never acknowledged and the transfer
  only crept forward when each fragment happened to be first in a pass — a 64 KiB
  send did not arrive within five seconds. Regenerating per datagram keeps every
  datagram distinct and still satisfies the port relations the server checks.
- The integrity words are derived from `currentPeer->address.port`, the port
  actually being sent to, rather than `host->peers->address.port` (peer 0).

Three tests in `tests/NetworkTests.cpp` pin this: `EnetSocket` builds a raw host
configured exactly like `GTProxy/src/network/server.cpp` and drives a real
`EnetSocket` against it, so both the vanilla revert (handshake times out) and
the once-per-pass revert (payload never arrives) fail the suite. Both reverts
were applied and both failures observed.

**The login is a two step conversation, and step one is not a request.** The
server opens with a `ServerHello` (outer type 1) the moment the ENet connection
is up; only then does the client answer, with a Text (2) frame:

```
protocol|225
ltoken|<the ltoken>
platformID|2
```

Each line is `key|value`, and the frame is NUL terminated. The old code skipped
the `ServerHello` and sent a variant list built from an invented "Login" packet
type, which the server could not parse. There is also **no "login accepted"
packet**: neither reference waits for one. A bad ltoken shows up as a
`GameMessage` or as an immediate disconnect, so `performLogin` waits for the
`ServerHello` and then gets out of the way.

A `ServerHello` can be followed by a second one on a different port, which means
a redirect. That arrives as a `CallFunction` named `OnSendToServer` carrying the
new server, port and a `door_id`; the answer is the longer text packet carrying
the refreshed ltoken. `applyRedirectIdentity` rebuilds the `protocol|ltoken|...`
answer from the pipe data (the token is a bare token on the first hop and a pipe
map on later ones), and `performLogin` counts hops. **Verified against the live
server 2026-10-11:** the session was redirected once
(`OnSendToServer` → hop 1) and the second `ServerHello` accepted the login.

### 5.5d The world-entry conversation — enter_game alone buys silence

Live-verified 2026-10-12 on the retail server, and it is the opposite of what a
first reading of the references suggests. Two facts, both paid for:

1. **After `enter_game`, the server sends *nothing* until a `join_request`.**
   With no join_request, a session sat at `logon accepted` for 15 s: no
   inventory, no `OnRequestWorldSelectMenu`, no ping. The reactor was proven
   alive during the silent run (a `pump #N state=2` debug line — 2 is
   `SocketState::Connected`), so the silence is the server's, not a dead pump.
   With a `join_request` sent right after `enter_game`, the inventory (56
   items) arrived ~2.3 s later. The references do not model this because
   their scripts always call warp explicitly; a bot that only sends
   `enter_game` is one nobody ever wrote.
2. **`OnRequestWorldSelectMenu` is the server asking which world, not telling
   us we left one.** The old handler answered `quit_to_exit` — the "leave the
   world" verb, the exact opposite of the question — and the session then sat
   on the menu forever. The correct answer is a `join_request` for the world
   we want; GTBot-JS does exactly this for a pending warp in
   `client.js::_onLeaveWorld`.

So the shape of `Bot::start()` and its handlers:

```
logon accepted  (performLogin answers kLogonAccepted with enter_game)
  └─ join_request for config_.world      <- primes the server; without it: silence
        └─ inventory arrives (~2 s)
        └─ OnRequestWorldSelectMenu      <- the actual question
              └─ join_request again      <- the answer it wants
                    └─ SendMapData  ->  Bot::loadWorldData  ->  InWorld
```

`Bot::tick` carries a 30 s `EnteringWorld` timeout (entry time in
`stateEnteredAtMs_`, set by `publishState`) that disconnects with a logged
reason rather than sitting forever. `BotConnection::disconnect` now logs its
reason and detail — before that, every disconnect looked identical in the log.

**Not yet verified live:** the final hop `SendMapData` → `InWorld`. The runs
that should have reached it were soft-limited (see below), so the world parser
has not yet been fed a live world blob through this path. The next live run
needs a cold gap, one bot, and one explicit `bots start 1`.

**Saved bots load on launch and are NOT started** (changed 2026-10-13).
`Application::startup` restores bots from `bots/bots.json` so the Bots table is
populated, but starting them is now opt-in behind `bots.auto_start`, which
defaults to **false**. Opening the app no longer spends a login; you press
Start, or Start all, when you mean to. The old behaviour is one config key away.

The earlier `startAll`-ignores-`start_paused` bug (fixed 2026-10-12) was the
same hazard from a different angle, and the account was already soft-limited by
it before this change. For a Debug smoke test that must not log in at all, point
`SYLPHIE_HOME` at a copy with no saved bots.

**`SYLPHIE_HOME` must reach every component, and until 2026-10-13 it did not.**
`Storage::defaultRoot()` only consulted `SYLPHIE_HOME` and the platform
directory, so several components that build their own `Storage(defaultRoot())` —
`BotManager::load`/`save` (bots.json), `LuaManager` (scripts/), `Config`,
`License` — so `--root <copy>` moved logging, config and items to the copy while
bots and scripts stayed on the real `%LOCALAPPDATA%\Sylphie`. That is a split
brain: a run against a copy would read the real bots.json and then **write it
back**, which is how a saved bot was lost during testing.

`Storage::setDefaultRoot()` now exists and `Application::startup` calls it
before the first path is consumed. If you add a component that persists
anything, do **not** call `Storage::defaultRoot()` before startup has run — take
the root from the context or call `defaultRoot()` *after* the override is set.

Related: the logger buffers, so a launch killed with `Stop-Process` writes an
empty log. Close the window properly (post `WM_CLOSE`) before reading
`logs/sylphie.log`, or the evidence is not there.

Reference implementations for this conversation:

| File | What is in it |
| --- | --- |
| `Project/GTBot-JS-master/src/client.js` | `warpTo` (~567), the `enter_game` handler (~790), `_onLeaveWorld` (~864) |
| `Project/Mori/src/bot/core.rs` | `OnSuperMainStartAcceptLogon…` (~1468), `OnRequestWorldSelectMenu` (~1530), `warp` (~2788) |
| `Project/Lucifer v2.86/` | **Themida-packed native x64** (`.themida`/`.boot` sections, no CLR directory). Not decompilable; `login.json`/`pack.json` are configs only. Do not spend time there. |

There is temporary debug instrumentation that should be removed once world
entry is verified end-to-end: `BotConnection::pumpCount_` and the `pump #N
state=N` log line in `pumpOnce`. The join/disconnect INFO logs stay — they are
the diagnostics that found all of the above.

### 5.6 Ping

The server sends `packetType 0x16` with `value` = its own elapsed millisecond
counter. The client answers with `packetType 0x15` carrying its own counter.
The difference is the latency estimate, which is how the game itself derives
ping. Implemented in `Bot::answerPingRequest`; the session clock is
`BotConnection::elapsedMs()` and samples are smoothed in `recordPingSample`.

This is a difference between two independently started monotonic clocks, so it
is an estimate and can read 0 on a very fast link. Do not present it as an exact
round trip. It is real protocol data, not a synthesized number.

### 5.7 Sprites, trees and avatars

- Sprite rect = `(textureX * 32, textureY * 32)`.
- `renderType` decides the neighbour variant. The two lookup tables
  (`kLut4Bit`, `kLut8Bit`) live in `src/Game/Render/SpriteAtlas.cpp` and are
  ported from the GrowNest web renderer. DIRECT8 uses bit0 topLeft, bit1 top,
  bit2 topRight, bit3 right, bit4 bottomRight, bit5 bottom, bit6 bottomLeft,
  bit7 left. DIRECT4 uses bit0 top, bit1 left, bit2 right, bit3 bottom.
  HORIZONTAL/CAVE_PLATFORM: right and left. VERTICAL: top and bottom.
  RANDOM: `abs(x*7919 + y*7919) % 4`, stable per position. An `isOn` tile adds
  one column.
- **Trees:** an ODD item id is the seed, its partner tile is `id - 1`. The seed
  itself carries `treeBaseSprite` (trunk) and `treeOverlaySprite` (leaves), both
  read from `tiles_page1.rttex`, row 19 for the trunk and row 18 for the
  leaves, each multiplied by `baseColor` / `overlayColor`. GrowNest's minimap
  looks up `id + 1` for the tree, which is **wrong** — verified against the real
  file, where item 3 (Dirt Seed) shares `textureX/Y` with item 2 (Dirt), not
  with item 4. The renderer uses the seed's own sprite fields and never needs the
  partner at all.
- Tinting multiplies RGB per channel and leaves alpha alone, and skips fully
  transparent texels so an edge cannot pick up a halo. White is a no-op.
- **Avatars:** the `avatar` pipe map of `OnSpawn` carries `skinColor`,
  `hairColor`, `punchID` and `clothing0`..`clothing9`, in the order
  hair, shirt, pants, feet, face, hand, back, mask/head, necklace/charm,
  ances. That numbering is verified from GTPS (`MintSource/MintPlayer/player.go`
  and `MintSource/MintServer/avatar_helpers.go`). The **layer order the renderer
  draws them in is not verified** — no reference decodes it.
  `WorldCanvas::drawCharacter` uses back, ances, feet, pants, shirt, hand, face,
  hair, mask, necklace, which is plausible but unconfirmed, and the comment in
  the source says so. If avatars look wrong, fix the order, not the slot
  mapping — and do not "fix" it without a screenshot of a real player.
- A tile whose atlas is missing draws a flat block whose colour is a pure
  function of the item id, with the **real id printed on it** when there is
  room. That is the honest fallback; never substitute a guessed sprite.

### 5.8 Mirroring a tile (`flippedX`) — VERIFIED against the backend source

`Tile::isFlippedX()` (flag `0x0020`) is now applied. The implementation is one
line in `WorldCanvas::addSprite`: **swap `uvMin.x` and `uvMax.x`**.

That is not a trick that merely happens to work; it follows from two facts read
out of the vendored ImGui, both re-checkable:

- `imgui_impl_opengl3.cpp` uses a **pass-through vertex shader**. Both the GLSL
  120 and 330 variants assign `Frag_UV = UV` and nothing else, so UVs reach the
  fragment stage unmodified and the rasteriser interpolates them linearly across
  the quad. There is no clamp, no `abs`, and no assumption that
  `uv_min.x <= uv_max.x`.
- `ImDrawList::PrimRectUV` only assigns the four corner UVs
  (`uv_b = (uv_c.x, uv_a.y)`, `uv_d = (uv_a.x, uv_c.y)`). It never inspects or
  normalises them. `AddImage` just forwards to it.

So a rect whose `uv_min.x` is **greater** than its `uv_max.x` samples the same
texels in reverse order: an exact horizontal mirror, in **one draw call**, with
no second texture, no scissor state, and no extra memory. The other two options
the brief offered are strictly worse here — a mirrored copy of the atlas doubles
VRAM per atlas (8 MB for a 1024x1024 RGBA sheet, times the cache), and
"draw twice and clip" doubles the draw calls on the hottest loop in the
renderer while perturbing GL scissor state.

Applied to the background, the foreground and the tree composite. It is **not**
applied to dropped items, players or the placeholder blocks: the wire format
carries the flag on tiles only, so there is nothing to apply it to.

### 5.9 The web login handshake — VERIFIED against a live capture

Growtopia does not accept credentials posted to a game server. The real client
runs four web steps first, and the game server only ever sees the `ltoken` they
produce. Reference: GrowNest, MIT licensed (Copyright (c) 2026 GrowNest),
`src/net/{server_data,dashboard,login}.rs` and `src/protocol/crypto.rs`.

```
1. POST https://www.growtopia1.com/growtopia/server_data.php
   form: platform=0 & protocol=225 & version=5.59
   UA:   UbiServices_SDK_2022.Release.9_PC64_ansi_static
   -> pipe-delimited "key|value" lines, terminated by RTENDMARKERBS1001
      yields: server, port, loginurl, meta   (beta_* and #maint are skipped)

2. POST https://{loginurl}/player/login/dashboard?valKey=40db4045f2d8c572efe8c4a060605726
   body: pipe format "key|value\n", NOT percent-encoded, carrying klv/fhash/rid/hash
   -> the Growtopia link, found by the onclick="optionChose('Grow')" attribute

3. GET  the entry URL -> scrape input[name=_token]
   POST https://login.growtopiagame.com/player/growid/login/validate
   form: _token, growId, password
   -> JSON {"token": "..."}   (a refusal is HTML, not JSON)

4. POST https://login.growtopiagame.com/player/growid/checktoken?valKey=...
   form: refreshToken, clientData      -> a renewed ltoken
```

**Constants:** `protocol=225`, `version=5.59`, `fhash=-716928004`,
`valKey=40db4045f2d8c572efe8c4a060605726`.

> The version string is the thing that goes stale, and it goes stale fast.
> Verified against the live server on 2026-10-11: `227/5.55` (GTBot-JS defaults)
> and `225/5.51` (Mori, `src/constants.rs`) both answered the login with
> `action|set_url` "Download Latest Version" + `action|logon_fail` (update
> required) — 5.55 shipped 2026-08-20 and 5.51 shipped 2026-07-09, while the
> current client is **5.59** (Steam/APK release 2026-10-05). Protocol 225 is
> stable across all current docs (grow-docs, GTProxy config, Mori). When this
> fails again with "Download Latest Version", bump `gameVersion` to the current
> release, keep `protocol` at 225, and do not touch the rest. The `computeKlv`
> known answer below still uses the 227/5.55 literals because that test pins the
> *algorithm* with fixed inputs, not the defaults.

**`growtopiaHash(s)`** is rotate-left five over the bytes **plus a NUL
terminator**, seeded `0x55555555`, returned as `int32_t`. Dropping the
terminator gives a different number and the login is refused — this is the
single easiest detail to get wrong.

**`computeKlv`** is `md5u` of nine concatenated pieces, and the nesting is
*not* uniform: version and rid are double-MD5'd, protocol is triple-MD5'd, and
the hash is double-MD5'd over its decimal form. The five keys are in
`GrowtopiaLogin.cpp`. Known answer, cross-checked against an independent
transcription of the reference:
`computeKlv("5.55","227","0123456789ABCDEF0123456789ABCDEF",0)` ==
`DA4FE7B59D9221BBF749292F6F602940`.

**Captured 2026-09-29 from growtopia1.com:** `server|213.179.209.175`,
**`port|17049`** — not 1701 — and the server was reporting maintenance. The
live body is in `GameTests` as `GrowtopiaLogin.parsesALiveServerDataBody`.

**Then, and only then, ENet:** `connect(server:port, 2 channels)` and
`protocol|{proto}\nltoken|{token}\nplatformID|2\n`.

=====================================================================
6. WHERE THINGS LIVE
=====================================================================

| Concern | File |
| --- | --- |
| items.dat loader, item definition, enums | `src/Game/Items/ItemDatabase.{hpp,cpp}` |
| web login handshake, KLV, response parsers | `src/Game/Net/GrowtopiaLogin.{hpp,cpp}` |
| running the handshake (network half) | `src/Bot/GrowtopiaAuthenticator.{hpp,cpp}` |
| finding the game's install on disk | `src/Game/Render/AssetLocator.{hpp,cpp}` |
| clothing slot table (shared by items and players) | `src/Game/Items/ClothingSlot.{hpp,cpp}` |
| world model, tile parsing, dropped items, npcs | `src/Game/World/World.{hpp,cpp}` |
| per bot world wrapper | `src/Bot/World/BotWorld.{hpp,cpp}` |
| RTTEX decode | `src/Game/Render/Rttex.{hpp,cpp}` |
| sprite rects, connection rules, tree and sprite compositing | `src/Game/Render/SpriteAtlas.{hpp,cpp}` |
| GL texture cache, LRU, load budget | `src/UI/Render/AtlasTextures.{hpp,cpp}` |
| the map itself | `src/UI/Components/WorldCanvas.{hpp,cpp}` |
| game update packet codec, pipe map parsing | `src/Protocol/GameUpdatePacket.{hpp,cpp}` |
| outer frame: message type, text, de-framer | `src/Protocol/GamePacket.{hpp,cpp}` |
| variant encoding (the wire's type numbers) | `src/Protocol/Variant.{hpp,cpp}` |
| outer message types and CallFunction names | `src/Protocol/PacketTypes.hpp` |
| bot credentials and the resulting session | `src/Bot/BotCredentials.{hpp,cpp}` |
| per bot world state and packet handling, ping reply | `src/Bot/Bot.cpp` |
| session clock and ping smoothing | `src/Bot/BotConnection.{hpp,cpp}` |
| seed-cycle farming, world rotation, replant | `src/Bot/Farming/FarmingEngine.{hpp,cpp}` |
| no-tile farming (break a block, never place one) | `src/Bot/Farming/NoTileFarming.{hpp,cpp}` |
| theme / palette | `src/UI/UITheme.{hpp,cpp}` |
| tabs, forms, chrome, the nav rail and its footer | `src/UI/UIChrome.{hpp,cpp}` |
| shared widgets (cards, chips, badges, empty states) | `src/UI/UIWidgets.{hpp,cpp}` |
| the World page and its inspector | `src/UI/Panels/WorldPage.{hpp,cpp}` |
| license payload parsing, signature verification, bot cap | `src/Core/License.{hpp,cpp}` |
| code exchange with the license server | `src/Network/LicenseClient.{hpp,cpp}` |
| restore, redeem, sign out; shared by gate and popup | `src/Network/LicenseService.{hpp,cpp}` |
| the compiled public key (the private key is not here) | `src/Core/LicenseKeys.hpp` |
| the login gate | `src/UI/UIManager.cpp` (`drawLicenseGate`) |
| license popup, redeem, offline envelope, sign out | `src/UI/LicenseDialog.{hpp,cpp}` |
| the global log page (filter, pause, export, timestamps) | `src/UI/Panels/ConsolePanel.{hpp,cpp}` |
| HTTP cookies | `src/Network/CookieJar.{hpp,cpp}` |
| HTTP proxy routing (all bot web traffic) | `src/Network/HttpClient.cpp` (`openTransport`) |
| SOCKS5 UDP ASSOCIATE relay for ENet | `src/Network/Socks5UdpRelay.{hpp,cpp}` |
| the process-wide login gate | `src/Bot/LoginGate.{hpp,cpp}` |
| ASCII world render for headless mode | `src/Game/Render/AsciiWorld.{hpp,cpp}` |
| text inputs bound to a std::string | `src/UI/UIWidgets.cpp` (`textField`) |
| action pacing: delays, jitter, the one gate | `src/Bot/ActionPacer.{hpp,cpp}` |
| auto collection and the preset registry | `src/Bot/Automation/Presets.{hpp,cpp}` |
| the proxy pool and its assignment | `src/Bot/ProxyPool.{hpp,cpp}` |
| the periodic proxy health check | `src/Bot/ProxyHealth.{hpp,cpp}` |
| the SOCKS5-outbound proxy page | `src/UI/Panels/ProxyPanel.{hpp,cpp}` |
| the OS folder picker (ADM-6) | `src/UI/UIWidgets.cpp` (`pickFolder`) |
| SPKI pinning and the handshake check | `src/Network/TlsSocket.{hpp,cpp}` |
| the client identity both logins draw from | `src/Game/Net/GrowtopiaLogin.{hpp,cpp}` |
| browser Google sign-in pane (WebView2) | `src/UI/Login/GoogleSignIn.{hpp,cpp}` |
| the per-bot proxy link status resolver | `src/Bot/BotProxyStatus.{hpp,cpp}` |
| the fetched Google entry URL + ltoken handoff | `BotsPanel::startGoogleSignIn`, `BotManager::createFromToken` |
| Lua `addBot(details)` | `src/Scripting/Bindings/UtilAPI.cpp` |
| exe-directory lookup (for `scripts/` beside the exe) | `Storage::executableDirectory` (`src/Core/Storage.{hpp,cpp}`) |

### Three ways to break the Growtopia login

Every one of these was live, and all three showed up as the same two log lines
with no reason attached.

**1. `unexpected eof` is a close, not a failure.** `TlsSocket::receive` treated
OpenSSL's `SSL_ERROR_SYSCALL` + "unexpected eof while reading" as a hard error.
Growtopia's load balancer tears the connection down after a complete 302 without
sending `close_notify`, so a response that had fully arrived was discarded and
reported as "the dashboard could not be reached". Matched on the reason *string*,
because the SSL_R_ constant is not named the same across OpenSSL 1.1 and 3.x.
A genuine reset still reports an error.

**2. A 301/302 must become a GET.** `HttpClient::perform` re-sent the POST to the
redirect target with its body intact. Growtopia's dashboard answers POST with 302
to a route that only answers GET, so it replied **405 Method Not Allowed** — for
a request a browser completes. 307 and 308 keep the method and the body, because
those codes exist to say "only the URL moved".

`perform` now works on a local copy of the request. It takes a `const
HttpRequest&`, and rewriting the method in place would leave the caller's object
downgraded to a GET by a call they made once.

**3. The ltoken lives in a `Location` header, not in the body.** A successful
`login/validate` answers **302** to `/player/growid/login?token=<percent-encoded>`.
The old code looked for JSON in the body, so it never saw the success case and
reported "login refused: unexpected reply" for a login that had worked. The
redirect must therefore **not** be followed on that one request — following it
replaces the answer with an HTML support page carrying no token. The dashboard is
the opposite: its 302 *is* meant to be followed.

`game::tokenFromRedirectHeader` reads the token and percent-decodes it. Decoding
matters: an undecoded token is the wrong string and the ENet login refuses it
later with nothing pointing back here.

### Never hand ImGui a std::string

**This is the rule that broke the whole bot form, and it is the one thing in the
UI section worth reading before touching a panel.**

ImGui's text widgets take a raw `char*` and a buffer size. They write into that
buffer and **never update the length of whatever owns it**. Handing them a
`std::string`'s `data()` and `capacity()` therefore produces text that appears on
screen while the string still reads as empty:

```cpp
// WRONG. The text shows up. username_.empty() stays true forever.
ImGui::InputTextWithHint("##growid", "Grow ID", username_.data(), username_.capacity() + 1);
```

Every field of the bot form did this. Typing a Grow ID and a password filled the
widgets on screen, and the panel kept saying "Enter a Grow ID and a password" with
the Create button disabled — because `haveCredentials` is `!username_.empty() &&
!password_.empty()`, and both strings were still empty. No error, no assertion,
nothing in a log. It reads as the user failing to type.

`UIWidgets::textField`, `passwordField` and `textArea` are the fix: they copy the
string into a real local buffer, let ImGui own that, and **assign** the result
back. Assigning is the part that matters — writing bytes into a string without
changing its size is what left the original bug in place.

**Do not inline an `InputText` call in a panel.** Use the helpers. There were
fourteen such calls across five panels and every one of them was wrong.

Two related things:

- `UIManager::licenseCode_` was `char[33]` — exactly the length of a licence
  code. A paste of anything longer was a stack overflow. It is 64 now, and the
  reason is written next to the declaration.
- The Show/Hide button next to a password is a **flag on the same widget**, not a
  second widget. A second field would have its own empty buffer, and revealing a
  password would show nothing.

`tests/UITests.cpp` drives the real widgets through a headless ImGui context —
see section 1 for how it is built and its two sequencing rules.
`Core/UiSources` is a grep over `src/UI` for a `.data()` and a `.capacity()` near
an `InputText`. It cannot prove the fix works, which is what `UITests` is for,
but it catches the mistake the moment someone writes it again.

### Gotchas in the automation layer

- **A paced-out action must never be counted as a failure.** `pacedOut(status)` is
  the only thing separating "wait and retry" from "give up", and every task that
  acts has to check it. Miss it once and pacing turns into a retry storm, which
  is worse than no pacing at all.
- **An index that advances before its action went out is a silent skip.** This
  bit `ReplantTask` the moment pacing existed.
- `SYLPHIE_SOURCE_DIR` is defined per suite in `tests/CMakeLists.txt` so a test
  can reach files in the source tree. Tests run from `build/bin`, so nothing
  relative works.
- The Lua examples are checked by **compiling** them (`luaL_loadbuffer`), not
  running them: running needs a bound bot and a loaded world, and a runtime
  failure there would be indistinguishable from a script written for a different
  situation.
- `LuaScript::run` returning success only means the chunk neither errored nor was
  interrupted: a chunk that yields inside `sleep()` and one that returns both
  come back that way. `LuaScript::refreshFinishedState` is what turns that into a
  state — Running while the runtime is `suspended()`, or the script has an event
  handler, or a live timer; Stopped once none of those hold, which is what makes a
  script that ran once show `stopped` instead of sitting there with a Stop button.
  Anything that acts on the state should use `state()`/`runtime->suspended()`, not
  the run result. Hot reload does.
- A timer is rescheduled when it fires: a one shot `after()` is marked dead, a
  repeating `every()` moves to its next deadline. Without that the entry stayed
  due and fired on every frame.

### Threading

`World` guards its tile array with a `std::shared_mutex`. Network writes take
the write lock inside `parse` / `applyTileUpdate` / the entity mutators. The
UI takes **one** read guard for a whole visible rectangle — do not lock per
tile, the draw calls cost more than the lock. `isWalkable` and `canTraverse`
deliberately do **not** lock, so a bulk caller holds a guard itself
(`Pathfinder::find` does).

`World` and `ItemDatabase` are neither copyable nor movable, so tests and
factories hand them out as `std::unique_ptr`.

`EventBus::subscribeDeferred` exists but still has no callers; the UI reads
worker-written state by taking a snapshot copy under a lock, the way
`ConsolePanel` and `PacketInterceptor` do. Follow that pattern rather than
inventing a new one.

Two worked examples of that pattern, both new:

- The login gate (`LoginController::beginSignIn`), the license popup
  (`LicenseDialog::beginExchange`) and the license card's redeem all publish an
  HTTP result through a `std::shared_ptr` slot holding a mutex and an atomic
  `finished` flag, and all capture the `LicenseService` **by value**. A worker
  holding a raw `UIManager*` or a raw service pointer is a use-after-free waiting
  for the user to close the window mid request. `LicenseDialog::poll` is also
  called before its open check, so a request that lands while the popup is
  closed is drained instead of lost.

=====================================================================
5.10 PROXYING — every byte of a bot's session goes through one proxy

This is the highest-value section for a reader who only reads one. Getting it
wrong leaks the user's IP to Ubisoft while the UI says it is proxied, which is
worse than having no proxy at all.

**The requirement.** A bot's traffic is *two* things, and for a long time only
the second was proxied:

| Traffic | Transport | What carries it |
| --- | --- | --- |
| The four web login steps | HTTPS/TCP | `HttpClient`, and now the SOCKS5 tunnel |
| The game session | ENet over UDP | `EnetSocket`, and now a local UDP relay |

GTBot-JS proxies the ENet half and leaves the web steps on the global `fetch`,
so the account's real IP reaches Ubisoft's web servers while the game traffic
appears to come from elsewhere. Sylphie proxies both halves, per bot.

**Where each half is wired:**

- `Bot::applyConfiguration` copies `BotConfig::proxyHost/Port/User/Password` into
  `ConnectionSettings::socks5` and sets `useSocks5`. Per bot, not global: the
  point of many bots is that each presents a different address.
- `BotConnection::connect` hands the same options to `GrowtopiaAuthenticator`,
  which sets them on the `HttpClient` used for all four steps.
- `BotConnection::connect` also starts a `Socks5UdpRelay` and points ENet at
  `relay_.localEndpoint()` instead of the game server.

**The UDP relay, and why it is shaped this way.** ENet speaks raw UDP, which a
TCP-only SOCKS5 proxy cannot carry. RFC 1928 UDP ASSOCIATE solves it with a
separate control connection that hands back the address of a UDP relay:

```
ENet ──UDP──▶ 127.0.0.1:<ephemeral>   (relay_)   ──┐
                                                   ├─ SOCKS5 proxy ─▶ Growtopia
       ◀──UDP── 127.0.0.1:<ephemeral>   (reply_)  ──┘
```

Three properties are load-bearing, and each was learned by breaking it:

1. **The control TCP socket is held open for the whole session.** Closing it ends
   the association at the proxy, and every ENet packet after that is dropped. It
   is the single easiest way to get a session that connects and then silently
   stops moving. `Socks5UdpRelay::stop()` joins the pump before closing it.
2. **Two loopback sockets, not one.** The proxy's relay sends replies to
   whatever source address it saw in the zero-length announcement. With one
   socket, a reply arrives on the same socket ENet sends from and is therefore
   indistinguishable from a packet ENet sent — so every reply gets wrapped and
   sent back to the proxy, forever. Two sockets make direction a property of
   the descriptor.
3. **The announcement is sent from the reply socket, and that socket stays open.**
   Announcing from a throwaway socket leaves the proxy with a dead return path:
   the session looks connected and receives nothing.

**Fail-closed (`F-24`).** `BotConnection::connect` returns an error when
`relay_.start` fails, and `HttpClient::openTransport` returns an error when the
tunnel fails. Neither falls back to a direct connection. A silent fallback is an
IP leak with a success message attached.

**DNS goes through the proxy too.** `socks5Handshake` sends a host *name* as
ATYP 0x03 rather than resolving locally, which is what curl's `socks5h://` does.
Resolving here would issue the DNS query from the real IP, leaking the very
thing the proxy was configured to hide.

**Two bugs in this area that were found and fixed; do not reintroduce them.**

- `socks5Handshake` used the non-blocking `Socket::receive` and treated a `0`
  return as "the proxy closed the connection". A non-blocking read returns `0`
  for *no data yet*, so the whole handshake raced and failed on its first read.
  It uses `receiveBlocking` now, with the per-call slice clamped to the caller's
  remaining budget.
- The connect request built the IPv4 address by slicing the string at fixed
  three-character offsets (`substr(i*3, 3)`). The octets are not at fixed
  offsets — `"127.0.0.1"` puts the last one at character 9 — so it sent garbage.
  It uses `inet_pton` now. It only ever worked because nothing tested it.

**Do not store a native descriptor as `void*`.** `reinterpret_cast<intptr_t>`
then back to an int turns "no socket" (`nullptr`) into descriptor **0**, which
is a valid open file. `Socks5UdpRelay` holds `std::optional<NativeUdpSocket>` for
this reason. In the test suite the symptom was the listener mysteriously dying,
because its teardown closed whatever had landed on fd 0.

Tests: `NetworkTests.cpp`, `Socks5Server` / `TcpOnlySocks5Server` /
`UdpSocks5Server` are in-process SOCKS5 servers; the round-trip test sends a
datagram through the association and checks it comes back, which is the only way
to know the relay carries anything rather than merely being established.

5.11 THE LOGIN GATE — why a bot login is not a loop

Growtopia soft-blocks an account that logs in too often, and a soft block
retried hard enough becomes a **24 hour lock on the account**. Fifty bots
started at once is exactly that traffic pattern. So the pacing is shared across
bots rather than living inside one bot's reconnect loop, because what the server
counts is per account.

`Bot/LoginGate.{hpp,cpp}` is that gate. One process-wide instance
(`BotConnection::sharedLoginGate()`); a second gate would defeat the serialisation,
which is the entire point.

| Rule | Value | Where it comes from |
| --- | --- | --- |
| Attempts are serialised | one at a time | — |
| Backoff after a transient failure | 3 s, then 15 s from the third | GTBot-JS `lib/bot_auth.js` |
| Transient failures before giving up | 8 | same |
| A soft block waits | 60 s | same |
| Soft blocks before giving up | 3 | same |

**Do not lower the 60 s.** GTBot-JS arrived at it by getting itself soft-blocked
with a shorter one, and its `AGENTS.md` warns against it explicitly. It is not
padding; it is the difference between a slow recovery and a locked account.

`Exhausted` and `WrongCredentials` are **terminal**. Retrying either is how a
bot locks an account it simply has the wrong password for.

The gate's clock and wait are injected, so the whole schedule is verified in
microseconds instead of by spending 15 real seconds. That is what
`LoginGate.*` in `CoreTests.cpp` does, with a `FakeClock` whose `wait` jumps to
the deadline it was given and throws if asked too many times — so a gate that
spins on a turn which never comes fails the test rather than hanging it.

**The wait is charged to the next `acquire()`, not to `report()`.** `report`
only records the outcome and pushes the deadline out; the caller discovers the
cost when it asks for its turn. Two tests pin that split down.

### 5.12 The cookie jar

The login endpoint answers **HTTP 419** without a session cookie, even when the
CSRF token in the body is correct, and the response body never mentions it. The
cookie is set by the page fetch in step 3 and has to be on the form post in the
same step, so `GrowtopiaAuthenticator` uses **one** `HttpClient` for all four
steps and the jar lives on that client.

`Network/CookieJar` is enough RFC 6265 to be correct for a handshake: domain
suffix matching at a label boundary, path prefix matching, `Max-Age` and
`Expires`, deletion on a past expiry. `Secure`, `HttpOnly`, `SameSite` and
`Priority` are parsed and ignored — none of them change what a non-browser
client should send, and honouring `Secure` wrongly would drop a cookie the login
needs. A `Domain` the host is not part of makes the whole cookie invalid rather
than host-scoped, which is what RFC 6265 §5.3 step 6 says.

`HttpResponse` carries a `setCookies` **vector** alongside the header map, because
a response routinely sets more than one cookie and folding them into a
name-keyed map silently drops whichever came second.

### 5.13 ASCII world rendering (no longer reachable)

`--world`/`--headless` were removed with the rest of the CLI (see the top of
this file), so `AsciiWorld` is no longer reachable from any entry point. It is
kept because the code and its tests are correct and a future headless mode could
want it; do not mistake it for a live feature.

`Game/Render/AsciiWorld.{hpp,cpp}` follows GTBot-JS's `game/minimap.js` closely
enough that the two can be compared side by side — that is the point: a
behaviour difference should show up as a different glyph, not as an argument.

The glyph table is deliberately coarse: item ids are thousands deep, so tiles
map to a small set of marks by category. Anything unmapped falls back to a
generic block. A renderer that pretended to more precision would make a
screenshot look authoritative when it is a guess.

`renderAsciiWorld` takes **one** read guard for the whole grid. Per tile would
mean a few hundred shared locks per frame and would interleave with tile update
packets, giving a frame that is half old and half new.

`Application::buildWorldSignature` is what stops an unchanged world being
redrawn every tick: it is a short string that changes exactly when the render
would differ. Rendering to find out whether anything moved is the work the
comparison exists to avoid.

5.14 ACTION PACING — the part that keeps the fleet out of trouble

Twenty bots that each act every 500ms produce a burst pattern the server can
attribute. Jitter is not decoration: it is what stops every bot in the fleet from
looking like the same bot. Mori (`src/bot/core.rs`) sleeps a flat `place_delay`
after every action and therefore synchronises its whole fleet; we randomise.

`Bot/ActionPacer.{hpp,cpp}` owns five clocks — Walk, Tile, Chat, Inventory,
Warp — each with its own base delay and a shared jitter window. They are
separate on purpose: one shared timer would mean a bot mid-walk could not say
anything for half a second. **Warp is the fifth** (added 2026-10-13, default
3000 ms) and is the slowest on purpose: a burst of `join_request`s is a burst of
world *loads* on the server, not movement, and reusing Walk's 500 ms would let a
rotation loop ask for a new world twice a second.

**The gate is one function.** `Bot::gate(ActionKind)` is called by `moveTo`,
`sendTileAction` (which covers place, punch and collect), `say`, `drop`,
`wear`, `collectObject` and `warp`. Nothing else sends a rate-limited packet. A
refusal happens *before* anything is sent, so a refused action never
half-happens.

**A refusal is not a failure.** It returns `BOT_ACTION_RATE_LIMITED` carrying
`retry_after_ms`, and `pacedOut(status)` in `BotActions.hpp` is how a caller
tells the two apart. Every automation task that acts returns `TaskState::Waiting`
on a refusal and retries next tick, because nothing was sent and the target is
still valid. Getting this backwards is what would turn a pacing refusal into a
failed task and then a retry storm.

Two subtleties that cost real time:

- `walkTo` is a loop over `moveTo`, so a paced-out step ends the walk
  mid-path. That is fine and it is why it returns the refusal rather than an
  error: the player's position advanced, so the caller's retry recomputes the
  path from where the bot actually is.
- `ReplantTask` only advances `index_` after an action actually went out. A
  paced-out place leaves the tile in front of the cursor, or the bot silently
  skips tiles.
- **`WorldRotationTask` had both of those bugs at once** (fixed 2026-10-13): it
  called `joinWorld` directly, which bypasses the gate entirely, and it
  advanced `index_` *before* checking whether the warp succeeded — so every
  refused world was silently skipped and the rotation drifted out of sync with
  the bot. It also used to send a redundant join on `start()`. It now warps
  through `Bot::warp`, waits on a paced refusal without moving the index, and
  only positions its index on start.

### 5.14b WARPING a bot

`Bot::warp(world, remember)` is the user-facing world transition;
`joinWorld` is the wire primitive and is what the *login* flow calls, because a
join there is not a verb the server rate limits the same way — the login gate
(5.11) already paces that. Three things make `warp` different, and all three
matter:

1. **It refuses unless the bot is online** (`isOnline(state)`). A join_request
   written from a disconnected bot would "succeed" at the socket level and then
   be answered by nothing, which reads as a hang rather than a refusal.
2. **It refuses a warp to the world the bot is already in**
   (`BOT_ALREADY_IN_WORLD`). The server would answer with a full world load of
   the world it is standing in, costing seconds and respawning the player for
   nothing. This is a distinct error code from the state refusal on purpose:
   the fixes are different ("start it first" vs "pick a different world"), and
   a user told the wrong one retries the same warp.
3. **It rides the Warp pacer clock**, so a rotation or a script loop cannot
   stack world loads.

It also **cancels running automation**, because every task caches tile lists and
player positions from the world it started in — leaving them running means the
task farms coordinates in a world that no longer exists, which looks like a
working bot doing nothing.

`canWarp()` is the same checks with **no side effects**: it peeks at
`pacer_.readyAt()` instead of consuming the slot and sends nothing. It exists
because the World page's *Warp* button needs to decide whether to enable itself
and what its tooltip should say, and the obvious way to do that — call `warp`
and see whether it worked — is a UI that warps the bot while merely looking at
it.

**World names are validated for printable ASCII, not just length.** A name
travels inside a newline-delimited pipe packet (`action|join_request\nWORLD\n`),
so a name containing `\n` does not arrive as a world, it arrives as a *second
action line* and the caller has gained the ability to send arbitrary verbs.
`joinWorld` only checks the length; `warp` is the hardened door.

Three entry points, all going through the same checks so they refuse
identically: the World page toolbar, `bots warp <id> <world>` /
`bots warp all <world>`, and the Lua `bot:warp(name)` / `bot:join(name)`. The
`remember` flag defaults to true only for the UI; the command and the script pass
false, because typing a world once should not silently move where every future
reconnect lands.

`Bot::reconnect` calls `pacer_.reset(nowMs())`. Carrying the deadlines across a
reconnect would make the first action of the new session refused for a delay
that has no reason to still apply.

Pacing is per bot (`BotConfig::pacing`), persisted to `bots.json`, and editable
on the bot detail page. `setSeedForTesting` exists so the schedule is verifiable
in microseconds; production seeds from `std::random_device`, because two bots
sharing a seed would defeat the entire class.

### 5.15 Presets and automatic collection

`Bot/Automation/Presets.{hpp,cpp}`. Two things in one file because the preset is
a list of tasks and the collection task is one of its entries.

**`AutoCollectTask` exists because farming could not pick things up.**
`FarmingTask` harvests a tile and only collects by standing on it, which is why
a farm leaves half its yield on the floor.

The packet is the part that is not guessable: `ItemActivateObjectRequest` carries
the **dropped item's own** pixel position and uid, not the player's. Sending the
player's coordinates looks like it works and collects nothing.
`GameUpdatePacket::objectActivate` is the builder and `Bot::collectObject` is the
verb; it rides the **Tile** clock because the server counts it as a tile request.

Three rules that are policy, not mechanics:

| Rule | Why |
| --- | --- |
| Gems (112) and essences collect with a full bag | They are currency and do not consume a slot. Leaving money on the floor for as long as the bag stays full — which for a farmer is always — is the wrong default. |
| `maxPerTick` (default 8) | Otherwise a busy world spends the whole tick collecting and starves the task that was actually farming. |
| `sent_` is only cleared on an empty pass | Otherwise it grows without bound. A *failed* send is retried on purpose: remembering a uid for a request that never left would silently drop the item. |

`stopWhenFull` is checked *after* the pass, not before it, because of the gem
rule above. Checking it first made the gem case unreachable.

`PresetLibrary` is one registry of `{name, description, build}`, not three flags
on three panels. `auto-farm` queues farming *then* collection, and the order is
asserted in a test: collecting first would pick up the previous cycle's leftovers
and starve the farm of a tick.

### 5.16 The proxy pool

`Bot/ProxyPool.{hpp,cpp}`, wired into `BotManager`. Three decisions are
load-bearing and each was got wrong first.

1. **Passwords never go in the pool file.** `host:port:user` is stored plainly;
   the password goes to SecureStorage under a key derived from host, port and
   user. A pool file is the thing most likely to be screenshotted or pasted into
   a chat, and a file of plain proxy passwords is a credential leak with an extra
   step. `importText` returns the passwords separately, keyed for storage, and
   never writes them back.
2. **Sticky is the default.** Round-robin moves a bot's address between
   reconnects, which invalidates the server's session for that address and looks
   like a ban. Sticky assignment is keyed on **bot id**, so it survives the pool
   file being re-imported in a different order.
3. **An empty pool is not an error.** It means "none configured" and bots run
   direct. Only a pool where every entry has failed three times is a failure, and
   then it says so rather than handing out a dead proxy that fails on connect
   twenty times with a worse message.

`udpCapable()` treats an **unprobed** entry as capable. Requiring a probe first
would make the pool unusable until somebody pressed the button.

`loadFromJson` replaces the pool wholesale and only once the new contents parse
— a half-loaded pool hands bots addresses the user just deleted — and it clears
the assignments, whose indices referred to the old list.

### 5.17 Certificate pinning

`TlsOptions::pinnedSpki`, checked by `TlsSocket::verifyPinnedKey` at the end of
the handshake.

**The pin is the SPKI, not the leaf certificate.** A leaf is reissued every few
months, so pinning one turns an ordinary renewal into an outage the user cannot
diagnose; the public key behind it is stable. This is what HPKP did and what the
CA/B Forum's HPHP draft settled on.

**Pinning narrows, it never replaces.** `verifyPinnedKey` runs *after* chain and
host verification, and an empty pin set is a no-op rather than a bypass. The
`unpinnedIsNotTheSameAsUnverified` test pins that down because the alternative
reading — "pinning implies the chain check is redundant" — would be a downgrade.

`pinSpkiSha256` refuses anything that is not 64 hex characters, normalising away
colons, spaces and case. A user pasting from `openssl s_client` brings all three;
storing an unmatchable pin would fail every handshake with an error naming the
fingerprint rather than the typo.

A mismatch reports `spki_sha256` in the error context, so the user can update the
pin. "Connection refused" against a verified chain is otherwise undiagnosable.

**Not yet wired into the UI.** `TlsOptions::pinnedSpki` is settable and
`pinSpkiSha256` is public, but no panel populates it yet; only
`Socks5UdpRelay` and the plain `TlsSocket` path exist to consume it.

**On Windows, OpenSSL has no compiled-in path to a trust store.** Before
2026-10-09 every HTTPS request on this machine failed at the handshake with
`TLS_CERTIFICATE_ERROR: unable to get local issuer certificate`, which killed
web login step 1 before it ever reached the server — `SSL_CTX_set_default_verify_paths`
"succedeed" but had nothing to load. `TlsSocket` now seeds the context from the
OS certificate store (`CertOpenSystemStoreW` ROOT, `_WIN32` only) when no
`caFile` is configured, so the certificates Windows accepts are the ones
OpenSSL accepts. A configured `caFile` still wins and the non-Windows path is
unchanged. Verified live: the app's own `HttpClient` fetches a real
`server_data.php` over `TLS_AES_256_GCM_SHA384`, and `NetworkTests` (65) pass.
The Web login flow (section 5.9) is therefore reachable from this machine;
a real live login was still not run (no account).

### 5.18 One ClientIdentity

`GrowtopiaConstants` grew a second block of fields so that the **two** login
packets draw from one place. They were inline literals in two functions, which is
how the redirect ended up sending `protocol|211` while the dashboard call sent
225 — the exact inconsistency PRD2 §5.2.1 asks to clean up.

The two sets genuinely differ and that is correct:

| | Web form / checktoken | Door redirect |
| --- | --- | --- |
| protocol | 225 | **211** |
| fz | 22243512 | 47142936 |
| cbits | 1024 | 1536 |
| player_age | 20 | 18 |
| GDPR | 2 | 1 |
| zf | 31631978 | -821693372 |

Both come from the reference clients. `redirectProtocol` is a *named* field with
a comment saying so, because the next person to read `211` next to `225` will
assume it is a bug.

`applyIdentityOverrides` (PRD2 F-14) takes a JSON object and returns **the list of
keys it applied**. That return value is the point: a config edit with a typo'd
key is then visible in the startup log instead of silently doing nothing.
`Application::startup` applies `client.identity` once, before any login can
start.

`mutableIdentity()` exists only so startup can write once; every other caller
reads `growtopiaConstants()` and a change mid-session would make two packets
disagree.

### 5.19b The proxy pool UI, the health check, and failover (PRD2 §7.6)

The old Proxy tab — local listeners, MITM/TLS interception, HTTP/HTTPS/hosts —
was **replaced** on 2026-10-13, per the owner's explicit approval (AF-1). The
engine that backs those listeners (`ProxyManager`, `HttpProxy`, …) still exists
and still starts its HTTP listener on `127.0.0.1:18080`; only the *page* changed.
The page is now about **outbound SOCKS5 proxying for bots**, which is what the
app actually uses.

Three top-level modes, `proxy.pool.routing`: `none` (direct), `single` (one proxy
for the whole fleet, the pool's first entry), `per-bot` (each bot draws its own).
This is a different axis from `ProxyAssignment` (`sticky`/`round-robin`), which
says *which* entry a bot pulls from the pool.

`Bot/ProxyHealth.{hpp,cpp}` is the periodic check. It runs a
`probeProxyUdp` per entry — a SOCKS5 TCP handshake plus a UDP ASSOCIATE — on the
task pool, capped at `proxy.health_max_concurrent` (default 8) in flight, and
writes the outcome through `ProxyPool::recordCheck`. Default cadence 15 s,
**floored at 5 s** (`setIntervalSeconds`), driven from `Application::frame`.
An entry is treated as down after 2 consecutive failures (`ProxyEntry::isDown`),
and a down entry is not handed out by `assign`.

The table's columns are the point: **TCP** (alive), **UDP** (can carry the game
— a proxy that passes TCP but refuses the association is tagged `No UDP`, not
marked down), **GT** (game-server reachability, **on demand only**), latency,
assigned bots, last check.

**The GT column is deliberately not periodic.** It runs `GrowtopiaAuthenticator::
fetchServerData` through the proxy and then opens a `Socks5UdpRelay` to the
server `server_data` named. Doing that for a whole pool every 15 s is the
burst-login pattern the login gate (§5.11) exists to prevent — a hundred proxies
each opening a game session on a timer. The panel's per-row **Test** button runs
it; the scheduler never does. Documented as the ceiling: add a scheduled GT check
only if a game session per proxy per interval is acceptable.

Failover (`proxy.failover`, default `stop`) is enforced in
`BotManager::failoverIfNeeded`, called before `start`/`reconnect`. Under `stop`
a bot keeps its proxy and the connect fails closed. Under `failover`, if the
bot's current proxy is down, a healthy entry is assigned and pushed through
`Bot::updateConfig`. **Neither path falls back to a direct connection** (F-24).

Passwords never enter the pool file (`proxy.pool` in config holds host/port/user
and a credential *key*); they live in `SecureStorage` (F-4).

5.19 LICENSING — the gate, the envelope, the heartbeat and the bot cap
=====================================================================

**The heartbeat is what makes a revoke mean anything.** The envelope the client
holds is a signed blob that stays valid for its own lifetime, and nothing in it
changes when an admin revokes the code. Without a heartbeat a revoked license
keeps working until that envelope expires. So:

- the server answers `POST /v1/heartbeat`, re-checking entitlement and re-issuing
  a fresh envelope (which is how a bot-count change reaches a running app);
- `LicenseClient::heartbeat` returns a `HeartbeatResponse` carrying it plus the
  server's own `next_in_seconds`, so the cadence is the server's to set;
- `LicenseService::heartbeat` runs on the task pool and distinguishes a **refusal**
  from an **unreachable server**, because the two need opposite responses;
- `Application::maybeHeartbeatLicense` schedules it from the frame loop, and
  `AppContext::noteLicenseRefused` locks the app when it is refused.

**The asymmetry, which is the part worth arguing about.** When the server cannot
be reached, the license **keeps working** and the UI says so
(`LicenseState::offlineGrace`). The envelope verified locally and nothing has
invalidated it. Locking a paying user out because their proxy blinked is worse
than the revocation delay it buys. The grace is bounded
(`kOfflineLockSeconds`, 30 minutes) and past that the app reports `reason ==
"grace"` and stops — at which point the trade has tipped the other way.

The code is stored beside the envelope under `license.code`, because a heartbeat
has nothing to quote without it, and cleared with it so a later sign-in cannot
heartbeat against the previous license's code.

`machineId()` composes several signals rather than one — `/etc/machine-id`,
DMI `product_uuid` and `board_name`, `/proc/cpuinfo` model on Linux;
`MachineGuid`, volume name and serial, CPUID on Windows. Each is length-prefixed
when appended, because without the prefix `"ab"+"c"` and `"a"+"bc"` hash the same
and moving a character between two signals would leave the id unchanged. The
result is salted per application and truncated to 32 hex characters: long enough
that a collision is not practical, short enough for a user to read aloud in a
support thread. **Only the hash leaves the process.**

The app is not usable without a license. The gate is the whole viewport, not a
modal over a running app: `UIManager::renderFrame` returns early and draws only
`drawLicenseGate()` until `signedIn_` is true. There is no headless or `--exec`
path any more (the CLI was removed); every entry point is the gated GUI.

The flow, and the order that matters:

```
code  ->  POST <activation_url>/v1/activate  ->  envelope  ->  verify  ->  store
```

1. `AppContext::restoreLicense()` runs inside `Application::startup`, once, before
   anything reads the license. That is the only place a restore happens: the
   gate, the `license` command and the footer popup all read that one answer.
   Two independent restores is how a windowed run and a headless run end up
   disagreeing. It performs no network I/O — a machine that cannot reach the
   server still starts, it just reports the license it already has.
2. A code is exchanged on the task pool. The worker captures the service and the
   result slot by value.
3. The envelope is `{"payload":"<base64>","signature":"<base64>"}`, signed
   RSASSA-PKCS1-v1_5 over SHA-256 by the server. Only the **public** key is in
   `src/Core/LicenseKeys.hpp`; the private key lives with the server and must
   never enter this repo.
4. Verified envelopes are stored in `SecureStorage` under `license.envelope`,
   never in `sylphie.json`. `license.key`, `license.edition` and
   `license.online_validation` were removed from `Config` because nothing read
   them any more and a plaintext license field is a bad thing to leave lying in
   a config file.

**`max_bots` is a hard cap, not advice.** `BotManager::create` takes the stricter
of `bots.max_bots` (the user's own guard rail) and the license cap, and reports
which one bound — `LICENSE_BOT_LIMIT_EXCEEDED` when the license did, so the
message says "ask the seller" instead of "edit a number in a text file". A
payload with no `max_bots` field means unlimited, because that is what every
license issued before the field existed means. A `max_bots` that is present but
is **not an integer** is rejected outright: `getInt` would read a string or a
`null` as `0`, and `0` is unlimited, so a typo at the minting tool would hand
out an unlimited license. That is the one direction a mistake must not go.

Server: `~/Desktop/luminous-license-server`, Node + TypeScript + Fastify +
`node:sqlite` + discord.js, 29 tests. `npm run keygen` writes the private key
(0600, refuses to overwrite) and prints the public key to paste into
`LicenseKeys.hpp`; its test suite asserts the compiled key still matches the
private key on disk, so an unrotated key fails loudly. Payment is manual;
`/grant` is the admin path. See its `README.md`.

Its tables beyond the original three are **additive**; an existing database keeps
working and nothing rewrites it:

| Table | Why |
| --- | --- |
| `users`, `roles` | `/register` and the Owner/Admin/Reseller hierarchy. A default role of `user`, never admin. |
| `sessions` | one row per (license, machine); `started_at` is preserved across heartbeats because when the client connected is a different fact from when it last checked in. |
| `session_addresses` | **separate from `sessions` on purpose.** `sessions` holds one row per machine, so its `ip` column is only the *current* address and a key moving between two would show one address instead of two — the signal would disappear exactly when it appears. |
| `hwid_history` | what the binding was before each reset, so "this key has been on three PCs" is answerable after `licenses.machine_id` has been overwritten. |
| `session_failures`, `notes` | refused heartbeats and owner-facing timeline entries, in the same database as the licences. A failure count that can disagree with the authorisation it is counting about is worse than no count. |

The HWID reset limit is counted from the **audit** table rather than from
`hwid_history`, because a reset performed on an unbound license writes no
history row and would not be counted — and that is exactly the reset a user asks
for when they say "it says my PC is wrong" on a license they never activated.

Tests: `tests/LicenseTests.cpp`, 23 cases covering the payload round trip, a
missing `max_bots`, an impossible or non-integer one, a tampered payload, a
foreign key, a machine mismatch, expiry, malformed envelopes, offline restore,
all three cap orderings, machine-id stability and opacity, and five heartbeat
outcomes. The heartbeat tests run against a real loopback HTTP server rather
than a stubbed client: `HttpClient::perform` is not virtual, and making it
virtual only so a test could replace it would be the wrong trade.

=====================================================================
7. GOTCHAS
=====================================================================

- The command line is gone: every flag (including `--help` and `--version`) exits
  2 with usage on stderr. There is no `--exec` pump any more.
- Credentials never go through the config file — they use `SecureStorage`.
- Never commit key material. The license private key belongs nowhere in the repo.
- **No dummy data, anywhere.** Every number on screen comes from real state. If
  a value is not available, show an honest empty or error state instead. When
  the old world model was replaced, the tile inspector's `health`, `owner` and
  `spawn net id` rows were deleted rather than kept, because the real wire
  format carries no per-tile health or owner.
- `docs/scripting.md` was corrected on 2026-10-16 against the bindings in
  `src/Scripting/Bindings/*`. It now records the real surface, including the
  verbs that are honest no-ops and the four `scripts.*` keys that are read but
  unused. Keep it in sync when a binding changes.
- `BotConnection::connect()` no longer builds a login manager of its own: the
  `LoginManager` class and its hardcoded port are gone, and the address comes
  from the `server_data` handshake. There is no `network.login_port` setting
  either, because a value offered there would be a guess that quietly sends the
  bot to the wrong machine.
- **`Edition` is ordered, and the order is the permission model.** `FeatureFlags::has`
  compares `edition >= requiredEdition(feature)`. `Development` used to be `0`,
  which put it *below* `Free`, so a development build failed **every** feature
  check — including `bots`, with a valid Pro license and the message
  "this edition does not include bots". The enum is now `Free < Pro < Ultimate <
  Development`. Nothing persists these numbers (the payload carries `edition` as a
  name), so reordering is safe; putting `Development` back at the bottom is not.
  `has()` also consults the override table, which it used to ignore, so
  `setAllOverrides` actually bites. Tests: `Features.*` in `CoreTests.cpp`.
- **There are two event families, and the same tag means two different layouts.**
  `Bot/BotEvents.hpp` holds the typed payloads that the bot engine actually
  publishes (`BotDisconnectedEvent`, `BotWorldEvent`, `BotConnectedEvent`, …), and
  `Core/EventBus.hpp` holds older same-tagged structs (`core::BotEvent`,
  `core::WorldEvent`). The layouts do **not** match:
  `BotDisconnectedEvent` is `{botId, botName, DisconnectReason, detail}` while
  `core::BotEvent` is `{botId, botName, from, to, detail}`. Casting between them
  makes `detail` land on the enum plus the head of a `std::string` — a null data
  pointer with a non-zero length, which segfaults in the copy. This was a real
  crash on every shutdown with a bot attached. `LuaManager::buildPayload` reaches
  every payload by `dynamic_cast` and returns false on a mismatch, so a
  wrong-shaped event is skipped rather than reinterpreted. **Use `dynamic_cast`
  for anything published on the bus**; `core::Event` has a virtual destructor.
  Tests: `Scripting.*` in `GameTests.cpp`.
- `toString(DisconnectReason)` is display text (`"server closed"`) and may be
  reworded. Scripts branch on `disconnectReasonName()` (`"ServerClosed"`), which
  is the stable enum spelling. Same for the other Bot enums: display string and
  machine token are separate on purpose.
- `getaddrinfo` blocks with no timeout of its own, and neither `SO_RCVTIMEO` nor a
  socket timeout covers it. On an unreachable resolver it blocks for the
  resolver's whole retry schedule — over two minutes, so a login looks hung.
  `NetworkUtils::resolve` now runs it on a detached thread with a 5s budget. The
  thread is deliberately detached: a `std::future` destructor blocks on a
  not-yet-ready promise, which would reintroduce the wait being avoided.
- **A detached thread that captures `this` is a use-after-free, not a leak.**
  ASan found this in `HttpsProxy` and `HttpProxy`: each spawned a per-connection
  worker that read `capture_`, `filter_` and `connections_` through `this`, and
  `ProxyManager`'s destructor deleted the object while a tunnel was still
  pumping. It reproduced roughly one run in six as `malloc(): unaligned tcache
  chunk detected` or `corrupted double-linked list`, with no useful stack,
  because the freed memory was a `std::vector` inside the proxy. Both proxies
  now keep their workers in a `workers_` vector that `stop()` joins. The rule:
  **no `.detach()` on a thread whose body touches a member.** Join in `stop()`,
  after closing the listener so no new worker starts.
- A `std::atomic<bool>` plus a `std::mutex` around a *reason string* is a common
  pairing here; note that `std::lock_guard` deduces a `const std::mutex` from a
  `const` `this` and will not compile. `AppContext::licenseRefusalReason` uses an
  explicit `const_cast` on the mutex rather than marking it `mutable`, because
  the heartbeat task genuinely writes it and `mutable` would hide that.
- **`LogSink` writes are asynchronous.** `Logger::drain()` empties the queue it
  sees; a record logged immediately after can land in the next batch. Tests that
  assert a sink received something must poll with a bounded retry rather than
  checking once. `Logger.sinksReceiveRecords` in `CoreTests.cpp` is the example.
- An assertion that depends on the wall clock crossing a boundary will fail
  about one run in six and look like a real intermittent bug. Two were real and
  are now pinned: `Update.reportsNewerReleaseFromManifest` needed a non-zero
  minimum interval (with zero, the second check really does run again and the
  timestamp moves), and `AsciiWorld`'s viewport arithmetic needed the world
  bounds written out rather than assumed.
- **`inet_pton` needs a real buffer even when you only want the return value.**
  Passing `nullptr` segfaults on exactly the input that parses, because glibc
  writes through the address unconditionally.
- A `recvfrom` returning **0** is a zero-length datagram, not "nothing
  arrived". SOCKS5's UDP ASSOCIATE is announced with one, and treating it as a
  would-be retry loop means the proxy never learns where to send replies.
- GCC 16 fires a **false positive** `-Warray-bounds` on a `std::vector` that
  grows past the size of its initialiser. It was found in `Socks5.cpp` and fixed
  by `reserve()`ing the known final size. It is a compiler bug, not a real
  overrun: the same pattern reproduced on an untouched copy of the tree, so if
  another one appears, confirm it against a pristine copy before "fixing" real
  code.

=====================================================================
8. NOT STARTED
=====================================================================

**The end-to-end live login has been run and works (2026-10-11).** With
`protocol=225` and `gameVersion=5.59` (the current retail client), a real
Growtopia account went through server data → dashboard → ltoken → ENet
`ServerHello` → an `OnSendToServer` redirect (hop 1) → a second `ServerHello` →
`logon accepted`, then `action|enter_game` delivered the world data (inventory
and balance arrived) and the bot stayed online until the app shut down. The
composition nobody had tested together — cookie jar, web handshake, the login
gate, the redirect identity and the two-step ENet login — is proven against the
real server.

Two adjustments were needed before it worked, both now in this file:

- **`gameVersion` had to match the current client.** 5.51 and 5.55 both drew a
  live `action|set_url` "Download Latest Version" + `action|logon_fail`; 5.59
  is accepted. Protocol 225 is stable. When it fails again with "Download
  Latest Version", bump the version — see section 5.9.
- **The dashboard answers "Please try login again." to recent logins**, and the
  same body succeeds minutes later. `GrowtopiaAuthenticator` now classifies it
  as a soft-limit, retries with a 3 s then 15 s backoff (matching GTBot-JS
  `bot_auth.js`), and reports `LoginFailure::RateLimited` when every try is
  soft-limited — which the login gate paces at 60 s. It is still worth one
  headless test over a cold gap before assuming the account is unusable.

**The next frontier is the world itself (see 5.5d).** The entry conversation is
implemented — `enter_game` followed by a `join_request`, and a `join_request`
answering `OnRequestWorldSelectMenu` — but the final hop `SendMapData` →
`InWorld` has not been observed live, because the runs that would have reached
it each spent a login on auto-start and soft-limited the account. Verify with
one cold run: `bots.auto_start` false, then press Start for exactly one bot,
then read the log for `join_request` → inventory →
`SendMapData`. Pace every retry by 5.11 — the dashboard counts logins, not
intentions.

**Discord Rich Presence is implemented** (2026-10-13), in
`Core/DiscordPresence.{hpp,cpp}`, pumped from `Application::frame`.

It speaks Discord's IPC protocol **directly** over `\\.\pipe\discord-ipc-N` — a
u32 opcode, a u32 length, then that many bytes of JSON — rather than vendoring
`discord-rpc`. That is deliberate: PRD v0.2 §1.2 forbids adding a dependency
without approval, the protocol is four opcodes, and upstream `discord-rpc` is
unmaintained. Verified frame-by-frame against a fake server (see below).

Four things that are load-bearing:

- **The application id lives in config (`discord.app_id`) and defaults to
  empty.** It belongs to an application registered at discord.com/developers and
  there is no default value, so an unset id means "no presence" and nothing else.
  There is deliberately **no placeholder id compiled in**: a placeholder would
  make the app look wired up while never working. Setting a wrong id is not a
  crash — Discord answers the handshake with CLOSE, which the code reports once
  as `discord refused the application id`.
- **Discord not running is not an error.** It is the normal state for most
  launches, so failure is silent and retried every 15 s. Never surface it to the
  user.
- **Closing the pipe is what clears the presence**, so a crash cannot leave a
  ghost presence. No shutdown handshake is required; the CLOSE frame is best
  effort.
- **`pid` is not cosmetic.** Discord ties the presence to the process, which is
  the crash-safety story above.

Two bugs found while verifying this, both of which would have shipped broken:

- The `SET_ACTIVITY` frame was **never written**. The loop computed the payload,
  set a `send` flag, and fell straight through to the reply read. The symptom was
  a successful handshake followed by silence, which looks exactly like "Discord
  accepted it" until you read the transcript. `buildActivityPayload` was an unused
  function in an anonymous namespace, and nothing warned about it.
- The presence text used `·` (U+00B7) in a narrow string literal. It arrived as
  `A?` on the payload. **Keep that string ASCII**: it crosses a source file
  compiled without a guaranteed `/utf-8` into a UTF-8 wire payload.

Verified by pointing the probe at a throwaway pipe name and running a fake
Discord server (`NamedPipeServerStream`, byte mode) through the whole
conversation: HANDSHAKE `{"v":1,"client_id":"..."}` → READY with
`heartbeat_interval` honoured at the **top level** of the frame (not inside
`data`, which is the easy mistake) → SET_ACTIVITY with the expected payload →
reply consumed → CLOSE. Then the probe name was reverted and the real
`discord-ipc-0` confirmed to answer a bogus app id with CLOSE.

**To turn it on:** create the application at discord.com/developers, upload an
asset whose key matches `discord.large_image` (default `sylphie`), and set
`discord.app_id` to the numeric Application ID. `discord.invite_url` defaults to
`bit.ly/LuminousHub`, the same link the footer uses.

`Core/Version.hpp` holds the version constant that appears in the presence.
