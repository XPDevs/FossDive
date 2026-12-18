#include <stdio.h>
#include <string.h>

#include "internal.h"
#include "fossdive/json.h"
#include "cli/cli.h"

static json_object *get_field(json_object *root, const char *key)
{
    json_object *value = NULL;
    if (root == NULL || !json_object_object_get_ex(root, key, &value)) {
        return NULL;
    }
    return value;
}

static const char *str_field(json_object *root, const char *key, const char *fallback)
{
    json_object *value = get_field(root, key);
    if (value == NULL || !json_object_is_type(value, json_type_string)) {
        return fallback;
    }
    const char *text = json_object_get_string(value);
    return text != NULL ? text : fallback;
}

static long long int_field(json_object *root, const char *key, long long fallback)
{
    json_object *value = get_field(root, key);
    if (value == NULL || !json_object_is_type(value, json_type_int)) {
        return fallback;
    }
    return (long long)json_object_get_int64(value);
}

static bool bool_field(json_object *root, const char *key, bool fallback)
{
    json_object *value = get_field(root, key);
    if (value == NULL || !json_object_is_type(value, json_type_boolean)) {
        return fallback;
    }
    return json_object_get_boolean(value) != 0;
}

static void print_coordinates(FILE *out, json_object *root)
{
    json_object *coords = get_field(root, "coordinates");
    if (coords == NULL) {
        return;
    }
    long long x = int_field(coords, "x", 0);
    long long y = int_field(coords, "y", 0);
    (void)fprintf(out, " at (%lld, %lld)", x, y);
    json_object *display = get_field(root, "display");
    if (display != NULL && json_object_is_type(display, json_type_int)) {
        (void)fprintf(out, " [display %lld]", (long long)json_object_get_int64(display));
    }
}

static void print_displays(FILE *out, json_object *root)
{
    json_object *displays = get_field(root, "displays");
    json_object *desktop = get_field(root, "virtual_desktop");
    if (desktop != NULL) {
        (void)fprintf(out, "Virtual desktop: %lldx%lld at (%lld, %lld)\n",
                      int_field(desktop, "width", 0), int_field(desktop, "height", 0),
                      int_field(desktop, "x", 0), int_field(desktop, "y", 0));
    }
    if (displays == NULL || !json_object_is_type(displays, json_type_array)) {
        return;
    }
    size_t count = json_object_array_length(displays);
    if (count == 0) {
        (void)fprintf(out, "Displays: none available\n");
        return;
    }
    (void)fprintf(out, "Displays: %zu\n", count);
    for (size_t i = 0; i < count; i++) {
        json_object *d = json_object_array_get_idx(displays, i);
        json_object *scale = get_field(d, "scale");
        double scale_value = scale != NULL && json_object_is_type(scale, json_type_double)
                                 ? json_object_get_double(scale)
                                 : 1.0;
        (void)fprintf(out, "  [%lld] %s  %lldx%lld at (%lld, %lld), scale %.2f%s\n",
                      int_field(d, "id", (long long)i), str_field(d, "name", "display"),
                      int_field(d, "width", 0), int_field(d, "height", 0), int_field(d, "x", 0),
                      int_field(d, "y", 0), scale_value, bool_field(d, "primary", false) ? ", primary" : "");
    }
}

static void print_window_line(FILE *out, json_object *w, const char *prefix)
{
    if (w == NULL || !json_object_is_type(w, json_type_object)) {
        (void)fprintf(out, "%s(none)\n", prefix);
        return;
    }
    unsigned long id = (unsigned long)int_field(w, "id", 0);
    (void)fprintf(out, "%s0x%08lx \"%s\" [%s] at (%lld, %lld) %lldx%lld", prefix, id,
                  str_field(w, "title", ""), str_field(w, "class", ""), int_field(w, "x", 0),
                  int_field(w, "y", 0), int_field(w, "width", 0), int_field(w, "height", 0));
    if (bool_field(w, "minimized", false)) {
        (void)fprintf(out, " minimized");
    }
    if (bool_field(w, "maximized", false)) {
        (void)fprintf(out, " maximized");
    }
    if (bool_field(w, "fullscreen", false)) {
        (void)fprintf(out, " fullscreen");
    }
    (void)fprintf(out, "\n");
}

static void print_status(FILE *out, json_object *root)
{
    json_object *backend = get_field(root, "backend");
    json_object *caps = get_field(root, "capabilities");
    json_object *perms = get_field(root, "permissions");
    json_object *session = get_field(root, "session");

    (void)fprintf(out, "%s %s\n", str_field(root, "name", FOSSDIVE_NAME),
                  str_field(root, "version", FOSSDIVE_VERSION));
    if (backend != NULL) {
        (void)fprintf(out, "Backend: %s (requested %s), available: %s, display: %s, session: %s%s\n",
                      str_field(backend, "active", "none"), str_field(backend, "requested", "auto"),
                      bool_field(backend, "available", false) ? "yes" : "no",
                      str_field(backend, "display", "(none)"),
                      str_field(backend, "session_type", "unknown"),
                      bool_field(backend, "xwayland", false) ? " (XWayland)" : "");
        if (get_field(backend, "reason") != NULL) {
            (void)fprintf(out, "Backend note: %s\n", str_field(backend, "reason", ""));
        }
    }
    if (caps != NULL) {
        (void)fprintf(out, "Capabilities: screenshot=%s input=%s relative_mouse=%s window_info=%s "
                           "window_control=%s window_close=%s virtual_cursor=%s permission_prompt=%s "
                           "clipboard=%s workspaces=%s launch=%s\n",
                      bool_field(caps, "screenshot", false) ? "yes" : "no",
                      bool_field(caps, "input", false) ? "yes" : "no",
                      bool_field(caps, "relative_mouse", false) ? "yes" : "no",
                      bool_field(caps, "window_info", false) ? "yes" : "no",
                      bool_field(caps, "window_control", false) ? "yes" : "no",
                      bool_field(caps, "window_close", false) ? "yes" : "no",
                      bool_field(caps, "virtual_cursor", false) ? "yes" : "no",
                      bool_field(caps, "permission_prompt", false) ? "yes" : "no",
                      bool_field(caps, "clipboard", false) ? "yes" : "no",
                      bool_field(caps, "workspaces", false) ? "yes" : "no",
                      bool_field(caps, "launch", false) ? "yes" : "no");
    }
    if (perms != NULL) {
        (void)fprintf(out, "Permissions: input=%s window_control=%s window_close=%s "
                           "close_confirmation=%s virtual_cursor=%s permission_prompt=%s policy=%s\n",
                      bool_field(perms, "input", false) ? "on" : "off",
                      bool_field(perms, "window_control", false) ? "on" : "off",
                      bool_field(perms, "window_close", false) ? "on" : "off",
                      bool_field(perms, "require_confirmation_close", false) ? "required" : "not required",
                      bool_field(perms, "virtual_cursor", false) ? "on" : "off",
                      bool_field(perms, "permission_prompt", false) ? "available" : "unavailable",
                      str_field(perms, "policy", "standard"));
    }
    print_displays(out, root);
    if (session != NULL && json_object_is_type(session, json_type_object)) {
        (void)fprintf(out, "Session:");
        json_object_object_foreach(session, key, value) {
            if (json_object_is_type(value, json_type_boolean)) {
                (void)fprintf(out, " %s=%s", key, json_object_get_boolean(value) ? "true" : "false");
            } else if (json_object_is_type(value, json_type_int)) {
                (void)fprintf(out, " %s=%lld", key, (long long)json_object_get_int64(value));
            } else if (json_object_is_type(value, json_type_string)) {
                (void)fprintf(out, " %s=%s", key, json_object_get_string(value));
            }
        }
        (void)fprintf(out, "\n");
    }
}

void sd_human_print_response(const sd_response_t *resp, FILE *out)
{
    if (resp == NULL || resp->root == NULL) {
        (void)fprintf(out, "No response.\n");
        return;
    }
    json_object *root = resp->root;
    const char *action = str_field(root, "action", "unknown");

    if (!bool_field(root, "success", false)) {
        json_object *error = get_field(root, "error");
        const char *code = error != NULL ? str_field(error, "code", "ERROR") : "ERROR";
        const char *message = error != NULL ? str_field(error, "message", "Unknown error.") : "Unknown error.";
        (void)fprintf(out, "Error [%s]: %s\n", code, message);
        return;
    }

    if (strcmp(action, "version") == 0) {
        (void)fprintf(out, "%s %s\n", str_field(root, "name", FOSSDIVE_NAME),
                      str_field(root, "version", FOSSDIVE_VERSION));
    } else if (strcmp(action, "status") == 0) {
        print_status(out, root);
    } else if (strcmp(action, "screen_info") == 0 || strcmp(action, "displays") == 0) {
        print_displays(out, root);
    } else if (strcmp(action, "screenshot") == 0) {
        (void)fprintf(out, "Screenshot saved: %s (%lldx%lld, %s, %lld bytes, changed=%s, skipped=%s)\n",
                      str_field(root, "image_path", ""), int_field(root, "width", 0),
                      int_field(root, "height", 0), str_field(root, "format", "png"),
                      int_field(root, "bytes", 0), bool_field(root, "changed", false) ? "true" : "false",
                      bool_field(root, "skipped", false) ? "true" : "false");
    } else if (strcmp(action, "cursor_position") == 0) {
        json_object *display = get_field(root, "display");
        (void)fprintf(out, "Cursor: x=%lld y=%lld screen=%lld display=", int_field(root, "x", 0),
                      int_field(root, "y", 0), int_field(root, "screen", 0));
        if (display != NULL && json_object_is_type(display, json_type_int)) {
            (void)fprintf(out, "%lld\n", (long long)json_object_get_int64(display));
        } else {
            (void)fprintf(out, "none\n");
        }
    } else if (strcmp(action, "mouse_move") == 0 || strcmp(action, "mouse_move_relative") == 0) {
        (void)fprintf(out, "Mouse moved");
        print_coordinates(out, root);
        (void)fprintf(out, "\n");
    } else if (strcmp(action, "mouse_click") == 0 || strcmp(action, "mouse_right_click") == 0 ||
               strcmp(action, "mouse_double_click") == 0) {
        bool double_click = strcmp(action, "mouse_double_click") == 0;
        (void)fprintf(out, "Mouse %sclick (%s)", double_click ? "double " : "",
                      str_field(root, "button", "left"));
        print_coordinates(out, root);
        (void)fprintf(out, "\n");
    } else if (strcmp(action, "mouse_press") == 0 || strcmp(action, "mouse_release") == 0) {
        (void)fprintf(out, "Mouse button %s %s (changed=%s)", str_field(root, "button", "left"),
                      strcmp(action, "mouse_press") == 0 ? "pressed" : "released",
                      bool_field(root, "changed", false) ? "true" : "false");
        print_coordinates(out, root);
        (void)fprintf(out, "\n");
    } else if (strcmp(action, "mouse_scroll") == 0) {
        (void)fprintf(out, "Scrolled %s by %lld", str_field(root, "direction", "down"),
                      int_field(root, "amount", 1));
        print_coordinates(out, root);
        (void)fprintf(out, "\n");
    } else if (strcmp(action, "mouse_drag") == 0) {
        json_object *from = get_field(root, "from");
        json_object *to = get_field(root, "to");
        (void)fprintf(out, "Mouse drag (%s): (%lld, %lld) -> (%lld, %lld) in %lld ms",
                      str_field(root, "button", "left"), from != NULL ? int_field(from, "x", 0) : 0,
                      from != NULL ? int_field(from, "y", 0) : 0, to != NULL ? int_field(to, "x", 0) : 0,
                      to != NULL ? int_field(to, "y", 0) : 0, int_field(root, "duration_ms", 0));
        print_coordinates(out, root);
        (void)fprintf(out, "\n");
    } else if (strcmp(action, "keyboard_type") == 0) {
        (void)fprintf(out, "Typed %lld characters (%lld bytes).\n", int_field(root, "characters", 0),
                      int_field(root, "bytes", 0));
    } else if (strcmp(action, "keyboard_press") == 0) {
        (void)fprintf(out, "Pressed key %s.\n", str_field(root, "key", ""));
    } else if (strcmp(action, "keyboard_hold") == 0 || strcmp(action, "keyboard_release") == 0) {
        (void)fprintf(out, "Key %s %s (changed=%s).\n", str_field(root, "key", ""),
                      strcmp(action, "keyboard_hold") == 0 ? "held" : "released",
                      bool_field(root, "changed", false) ? "true" : "false");
    } else if (strcmp(action, "keyboard_hotkey") == 0) {
        (void)fprintf(out, "Pressed hotkey %s.\n", str_field(root, "combo", ""));
    } else if (strcmp(action, "windows") == 0) {
        json_object *windows = get_field(root, "windows");
        size_t count = windows != NULL && json_object_is_type(windows, json_type_array)
                           ? json_object_array_length(windows)
                           : 0;
        if (count == 0) {
            (void)fprintf(out, "No windows found.\n");
        } else {
            (void)fprintf(out, "Open windows: %zu\n", count);
            for (size_t i = 0; i < count; i++) {
                print_window_line(out, json_object_array_get_idx(windows, i), "  ");
            }
        }
    } else if (strcmp(action, "active_window") == 0) {
        json_object *window = get_field(root, "window");
        if (window == NULL || json_object_is_type(window, json_type_null)) {
            (void)fprintf(out, "No active window.\n");
        } else {
            print_window_line(out, window, "Active window: ");
        }
    } else if (strcmp(action, "window_info") == 0 || strcmp(action, "window_focus") == 0 ||
               strcmp(action, "window_move") == 0 || strcmp(action, "window_resize") == 0 ||
               strcmp(action, "window_minimize") == 0 || strcmp(action, "window_maximize") == 0 ||
               strcmp(action, "window_restore") == 0 || strcmp(action, "window_fullscreen") == 0) {
        print_window_line(out, get_field(root, "window"), "Window: ");
    } else if (strcmp(action, "window_close") == 0) {
        (void)fprintf(out, "Close requested for window 0x%08lx (closed=%s).\n",
                      (unsigned long)int_field(root, "window_id", 0),
                      bool_field(root, "closed", false) ? "true" : "false");
    } else if (strcmp(action, "clipboard_get") == 0) {
        (void)fprintf(out, "Clipboard: %s\n", str_field(root, "text", ""));
    } else if (strcmp(action, "clipboard_set") == 0) {
        (void)fprintf(out, "Clipboard set: %lld characters (%lld bytes).\n",
                      int_field(root, "characters", 0), int_field(root, "bytes", 0));
    } else if (strcmp(action, "wait_for_window") == 0) {
        print_window_line(out, get_field(root, "window"), "Window found: ");
    } else if (strcmp(action, "wait_for_screen_change") == 0) {
        (void)fprintf(out, "Screen changed after %lld ms (%lldx%lld).\n",
                      int_field(root, "waited_ms", 0), int_field(root, "width", 0),
                      int_field(root, "height", 0));
    } else if (strcmp(action, "launch_app") == 0) {
        (void)fprintf(out, "Launched %s with %lld arguments.\n", str_field(root, "command", ""),
                      int_field(root, "arguments", 0));
    } else if (strcmp(action, "open_url") == 0) {
        (void)fprintf(out, "Opened %s.\n", str_field(root, "url", ""));
    } else if (strcmp(action, "workspaces") == 0) {
        json_object *workspaces = get_field(root, "workspaces");
        size_t count = workspaces != NULL && json_object_is_type(workspaces, json_type_array)
                           ? json_object_array_length(workspaces)
                           : 0;
        (void)fprintf(out, "Workspaces: %zu (current %lld)\n", count,
                      int_field(root, "current", 0));
        for (size_t i = 0; i < count; i++) {
            json_object *item = json_object_array_get_idx(workspaces, i);
            (void)fprintf(out, "  [%lld] %s%s\n", int_field(item, "index", (long long)i),
                          str_field(item, "name", ""),
                          bool_field(item, "current", false) ? " (current)" : "");
        }
    } else if (strcmp(action, "workspace_switch") == 0) {
        (void)fprintf(out, "Switched to workspace %lld.\n", int_field(root, "workspace", 0));
    } else if (strcmp(action, "window_move_to_workspace") == 0) {
        (void)fprintf(out, "Moved window 0x%08lx to workspace %lld.\n",
                      (unsigned long)int_field(root, "window_id", 0),
                      int_field(root, "workspace", 0));
    } else if (strcmp(action, "emergency_stop") == 0) {
        (void)fprintf(out, "Emergency stop: held inputs released; session closed.\n");
    } else {
        const char *text = json_object_to_json_string_ext(resp->root, JSON_C_TO_STRING_PLAIN);
        (void)fprintf(out, "%s\n", text != NULL ? text : "{}");
    }

    json_object *warnings = get_field(root, "warnings");
    if (warnings != NULL && json_object_is_type(warnings, json_type_array)) {
        size_t n = json_object_array_length(warnings);
        for (size_t i = 0; i < n; i++) {
            json_object *w = json_object_array_get_idx(warnings, i);
            if (w != NULL && json_object_is_type(w, json_type_string)) {
                (void)fprintf(out, "Warning: %s\n", json_object_get_string(w));
            }
        }
    }
}
