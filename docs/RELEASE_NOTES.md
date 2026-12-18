# FossDive 1.0.0

The first public release of **FossDive**, a free and open-source
desktop-control framework for external agents, written in pure C.

FossDive gives an agent "eyes and hands" on a Linux desktop: screenshots,
mouse and keyboard input, clipboard access, window and workspace control,
application launch, an agent-owned on-screen cursor, and on-screen permission
prompts. It supports X11 and, through xdg-desktop-portal, native Wayland. It
has no built-in AI and no provider configuration. An external program drives it
through the command line or a JSONL session.

## Highlights

- **Screenshots** of the desktop, one display, one window or a region. PNG or
  JPEG, optional scaling and `skip_if_unchanged`.
- **Mouse**: move, relative move, click, double-click, right-click, press,
  release, scroll and drag.
- **Keyboard**: UTF-8 typing, press, hold, release and hotkeys.
- **Agent cursor** (opt-in): a cyan arrow loaded at runtime from the PNG
  asset `assets/cursor.png` (change it with `cursor_asset`), with a halo ring,
  smooth eased movement, a click ripple, and click-through overlay. It appears
  only while the agent uses it, hides after 6 seconds idle by default, and
  never grabs the user's real pointer.
- **Permission prompts**: on-screen Allow/Deny card for `request_permission`,
  per-action `approval` text, and sensitive window-title keywords (`pay`,
  `checkout`, `send`, `delete`, `transfer`, and more).
- **Window and workspace control**: list, active window, info, focus, move,
  resize, minimize, maximize, restore, fullscreen and confirmed close; list and
  switch EWMH workspaces and move windows between them.
- **Clipboard, waits and launch**: read/write UTF-8 clipboard text, wait for a
  window or screen change, launch an application without a shell and open
  http/https/mailto URLs.
- **Permission policies**: `standard`, `all_input` and `strict`, trusted and
  always-prompt window lists, and an optional JSONL audit log.
- **Native Wayland**: xdg-desktop-portal RemoteDesktop input and Screenshot
  capture, with zenity/kdialog prompts and wl-clipboard support. X11 remains
  the default when `DISPLAY` is set.
- **Sessions**: JSONL request/response protocol with action limits, session and
  idle timeouts, emergency stop and full input release on exit.
- **Configuration** through INI files and command-line overrides.

## Prebuilt binary (no compiling)

The release asset `fossdive-1.0.0-linux-x86_64.tar.gz` contains the compiled
`fossdive` executable, `install.sh`, the README, the MIT license, the changelog
and the documentation. It is built for **64-bit Linux (x86_64)**.

```sh
sha256sum -c SHA256SUMS
tar -xzf fossdive-1.0.0-linux-x86_64.tar.gz
cd fossdive-1.0.0-linux-x86_64
./fossdive --version
sudo ./install.sh
```

`install.sh` copies `fossdive` to `/usr/local/bin/fossdive`. Use
`PREFIX=$HOME/.local ./install.sh` to install for one user only.

### Runtime libraries

The prebuilt binary links against system libraries. On Debian / Ubuntu:

```sh
sudo apt install libx11-6 libxtst6 libxrandr2 libxext6 libxcomposite1 \
  libjson-c5 libpng16-16 libjpeg-turbo8 libdbus-1-3
```

On Fedora:

```sh
sudo dnf install libX11 libXtst libXrandr libXext libXcomposite json-c libpng libjpeg-turbo
```

On Arch Linux:

```sh
sudo pacman -S libx11 libxtst libxrandr libxext libxcomposite json-c libpng libjpeg-turbo
```

## Build from source

Build tools: C17 compiler, `make`, `pkg-config`, plus the development packages
for Xlib, XTest, XRandR, Xext, XComposite, json-c, libpng and libjpeg.
`libdbus-1-dev` enables the native Wayland backend and `libxft-dev` enables
UTF-8 fonts in the X11 permission dialog; both are optional.

```sh
sudo apt install build-essential pkg-config libx11-dev libxtst-dev \
  libxrandr-dev libxext-dev libxcomposite-dev libjson-c-dev libpng-dev \
  libjpeg-dev libdbus-1-dev libxft-dev

git clone https://github.com/XPDevs/FossDive.git
cd FossDive
make -j4
sudo make install
```

## Quick start

```sh
fossdive --status
fossdive --screenshot --output /tmp/shot.png
fossdive --virtual-cursor --mouse-move 400 300
fossdive --virtual-cursor --mouse-click left
fossdive --virtual-cursor --keyboard-type "Hello world"
```

Session mode:

```sh
fossdive --session --virtual-cursor
```

```json
{"id":1,"action":"screenshot"}
{"id":2,"action":"mouse_move","x":400,"y":300}
{"id":3,"action":"mouse_click","button":"left"}
{"id":4,"action":"shutdown"}
```

## Requirements

- Linux with X11 (`DISPLAY`), or a Wayland session with xdg-desktop-portal.
  XWayland works for X11 applications. X11 is preferred when `DISPLAY` is set.
- X11: XTEST, SHAPE and Composite extensions, and an EWMH-compatible window
  manager for focus, maximize, minimize, move, resize, restore, fullscreen and
  workspace operations.
- Wayland: xdg-desktop-portal with RemoteDesktop and Screenshot support,
  `zenity` or `kdialog`, and `wl-clipboard` for clipboard access.

## Known limitations

- The native Wayland backend cannot control windows or workspaces, cannot show
  the virtual cursor and cannot capture a single window; screenshots capture
  the whole screen. The first input action opens the desktop portal permission
  dialog.
- The agent cursor arrow is loaded from a PNG file (`assets/cursor.png` or
  `cursor_asset`, 64x64 pixels or smaller); the halo ring and click ripple are
  drawn by the program.
- Move and resize on a maximized window fail with `WINDOW_OPERATION_FAILED`.
- Keyboard input uses XTEST on X11 and portal keysyms on Wayland, with a 40 ms
  settle delay after hotkeys on X11.

## Checksums

Verify the download with `SHA256SUMS`:

```sh
sha256sum -c SHA256SUMS
```

## Documentation

- [CLI Reference](docs/CLI_REFERENCE.md)
- [JSON Protocol](docs/JSON_PROTOCOL.md)
- [Configuration](docs/CONFIGURATION.md)
- [Agent Virtual Cursor](docs/VIRTUAL_CURSOR.md)
- [Permission Prompts](docs/PERMISSIONS.md)

## License

MIT License. See [LICENSE](LICENSE).
