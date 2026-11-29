/* Renderer-local session cookies for first-party navigations and eligible
 * same-origin page requests. The HTTP transport owns all cookie headers. */
#include <time.h>
#include "utils/time.h"
#include "cookie-site.h"

enum { COOKIE_COUNT = 32, COOKIE_FIELD = 4096 };
struct navigation_cookie {
    char *domain, *path, *pair;
    bool host_only, tls, http_only;
    size_t name_length;
    time_t expires;
};
static struct navigation_cookie cookies[COOKIE_COUNT];

static void forget_cookie(struct navigation_cookie *c)
{
    free(c->domain);
    free(c->path);
    free(c->pair);
    *c = (struct navigation_cookie){0};
}

static char *trim_cookie_field(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    return s;
}

static bool cookie_path_matches(const char *path, const char *rule)
{
    size_t n = strlen(rule);
    return n && !strncmp(path, rule, n) && (!path[n] || path[n] == '/' || rule[n - 1] == '/');
}

static bool navigation_cookie_context(const struct web_fetch *f)
{
    const nsurl *source = NULL;
    if (!fetch_navigation_context(f->parent, &source)) return f->page_credentials;
    if (!source) return true;
    if (!nsurl_compare(source, f->url, NSURL_SCHEME)) return false;
    if (nsurl_compare(source, f->url, NSURL_HOST)) return true;
    lwc_string *from = nsurl_get_component(source, NSURL_HOST);
    lwc_string *to = nsurl_get_component(f->url, NSURL_HOST);
    const char *from_site = from ? cookie_registrable_domain(lwc_string_data(from)) : NULL;
    const char *to_site = to ? cookie_registrable_domain(lwc_string_data(to)) : NULL;
    bool same_site = from_site && to_site && !strcasecmp(from_site, to_site);
    if (from) lwc_string_unref(from);
    if (to) lwc_string_unref(to);
    return same_site;
}

static void store_cookie(char *request_path, const char *host, bool tls, char *value, time_t now,
                         bool from_script)
{
    char *attrs = strchr(value, ';');
    if (attrs) *attrs++ = 0;
    char *pair = trim_cookie_field(value);
    char *equals = strchr(pair, '=');
    if (!equals || equals == pair) return;
    for (char *p = pair; p < equals; p++) if (!token_char((unsigned char)*p)) return;
    for (char *p = equals + 1; *p; p++)
        if ((unsigned char)*p < 0x21 || (unsigned char)*p > 0x7e || *p == ',' || *p == '\\') return;

    bool secure = false, http_only = false, domain = false, explicit_root = false, same_site_none = false;
    const char *cookie_domain = host;
    bool host_only = true;
    char *path = NULL;
    time_t expires = 0;
    long long age = 0;
    bool has_age = false, has_expires = false;
    while (attrs) {
        char *next = strchr(attrs, ';');
        if (next) *next++ = 0;
        char *key = trim_cookie_field(attrs);
        char *arg = strchr(key, '=');
        if (arg) { *arg++ = 0; arg = trim_cookie_field(arg); }
        key = trim_cookie_field(key);
        if (!strcasecmp(key, "Domain")) {
            if (!arg) return;
            if (*arg == '.') arg++;
            if (!*arg || !cookie_domain_matches(host, arg)) return;
            /* A public suffix can only keep its own host-only cookie. IP
             * literals and non-DNS hostnames stay host-only as well. */
            host_only = cookie_registrable_domain(arg) == NULL;
            if (host_only && strcasecmp(arg, host)) return;
            cookie_domain = host + strlen(host) - strlen(arg);
            domain = true;
        } else if (!strcasecmp(key, "Path") && arg && *arg == '/') {
            path = arg;
            explicit_root = strcmp(arg, "/") == 0;
        } else if (!strcasecmp(key, "Secure")) secure = true;
        else if (!strcasecmp(key, "HttpOnly")) http_only = true;
        else if (!strcasecmp(key, "Max-Age") && arg && *arg) {
            char *end;
            long long parsed = strtoll(arg, &end, 10);
            if (!*end && (*arg == '-' || (*arg >= '0' && *arg <= '9'))) {
                has_age = true; age = parsed;
            }
        } else if (!strcasecmp(key, "Expires") && arg) {
            time_t date;
            if (nsc_strntimet(arg, strlen(arg), &date) == NSERROR_OK) { expires = date; has_expires = true; }
        } else if (!strcasecmp(key, "SameSite") && arg && !strcasecmp(arg, "None")) same_site_none = true;
        attrs = next;
    }
    if (from_script && http_only) return;
    bool host_prefix = !strncasecmp(pair, "__Host-", 7);
    if ((secure && !tls) || (same_site_none && !secure) || ((host_prefix || !strncasecmp(pair, "__Secure-", 9) ||
        !strncasecmp(pair, "__Http-", 7)) && (!secure || !tls))) return;
    if (host_prefix && (domain || !explicit_root)) return;
    if ((!strncasecmp(pair, "__Http-", 7) || !strncasecmp(pair, "__Host-Http-", 12)) && !http_only) return;
    size_t name_length = (size_t)(equals - pair);
    /* RFC 6265 default path excludes the rightmost slash, except at root. */
    char *slash = strrchr(request_path, '/');
    size_t path_length = path ? strlen(path) :
        (slash && slash > request_path ? (size_t)(slash - request_path) : 1);
    if (!path) path = (*request_path == '/') ? request_path : "/";
    if (path_length > COOKIE_FIELD) return;
    struct navigation_cookie *slot = NULL;
    for (size_t i = 0; i < COOKIE_COUNT; i++) {
        struct navigation_cookie *c = &cookies[i];
        if (c->pair && c->expires && c->expires <= now) forget_cookie(c);
        if (!c->pair) { if (!slot) slot = c; continue; }
        if (c->tls == tls && c->host_only == host_only && !strcasecmp(c->domain, cookie_domain) &&
            strlen(c->path) == path_length &&
            !strncmp(c->path, path, path_length) && c->name_length == name_length &&
            !strncmp(c->pair, pair, name_length)) {
            if (from_script && c->http_only) return;
            slot = c;
            break;
        }
    }
    if (!slot) return;
    if (has_age && age <= 0) { forget_cookie(slot); return; }
    if (has_age) expires = now + (age > 34560000 ? 34560000 : age);
    if (!has_age && has_expires && expires <= now) { forget_cookie(slot); return; }
    struct navigation_cookie fresh = {
        .domain = strdup(cookie_domain), .host_only = host_only, .tls = tls, .path = strndup(path, path_length), .pair = strdup(pair),
        .name_length = name_length, .expires = expires, .http_only = http_only
    };
    if (!fresh.domain || !fresh.path || !fresh.pair) { forget_cookie(&fresh); return; }
    forget_cookie(slot);
    *slot = fresh;
}

static void remember_response_cookies(struct web_fetch *f)
{
    if (!navigation_cookie_context(f)) return;
    const char *headers = f->buffers->http.head_copy;
    const char *first = headers;
    while ((first = strstr(first, "\r\n")) != NULL) {
        first += 2;
        if (!strncasecmp(first, "Set-Cookie:", 11)) break;
    }
    if (!first) return;
    char *path;
    size_t unused;
    if (nsurl_get(f->url, NSURL_PATH, &path, &unused) != NSERROR_OK) return;
    lwc_string *host = nsurl_get_component(f->url, NSURL_HOST);
    time_t now = time(NULL);
    for (const char *line = first, *end; (end = strstr(line, "\r\n")); line = end + 2) {
        size_t n = (size_t)(end - line);
        if (n <= 11 || n - 11 > COOKIE_FIELD || strncasecmp(line, "Set-Cookie:", 11)) continue;
        char *field = strndup(line + 11, n - 11);
        if (field) { store_cookie(path, lwc_string_data(host), f->tls, field, now, false); free(field); }
    }
    lwc_string_unref(host);
    free(path);
}

static char *cookie_string(nsurl *url, bool tls, bool for_script)
{
    char *path;
    size_t unused;
    if (nsurl_get(url, NSURL_PATH, &path, &unused) != NSERROR_OK) return NULL;
    lwc_string *host = nsurl_get_component(url, NSURL_HOST);
    if (!host) { free(path); return NULL; }
    struct navigation_cookie *order[COOKIE_COUNT];
    size_t count = 0, length = 0;
    time_t now = time(NULL);
    for (size_t i = 0; i < COOKIE_COUNT; i++) {
        struct navigation_cookie *c = &cookies[i];
        if (!c->pair || (for_script && c->http_only) || (c->expires && c->expires <= now) || c->tls != tls ||
            (c->host_only ? strcasecmp(lwc_string_data(host), c->domain) != 0 :
                            !cookie_domain_matches(lwc_string_data(host), c->domain)) ||
            !cookie_path_matches(path, c->path)) continue;
        size_t bytes = strlen(c->pair) + (count ? 2 : 0);
        if (length + bytes > 8192) continue;
        size_t j = count;
        while (j && strlen(order[j - 1]->path) < strlen(c->path)) { order[j] = order[j - 1]; j--; }
        order[j] = c; count++; length += bytes;
    }
    lwc_string_unref(host);
    free(path);
    if (!count) return NULL;
    char *header = malloc(8 + length + 3);
    if (!header) return NULL;
    char *out = for_script ? header : stpcpy(header, "Cookie: ");
    for (size_t i = 0; i < count; i++) {
        if (i) out = stpcpy(out, "; ");
        out = stpcpy(out, order[i]->pair);
    }
    if (for_script) *out = 0;
    else strcpy(out, "\r\n");
    return header;
}

static char *navigation_cookie_header(struct web_fetch *f)
{
    return navigation_cookie_context(f) ? cookie_string(f->url, f->tls, false) : NULL;
}

char *zenith_document_cookies(nsurl *url)
{
    enum nsurl_scheme_type scheme = nsurl_get_scheme_type(url);
    if (scheme != NSURL_SCHEME_HTTP && scheme != NSURL_SCHEME_HTTPS) return NULL;
    return cookie_string(url, scheme == NSURL_SCHEME_HTTPS, true);
}

void zenith_document_set_cookie(nsurl *url, const char *bytes, size_t length)
{
    enum nsurl_scheme_type scheme = nsurl_get_scheme_type(url);
    if ((scheme != NSURL_SCHEME_HTTP && scheme != NSURL_SCHEME_HTTPS) || !length || length > COOKIE_FIELD ||
            memchr(bytes, 0, length) || memchr(bytes, '\r', length) || memchr(bytes, '\n', length)) return;
    lwc_string *host = nsurl_get_component(url, NSURL_HOST);
    if (!host) return;
    char *path;
    size_t unused;
    if (nsurl_get(url, NSURL_PATH, &path, &unused) == NSERROR_OK) {
        char *value = strndup(bytes, length);
        if (value) {
            store_cookie(path, lwc_string_data(host), scheme == NSURL_SCHEME_HTTPS, value, time(NULL), true);
            free(value);
        }
        free(path);
    }
    lwc_string_unref(host);
}
