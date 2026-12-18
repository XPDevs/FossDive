/*
 * FossDive -- on-screen Allow/Deny permission dialog for X11.
 *
 * A small modal card. The user answers with the real mouse (clicking Allow or
 * Deny) or the keyboard (Y = allow, Esc/N/Enter = deny). The agent is paused
 * while this window is open. Keyboard focus returns to the previous window when
 * it closes. When Xft is available the dialog renders UTF-8 text with a
 * scalable font; otherwise it falls back to core X fonts and replaces
 * non-ASCII characters with '?'.
 */
#include "x11_internal.h"

#ifdef SD_HAVE_XFT
#include <fontconfig/fontconfig.h>
#include <X11/Xft/Xft.h>
#endif
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SD_DLG_W 680
#define SD_DLG_H 402
#define SD_DLG_PAD 28
#define SD_DLG_BTN_W 200
#define SD_DLG_BTN_H 48
#define SD_DLG_BTN_Y 326
#define SD_DLG_BODY_Y 72
#define SD_DLG_LINE_STEP 21
#define SD_DLG_MAX_LINES 9
#define SD_DLG_LINE_CHARS 256

typedef struct sd_dlg_style {
    Display *dpy;
    Window win;
    GC gc;
    XFontStruct *title_font;
    XFontStruct *body_font;
    bool use_xft;
#ifdef SD_HAVE_XFT
    XftFont *title_xft;
    XftFont *body_xft;
    XftDraw *xft_draw;
    XftColor xft_colors[5]; /* title, body, hint, allow, deny */
#endif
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

#ifdef SD_HAVE_XFT
static bool dlg_xft_fini_registered;

static void dlg_xft_fini(void)
{
    FcFini();
}

/*
 * Xft initializes fontconfig's global configuration on first use. Release it
 * before process exit so leak checkers do not report fontconfig's allocations
 * as leaks. The dialog is single-threaded, so a plain flag is enough.
 */
static void dlg_xft_register_fini(void)
{
    if (!dlg_xft_fini_registered) {
        dlg_xft_fini_registered = true;
        if (atexit(dlg_xft_fini) != 0) {
            dlg_xft_fini_registered = false;
        }
    }
}

static XftFont *dlg_open_xft_font(Display *dpy, int screen, const char *name, const char *fallback)
{
    XftFont *font = XftFontOpenName(dpy, screen, name);
    if (font == NULL) {
        font = XftFontOpenName(dpy, screen, fallback);
    }
    return font;
}

static bool dlg_xft_alloc_colors(Display *dpy, int screen, Colormap cmap, XftColor colors[5])
{
    static const char *const specs[5] = {"#FFFFFF", "#D8DCE3", "#8B93A1", "#00E5FF", "#FFFFFF"};
    Visual *visual = DefaultVisual(dpy, screen);
    int allocated = 0;
    for (int i = 0; i < 5; i++) {
        if (!XftColorAllocName(dpy, visual, cmap, specs[i], &colors[i])) {
            break;
        }
        allocated++;
    }
    if (allocated == 5) {
        return true;
    }
    for (int i = 0; i < allocated; i++) {
        XftColorFree(dpy, visual, cmap, &colors[i]);
    }
    return false;
}

static void dlg_xft_free_colors(Display *dpy, int screen, Colormap cmap, XftColor colors[5])
{
    Visual *visual = DefaultVisual(dpy, screen);
    for (int i = 0; i < 5; i++) {
        XftColorFree(dpy, visual, cmap, &colors[i]);
    }
}
#endif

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

/* Core X fonts cannot draw UTF-8; replace non-ASCII code points with '?'. */
static void dlg_core_text(const char *text, char *out, size_t out_size)
{
    if (out_size == 0) {
        return;
    }
    size_t len = text != NULL ? strlen(text) : 0;
    size_t pos = 0;
    size_t used_out = 0;
    while (pos < len && used_out + 1 < out_size) {
        uint32_t cp = 0;
        size_t used = sd_utf8_decode(text + pos, len - pos, &cp);
        if (used == 0) {
            cp = '?';
            used = 1;
        }
        if (cp < 0x20 || cp == 0x7F) {
            out[used_out++] = ' ';
        } else if (cp < 0x80) {
            out[used_out++] = (char)cp;
        } else {
            out[used_out++] = '?';
        }
        pos += used;
    }
    out[used_out] = '\0';
}

static int dlg_text_width(sd_dlg_style_t *s, const char *text, bool title)
{
#ifdef SD_HAVE_XFT
    if (s->use_xft) {
        XGlyphInfo extents;
        XftFont *font = title ? s->title_xft : s->body_xft;
        XftTextExtentsUtf8(s->dpy, font, (const FcChar8 *)text, (int)strlen(text), &extents);
        return extents.xOff;
    }
#else
    (void)title;
#endif
    char safe[1024];
    dlg_core_text(text, safe, sizeof(safe));
    XFontStruct *font = title ? s->title_font : s->body_font;
    return XTextWidth(font, safe, (int)strlen(safe));
}

static void dlg_draw_text(sd_dlg_style_t *s, const char *text, int x, int baseline, bool title,
                          unsigned long core_color, int xft_color_index)
{
#ifdef SD_HAVE_XFT
    if (s->use_xft) {
        XftFont *font = title ? s->title_xft : s->body_xft;
        XftDrawStringUtf8(s->xft_draw, &s->xft_colors[xft_color_index], font, x, baseline,
                          (const FcChar8 *)text, (int)strlen(text));
        return;
    }
#else
    (void)xft_color_index;
#endif
    char safe[1024];
    dlg_core_text(text, safe, sizeof(safe));
    XFontStruct *font = title ? s->title_font : s->body_font;
    XSetFont(s->dpy, s->gc, font->fid);
    XSetForeground(s->dpy, s->gc, core_color);
    XDrawString(s->dpy, s->win, s->gc, x, baseline, safe, (int)strlen(safe));
}

static void dlg_rect_text(sd_dlg_style_t *s, int x, int y, int w, int h, unsigned long bg,
                          unsigned long fg, int xft_color_index, const char *label)
{
    XSetForeground(s->dpy, s->gc, bg);
    XFillRectangle(s->dpy, s->win, s->gc, x, y, (unsigned int)w, (unsigned int)h);
    XSetForeground(s->dpy, s->gc, s->border);
    XDrawRectangle(s->dpy, s->win, s->gc, x, y, (unsigned int)w, (unsigned int)h);
    int text_w = dlg_text_width(s, label, false);
    int ascent = 0;
    int descent = 0;
#ifdef SD_HAVE_XFT
    if (s->use_xft) {
        ascent = s->body_xft->ascent;
        descent = s->body_xft->descent;
    } else
#endif
    {
        ascent = s->body_font->ascent;
        descent = s->body_font->descent;
    }
    int text_h = ascent + descent;
    int baseline = y + (h + text_h) / 2 - descent;
    dlg_draw_text(s, label, x + (w - text_w) / 2, baseline, false, fg, xft_color_index);
}

static int dlg_seconds_left(uint64_t deadline)
{
    if (deadline == 0) {
        return -1;
    }
    uint64_t now = sd_now_ms();
    if (now >= deadline) {
        return 0;
    }
    return (int)((deadline - now + 999u) / 1000u);
}

static void dlg_draw(sd_dlg_style_t *s, const char *title, char lines[][SD_DLG_LINE_CHARS],
                     int line_count, bool allow_hover, bool deny_hover, int seconds_left)
{
    Display *dpy = s->dpy;
    XSetForeground(dpy, s->gc, s->bg);
    XFillRectangle(dpy, s->win, s->gc, 0, 0, SD_DLG_W, SD_DLG_H);

    /* Header strip with the agent cursor color. */
    XSetForeground(dpy, s->gc, s->allow_fg);
    XFillRectangle(dpy, s->win, s->gc, 0, 0, SD_DLG_W, 6);

    dlg_draw_text(s, title != NULL ? title : "FossDive permission request", SD_DLG_PAD, 44, true,
                  s->title_fg, 0);

    for (int i = 0; i < line_count; i++) {
        dlg_draw_text(s, lines[i], SD_DLG_PAD, SD_DLG_BODY_Y + i * SD_DLG_LINE_STEP, false,
                      s->body_fg, 1);
    }

    char hint[192];
    if (seconds_left >= 0) {
        (void)snprintf(hint, sizeof(hint),
                       "The agent is paused. Choose Allow or Deny. Time left: %ds.", seconds_left);
    } else {
        (void)snprintf(hint, sizeof(hint),
                       "The agent is paused. Choose Allow or Deny. No time limit.");
    }
    const char *keys = "Keyboard: Y = allow, Esc, N or Enter = deny.";
    dlg_draw_text(s, hint, SD_DLG_PAD, 278, false, s->hint_fg, 2);
    dlg_draw_text(s, keys, SD_DLG_PAD, 299, false, s->hint_fg, 2);

    int deny_x = SD_DLG_PAD;
    int allow_x = SD_DLG_W - SD_DLG_PAD - SD_DLG_BTN_W;
    dlg_rect_text(s, deny_x, SD_DLG_BTN_Y, SD_DLG_BTN_W, SD_DLG_BTN_H,
                  deny_hover ? s->card : s->deny_bg, s->deny_fg, 4,
                  deny_hover ? "Deny (Esc)" : "Deny");
    dlg_rect_text(s, allow_x, SD_DLG_BTN_Y, SD_DLG_BTN_W, SD_DLG_BTN_H,
                  allow_hover ? s->title_fg : s->allow_bg, s->allow_fg, 3,
                  allow_hover ? "Allow (Y)" : "Allow");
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
    XFontStruct *title_font =
        dlg_load_font(dpy, title_fonts, sizeof(title_fonts) / sizeof(title_fonts[0]));
    XFontStruct *body_font =
        dlg_load_font(dpy, body_fonts, sizeof(body_fonts) / sizeof(body_fonts[0]));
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

#ifdef SD_HAVE_XFT
    XftFont *xft_title_font = dlg_open_xft_font(dpy, screen, "sans:bold:size=13", "sans-13:bold");
    XftFont *xft_body_font = dlg_open_xft_font(dpy, screen, "sans:size=11", "sans-11");
    dlg_xft_register_fini();
    bool xft_fonts_ok = xft_title_font != NULL && xft_body_font != NULL;
    if (!xft_fonts_ok) {
        if (xft_title_font != NULL) {
            XftFontClose(dpy, xft_title_font);
            xft_title_font = NULL;
        }
        if (xft_body_font != NULL) {
            XftFontClose(dpy, xft_body_font);
            xft_body_font = NULL;
        }
    }
    XftColor xft_colors[5];
    bool xft_colors_ok = xft_fonts_ok && dlg_xft_alloc_colors(dpy, screen, cmap, xft_colors);
    XftDraw *xft_draw = NULL;
#endif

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
#ifdef SD_HAVE_XFT
        if (xft_fonts_ok) {
            XftFontClose(dpy, xft_title_font);
            XftFontClose(dpy, xft_body_font);
        }
        if (xft_colors_ok) {
            dlg_xft_free_colors(dpy, screen, cmap, xft_colors);
        }
#endif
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

#ifdef SD_HAVE_XFT
    if (xft_fonts_ok && xft_colors_ok) {
        xft_draw = XftDrawCreate(dpy, win, DefaultVisual(dpy, screen), cmap);
    }
    if (xft_draw != NULL) {
        style.use_xft = true;
        style.title_xft = xft_title_font;
        style.body_xft = xft_body_font;
        style.xft_draw = xft_draw;
        memcpy(style.xft_colors, xft_colors, sizeof(xft_colors));
    } else {
        if (xft_fonts_ok) {
            XftFontClose(dpy, xft_title_font);
            XftFontClose(dpy, xft_body_font);
            xft_fonts_ok = false;
        }
        if (xft_colors_ok) {
            dlg_xft_free_colors(dpy, screen, cmap, xft_colors);
            xft_colors_ok = false;
        }
    }
#endif

    XStoreName(dpy, win, "FossDive permission request");
    Atom above = XInternAtom(dpy, "_NET_WM_STATE_ABOVE", False);
    if (above != None) {
        XChangeProperty(dpy, win, p->atoms.net_wm_state, XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)&above, 1);
    }

    /* Wrap the message so it fits the dialog body. */
    char lines[SD_DLG_MAX_LINES][SD_DLG_LINE_CHARS];
    char body[2048];
    (void)snprintf(body, sizeof(body), "%s", message != NULL ? message : "");
    int max_cols = 68;
#ifdef SD_HAVE_XFT
    if (!style.use_xft)
#endif
    {
        int char_w = body_font->max_bounds.width > 0 ? body_font->max_bounds.width : 9;
        max_cols = (SD_DLG_W - 2 * SD_DLG_PAD) / char_w;
    }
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

    uint64_t deadline = 0;
    if (ctx->config.permission_timeout_seconds > 0) {
        deadline = sd_now_ms() + (uint64_t)ctx->config.permission_timeout_seconds * 1000u;
    }
    int seconds_left = dlg_seconds_left(deadline);
    dlg_draw(&style, dlg_title, lines, line_count, allow_hover, deny_hover, seconds_left);

    bool done = false;
    bool allow = false;
    bool timed = false;

    while (!done) {
        int current_seconds = dlg_seconds_left(deadline);
        if (current_seconds != seconds_left) {
            seconds_left = current_seconds;
            dlg_draw(&style, dlg_title, lines, line_count, allow_hover, deny_hover, seconds_left);
        }
        while (XPending(dpy) > 0) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (ev.xany.window != win) {
                continue;
            }
            if (ev.type == Expose) {
                dlg_draw(&style, dlg_title, lines, line_count, allow_hover, deny_hover,
                         seconds_left);
            } else if (ev.type == MotionNotify) {
                bool over_allow = dlg_point_in(ev.xmotion.x, ev.xmotion.y, allow_x, SD_DLG_BTN_Y,
                                               SD_DLG_BTN_W, SD_DLG_BTN_H);
                bool over_deny = dlg_point_in(ev.xmotion.x, ev.xmotion.y, deny_x, SD_DLG_BTN_Y,
                                              SD_DLG_BTN_W, SD_DLG_BTN_H);
                if (over_allow != allow_hover || over_deny != deny_hover) {
                    allow_hover = over_allow;
                    deny_hover = over_deny;
                    dlg_draw(&style, dlg_title, lines, line_count, allow_hover, deny_hover,
                             seconds_left);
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
#ifdef SD_HAVE_XFT
    if (style.use_xft) {
        XftDrawDestroy(xft_draw);
        XftFontClose(dpy, xft_title_font);
        XftFontClose(dpy, xft_body_font);
        dlg_xft_free_colors(dpy, screen, cmap, xft_colors);
    }
#endif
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
