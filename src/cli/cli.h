/*
 * FossDive -- CLI parsing and one-shot output helpers.
 */
#ifndef FOSSDIVE_CLI_H
#define FOSSDIVE_CLI_H

#include <stdbool.h>
#include <stdio.h>

#include "internal.h"

typedef enum sd_cli_kind {
    SD_CLI_HELP = 0,
    SD_CLI_VERSION,
    SD_CLI_STATUS,
    SD_CLI_ACTION,
    SD_CLI_SESSION
} sd_cli_kind_t;

typedef struct sd_cli_options {
    sd_cli_kind_t kind;
    bool json_output;       /* false = human, true = JSON */
    sd_config_t config;
    char action[48];
    json_object *params;    /* owned; may be NULL */
    sd_session_options_t session;
    bool confirm;           /* --confirm / --yes */
} sd_cli_options_t;

void sd_cli_options_free(sd_cli_options_t *opts);

/* Parse argv into options. Loads configuration files and applies CLI overrides. */
int sd_cli_parse(int argc, char **argv, sd_cli_options_t *opts, sd_error_t *err);

/* Help text helpers. */
void sd_print_help(FILE *out);
char *sd_help_text_copy(void);

/* Print a CLI-level error in JSON (stdout) or human format (stderr). */
void sd_cli_report_error(bool json_output, const char *action, const sd_error_t *err);

/* Output helpers (src/output/human.c). */
void sd_human_print_response(const sd_response_t *resp, FILE *out);

#endif /* FOSSDIVE_CLI_H */
