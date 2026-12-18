/*
 * FossDive -- internal definitions shared by the modules.
 */
#ifndef FOSSDIVE_INTERNAL_H
#define FOSSDIVE_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fossdive/fossdive.h"

/* Internal defaults. */
#define SD_DEFAULT_ACTION_TIMEOUT_MS 15000
#define SD_DEFAULT_SESSION_TIMEOUT 3600
#define SD_DEFAULT_MAX_ACTIONS 1000
#define SD_DEFAULT_MAX_TEXT_LENGTH 4096
#define SD_TYPING_DELAY_MS 2
#define SD_DRAG_DURATION_MS 250
#define SD_MAX_CAPTURE_PIXELS 134217728u /* 128 megapixels */

/*
 * Backend operation table. Every platform backend supplies one of these.
 * Coordinates passed to cursor functions are already validated.
 */
typedef struct sd_backend_ops {
    const char *name;
    uint32_t capabilities;

    int (*open)(sd_context_t *ctx, sd_error_t *err);
    void (*close)(sd_context_t *ctx);

    int (*get_displays)(sd_context_t *ctx, sd_displays_t *out, sd_error_t *err);

    int (*capture_region)(sd_context_t *ctx, int x, int y, int width, int height,
                          sd_image_t *out, sd_error_t *err);
    int (*capture_window)(sd_context_t *ctx, unsigned long window,
                          sd_image_t *out, sd_error_t *err);

    int (*cursor_get)(sd_context_t *ctx, int *x, int *y, int *screen, sd_error_t *err);
    int (*cursor_move_abs)(sd_context_t *ctx, int x, int y, sd_error_t *err);
    int (*cursor_move_rel)(sd_context_t *ctx, int dx, int dy, sd_error_t *err);
    int (*mouse_button)(sd_context_t *ctx, int button, bool down, sd_error_t *err);
    int (*mouse_scroll)(sd_context_t *ctx, int direction, int amount, sd_error_t *err);

    int (*type_text)(sd_context_t *ctx, const char *text, sd_error_t *err);
    int (*key_tap)(sd_context_t *ctx, const char *key, sd_error_t *err);
    int (*key_hold)(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err);
    int (*key_release)(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err);
    int (*hotkey)(sd_context_t *ctx, const char *combo, sd_error_t *err);
    void (*release_all_keys)(sd_context_t *ctx);

    int (*window_list)(sd_context_t *ctx, sd_window_list_t *list, sd_error_t *err);
    int (*window_get)(sd_context_t *ctx, unsigned long id, sd_window_info_t *info,
                      sd_error_t *err);
    int (*window_active)(sd_context_t *ctx, sd_window_info_t *info, bool *has_window,
                         sd_error_t *err);
    int (*window_focus)(sd_context_t *ctx, unsigned long id, sd_error_t *err);
    int (*window_move)(sd_context_t *ctx, unsigned long id, int x, int y, sd_error_t *err);
    int (*window_resize)(sd_context_t *ctx, unsigned long id, int width, int height,
                         sd_error_t *err);
    int (*window_minimize)(sd_context_t *ctx, unsigned long id, sd_error_t *err);
    int (*window_maximize)(sd_context_t *ctx, unsigned long id, sd_error_t *err);
    int (*window_restore)(sd_context_t *ctx, unsigned long id, sd_error_t *err);
    int (*window_fullscreen)(sd_context_t *ctx, unsigned long id, bool fullscreen,
                             sd_error_t *err);
    int (*window_close)(sd_context_t *ctx, unsigned long id, bool *closed, sd_error_t *err);

    int (*workspace_list)(sd_context_t *ctx, sd_workspace_list_t *list, sd_error_t *err);
    int (*workspace_switch)(sd_context_t *ctx, int index, sd_error_t *err);
    int (*window_move_to_workspace)(sd_context_t *ctx, unsigned long id, int index,
                                    sd_error_t *err);

    int (*clipboard_get)(sd_context_t *ctx, char **text, sd_error_t *err);
    int (*clipboard_set)(sd_context_t *ctx, const char *text, sd_error_t *err);

    /* Agent cursor overlay. visible=false hides it; visible=true shows it at x,y. */
    int (*overlay_show)(sd_context_t *ctx, bool visible, int x, int y, sd_error_t *err);
    int (*overlay_move)(sd_context_t *ctx, int x, int y, sd_error_t *err);
    int (*overlay_jump)(sd_context_t *ctx, int x, int y, sd_error_t *err);
    int (*overlay_pulse)(sd_context_t *ctx, sd_error_t *err);

    /* Show an Allow/Deny prompt. *granted is true only when the user allows it. */
    int (*permission_prompt)(sd_context_t *ctx, const char *title, const char *message,
                             bool *granted, bool *timed_out, sd_error_t *err);
} sd_backend_ops_t;

struct sd_context {
    sd_config_t config;
    const sd_backend_ops_t *ops;
    void *platform;
    uint32_t capabilities;

    sd_displays_t displays;
    bool displays_ready;

    bool xwayland;
    char session_type[16];

    /* Mouse buttons held by this context, indexed by button number 1..3. */
    unsigned char mouse_held[4];

    /* Agent-owned virtual cursor. It never follows the user's real pointer. */
    bool virtual_cursor;
    bool virtual_cursor_visible;
    int virtual_x;
    int virtual_y;
    uint64_t virtual_last_use_ms;
    /* Real pointer position saved while the agent clicks at its virtual cursor. */
    bool real_pointer_saved;
    int saved_real_x;
    int saved_real_y;

    /* Milliseconds spent waiting for the user in permission prompts (this action). */
    uint64_t permission_wait_ms;

    /* Absolute deadline for the current action (0 = no deadline). */
    uint64_t action_deadline_ms;

    /* Previous successful screenshot, used for change detection and skip. */
    bool has_last_shot;
    uint64_t last_hash;
    char last_target[160];
    char last_image_path[SD_PATH_MAX];
    char last_format[8];
    int last_width;
    int last_height;
    int last_source_width;
    int last_source_height;
    size_t last_bytes;
    sd_capture_target_kind_t last_target_kind;
    int last_display_id;
    unsigned long last_window_id;
    int last_region_x;
    int last_region_y;
    int last_region_w;
    int last_region_h;
};

/* Backend registry (src/platform/backend.c). */
const sd_backend_ops_t *sd_backend_x11(void);
const sd_backend_ops_t *sd_backend_wayland(void);
bool sd_backend_wayland_available(void);
const sd_backend_ops_t *sd_backend_select(const char *requested, sd_error_t *err);

/* Agent virtual cursor (src/input/virtual_cursor.c). */
int sd_virtual_cursor_set_enabled(sd_context_t *ctx, bool enabled, sd_error_t *err);
int sd_virtual_cursor_move_to(sd_context_t *ctx, int x, int y, sd_error_t *err);
/* Show the cursor at its current position (if hidden) and mark it as in use. */
void sd_virtual_cursor_touch(sd_context_t *ctx);
/* Hide the cursor and destroy its overlay window. */
int sd_virtual_cursor_hide(sd_context_t *ctx);

/* Permission prompts (src/input/permission.c). */
int sd_permission_request(sd_context_t *ctx, const char *reason, bool *granted,
                          bool *timed_out, sd_error_t *err);
/*
 * Ask the user when approval is given, the configured policy requires it, or
 * the active window matches a keyword/deny rule. detail is shown in the dialog;
 * audit_detail is written to the audit log (it can redact typed text).
 */
int sd_permission_precheck(sd_context_t *ctx, const char *action, const char *detail,
                           const char *audit_detail, const char *approval, sd_error_t *err);

/* Append one JSONL audit record when audit_log is configured (src/input/audit.c). */
void sd_audit_record(sd_context_t *ctx, const char *event, const char *action,
                     const char *detail, const char *decision, const char *trigger,
                     const char *approval, const char *window, long elapsed_ms);

/* Action deadline helpers. Permission waits extend the deadline (src/core/actions.c). */
void sd_action_begin_timeout(sd_context_t *ctx);
void sd_action_extend_deadline(sd_context_t *ctx, uint64_t added_ms);
uint64_t sd_action_remaining_ms(const sd_context_t *ctx);
bool sd_action_timed_out(const sd_context_t *ctx);

/* True after SIGINT/SIGTERM/SIGUSR1 was received by the session loop. */
bool sd_session_stop_requested(void);

/* Detached process launch (src/input/launch.c). argv must be NULL-terminated. */
int sd_launch_process(char *const argv[], sd_error_t *err);

/* Clock helpers (src/utils/time.c). */
uint64_t sd_now_ms(void);
void sd_sleep_ms(int milliseconds);

/* Image helpers (src/screen/image.c). */
void sd_image_free(sd_image_t *image);
/* Returns 1 when scaled (out owns a new image), 0 when no scaling is needed (out is zeroed),
 * or -1 on error. */
int sd_image_resize_fit(const sd_image_t *src, int max_width, int max_height,
                        sd_image_t *out, sd_error_t *err);
uint64_t sd_image_hash(const sd_image_t *image);
int sd_image_write_atomic(const sd_image_t *image, const char *format, int quality,
                          int compression, const char *final_path, size_t *bytes_out,
                          sd_error_t *err);

/* Screenshot target resolution (src/screen/metadata.c). */
int sd_screen_resolve_target(sd_context_t *ctx, const sd_capture_request_t *request,
                             sd_capture_target_kind_t *kind, int *x, int *y, int *width,
                             int *height, char *label, size_t label_size, sd_error_t *err);

/* JSON object builders (src/output/json.c). */
json_object *sd_json_string(const char *value);
json_object *sd_displays_json(const sd_displays_t *displays);
json_object *sd_virtual_desktop_json(const sd_displays_t *displays);
json_object *sd_window_info_json(const sd_window_info_t *info);

/* String helpers (src/utils/strings.c). */
size_t sd_strlcpy(char *dst, const char *src, size_t size);
size_t sd_strlcat(char *dst, const char *src, size_t size);
int sd_strcasecmp_ascii(const char *a, const char *b);
void sd_trim(char *text);
bool sd_parse_int_strict(const char *text, int *out);
bool sd_parse_int_range(const char *text, int minimum, int maximum, int *out);
bool sd_parse_double_strict(const char *text, double *out);
bool sd_utf8_validate(const char *text, size_t length);
size_t sd_utf8_count(const char *text);
/* Decode one code point; returns bytes consumed, or 0 on invalid input. */
size_t sd_utf8_decode(const char *text, size_t length, uint32_t *out);
size_t sd_utf8_encode(uint32_t cp, char out[5]);
char *sd_strdup_printf(const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
/* Copy text, replacing invalid UTF-8 and control bytes with '?'. Result is malloc'd. */
char *sd_utf8_sanitize_copy(const char *text, size_t length);

/* Memory helpers (src/utils/memory.c). */
void *sd_malloc(size_t size);
void *sd_calloc(size_t count, size_t size);
void *sd_realloc(void *ptr, size_t size);
char *sd_strdup(const char *text);
char *sd_strndup(const char *text, size_t length);

#endif /* FOSSDIVE_INTERNAL_H */
