#include "x11_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <X11/Xatom.h>

#define SD_GEOM_X 0x01u
#define SD_GEOM_Y 0x02u
#define SD_GEOM_W 0x04u
#define SD_GEOM_H 0x08u

typedef struct sd_geom {
    int x;
    int y;
    int width;
    int height;
} sd_geom_t;

/* ------------------------------------------------------------------------- */
/* Property and attribute helpers                                            */
/* ------------------------------------------------------------------------- */

static bool get_property(sd_x11_t *x, Window win, Atom property, Atom req_type, long max_length,
                         Atom *actual_type, int *actual_format, unsigned long *nitems,
                         unsigned char **data)
{
    *actual_type = None;
    *actual_format = 0;
    *nitems = 0;
    *data = NULL;

    unsigned char *prop_data = NULL;
    unsigned long bytes_after = 0;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    int status = XGetWindowProperty(x->dpy, win, property, 0, max_length, False, req_type,
                                    actual_type, actual_format, nitems, &bytes_after, &prop_data);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (status != Success || occurred) {
        if (prop_data != NULL) {
            XFree(prop_data);
        }
        *actual_type = None;
        *nitems = 0;
        *data = NULL;
        return false;
    }
    *data = prop_data;
    return true;
}

static int get_attrs(sd_context_t *ctx, Window win, XWindowAttributes *attrs, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Status ok = XGetWindowAttributes(x->dpy, win, attrs);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (!ok || occurred) {
        if (occurred && (trap.error_code == BadWindow || trap.error_code == BadDrawable)) {
            sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx does not exist.",
                         (unsigned long)win);
        } else {
            sd_x11_error_from_trap(err, &trap, SD_ECODE_WINDOW_OPERATION_FAILED,
                                   "XGetWindowAttributes");
        }
        return SD_ERR;
    }
    return SD_OK;
}

static bool translate_coords(sd_x11_t *x, Window win, int *root_x, int *root_y)
{
    Window child = None;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Bool ok = XTranslateCoordinates(x->dpy, win, x->root, 0, 0, root_x, root_y, &child);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    return ok && !occurred;
}

static bool get_wm_states(sd_x11_t *x, Window win, Atom **atoms_out, size_t *count_out)
{
    *atoms_out = NULL;
    *count_out = 0;
    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned char *data = NULL;
    if (!get_property(x, win, x->atoms.net_wm_state, XA_ATOM, 1024, &actual_type,
                      &actual_format, &nitems, &data)) {
        return false;
    }
    if (actual_type != XA_ATOM || actual_format != 32 || nitems == 0 || data == NULL) {
        if (data != NULL) {
            XFree(data);
        }
        return true;
    }
    Atom *atoms = sd_calloc((size_t)nitems, sizeof(Atom));
    const unsigned long *values = (const unsigned long *)data;
    for (unsigned long i = 0; i < nitems; i++) {
        atoms[i] = (Atom)values[i];
    }
    XFree(data);
    *atoms_out = atoms;
    *count_out = (size_t)nitems;
    return true;
}

static bool state_has(const Atom *atoms, size_t count, Atom target)
{
    for (size_t i = 0; i < count; i++) {
        if (atoms[i] == target) {
            return true;
        }
    }
    return false;
}

static char *fetch_title(sd_x11_t *x, Window win)
{
    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned char *data = NULL;

    if (get_property(x, win, x->atoms.net_wm_name, x->atoms.utf8_string, 65536, &actual_type,
                     &actual_format, &nitems, &data) &&
        actual_type == x->atoms.utf8_string && actual_format == 8 && nitems > 0 && data != NULL) {
        char *clean = sd_utf8_sanitize_copy((const char *)data, (size_t)nitems);
        XFree(data);
        return clean;
    }
    if (data != NULL) {
        XFree(data);
        data = NULL;
    }

    if (get_property(x, win, XA_WM_NAME, AnyPropertyType, 65536, &actual_type, &actual_format,
                     &nitems, &data) &&
        actual_type != None && actual_format == 8 && nitems > 0 && data != NULL) {
        char *clean = sd_utf8_sanitize_copy((const char *)data, (size_t)nitems);
        XFree(data);
        return clean;
    }
    if (data != NULL) {
        XFree(data);
    }

    char *legacy = NULL;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Status ok = XFetchName(x->dpy, win, &legacy);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (ok && !occurred && legacy != NULL) {
        char *clean = sd_utf8_sanitize_copy(legacy, strlen(legacy));
        XFree(legacy);
        return clean;
    }
    if (legacy != NULL) {
        XFree(legacy);
    }
    return sd_strdup("");
}

static char *fetch_class(sd_x11_t *x, Window win)
{
    XClassHint hint;
    memset(&hint, 0, sizeof(hint));
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Status ok = XGetClassHint(x->dpy, win, &hint);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    char *result = NULL;
    if (ok && !occurred) {
        const char *source = hint.res_class != NULL ? hint.res_class : hint.res_name;
        if (source != NULL) {
            result = sd_utf8_sanitize_copy(source, strlen(source));
        }
    }
    if (hint.res_name != NULL) {
        XFree(hint.res_name);
    }
    if (hint.res_class != NULL) {
        XFree(hint.res_class);
    }
    return result != NULL ? result : sd_strdup("");
}

static int fill_window_info(sd_context_t *ctx, Window win, sd_window_info_t *info,
                            sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    memset(info, 0, sizeof(*info));

    XWindowAttributes attrs;
    if (get_attrs(ctx, win, &attrs, err) != SD_OK) {
        return SD_ERR;
    }

    info->id = (unsigned long)win;
    info->title = fetch_title(x, win);
    info->class_name = fetch_class(x, win);

    int root_x = attrs.x;
    int root_y = attrs.y;
    (void)translate_coords(x, win, &root_x, &root_y);
    info->x = root_x;
    info->y = root_y;
    info->width = attrs.width;
    info->height = attrs.height;

    Atom *states = NULL;
    size_t state_count = 0;
    (void)get_wm_states(x, win, &states, &state_count);
    info->minimized = state_has(states, state_count, x->atoms.net_wm_state_hidden);
    info->maximized = state_has(states, state_count, x->atoms.net_wm_state_maximized_vert) &&
                      state_has(states, state_count, x->atoms.net_wm_state_maximized_horz);
    info->fullscreen = state_has(states, state_count, x->atoms.net_wm_state_fullscreen);
    free(states);
    return SD_OK;
}

/* ------------------------------------------------------------------------- */
/* EWMH helpers                                                              */
/* ------------------------------------------------------------------------- */

static bool ewmh_has_wm(sd_x11_t *x)
{
    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned char *data = NULL;
    if (!get_property(x, x->root, x->atoms.net_supporting_wm_check, XA_WINDOW, 1, &actual_type,
                      &actual_format, &nitems, &data)) {
        return false;
    }
    if (actual_type != XA_WINDOW || actual_format != 32 || nitems == 0 || data == NULL) {
        if (data != NULL) {
            XFree(data);
        }
        return false;
    }
    Window wm_window = (Window)((unsigned long *)data)[0];
    XFree(data);
    if (wm_window == None) {
        return false;
    }
    XWindowAttributes attrs;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Status ok = XGetWindowAttributes(x->dpy, wm_window, &attrs);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    return ok && !occurred;
}

static bool ewmh_supported(sd_x11_t *x, Atom atom)
{
    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned char *data = NULL;
    if (!get_property(x, x->root, x->atoms.net_supported, XA_ATOM, 4096, &actual_type,
                      &actual_format, &nitems, &data)) {
        return false;
    }
    bool found = false;
    if (actual_type == XA_ATOM && actual_format == 32 && data != NULL) {
        const unsigned long *values = (const unsigned long *)data;
        for (unsigned long i = 0; i < nitems; i++) {
            if ((Atom)values[i] == atom) {
                found = true;
                break;
            }
        }
    }
    if (data != NULL) {
        XFree(data);
    }
    return found;
}

/*
 * Send an EWMH client message to the root window. In EWMH messages the
 * event's window field identifies the affected client window.
 */
static bool send_ewmh_message(sd_x11_t *x, Window target, Atom message_type, long d0, long d1,
                              long d2, long d3, long d4)
{
    XEvent event;
    memset(&event, 0, sizeof(event));
    event.xclient.type = ClientMessage;
    event.xclient.window = target;
    event.xclient.message_type = message_type;
    event.xclient.format = 32;
    event.xclient.data.l[0] = d0;
    event.xclient.data.l[1] = d1;
    event.xclient.data.l[2] = d2;
    event.xclient.data.l[3] = d3;
    event.xclient.data.l[4] = d4;

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Status ok = XSendEvent(x->dpy, x->root, False,
                           SubstructureRedirectMask | SubstructureNotifyMask, &event);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    return ok && !occurred;
}

static Window get_active_window_property(sd_x11_t *x)
{
    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned char *data = NULL;
    if (!get_property(x, x->root, x->atoms.net_active_window, XA_WINDOW, 1, &actual_type,
                      &actual_format, &nitems, &data)) {
        return None;
    }
    Window active = None;
    if (actual_type == XA_WINDOW && actual_format == 32 && nitems > 0 && data != NULL) {
        active = (Window)((unsigned long *)data)[0];
    }
    if (data != NULL) {
        XFree(data);
    }
    return active;
}

static Window get_input_focus(sd_x11_t *x, bool *ok_out)
{
    Window focus = None;
    int revert = 0;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    XGetInputFocus(x->dpy, &focus, &revert);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (ok_out != NULL) {
        *ok_out = occurred == 0;
    }
    return focus;
}

/* ------------------------------------------------------------------------- */
/* Geometry and state observation                                            */
/* ------------------------------------------------------------------------- */

static bool geometry_now(sd_x11_t *x, Window win, sd_geom_t *geom, bool *gone)
{
    if (gone != NULL) {
        *gone = false;
    }
    XWindowAttributes attrs;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Status ok = XGetWindowAttributes(x->dpy, win, &attrs);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (!ok || occurred) {
        if (gone != NULL && occurred &&
            (trap.error_code == BadWindow || trap.error_code == BadDrawable)) {
            *gone = true;
        }
        return false;
    }
    int root_x = attrs.x;
    int root_y = attrs.y;
    (void)translate_coords(x, win, &root_x, &root_y);
    geom->x = root_x;
    geom->y = root_y;
    geom->width = attrs.width;
    geom->height = attrs.height;
    return true;
}

/*
 * Wait until the requested geometry fields match.
 * Returns 1 on match, 0 on timeout (last geometry in out), -1 if window is gone.
 */
static int wait_geometry(sd_x11_t *x, Window win, unsigned int mask, int want_x, int want_y,
                         int want_width, int want_height, int timeout_ms, sd_geom_t *out)
{
    uint64_t deadline = sd_now_ms() + (uint64_t)timeout_ms;
    for (;;) {
        sd_geom_t geom;
        bool gone = false;
        if (geometry_now(x, win, &geom, &gone)) {
            if (out != NULL) {
                *out = geom;
            }
            bool match = true;
            if ((mask & SD_GEOM_X) != 0 && geom.x != want_x) {
                match = false;
            }
            if ((mask & SD_GEOM_Y) != 0 && geom.y != want_y) {
                match = false;
            }
            if ((mask & SD_GEOM_W) != 0 && geom.width != want_width) {
                match = false;
            }
            if ((mask & SD_GEOM_H) != 0 && geom.height != want_height) {
                match = false;
            }
            if (match) {
                return 1;
            }
        } else if (gone) {
            return -1;
        }
        if (sd_now_ms() >= deadline) {
            return 0;
        }
        sd_sleep_ms(15);
    }
}

static bool focus_now(sd_x11_t *x, Window win)
{
    if (get_active_window_property(x) == win) {
        return true;
    }
    bool ok = false;
    Window focus = get_input_focus(x, &ok);
    return ok && focus == win;
}

static bool wait_focus(sd_x11_t *x, Window win, int timeout_ms)
{
    uint64_t deadline = sd_now_ms() + (uint64_t)timeout_ms;
    for (;;) {
        if (focus_now(x, win)) {
            return true;
        }
        if (sd_now_ms() >= deadline) {
            return false;
        }
        sd_sleep_ms(15);
    }
}

/* ------------------------------------------------------------------------- */
/* Window list and information                                               */
/* ------------------------------------------------------------------------- */

int sd_x11_window_list(sd_context_t *ctx, sd_window_list_t *list, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    memset(list, 0, sizeof(*list));
    if (x == NULL || x->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }

    Window *ids = NULL;
    size_t id_count = 0;
    bool have_source = false;

    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned char *data = NULL;
    if (get_property(x, x->root, x->atoms.net_client_list, XA_WINDOW, 65536, &actual_type,
                     &actual_format, &nitems, &data) &&
        actual_type == XA_WINDOW && actual_format == 32) {
        have_source = true;
        if (nitems > SD_WINDOW_MAX_COUNT) {
            nitems = SD_WINDOW_MAX_COUNT;
        }
        if (nitems > 0 && data != NULL) {
            ids = sd_calloc((size_t)nitems, sizeof(Window));
            const unsigned long *values = (const unsigned long *)data;
            for (unsigned long i = 0; i < nitems; i++) {
                ids[i] = (Window)values[i];
            }
            id_count = (size_t)nitems;
        }
    }
    if (data != NULL) {
        XFree(data);
        data = NULL;
    }

    if (!have_source) {
        Window root_return = None;
        Window parent_return = None;
        Window *children = NULL;
        unsigned int child_count = 0;
        sd_xtrap_t trap;
        sd_x11_trap_begin(&trap);
        Status ok = XQueryTree(x->dpy, x->root, &root_return, &parent_return, &children,
                               &child_count);
        int occurred = sd_x11_trap_end(x->dpy, &trap);
        if (!ok || occurred) {
            if (children != NULL) {
                XFree(children);
            }
            sd_x11_error_from_trap(err, &trap, SD_ECODE_WINDOW_OPERATION_FAILED, "XQueryTree");
            return SD_ERR;
        }
        if (child_count > 0 && children != NULL) {
            ids = sd_calloc(child_count < SD_WINDOW_MAX_COUNT ? child_count : SD_WINDOW_MAX_COUNT,
                            sizeof(Window));
            /* XQueryTree returns children bottom-to-top; report topmost first. */
            for (unsigned int i = child_count; i > 0 && id_count < SD_WINDOW_MAX_COUNT; i--) {
                Window child = children[i - 1];
                XWindowAttributes attrs;
                sd_xtrap_t attr_trap;
                sd_x11_trap_begin(&attr_trap);
                Status got = XGetWindowAttributes(x->dpy, child, &attrs);
                int attr_error = sd_x11_trap_end(x->dpy, &attr_trap);
                if (!got || attr_error) {
                    continue;
                }
                if (attrs.class != InputOutput || attrs.override_redirect || !attrs.map_state) {
                    continue;
                }
                if (attrs.width <= 0 || attrs.height <= 0 || child == x->root) {
                    continue;
                }
                ids[id_count++] = child;
            }
        }
        if (children != NULL) {
            XFree(children);
        }
    }

    if (id_count == 0) {
        free(ids);
        return SD_OK;
    }

    list->items = sd_calloc(id_count, sizeof(*list->items));
    size_t kept = 0;
    for (size_t i = 0; i < id_count; i++) {
        if (ids[i] == None) {
            continue;
        }
        sd_window_info_t info;
        sd_error_t local;
        sd_error_clear(&local);
        if (fill_window_info(ctx, ids[i], &info, &local) == SD_OK) {
            list->items[kept++] = info;
        } else {
            sd_window_info_free(&info);
        }
    }
    free(ids);
    list->count = kept;
    return SD_OK;
}

int sd_x11_window_get(sd_context_t *ctx, unsigned long id, sd_window_info_t *info,
                      sd_error_t *err)
{
    return fill_window_info(ctx, (Window)id, info, err);
}

int sd_x11_window_active(sd_context_t *ctx, sd_window_info_t *info, bool *has_window,
                         sd_error_t *err)
{
    (void)err;
    sd_x11_t *x = sd_x11_platform(ctx);
    memset(info, 0, sizeof(*info));
    *has_window = false;

    Window active = get_active_window_property(x);
    if (active != None) {
        sd_error_t local;
        sd_error_clear(&local);
        if (fill_window_info(ctx, active, info, &local) == SD_OK) {
            *has_window = true;
            return SD_OK;
        }
        sd_window_info_free(info);
    }

    bool ok = false;
    Window focus = get_input_focus(x, &ok);
    if (!ok || focus == None || focus == PointerRoot || focus == x->root) {
        return SD_OK;
    }

    Window current = focus;
    for (int depth = 0; depth < 64; depth++) {
        Window root_return = None;
        Window parent_return = None;
        Window *children = NULL;
        unsigned int child_count = 0;
        sd_xtrap_t trap;
        sd_x11_trap_begin(&trap);
        Status got = XQueryTree(x->dpy, current, &root_return, &parent_return, &children,
                                &child_count);
        int occurred = sd_x11_trap_end(x->dpy, &trap);
        if (children != NULL) {
            XFree(children);
        }
        if (!got || occurred || parent_return == None || parent_return == x->root) {
            break;
        }
        current = parent_return;
    }
    if (current == x->root) {
        return SD_OK;
    }
    sd_error_t local;
    sd_error_clear(&local);
    if (fill_window_info(ctx, current, info, &local) == SD_OK) {
        *has_window = true;
    } else {
        sd_window_info_free(info);
    }
    return SD_OK;
}

/* ------------------------------------------------------------------------- */
/* Window operations                                                         */
/* ------------------------------------------------------------------------- */

int sd_x11_window_focus(sd_context_t *ctx, unsigned long id, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    Window win = (Window)id;
    XWindowAttributes attrs;
    if (get_attrs(ctx, win, &attrs, err) != SD_OK) {
        return SD_ERR;
    }

    if (ewmh_has_wm(x) && ewmh_supported(x, x->atoms.net_active_window)) {
        if (!send_ewmh_message(x, win, x->atoms.net_active_window, 2, (long)CurrentTime, 0, 0, 0)) {
            sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                         "Failed to send the _NET_ACTIVE_WINDOW request to the window manager.");
            return SD_ERR;
        }
        if (wait_focus(x, win, 800)) {
            return SD_OK;
        }
        sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                     "The window manager did not activate window 0x%lx.", id);
        return SD_ERR;
    }

    if (attrs.map_state != IsViewable) {
        sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                     "Window 0x%lx is not viewable and no EWMH window manager is available to "
                     "activate it.", id);
        return SD_ERR;
    }
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    (void)XRaiseWindow(x->dpy, win);
    (void)XSetInputFocus(x->dpy, win, RevertToParent, CurrentTime);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_WINDOW_OPERATION_FAILED, "XSetInputFocus");
        return SD_ERR;
    }
    bool ok = false;
    Window focus = get_input_focus(x, &ok);
    if (!ok || focus != win) {
        sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                     "The X server did not give input focus to window 0x%lx.", id);
        return SD_ERR;
    }
    return SD_OK;
}

int sd_x11_window_move(sd_context_t *ctx, unsigned long id, int x_pos, int y_pos,
                       sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    Window win = (Window)id;
    XWindowAttributes attrs;
    if (get_attrs(ctx, win, &attrs, err) != SD_OK) {
        return SD_ERR;
    }

    bool use_ewmh = ewmh_has_wm(x) && ewmh_supported(x, x->atoms.net_moveresize_window);
    if (use_ewmh) {
        long flags = 0x03; /* X and Y specified */
        long gravity = StaticGravity;
        long data0 = gravity | (flags << 8) | (2L << 12);
        if (send_ewmh_message(x, win, x->atoms.net_moveresize_window, data0, x_pos, y_pos, 0, 0)) {
            sd_geom_t geom;
            int waited = wait_geometry(x, win, SD_GEOM_X | SD_GEOM_Y, x_pos, y_pos, 0, 0, 600,
                                       &geom);
            if (waited == 1) {
                return SD_OK;
            }
            if (waited < 0) {
                sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
                return SD_ERR;
            }
        }
    }

    /* Direct request (no EWMH) or fallback when the EWMH request had no effect. */
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    (void)XMoveWindow(x->dpy, win, x_pos, y_pos);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (occurred) {
        if (trap.error_code == BadWindow) {
            sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
        } else {
            sd_x11_error_from_trap(err, &trap, SD_ECODE_WINDOW_OPERATION_FAILED, "XMoveWindow");
        }
        return SD_ERR;
    }

    sd_geom_t geom;
    int waited = wait_geometry(x, win, SD_GEOM_X | SD_GEOM_Y, x_pos, y_pos, 0, 0, 600, &geom);
    if (waited == 1) {
        return SD_OK;
    }
    if (waited < 0) {
        sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
        return SD_ERR;
    }
    sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                 "Window 0x%lx did not move to (%d,%d); its client area is at (%d,%d).", id,
                 x_pos, y_pos, geom.x, geom.y);
    return SD_ERR;
}

int sd_x11_window_resize(sd_context_t *ctx, unsigned long id, int width, int height,
                         sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    Window win = (Window)id;
    XWindowAttributes attrs;
    if (get_attrs(ctx, win, &attrs, err) != SD_OK) {
        return SD_ERR;
    }

    bool use_ewmh = ewmh_has_wm(x) && ewmh_supported(x, x->atoms.net_moveresize_window);
    if (use_ewmh) {
        long flags = 0x0C; /* width and height specified */
        long data0 = (long)StaticGravity | (flags << 8) | (2L << 12);
        if (send_ewmh_message(x, win, x->atoms.net_moveresize_window, data0, 0, 0, width, height)) {
            sd_geom_t geom;
            int waited = wait_geometry(x, win, SD_GEOM_W | SD_GEOM_H, 0, 0, width, height, 600,
                                       &geom);
            if (waited == 1) {
                return SD_OK;
            }
            if (waited < 0) {
                sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
                return SD_ERR;
            }
        }
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    (void)XResizeWindow(x->dpy, win, (unsigned int)width, (unsigned int)height);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (occurred) {
        if (trap.error_code == BadWindow) {
            sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
        } else {
            sd_x11_error_from_trap(err, &trap, SD_ECODE_WINDOW_OPERATION_FAILED, "XResizeWindow");
        }
        return SD_ERR;
    }

    sd_geom_t geom;
    int waited = wait_geometry(x, win, SD_GEOM_W | SD_GEOM_H, 0, 0, width, height, 600, &geom);
    if (waited == 1) {
        return SD_OK;
    }
    if (waited < 0) {
        sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
        return SD_ERR;
    }
    sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                 "Window 0x%lx did not resize to %dx%d; its client area is %dx%d.", id, width,
                 height, geom.width, geom.height);
    return SD_ERR;
}

static bool window_is_minimized(sd_x11_t *x, Window win, bool *gone)
{
    if (gone != NULL) {
        *gone = false;
    }
    XWindowAttributes attrs;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Status ok = XGetWindowAttributes(x->dpy, win, &attrs);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (!ok || occurred) {
        if (gone != NULL && occurred &&
            (trap.error_code == BadWindow || trap.error_code == BadDrawable)) {
            *gone = true;
        }
        return false;
    }
    Atom *states = NULL;
    size_t count = 0;
    (void)get_wm_states(x, win, &states, &count);
    bool hidden = state_has(states, count, x->atoms.net_wm_state_hidden);
    free(states);
    return hidden || attrs.map_state != IsViewable;
}

int sd_x11_window_minimize(sd_context_t *ctx, unsigned long id, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    Window win = (Window)id;
    XWindowAttributes attrs;
    if (get_attrs(ctx, win, &attrs, err) != SD_OK) {
        return SD_ERR;
    }
    bool gone = false;
    if (window_is_minimized(x, win, &gone)) {
        return SD_OK;
    }
    if (!ewmh_has_wm(x)) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Minimize needs an EWMH-compatible window manager; none was detected.");
        return SD_ERR;
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Status ok = XIconifyWindow(x->dpy, win, x->screen);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (!ok || occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_WINDOW_OPERATION_FAILED, "XIconifyWindow");
        return SD_ERR;
    }

    uint64_t deadline = sd_now_ms() + 800u;
    for (;;) {
        bool is_gone = false;
        if (window_is_minimized(x, win, &is_gone)) {
            return SD_OK;
        }
        if (is_gone) {
            sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
            return SD_ERR;
        }
        if (sd_now_ms() >= deadline) {
            break;
        }
        sd_sleep_ms(15);
    }
    sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                 "The window manager did not minimize window 0x%lx.", id);
    return SD_ERR;
}

static bool window_is_maximized(sd_x11_t *x, Window win, bool *gone)
{
    if (gone != NULL) {
        *gone = false;
    }
    XWindowAttributes attrs;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Status ok = XGetWindowAttributes(x->dpy, win, &attrs);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (!ok || occurred) {
        if (gone != NULL && occurred &&
            (trap.error_code == BadWindow || trap.error_code == BadDrawable)) {
            *gone = true;
        }
        return false;
    }
    Atom *states = NULL;
    size_t count = 0;
    (void)get_wm_states(x, win, &states, &count);
    bool maximized = state_has(states, count, x->atoms.net_wm_state_maximized_vert) &&
                     state_has(states, count, x->atoms.net_wm_state_maximized_horz);
    free(states);
    return maximized;
}

int sd_x11_window_maximize(sd_context_t *ctx, unsigned long id, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    Window win = (Window)id;
    XWindowAttributes attrs;
    if (get_attrs(ctx, win, &attrs, err) != SD_OK) {
        return SD_ERR;
    }
    bool gone = false;
    if (window_is_maximized(x, win, &gone)) {
        return SD_OK;
    }
    if (!ewmh_has_wm(x) || !ewmh_supported(x, x->atoms.net_wm_state)) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Maximize needs an EWMH-compatible window manager; none was detected.");
        return SD_ERR;
    }

    if (!send_ewmh_message(x, win, x->atoms.net_wm_state, 1,
                           (long)x->atoms.net_wm_state_maximized_vert,
                           (long)x->atoms.net_wm_state_maximized_horz, 2, 0)) {
        sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                     "Failed to send the _NET_WM_STATE maximize request.");
        return SD_ERR;
    }

    bool maximized = false;
    uint64_t deadline = sd_now_ms() + 900u;
    for (;;) {
        bool is_gone = false;
        if (window_is_maximized(x, win, &is_gone)) {
            maximized = true;
            break;
        }
        if (is_gone) {
            sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
            return SD_ERR;
        }
        if (sd_now_ms() >= deadline) {
            break;
        }
        sd_sleep_ms(15);
    }
    if (!maximized) {
        sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                     "The window manager did not maximize window 0x%lx.", id);
        return SD_ERR;
    }
    /*
     * The window manager often sets the maximized state before it finishes the
     * resize. Wait for the size to settle so callers see the maximized geometry.
     */
    uint64_t geom_deadline = sd_now_ms() + 300u;
    for (;;) {
        XWindowAttributes now;
        sd_xtrap_t geom_trap;
        sd_x11_trap_begin(&geom_trap);
        Status ok = XGetWindowAttributes(x->dpy, win, &now);
        (void)sd_x11_trap_end(x->dpy, &geom_trap);
        if (ok && (now.width != attrs.width || now.height != attrs.height)) {
            return SD_OK;
        }
        if (sd_now_ms() >= geom_deadline) {
            return SD_OK;
        }
        sd_sleep_ms(10);
    }
}

int sd_x11_window_close(sd_context_t *ctx, unsigned long id, bool *closed, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    Window win = (Window)id;
    XWindowAttributes attrs;
    if (get_attrs(ctx, win, &attrs, err) != SD_OK) {
        return SD_ERR;
    }
    if (closed != NULL) {
        *closed = false;
    }

    bool supports_delete = false;
    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned char *data = NULL;
    if (get_property(x, win, x->atoms.wm_protocols, XA_ATOM, 1024, &actual_type, &actual_format,
                     &nitems, &data) &&
        actual_type == XA_ATOM && actual_format == 32 && data != NULL) {
        const unsigned long *values = (const unsigned long *)data;
        for (unsigned long i = 0; i < nitems; i++) {
            if ((Atom)values[i] == x->atoms.wm_delete_window) {
                supports_delete = true;
                break;
            }
        }
    }
    if (data != NULL) {
        XFree(data);
    }

    bool delivered = false;
    if (supports_delete) {
        XEvent event;
        memset(&event, 0, sizeof(event));
        event.xclient.type = ClientMessage;
        event.xclient.window = win;
        event.xclient.message_type = x->atoms.wm_protocols;
        event.xclient.format = 32;
        event.xclient.data.l[0] = (long)x->atoms.wm_delete_window;
        event.xclient.data.l[1] = (long)CurrentTime;

        sd_xtrap_t trap;
        sd_x11_trap_begin(&trap);
        Status ok = XSendEvent(x->dpy, win, False, NoEventMask, &event);
        int occurred = sd_x11_trap_end(x->dpy, &trap);
        if (!ok || occurred) {
            sd_x11_error_from_trap(err, &trap, SD_ECODE_WINDOW_OPERATION_FAILED,
                                   "XSendEvent (WM_DELETE_WINDOW)");
            return SD_ERR;
        }
        delivered = true;
    } else if (ewmh_has_wm(x) && ewmh_supported(x, x->atoms.net_close_window)) {
        if (!send_ewmh_message(x, win, x->atoms.net_close_window, (long)CurrentTime, 2, 0, 0, 0)) {
            sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                         "Failed to send the _NET_CLOSE_WINDOW request.");
            return SD_ERR;
        }
        delivered = true;
    }

    if (!delivered) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Window 0x%lx does not support WM_DELETE_WINDOW and no EWMH window manager "
                     "is available to close it.", id);
        return SD_ERR;
    }

    /* Observe whether the window disappears. A still-open window may be showing a prompt. */
    uint64_t deadline = sd_now_ms() + 700u;
    for (;;) {
        sd_error_t local;
        sd_error_clear(&local);
        XWindowAttributes now_attrs;
        if (get_attrs(ctx, win, &now_attrs, &local) != SD_OK) {
            if (strcmp(local.code, SD_ECODE_WINDOW_NOT_FOUND) == 0) {
                if (closed != NULL) {
                    *closed = true;
                }
                return SD_OK;
            }
            sd_error_copy(err, &local);
            return SD_ERR;
        }
        if (sd_now_ms() >= deadline) {
            return SD_OK;
        }
        sd_sleep_ms(15);
    }
}

/* ------------------------------------------------------------------------- */
/* Restore, fullscreen and workspaces                                        */
/* ------------------------------------------------------------------------- */

static bool get_cardinal_property(sd_x11_t *x, Window win, Atom atom, long *out)
{
    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned char *data = NULL;
    if (!get_property(x, win, atom, XA_CARDINAL, 1, &actual_type, &actual_format, &nitems,
                      &data)) {
        return false;
    }
    bool ok = actual_type == XA_CARDINAL && actual_format == 32 && nitems >= 1 && data != NULL;
    if (ok && out != NULL) {
        *out = (long)((unsigned long *)data)[0];
    }
    if (data != NULL) {
        XFree(data);
    }
    return ok;
}

static bool window_has_state(sd_x11_t *x, Window win, Atom state, bool *gone)
{
    if (gone != NULL) {
        *gone = false;
    }
    XWindowAttributes attrs;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Status ok = XGetWindowAttributes(x->dpy, win, &attrs);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (!ok || occurred) {
        if (gone != NULL && occurred &&
            (trap.error_code == BadWindow || trap.error_code == BadDrawable)) {
            *gone = true;
        }
        return false;
    }
    Atom *states = NULL;
    size_t count = 0;
    (void)get_wm_states(x, win, &states, &count);
    bool has = state_has(states, count, state);
    free(states);
    return has;
}

int sd_x11_window_restore(sd_context_t *ctx, unsigned long id, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    Window win = (Window)id;
    XWindowAttributes attrs;
    if (get_attrs(ctx, win, &attrs, err) != SD_OK) {
        return SD_ERR;
    }
    if (!ewmh_has_wm(x) || !ewmh_supported(x, x->atoms.net_wm_state)) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Restore needs an EWMH-compatible window manager; none was detected.");
        return SD_ERR;
    }

    bool gone = false;
    bool maximized = window_is_maximized(x, win, &gone);
    if (gone) {
        sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
        return SD_ERR;
    }
    bool fullscreen = window_has_state(x, win, x->atoms.net_wm_state_fullscreen, &gone);
    if (gone) {
        sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
        return SD_ERR;
    }
    bool minimized = window_is_minimized(x, win, &gone);
    if (gone) {
        sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
        return SD_ERR;
    }
    if (!maximized && !fullscreen && !minimized) {
        return SD_OK;
    }

    if (maximized || fullscreen) {
        if (!send_ewmh_message(x, win, x->atoms.net_wm_state, 0,
                               (long)x->atoms.net_wm_state_maximized_vert,
                               (long)x->atoms.net_wm_state_maximized_horz, 2, 0)) {
            sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                         "Failed to send the _NET_WM_STATE restore request.");
            return SD_ERR;
        }
        if (fullscreen &&
            !send_ewmh_message(x, win, x->atoms.net_wm_state, 0,
                               (long)x->atoms.net_wm_state_fullscreen, 0, 2, 0)) {
            sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                         "Failed to send the _NET_WM_STATE fullscreen restore request.");
            return SD_ERR;
        }
    }
    if (minimized) {
        if (ewmh_supported(x, x->atoms.net_active_window)) {
            (void)send_ewmh_message(x, win, x->atoms.net_active_window, 2, (long)CurrentTime, 0,
                                    0, 0);
        } else {
            sd_xtrap_t trap;
            sd_x11_trap_begin(&trap);
            XMapRaised(x->dpy, win);
            (void)sd_x11_trap_end(x->dpy, &trap);
        }
    }

    uint64_t deadline = sd_now_ms() + 900u;
    for (;;) {
        bool is_gone = false;
        bool still_max = window_is_maximized(x, win, &is_gone);
        if (is_gone) {
            sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
            return SD_ERR;
        }
        bool still_full =
            window_has_state(x, win, x->atoms.net_wm_state_fullscreen, &is_gone);
        if (is_gone) {
            sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
            return SD_ERR;
        }
        bool still_min = window_is_minimized(x, win, &is_gone);
        if (is_gone) {
            sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
            return SD_ERR;
        }
        if (!still_max && !still_full && !still_min) {
            return SD_OK;
        }
        if (sd_now_ms() >= deadline) {
            break;
        }
        sd_sleep_ms(15);
    }
    sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                 "The window manager did not restore window 0x%lx.", id);
    return SD_ERR;
}

int sd_x11_window_fullscreen(sd_context_t *ctx, unsigned long id, bool fullscreen,
                             sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    Window win = (Window)id;
    XWindowAttributes attrs;
    if (get_attrs(ctx, win, &attrs, err) != SD_OK) {
        return SD_ERR;
    }
    if (!ewmh_has_wm(x) || !ewmh_supported(x, x->atoms.net_wm_state)) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Fullscreen needs an EWMH-compatible window manager; none was detected.");
        return SD_ERR;
    }
    bool gone = false;
    bool current = window_has_state(x, win, x->atoms.net_wm_state_fullscreen, &gone);
    if (gone) {
        sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
        return SD_ERR;
    }
    if (current == fullscreen) {
        return SD_OK;
    }
    if (!send_ewmh_message(x, win, x->atoms.net_wm_state, fullscreen ? 1 : 0,
                           (long)x->atoms.net_wm_state_fullscreen, 0, 2, 0)) {
        sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                     "Failed to send the _NET_WM_STATE fullscreen request.");
        return SD_ERR;
    }
    uint64_t deadline = sd_now_ms() + 900u;
    for (;;) {
        bool is_gone = false;
        bool now = window_has_state(x, win, x->atoms.net_wm_state_fullscreen, &is_gone);
        if (is_gone) {
            sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx no longer exists.", id);
            return SD_ERR;
        }
        if (now == fullscreen) {
            return SD_OK;
        }
        if (sd_now_ms() >= deadline) {
            break;
        }
        sd_sleep_ms(15);
    }
    sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                 "The window manager did not change the fullscreen state of window 0x%lx.", id);
    return SD_ERR;
}

int sd_x11_workspace_list(sd_context_t *ctx, sd_workspace_list_t *list, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (list == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No workspace list was provided.");
        return SD_ERR;
    }
    memset(list, 0, sizeof(*list));
    if (!ewmh_has_wm(x)) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Workspaces need an EWMH-compatible window manager; none was detected.");
        return SD_ERR;
    }
    long count = 1;
    long current = 0;
    if (!get_cardinal_property(x, x->root, x->atoms.net_number_of_desktops, &count) ||
        count < 1) {
        count = 1;
    }
    if (count > 64) {
        count = 64;
    }
    if (!get_cardinal_property(x, x->root, x->atoms.net_current_desktop, &current)) {
        current = 0;
    }
    if (current < 0) {
        current = 0;
    }
    if (current >= count) {
        current = count - 1;
    }

    char **names = sd_calloc((size_t)count, sizeof(char *));
    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned char *data = NULL;
    if (get_property(x, x->root, x->atoms.net_desktop_names, AnyPropertyType, 65536,
                     &actual_type, &actual_format, &nitems, &data) &&
        actual_format == 8 && data != NULL && nitems > 0) {
        size_t pos = 0;
        long index = 0;
        while (pos < nitems && index < count) {
            size_t start = pos;
            while (pos < nitems && data[pos] != '\0') {
                pos++;
            }
            size_t length = pos - start;
            if (pos < nitems) {
                pos++;
            }
            names[index++] = sd_utf8_sanitize_copy((const char *)data + start, length);
        }
    }
    if (data != NULL) {
        XFree(data);
    }

    list->items = sd_calloc((size_t)count, sizeof(*list->items));
    list->count = (size_t)count;
    list->current = (int)current;
    for (long i = 0; i < count; i++) {
        list->items[i].index = (int)i;
        list->items[i].current = i == current;
        if (names[i] != NULL && names[i][0] != '\0') {
            list->items[i].name = names[i];
        } else {
            free(names[i]);
            char fallback[64];
            (void)snprintf(fallback, sizeof(fallback), "Workspace %ld", i + 1);
            list->items[i].name = sd_strdup(fallback);
        }
    }
    free(names);
    return SD_OK;
}

int sd_x11_workspace_switch(sd_context_t *ctx, int index, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (!ewmh_has_wm(x)) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Workspaces need an EWMH-compatible window manager; none was detected.");
        return SD_ERR;
    }
    long count = 1;
    long current = 0;
    if (!get_cardinal_property(x, x->root, x->atoms.net_number_of_desktops, &count) ||
        count < 1) {
        count = 1;
    }
    if (index < 0 || index >= count) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Workspace index must be between 0 and %ld.", count - 1);
        return SD_ERR;
    }
    if (!get_cardinal_property(x, x->root, x->atoms.net_current_desktop, &current)) {
        current = 0;
    }
    if (current == index) {
        return SD_OK;
    }
    if (!send_ewmh_message(x, x->root, x->atoms.net_current_desktop, index,
                           (long)CurrentTime, 0, 0, 0)) {
        sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                     "Failed to send the _NET_CURRENT_DESKTOP request.");
        return SD_ERR;
    }
    uint64_t deadline = sd_now_ms() + 900u;
    for (;;) {
        long now = current;
        if (get_cardinal_property(x, x->root, x->atoms.net_current_desktop, &now) &&
            now == index) {
            return SD_OK;
        }
        if (sd_now_ms() >= deadline) {
            break;
        }
        sd_sleep_ms(15);
    }
    sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                 "The window manager did not switch to workspace %d.", index);
    return SD_ERR;
}

int sd_x11_window_move_to_workspace(sd_context_t *ctx, unsigned long id, int index,
                                    sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    Window win = (Window)id;
    XWindowAttributes attrs;
    if (get_attrs(ctx, win, &attrs, err) != SD_OK) {
        return SD_ERR;
    }
    if (!ewmh_has_wm(x)) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Workspaces need an EWMH-compatible window manager; none was detected.");
        return SD_ERR;
    }
    long count = 1;
    if (!get_cardinal_property(x, x->root, x->atoms.net_number_of_desktops, &count) ||
        count < 1) {
        count = 1;
    }
    if (index < 0 || index >= count) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Workspace index must be between 0 and %ld.", count - 1);
        return SD_ERR;
    }
    if (!send_ewmh_message(x, win, x->atoms.net_wm_desktop, index, 2, 0, 0, 0)) {
        sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                     "Failed to send the _NET_WM_DESKTOP request.");
        return SD_ERR;
    }
    uint64_t deadline = sd_now_ms() + 900u;
    for (;;) {
        long now = -1;
        if (get_cardinal_property(x, win, x->atoms.net_wm_desktop, &now) && now == index) {
            return SD_OK;
        }
        if (sd_now_ms() >= deadline) {
            break;
        }
        sd_sleep_ms(15);
    }
    sd_error_set(err, SD_ECODE_WINDOW_OPERATION_FAILED,
                 "The window manager did not move window 0x%lx to workspace %d.", id, index);
    return SD_ERR;
}
