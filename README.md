# FossDive

[![CI](https://github.com/XPDevs/FossDive/actions/workflows/ci.yml/badge.svg)](https://github.com/XPDevs/FossDive/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![Version](https://img.shields.io/badge/version-1.0.0-00b8d4.svg)
![Platform](https://img.shields.io/badge/platform-Linux%20X11%20%7C%20Wayland-lightgrey.svg)

FossDive is a free, open-source desktop-control framework for external agents,
written in pure C. It gives an agent "eyes and hands" on a Linux desktop:
screenshots, mouse and keyboard input, clipboard access, window and workspace
control, application launch, an agent-owned on-screen cursor, and user
permission prompts. It supports X11 and, through xdg-desktop-portal, native
Wayland.

FossDive has **no built-in AI**, no model and no provider configuration. An
external program drives it through the command line or a newline-delimited JSON
session, looks at the screenshots, and decides what to do next.

## Features

- **Screenshots** of the desktop, one display, one window or a region. PNG or
  JPEG, optional scaling, and `skip_if_unchanged` to avoid duplicate frames.
- **Mouse control**: move, relative move, click, double-click, right-click,
  press and release, scroll, and drag with a configurable duration.
- **Keyboard control**: UTF-8 text typing, key press, hold and release, and
  hotkeys such as `CTRL+L`.
- **Agent cursor** (opt-in): a separate on-screen cursor shown as a cyan arrow
  from the PNG asset `assets/cursor.png` inside a halo ring. It moves with
  eased animation, shows a click ripple, is click-through, and appears only
  while the agent uses it. It hides after a configurable idle time and leaves
  nothing running in the background. The user's real mouse stays free.
- **Permission prompts**: an on-screen Allow/Deny card shown for
  `request_permission`, for any input action with an `approval` text, or when
  the active window title contains a sensitive keyword such as `pay`,
  `checkout`, `send` or `delete`.
- **Window and workspace control**: list, active window, info, focus, move,
  resize, minimize, maximize, restore, fullscreen, and close with confirmation;
  list and switch EWMH workspaces and move windows between them.
- **Clipboard**: read and write UTF-8 text on X11 and Wayland (Wayland needs
  `wl-clipboard`).
- **Waits and launch**: wait for a matching window or a screen change; launch
  an application without a shell or open an http/https/mailto URL.
- **Permission policies**: `standard`, `all_input` and `strict`, trusted and
  always-prompt window lists, and an optional JSONL audit log.
- **Sessions**: JSONL request/response protocol with action limits, timeouts,
  idle timeout, emergency stop, and full input release on exit.
- **X11 and native Wayland**: X11 is preferred when `DISPLAY` is set. On a
  native Wayland session the portal backend uses the RemoteDesktop and
  Screenshot portals.
- **Configuration** through INI files and command-line overrides.

## Requirements

- Linux with an X11 display (`DISPLAY` set), or a Wayland session with
  xdg-desktop-portal. XWayland works for X11 applications. X11 is used when
  `DISPLAY` is set; use `--backend wayland` to force the portal backend.
- X11: XTEST, SHAPE, Composite (for obscured windows) and an EWMH-compatible
  window manager for window and workspace operations.
- Wayland: `xdg-desktop-portal`, a portal backend that supports RemoteDesktop
  and Screenshot, `zenity` or `kdialog` for permission prompts, and
  `wl-clipboard` (`wl-copy`/`wl-paste`) for clipboard access. Window control,
  workspaces, the virtual cursor and window capture are not available through
  the portals.
- Build tools: a C17 compiler, `make`, `pkg-config`.
- Libraries: Xlib, XTest, XRandR, Xext, XComposite, json-c, libpng, libjpeg.
  `libdbus-1` enables the native Wayland backend; `libXft` enables UTF-8 fonts
  in the X11 permission dialog (both are optional at build time).

Debian / Ubuntu build packages:

```sh
sudo apt install build-essential pkg-config libx11-dev libxtst-dev \
  libxrandr-dev libxext-dev libxcomposite-dev libjson-c-dev libpng-dev \
  libjpeg-dev libdbus-1-dev libxft-dev
```

Fedora:

```sh
sudo dnf install gcc make pkgconf-pkg-config libX11-devel libXtst-devel \
  libXrandr-devel libXext-devel libXcomposite-devel json-c-devel libpng-devel \
  libjpeg-turbo-devel dbus-devel libXft-devel
```

Arch Linux:

```sh
sudo pacman -S base-devel pkgconf libx11 libxtst libxrandr libxext \
  libxcomposite json-c libpng libjpeg-turbo dbus libxft
```

`libdbus-1-dev` and `libxft-dev` are optional: without them the build still
works, but the native Wayland backend and Xft dialog fonts are left out.

The tests also need `Xephyr`, `xdpyinfo`, `xprop` and `metacity`, and a parent
X display (use `xvfb-run` on a headless machine).

## Install

### Prebuilt binary (no compiling)

Download the latest release archive and checksum file from the
[Releases](../../releases) page:

```sh
sha256sum -c SHA256SUMS
tar -xzf fossdive-1.0.0-linux-x86_64.tar.gz
cd fossdive-1.0.0-linux-x86_64
./fossdive --version
sudo ./install.sh
```

The archive contains the compiled `fossdive` executable, `install.sh`, this
README, the license, the changelog and the documentation.

The prebuilt binary targets 64-bit Linux (x86_64) and links against the system
libraries below. On Debian / Ubuntu install them with:

```sh
sudo apt install libx11-6 libxtst6 libxrandr2 libxext6 libxcomposite1 \
  libjson-c5 libpng16-16 libjpeg-turbo8 libdbus-1-3
```

`libdbus-1-3` is needed only for the native Wayland backend; X11 works without
it when the archive was built without it.

### Build from source

```sh
git clone https://github.com/XPDevs/FossDive.git
cd FossDive
make -j4
sudo make install
```

`make` builds `build/release/fossdive`. `make install` copies the executable to
`/usr/local/bin/fossdive`. Use `PREFIX=/some/prefix` or `DESTDIR=/staging` to
change the location.

## Quick start

```sh
# Check the backend, capabilities and configuration
fossdive --status

# Take a screenshot
fossdive --screenshot --output /tmp/shot.png

# Move, click and type with the real pointer
fossdive --mouse-move 400 300
fossdive --mouse-click left
fossdive --keyboard-type "Hello world"

# List windows and focus one
fossdive --windows
fossdive --window-focus 0x05200003

# Clipboard, waits and workspaces
fossdive --clipboard-set "Hello from FossDive"
fossdive --clipboard-get
fossdive --wait-window "Save" --timeout-ms 5000
fossdive --workspaces
fossdive --launch-app /usr/bin/gedit
fossdive --open-url https://example.com

# Use the agent cursor instead of the real pointer
fossdive --virtual-cursor --mouse-move 742 386
fossdive --virtual-cursor --mouse-click left
```

Run `fossdive --help` for every option.

## Session mode

A session reads one JSON request per line on stdin and writes one JSON response
per line on stdout. Diagnostics go to stderr.

```sh
fossdive --session --virtual-cursor
```

```json
{"id":1,"action":"screenshot","output":"/tmp/shot.png"}
{"id":2,"action":"mouse_move","x":742,"y":386}
{"id":3,"action":"mouse_click","button":"left"}
{"id":4,"action":"keyboard_type","text":"Hello world"}
{"id":5,"action":"clipboard_set","text":"Hello world"}
{"id":6,"action":"window_info","window_id":"0x05200003"}
{"id":7,"action":"request_permission","reason":"Send the email to Bob"}
{"id":8,"action":"shutdown"}
```

Every response has `id`, `success` and `action`. Errors have a stable `code`
and a clear `message`. See [docs/JSON_PROTOCOL.md](docs/JSON_PROTOCOL.md) for
every action, field, response and error code.

## Agent cursor

With `--virtual-cursor` (or `virtual_cursor = true`), mouse actions use an
agent-owned cursor instead of the user's pointer:

- A cyan arrow loaded from the PNG asset `assets/cursor.png` (change it with
  `cursor_asset`) inside a circular halo ring.
- Smooth eased movement, with a click ripple on each click.
- Click-through, so the window below receives the click.
- Visible only while the agent uses it. After `virtual_cursor_idle_ms`
  (default 6000 ms) the cursor hides and its overlay window is destroyed.
- The user's real pointer is saved and restored, and is never grabbed.

See [docs/VIRTUAL_CURSOR.md](docs/VIRTUAL_CURSOR.md).

## Permission prompts

FossDive shows an on-screen Allow/Deny card when:

1. the agent sends `request_permission`,
2. an input action has an `approval` text, or
3. the active window title contains a keyword from `permission_keywords`
   (`pay`, `checkout`, `send`, `delete`, `transfer`, and more).

The agent waits until the user clicks Allow/Deny or uses the keyboard
(`Y` = allow, `N`/`Esc`/`Enter` = deny). Denied actions do not run and return
`PERMISSION_DENIED`. Configure a policy (`standard`, `all_input` or `strict`),
trusted and always-prompt window lists, and an optional JSONL audit log. See
[docs/PERMISSIONS.md](docs/PERMISSIONS.md).

## Configuration

FossDive works without configuration. Optional files are read from
`/etc/fossdive/config.ini` and
`$XDG_CONFIG_HOME/fossdive/config.ini` (or `~/.config/fossdive/config.ini`).
`--config FILE` uses an explicit file, and command-line options override it.

```ini
# ~/.config/fossdive/config.ini
virtual_cursor = true
virtual_cursor_idle_ms = 6000
permission_policy = standard
permission_timeout_seconds = 120
audit_log = ~/.local/state/fossdive/audit.jsonl
allow_launch = true
screenshot_format = png
screenshot_dir = /tmp/fossdive
```

See [docs/CONFIGURATION.md](docs/CONFIGURATION.md) for every key, default and
range.

## Documentation

| Document | What it covers |
| --- | --- |
| [docs/CLI_REFERENCE.md](docs/CLI_REFERENCE.md) | Every command-line option, command and exit code |
| [docs/JSON_PROTOCOL.md](docs/JSON_PROTOCOL.md) | The JSONL session protocol, actions, responses and error codes |
| [docs/CONFIGURATION.md](docs/CONFIGURATION.md) | Configuration files, keys, defaults and ranges |
| [docs/VIRTUAL_CURSOR.md](docs/VIRTUAL_CURSOR.md) | The agent cursor: halo, motion, click ripple, visibility and auto-hide |
| [docs/PERMISSIONS.md](docs/PERMISSIONS.md) | Allow/Deny prompts, permission policies, window lists and audit log |
| [docs/PUBLISHING.md](docs/PUBLISHING.md) | How to publish the repository and release assets on GitHub |
| [SECURITY.md](SECURITY.md) | How to report a security vulnerability |

## Development and tests

```sh
make            # release build in build/release/fossdive
make debug      # debug build in build/debug/fossdive
make test       # debug build + full test suite in a private Xephyr display
make test-asan  # same tests with AddressSanitizer and UBSan
make clean      # remove build output
```

The test suite starts its own nested X server with `-no-host-grab`, so it does
not take the keyboard or mouse from the desktop. On a headless machine run it
under a virtual display:

```sh
xvfb-run -a -s "-screen 0 1280x800x24" make test
```

GitHub Actions runs the same build and tests on every push and pull request
(`.github/workflows/ci.yml`).

## Project layout

```
include/fossdive/   public headers
src/cli/            argument parsing, commands, help
src/config/         configuration loading and validation
src/core/           action dispatch and status
src/display/        display list helpers
src/input/          mouse, keyboard, virtual cursor, permissions
src/output/         JSON and human output
src/platform/      backend selection, the Linux/X11 backend and the Wayland portal backend
src/screen/         capture, image encoding, screenshot targets
src/session/        JSONL session loop and line reader
src/utils/          errors, logging, memory, strings, time
assets/             cursor PNG asset loaded at runtime
tests/              test programs, test runner and X11 receiver helper
scripts/            packaging and install helpers
docs/               documentation
.github/workflows/  CI and release automation
```

## Limitations

- On the native Wayland backend, xdg-desktop-portal does not expose window
  management, workspaces, the virtual cursor or window capture. Screenshots
  capture the whole screen; input uses the RemoteDesktop portal. The first
  input action opens the desktop portal permission dialog, and the user must
  approve the remote desktop session.
- X11 is preferred when `DISPLAY` is set, including under XWayland. XWayland
  reaches X11 applications only and screenshots may omit native Wayland
  surfaces.
- The agent cursor needs the X11 SHAPE and XTEST extensions. Its arrow is loaded
  from the PNG asset `assets/cursor.png` (or the file set with
  `cursor_asset`); the halo ring and click ripple are drawn by the program.
- Window focus, maximize, minimize, move, resize, restore, fullscreen and
  workspaces need an EWMH-compatible window manager. Move and resize on a
  maximized window fail with `WINDOW_OPERATION_FAILED`.
- Keyboard input is injected with XTEST on X11 and with portal keysyms on
  Wayland. A small settle delay (40 ms) is added after a hotkey so the focused
  application can react before the next action.
- `launch_app` and `open_url` do not use a shell. They are controlled by
  `allow_launch` (default `true`) and `open_url` accepts only `http://`,
  `https://` and `mailto:` URLs.

## Contributing

Issues and pull requests are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md)
before you start. Release steps are in [docs/PUBLISHING.md](docs/PUBLISHING.md).

## License

FossDive is released under the [MIT License](LICENSE).
