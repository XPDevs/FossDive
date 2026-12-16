#include "fossdive/keyboard.h"

#include <string.h>

#include "internal.h"

static int keyboard_ready(sd_context_t *ctx, sd_error_t *err)
{
    if (ctx == NULL || ctx->ops == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No runtime context.");
        return SD_ERR;
    }
    if (!ctx->config.allow_input) {
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "Input control is disabled by configuration (allow_input=false).");
        return SD_ERR;
    }
    if ((ctx->capabilities & SD_CAP_INPUT) == 0 || ctx->ops->type_text == NULL ||
        ctx->ops->key_tap == NULL || ctx->ops->key_hold == NULL ||
        ctx->ops->key_release == NULL || ctx->ops->hotkey == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Keyboard input injection is not available on this backend.");
        return SD_ERR;
    }
    return SD_OK;
}

int sd_keyboard_type(sd_context_t *ctx, const char *text, sd_error_t *err)
{
    if (keyboard_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (text == NULL) {
        text = "";
    }
    size_t length = strlen(text);
    if (length > (size_t)ctx->config.max_text_length) {
        sd_error_set(err, SD_ECODE_INVALID_TEXT,
                     "Text is %zu bytes; the max_text_length limit is %d bytes.", length,
                     ctx->config.max_text_length);
        return SD_ERR;
    }
    if (!sd_utf8_validate(text, length)) {
        sd_error_set(err, SD_ECODE_INVALID_TEXT, "Text is not valid UTF-8.");
        return SD_ERR;
    }
    if (length == 0) {
        return SD_OK;
    }
    return ctx->ops->type_text(ctx, text, err);
}

int sd_keyboard_press(sd_context_t *ctx, const char *key, sd_error_t *err)
{
    if (keyboard_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (key == NULL || key[0] == '\0') {
        sd_error_set(err, SD_ECODE_INVALID_KEY, "Key name cannot be empty.");
        return SD_ERR;
    }
    return ctx->ops->key_tap(ctx, key, err);
}

int sd_keyboard_hold(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err)
{
    if (changed != NULL) {
        *changed = false;
    }
    if (keyboard_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (key == NULL || key[0] == '\0') {
        sd_error_set(err, SD_ECODE_INVALID_KEY, "Key name cannot be empty.");
        return SD_ERR;
    }
    return ctx->ops->key_hold(ctx, key, changed, err);
}

int sd_keyboard_release(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err)
{
    if (changed != NULL) {
        *changed = false;
    }
    if (keyboard_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (key == NULL || key[0] == '\0') {
        sd_error_set(err, SD_ECODE_INVALID_KEY, "Key name cannot be empty.");
        return SD_ERR;
    }
    return ctx->ops->key_release(ctx, key, changed, err);
}

int sd_keyboard_hotkey(sd_context_t *ctx, const char *combo, sd_error_t *err)
{
    if (keyboard_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (combo == NULL || combo[0] == '\0') {
        sd_error_set(err, SD_ECODE_INVALID_KEY_COMBO, "Key combination cannot be empty.");
        return SD_ERR;
    }
    return ctx->ops->hotkey(ctx, combo, err);
}

void sd_keyboard_release_all(sd_context_t *ctx)
{
    if (ctx != NULL && ctx->ops != NULL && ctx->ops->release_all_keys != NULL) {
        ctx->ops->release_all_keys(ctx);
    }
}
