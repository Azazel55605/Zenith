/* Promise reactions and thenable adoption use the same per-Window queue as
 * queueMicrotask. Native slots brand actual promises and do not keep them alive. */
(function (Promise, slots, enqueue) {
    "use strict";

    var define = Object.defineProperty;
    var apply = Function.prototype.call.bind(Function.prototype.apply);

    function method(target, name, value) {
        define(target, name, { value: value, configurable: true, writable: true });
    }
    define(Promise, "name", {value:"Promise", configurable:true});
    define(enqueue, "name", {value:"queueMicrotask", configurable:true});
    method(globalThis, "Promise", Promise);
    method(globalThis, "queueMicrotask", enqueue);

    function object(value) {
        return value !== null && (typeof value === "object" || typeof value === "function");
    }
    function capability(C) {
        var resolve, reject;
        var promise = new C(function (ok, fail) {
            if (resolve !== undefined || reject !== undefined) throw new TypeError("Promise executor called twice");
            resolve = ok;
            reject = fail;
        });
        if (typeof resolve !== "function" || typeof reject !== "function")
            throw new TypeError("Invalid promise constructor");
        return { promise: promise, resolve: resolve, reject: reject };
    }
    function react(action, state, value) {
        try {
            enqueue(function () {
                var handler = state === 1 ? action.ok : action.fail;
                if (typeof handler !== "function") {
                    (state === 1 ? action.next.resolve : action.next.reject)(value);
                    return;
                }
                var result;
                try { result = handler(value); }
                catch (e) { action.next.reject(e); return; }
                action.next.resolve(result);
            });
        } catch (error) { action.next.reject(error); }
    }
    function settle(state, status, value) {
        var actions = state.actions;
        state.status = status;
        state.value = value;
        state.actions = null;
        for (var i = 0; i < actions.length; i++) react(actions[i], status, value);
    }
    function resolving(promise, state) {
        var used = false;
        return {
            resolve: function (value) {
                if (used) return;
                used = true;
                if (promise === value) {
                    settle(state, 2, new TypeError("A promise cannot resolve to itself"));
                    return;
                }
                if (object(value)) {
                    var then;
                    try { then = value.then; }
                    catch (e) { settle(state, 2, e); return; }
                    if (typeof then === "function") {
                        try {
                            enqueue(function () {
                                var child = resolving(promise, state);
                                try { apply(then, value, [child.resolve, child.reject]); }
                                catch (e) { child.reject(e); }
                            });
                        } catch (error) { settle(state, 2, error); }
                        return;
                    }
                }
                settle(state, 1, value);
            },
            reject: function (reason) {
                if (used) return;
                used = true;
                settle(state, 2, reason);
            }
        };
    }
    function species(p) {
        var C = p.constructor;
        if (C === undefined) return Promise;
        if (!object(C)) throw new TypeError("Invalid promise constructor");
        if (typeof Symbol === "function" && Symbol.species) {
            C = C[Symbol.species];
            if (C == null) return Promise;
            if (typeof C !== "function") throw new TypeError("Invalid promise species");
            return C;
        }
        return Promise;
    }
    function resolveAs(C, value) {
        if (!object(C)) throw new TypeError("Invalid promise constructor");
        if (slots(value) && value.constructor === C) return value;
        var next = capability(C);
        next.resolve(value);
        return next.promise;
    }

    /* Array and string iterators may be absent on this Duktape build. */
    function each(iterable, visit) {
        var name = typeof Symbol === "function" && Symbol.iterator;
        if (iterable == null) throw new TypeError("Expected an iterable");
        var iterFn = name ? iterable[name] : undefined;
        if (iterFn === undefined && (Array.isArray(iterable) || typeof iterable === "string")) {
            for (var i = 0; i < iterable.length; i++) {
                var entry = iterable[i];
                if (typeof iterable === "string" && entry.charCodeAt(0) >= 0xd800 &&
                    entry.charCodeAt(0) <= 0xdbff && iterable.charCodeAt(i + 1) >= 0xdc00 &&
                    iterable.charCodeAt(i + 1) <= 0xdfff) entry += iterable[++i];
                visit(entry);
            }
            return;
        }
        if (typeof iterFn !== "function") throw new TypeError("Expected an iterable");
        var iter = apply(iterFn, iterable, []);
        if (!object(iter)) throw new TypeError("Invalid iterator");
        var next = iter.next;
        while (true) {
            var step = apply(next, iter, []);
            if (!object(step)) throw new TypeError("Invalid iterator result");
            if (step.done) return;
            var value = step.value;
            try { visit(value); }
            catch (e) {
                try {
                    if (typeof iter.return === "function") iter.return();
                } finally { throw e; }
            }
        }
    }

    var aggregate = globalThis.AggregateError;
    if (!aggregate) {
        aggregate = function AggregateError(errors, message) {
            var error = new Error(message);
            Object.setPrototypeOf(error, aggregate.prototype);
            var values = [];
            each(errors, function (value) { values.push(value); });
            method(error, "errors", values);
            return error;
        };
        aggregate.prototype = Object.create(Error.prototype);
        method(aggregate.prototype, "name", "AggregateError");
        method(aggregate.prototype, "constructor", aggregate);
        method(globalThis, "AggregateError", aggregate);
    }
    function combine(C, iterable, mode) {
        var cap = capability(C);
        var values = [], remaining = 1;
        function finish() {
            if (--remaining) return;
            if (mode === "any") cap.reject(new aggregate(values, "All promises were rejected"));
            else if (mode !== "race") cap.resolve(values);
        }
        try {
            var convert = C.resolve;
            if (typeof convert !== "function") throw new TypeError("Invalid resolve method");
            each(iterable, function (item) {
                var index = values.length;
                values[index] = undefined;
                remaining++;
                var converted = apply(convert, C, [item]);
                var used = false;
                converted.then(function (value) {
                    if (used) return;
                    used = true;
                    if (mode === "any" || mode === "race") cap.resolve(value);
                    else {
                        values[index] = mode === "settled" ? {status:"fulfilled", value:value} : value;
                        finish();
                    }
                }, function (reason) {
                    if (used) return;
                    used = true;
                    if (mode === "race" || mode === "all") cap.reject(reason);
                    else {
                        values[index] = mode === "settled" ? {status:"rejected", reason:reason} : reason;
                        finish();
                    }
                });
            });
            finish();
        } catch (e) { cap.reject(e); }
        return cap.promise;
    }

    var proto = {};
    define(Promise, "prototype", {value:proto});
    method(proto, "constructor", Promise);
    if (typeof Symbol === "function") {
        if (Symbol.species) define(Promise, Symbol.species, {get:function () { return this; }, configurable:true});
        if (Symbol.toStringTag) define(proto, Symbol.toStringTag, {value:"Promise", configurable:true});
    }
    method(proto, "then", function then(ok, fail) {
        var state = slots(this);
        if (!state) throw new TypeError("Expected a Promise");
        var next = capability(species(this));
        var action = {ok:ok, fail:fail, next:next};
        if (state.status) react(action, state.status, state.value);
        else state.actions[state.actions.length] = action;
        return next.promise;
    });
    method(proto, "catch", function (fail) { return this.then(undefined, fail); });
    method(proto, "finally", function (finish) {
        var C = species(this);
        if (typeof finish !== "function") return this.then(finish, finish);
        return this.then(function (value) {
            return resolveAs(C, finish()).then(function () { return value; });
        }, function (reason) {
            return resolveAs(C, finish()).then(function () { throw reason; });
        });
    });
    method(Promise, "resolve", function resolve(value) { return resolveAs(this, value); });
    method(Promise, "reject", function reject(reason) {
        var next = capability(this);
        next.reject(reason);
        return next.promise;
    });
    method(Promise, "all", function all(values) { return combine(this, values, "all"); });
    method(Promise, "race", function race(values) { return combine(this, values, "race"); });
    method(Promise, "allSettled", function allSettled(values) { return combine(this, values, "settled"); });
    method(Promise, "any", function any(values) { return combine(this, values, "any"); });
    method(Promise, "withResolvers", function withResolvers() { return capability(this); });

    return function initialise(promise, state, executor) {
        state.actions = [];
        state.status = 0;
        var pair = resolving(promise, state);
        try { executor(pair.resolve, pair.reject); }
        catch (e) { pair.reject(e); }
    };
})
