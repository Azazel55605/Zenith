/* Exercise the CSSOM through page JS, after and before layout, including the
 * same declaration object after mutations and nodes with no layout boxes. */
static const char *computed_style_page(void)
{
    return "<!doctype html><title>Computed appearance</title>"
           "<style>html{font-size:20px}#parent{font-size:150%;color:rgb(12,34,56)}"
           "#sample{display:none;visibility:hidden;opacity:.5}#sample::before{content:'x';color:red}"
           "a:link{color:green}a:visited{color:red}</style>"
           "<body><p id=report>Reading styles</p><div id=parent><span id=sample>Hidden child</span></div>"
           "<a href='https://other.test/order/computed-style.html' id=here>Current page</a>"
           "<script>var report=document.getElementById('report'),sample=document.getElementById('sample');"
           "function check(ok,why){if(!ok)throw Error(why)}"
           "setTimeout(function(){try{var s=getComputedStyle(sample),root=getComputedStyle(document.documentElement);"
           "check(root.fontSize==='20px','root '+root.fontSize);"
           "check(s.fontSize==='30px' && s.getPropertyValue('font-size')==='30px','inheritance '+s.fontSize);"
           "check(s.display==='none' && s.visibility==='hidden' && s.opacity==='0.5','hidden');"
           "check(s.color==='rgb(12, 34, 56)' && getComputedStyle(sample,'::before').color==='rgb(255, 0, 0)','color');"
           "check(getComputedStyle(document.getElementById('here')).color==='rgb(0, 128, 0)','private history');"
           "sample.setAttribute('style','font-size:11px');check(s.fontSize==='11px','live '+s.fontSize);"
           "try{s.setProperty('font-size','1px');throw Error('wrote computed style')}catch(e){check(e.name==='NoModificationAllowedError','readonly '+e)}"
           "document.getElementById('parent').removeChild(sample);check(s.fontSize==='','detached');"
           "try{getComputedStyle({});throw Error('accepted non-element')}catch(e){check(e.name==='TypeError','receiver '+e)}"
           "var seen=false;report.addEventListener('animationend',function(e){seen=e instanceof AnimationEvent && e instanceof Event"
           " && e.animationName==='pulse' && e.pseudoElement==='::before' && e.elapsedTime===1.5;});"
           "report.dispatchEvent(new AnimationEvent('animationend',{animationName:'pulse',elapsedTime:1.5,pseudoElement:'::before'}));"
           "check(seen && new TransitionEvent('transitionend',{propertyName:'left'}).propertyName==='left','CSS events');"
           "report.textContent='Computed appearance ready';}catch(e){report.textContent='Computed appearance failed: '+e;}},50);</script>";
}

static void check_computed_styles(void)
{
    nsurl *url = NULL;
    const char *address = "https://other.test/order/computed-style.html";
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    assert(nsurl_create(address, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(address);
    await_document("Computed appearance");
    wait_for_script_text("Computed appearance ready");
    close_tab(W.active);
    run_alarms();
    puts("PASS live computed declarations, inherited CSS, hidden and detached elements, pseudo-elements and private link colors");
}
