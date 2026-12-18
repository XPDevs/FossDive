#include "../internal.h"

#include <stdlib.h>
#include <string.h>

static bool env_set(const char *name)
{
    const char *value = getenv(name);
    return value != NULL && value[0] != '\0';
}

const sd_backend_ops_t *sd_backend_select(const char *requested, sd_error_t *err)
{
    const char *choice = (requested != NULL && requested[0] != '\0') ? requested : "auto";

    if (strcmp(choice, "wayland") == 0) {
        const sd_backend_ops_t *wayland = sd_backend_wayland();
        if (wayland == NULL) {
            sd_error_set(err, SD_ECODE_BACKEND_UNAVAILABLE,
                         "The Wayland backend is not available in this build. Install libdbus-1 "
                         "development files and rebuild, or use an X11 session.");
            return NULL;
        }
        return wayland;
    }
    if (strcmp(choice, "x11") == 0) {
        if (!env_set("DISPLAY")) {
            sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE,
                         "DISPLAY is not set. The X11 backend needs a running X server.");
            return NULL;
        }
        return sd_backend_x11();
    }
    if (strcmp(choice, "auto") != 0) {
        sd_error_set(err, SD_ECODE_BACKEND_UNAVAILABLE,
                     "Unknown backend '%s'. Use auto, x11 or wayland.", choice);
        return NULL;
    }

    if (env_set("DISPLAY")) {
        return sd_backend_x11();
    }
    if (env_set("WAYLAND_DISPLAY") || env_set("XDG_SESSION_TYPE")) {
        const char *type = getenv("XDG_SESSION_TYPE");
        if ((type != NULL && sd_strcasecmp_ascii(type, "wayland") == 0) || env_set("WAYLAND_DISPLAY")) {
            const sd_backend_ops_t *wayland = sd_backend_wayland();
            if (wayland != NULL) {
                return wayland;
            }
            sd_error_set(err, SD_ECODE_BACKEND_UNAVAILABLE,
                         "A native Wayland session was detected and DISPLAY is not set. The "
                         "Wayland backend is not available in this build (install libdbus-1 "
                         "development files and rebuild), or start an X11 session.");
            return NULL;
        }
    }
    sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE,
                 "DISPLAY is not set. Start an X11 session or set DISPLAY to a running X server.");
    return NULL;
}

static void detect_session(sd_context_t *ctx)
{
    const char *type = getenv("XDG_SESSION_TYPE");
    if (type != NULL && type[0] != '\0') {
        (void)sd_strlcpy(ctx->session_type, type, sizeof(ctx->session_type));
    } else {
        (void)sd_strlcpy(ctx->session_type, "unknown", sizeof(ctx->session_type));
    }

    bool explicit_wayland = type != NULL && sd_strcasecmp_ascii(type, "wayland") == 0;
    bool unknown_with_wayland_display =
        (type == NULL || type[0] == '\0') && env_set("WAYLAND_DISPLAY");
    ctx->xwayland = explicit_wayland || unknown_with_wayland_display;
    if (ctx->ops != NULL && ctx->ops->name != NULL && strcmp(ctx->ops->name, "wayland") == 0) {
        /* The native portal backend is not XWayland compatibility mode. */
        ctx->xwayland = false;
    }
}

int sd_context_open(const sd_config_t *config, sd_context_t **out, sd_error_t *err)
{
    if (out != NULL) {
        *out = NULL;
    }
    if (config == NULL || out == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Invalid context arguments.");
        return SD_ERR;
    }

    const sd_backend_ops_t *ops = sd_backend_select(config->backend, err);
    if (ops == NULL) {
        return SD_ERR;
    }

    sd_context_t *ctx = sd_calloc(1, sizeof(*ctx));
    ctx->config = *config;
    ctx->ops = ops;
    ctx->capabilities = ops->capabilities;
    detect_session(ctx);

    if (ops->open(ctx, err) != SD_OK) {
        if (ctx->displays.items != NULL) {
            sd_displays_free(&ctx->displays);
        }
        free(ctx);
        return SD_ERR;
    }

    if (ctx->config.virtual_cursor) {
        if ((ctx->capabilities & SD_CAP_VIRTUAL_CURSOR) != 0) {
            sd_error_t vc_err;
            sd_error_clear(&vc_err);
            if (sd_virtual_cursor_set_enabled(ctx, true, &vc_err) != SD_OK) {
                sd_error_copy(err, &vc_err);
                if (ops->close != NULL) {
                    ops->close(ctx);
                }
                if (ctx->displays.items != NULL) {
                    sd_displays_free(&ctx->displays);
                }
                free(ctx);
                return SD_ERR;
            }
        } else {
            SD_LOGW("The %s backend does not support the virtual cursor; continuing without it.",
                    ops->name != NULL ? ops->name : "selected");
            ctx->virtual_cursor = false;
            ctx->config.virtual_cursor = false;
        }
    }

    *out = ctx;
    return SD_OK;
}

void sd_context_close(sd_context_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    if (ctx->virtual_cursor) {
        sd_context_release_all_inputs(ctx);
    }
    if (ctx->ops != NULL && ctx->ops->close != NULL) {
        ctx->ops->close(ctx);
    }
    sd_displays_free(&ctx->displays);
    free(ctx);
}

const sd_config_t *sd_context_config(const sd_context_t *ctx)
{
    return ctx != NULL ? &ctx->config : NULL;
}

const char *sd_context_backend_name(const sd_context_t *ctx)
{
    if (ctx == NULL || ctx->ops == NULL || ctx->ops->name == NULL) {
        return "none";
    }
    return ctx->ops->name;
}

uint32_t sd_context_capabilities(const sd_context_t *ctx)
{
    return ctx != NULL ? ctx->capabilities : 0;
}

bool sd_context_is_xwayland(const sd_context_t *ctx)
{
    return ctx != NULL && ctx->xwayland;
}

void sd_context_release_all_inputs(sd_context_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    sd_mouse_release_all(ctx);
    sd_keyboard_release_all(ctx);
}
