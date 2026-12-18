/*
 * FossDive -- X11 clipboard get/set.
 *
 * Setting the clipboard forks a small helper process that owns the CLIPBOARD
 * selection and serves UTF8_STRING/STRING/TEXT requests until it is replaced
 * or the context closes. Reading the clipboard uses a temporary unmapped window
 * and XConvertSelection with a bounded wait.
 */
#include "x11_internal.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define SD_CLIPBOARD_TIMEOUT_MS 2000u

static bool write_full(int fd, const void *data, size_t length)
{
    const unsigned char *cursor = (const unsigned char *)data;
    while (length > 0) {
        ssize_t written = write(fd, cursor, length);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (written == 0) {
            return false;
        }
        cursor += written;
        length -= (size_t)written;
    }
    return true;
}

static void clipboard_child(Display *old_dpy, int ready_fd, int text_fd, const char *display_name)
{
    /* The session installs signal handlers; the helper must keep defaults so
     * SIGTERM from clipboard_stop_helper ends it promptly. */
    (void)signal(SIGINT, SIG_DFL);
    (void)signal(SIGTERM, SIG_DFL);
    (void)signal(SIGUSR1, SIG_DFL);
    (void)signal(SIGPIPE, SIG_DFL);
    int old_fd = ConnectionNumber(old_dpy);
    if (old_fd >= 0) {
        close(old_fd);
    }
    Display *dpy = XOpenDisplay(display_name);
    if (dpy == NULL) {
        char status = '0';
        (void)write_full(ready_fd, &status, 1);
        _exit(1);
    }

    Window win = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, 1, 1, 0, 0, 0);
    Atom clipboard = XInternAtom(dpy, "CLIPBOARD", False);
    Atom utf8 = XInternAtom(dpy, "UTF8_STRING", False);
    Atom targets = XInternAtom(dpy, "TARGETS", False);
    Atom text_atom = XInternAtom(dpy, "TEXT", False);
    XSetSelectionOwner(dpy, clipboard, win, CurrentTime);
    XSync(dpy, False);
    if (XGetSelectionOwner(dpy, clipboard) != win) {
        char status = '0';
        (void)write_full(ready_fd, &status, 1);
        _exit(1);
    }
    char status = '1';
    if (!write_full(ready_fd, &status, 1)) {
        _exit(1);
    }

    size_t capacity = 4096;
    size_t length = 0;
    char *text = malloc(capacity);
    if (text == NULL) {
        _exit(1);
    }
    for (;;) {
        if (length == capacity) {
            if (capacity > SD_CLIPBOARD_MAX_BYTES) {
                free(text);
                _exit(1);
            }
            size_t next = capacity * 2;
            if (next > SD_CLIPBOARD_MAX_BYTES + 1) {
                next = SD_CLIPBOARD_MAX_BYTES + 1;
            }
            char *grown = realloc(text, next);
            if (grown == NULL) {
                free(text);
                _exit(1);
            }
            text = grown;
            capacity = next;
        }
        ssize_t got = read(text_fd, text + length, capacity - length);
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            free(text);
            _exit(1);
        }
        if (got == 0) {
            break;
        }
        length += (size_t)got;
        if (length > SD_CLIPBOARD_MAX_BYTES) {
            free(text);
            _exit(1);
        }
    }
    close(text_fd);

    for (;;) {
        XEvent event;
        XNextEvent(dpy, &event);
        if (event.type == SelectionRequest) {
            XSelectionRequestEvent *req = &event.xselectionrequest;
            XSelectionEvent response;
            memset(&response, 0, sizeof(response));
            response.type = SelectionNotify;
            response.requestor = req->requestor;
            response.selection = req->selection;
            response.target = req->target;
            response.time = req->time;
            response.property = None;
            Atom property = req->property != None ? req->property : req->target;
            if (req->target == targets) {
                Atom supported[4] = {targets, utf8, XA_STRING, text_atom};
                XChangeProperty(dpy, req->requestor, property, XA_ATOM, 32, PropModeReplace,
                                (unsigned char *)supported, 4);
                response.property = property;
            } else if (req->target == utf8 || req->target == XA_STRING ||
                       req->target == text_atom) {
                Atom type = req->target == XA_STRING ? XA_STRING : utf8;
                XChangeProperty(dpy, req->requestor, property, type, 8, PropModeReplace,
                                (unsigned char *)(length > 0 ? text : ""), (int)length);
                response.property = property;
            }
            XSendEvent(dpy, req->requestor, False, NoEventMask, (XEvent *)&response);
            XFlush(dpy);
        } else if (event.type == SelectionClear) {
            break;
        }
    }
    XCloseDisplay(dpy);
    free(text);
    _exit(0);
}

static void clipboard_stop_helper(sd_x11_t *x)
{
    if (x == NULL || x->clipboard_pid <= 0) {
        return;
    }
    pid_t pid = x->clipboard_pid;
    x->clipboard_pid = 0;
    (void)kill(pid, SIGTERM);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
}

void sd_x11_clipboard_cleanup(sd_context_t *ctx)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    clipboard_stop_helper(x);
}

int sd_x11_clipboard_set(sd_context_t *ctx, const char *text, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    if (text == NULL) {
        text = "";
    }
    size_t length = strlen(text);
    if (length > SD_CLIPBOARD_MAX_BYTES) {
        sd_error_set(err, SD_ECODE_INVALID_TEXT,
                     "Clipboard text is %zu bytes; the limit is %u bytes.", length,
                     SD_CLIPBOARD_MAX_BYTES);
        return SD_ERR;
    }
    if (!sd_utf8_validate(text, length)) {
        sd_error_set(err, SD_ECODE_INVALID_TEXT, "Clipboard text is not valid UTF-8.");
        return SD_ERR;
    }

    clipboard_stop_helper(x);

    char *display_name = sd_strdup(DisplayString(x->dpy));
    int ready_pipe[2];
    int text_pipe[2];
    if (pipe(ready_pipe) != 0) {
        free(display_name);
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "Cannot create clipboard pipe: %s",
                     strerror(errno));
        return SD_ERR;
    }
    if (pipe(text_pipe) != 0) {
        int saved = errno;
        close(ready_pipe[0]);
        close(ready_pipe[1]);
        free(display_name);
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "Cannot create clipboard pipe: %s",
                     strerror(saved));
        return SD_ERR;
    }

    pid_t pid = fork();
    if (pid < 0) {
        int saved = errno;
        close(ready_pipe[0]);
        close(ready_pipe[1]);
        close(text_pipe[0]);
        close(text_pipe[1]);
        free(display_name);
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "Cannot start clipboard helper: %s",
                     strerror(saved));
        return SD_ERR;
    }
    if (pid == 0) {
        close(ready_pipe[0]);
        close(text_pipe[1]);
        clipboard_child(x->dpy, ready_pipe[1], text_pipe[0], display_name);
    }

    close(ready_pipe[1]);
    close(text_pipe[0]);
    free(display_name);

    char status = 0;
    ssize_t got = 0;
    for (;;) {
        got = read(ready_pipe[0], &status, 1);
        if (got < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    close(ready_pipe[0]);
    if (got != 1 || status != '1') {
        close(text_pipe[1]);
        int child_status = 0;
        while (waitpid(pid, &child_status, 0) < 0 && errno == EINTR) {
        }
        sd_error_set(err, SD_ECODE_INPUT_FAILED,
                     "Cannot own the X11 clipboard selection; another process may be holding it.");
        return SD_ERR;
    }

    bool wrote = write_full(text_pipe[1], text, length);
    close(text_pipe[1]);
    if (!wrote) {
        (void)kill(pid, SIGTERM);
        int child_status = 0;
        while (waitpid(pid, &child_status, 0) < 0 && errno == EINTR) {
        }
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "Cannot send text to the clipboard helper.");
        return SD_ERR;
    }
    x->clipboard_pid = pid;
    return SD_OK;
}

static int clipboard_fetch(sd_context_t *ctx, sd_x11_t *x, Window win, Atom selection, Atom target,
                           Atom property, uint64_t deadline, char **out, bool *unavailable,
                           sd_error_t *err)
{
    Display *dpy = x->dpy;
    *unavailable = false;
    XDeleteProperty(dpy, win, property);
    XConvertSelection(dpy, selection, target, property, win, CurrentTime);
    XFlush(dpy);

    for (;;) {
        while (XPending(dpy) > 0) {
            XEvent event;
            XNextEvent(dpy, &event);
            if (event.type != SelectionNotify || event.xselection.requestor != win ||
                event.xselection.selection != selection) {
                continue;
            }
            if (event.xselection.property == None) {
                *unavailable = true;
                return SD_OK;
            }
            Atom actual_type = None;
            int actual_format = 0;
            unsigned long nitems = 0;
            unsigned long bytes_after = 0;
            unsigned char *data = NULL;
            sd_xtrap_t trap;
            sd_x11_trap_begin(&trap);
            int status = XGetWindowProperty(dpy, win, property, 0,
                                            (long)(SD_CLIPBOARD_MAX_BYTES / 4u) + 2, True,
                                            AnyPropertyType, &actual_type, &actual_format, &nitems,
                                            &bytes_after, &data);
            int occurred = sd_x11_trap_end(dpy, &trap);
            if (status != Success || occurred) {
                if (data != NULL) {
                    XFree(data);
                }
                sd_error_set(err, SD_ECODE_INPUT_FAILED, "Cannot read the X11 clipboard property.");
                return SD_ERR;
            }
            if (actual_format != 8) {
                if (data != NULL) {
                    XFree(data);
                }
                sd_error_set(err, SD_ECODE_INPUT_FAILED, "The clipboard data is not text.");
                return SD_ERR;
            }
            if (bytes_after > 0 || nitems > SD_CLIPBOARD_MAX_BYTES) {
                if (data != NULL) {
                    XFree(data);
                }
                sd_error_set(err, SD_ECODE_INVALID_TEXT,
                             "Clipboard text exceeds the %u byte limit.",
                             SD_CLIPBOARD_MAX_BYTES);
                return SD_ERR;
            }
            char *clean = sd_utf8_sanitize_copy(data != NULL ? (const char *)data : "",
                                                (size_t)nitems);
            if (data != NULL) {
                XFree(data);
            }
            *out = clean;
            return SD_OK;
        }

        uint64_t now = sd_now_ms();
        if (sd_action_timed_out(ctx) || now >= deadline) {
            sd_error_set(err, SD_ECODE_INPUT_FAILED,
                         "Timed out waiting for the X11 clipboard owner to respond.");
            return SD_ERR;
        }
        int wait_ms = 50;
        if (deadline > now && deadline - now < (uint64_t)wait_ms) {
            wait_ms = (int)(deadline - now);
        }
        struct pollfd pfd;
        pfd.fd = ConnectionNumber(dpy);
        pfd.events = POLLIN;
        pfd.revents = 0;
        (void)poll(&pfd, 1, wait_ms);
    }
}

int sd_x11_clipboard_get(sd_context_t *ctx, char **text, sd_error_t *err)
{
    if (text == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "No clipboard output pointer was provided.");
        return SD_ERR;
    }
    *text = NULL;
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }
    Display *dpy = x->dpy;
    Atom clipboard = XInternAtom(dpy, "CLIPBOARD", False);
    Atom utf8 = XInternAtom(dpy, "UTF8_STRING", False);
    Atom property = XInternAtom(dpy, "FOSSDIVE_CLIPBOARD", False);

    Window owner = None;
    sd_xtrap_t trap;
    sd_x11_trap_begin(&trap);
    owner = XGetSelectionOwner(dpy, clipboard);
    int owner_error = sd_x11_trap_end(dpy, &trap);
    if (owner_error) {
        sd_error_set(err, SD_ECODE_INPUT_FAILED, "Cannot query the X11 clipboard owner.");
        return SD_ERR;
    }
    if (owner == None) {
        *text = sd_strdup("");
        return SD_OK;
    }

    sd_x11_trap_begin(&trap);
    Window win = XCreateSimpleWindow(dpy, x->root, 0, 0, 1, 1, 0, 0, 0);
    int occurred = sd_x11_trap_end(dpy, &trap);
    if (occurred || win == None) {
        sd_x11_error_from_trap(err, &trap, SD_ECODE_INPUT_FAILED,
                               "XCreateSimpleWindow (clipboard)");
        return SD_ERR;
    }

    uint64_t deadline = sd_now_ms() + SD_CLIPBOARD_TIMEOUT_MS;
    uint64_t remaining = sd_action_remaining_ms(ctx);
    if (remaining != UINT64_MAX) {
        uint64_t cap = sd_now_ms() + remaining;
        if (cap < deadline) {
            deadline = cap;
        }
    }

    char *result = NULL;
    bool unavailable = false;
    int rc = clipboard_fetch(ctx, x, win, clipboard, utf8, property, deadline, &result,
                             &unavailable, err);
    if (rc == SD_OK && unavailable) {
        rc = clipboard_fetch(ctx, x, win, clipboard, XA_STRING, property, deadline, &result,
                             &unavailable, err);
    }
    if (rc == SD_OK && unavailable) {
        sd_error_set(err, SD_ECODE_INPUT_FAILED,
                     "The clipboard owner did not provide text in a supported format.");
        rc = SD_ERR;
    }

    sd_x11_trap_begin(&trap);
    XDestroyWindow(dpy, win);
    (void)sd_x11_trap_end(dpy, &trap);
    XFlush(dpy);

    if (rc != SD_OK) {
        free(result);
        return SD_ERR;
    }
    *text = result != NULL ? result : sd_strdup("");
    return SD_OK;
}
