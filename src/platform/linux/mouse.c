#include "x11_internal.h"

#include <string.h>

int sd_x11_cursor_get(sd_context_t *ctx, int *x, int *y, int *screen, sd_error_t *err)
{
    sd_x11_t *x11 = sd_x11_platform(ctx);
    if (x11 == NULL || x11->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }

    Window root_return = None;
    Window child_return = None;
    int root_x = 0;
    int root_y = 0;
    int win_x = 0;
    int win_y = 0;
    unsigned int mask = 0;

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Bool ok = XQueryPointer(x11->dpy, x11->root, &root_return, &child_return, &root_x, &root_y,
                            &win_x, &win_y, &mask);
    int occurred = sd_x11_trap_end(x11->dpy, &trap);
    if (!ok || occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "XQueryPointer");
        return SD_ERR;
    }
    if (x != NULL) {
        *x = root_x;
    }
    if (y != NULL) {
        *y = root_y;
    }
    if (screen != NULL) {
        *screen = x11->screen;
    }
    return SD_OK;
}

int sd_x11_cursor_move_abs(sd_context_t *ctx, int x, int y, sd_error_t *err)
{
    sd_x11_t *x11 = sd_x11_platform(ctx);
    if (x11 == NULL || !x11->has_xtest) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "XTest input injection is not available on this X server.");
        return SD_ERR;
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Bool ok = XTestFakeMotionEvent(x11->dpy, x11->screen, x, y, CurrentTime);
    int occurred = sd_x11_trap_end(x11->dpy, &trap);
    if (!ok || occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "XTestFakeMotionEvent");
        return SD_ERR;
    }
    return SD_OK;
}

int sd_x11_cursor_move_rel(sd_context_t *ctx, int dx, int dy, sd_error_t *err)
{
    sd_x11_t *x11 = sd_x11_platform(ctx);
    if (x11 == NULL || !x11->has_xtest) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "XTest input injection is not available on this X server.");
        return SD_ERR;
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Bool ok = XTestFakeRelativeMotionEvent(x11->dpy, dx, dy, CurrentTime);
    int occurred = sd_x11_trap_end(x11->dpy, &trap);
    if (!ok || occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED,
                               "XTestFakeRelativeMotionEvent");
        return SD_ERR;
    }
    return SD_OK;
}

int sd_x11_mouse_button(sd_context_t *ctx, int button, bool down, sd_error_t *err)
{
    sd_x11_t *x11 = sd_x11_platform(ctx);
    if (x11 == NULL || !x11->has_xtest) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "XTest input injection is not available on this X server.");
        return SD_ERR;
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Bool ok = XTestFakeButtonEvent(x11->dpy, (unsigned int)button, down ? True : False, CurrentTime);
    int occurred = sd_x11_trap_end(x11->dpy, &trap);
    if (!ok || occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "XTestFakeButtonEvent");
        return SD_ERR;
    }
    return SD_OK;
}

int sd_x11_mouse_scroll(sd_context_t *ctx, int direction, int amount, sd_error_t *err)
{
    sd_x11_t *x11 = sd_x11_platform(ctx);
    if (x11 == NULL || !x11->has_xtest) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "XTest input injection is not available on this X server.");
        return SD_ERR;
    }

    unsigned int button = 0;
    switch (direction) {
    case SD_SCROLL_UP:
        button = 4;
        break;
    case SD_SCROLL_DOWN:
        button = 5;
        break;
    case SD_SCROLL_LEFT:
        button = 6;
        break;
    case SD_SCROLL_RIGHT:
        button = 7;
        break;
    default:
        sd_error_set(err, SD_ECODE_INVALID_DIRECTION,
                     "Scroll direction must be up, down, left or right.");
        return SD_ERR;
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    bool failed = false;
    for (int i = 0; i < amount; i++) {
        if (!XTestFakeButtonEvent(x11->dpy, button, True, CurrentTime)) {
            failed = true;
            break;
        }
        if (!XTestFakeButtonEvent(x11->dpy, button, False, CurrentTime)) {
            (void)XTestFakeButtonEvent(x11->dpy, button, False, CurrentTime);
            failed = true;
            break;
        }
        if (i + 1 < amount) {
            sd_sleep_ms(5);
        }
    }
    int occurred = sd_x11_trap_end(x11->dpy, &trap);
    if (failed || occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "XTestFakeButtonEvent (scroll)");
        return SD_ERR;
    }
    return SD_OK;
}
