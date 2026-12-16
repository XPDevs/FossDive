# Changelog

All notable changes to FossDive are documented in this file. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/).

## [Unreleased]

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
