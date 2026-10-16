# Configuration

The state tree lives under the root passed with `--root`, or the platform user
data directory when the flag is absent. `config/sylphie.json` is written on exit
and on every `save` command. `--config` loads a different file instead.

Two mechanisms change settings:

- **Persistent** — edit the file, or use the **Settings** panel in the UI.
- **Per run** — `--set section.key value` on the command line, applied on top of
  the stored document without writing it back.

Keys are addressed as `section.key`. An unknown key is not an error: it is
stored and preserved, so a configuration written by a newer build survives a
downgrade.

## general

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `language` | string | `en` | UI language |
| `start_minimized` | bool | `false` | Start hidden in the tray |
| `minimize_to_tray` | bool | `false` | Closing the window hides instead of exits |
| `confirm_on_exit` | bool | `true` | Ask before quitting |
| `theme` | string | `dark` | `dark` or `light` |
| `first_run` | bool | `true` | Cleared after the first successful start |

## appearance

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `ui_scale` | number | `1.0` | Widget scale multiplier |
| `accent` | string | `#D4D4DA` | Accent colour, `#RRGGBB`. Overrides the theme's neutral accent at runtime; a stale value here silently keeps the old accent |
| `font_scale` | number | `1.0` | Font scale multiplier |
| `show_fps` | bool | `true` | Show the frame rate overlay |
| `rounding` | number | `4.0` | Corner rounding in pixels |
| `compact_rows` | bool | `false` | Tighter row height |

## network

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `login_server` | string | `growtopia1.com` | Login host |
| `login_port` | int | `1701` | Login port |
| `game_port` | int | `1702` | Game port |
| `http_port` | int | `80` | HTTP port for the plain proxy |
| `connect_timeout_ms` | int | `10000` | Connect timeout |
| `read_timeout_ms` | int | `15000` | Read timeout |
| `keepalive_ms` | int | `4000` | Keep-alive ping interval |
| `socks5_host` | string | *(empty)* | SOCKS5 host; empty means direct |
| `socks5_port` | int | `1080` | SOCKS5 port |
| `socks5_user` | string | *(empty)* | SOCKS5 username |
| `enable_tcp_nodelay` | bool | `true` | Disable Nagle's algorithm |

## proxy

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `http_enabled` | bool | `true` | Plain HTTP listener |
| `http_host` | string | `127.0.0.1` | Bind address |
| `http_port` | int | `18080` | Bind port |
| `https_enabled` | bool | `false` | HTTPS `CONNECT` listener |
| `https_port` | int | `18443` | Bind port |
| `tcp_enabled` | bool | `false` | Raw TCP listener |
| `tcp_port` | int | `18081` | Bind port |
| `tcp_upstream_host` | string | *(empty)* | Upstream host for the TCP listener |
| `tcp_upstream_port` | int | `1701` | Upstream port for the TCP listener |
| `capture_packets` | bool | `true` | Keep decoded packets for the inspector |
| `packet_retention` | int | `10000` | Ring buffer size for captured packets |
| `mitm_enabled` | bool | `false` | Reserved; TLS is never terminated |
| `mitm_hosts` | string | *(empty)* | Reserved; comma separated |

`mitm_enabled` and `mitm_hosts` are read for forward compatibility and have no
effect. The HTTPS proxy forwards `CONNECT` tunnels as opaque bytes and cannot
read or modify TLS traffic.

## bots

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `tick_rate_ms` | int | `50` | Per-bot tick interval |
| `max_bots` | int | `16` | Concurrent session ceiling |
| `auto_reconnect` | bool | `true` | Reconnect after a drop |
| `reconnect_delay_ms` | int | `5000` | First reconnect delay |
| `reconnect_max_delay_ms` | int | `60000` | Backoff ceiling |
| `default_world` | string | `FARM` | World joined when a bot names none |
| `remember_credentials` | bool | `true` | Store credentials in `SecureStorage` |
| `pathfinding_max_nodes` | int | `20000` | Node ceiling for path searches |

## scripts

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `autorun` | bool | `false` | Run every script at startup |
| `instruction_budget` | int | `2000000` | Lua instructions per resume slice |
| `allow_file_io` | bool | `true` | Expose the `file` module |
| `allow_http` | bool | `true` | Expose the `http` module |
| `allow_console` | bool | `true` | Expose `console.log` |
| `script_root` | string | `scripts` | Directory scanned for scripts |

Turning a permission off removes the module from the sandbox, so a script cannot
reach it by name.

## logging

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `level` | string | `info` | `trace`, `debug`, `info`, `warn`, `error` |
| `file_logging` | bool | `true` | Write `logs/sylphie.log` |
| `file_name` | string | `sylphie.log` | Log file name |
| `max_file_bytes` | int | `4194304` | Rotate at this size |
| `max_files` | int | `5` | Rotated files to keep |
| `console_sink` | bool | `true` | Mirror records to the terminal |
| `ui_sink` | bool | `true` | Mirror records to the console panel |
| `ui_capacity` | int | `5000` | Records kept in the Console page ring buffer (floored at 100) |

## storage

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `root` | string | *(empty)* | State root; `--root` wins over this |
| `keep_days` | int | `14` | Retention for cached data |

## advanced

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `verbose_protocol` | bool | `false` | Log every packet field |
| `packet_capture_raw` | bool | `true` | Keep raw bytes alongside decoded packets |
| `thread_count` | int | `0` | Worker threads; `0` means hardware concurrency |
| `assert_on_error` | bool | `false` | Abort on an internal invariant failure |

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
| `activation_url` | string | *(empty)* | License server base URL. Empty means the built in `http://127.0.0.1:8787` |

The license is **not** a config key. A code is exchanged with the server once,
and the signed envelope that comes back is written to `SecureStorage` under
`license.envelope`, which on Linux is a `0600` file in the config directory and
on Windows is DPAPI. Nothing readable ends up in `sylphie.json`.

The flow on first launch is: the window shows a login gate, you paste the code
from your Discord DM, the app posts it to `<activation_url>/v1/activate`, the
server binds the code to this machine on first use and returns an envelope, the
app verifies the signature with the public key compiled into
`src/Core/LicenseKeys.hpp` and stores it. Every later launch verifies the stored
envelope **offline**, with no network request, so a machine that cannot reach
the server still starts.

The GUI shows the gate until a stored license verifies. `--headless` and
`--exec` are not gated: they are what CI and provisioning use. Redeeming from a
terminal instead of the gate is the same exchange:

```sh
Sylphie --headless --exec 'license signin LUM-XXXX-XXXX-XXXX'
Sylphie --headless --exec 'license status'
Sylphie --headless --exec 'license signout'
Sylphie --headless --exec 'license server https://licenses.example.com'
```

`Settings ▸ License` shows the same state, redeems a code, edits
`activation_url`, and clears this PC. Clearing removes the stored envelope, not
just the in memory license.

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

## Command line

```sh
Sylphie --root /srv/sylphie --set network.game_port 1702 --set logging.level debug
Sylphie --headless --set bots.max_bots 4
Sylphie --set updates.manifest_url https://example.invalid/manifest.json
```

## Driving it from a script

`--exec` runs a console command after startup and prints the result. Repeat it to
run several, and note the non-zero exit on failure:

```sh
Sylphie --exec 'update check' --exec 'update status'
```

The frame loop is pumped between commands, so background work started by one
command has settled before the next one reads its result.

`--set` takes two arguments, `key` then `value`, so a value that contains a space
needs no quoting tricks:

```sh
Sylphie --set general.language id --set proxy.tcp_upstream_host localhost
```
