#include "fossdive/protocol.h"

#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <json-c/json.h>

#include "internal.h"

#define SD_LINE_CHUNK 4096u
#define SD_LINE_CAP_MAX (SD_PROTOCOL_MAX_LINE + 8192u)

void sd_request_free(sd_request_t *req)
{
    if (req == NULL) {
        return;
    }
    if (req->root != NULL) {
        json_object_put(req->root);
    }
    req->root = NULL;
    req->id = NULL;
    req->action = NULL;
}

static bool valid_action_name(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return false;
    }
    size_t len = strlen(name);
    if (len > 47) {
        return false;
    }
    if (name[0] < 'a' || name[0] > 'z') {
        return false;
    }
    for (size_t i = 1; i < len; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return true;
}

int sd_protocol_parse_request(const char *line, sd_request_t *req, sd_error_t *err)
{
    if (req == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No request structure was provided.");
        return SD_ERR;
    }
    memset(req, 0, sizeof(*req));
    if (line == NULL) {
        sd_error_set(err, SD_ECODE_INVALID_JSON, "Request line is empty.");
        return SD_ERR;
    }

    size_t length = strlen(line);
    if (length > SD_PROTOCOL_MAX_LINE) {
        sd_error_set(err, SD_ECODE_INVALID_REQUEST,
                     "Request line exceeds the maximum size of %u bytes.", SD_PROTOCOL_MAX_LINE);
        return SD_ERR;
    }

    struct json_tokener *tokener = json_tokener_new_ex(32);
    if (tokener == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cannot allocate JSON parser.");
        return SD_ERR;
    }
    json_object *root = json_tokener_parse_ex(tokener, line, (int)length + 1);
    enum json_tokener_error parse_error = json_tokener_get_error(tokener);
    const char *parse_desc = json_tokener_error_desc(parse_error);
    if (parse_error != json_tokener_success || root == NULL) {
        sd_error_set(err, SD_ECODE_INVALID_JSON, "Invalid JSON: %s",
                     parse_desc != NULL ? parse_desc : "parse error");
        if (root != NULL) {
            json_object_put(root);
        }
        json_tokener_free(tokener);
        return SD_ERR;
    }
    json_tokener_free(tokener);

    if (!json_object_is_type(root, json_type_object)) {
        json_object_put(root);
        sd_error_set(err, SD_ECODE_INVALID_REQUEST, "Request must be a JSON object.");
        return SD_ERR;
    }
    req->root = root;

    json_object *id = NULL;
    if (!json_object_object_get_ex(root, "id", &id) || id == NULL) {
        sd_error_set(err, SD_ECODE_INVALID_REQUEST, "Missing required field: id.");
        return SD_ERR;
    }
    if (!json_object_is_type(id, json_type_string) && !json_object_is_type(id, json_type_int) &&
        !json_object_is_type(id, json_type_double)) {
        sd_error_set(err, SD_ECODE_INVALID_REQUEST, "Field 'id' must be a string or number.");
        return SD_ERR;
    }
    req->id = id;

    json_object *action = NULL;
    if (!json_object_object_get_ex(root, "action", &action) || action == NULL) {
        sd_error_set(err, SD_ECODE_INVALID_REQUEST, "Missing required field: action.");
        return SD_ERR;
    }
    if (!json_object_is_type(action, json_type_string)) {
        sd_error_set(err, SD_ECODE_INVALID_REQUEST, "Field 'action' must be a string.");
        return SD_ERR;
    }
    const char *action_name = json_object_get_string(action);
    if (!valid_action_name(action_name)) {
        sd_error_set(err, SD_ECODE_INVALID_REQUEST,
                     "Field 'action' must be a lower_snake_case name of at most 47 characters.");
        return SD_ERR;
    }
    req->action = action_name;
    return SD_OK;
}

void sd_line_reader_init(sd_line_reader_t *reader)
{
    if (reader != NULL) {
        memset(reader, 0, sizeof(*reader));
    }
}

void sd_line_reader_free(sd_line_reader_t *reader)
{
    if (reader == NULL) {
        return;
    }
    free(reader->buf);
    memset(reader, 0, sizeof(*reader));
}

static void line_reader_ensure_capacity(sd_line_reader_t *reader)
{
    if (reader->cap == 0) {
        reader->cap = 8192;
        if (reader->cap > SD_LINE_CAP_MAX) {
            reader->cap = SD_LINE_CAP_MAX;
        }
        reader->buf = sd_malloc(reader->cap);
    }
    while (reader->cap - reader->len < SD_LINE_CHUNK && reader->cap < SD_LINE_CAP_MAX) {
        size_t new_cap = reader->cap * 2;
        if (new_cap > SD_LINE_CAP_MAX) {
            new_cap = SD_LINE_CAP_MAX;
        }
        reader->buf = sd_realloc(reader->buf, new_cap);
        reader->cap = new_cap;
    }
}

int sd_line_reader_next(sd_line_reader_t *reader, int fd, int timeout_ms,
                        char **line, size_t *line_len, sd_error_t *err)
{
    if (line != NULL) {
        *line = NULL;
    }
    if (line_len != NULL) {
        *line_len = 0;
    }
    if (reader == NULL || line == NULL || line_len == NULL || fd < 0) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Invalid line reader arguments.");
        return -1;
    }

    for (;;) {
        if (reader->len > 0) {
            char *newline = memchr(reader->buf, '\n', reader->len);
            if (newline != NULL) {
                size_t pos = (size_t)(newline - reader->buf);
                size_t consume = pos + 1;
                if (reader->discarding || pos > SD_PROTOCOL_MAX_LINE) {
                    memmove(reader->buf, reader->buf + consume, reader->len - consume);
                    reader->len -= consume;
                    reader->discarding = false;
                    sd_error_set(err, SD_ECODE_INVALID_REQUEST,
                                 "Request line exceeds the maximum size of %u bytes.",
                                 SD_PROTOCOL_MAX_LINE);
                    return -1;
                }
                size_t out_len = pos;
                if (out_len > 0 && reader->buf[out_len - 1] == '\r') {
                    out_len--;
                }
                char *copy = sd_strndup(reader->buf, out_len);
                memmove(reader->buf, reader->buf + consume, reader->len - consume);
                reader->len -= consume;
                *line = copy;
                *line_len = out_len;
                return 1;
            }
            if (!reader->discarding && reader->len > SD_PROTOCOL_MAX_LINE) {
                /* Oversized line without a newline yet: drain until newline. */
                reader->discarding = true;
                reader->len = 0;
            }
        }

        if (reader->eof) {
            if (reader->len == 0) {
                return 0;
            }
            if (reader->discarding) {
                reader->len = 0;
                reader->discarding = false;
                sd_error_set(err, SD_ECODE_INVALID_REQUEST,
                             "Request line exceeds the maximum size of %u bytes.",
                             SD_PROTOCOL_MAX_LINE);
                return -1;
            }
            size_t out_len = reader->len;
            if (out_len > 0 && reader->buf[out_len - 1] == '\r') {
                out_len--;
            }
            char *copy = sd_strndup(reader->buf, out_len);
            reader->len = 0;
            *line = copy;
            *line_len = out_len;
            return 1;
        }

        line_reader_ensure_capacity(reader);
        if (reader->len >= reader->cap - 1) {
            /* Only the tail of an oversized line can fill the buffer. */
            reader->discarding = true;
            reader->len = 0;
        }

        size_t space = reader->cap - reader->len - 1;
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int poll_result = poll(&pfd, 1, timeout_ms);
        if (poll_result < 0) {
            if (errno == EINTR) {
                return 2;
            }
            sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Failed to wait for session input: %s",
                         strerror(errno));
            return -1;
        }
        if (poll_result == 0) {
            return 2;
        }
        if ((pfd.revents & (POLLERR | POLLNVAL)) != 0) {
            sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Session input is not readable.");
            return -1;
        }

        ssize_t got = read(fd, reader->buf + reader->len, space);
        if (got < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                return 2;
            }
            sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Failed to read session input: %s",
                         strerror(errno));
            return -1;
        }
        if (got == 0) {
            reader->eof = true;
            continue;
        }
        reader->len += (size_t)got;
    }
}

int sd_write_all(int fd, const char *data, size_t len)
{
    if (fd < 0 || (data == NULL && len > 0)) {
        return SD_ERR;
    }
    size_t offset = 0;
    while (offset < len) {
        ssize_t written = write(fd, data + offset, len - offset);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return SD_ERR;
        }
        if (written == 0) {
            return SD_ERR;
        }
        offset += (size_t)written;
    }
    return SD_OK;
}
