/*
 * FossDive -- JSONL request protocol and robust line I/O.
 */
#ifndef FOSSDIVE_PROTOCOL_H
#define FOSSDIVE_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>

#include <json-c/json.h>

#include "fossdive/errors.h"

#define SD_PROTOCOL_MAX_LINE (1024u * 1024u)

/*
 * A parsed session request. root is owned by the request; id and action point
 * into root and remain valid until sd_request_free().
 *
 * A valid request is a JSON object with:
 *   "id":     string or number (required, preserved in the response)
 *   "action": non-empty lower_snake_case name (required)
 *   other keys: action parameters
 */
typedef struct sd_request {
    json_object *root;
    json_object *id;
    const char *action;
} sd_request_t;

void sd_request_free(sd_request_t *req);

/*
 * Parse one JSONL line. On failure, err is set and req may still hold the root
 * and id when the line was valid JSON, so the caller can preserve the id.
 */
int sd_protocol_parse_request(const char *line, sd_request_t *req, sd_error_t *err);

/* Buffered line reader for a file descriptor. Handles partial reads. */
typedef struct sd_line_reader {
    char *buf;
    size_t len;
    size_t cap;
    bool eof;
    bool discarding;
} sd_line_reader_t;

void sd_line_reader_init(sd_line_reader_t *reader);
void sd_line_reader_free(sd_line_reader_t *reader);

/*
 * Return the next line without its trailing newline (and optional '\r').
 * On return value 1, *line is a malloc'd string that the caller must free.
 * Return values:
 *   1  a line is available in *line and *len
 *   0  end of input
 *   2  timeout or interruption; no error (caller should check stop flags)
 *  -1  error, err is set (for example, a line that exceeds the size limit)
 */
int sd_line_reader_next(sd_line_reader_t *reader, int fd, int timeout_ms,
                        char **line, size_t *len, sd_error_t *err);

/* Write all bytes, handling partial writes and EINTR. Returns SD_OK or SD_ERR. */
int sd_write_all(int fd, const char *data, size_t len);

#endif /* FOSSDIVE_PROTOCOL_H */
