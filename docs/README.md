# FossDive Documentation

FossDive is a computer-control framework for external agents. It gives an
agent "eyes and hands" on a Linux desktop: screenshots, mouse and keyboard
input, clipboard access, window and workspace control, application launch, an
agent-owned on-screen cursor, and user permission prompts. It supports X11 and,
through xdg-desktop-portal, native Wayland. It has no built-in AI and no
provider configuration. An external program drives it through the command line
or a JSONL session.

## Documents

| Document | What it covers |
| --- | --- |
| [CLI_REFERENCE.md](CLI_REFERENCE.md) | Every command-line option, command and exit code |
| [JSON_PROTOCOL.md](JSON_PROTOCOL.md) | The JSONL session protocol, every action, response field and error code |
| [CONFIGURATION.md](CONFIGURATION.md) | Configuration files, every key, defaults and ranges |
| [VIRTUAL_CURSOR.md](VIRTUAL_CURSOR.md) | The agent-owned cursor: halo, smooth motion, visibility and auto-hide |
| [PERMISSIONS.md](PERMISSIONS.md) | Allow/Deny prompts, permission policies, window lists and audit log |
| [PUBLISHING.md](PUBLISHING.md) | Publishing the repository, prebuilt archive and draft release on GitHub |
| [SECURITY.md](../SECURITY.md) | Reporting a security vulnerability |

## Requirements

- Linux with an X11 display (`DISPLAY` set), or a Wayland session with
  xdg-desktop-portal. X11 is preferred when `DISPLAY` is set; XWayland works
  for X11 applications.
- Build tools: a C17 compiler, `make`, `pkg-config`.
- Libraries: Xlib, XTest, XRandR, Xext (SHAPE), XComposite, json-c, libpng,
  libjpeg. Optional: libdbus-1 for the native Wayland backend; libXft for UTF-8
  fonts in the X11 permission dialog.
- Wayland runtime: xdg-desktop-portal with a RemoteDesktop and Screenshot
  backend, `zenity` or `kdialog`, and `wl-clipboard` for clipboard access.
- For `make test`: `Xephyr`, `xdpyinfo`, `xprop` and `metacity`.

## Build and test

```sh
make -j4          # release build: build/release/fossdive
make test         # debug build + full test suite in a private Xephyr display
```

The test suite starts its own nested X server with `-no-host-grab`, so it does
not take the keyboard or mouse from the desktop.

## Quick start

```sh
# Check the backend, capabilities and configuration
./build/release/fossdive --status

# Take a screenshot
./build/release/fossdive --screenshot --output /tmp/fossdive/screen.png

# Move, click and type
./build/release/fossdive --mouse-move 400 300
./build/release/fossdive --mouse-click left
./build/release/fossdive --keyboard-type "Hello world"

# List windows and focus one
./build/release/fossdive --windows
./build/release/fossdive --window-focus 0x05200003
```

## Session mode

A session reads one JSON request per line on stdin and writes one JSON
response per line on stdout. Diagnostics go to stderr.

```sh
./build/release/fossdive --session --virtual-cursor
```

```json
{"id":1,"action":"screenshot","output":"/tmp/fossdive/shot.png"}
{"id":2,"action":"mouse_move","x":742,"y":386}
{"id":3,"action":"mouse_click","button":"left"}
{"id":4,"action":"keyboard_type","text":"Hello world"}
{"id":5,"action":"shutdown"}
```

See [JSON_PROTOCOL.md](JSON_PROTOCOL.md) for all actions.

## Agent cursor

With `--virtual-cursor` (or `virtual_cursor=true`), mouse actions use an
agent-owned cursor instead of the user's real pointer. The cursor is a cyan
arrow with a circular halo ring. It moves with eased animation, shows an
expanding ring when it clicks, and is click-through. It appears only while the
agent uses it and hides again after `virtual_cursor_idle_ms` (default 6000 ms).
The user's real mouse and keyboard stay free. See
[VIRTUAL_CURSOR.md](VIRTUAL_CURSOR.md).

## Permission prompts

FossDive can show an on-screen Allow/Deny card before sensitive actions. It
asks when the agent sends `request_permission`, when an input action has an
`approval` text, or when the active window title contains a sensitive keyword
such as `pay`, `checkout`, `send` or `delete`. The agent is paused until the
user answers. See [PERMISSIONS.md](PERMISSIONS.md).

## Project layout

```
include/fossdive/   public headers
src/cli/           argument parsing, commands, help
src/config/        configuration loading and validation
src/core/          action dispatch and status
src/display/       display list helpers
src/input/         mouse, keyboard, virtual cursor, permissions
src/output/        JSON and human output
src/platform/      backend selection, the Linux/X11 backend and the Wayland portal backend
src/screen/        capture, image encoding, screenshot targets
src/session/       JSONL session loop and line reader
src/utils/         errors, logging, memory, strings, time
tests/             test programs and the X11 receiver helper
docs/              this documentation
```

## Limitations

- The native Wayland backend uses xdg-desktop-portal. Window control,
  workspaces, the virtual cursor and window capture are not available there;
  screenshots capture the whole screen.
- The virtual cursor needs the X11 SHAPE and XTEST extensions.
- Window operations that need a window manager (focus, maximize, minimize,
  move, resize, restore, fullscreen) and workspaces need an EWMH-compatible
  window manager.
- Screenshots of obscured windows need the Composite extension; unobscured
  windows work without it.
