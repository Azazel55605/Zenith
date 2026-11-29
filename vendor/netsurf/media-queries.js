/* Each MediaQueryList evaluates against the owning browsing context's CSS
 * viewport. Only lists with change listeners need strong references. */
(function (global) {
    "use strict";
    var evaluate = global.__nebulaMediaMatches;
    delete global.__nebulaMediaMatches;
    var doc = global.document, states = new WeakMap(), watched = [];
    var secret = {}, Event = global.Event;
    var add = Function.prototype.call.bind(global.addEventListener, global);
    var remove = Function.prototype.call.bind(global.removeEventListener, global);
    var define = Object.defineProperty, setPrototype = Object.setPrototypeOf;

    function method(object, key, value) {
        define(object, key, {value:value, configurable:true, writable:true});
    }
    function stateOf(list) {
        var state = states.get(list);
        if (!state) throw new TypeError("Invalid MediaQueryList receiver");
        return state;
    }
    function MediaQueryListEvent(type, init) {
        if (!(this instanceof MediaQueryListEvent) || !arguments.length) throw new TypeError("Invalid MediaQueryListEvent construction");
        init = init || {};
        var event = new Event(type, init);
        setPrototype(event, MediaQueryListEvent.prototype);
        define(event, "media", {value:init.media === undefined ? "" : String(init.media), enumerable:true});
        define(event, "matches", {value:!!init.matches, enumerable:true});
        return event;
    }
    MediaQueryListEvent.prototype = Object.create(Event.prototype);
    method(MediaQueryListEvent.prototype, "constructor", MediaQueryListEvent);
    function MediaQueryList(key, query) {
        if (key !== secret) throw new TypeError("Illegal constructor");
        states.set(this, {query:query, previous:evaluate(query), target:doc.createDocumentFragment(),
                          handler:null, listeners:[]});
    }
    MediaQueryList.prototype = Object.create(global.EventTarget.prototype);
    var prototype = MediaQueryList.prototype;
    method(prototype, "constructor", MediaQueryList);
    define(prototype, "media", {get:function () {return stateOf(this).query;}, enumerable:true, configurable:true});
    define(prototype, "matches", {get:function () {return evaluate(stateOf(this).query);}, enumerable:true, configurable:true});
    installTarget(prototype, stateOf, function (list, state, type) {
        if (type !== "change") return;
        var index = watched.indexOf(list);
        var active = state.listeners.some(function (record) {return record.type === "change";});
        if (index < 0 && active) {
            state.previous = evaluate(state.query);
            if (!watched.length) add("resize", refresh, false);
            watched.push(list);
        } else if (index >= 0 && !active) {
            watched.splice(index, 1);
            if (!watched.length) remove("resize", refresh, false);
        }
    });
    method(prototype, "addListener", function (fn) {this.addEventListener("change", fn);});
    method(prototype, "removeListener", function (fn) {this.removeEventListener("change", fn);});
    define(prototype, "onchange", {get:function () {return stateOf(this).handler;}, set:function (fn) {
        var s = stateOf(this);
        if (s.handler) this.removeEventListener("change", s.handler);
        s.handler = typeof fn === "function" ? fn : null;
        if (s.handler) this.addEventListener("change", fn);
    }, enumerable:true, configurable:true});
    function refresh() {
        var lists = watched.slice();
        for (var i=0; i<lists.length; i++) {
            var list = lists[i], s = stateOf(list), matches = evaluate(s.query);
            if (matches === s.previous) continue;
            s.previous = matches;
            list.dispatchEvent(new MediaQueryListEvent("change", {matches:matches, media:s.query}));
        }
    }
    method(global, "matchMedia", function (query) {
        if (!arguments.length) throw new TypeError("Media query required");
        return new MediaQueryList(secret, String(query).trim());
    });
    method(global, "MediaQueryList", MediaQueryList);
    method(global, "MediaQueryListEvent", MediaQueryListEvent);
}(this));
