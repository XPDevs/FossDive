/*
 * FossDive -- clipboard access.
 */
#ifndef FOSSDIVE_CLIPBOARD_H
#define FOSSDIVE_CLIPBOARD_H

#include "fossdive/errors.h"
#include "fossdive/types.h"

#define SD_CLIPBOARD_MAX_BYTES (1024u * 1024u)

/*
 * Read the clipboard as UTF-8 text. On success *text is a malloc'd string that
 * must be released with sd_clipboard_free(). An empty clipboard yields "".
 */
int sd_clipboard_get(sd_context_t *ctx, char **text, sd_error_t *err);

/* Replace the clipboard with UTF-8 text (at most SD_CLIPBOARD_MAX_BYTES). */
int sd_clipboard_set(sd_context_t *ctx, const char *text, sd_error_t *err);

void sd_clipboard_free(char *text);

#endif /* FOSSDIVE_CLIPBOARD_H */
