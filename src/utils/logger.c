#include "fossdive/logger.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "internal.h"

static sd_log_level_t g_level = SD_LOG_LVL_INFO;
static FILE *g_stream = NULL;
static bool g_owned_stream = false;

int sd_log_level_from_string(const char *name, sd_log_level_t *out)
{
    if (name == NULL || out == NULL) {
        return SD_ERR;
    }
    if (sd_strcasecmp_ascii(name, "debug") == 0) {
        *out = SD_LOG_LVL_DEBUG;
    } else if (sd_strcasecmp_ascii(name, "info") == 0) {
        *out = SD_LOG_LVL_INFO;
    } else if (sd_strcasecmp_ascii(name, "warn") == 0 || sd_strcasecmp_ascii(name, "warning") == 0) {
        *out = SD_LOG_LVL_WARN;
    } else if (sd_strcasecmp_ascii(name, "error") == 0) {
        *out = SD_LOG_LVL_ERROR;
    } else if (sd_strcasecmp_ascii(name, "off") == 0) {
        *out = SD_LOG_LVL_OFF;
    } else {
        return SD_ERR;
    }
    return SD_OK;
}

const char *sd_log_level_to_string(sd_log_level_t level)
{
    switch (level) {
    case SD_LOG_LVL_DEBUG:
        return "debug";
    case SD_LOG_LVL_INFO:
        return "info";
    case SD_LOG_LVL_WARN:
        return "warn";
    case SD_LOG_LVL_ERROR:
        return "error";
    case SD_LOG_LVL_OFF:
    default:
        return "off";
    }
}

int sd_log_init(const char *level_name, const char *file, sd_error_t *err)
{
    sd_log_level_t level = SD_LOG_LVL_INFO;
    if (level_name != NULL && level_name[0] != '\0') {
        if (sd_log_level_from_string(level_name, &level) != SD_OK) {
            sd_error_set(err, SD_ECODE_CONFIG_ERROR,
                         "Invalid log level '%s'. Use debug, info, warn, error or off.", level_name);
            return SD_ERR;
        }
    }

    sd_log_close();
    if (!g_owned_stream) {
        g_stream = NULL;
    }

    if (file != NULL && file[0] != '\0') {
        FILE *fp = fopen(file, "a");
        if (fp == NULL) {
            sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot open log file '%s': %s", file,
                         strerror(errno));
            return SD_ERR;
        }
        g_stream = fp;
        g_owned_stream = true;
    } else {
        g_stream = stderr;
        g_owned_stream = false;
    }
    g_level = level;
    return SD_OK;
}

void sd_log_close(void)
{
    if (g_owned_stream && g_stream != NULL) {
        (void)fclose(g_stream);
    }
    g_stream = NULL;
    g_owned_stream = false;
}

static const char *level_label(sd_log_level_t level)
{
    switch (level) {
    case SD_LOG_LVL_DEBUG:
        return "DEBUG";
    case SD_LOG_LVL_INFO:
        return "INFO";
    case SD_LOG_LVL_WARN:
        return "WARN";
    case SD_LOG_LVL_ERROR:
        return "ERROR";
    default:
        return "LOG";
    }
}

void sd_log_write(sd_log_level_t level, const char *fmt, ...)
{
    if (g_level == SD_LOG_LVL_OFF || level < g_level) {
        return;
    }
    FILE *out = g_stream != NULL ? g_stream : stderr;

    char timestamp[32];
    time_t now = time(NULL);
    struct tm tm_now;
    if (localtime_r(&now, &tm_now) != NULL) {
        (void)strftime(timestamp, sizeof(timestamp), "%Y-%m-%dT%H:%M:%S", &tm_now);
    } else {
        (void)snprintf(timestamp, sizeof(timestamp), "unknown-time");
    }

    char message[1024];
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(message, sizeof(message), fmt != NULL ? fmt : "", args);
    va_end(args);

    (void)fprintf(out, "%s [%s] %s\n", timestamp, level_label(level), message);
    (void)fflush(out);
}

void sd_log_action(const char *action, bool success, const char *error_code, long elapsed_ms)
{
    const char *name = (action != NULL && action[0] != '\0') ? action : "unknown";
    if (elapsed_ms < 0) {
        elapsed_ms = 0;
    }
    if (success) {
        SD_LOGI("action=%s status=ok elapsed_ms=%ld", name, elapsed_ms);
    } else {
        const char *code = (error_code != NULL && error_code[0] != '\0') ? error_code : "ERROR";
        SD_LOGW("action=%s status=error code=%s elapsed_ms=%ld", name, code, elapsed_ms);
    }
}
