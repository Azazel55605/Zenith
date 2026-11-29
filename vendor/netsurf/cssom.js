/* CSSOM serialization of a CSS identifier, including leading digits. */
(function (css) {
    "use strict";
    Object.defineProperty(css, "escape", {writable:true, enumerable:true, configurable:true,
        value:function (value) {
            if (!arguments.length) throw new TypeError("Identifier required");
            var input = String(value), escaped = "";
            for (var i=0; i<input.length; i++) {
                var ch = input.charCodeAt(i);
                if (ch === 0) {
                    escaped += "\uFFFD";
                } else if (ch <= 31 || ch === 127 ||
                           (ch >= 48 && ch <= 57 && (i === 0 || (i === 1 && input[0] === "-")))) {
                    escaped += "\\" + ch.toString(16) + " ";
                } else if ((ch === 45 && input.length > 1) || ch === 95 || ch >= 128 ||
                           (ch >= 48 && ch <= 57) || (ch >= 65 && ch <= 90) || (ch >= 97 && ch <= 122)) {
                    escaped += input[i];
                } else {
                    escaped += "\\" + input[i];
                }
            }
            return escaped;
        }});
}(this.CSS));

/* Script-created CSS events use the document event dispatcher, with the
 * WebIDL fields used by transition and animation listeners. */
(function (window) {
    "use strict";
    var NativeEvent = window.Event, define = Object.defineProperty;
    function install(name, field) {
        var values = new WeakMap();
        function CssEvent(type, init) {
            if (!(this instanceof CssEvent) || !arguments.length) throw new TypeError("An event type is required");
            if (init != null && typeof init !== "object" && typeof init !== "function")
                throw new TypeError("Expected an event dictionary");
            init = init || {};
            var event = new NativeEvent(type, init);
            var seconds = Math.fround(init.elapsedTime === undefined ? 0 : Number(init.elapsedTime));
            if (!isFinite(seconds)) throw new TypeError("elapsedTime must be finite");
            var fields = {elapsedTime:seconds, pseudoElement:init.pseudoElement === undefined ? "" : String(init.pseudoElement)};
            fields[field] = init[field] === undefined ? "" : String(init[field]);
            Object.setPrototypeOf(event, CssEvent.prototype);
            values.set(event, fields);
            return event;
        }
        define(CssEvent, "name", {value:name, configurable:true});
        CssEvent.prototype = Object.create(NativeEvent.prototype);
        define(CssEvent.prototype, "constructor", {value:CssEvent, writable:true, configurable:true});
        [field, "elapsedTime", "pseudoElement"].forEach(function (key) {
            define(CssEvent.prototype, key, {enumerable:true, configurable:true, get:function () {
                var fields = values.get(this);
                if (!fields) throw new TypeError("Invalid event receiver");
                return fields[key];
            }});
        });
        define(window, name, {value:CssEvent, writable:true, configurable:true});
    }
    install("AnimationEvent", "animationName");
    install("TransitionEvent", "propertyName");
}(this));
