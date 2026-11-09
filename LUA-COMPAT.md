# LUA-COMPAT.md — Porting Foreign Lua Dialects to Zephyr

> **For AI models doing the porting.** This document is written so a model can read
> it once and then translate a Lucifer / SylphieJS / GTBot-JS-style script into
> something Zephyr actually runs. It is not a tutorial for humans; the human-facing
> guide is `scripting.md` (Indonesian) and the API reference is `docs/scripting.md`.
>
> **Ringkasan singkat (Indonesia):** Panduan ini menjelaskan cara memindahkan script
> dari dialek Lua lain (Lucifer, SylphieJS, GTBot-JS) ke Zephyr: peta nama fungsi,
> perbedaan event, perbedaan `bot.status`, perilaku `findPath` yang berjalan (bukan
> sekadar mengembalikan path), `auto_reconnect` yang benar-benar tersimpan,
> `Webhook.new`, `addBot` dalam bentuk tabel, dan hal-hal yang sengaja tidak diport.
> Baca bagian "Deliberate gaps" sebelum menulis kode kompatibilitas.

---

## 1. Ground rules of the Zephyr runtime

- **Lua 5.4**, one `lua_State` per script, one cooperative coroutine, one copy of
  the API. Scripts share the frame loop; there are no OS threads. `runThread(fn)`
  runs `fn` inline.
- Scripts live in `<exe dir>/scripts`, created on start. Not under `%LOCALAPPDATA%`.
- No filesystem outside the script directory: `file.read`/`file.write` (and the
  Lucifer aliases `read`/`write`) refuse a path outside it. No `io.*`, no `os.*`.
- Networking is `http.get`/`http.post` through the engine's async client. No
  sockets, no `require` of arbitrary modules.
- Each script is bound to **one bot** (or none). `getBot()` returns the bound bot.
  `getBot(id)` / `getBots()` reach the others.
- A script's `on*` handlers are global functions with the reference name
  (`onWorldJoin`, `onTileChange`, `onPlayerJoin`, `onPlayerLeave`, `onChat`,
  `onPacket`, `onConnect`, `onDisconnect`, `onConsole`, `onTick`). No `listen()`
  is required, though `listen("chat")` still works. `onLogin` is deliberately
  rejected — there is nothing to fire it from.
- `bot.status` returns the **Lucifer/SylphieJS six-word vocabulary**, not the
  engine state. See section 5. This is the #1 porting trap.
- `sleep(ms)` yields; resume is driven by `LuaRuntime::runDueTimers`. A chunk
  that yields inside `sleep` reports success, so use `state()` / `suspended()`,
  not the run result, to decide whether a script is still running.

## 2. Dialect name mapping

### 2.1 Lucifer → Zephyr

| Lucifer | Zephyr | Notes |
|---|---|---|
| `bot:connect()` / `bot:disconnect()` | `bot:connect()` / `bot:disconnect()` | same |
| `bot:warp(world)` / `bot:join(world)` | `bot:warp(world)` / `bot:join(world)` | `warp` rides the Warp pacer (3000 ms default + jitter); `join` is the raw verb |
| `bot:walkTo(x, y)` | `bot:walkTo(x, y)` | precomputed path, paced per step |
| `bot:findPath(x, y)` | `bot:findPath(x, y)` | **now actually walks and yields** (see 6) |
| `bot:getPath(x, y)` | `bot:getPath(x, y)` | read-only route, unchanged |
| `bot:punch(x, y)` / `bot:hit(...)` | `bot:punch(x, y)` / `bot:hit(...)` | fist is item 18 |
| `bot:place(x, y, item)` | `bot:place(x, y, item)` | |
| `bot:drop(id)` / `bot:fastDrop(id, count)` | `bot:drop(id)` / `bot:fastDrop(id, count)` | `fastDrop` accepts and ignores the count |
| `bot:trash(id)` / `bot:fastTrash(id, count)` | `bot:trash(id)` / `bot:fastTrash(id, count)` | |
| `bot:wear(id[, slot])` / `bot:use(...)` | `bot:wear(id[, slot])` / `bot:use(...)` | |
| `bot:say(text)` | `bot:say(text)` | text action `action\|input\n\|text\|...` |
| `bot:dialogReturn(name, fields)` | `bot:dialogReturn(name, fields)` | |
| `bot:getWorld()` / `getTile` / `getTiles` | `bot:getWorld()` / `getTile` / `getTiles` | |
| `bot:getInventory()` / `getItem` / `getItemCount` | same | |
| `bot:getPlayers()` / `getPlayer` / `findPlayer` | same | |
| `bot:getLog()` / `getConsole()` | `bot:getLog()` / `bot:getConsole()` | |
| `bot:auto_reconnect` (property) | `bot.auto_reconnect` | **now persisted and live** (see 7) |
| `bot.status` | `bot.status` | six words (see 5) |
| `bot:state()` | `bot:state()` | engine state string |
| `read(path)` / `write(path, content)` | `read(path)` / `write(path, content)` | Lucifer aliases, installed only if the global is still nil |
| `getUsername()` | `getUsername()` | Lucifer alias |
| `removeBot([name])` | `removeBot([name])` | Lucifer alias |
| `getWorldManager()` | `getWorldManager()` | Lucifer alias (rotation) |
| `removeColor(text)` | `removeColor(text)` | strips Growtopia colour codes |
| `getProxyManager()` | `getProxyManager()` | returns `{ mode, label }` |
| `after(ms, fn)` / `every(ms, fn)` / `stopTimer(h)` | same | |
| `sleep(ms)` | `sleep(ms)` | yields |
| `Webhook.new(url)` | `Webhook.new(url)` | (see 8) |
| `addBot(details)` | `addBot(details)` | table form (see 9) |
| `getInfo(id)` | `getInfo(id)` | **id form** (see 10) |
| `runThread(fn, ...)` | `runThread(fn, ...)` | inline only, no thread |
| `bot.rotation.*` | `zephyr.rotation.*` | sub-table (see 11) |

### 2.2 SylphieJS → Zephyr

| SylphieJS | Zephyr |
|---|---|
| `bot.status` | `bot.status` (same six words) |
| `bot:findPath(x, y)` | `bot:findPath(x, y)` (now walks) |
| `bot:getPath(x, y)` | `bot:getPath(x, y)` (read-only) |
| `bot.auto_reconnect` | `bot.auto_reconnect` |
| `chat()` / `world()` / `position()` | `chat()` / `world()` / `position()` aliases (registered where the bot is reachable) |
| `clearConsole()` | `clearConsole()` |
| `after` / `every` / `stopTimer` | same |
| `getBotId()` | `getBotId()` |
| `log` / `print` | `log` / `print` |

### 2.3 GTBot-JS → Zephyr (conceptual)

GTBot-JS is JavaScript, not Lua, so there is no line-for-line port. Map these
concepts:

- `client.warp(name)` → `bot:warp(name)` (paced, refuses same world).
- `client.walk(x, y)` / `client.walkTo` → `bot:walkTo(x, y)` / `bot:moveTo`.
- `bot.status` (string) → `bot.status` (same words).
- `autoReconnect` → `bot.auto_reconnect`.
- `client.say(text)` → `bot:say(text)`.

### 2.4 Aliases that already exist (do not re-add)

`hit` = `punch`, `active` = `activate`, `face` = `setDirection`, `use` = `wear`,
`collect` = `collectObject`, `sendPacketText` = `sendPacket`, `getX`/`getY` = `x`/`y`,
`walkms`/`tilems`/`chatms`/`dropms`/`warpms`/`jitterms` are the pacing setters.

## 3. Event model

Zephyr publishes events both as global functions (`onWorldJoin(...)`) and via
`listen("world_join", fn)`. The `Event` enum keys are:

`packet`, `world_enter`, `world_join`, `world_leave`, `bot_connect`, `connect`,
`bot_disconnect`, `disconnect`, `console`, `tick`, `player_join`, `player_leave`,
`chat`, `game_message`, `tile_change`.

Payloads follow GTBot-JS where applicable (`world.name`, `player.netId`,
`onChat(player, message)`). `onLogin` is deliberately absent.

## 4. Globals and enums

Globals: `log`, `print`, `sleep`, `zephyrVersion`, `now`, `getBotId`, `addBot`,
`removeColor`, `runThread`, `getProxyManager`, `after`, `every`, `stopTimer`,
`clearConsole`.

Enums (plain name → string tables, so `Platform.macos == "macos"`):

- `Platform`: `windows`, `android`, `macos`, `linux`, `unknown`
- `BotStatus`: `offline`, `connecting`, `online`, `wrong_password`,
  `maintenance`, `captcha_requested`, `suspended`, `error`
- `Proxy`: `none`, `http`, `https`, `socks5`
- `VariantType`: `float`, `string`, `vec2`, `vec3`, `uint`, `entity`,
  `component`, `rect`, `int`
- `Event`: see section 3

Classes: `Vector2`, `Vector3`, `Variant`, `VariantList`, `Packet`, `RtVar`.

Http/file: `http.get(url, callback)`, `http.post(url, body, callback)`,
`file.read(path)`, `file.write(path, content)`.

`zephyr.rotation` sub-table: `configure`, `start`, `stop`.

## 5. The `bot.status` trap (read this first)

`docs/scripting.md` has always shown `while bot.status ~= BotStatus.online do`.
`BotStatus` is a name → string table with `online == "online"`. The **property**
`bot.status` (note: the property, not `bot:state()`) returns the Lucifer/SylphieJS
six-word vocabulary:

| Engine state | `bot.status` |
|---|---|
| Created / Disconnected / Disconnecting | `offline` |
| Connecting / Authenticating / JoiningServer / Reconnecting | `connecting` |
| Connected / EnteringWorld / InWorld | `online` |
| Banned | `suspended` |
| Error | `error` |

Plus `wrong_password`, `maintenance`, `captcha_requested` in the `BotStatus` enum
table for reference comparisons.

**The bug this fixes:** returning the engine display name (`"in world"`,
`"connected"`) made `bot.status ~= BotStatus.online` true forever, so a
script's reconnect loop spun on `bot:connect()` and never proceeded. Use
`bot:state()` when you need the exact engine state.

## 6. `findPath` now walks; `getPath` stays read-only

They used to be the same function. Docs called `findPath` an alias of `getPath`,
so `bot:findPath(x, y)` returned a path table and never moved the bot, and a
script that hit a tile right after the call acted from the old position.

Now:

- `bot:findPath(x, y)` starts the shared click-to-walk destination and **yields
  the script** (100 ms probes, C-function continuation via `lua_yieldk`, the same
  resume protocol `sleep` uses) until the bot arrives, the walk ends, or a
  distance-derived deadline passes (10 s … ~5 min by the bot's walk pace). On
  timeout it calls `stopWalk` so the next command is not fighting a stale
  destination. Returns `true` on arrival, `false, message` otherwise.
- `bot:getPath(x, y)` keeps returning the route table, which is what
  `#bot:getPath(...) > 0` in the same script uses.

Do not "fix" this by making them equal again.

## 7. `auto_reconnect` is real now

`bot.auto_reconnect = true` used to be swallowed: `botNewIndex` handled only
`auto_collect`/`collect_range` and silently stored everything else in the side
table. It now writes `BotConfig::autoReconnect` **and** pushes the flag into the
live `ConnectionSettings`, saves `bots.json`, and reads back through
`bot.auto_reconnect`.

## 8. `Webhook.new(url)`

A table with `username`, `avatar_url`, `content` fields and `send()`, which posts
`{content, username?, avatar_url?}` as JSON through the engine's async HTTP
client (`HttpClient::postJson` on the task pool). Only the three fields
Discord's webhook API takes are sent; embeds/files/threads are ignored rather
than half-implemented. JSON escaping covers quotes, backslashes, control
characters and `\n\r\t`.

Installed only when the global is still nil (same rule as every other compat
alias).

## 9. `addBot` table form

`addBot(details)` where `details = { name = ..., ltoken = ... }` (or `token` /
`secret` — all three spellings are accepted). `details.token` may also be a full
SylphieJS/Tempo token line (`public_key|token|mac|rid|hash|platform`), and a
leading `@name` segment is skipped. `name` keys the stored token; when blank, the
token's own segment is used. Returns the bot id or `nil, error`.

The ltoken-only path skips the password handshake and goes straight to ENet
(still fetches `server_data` for host/port).

## 10. `getInfo("242")` is an id, not a name

`getInfo` falls back to the script context's item database when no bot is
attached, so `getInfo("242")` (a string id) resolves. Do not assume a name.

## 11. `zephyr.rotation` sub-table

`zephyr.rotation.configure`, `.start`, `.stop`. Lucifer's `getWorldManager()`:
`addFarm(...)`, `addStorage(...)`, `selectAll()`, `apply()` and
`bot.rotation.enabled/status` map to the same per-bot plan. This is a
compatibility subset, not a complete Lucifer runtime: pack storage, auto-buy,
wearables, webhook notifications and all Lucifer rotation settings are not
implemented.

## 12. Deliberate gaps (do not port these)

- `runThread` — the runtime has one cooperative thread; the binding runs `fn`
  inline. Do not promise concurrency.
- `addUbiBot` — no Google/Ubisoft password flow.
- `bot.auto_farm` / `bot.auto_fish` / `bot.auto_cook` namespaces — these are
  bot behaviours, not API surface. A script writing `bot.auto_farm.enabled`
  sets a field nothing reads.
- Lucifer's `ltoken` as `base64(_token=...&growId=...&password=...)` — unproven;
  this repo treats ltoken as an opaque server token. Left out.
- `bot:isInWorld(world)` semantics differ: Zephyr's `bot:isInWorld()` takes no
  argument and reports the current session. A Lucifer script's
  `if bot:isInWorld(world) then bot:warp(...)` looks inverted and is left
  untouched.

## 13. Honest no-ops

`setMac`, `setRid`, `updateBot` are registered and return OK without doing
anything (the server owns identity). `bot.level` is always `nil` (not on the
wire). `Player.altName` is always `""`. `walkms`/`tilems`/etc. are setters, not
queries.

## 14. Error codes you will see

`BOT_NOT_CONNECTED`, `BOT_ALREADY_IN_WORLD`, `BOT_PATH_INVALIDATED`,
`BOT_ACTION_RATE_LIMITED` (carries `retry_after_ms`), `INVALID_ARGUMENT`,
`BOT_CREDENTIALS_MISSING`, `LICENSE_*`. A paced-out action is **not** an error —
check `pacedOut(status)`.

## 15. Worked example: a Lucifer-style farm loop

```lua
-- ported: status vocabulary + walking findPath + auto_reconnect + Webhook
local bot = getBot()
bot.auto_reconnect = true

local hook = Webhook.new("https://discord.com/api/webhooks/.../...")
hook.username = "Zephyr"
hook.content = "farm started"

while bot.status ~= BotStatus.online do
    bot:connect()
    sleep(1000)
end

hook:send()

while true do
    if bot.status ~= BotStatus.online then
        sleep(2000)
    else
        local ok, msg = bot:findPath(10, 5)
        if not ok then
            log("walk failed: " .. tostring(msg))
        end
        sleep(100)
    end
end
```

Note: `bot:findPath` **yields** the script; do not wrap it in a tight loop
without `sleep`.

## 16. Porting checklist

1. Replace every `bot.status` comparison with the six-word vocabulary (section 5).
2. Split `findPath` callers: walking ones keep `findPath`; read-only ones use
   `getPath`.
3. Set `bot.auto_reconnect` explicitly if the script relies on it.
4. Replace Lucifer `runThread` with inline calls.
5. Replace `bot.auto_farm.*` with Zephyr tasks/presets or remove.
6. Replace Lucifer webhook/embed calls with `Webhook.new(url)` (three fields only).
7. Use `addBot({ name = ..., ltoken = ... })` for token import; accept
   `token`/`secret`.
8. Use `getInfo("242")` (string id) for item lookups without a bot.
9. Do not assume `bot.level`, `Player.altName`, or `runThread` threads exist.
10. Test with `examples/lua/all-api.lua` as a smoke (it compiles every binding).

## 17. Source of truth

- `src/Scripting/Bindings/*.cpp` — the actual method tables.
- `docs/scripting.md` — authoritative API reference.
- `scripting.md` — human-facing guide (Indonesian).
- `AGENTS.md` — verified facts and traps.
- `examples/lua/new-api-demo.lua`, `examples/lua/all-api.lua` — executable tours.

If this document disagrees with `src/Scripting/Bindings/*.cpp`, the C++ wins.
