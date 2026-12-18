/*
 * FossDive -- user permission prompts for sensitive actions.
 *
 * A prompt is shown when:
 *   1. The agent explicitly asks (request_permission, or an "approval" field).
 *   2. The configured permission_policy requires it for this action
 *      (all_input gates every effectful input action; strict also gates window
 *      control, window close, screenshots, launch/open and clipboard writes).
 *   3. The active window matches permission_deny_windows.
 *   4. The active window title/class contains a permission_keywords entry,
 *      unless it matches permission_allow_windows.
 *
 * An unanswered or denied prompt blocks the action. Every triggered decision is
 * written to the optional JSONL audit log.
 */
#include "internal.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static void append_line(char *buf, size_t size, const char *fmt, ...)
{
    size_t used = strlen(buf);
    if (used + 1 >= size) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(buf + used, size - used, fmt, args);
    va_end(args);
    if (written < 0) {
        buf[used] = '\0';
    }
}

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

/*
 * Find the first comma-separated term in list that occurs in text1 or text2
 * (case-insensitive substring match). Copies the matched term to matched.
 */
static bool match_list(const char *list, const char *text1, const char *text2, char *matched,
                       size_t matched_size)
{
    if (list == NULL || list[0] == '\0') {
        return false;
    }
    char copy[1024];
    if (strlen(list) >= sizeof(copy)) {
        return false;
    }
    (void)sd_strlcpy(copy, list, sizeof(copy));
    char *cursor = copy;
    while (cursor != NULL && *cursor != '\0') {
        char *next = strchr(cursor, ',');
        if (next != NULL) {
            *next = '\0';
            next++;
        }
        sd_trim(cursor);
        if (cursor[0] != '\0' &&
            (contains_ci(text1, cursor) || contains_ci(text2, cursor))) {
            if (matched != NULL && matched_size > 0) {
                (void)sd_strlcpy(matched, cursor, matched_size);
            }
            return true;
        }
        cursor = next;
    }
    return false;
}

static bool action_is_input(const char *action)
{
    if (action == NULL) {
        return false;
    }
    return strcmp(action, "mouse_click") == 0 || strcmp(action, "mouse_double_click") == 0 ||
           strcmp(action, "mouse_right_click") == 0 || strcmp(action, "mouse_press") == 0 ||
           strcmp(action, "mouse_scroll") == 0 || strcmp(action, "mouse_drag") == 0 ||
           strcmp(action, "keyboard_type") == 0 || strcmp(action, "keyboard_press") == 0 ||
           strcmp(action, "keyboard_hold") == 0 || strcmp(action, "keyboard_hotkey") == 0;
}

static bool action_is_release(const char *action)
{
    return action != NULL && (strcmp(action, "mouse_release") == 0 ||
                              strcmp(action, "keyboard_release") == 0);
}

static bool action_is_strict_gated(const char *action)
{
    if (action_is_input(action)) {
        return true;
    }
    if (action == NULL) {
        return false;
    }
    static const char *const actions[] = {
        "window_focus", "window_move", "window_resize", "window_minimize",
        "window_maximize", "window_restore", "window_fullscreen", "window_close",
        "workspace_switch", "window_move_to_workspace", "screenshot", "clipboard_get",
        "clipboard_set", "launch_app", "open_url"
    };
    for (size_t i = 0; i < sizeof(actions) / sizeof(actions[0]); i++) {
        if (strcmp(action, actions[i]) == 0) {
            return true;
        }
    }
    return false;
}

/* Actions whose active window title/class is checked against keywords. */
static bool action_checks_window_keywords(const char *action)
{
    return action_is_input(action) || (action != NULL &&
           (strcmp(action, "window_close") == 0 || strcmp(action, "clipboard_set") == 0 ||
            strcmp(action, "launch_app") == 0 || strcmp(action, "open_url") == 0 ||
            strcmp(action, "screenshot") == 0));
}

static void get_active_window_text(sd_context_t *ctx, char *title, size_t title_size,
                                   char *class_name, size_t class_size, char *label,
                                   size_t label_size)
{
    title[0] = '\0';
    class_name[0] = '\0';
    label[0] = '\0';
    if (ctx == NULL) {
        return;
    }
    sd_window_info_t info;
    bool has_window = false;
    sd_error_t local;
    sd_error_clear(&local);
    if (sd_window_active(ctx, &info, &has_window, &local) == SD_OK && has_window) {
        if (info.title != NULL) {
            (void)sd_strlcpy(title, info.title, title_size);
        }
        if (info.class_name != NULL) {
            (void)sd_strlcpy(class_name, info.class_name, class_size);
        }
        sd_window_info_free(&info);
    }
    if (title[0] != '\0' || class_name[0] != '\0') {
        (void)snprintf(label, label_size, "\"%s\" [%s]", title,
                       class_name[0] != '\0' ? class_name : "no class");
    }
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
    uint64_t elapsed = sd_now_ms() - start;
    ctx->permission_wait_ms += elapsed;
    /* Waiting for the user does not count toward action_timeout_ms. */
    sd_action_extend_deadline(ctx, elapsed);

    if (overlay_was_shown) {
        sd_virtual_cursor_touch(ctx);
    }

    SD_LOGI("permission: granted=%d timed_out=%d elapsed_ms=%llu", *granted ? 1 : 0,
            *timed_out ? 1 : 0, (unsigned long long)elapsed);
    return rc;
}

int sd_permission_request(sd_context_t *ctx, const char *reason, bool *granted, bool *timed_out,
                          sd_error_t *err)
{
    if (granted != NULL) {
        *granted = false;
    }
    if (timed_out != NULL) {
        *timed_out = false;
    }
    char message[1200];
    (void)snprintf(message, sizeof(message), "The agent asks for permission to:\n\n%s",
                   reason != NULL ? reason : "");
    bool allowed = false;
    bool timed = false;
    int rc = ask_user(ctx, "FossDive permission request", message, &allowed, &timed, err);
    const char *decision = "prompt_unavailable";
    if (rc == SD_OK) {
        decision = allowed ? "granted" : (timed ? "timed_out" : "denied");
    }
    sd_audit_record(ctx, "permission_request", "request_permission", reason, decision,
                    "request_permission", NULL, NULL, 0);
    if (rc == SD_OK) {
        if (granted != NULL) {
            *granted = allowed;
        }
        if (timed_out != NULL) {
            *timed_out = timed;
        }
    }
    return rc;
}

int sd_permission_precheck(sd_context_t *ctx, const char *action, const char *detail,
                           const char *audit_detail, const char *approval, sd_error_t *err)
{
    if (ctx == NULL) {
        return SD_OK;
    }
    const char *safe_action = action != NULL ? action : "unknown";
    /* Releases are never gated so held inputs can always be freed. */
    if (action_is_release(safe_action)) {
        return SD_OK;
    }

    const char *policy = ctx->config.permission_policy[0] != '\0' ? ctx->config.permission_policy
                                                                  : "standard";
    bool policy_gate = false;
    const char *policy_trigger = "";
    if (strcmp(policy, "strict") == 0) {
        policy_gate = action_is_strict_gated(safe_action);
        policy_trigger = "policy_strict";
    } else if (strcmp(policy, "all_input") == 0) {
        policy_gate = action_is_input(safe_action);
        policy_trigger = "policy_all_input";
    }
    bool has_approval = approval != NULL && approval[0] != '\0';

    char title[512];
    char class_name[256];
    char window_label[800];
    get_active_window_text(ctx, title, sizeof(title), class_name, sizeof(class_name),
                           window_label, sizeof(window_label));

    char allow_rule[128];
    char deny_rule[128];
    char keyword[128];
    allow_rule[0] = '\0';
    deny_rule[0] = '\0';
    keyword[0] = '\0';
    bool allow_matched =
        match_list(ctx->config.permission_allow_windows, title, class_name, allow_rule,
                   sizeof(allow_rule));
    bool deny_matched = match_list(ctx->config.permission_deny_windows, title, class_name,
                                   deny_rule, sizeof(deny_rule));
    bool keyword_matched = false;
    if (action_checks_window_keywords(safe_action)) {
        keyword_matched = match_list(ctx->config.permission_keywords, title, class_name, keyword,
                                     sizeof(keyword));
    }
    bool keyword_gate = keyword_matched && !allow_matched;

    const char *trigger = NULL;
    if (has_approval) {
        trigger = "approval";
    } else if (policy_gate) {
        trigger = policy_trigger;
    } else if (deny_matched) {
        trigger = "deny_window";
    } else if (keyword_gate) {
        trigger = "sensitive_window";
    }

    const char *audit_text = audit_detail != NULL ? audit_detail : detail;
    if (trigger == NULL) {
        if (keyword_matched && allow_matched) {
            sd_audit_record(ctx, "permission", safe_action, audit_text, "allowed", "allow_window",
                            NULL, window_label, 0);
        }
        return SD_OK;
    }

    const char *detail_text =
        detail != NULL && detail[0] != '\0' ? detail : "(no additional details)";
    char message[2048];
    message[0] = '\0';
    if (has_approval) {
        append_line(message, sizeof(message), "The agent asks for permission to:\n%s\n\n",
                    approval);
    } else if (policy_gate) {
        append_line(message, sizeof(message),
                    "The user's permission policy requires approval for this action.\n\n");
    } else if (deny_matched) {
        append_line(message, sizeof(message),
                    "The active window matches the user's deny rule.\n\n");
    } else {
        append_line(message, sizeof(message), "The active window looks sensitive.\n\n");
    }
    append_line(message, sizeof(message), "Action: %s\nDetails: %s", safe_action, detail_text);
    if (window_label[0] != '\0') {
        append_line(message, sizeof(message), "\nActive window: %s", window_label);
    }
    if (keyword_gate) {
        append_line(message, sizeof(message), "\nMatched keyword: \"%s\"", keyword);
    }
    if (deny_matched) {
        append_line(message, sizeof(message), "\nMatched deny rule: \"%s\"", deny_rule);
    }
    if (policy_gate && has_approval) {
        append_line(message, sizeof(message), "\nPolicy: %s", policy);
    }

    bool granted = false;
    bool timed_out = false;
    int rc = ask_user(ctx, "FossDive permission request", message, &granted, &timed_out, err);
    if (rc != SD_OK) {
        sd_audit_record(ctx, "permission", safe_action, audit_text, "denied", trigger, approval,
                        window_label, 0);
        return SD_ERR;
    }
    if (!granted) {
        sd_audit_record(ctx, "permission", safe_action, audit_text,
                        timed_out ? "timed_out" : "denied", trigger, approval, window_label, 0);
        if (timed_out) {
            sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                         "The user did not answer the permission request in time; '%s' was not "
                         "run.",
                         safe_action);
        } else {
            sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                         "The user denied permission for action '%s'.", safe_action);
        }
        return SD_ERR;
    }
    sd_audit_record(ctx, "permission", safe_action, audit_text, "granted", trigger, approval,
                    window_label, 0);
    return SD_OK;
}
