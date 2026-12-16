#include "actions.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

/* ------------------------------------------------------------------------- */
/* Parameter helpers                                                         */
/* ------------------------------------------------------------------------- */

static int validate_keys_ex(json_object *obj, const char *action, const char *const *allowed,
                            size_t allowed_count, bool skip_meta, sd_error_t *err)
{
    if (obj == NULL) {
        return SD_OK;
    }
    if (!json_object_is_type(obj, json_type_object)) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Parameters must be a JSON object.");
        return SD_ERR;
    }
    json_object_object_foreach(obj, key, value) {
        (void)value;
        if (skip_meta && (strcmp(key, "id") == 0 || strcmp(key, "action") == 0)) {
            continue;
        }
        bool known = false;
        for (size_t i = 0; i < allowed_count; i++) {
            if (strcmp(key, allowed[i]) == 0) {
                known = true;
                break;
            }
        }
        if (!known) {
            sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                         "Unknown field '%s' for action '%s'.", key, action);
            return SD_ERR;
        }
    }
    return SD_OK;
}

static int validate_keys(json_object *obj, const char *action, const char *const *allowed,
                         size_t allowed_count, sd_error_t *err)
{
    return validate_keys_ex(obj, action, allowed, allowed_count, true, err);
}

static int get_int_field(json_object *params, const char *key, bool required,
                         long long default_value, long long minimum, long long maximum,
                         long long *out, sd_error_t *err)
{
    long long value = 0;
    sd_lookup_t lookup = sd_json_get_int(params, key, &value);
    if (lookup == SD_LOOKUP_MISSING) {
        if (required) {
            sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Missing required field: '%s'.", key);
            return SD_ERR;
        }
        value = default_value;
    } else if (lookup == SD_LOOKUP_INVALID) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Field '%s' must be an integer.", key);
        return SD_ERR;
    }
    if (value < minimum || value > maximum) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Field '%s' must be between %lld and %lld.",
                     key, minimum, maximum);
        return SD_ERR;
    }
    *out = value;
    return SD_OK;
}

static int get_string_field(json_object *params, const char *key, bool required,
                            const char *default_value, const char **out, sd_error_t *err)
{
    const char *value = NULL;
    sd_lookup_t lookup = sd_json_get_string(params, key, &value);
    if (lookup == SD_LOOKUP_MISSING) {
        if (required) {
            sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Missing required field: '%s'.", key);
            return SD_ERR;
        }
        value = default_value;
    } else if (lookup == SD_LOOKUP_INVALID) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Field '%s' must be a string.", key);
        return SD_ERR;
    }
    *out = value;
    return SD_OK;
}

static int get_bool_field(json_object *params, const char *key, bool default_value, bool *out,
                          sd_error_t *err)
{
    bool value = false;
    sd_lookup_t lookup = sd_json_get_bool(params, key, &value);
    if (lookup == SD_LOOKUP_MISSING) {
        value = default_value;
    } else if (lookup == SD_LOOKUP_INVALID) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Field '%s' must be a boolean.", key);
        return SD_ERR;
    }
    *out = value;
    return SD_OK;
}

static bool field_present(json_object *params, const char *key)
{
    json_object *value = NULL;
    return params != NULL && json_object_object_get_ex(params, key, &value);
}

static bool lookup_button_param(const char *name, int *button, sd_error_t *err)
{
    if (sd_mouse_button_parse(name, button) != SD_OK) {
        sd_error_set(err, SD_ECODE_INVALID_BUTTON,
                     "Mouse button must be left, middle or right.");
        return false;
    }
    return true;
}

static int get_approval_field(json_object *params, const char **out, sd_error_t *err)
{
    *out = NULL;
    const char *value = NULL;
    sd_lookup_t lookup = sd_json_get_string(params, "approval", &value);
    if (lookup == SD_LOOKUP_MISSING) {
        return SD_OK;
    }
    if (lookup != SD_LOOKUP_OK) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Field 'approval' must be a string.");
        return SD_ERR;
    }
    if (strlen(value) > 400) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Field 'approval' is too long (maximum 400 characters).");
        return SD_ERR;
    }
    *out = value;
    return SD_OK;
}

static int get_button_field(json_object *params, int *button, sd_error_t *err)
{
    const char *name = NULL;
    if (get_string_field(params, "button", false, "left", &name, err) != SD_OK) {
        return SD_ERR;
    }
    return lookup_button_param(name, button, err) ? SD_OK : SD_ERR;
}

static int get_window_id_field(json_object *params, const char *key, bool required,
                               unsigned long *out, sd_error_t *err)
{
    json_object *value = NULL;
    if (params == NULL || !json_object_object_get_ex(params, key, &value)) {
        if (required) {
            sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Missing required field: '%s'.", key);
            return SD_ERR;
        }
        return SD_LOOKUP_MISSING;
    }
    sd_lookup_t lookup = sd_json_get_window_id(params, key, out);
    if (lookup != SD_LOOKUP_OK) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Field '%s' must be a window id (positive 32-bit integer or 0x-prefixed hex "
                     "string).", key);
        return SD_ERR;
    }
    return SD_LOOKUP_OK;
}

/* ------------------------------------------------------------------------- */
/* Response helpers                                                          */
/* ------------------------------------------------------------------------- */

static void response_reset_error(sd_response_t *resp, const char *action, const sd_error_t *err)
{
    json_object *old = resp->root;
    json_object *id = NULL;
    if (old != NULL && json_object_object_get_ex(old, "id", &id) && id != NULL) {
        json_object_get(id);
    }
    if (old != NULL) {
        json_object_put(old);
    }
    resp->root = NULL;
    sd_response_init(resp, action, false, id);
    if (id != NULL) {
        json_object_put(id);
    }
    sd_response_set_error_obj(resp, err);
}

static void response_mark_success(sd_response_t *resp)
{
    if (resp->root != NULL) {
        json_object_object_add(resp->root, "success", json_object_new_boolean(true));
    }
}

static int add_current_coordinates(sd_context_t *ctx, sd_response_t *resp, sd_error_t *err)
{
    int x = 0;
    int y = 0;
    int screen = 0;
    int display_id = -1;
    if (sd_mouse_position(ctx, &x, &y, &screen, &display_id, err) != SD_OK) {
        return SD_ERR;
    }
    json_object *coords = json_object_new_object();
    json_object_object_add(coords, "x", json_object_new_int(x));
    json_object_object_add(coords, "y", json_object_new_int(y));
    sd_response_add_json(resp, "coordinates", coords);
    sd_response_add_int(resp, "screen", screen);
    if (display_id >= 0) {
        sd_response_add_int(resp, "display", display_id);
    } else {
        sd_response_add_null(resp, "display");
    }
    if (ctx->virtual_cursor) {
        sd_response_add_bool(resp, "virtual", true);
        int rx = 0;
        int ry = 0;
        int rs = 0;
        sd_error_t ignored;
        sd_error_clear(&ignored);
        if (ctx->ops != NULL && ctx->ops->cursor_get != NULL &&
            ctx->ops->cursor_get(ctx, &rx, &ry, &rs, &ignored) == SD_OK) {
            json_object *pointer = json_object_new_object();
            json_object_object_add(pointer, "x", json_object_new_int(rx));
            json_object_object_add(pointer, "y", json_object_new_int(ry));
            sd_response_add_json(resp, "pointer", pointer);
        }
    }
    return SD_OK;
}

static int require_window_control(sd_context_t *ctx, sd_error_t *err)
{
    if (!ctx->config.allow_window_control) {
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "Window control is disabled by configuration (allow_window_control=false).");
        return SD_ERR;
    }
    return SD_OK;
}

static void add_screen_fields(sd_context_t *ctx, sd_response_t *resp)
{
    sd_response_add_json(resp, "displays", sd_displays_json(&ctx->displays));
    sd_response_add_json(resp, "virtual_desktop", sd_virtual_desktop_json(&ctx->displays));
}

/* ------------------------------------------------------------------------- */
/* Screen actions                                                            */
/* ------------------------------------------------------------------------- */

static int action_screen_info(sd_context_t *ctx, const char *action, json_object *params,
                              sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {NULL};
    if (validate_keys(params, action, allowed, 0, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_context_refresh_displays(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    add_screen_fields(ctx, resp);
    return SD_OK;
}

static int parse_region_object(json_object *params, const char *action, sd_capture_request_t *req,
                               sd_error_t *err)
{
    json_object *region = NULL;
    if (!json_object_object_get_ex(params, "region", &region) || region == NULL) {
        return SD_LOOKUP_MISSING;
    }
    if (!json_object_is_type(region, json_type_object)) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Field 'region' must be an object with x, y, width and height.");
        return SD_ERR;
    }
    static const char *const region_keys[] = {"x", "y", "width", "height"};
    if (validate_keys_ex(region, action, region_keys, ARRAY_LEN(region_keys), false, err) !=
        SD_OK) {
        return SD_ERR;
    }
    long long x = 0;
    long long y = 0;
    long long width = 0;
    long long height = 0;
    if (get_int_field(region, "x", true, 0, -1000000, 1000000, &x, err) != SD_OK ||
        get_int_field(region, "y", true, 0, -1000000, 1000000, &y, err) != SD_OK ||
        get_int_field(region, "width", true, 0, 0, 1000000, &width, err) != SD_OK ||
        get_int_field(region, "height", true, 0, 0, 1000000, &height, err) != SD_OK) {
        return SD_ERR;
    }
    req->region_x = (int)x;
    req->region_y = (int)y;
    req->region_w = (int)width;
    req->region_h = (int)height;
    return SD_LOOKUP_OK;
}

static int action_screenshot(sd_context_t *ctx, const char *action, json_object *params,
                             sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {
        "output", "image_format", "quality", "compression", "display",
        "window", "region", "max_width", "max_height", "skip_if_unchanged"
    };
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }

    sd_capture_request_t request;
    memset(&request, 0, sizeof(request));
    request.target = SD_CAPTURE_DESKTOP;
    request.display_id = -1;
    request.compression = -1;

    const char *output = NULL;
    if (get_string_field(params, "output", false, "", &output, err) != SD_OK) {
        return SD_ERR;
    }
    if (output[0] != '\0') {
        if (strlen(output) >= sizeof(request.output)) {
            sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Field 'output' is too long.");
            return SD_ERR;
        }
        (void)sd_strlcpy(request.output, output, sizeof(request.output));
    }

    const char *image_format = NULL;
    if (get_string_field(params, "image_format", false, "", &image_format, err) != SD_OK) {
        return SD_ERR;
    }
    if (image_format[0] != '\0') {
        if (strlen(image_format) >= sizeof(request.format)) {
            sd_error_set(err, SD_ECODE_INVALID_FORMAT,
                         "Field 'image_format' must be png or jpeg.");
            return SD_ERR;
        }
        (void)sd_strlcpy(request.format, image_format, sizeof(request.format));
    }

    long long number = 0;
    if (field_present(params, "quality")) {
        if (get_int_field(params, "quality", false, 0, 1, 100, &number, err) != SD_OK) {
            return SD_ERR;
        }
        request.quality = (int)number;
    }
    if (field_present(params, "compression")) {
        if (get_int_field(params, "compression", false, 0, 0, 9, &number, err) != SD_OK) {
            return SD_ERR;
        }
        request.compression = (int)number;
    }
    if (field_present(params, "max_width")) {
        if (get_int_field(params, "max_width", false, 0, 1, SD_WINDOW_DIM_MAX, &number, err) !=
            SD_OK) {
            return SD_ERR;
        }
        request.max_width = (int)number;
    }
    if (field_present(params, "max_height")) {
        if (get_int_field(params, "max_height", false, 0, 1, SD_WINDOW_DIM_MAX, &number, err) !=
            SD_OK) {
            return SD_ERR;
        }
        request.max_height = (int)number;
    }
    if (get_bool_field(params, "skip_if_unchanged", false, &request.skip_if_unchanged, err) !=
        SD_OK) {
        return SD_ERR;
    }

    int targets = 0;
    if (field_present(params, "display")) {
        if (get_int_field(params, "display", false, 0, -1000000, 1000000, &number, err) != SD_OK) {
            return SD_ERR;
        }
        request.display_id = (int)number;
        request.target = SD_CAPTURE_DISPLAY;
        targets++;
    }
    if (field_present(params, "window")) {
        unsigned long window_id = 0;
        if (get_window_id_field(params, "window", true, &window_id, err) != SD_LOOKUP_OK) {
            return SD_ERR;
        }
        request.window_id = window_id;
        request.target = SD_CAPTURE_WINDOW;
        targets++;
    }
    int region_rc = parse_region_object(params, action, &request, err);
    if (region_rc == SD_ERR) {
        return SD_ERR;
    }
    if (region_rc == SD_LOOKUP_OK) {
        request.target = SD_CAPTURE_REGION;
        targets++;
    }
    if (targets > 1) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Specify only one of 'display', 'window' or 'region' for a screenshot.");
        return SD_ERR;
    }

    sd_screenshot_result_t result;
    if (sd_screen_screenshot(ctx, &request, &result, err) != SD_OK) {
        return SD_ERR;
    }

    sd_response_add_string(resp, "image_path", result.image_path);
    sd_response_add_string(resp, "format", result.format);
    sd_response_add_int(resp, "width", result.width);
    sd_response_add_int(resp, "height", result.height);
    sd_response_add_int(resp, "source_width", result.source_width);
    sd_response_add_int(resp, "source_height", result.source_height);
    sd_response_add_int(resp, "bytes", (long long)result.bytes);
    sd_response_add_bool(resp, "changed", result.changed);
    sd_response_add_bool(resp, "skipped", result.skipped);

    json_object *target = json_object_new_object();
    const char *type = "desktop";
    if (result.target == SD_CAPTURE_DISPLAY) {
        type = "display";
        json_object_object_add(target, "display", json_object_new_int(result.display_id));
    } else if (result.target == SD_CAPTURE_REGION) {
        type = "region";
    } else if (result.target == SD_CAPTURE_WINDOW) {
        type = "window";
        json_object_object_add(target, "window",
                               json_object_new_int64((int64_t)result.window_id));
    }
    json_object_object_add(target, "type", sd_json_string(type));
    if (result.target != SD_CAPTURE_WINDOW) {
        json_object *region = json_object_new_object();
        json_object_object_add(region, "x", json_object_new_int(result.region_x));
        json_object_object_add(region, "y", json_object_new_int(result.region_y));
        json_object_object_add(region, "width", json_object_new_int(result.region_w));
        json_object_object_add(region, "height", json_object_new_int(result.region_h));
        json_object_object_add(target, "region", region);
    }
    sd_response_add_json(resp, "target", target);
    add_screen_fields(ctx, resp);
    return SD_OK;
}

/* ------------------------------------------------------------------------- */
/* Mouse actions                                                             */
/* ------------------------------------------------------------------------- */

static int action_cursor_position(sd_context_t *ctx, const char *action, json_object *params,
                                  sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {NULL};
    if (validate_keys(params, action, allowed, 0, err) != SD_OK) {
        return SD_ERR;
    }
    int x = 0;
    int y = 0;
    int screen = 0;
    int display_id = -1;
    if (sd_mouse_position(ctx, &x, &y, &screen, &display_id, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_int(resp, "x", x);
    sd_response_add_int(resp, "y", y);
    sd_response_add_int(resp, "screen", screen);
    if (display_id >= 0) {
        sd_response_add_int(resp, "display", display_id);
    } else {
        sd_response_add_null(resp, "display");
    }
    if (ctx->virtual_cursor) {
        sd_response_add_bool(resp, "virtual", true);
        int rx = 0;
        int ry = 0;
        int rs = 0;
        sd_error_t ignored;
        sd_error_clear(&ignored);
        if (ctx->ops != NULL && ctx->ops->cursor_get != NULL &&
            ctx->ops->cursor_get(ctx, &rx, &ry, &rs, &ignored) == SD_OK) {
            json_object *pointer = json_object_new_object();
            json_object_object_add(pointer, "x", json_object_new_int(rx));
            json_object_object_add(pointer, "y", json_object_new_int(ry));
            sd_response_add_json(resp, "pointer", pointer);
        }
    }
    return SD_OK;
}

static int action_mouse_move(sd_context_t *ctx, const char *action, json_object *params,
                             sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"x", "y"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    long long x = 0;
    long long y = 0;
    if (get_int_field(params, "x", true, 0, -1000000, 1000000, &x, err) != SD_OK ||
        get_int_field(params, "y", true, 0, -1000000, 1000000, &y, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_mouse_move(ctx, (int)x, (int)y, err) != SD_OK) {
        return SD_ERR;
    }
    return add_current_coordinates(ctx, resp, err);
}

static int action_mouse_move_relative(sd_context_t *ctx, const char *action, json_object *params,
                                      sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"dx", "dy"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    long long dx = 0;
    long long dy = 0;
    if (get_int_field(params, "dx", true, 0, -32767, 32767, &dx, err) != SD_OK ||
        get_int_field(params, "dy", true, 0, -32767, 32767, &dy, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_mouse_move_relative(ctx, (int)dx, (int)dy, err) != SD_OK) {
        return SD_ERR;
    }
    return add_current_coordinates(ctx, resp, err);
}

static int action_mouse_click_family(sd_context_t *ctx, const char *action, json_object *params,
                                     sd_response_t *resp, sd_error_t *err)
{
    int button = SD_MOUSE_LEFT;
    int clicks = 1;
    static const char *const allowed_button[] = {"button", "approval"};
    static const char *const allowed_none[] = {"approval"};

    if (strcmp(action, "mouse_right_click") == 0) {
        if (validate_keys(params, action, allowed_none, ARRAY_LEN(allowed_none), err) != SD_OK) {
            return SD_ERR;
        }
        button = SD_MOUSE_RIGHT;
        clicks = 1;
    } else {
        if (validate_keys(params, action, allowed_button, ARRAY_LEN(allowed_button), err) != SD_OK) {
            return SD_ERR;
        }
        if (get_button_field(params, &button, err) != SD_OK) {
            return SD_ERR;
        }
        clicks = strcmp(action, "mouse_double_click") == 0 ? 2 : 1;
    }

    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, approval, err) != SD_OK) {
        return SD_ERR;
    }
    int rc = clicks == 2 ? sd_mouse_double_click(ctx, button, err)
                         : sd_mouse_click(ctx, button, err);
    if (rc != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_string(resp, "button", sd_mouse_button_name(button));
    sd_response_add_int(resp, "clicks", clicks);
    return add_current_coordinates(ctx, resp, err);
}

static int action_mouse_press_release(sd_context_t *ctx, const char *action, json_object *params,
                                      sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"button", "approval"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    int button = SD_MOUSE_LEFT;
    if (get_button_field(params, &button, err) != SD_OK) {
        return SD_ERR;
    }
    bool down = strcmp(action, "mouse_press") == 0;
    if (down) {
        const char *approval = NULL;
        if (get_approval_field(params, &approval, err) != SD_OK ||
            sd_permission_precheck(ctx, action, approval, err) != SD_OK) {
            return SD_ERR;
        }
    }
    bool changed = false;
    if (sd_mouse_press_release(ctx, button, down, &changed, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_string(resp, "button", sd_mouse_button_name(button));
    sd_response_add_bool(resp, "held", down);
    sd_response_add_bool(resp, "changed", changed);
    return add_current_coordinates(ctx, resp, err);
}

static int action_mouse_scroll(sd_context_t *ctx, const char *action, json_object *params,
                               sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"direction", "amount", "approval"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    const char *direction_name = NULL;
    if (get_string_field(params, "direction", true, NULL, &direction_name, err) != SD_OK) {
        return SD_ERR;
    }
    int direction = 0;
    if (sd_mouse_direction_parse(direction_name, &direction) != SD_OK) {
        sd_error_set(err, SD_ECODE_INVALID_DIRECTION,
                     "Scroll direction must be up, down, left or right.");
        return SD_ERR;
    }
    long long amount = 1;
    if (get_int_field(params, "amount", false, 1, 1, SD_MOUSE_SCROLL_MAX, &amount, err) != SD_OK) {
        return SD_ERR;
    }
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, approval, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_mouse_scroll(ctx, direction, (int)amount, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_string(resp, "direction", sd_mouse_direction_name(direction));
    sd_response_add_int(resp, "amount", amount);
    return add_current_coordinates(ctx, resp, err);
}

static int action_mouse_drag(sd_context_t *ctx, const char *action, json_object *params,
                             sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"x1", "y1", "x2", "y2", "button", "duration_ms",
                                          "approval"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    long long x1 = 0;
    long long y1 = 0;
    long long x2 = 0;
    long long y2 = 0;
    if (get_int_field(params, "x1", true, 0, -1000000, 1000000, &x1, err) != SD_OK ||
        get_int_field(params, "y1", true, 0, -1000000, 1000000, &y1, err) != SD_OK ||
        get_int_field(params, "x2", true, 0, -1000000, 1000000, &x2, err) != SD_OK ||
        get_int_field(params, "y2", true, 0, -1000000, 1000000, &y2, err) != SD_OK) {
        return SD_ERR;
    }
    int button = SD_MOUSE_LEFT;
    if (get_button_field(params, &button, err) != SD_OK) {
        return SD_ERR;
    }
    long long duration = ctx->config.mouse_drag_duration_ms;
    if (get_int_field(params, "duration_ms", false, ctx->config.mouse_drag_duration_ms, 0, 600000,
                      &duration, err) != SD_OK) {
        return SD_ERR;
    }
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, approval, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_mouse_drag(ctx, (int)x1, (int)y1, (int)x2, (int)y2, button, (int)duration, err) !=
        SD_OK) {
        return SD_ERR;
    }
    sd_response_add_string(resp, "button", sd_mouse_button_name(button));
    sd_response_add_int(resp, "duration_ms", duration);
    json_object *from = json_object_new_object();
    json_object_object_add(from, "x", json_object_new_int((int)x1));
    json_object_object_add(from, "y", json_object_new_int((int)y1));
    json_object *to = json_object_new_object();
    json_object_object_add(to, "x", json_object_new_int((int)x2));
    json_object_object_add(to, "y", json_object_new_int((int)y2));
    sd_response_add_json(resp, "from", from);
    sd_response_add_json(resp, "to", to);
    return add_current_coordinates(ctx, resp, err);
}

/* ------------------------------------------------------------------------- */
/* Keyboard actions                                                          */
/* ------------------------------------------------------------------------- */

static int action_keyboard_type(sd_context_t *ctx, const char *action, json_object *params,
                                sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"text", "approval"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    const char *text = NULL;
    if (get_string_field(params, "text", true, NULL, &text, err) != SD_OK) {
        return SD_ERR;
    }
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, approval, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_keyboard_type(ctx, text, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_int(resp, "characters", (long long)sd_utf8_count(text));
    sd_response_add_int(resp, "bytes", (long long)strlen(text));
    return SD_OK;
}

static int action_keyboard_key(sd_context_t *ctx, const char *action, json_object *params,
                               sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"key", "approval"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    const char *key = NULL;
    if (get_string_field(params, "key", true, NULL, &key, err) != SD_OK) {
        return SD_ERR;
    }
    if (strcmp(action, "keyboard_release") != 0) {
        const char *approval = NULL;
        if (get_approval_field(params, &approval, err) != SD_OK ||
            sd_permission_precheck(ctx, action, approval, err) != SD_OK) {
            return SD_ERR;
        }
    }
    bool changed = false;
    if (strcmp(action, "keyboard_press") == 0) {
        if (sd_keyboard_press(ctx, key, err) != SD_OK) {
            return SD_ERR;
        }
        sd_response_add_string(resp, "key", key);
        return SD_OK;
    }
    if (strcmp(action, "keyboard_hold") == 0) {
        if (sd_keyboard_hold(ctx, key, &changed, err) != SD_OK) {
            return SD_ERR;
        }
        sd_response_add_string(resp, "key", key);
        sd_response_add_bool(resp, "held", true);
        sd_response_add_bool(resp, "changed", changed);
        return SD_OK;
    }
    if (sd_keyboard_release(ctx, key, &changed, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_string(resp, "key", key);
    sd_response_add_bool(resp, "held", false);
    sd_response_add_bool(resp, "changed", changed);
    return SD_OK;
}

static int action_keyboard_hotkey(sd_context_t *ctx, const char *action, json_object *params,
                                  sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"combo", "approval"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    const char *combo = NULL;
    if (get_string_field(params, "combo", true, NULL, &combo, err) != SD_OK) {
        return SD_ERR;
    }
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, approval, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_keyboard_hotkey(ctx, combo, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_string(resp, "combo", combo);
    return SD_OK;
}

/* ------------------------------------------------------------------------- */
/* Window actions                                                            */
/* ------------------------------------------------------------------------- */

static int action_windows(sd_context_t *ctx, const char *action, json_object *params,
                          sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {NULL};
    if (validate_keys(params, action, allowed, 0, err) != SD_OK) {
        return SD_ERR;
    }
    sd_window_list_t list;
    if (sd_window_list(ctx, &list, err) != SD_OK) {
        return SD_ERR;
    }
    json_object *array = json_object_new_array();
    for (size_t i = 0; i < list.count; i++) {
        json_object_array_add(array, sd_window_info_json(&list.items[i]));
    }
    sd_response_add_int(resp, "count", (long long)list.count);
    sd_response_add_json(resp, "windows", array);
    sd_window_list_free(&list);
    return SD_OK;
}

static int action_active_window(sd_context_t *ctx, const char *action, json_object *params,
                                sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {NULL};
    if (validate_keys(params, action, allowed, 0, err) != SD_OK) {
        return SD_ERR;
    }
    sd_window_info_t info;
    bool has_window = false;
    if (sd_window_active(ctx, &info, &has_window, err) != SD_OK) {
        return SD_ERR;
    }
    if (has_window) {
        sd_response_add_json(resp, "window", sd_window_info_json(&info));
    } else {
        sd_response_add_null(resp, "window");
    }
    sd_window_info_free(&info);
    return SD_OK;
}

static int action_window_info(sd_context_t *ctx, const char *action, json_object *params,
                              sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"id"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    unsigned long id = 0;
    if (get_window_id_field(params, "id", true, &id, err) != SD_LOOKUP_OK) {
        return SD_ERR;
    }
    sd_window_info_t info;
    if (sd_window_get(ctx, id, &info, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_json(resp, "window", sd_window_info_json(&info));
    sd_window_info_free(&info);
    return SD_OK;
}

static int fetch_window_after_op(sd_context_t *ctx, unsigned long id, sd_response_t *resp,
                                 sd_error_t *err)
{
    sd_window_info_t info;
    if (sd_window_get(ctx, id, &info, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_json(resp, "window", sd_window_info_json(&info));
    sd_window_info_free(&info);
    return SD_OK;
}

static int action_window_control(sd_context_t *ctx, const char *action, json_object *params,
                                 sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed_id[] = {"id"};
    static const char *const allowed_xy[] = {"id", "x", "y"};
    static const char *const allowed_size[] = {"id", "width", "height"};
    static const char *const allowed_close[] = {"id", "confirm"};

    if (require_window_control(ctx, err) != SD_OK) {
        return SD_ERR;
    }

    unsigned long id = 0;
    if (strcmp(action, "window_resize") == 0) {
        if (validate_keys(params, action, allowed_size, ARRAY_LEN(allowed_size), err) != SD_OK) {
            return SD_ERR;
        }
        if (get_window_id_field(params, "id", true, &id, err) != SD_LOOKUP_OK) {
            return SD_ERR;
        }
        long long width = 0;
        long long height = 0;
        if (get_int_field(params, "width", true, 0, 1, SD_WINDOW_DIM_MAX, &width, err) != SD_OK ||
            get_int_field(params, "height", true, 0, 1, SD_WINDOW_DIM_MAX, &height, err) != SD_OK) {
            return SD_ERR;
        }
        if (sd_window_resize(ctx, id, (int)width, (int)height, err) != SD_OK) {
            return SD_ERR;
        }
        return fetch_window_after_op(ctx, id, resp, err);
    }

    if (strcmp(action, "window_move") == 0) {
        if (validate_keys(params, action, allowed_xy, ARRAY_LEN(allowed_xy), err) != SD_OK) {
            return SD_ERR;
        }
        if (get_window_id_field(params, "id", true, &id, err) != SD_LOOKUP_OK) {
            return SD_ERR;
        }
        long long x = 0;
        long long y = 0;
        if (get_int_field(params, "x", true, 0, -1000000, 1000000, &x, err) != SD_OK ||
            get_int_field(params, "y", true, 0, -1000000, 1000000, &y, err) != SD_OK) {
            return SD_ERR;
        }
        if (sd_context_refresh_displays(ctx, err) != SD_OK) {
            return SD_ERR;
        }
        if (!sd_displays_contains_point(&ctx->displays, (int)x, (int)y)) {
            sd_error_set(err, SD_ECODE_INVALID_COORDINATES,
                         "Window position (%d, %d) is outside the active displays.", (int)x,
                         (int)y);
            return SD_ERR;
        }
        if (sd_window_move(ctx, id, (int)x, (int)y, err) != SD_OK) {
            return SD_ERR;
        }
        return fetch_window_after_op(ctx, id, resp, err);
    }

    if (strcmp(action, "window_close") == 0) {
        if (validate_keys(params, action, allowed_close, ARRAY_LEN(allowed_close), err) != SD_OK) {
            return SD_ERR;
        }
        if (!ctx->config.allow_close) {
            sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                         "Closing windows is disabled by configuration (allow_close=false).");
            return SD_ERR;
        }
        bool confirm = false;
        if (get_bool_field(params, "confirm", false, &confirm, err) != SD_OK) {
            return SD_ERR;
        }
        if (ctx->config.require_confirmation_close && !confirm) {
            sd_error_set(err, SD_ECODE_CONFIRMATION_REQUIRED,
                         "window_close requires explicit confirmation: pass \"confirm\": true "
                         "(CLI: --confirm).");
            return SD_ERR;
        }
        if (get_window_id_field(params, "id", true, &id, err) != SD_LOOKUP_OK) {
            return SD_ERR;
        }
        bool closed = false;
        if (sd_window_close(ctx, id, &closed, err) != SD_OK) {
            return SD_ERR;
        }
        sd_response_add_int(resp, "window_id", (long long)id);
        sd_response_add_bool(resp, "close_requested", true);
        sd_response_add_bool(resp, "closed", closed);
        return SD_OK;
    }

    if (validate_keys(params, action, allowed_id, ARRAY_LEN(allowed_id), err) != SD_OK) {
        return SD_ERR;
    }
    if (get_window_id_field(params, "id", true, &id, err) != SD_LOOKUP_OK) {
        return SD_ERR;
    }

    if (strcmp(action, "window_focus") == 0) {
        if (sd_window_focus(ctx, id, err) != SD_OK) {
            return SD_ERR;
        }
        return fetch_window_after_op(ctx, id, resp, err);
    }
    if (strcmp(action, "window_minimize") == 0) {
        if (sd_window_minimize(ctx, id, err) != SD_OK) {
            return SD_ERR;
        }
        return fetch_window_after_op(ctx, id, resp, err);
    }
    if (strcmp(action, "window_maximize") == 0) {
        if (sd_window_maximize(ctx, id, err) != SD_OK) {
            return SD_ERR;
        }
        return fetch_window_after_op(ctx, id, resp, err);
    }

    sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Unhandled window action.");
    return SD_ERR;
}

/* ------------------------------------------------------------------------- */
/* Agent cursor and permission prompt actions                                */
/* ------------------------------------------------------------------------- */

static int action_virtual_cursor(sd_context_t *ctx, const char *action, json_object *params,
                                 sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"show", "x", "y"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    bool has_show = field_present(params, "show");
    bool has_x = field_present(params, "x");
    bool has_y = field_present(params, "y");
    if (has_x != has_y) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Fields 'x' and 'y' must be provided together.");
        return SD_ERR;
    }
    if (!has_show && !has_x) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Specify 'show' and/or the cursor position with 'x' and 'y'.");
        return SD_ERR;
    }
    bool show = true;
    if (has_show && get_bool_field(params, "show", true, &show, err) != SD_OK) {
        return SD_ERR;
    }
    long long x = 0;
    long long y = 0;
    if (has_x) {
        if (get_int_field(params, "x", true, 0, -1000000, 1000000, &x, err) != SD_OK ||
            get_int_field(params, "y", true, 0, -1000000, 1000000, &y, err) != SD_OK) {
            return SD_ERR;
        }
        if (!show) {
            sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                         "Fields 'x' and 'y' cannot be used with 'show': false.");
            return SD_ERR;
        }
    }
    if (show) {
        if (sd_virtual_cursor_set_enabled(ctx, true, err) != SD_OK) {
            return SD_ERR;
        }
        if (has_x) {
            if (sd_virtual_cursor_move_to(ctx, (int)x, (int)y, err) != SD_OK) {
                return SD_ERR;
            }
        } else {
            sd_virtual_cursor_touch(ctx);
        }
    } else if (sd_virtual_cursor_set_enabled(ctx, false, err) != SD_OK) {
        return SD_ERR;
    }

    sd_response_add_bool(resp, "enabled", ctx->virtual_cursor);
    sd_response_add_bool(resp, "visible", ctx->virtual_cursor_visible);
    if (ctx->virtual_cursor) {
        json_object *position = json_object_new_object();
        json_object_object_add(position, "x", json_object_new_int(ctx->virtual_x));
        json_object_object_add(position, "y", json_object_new_int(ctx->virtual_y));
        sd_response_add_json(resp, "position", position);
        int rx = 0;
        int ry = 0;
        int screen = 0;
        sd_error_t ignored;
        sd_error_clear(&ignored);
        if (ctx->ops != NULL && ctx->ops->cursor_get != NULL &&
            ctx->ops->cursor_get(ctx, &rx, &ry, &screen, &ignored) == SD_OK) {
            json_object *pointer = json_object_new_object();
            json_object_object_add(pointer, "x", json_object_new_int(rx));
            json_object_object_add(pointer, "y", json_object_new_int(ry));
            sd_response_add_json(resp, "pointer", pointer);
        }
    }
    return SD_OK;
}

static int action_request_permission(sd_context_t *ctx, const char *action, json_object *params,
                                     sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"reason"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    const char *reason = NULL;
    if (get_string_field(params, "reason", true, NULL, &reason, err) != SD_OK) {
        return SD_ERR;
    }
    if (reason[0] == '\0' || strlen(reason) > 500) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Field 'reason' must be 1 to 500 characters long.");
        return SD_ERR;
    }
    bool granted = false;
    bool timed_out = false;
    if (sd_permission_request(ctx, reason, &granted, &timed_out, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_string(resp, "reason", reason);
    sd_response_add_bool(resp, "granted", granted);
    sd_response_add_bool(resp, "timed_out", timed_out);
    return SD_OK;
}

/* ------------------------------------------------------------------------- */
/* Dispatcher                                                                */
/* ------------------------------------------------------------------------- */

static int dispatch_action(sd_context_t *ctx, const char *action, json_object *params,
                           sd_response_t *resp, sd_error_t *err)
{
    if (strcmp(action, "screen_info") == 0 || strcmp(action, "displays") == 0) {
        return action_screen_info(ctx, action, params, resp, err);
    }
    if (strcmp(action, "screenshot") == 0) {
        return action_screenshot(ctx, action, params, resp, err);
    }
    if (strcmp(action, "cursor_position") == 0) {
        return action_cursor_position(ctx, action, params, resp, err);
    }
    if (strcmp(action, "mouse_move") == 0) {
        return action_mouse_move(ctx, action, params, resp, err);
    }
    if (strcmp(action, "mouse_move_relative") == 0) {
        return action_mouse_move_relative(ctx, action, params, resp, err);
    }
    if (strcmp(action, "mouse_click") == 0 || strcmp(action, "mouse_double_click") == 0 ||
        strcmp(action, "mouse_right_click") == 0) {
        return action_mouse_click_family(ctx, action, params, resp, err);
    }
    if (strcmp(action, "mouse_press") == 0 || strcmp(action, "mouse_release") == 0) {
        return action_mouse_press_release(ctx, action, params, resp, err);
    }
    if (strcmp(action, "mouse_scroll") == 0) {
        return action_mouse_scroll(ctx, action, params, resp, err);
    }
    if (strcmp(action, "mouse_drag") == 0) {
        return action_mouse_drag(ctx, action, params, resp, err);
    }
    if (strcmp(action, "keyboard_type") == 0) {
        return action_keyboard_type(ctx, action, params, resp, err);
    }
    if (strcmp(action, "keyboard_press") == 0 || strcmp(action, "keyboard_hold") == 0 ||
        strcmp(action, "keyboard_release") == 0) {
        return action_keyboard_key(ctx, action, params, resp, err);
    }
    if (strcmp(action, "keyboard_hotkey") == 0) {
        return action_keyboard_hotkey(ctx, action, params, resp, err);
    }
    if (strcmp(action, "windows") == 0) {
        return action_windows(ctx, action, params, resp, err);
    }
    if (strcmp(action, "active_window") == 0) {
        return action_active_window(ctx, action, params, resp, err);
    }
    if (strcmp(action, "window_info") == 0) {
        return action_window_info(ctx, action, params, resp, err);
    }
    if (strcmp(action, "window_focus") == 0 || strcmp(action, "window_move") == 0 ||
        strcmp(action, "window_resize") == 0 || strcmp(action, "window_minimize") == 0 ||
        strcmp(action, "window_maximize") == 0 || strcmp(action, "window_close") == 0) {
        return action_window_control(ctx, action, params, resp, err);
    }
    if (strcmp(action, "virtual_cursor") == 0) {
        return action_virtual_cursor(ctx, action, params, resp, err);
    }
    if (strcmp(action, "request_permission") == 0) {
        return action_request_permission(ctx, action, params, resp, err);
    }
    if (strcmp(action, "emergency_stop") == 0) {
        static const char *const allowed[] = {NULL};
        if (validate_keys(params, action, allowed, 0, err) != SD_OK) {
            return SD_ERR;
        }
        sd_context_release_all_inputs(ctx);
        sd_response_add_bool(resp, "emergency_stop", true);
        sd_response_add_bool(resp, "released_inputs", true);
        sd_response_add_bool(resp, "shutdown", true);
        return SD_OK;
    }
    sd_error_set(err, SD_ECODE_UNKNOWN_ACTION,
                 "Unknown action '%s'. Read docs/JSON_PROTOCOL.md or run fossdive --help.", action);
    return SD_ERR;
}

void sd_action_execute(sd_context_t *ctx, json_object *id, const char *action,
                       json_object *params, sd_response_t *resp)
{
    uint64_t start = sd_now_ms();
    const char *safe_action = (action != NULL && action[0] != '\0') ? action : "unknown";
    memset(resp, 0, sizeof(*resp));

    if (ctx != NULL && strcmp(safe_action, "status") == 0) {
        json_object *session = json_object_new_object();
        json_object_object_add(session, "mode", json_object_new_string("oneshot"));
        (void)sd_status_build(ctx, &ctx->config, session, id, resp);
        long elapsed = (long)(sd_now_ms() - start);
        sd_log_action(safe_action, sd_response_success(resp), NULL, elapsed);
        return;
    }

    sd_response_init(resp, safe_action, false, id);
    sd_error_t err;
    sd_error_clear(&err);
    if (ctx != NULL) {
        ctx->permission_wait_ms = 0;
    }

    int rc = dispatch_action(ctx, safe_action, params, resp, &err);
    long elapsed = (long)(sd_now_ms() - start);
    long waited = ctx != NULL ? (long)ctx->permission_wait_ms : 0;
    long active_elapsed = elapsed - waited;
    if (active_elapsed < 0) {
        active_elapsed = 0;
    }

    if (rc == SD_OK && ctx != NULL && active_elapsed > ctx->config.action_timeout_ms) {
        sd_error_set(&err, SD_ECODE_ACTION_TIMEOUT,
                     "Action took %ld ms, exceeding the action_timeout_ms limit of %d ms.",
                     active_elapsed, ctx->config.action_timeout_ms);
        rc = SD_ERR;
    }

    if (rc == SD_OK) {
        response_mark_success(resp);
        sd_attach_warnings(ctx, resp);
        sd_log_action(safe_action, true, NULL, elapsed);
    } else {
        if (!sd_error_is_set(&err)) {
            sd_error_set(&err, SD_ECODE_INTERNAL_ERROR, "Action failed without an error.");
        }
        response_reset_error(resp, safe_action, &err);
        sd_attach_warnings(ctx, resp);
        sd_log_action(safe_action, false, err.code, elapsed);
    }
}
