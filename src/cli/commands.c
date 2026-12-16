#include "cli.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "core/actions.h"

void sd_cli_report_error(bool json_output, const char *action, const sd_error_t *err)
{
    const char *name = (action != NULL && action[0] != '\0') ? action : "arguments";
    sd_error_t fallback;
    if (err == NULL || !sd_error_is_set(err)) {
        sd_error_set(&fallback, SD_ECODE_INTERNAL_ERROR, "An unknown error occurred.");
        err = &fallback;
    }

    if (json_output) {
        sd_response_t resp;
        sd_response_init(&resp, name, false, NULL);
        sd_response_set_error_obj(&resp, err);
        if (resp.root != NULL && sd_json_write_line_fd(STDOUT_FILENO, resp.root) != SD_OK) {
            /* Nothing more can be reported if stdout is closed. */
        }
        sd_response_free(&resp);
        return;
    }

    (void)fprintf(stderr, "Error [%s]: %s\n", err->code, err->message);
    if (strcmp(err->code, SD_ECODE_INVALID_ARGUMENTS) == 0) {
        (void)fprintf(stderr, "Run 'fossdive --help' for usage.\n");
    }
}
