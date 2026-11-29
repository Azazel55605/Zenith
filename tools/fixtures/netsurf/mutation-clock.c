/* Sample the clock only for observable markup mutations. Link with --wrap=time. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <dom/dom.h>

static time_t now = 100;
static unsigned reads, seen;
static dom_event *saved;

time_t __wrap_time(time_t *out)
{
    reads++;
    if (out) *out = now;
    return now;
}

static dom_string *name(const char *text)
{
    dom_string *value;
    assert(dom_string_create((const uint8_t *)text, strlen(text), &value) == DOM_NO_ERR);
    return value;
}

static void inserted(dom_event *event, void *context)
{
    unsigned int stamp;
    (void)context;
    time_t created = now++;
    assert(dom_event_get_timestamp(event, &stamp) == DOM_NO_ERR && stamp == created);
    dom_event_ref(event);
    if (saved) dom_event_unref(saved);
    saved = event;
    seen++;
}

static void append(dom_document *document, dom_element *parent, dom_string *tag)
{
    dom_element *child;
    dom_node *added;
    assert(dom_document_create_element(document, tag, &child) == DOM_NO_ERR);
    assert(dom_node_append_child(parent, child, &added) == DOM_NO_ERR);
    dom_node_unref(added);
    dom_node_unref(child);
}

int main(void)
{
    dom_document *doc;
    dom_element *root;
    dom_event_listener *listener;
    dom_event *event;
    dom_string *tag = name("p"), *mutation = name("DOMNodeInserted"), *kind = name("Event");
    assert(dom_implementation_create_document(DOM_IMPLEMENTATION_CORE, NULL, "root",
                                               NULL, NULL, NULL, &doc) == DOM_NO_ERR);
    assert(dom_document_get_document_element(doc, &root) == DOM_NO_ERR);
    reads = 0;
    append(doc, root, tag);
    assert(reads > 0);

    dom_document_defer_unobserved_mutation_timestamps(doc);
    reads = 0;
    for (unsigned i = 0; i < 500; i++) append(doc, root, tag);
    assert(reads == 0);

    assert(dom_event_listener_create(inserted, NULL, &listener) == DOM_NO_ERR);
    assert(dom_event_target_add_event_listener(root, mutation, listener, true) == DOM_NO_ERR);
    append(doc, root, tag);
    assert(seen == 1 && reads > 0);
    unsigned int stamp;
    assert(dom_event_get_timestamp(saved, &stamp) == DOM_NO_ERR && stamp == 100);
    dom_event_unref(saved);
    saved = NULL;
    assert(dom_event_target_remove_event_listener(root, mutation, listener, true) == DOM_NO_ERR);
    dom_string *attribute_event = name("DOMAttrModified");
    assert(dom_event_target_add_event_listener(root, attribute_event, listener, false) == DOM_NO_ERR);
    assert(dom_element_set_attribute(root, tag, tag) == DOM_NO_ERR);
    assert(seen == 2);
    assert(dom_event_get_timestamp(saved, &stamp) == DOM_NO_ERR && stamp == 101);
    dom_event_unref(saved);
    assert(dom_event_target_remove_event_listener(root, attribute_event, listener, false) == DOM_NO_ERR);
    dom_string_unref(attribute_event);
    dom_event_listener_unref(listener);

    /* A public Event has a creation timestamp even if never dispatched. */
    assert(dom_document_event_create_event(doc, kind, &event) == DOM_NO_ERR);
    assert(dom_event_init(event, mutation, true, false) == DOM_NO_ERR);
    now++;
    assert(dom_event_get_timestamp(event, &stamp) == DOM_NO_ERR && stamp == 102);
    dom_event_unref(event);
    dom_string_unref(kind);
    dom_string_unref(mutation);
    dom_string_unref(tag);
    dom_node_unref(root);
    dom_node_unref(doc);
    puts("PASS unobserved markup mutations avoid clock reads and listener-visible timestamps stay stable");
    return 0;
}
