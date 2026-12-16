# Configuration

FossDive works without configuration. Optional files can change defaults:

1. `/etc/fossdive/config.ini` (system)
2. `$XDG_CONFIG_HOME/fossdive/config.ini`, or `~/.config/fossdive/config.ini`
   when `XDG_CONFIG_HOME` is not set (user)
3. The file given with `--config FILE` (replaces the default files)
4. Command-line options override configuration values

## File format

One `key = value` pair per line. Blank lines and lines starting with `#` or
`;` are ignored. Section headers such as `[fossdive]` are accepted and ignored.
Keys and values are trimmed. Unknown keys and invalid values are errors.

```ini
# ~/.config/fossdive/config.ini
virtual_cursor = true
virtual_cursor_idle_ms = 6000
permission_timeout_seconds = 120
screenshot_format = jpeg
screenshot_quality = 80
```

## Keys

### Backend and logging

| Key | Values | Default |
| --- | --- | --- |
| `backend` | `auto`, `x11`, `wayland` | `auto` |
| `log_level` | `debug`, `info`, `warn`, `error`, `off` | `info` |
| `log_file` | file path; empty = stderr | empty |

### Screenshots

| Key | Values | Default |
| --- | --- | --- |
| `screenshot_format` | `png`, `jpeg` | `png` |
| `screenshot_dir` | directory path | `/tmp/fossdive` |
| `screenshot_quality` | 1..100 (JPEG) | `85` |
| `png_compression` | 0..9 | `6` |
| `screenshot_max_width` | 0..16384 (0 = no limit) | `0` |
| `screenshot_max_height` | 0..16384 (0 = no limit) | `0` |

### Limits and timing

| Key | Values | Default |
| --- | --- | --- |
| `action_timeout_ms` | 100..600000 | `15000` |
| `session_timeout_seconds` | 1..604800 | `3600` |
| `session_idle_timeout_seconds` | 0..604800 (0 = off) | `0` |
| `max_actions` | 1..1000000 | `1000` |
| `max_text_length` | 1..65536 bytes | `4096` |
| `typing_delay_ms` | 0..1000 | `2` |
| `mouse_drag_duration_ms` | 0..600000 | `250` |

### Permissions

| Key | Values | Default |
| --- | --- | --- |
| `allow_input` | bool | `true` |
| `allow_window_control` | bool | `true` |
| `allow_close` | bool | `true` |
| `require_confirmation_close` | bool | `true` |

Booleans accept `true`/`false`, `yes`/`no`, `on`/`off`, `1`/`0`.

### Agent cursor

| Key | Values | Default |
| --- | --- | --- |
| `virtual_cursor` | bool | `false` |
| `virtual_cursor_idle_ms` | 0..3600000 (0 = never hide) | `6000` |
| `cursor_asset` | PNG file path; empty = default search | empty |

`virtual_cursor` gives mouse actions an agent-owned cursor. It is opt-in.
`virtual_cursor_idle_ms` is how long the cursor stays on screen after the last
agent mouse action. When the time runs out, the cursor hides and its overlay
window is destroyed. `cursor_asset` sets the PNG image for the arrow; the file
must be 64x64 pixels or smaller, with the arrow tip at pixel (28,28). When it
is empty, `assets/cursor.png` and the system data paths are searched. See
[VIRTUAL_CURSOR.md](VIRTUAL_CURSOR.md).

### Permission prompts

| Key | Values | Default |
| --- | --- | --- |
| `permission_keywords` | comma-separated text | `pay,payment,checkout,purchase,buy now,place order,submit order,send email,send message,send,delete,remove,transfer,donate,confirm payment,log out,sign out,unsubscribe` |
| `permission_timeout_seconds` | 0..86400 (0 = wait forever) | `120` |

Matching is case-insensitive against the active window title. See
[PERMISSIONS.md](PERMISSIONS.md).

## Environment variables

| Variable | Used for |
| --- | --- |
| `DISPLAY` | X11 display to connect to |
| `XDG_CONFIG_HOME` | Base directory for the user configuration file |
| `HOME` | Fallback base directory for the user configuration file |
| `XDG_SESSION_TYPE` | Reported in status; detects Wayland/XWayland |

## Checking the effective configuration

```sh
fossdive --status
fossdive --json --status
```

The JSON status response includes a `config` object with the effective values.
