/* Shared helpers for the FossDive test programs. */
#ifndef SD_TEST_UTIL_H
#define SD_TEST_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#include <json-c/json.h>

typedef struct test_result {
    int exit_code;  /* exit status, or 128 + signal when terminated by a signal */
    int term_signal;
    char *out;
    char *err;
} test_result_t;

typedef struct test_receiver {
    pid_t pid;
    unsigned long id;
    int x;
    int y;
    int width;
    int height;
} test_receiver_t;

extern int test_checks;
extern int test_failures;

void test_check(bool ok, const char *expr, const char *file, int line);
void test_check_int(long long actual, long long expected, const char *expr, const char *file,
                    int line);
void test_check_str(const char *actual, const char *expected, const char *expr, const char *file,
                    int line);
void test_failf(const char *file, int line, const char *fmt, ...);
int test_summary(const char *suite);

#define CHECK(cond) test_check((cond), #cond, __FILE__, __LINE__)
#define CHECK_INT(actual, expected)                                                                \
    test_check_int((long long)(actual), (long long)(expected), #actual, __FILE__, __LINE__)
#define CHECK_STR(actual, expected)                                                                \
    test_check_str((actual), (expected), #actual, __FILE__, __LINE__)
#define FAILF(...) test_failf(__FILE__, __LINE__, __VA_ARGS__)

const char *test_bin(void);
const char *test_receiver_bin(void);
test_result_t test_fossdive(const char *input, ...);
void test_result_free(test_result_t *result);

json_object *test_parse_json(const test_result_t *result, const char *context);
const char *test_error_code(json_object *obj);
bool test_json_success(json_object *obj);

void test_tmp_path(char *buf, size_t size, const char *name);

int test_start_receiver(test_receiver_t *receiver, const char *title, int x, int y, int width,
                        int height, const char *log_path, const char *text_path, char *errbuf,
                        size_t errbuf_size);
int test_wait_receiver(test_receiver_t *receiver, int timeout_ms);
void test_stop_receiver(test_receiver_t *receiver);

char *test_read_file(const char *path);
int test_count_substr(const char *haystack, const char *needle);

#endif /* SD_TEST_UTIL_H */
