static void check_custom_elements(void)
{
    char path[] = "/tmp/nebula-components-XXXXXX.html";
    int fd = mkstemps(path, 5);
    FILE *out = fd < 0 ? NULL : fdopen(fd, "w");
    assert(out);
    fputs("<!doctype html><title>Live components</title><main id=stage><z-card id=first></z-card></main>"
          "<p id=result>Starting components</p><script>"
          "var result=document.querySelector('#result'),stage=document.querySelector('#stage');"
          "function test(ok,msg){if(!ok)throw Error(msg)}"
          "function fail(e){result.textContent='Component error: '+e;console.error(e)}"
          "try{"
          "var reg=customElements, made=0,attached=0,detached=0,changed=0;"
          "function Card(){var self=HTMLElement.call(this);made++;return self}"
          "Card.prototype=Object.create(HTMLElement.prototype,{constructor:{value:Card}});"
          "Card.prototype.connectedCallback=function(){attached++;this.setAttribute('ready','yes')};"
          "Card.prototype.disconnectedCallback=function(){detached++};"
          "Card.observedAttributes=['label'];"
          "Card.prototype.attributeChangedCallback=function(name,old,val){changed++};"
          "var promised=reg.whenDefined('z-card'); reg.define('z-card',Card);"
          "test(reg.get('z-card')===Card && made===1 && attached===1,'existing element upgrade');"
          "function simple(name){function C(){return HTMLElement.call(this)}"
          "C.prototype=Object.create(HTMLElement.prototype,{constructor:{value:C}});reg.define(name,C);return C}"
          "simple('z-absent-one');simple('z-absent-two');"
          "var container=document.createElement('div');stage.appendChild(container);"
          "var shadow=container.attachShadow({mode:'closed'}),pending=document.createElement('z-later');"
          "shadow.appendChild(pending);simple('z-absent-three');"
          "test(pending instanceof simple('z-later'),'new definition upgrades inside a changed shadow tree');"
           "var el=document.createElement('div');test(!el.hasAttributes(),'initial attribute set');"
           "el.setAttribute('hidden','bound value');test(el.hasAttributes(),'bound attributes');"
           "var attrs=Array.from(el.attributes);test(attrs.length===1 && attrs[0].name==='hidden','attribute enumeration');"
           "el.removeAttribute(attrs[0].name);test(!el.hasAttributes(),'remove binding attribute');"
          "var source=document.createElement('div');source.setAttribute('class','one');"
          "var attr=source.attributes[0];test(attr instanceof Attr&&attr instanceof Node&&attr.ownerElement===source&&"
          "attr.name==='class'&&attr.localName==='class'&&attr.namespaceURI===null&&attr.specified,'live attribute');"
          "attr.value='two';test(source.classList.contains('two')&&attr.textContent==='two','attribute write');"
          "source.removeAttribute('class');attr.nodeValue='detached';test(attr.ownerElement===null&&attr.value==='detached','detached attribute');"
          "var card=document.createElement('z-card');test(card instanceof Card && made===2,'detached upgrade');"
          "test(!card.isConnected && card.getRootNode()===card,'detached root');"
          "var delivered=0;"
          "var mo=new MutationObserver(function(records,obs){try{"
          "test(obs===mo&&delivered++===0,'single checkpoint');"
          "test(records.length===4,'record count '+records.map(function(r){return r.type+'/'+r.target.nodeName+'/'+r.attributeName}).join(','));"
          "test(records[0].target===stage && records[0].type==='childList' && records[0].addedNodes.item(0)===card,'insert');"
          "test(records[1].attributeName==='label' && records[1].oldValue===null,'initial attr');"
          "test(records[2].oldValue==='one' && records[2].target===card,'replaced attr');"
          "test(records[3].removedNodes[0]===card && records[3].target===stage,'remove');"
          "obs.disconnect();test(attached===2&&detached===1&&changed===2,'lifecycle');"
          "promised.then(function(){result.textContent='Web components ready'});"
          "}catch(e){fail(e)}});"
          "mo.observe(stage,{childList:true,subtree:true,attributeOldValue:true,attributeFilter:['label']});"
          "stage.appendChild(card);test(card.getRootNode()===document && card.isConnected,'connected root');"
          "card.setAttribute('label','one');card.setAttribute('label','two');stage.removeChild(card);"
          "test(!delivered,'synchronous observer');"
          "var text=document.createTextNode('a'),quiet=new MutationObserver(function(){fail('undrained callback')});"
          "quiet.observe(text,{characterDataOldValue:true});text.data='b';"
          "var taken=quiet.takeRecords();test(taken.length===1&&taken[0].target===text&&taken[0].oldValue==='a','text record');"
          "quiet.disconnect();}catch(e){fail(e)}</script>", out);
    assert(fclose(out) == 0);
    nsurl *url = NULL;
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    assert(netsurf_path_to_nsurl(path, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(path);
    await_document("Live components");
    wait_for_script_text("Web components ready");
    close_tab(W.active);
    run_alarms();
    unlink(path);
    puts("PASS custom element upgrade, lifecycle, root lookup and asynchronous DOM mutation records");
}
