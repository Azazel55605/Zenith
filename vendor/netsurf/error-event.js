/* HTML ErrorEvent. The Event wrapper retains its native dispatch state. */
(function (window) {
    "use strict";
    var NativeEvent = window.Event, values = new WeakMap();
    function ErrorEvent(type, init) {
        if (!(this instanceof ErrorEvent) || !arguments.length) throw new TypeError("An event type is required");
        if (init != null && typeof init !== "object" && typeof init !== "function")
            throw new TypeError("Expected an event dictionary");
        init = init || {};
        var event = new NativeEvent(type, init);
        var colno = init.colno, error = init.error, filename = init.filename;
        var lineno = init.lineno, message = init.message;
        values.set(event, {
            colno: colno >>> 0,
            error: error === undefined ? null : error,
            filename: filename === undefined ? "" : String(filename),
            lineno: lineno >>> 0,
            message: message === undefined ? "" : String(message)
        });
        Object.setPrototypeOf(event, ErrorEvent.prototype);
        return event;
    }
    ErrorEvent.prototype = Object.create(NativeEvent.prototype);
    Object.defineProperty(ErrorEvent.prototype, "constructor", {value:ErrorEvent, configurable:true, writable:true});
    ["message", "filename", "lineno", "colno", "error"].forEach(function (key) {
        Object.defineProperty(ErrorEvent.prototype, key, {configurable:true, enumerable:true, get:function () {
            var details = values.get(this);
            if (!details) throw new TypeError("Invalid ErrorEvent receiver");
            return details[key];
        }});
    });
    Object.defineProperty(window, "ErrorEvent", {value:ErrorEvent, configurable:true, writable:true});
}(this));
