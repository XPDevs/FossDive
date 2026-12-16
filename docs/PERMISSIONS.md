# Permission Prompts

FossDive can pause before sensitive actions and ask the user on screen. The
user answers with the real mouse or keyboard. The agent waits until the user
answers or the timeout expires.

## When a prompt appears

There are three triggers:

1. **Explicit request.** The agent sends the `request_permission` action with
   a `reason`. The response reports the answer (`granted` true or false).
2. **Approval text.** An input action includes an `approval` string, for
   example `"approval": "Click the Pay button"`. The prompt shows the text and
   the action name. If the user denies it, the action does not run and the
   response is `PERMISSION_DENIED`.
3. **Sensitive window title.** Before mouse or keyboard input, FossDive reads
   the active window title. If it contains a keyword from
   `permission_keywords` (case-insensitive), the prompt appears. If the user
   denies it, the action does not run and the response is `PERMISSION_DENIED`.

`approval` is accepted by: `mouse_click`, `mouse_double_click`,
`mouse_right_click`, `mouse_press`, `mouse_scroll`, `mouse_drag`,
`keyboard_type`, `keyboard_press`, `keyboard_hold` and `keyboard_hotkey`.

Release actions (`mouse_release`, `keyboard_release`) are never gated, so held
inputs can always be released.

## Default keywords

```
pay, payment, checkout, purchase, buy now, place order, submit order,
send email, send message, send, delete, remove, transfer, donate,
confirm payment, log out, sign out, unsubscribe
```

Change the list with `permission_keywords` in the configuration file. Set it
to an empty value to disable keyword matching.

## The dialog

The prompt is a centered 680x320 card drawn with Xlib:

- Title: `FossDive permission request`
- Body: the reason, approval text, or the sensitive window title and matched
  keyword
- Hint: `The agent is paused. Choose Allow or Deny.` and
  `Keyboard: Y = allow, Esc or N = deny.`
- Buttons: `Deny` on the left, `Allow` on the right. The button under the
  pointer is highlighted.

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
| `permission_keywords` | see list above | Comma-separated, case-insensitive window title keywords |
| `permission_timeout_seconds` | `120` | Seconds to wait for an answer; `0` waits without a limit |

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
- The prompt is an override-redirect X11 window, so it does not need a window
  manager and appears above normal windows.
- The dialog uses core X11 fonts (`10x20`, `9x15`, `fixed`). Long messages wrap
  and are cut with `...` after eight lines.
