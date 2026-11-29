/* A high layer must escape auto-positioned ancestors, but cannot escape an
 * explicit lower context. A scroller clips children promoted for painting. */
static void check_stacking_order(void)
{
    char path[] = "/tmp/nebula-stacking-XXXXXX.html";
    int fd = mkstemps(path, 5);
    assert(fd >= 0);
    FILE *file = fdopen(fd, "w");
    assert(file);
    fputs("<!doctype html><title>Stacking order</title><style>"
          "body{margin:0}.anchor{position:relative}a{display:block;height:30px}"
          ".front{position:absolute;z-index:10;background:#cd427b;width:40px}"
          ".back{position:relative;background:#97532f;width:140px}"
          ".scope{position:absolute;z-index:-1}.far{position:absolute;z-index:99;"
          "background:#559177;width:110px}.clip{position:absolute;overflow:clip hidden;"
          "width:15px;height:30px;left:65px;top:0}.inner{position:absolute;z-index:8;"
          "background:#3c8bbc;width:80px}.carousel{width:70px;height:20px;overflow:auto hidden}"
          ".long{width:1700px;height:3px;background:#553f91}</style>"
          "<div class=anchor><a class=front href='#front'></a></div>"
          "<div class=scope><a class=far href='#far'></a></div>"
          "<div class=clip><a class=inner href='#clipped'></a></div>"
          "<a class=back href='#back'></a><div class=carousel><div class=long></div></div>", file);
    assert(fclose(file) == 0);
    int dpi = browser_get_dpi();
    assert(browser_set_dpi(96) == NSERROR_OK);
    enter_address(path);
    await_document("Stacking order");
    assert(unlink(path) == 0);
    assert(render_page(&window, page_rect()));
    const int x[] = {10, 50, 70, 86};
    const uint32_t colour[] = {0xffcd427b, 0xff97532f, 0xff3c8bbc, 0xff97532f};
    const char *fragment[] = {"#front", "#back", "#clipped", "#back"};
    for (size_t i = 0; i < sizeof(x)/sizeof(x[0]); i++) {
        assert(W.page[6 * W.page_w + x[i]] == colour[i]);
        struct browser_window_features features = {0};
        assert(browser_window_get_features(window.browser, x[i], 6, &features) == NSERROR_OK);
        assert(features.link && strstr(nsurl_access(features.link), fragment[i]));
    }
    extent(&window);
    assert(window.ex <= page_rect().w);
    assert(browser_set_dpi(dpi) == NSERROR_OK);
    puts("PASS CSS stacking order, negative context isolation, overflow clipping, pointer hits and horizontal page extent");
}
