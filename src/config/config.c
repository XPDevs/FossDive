#include "fossdive/config.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "internal.h"

static int config_set_error(sd_error_t *err, const char *key, const char *value)
{
    sd_error_set(err, SD_ECODE_CONFIG_ERROR, "Invalid value for configuration key '%s': '%s'", key,
                 value != NULL ? value : "");
    return SD_ERR;
}

static int parse_bool_value(const char *value, bool *out)
{
    if (sd_strcasecmp_ascii(value, "true") == 0 || sd_strcasecmp_ascii(value, "yes") == 0 ||
        sd_strcasecmp_ascii(value, "on") == 0 || strcmp(value, "1") == 0) {
        *out = true;
        return SD_OK;
    }
    if (sd_strcasecmp_ascii(value, "false") == 0 || sd_strcasecmp_ascii(value, "no") == 0 ||
        sd_strcasecmp_ascii(value, "off") == 0 || strcmp(value, "0") == 0) {
        *out = false;
        return SD_OK;
    }
    return SD_ERR;
}

void sd_config_defaults(sd_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    (void)sd_strlcpy(cfg->backend, "auto", sizeof(cfg->backend));
    (void)sd_strlcpy(cfg->screenshot_format, "png", sizeof(cfg->screenshot_format));
    (void)sd_strlcpy(cfg->screenshot_dir, "/tmp/fossdive", sizeof(cfg->screenshot_dir));
    cfg->screenshot_quality = 85;
    cfg->png_compression = 6;
    cfg->screenshot_max_width = 0;
    cfg->screenshot_max_height = 0;
    (void)sd_strlcpy(cfg->log_level, "info", sizeof(cfg->log_level));
    cfg->log_file[0] = '\0';
    cfg->action_timeout_ms = SD_DEFAULT_ACTION_TIMEOUT_MS;
    cfg->session_timeout_seconds = SD_DEFAULT_SESSION_TIMEOUT;
    cfg->session_idle_timeout_seconds = 0;
    cfg->max_actions = SD_DEFAULT_MAX_ACTIONS;
    cfg->max_text_length = SD_DEFAULT_MAX_TEXT_LENGTH;
    cfg->typing_delay_ms = SD_TYPING_DELAY_MS;
    cfg->mouse_drag_duration_ms = SD_DRAG_DURATION_MS;
    cfg->allow_input = true;
    cfg->allow_window_control = true;
    cfg->allow_close = true;
    cfg->require_confirmation_close = true;
    cfg->virtual_cursor = false;
    cfg->virtual_cursor_idle_ms = 6000;
    cfg->cursor_asset[0] = '\0';
    (void)sd_strlcpy(cfg->permission_keywords,
                     "pay,payment,checkout,purchase,buy now,place order,submit order,send email,"
                     "send message,send,delete,remove,transfer,donate,confirm payment,log out,"
                     "sign out,unsubscribe",
                     sizeof(cfg->permission_keywords));
    (void)sd_strlcpy(cfg->permission_policy, "standard", sizeof(cfg->permission_policy));
    cfg->permission_allow_windows[0] = '\0';
    cfg->permission_deny_windows[0] = '\0';
    cfg->permission_timeout_seconds = 120;
    cfg->audit_log[0] = '\0';
    cfg->allow_launch = true;
}

int sd_config_set(sd_config_t *cfg, const char *key, const char *value, sd_error_t *err)
{
    if (cfg == NULL || key == NULL || value == NULL) {
        sd_error_set(err, SD_ECODE_CONFIG_ERROR, "Missing configuration key or value.");
        return SD_ERR;
    }

    char buffer[SD_PATH_MAX];
    if (strlen(value) >= sizeof(buffer)) {
        return config_set_error(err, key, "<too long>");
    }
    (void)sd_strlcpy(buffer, value, sizeof(buffer));
    sd_trim(buffer);

    int number = 0;
    bool flag = false;

    if (strcmp(key, "backend") == 0) {
        if (strcmp(buffer, "auto") != 0 && strcmp(buffer, "x11") != 0 &&
            strcmp(buffer, "wayland") != 0) {
            return config_set_error(err, key, buffer);
        }
        (void)sd_strlcpy(cfg->backend, buffer, sizeof(cfg->backend));
    } else if (strcmp(key, "screenshot_format") == 0) {
        if (sd_strcasecmp_ascii(buffer, "png") == 0) {
            (void)sd_strlcpy(cfg->screenshot_format, "png", sizeof(cfg->screenshot_format));
        } else if (sd_strcasecmp_ascii(buffer, "jpeg") == 0 || sd_strcasecmp_ascii(buffer, "jpg") == 0) {
            (void)sd_strlcpy(cfg->screenshot_format, "jpeg", sizeof(cfg->screenshot_format));
        } else {
            return config_set_error(err, key, buffer);
        }
    } else if (strcmp(key, "screenshot_dir") == 0) {
        if (buffer[0] == '\0') {
            return config_set_error(err, key, buffer);
        }
        (void)sd_strlcpy(cfg->screenshot_dir, buffer, sizeof(cfg->screenshot_dir));
    } else if (strcmp(key, "screenshot_quality") == 0) {
        if (!sd_parse_int_range(buffer, 1, 100, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->screenshot_quality = number;
    } else if (strcmp(key, "png_compression") == 0) {
        if (!sd_parse_int_range(buffer, 0, 9, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->png_compression = number;
    } else if (strcmp(key, "screenshot_max_width") == 0) {
        if (!sd_parse_int_range(buffer, 0, 16384, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->screenshot_max_width = number;
    } else if (strcmp(key, "screenshot_max_height") == 0) {
        if (!sd_parse_int_range(buffer, 0, 16384, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->screenshot_max_height = number;
    } else if (strcmp(key, "log_level") == 0) {
        sd_log_level_t level;
        if (sd_log_level_from_string(buffer, &level) != SD_OK) {
            return config_set_error(err, key, buffer);
        }
        (void)sd_strlcpy(cfg->log_level, sd_log_level_to_string(level), sizeof(cfg->log_level));
    } else if (strcmp(key, "log_file") == 0) {
        (void)sd_strlcpy(cfg->log_file, buffer, sizeof(cfg->log_file));
    } else if (strcmp(key, "action_timeout_ms") == 0) {
        if (!sd_parse_int_range(buffer, 100, 600000, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->action_timeout_ms = number;
    } else if (strcmp(key, "session_timeout_seconds") == 0) {
        if (!sd_parse_int_range(buffer, 1, 604800, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->session_timeout_seconds = number;
    } else if (strcmp(key, "session_idle_timeout_seconds") == 0) {
        if (!sd_parse_int_range(buffer, 0, 604800, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->session_idle_timeout_seconds = number;
    } else if (strcmp(key, "max_actions") == 0) {
        if (!sd_parse_int_range(buffer, 1, 1000000, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->max_actions = number;
    } else if (strcmp(key, "max_text_length") == 0) {
        if (!sd_parse_int_range(buffer, 1, 65536, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->max_text_length = number;
    } else if (strcmp(key, "typing_delay_ms") == 0) {
        if (!sd_parse_int_range(buffer, 0, 1000, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->typing_delay_ms = number;
    } else if (strcmp(key, "mouse_drag_duration_ms") == 0) {
        if (!sd_parse_int_range(buffer, 0, 600000, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->mouse_drag_duration_ms = number;
    } else if (strcmp(key, "allow_input") == 0) {
        if (parse_bool_value(buffer, &flag) != SD_OK) {
            return config_set_error(err, key, buffer);
        }
        cfg->allow_input = flag;
    } else if (strcmp(key, "allow_window_control") == 0) {
        if (parse_bool_value(buffer, &flag) != SD_OK) {
            return config_set_error(err, key, buffer);
        }
        cfg->allow_window_control = flag;
    } else if (strcmp(key, "allow_close") == 0) {
        if (parse_bool_value(buffer, &flag) != SD_OK) {
            return config_set_error(err, key, buffer);
        }
        cfg->allow_close = flag;
    } else if (strcmp(key, "require_confirmation_close") == 0) {
        if (parse_bool_value(buffer, &flag) != SD_OK) {
            return config_set_error(err, key, buffer);
        }
        cfg->require_confirmation_close = flag;
    } else if (strcmp(key, "virtual_cursor") == 0) {
        if (parse_bool_value(buffer, &flag) != SD_OK) {
            return config_set_error(err, key, buffer);
        }
        cfg->virtual_cursor = flag;
    } else if (strcmp(key, "virtual_cursor_idle_ms") == 0) {
        if (!sd_parse_int_range(buffer, 0, 3600000, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->virtual_cursor_idle_ms = number;
    } else if (strcmp(key, "cursor_asset") == 0) {
        (void)sd_strlcpy(cfg->cursor_asset, buffer, sizeof(cfg->cursor_asset));
    } else if (strcmp(key, "permission_keywords") == 0) {
        (void)sd_strlcpy(cfg->permission_keywords, buffer, sizeof(cfg->permission_keywords));
    } else if (strcmp(key, "permission_policy") == 0) {
        if (strcmp(buffer, "standard") != 0 && strcmp(buffer, "all_input") != 0 &&
            strcmp(buffer, "strict") != 0) {
            return config_set_error(err, key, buffer);
        }
        (void)sd_strlcpy(cfg->permission_policy, buffer, sizeof(cfg->permission_policy));
    } else if (strcmp(key, "permission_allow_windows") == 0) {
        (void)sd_strlcpy(cfg->permission_allow_windows, buffer,
                         sizeof(cfg->permission_allow_windows));
    } else if (strcmp(key, "permission_deny_windows") == 0) {
        (void)sd_strlcpy(cfg->permission_deny_windows, buffer,
                         sizeof(cfg->permission_deny_windows));
    } else if (strcmp(key, "permission_timeout_seconds") == 0) {
        if (!sd_parse_int_range(buffer, 0, 86400, &number)) {
            return config_set_error(err, key, buffer);
        }
        cfg->permission_timeout_seconds = number;
    } else if (strcmp(key, "audit_log") == 0) {
        (void)sd_strlcpy(cfg->audit_log, buffer, sizeof(cfg->audit_log));
    } else if (strcmp(key, "allow_launch") == 0) {
        if (parse_bool_value(buffer, &flag) != SD_OK) {
            return config_set_error(err, key, buffer);
        }
        cfg->allow_launch = flag;
    } else {
        sd_error_set(err, SD_ECODE_CONFIG_ERROR, "Unknown configuration key: '%s'", key);
        return SD_ERR;
    }
    return SD_OK;
}

int sd_config_load_file(sd_config_t *cfg, const char *path, sd_error_t *err)
{
    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        sd_error_set(err, SD_ECODE_CONFIG_ERROR, "Cannot open configuration file '%s': %s", path,
                     strerror(errno));
        return SD_ERR;
    }

    char *line = NULL;
    size_t cap = 0;
    ssize_t got = 0;
    unsigned long line_no = 0;
    int result = SD_OK;

    while ((got = getline(&line, &cap, fp)) >= 0) {
        line_no++;
        if ((size_t)got > 4096) {
            sd_error_set(err, SD_ECODE_CONFIG_ERROR, "%s:%lu: line is too long", path, line_no);
            result = SD_ERR;
            break;
        }
        sd_trim(line);
        if (line[0] == '\0' || line[0] == '#' || line[0] == ';') {
            continue;
        }
        if (line[0] == '[') {
            size_t len = strlen(line);
            if (len < 3 || line[len - 1] != ']') {
                sd_error_set(err, SD_ECODE_CONFIG_ERROR, "%s:%lu: malformed section header", path,
                             line_no);
                result = SD_ERR;
                break;
            }
            continue;
        }
        char *eq = strchr(line, '=');
        if (eq == NULL) {
            sd_error_set(err, SD_ECODE_CONFIG_ERROR, "%s:%lu: expected 'key = value'", path,
                         line_no);
            result = SD_ERR;
            break;
        }
        *eq = '\0';
        char *key = line;
        char *value = eq + 1;
        sd_trim(key);
        sd_trim(value);
        if (key[0] == '\0') {
            sd_error_set(err, SD_ECODE_CONFIG_ERROR, "%s:%lu: empty configuration key", path,
                         line_no);
            result = SD_ERR;
            break;
        }
        sd_error_t local;
        sd_error_clear(&local);
        if (sd_config_set(cfg, key, value, &local) != SD_OK) {
            sd_error_set(err, SD_ECODE_CONFIG_ERROR, "%s:%lu: %s", path, line_no, local.message);
            result = SD_ERR;
            break;
        }
    }

    if (ferror(fp) && result == SD_OK) {
        sd_error_set(err, SD_ECODE_CONFIG_ERROR, "Error reading configuration file '%s': %s", path,
                     strerror(errno));
        result = SD_ERR;
    }
    free(line);
    (void)fclose(fp);
    return result;
}

static int load_if_present(sd_config_t *cfg, const char *path, sd_error_t *err)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        if (errno == ENOENT) {
            return SD_OK;
        }
        sd_error_set(err, SD_ECODE_CONFIG_ERROR, "Cannot inspect configuration file '%s': %s", path,
                     strerror(errno));
        return SD_ERR;
    }
    if (!S_ISREG(st.st_mode)) {
        sd_error_set(err, SD_ECODE_CONFIG_ERROR, "Configuration path '%s' is not a regular file.",
                     path);
        return SD_ERR;
    }
    return sd_config_load_file(cfg, path, err);
}

int sd_config_load(sd_config_t *cfg, const char *explicit_path, sd_error_t *err)
{
    if (explicit_path != NULL) {
        return sd_config_load_file(cfg, explicit_path, err);
    }

    if (load_if_present(cfg, "/etc/fossdive/config.ini", err) != SD_OK) {
        return SD_ERR;
    }

    char path[SD_PATH_MAX];
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    if (xdg != NULL && xdg[0] != '\0') {
        int written = snprintf(path, sizeof(path), "%s/fossdive/config.ini", xdg);
        if (written < 0 || (size_t)written >= sizeof(path)) {
            sd_error_set(err, SD_ECODE_CONFIG_ERROR, "XDG_CONFIG_HOME path is too long.");
            return SD_ERR;
        }
        return load_if_present(cfg, path, err);
    }
    if (home != NULL && home[0] != '\0') {
        int written = snprintf(path, sizeof(path), "%s/.config/fossdive/config.ini", home);
        if (written < 0 || (size_t)written >= sizeof(path)) {
            sd_error_set(err, SD_ECODE_CONFIG_ERROR, "HOME path is too long.");
            return SD_ERR;
        }
        return load_if_present(cfg, path, err);
    }
    return SD_OK;
}
