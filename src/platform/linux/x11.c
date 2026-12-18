#include "x11_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <X11/extensions/shape.h>

static sd_xtrap_t *g_trap = NULL;

static int x11_error_handler(Display *dpy, XErrorEvent *event)
{
    (void)dpy;
    if (g_trap != NULL) {
        if (!g_trap->occurred) {
            g_trap->occurred = true;
            g_trap->error_code = event->error_code;
            g_trap->request_code = event->request_code;
            g_trap->minor_code = event->minor_code;
            g_trap->resource_id = event->resourceid;
        }
        return 0;
    }
    SD_LOGW("X11 error %s (code %d), request %u.%u, resource 0x%lx",
            sd_x11_error_name((int)event->error_code), (int)event->error_code,
            (unsigned)event->request_code, (unsigned)event->minor_code, event->resourceid);
    return 0;
}

static int x11_io_error_handler(Display *dpy)
{
    (void)dpy;
    static const char msg[] = "FossDive: error: lost connection to the X server\n";
    ssize_t ignored = write(STDERR_FILENO, msg, sizeof(msg) - 1);
    (void)ignored;
    _exit(SD_EXIT_DISPLAY);
}

void sd_x11_trap_begin(sd_xtrap_t *trap)
{
    memset(trap, 0, sizeof(*trap));
    trap->prev = g_trap;
    g_trap = trap;
}

int sd_x11_trap_end(Display *dpy, sd_xtrap_t *trap)
{
    if (dpy != NULL) {
        XSync(dpy, False);
    }
    bool occurred = trap->occurred;
    if (g_trap == trap) {
        g_trap = trap->prev;
    }
    return occurred ? 1 : 0;
}

const char *sd_x11_error_name(int code)
{
    switch (code) {
    case 1:
        return "BadRequest";
    case 2:
        return "BadValue";
    case 3:
        return "BadWindow";
    case 4:
        return "BadPixmap";
    case 5:
        return "BadAtom";
    case 6:
        return "BadCursor";
    case 7:
        return "BadFont";
    case 8:
        return "BadMatch";
    case 9:
        return "BadDrawable";
    case 10:
        return "BadAccess";
    case 11:
        return "BadAlloc";
    case 12:
        return "BadColor";
    case 13:
        return "BadGC";
    case 14:
        return "BadIDChoice";
    case 15:
        return "BadName";
    case 16:
        return "BadLength";
    case 17:
        return "BadImplementation";
    default:
        return "XError";
    }
}

void sd_x11_error_from_trap(sd_error_t *err, const sd_xtrap_t *trap,
                            const char *fallback_code, const char *what)
{
    if (err == NULL) {
        return;
    }
    if (trap != NULL && trap->occurred) {
        sd_error_set(err, fallback_code, "X11 error %s (code %d) during %s.",
                     sd_x11_error_name(trap->error_code), trap->error_code, what);
    } else {
        sd_error_set(err, fallback_code, "%s failed.", what);
    }
}

sd_x11_t *sd_x11_platform(sd_context_t *ctx)
{
    if (ctx == NULL) {
        return NULL;
    }
    return (sd_x11_t *)ctx->platform;
}

Display *sd_x11_display(sd_context_t *ctx)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    return x != NULL ? x->dpy : NULL;
}

static Atom intern(Display *dpy, const char *name)
{
    return XInternAtom(dpy, name, False);
}

static void intern_atoms(sd_x11_t *x)
{
    x->atoms.net_supported = intern(x->dpy, "_NET_SUPPORTED");
    x->atoms.net_supporting_wm_check = intern(x->dpy, "_NET_SUPPORTING_WM_CHECK");
    x->atoms.net_client_list = intern(x->dpy, "_NET_CLIENT_LIST");
    x->atoms.net_active_window = intern(x->dpy, "_NET_ACTIVE_WINDOW");
    x->atoms.net_wm_name = intern(x->dpy, "_NET_WM_NAME");
    x->atoms.utf8_string = intern(x->dpy, "UTF8_STRING");
    x->atoms.net_wm_state = intern(x->dpy, "_NET_WM_STATE");
    x->atoms.net_wm_state_hidden = intern(x->dpy, "_NET_WM_STATE_HIDDEN");
    x->atoms.net_wm_state_maximized_vert = intern(x->dpy, "_NET_WM_STATE_MAXIMIZED_VERT");
    x->atoms.net_wm_state_maximized_horz = intern(x->dpy, "_NET_WM_STATE_MAXIMIZED_HORZ");
    x->atoms.net_wm_state_fullscreen = intern(x->dpy, "_NET_WM_STATE_FULLSCREEN");
    x->atoms.net_moveresize_window = intern(x->dpy, "_NET_MOVERESIZE_WINDOW");
    x->atoms.net_close_window = intern(x->dpy, "_NET_CLOSE_WINDOW");
    x->atoms.net_frame_extents = intern(x->dpy, "_NET_FRAME_EXTENTS");
    x->atoms.net_current_desktop = intern(x->dpy, "_NET_CURRENT_DESKTOP");
    x->atoms.net_number_of_desktops = intern(x->dpy, "_NET_NUMBER_OF_DESKTOPS");
    x->atoms.net_desktop_names = intern(x->dpy, "_NET_DESKTOP_NAMES");
    x->atoms.net_wm_desktop = intern(x->dpy, "_NET_WM_DESKTOP");
    x->atoms.wm_protocols = intern(x->dpy, "WM_PROTOCOLS");
    x->atoms.wm_delete_window = intern(x->dpy, "WM_DELETE_WINDOW");
    x->atoms.wm_state = intern(x->dpy, "WM_STATE");
    x->atoms.wm_change_state = intern(x->dpy, "WM_CHANGE_STATE");
}

static int x11_open(sd_context_t *ctx, sd_error_t *err)
{
    sd_x11_t *x = sd_calloc(1, sizeof(*x));
    ctx->platform = x;
    x->scale = 1.0;

    XSetErrorHandler(x11_error_handler);
    XSetIOErrorHandler(x11_io_error_handler);

    Display *dpy = XOpenDisplay(NULL);
    if (dpy == NULL) {
        const char *display = getenv("DISPLAY");
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE,
                     "Cannot open X11 display '%s'. Check that DISPLAY is set and the X server is running.",
                     display != NULL && display[0] != '\0' ? display : "(unset)");
        free(x);
        ctx->platform = NULL;
        return SD_ERR;
    }

    x->dpy = dpy;
    x->screen = DefaultScreen(dpy);
    x->root = RootWindow(dpy, x->screen);
    x->visual = DefaultVisual(dpy, x->screen);
    x->depth = DefaultDepth(dpy, x->screen);

    int event_base = 0;
    int error_base = 0;
    int major = 0;
    int minor = 0;
    x->has_xtest = XTestQueryExtension(dpy, &event_base, &error_base, &major, &minor) ? true : false;
    x->has_shm = XShmQueryExtension(dpy) ? true : false;
    x->has_randr = XRRQueryExtension(dpy, &event_base, &error_base) ? true : false;
    x->has_composite =
        XCompositeQueryExtension(dpy, &event_base, &error_base) ? true : false;
    x->has_xfixes = false;
    x->has_shape = XShapeQueryExtension(dpy, &event_base, &error_base) ? true : false;

    x->scale = sd_x11_query_scale(dpy);
    if (!(x->scale >= 0.5 && x->scale <= 10.0)) {
        x->scale = 1.0;
    }

    intern_atoms(x);

    ctx->capabilities = SD_CAP_SCREENSHOT | SD_CAP_WINDOW_INFO | SD_CAP_WINDOW_CONTROL |
                        SD_CAP_WINDOW_CLOSE | SD_CAP_CLIPBOARD | SD_CAP_WORKSPACES;
    if (x->has_xtest) {
        ctx->capabilities |= SD_CAP_INPUT | SD_CAP_RELATIVE_MOUSE | SD_CAP_PERMISSION_PROMPT;
    }
    if (x->has_shape) {
        ctx->capabilities |= SD_CAP_VIRTUAL_CURSOR;
    }

    SD_LOGD("X11 connected: display=%s screen=%d depth=%d xtest=%d shm=%d randr=%d composite=%d scale=%.3f",
            DisplayString(dpy), x->screen, x->depth, x->has_xtest ? 1 : 0, x->has_shm ? 1 : 0,
            x->has_randr ? 1 : 0, x->has_composite ? 1 : 0, x->scale);
    return SD_OK;
}

static void x11_close(sd_context_t *ctx)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL) {
        return;
    }
    sd_x11_keyboard_cleanup(ctx);
    sd_x11_clipboard_cleanup(ctx);
    sd_x11_overlay_cleanup(ctx);
    sd_x11_capture_cleanup(ctx);
    if (x->dpy != NULL) {
        XCloseDisplay(x->dpy);
    }
    free(x);
    ctx->platform = NULL;
}

static const sd_backend_ops_t x11_ops = {
    .name = "x11",
    .capabilities = SD_CAP_SCREENSHOT | SD_CAP_WINDOW_INFO | SD_CAP_WINDOW_CONTROL |
                    SD_CAP_WINDOW_CLOSE | SD_CAP_CLIPBOARD | SD_CAP_WORKSPACES,
    .open = x11_open,
    .close = x11_close,
    .get_displays = sd_x11_get_displays,
    .capture_region = sd_x11_capture_region,
    .capture_window = sd_x11_capture_window,
    .cursor_get = sd_x11_cursor_get,
    .cursor_move_abs = sd_x11_cursor_move_abs,
    .cursor_move_rel = sd_x11_cursor_move_rel,
    .mouse_button = sd_x11_mouse_button,
    .mouse_scroll = sd_x11_mouse_scroll,
    .type_text = sd_x11_type_text,
    .key_tap = sd_x11_key_tap,
    .key_hold = sd_x11_key_hold,
    .key_release = sd_x11_key_release,
    .hotkey = sd_x11_hotkey,
    .release_all_keys = sd_x11_keyboard_release_all,
    .window_list = sd_x11_window_list,
    .window_get = sd_x11_window_get,
    .window_active = sd_x11_window_active,
    .window_focus = sd_x11_window_focus,
    .window_move = sd_x11_window_move,
    .window_resize = sd_x11_window_resize,
    .window_minimize = sd_x11_window_minimize,
    .window_maximize = sd_x11_window_maximize,
    .window_restore = sd_x11_window_restore,
    .window_fullscreen = sd_x11_window_fullscreen,
    .window_close = sd_x11_window_close,
    .workspace_list = sd_x11_workspace_list,
    .workspace_switch = sd_x11_workspace_switch,
    .window_move_to_workspace = sd_x11_window_move_to_workspace,
    .clipboard_get = sd_x11_clipboard_get,
    .clipboard_set = sd_x11_clipboard_set,
    .overlay_show = sd_x11_overlay_show,
    .overlay_move = sd_x11_overlay_move,
    .overlay_jump = sd_x11_overlay_jump,
    .overlay_pulse = sd_x11_overlay_pulse,
    .permission_prompt = sd_x11_permission_prompt
};

const sd_backend_ops_t *sd_backend_x11(void)
{
    return &x11_ops;
}
