/* CLI behavior, help/version, status, config and permission tests. */
#include "test_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static json_object *field(json_object *obj, const char *key)
{
    json_object *value = NULL;
    if (obj == NULL || !json_object_object_get_ex(obj, key, &value)) {
        return NULL;
    }
    return value;
}

static bool field_bool(json_object *obj, const char *key, bool expected)
{
    json_object *value = field(obj, key);
    return value != NULL && json_object_is_type(value, json_type_boolean) &&
           (json_object_get_boolean(value) != 0) == expected;
}

static bool field_int(json_object *obj, const char *key, long long expected)
{
    json_object *value = field(obj, key);
    return value != NULL && json_object_is_type(value, json_type_int) &&
           json_object_get_int64(value) == expected;
}

static bool field_str(json_object *obj, const char *key, const char *expected)
{
    json_object *value = field(obj, key);
    return value != NULL && json_object_is_type(value, json_type_string) &&
           strcmp(json_object_get_string(value), expected) == 0;
}

static bool field_nonempty_str(json_object *obj, const char *key)
{
    json_object *value = field(obj, key);
    return value != NULL && json_object_is_type(value, json_type_string) &&
           json_object_get_string(value)[0] != '\0';
}

static void write_file(const char *path, const char *content)
{
    FILE *fp = fopen(path, "w");
    if (fp == NULL) {
        FAILF("cannot write %s", path);
        return;
    }
    (void)fputs(content, fp);
    (void)fclose(fp);
}

static void test_help_and_version(void)
{
    test_result_t r = test_fossdive(NULL, "--help", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    CHECK(strstr(r.out, "USAGE") != NULL);
    CHECK(strstr(r.out, "--screenshot") != NULL);
    CHECK(strstr(r.out, "--mouse-move") != NULL);
    CHECK(strstr(r.out, "--keyboard-hotkey") != NULL);
    CHECK(strstr(r.out, "--window-close") != NULL);
    CHECK(strstr(r.out, "--window-restore") != NULL);
    CHECK(strstr(r.out, "--window-fullscreen") != NULL);
    CHECK(strstr(r.out, "--clipboard-get") != NULL);
    CHECK(strstr(r.out, "--wait-window") != NULL);
    CHECK(strstr(r.out, "--wait-screen-change") != NULL);
    CHECK(strstr(r.out, "--launch-app") != NULL);
    CHECK(strstr(r.out, "--open-url") != NULL);
    CHECK(strstr(r.out, "--workspaces") != NULL);
    CHECK(strstr(r.out, "--session") != NULL);
    CHECK_STR(r.err, "");
    test_result_free(&r);

    r = test_fossdive(NULL, "-h", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    CHECK(strstr(r.out, "USAGE") != NULL);
    test_result_free(&r);

    r = test_fossdive(NULL, "-V", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    CHECK_STR(r.out, "FossDive 1.0.0\n");
    test_result_free(&r);
}

static void test_usage_errors(void)
{
    test_result_t r = test_fossdive(NULL, (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    CHECK_STR(r.out, "");
    CHECK(strstr(r.err, "No command specified") != NULL);
    test_result_free(&r);

    r = test_fossdive(NULL, "--output-format", "json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    json_object *obj = test_parse_json(&r, "no command json");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--screenshot", "--windows", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "two commands");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object *error = field(obj, "error");
        json_object *message = field(error, "message");
        CHECK(message != NULL && strstr(json_object_get_string(message), "Only one command") != NULL);
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--json", "--output-format", "yaml", "--screenshot", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "bad output format");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--mouse-move", "10", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "mouse move missing y");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--mouse-move", "abc", "10", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "mouse move non-integer");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--mouse-move", "-5", "-5", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "negative coordinates");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_COORDINATES");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--mouse-click", "banana", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "bad button");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_BUTTON");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--mouse-click", "left", "--button", "right", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "duplicate button");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--confirm", "--screenshot", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "confirm without close");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--session", "--max-actions", "0", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "session max actions zero");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--session", "--session-timeout", "5", "--screenshot", "--json",
                     (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "session option without session");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--windows", "--output", "/tmp/x.png", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "screenshot option on other action");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--wait-class", "Editor", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "wait class without wait window");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--timeout-ms", "100", "--windows", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "timeout without wait action");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--approval", "ok", "--status", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "approval without action");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--window-move-to-workspace", "12345", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "move to workspace missing index");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        json_object_put(obj);
    }
    test_result_free(&r);
}

static void test_status(void)
{
    test_result_t r = test_fossdive(NULL, "--status", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    CHECK_INT(r.term_signal, 0);
    json_object *obj = test_parse_json(&r, "status");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_str(obj, "action", "status"));
        CHECK(field_str(obj, "name", "FossDive"));
        CHECK(field_str(obj, "version", "1.0.0"));
        json_object *backend = field(obj, "backend");
        CHECK(field_str(backend, "requested", "auto"));
        CHECK(field_str(backend, "active", "x11"));
        CHECK(field_bool(backend, "available", true));
        CHECK(field_nonempty_str(backend, "display"));
        CHECK(field_str(backend, "session_type", "x11"));
        CHECK(field_bool(backend, "xwayland", false));
        json_object *caps = field(obj, "capabilities");
        CHECK(field_bool(caps, "screenshot", true));
        CHECK(field_bool(caps, "input", true));
        CHECK(field_bool(caps, "relative_mouse", true));
        CHECK(field_bool(caps, "window_info", true));
        CHECK(field_bool(caps, "window_control", true));
        CHECK(field_bool(caps, "window_close", true));
        CHECK(field_bool(caps, "clipboard", true));
        CHECK(field_bool(caps, "workspaces", true));
        CHECK(field_bool(caps, "launch", true));
        json_object *perms = field(obj, "permissions");
        CHECK(field_bool(perms, "input", true));
        CHECK(field_bool(perms, "window_control", true));
        CHECK(field_bool(perms, "window_close", true));
        CHECK(field_bool(perms, "require_confirmation_close", true));
        CHECK(field_str(perms, "policy", "standard"));
        CHECK(field_str(perms, "allow_windows", ""));
        CHECK(field_str(perms, "deny_windows", ""));
        CHECK(field_str(perms, "audit_log", ""));
        CHECK(field_bool(perms, "launch", true));
        json_object *session = field(obj, "session");
        CHECK(field_str(session, "mode", "oneshot"));
        json_object *config = field(obj, "config");
        CHECK(field_str(config, "screenshot_format", "png"));
        CHECK(field_str(config, "screenshot_dir", "/tmp/fossdive"));
        CHECK(field_int(config, "screenshot_quality", 85));
        CHECK(field_int(config, "png_compression", 6));
        CHECK(field_int(config, "action_timeout_ms", 15000));
        CHECK(field_int(config, "session_timeout_seconds", 3600));
        CHECK(field_int(config, "max_actions", 1000));
        CHECK(field_int(config, "max_text_length", 4096));
        CHECK(field_int(config, "typing_delay_ms", 2));
        CHECK(field_int(config, "mouse_drag_duration_ms", 250));
        CHECK(field_str(config, "permission_policy", "standard"));
        CHECK(field_str(config, "permission_allow_windows", ""));
        CHECK(field_str(config, "permission_deny_windows", ""));
        CHECK(field_str(config, "audit_log", ""));
        CHECK(field_bool(config, "allow_launch", true));
        json_object *displays = field(obj, "displays");
        CHECK(displays != NULL && json_object_is_type(displays, json_type_array));
        if (displays != NULL) {
            CHECK(json_object_array_length(displays) >= 1);
        }
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--status", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    CHECK(strstr(r.out, "FossDive 1.0.0") != NULL);
    CHECK(strstr(r.out, "Backend: x11") != NULL);
    CHECK(strstr(r.out, "require_confirmation") == NULL);
    CHECK(strstr(r.out, "close_confirmation=required") != NULL);
    CHECK(strstr(r.out, "Displays:") != NULL);
    test_result_free(&r);

    r = test_fossdive(NULL, "--screen-info", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    CHECK(strstr(r.out, "Virtual desktop: 1024x768") != NULL);
    CHECK(strstr(r.err, "action=screen_info status=ok") != NULL);
    test_result_free(&r);
}

static void test_unsupported_backends_and_display_errors(void)
{
    test_result_t r = test_fossdive(NULL, "--screen-info", "--backend", "wayland", "--json",
                                   (char *)NULL);
    CHECK_INT(r.exit_code, 3);
    json_object *obj = test_parse_json(&r, "wayland screen info");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        const char *code = test_error_code(obj);
        CHECK(code != NULL && (strcmp(code, "BACKEND_UNAVAILABLE") == 0 ||
                               strcmp(code, "DISPLAY_UNAVAILABLE") == 0));
        CHECK(field_str(obj, "action", "screen_info"));
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--status", "--backend", "wayland", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "wayland status");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *backend = field(obj, "backend");
        CHECK(field_str(backend, "requested", "wayland"));
        CHECK(field_str(backend, "active", "none"));
        CHECK(field_bool(backend, "available", false));
        CHECK(field_nonempty_str(backend, "reason"));
        json_object *reason = field(backend, "reason");
        CHECK(reason != NULL && strstr(json_object_get_string(reason), "Wayland") != NULL);
        json_object_put(obj);
    }
    test_result_free(&r);

    const char *old_type = getenv("XDG_SESSION_TYPE");
    const char *old_wayland = getenv("WAYLAND_DISPLAY");
    char *saved_type = old_type != NULL ? strdup(old_type) : NULL;
    char *saved_wayland = old_wayland != NULL ? strdup(old_wayland) : NULL;
    (void)setenv("XDG_SESSION_TYPE", "wayland", 1);
    (void)setenv("WAYLAND_DISPLAY", "wayland-test-0", 1);

    r = test_fossdive(NULL, "--screen-info", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "xwayland screen info");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *warnings = field(obj, "warnings");
        bool found = false;
        if (warnings != NULL && json_object_is_type(warnings, json_type_array)) {
            size_t n = json_object_array_length(warnings);
            for (size_t i = 0; i < n; i++) {
                json_object *item = json_object_array_get_idx(warnings, i);
                if (item != NULL && json_object_is_type(item, json_type_string) &&
                    strstr(json_object_get_string(item), "XWayland") != NULL) {
                    found = true;
                }
            }
        }
        CHECK(found);
        json_object_put(obj);
    }
    test_result_free(&r);

    if (saved_type != NULL) {
        (void)setenv("XDG_SESSION_TYPE", saved_type, 1);
    } else {
        (void)unsetenv("XDG_SESSION_TYPE");
    }
    if (saved_wayland != NULL) {
        (void)setenv("WAYLAND_DISPLAY", saved_wayland, 1);
    } else {
        (void)unsetenv("WAYLAND_DISPLAY");
    }
    free(saved_type);
    free(saved_wayland);

    const char *old_display = getenv("DISPLAY");
    char *saved_display = old_display != NULL ? strdup(old_display) : NULL;
    (void)setenv("DISPLAY", "", 1);
    r = test_fossdive(NULL, "--screen-info", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 3);
    obj = test_parse_json(&r, "display unavailable");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "DISPLAY_UNAVAILABLE");
        CHECK(field_str(obj, "action", "screen_info"));
        json_object_put(obj);
    }
    test_result_free(&r);
    if (saved_display != NULL) {
        (void)setenv("DISPLAY", saved_display, 1);
    } else {
        (void)unsetenv("DISPLAY");
    }
    free(saved_display);
}

static void test_config_and_permissions(void)
{
    char base[512];
    char dir[540];
    char config_path[640];
    char shots[600];
    test_tmp_path(base, sizeof(base), "cli-cfg");
    (void)snprintf(dir, sizeof(dir), "%s/fossdive", base);
    (void)snprintf(shots, sizeof(shots), "%s/shots", base);
    (void)snprintf(config_path, sizeof(config_path), "%s/config.ini", dir);
    (void)mkdir(base, 0700);
    (void)mkdir(dir, 0700);
    char content[1400];
    (void)snprintf(content, sizeof(content),
                   "# FossDive test configuration\n"
                   "[fossdive]\n"
                   "screenshot_dir = %s\n"
                   "screenshot_format = jpeg\n"
                   "screenshot_quality = 70\n"
                   "allow_input = false\n"
                   "allow_window_control = false\n"
                   "allow_close = false\n"
                   "require_confirmation_close = false\n"
                   "log_level = error\n",
                   shots);
    write_file(config_path, content);

    const char *old_xdg = getenv("XDG_CONFIG_HOME");
    char *saved_xdg = old_xdg != NULL ? strdup(old_xdg) : NULL;
    (void)setenv("XDG_CONFIG_HOME", base, 1);

    test_result_t r = test_fossdive(NULL, "--status", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "configured status");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *config = field(obj, "config");
        CHECK(field_str(config, "screenshot_dir", shots));
        CHECK(field_str(config, "screenshot_format", "jpeg"));
        CHECK(field_int(config, "screenshot_quality", 70));
        CHECK(field_str(config, "log_level", "error"));
        json_object *perms = field(obj, "permissions");
        CHECK(field_bool(perms, "input", false));
        CHECK(field_bool(perms, "window_control", false));
        CHECK(field_bool(perms, "window_close", false));
        CHECK(field_bool(perms, "require_confirmation_close", false));
        json_object_put(obj);
    }
    CHECK_STR(r.err, "");
    test_result_free(&r);

    r = test_fossdive(NULL, "--mouse-move", "100", "100", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 4);
    obj = test_parse_json(&r, "input denied");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "PERMISSION_DENIED");
        CHECK(field_str(obj, "action", "mouse_move"));
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--keyboard-type", "hello", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 4);
    obj = test_parse_json(&r, "keyboard denied");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "PERMISSION_DENIED");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--window-focus", "12345", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 4);
    obj = test_parse_json(&r, "window control denied");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "PERMISSION_DENIED");
        CHECK(field_str(obj, "action", "window_focus"));
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--window-close", "12345", "--confirm", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 4);
    obj = test_parse_json(&r, "window close denied");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "PERMISSION_DENIED");
        CHECK(field_str(obj, "action", "window_close"));
        json_object_put(obj);
    }
    test_result_free(&r);

    /* Missing input controls do not block read-only info or screenshots. */
    r = test_fossdive(NULL, "--screen-info", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "screen info with permissions off");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object_put(obj);
    }
    test_result_free(&r);

    (void)unlink(config_path);

    /* Explicit --config and a disabled close confirmation requirement. */
    char close_cfg[640];
    (void)snprintf(close_cfg, sizeof(close_cfg), "%s/close.ini", base);
    write_file(close_cfg, "require_confirmation_close = false\nallow_close = true\nlog_level = error\n");
    r = test_fossdive(NULL, "--config", close_cfg, "--window-close", "12345", "--json",
                     (char *)NULL);
    CHECK_INT(r.exit_code, 6);
    obj = test_parse_json(&r, "close without confirmation disabled");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "WINDOW_NOT_FOUND");
        CHECK(field_str(obj, "action", "window_close"));
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--config", close_cfg, "--status", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "status explicit config");
    if (obj != NULL) {
        json_object *perms = field(obj, "permissions");
        CHECK(field_bool(perms, "require_confirmation_close", false));
        CHECK(field_bool(perms, "window_close", true));
        json_object_put(obj);
    }
    test_result_free(&r);

    /* Invalid configuration and missing configuration files. */
    char bad_cfg[640];
    (void)snprintf(bad_cfg, sizeof(bad_cfg), "%s/bad.ini", base);
    write_file(bad_cfg, "unknown_key = 1\n");
    r = test_fossdive(NULL, "--config", bad_cfg, "--status", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "unknown config key");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "CONFIG_ERROR");
        json_object_put(obj);
    }
    test_result_free(&r);

    write_file(bad_cfg, "screenshot_quality = 500\n");
    r = test_fossdive(NULL, "--config", bad_cfg, "--status", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "invalid config value");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "CONFIG_ERROR");
        json_object_put(obj);
    }
    test_result_free(&r);

    /* New permission policy, window lists, audit log and launch settings. */
    char policy_cfg[640];
    char audit_path[640];
    (void)snprintf(policy_cfg, sizeof(policy_cfg), "%s/policy.ini", base);
    (void)snprintf(audit_path, sizeof(audit_path), "%s/audit.jsonl", base);
    char policy_content[1400];
    (void)snprintf(policy_content, sizeof(policy_content),
                   "permission_policy = strict\n"
                   "permission_allow_windows = Trusted, Safe\n"
                   "permission_deny_windows = Bank\n"
                   "permission_timeout_seconds = 1\n"
                   "audit_log = %s\n"
                   "allow_launch = false\n"
                   "log_level = error\n",
                   audit_path);
    write_file(policy_cfg, policy_content);
    r = test_fossdive(NULL, "--config", policy_cfg, "--status", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "policy config status");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *config = field(obj, "config");
        CHECK(field_str(config, "permission_policy", "strict"));
        CHECK(field_str(config, "permission_allow_windows", "Trusted, Safe"));
        CHECK(field_str(config, "permission_deny_windows", "Bank"));
        CHECK(field_str(config, "audit_log", audit_path));
        CHECK(field_int(config, "permission_timeout_seconds", 1));
        CHECK(field_bool(config, "allow_launch", false));
        json_object *perms = field(obj, "permissions");
        CHECK(field_str(perms, "policy", "strict"));
        CHECK(field_bool(perms, "launch", false));
        json_object *caps = field(obj, "capabilities");
        CHECK(field_bool(caps, "launch", false));
        json_object_put(obj);
    }
    test_result_free(&r);

    write_file(policy_cfg, "permission_policy = banana\n");
    r = test_fossdive(NULL, "--config", policy_cfg, "--status", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "invalid permission policy");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "CONFIG_ERROR");
        json_object_put(obj);
    }
    test_result_free(&r);
    (void)unlink(policy_cfg);
    (void)unlink(audit_path);

    char missing_cfg[640];
    (void)snprintf(missing_cfg, sizeof(missing_cfg), "%s/does-not-exist.ini", base);
    r = test_fossdive(NULL, "--config", missing_cfg, "--status", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "missing config");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "CONFIG_ERROR");
        json_object_put(obj);
    }
    test_result_free(&r);

    /* CLI overrides beat configuration defaults. */
    r = test_fossdive(NULL, "--status", "--log-level", "error", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "cli log level override");
    if (obj != NULL) {
        CHECK(field_str(field(obj, "config"), "log_level", "error"));
        json_object_put(obj);
    }
    test_result_free(&r);

    if (saved_xdg != NULL) {
        (void)setenv("XDG_CONFIG_HOME", saved_xdg, 1);
    } else {
        (void)unsetenv("XDG_CONFIG_HOME");
    }
    free(saved_xdg);
    (void)unlink(close_cfg);
    (void)unlink(bad_cfg);
    (void)unlink(config_path);
    (void)unlink(policy_cfg);
    (void)unlink(audit_path);
    (void)rmdir(dir);
    (void)rmdir(base);
}

int main(void)
{
    test_help_and_version();
    test_usage_errors();
    test_status();
    test_unsupported_backends_and_display_errors();
    test_config_and_permissions();
    return test_summary("test_cli");
}
