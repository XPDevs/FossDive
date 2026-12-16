/*
 * FossDive -- agent-owned virtual cursor.
 *
 * When the virtual cursor is enabled, mouse actions use this cursor instead of
 * the user's real pointer. The cursor has a visible on-screen arrow and halo
 * drawn by the backend, while the user keeps their own pointer and keyboard.
 *
 * The cursor is shown only while the agent uses it: enabling the virtual
 * cursor does not map any overlay window. The overlay appears on the first
 * move or click, and the session hides it again after the configured idle time.
 */
#include "internal.h"

#include <string.h>

static bool virtual_point_valid(sd_context_t *ctx, int x, int y, sd_error_t *err)
{
    if (sd_context_refresh_displays(ctx, err) != SD_OK) {
        return false;
    }
    if (!sd_displays_contains_point(&ctx->displays, x, y)) {
        sd_error_set(err, SD_ECODE_INVALID_COORDINATES,
                     "Coordinates (%d, %d) are outside the active displays.", x, y);
        return false;
    }
    return true;
}

int sd_virtual_cursor_hide(sd_context_t *ctx)
{
    if (ctx == NULL || ctx->ops == NULL) {
        return SD_ERR;
    }
    int rc = SD_OK;
    if (ctx->virtual_cursor_visible && ctx->ops->overlay_show != NULL) {
        sd_error_t local;
        sd_error_clear(&local);
        rc = ctx->ops->overlay_show(ctx, false, 0, 0, &local);
    }
    ctx->virtual_cursor_visible = false;
    return rc;
}

void sd_virtual_cursor_touch(sd_context_t *ctx)
{
    if (ctx == NULL || ctx->ops == NULL || !ctx->virtual_cursor) {
        return;
    }
    ctx->virtual_last_use_ms = sd_now_ms();
    if (ctx->virtual_cursor_visible) {
        return;
    }
    if (ctx->ops->overlay_show == NULL) {
        return;
    }
    sd_error_t local;
    sd_error_clear(&local);
    if (ctx->ops->overlay_show(ctx, true, ctx->virtual_x, ctx->virtual_y, &local) == SD_OK) {
        ctx->virtual_cursor_visible = true;
    } else {
        SD_LOGW("Cannot show the agent cursor: %s", local.message);
    }
}

int sd_virtual_cursor_set_enabled(sd_context_t *ctx, bool enabled, sd_error_t *err)
{
    if (ctx == NULL || ctx->ops == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No runtime context.");
        return SD_ERR;
    }
    if (!enabled) {
        if (ctx->virtual_cursor) {
            sd_context_release_all_inputs(ctx);
            (void)sd_virtual_cursor_hide(ctx);
        }
        ctx->virtual_cursor = false;
        ctx->virtual_cursor_visible = false;
        return SD_OK;
    }

    if ((ctx->capabilities & SD_CAP_VIRTUAL_CURSOR) == 0 || ctx->ops->overlay_show == NULL ||
        ctx->ops->overlay_move == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "The virtual cursor is not supported on this backend. It needs X11 with the "
                     "SHAPE extension.");
        return SD_ERR;
    }

    if (!ctx->virtual_cursor) {
        int rx = 0;
        int ry = 0;
        int screen = 0;
        if (ctx->ops->cursor_get(ctx, &rx, &ry, &screen, err) != SD_OK) {
            return SD_ERR;
        }
        if (sd_context_refresh_displays(ctx, err) != SD_OK) {
            return SD_ERR;
        }
        if (!sd_displays_contains_point(&ctx->displays, rx, ry) && ctx->displays.count > 0) {
            const sd_display_info_t *d = &ctx->displays.items[0];
            rx = d->x + d->width / 2;
            ry = d->y + d->height / 2;
        }
        ctx->virtual_x = rx;
        ctx->virtual_y = ry;
    }

    /* Enabling makes the cursor ready to use; it appears on the first move or click. */
    ctx->virtual_cursor = true;
    ctx->virtual_cursor_visible = false;
    ctx->virtual_last_use_ms = sd_now_ms();
    return SD_OK;
}

int sd_virtual_cursor_move_to(sd_context_t *ctx, int x, int y, sd_error_t *err)
{
    if (ctx == NULL || ctx->ops == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No runtime context.");
        return SD_ERR;
    }
    if (!virtual_point_valid(ctx, x, y, err)) {
        return SD_ERR;
    }
    if (ctx->virtual_cursor) {
        if (!ctx->virtual_cursor_visible && ctx->ops->overlay_show != NULL) {
            if (ctx->ops->overlay_show(ctx, true, ctx->virtual_x, ctx->virtual_y, err) != SD_OK) {
                return SD_ERR;
            }
            ctx->virtual_cursor_visible = true;
        }
        ctx->virtual_x = x;
        ctx->virtual_y = y;
        if (ctx->ops->overlay_move != NULL) {
            if (ctx->ops->overlay_move(ctx, x, y, err) != SD_OK) {
                return SD_ERR;
            }
        }
        ctx->virtual_last_use_ms = sd_now_ms();
    } else {
        ctx->virtual_x = x;
        ctx->virtual_y = y;
    }
    return SD_OK;
}
