#include "x11_internal.h"

#include <X11/XKBlib.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SD_MOD_SHIFT 0x01u
#define SD_MOD_ALTGR 0x02u

typedef struct sd_key_alias {
    const char *name;
    KeySym sym;
} sd_key_alias_t;

static const sd_key_alias_t key_aliases[] = {
    {"ENTER", XK_Return},          {"RETURN", XK_Return},
    {"ESC", XK_Escape},            {"ESCAPE", XK_Escape},
    {"TAB", XK_Tab},               {"SPACE", XK_space},
    {"BACKSPACE", XK_BackSpace},   {"BACK_SPACE", XK_BackSpace},
    {"DELETE", XK_Delete},         {"DEL", XK_Delete},
    {"INSERT", XK_Insert},         {"INS", XK_Insert},
    {"HOME", XK_Home},             {"END", XK_End},
    {"PAGEUP", XK_Prior},          {"PAGE_UP", XK_Prior},
    {"PGUP", XK_Prior},            {"PAGEDOWN", XK_Next},
    {"PAGE_DOWN", XK_Next},        {"PGDN", XK_Next},
    {"UP", XK_Up},                 {"DOWN", XK_Down},
    {"LEFT", XK_Left},             {"RIGHT", XK_Right},
    {"ARROWUP", XK_Up},            {"ARROWDOWN", XK_Down},
    {"ARROWLEFT", XK_Left},        {"ARROWRIGHT", XK_Right},
    {"CTRL", XK_Control_L},        {"CONTROL", XK_Control_L},
    {"LCTRL", XK_Control_L},       {"RCTRL", XK_Control_R},
    {"SHIFT", XK_Shift_L},         {"LSHIFT", XK_Shift_L},
    {"RSHIFT", XK_Shift_R},        {"ALT", XK_Alt_L},
    {"LALT", XK_Alt_L},            {"RALT", XK_Alt_R},
    {"ALTGR", XK_ISO_Level3_Shift},
    {"SUPER", XK_Super_L},         {"WIN", XK_Super_L},
    {"WINDOWS", XK_Super_L},       {"META", XK_Meta_L},
    {"CMD", XK_Super_L},           {"COMMAND", XK_Super_L},
    {"CAPSLOCK", XK_Caps_Lock},    {"CAPS_LOCK", XK_Caps_Lock},
    {"NUMLOCK", XK_Num_Lock},      {"NUM_LOCK", XK_Num_Lock},
    {"SCROLLLOCK", XK_Scroll_Lock}, {"SCROLL_LOCK", XK_Scroll_Lock},
    {"PRINTSCREEN", XK_Print},     {"PRINT_SCREEN", XK_Print},
    {"PRTSC", XK_Print},           {"PAUSE", XK_Pause},
    {"MENU", XK_Menu},             {"CONTEXTMENU", XK_Menu},
    {"CONTEXT_MENU", XK_Menu},     {"PLUS", XK_plus},
    {"MINUS", XK_minus},           {"COMMA", XK_comma},
    {"PERIOD", XK_period},         {"DOT", XK_period},
    {"SLASH", XK_slash},           {"BACKSLASH", XK_backslash},
    {"SEMICOLON", XK_semicolon},   {"APOSTROPHE", XK_apostrophe},
    {"QUOTE", XK_apostrophe},      {"GRAVE", XK_grave},
    {"BACKTICK", XK_grave},        {"LEFTBRACKET", XK_bracketleft},
    {"LEFT_BRACKET", XK_bracketleft}, {"RIGHTBRACKET", XK_bracketright},
    {"RIGHT_BRACKET", XK_bracketright}, {"EQUAL", XK_equal},
    {"EQUALS", XK_equal},          {"F1", XK_F1},
    {"F2", XK_F2},                 {"F3", XK_F3},
    {"F4", XK_F4},                 {"F5", XK_F5},
    {"F6", XK_F6},                 {"F7", XK_F7},
    {"F8", XK_F8},                 {"F9", XK_F9},
    {"F10", XK_F10},               {"F11", XK_F11},
    {"F12", XK_F12}
};

typedef enum sd_type_kind {
    SD_TYPE_SKIP = 0,
    SD_TYPE_TAP = 1,
    SD_TYPE_REMAP = 2
} sd_type_kind_t;

typedef struct sd_type_op {
    sd_type_kind_t kind;
    KeyCode keycode;
    unsigned char mods;
    uint32_t codepoint;
} sd_type_op_t;

static bool copy_trimmed(const char *input, char *out, size_t out_size, sd_error_t *err,
                         const char *error_code, const char *message)
{
    if (input == NULL || out == NULL || out_size == 0) {
        sd_error_set(err, error_code, "%s", message);
        return false;
    }
    char *copy = sd_strdup(input);
    sd_trim(copy);
    size_t len = strlen(copy);
    if (len == 0 || len >= out_size) {
        free(copy);
        sd_error_set(err, error_code, "%s", message);
        return false;
    }
    memcpy(out, copy, len + 1);
    free(copy);
    return true;
}

static bool lookup_alias(const char *name, KeySym *sym_out)
{
    for (size_t i = 0; i < sizeof(key_aliases) / sizeof(key_aliases[0]); i++) {
        if (sd_strcasecmp_ascii(key_aliases[i].name, name) == 0) {
            if (sym_out != NULL) {
                *sym_out = key_aliases[i].sym;
            }
            return true;
        }
    }
    return false;
}

static bool single_codepoint(const char *name, uint32_t *cp_out)
{
    size_t len = strlen(name);
    if (len == 0) {
        return false;
    }
    uint32_t cp = 0;
    size_t used = sd_utf8_decode(name, len, &cp);
    if (used == 0 || used != len) {
        return false;
    }
    if (cp_out != NULL) {
        *cp_out = cp;
    }
    return true;
}

static KeySym keysym_for_codepoint(uint32_t cp)
{
    if (cp >= 0x20 && cp <= 0xFF) {
        return (KeySym)cp;
    }
    return (KeySym)(0x01000000u | cp);
}

static bool name_to_keysym(const char *name, KeySym *sym_out)
{
    if (lookup_alias(name, sym_out)) {
        return true;
    }
    uint32_t cp = 0;
    if (single_codepoint(name, &cp)) {
        if (sym_out != NULL) {
            *sym_out = keysym_for_codepoint(cp);
        }
        return true;
    }
    return false;
}

static KeyCode altgr_keycode(Display *dpy)
{
    KeyCode kc = XKeysymToKeycode(dpy, XK_ISO_Level3_Shift);
    if (kc == 0) {
        kc = XKeysymToKeycode(dpy, XK_Mode_switch);
    }
    return kc;
}

typedef struct sd_x11_key_state {
    unsigned int mods; /* Current XKB lookup modifiers, including lock state. */
    unsigned int altgr_mask;
    int group; /* Active XKB keyboard group. */
    bool valid;
} sd_x11_key_state_t;

static unsigned int altgr_mod_mask(Display *dpy)
{
    unsigned int mask = XkbKeysymToModifiers(dpy, XK_ISO_Level3_Shift);
    if (mask == 0) {
        mask = XkbKeysymToModifiers(dpy, XK_Mode_switch);
    }
    return mask;
}

static void query_key_state(Display *dpy, sd_x11_key_state_t *state)
{
    memset(state, 0, sizeof(*state));
    XkbStateRec rec;
    if (XkbGetState(dpy, XkbUseCoreKbd, &rec) == Success) {
        state->valid = true;
        /* rec.mods includes base, latched and locked modifiers (Caps Lock, Shift, AltGr). */
        state->mods = rec.mods | rec.locked_mods;
        state->group = rec.group;
    }
    state->altgr_mask = altgr_mod_mask(dpy);
}

static KeySym lookup_keysym(Display *dpy, const sd_x11_key_state_t *state, KeyCode kc,
                            unsigned char mods)
{
    unsigned int mask = state->valid ? state->mods : 0;
    if ((mods & SD_MOD_SHIFT) != 0) {
        mask |= ShiftMask;
    }
    if ((mods & SD_MOD_ALTGR) != 0) {
        mask |= state->altgr_mask;
    }
    unsigned int core_state = XkbBuildCoreState(mask, state->valid ? state->group : 0);
    KeySym sym = NoSymbol;
    unsigned int consumed = 0;
    if (XkbLookupKeySym(dpy, kc, core_state, &consumed, &sym) && sym != NoSymbol) {
        return sym;
    }
    int level = ((mods & SD_MOD_SHIFT) != 0 ? 1 : 0) | ((mods & SD_MOD_ALTGR) != 0 ? 2 : 0);
    return XkbKeycodeToKeysym(dpy, kc, state->valid ? state->group : 0, level);
}

/*
 * Find a keycode and the modifiers to press so the current keyboard layout,
 * active group and lock state (for example Caps Lock) produce target.
 * Candidates are tried in order none, Shift, AltGr, Shift+AltGr.
 */
static bool find_keysym_key(sd_x11_t *x, KeySym target, KeyCode *kc_out, unsigned char *mods_out)
{
    if (target == NoSymbol) {
        return false;
    }
    Display *dpy = x->dpy;
    int min_kc = 8;
    int max_kc = 255;
    XDisplayKeycodes(dpy, &min_kc, &max_kc);
    if (max_kc > 255) {
        max_kc = 255;
    }
    if (min_kc < 8) {
        min_kc = 8;
    }
    sd_x11_key_state_t state;
    query_key_state(dpy, &state);
    bool has_altgr = altgr_keycode(dpy) != 0 && state.altgr_mask != 0;
    static const unsigned char candidates[] = {
        0, SD_MOD_SHIFT, SD_MOD_ALTGR, (unsigned char)(SD_MOD_SHIFT | SD_MOD_ALTGR)
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        unsigned char mods = candidates[i];
        if ((mods & SD_MOD_ALTGR) != 0 && !has_altgr) {
            continue;
        }
        for (int kc = min_kc; kc <= max_kc; kc++) {
            if (lookup_keysym(dpy, &state, (KeyCode)kc, mods) == target) {
                if (kc_out != NULL) {
                    *kc_out = (KeyCode)kc;
                }
                if (mods_out != NULL) {
                    *mods_out = mods;
                }
                return true;
            }
        }
    }
    return false;
}

static bool held_get(const sd_x11_t *x, KeyCode kc)
{
    return (x->keys_held[(unsigned int)kc >> 3] & (unsigned char)(1u << ((unsigned int)kc & 7u))) != 0;
}

static void held_set(sd_x11_t *x, KeyCode kc, bool held)
{
    unsigned char bit = (unsigned char)(1u << ((unsigned int)kc & 7u));
    if (held) {
        x->keys_held[(unsigned int)kc >> 3] |= bit;
    } else {
        x->keys_held[(unsigned int)kc >> 3] &= (unsigned char)~bit;
    }
}

static bool fake_key(sd_x11_t *x, KeyCode kc, bool down)
{
    return XTestFakeKeyEvent(x->dpy, (unsigned int)kc, down ? True : False, CurrentTime) != 0;
}

/* Tap one key with explicit Shift/AltGr modifiers and sync. */
static int tap_key_with_mods(sd_context_t *ctx, KeyCode kc, unsigned char mods, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    Display *dpy = x->dpy;
    KeyCode shift_kc = 0;
    KeyCode altgr_kc = 0;
    if ((mods & SD_MOD_SHIFT) != 0) {
        shift_kc = XKeysymToKeycode(dpy, XK_Shift_L);
        if (shift_kc == 0) {
            sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                         "No Shift key is mapped in the current keyboard layout.");
            return SD_ERR;
        }
    }
    if ((mods & SD_MOD_ALTGR) != 0) {
        altgr_kc = altgr_keycode(dpy);
        if (altgr_kc == 0) {
            sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                         "No AltGr/Level3 key is mapped in the current keyboard layout.");
            return SD_ERR;
        }
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    /* Do not toggle a modifier that the caller already holds (e.g. keyboard_hold SHIFT). */
    bool press_shift = shift_kc != 0 && !held_get(x, shift_kc);
    bool press_altgr = altgr_kc != 0 && !held_get(x, altgr_kc);
    if (!press_shift) {
        shift_kc = 0;
    }
    if (!press_altgr) {
        altgr_kc = 0;
    }
    bool ok = true;
    if (ok && shift_kc != 0) {
        ok = fake_key(x, shift_kc, true);
    }
    if (ok && altgr_kc != 0) {
        ok = fake_key(x, altgr_kc, true);
    }
    if (ok) {
        ok = fake_key(x, kc, true);
    }
    if (ok) {
        ok = fake_key(x, kc, false);
    }
    if (altgr_kc != 0) {
        ok = fake_key(x, altgr_kc, false) && ok;
    }
    if (shift_kc != 0) {
        ok = fake_key(x, shift_kc, false) && ok;
    }
    int occurred = sd_x11_trap_end(dpy, &trap);
    if (!ok || occurred) {
        if (occurred) {
            sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "XTestFakeKeyEvent");
        } else {
            sd_error_set(err, SD_ECODE_INPUT_FAILED, "The X server rejected a key event.");
        }
        return SD_ERR;
    }
    return SD_OK;
}

static int find_spare_keycode(sd_x11_t *x, KeyCode *spare_out)
{
    int min_kc = 8;
    int max_kc = 255;
    XDisplayKeycodes(x->dpy, &min_kc, &max_kc);
    if (max_kc > 255) {
        max_kc = 255;
    }
    if (min_kc < 8) {
        min_kc = 8;
    }
    int per = 0;
    int count = max_kc - min_kc + 1;
    KeySym *map = XGetKeyboardMapping(x->dpy, (KeyCode)min_kc, (unsigned int)count, &per);
    if (map == NULL || per <= 0) {
        if (map != NULL) {
            XFree(map);
        }
        return 0;
    }
    KeyCode spare = 0;
    for (int kc = max_kc; kc >= min_kc; kc--) {
        const KeySym *row = map + (size_t)(kc - min_kc) * (size_t)per;
        bool unused = true;
        for (int j = 0; j < per; j++) {
            if (row[j] != NoSymbol) {
                unused = false;
                break;
            }
        }
        if (unused) {
            spare = (KeyCode)kc;
            break;
        }
    }
    XFree(map);
    if (spare == 0) {
        return 0;
    }
    if (spare_out != NULL) {
        *spare_out = spare;
    }
    return 1;
}

/* Restore the saved keymap row for a temporary Unicode remap. */
static int restore_remap(sd_x11_t *x, sd_error_t *err)
{
    if (!x->remap_active) {
        return SD_OK;
    }
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    XChangeKeyboardMapping(x->dpy, x->remap_keycode, x->remap_per, x->remap_syms, 1);
    XSync(x->dpy, False);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED,
                               "XChangeKeyboardMapping (restore)");
        return SD_ERR;
    }
    free(x->remap_syms);
    x->remap_syms = NULL;
    x->remap_per = 0;
    x->remap_keycode = 0;
    x->remap_active = false;
    return SD_OK;
}

/*
 * Type one code point that is not present in the layout by temporarily mapping
 * an unused keycode to its Unicode keysym, tapping it, and restoring the map.
 * The saved mapping stays in the context until the restore succeeds, so
 * release_all_keys() can retry it if an error or signal interrupts the action.
 */
static int type_via_remap(sd_context_t *ctx, uint32_t cp, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    Display *dpy = x->dpy;
    if (x->remap_active) {
        if (restore_remap(x, err) != SD_OK) {
            return SD_ERR;
        }
    }
    int min_kc = 8;
    int max_kc = 255;
    XDisplayKeycodes(dpy, &min_kc, &max_kc);
    if (max_kc > 255) {
        max_kc = 255;
    }
    if (min_kc < 8) {
        min_kc = 8;
    }
    int per = 0;
    int count = max_kc - min_kc + 1;
    KeySym *map = XGetKeyboardMapping(dpy, (KeyCode)min_kc, (unsigned int)count, &per);
    if (map == NULL || per <= 0) {
        if (map != NULL) {
            XFree(map);
        }
        sd_error_set(err, SD_ECODE_UNSUPPORTED_CHARACTER,
                     "Cannot read the keyboard mapping to type U+%04X.", cp);
        return SD_ERR;
    }
    KeyCode spare = 0;
    size_t spare_index = 0;
    for (int kc = max_kc; kc >= min_kc; kc--) {
        size_t index = (size_t)(kc - min_kc);
        const KeySym *row = map + index * (size_t)per;
        bool unused = true;
        for (int j = 0; j < per; j++) {
            if (row[j] != NoSymbol) {
                unused = false;
                break;
            }
        }
        if (unused) {
            spare = (KeyCode)kc;
            spare_index = index;
            break;
        }
    }
    if (spare == 0) {
        XFree(map);
        sd_error_set(err, SD_ECODE_UNSUPPORTED_CHARACTER,
                     "Character U+%04X is not available in the current keyboard layout and no "
                     "spare keycode can be remapped.", cp);
        return SD_ERR;
    }

    KeySym *saved = sd_calloc((size_t)per, sizeof(KeySym));
    memcpy(saved, map + spare_index * (size_t)per, (size_t)per * sizeof(KeySym));
    XFree(map);
    x->remap_syms = saved;
    x->remap_per = per;
    x->remap_keycode = spare;
    x->remap_active = true;

    KeySym sym = keysym_for_codepoint(cp);
    KeySym *new_syms = sd_calloc((size_t)per, sizeof(KeySym));
    new_syms[0] = sym;
    if (per > 1) {
        new_syms[1] = sym;
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    XChangeKeyboardMapping(dpy, spare, per, new_syms, 1);
    XSync(dpy, False);
    int map_occurred = sd_x11_trap_end(dpy, &trap);
    free(new_syms);
    if (map_occurred) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED,
                               "XChangeKeyboardMapping (temporary remap)");
        /* The server rejected the new map, so the old mapping is still in place. */
        free(x->remap_syms);
        x->remap_syms = NULL;
        x->remap_active = false;
        return SD_ERR;
    }

    sd_xtrap_t tap_trap;
    sd_x11_trap_begin(&tap_trap);
    bool ok_down = fake_key(x, spare, true);
    bool ok_up = fake_key(x, spare, false);
    if (ok_down && ok_up) {
        XSync(dpy, False);
    }
    int tap_occurred = sd_x11_trap_end(dpy, &tap_trap);

    /*
     * The focused client translates the keycode with the current mapping when
     * it reads the event. Keep the temporary mapping in place briefly so the
     * client does not see the restored (empty) keycode for this character.
     */
    if (ok_down && ok_up && !tap_occurred) {
        sd_sleep_ms(40);
    }

    sd_error_t restore_err;
    sd_error_clear(&restore_err);
    int restore_rc = restore_remap(x, &restore_err);
    if (restore_rc != SD_OK) {
        sd_error_copy(err, &restore_err);
        return SD_ERR;
    }
    if (!ok_down || !ok_up || tap_occurred) {
        if (tap_occurred) {
            sd_x11_error_from_trap(err, &tap_trap, SD_ECODE_INPUT_FAILED,
                                   "XTestFakeKeyEvent (remapped character)");
        } else {
            sd_error_set(err, SD_ECODE_INPUT_FAILED, "The X server rejected a key event.");
        }
        return SD_ERR;
    }
    return SD_OK;
}

int sd_x11_type_text(sd_context_t *ctx, const char *text, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    if (x->dpy == NULL || !x->has_xtest) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "XTest input injection is not available on this X server.");
        return SD_ERR;
    }
    if (text == NULL) {
        text = "";
    }

    size_t length = strlen(text);
    size_t cp_capacity = length > 0 ? length : 1;
    uint32_t *codepoints = sd_malloc(cp_capacity * sizeof(uint32_t));
    size_t cp_count = 0;

    size_t offset = 0;
    while (offset < length) {
        uint32_t cp = 0;
        size_t used = sd_utf8_decode(text + offset, length - offset, &cp);
        if (used == 0) {
            free(codepoints);
            sd_error_set(err, SD_ECODE_INVALID_TEXT, "Text is not valid UTF-8.");
            return SD_ERR;
        }
        codepoints[cp_count++] = cp;
        offset += used;
    }

    sd_type_op_t *ops = sd_calloc(cp_count > 0 ? cp_count : 1, sizeof(*ops));
    bool need_remap = false;
    int result = SD_OK;

    for (size_t i = 0; i < cp_count; i++) {
        uint32_t cp = codepoints[i];
        sd_type_op_t *op = &ops[i];
        op->codepoint = cp;

        if (cp == '\r') {
            op->kind = SD_TYPE_SKIP;
            continue;
        }

        KeySym target = NoSymbol;
        bool literal = false;
        if (cp == '\n') {
            target = XK_Return;
        } else if (cp == '\t') {
            target = XK_Tab;
        } else {
            if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F)) {
                sd_error_set(err, SD_ECODE_UNSUPPORTED_CHARACTER,
                             "Character U+%04X is a control character and cannot be typed with "
                             "keyboard_type; use keyboard_press for special keys.", cp);
                result = SD_ERR;
                break;
            }
            target = keysym_for_codepoint(cp);
            literal = true;
        }

        if (find_keysym_key(x, target, &op->keycode, &op->mods)) {
            op->kind = SD_TYPE_TAP;
            continue;
        }
        if (!literal) {
            sd_error_set(err, SD_ECODE_INVALID_KEY,
                         "A required special key is not mapped in the current keyboard layout.");
            result = SD_ERR;
            break;
        }
        if (!need_remap) {
            need_remap = true;
            if (!find_spare_keycode(x, NULL)) {
                sd_error_set(err, SD_ECODE_UNSUPPORTED_CHARACTER,
                             "Character U+%04X is not available in the current keyboard layout "
                             "and no spare keycode can be remapped.", cp);
                result = SD_ERR;
                break;
            }
        }
        op->kind = SD_TYPE_REMAP;
    }

    if (result == SD_OK) {
        /* All characters are validated; nothing is typed if validation failed. */
        for (size_t i = 0; i < cp_count; i++) {
            if (sd_action_timed_out(ctx)) {
                sd_error_set(err, SD_ECODE_ACTION_TIMEOUT,
                             "Typing exceeded the action_timeout_ms limit of %d ms.",
                             ctx->config.action_timeout_ms);
                result = SD_ERR;
                break;
            }
            const sd_type_op_t *op = &ops[i];
            if (op->kind == SD_TYPE_SKIP) {
                continue;
            }
            if (op->kind == SD_TYPE_TAP) {
                result = tap_key_with_mods(ctx, op->keycode, op->mods, err);
            } else if (op->kind == SD_TYPE_REMAP) {
                result = type_via_remap(ctx, op->codepoint, err);
            }
            if (result != SD_OK) {
                break;
            }
            if (ctx->config.typing_delay_ms > 0) {
                int delay = ctx->config.typing_delay_ms;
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
            sd_error_set(err, SD_ECODE_ACTION_TIMEOUT,
                         "Typing exceeded the action_timeout_ms limit of %d ms.",
                         ctx->config.action_timeout_ms);
            result = SD_ERR;
        }
    }

    free(ops);
    free(codepoints);
    return result;
}

static int physical_keycode(sd_context_t *ctx, const char *key, KeyCode *kc_out, KeySym *sym_out,
                            sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    char name[SD_KEY_NAME_MAX];
    if (!copy_trimmed(key, name, sizeof(name), err, SD_ECODE_INVALID_KEY,
                      "Key name is empty or too long.")) {
        return SD_ERR;
    }
    KeySym sym = NoSymbol;
    if (!name_to_keysym(name, &sym)) {
        sd_error_set(err, SD_ECODE_INVALID_KEY, "Unknown key name.");
        return SD_ERR;
    }
    KeyCode kc = XKeysymToKeycode(x->dpy, sym);
    if (kc == 0) {
        sd_error_set(err, SD_ECODE_INVALID_KEY,
                     "The key is not mapped in the current keyboard layout.");
        return SD_ERR;
    }
    if (kc_out != NULL) {
        *kc_out = kc;
    }
    if (sym_out != NULL) {
        *sym_out = sym;
    }
    return SD_OK;
}

int sd_x11_key_tap(sd_context_t *ctx, const char *key, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    if (!x->has_xtest) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "XTest input injection is not available on this X server.");
        return SD_ERR;
    }
    char name[SD_KEY_NAME_MAX];
    if (!copy_trimmed(key, name, sizeof(name), err, SD_ECODE_INVALID_KEY,
                      "Key name is empty or too long.")) {
        return SD_ERR;
    }
    KeySym sym = NoSymbol;
    if (name_to_keysym(name, &sym)) {
        KeyCode kc = 0;
        unsigned char mods = 0;
        if (find_keysym_key(x, sym, &kc, &mods)) {
            return tap_key_with_mods(ctx, kc, mods, err);
        }
        uint32_t cp = 0;
        if (!lookup_alias(name, NULL) && single_codepoint(name, &cp)) {
            return type_via_remap(ctx, cp, err);
        }
        sd_error_set(err, SD_ECODE_INVALID_KEY,
                     "The key is not mapped in the current keyboard layout.");
        return SD_ERR;
    }
    sd_error_set(err, SD_ECODE_INVALID_KEY, "Unknown key name.");
    return SD_ERR;
}

static int hold_or_release(sd_context_t *ctx, const char *key, bool down, bool *changed,
                           sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    if (!x->has_xtest) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "XTest input injection is not available on this X server.");
        return SD_ERR;
    }

    KeyCode kc = 0;
    if (physical_keycode(ctx, key, &kc, NULL, err) != SD_OK) {
        return SD_ERR;
    }
    if (kc < 8) {
        sd_error_set(err, SD_ECODE_INVALID_KEY, "Keycode is outside the usable range.");
        return SD_ERR;
    }

    bool was_held = held_get(x, kc);
    if (down && was_held) {
        if (changed != NULL) {
            *changed = false;
        }
        return SD_OK;
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    bool ok = fake_key(x, kc, down);
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (!ok || occurred) {
        if (occurred) {
            sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "XTestFakeKeyEvent");
        } else {
            sd_error_set(err, SD_ECODE_INPUT_FAILED, "The X server rejected a key event.");
        }
        return SD_ERR;
    }

    if (down) {
        held_set(x, kc, true);
        if (changed != NULL) {
            *changed = true;
        }
    } else {
        held_set(x, kc, false);
        /* A release is always injected; changed tells whether this context held it. */
        if (changed != NULL) {
            *changed = was_held;
        }
    }
    return SD_OK;
}

int sd_x11_key_hold(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err)
{
    return hold_or_release(ctx, key, true, changed, err);
}

int sd_x11_key_release(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err)
{
    return hold_or_release(ctx, key, false, changed, err);
}

int sd_x11_hotkey(sd_context_t *ctx, const char *combo, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    if (!x->has_xtest) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                     "XTest input injection is not available on this X server.");
        return SD_ERR;
    }

    char buffer[SD_KEY_COMBO_MAX];
    if (!copy_trimmed(combo, buffer, sizeof(buffer), err, SD_ECODE_INVALID_KEY_COMBO,
                      "Key combination is empty or too long.")) {
        return SD_ERR;
    }

    KeyCode keycodes[SD_KEY_COMBO_KEYS_MAX];
    size_t key_count = 0;
    char *cursor = buffer;
    for (;;) {
        char *plus = strchr(cursor, '+');
        if (plus != NULL) {
            *plus = '\0';
        }
        char part[SD_KEY_NAME_MAX];
        sd_error_t part_err;
        sd_error_clear(&part_err);
        if (!copy_trimmed(cursor, part, sizeof(part), &part_err, SD_ECODE_INVALID_KEY_COMBO,
                          "Key combination contains an empty or too-long key.")) {
            sd_error_copy(err, &part_err);
            return SD_ERR;
        }
        if (key_count >= SD_KEY_COMBO_KEYS_MAX) {
            sd_error_set(err, SD_ECODE_INVALID_KEY_COMBO, "A hotkey can contain at most %d keys.",
                         SD_KEY_COMBO_KEYS_MAX);
            return SD_ERR;
        }
        KeySym sym = NoSymbol;
        if (!name_to_keysym(part, &sym)) {
            sd_error_set(err, SD_ECODE_INVALID_KEY_COMBO, "Key combination contains an unknown key.");
            return SD_ERR;
        }
        KeyCode kc = XKeysymToKeycode(x->dpy, sym);
        if (kc == 0) {
            sd_error_set(err, SD_ECODE_INVALID_KEY_COMBO,
                         "Key combination contains a key that is not mapped in the current layout.");
            return SD_ERR;
        }
        for (size_t i = 0; i < key_count; i++) {
            if (keycodes[i] == kc) {
                sd_error_set(err, SD_ECODE_INVALID_KEY_COMBO,
                             "Key combination contains the same key more than once.");
                return SD_ERR;
            }
        }
        if (held_get(x, kc)) {
            sd_error_set(err, SD_ECODE_INVALID_STATE,
                         "A key in the combination is already held by this session; release it first.");
            return SD_ERR;
        }
        keycodes[key_count++] = kc;
        if (plus == NULL) {
            break;
        }
        cursor = plus + 1;
    }

    if (key_count < 2) {
        sd_error_set(err, SD_ECODE_INVALID_KEY_COMBO,
                     "A hotkey must contain at least two keys joined by '+'.");
        return SD_ERR;
    }

    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    bool ok = true;
    size_t pressed = 0;
    for (size_t i = 0; i < key_count; i++) {
        if (!fake_key(x, keycodes[i], true)) {
            ok = false;
            break;
        }
        pressed++;
    }
    for (size_t i = pressed; i > 0; i--) {
        if (!fake_key(x, keycodes[i - 1], false)) {
            ok = false;
        }
    }
    int occurred = sd_x11_trap_end(x->dpy, &trap);
    if (!ok || occurred) {
        if (occurred) {
            sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED, "XTestFakeKeyEvent (hotkey)");
        } else {
            sd_error_set(err, SD_ECODE_INPUT_FAILED, "The X server rejected a hotkey event.");
        }
        return SD_ERR;
    }
    /* Give the focused application a moment to react to the shortcut before
       the next action arrives (for example a browser focusing its address bar
       after Ctrl+L). Without this pause, fast follow-up typing can be lost. */
    XSync(x->dpy, False);
    sd_sleep_ms(40);
    return SD_OK;
}

void sd_x11_keyboard_cleanup(sd_context_t *ctx)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        return;
    }
    if (x->remap_active) {
        sd_error_t local;
        sd_error_clear(&local);
        if (restore_remap(x, &local) != SD_OK) {
            SD_LOGW("Cannot restore the temporary keyboard mapping: %s", local.message);
        }
    }
}

void sd_x11_keyboard_release_all(sd_context_t *ctx)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        return;
    }

    if (x->has_xtest) {
        bool any = false;
        for (int kc = 8; kc <= 255; kc++) {
            if (held_get(x, (KeyCode)kc)) {
                any = true;
                break;
            }
        }
        if (any) {
            sd_xtrap_t trap;
            sd_x11_trap_begin(&trap);
            for (int kc = 8; kc <= 255; kc++) {
                if (held_get(x, (KeyCode)kc)) {
                    (void)fake_key(x, (KeyCode)kc, false);
                    held_set(x, (KeyCode)kc, false);
                }
            }
            int occurred = sd_x11_trap_end(x->dpy, &trap);
            if (occurred) {
                SD_LOGW("X11 error while releasing held keys: %s",
                        sd_x11_error_name(trap.error_code));
            }
        }
    }

    if (x->remap_active) {
        sd_error_t local;
        sd_error_clear(&local);
        if (restore_remap(x, &local) != SD_OK) {
            SD_LOGW("Cannot restore the temporary keyboard mapping: %s", local.message);
        }
    }
}
