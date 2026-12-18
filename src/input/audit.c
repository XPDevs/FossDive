/*
 * FossDive -- JSONL permission audit log.
 *
 * Every record is one self-contained JSON object on its own line with a UTC
 * timestamp. The log is opt-in through the audit_log configuration key. A
 * failure to write the audit log is reported as a warning and never blocks an
 * action or exposes typed text (callers pass already redacted detail strings).
 */
#include "internal.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void add_optional_string(json_object *obj, const char *key, const char *value)
{
    if (value != NULL && value[0] != '\0') {
        json_object_object_add(obj, key, sd_json_string(value));
    }
}

void sd_audit_record(sd_context_t *ctx, const char *event, const char *action,
                     const char *detail, const char *decision, const char *trigger,
                     const char *approval, const char *window, long elapsed_ms)
{
    if (ctx == NULL || ctx->config.audit_log[0] == '\0') {
        return;
    }

    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
        ts.tv_sec = time(NULL);
        ts.tv_nsec = 0;
    }
    struct tm utc;
    if (gmtime_r(&ts.tv_sec, &utc) == NULL) {
        memset(&utc, 0, sizeof(utc));
        utc.tm_year = 70;
        utc.tm_mon = 0;
        utc.tm_mday = 1;
    }
    char time_text[40];
    size_t used = strftime(time_text, sizeof(time_text), "%Y-%m-%dT%H:%M:%S", &utc);
    (void)snprintf(time_text + used, sizeof(time_text) - used, ".%03ldZ", ts.tv_nsec / 1000000L);
    long long timestamp_ms = (long long)ts.tv_sec * 1000LL + (long long)(ts.tv_nsec / 1000000L);

    json_object *record = json_object_new_object();
    if (record == NULL) {
        return;
    }
    json_object_object_add(record, "time", sd_json_string(time_text));
    json_object_object_add(record, "timestamp_ms", json_object_new_int64(timestamp_ms));
    json_object_object_add(record, "event",
                           sd_json_string(event != NULL ? event : "permission"));
    json_object_object_add(record, "action", sd_json_string(action != NULL ? action : ""));
    add_optional_string(record, "detail", detail);
    json_object_object_add(record, "decision",
                           sd_json_string(decision != NULL ? decision : "unknown"));
    add_optional_string(record, "trigger", trigger);
    add_optional_string(record, "approval", approval);
    add_optional_string(record, "window", window);
    json_object_object_add(record, "elapsed_ms", json_object_new_int64(elapsed_ms));
    json_object_object_add(record, "pid", json_object_new_int64((long long)getpid()));

    const char *line = json_object_to_json_string_ext(
        record, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
    if (line == NULL) {
        json_object_put(record);
        return;
    }

    int fd = open(ctx->config.audit_log, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0) {
        SD_LOGW("Cannot open audit log '%s' for writing.", ctx->config.audit_log);
        json_object_put(record);
        return;
    }
    (void)sd_write_all(fd, line, strlen(line));
    (void)sd_write_all(fd, "\n", 1);
    (void)close(fd);
    json_object_put(record);
}
