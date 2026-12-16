/* Display metadata and screenshot tests (PNG, JPEG, regions, windows, scaling). */
#include "test_util.h"

#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static json_object *field(json_object *obj, const char *key)
{
    json_object *value = NULL;
    if (obj == NULL || !json_object_object_get_ex(obj, key, &value)) {
        return NULL;
    }
    return value;
}

static bool field_int(json_object *obj, const char *key, long long expected)
{
    json_object *value = field(obj, key);
    return value != NULL && json_object_is_type(value, json_type_int) &&
           json_object_get_int64(value) == expected;
}

static long long get_int(json_object *obj, const char *key)
{
    json_object *value = field(obj, key);
    if (value == NULL || !json_object_is_type(value, json_type_int)) {
        return -999999;
    }
    return json_object_get_int64(value);
}

static void write_file(const char *path, const char *content)
{
    FILE *fp = fopen(path, "w");
    if (fp == NULL) {
        FAILF("cannot write %s", path);
        return;
    }
    (void)fputs(content, fp);
    (void)fclose(fp);
}

static bool read_png(const char *path, int *width, int *height, unsigned char **pixels)
{
    png_image img;
    memset(&img, 0, sizeof(img));
    img.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&img, path)) {
        return false;
    }
    img.format = PNG_FORMAT_RGB;
    size_t stride = (size_t)img.width * 3;
    unsigned char *buffer = malloc(stride * (size_t)img.height);
    if (buffer == NULL) {
        png_image_free(&img);
        return false;
    }
    if (!png_image_finish_read(&img, NULL, buffer, 0, NULL)) {
        free(buffer);
        png_image_free(&img);
        return false;
    }
    if (width != NULL) {
        *width = (int)img.width;
    }
    if (height != NULL) {
        *height = (int)img.height;
    }
    if (pixels != NULL) {
        *pixels = buffer;
    } else {
        free(buffer);
    }
    png_image_free(&img);
    return true;
}

static bool png_dimensions(const char *path, int *width, int *height)
{
    return read_png(path, width, height, NULL);
}

static bool png_pixel(const char *path, int x, int y, unsigned char rgb[3])
{
    int width = 0;
    int height = 0;
    unsigned char *pixels = NULL;
    if (!read_png(path, &width, &height, &pixels)) {
        return false;
    }
    if (x < 0 || y < 0 || x >= width || y >= height) {
        free(pixels);
        return false;
    }
    size_t offset = ((size_t)y * (size_t)width + (size_t)x) * 3;
    rgb[0] = pixels[offset];
    rgb[1] = pixels[offset + 1];
    rgb[2] = pixels[offset + 2];
    free(pixels);
    return true;
}

static bool close_rgb(const unsigned char a[3], unsigned char r, unsigned char g, unsigned char b)
{
    int dr = (int)a[0] - (int)r;
    int dg = (int)a[1] - (int)g;
    int db = (int)a[2] - (int)b;
    if (dr < 0) {
        dr = -dr;
    }
    if (dg < 0) {
        dg = -dg;
    }
    if (db < 0) {
        db = -db;
    }
    return dr <= 3 && dg <= 3 && db <= 3;
}

static bool jpeg_magic(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return false;
    }
    unsigned char hdr[2] = {0, 0};
    size_t n = fread(hdr, 1, 2, fp);
    (void)fclose(fp);
    return n == 2 && hdr[0] == 0xFF && hdr[1] == 0xD8;
}

static bool jpeg_dimensions(const char *path, int *width, int *height)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return false;
    }
    unsigned char buf[65536];
    size_t n = fread(buf, 1, sizeof(buf), fp);
    (void)fclose(fp);
    if (n < 4 || buf[0] != 0xFF || buf[1] != 0xD8) {
        return false;
    }
    size_t i = 2;
    while (i + 9 < n) {
        if (buf[i] != 0xFF) {
            i++;
            continue;
        }
        while (i < n && buf[i] == 0xFF) {
            i++;
        }
        if (i >= n) {
            break;
        }
        unsigned char marker = buf[i++];
        if (marker == 0xD8 || marker == 0xD9 || (marker >= 0xD0 && marker <= 0xD7) ||
            marker == 0x01) {
            continue;
        }
        if (i + 2 > n) {
            break;
        }
        unsigned int len = ((unsigned int)buf[i] << 8) | buf[i + 1];
        if (len < 2 || i + len > n) {
            break;
        }
        if (((marker >= 0xC0 && marker <= 0xC3) || (marker >= 0xC5 && marker <= 0xC7) ||
             (marker >= 0xC9 && marker <= 0xCB) || (marker >= 0xCD && marker <= 0xCF)) &&
            len >= 7) {
            *height = ((int)buf[i + 3] << 8) | buf[i + 4];
            *width = ((int)buf[i + 5] << 8) | buf[i + 6];
            return true;
        }
        i += len;
    }
    return false;
}

static long long file_size(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        return -1;
    }
    return (long long)st.st_size;
}

static void test_screen_info(void)
{
    test_result_t r = test_fossdive(NULL, "--screen-info", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "screen info");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "screen_info") == 0);
        json_object *displays = field(obj, "displays");
        CHECK(displays != NULL && json_object_is_type(displays, json_type_array));
        if (displays != NULL && json_object_array_length(displays) == 1) {
            CHECK(true);
            json_object *d = json_object_array_get_idx(displays, 0);
            CHECK(field_int(d, "id", 0));
            CHECK(field_int(d, "x", 0));
            CHECK(field_int(d, "y", 0));
            CHECK(field_int(d, "width", 1024));
            CHECK(field_int(d, "height", 768));
            json_object *scale = field(d, "scale");
            CHECK(scale != NULL && json_object_is_type(scale, json_type_double));
            if (scale != NULL) {
                double s = json_object_get_double(scale);
                CHECK(s > 0.99 && s < 1.01);
            }
            json_object *primary = field(d, "primary");
            CHECK(primary != NULL && json_object_get_boolean(primary));
            json_object *name = field(d, "name");
            CHECK(name != NULL && json_object_is_type(name, json_type_string) &&
                  json_object_get_string(name)[0] != '\0');
        } else {
            FAILF("expected exactly one display, got %s",
                  displays != NULL && json_object_is_type(displays, json_type_array)
                      ? "a different count"
                      : "no array");
        }
        json_object *vd = field(obj, "virtual_desktop");
        CHECK(field_int(vd, "x", 0));
        CHECK(field_int(vd, "y", 0));
        CHECK(field_int(vd, "width", 1024));
        CHECK(field_int(vd, "height", 768));
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--displays", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "displays");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *action = field(obj, "action");
        CHECK(action != NULL && strcmp(json_object_get_string(action), "displays") == 0);
        json_object *displays = field(obj, "displays");
        CHECK(displays != NULL && json_object_is_type(displays, json_type_array) &&
              json_object_array_length(displays) == 1);
        json_object_put(obj);
    }
    test_result_free(&r);
}

static void test_screenshots_with_receiver(test_receiver_t *receiver)
{
    char root_path[512];
    char region_path[512];
    char scaled_path[512];
    char scaled_h_path[512];
    char jpg_path[512];
    char low_q[512];
    char high_q[512];
    char mismatch_path[512];
    char comp0[512];
    char comp9[512];
    char window_path[512];
    test_tmp_path(root_path, sizeof(root_path), "shot-root.png");
    test_tmp_path(region_path, sizeof(region_path), "shot-region.png");
    test_tmp_path(scaled_path, sizeof(scaled_path), "shot-scaled.png");
    test_tmp_path(scaled_h_path, sizeof(scaled_h_path), "shot-scaled-h.png");
    test_tmp_path(jpg_path, sizeof(jpg_path), "shot.jpg");
    test_tmp_path(low_q, sizeof(low_q), "shot-low.jpg");
    test_tmp_path(high_q, sizeof(high_q), "shot-high.jpg");
    test_tmp_path(mismatch_path, sizeof(mismatch_path), "shot-mismatch.png");
    test_tmp_path(comp0, sizeof(comp0), "shot-comp0.png");
    test_tmp_path(comp9, sizeof(comp9), "shot-comp9.png");
    test_tmp_path(window_path, sizeof(window_path), "shot-window.png");

    /* Full desktop screenshot and pixel accuracy of the blue receiver window. */
    test_result_t r = test_fossdive(NULL, "--screenshot", "--output", root_path, "--json",
                                   (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    json_object *obj = test_parse_json(&r, "desktop screenshot");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "width", 1024));
        CHECK(field_int(obj, "height", 768));
        CHECK(field_int(obj, "source_width", 1024));
        CHECK(field_int(obj, "source_height", 768));
        CHECK(field_int(obj, "bytes", file_size(root_path)));
        CHECK(field(obj, "changed") != NULL && json_object_get_boolean(field(obj, "changed")));
        CHECK(field(obj, "skipped") != NULL && !json_object_get_boolean(field(obj, "skipped")));
        json_object *target = field(obj, "target");
        json_object *type = field(target, "type");
        CHECK(type != NULL && strcmp(json_object_get_string(type), "desktop") == 0);
        json_object *image_path = field(obj, "image_path");
        CHECK(image_path != NULL && strcmp(json_object_get_string(image_path), root_path) == 0);
        json_object *format = field(obj, "format");
        CHECK(format != NULL && strcmp(json_object_get_string(format), "png") == 0);
        json_object_put(obj);
    }
    test_result_free(&r);

    int w = 0;
    int h = 0;
    CHECK(png_dimensions(root_path, &w, &h));
    CHECK_INT(w, 1024);
    CHECK_INT(h, 768);
    unsigned char rgb[3] = {0, 0, 0};
    int cx = receiver->x + receiver->width / 2;
    int cy = receiver->y + receiver->height / 2;
    CHECK(png_pixel(root_path, cx, cy, rgb));
    if (!close_rgb(rgb, 30, 120, 200)) {
        FAILF("desktop pixel at (%d,%d) was (%u,%u,%u), expected (30,120,200)", cx, cy, rgb[0],
              rgb[1], rgb[2]);
    } else {
        CHECK(true);
    }

    /* Region crop */
    r = test_fossdive(NULL, "--screenshot", "--region", "100,100,400,300", "--output", region_path,
                     "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "region screenshot");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "width", 400));
        CHECK(field_int(obj, "height", 300));
        CHECK(field_int(obj, "source_width", 400));
        CHECK(field_int(obj, "source_height", 300));
        json_object *target = field(obj, "target");
        json_object *type = field(target, "type");
        CHECK(type != NULL && strcmp(json_object_get_string(type), "region") == 0);
        json_object *region = field(target, "region");
        CHECK(field_int(region, "x", 100));
        CHECK(field_int(region, "y", 100));
        CHECK(field_int(region, "width", 400));
        CHECK(field_int(region, "height", 300));
        json_object_put(obj);
    }
    test_result_free(&r);
    CHECK(png_dimensions(region_path, &w, &h));
    CHECK_INT(w, 400);
    CHECK_INT(h, 300);
    CHECK(png_pixel(region_path, cx - 100, cy - 100, rgb));
    if (!close_rgb(rgb, 30, 120, 200)) {
        FAILF("region pixel at (%d,%d) was (%u,%u,%u), expected blue receiver", cx - 100,
              cy - 100, rgb[0], rgb[1], rgb[2]);
    } else {
        CHECK(true);
    }

    /* Scaling by max width */
    r = test_fossdive(NULL, "--screenshot", "--max-width", "400", "--output", scaled_path, "--json",
                     (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "scaled screenshot");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "width", 400));
        CHECK(field_int(obj, "height", 300));
        CHECK(field_int(obj, "source_width", 1024));
        CHECK(field_int(obj, "source_height", 768));
        json_object_put(obj);
    }
    test_result_free(&r);
    CHECK(png_dimensions(scaled_path, &w, &h));
    CHECK_INT(w, 400);
    CHECK_INT(h, 300);

    /* Scaling by max height (aspect preserved) */
    r = test_fossdive(NULL, "--screenshot", "--max-height", "200", "--output", scaled_h_path,
                     "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "scaled height screenshot");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        long long sw = get_int(obj, "width");
        CHECK_INT(get_int(obj, "height"), 200);
        CHECK(sw >= 260 && sw <= 273);
        CHECK_INT(get_int(obj, "source_height"), 768);
        CHECK(png_dimensions(scaled_h_path, &w, &h));
        CHECK_INT(h, 200);
        CHECK_INT(w, (int)sw);
        json_object_put(obj);
    }
    test_result_free(&r);

    /* JPEG encoding inferred from output extension */
    r = test_fossdive(NULL, "--screenshot", "--quality", "75", "--output", jpg_path, "--json",
                     (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "jpeg screenshot");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *format = field(obj, "format");
        CHECK(format != NULL && strcmp(json_object_get_string(format), "jpeg") == 0);
        CHECK(field_int(obj, "bytes", file_size(jpg_path)));
        CHECK(field_int(obj, "width", 1024));
        CHECK(field_int(obj, "height", 768));
        json_object_put(obj);
    }
    test_result_free(&r);
    CHECK(jpeg_magic(jpg_path));
    CHECK(jpeg_dimensions(jpg_path, &w, &h));
    CHECK_INT(w, 1024);
    CHECK_INT(h, 768);

    /* Explicit format wins over the output extension */
    r = test_fossdive(NULL, "--screenshot", "--image-format", "jpeg", "--output", mismatch_path,
                     "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "format override screenshot");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *format = field(obj, "format");
        CHECK(format != NULL && strcmp(json_object_get_string(format), "jpeg") == 0);
        json_object_put(obj);
    }
    test_result_free(&r);
    CHECK(jpeg_magic(mismatch_path));
    CHECK(jpeg_dimensions(mismatch_path, &w, &h));

    /* Quality changes JPEG size */
    r = test_fossdive(NULL, "--screenshot", "--quality", "20", "--output", low_q, "--json",
                     (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    long long low_size = 0;
    obj = test_parse_json(&r, "low quality jpeg");
    if (obj != NULL) {
        low_size = get_int(obj, "bytes");
        json_object_put(obj);
    }
    test_result_free(&r);
    r = test_fossdive(NULL, "--screenshot", "--quality", "95", "--output", high_q, "--json",
                     (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    long long high_size = 0;
    obj = test_parse_json(&r, "high quality jpeg");
    if (obj != NULL) {
        high_size = get_int(obj, "bytes");
        json_object_put(obj);
    }
    test_result_free(&r);
    CHECK(low_size > 0 && high_size > low_size);
    CHECK(jpeg_magic(low_q));
    CHECK(jpeg_magic(high_q));

    /* PNG compression changes size, not content */
    r = test_fossdive(NULL, "--screenshot", "--compression", "0", "--output", comp0, "--json",
                     (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    long long size0 = 0;
    obj = test_parse_json(&r, "compression 0 png");
    if (obj != NULL) {
        size0 = get_int(obj, "bytes");
        json_object_put(obj);
    }
    test_result_free(&r);
    r = test_fossdive(NULL, "--screenshot", "--compression", "9", "--output", comp9, "--json",
                     (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    long long size9 = 0;
    obj = test_parse_json(&r, "compression 9 png");
    if (obj != NULL) {
        size9 = get_int(obj, "bytes");
        json_object_put(obj);
    }
    test_result_free(&r);
    CHECK(size0 > size9 && size9 > 0);
    CHECK(png_dimensions(comp9, &w, &h));
    CHECK_INT(w, 1024);
    CHECK_INT(h, 768);
    CHECK(png_pixel(comp9, cx, cy, rgb));
    CHECK(close_rgb(rgb, 30, 120, 200));

    /* Window capture */
    char id_arg[64];
    (void)snprintf(id_arg, sizeof(id_arg), "0x%lx", receiver->id);
    r = test_fossdive(NULL, "--screenshot", "--window", id_arg, "--output", window_path, "--json",
                     (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    obj = test_parse_json(&r, "window screenshot");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        CHECK(field_int(obj, "width", receiver->width));
        CHECK(field_int(obj, "height", receiver->height));
        CHECK(field_int(obj, "source_width", receiver->width));
        CHECK(field_int(obj, "source_height", receiver->height));
        json_object *target = field(obj, "target");
        json_object *type = field(target, "type");
        CHECK(type != NULL && strcmp(json_object_get_string(type), "window") == 0);
        CHECK(field_int(target, "window", (long long)receiver->id));
        json_object_put(obj);
    }
    test_result_free(&r);
    CHECK(png_dimensions(window_path, &w, &h));
    CHECK_INT(w, receiver->width);
    CHECK_INT(h, receiver->height);
    CHECK(png_pixel(window_path, receiver->width / 2, receiver->height / 2, rgb));
    if (!close_rgb(rgb, 30, 120, 200)) {
        FAILF("window screenshot pixel was (%u,%u,%u), expected blue", rgb[0], rgb[1], rgb[2]);
    } else {
        CHECK(true);
    }

    /* Invalid screenshot requests */
    r = test_fossdive(NULL, "--screenshot", "--image-format", "gif", "--output", root_path,
                     "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "invalid image format");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_FORMAT");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--screenshot", "--region", "1000,700,100,100", "--output",
                     region_path, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "invalid region");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_REGION");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--screenshot", "--region", "10,10,0,50", "--output", region_path,
                     "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "zero region");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_REGION");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--screenshot", "--display", "99", "--output", root_path, "--json",
                     (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "invalid display");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_DISPLAY");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--screenshot", "--window", "12345678", "--output", window_path,
                     "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 6);
    obj = test_parse_json(&r, "missing window screenshot");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "WINDOW_NOT_FOUND");
        CHECK(field(obj, "image_path") == NULL);
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--screenshot", "--window", "not-an-id", "--output", window_path,
                     "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "invalid window id screenshot");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_PARAMETER");
        json_object_put(obj);
    }
    test_result_free(&r);

    r = test_fossdive(NULL, "--screenshot", "--display", "0", "--region", "0,0,10,10", "--output",
                     root_path, "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 2);
    obj = test_parse_json(&r, "conflicting screenshot targets");
    if (obj != NULL) {
        CHECK(!test_json_success(obj));
        CHECK_STR(test_error_code(obj), "INVALID_PARAMETER");
        json_object_put(obj);
    }
    test_result_free(&r);

    const char *files[] = {root_path, region_path, scaled_path, scaled_h_path, jpg_path,
                           low_q,     high_q,     mismatch_path, comp0,        comp9,
                           window_path};
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        (void)unlink(files[i]);
    }
}

static void test_default_output_directory(void)
{
    char base[512];
    char dir[540];
    char shots[600];
    char nested[640];
    char config_path[640];
    test_tmp_path(base, sizeof(base), "screen-cfg");
    (void)snprintf(dir, sizeof(dir), "%s/fossdive", base);
    (void)snprintf(shots, sizeof(shots), "%s/shots", base);
    (void)snprintf(nested, sizeof(nested), "%s/shots/nested", base);
    (void)snprintf(config_path, sizeof(config_path), "%s/config.ini", dir);
    (void)mkdir(base, 0700);
    (void)mkdir(dir, 0700);
    char content[1024];
    (void)snprintf(content, sizeof(content),
                   "screenshot_dir = %s\nscreenshot_format = png\nlog_level = error\n", nested);
    write_file(config_path, content);

    const char *old_xdg = getenv("XDG_CONFIG_HOME");
    char *saved_xdg = old_xdg != NULL ? strdup(old_xdg) : NULL;
    (void)setenv("XDG_CONFIG_HOME", base, 1);

    test_result_t r = test_fossdive(NULL, "--screenshot", "--json", (char *)NULL);
    CHECK_INT(r.exit_code, 0);
    CHECK_STR(r.err, "");
    char expected[720];
    (void)snprintf(expected, sizeof(expected), "%s/screen.png", nested);
    json_object *obj = test_parse_json(&r, "default output screenshot");
    if (obj != NULL) {
        CHECK(test_json_success(obj));
        json_object *image_path = field(obj, "image_path");
        CHECK(image_path != NULL && json_object_is_type(image_path, json_type_string) &&
              strcmp(json_object_get_string(image_path), expected) == 0);
        json_object *format = field(obj, "format");
        CHECK(format != NULL && strcmp(json_object_get_string(format), "png") == 0);
        json_object_put(obj);
    }
    test_result_free(&r);

    struct stat st;
    CHECK(stat(nested, &st) == 0);
    if (stat(nested, &st) == 0) {
        CHECK((st.st_mode & 0777) == 0700);
    }
    CHECK(stat(expected, &st) == 0);
    if (stat(expected, &st) == 0) {
        CHECK((st.st_mode & 0777) == 0600);
    }
    int w = 0;
    int h = 0;
    CHECK(png_dimensions(expected, &w, &h));
    CHECK_INT(w, 1024);
    CHECK_INT(h, 768);

    (void)unlink(expected);
    (void)rmdir(nested);
    (void)rmdir(shots);
    if (saved_xdg != NULL) {
        (void)setenv("XDG_CONFIG_HOME", saved_xdg, 1);
    } else {
        (void)unsetenv("XDG_CONFIG_HOME");
    }
    free(saved_xdg);
    (void)unlink(config_path);
    (void)rmdir(dir);
    (void)rmdir(base);
}

int main(void)
{
    test_receiver_t receiver;
    char log_path[512];
    char text_path[512];
    char errbuf[256];
    test_tmp_path(log_path, sizeof(log_path), "screen-recv.log");
    test_tmp_path(text_path, sizeof(text_path), "screen-recv.txt");
    int started = test_start_receiver(&receiver, "FossDive Screen Test", 120, 90, 520, 320,
                                      log_path, text_path, errbuf, sizeof(errbuf));
    if (started != 0) {
        FAILF("cannot start receiver: %s", errbuf);
        return test_summary("test_screen");
    }

    test_screen_info();
    test_screenshots_with_receiver(&receiver);
    test_stop_receiver(&receiver);
    test_default_output_directory();
    (void)unlink(log_path);
    (void)unlink(text_path);
    return test_summary("test_screen");
}
