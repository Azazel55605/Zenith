#include "content/handlers/javascript/duktape/duktape.h"

static void check_compiler_constants(void)
{
    /* The classic-script bytecode has 65,536 constant indices. The property
     * after the 256-entry linear search must keep the same valid index after
     * the compiler rewinds its declarations pass. */
    const size_t repetitions = 66000;
    char *source = malloc(8192 + repetitions * 7);
    assert(source);
    char *next = source;
    next += sprintf(next, "function read(o){");
    for (unsigned i = 0; i < 320; i++)
        next += sprintf(next, "o.k%u;", i);
    for (size_t i = 0; i < repetitions; i++) {
        memcpy(next, "o.tail;", 7);
        next += 7;
    }
    next += sprintf(next, "return o.tail} read({tail:42})");
    duk_context *ctx = duk_create_heap_default();
    assert(ctx);
    assert(duk_peval_lstring(ctx, source, (size_t)(next - source)) == DUK_EXEC_SUCCESS);
    assert(duk_get_int(ctx, -1) == 42);
    duk_destroy_heap(ctx);
    free(source);
    puts("PASS repeated property constants retain their values across compiler passes");
}
