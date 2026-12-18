#include "cli.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

typedef struct cli_state {
    bool command_seen;
    char action[48];

    long long x;
    long long y;
    long long x2;
    long long y2;
    long long dx;
    long long dy;
    long long width;
    long long height;
    long long amount;
    bool has_amount;
    long long duration_ms;
    bool has_duration_option;

    char *string_arg; /* key, combo, window id */
    char *typed_text;
    char *button;
    bool has_button;
    bool has_button_option;
    char *direction;

    bool has_output;
    char *output;
    bool has_image_format;
    char *image_format;
    bool has_quality;
    long long quality;
    bool has_compression;
    long long compression;
    bool has_display;
    long long display;
    bool has_shot_window;
    char *shot_window;
    bool has_region;
    long long region_x;
    long long region_y;
    long long region_w;
    long long region_h;
    bool has_max_width;
    long long max_width;
    bool has_max_height;
    long long max_height;
    bool skip_unchanged;

    bool has_confirm;
    char *approval;
    bool has_approval;

    bool has_max_actions;
    long long max_actions;
    bool has_session_timeout;
    long long session_timeout;
    bool has_session_idle_timeout;
    long long session_idle_timeout;

    char *second_string;
    bool has_timeout_ms;
    long long timeout_ms;
    bool has_interval_ms;
    long long interval_ms;
    bool has_index;
    long long index;
    bool fullscreen;
} cli_state_t;

static void state_free(cli_state_t *state)
{
    free(state->string_arg);
    free(state->typed_text);
    free(state->button);
    free(state->direction);
    free(state->output);
    free(state->image_format);
    free(state->shot_window);
    free(state->approval);
    free(state->second_string);
    memset(state, 0, sizeof(*state));
}

void sd_cli_options_free(sd_cli_options_t *opts)
{
    if (opts == NULL) {
        return;
    }
    if (opts->params != NULL) {
        json_object_put(opts->params);
        opts->params = NULL;
    }
}

static void prescan_output_format(int argc, char **argv, sd_cli_options_t *opts)
{
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--json") == 0) {
            opts->json_output = true;
        } else if (strcmp(arg, "--human") == 0) {
            opts->json_output = false;
        } else if (strcmp(arg, "--output-format") == 0) {
            if (i + 1 < argc) {
                i++;
                if (strcmp(argv[i], "json") == 0) {
                    opts->json_output = true;
                } else if (strcmp(argv[i], "human") == 0 || strcmp(argv[i], "text") == 0) {
                    opts->json_output = false;
                }
            }
        } else if (strncmp(arg, "--output-format=", 16) == 0) {
            const char *value = arg + 16;
            if (strcmp(value, "json") == 0) {
                opts->json_output = true;
            } else if (strcmp(value, "human") == 0 || strcmp(value, "text") == 0) {
                opts->json_output = false;
            }
        }
    }
}

static int prescan_config_path(int argc, char **argv, const char **path_out, sd_error_t *err)
{
    *path_out = NULL;
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--config") == 0) {
            if (i + 1 >= argc) {
                sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Option --config requires a value.");
                return SD_ERR;
            }
            *path_out = argv[++i];
        } else if (strncmp(arg, "--config=", 9) == 0) {
            if (arg[9] == '\0') {
                sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Option --config requires a value.");
                return SD_ERR;
            }
            *path_out = arg + 9;
        }
    }
    return SD_OK;
}

static int begin_command(cli_state_t *state, sd_cli_options_t *opts, sd_cli_kind_t kind,
                         const char *action, sd_error_t *err)
{
    if (state->command_seen) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                     "Only one command can be specified per invocation.");
        return SD_ERR;
    }
    state->command_seen = true;
    (void)sd_strlcpy(state->action, action, sizeof(state->action));
    (void)sd_strlcpy(opts->action, action, sizeof(opts->action));
    opts->kind = kind;
    return SD_OK;
}

static void store_string(char **slot, const char *value)
{
    free(*slot);
    *slot = sd_strdup(value);
}

static const char *take_value(int *index, int argc, char **argv, bool has_inline,
                              const char *inline_val, const char *name, sd_error_t *err)
{
    if (has_inline) {
        return inline_val;
    }
    if (*index + 1 >= argc) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Option %s requires a value.", name);
        return NULL;
    }
    (*index)++;
    return argv[*index];
}

static const char *take_positional(int *index, int argc, char **argv, const char *name,
                                   sd_error_t *err)
{
    if (*index + 1 >= argc) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Option %s requires more arguments.", name);
        return NULL;
    }
    (*index)++;
    return argv[*index];
}

static bool take_optional_word(int *index, int argc, char **argv, const char **out)
{
    if (*index + 1 < argc && argv[*index + 1][0] != '-' && argv[*index + 1][0] != '\0') {
        (*index)++;
        *out = argv[*index];
        return true;
    }
    return false;
}

static int parse_int_value(const char *text, const char *option_name, long long *out,
                           sd_error_t *err)
{
    int value = 0;
    if (!sd_parse_int_strict(text, &value)) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Option %s requires an integer, got '%s'.",
                     option_name, text != NULL ? text : "");
        return SD_ERR;
    }
    *out = value;
    return SD_OK;
}

static int parse_int_range_value(const char *text, const char *option_name, int minimum,
                                 int maximum, long long *out, sd_error_t *err)
{
    int value = 0;
    if (!sd_parse_int_range(text, minimum, maximum, &value)) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                     "Option %s requires an integer between %d and %d, got '%s'.", option_name,
                     minimum, maximum, text != NULL ? text : "");
        return SD_ERR;
    }
    *out = value;
    return SD_OK;
}

static int parse_region_spec(const char *spec, long long out[4], sd_error_t *err)
{
    char *copy = sd_strdup(spec != NULL ? spec : "");
    char *parts[5];
    int count = 0;
    char *cursor = copy;
    for (;;) {
        if (count >= 5) {
            break;
        }
        parts[count++] = cursor;
        char *comma = strchr(cursor, ',');
        if (comma == NULL) {
            break;
        }
        *comma = '\0';
        cursor = comma + 1;
    }
    if (count != 4) {
        free(copy);
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                     "Option --region requires four comma-separated integers: X,Y,W,H.");
        return SD_ERR;
    }
    for (int i = 0; i < 4; i++) {
        int value = 0;
        if (!sd_parse_int_strict(parts[i], &value)) {
            free(copy);
            sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                         "Option --region requires four comma-separated integers: X,Y,W,H.");
            return SD_ERR;
        }
        out[i] = value;
    }
    free(copy);
    return SD_OK;
}

static int apply_config_override(sd_config_t *cfg, const char *key, const char *value,
                                 sd_error_t *err)
{
    sd_error_t local;
    sd_error_clear(&local);
    if (sd_config_set(cfg, key, value, &local) != SD_OK) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "%s", local.message);
        return SD_ERR;
    }
    return SD_OK;
}

static bool action_accepts_approval(const char *action)
{
    return strcmp(action, "mouse_click") == 0 || strcmp(action, "mouse_double_click") == 0 ||
           strcmp(action, "mouse_right_click") == 0 || strcmp(action, "mouse_press") == 0 ||
           strcmp(action, "mouse_scroll") == 0 || strcmp(action, "mouse_drag") == 0 ||
           strcmp(action, "keyboard_type") == 0 || strcmp(action, "keyboard_press") == 0 ||
           strcmp(action, "keyboard_hold") == 0 || strcmp(action, "keyboard_hotkey") == 0 ||
           strcmp(action, "screenshot") == 0 || strcmp(action, "window_focus") == 0 ||
           strcmp(action, "window_move") == 0 || strcmp(action, "window_resize") == 0 ||
           strcmp(action, "window_minimize") == 0 || strcmp(action, "window_maximize") == 0 ||
           strcmp(action, "window_restore") == 0 || strcmp(action, "window_fullscreen") == 0 ||
           strcmp(action, "window_close") == 0 || strcmp(action, "workspace_switch") == 0 ||
           strcmp(action, "window_move_to_workspace") == 0 ||
           strcmp(action, "clipboard_get") == 0 || strcmp(action, "clipboard_set") == 0 ||
           strcmp(action, "launch_app") == 0 || strcmp(action, "open_url") == 0;
}

static bool action_is_button_action(const char *action)
{
    return strcmp(action, "mouse_click") == 0 || strcmp(action, "mouse_double_click") == 0 ||
           strcmp(action, "mouse_press") == 0 || strcmp(action, "mouse_release") == 0 ||
           strcmp(action, "mouse_drag") == 0;
}

static json_object *build_params(const cli_state_t *state, sd_cli_options_t *opts)
{
    json_object *p = json_object_new_object();
    const char *action = state->action;

    if (strcmp(action, "screenshot") == 0) {
        if (state->has_output) {
            json_object_object_add(p, "output", sd_json_string(state->output));
        }
        if (state->has_image_format) {
            json_object_object_add(p, "image_format", sd_json_string(state->image_format));
        }
        if (state->has_quality) {
            json_object_object_add(p, "quality", json_object_new_int64(state->quality));
        }
        if (state->has_compression) {
            json_object_object_add(p, "compression", json_object_new_int64(state->compression));
        }
        if (state->has_display) {
            json_object_object_add(p, "display", json_object_new_int64(state->display));
        }
        if (state->has_shot_window) {
            json_object_object_add(p, "window", sd_json_string(state->shot_window));
        }
        if (state->has_region) {
            json_object *region = json_object_new_object();
            json_object_object_add(region, "x", json_object_new_int64(state->region_x));
            json_object_object_add(region, "y", json_object_new_int64(state->region_y));
            json_object_object_add(region, "width", json_object_new_int64(state->region_w));
            json_object_object_add(region, "height", json_object_new_int64(state->region_h));
            json_object_object_add(p, "region", region);
        }
        if (state->has_max_width) {
            json_object_object_add(p, "max_width", json_object_new_int64(state->max_width));
        }
        if (state->has_max_height) {
            json_object_object_add(p, "max_height", json_object_new_int64(state->max_height));
        }
        if (state->skip_unchanged) {
            json_object_object_add(p, "skip_if_unchanged", json_object_new_boolean(true));
        }
    } else if (strcmp(action, "mouse_move") == 0) {
        json_object_object_add(p, "x", json_object_new_int64(state->x));
        json_object_object_add(p, "y", json_object_new_int64(state->y));
    } else if (strcmp(action, "mouse_move_relative") == 0) {
        json_object_object_add(p, "dx", json_object_new_int64(state->dx));
        json_object_object_add(p, "dy", json_object_new_int64(state->dy));
    } else if (strcmp(action, "mouse_click") == 0 || strcmp(action, "mouse_double_click") == 0 ||
               strcmp(action, "mouse_press") == 0 || strcmp(action, "mouse_release") == 0) {
        if (state->has_button) {
            json_object_object_add(p, "button", sd_json_string(state->button));
        }
    } else if (strcmp(action, "mouse_scroll") == 0) {
        json_object_object_add(p, "direction", sd_json_string(state->direction));
        if (state->has_amount) {
            json_object_object_add(p, "amount", json_object_new_int64(state->amount));
        }
    } else if (strcmp(action, "mouse_drag") == 0) {
        json_object_object_add(p, "x1", json_object_new_int64(state->x));
        json_object_object_add(p, "y1", json_object_new_int64(state->y));
        json_object_object_add(p, "x2", json_object_new_int64(state->x2));
        json_object_object_add(p, "y2", json_object_new_int64(state->y2));
        if (state->has_button) {
            json_object_object_add(p, "button", sd_json_string(state->button));
        }
        if (state->has_duration_option) {
            json_object_object_add(p, "duration_ms", json_object_new_int64(state->duration_ms));
        }
    } else if (strcmp(action, "keyboard_type") == 0) {
        /* Keep raw bytes: validation must reject invalid UTF-8 and control bytes itself. */
        json_object_object_add(p, "text", json_object_new_string(state->typed_text != NULL ? state->typed_text : ""));
    } else if (strcmp(action, "keyboard_press") == 0 || strcmp(action, "keyboard_hold") == 0 ||
               strcmp(action, "keyboard_release") == 0) {
        json_object_object_add(p, "key", sd_json_string(state->string_arg));
    } else if (strcmp(action, "keyboard_hotkey") == 0) {
        json_object_object_add(p, "combo", sd_json_string(state->string_arg));
    } else if (strcmp(action, "window_info") == 0 || strcmp(action, "window_focus") == 0 ||
               strcmp(action, "window_minimize") == 0 || strcmp(action, "window_maximize") == 0 ||
               strcmp(action, "window_restore") == 0 || strcmp(action, "window_fullscreen") == 0 ||
               strcmp(action, "window_close") == 0) {
        json_object_object_add(p, "window_id", sd_json_string(state->string_arg));
        if (strcmp(action, "window_close") == 0 && opts->confirm) {
            json_object_object_add(p, "confirm", json_object_new_boolean(true));
        }
        if (strcmp(action, "window_fullscreen") == 0) {
            json_object_object_add(p, "fullscreen", json_object_new_boolean(state->fullscreen));
        }
    } else if (strcmp(action, "window_move") == 0) {
        json_object_object_add(p, "window_id", sd_json_string(state->string_arg));
        json_object_object_add(p, "x", json_object_new_int64(state->x));
        json_object_object_add(p, "y", json_object_new_int64(state->y));
    } else if (strcmp(action, "window_resize") == 0) {
        json_object_object_add(p, "window_id", sd_json_string(state->string_arg));
        json_object_object_add(p, "width", json_object_new_int64(state->width));
        json_object_object_add(p, "height", json_object_new_int64(state->height));
    } else if (strcmp(action, "window_move_to_workspace") == 0) {
        json_object_object_add(p, "window_id", sd_json_string(state->string_arg));
        json_object_object_add(p, "index", json_object_new_int64(state->index));
    } else if (strcmp(action, "workspace_switch") == 0) {
        json_object_object_add(p, "index", json_object_new_int64(state->index));
    } else if (strcmp(action, "clipboard_set") == 0) {
        json_object_object_add(p, "text",
                               json_object_new_string(state->typed_text != NULL ? state->typed_text : ""));
    } else if (strcmp(action, "wait_for_window") == 0) {
        if (state->string_arg != NULL && state->string_arg[0] != '\0') {
            json_object_object_add(p, "title", sd_json_string(state->string_arg));
        }
        if (state->second_string != NULL && state->second_string[0] != '\0') {
            json_object_object_add(p, "class", sd_json_string(state->second_string));
        }
        if (state->has_timeout_ms) {
            json_object_object_add(p, "timeout_ms", json_object_new_int64(state->timeout_ms));
        }
        if (state->has_interval_ms) {
            json_object_object_add(p, "interval_ms", json_object_new_int64(state->interval_ms));
        }
    } else if (strcmp(action, "wait_for_screen_change") == 0) {
        if (state->has_region) {
            json_object *region = json_object_new_object();
            json_object_object_add(region, "x", json_object_new_int64(state->region_x));
            json_object_object_add(region, "y", json_object_new_int64(state->region_y));
            json_object_object_add(region, "width", json_object_new_int64(state->region_w));
            json_object_object_add(region, "height", json_object_new_int64(state->region_h));
            json_object_object_add(p, "region", region);
        }
        if (state->has_timeout_ms) {
            json_object_object_add(p, "timeout_ms", json_object_new_int64(state->timeout_ms));
        }
        if (state->has_interval_ms) {
            json_object_object_add(p, "interval_ms", json_object_new_int64(state->interval_ms));
        }
    } else if (strcmp(action, "launch_app") == 0) {
        json_object_object_add(p, "command", sd_json_string(state->string_arg));
    } else if (strcmp(action, "open_url") == 0) {
        json_object_object_add(p, "url", sd_json_string(state->string_arg));
    } else if (strcmp(action, "request_permission") == 0) {
        json_object_object_add(p, "reason", sd_json_string(state->string_arg));
    }
    if (state->has_approval) {
        json_object_object_add(p, "approval", sd_json_string(state->approval));
    }
    return p;
}

int sd_cli_parse(int argc, char **argv, sd_cli_options_t *opts, sd_error_t *err)
{
    memset(opts, 0, sizeof(*opts));
    sd_config_defaults(&opts->config);
    opts->kind = SD_CLI_ACTION;
    prescan_output_format(argc, argv, opts);

    bool want_help = false;
    bool want_version = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            want_help = true;
        } else if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-V") == 0) {
            want_version = true;
        }
    }
    if (want_help) {
        opts->kind = SD_CLI_HELP;
        return SD_OK;
    }
    if (want_version) {
        opts->kind = SD_CLI_VERSION;
        return SD_OK;
    }

    const char *config_path = NULL;
    if (prescan_config_path(argc, argv, &config_path, err) != SD_OK) {
        return SD_ERR;
    }
    if (sd_config_load(&opts->config, config_path, err) != SD_OK) {
        return SD_ERR;
    }

    cli_state_t state;
    memset(&state, 0, sizeof(state));

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        const char *name = arg;
        const char *inline_val = NULL;
        bool has_inline = false;
        char name_buf[96];

        if (arg[0] != '-') {
            sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Unexpected argument: '%s'.", arg);
            goto fail;
        }
        if (strncmp(arg, "--", 2) == 0) {
            const char *equals = strchr(arg, '=');
            if (equals != NULL) {
                size_t name_len = (size_t)(equals - arg);
                if (name_len >= sizeof(name_buf)) {
                    sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Unknown option.");
                    goto fail;
                }
                memcpy(name_buf, arg, name_len);
                name_buf[name_len] = '\0';
                name = name_buf;
                inline_val = equals + 1;
                has_inline = true;
            }
        }

#define NO_INLINE()                                                                                \
    do {                                                                                           \
        if (has_inline) {                                                                          \
            sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Option %s does not take a value.",      \
                         name);                                                                    \
            goto fail;                                                                             \
        }                                                                                          \
    } while (0)

#define REQUIRE_NO_INLINE_ARGS()                                                                   \
    do {                                                                                           \
        if (has_inline) {                                                                          \
            sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,                                          \
                         "Option %s needs separate arguments; do not use '='.", name);             \
            goto fail;                                                                             \
        }                                                                                          \
    } while (0)

        /* ---------------------------- General options ---------------------------- */
        if (strcmp(name, "--help") == 0 || strcmp(name, "-h") == 0) {
            opts->kind = SD_CLI_HELP;
            state_free(&state);
            return SD_OK;
        } else if (strcmp(name, "--version") == 0 || strcmp(name, "-V") == 0) {
            opts->kind = SD_CLI_VERSION;
            state_free(&state);
            return SD_OK;
        } else if (strcmp(name, "--config") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            /* The configuration path was already loaded before parsing. */
        } else if (strcmp(name, "--output-format") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            if (strcmp(value, "json") == 0) {
                opts->json_output = true;
            } else if (strcmp(value, "human") == 0 || strcmp(value, "text") == 0) {
                opts->json_output = false;
            } else {
                sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                             "Invalid output format '%s'. Use json or human.", value);
                goto fail;
            }
        } else if (strcmp(name, "--json") == 0) {
            NO_INLINE();
            opts->json_output = true;
        } else if (strcmp(name, "--human") == 0) {
            NO_INLINE();
            opts->json_output = false;
        } else if (strcmp(name, "--backend") == 0 || strcmp(name, "--log-level") == 0 ||
                   strcmp(name, "--log-file") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            const char *key = strcmp(name, "--backend") == 0
                                  ? "backend"
                                  : (strcmp(name, "--log-level") == 0 ? "log_level" : "log_file");
            if (apply_config_override(&opts->config, key, value, err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--confirm") == 0 || strcmp(name, "--yes") == 0) {
            NO_INLINE();
            state.has_confirm = true;
            opts->confirm = true;
        } else if (strcmp(name, "--virtual-cursor") == 0) {
            NO_INLINE();
            if (apply_config_override(&opts->config, "virtual_cursor", "true", err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--no-virtual-cursor") == 0) {
            NO_INLINE();
            if (apply_config_override(&opts->config, "virtual_cursor", "false", err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--approval") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            store_string(&state.approval, value);
            state.has_approval = true;
        } else if (strcmp(name, "--request-permission") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            if (begin_command(&state, opts, SD_CLI_ACTION, "request_permission", err) != SD_OK) {
                goto fail;
            }
            store_string(&state.string_arg, value);
        } else if (strcmp(name, "--clipboard-get") == 0) {
            NO_INLINE();
            if (begin_command(&state, opts, SD_CLI_ACTION, "clipboard_get", err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--clipboard-set") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            if (begin_command(&state, opts, SD_CLI_ACTION, "clipboard_set", err) != SD_OK) {
                goto fail;
            }
            store_string(&state.typed_text, value);
        } else if (strcmp(name, "--wait-window") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            if (begin_command(&state, opts, SD_CLI_ACTION, "wait_for_window", err) != SD_OK) {
                goto fail;
            }
            store_string(&state.string_arg, value);
        } else if (strcmp(name, "--wait-class") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            store_string(&state.second_string, value);
        } else if (strcmp(name, "--wait-screen-change") == 0) {
            NO_INLINE();
            if (begin_command(&state, opts, SD_CLI_ACTION, "wait_for_screen_change", err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--timeout-ms") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL ||
                parse_int_range_value(value, name, 1, 600000, &state.timeout_ms, err) != SD_OK) {
                goto fail;
            }
            state.has_timeout_ms = true;
        } else if (strcmp(name, "--interval-ms") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL ||
                parse_int_range_value(value, name, 10, 5000, &state.interval_ms, err) != SD_OK) {
                goto fail;
            }
            state.has_interval_ms = true;
        } else if (strcmp(name, "--launch-app") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            if (begin_command(&state, opts, SD_CLI_ACTION, "launch_app", err) != SD_OK) {
                goto fail;
            }
            store_string(&state.string_arg, value);
        } else if (strcmp(name, "--open-url") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            if (begin_command(&state, opts, SD_CLI_ACTION, "open_url", err) != SD_OK) {
                goto fail;
            }
            store_string(&state.string_arg, value);

        /* ------------------------------ Session options ------------------------- */
        } else if (strcmp(name, "--session") == 0) {
            NO_INLINE();
            if (begin_command(&state, opts, SD_CLI_SESSION, "session", err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--max-actions") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL || parse_int_range_value(value, name, 1, 1000000, &state.max_actions, err) != SD_OK) {
                goto fail;
            }
            state.has_max_actions = true;
        } else if (strcmp(name, "--session-timeout") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL || parse_int_range_value(value, name, 1, 604800, &state.session_timeout, err) != SD_OK) {
                goto fail;
            }
            state.has_session_timeout = true;
        } else if (strcmp(name, "--session-idle-timeout") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL || parse_int_range_value(value, name, 0, 604800, &state.session_idle_timeout, err) != SD_OK) {
                goto fail;
            }
            state.has_session_idle_timeout = true;
        } else if (strcmp(name, "--status") == 0) {
            NO_INLINE();
            if (begin_command(&state, opts, SD_CLI_STATUS, "status", err) != SD_OK) {
                goto fail;
            }

        /* ------------------------------ Screen options --------------------------- */
        } else if (strcmp(name, "--screen-info") == 0 || strcmp(name, "--displays") == 0) {
            NO_INLINE();
            const char *action = strcmp(name, "--screen-info") == 0 ? "screen_info" : "displays";
            if (begin_command(&state, opts, SD_CLI_ACTION, action, err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--screenshot") == 0) {
            NO_INLINE();
            if (begin_command(&state, opts, SD_CLI_ACTION, "screenshot", err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--output") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            store_string(&state.output, value);
            state.has_output = true;
        } else if (strcmp(name, "--image-format") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            store_string(&state.image_format, value);
            state.has_image_format = true;
        } else if (strcmp(name, "--quality") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL || parse_int_value(value, name, &state.quality, err) != SD_OK) {
                goto fail;
            }
            state.has_quality = true;
        } else if (strcmp(name, "--compression") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL || parse_int_value(value, name, &state.compression, err) != SD_OK) {
                goto fail;
            }
            state.has_compression = true;
        } else if (strcmp(name, "--display") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL || parse_int_value(value, name, &state.display, err) != SD_OK) {
                goto fail;
            }
            state.has_display = true;
        } else if (strcmp(name, "--window") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            store_string(&state.shot_window, value);
            state.has_shot_window = true;
        } else if (strcmp(name, "--region") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            long long parts[4];
            if (parse_region_spec(value, parts, err) != SD_OK) {
                goto fail;
            }
            state.region_x = parts[0];
            state.region_y = parts[1];
            state.region_w = parts[2];
            state.region_h = parts[3];
            state.has_region = true;
        } else if (strcmp(name, "--max-width") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL || parse_int_value(value, name, &state.max_width, err) != SD_OK) {
                goto fail;
            }
            state.has_max_width = true;
        } else if (strcmp(name, "--max-height") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL || parse_int_value(value, name, &state.max_height, err) != SD_OK) {
                goto fail;
            }
            state.has_max_height = true;
        } else if (strcmp(name, "--skip-unchanged") == 0) {
            NO_INLINE();
            state.skip_unchanged = true;

        /* ------------------------------- Mouse commands ------------------------- */
        } else if (strcmp(name, "--cursor-position") == 0) {
            NO_INLINE();
            if (begin_command(&state, opts, SD_CLI_ACTION, "cursor_position", err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--mouse-move") == 0) {
            REQUIRE_NO_INLINE_ARGS();
            if (begin_command(&state, opts, SD_CLI_ACTION, "mouse_move", err) != SD_OK) {
                goto fail;
            }
            const char *vx = take_positional(&i, argc, argv, name, err);
            if (vx == NULL) {
                goto fail;
            }
            const char *vy = take_positional(&i, argc, argv, name, err);
            if (vy == NULL || parse_int_value(vx, name, &state.x, err) != SD_OK ||
                parse_int_value(vy, name, &state.y, err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--mouse-move-relative") == 0) {
            REQUIRE_NO_INLINE_ARGS();
            if (begin_command(&state, opts, SD_CLI_ACTION, "mouse_move_relative", err) != SD_OK) {
                goto fail;
            }
            const char *vx = take_positional(&i, argc, argv, name, err);
            if (vx == NULL) {
                goto fail;
            }
            const char *vy = take_positional(&i, argc, argv, name, err);
            if (vy == NULL || parse_int_value(vx, name, &state.dx, err) != SD_OK ||
                parse_int_value(vy, name, &state.dy, err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--mouse-click") == 0 || strcmp(name, "--mouse-double-click") == 0) {
            NO_INLINE();
            bool double_click = strcmp(name, "--mouse-double-click") == 0;
            if (begin_command(&state, opts, SD_CLI_ACTION,
                              double_click ? "mouse_double_click" : "mouse_click", err) != SD_OK) {
                goto fail;
            }
            const char *word = NULL;
            if (take_optional_word(&i, argc, argv, &word)) {
                if (state.has_button_option) {
                    sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                                 "Mouse button was specified more than once.");
                    goto fail;
                }
                store_string(&state.button, word);
                state.has_button = true;
            }
        } else if (strcmp(name, "--mouse-right-click") == 0) {
            NO_INLINE();
            if (begin_command(&state, opts, SD_CLI_ACTION, "mouse_right_click", err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--mouse-scroll") == 0) {
            REQUIRE_NO_INLINE_ARGS();
            if (begin_command(&state, opts, SD_CLI_ACTION, "mouse_scroll", err) != SD_OK) {
                goto fail;
            }
            const char *direction = take_positional(&i, argc, argv, name, err);
            if (direction == NULL) {
                goto fail;
            }
            store_string(&state.direction, direction);
            const char *word = NULL;
            if (take_optional_word(&i, argc, argv, &word)) {
                if (parse_int_value(word, name, &state.amount, err) != SD_OK) {
                    goto fail;
                }
                state.has_amount = true;
            }
        } else if (strcmp(name, "--mouse-drag") == 0) {
            REQUIRE_NO_INLINE_ARGS();
            if (begin_command(&state, opts, SD_CLI_ACTION, "mouse_drag", err) != SD_OK) {
                goto fail;
            }
            const char *values[4];
            for (int k = 0; k < 4; k++) {
                values[k] = take_positional(&i, argc, argv, name, err);
                if (values[k] == NULL) {
                    goto fail;
                }
            }
            if (parse_int_value(values[0], name, &state.x, err) != SD_OK ||
                parse_int_value(values[1], name, &state.y, err) != SD_OK ||
                parse_int_value(values[2], name, &state.x2, err) != SD_OK ||
                parse_int_value(values[3], name, &state.y2, err) != SD_OK) {
                goto fail;
            }
            const char *word = NULL;
            if (take_optional_word(&i, argc, argv, &word)) {
                if (state.has_button_option) {
                    sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                                 "Mouse button was specified more than once.");
                    goto fail;
                }
                store_string(&state.button, word);
                state.has_button = true;
            }
        } else if (strcmp(name, "--mouse-press") == 0 || strcmp(name, "--mouse-release") == 0) {
            NO_INLINE();
            bool press = strcmp(name, "--mouse-press") == 0;
            if (begin_command(&state, opts, SD_CLI_ACTION,
                              press ? "mouse_press" : "mouse_release", err) != SD_OK) {
                goto fail;
            }
            const char *word = NULL;
            if (take_optional_word(&i, argc, argv, &word)) {
                if (state.has_button_option) {
                    sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                                 "Mouse button was specified more than once.");
                    goto fail;
                }
                store_string(&state.button, word);
                state.has_button = true;
            }
        } else if (strcmp(name, "--button") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            if (state.has_button) {
                sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                             "Mouse button was specified more than once.");
                goto fail;
            }
            store_string(&state.button, value);
            state.has_button = true;
            state.has_button_option = true;
        } else if (strcmp(name, "--duration-ms") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL || parse_int_value(value, name, &state.duration_ms, err) != SD_OK) {
                goto fail;
            }
            state.has_duration_option = true;

        /* ----------------------------- Keyboard commands ------------------------ */
        } else if (strcmp(name, "--keyboard-type") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            if (begin_command(&state, opts, SD_CLI_ACTION, "keyboard_type", err) != SD_OK) {
                goto fail;
            }
            store_string(&state.typed_text, value);
        } else if (strcmp(name, "--keyboard-press") == 0 || strcmp(name, "--keyboard-hold") == 0 ||
                   strcmp(name, "--keyboard-release") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            const char *action = strcmp(name, "--keyboard-press") == 0
                                     ? "keyboard_press"
                                     : (strcmp(name, "--keyboard-hold") == 0 ? "keyboard_hold"
                                                                             : "keyboard_release");
            if (begin_command(&state, opts, SD_CLI_ACTION, action, err) != SD_OK) {
                goto fail;
            }
            store_string(&state.string_arg, value);
        } else if (strcmp(name, "--keyboard-hotkey") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            if (begin_command(&state, opts, SD_CLI_ACTION, "keyboard_hotkey", err) != SD_OK) {
                goto fail;
            }
            store_string(&state.string_arg, value);

        /* ------------------------------ Window commands ------------------------- */
        } else if (strcmp(name, "--windows") == 0) {
            NO_INLINE();
            if (begin_command(&state, opts, SD_CLI_ACTION, "windows", err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--active-window") == 0) {
            NO_INLINE();
            if (begin_command(&state, opts, SD_CLI_ACTION, "active_window", err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--window-info") == 0 || strcmp(name, "--window-focus") == 0 ||
                   strcmp(name, "--window-minimize") == 0 || strcmp(name, "--window-maximize") == 0 ||
                   strcmp(name, "--window-restore") == 0 || strcmp(name, "--window-fullscreen") == 0 ||
                   strcmp(name, "--window-unfullscreen") == 0 || strcmp(name, "--window-close") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL) {
                goto fail;
            }
            const char *action = "window_info";
            if (strcmp(name, "--window-focus") == 0) {
                action = "window_focus";
            } else if (strcmp(name, "--window-minimize") == 0) {
                action = "window_minimize";
            } else if (strcmp(name, "--window-maximize") == 0) {
                action = "window_maximize";
            } else if (strcmp(name, "--window-restore") == 0) {
                action = "window_restore";
            } else if (strcmp(name, "--window-fullscreen") == 0) {
                action = "window_fullscreen";
                state.fullscreen = true;
            } else if (strcmp(name, "--window-unfullscreen") == 0) {
                action = "window_fullscreen";
                state.fullscreen = false;
            } else if (strcmp(name, "--window-close") == 0) {
                action = "window_close";
            }
            if (begin_command(&state, opts, SD_CLI_ACTION, action, err) != SD_OK) {
                goto fail;
            }
            store_string(&state.string_arg, value);
        } else if (strcmp(name, "--window-move") == 0 || strcmp(name, "--window-resize") == 0) {
            REQUIRE_NO_INLINE_ARGS();
            bool move = strcmp(name, "--window-move") == 0;
            if (begin_command(&state, opts, SD_CLI_ACTION, move ? "window_move" : "window_resize",
                              err) != SD_OK) {
                goto fail;
            }
            const char *id_text = take_positional(&i, argc, argv, name, err);
            if (id_text == NULL) {
                goto fail;
            }
            store_string(&state.string_arg, id_text);
            const char *v1 = take_positional(&i, argc, argv, name, err);
            if (v1 == NULL) {
                goto fail;
            }
            const char *v2 = take_positional(&i, argc, argv, name, err);
            if (v2 == NULL) {
                goto fail;
            }
            if (move) {
                if (parse_int_value(v1, name, &state.x, err) != SD_OK ||
                    parse_int_value(v2, name, &state.y, err) != SD_OK) {
                    goto fail;
                }
            } else {
                if (parse_int_value(v1, name, &state.width, err) != SD_OK ||
                    parse_int_value(v2, name, &state.height, err) != SD_OK) {
                    goto fail;
                }
            }
        } else if (strcmp(name, "--window-move-to-workspace") == 0) {
            REQUIRE_NO_INLINE_ARGS();
            if (begin_command(&state, opts, SD_CLI_ACTION, "window_move_to_workspace", err) !=
                SD_OK) {
                goto fail;
            }
            const char *id_text = take_positional(&i, argc, argv, name, err);
            if (id_text == NULL) {
                goto fail;
            }
            store_string(&state.string_arg, id_text);
            const char *index_text = take_positional(&i, argc, argv, name, err);
            if (index_text == NULL ||
                parse_int_value(index_text, name, &state.index, err) != SD_OK) {
                goto fail;
            }
            state.has_index = true;
        } else if (strcmp(name, "--workspaces") == 0) {
            NO_INLINE();
            if (begin_command(&state, opts, SD_CLI_ACTION, "workspaces", err) != SD_OK) {
                goto fail;
            }
        } else if (strcmp(name, "--workspace-switch") == 0) {
            const char *value = take_value(&i, argc, argv, has_inline, inline_val, name, err);
            if (value == NULL || parse_int_value(value, name, &state.index, err) != SD_OK) {
                goto fail;
            }
            state.has_index = true;
            if (begin_command(&state, opts, SD_CLI_ACTION, "workspace_switch", err) != SD_OK) {
                goto fail;
            }
        } else {
            sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                         "Unknown option '%s'. Run 'fossdive --help' for usage.", arg);
            goto fail;
        }
#undef NO_INLINE
#undef REQUIRE_NO_INLINE_ARGS
    }

    if (!state.command_seen) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                     "No command specified. Run 'fossdive --help' for usage.");
        goto fail;
    }

    if ((state.has_max_actions || state.has_session_timeout || state.has_session_idle_timeout) &&
        opts->kind != SD_CLI_SESSION) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                     "Session limit options are only valid with --session.");
        goto fail;
    }

    bool is_action = opts->kind == SD_CLI_ACTION;
    const char *action = state.action;
    bool is_screenshot = is_action && strcmp(action, "screenshot") == 0;
    bool is_wait_screen = is_action && strcmp(action, "wait_for_screen_change") == 0;
    bool is_wait_window = is_action && strcmp(action, "wait_for_window") == 0;
    if (!is_screenshot &&
        (state.has_output || state.has_image_format || state.has_quality ||
         state.has_compression || state.has_display || state.has_shot_window ||
         state.has_max_width || state.has_max_height || state.skip_unchanged)) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                     "Screenshot options (--output, --image-format, --quality, --compression, "
                     "--display, --window, --max-width, --max-height, --skip-unchanged) "
                     "are only valid with --screenshot.");
        goto fail;
    }
    if (state.has_region && !is_screenshot && !is_wait_screen) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                     "--region is only valid with --screenshot or --wait-screen-change.");
        goto fail;
    }
    if ((state.has_timeout_ms || state.has_interval_ms) && !is_wait_screen && !is_wait_window) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                     "--timeout-ms and --interval-ms are only valid with --wait-window or "
                     "--wait-screen-change.");
        goto fail;
    }
    if (state.second_string != NULL && !is_wait_window) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                     "--wait-class is only valid with --wait-window.");
        goto fail;
    }
    if (!is_action || !action_is_button_action(action)) {
        if (state.has_button) {
            sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                         "--button is only valid with mouse click, double-click, press, release or "
                         "drag commands.");
            goto fail;
        }
    }
    if (state.has_duration_option && !(is_action && strcmp(action, "mouse_drag") == 0)) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                     "--duration-ms is only valid with --mouse-drag.");
        goto fail;
    }
    if (state.has_confirm && !(is_action && strcmp(action, "window_close") == 0)) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "--confirm is only valid with --window-close.");
        goto fail;
    }
    if (state.has_approval && !(is_action && action_accepts_approval(action))) {
                    sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS,
                         "--approval is only valid with input, window, workspace, clipboard, "
                         "screenshot, launch or open-url commands.");
        goto fail;
    }

    if (opts->kind == SD_CLI_SESSION) {
        opts->session.max_actions = state.has_max_actions ? (int)state.max_actions
                                                          : opts->config.max_actions;
        opts->session.timeout_seconds = state.has_session_timeout
                                            ? (int)state.session_timeout
                                            : opts->config.session_timeout_seconds;
        opts->session.idle_timeout_seconds =
            state.has_session_idle_timeout ? (int)state.session_idle_timeout
                                           : opts->config.session_idle_timeout_seconds;
        state_free(&state);
        return SD_OK;
    }
    if (opts->kind == SD_CLI_STATUS) {
        state_free(&state);
        return SD_OK;
    }

    opts->params = build_params(&state, opts);
    state_free(&state);
    return SD_OK;

fail:
    state_free(&state);
    return SD_ERR;
}
