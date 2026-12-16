/*
 * FossDive -- central action executor and status builder.
 */
#ifndef FOSSDIVE_ACTIONS_H
#define FOSSDIVE_ACTIONS_H

#include "internal.h"

/*
 * Execute one action from parsed JSON parameters, fill a complete response
 * (success or error), and log the outcome. Never writes to stdout.
 */
void sd_action_execute(sd_context_t *ctx, json_object *id, const char *action,
                       json_object *params, sd_response_t *resp);

/*
 * Build a "status" response. ctx may be NULL when no display is available.
 * Takes ownership of session_obj (may be NULL).
 */
int sd_status_build(sd_context_t *ctx, const sd_config_t *cfg, json_object *session_obj,
                    json_object *id, sd_response_t *resp);

/* Add environment warnings (XWayland limits) to any response. */
void sd_attach_warnings(sd_context_t *ctx, sd_response_t *resp);

#endif /* FOSSDIVE_ACTIONS_H */
