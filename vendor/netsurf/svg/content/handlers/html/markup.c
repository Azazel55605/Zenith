/* HTML fragment serialization shared by DOM accessors and inline SVG images. */
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "html/markup.h"

struct output {
    char *data;
    size_t used, capacity, limit;
    dom_exception error;
};

static void append(struct output *o, const char *s, size_t len)
{
    if (o->error || !len)
        return;
    if (len > o->limit - o->used) {
        o->error = DOM_DOMSTRING_SIZE_ERR;
        return;
    }
    size_t needed = o->used + len;
    if (needed > o->capacity) {
        size_t capacity = o->capacity ? o->capacity * 2 : 256;
        if (capacity < needed)
            capacity = needed;
        if (capacity > o->limit)
            capacity = o->limit;
        char *data = realloc(o->data, capacity);
        if (!data) {
            o->error = DOM_NO_MEM_ERR;
            return;
        }
        o->data = data;
        o->capacity = capacity;
    }
    memcpy(o->data + o->used, s, len);
    o->used += len;
}

#define LITERAL(o, s) append(o, s, sizeof(s) - 1)
static void escaped(struct output *o, dom_string *value, bool attribute, bool raw)
{
    if (!value)
        return;
    const char *s = dom_string_data(value);
    size_t len = dom_string_byte_length(value), start = 0;
    if (raw) {
        append(o, s, len);
        return;
    }
    for (size_t i = 0; i < len; i++) {
        const char *entity;
        size_t width = 1;
        if (s[i] == '&')
            entity = "&amp;";
        else if (s[i] == '"' && attribute)
            entity = "&quot;";
        else if (s[i] == '<')
            entity = "&lt;";
        else if (s[i] == '>')
            entity = "&gt;";
        else if ((unsigned char)s[i] == 0xc2 && i + 1 < len && (unsigned char)s[i + 1] == 0xa0) {
            width = 2;
            entity = "&nbsp;";
        } else
            continue;
        append(o, s + start, i - start);
        append(o, entity, strlen(entity));
        i += width - 1;
        start = i + 1;
    }
    append(o, s + start, len - start);
}

static bool word_in(const char *words, const char *word, size_t len)
{
    for (const char *p = words; *p;) {
        size_t size = strcspn(p, " ");
        if (size == len && !strncasecmp(p, word, len))
            return true;
        p += size;
        if (*p)
            p++;
    }
    return false;
}

static void attributes(struct output *o, dom_node *node)
{
    dom_namednodemap *map = NULL;
    dom_ulong count = 0;
    o->error = dom_node_get_attributes(node, &map);
    if (!o->error && map)
        o->error = dom_namednodemap_get_length(map, &count);
    for (dom_ulong i = 0; !o->error && i < count; i++) {
        dom_node *attr = NULL;
        dom_string *name = NULL, *value = NULL;
        o->error = dom_namednodemap_item(map, i, &attr);
        if (!o->error)
            o->error = dom_node_get_node_name(attr, &name);
        if (!o->error)
            o->error = dom_node_get_node_value(attr, &value);
        if (!o->error && name) {
            LITERAL(o, " ");
            append(o, dom_string_data(name), dom_string_byte_length(name));
            LITERAL(o, "=\"");
            escaped(o, value, true, false);
            LITERAL(o, "\"");
        }
        dom_string_unref(value);
        dom_string_unref(name);
        dom_node_unref(attr);
    }
    if (map)
        dom_namednodemap_unref(map);
}

static void serialize(struct output *o, dom_node *node, bool include, bool raw_parent, unsigned depth)
{
    if (depth > 96) {
        o->error = DOM_DOMSTRING_SIZE_ERR;
        return;
    }
    dom_node_type type;
    dom_string *value = NULL, *ns = NULL, *name = NULL;
    dom_document_fragment *fragment = NULL;
    dom_node *child = NULL;
    bool html = false, raw = false, skip_children = false;
    o->error = dom_node_get_node_type(node, &type);
    if (o->error)
        return;
    if (type == DOM_ELEMENT_NODE) {
        o->error = dom_node_get_namespace(node, &ns);
        if (!o->error)
            o->error = dom_node_get_node_name(node, &name);
        if (o->error || !name)
            goto done;
        html = !ns || !strcmp(dom_string_data(ns), "http://www.w3.org/1999/xhtml");
        const char *tag = dom_string_data(name);
        size_t len = dom_string_byte_length(name);
        if (include) {
            LITERAL(o, "<");
            if (html) {
                for (size_t i = 0; i < len; i++) {
                    char c = tag[i];
                    if (c >= 'A' && c <= 'Z')
                        c += 'a' - 'A';
                    append(o, &c, 1);
                }
            } else
                append(o, tag, len);
            if (!o->error)
                attributes(o, node);
            LITERAL(o, ">");
        }
        if (html) {
            skip_children = word_in("area base basefont bgsound br col embed frame hr img input keygen "
                                    "link meta param source track wbr",
                                    tag, len);
            raw = word_in("style script xmp iframe noembed noframes plaintext", tag, len);
            if (!o->error && word_in("template", tag, len))
                o->error = dom_html_template_get_content(node, &fragment);
        }
    } else if (type == DOM_TEXT_NODE || type == DOM_CDATA_SECTION_NODE || type == DOM_COMMENT_NODE) {
        o->error = dom_node_get_node_value(node, &value);
        if (!o->error && include) {
            if (type == DOM_COMMENT_NODE)
                LITERAL(o, "<!--");
            escaped(o, value, false, raw_parent || type == DOM_COMMENT_NODE);
            if (type == DOM_COMMENT_NODE)
                LITERAL(o, "-->");
        }
        goto done;
    }
    if (!o->error && !skip_children)
        o->error = dom_node_get_first_child(fragment ? (dom_node *)fragment : node, &child);
    while (!o->error && child) {
        dom_node *next = NULL;
        serialize(o, child, true, raw, depth + 1);
        if (!o->error)
            o->error = dom_node_get_next_sibling(child, &next);
        dom_node_unref(child);
        child = next;
    }
    if (!o->error && include && name && !skip_children) {
        LITERAL(o, "</");
        const char *tag = dom_string_data(name);
        for (size_t i = 0; i < dom_string_byte_length(name); i++) {
            char c = tag[i];
            if (html && c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
            append(o, &c, 1);
        }
        LITERAL(o, ">");
    }
done:
    dom_node_unref(child);
    dom_node_unref(fragment);
    dom_string_unref(value);
    dom_string_unref(name);
    dom_string_unref(ns);
}

dom_exception html_serialize_markup(dom_node *node, bool include_node, size_t limit, dom_string **out)
{
    struct output o = {.limit = limit};
    *out = NULL;
    serialize(&o, node, include_node, false, 0);
    if (!o.error)
        o.error = dom_string_create((const uint8_t *)(o.data ? o.data : ""), o.used, out);
    free(o.data);
    return o.error;
}
