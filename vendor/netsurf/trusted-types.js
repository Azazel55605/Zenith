/* Installed once per Window. Native slots preserve a value's type and payload
 * independently of author-defined prototypes and string conversion hooks. */
(function (global, brand, read, allowlist, required) {
    "use strict";
    var define = Object.defineProperty, create = Object.create, freeze = Object.freeze;
    var apply = Function.prototype.call.bind(Function.prototype.apply);
    var string = String, names = create(null), defaultPolicy = null;
    var methods = ["createHTML", "createScript", "createScriptURL"];
    var types = ["TrustedHTML", "TrustedScript", "TrustedScriptURL"];
    var prototypes = [], valid = /^[a-zA-Z0-9#=_\/@.%\-]+$/;
    var allowed = allowlist === null ? null : allowlist.split(/[\t ]+/);
    var has = Function.prototype.call.bind(Array.prototype.indexOf);
    function expose(object, key, value) {
        define(object, key, {value:value, enumerable:true, configurable:false});
    }
    function illegal() { throw new TypeError("Illegal constructor"); }
    function token(index, text) {
        var object = create(prototypes[index]);
        brand(object, index, text);
        return freeze(object);
    }
    function installType(index) {
        function TrustedValue() { illegal(); }
        var proto = TrustedValue.prototype;
        function toString() {
            var value = read(this, index);
            if (value === undefined) throw new TypeError("Incompatible trusted value");
            return value;
        }
        expose(proto, "toString", toString);
        expose(proto, "toJSON", toString);
        prototypes[index] = proto;
        expose(global, types[index], TrustedValue);
    }
    installType(0); installType(1); installType(2);
    function TrustedTypePolicyFactory() { illegal(); }
    function TrustedTypePolicy() { illegal(); }
    var factory = create(TrustedTypePolicyFactory.prototype);
    function createPolicy(name, options) {
        name = string(name);
        if (!valid.test(name) || (allowed !== null && has(allowed, name) < 0 && has(allowed, "*") < 0))
            throw new TypeError("Trusted Types policy name is disallowed");
        var callbacks = [], policy = create(TrustedTypePolicy.prototype);
        expose(policy, "name", name);
        for (var i=0; i<3; ++i) {
            var callback = options == null ? undefined : options[methods[i]];
            if (callback !== undefined && typeof callback !== "function") throw new TypeError("Expected a policy callback");
            callbacks[i] = callback;
        }
        function convert(index, args, fallback) {
            var callback = callbacks[index];
            if (callback === undefined) {
                if (fallback) return null;
                throw new TypeError("No callback for " + types[index]);
            }
            args[0] = string(args[0]);
            var result = apply(callback, undefined, args);
            if (fallback && result == null) return null;
            return token(index, result == null ? "" : string(result));
        }
        function method(index) {
            return function (input) {
                if (this !== policy || arguments.length === 0) throw new TypeError("Incompatible TrustedTypePolicy receiver");
                return convert(index, arguments, false);
            };
        }
        for (var j = 0; j < 3; ++j) expose(policy, methods[j], method(j));
        if (names[name] && (name === "default" || (allowed !== null && has(allowed, "'allow-duplicates'") < 0)))
            throw new TypeError("Duplicate Trusted Types policy");
        names[name] = true;
        if (name === "default") defaultPolicy = {policy:policy, convert:convert};
        return freeze(policy);
    }
    function attrType(tag, attr, ns, attrNS) {
        if (attrNS) return null;
        tag = string(tag).toLowerCase(); attr = string(attr).toLowerCase();
        if (attr.slice(0,2) === "on") return "TrustedScript";
        if (ns && ns !== "http://www.w3.org/1999/xhtml") return null;
        return tag === "script" && attr === "src" ? "TrustedScriptURL" :
               tag === "iframe" && attr === "srcdoc" ? "TrustedHTML" : null;
    }
    function propType(tag, prop, ns) {
        if (prop === "innerHTML" || prop === "outerHTML") return "TrustedHTML";
        if (ns && ns !== "http://www.w3.org/1999/xhtml") return null;
        tag = string(tag).toLowerCase();
        if (tag === "script" && (prop === "textContent" || prop === "innerText" || prop === "text")) return "TrustedScript";
        if (tag === "script" && prop === "src") return "TrustedScriptURL";
        return tag === "iframe" && prop === "srcdoc" ? "TrustedHTML" : null;
    }
    expose(factory, "createPolicy", createPolicy);
    expose(factory, "isHTML", function(value) { return read(value, 0) !== undefined; });
    expose(factory, "isScript", function(value) { return read(value, 1) !== undefined; });
    expose(factory, "isScriptURL", function(value) { return read(value, 2) !== undefined; });
    expose(factory, "getAttributeType", attrType);
    expose(factory, "getPropertyType", propType);
    expose(factory, "emptyHTML", token(0, ""));
    expose(factory, "emptyScript", token(1, ""));
    define(factory, "defaultPolicy", {enumerable:true, get:function(){ return defaultPolicy && defaultPolicy.policy; }});
    expose(global, "TrustedTypePolicy", TrustedTypePolicy);
    expose(global, "TrustedTypePolicyFactory", TrustedTypePolicyFactory);
    expose(global, "trustedTypes", freeze(factory));
    return function (value, type, sink) {
        var text = read(value, type);
        if (text !== undefined) return text;
        if (!required) return string(value);
        if (defaultPolicy) {
            var converted = defaultPolicy.convert(type, [value, types[type], sink], true);
            if (converted !== null) return read(converted, type);
        }
        throw new TypeError(sink + " requires " + types[type]);
    };
})
