/* Drive the production matcher through its ordinary deadline callback while
 * scanning a long line of text. The clock is controlled so the test is
 * independent of host speed. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "duktape.h"

static unsigned polls;
static size_t allocations;

static void *count_alloc(void *heap, duk_size_t bytes)
{
    (void)heap;
    void *allocated = bytes ? malloc(bytes) : NULL;
    if (allocated) allocations++;
    return allocated;
}

static void count_free(void *heap, void *ptr)
{
    (void)heap;
    if (ptr) {
        assert(allocations > 0);
        allocations--;
        free(ptr);
    }
}

static void *count_realloc(void *heap, void *ptr, duk_size_t bytes)
{
    if (!ptr) return count_alloc(heap, bytes);
    if (bytes) return realloc(ptr, bytes);
    count_free(heap, ptr);
    return NULL;
}

static int running;

void dukky_compile_resource_limit(void *heap)
{
    (void)heap;
    assert(0 && "Unexpected compiler resource limit in RegExp deadline fixture");
}

duk_bool_t dukky_check_timeout(void *heap)
{
    (void)heap;
    return running && ++polls >= 4;
}

void dukky_trusted_compile(duk_context *ctx, duk_bool_t eval)
{
    (void)ctx;
    (void)eval;
    assert(0 && "this fixture performs no dynamic compilation");
}

int main(void)
{
    duk_context *ctx = duk_create_heap(count_alloc, count_realloc, count_free, NULL, NULL);
    assert(ctx);
    assert(duk_peval_string(ctx, "var text=Array(120001).join('a');"
                                 "(function scan(){return /az/u.test(text)})") == DUK_EXEC_SUCCESS);
    running = 1;
    assert(duk_pcall(ctx, 0) == DUK_EXEC_ERROR);
    running = 0;
    assert(polls == 4);
    assert(strstr(duk_safe_to_string(ctx, -1), "Unicode RegExp deadline"));
    duk_pop(ctx);
    assert(duk_peval_string(ctx, "/./u.test('b')") == DUK_EXEC_SUCCESS);
    assert(duk_get_boolean(ctx, -1));
    duk_destroy_heap(ctx);
    assert(allocations == 0);
    puts("PASS Unicode RegExp deadline interrupts native matching and preserves the next operation");
    return 0;
}
