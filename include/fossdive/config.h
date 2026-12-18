/*
 * FossDive -- runtime configuration.
 *
 * Configuration has no relation to any AI provider. It controls only
 * desktop-control behaviour, limits and safety.
 */
#ifndef FOSSDIVE_CONFIG_H
#define FOSSDIVE_CONFIG_H

#include <stdbool.h>

#include "fossdive/errors.h"
#include "fossdive/types.h"

typedef struct sd_config {
    char backend[16];                 /* "auto", "x11", "wayland" */
    char screenshot_format[8];        /* "png" or "jpeg" */
    char screenshot_dir[SD_PATH_MAX]; /* directory for default screenshots */
    int screenshot_quality;           /* JPEG quality, 1..100 */
    int png_compression;              /* PNG zlib level, 0..9 */
    int screenshot_max_width;         /* 0 = no limit */
    int screenshot_max_height;        /* 0 = no limit */
    char log_level[8];                /* debug, info, warn, error, off */
    char log_file[SD_PATH_MAX];       /* empty = stderr */
    int action_timeout_ms;            /* maximum duration of one action */
    int session_timeout_seconds;      /* hard session time limit */
    int session_idle_timeout_seconds; /* 0 = no idle limit */
    int max_actions;                  /* maximum actions per session */
    int max_text_length;              /* maximum bytes accepted by keyboard_type */
    int typing_delay_ms;              /* delay between typed characters */
    int mouse_drag_duration_ms;       /* default drag duration */
    bool allow_input;                 /* mouse and keyboard control */
    bool allow_window_control;        /* focus, move, resize, minimize, maximize */
    bool allow_close;                 /* window close */
    bool require_confirmation_close;  /* require confirm=true to close a window */
    bool virtual_cursor;              /* give the agent its own on-screen cursor */
    int virtual_cursor_idle_ms;       /* hide the agent cursor after this idle time (0 = never) */
    char cursor_asset[SD_PATH_MAX];   /* PNG image for the agent cursor arrow; empty = search default paths */
    char permission_keywords[1024];   /* comma-separated sensitive title keywords */
    char permission_policy[16];       /* "standard", "all_input" or "strict" */
    char permission_allow_windows[512]; /* comma-separated trusted title/class substrings */
    char permission_deny_windows[512];  /* comma-separated title/class substrings that always prompt */
    int permission_timeout_seconds;   /* 0 = wait for the user without a limit */
    char audit_log[SD_PATH_MAX];      /* JSONL audit log path; empty = off */
    bool allow_launch;                /* launch_app and open_url actions */
} sd_config_t;

void sd_config_defaults(sd_config_t *cfg);

/*
 * Set one configuration key from text. The value is validated and stored.
 * Returns SD_OK or SD_ERR with err set.
 */
int sd_config_set(sd_config_t *cfg, const char *key, const char *value, sd_error_t *err);

/*
 * Load configuration files into cfg.
 *
 * explicit_path != NULL: that file must exist and parse correctly.
 * explicit_path == NULL: /etc/fossdive/config.ini and the per-user
 *   $XDG_CONFIG_HOME/fossdive/config.ini (or ~/.config/fossdive/config.ini)
 *   are loaded when they exist. Missing default files are not an error.
 */
int sd_config_load(sd_config_t *cfg, const char *explicit_path, sd_error_t *err);

int sd_config_load_file(sd_config_t *cfg, const char *path, sd_error_t *err);

#endif /* FOSSDIVE_CONFIG_H */
