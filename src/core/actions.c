#include "actions.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

void sd_action_begin_timeout(sd_context_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    ctx->permission_wait_ms = 0;
    ctx->action_deadline_ms = 0;
    if (ctx->config.action_timeout_ms > 0) {
        ctx->action_deadline_ms = sd_now_ms() + (uint64_t)ctx->config.action_timeout_ms;
    }
}

void sd_action_extend_deadline(sd_context_t *ctx, uint64_t added_ms)
{
    if (ctx != NULL && ctx->action_deadline_ms != 0) {
        ctx->action_deadline_ms += added_ms;
    }
}

uint64_t sd_action_remaining_ms(const sd_context_t *ctx)
{
    if (ctx == NULL || ctx->action_deadline_ms == 0) {
        return UINT64_MAX;
    }
    uint64_t now = sd_now_ms();
    if (now >= ctx->action_deadline_ms) {
        return 0;
    }
    return ctx->action_deadline_ms - now;
}

bool sd_action_timed_out(const sd_context_t *ctx)
{
    return ctx != NULL && ctx->action_deadline_ms != 0 && sd_now_ms() >= ctx->action_deadline_ms;
}

static bool contains_ci(const char *haystack, const char *needle)
{
    if (haystack == NULL || needle == NULL || needle[0] == '\0') {
        return false;
    }
    size_t needle_len = strlen(needle);
    for (const char *pos = haystack; *pos != '\0'; pos++) {
        size_t i = 0;
        while (i < needle_len && pos[i] != '\0' &&
               tolower((unsigned char)pos[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == needle_len) {
            return true;
        }
    }
    return false;
}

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

/* Human readable pointer location for permission dialogs and audit records. */
static void pointer_detail(sd_context_t *ctx, const char *base, char *out, size_t out_size)
{
    int x = 0;
    int y = 0;
    int screen = 0;
    int display_id = -1;
    sd_error_t ignored;
    sd_error_clear(&ignored);
    if (sd_mouse_position(ctx, &x, &y, &screen, &display_id, &ignored) == SD_OK) {
        (void)snprintf(out, out_size, "%s at (%d, %d) on screen %d", base, x, y, screen);
    } else {
        (void)snprintf(out, out_size, "%s", base);
    }
}

static void window_detail(sd_context_t *ctx, unsigned long id, const char *verb,
                          const char *extra, char *out, size_t out_size)
{
    sd_window_info_t info;
    sd_error_t ignored;
    sd_error_clear(&ignored);
    const char *title = "";
    const char *class_name = "";
    bool have_info = false;
    if (sd_window_get(ctx, id, &info, &ignored) == SD_OK) {
        have_info = true;
        if (info.title != NULL) {
            title = info.title;
        }
        if (info.class_name != NULL) {
            class_name = info.class_name;
        }
    }
    if (have_info) {
        if (extra != NULL && extra[0] != '\0') {
            (void)snprintf(out, out_size, "%s window \"%.120s\" [%.60s] (id 0x%lx): %s", verb,
                           title, class_name, id, extra);
        } else {
            (void)snprintf(out, out_size, "%s window \"%.120s\" [%.60s] (id 0x%lx)", verb, title,
                           class_name, id);
        }
        sd_window_info_free(&info);
    } else if (extra != NULL && extra[0] != '\0') {
        (void)snprintf(out, out_size, "%s window (id 0x%lx): %s", verb, id, extra);
    } else {
        (void)snprintf(out, out_size, "%s window (id 0x%lx)", verb, id);
    }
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
        "window", "region", "max_width", "max_height", "skip_if_unchanged", "approval"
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

    char base_detail[256];
    if (request.target == SD_CAPTURE_DISPLAY) {
        (void)snprintf(base_detail, sizeof(base_detail), "Capture display %d screenshot",
                       request.display_id);
    } else if (request.target == SD_CAPTURE_WINDOW) {
        (void)snprintf(base_detail, sizeof(base_detail), "Capture window 0x%lx screenshot",
                       request.window_id);
    } else if (request.target == SD_CAPTURE_REGION) {
        (void)snprintf(base_detail, sizeof(base_detail),
                       "Capture region (%d, %d) %dx%d screenshot", request.region_x,
                       request.region_y, request.region_w, request.region_h);
    } else {
        (void)sd_strlcpy(base_detail, "Capture full desktop screenshot", sizeof(base_detail));
    }
    char detail[512];
    if (output[0] != '\0') {
        (void)snprintf(detail, sizeof(detail), "%s and save to %.200s", base_detail, output);
    } else {
        (void)sd_strlcpy(detail, base_detail, sizeof(detail));
    }
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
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

    char base[128];
    char detail[256];
    (void)snprintf(base, sizeof(base), "%s with %s mouse button",
                   clicks == 2 ? "Double-click" : "Click", sd_mouse_button_name(button));
    pointer_detail(ctx, base, detail, sizeof(detail));
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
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
        char base[128];
        char detail[256];
        (void)snprintf(base, sizeof(base), "Press and hold %s mouse button",
                       sd_mouse_button_name(button));
        pointer_detail(ctx, base, detail, sizeof(detail));
        const char *approval = NULL;
        if (get_approval_field(params, &approval, err) != SD_OK ||
            sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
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
    char base[128];
    char detail[256];
    (void)snprintf(base, sizeof(base), "Scroll %s %lld step%s",
                   sd_mouse_direction_name(direction), amount, amount == 1 ? "" : "s");
    pointer_detail(ctx, base, detail, sizeof(detail));
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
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
    char detail[300];
    (void)snprintf(detail, sizeof(detail),
                   "Drag with %s mouse button from (%lld, %lld) to (%lld, %lld) over %lld ms",
                   sd_mouse_button_name(button), x1, y1, x2, y2, duration);
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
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
    char detail[160];
    (void)snprintf(detail, sizeof(detail), "Type %zu characters (%zu bytes) into the focused window",
                   sd_utf8_count(text), strlen(text));
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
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
        char detail[256];
        (void)snprintf(detail, sizeof(detail), "%s key \"%.180s\" in the focused window",
                       strcmp(action, "keyboard_hold") == 0 ? "Press and hold" : "Press", key);
        const char *approval = NULL;
        if (get_approval_field(params, &approval, err) != SD_OK ||
            sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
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
    char detail[256];
    (void)snprintf(detail, sizeof(detail), "Press hotkey \"%.180s\" in the focused window", combo);
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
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
    static const char *const allowed[] = {"window_id"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    unsigned long id = 0;
    if (get_window_id_field(params, "window_id", true, &id, err) != SD_LOOKUP_OK) {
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
    static const char *const allowed_id[] = {"window_id", "approval"};
    static const char *const allowed_xy[] = {"window_id", "x", "y", "approval"};
    static const char *const allowed_size[] = {"window_id", "width", "height", "approval"};
    static const char *const allowed_close[] = {"window_id", "confirm", "approval"};

    if (require_window_control(ctx, err) != SD_OK) {
        return SD_ERR;
    }

    unsigned long id = 0;
    if (strcmp(action, "window_resize") == 0) {
        if (validate_keys(params, action, allowed_size, ARRAY_LEN(allowed_size), err) != SD_OK) {
            return SD_ERR;
        }
        if (get_window_id_field(params, "window_id", true, &id, err) != SD_LOOKUP_OK) {
            return SD_ERR;
        }
        long long width = 0;
        long long height = 0;
        if (get_int_field(params, "width", true, 0, 1, SD_WINDOW_DIM_MAX, &width, err) != SD_OK ||
            get_int_field(params, "height", true, 0, 1, SD_WINDOW_DIM_MAX, &height, err) != SD_OK) {
            return SD_ERR;
        }
        const char *approval = NULL;
        char detail[384];
        char extra[96];
        (void)snprintf(extra, sizeof(extra), "resize to %lldx%lld", width, height);
        window_detail(ctx, id, "Resize", extra, detail, sizeof(detail));
        if (get_approval_field(params, &approval, err) != SD_OK ||
            sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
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
        if (get_window_id_field(params, "window_id", true, &id, err) != SD_LOOKUP_OK) {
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
        const char *approval = NULL;
        char detail[384];
        char extra[96];
        (void)snprintf(extra, sizeof(extra), "move to (%lld, %lld)", x, y);
        window_detail(ctx, id, "Move", extra, detail, sizeof(detail));
        if (get_approval_field(params, &approval, err) != SD_OK ||
            sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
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
        if (get_window_id_field(params, "window_id", true, &id, err) != SD_LOOKUP_OK) {
            return SD_ERR;
        }
        const char *approval = NULL;
        char detail[384];
        window_detail(ctx, id, "Close", NULL, detail, sizeof(detail));
        if (get_approval_field(params, &approval, err) != SD_OK ||
            sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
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

    if (strcmp(action, "window_fullscreen") == 0) {
        static const char *const allowed_fullscreen[] = {"window_id", "fullscreen", "approval"};
        if (validate_keys(params, action, allowed_fullscreen, ARRAY_LEN(allowed_fullscreen), err) !=
            SD_OK) {
            return SD_ERR;
        }
        if (get_window_id_field(params, "window_id", true, &id, err) != SD_LOOKUP_OK) {
            return SD_ERR;
        }
        bool fullscreen = true;
        if (get_bool_field(params, "fullscreen", true, &fullscreen, err) != SD_OK) {
            return SD_ERR;
        }
        const char *approval = NULL;
        char detail[384];
        window_detail(ctx, id, fullscreen ? "Enter fullscreen for" : "Leave fullscreen for", NULL,
                      detail, sizeof(detail));
        if (get_approval_field(params, &approval, err) != SD_OK ||
            sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
            return SD_ERR;
        }
        if (sd_window_fullscreen(ctx, id, fullscreen, err) != SD_OK) {
            return SD_ERR;
        }
        return fetch_window_after_op(ctx, id, resp, err);
    }

    if (validate_keys(params, action, allowed_id, ARRAY_LEN(allowed_id), err) != SD_OK) {
        return SD_ERR;
    }
    if (get_window_id_field(params, "window_id", true, &id, err) != SD_LOOKUP_OK) {
        return SD_ERR;
    }

    const char *approval = NULL;
    char detail[384];
    if (get_approval_field(params, &approval, err) != SD_OK) {
        return SD_ERR;
    }
    if (strcmp(action, "window_focus") == 0) {
        window_detail(ctx, id, "Focus", NULL, detail, sizeof(detail));
        if (sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
            return SD_ERR;
        }
        if (sd_window_focus(ctx, id, err) != SD_OK) {
            return SD_ERR;
        }
        return fetch_window_after_op(ctx, id, resp, err);
    }
    if (strcmp(action, "window_minimize") == 0) {
        window_detail(ctx, id, "Minimize", NULL, detail, sizeof(detail));
        if (sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
            return SD_ERR;
        }
        if (sd_window_minimize(ctx, id, err) != SD_OK) {
            return SD_ERR;
        }
        return fetch_window_after_op(ctx, id, resp, err);
    }
    if (strcmp(action, "window_maximize") == 0) {
        window_detail(ctx, id, "Maximize", NULL, detail, sizeof(detail));
        if (sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
            return SD_ERR;
        }
        if (sd_window_maximize(ctx, id, err) != SD_OK) {
            return SD_ERR;
        }
        return fetch_window_after_op(ctx, id, resp, err);
    }
    if (strcmp(action, "window_restore") == 0) {
        window_detail(ctx, id, "Restore", NULL, detail, sizeof(detail));
        if (sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
            return SD_ERR;
        }
        if (sd_window_restore(ctx, id, err) != SD_OK) {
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
/* Clipboard, waits, launch and workspaces                                   */
/* ------------------------------------------------------------------------- */

static int action_clipboard(sd_context_t *ctx, const char *action, json_object *params,
                            sd_response_t *resp, sd_error_t *err)
{
    if ((ctx->capabilities & SD_CAP_CLIPBOARD) == 0) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Clipboard access is not supported on this backend.");
        return SD_ERR;
    }
    if (strcmp(action, "clipboard_set") == 0) {
        static const char *const allowed[] = {"text", "approval"};
        if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
            return SD_ERR;
        }
        const char *text = NULL;
        if (get_string_field(params, "text", true, NULL, &text, err) != SD_OK) {
            return SD_ERR;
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
        char detail[160];
        (void)snprintf(detail, sizeof(detail), "Set the clipboard to %zu characters (%zu bytes)",
                       sd_utf8_count(text), length);
        const char *approval = NULL;
        if (get_approval_field(params, &approval, err) != SD_OK ||
            sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
            return SD_ERR;
        }
        if (sd_clipboard_set(ctx, text, err) != SD_OK) {
            return SD_ERR;
        }
        sd_response_add_bool(resp, "set", true);
        sd_response_add_int(resp, "characters", (long long)sd_utf8_count(text));
        sd_response_add_int(resp, "bytes", (long long)length);
        return SD_OK;
    }

    static const char *const allowed[] = {"approval"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK) {
        return SD_ERR;
    }
    const char *detail = "Read the clipboard text";
    if (sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
        return SD_ERR;
    }
    char *text = NULL;
    if (sd_clipboard_get(ctx, &text, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_string(resp, "text", text);
    sd_response_add_int(resp, "characters", (long long)sd_utf8_count(text));
    sd_response_add_int(resp, "bytes", (long long)strlen(text));
    sd_clipboard_free(text);
    return SD_OK;
}

static int action_wait_for_window(sd_context_t *ctx, const char *action, json_object *params,
                                  sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"title", "class", "timeout_ms", "interval_ms"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    const char *title = NULL;
    const char *class_name = NULL;
    if (get_string_field(params, "title", false, NULL, &title, err) != SD_OK ||
        get_string_field(params, "class", false, NULL, &class_name, err) != SD_OK) {
        return SD_ERR;
    }
    bool has_title = title != NULL && title[0] != '\0';
    bool has_class = class_name != NULL && class_name[0] != '\0';
    if (!has_title && !has_class) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Specify a non-empty 'title' and/or 'class' to wait for.");
        return SD_ERR;
    }
    long long timeout_ms = 5000;
    long long interval_ms = 100;
    if (get_int_field(params, "timeout_ms", false, 5000, 1, 600000, &timeout_ms, err) != SD_OK ||
        get_int_field(params, "interval_ms", false, 100, 10, 5000, &interval_ms, err) != SD_OK) {
        return SD_ERR;
    }

    uint64_t start = sd_now_ms();
    uint64_t wait_deadline = start + (uint64_t)timeout_ms;
    uint64_t action_deadline = ctx->action_deadline_ms;
    for (;;) {
        sd_window_list_t list;
        if (sd_window_list(ctx, &list, err) != SD_OK) {
            return SD_ERR;
        }
        bool found = false;
        for (size_t i = 0; i < list.count; i++) {
            sd_window_info_t *window = &list.items[i];
            if (has_title && !contains_ci(window->title, title)) {
                continue;
            }
            if (has_class && !contains_ci(window->class_name, class_name)) {
                continue;
            }
            sd_response_add_json(resp, "window", sd_window_info_json(window));
            found = true;
            break;
        }
        sd_window_list_free(&list);
        if (found) {
            sd_response_add_int(resp, "waited_ms", (long long)(sd_now_ms() - start));
            return SD_OK;
        }
        uint64_t now = sd_now_ms();
        uint64_t effective = wait_deadline;
        if (action_deadline != 0 && action_deadline < effective) {
            effective = action_deadline;
        }
        if (now >= effective) {
            sd_error_set(err, SD_ECODE_ACTION_TIMEOUT,
                         "Timed out waiting for a matching window after %llu ms.",
                         (unsigned long long)(now - start));
            return SD_ERR;
        }
        uint64_t remaining = effective - now;
        int delay = (int)interval_ms;
        if (remaining < (uint64_t)delay) {
            delay = (int)remaining;
        }
        if (delay > 0) {
            sd_sleep_ms(delay);
        }
    }
}

static int action_wait_for_screen_change(sd_context_t *ctx, const char *action,
                                         json_object *params, sd_response_t *resp,
                                         sd_error_t *err)
{
    static const char *const allowed[] = {"region", "timeout_ms", "interval_ms"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops == NULL || ctx->ops->capture_region == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Screen capture is not supported.");
        return SD_ERR;
    }
    long long timeout_ms = 5000;
    long long interval_ms = 100;
    if (get_int_field(params, "timeout_ms", false, 5000, 1, 600000, &timeout_ms, err) != SD_OK ||
        get_int_field(params, "interval_ms", false, 100, 10, 5000, &interval_ms, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_context_refresh_displays(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    int rx = ctx->displays.x;
    int ry = ctx->displays.y;
    int rw = ctx->displays.width;
    int rh = ctx->displays.height;
    sd_capture_request_t request;
    memset(&request, 0, sizeof(request));
    int region_rc = parse_region_object(params, action, &request, err);
    if (region_rc == SD_ERR) {
        return SD_ERR;
    }
    if (region_rc == SD_LOOKUP_OK) {
        if (request.region_w <= 0 || request.region_h <= 0) {
            sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                         "Region width and height must be positive.");
            return SD_ERR;
        }
        rx = request.region_x;
        ry = request.region_y;
        rw = request.region_w;
        rh = request.region_h;
    }

    sd_image_t baseline;
    memset(&baseline, 0, sizeof(baseline));
    if (ctx->ops->capture_region(ctx, rx, ry, rw, rh, &baseline, err) != SD_OK) {
        sd_image_free(&baseline);
        return SD_ERR;
    }

    uint64_t start = sd_now_ms();
    uint64_t wait_deadline = start + (uint64_t)timeout_ms;
    uint64_t action_deadline = ctx->action_deadline_ms;
    for (;;) {
        uint64_t now = sd_now_ms();
        uint64_t effective = wait_deadline;
        if (action_deadline != 0 && action_deadline < effective) {
            effective = action_deadline;
        }
        if (now >= effective) {
            sd_image_free(&baseline);
            sd_error_set(err, SD_ECODE_ACTION_TIMEOUT,
                         "Timed out waiting for the screen to change after %llu ms.",
                         (unsigned long long)(now - start));
            return SD_ERR;
        }
        uint64_t remaining = effective - now;
        int delay = (int)interval_ms;
        if (remaining < (uint64_t)delay) {
            delay = (int)remaining;
        }
        if (delay > 0) {
            sd_sleep_ms(delay);
        }
        sd_image_t current;
        memset(&current, 0, sizeof(current));
        if (ctx->ops->capture_region(ctx, rx, ry, rw, rh, &current, err) != SD_OK) {
            sd_image_free(&current);
            sd_image_free(&baseline);
            return SD_ERR;
        }
        bool changed = current.width != baseline.width || current.height != baseline.height ||
                       current.rgb_size != baseline.rgb_size ||
                       (current.rgb_size > 0 &&
                        memcmp(current.rgb, baseline.rgb, current.rgb_size) != 0);
        if (changed) {
            long long waited = (long long)(sd_now_ms() - start);
            int width = current.width;
            int height = current.height;
            sd_image_free(&current);
            sd_image_free(&baseline);
            sd_response_add_bool(resp, "changed", true);
            sd_response_add_int(resp, "waited_ms", waited);
            sd_response_add_int(resp, "width", width);
            sd_response_add_int(resp, "height", height);
            json_object *region = json_object_new_object();
            json_object_object_add(region, "x", json_object_new_int(rx));
            json_object_object_add(region, "y", json_object_new_int(ry));
            json_object_object_add(region, "width", json_object_new_int(rw));
            json_object_object_add(region, "height", json_object_new_int(rh));
            sd_response_add_json(resp, "region", region);
            return SD_OK;
        }
        sd_image_free(&current);
    }
}

static int action_launch_app(sd_context_t *ctx, const char *action, json_object *params,
                             sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"command", "args", "approval"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    if (!ctx->config.allow_launch) {
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "Launching applications is disabled by configuration (allow_launch=false).");
        return SD_ERR;
    }
    const char *command = NULL;
    if (get_string_field(params, "command", true, NULL, &command, err) != SD_OK) {
        return SD_ERR;
    }
    size_t command_len = strlen(command);
    if (command_len == 0 || command_len > 1024) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Field 'command' must be 1 to 1024 characters long.");
        return SD_ERR;
    }
    char *argv[35];
    size_t argc = 0;
    argv[argc++] = (char *)command;
    size_t arg_count = 0;
    json_object *args_obj = NULL;
    if (params != NULL && json_object_object_get_ex(params, "args", &args_obj) &&
        args_obj != NULL) {
        if (!json_object_is_type(args_obj, json_type_array)) {
            sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                         "Field 'args' must be an array of strings.");
            return SD_ERR;
        }
        size_t count = json_object_array_length(args_obj);
        if (count > 32) {
            sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                         "Field 'args' can contain at most 32 entries.");
            return SD_ERR;
        }
        for (size_t i = 0; i < count; i++) {
            json_object *item = json_object_array_get_idx(args_obj, i);
            if (item == NULL || !json_object_is_type(item, json_type_string)) {
                sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                             "Field 'args' must contain only strings.");
                return SD_ERR;
            }
            const char *arg = json_object_get_string(item);
            if (arg == NULL) {
                arg = "";
            }
            if (strlen(arg) > 1024) {
                sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                             "Each argument must be at most 1024 bytes.");
                return SD_ERR;
            }
            argv[argc++] = (char *)arg;
            arg_count++;
        }
    }
    argv[argc] = NULL;

    char detail[384];
    if (arg_count > 0) {
        (void)snprintf(detail, sizeof(detail),
                       "Launch application \"%.200s\" with %zu argument%s", command, arg_count,
                       arg_count == 1 ? "" : "s");
    } else {
        (void)snprintf(detail, sizeof(detail), "Launch application \"%.200s\"", command);
    }
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_launch_process(argv, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_bool(resp, "launched", true);
    sd_response_add_string(resp, "command", command);
    sd_response_add_int(resp, "arguments", (long long)arg_count);
    return SD_OK;
}

static bool url_has_scheme(const char *url, const char *scheme)
{
    return strncasecmp(url, scheme, strlen(scheme)) == 0;
}

static int action_open_url(sd_context_t *ctx, const char *action, json_object *params,
                           sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"url", "approval"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    if (!ctx->config.allow_launch) {
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "Opening URLs is disabled by configuration (allow_launch=false).");
        return SD_ERR;
    }
    const char *url = NULL;
    if (get_string_field(params, "url", true, NULL, &url, err) != SD_OK) {
        return SD_ERR;
    }
    size_t length = strlen(url);
    if (length == 0 || length > 2048) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Field 'url' must be 1 to 2048 characters long.");
        return SD_ERR;
    }
    if (!url_has_scheme(url, "http://") && !url_has_scheme(url, "https://") &&
        !url_has_scheme(url, "mailto:")) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Field 'url' must start with http://, https:// or mailto:.");
        return SD_ERR;
    }
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)url[i];
        if (c < 0x20 || c == 0x7F) {
            sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                         "Field 'url' must not contain control characters.");
            return SD_ERR;
        }
    }
    char detail[384];
    (void)snprintf(detail, sizeof(detail), "Open URL \"%.300s\"", url);
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
        return SD_ERR;
    }
    char *argv[3] = {(char *)"xdg-open", (char *)url, NULL};
    if (sd_launch_process(argv, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_bool(resp, "opened", true);
    sd_response_add_string(resp, "url", url);
    return SD_OK;
}

static int action_workspaces(sd_context_t *ctx, const char *action, json_object *params,
                             sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {NULL};
    if (validate_keys(params, action, allowed, 0, err) != SD_OK) {
        return SD_ERR;
    }
    sd_workspace_list_t list;
    if (sd_workspace_list(ctx, &list, err) != SD_OK) {
        return SD_ERR;
    }
    json_object *array = json_object_new_array();
    for (size_t i = 0; i < list.count; i++) {
        json_object *item = json_object_new_object();
        json_object_object_add(item, "index", json_object_new_int(list.items[i].index));
        json_object_object_add(item, "name", sd_json_string(list.items[i].name));
        json_object_object_add(item, "current", json_object_new_boolean(list.items[i].current));
        json_object_array_add(array, item);
    }
    sd_response_add_int(resp, "count", (long long)list.count);
    sd_response_add_int(resp, "current", list.current);
    sd_response_add_json(resp, "workspaces", array);
    sd_workspace_list_free(&list);
    return SD_OK;
}

static int action_workspace_switch(sd_context_t *ctx, const char *action, json_object *params,
                                   sd_response_t *resp, sd_error_t *err)
{
    static const char *const allowed[] = {"index", "approval"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    long long index = 0;
    if (get_int_field(params, "index", true, 0, 0, 1000000, &index, err) != SD_OK) {
        return SD_ERR;
    }
    char detail[128];
    (void)snprintf(detail, sizeof(detail), "Switch to workspace %lld", index);
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_workspace_switch(ctx, (int)index, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_bool(resp, "switched", true);
    sd_response_add_int(resp, "workspace", index);
    return SD_OK;
}

static int action_window_move_to_workspace(sd_context_t *ctx, const char *action,
                                           json_object *params, sd_response_t *resp,
                                           sd_error_t *err)
{
    static const char *const allowed[] = {"window_id", "index", "approval"};
    if (validate_keys(params, action, allowed, ARRAY_LEN(allowed), err) != SD_OK) {
        return SD_ERR;
    }
    if (require_window_control(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    unsigned long id = 0;
    if (get_window_id_field(params, "window_id", true, &id, err) != SD_LOOKUP_OK) {
        return SD_ERR;
    }
    long long index = 0;
    if (get_int_field(params, "index", true, 0, 0, 1000000, &index, err) != SD_OK) {
        return SD_ERR;
    }
    char extra[96];
    char detail[384];
    (void)snprintf(extra, sizeof(extra), "move to workspace %lld", index);
    window_detail(ctx, id, "Move", extra, detail, sizeof(detail));
    const char *approval = NULL;
    if (get_approval_field(params, &approval, err) != SD_OK ||
        sd_permission_precheck(ctx, action, detail, detail, approval, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_window_move_to_workspace(ctx, id, (int)index, err) != SD_OK) {
        return SD_ERR;
    }
    sd_response_add_bool(resp, "moved", true);
    sd_response_add_int(resp, "window_id", (long long)id);
    sd_response_add_int(resp, "workspace", index);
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
        strcmp(action, "window_maximize") == 0 || strcmp(action, "window_restore") == 0 ||
        strcmp(action, "window_fullscreen") == 0 || strcmp(action, "window_close") == 0) {
        return action_window_control(ctx, action, params, resp, err);
    }
    if (strcmp(action, "clipboard_get") == 0 || strcmp(action, "clipboard_set") == 0) {
        return action_clipboard(ctx, action, params, resp, err);
    }
    if (strcmp(action, "wait_for_window") == 0) {
        return action_wait_for_window(ctx, action, params, resp, err);
    }
    if (strcmp(action, "wait_for_screen_change") == 0) {
        return action_wait_for_screen_change(ctx, action, params, resp, err);
    }
    if (strcmp(action, "launch_app") == 0) {
        return action_launch_app(ctx, action, params, resp, err);
    }
    if (strcmp(action, "open_url") == 0) {
        return action_open_url(ctx, action, params, resp, err);
    }
    if (strcmp(action, "workspaces") == 0) {
        return action_workspaces(ctx, action, params, resp, err);
    }
    if (strcmp(action, "workspace_switch") == 0) {
        return action_workspace_switch(ctx, action, params, resp, err);
    }
    if (strcmp(action, "window_move_to_workspace") == 0) {
        return action_window_move_to_workspace(ctx, action, params, resp, err);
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
        ctx->action_deadline_ms = 0;
        if (ctx->config.action_timeout_ms > 0) {
            ctx->action_deadline_ms = start + (uint64_t)ctx->config.action_timeout_ms;
        }
    }

    int rc = dispatch_action(ctx, safe_action, params, resp, &err);
    long elapsed = (long)(sd_now_ms() - start);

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
