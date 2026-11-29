/* Public constructor, document clock, and network image lifecycle on one page. */
static const char *window_globals_page(void)
{
    return "<!doctype html><title>Photo preview</title><p id=result>Loading preview</p><script>"
           "var report=document.getElementById('result');"
           "function insist(ok,why){if(!ok)throw Error(why);}"
           "function failed(e){report.textContent='Preview failed '+e;}"
           "try {var started=performance.now(),origin=performance.timeOrigin,img=new Image(64,'32');img.id='photo';report.setAttribute('data-epoch',String(origin));"
           "insist(img instanceof HTMLImageElement && img instanceof Image && img.ownerDocument===document,'constructor');"
           "var empty=new Image();insist(empty.width===0 && empty.height===0 && empty.complete,'empty');"
           "insist(img.complete && img.width===64 && img.height===32 && !img.parentNode,'dimensions');"
           "insist(started>=0 && Math.abs(Date.now()-origin-started)<2000,'epoch');"
           "var loads=0;img.onload=function(){try{loads++;report.textContent='Decoded preview';"
           "insist(!img.parentNode && img.complete && img.naturalWidth===1 && img.naturalHeight===1,'detached decode');"
           "document.body.appendChild(img);var mistaken=new Image();"
           "mistaken.onerror=function(){try{insist(mistaken.complete && mistaken.naturalWidth===0,'error');"
           "var denied=new Image();denied.onerror=function(){try{insist(denied.complete,'denied');"
           "setTimeout(function(){try{insist(loads===1 && img.parentNode===document.body && img.width===64,'attached');"
           "insist(performance.now()>started && performance.timeOrigin===origin,'timer');"
           "report.textContent='Photo preview ready';}catch(e){failed(e);}},20);"
           "}catch(e){failed(e);}};denied.src='file:///private.jpg';}catch(e){failed(e);}};mistaken.src='unusable-photo';}catch(e){failed(e);}};"
           "report.textContent='Fetching preview';img.src='file:///superseded.jpg';img.src='photo.gif';insist(img.src==='https://other.test/order/photo.gif' && !img.complete,'source');"
           "}catch(e){failed(e);}</script>";
}

static double preview_epoch(void)
{
    struct box *report = live_media_box(browser_window_get_content(window.browser), "result");
    dom_string *name = NULL, *value = NULL;
    assert(report && report->node);
    assert(dom_string_create((const uint8_t *)"data-epoch", 10, &name) == DOM_NO_ERR);
    assert(dom_element_get_attribute(report->node, name, &value) == DOM_NO_ERR && value);
    double epoch = strtod(dom_string_data(value), NULL);
    dom_string_unref(value);
    dom_string_unref(name);
    return epoch;
}

static void check_window_globals(void)
{
    const char *address = "https://other.test/order/window-globals.html";
    nsurl *url = NULL;
    int previous_dpi = browser_get_dpi();
    assert(browser_set_dpi(96) == NSERROR_OK);
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    assert(nsurl_create(address, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    unsigned requests_before = photo_requests;
    enter_address(address);
    await_document("Photo preview");
    wait_for_script_text("Photo preview ready");
    assert(photo_requests == requests_before + 1);
    struct box *photo = live_media_box(browser_window_get_content(window.browser), "photo");
    if (!photo || !photo->object || photo->width != 64 || photo->height != 32)
        fprintf(stderr, "Image box %p decoded=%p size=%d x %d\n", (void *)photo, photo ? (void *)photo->object : NULL, photo ? photo->width : 0, photo ? photo->height : 0);
    assert(photo && photo->object && photo->width == 64 && photo->height == 32);
    double first_epoch = preview_epoch();
    enter_address("https://other.test/order/window-globals-next.html");
    await_document("Photo preview");
    wait_for_script_text("Photo preview ready");
    assert(preview_epoch() > first_epoch && photo_requests == requests_before + 2);
    assert(!html_get_script_errors(browser_window_get_content(window.browser)).runtime);
    close_tab(W.active);
    assert(browser_set_dpi(previous_dpi) == NSERROR_OK);
    run_alarms();
    puts("PASS document elapsed and epoch clocks, detached Image load/error, intrinsic dimensions and no-store reuse on attachment");
}
