/*
 * FossDive -- screen capture.
 */
#ifndef FOSSDIVE_SCREEN_H
#define FOSSDIVE_SCREEN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fossdive/config.h"
#include "fossdive/errors.h"
#include "fossdive/types.h"

/* 8-bit RGB image, three bytes per pixel, top-left origin, no row padding. */
typedef struct sd_image {
    int width;
    int height;
    unsigned char *rgb;
    size_t rgb_size;
} sd_image_t;

typedef enum sd_capture_target_kind {
    SD_CAPTURE_DESKTOP = 0,
    SD_CAPTURE_DISPLAY = 1,
    SD_CAPTURE_REGION = 2,
    SD_CAPTURE_WINDOW = 3
} sd_capture_target_kind_t;

typedef struct sd_capture_request {
    sd_capture_target_kind_t target;
    int display_id;            /* SD_CAPTURE_DISPLAY */
    unsigned long window_id;   /* SD_CAPTURE_WINDOW */
    int region_x;              /* SD_CAPTURE_REGION, virtual desktop coordinates */
    int region_y;
    int region_w;
    int region_h;
    char output[SD_PATH_MAX];  /* empty = config.screenshot_dir/screen.<ext> */
    char format[8];            /* empty = infer from output, then config */
    int quality;               /* JPEG 1..100, 0 = config default */
    int compression;           /* PNG 0..9, -1 = config default */
    int max_width;             /* 0 = use config.screenshot_max_width */
    int max_height;            /* 0 = use config.screenshot_max_height */
    bool skip_if_unchanged;    /* reuse previous result when pixels and target match */
} sd_capture_request_t;

typedef struct sd_screenshot_result {
    char image_path[SD_PATH_MAX]; /* absolute output path */
    char format[8];               /* "png" or "jpeg" */
    int width;                    /* encoded image width */
    int height;                   /* encoded image height */
    int source_width;             /* captured width before optional scaling */
    int source_height;            /* captured height before optional scaling */
    size_t bytes;                 /* size of the encoded file */
    sd_capture_target_kind_t target;
    int display_id;               /* -1 when not a display capture */
    unsigned long window_id;      /* 0 when not a window capture */
    int region_x;                 /* source rectangle in virtual desktop coordinates */
    int region_y;
    int region_w;
    int region_h;
    bool changed;                 /* false when pixels match the previous screenshot */
    bool skipped;                 /* true when skip_if_unchanged reused the previous file */
} sd_screenshot_result_t;

/*
 * Capture the desktop, one display, a region, or a window; encode it as PNG or
 * JPEG and write it atomically to disk. Coordinates are validated against the
 * current display layout.
 */
int sd_screen_screenshot(sd_context_t *ctx, const sd_capture_request_t *request,
                         sd_screenshot_result_t *result, sd_error_t *err);

#endif /* FOSSDIVE_SCREEN_H */
