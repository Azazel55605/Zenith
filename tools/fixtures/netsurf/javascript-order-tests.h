/* Real HTML parser, fetch queue, script engine and rendered page. */
static const char *order_response(const char *path, const char **mime)
{
    if (!strcmp(path, "/order/computed-style.html")) {
        *mime = "text/html";
        return computed_style_page();
    }
    if (!strcmp(path, "/order/window-globals.html") || !strcmp(path, "/order/window-globals-next.html")) {
        *mime = "text/html";
        return window_globals_page();
    }
    if (!strcmp(path, "/order/unusable-photo")) {
        *mime = "text/plain";
        return "This response is not an image.";
    }
    if (!strcmp(path, "/order/template.html") || !strcmp(path, "/order/template-active.html")) {
        *mime = "text/html";
        return template_page();
    }
    if (!strcmp(path, "/order/index.html")) {
        *mime = "text/html";
        return "<!doctype html><title>Classic script order</title>"
               "<p id=sequence>Waiting</p><p id=async>Waiting</p><p id=bad>Clean</p>"
               "<script>var seq='',asyncRuns=0;function mark(c){seq+=c;}"
               "document.addEventListener('DOMContentLoaded',function(){"
               "mark(document.readyState==='interactive'?'R':'!');"
               "document.getElementById('sequence').textContent=seq;});mark('I');</script>"
               "<script src='block.js'></script>"
               "<script>mark('P');</script>"
               "<script defer src='first.js'></script>"
               "<script defer src='json-response.js'></script>"
               "<script defer src='second.js'></script>"
               "<script async defer src='async.js'></script>"
               "<script type='module' src='should-not-load.js'></script>"
               "<script type='application/ld+json'>document.getElementById('bad').textContent='Wrong'</script>"
               "<p id=tail>Tail</p>"
               "<script type='  TEXT/JAVASCRIPT '>mark('T');</script>";
    }
    if (!strcmp(path, "/order/dynamic.html")) {
        *mime = "text/html";
        return "<!doctype html><title>Dynamic classic scripts</title><p id=out>Waiting</p>"
               "<script id=bootstrap>"
               "var trace='', root=document.body, out=document.getElementById('out');"
               "function mark(text){trace+=text;out.textContent=trace;}"
               "if(document.currentScript.id==='bootstrap')mark('parent ');"
               "var child=document.createElement('script');child.id='child';"
               "child.text=\"if(document.currentScript.id==='child')mark('child ');\";"
               "root.appendChild(child);root.removeChild(child);root.appendChild(child);"
               "root.appendChild(child.cloneNode(true));"
               "if(document.currentScript.id==='bootstrap')mark('restored ');"
               "var empty=document.createElement('script');root.appendChild(empty);"
               "empty.text=\"mark('late ');\";"
               "var box=document.createElement('div');root.appendChild(box);"
               "box.innerHTML='<scr'+'ipt>mark(123)</scr'+'ipt>';"
               "var a=document.createElement('script');a.id='first';a.async=false;a.src='dynamic-a.js';"
               "var b=document.createElement('script');b.id='second';b.async=false;b.src='dynamic-b.js';"
               "a.onload=function(){mark('load ');};"
               "b.addEventListener('load',function(){"
               "if(document.currentScript===null){mark('done');}});"
               "root.appendChild(a);root.appendChild(b);"
               "var detached=document.createElement('script');detached.src='should-not-load.js';"
               "var failed=document.createElement('script');failed.src='rejected.js';"
               "failed.onerror=function(){document.getElementById('err').textContent='Load error observed';};"
               "root.appendChild(failed);"
               "var blocked=document.createElement('script'), errors=0;"
               "blocked.src='should-not-load.js';blocked.setAttribute('integrity','sha256-not-verified');"
               "root.appendChild(blocked);root.removeChild(blocked);root.appendChild(blocked);"
               "blocked.onerror=function(){document.getElementById('blocked').textContent="
               "'Policy events '+(++errors);};"
               "</script><p id=err>Waiting</p><p id=blocked>Waiting</p>";
    }
    if (!strcmp(path, "/order/selectors.html")) {
        *mime = "text/html";
        return "<!doctype html><title>DOM selector lists</title>"
               "<div class=gb_L><section id=gb class=gb_xd><b class=gb_C id=one></b>"
               "<i data-kind='before two'></i><b class=gb_C id=two></b>"
               "<div class=inner><div><div class=inner><span id=deep></span></div></div></div>"
               "</section></div><b class=gb_C id=outside></b><p id=result>Waiting</p><script>"
               "var scope=document.querySelector('#gb.gb_xd'),one=document.getElementById('one');"
               "function insist(value){if(!value)throw Error('selector check');}"
               "insist(document.querySelector('.gb_L .gb_C')===one);"
               "insist(document.querySelector(':scope')===document.documentElement);"
               "insist(scope.querySelector('.gb_L .gb_C')===one);"
               "insist(scope.querySelector('#gb')===null && !scope.querySelector('#outside'));"
               "insist(scope.querySelector('#gb > .inner #deep').id==='deep');"
               "insist(scope.querySelector('[data-kind~=two] + .gb_C').id==='two');"
               "var list=scope.querySelectorAll('#two,:scope > .gb_C,#one');"
               "insist(list.length===2 && list.item(0)===one && list[1].id==='two');"
               "var seen=[];list.forEach(function(item,i,nodes){insist(nodes===list);this.push(item.id+i);},seen);"
               "insist(seen.join()==='one0,two1' && Array.from(list)[1]===list.item(1));"
               "insist(one.matches(':scope.gb_C') && !one.matches('i'));"
               "insist(one.closest(':scope')===one && one.closest('.gb_L #gb')===scope);"
               "insist(document.querySelector('#deep').closest('.inner').firstElementChild.id==='deep');"
               "scope.removeChild(one);insist(list.length===2 && list.item(0)===one);"
               "insist(one.matches('b#one') && one.closest('#gb')===null);"
               "var invalid=false;try{one.closest('b >');}catch(e){invalid=e.name==='SyntaxError';}"
               "insist(invalid);"
               "insist(scope.querySelectorAll(':scope > .gb_C').length===1);"
               "insist(!document.querySelector('b::before') && !document.querySelector(':visited'));"
               "var bad=['', '.gb_L,','[broken','b {color:red}',':unsupported','@media all','b >','|b'];"
               "for(var j=0;j<bad.length;j++){var caught=false;try{scope.querySelectorAll(bad[j]);}"
               "catch(e){caught=e.name==='SyntaxError';}insist(caught);}"
               "var huge=false;try{scope.querySelector(Array(20000).join('a'));}"
               "catch(e){huge=e.name==='RangeError';}insist(huge);"
               "document.getElementById('result').textContent='Selector query checks passed';</script>";
    }
    if (!strcmp(path, "/order/builtins.html")) {
        *mime = "text/html";
        return "<!doctype html><meta charset=utf-8><title>Web built-ins</title><p id=result>Waiting</p><script>"
               "var step=0;function insist(value){step++;if(!value)throw Error('assertion '+step);}try{"
               "var u=new URL('../news?term=a+b&term=c#top','https://Example.org/a/b/');"
               "insist(u.origin==='https://example.org' && u.pathname==='/a/news' && u.hash==='#top');"
               "var params=u.searchParams;insist(params.getAll('term').join('|')==='a b|c');"
               "params.append('city','São Paulo');params.delete('term','c');"
               "insist(params.has('term','a b') && !params.has('term','c') && params.size===2);"
               "insist(u.search==='?term=a+b&city=S%C3%A3o+Paulo');"
               "u.search='?z=1&a=2&a=3';params.sort();insist(params===u.searchParams && u.search==='?a=2&a=3&z=1');"
               "insist(!URL.canParse('https://[') && URL.parse('https://[')===null);"
               "var a={},m=new Map([[a,2],['next',3]]);insist(m.get(a)===2 && Array.from(m.values()).join()==='2,3');"
               "var values=Array.from(new Set([2,3,2]));insist(values.length===2 && values.includes(3));"
               "insist(Object.fromEntries(new URLSearchParams('city=York')).city==='York');"
               "document.getElementById('result').textContent='Web built-ins passed';"
               "}catch(e){document.getElementById('result').textContent='Step '+step+': '+e;}</script>";
    }
    *mime = "application/javascript";
    if (!strcmp(path, "/order/dynamic-a.js")) return "if(document.currentScript.id==='first')mark('A ');";
    if (!strcmp(path, "/order/dynamic-b.js")) return "if(document.currentScript.id==='second')mark('B ');";
    if (!strcmp(path, "/order/rejected.js")) { *mime = "application/json"; return "{}"; }
    if (!strcmp(path, "/order/block.js"))
        return "mark(document.readyState==='loading' && !document.getElementById('tail')?'B':'!');";
    if (!strcmp(path, "/order/first.js"))
        return "mark(document.readyState==='interactive' && document.getElementById('tail')?'1':'!');";
    if (!strcmp(path, "/order/second.js")) return "mark('2');";
    if (!strcmp(path, "/order/async.js"))
        return "document.getElementById('async').textContent='Async runs '+(++asyncRuns);";
    if (!strcmp(path, "/order/json-response.js")) {
        *mime = "application/json";
        return "document.getElementById('bad').textContent='Wrong';";
    }
    if (!strcmp(path, "/order/should-not-load.js")) abort();
    return NULL;
}

static void wait_for_script_text(const char *text)
{
    long deadline = zui_motion_clock() + 5000;
    open_find(&window);
    snprintf(window.find_text, sizeof(window.find_text), "%s", text);
    window.find.length = strlen(window.find_text);
    do {
        run_alarms();
        find(&window, false);
        if (!window.find_missing) break;
        usleep(1000);
    } while (zui_motion_clock() < deadline);
    if (window.find_missing) {
        fprintf(stderr, "Expected painted script text: %s\n", text);
        dom_document *dom = html_get_document(browser_window_get_content(window.browser));
        dom_string *id = NULL, *value = NULL;
        dom_element *result = NULL;
        if (dom && dom_string_create((const uint8_t *)"result", 6, &id) == DOM_NO_ERR &&
            dom_document_get_element_by_id(dom, id, &result) == DOM_NO_ERR && result &&
            dom_node_get_text_content(result, &value) == DOM_NO_ERR && value)
            fprintf(stderr, "Fixture result: %.*s\n", (int)dom_string_byte_length(value), dom_string_data(value));
        dom_string_unref(value);
        dom_node_unref(result);
        dom_string_unref(id);
    }
    assert(!window.find_missing);
    close_find(&window);
}

static void check_script_order(void)
{
    const char *address = "https://scripts.test/order/index.html";
    nsurl *url = NULL;
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    assert(nsurl_create(address, &url) == NSERROR_OK);
    assert(allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(address);
    await_document("Classic script order");
    script_expect_text("IBPT12R", true);
    /* Async download and its queued repaint may finish after the first frame. */
    wait_for_script_text("Async runs 1");
    script_expect_text("Clean", true);
    script_expect_text("Wrong", false);
    enter_address("https://scripts.test/order/dynamic.html");
    await_document("Dynamic classic scripts");
    wait_for_script_text("parent child restored late A load B done");
    wait_for_script_text("Load error observed");
    wait_for_script_text("Policy events 1");
    puts("PASS dynamic classic scripts, nested currentScript, ordered external scripts, load/error events and one-time execution");
    enter_address("https://scripts.test/order/selectors.html");
    await_document("DOM selector lists");
    wait_for_script_text("Selector query checks passed");
    puts("PASS DOM selector queries, matches and closest including detached nodes, :scope and syntax errors");
    enter_address("https://scripts.test/order/builtins.html");
    await_document("Web built-ins");
    wait_for_script_text("Web built-ins passed");
    puts("PASS URL resolution, live search parameters, UTF-8 form encoding, ordered Map and Set");
    close_tab(W.active);
    run_alarms();
    puts("PASS classic parser-blocking script, ordered deferred scripts before DOMContentLoaded, async once, MIME and module filtering");
}
