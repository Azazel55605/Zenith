static const char *xhr_fixture(const char *path,const char *method,const char *request,
                               const char **mime,const char **headers,int *status)
{
    if(!strcmp(path,"/xhr/page")){
        *mime="text/html";
        return "<!doctype html><meta charset=utf-8><title>XHR requests</title><p id=result>Pending</p>"
          "<script>var report=document.getElementById('result');function check(ok,msg){if(!ok)throw Error(msg)}"
          "function go(method,url,type,body){return new Promise(function(resolve,reject){"
          "var x=new XMLHttpRequest(),seen=[],finished=false;x.open(method,url);x.responseType=type;"
          "x.onreadystatechange=function(){seen.push(this.readyState);if(this.readyState===3&&type!=='text'&&this.response!==null)reject(Error('early response'))};"
          "var order=[];function listener(){order.push('registered')}x.onload=listener;x.addEventListener('load',listener);"
          "x.onload=function(){order.push('handler')};"
          "x.addEventListener('load',function(ev){try{check(ev.target===x&&seen.join()==='2,3,4','states');"
          "check(order.join()==='handler,registered','listener and handler registration');"
          "check(x.status===200&&x.responseURL.indexOf('/xhr/data')!==-1,'status');"
          "check(x.getResponseHeader('X-Proof')==='response'&&!x.getResponseHeader('Set-Cookie'),'response headers');"
          "finished=true}catch(e){reject(e)}});"
          "x.onloadend=function(){if(finished)resolve(x);else reject(Error('failed XHR '+x.status))};"
          "if(method==='POST')x.setRequestHeader('Content-Type','application/json');x.send(body)})}"
          "var cancel=new XMLHttpRequest(),sequence=[];cancel.open('GET','/xhr/cancelled');"
          "var owner=new AbortController(),other=new AbortController(),why={message:'finished'};"
          "var dependent=AbortSignal.any([owner.signal,other.signal]),idle=AbortSignal.any([dependent]);"
          "var request=new Request('/xhr/data',{signal:owner.signal}),cloned=request.clone(),notifications=0;"
          "check(owner.signal instanceof AbortSignal&&owner.signal instanceof EventTarget&&request.signal instanceof AbortSignal,'signals');"
          "check(request.signal!==owner.signal&&cloned.signal!==request.signal,'dependent request signals');"
          "var invalid=false;try{new Request('/xhr/data',{signal:{}})}catch(e){invalid=e instanceof TypeError}check(invalid,'signal brand');"
          "dependent.addEventListener('abort',function(ev){check(ev.target===dependent&&this===dependent,'event target');notifications++});"
          "owner.abort(why);other.abort('again');check(notifications===1&&dependent.reason===why&&idle.reason===why,'dependent cancellation');"
          "check(cloned.signal.aborted&&cloned.signal.reason===why&&request.signal.reason===why,'request follows cancellation');"
          "try{idle.throwIfAborted();throw Error('no abort')}catch(e){check(e===why,'preserved reason')}"
          "var bad=false;try{new AbortSignal()}catch(e){bad=e instanceof TypeError}check(bad,'signal constructor');"
          "check(AbortSignal.abort().reason.name==='AbortError','default reason');"
          "cancel.onabort=function(){sequence.push('abort')};cancel.onloadend=function(){sequence.push('end')};"
          "cancel.send();cancel.abort();check(sequence.join()==='abort,end'&&cancel.readyState===0,'abort');"
          "go('POST','./data','json','{\"q\":1}').then(function(x){check(x.response.n===42,'json');"
          "var denied=false;try{x.responseText}catch(e){denied=e.name==='InvalidStateError'}check(denied,'type');"
          "return go('GET','./data','arraybuffer')}).then(function(x){"
          "check(new Uint8Array(x.response)[0]===123,'binary');return go('GET','./data','text')"
          "}).then(function(x){check(x.responseText.indexOf('42')>0,'text');"
          "return new Promise(function(done,fail){var y=new XMLHttpRequest();"
          "y.open('GET','https://other.test/xhr/foreign');y.onload=function(){fail(Error('origin'))};"
          "y.onerror=function(){check(y.status===0 && !y.responseText,'error');done()};y.send()})"
          "}).then(function(){return new Promise(function(resolve,reject){var signal=AbortSignal.timeout(0);"
          "signal.onabort=function(){if(signal.reason.name==='TimeoutError')resolve();else reject(Error('timeout'))}})"
          "}).then(function(){report.textContent='XHR checks complete'},function(e){report.textContent='XHR failed '+e})</script>";
    }
    assert(!strcmp(path,"/xhr/data"));
    if(!strcmp(method,"POST")){
        const char *body=strstr(request,"\r\n\r\n");
        assert(body && !strcmp(body+4,"{\"q\":1}"));
    }
    *mime="application/json";
    *headers="Cache-Control: no-store\r\nX-Proof: response\r\nSet-Cookie: private=1; HttpOnly\r\n";
    *status=200;
    return "{\"n\":42}";
}

static void check_xhr(void)
{
    const char *address="https://scripts.test/xhr/page";
    nsurl *url=NULL;
    nsoption_set_bool(enable_javascript,true);
    assert(new_tab("about:blank",true,NULL));
    await_document("about:blank");
    assert(nsurl_create(address,&url)==NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(address);
    await_document("XHR requests");
    wait_for_script_text("XHR checks complete");
    close_tab(W.active);
    run_alarms();
    puts("PASS asynchronous XHR POST/GET, ready states, filtered response headers, JSON/binary/text, origin policy and cancellation");
}
