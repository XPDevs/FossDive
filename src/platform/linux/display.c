#include "x11_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <X11/Xresource.h>

double sd_x11_query_scale(Display *dpy)
{
    double scale = 1.0;
    char *resources = XResourceManagerString(dpy);
    if (resources == NULL || resources[0] == '\0') {
        return scale;
    }
    XrmDatabase db = XrmGetStringDatabase(resources);
    if (db == NULL) {
        return scale;
    }
    char *type = NULL;
    XrmValue value;
    value.addr = NULL;
    value.size = 0;
    if (XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &value) && value.addr != NULL) {
        char buffer[32];
        size_t len = value.size;
        if (len >= sizeof(buffer)) {
            len = sizeof(buffer) - 1;
        }
        memcpy(buffer, value.addr, len);
        buffer[len] = '\0';
        double dpi = 0.0;
        if (sd_parse_double_strict(buffer, &dpi) && dpi >= 48.0 && dpi <= 960.0) {
            scale = dpi / 96.0;
        }
    }
    XrmDestroyDatabase(db);
    return round(scale * 1000.0) / 1000.0;
}

static void set_monitor_name(sd_display_info_t *display, sd_x11_t *x, Atom name, int index)
{
    if (name != None) {
        char *atom_name = XGetAtomName(x->dpy, name);
        if (atom_name != NULL) {
            char *clean = sd_utf8_sanitize_copy(atom_name, strlen(atom_name));
            (void)sd_strlcpy(display->name, clean, sizeof(display->name));
            free(clean);
            XFree(atom_name);
        }
    }
    if (display->name[0] == '\0') {
        (void)snprintf(display->name, sizeof(display->name), "monitor-%d", index);
    }
}

int sd_x11_get_displays(sd_context_t *ctx, sd_displays_t *out, sd_error_t *err)
{
    sd_x11_t *x = sd_x11_platform(ctx);
    if (x == NULL || x->dpy == NULL) {
        sd_error_set(err, SD_ECODE_DISPLAY_UNAVAILABLE, "The X11 display is not connected.");
        return SD_ERR;
    }

    sd_displays_init(out);
    out->x = 0;
    out->y = 0;
    out->width = DisplayWidth(x->dpy, x->screen);
    out->height = DisplayHeight(x->dpy, x->screen);
    out->scale = x->scale;

    if (x->has_randr) {
        int monitor_count = 0;
        XRRMonitorInfo *monitors = XRRGetMonitors(x->dpy, x->root, True, &monitor_count);
        if (monitors != NULL && monitor_count > 0) {
            bool valid = true;
            for (int i = 0; i < monitor_count; i++) {
                if (monitors[i].width <= 0 || monitors[i].height <= 0) {
                    valid = false;
                    break;
                }
            }
            if (valid) {
                out->items = sd_calloc((size_t)monitor_count, sizeof(*out->items));
                out->count = (size_t)monitor_count;
                bool any_primary = false;
                for (int i = 0; i < monitor_count; i++) {
                    sd_display_info_t *d = &out->items[i];
                    const XRRMonitorInfo *m = &monitors[i];
                    d->id = i;
                    set_monitor_name(d, x, m->name, i);
                    d->x = m->x;
                    d->y = m->y;
                    d->width = m->width;
                    d->height = m->height;
                    d->scale = x->scale;
                    d->primary = m->primary ? true : false;
                    if (d->primary) {
                        any_primary = true;
                    }
                }
                if (!any_primary) {
                    out->items[0].primary = true;
                }
                XRRFreeMonitors(monitors);
                return SD_OK;
            }
            XRRFreeMonitors(monitors);
        } else if (monitors != NULL) {
            XRRFreeMonitors(monitors);
        }
    }

    /* RandR unavailable, or it returned no usable monitors: one screen-sized display. */
    out->items = sd_calloc(1, sizeof(*out->items));
    out->count = 1;
    sd_display_info_t *d = &out->items[0];
    d->id = 0;
    (void)sd_strlcpy(d->name, "screen", sizeof(d->name));
    d->x = out->x;
    d->y = out->y;
    d->width = out->width;
    d->height = out->height;
    d->scale = x->scale;
    d->primary = true;
    return SD_OK;
}
