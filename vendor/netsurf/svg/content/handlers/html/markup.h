#ifndef NETSURF_HTML_MARKUP_H
#define NETSURF_HTML_MARKUP_H
#include <dom/dom.h>

/* Serialise a node or its children without changing its document. */
dom_exception html_serialize_markup(dom_node *node, bool include_node, size_t limit, dom_string **out);
#endif
