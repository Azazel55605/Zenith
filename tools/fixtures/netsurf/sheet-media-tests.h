#include "netsurf/browser.h"

/* Exercise separate HTML media attributes and CSS rules on one live document. */
static void check_stylesheet_media(void)
{
    bool previous_sidebar = W.sidebar_hidden;
    int previous_dpi = browser_get_dpi(), previous_font = nsoption_int(font_size);
    assert(browser_set_dpi(96) == NSERROR_OK);
    nsoption_set_int(font_size, 120);
    W.sidebar_hidden = false;
    relayout_all();
    char path[] = "/tmp/nebula-sheet-media-XXXXXX.html";
    int fd = mkstemps(path, 5);
    assert(fd >= 0);
    FILE *file = fdopen(fd, "w");
    assert(file);
    fputs("<!doctype html><title>Conditional sheets</title>"
          "<style>body{margin:0}div{width:100px;height:24px;background:#998877}</style>"
          "<style media='(max-width:599px)'>#embedded{background:#21587c}</style>"
          "<link rel=stylesheet media='(min-width:600px)'"
          " href='data:text/css,%23linked%7Bbackground:%237b4930%7D'>"
          "<style media='print'>div{background:#ffee00}</style>"
          "<style media='small'>div{background:#ff00ee}</style>"
          "<style media=' \t '>#empty{background:#435627}</style>"
          "<style>html{font-size:40px}"
          "@media (width < calc(290px * 2 + (10px + 10px))){#math{background:#376197}}"
          "@media (min-width:calc(580px + 20px)){#math{background:#916b41}}"
          "@media (calc(1rem * 2 + 480px) < width < min(1000px,600px)){#range{background:#485f71}}"
          "@media (width > calc(0px + 0%)){#range{background:#ff00ff}}"
          "@media only screen and (max-width:599px){#layout{background:#435627}}"
          "@media not screen and (max-width:599px){#layout{background:#915c47}}"
          "@media not print and (min-width:600px){#screen{background:#544f91}}"
          "@media not print and (unknown-feature:bogus){#future{background:#345491}}"
          "@media not screen and (unknown-feature:bogus){#screen{background:#ff0001}}"
          "@media not screen and (width:purple){#layout{background:#ff0002}}"
          "@media not screen and (orientation:sideways){#layout{background:#ff0003}}"
          "</style><div id=embedded></div><div id=linked></div><div id=empty></div>"
          "<div id=math></div><div id=range></div><div id=layout></div><div id=screen></div><div id=future></div>", file);
    assert(fclose(file) == 0);
    enter_address(path);
    await_document("Conditional sheets");
    assert(unlink(path) == 0);
    struct hlcache_handle *document = browser_window_get_content(window.browser);
    for (int step = 0; step < 3; ++step) {
        if (step) toggle_sidebar();
        bool wide = W.sidebar_hidden;
        struct zui_rect page = page_rect();
        long deadline = zui_motion_clock() + 2000;
        const int rows[] = {10, 32, 54, 80, 105, 130, 154, 178};
        const uint32_t narrow[] = {0xff21587c, 0xff998877, 0xff435627, 0xff376197, 0xff485f71,
                                   0xff435627, 0xff544f91, 0xff345491};
        const uint32_t wide_colors[] = {0xff998877, 0xff7b4930, 0xff435627, 0xff916b41, 0xff998877,
                                        0xff915c47, 0xff544f91, 0xff345491};
        const uint32_t *expected = wide ? wide_colors : narrow;
        size_t i;
        do {
            run_alarms();
            assert(render_page(&window, page));
            for (i = 0; i < sizeof(rows)/sizeof(rows[0]); i++) {
                if (W.page[rows[i] * page.w + 10] != expected[i]) break;
            }
            if (i == sizeof(rows)/sizeof(rows[0])) break;
            usleep(1000);
        } while (zui_motion_clock() < deadline);
        if (i < sizeof(rows)/sizeof(rows[0])) {
            fprintf(stderr, "Media fixture at %d px, row %d: expected %08x, painted %08x\n",
                    page.w, rows[i], expected[i], W.page[rows[i] * page.w + 10]);
            abort();
        }
        assert(browser_window_get_content(window.browser) == document);
    }
    W.sidebar_hidden = previous_sidebar;
    nsoption_set_int(font_size, previous_font);
    assert(browser_set_dpi(previous_dpi) == NSERROR_OK);
    relayout_all();
    puts("PASS live style/link media, calculated width breakpoints and chained ranges using the initial rem");
}

/* Find is an overlay. Zoom changes the document's CSS viewport even while
 * that overlay has keyboard focus; closing it must retain the chosen zoom. */
static void check_zoom_with_find(void)
{
    int dpi = browser_get_dpi();
    assert(browser_set_dpi(96) == NSERROR_OK);
    bool sidebar = W.sidebar_hidden;
    W.sidebar_hidden = false;
    relayout_all();
    char path[] = "/tmp/nebula-zoom-find-XXXXXX.html";
    int fd = mkstemps(path, 5);
    assert(fd >= 0);
    FILE *file = fdopen(fd, "w");
    assert(file);
    fputs("<!doctype html><title>Find and zoom</title><style>body{margin:0}html{font-size:20px}"
          "#s{width:2rem;height:28px;background:#317140}"
          "@media(min-width:540px) and (min-height:400px){html{font-size:30px}#s{background:#5b3287}}"
          "</style><div id=s></div><p>needle</p>", file);
    assert(fclose(file) == 0);
    enter_address(path);
    await_document("Find and zoom");
    assert(unlink(path) == 0);
    struct hlcache_handle *document = browser_window_get_content(window.browser);
    struct zui_rect page = page_rect();
    assert(page.w == 548 && page.h == 404);
    const struct {
        int code, extra;
        bool find_open;
        int width;
        uint32_t rgb;
    } steps[] = {
        {'f', 0, true, 60, 0xff5b3287},
        {'+', 0, true, 44, 0xff317140},
        {0, 1, false, 44, 0xff317140},
        {'0', 0, false, 60, 0xff5b3287}
    };
    for (size_t i = 0; i < sizeof(steps)/sizeof(steps[0]); i++) {
        key(&window, &(struct zenith_gui_event){.type=Z_GUI_KEY, .code=steps[i].code,
                .extra=steps[i].extra, .modifiers=steps[i].code ? 2 : 0});
        assert(window.find_open == steps[i].find_open);
        int width = 0;
        long deadline = zui_motion_clock() + 2000;
        do {
            run_alarms();
            assert(render_page(&window, page));
            width = 0;
            while (width < page.w && W.page[8 * page.w + width] == steps[i].rgb)
                width++;
            if (width == steps[i].width) break;
            usleep(1000);
        } while (zui_motion_clock() < deadline);
        if (width != steps[i].width) {
            fprintf(stderr, "Ctrl+F/zoom step %zu: expected %d px, painted %d\n", i, steps[i].width, width);
            abort();
        }
        assert(browser_window_get_content(window.browser) == document);
    }
    W.sidebar_hidden = sidebar;
    assert(browser_set_dpi(dpi) == NSERROR_OK);
    relayout_all();
    puts("PASS Find overlay preserves viewport, keyboard zoom updates live width/height media and rem layout, reset restores geometry");
}
