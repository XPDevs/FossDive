/*
 * FossDive -- user permission prompts for sensitive actions.
 *
 * Two triggers show the on-screen Allow/Deny dialog:
 *   1. The agent explicitly asks (request_permission action, or an "approval"
 *      field on an input action).
 *   2. The active window title contains a sensitive keyword from the
 *      permission_keywords configuration (for example "pay" or "send").
 * An unanswered or denied prompt blocks the action.
 */
#include "internal.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static bool contains_ci(const char *haystack, const char *needle)
{
    if (haystack == NULL || needle == NULL || needle[0] == '\0') {
        return false;
    }
    size_t needle_len = strlen(needle);
    for (const char *pos = haystack; *pos != '\0'; pos++) {
        size_t i = 0;
        while (i < needle_len && pos[i] != '\0' &&
               tolower((unsigned char)pos[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == needle_len) {
            return true;
        }
    }
    return false;
}

static const char *match_keyword(const sd_config_t *cfg, const char *text, char *matched,
                                 size_t matched_size)
{
    if (cfg == NULL || text == NULL || cfg->permission_keywords[0] == '\0') {
        return NULL;
    }
    char copy[sizeof(cfg->permission_keywords)];
    (void)sd_strlcpy(copy, cfg->permission_keywords, sizeof(copy));
    char *cursor = copy;
    while (cursor != NULL && *cursor != '\0') {
        char *next = strchr(cursor, ',');
        if (next != NULL) {
            *next = '\0';
            next++;
        }
        sd_trim(cursor);
        if (cursor[0] != '\0' && contains_ci(text, cursor)) {
            if (matched != NULL && matched_size > 0) {
                (void)sd_strlcpy(matched, cursor, matched_size);
            }
            return matched != NULL ? matched : cursor;
        }
        cursor = next;
    }
    return NULL;
}

static int ask_user(sd_context_t *ctx, const char *title, const char *message, bool *granted,
                    bool *timed_out, sd_error_t *err)
{
    *granted = false;
    *timed_out = false;
    if (ctx == NULL || ctx->ops == NULL || ctx->ops->permission_prompt == NULL ||
        (ctx->capabilities & SD_CAP_PERMISSION_PROMPT) == 0) {
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "A permission prompt is required but is not available; the action was "
                     "denied for safety.");
        return SD_ERR;
    }

    /* Keep the agent cursor out of the way while the user answers. */
    bool overlay_was_shown = ctx->virtual_cursor_visible;
    if (overlay_was_shown) {
        (void)sd_virtual_cursor_hide(ctx);
    }

    uint64_t start = sd_now_ms();
    int rc = ctx->ops->permission_prompt(ctx, title, message, granted, timed_out, err);
    ctx->permission_wait_ms += sd_now_ms() - start;

    if (overlay_was_shown) {
        sd_virtual_cursor_touch(ctx);
    }

    SD_LOGI("permission: granted=%d timed_out=%d elapsed_ms=%llu", *granted ? 1 : 0,
            *timed_out ? 1 : 0, (unsigned long long)(sd_now_ms() - start));
    return rc;
}

int sd_permission_request(sd_context_t *ctx, const char *reason, bool *granted, bool *timed_out,
                          sd_error_t *err)
{
    char message[768];
    (void)snprintf(message, sizeof(message), "The agent asks for permission to:\n\n%s",
                   reason != NULL ? reason : "");
    return ask_user(ctx, "FossDive permission request", message, granted, timed_out, err);
}

int sd_permission_precheck(sd_context_t *ctx, const char *action, const char *approval,
                           sd_error_t *err)
{
    if (ctx == NULL) {
        return SD_OK;
    }
    bool has_approval = approval != NULL && approval[0] != '\0';

    char *title = NULL;
    sd_window_info_t info;
    bool has_window = false;
    sd_error_t local;
    sd_error_clear(&local);
    if (sd_window_active(ctx, &info, &has_window, &local) == SD_OK && has_window) {
        if (info.title != NULL) {
            title = sd_strdup(info.title);
        }
        sd_window_info_free(&info);
    }

    char matched[96];
    matched[0] = '\0';
    const char *keyword = NULL;
    if (title != NULL) {
        keyword = match_keyword(&ctx->config, title, matched, sizeof(matched));
    }

    if (!has_approval && keyword == NULL) {
        free(title);
        return SD_OK;
    }

    char message[640];
    if (has_approval) {
        if (keyword != NULL && title != NULL) {
            (void)snprintf(message, sizeof(message),
                           "The agent asks for permission to:\n%s\n\nAction: %s\nActive window: "
                           "\"%s\" (matches \"%s\")",
                           approval, action, title, keyword);
        } else {
            (void)snprintf(message, sizeof(message),
                           "The agent asks for permission to:\n%s\n\nAction: %s", approval, action);
        }
    } else {
        (void)snprintf(message, sizeof(message),
                       "The agent wants to run \"%s\" while a sensitive window is active:\n\n"
                       "\"%s\"\n\nThe window title matches the keyword \"%s\".",
                       action, title != NULL ? title : "", keyword);
    }
    free(title);

    bool granted = false;
    bool timed_out = false;
    int rc = ask_user(ctx, "FossDive permission request", message, &granted, &timed_out, err);
    if (rc != SD_OK) {
        return SD_ERR;
    }
    if (!granted) {
        if (timed_out) {
            sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                         "The user did not answer the permission request in time; '%s' was not "
                         "run.",
                         action);
        } else {
            sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                         "The user denied permission for action '%s'.", action);
        }
        return SD_ERR;
    }
    return SD_OK;
}
