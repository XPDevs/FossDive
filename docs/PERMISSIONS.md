# Permission Prompts

FossDive can pause before sensitive actions and ask the user on screen. The
user answers with the real mouse or keyboard. The agent waits until the user
answers or the timeout expires.

## When a prompt appears

Prompts come from these triggers, checked in this order:

1. **Explicit request.** The agent sends the `request_permission` action with
   a `reason`. The response reports the answer (`granted` true or false).
2. **Approval text.** An action includes an `approval` string, for example
   `"approval": "Click the Pay button"`. The prompt shows the text and the
   action name. If the user denies it, the action does not run and the response
   is `PERMISSION_DENIED`.
3. **Permission policy.** `permission_policy` can require a prompt for more
   actions than the standard set.
4. **Always-prompt windows.** The active window title or class matches a term
   in `permission_deny_windows` (case-insensitive substring).
5. **Sensitive window title or class.** The active window matches a term in
   `permission_keywords`, unless it also matches `permission_allow_windows`.

`approval` is accepted by: `mouse_click`, `mouse_double_click`,
`mouse_right_click`, `mouse_press`, `mouse_scroll`, `mouse_drag`,
`keyboard_type`, `keyboard_press`, `keyboard_hold`, `keyboard_hotkey`,
`screenshot`, `window_focus`, `window_move`, `window_resize`,
`window_minimize`, `window_maximize`, `window_restore`, `window_fullscreen`,
`window_close`, `workspace_switch`, `window_move_to_workspace`,
`clipboard_get`, `clipboard_set`, `launch_app` and `open_url`.

Release actions (`mouse_release`, `keyboard_release`) are never gated, so held
inputs can always be released.

## Permission policies

| Policy | Prompts for |
| --- | --- |
| `standard` (default) | explicit `request_permission` or `approval`, sensitive window keywords and always-prompt windows |
| `all_input` | everything in `standard`, plus every mouse and keyboard input action |
| `strict` | everything in `all_input`, plus screenshots, window control, window close, clipboard read/write, workspace switches, `launch_app` and `open_url` |

`permission_allow_windows` and `permission_deny_windows` are comma-separated,
case-insensitive substrings matched against the active window title and class.
An allow match suppresses the sensitive-keyword prompt; a deny match still
prompts even if the window is also in the allow list.

## Audit log

Set `audit_log` to a file path to append one JSON object per line for each
permission decision. The file is opened with mode 0600. Each record contains
`time`, `timestamp_ms`, `event` (`permission` or `permission_request`),
`action`, `decision` (`granted`, `denied`, `timed_out`, `allowed` or
`prompt_unavailable`), optional `trigger`, `detail`, `approval` and `window`,
`elapsed_ms` and `pid`. Audit failures are logged as warnings and never block
an action.

## Default keywords

```
pay, payment, checkout, purchase, buy now, place order, submit order,
send email, send message, send, delete, remove, transfer, donate,
confirm payment, log out, sign out, unsubscribe
```

Change the list with `permission_keywords` in the configuration file. Set it
to an empty value to disable keyword matching.

On X11, `permission_allow_windows` suppresses keyword prompts for matching
windows and `permission_deny_windows` always prompts for matching windows. The
Wayland portal backend does not expose window titles or classes, so those two
lists and keyword matching do not apply there; explicit `approval`, policy
prompts and `request_permission` still work.

## The dialog

On X11 the prompt is a centered 680x402 card drawn with Xlib:

- Title: `FossDive permission request`
- Body: the reason, approval text, policy message or sensitive window details
- Hint: `The agent is paused. Choose Allow or Deny.` with a countdown when
  `permission_timeout_seconds` is not zero, and
  `Keyboard: Y = allow, Esc, N or Enter = deny.`
- Buttons: `Deny` on the left, `Allow` on the right. The button under the
  pointer is highlighted.

When Xft is available at build time the dialog renders UTF-8 text with
scalable sans fonts; otherwise it falls back to core X11 fonts (`10x20`,
`9x15`, `fixed`). On Wayland the prompt uses `zenity` or `kdialog` with an
Allow/Deny question.

Controls:

| Input | Result |
| --- | --- |
| Click `Allow` | Allow |
| Click `Deny` | Deny |
| `Y` | Allow |
| `N`, `Esc`, `Enter` | Deny |
| Timeout | Deny (`timed_out: true`) |
| Session stop signal | Deny |

While the dialog is open, FossDive grabs the keyboard, hides the agent cursor
(if it was visible), and pauses the action. When the dialog closes, keyboard
focus returns to the previous window and the agent cursor returns if it was
visible before. Time spent waiting for the user does not count toward
`action_timeout_ms`.

## Configuration

| Key | Default | Description |
| --- | --- | --- |
| `permission_keywords` | see list above | Comma-separated, case-insensitive window title/class keywords |
| `permission_policy` | `standard` | `standard`, `all_input` or `strict` |
| `permission_allow_windows` | empty | Comma-separated trusted window title/class substrings |
| `permission_deny_windows` | empty | Comma-separated always-prompt window title/class substrings |
| `permission_timeout_seconds` | `120` | Seconds to wait for an answer; `0` waits without a limit |
| `audit_log` | empty | JSONL audit log path; empty disables logging |

## Responses and errors

`request_permission`:

```json
{"id":7,"action":"request_permission","reason":"Send the email to Bob"}
```

```json
{"id":7,"success":true,"action":"request_permission","reason":"Send the email to Bob","granted":true,"timed_out":false}
```

If the user denies or the prompt times out, `request_permission` still returns
`success: true` with `granted: false` and `timed_out` set.

Gated input actions:

```json
{"id":8,"action":"mouse_click","button":"left","approval":"Click the Pay button"}
```

- Allowed: the action runs and returns its normal success response.
- Denied: `success: false`, error code `PERMISSION_DENIED`, and the action
  does not run.
- Timed out: `success: false`, error code `PERMISSION_DENIED`, with a message
  that the user did not answer in time.

If the backend cannot show a prompt (no permission prompt capability), gated
actions fail with `PERMISSION_DENIED` for safety.

When `permission_policy = strict`, `clipboard_get` and other gated actions
return `PERMISSION_DENIED` if the user denies or does not answer the prompt.
`launch_app` and `open_url` also return `PERMISSION_DENIED` immediately when
`allow_launch = false`, without showing a prompt.

## CLI examples

```sh
# Ask a yes/no question
fossdive --request-permission "Send the email to James?"

# Ask before clicking
fossdive --virtual-cursor --mouse-move 695 217 \
        --approval "Click the Download link" --mouse-click left

# Ask before typing
fossdive --approval "Type the message" --keyboard-type "Hello"
```

## Notes

- Keyword matching uses the active window title from the window manager. A
  browser tab titled "Pay invoice - Mozilla Firefox" matches `pay`.
- The X11 prompt is an override-redirect window, so it does not need a window
  manager and appears above normal windows.
- Long messages wrap and are cut with `...` after nine lines.
- On Wayland install `zenity` or `kdialog`; without either, gated actions fail
  with `PERMISSION_DENIED` for safety.
