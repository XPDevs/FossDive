#include "x11_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <sys/ipc.h>
#include <sys/shm.h>

typedef struct sd_channel {
    unsigned long mask;
    int shift;
    unsigned int max;
} sd_channel_t;

static void channel_init(unsigned long mask, sd_channel_t *channel)
{
    channel->mask = mask;
    channel->shift = 0;
    channel->max = 0;
    if (mask == 0) {
        return;
    }
    unsigned long shifted = mask;
    while ((shifted & 1u) == 0) {
        shifted >>= 1;
        channel->shift++;
    }
    channel->max = (unsigned int)shifted;
}

static inline unsigned char channel_value(unsigned long pixel, const sd_channel_t *channel)
{
    if (channel->mask == 0 || channel->max == 0) {
        return 0;
    }
    unsigned long value = (pixel & channel->mask) >> channel->shift;
    if (channel->max == 255u) {
        return (unsigned char)value;
    }
    return (unsigned char)((value * 255u + channel->max / 2u) / channel->max);
}

static int ximage_to_image(XImage *ximg, sd_image_t *out, sd_error_t *err)
{
    memset(out, 0, sizeof(*out));
    if (ximg == NULL || ximg->width <= 0 || ximg->height <= 0) {
        sd_error_set(err, SD_ECODE_SCREENSHOT_FAILED, "The X server returned an empty image.");
        return SD_ERR;
    }
    int width = ximg->width;
    int height = ximg->height;
    if ((uint64_t)width * (uint64_t)height > SD_MAX_CAPTURE_PIXELS) {
        sd_error_set(err, SD_ECODE_IMAGE_TOO_LARGE,
                     "Captured image is too large (%dx%d pixels).", width, height);
        return SD_ERR;
    }
    size_t row_bytes = (size_t)width * 3u;
    size_t total = row_bytes * (size_t)height;
    unsigned char *rgb = sd_malloc(total);

    sd_channel_t red;
    sd_channel_t green;
    sd_channel_t blue;
    channel_init(ximg->red_mask, &red);
    channel_init(ximg->green_mask, &green);
    channel_init(ximg->blue_mask, &blue);

    bool direct32 = ximg->bits_per_pixel == 32 && ximg->bytes_per_line > 0;
    bool little = direct32 && ximg->byte_order == LSBFirst;

    for (int y = 0; y < height; y++) {
        unsigned char *dst = rgb + (size_t)y * row_bytes;
        if (little) {
            const unsigned char *src = (const unsigned char *)ximg->data + (size_t)y * (size_t)ximg->bytes_per_line;
            for (int x = 0; x < width; x++) {
                uint32_t pixel = (uint32_t)src[0] | ((uint32_t)src[1] << 8) |
                                 ((uint32_t)src[2] << 16) | ((uint32_t)src[3] << 24);
                dst[0] = channel_value(pixel, &red);
                dst[1] = channel_value(pixel, &green);
                dst[2] = channel_value(pixel, &blue);
                dst += 3;
                src += 4;
            }
        } else if (direct32) {
            const unsigned char *src = (const unsigned char *)ximg->data + (size_t)y * (size_t)ximg->bytes_per_line;
            for (int x = 0; x < width; x++) {
                uint32_t pixel = ((uint32_t)src[0] << 24) | ((uint32_t)src[1] << 16) |
                                 ((uint32_t)src[2] << 8) | (uint32_t)src[3];
                dst[0] = channel_value(pixel, &red);
                dst[1] = channel_value(pixel, &green);
                dst[2] = channel_value(pixel, &blue);
                dst += 3;
                src += 4;
            }
        } else {
            for (int x = 0; x < width; x++) {
                unsigned long pixel = XGetPixel(ximg, x, y);
                dst[0] = channel_value(pixel, &red);
                dst[1] = channel_value(pixel, &green);
                dst[2] = channel_value(pixel, &blue);
                dst += 3;
            }
        }
    }

    out->width = width;
    out->height = height;
    out->rgb = rgb;
    out->rgb_size = total;
    return SD_OK;
}

void sd_x11_capture_cleanup(sd_context_t *ctx)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL) {
        return;
    }
    sd_x11_shm_t *shm = &x->shm;
    if (shm->image != NULL) {
        if (shm->attached && x->dpy != NULL) {
            sd_xtrap_t trap;
            sd_x11_trap_begin(&trap);
            (void)XShmDetach(x->dpy, &shm->info);
            (void)sd_x11_trap_end(x->dpy, &trap);
        }
        XDestroyImage(shm->image);
        shm->image = NULL;
    }
    if (shm->attached && shm->info.shmaddr != NULL && shm->info.shmaddr != (char *)-1) {
        (void)shmdt(shm->info.shmaddr);
    }
    memset(shm, 0, sizeof(*shm));
}

static bool shm_ensure(sd_x11_t *x, int width, int height)
{
    if (x->shm.attached && x->shm.image != NULL && x->shm.width == width &&
        x->shm.height == height) {
        return true;
    }
    /* Replace any cached segment of a different size or target. */
    if (x->shm.image != NULL) {
        if (x->shm.attached) {
            sd_xtrap_t trap;
            sd_x11_trap_begin(&trap);
            (void)XShmDetach(x->dpy, &x->shm.info);
            (void)sd_x11_trap_end(x->dpy, &trap);
        }
        XDestroyImage(x->shm.image);
        if (x->shm.info.shmaddr != NULL && x->shm.info.shmaddr != (char *)-1) {
            (void)shmdt(x->shm.info.shmaddr);
        }
        memset(&x->shm, 0, sizeof(x->shm));
    }

    XShmSegmentInfo info;
    memset(&info, 0, sizeof(info));
    XImage *image = XShmCreateImage(x->dpy, x->visual, (unsigned int)x->depth, ZPixmap, NULL, &info,
                                    (unsigned int)width, (unsigned int)height);
    if (image == NULL) {
        return false;
    }

    size_t size = (size_t)image->bytes_per_line * (size_t)height;
    if (size == 0 || size > (size_t)INT32_MAX) {
        XDestroyImage(image);
        return false;
    }
    info.shmid = shmget(IPC_PRIVATE, size, IPC_CREAT | 0600);
    if (info.shmid < 0) {
        XDestroyImage(image);
        return false;
    }
    info.shmaddr = shmat(info.shmid, NULL, 0);
    if (info.shmaddr == (char *)-1) {
        (void)shmctl(info.shmid, IPC_RMID, NULL);
        XDestroyImage(image);
        return false;
    }
    info.readOnly = False;
    image->data = info.shmaddr;

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    Bool attached = XShmAttach(x->dpy, &info);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (!attached || occurred) {
        XDestroyImage(image);
        (void)shmdt(info.shmaddr);
        (void)shmctl(info.shmid, IPC_RMID, NULL);
        return false;
    }

    /* Mark the segment for removal now. It lives until the last detach. */
    (void)shmctl(info.shmid, IPC_RMID, NULL);

    x->shm.attached = true;
    x->shm.info = info;
    x->shm.image = image;
    x->shm.width = width;
    x->shm.height = height;
    return true;
}

int sd_x11_capture_region(sd_context_t *ctx, int x_off, int y_off, int width, int height,
                          sd_image_t *out, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    if (width <= 0 || height <= 0) {
        sd_error_set(err, SD_ECODE_INVALID_REGION, "Capture width and height must be positive.");
        return SD_ERR;
    }
    if ((uint64_t)width * (uint64_t)height > SD_MAX_CAPTURE_PIXELS) {
        sd_error_set(err, SD_ECODE_IMAGE_TOO_LARGE,
                     "Requested capture is too large (%dx%d pixels).", width, height);
        return SD_ERR;
    }
    int screen_w = DisplayWidth(x->dpy, x->screen);
    int screen_h = DisplayHeight(x->dpy, x->screen);
    if (x_off < 0 || y_off < 0 || (long long)x_off + width > screen_w ||
        (long long)y_off + height > screen_h) {
        sd_error_set(err, SD_ECODE_INVALID_REGION,
                     "Capture region (%d,%d %dx%d) is outside the virtual desktop (%dx%d).", x_off,
                     y_off, width, height, screen_w, screen_h);
        return SD_ERR;
    }

    if (x->has_shm && shm_ensure(x, width, height)) {
        sd_xtrap_t trap;
        sd_x11_trap_begin(&trap);
        Bool ok = XShmGetImage(x->dpy, x->root, x->shm.image, x_off, y_off, AllPlanes);
        int occurred = sd_x11_trap_end(x->dpy, &trap);
        if (ok && !occurred) {
            return ximage_to_image(x->shm.image, out, err);
        }
        SD_LOGD("XShmGetImage failed (%s); falling back to XGetImage",
                occurred ? sd_x11_error_name(trap.error_code) : "no image");
        sd_x11_capture_cleanup(ctx);
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    XImage *image = XGetImage(x->dpy, x->root, x_off, y_off, (unsigned int)width,
                              (unsigned int)height, AllPlanes, ZPixmap);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (image == NULL || occurred) {
        sd_error_set(err, SD_ECODE_SCREENSHOT_FAILED,
                     "XGetImage failed for region (%d,%d %dx%d): %s (code %d).", x_off, y_off,
                     width, height, sd_x11_error_name(trap.error_code), trap.error_code);
        if (image != NULL) {
            XDestroyImage(image);
        }
        return SD_ERR;
    }
    int rc = ximage_to_image(image, out, err);
    XDestroyImage(image);
    return rc;
}

int sd_x11_capture_window(sd_context_t *ctx, unsigned long window, sd_image_t *out,
                          sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    Window win = (Window)window;

    sd_xtrap_t trap;
    XWindowAttributes attrs;
    sd_x11_trap_begin(&trap);
    Status ok = XGetWindowAttributes(x->dpy, win, &attrs);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (!ok || occurred) {
        if (occurred && trap.error_code == BadWindow) {
            sd_error_set(err, SD_ECODE_WINDOW_NOT_FOUND, "Window 0x%lx does not exist.", window);
        } else {
            sd_x11_error_from_trap(err, &trap, SD_ECODE_SCREENSHOT_FAILED,
                                   "XGetWindowAttributes (capture)");
        }
        return SD_ERR;
    }
    if (attrs.map_state != IsViewable) {
        sd_error_set(err, SD_ECODE_WINDOW_NOT_VIEWABLE,
                     "Window 0x%lx is not viewable (it may be minimized or hidden).", window);
        return SD_ERR;
    }
    int width = attrs.width;
    int height = attrs.height;
    if (width <= 0 || height <= 0) {
        sd_error_set(err, SD_ECODE_SCREENSHOT_FAILED, "Window 0x%lx has no drawable area.", window);
        return SD_ERR;
    }
    if ((uint64_t)width * (uint64_t)height > SD_MAX_CAPTURE_PIXELS) {
        sd_error_set(err, SD_ECODE_IMAGE_TOO_LARGE,
                     "Window capture is too large (%dx%d pixels).", width, height);
        return SD_ERR;
    }

    /* Visible pixels of the window itself (works for unobscured windows). */
    sd_xtrap_t get_trap;
    sd_x11_trap_begin(&get_trap);
    XImage *image = XGetImage(x->dpy, win, 0, 0, (unsigned int)width, (unsigned int)height,
                              AllPlanes, ZPixmap);
    int get_occurred = sd_x11_trap_end(x->dpy, &get_trap);
    if (image != NULL && !get_occurred) {
        int rc = ximage_to_image(image, out, err);
        XDestroyImage(image);
        return rc;
    }
    if (image != NULL) {
        XDestroyImage(image);
    }

    /* Fallback for obscured or composited windows: the window's off-screen pixmap. */
    if (x->has_composite && attrs.class == InputOutput) {
        sd_xtrap_t name_trap;
        sd_x11_trap_begin(&name_trap);
        Pixmap pixmap = XCompositeNameWindowPixmap(x->dpy, win);
        int name_occurred = sd_x11_trap_end(x->dpy, &name_trap);
        if (!name_occurred && pixmap != None) {
            sd_xtrap_t pix_trap;
            sd_x11_trap_begin(&pix_trap);
            XImage *pix_image = XGetImage(x->dpy, pixmap, 0, 0, (unsigned int)width,
                                          (unsigned int)height, AllPlanes, ZPixmap);
            int pix_occurred = sd_x11_trap_end(x->dpy, &pix_trap);

            sd_xtrap_t free_trap;
            sd_x11_trap_begin(&free_trap);
            XFreePixmap(x->dpy, pixmap);
            (void)sd_x11_trap_end(x->dpy, &free_trap);

            if (!pix_occurred && pix_image != NULL) {
                int rc = ximage_to_image(pix_image, out, err);
                XDestroyImage(pix_image);
                return rc;
            }
            if (pix_image != NULL) {
                XDestroyImage(pix_image);
            }
        }
    }

    sd_error_set(err, SD_ECODE_SCREENSHOT_FAILED,
                 "Cannot capture window 0x%lx. It may be obscured, partially off-screen, or "
                 "not composited (X11 error %s, code %d).",
                 window, sd_x11_error_name(get_trap.error_code), get_trap.error_code);
    return SD_ERR;
}
