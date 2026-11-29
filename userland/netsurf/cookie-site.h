/* Schemeful same-site checks use both ICANN and private public suffixes. */
static const char suffix_rules[] =
#include "../../vendor/netsurf/public-suffixes.inc"
;

/* The packed sorted lines avoid a relocation and a pointer for each PSL rule. */
static bool cookie_suffix_rule(const char *rule)
{
    size_t low = 0, high = sizeof(suffix_rules) - 1, length = strlen(rule);
    while (low < high) {
        size_t start = low + (high - low) / 2;
        while (start > low && suffix_rules[start - 1] != '\n') start--;
        const char *line = suffix_rules + start;
        size_t size = (size_t)(strchr(line, '\n') - line);
        int order = strncasecmp(rule, line, length < size ? length : size);
        if (!order) {
            if (length == size) return true;
            order = length < size ? -1 : 1;
        }
        if (order < 0) high = start;
        else low = start + size + 1;
    }
    return false;
}

static bool cookie_dns_name(const char *host)
{
    if (!*host || strlen(host) > 253) return false;
    for (const char *label = host; ; ) {
        size_t size = strcspn(label, ".");
        if (!size || size > 63 || label[0] == '-' || label[size - 1] == '-') return false;
        bool numeric = true;
        for (size_t i = 0; i < size; i++) {
            unsigned char c = lower((unsigned char)label[i]);
            if (c >= '0' && c <= '9') continue;
            if (c != '-' && (c < 'a' || c > 'z')) return false;
            numeric = false;
        }
        if (!label[size]) {
            /* IP literals cannot delegate cookies. Treat hexadecimal IPv4
             * spellings conservatively too, whether or not the URL canonicalized them. */
            return !numeric && !(size > 2 && label[0] == '0' && lower(label[1]) == 'x' &&
                                  strspn(label + 2, "0123456789abcdefABCDEF") == size - 2);
        }
        label += size + 1;
    }
}

/* Returns the registrable domain in a normalized DNS name. No registrable
 * domain exists when the host is a public suffix or has just one label. */
static const char *cookie_registrable_domain(const char *host)
{
    if (!cookie_dns_name(host)) return NULL;
    const char *previous = NULL;
    char key[256];
    for (const char *label = host; ; ) {
        const char *dot = strchr(label, '.');
        key[0] = '!';
        strcpy(key + 1, label);
        if (cookie_suffix_rule(key)) return label;
        if (!dot || cookie_suffix_rule(label)) return previous;
        key[0] = '*';
        strcpy(key + 1, dot);
        if (cookie_suffix_rule(key)) return previous;
        previous = label;
        label = dot + 1;
    }
}

static bool cookie_domain_matches(const char *host, const char *domain)
{
    size_t h = strlen(host), d = strlen(domain);
    return !strcasecmp(host, domain) ||
           (h > d && host[h - d - 1] == '.' && !strcasecmp(host + h - d, domain) &&
            cookie_dns_name(host));
}
