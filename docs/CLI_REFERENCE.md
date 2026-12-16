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
| `--backend NAME` | Override backend: `auto`, `x11`, `wayland` |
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
| `--window ID` | Capture one window by XID |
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

## Agent cursor and permissions

| Option | Description |
| --- | --- |
| `--virtual-cursor` | Mouse actions use the agent cursor: a cyan arrow loaded from the PNG asset (`assets/cursor.png`, or `cursor_asset` in the configuration file) with a halo ring, smooth motion and a click ripple. It appears only while the agent uses it and hides after `virtual_cursor_idle_ms` (default 6000, 0 = never). |
| `--approval TEXT` | Ask the user to allow a mouse or keyboard action first |
| `--request-permission TEXT` | Show an Allow/Deny prompt and report the answer |

`--approval` is valid with mouse click, double-click, right-click, press,
scroll, drag, and keyboard type, press, hold and hotkey.

The agent also asks before mouse or keyboard input in a window whose title
contains a sensitive keyword such as `pay`, `checkout`, `send`, `delete` or
`transfer`. Configure the list with `permission_keywords` and the wait with
`permission_timeout_seconds`. See [PERMISSIONS.md](PERMISSIONS.md).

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
| `--window-close ID` | Ask a window to close (requires `--confirm` by default) |
| `--confirm`, `--yes` | Confirm a window-close request |

Window ids are printed as hexadecimal (for example `0x03a00007`). Commands
accept decimal, `0x`-prefixed or JSON integer ids.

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
{"id":7,"action":"request_permission","reason":"Send the email to Bob"}
{"id":8,"action":"emergency_stop"}
{"id":9,"action":"shutdown"}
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
