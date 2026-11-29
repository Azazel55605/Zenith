/* The socket fixture serves bytes. The HTTP parser, TLS gate, document
 * permissions, interpreter, promises and repaint loop are all production. */
static const char *fetch_fixture(const char *path, const char **mime,
                                 const char **headers, int *status)
{
    if (!strcmp(path, "/api-fixture/page"))
        return "<!doctype html><meta charset=utf-8><title>Fetch fixture</title><p id=result>Waiting</p><button id=leave>Go</button>"
               "<script>var s=document.getElementById('result'),step='start';"
               "document.getElementById('leave').onclick=function(){fetch('/api-fixture/retired');};"
               "function check(ok){if(!ok)throw Error(step)}"
               "function denied(p){return p.then(function(){throw Error('allowed '+step)},function(e){check(e instanceof TypeError)})}"
               "fetch('/api-fixture/hop',{headers:{Accept:'application/json'}}).then(function(r){"
               "step='headers';check(r instanceof Response && r.ok && r.status===200 && r.statusText==='Fixture Response' && "
               "r.redirected && r.url==='https://scripts.test/api-fixture/data' && !r.bodyUsed && "
               "r.headers.get('CONTENT-TYPE')==='application/json' && r.headers.get('x-test')==='one, two' && !r.headers.has('set-cookie') && !r.headers.has('x-intermediate'));"
               "check(Object.fromEntries(r.headers)['x-test']==='one, two' && r.headers.getSetCookie().length===0);"
               "step='document cookies';check(navigator.cookieEnabled && document.cookie.indexOf('hidden=')<0);"
               "document.cookie='hidden=no';document.cookie='hidden=x; Max-Age=0';"
               "document.cookie='invented=x; HttpOnly';document.cookie='visible=yes; Secure';"
               "document.cookie='elsewhere=yes; Path=/different';check(document.cookie==='visible=yes');"
               "document.cookie='visible=; Max-Age=0';check(document.cookie==='');"
               "var h=new Headers(new Map([['b','2'],['a','1']])),it=h.entries();check(it.next().value.join('=')==='a=1');"
               "h.append('c','3');check(Array.from(it).map(function(p){return p[0]}).join('')==='bc');"
               "h.append('set-cookie','a=1');h.append('Set-Cookie','b=2');check(new Headers(h).getSetCookie().join('|')==='a=1|b=2');"
               "var copy=r.clone(),json=r.json();check(r.bodyUsed && !copy.bodyUsed);"
               "return Promise.all([json,copy.arrayBuffer(),denied(r.text())]);"
               "}).then(function(a){step='unicode';check(a[0].word==='S🌙é' && new Uint8Array(a[1])[0]===239);"
               "return fetch('/api-fixture/post',{method:'POST',body:new URLSearchParams([['p','two words']]),"
               "headers:[['Accept','application/json']]});"
               "}).then(function(r){step='post';return r.json();}).then(function(v){check(v.accepted);"
               "step='Request';var req=new Request('json307',{method:'POST',headers:{'Content-Type':'application/json'},"
               "body:JSON.stringify({q:'S🌙é'})}),copy=req.clone();"
               "check(req.url==='https://scripts.test/api-fixture/json307' && req.method==='POST' && !req.bodyUsed);"
               "copy.headers.set('X-Clone','1');check(!req.headers.has('x-clone'));"
               "Object.defineProperty(req,'url',{value:'https://other.test/api-fixture/forbidden'});"
               "return copy.json().then(function(obj){check(obj.q==='S🌙é' && copy.bodyUsed && !req.bodyUsed);"
               "var sent=fetch(req);check(req.bodyUsed);return Promise.all([sent,denied(fetch(req))]);}).then(function(g){return g[0]});"
               "}).then(function(r){check(r.redirected);return r.json()}).then(function(v){check(v.accepted);"
               "return fetch('/api-fixture/text',{method:'POST',body:'hello'});"
               "}).then(function(r){return r.json()}).then(function(v){check(v.accepted);"
               "var wire=new Uint8Array([99,31,139,0,255,88]).subarray(1,5);"
               "return fetch('/api-fixture/binary',{method:'POST',body:wire,headers:{'Content-Type':'application/octet-stream',"
               "'X-Client-Version':'5','Content-Encoding':'gzip'}});"
               "}).then(function(r){return r.json()}).then(function(v){check(v.accepted);"
               "return fetch('/api-fixture/omit',{credentials:'omit'});"
               "}).then(function(){return Promise.all([denied(fetch('/api-fixture/forbidden',{headers:{Host:'unauthorized'}})),"
               "denied(fetch('/api-fixture/forbidden',{headers:{Cookie:'no'}})),"
               "denied(fetch('https://other.test/api-fixture/forbidden',{headers:{'X-Client-Version':'5'}}))]);"
               "}).then(function(){return fetch('/api-fixture/missing');}).then(function(r){step='404';check(!r.ok && r.status===404);return r.text();"
               "}).then(function(v){check(v==='missing');step='refusal';"
               "return Promise.all([denied(fetch('https://other.test/api-fixture/forbidden')),denied(fetch('/api-fixture/foreign')),"
               "denied(fetch('file:///tmp/data')),denied(fetch('/api-fixture/hop',{redirect:'error'}))]);"
               "}).then(function(){step='malformed UTF8';return fetch('/api-fixture/utf8');}).then(function(r){return r.text();"
               "}).then(function(v){check(v==='a\\ufffdb\\ufffd');step='abort';var c=new AbortController();"
               "var f=fetch('/api-fixture/aborted',{signal:c.signal});c.abort('stop');"
               "return Promise.all([f,fetch('/api-fixture/aborted',{signal:c.signal})].map(function(p){"
               "return p.then(function(){throw Error('not aborted')},function(e){check(e==='stop')});}));"
               "}).then(function(){step='limits';return denied(fetch('/api-fixture/over-body'));"
               "}).then(function(){step='POST limit';return denied(fetch('/api-fixture/forbidden',{method:'POST',"
               "headers:{'content-type':'application/x-www-form-urlencoded'},body:Array(65539).join('a')}));"
               "}).then(function(){step='parallel';var group=[];for(var i=0;i<12;i++)group.push(fetch('/api-fixture/small'));"
               "return Promise.all(group);}).then(function(group){check(group.length===12 && group[11].status===204);"
               "step='constructed';var r=new Response('🌙',{status:201,headers:{Example:'yes'}});"
               "check(r.status===201 && r.type==='default' && r.headers.get('example')==='yes');"
               "return r.text();}).then(function(t){check(t==='🌙');s.textContent='Fetch checks complete';},function(e){s.textContent='Failed '+step+' '+e;});</script>";
    if (!strcmp(path, "/api-fixture/data")) {
        *headers = "X-Test: one\r\nX-Test: two\r\nSet-Cookie: hidden=yes; HttpOnly\r\n";
        *mime = "application/json";
        return "\xef\xbb\xbf{\"word\":\"S🌙é\"}";
    }
    if (!strcmp(path, "/api-fixture/json307")) {
        *status = 307;
        *headers = "Location: /api-fixture/json\r\n";
        return "";
    }
    if (!strcmp(path, "/api-fixture/post") || !strcmp(path, "/api-fixture/json") || !strcmp(path, "/api-fixture/text") ||
        !strcmp(path, "/api-fixture/binary") || !strcmp(path, "/api-fixture/omit")) {
        *mime = "application/json";
        return "{\"accepted\":true}";
    }
    if (!strcmp(path, "/api-fixture/hop") || !strcmp(path, "/api-fixture/foreign")) {
        *status = 302;
        *headers = !strcmp(path,"/api-fixture/hop") ? "Location: /api-fixture/data#ignored\r\nX-Intermediate: redirect-only\r\n"
            : "Location: https://other.test/api-fixture/forbidden\r\n";
        return "";
    }
    if (!strcmp(path, "/api-fixture/missing")) { *status = 404; return "missing"; }
    if (!strcmp(path, "/api-fixture/over-body")) return "";
    if (!strcmp(path, "/api-fixture/small")) { *status = 204; return ""; }
    if (!strcmp(path, "/api-fixture/utf8")) return "a\xe2\x82" "b\xf0\x90";
    if (!strcmp(path, "/api-fixture/forbidden")) return "No cross-origin permission";
    /* An aborted transfer should never reach the socket. */
    abort();
}

static void check_page_fetch(void)
{
    const char *address = "https://scripts.test/api-fixture/page";
    nsurl *url = NULL;
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    assert(nsurl_create(address, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(address);
    await_document("Fetch fixture");
    wait_for_script_text("Fetch checks complete");
    script_click("leave");
    close_tab(W.active);
    usleep(20000);
    run_alarms();
    puts("PASS Fetch Request cloning and single-use bodies, credentials and author headers, form/JSON/binary POST and redirect policy");
}
