/* The same fragment passes through Hubbub, the DOM accessors and vector
 * decoder. A bitmap-content check alone cannot establish an icon is visible. */
static void check_vector_markup(void)
{
    char file[] = "/tmp/nebula-vector-XXXXXX.html";
    int fd = mkstemps(file, 5);
    FILE *out = fd < 0 ? NULL : fdopen(fd, "w");
    assert(out);
    fputs("<!doctype html><meta charset=utf-8><base href='https://example.org/articles/'><title>Vector article</title><style>body{background:white;margin:0}"
          "svg,img{display:block;width:48px;height:48px}"
          ".tools,.action{display:flex}.action{width:28px;height:28px}.action span{width:18px;height:18px}"
          ".action svg{width:100%;height:100%}</style>"
          "<svg id=icon viewBox='0 0 24 24'><g fill='#236e9d'>"
          "<path d='M6,8c1.1,0 2,-.9 2,-2s-.9,-2 -2,-2 -2,.9 -2,2 .9,2 2,2z'/>"
          "<circle cx='18' cy='18' r='3'/></g></svg>"
          "<img id=external src='data:image/svg+xml,%3Csvg%20width=%2224%22%20height=%2224%22%3E"
          "%3Crect%20width=%2224%22%20height=%2224%22%20fill=%22%238f3237%22/%3E%3C/svg%3E'>"
          "<div class=tools><div class=action><span><svg id=menu viewBox='0 0 960 960'>"
          "<circle cx='480' cy='480' r='160' fill='#3d6296'/></svg></span></div></div>"
          "<div class=tools><div id=measure style='width:10px;flex-basis:content'>"
          "<div style='width:32px;height:2px;background:#304219'></div></div>"
          "<div id=neighbor style='width:6px;height:2px;background:#87654f'></div></div>"
          "<img src='data:image/svg+xml,%3Csvg%20width=%2299999%22%20height=%2224%22/%3E' alt='large'>"
          "<template id=t><b data-x='&quot;&amp;'>A&amp;&lt;</b><!--note--><br></template>"
          "<p id=result>Pending</p><script>"
          "var t=document.getElementById('t'),v=document.getElementById('icon');"
          "var correct=t.innerHTML==='<b data-x=\"&quot;&amp;\">A&amp;&lt;</b><!--note--><br>'"
          "&&t.outerHTML.indexOf('<template id=\"t\">')===0&&v.outerHTML.indexOf('viewBox=')>=0"
          "&&document.URL===location.href&&document.documentURI===location.href"
          "&&document.baseURI==='https://example.org/articles/'&&v.baseURI===document.baseURI"
          "&&document.contentType==='text/html'&&document.characterSet.toLowerCase()==='utf-8'"
          "&&document.inputEncoding===document.characterSet&&document.compatMode==='CSS1Compat'"
          "&&document.referrer===''&&atob(' eGk=')==='xi'&&btoa('xi')==='eGk=';"
          "try{atob('!');correct=false}catch(e){correct=correct&&e.name==='InvalidCharacterError'}"
          "document.getElementById('result').textContent=correct?'Markup ready':'Markup failed';"
          "</script>",
          out);
    assert(fclose(out) == 0);
    int previous = browser_get_dpi();
    bool previous_scripting = nsoption_bool(enable_javascript);
    assert(browser_set_dpi(96) == NSERROR_OK);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    nsurl *url = NULL;
    assert(netsurf_path_to_nsurl(file, &url) == NSERROR_OK);
    nsoption_set_bool(enable_javascript, true);
    assert(allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(file);
    await_document("Vector article");
    wait_for_script_text("Markup ready");
    assert(render_page(&window, page_rect()));
    hlcache_handle *page = browser_window_get_content(window.browser);
    struct box *icon = live_media_box(page, "icon"), *external = live_media_box(page, "external");
    assert(icon && icon->object && icon->width == 48 && icon->height == 48);
    assert(external && external->object && external->width == 48);
    int x, y;
    box_coords(icon, &x, &y);
    assert(W.page[(y + 12) * W.page_w + x + 12] == 0xff236e9d);
    assert(W.page[(y + 36) * W.page_w + x + 36] == 0xff236e9d);
    assert(W.page[(y + 24) * W.page_w + x + 24] == 0xffffffff);
    box_coords(external, &x, &y);
    assert(W.page[(y + 24) * W.page_w + x + 24] == 0xff8f3237);
    struct box *menu = live_media_box(page, "menu");
    assert(menu && menu->object && menu->width == 18 && menu->height == 18);
    box_coords(menu, &x, &y);
    assert(W.page[(y + 9) * W.page_w + x + 9] == 0xff3d6296);
    assert(W.page[(y + 9) * W.page_w + x + 3] == 0xffffffff);
    assert(W.page[(y + 9) * W.page_w + x + 22] == 0xffffffff);
    struct box *measure = live_media_box(page, "measure"), *neighbor = live_media_box(page, "neighbor");
    assert(measure && neighbor && measure->width == 32);
    box_coords(measure, &x, &y);
    assert(W.page[y * W.page_w + x + 31] == 0xff304219);
    assert(W.page[y * W.page_w + x + 32] == 0xff87654f);
    close_tab(W.active);
    run_alarms();
    nsoption_set_bool(enable_javascript, previous_scripting);
    assert(browser_set_dpi(previous) == NSERROR_OK);
    assert(unlink(file) == 0);
    puts(
        "PASS inline and external SVG pixels, flex item widths and content basis, and template serialization");
}
