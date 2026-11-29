# Nebula (browser)

[Master roadmap](../ROADMAP.md) · [Documentation](../README.md) · [Concept](../design/browser-concept.svg) · [Application scope](../APPLICATIONS.md#netsurf-browser)

Nebula is Zenith's browser. Its About credits the engine as "powered by NetSurf". The concept sheet describes the target design. Stages B1–B6 expand the optional browser entry (X1/X5) in the master roadmap. Regenerate the sheet with `python3 tools/design/browser-concept.py`.

## Current port

Nebula 0.4.0 pairs with kernel 0.0.83. Boot the updated kernel before upgrading the browser. The package requires `zenith-native-renderer-abi` 1.0 and `zenith-native-parallel-web-abi` 1.0 alongside its existing dependencies, including `zenith-icons`. Two tabs can render independently, each with two simultaneous web requests. Up to 16 tabs can stay open. Each HTTP response can carry up to 128 KiB of headers, with separate 16 MiB limits for received and decompressed data.

A signed QEMU guest opened the first link on a saved German Google results page and restored the results with Back. Live Google results and signed-out YouTube navigation are still unverified. YouTube currently displays toolbar placeholders in the guest. [Public-site checks](#public-websites)

During 0.2.0 qualification, the same HTTP page displayed four of its twelve external images on kernel 0.0.81 and all twelve on the updated kernel. The browser then followed a verified HTTPS link in the same window. A separate public-site check on Google’s German homepage showed the logo, search field and accented button text. Submitting a search in that guest led to Google’s `/httpservice/retry/enablejs` page. That measurement used the script-disabled 0.2.0 browser. NetSurf’s CSS support also limits how closely some pages match their intended layout.

## Design

The engine draws the page with the site's own CSS. Zenith draws everything around the page.

**The chrome band**
- One band continues the title row. With transparency on it is a material navigation surface; the page itself stays opaque.
- Back, Forward and Reload are 36 px icon buttons. Reload becomes Stop while a page loads.
- A secondary click on Back or Forward lists that window's history.

**The address field**
- Shows the host in full text and the path in quieter text.
- The lock sums up security and opens Page info.
- Focus (Ctrl+L or a click) shows the whole address, selected.
- Suggestions come from bookmarks and history, followed by "Go to …" and "Open a local file…". Enter navigates and Esc restores the address.
- An address without a scheme becomes `https://`. There is no default search engine.

**Bookmarks, menu and status**
- A star in the field shows and toggles the bookmark (Ctrl+D).
- One menu holds New window, Zoom (− 100 % +), Find on page, History, Bookmarks, Page source and About.
- A link's address appears in a hover pill at the bottom left. A 3 px accent line under the toolbar shows loading progress. The status line goes away, so the page gains 24 px.

**Page info**
- Connection security and certificate.
- Script permission for the displayed document, including site policy restrictions.
- Images loaded out of the total.
- Connection attempts in the current session.
- How long cookies are kept.
- **Load again**.

**Honest states.** Each limit is reported once, where it happens, with the one action that helps:
- **Untrusted certificate:** an error page with Go back and Details. There is no override in the first stage.
- **Link to a file:** the engine can't show the file, so a card offers Copy address. With N3 the card becomes Save to Downloads.
- **Find on page (Ctrl+F):** a bar that slides up over the bottom of the page and shows the match count.

**Start page.** A packaged HTML page styled with the Zenith theme passed in as CSS. It shows a greeting, bookmark tiles and recent pages.

## Implemented browser controls

The frontend draws the window controls in `userland/netsurf/frontend.c`. The host frontend tests cover navigation, menus, address input, find, zoom and page rendering.

- **Toolbar:** Back, Forward and Reload/Stop as icon buttons. The address field shows "Not secure" for HTTP, the host in bold and the path quieter. Ctrl+L or a click shows the whole address, selected. The ellipsis button opens the menu.
- **Loading and links:** a 3 px accent segment travels under the toolbar while a page loads. A pill at the bottom left shows a hovered link's address or a loading message. It clears when the pointer leaves the page, and the core's "Done" message is not shown.
- **Menu:** Zoom (−, value, +; Ctrl+Plus, Ctrl+Minus, Ctrl+0), Find on page, Copy page address, Page info, Using Nebula (the packaged guide), and a per-tab JavaScript permission for the displayed page.
- **Page info:** the displayed document’s connection security, host, script support, connection attempts, zoom and Copy address. A failed HTTPS navigation never earns a verified lock.
- **Find bar (Ctrl+F):** searches as you type, highlighting every match. Enter and Shift+Enter go to the next and previous match, and Esc closes the bar. It says "No matches" when there are none. The core reports no count.
- **Navigation menus:** right-click Back or Forward for recent entries in that direction. Right-click a link to open it or copy its address.
- **Bookmarks and history:** the address-field star and Ctrl+D toggle a bookmark for the current document. Alt+Home or the browser menu opens the private start page. The address field offers local matches from the user’s bookmarks and recent pages as they type. Each account can keep 24 bookmarks and its 24 most recent distinct pages under `~/.nebula`. Stored links exclude URLs with embedded credentials. The internal page rejects requests from external pages and embedded resources.
- **File card:** a link the engine cannot show opens a card with the file's name, type and size, plus Copy address and Close. The transfer stops at its first data.
- **Copying:** Ctrl+C copies the selected page text, and Copy address copies the address. Both go through the kernel clipboard.

Differences from the concept:
- Page info leaves out cookies.
- Find has no match count.
- Error pages use the engine’s templates. Saving downloads remains open under B6/N3.

The window opens at 640×480 with the tab rail. At 820 px wide it shows the full sidebar. The kernel refuses a program file that differs from its installed package, so test each build by installing it.

## Stages

| ID | Content | Depends on |
|---|---|---|
| B1 | Chrome: icon toolbar, host/path address with lock, hover pill, progress line, material band | zui only |
| B2 | States: error pages from packaged HTML, connection security, file-link card, Page info | B1 |
| B3 | Menu, find bar, zoom, page source; link menu (Open, Open in new window, Copy address) | B1 |
| B4 | Per-user bookmarks and history; start page and suggestions use them | B3 |
| B5 | Sidebar tabs with independent navigation, focus and scroll. Remaining work is listed in the [tab plan](BROWSER-TABS.md). | B1, B4 |
| B6 | Save to Downloads and a downloads list | N3 |

## Page compatibility after 0.2.0

Nebula 0.2.1 displays JPEG images and sizes the document to the available page inset as the sidebar changes. Ctrl+U or **View page source** displays the cached text of the active document. Escape returns to the page at its previous scroll position. The browser keeps its private start page and internal error documents out of the source viewer.

The signed candidate rendered twelve PNGs and one JPEG from the same HTTP page in an installed QEMU guest. Opening the source displayed an HTML comment that was invisible on the page. Returning to the page issued no new requests. HTTPS navigation, saved bookmarks across restart and the independent ext2 audit passed.

### Responsive layouts

Hiding the rail, resizing the window or zooming can cross a stylesheet breakpoint. Nebula updates the open document and its live background tabs at their new viewport sizes. The browser retains form edits, caret position, decoded images and navigation history. Find refreshes its matches against the visible text. A sheet can express conditions in `@media`, an HTML `media` attribute or nested `@supports` groups. Viewport width, height, orientation and aspect ratio use CSS units. Width and height breakpoints can use calculated lengths and chained ranges. Their font-relative bounds use the initial font size, so changing the document’s root font does not move the breakpoint. The selector functions `:is()` and `:where()` accept lists of complex selectors. The first uses the most specific valid branch for the cascade and the second contributes zero specificity.

Grid supports explicit and implicit tracks, fractional sizes, percentages, `minmax()`, `fit-content()`, fixed and automatic repetition, named lines and areas, spans, gaps, row/column auto-placement and dense packing. `place-content`, `place-items` and `place-self` set alignment on both axes. Flexbox handles wrapping, gaps, reverse directions and main/cross-axis alignment. CSS custom properties inherit through the document and can supply colors and track lists. Widths, their minimums and maximums, and Grid tracks can mix lengths and percentages with `calc()`, `min()`, `max()` and `clamp()`. RGB, HSL and hex colors retain alpha when painted over other content.

The host rendering tests compare exact item positions and sizes and exercise repeated breakpoint crossings with an edited form. At 90 DPI, both `240px` and `calc(120px + 120px)` paint 225 device pixels. At 144 DPI both paint 360. The published MDN mobile-first example showed one, two and three cards per row as the same page moved through 400, 920 and 1440 CSS pixels, then returned to one at 400. To repeat this check, save the unmodified HTML and pass its local path to `python3 -B tools/netsurf/test-frontend.py --mdn-responsive-page PATH`. [MDN responsive example](https://github.com/mdn/css-examples/blob/main/learn/media-queries/grid.html)

A second host check uses the published Simple.css stylesheet unchanged on an article. Its full-width header picks up the inherited theme color. The article’s middle Grid track measures 360 px in a 400 px viewport and 720 px in a 1200 px viewport with a 16 px root font. A local copy of the full Simple.css demo, with both of its stylesheets, produced the same measurements when resized in both directions. Pass the downloaded main sheet to the fixture runner with `--simplecss-stylesheet PATH`. [Simple.css demo](https://simplecss.org/demo/) · [Stylesheet](https://cdn.simplecss.org/simple.css)

The installed QEMU smoke test types into an HTTP form, hides and shows the rail, maximizes and restores the native window, counts the rendered Grid columns and submits the original draft. It also opens Find, zooms across a breakpoint and resets zoom while measuring the size of a `rem` element. The fixture server checks that these actions issue no new HTTP requests.

### Compatibility work still open

At 100% browser zoom, one CSS pixel maps to one logical window pixel (96 DPI). Regression fixtures also cover fractional device scales. At 90 DPI a one-CSS-pixel form border must remain visible, and a CSS background image and its coordinates must scale together. The Google homepage exposed both problems on the compact layout it sends to Nebula.

Subgrid, style container queries, vertical-writing Grid layout, CSS transforms, rounded clipping for images and overflowing children, and box shadows remain open. Solid backgrounds and solid borders support length and percentage corner radii, elliptical pairs, longhands and overlapping-radius reduction. Host tests cover pills and inline links at 90, 96 and 144 DPI. CSS math outside the supported dimensions needs separate layout integration. Broader JavaScript compatibility on public sites is tracked below.

### Opt-in JavaScript

Nebula uses Duktape 2.7.0 and NetSurf’s DOM bindings. A new tab starts with scripts off. **Allow JavaScript and reload** grants either the exact local file or an HTTP(S) origin (scheme, hostname and port) in that tab. A new origin needs its own grant. Closing the tab forgets the permission. Navigation creates a fresh global environment, and closing or leaving a document cancels its timers. **Block JavaScript and reload** revokes the grant and reloads the page. Page info shows whether the displayed document can run scripts. For failures it shows compile and runtime counts, the last top-level compile failure and the type and context of the last recorded uncaught runtime failure. A time-limit label requires an interpreter timeout. The renderer sends numeric categories to the browser, and Page info displays fixed labels. A new document starts with empty counters and reasons.

Open **Using Nebula → click counter** to compare the same page with scripting off and on. The command-line equivalent is `native run netsurf --javascript /usr/share/zenith/netsurf/javascript.html`. A URL can replace the path. The existing Zenith certificate verifier handles HTTPS page and script downloads.

The current target is classic inline and external scripts, including blocking, deferred and async loading, DOM events and text/class changes that update layout and paint. Each callback has a 500 ms execution budget. Promise jobs and animation-frame callbacks receive individual budgets. A long batch yields between callbacks, and nested event dispatch shares the caller’s deadline. Each document can allocate up to 160 MiB in its interpreter, with a 176 MiB process-wide interpreter budget inside each renderer’s 256 MiB private arena. A top-level classic script has a separate 30-second compilation deadline and a 16 MiB source limit. Its initial evaluation gets 500 ms per 512 KiB of source, capped at 15 seconds. Dynamic compilation shares the calling script’s execution budget. The supported regular expression flags are `g`, `i`, `m` and `u`. Literals and constructors up to 32 KiB use QuickJS’s heap-backed matcher and Unicode 17 tables. Captures and `lastIndex` use UTF-16 offsets. In Unicode mode a surrogate pair counts as one code point. Legacy expressions treat its two halves as separate atoms. Each operation can reserve up to 4 MiB of document-charged temporary storage. Longer legacy patterns use the Duktape compiler.

When garbage collection reaches the recursive marking limit, the interpreter can hold up to 16,384 deferred object pointers in 128 KiB of temporary, document-charged storage. It releases the storage in the same collection. Emergency collections, allocation refusal and excess deferred roots use the existing heap scan. The host regression checks deep cycles, 18,000 branches and objects rescued by finalizers, including a collection where the allocator refuses the temporary storage.

In a hosted replay of a captured signed-out YouTube results page, garbage collection during one 10,935,751-byte script fell from 645 ms to 410 ms. Compilation and execution together took 2.32 seconds, down from 2.79 seconds. Time to the first document varied across runs. The signed guest still reached a top-level script deadline on a public results page.

In the host frontend, the unchanged Selenium JavaScript example handled a click on its child paragraph, removed the paragraph and left its sibling visible. Find and the rendered pixels both reflected the change. This test replayed the published HTML and image from the original URL. [Selenium example](https://www.selenium.dev/selenium/web/javascriptPage.html)

The signed 0.3.0 QEMU candidate ran the packaged local click counter, interrupted a looping handler, and ran HTTP and verified HTTPS scripts with independent permissions. On the live Google homepage that release rendered the logo and navigation. A direct search opened Google’s enable-JavaScript interstitial.

### Everyday browsing in the development build

`requestAnimationFrame()` delivers callbacks before a visible tab paints. Callbacks in one batch share a `performance.now()`-relative timestamp. A callback registered during delivery waits for the next rendering opportunity. Switching away suspends the tab’s pending frames, returning resumes them and navigating away releases the callbacks. Each document can retain up to 256 pending handles. The hosted test checks ordering, cancellation and clocks, and exercises visible pixel changes in a separate renderer process. [HTML animation frames](https://html.spec.whatwg.org/multipage/imagebitmap-and-animations.html#animation-frames)

Scripts can read a document’s actual URL, base URL, character encoding, compatibility mode and MIME type. Anchors and image-map areas resolve their href and URL components using the first connected HTML base element with an href. This also works when a script creates a detached anchor to resolve a link, edits the base or removes it. The Window exposes `atob()` and `btoa()`, with HTML’s byte-string and invalid-input behavior.

A page with script permission can resolve relative links with `URL`, edit their live `searchParams`, collect unique values with `Set` or associate values with `Map`. Delegated event handlers can find the enclosing control using `Element.closest()` and test selectors with `matches()`. A resolved `Promise` queues its callbacks on the document's microtask queue. Scripts can measure elapsed time using `performance.now()` and preload a picture with `new Image()`. The host fixture verifies load and error events, intrinsic image dimensions and reuse of a decoded image when inserted into the document. Navigation and tab closure retire pending document work.

Scripts can call `matchMedia()` to evaluate the same width, height, orientation and media-type queries as stylesheets. Opening or closing the sidebar re-evaluates active queries and delivers `MediaQueryList` change events when their results change. The `CSS.supports()` property and condition overloads use the stylesheet parser, including its selector feature queries. `CSS.escape()` serializes text for use in identifiers. Document-local `MessageChannel` ports deliver structured-cloned messages in FIFO order. Transfer of ports between execution contexts remains open.

The HTTP transport negotiates gzip and decodes it incrementally, with independent 16 MiB limits for received and expanded data. The signed-out YouTube application requested a 9,695,177-byte decoded script after its initial bootstrap. Scripts can read Fetch responses up to 1 MiB as text, JSON or an ArrayBuffer. Cross-origin GET supports a safelisted `Accept` value and sends a browser-generated `Origin`. The response and each cross-origin redirect must supply a matching `Access-Control-Allow-Origin` or wildcard. Pages can construct a Request from a URL or another Request, clone its headers and body, and submit it once. Same-origin scripts can send text, URL-encoded parameters, JSON and binary bodies with author headers. The transport owns cookies, origin and framing. Cross-origin scripts see only safelisted or explicitly exposed response headers. Requests requiring preflight or cross-origin credentials remain open. [WHATWG Fetch](https://fetch.spec.whatwg.org/#http-cors-protocol)

Scripts can issue asynchronous same-origin GET and POST requests through `XMLHttpRequest`. It exposes ready-state changes, status and filtered response headers, UTF-8 text, parsed JSON and ArrayBuffer responses. It reports cancellation and timeout events. Responses use the Fetch body limit and arrive buffered. Cross-origin XHR, synchronous requests and streamed progress remain open. [XMLHttpRequest Standard](https://xhr.spec.whatwg.org/)

The renderer keeps a bounded cookie jar for same-site document navigations, including redirects. A server can set a Domain cookie for a registrable parent, such as a search service and its sibling consent page. A host-only cookie stays on the issuing host. The scheme and the complete Public Suffix List (including private tenants, wildcards and exceptions) bound which sites can share cookies. Path, expiry and secure-prefix checks apply before transmission. A script-enabled HTTP(S) document can read and set applicable cookies through `document.cookie`. An HttpOnly entry is hidden from scripts and protected against script replacement or deletion. Same-origin Fetch and XMLHttpRequest can use the jar. A request with omitted credentials, a cross-origin script request, or an ordinary subresource receives no cookies. Closing or evicting the renderer drops its jar. [Public Suffix List](https://publicsuffix.org/list/)

Classic HTML forms can submit URL-encoded text fields. A 303 response opens the next page with GET. A 307 or 308 preserves the method and body. The script engine parses arrow functions with identifier parameters, including parenthesized lists and expression or block bodies. They capture the surrounding receiver and arguments, and reject construction with `new`. Destructuring, default and rest parameters, async/await, ES modules, file uploads and credentialed cross-origin Fetch remain open.

Same-document navigation supports `history.pushState()`, `replaceState()` and traversal with `popstate`. History URLs are checked against the document origin.

HTML templates keep their contents in separate document fragments. Documents can import a template and clone its inert contents. Page selectors and Find skip their text. Template images, styles and scripts stay inactive while stored, and a script can clone a fragment into the document. Closed `<details>` elements show their first summary; clicking opens the section with scripting disabled. Nested links retain their own behavior. Keyboard-only activation of summaries and named accordion groups remain open.

Accessing `customElements` installs the pinned registry in that document. Existing elements upgrade when a definition arrives. New instances receive connection, disconnection and observed-attribute callbacks. `MutationObserver` collects child, attribute and text changes from LibDOM and delivers them at a microtask checkpoint. Tests exercise old values, filtered descendants, draining and disconnecting observers. The event bindings support listener option dictionaries, cancelable custom events with JavaScript detail, and capture through a composed shadow boundary. Event handler properties return null when absent or cleared. Clearing a handler or throwing inside one leaves other listeners eligible to receive the event. [Custom elements](https://html.spec.whatwg.org/multipage/custom-elements.html) · [Mutation observers](https://dom.spec.whatwg.org/#mutation-observers)

The custom-element registry remembers which tag names it saw in the last upgrade walk. Registering an absent name can skip a new traversal while the tree is unchanged. Inserting or removing elements invalidates the index, including changes inside shadow roots. In one host comparison, registering 200 absent names in groups of ten on a 580-element page took 1,122 ms before this change and 141 ms after. The cache retains names only.

A component can attach an open or closed shadow root, build its contents with DOM methods or `innerHTML`, and project light children into named or default slots. Host tests check that document queries skip shadow descendants, the first matching slot receives each child, closed roots keep their assigned slots private, and shadow styles paint different pixels from the same selector in the document. Composed DOM events reach the host with a retargeted `target`. Event paths hide closed-tree internals from outside listeners. Declarative shadow roots, `slotchange`, `:host` selectors and `::slotted()` styling remain open. [DOM Standard](https://dom.spec.whatwg.org/#shadow-trees)

A page can reveal a form by clearing its container’s `hidden` property and call `focus()` on its text field. The native caret receives subsequent typing. When reveal and focus occur in the same handler, focus settles after the pending layout pass. Documents and shadow roots expose the focused field or its host through `activeElement`. The field receives focus and blur events, cancelable keydown events and bubbling input events. Enter reports `keyCode` 13 for pages using the legacy keyboard API. A host frontend test opens a collapsed form with a pointer, types, submits once and uses Back to return. [HTML focus management](https://html.spec.whatwg.org/multipage/interaction.html#focus-management-apis) · [UI Events](https://www.w3.org/TR/uievents/#legacy-key-models)

The installed HTTPS check opens a disclosure, clicks a rounded lookup button selected by a calculated breakpoint, reads a gzip JSON response and clones a result card from a template. It submits the returned text with a native form. The fixture server verifies the exact body and the GET navigation after the 303 response.

The host frontend can run the unchanged URLSearchParams append, get, getAll and set Web Platform Tests inside a document. Pass a checked-out WPT `url` directory to `tools/netsurf/test-frontend.py --wpt-url PATH`. [Upstream test sources](https://github.com/web-platform-tests/wpt/tree/ec8c8623525e149246845de9aaf98336623f6caa/url)

### Public websites

Nebula 0.4.0 processes classic scripts inserted into the DOM, exposes the currently executing script, and dispatches load and error events. Document and element `querySelector` and `querySelectorAll` use LibCSS’s selector parser. The latter returns a static list in document order. The host regressions include Google’s descendant and combined ID/class selectors, `:scope`, and malformed inputs. Per-tab grants still apply. A page with a supported nonce policy can run explicitly authorized scripts. This first subset requires one nonce and an explicit `'unsafe-eval'` directive because the interpreter can compile strings at runtime. The renderer also supports a separate `require-trusted-types-for 'script'` policy and a `trusted-types` policy-name list. It checks typed HTML, script text and script URLs at supported DOM and compiler entry points. Unsupported script policies keep execution disabled. Page info counts top-level classic scripts that failed to compile or run. HTTPS pages still reject mixed-content scripts and requests that require unimplemented integrity or CORS checks.

Each HTTP response header block has a 128 KiB budget in the browser. The earlier 8 KiB ceiling rejected a real 12,420-byte YouTube response before HTML parsing. The signed-out homepage loads over verified HTTPS with the larger budget. Its application requires Trusted Types, modern JavaScript and DOM services; loading its HTML alone does not provide search or playback.

The signed browser accepts typing and submission on Google’s compact homepage. In the 548×404 viewport the search box measured 512×32 in Nebula and 514×34 in Chromium. The guest followed the German consent form back to Google Search. On this connection Google then served a troubleshooting page to Nebula and an unusual-traffic page to stock Chromium. A live check still needs to open a result and return to the list.

A separately saved German results page contains 11 result headings. Nebula’s production layout engine gives the result column the same x coordinate (84) and width (652) as Chromium in a 784-pixel viewport. The first heading fits on one line. An offline pointer test activates “NetSurf Web Browser” and resolves the same Google redirect as Chromium. In a signed four-vCPU guest, activating the first link left the replay and displayed an offline DNS error. Alt+Left restored the results page. The address and first heading matched the original pixels. The capture and its session-specific URLs stay outside the repository.

The capture’s 960-unit SVG viewBox previously expanded a flex item to 960 CSS pixels and left the search field zero pixels wide. At a 662×490 viewport, the toolbar icon now measures 28×28 pixels and the result menus 18×18 in both engines. Nebula gives the query field 202 pixels and displays the original search text. The multiline search field honors its CSS `overflow: hidden` setting. It uses the full width for text and keeps the caret visible when editing. A signed guest replay confirmed the vertical scrollbar disappeared. The surrounding layout uses flattened `display: contents` wrappers and a named inline-size container query. The browser font atlas supplies the nonbreaking hyphen in “KI‑Modus” and the single chevrons in result breadcrumbs.

The signed-out YouTube page uses multi-megabyte classic scripts, custom elements and Trusted Types. The host engine compiled all 42 classic script elements from one results response and all 15 external scripts recorded by Chromium. For the largest external script (10,935,790 bytes), compiling Duktape with GCC’s speed optimizations reduced median compile time from 1.82 to 1.40 seconds across four host runs per build. Both builds reached the same peak interpreter allocation of 55,076,234 bytes.

Chromium displayed 54 watch links on that visit. In Nebula, reading a missing token-list attribute used to interrupt startup. The binding now returns the empty string and preserves Unicode on reads and writes. The host frontend subsequently loaded the actual masthead and search form. The native host also painted the three German consent choices after scrolling the 548×404 results viewport. The renderer uses the flex layout specified on each button and skips painting its zero-opacity feedback layer. Clicking “Alle ablehnen” invoked the page’s consent handler. Its same-origin POST received HTTP 200. The page’s first Promise callback received the response and returned normally. The dialog stayed open. Chromium made a second request to save the choice. On Nebula, the page issued no second Fetch call during the observation. The inspected video-title link still had no destination, and page info reported script errors.

In signed four-vCPU QEMU, one live 9,695,173-byte startup script compiled successfully and hit its 9.5-second execution deadline. With the optimized interpreter and 1 GiB of guest RAM, the results page still showed toolbar placeholders after nearly three minutes. Page Info recorded zero compile errors and one top-level script timeout. The remaining compatibility check is to submit a signed-out search and open a result in the guest.

The signed browser smoke also serves a deterministic HTTPS page with a 12 KiB header field. Its visible text changes only after an authorized external script loads through DOM insertion and queries the page. The server checks that it received exactly one request for that script and none for the unauthorized one.

Use the same viewport, browser identifier and locale when comparing a public page. Google sends a compact homepage to Nebula, and actual search navigation can lead to consent or an anti-abuse page depending on the session. For Google, the rounded sign-in control has a native pixel regression. The engine now paints inline SVG paths and circles, including the cubic curves used by the Apps icon. A pixel regression checks grouped shapes and viewBox scaling at twice the source size. SVG text, filters, external references and CSS-driven vector colors remain open. The search acceptance check is a real submitted query reaching a results page, including support for session cookies and normal cross-origin consent where requested. For YouTube, start with a working signed-out masthead and search box. That requires Trusted Types enforcement, modern JavaScript, custom elements and network access for the origins the site uses. Playback is a separate gate covering HTML media elements, streaming, decoding and synchronized audio/video output. Long-lived pages also need a soak test for script and DOM memory across repeated insertions and navigation.

A live search for “NetSurf browser” through the DuckDuckGo Lite form returned a results page with a link to NetSurf Web Browser. [DuckDuckGo Lite](https://lite.duckduckgo.com/lite/)

In installed Zenith, the MDN URLSearchParams article now opens with its heading and first paragraph visible. The language chooser and desktop sidebar previously overlapped that text at a 548×404 viewport. Scrolling reaches the article’s code examples. Chromium still renders header controls, icons and spacing that Nebula misses. A separate public navigation check followed the RFC 2606 link from IANA to the RFC Editor and used Back to return to the IANA page. [MDN article](https://developer.mozilla.org/en-US/docs/Web/API/URLSearchParams) · [IANA example domains](https://www.iana.org/domains/reserved)

On a local replay of Wikipedia’s *Web browser* article in installed QEMU, Nebula issued over 52,000 clock calls while processing markup. Skipping timestamps for internal mutation events that no listener observes cut first paint from 50.51 to 19.05 seconds with identical source inputs and the optimization switched off and on. A listener still receives the event's creation time. Live Wikipedia loaded and scrolled in both guest runs, but took roughly 87–94 seconds. Those measurements used the original serial transport. The new transport schedules two resources per running renderer. Track network scheduling separately from layout and from [parallel tab rendering](BROWSER-TABS.md#renderer-processes).

## Open decisions

- A default search engine, or addresses only.
- Keep cookies between sessions, or only while the window is open.
- Certificate override: never, or behind Details.
