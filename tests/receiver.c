/*
 * FossDive test receiver.
 *
 * Creates a solid-colour X11 window, logs key/button/motion events, and writes
 * decoded typed UTF-8 text to a separate file. Used only by the test suite.
 */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

typedef struct receiver_options {
    const char *title;
    int x;
    int y;
    int width;
    int height;
    const char *log_path;
    const char *text_path;
} receiver_options_t;

static void encode_utf8(unsigned long cp, char out[5], size_t *len)
{
    if (cp <= 0x7F) {
        out[0] = (char)cp;
        *len = 1;
    } else if (cp <= 0x7FF) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        *len = 2;
    } else if (cp <= 0xFFFF) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        *len = 3;
    } else {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        *len = 4;
    }
}

static int parse_args(int argc, char **argv, receiver_options_t *opts)
{
    memset(opts, 0, sizeof(*opts));
    opts->title = "FossDiveReceiver";
    opts->x = 60;
    opts->y = 60;
    opts->width = 560;
    opts->height = 360;
    opts->log_path = "/tmp/fossdive-receiver.log";
    opts->text_path = "/tmp/fossdive-receiver.txt";
    for (int i = 1; i < argc; i++) {
        if (i + 1 >= argc) {
            return -1;
        }
        const char *key = argv[i];
        const char *value = argv[++i];
        if (strcmp(key, "--title") == 0) {
            opts->title = value;
        } else if (strcmp(key, "--x") == 0) {
            opts->x = atoi(value);
        } else if (strcmp(key, "--y") == 0) {
            opts->y = atoi(value);
        } else if (strcmp(key, "--width") == 0) {
            opts->width = atoi(value);
        } else if (strcmp(key, "--height") == 0) {
            opts->height = atoi(value);
        } else if (strcmp(key, "--log") == 0) {
            opts->log_path = value;
        } else if (strcmp(key, "--text-out") == 0) {
            opts->text_path = value;
        } else {
            return -1;
        }
    }
    return 0;
}

static void log_key(FILE *log, const char *kind, const XKeyEvent *key, KeySym sym)
{
    const char *name = XKeysymToString(sym);
    (void)fprintf(log, "%s keycode=%u keysym=0x%lx name=%s state=0x%x\n", kind,
                  (unsigned)key->keycode, (unsigned long)sym, name != NULL ? name : "(none)",
                  (unsigned)key->state);
    (void)fflush(log);
}

static void write_typed(FILE *text_out, KeySym sym)
{
    char bytes[5];
    size_t len = 0;
    memset(bytes, 0, sizeof(bytes));
    if (sym == XK_Return) {
        bytes[0] = '\n';
        len = 1;
    } else if (sym == XK_Tab) {
        bytes[0] = '\t';
        len = 1;
    } else if (sym >= 0x20 && sym <= 0xFF) {
        encode_utf8((unsigned long)sym, bytes, &len);
    } else if ((sym & 0xFF000000UL) == 0x01000000UL) {
        encode_utf8((unsigned long)(sym & 0x00FFFFFFUL), bytes, &len);
    }
    if (len > 0) {
        (void)fwrite(bytes, 1, len, text_out);
        (void)fflush(text_out);
    }
}

int main(int argc, char **argv)
{
    receiver_options_t opts;
    if (parse_args(argc, argv, &opts) != 0) {
        (void)fprintf(stderr, "usage: receiver [--title T] [--x N] [--y N] [--width N] "
                              "[--height N] [--log FILE] [--text-out FILE]\n");
        return 2;
    }

    Display *dpy = XOpenDisplay(NULL);
    if (dpy == NULL) {
        (void)fprintf(stderr, "receiver: cannot open display\n");
        return 3;
    }
    int screen = DefaultScreen(dpy);
    Window root = RootWindow(dpy, screen);

    FILE *log = fopen(opts.log_path, "w");
    FILE *text_out = fopen(opts.text_path, "w");
    if (log == NULL || text_out == NULL) {
        (void)fprintf(stderr, "receiver: cannot open output files\n");
        if (log != NULL) {
            (void)fclose(log);
        }
        if (text_out != NULL) {
            (void)fclose(text_out);
        }
        XCloseDisplay(dpy);
        return 2;
    }

    XColor color;
    Colormap cmap = DefaultColormap(dpy, screen);
    memset(&color, 0, sizeof(color));
    color.red = 30 * 257;
    color.green = 120 * 257;
    color.blue = 200 * 257;
    if (!XAllocColor(dpy, cmap, &color)) {
        color.pixel = WhitePixel(dpy, screen);
    }

    Window win = XCreateSimpleWindow(dpy, root, opts.x, opts.y, (unsigned int)opts.width,
                                     (unsigned int)opts.height, 0, color.pixel, color.pixel);
    XStoreName(dpy, win, opts.title);

    Atom net_wm_name = XInternAtom(dpy, "_NET_WM_NAME", False);
    Atom utf8_string = XInternAtom(dpy, "UTF8_STRING", False);
    XChangeProperty(dpy, win, net_wm_name, utf8_string, 8, PropModeReplace,
                    (const unsigned char *)opts.title, (int)strlen(opts.title));

    XClassHint class_hint;
    class_hint.res_name = (char *)"fossdive-receiver";
    class_hint.res_class = (char *)"FossDiveReceiver";
    XSetClassHint(dpy, win, &class_hint);

    Atom wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, win, &wm_delete, 1);

    XSizeHints hints;
    memset(&hints, 0, sizeof(hints));
    hints.flags = USPosition | USSize;
    hints.x = opts.x;
    hints.y = opts.y;
    hints.width = opts.width;
    hints.height = opts.height;
    XSetWMNormalHints(dpy, win, &hints);

    XSelectInput(dpy, win,
                 KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask |
                     PointerMotionMask | ExposureMask | StructureNotifyMask);

    XMapRaised(dpy, win);
    XFlush(dpy);

    /* Wait for the window to be mapped and positioned by the window manager. */
    for (;;) {
        XEvent event;
        XNextEvent(dpy, &event);
        if (event.type == MapNotify) {
            break;
        }
    }
    usleep(250000);
    XSync(dpy, False);

    XWindowAttributes attrs;
    XGetWindowAttributes(dpy, win, &attrs);
    int root_x = 0;
    int root_y = 0;
    Window child = None;
    XTranslateCoordinates(dpy, win, root, 0, 0, &root_x, &root_y, &child);
    (void)fprintf(log, "READY id=0x%lx x=%d y=%d width=%d height=%d\n", (unsigned long)win,
                  root_x, root_y, attrs.width, attrs.height);
    (void)fflush(log);
    (void)printf("READY id=0x%lx x=%d y=%d width=%d height=%d\n", (unsigned long)win, root_x,
                 root_y, attrs.width, attrs.height);
    (void)fflush(stdout);

    for (;;) {
        XEvent event;
        XNextEvent(dpy, &event);
        switch (event.type) {
        case Expose:
            if (event.xexpose.count == 0) {
                XClearWindow(dpy, win);
            }
            break;
        case ClientMessage:
            if ((Atom)event.xclient.data.l[0] == wm_delete) {
                (void)fprintf(log, "CLOSE\n");
                (void)fflush(log);
                (void)fclose(log);
                (void)fclose(text_out);
                XCloseDisplay(dpy);
                return 0;
            }
            break;
        case KeyPress: {
            char buffer[16];
            KeySym sym = NoSymbol;
            (void)XLookupString(&event.xkey, buffer, (int)sizeof(buffer), &sym, NULL);
            log_key(log, "KEYPRESS", &event.xkey, sym);
            if ((event.xkey.state & (ControlMask | Mod1Mask | Mod4Mask)) == 0) {
                write_typed(text_out, sym);
            }
            break;
        }
        case KeyRelease: {
            char buffer[16];
            KeySym sym = NoSymbol;
            (void)XLookupString(&event.xkey, buffer, (int)sizeof(buffer), &sym, NULL);
            log_key(log, "KEYRELEASE", &event.xkey, sym);
            break;
        }
        case ButtonPress:
        case ButtonRelease: {
            const char *kind = event.type == ButtonPress ? "BUTTONPRESS" : "BUTTONRELEASE";
            (void)fprintf(log, "%s button=%u x=%d y=%d root_x=%d root_y=%d state=0x%x\n", kind,
                          (unsigned)event.xbutton.button, event.xbutton.x, event.xbutton.y,
                          event.xbutton.x_root, event.xbutton.y_root, (unsigned)event.xbutton.state);
            (void)fflush(log);
            break;
        }
        case MotionNotify:
            if ((event.xmotion.state & (Button1Mask | Button2Mask | Button3Mask)) != 0) {
                (void)fprintf(log, "MOTION x=%d y=%d root_x=%d root_y=%d state=0x%x\n",
                              event.xmotion.x, event.xmotion.y, event.xmotion.x_root,
                              event.xmotion.y_root, (unsigned)event.xmotion.state);
                (void)fflush(log);
            }
            break;
        default:
            break;
        }
    }
}
