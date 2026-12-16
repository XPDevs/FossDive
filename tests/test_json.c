/* JSON validity, response envelope and escaping tests. */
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

/* json-c 0.17 represents JSON null as a NULL value; the key must still exist. */
static bool field_is_null(json_object *obj, const char *key)
{
    json_object *value = (json_object *)0x1;
    if (obj == NULL || !json_object_object_get_ex(obj, key, &value)) {
        return false;
    }
    return value == NULL || json_object_is_type(value, json_type_null);
}

static bool field_is_string(json_object *obj, const char *key, const char *expected)
{
    json_object *value = field(obj, key);
    return value != NULL && json_object_is_type(value, json_type_string) &&
           strcmp(json_object_get_string(value), expected) == 0;
}

static bool field_is_nonempty_string(json_object *obj, const char *key)
{
    json_object *value = field(obj, key);
    return value != NULL && json_object_is_type(value, json_type_string) &&
           json_object_get_string(value)[0] != '\0';
}

static void check_single_line(const test_result_t *r, const char *context)
{
    size_t len = strlen(r->out);
    bool single = len > 0 && r->out[len - 1] == '\n';
    for (size_t i = 0; single && i + 1 < len; i++) {
        if (r->out[i] == '\n') {
            single = false;
        }
    }
    if (!single) {
        FAILF("%s: expected exactly one JSON line, got: %s", context, r->out);
    } else {
        CHECK(true);
    }
}

static void test_version_human(void)
{
    test_result_t r = test_fossdive(NULL, "--version", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    CHECK_INT(r.term_signal, 0);
    CHECK_STR(r.out, "FossDive 1.0.0\n");
    CHECK_STR(r.err, "");
    test_result_free(&r);
}

static void test_version_json(void)
{
    test_result_t r = test_fossdive(NULL, "--version", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    CHECK_INT(r.term_signal, 0);
    CHECK_STR(r.err, "");
    check_single_line(&r, "version json");
    json_object *obj = test_parse_json(&r, "version json");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_is_string(obj, "action", "version"));
        CHECK(field_is_string(obj, "name", "FossDive"));
        CHECK(field_is_string(obj, "version", "1.0.0"));
        CHECK(field(obj, "error") == NULL);
        json_object_put(obj);
    }
    test_result_free(&r);
}

static void test_help_json(void)
{
    test_result_t r = test_fossdive(NULL, "--help", "--output-format", "json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    CHECK_INT(r.term_signal, 0);
    CHECK_STR(r.err, "");
    check_single_line(&r, "help json");
    json_object *obj = test_parse_json(&r, "help json");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_is_string(obj, "action", "help"));
        json_object *help = field(obj, "help");
        CHECK(help != NULL && json_object_is_type(help, json_type_string));
        if (help != NULL) {
            const char *text = json_object_get_string(help);
            CHECK(strstr(text, "USAGE") != NULL);
            CHECK(strstr(text, "--session") != NULL);
            CHECK(strstr(text, "--screenshot") != NULL);
        }
        json_object_put(obj);
    }
    test_result_free(&r);
}

static void test_unknown_option_error_json(void)
{
    test_result_t r = test_fossdive(NULL, "--json", "--definitely-not-an-option", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    CHECK_INT(r.term_signal, 0);
    CHECK_STR(r.err, "");
    check_single_line(&r, "unknown option");
    json_object *obj = test_parse_json(&r, "unknown option");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK(field_is_string(obj, "action", "arguments"));
        CHECK_STR(test_error_code(obj), "INVALID_ARGUMENTS");
        CHECK(field_is_nonempty_string(field(obj, "error"), "message"));
        json_object *error = field(obj, "error");
        CHECK(field_is_nonempty_string(error, "message"));
        json_object_put(obj);
    }
    test_result_free(&r);
}

static void test_invalid_coordinates_error_json(void)
{
    test_result_t r = test_fossdive(NULL, "--mouse-move", "99999", "99999", "--output-format",
                                   "json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    CHECK_INT(r.term_signal, 0);
    check_single_line(&r, "invalid coordinates");
    json_object *obj = test_parse_json(&r, "invalid coordinates");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK(field_is_string(obj, "action", "mouse_move"));
        CHECK_STR(test_error_code(obj), "INVALID_COORDINATES");
        json_object *error = field(obj, "error");
        CHECK(field_is_nonempty_string(error, "message"));
        CHECK(field(obj, "coordinates") == NULL);
        json_object_put(obj);
    }
    test_result_free(&r);
}

static void test_session_parse_error_is_single_json_line(void)
{
    test_result_t r = test_fossdive("not json\n", "--session", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    CHECK_INT(r.term_signal, 0);
    check_single_line(&r, "session invalid json");
    json_object *obj = test_parse_json(&r, "session invalid json");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK(field_is_string(obj, "action", "request"));
        CHECK_STR(test_error_code(obj), "INVALID_JSON");
        CHECK(field_is_null(obj, "id"));
        json_object_put(obj);
    }
    CHECK(strstr(r.err, "session started") != NULL);
    test_result_free(&r);
}

static void test_json_string_escaping_in_path(void)
{
    char path[512];
    test_tmp_path(path, sizeof(path), "json \"quoted\" \\ path \xC3\xBC.png");
    test_result_t r = test_fossdive(NULL, "--screenshot", "--output", path, "--json",
                                   (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "escaped path");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        if (test_json_success(obj)) {
            CHECK(field_is_string(obj, "image_path", path));
            CHECK(access(path, R_OK) == 0);
        }
        json_object_put(obj);
    }
    (void)unlink(path);
    test_result_free(&r);
}

static void test_human_error_routing(void)
{
    test_result_t r = test_fossdive(NULL, "--mouse-move", "99999", "99999", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    CHECK_STR(r.out, "");
    CHECK(strstr(r.err, "Error [INVALID_COORDINATES]") != NULL);
    CHECK(strstr(r.err, "outside the active displays") != NULL);
    test_result_free(&r);
}

int main(void)
{
    test_version_human();
    test_version_json();
    test_help_json();
    test_unknown_option_error_json();
    test_invalid_coordinates_error_json();
    test_session_parse_error_is_single_json_line();
    test_json_string_escaping_in_path();
    test_human_error_routing();
    return test_summary("test_json");
}
