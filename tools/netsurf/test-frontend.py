#!/usr/bin/env python3
"""Check the native frontend's input and raster callbacks against NetSurf 3.11."""
from pathlib import Path
import argparse
import base64
import os
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def jpeg_cases(destination):
    images = ROOT / "tests/Zenith.Tests/Fixtures/images"
    baseline = (images / "quads-444.jpg").read_bytes()
    oversized = bytearray(baseline)
    # SOF0 stores the big-endian height and width after its precision field.
    size = baseline.index(b"\xff\xc0") + 5
    oversized[size:size + 4] = bytes.fromhex("1000 1000")
    samples = [("baseline", baseline), ("progressive", (images / "prog-420.jpg").read_bytes()),
               ("gray", (images / "prog-grey.jpg").read_bytes()), ("truncated", baseline[:-2]),
               ("oversized", oversized)]
    with destination.open("w") as out:
        for name, data in samples:
            out.write(name + " data:image/jpeg;base64," + base64.b64encode(data).decode("ascii") + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--core", type=Path, default=ROOT / "obj/netsurf-core")
    parser.add_argument("--sdk", type=Path, default=ROOT / "obj/netsurf-sdk")
    parser.add_argument("--mdn-responsive-page", type=Path, help="also test a local copy of MDN’s learn/media-queries/grid.html")
    parser.add_argument("--simplecss-stylesheet", type=Path, help="also test a local copy of the published Simple.css stylesheet")
    parser.add_argument("--wpt-url", type=Path, help="also run the append/get/getall/set URLSearchParams tests from the WPT url directory")
    args = parser.parse_args()
    core, sdk = args.core.resolve(), args.sdk.resolve()
    upstream = core / "netsurf-all-3.11/netsurf"
    subprocess.run([sys.executable, "-B", ROOT / "tools/netsurf/test-profile.py"], check=True)
    subprocess.run([sys.executable, ROOT / "tools/netsurf/build-runtime.py", sdk], check=True)
    subprocess.run([sys.executable, ROOT / "tools/build-netsurf-core.py", "--output", core, "--sdk", sdk], check=True)
    with tempfile.TemporaryDirectory(prefix="zenith-netsurf-frontend-") as directory:
        tmp = Path(directory)
        atlas = tmp / "atlas.c"
        subprocess.run([sys.executable, ROOT / "tools/build-ui-fonts.py", atlas, "--mono", "--browser"], check=True)
        # Pull only the production UTF-8 decoder, leaving the engine's window
        # and navigation symbols to the fixture's observation callbacks.
        decoder = ["netsurf-all-3.11__netsurf__utils__utf8.c.o",
                   "netsurf-all-3.11__libparserutils__src__charset__encodings__utf8.c.o"]
        subprocess.run(["ar", "x", core / "libnetsurf.a", *decoder], cwd=tmp, check=True)
        compiler = [
            os.environ.get("CC", "cc"), "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=undefined", "-fno-sanitize-recover=all", "-DZENITH_BROWSER_VERSION=\"test\"",
            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-no-pie",
            "-I", upstream, "-I", upstream / "include", "-I", core / "include", "-I", ROOT / "userland/ui",
            ROOT / "userland/netsurf/plot.c", ROOT / "userland/netsurf/source-view.c",
            ROOT / "userland/netsurf/font.c", ROOT / "userland/ui/ui.c", ROOT / "userland/ui/text.c",
            atlas]
        for name in ("regexp-budget", "gc-roots"):
            executable = tmp / name
            subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-no-pie",
                            "-I", upstream, "-I", upstream / "include", "-I", upstream / "content/handlers/javascript/duktape",
                            ROOT / "tools/fixtures/netsurf" / (name + ".c"), core / "libnetsurf.a", "-lm", "-o", executable], check=True)
            subprocess.run([executable], check=True)
        mutation_clock = tmp / "mutation-clock-test"
        subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-no-pie",
                        "-I", core / "include", ROOT / "tools/fixtures/netsurf/mutation-clock.c",
                        core / "libnetsurf.a", "-Wl,--gc-sections,--wrap=time", "-lm", "-o", mutation_clock], check=True)
        subprocess.run([mutation_clock], check=True)
        binary = tmp / "frontend-test"
        subprocess.run([*compiler, ROOT / "tools/fixtures/netsurf/frontend.c",
                        *(tmp / obj for obj in decoder), "-lm", "-o", binary], check=True)
        subprocess.run([binary], check=True)
        typography = tmp / "typography-test"
        subprocess.run([*compiler, ROOT / "tools/fixtures/netsurf/typography.c",
                        *(tmp / obj for obj in decoder), "-lm", "-o", typography], check=True)
        subprocess.run([typography], check=True)
        navigation = tmp / "navigation-test"
        subprocess.run([*compiler, ROOT / "tools/fixtures/netsurf/navigation.c",
                        '-DNEBULA_RESOURCE_DIR="' + str(ROOT / "userland/netsurf/resources") + '/"',
                        ROOT / "userland/netsurf/fetch.c", ROOT / "userland/netsurf/start-page.c", core / "libnetsurf.a",
                        "-lm", "-o", navigation], check=True)
        jpeg_cases(tmp / "jpeg-cases")
        wpt_page = ""
        if args.wpt_url:
            # Keep the published tests intact. The synchronous assertions below
            # are all that these four WPT files use from testharness.js.
            sources = [(args.wpt_url / f"urlsearchparams-{name}.any.js").read_text()
                       for name in ("append", "get", "getall", "set")]
            wpt_page = tmp / "url-wpt.html"
            wpt_page.write_text("""<!doctype html><title>URL web platform tests</title><p id=result>Waiting</p>
<script>var count=0;
function assert_equals(a,b){if(a!==b)throw Error('Expected '+b+'; got '+a);}
function assert_true(a){assert_equals(a,true);}
function assert_array_equals(a,b){assert_equals(a.length,b.length);for(var i=0;i<b.length;i++)assert_equals(a[i],b[i]);}
function test(f,name){try{f();count++;}catch(e){throw Error(name+' '+e);}}
""" + "\n".join(sources) +
                                "\ndocument.getElementById('result').textContent='Passed '+count+' URL cases';</script>")
        subprocess.run([navigation, core / "resources", core / "resources/Messages", tmp / "jpeg-cases",
                        args.mdn_responsive_page.resolve() if args.mdn_responsive_page else "",
                        args.simplecss_stylesheet.resolve() if args.simplecss_stylesheet else "", wpt_page], check=True)


if __name__ == "__main__":
    main()
