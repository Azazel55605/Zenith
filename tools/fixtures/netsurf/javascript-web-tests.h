/* Responses go through the production GET parser and the real HTML engine. */
#include "trusted-types-page.h"
#include "message-channel-page.h"
#include "media-query-page.h"

static void wait_for_script_text(const char *text);
static const char *fetch_fixture(const char *, const char **, const char **, int *);
static const char *web_page_fixture(const char *path, const char **mime,
                                    const char **headers, int *status)
{
    if (!strcmp(path, "/media-queries")) return media_query_page();
    if (!strcmp(path, "/messages")) return message_channel_page();
    if (!strcmp(path, "/trusted-types")) return trusted_types_page(headers);
    if (!strncmp(path, "/api-fixture/", 13)) return fetch_fixture(path, mime, headers, status);
    static const char ordinary[] =
        "<!doctype html><title>Web script fixture</title><p id=s>Waiting for scripts</p>"
        "<script>var panel=document.getElementById('s');var chain='inline';</script>"
        "<script src='https://assets.test/cdn.js'></script>"
        "<script>panel.textContent=chain+' finished';</script>";
    static const char nonce_policy[] =
        "Content-Security-Policy: object-src 'none';base-uri 'self';"
        "script-src 'nonce-AbC+/123' 'strict-dynamic' 'report-sample' 'unsafe-eval' 'unsafe-inline' https: http:;"
        "report-uri /reports\r\n";
    if (!strcmp(path, "/cors-chain")) {
        return "<!doctype html><title>Web script fixture</title><p id=s>Waiting for scripts</p><p id=result>Waiting</p>"
               "<script>var result='';function mark(x){result+=x;document.getElementById('s').textContent=result;}</script>"
               "<script crossorigin src='/direct.js'></script><script crossorigin src='/same-hop'></script>"
               "<script crossorigin src='/other-hop'></script><script defer crossorigin src='/return-hop'></script>"
               "<script>var d=document.createElement('script');d.setAttribute('crossorigin','anonymous');"
               "d.src='/dynamic-hop';d.onerror=function(){document.getElementById('result').textContent='Redirect refused';};"
               "document.body.appendChild(d);d.removeAttribute('crossorigin');</script>"
               "<script src='/plain-hop'></script>";
    }
    static const struct { const char *from, *to; } hops[] = {
        {"/same-hop", "/same.js"}, {"/other-hop", "https://assets.test/stop.js"},
        {"/return-hop", "https://assets.test/back-hop"}, {"/back-hop", "https://scripts.test/stop.js"},
        {"/dynamic-hop", "https://other.test/stop.js"}, {"/plain-hop", "https://assets.test/plain.js"},
    };
    for (size_t i = 0; i < sizeof(hops)/sizeof(hops[0]); i++) {
        if (strcmp(path, hops[i].from)) continue;
        static char location[128];
        snprintf(location, sizeof(location), "Location: %s\r\n", hops[i].to);
        *headers = location;
        *status = 302;
        return "";
    }
    if (!strcmp(path, "/direct.js") || !strcmp(path, "/same.js") ||
        !strcmp(path, "/stop.js") || !strcmp(path, "/plain.js")) {
        *mime = "application/javascript";
        if (!strcmp(path, "/direct.js")) return "mark('direct ');";
        if (!strcmp(path, "/same.js")) return "mark('same ');";
        if (!strcmp(path, "/plain.js")) return "mark('plain');";
        return "mark('unexpected-crossorigin');";
    }
    if (!strcmp(path, "/nonce-redirect")) {
        *status = 302;
        *headers = "Location: https://scripts.test/nonce\r\nContent-Security-Policy: script-src 'none'\r\n";
        return "";
    }
    if (!strcmp(path, "/nonce")) {
        *headers = nonce_policy;
        return "<!doctype html><title>Web script fixture</title>"
               "<style>a,button{display:block;width:180px;height:30px}</style>"
               "<base href='https://other.test/forbidden/'>"
               "<p id=s>Waiting for scripts</p><p id=denied>Waiting</p><button id=b onclick=\"mark('bad-event')\">Button</button>"
               "<a id=jslink href=\"javascript:mark('bad-url')\">JavaScript link</a>"
               "<button type=button id=attr onclick=\"mark('bad-click')\">Inline event</button>"
               "<object data='/forbidden/object'>fallback</object><embed src='/forbidden/embed'>"
               "<script id=boot nonce='AbC+/123'>var chain='';"
               "function mark(v){chain+=v;document.getElementById('s').textContent=chain;}"
               "var boot=document.getElementById('boot');"
               "if(boot.nonce==='AbC+/123' && boot.getAttribute('nonce')==='')mark('private ');"
               "var b=document.getElementById('b');if(b.onclick==null)mark('event ');"
               "b.onclick=function(){mark('listener ');};b.onclick();"
               "var child=document.createElement('script');child.nonce=boot.nonce;"
               "child.text=\"mark('child ')\";document.body.appendChild(child);"
               "var denied=document.createElement('script');denied.src='/forbidden/dynamic.js';"
               "document.body.appendChild(denied);denied.addEventListener('error',function(){"
               "document.getElementById('denied').textContent='Nonce refusal delivered';});</script>"
               "<script>mark('bad-missing ')</script>"
               "<script nonce='abc+/123'>mark('bad-case ')</script>"
               "<script nonce='AbC+/123' a=1 a=1>mark('bad-duplicate ')</script>"
               "<script nonce='AbC+/123' title='&lt;ScRiPt'>mark('bad-attribute ')</script>"
               "<script src='/forbidden/plain.js'></script>"
               "<script nonce='no' src='/forbidden/wrong.js'></script>"
               "<script nonce='AbC+/123' src='nonce-classic.js'></script>";
    }
    if (!strcmp(path, "/nonce-classic.js")) {
        *mime = "application/javascript";
        return "mark('external');";
    }
    if (!strncmp(path, "/forbidden/", 11)) abort();
    static const struct { const char *path, *headers; } blocked[] = {
        {"/nonce-empty", "Content-Security-Policy:\r\n"},
        {"/nonce-no-eval", "Content-Security-Policy: script-src 'nonce-AbC+/123'\r\n"},
        {"/nonce-extra", "Content-Security-Policy: script-src 'nonce-AbC+/123' 'unsafe-eval';connect-src 'self'\r\n"},
        {"/nonce-two-fields", "Content-Security-Policy: script-src 'nonce-AbC+/123' 'unsafe-eval'\r\n"
                              "Content-Security-Policy: script-src 'none'\r\n"},
        {"/nonce-two-policies", "Content-Security-Policy: script-src 'nonce-AbC+/123' 'unsafe-eval',script-src 'none'\r\n"},
        {"/nonce-two-directives", "Content-Security-Policy: script-src 'nonce-AbC+/123' 'unsafe-eval';script-src 'none'\r\n"},
        {"/nonce-trusted", "Content-Security-Policy: script-src 'nonce-AbC+/123' 'unsafe-eval'\r\n"
                            "Content-Security-Policy: require-trusted-types-for 'script'\r\n"},
    };
    for (size_t i = 0; i < sizeof(blocked)/sizeof(blocked[0]); i++) {
        if (strcmp(path, blocked[i].path)) continue;
        *headers = blocked[i].headers;
        return "<!doctype html><title>Web script fixture</title><p id=s>Waiting for scripts</p>"
               "<script nonce='AbC+/123'>document.getElementById('s').textContent='unexpected';</script>";
    }
    if (!strcmp(path, "/cdn.js")) {
        *mime = "text/javascript";
        return "chain+=' external';";
    }
    if (!strcmp(path, "/redirect")) {
        *status = 302;
        *headers = "Location: https://other.test/start\r\n";
        return "";
    }
    if (!strcmp(path, "/policy"))
        *headers = "Content-Security-Policy: default-src 'self'\r\n";
    else if (!strcmp(path, "/report-only"))
        *headers = "Content-Security-Policy-Report-Only: script-src 'none'\r\n";
    else if (!strcmp(path, "/meta"))
        return "<!doctype html><title>Web script fixture</title>"
               "<meta http-equiv=Content-Security-Policy content=\"script-src 'none'\">"
               "<p id=s>Waiting for scripts</p><script>document.getElementById('s').textContent='ran';</script>";
    else if (!strcmp(path, "/resources"))
        return "<!doctype html><title>Web script fixture</title><p id=s>Waiting for scripts</p>"
               "<script>var chain='web';</script>"
               "<script src='http://assets.test/cdn.js'></script>"
               "<script integrity='sha256-unverified' src='https://assets.test/integrity.js'></script>"
               "<script crossorigin src='https://assets.test/cors.js'></script>"
               "<script src='file:///missing-local-script.js'></script>"
               "<script src='https://fixture.invalid/untrusted.js'></script>"
               "<script>try{location.assign('file:///usr/share/zenith/netsurf/guide.html');}"
               "catch(e){if(e.name==='TypeError')chain+=' restricted';}document.getElementById('s').textContent=chain+' finished';</script>";
    else if (!strcmp(path, "/integrity.js") || !strcmp(path, "/cors.js"))
        abort(); /* Both attributes require checks the transport cannot yet perform. */
    else if (strcmp(path, "/start") && strcmp(path, "/next")) {
        *status = 404;
        return "";
    }
    return ordinary;
}

static void expect_scope(const char *address, bool allowed)
{
    nsurl *url = NULL;
    assert(nsurl_create(address, &url) == NSERROR_OK);
    assert(tab_allows_scripts(&window, url) == allowed);
    nsurl_unref(url);
}

static void visit_script_page(const char *url, const char *text)
{
    enter_address(url);
    await_document("Web script fixture");
    script_expect_text(text, true);
}

static void check_web_javascript(void)
{
    nsoption_set_bool(enable_javascript, true);
    unsigned scripts_before = web_script_requests;
    visit_script_page("https://scripts.test/start", "Waiting for scripts");
    assert(web_script_requests == scripts_before);
    ui_action(&window, MENU_SCRIPTS);
    await_document("Web script fixture");
    script_expect_text("inline external finished", true);
    assert(web_script_requests > scripts_before);
    visit_script_page("https://scripts.test/trusted-types", "Trusted Types checks complete");
    assert(html_get_script_policy(browser_window_get_content(window.browser)) == HTML_SCRIPT_POLICY_NONCE);
    puts("PASS Trusted Types private brands, policy list, typed HTML/script/URL, default conversion and compiler checks");
    enter_address("https://scripts.test/messages");
    await_document("Web script fixture");
    wait_for_script_text("Queued FIFO cloned messages");
    bool previous_sidebar = W.sidebar_hidden;
    if (previous_sidebar) toggle_sidebar();
    visit_script_page("https://scripts.test/media-queries", "Media queries ready");
    toggle_sidebar();
    wait_for_script_text("Wide now 1");
    toggle_sidebar();
    wait_for_script_text("Narrow again 2");
    if (previous_sidebar) toggle_sidebar();
    puts("PASS live matchMedia queries and change events across sidebar resize");
    puts("PASS queued cross-port delivery, start, close and structured clone");
    expect_scope("https://scripts.test:0443/another?query#fragment", true);
    expect_scope("https://scripts.test:8443/start", false);
    expect_scope("http://scripts.test/start", false);
    expect_scope("https://other.test/start", false);
    expect_scope("https://user@scripts.test/start", false);
    expect_scope("nebula:start", false);
    visit_script_page("https://scripts.test/next", "inline external finished");
    visit_script_page("https://scripts.test/cors-chain", "direct same plain");
    script_expect_text("Redirect refused", true);
    script_expect_text("unexpected-crossorigin", false);
    puts("PASS crossorigin follows same-origin hops and rejects origin changes on parser, deferred and dynamic scripts");
    visit_script_page("https://scripts.test/nonce-redirect", "private event listener child external");
    assert(html_get_script_policy(browser_window_get_content(window.browser)) == HTML_SCRIPT_POLICY_NONCE);
    script_expect_text("Nonce refusal delivered", true);
    script_click("jslink");
    script_click("attr");
    run_alarms();
    script_expect_text("bad-url", false);
    script_expect_text("bad-click", false);
    assert(new_tab("https://scripts.test/nonce", true, NULL));
    await_document("Web script fixture");
    script_expect_text("Waiting for scripts", true);
    close_tab(W.active);
    const char *blocked[] = { "empty", "no-eval", "extra", "two-fields", "two-policies", "two-directives" };
    for (size_t i = 0; i < sizeof(blocked)/sizeof(blocked[0]); i++) {
        char url[128];
        snprintf(url, sizeof(url), "https://scripts.test/nonce-%s", blocked[i]);
        visit_script_page(url, "Waiting for scripts");
        assert(html_get_script_policy(browser_window_get_content(window.browser)) ==
               HTML_SCRIPT_POLICY_UNSUPPORTED);
    }
    puts("PASS final-response nonce policy, explicit origin consent, protected nonce values, restricted markup and policy intersections");
    visit_script_page("https://scripts.test/policy", "Waiting for scripts");
    assert(html_page_restricts_scripts(browser_window_get_content(window.browser)));
    visit_script_page("https://scripts.test/meta", "Waiting for scripts");
    assert(html_page_restricts_scripts(browser_window_get_content(window.browser)));
    visit_script_page("https://scripts.test/report-only", "inline external finished");
    unsigned before_insecure = insecure_script_requests, refused = connections;
    visit_script_page("https://scripts.test/resources", "web restricted finished");
    assert(connections > refused && insecure_script_requests == before_insecure);
    visit_script_page("https://scripts.test/redirect", "Waiting for scripts");
    assert(strstr(nsurl_access(hlcache_handle_get_url(browser_window_get_content(window.browser))), "other.test"));
    visit_script_page("https://scripts.test/start", "inline external finished");
    assert(new_tab("https://scripts.test/start", true, NULL));
    await_document("Web script fixture");
    script_expect_text("Waiting for scripts", true);
    close_tab(W.active);
    script_expect_text("inline external finished", true);
    ui_action(&window, MENU_SCRIPTS);
    await_document("Web script fixture");
    script_expect_text("Waiting for scripts", true);
    visit_script_page("http://scripts.test/start", "Waiting for scripts");
    ui_action(&window, MENU_SCRIPTS);
    await_document("Web script fixture");
    script_expect_text("inline external finished", true);
    expect_scope("http://scripts.test:0080/other", true);
    expect_scope("https://scripts.test/", false);
    puts("PASS HTTP and HTTPS origin opt-in, ordered classic scripts, policy, mixed content, TLS rejection, redirect and tab isolation");
}
