/* Async XMLHttpRequest for the transport/methods available in this renderer.
 * Capture the browser transport before page scripts can replace window.fetch. */
(function (window) {
    'use strict';
    var fetch = window.fetch, Headers = window.Headers, Response = window.Response, Controller = window.AbortController;
    var states = new WeakMap(), events = new WeakMap(), handlers = new WeakMap();
    var later = window.setTimeout, cancelTimer = window.clearTimeout, now = Date.now;
    var errorName = function (name, message) {
        if (typeof window.DOMException === 'function') return new window.DOMException(message, name);
        var error = new Error(message);
        error.name = name;
        return error;
    };
    function readonly(proto, name, read) {
        Object.defineProperty(proto, name, {configurable:true, enumerable:true, get:read});
    }
    function state(self) {
        if (!states.has(self)) throw TypeError('Invalid XMLHttpRequest');
        return states.get(self);
    }
    function eventTarget(self) {
        events.set(self, {target:window.document.createDocumentFragment(),listeners:[]});
        handlers.set(self, Object.create(null));
    }
    function XhrEventTarget() { eventTarget(this); }
    XhrEventTarget.prototype = Object.create(window.EventTarget.prototype);
    installTarget(XhrEventTarget.prototype, function(target) {
        var s=events.get(target);
        if (!s) throw new TypeError('Invalid XMLHttpRequest event target');
        return s;
    });
    var eventTypes=['loadstart','readystatechange','progress','abort','timeout','error','load','loadend'];
    eventTypes.forEach(function(type) {
        Object.defineProperty(XhrEventTarget.prototype,'on'+type,{
            configurable:true, enumerable:true,
            get:function(){var h=handlers.get(this)[type];return h ? h.fn : null;},
            set:function(fn){
                var saved=handlers.get(this), previous=saved[type];
                if(typeof fn!=='function'){
                    if(previous) this.removeEventListener(type,previous.callback);
                    delete saved[type];
                } else if(previous){
                    previous.fn=fn;
                } else {
                    var h={fn:fn};
                    h.callback=function(ev){return h.fn.call(this,ev);};
                    saved[type]=h;
                    this.addEventListener(type,h.callback);
                }
            }
        });
    });
    function dispatch(self,type,loaded,total,known) {
        var ev=new window.Event(type);
        if (type!=='readystatechange') Object.defineProperties(ev,{
            loaded:{value:loaded||0},total:{value:total||0},lengthComputable:{value:!!known}
        });
        self.dispatchEvent(ev);
    }
    function clearResponse(s) {
        s.status=0; s.statusText=''; s.responseURL=''; s.responseHeaders=null;
        s.text=''; s.result=null; s.loaded=0; s.total=0; s.known=false;
    }
    function XMLHttpRequest() {
        if (!(this instanceof XMLHttpRequest)) throw TypeError('XMLHttpRequest requires new');
        eventTarget(this);
        var s={stage:0,sent:false,requestId:0,timer:0,timeout:0,responseType:'',credentials:false,
            controller:null,upload:new XhrEventTarget(),uploading:false};
        states.set(this,s);
        clearResponse(s);
    }
    var proto=XMLHttpRequest.prototype=Object.create(XhrEventTarget.prototype);
    Object.defineProperty(proto,'constructor',{value:XMLHttpRequest,configurable:true,writable:true});
    ['UNSENT','OPENED','HEADERS_RECEIVED','LOADING','DONE'].forEach(function(k,i){
        Object.defineProperty(XMLHttpRequest,k,{value:i,enumerable:true});
        Object.defineProperty(proto,k,{value:i,enumerable:true});
    });
    function read(name,key){readonly(proto,name,function(){return state(this)[key||name];});}
    read('readyState','stage'); read('status'); read('statusText'); read('responseURL'); read('upload');
    readonly(proto,'responseText',function(){
        var s=state(this);
        if(s.responseType && s.responseType!=='text') throw errorName('InvalidStateError','Response is not text');
        return s.text;
    });
    readonly(proto,'response',function(){
        var s=state(this);
        if(!s.responseType || s.responseType==='text') return s.text;
        return s.stage===4 ? s.result : null;
    });
    Object.defineProperty(proto,'responseType',{configurable:true,enumerable:true,
        get:function(){return state(this).responseType;},
        set:function(value){
            var s=state(this);
            if(s.stage>=3) throw errorName('InvalidStateError','Response is loading');
            value=String(value);
            if(['','text','arraybuffer','json'].indexOf(value)<0)
                throw errorName('NotSupportedError','Unsupported response type');
            s.responseType=value;
        }});
    Object.defineProperty(proto,'withCredentials',{configurable:true,enumerable:true,
        get:function(){return state(this).credentials;},
        set:function(value){
            var s=state(this);
            if(s.stage>1 || s.sent) throw errorName('InvalidStateError','Request already sent');
            s.credentials=!!value;
        }});
    function disarm(s) {if(s.timer){cancelTimer(s.timer);s.timer=0;}}
    function finishError(self,s,id,type) {
        if(id!==s.requestId || !s.sent) return;
        var uploading=s.uploading;
        disarm(s);
        ++s.requestId;
        s.sent=s.uploading=false;
        if(s.controller) s.controller.abort();
        s.controller=null;
        clearResponse(s);
        s.stage=4;
        dispatch(self,'readystatechange');
        if(uploading){dispatch(s.upload,type);dispatch(s.upload,'loadend');}
        dispatch(self,type); dispatch(self,'loadend');
    }
    function arm(self,s) {
        disarm(s);
        if(!s.timeout || !s.sent) return;
        var id=s.requestId;
        s.timer=later(function(){finishError(self,s,id,'timeout');},Math.max(0,s.started+s.timeout-now()));
    }
    Object.defineProperty(proto,'timeout',{configurable:true,enumerable:true,
        get:function(){return state(this).timeout;},
        set:function(value){var s=state(this); s.timeout=Number(value)>>>0; arm(this,s);}});
    proto.open=function(method,url,async,username,password) {
        var s=state(this);
        method=String(method);
        if(!/^[!#$%&'*+.^_`|~A-Za-z0-9-]+$/.test(method)) throw errorName('SyntaxError','Invalid HTTP method');
        if(/^(?:CONNECT|TRACE|TRACK)$/i.test(method)) throw errorName('SecurityError','Forbidden HTTP method');
        if(async!==undefined && !async) throw errorName('NotSupportedError','Synchronous network requests are unavailable');
        if(username!=null || password!=null) throw errorName('NotSupportedError','URL credentials are unavailable');
        var address=new window.URL(String(url),window.document.baseURI || window.location.href);
        if(address.username || address.password) throw errorName('SecurityError','URL credentials are unavailable');
        ++s.requestId; disarm(s);
        if(s.controller) s.controller.abort();
        s.controller=null; s.sent=s.uploading=false; s.method=method.toUpperCase(); s.url=address.href;
        s.headers=new Headers(); clearResponse(s);
        if(s.stage!==1){s.stage=1;dispatch(this,'readystatechange');}
    };
    proto.setRequestHeader=function(name,value) {
        var s=state(this);
        if(s.stage!==1 || s.sent) throw errorName('InvalidStateError','Request headers are immutable');
        var parsed=new Headers();
        try{parsed.append(name,value);}catch(e){throw errorName('SyntaxError','Invalid HTTP header');}
        parsed.forEach(function(v,k){
            if (/^(?:proxy-|sec-)|^(?:accept-charset|accept-encoding|access-control-request-headers|access-control-request-method|connection|content-length|cookie2?|date|dnt|expect|host|keep-alive|origin|permissions-policy|referer|te|trailer|transfer-encoding|upgrade|via)$/.test(k)) return;
            if (/^x-(?:http-method|http-method-override|method-override)$/.test(k) &&
                v.split(',').some(function(m){return /^(?:CONNECT|TRACK|TRACE)$/i.test(m.trim());})) return;
            s.headers.append(k,v);
        });
    };
    proto.getResponseHeader=function(name) {
        var h=state(this).responseHeaders;
        if(!h) return null;
        try{return h.get(name);}catch(e){return null;}
    };
    proto.getAllResponseHeaders=function() {
        var h=state(this).responseHeaders,out='';
        if(h) h.forEach(function(v,k){out+=k+': '+v+'\r\n';});
        return out;
    };
    proto.abort=function() {
        var s=state(this),id=s.requestId;
        finishError(this,s,id,'abort');
        if(s.stage===4 && !s.sent){s.stage=0;clearResponse(s);}
    };
    proto.send=function(body) {
        var self=this,s=state(self);
        if(s.stage!==1 || s.sent) throw errorName('InvalidStateError','Request is not open');
        if(s.method==='GET' || s.method==='HEAD') body=null;
        if(body!=null && !(body instanceof ArrayBuffer) && !ArrayBuffer.isView(body) &&
            !(window.URLSearchParams && body instanceof window.URLSearchParams)) body=String(body);
        var id=++s.requestId,ctrl=new Controller(),started=now();
        function active(){return id===s.requestId && s.sent;}
        s.controller=ctrl; s.sent=true; s.started=started;
        s.uploading=body!=null;
        arm(self,s);
        dispatch(self,'loadstart');
        if(!active()) return;
        if(s.uploading) dispatch(s.upload,'loadstart');
        if(!active()) return;
        fetch(s.url,{method:s.method,headers:s.headers,body:body,mode:'same-origin',
            credentials:'same-origin',signal:ctrl.signal}).then(function(reply){
            if(!active()) return;
            if(s.uploading){
                s.uploading=false;
                dispatch(s.upload,'load'); dispatch(s.upload,'loadend');
                if(!active()) return;
            }
            s.responseHeaders=reply.headers;
            s.status=reply.status; s.statusText=reply.statusText; s.responseURL=reply.url;
            var size=reply.headers.get('content-length');
            s.known=size!==null && /^[0-9]+$/.test(size);
            s.total=s.known ? Number(size):0;
            s.stage=2;dispatch(self,'readystatechange');
            if(!active()) return;
            var binary=s.responseType==='arraybuffer';
            return reply.arrayBuffer().then(function(bytes){
                if(!active()) return;
                s.loaded=bytes.byteLength;
                if(binary) s.result=bytes;
                else return new Response(bytes).text().then(function(text){
                    if(!active()) return;
                    if(s.responseType==='json'){
                        try{s.result=JSON.parse(text);}catch(e){s.result=null;}
                    } else s.text=text;
                });
            }).then(function(){
                if(!active()) return;
                if(s.loaded){
                    s.stage=3;dispatch(self,'readystatechange');
                    if(!active()) return;
                    dispatch(self,'progress',s.loaded,s.total,s.known);
                    if(!active()) return;
                }
                disarm(s);s.controller=null;s.sent=false;s.stage=4;
                dispatch(self,'readystatechange');
                dispatch(self,'load',s.loaded,s.total,s.known);dispatch(self,'loadend',s.loaded,s.total,s.known);
            });
        }).catch(function(){finishError(self,s,id,'error');});
    };
    Object.defineProperty(window,'XMLHttpRequest',{value:XMLHttpRequest,configurable:true,writable:true});
})(this);
