/* Script-goal parsing and lexical function semantics in the actual page realm. */
static void check_arrow_scripts(void)
{
    char filename[] = "/tmp/nebula-arrows-XXXXXX.html";
    int fd = mkstemps(filename, 5);
    FILE *file = fd < 0 ? NULL : fdopen(fd, "w");
    assert(file);
    fputs("<!doctype html><meta charset=utf-8><title>Arrow grammar</title>"
          "<p id=state>Loading</p>"
          "<script>function capture(first){'use strict';return (second,)=>"
          "()=>[this,arguments[0],first,second]}var result=capture.call(null,7)(9).call({});"
          "var f=(x)=>({n:x+1}), rejected=false;try{new f(3)}catch(e){rejected=e instanceof TypeError}"
          "if(result[0]!==null||result.slice(1).join()!=='7,7,9'||!rejected||'prototype' in f||"
          "f(3).n!==4||[1,2].map(x=>x*2).join()!=='2,4'||(x=>/ab/.test(x))('ab')!==true)"
          "throw Error('lexical closure');"
          "var text='=>';/* => */ if(text!=='=>')throw Error('token');"
          "window.readyPromise=new Promise(resolve=>window.notifyReady=resolve);"
          "window.addEventListener('DOMContentLoaded',()=>{window.notifyReady();delete window.notifyReady});"
          "readyPromise.then(()=>document.getElementById('state').textContent='Arrow closures ready');"
          "</script><script>var bad=(x,x)=>1;</script><script>var split=x\n=>x;</script></html>", file);
    assert(!fclose(file));
    bool scripting=nsoption_bool(enable_javascript);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    nsurl *url=NULL;
    assert(netsurf_path_to_nsurl(filename,&url) == NSERROR_OK);
    nsoption_set_bool(enable_javascript,true);
    assert(allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(filename);
    await_document("Arrow grammar");
    wait_for_script_text("Arrow closures ready");
    struct html_script_errors errors=html_get_script_errors(browser_window_get_content(window.browser));
    assert(errors.compile==2 && errors.runtime==0);
    close_tab(W.active);
    run_alarms();
    nsoption_set_bool(enable_javascript,scripting);
    assert(!unlink(filename));
    puts("PASS arrow lexical this/arguments, native nonconstructible closures and DOMContentLoaded promise");
}
