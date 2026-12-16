/*
 * FossDive -- persistent JSONL session mode.
 */
#ifndef FOSSDIVE_SESSION_H
#define FOSSDIVE_SESSION_H

#include "fossdive/types.h"

typedef struct sd_session_options {
    int max_actions;          /* maximum counted actions before shutdown */
    int timeout_seconds;      /* hard session duration limit */
    int idle_timeout_seconds; /* 0 = no idle limit */
} sd_session_options_t;

/*
 * Run the JSONL session loop on stdin (fd 0) and stdout (fd 1).
 * Diagnostics go to the logger (stderr/file). Returns the process exit code.
 *
 * Special actions:
 *   emergency_stop  release held inputs, respond, shut down (exit 0)
 *   shutdown        release held inputs, respond, shut down (exit 0)
 *   session_status  report counters and limits (always allowed)
 */
int sd_session_run(sd_context_t *ctx, const sd_session_options_t *options);

#endif /* FOSSDIVE_SESSION_H */
