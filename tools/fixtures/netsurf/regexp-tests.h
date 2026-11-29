/* Exercise the engine through the same top-level page and DOM as the renderer. */
static void check_unicode_regexp(void)
{
    char path[] = "/tmp/nebula-unicode-regexp-XXXXXX.html";
    int fd = mkstemps(path, 5);
    assert(fd >= 0);
    FILE *file = fdopen(fd, "w");
    assert(file);
    fputs("<!DOCTYPE html><title>Unicode regular expressions</title><p id=external>&#x1f319;Z</p><p id=result>Loading</p><script>"
          "try{document.getElementById('result').textContent="
          "(function(){\n"
          "function check(ok,msg){if(!ok)throw Error(msg)}\n"
          "var astral='\\ud83d\\ude03', r=/(.)/gu, s='a'+astral+'z', m;\n"
          "check(r.unicode&&r.flags==='gu'&&!/./.unicode&&RegExp.prototype.unicode===undefined,'flags');\n"
          "check(new RegExp(r).flags==='gu','clone');\n"
          "var ua=Array(300).join('a'),browser=/^((?!chrome|android).)*safari/i;"
          "check(browser.test(ua+'Safari')&&!browser.test(ua+'Chrome Safari')&&!browser.test(ua),'repeated lookahead');"
          "check(astral.match(/./g).length===2&&new RegExp(astral).test(astral),'legacy UTF-16');"
          "check(new RegExp('^'+astral+'+$').test(astral+'\\ude03')&&!new RegExp('^'+astral+'+$').test(astral+astral),'legacy quantifier');"
          "check('ab'.replace(/(?<first>a)b/,'$<first>')==='a','named legacy replacement');\n"
          "m=r.exec(s);check(m[1]==='a'&&r.lastIndex===1,'ascii');\n"
          "m=r.exec(s);check(m[0]===astral&&m[1]===astral&&m.index===1&&r.lastIndex===3&&m.input===s,'utf16 match');\n"
          "r.lastIndex=2;m=r.exec(s);check(m[0]===astral&&m.index===1&&r.lastIndex===3,'surrogate split');\n"
          "check(r.exec(s)[0]==='z'&&r.lastIndex===4&&r.exec(s)===null&&r.lastIndex===0,'failed end');\n"
          "check(/\\u{1f603}/u.test(astral)&&new RegExp(astral,'u').test(astral),'escaped & literal astral');\n"
          "check(/\\p{Script=Greek}+/u.test('\\u03A9')&&/[a-z]/iu.test('\\u212a'),'properties');\n"
          "m=/(?<face>\\u{1f603})(b)?/u.exec(astral);check(m.length===3&&m.groups.face===astral&&m[2]===undefined,'captures');\n"
          "check(/^.$/u.test('\\ud800')&&!/^..$/u.test(astral)&&/^..$/.test(astral),'lone surrogate');\n"
          "check(astral.match(/(?:)/gu).length===2&&astral.replace(/(?:)/gu,'x')==='x'+astral+'x','empty global');\n"
          "check(('A'+astral+'B').split(/(?:)/u).join('|')==='A|'+astral+'|B','split');\n"
          "check(astral.replace(/(?<x>.)/u,'[$<x>]')==='['+astral+']','named substitution');"
          "check(astral.replace(/(?<x>.)/u,function(c,x,i,s,groups){return groups.x})===astral,'named replacer');"
          "var raw=document.getElementById('external').textContent;"
          "check(raw.replace(/./gu,'x')==='xx'&&raw.split(/(?:)/u).length===2,'DOM Unicode string');"
          "var bad=0;['uu','uv','X'].forEach(function(v){try{new RegExp('x',v)}catch(e){bad++}});\n"
          "try{new RegExp('\\\\u{110000}','u')}catch(e){bad++};check(bad===4,'syntax');\n"
          "var over=false;try{new RegExp(Array(32771).join('a'),'u')}catch(e){over=e instanceof RangeError}check(over,'pattern budget');\n"
          "return 'Unicode RegExp OK';\n"
          "})()\n"
          "}catch(e){document.getElementById('result').textContent=e.message}</script>", file);
    assert(fclose(file) == 0);
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    nsurl *url = NULL;
    assert(netsurf_path_to_nsurl(path, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(path);
    await_document("Unicode regular expressions");
    wait_for_script_text("Unicode RegExp OK");
    close_tab(W.active);
    nsoption_set_bool(enable_javascript, false);
    assert(unlink(path) == 0);
    puts("PASS Unicode RegExp literals, constructors, properties, capture groups and UTF-16 indexing");
}
