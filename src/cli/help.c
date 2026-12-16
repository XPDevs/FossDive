#include "cli.h"

#include <stdio.h>
#include <string.h>

static const char sd_help_text_a[] =
    "FossDive " FOSSDIVE_VERSION " - computer-control framework for external agents\n"
    "\n"
    "USAGE\n"
    "  fossdive [options] <command> [arguments]\n"
    "  fossdive --session [--max-actions N] [--session-timeout SEC] [--session-idle-timeout SEC]\n"
    "\n"
    "GENERAL\n"
    "  --help, -h                 Show this help and exit\n"
    "  --version, -V              Show the version and exit\n"
    "  --status                   Report backend, capabilities, permissions and configuration\n"
    "  --output-format FORMAT     Output format: human (default) or json\n"
    "  --json                     Same as --output-format json\n"
    "  --config FILE              Use an explicit configuration file\n"
    "  --backend NAME             Override backend: auto, x11, wayland\n"
    "  --log-level LEVEL          Override log level: debug, info, warn, error, off\n"
    "  --log-file FILE            Write logs to FILE instead of stderr\n"
    "  --virtual-cursor           Give the agent its own on-screen cursor (default off)\n"
    "  --no-virtual-cursor        Use the real pointer instead of the agent cursor\n"
    "\n"
    "SCREEN CAPTURE\n"
    "  --screenshot               Capture the full desktop\n"
    "      --output FILE          Output image file (default: <screenshot_dir>/screen.<ext>)\n"
    "      --image-format FMT     Image format: png or jpeg\n"
    "      --quality N            JPEG quality, 1-100 (default 85)\n"
    "      --compression N        PNG zlib level, 0-9 (default 6)\n"
    "      --display ID           Capture one display by id\n"
    "      --window ID            Capture one window by XID\n"
    "      --region X,Y,W,H       Capture a rectangle of the virtual desktop\n"
    "      --max-width N          Scale the image down to at most N pixels wide\n"
    "      --max-height N         Scale the image down to at most N pixels high\n"
    "      --skip-unchanged       Reuse the previous file when pixels, target and path match\n"
    "  --screen-info              List displays and virtual desktop bounds\n"
    "  --displays                 Alias of --screen-info\n"
    "\n"
    "MOUSE\n"
    "  --mouse-move X Y           Move the cursor to absolute virtual-desktop coordinates\n"
    "  --mouse-move-relative DX DY  Move the cursor relative to its current position\n"
    "  --mouse-click [BUTTON]     Click left (default), middle or right\n"
    "  --mouse-double-click [BUTTON]  Double-click a button\n"
    "  --mouse-right-click        Right-click at the current cursor position\n"
    "  --mouse-scroll DIR [N]     Scroll up, down, left or right by N notches (default 1)\n"
    "  --mouse-drag X1 Y1 X2 Y2 [BUTTON] [--duration-ms N]\n"
    "                             Press, drag to X2,Y2 and release (default left, 250 ms)\n"
    "  --mouse-press [BUTTON]     Press and hold a mouse button\n"
    "  --mouse-release [BUTTON]   Release a mouse button\n"
    "  --cursor-position          Print the cursor position and display\n"
    "\n"
    "KEYBOARD\n"
    "  --keyboard-type TEXT       Type UTF-8 text (newline and tab are supported)\n"
    "  --keyboard-press KEY       Tap one key: ENTER, ESC, TAB, F1-F12, arrows, etc.\n"
    "  --keyboard-hold KEY        Hold a key down (for example SHIFT)\n"
    "  --keyboard-release KEY     Release a held key\n"
    "  --keyboard-hotkey COMBO    Press a combination such as CTRL+L or CTRL+SHIFT+S\n"
    "\n"
    "AGENT CURSOR AND PERMISSIONS\n"
    "  --virtual-cursor           Mouse actions use the agent's own cursor: a cyan arrow\n"
    "                             with a halo ring, smooth motion and a click ripple. It\n"
    "                             appears only while the agent uses it and hides again\n"
    "                             after virtual_cursor_idle_ms (default 6000, 0 = never).\n"
    "                             The user's real mouse and keyboard stay free.\n"
    "  --approval TEXT            Ask the user to allow a mouse or keyboard action first\n"
    "  --request-permission TEXT  Show an Allow/Deny prompt and report the answer\n"
    "  The agent also asks before mouse or keyboard input in a window whose title contains a\n"
    "  sensitive keyword such as pay, checkout, send, delete or transfer. Configure the\n"
    "  list with permission_keywords and the wait with permission_timeout_seconds.\n"
    "  See docs/VIRTUAL_CURSOR.md and docs/PERMISSIONS.md for details.\n"
    "\n";

static const char sd_help_text_a2[] =
    "WINDOWS\n"
    "  --windows                  List open windows\n"
    "  --active-window            Show the active window\n"
    "  --window-info ID           Show details for one window\n"
    "  --window-focus ID          Focus (activate) a window\n"
    "  --window-move ID X Y       Move a window's client area to X,Y\n"
    "  --window-resize ID W H     Resize a window's client area\n"
    "  --window-minimize ID       Minimize a window\n"
    "  --window-maximize ID       Maximize a window\n"
    "  --window-close ID          Ask a window to close (requires --confirm by default)\n"
    "  --confirm, --yes           Confirm a window-close request\n"
    "\n"
    "WINDOW IDS\n"
    "  Window ids are printed as hexadecimal (for example 0x03a00007). Commands accept\n"
    "  decimal, 0x-prefixed, or JSON integer ids.\n"
    "\n";

static const char sd_help_text_b[] =
    "PERSISTENT SESSION\n"
    "  --session                  Read newline-delimited JSON requests on stdin and write one\n"
    "                             JSON response per line on stdout. Diagnostics go to stderr.\n"
    "  --max-actions N            Stop after N counted actions (default 1000)\n"
    "  --session-timeout SEC      Hard session duration limit (default 3600)\n"
    "  --session-idle-timeout SEC Exit after SEC seconds without a request (0 = disabled)\n"
    "\n"
    "  Example request lines:\n"
    "    {\"id\":1,\"action\":\"screen_info\"}\n"
    "    {\"id\":2,\"action\":\"screenshot\"}\n"
    "    {\"id\":3,\"action\":\"mouse_move\",\"x\":742,\"y\":386}\n"
    "    {\"id\":4,\"action\":\"mouse_click\",\"button\":\"left\"}\n"
    "    {\"id\":5,\"action\":\"keyboard_type\",\"text\":\"Hello world\"}\n"
    "    {\"id\":6,\"action\":\"emergency_stop\"}\n"
    "    {\"id\":7,\"action\":\"shutdown\"}\n"
    "    {\"id\":8,\"action\":\"virtual_cursor\",\"show\":true}\n"
    "    {\"id\":9,\"action\":\"request_permission\",\"reason\":\"Send the email to Bob\"}\n"
    "  See docs/JSON_PROTOCOL.md for every action, field and error code.\n"
    "\n"
    "OUTPUT AND EXIT CODES\n"
    "  JSON responses always contain \"success\" and \"action\". Failures contain\n"
    "  \"error\": {\"code\", \"message\"}. Logs never go to stdout.\n"
    "  Exit codes: 0 ok, 1 action failed, 2 usage/validation, 3 display/backend,\n"
    "  4 permission/confirmation, 6 window not found, 7 unsupported capability,\n"
    "  8 limit/timeout, 9 screenshot/I/O, 130 emergency stop.\n"
    "\n"
    "CONFIGURATION\n"
    "  Optional files: /etc/fossdive/config.ini and\n"
    "  $XDG_CONFIG_HOME/fossdive/config.ini (or ~/.config/fossdive/config.ini).\n"
    "  Command-line options override configuration. No configuration is required.\n"
    "  See docs/CLI_REFERENCE.md and docs/JSON_PROTOCOL.md.\n";

void sd_print_help(FILE *out)
{
    (void)fputs(sd_help_text_a, out);
    (void)fputs(sd_help_text_a2, out);
    (void)fputs(sd_help_text_b, out);
}

char *sd_help_text_copy(void)
{
    size_t a_len = sizeof(sd_help_text_a) - 1;
    size_t a2_len = sizeof(sd_help_text_a2) - 1;
    size_t b_len = sizeof(sd_help_text_b) - 1;
    char *copy = sd_malloc(a_len + a2_len + b_len + 1);
    memcpy(copy, sd_help_text_a, a_len);
    memcpy(copy + a_len, sd_help_text_a2, a2_len);
    memcpy(copy + a_len + a2_len, sd_help_text_b, b_len + 1);
    return copy;
}
