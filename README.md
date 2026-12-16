# FossDive

[![CI](https://github.com/XPDevs/FossDive/actions/workflows/ci.yml/badge.svg)](https://github.com/XPDevs/FossDive/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![Version](https://img.shields.io/badge/version-1.0.0-00b8d4.svg)
![Platform](https://img.shields.io/badge/platform-Linux%20X11-lightgrey.svg)

FossDive is a free, open-source desktop-control framework for external agents,
written in pure C. It gives an agent "eyes and hands" on a Linux X11 desktop:
screenshots, mouse and keyboard input, window control, an agent-owned on-screen
cursor, and user permission prompts.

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
- **Window control**: list, active window, info, focus, move, resize, minimize,
  maximize, and close with confirmation.
- **Sessions**: JSONL request/response protocol with action limits, timeouts,
  idle timeout, emergency stop, and full input release on exit.
- **Configuration** through INI files and command-line overrides.

## Requirements

- Linux with an X11 display (`DISPLAY` set). XWayland works for X11
  applications. The Wayland backend is not implemented in this build.
- X server extensions: XTEST, SHAPE, Composite (for obscured windows) and an
  EWMH-compatible window manager for window operations.
- Build tools: a C17 compiler, `make`, `pkg-config`.
- Libraries: Xlib, XTest, XRandR, Xext, XComposite, json-c, libpng, libjpeg.

Debian / Ubuntu build packages:

```sh
sudo apt install build-essential pkg-config libx11-dev libxtst-dev \
  libxrandr-dev libxext-dev libxcomposite-dev libjson-c-dev libpng-dev \
  libjpeg-dev
```

Fedora:

```sh
sudo dnf install gcc make pkgconf-pkg-config libX11-devel libXtst-devel \
  libXrandr-devel libXext-devel libXcomposite-devel json-c-devel libpng-devel \
  libjpeg-turbo-devel
```

Arch Linux:

```sh
sudo pacman -S base-devel pkgconf libx11 libxtst libxrandr libxext \
  libxcomposite json-c libpng libjpeg-turbo
```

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
  libjson-c5 libpng16-16 libjpeg-turbo8
```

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
{"id":5,"action":"request_permission","reason":"Send the email to Bob"}
{"id":6,"action":"shutdown"}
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
`PERMISSION_DENIED`. See [docs/PERMISSIONS.md](docs/PERMISSIONS.md).

## Configuration

FossDive works without configuration. Optional files are read from
`/etc/fossdive/config.ini` and
`$XDG_CONFIG_HOME/fossdive/config.ini` (or `~/.config/fossdive/config.ini`).
`--config FILE` uses an explicit file, and command-line options override it.

```ini
# ~/.config/fossdive/config.ini
virtual_cursor = true
virtual_cursor_idle_ms = 6000
permission_timeout_seconds = 120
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
| [docs/PERMISSIONS.md](docs/PERMISSIONS.md) | On-screen Allow/Deny prompts for sensitive actions |
| [docs/PUBLISHING.md](docs/PUBLISHING.md) | How to publish the repository and release assets on GitHub |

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
src/platform/      backend selection and the Linux/X11 backend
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

- X11 only. Native Wayland is not implemented.
- The agent cursor needs the SHAPE and XTEST extensions. Its arrow is loaded
  from the PNG asset `assets/cursor.png` (or the file set with
  `cursor_asset`); the halo ring and click ripple are drawn by the program.
- Window focus, maximize, minimize, move and resize need an EWMH-compatible
  window manager. Move and resize on a maximized window fail with
  `WINDOW_OPERATION_FAILED`.
- Keyboard input is injected with XTEST. A small settle delay (40 ms) is added
  after a hotkey so the focused application can react before the next action.

## Contributing

Issues and pull requests are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md)
before you start. Release steps are in [docs/PUBLISHING.md](docs/PUBLISHING.md).

## License

FossDive is released under the [MIT License](LICENSE).
