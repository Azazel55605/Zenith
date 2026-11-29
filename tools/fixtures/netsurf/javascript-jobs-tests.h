static void check_promise_jobs(void)
{
    char source[] = "/tmp/nebula-jobs-XXXXXX.html";
    FILE *page = fdopen(mkstemps(source, 5), "w");
    assert(page);
    fputs("<!doctype html><meta charset=utf-8><title>Document jobs</title>"
          "<button id=go>Start</button><button id=spin>Start loop</button><p id=order>Waiting</p><p id=result>Waiting</p>"
          "<p id=events>Waiting</p><p id=later>Waiting</p><p id=long>Waiting</p><p id=budgets></p>"
          "<script>var sequence='S', trace='';"
          "function out(id,text){document.getElementById(id).textContent=text;}"
          "function insist(test){if(!test)throw Error('promise regression');}"
          "queueMicrotask(function(){if(document.currentScript===null)sequence+='A';"
          "queueMicrotask(function(){sequence+='C';});});"
          "var child=document.createElement('script');child.text=\"sequence+='N';\";document.body.appendChild(child);"
          "Promise.resolve().then(function(){sequence+='B';});sequence+='Z';</script>"
          "<script>out('order','Parser '+sequence);"
          "var p=Promise.resolve(3),invalid=0;"
          "try{Promise(function(){});}catch(e){if(e instanceof TypeError)invalid++;}"
          "try{new Promise(3);}catch(e){if(e instanceof TypeError)invalid++;}"
          "try{Promise.prototype.then.call(Object.create(p));}catch(e){if(e instanceof TypeError)invalid++;}"
          "try{queueMicrotask(0);}catch(e){if(e instanceof TypeError)invalid++;}"
          "insist(invalid===4 && p===Promise.resolve(p) && Promise.name==='Promise');"
          "function rejected(){throw Error('expected rejection');}"
          "var calls='',thenable={get then(){calls+='g';return function(ok,no){"
          "calls+='r';insist(this===thenable);ok(17);no(18);throw Error('late');};}};"
          "var adopted=Promise.resolve(thenable);insist(calls==='g');"
          "var pair=Promise.withResolvers(),cycle=pair.promise;pair.resolve(cycle);"
          "var chain=p.then(function(){return chain;});"
          "var checks=[adopted.then(function(v){insist(v===17 && calls==='gr');}),"
          "cycle.then(rejected,function(e){insist(e instanceof TypeError);}),"
          "chain.then(rejected,function(e){insist(e instanceof TypeError);}),"
          "Promise.all([p,5]).then(function(v){insist(v.join(',')==='3,5');}),"
          "Promise.race([p,6]).then(function(v){insist(v===3);}),"
          "Promise.allSettled([p,Promise.reject(9)]).then(function(v){"
          "insist(v[0].status==='fulfilled' && v[0].value===3 && v[1].status==='rejected' && v[1].reason===9);}),"
          "Promise.any([Promise.reject(5),p]).then(function(v){insist(v===3);}),"
          "Promise.any([Promise.reject(5)]).then(rejected,function(e){insist(e instanceof AggregateError && e.errors[0]===5);}),"
          "p.then(function(){throw 7;}).finally(function(){return Promise.resolve(99);}).then(rejected,function(e){insist(e===7);}),"
          "Promise.resolve({get then(){throw 8;}}).then(rejected,function(e){insist(e===8);})];"
          "Promise.all(checks).then(function(){out('result','Promise checks complete');},"
          "function(e){out('result','Promise failed '+e);});"
          "queueMicrotask(function(){throw new ReferenceError('isolated');});"
          "document.getElementById('go').onclick=function(){trace+='E';"
          "Promise.resolve().then(function(){trace+='J';out('events','Events '+trace);});"
          "setTimeout(function(){trace+='T';queueMicrotask(function(){out('later','Timer '+trace+'Q');});},20);trace+='S';};"
          "document.getElementById('go').addEventListener('click',function(){trace+='L';});"
          "document.getElementById('spin').onclick=function(){queueMicrotask(function spin(){queueMicrotask(spin);});};"
          "var n=0;function step(){if(++n<1100)queueMicrotask(step);else out('long','Yielded chain complete');}"
          "queueMicrotask(step);</script>"
          "<script>function work(){var start=performance.now();while(performance.now()-start<280){}}"
          "queueMicrotask(work);queueMicrotask(function(){work();out('budgets','Both jobs finished')});</script>", page);
    assert(fclose(page) == 0);
    nsurl *url = NULL;
    assert(netsurf_path_to_nsurl(source, &url) == NSERROR_OK);
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    assert(allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(source);
    await_document("Document jobs");
    wait_for_script_text("Parser SNZABC");
    wait_for_script_text("Promise checks complete");
    wait_for_script_text("Yielded chain complete");
    wait_for_script_text("Both jobs finished");
    script_click("go");
    wait_for_script_text("Events ESJ");
    wait_for_script_text("Timer ESJLTQ");
    struct html_script_errors errors = html_get_script_errors(browser_window_get_content(window.browser));
    assert(errors.compile == 0 && errors.runtime == 1);
    assert(errors.last_runtime == HTML_SCRIPT_FAILURE_REFERENCE && errors.runtime_callback == HTML_SCRIPT_CALLBACK_MICROTASK);
    script_click("spin"); /* A continuation is pending when the Window closes. */
    close_tab(W.active);
    usleep(5000);
    run_alarms();
    nsoption_set_bool(enable_javascript, false);
    assert(unlink(source) == 0);
    puts("PASS Promise resolution, adoption, combinators, script/event/timer microtask order and bounded FIFO continuation");
}
