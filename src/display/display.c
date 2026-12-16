#include "fossdive/display.h"

#include <stdlib.h>
#include <string.h>

#include "internal.h"

void sd_displays_init(sd_displays_t *displays)
{
    if (displays != NULL) {
        memset(displays, 0, sizeof(*displays));
        displays->scale = 1.0;
    }
}

void sd_displays_free(sd_displays_t *displays)
{
    if (displays == NULL) {
        return;
    }
    free(displays->items);
    sd_displays_init(displays);
}

int sd_context_refresh_displays(sd_context_t *ctx, sd_error_t *err)
{
    if (ctx == NULL || ctx->ops == NULL || ctx->ops->get_displays == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Display query is not available.");
        return SD_ERR;
    }

    sd_displays_t fresh;
    sd_displays_init(&fresh);
    if (ctx->ops->get_displays(ctx, &fresh, err) != SD_OK) {
        sd_displays_free(&fresh);
        return SD_ERR;
    }
    if (fresh.count == 0 || fresh.items == NULL || fresh.width <= 0 || fresh.height <= 0) {
        sd_displays_free(&fresh);
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X server reported no usable displays.");
        return SD_ERR;
    }

    sd_displays_free(&ctx->displays);
    ctx->displays = fresh;
    ctx->displays_ready = true;
    return SD_OK;
}

const sd_displays_t *sd_context_displays(const sd_context_t *ctx)
{
    if (ctx == NULL) {
        return NULL;
    }
    return &ctx->displays;
}

const sd_display_info_t *sd_displays_find(const sd_displays_t *displays, int id)
{
    if (displays == NULL || displays->items == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < displays->count; i++) {
        if (displays->items[i].id == id) {
            return &displays->items[i];
        }
    }
    return NULL;
}

const sd_display_info_t *sd_displays_primary(const sd_displays_t *displays)
{
    if (displays == NULL || displays->items == NULL || displays->count == 0) {
        return NULL;
    }
    for (size_t i = 0; i < displays->count; i++) {
        if (displays->items[i].primary) {
            return &displays->items[i];
        }
    }
    return &displays->items[0];
}

bool sd_displays_contains_point(const sd_displays_t *displays, int x, int y)
{
    return sd_displays_display_at_point(displays, x, y) >= 0;
}

int sd_displays_display_at_point(const sd_displays_t *displays, int x, int y)
{
    if (displays == NULL || displays->items == NULL) {
        return -1;
    }
    for (size_t i = 0; i < displays->count; i++) {
        const sd_display_info_t *d = &displays->items[i];
        if (x >= d->x && y >= d->y && (long long)x < (long long)d->x + d->width &&
            (long long)y < (long long)d->y + d->height) {
            return d->id;
        }
    }
    return -1;
}

bool sd_displays_contains_rect(const sd_displays_t *displays, int x, int y, int width, int height)
{
    if (displays == NULL || width <= 0 || height <= 0) {
        return false;
    }
    long long left = x;
    long long top = y;
    long long right = left + width;
    long long bottom = top + height;
    long long dleft = displays->x;
    long long dtop = displays->y;
    long long dright = dleft + displays->width;
    long long dbottom = dtop + displays->height;
    return left >= dleft && top >= dtop && right <= dright && bottom <= dbottom;
}
