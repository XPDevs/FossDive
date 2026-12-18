# Changelog

All notable changes to FossDive are documented in this file. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added

- Native Wayland backend through xdg-desktop-portal (RemoteDesktop input,
  Screenshot capture, zenity/kdialog prompts and wl-clipboard support). X11
  stays the default when `DISPLAY` is set.
- Permission policies (`standard`, `all_input`, `strict`), trusted and
  always-prompt window lists (`permission_allow_windows`,
  `permission_deny_windows`), and an optional JSONL audit log (`audit_log`).
- Clipboard actions `clipboard_get` and `clipboard_set` (X11 and Wayland).
- Wait actions `wait_for_window` and `wait_for_screen_change`.
- Launch actions `launch_app` and `open_url`, controlled by `allow_launch`.
- Window actions `window_restore` and `window_fullscreen`; workspace actions
  `workspaces`, `workspace_switch` and `window_move_to_workspace`.
- Python SDK and MCP server under `sdk/python/`.
- Optional Xft fonts for the X11 permission dialog, with core-font fallback.
- Focused tests for clipboard, waits, launch, workspaces, restore/fullscreen,
  permission policies, audit logging and the new CLI options.

### Fixed

- Typing now respects Caps Lock and the active keyboard layout.
- `make test-asan` builds cleanly on GCC 13 (sanitizer and warning fixes).
- Permission waits no longer count toward `action_timeout_ms`; drag, typing and
  wait loops check real deadlines.
- The permission dialog now shows a countdown and uses Enter to deny.

### Changed

- Window actions in the JSON protocol now use the `window_id` field; `id` is
  always the request id. The Python SDK and docs were updated to match.
- `--approval` is accepted by window, workspace, clipboard, screenshot, launch
  and open-URL actions as well as mouse and keyboard actions.

## [1.0.0] - 2026-12-16

First public release.

### Added

- Linux/X11 backend with screenshots, mouse, keyboard and window control.
- Screenshots of the desktop, a display, a window or a region, in PNG or JPEG,
  with optional scaling, quality/compression and `skip_if_unchanged`.
- Mouse actions: move, move relative, click, double-click, right-click, press,
  release, scroll and drag with configurable duration.
- Keyboard actions: UTF-8 typing, press, hold, release and hotkeys, with key
  remapping for characters that are not in the current layout.
- Opt-in agent cursor (`virtual_cursor`): cyan arrow loaded at runtime from
  the PNG asset `assets/cursor.png` (change with `cursor_asset`) with a halo
  ring, smooth eased movement, click ripple, click-through overlay, lazy
  create/destroy, auto-hide after `virtual_cursor_idle_ms` (default 6000 ms),
  and real-pointer save/restore.
- On-screen permission prompts: `request_permission`, per-action `approval`
  text, and sensitive window-title keyword matching with configurable
  keywords and timeout.
- Window actions: list, active window, info, focus, move, resize, minimize,
  maximize and confirmed close.
- JSONL session mode with action limits, session and idle timeouts, emergency
  stop, signal handling and release of all held inputs.
- JSON and human command-line output, exit codes and stable error codes.
- INI configuration files, CLI overrides and `--status`.
- Test suite covering JSON, CLI, screen capture, mouse, keyboard, windows and
  sessions in a private Xephyr display.
- Documentation for the CLI, JSON protocol, configuration, agent cursor and
  permission prompts.
- GitHub Actions CI and a release workflow that packages a prebuilt Linux
  x86_64 binary and creates a draft release.
