#include "fossdive/session.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../core/actions.h"
#include "../internal.h"

static volatile sig_atomic_t g_stop_signal = 0;

static void session_signal_handler(int signo)
{
    g_stop_signal = signo;
}

bool sd_session_stop_requested(void)
{
    return g_stop_signal != 0;
}

typedef struct session_state {
    uint64_t start_ms;
    uint64_t last_activity_ms;
    int max_actions;
    int actions_executed;
    int timeout_seconds;
    int idle_timeout_seconds;
    bool emergency_stop;
} session_state_t;

static json_object *session_stats_json(const session_state_t *state, uint64_t now_ms)
{
    json_object *obj = json_object_new_object();
    json_object_object_add(obj, "mode", json_object_new_string("session"));
    json_object_object_add(obj, "actions_executed", json_object_new_int(state->actions_executed));
    int remaining = state->max_actions - state->actions_executed;
    if (remaining < 0) {
        remaining = 0;
    }
    json_object_object_add(obj, "actions_remaining", json_object_new_int(remaining));
    json_object_object_add(obj, "max_actions", json_object_new_int(state->max_actions));
    uint64_t uptime = now_ms >= state->start_ms ? now_ms - state->start_ms : 0;
    json_object_object_add(obj, "uptime_ms", json_object_new_int64((int64_t)uptime));
    json_object_object_add(obj, "timeout_seconds", json_object_new_int(state->timeout_seconds));
    json_object_object_add(obj, "idle_timeout_seconds",
                           json_object_new_int(state->idle_timeout_seconds));
    json_object_object_add(obj, "emergency_stop", json_object_new_boolean(state->emergency_stop));
    return obj;
}

static int send_response(sd_response_t *resp)
{
    int rc = SD_ERR;
    if (resp->root != NULL) {
        rc = sd_json_write_line_fd(STDOUT_FILENO, resp->root);
    }
    sd_response_free(resp);
    return rc;
}

static int send_parse_error(sd_context_t *ctx, json_object *id, const char *action,
                            const sd_error_t *err, const char *event)
{
    sd_response_t resp;
    sd_response_init(&resp, action, false, id);
    if (id == NULL) {
        sd_response_add_null(&resp, "id");
    }
    if (event != NULL) {
        sd_response_add_string(&resp, "event", event);
    }
    sd_response_set_error_obj(&resp, err);
    sd_attach_warnings(ctx, &resp);
    sd_log_action(action, false, err != NULL ? err->code : SD_ECODE_INTERNAL_ERROR, 0);
    return send_response(&resp);
}

static bool line_is_blank(const char *line, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (!isspace((unsigned char)line[i])) {
            return false;
        }
    }
    return true;
}

static bool has_only_meta_fields(json_object *root, char *bad_key, size_t bad_key_size)
{
    json_object_object_foreach(root, key, value) {
        (void)value;
        if (strcmp(key, "id") == 0 || strcmp(key, "action") == 0) {
            continue;
        }
        if (bad_key != NULL && bad_key_size > 0) {
            (void)sd_strlcpy(bad_key, key, bad_key_size);
        }
        return false;
    }
    return true;
}

static int apply_signal_actions(struct sigaction *old_int, struct sigaction *old_term,
                                struct sigaction *old_usr1)
{
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = session_signal_handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0; /* no SA_RESTART: interrupt poll/read so stop is immediate */
    if (sigaction(SIGINT, &action, old_int) != 0) {
        return SD_ERR;
    }
    if (sigaction(SIGTERM, &action, old_term) != 0) {
        (void)sigaction(SIGINT, old_int, NULL);
        return SD_ERR;
    }
    if (sigaction(SIGUSR1, &action, old_usr1) != 0) {
        (void)sigaction(SIGINT, old_int, NULL);
        (void)sigaction(SIGTERM, old_term, NULL);
        return SD_ERR;
    }
    return SD_OK;
}

static void restore_signal_actions(const struct sigaction *old_int,
                                   const struct sigaction *old_term,
                                   const struct sigaction *old_usr1)
{
    (void)sigaction(SIGINT, old_int, NULL);
    (void)sigaction(SIGTERM, old_term, NULL);
    (void)sigaction(SIGUSR1, old_usr1, NULL);
}

static int compute_wait_ms(const session_state_t *state, uint64_t now, int *wait_ms)
{
    long long best = -1;
    if (state->timeout_seconds > 0) {
        uint64_t deadline = state->start_ms + (uint64_t)state->timeout_seconds * 1000u;
        long long remaining = deadline > now ? (long long)(deadline - now) : 0;
        best = remaining;
    }
    if (state->idle_timeout_seconds > 0) {
        uint64_t deadline = state->last_activity_ms + (uint64_t)state->idle_timeout_seconds * 1000u;
        long long remaining = deadline > now ? (long long)(deadline - now) : 0;
        if (best < 0 || remaining < best) {
            best = remaining;
        }
    }
    if (best < 0) {
        /* Wake periodically even without limits so signals are handled promptly. */
        best = 250;
    }
    if (best > INT_MAX) {
        best = INT_MAX;
    }
    *wait_ms = (int)best;
    return SD_OK;
}

static bool timeout_reached(const session_state_t *state, uint64_t now)
{
    if (state->timeout_seconds > 0) {
        uint64_t deadline = state->start_ms + (uint64_t)state->timeout_seconds * 1000u;
        if (now >= deadline) {
            return true;
        }
    }
    return false;
}

static bool idle_timeout_reached(const session_state_t *state, uint64_t now)
{
    if (state->idle_timeout_seconds > 0) {
        uint64_t deadline = state->last_activity_ms + (uint64_t)state->idle_timeout_seconds * 1000u;
        if (now >= deadline) {
            return true;
        }
    }
    return false;
}

int sd_session_run(sd_context_t *ctx, const sd_session_options_t *options)
{
    if (ctx == NULL || options == NULL) {
        return SD_EXIT_ERROR;
    }

    (void)signal(SIGPIPE, SIG_IGN);

    session_state_t state;
    memset(&state, 0, sizeof(state));
    state.start_ms = sd_now_ms();
    state.last_activity_ms = state.start_ms;
    state.max_actions = options->max_actions > 0 ? options->max_actions : ctx->config.max_actions;
    state.timeout_seconds =
        options->timeout_seconds > 0 ? options->timeout_seconds : ctx->config.session_timeout_seconds;
    state.idle_timeout_seconds = options->idle_timeout_seconds >= 0
                                     ? options->idle_timeout_seconds
                                     : ctx->config.session_idle_timeout_seconds;

    g_stop_signal = 0;
    struct sigaction old_int;
    struct sigaction old_term;
    struct sigaction old_usr1;
    memset(&old_int, 0, sizeof(old_int));
    memset(&old_term, 0, sizeof(old_term));
    memset(&old_usr1, 0, sizeof(old_usr1));
    if (apply_signal_actions(&old_int, &old_term, &old_usr1) != SD_OK) {
        SD_LOGE("session: cannot install signal handlers: %s", strerror(errno));
        return SD_EXIT_ERROR;
    }

    sd_line_reader_t reader;
    sd_line_reader_init(&reader);
    int exit_code = SD_EXIT_OK;
    SD_LOGI("session started: max_actions=%d timeout_seconds=%d idle_timeout_seconds=%d",
            state.max_actions, state.timeout_seconds, state.idle_timeout_seconds);

    for (;;) {
        uint64_t now = sd_now_ms();

        if (g_stop_signal != 0) {
            state.emergency_stop = true;
            (void)sd_virtual_cursor_hide(ctx);
            sd_context_release_all_inputs(ctx);
            sd_error_t err;
            sd_error_set(&err, SD_ECODE_EMERGENCY_STOP,
                         "Session interrupted by signal %d. Held inputs were released and the "
                         "session is closed.", (int)g_stop_signal);
            (void)send_parse_error(ctx, NULL, "session", &err, "emergency_stop");
            exit_code = SD_EXIT_INTERRUPTED;
            break;
        }

        /* The agent cursor disappears when no action has used it for a while. */
        if (ctx->virtual_cursor && ctx->virtual_cursor_visible &&
            ctx->config.virtual_cursor_idle_ms > 0 &&
            now >= ctx->virtual_last_use_ms + (uint64_t)ctx->config.virtual_cursor_idle_ms) {
            (void)sd_virtual_cursor_hide(ctx);
        }

        if (timeout_reached(&state, now)) {
            sd_context_release_all_inputs(ctx);
            sd_error_t err;
            sd_error_set(&err, SD_ECODE_SESSION_TIMEOUT,
                         "Session reached its time limit of %d seconds and was closed.",
                         state.timeout_seconds);
            (void)send_parse_error(ctx, NULL, "session", &err, "session_timeout");
            exit_code = SD_EXIT_LIMIT;
            break;
        }
        if (idle_timeout_reached(&state, now)) {
            sd_context_release_all_inputs(ctx);
            sd_error_t err;
            sd_error_set(&err, SD_ECODE_SESSION_IDLE_TIMEOUT,
                         "Session was idle for %d seconds and was closed.",
                         state.idle_timeout_seconds);
            (void)send_parse_error(ctx, NULL, "session", &err, "session_idle_timeout");
            exit_code = SD_EXIT_LIMIT;
            break;
        }

        int wait_ms = -1;
        (void)compute_wait_ms(&state, now, &wait_ms);
        if (ctx->virtual_cursor && ctx->virtual_cursor_visible && wait_ms > 200) {
            /* Wake often enough to auto-hide the cursor on time. */
            wait_ms = 200;
        }

        char *line = NULL;
        size_t line_len = 0;
        sd_error_t line_err;
        sd_error_clear(&line_err);
        int read_result = sd_line_reader_next(&reader, STDIN_FILENO, wait_ms, &line, &line_len,
                                              &line_err);
        if (read_result == 2) {
            /* Timeout or signal interruption; the top of the loop decides what to do. */
            continue;
        }
        if (read_result == 0) {
            SD_LOGI("session end: reason=eof actions_executed=%d", state.actions_executed);
            exit_code = SD_EXIT_OK;
            break;
        }
        if (read_result < 0) {
            if (strcmp(line_err.code, SD_ECODE_INVALID_REQUEST) == 0) {
                /* Oversized request line; report it and keep serving. */
                sd_error_t err;
                sd_error_copy(&err, &line_err);
                if (send_parse_error(ctx, NULL, "request", &err, NULL) != SD_OK) {
                    exit_code = SD_EXIT_ERROR;
                    break;
                }
                continue;
            }
            (void)send_parse_error(ctx, NULL, "session", &line_err, "session_error");
            exit_code = sd_exit_code_for_error(line_err.code);
            break;
        }

        state.last_activity_ms = sd_now_ms();

        if (line_len == 0 || line_is_blank(line, line_len)) {
            free(line);
            continue;
        }
        if (memchr(line, '\0', line_len) != NULL) {
            sd_error_t err;
            sd_error_set(&err, SD_ECODE_INVALID_JSON, "Request line contains a NUL byte.");
            int rc = send_parse_error(ctx, NULL, "request", &err, NULL);
            free(line);
            if (rc != SD_OK) {
                exit_code = SD_EXIT_ERROR;
                break;
            }
            continue;
        }

        sd_request_t req;
        sd_error_t parse_err;
        sd_error_clear(&parse_err);
        int parse_rc = sd_protocol_parse_request(line, &req, &parse_err);
        free(line);
        line = NULL;

        if (parse_rc != SD_OK) {
            int rc = send_parse_error(ctx, req.id, req.action != NULL ? req.action : "request",
                                      &parse_err, NULL);
            sd_request_free(&req);
            if (rc != SD_OK) {
                exit_code = SD_EXIT_ERROR;
                break;
            }
            continue;
        }

        const char *action = req.action;

        /* Emergency stop: always releases inputs, responds, and ends the session. */
        if (strcmp(action, "emergency_stop") == 0) {
            state.emergency_stop = true;
            (void)sd_virtual_cursor_hide(ctx);
            sd_context_release_all_inputs(ctx);
            sd_response_t resp;
            sd_response_init(&resp, "emergency_stop", true, req.id);
            sd_response_add_bool(&resp, "emergency_stop", true);
            sd_response_add_bool(&resp, "released_inputs", true);
            sd_response_add_bool(&resp, "shutdown", true);
            sd_attach_warnings(ctx, &resp);
            long elapsed = (long)(sd_now_ms() - state.last_activity_ms);
            sd_log_action("emergency_stop", true, NULL, elapsed);
            int rc = send_response(&resp);
            sd_request_free(&req);
            exit_code = rc == SD_OK ? SD_EXIT_OK : SD_EXIT_ERROR;
            break;
        }

        if (strcmp(action, "shutdown") == 0) {
            char bad_key[64];
            bad_key[0] = '\0';
            if (!has_only_meta_fields(req.root, bad_key, sizeof(bad_key))) {
                sd_error_t err;
                sd_error_set(&err, SD_ECODE_INVALID_PARAMETER,
                             "Unknown field '%s' for action 'shutdown'.", bad_key);
                int rc = send_parse_error(ctx, req.id, "shutdown", &err, NULL);
                sd_request_free(&req);
                if (rc != SD_OK) {
                    exit_code = SD_EXIT_ERROR;
                    break;
                }
                continue;
            }
            (void)sd_virtual_cursor_hide(ctx);
            sd_context_release_all_inputs(ctx);
            sd_response_t resp;
            sd_response_init(&resp, "shutdown", true, req.id);
            sd_response_add_bool(&resp, "shutdown", true);
            sd_response_add_bool(&resp, "released_inputs", true);
            sd_attach_warnings(ctx, &resp);
            sd_log_action("shutdown", true, NULL, 0);
            int rc = send_response(&resp);
            sd_request_free(&req);
            exit_code = rc == SD_OK ? SD_EXIT_OK : SD_EXIT_ERROR;
            break;
        }

        if (strcmp(action, "session_status") == 0) {
            char bad_key[64];
            bad_key[0] = '\0';
            if (!has_only_meta_fields(req.root, bad_key, sizeof(bad_key))) {
                sd_error_t err;
                sd_error_set(&err, SD_ECODE_INVALID_PARAMETER,
                             "Unknown field '%s' for action 'session_status'.", bad_key);
                int rc = send_parse_error(ctx, req.id, "session_status", &err, NULL);
                sd_request_free(&req);
                if (rc != SD_OK) {
                    exit_code = SD_EXIT_ERROR;
                    break;
                }
                continue;
            }
            sd_response_t resp;
            sd_response_init(&resp, "session_status", true, req.id);
            sd_response_add_json(&resp, "session",
                                 session_stats_json(&state, sd_now_ms()));
            sd_attach_warnings(ctx, &resp);
            sd_log_action("session_status", true, NULL, 0);
            int rc = send_response(&resp);
            sd_request_free(&req);
            if (rc != SD_OK) {
                exit_code = SD_EXIT_ERROR;
                break;
            }
            continue;
        }

        if (strcmp(action, "status") == 0) {
            char bad_key[64];
            bad_key[0] = '\0';
            if (!has_only_meta_fields(req.root, bad_key, sizeof(bad_key))) {
                sd_error_t err;
                sd_error_set(&err, SD_ECODE_INVALID_PARAMETER,
                             "Unknown field '%s' for action 'status'.", bad_key);
                int rc = send_parse_error(ctx, req.id, "status", &err, NULL);
                sd_request_free(&req);
                if (rc != SD_OK) {
                    exit_code = SD_EXIT_ERROR;
                    break;
                }
                continue;
            }
            sd_response_t resp;
            json_object *session = session_stats_json(&state, sd_now_ms());
            (void)sd_status_build(ctx, &ctx->config, session, req.id, &resp);
            sd_attach_warnings(ctx, &resp);
            sd_log_action("status", true, NULL, 0);
            int rc = send_response(&resp);
            sd_request_free(&req);
            if (rc != SD_OK) {
                exit_code = SD_EXIT_ERROR;
                break;
            }
            continue;
        }

        if (state.actions_executed >= state.max_actions) {
            sd_error_t err;
            sd_error_set(&err, SD_ECODE_ACTION_LIMIT,
                         "Session action limit reached (max_actions=%d). The session is closing.",
                         state.max_actions);
            sd_response_t resp;
            sd_response_init(&resp, action, false, req.id);
            sd_response_add_bool(&resp, "shutdown", true);
            sd_response_set_error_obj(&resp, &err);
            sd_attach_warnings(ctx, &resp);
            sd_log_action(action, false, err.code, 0);
            int rc = send_response(&resp);
            sd_request_free(&req);
            sd_context_release_all_inputs(ctx);
            exit_code = rc == SD_OK ? SD_EXIT_LIMIT : SD_EXIT_ERROR;
            break;
        }

        state.actions_executed++;
        uint64_t action_start = sd_now_ms();
        sd_response_t resp;
        sd_action_execute(ctx, req.id, action, req.root, &resp);
        int rc = send_response(&resp);
        sd_request_free(&req);
        if (rc != SD_OK) {
            SD_LOGE("session: cannot write response to stdout: %s", strerror(errno));
            exit_code = SD_EXIT_ERROR;
            break;
        }
        (void)action_start;
    }

    /* Safe termination: never leave keys, buttons or the agent cursor behind. */
    (void)sd_virtual_cursor_hide(ctx);
    sd_context_release_all_inputs(ctx);
    sd_line_reader_free(&reader);
    restore_signal_actions(&old_int, &old_term, &old_usr1);
    SD_LOGI("session closed: exit_code=%d actions_executed=%d", exit_code, state.actions_executed);
    return exit_code;
}
