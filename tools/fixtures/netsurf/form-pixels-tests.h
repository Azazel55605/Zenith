#include "desktop/textarea.h"

/* A thin border and a CSS sprite must stay visible at the device DPI used
 * by the installed browser. Exercise both block and inline backgrounds. */
static void check_form_pixels(void)
{
    int original = browser_get_dpi();
    const int resolutions[] = {90, 96, 144};
    for (size_t i = 0; i < sizeof(resolutions) / sizeof(resolutions[0]); i++) {
        int dpi = resolutions[i];
        assert(browser_set_dpi(dpi) == NSERROR_OK);
        char path[] = "/tmp/nebula-form-pixels-XXXXXX.html";
        int fd = mkstemps(path, 5);
        FILE *file = fd < 0 ? NULL : fdopen(fd, "w");
        assert(file);
        /* A 4x64 raster: 48 red rows followed by 16 teal rows. */
        fputs("<!doctype html><title>Device pixel controls</title>"
              "<style>body{margin:8px;background:white}"
              "input{display:block;width:160px;height:24px;padding:3px 6px;border:1px solid #38495a}"
              ".tile{background:#6b3889 url(data:image/png;base64,"
              "iVBORw0KGgoAAAANSUhEUgAAAAQAAABACAIAAACyWkFTAAAAIUlEQVR4nGNcY+jGAANMDEhglDPKo"
              "T6HUXvGlEHkHIo5AJY0AvlEKPhqAAAAAElFTkSuQmCC) repeat-x 0 -48px}"
              "div.tile{margin:4px 0;width:120px;height:15px}"
              "p{margin:0;font:12px/12px sans-serif}"
              ".choice{position:relative;display:inline-flex;align-items:center;gap:4px;"
              "width:100px;height:32px;border:0;padding:0;background:#263955;color:white;overflow:hidden}"
              ".choice i{flex:none;width:14px;height:12px;background:#42ac85}.choice span{flex:none;width:40px;font:12px/16px sans-serif}"
              ".feedback{position:absolute;top:0;left:0;width:100%;height:100%;opacity:0;background:white}"
              ".feedback b{position:absolute;top:0;left:0;width:80px;height:20px;background:red}"
              "input[type=submit]{height:40px;line-height:12px} .bounded{display:inline-block;"
              "min-height:40px;padding:6px 3px;border:1px solid black;box-sizing:border-box}"
              ".short{height:80px;max-height:40px} .relative{min-height:50%}"
              ".fit{display:inline-block;min-width:72px;padding:0 8px;box-sizing:border-box}"
              ".fit i{display:block;width:64px;height:8px}.holder{height:80px}table{border-spacing:0}td{border:0.5px solid #71513a}"
              "textarea{position:absolute;left:220px;top:8px;width:80px;height:22px;"
              "border:0;padding:0;background:#efdbbc;color:black}"
              "#clipped{overflow:hidden}#scrollable{top:48px;overflow:auto}"
              "</style><input id=q><input id=submit type=submit value=Find>"
              "<textarea id=clipped>a\nb\nc\nMMMMMM</textarea><textarea id=scrollable>a\nb\nc\nd</textarea>"
              "<button class=choice id=choice><i id=indicator></i><span id=caption>Keep</span>"
              "<em class=feedback><b></b></em></button>"
              "<a id=minimum class=bounded>a</a><span id=maximum class='bounded short'>b</span>"
              "<div class=holder><a id=relative class='bounded relative'>c</a></div>"
              "<a class=fit id=natural><i></i></a><div id=block class=tile></div>"
              "<p><span id=inline class=tile>&nbsp;&nbsp;&nbsp;&nbsp;</span></p>"
              "<table><tr><td id=cell>one</td></tr></table>", file);
        assert(fclose(file) == 0);
        enter_address(path);
        await_document("Device pixel controls");
        assert(unlink(path) == 0);
        run_alarms();
        assert(render_page(&window, page_rect()));
        struct hlcache_handle *page = browser_window_get_content(window.browser);
        struct box *clipped = live_media_box(page, "clipped");
        struct box *scrollable = live_media_box(page, "scrollable");
        int sx, sy;
        assert(clipped && scrollable && clipped->gadget && scrollable->gadget);
        box_coords(clipped, &sx, &sy);
        assert(W.page[(sy + 3) * W.page_w + sx + clipped->width - 3] == 0xffefdbbc);
        box_coords(scrollable, &sx, &sy);
        assert(W.page[(sy + 3) * W.page_w + sx + scrollable->width - 3] != 0xffefdbbc);
        assert(!textarea_scroll(clipped->gadget->data.text.ta, 0, 12));
        assert(textarea_scroll(scrollable->gadget->data.text.ta, 0, 12));
        box_coords(clipped, &sx, &sy);
        for (int move_to_end = 1; move_to_end >= 0; move_to_end--) {
            assert(textarea_set_caret(clipped->gadget->data.text.ta, move_to_end ? 12 : 0));
            assert(render_page(&window, page_rect()));
            unsigned ink = 0;
            for (int py = sy; py < sy + clipped->height; py++)
                for (int px = sx + 20; px < sx + 40; px++)
                    ink += W.page[py * W.page_w + px] != 0xffefdbbc;
            assert((ink > 0) == move_to_end);
        }
        struct box *field = live_media_box(page, "q");
        assert(field && field->width == 160 * dpi / 96);
        int x, y;
        box_coords(field, &x, &y);
        assert(field->border[TOP].width == 1 && W.page[(y-1)*W.page_w+x+5] == 0xff38495a);
        struct box *button = live_media_box(page, "submit");
        assert(button && button->children && button->children->height < button->height);
        assert(button->children->y == button->padding[TOP] +
               (button->height - button->children->height) / 2);
        struct box *choice = live_media_box(page, "choice");
        struct box *indicator = live_media_box(page, "indicator");
        struct box *caption = live_media_box(page, "caption");
        assert(choice && indicator && caption && choice->gadget && choice->type == BOX_INLINE_FLEX);
        int cx, cy, ix, iy, tx, ty;
        box_coords(choice, &cx, &cy);
        box_coords(indicator, &ix, &iy);
        box_coords(caption, &tx, &ty);
        assert(tx >= ix + indicator->width && ty >= cy && ty + caption->height <= cy + choice->height);
        assert(W.page[(iy + indicator->height / 2) * W.page_w + ix + indicator->width / 2] == 0xff42ac85);
        assert(W.page[(cy + 2) * W.page_w + cx + 2] == 0xff263955);
        const char *bounded[] = {"minimum", "maximum", "relative"};
        for (size_t n = 0; n < sizeof(bounded) / sizeof(bounded[0]); n++) {
            struct box *box = live_media_box(page, bounded[n]);
            assert(box);
            int outer = box->height + box->padding[TOP] + box->padding[BOTTOM] +
                        box->border[TOP].width + box->border[BOTTOM].width;
            assert(outer == 40 * dpi / 96);
        }
        struct box *natural = live_media_box(page, "natural");
        assert(natural && natural->width == 64 * dpi / 96);
        struct box *cell = live_media_box(page, "cell");
        assert(cell && cell->border[TOP].width == 1);
        struct box *tile = live_media_box(page, "block");
        assert(tile);
        box_coords(tile, &x, &y);
        assert(W.page[(y+1)*W.page_w+x+4] == 0xff2b9894);
        assert(W.page[(y+tile->height-2)*W.page_w+x+4] == 0xff2b9894);
        struct box *span = live_media_box(page, "inline");
        assert(span);
        box_coords(span, &x, &y);
        assert(W.page[(y+2)*W.page_w+x+2] == 0xff2b9894);
    }
    assert(browser_set_dpi(original) == NSERROR_OK);
    puts("PASS form borders, centered labels, border-box height constraints and block/inline sprite tiles at 90, 96 and 144 DPI");
}
