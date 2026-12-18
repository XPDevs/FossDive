#include "fossdive/window.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

void sd_window_info_free(sd_window_info_t *info)
{
    if (info == NULL) {
        return;
    }
    free(info->title);
    free(info->class_name);
    memset(info, 0, sizeof(*info));
}

void sd_window_list_free(sd_window_list_t *list)
{
    if (list == NULL) {
        return;
    }
    for (size_t i = 0; i < list->count; i++) {
        sd_window_info_free(&list->items[i]);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
}

int sd_window_parse_id(const char *text, unsigned long *id)
{
    if (text == NULL || id == NULL) {
        return SD_ERR;
    }
    char buffer[64];
    if (strlen(text) >= sizeof(buffer)) {
        return SD_ERR;
    }
    (void)sd_strlcpy(buffer, text, sizeof(buffer));
    sd_trim(buffer);
    if (buffer[0] == '\0' || buffer[0] == '-' || buffer[0] == '+') {
        return SD_ERR;
    }
    errno = 0;
    char *end = NULL;
    int base = 0; /* decimal, or hexadecimal with 0x prefix */
    unsigned long value = strtoul(buffer, &end, base);
    if (errno != 0 || end == buffer || *end != '\0') {
        return SD_ERR;
    }
    if (value == 0 || value > 0xFFFFFFFFUL) {
        return SD_ERR;
    }
    *id = value;
    return SD_OK;
}

static int window_backend_ready(sd_context_t *ctx, sd_error_t *err)
{
    if (ctx == NULL || ctx->ops == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No runtime context.");
        return SD_ERR;
    }
    return SD_OK;
}

static int check_window_id(unsigned long id, sd_error_t *err)
{
    if (id == 0 || id > 0xFFFFFFFFUL) {
        sd_error_set(err, SD_ECODE_INVALID_WINDOW_ID,
                     "Window id must be a non-zero 32-bit XID.");
        return SD_ERR;
    }
    return SD_OK;
}

int sd_window_list(sd_context_t *ctx, sd_window_list_t *list, sd_error_t *err)
{
    if (list == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No window list was provided.");
        return SD_ERR;
    }
    memset(list, 0, sizeof(*list));
    if (window_backend_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->window_list == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Window listing is not supported.");
        return SD_ERR;
    }
    int rc = ctx->ops->window_list(ctx, list, err);
    if (rc != SD_OK) {
        sd_window_list_free(list);
    }
    return rc;
}

int sd_window_get(sd_context_t *ctx, unsigned long id, sd_window_info_t *info, sd_error_t *err)
{
    if (info == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No window info structure was provided.");
        return SD_ERR;
    }
    memset(info, 0, sizeof(*info));
    if (window_backend_ready(ctx, err) != SD_OK || check_window_id(id, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->window_get == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Window information is not supported.");
        return SD_ERR;
    }
    int rc = ctx->ops->window_get(ctx, id, info, err);
    if (rc != SD_OK) {
        sd_window_info_free(info);
    }
    return rc;
}

int sd_window_active(sd_context_t *ctx, sd_window_info_t *info, bool *has_window,
                     sd_error_t *err)
{
    if (info == NULL || has_window == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No output structure was provided.");
        return SD_ERR;
    }
    memset(info, 0, sizeof(*info));
    *has_window = false;
    if (window_backend_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->window_active == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Active-window detection is not supported.");
        return SD_ERR;
    }
    int rc = ctx->ops->window_active(ctx, info, has_window, err);
    if (rc != SD_OK) {
        sd_window_info_free(info);
        *has_window = false;
    }
    return rc;
}

int sd_window_focus(sd_context_t *ctx, unsigned long id, sd_error_t *err)
{
    if (window_backend_ready(ctx, err) != SD_OK || check_window_id(id, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->window_focus == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Window focus is not supported.");
        return SD_ERR;
    }
    return ctx->ops->window_focus(ctx, id, err);
}

int sd_window_move(sd_context_t *ctx, unsigned long id, int x, int y, sd_error_t *err)
{
    if (window_backend_ready(ctx, err) != SD_OK || check_window_id(id, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->window_move == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Moving windows is not supported.");
        return SD_ERR;
    }
    return ctx->ops->window_move(ctx, id, x, y, err);
}

int sd_window_resize(sd_context_t *ctx, unsigned long id, int width, int height, sd_error_t *err)
{
    if (window_backend_ready(ctx, err) != SD_OK || check_window_id(id, err) != SD_OK) {
        return SD_ERR;
    }
    if (width <= 0 || height <= 0 || width > SD_WINDOW_DIM_MAX || height > SD_WINDOW_DIM_MAX) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Window width and height must be between 1 and %d.", SD_WINDOW_DIM_MAX);
        return SD_ERR;
    }
    if (ctx->ops->window_resize == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Resizing windows is not supported.");
        return SD_ERR;
    }
    return ctx->ops->window_resize(ctx, id, width, height, err);
}

int sd_window_minimize(sd_context_t *ctx, unsigned long id, sd_error_t *err)
{
    if (window_backend_ready(ctx, err) != SD_OK || check_window_id(id, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->window_minimize == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Minimizing windows is not supported.");
        return SD_ERR;
    }
    return ctx->ops->window_minimize(ctx, id, err);
}

int sd_window_maximize(sd_context_t *ctx, unsigned long id, sd_error_t *err)
{
    if (window_backend_ready(ctx, err) != SD_OK || check_window_id(id, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->window_maximize == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Maximizing windows is not supported.");
        return SD_ERR;
    }
    return ctx->ops->window_maximize(ctx, id, err);
}

int sd_window_close(sd_context_t *ctx, unsigned long id, bool *closed, sd_error_t *err)
{
    if (closed != NULL) {
        *closed = false;
    }
    if (window_backend_ready(ctx, err) != SD_OK || check_window_id(id, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->window_close == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Closing windows is not supported.");
        return SD_ERR;
    }
    return ctx->ops->window_close(ctx, id, closed, err);
}

int sd_window_restore(sd_context_t *ctx, unsigned long id, sd_error_t *err)
{
    if (window_backend_ready(ctx, err) != SD_OK || check_window_id(id, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->window_restore == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Restoring windows is not supported.");
        return SD_ERR;
    }
    return ctx->ops->window_restore(ctx, id, err);
}

int sd_window_fullscreen(sd_context_t *ctx, unsigned long id, bool fullscreen, sd_error_t *err)
{
    if (window_backend_ready(ctx, err) != SD_OK || check_window_id(id, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->window_fullscreen == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Fullscreen control is not supported.");
        return SD_ERR;
    }
    return ctx->ops->window_fullscreen(ctx, id, fullscreen, err);
}

void sd_workspace_list_free(sd_workspace_list_t *list)
{
    if (list == NULL) {
        return;
    }
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].name);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->current = 0;
}

int sd_workspace_list(sd_context_t *ctx, sd_workspace_list_t *list, sd_error_t *err)
{
    if (list == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No workspace list was provided.");
        return SD_ERR;
    }
    memset(list, 0, sizeof(*list));
    if (window_backend_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->workspace_list == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Workspaces are not supported.");
        return SD_ERR;
    }
    int rc = ctx->ops->workspace_list(ctx, list, err);
    if (rc != SD_OK) {
        sd_workspace_list_free(list);
    }
    return rc;
}

int sd_workspace_switch(sd_context_t *ctx, int index, sd_error_t *err)
{
    if (window_backend_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (index < 0) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Workspace index cannot be negative.");
        return SD_ERR;
    }
    if (ctx->ops->workspace_switch == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Switching workspaces is not supported.");
        return SD_ERR;
    }
    return ctx->ops->workspace_switch(ctx, index, err);
}

int sd_window_move_to_workspace(sd_context_t *ctx, unsigned long id, int index, sd_error_t *err)
{
    if (window_backend_ready(ctx, err) != SD_OK || check_window_id(id, err) != SD_OK) {
        return SD_ERR;
    }
    if (index < 0) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Workspace index cannot be negative.");
        return SD_ERR;
    }
    if (ctx->ops->window_move_to_workspace == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Moving windows between workspaces is not supported.");
        return SD_ERR;
    }
    return ctx->ops->window_move_to_workspace(ctx, id, index, err);
}
