#include "fossdive/json.h"

#include <math.h>
#include <string.h>

#include "internal.h"
#include "fossdive/window.h"

sd_lookup_t sd_json_get_int(json_object *obj, const char *key, long long *out)
{
    if (obj == NULL || !json_object_is_type(obj, json_type_object)) {
        return SD_LOOKUP_INVALID;
    }
    json_object *value = NULL;
    if (!json_object_object_get_ex(obj, key, &value) || value == NULL) {
        return SD_LOOKUP_MISSING;
    }
    if (json_object_is_type(value, json_type_int)) {
        if (out != NULL) {
            *out = (long long)json_object_get_int64(value);
        }
        return SD_LOOKUP_OK;
    }
    if (json_object_is_type(value, json_type_double)) {
        double d = json_object_get_double(value);
        double int_part = 0.0;
        if (!isfinite(d) || modf(d, &int_part) != 0.0) {
            return SD_LOOKUP_INVALID;
        }
        if (int_part < -9223372036854775808.0 || int_part >= 9223372036854775808.0) {
            return SD_LOOKUP_INVALID;
        }
        if (out != NULL) {
            *out = (long long)int_part;
        }
        return SD_LOOKUP_OK;
    }
    return SD_LOOKUP_INVALID;
}

sd_lookup_t sd_json_get_bool(json_object *obj, const char *key, bool *out)
{
    if (obj == NULL || !json_object_is_type(obj, json_type_object)) {
        return SD_LOOKUP_INVALID;
    }
    json_object *value = NULL;
    if (!json_object_object_get_ex(obj, key, &value) || value == NULL) {
        return SD_LOOKUP_MISSING;
    }
    if (!json_object_is_type(value, json_type_boolean)) {
        return SD_LOOKUP_INVALID;
    }
    if (out != NULL) {
        *out = json_object_get_boolean(value) != 0;
    }
    return SD_LOOKUP_OK;
}

sd_lookup_t sd_json_get_string(json_object *obj, const char *key, const char **out)
{
    if (obj == NULL || !json_object_is_type(obj, json_type_object)) {
        return SD_LOOKUP_INVALID;
    }
    json_object *value = NULL;
    if (!json_object_object_get_ex(obj, key, &value) || value == NULL) {
        return SD_LOOKUP_MISSING;
    }
    if (!json_object_is_type(value, json_type_string)) {
        return SD_LOOKUP_INVALID;
    }
    if (out != NULL) {
        *out = json_object_get_string(value);
    }
    return SD_LOOKUP_OK;
}

sd_lookup_t sd_json_get_window_id(json_object *obj, const char *key, unsigned long *out)
{
    if (obj == NULL || !json_object_is_type(obj, json_type_object)) {
        return SD_LOOKUP_INVALID;
    }
    json_object *value = NULL;
    if (!json_object_object_get_ex(obj, key, &value) || value == NULL) {
        return SD_LOOKUP_MISSING;
    }
    if (json_object_is_type(value, json_type_string)) {
        unsigned long parsed = 0;
        const char *text = json_object_get_string(value);
        if (text == NULL || sd_window_parse_id(text, &parsed) != SD_OK) {
            return SD_LOOKUP_INVALID;
        }
        if (out != NULL) {
            *out = parsed;
        }
        return SD_LOOKUP_OK;
    }
    if (json_object_is_type(value, json_type_int)) {
        int64_t raw = json_object_get_int64(value);
        if (raw < 0 || raw > 0xFFFFFFFFLL) {
            return SD_LOOKUP_INVALID;
        }
        if (out != NULL) {
            *out = (unsigned long)raw;
        }
        return SD_LOOKUP_OK;
    }
    return SD_LOOKUP_INVALID;
}

static json_object *sanitized_string(const char *value)
{
    if (value == NULL) {
        return json_object_new_string("");
    }
    char *clean = sd_utf8_sanitize_copy(value, strlen(value));
    json_object *obj = json_object_new_string(clean);
    free(clean);
    if (obj == NULL) {
        /* json-c allocation failure is unrecoverable for our response object. */
        abort();
    }
    return obj;
}

void sd_response_init(sd_response_t *resp, const char *action, bool success, json_object *id)
{
    if (resp == NULL) {
        return;
    }
    resp->root = json_object_new_object();
    if (resp->root == NULL) {
        abort();
    }
    if (id != NULL) {
        json_object_object_add(resp->root, "id", json_object_get(id));
    }
    json_object_object_add(resp->root, "success", json_object_new_boolean(success));
    json_object_object_add(resp->root, "action",
                           sanitized_string(action != NULL && action[0] != '\0' ? action : "unknown"));
}

void sd_response_free(sd_response_t *resp)
{
    if (resp != NULL && resp->root != NULL) {
        json_object_put(resp->root);
        resp->root = NULL;
    }
}

static json_object *response_root(sd_response_t *resp)
{
    if (resp == NULL) {
        return NULL;
    }
    if (resp->root == NULL) {
        sd_response_init(resp, "unknown", false, NULL);
    }
    return resp->root;
}

void sd_response_add_string(sd_response_t *resp, const char *key, const char *value)
{
    json_object *root = response_root(resp);
    if (root == NULL) {
        return;
    }
    json_object_object_add(root, key, sanitized_string(value));
}

void sd_response_add_int(sd_response_t *resp, const char *key, long long value)
{
    json_object *root = response_root(resp);
    if (root != NULL) {
        json_object_object_add(root, key, json_object_new_int64(value));
    }
}

void sd_response_add_bool(sd_response_t *resp, const char *key, bool value)
{
    json_object *root = response_root(resp);
    if (root != NULL) {
        json_object_object_add(root, key, json_object_new_boolean(value));
    }
}

void sd_response_add_double(sd_response_t *resp, const char *key, double value)
{
    json_object *root = response_root(resp);
    if (root != NULL) {
        json_object_object_add(root, key, json_object_new_double(value));
    }
}

void sd_response_add_null(sd_response_t *resp, const char *key)
{
    json_object *root = response_root(resp);
    if (root != NULL) {
        json_object_object_add(root, key, json_object_new_null());
    }
}

void sd_response_add_json(sd_response_t *resp, const char *key, json_object *value)
{
    json_object *root = response_root(resp);
    if (root == NULL) {
        if (value != NULL) {
            json_object_put(value);
        }
        return;
    }
    if (value == NULL) {
        json_object_object_add(root, key, NULL);
    } else {
        json_object_object_add(root, key, value);
    }
}

void sd_response_set_error(sd_response_t *resp, const char *code, const char *message)
{
    json_object *root = response_root(resp);
    if (root == NULL) {
        return;
    }
    json_object *error = json_object_new_object();
    json_object_object_add(error, "code", sanitized_string(code != NULL ? code : SD_ECODE_INTERNAL_ERROR));
    json_object_object_add(error, "message", sanitized_string(message != NULL ? message : ""));
    json_object_object_add(root, "error", error);
}

void sd_response_set_error_obj(sd_response_t *resp, const sd_error_t *err)
{
    if (err == NULL) {
        sd_response_set_error(resp, SD_ECODE_INTERNAL_ERROR, "Unknown error.");
        return;
    }
    sd_response_set_error(resp, err->code, err->message);
}

void sd_response_add_warning(sd_response_t *resp, const char *message)
{
    json_object *root = response_root(resp);
    if (root == NULL || message == NULL) {
        return;
    }
    json_object *warnings = NULL;
    if (!json_object_object_get_ex(root, "warnings", &warnings) || warnings == NULL ||
        !json_object_is_type(warnings, json_type_array)) {
        warnings = json_object_new_array();
        json_object_object_add(root, "warnings", warnings);
    }
    json_object_array_add(warnings, sanitized_string(message));
}

const char *sd_response_action(const sd_response_t *resp)
{
    if (resp == NULL || resp->root == NULL) {
        return "";
    }
    json_object *value = NULL;
    if (!json_object_object_get_ex(resp->root, "action", &value) || value == NULL) {
        return "";
    }
    const char *s = json_object_get_string(value);
    return s != NULL ? s : "";
}

bool sd_response_success(const sd_response_t *resp)
{
    if (resp == NULL || resp->root == NULL) {
        return false;
    }
    json_object *value = NULL;
    if (!json_object_object_get_ex(resp->root, "success", &value) || value == NULL) {
        return false;
    }
    return json_object_get_boolean(value) != 0;
}

char *sd_response_to_string(const sd_response_t *resp)
{
    if (resp == NULL || resp->root == NULL) {
        return sd_strdup("{}");
    }
    const char *text = json_object_to_json_string_ext(
        resp->root, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
    return sd_strdup(text != NULL ? text : "{}");
}

json_object *sd_json_string(const char *value)
{
    return sanitized_string(value);
}

json_object *sd_displays_json(const sd_displays_t *displays)
{
    json_object *array = json_object_new_array();
    if (displays == NULL || displays->items == NULL) {
        return array;
    }
    for (size_t i = 0; i < displays->count; i++) {
        const sd_display_info_t *d = &displays->items[i];
        json_object *item = json_object_new_object();
        json_object_object_add(item, "id", json_object_new_int(d->id));
        json_object_object_add(item, "name", sanitized_string(d->name));
        json_object_object_add(item, "x", json_object_new_int(d->x));
        json_object_object_add(item, "y", json_object_new_int(d->y));
        json_object_object_add(item, "width", json_object_new_int(d->width));
        json_object_object_add(item, "height", json_object_new_int(d->height));
        json_object_object_add(item, "scale", json_object_new_double(d->scale));
        json_object_object_add(item, "primary", json_object_new_boolean(d->primary));
        json_object_array_add(array, item);
    }
    return array;
}

json_object *sd_virtual_desktop_json(const sd_displays_t *displays)
{
    json_object *obj = json_object_new_object();
    json_object_object_add(obj, "x", json_object_new_int(displays != NULL ? displays->x : 0));
    json_object_object_add(obj, "y", json_object_new_int(displays != NULL ? displays->y : 0));
    json_object_object_add(obj, "width", json_object_new_int(displays != NULL ? displays->width : 0));
    json_object_object_add(obj, "height", json_object_new_int(displays != NULL ? displays->height : 0));
    return obj;
}

json_object *sd_window_info_json(const sd_window_info_t *info)
{
    json_object *obj = json_object_new_object();
    if (info == NULL) {
        return obj;
    }
    json_object_object_add(obj, "id", json_object_new_int64((int64_t)info->id));
    json_object_object_add(obj, "title", sanitized_string(info->title != NULL ? info->title : ""));
    json_object_object_add(obj, "class",
                           sanitized_string(info->class_name != NULL ? info->class_name : ""));
    json_object_object_add(obj, "x", json_object_new_int(info->x));
    json_object_object_add(obj, "y", json_object_new_int(info->y));
    json_object_object_add(obj, "width", json_object_new_int(info->width));
    json_object_object_add(obj, "height", json_object_new_int(info->height));
    json_object_object_add(obj, "minimized", json_object_new_boolean(info->minimized));
    json_object_object_add(obj, "maximized", json_object_new_boolean(info->maximized));
    json_object_object_add(obj, "fullscreen", json_object_new_boolean(info->fullscreen));
    return obj;
}

int sd_json_write_line_fd(int fd, json_object *obj)
{
    if (obj == NULL) {
        return SD_ERR;
    }
    const char *text = json_object_to_json_string_ext(
        obj, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
    if (text == NULL) {
        return SD_ERR;
    }
    size_t len = strlen(text);
    char *line = sd_malloc(len + 2);
    memcpy(line, text, len);
    line[len] = '\n';
    line[len + 1] = '\0';
    int rc = sd_write_all(fd, line, len + 1);
    free(line);
    return rc;
}
