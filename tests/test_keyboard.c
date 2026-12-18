/* Real keyboard input tests verified through the X11 receiver. */
#include "test_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/XKBlib.h>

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

static void settle(void)
{
    (void)usleep(120000);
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

static void check_text_append(const char *path, size_t offset, const char *expected,
                              const char *context)
{
    settle();
    char *all = test_read_file(path);
    if (all == NULL) {
        FAILF("%s: cannot read %s", context, path);
        return;
    }
    size_t len = strlen(all);
    if (len < offset) {
        FAILF("%s: text file shrank", context);
    } else {
        CHECK_STR(all + offset, expected);
    }
    free(all);
}

static void focus_receiver(const test_receiver_t *receiver)
{
    char id_hex[64];
    (void)snprintf(id_hex, sizeof(id_hex), "0x%lx", receiver->id);
    test_result_t r = test_fossdive(NULL, "--window-focus", id_hex, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    settle();
}

static void test_typing(const char *log_path, const char *text_path)
{
    size_t before_text = file_length(text_path);
    size_t offset = file_length(log_path);
    test_result_t r = test_fossdive(NULL, "--keyboard-type", "Hello 123!", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "type ascii");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "keyboard_type") == 0);
        CHECK(field_int(obj, "characters", 10));
        CHECK(field_int(obj, "bytes", 10));
        json_object_put(obj);
    }
    test_result_free(&r);
    check_text_append(text_path, before_text, "Hello 123!", "ascii typing");
    char *tail = log_tail(log_path, offset);
    CHECK(test_count_substr(tail, "KEYPRESS") >= 10);
    CHECK(test_count_substr(tail, "KEYRELEASE") >= 10);
    CHECK(strstr(tail, "name=H") != NULL);
    CHECK(strstr(tail, "name=e") != NULL);
    CHECK(strstr(tail, "name=exclam") != NULL);
    CHECK(strstr(tail, "name=space") != NULL);
    free(tail);

    /* Empty text is valid and generates no key events. */
    before_text = file_length(text_path);
    offset = file_length(log_path);
    r = test_fossdive(NULL, "--keyboard-type", "", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "type empty");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "characters", 0));
        CHECK(field_int(obj, "bytes", 0));
        json_object_put(obj);
    }
    test_result_free(&r);
    settle();
    check_text_append(text_path, before_text, "", "empty typing");
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "KEYPRESS"), 0);
    free(tail);

    /* Unicode characters outside the layout use the temporary remap path. */
    before_text = file_length(text_path);
    offset = file_length(log_path);
    r = test_fossdive(NULL, "--keyboard-type", "caf\xC3\xA9 \xE2\x98\x83 \xE2\x82\xAC", "--json",
                     (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "type unicode");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "characters", 8));
        CHECK(field_int(obj, "bytes", 13));
        json_object_put(obj);
    }
    test_result_free(&r);
    check_text_append(text_path, before_text, "caf\xC3\xA9 \xE2\x98\x83 \xE2\x82\xAC", "unicode typing");
    tail = log_tail(log_path, offset);
    CHECK(strstr(tail, "name=eacute") != NULL);
    CHECK(strstr(tail, "name=U2603") != NULL);
    CHECK(strstr(tail, "name=U20AC") != NULL);
    free(tail);

    /* Newline and tab are typed as Return and Tab inside text. */
    before_text = file_length(text_path);
    r = test_fossdive(NULL, "--keyboard-type", "a\nb\tc", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "type newline tab");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "characters", 5));
        CHECK(field_int(obj, "bytes", 5));
        json_object_put(obj);
    }
    test_result_free(&r);
    check_text_append(text_path, before_text, "a\nb\tc", "newline/tab typing");
}

static void set_caps_lock(bool enabled)
{
    Display *dpy = XOpenDisplay(NULL);
    if (dpy == NULL) {
        FAILF("cannot open the test display to change Caps Lock");
        return;
    }
    XkbLockModifiers(dpy, XkbUseCoreKbd, LockMask, enabled ? LockMask : 0);
    XSync(dpy, False);
    XCloseDisplay(dpy);
    settle();
}

static void test_caps_lock(const char *text_path)
{
    set_caps_lock(true);
    size_t before_text = file_length(text_path);
    test_result_t r = test_fossdive(NULL, "--keyboard-type", "Hello World 123!", "--json",
                                   (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "type with Caps Lock on");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "characters", 16));
        json_object_put(obj);
    }
    test_result_free(&r);
    check_text_append(text_path, before_text, "Hello World 123!", "Caps Lock typing");

    /* Lowercase text and single-key taps must also respect Caps Lock. */
    before_text = file_length(text_path);
    r = test_fossdive(NULL, "--keyboard-type", "lower UPPER", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    check_text_append(text_path, before_text, "lower UPPER", "Caps Lock mixed typing");

    before_text = file_length(text_path);
    r = test_fossdive(NULL, "--keyboard-press", "A", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    check_text_append(text_path, before_text, "A", "Caps Lock single key");

    set_caps_lock(false);
    before_text = file_length(text_path);
    r = test_fossdive(NULL, "--keyboard-type", "Hello again", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    check_text_append(text_path, before_text, "Hello again", "typing after Caps Lock off");
}

static void test_typing_errors(const char *log_path, const char *text_path)
{
    size_t before_text = file_length(text_path);
    size_t offset = file_length(log_path);

    /* Invalid UTF-8 */
    const char bad_utf8[] = {'b', 'a', 'd', (char)0xFF, '\0'};
    test_result_t r = test_fossdive(NULL, "--keyboard-type", bad_utf8, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    json_object *obj = test_parse_json(&r, "invalid utf8");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_TEXT");
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "keyboard_type") == 0);
        json_object_put(obj);
    }
    test_result_free(&r);

    /* Control character */
    r = test_fossdive(NULL, "--keyboard-type", "line\x01break", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "control character");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "UNSUPPORTED_CHARACTER");
        json_object_put(obj);
    }
    test_result_free(&r);

    /* Overlong text */
    char *long_text = malloc(5000);
    if (long_text != NULL) {
        memset(long_text, 'a', 4999);
        long_text[4999] = '\0';
        r = test_fossdive(NULL, "--keyboard-type", long_text, "--json", (char *)NULL);
        CHECK_INT(r.exit_code, 2);
        obj = test_parse_json(&r, "overlong text");
        if (obj != NULL) {
            CHECK(!test_json_success(obj));
            CHECK_STR(test_error_code(obj), "INVALID_TEXT");
            json_object_put(obj);
        }
        test_result_free(&r);
        free(long_text);
    }

    settle();
    check_text_append(text_path, before_text, "", "failed typing must not type anything");
    char *tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "KEYPRESS"), 0);
    free(tail);
}

static void test_special_keys(const char *log_path, const char *text_path)
{
    struct key_case {
        const char *name;
        const char *expected;
        const char *expected_text;
    };
    static const struct key_case cases[] = {
        {"ENTER", "name=Return", "\n"},
        {"ESC", "name=Escape", ""},
        {"TAB", "name=Tab", "\t"},
        {"SPACE", "name=space", " "},
        {"BACKSPACE", "name=BackSpace", ""},
        {"DELETE", "name=Delete", ""},
        {"HOME", "name=Home", ""},
        {"END", "name=End", ""},
        {"PAGEUP", "name=Prior", ""},
        {"PAGEDOWN", "name=Next", ""},
        {"UP", "name=Up", ""},
        {"DOWN", "name=Down", ""},
        {"LEFT", "name=Left", ""},
        {"RIGHT", "name=Right", ""},
        {"F1", "name=F1", ""},
        {"F5", "name=F5", ""},
        {"F12", "name=F12", ""},
        {"CTRL", "name=Control_L", ""},
        {"ALT", "name=Alt_L", ""},
        {"SHIFT", "name=Shift_L", ""},
        {"SUPER", "name=Super_L", ""},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        size_t offset = file_length(log_path);
        size_t before_text = file_length(text_path);
        test_result_t r = test_fossdive(NULL, "--keyboard-press", cases[i].name, "--json",
                                       (char *)NULL);
        CHECK_INT(r.exit_code, 0);
        json_object *obj = test_parse_json(&r, cases[i].name);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            json_object *action = field(obj, "action");
            CHECK(action != NULL && strcmp(json_object_get_string(action), "keyboard_press") == 0);
            json_object *key = field(obj, "key");
            CHECK(key != NULL && strcmp(json_object_get_string(key), cases[i].name) == 0);
            json_object_put(obj);
        }
        test_result_free(&r);
        settle();
        char *tail = log_tail(log_path, offset);
        if (strstr(tail, cases[i].expected) == NULL) {
            FAILF("key %s did not produce %s in receiver log: %s", cases[i].name,
                  cases[i].expected, tail);
        } else {
            CHECK(true);
        }
        CHECK_INT(test_count_substr(tail, "KEYPRESS"), 1);
        CHECK_INT(test_count_substr(tail, "KEYRELEASE"), 1);
        free(tail);
        check_text_append(text_path, before_text, cases[i].expected_text, cases[i].name);
    }

    /* Lowercase aliases should resolve too. */
    size_t offset = file_length(log_path);
    test_result_t r = test_fossdive(NULL, "--keyboard-press", "enter", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    settle();
    char *tail = log_tail(log_path, offset);
    CHECK(strstr(tail, "name=Return") != NULL);
    free(tail);

    r = test_fossdive(NULL, "--keyboard-press", "NOTAKEY", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    json_object *obj = test_parse_json(&r, "unknown key");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_KEY");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--keyboard-press", "", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "empty key");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_KEY");
        json_object_put(obj);
    }
    test_result_free(&r);
}

static bool log_has_key(const char *tail, const char *keysym_name)
{
    char needle[160];
    (void)snprintf(needle, sizeof(needle), "name=%s state=", keysym_name);
    return strstr(tail, needle) != NULL;
}

static void test_hotkeys(const char *log_path, const char *text_path)
{
    struct hotkey_case {
        const char *combo;
        const char *key_name;
        const char *mod1;
        const char *mod2;
        int keys;
    };
    static const struct hotkey_case cases[] = {
        {"CTRL+C", "c", "Control_L", NULL, 2},
        {"CTRL+V", "v", "Control_L", NULL, 2},
        {"CTRL+L", "l", "Control_L", NULL, 2},
        {"CTRL+SHIFT+S", "S", "Control_L", "Shift_L", 3},
        {"ALT+X", "x", "Alt_L", NULL, 2},
        {"CTRL+SHIFT+ESC", "Escape", "Control_L", "Shift_L", 3},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        size_t offset = file_length(log_path);
        size_t before_text = file_length(text_path);
        test_result_t r = test_fossdive(NULL, "--keyboard-hotkey", cases[i].combo, "--json",
                                       (char *)NULL);
        CHECK_INT(r.exit_code, 0);
        json_object *obj = test_parse_json(&r, cases[i].combo);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            json_object *action = field(obj, "action");
            CHECK(action != NULL && strcmp(json_object_get_string(action), "keyboard_hotkey") == 0);
            json_object *combo = field(obj, "combo");
            CHECK(combo != NULL && strcmp(json_object_get_string(combo), cases[i].combo) == 0);
            json_object_put(obj);
        }
        test_result_free(&r);
        settle();
        char *tail = log_tail(log_path, offset);
        CHECK(log_has_key(tail, cases[i].key_name));
        CHECK(log_has_key(tail, cases[i].mod1));
        if (cases[i].mod2 != NULL) {
            CHECK(log_has_key(tail, cases[i].mod2));
        }
        CHECK_INT(test_count_substr(tail, "KEYPRESS keycode="), cases[i].keys);
        CHECK_INT(test_count_substr(tail, "KEYRELEASE keycode="), cases[i].keys);
        free(tail);
        /* Control/Alt combinations do not insert text into the receiver. */
        check_text_append(text_path, before_text, "", cases[i].combo);
    }

    /* Release ordering: modifiers wrap the key. */
    size_t offset = file_length(log_path);
    test_result_t r = test_fossdive(NULL, "--keyboard-hotkey", "CTRL+L", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    test_result_free(&r);
    settle();
    char *tail = log_tail(log_path, offset);
    const char *p_ctrl_down = strstr(tail, "KEYPRESS");
    const char *p_l = strstr(tail, "name=l");
    CHECK(p_ctrl_down != NULL && p_l != NULL);
    if (p_ctrl_down != NULL && p_l != NULL) {
        CHECK(p_l > p_ctrl_down);
    }
    CHECK_INT(test_count_substr(tail, "KEYPRESS keycode="), 2);
    CHECK_INT(test_count_substr(tail, "KEYRELEASE keycode="), 2);
    free(tail);

    static const char *const bad_combos[] = {"CTRL", "CTRL+", "CTRL+CTRL", "CTRL+NOSUCHKEY", "", "+"};
    for (size_t i = 0; i < sizeof(bad_combos) / sizeof(bad_combos[0]); i++) {
        offset = file_length(log_path);
        r = test_fossdive(NULL, "--keyboard-hotkey", bad_combos[i], "--json", (char *)NULL);
        CHECK_INT(r.exit_code, 2);
        json_object *obj = test_parse_json(&r, "bad hotkey");
        if (obj != NULL) {
            CHECK(!test_json_success(obj));
            CHECK_STR(test_error_code(obj), "INVALID_KEY_COMBO");
            json_object_put(obj);
        }
        test_result_free(&r);
        tail = log_tail(log_path, offset);
        CHECK_INT(test_count_substr(tail, "KEYPRESS"), 0);
        free(tail);
    }
}

static void test_hold_release_oneshot(const char *log_path)
{
    size_t offset = file_length(log_path);
    test_result_t r = test_fossdive(NULL, "--keyboard-hold", "SHIFT", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "hold shift");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field(obj, "held") != NULL && json_object_get_boolean(field(obj, "held")));
        CHECK(field(obj, "changed") != NULL && json_object_get_boolean(field(obj, "changed")));
        json_object_put(obj);
    }
    test_result_free(&r);
    settle();
    char *tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "KEYPRESS"), 1);
    CHECK_INT(test_count_substr(tail, "KEYRELEASE"), 0);
    CHECK(strstr(tail, "name=Shift_L") != NULL);
    free(tail);

    offset = file_length(log_path);
    r = test_fossdive(NULL, "--keyboard-release", "SHIFT", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "release shift");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field(obj, "held") != NULL && !json_object_get_boolean(field(obj, "held")));
        json_object_put(obj);
    }
    test_result_free(&r);
    settle();
    tail = log_tail(log_path, offset);
    CHECK_INT(test_count_substr(tail, "KEYRELEASE"), 1);
    CHECK(strstr(tail, "name=Shift_L") != NULL);
    free(tail);
}

int main(void)
{
    test_receiver_t receiver;
    char log_path[512];
    char text_path[512];
    char errbuf[256];
    test_tmp_path(log_path, sizeof(log_path), "kbd-recv.log");
    test_tmp_path(text_path, sizeof(text_path), "kbd-recv.txt");
    if (test_start_receiver(&receiver, "FossDive Keyboard Test", 120, 90, 520, 320, log_path,
                            text_path, errbuf, sizeof(errbuf)) != 0) {
        FAILF("cannot start receiver: %s", errbuf);
        return test_summary("test_keyboard");
    }
    focus_receiver(&receiver);
    test_typing(log_path, text_path);
    test_caps_lock(text_path);
    test_typing_errors(log_path, text_path);
    test_special_keys(log_path, text_path);
    test_hotkeys(log_path, text_path);
    test_hold_release_oneshot(log_path);
    test_stop_receiver(&receiver);
    (void)unlink(log_path);
    (void)unlink(text_path);
    return test_summary("test_keyboard");
}
