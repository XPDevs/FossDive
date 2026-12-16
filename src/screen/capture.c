#include "fossdive/screen.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "internal.h"

static int normalize_format(const char *input, char out[8])
{
    if (input == NULL || input[0] == '\0') {
        return SD_ERR;
    }
    if (sd_strcasecmp_ascii(input, "png") == 0) {
        (void)sd_strlcpy(out, "png", 8);
        return SD_OK;
    }
    if (sd_strcasecmp_ascii(input, "jpeg") == 0 || sd_strcasecmp_ascii(input, "jpg") == 0) {
        (void)sd_strlcpy(out, "jpeg", 8);
        return SD_OK;
    }
    return SD_ERR;
}

static bool format_from_extension(const char *path, char out[8])
{
    if (path == NULL) {
        return false;
    }
    const char *slash = strrchr(path, '/');
    const char *base = slash != NULL ? slash + 1 : path;
    const char *dot = strrchr(base, '.');
    if (dot == NULL || dot == base || dot[1] == '\0') {
        return false;
    }
    const char *ext = dot + 1;
    if (sd_strcasecmp_ascii(ext, "png") == 0) {
        (void)sd_strlcpy(out, "png", 8);
        return true;
    }
    if (sd_strcasecmp_ascii(ext, "jpg") == 0 || sd_strcasecmp_ascii(ext, "jpeg") == 0) {
        (void)sd_strlcpy(out, "jpeg", 8);
        return true;
    }
    return false;
}

static int mkdir_p(const char *path, sd_error_t *err)
{
    if (path == NULL || path[0] == '\0') {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Output directory path is empty.");
        return SD_ERR;
    }
    size_t len = strlen(path);
    if (len >= SD_PATH_MAX) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Output directory path is too long.");
        return SD_ERR;
    }
    char tmp[SD_PATH_MAX];
    memcpy(tmp, path, len + 1);
    while (len > 1 && tmp[len - 1] == '/') {
        tmp[--len] = '\0';
    }
    for (char *p = tmp + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0700) != 0 && errno != EEXIST) {
                sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot create directory '%s': %s", tmp,
                             strerror(errno));
                return SD_ERR;
            }
            *p = '/';
        }
    }
    if (mkdir(tmp, 0700) != 0 && errno != EEXIST) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot create directory '%s': %s", tmp,
                     strerror(errno));
        return SD_ERR;
    }
    struct stat st;
    if (stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Output path '%s' is not a directory.", tmp);
        return SD_ERR;
    }
    return SD_OK;
}

static int strict_default_dir_check(const char *dir, sd_error_t *err)
{
    struct stat st;
    if (lstat(dir, &st) != 0) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot inspect screenshot directory '%s': %s",
                     dir, strerror(errno));
        return SD_ERR;
    }
    if (!S_ISDIR(st.st_mode)) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR,
                     "Screenshot directory '%s' is not a real directory (it may be a symbolic link).",
                     dir);
        return SD_ERR;
    }
    if (st.st_uid != geteuid()) {
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "Screenshot directory '%s' is not owned by the current user.", dir);
        return SD_ERR;
    }
    if ((st.st_mode & 0022) != 0) {
        sd_error_set(err, SD_ECODE_PERMISSION_DENIED,
                     "Screenshot directory '%s' is writable by group or others; use mode 0700.",
                     dir);
        return SD_ERR;
    }
    return SD_OK;
}

static int resolve_output_path(const sd_capture_request_t *request, const sd_config_t *cfg,
                               const char *format, char out[SD_PATH_MAX], sd_error_t *err)
{
    char raw[SD_PATH_MAX];
    bool builtin_default_dir = false;

    if (request->output[0] != '\0') {
        if (strlen(request->output) >= sizeof(raw)) {
            sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Output path is too long.");
            return SD_ERR;
        }
        (void)sd_strlcpy(raw, request->output, sizeof(raw));
    } else {
        const char *dir = cfg->screenshot_dir;
        size_t dir_len = strlen(dir);
        if (dir_len == 0 || dir_len >= sizeof(raw)) {
            sd_error_set(err, SD_ECODE_CONFIG_ERROR, "Screenshot directory is empty or too long.");
            return SD_ERR;
        }
        const char *sep = dir[dir_len - 1] == '/' ? "" : "/";
        const char *ext = strcmp(format, "jpeg") == 0 ? "jpg" : "png";
        int written = snprintf(raw, sizeof(raw), "%s%sscreen.%s", dir, sep, ext);
        if (written < 0 || (size_t)written >= sizeof(raw)) {
            sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Screenshot output path is too long.");
            return SD_ERR;
        }
        builtin_default_dir = strcmp(dir, "/tmp/fossdive") == 0;
    }

    const char *slash = strrchr(raw, '/');
    const char *base = slash != NULL ? slash + 1 : raw;
    if (base[0] == '\0' || strcmp(base, ".") == 0 || strcmp(base, "..") == 0) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Output path must name a file.");
        return SD_ERR;
    }

    char dir[SD_PATH_MAX];
    if (slash == NULL) {
        (void)sd_strlcpy(dir, ".", sizeof(dir));
    } else if (slash == raw) {
        (void)sd_strlcpy(dir, "/", sizeof(dir));
    } else {
        size_t dir_len = (size_t)(slash - raw);
        if (dir_len >= sizeof(dir)) {
            sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Output directory path is too long.");
            return SD_ERR;
        }
        memcpy(dir, raw, dir_len);
        dir[dir_len] = '\0';
    }

    if (mkdir_p(dir, err) != SD_OK) {
        return SD_ERR;
    }
    if (builtin_default_dir && strict_default_dir_check(dir, err) != SD_OK) {
        return SD_ERR;
    }

    char resolved_dir[SD_PATH_MAX];
    if (realpath(dir, resolved_dir) == NULL) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot resolve output directory '%s': %s", dir,
                     strerror(errno));
        return SD_ERR;
    }
    size_t resolved_len = strlen(resolved_dir);
    const char *sep = (resolved_len > 0 && resolved_dir[resolved_len - 1] == '/') ? "" : "/";
    int written = snprintf(out, SD_PATH_MAX, "%s%s%s", resolved_dir, sep, base);
    if (written < 0 || written >= SD_PATH_MAX) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Screenshot output path is too long.");
        return SD_ERR;
    }

    struct stat st;
    if (stat(out, &st) == 0 && S_ISDIR(st.st_mode)) {
        sd_error_set(err, SD_ECODE_INVALID_ARGUMENTS, "Output path '%s' is a directory.", out);
        return SD_ERR;
    }
    return SD_OK;
}

static void fill_result_from_cache(const sd_context_t *ctx, sd_screenshot_result_t *result)
{
    memset(result, 0, sizeof(*result));
    (void)sd_strlcpy(result->image_path, ctx->last_image_path, sizeof(result->image_path));
    (void)sd_strlcpy(result->format, ctx->last_format, sizeof(result->format));
    result->width = ctx->last_width;
    result->height = ctx->last_height;
    result->source_width = ctx->last_source_width;
    result->source_height = ctx->last_source_height;
    result->bytes = ctx->last_bytes;
    result->target = ctx->last_target_kind;
    result->display_id = ctx->last_display_id;
    result->window_id = ctx->last_window_id;
    result->region_x = ctx->last_region_x;
    result->region_y = ctx->last_region_y;
    result->region_w = ctx->last_region_w;
    result->region_h = ctx->last_region_h;
    result->changed = false;
    result->skipped = true;
}

int sd_screen_screenshot(sd_context_t *ctx, const sd_capture_request_t *request,
                         sd_screenshot_result_t *result, sd_error_t *err)
{
    if (result != NULL) {
        memset(result, 0, sizeof(*result));
        result->display_id = -1;
    }
    if (ctx == NULL || ctx->ops == NULL || request == NULL || result == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Invalid screenshot arguments.");
        return SD_ERR;
    }
    if (ctx->ops->capture_region == NULL) {
        sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED, "Screen capture is not supported.");
        return SD_ERR;
    }
    if (sd_context_refresh_displays(ctx, err) != SD_OK) {
        return SD_ERR;
    }

    sd_capture_target_kind_t kind;
    int src_x = 0;
    int src_y = 0;
    int src_w = 0;
    int src_h = 0;
    char target_label[160];
    if (sd_screen_resolve_target(ctx, request, &kind, &src_x, &src_y, &src_w, &src_h,
                                 target_label, sizeof(target_label), err) != SD_OK) {
        return SD_ERR;
    }

    const sd_config_t *cfg = &ctx->config;
    if (request->quality < 0 || request->quality > 100) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "JPEG quality must be between 1 and 100.");
        return SD_ERR;
    }
    if (request->compression < -1 || request->compression > 9) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "PNG compression must be between 0 and 9.");
        return SD_ERR;
    }
    if (request->max_width < 0 || request->max_width > SD_WINDOW_DIM_MAX ||
        request->max_height < 0 || request->max_height > SD_WINDOW_DIM_MAX) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Screenshot dimensions must be between 0 and %d.", SD_WINDOW_DIM_MAX);
        return SD_ERR;
    }

    int quality = request->quality > 0 ? request->quality : cfg->screenshot_quality;
    int compression = request->compression >= 0 ? request->compression : cfg->png_compression;
    int max_width = request->max_width > 0 ? request->max_width : cfg->screenshot_max_width;
    int max_height = request->max_height > 0 ? request->max_height : cfg->screenshot_max_height;
    if (quality < 1 || quality > 100) {
        sd_error_set(err, SD_ECODE_CONFIG_ERROR, "Configured JPEG quality is out of range.");
        return SD_ERR;
    }
    if (compression < 0 || compression > 9) {
        sd_error_set(err, SD_ECODE_CONFIG_ERROR, "Configured PNG compression is out of range.");
        return SD_ERR;
    }
    if (max_width < 0 || max_width > SD_WINDOW_DIM_MAX || max_height < 0 ||
        max_height > SD_WINDOW_DIM_MAX) {
        sd_error_set(err, SD_ECODE_CONFIG_ERROR,
                     "Configured screenshot dimensions are out of range.");
        return SD_ERR;
    }

    char format[8];
    if (request->format[0] != '\0') {
        if (normalize_format(request->format, format) != SD_OK) {
            sd_error_set(err, SD_ECODE_INVALID_FORMAT,
                         "Unsupported image format '%s'. Use png or jpeg.", request->format);
            return SD_ERR;
        }
    } else if (request->output[0] != '\0' && format_from_extension(request->output, format)) {
        /* Format inferred from the output extension. */
    } else if (normalize_format(cfg->screenshot_format, format) != SD_OK) {
        sd_error_set(err, SD_ECODE_CONFIG_ERROR, "Configured screenshot format is invalid.");
        return SD_ERR;
    }

    char abs_path[SD_PATH_MAX];
    if (resolve_output_path(request, cfg, format, abs_path, err) != SD_OK) {
        return SD_ERR;
    }

    sd_image_t image;
    memset(&image, 0, sizeof(image));
    if (kind == SD_CAPTURE_WINDOW) {
        if (ctx->ops->capture_window == NULL) {
            sd_error_set(err, SD_ECODE_CAPABILITY_UNSUPPORTED,
                         "Window screenshots are not supported by this backend.");
            return SD_ERR;
        }
        if (ctx->ops->capture_window(ctx, request->window_id, &image, err) != SD_OK) {
            sd_image_free(&image);
            return SD_ERR;
        }
    } else {
        if (ctx->ops->capture_region(ctx, src_x, src_y, src_w, src_h, &image, err) != SD_OK) {
            sd_image_free(&image);
            return SD_ERR;
        }
    }

    uint64_t hash = sd_image_hash(&image);
    bool same_target = ctx->has_last_shot && strcmp(ctx->last_target, target_label) == 0;
    bool changed = !(same_target && ctx->last_hash == hash);

    if (request->skip_if_unchanged && same_target && !changed &&
        strcmp(ctx->last_image_path, abs_path) == 0 && strcmp(ctx->last_format, format) == 0) {
        struct stat st;
        if (stat(abs_path, &st) == 0 && S_ISREG(st.st_mode)) {
            sd_image_free(&image);
            fill_result_from_cache(ctx, result);
            return SD_OK;
        }
    }

    sd_image_t scaled;
    memset(&scaled, 0, sizeof(scaled));
    int resize_rc = sd_image_resize_fit(&image, max_width, max_height, &scaled, err);
    if (resize_rc < 0) {
        sd_image_free(&image);
        return SD_ERR;
    }
    const sd_image_t *encoded = resize_rc == 1 ? &scaled : &image;

    size_t bytes = 0;
    if (sd_image_write_atomic(encoded, format, quality, compression, abs_path, &bytes, err) !=
        SD_OK) {
        if (resize_rc == 1) {
            sd_image_free(&scaled);
        }
        sd_image_free(&image);
        return SD_ERR;
    }

    memset(result, 0, sizeof(*result));
    (void)sd_strlcpy(result->image_path, abs_path, sizeof(result->image_path));
    (void)sd_strlcpy(result->format, format, sizeof(result->format));
    result->width = encoded->width;
    result->height = encoded->height;
    result->source_width = image.width;
    result->source_height = image.height;
    result->bytes = bytes;
    result->target = kind;
    result->display_id = kind == SD_CAPTURE_DISPLAY ? request->display_id : -1;
    result->window_id = kind == SD_CAPTURE_WINDOW ? request->window_id : 0;
    result->region_x = kind == SD_CAPTURE_WINDOW ? 0 : src_x;
    result->region_y = kind == SD_CAPTURE_WINDOW ? 0 : src_y;
    result->region_w = kind == SD_CAPTURE_WINDOW ? 0 : src_w;
    result->region_h = kind == SD_CAPTURE_WINDOW ? 0 : src_h;
    result->changed = changed;
    result->skipped = false;

    ctx->has_last_shot = true;
    ctx->last_hash = hash;
    (void)sd_strlcpy(ctx->last_target, target_label, sizeof(ctx->last_target));
    (void)sd_strlcpy(ctx->last_image_path, result->image_path, sizeof(ctx->last_image_path));
    (void)sd_strlcpy(ctx->last_format, result->format, sizeof(ctx->last_format));
    ctx->last_width = result->width;
    ctx->last_height = result->height;
    ctx->last_source_width = result->source_width;
    ctx->last_source_height = result->source_height;
    ctx->last_bytes = result->bytes;
    ctx->last_target_kind = result->target;
    ctx->last_display_id = result->display_id;
    ctx->last_window_id = result->window_id;
    ctx->last_region_x = result->region_x;
    ctx->last_region_y = result->region_y;
    ctx->last_region_w = result->region_w;
    ctx->last_region_h = result->region_h;

    if (resize_rc == 1) {
        sd_image_free(&scaled);
    }
    sd_image_free(&image);
    return SD_OK;
}
