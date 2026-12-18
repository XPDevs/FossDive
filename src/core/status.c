#include "actions.h"

#include <stdlib.h>
#include <string.h>

static bool env_nonempty(const char *name)
{
    const char *value = getenv(name);
    return value != NULL && value[0] != '\0';
}

static const char *session_type_env(void)
{
    const char *type = getenv("XDG_SESSION_TYPE");
    return (type != NULL && type[0] != '\0') ? type : "unknown";
}

static bool env_indicates_wayland(void)
{
    const char *type = getenv("XDG_SESSION_TYPE");
    if (type != NULL && type[0] != '\0') {
        return sd_strcasecmp_ascii(type, "wayland") == 0;
    }
    return env_nonempty("WAYLAND_DISPLAY");
}

void sd_attach_warnings(sd_context_t *ctx, sd_response_t *resp)
{
    if (ctx != NULL && ctx->xwayland) {
        sd_response_add_warning(resp,
                                "XWayland compatibility mode: X11 input reaches X11/XWayland "
                                "applications only, and screenshots may omit native Wayland "
                                "surfaces.");
    }
}

int sd_status_build(sd_context_t *ctx, const sd_config_t *cfg, json_object *session_obj,
                    json_object *id, sd_response_t *resp)
{
    sd_response_init(resp, "status", true, id);
    sd_response_add_string(resp, "name", FOSSDIVE_NAME);
    sd_response_add_string(resp, "version", FOSSDIVE_VERSION);

    const char *requested = cfg->backend;
    const char *active = ctx != NULL ? sd_context_backend_name(ctx) : "none";
    const char *display = getenv("DISPLAY");
    bool wants_wayland = strcmp(requested, "wayland") == 0 ||
                         (strcmp(requested, "auto") == 0 && !env_nonempty("DISPLAY") &&
                          env_indicates_wayland());
    bool xwayland = ctx != NULL ? ctx->xwayland
                                : (!wants_wayland && env_indicates_wayland());

    json_object *backend = json_object_new_object();
    json_object_object_add(backend, "requested", sd_json_string(requested));
    json_object_object_add(backend, "active", sd_json_string(active));
    json_object_object_add(backend, "available", json_object_new_boolean(ctx != NULL));
    if (display != NULL && display[0] != '\0') {
        json_object_object_add(backend, "display", sd_json_string(display));
    } else {
        json_object_object_add(backend, "display", NULL);
    }
    const char *wayland_display = getenv("WAYLAND_DISPLAY");
    if (wayland_display != NULL && wayland_display[0] != '\0') {
        json_object_object_add(backend, "wayland_display", sd_json_string(wayland_display));
    }
    json_object_object_add(backend, "session_type", sd_json_string(session_type_env()));
    json_object_object_add(backend, "xwayland", json_object_new_boolean(xwayland));
    if (ctx == NULL) {
        const char *reason = NULL;
        if (wants_wayland) {
            reason = sd_backend_wayland_available()
                         ? "The Wayland backend could not connect to the desktop portal. Check that "
                           "the session bus and xdg-desktop-portal are running."
                         : "The Wayland backend is not available in this build. Install libdbus-1 "
                           "development files and rebuild, or use an X11 session.";
        } else if (!env_nonempty("DISPLAY")) {
            reason = "DISPLAY is not set; no X11 display is available.";
        } else {
            reason = "The desktop backend is not connected. The X server may not be reachable.";
        }
        json_object_object_add(backend, "reason", sd_json_string(reason));
    }
    sd_response_add_json(resp, "backend", backend);

    uint32_t caps = ctx != NULL ? ctx->capabilities : 0;
    json_object *capabilities = json_object_new_object();
    json_object_object_add(capabilities, "screenshot",
                           json_object_new_boolean((caps & SD_CAP_SCREENSHOT) != 0));
    json_object_object_add(capabilities, "input",
                           json_object_new_boolean((caps & SD_CAP_INPUT) != 0));
    json_object_object_add(capabilities, "relative_mouse",
                           json_object_new_boolean((caps & SD_CAP_RELATIVE_MOUSE) != 0));
    json_object_object_add(capabilities, "window_info",
                           json_object_new_boolean((caps & SD_CAP_WINDOW_INFO) != 0));
    json_object_object_add(capabilities, "window_control",
                           json_object_new_boolean((caps & SD_CAP_WINDOW_CONTROL) != 0));
    json_object_object_add(capabilities, "window_close",
                           json_object_new_boolean((caps & SD_CAP_WINDOW_CLOSE) != 0));
    json_object_object_add(capabilities, "virtual_cursor",
                           json_object_new_boolean((caps & SD_CAP_VIRTUAL_CURSOR) != 0));
    json_object_object_add(capabilities, "permission_prompt",
                           json_object_new_boolean((caps & SD_CAP_PERMISSION_PROMPT) != 0));
    json_object_object_add(capabilities, "clipboard",
                           json_object_new_boolean((caps & SD_CAP_CLIPBOARD) != 0));
    json_object_object_add(capabilities, "workspaces",
                           json_object_new_boolean((caps & SD_CAP_WORKSPACES) != 0));
    json_object_object_add(capabilities, "launch", json_object_new_boolean(cfg->allow_launch));
    sd_response_add_json(resp, "capabilities", capabilities);

    bool effective_virtual_cursor = ctx != NULL ? ctx->config.virtual_cursor : cfg->virtual_cursor;
    json_object *permissions = json_object_new_object();
    json_object_object_add(permissions, "input", json_object_new_boolean(cfg->allow_input));
    json_object_object_add(permissions, "window_control",
                           json_object_new_boolean(cfg->allow_window_control));
    json_object_object_add(permissions, "window_close", json_object_new_boolean(cfg->allow_close));
    json_object_object_add(permissions, "require_confirmation_close",
                           json_object_new_boolean(cfg->require_confirmation_close));
    json_object_object_add(permissions, "virtual_cursor",
                           json_object_new_boolean(effective_virtual_cursor));
    json_object_object_add(permissions, "permission_prompt",
                           json_object_new_boolean(ctx != NULL &&
                                                   (ctx->capabilities & SD_CAP_PERMISSION_PROMPT) != 0));
    json_object_object_add(permissions, "policy", sd_json_string(cfg->permission_policy));
    json_object_object_add(permissions, "allow_windows",
                           sd_json_string(cfg->permission_allow_windows));
    json_object_object_add(permissions, "deny_windows",
                           sd_json_string(cfg->permission_deny_windows));
    json_object_object_add(permissions, "audit_log", sd_json_string(cfg->audit_log));
    json_object_object_add(permissions, "launch", json_object_new_boolean(cfg->allow_launch));
    sd_response_add_json(resp, "permissions", permissions);

    if (ctx != NULL) {
        sd_error_t local;
        sd_error_clear(&local);
        (void)sd_context_refresh_displays(ctx, &local);
    }

    sd_response_add_json(resp, "displays", ctx != NULL ? sd_displays_json(&ctx->displays)
                                                       : json_object_new_array());
    sd_response_add_json(resp, "virtual_desktop", sd_virtual_desktop_json(ctx != NULL ? &ctx->displays : NULL));

    json_object *session = session_obj != NULL ? session_obj : json_object_new_object();
    sd_response_add_json(resp, "session", session);

    json_object *config = json_object_new_object();
    json_object_object_add(config, "screenshot_format", sd_json_string(cfg->screenshot_format));
    json_object_object_add(config, "screenshot_dir", sd_json_string(cfg->screenshot_dir));
    json_object_object_add(config, "screenshot_quality", json_object_new_int(cfg->screenshot_quality));
    json_object_object_add(config, "png_compression", json_object_new_int(cfg->png_compression));
    json_object_object_add(config, "screenshot_max_width", json_object_new_int(cfg->screenshot_max_width));
    json_object_object_add(config, "screenshot_max_height", json_object_new_int(cfg->screenshot_max_height));
    json_object_object_add(config, "action_timeout_ms", json_object_new_int(cfg->action_timeout_ms));
    json_object_object_add(config, "session_timeout_seconds", json_object_new_int(cfg->session_timeout_seconds));
    json_object_object_add(config, "session_idle_timeout_seconds",
                           json_object_new_int(cfg->session_idle_timeout_seconds));
    json_object_object_add(config, "max_actions", json_object_new_int(cfg->max_actions));
    json_object_object_add(config, "max_text_length", json_object_new_int(cfg->max_text_length));
    json_object_object_add(config, "typing_delay_ms", json_object_new_int(cfg->typing_delay_ms));
    json_object_object_add(config, "mouse_drag_duration_ms",
                           json_object_new_int(cfg->mouse_drag_duration_ms));
    json_object_object_add(config, "virtual_cursor", json_object_new_boolean(effective_virtual_cursor));
    json_object_object_add(config, "virtual_cursor_idle_ms",
                           json_object_new_int(cfg->virtual_cursor_idle_ms));
    json_object_object_add(config, "cursor_asset", sd_json_string(cfg->cursor_asset));
    json_object_object_add(config, "permission_keywords", sd_json_string(cfg->permission_keywords));
    json_object_object_add(config, "permission_policy", sd_json_string(cfg->permission_policy));
    json_object_object_add(config, "permission_allow_windows",
                           sd_json_string(cfg->permission_allow_windows));
    json_object_object_add(config, "permission_deny_windows",
                           sd_json_string(cfg->permission_deny_windows));
    json_object_object_add(config, "permission_timeout_seconds",
                           json_object_new_int(cfg->permission_timeout_seconds));
    json_object_object_add(config, "audit_log", sd_json_string(cfg->audit_log));
    json_object_object_add(config, "allow_launch", json_object_new_boolean(cfg->allow_launch));
    json_object_object_add(config, "log_level", sd_json_string(cfg->log_level));
    sd_response_add_json(resp, "config", config);
    return SD_OK;
}
