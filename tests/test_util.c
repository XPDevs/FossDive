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

int test_checks = 0;
int test_failures = 0;

void test_check(bool ok, const char *expr, const char *file, int line)
{
    test_checks++;
    if (!ok) {
        test_failures++;
        (void)fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expr);
    }
}

void test_check_int(long long actual, long long expected, const char *expr, const char *file,
                    int line)
{
    test_checks++;
    if (actual != expected) {
        test_failures++;
        (void)fprintf(stderr, "FAIL %s:%d: %s == %lld, expected %lld\n", file, line, expr, actual,
                      expected);
    }
}

void test_check_str(const char *actual, const char *expected, const char *expr, const char *file,
                    int line)
{
    test_checks++;
    bool same = actual != NULL && expected != NULL && strcmp(actual, expected) == 0;
    if (!same) {
        test_failures++;
        (void)fprintf(stderr, "FAIL %s:%d: %s == \"%s\", expected \"%s\"\n", file, line, expr,
                      actual != NULL ? actual : "(null)", expected != NULL ? expected : "(null)");
    }
}

void test_failf(const char *file, int line, const char *fmt, ...)
{
    test_checks++;
    test_failures++;
    (void)fprintf(stderr, "FAIL %s:%d: ", file, line);
    va_list ap;
    va_start(ap, fmt);
    (void)vfprintf(stderr, fmt, ap);
    va_end(ap);
    (void)fputc('\n', stderr);
}

int test_summary(const char *suite)
{
    if (test_failures == 0) {
        (void)printf("PASS %s (%d checks)\n", suite, test_checks);
        return 0;
    }
    (void)printf("FAIL %s (%d of %d checks failed)\n", suite, test_failures, test_checks);
    return 1;
}

const char *test_bin(void)
{
    const char *path = getenv("FOSSDIVE_BIN");
    if (path == NULL || path[0] == '\0') {
        (void)fprintf(stderr, "FOSSDIVE_BIN is not set\n");
        exit(2);
    }
    return path;
}

const char *test_receiver_bin(void)
{
    const char *path = getenv("FOSSDIVE_RECEIVER");
    if (path == NULL || path[0] == '\0') {
        (void)fprintf(stderr, "FOSSDIVE_RECEIVER is not set\n");
        exit(2);
    }
    return path;
}

void test_tmp_path(char *buf, size_t size, const char *name)
{
    const char *dir = getenv("FOSSDIVE_TEST_TMP");
    if (dir == NULL || dir[0] == '\0') {
        dir = "/tmp";
    }
    long pid = (long)getpid();
    const char *slash = strrchr(name, '/');
    const char *dot = strrchr(name, '.');
    /* Keep the file extension at the end so extension-based checks work. */
    if (dot != NULL && dot != name && (slash == NULL || dot > slash + 1)) {
        (void)snprintf(buf, size, "%s/%.*s-%ld%s", dir, (int)(dot - name), name, pid, dot);
    } else {
        (void)snprintf(buf, size, "%s/%s-%ld", dir, name, pid);
    }
}

static char *read_stream(FILE *fp)
{
    if (fseek(fp, 0, SEEK_END) != 0) {
        return NULL;
    }
    long size = ftell(fp);
    if (size < 0) {
        return NULL;
    }
    rewind(fp);
    char *data = malloc((size_t)size + 1);
    if (data == NULL) {
        return NULL;
    }
    size_t got = fread(data, 1, (size_t)size, fp);
    data[got] = '\0';
    return data;
}

static test_result_t run_capture(const char *input, char *const argv[])
{
    test_result_t result;
    memset(&result, 0, sizeof(result));
    result.exit_code = -1;

    FILE *in = tmpfile();
    FILE *out = tmpfile();
    FILE *err = tmpfile();
    if (in == NULL || out == NULL || err == NULL) {
        if (in != NULL) {
            (void)fclose(in);
        }
        if (out != NULL) {
            (void)fclose(out);
        }
        if (err != NULL) {
            (void)fclose(err);
        }
        return result;
    }
    if (input != NULL) {
        (void)fwrite(input, 1, strlen(input), in);
    }
    (void)fflush(in);
    (void)fflush(out);
    (void)fflush(err);
    (void)fseek(in, 0, SEEK_SET);

    pid_t pid = fork();
    if (pid < 0) {
        (void)fclose(in);
        (void)fclose(out);
        (void)fclose(err);
        return result;
    }
    if (pid == 0) {
        if (dup2(fileno(in), STDIN_FILENO) < 0 || dup2(fileno(out), STDOUT_FILENO) < 0 ||
            dup2(fileno(err), STDERR_FILENO) < 0) {
            _exit(127);
        }
        (void)fclose(in);
        (void)fclose(out);
        (void)fclose(err);
        execv(argv[0], argv);
        _exit(127);
    }

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            status = 0;
            break;
        }
    }
    result.out = read_stream(out);
    result.err = read_stream(err);
    (void)fclose(in);
    (void)fclose(out);
    (void)fclose(err);
    if (result.out == NULL) {
        result.out = strdup("");
    }
    if (result.err == NULL) {
        result.err = strdup("");
    }
    if (WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
        result.term_signal = 0;
    } else if (WIFSIGNALED(status)) {
        result.term_signal = WTERMSIG(status);
        result.exit_code = 128 + result.term_signal;
    }
    return result;
}

test_result_t test_fossdive(const char *input, ...)
{
    const char *args[64];
    size_t count = 0;
    args[count++] = test_bin();
    va_list ap;
    va_start(ap, input);
    for (;;) {
        const char *arg = va_arg(ap, const char *);
        if (arg == NULL) {
            break;
        }
        if (count + 1 >= sizeof(args) / sizeof(args[0])) {
            break;
        }
        args[count++] = arg;
    }
    va_end(ap);
    args[count] = NULL;

    char *mutable_args[64];
    for (size_t i = 0; i < count; i++) {
        mutable_args[i] = (char *)args[i];
    }
    mutable_args[count] = NULL;
    return run_capture(input, mutable_args);
}

void test_result_free(test_result_t *result)
{
    if (result == NULL) {
        return;
    }
    free(result->out);
    free(result->err);
    result->out = NULL;
    result->err = NULL;
}

json_object *test_parse_json(const test_result_t *result, const char *context)
{
    if (result == NULL || result->out == NULL) {
        FAILF("%s: no stdout to parse", context);
        return NULL;
    }
    size_t length = strlen(result->out);
    struct json_tokener *tokener = json_tokener_new_ex(32);
    if (tokener == NULL) {
        FAILF("%s: cannot allocate JSON tokener", context);
        return NULL;
    }
    enum json_tokener_error jerr = json_tokener_success;
    json_object *obj = json_tokener_parse_ex(tokener, result->out, (int)length + 1);
    jerr = json_tokener_get_error(tokener);
    size_t consumed = json_tokener_get_parse_end(tokener);
    bool trailing_ok = true;
    for (size_t i = consumed; i < length; i++) {
        char c = result->out[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            trailing_ok = false;
            break;
        }
    }
    json_tokener_free(tokener);
    if (jerr != json_tokener_success || obj == NULL || !trailing_ok) {
        FAILF("%s: invalid JSON (%s): %s", context, json_tokener_error_desc(jerr),
              result->out != NULL ? result->out : "(null)");
        if (obj != NULL) {
            json_object_put(obj);
        }
        return NULL;
    }
    if (!json_object_is_type(obj, json_type_object)) {
        FAILF("%s: JSON response is not an object", context);
        json_object_put(obj);
        return NULL;
    }
    return obj;
}

static json_object *get_field(json_object *obj, const char *key)
{
    json_object *value = NULL;
    if (obj == NULL || !json_object_is_type(obj, json_type_object)) {
        return NULL;
    }
    if (!json_object_object_get_ex(obj, key, &value)) {
        return NULL;
    }
    return value;
}

const char *test_error_code(json_object *obj)
{
    json_object *error = get_field(obj, "error");
    if (error == NULL || !json_object_is_type(error, json_type_object)) {
        return NULL;
    }
    json_object *code = get_field(error, "code");
    if (code == NULL || !json_object_is_type(code, json_type_string)) {
        return NULL;
    }
    return json_object_get_string(code);
}

bool test_json_success(json_object *obj)
{
    json_object *value = get_field(obj, "success");
    return value != NULL && json_object_is_type(value, json_type_boolean) &&
           json_object_get_boolean(value);
}

int test_start_receiver(test_receiver_t *receiver, const char *title, int x, int y, int width,
                        int height, const char *log_path, const char *text_path, char *errbuf,
                        size_t errbuf_size)
{
    memset(receiver, 0, sizeof(*receiver));
    receiver->pid = -1;
    if (errbuf != NULL && errbuf_size > 0) {
        errbuf[0] = '\0';
    }

    int pipefd[2];
    if (pipe(pipefd) != 0) {
        if (errbuf != NULL && errbuf_size > 0) {
            (void)snprintf(errbuf, errbuf_size, "pipe failed: %s", strerror(errno));
        }
        return -1;
    }
    char xs[32];
    char ys[32];
    char ws[32];
    char hs[32];
    (void)snprintf(xs, sizeof(xs), "%d", x);
    (void)snprintf(ys, sizeof(ys), "%d", y);
    (void)snprintf(ws, sizeof(ws), "%d", width);
    (void)snprintf(hs, sizeof(hs), "%d", height);

    pid_t pid = fork();
    if (pid < 0) {
        (void)close(pipefd[0]);
        (void)close(pipefd[1]);
        if (errbuf != NULL && errbuf_size > 0) {
            (void)snprintf(errbuf, errbuf_size, "fork failed: %s", strerror(errno));
        }
        return -1;
    }
    if (pid == 0) {
        (void)close(pipefd[0]);
        if (dup2(pipefd[1], STDOUT_FILENO) < 0) {
            _exit(127);
        }
        (void)close(pipefd[1]);
        execl(test_receiver_bin(), test_receiver_bin(), "--title", title, "--x", xs, "--y", ys,
              "--width", ws, "--height", hs, "--log", log_path, "--text-out", text_path,
              (char *)NULL);
        _exit(127);
    }
    (void)close(pipefd[1]);

    char line[512];
    size_t used = 0;
    long long start = 0;
    {
        struct timespec ts;
        (void)clock_gettime(CLOCK_MONOTONIC, &ts);
        start = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    }
    bool got_line = false;
    while (!got_line) {
        struct timespec ts;
        (void)clock_gettime(CLOCK_MONOTONIC, &ts);
        long long now = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
        long long remaining = 5000 - (now - start);
        if (remaining <= 0) {
            break;
        }
        struct pollfd pfd;
        pfd.fd = pipefd[0];
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, (int)remaining);
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (pr == 0) {
            break;
        }
        if ((pfd.revents & (POLLIN | POLLHUP)) == 0) {
            continue;
        }
        char chunk[256];
        ssize_t n = read(pipefd[0], chunk, sizeof(chunk));
        if (n <= 0) {
            break;
        }
        for (ssize_t i = 0; i < n; i++) {
            if (used + 1 < sizeof(line)) {
                line[used++] = chunk[i];
            }
            if (chunk[i] == '\n') {
                got_line = true;
                break;
            }
        }
    }
    (void)close(pipefd[0]);
    line[used] = '\0';
    if (!got_line) {
        if (errbuf != NULL && errbuf_size > 0) {
            (void)snprintf(errbuf, errbuf_size, "receiver did not report READY");
        }
        (void)kill(pid, SIGTERM);
        (void)waitpid(pid, NULL, 0);
        return -1;
    }
    if (sscanf(line, "READY id=0x%lx x=%d y=%d width=%d height=%d", &receiver->id,
               &receiver->x, &receiver->y, &receiver->width, &receiver->height) != 5) {
        if (errbuf != NULL && errbuf_size > 0) {
            (void)snprintf(errbuf, errbuf_size, "bad READY line: %s", line);
        }
        (void)kill(pid, SIGTERM);
        (void)waitpid(pid, NULL, 0);
        return -1;
    }
    receiver->pid = pid;
    return 0;
}

int test_wait_receiver(test_receiver_t *receiver, int timeout_ms)
{
    if (receiver == NULL || receiver->pid <= 0) {
        return -1;
    }
    long long start = 0;
    {
        struct timespec ts;
        (void)clock_gettime(CLOCK_MONOTONIC, &ts);
        start = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    }
    for (;;) {
        int status = 0;
        pid_t r = waitpid(receiver->pid, &status, WNOHANG);
        if (r == receiver->pid) {
            receiver->pid = -1;
            if (WIFEXITED(status)) {
                return WEXITSTATUS(status);
            }
            if (WIFSIGNALED(status)) {
                return 128 + WTERMSIG(status);
            }
            return -1;
        }
        if (r < 0 && errno != EINTR) {
            receiver->pid = -1;
            return -1;
        }
        struct timespec ts;
        (void)clock_gettime(CLOCK_MONOTONIC, &ts);
        long long now = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
        if (now - start >= timeout_ms) {
            return -1;
        }
        (void)usleep(10000);
    }
}

void test_stop_receiver(test_receiver_t *receiver)
{
    if (receiver == NULL || receiver->pid <= 0) {
        return;
    }
    (void)kill(receiver->pid, SIGTERM);
    int status = 0;
    while (waitpid(receiver->pid, &status, 0) < 0) {
        if (errno != EINTR) {
            break;
        }
    }
    receiver->pid = -1;
}

char *test_read_file(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return NULL;
    }
    char *data = read_stream(fp);
    (void)fclose(fp);
    return data;
}

int test_count_substr(const char *haystack, const char *needle)
{
    if (haystack == NULL || needle == NULL || needle[0] == '\0') {
        return 0;
    }
    int count = 0;
    size_t needle_len = strlen(needle);
    const char *cursor = haystack;
    for (;;) {
        const char *found = strstr(cursor, needle);
        if (found == NULL) {
            break;
        }
        count++;
        cursor = found + needle_len;
    }
    return count;
}
