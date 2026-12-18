# JSON Protocol

Session mode (`fossdive --session`) reads one JSON request per line on stdin and
writes one JSON response per line on stdout. Diagnostics go to stderr. Lines
are limited to 1 MiB. Blank lines are ignored.

## Request format

A request is a JSON object with these required fields:

| Field | Type | Description |
| --- | --- | --- |
| `id` | string or number | Request id, echoed in the response; use it to match responses |
| `action` | string | Lower snake_case action name (at most 47 characters) |

All other fields are action parameters and sit at the top level of the object.
Unknown fields are rejected with `INVALID_PARAMETER`. Window actions use the
field `window_id` for the window; `id` is always the request id.

```json
{"id":3,"action":"mouse_move","x":742,"y":386}
```

## Response format

A success response:

```json
{"id":3,"success":true,"action":"mouse_move","coordinates":{"x":742,"y":386},"screen":0,"display":0}
```

An error response:

```json
{"id":3,"success":false,"action":"mouse_move","error":{"code":"INVALID_COORDINATES","message":"Coordinates (5000, 5000) are outside the active displays."}}
```

Every response has `id`, `success` and `action`. Failures have an `error`
object with `code` and `message`. When the request could not be parsed, `id`
is `null` and `action` is `"request"` or `"session"`.

Session events are unsolicited error lines with `id: null`, an `event` field
and `success: false`:

| Event | Error code | When |
| --- | --- | --- |
| `emergency_stop` | `EMERGENCY_STOP` | SIGINT, SIGTERM or SIGUSR1 received |
| `session_timeout` | `SESSION_TIMEOUT` | Session time limit reached |
| `session_idle_timeout` | `SESSION_IDLE_TIMEOUT` | Idle time limit reached |
| `session_error` | varies | Fatal session error |

## Actions

### Screen and display

| Action | Fields | Response |
| --- | --- | --- |
| `screen_info`, `displays` | none | `displays[]`, `virtual_desktop` |
| `screenshot` | `output` (string), `image_format` (`png`/`jpeg`), `quality` (1-100), `compression` (0-9), `display` (id), `window` (XID, X11 only), `region` (`{x,y,width,height}`), `max_width`, `max_height`, `skip_if_unchanged` (bool), `approval` | `image_path`, `format`, `width`, `height`, `source_width`, `source_height`, `bytes`, `changed`, `skipped`, `target`, `displays`, `virtual_desktop` |
| `cursor_position` | none | `x`, `y`, `screen`, `display`; with the virtual cursor also `virtual: true` and `pointer: {x,y}` (real pointer) |

Only one of `display`, `window` or `region` may be given. A zero-sized region
returns `INVALID_REGION`.

### Mouse

| Action | Fields | Response |
| --- | --- | --- |
| `mouse_move` | `x`, `y` | `coordinates`, `screen`, `display` |
| `mouse_move_relative` | `dx`, `dy` (-32767..32767) | `coordinates`, `screen`, `display` |
| `mouse_click` | `button` (`left`/`middle`/`right`, default `left`), `approval` | `button`, `clicks: 1`, `coordinates`, `screen`, `display` |
| `mouse_double_click` | `button`, `approval` | `button`, `clicks: 2`, `coordinates`, `screen`, `display` |
| `mouse_right_click` | `approval` | `button: "right"`, `clicks: 1`, `coordinates`, `screen`, `display` |
| `mouse_press` | `button`, `approval` | `button`, `held: true`, `changed`, `coordinates`, `screen`, `display` |
| `mouse_release` | `button` | `button`, `held: false`, `changed`, `coordinates`, `screen`, `display` |
| `mouse_scroll` | `direction` (`up`/`down`/`left`/`right`), `amount` (1..20, default 1), `approval` | `direction`, `amount`, `coordinates`, `screen`, `display` |
| `mouse_drag` | `x1`, `y1`, `x2`, `y2`, `button`, `duration_ms` (0..600000, default `mouse_drag_duration_ms`), `approval` | `button`, `duration_ms`, `from`, `to`, `coordinates`, `screen`, `display` |

With the virtual cursor enabled, mouse responses also include `"virtual": true`
and `"pointer": {"x": ..., "y": ...}` with the user's real pointer position.

### Keyboard

| Action | Fields | Response |
| --- | --- | --- |
| `keyboard_type` | `text` (UTF-8, at most `max_text_length` bytes), `approval` | `characters`, `bytes` |
| `keyboard_press` | `key`, `approval` | `key` |
| `keyboard_hold` | `key`, `approval` | `key`, `held: true`, `changed` |
| `keyboard_release` | `key` | `key`, `held: false`, `changed` |
| `keyboard_hotkey` | `combo` (for example `CTRL+L`), `approval` | `combo` |

`keyboard_type` accepts valid UTF-8 only. Control characters other than
newline (`\n`) and tab (`\t`) are rejected with `UNSUPPORTED_CHARACTER`.
Invalid UTF-8 is rejected with `INVALID_TEXT`. Nothing is typed when
validation fails.

### Windows

| Action | Fields | Response |
| --- | --- | --- |
| `windows` | none | `count`, `windows[]` |
| `active_window` | none | `window` (or null) |
| `window_info` | `window_id` | `window` |
| `window_focus` | `window_id`, `approval` | `window` |
| `window_move` | `window_id`, `x`, `y`, `approval` | `window` |
| `window_resize` | `window_id`, `width`, `height`, `approval` | `window` |
| `window_minimize` | `window_id`, `approval` | `window` |
| `window_maximize` | `window_id`, `approval` | `window` |
| `window_restore` | `window_id`, `approval` | `window` |
| `window_fullscreen` | `window_id`, `fullscreen` (bool, default true), `approval` | `window` |
| `window_close` | `window_id`, `confirm` (bool), `approval` | `window_id`, `close_requested`, `closed` |

A window object has `id`, `title`, `class`, `x`, `y`, `width`, `height`,
`minimized`, `maximized` and `fullscreen`. `window_id` accepts a decimal
string, a `0x`-prefixed string or a JSON integer. `window_close` needs
`confirm: true` when `require_confirmation_close` is enabled (the default);
otherwise it returns `CONFIRMATION_REQUIRED`.

### Agent cursor and permissions

| Action | Fields | Response |
| --- | --- | --- |
| `virtual_cursor` | `show` (bool), `x`, `y` (both or neither) | `enabled`, `visible`, `position`, `pointer` |
| `request_permission` | `reason` (string) | `reason`, `granted`, `timed_out` |

Permission policy, trusted/deny window lists and audit logging are configured
with `permission_policy`, `permission_allow_windows`,
`permission_deny_windows` and `audit_log`. See [PERMISSIONS.md](PERMISSIONS.md).

### Clipboard, waits, launch and workspaces

| Action | Fields | Response |
| --- | --- | --- |
| `clipboard_get` | `approval` | `text`, `characters`, `bytes` |
| `clipboard_set` | `text` (UTF-8, at most 1 MiB), `approval` | `set`, `characters`, `bytes` |
| `wait_for_window` | `title`, `class` (at least one non-empty), `timeout_ms` (1..600000, default 5000), `interval_ms` (10..5000, default 100) | `window`, `waited_ms` |
| `wait_for_screen_change` | `region` (`{x,y,width,height}`), `timeout_ms`, `interval_ms` | `changed`, `waited_ms`, `width`, `height`, `region` |
| `launch_app` | `command` (string, no shell), `args` (array of strings, at most 32), `approval` | `launched`, `command`, `arguments` |
| `open_url` | `url` (`http://`, `https://` or `mailto:`), `approval` | `opened`, `url` |
| `workspaces` | none | `count`, `current`, `workspaces[]` |
| `workspace_switch` | `index`, `approval` | `switched`, `workspace` |
| `window_move_to_workspace` | `window_id`, `index`, `approval` | `moved`, `window_id`, `workspace` |

`clipboard_set` text must be valid UTF-8. Clipboard access needs
`wl-clipboard` on the Wayland backend and is not available if the backend has
no clipboard capability. `wait_for_window` matches title and class
case-insensitively by substring and returns `ACTION_TIMEOUT` when no window
matches in time. `wait_for_screen_change` captures the region as a baseline,
then returns when pixels change or `ACTION_TIMEOUT` occurs.
`launch_app` and `open_url` are disabled when `allow_launch = false`; they
return `LAUNCH_FAILED` when the command cannot be executed. `workspaces` needs
an EWMH-compatible window manager on X11 and returns
`CAPABILITY_UNSUPPORTED` on the Wayland portal backend.

`virtual_cursor` with `show: true` enables the agent cursor and shows it at its
current position, or moves it to `x`,`y` with smooth animation. `show: false`
disables it and hides it. `visible` reports whether the cursor is on screen
right now. See [VIRTUAL_CURSOR.md](VIRTUAL_CURSOR.md).

`request_permission` shows the Allow/Deny card and waits for the user. It
returns `success: true` with `granted: true` or `granted: false` (denied or
timed out). See [PERMISSIONS.md](PERMISSIONS.md).

### Session control

| Action | Fields | Response |
| --- | --- | --- |
| `status` | none | Full status: `name`, `version`, `backend`, `capabilities`, `permissions`, `displays`, `virtual_desktop`, `session`, `config` |
| `session_status` | none | `session` statistics |
| `shutdown` | none | `shutdown: true`, `released_inputs: true`; session exits with code 0 |
| `emergency_stop` | none | `emergency_stop: true`, `released_inputs: true`, `shutdown: true`; session exits with code 0 |

`shutdown` and `emergency_stop` release held keys and buttons and remove the
agent cursor before the response is sent.

## Error codes

| Code | Meaning |
| --- | --- |
| `INVALID_ARGUMENTS` | Bad command-line arguments |
| `CONFIG_ERROR` | Bad configuration key or value |
| `INVALID_JSON` | Request line is not valid JSON |
| `INVALID_REQUEST` | Missing/invalid `id` or `action`, or line too long |
| `UNKNOWN_ACTION` | Action name is not known |
| `INVALID_PARAMETER` | Missing, unknown or out-of-range field |
| `INVALID_COORDINATES` | Point is outside the active displays |
| `INVALID_BUTTON` | Unknown mouse button |
| `INVALID_DIRECTION` | Unknown scroll direction |
| `INVALID_KEY` | Unknown or unmapped key name |
| `INVALID_KEY_COMBO` | Bad hotkey combination |
| `INVALID_TEXT` | Text is not valid UTF-8 or is too long |
| `UNSUPPORTED_CHARACTER` | Character cannot be typed (control character, no spare keycode) |
| `INVALID_WINDOW_ID` | Window id is not a valid XID |
| `INVALID_FORMAT` | Unknown image format |
| `INVALID_REGION` | Region has zero width or height |
| `INVALID_DISPLAY` | Unknown display id |
| `INVALID_STATE` | Action conflicts with current state (for example button already held) |
| `WINDOW_NOT_FOUND` | Window does not exist |
| `WINDOW_NOT_VIEWABLE` | Window is not viewable |
| `WINDOW_OPERATION_FAILED` | Window manager did not complete the request |
| `LAUNCH_FAILED` | `launch_app` could not execute the command |
| `DISPLAY_UNAVAILABLE` | Cannot connect to the display |
| `BACKEND_UNAVAILABLE` | Requested backend is not available |
| `CAPABILITY_UNSUPPORTED` | Backend lacks a needed feature |
| `PERMISSION_DENIED` | Disabled by configuration, or the user denied a prompt |
| `CONFIRMATION_REQUIRED` | `window_close` needs `confirm: true` |
| `SCREENSHOT_FAILED` | Capture failed |
| `IMAGE_TOO_LARGE` | Image exceeds the pixel limit |
| `IMAGE_ENCODE_FAILED` | PNG/JPEG encoding failed |
| `FILE_IO_ERROR` | Cannot write the output file |
| `INPUT_FAILED` | X server rejected an input event |
| `ACTION_LIMIT` | Session reached `max_actions` |
| `SESSION_TIMEOUT` | Session time limit reached |
| `SESSION_IDLE_TIMEOUT` | Session idle limit reached |
| `ACTION_TIMEOUT` | Action exceeded `action_timeout_ms` (permission wait excluded) |
| `EMERGENCY_STOP` | Session stopped by signal |
| `INTERNAL_ERROR` | Internal failure |

## Example session

```text
-> {"id":1,"action":"status"}
<- {"id":1,"success":true,"action":"status","name":"FossDive","version":"1.0.0",...}
-> {"id":2,"action":"virtual_cursor","show":true,"x":742,"y":386}
<- {"id":2,"success":true,"action":"virtual_cursor","enabled":true,"visible":true,"position":{"x":742,"y":386},"pointer":{"x":1200,"y":850}}
-> {"id":3,"action":"mouse_click","button":"left"}
<- {"id":3,"success":true,"action":"mouse_click","button":"left","clicks":1,"coordinates":{"x":742,"y":386},"screen":0,"display":0,"virtual":true,"pointer":{"x":1200,"y":850}}
-> {"id":4,"action":"request_permission","reason":"Send the email to Bob"}
<- {"id":4,"success":true,"action":"request_permission","reason":"Send the email to Bob","granted":true,"timed_out":false}
-> {"id":5,"action":"shutdown"}
<- {"id":5,"success":true,"action":"shutdown","shutdown":true,"released_inputs":true}
```
