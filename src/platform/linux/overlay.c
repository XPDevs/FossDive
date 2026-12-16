/*
 * FossDive -- agent-owned on-screen cursor for X11.
 *
 * The overlay is an override-redirect window that stays above normal windows,
 * has an empty input shape (clicks pass through to the window below), and is
 * positioned with its arrow tip at the agent cursor coordinates. It is drawn
 * only by FossDive: the user's real pointer is a separate cursor.
 *
 * The cursor arrow is an image asset: a 64x64 PNG file loaded at runtime
 * (assets/cursor.png by default, or the file set with the cursor_asset
 * configuration key). It is not drawn by code. The halo ring and the click
 * ripple are drawn in software around the arrow tip. The frames are composited
 * with alpha blending and pushed to the overlay window as one XImage.
 *
 * The overlay window exists only while the cursor is in use; hiding it
 * destroys the window, its graphics context and its image.
 */
#include "x11_internal.h"

#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <png.h>

#include <X11/extensions/shape.h>

#define SD_OV_W 64
#define SD_OV_H 64
#define SD_OV_HOT_X 28
#define SD_OV_HOT_Y 28
#define SD_OV_HALO_R 22
#define SD_OV_HALO_LINE 5
#define SD_OV_PULSE_MAX 26
#define SD_OV_MAX_CANDIDATES 8

/* Colours in RGB: cyan cursor, near-black keyline, black window background. */
#define SD_OV_FG_R 0
#define SD_OV_FG_G 229
#define SD_OV_FG_B 255
#define SD_OV_OUT_R 7
#define SD_OV_OUT_G 12
#define SD_OV_OUT_B 22

/* Composite one source pixel with straight alpha over the frame. */
static void ov_blend(uint8_t *rgb, uint8_t *cover, int idx, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    if (a == 0) {
        return;
    }
    unsigned int inv = 255u - (unsigned int)a;
    size_t off = (size_t)idx * 3u;
    rgb[off] = (uint8_t)(((unsigned int)r * a + (unsigned int)rgb[off] * inv + 127u) / 255u);
    rgb[off + 1] = (uint8_t)(((unsigned int)g * a + (unsigned int)rgb[off + 1] * inv + 127u) / 255u);
    rgb[off + 2] =
        (uint8_t)(((unsigned int)b * a + (unsigned int)rgb[off + 2] * inv + 127u) / 255u);
    if (a > cover[idx]) {
        cover[idx] = a;
    }
}

/* Draw an anti-aliased circular ring centred on the arrow tip. */
static void ov_draw_ring(uint8_t *rgb, uint8_t *cover, double radius, double half_width, uint8_t r,
                         uint8_t g, uint8_t b)
{
    if (radius <= 0.0 || half_width <= 0.0) {
        return;
    }
    for (int y = 0; y < SD_OV_H; y++) {
        for (int px = 0; px < SD_OV_W; px++) {
            double dx = (double)px + 0.5 - (double)SD_OV_HOT_X;
            double dy = (double)y + 0.5 - (double)SD_OV_HOT_Y;
            double dist = sqrt(dx * dx + dy * dy);
            double cov = half_width + 0.5 - fabs(dist - radius);
            if (cov <= 0.0) {
                continue;
            }
            if (cov > 1.0) {
                cov = 1.0;
            }
            uint8_t a = (uint8_t)(cov * 255.0 + 0.5);
            if (a == 0) {
                continue;
            }
            ov_blend(rgb, cover, y * SD_OV_W + px, r, g, b, a);
        }
    }
}

/* Composite the RGBA cursor arrow asset at the top-left of the overlay. */
static void ov_draw_arrow(uint8_t *rgb, uint8_t *cover, const uint8_t *rgba, int aw, int ah)
{
    if (rgba == NULL) {
        return;
    }
    for (int y = 0; y < ah && y < SD_OV_H; y++) {
        for (int px = 0; px < aw && px < SD_OV_W; px++) {
            const uint8_t *s = rgba + ((size_t)y * (size_t)aw + (size_t)px) * 4u;
            if (s[3] == 0) {
                continue;
            }
            ov_blend(rgb, cover, y * SD_OV_W + px, s[0], s[1], s[2], s[3]);
        }
    }
}

static unsigned long ov_scaled_component(unsigned long mask, uint8_t value)
{
    if (mask == 0) {
        return 0;
    }
    unsigned long m = mask;
    int shift = 0;
    while ((m & 1ul) == 0) {
        m >>= 1;
        shift++;
    }
    return ((unsigned long)value * m / 255ul) << shift;
}

static unsigned long ov_pixel_for(const sd_x11_t *x, uint8_t r, uint8_t g, uint8_t b)
{
    return ov_scaled_component(x->visual->red_mask, r) |
           ov_scaled_component(x->visual->green_mask, g) |
           ov_scaled_component(x->visual->blue_mask, b);
}

/* Store one pixel in the XImage, honouring its bits per pixel and byte order. */
static void ov_store_pixel(XImage *img, int px, int py, unsigned long pixel)
{
    if (img->bits_per_pixel == 32) {
        unsigned char *p = (unsigned char *)img->data + (size_t)py * (size_t)img->bytes_per_line +
                           (size_t)px * 4u;
        uint32_t v = (uint32_t)pixel;
        if (img->byte_order == LSBFirst) {
            p[0] = (unsigned char)(v & 0xFFu);
            p[1] = (unsigned char)((v >> 8) & 0xFFu);
            p[2] = (unsigned char)((v >> 16) & 0xFFu);
            p[3] = (unsigned char)((v >> 24) & 0xFFu);
        } else {
            p[0] = (unsigned char)((v >> 24) & 0xFFu);
            p[1] = (unsigned char)((v >> 16) & 0xFFu);
            p[2] = (unsigned char)((v >> 8) & 0xFFu);
            p[3] = (unsigned char)(v & 0xFFu);
        }
    } else {
        XPutPixel(img, px, py, pixel);
    }
}

/*
 * Build one frame (halo ring, optional click ripple ring, PNG arrow), update
 * the window's visible shape mask, and optionally push the pixels to the
 * overlay window. Only pixels with coverage are visible; the rest of the
 * window is clipped away, so no background box shows on screen.
 */
static void ov_render(sd_x11_t *x, int pulse_r, int pulse_w, bool present)
{
    if (x->overlay == None || x->overlay_gc == NULL || x->overlay_img == NULL) {
        return;
    }
    Display *dpy = x->dpy;
    uint8_t rgb[(size_t)SD_OV_W * (size_t)SD_OV_H * 3u];
    uint8_t cover[(size_t)SD_OV_W * (size_t)SD_OV_H];
    memset(rgb, 0, sizeof(rgb));
    memset(cover, 0, sizeof(cover));

    /* Halo ring: dark keyline with a cyan ring on top. */
    ov_draw_ring(rgb, cover, (double)SD_OV_HALO_R, (double)SD_OV_HALO_LINE / 2.0, SD_OV_OUT_R,
                 SD_OV_OUT_G, SD_OV_OUT_B);
    ov_draw_ring(rgb, cover, (double)SD_OV_HALO_R, 1.0, SD_OV_FG_R, SD_OV_FG_G, SD_OV_FG_B);

    /* Click ripple ring while a pulse animation runs. */
    if (pulse_r > 0 && pulse_w > 0) {
        if (pulse_r > SD_OV_PULSE_MAX + 2) {
            pulse_r = SD_OV_PULSE_MAX + 2;
        }
        ov_draw_ring(rgb, cover, (double)pulse_r, (double)(pulse_w + 2) / 2.0, SD_OV_OUT_R,
                     SD_OV_OUT_G, SD_OV_OUT_B);
        ov_draw_ring(rgb, cover, (double)pulse_r, (double)pulse_w / 2.0, SD_OV_FG_R, SD_OV_FG_G,
                     SD_OV_FG_B);
    }

    /* Arrow from the PNG asset, blended over the rings. */
    ov_draw_arrow(rgb, cover, x->overlay_arrow, x->overlay_arrow_w, x->overlay_arrow_h);

    for (int y = 0; y < SD_OV_H; y++) {
        for (int px = 0; px < SD_OV_W; px++) {
            size_t i = (size_t)y * (size_t)SD_OV_W + (size_t)px;
            ov_store_pixel(x->overlay_img, px, y,
                           ov_pixel_for(x, rgb[i * 3u], rgb[i * 3u + 1u], rgb[i * 3u + 2u]));
        }
    }

    Pixmap mask = XCreatePixmap(dpy, x->overlay, SD_OV_W, SD_OV_H, 1);
    GC mgc = mask != None ? XCreateGC(dpy, mask, 0, NULL) : NULL;
    if (mask != None && mgc != NULL) {
        XSetForeground(dpy, mgc, 0);
        XFillRectangle(dpy, mask, mgc, 0, 0, SD_OV_W, SD_OV_H);
        XSetForeground(dpy, mgc, 1);
        for (int y = 0; y < SD_OV_H; y++) {
            for (int px = 0; px < SD_OV_W; px++) {
                if (cover[(size_t)y * (size_t)SD_OV_W + (size_t)px] > 0) {
                    XDrawPoint(dpy, mask, mgc, px, y);
                }
            }
        }
        XShapeCombineMask(dpy, x->overlay, ShapeBounding, 0, 0, mask, ShapeSet);
    }
    if (mgc != NULL) {
        XFreeGC(dpy, mgc);
    }
    if (mask != None) {
        XFreePixmap(dpy, mask);
    }

    if (present) {
        XPutImage(dpy, x->overlay, x->overlay_gc, x->overlay_img, 0, 0, 0, 0, SD_OV_W, SD_OV_H);
    }
}

static void ov_png_silent_warning(png_structp png_ptr, png_const_charp message)
{
    (void)png_ptr;
    (void)message;
}

/*
 * Decode a PNG file into 8-bit RGBA pixels.
 * Returns SD_OK on success, -1 when the file is missing or not a usable PNG,
 * and -2 when the image is larger than the 64x64 overlay.
 */
static int ov_load_png(const char *path, uint8_t **out_rgba, int *out_w, int *out_h)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return -1;
    }
    uint8_t signature[8];
    if (fread(signature, 1, sizeof(signature), fp) != sizeof(signature) ||
        png_sig_cmp(signature, 0, sizeof(signature)) != 0) {
        (void)fclose(fp);
        return -1;
    }

    png_structp png =
        png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, ov_png_silent_warning);
    if (png == NULL) {
        (void)fclose(fp);
        return -1;
    }
    png_infop info = png_create_info_struct(png);
    if (info == NULL) {
        png_destroy_read_struct(&png, NULL, NULL);
        (void)fclose(fp);
        return -1;
    }

    uint8_t *rgba = NULL;
    png_bytep *rows = NULL;
    if (setjmp(png_jmpbuf(png)) != 0) {
        free(rows);
        free(rgba);
        png_destroy_read_struct(&png, &info, NULL);
        (void)fclose(fp);
        return -1;
    }

    png_init_io(png, fp);
    png_set_sig_bytes(png, (int)sizeof(signature));
    png_read_info(png, info);

    png_uint_32 w = png_get_image_width(png, info);
    png_uint_32 h = png_get_image_height(png, info);
    int color_type = png_get_color_type(png, info);
    int bit_depth = png_get_bit_depth(png, info);

    if (w == 0 || h == 0 || w > SD_OV_W || h > SD_OV_H) {
        png_destroy_read_struct(&png, &info, NULL);
        (void)fclose(fp);
        return -2;
    }
    if (bit_depth == 16) {
        png_set_strip_16(png);
    }
    if (color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_palette_to_rgb(png);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) {
        png_set_expand_gray_1_2_4_to_8(png);
    }
    if (png_get_valid(png, info, PNG_INFO_tRNS)) {
        png_set_tRNS_to_alpha(png);
    }
    if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY ||
        color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png);
    }
    (void)png_set_interlace_handling(png);
    png_read_update_info(png, info);

    if (png_get_channels(png, info) != 4) {
        png_destroy_read_struct(&png, &info, NULL);
        (void)fclose(fp);
        return -1;
    }
    size_t row_bytes = png_get_rowbytes(png, info);
    size_t need = (size_t)w * 4u;
    if (row_bytes != need) {
        png_destroy_read_struct(&png, &info, NULL);
        (void)fclose(fp);
        return -1;
    }

    rgba = malloc((size_t)w * (size_t)h * 4u);
    rows = malloc(sizeof(*rows) * (size_t)h);
    if (rgba == NULL || rows == NULL) {
        free(rows);
        free(rgba);
        png_destroy_read_struct(&png, &info, NULL);
        (void)fclose(fp);
        return -1;
    }
    for (png_uint_32 y = 0; y < h; y++) {
        rows[y] = rgba + (size_t)y * need;
    }
    png_read_image(png, rows);
    png_read_end(png, NULL);
    free(rows);
    png_destroy_read_struct(&png, &info, NULL);
    (void)fclose(fp);

    *out_rgba = rgba;
    *out_w = (int)w;
    *out_h = (int)h;
    return SD_OK;
}

static void ov_add_candidate(char candidates[][SD_PATH_MAX], int *count, const char *base,
                             const char *suffix)
{
    if (*count >= SD_OV_MAX_CANDIDATES) {
        return;
    }
    char *dst = candidates[*count];
    (void)sd_strlcpy(dst, base, SD_PATH_MAX);
    size_t used = strlen(dst);
    if (used > 0 && used + 1 < SD_PATH_MAX && dst[used - 1] != '/') {
        dst[used] = '/';
        dst[used + 1] = '\0';
        used++;
    }
    (void)sd_strlcpy(dst + used, suffix, SD_PATH_MAX - used);
    (*count)++;
}

/*
 * Load the arrow PNG asset once. An explicit cursor_asset path is used as-is.
 * Otherwise the file is searched near the executable, in the current
 * directory, and in the system data directories.
 */
static int ov_load_arrow(sd_x11_t *x, const sd_config_t *cfg, sd_error_t *err)
{
    if (x->overlay_arrow != NULL) {
        return SD_OK;
    }
    bool explicit_path = cfg != NULL && cfg->cursor_asset[0] != '\0';
    char candidates[SD_OV_MAX_CANDIDATES][SD_PATH_MAX];
    int count = 0;
    if (explicit_path) {
        ov_add_candidate(candidates, &count, cfg->cursor_asset, "");
    } else {
        char exe[SD_PATH_MAX];
        ssize_t len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
        if (len > 0) {
            exe[len] = '\0';
            char *slash = strrchr(exe, '/');
            if (slash != NULL) {
                *slash = '\0';
                ov_add_candidate(candidates, &count, exe, "assets/cursor.png");
                ov_add_candidate(candidates, &count, exe, "../share/fossdive/cursor.png");
                ov_add_candidate(candidates, &count, exe, "../assets/cursor.png");
                ov_add_candidate(candidates, &count, exe, "../../assets/cursor.png");
            }
        }
        ov_add_candidate(candidates, &count, "assets", "cursor.png");
        ov_add_candidate(candidates, &count, "/usr/local/share/fossdive", "cursor.png");
        ov_add_candidate(candidates, &count, "/usr/share/fossdive", "cursor.png");
    }

    bool too_large = false;
    for (int i = 0; i < count; i++) {
        uint8_t *rgba = NULL;
        int w = 0;
        int h = 0;
        int rc = ov_load_png(candidates[i], &rgba, &w, &h);
        if (rc == SD_OK) {
            x->overlay_arrow = rgba;
            x->overlay_arrow_w = w;
            x->overlay_arrow_h = h;
            return SD_OK;
        }
        if (rc == -2) {
            too_large = true;
        }
    }

    if (explicit_path) {
        if (too_large) {
            sd_error_set(err, SD_ECODE_CONFIG_ERROR,
                         "Agent cursor image '%s' must be a PNG file no larger than %dx%d pixels.",
                         cfg->cursor_asset, SD_OV_W, SD_OV_H);
        } else {
            sd_error_set(err, SD_ECODE_FILE_IO_ERROR,
                         "Cannot load the agent cursor image '%s' set by cursor_asset.",
                         cfg->cursor_asset);
        }
        return SD_ERR;
    }
    sd_error_set(err, SD_ECODE_FILE_IO_ERROR,
                 "Agent cursor image not found. Install assets/cursor.png next to the FossDive "
                 "program tree, copy it to /usr/local/share/fossdive/cursor.png, or set "
                 "cursor_asset in the configuration file.");
    return SD_ERR;
}

static void ov_place(sd_x11_t *x, int x_hot, int y_hot)
{
    XMoveWindow(x->dpy, x->overlay, x_hot - SD_OV_HOT_X, y_hot - SD_OV_HOT_Y);
    x->overlay_x = x_hot;
    x->overlay_y = y_hot;
}

static void overlay_release(sd_x11_t *x)
{
    if (x == NULL || x->dpy == NULL) {
        return;
    }
    Display *dpy = x->dpy;
    if (x->overlay_img != NULL) {
        XDestroyImage(x->overlay_img);
        x->overlay_img = NULL;
    }
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    if (x->overlay_gc != NULL) {
        XFreeGC(dpy, x->overlay_gc);
    }
    if (x->overlay != None) {
        XDestroyWindow(dpy, x->overlay);
    }
    (void)sd_x11_trap_end(dpy, &trap);
    x->overlay = None;
    x->overlay_gc = NULL;
    x->overlay_mapped = false;
}

static int overlay_ensure(sd_context_t *ctx, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    if (x->overlay != None) {
        return SD_OK;
    }
    if (!x->has_shape) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "The X server does not support the SHAPE extension, so the agent cursor "
                     "cannot be drawn.");
        return SD_ERR;
    }
    if (ov_load_arrow(x, &ctx->config, err) != SD_OK) {
        return SD_ERR;
    }

    Display *dpy = x->dpy;
    Window root = x->root;

    XSetWindowAttributes attrs;
    memset(&attrs, 0, sizeof(attrs));
    attrs.override_redirect = True;
    attrs.background_pixel = BlackPixel(dpy, x->screen);
    attrs.border_pixel = BlackPixel(dpy, x->screen);
    attrs.backing_store = Always;
    attrs.event_mask = ExposureMask;

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Window win = XCreateWindow(dpy, root, 0, 0, SD_OV_W, SD_OV_H, 0, CopyFromParent, InputOutput,
                               CopyFromParent,
                               CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWBackingStore |
                                   CWEventMask,
                               &attrs);
    int occurred = sd_x11_trap_end(dpy, &trap);
    if (occurred || win == None) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED,
                               "XCreateWindow (agent cursor overlay)");
        return SD_ERR;
    }

    XStoreName(dpy, win, "FossDive agent cursor");

    GC gc = XCreateGC(dpy, win, 0, NULL);
    uint8_t *pixels = calloc((size_t)SD_OV_W * (size_t)SD_OV_H, 4u);
    if (gc == NULL || pixels == NULL) {
        if (pixels != NULL) {
            free(pixels);
        }
        x->overlay = win;
        if (gc != NULL) {
            x->overlay_gc = gc;
        }
        overlay_release(x);
        sd_error_set(err, SD_ECODE_INPUT_FAILED,
                     "Cannot create a graphics context for the agent cursor.");
        return SD_ERR;
    }
    XImage *img = XCreateImage(dpy, x->visual, (unsigned int)x->depth, ZPixmap, 0, (char *)pixels,
                               SD_OV_W, SD_OV_H, 32, 0);
    if (img == NULL) {
        free(pixels);
        x->overlay = win;
        x->overlay_gc = gc;
        overlay_release(x);
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "Cannot create an image for the agent cursor.");
        return SD_ERR;
    }

    x->overlay = win;
    x->overlay_gc = gc;
    x->overlay_img = img;
    x->overlay_mapped = false;
    x->overlay_x = 0;
    x->overlay_y = 0;

    /* The visible shape is the halo ring and PNG arrow; the input shape is empty. */
    sd_x11_trap_begin(&trap);
    ov_render(x, 0, 0, false);
    XShapeCombineRectangles(dpy, win, ShapeInput, 0, 0, NULL, 0, ShapeSet, Unsorted);
    int shape_occurred = sd_x11_trap_end(dpy, &trap);
    if (shape_occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED,
                               "XShapeCombineMask (agent cursor overlay)");
        overlay_release(x);
        return SD_ERR;
    }

    Atom above = XInternAtom(dpy, "_NET_WM_STATE_ABOVE", False);
    if (above != None) {
        XChangeProperty(dpy, win, x->atoms.net_wm_state, XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)&above, 1);
    }
    return SD_OK;
}

int sd_x11_overlay_show(sd_context_t *ctx, bool visible, int x, int y, sd_error_t *err)
{
    sd_x11_t *p = sd_x11_platform(ctx);
    if (p == NULL || p->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    if (!visible) {
        overlay_release(p);
        return SD_OK;
    }
    if (overlay_ensure(ctx, err) != SD_OK) {
        return SD_ERR;
    }

    Display *dpy = p->dpy;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    ov_place(p, x, y);
    if (!p->overlay_mapped) {
        XMapRaised(dpy, p->overlay);
        p->overlay_mapped = true;
    } else {
        XRaiseWindow(dpy, p->overlay);
    }
    /* Draw after mapping: mapping a window clears it to its background pixel. */
    XClearWindow(dpy, p->overlay);
    ov_render(p, 0, 0, true);
    XFlush(dpy);
    int occurred = sd_x11_trap_end(dpy, &trap);
    if (occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "mapping the agent cursor");
        return SD_ERR;
    }
    return SD_OK;
}

/* Animated move with ease-out cubic timing. */
int sd_x11_overlay_move(sd_context_t *ctx, int x, int y, sd_error_t *err)
{
    sd_x11_t *p = sd_x11_platform(ctx);
    if (p == NULL || p->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    if (p->overlay == None || !p->overlay_mapped) {
        return sd_x11_overlay_show(ctx, true, x, y, err);
    }
    Display *dpy = p->dpy;
    int sx = p->overlay_x;
    int sy = p->overlay_y;
    int dx = x - sx;
    int dy = y - sy;
    int adx = dx < 0 ? -dx : dx;
    int ady = dy < 0 ? -dy : dy;
    int dist = adx > ady ? adx : ady;

    if (dist <= 1) {
        sd_xtrap_t trap;
        sd_x11_trap_begin(&trap);
        ov_place(p, x, y);
        XRaiseWindow(dpy, p->overlay);
        XFlush(dpy);
        int occurred = sd_x11_trap_end(dpy, &trap);
        if (occurred) {
            sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "moving the agent cursor");
            return SD_ERR;
        }
        return SD_OK;
    }

    int duration_ms = 90 + dist / 4;
    if (duration_ms < 100) {
        duration_ms = 100;
    }
    if (duration_ms > 300) {
        duration_ms = 300;
    }
    int steps = duration_ms / 12;
    if (steps < 5) {
        steps = 5;
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    XRaiseWindow(dpy, p->overlay);
    for (int i = 1; i <= steps; i++) {
        double t = (double)i / (double)steps;
        double remain = 1.0 - t;
        double eased = 1.0 - remain * remain * remain;
        int nx = sx + (int)lround((double)dx * eased);
        int ny = sy + (int)lround((double)dy * eased);
        XMoveWindow(dpy, p->overlay, nx - SD_OV_HOT_X, ny - SD_OV_HOT_Y);
        XFlush(dpy);
        if (i < steps) {
            sd_sleep_ms(duration_ms / steps);
        }
    }
    ov_place(p, x, y);
    XFlush(dpy);
    int occurred = sd_x11_trap_end(dpy, &trap);
    if (occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "moving the agent cursor");
        return SD_ERR;
    }
    return SD_OK;
}

/* Immediate move, used for drag steps that already pace their own motion. */
int sd_x11_overlay_jump(sd_context_t *ctx, int x, int y, sd_error_t *err)
{
    sd_x11_t *p = sd_x11_platform(ctx);
    if (p == NULL || p->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    if (p->overlay == None || !p->overlay_mapped) {
        return sd_x11_overlay_show(ctx, true, x, y, err);
    }
    Display *dpy = p->dpy;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    ov_place(p, x, y);
    XFlush(dpy);
    int occurred = sd_x11_trap_end(dpy, &trap);
    if (occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "moving the agent cursor");
        return SD_ERR;
    }
    return SD_OK;
}

/* Expanding ripple ring after a click. Runs for about 160 ms. */
int sd_x11_overlay_pulse(sd_context_t *ctx, sd_error_t *err)
{
    sd_x11_t *p = sd_x11_platform(ctx);
    if (p == NULL || p->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    if (p->overlay == None || !p->overlay_mapped) {
        return SD_OK;
    }
    Display *dpy = p->dpy;
    const int frames = 9;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    for (int f = 1; f <= frames; f++) {
        double t = (double)f / (double)frames;
        int radius = 4 + (int)lround((double)(SD_OV_PULSE_MAX - 4) * (1.0 - (1.0 - t) * (1.0 - t)));
        int width = 3 - (int)(t * 2.0);
        if (width < 1) {
            width = 1;
        }
        XClearWindow(dpy, p->overlay);
        ov_render(p, radius, width, true);
        XFlush(dpy);
        sd_sleep_ms(18);
    }
    XClearWindow(dpy, p->overlay);
    ov_render(p, 0, 0, true);
    XFlush(dpy);
    int occurred = sd_x11_trap_end(dpy, &trap);
    if (occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "drawing the agent cursor");
        return SD_ERR;
    }
    return SD_OK;
}

void sd_x11_overlay_cleanup(sd_context_t *ctx)
{
    sd_x11_t *p = sd_x11_platform(ctx);
    if (p == NULL) {
        return;
    }
    overlay_release(p);
    if (p->overlay_arrow != NULL) {
        free(p->overlay_arrow);
        p->overlay_arrow = NULL;
    }
    p->overlay_arrow_w = 0;
    p->overlay_arrow_h = 0;
}
