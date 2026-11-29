/* Host integration of the native frontend and actual NetSurf core. Replace
 * only the clock, installed resources, window title and network transport.
 * tools/netsurf-smoke.py exercises those native boundaries on Zenith. */
#include "renderer-host.h"
#define main zenith_browser_main
#include "../../../userland/netsurf/frontend.c"
#undef main
#include "../../../userland/netsurf/fetch-transport.h"
#include "netsurf/content.h"
#include <assert.h>
#include "profile-stub.h"
#include <time.h>

/* The active tab stands in for the old single window. */
#define window (*active_tab())

static const char *history_page(void);
static const char *focus_component_page(void);
static const char *xhr_fixture(const char *,const char *,const char *,const char **,const char **,int *);
static const char *resources;
static unsigned connections;

long zui_motion_clock(void)
{
    struct timespec ts;
    assert(clock_gettime(CLOCK_MONOTONIC, &ts) == 0);
    return 1000L * ts.tv_sec + ts.tv_nsec / 1000000;
}

static nsurl *host_resource(const char *name)
{
    char path[PATH_MAX];
    int length = snprintf(path, sizeof(path), "%s/%s", resources, name);
    nsurl *url = NULL;
    if (length > 0 && (size_t)length < sizeof(path) && access(path, R_OK) == 0)
        netsurf_path_to_nsurl(path, &url);
    return url;
}

static void host_title(struct gui_window *g, const char *text)
{
    (void)g;
    (void)text;
}

static unsigned web_script_requests, insecure_script_requests;
struct navigation_socket {
    bool open, tls;
    char reply[16384];
    size_t offset, length, padding;
};
static struct navigation_socket sockets[2];
static struct navigation_socket *fixture_socket(long fd)
{
    assert(fd >= 8 && fd < 10 && sockets[fd-8].open);
    return &sockets[fd-8];
}
static const char *web_page_fixture(const char *, const char **, const char **, int *);
static const char *form_fixture(const char *, const char *, const char *, const char **, int *);
static const char *cors_fixture(const char *, const char *, const char **, int *);
static unsigned photo_requests;
static const char *computed_style_page(void);
static const char *window_globals_page(void);
static const char *order_response(const char *, const char **);
static const char *template_page(void);

long zenith_web_connect(const char *host, unsigned port, bool tls)
{
    assert(port == (tls ? 443u : 80u));
    connections++;
    if (!strcmp(host, "fixture.invalid"))
        return -13;
    assert(!strcmp(host, "scripts.test") || !strcmp(host, "assets.test") || !strcmp(host, "other.test"));
    for (int i = 0; i < 2; i++) {
        if (sockets[i].open) continue;
        sockets[i] = (struct navigation_socket){.open = true, .tls = tls};
        return i + 8;
    }
    assert(!"fixture socket budget");
    return -11;
}
const char *zenith_web_error(long code)
{
    assert(code == -13);
    return "The fixture certificate was not trusted.";
}
long zenith_web_send(long fd, const void *data, size_t bytes)
{
    struct navigation_socket *sock = fixture_socket(fd);
    const char *request = data;
    bool post = bytes >= 5 && !memcmp(request, "POST ", 5);
    assert(bytes > 5 && (post || !memcmp(request, "GET ", 4)));
    const char *start = request + (post ? 5 : 4), *end = memchr(start, ' ', bytes - (start - request));
    char path[256];
    assert(end && (size_t)(end - start) < sizeof(path));
    memcpy(path, start, end - start);
    path[end - start] = 0;
    const char *mime = "text/html", *extra = "";
    int status = 200;
    if (!strcmp(path, "/order/photo.gif")) {
        static const unsigned char gif[] =
            "GIF89a\1\0\1\0\200\0\0\0\0\0\377\377\377"
            ",\0\0\0\0\1\0\1\0\0\2\2D\1\0;";
        int n = snprintf(sock->reply, sizeof(sock->reply), "HTTP/1.1 200 OK\r\nContent-Type: image/gif\r\n"
                         "Cache-Control: no-store\r\nContent-Length: %zu\r\n\r\n", sizeof(gif)-1);
        assert(n > 0 && n + sizeof(gif) < sizeof(sock->reply));
        memcpy(sock->reply + n, gif, sizeof(gif) - 1);
        sock->length = n + sizeof(gif) - 1;
        photo_requests++;
        return (long)bytes;
    }
    const char *body;
    if (!strncmp(path, "/xhr/", 5)) {
        body = xhr_fixture(path,post ? "POST" : "GET",request,&mime,&extra,&status);
    } else if (!strcmp(path, "/history/main")) {
        body = history_page();
    } else if (!strcmp(path,"/history/away")) {
        body = "<!doctype html><title>Separate page</title><p>Away</p>";
    } else if (!strcmp(path,"/history/nested/three")) {
        body = "<!doctype html><title>Restored entry</title><p id=state>Restoring</p><script>"
               "if(history.state && history.state.n===5)document.querySelector('#state').textContent='State restored';</script>";
    } else if (!strcmp(path, "/focus-component")) {
        body = focus_component_page();
    } else if (!strncmp(path, "/form-tests/", 12)) {
        body = form_fixture(path, post ? "POST" : "GET", request, &extra, &status);
    } else if (!strncmp(path, "/cors-fixture/", 14)) {
        body = cors_fixture(path, request, &extra, &status);
    } else {
        if (!strcmp(path, "/api-fixture/omit")) assert(!strstr(request, "\r\nCookie:"));
        if (post) {
            const char *payload = strstr(request, "\r\n\r\n") + 4;
            if (!strcmp(path, "/api-fixture/post")) {
                assert(strstr(request, "\r\nAccept: application/json\r\n") && !strcmp(payload, "p=two+words"));
            } else if (!strcmp(path, "/api-fixture/text")) {
                assert(strstr(request, "\r\nContent-Type: text/plain;charset=UTF-8\r\n") && !strcmp(payload, "hello"));
            } else if (!strcmp(path, "/api-fixture/binary")) {
                const unsigned char expected[] = {31,139,0,255};
                assert(strstr(request, "\r\nContent-Type: application/octet-stream\r\n") &&
                       strstr(request, "\r\nx-client-version: 5\r\n") && strstr(request, "\r\ncontent-encoding: gzip\r\n"));
                assert(strstr(request, "hidden=yes") && bytes - (size_t)(payload - request) == sizeof(expected) &&
                       !memcmp(payload, expected, sizeof(expected)));
            } else {
                assert(!strcmp(path, "/api-fixture/json307") || !strcmp(path, "/api-fixture/json"));
                assert(strstr(request, "\r\nContent-Type: application/json\r\n") && !strcmp(payload, "{\"q\":\"S🌙é\"}"));
            }
        }
        body = !strncmp(path, "/order/", 7) ? order_response(path, &mime)
                                            : web_page_fixture(path, &mime, &extra, &status);
    }
    assert(body);
    if (!strcmp(path, "/cdn.js")) {
        web_script_requests++;
        if (!sock->tls) insecure_script_requests++;
    }
    if (!strcmp(path, "/api-fixture/over-body")) sock->padding = 1024 * 1024 + 1;
    int n = snprintf(sock->reply, sizeof(sock->reply),
                     "HTTP/1.1 %d Fixture Response\r\n%sContent-Type: %s\r\nContent-Length: %zu\r\n\r\n%s",
                     status, extra, mime, strlen(body) + sock->padding, body);
    assert(n > 0 && (size_t)n < sizeof(sock->reply));
    sock->length = (size_t)n;
    return (long)bytes;
}
long zenith_web_read(long fd, void *data, size_t bytes)
{
    struct navigation_socket *sock = fixture_socket(fd);
    size_t left = sock->length - sock->offset;
    if (!left && sock->padding) {
        if (bytes > sock->padding) bytes = sock->padding;
        memset(data, 'a', bytes);
        sock->padding -= bytes;
        return (long)bytes;
    }
    if (bytes > left) bytes = left;
    memcpy(data, sock->reply + sock->offset, bytes);
    sock->offset += bytes;
    return (long)bytes;
}
void zenith_web_close(long fd) { fixture_socket(fd)->open = false; }
unsigned zenith_web_attempts(void) { return connections; }

static void await_document(const char *title)
{
    long deadline = zui_motion_clock() + 5000;
    while (zui_motion_clock() < deadline) {
        run_alarms();
        if (browser_window_redraw_ready(window.browser) && !window.loading &&
            !strcmp(browser_window_get_title(window.browser), title))
            return;
        usleep(1000);
    }
    fprintf(stderr, "Expected document '%s', found '%s' (%s)\n", title,
            browser_window_get_title(window.browser), window.status);
    abort();
}

static void enter_address(const char *address)
{
    window.address_focus = true;
    reset_address(&window, address);
    key(&window, &(struct zenith_gui_event){.type = Z_GUI_KEY, .extra = 2});
}

#include "start-tests.h"
#include "sheet-media-tests.h"
#include "color-tests.h"
#include "jpeg-tests.h"
#include "layout-tests.h"
#include "math-tests.h"
#include "flex-tests.h"
#include "grid-areas-tests.h"
#include "stacking-tests.h"
#include "live-media-tests.h"
#include "variables-tests.h"
#include "published-layout.h"
#include "form-pixels-tests.h"
#include "radius-tests.h"
#include "find-layout-tests.h"
#include "javascript-local-tests.h"
#include "javascript-engine-tests.h"
#include "javascript-web-tests.h"
#include "javascript-order-tests.h"
#include "template-tests.h"
#include "window-globals-tests.h"
#include "computed-style-tests.h"
#include "hyperlink-tests.h"
#include "regexp-tests.h"
#include "animation-frame-tests.h"
#include "vector-markup-tests.h"
#include "shadow-tree-tests.h"
#include "arrow-tests.h"
#include "xhr-tests.h"
#include "custom-elements-tests.h"
#include "event-interface-tests.h"
#include "history-tests.h"
#include "text-field-focus-tests.h"
#include "form-post-tests.h"
#include "disclosure-tests.h"
#include "functional-selector-tests.h"
#include "javascript-fetch-tests.h"
#include "javascript-cors-tests.h"
#include "javascript-jobs-tests.h"

static void check_page_source(void)
{
    /* The current tab contains the private bookmarks page. */
    ui_action(&window, MENU_SOURCE);
    assert(!window.source.bytes);
    unsigned previous_connections = connections;
    char path[] = "/tmp/nebula-source-XXXXXX.html";
    int fd = mkstemps(path, 5);
    assert(fd >= 0);
    FILE *file = fdopen(fd, "wb");
    assert(file);
    static const char body[] = "<!-- <img src='https://never.invalid/a'> -->\r\n"
                               "<title>Source snapshot</title><p>Caf\xc3\xa9</p>\n"
                               "<!--\x00\xff\t";
    assert(fwrite(body, 1, sizeof(body) - 1, file) == sizeof(body) - 1);
    for (int i = 0; i < 200; i++) fputs("1234567890\n", file);
    fputs("-->\n", file);
    assert(fclose(file) == 0);
    enter_address(path);
    await_document("Source snapshot");
    assert(unlink(path) == 0);
    key(&window, &(struct zenith_gui_event){.type = Z_GUI_KEY, .code = 'u', .modifiers = 2});
    assert(window.source.bytes && window.source.length == sizeof(body) - 1 + 2204 &&
           !memcmp(window.source.bytes, body, sizeof(body) - 1));
    struct zui_rect pr = page_rect();
    render_page(&window, pr);
    assert(window.source.rows > 200 && window.source.first == 0);
    assert(W.page[0] == (0xff000000u | W.ui.theme.surface));
    unsigned ink = 0;
    for (int y = 40; y < 40 + zui_mono.height; y++)
        for (int x = 12; x < pr.w - 12; x++)
            ink += W.page[y * pr.w + x] != W.page[0];
    assert(ink > 0);
    key(&window, &(struct zenith_gui_event){.type = Z_GUI_KEY, .extra = 11});
    assert(window.source.first == window.source.rows - source_page_rows(pr.h));
    render_page(&window, pr);
    struct gui_window *original = &window;
    assert(new_tab(NEBULA_START_URL, true, NULL) != NULL);
    await_document("Welcome to Nebula");
    assert(&window != original && !window.source.bytes);
    close_tab(W.active);
    assert(&window == original && window.source.first > 0);
    key(&window, &(struct zenith_gui_event){.type = Z_GUI_KEY, .extra = 1});
    assert(!window.source.bytes && !strcmp(browser_window_get_title(window.browser), "Source snapshot"));
    ui_action(&window, MENU_SOURCE);
    assert(window.source.bytes);
    enter_address(NEBULA_START_URL);
    await_document("Welcome to Nebula");
    assert(!window.source.bytes && !window.source.checkpoints && connections == previous_connections);
    puts("PASS cached page source survives tab switches, wraps and scrolls as inert text, and excludes private pages");
}

#include "renderer-tests.h"

int main(int argc, char **argv)
{
    bool child = argc == 5 && !strcmp(argv[1], "--renderer-host");
    if (child) {
        child_fd = atoi(argv[2]);
        argv += 2;
        argc = 4;
    } else {
        fixture_binary = argv[0];
        fixture_resources = argv[1];
        fixture_messages = argv[2];
    }
    assert(argc == 4 || argc == 6 || argc == 7);
    resources = argv[1];
    window_ops.set_title = child ? title : host_title;
    fetch_ops.get_resource_url = host_resource;
    assert(netsurf_register(&operations) == NSERROR_OK);
    assert(nsoption_init(NULL, &nsoptions, &nsoptions_default) == NSERROR_OK);
    nsoption_set_bool(enable_javascript, child);
    nsoption_set_bool(target_blank, child);
    nsoption_set_uint(disc_cache_size, 0);
    assert(messages_add_from_file(argv[2]) == NSERROR_OK);
    assert(netsurf_init(NULL) == NSERROR_OK);
    assert(zenith_fetch_register() == NSERROR_OK);
    bitmap_fmt_t format = {.layout = BITMAP_LAYOUT_ARGB8888, .pma = false};
    bitmap_set_format(&format);
    zui_init(&W.ui, starting_pixels, START_W, START_H);

    if (child) {
        W.renderer = true;
        assert(nebula_start_register(&W.profile, &W.ui.theme) == NSERROR_OK);
        return renderer_loop();
    }
    check_renderer_processes();
    const char *page = "data:text/html,%3Ctitle%3ELocal%20test%3C/title%3E"
                       "%3Cbody%20style%3D%27background%3A%23c7d4a5%3Bmargin%3A0%3B"
                       "border-right%3A6px%20solid%20%236c3185%27%3E"
                       "%3Ca%20href%3D%27https://fixture.invalid/%27%3EVisit%3C/a%3E%3C/body%3E";
    nsurl *url;
    assert(nsurl_create(page, &url) == NSERROR_OK);
    assert(browser_window_create(BW_CREATE_HISTORY, url, NULL, NULL, NULL) == NSERROR_OK);
    nsurl_unref(url);
    await_document("Local test");
    struct rect clip = {0, 0, START_W, START_H - TOOLBAR};
    struct page_raster raster = {starting_pixels, START_W, clip.y1, START_W, clip};
    const struct redraw_context ctx = {
        .interactive = true, .background_images = true, .plot = &zenith_plotters, .priv = &raster};
    assert(browser_window_redraw(window.browser, 0, 0, &clip, &ctx));
    assert(starting_pixels[60 * START_W + 60] == 0xffc7d4a5);
    /* A normal block's right border must fit on screen beside the tab rail. */
    assert(starting_pixels[5 * START_W + page_rect().w - 3] == 0xff6c3185);

    enter_address("mailto:postmaster@localhost");
    assert(window.address_focus && strstr(window.status, "Unsupported address") && connections == 0);
    /* Scan for the core's actual link hit box and reproduce the host's leave
     * notification when a click takes capture. */
    int link_x = -1, link_y = -1;
    struct zui_rect pr = page_rect();
    for (int y = pr.y; y < pr.y + 50 && link_x < 0; y += 2) {
        for (int x = pr.x; x < pr.x + 120; x += 2) {
            pointer(&window, &(struct zenith_gui_event){.type = Z_GUI_MOVE, .x = x, .y = y});
            if (!strcmp(window.status, "https://fixture.invalid/")) {
                link_x = x; link_y = y; break;
            }
        }
    }
    assert(link_x >= 0);
    pointer(&window, &(struct zenith_gui_event){.type = Z_GUI_DOWN, .code = 1, .x = link_x, .y = link_y});
    pointer(&window, &(struct zenith_gui_event){.type = Z_GUI_MOVE, .x = -1, .y = -1});
    pointer(&window, &(struct zenith_gui_event){.type = Z_GUI_UP, .code = 1, .x = link_x, .y = link_y});
    await_document("Error occurred fetching page");
    assert(connections == 1 && displayed_kind(&window) == PAGE_UNVERIFIED);
    ui_action(&window, MENU_SOURCE);
    assert(!window.source.bytes && connections == 1);
    size_t size = 0;
    const uint8_t *data = content_get_source_data(browser_window_get_content(window.browser), &size);
    assert(data && size);
    char *html = strndup((const char *)data, size);
    assert(html && strstr(html, "fixture certificate was not trusted") && strstr(html, "Try Again"));
    free(html);
    script_click("retry");
    long deadline = zui_motion_clock() + 5000;
    while (connections == 1 && zui_motion_clock() < deadline) { run_alarms(); usleep(1000); }
    assert(connections == 2);
    await_document("Error occurred fetching page");
    assert(browser_window_history_back_available(window.browser));
    ui_action(&window, BACK);
    await_document("Local test");
    assert(!strcmp(window.current, page));
    assert(browser_window_redraw(window.browser, 0, 0, &clip, &ctx));
    assert(starting_pixels[60 * START_W + 60] == 0xffc7d4a5);
    assert(!browser_window_history_back_available(window.browser));
    assert(!window.address_focus);
    puts("PASS Back restores the first document and its pixels after a failed link and retry");
    check_start();
    check_jpeg_files(argv[3]);
    check_page_source();
    if (argc >= 6 && *argv[4]) check_published_layout(argv[4]);
    if (argc >= 6 && *argv[5]) check_published_stylesheet(argv[5]);
    check_stylesheet_media();
    check_zoom_with_find();
    check_color_syntax();
    check_responsive_math();
    check_layout_dpi();
    check_form_pixels();
    check_border_radius();
    check_grid_layout();
    check_formatting_margins();
    check_named_grid_areas();
    check_stacking_order();
    check_flex_layout();
    check_live_media();
    check_css_variables();
    check_find_across_reflow();
    check_html_disclosures();
    check_functional_selectors();
    check_form_submissions();
    check_local_javascript();
    check_script_engine();
    check_page_fetch();
    check_page_cors();
    check_promise_jobs();
    check_web_javascript();
    check_script_order();
    check_templates();
    check_window_globals();
    check_computed_styles();
    check_hyperlink_urls();
    check_unicode_regexp();
    check_animation_frames();
    check_vector_markup();
    check_shadow_trees();
    check_arrow_scripts();
    check_xhr();
    check_custom_elements();
    check_event_interfaces();
    check_text_field_focus();
    check_session_history();
    if (argc == 7 && *argv[6]) {
        nsurl *url = NULL;
        nsoption_set_bool(enable_javascript, true);
        assert(new_tab("about:blank", true, NULL));
        await_document("about:blank");
        assert(netsurf_path_to_nsurl(argv[6], &url) == NSERROR_OK);
        assert(allow_page_scripts(url));
        nsurl_unref(url);
        enter_address(argv[6]);
        await_document("URL web platform tests");
        wait_for_script_text("Passed 10 URL cases");
        close_tab(W.active);
        run_alarms();
        puts("PASS 10 published WPT URLSearchParams append/get/getAll/set cases in a Nebula document");
    }
    browser_window_destroy(window.browser);
    netsurf_exit();
    nsoption_finalise(nsoptions, nsoptions_default);
    puts("PASS browser core paints author CSS, follows a link through pointer capture, shows the HTTPS failure reason and retry, and accepts another address");
    return 0;
}
