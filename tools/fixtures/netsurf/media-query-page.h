static const char *media_query_page(void)
{
    return "<!doctype html><title>Web script fixture</title><p id=result>Loading</p><script>"
        "try {var narrow=matchMedia('screen and (max-width: 599px)'), out=document.getElementById('result');"
        "var n=0;function check(ok){n++;if(!ok)throw Error('Media query mismatch '+n+' '+narrow.matches);}"
        "check(narrow.matches && narrow instanceof MediaQueryList && narrow instanceof EventTarget);"
        "check(matchMedia('').matches);check(matchMedia('print, (width < 600px)').matches);check(!matchMedia('print').matches);"
        "check(!matchMedia('(no-such-feature: bogus)').matches);check(!matchMedia('(width: nonsense)').matches);"
        "check(!matchMedia('all { color: red }').matches && matchMedia('print or nonsense, screen').matches);"
        "check(CSS.supports('DiSPLAY','grid') && CSS.supports('--test','var(--other)') && CSS.supports('color: red'));"
        "check(CSS.supports('(display: grid) and (color: red)') && CSS.supports('selector(:is(div,span))'));"
        "check(!CSS.supports(' width','5px') && !CSS.supports('color','red !important') && !CSS.supports('bleh','yes'));"
        "check(!CSS.supports('(color: broken) or (display: nonsense)') && !CSS.supports('color','red; display: grid'));"
        "check(CSS.escape('0')==='\\\\30 ' && CSS.escape('-')==='\\\\-' && CSS.escape('a.b')==='a\\\\.b');"
        "var seen=0, legacy=0;function older(e){legacy++;narrow.removeListener(older);}"
        "narrow.addListener(older);narrow.onchange=function(e){seen++;check(e instanceof MediaQueryListEvent &&"
        " this===narrow && e.target===narrow && e.currentTarget===narrow && e.media===narrow.media &&"
        " e.matches===narrow.matches && legacy===1);out.textContent=(e.matches?'Narrow again ':'Wide now ')+seen;};"
        "out.textContent='Media queries ready';}catch(e){document.getElementById('result').textContent=String(e);}</script>";
}
