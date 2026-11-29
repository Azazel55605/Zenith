static void check_hyperlink_urls(void)
{
    char path[] = "/tmp/nebula-hyperlinks-XXXXXX.html";
    int fd = mkstemps(path, 5);
    assert(fd >= 0);
    FILE *file = fdopen(fd, "w");
    assert(file);
    fputs("<!doctype html><title>Hyperlink URL</title><base id=first href='https://links.test/a/b/'>"
          "<base id=second href='https://next.test/root/'><p id=report>Waiting for links</p>"
          "<script>var report=document.getElementById('report');function check(ok,msg){if(!ok)throw Error(msg)}"
          "try{var a=document.createElement('a'),area=document.createElement('area');"
          "check(a.href===''&&a.protocol===':'&&a.origin==='','missing');"
          "a.href='../x?q=one#top';check(a.getAttribute('href')==='../x?q=one#top','attribute');"
          "check(a.href==='https://links.test/a/x?q=one#top'&&String(a)===a.href,'relative');"
          "check(a.origin==='https://links.test'&&a.protocol==='https:'&&a.pathname==='/a/x'&&"
          "a.search==='?q=one'&&a.hash==='#top'&&a.host==='links.test','parts');"
          "a.port='443';a.hash='bottom';check(a.getAttribute('href')==='https://links.test/a/x?q=one#bottom','write');"
          "a.href='http://[';check(a.href==='http://['&&a.protocol===':'&&a.pathname==='','invalid');"
          "area.href='card';check(area.href==='https://links.test/a/b/card','area');"
          "var first=document.getElementById('first'),second=document.getElementById('second');"
          "var foreign=document.createElementNS('http://www.w3.org/2000/svg','base');"
          "foreign.setAttribute('href','https://foreign.test/');first.parentNode.insertBefore(foreign,first);"
          "check(area.href==='https://links.test/a/b/card','HTML base only');"
          "first.setAttribute('href','https://edited.test/base/');"
          "check(area.href==='https://edited.test/base/card','edited base');"
          "first.parentNode.removeChild(first);check(area.href==='https://next.test/root/card','next base');"
          "second.removeAttribute('href');check(area.href===new URL('card',document.URL).href,'document fallback');"
          "second.setAttribute('href','data:text/plain,ignored');"
          "check(area.href===new URL('card',document.URL).href,'forbidden base scheme');"
          "report.textContent='Hyperlinks resolved';}catch(err){report.textContent='Link failure '+err.message}</script>", file);
    assert(fclose(file) == 0);
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    nsurl *url = NULL;
    assert(netsurf_path_to_nsurl(path, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(path);
    await_document("Hyperlink URL");
    wait_for_script_text("Hyperlinks resolved");
    close_tab(W.active);
    nsoption_set_bool(enable_javascript, false);
    assert(unlink(path) == 0);
    puts("PASS detached anchor and area URLs, IDL reflection, component writes and changes to the first base");
}
