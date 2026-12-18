# CLI Reference

```
fossdive [options] <command> [arguments]
fossdive --session [--max-actions N] [--session-timeout SEC] [--session-idle-timeout SEC]
```

Options can be written as `--name value` or `--name=value` unless noted.
Output defaults to human-readable text. Add `--json` (or
`--output-format json`) for one JSON object per run. Logs never go to stdout.

## General options

| Option | Description |
| --- | --- |
| `--help`, `-h` | Show help and exit |
| `--version`, `-V` | Show the version and exit |
| `--status` | Report backend, capabilities, permissions, displays and configuration |
| `--output-format FORMAT` | `human` (default) or `json` |
| `--json` | Same as `--output-format json` |
| `--human` | Same as `--output-format human` |
| `--config FILE` | Use an explicit configuration file |
| `--backend NAME` | Override backend: `auto`, `x11`, `wayland`. `auto` prefers X11 when `DISPLAY` is set and uses the Wayland portal backend otherwise. |
| `--log-level LEVEL` | `debug`, `info`, `warn`, `error`, `off` |
| `--log-file FILE` | Write logs to FILE instead of stderr |
| `--virtual-cursor` | Give the agent its own on-screen cursor (default off) |
| `--no-virtual-cursor` | Use the real pointer instead of the agent cursor |

## Screen capture

| Option | Description |
| --- | --- |
| `--screenshot` | Capture the full desktop |
| `--output FILE` | Output image file (default `<screenshot_dir>/screen.<ext>`) |
| `--image-format FMT` | `png` or `jpeg` |
| `--quality N` | JPEG quality, 1-100 (default 85) |
| `--compression N` | PNG zlib level, 0-9 (default 6) |
| `--display ID` | Capture one display by id |
| `--window ID` | Capture one window by XID (X11 only) |
| `--region X,Y,W,H` | Capture a rectangle of the virtual desktop |
| `--max-width N` | Scale the image down to at most N pixels wide |
| `--max-height N` | Scale the image down to at most N pixels high |
| `--skip-unchanged` | Reuse the previous file when pixels, target and path match |
| `--screen-info`, `--displays` | List displays and virtual desktop bounds |

## Mouse

| Option | Description |
| --- | --- |
| `--mouse-move X Y` | Move to absolute virtual-desktop coordinates |
| `--mouse-move-relative DX DY` | Move relative to the current position |
| `--mouse-click [BUTTON]` | Click `left` (default), `middle` or `right` |
| `--mouse-double-click [BUTTON]` | Double-click a button |
| `--mouse-right-click` | Right-click at the current position |
| `--mouse-scroll DIR [N]` | Scroll `up`, `down`, `left` or `right` by N notches (default 1) |
| `--mouse-drag X1 Y1 X2 Y2 [BUTTON] [--duration-ms N]` | Press, drag and release (default left, 250 ms) |
| `--mouse-press [BUTTON]` | Press and hold a mouse button |
| `--mouse-release [BUTTON]` | Release a mouse button |
| `--cursor-position` | Print the cursor position and display |

With `--virtual-cursor`, these commands act on the agent cursor. The response
includes `"virtual": true` and a `pointer` object with the user's real pointer
position. See [VIRTUAL_CURSOR.md](VIRTUAL_CURSOR.md).

## Keyboard

| Option | Description |
| --- | --- |
| `--keyboard-type TEXT` | Type UTF-8 text (newline and tab are supported) |
| `--keyboard-press KEY` | Tap one key: `ENTER`, `ESC`, `TAB`, `F1`-`F12`, arrows, etc. |
| `--keyboard-hold KEY` | Hold a key down (for example `SHIFT`) |
| `--keyboard-release KEY` | Release a held key |
| `--keyboard-hotkey COMBO` | Press a combination such as `CTRL+L` or `CTRL+SHIFT+S` |

Key names are case-insensitive. Single characters and Unicode code points are
also accepted where the layout allows them.

## Clipboard, waits and launch

| Option | Description |
| --- | --- |
| `--clipboard-get` | Print the clipboard text |
| `--clipboard-set TEXT` | Replace the clipboard with UTF-8 text (at most 1 MiB) |
| `--wait-window TITLE` | Wait for a window whose title contains TITLE |
| `--wait-class CLASS` | Also require the window class to contain CLASS (with `--wait-window`) |
| `--timeout-ms N` | Wait limit in milliseconds, 1..600000 (default 5000) |
| `--interval-ms N` | Poll interval in milliseconds, 10..5000 (default 100) |
| `--wait-screen-change` | Wait until the screen, or the rectangle given with `--region`, changes |
| `--launch-app COMMAND` | Launch an application without a shell |
| `--open-url URL` | Open an `http://`, `https://` or `mailto:` URL with `xdg-open` |

`--timeout-ms` and `--interval-ms` are valid only with `--wait-window` or
`--wait-screen-change`. `--wait-class` is valid only with `--wait-window`.
`--launch-app` and `--open-url` are disabled when `allow_launch = false`.

## Agent cursor and permissions

| Option | Description |
| --- | --- |
| `--virtual-cursor` | Mouse actions use the agent cursor: a cyan arrow loaded from the PNG asset (`assets/cursor.png`, or `cursor_asset` in the configuration file) with a halo ring, smooth motion and a click ripple. It appears only while the agent uses it and hides after `virtual_cursor_idle_ms` (default 6000, 0 = never). |
| `--approval TEXT` | Ask the user to allow a sensitive action first |
| `--request-permission TEXT` | Show an Allow/Deny prompt and report the answer |

`--approval` is valid with mouse click, double-click, right-click, press,
scroll, drag; keyboard type, press, hold and hotkey; screenshot; window focus,
move, resize, minimize, maximize, restore, fullscreen and close; workspace
switch and window move to workspace; clipboard get and set; launch app and
open URL.

The agent also asks before sensitive actions according to
`permission_policy` (`standard`, `all_input` or `strict`), the trusted and
always-prompt window lists, and sensitive window-title keywords such as `pay`,
`checkout`, `send`, `delete` or `transfer`. Configure the policy with
`permission_policy`, the lists with `permission_allow_windows` and
`permission_deny_windows`, the wait with `permission_timeout_seconds`, and the
JSONL audit trail with `audit_log`. See [PERMISSIONS.md](PERMISSIONS.md).

## Windows

| Option | Description |
| --- | --- |
| `--windows` | List open windows |
| `--active-window` | Show the active window |
| `--window-info ID` | Show details for one window |
| `--window-focus ID` | Focus (activate) a window |
| `--window-move ID X Y` | Move a window's client area to X,Y |
| `--window-resize ID W H` | Resize a window's client area |
| `--window-minimize ID` | Minimize a window |
| `--window-maximize ID` | Maximize a window |
| `--window-restore ID` | Leave maximized, fullscreen and minimized states |
| `--window-fullscreen ID` | Make a window fullscreen |
| `--window-unfullscreen ID` | Leave fullscreen mode |
| `--window-close ID` | Ask a window to close (requires `--confirm` by default) |
| `--confirm`, `--yes` | Confirm a window-close request |

Window ids are printed as hexadecimal (for example `0x03a00007`). Commands
accept decimal, `0x`-prefixed or JSON integer ids. In JSON requests the field
is named `window_id`; `id` is always the request id.

## Workspaces

| Option | Description |
| --- | --- |
| `--workspaces` | List EWMH workspaces and the current one |
| `--workspace-switch INDEX` | Switch to a workspace by index |
| `--window-move-to-workspace ID INDEX` | Move a window to a workspace |

Workspaces need an EWMH-compatible window manager on X11 and are not
available on the Wayland portal backend.

## Persistent session

| Option | Description |
| --- | --- |
| `--session` | Read newline-delimited JSON requests on stdin and write one JSON response per line on stdout |
| `--max-actions N` | Stop after N counted actions (default 1000) |
| `--session-timeout SEC` | Hard session duration limit (default 3600) |
| `--session-idle-timeout SEC` | Exit after SEC seconds without a request (0 = disabled) |

Example request lines:

```json
{"id":1,"action":"screen_info"}
{"id":2,"action":"screenshot"}
{"id":3,"action":"mouse_move","x":742,"y":386}
{"id":4,"action":"mouse_click","button":"left"}
{"id":5,"action":"keyboard_type","text":"Hello world"}
{"id":6,"action":"virtual_cursor","show":true}
{"id":7,"action":"window_info","window_id":"0x05200003"}
{"id":8,"action":"request_permission","reason":"Send the email to Bob"}
{"id":9,"action":"emergency_stop"}
{"id":10,"action":"shutdown"}
```

See [JSON_PROTOCOL.md](JSON_PROTOCOL.md) for every action, field and error
code.

## Exit codes

| Code | Meaning |
| --- | --- |
| 0 | Success |
| 1 | Action failed |
| 2 | Usage or validation error |
| 3 | Display or backend error |
| 4 | Permission or confirmation required/denied |
| 6 | Window not found |
| 7 | Unsupported capability |
| 8 | Limit or timeout reached |
| 9 | Screenshot or I/O error |
| 130 | Emergency stop (SIGINT/SIGTERM/SIGUSR1) |

`LAUNCH_FAILED` and other action failures use exit code 1.

## Examples

```sh
# Screenshot a window as JPEG, scaled to 1280 px wide
fossdive --screenshot --window 0x05200003 --output /tmp/fossdive/win.jpg \
        --image-format jpeg --quality 70 --max-width 1280

# Click a button with the agent cursor, after asking the user
fossdive --virtual-cursor --mouse-move 695 217 --approval "Click the Download link" \
        --mouse-click left

# Ask the user a yes/no question
fossdive --request-permission "Send the email to James?"

# Close a window
fossdive --window-close 0x05200003 --confirm
```

## Configuration

Optional files: `/etc/fossdive/config.ini` and
`$XDG_CONFIG_HOME/fossdive/config.ini` (or `~/.config/fossdive/config.ini`).
Command-line options override configuration. No configuration is required.
See [CONFIGURATION.md](CONFIGURATION.md).
