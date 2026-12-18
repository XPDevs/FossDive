/*
 * FossDive -- native Wayland backend through xdg-desktop-portal.
 *
 * Input uses the RemoteDesktop portal (NotifyPointer and NotifyKeyboard
 * methods) and screenshots use the Screenshot portal. Window management, workspaces and
 * the virtual cursor are not available through the portals and are reported as
 * unsupported. Permission prompts use zenity or kdialog when installed, and
 * clipboard access uses wl-copy/wl-paste when installed.
 *
 * The backend is compiled only when libdbus-1 development files are present
 * (SD_HAVE_WAYLAND). Without them the backend selector reports it unavailable.
 */
#include "../../internal.h"

#ifdef SD_HAVE_WAYLAND

#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <dbus/dbus.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <png.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define WL_PORTAL_DEST "org.freedesktop.portal.Desktop"
#define WL_PORTAL_PATH "/org/freedesktop/portal/desktop"
#define WL_REMOTE_IFACE "org.freedesktop.portal.RemoteDesktop"
#define WL_SCREENSHOT_IFACE "org.freedesktop.portal.Screenshot"
#define WL_REQUEST_IFACE "org.freedesktop.portal.Request"
#define WL_SESSION_IFACE "org.freedesktop.portal.Session"
#define WL_MAX_HELD_KEYS 32
#define WL_SCREENSHOT_CACHE_MS 250u

typedef struct sd_wayland {
    DBusConnection *bus;
    char session_handle[256];
    bool session_started;
    bool session_failed;
    sd_error_t session_error;
    unsigned token_counter;

    bool pointer_initialized;
    int pointer_x;
    int pointer_y;

    int32_t held_keys[WL_MAX_HELD_KEYS];
    size_t held_key_count;

    sd_image_t cached_image;
    bool has_cached_image;
    uint64_t cached_at_ms;
    int screen_width;
    int screen_height;

    int prompt_tool; /* 0 = none, 1 = zenity, 2 = kdialog */
    bool has_wl_copy;
    bool has_wl_paste;
} sd_wayland_t;

static sd_wayland_t *wayland_platform(sd_context_t *ctx)
{
    return ctx != NULL ? (sd_wayland_t *)ctx->platform : NULL;
}

static bool find_executable(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return false;
    }
    if (strchr(name, '/') != NULL) {
        return access(name, X_OK) == 0;
    }
    const char *path = getenv("PATH");
    if (path == NULL || path[0] == '\0') {
        path = "/usr/local/bin:/usr/bin:/bin";
    }
    char *copy = sd_strdup(path);
    char *cursor = copy;
    bool found = false;
    while (cursor != NULL && *cursor != '\0') {
        char *next = strchr(cursor, ':');
        if (next != NULL) {
            *next = '\0';
            next++;
        }
        char candidate[SD_PATH_MAX];
        int written = snprintf(candidate, sizeof(candidate), "%s/%s",
                               cursor[0] != '\0' ? cursor : ".", name);
        if (written > 0 && (size_t)written < sizeof(candidate) && access(candidate, X_OK) == 0) {
            found = true;
            break;
        }
        cursor = next;
    }
    free(copy);
    return found;
}

/* ------------------------------------------------------------------------- */
/* D-Bus helpers                                                             */
/* ------------------------------------------------------------------------- */

static void dict_add_string(DBusMessageIter *dict, const char *key, const char *value)
{
    DBusMessageIter entry;
    DBusMessageIter variant;
    (void)dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    (void)dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    (void)dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &variant);
    (void)dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &value);
    (void)dbus_message_iter_close_container(&entry, &variant);
    (void)dbus_message_iter_close_container(dict, &entry);
}

static void dict_add_bool(DBusMessageIter *dict, const char *key, bool value)
{
    DBusMessageIter entry;
    DBusMessageIter variant;
    dbus_bool_t raw = value ? TRUE : FALSE;
    (void)dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    (void)dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    (void)dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &variant);
    (void)dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &raw);
    (void)dbus_message_iter_close_container(&entry, &variant);
    (void)dbus_message_iter_close_container(dict, &entry);
}

static void dict_add_uint32(DBusMessageIter *dict, const char *key, uint32_t value)
{
    DBusMessageIter entry;
    DBusMessageIter variant;
    dbus_uint32_t raw = (dbus_uint32_t)value;
    (void)dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    (void)dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    (void)dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "u", &variant);
    (void)dbus_message_iter_append_basic(&variant, DBUS_TYPE_UINT32, &raw);
    (void)dbus_message_iter_close_container(&entry, &variant);
    (void)dbus_message_iter_close_container(dict, &entry);
}

static void append_object_path(DBusMessageIter *iter, const char *path)
{
    (void)dbus_message_iter_append_basic(iter, DBUS_TYPE_OBJECT_PATH, &path);
}

static void append_string(DBusMessageIter *iter, const char *value)
{
    (void)dbus_message_iter_append_basic(iter, DBUS_TYPE_STRING, &value);
}

static void make_token(sd_wayland_t *w, const char *prefix, char *out, size_t out_size)
{
    w->token_counter++;
    (void)snprintf(out, out_size, "fossdive_%ld_%s_%u", (long)getpid(), prefix, w->token_counter);
}

static void build_request_path(sd_wayland_t *w, const char *token, char *out, size_t out_size)
{
    const char *unique = dbus_bus_get_unique_name(w->bus);
    char sender[128];
    if (unique == NULL) {
        unique = ":0.0";
    }
    if (unique[0] == ':') {
        unique++;
    }
    (void)sd_strlcpy(sender, unique, sizeof(sender));
    for (char *p = sender; *p != '\0'; p++) {
        if (*p == '.') {
            *p = '_';
        }
    }
    (void)snprintf(out, out_size, "/org/freedesktop/portal/desktop/request/%s/%s", sender, token);
}

static bool response_lookup_string(DBusMessage *msg, const char *key, char *out, size_t out_size)
{
    DBusMessageIter iter;
    if (msg == NULL || !dbus_message_iter_init(msg, &iter)) {
        return false;
    }
    if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_UINT32 ||
        !dbus_message_iter_next(&iter) ||
        dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_ARRAY) {
        return false;
    }
    DBusMessageIter array;
    dbus_message_iter_recurse(&iter, &array);
    while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry;
        dbus_message_iter_recurse(&array, &entry);
        if (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_STRING) {
            const char *entry_key = NULL;
            dbus_message_iter_get_basic(&entry, &entry_key);
            if (entry_key != NULL && strcmp(entry_key, key) == 0 &&
                dbus_message_iter_next(&entry) &&
                dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_VARIANT) {
                DBusMessageIter variant;
                dbus_message_iter_recurse(&entry, &variant);
                int type = dbus_message_iter_get_arg_type(&variant);
                if (type == DBUS_TYPE_STRING || type == DBUS_TYPE_OBJECT_PATH) {
                    const char *value = NULL;
                    dbus_message_iter_get_basic(&variant, &value);
                    if (value != NULL) {
                        (void)sd_strlcpy(out, value, out_size);
                        return true;
                    }
                }
            }
        }
        dbus_message_iter_next(&array);
    }
    return false;
}

static int portal_wait_response(sd_wayland_t *w, const char *path, int timeout_ms,
                                uint32_t *code_out, DBusMessage **response_out, sd_error_t *err)
{
    uint64_t deadline = sd_now_ms() + (uint64_t)timeout_ms;
    for (;;) {
        if (!dbus_connection_read_write(w->bus, 50)) {
            sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE,
                         "The session D-Bus connection closed while waiting for the portal.");
            return SD_ERR;
        }
        DBusMessage *msg = NULL;
        while ((msg = dbus_connection_pop_message(w->bus)) != NULL) {
            const char *msg_path = dbus_message_get_path(msg);
            if (dbus_message_is_signal(msg, WL_REQUEST_IFACE, "Response") && msg_path != NULL &&
                strcmp(msg_path, path) == 0) {
                uint32_t code = 0;
                DBusMessageIter iter;
                if (dbus_message_iter_init(msg, &iter) &&
                    dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_UINT32) {
                    dbus_uint32_t raw = 0;
                    dbus_message_iter_get_basic(&iter, &raw);
                    code = (uint32_t)raw;
                }
                if (code_out != NULL) {
                    *code_out = code;
                }
                if (response_out != NULL) {
                    *response_out = dbus_message_ref(msg);
                }
                dbus_message_unref(msg);
                return SD_OK;
            }
            dbus_message_unref(msg);
        }
        if (sd_session_stop_requested()) {
            sd_error_set(err, SD_ECODE_EMERGENCY_STOP, "Session stop requested.");
            return SD_ERR;
        }
        if (sd_now_ms() >= deadline) {
            sd_error_set(err, SD_ECODE_ACTION_TIMEOUT,
                         "Timed out waiting for the desktop portal response.");
            return SD_ERR;
        }
    }
}

static int portal_send_request(sd_wayland_t *w, DBusMessage *msg, const char *token,
                               int timeout_ms, uint32_t *code_out, DBusMessage **response_out,
                               sd_error_t *err)
{
    char predicted[512];
    build_request_path(w, token, predicted, sizeof(predicted));
    char rule[768];
    (void)snprintf(rule, sizeof(rule),
                   "type='signal',interface='%s',member='Response',path='%s'", WL_REQUEST_IFACE,
                   predicted);
    DBusError dbus_err;
    dbus_error_init(&dbus_err);
    dbus_bus_add_match(w->bus, rule, &dbus_err);
    if (dbus_error_is_set(&dbus_err)) {
        sd_error_set(err, SD_ECODE_BACKEND_UNAVAILABLE, "Cannot subscribe to portal responses: %s",
                     dbus_err.message != NULL ? dbus_err.message : "unknown D-Bus error");
        dbus_error_free(&dbus_err);
        return SD_ERR;
    }
    dbus_connection_flush(w->bus);

    DBusMessage *reply = dbus_connection_send_with_reply_and_block(w->bus, msg, 5000, &dbus_err);
    if (reply == NULL) {
        sd_error_set(err, SD_ECODE_BACKEND_UNAVAILABLE, "The desktop portal request failed: %s",
                     dbus_err.message != NULL ? dbus_err.message : "unknown D-Bus error");
        dbus_error_free(&dbus_err);
        dbus_bus_remove_match(w->bus, rule, NULL);
        dbus_connection_flush(w->bus);
        return SD_ERR;
    }

    char actual[512];
    actual[0] = '\0';
    DBusMessageIter iter;
    if (dbus_message_iter_init(reply, &iter) &&
        dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_OBJECT_PATH) {
        const char *path = NULL;
        dbus_message_iter_get_basic(&iter, &path);
        if (path != NULL) {
            (void)sd_strlcpy(actual, path, sizeof(actual));
        }
    }
    dbus_message_unref(reply);
    if (actual[0] == '\0') {
        (void)sd_strlcpy(actual, predicted, sizeof(actual));
    }

    char second_rule[768];
    bool have_second = false;
    if (strcmp(actual, predicted) != 0) {
        (void)snprintf(second_rule, sizeof(second_rule),
                       "type='signal',interface='%s',member='Response',path='%s'",
                       WL_REQUEST_IFACE, actual);
        dbus_bus_add_match(w->bus, second_rule, &dbus_err);
        if (dbus_error_is_set(&dbus_err)) {
            dbus_error_free(&dbus_err);
        } else {
            have_second = true;
        }
        dbus_connection_flush(w->bus);
    }

    int rc = portal_wait_response(w, actual, timeout_ms, code_out, response_out, err);
    dbus_bus_remove_match(w->bus, rule, NULL);
    if (have_second) {
        dbus_bus_remove_match(w->bus, second_rule, NULL);
    }
    dbus_connection_flush(w->bus);
    return rc;
}

static int portal_remote_call(sd_wayland_t *w, DBusMessage *msg, sd_error_t *err)
{
    DBusError dbus_err;
    dbus_error_init(&dbus_err);
    DBusMessage *reply = dbus_connection_send_with_reply_and_block(w->bus, msg, 3000, &dbus_err);
    if (reply == NULL) {
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "Wayland portal input call failed: %s",
                     dbus_err.message != NULL ? dbus_err.message : "unknown D-Bus error");
        dbus_error_free(&dbus_err);
        return SD_ERR;
    }
    dbus_message_unref(reply);
    return SD_OK;
}

/* ------------------------------------------------------------------------- */
/* RemoteDesktop session                                                     */
/* ------------------------------------------------------------------------- */

static int wayland_start_session(sd_context_t *ctx, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    char token[96];
    char session_token[96];
    DBusMessageIter iter;
    DBusMessageIter dict;
    uint32_t code = 0;
    DBusMessage *response = NULL;

    make_token(w, "create", token, sizeof(token));
    make_token(w, "session", session_token, sizeof(session_token));
    DBusMessage *msg = dbus_message_new_method_call(WL_PORTAL_DEST, WL_PORTAL_PATH,
                                                    WL_REMOTE_IFACE, "CreateSession");
    if (msg == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot allocate a D-Bus message.");
        return SD_ERR;
    }
    dbus_message_iter_init_append(msg, &iter);
    (void)dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    dict_add_string(&dict, "handle_token", token);
    dict_add_string(&dict, "session_handle_token", session_token);
    (void)dbus_message_iter_close_container(&iter, &dict);
    int rc = portal_send_request(w, msg, token, 120000, &code, &response, err);
    dbus_message_unref(msg);
    if (rc != SD_OK) {
        return SD_ERR;
    }
    if (code != 0) {
        if (response != NULL) {
            dbus_message_unref(response);
        }
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "The Wayland remote desktop session request was denied (response %u).", code);
        return SD_ERR;
    }
    char session[256];
    if (response == NULL ||
        !response_lookup_string(response, "session_handle", session, sizeof(session))) {
        if (response != NULL) {
            dbus_message_unref(response);
        }
        sd_error_set(err, SD_ECODE_BACKEND_UNAVAILABLE,
                     "The desktop portal did not return a remote desktop session handle.");
        return SD_ERR;
    }
    dbus_message_unref(response);
    response = NULL;
    (void)sd_strlcpy(w->session_handle, session, sizeof(w->session_handle));

    make_token(w, "devices", token, sizeof(token));
    msg = dbus_message_new_method_call(WL_PORTAL_DEST, WL_PORTAL_PATH, WL_REMOTE_IFACE,
                                       "SelectDevices");
    if (msg == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot allocate a D-Bus message.");
        return SD_ERR;
    }
    dbus_message_iter_init_append(msg, &iter);
    append_object_path(&iter, w->session_handle);
    (void)dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    dict_add_string(&dict, "handle_token", token);
    dict_add_uint32(&dict, "types", 3); /* keyboard (1) + pointer (2) */
    (void)dbus_message_iter_close_container(&iter, &dict);
    rc = portal_send_request(w, msg, token, 30000, &code, &response, err);
    dbus_message_unref(msg);
    if (rc != SD_OK) {
        return SD_ERR;
    }
    if (response != NULL) {
        dbus_message_unref(response);
        response = NULL;
    }
    if (code != 0) {
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "The desktop portal rejected the input device selection (response %u).", code);
        return SD_ERR;
    }

    make_token(w, "start", token, sizeof(token));
    msg = dbus_message_new_method_call(WL_PORTAL_DEST, WL_PORTAL_PATH, WL_REMOTE_IFACE, "Start");
    if (msg == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot allocate a D-Bus message.");
        return SD_ERR;
    }
    dbus_message_iter_init_append(msg, &iter);
    append_object_path(&iter, w->session_handle);
    append_string(&iter, "");
    (void)dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    dict_add_string(&dict, "handle_token", token);
    (void)dbus_message_iter_close_container(&iter, &dict);
    rc = portal_send_request(w, msg, token, 120000, &code, &response, err);
    dbus_message_unref(msg);
    if (rc != SD_OK) {
        return SD_ERR;
    }
    if (response != NULL) {
        dbus_message_unref(response);
    }
    if (code != 0) {
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "The Wayland remote desktop permission request was denied or cancelled "
                     "(response %u).",
                     code);
        return SD_ERR;
    }
    w->session_started = true;
    return SD_OK;
}

static int wayland_ensure_session(sd_context_t *ctx, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (w == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "The Wayland backend is not connected.");
        return SD_ERR;
    }
    if (w->session_started) {
        return SD_OK;
    }
    if (w->session_failed) {
        sd_error_copy(err, &w->session_error);
        return SD_ERR;
    }
    sd_error_t local;
    sd_error_clear(&local);
    if (wayland_start_session(ctx, &local) != SD_OK) {
        w->session_failed = true;
        sd_error_copy(&w->session_error, &local);
        sd_error_copy(err, &local);
        return SD_ERR;
    }
    return SD_OK;
}

/* ------------------------------------------------------------------------- */
/* Screenshot portal                                                         */
/* ------------------------------------------------------------------------- */

static bool uri_to_path(const char *uri, char *out, size_t out_size, sd_error_t *err)
{
    if (uri == NULL) {
        sd_error_set(err, SD_ECODE_SCREENSHOT_FAILED, "The portal returned an empty screenshot URI.");
        return false;
    }
    const char *path = uri;
    if (strncmp(uri, "file://", 7) == 0) {
        path = uri + 7;
        if (strncmp(path, "localhost/", 10) == 0) {
            path += 9;
        }
    }
    if (path[0] != '/') {
        sd_error_set(err, SD_ECODE_SCREENSHOT_FAILED,
                     "The portal returned an unsupported screenshot URI.");
        return false;
    }
    size_t used = 0;
    for (const char *p = path; *p != '\0'; p++) {
        char c = *p;
        if (c == '%' && p[1] != '\0' && p[2] != '\0') {
            int hi = 0;
            int lo = 0;
            char h = p[1];
            char l = p[2];
            if (h >= '0' && h <= '9') {
                hi = h - '0';
            } else if (h >= 'a' && h <= 'f') {
                hi = h - 'a' + 10;
            } else if (h >= 'A' && h <= 'F') {
                hi = h - 'A' + 10;
            } else {
                hi = -1;
            }
            if (l >= '0' && l <= '9') {
                lo = l - '0';
            } else if (l >= 'a' && l <= 'f') {
                lo = l - 'a' + 10;
            } else if (l >= 'A' && l <= 'F') {
                lo = l - 'A' + 10;
            } else {
                lo = -1;
            }
            if (hi >= 0 && lo >= 0) {
                c = (char)((hi << 4) | lo);
                p += 2;
            }
        }
        if (used + 1 >= out_size) {
            sd_error_set(err, SD_ECODE_SCREENSHOT_FAILED, "The screenshot path is too long.");
            return false;
        }
        out[used++] = c;
    }
    out[used] = '\0';
    return true;
}

static int decode_png_file(const char *path, sd_image_t *out, sd_error_t *err)
{
    memset(out, 0, sizeof(*out));
    png_image image;
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&image, path)) {
        sd_error_set(err, SD_ECODE_SCREENSHOT_FAILED, "Cannot read the portal screenshot: %s",
                     image.message[0] != '\0' ? image.message : "unknown PNG error");
        return SD_ERR;
    }
    if ((uint64_t)image.width * (uint64_t)image.height > SD_MAX_CAPTURE_PIXELS) {
        png_image_free(&image);
        sd_error_set(err, SD_ECODE_IMAGE_TOO_LARGE, "The portal screenshot is too large.");
        return SD_ERR;
    }
    image.format = PNG_FORMAT_RGB;
    size_t size = (size_t)PNG_IMAGE_SIZE(image);
    unsigned char *rgb = malloc(size);
    if (rgb == NULL) {
        png_image_free(&image);
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Out of memory reading the screenshot.");
        return SD_ERR;
    }
    if (!png_image_finish_read(&image, NULL, rgb, 0, NULL)) {
        free(rgb);
        sd_error_set(err, SD_ECODE_SCREENSHOT_FAILED, "Cannot decode the portal screenshot: %s",
                     image.message[0] != '\0' ? image.message : "unknown PNG error");
        png_image_free(&image);
        return SD_ERR;
    }
    out->width = (int)image.width;
    out->height = (int)image.height;
    out->rgb = rgb;
    out->rgb_size = size;
    png_image_free(&image);
    return SD_OK;
}

static int wayland_take_screenshot(sd_context_t *ctx, sd_image_t *out, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    memset(out, 0, sizeof(*out));
    char token[96];
    make_token(w, "shot", token, sizeof(token));
    DBusMessage *msg = dbus_message_new_method_call(WL_PORTAL_DEST, WL_PORTAL_PATH,
                                                    WL_SCREENSHOT_IFACE, "Screenshot");
    if (msg == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot allocate a D-Bus message.");
        return SD_ERR;
    }
    DBusMessageIter iter;
    DBusMessageIter dict;
    dbus_message_iter_init_append(msg, &iter);
    append_string(&iter, "");
    (void)dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    dict_add_string(&dict, "handle_token", token);
    dict_add_bool(&dict, "interactive", false);
    (void)dbus_message_iter_close_container(&iter, &dict);

    uint32_t code = 0;
    DBusMessage *response = NULL;
    int rc = portal_send_request(w, msg, token, 120000, &code, &response, err);
    dbus_message_unref(msg);
    if (rc != SD_OK) {
        return SD_ERR;
    }
    if (code != 0) {
        if (response != NULL) {
            dbus_message_unref(response);
        }
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "The Wayland screenshot request was denied or cancelled (response %u).", code);
        return SD_ERR;
    }
    char uri[2048];
    if (response == NULL || !response_lookup_string(response, "uri", uri, sizeof(uri))) {
        if (response != NULL) {
            dbus_message_unref(response);
        }
        sd_error_set(err, SD_ECODE_SCREENSHOT_FAILED,
                     "The desktop portal did not return a screenshot URI.");
        return SD_ERR;
    }
    dbus_message_unref(response);

    char path[SD_PATH_MAX];
    if (!uri_to_path(uri, path, sizeof(path), err)) {
        return SD_ERR;
    }
    rc = decode_png_file(path, out, err);
    (void)unlink(path);
    return rc;
}

static int wayland_ensure_screen(sd_context_t *ctx, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (w->has_cached_image && w->screen_width > 0 && w->screen_height > 0) {
        return SD_OK;
    }
    sd_image_t image;
    if (wayland_take_screenshot(ctx, &image, err) != SD_OK) {
        return SD_ERR;
    }
    if (w->has_cached_image) {
        sd_image_free(&w->cached_image);
    }
    w->cached_image = image;
    w->has_cached_image = true;
    w->cached_at_ms = sd_now_ms();
    w->screen_width = image.width;
    w->screen_height = image.height;
    if (!w->pointer_initialized) {
        w->pointer_x = image.width / 2;
        w->pointer_y = image.height / 2;
        w->pointer_initialized = true;
    }
    return SD_OK;
}

static int wayland_get_displays(sd_context_t *ctx, sd_displays_t *out, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (w == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "The Wayland backend is not connected.");
        return SD_ERR;
    }
    if (wayland_ensure_screen(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    sd_displays_init(out);
    out->x = 0;
    out->y = 0;
    out->width = w->screen_width;
    out->height = w->screen_height;
    out->scale = 1.0;
    out->items = sd_calloc(1, sizeof(*out->items));
    out->count = 1;
    sd_display_info_t *display = &out->items[0];
    display->id = 0;
    (void)sd_strlcpy(display->name, "wayland-output", sizeof(display->name));
    display->x = 0;
    display->y = 0;
    display->width = w->screen_width;
    display->height = w->screen_height;
    display->scale = 1.0;
    display->primary = true;
    return SD_OK;
}

static int crop_image_copy(const sd_image_t *src, int x, int y, int width, int height,
                           sd_image_t *out, sd_error_t *err)
{
    memset(out, 0, sizeof(*out));
    if (src == NULL || src->rgb == NULL || width <= 0 || height <= 0 || x < 0 || y < 0 ||
        (long long)x + width > src->width || (long long)y + height > src->height) {
        sd_error_set(err, SD_ECODE_INVALID_REGION,
                     "Region (%d, %d) %dx%d is outside the Wayland screen (%dx%d).", x, y, width,
                     height, src != NULL ? src->width : 0, src != NULL ? src->height : 0);
        return SD_ERR;
    }
    size_t row_bytes = (size_t)width * 3u;
    size_t size = row_bytes * (size_t)height;
    unsigned char *rgb = malloc(size);
    if (rgb == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Out of memory cropping the screenshot.");
        return SD_ERR;
    }
    for (int row = 0; row < height; row++) {
        const unsigned char *source =
            src->rgb + ((size_t)(y + row) * (size_t)src->width + (size_t)x) * 3u;
        memcpy(rgb + (size_t)row * row_bytes, source, row_bytes);
    }
    out->width = width;
    out->height = height;
    out->rgb = rgb;
    out->rgb_size = size;
    return SD_OK;
}

static int wayland_capture_region(sd_context_t *ctx, int x, int y, int width, int height,
                                  sd_image_t *out, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (w == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "The Wayland backend is not connected.");
        return SD_ERR;
    }
    if (wayland_ensure_screen(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_now_ms() - w->cached_at_ms > WL_SCREENSHOT_CACHE_MS) {
        sd_image_t fresh;
        if (wayland_take_screenshot(ctx, &fresh, err) != SD_OK) {
            return SD_ERR;
        }
        sd_image_free(&w->cached_image);
        w->cached_image = fresh;
        w->cached_at_ms = sd_now_ms();
        w->screen_width = fresh.width;
        w->screen_height = fresh.height;
    }
    return crop_image_copy(&w->cached_image, x, y, width, height, out, err);
}

static int wayland_capture_window(sd_context_t *ctx, unsigned long window, sd_image_t *out,
                                  sd_error_t *err)
{
    (void)ctx;
    (void)window;
    memset(out, 0, sizeof(*out));
    sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                 "Window capture is not supported on the Wayland backend.");
    return SD_ERR;
}

/* ------------------------------------------------------------------------- */
/* RemoteDesktop input                                                       */
/* ------------------------------------------------------------------------- */

static int wayland_send_keysym(sd_wayland_t *w, int32_t keysym, bool down, sd_error_t *err)
{
    DBusMessage *msg = dbus_message_new_method_call(WL_PORTAL_DEST, WL_PORTAL_PATH,
                                                    WL_REMOTE_IFACE, "NotifyKeyboardKeysym");
    if (msg == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot allocate a D-Bus message.");
        return SD_ERR;
    }
    DBusMessageIter iter;
    DBusMessageIter dict;
    dbus_message_iter_init_append(msg, &iter);
    append_object_path(&iter, w->session_handle);
    (void)dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    (void)dbus_message_iter_close_container(&iter, &dict);
    dbus_int32_t raw_sym = (dbus_int32_t)keysym;
    dbus_uint32_t state = down ? 1u : 0u;
    (void)dbus_message_iter_append_basic(&iter, DBUS_TYPE_INT32, &raw_sym);
    (void)dbus_message_iter_append_basic(&iter, DBUS_TYPE_UINT32, &state);
    int rc = portal_remote_call(w, msg, err);
    dbus_message_unref(msg);
    return rc;
}

static int wayland_send_pointer_motion(sd_wayland_t *w, double dx, double dy, sd_error_t *err)
{
    DBusMessage *msg = dbus_message_new_method_call(WL_PORTAL_DEST, WL_PORTAL_PATH,
                                                    WL_REMOTE_IFACE, "NotifyPointerMotion");
    if (msg == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot allocate a D-Bus message.");
        return SD_ERR;
    }
    DBusMessageIter iter;
    DBusMessageIter dict;
    dbus_message_iter_init_append(msg, &iter);
    append_object_path(&iter, w->session_handle);
    (void)dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    (void)dbus_message_iter_close_container(&iter, &dict);
    (void)dbus_message_iter_append_basic(&iter, DBUS_TYPE_DOUBLE, &dx);
    (void)dbus_message_iter_append_basic(&iter, DBUS_TYPE_DOUBLE, &dy);
    int rc = portal_remote_call(w, msg, err);
    dbus_message_unref(msg);
    return rc;
}

static int wayland_send_pointer_motion_abs(sd_wayland_t *w, double x, double y, sd_error_t *err)
{
    DBusMessage *msg = dbus_message_new_method_call(WL_PORTAL_DEST, WL_PORTAL_PATH,
                                                    WL_REMOTE_IFACE,
                                                    "NotifyPointerMotionAbsolute");
    if (msg == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot allocate a D-Bus message.");
        return SD_ERR;
    }
    DBusMessageIter iter;
    DBusMessageIter dict;
    dbus_message_iter_init_append(msg, &iter);
    append_object_path(&iter, w->session_handle);
    (void)dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    (void)dbus_message_iter_close_container(&iter, &dict);
    dbus_uint32_t stream = 0;
    (void)dbus_message_iter_append_basic(&iter, DBUS_TYPE_UINT32, &stream);
    (void)dbus_message_iter_append_basic(&iter, DBUS_TYPE_DOUBLE, &x);
    (void)dbus_message_iter_append_basic(&iter, DBUS_TYPE_DOUBLE, &y);
    int rc = portal_remote_call(w, msg, err);
    dbus_message_unref(msg);
    return rc;
}

static int wayland_send_pointer_button(sd_wayland_t *w, int32_t button, bool down, sd_error_t *err)
{
    DBusMessage *msg = dbus_message_new_method_call(WL_PORTAL_DEST, WL_PORTAL_PATH,
                                                    WL_REMOTE_IFACE, "NotifyPointerButton");
    if (msg == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot allocate a D-Bus message.");
        return SD_ERR;
    }
    DBusMessageIter iter;
    DBusMessageIter dict;
    dbus_message_iter_init_append(msg, &iter);
    append_object_path(&iter, w->session_handle);
    (void)dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    (void)dbus_message_iter_close_container(&iter, &dict);
    dbus_int32_t raw_button = (dbus_int32_t)button;
    dbus_uint32_t state = down ? 1u : 0u;
    (void)dbus_message_iter_append_basic(&iter, DBUS_TYPE_INT32, &raw_button);
    (void)dbus_message_iter_append_basic(&iter, DBUS_TYPE_UINT32, &state);
    int rc = portal_remote_call(w, msg, err);
    dbus_message_unref(msg);
    return rc;
}

static int wayland_send_axis_discrete(sd_wayland_t *w, uint32_t axis, int32_t steps,
                                      sd_error_t *err)
{
    DBusMessage *msg = dbus_message_new_method_call(WL_PORTAL_DEST, WL_PORTAL_PATH,
                                                    WL_REMOTE_IFACE,
                                                    "NotifyPointerAxisDiscrete");
    if (msg == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot allocate a D-Bus message.");
        return SD_ERR;
    }
    DBusMessageIter iter;
    DBusMessageIter dict;
    dbus_message_iter_init_append(msg, &iter);
    append_object_path(&iter, w->session_handle);
    (void)dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    (void)dbus_message_iter_close_container(&iter, &dict);
    dbus_uint32_t raw_axis = (dbus_uint32_t)axis;
    dbus_int32_t raw_steps = (dbus_int32_t)steps;
    (void)dbus_message_iter_append_basic(&iter, DBUS_TYPE_UINT32, &raw_axis);
    (void)dbus_message_iter_append_basic(&iter, DBUS_TYPE_INT32, &raw_steps);
    int rc = portal_remote_call(w, msg, err);
    dbus_message_unref(msg);
    return rc;
}

static int wayland_cursor_get(sd_context_t *ctx, int *x, int *y, int *screen, sd_error_t *err)
{
    (void)err;
    sd_wayland_t *w = wayland_platform(ctx);
    if (w == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "The Wayland backend is not connected.");
        return SD_ERR;
    }
    if (x != NULL) {
        *x = w->pointer_x;
    }
    if (y != NULL) {
        *y = w->pointer_y;
    }
    if (screen != NULL) {
        *screen = 0;
    }
    return SD_OK;
}

static int wayland_cursor_move_abs(sd_context_t *ctx, int x, int y, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (wayland_ensure_session(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    sd_error_t absolute_err;
    sd_error_clear(&absolute_err);
    if (wayland_send_pointer_motion_abs(w, (double)x, (double)y, &absolute_err) == SD_OK) {
        w->pointer_x = x;
        w->pointer_y = y;
        w->pointer_initialized = true;
        return SD_OK;
    }
    double dx = (double)(x - w->pointer_x);
    double dy = (double)(y - w->pointer_y);
    if (wayland_send_pointer_motion(w, dx, dy, err) != SD_OK) {
        return SD_ERR;
    }
    w->pointer_x = x;
    w->pointer_y = y;
    w->pointer_initialized = true;
    return SD_OK;
}

static int wayland_cursor_move_rel(sd_context_t *ctx, int dx, int dy, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (wayland_ensure_session(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (wayland_send_pointer_motion(w, (double)dx, (double)dy, err) != SD_OK) {
        return SD_ERR;
    }
    w->pointer_x += dx;
    w->pointer_y += dy;
    w->pointer_initialized = true;
    return SD_OK;
}

static int wayland_mouse_button(sd_context_t *ctx, int button, bool down, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (wayland_ensure_session(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    int32_t evdev = 0;
    if (button == SD_MOUSE_LEFT) {
        evdev = 272; /* BTN_LEFT */
    } else if (button == SD_MOUSE_RIGHT) {
        evdev = 273; /* BTN_RIGHT */
    } else if (button == SD_MOUSE_MIDDLE) {
        evdev = 274; /* BTN_MIDDLE */
    } else {
        sd_error_set(err, SD_ECODE_INVALID_BUTTON, "Unsupported mouse button.");
        return SD_ERR;
    }
    return wayland_send_pointer_button(w, evdev, down, err);
}

static int wayland_mouse_scroll(sd_context_t *ctx, int direction, int amount, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (wayland_ensure_session(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    uint32_t axis = 0;
    int32_t steps = amount;
    if (direction == SD_SCROLL_UP) {
        axis = 0;
        steps = -amount;
    } else if (direction == SD_SCROLL_DOWN) {
        axis = 0;
        steps = amount;
    } else if (direction == SD_SCROLL_LEFT) {
        axis = 1;
        steps = -amount;
    } else if (direction == SD_SCROLL_RIGHT) {
        axis = 1;
        steps = amount;
    } else {
        sd_error_set(err, SD_ECODE_INVALID_DIRECTION, "Unsupported scroll direction.");
        return SD_ERR;
    }
    return wayland_send_axis_discrete(w, axis, steps, err);
}

static int wayland_key_name_to_keysym(const char *key, int32_t *out, sd_error_t *err)
{
    char name[SD_KEY_NAME_MAX];
    if (key == NULL || strlen(key) >= sizeof(name)) {
        sd_error_set(err, SD_ECODE_INVALID_KEY, "Key name is empty or too long.");
        return SD_ERR;
    }
    (void)sd_strlcpy(name, key, sizeof(name));
    sd_trim(name);
    if (name[0] == '\0') {
        sd_error_set(err, SD_ECODE_INVALID_KEY, "Key name cannot be empty.");
        return SD_ERR;
    }
    static const struct {
        const char *name;
        KeySym sym;
    } aliases[] = {
        {"ENTER", XK_Return},       {"RETURN", XK_Return},       {"ESC", XK_Escape},
        {"ESCAPE", XK_Escape},      {"TAB", XK_Tab},             {"SPACE", XK_space},
        {"BACKSPACE", XK_BackSpace}, {"DELETE", XK_Delete},      {"DEL", XK_Delete},
        {"HOME", XK_Home},          {"END", XK_End},             {"PAGEUP", XK_Page_Up},
        {"PAGE_UP", XK_Page_Up},    {"PAGEDOWN", XK_Page_Down},  {"PAGE_DOWN", XK_Page_Down},
        {"UP", XK_Up},              {"DOWN", XK_Down},           {"LEFT", XK_Left},
        {"RIGHT", XK_Right},        {"SHIFT", XK_Shift_L},       {"CTRL", XK_Control_L},
        {"CONTROL", XK_Control_L},  {"ALT", XK_Alt_L},           {"SUPER", XK_Super_L},
        {"META", XK_Super_L},       {"WIN", XK_Super_L},         {"CAPSLOCK", XK_Caps_Lock},
        {"CAPS_LOCK", XK_Caps_Lock}, {"INSERT", XK_Insert},      {"INS", XK_Insert},
        {"PRINTSCREEN", XK_Print},  {"MENU", XK_Menu},           {"PAUSE", XK_Pause}
    };
    for (size_t i = 0; i < sizeof(aliases) / sizeof(aliases[0]); i++) {
        if (sd_strcasecmp_ascii(name, aliases[i].name) == 0) {
            *out = (int32_t)aliases[i].sym;
            return SD_OK;
        }
    }
    if ((name[0] == 'F' || name[0] == 'f') && name[1] >= '1' && name[1] <= '9') {
        int number = 0;
        if (sd_parse_int_range(name + 1, 1, 12, &number)) {
            *out = (int32_t)(XK_F1 + (KeySym)(number - 1));
            return SD_OK;
        }
    }
    KeySym sym = XStringToKeysym(name);
    if (sym == NoSymbol) {
        sd_error_set(err, SD_ECODE_INVALID_KEY, "Unknown key name '%s'.", name);
        return SD_ERR;
    }
    *out = (int32_t)sym;
    return SD_OK;
}

static int wayland_type_text(sd_context_t *ctx, const char *text, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (wayland_ensure_session(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (text == NULL) {
        text = "";
    }
    size_t length = strlen(text);
    size_t offset = 0;
    while (offset < length) {
        if (sd_action_timed_out(ctx)) {
            sd_error_set(err, SD_ECODE_ACTION_TIMEOUT,
                         "Typing exceeded the action_timeout_ms limit of %d ms.",
                         ctx->config.action_timeout_ms);
            return SD_ERR;
        }
        uint32_t cp = 0;
        size_t used = sd_utf8_decode(text + offset, length - offset, &cp);
        if (used == 0) {
            sd_error_set(err, SD_ECODE_INVALID_TEXT, "Text is not valid UTF-8.");
            return SD_ERR;
        }
        offset += used;
        if (cp == '\r') {
            continue;
        }
        int32_t keysym = 0;
        if (cp == '\n') {
            keysym = (int32_t)XK_Return;
        } else if (cp == '\t') {
            keysym = (int32_t)XK_Tab;
        } else if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F)) {
            sd_error_set(err, SD_ECODE_UNSUPPORTED_CHARACTER,
                         "Character U+%04X is a control character and cannot be typed with "
                         "keyboard_type; use keyboard_press for special keys.",
                         cp);
            return SD_ERR;
        } else if (cp < 0x80) {
            keysym = (int32_t)cp;
        } else {
            keysym = (int32_t)(0x01000000u | cp);
        }
        if (wayland_send_keysym(w, keysym, true, err) != SD_OK ||
            wayland_send_keysym(w, keysym, false, err) != SD_OK) {
            return SD_ERR;
        }
        if (ctx->config.typing_delay_ms > 0) {
            int delay = ctx->config.typing_delay_ms;
            uint64_t remaining = sd_action_remaining_ms(ctx);
            if (remaining != UINT64_MAX && remaining < (uint64_t)delay) {
                delay = (int)remaining;
            }
            if (delay > 0) {
                sd_sleep_ms(delay);
            }
        }
    }
    if (sd_action_timed_out(ctx)) {
        sd_error_set(err, SD_ECODE_ACTION_TIMEOUT,
                     "Typing exceeded the action_timeout_ms limit of %d ms.",
                     ctx->config.action_timeout_ms);
        return SD_ERR;
    }
    return SD_OK;
}

static int wayland_key_tap(sd_context_t *ctx, const char *key, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (wayland_ensure_session(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    int32_t keysym = 0;
    if (wayland_key_name_to_keysym(key, &keysym, err) != SD_OK) {
        return SD_ERR;
    }
    if (wayland_send_keysym(w, keysym, true, err) != SD_OK) {
        return SD_ERR;
    }
    return wayland_send_keysym(w, keysym, false, err);
}

static bool wayland_key_is_held(sd_wayland_t *w, int32_t keysym)
{
    for (size_t i = 0; i < w->held_key_count; i++) {
        if (w->held_keys[i] == keysym) {
            return true;
        }
    }
    return false;
}

static int wayland_key_hold(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err)
{
    if (changed != NULL) {
        *changed = false;
    }
    sd_wayland_t *w = wayland_platform(ctx);
    if (wayland_ensure_session(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    int32_t keysym = 0;
    if (wayland_key_name_to_keysym(key, &keysym, err) != SD_OK) {
        return SD_ERR;
    }
    if (wayland_key_is_held(w, keysym)) {
        return SD_OK;
    }
    if (w->held_key_count >= WL_MAX_HELD_KEYS) {
        sd_error_set(err, SD_ECODE_INVALID_STATE, "Too many keys are held at once.");
        return SD_ERR;
    }
    if (wayland_send_keysym(w, keysym, true, err) != SD_OK) {
        return SD_ERR;
    }
    w->held_keys[w->held_key_count++] = keysym;
    if (changed != NULL) {
        *changed = true;
    }
    return SD_OK;
}

static int wayland_key_release(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err)
{
    if (changed != NULL) {
        *changed = false;
    }
    sd_wayland_t *w = wayland_platform(ctx);
    if (wayland_ensure_session(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    int32_t keysym = 0;
    if (wayland_key_name_to_keysym(key, &keysym, err) != SD_OK) {
        return SD_ERR;
    }
    bool found = false;
    for (size_t i = 0; i < w->held_key_count; i++) {
        if (w->held_keys[i] == keysym) {
            found = true;
            w->held_keys[i] = w->held_keys[w->held_key_count - 1];
            w->held_key_count--;
            break;
        }
    }
    if (wayland_send_keysym(w, keysym, false, err) != SD_OK) {
        return SD_ERR;
    }
    if (changed != NULL) {
        *changed = found;
    }
    return SD_OK;
}

static int wayland_hotkey(sd_context_t *ctx, const char *combo, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (wayland_ensure_session(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (combo == NULL || strlen(combo) >= SD_KEY_COMBO_MAX) {
        sd_error_set(err, SD_ECODE_INVALID_KEY_COMBO, "Key combination is empty or too long.");
        return SD_ERR;
    }
    char copy[SD_KEY_COMBO_MAX];
    (void)sd_strlcpy(copy, combo, sizeof(copy));
    char *tokens[SD_KEY_COMBO_KEYS_MAX];
    size_t count = 0;
    char *cursor = copy;
    while (cursor != NULL && *cursor != '\0') {
        if (count >= SD_KEY_COMBO_KEYS_MAX) {
            sd_error_set(err, SD_ECODE_INVALID_KEY_COMBO,
                         "A hotkey can contain at most %d keys.", SD_KEY_COMBO_KEYS_MAX);
            return SD_ERR;
        }
        char *plus = strchr(cursor, '+');
        if (plus != NULL) {
            *plus = '\0';
            plus++;
        }
        sd_trim(cursor);
        if (cursor[0] == '\0') {
            sd_error_set(err, SD_ECODE_INVALID_KEY_COMBO, "Key combination has an empty key.");
            return SD_ERR;
        }
        tokens[count++] = cursor;
        cursor = plus;
    }
    if (count == 0) {
        sd_error_set(err, SD_ECODE_INVALID_KEY_COMBO, "Key combination cannot be empty.");
        return SD_ERR;
    }
    int32_t keysyms[SD_KEY_COMBO_KEYS_MAX];
    for (size_t i = 0; i < count; i++) {
        if (wayland_key_name_to_keysym(tokens[i], &keysyms[i], err) != SD_OK) {
            return SD_ERR;
        }
    }
    size_t pressed = 0;
    for (size_t i = 0; i < count; i++) {
        if (wayland_send_keysym(w, keysyms[i], true, err) != SD_OK) {
            for (size_t j = pressed; j > 0; j--) {
                sd_error_t ignored;
                sd_error_clear(&ignored);
                (void)wayland_send_keysym(w, keysyms[j - 1], false, &ignored);
            }
            return SD_ERR;
        }
        pressed++;
    }
    int result = SD_OK;
    for (size_t i = count; i > 0; i--) {
        sd_error_t release_err;
        sd_error_clear(&release_err);
        if (wayland_send_keysym(w, keysyms[i - 1], false, &release_err) != SD_OK &&
            result == SD_OK) {
            sd_error_copy(err, &release_err);
            result = SD_ERR;
        }
    }
    return result;
}

static void wayland_release_all_keys(sd_context_t *ctx)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (w == NULL || !w->session_started) {
        return;
    }
    for (size_t i = 0; i < w->held_key_count; i++) {
        sd_error_t ignored;
        sd_error_clear(&ignored);
        (void)wayland_send_keysym(w, w->held_keys[i], false, &ignored);
    }
    w->held_key_count = 0;
}

/* ------------------------------------------------------------------------- */
/* Permission prompt and clipboard helpers                                   */
/* ------------------------------------------------------------------------- */

static int wayland_permission_prompt(sd_context_t *ctx, const char *title, const char *message,
                                     bool *granted, bool *timed_out, sd_error_t *err)
{
    if (granted != NULL) {
        *granted = false;
    }
    if (timed_out != NULL) {
        *timed_out = false;
    }
    sd_wayland_t *w = wayland_platform(ctx);
    if (w == NULL || w->prompt_tool == 0) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "No permission dialog tool was found. Install zenity or kdialog.");
        return SD_ERR;
    }
    const char *safe_title = title != NULL && title[0] != '\0' ? title : "FossDive permission request";
    const char *safe_message = message != NULL ? message : "";
    const char *tool = w->prompt_tool == 1 ? "zenity" : "kdialog";
    char *argv_zenity[] = {(char *)"zenity", (char *)"--question", (char *)"--title",
                           (char *)safe_title, (char *)"--text", (char *)safe_message,
                           (char *)"--ok-label", (char *)"Allow", (char *)"--cancel-label",
                           (char *)"Deny", (char *)"--width", (char *)"520", NULL};
    char *argv_kdialog[] = {(char *)"kdialog", (char *)"--title", (char *)safe_title,
                            (char *)"--yesno", (char *)safe_message, (char *)"--yes-label",
                            (char *)"Allow", (char *)"--no-label", (char *)"Deny", NULL};
    pid_t pid = fork();
    if (pid < 0) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot start the permission dialog: %s",
                     strerror(errno));
        return SD_ERR;
    }
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            (void)dup2(devnull, STDIN_FILENO);
            (void)dup2(devnull, STDOUT_FILENO);
            (void)dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                close(devnull);
            }
        }
        if (w->prompt_tool == 1) {
            execvp(tool, argv_zenity);
        } else {
            execvp(tool, argv_kdialog);
        }
        _exit(127);
    }

    uint64_t deadline = 0;
    if (ctx->config.permission_timeout_seconds > 0) {
        deadline = sd_now_ms() + (uint64_t)ctx->config.permission_timeout_seconds * 1000u;
    }
    int status = 0;
    bool timed = false;
    for (;;) {
        pid_t waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid) {
            break;
        }
        if (waited < 0 && errno != EINTR) {
            sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot wait for the permission dialog: %s",
                         strerror(errno));
            return SD_ERR;
        }
        if (sd_session_stop_requested()) {
            (void)kill(pid, SIGTERM);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            }
            return SD_OK;
        }
        if (deadline != 0 && sd_now_ms() >= deadline) {
            timed = true;
            (void)kill(pid, SIGTERM);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            }
            break;
        }
        sd_sleep_ms(50);
    }
    if (timed) {
        if (timed_out != NULL) {
            *timed_out = true;
        }
        return SD_OK;
    }
    if (granted != NULL) {
        *granted = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }
    return SD_OK;
}

static bool write_all_fd(int fd, const void *data, size_t length)
{
    const unsigned char *cursor = (const unsigned char *)data;
    while (length > 0) {
        ssize_t written = write(fd, cursor, length);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (written == 0) {
            return false;
        }
        cursor += written;
        length -= (size_t)written;
    }
    return true;
}

static int wayland_clipboard_set(sd_context_t *ctx, const char *text, sd_error_t *err)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (w == NULL || !w->has_wl_copy) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Clipboard access needs wl-copy from wl-clipboard.");
        return SD_ERR;
    }
    if (text == NULL) {
        text = "";
    }
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "Cannot create clipboard pipe: %s",
                     strerror(errno));
        return SD_ERR;
    }
    pid_t pid = fork();
    if (pid < 0) {
        int saved = errno;
        close(pipefd[0]);
        close(pipefd[1]);
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "Cannot start wl-copy: %s", strerror(saved));
        return SD_ERR;
    }
    if (pid == 0) {
        close(pipefd[1]);
        (void)dup2(pipefd[0], STDIN_FILENO);
        if (pipefd[0] > STDERR_FILENO) {
            close(pipefd[0]);
        }
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            (void)dup2(devnull, STDOUT_FILENO);
            (void)dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                close(devnull);
            }
        }
        char *argv[] = {(char *)"wl-copy", NULL};
        execvp("wl-copy", argv);
        _exit(127);
    }
    close(pipefd[0]);
    bool wrote = write_all_fd(pipefd[1], text, strlen(text));
    close(pipefd[1]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (!wrote || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "wl-copy failed to set the clipboard.");
        return SD_ERR;
    }
    return SD_OK;
}

static int wayland_clipboard_get(sd_context_t *ctx, char **text, sd_error_t *err)
{
    if (text == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No clipboard output pointer was provided.");
        return SD_ERR;
    }
    *text = NULL;
    sd_wayland_t *w = wayland_platform(ctx);
    if (w == NULL || !w->has_wl_paste) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Clipboard access needs wl-paste from wl-clipboard.");
        return SD_ERR;
    }
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "Cannot create clipboard pipe: %s",
                     strerror(errno));
        return SD_ERR;
    }
    pid_t pid = fork();
    if (pid < 0) {
        int saved = errno;
        close(pipefd[0]);
        close(pipefd[1]);
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "Cannot start wl-paste: %s", strerror(saved));
        return SD_ERR;
    }
    if (pid == 0) {
        close(pipefd[0]);
        (void)dup2(pipefd[1], STDOUT_FILENO);
        if (pipefd[1] > STDERR_FILENO) {
            close(pipefd[1]);
        }
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            (void)dup2(devnull, STDIN_FILENO);
            (void)dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                close(devnull);
            }
        }
        char *argv[] = {(char *)"wl-paste", (char *)"--no-newline", NULL};
        execvp("wl-paste", argv);
        _exit(127);
    }
    close(pipefd[1]);
    size_t capacity = 4096;
    size_t length = 0;
    char *buffer = malloc(capacity);
    if (buffer == NULL) {
        close(pipefd[0]);
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Out of memory reading the clipboard.");
        return SD_ERR;
    }
    bool too_large = false;
    for (;;) {
        if (length == capacity) {
            if (capacity > SD_CLIPBOARD_MAX_BYTES) {
                too_large = true;
                break;
            }
            size_t next = capacity * 2;
            if (next > SD_CLIPBOARD_MAX_BYTES + 1) {
                next = SD_CLIPBOARD_MAX_BYTES + 1;
            }
            char *grown = realloc(buffer, next);
            if (grown == NULL) {
                free(buffer);
                close(pipefd[0]);
                int status = 0;
                while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
                }
                sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Out of memory reading the clipboard.");
                return SD_ERR;
            }
            buffer = grown;
            capacity = next;
        }
        ssize_t got = read(pipefd[0], buffer + length, capacity - length);
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (got == 0) {
            break;
        }
        length += (size_t)got;
        if (length > SD_CLIPBOARD_MAX_BYTES) {
            too_large = true;
            break;
        }
    }
    close(pipefd[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (too_large) {
        free(buffer);
        sd_error_set(err, SD_ECODE_INVALID_TEXT, "Clipboard text exceeds the %u byte limit.",
                     SD_CLIPBOARD_MAX_BYTES);
        return SD_ERR;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        if (length == 0) {
            free(buffer);
            *text = sd_strdup("");
            return SD_OK;
        }
        free(buffer);
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "wl-paste failed to read the clipboard.");
        return SD_ERR;
    }
    char *clean = sd_utf8_sanitize_copy(buffer, length);
    free(buffer);
    *text = clean;
    return SD_OK;
}

/* ------------------------------------------------------------------------- */
/* Backend lifecycle                                                         */
/* ------------------------------------------------------------------------- */

static int wayland_open(sd_context_t *ctx, sd_error_t *err)
{
    sd_wayland_t *w = sd_calloc(1, sizeof(*w));
    ctx->platform = w;
    w->prompt_tool = find_executable("zenity") ? 1 : (find_executable("kdialog") ? 2 : 0);
    w->has_wl_copy = find_executable("wl-copy");
    w->has_wl_paste = find_executable("wl-paste");

    DBusError dbus_err;
    dbus_error_init(&dbus_err);
    w->bus = dbus_bus_get(DBUS_BUS_SESSION, &dbus_err);
    if (w->bus == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE,
                     "Cannot connect to the session D-Bus for the Wayland portal: %s",
                     dbus_err.message != NULL ? dbus_err.message : "unknown D-Bus error");
        dbus_error_free(&dbus_err);
        free(w);
        ctx->platform = NULL;
        return SD_ERR;
    }
    dbus_connection_set_exit_on_disconnect(w->bus, FALSE);

    dbus_bool_t has_portal = dbus_bus_name_has_owner(w->bus, WL_PORTAL_DEST, &dbus_err);
    if (dbus_error_is_set(&dbus_err)) {
        sd_error_set(err, SD_ECODE_BACKEND_UNAVAILABLE,
                     "Cannot query the desktop portal service: %s",
                     dbus_err.message != NULL ? dbus_err.message : "unknown D-Bus error");
        dbus_error_free(&dbus_err);
        dbus_connection_unref(w->bus);
        free(w);
        ctx->platform = NULL;
        return SD_ERR;
    }
    if (!has_portal) {
        sd_error_set(err, SD_ECODE_BACKEND_UNAVAILABLE,
                     "The desktop portal service (org.freedesktop.portal.Desktop) is not "
                     "available on the session bus.");
        dbus_connection_unref(w->bus);
        free(w);
        ctx->platform = NULL;
        return SD_ERR;
    }

    ctx->capabilities = SD_CAP_SCREENSHOT | SD_CAP_INPUT | SD_CAP_RELATIVE_MOUSE;
    if (w->prompt_tool != 0) {
        ctx->capabilities |= SD_CAP_PERMISSION_PROMPT;
    }
    if (w->has_wl_copy && w->has_wl_paste) {
        ctx->capabilities |= SD_CAP_CLIPBOARD;
    }
    SD_LOGI("Wayland portal backend connected (prompt=%s, clipboard=%s)",
            w->prompt_tool == 1 ? "zenity" : (w->prompt_tool == 2 ? "kdialog" : "none"),
            (w->has_wl_copy && w->has_wl_paste) ? "wl-clipboard" : "none");
    return SD_OK;
}

static void wayland_close(sd_context_t *ctx)
{
    sd_wayland_t *w = wayland_platform(ctx);
    if (w == NULL) {
        return;
    }
    if (w->bus != NULL) {
        if (w->session_handle[0] != '\0') {
            DBusMessage *msg = dbus_message_new_method_call(WL_PORTAL_DEST, w->session_handle,
                                                            WL_SESSION_IFACE, "Close");
            if (msg != NULL) {
                dbus_message_set_no_reply(msg, TRUE);
                dbus_connection_send(w->bus, msg, NULL);
                dbus_connection_flush(w->bus);
                dbus_message_unref(msg);
            }
        }
        dbus_connection_unref(w->bus);
    }
    if (w->has_cached_image) {
        sd_image_free(&w->cached_image);
    }
    free(w);
    ctx->platform = NULL;
}

static const sd_backend_ops_t wayland_ops = {
    .name = "wayland",
    .capabilities = SD_CAP_SCREENSHOT | SD_CAP_INPUT | SD_CAP_RELATIVE_MOUSE,
    .open = wayland_open,
    .close = wayland_close,
    .get_displays = wayland_get_displays,
    .capture_region = wayland_capture_region,
    .capture_window = wayland_capture_window,
    .cursor_get = wayland_cursor_get,
    .cursor_move_abs = wayland_cursor_move_abs,
    .cursor_move_rel = wayland_cursor_move_rel,
    .mouse_button = wayland_mouse_button,
    .mouse_scroll = wayland_mouse_scroll,
    .type_text = wayland_type_text,
    .key_tap = wayland_key_tap,
    .key_hold = wayland_key_hold,
    .key_release = wayland_key_release,
    .hotkey = wayland_hotkey,
    .release_all_keys = wayland_release_all_keys,
    .clipboard_get = wayland_clipboard_get,
    .clipboard_set = wayland_clipboard_set,
    .permission_prompt = wayland_permission_prompt
};

const sd_backend_ops_t *sd_backend_wayland(void)
{
    return &wayland_ops;
}

bool sd_backend_wayland_available(void)
{
    return true;
}

#else /* !SD_HAVE_WAYLAND */

const sd_backend_ops_t *sd_backend_wayland(void)
{
    return NULL;
}

bool sd_backend_wayland_available(void)
{
    return false;
}

#endif /* SD_HAVE_WAYLAND */
