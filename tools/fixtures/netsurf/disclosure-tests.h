static void disclosure_body(bool expected)
{
    long end = zui_motion_clock() + 5000;
    while ((live_media_box(browser_window_get_content(window.browser), "body") != NULL) != expected) {
        assert(zui_motion_clock() < end);
        run_alarms();
        usleep(1000);
    }
    assert(render_page(&window, page_rect()));
    script_expect_text("Text outside any element", expected);
}

static void check_html_disclosures(void)
{
    char path[] = "/tmp/nebula-disclosure-XXXXXX.html";
    int fd = mkstemps(path, 5);
    FILE *out = fd < 0 ? NULL : fdopen(fd, "w");
    assert(out);
    fputs("<!doctype html><meta charset=utf-8><title>Disclosures</title>"
          "<style>summary span,summary a{display:inline-block}#body{display:block!important}</style>"
          "<details id=d>Text outside any element<p id=body>Article body</p>"
          "<summary id=first><span id=label>Read more</span> <a id=link href='about:blank'>Visit link</a></summary>"
          "<summary id=later>Extra summary</summary>"
          "<details><summary id=inner>Inner disclosure</summary><p id=secret>Inner information</p></details></details>"
          "<details open><summary>Initially open</summary><p id=visible>Initial body</p></details>"
          "<details id=fallback><p id=fallbackbody>Fallback body</p></details>"
          "<button id=scriptbutton type=button>Toggle by script</button><p id=state>Waiting</p>"
          "<script>var d=document.getElementById('d'); document.getElementById('scriptbutton').onclick=function(){"
          "d.open=!d.open; document.getElementById('state').textContent=d.open&&d.hasAttribute('open')?'Script opened':'Script closed'};"
          "document.getElementById('first').addEventListener('click',function(e){e.preventDefault()});</script>", out);
    assert(fclose(out) == 0);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    enter_address(path);
    await_document("Disclosures");
    struct hlcache_handle *page = browser_window_get_content(window.browser);
    disclosure_body(false);
    assert(live_media_box(page, "visible") && !live_media_box(page, "later"));
    script_click("label");
    disclosure_body(true);
    assert(live_media_box(page, "later") && !live_media_box(page, "secret"));
    script_click("later");
    run_alarms();
    disclosure_body(true);
    script_click("inner");
    run_alarms();
    assert(live_media_box(page, "secret"));
    script_click("label");
    disclosure_body(false);

    assert(!live_media_box(page, "fallbackbody"));
    script_expect_text("Details", true);
    script_click("fallback");
    run_alarms();
    assert(live_media_box(page, "fallbackbody"));

    script_click("link");
    await_document("about:blank");
    nsurl *url;
    assert(netsurf_path_to_nsurl(path, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    nsoption_set_bool(enable_javascript, true);
    enter_address(path);
    await_document("Disclosures");
    script_click("label"); /* The listener cancels default activation. */
    run_alarms();
    disclosure_body(false);
    script_click("scriptbutton");
    disclosure_body(true);
    script_expect_text("Script opened", true);
    script_click("scriptbutton");
    disclosure_body(false);
    script_expect_text("Script closed", true);
    assert(unlink(path) == 0);
    close_tab(W.active);
    run_alarms();
    puts("PASS native details/summary, closed direct text, nesting, link navigation, generated summary and reflected open");
}
