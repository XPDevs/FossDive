/*
 * FossDive -- mouse control API.
 */
#ifndef FOSSDIVE_MOUSE_H
#define FOSSDIVE_MOUSE_H

#include <stdbool.h>

#include "fossdive/errors.h"
#include "fossdive/types.h"

#define SD_MOUSE_LEFT 1
#define SD_MOUSE_MIDDLE 2
#define SD_MOUSE_RIGHT 3
#define SD_MOUSE_BUTTON_MIN 1
#define SD_MOUSE_BUTTON_MAX 3
#define SD_MOUSE_SCROLL_MAX 100
#define SD_MOUSE_DRAG_MAX_STEPS 120

typedef enum sd_scroll_direction {
    SD_SCROLL_UP = 0,
    SD_SCROLL_DOWN = 1,
    SD_SCROLL_LEFT = 2,
    SD_SCROLL_RIGHT = 3
} sd_scroll_direction_t;

int sd_mouse_button_parse(const char *name, int *button);
const char *sd_mouse_button_name(int button);
int sd_mouse_direction_parse(const char *name, int *direction);
const char *sd_mouse_direction_name(int direction);

/* Retrieve the cursor position, X screen number and containing display id. */
int sd_mouse_position(sd_context_t *ctx, int *x, int *y, int *screen, int *display_id,
                      sd_error_t *err);

int sd_mouse_move(sd_context_t *ctx, int x, int y, sd_error_t *err);
int sd_mouse_move_relative(sd_context_t *ctx, int dx, int dy, sd_error_t *err);
int sd_mouse_click(sd_context_t *ctx, int button, sd_error_t *err);
int sd_mouse_double_click(sd_context_t *ctx, int button, sd_error_t *err);

/*
 * Press (down=true) or release (down=false) a button.
 * *changed is false when a press was already held or a release was not held.
 * A release is still sent to the server so a one-shot --mouse-release can
 * finish a hold started by another process.
 */
int sd_mouse_press_release(sd_context_t *ctx, int button, bool down, bool *changed,
                           sd_error_t *err);

int sd_mouse_scroll(sd_context_t *ctx, int direction, int amount, sd_error_t *err);
int sd_mouse_drag(sd_context_t *ctx, int x1, int y1, int x2, int y2, int button,
                  int duration_ms, sd_error_t *err);
void sd_mouse_release_all(sd_context_t *ctx);

#endif /* FOSSDIVE_MOUSE_H */
