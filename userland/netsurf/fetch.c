/* Zenith HTTP/HTTPS back end for NetSurf's cooperative fetch scheduler. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <zlib.h>
#include "fetch.h"
#include "fetch-transport.h"
#include "content/fetch.h"
#include "content/fetchers.h"

#define MAX_HTTP (16UL * 1024 * 1024)
/* ConnectWeb admits up to 64 KiB sent on each connection, including headers. */
#define MAX_REQUEST (64u * 1024u)
static const char *parse_error;
static int failure(const char *message) { parse_error = message; return 1; }
static unsigned char lower(unsigned char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }
static int equal_i(const char *a, const char *b) { return strcasecmp(a, b) == 0; }
static size_t len(const char *s) { return strlen(s); }
static int decimal(const char *s, unsigned long max, unsigned long *out)
{
    unsigned long n = 0;
    if (!*s) return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return 0;
        unsigned digit = *s - '0';
        if (n > max / 10 || (n == max / 10 && digit > max % 10)) return 0;
        n = n * 10 + digit;
    }
    *out = n;
    return 1;
}
/* Allocate parser and decompression storage only for admitted transfers. */
#define HTTP_ACCEPT_GZIP 1
#define HTTP_HEADER_BYTES (128 * 1024)
#define HTTP_HEADER_FIELDS 1024
#define HTTP_LOCATION_BYTES 4096
#include "../net-tools/http_response.h"

enum web_phase { PREPARE, CONNECT, SEND, RECEIVE, DECODE };
enum { WEB_SLOTS = 2, POLL_STEPS = 12, POLL_MILLISECONDS = 2 };
struct transfer_buffers {
    struct http_workspace http;
    uint8_t wire[16384], decoded_block[16384];
};
struct web_fetch {
    struct transfer_buffers *buffers;
    struct fetch *parent;
    nsurl *url;
    struct response response;
    char *request, *form, *accept, *cors_line;
    char *author_fields;
    size_t form_size;
    bool page_request, page_credentials;
    size_t sent, request_length;
    long socket;
    unsigned port;
    unsigned long retry_at, retry_deadline;
    enum web_phase phase;
    z_stream inflater;
    size_t decoded;
    bool inflater_open, member_end, body_complete;
    bool tls, only_2xx, aborted, inside_poll;
    const char *error;
};
static struct web_fetch *active[WEB_SLOTS];
static unsigned next_slot[2];
static bool polling;

#include "navigation-cookies.h"

static void notify(struct web_fetch *f, fetch_msg_type type, const char *text)
{
    fetch_msg msg = {.type = type};
    if (type == FETCH_ERROR) msg.data.error = text;
    if (type == FETCH_REDIRECT) msg.data.redirect = text;
    fetch_send_callback(&msg, f->parent);
}

static void block(struct web_fetch *f, fetch_msg_type type, const void *data, size_t size)
{
    fetch_msg msg = {.type = type, .data.header_or_data = {.buf = data, .len = size}};
    fetch_send_callback(&msg, f->parent);
}

static bool web_init(lwc_string *scheme) { (void)scheme; return true; }
static void web_fini(lwc_string *scheme)
{
    (void)scheme;
    for (size_t i = 0; i < COOKIE_COUNT; ++i) forget_cookie(&cookies[i]);
}
static bool web_accept(const nsurl *url) { return nsurl_has_component(url, NSURL_HOST); }

/* Only the Fetch binding supplies Origin, which is either its document's
 * serialized HTTP(S) origin or null after a cross-site redirect chain. */
static bool cors_origin(struct web_fetch *f, const char *value)
{
    const nsurl *document = NULL;
    if (f->form || f->cors_line || fetch_navigation_context(f->parent, &document) || !document)
        return false;
    if (nsurl_get_scheme_type(document) != NSURL_SCHEME_HTTP && nsurl_get_scheme_type(document) != NSURL_SCHEME_HTTPS)
        return false;
    size_t n = strnlen(value, 513), length;
    if (!n || n > 512) return false;
    for (size_t i = 0; i < n; i++) if ((unsigned char)value[i] <= 32 || (unsigned char)value[i] > 126) return false;
    if (strcmp(value, "null")) {
        char *origin = NULL;
        if (nsurl_get(document, NSURL_SCHEME | NSURL_HOST | NSURL_PORT, &origin, &length) != NSERROR_OK) return false;
        bool matches = !strcmp(value, origin);
        free(origin);
        if (!matches) return false;
    }
    f->cors_line = malloc(n + sizeof("Origin: \r\n"));
    if (!f->cors_line) return false;
    snprintf(f->cors_line, n + sizeof("Origin: \r\n"), "Origin: %s\r\n", value);
    return true;
}

/* Only the page Fetch entry point can add author-controlled headers. Host,
 * credentials, CORS metadata and HTTP framing are owned by the transport. */
static bool author_field_allowed(const char *field)
{
    static const char *const reserved[] = {
        "accept", "accept-charset", "accept-encoding", "access-control-request-headers",
        "access-control-request-method", "connection", "content-length", "cookie", "cookie2",
        "date", "dnt", "expect", "host", "keep-alive", "origin", "permissions-policy",
        "referer", "set-cookie", "te", "trailer", "transfer-encoding", "upgrade",
        "user-agent", "via", "x-http-method", "x-http-method-override", "x-method-override"
    };
    const char *colon = strchr(field, ':');
    if (!colon || colon == field || !strncasecmp(field,"proxy-",6) || !strncasecmp(field,"sec-",4))
        return false;
    size_t length = (size_t)(colon - field);
    for (size_t i = 0; i < length; i++) if (!token_char((unsigned char)field[i])) return false;
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); i++)
        if (length == strlen(reserved[i]) && !strncasecmp(field, reserved[i], length)) return false;
    for (const unsigned char *p = (const unsigned char *)colon + 1; *p; ++p)
        if ((*p < 32 && *p != '\t') || *p > 126) return false;
    return true;
}

static bool prepare_author_fields(struct web_fetch *f, const char *const *fields, bool same_origin)
{
    size_t bytes = 0;
    for (size_t i = 0; fields[i]; i++) {
        size_t length = strnlen(fields[i], 4097);
        if (!same_origin || i >= 32 || length > 4096 || !author_field_allowed(fields[i]) ||
                length + 2 > 16384 - bytes) return false;
        bytes += length + 2;
    }
    if (!bytes) return true;
    f->author_fields = malloc(bytes + 1);
    if (!f->author_fields) return false;
    char *end = f->author_fields;
    for (size_t i = 0; fields[i]; i++) {
        end = stpcpy(end, fields[i]);
        end = stpcpy(end, "\r\n");
    }
    return true;
}

static void *web_setup(struct fetch *parent, nsurl *url, bool only_2xx,
                       bool downgrade_tls, const char *post, const struct fetch_multipart_data *multipart,
                       const char **headers)
{
    (void)downgrade_tls; /* Each HTTPS connection uses the same strict kernel verifier. */
    struct web_fetch *f = calloc(1, sizeof(*f));
    if (!f) return NULL;
    f->socket = -1;
    f->parent = parent;
    f->url = nsurl_ref(url);
    f->only_2xx = only_2xx;
    f->tls = nsurl_get_scheme_type(url) == NSURL_SCHEME_HTTPS;
    const struct fetch_page_request *page = fetch_setup_page_request(parent);
    if (page) {
        const nsurl *doc = NULL;
        fetch_navigation_context(parent, &doc);
        bool same_origin = doc && nsurl_compare(doc, url, NSURL_SCHEME | NSURL_HOST | NSURL_PORT);
        f->page_request = true;
        f->page_credentials = page->credentials && same_origin;
        if (!prepare_author_fields(f, page->author_fields, same_origin))
            f->error = "Invalid or oversized page request headers.";
    }
    if (multipart) {
        f->error = "Multipart form uploads are unsupported.";
    } else if (post) {
        size_t size = page ? page->body_size : strnlen(post, MAX_REQUEST + 1);
        if (size > MAX_REQUEST) f->error = "HTTP form request exceeds 64 KiB.";
        else if (!(f->form = malloc(size + 1))) f->error = "Out of memory preparing request.";
        else {
            memcpy(f->form, post, size);
            f->form[size] = 0;
            f->form_size = size;
        }
    }
    for (size_t i = 0; headers && headers[i] && !f->error; i++) {
        if (!strncasecmp(headers[i], "Origin:", 7)) {
            const char *value = headers[i] + 7;
            while (*value == ' ' || *value == '\t') value++;
            if (!cors_origin(f, value)) f->error = "Invalid HTTP request origin.";
            continue;
        }
        if (strncasecmp(headers[i], "Accept:", 7)) continue;
        const char *value = headers[i] + 7;
        while (*value == ' ' || *value == '\t') value++;
        size_t size = strnlen(value, 1025);
        if (f->accept || size > 1024) {
            f->error = "Invalid HTTP Accept header.";
            break;
        }
        for (size_t j = 0; j < size; j++) {
            unsigned char c = value[j];
            if (c < 32 || c > 126) { f->error = "Invalid HTTP Accept header."; break; }
        }
        if (!f->error && !(f->accept = strdup(value))) f->error = "Out of memory preparing HTTP header.";
    }
    if (nsurl_has_component(url, NSURL_USERNAME) || nsurl_has_component(url, NSURL_PASSWORD))
        f->error = "Credentials in web addresses are unsupported.";
    return f;
}

/* Let NetSurf queue the rest, including subresources discovered in a callback. */
static bool web_start(void *ctx)
{
    struct web_fetch *f = ctx;
    for (unsigned i = 0; i < WEB_SLOTS; ++i) {
        if (active[i]) continue;
        f->buffers = malloc(sizeof(*f->buffers));
        if (!f->buffers) f->error = "Out of memory allocating HTTP buffers.";
        active[i] = f;
        return true;
    }
    return false;
}

static void web_free(void *ctx)
{
    struct web_fetch *f = ctx;
    for (unsigned i = 0; i < WEB_SLOTS; ++i)
        if (active[i] == f) active[i] = NULL;
    free(f->buffers);
    if (f->socket >= 0) zenith_web_close(f->socket);
    if (f->inflater_open) inflateEnd(&f->inflater);
    free(f->form);
    free(f->accept);
    free(f->author_fields);
    free(f->cors_line);
    free(f->request);
    nsurl_unref(f->url);
    free(f);
}

static void retire(struct web_fetch *f)
{
    fetch_remove_from_queues(f->parent);
    fetch_free(f->parent);
}

static void web_abort(void *ctx)
{
    struct web_fetch *f = ctx;
    f->aborted = true;
    if (!f->inside_poll) retire(f);
}

static bool request_field(const char *s)
{
    for (; *s; s++) {
        unsigned char c = *s;
        if (c < 33 || c > 126 || c == '\\') return false;
    }
    return true;
}

static void prepare_request(struct web_fetch *f)
{
    lwc_string *host = nsurl_get_component(f->url, NSURL_HOST);
    lwc_string *port = nsurl_get_component(f->url, NSURL_PORT);
    char *path = NULL, *cookie = NULL;
    size_t path_length = 0;
    unsigned long number = f->tls ? 443 : 80;
    if (!host || lwc_string_length(host) > 253 || !request_field(lwc_string_data(host)) ||
        (port && (!decimal(lwc_string_data(port), 65535, &number) || !number)) ||
        nsurl_get(f->url, NSURL_PATH | NSURL_QUERY, &path, &path_length) != NSERROR_OK ||
        path_length > HTTP_LOCATION_BYTES || !request_field(path)) {
        f->error = "Invalid or oversized HTTP address.";
    } else {
        const char *prefix = path[0] == '/' ? "" : "/";
        size_t body_length = f->form_size;
        const char *accept = f->accept ? f->accept : "*/*";
        char form_headers[400] = "";
        char *origin = NULL;
        if (f->form) {
            const nsurl *source = NULL;
            fetch_navigation_context(f->parent, &source);
            if (source && nsurl_get_scheme_type(source) == NSURL_SCHEME_HTTPS && !f->tls) {
                f->error = "Cannot send a secure page's form over HTTP.";
                goto cleanup;
            }
            size_t origin_length;
            if (source && nsurl_compare(source, f->url, NSURL_SCHEME | NSURL_HOST | NSURL_PORT) &&
                    nsurl_get(source, NSURL_SCHEME | NSURL_HOST | NSURL_PORT,
                            &origin, &origin_length) != NSERROR_OK) {
                f->error = "Out of memory preparing form origin.";
                goto cleanup;
            }
            int n = snprintf(form_headers, sizeof(form_headers), "%s"
                             "Content-Length: %zu\r\nOrigin: %s\r\n", f->page_request ? "" : "Content-Type: application/x-www-form-urlencoded\r\n",
                             body_length, origin ? origin : "null");
            free(origin);
            if (n < 0 || (size_t)n >= sizeof(form_headers)) {
                f->error = "Invalid HTTP form origin.";
                goto cleanup;
            }
        }
        cookie = navigation_cookie_header(f);
        size_t cap = (cookie ? strlen(cookie) : 0) + path_length + lwc_string_length(host) + strlen(accept) + strlen(form_headers) + (f->author_fields ? strlen(f->author_fields) : 0)
                + 224 + body_length;
        if (f->cors_line) cap += strlen(f->cors_line);
        f->request = malloc(cap);
        if (!f->request) {
            f->error = "Out of memory preparing HTTP request.";
        } else {
            int n = snprintf(f->request, cap, "%s %s%s HTTP/1.1\r\nHost: %s:%lu\r\n"
                             "User-Agent: NetSurf/3.11 (Zenith)\r\nConnection: close\r\n"
                             "Accept-Encoding: gzip\r\nAccept: %s\r\n%s%s%s%s\r\n",
                             f->form ? "POST" : "GET", prefix, path, lwc_string_data(host), number,
                             accept, cookie ? cookie : "", form_headers, f->cors_line ? f->cors_line : "",
                             f->author_fields ? f->author_fields : "");
            if (n < 0 || (size_t)n + body_length >= cap || (size_t)n + body_length > MAX_REQUEST) {
                f->error = "HTTP request exceeds 64 KiB.";
            } else {
                f->request_length = (size_t)n + body_length;
                if (f->form) {
                    memcpy(f->request + n, f->form, body_length + 1);
                    free(f->form);
                    f->form = NULL;
                }
                f->phase = CONNECT;
                f->port = (unsigned)number;
            }
        }
    }
cleanup:
    if (host) lwc_string_unref(host);
    if (port) lwc_string_unref(port);
    free(cookie);
    free(path);
}

static unsigned long monotonic_ms(void)
{
    struct timespec ts = {0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void connect_fetch(struct web_fetch *f)
{
    if (f->retry_at) {
        unsigned long now = monotonic_ms();
        if (now >= f->retry_deadline) { f->error = "Timed out waiting for a browser connection."; return; }
        if (now < f->retry_at) return;
    }
    lwc_string *host = nsurl_get_component(f->url, NSURL_HOST);
    f->socket = zenith_web_connect(lwc_string_data(host), f->port, f->tls);
    lwc_string_unref(host);
    if (f->socket == -11) {
        unsigned long now = monotonic_ms();
        if (!f->retry_deadline) f->retry_deadline = now + 30000;
        f->retry_at = now + 50;
        return;
    }
    if (f->socket < 0) f->error = zenith_web_error(f->socket);
    else f->phase = SEND;
}

static bool send_request(struct web_fetch *f)
{
    size_t left = f->request_length - f->sent;
    long n = zenith_web_send(f->socket, f->request + f->sent, left);
    if (n == -11) return false;
    if (n <= 0 || (size_t)n > left) {
        f->error = n < 0 ? zenith_web_error(n) : "Could not send HTTP request.";
    } else {
        f->sent += (size_t)n;
        if ((size_t)n == left) f->phase = RECEIVE;
    }
    return true;
}

static bool redirect_fetch(struct web_fetch *f)
{
    nsurl *target = NULL;
    if (!*f->buffers->http.redirect_location || nsurl_join(f->url, f->buffers->http.redirect_location, &target) != NSERROR_OK) {
        f->error = "Invalid HTTP redirect.";
        return true;
    }
    enum nsurl_scheme_type scheme = nsurl_get_scheme_type(target);
    if (scheme != NSURL_SCHEME_HTTPS && (scheme != NSURL_SCHEME_HTTP || f->tls))
        f->error = "Redirect to an unsupported or insecure scheme.";
    else
        notify(f, FETCH_REDIRECT, nsurl_access(target));
    nsurl_unref(target);
    return true;
}

static void emit_headers(struct web_fetch *f)
{
    for (char *line = f->buffers->http.head_copy; !f->aborted && *line;) {
        char *next = strstr(line, "\r\n");
        if (!next) break;
        block(f, FETCH_HEADER, line, (size_t)(next + 2 - line));
        line = next + 2;
    }
}

static bool final_headers(struct web_fetch *f)
{
    struct response *r = &f->response;
    fetch_set_http_code(f->parent, r->status);
    remember_response_cookies(f);
    if (redirect_status(r->status)) {
        /* CORS checks the redirecting server's response before following it. */
        if (f->cors_line) emit_headers(f);
        return f->aborted || redirect_fetch(f);
    }
    if (r->status != 304 && f->only_2xx && (r->status < 200 || r->status >= 300)) {
        f->error = "HTTP request returned an unsuccessful status.";
        return true;
    }
    if (r->status != 304 && r->has_length && r->expected > MAX_HTTP) {
        f->error = "HTTP body exceeds 16 MiB."; return true;
    }
    if (r->gzip) {
        if (inflateInit2(&f->inflater, MAX_WBITS + 16) != Z_OK) {
            f->error = "Could not initialise HTTP gzip decoder.";
            return true;
        }
        f->inflater_open = true;
    }
    emit_headers(f);
    if (f->aborted) return true;
    if (r->status == 304) { notify(f, FETCH_NOTMODIFIED, NULL); return true; }
    if (r->status == 204 || r->status == 205) {
        if (r->chunked || r->expected) f->error = "Unexpected HTTP body for this status.";
        r->has_length = 1;
    }
    return f->aborted || f->error;
}

static bool finish_body(struct web_fetch *f)
{
    if (f->inflater_open && !f->member_end)
        f->error = "Truncated HTTP gzip body.";
    else
        notify(f, FETCH_FINISHED, NULL);
    return true;
}

/* Keep the input until zlib consumes it, and yield after one output block.
 * Concatenated gzip members each carry their own checksum and length trailer. */
static bool decode_body(struct web_fetch *f)
{
    z_stream *z = &f->inflater;
    if (f->member_end) {
        if (inflateReset(z) != Z_OK) {
            f->error = "Could not reset HTTP gzip decoder.";
            return true;
        }
        f->member_end = false;
    }
    z->next_out = f->buffers->decoded_block;
    size_t capacity = sizeof(f->buffers->decoded_block);
    size_t remaining = MAX_HTTP - f->decoded;
    /* At the boundary, let inflate consume the trailer or detect one extra
     * decoded byte. Never deliver bytes beyond the response budget. */
    if (remaining < capacity) capacity = remaining ? remaining : 1;
    z->avail_out = (uInt)capacity;
    int rc = inflate(z, Z_NO_FLUSH);
    if (rc != Z_OK && rc != Z_STREAM_END && rc != Z_BUF_ERROR) {
        f->error = "Invalid HTTP gzip body.";
        return true;
    }
    size_t count = capacity - z->avail_out;
    if (count > MAX_HTTP - f->decoded) {
        f->error = "Decoded HTTP body exceeds 16 MiB.";
        return true;
    }
    f->member_end = rc == Z_STREAM_END;
    f->decoded += count;
    if (count) block(f, FETCH_DATA, f->buffers->decoded_block, count);
    if (f->aborted) return true;
    if (z->avail_in || (!f->member_end && !z->avail_out)) return false;
    f->phase = RECEIVE;
    return f->body_complete && finish_body(f);
}

static bool receive_data(struct web_fetch *f, bool *ready)
{
    struct response *r = &f->response;
    long got = zenith_web_read(f->socket, f->buffers->wire, sizeof(f->buffers->wire));
    if (got == -11) {
        *ready = false;
        return false;
    }
    if (got < 0) { f->error = zenith_web_error(got); return true; }
    if (!got) {
        if (r->status && !r->chunked && !r->has_length) return finish_body(f);
        f->error = "Truncated HTTP response.";
        return true;
    }
    if ((size_t)got > sizeof(f->buffers->wire)) { f->error = "Invalid transport read size."; return true; }
    size_t pos = 0;
    while (!r->status && pos < (size_t)got) {
        uint8_t byte = f->buffers->wire[pos++];
        if (!byte) { f->error = "Invalid byte in HTTP response headers."; return true; }
        if (r->used >= HTTP_HEADER_BYTES) { f->error = "HTTP response headers exceed 128 KiB."; return true; }
        f->buffers->http.header[r->used++] = byte;
        if (r->used < 4 || memcmp(f->buffers->http.header + r->used - 4, "\r\n\r\n", 4)) continue;
        memcpy(f->buffers->http.head_copy, f->buffers->http.header, r->used);
        f->buffers->http.head_copy[r->used] = 0;
        f->buffers->http.redirect_location[0] = 0;
        if (parse_headers(r, &f->buffers->http, 0, 1)) { f->error = parse_error; return true; }
        if (r->status < 200) {
            if (r->status == 101 || r->has_length || r->chunked || r->interim >= 4) {
                f->error = "Unsupported interim HTTP response."; return true;
            }
            unsigned interim = r->interim + 1;
            *r = (struct response){.interim = interim};
        } else if (final_headers(f)) {
            return true;
        }
    }
    if (!r->status) return false;
    unsigned long count = (unsigned long)got - pos;
    if (r->chunked) {
        if (chunks(r, &f->buffers->http, f->buffers->wire + pos, count, MAX_HTTP, &count)) { f->error = parse_error; return true; }
    } else if (r->has_length && count > r->expected - r->received) {
        f->error = "HTTP body exceeds Content-Length."; return true;
    }
    if (count > MAX_HTTP - r->received) { f->error = "HTTP body exceeds 16 MiB."; return true; }
    r->received += count;
    f->body_complete = (r->has_length && r->received == r->expected) || (r->chunked && r->phase == CHUNK_END);
    if (count && f->inflater_open) {
        f->inflater.next_in = f->buffers->wire + pos;
        f->inflater.avail_in = (uInt)count;
        f->phase = DECODE;
        return false;
    }
    if (count) block(f, FETCH_DATA, f->buffers->wire + pos, count);
    if (f->aborted) return true;
    return f->body_complete && finish_body(f);
}

/* Return whether this slot can continue within the current scheduler tick. */
static bool poll_step(struct web_fetch *f)
{
    bool done = false;
    bool ready = true;
    f->inside_poll = true;
    if (!f->error) {
        switch (f->phase) {
        case PREPARE: prepare_request(f); break;
        case CONNECT: connect_fetch(f); ready = f->phase != CONNECT; break;
        case SEND: ready = send_request(f); break;
        case RECEIVE: done = receive_data(f, &ready); break;
        case DECODE: done = decode_body(f); break;
        }
    }
    if (f->error && !f->aborted) notify(f, FETCH_ERROR, f->error);
    f->inside_poll = false;
    if (done || f->aborted || f->error) {
        retire(f);
        return false;
    }
    return ready;
}

static void web_poll(lwc_string *scheme)
{
    if (polling) return;
    bool tls = strcmp(lwc_string_data(scheme), "https") == 0;
    unsigned ready = 0;
    for (unsigned i = 0; i < WEB_SLOTS; ++i)
        if (active[i] && active[i]->tls == tls) ready |= 1u << i;
    if (!ready) return;

    /* Drain ready network and inflater blocks without making the UI wait for
     * a whole response. A blocked socket gets one try per scheduled poll. */
    polling = true;
    unsigned long start = monotonic_ms();
    for (unsigned step = 0; ready && step < POLL_STEPS; ++step) {
        unsigned i = next_slot[tls];
        while (!(ready & (1u << i))) i = (i + 1) % WEB_SLOTS;
        next_slot[tls] = (i + 1) % WEB_SLOTS;
        if (!active[i] || active[i]->tls != tls || !poll_step(active[i]))
            ready &= ~(1u << i);
        if (monotonic_ms() - start >= POLL_MILLISECONDS) break;
    }
    polling = false;
}

nserror zenith_fetch_register(void)
{
    static const struct fetcher_operation_table ops = {
        .initialise = web_init, .acceptable = web_accept, .setup = web_setup,
        .start = web_start, .abort = web_abort, .free = web_free, .poll = web_poll,
        .finalise = web_fini
    };
    const char *schemes[] = {"http", "https"};
    for (size_t i = 0; i < 2; i++) {
        lwc_string *s = NULL;
        if (lwc_intern_string(schemes[i], strlen(schemes[i]), &s) != lwc_error_ok) return NSERROR_NOMEM;
        nserror error = fetcher_add(s, &ops);
        if (error != NSERROR_OK) { lwc_string_unref(s); return error; }
    }
    return NSERROR_OK;
}
