#include <stdio.h>

#include "internal.h"

/*
 * Resolve a capture request to a source rectangle in virtual desktop
 * coordinates (or a window id). Assumes displays are already refreshed.
 */
int sd_screen_resolve_target(sd_context_t *ctx, const sd_capture_request_t *request,
                             sd_capture_target_kind_t *kind, int *x, int *y, int *width,
                             int *height, char *label, size_t label_size, sd_error_t *err)
{
    const sd_displays_t *displays = sd_context_displays(ctx);
    *kind = request->target;
    *x = 0;
    *y = 0;
    *width = 0;
    *height = 0;
    label[0] = '\0';

    switch (request->target) {
    case SD_CAPTURE_DESKTOP:
        if (displays == NULL || !ctx->displays_ready) {
            sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "Display information is not available.");
            return SD_ERR;
        }
        *x = displays->x;
        *y = displays->y;
        *width = displays->width;
        *height = displays->height;
        (void)sd_strlcpy(label, "desktop", label_size);
        return SD_OK;

    case SD_CAPTURE_DISPLAY: {
        const sd_display_info_t *display = sd_displays_find(displays, request->display_id);
        if (display == NULL) {
            sd_error_set(err, SD_ECODE_INVALID_DISPLAY,
                         "Display id %d does not exist. Use screen_info to list display ids.",
                         request->display_id);
            return SD_ERR;
        }
        *x = display->x;
        *y = display->y;
        *width = display->width;
        *height = display->height;
        (void)snprintf(label, label_size, "display:%d", display->id);
        return SD_OK;
    }

    case SD_CAPTURE_REGION:
        if (request->region_w <= 0 || request->region_h <= 0) {
            sd_error_set(err, SD_ECODE_INVALID_REGION,
                         "Region width and height must be positive.");
            return SD_ERR;
        }
        if (displays == NULL ||
            !sd_displays_contains_rect(displays, request->region_x, request->region_y,
                                       request->region_w, request->region_h)) {
            sd_error_set(err, SD_ECODE_INVALID_REGION,
                         "Region (%d,%d %dx%d) is outside the virtual desktop (%dx%d).",
                         request->region_x, request->region_y, request->region_w,
                         request->region_h, displays != NULL ? displays->width : 0,
                         displays != NULL ? displays->height : 0);
            return SD_ERR;
        }
        *x = request->region_x;
        *y = request->region_y;
        *width = request->region_w;
        *height = request->region_h;
        (void)snprintf(label, label_size, "region:%d,%d,%d,%d", *x, *y, *width, *height);
        return SD_OK;

    case SD_CAPTURE_WINDOW:
        if (request->window_id == 0 || request->window_id > 0xFFFFFFFFUL) {
            sd_error_set(err, SD_ECODE_INVALID_WINDOW_ID,
                         "Window id must be a non-zero 32-bit XID.");
            return SD_ERR;
        }
        (void)snprintf(label, label_size, "window:0x%lx", request->window_id);
        return SD_OK;

    default:
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Unknown screenshot target type.");
        return SD_ERR;
    }
}
