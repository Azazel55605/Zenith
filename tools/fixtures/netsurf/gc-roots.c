#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "duktape.h"

static size_t live_allocations, scratch_attempts, scratch_releases;
static void *scratch_pointer;
static int observe, deny;
static void *allocate(void *udata, duk_size_t bytes)
{
    (void)udata;
    int scratch = observe && bytes == 16384 * sizeof(void *);
    if (scratch) {
        scratch_attempts++;
        if (deny) return NULL;
    }
    void *ptr = malloc(bytes);
    if (ptr) live_allocations++;
    if (scratch) scratch_pointer = ptr;
    return ptr;
}
static void release(void *udata, void *ptr)
{
    (void)udata;
    if (!ptr) return;
    if (ptr == scratch_pointer) {
        scratch_releases++;
        scratch_pointer = NULL;
    }
    assert(live_allocations);
    live_allocations--;
    free(ptr);
}
static void *resize(void *udata, void *ptr, duk_size_t size)
{
    if (!ptr) return allocate(udata, size);
    if (size) return realloc(ptr, size);
    release(udata, ptr);
    return NULL;
}
duk_bool_t dukky_check_timeout(void *udata) { (void)udata; return 0; }
void dukky_compile_resource_limit(void *udata) { (void)udata; }
void dukky_trusted_compile(duk_context *ctx, duk_bool_t eval) { (void)ctx; (void)eval; }
static void evaluate(duk_context *ctx, const char *source)
{
    if (duk_peval_string(ctx, source) != DUK_EXEC_SUCCESS) {
        fprintf(stderr, "%s\n", duk_safe_to_string(ctx, -1));
        abort();
    }
    duk_pop(ctx);
}
int main(void)
{
    duk_context *ctx = duk_create_heap(allocate, resize, release, NULL, NULL);
    assert(ctx);
    evaluate(ctx,
        "var root = {}, rescued = null;"
        "function graph() { var a={x:0}, p=a; for(var i=1;i<=2048;i++) p=p.next={x:i};"
        "p.next=a; return a; }"
        "root.deep=graph();"
        "function check(a) { var p=a; for(var i=0;i<=2048;i++,p=p.next)"
        "if(p.x!==i)throw Error('broken chain'); if(p!==a)throw Error('broken cycle'); }");
    for (deny = 0; deny <= 1; deny++) {
        evaluate(ctx, "void (function(){ var f=graph(); Duktape.fin(f,function(a){rescued=a;}); })()");
        size_t attempts = scratch_attempts, releases = scratch_releases;
        observe = 1;
        duk_gc(ctx, 0);
        observe = 0;
        assert(scratch_attempts == attempts + 1);
        assert(scratch_releases == releases + (deny ? 0 : 1));
        evaluate(ctx, "check(root.deep);check(rescued);Duktape.fin(rescued,void 0);rescued=null");
    }
    /* Exercise a large set of deep siblings as well as the simple chain. */
    deny = 0;
    evaluate(ctx, "var wide = {}, w = wide;"
                  "for(var i=0;i<245;i++)w=w.next={}; w.branches=[];"
                  "for(var i=0;i<18000;i++){var b={};w.branches.push(b);"
                  "for(var k=0;k<12;k++)b=b.next={};b.value=i;}"
                  "w=null;b=null;");
    observe = 1;
    duk_gc(ctx, 0);
    observe = 0;
    evaluate(ctx, "var w=wide;for(var i=0;i<245;i++)w=w.next;"
                  "for(var i=0;i<w.branches.length;i++){var p=w.branches[i];"
                  "for(var k=0;k<12;k++)p=p.next;if(p.value!==i)throw Error('lost branch');}");
    duk_destroy_heap(ctx);
    assert(live_allocations == 0);
    puts("PASS deep cyclic graphs and finalizer rescue with temporary GC storage available and refused");
}
