/*
 * FossDive -- display and virtual desktop information.
 */
#ifndef FOSSDIVE_DISPLAY_H
#define FOSSDIVE_DISPLAY_H

#include <stdbool.h>
#include <stddef.h>

#include "fossdive/errors.h"
#include "fossdive/types.h"

typedef struct sd_display_info {
    int id;           /* stable index within the enumeration */
    char name[64];    /* monitor or output name */
    int x;            /* X coordinate of the top-left corner in the virtual desktop */
    int y;            /* Y coordinate of the top-left corner in the virtual desktop */
    int width;        /* width in X11 pixels */
    int height;       /* height in X11 pixels */
    double scale;     /* desktop scale factor derived from Xft.dpi / 96 */
    bool primary;     /* true for exactly one display */
} sd_display_info_t;

typedef struct sd_displays {
    sd_display_info_t *items;
    size_t count;
    int x;            /* virtual desktop (root window) origin */
    int y;
    int width;        /* virtual desktop width */
    int height;       /* virtual desktop height */
    double scale;     /* global desktop scale factor */
} sd_displays_t;

void sd_displays_init(sd_displays_t *displays);
void sd_displays_free(sd_displays_t *displays);

/* Query the backend and replace the cached display list in ctx. */
int sd_context_refresh_displays(sd_context_t *ctx, sd_error_t *err);
const sd_displays_t *sd_context_displays(const sd_context_t *ctx);

const sd_display_info_t *sd_displays_find(const sd_displays_t *displays, int id);
const sd_display_info_t *sd_displays_primary(const sd_displays_t *displays);

/* True when (x, y) lies inside at least one active display rectangle. */
bool sd_displays_contains_point(const sd_displays_t *displays, int x, int y);
/* Display id containing (x, y), or -1. */
int sd_displays_display_at_point(const sd_displays_t *displays, int x, int y);
/* True when the rectangle is non-empty and inside the virtual desktop. */
bool sd_displays_contains_rect(const sd_displays_t *displays, int x, int y, int width, int height);

#endif /* FOSSDIVE_DISPLAY_H */
