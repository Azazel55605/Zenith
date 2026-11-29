#ifndef ZENITH_NETSURF_FETCH_H
#define ZENITH_NETSURF_FETCH_H
#include <stddef.h>
#include "utils/errors.h"
#include "utils/nsurl.h"

/* Register once after netsurf_init, before navigating the first window. */
nserror zenith_fetch_register(void);
char *zenith_document_cookies(nsurl *url);
void zenith_document_set_cookie(nsurl *url, const char *value, size_t length);
#endif
