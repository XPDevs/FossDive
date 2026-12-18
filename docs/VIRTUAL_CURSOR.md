# Agent Virtual Cursor

The virtual cursor is available on the X11 backend. The Wayland portal backend
reports `virtual_cursor` as unsupported and continues without it.

The agent virtual cursor gives the agent its own on-screen pointer. Mouse
actions move and click this cursor while the user keeps their real mouse and
keyboard. The user can keep working while the agent acts.

The design follows the idea of an agent-owned cursor: the agent has its own cursor,
separate from the system pointer, and draws an overlay on the screen to show
what it is doing. FossDive shows a halo ring around the arrow tip, smooth
movement and a click ripple.

## Enabling

The virtual cursor is opt-in:

- Configuration: `virtual_cursor = true`
- CLI: `--virtual-cursor` (or `--no-virtual-cursor` to turn it off)
- Session action: `{"id":1,"action":"virtual_cursor","show":true}`

It needs X11 with the SHAPE and XTEST extensions. `--status` reports
`virtual_cursor=yes` in the capabilities line when it is available.

## What the cursor looks like

- A cyan arrow with a dark outline, loaded at runtime from the PNG asset
  `assets/cursor.png` (or the file set with `cursor_asset`).
- A circular halo ring around the arrow tip: a cyan ring with a dark keyline.
- A click ripple: an expanding cyan ring for about 160 ms after a click.
- The overlay is click-through: its input shape is empty, so clicks reach the
  window below. It is an override-redirect window and is raised while in use.

## Cursor image asset

The arrow is not drawn in the C code. It is a PNG image asset that the
program loads at startup of the cursor overlay:

- `assets/cursor.png` in the source tree is the default arrow. It is a 64x64
  RGBA PNG with a transparent background. The arrow tip is at pixel (28, 28);
  the halo ring and the click ripple centre on that point.
- The arrow can be any PNG of 64x64 pixels or smaller. PNG files with RGB,
  palette, grey, alpha or transparent colour are accepted; the image is
  converted to RGBA when it is loaded.
- The halo ring and the click ripple are still drawn by the program around
  the arrow tip. They are not part of the PNG.

The image file is found in this order:

1. The path in `cursor_asset`, when set in the configuration file.
2. `assets/cursor.png` next to the executable directory.
3. `share/fossdive/cursor.png` next to the executable's parent directory
   (this finds `/usr/local/share/fossdive/cursor.png` after `make install`
   or `install.sh`).
4. `../assets/cursor.png` and `../../assets/cursor.png` relative to the
   executable directory (this finds the source tree asset for
   `build/debug/fossdive` and `build/release/fossdive`).
5. `assets/cursor.png` in the current directory.
6. `/usr/local/share/fossdive/cursor.png` and
   `/usr/share/fossdive/cursor.png`.

If no image can be loaded, the mouse action fails with `FILE_IO_ERROR` and a
message that says where the image was expected. To use your own arrow, edit
`assets/cursor.png` or set `cursor_asset` to another PNG file.

## Visibility: only while the agent uses it

The cursor is not always on screen:

1. Enabling the virtual cursor does not create or map any overlay window.
2. The cursor appears on the first agent mouse action: `mouse_move`,
   `mouse_move_relative`, `mouse_click`, `mouse_double_click`, `mouse_right_click`,
   `mouse_press`, `mouse_scroll` or `mouse_drag`.
3. It stays visible while the agent keeps using it.
4. After `virtual_cursor_idle_ms` milliseconds without agent mouse use
   (default 6000), the session hides the cursor and destroys the overlay
   window. No overlay window or helper process stays in the background.
5. `{"action":"virtual_cursor","show":false}` hides it immediately.
6. `shutdown`, `emergency_stop`, a session timeout, a signal or normal session
   end removes the cursor before the process exits.

The session loop wakes at least every 200 ms while the cursor is visible, so
the hide happens on time even when a long session timeout is configured.

`virtual_cursor_idle_ms = 0` disables the idle hide (the cursor stays visible
until the session ends or `show: false` is sent).

## Smooth motion and click feedback

- `mouse_move` and `mouse_move_relative` animate the cursor along a straight
  path with ease-out cubic timing. The duration grows with distance: about
  100 ms for short moves up to 300 ms for long moves.
- `mouse_drag` moves the cursor along the drag path in steps paced by
  `duration_ms` (default 250 ms).
- A click shows an expanding ripple ring around the arrow tip. The ripple is
  part of the same overlay window and adds about 160 ms to the click action.
- The overlay window is moved with `XMoveWindow` each frame, so motion is
  smooth and does not flicker.

## Real pointer safety

The user's real pointer is never grabbed or followed.

- `cursor_position` and mouse responses report the agent cursor position as
  `x`/`y`/`coordinates`, plus `"virtual": true` and a `pointer` object with the
  real pointer position.
- For a click, press, scroll or drag, FossDive saves the real pointer position,
  moves the real pointer to the agent cursor point for the XTEST event, and
  then restores it. If the user moved the real pointer in the meantime, it is
  left where the user put it.
- Held buttons and keys are released when the session ends.
- While an Allow/Deny permission prompt is open, the agent cursor is hidden.
  It returns after the prompt only if it was visible before.

## Session action

```json
{"id":1,"action":"virtual_cursor","show":true}
{"id":2,"action":"virtual_cursor","show":true,"x":742,"y":386}
{"id":3,"action":"virtual_cursor","show":false}
```

| Field | Description |
| --- | --- |
| `show` | `true` enables and shows the cursor; `false` disables and hides it |
| `x`, `y` | Optional target position; both must be given together. Moves with animation and shows the cursor |

Response fields: `enabled`, `visible`, `position` (`{x,y}`), and `pointer`
(`{x,y}`, the real pointer). `visible` is true only while the cursor is on
screen.

## Configuration

| Key | Default | Description |
| --- | --- | --- |
| `virtual_cursor` | `false` | Enable the agent cursor |
| `virtual_cursor_idle_ms` | `6000` | Hide the cursor after this idle time in ms; 0 = never |
| `cursor_asset` | empty | PNG file for the arrow; empty = search the default paths |

## Requirements and limitations

- X11 only. The native Wayland backend does not support the overlay cursor;
  FossDive logs a warning and continues without it when it is enabled.
- Needs the SHAPE extension (for the click-through halo shape) and XTEST (for
  synthetic clicks and keys).
- The overlay arrow is loaded from a PNG asset with alpha blending. The halo
  ring and click ripple are drawn by the program with solid colours and dark
  outlines. The PNG must be 64x64 pixels or smaller.
- The cursor position is limited to the active displays.
- The overlay window exists only while the cursor is visible. If the session
  process is killed, the X server destroys its windows automatically.
