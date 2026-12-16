/*
 * FossDive -- diagnostic logger.
 *
 * Logs go to stderr or a configured file. The logger never writes to stdout,
 * so JSON and JSONL streams stay clean.
 */
#ifndef FOSSDIVE_LOGGER_H
#define FOSSDIVE_LOGGER_H

#include <stdbool.h>

#include "fossdive/errors.h"

typedef enum sd_log_level {
    SD_LOG_LVL_DEBUG = 0,
    SD_LOG_LVL_INFO = 1,
    SD_LOG_LVL_WARN = 2,
    SD_LOG_LVL_ERROR = 3,
    SD_LOG_LVL_OFF = 4
} sd_log_level_t;

/*
 * Initialize the logger. level_name is debug/info/warn/error/off.
 * file may be NULL or empty to use stderr. A non-empty file is opened in
 * append mode. Returns SD_OK or SD_ERR with err set.
 */
int sd_log_init(const char *level_name, const char *file, sd_error_t *err);
void sd_log_close(void);
int sd_log_level_from_string(const char *name, sd_log_level_t *out);
const char *sd_log_level_to_string(sd_log_level_t level);
void sd_log_write(sd_log_level_t level, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;
void sd_log_action(const char *action, bool success, const char *error_code, long elapsed_ms);

#define SD_LOGD(...) sd_log_write(SD_LOG_LVL_DEBUG, __VA_ARGS__)
#define SD_LOGI(...) sd_log_write(SD_LOG_LVL_INFO, __VA_ARGS__)
#define SD_LOGW(...) sd_log_write(SD_LOG_LVL_WARN, __VA_ARGS__)
#define SD_LOGE(...) sd_log_write(SD_LOG_LVL_ERROR, __VA_ARGS__)

#endif /* FOSSDIVE_LOGGER_H */
