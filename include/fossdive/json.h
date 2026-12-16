/*
 * FossDive -- JSON helpers and response builder.
 */
#ifndef FOSSDIVE_JSON_H
#define FOSSDIVE_JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <json-c/json.h>

#include "fossdive/errors.h"

typedef enum sd_lookup {
    SD_LOOKUP_INVALID = -1,
    SD_LOOKUP_MISSING = 0,
    SD_LOOKUP_OK = 1
} sd_lookup_t;

/* Strict typed field lookup on a JSON object. */
sd_lookup_t sd_json_get_int(json_object *obj, const char *key, long long *out);
sd_lookup_t sd_json_get_bool(json_object *obj, const char *key, bool *out);
sd_lookup_t sd_json_get_string(json_object *obj, const char *key, const char **out);

/* Window id: JSON integer 0..UINT32_MAX, or a decimal/0x string. */
sd_lookup_t sd_json_get_window_id(json_object *obj, const char *key, unsigned long *out);

/*
 * Response builder. A response always contains:
 *   "success": bool, "action": string, optional "id" (first key for sessions),
 *   optional "error": {"code": string, "message": string},
 *   optional "warnings": [string, ...], and action-specific data.
 */
typedef struct sd_response {
    json_object *root;
} sd_response_t;

/* id is borrowed; the response takes its own reference. */
void sd_response_init(sd_response_t *resp, const char *action, bool success, json_object *id);
void sd_response_free(sd_response_t *resp);

void sd_response_add_string(sd_response_t *resp, const char *key, const char *value);
void sd_response_add_int(sd_response_t *resp, const char *key, long long value);
void sd_response_add_bool(sd_response_t *resp, const char *key, bool value);
void sd_response_add_double(sd_response_t *resp, const char *key, double value);
void sd_response_add_null(sd_response_t *resp, const char *key);
/* Takes ownership of value (a new reference is added if value is still used elsewhere). */
void sd_response_add_json(sd_response_t *resp, const char *key, json_object *value);
void sd_response_set_error(sd_response_t *resp, const char *code, const char *message);
void sd_response_set_error_obj(sd_response_t *resp, const sd_error_t *err);
void sd_response_add_warning(sd_response_t *resp, const char *message);
const char *sd_response_action(const sd_response_t *resp);
bool sd_response_success(const sd_response_t *resp);

/* Returns a malloc'd single-line JSON string without a trailing newline. */
char *sd_response_to_string(const sd_response_t *resp);

/* Write one JSON object as a single line followed by '\n' using robust writes. */
int sd_json_write_line_fd(int fd, json_object *obj);

#endif /* FOSSDIVE_JSON_H */
