static const char *template_page(void)
{
    return "<!doctype html><head><title>Template contents</title><template id=head>"
           "<style>body{display:none}</style><script>throw Error('inert head');</script></template></head>"
           "<body><main id=host><template id=menu shadowrootmode=open>"
           "<div>Remember language</div><a>Clear hidden selection</a>"
           "<img src='should-not-load.js'><script src='should-not-load.js'></script>"
           "<template id=nested><i>Nested menu option</i></template></template>"
           "<template id=row><tr><td>Isolated table cell</td></tr></template>"
           "<p id=result>Fallback article</p><button id=use>Stamp template</button></main>"
           "<script>var step=0;try{var t=document.querySelector('#menu'), f=t.content;"
           "function insist(test){step++;if(!test)throw Error('template check');}"
           "insist(!document.querySelector('img') && t.firstChild===null && f===t.content);"
           "insist(f.nodeType===11 && !f.parentNode && f.querySelector('a').textContent==='Clear hidden selection');"
           "insist(f.querySelector('#nested').content.firstChild.textContent==='Nested menu option');"
           "var table=document.querySelector('#row').content;insist(table.firstChild===table.querySelector('tr') && table.querySelector('tr > td').textContent==='Isolated table cell');"
           "var copy=t.cloneNode(true), empty=t.cloneNode(false);"
           "insist(copy.content!==f && empty.content.firstChild===null && copy.content.querySelectorAll('a').length===1);"
           "insist(copy.content.querySelector('#nested').content.firstChild.textContent==='Nested menu option');"
           "var dynamic=document.createElement('template');dynamic.innerHTML='<strong>Stamped content</strong>';"
           "insist(dynamic.firstChild===null && dynamic.content.querySelector('strong')===dynamic.content.firstChild && dynamic.content.firstChild.textContent==='Stamped content');"
           "var foreign=document.implementation.createHTMLDocument('Other'),part=foreign.createElement('article');"
           "var item=foreign.createElement('a');item.setAttribute('href','child');item.textContent='Link';part.appendChild(item);"
           "var empty=document.importNode(part),copy=document.importNode(part,true);"
           "insist(!empty.firstChild&&copy!==part&&copy.ownerDocument===document&&copy.firstChild!==item);"
           "insist(copy.firstChild.ownerDocument===document&&copy.firstChild.firstChild.ownerDocument===document&&"
           "copy.firstChild.getAttribute('href')==='child'&&copy.textContent==='Link'&&part.firstChild===item);"
           "var imported=document.importNode(dynamic,true);insist(imported.content.firstChild.textContent==='Stamped content');"
           "var frozen=Object.freeze(document.createElement('template'));frozen.innerHTML='<b>Detached item</b>';"
           "var stamped=frozen.content.cloneNode(true);"
           "insist(frozen.content.firstChild!==stamped.firstChild&&stamped.firstChild.textContent==='Detached item');"
           "try{document.importNode(document,true);throw Error('accepted document')}catch(e){insist(e.name==='NotSupportedError')}"
           "document.getElementById('use').onclick=function(){document.getElementById('host').appendChild("
           "dynamic.content.cloneNode(true));};document.getElementById('result').textContent='Inert templates passed';}catch(e){document.getElementById('result').textContent='Step '+step+' '+e;}</script>";
}

static void check_templates(void)
{
    const char *address = "https://other.test/order/template.html";
    nsurl *url = NULL;
    nsoption_set_bool(enable_javascript, false);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    enter_address(address);
    await_document("Template contents");
    script_expect_text("Fallback article", true);
    script_expect_text("Remember language", false);
    script_expect_text("Clear hidden selection", false);
    nsoption_set_bool(enable_javascript, true);
    assert(nsurl_create(address, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address("https://other.test/order/template-active.html");
    await_document("Template contents");
    wait_for_script_text("Inert templates passed");
    script_expect_text("Stamped content", false);
    script_click("use");
    wait_for_script_text("Stamped content");
    assert(!html_get_script_errors(browser_window_get_content(window.browser)).runtime);
    enter_address("about:blank");
    await_document("about:blank");
    close_tab(W.active);
    run_alarms();
    puts("PASS inert templates hide menu text and resources, preserve separate nested/table fragments and stamp deep clones");
}
