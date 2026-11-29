/* A compact search component reveals a hidden form and transfers focus from
 * its button. All typing, cancellation, submission and Back use native input. */
static void check_text_field_focus(void)
{
    const char *address = "https://scripts.test/focus-component";
    nsurl *url = NULL;
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    assert(nsurl_create(address, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(address);
    await_document("Find a book");
    wait_for_script_text("Component ready");
    assert(!live_media_box(browser_window_get_content(window.browser), "term"));
    script_click("expand");
    wait_for_script_text("Editing books");
    key(&window, &(struct zenith_gui_event){.type = Z_GUI_KEY, .code = 'a'});
    key(&window, &(struct zenith_gui_event){.type = Z_GUI_KEY, .code = 'x'});
    key(&window, &(struct zenith_gui_event){.type = Z_GUI_KEY, .extra = 2});
    wait_for_script_text("One accepted search");
    assert(!strcmp(window.current, "https://scripts.test/focus-component?q=a"));
    assert(browser_window_history_back(window.browser, false) == NSERROR_OK);
    wait_for_script_text("Returned to catalog");
    assert(!live_media_box(browser_window_get_content(window.browser), "term"));
    script_click("expand");
    wait_for_script_text("Editing books");
    script_click("shadow-focus");
    wait_for_script_text("Editing shelf");
    key(&window, &(struct zenith_gui_event){.type = Z_GUI_KEY, .code = 'b'});
    wait_for_script_text("Shelf updated");
    close_tab(W.active);
    run_alarms();
    puts("PASS revealed text field, physical keyboard codes, focus events, shadow retargeting and Back");
}

static const char *focus_component_page(void)
{
    return "<!doctype html><title>Find a book</title><button id=expand>Find</button>"
           "<article-search><form id=panel hidden><input name=q id=term><input disabled id=disabled>"
           "<button>Submit</button></form></article-search>"
           "<button id=shadow-focus>Shelf</button><div id=host></div><p id=result>Waiting</p><script>"
           "var panel=document.getElementById('panel'),term=document.getElementById('term'),"
           "out=document.getElementById('result'),host=document.getElementById('host'),"
           "root=host.attachShadow({mode:'closed'}),inner=root.appendChild(document.createElement('input')),"
           "edits=0,codes=0,submits=0,blurred=0,focused=0;"
           "if(root.activeElement!==null||document.activeElement!==document.body)throw Error('initial focus');"
           "panel.hidden=undefined;if(panel.hidden!==false)throw Error('nullable hidden');"
           "panel.hidden='UNTIL-FOUND';if(panel.hidden!=='until-found')throw Error('hidden keyword');"
           "panel.hidden=true;if(panel.getAttribute('hidden')!=='')throw Error('boolean hidden');"
           "document.getElementById('expand').onclick=function(){panel.hidden=false;term.focus()};"
           "term.addEventListener('focus',function(){focused++});"
           "panel.addEventListener('focusin',function(e){if(e.target===term&&document.activeElement===term&&"
           "focused===1&&!panel.hasAttribute('hidden')){document.getElementById('disabled').focus();"
           "if(document.activeElement===term)out.textContent='Editing books'}});"
           "term.addEventListener('blur',function(){blurred++});"
           "term.addEventListener('input',function(){edits++});"
           "term.addEventListener('keydown',function(e){if(e.key==='a'&&e.keyCode===65&&e.which===65&&"
           "e.charCode===0&&e.isTrusted)codes++;if(e.key==='x')e.preventDefault();"
           "if(e.key==='Enter'&&e.keyCode===13&&e.which===13)codes++});"
           "panel.addEventListener('submit',function(e){e.preventDefault();if(++submits===1&&term.value==='a'&&"
           "codes===2&&edits===1){history.pushState({},'', '?q='+term.value);term.blur();"
           "if(document.activeElement===document.body&&blurred===1)out.textContent='One accepted search'}});"
           "window.addEventListener('popstate',function(){focused=0;panel.hidden=true;out.textContent='Returned to catalog'});"
           "document.getElementById('shadow-focus').onclick=function(){document.getElementById('disabled').focus();inner.focus()};"
           "inner.addEventListener('focus',function(){if(document.activeElement===host&&root.activeElement===inner)"
           "out.textContent='Editing shelf'});inner.addEventListener('input',function(){if(inner.value==='b')out.textContent='Shelf updated'});"
           "out.textContent='Component ready';</script>";
}
