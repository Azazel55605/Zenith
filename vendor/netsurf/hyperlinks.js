/* HTMLHyperlinkElementUtils for the native anchor and image-map area elements.
 * Parse the reflected DOM attribute in the element's own document. Writing URL
 * components changes the attribute without starting a navigation or a fetch. */
(function (win) {
    "use strict";
    var URL = win.URL;
    var get = Element.prototype.getAttribute, set = Element.prototype.setAttribute;
    var base = Object.getOwnPropertyDescriptor(Node.prototype, "baseURI").get;
    var hasPrototype = Object.prototype.isPrototypeOf;
    function install(proto) {
        function attribute(element) {
            if (!hasPrototype.call(proto, element)) throw TypeError("Expected a hyperlink element");
            return get.call(element, "href");
        }
        function parsed(element, value) {
            if (value === null) return null;
            try { return new URL(value, base.call(element)); }
            catch (error) { return null; }
        }
        function href() {
            var value = attribute(this), url = parsed(this, value);
            return url ? url.href : (value === null ? "" : value);
        }
        Object.defineProperty(proto, "href", {configurable:true, enumerable:true, get:href,
            set:function(value) {
                if (!hasPrototype.call(proto, this)) throw TypeError("Expected a hyperlink element");
                set.call(this, "href", value);
            }});
        ["origin","protocol","username","password","host","hostname","port","pathname","search","hash"].forEach(function (key) {
            var descriptor = {configurable:true, enumerable:true, get:function () {
                var url = parsed(this, attribute(this));
                return url ? url[key] : (key === "protocol" ? ":" : "");
            }};
            if (key !== "origin") descriptor.set = function (value) {
                var url = parsed(this, attribute(this));
                if (url) {
                    url[key] = value;
                    set.call(this, "href", url.href);
                }
            };
            Object.defineProperty(proto, key, descriptor);
        });
        Object.defineProperty(proto, "toString",
            {value:href, writable:true, configurable:true, enumerable:true});
    }
    install(win.HTMLAnchorElement.prototype);
    install(win.HTMLAreaElement.prototype);
})(this);
