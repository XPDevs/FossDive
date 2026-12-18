/* Window enumeration, geometry, focus, stacking state and close tests. */
#include "test_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static json_object *field(json_object *obj, const char *key)
{
    json_object *value = NULL;
    if (obj == NULL || !json_object_object_get_ex(obj, key, &value)) {
        return NULL;
    }
    return value;
}

static bool field_int(json_object *obj, const char *key, long long expected)
{
    json_object *value = field(obj, key);
    return value != NULL && json_object_is_type(value, json_type_int) &&
           json_object_get_int64(value) == expected;
}

static long long get_int(json_object *obj, const char *key)
{
    json_object *value = field(obj, key);
    if (value == NULL || !json_object_is_type(value, json_type_int)) {
        return -999999;
    }
    return json_object_get_int64(value);
}

static void settle(void)
{
    (void)usleep(150000);
}

static json_object *find_window(json_object *list, unsigned long id)
{
    if (list == NULL || !json_object_is_type(list, json_type_array)) {
        return NULL;
    }
    size_t n = json_object_array_length(list);
    for (size_t i = 0; i < n; i++) {
        json_object *item = json_object_array_get_idx(list, i);
        if (item != NULL && get_int(item, "id") == (long long)id) {
            return item;
        }
    }
    return NULL;
}

static void check_geometry_matches(json_object *win, const test_receiver_t *receiver)
{
    CHECK(field_int(win, "id", (long long)receiver->id));
    CHECK(field_int(win, "x", receiver->x));
    CHECK(field_int(win, "y", receiver->y));
    CHECK(field_int(win, "width", receiver->width));
    CHECK(field_int(win, "height", receiver->height));
}

static json_object *get_window_info(unsigned long id, const char *context, int expected_exit)
{
    char id_hex[64];
    (void)snprintf(id_hex, sizeof(id_hex), "0x%lx", id);
    test_result_t r = test_fossdive(NULL, "--window-info", id_hex, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, expected_exit);
    json_object *obj = test_parse_json(&r, context);
    test_result_free(&r);
    return obj;
}

static json_object *get_active_window(const char *context)
{
    test_result_t r = test_fossdive(NULL, "--active-window", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, context);
    test_result_free(&r);
    return obj;
}

static void focus_window(unsigned long id)
{
    char id_hex[64];
    (void)snprintf(id_hex, sizeof(id_hex), "0x%lx", id);
    test_result_t r = test_fossdive(NULL, "--window-focus", id_hex, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "focus window");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "id", (long long)id));
        json_object_put(obj);
    }
    test_result_free(&r);
    settle();
}

static void test_windows_list(const test_receiver_t *a, const test_receiver_t *b,
                              const char *title_a)
{
    test_result_t r = test_fossdive(NULL, "--windows", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "windows list");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "windows") == 0);
        json_object *list = field(obj, "windows");
        CHECK(list != NULL && json_object_is_type(list, json_type_array));
        if (list != NULL && json_object_is_type(list, json_type_array)) {
            size_t n = json_object_array_length(list);
            CHECK_INT(get_int(obj, "count"), (long long)n);
            CHECK(n >= 2);
            json_object *wa = find_window(list, a->id);
            json_object *wb = find_window(list, b->id);
            CHECK(wa != NULL);
            CHECK(wb != NULL);
            if (wa != NULL) {
                check_geometry_matches(wa, a);
                json_object *title = field(wa, "title");
                CHECK(title != NULL && json_object_is_type(title, json_type_string) &&
                      strcmp(json_object_get_string(title), title_a) == 0);
                json_object *cls = field(wa, "class");
                CHECK(cls != NULL && strcmp(json_object_get_string(cls), "FossDiveReceiver") == 0);
                CHECK(field(wa, "minimized") != NULL &&
                      !json_object_get_boolean(field(wa, "minimized")));
                CHECK(field(wa, "maximized") != NULL &&
                      !json_object_get_boolean(field(wa, "maximized")));
            }
            if (wb != NULL) {
                check_geometry_matches(wb, b);
                json_object *title = field(wb, "title");
                CHECK(title != NULL &&
                      strcmp(json_object_get_string(title), "FossDive Second Window") == 0);
            }
        }
        json_object_put(obj);
    }
    test_result_free(&r);
}

static void test_info_and_ids(const test_receiver_t *a, const char *title_a)
{
    char id_hex[64];
    char id_dec[64];
    (void)snprintf(id_hex, sizeof(id_hex), "0x%lx", a->id);
    (void)snprintf(id_dec, sizeof(id_dec), "%lu", a->id);

    test_result_t r = test_fossdive(NULL, "--window-info", id_hex, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "window info hex");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "window_info") == 0);
        json_object *win = field(obj, "window");
        check_geometry_matches(win, a);
        json_object *title = field(win, "title");
        CHECK(title != NULL && strcmp(json_object_get_string(title), title_a) == 0);
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--window-info", id_dec, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "window info decimal");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "id", (long long)a->id));
        CHECK(field_int(win, "width", a->width));
        CHECK(field_int(win, "height", a->height));
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--window-info", "8388607", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 6);
    obj = test_parse_json(&r, "missing window info");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "WINDOW_NOT_FOUND");
        CHECK(field(obj, "window") == NULL);
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--window-info", "not-an-id", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "invalid window id");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_PARAMETER");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--window-info", "0", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "zero window id");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_PARAMETER");
        json_object_put(obj);
    }
    test_result_free(&r);
}

static void test_focus_and_active(const test_receiver_t *a, const test_receiver_t *b)
{
    focus_window(a->id);
    json_object *obj = get_active_window("active window A");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "active_window") == 0);
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "id", (long long)a->id));
        json_object *title = field(win, "title");
        CHECK(title != NULL && strstr(json_object_get_string(title), "Quoted") != NULL);
        json_object_put(obj);
    }

    focus_window(b->id);
    obj = get_active_window("active window B");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "id", (long long)b->id));
        json_object *title = field(win, "title");
        CHECK(title != NULL &&
              strcmp(json_object_get_string(title), "FossDive Second Window") == 0);
        json_object_put(obj);
    }

    focus_window(a->id);
    obj = get_active_window("active window A again");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "id", (long long)a->id));
        json_object_put(obj);
    }

    test_result_t r = test_fossdive(NULL, "--window-focus", "8388607", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 6);
    obj = test_parse_json(&r, "focus missing window");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "WINDOW_NOT_FOUND");
        json_object_put(obj);
    }
    test_result_free(&r);
}

static void test_move_resize(const test_receiver_t *a, const test_receiver_t *b)
{
    char id_hex[64];
    (void)snprintf(id_hex, sizeof(id_hex), "0x%lx", a->id);
    test_result_t r = test_fossdive(NULL, "--window-move", id_hex, "140", "150", "--json",
                                   (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "window move");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "window_move") == 0);
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "x", 140));
        CHECK(field_int(win, "y", 150));
        CHECK(field_int(win, "width", a->width));
        CHECK(field_int(win, "height", a->height));
        json_object_put(obj);
    }
    test_result_free(&r);
    settle();
    obj = get_window_info(a->id, "window info after move", 0);
    if (obj != NULL) {
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "x", 140));
        CHECK(field_int(win, "y", 150));
        json_object_put(obj);
    }

    r = test_fossdive(NULL, "--window-move", id_hex, "-10", "50", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "window move offscreen");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_COORDINATES");
        json_object_put(obj);
    }
    test_result_free(&r);
    obj = get_window_info(a->id, "window info after failed move", 0);
    if (obj != NULL) {
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "x", 140));
        CHECK(field_int(win, "y", 150));
        json_object_put(obj);
    }

    r = test_fossdive(NULL, "--window-resize", id_hex, "640", "400", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "window resize");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "window_resize") == 0);
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "width", 640));
        CHECK(field_int(win, "height", 400));
        json_object_put(obj);
    }
    test_result_free(&r);
    settle();
    obj = get_window_info(a->id, "window info after resize", 0);
    if (obj != NULL) {
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "width", 640));
        CHECK(field_int(win, "height", 400));
        json_object_put(obj);
    }

    r = test_fossdive(NULL, "--window-resize", id_hex, "0", "400", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "window resize zero");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_PARAMETER");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--window-move", "8388607", "140", "150", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 6);
    obj = test_parse_json(&r, "move missing window");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "WINDOW_NOT_FOUND");
        json_object_put(obj);
    }
    test_result_free(&r);

    char b_hex[64];
    (void)snprintf(b_hex, sizeof(b_hex), "0x%lx", b->id);
    r = test_fossdive(NULL, "--window-move", b_hex, "150", "120", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    settle();
}

static void test_maximize_minimize(const test_receiver_t *a)
{
    char id_hex[64];
    (void)snprintf(id_hex, sizeof(id_hex), "0x%lx", a->id);
    test_result_t r = test_fossdive(NULL, "--window-maximize", id_hex, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "window maximize");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "window_maximize") == 0);
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "id", (long long)a->id));
        json_object *maximized = field(win, "maximized");
        CHECK(maximized != NULL && json_object_get_boolean(maximized));
        CHECK(get_int(win, "width") > 640);
        CHECK(get_int(win, "height") > 400);
        json_object_put(obj);
    }
    test_result_free(&r);
    settle();
    obj = get_window_info(a->id, "window info after maximize", 0);
    if (obj != NULL) {
        json_object *win = field(obj, "window");
        CHECK(field(win, "maximized") != NULL && json_object_get_boolean(field(win, "maximized")));
        json_object_put(obj);
    }

    r = test_fossdive(NULL, "--window-minimize", id_hex, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "window minimize");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "window_minimize") == 0);
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "id", (long long)a->id));
        json_object *minimized = field(win, "minimized");
        CHECK(minimized != NULL && json_object_get_boolean(minimized));
        json_object_put(obj);
    }
    test_result_free(&r);
    settle();
    obj = get_window_info(a->id, "window info after minimize", 0);
    if (obj != NULL) {
        json_object *win = field(obj, "window");
        CHECK(field(win, "minimized") != NULL && json_object_get_boolean(field(win, "minimized")));
        json_object_put(obj);
    }

    /* Focusing a minimized window restores it. */
    focus_window(a->id);
    obj = get_window_info(a->id, "window info after refocus", 0);
    if (obj != NULL) {
        json_object *win = field(obj, "window");
        CHECK(field(win, "minimized") != NULL && !json_object_get_boolean(field(win, "minimized")));
        json_object_put(obj);
    }
    obj = get_active_window("active after restoring");
    if (obj != NULL) {
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "id", (long long)a->id));
        json_object_put(obj);
    }
}

static void test_restore_fullscreen_workspaces(const test_receiver_t *a)
{
    char id_hex[64];
    (void)snprintf(id_hex, sizeof(id_hex), "0x%lx", a->id);

    test_result_t r = test_fossdive(NULL, "--window-fullscreen", id_hex, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "window fullscreen");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *win = field(obj, "window");
        CHECK(field(win, "fullscreen") != NULL && json_object_get_boolean(field(win, "fullscreen")));
        json_object_put(obj);
    }
    test_result_free(&r);
    settle();

    r = test_fossdive(NULL, "--window-unfullscreen", id_hex, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "window unfullscreen");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *win = field(obj, "window");
        CHECK(field(win, "fullscreen") != NULL && !json_object_get_boolean(field(win, "fullscreen")));
        json_object_put(obj);
    }
    test_result_free(&r);
    settle();

    r = test_fossdive(NULL, "--window-restore", id_hex, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "window restore");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *win = field(obj, "window");
        CHECK(field_int(win, "id", (long long)a->id));
        json_object_put(obj);
    }
    test_result_free(&r);
    settle();

    r = test_fossdive(NULL, "--workspaces", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "workspaces list");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *list = field(obj, "workspaces");
        CHECK(list != NULL && json_object_is_type(list, json_type_array));
        if (list != NULL && json_object_is_type(list, json_type_array)) {
            CHECK(json_object_array_length(list) >= 1);
        }
        CHECK(get_int(obj, "count") >= 1);
        CHECK(get_int(obj, "current") >= 0);
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--workspace-switch", "0", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "workspace switch");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "workspace", 0));
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--workspace-switch", "999", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "workspace switch invalid");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_PARAMETER");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--window-move-to-workspace", id_hex, "0", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "window move to workspace");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "window_id", (long long)a->id));
        CHECK(field_int(obj, "workspace", 0));
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--wait-window", "FossDive", "--wait-class", "FossDiveReceiver",
                     "--timeout-ms", "1000", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "wait window found");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *win = field(obj, "window");
        CHECK(win != NULL);
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--wait-window", "No Such Window Title", "--timeout-ms", "100",
                     "--interval-ms", "20", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 8);
    obj = test_parse_json(&r, "wait window timeout");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "ACTION_TIMEOUT");
        json_object_put(obj);
    }
    test_result_free(&r);
}

static void test_close(const test_receiver_t *a, const test_receiver_t *b, const char *log_b)
{
    char b_hex[64];
    (void)snprintf(b_hex, sizeof(b_hex), "0x%lx", b->id);

    /* Confirmation is required by default and no close request is sent. */
    test_result_t r = test_fossdive(NULL, "--window-close", b_hex, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 4);
    json_object *obj = test_parse_json(&r, "close without confirmation");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "CONFIRMATION_REQUIRED");
        CHECK(field(obj, "window_id") == NULL);
        json_object_put(obj);
    }
    test_result_free(&r);
    CHECK_INT(test_wait_receiver((test_receiver_t *)b, 150), -1);
    char *log = test_read_file(log_b);
    CHECK(log != NULL && strstr(log, "CLOSE") == NULL);
    free(log);

    /* Confirmed close delivers WM_DELETE_WINDOW and the receiver exits cleanly. */
    r = test_fossdive(NULL, "--window-close", b_hex, "--confirm", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "close confirmed");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "window_close") == 0);
        CHECK(field_int(obj, "window_id", (long long)b->id));
        CHECK(field(obj, "close_requested") != NULL &&
              json_object_get_boolean(field(obj, "close_requested")));
        CHECK(field(obj, "closed") != NULL && json_object_get_boolean(field(obj, "closed")));
        json_object_put(obj);
    }
    test_result_free(&r);
    CHECK_INT(test_wait_receiver((test_receiver_t *)b, 3000), 0);
    log = test_read_file(log_b);
    if (log == NULL || strstr(log, "CLOSE") == NULL) {
        FAILF("receiver B did not receive WM_DELETE_WINDOW");
    } else {
        CHECK(true);
    }
    free(log);

    r = test_fossdive(NULL, "--windows", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "windows after close");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *list = field(obj, "windows");
        CHECK(find_window(list, b->id) == NULL);
        CHECK(find_window(list, a->id) != NULL);
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--window-close", "8388607", "--confirm", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 6);
    obj = test_parse_json(&r, "close missing window");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "WINDOW_NOT_FOUND");
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "window_close") == 0);
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--window-close", "not-an-id", "--confirm", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "close invalid id");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_PARAMETER");
        json_object_put(obj);
    }
    test_result_free(&r);
}

int main(void)
{
    const char *title_a = "FossDive \"Quoted\" \\ Window";
    test_receiver_t a;
    test_receiver_t b;
    char log_a[512];
    char text_a[512];
    char log_b[512];
    char text_b[512];
    char errbuf[256];
    test_tmp_path(log_a, sizeof(log_a), "win-a.log");
    test_tmp_path(text_a, sizeof(text_a), "win-a.txt");
    test_tmp_path(log_b, sizeof(log_b), "win-b.log");
    test_tmp_path(text_b, sizeof(text_b), "win-b.txt");
    if (test_start_receiver(&a, title_a, 100, 80, 520, 320, log_a, text_a, errbuf,
                            sizeof(errbuf)) != 0) {
        FAILF("cannot start receiver A: %s", errbuf);
        return test_summary("test_window");
    }
    if (test_start_receiver(&b, "FossDive Second Window", 200, 160, 360, 240, log_b, text_b,
                            errbuf, sizeof(errbuf)) != 0) {
        FAILF("cannot start receiver B: %s", errbuf);
        test_stop_receiver(&a);
        return test_summary("test_window");
    }
    settle();
    test_windows_list(&a, &b, title_a);
    test_info_and_ids(&a, title_a);
    test_focus_and_active(&a, &b);
    test_move_resize(&a, &b);
    test_maximize_minimize(&a);
    test_restore_fullscreen_workspaces(&a);
    test_close(&a, &b, log_b);
    test_stop_receiver(&a);
    test_stop_receiver(&b);
    const char *files[] = {log_a, text_a, log_b, text_b};
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        (void)unlink(files[i]);
    }
    return test_summary("test_window");
}
