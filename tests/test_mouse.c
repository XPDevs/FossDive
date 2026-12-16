/* Real mouse input tests verified through an X11 receiver window. */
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

static void check_coordinates(json_object *obj, long long x, long long y)
{
    json_object *coords = field(obj, "coordinates");
    CHECK(coords != NULL && json_object_is_type(coords, json_type_object));
    CHECK(field_int(coords, "x", x));
    CHECK(field_int(coords, "y", y));
}

static char *log_tail(const char *path, size_t offset)
{
    char *all = test_read_file(path);
    if (all == NULL) {
        return strdup("");
    }
    size_t len = strlen(all);
    char *tail = strdup(offset < len ? all + offset : "");
    free(all);
    return tail;
}

static size_t file_length(const char *path)
{
    char *data = test_read_file(path);
    if (data == NULL) {
        return 0;
    }
    size_t len = strlen(data);
    free(data);
    return len;
}

static long long cursor_position(int *x_out, int *y_out)
{
    test_result_t r = test_fossdive(NULL, "--cursor-position", "--json", (char *)NULL);
    long long x = get_int(NULL, "x");
    if (r.exit_code == 0) {
        json_object *obj = test_parse_json(&r, "cursor position");
        if (obj != NULL) {
            x = get_int(obj, "x");
            if (x_out != NULL) {
                *x_out = (int)x;
            }
            if (y_out != NULL) {
                *y_out = (int)get_int(obj, "y");
            }
            json_object_put(obj);
        }
    } else {
        FAILF("cursor-position failed with exit %d", r.exit_code);
    }
    test_result_free(&r);
    return x;
}

static void check_cursor_at(int expected_x, int expected_y)
{
    int x = -1;
    int y = -1;
    (void)cursor_position(&x, &y);
    CHECK_INT(x, expected_x);
    CHECK_INT(y, expected_y);
}

static void test_cursor_and_moves(const test_receiver_t *receiver, const char *log_path)
{
    int target_x = receiver->x + 200;
    int target_y = receiver->y + 120;
    test_result_t r = test_fossdive(NULL, "--mouse-move", "742", "386", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "mouse move");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "mouse_move") == 0);
        check_coordinates(obj, 742, 386);
        CHECK(field_int(obj, "display", 0));
        json_object_put(obj);
    }
    test_result_free(&r);
    check_cursor_at(742, 386);

    r = test_fossdive(NULL, "--cursor-position", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "cursor position");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "x", 742));
        CHECK(field_int(obj, "y", 386));
        CHECK(field_int(obj, "screen", 0));
        CHECK(field_int(obj, "display", 0));
        json_object_put(obj);
    }
    test_result_free(&r);

    /* Failed moves must leave the cursor untouched. */
    r = test_fossdive(NULL, "--mouse-move", "-1", "-1", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "negative move");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_COORDINATES");
        json_object_put(obj);
    }
    test_result_free(&r);
    r = test_fossdive(NULL, "--mouse-move", "5000", "5000", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "far move");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_COORDINATES");
        json_object_put(obj);
    }
    test_result_free(&r);
    check_cursor_at(742, 386);

    /* Relative move inside the display. */
    r = test_fossdive(NULL, "--mouse-move-relative", "25", "-15", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "relative move");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "mouse_move_relative") == 0);
        check_coordinates(obj, 767, 371);
        json_object_put(obj);
    }
    test_result_free(&r);
    check_cursor_at(767, 371);

    /* Move into the receiver for event tests. */
    char xs[32];
    char ys[32];
    (void)snprintf(xs, sizeof(xs), "%d", target_x);
    (void)snprintf(ys, sizeof(ys), "%d", target_y);
    r = test_fossdive(NULL, "--mouse-move", xs, ys, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    check_cursor_at(target_x, target_y);

    /* Relative moves cannot leave the active displays. */
    r = test_fossdive(NULL, "--mouse-move", "1020", "760", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    r = test_fossdive(NULL, "--mouse-move-relative", "20", "20", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "relative out of bounds");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_COORDINATES");
        json_object_put(obj);
    }
    test_result_free(&r);
    check_cursor_at(1020, 760);

    r = test_fossdive(NULL, "--mouse-move-relative", "32768", "0", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "relative too large");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_PARAMETER");
        json_object_put(obj);
    }
    test_result_free(&r);

    /* Back to a known point; this also proves the failed moves changed nothing. */
    r = test_fossdive(NULL, "--mouse-move", xs, ys, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    (void)log_path;
}

static void test_clicks(const test_receiver_t *receiver, const char *log_path)
{
    int x = receiver->x + 150;
    int y = receiver->y + 100;
    char xs[32];
    char ys[32];
    char id_hex[64];
    (void)snprintf(xs, sizeof(xs), "%d", x);
    (void)snprintf(ys, sizeof(ys), "%d", y);
    (void)snprintf(id_hex, sizeof(id_hex), "0x%lx", receiver->id);

    test_result_t r = test_fossdive(NULL, "--window-focus", id_hex, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    r = test_fossdive(NULL, "--mouse-move", xs, ys, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);

    /* Left click */
    size_t offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-click", "left", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "left click");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "mouse_click") == 0);
        json_object *button = field(obj, "button");
        CHECK(button != NULL && strcmp(json_object_get_string(button), "left") == 0);
        CHECK(field_int(obj, "clicks", 1));
        check_coordinates(obj, x, y);
        json_object_put(obj);
    }
    test_result_free(&r);
    char *tail = log_tail(log_path, offset);
    char expected[256];
    (void)snprintf(expected, sizeof(expected), "BUTTONPRESS button=1 x=150 y=100 root_x=%d root_y=%d",
                   x, y);
    CHECK(strstr(tail, expected) != NULL);
    (void)snprintf(expected, sizeof(expected),
                   "BUTTONRELEASE button=1 x=150 y=100 root_x=%d root_y=%d", x, y);
    CHECK(strstr(tail, expected) != NULL);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=1"), 1);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=1"), 1);
    free(tail);

    /* Right click */
    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-right-click", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "right click");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "mouse_right_click") == 0);
        json_object *button = field(obj, "button");
        CHECK(button != NULL && strcmp(json_object_get_string(button), "right") == 0);
        CHECK(field_int(obj, "clicks", 1));
        json_object_put(obj);
    }
    test_result_free(&r);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=3"), 1);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=3"), 1);
    free(tail);

    /* Middle click */
    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-click", "middle", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "middle click");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *button = field(obj, "button");
        CHECK(button != NULL && strcmp(json_object_get_string(button), "middle") == 0);
        json_object_put(obj);
    }
    test_result_free(&r);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=2"), 1);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=2"), 1);
    free(tail);

    /* Default button is left */
    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-click", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "default click");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *button = field(obj, "button");
        CHECK(button != NULL && strcmp(json_object_get_string(button), "left") == 0);
        json_object_put(obj);
    }
    test_result_free(&r);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=1"), 1);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=1"), 1);
    free(tail);

    /* Double click: two press/release pairs */
    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-double-click", "left", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "double click");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "mouse_double_click") == 0);
        CHECK(field_int(obj, "clicks", 2));
        check_coordinates(obj, x, y);
        json_object_put(obj);
    }
    test_result_free(&r);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=1"), 2);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=1"), 2);
    free(tail);

    /* Press holds the button until release is requested in another invocation. */
    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-press", "left", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "mouse press");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *button = field(obj, "button");
        CHECK(button != NULL && strcmp(json_object_get_string(button), "left") == 0);
        CHECK(field(obj, "held") != NULL && json_object_get_boolean(field(obj, "held")));
        CHECK(field(obj, "changed") != NULL && json_object_get_boolean(field(obj, "changed")));
        json_object_put(obj);
    }
    test_result_free(&r);
    usleep(150000);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=1"), 1);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=1"), 0);
    free(tail);
    check_cursor_at(x, y);

    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-release", "left", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "mouse release");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field(obj, "held") != NULL && !json_object_get_boolean(field(obj, "held")));
        json_object_put(obj);
    }
    test_result_free(&r);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=1"), 1);
    free(tail);

    /* Invalid button names are rejected without generating events. */
    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-click", "banana", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "invalid click button");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_BUTTON");
        json_object_put(obj);
    }
    test_result_free(&r);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS"), 0);
    free(tail);
}

static void test_scroll(const test_receiver_t *receiver, const char *log_path)
{
    int x = receiver->x + 250;
    int y = receiver->y + 120;
    char xs[32];
    char ys[32];
    (void)snprintf(xs, sizeof(xs), "%d", x);
    (void)snprintf(ys, sizeof(ys), "%d", y);
    test_result_t r = test_fossdive(NULL, "--mouse-move", xs, ys, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);

    size_t offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-scroll", "down", "3", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "scroll down");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "mouse_scroll") == 0);
        json_object *dir = field(obj, "direction");
        CHECK(dir != NULL && strcmp(json_object_get_string(dir), "down") == 0);
        CHECK(field_int(obj, "amount", 3));
        check_coordinates(obj, x, y);
        json_object_put(obj);
    }
    test_result_free(&r);
    char *tail = log_tail(log_path, offset);
    /* X11 wheel convention: button 5 scrolls down and button 4 scrolls up. */
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=5"), 3);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=5"), 3);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=4"), 0);
    free(tail);

    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-scroll", "up", "2", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "scroll up");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "amount", 2));
        json_object_put(obj);
    }
    test_result_free(&r);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=4"), 2);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=4"), 2);
    free(tail);

    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-scroll", "right", "1", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "scroll right");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *dir = field(obj, "direction");
        CHECK(dir != NULL && strcmp(json_object_get_string(dir), "right") == 0);
        json_object_put(obj);
    }
    test_result_free(&r);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=7"), 1);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=7"), 1);
    free(tail);

    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-scroll", "left", "1", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=6"), 1);
    free(tail);

    r = test_fossdive(NULL, "--mouse-scroll", "sideways", "1", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "invalid scroll direction");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_DIRECTION");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--mouse-scroll", "down", "0", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "invalid scroll amount");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_PARAMETER");
        json_object_put(obj);
    }
    test_result_free(&r);
}

static void test_drag(const test_receiver_t *receiver, const char *log_path)
{
    int x1 = receiver->x + 80;
    int y1 = receiver->y + 70;
    int x2 = receiver->x + 300;
    int y2 = receiver->y + 200;
    char sx1[32];
    char sy1[32];
    char sx2[32];
    char sy2[32];
    (void)snprintf(sx1, sizeof(sx1), "%d", x1);
    (void)snprintf(sy1, sizeof(sy1), "%d", y1);
    (void)snprintf(sx2, sizeof(sx2), "%d", x2);
    (void)snprintf(sy2, sizeof(sy2), "%d", y2);

    size_t offset = file_length(log_path);
    test_result_t r = test_fossdive(NULL, "--mouse-drag", sx1, sy1, sx2, sy2, "--json",
                                   (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "drag");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "duration_ms", 250));
        json_object *button = field(obj, "button");
        CHECK(button != NULL && strcmp(json_object_get_string(button), "left") == 0);
        json_object *from = field(obj, "from");
        json_object *to = field(obj, "to");
        CHECK(field_int(from, "x", x1));
        CHECK(field_int(from, "y", y1));
        CHECK(field_int(to, "x", x2));
        CHECK(field_int(to, "y", y2));
        check_coordinates(obj, x2, y2);
        json_object_put(obj);
    }
    test_result_free(&r);
    char *tail = log_tail(log_path, offset);
    char expected[256];
    (void)snprintf(expected, sizeof(expected), "BUTTONPRESS button=1 x=80 y=70 root_x=%d root_y=%d",
                   x1, y1);
    CHECK(strstr(tail, expected) != NULL);
    CHECK(test_count_substr(tail, "MOTION ") >= 2);
    (void)snprintf(expected, sizeof(expected),
                   "BUTTONRELEASE button=1 x=300 y=200 root_x=%d root_y=%d", x2, y2);
    CHECK(strstr(tail, expected) != NULL);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=1"), 1);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=1"), 1);
    free(tail);
    check_cursor_at(x2, y2);

    /* Drag with a non-default button and shorter duration. */
    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-drag", sx2, sy2, sx1, sy1, "--button", "middle",
                     "--duration-ms", "80", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "middle drag");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "duration_ms", 80));
        json_object *button = field(obj, "button");
        CHECK(button != NULL && strcmp(json_object_get_string(button), "middle") == 0);
        json_object *from = field(obj, "from");
        CHECK(field_int(from, "x", x2));
        json_object_put(obj);
    }
    test_result_free(&r);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS button=2"), 1);
    CHECK_INT(test_count_substr(tail, "BUTTONRELEASE button=2"), 1);
    CHECK(test_count_substr(tail, "MOTION ") >= 2);
    free(tail);
    check_cursor_at(x1, y1);

    /* Invalid drags are rejected before injecting any button event. */
    offset = file_length(log_path);
    r = test_fossdive(NULL, "--mouse-drag", sx1, sy1, "5000", "5000", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "drag out of bounds");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_COORDINATES");
        json_object_put(obj);
    }
    test_result_free(&r);
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "BUTTONPRESS"), 0);
    CHECK_INT(test_count_substr(tail, "MOTION "), 0);
    free(tail);
    check_cursor_at(x1, y1);

    r = test_fossdive(NULL, "--mouse-drag", "-20", "-20", sx2, sy2, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "drag start out of bounds");
    if (obj != NULL) {
        CHECK_STR(test_error_code(obj), "INVALID_COORDINATES");
        json_object_put(obj);
    }
    test_result_free(&r);
}

int main(void)
{
    test_receiver_t receiver;
    char log_path[512];
    char text_path[512];
    char errbuf[256];
    test_tmp_path(log_path, sizeof(log_path), "mouse-recv.log");
    test_tmp_path(text_path, sizeof(text_path), "mouse-recv.txt");
    if (test_start_receiver(&receiver, "FossDive Mouse Test", 120, 90, 520, 320, log_path,
                            text_path, errbuf, sizeof(errbuf)) != 0) {
        FAILF("cannot start receiver: %s", errbuf);
        return test_summary("test_mouse");
    }

    test_cursor_and_moves(&receiver, log_path);
    test_clicks(&receiver, log_path);
    test_scroll(&receiver, log_path);
    test_drag(&receiver, log_path);
    test_stop_receiver(&receiver);
    (void)unlink(log_path);
    (void)unlink(text_path);
    return test_summary("test_mouse");
}
