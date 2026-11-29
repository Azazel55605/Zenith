/* Entangled ports in one document. The document's task queue schedules
 * delivery and the existing DOM dispatcher invokes EventTarget listeners. */
(function installChannels(global) {
    "use strict";
    var define = Object.defineProperty, create = Object.create;
    var setPrototype = Object.setPrototypeOf, freeze = Object.freeze;
    var clone = global.structuredClone, doc = global.document;
    var schedule = Function.prototype.call.bind(global.setTimeout, global);
    var NativeEvent = global.Event, DOMException = global.DOMException;
    var ports = new WeakMap(), empty = freeze([]);
    var secret = {};

    function method(object, key, value) {
        define(object, key, {value:value, configurable:true, writable:true});
    }
    function getter(object, key, get, set) {
        define(object, key, {get:get, set:set, enumerable:true, configurable:true});
    }
    function portState(port) {
        var state = ports.get(port);
        if (!state) throw new TypeError("Invalid MessagePort receiver");
        return state;
    }
    function MessageEvent(type, init) {
        if (!(this instanceof MessageEvent) || !arguments.length) throw new TypeError("Invalid MessageEvent construction");
        init = init || {};
        var event = new NativeEvent(type, init);
        setPrototype(event, MessageEvent.prototype);
        define(event, "data", {value:init.data === undefined ? null : init.data, enumerable:true});
        define(event, "origin", {value:String(init.origin || ""), enumerable:true});
        define(event, "lastEventId", {value:String(init.lastEventId || ""), enumerable:true});
        define(event, "source", {value:init.source || null, enumerable:true});
        define(event, "ports", {value:init.ports ? freeze(Array.from(init.ports)) : empty, enumerable:true});
        return event;
    }
    MessageEvent.prototype = create(NativeEvent.prototype);
    method(MessageEvent.prototype, "constructor", MessageEvent);

    function schedulePort(port, state) {
        if (!state.started || state.pending || state.closed || !state.queue.length) return;
        state.pending = true;
        schedule(function () {
            state.pending = false;
            if (state.closed || !state.queue.length) return;
            var event = new MessageEvent("message", {data:state.queue.shift()});
            try {
                port.dispatchEvent(event);
            } finally {
                schedulePort(port, state);
            }
        }, 0);
    }

    function MessagePort(token) {
        if (token !== secret) throw new TypeError("Illegal constructor");
        ports.set(this, {target:doc.createDocumentFragment(), listeners:[], queue:[], peer:null,
                         started:false, pending:false, closed:false, handler:null});
    }
    MessagePort.prototype = create(global.EventTarget.prototype);
    method(MessagePort.prototype, "constructor", MessagePort);
    method(MessagePort.prototype, "start", function () {
        var s = portState(this);
        s.started = true;
        schedulePort(this, s);
    });
    method(MessagePort.prototype, "close", function () {
        var s = portState(this);
        s.closed = true;
        s.queue.length = 0;
        if (s.peer) portState(s.peer).peer = null;
        s.peer = null;
    });
    method(MessagePort.prototype, "postMessage", function (value, options) {
        var s = portState(this);
        if (!arguments.length) throw new TypeError("Message data required");
        var transfer = options && (Array.isArray(options) ? options : options.transfer);
        if (transfer && Array.from(transfer).length)
            throw new DOMException("Transfer across ports is unavailable", "DataCloneError");
        var payload = clone(value);
        if (!s.peer) return;
        var peer = portState(s.peer);
        if (peer.queue.length >= 1024) throw new DOMException("Message queue is full", "QuotaExceededError");
        peer.queue.push(payload);
        schedulePort(s.peer, peer);
    });

    installTarget(MessagePort.prototype, portState);
    getter(MessagePort.prototype, "onmessage", function () {return portState(this).handler;}, function (listener) {
        var s = portState(this);
        if (s.handler) this.removeEventListener("message",s.handler);
        s.handler = typeof listener==="function" ? listener : null;
        if (s.handler) {
            this.addEventListener("message",s.handler);
            this.start();
        }
    });

    function MessageChannel() {
        if (!(this instanceof MessageChannel)) throw new TypeError("Illegal constructor");
        var first = new MessagePort(secret), second = new MessagePort(secret);
        portState(first).peer = second;
        portState(second).peer = first;
        define(this,"port1",{value:first, enumerable:true});
        define(this,"port2",{value:second, enumerable:true});
    }
    method(global,"MessageEvent",MessageEvent);
    method(global,"MessagePort",MessagePort);
    method(global,"MessageChannel",MessageChannel);
}(this));
