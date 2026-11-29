/* Exercise the real HTTP headers and renderer API with three distinct origins. */
static const char *cors_fixture(const char *path, const char *wire, const char **headers, int *status)
{
    if (!strcmp(path, "/cors-fixture/page"))
        return "<!doctype html><title>CORS fixture</title><p id=result>Waiting</p><script>"
            "var api='https://assets.test/cors-fixture/',p=document.getElementById('result');"
            "function ck(ok){if(!ok)throw Error('bad CORS response')}"
            "function denied(f){return f.then(function(){throw Error('exposed')},function(e){ck(e instanceof TypeError)})}"
            "fetch(api+'allow',{headers:{Accept:'application/json'},credentials:'omit'}).then(function(r){"
            "ck(r.ok&&r.type==='cors'&&r.clone().type==='cors'&&r.headers.get('x-label')==='safe'&&"
            "r.headers.has('content-length')&&!r.headers.has('x-private')&&!r.headers.has('set-cookie')&&"
            "!r.headers.has('access-control-allow-origin'));return r.text()}).then(function(s){ck(s==='Allowed');"
            "return fetch('/cors-fixture/first-hop')}).then(function(r){ck(r.redirected&&r.type==='cors'&&"
            "r.url==='https://other.test/cors-fixture/final'&&r.headers.get('x-visible')==='yes'&&"
            "!r.headers.has('set-cookie'));return r.text()}).then(function(s){ck(s==='Final');return Promise.all(["
            "denied(fetch(api+'wrong')),denied(fetch(api+'duplicate')),denied(fetch(api+'bad-hop')),"
            "denied(fetch(api+'never',{mode:'same-origin'})),denied(fetch(api+'never',{credentials:'include'})),"
            "denied(fetch(api+'never',{headers:{Accept:'unsafe(value)'}})),denied(fetch(api+'never',{headers:{'x-custom':'1'}})),"
            "denied(fetch('http://assets.test/cors-fixture/never'))])}).then(function(){p.textContent='CORS checks complete'},"
            "function(e){p.textContent=String(e)})</script>";
    if (!strcmp(path, "/cors-fixture/first-hop")) {
        assert(strstr(wire,"\r\nHost: scripts.test:443\r\n") && !strstr(wire,"\r\nOrigin:"));
        *headers = "Location: https://assets.test/cors-fixture/second-hop\r\n";
        *status = 302;
        return "";
    }
    assert(!strstr(wire,"\r\nCookie:"));
    if (!strcmp(path,"/cors-fixture/final")) {
        assert(strstr(wire,"\r\nHost: other.test:443\r\n") && strstr(wire,"\r\nOrigin: null\r\n"));
        *headers = "Access-Control-Allow-Origin: null\r\nAccess-Control-Expose-Headers: *\r\n"
                   "Set-Cookie: private=true\r\nX-Visible: yes\r\n";
        return "Final";
    }
    assert(strstr(wire,"\r\nHost: assets.test:443\r\n") && strstr(wire,"\r\nOrigin: https://scripts.test\r\n"));
    if (!strcmp(path, "/cors-fixture/allow")) {
        assert(strstr(wire,"\r\nAccept: application/json\r\n"));
        *headers = "Access-Control-Allow-Origin: https://scripts.test\r\nAccess-Control-Expose-Headers: X-Label\r\n"
                   "X-Label: safe\r\nX-Private: not exposed\r\nSet-Cookie: secret=yes\r\n";
        return "Allowed";
    }
    if (!strcmp(path,"/cors-fixture/second-hop")) {
        *headers = "Access-Control-Allow-Origin: *\r\nLocation: https://other.test/cors-fixture/final\r\n";
        *status = 302;
        return "";
    }
    if (!strcmp(path,"/cors-fixture/bad-hop")) {
        *headers = "Location: https://other.test/cors-fixture/never\r\n";
        *status = 302;
        return "";
    }
    if (!strcmp(path,"/cors-fixture/duplicate")) {
        *headers = "Access-Control-Allow-Origin: https://scripts.test\r\nAccess-Control-Allow-Origin: *\r\n";
        return "Denied";
    }
    if (!strcmp(path,"/cors-fixture/wrong")) {
        *headers = "Access-Control-Allow-Origin: https://scripts.test:8080\r\n";
        return "Denied";
    }
    abort();
}

static void check_page_cors(void)
{
    const char *address = "https://scripts.test/cors-fixture/page";
    nsurl *url = NULL;
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    assert(nsurl_create(address, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(address);
    await_document("CORS fixture");
    wait_for_script_text("CORS checks complete");
    close_tab(W.active);
    puts("PASS credentialless CORS GETs, origin/redirect checks, exposed headers and refusals");
}
