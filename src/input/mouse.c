#include "fossdive/mouse.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "internal.h"

/* Small gaps make clicks reliable in GTK and browser windows. */
#define SD_CLICK_PRESS_MS 40
#define SD_DOUBLE_CLICK_GAP_MS 70

int sd_mouse_button_parse(const char *name, int *button)
{
    if (name == NULL || button == NULL) {
        return SD_ERR;
    }
    if (sd_strcasecmp_ascii(name, "left") == 0) {
        *button = SD_MOUSE_LEFT;
    } else if (sd_strcasecmp_ascii(name, "middle") == 0) {
        *button = SD_MOUSE_MIDDLE;
    } else if (sd_strcasecmp_ascii(name, "right") == 0) {
        *button = SD_MOUSE_RIGHT;
    } else {
        return SD_ERR;
    }
    return SD_OK;
}

const char *sd_mouse_button_name(int button)
{
    switch (button) {
    case SD_MOUSE_LEFT:
        return "left";
    case SD_MOUSE_MIDDLE:
        return "middle";
    case SD_MOUSE_RIGHT:
        return "right";
    default:
        return "unknown";
    }
}

int sd_mouse_direction_parse(const char *name, int *direction)
{
    if (name == NULL || direction == NULL) {
        return SD_ERR;
    }
    if (sd_strcasecmp_ascii(name, "up") == 0) {
        *direction = SD_SCROLL_UP;
    } else if (sd_strcasecmp_ascii(name, "down") == 0) {
        *direction = SD_SCROLL_DOWN;
    } else if (sd_strcasecmp_ascii(name, "left") == 0) {
        *direction = SD_SCROLL_LEFT;
    } else if (sd_strcasecmp_ascii(name, "right") == 0) {
        *direction = SD_SCROLL_RIGHT;
    } else {
        return SD_ERR;
    }
    return SD_OK;
}

const char *sd_mouse_direction_name(int direction)
{
    switch (direction) {
    case SD_SCROLL_UP:
        return "up";
    case SD_SCROLL_DOWN:
        return "down";
    case SD_SCROLL_LEFT:
        return "left";
    case SD_SCROLL_RIGHT:
        return "right";
    default:
        return "unknown";
    }
}

static int mouse_ready(sd_context_t *ctx, sd_error_t *err)
{
    if (ctx == NULL || ctx->ops == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No runtime context.");
        return SD_ERR;
    }
    if (!ctx->config.allow_input) {
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "Input control is disabled by configuration (allow_input=false).");
        return SD_ERR;
    }
    if ((ctx->capabilities & SD_CAP_INPUT) == 0 || ctx->ops->cursor_move_abs == NULL ||
        ctx->ops->cursor_move_rel == NULL || ctx->ops->mouse_button == NULL ||
        ctx->ops->mouse_scroll == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "Mouse input injection is not available on this backend.");
        return SD_ERR;
    }
    return SD_OK;
}

static int valid_button(int button, sd_error_t *err)
{
    if (button < SD_MOUSE_BUTTON_MIN || button > SD_MOUSE_BUTTON_MAX) {
        sd_error_set(err, SD_ECODE_INVALID_BUTTON,
                     "Mouse button must be left, middle or right.");
        return SD_ERR;
    }
    return SD_OK;
}

static int refresh_displays(sd_context_t *ctx, sd_error_t *err)
{
    return sd_context_refresh_displays(ctx, err);
}

static int virtual_position(sd_context_t *ctx, int *x, int *y, sd_error_t *err)
{
    if (refresh_displays(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (!ctx->virtual_cursor ||
        !sd_displays_contains_point(&ctx->displays, ctx->virtual_x, ctx->virtual_y)) {
        sd_error_set(err, SD_ECODE_INVALID_COORDINATES,
                     "The agent cursor at (%d, %d) is not on an active display.", ctx->virtual_x,
                     ctx->virtual_y);
        return SD_ERR;
    }
    *x = ctx->virtual_x;
    *y = ctx->virtual_y;
    return SD_OK;
}

/*
 * Move the real pointer to the agent cursor for one click or drag, remembering
 * the user's pointer position. The user's mouse is never grabbed.
 */
static int virtual_begin(sd_context_t *ctx, int x, int y, sd_error_t *err)
{
    if (!ctx->real_pointer_saved) {
        int rx = 0;
        int ry = 0;
        int screen = 0;
        if (ctx->ops->cursor_get(ctx, &rx, &ry, &screen, err) != SD_OK) {
            return SD_ERR;
        }
        ctx->saved_real_x = rx;
        ctx->saved_real_y = ry;
        ctx->real_pointer_saved = true;
    }
    sd_virtual_cursor_touch(ctx);
    if (ctx->ops->cursor_move_abs(ctx, x, y, err) != SD_OK) {
        ctx->real_pointer_saved = false;
        return SD_ERR;
    }
    return SD_OK;
}

/* Put the real pointer back unless the user moved it themselves in the meantime. */
static void virtual_end(sd_context_t *ctx, int x, int y)
{
    if (!ctx->real_pointer_saved) {
        return;
    }
    int rx = 0;
    int ry = 0;
    int screen = 0;
    sd_error_t ignored;
    sd_error_clear(&ignored);
    ctx->real_pointer_saved = false;
    if (ctx->ops->cursor_get(ctx, &rx, &ry, &screen, &ignored) == SD_OK &&
        (rx != x || ry != y)) {
        return;
    }
    (void)ctx->ops->cursor_move_abs(ctx, ctx->saved_real_x, ctx->saved_real_y, &ignored);
}

/* Unconditional restore used when held inputs are released at session end. */
static void virtual_restore_force(sd_context_t *ctx)
{
    if (!ctx->real_pointer_saved) {
        return;
    }
    sd_error_t ignored;
    sd_error_clear(&ignored);
    ctx->real_pointer_saved = false;
    (void)ctx->ops->cursor_move_abs(ctx, ctx->saved_real_x, ctx->saved_real_y, &ignored);
}

static int cursor_on_active_display(sd_context_t *ctx, int *x, int *y, int *screen, sd_error_t *err)
{
    if (refresh_displays(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->cursor_get(ctx, x, y, screen, err) != SD_OK) {
        return SD_ERR;
    }
    if (!sd_displays_contains_point(&ctx->displays, *x, *y)) {
        sd_error_set(err, SD_ECODE_INVALID_COORDINATES,
                     "The cursor at (%d, %d) is not on an active display.", *x, *y);
        return SD_ERR;
    }
    return SD_OK;
}

int sd_mouse_position(sd_context_t *ctx, int *x, int *y, int *screen, int *display_id,
                      sd_error_t *err)
{
    if (ctx == NULL || ctx->ops == NULL || ctx->ops->cursor_get == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Cursor position is not available.");
        return SD_ERR;
    }
    if (refresh_displays(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->virtual_cursor) {
        if (x != NULL) {
            *x = ctx->virtual_x;
        }
        if (y != NULL) {
            *y = ctx->virtual_y;
        }
        if (screen != NULL) {
            *screen = 0;
        }
        if (display_id != NULL) {
            *display_id = sd_displays_display_at_point(&ctx->displays, ctx->virtual_x, ctx->virtual_y);
        }
        return SD_OK;
    }
    int cursor_x = 0;
    int cursor_y = 0;
    int cursor_screen = 0;
    if (ctx->ops->cursor_get(ctx, &cursor_x, &cursor_y, &cursor_screen, err) != SD_OK) {
        return SD_ERR;
    }
    if (x != NULL) {
        *x = cursor_x;
    }
    if (y != NULL) {
        *y = cursor_y;
    }
    if (screen != NULL) {
        *screen = cursor_screen;
    }
    if (display_id != NULL) {
        *display_id = sd_displays_display_at_point(&ctx->displays, cursor_x, cursor_y);
    }
    return SD_OK;
}

int sd_mouse_move(sd_context_t *ctx, int x, int y, sd_error_t *err)
{
    if (mouse_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (refresh_displays(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (!sd_displays_contains_point(&ctx->displays, x, y)) {
        sd_error_set(err, SD_ECODE_INVALID_COORDINATES,
                     "Coordinates (%d, %d) are outside the active displays.", x, y);
        return SD_ERR;
    }
    if (ctx->virtual_cursor) {
        return sd_virtual_cursor_move_to(ctx, x, y, err);
    }
    if (ctx->ops->cursor_move_abs(ctx, x, y, err) != SD_OK) {
        return SD_ERR;
    }
    int actual_x = 0;
    int actual_y = 0;
    int screen = 0;
    if (ctx->ops->cursor_get(ctx, &actual_x, &actual_y, &screen, err) != SD_OK) {
        return SD_ERR;
    }
    if (actual_x != x || actual_y != y) {
        sd_error_set(err, SD_ECODE_INPUT_FAILED,
                     "Cursor reached (%d, %d) instead of the requested (%d, %d).", actual_x,
                     actual_y, x, y);
        return SD_ERR;
    }
    return SD_OK;
}

int sd_mouse_move_relative(sd_context_t *ctx, int dx, int dy, sd_error_t *err)
{
    if (mouse_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (dx < -32767 || dx > 32767 || dy < -32767 || dy > 32767) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Relative movement must be between -32767 and 32767 pixels per axis.");
        return SD_ERR;
    }
    if (refresh_displays(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->virtual_cursor) {
        long long vx = (long long)ctx->virtual_x + dx;
        long long vy = (long long)ctx->virtual_y + dy;
        if (vx < INT_MIN || vx > INT_MAX || vy < INT_MIN || vy > INT_MAX ||
            !sd_displays_contains_point(&ctx->displays, (int)vx, (int)vy)) {
            sd_error_set(err, SD_ECODE_INVALID_COORDINATES,
                         "Relative movement (%d, %d) would place the cursor outside the active "
                         "displays.",
                         dx, dy);
            return SD_ERR;
        }
        return sd_virtual_cursor_move_to(ctx, (int)vx, (int)vy, err);
    }
    int cur_x = 0;
    int cur_y = 0;
    int screen = 0;
    if (ctx->ops->cursor_get(ctx, &cur_x, &cur_y, &screen, err) != SD_OK) {
        return SD_ERR;
    }
    long long target_x = (long long)cur_x + dx;
    long long target_y = (long long)cur_y + dy;
    if (target_x < INT_MIN || target_x > INT_MAX || target_y < INT_MIN || target_y > INT_MAX ||
        !sd_displays_contains_point(&ctx->displays, (int)target_x, (int)target_y)) {
        sd_error_set(err, SD_ECODE_INVALID_COORDINATES,
                     "Relative movement (%d, %d) would place the cursor outside the active "
                     "displays.", dx, dy);
        return SD_ERR;
    }
    if (ctx->ops->cursor_move_rel(ctx, dx, dy, err) != SD_OK) {
        return SD_ERR;
    }
    int actual_x = 0;
    int actual_y = 0;
    if (ctx->ops->cursor_get(ctx, &actual_x, &actual_y, &screen, err) != SD_OK) {
        return SD_ERR;
    }
    if (actual_x != (int)target_x || actual_y != (int)target_y) {
        sd_error_set(err, SD_ECODE_INPUT_FAILED,
                     "Cursor reached (%d, %d) instead of the expected (%lld, %lld).", actual_x,
                     actual_y, target_x, target_y);
        return SD_ERR;
    }
    return SD_OK;
}

static int click_impl(sd_context_t *ctx, int button, int clicks, sd_error_t *err)
{
    if (mouse_ready(ctx, err) != SD_OK || valid_button(button, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->mouse_held[button]) {
        sd_error_set(err, SD_ECODE_INVALID_STATE,
                     "Mouse button %s is already held; release it before clicking.",
                     sd_mouse_button_name(button));
        return SD_ERR;
    }
    if (ctx->virtual_cursor) {
        int vx = 0;
        int vy = 0;
        if (virtual_position(ctx, &vx, &vy, err) != SD_OK) {
            return SD_ERR;
        }
        if (virtual_begin(ctx, vx, vy, err) != SD_OK) {
            return SD_ERR;
        }
        int result = SD_OK;
        for (int i = 0; i < clicks; i++) {
            if (ctx->ops->mouse_button(ctx, button, true, err) != SD_OK) {
                result = SD_ERR;
                break;
            }
            sd_sleep_ms(SD_CLICK_PRESS_MS);
            if (ctx->ops->mouse_button(ctx, button, false, err) != SD_OK) {
                sd_error_t ignored;
                sd_error_clear(&ignored);
                (void)ctx->ops->mouse_button(ctx, button, false, &ignored);
                result = SD_ERR;
                break;
            }
            if (i + 1 < clicks) {
                sd_sleep_ms(SD_DOUBLE_CLICK_GAP_MS);
            }
        }
        virtual_end(ctx, vx, vy);
        if (result == SD_OK && ctx->ops->overlay_pulse != NULL) {
            sd_error_t ignored;
            sd_error_clear(&ignored);
            (void)ctx->ops->overlay_pulse(ctx, &ignored);
            sd_virtual_cursor_touch(ctx);
        }
        return result;
    }
    int cur_x = 0;
    int cur_y = 0;
    int screen = 0;
    if (cursor_on_active_display(ctx, &cur_x, &cur_y, &screen, err) != SD_OK) {
        return SD_ERR;
    }
    for (int i = 0; i < clicks; i++) {
        if (ctx->ops->mouse_button(ctx, button, true, err) != SD_OK) {
            return SD_ERR;
        }
        sd_sleep_ms(SD_CLICK_PRESS_MS);
        if (ctx->ops->mouse_button(ctx, button, false, err) != SD_OK) {
            sd_error_t ignored;
            sd_error_clear(&ignored);
            (void)ctx->ops->mouse_button(ctx, button, false, &ignored);
            return SD_ERR;
        }
        if (i + 1 < clicks) {
            sd_sleep_ms(SD_DOUBLE_CLICK_GAP_MS);
        }
    }
    return SD_OK;
}

int sd_mouse_click(sd_context_t *ctx, int button, sd_error_t *err)
{
    return click_impl(ctx, button, 1, err);
}

int sd_mouse_double_click(sd_context_t *ctx, int button, sd_error_t *err)
{
    return click_impl(ctx, button, 2, err);
}

int sd_mouse_press_release(sd_context_t *ctx, int button, bool down, bool *changed,
                           sd_error_t *err)
{
    if (changed != NULL) {
        *changed = false;
    }
    if (mouse_ready(ctx, err) != SD_OK || valid_button(button, err) != SD_OK) {
        return SD_ERR;
    }

    if (ctx->virtual_cursor) {
        int vx = 0;
        int vy = 0;
        if (virtual_position(ctx, &vx, &vy, err) != SD_OK) {
            return SD_ERR;
        }
        if (down) {
            if (ctx->mouse_held[button]) {
                return SD_OK;
            }
            if (virtual_begin(ctx, vx, vy, err) != SD_OK) {
                return SD_ERR;
            }
            if (ctx->ops->mouse_button(ctx, button, true, err) != SD_OK) {
                virtual_end(ctx, vx, vy);
                return SD_ERR;
            }
            ctx->mouse_held[button] = 1;
            if (changed != NULL) {
                *changed = true;
            }
            return SD_OK;
        }
        bool was_held = ctx->mouse_held[button] != 0;
        if (virtual_begin(ctx, vx, vy, err) != SD_OK) {
            return SD_ERR;
        }
        if (ctx->ops->mouse_button(ctx, button, false, err) != SD_OK) {
            virtual_end(ctx, vx, vy);
            return SD_ERR;
        }
        ctx->mouse_held[button] = 0;
        virtual_end(ctx, vx, vy);
        if (changed != NULL) {
            *changed = was_held;
        }
        return SD_OK;
    }

    if (down) {
        int cur_x = 0;
        int cur_y = 0;
        int screen = 0;
        if (cursor_on_active_display(ctx, &cur_x, &cur_y, &screen, err) != SD_OK) {
            return SD_ERR;
        }
        if (ctx->mouse_held[button]) {
            if (changed != NULL) {
                *changed = false;
            }
            return SD_OK;
        }
        if (ctx->ops->mouse_button(ctx, button, true, err) != SD_OK) {
            return SD_ERR;
        }
        ctx->mouse_held[button] = 1;
        if (changed != NULL) {
            *changed = true;
        }
        return SD_OK;
    }

    bool was_held = ctx->mouse_held[button] != 0;
    if (ctx->ops->mouse_button(ctx, button, false, err) != SD_OK) {
        return SD_ERR;
    }
    ctx->mouse_held[button] = 0;
    if (changed != NULL) {
        *changed = was_held;
    }
    return SD_OK;
}

int sd_mouse_scroll(sd_context_t *ctx, int direction, int amount, sd_error_t *err)
{
    if (mouse_ready(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (direction != SD_SCROLL_UP && direction != SD_SCROLL_DOWN &&
        direction != SD_SCROLL_LEFT && direction != SD_SCROLL_RIGHT) {
        sd_error_set(err, SD_ECODE_INVALID_DIRECTION,
                     "Scroll direction must be up, down, left or right.");
        return SD_ERR;
    }
    if (amount < 1 || amount > SD_MOUSE_SCROLL_MAX) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Scroll amount must be between 1 and %d.",
                     SD_MOUSE_SCROLL_MAX);
        return SD_ERR;
    }
    if (ctx->virtual_cursor) {
        int vx = 0;
        int vy = 0;
        if (virtual_position(ctx, &vx, &vy, err) != SD_OK) {
            return SD_ERR;
        }
        if (virtual_begin(ctx, vx, vy, err) != SD_OK) {
            return SD_ERR;
        }
        int result = ctx->ops->mouse_scroll(ctx, direction, amount, err);
        virtual_end(ctx, vx, vy);
        return result;
    }
    int cur_x = 0;
    int cur_y = 0;
    int screen = 0;
    if (cursor_on_active_display(ctx, &cur_x, &cur_y, &screen, err) != SD_OK) {
        return SD_ERR;
    }
    return ctx->ops->mouse_scroll(ctx, direction, amount, err);
}

int sd_mouse_drag(sd_context_t *ctx, int x1, int y1, int x2, int y2, int button,
                  int duration_ms, sd_error_t *err)
{
    if (mouse_ready(ctx, err) != SD_OK || valid_button(button, err) != SD_OK) {
        return SD_ERR;
    }
    if (duration_ms < 0) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "Drag duration cannot be negative.");
        return SD_ERR;
    }
    if (duration_ms > ctx->config.action_timeout_ms) {
        sd_error_set(err, SD_ECODE_ACTION_TIMEOUT,
                     "Drag duration %d ms exceeds the action timeout of %d ms.", duration_ms,
                     ctx->config.action_timeout_ms);
        return SD_ERR;
    }
    if (ctx->mouse_held[button]) {
        sd_error_set(err, SD_ECODE_INVALID_STATE,
                     "Mouse button %s is already held; release it before dragging.",
                     sd_mouse_button_name(button));
        return SD_ERR;
    }
    if (refresh_displays(ctx, err) != SD_OK) {
        return SD_ERR;
    }
    if (!sd_displays_contains_point(&ctx->displays, x1, y1)) {
        sd_error_set(err, SD_ECODE_INVALID_COORDINATES,
                     "Drag start (%d, %d) is outside the active displays.", x1, y1);
        return SD_ERR;
    }
    if (!sd_displays_contains_point(&ctx->displays, x2, y2)) {
        sd_error_set(err, SD_ECODE_INVALID_COORDINATES,
                     "Drag end (%d, %d) is outside the active displays.", x2, y2);
        return SD_ERR;
    }

    if (ctx->virtual_cursor) {
        if (sd_virtual_cursor_move_to(ctx, x1, y1, err) != SD_OK) {
            return SD_ERR;
        }
        if (virtual_begin(ctx, x1, y1, err) != SD_OK) {
            return SD_ERR;
        }
        sd_error_t first_err;
        sd_error_clear(&first_err);
        int result = SD_OK;
        if (ctx->ops->mouse_button(ctx, button, true, err) != SD_OK) {
            virtual_end(ctx, x1, y1);
            return SD_ERR;
        }
        int steps = duration_ms / 10;
        if (steps < 2) {
            steps = 2;
        }
        if (steps > SD_MOUSE_DRAG_MAX_STEPS) {
            steps = SD_MOUSE_DRAG_MAX_STEPS;
        }
        int step_delay = duration_ms / steps;
        for (int i = 1; i <= steps; i++) {
            if (sd_action_timed_out(ctx)) {
                sd_error_set(&first_err, SD_ECODE_ACTION_TIMEOUT,
                             "Drag exceeded the action_timeout_ms limit of %d ms.",
                             ctx->config.action_timeout_ms);
                result = SD_ERR;
                break;
            }
            long long px = (long long)x1 + ((long long)(x2 - x1) * i) / steps;
            long long py = (long long)y1 + ((long long)(y2 - y1) * i) / steps;
            sd_error_t move_err;
            sd_error_clear(&move_err);
            if (ctx->ops->cursor_move_abs(ctx, (int)px, (int)py, &move_err) != SD_OK) {
                sd_error_copy(&first_err, &move_err);
                result = SD_ERR;
                break;
            }
            ctx->virtual_x = (int)px;
            ctx->virtual_y = (int)py;
            if (ctx->ops->overlay_jump != NULL) {
                sd_error_t overlay_err;
                sd_error_clear(&overlay_err);
                (void)ctx->ops->overlay_jump(ctx, (int)px, (int)py, &overlay_err);
            } else if (ctx->ops->overlay_move != NULL) {
                sd_error_t overlay_err;
                sd_error_clear(&overlay_err);
                (void)ctx->ops->overlay_move(ctx, (int)px, (int)py, &overlay_err);
            }
            if (i < steps && step_delay > 0) {
                int delay = step_delay;
                uint64_t remaining = sd_action_remaining_ms(ctx);
                if (remaining != UINT64_MAX && remaining < (uint64_t)delay) {
                    delay = (int)remaining;
                }
                if (delay > 0) {
                    sd_sleep_ms(delay);
                }
            }
        }
        if (result == SD_OK && sd_action_timed_out(ctx)) {
            sd_error_set(&first_err, SD_ECODE_ACTION_TIMEOUT,
                         "Drag exceeded the action_timeout_ms limit of %d ms.",
                         ctx->config.action_timeout_ms);
            result = SD_ERR;
        }
        sd_error_t release_err;
        sd_error_clear(&release_err);
        if (ctx->ops->mouse_button(ctx, button, false, &release_err) != SD_OK && result == SD_OK) {
            sd_error_copy(&first_err, &release_err);
            result = SD_ERR;
        }
        ctx->virtual_x = x2;
        ctx->virtual_y = y2;
        if (ctx->ops->overlay_jump != NULL) {
            sd_error_t overlay_err;
            sd_error_clear(&overlay_err);
            (void)ctx->ops->overlay_jump(ctx, x2, y2, &overlay_err);
        } else if (ctx->ops->overlay_move != NULL) {
            sd_error_t overlay_err;
            sd_error_clear(&overlay_err);
            (void)ctx->ops->overlay_move(ctx, x2, y2, &overlay_err);
        }
        sd_virtual_cursor_touch(ctx);
        virtual_end(ctx, x2, y2);
        if (result != SD_OK) {
            sd_error_copy(err, &first_err);
            return SD_ERR;
        }
        return SD_OK;
    }

    sd_error_t first_err;
    sd_error_clear(&first_err);
    int cur_x = 0;
    int cur_y = 0;
    int screen = 0;
    if (ctx->ops->cursor_move_abs(ctx, x1, y1, err) != SD_OK) {
        return SD_ERR;
    }
    if (ctx->ops->cursor_get(ctx, &cur_x, &cur_y, &screen, err) != SD_OK) {
        return SD_ERR;
    }
    if (cur_x != x1 || cur_y != y1) {
        sd_error_set(err, SD_ECODE_INPUT_FAILED,
                     "Cursor reached (%d, %d) instead of drag start (%d, %d).", cur_x, cur_y, x1,
                     y1);
        return SD_ERR;
    }

    bool pressed = false;
    if (ctx->ops->mouse_button(ctx, button, true, err) != SD_OK) {
        return SD_ERR;
    }
    pressed = true;

    int steps = duration_ms / 10;
    if (steps < 2) {
        steps = 2;
    }
    if (steps > SD_MOUSE_DRAG_MAX_STEPS) {
        steps = SD_MOUSE_DRAG_MAX_STEPS;
    }
    int step_delay = duration_ms / steps;

    int result = SD_OK;
    for (int i = 1; i <= steps; i++) {
        if (sd_action_timed_out(ctx)) {
            sd_error_set(&first_err, SD_ECODE_ACTION_TIMEOUT,
                         "Drag exceeded the action_timeout_ms limit of %d ms.",
                         ctx->config.action_timeout_ms);
            result = SD_ERR;
            break;
        }
        long long px = (long long)x1 + ((long long)(x2 - x1) * i) / steps;
        long long py = (long long)y1 + ((long long)(y2 - y1) * i) / steps;
        sd_error_t move_err;
        sd_error_clear(&move_err);
        if (ctx->ops->cursor_move_abs(ctx, (int)px, (int)py, &move_err) != SD_OK) {
            sd_error_copy(&first_err, &move_err);
            result = SD_ERR;
            break;
        }
        if (i < steps && step_delay > 0) {
            int delay = step_delay;
            uint64_t remaining = sd_action_remaining_ms(ctx);
            if (remaining != UINT64_MAX && remaining < (uint64_t)delay) {
                delay = (int)remaining;
            }
            if (delay > 0) {
                sd_sleep_ms(delay);
            }
        }
    }
    if (result == SD_OK && sd_action_timed_out(ctx)) {
        sd_error_set(&first_err, SD_ECODE_ACTION_TIMEOUT,
                     "Drag exceeded the action_timeout_ms limit of %d ms.",
                     ctx->config.action_timeout_ms);
        result = SD_ERR;
    }

    if (pressed) {
        sd_error_t release_err;
        sd_error_clear(&release_err);
        if (ctx->ops->mouse_button(ctx, button, false, &release_err) != SD_OK) {
            if (result == SD_OK) {
                sd_error_copy(&first_err, &release_err);
                result = SD_ERR;
            }
        }
    }

    if (result != SD_OK) {
        sd_error_copy(err, &first_err);
        return SD_ERR;
    }

    if (ctx->ops->cursor_get(ctx, &cur_x, &cur_y, &screen, err) != SD_OK) {
        return SD_ERR;
    }
    if (cur_x != x2 || cur_y != y2) {
        sd_error_set(err, SD_ECODE_INPUT_FAILED,
                     "Drag ended at (%d, %d) instead of (%d, %d).", cur_x, cur_y, x2, y2);
        return SD_ERR;
    }
    return SD_OK;
}

void sd_mouse_release_all(sd_context_t *ctx)
{
    if (ctx == NULL || ctx->ops == NULL || ctx->ops->mouse_button == NULL) {
        return;
    }
    for (int button = SD_MOUSE_BUTTON_MIN; button <= SD_MOUSE_BUTTON_MAX; button++) {
        if (!ctx->mouse_held[button]) {
            continue;
        }
        sd_error_t local;
        sd_error_clear(&local);
        if (ctx->ops->mouse_button(ctx, button, false, &local) != SD_OK) {
            SD_LOGW("Failed to release mouse button %s during cleanup: %s",
                    sd_mouse_button_name(button), local.message);
        }
        ctx->mouse_held[button] = 0;
    }
    if (ctx->virtual_cursor && ctx->real_pointer_saved) {
        virtual_restore_force(ctx);
    }
}