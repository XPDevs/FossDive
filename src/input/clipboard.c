/*
 * FossDive -- public clipboard wrappers.
 */
#include "fossdive/clipboard.h"

#include <stdlib.h>
#include <string.h>

#include "internal.h"

void sd_clipboard_free(char *text)
{
    free(text);
}

static int clipboard_ready(sd_context_t *ctx, sd_error_t *err)
{
    if (ctx == NULL || ctx->ops == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No runtime context.");
        return SD_ERR;
    }
    if ((ctx->capabilities & SD_CAP_CLIPBOARD) == 0 || ctx->ops->clipboard_get == NULL ||
        ctx->ops->clipboard_set == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Clipboard access is not supported on this backend.");
        return SD_ERR;
    }
    return SD_OK;
}

int sd_clipboard_get(sd_context_t *ctx, char **text, sd_error_t *err)
{
    if (text == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No clipboard output pointer was provided.");
        return SD_ERR;
    }
    *text = NULL;
    if (clipboard_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    int rc = ctx->ops->clipboard_get(ctx, text, err);
    if (rc != SD_OK) {
        free(*text);
        *text = NULL;
    }
    return rc;
}

int sd_clipboard_set(sd_context_t *ctx, const char *text, sd_error_t *err)
{
    if (clipboard_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (text == NULL) {
        text = "";
    }
    size_t length = strlen(text);
    if (length > SD_CLIPBOARD_MAX_BYTES) {
        sd_error_set(err, SD_ECODE_INVALID_TEXT,
                     "Clipboard text is %zu bytes; the limit is %u bytes.", length,
                     SD_CLIPBOARD_MAX_BYTES);
        return SD_ERR;
    }
    if (!sd_utf8_validate(text, length)) {
        sd_error_set(err, SD_ECODE_INVALID_TEXT, "Clipboard text is not valid UTF-8.");
        return SD_ERR;
    }
    return ctx->ops->clipboard_set(ctx, text, err);
}
