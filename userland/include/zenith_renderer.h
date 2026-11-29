#ifndef ZENITH_RENDERER_H
#define ZENITH_RENDERER_H
#include "../sunbeam/zenith.h"

/* zenith-native-renderer-abi 1.0. The coordinator owns at most two live
 * children. Each child starts the same signed executable with --renderer.
 * Handle zero addresses the coordinator from inside a child. */
#define Z_RENDERER_MESSAGE_MAX (256UL * 1024)
#define Z_RENDERER_HEAP_MAX (256UL * 1024 * 1024)
static inline long zenith_renderer_utc_milliseconds(void) { return zenith_call(628, 1, 0, 0); }
static inline long zenith_renderer_spawn(void) { return zenith_call(673, 0, 0, 0); }
/* Complete FIFO messages. Success returns the byte count. -11 means empty
 * or full, -90 leaves an oversize message queued, -32 means the peer ended. */
static inline long zenith_renderer_send(long handle, const void *data, unsigned long bytes)
{ return zenith_call(674, handle, (unsigned long)data, bytes); }
static inline long zenith_renderer_receive(long handle, void *data, unsigned long capacity)
{ return zenith_call(675, handle, (unsigned long)data, capacity); }
static inline long zenith_renderer_close(long handle) { return zenith_call(676, handle, 0, 0); }
/* Zero while running, one plus the exit status after completion. */
static inline long zenith_renderer_status(long handle) { return zenith_call(677, handle, 0, 0); }
/* Supply only a document explicitly chosen by the user. NULL,0 revokes the
 * previous document, including access through already-open descriptors. */
static inline long zenith_renderer_grant_file(long handle, const char *path, unsigned long bytes)
{ return zenith_call(678, handle, (unsigned long)path, bytes); }
/* Maps writable, non-executable anonymous pages through the requested end.
 * The return value is the base of this invocation's private heap arena. */
static inline long zenith_renderer_heap(unsigned long bytes) { return zenith_call(679, bytes, 0, 0); }
#endif
