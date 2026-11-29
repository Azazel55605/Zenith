/* Abort signals use the document event dispatcher and own their cancellation
 * state. An unobserved dependent can disappear while a source stays alive. */
(function (global) {
    "use strict";
    var states = new WeakMap(), controllers = new WeakMap();
    var token = {}, sequence = 0;
    var NativeEvent = global.Event, NativeException = global.DOMException;
    var schedule = Function.prototype.call.bind(global.setTimeout, global);
    var define = Object.defineProperty;
    function method(object, key, value) {
        define(object, key, {value:value, configurable:true, writable:true});
    }
    function state(signal) {
        var s = states.get(signal);
        if (!s) throw new TypeError("Invalid AbortSignal receiver");
        return s;
    }
    function controllerSignal(controller) {
        var signal = controllers.get(controller);
        if (!signal) throw new TypeError("Invalid AbortController receiver");
        return signal;
    }
    function detach(signal, s) {
        if (s.observed) s.sources.forEach(function (source) {
            var dependents = state(source).dependents, i = dependents.indexOf(signal);
            if (i >= 0) dependents.splice(i, 1);
        });
        s.observed = false;
    }
    function settle(signal, s, source) {
        detach(signal, s);
        s.reason = source.reason;
        s.order = source.order;
        s.sources = null;
    }
    function refresh(signal) {
        var s = state(signal), first;
        if (!s.order && s.sources) {
            s.sources.forEach(function (source) {
                var candidate = state(source);
                if (candidate.order && (!first || candidate.order < first.order)) first = candidate;
            });
            if (first) settle(signal, s, first);
        }
        return s;
    }
    function abort(signal, reason) {
        var s = state(signal);
        if (s.order) return;
        s.reason = reason === undefined ? new NativeException("The operation was aborted", "AbortError") : reason;
        s.order = ++sequence;
        var dependents = s.dependents.slice();
        dependents.forEach(function (dependent) {settle(dependent, state(dependent), s);});
        signal.dispatchEvent(new NativeEvent("abort"));
        dependents.forEach(function (dependent) {dependent.dispatchEvent(new NativeEvent("abort"));});
    }
    function AbortSignal(key) {
        if (key !== token) throw new TypeError("Illegal constructor");
        states.set(this, {target:global.document.createDocumentFragment(), listeners:[], dependents:[],
                          sources:null, observed:false, order:0, reason:undefined, handler:null});
    }
    var signalProto = AbortSignal.prototype = Object.create(global.EventTarget.prototype);
    method(signalProto, "constructor", AbortSignal);
    define(signalProto, "aborted", {configurable:true, enumerable:true, get:function () {return !!refresh(this).order;}});
    define(signalProto, "reason", {configurable:true, enumerable:true, get:function () {return refresh(this).reason;}});
    method(signalProto, "throwIfAborted", function () {
        var s = refresh(this);
        if (s.order) throw s.reason;
    });
    installTarget(signalProto, state, function (signal, s, type) {
        if (type !== "abort" || !s.sources || refresh(signal).order) return;
        var needed = s.listeners.some(function (listener) {return listener.type === "abort";});
        if (needed && !s.observed) {
            s.observed = true;
            s.sources.forEach(function (source) {state(source).dependents.push(signal);});
        } else if (!needed) detach(signal, s);
    });
    define(signalProto, "onabort", {configurable:true, enumerable:true,
        get:function () {var h=state(this).handler;return h ? h.fn : null;},
        set:function (fn) {
            var s = state(this), h = s.handler;
            if (typeof fn !== "function") {
                if (h) this.removeEventListener("abort", h.callback);
                s.handler = null;
            } else if (h) {
                h.fn = fn;
            } else {
                h = {fn:fn};
                h.callback = function (event) {return h.fn.call(this, event);};
                s.handler = h;
                this.addEventListener("abort", h.callback);
            }
        }
    });
    method(AbortSignal, "abort", function (reason) {
        var signal = new AbortSignal(token);
        abort(signal, reason);
        return signal;
    });
    method(AbortSignal, "any", function (signals) {
        if (!arguments.length || signals == null || typeof signals[Symbol.iterator] !== "function")
            throw new TypeError("Expected a sequence of signals");
        var list = Array.from(signals), sources = [], first;
        list.forEach(function (signal) {
            var s = refresh(signal);
            if (s.order && !first) first = s;
            if (!s.order) (s.sources || [signal]).forEach(function (source) {
                if (sources.indexOf(source) < 0) sources.push(source);
            });
        });
        var dependent = new AbortSignal(token), d = state(dependent);
        if (first) settle(dependent, d, first);
        else d.sources = sources;
        return dependent;
    });
    method(AbortSignal, "timeout", function (milliseconds) {
        var delay = Number(milliseconds);
        if (!arguments.length || !isFinite(delay) || delay < 0 || delay >= 18446744073709551616)
            throw new TypeError("Invalid AbortSignal timeout");
        var signal = new AbortSignal(token);
        function arm(remaining) {
            var part = Math.min(remaining, 0x7fffffff);
            schedule(function () {
                if (remaining > part) arm(remaining - part);
                else abort(signal, new NativeException("The operation timed out", "TimeoutError"));
            }, part);
        }
        arm(Math.floor(delay));
        return signal;
    });
    function AbortController() {
        if (!(this instanceof AbortController)) throw new TypeError("AbortController requires new");
        controllers.set(this, new AbortSignal(token));
    }
    define(AbortController.prototype, "signal", {configurable:true, enumerable:true,
        get:function () {return controllerSignal(this);}});
    method(AbortController.prototype, "abort", function (reason) {abort(controllerSignal(this), reason);});
    method(global, "AbortController", AbortController);
    method(global, "AbortSignal", AbortSignal);
})(this);
