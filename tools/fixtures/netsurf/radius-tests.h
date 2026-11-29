static uint32_t radius_pixel(struct box *box, int x, int y)
{
    int left, top;
    box_coords(box, &left, &top);
    int sx = left - box->border[LEFT].width + x;
    int sy = top - box->border[TOP].width + y;
    assert(sx >= 0 && sx < W.page_w && sy >= 0 && sy < W.page_h);
    return W.page[sy*W.page_w+sx];
}

static void check_border_radius(void)
{
    char path[] = "/tmp/nebula-corners-XXXXXX.html";
    FILE *file = fdopen(mkstemps(path, 5), "w");
    assert(file);
    fputs("<!doctype html><title>CSS rounded controls</title>"
          "<style>body{margin:8px;background:#fff}button,a,div{box-sizing:border-box}"
          "button{display:block;width:120px;height:40px;border:2px solid #233445;"
          "background:#1f65df;border-radius:999px;margin-bottom:8px}"
          ".asym{background:#60aa26;width:128px;height:48px;"
          "border-radius:50% 0 0 0 / 50% 0 0 0;border-bottom-right-radius:20px 14px !important;"
          "border-bottom-right-radius:0;border-top-left-radius:-1px}"
          "p{margin:14px 0}a{padding:4px 18px;background:#ba07a0;border-radius:50%;font:14px sans-serif}"
          "</style><button id=pill></button><div id=ellipse class=asym></div><p><a id=round>Sign in</a></p>", file);
    assert(fclose(file) == 0);
    int original = browser_get_dpi();
    const int resolutions[] = {90, 96, 144};
    for (size_t i = 0; i < sizeof(resolutions)/sizeof(resolutions[0]); i++) {
        assert(browser_set_dpi(resolutions[i]) == NSERROR_OK);
        enter_address(path);
        await_document("CSS rounded controls");
        run_alarms();
        assert(render_page(&window, page_rect()));
        struct hlcache_handle *page = browser_window_get_content(window.browser);
        struct box *pill = live_media_box(page, "pill"), *ellipse = live_media_box(page, "ellipse");
        struct box *link = live_media_box(page, "round");
        assert(pill && ellipse && link);
        int w = pill->width + pill->padding[LEFT]+pill->padding[RIGHT] +
                pill->border[LEFT].width+pill->border[RIGHT].width;
        int h = pill->height + pill->padding[TOP]+pill->padding[BOTTOM] +
                pill->border[TOP].width+pill->border[BOTTOM].width;
        assert(radius_pixel(pill, 0, 0) == 0xffffffff);
        assert(radius_pixel(pill, w-1, h-1) == 0xffffffff);
        assert(radius_pixel(pill, w/2, 0) == 0xff233445);
        uint32_t side = radius_pixel(pill, 0, h/2);
        /* Even at the midpoint the curved outside edge only partially covers
         * the first pixel. Its inner side must have the authored border hue. */
        assert(((side >> 16) & 255) >= 0x23 && ((side >> 16) & 255) <= 0x29);
        assert((side & 255) >= 0x45 && (side & 255) <= 0x4b);
        assert(radius_pixel(pill, w/2, h/2) == 0xff1f65df);
        bool antialiased = false;
        for (int y = 0; y < h/4; y++) {
            for (int x = 0; x < h/2; x++) {
                uint32_t color = radius_pixel(pill, x, y);
                unsigned red = (color >> 16) & 255;
                if (red > 0x23 && red < 0xff) antialiased = true;
            }
        }
        assert(antialiased);
        assert(radius_pixel(ellipse, 0, 0) == 0xffffffff);
        assert(radius_pixel(ellipse, ellipse->width-1, 0) == 0xff60aa26);
        assert(radius_pixel(ellipse, 0, ellipse->height-1) == 0xff60aa26);
        assert(radius_pixel(ellipse, ellipse->width-1, ellipse->height-1) == 0xffffffff);
        assert(radius_pixel(link, 0, 0) == 0xffffffff);
        assert(radius_pixel(link, link->padding[LEFT]/2, link->height/2) == 0xffba07a0);
    }
    assert(browser_set_dpi(original) == NSERROR_OK);
    assert(unlink(path) == 0);
    puts("PASS painted pill button, anti-aliased solid border, elliptical shorthand/longhand and rounded inline links at 90, 96 and 144 DPI");
}
