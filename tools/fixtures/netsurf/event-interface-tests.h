/* Exercise events through real LibDOM nodes and a closed shadow tree. */
static void check_event_interfaces(void)
{
    char path[] = "/tmp/nebula-events-XXXXXX.html";
    FILE *out = fdopen(mkstemps(path, 5), "w");
    assert(out);
    fputs("<!doctype html><title>Event dispatch</title><input id=query><div id=host></div>"
          "<form id=search><input id=word><button id=go>Find</button></form><p id=out>Starting</p><script>"
          "var out=document.querySelector('#out');try{"
          "var query=document.getElementById('query'),edits=0;"
          "query.addEventListener('keydown',function(e){if(e.key==='x')e.preventDefault();"
          "if(e.key==='Enter'&&e.target===query&&query.value==='a'&&edits===1){e.preventDefault();out.textContent='Search accepted'}});"
          "document.addEventListener('input',function(e){if(e.target===query&&query.value==='a'&&e.composed)edits++});"
          "function check(v,m){if(!v)throw Error(m)}"
          "var target=document.createElement('button'),group=document.createElement('div'),called=0,bubbled=0;"
          "group.appendChild(target);check(target.onclick===null&&window.onload===null,'absent handlers');"
          "target.setAttribute('onclick','');check(typeof target.onclick==='function','empty but present content handler');"
          "target.onclick=function(){called++};target.onclick=null;"
          "target.addEventListener('click',function(){called++});group.addEventListener('click',function(){bubbled++});"
          "target.dispatchEvent(new Event('click',{bubbles:true}));"
          "check(called===1&&bubbled===1&&target.onclick===null,'cleared handler propagation');"
          "target.onclick=5;check(target.onclick===null,'legacy callback conversion');"
          "target.onclick=function(){throw Error('listener observation')};"
          "target.dispatchEvent(new Event('click',{bubbles:true}));check(called===2&&bubbled===2,'listener exception propagation');"
          "var form=document.getElementById('search'),go=document.getElementById('go'),times=0,clicks=0;"
          "go.addEventListener('click',function(){clicks++});"
          "form.addEventListener('submit',function(e){e.preventDefault();if(e instanceof SubmitEvent&&e.submitter===go"
          "&&e.target===form&&e.bubbles&&e.cancelable&&clicks===times+1){times++;out.textContent='Submitted '+times}});"
           "var detached=document.createTextNode('initial');detached.textContent='updated';check(detached.data==='updated','detached text');var globalHits=0,add=window.addEventListener,remove=window.removeEventListener,fire=window.dispatchEvent;"
          "function heard(){globalHits++}add('public-test',heard);fire(new Event('public-test'));remove('public-test',heard);"
          "fire(new Event('public-test'));check(globalHits===1,'unbound window event methods');"
          "check(new SubmitEvent('submit',{submitter:go}).submitter===go,'constructor');"
          "var host=document.querySelector('#host'),root=host.attachShadow({mode:'closed'});"
          "var inner=root.appendChild(document.createElement('input'));inner.id='inner-query';"
          "host.addEventListener('input',function(e){if(e.target===host&&e.composedPath()[0]===host&&"
          "inner.value==='z')out.textContent='Shadow edit received'});"
          "var button=root.appendChild(document.createElement('button')),order=[],detail={id:17};"
          "var cause=Error('example'),report=new ErrorEvent('error',{error:cause,message:cause.message,"
          "filename:'component.js',lineno:17,colno:8,cancelable:true});"
          "check(report instanceof ErrorEvent&&report instanceof Event&&report.error===cause&&"
          "report.message==='example'&&report.filename==='component.js'&&report.lineno===17&&report.colno===8,'error fields');"
          "var empty=new ErrorEvent('error');check(empty.error===null&&empty.message===''&&empty.lineno===0,'error defaults');"
          "button.addEventListener('error',function(e){check(e===report&&e.target===button,'error dispatch');e.preventDefault()},{once:true});"
          "check(!button.dispatchEvent(report),'error cancellation');"
          "var ev=new CustomEvent('test',{detail:detail,bubbles:true,composed:true,cancelable:true});"
          "check(ev instanceof Event&&ev instanceof CustomEvent&&ev.detail===detail&&ev.composed,'constructor');"
          "function capture(e){order.push('capture');check(e.target===host&&e.composedPath()[0]===host,'closed capture')}"
          "host.addEventListener('test',capture,{capture:true,once:true});"
          "host.addEventListener('test',capture,true);"
          "var removed={handleEvent:function(){order.push('removed')}};"
          "host.addEventListener('test',removed,{passive:true});host.removeEventListener('test',removed,false);"
          "button.addEventListener('test',function(e){order.push('target');"
          "check(e===ev&&e.target===button&&e.composedPath()[0]===button,'target');"
          "e.preventDefault()},{passive:true});"
          "host.addEventListener('test',{handleEvent:function(e){order.push('bubble');"
          "check(e.defaultPrevented===false,'passive cancellation');e.preventDefault()}});"
          "check(!button.dispatchEvent(ev)&&ev.defaultPrevented,'cancelable');"
          "check(order.join(',')==='capture,target,bubble','order '+order);"
          "check(ev.composedPath().length===0,'path lifetime');"
          "order=[];var legacy=document.createEvent('CustomEvent');legacy.initCustomEvent('test',true,true,detail);"
          "check(legacy instanceof CustomEvent&&legacy.detail===detail&&!legacy.composed,'legacy');ev=legacy;"
          "check(button.dispatchEvent(ev)&&order.join(',')==='target','boundary '+order);"
          "var count=0;function once(e){count++;host.dispatchEvent(new Event('repeat'))}"
          "host.addEventListener('repeat',once,{once:true});host.dispatchEvent(new Event('repeat'));"
          "check(count===1,'once');var flow=[];"
          "window.addEventListener('DOMContentLoaded',function(e){if(this===window&&e.currentTarget===window&&"
          "e.target===document&&e.composedPath()[1]===window)flow.push('capture')},{capture:true});"
          "document.addEventListener('DOMContentLoaded',function(){flow.push('document')});"
          "window.addEventListener('DOMContentLoaded',function(e){"
          "if(this===window&&e.currentTarget===window&&e.eventPhase===Event.BUBBLING_PHASE&&"
          "flow.join(',')==='capture,document')out.textContent='Events ready'});"
          "}catch(e){out.textContent='Event error: '+e;console.error(e)}</script>",out);
    assert(fclose(out) == 0);
    nsurl *url = NULL;
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    assert(netsurf_path_to_nsurl(path, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(path);
    await_document("Event dispatch");
    wait_for_script_text("Events ready");
    script_click("query");
    key(&window, &(struct zenith_gui_event){.type=Z_GUI_KEY, .code='a'});
    key(&window, &(struct zenith_gui_event){.type=Z_GUI_KEY, .code='x'});
    key(&window, &(struct zenith_gui_event){.type=Z_GUI_KEY, .extra=2});
    wait_for_script_text("Search accepted");
    script_click("inner-query");
    key(&window, &(struct zenith_gui_event){.type=Z_GUI_KEY, .code='z'});
    wait_for_script_text("Shadow edit received");
    script_click("word");
    key(&window, &(struct zenith_gui_event){.type=Z_GUI_KEY, .extra=2});
    wait_for_script_text("Submitted 1");
    script_click("go");
    wait_for_script_text("Submitted 2");
    close_tab(W.active);
    run_alarms();
    unlink(path);
    puts("PASS event constructors, listener options, redispatch and closed shadow paths");
}
