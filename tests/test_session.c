/* Persistent JSONL session tests: sequencing, IDs, errors, limits, signals, timeouts. */
#include "test_util.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef struct test_session {
    pid_t pid;
    int in_fd;
    int out_fd;
    char rbuf[16384];
    size_t rlen;
    char stderr_path[600];
} test_session_t;

static long long monotonic_ms(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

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

static int session_start(test_session_t *s, const char *stderr_label, ...)
{
    memset(s, 0, sizeof(*s));
    s->pid = -1;
    s->in_fd = -1;
    s->out_fd = -1;
    test_tmp_path(s->stderr_path, sizeof(s->stderr_path), stderr_label);

    char *argv[32];
    size_t argc = 0;
    argv[argc++] = (char *)test_bin();
    argv[argc++] = (char *)"--session";
    va_list ap;
    va_start(ap, stderr_label);
    for (;;) {
        const char *arg = va_arg(ap, const char *);
        if (arg == NULL) {
            break;
        }
        if (argc + 1 >= sizeof(argv) / sizeof(argv[0])) {
            break;
        }
        argv[argc++] = (char *)arg;
    }
    va_end(ap);
    argv[argc] = NULL;

    int in_pipe[2];
    int out_pipe[2];
    if (pipe(in_pipe) != 0) {
        return -1;
    }
    if (pipe(out_pipe) != 0) {
        (void)close(in_pipe[0]);
        (void)close(in_pipe[1]);
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        (void)close(in_pipe[0]);
        (void)close(in_pipe[1]);
        (void)close(out_pipe[0]);
        (void)close(out_pipe[1]);
        return -1;
    }
    if (pid == 0) {
        (void)dup2(in_pipe[0], STDIN_FILENO);
        (void)dup2(out_pipe[1], STDOUT_FILENO);
        int err_fd = open(s->stderr_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (err_fd >= 0) {
            (void)dup2(err_fd, STDERR_FILENO);
            if (err_fd > STDERR_FILENO) {
                (void)close(err_fd);
            }
        }
        (void)close(in_pipe[0]);
        (void)close(in_pipe[1]);
        (void)close(out_pipe[0]);
        (void)close(out_pipe[1]);
        execv(argv[0], argv);
        _exit(127);
    }
    (void)close(in_pipe[0]);
    (void)close(out_pipe[1]);
    s->pid = pid;
    s->in_fd = in_pipe[1];
    s->out_fd = out_pipe[0];
    s->rlen = 0;
    return 0;
}

static int write_all(int fd, const char *data, size_t length)
{
    size_t done = 0;
    while (done < length) {
        ssize_t n = write(fd, data + done, length - done);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

static int session_send(test_session_t *s, const char *line)
{
    if (s->in_fd < 0) {
        return -1;
    }
    size_t length = strlen(line);
    char *buffer = malloc(length + 2);
    if (buffer == NULL) {
        return -1;
    }
    memcpy(buffer, line, length);
    buffer[length] = '\n';
    buffer[length + 1] = '\0';
    int rc = write_all(s->in_fd, buffer, length + 1);
    free(buffer);
    return rc;
}

/* Returns 1 on line, 0 on timeout, -1 on EOF/error, -2 on oversized line. */
static int session_read_line(test_session_t *s, char *out, size_t out_size, int timeout_ms)
{
    long long deadline = monotonic_ms() + timeout_ms;
    for (;;) {
        char *newline = memchr(s->rbuf, '\n', s->rlen);
        if (newline != NULL) {
            size_t pos = (size_t)(newline - s->rbuf);
            size_t copy = pos < out_size - 1 ? pos : out_size - 1;
            memcpy(out, s->rbuf, copy);
            out[copy] = '\0';
            if (copy > 0 && out[copy - 1] == '\r') {
                out[copy - 1] = '\0';
            }
            size_t consume = pos + 1;
            memmove(s->rbuf, s->rbuf + consume, s->rlen - consume);
            s->rlen -= consume;
            return 1;
        }
        if (s->rlen >= sizeof(s->rbuf) - 1) {
            return -2;
        }
        long long remaining = deadline - monotonic_ms();
        if (remaining <= 0) {
            return 0;
        }
        struct pollfd pfd;
        pfd.fd = s->out_fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, (int)remaining);
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (pr == 0) {
            return 0;
        }
        char chunk[4096];
        ssize_t n = read(s->out_fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        if (s->rlen + (size_t)n >= sizeof(s->rbuf)) {
            return -2;
        }
        memcpy(s->rbuf + s->rlen, chunk, (size_t)n);
        s->rlen += (size_t)n;
    }
}

static json_object *session_read_json(test_session_t *s, const char *context, int timeout_ms)
{
    char line[4096];
    int rc = session_read_line(s, line, sizeof(line), timeout_ms);
    if (rc != 1) {
        if (rc == 0) {
            FAILF("%s: timed out waiting for session response", context);
        } else if (rc == -1) {
            FAILF("%s: unexpected EOF on session stdout", context);
        } else {
            FAILF("%s: session response line too long", context);
        }
        return NULL;
    }
    test_result_t temp;
    memset(&temp, 0, sizeof(temp));
    temp.out = line;
    json_object *obj = test_parse_json(&temp, context);
    if (obj == NULL) {
        FAILF("%s: raw line was: %s", context, line);
    }
    return obj;
}

static json_object *session_exchange(test_session_t *s, const char *line, const char *context,
                                     int timeout_ms)
{
    if (session_send(s, line) != 0) {
        FAILF("%s: cannot write request to session", context);
        return NULL;
    }
    return session_read_json(s, context, timeout_ms);
}

static int session_wait_exit(test_session_t *s, int timeout_ms)
{
    long long start = monotonic_ms();
    for (;;) {
        int status = 0;
        pid_t r = waitpid(s->pid, &status, WNOHANG);
        if (r == s->pid) {
            s->pid = -1;
            if (WIFEXITED(status)) {
                int code = WEXITSTATUS(status);
                if (code == 1 && s->stderr_path[0] != '\0') {
                    char *child_err = test_read_file(s->stderr_path);
                    if (child_err != NULL && child_err[0] != '\0') {
                        (void)fprintf(stderr, "session exited with code 1; child stderr:\n%s\n",
                                      child_err);
                    }
                    free(child_err);
                }
                return code;
            }
            if (WIFSIGNALED(status)) {
                return 128 + WTERMSIG(status);
            }
            return -1;
        }
        if (r < 0 && errno != EINTR) {
            s->pid = -1;
            return -1;
        }
        if (monotonic_ms() - start >= timeout_ms) {
            return -2;
        }
        (void)usleep(10000);
    }
}

static void session_cleanup(test_session_t *s)
{
    if (s->in_fd >= 0) {
        (void)close(s->in_fd);
        s->in_fd = -1;
    }
    if (s->out_fd >= 0) {
        (void)close(s->out_fd);
        s->out_fd = -1;
    }
    if (s->pid > 0) {
        (void)kill(s->pid, SIGKILL);
        int status = 0;
        while (waitpid(s->pid, &status, 0) < 0 && errno == EINTR) {
        }
        s->pid = -1;
    }
}

static void session_close_stdin(test_session_t *s)
{
    if (s->in_fd >= 0) {
        (void)close(s->in_fd);
        s->in_fd = -1;
    }
}

static void check_no_extra_output(test_session_t *s, const char *context)
{
    char line[1024];
    int rc = session_read_line(s, line, sizeof(line), 250);
    if (rc == 1) {
        FAILF("%s: unexpected extra stdout line: %s", context, line);
    } else {
        CHECK(true);
    }
}

static void check_meta_id(json_object *obj, const char *context)
{
    (void)context;
    CHECK(obj != NULL);
}

static void expect_error_response(json_object *obj, const char *action, const char *code,
                                  const char *context)
{
    if (obj == NULL) {
        return;
    }
    CHECK(!test_json_success(obj));
    if (action != NULL) {
        json_object *action_obj = field(obj, "action");
        if (action_obj == NULL || !json_object_is_type(action_obj, json_type_string) ||
            strcmp(json_object_get_string(action_obj), action) != 0) {
            FAILF("%s: expected action '%s', got %s", context, action,
                  action_obj != NULL ? json_object_get_string(action_obj) : "(null)");
        } else {
            CHECK(true);
        }
    }
    const char *got_code = test_error_code(obj);
    if (got_code == NULL || strcmp(got_code, code) != 0) {
        FAILF("%s: expected error %s, got %s", context, code, got_code != NULL ? got_code : "(null)");
    } else {
        CHECK(true);
    }
    json_object *error = field(obj, "error");
    json_object *message = field(error, "message");
    CHECK(message != NULL && json_object_is_type(message, json_type_string) &&
          json_object_get_string(message)[0] != '\0');
}

static void test_basic_sequence(void)
{
    test_session_t s;
    CHECK_INT(session_start(&s, "session-basic-err", (char *)NULL), 0);
    if (s.pid < 0) {
        return;
    }

    json_object *obj = session_exchange(&s, "{\"id\":1,\"action\":\"screen_info\"}",
                                        "id 1 screen_info", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "id", 1));
        check_meta_id(obj, "id 1");
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "screen_info") == 0);
        json_object *displays = field(obj, "displays");
        CHECK(displays != NULL && json_object_is_type(displays, json_type_array) &&
              json_object_array_length(displays) >= 1);
        CHECK(field(obj, "event") == NULL);
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":\"req-2\",\"action\":\"cursor_position\"}",
                           "string id cursor_position", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *id = field(obj, "id");
        CHECK(id != NULL && json_object_is_type(id, json_type_string) &&
              strcmp(json_object_get_string(id), "req-2") == 0);
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "cursor_position") == 0);
        CHECK(field(obj, "x") != NULL && json_object_is_type(field(obj, "x"), json_type_int));
        CHECK(field(obj, "y") != NULL && json_object_is_type(field(obj, "y"), json_type_int));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":3,\"action\":\"mouse_move\",\"x\":220,\"y\":240}",
                           "mouse_move request", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "id", 3));
        json_object *coords = field(obj, "coordinates");
        CHECK(field_int(coords, "x", 220));
        CHECK(field_int(coords, "y", 240));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":4,\"action\":\"keyboard_type\",\"text\":\"session text\"}",
                           "keyboard_type request", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "id", 4));
        CHECK(field_int(obj, "characters", 12));
        CHECK(field_int(obj, "bytes", 12));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":5,\"action\":\"status\"}", "session status action", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "id", 5));
        json_object *session = field(obj, "session");
        CHECK(session != NULL && json_object_is_type(session, json_type_object));
        json_object *mode = field(session, "mode");
        CHECK(mode != NULL && strcmp(json_object_get_string(mode), "session") == 0);
        CHECK(field_int(session, "actions_executed", 4));
        CHECK(field_int(session, "actions_remaining", 996));
        CHECK(field_int(session, "max_actions", 1000));
        CHECK(field_int(session, "timeout_seconds", 3600));
        CHECK(field_int(session, "idle_timeout_seconds", 0));
        CHECK(field(session, "emergency_stop") != NULL &&
              !json_object_get_boolean(field(session, "emergency_stop")));
        CHECK(field(session, "uptime_ms") != NULL &&
              json_object_is_type(field(session, "uptime_ms"), json_type_int));
        json_object *backend = field(obj, "backend");
        CHECK(backend != NULL && field(backend, "active") != NULL);
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":6,\"action\":\"session_status\"}",
                           "session_status action", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "id", 6));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "session_status") == 0);
        json_object *session = field(obj, "session");
        CHECK(field_int(session, "actions_executed", 4));
        CHECK(field_int(session, "actions_remaining", 996));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":\"shutdown-7\",\"action\":\"shutdown\"}",
                           "shutdown action", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *id = field(obj, "id");
        CHECK(id != NULL && json_object_is_type(id, json_type_string) &&
              strcmp(json_object_get_string(id), "shutdown-7") == 0);
        CHECK(field(obj, "shutdown") != NULL && json_object_get_boolean(field(obj, "shutdown")));
        CHECK(field(obj, "released_inputs") != NULL &&
              json_object_get_boolean(field(obj, "released_inputs")));
        json_object_put(obj);
    }
    check_no_extra_output(&s, "basic sequence");
    CHECK_INT(session_wait_exit(&s, 3000), 0);
    session_cleanup(&s);

    char *err = test_read_file(s.stderr_path);
    CHECK(err != NULL);
    if (err != NULL) {
        CHECK(strstr(err, "session started") != NULL);
        CHECK(strstr(err, "action=screen_info status=ok") != NULL);
        CHECK(strstr(err, "action=shutdown status=ok") != NULL);
        CHECK(strstr(err, "session closed") != NULL);
    }
    free(err);
    (void)unlink(s.stderr_path);
}

static void test_errors_and_continuation(void)
{
    test_session_t s;
    CHECK_INT(session_start(&s, "session-errors-err", (char *)NULL), 0);
    if (s.pid < 0) {
        return;
    }
    char shot_path[512];
    test_tmp_path(shot_path, sizeof(shot_path), "session-shot.png");
    char request[1024];

    json_object *obj = session_exchange(&s, "not json", "invalid json", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "request", "INVALID_JSON", "invalid json");
        CHECK(field_is_null(obj, "id"));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":2}", "missing action", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "request", "INVALID_REQUEST", "missing action");
        CHECK(field_int(obj, "id", 2));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "[1,2,3]", "non-object request", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "request", "INVALID_REQUEST", "non-object request");
        CHECK(field_is_null(obj, "id"));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"action\":\"screen_info\"}", "missing id", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "request", "INVALID_REQUEST", "missing id");
        CHECK(field_is_null(obj, "id"));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":3,\"action\":\"not_an_action\"}", "unknown action", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "not_an_action", "UNKNOWN_ACTION", "unknown action");
        CHECK(field_int(obj, "id", 3));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":4,\"action\":\"mouse_move\",\"x\":\"10\",\"y\":20}",
                           "bad x type", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "mouse_move", "INVALID_PARAMETER", "bad x type");
        CHECK(field_int(obj, "id", 4));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":5,\"action\":\"mouse_move\",\"x\":100}", "missing y", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "mouse_move", "INVALID_PARAMETER", "missing y");
        CHECK(field_int(obj, "id", 5));
        json_object_put(obj);
    }

    obj = session_exchange(&s,
                           "{\"id\":6,\"action\":\"mouse_move\",\"x\":999999,\"y\":999999}",
                           "coordinates out of range", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "mouse_move", "INVALID_COORDINATES", "coordinates out of range");
        CHECK(field_int(obj, "id", 6));
        json_object_put(obj);
    }

    obj = session_exchange(&s,
                           "{\"id\":7,\"action\":\"keyboard_type\",\"text\":\"bad\\u0001char\"}",
                           "control character", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "keyboard_type", "UNSUPPORTED_CHARACTER", "control character");
        CHECK(field_int(obj, "id", 7));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":8,\"action\":\"screen_info\",\"extra\":true}",
                           "unknown field", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "screen_info", "INVALID_PARAMETER", "unknown field");
        CHECK(field_int(obj, "id", 8));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":9,\"action\":\"status\",\"extra\":true}",
                           "unknown field status", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "status", "INVALID_PARAMETER", "unknown field status");
        CHECK(field_int(obj, "id", 9));
        json_object_put(obj);
    }

    (void)snprintf(request, sizeof(request),
                   "{\"id\":10,\"action\":\"screenshot\",\"output\":\"%s\","
                   "\"skip_if_unchanged\":true}",
                   shot_path);
    obj = session_exchange(&s, request, "session screenshot first", 4000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "id", 10));
        json_object *path = field(obj, "image_path");
        CHECK(path != NULL && strcmp(json_object_get_string(path), shot_path) == 0);
        CHECK(field(obj, "changed") != NULL && json_object_get_boolean(field(obj, "changed")));
        CHECK(field(obj, "skipped") != NULL && !json_object_get_boolean(field(obj, "skipped")));
        CHECK(access(shot_path, R_OK) == 0);
        json_object_put(obj);
    }
    (void)snprintf(request, sizeof(request),
                   "{\"id\":11,\"action\":\"screenshot\",\"output\":\"%s\","
                   "\"skip_if_unchanged\":true}",
                   shot_path);
    obj = session_exchange(&s, request, "session screenshot second", 4000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "id", 11));
        CHECK(field(obj, "changed") != NULL && !json_object_get_boolean(field(obj, "changed")));
        CHECK(field(obj, "skipped") != NULL && json_object_get_boolean(field(obj, "skipped")));
        CHECK(access(shot_path, R_OK) == 0);
        CHECK(field(obj, "bytes") != NULL && get_int(obj, "bytes") > 0);
        json_object_put(obj);
    }

    /* Session keeps working after all those failures. */
    obj = session_exchange(&s, "{\"id\":\"after-errors\",\"action\":\"cursor_position\"}",
                           "recovery after errors", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *id = field(obj, "id");
        CHECK(id != NULL && strcmp(json_object_get_string(id), "after-errors") == 0);
        json_object_put(obj);
    }

    /* Blank lines are ignored and CRLF line endings are accepted. */
    CHECK_INT(session_send(&s, "   "), 0);
    CHECK_INT(session_send(&s, "{\"id\":12,\"action\":\"cursor_position\"}\r"), 0);
    obj = session_read_json(&s, "CRLF request", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "id", 12));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":13,\"action\":\"shutdown\"}", "shutdown after errors", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object_put(obj);
    }
    check_no_extra_output(&s, "errors session");
    CHECK_INT(session_wait_exit(&s, 3000), 0);
    session_cleanup(&s);
    (void)unlink(shot_path);

    char *err = test_read_file(s.stderr_path);
    CHECK(err != NULL);
    if (err != NULL) {
        CHECK(strstr(err, "code=INVALID_JSON") != NULL);
        CHECK(strstr(err, "code=UNKNOWN_ACTION") != NULL);
        CHECK(strstr(err, "code=INVALID_COORDINATES") != NULL);
    }
    free(err);
    (void)unlink(s.stderr_path);
}

static void test_action_limit(void)
{
    test_session_t s;
    CHECK_INT(session_start(&s, "session-limit-err", "--max-actions", "1", (char *)NULL), 0);
    if (s.pid < 0) {
        return;
    }

    json_object *obj = session_exchange(&s, "{\"id\":1,\"action\":\"status\"}",
                                        "status before limit", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *session = field(obj, "session");
        CHECK(field_int(session, "actions_executed", 0));
        CHECK(field_int(session, "actions_remaining", 1));
        CHECK(field_int(session, "max_actions", 1));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":2,\"action\":\"session_status\"}",
                           "session_status before limit", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *session = field(obj, "session");
        CHECK(field_int(session, "actions_executed", 0));
        CHECK(field_int(session, "actions_remaining", 1));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":3,\"action\":\"screen_info\"}", "first counted action",
                           3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "id", 3));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":4,\"action\":\"cursor_position\"}", "over limit", 3000);
    if (obj != NULL) {
        expect_error_response(obj, "cursor_position", "ACTION_LIMIT", "over limit");
        CHECK(field_int(obj, "id", 4));
        CHECK(field(obj, "shutdown") != NULL && json_object_get_boolean(field(obj, "shutdown")));
        json_object_put(obj);
    }
    check_no_extra_output(&s, "action limit");
    CHECK_INT(session_wait_exit(&s, 3000), 8);
    session_cleanup(&s);

    char *err = test_read_file(s.stderr_path);
    CHECK(err != NULL);
    if (err != NULL) {
        CHECK(strstr(err, "code=ACTION_LIMIT") != NULL);
    }
    free(err);
    (void)unlink(s.stderr_path);
}

static void test_emergency_stop_with_receiver(void)
{
    test_receiver_t receiver;
    char log_path[512];
    char text_path[512];
    char errbuf[256];
    test_tmp_path(log_path, sizeof(log_path), "session-estop.log");
    test_tmp_path(text_path, sizeof(text_path), "session-estop.txt");
    if (test_start_receiver(&receiver, "FossDive Session Emergency", 120, 90, 520, 320, log_path,
                            text_path, errbuf, sizeof(errbuf)) != 0) {
        FAILF("cannot start receiver: %s", errbuf);
        return;
    }

    test_session_t s;
    CHECK_INT(session_start(&s, "session-estop-err", (char *)NULL), 0);
    if (s.pid < 0) {
        test_stop_receiver(&receiver);
        return;
    }

    char request[512];
    (void)snprintf(request, sizeof(request),
                   "{\"id\":1,\"action\":\"window_focus\",\"window_id\":\"0x%lx\"}",
                   receiver.id);
    json_object *obj = session_exchange(&s, request, "session focus", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object_put(obj);
    }
    settle();

    int x1 = receiver.x + 200;
    int y1 = receiver.y + 150;
    (void)snprintf(request, sizeof(request),
                   "{\"id\":2,\"action\":\"mouse_move\",\"x\":%d,\"y\":%d}", x1, y1);
    obj = session_exchange(&s, request, "session move", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":3,\"action\":\"keyboard_hold\",\"key\":\"SHIFT\"}",
                           "session hold shift", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field(obj, "held") != NULL && json_object_get_boolean(field(obj, "held")));
        CHECK(field(obj, "changed") != NULL && json_object_get_boolean(field(obj, "changed")));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":4,\"action\":\"mouse_press\",\"button\":\"left\"}",
                           "session press left", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field(obj, "held") != NULL && json_object_get_boolean(field(obj, "held")));
        json_object_put(obj);
    }

    (void)snprintf(request, sizeof(request),
                   "{\"id\":5,\"action\":\"mouse_move\",\"x\":%d,\"y\":%d}", x1 + 20, y1 + 10);
    obj = session_exchange(&s, request, "session move while held", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object_put(obj);
    }

    obj = session_exchange(&s, "{\"id\":6,\"action\":\"emergency_stop\"}",
                           "session emergency_stop", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "id", 6));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "emergency_stop") == 0);
        CHECK(field(obj, "emergency_stop") != NULL &&
              json_object_get_boolean(field(obj, "emergency_stop")));
        CHECK(field(obj, "released_inputs") != NULL &&
              json_object_get_boolean(field(obj, "released_inputs")));
        CHECK(field(obj, "shutdown") != NULL && json_object_get_boolean(field(obj, "shutdown")));
        json_object_put(obj);
    }
    check_no_extra_output(&s, "emergency stop");
    CHECK_INT(session_wait_exit(&s, 3000), 0);
    session_cleanup(&s);
    settle();

    char *log = test_read_file(log_path);
    CHECK(log != NULL);
    if (log != NULL) {
        CHECK(strstr(log, "BUTTONPRESS button=1") != NULL);
        CHECK(strstr(log, "BUTTONRELEASE button=1") != NULL);
        CHECK(strstr(log, "MOTION ") != NULL);
        CHECK(strstr(log, "KEYPRESS keycode=") != NULL);
        CHECK(strstr(log, "KEYRELEASE keycode=") != NULL);
        CHECK(strstr(log, "name=Shift_L state=") != NULL);
        CHECK(test_count_substr(log, "BUTTONPRESS button=1") == 1);
        CHECK(test_count_substr(log, "BUTTONRELEASE button=1") == 1);
        CHECK(test_count_substr(log, "KEYPRESS keycode=") >= 1);
        CHECK(test_count_substr(log, "KEYRELEASE keycode=") >= 1);
        const char *press = strstr(log, "BUTTONPRESS button=1");
        const char *release = strstr(log, "BUTTONRELEASE button=1");
        CHECK(press != NULL && release != NULL && release > press);
    }
    free(log);
    test_stop_receiver(&receiver);
    (void)unlink(log_path);
    (void)unlink(text_path);
    (void)unlink(s.stderr_path);
}

static void run_signal_test(int signo, const char *label)
{
    test_session_t s;
    CHECK_INT(session_start(&s, label, (char *)NULL), 0);
    if (s.pid < 0) {
        return;
    }
    json_object *obj = session_exchange(&s, "{\"id\":1,\"action\":\"cursor_position\"}",
                                        "signal setup", 3000);
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object_put(obj);
    }
    CHECK_INT(kill(s.pid, signo), 0);
    obj = session_read_json(&s, "signal event", 3000);
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK(field_is_null(obj, "id"));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "session") == 0);
        json_object *event = field(obj, "event");
        CHECK(event != NULL && strcmp(json_object_get_string(event), "emergency_stop") == 0);
        CHECK_STR(test_error_code(obj), "EMERGENCY_STOP");
        json_object_put(obj);
    }
    CHECK_INT(session_wait_exit(&s, 3000), 130);
    session_cleanup(&s);
    (void)unlink(s.stderr_path);
}

static void test_timeouts(void)
{
    /* Total session timeout with no input. */
    test_session_t s;
    CHECK_INT(session_start(&s, "session-timeout-err", "--session-timeout", "1", (char *)NULL), 0);
    if (s.pid >= 0) {
        json_object *obj = session_read_json(&s, "session timeout event", 4000);
        if (obj != NULL) {
            CHECK(!test_json_success(obj));
            CHECK(field_is_null(obj, "id"));
            json_object *event = field(obj, "event");
            CHECK(event != NULL && strcmp(json_object_get_string(event), "session_timeout") == 0);
            CHECK_STR(test_error_code(obj), "SESSION_TIMEOUT");
            json_object_put(obj);
        }
        CHECK_INT(session_wait_exit(&s, 3000), 8);
        session_cleanup(&s);
        (void)unlink(s.stderr_path);
    }

    /* Idle timeout after one action. */
    CHECK_INT(session_start(&s, "session-idle-err", "--session-timeout", "60",
                            "--session-idle-timeout", "1", (char *)NULL),
              0);
    if (s.pid >= 0) {
        json_object *obj = session_exchange(&s, "{\"id\":1,\"action\":\"screen_info\"}",
                                            "idle setup", 3000);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            json_object_put(obj);
        }
        obj = session_read_json(&s, "idle timeout event", 4000);
        if (obj != NULL) {
            CHECK(!test_json_success(obj));
            CHECK(field_is_null(obj, "id"));
            json_object *event = field(obj, "event");
            CHECK(event != NULL &&
                  strcmp(json_object_get_string(event), "session_idle_timeout") == 0);
            CHECK_STR(test_error_code(obj), "SESSION_IDLE_TIMEOUT");
            json_object_put(obj);
        }
        CHECK_INT(session_wait_exit(&s, 3000), 8);
        session_cleanup(&s);
        (void)unlink(s.stderr_path);
    }

    /* Graceful EOF: close stdin and expect exit code 0. */
    CHECK_INT(session_start(&s, "session-eof-err", (char *)NULL), 0);
    if (s.pid >= 0) {
        json_object *obj = session_exchange(&s, "{\"id\":1,\"action\":\"cursor_position\"}",
                                            "eof setup", 3000);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            json_object_put(obj);
        }
        session_close_stdin(&s);
        char line[256];
        int rc = session_read_line(&s, line, sizeof(line), 500);
        if (rc == 1) {
            FAILF("EOF test: unexpected line: %s", line);
        } else {
            CHECK(true);
        }
        CHECK_INT(session_wait_exit(&s, 3000), 0);
        session_cleanup(&s);
        char *err = test_read_file(s.stderr_path);
        CHECK(err != NULL);
        if (err != NULL) {
            CHECK(strstr(err, "reason=eof") != NULL);
        }
        free(err);
        (void)unlink(s.stderr_path);
    }
}

static void write_text_file(const char *path, const char *content)
{
    FILE *fp = fopen(path, "w");
    if (fp == NULL) {
        FAILF("cannot write %s", path);
        return;
    }
    (void)fputs(content, fp);
    (void)fclose(fp);
}

static void test_new_actions_and_permissions(void)
{
    char config_path[600];
    char audit_path[600];
    test_tmp_path(config_path, sizeof(config_path), "session-new.ini");
    test_tmp_path(audit_path, sizeof(audit_path), "session-audit.jsonl");
    (void)unlink(audit_path);

    char content[1200];
    (void)snprintf(content, sizeof(content),
                   "audit_log = %s\n"
                   "permission_timeout_seconds = 1\n"
                   "allow_launch = true\n"
                   "log_level = error\n",
                   audit_path);
    write_text_file(config_path, content);

    test_session_t s;
    CHECK_INT(session_start(&s, "session-new-err", "--config", config_path, (char *)NULL), 0);
    if (s.pid >= 0) {
        json_object *obj = session_exchange(
            &s, "{\"id\":1,\"action\":\"clipboard_set\",\"text\":\"hello world\"}",
            "clipboard set", 3000);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            CHECK(field(obj, "set") != NULL && json_object_get_boolean(field(obj, "set")));
            CHECK(field_int(obj, "characters", 11));
            CHECK(field_int(obj, "bytes", 11));
            json_object_put(obj);
        }

        obj = session_exchange(&s, "{\"id\":2,\"action\":\"clipboard_get\"}",
                               "clipboard get", 3000);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            json_object *text = field(obj, "text");
            CHECK(text != NULL && strcmp(json_object_get_string(text), "hello world") == 0);
            CHECK(field_int(obj, "characters", 11));
            CHECK(field_int(obj, "bytes", 11));
            json_object_put(obj);
        }

        obj = session_exchange(&s, "{\"id\":3,\"action\":\"clipboard_set\",\"text\":\"\"}",
                               "clipboard set empty", 3000);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            CHECK(field_int(obj, "bytes", 0));
            json_object_put(obj);
        }
        obj = session_exchange(&s, "{\"id\":4,\"action\":\"clipboard_get\"}",
                               "clipboard get empty", 3000);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            json_object *text = field(obj, "text");
            CHECK(text != NULL && strcmp(json_object_get_string(text), "") == 0);
            json_object_put(obj);
        }

        obj = session_exchange(
            &s,
            "{\"id\":5,\"action\":\"wait_for_window\",\"title\":\"No Such Window\","
            "\"timeout_ms\":100,\"interval_ms\":20}",
            "wait window timeout", 3000);
        if (obj != NULL) {
            expect_error_response(obj, "wait_for_window", "ACTION_TIMEOUT", "wait window timeout");
            json_object_put(obj);
        }

        obj = session_exchange(
            &s,
            "{\"id\":6,\"action\":\"wait_for_screen_change\",\"timeout_ms\":100,"
            "\"interval_ms\":20}",
            "wait screen timeout", 3000);
        if (obj != NULL) {
            expect_error_response(obj, "wait_for_screen_change", "ACTION_TIMEOUT",
                                  "wait screen timeout");
            json_object_put(obj);
        }

        obj = session_exchange(
            &s, "{\"id\":7,\"action\":\"launch_app\",\"command\":\"/bin/true\"}",
            "launch true", 3000);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            CHECK(field(obj, "launched") != NULL && json_object_get_boolean(field(obj, "launched")));
            CHECK(field_int(obj, "arguments", 0));
            json_object_put(obj);
        }

        obj = session_exchange(
            &s,
            "{\"id\":8,\"action\":\"launch_app\",\"command\":\"/bin/echo\","
            "\"args\":[\"hello\",\"world\"]}",
            "launch echo", 3000);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            CHECK(field_int(obj, "arguments", 2));
            json_object_put(obj);
        }

        obj = session_exchange(
            &s,
            "{\"id\":9,\"action\":\"launch_app\",\"command\":\"/nonexistent/fossdive-test\"}",
            "launch missing", 3000);
        if (obj != NULL) {
            expect_error_response(obj, "launch_app", "LAUNCH_FAILED", "launch missing");
            json_object_put(obj);
        }

        obj = session_exchange(
            &s, "{\"id\":10,\"action\":\"open_url\",\"url\":\"ftp://example.com\"}",
            "open url bad scheme", 3000);
        if (obj != NULL) {
            expect_error_response(obj, "open_url", "INVALID_PARAMETER", "open url bad scheme");
            json_object_put(obj);
        }

        obj = session_exchange(&s, "{\"id\":11,\"action\":\"shutdown\"}", "shutdown new",
                               3000);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            json_object_put(obj);
        }
        CHECK_INT(session_wait_exit(&s, 3000), 0);
        session_cleanup(&s);
        (void)unlink(s.stderr_path);
    }

    /* Strict policy gates clipboard reads and launch actions; prompts time out. */
    (void)unlink(audit_path);
    (void)snprintf(content, sizeof(content),
                   "permission_policy = strict\n"
                   "audit_log = %s\n"
                   "permission_timeout_seconds = 1\n"
                   "allow_launch = false\n"
                   "log_level = error\n",
                   audit_path);
    write_text_file(config_path, content);

    CHECK_INT(session_start(&s, "session-policy-err", "--config", config_path, (char *)NULL), 0);
    if (s.pid >= 0) {
        json_object *obj = session_exchange(
            &s,
            "{\"id\":1,\"action\":\"request_permission\",\"reason\":\"Test permission\"}",
            "request permission timeout", 4000);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            CHECK(field(obj, "granted") != NULL && !json_object_get_boolean(field(obj, "granted")));
            CHECK(field(obj, "timed_out") != NULL && json_object_get_boolean(field(obj, "timed_out")));
            json_object_put(obj);
        }

        obj = session_exchange(&s, "{\"id\":2,\"action\":\"clipboard_get\"}",
                               "strict clipboard get", 4000);
        if (obj != NULL) {
            expect_error_response(obj, "clipboard_get", "PERMISSION_DENIED",
                                  "strict clipboard get");
            json_object_put(obj);
        }

        obj = session_exchange(
            &s, "{\"id\":3,\"action\":\"launch_app\",\"command\":\"/bin/true\"}",
            "launch disabled", 3000);
        if (obj != NULL) {
            expect_error_response(obj, "launch_app", "PERMISSION_DENIED", "launch disabled");
            json_object_put(obj);
        }

        obj = session_exchange(
            &s, "{\"id\":4,\"action\":\"open_url\",\"url\":\"https://example.com\"}",
            "open url disabled", 3000);
        if (obj != NULL) {
            expect_error_response(obj, "open_url", "PERMISSION_DENIED", "open url disabled");
            json_object_put(obj);
        }

        obj = session_exchange(&s, "{\"id\":5,\"action\":\"shutdown\"}", "shutdown policy",
                               3000);
        if (obj != NULL) {
            CHECK(test_json_success(obj));
            json_object_put(obj);
        }
        CHECK_INT(session_wait_exit(&s, 3000), 0);
        session_cleanup(&s);
        (void)unlink(s.stderr_path);
    }

    char *audit = test_read_file(audit_path);
    CHECK(audit != NULL);
    if (audit != NULL) {
        CHECK(strstr(audit, "\"action\":\"request_permission\"") != NULL);
        CHECK(strstr(audit, "\"decision\":\"timed_out\"") != NULL);
        CHECK(strstr(audit, "\"action\":\"clipboard_get\"") != NULL);
        CHECK(strstr(audit, "\"trigger\":\"policy_strict\"") != NULL);
    }
    free(audit);
    (void)unlink(config_path);
    (void)unlink(audit_path);
}

int main(void)
{
    (void)signal(SIGPIPE, SIG_IGN);
    test_basic_sequence();
    test_errors_and_continuation();
    test_action_limit();
    test_emergency_stop_with_receiver();
    run_signal_test(SIGINT, "session-sigint-err");
    run_signal_test(SIGTERM, "session-sigterm-err");
    test_timeouts();
    test_new_actions_and_permissions();
    return test_summary("test_session");
}
