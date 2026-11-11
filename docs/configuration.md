# Configuration

The state tree lives under `ZEPHYR_HOME`, or the platform user-data directory
when that variable is absent. `config/zephyr.json` holds the settings; it is
written when a setting changes and on exit.

There is **no command line**: the flags the early builds had (`--root`,
`--config`, `--set`, `--exec`, `--headless`) are gone, and every invocation
without a flag exits with the usage text. Two mechanisms change settings:

- **Persistent** — edit `config/zephyr.json`, or use the **Settings** panel and
  the switches on the panels themselves.
- **Per run** — the Settings page and the panel switches write to the file and
  save it, so the change survives the next start.

Keys are addressed as `section.key`. An unknown key is not an error: it is
stored and preserved, so a configuration written by a newer build survives a
downgrade.

The file only ever holds what **differs from the compiled-in defaults**, plus
the lines the user's own file named. A line the user deleted goes back to the
default; a line the user left at its default stays in the file so it stays
discoverable.

Every key in the tables below is read by the code. A key that nothing reads is
a setting that cannot do anything, and `Config.everySchemaKeyIsReadByTheCode`
in `CoreTests` fails when one appears.

## general

The section is empty. There is no language switch (the interface is English),
one theme (graphite, `src/UI/UITheme.hpp`) and no window behaviour to
configure.

## appearance

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `ui_scale` | number | `1.0` | Widget scale multiplier |
| `accent` | string | `#D4D4DA` | Accent colour, `#RRGGBB`. Overrides the theme's neutral accent at runtime; a stale value here silently keeps the old accent |
| `font_scale` | number | `1.0` | Font scale multiplier |
| `rounding` | number | `8.0` | Corner rounding in pixels |
| `compact_rows` | bool | `true` | Tighter row height |

## assets

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `game_asset_root` | string | *(empty)* | The game's own install directory. Empty means "detect it" |
| `auto_detect` | bool | `true` | Look for the install when the root is empty |
| `atlas_load_budget` | int | `2` | Sprite atlases loaded per frame |
| `atlas_cache_size` | int | `512` | Composites kept in the sprite cache |

The tile atlases are compiled into the executable, so a machine with no install
still draws real sprites; nothing is downloaded at run time.

## network

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `connect_timeout_ms` | int | `10000` | How long a bot waits for the game socket to connect |

There is no host or port key: the address comes from the `server_data`
handshake, and a value offered here would be a guess that quietly sends a bot
to the wrong machine.

## proxy

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `force_direct` | bool | `false` | The Google sign-in fetches its entry URL directly, ignoring the proxies |

The proxy pool itself is not configuration: it lives in
`config/proxy_pool.json`, with the passwords in `SecureStorage`.

## ui

The view preferences of the panels. They change what a page shows and never
what the app does.

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `fleet_online_only` | bool | `false` | The fleet page hides the bots that are offline |
| `players_local_only` | bool | `false` | The player list shows the bot's own player only |
| `growscan_auto` | bool | `true` | The GrowScan page rescans when the world changes |
| `growscan_only_gems` | bool | `false` | The GrowScan page shows the gem drops only |

## bots

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `tick_rate_ms` | int | `50` | The bot manager's tick interval |
| `max_bots` | int | `16` | The user's own guard rail on concurrent bots |
| `auto_start` | bool | `false` | Start the saved bots on launch |
| `reconnect_max_delay_ms` | int | `60000` | The ceiling for the backoff between two automatic login attempts |
| `remember_credentials` | bool | `true` | Offer to store a new bot's password in `SecureStorage` |
| `pathfinding_max_nodes` | int | `20000` | The pathfinder's safety valve on a huge world |

The per-bot settings live in the bot's own profile (`bots/bots.json`), not
here: whether a bot reconnects, how long it waits, whether it leaves the world
for a moderator, its pacing and its proxy are all per bot. A global switch
over them would silently undo what the user chose for one bot.

## scripts

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `instruction_budget` | int | `2000000` | Lua instructions per resume slice; `0` disables the hook |
| `allow_file_io` | bool | `true` | Let a script read and write files under `script_root` |
| `allow_http` | bool | `true` | Let a script reach the network |
| `script_root` | string | `scripts` | The directory scanned for scripts |

Turning a permission off makes the call refuse with a message, rather than
removing the module: a script that asks for something it may not have gets an
answer it can report, not a silent nil.

Memory is capped in code (`LuaRuntime.hpp`), not by a configuration key.

## logging

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `level` | string | `info` | `trace`, `debug`, `info`, `warn`, `error` |
| `file_logging` | bool | `true` | Write `logs/zephyr.log` |
| `file_name` | string | `zephyr.log` | Log file name |
| `max_file_bytes` | int | `4194304` | Rotate at this size |
| `max_files` | int | `5` | Rotated files to keep |
| `console_sink` | bool | `true` | Mirror records to the terminal |
| `ui_capacity` | int | `5000` | Records kept in the Console page ring buffer (floored at 100) |
| `ui_autoscroll` | bool | `true` | The Console page follows the newest record |
| `ui_timestamps` | bool | `true` | The Console page shows the time of each record |

A release build floors the level at `info`, whatever the file says: the debug
stream carries licence and handshake internals.

## discord

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `show_party` | bool | `true` | Show the party size in the presence |

The presence's own identity (application id, large image) is compiled in
(`src/Core/DiscordConstants.hpp`) and is not configuration.

## storage

The section is empty. The state root is `ZEPHYR_HOME` or the platform
directory, and the log files rotate by count (`logging.max_files`), not by age.

## advanced

The section is empty. The packet log, the verbosity and the error handling are
per bot (the packet gates in the bot's own profile) or compiled in.

## updates

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `manifest_url` | string | *(empty)* | Release manifest; empty disables the checker |
| `check_on_startup` | bool | `false` | Check once during startup |
| `minimum_interval_hours` | int | `6` | Floor between two checks |

With an empty `manifest_url` the application makes no outbound update request,
and `update check` returns `UPDATE_DISABLED`. See
[updates.md](updates.md).

## license

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `activation_url` | string | *(empty)* | License server base URL. Empty uses the production endpoint compiled into the app. |

The license is **not** a config key. A code is exchanged with the server once,
and the signed envelope that comes back is written to `SecureStorage` under
`license.envelope`, which on Linux is a `0600` file in the config directory and
on Windows is DPAPI. Nothing readable ends up in `zephyr.json`.

The flow on first launch is: the window shows a login gate, you paste the code
from your Discord DM, the app posts it to `<activation_url>/v1/activate`, the
server binds the code to this machine on first use and returns an envelope, the
app verifies the signature with the public key compiled into
`src/Core/LicenseKeys.hpp` and stores it. Every later launch verifies the stored
envelope **offline**, with no network request, so a machine that cannot reach
the server still starts.

`Settings ▸ License` shows the same state, redeems a code, edits
`activation_url`, and clears this PC. Clearing removes the stored envelope, not
just the in-memory license.

### What the license controls

| Field | Effect |
| --- | --- |
| `max_bots` | Hard cap on running bots. `0`, or a payload with no such field, means unlimited |
| `machine_id` | Present means one PC only; a mismatch is refused as `LICENSE_MACHINE_MISMATCH` |
| `expires_at` | `0` is perpetual |

`bots.max_bots` in the config is a *separate*, lower guard rail. The stricter of
the two applies, and a cap the license imposes is reported as
`LICENSE_BOT_LIMIT_EXCEEDED` — raising the number in the config file does not
raise what was paid for.

A `max_bots` that is not an integer is rejected outright rather than being read
as `0`. Reading it as `0` would turn a typo in the minting tool into an
unlimited license, which is the one direction a mistake must not go.
