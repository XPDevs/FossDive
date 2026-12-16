#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cli/cli.h"
#include "core/actions.h"

static const char *response_error_code(const sd_response_t *resp)
{
    if (resp == NULL || resp->root == NULL) {
        return SD_ECODE_INTERNAL_ERROR;
    }
    json_object *error = NULL;
    if (!json_object_object_get_ex(resp->root, "error", &error) || error == NULL) {
        return SD_ECODE_INTERNAL_ERROR;
    }
    json_object *code = NULL;
    if (!json_object_object_get_ex(error, "code", &code) || code == NULL) {
        return SD_ECODE_INTERNAL_ERROR;
    }
    const char *text = json_object_get_string(code);
    return text != NULL ? text : SD_ECODE_INTERNAL_ERROR;
}

static void print_response(const sd_response_t *resp, bool json_output)
{
    if (json_output) {
        if (resp->root != NULL) {
            (void)sd_json_write_line_fd(STDOUT_FILENO, resp->root);
        }
        return;
    }
    FILE *out = sd_response_success(resp) ? stdout : stderr;
    sd_human_print_response(resp, out);
}

static int handle_help(bool json_output)
{
    if (json_output) {
        sd_response_t resp;
        sd_response_init(&resp, "help", true, NULL);
        char *text = sd_help_text_copy();
        sd_response_add_string(&resp, "help", text);
        free(text);
        sd_response_add_string(&resp, "name", FOSSDIVE_NAME);
        sd_response_add_string(&resp, "version", FOSSDIVE_VERSION);
        print_response(&resp, true);
        sd_response_free(&resp);
    } else {
        sd_print_help(stdout);
    }
    return SD_EXIT_OK;
}

static int handle_version(bool json_output)
{
    if (json_output) {
        sd_response_t resp;
        sd_response_init(&resp, "version", true, NULL);
        sd_response_add_string(&resp, "name", FOSSDIVE_NAME);
        sd_response_add_string(&resp, "version", FOSSDIVE_VERSION);
        print_response(&resp, true);
        sd_response_free(&resp);
    } else {
        (void)printf("%s %s\n", FOSSDIVE_NAME, FOSSDIVE_VERSION);
    }
    return SD_EXIT_OK;
}

int main(int argc, char **argv)
{
    (void)signal(SIGPIPE, SIG_IGN);

    sd_error_t err;
    sd_error_clear(&err);
    /* Default logger until configuration is parsed. */
    (void)sd_log_init("info", NULL, NULL);

    sd_cli_options_t opts;
    if (sd_cli_parse(argc, argv, &opts, &err) != SD_OK) {
        sd_cli_report_error(opts.json_output, "arguments", &err);
        int code = sd_exit_code_for_error(err.code);
        sd_cli_options_free(&opts);
        sd_log_close();
        return code;
    }

    if (opts.kind == SD_CLI_HELP) {
        int rc = handle_help(opts.json_output);
        sd_cli_options_free(&opts);
        sd_log_close();
        return rc;
    }
    if (opts.kind == SD_CLI_VERSION) {
        int rc = handle_version(opts.json_output);
        sd_cli_options_free(&opts);
        sd_log_close();
        return rc;
    }

    if (sd_log_init(opts.config.log_level, opts.config.log_file, &err) != SD_OK) {
        sd_cli_report_error(opts.json_output, "config", &err);
        int code = sd_exit_code_for_error(err.code);
        sd_cli_options_free(&opts);
        sd_log_close();
        return code;
    }

    if (opts.kind == SD_CLI_STATUS) {
        sd_context_t *ctx = NULL;
        sd_error_t open_err;
        sd_error_clear(&open_err);
        if (sd_context_open(&opts.config, &ctx, &open_err) != SD_OK) {
            SD_LOGD("status: backend not connected: %s", open_err.message);
        }
        json_object *session = json_object_new_object();
        json_object_object_add(session, "mode", json_object_new_string("oneshot"));
        sd_response_t resp;
        (void)sd_status_build(ctx, &opts.config, session, NULL, &resp);
        print_response(&resp, opts.json_output);
        sd_response_free(&resp);
        sd_context_close(ctx);
        sd_cli_options_free(&opts);
        sd_log_close();
        return SD_EXIT_OK;
    }

    if (opts.kind == SD_CLI_SESSION) {
        sd_context_t *ctx = NULL;
        if (sd_context_open(&opts.config, &ctx, &err) != SD_OK) {
            sd_cli_report_error(true, "session", &err);
            int code = sd_exit_code_for_error(err.code);
            sd_cli_options_free(&opts);
            sd_log_close();
            return code;
        }
        int rc = sd_session_run(ctx, &opts.session);
        sd_context_close(ctx);
        sd_cli_options_free(&opts);
        sd_log_close();
        return rc;
    }

    /* One-shot action. */
    sd_context_t *ctx = NULL;
    if (sd_context_open(&opts.config, &ctx, &err) != SD_OK) {
        sd_cli_report_error(opts.json_output, opts.action, &err);
        int code = sd_exit_code_for_error(err.code);
        sd_cli_options_free(&opts);
        sd_log_close();
        return code;
    }

    sd_response_t resp;
    sd_action_execute(ctx, NULL, opts.action, opts.params, &resp);
    print_response(&resp, opts.json_output);

    int code = SD_EXIT_OK;
    if (!sd_response_success(&resp)) {
        code = sd_exit_code_for_error(response_error_code(&resp));
    }
    sd_response_free(&resp);
    sd_context_close(ctx);
    sd_cli_options_free(&opts);
    sd_log_close();
    return code;
}
