/* Back EventTarget APIs on document-local Web objects with the DOM dispatcher. */
function installTarget(prototype, stateOf, changed) {
    "use strict";
    var define = Object.defineProperty;
    function method(object, key, value) {
        define(object, key, {value:value, configurable:true, writable:true});
    }
    function dispatch(receiver, state, event) {
        /* The hidden fragment supplies DOM listener ordering, cancellation and
         * propagation. Listeners observe the public EventTarget as their receiver. */
        define(event, "target", {value:receiver, configurable:true});
        define(event, "currentTarget", {value:receiver, configurable:true});
        try {
            return state.target.dispatchEvent(event);
        } finally {
            define(event, "currentTarget", {value:null, configurable:true});
        }
    }
    function listenerIndex(list, type, callback, capture) {
        for (var i=0; i<list.length; i++) {
            var row = list[i];
            if (row.type===type && row.callback===callback && row.capture===capture) return i;
        }
        return -1;
    }
    method(prototype, "addEventListener", function (type, callback, options) {
        var receiver = this, s = stateOf(receiver);
        if (callback == null) return;
        var capture = typeof options==="boolean" ? options : !!(options && options.capture);
        type = String(type);
        if (listenerIndex(s.listeners,type,callback,capture)>=0) return;
        var once = !!(options && options.once);
        var bound = function (event) {
            if (once) receiver.removeEventListener(type,callback,capture);
            if (typeof callback==="function") callback.call(receiver,event);
            else callback.handleEvent(event);
        };
        s.target.addEventListener(type,bound,options == null ? false : options);
        s.listeners.push({type:type,callback:callback,capture:capture,bound:bound});
        if (changed) changed(receiver, s, type);
    });
    method(prototype, "removeEventListener", function (type, callback, options) {
        var s = stateOf(this);
        var capture = typeof options==="boolean" ? options : !!(options && options.capture);
        type = String(type);
        var index = listenerIndex(s.listeners,type,callback,capture);
        if (index<0) return;
        s.target.removeEventListener(type,s.listeners[index].bound,capture);
        s.listeners.splice(index,1);
        if (changed) changed(this, s, type);
    });
    method(prototype, "dispatchEvent", function (event) {
        return dispatch(this,stateOf(this),event);
    });
}
