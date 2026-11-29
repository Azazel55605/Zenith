/* Exercise script writes issued during parse, ordinary browser travel and
 * script-directed travel on the same live document. */
static const char *history_page(void)
{
    return "<!doctype html><title>Session history</title><a href='child' id=a>Link</a><p id=out>Start</p><script>"
           "var out=document.getElementById('out'),initial,count=0,handled=0;"
           "function check(v,m){if(!v)throw Error(m)}"
           "try{initial=history.length;var input={n:3,bytes:new Uint8Array([17])};input.self=input;history.pushState(input,'','nested/one#x');"
           "input.bytes[0]=4;check(history.state===history.state&&history.state.self===history.state&&history.state.bytes[0]===17,'state clone');"
           "check(location.hash==='#x'&&location.href===document.URL&&location.pathname==='/history/nested/one'&&"
           "document.getElementById('a').href==='https://scripts.test/history/nested/child','URLs '+location.href+' '+document.URL+' '+location.pathname+' '+document.getElementById('a').href);"
           "history.replaceState({n:4},'','two');"
           "check(history.length===initial+1&&location.href==='https://scripts.test/history/nested/two','replace');"
           "try{history.pushState(2,'','https://other.test/');throw Error('origin accepted')}catch(e){check(e.name==='SecurityError','origin '+e)}"
           "try{history.replaceState(function(){},'');throw Error('function accepted')}catch(e){check(e.name==='DataCloneError','clone error '+e)}"
           "history.pushState({n:5},'','three');"
           "window.onpopstate=function(){handled++};window.addEventListener('popstate',function(e){try{count++;check(handled===count&&e.isTrusted&&e.target===window&&e instanceof PopStateEvent,'event');"
           "check(e.state===history.state,'event state');if(e.state.n===4){out.textContent='Went back';history.forward()}"
           "else if(e.state.n===5&&count===2)out.textContent='Went forward';else throw Error('entry');"
           "}catch(e){out.textContent='Failed '+e}});"
           "out.textContent='History ready';}catch(e){out.textContent='Failed '+e}</script>";
}
static void check_session_history(void)
{
    const char *address = "https://scripts.test/history/main";
    nsurl *url = NULL;
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    assert(nsurl_create(address, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(address);
    await_document("Session history");
    wait_for_script_text("History ready");
    assert(!strcmp(window.current, "https://scripts.test/history/nested/three"));
    struct hlcache_handle *page = browser_window_get_content(window.browser);
    assert(browser_window_history_back(window.browser, false) == NSERROR_OK);
    wait_for_script_text("Went forward");
    assert(!strcmp(window.current, "https://scripts.test/history/nested/three") && browser_window_get_content(window.browser) == page);
    enter_address("https://scripts.test/history/away");
    await_document("Separate page");
    assert(browser_window_history_back(window.browser, false) == NSERROR_OK);
    await_document("Restored entry");
    wait_for_script_text("State restored");
    close_tab(W.active);
    run_alarms();
    puts("PASS session history, structured state, same-origin URLs, Back/Forward and popstate");
}
