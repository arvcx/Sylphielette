# AGENTS.md

## 2026-11-09: world-entry disconnect and ping audit (ban cause unconfirmed)

The local log records an AUTO-BANNED BY SYSTEM message about 0.45 seconds
after world data arrived. This is timing evidence, not proof of which packet
caused it. Do not claim an anti-ban fix without live evidence.

- `BotConnection::pumpOnce` must not flag `SocketState::Connecting` as session
  loss: a subserver redirect creates an asynchronous ENet connection. A stale
  loss flag could otherwise be consumed after the new world is loaded.
- Ping replies previously used player net IDs and position, plus `kSync`.
  `GrowTrace/captures/trace-20261030-145534.log` lines 136-139 and 251-254
  instead show a decimal challenge hash in target_net_id, reach in pixels
  (64/64 in these captures), and flags zero. The hash rotates left by five
  from 0x55555555 and adds each decimal character, **without a NUL**. Do not
  reuse the login hash, which includes a NUL. These fields are corrected and
  pinned by `GameUpdate.pingReplyMatchesCapturedChallengeAndReach`.
- The later in-world reply carries jc=1 and echoes the server's
  SetCharacterState value and movement speed/gravity. Both 2026-10-18 and
  2026-10-30 captures show this second form; Zephyr now sends it only when
  the world is loaded. An early reply stays in the pre-world form.
- `GrowTrace/captures/trace-20261030-181823.log` records every outgoing
  non-extended GameUpdatePacket as 61 bytes: 4-byte outer message ID, 56-byte
  update header, then one zero byte despite extraDataSize=0. Zephyr sent 60.
  `GameUpdatePacket::toPacket()` now adds the observed trailing byte for an
  empty update. `serialize()` still represents the 56-byte header, and real
  extended payloads are not padded. The protocol test pins both lengths.
- No live login was spent during this audit. The server's ban decision and
  whether these corrections resolve it remain unverified.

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

**Newest work is the block "Finished as of 2026-11-06c (security hardening
v2.0: signed update manifests, /sdl+/guard:cf, release gate — read before
touching `UpdateChecker`, `LicenseKeys.hpp`, `Directory.Build.props`, or
`tools/sign-zephyr.ps1`)" below.**

**The block below is "Finished as of 2026-11-06b (Move by Chat owner
commands, sub-tile smooth walk — read before touching `Bot::tick`'s chat
handling, `BotConfig::chatOwner`, or `pumpWalk`)" below.**

**The block below is "Finished as of 2026-11-06 (PnB pacing, universal store formats, per-IP login lanes, proxy speed, MSVC build config, PRD v1.0/v1.1 UI — read before touching `PlaceBreakTask`, `ProviderToken`, `LoginGate`, `ProxyHealth`, `Directory.Build.props`, or the Proxy/Database/Bots/Console panels)" below.**

**The block below is "Finished as of 2026-11-05d (seller-token login, three-packet placement, PnB hardening, AutoCollect standalone, Inventory buttons — read before touching `validateProviderToken`, `tileAction`, `PlaceBreakTask`, or `BotDetailPanel::drawReachGrids`)" below.**

**The block below is "Finished as of 2026-11-05c (a placement is THREE
packets — the standing reset closes it — read before touching `tileAction`,
place, or the PnB task)" below.**

**The block below is "Finished as of 2026-11-05b (the seller-token login
is SOLVED: the exchange exists but only answers the macOS claim — read before
touching `validateProviderToken`, the seller record format, or the Proxy
page's GT column)" below.**

**The block below is "Finished as of 2026-11-05 (the project is Zephyr
now, and one string was deliberately left with the old name — read before
renaming anything, touching `kMachineIdSalt`, `Storage::kLegacyFolderName`, or
the ICO)" below.**

**The block below is "Finished as of 2026-11-05 (same host:port can
hold different proxy credentials, and a bundled ltoken is not automatically a
provider token — read before touching `ProxyHealth`/`ProxyPool::recordCheck` or
`looksLikeProviderToken`)" below.**

**The block below is "Finished as of 2026-10-31s (Proxy and Switch now
import .txt files: a drop from Explorer or the Import .txt picker — read before
touching the GLFW drop callback, `PanelContext::droppedFiles`,
`parseAccountFile`, or the Proxy table's fit check)" below.**

**The block below is "Finished as of 2026-10-31r (the text pass: the
type scale was being double-scaled by the monitor DPI, the header subtitle
floated a line above its own baseline, and the copy mixed cases and "(s)"
plurals — read before touching `TextStyleScope`, `drawHeader`/`sectionLabel`'s
caption placement, `propertyRow`/`emptyState`, or the Switch table's column
ids)" below.**

**The block below is "Finished as of 2026-10-31q (the PRD dark-theme
pass: every single on/off control is the same switch, section and header
captions share a baseline, Proxy's Save has its own row, and the Bots/Fleet
tables keep their columns and row actions at 860px — read before touching
`toggleSwitch`, `sectionLabel`/`drawHeader`, `DataTable`'s column setup,
`BotsPanel::drawTable`, `FleetPanel::draw`'s stat tiles, or `ConsolePanel`'s
destructor)" below.**

**The block below is "Finished as of 2026-10-31p (the tab-strip ghost
box, one padding scale for every page and card, and a balanced PnB tab — read
before touching `sectionTabs`' animation, `beginPanelPage`/`beginCard` padding,
or the title bar's right inset)" below.**

**The block below is "Finished as of 2026-10-31o (the polish pass: one
hairline per group instead of per row, a header that states the page's purpose
and the missing bot, and the Bots toolbar as one row — read before touching
`endToolbarRow`, `drawHeader`'s pill, the status bar fallback, or
`BotsPanel::draw`)" below.**

**The block below is "Finished as of 2026-10-31n (a whole-app UI/UX pass:
a type scale, one button/tab/section vocabulary, a header that names the selected
bot and a bottom status bar — read before touching `UITheme`'s `TextStyle`,
`sectionLabel`, `confirmAction`, `sectionTabs`, `beginToolbarRow`, the header/rail,
or any page that was re-laid-out)" below.**

**The block below is "Finished as of 2026-10-31m (the place-and-break
card is two steps for a new user: tap tiles, pick a block — read before touching
`BotDetailPanel::drawReachGrids`)" below.**

**The block below is "Finished as of 2026-10-31l (the login no longer
eats the world-select menu — verified live — and place-and-break now says when
it did not start — read before touching `acknowledgeLogon`, the PnB card's
Start, or `PlaceBreakTask`'s refusal logging)" below.**

**The block below is "Finished as of 2026-10-31k (the item-data refresh
is no longer sent during login — it ate the world-select menu; it is an
on-demand Inventory action now — read before touching `acknowledgeLogon`,
`BotConnection::requestItemData`/`joinWorld`, or `Bot::dispatchGameUpdate`)" 
below.**

**The block below is "Finished as of 2026-10-31j (a world join from the
world-select screen never sent its request on the channel the door reads, and
the bag is finally verified live — read before touching
`BotConnection::joinWorld`/`makeJoinRequest`, `acknowledgeLogon`, or
`Bot::handleServerText`)" below.**

**The block below is "Finished as of 2026-10-31i (the bag is not sent at
login, so the Inventory tab names which of three states it is in; place-and-break
takes a typed item id and runs until the bag is empty; GrowScan is a card page —
read before touching `BotConnection::performLogin`, `acknowledgeLogon`,
`Bot::applyInventoryState`, `PlaceBreakTask`, or `GrowScanPanel`)" below.**

====================================================================
=Finished as of 2026-11-06c (security hardening v2.0: signed update
manifests, /sdl + /guard:cf, release gate — read before touching
`UpdateChecker`, `LicenseKeys.hpp`, `Directory.Build.props`, or
`tools/sign-zephyr.ps1`)
====================================================================

Full audit, threat model and honest limits: **`docs/SECURITY-HARDENING-v2.md`**
(the deliverable of the v2.0 pass; read it before extending any of this).

**Signed update manifests — the one real gap closed.** The update manifest
was unauthenticated, so the per-asset `sha256` sat in a body any hostile host
could rewrite. `UpdateChecker` now consumes a signed envelope:
`{"payload": "<base64 release JSON>", "signature": "<base64
RSASSA-PKCS1-SHA256 over the decoded payload>"}`. The signature verifies
**before anything inside the payload is read**; a bad signature refuses the
manifest whole (`UPDATE_MANIFEST_SIGNATURE_INVALID`, code 854) and the check
fails. A legacy unsigned manifest still parses for availability but is
flagged `signatureVerified = false` and logged at WARN — its sha256 is a
courtesy, not a trust anchor. `parseSignedRelease(json, publicKeyPem)` is
public and pinned; the checker's end-to-end path (loopback HTTP server →
verify → `signatureTrusted()`) is pinned too. The verification key is
`keys::kManifestPublicKey` — today the license server's keypair (one key
ceremony), a separate constant so it can rotate independently;
`ZEPHYR_MANIFEST_PUBLIC_KEY` overrides at runtime, compiled out of Release
exactly like the license key override. The signer is
`tools/sign-release-manifest.mjs` (Node, zero deps; key from `--key` or
`ARVC_RELEASE_KEY`, never in the repo). The signed bytes are the payload
exactly as served — the verifier never re-serializes JSON.

**Release MSVC hardening.** `Directory.Build.props` Release adds `/sdl`,
`/guard:cf` (compile) and `/GUARD:CF` + explicit `/HIGHENTROPYVA` (link).
Verified with `dumpbin /headers`: High Entropy VA, Dynamic base, NX
compatible, Control Flow Guard all present. `/MD` stays rejected — the vcpkg
triplet is `x64-windows-static` and the product runs without the VC++
Redistributable. One scope exception: `third_party/enet/*.c` compiles with
`SDLCheck=false` (per-file metadata in `vs/ZephyrEngine.vcxproj`) because
`/sdl` promotes enet's long-standing C4703s to errors. **Release smoke
test:** a green link with the old flags is not evidence the new ones still
build — after touching these, build Release, not only Debug.

**Release gate.** `tools/sign-zephyr.ps1` now ALWAYS verifies after signing
(verify failure throws; an untrusted self-signed chain stays a warning). New
`tools/make-release.ps1` is the single production gate: sign + verify
Authenticode, sign the release manifest, write `RELEASE-INVENTORY.txt`
(sha256 per artifact); a signing failure is "not a production release", said
in one place. Credentials are `ARVC_PFX_PASSWORD` + `ARVC_RELEASE_KEY` from
the environment, never committed.

**Testing.** CoreTests is 45/45: `Update.signedManifestVerifiesAndTamperedOneIsRefused`
(valid signs, one flipped payload byte refused, foreign-key manifest refused,
unsigned flagged, garbage base64 refused without crashing — runtime-generated
RSA pair, the LicenseTests pattern) and
`Update.checkerTrustsOnlyVerifiedManifests` (end-to-end through a loopback
HTTP server). Baseline after this pass: GameTests 226/226, UITests 27/27,
ProtocolTests 31/31, CoreTests 45/45, smoke exit 0. CoreTests still runs
through a throwaway clone of ProtocolTests.vcxproj (§1); the clone
**overwrites ProtocolTests.exe** — delete the clone and rebuild
`vs\ProtocolTests.vcxproj` afterwards.

**Audit result (no change needed):** licensing is already server-
authoritative (heartbeat re-issues signed envelopes; refusal locks the app;
7-day grace is the only offline window); secrets already live in DPAPI
SecureStorage and never in logs (token *shape* is logged, never the value);
no private key or backend secret is embedded; tamper signals
(`SecurityIntegrity`) already feed both the gate and bot creation. What
stays true and is written down rather than fixed: the client-side gate is
patchable in principle (heartbeat is the boundary that matters), RTTI names
survive (`/GR-` rejected with a measured probe), and no packer/virtualization
was added. **Not measured:** Release-binary timings (needs elevation + a
license); the CFG overhead quoted is the vendor's, not a measurement here.

**Move by Chat + smooth walk (2026-11-06b — read before touching `Bot::tick`'s
chat handling, `BotConfig::chatOwner`, or `pumpWalk`).** Overview's **Movement**
card carries **Move by Chat** below its pad and Say row (caption "Move by
chat", an **Owner GrowID** field, one compact hint line) — a full-width card of
its own made the tab scroll for one field, so it was merged on the same day.
(`BotConfig::chatOwner`, persisted as `chat_owner`, empty = feature off). Only
chat from that GrowID moves the bot — matching is case-insensitive and
whitespace-trimmed, and an empty owner matches nothing. Commands (verbs are
case-insensitive, coords are non-negative ints split on comma/space):
`!moveto x,y` walks this bot (pathfinding, cancels automation); `!walkto` with
no coordinates makes the bot reply in chat with its own fleet number (the
BotManager id, `token_bot1` = 1 answers "1"); `!walkto n x,y` walks ONLY bot n
and every other bot ignores it — an unindexed `!walkto` deliberately never
walks, because a fleet would otherwise stampede to the same tile. Malformed
input (missing/non-numeric/negative coords, `!moveto,10,20`, trailing commas,
4+ numbers) is ignored. The reactor records a pending command under a mutex
next to the (unchanged) `BotChatEvent` publish; `Bot::tick` drains it after the
`startPaused` early-return, so a paused bot neither walks nor talks. Pinned by
`Bot.chatMoveParserReadsMoveForms`, `chatMoveParserReadsWalktoClaimForms`,
`chatMoveParserRejectsMalformedCommands`, `chatMoveOwnerMatches...`. The field
lives in BotDetailPanel.cpp's Movement card (`chatOwnerText_`/
`chatOwnerBotId_` seeding, Enter commits via `updateConfig` + `bots->save()`).

**Walking is sub-tile smooth.** `pumpWalk`'s walkable branch no longer sends
one full-tile State packet (a 32px blink every pacer interval); it sends one
4px substep per tick — 8 substeps per tile leg, interpolated in world pixels
from the player's live pixel position toward the step tile's canonical pixel
(y +2), through the same `playerUpdate` (kWalk|kStanding, no new flags —
there is no separate animation packet in any capture; the walk animation is
rendered from the flag plus the position stream) and the same
`players_.updatePosition` bookkeeping. The Walk gate is consumed once at the
leg's first substep (paced-out keeps the destination and retries, as before);
substeps 2..8 are continuations and go out ungated. Leg state (`walkLegX_/Y_`,
`walkLegStep_`, `walkLegGated_`, `walkLegFromX_/Y_`) lives under `walkMutex_`
and resets in `walkPath`/`stopWalk`; a re-plan that changes the step tile
mid-leg restarts the leg from the live pixel position. `moveTo` (dpad, Lua,
automation) is unchanged, and so is the dig branch. The arithmetic is pinned
by `Bot.walkSubstepsInterpolateAcrossOneTile` (static `Bot::walkSubstep`,
same testability pattern as `tileInReach`).

Verified 2026-11-06b: Debug + Release build clean; **GameTests 226/226**
(5 new cases), UITests 27/27, ProtocolTests 31/31, smoke exit 0. The Move by
Chat card captured at 1440×900 (below Movement, above Preferences). **Not
verified live:** owner-chat movement in a real world, and the smooth walk's
server acceptance — both need an unbanned account; the smooth walk in
particular changes the packet *rate* (8 State packets per tile instead of 1),
which a live run must confirm the server tolerates (the 500ms Walk pacer is
unchanged, so the per-tile action rate is the same).

====================================================================
=Finished as of 2026-11-06 (PnB pacing, universal store formats, per-IP
login lanes, proxy speed, MSVC build config, PRD v1.0/v1.1 UI — read
before touching `PlaceBreakTask`, `ProviderToken`, `LoginGate`,
`ProxyHealth`, `Directory.Build.props`, or the Proxy/Database/Bots/
Console panels)
====================================================================

**PnB pacing is per-bot and per-verb.** `BotConfig::pnbPunchMs` /
`pnbPlaceMs` (`pnb_punch_ms`/`pnb_place_ms`, default 110ms, clamp
10..60000) gate the PnB loop's punch and place separately; Lua mirrors
them as `bot.pnb_punch_ms` / `bot.pnb_place_ms`. PnB foreign-block
breaking: every selected tile holding a foreign foreground block is
punched with budget `min(max(4,health), kMaxAbovePunches=12)`; an
exhausted budget skips the tile and names the end state. Placement is
the three-packet shape with the type-3 request carrying the facing bit
`0x10` (matching State/reset). `World::applyTileDamage`: `hasParent`
is not indestructible — damage type 8 proves the hit, and the parent is
retained when the tile clears.

**Seller/store records are universal, canonical on the way in.**
`ProviderToken` parses semicolon-keyed, colon-full, `EMAIL|MAC|RID|
TOKEN`, `EMAIL|TOKEN|MAC|RID|WK`, suffix `|0/1/2/4`, and shuffled
multi-column shapes; canonical form is `token:..|rid:..|mac:..|wk:..|
platform:..[|vid:..]` (`vid` preserved for Noth; name/cbits/playerAge
discarded). `canonicalProviderRecord`/`normalizeProviderToken` run in
`createFromToken`, `save()`, and `BotConnection::connectOnce`. The
exchange tries `sellerPlatformAttempts(record)`: the record's platform
first, then `2,1,1`, `0,1,1`, `0`, `3,1,1`, `4`, `1`, `2`
(deduplicated); MACOS64 UA only for `2,1,1`/`2`, PC64 services UA
otherwise; legacy fallback remains. `doorIdentity`: deviceVersion
follows the resolved platform family (`3,*` → mobile 29, otherwise 0);
`2,1,1` no longer pairs with 29.

**Login lanes are per IP, proxy speed is raced.** `LoginGate` lanes key
on proxy `host:port:user`; direct bots share the empty lane; pacing,
backoff and cancel contracts are unchanged, and `LoginGateTurn` reports
using the key captured before acquisition. `ProxyHealth` GT probe runs
HTTP plus both GT hosts in parallel: Panel SOCKS5 timeout 2500ms, ENet
connect 3000ms, ServerHello deadline 4s, `kGtProbeTimeoutMs` 5000ms.
Remove-shadowbanned uses only `probed && !gtReachableNow` (`httpOk`
no longer required). Own-ban detection is `isOwnBanText`: global ban
broadcasts for other players log at INFO, only the bot's own ban ends
its session. Placeholder `token_bot*` bots rename to the real GrowID
after login; `.txt` imports generate kind-based labels (`token_bot1…`,
`legacy1…`, `google1…`) while the login username stays the real
account. Auto tutorial: with Auto Tutorial enabled plus FTUE flag or
"must complete the tutorial" refusal and no loaded world, tick warps
once to the uppercase GrowID world and enqueues `TutorialTask` after it
loads. Gazetteer dialogs with one OK button and no input/checkbox are
auto-answered `buttonClicked|OK` from tick.

**MSVC config (`Directory.Build.props` + five project files).** Runtime
stays `/MT`/`/MTd` (vcpkg triplet is `x64-windows-static`; the product
runs without VC++ Redistributable). Release: `/O2 /Ob2 /Oi /Ot /GL
/Gy /Gw /MT /DNDEBUG`, `/LTCG`, `/OPT:REF`, `/OPT:ICF`, non-incremental
link, no shipped PDB. Debug: `/Od /Ob0 /RTC1 /MTd /Zi`, `/MP`, `/FS`,
incremental link, symbols. `/Gw` and `/RTC1` come via `AdditionalOptions`
(the MSBuild properties did not emit them in toolset v145); `/DEBUG:
FASTLINK` was rejected by v145 (`LNK4315`) and removed — effective
Debug link is `/DEBUG:FULL`. The five Debug `DebugInformationFormat=
None` overrides that removed symbols were deleted; PDB generation
verified.

**PRD v1.0 (graphite preserved, radius 8, base font 13.5, two-row nav,
DataTable no-horizontal-scroll).** Phase 1: font-derived nav geometry,
Quiet focus ring, DPI-scaled `toggleSwitch`, wider `delaySlider` label
contrast, aligned status/state colors. Phase 2: Bots/BotDetail
regrouping, Fleet/Overview table prioritization, Proxy toolbar/columns,
Switch columns and live proxy status, Database internal list scrolling
and detail groups. Phase 3: Executor button hierarchy and unsaved
feedback, Console toolbar/empty states, GrowScan contextual empty
states, LoginView font-scope cleanup, World legend and PlayerPanel
sort/filter fixes. Dead code removed after grep-proven zero callers:
`drawHeader`, `drawNavigation`, `navigationWidth`, `PingReadout`,
`HeaderBot`, `headerBotFor`, `pingReadout`, `DashboardPanel`, rail-only
constants/statics.

**PRD v1.1 (target 1100×700).** Proxy: compact one-row mode (radios +
Save), maintenance (Remove dead / Remove shadowbanned / Look up
countries) behind one `Maintenance` menu, priority columns
Host/Port/Username/Country/Status/Actions with port/username fully
inspectable, responsive fit-check (no horizontal scroll), table height
from `Avail.y - reserved`. Database: hero (sprite + name + `ID #n` +
badges + Copy ID), description under hero, groups General/Gameplay/
Sprite/Technical in two columns at ≥440px, internal scroll, caches
kept; the stray "No info." was the item's real description, now placed
properly. Bots: emptyState contrast raised (hint/glyph `textMuted` →
`text`, hierarchy by size), full-width Primary Add bot when empty,
single primary only, Select all/Start all/Stop all disabled when empty,
clipped row names get a measured tooltip. Nav: tooltips removed for all
labeled items (subtitle duplication); Account keeps one. Console:
two-row toolbar (Max lines moved into row 1 before Search, which
shrinks first — fits 702px at 720×480 with the 80px floor). Global:
`searchInput` Clear migrated to the frame-height metric,
`formCheckbox/formInputText/formInputInt/formSliderFloat/formCombo`
removed (grep-proven unused), stale rail/header comments cleaned. One
fix after capture: header-band button measure used raw `6.0f` instead
of `space(2)`, clipping `Leave world` ~12px at 150% — fixed and
recaptured.

Verified 2026-11-06: Debug + Release builds clean; **GameTests
221/221, UITests 27/27, ProtocolTests 31/31**, smoke exit 0; seven
pages captured at 1100×700 plus a 1440×900 check, no clipping or
overlap. Seeded isolated profile `%TEMP%\prd-populated` (6 offline
bots incl. long usernames; no logins spent). **Not verified live:**
placement acceptance, PnB loop, world entry, multi-platform seller
exchange, AutoBuyWl purchase, connected/in-world populated states —
needs an unbanned account. `SHOWCASZEPHYR` join showed total silence
(needs inbound CallFunction evidence); proxy world-entry timeout needs
one exact line (`never accepted the login` / `timed out waiting for
world data` / `enet connect:`); populated Console logs were not
captured (seeded profile has zero console records).

====================================================================
=Finished as of 2026-11-05d (seller-token login, three-packet placement,
PnB hardening, AutoCollect standalone, Inventory buttons — read before
touching `validateProviderToken`, `tileAction`, `PlaceBreakTask`,
`BotDetailPanel::drawReachGrids`, or the Inventory tab)
====================================================================

**The seller-token login is SOLVED, verified live.** KaepStore's exchange only
answers the macOS claim: `platformID|2,1,1` + `UbiServices_SDK_2022.Release.
9_MACOS64` User-Agent, KLV md5 regime at version 5.61 / protocol 217. That
returns the 472-char game ltoken; the door answered `logon accepted after 1
hop(s)` and the GrowID `KettieHarriett` reached the world-select menu.
`GrowtopiaAuthenticator::validateProviderToken`
(`src/Bot/GrowtopiaAuthenticator.cpp:580`, decl `:143`) runs the seller flow
first (`sellerKlv` + the clientData block in that file) and falls back to the
legacy shape only when the seller flow produces no session token. Do not
revert to the desktop claim (`0,1,1` / `3,1,1`) for a seller record — every
desktop/mobile variant drew the login-choice redirect.

**World join rides `netid::GameMessage` (3), not Text (2).** The retail capture
`trace-20261030-145534` shows `action|quit_to_exit` then `action|join_request`
on netid 3, answered by `OnSendToServer`. This supersedes the 2026-10-31j Text
switch, whose evidence was contaminated by the item-data refresh inside the
login (2026-10-31k). `makeJoinRequest` rides GameMessage and carries the
upper-cased name; `joinWorld` sends `quit_to_exit` first.

**Placement is three packets; punch stays two.** `GameUpdatePacket::tileAction`
now emits type-3 TILE_CHANGE_REQUEST, the type-0 State `0xC20`/`0xC30` with
the item id in `value`, then the standing reset (val=0, ix=-1, iy=-1,
flags `0x20`/`0x30` mirroring facing). Punches keep the two-packet form.
Pinned by `ProtocolTests.placeClosesWithTheStandingResetPacket`.

**World entry carries `cbits|1024` when `redirect.lmode == 3`** and the
extended `enter_game` (`invitedWorld|` + `crossplaySetting|0`). The door keeps
`cbits|0`; the capture's world-entry meta is identical to its door meta.

**PnB UI: the AutoFarm tab is deleted.** The Automation sub-tabs are
`["PnB", "AutoPlant", "AutoFishing", "Chat", "Rotation"]`; the farm +
AutoCollect card is merged into the PnB tab and always drawn. Last press wins:
starting one task cancels the other (the queue is one task at a time), and the
status line says so.

**AutoCollect is now independent on the PnB tab.** The switch derives from
`automation()->hasTaskNamed("auto-collect")`
(`src/UI/Panels/BotDetailPanel.cpp:1507`), enqueues
`PresetLibrary::build("auto-collect")` (`:719`, `:1575`) or calls
`cancelTaskNamed("auto-collect")` (`:1590`). The `BeginDisabled(!running)`
gates are removed so the settings and the range ring are editable without the
farm running. Same `BotConfig` source as the Overview (`autoFarm` +
`collectRangeTiles` 1..5) — no tab-local divergence.

**Inventory Wear/Drop/Trash are always drawn** (`BotDetailPanel.cpp` ~1154 /
1168 / 1174), gated by `inventoryReceived()` + bag + selection, and disabled
when nothing is selected (fix-5). A Drop stack >1 opens an amount popup
calling `Bot::drop(id, count)`.

**PnB loop hardening (fix-4).** Break-above-first is capped at
`kMaxAbovePunches = 12` (`src/Bot/Automation/PlaceBreakTask.cpp:28`); the
give-up is INFO-logged once per foreground, then PnB continues. The punch
budget decrements only for sent punches via `punchWasSent` (`:36`, `:186`,
`:326`) — paced/local pre-send refusals never decrement. Per-cell budget
exhaustion logs INFO with the distinct end reason "every placed block would
not break". New case: `GameTests PlaceBreak.
aForeignAboveBlockDoesNotStallTheLoopAndEachCyclePlacesAgain`.

**Spam chat crash fixed.** `ChatSpamTask` stop flag is atomic and
`AutomationManager::start()` is called on Pending tasks, so a stopped spammer
no longer crashes. `respawn` rides Text netid 2 per the capture, guarded by
`hasWorld()`.

Verified 2026-11-05d: **GameTests 213/213, UITests 27/27, ProtocolTests
30/30**; Debug `Zephyr.sln` builds clean (only pre-existing warnings); smoke
run exits 0. **Not verified live:** the PnB loop, world entry and placement
acceptance need an unbanned account Start. The INFO logs (place refused,
budget spent, above give-up) discriminate the next live run. Root-cause lane
exp-3 hit a 429 rate-limit, so no new root-cause claim is made.

====================================================================
=Finished as of 2026-11-05c (a placement is THREE packets — the standing
reset closes it — read before touching `tileAction`, place, or the PnB task)
====================================================================

**Break worked, place did not — and the retail capture had the answer.** With
the seller-token session finally in a world (2026-11-05b), punching tiles
worked end to end while placements were ignored by the server. Zephyr's
tile action was two packets (type-3 TILE_CHANGE_REQUEST, then the type-0
State with kTileChange|kPlace|kStanding = 0xC20 and the item id in `value`) —
the shape the 2026-10-18 capture recorded. Re-reading the retail 5.61 capture
from this server era (`trace-20261030-145534`) shows the real client's
placement is **three** packets:

    type=3  val=<item>  ix/iy=<tile>  flags 0x0 / 0x10
    type=0  val=<item>  ix/iy=<tile>  flags 0xC20 (facing right) / 0xC30 (left)
    type=0  val=0  ix=-1  iy=-1  flags 0x20 (right) / 0x30 (left)   <- the reset

The third packet — a bare standing State with val=0 and the tile fields at -1
— appears after **every** placement in the capture (seven of them, both
facings) and after **no** punch: the capture's punches are the same two
packets Zephyr already sends, which is exactly why break worked and place did
not. The reset's flags mirror the placement's facing.

`GameUpdatePacket::tileAction` now emits the reset after the place state
(punch stays two packets), `ProtocolTests.placeClosesWithTheStandingResetPacket`
pins the shape (ProtocolTests 30/30), and GameTests is 212/212. The PnB task,
the Lua `bot:place`, and every other caller share `sendTileAction`, so the fix
is one point. The facing on the type-3 packet is left at 0 — the capture mixes
0x0/0x10 there and the punch precedent shows the server does not require it.

Not verified live: the placement itself — the owner's next place attempt (PnB
card or Lua) is the test. If it still fails, the next suspects are the type-3
facing bit and the reset's exact position in the sequence.

**Same evening, the full action audit the owner asked for** — every C2S verb
in the retail capture compared against Zephyr's builders. Two more mismatches
found and fixed, both on the **world-entry leg** (the logon after the join's
OnSendToServer — the step the join fix made reachable):

- **cbits at the world-entry**: the capture carries `cbits|1024` at the door
  *and* the world entry (the 181823 capture's door `cbits|0` is specific to
  that Google/FTUE login), while Zephyr sent `redirectCbits` (0) everywhere.
  `buildRedirectPacket` now sends `c.webCbits` (1024) when `redirect.lmode ==
  3`. The capture's world-entry meta is identical to its door meta, so the
  meta echo was already right.
- **enter_game at the subserver**: the capture sends
  `action|enter_game\ninvitedWorld|\ncrossplaySetting|0\n` at the subserver
  (line 192) and the plain form at the door (line 50). `followRedirect` now
  latches `worldEntryLogon_` from the redirect's lmode (3 = world entry), and
  `acknowledgeLogon` consumes it to pick the extended form.

Checked and matching, no change: the door greeting and redirect identity
(fixed earlier today), `aat|2` (already sent), doorID omitted at the world
entry, the drop flow (`action|drop` → dialog → `dialog_return` with
`itemID|<id>|` + `count|<n>`, trailing blank line), the wrench-menu answer's
double `netID|`, `respawn` plain on Text, `refresh_item_data` on-demand only,
and the tile-action reset shape. Left alone: the type-3 facing bit (the
capture mixes 0x0/0x10; the punch works without), and the client-UI verbs
(`get_seed_diary_data`, `store`, `killstore`, `SET_ICON_STATE`) that no bot
path sends. Not verified live: the world-entry leg end to end (the owner's
next join) and the placement.

**Same evening, the PnB tab cleanup the owner asked for** — "bisakah place
and break lebih simpel?" The confusion was structural: the tab held **two**
different tasks behind two controls — the grid card's `Start` (preset
`place-break`) and, on the card titled "PnB Settings", an `Enabled` switch for
the **auto-farm** task — so a user who pressed both got a queued place-break
behind a farm that never finishes (`AutomationManager::enqueue` appends; the
queue runs the front task). The fix:

- **Sub-tabs split**: `["PnB", "Auto Farm", "AutoPlant", "AutoFishing", "Chat",
  "Rotation"]` (was five, switch indices shifted); the grid card draws only on
  the PnB tab, the farm card only on Auto Farm. One tab, one task, one button.
- **Last press wins** (the queue is one task at a time): starting one task
  cancels the other — Start PnB cancels `auto-farm`, Enabled cancels
  `place-break` — and says so in the status line.

Also found on the way (UITests caught both): `loginHoldKind` and
`botStateKind` had their mappings neutralized — every hold read Warning and
Error/Banned read Warning while Created/Disconnected read Error. Ban = Error
always (a stop, not a wait), Error/Banned = Error, Created/Disconnected =
Idle, InWorld/Connected = Running. UITests is 27/27; the smoke run (shutdown
repro, 9 pages) exits 0 with 0 `imgui-error`.

====================================================================
=Finished as of 2026-11-05b (the seller-token login is SOLVED: the exchange
exists but only answers the macOS claim — read before touching
`validateProviderToken`, the seller record format, or the Proxy page's GT
column)
====================================================================

**CORRECTED 21:30 the same evening — the silent exchange EXISTS; the macOS
claim is what gates it.** The seller's own tool (`KaepStore.exe`, a PyInstaller
bundle the owner downloaded — its payload ships as plain `.py` source) was
unpacked and read. Its `kaep/gt.py` builds a different checktoken clientData
and a per-platform User-Agent, and its brain-served regime is **version 5.61 /
protocol 217 / klv_mode md5** (fetched live from the seller's control
endpoint). Reproducing their call byte for byte in the harness:

- **platformID|0,1,1 (desktop claim) → the login-choice redirect** (everything
  Zephyr had tried before, including four clientData variants — all desktop- or
  mobile-claimed — hit this fork);
- **platformID|2,1,1 + `UbiServices_SDK_2022.Release.9_MACOS64` → 302 to
  `/player/growid/validate/checktoken/<double-encoded token>`, and GET-ing
  that URL answers `{"status":"success","message":"Account
  Validated.","token":"<472 chars>"}`** — the 472-char game ltoken, exactly the
  size the retail capture's door-accepted greeting carried. This is the seller
  instruction "platform = 2 (macOS)" being load-bearing, not cosmetic.

Their clientData shape (kaep/gt.py `build_client_data`), which is what the
server's fork keys on: `tankIDName|laqelit` (non-empty), **no FCMToken, no
aid, no vid**, fixed `fz|21568536` / `hash2|-1705591661` / `zf|-275205010` /
`hash|-506341481`, `cbits|1024`, `player_age|25`, `platformID|<p>,1,1`,
`deviceVersion|0`, a random 32-hex `wk`, and the **md5-chain KLV** (five fixed
keys, folds over version/protocol/rid/hash — kaep/klv.py `klv_md5`) over
protocol 217. The record's `mac`/`rid` are echoed; `wk` is regenerated.

`validateProviderToken` now runs this flow first (seller constants live in
`GrowtopiaAuthenticator.cpp`: `sellerKlv` + the clientData block), stamps
`token.platform = "2,1,1"` on success — which is what points
`greetingPlatformId`/`doorIdentity` at the claim the token validated under —
and falls back to the legacy shape when the seller flow does not produce a
session token. `connectOnce` validates into a mutable copy of the credentials
so the stamp reaches `performLogin`. The login-config override
`client.identity.mobile_device_version = "0"` aligns the door's deviceVersion
with the verified clientData. **Verified live 21:57 the same evening: the
owner's Start with the seller record ran the whole chain and the door answered
`logon accepted after 1 hop(s)`** — the 472-token greeting under the 2,1,1
claim is accepted. The seller-record login is end-to-end.

Two operational facts from the same session: KaepStore installs a **hosts
redirect** (`login.growtopiagame.com` + both growtopiaN.com → 127.0.0.1) while
it runs and restores it on close — a hard kill leaves it, and every web call
from any app then flows through its MITM passthrough. And an account logged in
via KaepStore is ONLINE: a Zephyr Start for the same account fights it
(ALREADY-ON kick), so disconnect there first.

**Same evening, one step further — the login works, the world join did not,
and the join channel was the bug.** With the seller-token session finally
reaching the world-select menu (grow id `KettieHarriett`, inventory 11 items,
logon accepted after 1 hop), four `join_request`s from the menu on **netid 2**
drew nothing but chat CallFunctions and the 30 s EnteringWorld timeout fired
twice. The retail capture (`trace-20261030-145534`, re-read for this) shows the
real client's menu-join riding **`C2S msg=GAME_MESSAGE` (netid 3)** —
`action|join_request\nname|<WORLD>\ninvitedWorld|0` — preceded by
`action|quit_to_exit` on the same channel with **no world behind it**, and
answered by `OnSendToServer` to the world's subserver (then a reconnect and
`OnSuperMain`; Zephyr's post-login `followRedirect` already handles that
shape). Mori's `warp()` also sends the join via `send_game_message` — netid 3
both times; GTBot-JS's `sendText` (netid 2) was the one dissenting reference
and the sole basis of the 2026-10-31j switch. That switch's other evidence --
eight netid-3 joins drawing silence -- came from the 14:31/14:49 sessions
whose menu never arrived because the item-data refresh was still inside the
login (the 2026-10-31k table), so the channel evidence was contaminated.
`makeJoinRequest` now rides `netid::GameMessage`, `joinWorld` sends
`quit_to_exit` before the join (capture order), and
`WorldJoin.theRequestRidesGameMessageAndCarriesTheUpperCasedName` pins it.
**Verified to the join wire only; the world data after the netid-3 join is the
owner's next Start.**

**Earlier conclusion of this block, now superseded by the correction above:**
the login-choice redirect was measured before the seller tool was read, and
"no silent exchange exists" was wrong — the exchange exists behind the macOS
claim. The measurement history below is kept because every number in it is
real and the door-refusal vocabulary is still accurate.

**A provider token was refused twice over, and the two refusals had different
causes.** The live 19:16 run (bot `token_bot`, direct) logged `provider token
reply was not JSON (status 200, content-type 'text/html; charset=UTF-8', 9302
bytes)`, fell back to sending the raw seller token to the door, and was refused
there (`BOT_LOGIN_FAILED: Fail to login. Please try again in 30 seconds`, soft
block strike 1 of 3).

**Measured 2026-11-05 with throwaway harnesses linked against `ZephyrEngine`
(rebuilding `validateProviderToken`'s clientData byte for byte):**

- `POST /player/growid/checktoken` with the full clientData answers **HTTP
  302** to
  `https://login.growtopiagame.com/player/login/dashboard?token=<600 bytes>`.
  That URL token is a **pending web-session token, not a session ltoken**: the
  landing page is the *login-choice* page, carrying the same token into three
  continuations — `apple/redirect?token=` and `google/redirect?token=` (both
  302 into the respective OAuth flows) and `player/growid/login?token=`
  (renders the GrowID form). It also exposes `nativeAndroidSignIn(token)` /
  `nativeiOSSignIn(token)` bridges for the mobile apps. **No silent exchange
  exists on this path any more.**
- lucifer's 2026-09-29 shape — `clientData = "platformID|3,1,1\n"`, JSON
  success — is dead: the same request now answers 112 bytes of
  `{"status":"redirect","message":"Token is invalid."}`. Four clientData
  variants (with/without `zf`+`lmode`, `cbits` 0 vs 1024, `player_age` 20 vs
  25, mobile vs desktop `platformID`) all produce the same login-choice
  redirect, so the fork is not a field Zephyr can tune.
- A `POST /player/login/dashboard` carrying `ltoken|<pending token>` or
  `ltoken|<seller token>` answers only the HTML page, never JSON.
- Sizes, for recognition: door-accepted game ltoken **472 chars** (the retail
  5.61 capture's accepted greeting), seller refreshToken **512**, pending web
  token **600**.

**What `validateProviderToken` does now:** the JSON reply is still read first
(in case a deployment answers the historical `{"status":"success"}` again); a
redirect is reported honestly — "the provider refresh token opened a
login-choice page (Google/Apple/GrowID) instead of a session token; finish the
sign-in once with the Google sign-in method, or ask for a fresh dashboard
token" — so a Start is **not** spent on a token the door cannot accept. An
earlier version of this block claimed the redirect's token *was* the session
token; the owner's 20:11/20:21 runs disproved that and this is the correction.

**What a seller record needs now:** one interactive completion — the app's own
Google sign-in pane (WebView2) with the account's Google credentials produces
a dashboard JSON token (~472) that the tokenOnly path logs in with (verified
live 2026-10-14, and it must claim the **desktop** client per 2026-10-30i), or
the seller supplies a fresh dashboard token / the account's GrowID password.
The `mac|rid|wk` in the record cannot replace that step.

**The Proxy page's GT column, measured for the pool's AWS AU exit
`13.55.183.221:1080`** (same harness, through the proxy with the SecureStorage
password, never printed): `example.com` 200 (1.9–3.8 s), **`growtopia1`
blackholes the exit** (`SOCKET_TIMEOUT` after the full budget),
**`growtopia2` answers 200 with a valid server body** (3.3–10.5 s). That is a
healthy proxy under the 2026-10-27c both-hosts probe — a red GT on this proxy
means the running exe predates 2026-10-30 (commit `5687b9c`), which probed
growtopia1 alone. The UDP leg reads "UDP round-trip unconfirmed"
(`ProxyCapability::UdpFiltered`: the STUN probe target does not answer from
that exit) and is deliberately mapped tcp=1/udp=0, **not down**; game relays
opened associations through this proxy the same day, so do not read that column
as "cannot carry the game" without a failed session to point at.

Also note for the 19:16 run: the bot connected **direct** because
`proxy.pool.routing` is `none` (config) and the bot had no per-bot proxy — the
pool holding an entry assigns nothing by itself. That is the documented mode
semantics, not a defect.

**Door-refusal vocabulary, pinned while debugging:** "Fail to login. Please
try again in 30 seconds" is the *gateway throttle* wording (nxrth
`06-bot-core-state.md`, `GATEWAY_THROTTLE_COOLDOWN_MS = 32_000`), and the wrong
platform refusal looks completely different (`Authentication_error|28` +
"UPDATE REQUIRED!", 2026-10-30i) — the 20:11/20:21 refusals arrived as bare
text with no CallFunction at all, which fits the door rejecting an unrecognized
token before any session exists. Zephyr's classifier maps the throttle sentence
to `rate_limited`.

**Two more facts from the same evening, both measured:**

- **The ltoken is bound to the IP that minted it** (nxrth `05-login.md` §7):
  the HTTP token fetch and the ENet logon must leave from the same IP or the
  gateway answers "Fail to login". Zephyr already satisfies this structurally —
  `GrowtopiaAuthenticator`'s web steps and the ENet socket share the one bot
  proxy — but it means a per-bot proxy must be **set before Start**, and a
  token minted direct is spent direct. Do not switch the bot's proxy between
  the mint and the logon.
- **A second pool proxy (`216.26.225.204:1081`) tests fully green** (SOCKS5,
  HTTP, UDP round-trip, GT). The AWS exit `13.55.183.221` stays GT-red with the
  10 s probe budget because growtopia2 answered in **10.4 s** on the second
  measurement — reachable, slower than the budget. `kHttpProbeTimeoutMs` is
  therefore 10 s -> **15 s** (same precedent as the TCP budget's 4 -> 6 s at
  the top of `checkOne`); GameTests 212/212 after.
- **The GT probe now remembers which host answered last** (process-wide
  `preferredGtHost`, same shape as `fetchServerDataWithFallback`'s preference).
  The edge block is per host AND exit IP, so for exits where growtopia1
  blackholes, every check used to burn the full budget on growtopia1 before
  trying growtopia2 — the reason a Test press takes ~30-40 s on those proxies.
  Probing the remembered-working host first turns the GT leg into ~3-10 s; a
  failed preferred host falls back and flips the preference back. Note the
  health scheduler's 8 in-flight checks share the app's 4-worker task pool
  (`TaskManager(0)` = min(4, cores/2)), so a 20-proxy sweep is ~4 lanes wide,
  not 8 — depth-vs-speed is deliberate: the UDP leg exists because the
  2026-10-30 proxy passed TCP+HTTP and still dropped every game datagram.

Verified 2026-11-05b: Debug `ZephyrEngine` + `Zephyr` build with no new warning
(the pre-existing GoogleSignIn `C4244` pair, `C4100`, `C4005`, `LNK4006`,
`C4834` set stands). **GameTests 212/212.** The harnesses
(`vs\ZProbe*.vcxproj`, clones of `ProtocolTests.vcxproj`) are deleted; the
captured checktoken HTML and the login-choice landing page are kept at
`%TEMP%\opencode\zprobe\{checktoken-capture,landing}.html`. **Not verified: a
live login of this account** — it cannot proceed without the interactive
Google/GrowID completion described above, which is the owner's (or the
seller's) to do.

====================================================================
=Finished as of 2026-11-05 (the project is Zephyr now, and one string was
deliberately left with the old name — read before renaming anything, touching
`kMachineIdSalt`, `Storage::kLegacyFolderName`, or the ICO)

**The rename is complete and mechanical: `Sylphie` -> `Zephyr` everywhere.** The
solution (`Zephyr.sln`), the projects (`Zephyr`, `ZephyrEngine`, `ZephyrUI`,
`ZephyrTests`, plus their `.user`/`.filters`), `Zephyr.exe`, the C++ namespace
`zephyr::`, every `SYLPHIE_*` macro (`ZEPHYR_SOURCE_DIR`, `ZEPHYR_HOME`,
`ZEPHYR_DEV_BYPASS_GATE`, `ZEPHYR_CRASH_CHILD`, `ZEPHYR_REQUIRE_ELEVATION`, ...),
`config/zephyr.json`, `logs/zephyr.log`, the mutex `Local\Zephyr.Instance.N`, the
icon resource, both PRD markdown files, `tools/capture-zephyr.ps1` and
`tools/sign-zephyr.ps1`, `vs/Zephyr.rc` and `vs/ZephyrAtlases.rc`. The Go
licence-server export in `artifacts/` moved with it (module path
`github.com/zephyr/luminous-license-go`, `ZEPHYR_*` env vars,
`zephyr-license.service` with `User=zephyr` and `/opt/zephyr-license`), so a
deployed unit or env file has to be updated to match. Case mapping is uniform:
`Sylphie` -> `Zephyr`, `sylphie` -> `zephyr`, `SYLPHIE` -> `ZEPHYR`.

**Two names are NOT renamed, and each has a reason.**

- **`kMachineIdSalt = "|sylphie.machineid.v1"`** (`src/Core/License.cpp`) is
  hashed into every machine id. Renaming it changes the digest, so every
  envelope issued before the rename reports `LICENSE_MACHINE_MISMATCH` and the
  app refuses to start. Measured live: the sweep changed it, the same envelope
  that had verified at 15:05 that day was refused, and restoring the string
  fixed it (`license verified: 538898795547590667 (ultimate, max 100 bot(s))`).
  The salt is a wire constant, not branding — treat any other format-visible
  magic string the same way. `License.machineIdIsStableAndOpaque` now asserts the
  digest mentions neither `machineid`, `zephyr` nor `sylphie`.
- **`SylphieJS`** is a third-party reference client and keeps its name (so does
  `SylphieVid`); neither is part of this project.

**A first run adopts the old profile instead of starting empty.**
`Storage::migrateLegacyProfile()` (`src/Core/Storage.cpp`, called from startup
step "0b" in `src/Core/Application.cpp`, logged once after `setupLogging`)
copies `%LOCALAPPDATA%\Sylphie` to `%LOCALAPPDATA%\Zephyr` and then leaves the old
folder in place as a backup. Three rules are load-bearing:

- **It only runs when the new root does not exist.** A stub root created by an
  earlier launch blocks it — that happened here at 16:07 — so the migration is
  keyed on absence, not on emptiness.
- **An explicit root is never a source.** A root that is not the platform
  profile root (`ZEPHYR_HOME`, a test copy) skips the migration entirely, so a
  throwaway home can never be seeded from the real profile.
- **It refuses to merge.** An existing destination stops it rather than blending
  two profiles into one, and a failed copy removes the partial directory.

`ProfileMigration.adoptsTheOldFolderOnceAndLeavesItAsABackup` pins the copy, the
rename of `config/sylphie.json` and `logs/sylphie.log*` (rotation suffixes
included), and that a second run is a no-op;
`ProfileMigration.neverTouchesAnExplicitRootOrOverwritesALiveProfile` pins the
other two rules. Verified live on this machine: the log read `profile migrated
from C:\Users\Oka\AppData\Local\Sylphie to C:\Users\Oka\AppData\Local\Zephyr; the
old folder is left in place as a backup` exactly once, the migrated profile
loaded its 3 bots, `config/zephyr.json`, `config/secrets.json` and
`logs/zephyr.log` all came across, and `%LOCALAPPDATA%\Sylphie` was left intact.
DPAPI secrets still decrypt because `CryptProtectData`'s `L"Zephyr"` argument is
only the description, not key material.

**The icon is `assets/Zephyr.ico`, generated from the PNG beside it.**
`tools/make-icon.ps1` writes six DIB frames (16/24/32/48/64/128) plus one PNG
frame at 256, and `System.Drawing.Icon` loads the result. Two traps live in that
script: a PowerShell array returned from a function is unrolled unless it is
emitted with `return , $out`, and the frame writer needs `[byte[]]` casts or the
pixel arithmetic produces an array of the wrong width. `assets/Sylphie.ico` is
deleted and `vs/Zephyr.rc` points at the new file.

**Sweep hygiene, which cost real time.** Do not drive a rename from
`git ls-files` in bash: git quotes the em-dash filename, and a quoted path
silently skips both its rename and its content replacement. Plain filesystem
enumeration found the two files that loop missed. Also check untracked files
before declaring a rename complete — `WeatherType.{hpp,cpp}` were untracked and
still declared `namespace sylphie::game`, which is a build break only the
compiler notices.

Verified 2026-11-05: Debug and Release solution build with no new warnings (the
enet `C4701/C4703` pair and Release's post-build `sign-zephyr.ps1` exiting 1
without `ARVC_PFX_PASSWORD` are older and environmental).
**GameTests 210/210**, **LicenseTests 25/25**, UITests 27/27, ProtocolTests
29/29, SmokeTests 46/46, 0 failed in each. A Debug smoke run against a throwaway
`ZEPHYR_HOME` through `tools/shutdown-repro.ps1` exited 0 with `9 pages`, 285
frames, 0 `imgui-error`, 0 ERROR and 0 FATAL (the one WARN is the expected
missing proxy password). `build-vs\x64\Release\Zephyr.exe` is produced
(14,054,912 bytes). The stale pre-rename `Sylphie.exe` was deleted from
`Desktop\Project\Zephyrlette\DEBUG`, which now holds one exe beside `items.dat`
and `scripts/`. **Not verified: the Release binary launching** (it needs
elevation and a licence) and **a clean machine with no old profile**, where the
migration correctly prints nothing — that is the code path, not a measurement.

====================================================================
=Finished as of 2026-11-05 (same host:port can hold different proxy
credentials, and a bundled ltoken is not automatically a provider token — read
before touching `ProxyHealth`/`ProxyPool::recordCheck` or
`looksLikeProviderToken`)

**Proxy health belongs to the credentialed row.** A pool can contain several
accounts at the same `host:port`; the Proxy table already gives each username a
distinct row id, but the health scheduler and `ProxyPool::recordCheck` used only
`host:port`. The first worker suppressed checks for the other accounts, and its
result updated the first matching row. Health in-flight keys and result matching
now include `user`, so an auth failure on one account cannot paint another red
or leave its actual status stale. Passwords remain outside both keys and pool
state.

**A three-pipe token bundle is ambiguous.** `TOKEN|RID|MAC|WK` is both the
legacy provider export and a regular ltoken bundle that the game login code
already knows how to split. The automatic credential classifier used to always
choose `ProviderToken`, which sent an ordinary ltoken through the mobile
provider/checktoken path. Automatic detection now reserves provider mode for
unambiguous keyed, compact-seller and official export shapes; a three-pipe bundle
uses the normal ltoken flow, which extracts its identity and refreshes the bare
token. `parseProviderToken` still parses the legacy shape when a caller knows
explicitly that the input came from a provider. Do not re-add the three-pipe
heuristic to `looksLikeProviderToken`.

Verified 2026-11-05: the Debug solution build succeeds. No live proxy pool or
unbanned token account was available for an end-to-end login check.

====================================================================
=Finished as of 2026-10-31s (Proxy and Switch now import .txt files: a drop
from Explorer or the Import .txt picker — read before touching the GLFW drop
callback, `PanelContext::droppedFiles`, `parseAccountFile`, or the Proxy
table's fit check)

**The drop path.** `UIManager` installs a `glfwSetDropCallback` and uses the
GLFW window user pointer (the ImGui backend explicitly does not — its own
source calls it "a single and shared resource"). The callback only appends
the UTF-8 paths; `renderFrame` hands them to `PanelContext::droppedFiles`
when the current page is Proxy or Switch, and every other page gets a toast
telling the user where a .txt belongs. A drop on the license gate is
discarded, not queued. Both panels read the file through
`UIWidgets::readTextFile`: .txt only, 8 MB cap, UTF-8 BOM stripped, CRLF
handled. A blocked/unknown file produces one sentence, not a silent no-op.

**Release cannot receive an Explorer drop, and that is why each page also
has a picker.** The Release build runs elevated and Windows blocks
drag-and-drop across integrity levels (UIPI, the same rule as the Database
asset-root Browse button). `UIWidgets::pickTextFile` is an IFileOpenDialog
filtered to `*.txt`; Proxy's `Import .txt` button and Switch's file-icon
button (tooltip carries the formats) call it. Debug runs are not elevated,
so the real drop works there — verified by posting WM_DROPFILES.

**Proxy import is the existing parser, not a second one.** Both the modal's
Import and the drop call `ProxyPanel::importPoolText`, which wraps
`ProxyPool::importText` (`host:port[:user[:password]]`), stores the passwords
in SecureStorage, saves the pool and config, and clears the cached passwords.
The drop's summary is a toast; a re-import of the same file says "No new
proxies; the pool already has them".

**Switch import creates bots, unstarted.** `src/UI/Panels/AccountFile.{hpp,cpp}`
is a pure parser (`UITests` pins it): one entry per line, blank lines and
`#`/`//` comments skipped.
- `name|ltoken` — a token login. The name is the bot's label and the key for
  `ltoken.bot.<name>`; `createFromToken` stores the token.
- `user|password` — a legacy (or Google-labelled) password login. The
  password goes to SecureStorage under `bot.<user>` and never into bots.json;
  the config keeps only the credential key.
- a bare ltoken line — a token login named `token_bot`/`token_botN`.
- The split is at the **first** pipe because a real ltoken can itself be a
  `token|rid|mac|wk` record; a secret with a pipe, or at least
  `kLtokenMinLength` (32) characters and no whitespace, is a token. Anything
  shorter is a password — Growtopia's password cap is far below 32.
- A name that already exists is skipped **before** `createFromToken`: that
  call stores the token first, so a duplicate would overwrite the existing
  bot's token and then fail to create anything. Imported bots are never
  started; the fleet is saved once after the loop. The status line and the
  toast both say `Imported N accounts · M skipped`; when nothing was created
  the first refusal reason is appended.
- **A `google` line is a password login here.** The app has no non-interactive
  Google sign-in: a browser token is the only Google path, so an
  `email|password` entry creates a bot whose Start will use the password
  handshake. That is what the format means; do not describe it as a token
  import.

**A pre-existing Proxy table bug surfaced with the first imported rows.** The
column fit check ignored ImGui's per-column cell padding, so at 1120px the
credentials and timings were both admitted and the stretch host column was
left ~20px wide: every proxy rendered without its address. The check now
costs `kColumnOverhead` (11px) per column through a `cost()` helper; at 1120
the timings drop and the host has room, at 860 the credentials drop too. Do
not remove the overhead from the fit or the host disappears again on a wide
window.

Verified 2026-10-31s: Debug + Release solution build with no new warnings
(the old C4100/C4244/C4005/LNK4006/enet set; the Release signer still exits 1
without `ARVC_PFX_PASSWORD`). **UITests 27/27** (the new
`AccountFile.separatesTokensFromPasswordsAndReportsBadLines`), GameTests
207/207, ProtocolTests 29/29, SmokeTests 45/45; a Debug smoke run against a
throwaway `ZEPHYR_HOME` exited 0 with `9 pages`, 0 `imgui-error`, 0 ERROR,
0 FATAL. Both pages were verified end-to-end in throwaway profiles by
posting **WM_DROPFILES**: the account file created alicedemo (password),
tokendemo (bare 96-char token) and caroldemo (pipe record) with
`Imported 3 accounts`, and a rerun reported `3 skipped · a bot named
alicedemo already exists`; the proxy file added 2 entries with
`Imported 2 entries`, the host column visible, and the password absent from
bots.json/secrets.json in plaintext. **Not verified: the native file picker**
(needs a click-through in a real window) and an Explorer drop against a
Release build (elevated; UIPI blocks it by design, which is why the picker
exists).

====================================================================
=Finished as of 2026-10-31r (the text pass: the type scale was double-scaled
by the monitor DPI, the header subtitle floated above its own row, and the
copy mixed cases and "(s)" plurals — read before touching `TextStyleScope`,
`drawHeader`/`sectionLabel`'s caption placement, `propertyRow`/`emptyState`,
or the Switch table's column ids)

**The type scale was an accident of multiplication, not a choice.** In this
ImGui branch `ImGui::PushFont(font, size)` takes the *unscaled* base size and
multiplies it by `style.FontScaleDpi` itself, while `textSize(style)` already
returns the on-screen pixel size (monitor DPI included). So on the owner's
150% display the body was correct at 20.25px, but a 0.85 caption became 26px
(larger than body) and an H1 became 43px. The hierarchy read wrong because
the ratios were wrong. `TextStyleScope` now pushes `pixels / FontScaleDpi`.
Two consequences: H2 went 1.06 -> 1.15 (1.06 had been chosen while an H2 was
silently 1.58x body), and `headerHeight()` went 38 -> 32 logical px for the
smaller H1. `Theme.theTypeScaleIsOrderedAndTheRadiusIsEight` only pins the
order, so a future ImGui change to PushFont's scaling contract must be caught
here — the division is the one line to revisit.

**A second caption on a title row was drawn at the title's top.** SameLine()
+ SetCursorPosY() leaves the H1's origin in `CursorPosPrevLine`; the first
item lands on the aligned Y but the next SameLine() item is pulled back up to
the title line. That is why "Ctrl+1" sat on the baseline while "Fleet and
accounts" floated a line above it. `drawHeader` now closes the title line
(`NewLine()`), places the caption with `SetCursorScreenPos`, and aligns the
two *ascents* rather than line-box bottoms. `sectionLabel` uses the same
shape so a third item on a section header cannot repeat it. The subtitle is
separated from the shortcut by a dim "·".

**Copy is sentence case, pluralised and clipped text is gone.** `propertyRow`
and `emptyState` capitalise the first ASCII letter (`sentenceCase`; "id" ->
"ID"), so the panels' lowercase keys no longer read as log fragments.
`emptyState` draws its title in `text` at Body and its hint at Caption (both
used to be the same size and grey). Standalone hints and toasts were
capitalised across the panels; `countLabel` replaces every "N tile(s) /
record(s) / script(s) / entry(s)" (Console, GrowScan, Proxy, Executor, Bot
detail), `formatCount` prints "K" not "k", headers and copy use "ID", the
status bar says "No bot selected" with a dim dot and pluralises the fleet
("1 bot", never "1 bot(s)"), the rail footer reads "Updates off" and "Ctrl+/
for commands", and the update states are capitalised. State tokens
("created", "in world") stay lowercase on purpose.

**Two cells that always rendered as "No..."** The Bots Proxy cell showed
"No..." at every width; a not-connected bot now shows "-" (the same empty
marker as the other columns) with the host in the tooltip, and "Proxy down"
is "Down". Switch's Proxy cell showed "Direct (n...": it now says "Direct" or
"Proxy" and keeps the host/explanation on hover; Switch also stopped
printing "0 ms" for a ping/uptime that was never measured and replaced its
fleet summary (which the status bar already prints and which was cut at
720px) with "1 bot · 0 proxied · 0 direct". Bots' medium-width budget now
hands the leftover width to Name/Status/World instead of the stretch spacer,
and the actions column went 170 -> 150, which turns "Demo..." and "creat..."
back into readable text at 860. Nine columns cannot all be full at 860; the
low-value headers (Ping/World/Script) still ellipsise with tooltips.

**The Switch table reordered itself after a resize.** Its column set is
built by width (Uptime/Script/Proxy drop below 800/690/610). Changing a
table's set between frames sends ImGui through its column reconcile path:
resizing 1120 -> 860 moved the action icons into the Proxy column and
"Script" after them. The table id now carries the set variant
(`##switchtable_no_uptime`, `_no_script`, `_min`), so the new set starts as
a new table instead of being reconciled against the old one. Keep those
suffixes while the set still varies by width.

Verified 2026-10-31r: Debug and Release solution build with no new warnings
(the old C4100/C4244/C4005/LNK4006/enet set; Release's post-build signer
still exits 1 without `ARVC_PFX_PASSWORD`, environmental). **UITests 26/26,
GameTests 207/207, ProtocolTests 29/29, SmokeTests 45/45.** A Debug smoke run
against a throwaway `ZEPHYR_HOME` exited 0, logged `9 pages`, 0
`imgui-error`, 0 ERROR, 0 FATAL. Captures at 1120x720 and 860x600 cover
Bots, Bot detail (Overview and Automation/PnB), Console, Proxy, World,
GrowScan, Database, Executor and Switch, plus the 1120 -> 860 resize that
used to reorder the Switch columns. The Bot detail sub-tab captures used the
temporary `ZEPHYR_UI_*` Debug hooks (removed before the final build; the
harness can only post one click per launch). **Not verified: any page with
live data** — no login, every account banned, so the empty states and one
offline demo bot are the ceiling.

====================================================================
=Finished as of 2026-10-31q (the PRD dark-theme pass — read before touching
`toggleSwitch`'s width, `sectionLabel`/`drawHeader` baselines, `DataTable`'s
column setup, the Bots/Fleet tables, or `ConsolePanel`'s sink lifetime)

**The PRD's remaining deviations from "one dark system" were the controls, not
the palette.** The graphite theme, type scale and shell already stood. This pass
closed the rest:

- **One binary control.** `toggleSwitch` gained an optional width and
  `toggleSwitchWidth(label)`: a settings row fills its card, a toolbar filter
  sits inline. Every single on/off setting now uses it — Proxy health/failover,
  Bot detail proxy and jitter, Bots remember/force-direct, GrowScan Auto/Only
  gems, List Online only, Players Local only, Executor Hot reload, Logs Auto
  scroll. Checkboxes remain only where they mean multi-select (World view
  layers, wire-log gates, per-bot module list); radios remain selection.
- **Captions sit on the title's baseline.** `sectionLabel` and `drawHeader`
  measure the height difference and move the caption down; SameLine alone put a
  caption at the top of the H1/H2 line.
- **Proxy page.** Mode radios are separated by `space(4)`; the explanation
  wraps; Save moved to its own right-aligned action row; the health and import
  copy wraps; the two single settings are switches.
- **Bots table.** The column *set* is fixed (nine data columns + a stretch
  spacer + a fixed actions column). Dynamically removing a column sent this
  ImGui branch through its reconcile path and reordered Proxy/World; only the
  widths change at <880/<700. Row actions are icon buttons with tooltips
  (Start, Stop, Logs, Remove) because four labelled buttons need ~270px; Remove
  still takes a second press ("Sure?", red). The spacer puts the actions at the
  table's right edge.
- **List page.** Its stats strip wraps to two rows at 1120/860, and the tile
  layout's `SetCursorScreenPos` left the cursor past the last item. ImGui
  asserts on that; a `Dummy` after the group fixes it (the page used to abort).
  The fleet table keeps all nine columns, with Gems fixed and a stretch spacer,
  and adaptive widths so the Gems column is never clipped.
- **DataTable.** `ImGuiTableFlags_NoSavedSettings` (a saved layout must never
  outrank the declared columns) and unique hidden-column IDs (`##colN`, not a
  shared `##col`); a header ellipsised by width now carries its full label on
  the tooltip.
- **Shutdown crash fixed.** `ConsolePanel` never removed its logger sink; the
  logger flushes at static destruction, after the UI, and called `append()` on
  a dead panel (ACCESS_VIOLATION in `mtx_do_lock`). The destructor now clears a
  shared alive flag, removes the "ui" sink and waits on the buffer lock.
- **Capture harness** (`tools/capture-zephyr.ps1`): pins the window
  `HWND_TOPMOST` before both the resize and the grab (CopyFromScreen captured
  Discord without it) and waits for the process to exit before the next batch
  launch; its wheel branch used a bad struct constructor and now works.

Verified 2026-10-31q: Debug and Release build (the Release post-build signer
still exits 1 without `ARVC_PFX_PASSWORD`, environmental; the exe is produced).
UITests 26/26, GameTests 207/207, ProtocolTests 29/29, SmokeTests 45/45. A
Debug smoke run against a throwaway `ZEPHYR_HOME` exited 0, logged `9 pages`,
0 `imgui-error`, 0 ERROR, 0 FATAL, and shut down without a crash report.
Captures at 1120x720 and 860x600 cover Bots, List, Executor, Console, World,
Proxy, Switch, Database, GrowScan and all seven Bot-detail tabs (Automation PnB
and Chat), with one saved demo bot selected through a temporary Debug env hook
(removed before the final build). **Not verified: any live world/login data** —
every account is banned, so GrowScan/World show their empty states, the proxy
pool is empty, and the tables were captured with one offline bot. At 860 the
table names and a few headers ellipsise (full text on hover); the status bar
drops its version/right segments instead of overlapping.

====================================================================
=Finished as of 2026-10-31p (the tab-strip ghost box, one padding scale for
every page and card, and a balanced PnB tab — read before touching
`sectionTabs`' animation, `beginPanelPage`/`beginCard` padding, or the title
bar's right inset)

**The grey rounded box floating over the Bot detail tab strip was `sectionTabs`'
own selected-pill animation.** Three function-local `static` floats
(`targetX`, `targetWidth`, `placed`) were shared by **every** `sectionTabs`
caller. The Bots page's section strip ran first each frame and wrote its pill
coordinates; the Bot detail strip then animated the same keyed values from the
other row's geometry, so a soft accent box appeared above the tabs at
coordinates belonging to a different strip. The fix: the selected rect is
measured from the labels before drawing the strip, and the animation is keyed by
the strip's own id (`<id>.tab.x`/`.w`). There are no statics left in the
function.

While there, the strip got one spacing scale: `padX = space(3)`, `gap = space(1)`,
`rowHeight = fontSize + space(2)`, and an underline of `max(2, 2*dpi)` in
`accent`. Every label is drawn on the same centred baseline, so the seven tabs
line up at any DPI.

**Padding now comes from one place.** `beginPanelPage` pushes
`WindowPadding = space(2)` for the page child (both overloads) and
`endPanelPage` pops it; every page therefore shares the same inner edge.
`beginCard` adds `ImGuiChildFlags_AlwaysUseWindowPadding`, so a card's content
(and its title) no longer sits against the card border — the PnB Settings text
was the visible case. The Movement hint is wrapped; it used to be clipped at the
card edge.

**The PnB tab is balanced.** The 3x3 card gets 42% of the row, clamped to
260..360px, and the settings card takes the remainder (minimum 300px); the old
50/50 split pressed the right card's text against its edge. The 3x3 cell is
`max(28, space(6))`, so it scales with DPI. The four switches — Enabled,
AutoCollect, Ignore Gems, Ignore Essences — are one evenly spaced list (one
`space(1)` gap after every row, including Enabled), and the AutoCollect radius
ring follows the list instead of splitting it.

**The window controls now share the page inset.** `drawTitleBar` starts its
button block at `space(2)` from the right edge, which is the same inset the
header's bot pill uses, so the header and the min/max/close controls line up on
every tab.

Verified 2026-10-31p: Debug + Release build with no new warnings; GameTests
207/207, UITests 26/26, ProtocolTests 29/29, SmokeTests 45/45; a Debug smoke run
against a throwaway `ZEPHYR_HOME` exited 0 with 0 `imgui-error`, 0 ERROR and 0
FATAL. Captures at 1120x720 and 860x600 with a real saved bot (selected through
a temporary `ZEPHYR_UI_SELECT_BOT` Debug hook, removed before the final build)
show: Bots with a row and the selected-bot summary, Bot detail on Overview /
Session / World / Inventory / Players / Automation / Logs, and Automation > PnB
at both sizes. The ghost box is gone, the tab labels share a baseline, the PnB
toggles are evenly spaced, and the grid/settings split leaves the right card
readable. The cards' fill is deliberately subtle (surfaceRaised is ~6 RGB steps
from the page) — the visible change is the added inner padding, not a new card
colour. **Not verified: any page with live data** (no login; every account is
banned) and the Automation content still needs a scroll at 720 because it is
taller than the page — that is content, not clipping.

====================================================================
=Finished as of 2026-10-31o (the polish pass: one hairline per group instead of
per row, a header that states the page's purpose and the missing bot, and the
Bots toolbar as one row — read before touching `endToolbarRow`, `drawHeader`'s
pill, the status bar fallback, or `BotsPanel::draw`)

**This is the "kurang dipoles" pass over 2026-10-31n; every behavioural change
from that block stands.**

- **`endToolbarRow` no longer draws a separator.** It draws a 2px gap. Pages
  that stacked two rows (Console filters, GrowScan summary, Bots actions) were
  drawing two or three hairlines in a row, which is what made a screen read as a
  form. A group that needs a rule draws one `ImGui::Separator()` itself.
- **The header says what the page is for and who it acts on.** `PageDescriptor`
  gained a `subtitle` ("fleet and accounts", "loaded map", …) drawn in Caption
  after the shortcut at >= 900px. With no bot selected the right side draws a
  muted `No bot selected · pick one` pill with the same hit area as the real bot
  pill, so World/GrowScan state the prerequisite and one click fixes it. The
  pill's row is measured from the header child's top, not the cursor — the first
  capture had it one line lower and clipped out of the 38px header entirely.
- **The status bar always has a left item**: `no bot selected` in dim text when
  there is no selection, instead of an empty half.
- **The rail's Discord line is `Discord`** (the full invite stays in the
  tooltip); the raw URL was clipped in the 184px rail.
- **The Primary button is 7% darker** than the accent. At full strength the
  near-white accent read as a hole in the dark UI.
- **Bots toolbar is one row**: `Add bot` (Primary, fit-content) · Start all ·
  Stop all · Save, then the filter and `logins/h`. The old 2x2 grid made the
  Primary a half-page slab, and the page also printed the fleet counts the
  status bar already prints; that line is gone. The empty state carries a
  Primary `Add bot` button that opens the same modal.
- **Confirm modal**: buttons right-aligned, Cancel then the destructive action.
  **Proxy add modal**: host/port on one row, user/password on the next (four
  fields on one line overflowed the 520px body). **World**: the View button now
  carries a caret. **Executor**: a failed save is classified from its own words
  (`error`/`fail`/`cannot`/`could not`/`invalid`/`denied`) and painted Error
  instead of the same grey as "nothing to report".

Verified 2026-10-31o: Debug and Release build with no new warnings; GameTests
207/207, UITests 26/26, ProtocolTests 29/29, SmokeTests 45/45; a Debug smoke run
against a throwaway `ZEPHYR_HOME` exited 0 with 0 `imgui-error`, 0 ERROR and 0
FATAL. A capture at 1120x720 shows the page subtitle, the no-bot pill, the
one-row Bots toolbar, the first-run Add bot CTA and the status bar's
`no bot selected`. **Not done from the polish list**: table header colour
tuning, the toast stripe, a true height unification of raw `Button` vs
`actionButton` (the softened Primary and the fit-content toolbar reduce the
mismatch), the Console narrow-width filter fold, and merging the GrowScan
summary into one strip (the stacked hairlines are gone via `endToolbarRow`).
The Bots page still shows a page scrollbar when its content mathematically fits;
the split is 8px short rather than 4px and the remaining pixel is not worth a
layout rewrite.

====================================================================
=Finished as of 2026-10-31n (a whole-app UI/UX pass: a type scale, one
button/tab/section vocabulary, a header that names the selected bot and a bottom
status bar — read before touching `UITheme`'s `TextStyle`, `sectionLabel`,
`confirmAction`, `sectionTabs`, `beginToolbarRow`, the header/rail, or any page
that was re-laid-out)

**The problem was hierarchy, not palette.** Every string was 13.5px with bold as
the only difference, buttons were 21 `actionButton` against 43 raw
`ImGui::Button`, tabs and section headings had three idioms each, and controls
were unreachable at the documented minimum (Console's row, Switch's action
column, the Executor bar). This pass keeps the graphite identity and gives the
app one vocabulary:

- **`UITheme` type scale** (`TextStyle`): Caption 0.85, Body 1.0, H2 1.06 bold,
  H1 1.40 bold, Display 1.63. `TextStyleScope` pushes the face/size and pops in
  its destructor. H2 started at 1.18 and read as a second page title in a
  capture; it is one step, not two.
- **Rounding is 8 everywhere**: `Theme::rounding`, `UIManager::refreshTheme`'s
  config fallback (was 5), `Config.cpp`'s default (was 4). Layout tokens:
  `rowHeightToken`, `toolbarRowHeight` (34px floor, was ~22), `headerHeight`
  (38px floor), `statusBarHeight` (26px), `space(n)`.
- **Components**: `sectionLabel(Page|Card|Inline)` (Page = H1 + rule, Card =
  bold H2, Inline = caption); `confirmAction(id, open, title, body, label)` for
  every destructive verb; `propertyRow(key, value, StatusKind)`; `ButtonVariant
  {Primary, Secondary, Destructive, Quiet}` on `actionButton` (six existing
  arguments unchanged, the variant is a seventh); `sectionTabs` falls back to a
  combo when the row cannot fit (so a tab is never clipped or wrapped out of
  reach); `beginToolbarRow` uses the token height.
- **Shell**: the header is page icon + H1 + shortcut, with a bot pill on the
  right (state dot, name, state, world, ping) that opens the Bots page so the
  context is switchable from any page. The rail collapses to icons below
  900x600 instead of shrinking nine rows to 20px, and its footer becomes one
  **Account** row whose popup carries version, update, license, community, Hub
  and sign-out (at 480 the full footer is unreachable). The content region is a
  workspace with a 26px **status bar** (selected bot/state/world left; fleet,
  proxy mode, license and version right). Toasts sit above that bar.

**Pages, by highest-impact change:**

- **Bots**: Add bot is a toolbar Primary that opens a modal containing the same
  `drawCreateForm`; the form is gone from the sidebar, so the fleet table gets
  the page and the form is reachable without scrolling. The 2x2 action grid is
  Add/Start all/Stop all/Save (Clear filter duplicated the search box's own X
  and was removed).
- **Bot detail**: a persistent action strip (Connect/Disconnect Primary, Warp
  field + button, Leave world) above the tabs, on every tab; the seven-tab row
  uses the responsive `sectionTabs`; the Inventory table now honours its sort
  headers (they were a dead affordance) and Drop/Trash confirm with the stack
  count; Players has an empty state instead of a header-only table.
- **World**: Warp field + Primary button in the toolbar, one **View** popup
  carrying Grid/Players/Drops/Walkable/Blocks/inspector/Fit (the old checkbox
  row silently disappeared when it did not fit), a `click walk · drag pan ·
  wheel zoom` legend over the canvas, and an inspector that can be collapsed so
  the map takes the full width.
- **Console**: Copy/Export/Auto scroll/Timestamps moved into a **More** menu
  (the row overflowed at the minimum); Export reports the path and line count
  through a toast and exports the *filtered* lines; a zero-match view is an
  explicit empty state, not a black box. The filtered index list is cached
  against a ring mutation counter plus the filter tuple, so an unchanged frame
  no longer re-runs `colorStripped` over every record; Clear, pause/resume and
  a record removal bump the counter because the cached indices refer to a
  snapshot size.
- **Executor**: the script name is ellipsised (it pushed Files/Scan/binding off
  the row), the action bar drops Console below 640px so four buttons + Hot
  reload fit, and the unsaved-switch decision is drawn **above** the disabled
  editor instead of below it (where the editor's height had pushed Discard/Save
  off the page).
- **Database**: search matches an **id prefix** as well as a name; the flag
  filter is applied before the 15-row window (it used to filter the window and
  return nothing while matches existed further down); the list share adapts
  instead of a fixed 260px; the detail pane has a Copy id button; the stale
  "until the download finishes" line is gone.
- **GrowScan**: the two summary cards became a two-row compact strip (the 280px
  card rule stacked them at 720 and ate the page before any table); a rescan
  now runs only when `World::revision()` or the player count changes, not once a
  second; the block detail has Copy id.
- **Proxy**: Add/Import moved into a modal opened by a Primary "Add proxy" (the
  inline host/port/user/password row overflowed 720 and pushed the pool table
  down); pool search, passwords hidden behind "Show passwords", Remove goes
  through `confirmAction` and reports the save through a toast.
- **Switch**: the Active radio reads `context.selectedBotId` (it read a private
  `focusBotId` nothing else set, so Bots and Switch could disagree), and the
  column set is built by width — Uptime/Script/Proxy are dropped below
  800/690/610px. A fixed nine-column set was ~870px, so at 720 the actions
  column landed past the table edge and its buttons were unpressable. A reverse
  map keeps the header sort pointed at the logical column.
- **Bot detail Logs**: the count is the visible count (`N of M line(s)`) instead
  of the raw ring size, so a filter that matches nothing no longer reads
  "120 line(s)" beside an empty console.
- **Bot detail Players**: a `DataTable` with sortable Id/Name/X/Y/State/Local,
  plus separate empty states for "nobody here" and "no player matches".
- **Bot detail Automation**: Pacing, automation stats and the fleet card sit
  behind one `CollapsingHeader` (open by default at >= 760px), so the tab is no
  longer four screens long at 720.

**Engine**: `World::revision()` (atomic, bumped by parse/clear/reset and every
tile, damage, drop and npc mutation) is the only engine change; GrowScan uses
it. `World.revisionAdvancesOnEveryMutation` pins it. `Theme.theTypeScaleIsOrderedAndTheRadiusIsEight`
pins the scale and radius.

Verified 2026-10-31n: Debug and Release build with no new warnings.
**GameTests 207/207, UITests 26/26, ProtocolTests 29/29, SmokeTests 45/45.**
A Debug smoke run against a throwaway `ZEPHYR_HOME` exited 0 with 0
`imgui-error`, 0 ERROR, 0 FATAL and `9 pages`. Captures at 1120x720 (the
documented 720x480 minimum on this 150% display) and at 860x600 were reviewed.
The compact rail was captured and fixed: the wordmark was clipped mid-letter in
a 50px rail (it now draws the cube mark) and the wide footer text was drawn
under the icons (the compact rail now returns after one Account glyph at the
foot, whose popup carries version/update/license/links/sign-out). The H2 size
was reduced after the first capture.

**Not verified: any page with real data** (no live bot — every account is
banned, so the tables and the bot pill were only seen empty), and the Proxy
modal, Switch column budget, Logs count, Players table and Automation
disclosure were not captured in a window (they compile and the smoke run is
clean; they need a click-through with data). That is the remaining UI evidence,
not missing code.

====================================================================
=Finished as of 2026-10-31m (the place-and-break card is two steps for a new
user: tap tiles, pick a block — read before touching
`BotDetailPanel::drawReachGrids`)

**The PnB card was a control panel; it is now two numbered steps.** Everything a
new user needs is "where" and "what":

1. **"Tap the tiles around the bot where it should build"** over the 3x3 grid,
   with the count underneath. The centre cell (the bot's own tile) is now
   `enabled = false` with the bot glyph as its anchor — it could never take a
   placement, and a selectable tile that silently fails was the worst part of
   the old card. A stored mask that still has bit 4 set is cleared and saved
   once on draw, so the loop cannot waste its three confirmation tries on it.
2. **"Pick the block to place"** is a combo of the foreground blocks the bot is
   carrying, labelled `Dirt (#2)  x8`. The bag list is what enforces "the id
   must be in the inventory": there is nothing to choose that cannot be
   placed. The status line under it is one sentence (green `Will place Dirt
   (#2) - 8 in the bag`, or exactly what is wrong).

**The typed item id still exists, folded under "Advanced: use an item id"**
(a `TreeNode`): the same field, the same persistence, for a script user or an
id copied from the Database page. Do not delete it — the owner asked for a typed
id first and for lay-user simplicity second; both requirements live on this card
only because one is collapsed.

The bottom explanation is one sentence ("builds on every tile you picked, breaks
the block again, repeats until the bag runs out") instead of three; the old
centre-cell disclaimer is gone with the disabled cell. Start/Stop, the
`starting`/`did not start` reporting from 2026-10-31l, and the "N left in the
bag" line are unchanged.

Verified 2026-10-31m: Debug and Release build with no new warnings; GameTests
206/206, UITests 25/25, ProtocolTests 29/29, SmokeTests 45/45; a Debug smoke run
against a throwaway `ZEPHYR_HOME` exited 0 with 0 `imgui-error`/ERROR/FATAL.
**Not verified visually: the card was not drawn in a window this time** — it
needs a bot selected on the Automation → PnB tab, and no capture harness was
run; the layout is the two-step composition above plus the widget-level tests.

====================================================================
=Finished as of 2026-10-31l (the login no longer eats the world-select menu —
verified live — and place-and-break now says when it did not start — read before
touching `acknowledgeLogon`, the PnB card's Start, or `PlaceBreakTask`'s
refusal logging)

**The 2026-10-31k change is verified live: with the item-data refresh out of the
login, the world flow is back.** The owner's 15:02 run logged on, received the
welcome burst and `inventory: 7 item(s)` at login, and **entered GM1ALIAKB
automatically** without a `join_request` — the menu/redirect path the refresh had
been suppressing. So the refresh stays out of `acknowledgeLogon`; it is the
Inventory tab's on-demand action.

**That same run ended in a 60-day AUTO-BAN at 15:04:49**, two minutes after the
world load and ~30 s after `Collected 8 Dirt. Rarity: 1`. The server's own text
was `Ban mod added, 60 days left` / `AUTO-BANNED BY SYSTEM`; the client latched
it (`the server refused this account ... not logged in again until its
credentials change`). Nothing in the run points at a malformed packet: the only
tile action the log shows is the collection. The risk factors on this machine are
recorded, not fixable here: ~10 logins on that one account in ~90 minutes from
the same IP with no proxy, an IP that already lost eight accounts to auto-bans on
2026-10-22, and **old Zephyr builds still present** (the log interleaves a
15:03:59 Release session with the pre-2026-10-21 HTTP proxy and 8 pages, i.e. a
build without the single-instance guard), so multiple instances/accounts could
log in from one machine. The client cannot see or undo a server ban; do not
spend more logins on a banned account, and do not treat this as a packet bug.

**Place-and-break in an unlocked world should work, and the packet path is the
capture's own** (`TILE_CHANGE_REQ` with the item id, then a State with `0xC20`;
the fist is 18). The 15:02 session never logged `place and break started: block 2
on 3 tile(s)`, so the task never ran — the likeliest blocker is the typed id
against the bag at the moment Start was pressed (the login bag held 7 items; the
8 Dirt only arrived at 15:04:15, well after the attempts began). Three changes
make that answerable instead of silent:

- **Start commits the typed id before building the task.** The field normally
  writes on focus loss; a Start pressed in the same gesture must not run the
  previous id from `bots.json`.
- **A queued task the manager refuses is reported.** `pnbStartPending_` +
  `AutomationStats::started` at the press: if the counter does not move and the
  task is not running within a second, the card says *the loop did not start;
  the bot's System log has the reason* instead of leaving `starting` on screen.
- **The first local refusal per cell is logged at INFO** in `PlaceBreakTask`
  (out of reach, no local player, the bag changed between the check and the
  call); repeats stay at Debug.

Note the on-disk `zephyr.log` was truncated at `15:02:48` (the session ended
before the logger flushed), so the owner's UI copy is the record for that run.

Verified 2026-10-31l: Debug and Release build with no new warnings; GameTests
206/206, UITests 25/25, ProtocolTests 29/29, SmokeTests 45/45; a Debug smoke run
against a throwaway `ZEPHYR_HOME` exited 0 with 0 `imgui-error`/ERROR/FATAL.
**Not verified live: the PnB card's new messages and an actual place in an
unlocked world** — that needs an unbanned account.

====================================================================
=Finished as of 2026-10-31k (the item-data refresh is no longer sent during
login — it ate the world-select menu; it is an on-demand Inventory action now —
read before touching `acknowledgeLogon`, `BotConnection::requestItemData`/
`joinWorld`, or `Bot::dispatchGameUpdate`)

**A second live run (14:49) with the refresh + Text-channel join still could not
enter a world.** The bag arrived at 14:49:48 (`inventory: 7 item(s)`, 24 s after
`logon accepted`), and every `join_request` for `anandakhanem` timed out with no
reply — not even the new `server said while entering a world:` line fired. The
correlation across the live sessions is the finding:

| session | item-data refresh in login | world-select menu | bag |
| --- | --- | --- | --- |
| 13:52, 13:54, 14:13 | no | arrived; server put the bot in a world | no |
| 14:31, 14:49 | yes | never arrived; joins ignored | yes |

The retail client only sends `action|refresh_item_data` because its own
items.dat is stale, and it waits for `SEND_ITEM_DATABASE` before
`action|enter_game`; injecting it into Zephyr's login reorders the server's
session flow and the menu never comes. A world-select screen that never arrives
is an unusable bot, so:

- **`acknowledgeLogon` no longer sends the refresh.** The bag is then not
  guaranteed at login (see 2026-10-31i/j), which the Inventory tab already
  states honestly.
- **`BotConnection::requestItemData`** is the on-demand form (Text, netid 2),
  surfaced as **Request bag** on the Inventory tab's "the server has not sent
  the bag yet" state. It runs after the session exists, so it cannot disturb the
  login/menu flow. `Bot::refreshItemData` logs the ask at INFO.
- **`join_request` stays on Text (netid 2)** — the 2026-10-31j change is kept;
  both reference clients use Text, and the door that owns the menu is what
  ignored GameMessage. The 14:49 failure happened with Text joins *and* the
  refresh, so the refresh is the variable that changed the menu behaviour.
- **While `EnteringWorld`, every `GameUpdatePacket` the server sends is named at
  INFO** (`packet type N (NAME, X bytes) while not in world`), so the next
  failed join shows whether the server answered and with what, instead of only
  a 30 s timeout.

Verified 2026-10-31k: Debug and Release build with no new warnings; GameTests
206/206, UITests 25/25, ProtocolTests 29/29, SmokeTests 45/45; a Debug smoke
run against a throwaway `ZEPHYR_HOME` exited 0 with 0
`imgui-error`/ERROR/FATAL. **Not verified: the join after the refresh moved out
of login** — that is the owner's next live run. If it still times out, the new
`packet type` lines and `server said while entering a world:` line are the
evidence to read before changing anything else.


====================================================================
=Finished as of 2026-10-31j (a world join from the world-select screen never
sent its request on the channel the door reads, and the bag is finally verified
live — read before touching `BotConnection::joinWorld`/`makeJoinRequest`,
`acknowledgeLogon`, or `Bot::handleServerText`)

**The owner's first live run after 2026-10-31i verified the bag and exposed a
join bug in the same session.** At 14:31:38 the log read `bot 1 inventory: 7
item(s), server reports 16 slots`, right after the server's "One moment,
updating item data..." — i.e. the `action|refresh_item_data` step added in the
block below is what made the server send the bag, in sessions where three
earlier logins received none. The bag arrives about six seconds after
`enter_game`, because the item-data update sits in between. **Superseded by the
2026-10-31k block above: the send was moved out of the login because the
world-select menu stopped arriving while it was there. It lives on as the
Inventory tab's Request bag action.**

**The same session could not enter a world: eight `join_request`s, four per
login, every one sent on GameMessage (netid 3), drew no answer at all** — two
consecutive logins, a 30 s `EnteringWorld` timeout each. One second before the
first of them `action|enter_game` on Text (netid 2) had been answered, and the
retail capture's only client GameMessage verbs are `quit_to_exit`/`quit`. Both
reference clients send every `action|` through their Text channel
(`Mori::send_text`, GTBot-JS `sendText`). A join sent from *inside* a world had
worked on GameMessage (13:54, door 'PEPE'), so the world server tolerates it
while the door/lobby server that owns the world-select screen does not.

What changed:

- `BotConnection::makeJoinRequest(worldName)` is the pure builder (upper-cases
  the name, no trailing bar, door names keep their `WORLD|DOOR` pipe) and it
  rides **netid 2**. `joinWorld` sends it. Pinned by
  `WorldJoin.theRequestRidesTextAndCarriesTheUpperCasedName`.
- **Do not "fix" `quit_to_exit` to Text.** The retail capture sends it on
  GameMessage; only `join_request` was on the wrong channel.
- While `state == EnteringWorld`, `Bot::handleServerText` now logs the server's
  own text at INFO, colour-stripped and cut to one line, skipping chat and
  sound verbs. A join refusal ("That world is full", a password prompt) is the
  answer to a silent timeout and used to reach only the Debug log.

Verified 2026-10-31j: Debug and Release build with no new warning.
**GameTests 206/206** (the new WorldJoin case), UITests 25/25, ProtocolTests
29/29, SmokeTests 45/45; a Debug smoke run against a throwaway `ZEPHYR_HOME`
exited 0 with 0 `imgui-error`/ERROR/FATAL and 9 pages. **Not verified: a world
join after the channel fix** — the owner's next run is the test. The tells are
`loaded world '<NAME>'`, or, if it still fails, the new `server said while
entering a world:` INFO line naming the server's own reason.


====================================================================
=Finished as of 2026-10-31i (the bag is not sent at login, so the Inventory tab
names which of three states it is in; place-and-break takes a typed item id and
runs until the bag is empty; GrowScan is a card page — read before touching
`BotConnection::performLogin`, `acknowledgeLogon`, `Bot::applyInventoryState`,
`PlaceBreakTask`, or `GrowScanPanel`)

**The bag is not sent on a normal login, and three live sessions proved it.**
On 2026-10-31 the owner's account (`osuwardika@gmail.com`) was logged in three
times (14:11, 14:13 and 14:14, Debug, a copied `ZEPHYR_HOME`) with debug
logging. Each session reached `logon accepted` (one redirect, hop 1), received
the world-menu burst and `SEND_MAP_DATA`, and entered a world (ANANDAKHANEM,
GM1ALIAKB after a real `join_request`). **Not one `SEND_INVENTORY` (type 9)
arrived in any of them** — grep the whole session for `packet type 9` and there
is none. The only inventory packets in the entire log are the 2026-10-30 20:01
(2 items) and 22:29 (7 items) sessions, both of which were the fresh account's
tutorial burst on that same day. So the account is not broken: the server
simply did not send the bag, and an empty Inventory tab was the truth.

That makes three things true, and they are the ones to keep:

- **`Bot::inventoryReceived()` is the fact, not `usedSlots() == 0`.** Set by the
  first valid `SendInventoryState` of a session, cleared by `Bot::stop()`, which
  now also clears the bag: an inventory belongs to the session that carried it,
  and keeping it after a disconnect showed a stale bag on a logged-out bot.
- **`applyInventoryState` logs at INFO:** `bot N inventory: M item(s), server
  reports K slots`. It used to be a Debug line, which at the default level left
  "did the bag ever arrive" unanswerable — the one question a user reporting an
  empty Inventory tab needs. The server sends this rarely, so the line is cheap.
- **The Inventory tab's empty state names the state:** not connected → *start the
  bot first*; connected and `!inventoryReceived()` → *the server has not sent the
  bag this session, and the System log prints an `inventory:` line when it does*;
  otherwise → *the server reported no items*. The old "the bag arrives with a
  world join" text was wrong and is deleted — the live evidence above shows a
  world join without a bag.

**Two real defects sat next to that, and both are fixed.**

- **`performLogin` dropped every non-CallFunction GameUpdatePacket** with a bare
  `continue` — so a `SendInventoryState` that landed in the logon window (the
  bag is sent once per session) was gone before the reactor ever saw it. Frames
  the login loop does not act on are now kept in `loginBacklog_` (cap 64) and
  dispatched by `onGameReadable`'s first pass, in order, through the normal
  `dispatch` path.
- **The client never sent `action|refresh_item_data`.** The retail 5.61 capture
  (`GrowTrace` 2026-10-30) sends it immediately before `action|enter_game`; the
  server answers `SEND_ITEM_DATABASE` (~1 MB, which this client has no use for —
  `items.dat` ships beside the exe — and the dispatcher's default case ignores).
  `acknowledgeLogon` now sends it first, best effort. **Whether this makes the
  server send the bag is UNVERIFIED** — it is the captured client's own sequence,
  not an invented packet, and the proof is the INFO `inventory:` line. Do not
  remove it after one session that still has no bag without checking whether
  `SEND_ITEM_DATABASE` was answered at all.

**Do not spend the owner's account on test logins.** The three sessions above
were run to get this evidence; the owner then said repeated login/logout can get
the account flagged and took the live testing from there. Everything below is
the owner's to verify.

**Place and break is the loop the owner asked for.** The card on the Automation
→ PnB tab now starts with an **item id field** (`place_break_item` in
`bots.json`); the bag list below it is a shortcut that writes the same field.
`PlaceBreakTask::start` refuses an id the catalogue does not know, an id that is
not a foreground block, and an id the bag does not carry — "the id must be in
the bot's inventory" is part of the task's definition, not a UI hint. With the
id valid, the loop alternates place → punch on the selected 3x3 cells, one paced
action per tick, until `inventory().countOf(id) == 0` and no selected tile still
holds the block; then it completes and logs one of four reasons (bag empty,
remaining block would not break, no free tile, every tile refused). The card
shows `N left in the bag` while running and a one-line "the loop finished: the
bag has no block #id left" when it ends on its own. The engine re-reads the bag
every pass, so a count cached at Start cannot outlive the last block.

**GrowScan is a two-card page with one filter row per tab.** The summary is two
side-by-side cards (World: foreground/background tiles + ids, locks, seeds,
players/npcs; On the floor: stacks/amounts, gems, balance when known) instead of
a naked property grid; a second toolbar row carries the search plus the
tab-specific control (layer combo on Blocks, *Only gems* on Floating). The Blocks
split's left column is 44% of the width clamped to 250–380 px — the old flat
340 px left ~120 px for the detail pane at the 720 px minimum — and the detail
pane names the item, its type/category, tile count, share, and the count on the
other layer when the same id is used there. The Floating tab keeps its
nearest-first grouped table; the gem count line only appears when gems exist.

**`tools/shutdown-repro.ps1` needed `$proc.Refresh()`** before reading
`MainWindowHandle`: a Process object caches its handle from the first read, and
without the refresh the post went to a null handle (PowerShell threw
`Cannot convert null to type IntPtr`) even though the window was up. Fixed in
the tool.

Verified 2026-10-31i: Debug and Release solutions build with no new warning (the
usual set). **GameTests 205/205**, including the new
`PlaceBreak.theLoopEndsWhenTheBagHasNoBlockLeft` and the corrected
`PlaceBreak.startRefusesWhatItCannotActOn` (a world with no bag of the block is
now refused; the fixture that starts successfully carries a stack);
**UITests 25/25**, ProtocolTests 29/29, SmokeTests 45/45. A Debug smoke run
against a throwaway `ZEPHYR_HOME` exited 0 with 0 `imgui-error`, 0 ERROR and 0
FATAL, and the log read `UI initialised (9 pages, ...)`. **Not verified: the
populated GrowScan page, the PnB card drawn with a live bag, and whether the
bag now arrives** — all three need a live login, which is the owner's to run.
The `inventory:` INFO line is the tell for the last one.


**The block below is "Finished as of 2026-10-31g (a Lucifer-style farm
script now runs: status vocabulary, walking findPath, auto_reconnect, Webhook —
read before touching `botStatusName`, `botFindPath`, or LuciferCompat's
Webhook)" below.**

**The block below is "Finished as of 2026-10-31f (the Database page caches
its catalogue walks, and the World map pans on a drag — read before touching
`ItemPanel`'s caches or `WorldCanvasState::allowPan`)" below.**

**The block below is "Finished as of 2026-10-31e (a pickup now reaches the
bag, the walk packet carries the retail y, and a closing app tells the servers —
read before touching `applyItemChangeObject`, `moveTo`'s y, `EnetSocket::close`,
or the crash hook)" below.**

**The block below is "Finished as of 2026-10-31d (uptime on hover, the Log
row action lands on the bot's own World log, the pump debug lines are gone, a
Database click copies the item id, and the Executor is reworked)" below.**

**The block below is "Finished as of 2026-10-31c (the Session tab is a
2x2 card grid — read before touching `BotDetailPanel::drawSession`)".**
It records the rework from five stacked full-width cards to Session | Traffic
and Proxy | Connection path, the state/work chips, and the one-line
sent · received format.

**The block below is "Finished as of 2026-10-31b (place and break is a
real task now — read before touching `PlaceBreakTask`, `placeBreakItem`, or the
Place-and-break card)".** It records that the 3x3 grid used to be a
stored setting nothing consumed, the task that now places and breaks the chosen
block id on the selected cells, the confirmation window that keeps it from
placing twice before the server echoes a tile, and the punch budget that stops
it hammering a tile the server will not break.

**The block below is "Finished as of 2026-10-31 (the Automation tab is a
card grid, and a delay slider reads seconds once it is a second — read before
touching `delaySlider`, `formatDelay`, `mutedText`'s wrap flag, or
`BotDetailPanel::drawPnB`)".** It records the one-second unit switch on
every millisecond slider (and why the value is painted instead of handed to
`SliderInt`'s format string), the two-column PnB row, the card-wrapped
AutoPlant/AutoFishing/Chat tabs, and two capture-harness facts that cost time.

**The block below is "Finished as of 2026-10-30i (a browser token is the
desktop client, and claiming Android got a fresh account AUTO-BANNED — read
before touching `greetingPlatformId`, `doorIdentity`, or the greeting's
`mobile` flag)".** It records a live ban one second after spawn of a
fresh Google account, why the AutoTutorial never ran (the ban is not gameplay),
the two identity defects that made a PC Google session claim the Android
client, and the one-line-family fix. The 2026-10-27b rule "every non-password
kind is mobile" is superseded for browser tokens — only a save.dat provider
record is mobile. Read the block before changing any platformID.

**The block below is "Finished as of 2026-10-30h (a first launch on a
clean machine writes a curated config beside the exe, and config files only
ever hold what differs from the compiled defaults — read before touching
`Config::serialize`, `Config::loadFromString`, `freshInstallConfigText`,
`AppContext::configPath`, or `defaults_`/`pinnedPaths_`)".** It records the
diff-based config save (so `version`, Discord presence, protocol identity and
every untouched default never reach disk), the pin rule that keeps first-run
template lines alive, and the fresh-machine bootstrap that makes a clean VPS
self-contained from the first launch.

**The block below is "Finished as of 2026-10-30g (a fresh account can now
play its tutorial itself — read before touching `TutorialTask`, the FTUE
handlers in `Bot::applyCallFunction`, or the Preferences card's Auto Tutorial
switch)".** It records the GrowTrace capture of a real fresh Google
account running the whole Welcome-to-Growtopia questline, what the server
actually grants and asks for (a free My First World Lock 9640, the FTUE flag on
`enter_game`, completion only announced on console lines), how the task gates
on those lines instead of local assumptions, and the two things unverified.
Read `docs/tutorial-capture.md` for the packet-level evidence.

**The block below is "Finished as of 2026-10-30f (a failed token login
now reaches the shared login gate, and a redirect presents the device the
handshake did…)".** It records two ban-risk defects: every non-password
login path reported `LoginFailure::None` to the gate (which *resets* the
soft-block/backoff counters, so token failures neither accumulated the latch
nor left a password bot's streak intact), and a bare ltoken's redirect minted a
fresh rid/mac/wk, presenting a different device at the door than checktoken one
hop earlier. Read it before touching `LoginGateTurn`, `gateFailureFor`,
`applyRedirectIdentity`, `redirectIdentityFor` or `BotConnection`'s
`sessionRid_`/`sessionMac_`/`sessionWk_`.

**The block below, "Finished as of 2026-10-30e (a live 5.61 capture
settled the login identity: protocol 227 and a SHA-256 KLV…)" below.** It
records that GrowTrace showed the retail client sending protocol 227 at
`server_data`, in the web dashboard, in the ENet greeting and in the redirect;
that the KLV is four salted SHA-256 folds over protocol/version/rid (64
lowercase hex, `hash` not consumed); and that the hex case inside the folds is
load-bearing. Read it before touching `computeKlv`, `GrowtopiaConstants`'
identity defaults, or `buildLoginGreeting`.

**The block below, "Finished as of 2026-10-30d (a click now digs down
through breakable blocks, and the main map zooms…)" below.** It records that
click-to-walk already admitted diggable nodes but spent its per-block punch
budget on refusals the pacer never sent and recomputed the budget from shrinking
health, that `World::isDiggable` now accepts only ordinary foreground blocks,
and that the World tab zooms under the cursor while the bot-detail picture stays
pinned to the fit scale. Read it before touching `Bot::pumpWalk`'s dig branch,
`World::isDiggable`, or `WorldCanvas::zoomedOffset`.

**The block below, "Finished as of 2026-10-30c (the crash handler now
writes a full diagnostic report…)".** It records that the crash handler
used to write a minimal text file with only the exception code and address, and
that it now captures stack trace with symbol resolution, register state, module
list, and generates a minidump. Read it before touching `CrashHandler`,
`handleUnhandledException`, or the crash report format.

**The block below, "Finished as of 2026-10-30b (a Google sign-in with no
Growtopia account now names itself…)" below.** It records that Growtopia stops a
Google account with no Growtopia account on a "choose your name" form (not on the
token reply), that the pane already had a submitter for it but nothing to put in
it, and that a player-shaped name is now generated, submitted, and used as the
bot's name. Read it before touching `GrowIdGenerator`, the name submit in
`GoogleSignIn`, or the Google branch of `BotsPanel::performCreate`.

**The block below, "Finished as of 2026-10-30 (a login no longer warps
itself into a world, and a fleet start refuses to put the whole fleet on one
IP…)".** It records that a login used to answer the server's
world-select menu with `config_.world` (so every session was in a world one
second after `logon accepted`, which gets an unfinished account kicked out for
the tutorial), that only a world the user asked for is answered now, and that
`BotManager::preflightStartAll()` refuses a Start all that would log several
proxyless bots in from this machine's IP at once. Read it before touching
`Bot::warp`, `pendingWarpWorld_`, `preflightStartAll`, or the Bots toolbar.

**The block below, "Finished as of 2026-10-27b (every ltoken login died at
the door…)",** records that the redirect packet was telling the
door `0,1,1` (the desktop triple) for a session that had told hop 0 `3,1,1`, the
six live refusals across four door hosts that pinned it, and the one-line change
in `BotCredentials::doorIdentity`. Read it before touching `doorIdentity`,
`platformId`, or the redirect packet's `platformID`.

**Then the block "Finished as of 2026-10-27 (the license heartbeat
never left the client after a relaunch…)".** It records why an
activated license verified offline but sent zero `POST /v1/heartbeat` across a
whole live session, the fresh-instance-per-beat cause in
`Application::maybeHeartbeatLicense`, the one-line storage read that fixes it,
the new LicenseTests case, and the live end-to-end proof against the localhost
server (activation → heartbeat 200, 63 ms apart). Read it before touching
`LicenseService::heartbeat`, `CodeStorageKey`, or the heartbeat schedule.

**Newer work in the block after it, "Finished as of 2026-10-23 (a mobile token
now claims the Android client, a phone's save.dat yields a credential, and
Lucifer scripts get their names back…)"** records three ports from
`lucifer-linux`, the one claim that was deliberately NOT ported and why, and the
alias rule that made a duplicate `getInfo` impossible. Read it before touching
`GrowtopiaConstants::mobilePlatformIds`, `Bot::SaveDat`, `ProviderToken`, or
`Scripting/Bindings/LuciferCompat.cpp`.

**And the block after that, "Finished as of 2026-10-22 (one click now walks the
whole way…)"** records that `walkPath` was a synchronous loop that
died on its own pacer's interval, and that `positionEpoch_` cancelled the bot's
own walk on the server's echo of its steps — so a click bought one tile. A walk is
a destination advanced one step per tick now. Read it before touching
`Bot::walkPath`, `pumpWalk`, or `positionEpoch_`.

**The block after it, "Finished as of 2026-10-22 (the unhandled CallFunction
list was audited against three working clients…)"** records that
of the 35 functions the live log called unhandled, exactly one was a real gap —
`SetHasGrowID`, which is the only source of the account name on an ltoken login
and whose name lives at variant index **2**, not 1 — and that the rest are
cosmetic pushes Mori, nxrth and GTBot-JS ignore too. Read it before "fixing" an
`unhandled call function` line: answering a server push nobody asks you to
answer is a new packet, not a fix.

**The next block, "Finished as of 2026-10-22 (the Proxy table's buttons
now have unique IDs…)"** records that the row buttons shared one
ImGui ID because the row key was `host:port` (a pool holds several accounts on
one host), which is what made `Test` unpressable, and that `Geo` is gone because
`Test` looks the country up itself. Read it before touching `ProxyPanel`'s
`keyOf`, its column budget, or anything that keys state by proxy address.

**The block after it, "Finished as of 2026-10-22 (a dialog is now read and
answerable, and reachable is a flood fill)",** records that
`OnDialogRequest` was the one CallFunction the engine never handled - a bot could
not see a lock's access prompt, let alone answer it — and that
`Pathfinder::reachable` claimed to be a BFS while it answered "walkable and
inside the square". Read it before touching `Bot::recordDialog`,
`Bot::dialogReturn` or `Pathfinder::reachable`.

**The block after it, "Finished as of 2026-10-22 (the pathfinder is an A*,
and a lock opens to its own owner …)".** It records that the A* heuristic was a
tenth of the right scale (negative on a diagonal, so the search was Dijkstra),
and that a lock's access list is now parsed so a permission-gated tile can open
for the bot that owns or is listed on it. Read it before touching
`Pathfinder::find`, `World::isTilePassable` or `World::hasLockAccess`.

**The block after it, "Finished as of 2026-10-22 (a live session now reads
the server's own end-of-session text …)".** It records that post-login
`action|logon_fail` / `action|log` text is no longer only logged: it becomes the
same hold a refused login produces, `action|request_token` is honoured once per
session, and the reactor thread only records the decision because a disconnect
from it would join itself. It also records the same treatment for the **console**
line a real 60-day ban actually arrives on, the new `BotState::Banned`, and the
socket-loss latch that ends a session the server has already closed. Read it
before touching `Bot::handleServerText`, `Bot::applyServerRefusals`,
`BotConnection::pumpOnce`, `BotState`, or `BotConnection::scheduleReconnect`.

**The block after it, "Finished as of 2026-10-22 (a Google sign-in now
creates its bot, and the pane reads frames …)".** It records the
`kPageTextProbe` that reads the token out of the top document **and** every
same-origin frame, the 400 ms `kScrapeTimer` that replaced `NavigationCompleted`
as the only trigger, and the auto-create that no longer waits for the email field
(name order: Grow ID, then the form's email, then `uniqueTokenBotName()`, with the
parked token re-keyed to whatever name wins). Read it before touching
`GoogleSignIn::scrapeTokenFromPage`, `pollForToken`, or `BotsPanel::performCreate`.

**The block after it, "Finished as of 2026-10-22 (the Console paints the
game's colour codes too …)".** It records the palette reaching the
**global Console** page and no longer being a bot-Logs-only thing, the new
`ColorCodes::colorStripped` (one way to get the text a view actually shows, now
used by every filter, Copy and Export), and `growtopiaText(text, base, maxWidth)`
returning whether it cut so a one-row table cell can tooltip the full line. Read
it before touching `ConsolePanel`, `growtopiaText`, or a log filter.

**The block after it, "Finished as of 2026-10-22 (the world view scrolls, the
bot-detail picture fits the whole world, and players are drawn again …)" just below
§0.** It records one knob (`WorldCanvasState::minTilePixels`) driving both world
views — the World tab's 4px floor that scrolls, the bot detail's 0 that shrinks the
whole world into the box — the wheel-not-zoom scroll clamped by the pure
`WorldCanvas::scrolledOffset`, the deleted `zoomFactor`/`Camera`, and the restored
clothing-slot avatar compositing with its marker fallback. Read it before touching
`WorldCanvas`, `WorldPage::drawMap`, or `BotDetailPanel::drawWorld`.

**The block after it, "Finished as of 2026-10-22 (the AutoFarm Settings card …)",
records the AutoFarm/AutoCollect card** — `Enabled` as a real
task toggle, the Chebyshev range ring and the geometry a capture script has to know
about it — the deletion of the AutoCollect sub-tab, and a real read out of bounds in
`World::parse`, which accepted a tile count below `width * height` and left `tile()`
indexing past the end of the tile vector. Read it before touching `AutoFarmTask`,
`reachGrid`, or `World::parse`.

**The block after it, "Finished as of 2026-10-21 (the license gate sizes itself to
its card …)", records the gate redesign**: the panel composition, the spinner
group, the status line outside the panel, the measured heights, and the two traps
that make a posted-input capture lie about what the gate looks like. Read it before
touching `LoginView`, `LoginTokens.hpp`, or `fitGateToCard`.

**The block after that, "Finished as of 2026-10-21 (D3D11 + WARP …)", records the
renderer migration.** Read it before touching `UIManager`'s device, an ImGui
`vcxproj` link line, or anything that used to listen on `127.0.0.1:18080`.

**The block after it, "Finished as of 2026-10-14", is still the map for
Google/WebView2 sign-in**: the ltoken-only path, Lua `addBot`, the
scripts-beside-the-exe change, and the Add-bot / Switch / Console UI fixes, each
with the file to open. Read it before touching the bot-creation form, the Switch
tab, the inventory parser, or anything WebView2. Two standing traps from that
session: `ZEPHYR_DEV_BYPASS_GATE` is the only way to see a page without a
license (Debug only), and a `BeginTable` given more height than the window has
returns false and silently drops its whole contents — that is what hid the Add
bot form for a while.

**THE COMMAND LINE IS GONE (2026-10-13).** The owner removed every flag:
`--headless`, `--exec`, `--world`, `--no-proxy`, `--no-bots`, `--no-scripts`,
`--config`, `--root`, `--set`, `--version` and `--help` are all rejected, and
`Zephyr.exe <anything>` exits **2** with usage on stderr. There is no exception
for CI.

This was decided because PRD v0.2 §3 requires the app to *always* run elevated,
which rules out a headless mode a job could drive without a UAC prompt, and the
owner preferred removing the automation flags over granting an ADM-4 exemption.
It also overrides PRD v0.2 §6 (F-1/F-2, the portable folder) — **no portable
folder was added**; the storage root stays `%LOCALAPPDATA%\Zephyr`.

Three consequences that are easy to get wrong:

1. **`ZEPHYR_HOME` still works and is now the only override.** It is an
   environment variable, not a flag, and `Storage::defaultRoot()` checks it
   first. Every test run in this file that used `--root <copy>` must now set
   `ZEPHYR_HOME=<copy>` instead, or it will write to the real profile.
2. **`main.cpp` sets `startProxy`/`startBots`/`loadScripts` explicitly.**
   `StartupOptions::startBots` defaults to **false**, and `main.cpp` used to
   derive it from `--no-bots`. Inheriting the default silently skips the entire
   saved-bot path, including the "loaded and NOT started" message.
3. **`main.cpp` is the only translation unit in the app project**
   (`vs/Zephyr.vcxproj:20`), so `ZEPHYR_REQUIRE_ELEVATION` is defined for it
   alone.

**Elevation (PRD v0.2 §3, ADM-1/ADM-2/ADM-3), and the Debug exemption.** Release
carries `UACExecutionLevel=RequireAdministrator` in `vs/Zephyr.vcxproj`, and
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
Debug run honours `ZEPHYR_HOME`, loads the saved bot and does not connect.

====================================================================
=Finished as of 2026-10-31h (GrowScan: a page that counts every block, drop and
gem in the loaded world — read before touching `WorldScan`, `GrowScanPanel`, or
the nine-page nav)

**A ninth page, and it reads only what the bot already holds.** `GrowScan`
follows `context.selectedBotId` like the World page and answers "what is in
this world": every foreground and background item with a count and share, every
floating stack with its nearest position and Chebyshev distance, gems called
out, locks and seeds, players/NPCs, and the account balance when the server has
reported it. It sends nothing — SendMapData plus the tile-change echoes and
`ItemChangeObject` already maintain the model.

**The scan is engine code with no ImGui,** so it is pin-testable:
`src/Game/World/WorldScan.{hpp,cpp}` → `scanWorld(world, items, botX, botY,
playersPresent)`. Rules that matter:

- **One `world.readGuard()` for the whole tile pass** (`tile()` does not lock).
  The guard is released before `droppedItems()`/`npcs()`, which take their own
  shared locks — no nesting.
- **Counts are per (id, layer)**, because the same id can legitimately sit on
  both a foreground and a background; a per-id map would merge two placements.
  Rows are sorted count-desc then id, so tests pin order.
- **Names are resolved once per distinct id after the guard**, copying
  `name`/`actionType`/`category` out of `ItemDatabase::find()` immediately — its
  pointers point into a mutex-guarded map.
- **Gems are identified by id alone** (`kGemItemId = 112`, the id AutoCollect
  already treats specially), so the call-out works even when the catalogue does
  not know the id.
- Drop distance is Chebyshev in tiles — the same metric the collector and the
  range ring use. `playersPresent` is passed in because players are not part of
  `World`.

**The panel** (`src/UI/Panels/GrowScanPanel.{hpp,cpp}`) caches the last scan and
rescans only when the bot/world key changed, Refresh was pressed, or the 1 s
auto-refresh is due. Filters: the toolbar's name search (both tabs), a layer
combo (Blocks), and an "Only gems" switch (Floating). Blocks is a 2-column split
(DataTable + detail pane); Floating groups stacks by item id with the nearest
stack's tile and distance — `scanWorld` returns stacks nearest-first, so the
first stack of an id is its nearest. The filtered block view is rebuilt only
when the scan generation, query, layer or sort changed. Balance rows appear only
when `hasBalance()`, never as placeholder zeros.

**Registration** (the documented seven spots plus the nav): `Page::GrowScan`
before `Count`, `{Page::GrowScan, "GrowScan", icon::ViewError, "Ctrl+9"}` in
`kPages` (`icon::ViewError` is the magnifying glass and already inside
`kRanges`), the `GrowScanPanel` forward declaration and member in
`UIManager.hpp`, the include/construction/`drawPage` case, and
**`kShortcutPages = 9`**. The startup log uses `pageCount()`, so it reads
`9 pages` with no extra edit.

Verified 2026-10-31h: Debug and Release solutions build with no new warning (the
usual set). **GameTests 204/204**, including
`WorldScan.countsBlocksDropsGemsAndLocks` (a 3x2 world with Dirt ×2, a Gravel
background, one lock, one seed and two drops: tiles/non-empty/distinct counts,
lock and seed counts, per-layer rows and order, gem id/distance/count with an
empty name on the stub catalogue, drop order nearest-first, and a null catalogue
keeping the counts with empty names). UITests 25/25, ProtocolTests 29/29,
SmokeTests 45/45; a Debug smoke run through `tools/shutdown-repro.ps1` exited 0
with `UI initialised (9 pages, …)`, 0 `imgui-error`, 0 WARN, 0 ERROR and 0
FATAL. A capture with a temporary page hook showed the GrowScan nav row and its
"no bot selected" empty state at the 720x480 minimum. **Not verified: the page
with a live world** (tables populated, auto-refresh, distances) — no account
here can log in, so the unit case and the empty-state draw are the ceiling.

====================================================================
=Finished as of 2026-10-31g (a Lucifer-style farm script now runs: status
vocabulary, walking findPath, auto_reconnect, Webhook — read before touching
`botStatusName`, `botFindPath`, or LuciferCompat's Webhook)

The owner pasted a Lucifer "dragon farm" script and asked whether it runs. The
audit found four API mismatches; three were real defects against the project's
own documentation and are fixed, and the fourth is new surface.

**`bot.status` returns the documented six words, not the BotState display
name.** `docs/scripting.md` has always shown `while bot.status ~=
BotStatus.online`, and `BotStatus` is a name→string table with `online` =
"online"; the property returned `toString(BotState)` ("created", "connected",
"in world"), so that comparison was true forever and a script's reconnect loop
spun on `bot:connect()` and never proceeded. `botStatusName` maps
Created/Disconnected/Disconnecting→`offline`,
Connecting/Authenticating/JoiningServer/Reconnecting→`connecting`,
Connected/EnteringWorld/InWorld→`online`, Banned→`suspended`, Error→`error`.
The exact state stays available as `bot:state()`.

**`bot:findPath` now walks; `bot:getPath` stays read-only.** They were the same
function, and docs called findPath an alias of getPath — so `bot:findPath(x,y)`
returned a path table, never moved the bot, and a script that hit a tile right
after the call acted from the old position. findPath now starts the shared
click-to-walk destination and **yields the script** (100 ms probes, C-function
continuation via `lua_yieldk`, the same resume protocol `sleep` uses) until the
bot arrives, the walk ends, or a distance-derived deadline passes (10 s .. ~5
min by the bot's walk pace). On a timeout it calls `stopWalk` so the next
command is not fighting a stale destination. The wait records live in a fixed
8-slot pool, not heap: a script cancelled mid-walk cannot leak — its slot is
reclaimed by the deadline. Returns `true` on arrival, `false, message` otherwise.
`bot:getPath` keeps returning the route, which is what `#bot:getPath(...) > 0`
in the same script uses.

**`bot.auto_reconnect = true` is no longer swallowed.** `botNewIndex` handled
only `auto_collect`/`collect_range` and silently stored everything else in the
side table. It now writes `BotConfig::autoReconnect` **and** pushes the flag
into the live `ConnectionSettings` (`Bot::setAutoReconnect`), because the
connection holds its own copy built by `applyConfiguration`; it saves bots.json
like the other property writes and reads back through `bot.auto_reconnect`.

**`Webhook.new(url)` exists (LuciferCompat).** A table with `username`,
`avatar_url`, `content` fields and `send()`, which posts
`{content, username?, avatar_url?}` as JSON through the engine's async HTTP
client (`HttpClient::postJson` on the task pool, the same path `http.post`
takes), so neither the script nor the frame thread blocks. Only the three
fields Discord's webhook API takes are sent; embeds/files/threads are ignored
rather than half-implemented. JSON escaping covers quotes, backslashes, control
characters and `\n\r\t`. Installed only when the global is still nil, the same
rule as every other compat alias.

Docs updated in both `docs/scripting.md` and `scripting.md`: the property list
gained `auto_reconnect`, the status vocabulary and findPath/getPath split are
documented, and the alias list no longer claims `findPath` = `getPath`.
**The script's other deviations are its own:** `getTile():canHarvest()` means
"a seed is planted" (the engine has no ripeness flag), a held-button pan is a
World-page gesture rather than an API, and the script's `warpp()` condition
(`if bot:isInWorld(world) then bot:warp(...)`) looks inverted — not touched.

Verified 2026-10-31g: Debug and Release solutions build with no new warning (the
usual set). **SmokeTests 44/44**, with
`BotApi.statusSpeaksTheDocumentedVocabularyAndReconnectIsReal`: a fresh bot
answers `status == "offline"` while `BotStatus.online == "online"`,
`bot:state() == "created"`, `auto_reconnect` reads true, a write to false lands
in `BotConfig::autoReconnect`, and `Webhook` is a table with a `new` function.
GameTests 203/203, UITests 25/25; a Debug smoke run through
`tools/shutdown-repro.ps1` exited 0 with 0 `imgui-error`, 0 WARN, 0 ERROR and 0
FATAL. **SmokeTests is 45/45** with the demo below:
`examples/lua/new-api-demo.lua` (copied to `scripts/`) is a safe tour of the new
surface — status/BotStatus, walking findPath next to read-only getPath,
auto_reconnect, Webhook — and `Examples.newApiDemoLoadsAndStopsWithoutABot` loads
it with no bound bot (its first guard returns), while
`Examples.everyShippedScriptParses` compiles it with the rest.

**The Inventory tab explains an empty bag by session state.** A live session on
2026-10-31 reached `logon accepted` on door `213.179.209.177:17124`, sent
`join_request` four times, got no world data and timed out after 30 s; the tab
then said "the bag is empty", which reads as a broken parser. The server sends
the bag after a world join, so the empty state now distinguishes: not connected →
*start the bot first*; connected but no world → *the bag arrives with a world
join, and this session has not joined one*; in a world with no items → *the
server reported no items*. The snapshot's `lastError` (e.g. "timed out waiting
for world data") is drawn under it in warning colour. Nothing about the parser
changed — that session had no `inventory:` debug line at all, which is the tell
that no inventory packet arrived.

**Superseded by the 2026-10-31i block above.** "The server sends the bag after a
world join" is wrong: three live sessions on 2026-10-31 entered worlds (one via a
real `join_request`) and received no `SendInventoryState` at all. The tab now
answers from `Bot::inventoryReceived()`, and the `inventory:` line is INFO.

**Not verified: the owner's full farm script against a live world** — the four
API blockers it hit are fixed and pinned by the case above, but the script's
world-coordinate loops need a bot in a world, i.e. a live login, and every
account here is banned. The script's own logic (`warpp`'s inverted `isInWorld`
condition, `canHarvest` meaning "planted" rather than "ripe") is untouched.

====================================================================
=Finished as of 2026-10-31f (the Database page caches its catalogue walks, and
the World map pans on a drag — read before touching `ItemPanel`'s caches or
`WorldCanvasState::allowPan`)

**The Database tab cost ~12 ms a frame, almost all of it in `categories()`.**
Measured with a temporary probe on the real catalogue (16,434 records): page,
source line, assets and the search field together took 0.18 ms; `categories()`
took ~11 ms; the whole panel 12–14 ms at a 15 ms frame gap. `categories()`
walks every record and is pure in the catalogue, so the panel now caches it
(`refreshCategories`, invalidated by `size()` + `source()`), and caches the
filtered id list too (`refreshMatches`, invalidated by query / category / flag
and a generation bumped whenever the catalogue is rebuilt). The sort still runs
per frame but on at most fifteen ids. Re-measured: **0.5–0.8 ms** per draw, with
the same page content. The search itself is unchanged (`ItemDatabase::search`
still lowercases a name per record it scans) — it now runs on a keystroke
instead of sixty times a second.

**The World map pans with a held left button; a click still walks.** The canvas
has one hidden button over the map and both gestures start with the same press,
so `WorldCanvasState::allowPan` (World page only; the bot-detail picture pins it
off beside `allowClick`) records how far the press travelled. Under
`kDragThresholdPixels` (4 px) the release publishes a click exactly as before;
past it the press becomes a pan and the release publishes nothing, so panning
can never also send the bot to wherever the drag ended. The pan itself uses
`scrolledOffset`, the same clamp the wheel uses, and the pointer turns into
`ResizeAll` while dragging. The readout now reads `click to walk   drag to pan`.
A caller with `allowPan` off keeps the old click-on-press behaviour byte for
byte.

Verified 2026-10-31f: Debug and Release solutions build with no new warning (the
usual set). A capture on the Database page with the probe in place shows the
12–14 ms → 0.5–0.8 ms drop; the probe and the temporary page hook were removed
before the final build. GameTests 203/203, UITests 25/25, SmokeTests 43/43; a
Debug smoke run through `tools/shutdown-repro.ps1` exited 0 with 0
`imgui-error`, 0 WARN, 0 ERROR and 0 FATAL. **Not verified: the drag/click split
in a real window** — the World map needs a bot in a world, i.e. a live login,
and every account here is banned; the threshold and the clamp use the already
pinned `scrolledOffset`, and the gesture needs one live click-and-drag to
confirm end to end.

====================================================================
=Finished as of 2026-10-31e (a pickup now reaches the bag, the walk packet
carries the retail y, and a closing app tells the servers — read before touching
`applyItemChangeObject`, `moveTo`'s y, `EnetSocket::close`, or the crash hook)

**A pickup reached the world list and not the bag.** The user dropped seeds for
a live bot (bot 1, `AnandaKhan`), it visibly collected them, and the Inventory
tab stayed empty. `ItemChangeObject` (0x0E) has three forms and the take form
was read inverted: **net_id is the collector and `value` is the dropped
object's uid** (gtools `proxy/state.py`, `if pkt.tank.net_id == self.me.net_id`
then the item is added). The old code removed the drop by `uid = net_id` (a
player id, so nothing matched) and never touched the inventory at all. It also
treated a stack-count change (net_id -3) as an item/position match where gtools
uses `target_net_id`. Now: -1 spawns as before, -3 updates by `target_net_id`,
and every other net_id looks the drop up by `value`, removes it, and — only when
the collector is this bot — adds `drop.count` through the new
`Bot::addInventoryItem` (stacks onto the item's slot, clamps at the game's 200).

**`ModifyItemInventory`'s add amount was a hard-coded one.** `jump_count` is the
amount *removed*; on an add `jump_count` is 0 and the amount travels in
`animation_type` (gtools: `to_add = -jump_count if jump_count != 0 else
animation_type`). Mori's `on_modify_item_inventory` adds `jump_count` on the add
branch, which is zero by construction — a bug in that reference, not the packet.
The add path now uses `animation_type`; a removal over the stack empties it
rather than going negative.

**The walk packet was 2 px off the retail client.** Every standing/walking
State packet in the 2026-10-18 capture has `vector_y = tile * 32 + 2`
(f8=(2592.00,738.00) for tile 81,23), and both reference clients walk with
`vector_y + 2.0` (Mori `core.rs::walk`, GTBot-JS `client.js::walk`). `moveTo`
sent the bare tile edge, and a move the server will not accept is
indistinguishable from a bot that stands still — the reported "movement does
not work, only pathfinding". The packet and the optimistic local position now
carry `+2`, so a following tile action reports the same pixel the server was
told. `GameUpdatePacket::playerUpdate` itself stays pixel-pure: `setDirection`
passes the player's stored position, which is already canonical, and adding
the offset in the builder would double it. **Not verified live** — see below.

**A closing app now tells the game servers.** `EnetSocket::close` used
`enet_peer_reset`, which drops the host without a DISCONNECT, so a Stop or an
app close left the bot looking online on the server until its own timeout. It
now sends `enet_peer_disconnect_now` + `enet_host_flush` first. For a *crash*,
`CrashHandler::setEmergencyShutdown` runs a hook at the top of both crash paths
(SEH filter and `std::terminate`) before the report is written; Application
installs `BotConnection::disconnectAllNow`, which walks a small registry of
connections whose reactor is running (registered in `start`, removed in `stop`)
and calls `disconnectNow` on each. The registry is taken with `try_lock` and the
hook catches everything: hanging the report to buy a disconnect would be the
wrong trade, and a second fault would cost both.

**The Inventory tab has Wear / Drop / Trash.** Wear is offered only for
clothing (`actionType == kClothing` or the Clothing category); the item's own
`clothingType` clamps into the seven local equipment slots, while the server
owns the real slot. Drop and Trash are the existing two-step verbs (dialog
opened by the request, answered by the bot), and every outcome is the wire's
own answer. The Lua surface already had `bot:trash(itemId)` (with
`bot:fastTrash(itemId, count)` accepting and ignoring the count) and
`bot:wear(itemId[, slot])`, so it was left alone, as asked.

**CoreTests had never compiled.** The Windows crash test added on 2026-10-30c
used `CreateProcessA`/`CloseHandle`/`SetEnvironmentVariableA` without including
`<windows.h>`, and its tail asserted that `install()` composes the report path —
which is true of the POSIX handler only; the Windows path is composed as the
report is written. Both are fixed, and the child now also installs an emergency
hook that writes a marker file, which the parent asserts exists: that is the
only way to prove the hook runs from the crash path.

Verified 2026-10-31e: Debug and Release solutions build with no new warning (the
usual `C4100`/`C4244`/`C4005`/`LNK4006`/enet set). **GameTests 203/203**, with
`Bot.aPickupReachesTheInventoryAndLeavesTheGround` (a drop uid 77 collected by
the local net id lands in the bag with its count and leaves the world; another
player's pickup removes the drop and adds nothing) and
`Bot.modifyItemInventoryUsesAnimationTypeForTheAddedAmount` (add 5, remove 2 →
3, removing past the stack empties it). **CoreTests 41/41** through a throwaway
clone of `vs\ProtocolTests.vcxproj` (deleted afterwards), including
`CrashHandler.writesReportWithStackTraceAndMinidump` with the emergency-marker
assertion. UITests 25/25, ProtocolTests 29/29, SmokeTests 43/43; a Debug smoke
run through `tools/shutdown-repro.ps1` exited 0 with 0 `imgui-error`, 0 WARN,
0 ERROR and 0 FATAL. **Not verified: the walk fix and the crash disconnect
against a real server** — the first needs one live Start then a few tiles of
walking to see the bot move; the second needs a deliberate crash while a bot is
online. The live log that produced the report (`zephyr.log`, bot 1 in
`GM1ALIAKB`) shows 60-byte State packets being sent continuously for minutes,
which is what a rejected walk looks like from this side.

====================================================================
=Finished as of 2026-10-31d (uptime on hover, the Log row action lands on the
bot's own World log, the pump debug lines are gone, a Database click copies the
item id, and the Executor is reworked)

**Hovering a bot tells you how long it has been online.** The Bots table's name
cell tooltip is now always present — `<name> · online for 1h 2m 3s` while the
bot is online, just the name otherwise — and the bot-detail header band shows
`online for 1h 2m 3s` while the cursor is over it. The format is
`UIWidgets::formatClock` (always `Xh Ym Zs`), not `formatDuration`: a hover that
answers "how long" should not answer "3.2m". The online check is
`zephyr::bot::isOnline(snapshot.state)`; `uptimeMs` is the session clock.

**The "Log" row action opens Bot detail → Logs → World.** It used to set
`openConsoleForBot`, i.e. jump to the global Console filtered to the bot; the
fleet-wide Console is still reachable from FleetPanel's action. The new pair is
`PanelContext::openBotLogsFor` / `openBotLogsTab`, consumed by
`UIManager::renderFrame` after `drawPage`: it selects the bot, sets
`botsSection = 1`, keeps the page on Bots and calls
`BotDetailPanel::focusLogs(tab)`, which sets `tab_ = 6` and the sub-tab
(0 All, 1 World, 2 System, 3 Packets). A panel may not move the page or the
section itself, which is why the request travels through the context.

**The `pump #N state=N` debug line is gone.** `BotConnection::pumpOnce` logged
every 200th pump at Debug; it was the temporary instrumentation from the
world-entry investigation and is deleted with its `pumpCount_` member. Nothing
else used it.

**A Database click copies the item id.** Clicking an item name selects it *and*
puts the id on the clipboard (`ImGui::SetClipboardText`), with a toast —
`notify("Dirt (id 2) copied", Success)` — and a tooltip that says what the click
does (`Dirt · click to copy id 2`). The id is what a script, a preset or
bots.json needs; retyping it from the id column is where a wrong id comes from.
Verified live: the clipboard held `2` and the toast read `Dirt (id 2) copied`.

**The Executor is reworked, and its action bar was broken.** The six action
buttons were never `SameLine()`d, so only Run was drawn — the fixed-height bar
clipped the rest. The page now is:

- toolbar: the open script's name, its state badge (`running` / `error` /
  `stopped` / `loaded`) and `*unsaved`, then Files, Scan, and the bot-binding
  combo. The binding used to sit under the editor, where the editor's height
  pushed it off the page;
- one always-present info line under the toolbar: the last action's result, or
  a summary (`7 script(s), 1 running, N hot reload(s)`). It used to appear only
  with the list shown and only after something happened, moving the layout;
- the list column: its own search box, the Name/State table, and the New-script
  field + Create at the foot of the list (creation does not belong between Run
  and Delete);
- the action bar: five equal buttons (Run/Stop, Save, Delete, Error, Console)
  and a Hot reload checkbox. `actionButton` gained an explicit `width` parameter
  for this: its `buttonCount` divides the width *left* at each call, which
  shrinks after every `SameLine()`, and no count can account for a checkbox at
  the end of the row. The reload counter moved into the info line; it was a
  property row inside the clipped bar.
- The editor's redundant name/`*unsaved` line above the buffer is gone — the
  toolbar carries both — and an error line still sits above the code.

Verified 2026-10-31d: Debug and Release solutions build with no new warning (the
usual `C4100`/`C4244`/`C4005`/`LNK4006`/enet set). Captures at the 720x480
minimum (client 1120x720 at 150%): the Executor shows the toolbar, summary,
search + list + Create, and all six bottom controls; the Database click put `2`
on the clipboard and drew the toast; the Bots Log row action landed on Bot
detail with the Logs tab and the **World** sub-tab selected. GameTests 201/201,
UITests 25/25, ProtocolTests 29/29, SmokeTests 43/43; a Debug smoke run through
`tools/shutdown-repro.ps1` exited 0 with 0 `imgui-error`, 0 WARN, 0 ERROR and 0
FATAL. **Not verified: the online-duration tooltip with a bot that is actually
online** — every account on this machine is banned, so only the offline branch
(plain name) was drawn.

====================================================================
=Finished as of 2026-10-31c (the Session tab is a 2x2 card grid — read before
touching `BotDetailPanel::drawSession`)

**Five full-width cards in one column became a 2x2 grid.** The tab was Proxy,
Session, Traffic, Connection path stacked, roughly a thousand pixels tall at the
documented 720x480 minimum — a page to scroll rather than a page to scan. It is
now Session | Traffic on the first row and Proxy | Connection path on the
second, using the same two-column rule as Overview and PnB (`>= 2*280 +
spacing`, single column below that, in that reading order).

**What each card shows, and the shape decisions:**

- **Session** leads with the state and activity as chips (`badge` on
  `botStateKind`), not `state: created` rows — they are the two words a reader
  scans for. A login hold (with its reason) and the last error sit directly
  under them, before any row; then world / position / players (only when in a
  world), uptime, server, sign-in, script.
- **Traffic** is four rows: ping; packets as `N sent · N received`; bytes the
  same way; reconnects. The old layout used two rows per unit and made four rows
  of numbers where two read as a pair.
- **Proxy** keeps its form: the checkbox, host + port on one row (the port 84px
  so it takes four digits), user + password on the next, then `Apply` as an
  `actionButton` (`icon::Save`, or `icon::Refresh` while online because the
  address is fixed when the socket opens). The live-session answer is a badge —
  `live: proxied via host:port` or `live: direct` — read from the snapshot, not
  from the form above.
- **Connection path** shows the resolved link as a badge (`proxied` /
  `direct` / `proxy down` / `not connected`) plus the host, the configured
  address row, the error detail when the proxy is down, and one sentence for a
  disconnected bot. It still resolves through `resolveProxyStatus`, never from
  the config: a dead proxy is a fault to show, not a bot that is quietly
  "direct".

Verified 2026-10-31c: Debug and Release solutions build with no new warning (the
usual `C4100`/`C4244`/`C4005`/`LNK4006`/enet set). A capture at the 720x480
minimum (client 1120x720 at 150%) with one saved bot shows the four cards in
two rows with the whole tab inside the window, the `created`/`idle` chips, the
`not connected` path badge and the proxy form on two rows. UITests 25/25; a
Debug smoke run through `tools/shutdown-repro.ps1` exited 0 with 0
`imgui-error`, 0 WARN, 0 ERROR and 0 FATAL. **Not verified: an online bot's
cards** — the live badges (`live: proxied via …`, `proxy down` with its detail)
need a real session, and every account on this machine is banned.

====================================================================
=Finished as of 2026-10-31b (place and break is a real task now — read before
touching `PlaceBreakTask`, `placeBreakItem`, or the Place-and-break card)

**The 3x3 grid was a stored setting nothing consumed.** `BotConfig::
placeBreakMask` had existed since the grid landed, and the old note in this file
said so plainly ("The grid is still a stored setting only: no task consumes
`placeBreakMask`"). It has a consumer now: `Bot/Automation/PlaceBreakTask`.

**What runs.** `PlaceBreakTask(blockItem, mask)` puts the chosen block on every
selected empty tile of the 3x3 square and punches it back out, one paced action
per tick, forever. The mask is the same `row * 3 + col` bits the grid writes,
so **the three tiles above the bot are mask 0b111** (`cellsForMask` maps bit 0
to (-1,-1), bit 1 to (0,-1), bit 2 to (1,-1)). Every action goes through
`Bot::place` / `Bot::punch`, so the Tile pacer, the reach check and the two
packet tile action are the shared ones. All nine cells are Chebyshev-adjacent
to the bot, so neither verb ever walks: the bot stays on its tile, which is what
keeps the grid's offsets meaningful between ticks.

**The block id is the user's, from the bag.** `BotConfig::placeBreakItem`
(`place_break_item` in bots.json) stores it; the card lists the foreground
blocks the bot is carrying ("Dirt #2") and clicking one writes the config and
saves. A typed id would let a user choose something the bot cannot place, so
the picker is the only door. The preset `place-break` refuses before a queue
slot is spent when the id or the mask is missing (the same shape auto-fish
uses), and `start()` checks both again plus that the id is a foreground block
in the catalogue.

**Three rules keep it safe to leave running, all in `actionFor`/`update`:**

- Empty tile + block in the bag → place. Empty tile + empty bag → nothing
  (it waits for a punch to return one).
- A tile holding *our* block → punch. A tile holding anything else (another
  block, a lock, a door) is never touched.
- A punch budget of `max(4, tileHealth)` is captured per cell on the first
  punch and reset whenever the tile's foreground changes. A block the server
  will not break is skipped after the budget instead of being hammered once per
  pass forever.
- A placement is not repeated until the server echoes the tile back or **1.5 s**
  passes; without that window the loop would place twice on one tile before the
  type 3 echo arrived. Three unconfirmed placements retire the cell until its
  tile changes, which is what the bot's own (centre) tile and a protected tile
  end up doing — the card says so under the grid.
- The task completes when every selected cell holds something that is not ours,
  or when the bag has no block and none of ours is breakable.

**Measured, and not measured.** The card shows the top row lit after seeding
`place_break_mask = 7`, "3 tiles selected", and a dimmed Start with "the bot has
none of that block in the bag" on a logged-out profile. The window is the
720x480 minimum (client 1120x720 at 150%). **Not verified: an actual place and
break against the server** — that needs a live account and every one here is
banned, so the loop's decision is the ceiling the tests can prove.

Verified 2026-10-31b: Debug and Release solutions build with no new warning (the
`C4100` in `AutomationManager.hpp:43`, the `C4244` at `Bot.cpp:3111`
(world-retry, line-shifted), the `C4005` `APIENTRY`, `LNK4006` and the enet
`C4701/C4703` are older). **GameTests 201/201**, including four new cases:
`PlaceBreak.theTopRowIsTheThreeTilesAboveTheBot` (mask 0b111 → three cells at
dy = -1; centre bit → (0,0); a full mask → nine cells in row-major order; bits
above the ninth ignored), `PlaceBreak.
onlyEmptyCellsArePlacedAndOnlyOurBlockIsPunched` (place/punch/skip for every
foreground case), `PlaceBreak.startRefusesWhatItCannotActOn` (no id, no mask,
unknown id, a non-block seed, and a real block stopping at the missing world),
and `PlaceBreak.theLoopAimsAtTheSelectedRowInOrder` (with no socket the loop's
decision is what is observable: (4,4), (5,4), (6,4) placed in order when empty,
and punched in the same order when those tiles already hold Dirt — `attempts()`
and `lastAction()`, added for exactly this). `PresetLibrary.
placeBreakNeedsABlockAndATile` pins the preset's refusal and its configured
build. **UITests 25/25, ProtocolTests 29/29, SmokeTests 43/43**; a Debug smoke
run through `tools/shutdown-repro.ps1` exited 0 with 0 `imgui-error`, 0 WARN,
0 ERROR and 0 FATAL.

====================================================================
=Finished as of 2026-10-31 (the Automation tab is a card grid, and a delay
slider reads seconds once it is a second — read before touching `delaySlider`,
`formatDelay`, `mutedText`'s wrap flag, or `BotDetailPanel::drawPnB`)

**A delay slider switches unit at one second.** `UIWidgets::delaySlider` draws
the label in a shared left column and the track filling the rest, then paints
the value itself: "750 ms" below 1000, "1 s"/"1.5 s"/"30 s" from 1000 up. The
value is painted rather than handed to `SliderInt`'s format argument because
that argument is printf-shaped and names one unit, and the whole point is that
the unit changes mid-drag. `formatDelay` is the rule (`ms % 1000 == 0` ->
`"%llu s"`, else `"%.1f s"`) and is deliberately not `formatDuration`, which
would turn 60000 ms into "1m 0s" — that shape is for elapsed time, not for a
control's own value. Every millisecond slider uses it: the six on Action pacing
and the chat spammer's interval. The pacing card also puts `last delay` through
`formatDelay` and shows allowed / refused / last delay as one muted line
instead of three property rows.

**The Automation tab is a card grid.** PnB is `Place and break` + `PnB Settings`
side by side (two columns at `>= 2*280 + spacing`, the same rule the Overview
grid uses), then Action pacing full width, then `Automation` and `Fleet
automation` side by side. `Cancel all` moved inside the Automation card, which
is now the one place that answers "what is running, and how do I stop it".
AutoPlant is one card (it was a bare section header over a floating table), and
AutoFishing and Chat got the same title icons and `actionButton` Start/Stop. The
card titles use `icon::label`, so a capture of one tab is comparable to another.
Long sentences inside half-width cards pass `mutedText(..., true)`; an unwrapped
line is clipped at the card's border mid-word.

**The chat spammer renders a preview in the game's own colours.** Under the
message field the card paints every line through `growtopiaText` — the same
renderer the Logs views use — so `` `1 `` red, `` `2 `` green and a doubled
backtick are visible before a bot says them in-world; the field itself
necessarily holds the markup. The box is a bordered child on `surfaceOverlay`,
at most six rows tall and scrolling beyond that, with "nothing to preview yet"
when the field is empty. The message field now fills the card: an
`InputTextMultiline` given width 0 keeps ImGui's ~200 px default, which left the
input narrower than its own preview.

**Two harness facts from capturing this, both of which cost time.** A *posted*
click on a Bots table row can be swallowed while a hover tooltip is about to
open — clicks on the nav rail were reliable in the same run, so reaching the
detail page by posted input is flaky, not impossible; verify layout through a
temporary Debug-only env hook (added, used, removed) or a real click. And
`CopyFromScreen` grabs whatever is on the desktop at the client's pixels, so a
capture script must pin the window with `SetWindowPos(HWND_TOPMOST)` or it
saves another application's window — which happened once here.

Also repaired on the way: `BotsPanel.cpp` carried a duplicated, corrupted tail
after its closing namespace (a bad edit from the previous session's toolbar
rework — the file did not compile), and the rework's now-unused `narrowToolbar`
local.

Verified 2026-10-31: Debug and Release solutions build with no new warning (the
`C4100` in `AutomationManager.hpp:43`, the two `C4244` in `xutility` from
`decodeScriptResult`, the `C4005` `APIENTRY`, the `LNK4006` duplicates and the
enet `C4701/C4703` are older). **UITests 25/25** with the new
`DelayReadout.switchesToSecondsAtOneThousandMilliseconds` (0/750/999 ms,
1000 -> "1 s", 1500 -> "1.5 s", 30000 -> "30 s", 60000 -> "60 s", 20345 ->
"20.3 s"). A Debug smoke run through `tools/shutdown-repro.ps1` against a
throwaway `ZEPHYR_HOME` exited 0 with 0 `imgui-error`, 0 WARN, 0 ERROR and 0
FATAL. Screenshots of all four sub-tabs at the 720x480 minimum (client
1120x720 at 150%) show the two-column PnB row, the wrapped card sentences,
"3 s" on Warp, the dimmed Jitter slider, and "60 s" on the chat interval. The
chat preview was captured with seeded lines — `` `2Hello `0world ``,
`` `1red `3yellow `9blue `` and a doubled backtick — and paints green "Hello"
with a white "world", red/yellow/blue words, and the backticks literally. The
engine suites were not re-run: no engine source changed.

====================================================================
=Finished as of 2026-10-30i (a browser token is the desktop client, and
claiming Android got a fresh account AUTO-BANNED — read before touching
`greetingPlatformId`, `doorIdentity`, or the greeting's `mobile` flag)

**A fresh Google account was banned one second after spawn, and the tutorial
never ran.** Live log 2026-10-30 20:00:35..20:01:01 (`SilentOtter38`, user
232364820, created through the in-app Google flow): logon accepted after one
hop, the server flagged the session as FTUE, `SEND_MAP_DATA` for the account's
own tutorial world arrived, the spawn arrived — and at 20:01:01 the console
said "You've been BANNED from Growtopia for 60 days" / "AUTO-BANNED BY
SYSTEM". Between spawn and ban the bot sent **nothing** (no `auto tutorial
queued` line, no `TILE_CHANGE_REQ`): the ban is not gameplay, not the Auto
Tutorial, and nothing in the client can see the server's reason. Three
candidate causes were examined; one was ours and is fixed.

**Defect: the browser token presented itself as the Android client.** The
2026-10-27b rule "every non-`Credentials` kind is mobile" was derived from six
*provider* (save.dat) refusals and then applied to **every** token session. So a
Google sign-in from this desktop app sent `platformID|3,1,1` +
`deviceVersion|29` in the greeting (the mobile branch of
`buildLoginGreeting` adds `game_version`/`deviceVersion`), claimed `3,1,1` on
the game socket and at the door — while the retail 5.61 client with the same
kind of fresh Google account (GrowTrace capture 2026-10-30 18:18,
`captures/logs.txt` §2/§4) sends **`platformID|0,1,1`, `deviceVersion|0`**, and
the four-line greeting (`protocol|ltoken|platformID|adc`, no build fields).
A desktop session claiming the Android client, from a Windows network stack,
is the client-side lie a fresh-account ban can act on within a second. What it
is now:

- `BotCredentials::greetingPlatformId(mobile, web)` replaces `platformId`:
  a **provider** record is mobile (`3,1,1`, or its own `platform` when the
  record names one); a **browser ltoken** is the desktop client
  (`webPlatformIds` = `0,1,1`); a password session keeps the historical `2`.
- `doorIdentity` keeps only `ProviderToken` on the mobile pair (`3,1,1`/`29`);
  `Ltoken` and `Credentials` send the desktop pair (`redirectPlatformIds` =
  `0,1,1`, deviceVersion `0`) — exactly what the captured client sent at the
  door.
- The greeting's `mobile` flag is `credentials.isProvider()`; it used to be
  `kind != Credentials`, which put `game_version`/`deviceVersion` into every
  browser-token greeting.

**Causes the client cannot control, recorded so the next ban report is read
correctly.** (1) The bot had `proxy_host: ""` and logged in from this machine's
IP, where eight accounts were already auto-banned on 2026-10-22 — a fresh
account from a flagged address is the largest remaining risk, and it is the
user's call to give it a proxy. (2) `checktoken` refresh timed out
(`TLS_HANDSHAKE_FAILED`, 19 s), so the login fell back to the bare token. That
fallback is by design and the identity was **not** re-minted: the bot's
`clientRid`/`clientMac`/`clientWk` are handed to the authenticator before the
token branch (`BotConnection::connect` line ~271), so the session kept the same
device. Do not "fix" that path because of this ban.

**Two captured-vs-sent differences were left alone on purpose**: the capture's
login body carries `cbits|0` (Zephyr sends `webCbits` 1024 on checktoken and
`redirectCbits` on the door) and an `aat|2>` field Zephyr never sends. Two
captures disagree on `cbits` (the 2026-10-30e capture recorded 1024), and
neither field is evidenced as a gate — changing either on one capture would be
guessing with a live account.

**A two-host server_data failure now names itself** (same day, follow-on
request). `fetchServerDataWithFallback` already tried growtopia1 and then
growtopia2 — that is the documented per-host-and-exit-IP edge block — but a
double failure returned only the *alternate's* raw error, so a blocked exit
read as a generic "server_data could not be reached". It now keeps both
attempts and composes one sentence through the pure
`GrowtopiaAuthenticator::serverDataFailureReport(primary, alternate, proxy)`:
both host names with their own reasons, and — **only when the handshake ran
through a proxy** — the explicit verdict that both hosts refused the proxy's
exit IP, i.e. a shadowbanned exit, with its address (also carried as the
`proxy` context). A direct session's double failure deliberately gets no
shadowban wording: that is this machine's route, not an exit IP. Note this is
not "fall back only now" — the fallback predates it; what is new is that the
verdict is honest about *which* layer failed. Measured on the owner's proxy
`104.207.42.209:1081`: growtopia1 timeout (20 s, 0 bytes) while growtopia2
answered 200 with a complete body, and its SOCKS5 UDP ASSOCIATE was granted —
a working exit whose primary host is blackholed, exactly the case the fallback
exists for.

**The login door's redirect identity was wrong for the door** (same day,
`wanstonks` 20:56). The log shows hop 0 accepted, a redirect to
`213.179.209.176:17050`, the second ServerHello answered — then the door sent
nothing for eight seconds (`packets=3`, `functions=OnSendToServer`) and the
login died as "never accepted the login". The captured door login
(`captures/logs.txt` §4) carries `cbits|0` and `GDPR|1`; the code sent
`redirectCbits` **1024** and `redirectGdpr` **3**. The 2026-10-30e block had
taken GDPR 3 from the *world-entry* redirect (`lmode|3`) and applied it to the
login-door packet, where the capture says 1 — and 1024 is the checktoken
body's value, not the redirect's. Now `redirectCbits` is 0, `redirectGdpr` is
1 for the login door, and `redirectWorldEntryGdpr` (3) is sent only when
`redirect.lmode == 3`. This is the first live password login on protocol 227,
and it is the only login path that has not been observed accepted since the
227 rewrite; the identity pins moved with it
(`ClientIdentity.theTwoLoginPacketsDifferWhereTheyShouldAndAgreeWhereTheyShould`
now asserts cbits 0, GDPR 1 and world-entry 3).

**server_data remembers which host answered last** (process-wide). A proxy
whose exit cannot reach growtopia1 (measured on the owner's proxy: primary
timed out at 20 s with 0 bytes while the alternate answered 200) would pay
that timeout before every single login. The first login still probes both;
after a success the working host is tried first and the other stays the
fallback, and a failed preferred host flips the preference back. The
two-host failure report from earlier is unchanged.

**The Debug deploy target tolerates a running app.** `Zephyrlette\DEBUG\
Zephyr.exe` being open locks the destination file; the copy now retries 3× and
then warns (`ContinueOnError`) instead of failing the build — the link already
succeeded, and the deployed copy refreshes on the next build once the app is
closed. Do not "fix" this by making the build depend on the copy.

**Whether a session is proxied is now stated, not inferred** (user request,
same day). `BotConnection::connect` logs `connecting direct: no proxy on this
session` whenever `settings_.useSocks5` is false; the proxied case already
logged `routed through <proxy>:<port> via the local relay on <local>`. The bot
detail page's Session → Proxy card appends the live routing under Apply —
`live session: proxied via host:port`, `live session: direct from this
machine`, or `not connected: the line above is what the next start will use` —
read from the snapshot's live `socks5`/`activeProxy`, not from the form: the
form is what the *next* connect will use, and mixing the two is exactly the
confusion this fixes. The Switch page's Proxy column keeps showing the
fail-closed view via `resolveProxyStatus`. Do not re-derive routing from
`BotConfig` in a draw path.

**The proxy Test now proves UDP carries a datagram** (same day,
`osuwardika@gmial.com` 21:25). That login ran through the proxy (the relay
line was present) and the game server answered with `packets=0 bytes=0`: the
UDP association was granted, HTTPS worked, and not one ENet datagram came
back. Controlled tests settled it: through the proxy, DNS (8.8.8.8:53) and
NTP (162.159.200.1:123) round-trip normally, while a STUN binding request to
74.125.250.129:19302 gets nothing — and the same request answers directly from
this machine. This proxy forwards UDP only for DNS/NTP-style ports and drops
the game port silently. `probeProxyUdp` no longer settles for "association
granted": it starts a real relay against that STUN target, sends a 20-byte
binding request to the relay's loopback endpoint (exactly what ENet does) and
requires a reply within 2.5 s. No reply → the new
`ProxyCapability::UdpFiltered` ("granted a UDP association but a datagram to a
high port did not round-trip -- this proxy relays only DNS/NTP-style UDP, so
the game session cannot use it"), which `ProxyHealth::checkOne` maps to
`tcp=1 udp=0` like a refusal — the Test press now says this before a login
burns a session. Verified with a throwaway `cl` harness linked against
`ZephyrEngine.lib`: the owner's proxy reports `UDP filtered to DNS/NTP`.
The STUN anycast IP is a probe target, not protocol data; if it ever moves,
every proxy will read filtered, so the detail text hedges ("only DNS/NTP-style
UDP" is a conclusion, "the probe endpoint is unreachable" is the alternative).

**The same log's 29 s web step is the host preference learning.** The
process-wide hint starts at growtopia1, which this exit cannot reach: the first
login paid its 20 s timeout before growtopia2 answered; later logins go
straight to growtopia2. `checktoken` also failed ("the token refresh reply
could not be read") and the bare-token fallback carried the login — through
this proxy that is expected of a filtered exit and is not a separate defect.

**The bot detail page's Connect froze the window** (user report, same day).
`BotDetailPanel` called `bots->start(id)` **synchronously on the UI thread**, so
the entire login — web handshake, login-gate wait (up to a minute on a soft
block) and ENet — ran inside one frame and Windows marked the window "Not
Responding" until it finished. The Bots page never had this because its Start
goes through `startBotAsync`. Connect now queues
`zephyr::ui::startBotAsync(*context.app, bot.id())`, is disabled while
`botIsBusy(snapshot.state)` (the same rule as the Bots table) and reports
"login queued"; Disconnect stays synchronous on purpose — it closes a socket
and joins an idle reactor, exactly like the Bots page's Stop. **Do not call
`bots->start`/`reconnect` from a draw path**; if another panel grows a Connect
button it uses the same helper.

**A Stop during a web step used to be undone by the next Start, and two
logins ran at once** (live log 2026-10-30 22:14, `osuwardika@gmail.com`). The
user pressed Disconnect 18 s into a login; the worker was inside the
`server_data`/checktoken step, so it kept running. Two seconds later Start
called `clearStopRequest()` — the flag the old worker was polling — and that
attempt completed its login too. The second login drew
`msg|ALREADY ON?! ... kicking it off`, the first session was kicked, and its
reactor teardown closed the **shared** `BotConnection` socket the second
session was using, so the newer one died too and its `join_request` came back
`BOT_DISCONNECTED: no open socket`. `Bot::start` now takes a
`loginInFlight_` latch (RAII-cleared on every exit) and refuses a second Start
with `ALREADY_RUNNING` — "a login attempt is still finishing; try again in a
moment" — *before* it resets any session flag; a stop therefore stays seen by
the running attempt, which aborts at its next checkpoint (there is one right
after the ENet connect, before the login packet). `UIAsync::isUserStop` now
counts `ALREADY_RUNNING` as a non-fault, so a reflected double click is not an
ERROR line. This is not the token: the same log shows the first refresh failing
with "the token refresh reply could not be read" (a 20 s read timeout) and the
stored token being used **by design**, while the second attempt refreshed and
stored the new ltoken.

**The Automation tab is PnB / AutoPlant / AutoFishing / Chat** (owner request,
2026-10-30). The first sub-tab was renamed **PnB** and its layout reordered:
the **Place and break position** 3x3 grid is now the first card (it used to be
drawn by `drawAutomation` *below* three other cards), then **PnB Settings**
(the former AutoFarm Settings: Enabled, AutoCollect + its radius ring, the two
ignore filters), then Cancel all, Automation stats, Fleet automation and Action
pacing. The **Presets** toolbar and the **World rotation** card were removed
from the tab on request — `rotation_worlds` and `preset` builds still exist in
the engine (`PresetLibrary`, `setRotationWorlds`), they simply have no control
here any more. The **chat spammer** is its own **Chat** sub-tab
(`drawChatSpam`), out of the farm tab where it sat under the pacing sliders.
`rotationBotId_`/`rotationWorlds_` are gone from the panel. **The grid is still
a stored setting only**: no task consumes `placeBreakMask` (see the 2026-10-19
block), so do not describe it as a running behaviour.

**Verified 2026-10-30i:** Debug `ZephyrEngine`, `GameTests`, `ZephyrUI` and
`Zephyr` build with no new warning (the pre-existing `C4100`s, the
`C4244` at `Bot.cpp:3085` and GameTests' `C4834`s stand); the Debug build was
also deployed to `Zephyrlette\DEBUG` by the new `DeployDebugToZephyrlette`
target. **GameTests 196/196**, with the identity cases reworked:
`ClientIdentity.aBrowserTokenPresentsTheDesktopClientAndAProviderTheMobileOne`
(password `2`, browser `0,1,1`, provider `3,1,1`, record platform wins),
`ClientIdentity.theDoorHearsTheSameClientTheGreetingPresented` (browser door
`0,1,1`/`0` agreeing with its greeting; provider door `3,1,1`/`29`; password
unchanged),
`ClientIdentity.theTwoLoginPacketsDifferWhereTheyShouldAndAgreeWhereTheyShould`
(cbits 0, login-door GDPR 1, world-entry GDPR 3) and
`GrowtopiaLogin.serverDataFailureNamesBothHostsAndFlagsAShadowbannedProxy`
(both host names and reasons in the report; the shadowban verdict only with a
proxy). A Debug smoke run exited 0 with 0 `imgui-error`/ERROR/FATAL.
**Not verified: a live login with the corrected identity** — the account that
proved the defect is banned, and every other account here is banned too; the
next fresh Google account (ideally behind a proxy) is the test. If it still
bans within seconds, the remaining hypotheses are IP reputation and the
`cbits`/`aat` differences above, in that order. **Not verified either: the
corrected door packet** — the next password/token login that reaches a door is
what proves `cbits|0` + `GDPR|1`; the previous door behaviour (silence for 8 s)
is also consistent with a stalled host, so a single success or a second silent
failure both matter.

====================================================================
=Finished as of 2026-10-30h (a first launch on a clean machine writes a
curated config beside the exe, and config files only ever hold what
differs from the compiled defaults — read before touching
`Config::serialize`, `Config::loadFromString`, `freshInstallConfigText`,
`AppContext::configPath`, or `defaults_`/`pinnedPaths_`)

**The config file used to be a full dump of the schema.** `Config` initialises
`root_` from the complete 14-section default tree and `serialize()` dumped all
of it, so the first save wrote ~70 keys, most of them at their default values —
a file full of "settings" nobody should touch (`version`, the Discord identity,
internal timeouts, cosmetic switches). Owner request 2026-10-30h: only real
knobs belong in the file; presence and the version are hardcoded.

**Saves are now a diff against the compiled schema.** `defaults_` captures the
default tree once at construction, and `serialize()` returns
`diffConfig(root_, defaults_, pinnedPaths_, "")`: everything that differs from
the defaults, plus the leaves the loaded file named, plus any key the defaults
do not know at all (a section written by a newer build survives a save
wholesale rather than being dropped). `version`, the whole `discord` section
(presence is always on via `Core/DiscordConstants.hpp`), untouched sections and
every unchanged default never reach disk. An unchanged object contributes
nothing — the first cut returned `{}` for it, which printed `"discord": {}`
for every untouched section (pinned by the test).

**Lines the user left at their default value stay in the file (pins).**
`loadFromString` records every leaf path of the parsed document into
`pinnedPaths_` *before* merging over defaults, and the diff re-emits a pinned
leaf even while it equals the default. That is what keeps the first-run
template discoverable instead of vanishing on the first save; deleting a line
from the file means "use the default" again. Overrides applied by
`applyOverrides`/`set()` are not pinned, so a value the user never wrote into
the file disappears once it is set back to the default.

**A fresh machine writes the curated template beside the exe.**
`AppContext::configPath()` resolves: beside-exe `config.json` (when it exists)
→ profile `config/zephyr.json` (when it exists) → **write
`freshInstallConfigText()` beside the exe and use it** (when neither exists and
the exe directory is writable; otherwise fall back to the profile path with the
same defaults in memory). So the first launch on a clean VPS keeps the shipped
folder self-contained (exe + items.dat + scripts/ + config.json) instead of
hiding the config under AppData, while any machine with an existing profile
behaves exactly as before. The template lists only the knobs a user has reason
to touch — `general.language/theme`, `appearance.accent/ui_scale`,
`bots.tick_rate_ms/max_bots/auto_start/reconnect delays/default_world/
pathfinding_max_nodes`, `proxy.health_interval_seconds/failover`,
`network.connect/read timeouts`, `assets.game_asset_root/auto_detect`,
`logging.level` — each at its default value, with a header saying that
everything else is a compiled-in default. Per-bot pacing ms remains per bot in
bots.json, not a config key.

**Verified 2026-10-30h:** Debug `ZephyrEngine`, `GameTests`, `ZephyrUI` and
`Zephyr` build with no new warning (the `C4244` now reported at `Bot.cpp:3085`
is the pre-existing world-retry one, line-shifted by the tutorial work).
**GameTests 195/195**, including `Config.savesOnlyWhatDiffersFromTheDefaults`
(changed values written, `"version"`/`"discord"`/`"appearance"`/`"license"`
absent, round trip restores defaults), `Config.keepsTheLinesTheUserLeftInTheFile`
(pin rule), `Config.preservesSectionsTheDefaultsDoNotKnow` and
`Config.theFreshInstallTemplateIsSmallAndParses` (template has the knobs, none
of the hardcoded keys, and loads into a fresh Config). A Debug smoke run
against a throwaway `ZEPHYR_HOME` with **no** config anywhere: the run wrote
the curated config beside the exe in the build dir, the log read
`configuration: ...\build-vs\x64\Debug\config.json`, exit 0 with 0
`imgui-error`/ERROR/FATAL — and the created file was deleted afterwards so
Debug runs on this machine keep using the real profile (a stray beside-exe
config shadows the profile on every later run). **Not verified:** Release
launch on a genuinely clean VPS (needs elevation + a license), and the
unwritable-exe-dir fallback (code path only).

====================================================================
=Finished as of 2026-10-30g (a fresh account can now play its tutorial
itself — read before touching `TutorialTask`, the FTUE handlers in
`Bot::applyCallFunction`, or the Preferences card's Auto Tutorial switch)

**A fresh account is put in a tutorial world by the server, not by a join.**
GrowTrace MITM of a real retail client (5.61, protocol 227) signing in with a
fresh Google account that had no Growtopia account behind it (2026-10-30,
`captures/trace-20261030-181823.log`): `action|enter_game` alone is answered
with `FTUESetBeginingState`, a `ShowStartFTUEPopup` "Welcome to Growtopia!"
from Crazy Jim, and `SendMapData` for a tutorial world **named after the
account** (uppercased). The client never sent a `join_request` in the entire
session. The server also grants, unprompted, **My First World Lock (item 9640)
×1 and Cave Background Seed (15) ×2** via `MODIFY_INVENTORY jc=1`. At the end
it offers `OnRequestWorldSelectMenu` + "Where would you like to go?" — the
normal menu. Packet-level evidence, item ids and the two open questions are in
**`docs/tutorial-capture.md`**; the raw trace holds live credentials and stays
local. `Tools/redact-trace.mjs` (new, in GrowTrace) writes a safe timeline: it
masks credential values and drops every `HEX` line, because a hex dump reprints
the whole frame and no regex can redact inside one.

**The feature is `Bot/Automation/TutorialTask`, behind a per-bot switch.**
`BotConfig::autoTutorial` (`auto_tutorial` in bots.json, default off) is the
switch on the bot detail page's Overview → Preferences card. It is a setting;
whether the task runs is session state. `Bot::tick` enqueues the task (once,
`maxAttempts` 1, `restartable()` false) when the config says on, the server has
flagged the session, and the tutorial world is loaded; the flag flips off in
`kOnRequestWorldSelectMenu`, which is both the tutorial's ending and the normal
login menu. After the tutorial the bot waits at the menu like any other client
(the 2026-10-30 rule: only a world the user asked for is answered — warp it).

**Progress is gated on the server's console lines, not on local assumptions.**
The server announces every task with `Congratulations, You have completed the
task: `o<Title>``.` `TutorialTask::completionTitleFrom` parses the title out of
that (colour codes and the trailing period stripped) and also folds
`You have completed <name> questline!` into `<name> questline`. The task's 15
stages are the server's titles in the server's order (Lock the World, Punch
Dirt Trees, Collect Dirt Block, Build Dirt Blocks, Punch Dirt Blocks, Collect
Dirt Seeds, Plant Dirt Seeds, Dig Down and Break Rock Blocks, Break Rocks to
Collect Rock Seeds, Open Seed Diary, Break Cave Background to Collect Cave
Background Seeds, Splice Rock and Cave Background Seeds, Dig Down and Break
Lava Blocks, Discover 5 items!, Set your World Lock as a Home). A stage is done
when its title was seen; an untouched/duplicated session skips titles already
seen; a stage that sees no line for **300 s** advances with a log line rather
than failing the task, because a deep dig is legitimately minutes of paced
punches and the seen-set keeps a late line harmless. One action per tick, every
packet through the existing pacer gates (`punch`/`place` pre-walk, `wrench`
pre-walks, collect rides the Tile clock, `sendTutorialVerb` gates on Tile).

**Five wire facts worth keeping, each captured:**

- **A wrench click on a tile is `TILE_CHANGE_REQ` with item 32** (the wrench),
  which is how the `LockEdit` dialog opens — `action|wrench \|netid\|<id>` is
  the *player* wrench and does not open a lock's dialog.
- **Seed Diary**: `action|wrench` on yourself → WrenchMenu `popup` dialog →
  `dialog_return` with `netID|<id>|` **twice** (the popup embeds it twice) and
  `buttonClicked|seed_diary_customization`, then a trailing blank line → the
  server pushes `OnDialogRequestRML "show_seed_diary_ui"` → client sends
  `action|complete_seeddiary_tutorial`. All of it `GENERIC_TEXT`.
- **Set Home**: the Set-Home questline only starts after `action|
  on_use_door_tutorial` (sent when the client respawns out of the tutorial's
  lava); then `action|respawn`, then the wrench click above, then a
  `dialog_return` for `lock_edit` with `tilex|X|`, `tiley|Y|`,
  `buttonClicked|set_as_home_world`, a blank line, then
  `checkbox_public|0`, `checkbox_disable_music|0`, `tempo|100`,
  `checkbox_disable_music_render|0`, `minimum_entry_level|1`.
- **Item ids** (verified against gtools/items.db v27): Dirt 2 / Dirt Seed 3
  (the dirt tree's foreground is 3), Lava 4 / Lava Seed 5, Rock 10 / Rock Seed
  11, Cave Background 14 (background layer) / Cave Background Seed 15, Sign 20,
  Wrench 32, My First World Lock 9640. The observed splice is *rock 10 then
  cave-seed 15 on one tile, rock seed 11 then cave-seed 15 on a second*.
- `FTUESetBeginingState` was in `kBenignFunctions` ("cosmetic push") and is now
  handled: it is the only signal that a session is a tutorial. Do not move it
  back.

**Verified 2026-10-30g:** Debug `ZephyrEngine`, `GameTests`, `ZephyrUI` and
`Zephyr` build with no new warning (the `C4100` in `AutomationManager.hpp:43`,
`GameUpdatePacket.cpp:347`, the `C4834`s in GameTests and the enet warnings are
older). **GameTests 191/191**, including the four new cases:
`Tutorial.wireFormsMatchTheCapturedFrames` (the seed-diary and lock-edit
answers byte for byte through `Bot::dialogReturnText`),
`Tutorial.readsTheServersOwnProgressLines` (task title, "Discover 5 items!",
questline line, and collected-chatter/player lines rejected),
`Tutorial.findsTheTutorialTargets` (nearest-first box search, background vs
foreground, the own lock found anywhere) and
`Bot.flagsTutorialSessionsAndRecordsTheirProgress` (FTUE flag, console title
captured once and drained, RML seed-diary flag consumed once). A Debug run
through `tools/shutdown-repro.ps1` against a throwaway `ZEPHYR_HOME` ran 192
frames and exited 0 with 0 `imgui-error`, 0 WARN, 0 ERROR and 0 FATAL. The
Auto Tutorial switch itself was not drawn: the Preferences card needs a bot
selected on the detail page, which a smoke run never reaches.
**Not verified: the feature against a live fresh account through Zephyr** —
the account from the capture is now tutored and every other account on this
machine is banned, so the capture plus the unit cases are the ceiling, the same
ceiling as every other login-path claim in this file. In particular: whether
**Set Home / the door use** is strictly required before the server allows
normal worlds (the capture did the whole chain; no mid-tutorial join was
attempted), whether `on_use_door_tutorial` is accepted without an actual lava
death (the task sends it then respawns, which is the capture's order), and the
RML seed-diary push has been seen exactly once.

====================================================================
=Finished as of 2026-10-30f (a failed token login now reaches the shared login
gate, and a redirect presents the device the handshake did — read before
touching `LoginGateTurn`, `gateFailureFor`, `applyRedirectIdentity`,
`redirectIdentityFor` or `BotConnection`'s `sessionRid_`/`sessionMac_`/`sessionWk_`)

**Two defects, both of the shape "one login tells the server two different
things".** They were found by auditing the ban-prone factors named after the
2026-10-22 fleet ban: per-login device churn, retry/login storms, and fleet
starts from one IP. The third was already closed (`BotManager::
preflightStartAll`, its three doors and `includePaused` — verified, not
changed); `bots.auto_reconnect` was left not restarting a login after socket
loss, because reviving it raises login frequency, which is the opposite of what
this pass is for.

**1. Every non-password login failure reported `None` to the shared gate, and
`None` resets it.** `LoginGateTurn` hands one `game::LoginFailure` to
`sharedLoginGate().report()` on every exit path. Only the password web branch
ever wrote that variable; the token, provider-token and ENet/refusal paths
returned from their own bodies with it still `None`, and `report(None)` clears
`transientFailures_`, `softBlockStrikes_` and `notBefore_` by design (a
completed login). So a token login that failed for any reason read as a
*success* to the gate: it neither accumulated the 8-failure / 3-strike latch
the gate exists for, nor left a password bot's streak intact — one failed
token login wiped it. That is a retry-storm shaped hole in the one component
whose whole job is preventing one.

What it is now, in `src/Bot/BotConnection.cpp`:

- `failure` starts at `Other`, so a path that forgets to classify itself costs
  a backoff slot instead of resetting the gate. Only two outcomes report
  `None`: a completed login, and a user stop (a stopped login is not a failed
  login — the 2026-10-25b rule).
- Everything else goes through `gateFailureFor(classified, refusalCooldown())`,
  now a public free function in `Bot/LoginGate.{hpp,cpp}` so the mapping is
  pinned without a socket. A classification the login page already made wins
  (`RateLimited`, `WrongCredentials`, `Exhausted`). `rate_limited` and
  `too_many_logins` become `RateLimited` (60 s and a strike — the soft-block
  treatment), `wrong_credentials` becomes `WrongCredentials` (terminal), and
  everything else — maintenance, 2FA, overload, update-required, banned, proxy,
  network, empty — becomes `Other` (3 s → 15 s transient backoff). Charging
  maintenance the soft-block wait would let three ordinary server restarts
  lock the gate; a ban and an update requirement already get their permanent
  hold in `Bot::start`, and extending `LoginFailure` for them was not needed.
- Deliberately unchanged: the gate's counters are process-wide and `reset()`
  still has no production caller, so eight shared transient failures can wedge
  logins until one succeeds. That is pre-existing and conservative (it refuses
  logins rather than retrying), and widening it into a per-account gate is a
  design change, not this fix.

**2. A bare ltoken's redirect minted a new device.** `applyRedirectIdentity`
split `token|rid|mac|wk` when the checktoken step returned the pipe form, but a
bare token (the Google/provider flow) had nothing to split, so it generated a
fresh `rid`/`mac`/`wk` at the door. One login therefore arrived at checktoken as
the bot's stored device and at the door as a different machine one hop later —
exactly the identity churn the 2026-10-22 block flagged as "the change to
test". The web handshake's own identity was available the whole time
(`GrowtopiaAuthenticator::identity()`) and was thrown away.

- `connectOnce` now captures it into `sessionRid_`/`sessionMac_`/`sessionWk_`/
  `sessionHash2_` right after the handshake, unconditionally (an authenticator
  with no identity clears the previous session's rather than inheriting it).
- `BotConnection::redirectIdentityFor(ltoken, sessionRid, sessionMac, sessionWk,
  sessionHash2)` is the pure precedence, static for the same reason
  `buildLoginGreeting` is: no suite here can open a socket. The pipe form wins
  (the server remembers what the token was issued with); a bare token reuses
  the handshake identity unchanged; only a redirect with no handshake behind it
  generates one, so the packet stays well formed. `hash` is always
  `growtopiaHash(mac + "RT")` over the *final* mac, and `hash2` echoes the
  session's value because a real client does not roll a new one mid-session.
- `applyRedirectIdentity` is now just the session fields plus that helper.

Verified 2026-10-30f: Debug `ZephyrEngine` + `Zephyr` and the Release
solution build with no new warning (the `C4100` in `AutomationManager.hpp:43`,
the `C4244` at `Bot.cpp:3013`, the `LNK4006` import duplicates and Release's
`sign-zephyr.ps1` exiting 1 without `ARVC_PFX_PASSWORD` are older).
**GameTests 187/187**, including `ClientIdentity.
aRedirectEchoesTheIdentityTheHandshakePresented` (pipe form wins, bare token
reuses the session identity, nothing generates a well-formed one, a partial
pipe form falls back as a whole rather than going out half-empty, `hash`
follows the final mac, `hash2` echoes) and `LoginGate.
aFailureIsClassifiedBeforeTheGateCountsIt` (rate-limit kinds become
`RateLimited`, wrong credentials terminal, maintenance/2FA/overload/
update/banned/proxy/network/empty stay `Other`, and `None` + a refusal never
returns `None`). **UITests 24/24** (unaffected, re-run). A Debug run through
`tools/shutdown-repro.ps1` against a throwaway `ZEPHYR_HOME` ran 195 frames
and exited 0 with 0 `imgui-error`, 0 ERROR and 0 FATAL (the 2 WARN are the
expected missing proxy password). **CoreTests was not re-run** — `LoginGate.cpp`
gained only a pure function and its `LoginGate.*` cases cover `acquire`/`report`,
which did not change. **Not verified: any of this against a live login** —
every account on this machine is banned, so the unit cases and the code path
are the ceiling, the same ceiling as every other login-path claim in this file.

====================================================================
=Finished as of 2026-10-30e (a live 5.61 capture settled the login identity:
protocol 227 and a SHA-256 KLV — read before touching `computeKlv`,
`GrowtopiaConstants`' identity defaults, or `buildLoginGreeting`)

**The retail client of 2026-10-30 presents protocol 227 at every hop, and the
KLV is four salted SHA-256 folds — not the MD5 chain this tree had pinned.** The
evidence is a GrowTrace MITM capture of a real 5.61 login (`WanStonks`) that went
all the way into a world and performed every tile action (respawn, drop, place,
seed, splice, break, put). The redacted analysis is
`Desktop/Project/GrowTrace/captures/logs.txt`; the raw trace beside it holds
unredacted `ltoken`/`token`/`UUIDToken` and must stay local or be deleted.

**Protocol 227, measured in four places, not one.** The `server_data` POST body
was `version=5.61&protocol=227&platform=0`; the dashboard fill, the ENet greeting
and the redirect all carried 227 as well. `GrowtopiaConstants::protocol` and
`redirectProtocol` are both 227 now, and `gameVersion` stays 5.61. `fhash`
(-716928004) and `valKey` are unchanged.

**The KLV scheme, reconstructed from the captured value.** The client sends
`klv` as **64 lowercase hex characters** built from exactly four salt constants
and three inputs — protocol, game version, rid. `hash` is not consumed at all
(the captured `hash` -587807298 differs from `growtopiaHash(mac+"RT")`
1158102157, and that difference changes nothing). The folds are not symmetric:

- protocol: `sha256 -> md5Upper -> sha256`
- version: `sha256 -> sha256`
- rid: `sha256 -> md5Upper -> sha256`
- last piece: `sha256(protocolSha + salt4)`
- final: `sha256(piece0 + salt1 + piece1 + salt2 + piece2 + salt3 + piece3)`

**Hex case inside the folds is load-bearing, and getting it wrong is invisible
until a live refusal.** Each fold's hex *text* is the next fold's input, and
`crypto::sha256Hex` returns **uppercase** from `Core/Encoding.cpp`'s
`kHexDigits` "0123456789ABCDEF". The captured vector only reproduces when every
SHA-256 fold output is lowercased and only the MD5 fold stays uppercase
(`md5Upper`). The first implementation used `sha256Hex` throughout and produced
`E76CE57D…` where the client sent `fb4808ef…`; a local `sha256Lower` in
`GrowtopiaLogin.cpp` fixes it. The pinned vector is
`computeKlv("5.61","227","026B4CD527BFFC5907B1BD5402C00EA0") ==
fb4808ef9672398d9842503f975a238d015e954e65efe8a3f9b099220900812c`, plus the
older golden `computeKlv("5.59","227",…) == 4ec5fb24…1da3ec`. There is no `hash`
argument any more; the three-argument form is the only one.

**The identity defaults now come from the capture**, not from a reference
client: `webFz` 23883768, `webCbits` 1024, `webPlayerAge` 25, `webGdpr` 1,
`webZf` 1575712169. The door login sent `GDPR|1`; the world-entry redirect of
the same session sent `GDPR|3`, so `redirectGdpr` is 3 while the rest of the
redirect identity matches the web pair. `platformID` is `0,1,1` on both.
**`fz` and `zf` are per-session telemetry** (the 2026-10-20 capture had fz
22086136 / zf 1796136472) and the server does not validate them; `rid`/`mac`/`wk`
are stable per device. `hash2` (1781021156) is a separate field the real client
sends and nothing here sends — do not fold it into `hash`.

**The desktop greeting is four lines and carries `adc|1`:**
`protocol|227\nltoken|<token>\nplatformID|0,1,1\nadc|1\n`. A mobile session
keeps `game_version`/`deviceVersion` before `adc`. The redirect packet keeps the
same 227 and gains `lmode|3` where the first hop said 1; the second hop omits
`doorID` (`arg4=3`, `"host||-1"`), while the first carries `doorID|0`
(`arg4=1`). All of this is what `buildLoginGreeting`/`buildRedirectPacket` now
emit, and the greeting test pins both variants byte for byte.

**The in-world codec was reconfirmed, and no code changed.** Every action the
session performed lands where §5.5e says: a punch is `TILE_CHANGE_REQ(3)` item
18 followed by `STATE(0)` flags **0xA20**; a place is **0xC20**, and the client
also emitted **0xC30** on some places, with the placed item id in `value`
(observed 2, 3 and 15); S2C `TILE_APPLY_DAMAGE(8)` arrives with value 6; a drop
is `action|drop` → `OnDialogRequest` → `dialog_return … count|N` →
`MODIFY_INVENTORY(13)` → `ITEM_CHANGE_OBJ(14)`. The `0xC30` variant is worth
knowing before "correcting" a place builder that never sends it.

Files touched: `src/Game/Net/GrowtopiaLogin.{hpp,cpp}` (constants, `sha256Lower`,
three-argument `computeKlv`, salt comments), `src/Bot/GrowtopiaAuthenticator.cpp`
and `src/Bot/BotConnection.{hpp,cpp}` (three-argument calls, 227 comments, `adc`
in the greeting), and six `tests/GameTests.cpp` sites (KLV vectors and case,
identity defaults, both greetings, override pins, `constantsMatchTheClient`).

Verified 2026-10-30e: Debug and Release solutions build with no new warning (the
old `C4100` in `AutomationManager.hpp:43`, the enet `C4701/C4703` and Release's
`sign-zephyr.ps1` exiting 1 without `ARVC_PFX_PASSWORD` are all older).
**GameTests 185/185**, including the captured-vector case that failed against
the uppercase implementation and passes only with lowercase SHA-256 folds. A
Debug run through `tools/shutdown-repro.ps1` against a throwaway `ZEPHYR_HOME`
ran 309 frames and exited 0 with 0 `imgui-error`, 0 WARN, 0 ERROR and 0 FATAL.
**Not verified: a live Zephyr login carrying 227 with the new KLV** — that
needs an unbanned account, and every account on this machine is banned; the
capture proves what the real client sends, not that Zephyr's copy of it is
accepted. The first live login is the test.

====================================================================
=Finished as of 2026-10-30d (a click now digs down through breakable blocks,
and the main map zooms — read before touching `Bot::pumpWalk`'s dig branch,
`World::isDiggable`, or `WorldCanvas::zoomedOffset`)

**The dig itself was already plumbed; two accounting defects kept it from
working, and each is invisible without the other.** `Pathfinder::findDirectional
(..., true)` admitted diggable blocked nodes at `kDigCost = 20` and `pumpWalk`
punched a non-walkable next step, but:

- **`++walkDigTries_` ran before `punch()`**, so a paced refusal
  (`BOT_ACTION_RATE_LIMITED`) spent a try it never sent — the pacer that exists
  to slow the walk down was counting as a failed punch.
- **The cap was `max(4, tileHealth(...))`, recomputed every tick.**
  `tileHealth` returns *remaining* health, which shrinks after each landed hit,
  so the cap fell faster than the tries rose and a block could be abandoned
  with health left in it.

`walkDigBudget_` is captured **once**, the first time a block is targeted
(`max(4, initial tileHealth)`), and never recomputed. The try counter is
incremented only when `punch()` returned something other than a paced refusal,
and exhausting the budget stops the walk with `BOT_PATH_INVALIDATED` — `the
block would not break` — rather than punching forever. `stopWalk()` (and the
`walkPath` destination reset) clears `walkDigX_/Y_`, `walkDigTries_` and
`walkDigBudget_`, so a new click cannot inherit a spent budget. There is **no
optimistic tile removal**: `World::applyTileDamage` clears the foreground only
when the server's damage reaches zero, and the next tick's `isWalkable` turns
true from that authoritative update, so the replan walks through the hole that
actually exists. The destination retention rule is unchanged — paced-out and
`BOT_PATH_INVALIDATED` keep `walkActive_` for the next tick, anything else
clears it, and `pumpWalk` still sends at most one action per tick.

**`World::isDiggable` accepts ordinary foreground blocks only.** It used to take
any tile with `blockHealth > 0` that was not walkable, not a lock, not parented
and not bedrock — which would have let click-walk automatically smash doors,
seeds and interactive objects. One condition was added to the existing chain:
`item->actionType == itemType::kForegroundBlock`. Dirt (id 2 in the stub
catalogue, 12/13 in the real one) qualifies, so the requested descent still
plans; a seed, door, background-only tile or a block whose action type says it
is something other than a block does not. A background tile is already refused
by `foreground == 0`.

**The map zoom is a live field, not the deleted camera.** `WorldCanvasState`
gained `float zoomFactor = 1.0f;` and `bool allowZoom = false;`. The draw keeps
the neutral scale exactly as before (`baseTile = clamp(fitTile,
minTilePixels, kMaxTilePixels)`) and applies `tile = clamp(baseTile *
zoomFactor, kMinZoomTilePixels, kMaxTilePixels)`. **`minTilePixels` is
deliberately not reapplied after zooming**: on a world that overflows the view
that would make zoom-out a no-op, which is the one case the feature exists for.
The wheel zooms only when `allowZoom` and no Shift and no `MouseWheelH` (those
still pan), bounded by `kMinZoom` 0.25 and `kMaxZoom` 8; with `allowZoom ==
false` the whole wheel behaves exactly as it did before this block.

The zoom is anchored under the cursor through **`WorldCanvas::zoomedOffset(pan,
anchor, ratio, drawn, view)`**, a pure static helper for the same reason
`scrolledOffset` is one: no suite here can open a window, so the arithmetic is
the only part that can be pinned. `candidate = ratio * pan + (1 - ratio) *
anchor`, then each axis is clamped with the existing `scrolledOffset`, so the
view cannot leave the world. The readout appends `zoom %d%%` only while the
zoom differs from 1.

The two pages pin their intent every frame, like `allowClick`: `WorldPage::
drawMap` sets `allowZoom = true` on its persistent `state_`, and `Fit` resets
`zoomFactor = 1` plus `panX = panY = 0` (tooltip: "Reset zoom and recentre the
map"); `BotDetailPanel::drawWorld` pins `allowZoom = false`, `zoomFactor = 1`,
`minTilePixels = 0` and pan 0 beside the existing `allowClick = false`, so the
detail picture is unchanged and cannot inherit a zoom from the main tab.

Verified 2026-10-30d: Debug `ZephyrEngine` + `Zephyr` and the Release solution
build with no new warning (the `C4100` in `AutomationManager.hpp:43`, the enet
`C4701/C4703` and Release's post-build `sign-zephyr.ps1` exiting 1 without
`ARVC_PFX_PASSWORD` are older). **GameTests 185/185**, including the new
`World.onlyOrdinaryForegroundBlocksAreDiggable` (dirt diggable; background, air,
seed, door, lock, parented tile, a zero-health block and bedrock not; removing
the item database refuses everything) and `Pathfinder.
digsStraightDownAndReplansAfterEveryClearedBlock` (a 1x6 shaft: no-dig plan
errors, the dig plan's first blocked node is the dirt directly below, and after
each block's authoritative `applyTileDamage` a fresh plan names the next one;
the destination is itself a diggable block and needs the dig flag like any other
route through one). **UITests 24/24**, including
`WorldCanvas.zoomingKeepsThePointUnderTheCursorStill` (exact anchor arithmetic
at ratio 1.5, a ratio-1 no-op, the clamp at both edges, a zoom-out beyond fit
collapsing to 0, and a non-positive ratio refusing to move) and
`WorldCanvas.zoomChangesHowMuchOfTheWorldIsVisible` (176 -> 89 -> 200 tiles
drawn at tile 4, 8 and 2 in a 700 px viewport, plus the constant bounds). A
Debug run through `tools/shutdown-repro.ps1` against a throwaway `ZEPHYR_HOME`
ran 307 frames and exited 0 with 0 `imgui-error`, 0 WARN, 0 ERROR and 0 FATAL.
**Not verified: a real descent through dirt and the wheel zoom drawn in the
window** — reaching either needs a bot in a world, i.e. a live login, and every
account on this machine is banned. The unit cases and the code path are the
ceiling, the same ceiling as every other login-path claim in this file.

====================================================================
=Finished as of 2026-10-30 (a login no longer warps itself into a world, and a
fleet start refuses to put the whole fleet on one IP — read before touching
`Bot::warp`, `kOnRequestWorldSelectMenu`, `BotManager::preflightStartAll`, or the
Bots toolbar)

**A login used to answer the server's world-select menu with `config_.world`**, so
every session put itself in a world one second after `logon accepted` (live log
2026-10-29: accepted 20:14:44, `answering with world 'FARM'` 20:14:45). A player
does not do that, and an account that has not finished the tutorial is kicked out
of whatever world it joins with "You must complete the tutorial first!".

**Only a world the user asked for is answered now.** `Bot::pendingWarpWorld_`
(under `warpMutex_`) is set by `warp()`, read by the world-select handler and by
the 6 s join retry in `tick`, and cleared when the world loads, when the join
fails, on `leaveWorld`, and at the top of `start()`. With nothing pending the
handler logs `at the world-select menu; warp it to a world when you want one` and
sends nothing, which is where a real client waits for its player. `config_.world`
is still the bot's remembered destination for the UI and the suggested warps; it
is no longer a thing the session does by itself.

The tutorial refusal is recognised on the server-text path (`lower(...)` +
`"tutorial"`), clears the pending destination, logs what to do, and returns the
state to `Connected` — the account is fine, so nothing is disconnected and the
retry loop stops asking. Finishing the tutorial needs the retail client.

**A fleet start is refused before it spends a login when it would put more than
one account on this machine's own address.** `BotManager::preflightStartAll()`
counts the bots that are about to log in and have no proxy, and refuses above
one. Both doors call it — `BotManager::startAll()` and
`UIAsync::startAllBotsAsync` — because the panel's *Start all* never goes through
the first one (it submits one `bots->start(id)` per bot), so a guard in only one
place would be a guard in neither for the button users press.

- **The test is `BotConfig::hasProxy()`, not `proxy.pool.routing`.** The mode is a
  setting; the socket is the fact. A pool entry is only ever assigned in
  `BotManager::create`, so a bot created before the pool was imported still
  dials direct whatever the mode says, and a preflight that trusted the mode
  would wave exactly those through.
- **`includePaused` is which fleet start is asking, and it has to be.** The two
  doors start different sets: `BotManager::startAll` (the launch/auto path) skips
  a `start_paused` bot, while the UI's Start all submits a start for every bot
  including the paused ones. Counting with the wrong set is not cosmetic — two
  paused direct bots passed the launch preflight and then `startAllBotsAsync`
  logged both in from one address, which is the exact hole the guard exists to
  close. So `startAll` passes `false`, `startAllBotsAsync` and the toolbar pass
  `true`, and the button's disabled state is built from the same call the button
  will make.
- **A connected bot, and one already `InWorld`, never count.** They are not about
  to spend a login.
- **The sentence is the error**, so the same refusal reaches the toolbars
  verbatim: *"refusing to start N bots with no proxy: they would log in from this
  machine's IP at once. Give each bot a proxy, or start one at a time"*. The
  reason it exists is the 2026-10-22 ban: eight accounts auto-banned from one
  address with routing `none`, each 0.4–2 s after spawning.

**The login budget is shown, not enforced.** `Bot::recordLoginAttempt()` runs
immediately before every `connection_.connect` (a Start, a reconnect, and the
one reconnect `action|request_token` buys), `Bot::loginsLastHour()` prunes and
counts under `loginTimesMutex_`, and the Bots toolbar draws
`N bot(s), N online, N in world, N logins/h`. There is deliberately **no
threshold**: no number is verified, and inventing one would refuse a login for a
reason nobody could point at. It is the count the server keeps, made visible
before another Start spends one.

Two UI facts that came out of drawing it. `Start all` is disabled from the same
`preflightStartAll()` result the guard uses, so the button cannot disagree with
the rule, and the refusal is drawn under it as a warning line — a disabled button
with no reason reads as a broken app. That line uses `coloredText(..., wrap=true)`
because a one-line status hangs its full text on a tooltip and a tooltip is not
where a user looks for "what do I do next"; the sentence is 4 lines at 690x540
and 3 at 720x480, which is the tallest thing on the page and still leaves the bot
table one row.

Verified 2026-10-30: Debug solution and Release solution build with no new
warning (the `C4100` in `AutomationManager.hpp:43`, the `C4244` at `Bot.cpp:2996`
on `worldRetryCount_`, the `C4005` `APIENTRY` and the enet `C4701/C4703` are
older; Release's post-build `sign-zephyr.ps1` still exits 1 without
`ARCV_PFX_PASSWORD`). **GameTests 183/183**, including the new
`BotManager.refusesAFleetStartThatWouldUseOneAddress` (a paused bot does not
count, two direct bots are refused, a per-bot proxy lets the same fleet through,
pausing the direct one passes again). Captured through `tools/capture-zephyr.ps1`
against a throwaway `ZEPHYR_HOME` seeded with two proxyless bots: at 690x540 and
at 720x480 the toolbar reads `2 bot(s), 0 online, 0 in world, 0 logins/h`,
`Start all` is dimmed, the warning line wraps inside the panel, and the profile's
log holds 0 `imgui-error`, 0 ERROR and 0 FATAL. With one bot seeded instead, the
same toolbar has no warning and `Start all` is enabled. A third profile with one
paused and one live bot is refused too, which is the point of `includePaused`:
that button starts both. **Not verified: a live
login that stops at the menu and a manual warp from there**, and the Switch page's
*Connect all* refusal has not been drawn (it needs a second click in the same
session, which the capture script does not do).

====================================================================
=Finished as of 2026-10-30c (the crash handler now writes a full diagnostic
report — read before touching `CrashHandler`, `handleUnhandledException`, or
the crash report format)

**The crash handler used to write a minimal text file with only the exception
code and address.** A crash report was one paragraph: version, time, pid,
exception code, faulting address. That was enough to say *something* crashed,
but not enough to say *where* or *why*. The stack trace, register state, and
loaded modules were all missing — the three things a debugger needs to start
from.

**The handler now captures a full diagnostic report and generates a minidump.**
`handleUnhandledException` calls `initSymbols()` at install time to warm the
DbgHelp symbol handler, then on a crash it writes:

- **Exception details**: code name (ACCESS_VIOLATION, STACK_OVERFLOW, etc.),
  faulting address (absolute and module-relative), flags, and for access
  violations the access type (read/write/execute) and target address.
- **Register state**: all general-purpose registers for x64 (rip, rsp, rbp,
  rax, rbx, rcx, rdx, rsi, rdi, r8-r15) and x86 (eip, esp, ebp, eax, ebx,
  ecx, edx, esi, edi), plus eflags and segment registers.
- **Stack trace**: up to 64 frames walked with `StackWalk64`, each resolved to
  module name, symbol name with displacement, and source file:line when the
  PDB is available. The format is `#N 0xADDRESS module!symbol+0xDISP (file:line)`.
- **Module list**: every loaded module enumerated with
  `CreateToolhelp32Snapshot(TH32CS_SNAPMODULE)`, showing base address, name,
  and size. Capped at 128 entries to keep the report readable.
- **Minidump**: a `.dmp` file written with `MiniDumpWriteDump` using
  `MiniDumpWithDataSegs | MiniDumpWithHandleData |
  MiniDumpWithUnloadedModules | MiniDumpWithIndirectlyReferencedMemory`. This
  is the same dump a debugger loads, so a crash can be opened in WinDbg or
  Visual Studio for full post-mortem analysis.

**The implementation uses `#pragma comment(lib, "dbghelp.lib")` to auto-link
DbgHelp**, so no vcxproj changes are needed. The symbol handler is initialised
in `install()` with `SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_UNDNAME`
and cleaned up in `uninstall()`.

**The report format is machine-parseable on purpose.** Each section starts with
a lowercase header followed by a colon (`exception:`, `registers:`, `stack:`,
`modules:`), so a log parser can split on those markers. The stack frame format
is the same one `llvm-symbolizer` and WinDbg produce, so the output is familiar
to anyone who has read a crash dump before.

**`CrashHandler::lastMinidumpPath()` is new.** It returns the path to the
minidump file, or an empty string if no crash has occurred or minidump
generation failed. The path is composed in `handleUnhandledException` and
cleared in `uninstall()`, following the same lifetime rule as
`lastReportPath()`.

**The Windows test in `CoreTests.cpp` is real now.** It spawns a child process
that installs the handler and dereferences null, then verifies the parent sees:
a non-zero exit code, a `.txt` report containing `ACCESS_VIOLATION`,
`registers:`, `stack:`, `modules:`, and at least one `#0` frame, and a `.dmp`
file. The child runs with `ZEPHYR_CRASH_CHILD=1` in its environment so it
knows to crash instead of running the test suite.

Verified 2026-10-30c: Debug `ZephyrEngine` builds with 0 errors and 0 warnings
(the `#pragma comment(lib)` auto-links DbgHelp without touching the vcxproj).
**Not verified: the child-process test** — `ZephyrTests.vcxproj` is a Utility
project that builds no binary, so running `CoreTests` needs a throwaway clone
of `ProtocolTests.vcxproj` with its `ClCompile` swapped to `CoreTests.cpp`
(see section 1). The implementation is the code path plus the format; the live
crash is the next step.

====================================================================
=Finished as of 2026-10-30b (a Google sign-in with no Growtopia account now
names itself — read before touching `GrowIdGenerator`, the name submit in
`GoogleSignIn`, or the Google branch of `BotsPanel::performCreate`)

**A Google account with no Growtopia account does not land on the JSON token
reply: it lands on Growtopia's "choose your name" form first, and the token comes
out of the POST that form makes.** The pane has had a submitter for that form
since the initial commit (`GoogleSignIn::start`'s `newAccountName`, the
`/player/growid/logon-name/` URL check and the `#loginForm` / `#login-name` script),
but nothing ever passed it a name unless the user typed one into the Grow ID
field — so a sign-in done entirely in the browser stopped on an empty Growtopia
form after Google had already accepted the account.

**What the flow does now.** With the Grow ID field blank, the Bots page draws a
name from `ui::generateGrowId()` when it opens the pane, hands it to the pane, and
the pane fills and submits the form. The bot the sign-in creates is named that
same string instead of the Google email, because that is the name the account now
has. It is still created without connecting; a Start is still the user's press.

- **The name is player-shaped on purpose.** Two ordinary words in Pascal case plus
  a 2..99 suffix (`MellowRaven42`, `CozyPanda7`), 32 adjectives x 32 nouns, no
  entry containing `bot`, `token` or a tool name. The repository's own label for an
  unnamed token bot is `token_bot`, and a GrowID that reads like that is a label a
  moderator reads as automated. Nothing here is a server rule; it is a shape.
- **A name is only believed when the pane's own script said `submitted`.**
  `submitLogonName` now reads the `ExecuteScript` answer and records
  `GoogleSignInResult::accountName` only for that value. `noform` means the page
  is not the one those selectors were written for, the form is left to the user,
  and the bot is not named something the account never received.
- **The reported name wins over the email.** `performCreate`'s Google order is the
  typed Grow ID, then the name the pane submitted, then the form's Google email,
  then `uniqueTokenBotName()`. An account that already had a GrowID never reaches
  the form, so the pane reports no name and the old fallback applies unchanged.
- **A generated name is redrawn while a bot already has it.** A bot's ltoken and
  password keys are derived from its name (`ltoken.bot.<name>`, `bot.<name>`), and
  `performCreate` stores the captured token under that key *before* it calls
  `BotManager::create`, which is the only place a duplicate name is refused. So a
  collision would overwrite the existing bot's token and then fail to create
  anything; the draw repeats (bounded at 8) instead. 32x32x98 combinations make
  one collision unlikely and eight in a row vanishingly so.
- **One submit, no retry loop.** A refused name (already taken) leaves the form in
  the browser with the generated name in its field and the user in charge.
  Retrying would need the page's refusal text, which has never been observed; a
  loop on an unreadable answer is how a form gets posted twenty times.
- **The `#loginForm` / `#login-name` / `input[name=logonName]` selectors and the
  `/player/growid/logon-name/` URL are older than this block and have never been
  checked against a live page.** Because of that the submitter does not depend on
  the ids alone: on the same URL it falls back to `form[action*="logon-name"]`,
  then the first `form`, and for the field to `input[name=logonName]`, then the
  form's first `input[type=text]` / `input` with no type. A page with neither a
  form nor a text field answers `noform`/`noinput` and nothing is submitted, which
  is why the report is gated on `submitted` rather than assumed.

Verified 2026-10-30b: the Debug and Release solutions build with no new warning
(the `C4005` `APIENTRY`, the `C4244` in `decodeScriptResult` x2, `LNK4006`, the
enet `C4701/C4703` and Release's `sign-zephyr.ps1` exiting 1 without
`ARVC_PFX_PASSWORD` are all older), **UITests
22/22** with the new `GrowId.aGeneratedNameLooksLikeAPlayersName` (500 draws from a
fixed engine: 6..16 characters, upper-case first character, digit last, alnum only,
no `bot`/`token`/`zephyr`, and at least 490 distinct). Eight sample names read
`JollyPebble55`, `FancyMoss85`, `BoldNoodle42`, `CalmMoss68`, `NimblePuffin54`,
`MistyPepper5`, `GrumpyRaven35`, `SnappyOlive31`. The submit script itself was
extracted from the C++ and run against six fake DOMs — the documented ids, a page
with the ids gone and only `form[action*="logon-name"]` plus a text field,
`input[name=logonName]`, no form at all, a form with no text field, and a name
carrying a quote, a backslash and a newline — 6/6: `submitted` with the value set
where a form and field exist, `noform`/`noinput` and no submit where they do not,
and the quoted name arrives escaped rather than injected. **GameTests 183/183**
(the same run as the block above; the selector fallback after it touches
`GoogleSignIn` only), and a Debug run through `tools/shutdown-repro.ps1` against a
throwaway `ZEPHYR_HOME` exited 0 with 0 WARN, 0 ERROR, 0 FATAL and 0
`imgui-error`. **Not verified: the live
form.** Reaching it needs a Google account with no Growtopia account behind it, a
WebView2 pane and a real sign-in; nothing here has seen that page, so the selector
match, the name's acceptance and the token that follows are all unproven.

====================================================================
=Finished as of 2026-10-27c (every proxy in the pool read red — read before
touching `Socks5.cpp`'s `readExact`/`writeAll`, `ProxyHealth::checkOne`, or
`ProxyPool::recordCheck`)

**Every proxy the owner bought read red on the GT column, and two of them were
not dead.** The discrimination was to run a control client (PowerShell +
`SslStream`, i.e. a stock SOCKS5 + TLS stack) against the same exits in the same
minute as our path:

| exit | control client | Zephyr before | verdict |
| --- | --- | --- | --- |
| `104.207.42.209:1081` | `example.com` 200, `growtopia1` **timeout**, `growtopia2` 200 | `SOCKS5 proxy closed the connection mid-handshake: SOCKET_TIMEOUT` | **our bug** |
| `proxy.darusalfatah.id:9696` | both growtopia hosts 200 | same `mid-handshake: SOCKET_TIMEOUT` | **our bug** |
| `209.50.160.207:1081` | `socks5 auth rejected (status=2)` | `rejected the credentials` | genuinely dead |
| `216.26.227.240:1081` | `socks5 auth rejected (status=2)` | `rejected the credentials` | genuinely dead |

**`readExact`/`writeAll` polled in 200 ms slices and treated the first silent
slice as a closed socket.** The slice exists only so the loop can re-check its
own deadline; aborting on `SOCKET_TIMEOUT` threw away the remaining budget and
made any exit slower than 200 ms unusable — which is every residential proxy
(300-1500 ms measured here). Both now `continue` on `ErrorCode::SOCKET_TIMEOUT`
and let the outer deadline decide. `Socks5UdpRelay` already read with a 2000 ms
budget, which is exactly why the UDP column went green while the HTTP column
failed on the same proxy: that asymmetry was the tell.

**The GT probe sent no `User-Agent`.** Akamai's edge answers 403 to an otherwise
identical `POST /growtopia/server_data.php` without
`game::growtopiaConstants().servicesUserAgent`, and the probe reported that as
"403 - this exit IP is blocked" — a verdict about the proxy drawn from a missing
header. The probe now sends the agent the real handshake sends, tries
`www.growtopia1.com` then `www.growtopia2.com` (the same rule as
`fetchServerDataWithFallback`, §5.9), and names the host it failed on in the
detail line.

**A rejected credential now counts as down.** `ProxyCapability::AuthenticationFailed`
sets `tcpOk = false`, so `ProxyPool::recordCheck` increments `consecutiveFailures`
and the entry leaves rotation after two. A proxy that refuses the login cannot
carry a session whatever else it answers.

Verified 2026-10-27c through `bot::ProxyHealth::checkOne` (the panel's Test
button, not a reimplementation) against the owner's real pool: `104.207.42.209`
→ `tcp=1 udp=1 http=1 gt=1`; `proxy.darusalfatah.id:9696` → `tcp=1 http=1 gt=1
udp=0` (`the proxy refused the UDP association: general failure`, so it carries
HTTPS but not the ENet session); the other two → `tcp=0 udp=0 http=0 gt=0`.
`HttpClient.toleratesAProxySlowerThanTheReadSlice` (new, with a `replyDelayMs`
knob on the `Socks5Server` fixture) pins the slice fix and was confirmed to
**fail** against the old abort-on-timeout shape before the fix was restored.
NetworkTests 54/54. Debug `ZephyrEngine`+`Zephyr` and Release `ZephyrEngine`
build with no new warning. **Not verified: a proxy carrying a live game
session** — every account here is banned.

====================================================================
=Finished as of 2026-10-27b (every ltoken login died at the door — read before
touching `BotCredentials::doorIdentity`, `platformId`, or the redirect packet's
`platformID`)

**A token login reached the door and was silently refused, six times, on four
different door hosts, while a password login on the same client got in.** The
live log is the whole discrimination:

| session | hop 0 `platformID` | door `platformID` | outcome |
| --- | --- | --- | --- |
| `GustiOk@)1` (Credentials) | `2` | `0,1,1` | `logon accepted after 1 hop(s)` |
| `token_bot`, `token_bot2` ×6 (Ltoken) | `3,1,1` | `0,1,1` | `OnOverrideGDPRFromServer` + `OnSetRoleSkinsAndTitles`, no logon |

The failures are `213.179.209.175:17002 / 17010 / 17025`, `...177:17113`,
`...178:17154` — every one of them knocked off with the same two CallFunctions
and `[hops=1] [packets=6] [bytes=1298]`. `GrowtopiaConstants::mobilePlatformIds`
(`3,1,1`) has told hop 0 the mobile triple for every token session since
2026-10-23, and `doorIdentity` returned the **desktop** pair for `Ltoken` — so
the handshake changed client type halfway through, which is exactly the
condition that draws `Authentication_error|28` at hop 0.

`doorIdentity` now answers `platformId(...)` + `mobileDeviceVersion` for every
non-`Credentials` kind; only a password session keeps `0,1,1` / `0`. The
`ProviderToken` branch was already right and is now the same expression, and
`lucifer-linux` presents the mobile pair at both hops for the same reason.

`ClientIdentity.aProviderSessionKeepsTheMobileIdentityOnTheDoor` was pinning the
old ltoken value with the comment "this is the pair the ltoken logins that do
work send", which the log above contradicts. It is
`ClientIdentity.aTokenSessionKeepsTheMobileIdentityOnTheDoor` and asserts both
token kinds, plus that a password session is unchanged.

**The identity on the door is NOT the problem, and that was checked first.** The
password login above also sent a bare ltoken and therefore had `rid`/`mac`/`wk`
regenerated by `applyRedirectIdentity`, and the door accepted it — so the
"redirect must echo the authenticator's identity" contract in
`GrowtopiaAuthenticator::identity()` is a real inconsistency but not this
failure. Do not "fix" that one on the strength of this block.

Verified 2026-10-27b: Debug `ZephyrEngine` + `GameTests` and Release
`ZephyrEngine` build with no new warning; **GameTests 180/180**, the
`ClientIdentity` cases 8/8. **Not verified: a live ltoken login reaching
`logon accepted`** — that needs one unbanned token account, and the account that
would prove it is the one the six refusals came from.

====================================================================
=Finished as of 2026-10-27 (the license heartbeat never left the client after
a relaunch — read before touching `LicenseService::heartbeat`, `LicenseService::
kCodeStorageKey`, or `Application::maybeHeartbeatLicense`)

**The first live heartbeat-run against the localhost license server never
produced a heartbeat.** The app log looked healthy — offline restore at
`14:58:14`, activation logged, the app ran 336 s, shutdown clean — and the
server log (`node --watch src/index.ts`, embedded PGlite + the legacy SQLite
route) showed `POST /v1/activate` and `POST /v1/extend`, the
`internal/notifications/*` poller, and **not one `POST /v1/heartbeat` across
the whole session**. A license restored offline therefore sat active for the
entire run without ever asking the server whether it was still entitled — the
exact outcome §5.19 wrote the heartbeat to prevent.

The cause is an instance seam, not a name or a key:

- `Application::maybeHeartbeatLicense` (`src/Core/Application.cpp:574`)
  constructs a **fresh** `net::LicenseService` for every beat, on the task
  pool. A fresh instance's `code_` is empty: the member is filled only by
  `restoreStored()` and `signIn()` on the *same* instance, and in a real
  session both ran on whichever instance restored the license at startup — a
  different object that is already gone.
- `heartbeat()` therefore hit its `code.empty()` branch, which returns
  "still active" **without sending anything** by design for pasted-envelope
  licenses — the branch is correct for that case and silent for this one.
- The comment inside `restoreStored` even documents the stakes ("a relaunch
  would verify the cached envelope and then never ask the server anything
  again, which is precisely the window in which a revoked license keeps
  working") and loads `license.code` — into the wrong instance.

The fix is one read, following the precedent already in the file:
`extendWithKey` hit the same shape (gate relaunch never ran `restoreStored` on
its instance) and reads the code from storage. `heartbeat()` now does too,
falling through to the pasted-envelope branch only when storage has no code
either. Nothing else changed; the beat still runs on a throwaway instance and
the schedule still starts at `nextHeartbeatMs_ == 0`, i.e. the first beat
after an activation is immediate.

Two live facts worth keeping from this machine's session:

- The second `POST /v1/activate` at `14:58:44` (`first_activation: false`,
  edition `ultimate`, 999 bots, a different licensee) was **not** an automated
  step: it is a manual key redeem from the test window (`/v1/extend` then
  `/v1/activate`, 4 s apart), which overwrote the throwaway home's stored
  envelope with another party's legacy key. The heartbeat verification rerun
  wiped `ZEPHYR_HOME` and re-activated the `SYL-` test key instead.
- The legacy route answers heartbeat 200 with its own cadence
  (`next_in_seconds` 300 for the legacy store), so a rerun that closes before
  +300 s sees exactly one beat.

Verified 2026-10-27: Debug builds of `ZephyrEngine` and `Zephyr` are clean
with no new warning. The suite was run through a **throwaway runner**
(`vs\LicenseTestsRunner.vcxproj`, a clone of `vs\ProtocolTests.vcxproj` with
its one `ClCompile` swapped to `tests\LicenseTests.cpp` — it still carries the
source-directory note and inherits the runner's output name
`ProtocolTests.exe`; deleted immediately after):
**LicenseTests 25/25**, including the new
`License.aHeartbeatWithoutARestoreStillAsksTheServer` — service #1 signs in,
destructor runs, service #2 is constructed over live manager/storage and beats
**without** any `restore()` on it, and the pinned assertion is
`server.heartbeatCalls() == 1`; the pre-fix shape of that beat returns 0 by
construction, so the case cannot pass on the old code. The other suites were
not re-run. End-to-end against the localhost server: fresh `ZEPHYR_HOME` →
gate driven with posted messages → `SYL-G8777-…` typed → activation at
`07:09:42.624Z` → **`legacy license heartbeat`** + `POST /v1/heartbeat` 200 at
`07:09:42.685Z`, 63 ms later, on the first beat. **Not verified: a second beat
on the server's 300 s cadence** (the run closed at +60 s; nothing here argues
the schedule lies — `LicenseTests` pins the adopt-and-reschedule arithmetic on
the fake server).

====================================================================
=Finished as of 2026-10-25b (Stop now stops — read before touching
`LoginGate::acquire`, `BotConnection::connectOnce`, `Bot::start`, or anything
that clears `stopRequested_`)

**A Stop pressed during a login bought a login anyway, and then a five second
cooldown on top.** Three separate things were wrong, and only the combination is
visible: the user presses Stop while the bot is authenticating, the bot goes on to
log in, then the UI swaps to `error` and says "wait 5s before trying to log in
again" — which reads as the button doing nothing and then punishing the user for
it.

- **`stopRequested_` was cleared at the top of `connectOnce`.** That is one line
  *after* the attempt was queued, so a Stop pressed while the login waited its
  turn at the shared gate was erased before anyone looked at it. The flag is now
  owned by `Bot::start()` (`connection_.clearStopRequest()`, immediately before
  `connect`) and by nothing else. `BotConnection::start()` no longer clears it
  either: a flag still set there means the reactor must not run at all, and
  clearing it left a live socket with a pump that returns on its first tick.
- **`LoginGate::acquire` could not be cancelled.** It sleeps out a pacing
  deadline (60 s for a soft block) and a wake only re-checks the deadline and the
  turn, so a stop was invisible for up to a minute. It now takes a
  `std::function<bool()>` predicate, polls it beside its own wake condition, and
  returns the new `LoginGateDecision::Cancelled`. A cancelled wait **spends
  nothing**: `busy_` is untouched, no attempt is counted and no pacing moves,
  because a stopped login is not a failed login.
- **`Bot::start` mapped a user stop to a failure.** `connectOnce` returns
  `BOT_DISCONNECTED` for it, and that fell into the same branch as a wrong
  password: `setState(Error)`, a cooldown, a `BotErrorEvent` and an ERROR log.
  `Bot::stop` had already set `Disconnected`, so the failure path was overriding
  the user's own decision. `BOT_DISCONNECTED` now returns early with one INFO line
  and nothing else. `connect()`'s version-retry path returns on it too, or a stop
  would buy a second web handshake. `UIAsync::isUserStop` keeps the two background
  login wrappers from logging a stopped login as a background failure.

There is a narrower hole the same rule closes: a Stop can land between the logon
being accepted and the reactor starting. `Bot::start` checks
`connection_.stopRequested()` after `connection_.start()` and stops for real; a
`Connected` with no reactor is a session the user cannot escape without
restarting the app.

**The login deadline is now per hop, and the timeout says what it saw.** A
redirect starts a new conversation on a new host, but the deadline was computed
once, so the second host was charged for the seconds the first one spent. It is
re-armed after every `OnSendToServer`. The timeout's context also carries
`functions`, the CallFunctions the server actually sent during the wait — a live
failure read `[hops=1] [packets=6] [bytes=1325]`, which says how much arrived and
nothing about what it was.

That live failure is **not** explained by it: `213.179.209.175:17018` sent
`OnOverrideGDPRFromServer` and `OnSetRoleSkinsAndTitles` and then never sent
`OnSuperMainStartAcceptLogonHrdxs47254722215a`, which is the only packet all
three references treat as "logged in" (Mori `core.rs`, GTBot-JS `client.js:793`,
nxrth). Six seconds of silence from a door server is a stalled or refusing host,
not a misread packet. Whether the wider per-hop budget recovers that case is
unproven; the next occurrence will say which functions arrived.

**`CoreTests` had rotted and could not compile at all**: `Storage::removeFile` and
`Logger::clearSinks` have been gone for a while. Both call sites now use what
exists (`std::filesystem::remove`; the singleton's `addSink` without a reset), so
the suite runs again. It is still run through a throwaway clone of
`vs\ProtocolTests.vcxproj` as §1 describes; that clone was deleted afterwards.

Verified 2026-10-25b: Debug and Release solutions build with no new warning (the
`C4100` in `AutomationManager.hpp:43`, `C4244` at `Bot.cpp:2883`, the `C4005`
`APIENTRY`, the `LNK4006` import duplicates and the enet `C4701/C4703` are older;
Release's `sign-zephyr.ps1` still exits 1 without `ARVC_PFX_PASSWORD`).
**CoreTests 41/41** (`LoginGate.aStopCancelsTheWaitAndSpendsNoAttempt` pins the
cancelled decision, that no attempt was counted and that the turn is not left
held), GameTests 178/178, UITests 20/20, ProtocolTests 29/29, SmokeTests 41/41, 0
failed in each; a Debug smoke run against a throwaway `ZEPHYR_HOME` ran 97 frames
and exited 0 with 0 `imgui-error`, 0 ERROR and 0 FATAL (the WARN is the expected
missing proxy password).
**Not verified: a Stop pressed against a live login.** That needs an account
mid-handshake; every claim above is the code path plus the gate's own unit case,
the same ceiling as every other login-path claim in this file.

====================================================================
=Finished as of 2026-10-25 (a dialog has fields now, a drop is two frames, and
fishing is a particle — read before touching `Bot::recordDialog`,
`Bot::applyItemDialogAnswer`, `AutoFishTask`, or the farm's harvest guard)

**The dialog grammar grew the parts a bot can be asked to fill in, not just
read.** `Bot::recordDialog` already parsed the name, the text and the button
labels; it now also keeps `add_textbox`, `add_text_input` (and
`_password`/`add_text_box_input`, which are the same shape), `add_checkbox`,
`embed_data`, and the `add_label_with_icon` item id, in
`DialogRequest::Field` / `inputs` / `checked` / `embedded` / `iconItemId`. The
splitter is a local `cells()` that respects the game's `|`-escaping, and numbers
go through `std::from_chars`, so a malformed field is dropped rather than
half-parsed. Nothing answers a dialog automatically; this only makes the
question readable, and a script still decides. Grammar source:
`gtools/docs/06_dialog`.

**A drop is two frames, and the item does not leave the bag on the first one.**
`Bot::drop` used to send `action|drop` and report success, so the UI said the
item was gone while the server was still waiting for the amount. `action|drop`
only opens the server's `drop_item` dialog; the item moves when that dialog is
answered (`itemID|{id}|` + `count|{n}`), which is what Mori
(`src/bot/core.rs::drop_item`) and gtools (`extension/auto_empty.py`) both do.
The same holds for `action|trash` → `trash_item`.

- `Bot::itemDialogFields(text)` pulls the item id, the amount and the two
  checkbox states out of that dialog; `armItemDialog` remembers what was asked
  and `applyItemDialogAnswer` sends the answer.
- **The answer is sent from `Bot::tick`, never from the reactor.**
  `recordDialog` runs on the network thread; answering there would drive the
  pacer and the socket from a thread that must not. The pending answer is
  published under `itemDialogMutex_` and `tick` drains it — after the
  `config_.startPaused` early return, like the other session work.
- **Only a dialog this bot opened is answered.** `pendingItemDialog_` is armed
  by our own `drop`/`trash`, so anything the server volunteers — an access
  prompt, a vending price — stays recorded and unanswered. A bot that answers
  a question it did not ask is a policy decision nothing here should make.
- The answer rides the **Inventory** pacer, because a drop is a bag verb.

**Auto-fishing exists, and its bite is a particle, not a packet.** `GONE_FISHIN`
(0x1F) is `(todo)` in gtools' own docs — reading the name as an implementation
is the trap. What the server does send when a fish takes the hook is
`SendParticleEffect` (0x11) whose `vector_x`/`vector_y` are the bobber's pixel
position; gtools `extension/auto_fish.py` watches exactly that
(`vector_x // 32`). So:

- **The cast and the reel are the same packet.** Both are gtools'
  `click_packet`: a `TILE_CHANGE_REQUEST` with the bait as `value` and the water
  tile as the target, and `Bot::place` builds it. No new builder.
- **`Bot::place` pre-walks**, so the task needs no walk logic — and both halves
  ride the Tile pacer by construction, which is where the human-looking delay
  comes from.
- **`AutoFishTask::isBite(hit, castAtMs, tileX, tileY)` is the whole decision
  and it is static on purpose**: a particle on the bobber's own tile that
  arrived *after* the cast went out. No suite here can open a socket, so the
  arithmetic is the part that can be pinned (`Bot.readsTheParticleThatSaysAFishBit`).
- **The bait is any bag item, not a whitelist.** The server decides what counts
  as bait; an id list here could only refuse a real bait the catalogue does not
  label. The UI lists the bag and the water tile is the user's, because only
  they know where the water is.
- **The ceiling is real and is gtools' own**: `Bot::lastParticle()` keeps only
  the most recent particle, so a foreign effect landing between the bite and the
  next tick hides it. That converts into one wasted cast, not a lost session —
  the 30 s no-bite timeout re-throws.

**The farm and the replant task each cached a target list and then acted on a
tile nobody re-checked.** `FarmingTask::update` now skips a harvest whose live
tile no longer holds `profile_.targetItem`, and `ReplantTask::update` skips a
tile whose live `foreground != 0`. Both are the same fact: between planting the
queue and acting on it, a person, a physics drop or a second bot can change the
tile, and a punch on a tile that no longer holds the crop is a packet the retail
client would not send.

**One preset now refuses until it is configured, and that is by design.**
`PresetLibrary::buildsAQueuePerPreset` skips `auto-fish` and says why; the
refusal is pinned in the fishing test instead. The rest still build on a bot
that has never logged in.

**NetWorld snapshot types 9/10/11 are deliberately not decoded, and this is a
decision rather than a gap.** Type 11 is client *to* server input state (where
the player is walking to), so it is not something to read at all. The snapshot
types carry a `u8 net_id` that is a compact server-side handle, and no packet
maps it back to a real player netId, so an entity decoded from one cannot be
attributed to a player and would be a second, disagreeing player list. The
existing `OnSpawn`/`OnRemove` path stays the only source.

Verified 2026-10-25: Debug and Release solution build with no new warning (the
`C4100` in `AutomationManager.hpp:43`, `C4244` at `Bot.cpp:2863`, the `C4005`
`APIENTRY`, and the enet `C4701/C4703` are older); **GameTests 178/178**,
UITests 20/20, ProtocolTests 29/29, SmokeTests 41/41, 0 failed in each; a Debug
smoke run against a throwaway `ZEPHYR_HOME` ran 177 frames and exited 0 with
0 `imgui-error`, 0 ERROR and 0 FATAL (the WARNs are the expected missing proxy
password). **Not verified: every wire claim in this block** — a live drop
confirmation, a live bite, and the AutoFishing card actually drawn — each needs
a bot in a world, i.e. a real login, and every account on this machine is
banned with ~50 days left. The unit case is the ceiling, the same ceiling as
every other login-path claim in this file.

====================================================================
=Finished as of 2026-10-24 (the reach check now uses the range the server
reports, measured from the pixel position — read before touching
`Bot::sendTileAction`, `Bot::tileInReach`, or the `kSetCharacterState` case)

**`SetCharacterState` (0x14) is still not a position, but it is the only packet
that reports the account's build and punch range, and Zephyr was throwing it
away.** Two independent decodes agree byte for byte: gtools
(`gtools/proxy/state.py:586`) reads `build_range = jump_count - 128 + 2` and
`punch_range = animation_type - 128 + 2`, Mori (`src/bot/core.rs`,
SetCharacterState) reads `jump_count - 126` / `animation_type - 126`, and those
are the same number. `value` is flags, `vector_x2`/`vector_y2` are
gravity/velocity.

What that means here: the reach check was `kTileReach = 4` for everything, and
the client's own default is **2**. Every punch or place 3-4 tiles out was a
packet the retail client would never send, which is the bucket it polices as
`APP_INTEGRITY_FAIL` `LONG_PUNCH_HACK (28)` (`gtools/docs/02_packet:161`; the
retail detector is `PunchHackDetector` at RVA `0x00AE7ED0`, per
`growtopia-1/README.md`). `Bot::punch` and `Bot::place` walk adjacent first, so
this bit the callers that do not — the click-walk dig and any script verb.

- `Bot::buildRange_` / `punchRange_` are `std::atomic<int32_t>` written by the
  `kSetCharacterState` branch and read by `sendTileAction`. **Zero means "the
  server has not said yet"** and the four-tile fallback applies, so a session
  that never receives 0x14 behaves exactly as before.
- `Bot::tileInReach(worldX, worldY, fromX, fromY, tileX, tileY, reach)` is
  public and static for the same reason `WorldCanvas::scrolledOffset` is: no
  suite here can open a socket, so the arithmetic is the only part that can be
  pinned.
- **Reach is measured from the pixel position, not from tile centres.** A
  player's collision box is 20 px inside its 32 px tile, so standing more than
  12 px into the tile reaches one further on *that* side and no further on the
  other. That is `gtools/.../sdk_utils.py:404` `in_range` to the letter; the
  same rule written in tile centres refuses targets the real client accepts.
- Do **not** turn the 0x14 case back into a position read. The 2026-10-22 block
  below records the 128,128 bug that produced; positions still come from `State`
  (0x00) and `OnSetPos` only.

Verified 2026-10-24: Debug and Release solution build with no new warning (the
`C4100` in `AutomationManager.hpp:43`, `C4244` at `Bot.cpp:2689`, the `C4005`
`APIENTRY` and the enet `C4701/C4703` are older; Release's `sign-zephyr.ps1`
still exits 1 without `ARVC_PFX_PASSWORD`, which is environmental). **GameTests
177/177** (`Bot.takesItsReachFromTheServerAndMeasuresItFromThePixelPosition`
drives a real 0x14 payload, pins both ranges, pins that three tiles is accepted
where four is refused, and pins the sub-tile cases including that the standing
offset does not help toward the opposite side), UITests 20/20, ProtocolTests
29/29, SmokeTests 41/41; a Debug smoke run against a throwaway `ZEPHYR_HOME`
exited 0 with 0 `imgui-error`, 0 ERROR and 0 FATAL.
**Not verified: a live 0x14 arriving from the server**, and therefore whether
the reported range is 2 or something a range mod raised — every account here is
banned for another ~50 days, so the unit case is the ceiling, the same ceiling
as every other login-path claim in this file.

====================================================================
=Finished as of 2026-10-23 (a mobile token now claims the Android client, a
phone's save.dat yields a credential, and Lucifer scripts get their names back —
read before touching `GrowtopiaConstants::mobilePlatformIds`, `Bot::SaveDat`,
`ProviderToken`, or `Scripting/Bindings/LuciferCompat.cpp`)

**Three ports from `lucifer-linux` (a Python Growtopia client, MIT), and one
deliberate refusal.** The source is cloned at
`Desktop/Project/lucifer-linux`; every claim below is cited to a file there, and
none of the three behavioural claims has been verified against a live account.

**1. A provider token must present the mobile client.** An account created
through a Google/Apple sign-in is registered as a *mobile* account, and the game
server tells the two clients apart by `platformID`. Measured in
`lucifer/account.py` (2026-09-29): `platformID|0,1,1` draws
`eventName|102_PLAYER.AUTHENTICATION` + `Authentication_error|28` +
`msg|UPDATE REQUIRED! ... GrowtopiaInstaller.exe`, while `3,1,1` draws
`OnSendToServer` — the login was accepted. `GrowtopiaConstants` now carries
`mobilePlatformIds = "3,1,1"` and `mobileDeviceVersion = "29"` as **separate
fields from `webPlatformIds`/`redirectPlatformIds`**, and only
`validateProviderToken` uses them. That separation is the whole point: a
GrowID/password bot must keep presenting the PC client it always has, so these
are a third identity rather than a change to the two existing ones. They are
overridable from config as `client.identity.mobile_platform_ids` /
`mobile_device_version`.

`BotCredentials::ProviderToken::platform` is now **empty** when a record does not
say, in both the constructor and the keyed branch of `parseProviderToken`. It used
to default to `"1"`, and `GrowtopiaAuthenticator` read that as the literal
platform — so every token record that did not name a platform claimed the desktop
client, which is exactly the value that draws `Authentication_error|28`. Do not
reintroduce a default there; an empty field means "the mobile default applies".

**2. A phone's `save.dat` yields a credential.** `Bot/SaveDat.{hpp,cpp}` reads the
`Token` field out of a `save.dat` image — the file an Android install keeps under
`/sdcard/Android/data/com.rtsoft.growtopia/files/`, readable **without root**.
`providerRecordFromSaveDat` turns it into a keyed provider record with a fresh
`rid`/`mac` and `wk:NONE0`, and no platform, so the mobile default above applies.
Two things in the parser are load-bearing and both are pinned by tests:
**`FCMToken` must be skipped** (its name contains `Token` and its value is a
notification registration, so a naive scan returns the wrong field), and the
flag-byte gap between the name and the length is **scanned over 5..9 bytes**
rather than assumed, because the observed layout varies it.

**What is NOT established:** that the server accepts a `save.dat` token. This
repo's own reference says two different things about it — `lucifer/ltoken.py`
claims checktoken answers `{"status":"success"}`, while
`docs/growtopia-android.md` in the same tree says the token was **rejected**.
The parser is tested; the server's verdict is not. One live import settles it.

**3. The OAuth `state` consequence, documented not changed.**
`GoogleSignIn::start` now records why its URL must come from the live dashboard:
Growtopia's Google callback carries a `state` the server validates against a
session **it** issued, so a hand-built authorize URL looks fine, renders, and
then fails with `{"status":"failed","message":"Please try login again."}`. A pane
that never yields a token should be checked against that before the token probe is
blamed. Source: `lucifer/google.py`, which had to correct its own earlier claim
that the value was unchecked.

**The Lucifer Lua surface, and the alias rule that matters.**
`Scripting/Bindings/LuciferCompat.cpp` installs after every native binding and
**only when the Lua global is still nil**, so a real binding always wins.
`read`/`write` forward to `file.read`/`file.write` (one sandbox definition, not
two), `getUsername`/`removeBot` are new, and `addBot` accepts Lucifer's table form
while forwarding string arguments to the engine's own. The rest of Lucifer's
surface already existed here under other names and was left alone.

That rule was tested by accident and held: the first attempt added `getInfo`, and
the layer **refused to install it** because `InventoryAPI` already registers that
name. The right fix was to widen the existing binding — it now falls back to the
script context's item database when no bot is attached, which is what a
Lucifer-style script needs — not to add a second one. `getInfo("242")` is an id,
not a name, and is pinned.

**Deliberately not ported:** `runThread` (this runtime has one cooperative thread;
the existing binding already documents that ceiling), `addUbiBot` (no
Google/Ubisoft password flow here), and Lucifer's entire `bot.auto_farm` /
`auto_fish` / `auto_cook` namespace — those are bot behaviours, not API surface,
and a script writing `bot.auto_farm.enabled` would be setting a field nothing
reads.

**Also not ported: `ltoken` as `base64(_token=...&growId=...&password=...)`**
(`lucifer/ltoken.py`). If true, an ltoken is a base64 wrapper around the
credential rather than the opaque server token `SecureStorage`/`checktoken`
treats it as — which would change the secret model. The same repository also
documents `ltoken` as an opaque 428-byte server value, so the claim is unproven
and was left out.

Verified 2026-10-23: Debug builds clean. **SmokeTests 41/41** (`SaveDat.*` ×2 and
`LuciferCompat.*` ×5 are new), **GameTests 179/179**
(`ClientIdentity.aMobileTokenClaimsTheAndroidClient` is new), ProtocolTests 29/29,
UITests 19/19; a Debug smoke run against a throwaway `ZEPHYR_HOME` ran 550
frames and exited 0 with 0 `imgui-error` and 0 ERROR/FATAL.

**One build trap hit again, worth restating:** `SmokeTests` links
`ZephyrEngine.lib`, and MSBuild does **not** rebuild the engine when only the
engine's sources changed. A stale `.lib` made a correct `SaveDat` parser fail
three times in a row. Build `vs\ZephyrEngine.vcxproj` explicitly before
believing a suite failure that points at engine code.

**Not verified: all three behavioural claims** (the mobile platform opening a
login, a `save.dat` token being accepted, and the `state` requirement) — each
needs a live account, and every account on this machine is banned for 60 days.

====================================================================
=Finished as of 2026-10-22 (one click now walks the whole way — read before
touching `Bot::walkPath`, `pumpWalk`, or `positionEpoch_`)

**`walkPath` was a synchronous loop, and the walk pacer's own interval is longer
than the loop needs to ask for step two, so a click bought exactly one tile.**
The loop sent step 1, came back for step 2 immediately, got
`BOT_ACTION_RATE_LIMITED` (`pacing.walkMs` 500 + jitter 250 against a loop that
takes microseconds), and `return status` ended the walk. The destination was
never stored, so the only way to keep moving was to click again — which is
exactly what the owner reported.

**`positionEpoch_` was the second half, and it cancelled the bot's own walk.**
The loop captured the epoch before iterating and aborted with
`BOT_PATH_INVALIDATED` when it moved, on the theory that "the server moved the
bot mid-path". But `OnSetPos` is also how the server *echoes the bot's own
steps*, so the bot cancelled its own route after the first tile it was
acknowledged for. It also made a paced-out step unrecoverable in combination
with the first defect.

What it is now: **a destination, advanced one step per `tick`.**

- `Bot::walkPath(x, y)` validates, stores `{targetX, targetY, world name}` under
  `walkMutex_`, cancels automation (a user click is an explicit destination, the
  same rule `warp` follows), and calls `pumpWalk()` once so the first step is not
  a tick late. It returns whatever that step returned — a paced refusal here
  means "queued", which is what `WorldPage` already prints.
- `Bot::pumpWalk()` sends **at most one step**, re-planning with
  `Pathfinder::findDirectional` from the live position every time. A paced
  refusal keeps the destination (the next tick retries); anything else clears it,
  because retrying an unreachable destination forever is a loop, not a wait.
- **The world name is stored with the target.** Every path that drops a world
  goes through `BotWorld::reset`, and comparing names is what stops a destination
  from outliving the world it was clicked in without touching any of those call
  sites.
- **`walkTo` is untouched.** It is the automation's 8-direction search with a
  precomputed path, and its `positionEpoch_` check is correct there: a path built
  for a position really is wrong after a server move, and its callers
  (`FarmingTask`, `ReplantTask`, the Lua/command walk verbs) already handle
  `pacedOut`. Only the click-to-walk path changed, and `WorldPage` is its only
  caller.

**The delay the owner asked for already existed — the bug made it invisible.**
`BotDetailPanel::drawAutoFarming`'s *Action pacing* card has `walk %d ms`
(0..3000), `tile %d ms`, `drop / wear`, `chat`, `warp` and `jitter 0-%d ms`
sliders, written through `Bot::setPacing` so they persist in `bots.json`. It was
useless while a click moved one tile, because the pacer looked like it was
cancelling the walk rather than slowing it. Nothing was added: a second knob
would have been two sources of truth for one clock.

**Nothing is paced while a bot is idle, because nothing is sent.** Idle packet
traffic is the ping reply (`answerPingRequest`, required, and the real client
answers it too) plus whatever automation asks for. There is no "idle delay"
mechanism to add, and the ban evidence does not point there — the 60-day ban on
2026-10-22 arrived 83 s into a session whose only client traffic was
`action|play_sfx`, with `proxy.pool.routing = none` and eight accounts online
from one IP. The levers are the pacing sliders and the proxy, both of which exist.

Verified 2026-10-22: Debug and Release build with no new warning (the `C4005`
`APIENTRY`, `C4100` in `AutomationManager.hpp`, `C4244` at `Bot.cpp:2608`, the
enet `C4701/C4703` and the `C4834` in `GameTests.cpp` are older; Release's
post-build `sign-zephyr.ps1` still exits 1 without `ARVC_PFX_PASSWORD`, which is
environmental); **GameTests 178/178** (`Bot.aClickKeepsWalkingThroughAPacedStep`
spends the walk clock, calls `walkPath` once, and pins that the destination
survives both that paced step and an `OnSetPos` echo of the bot's own position —
the two documented causes — plus that `stopWalk` clears it), UITests 19/19,
ProtocolTests 29/29, SmokeTests 34/34, 0 failed in each; a Debug smoke run
against a throwaway `ZEPHYR_HOME` exited 0 with 0 `imgui-error`, 0 ERROR,
0 FATAL (the WARNs are the expected missing proxy password).
**Not verified: a real walk over a live session** — the step advance needs an
open ENet socket, so "one click, twenty tiles" is the unit case plus the code
path, not a capture. Nor is the click drawn: reaching the World tab needs a bot
in a world, i.e. a login, and every account here is banned 60 days.

====================================================================
=Finished as of 2026-10-22 (the unhandled CallFunction list was audited against
three working clients — read before "fixing" an `unhandled call function` line)

**Of the 35 names the live log called unhandled, exactly one was a real gap.**
The log (`%LOCALAPPDATA%\Zephyr\logs\zephyr.log`) carried 35 distinct
`unhandled call function` names, 18 of them cosmetic pushes repeated per session
(`OnClearItemTransforms`, `OnEventButtonDataSet`, `OnEmoticonDataChanged`, the
FTUE and May-2019 skin pushes, auction and daily-challenge UI state). Handling
those does not change anything the server sees: **a CallFunction the client
ignores needs no reply**, and the two working C++ references ignore all of them
too — nxrth (`src/bot/bot_handlers.cpp`) and Mori (`src/bot/core.rs`) handle the
same ten names Zephyr does, and the single name either of them handles that
Zephyr did not was `SetHasGrowID`.

**`SetHasGrowID` is the only source of the account name on an ltoken login, and
the name is variant index 2.** An ltoken login authenticated as a token, so
`BotConfig::username` is only what the user typed or a generated `token_bot`
name — the server is the authority on the GrowID. All three references read
`get(2)` explicitly (Mori `core.rs`, nxrth `bot_handlers.cpp`, GTBot-JS
`client.js`), because index 1 is the *"this account has a GrowID"* flag; reading
it as the name is the one mistake this block exists to prevent. The real shape,
from GrowTrace's own builder (`Source/Packet/VariantPacket.cpp`):
`[name, hasGrowIdFlag, growId, password]`.

`Bot::growId()` is the accessor, written by the network thread under
`identityMutex_` (the same reason `lastDialog_` has `dialogMutex_`: the reactor
writes, the UI and scripts read), and `Bot::snapshot()` now prefers it over
`config_.username` so the Bots table shows the GrowID a token bot really has.
Nothing is sent back — an answer nobody asked for is a new packet, not a fix.

Four cosmetic names the live log still showed at Debug (`ShowStartFTUEPopup`,
`FTUESetBeginingState`, `OnPaw2018SkinColor1Changed`,
`OnPaw2018SkinColor2Changed`) joined `kBenignFunctions`, and `SetHasGrowID` left
it because it has a branch now. The list's purpose is unchanged: a name **not**
on it still logs at Debug, so a new one stands out.

**Read this before acting on a ban report.** All eight accounts on this machine
were banned 60 days, and the evidence says fleet, not packet: `proxy.pool.routing`
was `none` (no proxy at all — every bot left from one IP), the accounts were
online simultaneously, the dashboard had soft-limited the same account minutes
earlier, and the ban arrived as `** <name>AUTO-BANNED BY SYSTEM **` 83 s into a
session whose only client traffic was `action|play_sfx`. Handling more server
pushes would not have changed any of that.

Verified 2026-10-22: Debug and Release build with no new warning (the `C4100` in
`AutomationManager.hpp`, `C4244` at `Bot.cpp:2560` and `C4100` at
`GameUpdatePacket.cpp:347` are older); **GameTests 177/177** (the new
`Bot.recordsTheGrowIdTheServerReports` drives a real variant-list payload —
flag at index 1, name at index 2 — and pins the name, the replacement on a
second report, and that `snapshot().username` follows it), UITests 19/19,
ProtocolTests 29/29, SmokeTests 34/34, 0 failed in each. **Not verified: a live
`SetHasGrowID` arriving from the server** — that needs a token login, i.e. a
working account, and every account here is banned.

====================================================================
=Finished as of 2026-10-22 (the Proxy table's buttons now have unique IDs, and
Test looks the country up — read before touching `ProxyPanel::keyOf` or its
column budget)

**Every row's `Test`/`Geo`/`Remove` had the same ImGui ID, and that is why they
could not be pressed.** `keyOf(entry)` was `host + ":" + port`, and a pool
routinely holds several accounts on one host and port — that is what a rotating
proxy provider looks like, and the owner's pool is exactly two entries on
`proxy.darusalfatah.id:9696` differing only in the user. Two rows therefore
produced two `Test##proxy.darusalfatah.id:9696` buttons: ImGui drew both, kept
one ActiveId, and painted `2 visible items with conflicting ID!` over the page
(seen live, 1400x900). The same collision merged the two rows' probe state, so
one proxy's result was shown on the other's row. `keyOf` includes `user` now,
which is the only field that distinguishes them, and the same key is what
`probes_` and `geoInFlight` are keyed by, so both defects are the one fix.

**`Geo` is deleted; `Test` does both.** The button's whole life was
disabled-because-already-known, and the two questions it answered ("does this
proxy carry a game session" and "where is its exit") are asked in one press:
`Test` starts the GT probe and, when `entry.country` is empty, also
`startCountryLookup`. Verified live: the country cell goes `-` -> `...` and the
log shows `TLS session established with api.country.is:443` in the same second.

**The column budget is a fit check, not two magic thresholds.** `620`/`820` were
guesses and they were wrong at every width in between: the fixed columns plus a
usable host column overflowed the region, so the actions column landed past the
table's right edge where ImGui does not hover-test anything — a second, latent
cause of the same "dead button" report. `actionsWidth` is measured from
`CalcTextSize("Test")`/`CalcTextSize("Remove")` plus the button padding, the
fixed widths are named constants, and the credentials then the timings are
included only while `fixed + kMinHostWidth (120) + optional <= available`.

Verified 2026-10-22 by driving the real Debug window with posted messages (no
click coordinates assumed: `SetProcessDPIAware`, `ClientToScreen` + `SetCursorPos`
before `WM_MOUSEMOVE`/`WM_LBUTTONDOWN`, then `CopyFromScreen`): at 1400x900 and at
the 720x480 minimum, `Test` and `Remove` both sit inside the table, hover
highlights, the tooltip appears, no ID-conflict overlay, the GT dot turns red,
and the country cell goes `...` and then caches. The ImGui conflict message is
gone from both widths. Debug and Release build with no new warning; **no suite
covers `ProxyPanel`** — `keyOf` lives in an anonymous namespace, so the only
check is the live one above.

Tests: none added (a UI row-identity rule has no seam that is not scaffolding);
the verification is the two captures above.

====================================================================
=Finished as of 2026-10-22 (a dialog is now read and answerable, and reachable
is a flood fill — read before touching `Bot::recordDialog`, `Bot::dialogReturn`
or `Pathfinder::reachable`)

**`OnDialogRequest` was the one CallFunction the engine never handled.** The name
was in `Protocol/PacketTypes.hpp` from the start (`kOnDialogRequest`) and
`Bot::applyCallFunction` had no branch for it, so every dialog -- a lock's access
prompt, a door's passcode, a vending machine's price -- fell through to
"unhandled call function" and was invisible to the bot and to every script. Both
references do something with it (Mori `bot.rs::OnDialogRequest`, GTBot-JS
`client.js:839`), and it is the only way the server asks a question at all.

What is load-bearing:

- **Nothing answers a dialog automatically.** A bot never asked for one, so a
  reply it did not choose is a guess -- and `acceptlock` grants whoever asked
  access to the world, which is a policy decision, not a protocol one. The engine
  records the dialog and publishes it; a script decides.
- **The button *label* is what a reply names, not its id.** `1` is the same id on
  every dialog in the game; `buttonClicked|acceptlock` is what Mori sends, so
  `DialogRequest::Button::label` is the field that matters and the log prints
  `id:label` pairs.
- **`dialog_name` carries a trailing `|`.** `parsePipeMap` keeps everything after
  the first bar verbatim, so `dialog_name|popup|` arrives as `popup|`; the parser
  pops exactly one. A test pins it.
- **The text is `add_text`/`add_smalltext`, colour-stripped.** The icon-label
  title above it is UI markup with an item id in it, so it is left alone rather
  than half-parsed; there is no invented key list.
- **A name with `|` or a control character is refused, not trimmed.** The name
  travels inside a newline-delimited text frame, so a `\n` in it does not arrive
  as a long name -- it arrives as a second action line, which would hand a script
  arbitrary verbs. This is validation at a trust boundary, the one kind that must
  not be simplified away.
- **The answer rides the Tile pacer clock** (`gate(ActionKind::Tile)`), because
  dialogs are opened by tile and inventory verbs and a reply is a tile-scale
  action.

Surface added: `Bot::DialogRequest` (name, text, buttons), `Bot::lastDialog()`
(copy under `dialogMutex_`: the network thread writes, the UI and scripts read),
`Bot::dialogReturn(name, fields)`, and `Bot::dialogReturnText(name, fields)` --
the builder is public so the wire form is pinned by a test with no socket, which
is the only way it can be pinned here. On the bus it is
`EventType::DialogRequest` / `BotDialogEvent`; in Lua it is `onDialog` /
`listen("dialog")` with `name`, `text`, `buttons` (`1:acceptlock, 2:cancel`) and
`bot:dialogReturn(name[, fields])`, all documented in `docs/scripting.md`.

**`Pathfinder::reachable` said "BFS over a bounded radius" and answered "walkable
and inside the square".** Every tile behind a wall came back reachable. It is a
real four-way flood fill now (four-way because that is the rule a walk step
obeys, and a radius in steps only means something counted along a path), with a
visited grid sized from the world. It has no callers in `src`, which is why the
lie survived; `Pathfinder.reachableIsAFloodFillNotASquare` is the check that
keeps it honest.

**The test world there is built with no item database on purpose.** The built-in
catalogue is a stub where stone (12) is passable, so with it loaded there is no
wall to test -- the same trap the walkability test hit in the D3D11 block. With
`items_ == nullptr`, `World::isTilePassable`'s conservative "non-air is solid"
default is what makes the column a wall.

Verified 2026-10-22 for this work: Debug and Release build with no new warning
(the `C4100` in `AutomationManager.hpp` and `C4244` at `Bot.cpp:2530` are older;
Release's post-build `sign-zephyr.ps1` still exits 1 without
`ARVC_PFX_PASSWORD`, which is environmental); **GameTests 176/176**
(`Bot.readsAndAnswersADialog` drives a real OnDialogRequest payload -- name with
its trailing bar, two text lines one of them colour-coded, two buttons -- and
pins the parsed name, the stripped and joined text, the button labels, the exact
`action|dialog_return` bytes, and that a newline in the name is refused;
`Pathfinder.reachableIsAFloodFillNotASquare` pins the start, a same-side tile,
one behind the wall and one outside the radius), UITests 19/19, ProtocolTests
29/29, SmokeTests 34/34, 0 failed in each; a Debug smoke run against a throwaway
`ZEPHYR_HOME` ran 196 frames and exited 0 with 0 `imgui-error`, 0 ERROR and
0 FATAL (the one WARN is the expected missing proxy password).
**Not verified: a live dialog** -- that needs a bot in a world with a lock or a
vending machine, i.e. a real login, so the unit case is the ceiling, the same
ceiling as every other login-path claim here. Nor has `bot:dialogReturn` been
called from a real script in a real session.

====================================================================
=Finished as of 2026-10-22 (the pathfinder is an A*, and a lock opens to its own
owner — read before touching `Pathfinder::find`, `World::isTilePassable`, or
`World::hasLockAccess`)

**The heuristic was a tenth of the right scale and negative on a diagonal.**
`Pathfinder::find` scored a step as `(dx + dy) + (14 - 2*10)*diagonal` — the
octile *shape* with the move costs dropped — so an orthogonal step was worth 1
against a real cost of 10, and every diagonal carried `14 - 20 = -6`. A negative
term is not a heuristic: A* degenerated to Dijkstra with an inadmissible bonus
and the 20000 node budget ran out on ordinary worlds. It is
`10*(dx + dy) - 6*diagonal` now (the same as `14*min + 10*diff`), which is Mori's
`src/astar.rs` and nxrth's `src/world/pathfind.cpp` to the letter. Measured on a
100x60 open world, `(0,0) -> (99,59)`: before, the budget was exhausted and it
returned `PATHFIND_FAILED`; after, 374 expansions and a 100 node path. The queue
also tie-breaks on the smaller `h` (Mori's `Ord`), and a diagonal needs **both**
orthogonals open (refuse when either is blocked), pinned by
`Pathfinder.doesNotCutACornerPastOneBlockedTile`.

**A lock's access list is parsed, and only that can open a permission tile.**
`tileExtra::kLock` read the access uids and threw them away, so the only
permission-friendly rule left was `tile.hasParent()`, which says a lock *exists*,
not that this bot is in it. `Tile::accessUids` keeps them, `World::setAccessUid`
holds the bot's own user id (set from the local `OnSpawn` and again after a world
load), and `World::hasLockAccess(x, y, uid)` resolves the tile's `parent` index
to the owning lock and answers owner-or-listed. Collision types 3/10/11 are now
`isOpenToPublic() || hasParent() || hasLockAccess(...)` — **additive on
purpose**: a walk refused locally costs a bot that could have moved while the
server is authoritative, and dropping `hasParent()` would have made every world
the bot farms less walkable than it was yesterday. A negative access entry is a
music tempo on the lock's BPM channel, not a user id, so it never matches.

Verified 2026-10-22: Debug and Release build with no new warning; GameTests
**174/174** (`World.aLockOpensOnlyForTheIdsItOwnsOrGrants` pins owner, listed,
stranger, no identity, the parent indirection and a plain tile), UITests 19/19,
ProtocolTests 29/29, SmokeTests 34/34; a Debug smoke run exited 0.
**Not verified: a live walk over a lock** — that needs a bot in a lock's world,
i.e. a real login.

====================================================================
=Finished as of 2026-10-22 (a live session now reads the server's own
end-of-session text — read before touching `Bot::handleServerText`,
`Bot::applyServerRefusals`, or `BotConnection::scheduleReconnect`)

**Every post-login `action|…` frame used to be written to the debug log and
nothing else.** `BotConnection::dispatch`'s `netid::Text`/`GameMessage` case did
exactly one thing — `log(Debug, "server said: …")` — so a ban, a maintenance
window, an update requirement or a token demand ended the session and the bot
still looked healthy: the socket closed, no state moved, and the user saw a bot
sitting in a world doing nothing. The live log is the evidence
(`%LOCALAPPDATA%\Zephyr\logs\zephyr.log`): post-login text frames really are
only `action|log`, `action|logon_fail`, `action|play_sfx`, and empties.

**The refusal is two frames, and only the pair says why.** The server sends
`action|log` carrying the phrase (`msg|` + the real sentence, with the ban
duration in it) and then `action|logon_fail`, on this server in *separate*
frames — the observed pair at `03:27:37.362` had no `msg|` in either, which is
why `classifyGameServerRefusal` is also fed the remembered `action|log` body.
Four rules came out of that and each is load-bearing:

- **`action|log` is remembered, never acted on alone.** "The server will go into
  maintenance in 5 minutes" travels on the same verb and is a warning; ending a
  healthy session for it is worse than ignoring it. Only `action|logon_fail`
  ends anything, and only a body the classifier recognises is worth remembering.
- **The verb set is the references', not invented.** GTBot-JS
  (`src/index.js`), SylphieJS (`engine/client.js` 1111-1150) and nxrth
  (`src/bot/bot_handlers.cpp` 346-410) all read `action|log` +
  `action|logon_fail` + `action|request_token`. **No reference contains
  `action|kick`**, so there is no kick branch; a kick shows up as a socket close
  with no verb, and guessing a cooldown for it would be a fabricated number.
- **The action runs on the tick thread, not the reactor's.** `handleServerText`
  is called from `BotConnection::dispatch`, i.e. from the reactor thread, and
  `BotConnection::disconnect` → `stop()` does `thread_.join()`. Disconnecting
  there joins the calling thread and dies. So the handler only records into
  `pendingRefusal_` / `tokenRefreshRequested_` under `serverTextMutex_`, and
  `Bot::applyServerRefusals` (top of `tick`, **before** the `startPaused` early
  return because it is session health, like the `EnteringWorld` timeout) applies
  it.
- **The policy is the one `start()` already has, not a second one.**
  `startStopped_` / `startCooldownUntilMs_` / `setLoginHold` with the same two
  clocks: the cooldown is monotonic `nowMs()`, the hold is `wallNowMs()`. So a
  mid-session ban is refused by the *next* `start()` with the same message a
  refused login produces, which is what stops the account being retried
  immediately — the behaviour the whole section 5.11 gate exists for. A bare
  `action|logon_fail` classifies as `rate_limited` (15 s), which is the right
  default: slow down, never retry at once.

**`action|request_token` is honoured once per session.** The server is saying the
session's ltoken is no longer accepted; nxrth re-runs its login there
(`reconnect_main(true)`) and a bot that ignores it keeps a session the server
will not serve. It is honoured as a full `reconnect()`, which renews the token
through the path that already exists (`BotConnection::connect`'s `tokenOnly`
branch calls `checktoken`). `tokenRefreshUsed_` is an `exchange`, and both it and
the pending refusal are cleared in `start()`, so the second request in the same
session logs "one reconnect per session" and does nothing. Honouring it twice
would be a reconnect loop, which is exactly the traffic pattern that gets an
account held.

**`scheduleReconnect` had a timer pile-up.** `pumpOnce` runs every 5 ms and the
socket stays `SocketState::Failed` until the scheduled timer closes it, so one
failure called `scheduleReconnect` on every pump: each call doubled the delay
(down to the 60 s cap within a few milliseconds, so the first real wait was
already the maximum) and added another timer, and the timers then all closed the
socket. A `reconnectScheduled_` exchange makes it one schedule per failure, the
delay now restarts at `settings_.reconnectDelayMs` on `start()`, and that is the
correct shape because the login storm it would produce is the ban vector, not a
cosmetic defect. It had never fired on this machine (0 `reconnecting in` lines in
the log), so this is a latent defect found by reading, not a live one.

**A live ban arrived as a console line, not as `action|logon_fail`, and the
socket closing moved nothing.** The 2026-10-22 session (`arvy`, 60 days, idle in
GM1AL) is the evidence: at 16:43:24 four `OnConsoleMessage` lines — "Warning from
System: You've been BANNED from Growtopia for 60 days", "The Ancients have used
Ban on <name>", "AUTO-BANNED BY SYSTEM" — went to `logGame` and nowhere else, and
from 16:43:35 `pump #N state=0` showed the socket had closed while the bot still
drew "in world GM1AL" for the next ten minutes. Three fixes, one per fact:

- **The console line is classified too.** `applyCallFunction`'s
  `kOnConsoleMessage` branch runs `classifyGameServerRefusal("msg|" +
  colorStripped(text))` on **server** lines only — player chat is parsed out by
  `parseChatInput` first, so a player typing "banned" cannot end a bot — and only
  a `stop` kind is recorded. Same classifier as `action|log`, so the ban's own
  words and duration are what the UI shows.
- **`BotState::Banned` exists.** A ban is not an `Error` to retry: its own
  enumerator (`toString` "banned"), `StatusKind::Error` in `botStateKind`, not
  busy in `UIAsync::botIsBusy`, not connected in `resolveProxyStatus`.
  `applyServerRefusals` also cancels automation, drops the world and clears
  players, because the world died with the session and the page kept drawing a
  map nobody could change.
- **A closed socket ends the session.** `pumpOnce` latches `connected_` and
  `sessionLost_` when the socket leaves `Connected` and publishes one
  `BotDisconnectedEvent(ServerClosed)`; `Bot::tick` consumes the latch and moves
  an online bot to `Error`. A latch rather than `!connection_.connected()`,
  because a fixture that never had a socket would otherwise be mistaken for one
  that lost it.

**What the log does not prove is the trigger.** Nothing the bot sent in the 83 s
before the ban was a tile action, a chat line or a drop — the session's only
`action|` traffic was `action|play_sfx`. The ban is the server's own automated
one ("AUTO-BANNED BY SYSTEM", "The Ancients have used Ban on <name>"), not a
moderator's, so the client cannot see why. One client-side trait worth knowing
before the next account: `GrowtopiaAuthenticator` mints a **fresh `rid`/`mac`/`wk`
per login** (`generateRid`/`randomMac`/`randomHex`), so the account presents
itself as a different device every session. Carrying one identity per bot is the
change to test, and it is unapproved.

Verified 2026-10-22 for this work: Debug and Release build, no warning from it
(the `C4244` at `Bot.cpp:2376` on `worldRetryCount_`, the `C4100` in
`AutomationManager.hpp` and the `C4701/C4703` in the vendored ENet are older);
**GameTests 169/169** (`Bot.endsTheSessionOnTheServersRefusalText` drives
`action|log` alone, then the ban pair, and pins that the hold is `banned`, its
end is 0, the state is `Banned` and `start()` refuses;
`Bot.endsTheSessionOnTheServersBanBroadcast` drives a player chat line that
mentions banning, then the server's own `Warning from System` line with its
colour codes, and pins the `banned` hold, the `Banned` state, the dropped world
and the refused `start()`; `Bot.honoursARequestForAFreshTokenOnce` pins that a
request becomes a login attempt), UITests 19, ProtocolTests 29, SmokeTests 34, 0
failed in each; Debug smoke run against a throwaway `ZEPHYR_HOME` ran 221 frames
and exited 0 with 0 `imgui-error`, 0 WARN (bar the expected missing proxy
password), 0 ERROR and 0 FATAL. **Not verified: this arriving from a live
server** — the account that would prove it is banned for 60 days, so the unit
case is the ceiling, the same ceiling as every other login-path claim here. Nor
is the socket-loss latch exercised by a test: it needs a socket to close.

**Same day, the same section's other half: one device identity per bot.**
`GrowtopiaAuthenticator::authenticate` minted a fresh `rid`/`mac`/`wk` on every
login (`:139`, `:236`), so one account arrived at the dashboard as a different
machine each session — the trait flagged above as the thing to test. The
authenticator already had `setIdentity()` (used by the provider-token path) but
`authenticate` overwrote whatever it was given. It now fills only what is empty
(same precedence rule as `validateProviderToken`), and
`BotConfig::clientRid/clientMac/clientWk` carry the identity through
`BotCredentials` into `BotConnection::connect`. `BotManager::create` generates it
once (`bot::ensureClientIdentity`, idempotent), `save` writes `client_rid`,
`client_mac`, `client_wk`, and `load` writes them back **once** when a bots.json
predates them, so the migration sticks instead of re-minting per launch.

**`auto-warp-loop` no longer rotates through three compiled-in worlds.**
`buildAutoWarpLoop` used `{"FARM", "BLAZE", "PENJORY"}`, which warps a bot into
worlds nobody configured. `BotConfig::rotationWorlds` is the list now, edited on
the Automation page's *World rotation* card (one world per row, seeded once per
bot like the chat spammer) and saved as `rotation_worlds`. The preset refuses
with `worlds` < 2 rather than failing on its first turn: a rotation of one world
is a warp to the world the bot is already in, which `Bot::warp` refuses every
time. The bot's own `config().world` is prepended when the list does not hold it.

Verified 2026-10-22 for these two: GameTests **171/171**
(`Bot.keepsOneDeviceIdentityAcrossSessions` pins the shape, the idempotence and
the partial-identity fill; `PresetLibrary.autoWarpLoopUsesTheBotsOwnWorldList`
pins the config list and the <2 refusal), UITests 19/19, ProtocolTests 29/29, SmokeTests 34/34; Debug and
Release build with no new warning;
Release's post-build `sign-zephyr.ps1` still exits 1 without
`ARVC_PFX_PASSWORD`, which is environmental and predates this. The bots.json
migration was run for real against a throwaway `ZEPHYR_HOME`: a bot written
without the three keys gained them on the first launch
(`client_rid 000000000000000018E0D2208EA14EE0`) and kept the identical values on
the second. **Not verified: that the server is happier with a reused identity** —
that needs a live login, and the account that would prove it is the banned one.
Nor is the *World rotation* card drawn: that needs a bot selected on the detail
page, which a smoke run never reaches.

====================================================================
=Finished as of 2026-10-22 (a Google sign-in now creates its bot, and the pane
reads frames — read before touching `GoogleSignIn::scrapeTokenFromPage`,
`pollForToken`, or `BotsPanel::performCreate`)

**A captured token was not enough to get a bot.** The pane would show the JSON
reply (the body reported was
`{"status":"success",…,"token":"<base64>","accountType":"google","accountAge":2}`),
the token was stored, and no bot appeared. Two independent defects produced that,
and each has its own fix:

- **The scrape only ever looked at the top document, once.** `scrapeTokenFromPage`
  ran `document.body.innerText` from the `NavigationCompleted` handler. A reply
  that lands in a **frame** (the web login posts its `validate` form from inside
  the page) leaves the outer document as the form, so the handler fires with no
  token in the body it reads — while the user is looking straight at the token in
  the pane. The probe is now `kPageTextProbe`: the visible text of `document` plus
  the `contentDocument` of every `iframe`, joined — `querySelectorAll('iframe')`,
  a `try` around each `contentDocument` because a cross-origin frame throws, and
  `innerText || textContent` because `innerText` is empty for anything not laid
  out. `kScrapeTimer` re-runs it every **400 ms** for as long as the pane is open,
  so the capture no longer depends on *when* or *where* the text appears.
  `scrapeTokenFromPage` returns immediately once the state is `Success`, and the
  timer dies with the window (`DestroyWindow` kills its timers), so the poll costs
  one `ExecuteScript` per 400 ms and nothing after the close.
- **Auto-create was gated on a field the flow does not need.**
  `!googleEmail_.empty()` was required, and a user who signs in entirely inside
  the pane (2FA, the account chooser, "Use another account") never types it. A
  captured token now creates the bot on its own, once per sign-in
  (`googleAutoCreated_`).

**The name order, and the key that follows it.** `performCreate` resolves the bot
name as Grow ID → the form's Google email → `BotManager::uniqueTokenBotName()`
(the same generated `token_bot`/`token_bot2` Token mode uses). The last step is
the one that makes auto-create possible without a name — a wrong-but-unique name
is better than refusing to create the bot the pane just earned, and the Grow ID
field is still there to name it properly.

The parked secret is re-keyed to that name. The capture can only key it by what
the form held at the time, so it wrote `ltoken.bot.<user>` or, with no Grow ID,
one shared **`ltoken.pending`**. `performCreate` now loads that entry and stores it
under `"ltoken.bot." + effectiveUser`, then erases the old one. **Without this move
two Google bots created with no Grow ID would overwrite each other's token**, and
the second would silently log in as the first account. When the store fails the
old key is kept, so a failed write is a duplicate key rather than a lost token.

The "captured -- type the Grow ID of the account signed into" line and the
"press Create bot" status are gone; both described a step that no longer exists.

**A browser bot had no `server_data` fallback, so a CDN block looked like a bad
token.** The first live run of this flow created the bot and then failed with
`BOT_LOGIN_FAILED: server_data returned HTTP 403 [status=403]`. The 403 was real
and environmental: `POST https://www.growtopia1.com/growtopia/server_data.php`
with this client's own agent, version and form — and even that host's `/` —
answered **403 Access Denied** (`errors.edgesuite.net` reference) from this IP
after a burst of logins, while `www.growtopia2.com` answered **200** with a
complete body from the same machine, same minute, same headers. So the block is
per **host and IP**, not version, agent, proxy or credential: bumping
`gameVersion` cannot fix it (5.59 is the accepted one; 5.61/5.63 get the same 403)
and neither can a header.

The defect is that only the two *handshake* paths knew about the alternate host.
`BotConnection::connect`'s provider-token and `tokenOnly()` branches called
`fetchServerData()` with its default argument, i.e. the primary alone, so the bot
a Google sign-in creates — `tokenOnly()` by definition — failed while a password
bot would have logged in. Both now call the new
`GrowtopiaAuthenticator::fetchServerDataWithFallback()`, which is the
primary-then-alternate pair that `fetchDashboardLinks` and `authenticate` had
open-coded twice; those two call sites use the helper as well, so the fallback
has one definition. `ProxyPanel`'s on-demand probe still calls the primary alone,
which is correct: it is measuring the proxy, and the result has to say what the
proxy did.

Retry cadence is unchanged and is worth knowing: `bots.auto_reconnect` retries a
failed start every 5 s, up to 60 s, and each of those costs one 403 against the
blocked host before it reaches the alternate. With the fallback the login
succeeds on the second attempt, so the storm does not form; without it, it did.

**Verified 2026-10-22:** Debug and Release both build, no new warning from this
work (the two `C4244` `xutility(5094)` warnings belong to `decodeScriptResult`'s
pre-existing wide→narrow copy); `node tools/check-google-token.mjs` passes 5/5
plus the `"token":"` adjacency assertion — it extracts `kPageTextProbe` from the
C++ and runs it against a fake DOM where the reply is in the top document, in a
same-origin frame, behind an empty frame, and beside a cross-origin frame whose
`contentDocument` throws, and checks the login form carries no token key. The
existing `node tools/check-google-chooser.mjs` is still 4/4.
**Not verified: a real Google sign-in in the pane** — that needs a live Google
account and WebView2, so neither the frame location of the live reply nor the
auto-create on a real account is proven. One sign-in settles both. The
`server_data` fallback is likewise unexercised by a test: the 403 is an
environmental state, and the evidence for the fix is the endpoint probe above
(same machine, primary 403, alternate 200) plus the code path being the same one
`authenticate` has always used.

====================================================================
=Finished as of 2026-10-22 (the Console paints the game's colour codes too, and
one row is still one row — read before touching `ConsolePanel`, `growtopiaText`,
or any log filter)

**The palette is no longer a bot-Logs-only feature.** `BotDetailPanel::drawLogs`
was the first caller and the Console page is the second; the engine pieces
(`src/Game/Text/ColorCodes.{hpp,cpp}`, `UIWidgets::growtopiaText`) did not move.
Two things had to change for the Console specifically, and each is load-bearing:

- **`ColorCodes::colorStripped(text)` is the one way to get the text a view
  actually shows.** The palette markup is not what the player sees, so a search
  over the raw record, a Copy of it, or an Export of it is wrong in the same way
  three times. `colorStripped` joins `colorRuns(...).text`. The Console's filter,
  `copyVisible()` and the Export path all call it; `BotDetailPanel`'s copy and
  both of its `logFilter_` sites do too. **A new filter that matches the raw
  record is a bug** — the string it searches contains backticks the user cannot
  see and cannot type.
- **`growtopiaText(text, base, maxWidth)` now takes a width and returns whether
  it cut.** A log table is one row per record, and the rich-text painter is
  hand-rolled, so a long message used to push the row taller. With a non-zero
  `maxWidth` it draws **one** line, clips with `...`, reserves the dots' own
  width before deciding (or the ellipsis lands on top of the last glyph), and
  returns `true` when it cut. `ConsolePanel` passes the message column's width
  and hangs the full text on a tooltip when the return is true — which is the
  reason the return value exists rather than the caller re-measuring. A zero
  width keeps the old wrapping behaviour, which is what the Logs view uses.

The palette table itself, the `colored` flag and the backtick rules are unchanged
and still documented in the AutoFarm block below; do not retune a value to taste.

Verified 2026-10-22 for this work: Debug and Release build clean with no warning
from it; **UITests 19/19** (the new `GrowtopiaText.aClippedMessageStaysOneRowAnd
ReportsTheCut`), **GameTests 164/164** (`ColorCodes.strippedIsWhatTheViewShowsAnd
WhatAFilterMustMatch`), ProtocolTests 29/29, SmokeTests 34/34, 0 failed; a Debug
smoke run against a throwaway `ZEPHYR_HOME` ran 203 frames and exited 0 with 0
`imgui-error`, 0 WARN, 0 ERROR and 0 FATAL.
**Not verified: a real game line with codes drawn in the Console** — that needs a
bot in a world, i.e. a real login, so the unit and widget tests are the only
evidence, the same ceiling as the Logs view.

====================================================================
=Finished as of 2026-10-22 (the world view scrolls, the bot-detail picture fits
the whole world, and players are drawn again — read before touching
`WorldCanvas`, `WorldPage::drawMap`, or `BotDetailPanel::drawWorld`)

**One knob drives both world views.** `WorldCanvasState::minTilePixels` is the
smallest tile size a caller will accept, and the draw resolves
`tile = clamp(max(fitTile, minTilePixels), 0, kMaxTilePixels)` where `fitTile`
is the scale at which the whole world fits the canvas. The two pages are the two
ends of that:

| Page | `minTilePixels` | Result |
| --- | --- | --- |
| World tab | `kMinTilePixels` (**4.0f**) | a readable floor; a world bigger than the view **overflows and scrolls** |
| Bot detail | **0.0f** | it shrinks until the whole world is inside the box, top to bottom |

The 4px floor is the reason a 200x150 world cannot be read on the World tab
(200x150 at 4px is 800x600 into a ~400x430 canvas), and 0 is the reason the
detail picture shows every row of a world that is taller than the window. Both
constants live in `WorldCanvas.hpp`'s `ui` namespace; nothing recomputes them.

**Scrolling is the wheel, and it is not a zoom.** With the map hovered
(`ImGui::IsWindowHovered()`), the vertical wheel pans vertically and
`Shift`/`ImGui::GetIO().MouseWheelH` pans horizontally; nothing else changes the
scale. The readout adds **`wheel scrolls`** only when the drawn world exceeds the
view, so a picture that fits does not advertise a control it does not need.

**The offset is clamped at the world's edges by one pure static helper.**
`WorldCanvas::scrolledOffset(offset, drawn, view)` returns the offset moved into
`[min(0, view - drawn) .. 0]` on one axis. It is a free function, not a lambda,
**because the canvas cannot be reached from any suite with a runner** —
`WorldCanvas.theScrollOffsetStopsAtTheWorldEdge` in `tests/UITests.cpp` pins the
arithmetic (clamps at both edges, no-ops when the world fits, moves when it does
not) without a window. `panX`/`panY` are documented as that clamped offset, not
as a free camera; without the clamp a wheel notches past the world edge lands the
bot's own tile off-screen and reads as a renderer bug.

**Two things were deleted because nothing had ever written them:** the
`zoomFactor` field, and `WorldPage`'s per-bot `Camera`/`cameraFor`/`cameras_`
(and its `<unordered_map>`). The *Fit* button is now *Recentre the map*: it
resets the pan and nothing else, and its tooltip says so.

**Players are drawn as their worn items again.** `WorldCanvas::drawCharacter`
composites the worn clothing slots back to front through `kDrawOrder`
(`back, ances, feet, pants, shirt, hand, face, hair, mask, necklace`), which is
the same order §5.7 records as **unverified** — no reference decodes it. Each
slot resolves through `AtlasTextures::acquireSprite(const ItemDefinition&, …)`,
i.e. the item's own base sprite, which is what a worn clothing piece is.

The marker is a **fallback, not the normal path**, and it has three stated
causes: `blocksOnly` mode, a player wearing nothing (an empty avatar), and a
sprite that is not resident yet. That last one matters and is legitimate:
**cosmetic atlases are not embedded** (only `tiles_pageN.rttex` are, and
`decode` falls back to those when `resolvePath` is empty). So a clothing item
whose `player_cosmeticsN.rttex`/`player_feetN.rttex` is not on disk draws the
stable-colour marker, and that is correct — not a failed avatar. Skin, hair
colour and face are **not invented**; the wire's `skinColor`/`hairColor` are not
applied to anything.

**A live bot reported `bot 128, 128` in a 100x60 world, drew no character and
refused every click with "path start is outside the world" — one defect, and it
was `kSetCharacterState` (0x14).** That case read `jump_count` and
`animation_type` as tile coordinates (`* 32`), so two bytes of `0x80` became
tile 128,128, which is outside a 100x60 map: `inView` skipped the character in
`WorldCanvas::drawMap` and `Pathfinder` refused the click's start. The packet is
**mod state, never a position**: Mori (`src/bot/core.rs` SetCharacterState) and
GTBot-JS (`src/client.js:1122`) both do `jump_count - 126` / `animation_type -
126` for a length and keep `value` as the local hack type, and neither derives a
position from it. The case is now an explicit no-op that says so; positions come
from `State` (0x00) and `OnSetPos` only.

Two bounds checks were added with it, because a stored out-of-world tile disables
the whole page rather than looking wrong: `Bot::updateLocalPosition` drops it, and
the `kState` case drops it **before** `players_.updatePosition`, which cannot
refuse one afterwards. Both log at debug with the tile and the world size.
`Bot.dropsAPositionThatLandsOutsideTheWorld` pins all three: the 0x14 bytes write
nothing, an out-of-world `State` leaves the position alone, and an in-world `State`
still lands.

**Measured on a capture, at 760x480 and 1000x640, through the throwaway
`tools\worldview` diagnostic** (it draws the real `WorldCanvas` + `AtlasTextures`
+ real `items.dat`; it is not part of the solution):

- `WORLDVIEW_MIN_TILE=0`, 760x480, world 200x150: readout
  `tile 1px world 200x150 click to walk` — **no** `wheel scrolls`, the whole
  world inside the box with black margins above and below, `45009/45009` layers
  real sprites, 0 flat blocks.
- `WORLDVIEW_MIN_TILE=4`, 760x480: readout `x 99 y 72 tile 4px world 200x150
  wheel scrolls click to walk`, the world filling the canvas edge to edge.
- Same, then posted `WM_MOUSEWHEEL`: the view moved (grass line and both
  players shifted, the hovered tile readout went `y 72` -> `y 46`), and 3, 20 and
  40 notches all land at `y 46` — **the clamp stops at the world edge**.
- `WORLDVIEW_MIN_TILE=16` with `WORLDVIEW_ASSET_ROOT=%LOCALAPPDATA%\Growtopia`
  (which holds `cache/game/player_cosmetics4.rttex` and `player_feet16.rttex`):
  the dressed guest draws **composited clothing sprites**, the undressed local
  player draws the grey marker with the white accent ring and its name. One
  capture proves both paths.

Two capture traps, both already in §1 and both hit again here: the tool must call
`SetProcessDPIAware()` before reading rects (at 150% the client rect comes back
virtualised), and the OS cursor must be parked with `SetCursorPos` before posted
input, because GLFW reads the cursor every frame and a posted
`WM_MOUSEMOVE` does not move it — an unparked cursor also leaves a tile tooltip
sitting over the players. `WM_MOUSEWHEEL` needs `wParam = delta << 16` and
**screen** coordinates in `lParam`.

Verified 2026-10-22 for this work: Debug and Release build with no warning from
it; **UITests 18/18, GameTests 163/163, ProtocolTests 29/29, SmokeTests 34/34**,
0 failed; a Debug smoke run against a throwaway `ZEPHYR_HOME` ran 313 frames and
exited 0 with 0 `imgui-error`, 0 WARN, 0 ERROR and 0 FATAL.

Re-verified after the `0x14` position fix (same day): Debug and Release build with
no new warning, **GameTests 165/165** (`Bot.dropsAPositionThatLandsOutsideTheWorld`
is the new case), and a Debug smoke run ran 194 frames and exited 0 with
0 `imgui-error`, 0 ERROR and 0 FATAL. **Not verified: the World tab after the
fix**, which again needs a real login.
**Not verified: any of this inside `Zephyr.exe`** — reaching the World tab's map
or the bot-detail Overview needs a bot in a world, i.e. a real login, so the
WorldViewTest window and the unit test are the only evidence. The avatar layer
order is still unconfirmed (§5.7); fix the order, not the slot mapping, and only
against a screenshot of a real player.

====================================================================
=Finished as of 2026-10-22 (the AutoFarm Settings card, and a world parser that
accepted a short tile map — read before touching `AutoFarmTask`, `reachGrid`,
`World::parse`, or anything that scans tiles around a bot)

**The Automation → AutoFarm tab is a settings card, and `Enabled` is a real task
toggle.** `AutoFarmTask` (name `auto-farm`, `Bot/Automation/Presets.{hpp,cpp}`) is
one **composite** task, because `AutomationManager` runs a single task at a time:
it drives a `FarmingTask` plus an optional `AutoCollectTask` from one `update()`.
The collector is installed inside `update()` only while
`bot.config().autoFarm.autoCollect && bot.hasWorld()`, and dropped when the switch
goes off, so the switch is behaviour and not a label. `restartable()` is false: a
task the user stopped must not be silently re-queued by the manager.

- The UI reads `automation()->hasTaskNamed("auto-farm")` for its `running` state
  and toggles with `cancelTaskNamed` — it never holds a `shared_ptr` to a task the
  queue may already have completed and erased.
- Everything under `Enabled` sits in `BeginDisabled(!running)`, and `running`
  needs a bot **in a world**: with no world the toggle refuses with a warning
  (`the bot needs to be in a world`) and queues nothing, and the switch stays OFF,
  because it is derived from the queue rather than from the click. A switch that
  said "on" for a farm that is not running would be the whole bug in miniature.
- `toggleSwitch` and `reachGrid` multiply their hand-painted colours by
  `ImGui::GetStyle().Alpha` so `BeginDisabled` actually dims them; a widget that
  paints its own geometry is not dimmed by ImGui for free.

**The range ring is Chebyshev, capped at 5.** `reachGrid` gets a 9x9 cell list
built with `chebyshev = max(|row-4|, |col-4|)`, `lit = chebyshev < radius`, and a
click sets `clamp(chebyshev + 1, 1, 5)`. `AutoCollectTask`'s range check uses the
same rule (`tileChebyshev`), and `CollectProfile::fromJson` clamps the radius to
1..5 — it used to accept up to 12, which a 9x9 ring cannot express. A diagonal
tile one step out is `chebyshev 1`, not `sqrt(2)`, which is the difference between
collecting it and never collecting it.

**Measured off a capture, because the two candidate rules look alike at 150%:**
radius 3 lights **25 cells in a 5x5 square** with the anchor glyph on the centre
cell; a Euclidean circle of the same radius would light 21. Two facts make a naive
pixel counter lie: the ring's **row pitch is 28px and its column pitch 24px**, and
its origin **moves with the page child's scroll**, so a script must locate the grid
rather than assume a fixed origin. The anchor cell carries a dark icon, so a
single centre pixel reads the middle cell as unlit — sample a patch.

**The AutoCollect sub-tab is gone; the Automation row is `AutoFarm`, `AutoPlant`,
`AutoFishing`.** Collecting was already one switch and one radius on the AutoFarm
card, so the sub-tab was a third copy of the same two controls. It held one thing
nothing else said — that a full bag stops collection except for gems and essences
— and that sentence moved to the AutoFarm card as a muted line under the two
ignore switches it explains. The collect half of this used to be `case 2` of the
sub-tab switch; the indices shifted, so `drawAutoPlant` is `case 1` and the
fishing empty state is `case 2`. `automationTab_` is session state only, so a
stale index cannot outlive the run. `drawAutoCollect` and its declaration are
deleted; `collectStatus_`/`collectStatusKind_` stay because the Overview card
still writes and reads them.

**`World::parse` accepted a tile count below `width * height`, and that is a read
out of bounds.** `World::inBounds()` trusts `width_`/`height_` while `tile()`
indexes `tiles_`, so a payload declaring 24x24 with fewer records left every
in-bounds coordinate reading past the end of the vector. It showed up as an MSVC
`vector subscript out of range` assertion inside a **farm's radius scan**, which is
the first code in the tree to read tiles of a world whose map was short — so it
read as a farming bug for a while. The parser now requires
`tileCount == width * height`, which is the rule `World::fromJson` has always
enforced. `World.rejectsMalformedPayloads` pins the below-size case next to the
above-size one. The `CollectingBot` test fixture was itself an instance of the
bug: it declared 24x24 with tileCount 0 and read as a valid world; it now writes
the real 24x24 map.

Two techniques worth keeping. The assertion dialog blocks a test binary, so
stdout is buffered and worthless: `_CrtSetReportMode(_CRT_ASSERT,
_CRTDBG_MODE_FILE)` + `_CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR)` in the
harness turns it into an unbuffered stderr line, and a marker before each case
names the test that died. And a `sys.stderr`-free way to bisect the crash site is a
`fprintf(stderr, ...)` at each step — revert them all before committing; there is
none left in the tree.

**Growtopia's own text colour codes are drawn as colours** (owner request,
2026-10-22). `Game/Text/ColorCodes.{hpp,cpp}` holds the client's 27-code palette
(`colorCodeRgb`), the splitter (`colorRuns`, returning `{text, rgb, colored}`) and
the alphabet that tests walk (`colorCodeAlphabet`); `UIWidgets::growtopiaText`
paints a string with it. It lives in the engine because the table is a fact about
the game — a script or a future renderer wants the same one — and it knows nothing
about ImGui.

Four rules, each of which was a decision:

- **A backtick plus a palette character starts a run and is not text.** `` `` `` is
  one literal backtick, and a backtick followed by anything else is literal too,
  because the client only consumes codes it knows; swallowing an unknown one
  would eat a character the player typed.
- **A run carries `colored`.** Text the server did not colour keeps the caller's
  own colour, which is what stops a `Warn` line from being forced to white just
  because it happens to contain one code.
- **The wrapping is hand-rolled, and that is the load-bearing part.** ImGui has no
  rich text, and a run drawn with `TextWrapped`/`AddText` wraps against *its own*
  start, which indents every continuation line under it. `growtopiaText` walks the
  runs with `ImFont::CalcWordWrapPosition` and one `AddText(font, size, pos, col,
  begin, end)` per slice, hard-breaks on `\n`, eats the blank after a soft wrap,
  and lets a slice overflow when not even one word fits — which is what the font's
  own wrapper does rather than looping.
- **Copy strips the codes.** The button's stated contract is "copies exactly what
  the view shows", and the view no longer shows the markup, so it joins
  `colorRuns(...).text` per record.

The palette is the client's own and was supplied by the owner. A value in it that
disagrees with the game is a lie told in 8-bit; do not retune one to taste. It is
applied in `BotDetailPanel::drawLogs` and, since 2026-10-22, in the Console page's
message column (see the head block). `Bot::logGame` writes into
`gameLogRecords_` and never forwards to the shared logger, so a *game console*
line is not itself in the Console view — but anything that does reach it can
carry codes (a script `log()`, a world or player name), which is why the Console
paints through the same function instead of printing the record raw. Player and
world names in the other panels can still carry raw codes — deliberately not
touched outside the two log views.

A `[` in the log prefix can read as a tofu box in a 4x nearest-neighbour zoom. It
is not a missing glyph: the base faces are added with `nullptr` glyph ranges
(ImGui's default `0x20..0xFF`) and Cascadia Code has U+005B (glyph 1866). It is
the bracket's own shape at that size, so do not "fix" it by adding a range.

Verified 2026-10-22 for this work: `ColorCodes.*` (5 cases in GameTests —
palette spot values, alphabet completeness and non-codes, run splitting,
plain text staying uncoloured, and doubled/unknown/trailing backticks including
the `` `wDIJPUSI`` `` name from a capture); **GameTests 163/163** (158 + 5),
UITests 17, ProtocolTests 29, SmokeTests 34, Debug and Release both clean with no
warning from this work; a Debug smoke run against a throwaway `ZEPHYR_HOME` ran
313 frames and exited 0 with 0 `imgui-error`, 0 WARN and 0 ERROR. The colours
themselves, the codes being gone from the text and a long line wrapping with its
colour continuing after the wrap were read off the window through one temporary
injected record, which was reverted — nothing is left in the tree.
**Not verified: real game text with codes**, which needs a bot in a world, i.e. a
real login.

Verified 2026-10-22: Debug and Release solutions build with no warning from this
work; **GameTests 158/158** (four consecutive runs), UITests 17, ProtocolTests 29,
SmokeTests 34; a Debug run against a throwaway `ZEPHYR_HOME` with
`ZEPHYR_DEV_BYPASS_GATE` loaded a seeded bot, drew the card and shut down with 0
`imgui-error`, 0 WARN, 0 ERROR. Drawn and read off the window: `Enabled` first and
off, `AutoCollect` on and dimmed, the ring at radius 3 with 25 lit cells, `Ignore
Gems`/`Ignore Essences` dimmed, the no-world warning, and a click on a ring cell
while `Enabled` is off leaving `collect_range_tiles: 3` in `bots.json`. The
Automation row draws three sub-tabs after the deletion (`AutoFarm`, `AutoPlant`,
`AutoFishing`), with the full-bag sentence on the AutoFarm card.
**Not verified (each needs a bot in a world, i.e. a real login):** `Enabled` on
queuing the farm and un-dimming the card, a ring click changing the radius, and
the two ignore filters suppressing a real collection.

====================================================================
=Finished as of 2026-10-21 (the license gate sizes itself to its card, and the
"double border" was the keyboard nav ring — read before touching `LoginView`,
`fitGateToCard`, or any script that screenshots or types at the gate)

**The gate window grows to fit the card.** A fixed 460x360 logical gate is tall
enough for the idle card and too short the moment `LoginState::error` adds the
banner — and taller again when its *Details* expander opens — which cut the
banner off at the bottom. `LoginView` publishes `requiredHeight()`: the card
height built from the same tokens as the draw, measured against the banner's
**target** height rather than the animated one (an animated height would make the
window chase its own fade for the first frames), plus the title bar and one
`spaceSm`. `UIManager::fitGateToCard()` grows the OS window to that height.

Three properties are load-bearing:

- **It runs after `presentFrame`, never inside the ImGui frame.** A
  `glfwSetWindowSize` mid-frame moves `io.DisplaySize` under the layout that was
  just built, so one frame draws at the old size and the next at the new one — a
  visible one-frame stretch. The gated branch of `renderFrame` presents, fits,
  then returns.
- **Grow only.** Shrinking on every keystroke would resize the window while the
  user is typing, and a window that only grows cannot oscillate. It is capped at
  90% of the monitor work area, and the min/max size limits are widened to the
  target *before* `glfwSetWindowSize`, or GLFW clamps the resize back to the old
  limits.
- **It re-centres after growing**, through the same `centerOnWorkArea` as
  startup, so the card does not drift toward the bottom edge.

Measured here (150% scale, 690x540 default): idle `690x540`, one network-error
banner `690x644`, banner with *Details* open `690x796`. The 90% cap is not
reached on this machine (work area ~1040 physical px), so the clamp path is
unproven by a live run.

**The "double border" on the license field is the ImGui keyboard nav ring, not a
border.** Since 1.93 `ImGuiCol_NavHighlight` is an **alias of
`ImGuiCol_NavCursor`** (`imgui.h`: `ImGuiCol_NavHighlight = ImGuiCol_NavCursor`),
and `UITheme.cpp` sets that cursor twice — opaque `accent` for the modern name,
then `accent` at 0.45 for the legacy one. The second write wins because it is the
same enum, so a focused `InputText` drew a translucent rounded rect one pixel
outside its own frame, which reads exactly like a double border. The fix is local
to that one widget (`PushStyleColor(ImGuiCol_NavCursor, transparent)` around the
license `InputText`, `PopStyleColor(8)`); the nav cursor stays on buttons. Do not
"fix" it by deleting the 0.45 line — that changes every other widget's focus
ring — and do not re-add a border there.

**Two testing traps, each of which produced a false report:**

- **A non-DPI-aware capture tool says the gate is 460x360.** This machine runs at
  150%, so the real window is 690x540; a PowerShell process that never calls
  `SetProcessDPIAware()` sees the virtualised size, and `PrintWindow` crops the
  bitmap to it. That looked exactly like a clipped banner. Call
  `SetProcessDPIAware()` (or `SetProcessDpiAwareness(2)`) before `GetClientRect`,
  and treat 460x360 as a capture bug until proven otherwise.
- **`SendKeys` and `mouse_event` need foreground focus the app does not reliably
  hold under a script.** Two runs typed nothing while reporting no error, and
  the user's own keystrokes landed in another window. Post to the GLFW window
  instead: `WM_CHAR` per character, `WM_KEYDOWN`/`WM_KEYUP` with `VK_RETURN`
  (`lParam` `0x001C0001` / `0xC01C0001`) for Enter, and `WM_MOUSEMOVE` then
  `WM_LBUTTONDOWN`/`WM_LBUTTONUP` with `MAKELPARAM(clientX, clientY)` for a click.
  GLFW's window proc feeds those into the same callbacks a real message would and
  ImGui cannot tell the difference. Post the move before the click, or ImGui's
  hover position is still stale.

====================================================================
=Finished as of 2026-10-21 (the license gate is a flat panel — read before
touching LoginView, LoginTokens, fitGateToCard, or any script that captures
the gate)

**The gate is now one flat near-black panel with a single hairline.** The
gradient logo tile, the accent bar, the halo, the outlined secondary buttons and
the shake animation are gone. The composition is wordmark -> subtitle ->
"License key" label + one field -> full-width light primary button -> optional
"Extend with a key" link -> optional inline error -> status line under the card.
Every number and colour lives in `src/UI/Login/LoginTokens.hpp`; there are no
literals in the draw code. The palette is the app's graphite one (`#050506`
window, `#0A0A0C` panel, `#1C1C20` hairline, `#F2F2F6` text, muted `#8C8C96`,
danger `#F43F5E`), and the only colour on screen is a status colour.

**The error block is type, not a red box.** A red warning glyph, the title, and
text links: `Try again` (network errors) and `Details` / `Hide details`. The
details inset is a `#040405` rounded box with mono text and a `Copy` link. There
is no filled red panel, no banner background and no shake. `measureErrorBlock`
and `drawErrorBlock` **must use the same link row height** (`t.linkHeight * s`):
the old measure used `GetTextLineHeight() + spaceXs`, which is ~15px shorter at
150% DPI, so the animated clip cut the bottom off the action row while the
window refused to grow. If the links look sliced, check that height first.

**The busy button is one centred group, not a label plus an ornament.**
`drawLoginButton` passes a transparent label to `ImGui::Button` and paints the
spinner and `Activating...` itself, together, from `groupX`:
`radius*2 + gap + labelWidth` is the group width, centred in the button. Handing
the label to Button would centre the text on its own and put the spinner on the
first letter — the original "spinner nempel sama huruf A" report. `radius` is
`6.5*s`, `gap` is `spaceSm*s`, the arc is 2.8 rad with a faint full track
(0.20 alpha), and the whole group is within ~2px of the button centre. Typing
and Enter still go through the real `LoginController`; only the paint is
custom.

**The status line lives under the panel, not inside it.** `drawServerFooter` is
called at `cardMax.y + gapFooter`; its block (`gapFooter + footerH`) is always
part of the centred block and of `requiredHeight_`, **including while the
status is Unknown**. That is what keeps the form still when the first attempt
turns Unknown -> Checking: the line appears in space that was already reserved,
instead of growing the card under the field. For Unknown the function draws
nothing but still returns the line height. Online is a neutral grey dot;
warning yellow is Checking; red is Unreachable.

**Measured at 150% DPI (the default 690x540):**

| State | Window |
| --- | --- |
| idle, checking, busy | 690x540 (no resize) |
| network error | 690x654 |
| error + Details open | 690x815 |

`fitGateToCard` still runs **after** `presentFrame`, never mid-frame, grows only,
widens the GLFW size limits before `glfwSetWindowSize`, and re-centres through
`centerOnWorkArea`; the 90% work-area cap is the ceiling. The new card is taller
than the old one in the error state only because the title wraps to two lines;
the details block is what makes 815.

**The global `FrameBorderSize` turns a text link into an outlined button.** The
theme gives every framed widget a 1px border, so `ImGui::Button` used as a text
link drew a rounded outline that read exactly like the secondary buttons this
redesign removed. `textLink` pushes `ImGuiStyleVar_FrameBorderSize, 0` (and the
primary Activate button does too, because a border on its light fill reads as a
second edge). Hover is a label colour change plus a 1px underline only; there is
no hover fill pill. The first error action starts at `textX - spaceXs*s` so its
label, not its hit padding, lines up with the error title above.

**Two traps in the capture script, each of which faked a UI bug:**

- **A posted `WM_MOUSEMOVE` does not move ImGui's mouse.** The GLFW backend
  reads the OS cursor (`glfwGetCursorPos`) every frame, so a click posted with a
  client-coordinate `lParam` still lands wherever the real cursor was. Move it
  with `ClientToScreen` + `SetCursorPos` first, then post the button messages.
  Without this, a click aimed at `Details` selected the license field instead
  (the card-wide "click to focus" handler saw a click at the old cursor and did
  its job), which is easy to misread as broken link hit-testing.
- **`WM_CHAR` needs the window foregrounded.** Posting characters without
  `SetForegroundWindow` + `SetFocus` produced no text at all; once focused, one
  `WM_CHAR` per character lands. The error title wraps to two lines, so the
  action row is ~30px below where the first line suggests — clicking the title's
  first line just hits the card background.

A stable busy state is a `TcpListener` on `127.0.0.1:8787` started but never
accepting; stopping it produces the `SOCKET_CLOSED` / `LICENSE_SERVER_UNREACHABLE`
error. The gate must run with `ZEPHYR_DEV_BYPASS_GATE` unset and a fresh
`ZEPHYR_HOME`; Debug only, because Release demands elevation.

**Verified 2026-10-21:** Debug and Release both build; `UITests` 17/17
(`LoginView.aClickOnTheLoginButtonStartsASignIn` included); a Debug run against a
fresh `ZEPHYR_HOME` with the gate **not** bypassed drew idle, focused, busy,
unreachable and details states, resized `690x540 -> 690x654 -> 690x815`, and shut
down with 0 `imgui-error` and only the two expected `[WARN]` lines from the
deliberate license-server failure. **Not verified:** the `expiredPrior` "Extend
with a key" link and the Online status in the new composition (both need a real
license), and the gate has not been run on a GPU-less VPS since the redesign
(the D3D11/WARP path itself is unchanged and was proven on both adapters).

====================================================================
=Finished as of 2026-10-21 (D3D11 + WARP, a Windows-only tree, and the local
proxy subsystem deleted — read before touching the renderer, a vcxproj link
line, or anything that used to listen on 127.0.0.1:18080)

**The renderer is D3D11, and WARP is the target rather than a consolation
prize.** The product is sold to people on Windows VPS with no GPU, where a
hardware device request *fails* rather than degrading by itself, so
`UIManager::createRenderer` asks for hardware first and then
`D3D_DRIVER_TYPE_WARP`. WARP is Microsoft's software rasterizer and ships with
Windows 8 / Server 2012 and later, so it is present exactly where a GPU is not.
`D3D11_CREATE_DEVICE_DEBUG` is deliberately **not** requested: that flag needs
the optional Graphics Tools feature and fails device creation outright without
it, so a Debug build that only ran on machines with the SDK debug layer would be
worse than no debug layer.

What changed, each load-bearing:

- `vs\ImGui.vcxproj` compiles `imgui_impl_dx11.cpp` instead of
  `imgui_impl_opengl3.cpp`, and `d3d11.lib;dxgi.lib;gdi32.lib` are on the link
  line of every project that links ImGui (six vcxproj sites). `D3DCompile` needs
  `d3dcompiler.lib`, which the backend pulls in with its own
  `#pragma comment(lib, "d3dcompiler")` — no vcxproj change for it.
- **GLFW runs with `GLFW_CLIENT_API = GLFW_NO_API`.** Without that hint GLFW
  initialises WGL and loads `opengl32.dll` for a context nothing draws with.
  `dumpbin /dependents build-vs\x64\Release\Zephyr.exe` lists `d3d11.dll` and
  `D3DCOMPILER_47.dll` and **no** `opengl32.dll`; repeat that check after
  touching the window or the backends.
- `UIManager` owns the device, the swap chain and the render target view
  (`createRenderer`, `resizeBackBuffer`, `presentFrame`, `releaseRenderer`).
  `presentFrame` binds the RTV, clears it, calls
  `ImGui_ImplDX11_RenderDrawData` and presents with sync interval 1. It sets no
  viewport: the backend does that itself and saves/restores the device state
  around the draw.
- `AtlasTextures` creates one `ID3D11Texture2D` per atlas and hands the
  **shader resource view** to ImGui as the `ImTextureID`. The cache still owns
  the lifetime, exactly as it owned the `GLuint` before.
- `WorldCanvas` installs a **nearest-neighbour** sampler through the draw
  callback (`DrawCallback_SetSamplerNearest`), because the backend's default is
  linear and the pixel art would blur.

**The ordering trap is the same one the OpenGL build had, with a different
name.** `UIManager::shutdown` calls `atlas_.clear()` **before**
`ImGui_ImplDX11_Shutdown()`: the cache owns the views and the device has to
still be alive to release them. `ResizeBuffers` likewise only runs once every
back-buffer reference is gone — `resizeBackBuffer` releases the RTV first.

Verified on both paths:

- The app boots with `renderer ready (D3D11, 690x540)` and shuts down cleanly
  with 0 WARN / 0 ERROR / 0 `imgui-error` in the log.
- `vs\WorldViewTest.vcxproj` — the diagnostic that draws the real `WorldCanvas`
  and `AtlasTextures` outside the app — reports `D3D11 adapter: AMD RadeonT
  610M (vendor 0x1002)` on this machine and, with `WORLDVIEW_FORCE_WARP=1`,
  `Microsoft Basic Render Driver (vendor 0x1414)`. **Both runs draw 789/789 real
  sprites and 0 flat blocks**, with `19 resident, 0 failed` in the texture cache,
  so the D3D11 upload path and the ImGui hand-off are proven on the GPU-less
  path too — the one that could not be exercised before. The adapter line goes
  to stdout, so redirect it where there is no console.

**The tree is Windows-only now.** `CMakeLists.txt`, `src\CMakeLists.txt` and
`tests\CMakeLists.txt` are deleted: the `cmake/` module directory was already
absent, so `cmake -S . -B build` could not configure, and no module defined
anything the VS build lacks. The POSIX branches inside `src` are gone (~690
lines across 18 files); `#if defined(_WIN32)` guards with no other branch went
with them, while compound guards (`&& defined(ZEPHYR_HAVE_WEBVIEW2)`,
`&& defined(ZEPHYR_REQUIRE_ELEVATION)`) stay. Nothing in `src` mentions
`__linux__`, `__APPLE__`, `unistd.h`, `sys/socket.h`, `poll.h`, `/proc` or
`machine-id` any more. `vcpkg.json` stays, because MSBuild reads it through
`VcpkgEnableManifest`. The vendored `third_party\*\CMakeLists.txt` are untouched
(those projects are built by `vs\*.vcxproj`).

**`ZEPHYR_SOURCE_DIR` must not end in a backslash.** Four runners defined it
as `"$(ZephyrRoot)"` and `ZephyrRoot` ends with `\`, so the backslash escaped
the closing quote of the C++ literal: the macro arrived with a quote glued to
its tail and every path built from it was wrong. It surfaced as
`CoreTests.UiSources.noPanelPassesAStringBufferToImGui` failing on a directory
that exists. Every runner now uses
`<ZephyrRootNoSlash>$(ZephyrRoot.TrimEnd('\').Replace('\','/'))</ZephyrRootNoSlash>`
and passes `ZEPHYR_SOURCE_DIR="$(ZephyrRootNoSlash)"`. A trailing forward
slash inside a string literal is harmless; a backslash is not.

**The local MITM/capture proxy is deleted, not disabled.** `src\Proxy\*` (nine
classes, 18 files: `ProxyManager`, `ConnectionManager`, `HttpProxy`,
`HttpsProxy`, `TcpProxy`, `MitmManager`, `PacketInterceptor`, `PacketFilter`,
`HostRedirector`), `UI\Panels\PacketPanel`
and `UI\Components\PacketDetail` are gone, and so is everything that existed
only for them: `Feature::{Proxy, Mitm, PacketInspector}`, `EventType::Proxy*`
(30-35), `Storage::certificatesDir`, `PanelContext::listSection`, the
`proxy.http_*` config keys and the `Packet` sub-tab of Logs. `Page::List` is now
players-only.

It went rather than merely being switched off because **no bot ever used it**:
bot traffic leaves through its own SOCKS5 proxy (`Bot::applyConfiguration` →
`BotConnection::connect`), and the interceptor only ever saw traffic a *user*
had pointed at Zephyr by hand. It also opened an HTTP listener on
`127.0.0.1:18080` on every launch, which is why the log carried an
`HTTP proxy listening` line even for someone who had configured no proxy at all.
A view of a bot's *own* packets does exist and is the thing to extend:
`BotConnection`'s `PacketSink`, surfaced as the `Packets` sub-tab of Logs.

What remains is the **outbound** SOCKS5 path, a different subsystem and
untouched: `Bot\ProxyPool`, `Bot\ProxyHealth`, `Network\Socks5UdpRelay`,
`Network\Socks5` and the Proxy page that drives them. `proxy pool: 0 entries
(sticky)` in the startup log is that pool, not a listener.

**All six suites pass on this machine, 2026-10-21.** UITests 17, GameTests 156,
ProtocolTests 29, SmokeTests 34, CoreTests 40, LicenseTests 23 — 0 failed in
every one. **GameTests is 158 as of 2026-10-22** (the two new AutoFarm cases);
the other five were not re-run that day except the four that have runners:
UITests 17, GameTests 158, ProtocolTests 29, SmokeTests 34, all green on
2026-10-22 after the `World::parse` change. CoreTests and LicenseTests had never
been run here, because
`vs\ZephyrTests.vcxproj` builds nothing; they were run through a throwaway copy
of `vs\ProtocolTests.vcxproj` with the source file swapped, which is the
documented way (see §1), and deleted again afterwards.

The three GameTests failures that had been recorded as pre-existing are fixed,
and only one of them was a code defect:

| Case | What it really was |
| --- | --- |
| `World.walkabilityFollowsCollisionType` | **Stale test.** `ItemDatabase::loadBuiltIn` is a stub for the panels and carries no `collisionType`, so item 12 is passable there, while the test asserted stone blocks. It now pins both real rules: passable with the stub, and solid for a non-air tile when the world has **no** database (`isTilePassable`'s conservative default). |
| `AssetLocator.candidateRootsAreRealPlatformPaths` | **Stale test.** It required every candidate to name "Growtopia", but the first candidate is deliberately the executable's own directory (the portable `exe` + `items.dat` layout). It now asserts that the first entry *is* `executableDirectory()` and that every other one names Growtopia. |
| `AsciiWorld.drawsPlayersOverTheTerrain` | **Real bug, fixed.** `renderAsciiWorld` labelled the n-th other player with `otherPlayerGlyph(frame.players.size() - 1)`, which counts the local player, so the first other player was `b`; and when another player was visited before the local one the subtraction underflowed on `size_t`. It now counts other players only. |

Two SmokeTests cases were stale and are corrected too:
`LuaScript.sleepResumesThroughStep` expected `Running` where
`refreshFinishedState()` documents `Stopped` for a script with nothing left to
do, and
`LuaManager.forwardsThePrdEventsToAScriptThatOnlyDefinesHandlers` used
`bus.publish()` although `attachToBus` subscribes **deferred** — it now publishes
deferred and drains, which is what `Application::tick` does.
`LicenseTests.aRefusedHeartbeatStopsTheLicense` expected the reason `"expired"`
when the fake server had said `"revoked"`; the service passes the server's own
token through on purpose.

====================================================================
=Finished as of 2026-10-21 (the bot detail page is a card grid, and the UI
suite can finally be run — read before touching `beginCard`, `toggleSwitch`
or `BotDetailPanel::drawOverview`)

**A UI suite runs on this machine now.** `vs\UITests.vcxproj` (new) is the
missing third runner: same shape as `vs\GameTests.vcxproj`, plus `ZephyrUI.lib`,
`imgui.lib` and `glfw3.lib` on the link line.

```powershell
& "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" `
  'vs\UITests.vcxproj' /p:Configuration=Debug /p:Platform=x64 /m:4
.\build-vs\x64\Debug\UITests.exe          # 17 passed, 0 failed on 2026-10-21
```

One case was **stale, not failing**: `TextField.aValueLongerThanTheBufferIsTruncatedOnEdit`
still pinned the 256 byte field buffer that `kFieldBuffer` was raised from (4096)
when a pasted provider token record started being truncated. It is corrected to
the real bound. The three new cases are the ones worth knowing about: two cards
side by side, a four-card grid making two rows and two columns, and a card drawn
inside an ImGui table cell.

**`beginCard` is a content-sized child window, not a group with a rect drawn
behind it.** `UIWidgets::beginCard(id, title, width)` gained an optional `width`
(0 = fill). Three properties came out of the change and each is load-bearing:

- `GetContentRegionAvail()` inside a card is the *card's* width, so
  `propertyRow`'s right-aligned value lands on the card's edge. Without that a
  half-width card cannot exist.
- A child window is one item, so `SameLine()` between two cards is a row of
  cards. A group is not an item until something is drawn into it, so the group
  version would have pulled the next card's *title* onto the previous line.
- `AutoResizeY` is what the old group was working around: a zero-height child
  takes the whole panel, which is why the group existed. `AlwaysAutoResize` is
  set beside it so the height cannot lag a frame inside a scrolling parent.

It also **drops the `ChannelsSplit()`** the group version needed. Channels cannot
nest on one draw list and an ImGui table splits the same one, so the old card
drawn from a table cell was an assertion in Debug — which is the only
configuration this repo is ever run in. `Card.aCardInsideATableCell…` pins that.
`g_cardFrame` and the `CardFrame` struct are gone with it.

`beginCard` now returns `BeginChild`'s result rather than always true. Every
call site already had the `if (beginCard(...)) { … } endCard();` shape, and
`endCard()` is still unconditional — `BeginChild` pushes a window whatever it
returns.

**`toggleSwitch`** is new in UIWidgets: label left, switch right, whole row
clickable, animated through `anim::value`. It exists because the reference page
is built from switches; `ImGui::Checkbox` is still used elsewhere.

**The Overview tab is a 2×2 card grid** (reference: the owner's Lucifer
screenshot). `Bot Information | Movement` on the first row, `Preferences |
AutoCollect Settings` on the second. Getting the row breaks right is the trap:
only the card that *opens* a row is followed by `SameLine()`, and the card that
closes it leaves the next one on a fresh line by itself. A `nextColumn()` after
every card puts all four on one line and runs the last two off the edge —
`Card.aFourCardGridMakesTwoRowsAndTwoColumns` pins the rule. Below ~570px of
content width the grid stacks to one column instead of squeezing.

What moved: the `World` card's four verbs are now rows inside `Bot Information`
(World Name field + Leave + Warp, then Connect + Disconnect), and the warp
*popup* is gone — the target is a live field, which is where the reference puts
it. The Overview AutoCollect card and the AutoFarm card's `Enabled` switch both
arm the same `AutoCollectTask` profile.

**Rows from the reference that are deliberately absent**, because nothing backs
them and this repo does not invent numbers: Level, hours played, account age,
Auto Ban, Auto Tutorial, Auto Trash, Legit Mode, Auto Rest Mode, Path Check.
`Respawn` **is** implemented (it was already `Bot::respawn`). The AutoCollect
card's three filters are the profile handed to the *next* Collect, which the
card says out loud — `AutoCollectTask` takes its profile at construction, so a
switch that looked like it retuned a running task would be lying.

Verified: MSBuild Debug + Release clean; `UITests` 14/14 (17/17 once the `WireLog`
cases landed later the same day); a Debug run against a
temp `ZEPHYR_HOME` with `ZEPHYR_DEV_BYPASS_GATE` booted 8 pages, ran 395
frames and shut down with 0 `imgui-error` and 0 WARN/ERROR lines.

**Not verified: the Overview has still never been drawn with a bot selected.**
Nothing sets `selectedBotId` without a click, so no smoke run reaches that tab —
the layout arithmetic is exercised by the widget tests, not by the page.

**A bot's state text lives in one header now: `src/UI/Panels/BotStatusText.hpp`**
(`botStateKind`, `loginHoldLabel`). It was three byte-identical copies — BotsPanel
and SwitchPanel each had their own `stateKind`, and BotsPanel had the only
`loginHoldLabel` — which is how one page says "error" while another says why.

On top of that, the bot detail page was printing the *absence* of an answer as
one: `world (0x0)`, `position 0, 0`, `server :0`, `ping 0 ms`, and a header band
reading `token_bot  error  (0, 0)` with an empty world name. All of those rows
are now conditional or say "not in a world" / "not connected" / "not measured",
the header says `no world` instead of bare coordinates, and the **login hold
leads**: a `StatusKind::Warning` chip with the human label (`rate limited 42s`,
`wrong password`, the server's own ban text) in the header band and as the first
line of the Session card, with the reason in the tooltip. A raw token such as
`rate_limited` never reaches the screen (`BotStatusText.aHoldTokenBecomesAReadableLabel`,
15/15).

**The bot's own wire log — the `Packets` sub-tab of Logs.** This is a capability
that did not exist: the old `Proxy::PacketInterceptor` (deleted with the rest of
the local MITM proxy — see the block above) only ever saw traffic crossing a
proxy the *user* had pointed Zephyr at, so a bot's own ENet session had no
packet view anywhere in the app.

The seam is `BotConnection::dispatch` (every incoming frame) and `sendPacket`
(every outgoing one), which call `emitPacket` into a `PacketSink` the Bot
installs. Three things are load-bearing:

- **Capture is a lease, not a flag.** `armPacketCapture(ms)` and
  `packetCaptureArmed()`; the detail page re-arms a 1500 ms lease every frame its
  wire view is up. A flag would need someone to remember to clear it on a tab
  switch, a bot switch and a window close, and the one path that forgot would
  format a line per frame for a fleet nobody is watching. `logPacket` is
  therefore free when nobody is looking, which is what makes on-by-default gates
  acceptable.
- **The gates are a `BotConfig::PacketLogSettings`** (`wire_log` in bots.json),
  one per outer frame type: variant list (netid 1 + CallFunction arguments),
  generic text (2 and 7), game message (3), update packet (4), track (6). Written
  through `Bot::setPacketLog`, which updates an atomic the network thread reads
  rather than `updateConfig` — flipping a filter must not reconfigure a running
  session.
- **The wire ring never reaches the shared logger.** A packet dump in the global
  console would bury every real message. `clearLog()` clears all three rings.

The `Update Packet` line uses `GameUpdatePacket::describe()` rather than the
frame's, because the frame's would say only `GameUpdatePacket (4, N bytes)`; the
CallFunction arguments are dumped numbered one per line from `objectData()`,
under the variant list gate and not the frame's. `WireLog.*` in UITests (17/17)
covers the gating both ways, the direction marker, an ungated type, and that
turning the list off keeps the header.

**Two facts about the Automation tab.** The place-and-break grid
(`drawReachGrids`) is drawn **only on the AutoFarm sub-tab**: it used to be drawn
after the switch on every sub-tab, which put a place-and-break control under
AutoFishing, a tab whose whole content is "this is not implemented". And
`BotConfig::placeBreakMask` is read and written **only by that panel** — no
automation task consumes it yet, so the grid is a setting with no reader. Wiring
it is a `FarmingTask`/`ReplantTask` change, not a UI one; do not read the grid's
presence as evidence that farming honours it.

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
  re-probes and empties the cache, because a panel cannot own the renderer's
  texture cache.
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
  `ImGuiListClipper` so only on-screen rows cost anything. **Updated 2026-10-22:**
  the message column paints through `growtopiaText` (one row, `...` when it does
  not fit, full text on the tooltip), and its filter, Copy and Export go through
  `ColorCodes::colorStripped` rather than the raw record — see the head block.
- **Script names are validated (PRD E-5).** `LuaManager::validateScriptName` is
  the single rule set — no separators, no `..`, no control characters, nothing
  Windows-reserved — and it is called from `registerScript`, `loadScript`,
  `saveScript` and `duplicateScript`. It matters most in `saveScript`: a name of
  `../../config/zephyr` would otherwise create a file outside `scripts/`. The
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

**The CMake tree is deleted (2026-10-21).** The `cmake/` module directory was
already absent (`ZephyrCompilerOptions`, `ZephyrThirdParty`, `ZephyrTargets`),
so `cmake -S . -B build` could not configure and no test binary was produced.
Rather than leave three files that cannot work, `CMakeLists.txt`,
`src\CMakeLists.txt` and `tests\CMakeLists.txt` were removed. The VS solution is
the only build; run a suite through `vs\GameTests.vcxproj` and friends. Verify UI
work by building and reading the log, and do not claim a suite passed unless it
was actually run.

====================================================================
=Finished as of 2026-10-19 (the shutdown crash — read before touching
`Application::shutdown` or anything a login job touches)

**Two crashes on 2026-10-19 were unhandled access violations in the *shutdown*
path, not on the Connect button.** `logs/zephyr-crash-1496.txt` (19:18:04) and
`logs/zephyr-crash-8724.txt` (19:24:05) both read:

```
Zephyr fatal exception
version 0.1.0
exception 0xC0000005 at 0x7FF602842F6C (module +0xF02F6C)
```

WER agrees: two `Application Error` 1000 events, `Exception code: 0xc0000005`,
same minutes. There is **no** FATAL line in the log, which is what rules out an
escaped C++ exception (`handleTerminate` would have logged one): these are SEH
faults.

The log around the second one is the whole story:

```
19:23:13.601 [ui] shutdown
19:23:13.602 [app] shutting down (uptime 62040 ms, 3606 frames)
19:23:13.608 [bot] bot 3 disconnected: requested        <- stopAll(), UI thread
19:23:41.827 [bot.logingate] login attempt 2 granted after a soft block
19:24:05.568 [bot.async] bot 3 login failed in the background: ...   <- worker, 52 s later
```

The bots were stopped while the login job for bot 3 was still inside `Bot::start`
on the task pool. `Bot::start` drives `state_`, `config_`, `session_` and the
connection settings from that worker; `Bot::stop` writes the same members from the
UI thread. A `std::string` torn between two threads leaves a heap block
inconsistent, and the first allocation after the join dies -- which is why both
crashes are at the same address (symbolicating that RVA against the current exe
lands in `_Rewind_bytes`, an MSVC vector helper, but the exe has been rebuilt
since so treat that as indicative only).

**Fixed by ordering, in `Application::shutdown`:** stop the *producers* first
(`scripts->stopAll()`, `bots->stopTicking()`), then `tasks.drain()` +
`tasks.shutdown()` to join the pool, and only then `bots->stopAll()` and
`proxy->stopAll()`. `drain()` waits for `active_` as well as the queue, so the
join really does wait for an in-flight login. What it costs: closing the window
during a login waits for that login to give up (up to the 60 s gate wait). That
wait already existed -- `tasks.shutdown()` used to run a few lines later -- so
this is not a new stall, just a moved one. Making the shutdown *not* wait needs
the login to observe a cancellation between its web steps, which is a separate
change.

To reproduce/confirm: a profile whose bot has usable credentials (a stored
password or ltoken) with `bots.auto_start` true, then close the window while the
login is retrying the dashboard soft-limit (3 s, then 15 s). A bot with **no**
credentials fails instantly with `BOT_CREDENTIALS_MISSING` and never enters the
login, so it cannot reproduce anything -- that is why an earlier attempt against
a hand-written `bots.json` exited cleanly with `task manager stopped after 0
task(s)`.

The pair of `bot N disconnected: requested` lines at the end of every shutdown is
expected: one from `stopAll()` and one from the connection's own teardown.

====================================================================
=Finished as of 2026-10-19 (whole-tree bug review — read before touching
networking, the automation queue, or the HTTP/gzip path)

A read-through of every subsystem (four parallel passes: protocol+game data,
network+bot connection, UI+ImGui, bot engine+scripting) produced a ranked list of
defects. **Fixed in this pass**, each with the reason it was a bug:

| Where | What was wrong |
| --- | --- |
| `Socks5UdpRelay::start` | called `closeAll()` instead of `stop()`. A login that failed after the relay came up (`BotConnection::connect` closes the game socket and returns without stopping the relay) left a joinable `pumpThread_`, and the next login move-assigned it: `std::terminate`. This is the "Connect crashes the app" report. |
| `BotConnection::connect` | `sharedLoginGate().acquire()` runs for every login, but `report()` ran **only** in the password branch. One Google/ltoken login (success *or* failure) left the gate busy forever, so every later login blocked on a turn that could not come back. Now an RAII `LoginGateTurn` reports on every exit path. |
| `AutomationManager::enqueue` | logged `task->name()` **after** `std::move(task)` -- a null `shared_ptr` dereference on the first Plant/Preset/Collect click whenever debug logging is on (`LUM_LOG` gates on `isEnabled`, so the argument is evaluated exactly then). |
| `AutomationManager::tick` | `queue_.front()` after the unlocked `update()` window; `cancelAll()` swaps the queue empty in that window, so it read past the end of an empty deque. It now re-finds the entry it owns and `erase`s that iterator. |
| `HttpAPI::writeFile` | the sandbox check ran on the **unresolved** path, so `../config/zephyr` passed the prefix test and wrote outside `scripts/`. `readFile` already canonicalised; `writeFile` now does too. |
| `BotDetailPanel` | three `EndChild()` calls sat **inside** `if (BeginChild(...))`. `BeginChild` returns false when the child is clipped, and the docs (imgui.h:469) require the matching `EndChild` regardless, so the window stack was left unbalanced exactly when it mattered. |
| `Bot::wear` | equipped locally *before* `gate(ActionKind::Inventory)`, so a paced-out wear half-happened (the bot's own model showed the item worn, the server heard nothing). The gate now runs first, as `collectObject` does. |
| `World::parse` | an `objectCount >= kMaxWorldObjects` was silently skipped, leaving the weather trailer to be read out of the middle of the object list: parse returned **ok** with no drops and garbage weather. It is now `WORLD_PARSE_ERROR`. |
| `Variant::parse` | `kList` recursed with no depth limit -- three bytes per level, so ~300 KB of list tags overflowed the stack (crash, not an error). `kMaxVariantDepth` = 32 now, threaded through `VariantList::parse`. |
| `HttpClient` gunzip | the growth arithmetic used the *post-`resize`* size, so on a full buffer `next_out` pointed one past the end and `avail_out` stayed 0: a >1 MB body came back as a zero-filled buffer of the right length, reported as success. `produced` is captured before the resize now. |
| `parseServerData` | `std::stoul` on a digits-only-but-huge port threw `std::out_of_range` out of a task-pool worker (`std::terminate`). Length-checked (`<= 5`) before the call. |
| `PipeMap`/`GamePacket` | `asText()` ran `memchr` on an empty payload's null `data()`; `pipeInt/pipeUInt` accept `"12abc"` as 12 and cast without a range check. Fixed the first; the second is noted below. |
| `FarmingEngine::collectOrHarvest` | `!pacedOut(bot.drop(...))` counted a **successful** drop as `++stats_.failed` and never counted a refused one. |
| `BotsPanel` | `googleStatus_` was written by the fetch worker under `googleUrlMutex_` and cleared/read on the UI thread without it (a `std::string` race); `proxyProbeDetail_`/`proxyProbePending_` were cleared outside `probeMutex_`. Both locked now. |
| `UIManager` command palette | the query was assigned only on Enter, so the match loop filtered on a stale string ("type to filter" was false). Assigned every frame now. |
| `ClassAPI::vectorToString` | read stack slots 2 and 3 for x/y, which were never pushed: every Vector3 printed `(0.000, 0.000, z)`. |
| `ProxyHealth::inFlight` | scanned `inFlight_` with no lock while health workers push/erase it. |
| `tests/ProtocolTests.cpp` | **did not compile at all** against the uncommitted tree (`tileActionState` gained `itemId`/`punch`), and `buildersRoundTripThroughPacket` still pinned `value == movingFrame`, which Mori's `walk` never sent (`..Default::default()`, `value == 0`). Both corrected; the suite is 29/29 now. |

**Open, deliberately not fixed in this pass** (each needs either a design decision
or a lock-ordering pass, not a one-liner):

1. **`PlayerManager` hands out raw `const Player*` out of a locked map**
   (`Player.cpp:152`). Any `add`/`remove` on the network thread invalidates them
   while the UI/automation still dereferences them. The fix is to return copies
   (`std::vector<Player>`), which changes every call site including the Lua
   bindings. `Bot.cpp`'s `kOnNameChanged` also writes through such a pointer.
2. **`EnetSocket` is used from three threads with no lock.** `service()` (reactor)
   and `send()` (ticker, UI) both drive the same `ENetHost`, which ENet does not
   make thread-safe. Serialising it is a real change to the network path.
3. **`ConnectionSettings` and `session_` are read by the UI while a worker
   writes them** (`BotConnection::settings()`, `stats()`; `applySettings` takes no
   lock). Same shape as (1): return copies.
4. **Tile reads outside `World::readGuard()`** in `Pathfinder::find`,
   `Bot::walkTo/walkPath`, `WorldCanvas::tooltipFor`, `WorldPage::drawInspector`
   and the farm tasks. AGENTS §6 claims `Pathfinder::find` holds a guard; it does
   not. Adding guards needs a lock-order check against the callers that already
   hold one.
5. **`https://…` truncation is reported as success** (`HttpClient::perform` parses
   whatever arrived after a timeout or an early close; the chunked decoder even
   appends a partial chunk). The fix is to require `bodyComplete()` before
   parsing.
6. `ProxyPool.assign` refuses in `ProxyMode::None` (the default) — correct, but
   worth knowing before writing a test against a fresh pool.
7. `pipeInt`/`pipeUInt` accept partial tokens and narrow without a range check;
   `http.get/url, callback` ignores the callback and returns a fabricated
   `(true, 0, "")`; `LuaRuntime` never removes dead one-shot timers; the Google
   sign-in `cancelRequested` flag is written and never read (so a cancel between
   `start()` and window creation blocks shutdown until the pane is closed by
   hand); `Socks5` sends 16 zero bytes for a literal IPv6 target.

**Two more suite runners** exist beside `vs\GameTests.vcxproj`:
`vs\ProtocolTests.vcxproj` (same shape, `ProtocolTests.cpp`). Both build against
`ZephyrEngine.lib` with the tests include directory and `ZEPHYR_SOURCE_DIR`.

Current state on this machine: **ProtocolTests 29/29**, **GameTests 153 passed /
3 failed**, and the three are the pre-existing ones listed in the block below
(`World.walkabilityFollowsCollisionType`, `AssetLocator.candidateRoots…`,
`AsciiWorld.drawsPlayersOverTheTerrain`) — verified pre-existing by stashing the
changes and re-running. **All three were fixed on 2026-10-21**: two were stale
tests and one was a real `AsciiWorld` off-by-one. See the D3D11 block at the top;
GameTests is 156/156 now, and **158/158 as of 2026-10-22** (the AutoFarm card
added two cases).

====================================================================
=Finished as of 2026-10-19 (auto-plant plants seeds only — read before
touching `FarmingEngine`, the Auto-plant tab, or `auto-farm`)

**A tile is planted, not built.** Only `ItemDefinition::isSeedItem()` (odd id
*and* `actionType == kSeed`) may go into the ground; everything else is refused.
The one definition lives there, and `FarmingEngine.cpp`'s file-local
`isSeed(items, id)` is the only reader, so `ReplantTask` and `FarmingTask` cannot
drift apart. `ReplantTask::start` and `FarmingTask::start` both refuse with
`INVALID_ARGUMENT` **before** the world check, because the seed is the task's own
argument: a bad one must be reported as a bad seed, not as a missing world.

Three things were wrong and are worth not reintroducing:

1. **`looksLikePlant` was a hand written eight id whitelist and it was wrong.**
   It held 16 (Grass in the real `items.dat`, Fist in the built-in one), and
   130/138/144 (Gold Lock, Basic Skin — clothing in the built-in catalogue),
   next to five real seeds. It is **deleted**; an id list is not a rule.
2. **The Auto-plant tab hardcoded item 16** with no picker at all, so it placed
   Grass blocks on every empty tile in range and never harvested one — a farm
   that looked like it worked. The tab now lists the
   seeds **in the bot's own bag** (`Inventory::entries()` filtered through the
   catalogue) with a count, and `Plant` is disabled until one is picked. An empty
   bag says "no seeds in the bag" rather than offering a button that cannot work.
3. **`FarmProfile::plantItem` defaulted to 16 and `targetItem` to 16.** Both are
   now **0 = unset**: `FarmingTask::start` takes the first seed in the bag and
   copies it into `targetItem` (a planted tile keeps the *seed* in `foreground`
   while it grows — that is what the world renderer draws the tree from, so the
   thing to harvest is the seed that was planted). `targetItem == 0` also stopped
   meaning "match an empty tile": `isTarget` now requires a non-zero id.

**Seed resolution happens in `start()`, not when the queue is built**, so
`PresetLibrary::build("auto-farm")` still succeeds on a bot that has not logged
in yet and the failure surfaces when the farm actually starts. Do not move the
lookup back into `buildAutoFarm`: a constant there has to be a seed in *both*
catalogues, and there is no such id (the built-in catalogue is a stub whose ids
disagree with the shipped `items.dat`).

**Growth readiness is now modelled, by `bot::GrowthClock`**
(`src/Bot/Farming/FarmingEngine.hpp`, shared with `NoTileFarming` because both
tasks harvest). A crop is skipped while `tileFlags::kIsSeedling` is set (the
game's own flag, `Tile::isSeedling()`), and the skip is bounded rather than
open-ended: this server does not always deliver the clear (tree state arrives
with no extra data — §5.5e), and a tile the bot planted echoes back through the
type 3 packet with **no flags at all**, so a bare flag check would either never
harvest a crop or harvest a seedling the instant it went into the ground. The
clock therefore records the first moment a crop was seen growing (flag) or was
planted (`markPlanted`) and releases the tile once the seed's own
`ItemDefinition::growTime` has passed. `growTime == 0` (the built-in catalogue is
a stub) stands in at 60 s — a deliberate timeout, not a measurement. A stale flag
then costs one grow cycle, not the farm. `GrowthClock.aGrowingCropIsLeftAloneUntilItsGrowTimeHasPassed`
pins the four cases: flagged-and-waiting, the wait not restarting, a stale flag
releasing at the window, a planted tile held for its own window, and an ordinary
block still ready immediately.

**A suite can now be run on this machine.** `vs\GameTests.vcxproj` (new) compiles
`tests/GameTests.cpp` against `ZephyrEngine.lib` the way the AGENTS build notes
described, so `build-vs\x64\Debug\GameTests.exe <filter>` works:

```powershell
& "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" `
  'vs\GameTests.vcxproj' /p:Configuration=Debug /p:Platform=x64 /m:4
.\build-vs\x64\Debug\GameTests.exe AutoPlant      # 156 passed, 0 failed on 2026-10-21
```

The three failures recorded on 2026-10-19 are fixed (see the D3D11 block at the
top of this file): `World.walkabilityFollowsCollisionType` and
`AssetLocator.candidateRootsAreRealPlatformPaths` were stale tests, and
`AsciiWorld.drawsPlayersOverTheTerrain` was a real off-by-one in the glyph
index. A red run is new signal now rather than the standing noise it used to be.

Two **ProxyPool** defects the same run surfaced and fixed, both in `ProxyPool.hpp`
/ `.cpp`:

- `assign` refuses when `routing_ == ProxyMode::None`, which is the default, so a
  fresh pool handed out nothing. That is correct for "every bot direct", but the
  tests predated the mode; they now call `setRouting(ProxyMode::PerBot)`.
- `isDown()` was `probed && consecutiveFailures >= 2`. `probed` is only set by a
  health check or a probe, and a *failed connect* is neither, so a proxy that
  failed to connect every single time was handed out forever. It is
  `consecutiveFailures >= 2` now: the counter only ever rises on a failure, so an
  entry that has never failed is not down whatever else is unknown about it. Two
  failures is the documented threshold, so the test that expected a third was
  corrected rather than the code.

====================================================================

====================================================================
=Finished as of 2026-10-19 (UI pass: click-to-walk, log tabs, proxy columns, bot detail)

**The World map walks the bot on a left click.** `WorldCanvas` still acts on
nothing itself -- it reports a hovered tile every frame and a clicked tile for
exactly one frame -- but `WorldCanvasState::allowClick` (default true) decides
whether it reports the click at all, why: the bot detail page draws the same
widget as a picture, and a view that cannot play the game must not be able to
move the bot. `WorldPage` handles `clickedX >= 0` by calling
`Bot::walkPath(x, y)` -- the Mori-style recompute-per-step walk -- and reports
the outcome in the toolbar: a `pacedOut` refusal says "walk queued behind the
pacer" (it sent nothing and lost nothing, so calling it an error would be a
lie), anything else says `cannot walk there: <reason>`. Punch/place/drop/warp
stay off this page. `BotDetailPanel::drawWorld` sets `allowClick = false` and
pins the shared canvas state to fit **every frame** rather than once, and
`WorldPage` sets `allowClick = true` the same way, so neither page can leave its
intent behind for the other.

**Proxy table columns follow the reference, and adapt to the window.**
`IP Address | Port | Username | Password | Country | Count | Socks5 | HTTP | UDP
| GT | Latency | Last check | actions`. TCP is renamed Socks5 (it is the SOCKS5
handshake), Assigned is renamed Count, and **HTTP means "an HTTPS request through
this proxy returned", not an HTTP-proxy protocol check** -- Zephyr speaks SOCKS5
only, the column is the tunnel forwarding application data (`httpOk`, set by
`ProxyHealth`). UDP stays: without a UDP ASSOCIATE the proxy cannot carry the
game at all. 13 columns cannot fit 540 px, and `DataTable` forbids horizontal
scrolling on purpose (G-4), so the column set is built from `available` width:
credentials drop below 620 px and the timings below 820 px, and the indices come
back from the same list that builds the header, so a dropped column cannot shift
a cell onto its neighbour. The password column reads SecureStorage **once per
credential key** (`ProxyPanel::passwordFor`) and renders `not stored`, never per
row per frame.

**Country is an on-demand geo lookup, one request per entry.**
`Bot/ProxyGeo.{hpp,cpp}` resolves a host name if needed and asks
`https://api.country.is/<address>`, returning a two-letter code; the panel's
*Look up countries* and the per-row *Geo* button start it on the task pool, the
result is cached as `country` in the pool JSON, and the frame that notices
`geoDirty_` saves the pool. It is never periodic: a per-entry lookup on the health
interval would ship the whole pool's addresses to a third party every 15 s for a
value that does not change. Every failure path leaves the cell **empty**; nothing
writes "Unknown", and a failed lookup never clears a code that was known.

**Logs read like the client's console, and have All / World / System.**
`Bot` now has a second sink (`BotConnection::setConsoleSink`, wired to
`Bot::logGame`) carrying only the lines the real client prints at the same steps:
`Getting Server Address...` before the web handshake, `Located server,
connecting...` before ENet, `Logging on <user>...` when the login text goes out.
No line is invented -- a step Zephyr does not perform prints nothing -- and the
client's `World X entered. There are N other people here, M online.` is emitted
as `World X entered.` because the population and the online count are not on the
wire at that moment (players arrive later as `OnSpawn`). Server console text
during the login now goes to the same stream, chat is logged as `speaker:
message` instead of the `action|input` wrapper it travels in, and a bubble
resolves its `netID` against the player list. The Logs sub-tabs are All (both
rings merged, stable-sorted by time), World (`gameLogRecords`) and System
(`logRecords`).

**The bot detail Overview is now the page with the controls.** Bot Information
(status, activity, user, world, position, players here, ping, online for,
balance only when `hasBalance`, logon), World (Connect / Disconnect / Warp /
Leave world, through `BotManager` so the login gate and proxy failover apply),
Preferences (auto reconnect, start paused -- and **only** those: auto accept and
auto disconnect-on-mod have no backing feature, so no checkbox), and Movement (a
3x3 pad of `Bot::moveTo`, centre = Halt = `automation()->cancelAll()`).
Deliberately absent: Level, account age and an online count, because none of the
three is in a packet Zephyr decodes. Action pacing lives in the Automation tab
and gained the remaining two sliders (chat, drop/wear) plus a **Dynamic delay
(jitter)** switch that is exactly `jitterMs > 0` -- not a new feature, the pacer
has jittered since F-34.

Verified: MSBuild Debug + Release clean; Release still refuses a non-elevated
launch (`The requested operation requires elevation`); a Debug run against
`ZEPHYR_HOME=%TEMP%\ui-home` booted 8 pages, ran 623 frames and shut down with
0 `imgui-error` and 0 WARN/ERROR lines; `https://api.country.is/8.8.8.8` answered
200 `{"ip":"8.8.8.8","country":"US"}` and the parser's rule
(`"country":` + a quoted two-character value) extracted `US`.

**Not verified.** No bot was logged in, so the click-to-walk path, the client
console lines, the geo lookup from inside the app and the Overview cards were
compiled and booted but never drawn or exercised against a live session. The
proxy *Apply and reconnect* path and the chat spammer still need a real login
(unchanged from the 2026-10-18 and 2026-10-19 notes).

====================================================================
=Finished as of 2026-10-19 (chat spammer + walk invalidation)
====================================================================

**A per-bot chat spammer.** Owner request; reconned first because the brief said
"check Mori" — **neither Mori nor GTBot-JS has one** (grep: zero hits for spam/
flood; both expose only `say(text)` + `sleep(ms)`), so this is a Zephyr feature
and the shape is ours. `Bot/Automation/ChatSpamTask.{hpp,cpp}` is a
long-running task that round-robins a list of lines through `Bot::say`, which
already rides the per-bot Chat pacer — **the pacer is the real rate limit and
`intervalMs` is only an extra floor**, so there is no second rate limiter to
keep in sync. Values persist in `bots.json` under `chat_spam`
(`{interval_ms, messages[]}`, clamped 500..60000 on load and write); *running*
is session state and is never restored, the same rule as `bots.auto_start`, so
opening the app cannot start a spam loop.

Three things are load-bearing:

1. **Stop cancels the task, not the queue.** The card holds the `shared_ptr` and
   calls `ChatSpamTask::requestStop()`; `AutomationManager::cancelAll()` would
   also stop the farm the user is running beside the spammer. A warp still
   cancels everything (existing rule), so the card says so.
2. **A paced-out send keeps the same line.** `pacedOut()` → `Waiting` without
   advancing `index_`, exactly like `ReplantTask`; advancing on a refusal would
   silently skip a line from the rotation.
3. **The text area is a `UIWidgets::textArea`, never a raw `InputText`** (AGENTS
   §6), and the fields are seeded **once per bot id** — seeding every frame
   fights the user's cursor, the same bug shape the proxy fields have.

`messages` are split on `\n`, blanks dropped, lines truncated to 200 bytes
because that is `Bot::say`'s own ceiling (a longer line would be refused every
time it came around).

**The chat wire form was wrong, and this feature is what surfaced it.**
`GameUpdatePacket::say` wrapped chat in a `CallFunction OnConsoleMessage` —
the *client's own* console line, for which the server has no handler — so a bot
could call chat forever and nothing ever appeared. Both working references send
a **text action** instead and agree byte for byte: Mori `src/bot/core.rs:2785`
and GTBot-JS `src/index.js:171` both send `action|input\n|text|<line>\n`.
`Bot::say` now does that through `BotConnection::sendText(netid::GameMessage,
...)`. The old builder is kept under its honest name `consoleMessage`, and its
test (`consoleMessageIsAClientConsoleLineNotChat`) exists to stop it being wired
back to chat. `docs/GROWTOPIA PROTOCOL.md` §6d documents the same text action,
which is a third confirmation — that doc's §6d is right and its `action|say`
absence is the tell.

**Still unverified:** the UI card has only been compiled and booted, not drawn (a
headless run never opens the Automation tab), and no message has been sent to a
live server. One login settles both.

**Planned-walk invalidation (Mori parity).** `OnSetPos` bumps a per-bot
`positionEpoch_`; `walkTo` (precomputed path) and `walkPath` (recompute-per-step)
both capture it and abort with the new `BOT_PATH_INVALIDATED` when it changes.
Mori does the same (`pathfind_recalc`) and the reason is that a path belongs to
the position it was built for — after a server teleport, `walkTo`'s remaining
nodes describe a journey the bot is no longer on. `pacedOut()` now covers
`BOT_PATH_INVALIDATED` as well, which is what makes every existing automation
task replan from the live position with **no caller changes**: it is the same
class of status as a pacer refusal (nothing was sent, nothing is lost, retry with
fresh state). Adding a code to `pacedOut` rather than editing each task is the
point — the alternative is twenty tasks each deciding for themselves.

Verified: MSBuild Debug + Release clean, and a Debug run against a copy of the
real profile (`ZEPHYR_HOME` + `ZEPHYR_DEV_BYPASS_GATE`) loaded a hand-injected
`chat_spam` block and wrote it back byte-identical, with no parse warning.

====================================================================
=Finished as of 2026-10-18 (packet capture — read before touching place,
break, collect or the tile-update dispatch)
====================================================================

A live capture from the **retail client** (GrowTrace MITM) is saved at
`docs/captures/growtrace-2026-10-18.log`, and every fact below is written up with
its hex evidence in **`docs/packet-capture.md`**. Read that file before changing
`GameUpdatePacket`'s builders or the tile dispatch in `Bot.cpp`.

Four things it settled, each the opposite of a plausible guess:

1. **A tile action is two packets and the State half carries the flags.**
   `type=3` `TILE_CHANGE_REQUEST` (value = the acting item, tile in int_x/int_y,
   player in vector, no PUNCH/PLACE bit), then `type=0` `STATE` with
   `kTileChange|kPunch|kStanding` = **0xA20** for a punch or
   `kTileChange|kPlace|kStanding` = **0xC20** for a place, whose `value` is the
   placed item id (0 for a punch). `tileActionState` was missing `kTileChange`
   and the place value; both are fixed. The old comment called 18 "the wrench" —
   18 is the **fist** (`actionId::kFistItemId`).

2. **S2C `type=3` is the only tile-change signal.** The server never sends
   types 5/6 (0 packets all session); it echoes the tile action as a `type=3`
   with `net_id` = the acting player. `Bot::applyTileChangeEcho` now applies a
   placement from it. Punches carry no state (only `type=8` damage, value 6,
   constant) and a break has no distinct packet, so punches are deliberately
   not applied.

3. **`type=8` and `type=12` arrive with `extraDataSize == 0`** on the retail
   server. `applyTileUpdatePayload` returns on an empty payload, so tree state
   for other players' actions cannot be learned from the wire here. Only types
   1/4/9/16 ever carried extra data.

4. **Collect disagrees between the client and the bots.** The retail client puts
   the dropped object's uid in **`int_x`** (value is a small sequence number);
   Mori and GrowNest put it in `value`. `objectActivate` now sets **both** so
   either reading is satisfied.

Uncommitted at the end of this session: the whole tree (§0's Debug/Release note
still applies) plus `TODO.md`, `docs/packet-capture.md` and
`docs/captures/growtrace-2026-10-18.log`.

====================================================================
=Finished as of 2026-10-18 (per-bot proxy, changeable on a live bot)
====================================================================

A bot's proxy used to be fixed at creation: the Add-bot form was the only place
that wrote `proxy_host`/`proxy_port`, so turning a proxy on or off for an
existing bot meant deleting and re-adding it. `BotManager::setProxy(botId, host,
portText, user, password)` is now the one door, and the **Session** tab of the
bot detail page has the form.

Three things are load-bearing:

1. **A live bot is reconnected, not merely reconfigured.** The address a session
   leaves from is fixed when its ENet socket (and the SOCKS5 UDP relay behind it)
   is created, so applying new settings to a running bot would leave it talking
   through the old proxy while the UI reported the new one. `setProxy` therefore
   calls `Bot::reconnect()` (stop → start, which tears the relay down in
   `BotConnection::stop()` first) when the bot is online, and only updates the
   config when it is not. **It never starts a stopped bot** — a button that says
   *Apply* must not spend a login.
2. **An empty host is an explicit "direct"**, and that is the user's choice, not a
   fallback. No failure path anywhere reaches it (F-24 still holds).
3. **The port is parsed and range-checked in the manager, not the panel.** It
   travels as text and `std::from_chars` into the `uint16_t`, so `"70000"` is
   refused (`INVALID_ARGUMENT: a proxy needs a host and a port (1-65535)`) instead
   of being truncated to a valid-looking 4464 by a caller that cast first.

The password goes to SecureStorage under the same key `BotManager::save()`
derives (`proxy.<credentialKey or name>`), so it survives a restart and never
enters `bots.json`. `setProxy` also releases the bot's pool assignment: leaving it
behind would let failover hand the bot back the address the user just moved it
off.

**The form sits at the top of the Session tab on purpose.** It is the only
control that tab has, and the column of cards is taller than the window at the
documented 720x480 minimum — and the page child does not scroll far enough to
reveal a card at the bottom (measured: ~6px of scroll was available on a
1120x720 window, so the last card was unreachable at every size tried). Anything
added to the bottom of that column should be checked at 720x480 before it is
believed.

Verified live, Debug 17:01 (log lines under `ui.botdetail`): the editor seeds from
the config (`use=1 host=209.50.160.207 port=1081`), *Apply* on a stopped bot saves,
`70000` is refused, *Use a SOCKS5 proxy* off then *Apply* writes `proxy_host: ""`
and *direct* into `bots.json`, and turning it back on restores the address without
retyping it. `bots.json` came out byte-identical to the backup afterwards. **The
online path — *Apply and reconnect* — has not been run against a live session**;
it needs a bot that is online, i.e. a real login.

====================================================================
=Finished as of 2026-10-18 (the `zephyrlette` layout — exe-side items.dat, scripts and config.json)
====================================================================

A folder with `zephyr.exe` + `items.dat` + `scripts/` + `config.json` beside it
now works as a self-contained install, and three of those four already did:

- **`items.dat` beside the exe** has always been probed first by
  `AssetLocator::probeAssetRoot` (it accepts `items.dat` at the root *or* at
  `cache/items.dat`), so "the shipped layout, so a buyer with no Growtopia
  install still gets real sprites" is not new. The atlases are found the same
  way: `<exeDir>/cache/*.rttex` or `<exeDir>/game/`.
- **`scripts/` beside the exe** has always been `LuaManager`'s directory
  (`Storage::executableDirectory() + "/scripts"`), created on scan.
- **`config.json` beside the exe is new.** `AppContext::configPath()` returns
  `<exeDir>/config.json` **when that file exists**, and `<root>/config/zephyr.json`
  otherwise. Both read and save go through that one accessor, so the file the app
  writes back is the file it read — an edit there cannot be shadowed by a stale
  profile copy.

**The existence check is the load-bearing part.** It is not "prefer the exe dir":
a run straight out of `build-vs/x64/Release` has an `items.dat` beside it, and
without the check the app would *create* a `config.json` in the build directory
and silently read defaults out of it instead of the user's real config. A
portable layout has to be opted into by the file being there.

The startup log now names the live file — `configuration: <path>` — because
"which of the two look-alike files is in effect" is otherwise unanswerable.

`Json` skips a UTF-8 BOM in `skipWhitespace`, next to the line-comment support it
already had for hand-edited configs. Without it a `config.json` saved by
PowerShell's `Set-Content -Encoding UTF8` (or an older Notepad) is silently
discarded in full and the app runs on defaults with one generic warning. That is
exactly the file the user is invited to edit, so a BOM is a supported input, not
a user error.

The folder shipped here is `Desktop/Project/Zephyrlette`, and it is exactly four
items — `zephyr.exe`, the game's current `items.dat`, `scripts/`, and
`config.json`. **No `assets/` and no `cache/`**: the four fonts and all eighteen
tile atlases are already RCDATA inside the executable (`vs/Zephyr.rc` and
`vs/ZephyrAtlases.rc`, read by `UIFonts.cpp` and `EmbeddedAtlases.cpp`), so a
copy on disk is not a requirement and is in fact worse — a disk atlas shadows the
embedded one, so a stale `cache/` would quietly win. Verified by running the exe
with an empty profile and neither folder present: `UI initialised (8 pages, fonts
from <embedded>)`, `0 atlas file(s) discovered`, `item database ready: 16434
item(s) from items.dat v27`.

`items.dat` is deliberately still a file rather than a fourth embedded blob: it is
versioned and the client updates it (v26 → v27 at least once), and a file can be
swapped without a rebuild. The atlas set is not versioned that way — the official
host publishes the same eighteen pages.

It is **Release**, so it wants a license and an elevated launch. To smoke-test the
layout itself, drop a Debug `Zephyr.exe` in there instead and set
`ZEPHYR_DEV_BYPASS_GATE`.

====================================================================
=Finished as of 2026-10-14 (session summary — read this first)
====================================================================

Everything below was built (Debug + Release clean) in a long session. Much of it
is **not** covered by the test suites (which cannot run here), and several items
were only verified by *file-probe instrumentation* during a live run, not by
tests. Where a thing is unverified, it says so.

**Debug gate bypass (dev tool, read this before UI work).** `UIManager::renderFrame`
reads `ZEPHYR_DEV_BYPASS_GATE` **in non-NDEBUG builds only** and skips the license
gate when set. Release is unaffected (compiled out). This exists because the
machine has no license, so without it the app never leaves the gate and no page
(`drawPage`) is reached — every UI smoke run in this repo should set it:
`$env:ZEPHYR_DEV_BYPASS_GATE="1"`. **Do not ship anything that relies on it.**

**WebView2 Google sign-in (PRD2 §7.6 follow-on, owner-approved).** A bot can sign
in with a Google account instead of a GrowID+password, and log in from the
resulting ltoken.
- SDK vendored at `third_party/WebView2/` (headers + **static** loader
  `WebView2LoaderStatic.lib`, 13.8 MB, no DLL to ship). Wired in
  `vs\ZephyrUI.vcxproj` (`ZEPHYR_HAVE_WEBVIEW2` define + include dir) and
  `vs\Zephyr.vcxproj` (link). The static loader needs `advapi32.lib ole32.lib
  oleaut32.lib user32.lib shlwapi.lib` — already in the link line.
- `src/UI/Login/GoogleSignIn.{hpp,cpp}` — its **own Win32 window + message loop on
  a worker thread** (GLFW's loop must not be blocked). `start(url, email, newAccountName)`;
  worker runs, UI polls `result()`. Non-Windows / no-SDK build compiles to a stub
  that reports "no WebView2 support". **Superseded 2026-10-30i (twice; this is
  the final state): the email is typed in for the user, the password never is.**
  The pane opens on Google's blank email form with a **fresh WebView2 profile
  per run**; when the identifier field appears, `typeEmailIfNeeded` fills it
  from `BotsPanel`'s "Google email" field **one character at a time through
  `execCommand('insertText')`**, each after a random 35–129 ms pause and with a
  120–299 ms extra pause after `@` and `.` (`kEmailTypeScript`), so the address
  arrives like a person typing it. It never presses Next — that is the user's
  press, so a typo is visible before the page moves on — and it never touches
  the password: the old `start(url, email, password)` auto-type/Next/double-MFA
  flow stays deleted because automating the Google form is fragile and actively
  fought by Google. `input.value` alone is not enough (the field is controlled),
  hence `execCommand` with a `value` + synthetic `input` fallback, and a field
  that already holds text is left alone ('filled'). `tools/check-google-typing.mjs`
  lifts the script out of the C++ and runs it against a fake DOM (order, pacing
  ranges, prefilled, noinput, execCommand-fails fallback, no submit); run it
  after touching the script. Still automatic: the dashboard sign-in URL, the
  Growtopia "choose your name" submit (`newAccountName`, the 2026-10-30b block),
  the token scrape, and bot creation.
- Flow (historical, superseded by the note above): fetch the live Google URL
  from the dashboard (`optionChose('Google')`), open the pane, auto-type the
  email (CDP `Input.insertText`, not `value=`, to look like typing), click
  **Next** (`#identifierNext button`, fallback submit), and only when the
  **password page has actually loaded** (URL contains `/challenge/pwd`) type the
  password and click Next again. The password half is gone for good; the email
  half came back in script form (see above), with no Next click.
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
  the page text and extracts it (unescaping `\/`); the cookie store is only a
  fallback. The pane closes on a captured token. **Superseded 2026-10-22:** the
  scan reads `document` **and every same-origin `iframe`** (`kPageTextProbe`) on a
  400 ms timer as well as on `NavigationCompleted`, because the reply can land in
  a frame and the handler then sees only the form — see the head block. If the
  pane ever hangs open again, that probe and the timer are the first two things to
  check.
- **Superseded 2026-10-30i:** no Google password enters the app at all — the
  pane is manual, so there is nothing to `SecureZeroMemory`. Manual 2FA/captcha
  is the user's job in the pane; there is **no** TOTP or captcha automation and
  none should be added without the owner.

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
- Header no longer shows the status line `zephyr | bots 0/1 | proxy stopped …`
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
"world looks wrong" report — suspect the unverified avatar layer order instead.
(Corrected 2026-10-22: a missing `tiles_page1.rttex` was the other half of that
sentence and it is not a real cause — that page is embedded in the executable,
so tiles draw as real sprites regardless of what is on disk. See §5.1.)

**Nav rail never clips.** `UIChrome::drawNavigation` shrinks row height to
`rowsBudget / kPageCount` (floor 20px) so all 8 rows + footer fit at 720×480; the
rail has no scrollbar.

**Laptop restarting (NOT Zephyr).** Investigated 2026-10-14: Windows Event Log
shows `Kernel-Power 41` with `bugcheck=0` (hard reset, not a BSOD) and
`WHEA-Logger 47` (ErrorSource=Memory, 175 events in 14 days, 89 in one day,
different physical addresses, no ECC RAM). That is a **hardware RAM/memory-controller
fault**, not the app. If a user reports reboots, point them at `mdsched.exe`; do
not chase it in code.

====================================================================
0. CURRENT STATE — READ THIS BEFORE BUILDING
=====================================================================

**The tree compiles. Every suite passes on this machine, 2026-10-21: UITests 17,
GameTests 156, ProtocolTests 29, SmokeTests 34, CoreTests 40, LicenseTests 23 —
0 failed in each.**

**2026-10-22:** `LicenseTests` is 24/24 with
`License.aRetiredFeatureNameDoesNotInvalidateTheLicense`, which pins that a
signed payload carrying `proxy`, `packet_inspector` or `mitm` still activates;
those names were retired on 2026-10-21. The other five suites were not re-run.

**2026-10-22 (later the same day): the four suites that have a runner are green
after the `World::parse` change — UITests 17, GameTests 158, ProtocolTests 29,
SmokeTests 34, 0 failed in each, and GameTests was run four consecutive times
because the crash it fixed looked intermittent. GameTests gained two cases with
the AutoFarm card. CoreTests and LicenseTests were not re-run, and no code they
cover changed.**

**2026-10-27: LicenseTests is 25/25** (the new
`License.aHeartbeatWithoutARestoreStillAsksTheServer` pins the heartbeat that
now reads a stored code on a fresh instance; see the block at the top for the
defect it pins). The other five suites were not re-run.

```powershell
& "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" `
  'vs\GameTests.vcxproj' /p:Configuration=Debug /p:Platform=x64 /m:4
.\build-vs\x64\Debug\GameTests.exe <filter>
```

**The CMake tree is deleted (2026-10-21).** Zephyr is Windows-only and the
hand-written VS solution is the only build that produces a binary, so
`CMakeLists.txt`, `src\CMakeLists.txt` and `tests\CMakeLists.txt` are gone, as
are the `#if !defined(_WIN32)` branches throughout `src`. There is no `cmake/`
module directory and no sanitizer tree left to configure, so the ASan/UBSan runs
that once found the two defects in section 7 cannot be repeated here. Those
findings were real; keep the fixes they describe.

Intermittent defects hide in the first pass. Run a suite that looks
intermittently green at least four times before believing it.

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

1. **`tiles_page1.rttex` is not required, and the tiles are not flat blocks.**
   It was believed that a missing on-disk `tiles_page1.rttex` meant dirt, grass,
   stone and trees render as flat blocks. That is wrong: the eighteen
   `tiles_pageN.rttex` atlases are **embedded in the executable**
   (`vs\ZephyrAtlases.rc`, read by `EmbeddedAtlases.cpp`), and
   `AtlasTextures::decode` falls back to the embedded copy when
   `resolvePath` finds no file on disk. Measured 2026-10-22 through
   `tools\worldview` on the real catalogue: **45009/45009 tile layers decoded to
   real sprites, 0 flat blocks**, with the on-disk cache holding only flat
   `cache/*.rttex` copies that `resolvePath` does not even look at (it looks in
   `cache/game/`). The tree composite path is verified against the real
   catalogue. What is still unverified is a **live world blob from the server**
   — see item 5 and §5.5d. See `TODO.md` 4 and 8.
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
  `ImGui_ImplDX11_Shutdown`, because the cache owns the shader resource views
  and the device must still be alive to release them. That ordering already
  exists in `UIManager::shutdown`; do not move it.
- The World page follows `PanelContext::selectedBotId`. There is no longer a
  by-name bot selection anywhere; do not reintroduce one.


=====================================================================
1. BUILD AND VERIFY
=====================================================================

### Build (Windows / Visual Studio - the only build)

Open `Zephyr.sln`, or from a shell:

```powershell
& "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" `
  "Zephyr.sln" /p:Configuration=Release /p:Platform=x64 /m:4
```

Output is `build-vs\x64\Release\Zephyr.exe`. The `vs\*.vcxproj` are hand-written
and lean on the repo-root `Directory.Build.props` (toolset `v145`, `stdcpp20`,
`/MT`, vcpkg triplet `x64-windows-static`). **Close a running `Zephyr.exe`
before rebuilding** — the link fails on the locked exe.

Two things that surprise people in this tree:

- The test runners are `vs\GameTests.vcxproj`, `vs\ProtocolTests.vcxproj`,
  `vs\UITests.vcxproj`, `vs\SmokeTests.vcxproj` and `vs\WorldViewTest.vcxproj`.
  There is no CMake tree and no `build/bin/*Tests.exe` any more.
- `vs\ZephyrTests.vcxproj` is `ConfigurationType=Utility`: it lists the test
  sources but builds **no** test binary, so you cannot run `tests/*.cpp` from the
  solution as-is. To run one suite under the VS toolchain, build a throwaway
  `Application` vcxproj that `ClCompile`s that single test `.cpp`, defines
  `ZEPHYR_SOURCE_DIR` (some suites read files in the source tree), and links
  `ZephyrUI.lib`, `ZephyrEngine.lib`, `imgui.lib`, `glfw3.lib`,
  `d3d11.lib;dxgi.lib;gdi32.lib` plus the vcpkg libs (`lua libssl libcrypto zs`
  under `vcpkg_installed\x64-windows-static\lib`) and the system libs copied
  from `vs\Zephyr.vcxproj`. Cloning `vs\ProtocolTests.vcxproj` and swapping its
  one `ClCompile` is the fastest way; that is how CoreTests (40/40) and
  LicenseTests (23/23) were run on 2026-10-21.
- **`ZEPHYR_SOURCE_DIR` must not end in a backslash** in any of them. It is
  defined as `ZEPHYR_SOURCE_DIR="$(ZephyrRootNoSlash)"` with
  `<ZephyrRootNoSlash>$(ZephyrRoot.TrimEnd('\').Replace('\','/'))</ZephyrRootNoSlash>`,
  because `ZephyrRoot` ends with `\` and a backslash there escapes the closing
  quote of the C++ string literal. The symptom is a macro with a quote glued to
  its tail and a `std::filesystem` check failing on a directory that exists.
- **The incremental build can miss a header change, and a missed header change
  that adds a member is an access violation, not a compile error.** Seen
  2026-10-18: `BotDetailPanel.hpp` gained `logTab_`, the build recompiled
  `BotDetailPanel.cpp` but left `UIManager.obj` (the file holding
  `std::make_unique<BotDetailPanel>()`) eleven hours old, so the object was
  allocated `sizeof` minus four bytes. `drawOverview` then read `sayText_` four
  bytes past its true offset, `std::string::size()` came back as the low half of
  `_Myres` shifted into the high half, and `data()` came back null — `0xC0000005`
  inside `memcpy` at `UIWidgets.cpp:339`, in `seedBuffer`, on the *first* frame
  the Bot detail page drew. Nothing in the compiler output hints at it. **If a
  crash appears immediately after adding a member to a class, rebuild clean
  before reading any code.** To tell which units are stale, compare each
  `build-vs\obj\<project>\x64\<config>\*.obj` against the headers it includes.
  Attach `SetUnhandledExceptionFilter` + `StackWalk64` + `SymFromAddr` for the
  stack; symbolicate an address WER already reported with
  `llvm-symbolizer.exe --obj=Zephyr.exe <0x140000000 + fault-offset>` (the
  offline address is the module offset, the tool wants the VA).

- **Never use `-j` above 4.** Higher counts have crashed the compiler here.
- The CMake CI flags (`-DZEPHYR_WERROR=ON`, `-DZEPHYR_ENABLE_WARNINGS=ON`,
  which add `-Wconversion -Wsign-conversion`) went with the CMake tree. The VS
  projects still treat a new warning as a build break; do the same.

### Single test

Test binaries take a substring of `Suite.name` as `argv[1]`:

```powershell
.\build-vs\x64\Debug\GameTests.exe Bot.appliesInventoryUpdatePackets
```

Sockets and ports are shared, so every suite is `RUN_SERIAL TRUE` with a 180s
timeout. Tests must not reach the public internet.

### Verifying UI changes

There **is** a UI test suite now: `tests/UITests.cpp` (17 cases). It drives the
real widgets and `LoginView` through a headless ImGui context — build a frame,
focus the widget, type through `AddInputCharactersUTF8`, click through
`AddMousePosEvent` / `AddMouseButtonEvent`, then read the string or state back.
It links `Zephyr::UI`, not `Zephyr::Engine`, and lives in
`vs\UITests.vcxproj`. Two things to know before adding a case:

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

```powershell
# The CLI is gone; point a run at a copy with the environment variable.
$env:ZEPHYR_HOME="$env:TEMP\smoke-home"
$env:ZEPHYR_DEV_BYPASS_GATE="1"        # Debug builds only
.\build-vs\x64\Debug\Zephyr.exe
Select-String -Path "$env:ZEPHYR_HOME\logs\*.log" -Pattern 'imgui-error|\[WARN\]|\[ERROR\]'
```

Close the window properly (post `WM_CLOSE`); the logger buffers, so a process
killed with `Stop-Process` leaves an empty log. `tools\shutdown-repro.ps1` does
exactly this: it launches a Debug build against a throwaway `ZEPHYR_HOME`, waits,
posts `WM_CLOSE` and reports the exit code.

**Driving the real window from a script needs posted messages, not `SendKeys`.**
Typing and clicking through the foreground (`SendKeys`, `mouse_event`) silently
does nothing here because the app does not reliably hold OS focus, and the
keystrokes land in whatever window does. Post `WM_CHAR` per character,
`WM_KEYDOWN`/`WM_KEYUP` with `VK_RETURN` for Enter, and `WM_MOUSEMOVE` followed by
`WM_LBUTTONDOWN`/`WM_LBUTTONUP` with `MAKELPARAM(clientX, clientY)`; GLFW's window
proc feeds those into the same callbacks a real message would. The same scripts
must call `SetProcessDPIAware()` before `GetClientRect`/`PrintWindow`, or a 150%
display reports the gate as 460x360 and the capture is cropped. Both traps are
written up in the block at the top of this file.

On Windows use a Debug build for this: Release demands elevation (see the note at
the top of this file).

The GUI needs a Windows desktop session, and the renderer no longer needs a GPU.
`UIManager::createRenderer` asks for a hardware D3D11 device first and then
`D3D_DRIVER_TYPE_WARP`, so a VPS with no display adapter still draws through
Microsoft's software rasterizer (present on Windows 8 / Server 2012 and later).
Both paths are verified: `WorldViewTest` reports the real adapter on this machine
and `Microsoft Basic Render Driver` with `WORLDVIEW_FORCE_WARP=1`, drawing the
same 789/789 sprites either way. There is no headless mode — the GUI is the only
entry point.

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
| `ImGui::Image(tex_id, ...)` takes `ImTextureID` | takes `ImTextureRef`; the implicit ctor from `ImTextureID` still works, so a raw `ID3D11ShaderResourceView*` is fine |
| `ImTextureID` is a scalar, so compare against `ImTextureID_Invalid` | `texture != nullptr` does not compile |
| `ImGui::ColorConvertRGBAToFloat4` | not a function in this tree |

**Textures:** this build uses the D3D11 backend, which only uploads through
`ImTextureData` if a caller registers a texture with it. The renderer does not
use that path: `UI/Render/AtlasTextures.cpp` creates the `ID3D11Texture2D` and
its shader resource view itself and hands the **SRV** to ImGui as the
`ImTextureID` (an `ImTextureRef` here, built implicitly from the pointer). That
keeps the cache in charge of its own lifetime and avoids `imgui_internal.h`.

Filtering is the part that needs care. The backend's default sampler is
**linear**, which blurs pixel art, so `WorldCanvas` installs a nearest-neighbour
sampler on its own draw commands through `DrawCallback_SetSamplerNearest`. The
sampler clamps instead of wrapping, which is also what lets a mirrored sprite
(section 5.8) sample backwards without bleeding in from the other edge of the
atlas.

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
target must never see an `imgui.h`. The `zephyr_engine` static library is
built from `Core`, `Protocol`, `Network`, `Game`, `Bot`, `Proxy`, `Scripting`,
`Commands` — **no UI**. `zephyr_ui` is a separate target and is the only one
allowed to include ImGui.

Threading rule that is easy to violate: **nothing on a worker thread may touch
Lua or ImGui.** Workers publish an event; the UI reads a snapshot next frame.
Use `EventBus::publishDeferred` for anything that reaches UI or a script.

=====================================================================
4. LAYOUT
=====================================================================

- One executable, `src/main.cpp`. Everything is a static library under `src/`.
- `zephyr_engine` is a single monolithic target.
- The `vs\*.vcxproj` list their sources explicitly, so a new `.cpp` must be
  added to the project that owns it.
- Runtime state lives under `ZEPHYR_HOME` when it is set, defaulting to the
  platform user-data directory. There is no `--root` flag any more; the
  environment variable is the only override. The fonts and tile atlases are
  linked into the executable as resources (`vs\Zephyr.rc`,
  `vs\ZephyrAtlases.rc`), so nothing needs to be staged beside it.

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
| Growtopia install (Wine prefix) | `~/.wine-growtopia/drive_c/users/oka/AppData/Local/Growtopia/` |
| Growtopia install (native Windows) | `%LOCALAPPDATA%\Growtopia\` — holds `cache/items.dat` plus `cache/game/*.rttex` (`player_cosmetics4`, `player_feet16`, particles, backgrounds) |
| Real `items.dat` (v26, 16 386 items) | `<install>/cache/items.dat` |
| Real sprite atlases | `<install>/cache/game/*.rttex` |
| Embedded tile atlases (always present) | `vs\ZephyrAtlases.rc` — the eighteen `tiles_pageN.rttex`, read by `EmbeddedAtlases.cpp` |
| Reference implementations | `~/Desktop/GrowNest` (Rust, read only), `~/Desktop/GTPS` (Go, read only) |

The atlas cache only holds what the client has downloaded so far: mostly
`player_cosmetics4`, `player_feet16`, `player_pet`, `particles*` and
`tiles_page17`. **A missing on-disk `tiles_page1.rttex` does not cost anything** —
dirt, grass, stone and trees come from the **embedded** copy of that page
(`vs\ZephyrAtlases.rc`), which `AtlasTextures::decode` uses whenever
`resolvePath` finds no file. Measured 2026-10-22: a real world drew
45009/45009 tile layers as real sprites with 0 flat blocks and no `tiles_page1`
on disk. What a missing on-disk cosmetic page *does* cost is avatars: those
atlases are **not** embedded, so a worn item whose page is absent draws the
stable-colour marker (see the world-view block at the top).

Note where `resolvePath` looks: `<assetRoot>/cache/game/<file>`, **not**
`<assetRoot>/cache/<file>`. A profile whose atlases sit flat in
`%LOCALAPPDATA%\Zephyr\cache\` is therefore relying on the embedded fallback for
every tile page, which is fine, and gets no cosmetics at all. Point
`assets.game_asset_root` at a real install to get the cosmetic pages.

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
UIManager re-probes and repoints the D3D11 texture cache — a panel cannot do that
itself, because the cache belongs to the UI manager and has to be emptied while
the device is still alive. Nothing is hard coded to the Wine path and nothing is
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
    >=25 string+u32, >=26 skip1, >=27 string      (there is no >=20 gate)
```

**v27, verified 2026-10-18.** The retail client's `items.dat` is now version 27
(16 434 records, 5 748 732 bytes) and the only layout change is **one more length
prefixed string** at the end of each record; the v26 gate is unchanged and the
old file still parses identically. This was derived, not guessed: a mirror of the
layout in Python consumes the v26 file to the exact byte, and with that single
extra `readGameString` consumes all 16 434 v27 records to the exact byte (every
other candidate tail — a byte skip of 0..64, `string+u32`, `u32`, `u16+1` —
either overruns or comes up short). Without the gate the tail reads into the next
record, the stream desyncs and the last records overflow.

The failure was **invisible** for that whole time, which is the part worth
remembering: `ItemDatabase::loadFromFile` falls back to treating an unreadable
binary file as a text catalogue, and any two bytes can look like a length prefixed
string, so v27 parsed as 53 accidental "records". The app logged
`item database ready: 53 item(s) from text catalogue (v0)` at INFO with no warning
— every tile fell back to a flat id block and nothing pointed at items.dat. The
fallback now refuses a buffer containing a NUL byte, so an unknown version
reports the binary parse error instead of degrading quietly.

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

**`0x14 SetCharacterState` carries mod state, not a position.** `value` is the
local hack type, `vector_x2`/`vector_y2` are gravity/velocity, and
`jump_count`/`animation_type` are lengths biased by 126 (both references do
`jump_count - 126`). Zephyr used to multiply the last two by 32 and call it a
tile, which put a live bot at tile 128,128 in a 100x60 world — no character drawn,
every click refused. Positions come from `0x00 State` (`vector_x`/`vector_y`
world pixels) and `OnSetPos` only; `Bot::dispatchGameUpdate` no longer handles
0x14.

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

So the shape of `Bot::start()` and its handlers. **Changed 2026-10-18 (owner
request): logins no longer send the initial `join_request` — a start stops at
`Connected` ("session established, no world yet"), which `isOnline` treats as
online, and entering a world is an explicit warp.** The auto-join of
`config_.world` was removed from `Bot::start` and from `acceptLogon` (which also
covered the redirected second host); the redirect handler stays in
`Authenticating` instead of arming the tick's join retry. The conversation below
is what a *warp* (or the old login) does:

```
logon accepted  (performLogin answers kLogonAccepted with enter_game)
  └─ explicit join_request (warp)        <- primes the server; without it: silence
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
`ZEPHYR_HOME` at a copy with no saved bots.

**`ZEPHYR_HOME` must reach every component, and until 2026-10-13 it did not.**
`Storage::defaultRoot()` only consulted `ZEPHYR_HOME` and the platform
directory, so several components that build their own `Storage(defaultRoot())` —
`BotManager::load`/`save` (bots.json), `LuaManager` (scripts/), `Config`,
`License` — so `--root <copy>` moved logging, config and items to the copy while
bots and scripts stayed on the real `%LOCALAPPDATA%\Zephyr`. That is a split
brain: a run against a copy would read the real bots.json and then **write it
back**, which is how a saved bot was lost during testing.

`Storage::setDefaultRoot()` now exists and `Application::startup` calls it
before the first path is consumed. If you add a component that persists
anything, do **not** call `Storage::defaultRoot()` before startup has run — take
the root from the context or call `defaultRoot()` *after* the override is set.

Related: the logger buffers, so a launch killed with `Stop-Process` writes an
empty log. Close the window properly (post `WM_CLOSE`) before reading
`logs/zephyr.log`, or the evidence is not there.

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

- `Bot::punch` sends item id 18, which the live capture shows is the **fist**
  (`actionId::kFistItemId`), not the wrench — the local constant
  `kWrenchItemId` is a misnomer kept only for its call sites.
- `scripts/pickaxe-dirt-break.lua` is the place/break test script: it punches a
  3x3 in front of the bot empty, places one dirt per tile, then punches it back,
  checking `getTile` between steps. It is the one to run against a live server
  to exercise the tile-action codec. There is no lua binary on this machine; a
  throwaway `cl` linked against `vcpkg_installed\x64-windows-static\lib\lua.lib`
  running `luaL_loadfile` is how a Lua chunk is syntax-checked here (the same
  check `ScriptingTests` does for `examples/lua/all-api.lua`).

### 5.5e Real-client tile action codec — VERIFIED against a live capture

`docs/packet-capture.md` holds the hex. The load-bearing facts:

- A tile action is `type=3` (value = acting item, tile in int_x/int_y, player in
  vector) followed by `type=0` State with `kTileChange|kPunch|kStanding` =
  **0xA20**, or `kTileChange|kPlace|kStanding` = **0xC20**, whose value is the
  placed item id (0 when punching). `actionId::kFistItemId` is **18**.
- S2C `type=3` (net_id = actor) is the only tile-change signal: types 5/6 never
  arrive, and 8/12 arrive with no extra data. `Bot::applyTileChangeEcho` handles
  it for placements only.
- Collect: the client puts the uid in `int_x`; Mori/GrowNest put it in `value`.
  `objectActivate` sets both.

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
  mapping — and do not "fix" it without a screenshot of a real player. The
  compositing is what draws a player; the per-bot colour marker is only the
  fallback (`blocksOnly`, an empty avatar, or a clothing atlas that is not on
  disk — cosmetic pages are **not** embedded). See the world-view block at the
  top for the verified captures.
- A tile whose atlas is missing draws a flat block whose colour is a pure
  function of the item id, with the **real id printed on it** when there is
  room. That is the honest fallback; never substitute a guessed sprite.

### 5.8 Mirroring a tile (`flippedX`) — VERIFIED against the backend source

`Tile::isFlippedX()` (flag `0x0020`) is now applied. The implementation is one
line in `WorldCanvas::addSprite`: **swap `uvMin.x` and `uvMax.x`**.

That is not a trick that merely happens to work; it follows from two facts read
out of the vendored ImGui, both re-checkable:

- `imgui_impl_dx11.cpp` uses a **pass-through vertex shader**: the HLSL assigns
  `output.uv = input.uv` (`:480`) and the pixel shader samples with
  `texture0.Sample(sampler0, input.uv)` (`:533`). UVs therefore reach the sampler
  unmodified and the rasteriser interpolates them linearly across each triangle.
  There is no clamp, no `abs`, and no assumption that `uv_min.x <= uv_max.x`.
- `ImDrawList::PrimRectUV` only assigns the four corner UVs
  (`uv_b = (uv_c.x, uv_a.y)`, `uv_d = (uv_a.x, uv_c.y)`). It never inspects or
  normalises them. `AddImage` just forwards to it.

So a rect whose `uv_min.x` is **greater** than its `uv_max.x` samples the same
texels in reverse order: an exact horizontal mirror, in **one draw call**, with
no second texture, no scissor change, and no extra memory. The other two options
the brief offered are strictly worse here — a mirrored copy of the atlas doubles
VRAM per atlas (8 MB for a 1024x1024 RGBA sheet, times the cache), and "draw
twice and clip" doubles the draw calls on the hottest loop in the renderer while
perturbing the scissor rect the backend sets per clip rect.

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

**A 403 from `server_data` is not a stale version, and retrying cannot fix it.**
Measured 2026-10-22: after a burst of logins, `POST
https://www.growtopia1.com/growtopia/server_data.php` — and that host's `/` —
answered **403 Access Denied** (`errors.edgesuite.net` reference) for every
version and every header combination, while `www.growtopia2.com` answered **200**
for the same request from the same IP in the same minute. The block is per
**host and IP**; it lifts on its own. The client's answer is the alternate host:
`GrowtopiaAuthenticator::fetchServerDataWithFallback()` is the single definition,
and **every session path must use it** — the `tokenOnly()` and provider-token
branches of `BotConnection::connect` did not, so a Google-created bot failed
where a password bot logged in. `ProxyPanel`'s probe is the deliberate exception
(it measures the proxy, so it must ask the primary only). A version bump shows up
as HTTP **200** with `action|set_url` "Download Latest Version" in the *game*
login, which is a different failure at a later step.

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
| the game's text colour palette, run splitting, `colorStripped` | `src/Game/Text/ColorCodes.{hpp,cpp}` |
| rich-text log painter (wrapping + the one-row `maxWidth` mode) | `src/UI/UIWidgets.cpp` (`growtopiaText`) |
| world model, tile parsing, dropped items, npcs | `src/Game/World/World.{hpp,cpp}` |
| per bot world wrapper | `src/Bot/World/BotWorld.{hpp,cpp}` |
| RTTEX decode | `src/Game/Render/Rttex.{hpp,cpp}` |
| sprite rects, connection rules, tree and sprite compositing | `src/Game/Render/SpriteAtlas.{hpp,cpp}` |
| D3D11 texture cache (SRVs), LRU, load budget | `src/UI/Render/AtlasTextures.{hpp,cpp}` |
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
| crash handler: stack trace, registers, modules, minidump | `src/Core/CrashHandler.{hpp,cpp}` |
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
- `ZEPHYR_SOURCE_DIR` is defined per test project in `vs\*.vcxproj` so a test
  can reach files in the source tree. Test binaries run from `build-vs\x64\<cfg>`,
  so nothing relative works.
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
`ConsolePanel` and `ProxyPanel` do. Follow that pattern rather than inventing a
new one.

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
appears to come from elsewhere. Zephyr proxies both halves, per bot.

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
was **replaced** on 2026-10-13, per the owner's explicit approval (AF-1), and the
engine behind it (`ProxyManager`, `HttpProxy`, …) was **deleted** on 2026-10-21
(see the block at the top). Nothing listens on `127.0.0.1:18080` any more. The
page is about **outbound SOCKS5 proxying for bots**, which is the half the app
actually uses.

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
(`kOfflineLockSeconds`, **7 days** — raised from 30 minutes on 2026-10-18 because
this product's users run through SOCKS5 proxies, so an unreachable server is
routine rather than an incident) and past that the app reports `reason ==
"grace"` and stops — at which point the trade has tipped the other way.

The code is stored beside the envelope under `license.code`, because a heartbeat
has nothing to quote without it, and cleared with it so a later sign-in cannot
heartbeat against the previous license's code.

`machineId()` composes several signals rather than one — `MachineGuid`, the
volume name and serial, and CPUID. Each is length-prefixed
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
   never in `zephyr.json`. `license.key`, `license.edition` and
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

**An unknown feature name is skipped, not fatal.** A license outlives the build
that minted it. `proxy`, `packet_inspector` and `mitm` were removed with the
local MITM proxy on 2026-10-21, but every license issued before that still
carries them, and the license server's tier list used to mint them. Rejecting
the payload locked those customers out with `LICENSE_MALFORMED: license
references an unknown feature: proxy`. `LicenseData::fromJson` now logs
`license grants unknown feature '<name>'; ignoring` and keeps the edition, the
bot cap and every feature this build still knows. That is fail-closed: the
payload is signature verified, and a name with no `Feature` enum value can only
grant something this build cannot check. Do not "fix" it by adding a tombstone
enum value — the next retired feature would need another one.

**The server stopped minting them on 2026-10-22.** `FEATURE_NAMES`,
`FREE_FEATURES`, `PREMIUM_FEATURES` and `VIP_FEATURES` in
`src/domain/tiers.ts` lost `proxy`, `packet_inspector` and `mitm`, so
`featuresFor(tier)` now emits exactly the client's ten names; the doc comment
and the README's tier table were corrected to match, and the Premium/VIP blurbs
in `src/domain/pricing.ts` no longer sell a capability that does not exist. The
tolerance above is for licenses already in the wild, not a licence to keep
minting names the client cannot grant — a name it ignores is a feature the buyer
paid for and did not get.

Server: `~/Desktop/Project/luminous-license-server`, Node + TypeScript + Fastify +
`node:sqlite` + discord.js. **Its suite is not green on this machine: 166 tests,
132 pass, 34 fail**, and every failure is in two files that have nothing to do
with the feature vocabulary — `tests/integration-auth.test.ts` (10, the OAuth
routes answering 401/undefined) and `tests/integration-deposits.test.ts` (24,
price/voucher message text). The files that *are* about the vocabulary pass:
`tests/unit-domain.test.ts` 23/23 and `tests/integration-legacy-activate.test.ts`
**13/13**. That last one needed a real fix on 2026-10-22:
`revokeOthersForLicense`'s SQL is `id <> $4` against a `uuid` column and
`src/services/internal.ts` passed `''` for `keepSessionId`, which SQLite tolerates
and Postgres refuses (`22P02 invalid input syntax for type uuid: ""`), so
"revoking in Discord stops the app on its next call" threw instead of revoking.
The parameter is `string | null` now and the predicate is
`($4::uuid IS NULL OR id <> $4)` — **pass `null`, never `''`**, for "keep
nothing". `npm run
keygen` writes the private key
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
  ASan found this in the two local proxy classes that used to live in
  `src/Proxy` (deleted 2026-10-21, but the rule outlives them): each spawned a
  per-connection worker that read its members through `this`, and the owner's
  destructor deleted the object while a tunnel was still pumping. It reproduced
  roughly one run in six as `malloc(): unaligned tcache chunk detected` or
  `corrupted double-linked list`, with no useful stack, because the freed memory
  was a `std::vector` inside the proxy. The rule: **no `.detach()` on a thread
  whose body touches a member.** Join in `stop()`, after closing the listener so
  no new worker starts. With the CMake/sanitizer tree gone there is nothing to
  re-run this under ASan on this machine, so keep the rule by reading rather
  than by testing.
- A `std::atomic<bool>` plus a `std::mutex` around a *reason string* is a common
  pairing here; note that `std::lock_guard` deduces a `const std::mutex` from a
  `const` `this` and will not compile. `AppContext::licenseRefusalReason` uses an
  explicit `const_cast` on the mutex rather than marking it `mutable`, because
  the heartbeat task genuinely writes it and `mutable` would hide that.
- **`LogSink` writes are asynchronous.** `Logger::drain()` empties the queue it
  sees; a record logged immediately after can land in the next batch. Tests that
  assert a sink received something must poll with a bounded retry rather than
  checking once. `Logger.sinksReceiveRecords` in `CoreTests.cpp` is the example.
- **`Logger::isEnabled` is a severity *floor*, and until 2026-10-18 it was
  inverted.** `logging.level` is the quietest thing worth recording, so the
  predicate is `level >= level_`. It read `level <= level_`, which with the
  default (`info`) enabled Trace/Debug/Info and discarded **every** Warn, Error
  and Fatal record in the process — the whole log file held 0 WARN and 0 ERROR
  lines. A failed login logs its reason at Warn (`BotConnection::publishError`,
  `Bot::start`), so the UI showed `authenticating -> error` with no cause
  anywhere, which read as a mystery server refusal. If a failure ever again
  appears without a reason, check this predicate first. `Application::setupLogging`
  clamps `level < Info` to Info under `NDEBUG` (it used to clamp only `Debug`,
  which was harmless while the comparison was backwards and a token leak once it
  was not).
- **A code default that a config key overrides is not a fix.** `AtlasTextures`
  was raised 24 → 512 to stop the world canvas blinking, but
  `UIManager::refreshAssets` reads `assets.atlas_cache_size`, and both the
  `Config` default and every existing `config/zephyr.json` still said 24 — so
  the fix reached new installs only through the code default, and the running
  profile kept thrashing. When changing a default, grep for the config key.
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
asset whose key matches `discord.large_image` (default `zephyr`), and set
`discord.app_id` to the numeric Application ID. `discord.invite_url` defaults to
`bit.ly/LuminousHub`, the same link the footer uses.

`Core/Version.hpp` holds the version constant that appears in the presence.
