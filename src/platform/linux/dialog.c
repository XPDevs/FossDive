/*
 * FossDive -- on-screen Allow/Deny permission dialog for X11.
 *
 * A small modal card drawn with core Xlib. The user answers with the real
 * mouse (clicking Allow or Deny) or the keyboard (Y = allow, Esc/N = deny).
 * The agent is paused while this window is open. Keyboard focus returns to the
 * previous window when it closes.
 */
#include "x11_internal.h"

#include <poll.h>
#include <stdio.h>
#include <string.h>

#define SD_DLG_W 680
#define SD_DLG_H 320
#define SD_DLG_PAD 28
#define SD_DLG_BTN_W 200
#define SD_DLG_BTN_H 48
#define SD_DLG_BTN_Y 248
#define SD_DLG_BODY_Y 70
#define SD_DLG_LINE_STEP 19
#define SD_DLG_MAX_LINES 8
#define SD_DLG_LINE_CHARS 256

typedef struct sd_dlg_style {
    Display *dpy;
    Window win;
    GC gc;
    XFontStruct *title_font;
    XFontStruct *body_font;
    unsigned long bg;
    unsigned long card;
    unsigned long title_fg;
    unsigned long body_fg;
    unsigned long hint_fg;
    unsigned long allow_bg;
    unsigned long allow_fg;
    unsigned long deny_bg;
    unsigned long deny_fg;
    unsigned long border;
} sd_dlg_style_t;

static unsigned long dlg_color(Display *dpy, Colormap cmap, const char *spec, unsigned long fallback)
{
    XColor color;
    if (XParseColor(dpy, cmap, spec, &color)) {
        if (XAllocColor(dpy, cmap, &color)) {
            return color.pixel;
        }
    }
    return fallback;
}

static XFontStruct *dlg_load_font(Display *dpy, const char *const *names, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        XFontStruct *font = XLoadQueryFont(dpy, names[i]);
        if (font != NULL) {
            return font;
        }
    }
    return NULL;
}

/* Display columns for one UTF-8 code point (ASCII = 1, wide = 2). */
static int dlg_cp_columns(uint32_t cp)
{
    if (cp < 0x80) {
        return 1;
    }
    return 2;
}

/*
 * Wrap text into lines of at most max_cols display columns. Explicit newlines
 * start a new line. Extra text beyond max_lines is cut and marked with "...".
 */
static int dlg_wrap(const char *text, int max_cols, char lines[][SD_DLG_LINE_CHARS], int max_lines)
{
    if (max_cols < 4) {
        max_cols = 4;
    }
    int line_count = 0;
    size_t len = text != NULL ? strlen(text) : 0;
    size_t pos = 0;

    while (pos < len && line_count < max_lines) {
        size_t start = pos;
        size_t scan = pos;
        int cols = 0;
        size_t last_break = (size_t)-1;
        while (scan < len && text[scan] != '\n') {
            uint32_t cp = 0;
            size_t used = sd_utf8_decode(text + scan, len - scan, &cp);
            if (used == 0) {
                cp = '?';
                used = 1;
            }
            int w = dlg_cp_columns(cp);
            if (cols + w > max_cols) {
                break;
            }
            cols += w;
            scan += used;
            if (cp == ' ') {
                last_break = scan;
            }
        }
        size_t end = scan;
        if (end < len && text[end] != '\n') {
            /* Mid-word break: prefer the last space if there is one. */
            if (last_break != (size_t)-1 && last_break > start) {
                end = last_break;
            }
            /* Skip leading spaces on the next line. */
            while (end < len && text[end] == ' ') {
                end++;
            }
        } else if (end < len && text[end] == '\n') {
            end++;
        }
        size_t copy_len = end - start;
        while (copy_len > 0 && (text[start + copy_len - 1] == ' ' ||
                                text[start + copy_len - 1] == '\n')) {
            copy_len--;
        }
        if (copy_len >= SD_DLG_LINE_CHARS) {
            copy_len = SD_DLG_LINE_CHARS - 1;
        }
        memcpy(lines[line_count], text + start, copy_len);
        lines[line_count][copy_len] = '\0';
        line_count++;
        pos = end > start ? end : start + 1;
    }

    if (pos < len && line_count > 0) {
        char *last = lines[line_count - 1];
        size_t last_len = strlen(last);
        while (last_len > 3 && last_len >= SD_DLG_LINE_CHARS - 1) {
            last_len--;
        }
        if (last_len > 3) {
            memcpy(last + last_len - 3, "...", 3);
            last[last_len] = '\0';
        }
    }
    return line_count;
}

static void dlg_rect_text(sd_dlg_style_t *s, int x, int y, int w, int h, unsigned long bg,
                          unsigned long fg, const char *label)
{
    XSetForeground(s->dpy, s->gc, bg);
    XFillRectangle(s->dpy, s->win, s->gc, x, y, (unsigned int)w, (unsigned int)h);
    XSetForeground(s->dpy, s->gc, s->border);
    XDrawRectangle(s->dpy, s->win, s->gc, x, y, (unsigned int)w, (unsigned int)h);
    int text_w = XTextWidth(s->body_font, label, (int)strlen(label));
    int text_h = s->body_font->ascent + s->body_font->descent;
    XSetForeground(s->dpy, s->gc, fg);
    XDrawString(s->dpy, s->win, s->gc, x + (w - text_w) / 2, y + (h + text_h) / 2 - s->body_font->descent,
                label, (int)strlen(label));
}

static void dlg_draw(sd_dlg_style_t *s, const char *title, char lines[][SD_DLG_LINE_CHARS],
                     int line_count, bool allow_hover, bool deny_hover)
{
    Display *dpy = s->dpy;
    XSetForeground(dpy, s->gc, s->bg);
    XFillRectangle(dpy, s->win, s->gc, 0, 0, SD_DLG_W, SD_DLG_H);

    /* Header strip with the agent cursor color. */
    XSetForeground(dpy, s->gc, s->allow_fg);
    XFillRectangle(dpy, s->win, s->gc, 0, 0, SD_DLG_W, 6);

    XSetForeground(dpy, s->gc, s->title_fg);
    XSetFont(dpy, s->gc, s->title_font->fid);
    XDrawString(dpy, s->win, s->gc, SD_DLG_PAD, 44, title != NULL ? title : "FossDive permission request",
                (int)strlen(title != NULL ? title : "FossDive permission request"));

    XSetFont(dpy, s->gc, s->body_font->fid);
    XSetForeground(dpy, s->gc, s->body_fg);
    for (int i = 0; i < line_count; i++) {
        XDrawString(dpy, s->win, s->gc, SD_DLG_PAD, SD_DLG_BODY_Y + i * SD_DLG_LINE_STEP, lines[i],
                    (int)strlen(lines[i]));
    }

    XSetForeground(dpy, s->gc, s->hint_fg);
    const char *hint = "The agent is paused. Choose Allow or Deny.";
    const char *keys = "Keyboard: Y = allow, Esc or N = deny.";
    XDrawString(dpy, s->win, s->gc, SD_DLG_PAD, 218, hint, (int)strlen(hint));
    XDrawString(dpy, s->win, s->gc, SD_DLG_PAD, 236, keys, (int)strlen(keys));

    int deny_x = SD_DLG_PAD;
    int allow_x = SD_DLG_W - SD_DLG_PAD - SD_DLG_BTN_W;
    dlg_rect_text(s, deny_x, SD_DLG_BTN_Y, SD_DLG_BTN_W, SD_DLG_BTN_H,
                  deny_hover ? s->card : s->deny_bg, s->deny_fg, deny_hover ? "Deny (Esc)" : "Deny");
    dlg_rect_text(s, allow_x, SD_DLG_BTN_Y, SD_DLG_BTN_W, SD_DLG_BTN_H,
                  allow_hover ? s->title_fg : s->allow_bg, s->allow_fg, allow_hover ? "Allow (Y)" : "Allow");
    XFlush(dpy);
}

static bool dlg_point_in(int px, int py, int x, int y, int w, int h)
{
    return px >= x && px < x + w && py >= y && py < y + h;
}

int sd_x11_permission_prompt(sd_context_t *ctx, const char *title, const char *message,
                             bool *granted, bool *timed_out, sd_error_t *err)
{
    if (granted != NULL) {
        *granted = false;
    }
    if (timed_out != NULL) {
        *timed_out = false;
    }
    sd_x11_t *p = sd_x11_platform(ctx);
    if (p == NULL || p->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    Display *dpy = p->dpy;
    int screen = p->screen;
    Colormap cmap = DefaultColormap(dpy, screen);

    static const char *const title_fonts[] = {"10x20", "9x15bold", "9x15", "fixed"};
    static const char *const body_fonts[] = {"9x15", "9x15bold", "fixed"};
    XFontStruct *title_font = dlg_load_font(dpy, title_fonts, sizeof(title_fonts) / sizeof(title_fonts[0]));
    XFontStruct *body_font = dlg_load_font(dpy, body_fonts, sizeof(body_fonts) / sizeof(body_fonts[0]));
    if (title_font == NULL || body_font == NULL) {
        if (title_font != NULL) {
            XFreeFont(dpy, title_font);
        }
        if (body_font != NULL) {
            XFreeFont(dpy, body_font);
        }
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot load an X font for the permission dialog.");
        return SD_ERR;
    }

    int sw = DisplayWidth(dpy, screen);
    int sh = DisplayHeight(dpy, screen);
    int wx = (sw - SD_DLG_W) / 2;
    int wy = (sh - SD_DLG_H) / 2;
    if (wx < 0) {
        wx = 0;
    }
    if (wy < 0) {
        wy = 0;
    }

    unsigned long bg = dlg_color(dpy, cmap, "#17181C", BlackPixel(dpy, screen));
    unsigned long card = dlg_color(dpy, cmap, "#2A2D35", BlackPixel(dpy, screen));
    unsigned long title_fg = dlg_color(dpy, cmap, "#FFFFFF", WhitePixel(dpy, screen));
    unsigned long body_fg = dlg_color(dpy, cmap, "#D8DCE3", WhitePixel(dpy, screen));
    unsigned long hint_fg = dlg_color(dpy, cmap, "#8B93A1", WhitePixel(dpy, screen));
    unsigned long allow_bg = dlg_color(dpy, cmap, "#1F9D55", WhitePixel(dpy, screen));
    unsigned long allow_fg = dlg_color(dpy, cmap, "#00E5FF", WhitePixel(dpy, screen));
    unsigned long deny_bg = dlg_color(dpy, cmap, "#3A3F4B", WhitePixel(dpy, screen));
    unsigned long deny_fg = dlg_color(dpy, cmap, "#FFFFFF", WhitePixel(dpy, screen));
    unsigned long border = dlg_color(dpy, cmap, "#4A5060", WhitePixel(dpy, screen));

    Window prev_focus = None;
    int prev_revert = 0;
    XGetInputFocus(dpy, &prev_focus, &prev_revert);

    XSetWindowAttributes attrs;
    memset(&attrs, 0, sizeof(attrs));
    attrs.override_redirect = True;
    attrs.background_pixel = bg;
    attrs.border_pixel = border;
    attrs.event_mask = ExposureMask | ButtonPressMask | KeyPressMask | PointerMotionMask |
                       StructureNotifyMask;

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Window win = XCreateWindow(dpy, p->root, wx, wy, SD_DLG_W, SD_DLG_H, 2, CopyFromParent,
                               InputOutput, CopyFromParent,
                               CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &attrs);
    int occurred = sd_x11_trap_end(dpy, &trap);
    if (occurred || win == None) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INTERNAL_ERROR,
                               "XCreateWindow (permission dialog)");
        XFreeFont(dpy, title_font);
        XFreeFont(dpy, body_font);
        return SD_ERR;
    }

    sd_dlg_style_t style;
    memset(&style, 0, sizeof(style));
    style.dpy = dpy;
    style.win = win;
    style.gc = XCreateGC(dpy, win, 0, NULL);
    style.title_font = title_font;
    style.body_font = body_font;
    style.bg = bg;
    style.card = card;
    style.title_fg = title_fg;
    style.body_fg = body_fg;
    style.hint_fg = hint_fg;
    style.allow_bg = allow_bg;
    style.allow_fg = allow_fg;
    style.deny_bg = deny_bg;
    style.deny_fg = deny_fg;
    style.border = border;

    XStoreName(dpy, win, "FossDive permission request");
    Atom above = XInternAtom(dpy, "_NET_WM_STATE_ABOVE", False);
    if (above != None) {
        XChangeProperty(dpy, win, p->atoms.net_wm_state, XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)&above, 1);
    }

    /* Wrap the message so it fits the dialog body. */
    char lines[SD_DLG_MAX_LINES][SD_DLG_LINE_CHARS];
    char body[640];
    (void)snprintf(body, sizeof(body), "%s", message != NULL ? message : "");
    int char_w = body_font->max_bounds.width > 0 ? body_font->max_bounds.width : 9;
    int max_cols = (SD_DLG_W - 2 * SD_DLG_PAD) / char_w;
    int line_count = dlg_wrap(body, max_cols, lines, SD_DLG_MAX_LINES);
    const char *dlg_title = title != NULL && title[0] != '\0' ? title : "FossDive permission request";

    XMapRaised(dpy, win);
    XSync(dpy, False);

    sd_x11_trap_begin(&trap);
    XSetInputFocus(dpy, win, RevertToPointerRoot, CurrentTime);
    (void)sd_x11_trap_end(dpy, &trap);
    bool keyboard_grabbed = false;
    sd_x11_trap_begin(&trap);
    if (XGrabKeyboard(dpy, win, False, GrabModeAsync, GrabModeAsync, CurrentTime) == GrabSuccess) {
        keyboard_grabbed = true;
    }
    (void)sd_x11_trap_end(dpy, &trap);

    int deny_x = SD_DLG_PAD;
    int allow_x = SD_DLG_W - SD_DLG_PAD - SD_DLG_BTN_W;
    bool allow_hover = false;
    bool deny_hover = false;
    dlg_draw(&style, dlg_title, lines, line_count, allow_hover, deny_hover);

    uint64_t deadline = 0;
    if (ctx->config.permission_timeout_seconds > 0) {
        deadline = sd_now_ms() + (uint64_t)ctx->config.permission_timeout_seconds * 1000u;
    }

    bool done = false;
    bool allow = false;
    bool timed = false;

    while (!done) {
        while (XPending(dpy) > 0) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (ev.xany.window != win) {
                continue;
            }
            if (ev.type == Expose) {
                dlg_draw(&style, dlg_title, lines, line_count, allow_hover, deny_hover);
            } else if (ev.type == MotionNotify) {
                bool over_allow = dlg_point_in(ev.xmotion.x, ev.xmotion.y, allow_x, SD_DLG_BTN_Y,
                                               SD_DLG_BTN_W, SD_DLG_BTN_H);
                bool over_deny = dlg_point_in(ev.xmotion.x, ev.xmotion.y, deny_x, SD_DLG_BTN_Y,
                                              SD_DLG_BTN_W, SD_DLG_BTN_H);
                if (over_allow != allow_hover || over_deny != deny_hover) {
                    allow_hover = over_allow;
                    deny_hover = over_deny;
                    dlg_draw(&style, dlg_title, lines, line_count, allow_hover, deny_hover);
                }
            } else if (ev.type == ButtonPress) {
                if (dlg_point_in(ev.xbutton.x, ev.xbutton.y, allow_x, SD_DLG_BTN_Y, SD_DLG_BTN_W,
                                 SD_DLG_BTN_H)) {
                    allow = true;
                    done = true;
                } else if (dlg_point_in(ev.xbutton.x, ev.xbutton.y, deny_x, SD_DLG_BTN_Y,
                                        SD_DLG_BTN_W, SD_DLG_BTN_H)) {
                    allow = false;
                    done = true;
                }
            } else if (ev.type == KeyPress) {
                char buf[8];
                KeySym ks = NoSymbol;
                (void)XLookupString(&ev.xkey, buf, (int)sizeof(buf), &ks, NULL);
                if (ks == XK_y || ks == XK_Y) {
                    allow = true;
                    done = true;
                } else if (ks == XK_n || ks == XK_N || ks == XK_Escape || ks == XK_Return ||
                           ks == XK_KP_Enter) {
                    allow = false;
                    done = true;
                }
            }
        }
        if (done) {
            break;
        }
        if (sd_session_stop_requested()) {
            allow = false;
            done = true;
            break;
        }
        if (deadline != 0 && sd_now_ms() >= deadline) {
            allow = false;
            timed = true;
            done = true;
            break;
        }

        int wait_ms = 100;
        if (deadline != 0) {
            uint64_t now = sd_now_ms();
            long long remaining = now < deadline ? (long long)(deadline - now) : 0;
            if (remaining < wait_ms) {
                wait_ms = (int)remaining;
            }
        }
        struct pollfd pfd;
        pfd.fd = ConnectionNumber(dpy);
        pfd.events = POLLIN;
        pfd.revents = 0;
        (void)poll(&pfd, 1, wait_ms > 0 ? wait_ms : 0);
    }

    if (keyboard_grabbed) {
        sd_x11_trap_begin(&trap);
        XUngrabKeyboard(dpy, CurrentTime);
        (void)sd_x11_trap_end(dpy, &trap);
    }
    if (prev_focus != None && prev_focus != PointerRoot && prev_focus != win) {
        sd_x11_trap_begin(&trap);
        XSetInputFocus(dpy, prev_focus, RevertToPointerRoot, CurrentTime);
        (void)sd_x11_trap_end(dpy, &trap);
    }
    sd_x11_trap_begin(&trap);
    if (style.gc != NULL) {
        XFreeGC(dpy, style.gc);
    }
    XDestroyWindow(dpy, win);
    XFreeFont(dpy, title_font);
    XFreeFont(dpy, body_font);
    (void)sd_x11_trap_end(dpy, &trap);
    XFlush(dpy);

    if (granted != NULL) {
        *granted = allow;
    }
    if (timed_out != NULL) {
        *timed_out = timed;
    }
    return SD_OK;
}
