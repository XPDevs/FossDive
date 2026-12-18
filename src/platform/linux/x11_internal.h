/*
 * FossDive -- Linux/X11 backend internals.
 */
#ifndef FOSSDIVE_X11_INTERNAL_H
#define FOSSDIVE_X11_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/Xcomposite.h>

#include "../../internal.h"

typedef struct sd_x11_atoms {
    Atom net_supported;
    Atom net_supporting_wm_check;
    Atom net_client_list;
    Atom net_active_window;
    Atom net_wm_name;
    Atom utf8_string;
    Atom net_wm_state;
    Atom net_wm_state_hidden;
    Atom net_wm_state_maximized_vert;
    Atom net_wm_state_maximized_horz;
    Atom net_wm_state_fullscreen;
    Atom net_moveresize_window;
    Atom net_close_window;
    Atom net_frame_extents;
    Atom net_current_desktop;
    Atom net_number_of_desktops;
    Atom net_desktop_names;
    Atom net_wm_desktop;
    Atom wm_protocols;
    Atom wm_delete_window;
    Atom wm_state;
    Atom wm_change_state;
} sd_x11_atoms_t;

typedef struct sd_x11_shm {
    bool attached;
    XShmSegmentInfo info;
    XImage *image;
    int width;
    int height;
} sd_x11_shm_t;

typedef struct sd_x11 {
    Display *dpy;
    int screen;
    Window root;
    Visual *visual;
    int depth;
    double scale;

    bool has_xtest;
    bool has_shm;
    bool has_randr;
    bool has_composite;
    bool has_xfixes;
    bool has_shape;

    sd_x11_atoms_t atoms;
    sd_x11_shm_t shm;

    /* Agent-owned on-screen cursor overlay. */
    Window overlay;
    GC overlay_gc;
    XImage *overlay_img;
    int overlay_x;
    int overlay_y;
    bool overlay_mapped;
    uint8_t *overlay_arrow; /* RGBA pixels decoded from the cursor PNG asset */
    int overlay_arrow_w;
    int overlay_arrow_h;

    /* Physical keycodes currently held by this context, 8..255. */
    unsigned char keys_held[32];

    /* Temporary keymap used for Unicode characters missing from the layout. */
    bool remap_active;
    KeyCode remap_keycode;
    KeySym *remap_syms;
    int remap_per;

    /* Long-lived clipboard selection owner helper process. */
    pid_t clipboard_pid;
} sd_x11_t;

/* X error trapping. Only one Xlib trap can be active at a time; traps nest. */
typedef struct sd_xtrap {
    struct sd_xtrap *prev;
    bool occurred;
    int error_code;
    unsigned char request_code;
    unsigned char minor_code;
    unsigned long resource_id;
} sd_xtrap_t;

void sd_x11_trap_begin(sd_xtrap_t *trap);
/* Synchronizes the display, restores the previous trap and returns occurred. */
int sd_x11_trap_end(Display *dpy, sd_xtrap_t *trap);
void sd_x11_error_from_trap(sd_error_t *err, const sd_xtrap_t *trap,
                            const char *fallback_code, const char *what);
const char *sd_x11_error_name(int code);

/* x11.c */
sd_x11_t *sd_x11_platform(sd_context_t *ctx);
Display *sd_x11_display(sd_context_t *ctx);

/* display.c */
int sd_x11_get_displays(sd_context_t *ctx, sd_displays_t *out, sd_error_t *err);
double sd_x11_query_scale(Display *dpy);

/* capture.c */
int sd_x11_capture_region(sd_context_t *ctx, int x, int y, int width, int height,
                          sd_image_t *out, sd_error_t *err);
int sd_x11_capture_window(sd_context_t *ctx, unsigned long window,
                          sd_image_t *out, sd_error_t *err);
void sd_x11_capture_cleanup(sd_context_t *ctx);

/* mouse.c */
int sd_x11_cursor_get(sd_context_t *ctx, int *x, int *y, int *screen, sd_error_t *err);
int sd_x11_cursor_move_abs(sd_context_t *ctx, int x, int y, sd_error_t *err);
int sd_x11_cursor_move_rel(sd_context_t *ctx, int dx, int dy, sd_error_t *err);
int sd_x11_mouse_button(sd_context_t *ctx, int button, bool down, sd_error_t *err);
int sd_x11_mouse_scroll(sd_context_t *ctx, int direction, int amount, sd_error_t *err);

/* keyboard.c */
int sd_x11_type_text(sd_context_t *ctx, const char *text, sd_error_t *err);
int sd_x11_key_tap(sd_context_t *ctx, const char *key, sd_error_t *err);
int sd_x11_key_hold(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err);
int sd_x11_key_release(sd_context_t *ctx, const char *key, bool *changed, sd_error_t *err);
int sd_x11_hotkey(sd_context_t *ctx, const char *combo, sd_error_t *err);
void sd_x11_keyboard_release_all(sd_context_t *ctx);
void sd_x11_keyboard_cleanup(sd_context_t *ctx);

/* window.c */
int sd_x11_window_list(sd_context_t *ctx, sd_window_list_t *list, sd_error_t *err);
int sd_x11_window_get(sd_context_t *ctx, unsigned long id, sd_window_info_t *info,
                      sd_error_t *err);
int sd_x11_window_active(sd_context_t *ctx, sd_window_info_t *info, bool *has_window,
                         sd_error_t *err);
int sd_x11_window_focus(sd_context_t *ctx, unsigned long id, sd_error_t *err);
int sd_x11_window_move(sd_context_t *ctx, unsigned long id, int x, int y, sd_error_t *err);
int sd_x11_window_resize(sd_context_t *ctx, unsigned long id, int width, int height,
                         sd_error_t *err);
int sd_x11_window_minimize(sd_context_t *ctx, unsigned long id, sd_error_t *err);
int sd_x11_window_maximize(sd_context_t *ctx, unsigned long id, sd_error_t *err);
int sd_x11_window_restore(sd_context_t *ctx, unsigned long id, sd_error_t *err);
int sd_x11_window_fullscreen(sd_context_t *ctx, unsigned long id, bool fullscreen,
                             sd_error_t *err);
int sd_x11_window_close(sd_context_t *ctx, unsigned long id, bool *closed, sd_error_t *err);
int sd_x11_workspace_list(sd_context_t *ctx, sd_workspace_list_t *list, sd_error_t *err);
int sd_x11_workspace_switch(sd_context_t *ctx, int index, sd_error_t *err);
int sd_x11_window_move_to_workspace(sd_context_t *ctx, unsigned long id, int index,
                                    sd_error_t *err);

/* clipboard.c */
int sd_x11_clipboard_get(sd_context_t *ctx, char **text, sd_error_t *err);
int sd_x11_clipboard_set(sd_context_t *ctx, const char *text, sd_error_t *err);
void sd_x11_clipboard_cleanup(sd_context_t *ctx);

/* overlay.c */
int sd_x11_overlay_show(sd_context_t *ctx, bool visible, int x, int y, sd_error_t *err);
int sd_x11_overlay_move(sd_context_t *ctx, int x, int y, sd_error_t *err);
int sd_x11_overlay_jump(sd_context_t *ctx, int x, int y, sd_error_t *err);
int sd_x11_overlay_pulse(sd_context_t *ctx, sd_error_t *err);
void sd_x11_overlay_cleanup(sd_context_t *ctx);

/* dialog.c */
int sd_x11_permission_prompt(sd_context_t *ctx, const char *title, const char *message,
                             bool *granted, bool *timed_out, sd_error_t *err);

#endif /* FOSSDIVE_X11_INTERNAL_H */
