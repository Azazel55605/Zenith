/* Host NetSurf fetcher regression. Real URL parsing and callback ABI, scripted socket. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "content/fetch.h"
#include "content/fetchers.h"
#include "utils/corestrings.h"
#include "../../userland/netsurf/fetch.h"
#include "../../userland/netsurf/fetch-transport.h"

static const struct fetcher_operation_table *ops;
static lwc_string *schemes[2];
static size_t scheme_count;
struct fetch {
    void *context;
    char body[128], redirect[512], error[128];
    unsigned length, headers, finished, removed, not_modified;
    size_t policy_bytes;
    long code;
    bool cancel_on_data, count_fill;
};
static const char *wire;
static size_t wire_left;
static char request[65537];
static const nsurl *referrer;
static bool top_level = true;
static size_t request_length, fragment;
static int operations, closes, connects;
static unsigned blocked_reads, largest_batch;
static unsigned poll_number, blocked_write_poll;
static bool delay_write;
static long connect_result;
static bool secure;

nserror fetcher_add(lwc_string *scheme, const struct fetcher_operation_table *table)
{
    assert(scheme_count < 2 && table->initialise(scheme));
    schemes[scheme_count++] = scheme;
    ops = table;
    return NSERROR_OK;
}
static const struct fetch_page_request *page_options;
const struct fetch_page_request *fetch_setup_page_request(const struct fetch *job)
{
    (void)job;
    return page_options;
}
bool fetch_navigation_context(const struct fetch *job, const nsurl **source)
{
    (void)job;
    *source = referrer;
    return top_level;
}
void fetch_remove_from_queues(struct fetch *job) { assert(!job->removed++); }
void fetch_free(struct fetch *job)
{
    assert(job->removed && job->context);
    ops->free(job->context);
    job->context = NULL;
}
void fetch_set_http_code(struct fetch *job, long code) { job->code = code; }
void fetch_send_callback(const fetch_msg *message, struct fetch *job)
{
    switch (message->type) {
    case FETCH_DATA: {
        size_t size = message->data.header_or_data.len;
        assert(size <= 16384);
        if (job->count_fill) {
            for (size_t i = 0; i < size; ++i) assert(message->data.header_or_data.buf[i] == 'z');
        } else {
            assert(job->length + size < sizeof(job->body));
            memcpy(job->body + job->length, message->data.header_or_data.buf, size);
        }
        job->length += size;
        if (job->cancel_on_data) ops->abort(job->context);
        break;
    }
    case FETCH_HEADER: {
        static const char prefix[] = "Connection-Allowlist-Report-Only: ";
        const uint8_t *field = message->data.header_or_data.buf;
        size_t size = message->data.header_or_data.len;
        if (size >= sizeof(prefix) + 1 && !memcmp(field, prefix, sizeof(prefix) - 1)) {
            assert(field[size - 2] == '\r' && field[size - 1] == '\n');
            for (size_t i = sizeof(prefix) - 1; i < size - 2; i++)
                assert(field[i] == 'a');
            job->policy_bytes = size - 2 - (sizeof(prefix) - 1);
        }
        job->headers++;
        break;
    }
    case FETCH_NOTMODIFIED: assert(job->headers); job->not_modified++; break;
    case FETCH_FINISHED: job->finished++; break;
    case FETCH_REDIRECT: snprintf(job->redirect, sizeof(job->redirect), "%s", message->data.redirect); break;
    case FETCH_ERROR: snprintf(job->error, sizeof(job->error), "%s", message->data.error); break;
    default: assert(0);
    }
}
/* The slow origin withholds its body until the second response finishes. */
static const char *expected_peer = "example.org";
static bool concurrent;
static size_t offsets[2], opened, retired;
static bool release_slow;
static const char *responses[] = {
    "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nslow\r\n0\r\n\r\n",
    "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nfast"
};
long zenith_web_connect(const char *host, unsigned port, bool tls)
{
    assert(!strcmp(host, expected_peer) && (port == 81 || port == 443));
    operations++; connects++; secure = tls;
    if (concurrent) { assert(opened < 2); opened++; return port == 81 ? 10 : 11; }
    return connect_result;
}
long zenith_web_send(long socket, const void *data, size_t size)
{
    if (delay_write) {
        delay_write = false;
        blocked_write_poll = poll_number;
        return -11;
    }
    assert(blocked_write_poll != poll_number);
    if (concurrent) { assert(socket == 10 || socket == 11); operations++; return size; }
    assert(socket == 1 && request_length + size < sizeof(request));
    if (size > 7) size = 7;
    memcpy(request + request_length, data, size);
    request_length += size;
    request[request_length] = 0;
    operations++;
    return size;
}
long zenith_web_read(long socket, void *data, size_t size)
{
    if (concurrent) {
        unsigned index = (unsigned)(socket - 10);
        assert(index < 2);
        if (!index && !release_slow && offsets[index] >= 12) {
            blocked_reads++;
            return -11;
        }
        size_t left = strlen(responses[index]) - offsets[index];
        size = left > 3 ? 3 : left;
        memcpy(data, responses[index] + offsets[index], size);
        offsets[index] += size;
        operations++;
        return (long)size;
    }
    assert(socket == 1);
    if (size > fragment) size = fragment;
    if (size > wire_left) size = wire_left;
    memcpy(data, wire, size);
    wire += size;
    wire_left -= size;
    operations++;
    return size;
}
void zenith_web_close(long socket)
{
    if (concurrent) { assert(socket == 10 || socket == 11); retired++; }
    else { assert(socket == 1); closes++; }
}
const char *zenith_web_error(long code) { return code == -28 ? "transfer limit reached" : "certificate check failed"; }

static const char *http = "http://example.org:81/p?q=1#fragment";
static const char *https = "https://example.org/p";
static void configure(const char *response)
{
    wire = response;
    wire_left = strlen(response);
    closes = connects = 0;
    request_length = 0;
    request[0] = 0;
    fragment = 3;
    connect_result = 1;
}
static void make_request(struct fetch *job, const char *address, const char *post,
                         struct fetch_multipart_data *parts, const char **headers)
{
    nsurl *url;
    *job = (struct fetch){0};
    assert(nsurl_create(address, &url) == NSERROR_OK && ops->acceptable(url));
    job->context = ops->setup(job, url, false, false, post, parts, headers);
    nsurl_unref(url);
    assert(job->context);
}
static void make(struct fetch *job, const char *address)
{
    make_request(job, address, NULL, NULL, NULL);
}
static void complete(struct fetch *job)
{
    for (size_t tries = 0; job->context && tries < 2000; tries++) {
        for (size_t i = 0; i < scheme_count; i++) {
            int before = operations;
            unsigned blocked_before = blocked_reads;
            ++poll_number;
            ops->poll(schemes[i]);
            unsigned batch = (unsigned)(operations - before);
            if (batch > largest_batch) largest_batch = batch;
            assert(batch <= 12 && blocked_reads - blocked_before <= 1);
        }
    }
    assert(!job->context && job->removed == 1);
}
static struct fetch fetch(const char *url)
{
    struct fetch job;
    make(&job, url);
    assert(ops->start(job.context));
    complete(&job);
    return job;
}

static void check_header_size(size_t size, size_t read_size, bool accepted)
{
    static const char prefix[] = "HTTP/1.1 200 OK\r\nSet-Cookie: test=a\r\nSet-Cookie: second=b\r\n"
                                 "Connection-Allowlist-Report-Only: ";
    static const char suffix[] = "\r\nContent-Length: 4\r\n\r\n";
    size_t padding = size - (sizeof(prefix) - 1) - (sizeof(suffix) - 1);
    char *response = malloc(size + sizeof("page"));
    assert(response);
    memcpy(response, prefix, sizeof(prefix) - 1);
    memset(response + sizeof(prefix) - 1, 'a', padding);
    memcpy(response + size - (sizeof(suffix) - 1), suffix, sizeof(suffix) - 1);
    memcpy(response + size, "page", sizeof("page"));
    configure(response);
    fragment = read_size;
    struct fetch job = fetch(https);
    if (accepted) {
        assert(job.finished && !job.error[0] && job.headers == 6 && job.policy_bytes == padding);
        assert(job.code == 200 && !strcmp(job.body, "page"));
    } else {
        assert(!strcmp(job.error, "HTTP response headers exceed 128 KiB.") && !job.finished && !job.headers && !job.length);
    }
    assert(closes == 1);
    free(response);
}

static void check_field_count(void)
{
    char response[8192] = "HTTP/1.1 200 OK\r\n";
    char *end = response + strlen(response);
    for (unsigned i = 0; i < 1024; i++) {
        memcpy(end, "X: a\r\n", 6);
        end += 6;
    }
    strcpy(end, "\r\npage");
    configure(response);
    fragment = 512;
    struct fetch job = fetch(http);
    assert(job.finished && job.headers == 1026 && !strcmp(job.body, "page"));
    strcpy(end, "X: b\r\n\r\npage");
    configure(response);
    fragment = 512;
    job = fetch(http);
    assert(!strcmp(job.error, "too many HTTP response header fields") && !job.headers && !job.length);
}

static struct fetch form(const char *url, const char *post, struct fetch_multipart_data *parts, const char **headers)
{
    struct fetch job;
    configure("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
    make_request(&job, url, post, parts, headers);
    assert(ops->start(job.context));
    complete(&job);
    return job;
}

static size_t gzip_member(const char *body, size_t size, unsigned char *dest, size_t capacity)
{
    z_stream z = {0};
    assert(deflateInit2(&z, 6, Z_DEFLATED, MAX_WBITS + 16, 8, Z_DEFAULT_STRATEGY) == Z_OK);
    z.next_in = (Bytef *)body;
    z.avail_in = (uInt)size;
    z.next_out = dest;
    z.avail_out = (uInt)capacity;
    assert(deflate(&z, Z_FINISH) == Z_STREAM_END);
    size_t used = z.total_out;
    assert(deflateEnd(&z) == Z_OK);
    return used;
}

static struct fetch gzip_response(const unsigned char *body, size_t size, const char *framing,
                                  size_t read_size, bool count_fill, bool cancel)
{
    size_t cap = 1024 + size;
    char *response = malloc(cap);
    assert(response);
    int n = snprintf(response, cap, "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n%s\r\n", framing);
    assert(n > 0 && (size_t)n + size <= cap);
    memcpy(response + n, body, size);
    configure(""); /* Binary wire data includes zero bytes. */
    wire = response;
    wire_left = (size_t)n + size;
    fragment = read_size;
    struct fetch job;
    make(&job, https);
    job.count_fill = count_fill;
    job.cancel_on_data = cancel;
    assert(ops->start(job.context));
    complete(&job);
    assert(closes == 1);
    free(response);
    return job;
}

static void check_http_gzip(void)
{
    unsigned char members[256], chunk[512];
    size_t n = gzip_member("first", 5, members, sizeof(members));
    size_t m = gzip_member(" second", 7, members + n, sizeof(members) - n);
    char length[70];
    snprintf(length, sizeof(length), "Content-Length: %zu\r\n", n + m);
    struct fetch job = gzip_response(members, n+m, length, 1, false, false);
    assert(job.finished && !job.error[0] && !strcmp(job.body, "first second"));
    assert(strstr(request, "Accept-Encoding: gzip\r\n"));
    job = gzip_response(members, n+m, "", 16384, false, false);
    assert(job.finished && !strcmp(job.body, "first second"));
    int start = snprintf((char *)chunk, sizeof(chunk), "%zx\r\n", n + m);
    memcpy(chunk + start, members, n+m);
    memcpy(chunk + start + n+m, "\r\n0\r\n\r\n", 7);
    job = gzip_response(chunk, start+n+m+7, "Transfer-Encoding: chunked\r\n", 5, false, false);
    assert(job.finished && !strcmp(job.body, "first second"));
    job = gzip_response(chunk, start+n+m+5, "Transfer-Encoding: chunked\r\n", 64, false, false);
    assert(job.error[0] && !job.finished);
    job = gzip_response(members, n+m-1, length, 2, false, false);
    assert(job.error[0] && !job.finished);
    job = gzip_response(members, n+m-1, "", 256, false, false);
    assert(strstr(job.error, "Truncated HTTP gzip") && !job.finished);
    members[n+m-8] ^= 1; /* Damage only the second member's CRC. */
    job = gzip_response(members, n+m, length, 2, false, false);
    assert(strstr(job.error, "Invalid HTTP gzip") && !job.finished);
    members[n+m-8] ^= 1;
    job = gzip_response(members, n, "", 3, false, true);
    assert(job.length && !job.finished && !job.error[0]);

    size_t limit = 16u * 1024 * 1024;
    char *large = malloc(limit + 1);
    unsigned char *compressed = malloc(32768);
    assert(large && compressed);
    memset(large, 'z', limit + 1);
    for (size_t extra = 0; extra < 2; extra++) {
        n = gzip_member(large, limit + extra, compressed, 32768);
        snprintf(length, sizeof(length), "Content-Length: %zu\r\n", n);
        job = gzip_response(compressed, n, length, 16384, true, false);
        assert(job.length == limit);
        if (extra) assert(strstr(job.error, "Decoded HTTP body exceeds") && !job.finished);
        else assert(job.finished && !job.error[0]);
    }
    free(compressed);
    free(large);
    puts("PASS streaming gzip with partial, chunked and EOF bodies, concatenated members, CRC, abort and 16 MiB decoded limit");
}

static void check_form_requests(void)
{
    nsurl *page;
    assert(nsurl_create("https://example.org/start?private=1", &page) == NSERROR_OK);
    referrer = page;
    const char *headers[] = {"Accept: application/json", NULL};
    const char payload[] = "q=two+words&literal=%26";
    struct fetch job = form("https://example.org/send?scope=web#fragment", payload, NULL, headers);
    assert(job.finished && !job.error[0] && secure && connects == 1 && closes == 1);
    assert(strstr(request, "POST /send?scope=web HTTP/1.1\r\n"));
    assert(strstr(request, "\r\nAccept: application/json\r\n"));
    assert(strstr(request, "\r\nContent-Type: application/x-www-form-urlencoded\r\n"));
    assert(strstr(request, "\r\nContent-Length: 23\r\nOrigin: https://example.org\r\n"));
    assert(!strcmp(strstr(request, "\r\n\r\n") + 4, payload));

    job = form(https, "", NULL, NULL);
    assert(job.finished && strstr(request, "POST /p HTTP/1.1") && strstr(request, "Content-Length: 0\r\n"));
    job = form(https, NULL, NULL, headers);
    assert(job.finished && strstr(request, "GET /p HTTP/1.1") && !strstr(request, "Content-Length:"));
    job = form(http, payload, NULL, NULL);
    assert(job.error[0] && !connects);
    struct fetch_multipart_data parts = {0};
    job = form(https, NULL, &parts, NULL);
    assert(job.error[0] && !connects);
    const char *invalid[] = {"Accept: one\r\nTwo: three", NULL};
    job = form(https, NULL, NULL, invalid);
    assert(job.error[0] && !connects);
    char body[65538];
    memset(body, 'q', sizeof(body) - 1); body[sizeof(body) - 1] = 0;
    job = form(https, body, NULL, NULL);
    assert(job.error[0] && !connects);
    body[65535] = 0;
    job = form(https, body, NULL, NULL);
    assert(job.error[0] && !connects);
    nsurl_unref(page);
    referrer = NULL;
    puts("PASS URLencoded and empty POST, Accept, partial writes, size, encoding and origin checks");
}

static void check_navigation_cookies(void)
{
    configure("HTTP/1.1 302 Found\r\nLocation: /p\r\nSet-Cookie: pref=one; Path=/; Secure; HttpOnly\r\n"
              "Set-Cookie: detail=two; Path=/p; Max-Age=200\r\nSet-Cookie: other=bad; Domain=another.org\r\n"
              "Set-Cookie: __Host-invalid=bad; Secure\r\n\r\n");
    assert(fetch(https).redirect[0]);
    configure("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
    assert(fetch(https).finished && strstr(request, "Cookie: detail=two; pref=one\r\n"));
    configure("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
    assert(fetch(http).finished && !strstr(request, "Cookie:"));
    configure("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
    top_level = false;
    assert(fetch(https).finished && !strstr(request, "Cookie:"));
    top_level = true;
    configure("HTTP/1.1 200 OK\r\nSet-Cookie: pref=; Max-Age=0; Path=/\r\n"
              "Set-Cookie: detail=; Expires=Thu, 01 Jan 1970 00:00:00 GMT; Path=/p\r\nContent-Length: 0\r\n\r\n");
    assert(fetch(https).finished);
    configure("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
    assert(fetch(https).finished && !strstr(request,"Cookie:"));
    puts("PASS document cookies on redirects, path order, expiry, origin isolation and credentialless subresources");
}

static void cookie_visit(const char *host, const char *initiator, const char *response_fields)
{
    char url[512], response[2048];
    nsurl *source = NULL;
    snprintf(url, sizeof(url), "https://%s/p", host);
    if (initiator) assert(nsurl_create(initiator, &source) == NSERROR_OK);
    referrer = source;
    expected_peer = host;
    snprintf(response, sizeof(response), "HTTP/1.1 200 OK\r\n%sContent-Length: 0\r\n\r\n", response_fields);
    configure(response);
    assert(fetch(url).finished);
    referrer = NULL;
    expected_peer = "example.org";
    if (source) nsurl_unref(source);
}

static void check_domain_cookies(void)
{
    const char *consent = "https://consent.example.co.uk/choice";
    cookie_visit("www.example.co.uk", NULL,
        "Set-Cookie: shared=yes; Domain=.ExAmPlE.Co.Uk; Secure; Path=/\r\n"
        "Set-Cookie: local=one; Secure; Path=/\r\n"
        "Set-Cookie: suffix=no; Domain=co.uk\r\n"
        "Set-Cookie: sibling=no; Domain=consent.example.co.uk\r\n"
        "Set-Cookie: __Host-escaped=no; Secure; Domain=example.co.uk; Path=/\r\n");
    cookie_visit("consent.example.co.uk", "https://www.example.co.uk:81/search", "");
    assert(strstr(request, "Cookie: shared=yes\r\n"));
    cookie_visit("www.example.co.uk", consent, "");
    assert(strstr(request, "shared=yes") && strstr(request, "local=one") && !strstr(request, "=no"));
    cookie_visit("consent.example.co.uk", "https://other.co.uk", "");
    assert(!strstr(request, "Cookie:"));
    cookie_visit("consent.example.co.uk", "http://www.example.co.uk", "");
    assert(!strstr(request, "Cookie:"));
    top_level = false;
    cookie_visit("consent.example.co.uk", consent, "Set-Cookie: subresource=no; Domain=example.co.uk\r\n");
    assert(!strstr(request, "Cookie:"));
    top_level = true;
    cookie_visit("consent.example.co.uk", consent, "Set-Cookie: shared=; Domain=example.co.uk; Path=/; Max-Age=0\r\n");
    assert(strstr(request, "Cookie: shared=yes\r\n"));
    cookie_visit("www.example.co.uk", consent, "");
    assert(strstr(request, "Cookie: local=one\r\n"));

    cookie_visit("one.github.io", NULL, "Set-Cookie: p=no; Domain=github.io\r\n");
    cookie_visit("two.github.io", NULL, "");
    assert(!strstr(request, "Cookie:"));
    cookie_visit("a.city.kawasaki.jp", NULL, "Set-Cookie: exception=yes; Domain=city.kawasaki.jp\r\n");
    cookie_visit("b.city.kawasaki.jp", "https://a.city.kawasaki.jp/", "");
    assert(strstr(request, "Cookie: exception=yes\r\n"));
    cookie_visit("a.foo.kawasaki.jp", NULL, "Set-Cookie: wildcard=no; Domain=foo.kawasaki.jp\r\n");
    cookie_visit("b.foo.kawasaki.jp", NULL, "");
    assert(!strstr(request, "Cookie:"));
    cookie_visit("127.0.0.1", NULL, "Set-Cookie: ip=no; Domain=0.0.1\r\n");
    cookie_visit("127.0.0.1", NULL, "");
    assert(!strstr(request, "Cookie:"));
    puts("PASS consent across sibling hosts/ports, host-only cookies, public/private/wildcard/exception suffixes and address isolation");
}

int main(void)
{
    assert(corestrings_init() == NSERROR_OK);
    assert(zenith_fetch_register() == NSERROR_OK && scheme_count == 2);
    configure("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"
              "Transfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n3\r\ndef\r\n0\r\nX-End: yes\r\n\r\n");
    delay_write = true;
    struct fetch job = fetch(http);
    assert(blocked_write_poll != 0);
    assert(job.code == 200 && job.headers == 4 && job.finished == 1 && !strcmp(job.body, "abcdef"));
    assert(!secure && closes == 1 && strstr(request, "GET /p?q=1 HTTP/1.1\r\nHost: example.org:81\r\n"));
    puts("PASS partial sends, fragmented interim headers/chunks/trailers and URL target");

    configure("HTTP/1.1 304 Not Modified\r\nETag: \"updated\"\r\n\r\n");
    job = fetch(https);
    assert(job.code == 304 && job.headers == 3 && job.not_modified && !job.finished && !job.length);
    check_form_requests();
    check_navigation_cookies();
    check_domain_cookies();
    check_http_gzip();
    check_header_size(12420, 6209, true); /* The terminating CRLF begins a fresh read. */
    check_header_size(128 * 1024, 16384, true);
    check_header_size(128 * 1024 + 1, 16384, false);
    check_field_count();
    puts("PASS large, split and exact-limit HTTP headers; oversized and excessive-field blocks rejected before delivery");

    const char *errors[] = {
        "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n123",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 9\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 16777217\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 16777217\r\nContent-Encoding: gzip\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Encoding: gzip\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Encoding: br\r\n\r\n",
        "HTTP/1.1 404 Missing\r\nContent-Encoding: gzip, br\r\n\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nab",
        "HTTP/1.1 302 Found\r\nLocation: file:///etc/passwd\r\n\r\n",
        "HTTP/1.1 302 Found\r\nLocation: http://example.org/login\r\n\r\n",
    };
    for (size_t i = 0; i < sizeof(errors) / sizeof(*errors); i++) {
        configure(errors[i]);
        job = fetch(https);
        assert(secure && job.error[0] && !job.finished && !job.redirect[0] && closes == 1);
    }
    configure("HTTP/1.1 301 Moved\r\nLocation: ../next\r\n\r\n");
    job = fetch(https);
    assert(!strcmp(job.redirect, "https://example.org/next") && !job.error[0] && closes == 1);
    char long_location[4098], redirect_response[4200];
    memset(long_location, 'a', sizeof(long_location));
    long_location[0] = '/';
    long_location[400] = 0;
    snprintf(redirect_response, sizeof(redirect_response), "HTTP/1.1 302 Found\r\nLocation: %s\r\n\r\n", long_location);
    configure(redirect_response);
    job = fetch(https);
    assert(!strncmp(job.redirect, "https://example.org", 19) && !strcmp(job.redirect + 19, long_location));
    long_location[400] = 'a';
    long_location[sizeof(long_location) - 1] = 0;
    snprintf(redirect_response, sizeof(redirect_response), "HTTP/1.1 302 Found\r\nLocation: %s\r\n\r\n", long_location);
    configure(redirect_response);
    fragment = 1024;
    job = fetch(https);
    assert(!job.redirect[0] && job.error[0]);
    configure("");
    job = fetch("https://reader:secret@example.org/");
    assert(!connects && !closes && job.error[0]);
    puts("PASS malformed and truncated responses, body limits and redirect policy");

    configure("HTTP/1.0 200 OK\r\n\r\nbody");
    job = fetch(https);
    assert(job.finished == 1 && !strcmp(job.body, "body") && secure && closes == 1);
    for (int i = 0; i < 2; i++) {
        configure("");
        connect_result = i ? -28 : -5;
        job = fetch(https);
        assert(connects == 1 && secure && !closes && !job.finished);
        assert(!strcmp(job.error, i ? "transfer limit reached" : "certificate check failed"));
    }

    configure("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n12345");
    make(&job, http);
    struct fetch queued;
    make(&queued, https);
    assert(ops->start(job.context) && ops->start(queued.context));
    ops->abort(queued.context);
    job.cancel_on_data = true;
    complete(&job);
    assert(!job.finished && job.length && closes == 1 && connects == 1 && !queued.context);
    configure("HTTP/1.1 204 No Content\r\n\r\n");
    job = fetch(http);
    assert(job.finished == 1 && closes == 1);
    puts("PASS TLS and resource errors, queued/active cancellation and subsequent navigation");

    concurrent = true;
    for (unsigned same_scheme = 0; same_scheme <= 1; ++same_scheme) {
        struct fetch slow, fast, third;
        memset(offsets, 0, sizeof(offsets));
        opened = retired = blocked_reads = 0;
        release_slow = false;
        make(&slow, same_scheme ? "https://example.org:81/slow" : http);
        make(&fast, https); make(&third, https);
        assert(ops->start(slow.context) && ops->start(fast.context) && !ops->start(third.context));
        ops->abort(third.context);
        complete(&fast);
        assert(opened == 2 && retired == 1 && blocked_reads && slow.context && !slow.finished);
        assert(!strcmp(fast.body, "fast"));
        release_slow = true;
        complete(&slow);
        assert(retired == 2 && !strcmp(slow.body, "slow"));
    }
    assert(largest_batch > 1);
    puts("PASS bounded batches and independent parallel responses past a stalled peer on either scheme");

    for (size_t i = 0; i < scheme_count; i++) {
        ops->finalise(schemes[i]);
        lwc_string_unref(schemes[i]);
    }
    assert(corestrings_fini() == NSERROR_OK);
    return 0;
}
