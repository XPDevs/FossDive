# FossDive Python SDK and MCP server

This folder contains a pure Python client and a Model Context Protocol (MCP)
stdio server for [FossDive](../../README.md). It uses only the Python standard
library (Python 3.9 or newer) and talks to the `fossdive --session` JSONL
protocol.

## Install

Install the FossDive binary first, then install this package in editable mode:

```sh
pip install -e sdk/python
```

Or run it directly with `PYTHONPATH=sdk/python`. The client finds the binary in
this order:

1. the `binary=` argument;
2. the `FOSSDIVE_BIN` environment variable;
3. `fossdive` on `PATH`.

## Python client

```python
from fossdive import FossDive, FossDiveError

with FossDive(binary="/usr/local/bin/fossdive") as desktop:
    print(desktop.status()["backend"])
    shot = desktop.screenshot(output="/tmp/shot.png")
    print(shot["image_path"], shot["width"], shot["height"])

    desktop.mouse_move(400, 300)
    desktop.click(approval="Open the menu")
    desktop.type_text("Hello world")
    desktop.hotkey("CTRL+L")

    answer = desktop.request_permission("Send the email?")
    if not answer["granted"]:
        print("The user said no")
```

The context manager starts the session when needed and sends `shutdown` when it
exits. A client can be reused after `shutdown()` or `close()`; the next call
starts a fresh session.

### Methods

- Lifecycle: `start()`, `close(graceful=True, timeout=5.0)`, `shutdown()`,
  `emergency_stop()`, `started`, `running`, `pid`, `events`,
  `protocol_errors`.
- Core: `call(action, **params)` sends any protocol action. `None` values are
  omitted. It returns the full success response dictionary and raises
  `FossDiveError` for failed actions.
- Screen: `screenshot(output=None, **params)`, `screen_info()`, `displays()`,
  `cursor_position()`.
- Mouse: `mouse_move(x, y)`, `mouse_move_relative(dx, dy)`, `click(button=...)`,
  `double_click(button=...)`, `right_click()`, `press_button(button=...)`,
  `release_button(button=...)`, `scroll(direction, amount=1)`,
  `drag(x1, y1, x2, y2, ...)`.
- Keyboard: `type_text(text)`, `key_press(key)`, `key_hold(key)`,
  `key_release(key)`, `hotkey(combo)`.
- Windows: `windows()`, `active_window()`, `window_info(id)`,
  `window_focus(id)`, `window_move(id, x, y)`, `window_resize(id, w, h)`,
  `window_minimize(id)`, `window_maximize(id)`, `window_close(id, confirm=True)`.
- Permissions and cursor: `virtual_cursor(show=..., x=..., y=...)`,
  `request_permission(reason)`.
- Status: `status()`, `session_status()`.

The mouse, keyboard and permission methods accept `approval="text"` where the
protocol supports it. All methods accept extra keyword arguments and pass them
through to the action, so new protocol fields work without a client update.

### Errors and timeouts

A failed action raises `FossDiveError`:

```python
try:
    desktop.click(approval="Click Pay")
except FossDiveError as exc:
    print(exc.code, exc.message, exc.action)
    if exc.response is not None:
        print(exc.response)
```

`request_timeout` defaults to 60 seconds per request; pass `None` or `0` to
wait without a limit. A permission prompt pauses the action until the user
answers, so allow enough time for prompts. Timed-out requests raise
`FossDiveError` with code `TIMEOUT`; the session stays usable. The client is
thread-safe: one request lock serializes writes and a reader thread matches
responses by `id`. Unsolicited session events (`id: null`) are kept in
`client.events`.

## MCP server

Run the stdio server from the installed package:

```sh
fossdive-mcp --binary /usr/local/bin/fossdive
# or
python3 -m fossdive.mcp_server --binary /usr/local/bin/fossdive
# or, without installing
PYTHONPATH=sdk/python python3 sdk/python/fossdive_mcp.py --binary ./build/release/fossdive
```

The server speaks JSON-RPC 2.0 with newline-delimited JSON on stdin/stdout and
implements `initialize`, `ping`, `tools/list` and `tools/call`. It handles
notifications such as `notifications/initialized` without a reply. It starts
one FossDive session on the first tool call and sends `shutdown` when stdin
closes or on the `shutdown` request. Diagnostics never go to stdout.

Example MCP client configuration:

```json
{
  "mcpServers": {
    "fossdive": {
      "command": "python3",
      "args": ["-m", "fossdive.mcp_server"],
      "env": {
        "FOSSDIVE_BIN": "/usr/local/bin/fossdive"
      }
    }
  }
}
```

When running MCP clients configured by hand from a git checkout, set
`PYTHONPATH` to the absolute path of `sdk/python`.

### Tools

| Tool | Purpose |
| --- | --- |
| `fossdive_status` | Backend, capabilities, permissions and displays |
| `fossdive_screenshot` | Capture the desktop, a display, a window id, or a region |
| `fossdive_click` | Left/middle/right click; `double: true` for double-click; optional `approval` |
| `fossdive_move` | Move the pointer to `x`, `y` |
| `fossdive_type` | Type UTF-8 text, with optional `approval` |
| `fossdive_key` | Tap a single `key` or press a `combo` such as `CTRL+L` |
| `fossdive_scroll` | Scroll `up`, `down`, `left` or `right` |
| `fossdive_windows` | List windows, or return the active window with `active: true` |
| `fossdive_request_permission` | Show an Allow/Deny prompt and return the answer |
| `fossdive_action` | Call any other protocol action with an `arguments` object |

Each tool returns MCP `content` with one JSON text block. Tool failures
(including unknown tools, invalid arguments and FossDive errors) return
`isError: true` with `{"error": {"code": ..., "message": ...}}` in the text
block. Protocol errors use JSON-RPC error codes.

## CLI example

```sh
PYTHONPATH=sdk/python python3 sdk/python/examples/cli_demo.py ./build/release/fossdive /tmp/fossdive-demo.png
```

## Tests

The tests use a fake session script and do not need an X display:

```sh
cd sdk/python
python3 -m unittest discover -s tests -v
```
