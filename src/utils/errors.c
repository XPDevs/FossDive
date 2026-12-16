#include "fossdive/errors.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void sd_error_clear(sd_error_t *err)
{
    if (err != NULL) {
        err->code[0] = '\0';
        err->message[0] = '\0';
    }
}

void sd_error_set(sd_error_t *err, const char *code, const char *fmt, ...)
{
    if (err == NULL) {
        return;
    }
    (void)snprintf(err->code, sizeof(err->code), "%s", code != NULL ? code : SD_ECODE_INTERNAL_ERROR);

    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(err->message, sizeof(err->message), fmt != NULL ? fmt : "", args);
    va_end(args);
}

void sd_error_copy(sd_error_t *dst, const sd_error_t *src)
{
    if (dst == NULL || src == NULL || dst == src) {
        return;
    }
    *dst = *src;
}

bool sd_error_is_set(const sd_error_t *err)
{
    return err != NULL && err->code[0] != '\0';
}

static bool code_in_list(const char *code, const char *const *list, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (strcmp(code, list[i]) == 0) {
            return true;
        }
    }
    return false;
}

int sd_exit_code_for_error(const char *code)
{
    if (code == NULL || code[0] == '\0') {
        return SD_EXIT_ERROR;
    }

    static const char *const usage_codes[] = {
        SD_ECODE_INVALID_ARGUMENTS, SD_ECODE_CONFIG_ERROR, SD_ECODE_INVALID_JSON,
        SD_ECODE_INVALID_REQUEST, SD_ECODE_UNKNOWN_ACTION, SD_ECODE_INVALID_PARAMETER,
        SD_ECODE_INVALID_COORDINATES, SD_ECODE_INVALID_BUTTON, SD_ECODE_INVALID_DIRECTION,
        SD_ECODE_INVALID_KEY, SD_ECODE_INVALID_KEY_COMBO, SD_ECODE_INVALID_TEXT,
        SD_ECODE_UNSUPPORTED_CHARACTER, SD_ECODE_INVALID_WINDOW_ID, SD_ECODE_INVALID_FORMAT,
        SD_ECODE_INVALID_REGION, SD_ECODE_INVALID_DISPLAY, SD_ECODE_INVALID_STATE
    };
    static const char *const display_codes[] = {
        SD_ECODE_DISPLAY_UNAVAILABLE, SD_ECODE_BACKEND_UNAVAILABLE
    };
    static const char *const permission_codes[] = {
        SD_ECODE_PERMISSION_DENIED, SD_ECODE_CONFIRMATION_REQUIRED
    };
    static const char *const not_found_codes[] = {
        SD_ECODE_WINDOW_NOT_FOUND, SD_ECODE_WINDOW_NOT_VIEWABLE
    };
    static const char *const limit_codes[] = {
        SD_ECODE_ACTION_LIMIT, SD_ECODE_SESSION_TIMEOUT, SD_ECODE_SESSION_IDLE_TIMEOUT,
        SD_ECODE_ACTION_TIMEOUT
    };
    static const char *const io_codes[] = {
        SD_ECODE_SCREENSHOT_FAILED, SD_ECODE_IMAGE_TOO_LARGE, SD_ECODE_IMAGE_ENCODE_FAILED,
        SD_ECODE_FILE_IO_ERROR
    };

    if (code_in_list(code, usage_codes, sizeof(usage_codes) / sizeof(usage_codes[0]))) {
        return SD_EXIT_USAGE;
    }
    if (code_in_list(code, display_codes, sizeof(display_codes) / sizeof(display_codes[0]))) {
        return SD_EXIT_DISPLAY;
    }
    if (code_in_list(code, permission_codes, sizeof(permission_codes) / sizeof(permission_codes[0]))) {
        return SD_EXIT_PERMISSION;
    }
    if (code_in_list(code, not_found_codes, sizeof(not_found_codes) / sizeof(not_found_codes[0]))) {
        return SD_EXIT_NOT_FOUND;
    }
    if (strcmp(code, SD_ECODE_CAPABILITY_UNSUPPORTED) == 0) {
        return SD_EXIT_UNSUPPORTED;
    }
    if (code_in_list(code, limit_codes, sizeof(limit_codes) / sizeof(limit_codes[0]))) {
        return SD_EXIT_LIMIT;
    }
    if (code_in_list(code, io_codes, sizeof(io_codes) / sizeof(io_codes[0]))) {
        return SD_EXIT_IO;
    }
    if (strcmp(code, SD_ECODE_EMERGENCY_STOP) == 0) {
        return SD_EXIT_INTERRUPTED;
    }
    return SD_EXIT_ERROR;
}
