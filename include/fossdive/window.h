/*
 * FossDive -- window information and management.
 */
#ifndef FOSSDIVE_WINDOW_H
#define FOSSDIVE_WINDOW_H

#include <stdbool.h>
#include <stddef.h>

#include "fossdive/errors.h"
#include "fossdive/types.h"

#define SD_WINDOW_MAX_COUNT 4096
#define SD_WINDOW_DIM_MAX 16384

typedef struct sd_window_info {
    unsigned long id;
    char *title;      /* UTF-8, never NULL after a successful query */
    char *class_name; /* UTF-8, never NULL after a successful query */
    int x;            /* client-area top-left, virtual desktop coordinates */
    int y;
    int width;
    int height;
    bool minimized;
    bool maximized;
    bool fullscreen;
} sd_window_info_t;

typedef struct sd_window_list {
    sd_window_info_t *items;
    size_t count;
} sd_window_list_t;

typedef struct sd_workspace_info {
    int index;
    char *name; /* UTF-8, never NULL after a successful query */
    bool current;
} sd_workspace_info_t;

typedef struct sd_workspace_list {
    sd_workspace_info_t *items;
    size_t count;
    int current;
} sd_workspace_list_t;

void sd_window_info_free(sd_window_info_t *info);
void sd_window_list_free(sd_window_list_t *list);
void sd_workspace_list_free(sd_workspace_list_t *list);

/* Parse a decimal or 0x-prefixed window identifier. */
int sd_window_parse_id(const char *text, unsigned long *id);

int sd_window_list(sd_context_t *ctx, sd_window_list_t *list, sd_error_t *err);
int sd_window_get(sd_context_t *ctx, unsigned long id, sd_window_info_t *info, sd_error_t *err);

/* has_window is false when no window currently has input focus. */
int sd_window_active(sd_context_t *ctx, sd_window_info_t *info, bool *has_window,
                     sd_error_t *err);

int sd_window_focus(sd_context_t *ctx, unsigned long id, sd_error_t *err);
int sd_window_move(sd_context_t *ctx, unsigned long id, int x, int y, sd_error_t *err);
int sd_window_resize(sd_context_t *ctx, unsigned long id, int width, int height, sd_error_t *err);
int sd_window_minimize(sd_context_t *ctx, unsigned long id, sd_error_t *err);
int sd_window_maximize(sd_context_t *ctx, unsigned long id, sd_error_t *err);
/* Leave maximized, fullscreen and minimized states. */
int sd_window_restore(sd_context_t *ctx, unsigned long id, sd_error_t *err);
/* Enter or leave fullscreen mode. */
int sd_window_fullscreen(sd_context_t *ctx, unsigned long id, bool fullscreen, sd_error_t *err);

/* Workspaces (EWMH desktops). */
int sd_workspace_list(sd_context_t *ctx, sd_workspace_list_t *list, sd_error_t *err);
int sd_workspace_switch(sd_context_t *ctx, int index, sd_error_t *err);
int sd_window_move_to_workspace(sd_context_t *ctx, unsigned long id, int index,
                                sd_error_t *err);

/*
 * Ask the window to close (WM_DELETE_WINDOW, or _NET_CLOSE_WINDOW through the
 * window manager). *closed is true only if the window disappeared within the
 * observation window. The call succeeds when the close request was delivered.
 */
int sd_window_close(sd_context_t *ctx, unsigned long id, bool *closed, sd_error_t *err);

#endif /* FOSSDIVE_WINDOW_H */
