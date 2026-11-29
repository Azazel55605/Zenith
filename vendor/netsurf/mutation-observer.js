/* Per-document observer registrations. LibDOM reports actual tree changes;
 * the existing microtask queue delivers records after the caller returns. */
(function installComponents(setMutationMask, setCollector, treeRevision) {
    var win = this;
    var define = Object.defineProperty, freeze = Object.freeze;
    var get = Object.getOwnPropertyDescriptor;
    var parentOf = get(Node.prototype, "parentNode").get;
    var typeOfNode = get(Node.prototype, "nodeType").get;
    var enqueue = win.queueMicrotask;
    var observers = [], waiting = [];
    var scheduled = false;
    var states = new Map();
    var child = 1, attributes = 2, character = 4;

    // Remember names, never nodes. Registrations for absent names need no
    // upgrade reactions while the tree and its import links are unchanged.
    var visibleNames = null, indexedRevision = -1, registryHasImports = false;
    function walkRegistryCandidates(walk, internals, root, pending, options) {
        var revision = treeRevision(), i;
        if (revision >= 0 && !registryHasImports && visibleNames && indexedRevision === revision) {
            for (i = 0; i < pending.length; i++) {
                if (visibleNames[pending[i]]) break;
            }
            if (i === pending.length) return;
        }
        var names = Object.create(null);
        walk(internals, root, {upgrade: function(element) {
            var name = element.localName;
            if (name && name.indexOf("-") >= 0) names[name] = true;
            options.upgrade(element);
        }});
        // Import documents can change independently of this document.
        visibleNames = registryHasImports ? null : names;
        indexedRevision = revision;
    }

    function nodes(node) {
        var list = node ? [node] : [];
        define(list, "item", {value: function(i) { return this[i >>> 0] || null; }});
        return freeze(list);
    }
    var empty = nodes(null);
    function includesNode(root, target, subtree) {
        for (var n = target; n; n = parentOf.call(n)) {
            if (n === root) return true;
            if (!subtree) break;
        }
        return false;
    }
    function stateFor(observer) {
        var index = observers.indexOf(observer);
        return index < 0 ? null : states.get(observer);
    }
    function updateMask() {
        var mask = 0;
        observers.forEach(function(observer) {
            states.get(observer).registrations.forEach(function(r) {
                mask |= r.mask;
                if (r.subtree) mask |= child; // retain observations on removed descendants until delivery
            });
        });
        setMutationMask(mask);
    }
    function deliver() {
        scheduled = false;
        var pending = waiting;
        waiting = [];
        pending.forEach(function(observer) {
            var s = stateFor(observer);
            if (!s) return;
            s.transient = [];
            var records = s.records;
            s.records = [];
            if (records.length) {
                try { s.callback.call(observer, records, observer); }
                catch (error) { if (win.console) win.console.error(error); }
            }
        });
    }
    function notify(observer) {
        if (waiting.indexOf(observer) < 0) waiting.push(observer);
        if (!scheduled) { scheduled = true; enqueue(deliver); }
    }
    function collect(kind, target, changed, prev, next, attr, ns, old, removed) {
        observers.forEach(function(observer) {
            var s = states.get(observer), interested = false, wantOld = false;
            var regs = s.registrations.concat(s.transient);
            regs.forEach(function(r) {
                if (!includesNode(r.target, target, r.subtree)) return;
                if (removed && r.subtree) {
                    var present = s.transient.some(function(t) {return t.target === changed && t.source === r.source;});
                    if (!present) {
                        var t = Object.create(r);
                        t.target = changed;
                        s.transient.push(t);
                        notify(observer);
                    }
                }
                if (!(r.mask & kind)) return;
                if (kind === attributes && r.filter && (ns !== null || r.filter.indexOf(attr) < 0)) return;
                interested = true;
                wantOld = wantOld || (kind === attributes ? r.attributeOldValue : r.characterDataOldValue);
            });
            if (!interested) return;
            var record = Object.create(MutationRecord.prototype);
            record.type = kind === child ? "childList" : kind === attributes ? "attributes" : "characterData";
            record.target = target;
            record.addedNodes = kind === child && !removed ? nodes(changed) : empty;
            record.removedNodes = removed ? nodes(changed) : empty;
            record.previousSibling = prev;
            record.nextSibling = next;
            record.attributeName = attr;
            record.attributeNamespace = ns;
            record.oldValue = wantOld ? old : null;
            s.records.push(freeze(record));
            notify(observer);
        });
    }
    function MutationRecord() { throw new TypeError("Illegal constructor"); }
    function MutationObserver(callback) {
        if (!(this instanceof MutationObserver) || typeof callback !== "function")
            throw new TypeError("MutationObserver requires a callback");
        // Keep the callback on the receiver. Only an observing instance is rooted
        // by the document, and disconnect releases every registration and record.
        define(this, callbackKey, {value: callback});
    }
    var callbackKey = Symbol("observer callback");
    function validate(observer) {
        if (!Object.prototype.hasOwnProperty.call(observer, callbackKey)) throw new TypeError("Invalid observer");
    }
    MutationObserver.prototype.observe = function(target, options) {
        validate(this);
        typeOfNode.call(target);
        if (!options || typeof options !== "object") throw new TypeError("Missing observer options");
        var filter = options.attributeFilter === undefined ? null : Array.from(options.attributeFilter, String);
        var attrs = options.attributes === undefined ? (filter !== null || options.attributeOldValue !== undefined) : !!options.attributes;
        var text = options.characterData === undefined ? options.characterDataOldValue !== undefined : !!options.characterData;
        var mask = (options.childList ? child : 0) | (attrs ? attributes : 0) | (text ? character : 0);
        if (!mask || (!attrs && (filter || options.attributeOldValue)) || (!text && options.characterDataOldValue))
            throw new TypeError("Inconsistent observer options");
        var s = states.get(this);
        if (!s) {
            s = {callback:this[callbackKey], registrations:[], transient:[], records:[]};
            states.set(this, s);
            observers.push(this);
        }
        s.registrations = s.registrations.filter(function(r) {return r.target !== target;});
        s.transient = s.transient.filter(function(r) {return r.source !== target;});
        s.registrations.push({target:target, source:target, mask:mask, subtree:!!options.subtree,
            attributeOldValue:!!options.attributeOldValue, characterDataOldValue:!!options.characterDataOldValue, filter:filter});
        updateMask();
    };
    MutationObserver.prototype.takeRecords = function() {
        validate(this);
        var s = states.get(this);
        if (!s) return [];
        var records = s.records;
        s.records = [];
        return records;
    };
    MutationObserver.prototype.disconnect = function() {
        validate(this);
        var i = observers.indexOf(this);
        if (i < 0) return;
        observers.splice(i, 1);
        i = waiting.indexOf(this);
        if (i >= 0) waiting.splice(i, 1);
        states.delete(this);
        updateMask();
    };
    setCollector(collect);
    define(win, "MutationRecord", {value:MutationRecord, writable:true, configurable:true});
    define(win, "MutationObserver", {value:MutationObserver, writable:true, configurable:true});
    define(win, "customElements", {configurable:true, get:function() {
        delete win.customElements;
        (function() { /* CUSTOM_ELEMENT_REGISTRY */ }).call(win);
        return win.customElements;
    }});
})
