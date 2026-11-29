"""Link the pinned core-js modules used in each script-enabled browser document."""
import hashlib
from pathlib import Path
import posixpath
import re
import sys
import tarfile

ARCHIVE_SHA256 = "2a7abc3121a44b75acdf02b9bdd7408e22633f70f422fc0bd5b9e00abb17bb31"
ENTRIES = (
    "es.math.fround", "es.symbol.iterator", "es.array.iterator", "es.string.iterator", "es.array.from",
    "es.map.constructor", "es.set.constructor", "es.weak-map.constructor", "es.reflect.construct", "es.array.includes",
    "es.object.entries", "es.object.values", "es.object.from-entries",
    "es.string.starts-with", "es.string.ends-with", "es.string.includes",
    "web.dom-exception.constructor", "web.atob", "web.btoa",
    "web.dom-collections.for-each", "web.dom-collections.iterator",
    "web.url-search-params.constructor", "web.url-search-params.delete",
    "web.url-search-params.has", "web.url-search-params.size",
    "web.url.constructor", "web.url.can-parse", "web.url.parse", "web.url.to-json",
    "web.structured-clone",
)
REQUIRE = re.compile(r"""(?<![\w.])require\((['"])([.][.]/(?:internals|modules)/[a-z0-9.-]+)\1\)""")


def bundle(archive):
    if hashlib.sha256(archive.read_bytes()).hexdigest() != ARCHIVE_SHA256:
        raise ValueError("core-js source archive checksum mismatch")
    with tarfile.open(archive, "r|gz") as source:
        files = {m.name.removeprefix("package/"): source.extractfile(m).read().decode("utf-8")
                 for m in source if m.isfile() and m.name.startswith(("package/internals/", "package/modules/"))}

    indices = {}
    modules = []

    def visit(name):
        if name in indices:
            return indices[name]
        index = indices[name] = len(modules)
        modules.append("")

        def require(match):
            other = posixpath.normpath(posixpath.join(posixpath.dirname(name), match[2] + ".js"))
            return f"load({visit(other)})"

        if name == "internals/get-built-in-node-module.js":
            # This target has no Node runtime or CommonJS environment.
            body = "module.exports = function () { return undefined; };"
        else:
            body = REQUIRE.sub(require, files[name])
        if re.search(r"""(?<![\w.])require\(\s*['"]""", body):
            raise ValueError(f"unresolved import in {name}")
        modules[index] = f"// {name}\nfunction (module, exports, load) {{\n{body}\n}}"
        return index

    entrypoints = [visit(f"modules/{entry}.js") for entry in ENTRIES]
    # The loader stays private to the document. Only the built-ins become globals.
    return ("(function (modules) {\n"
            "  var cache = Object.create(null);\n"
            "  function load(id) {\n"
            "    if (!cache[id]) {\n"
            "      var mod = cache[id] = {exports:{}};\n"
            "      modules[id](mod, mod.exports, load);\n"
            "    }\n"
            "    return cache[id].exports;\n"
            "  }\n" + "".join(f"  load({i});\n" for i in entrypoints) +
            "})([\n" + ",\n".join(modules) + "\n]);\n")


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(bundle(Path(sys.argv[1])), encoding="utf-8")
