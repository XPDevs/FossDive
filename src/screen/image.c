#include "internal.h"

#include <errno.h>
#include <math.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <jpeglib.h>
#include <png.h>

void sd_image_free(sd_image_t *image)
{
    if (image == NULL) {
        return;
    }
    free(image->rgb);
    memset(image, 0, sizeof(*image));
}

uint64_t sd_image_hash(const sd_image_t *image)
{
    /* FNV-1a 64-bit over the tightly packed RGB bytes. */
    uint64_t hash = UINT64_C(14695981039346656037);
    if (image == NULL || image->rgb == NULL) {
        return hash;
    }
    for (size_t i = 0; i < image->rgb_size; i++) {
        hash ^= (uint64_t)image->rgb[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

int sd_image_resize_fit(const sd_image_t *src, int max_width, int max_height,
                        sd_image_t *out, sd_error_t *err)
{
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    if (src == NULL || src->rgb == NULL || src->width <= 0 || src->height <= 0 || out == NULL) {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Invalid image for resizing.");
        return -1;
    }
    if (max_width < 0 || max_height < 0 || max_width > SD_WINDOW_DIM_MAX ||
        max_height > SD_WINDOW_DIM_MAX) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER,
                     "Screenshot dimensions must be between 0 and %d.", SD_WINDOW_DIM_MAX);
        return -1;
    }
    if (max_width == 0 && max_height == 0) {
        return 0;
    }

    double ratio = 1.0;
    if (max_width > 0 && src->width > max_width) {
        double r = (double)max_width / (double)src->width;
        if (r < ratio) {
            ratio = r;
        }
    }
    if (max_height > 0 && src->height > max_height) {
        double r = (double)max_height / (double)src->height;
        if (r < ratio) {
            ratio = r;
        }
    }
    if (ratio >= 1.0) {
        return 0;
    }

    int dst_w = (int)floor((double)src->width * ratio + 0.5);
    int dst_h = (int)floor((double)src->height * ratio + 0.5);
    if (max_width > 0 && dst_w > max_width) {
        dst_w = max_width;
    }
    if (max_height > 0 && dst_h > max_height) {
        dst_h = max_height;
    }
    if (dst_w < 1) {
        dst_w = 1;
    }
    if (dst_h < 1) {
        dst_h = 1;
    }
    if (dst_w == src->width && dst_h == src->height) {
        return 0;
    }

    size_t row_bytes = (size_t)dst_w * 3u;
    size_t total = row_bytes * (size_t)dst_h;
    unsigned char *dst = sd_malloc(total);

    for (int y = 0; y < dst_h; y++) {
        double sy = ((double)y + 0.5) * (double)src->height / (double)dst_h - 0.5;
        if (sy < 0.0) {
            sy = 0.0;
        }
        int y0 = (int)floor(sy);
        if (y0 >= src->height - 1) {
            y0 = src->height - 1;
        }
        int y1 = y0 + 1 < src->height ? y0 + 1 : y0;
        double fy = sy - (double)y0;
        if (fy < 0.0) {
            fy = 0.0;
        }
        if (fy > 1.0) {
            fy = 1.0;
        }

        for (int x = 0; x < dst_w; x++) {
            double sx = ((double)x + 0.5) * (double)src->width / (double)dst_w - 0.5;
            if (sx < 0.0) {
                sx = 0.0;
            }
            int x0 = (int)floor(sx);
            if (x0 >= src->width - 1) {
                x0 = src->width - 1;
            }
            int x1 = x0 + 1 < src->width ? x0 + 1 : x0;
            double fx = sx - (double)x0;
            if (fx < 0.0) {
                fx = 0.0;
            }
            if (fx > 1.0) {
                fx = 1.0;
            }

            const unsigned char *p00 = src->rgb + ((size_t)y0 * (size_t)src->width + (size_t)x0) * 3u;
            const unsigned char *p10 = src->rgb + ((size_t)y0 * (size_t)src->width + (size_t)x1) * 3u;
            const unsigned char *p01 = src->rgb + ((size_t)y1 * (size_t)src->width + (size_t)x0) * 3u;
            const unsigned char *p11 = src->rgb + ((size_t)y1 * (size_t)src->width + (size_t)x1) * 3u;
            unsigned char *d = dst + (size_t)y * row_bytes + (size_t)x * 3u;
            for (int c = 0; c < 3; c++) {
                double top = (double)p00[c] * (1.0 - fx) + (double)p10[c] * fx;
                double bottom = (double)p01[c] * (1.0 - fx) + (double)p11[c] * fx;
                double value = top * (1.0 - fy) + bottom * fy;
                long rounded = lround(value);
                if (rounded < 0) {
                    rounded = 0;
                }
                if (rounded > 255) {
                    rounded = 255;
                }
                d[c] = (unsigned char)rounded;
            }
        }
    }

    out->width = dst_w;
    out->height = dst_h;
    out->rgb = dst;
    out->rgb_size = total;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* PNG encoding                                                              */
/* ------------------------------------------------------------------------- */

typedef struct sd_png_error {
    char message[256];
} sd_png_error_t;

static void png_error_handler(png_structp png_ptr, png_const_charp message)
{
    sd_png_error_t *ctx = (sd_png_error_t *)png_get_error_ptr(png_ptr);
    if (ctx != NULL) {
        (void)snprintf(ctx->message, sizeof(ctx->message), "%s",
                       message != NULL ? message : "PNG encoding error");
    }
    longjmp(png_jmpbuf(png_ptr), 1);
}

static void png_warning_handler(png_structp png_ptr, png_const_charp message)
{
    (void)png_ptr;
    (void)message;
}

static int encode_png(FILE *fp, const sd_image_t *image, int compression, sd_error_t *err)
{
    int level = compression < 0 ? 0 : (compression > 9 ? 9 : compression);
    sd_png_error_t *ctx = sd_calloc(1, sizeof(*ctx));
    png_structp png = png_create_write_struct_2(PNG_LIBPNG_VER_STRING, ctx, png_error_handler,
                                                png_warning_handler, NULL, NULL, NULL);
    if (png == NULL) {
        free(ctx);
        sd_error_set(err, SD_ECODE_IMAGE_ENCODE_FAILED, "Cannot initialize the PNG encoder.");
        return SD_ERR;
    }
    png_infop info = png_create_info_struct(png);
    if (info == NULL) {
        png_destroy_write_struct(&png, NULL);
        free(ctx);
        sd_error_set(err, SD_ECODE_IMAGE_ENCODE_FAILED, "Cannot initialize PNG metadata.");
        return SD_ERR;
    }

    if (setjmp(png_jmpbuf(png)) != 0) {
        sd_error_set(err, SD_ECODE_IMAGE_ENCODE_FAILED, "PNG encoding failed: %s",
                     ctx->message[0] != '\0' ? ctx->message : "libpng error");
        png_destroy_write_struct(&png, &info);
        free(ctx);
        return SD_ERR;
    }

    png_init_io(png, fp);
    png_set_compression_level(png, level);
    png_set_IHDR(png, info, (png_uint_32)image->width, (png_uint_32)image->height, 8,
                 PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);

    size_t row_bytes = (size_t)image->width * 3u;
    for (int y = 0; y < image->height; y++) {
        png_write_row(png, (png_const_bytep)(image->rgb + (size_t)y * row_bytes));
    }
    png_write_end(png, info);
    png_destroy_write_struct(&png, &info);
    free(ctx);
    return SD_OK;
}

/* ------------------------------------------------------------------------- */
/* JPEG encoding                                                             */
/* ------------------------------------------------------------------------- */

typedef struct sd_jpeg_error {
    struct jpeg_error_mgr pub;
    jmp_buf jump;
    char message[JMSG_LENGTH_MAX];
} sd_jpeg_error_t;

static void jpeg_error_exit(j_common_ptr cinfo)
{
    sd_jpeg_error_t *err = (sd_jpeg_error_t *)cinfo->err;
    (*cinfo->err->format_message)(cinfo, err->message);
    longjmp(err->jump, 1);
}

static void jpeg_output_message(j_common_ptr cinfo)
{
    (void)cinfo;
}

static int encode_jpeg(FILE *fp, const sd_image_t *image, int quality, sd_error_t *err)
{
    struct jpeg_compress_struct cinfo;
    memset(&cinfo, 0, sizeof(cinfo));
    sd_jpeg_error_t *jerr = sd_calloc(1, sizeof(*jerr));
    cinfo.err = jpeg_std_error(&jerr->pub);
    jerr->pub.error_exit = jpeg_error_exit;
    jerr->pub.output_message = jpeg_output_message;

    if (setjmp(jerr->jump) != 0) {
        sd_error_set(err, SD_ECODE_IMAGE_ENCODE_FAILED, "JPEG encoding failed: %s",
                     jerr->message[0] != '\0' ? jerr->message : "libjpeg error");
        jpeg_destroy_compress(&cinfo);
        free(jerr);
        return SD_ERR;
    }

    jpeg_create_compress(&cinfo);
    jpeg_stdio_dest(&cinfo, fp);
    cinfo.image_width = (JDIMENSION)image->width;
    cinfo.image_height = (JDIMENSION)image->height;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, quality, TRUE);
    jpeg_start_compress(&cinfo, TRUE);

    size_t row_bytes = (size_t)image->width * 3u;
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW row =
            (JSAMPROW)(image->rgb + (size_t)cinfo.next_scanline * row_bytes);
        (void)jpeg_write_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    free(jerr);
    return SD_OK;
}

/* ------------------------------------------------------------------------- */
/* Atomic file output                                                        */
/* ------------------------------------------------------------------------- */

static int build_temp_path(const char *final_path, char *temp_path, size_t temp_size,
                           sd_error_t *err)
{
    const char *slash = strrchr(final_path, '/');
    if (slash == NULL) {
        if (snprintf(temp_path, temp_size, ".fossdive-tmp-XXXXXX") >= (int)temp_size) {
            sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Temporary output path is too long.");
            return SD_ERR;
        }
        return SD_OK;
    }
    size_t dir_len = (size_t)(slash - final_path);
    if (dir_len == 0) {
        if (snprintf(temp_path, temp_size, "/.fossdive-tmp-XXXXXX") >= (int)temp_size) {
            sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Temporary output path is too long.");
            return SD_ERR;
        }
        return SD_OK;
    }
    if (dir_len + 1 + 24 >= temp_size) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Temporary output path is too long.");
        return SD_ERR;
    }
    memcpy(temp_path, final_path, dir_len);
    memcpy(temp_path + dir_len, "/.fossdive-tmp-XXXXXX", 21);
    return SD_OK;
}

int sd_image_write_atomic(const sd_image_t *image, const char *format, int quality,
                          int compression, const char *final_path, size_t *bytes_out,
                          sd_error_t *err)
{
    if (image == NULL || image->rgb == NULL || image->width <= 0 || image->height <= 0 ||
        format == NULL || final_path == NULL || final_path[0] == '\0') {
        sd_error_set(err, SD_ECODE_INTERNAL_ERROR, "Invalid image output arguments.");
        return SD_ERR;
    }
    bool png = strcmp(format, "png") == 0;
    bool jpeg = strcmp(format, "jpeg") == 0;
    if (!png && !jpeg) {
        sd_error_set(err, SD_ECODE_INVALID_FORMAT, "Unsupported image format '%s'. Use png or jpeg.",
                     format);
        return SD_ERR;
    }
    if (quality < 1 || quality > 100) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "JPEG quality must be between 1 and 100.");
        return SD_ERR;
    }
    if (compression < 0 || compression > 9) {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "PNG compression must be between 0 and 9.");
        return SD_ERR;
    }

    char temp_path[SD_PATH_MAX];
    if (build_temp_path(final_path, temp_path, sizeof(temp_path), err) != SD_OK) {
        return SD_ERR;
    }
    int fd = mkstemp(temp_path);
    if (fd < 0) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot create temporary image file: %s",
                     strerror(errno));
        return SD_ERR;
    }
    FILE *fp = fdopen(fd, "wb");
    if (fp == NULL) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot open temporary image stream: %s",
                     strerror(errno));
        (void)close(fd);
        (void)unlink(temp_path);
        return SD_ERR;
    }

    int rc = png ? encode_png(fp, image, compression, err) : encode_jpeg(fp, image, quality, err);
    if (rc == SD_OK) {
        if (fflush(fp) != 0 || ferror(fp)) {
            sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot flush image data: %s",
                         strerror(errno));
            rc = SD_ERR;
        }
    }
    off_t written = 0;
    if (rc == SD_OK) {
        written = ftello(fp);
        if (written < 0) {
            sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot measure image file: %s",
                         strerror(errno));
            rc = SD_ERR;
        }
    }
    if (fclose(fp) != 0 && rc == SD_OK) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot close image file: %s", strerror(errno));
        rc = SD_ERR;
    }
    if (rc != SD_OK) {
        (void)unlink(temp_path);
        return SD_ERR;
    }
    if (rename(temp_path, final_path) != 0) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot move image into place at '%s': %s",
                     final_path, strerror(errno));
        (void)unlink(temp_path);
        return SD_ERR;
    }
    if (bytes_out != NULL) {
        *bytes_out = (size_t)written;
    }
    return SD_OK;
}
