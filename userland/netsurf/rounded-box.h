/* Solid CSS box decoration. Four vertical samples with exact horizontal span
 * coverage keep pill edges smooth even at fractional scaling. The flat middle
 * of each row is filled in a single pass. */
struct rounded_edge {
    double left, top, right, bottom;
    double rx[4], ry[4];
};

struct rounded_span {
    double left, right;
};

static double corner_inset(double rx, double ry, double distance)
{
    if (distance >= ry || rx <= 0 || ry <= 0) return 0;
    double t = 1 - distance / ry;
    return rx * (1 - sqrt(1 - t * t));
}

static struct rounded_span rounded_span_at(const struct rounded_edge *edge, double y)
{
    if (y < edge->top || y >= edge->bottom || edge->left >= edge->right)
        return (struct rounded_span){0, 0};
    double top = y - edge->top, bottom = edge->bottom - y;
    double lt = corner_inset(edge->rx[0], edge->ry[0], top);
    double lb = corner_inset(edge->rx[3], edge->ry[3], bottom);
    double rt = corner_inset(edge->rx[1], edge->ry[1], top);
    double rb = corner_inset(edge->rx[2], edge->ry[2], bottom);
    return (struct rounded_span){edge->left + (lt > lb ? lt : lb), edge->right - (rt > rb ? rt : rb)};
}

static double span_coverage(struct rounded_span s, int x)
{
    double left = s.left > x ? s.left : x;
    double right = s.right < x+1.0 ? s.right : x+1.0;
    return right > left ? right - left : 0;
}

static uint32_t rounded_side(const struct rect *b, const struct plot_rounded_box *s, double x, double y)
{
    double dist[] = {y-b->y0, b->x1-x, b->y1-y, x-b->x0};
    double best = 0;
    int found = -1;
    for (int i = 0; i < 4; i++) {
        if (!s->width[i]) continue;
        double d = dist[i] / s->width[i];
        if (found < 0 || d < best) {
            best = d;
            found = i;
        }
    }
    return found < 0 ? 0 : ns_color_to_nscss(s->border[found]);
}

static nserror rounded_box(const struct redraw_context *ctx, const struct rect *b,
                           const struct plot_rounded_box *s)
{
    struct page_raster *r = ctx->priv;
    struct rounded_edge outer = {.left=b->x0, .top=b->y0, .right=b->x1, .bottom=b->y1};
    struct rounded_edge inner = {.left=outer.left+s->width[3], .top=outer.top+s->width[0],
                                 .right=outer.right-s->width[1], .bottom=outer.bottom-s->width[2]};
    bool border = s->width[0] || s->width[1] || s->width[2] || s->width[3];
    for (int i = 0; i < 4; i++) {
        outer.rx[i] = s->x[i];
        outer.ry[i] = s->y[i];
        inner.rx[i] = outer.rx[i] - s->width[(i==0 || i==3) ? 3 : 1];
        inner.ry[i] = outer.ry[i] - s->width[i<2 ? 0 : 2];
    }
    uint32_t bg = ns_color_to_nscss(s->fill);
    int x0 = imax(b->x0, r->clip.x0), x1 = imin(b->x1, r->clip.x1);
    for (int y = imax(b->y0, r->clip.y0); y < imin(b->y1, r->clip.y1); y++) {
        struct rounded_span outside[4], inside[4];
        double common_left = x0, common_right = x1;
        for (unsigned k = 0; k < 4; k++) {
            double sy = y + (k + 0.5)/4;
            outside[k] = rounded_span_at(&outer, sy);
            inside[k] = border ? rounded_span_at(&inner, sy) : outside[k];
            if (inside[k].left > common_left) common_left = inside[k].left;
            if (inside[k].right < common_right) common_right = inside[k].right;
        }
        for (int x = x0; x < x1; x++) {
            if (x >= common_left && x+1.0 <= common_right) {
                int end = (int)common_right;
                fill(r, x, y, end, y+1, bg);
                x = end-1;
                continue;
            }
            double outer_area = 0, inner_area = 0;
            for (unsigned k = 0; k < 4; k++) {
                outer_area += span_coverage(outside[k], x);
                inner_area += span_coverage(inside[k], x);
            }
            unsigned coverage = (unsigned)(outer_area * (255.0/4) + 0.5);
            if (coverage == 0) continue;
            uint32_t *dst = &r->pixels[(long)y*r->stride+x];
            uint32_t color = *dst;
            if (bg >> 24) page_blend(&color, bg, bg >> 24);
            if (border && outer_area > inner_area) {
                uint32_t edge = rounded_side(b, s, x+0.5, y+0.5);
                unsigned alpha = (unsigned)((edge >> 24) * ((outer_area-inner_area)/outer_area) + 0.5);
                if (alpha) page_blend(&color, edge, alpha);
            }
            page_blend(dst, color, coverage);
        }
    }
    return NSERROR_OK;
}
