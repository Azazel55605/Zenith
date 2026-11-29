/* MDN's two-sidebar layout uses this pair of selector/media rules. The
 * narrow rule removes the sidebar; the wide rule gives it horizontal padding. */
static void check_functional_selectors(void)
{
    int old_width = W.ui.width, old_dpi = browser_get_dpi();
    bool old_sidebar = W.sidebar_hidden;
    bool old_js = nsoption_bool(enable_javascript);
    assert(browser_set_dpi(96) == NSERROR_OK);
    W.sidebar_hidden = true;
    char path[] = "/tmp/nebula-selector-lists-XXXXXX.html";
    int fd = mkstemps(path, 5);
    FILE *file = fd >= 0 ? fdopen(fd, "w") : NULL;
    assert(file);
    fputs("<!doctype html><meta charset=utf-8><title>Functional selectors</title><style>"
          ":root{--layout-side-padding-min:12px;--layout-sidebar-padding:16px}"
          "@media (width >= calc(1rem * 2 + (15rem + 2rem) * 2 + 31rem)){"
          ":is(.layout__2-sidebars,.layout__2-sidebars-inline) .layout__left-sidebar{"
          "margin-left:calc(var(--layout-side-padding-min)*-1);padding-left:var(--layout-side-padding-min);"
          "padding-right:var(--layout-sidebar-padding)}}"
          "@media (width < calc(1rem * 2 + (15rem + 2rem) * 2 + 31rem)){"
          ":is(.layout__2-sidebars,.layout__2-sidebars-inline) .layout__left-sidebar{display:none}}"
          ".plain{width:89px}:where(#weight){width:14px}"
          ":is(.rank,#absent){width:95px}.rank.rank{width:17px}"
          ":is(.entry,#id::after).entry{width:28px}.entry.entry{width:44px}"
          ":is(:unknown(k,m), :where(article) > .start + .end){height:37px}"
          ":where(.unused) .other{height:99px}"
          "@supports selector(:where(.entry)){.entry{height:41px}}"
          "@supports selector(:is(.entry,:unknown)){.entry{height:13px}}"
          "</style><main id=scope class=layout__2-sidebars-inline>"
          "<aside class=layout__left-sidebar id=left>Article index</aside>"
          "<article><p id=weight class='start plain'>One</p><p id=rank class='end rank'>Two</p>"
          "<p id=entry class=entry>Three</p></article></main>"
          "<p id=result>Pending</p><script>var checks=0;function ok(v){if(!v)throw Error(checks);checks++}"
          "var m=document.getElementById('scope'),r=document.getElementById('rank');"
          "try{ok(m.querySelector(':is(:scope,.none)>article')===r.parentNode);"
          "ok(r.matches(':IS(nope|branch, ::before, article > .start + :where(.end))'));"
          "ok(r.closest(':where(body > main)')===m);ok(!r.matches(':is()'));"
          "ok(!r.matches(':is(:no,::before)'));ok(r.matches(':not(:is(.nonmatch))'));"
          "ok(m.querySelectorAll(':is(.end, .start) ~ .entry').length===1);"
          "ok(!r.matches(':where(:hover(),#never)'));"
          "var nested='.end';for(var i=0;i<20;i++)nested=':is('+nested+')';"
          "var limited=false;try{r.matches(nested)}catch(e){limited=e.name==='RangeError'}ok(limited);"
          "document.getElementById('result').textContent='Functional DOM queries passed'}"
          "catch(e){document.getElementById('result').textContent='Failed selector check '+checks}</script>", file);
    assert(fclose(file) == 0);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    nsurl *url;
    assert(netsurf_path_to_nsurl(path, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    nsoption_set_bool(enable_javascript, true);
    W.ui.width = 1260;
    relayout_all();
    enter_address(path);
    await_document("Functional selectors");
    wait_for_script_text("Functional DOM queries passed");
    struct hlcache_handle *page = browser_window_get_content(window.browser);
    assert(live_media_box(page, "weight")->width == 89);
    assert(live_media_box(page, "rank")->width == 95 && live_media_box(page, "rank")->height == 37);
    assert(live_media_box(page, "entry")->width == 44 && live_media_box(page, "entry")->height == 41);
    struct box *left = live_media_box(page, "left");
    assert(left && left->padding[LEFT] == 12 && left->padding[RIGHT] == 16);
    assert(unlink(path) == 0);
    W.ui.width = 900;
    relayout_all();
    for (unsigned i = 0; i < 2000 && live_media_box(page, "left"); i++) {
        run_alarms();
        usleep(1000);
    }
    assert(!live_media_box(page, "left"));
    close_tab(W.active);
    nsoption_set_bool(enable_javascript, old_js);
    W.ui.width = old_width;
    W.sidebar_hidden = old_sidebar;
    assert(browser_set_dpi(old_dpi) == NSERROR_OK);
    relayout_all();
    run_alarms();
    puts("PASS MDN sidebar breakpoint, :is/:where cascade specificity, forgiving branches, complex nested selectors and bounded DOM queries");
}
