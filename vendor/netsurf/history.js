/* Same-document navigation uses the native window's history entries. Serialize
 * cloned data so changing realms never retains another document's JS objects. */
(function (global) {
    "use strict";
    var api = global.__nebulaHistory;
    delete global.__nebulaHistory;
    var define = Object.defineProperty, clone = global.structuredClone;
    var NativeEvent = global.Event, Exception = global.DOMException;
    var stringify = JSON.stringify, parse = JSON.parse;
    var kinds = Object.prototype.toString, schedule = Function.prototype.call.bind(global.setTimeout, global);
    var typed = {};
    ["Int8Array","Uint8Array","Uint8ClampedArray","Int16Array","Uint16Array","Int32Array","Uint32Array",
     "Float32Array","Float64Array","DataView"].forEach(function (name) {typed[name] = global[name];});
    function invalid() {throw new Exception("Unsupported or oversized history state", "DataCloneError");}
    function encode(value) {
        // The platform clone rejects functions, DOM objects and other uncloneable input.
        value = clone(value);
        var ids = new Map(), records = [];
        function put(v) {
            if (v === null || typeof v === "string" || typeof v === "boolean") return v;
            if (v === undefined) return ["u"];
            if (typeof v === "number") return isFinite(v) && !(v === 0 && 1/v < 0) ? v :
                ["n",v !== v ? "NaN" : v === 0 ? "-0" : String(v)];
            if (typeof v !== "object") return invalid();
            if (ids.has(v)) return ["r",ids.get(v)];
            if (records.length >= 4096) return invalid();
            var id = records.length, type = kinds.call(v).slice(8,-1), r=[type], entries=[];
            ids.set(v,id);records.push(r);
            if (type === "Array" || type === "Object") {
                r.push(type === "Array" ? v.length : 0,entries);
                Object.keys(v).forEach(function (k) {entries.push([k,put(v[k])]);});
            } else if (type === "Date") r.push(put(v.getTime()));
            else if (type === "RegExp") r.push(v.source,v.flags || "");
            else if (type === "Map") {r.push(entries);v.forEach(function (x,k) {entries.push([put(k),put(x)]);});}
            else if (type === "Set") {r.push(entries);v.forEach(function (x) {entries.push(put(x));});}
            else if (type === "ArrayBuffer") {
                var data=new Uint8Array(v);
                if(data.length>32768) return invalid();
                var digits="0123456789abcdef", hex="";
                for(var j=0;j<data.length;++j) hex+=digits.charAt(data[j]>>>4)+digits.charAt(data[j]&15);
                r.push(hex);
            } else if (Object.prototype.hasOwnProperty.call(typed,type) && typed[type]) {
                r.push(put(v.buffer),v.byteOffset,type === "DataView" ? v.byteLength : v.length);
            } else return invalid();
            return ["r",id];
        }
        var result=stringify([put(value),records]);
        if(result.length>65536) return invalid();
        return result;
    }
    function decode(text) {
        if (!text) return null;
        var envelope=parse(text), records=envelope[1], output=[];
        function get(value) {
            if (!Array.isArray(value)) return value;
            if (value[0] === "u") return undefined;
            if (value[0] === "n") return Number(value[1]);
            var i=value[1], r=records[i], type=r[0], o;
            if (i in output) return output[i];
            if (type === "Array" || type === "Object") {
                o=type==="Array" ? new Array(r[1]) : {};
                output[i]=o;
                r[2].forEach(function (pair) {define(o,pair[0],{value:get(pair[1]),enumerable:true,configurable:true,writable:true});});
            } else if (type === "Map" || type === "Set") {
                o=type==="Map" ? new Map() : new Set();
                output[i]=o;
                r[1].forEach(function (entry) {if (type==="Map") o.set(get(entry[0]),get(entry[1]));else o.add(get(entry));});
            } else if (type==="Date") o=new Date(get(r[1]));
            else if (type==="RegExp") o=new RegExp(r[1],r[2]);
            else if (type==="ArrayBuffer") {
                var data=new Uint8Array(r[1].length/2);
                for(var j=0;j<data.length;++j) data[j]=parseInt(r[1].substr(j*2,2),16);
                o=data.buffer;
            } else o=new typed[type](get(r[1]),r[2],r[3]);
            output[i]=o;return o;
        }
        return get(envelope[0]);
    }
    function method(object,key,value) {define(object,key,{value:value,writable:true,configurable:true});}
    function PopStateEvent(type,options) {
        if (!(this instanceof PopStateEvent) || !arguments.length) throw TypeError("Invalid PopStateEvent construction");
        var ev=new NativeEvent(type,options);Object.setPrototypeOf(ev,PopStateEvent.prototype);
        define(ev,"state",{value:options && "state" in options ? options.state : null,enumerable:true});
        return ev;
    }
    PopStateEvent.prototype=Object.create(NativeEvent.prototype);
    method(PopStateEvent.prototype,"constructor",PopStateEvent);
    method(global,"PopStateEvent",PopStateEvent);
    function History() {throw new TypeError("Illegal constructor");}
    var proto=History.prototype;
    method(global,"History",History);
    var history=Object.create(proto);
    function brand(self) {if(self!==history) throw new TypeError("Invalid History receiver");}
    var previousText,previousState;
    function readState() {
        var text=api(0);
        if(text!==previousText){previousText=text;previousState=decode(text);}
        return previousState;
    }
    function write(replace,object,title,url) {
        var text=encode(object), target=url == null ? null : String(url);
        var result=api(replace?2:1,text,target === "" ? null : target);
        if(result==="security") throw new Exception("History URL or document is ineligible","SecurityError");
        if(result!=="ok") throw new Exception("The history entry exceeds the available storage","QuotaExceededError");
        previousText=undefined;
    }
    [["pushState",false],["replaceState",true]].forEach(function (row) {
        method(proto,row[0],function(object,title,url) {
            brand(this);if(arguments.length<2) throw new TypeError("State and title are required");
            write(row[1],object,title,url);
        });
    });
    define(proto,"length",{configurable:true,enumerable:true,get:function(){brand(this);return api(3);}});
    define(proto,"state",{configurable:true,enumerable:true,get:function(){brand(this);return readState();}});
    function traverse(delta) {schedule(function(){api(4,delta);},0);}
    method(proto,"back",function(){brand(this);traverse(-1);});
    method(proto,"forward",function(){brand(this);traverse(1);});
    method(proto,"go",function(delta){brand(this);traverse(Number(delta)|0);});
    define(global,"history",{configurable:true,enumerable:true,get:function(){return history;}});
    var onpop=null;
    function callHandler(e){return onpop && onpop.call(global,e);}
    define(global,"onpopstate",{enumerable:true,configurable:true,get:function(){return onpop;},
        set:function(next){
            next=typeof next==="function" ? next : null;
            if(!onpop && next) global.addEventListener("popstate",callHandler);
            if(onpop && !next) global.removeEventListener("popstate",callHandler);
            onpop=next;
        }});
    api(5,function(event){
        previousText=undefined;
        Object.setPrototypeOf(event,PopStateEvent.prototype);
        define(event,"state",{value:readState(),enumerable:true});
    });
})(this);
