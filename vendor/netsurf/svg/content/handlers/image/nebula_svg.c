/* Static SVG image content. NanoSVG decodes local vector geometry and never
 * invokes the browser's document, scripting or networking services. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "utils/config.h"
#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/content.h"
#include "content/llcache.h"
#include "content/content_protected.h"
#include "content/content_factory.h"
#include "desktop/bitmap.h"
#include "desktop/gui_internal.h"
#include "netsurf/bitmap.h"
#include "image/image_cache.h"
#include "image/svg.h"

#define NANOSVG_IMPLEMENTATION
#define NANOSVG_ALL_COLOR_KEYWORDS
#include "nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvgrast.h"

struct vector_content {
    struct content base;
    NSVGimage *image;
};

static nserror vector_create(const content_handler *handler, lwc_string *mime,
                             const struct http_parameter *params, llcache_handle *cache,
                             const char *charset, bool quirks, struct content **result)
{
    struct vector_content *svg = calloc(1, sizeof(*svg));
    if (!svg)
        return NSERROR_NOMEM;
    nserror err = content__init(&svg->base, handler, mime, params, cache, charset, quirks);
    if (err) {
        free(svg);
        return err;
    }
    *result = &svg->base;
    return NSERROR_OK;
}

static struct bitmap *vector_bitmap(struct content *c)
{
    struct vector_content *svg = (struct vector_content *)c;
    NSVGrasterizer *raster = nsvgCreateRasterizer();
    if (!raster)
        return NULL;
    struct bitmap *bitmap = guit->bitmap->create(c->width, c->height, BITMAP_NONE);
    if (bitmap) {
        nsvgRasterize(raster, svg->image, 0, 0, 1, guit->bitmap->get_buffer(bitmap), c->width, c->height,
                      guit->bitmap->get_rowstride(bitmap));
        bitmap_format_to_client(bitmap, &(bitmap_fmt_t){.layout = BITMAP_LAYOUT_R8G8B8A8, .pma = false});
        guit->bitmap->modified(bitmap);
    }
    nsvgDeleteRasterizer(raster);
    return bitmap;
}

/* The scan converter uses signed fixed-point edge coordinates internally. */
static bool drawable(const NSVGimage *image)
{
    if (!image || !isfinite(image->width) || !isfinite(image->height) || image->width <= 0 ||
        image->height <= 0 || image->width > 4096 || image->height > 4096 ||
        ceilf(image->width) * ceilf(image->height) > 4194304)
        return false;
    size_t points = 0;
    for (const NSVGshape *shape = image->shapes; shape; shape = shape->next) {
        if (!isfinite(shape->strokeWidth) || shape->strokeWidth > 8192)
            return false;
        for (const NSVGpath *path = shape->paths; path; path = path->next) {
            if (path->npts < 1 || (size_t)path->npts > 65536 - points)
                return false;
            points += (size_t)path->npts;
            for (int i = 0; i < 2 * path->npts; i++)
                if (!isfinite(path->pts[i]) || fabsf(path->pts[i]) > 32768)
                    return false;
        }
    }
    return true;
}

static bool vector_convert(struct content *c)
{
    struct vector_content *svg = (struct vector_content *)c;
    size_t n;
    const uint8_t *data = content__get_source_data(c, &n);
    if (!data || !n || n > 262144 || memchr(data, 0, n)) {
        content_broadcast_error(c, NSERROR_BAD_CONTENT, NULL);
        return false;
    }
    char *xml = malloc(n + 1);
    if (!xml) {
        content_broadcast_error(c, NSERROR_NOMEM, NULL);
        return false;
    }
    memcpy(xml, data, n);
    xml[n] = 0;
    svg->image = nsvgParse(xml, "px", 96);
    free(xml);
    if (!drawable(svg->image)) {
        content_broadcast_error(c, NSERROR_BAD_CONTENT, NULL);
        return false;
    }
    c->width = (int)ceilf(svg->image->width);
    c->height = (int)ceilf(svg->image->height);
    c->size = c->width * c->height * 4;
    nserror err = image_cache_add(c, NULL, vector_bitmap);
    if (err != NSERROR_OK) {
        content_broadcast_error(c, err, NULL);
        return false;
    }
    content_set_ready(c);
    content_set_done(c);
    content_set_status(c, "");
    return true;
}

static void vector_destroy(struct content *c)
{
    nsvgDelete(((struct vector_content *)c)->image);
    image_cache_destroy(c);
}

static nserror vector_clone(const struct content *old, struct content **result)
{
    struct vector_content *svg = calloc(1, sizeof(*svg));
    if (!svg)
        return NSERROR_NOMEM;
    nserror err = content__clone(old, &svg->base);
    if (!err && (old->status == CONTENT_STATUS_READY || old->status == CONTENT_STATUS_DONE) &&
        !vector_convert(&svg->base))
        err = NSERROR_CLONE_FAILED;
    if (err) {
        content_destroy(&svg->base);
        return err;
    }
    *result = &svg->base;
    return NSERROR_OK;
}

static const content_handler vector_handler = {.create = vector_create,
                                               .data_complete = vector_convert,
                                               .destroy = vector_destroy,
                                               .redraw = image_cache_redraw,
                                               .clone = vector_clone,
                                               .get_internal = image_cache_get_internal,
                                               .type = image_cache_content_type,
                                               .is_opaque = image_cache_is_opaque,
                                               .no_share = false};
static const char *svg_types[] = {"image/svg+xml"};
CONTENT_FACTORY_REGISTER_TYPES(svg, svg_types, vector_handler);
