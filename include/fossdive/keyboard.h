/*
 * FossDive -- keyboard control API.
 */
#ifndef FOSSDIVE_KEYBOARD_H
#define FOSSDIVE_KEYBOARD_H

#include <stdbool.h>

#include "fossdive/errors.h"
#include "fossdive/types.h"

#define SD_KEY_NAME_MAX 64
#define SD_KEY_COMBO_MAX 256
#define SD_KEY_COMBO_KEYS_MAX 8

/* Type UTF-8 text. Supports newline and tab; unsupported characters fail before any key is sent. */
int sd_keyboard_type(sd_context_t *ctx, const char *text, sd_error_t *err);

/* Tap a key name (press and release). */
int sd_keyboard_press(sd_context_t *ctx, const char *key, sd_error_t *err);

/* Hold or release a physical key. Release is always sent to the server. */
int sd_keyboard_hold(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err);
int sd_keyboard_release(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err);

/* Press a combination such as CTRL+SHIFT+S, then release it in reverse order. */
int sd_keyboard_hotkey(sd_context_t *ctx, const char *combo, sd_error_t *err);

/* Release all keys held by this context (emergency stop and session shutdown). */
void sd_keyboard_release_all(sd_context_t *ctx);

#endif /* FOSSDIVE_KEYBOARD_H */
