/* Use libregexp's heap backtracking stack. Oversized non-Unicode patterns
 * retain the older compiler. Byte zero identifies the format and JS flags. */
#include "libregexp.h"
enum { ZENITH_REGEXP_MAX_PATTERN = 32768 };

struct zenith_regexp_context {
	duk_hthread *thr;
	uintptr_t frame;
	size_t allocated;
	unsigned polls, allocations;
	int limit_hit;
};

int lre_check_timeout(void *opaque)
{
	struct zenith_regexp_context *ctx = opaque;
	if (++ctx->polls >= 512 || DUK_USE_EXEC_TIMEOUT_CHECK(ctx->thr->heap->heap_udata))
		ctx->limit_hit = 1;
	return ctx->limit_hit;
}

int lre_check_stack_overflow(void *opaque, size_t extra)
{
	struct zenith_regexp_context *ctx = opaque;
	uintptr_t frame = (uintptr_t)__builtin_frame_address(0);
	if (extra > 65536 || ctx->frame - frame > 65536 - extra || DUK_USE_NATIVE_STACK_CHECK())
		ctx->limit_hit = 1;
	return ctx->limit_hit;
}

/* libregexp's temporary storage shares the document allocator. Free on size
 * zero explicitly, as required by its API regardless of host realloc policy. */
void *lre_realloc(void *opaque, void *ptr, size_t size)
{
	struct zenith_regexp_context *ctx = opaque;
	size_t *head = ptr ? (size_t *)ptr - 1 : NULL;
	size_t old = head ? *head : 0;
	if (!size) {
		ctx->allocated -= old;
		duk_free_raw(ctx->thr, head);
		return NULL;
	}
	if (size > 4 * 1024 * 1024 - (ctx->allocated - old) ||
	    ((++ctx->allocations & 31) == 0 && DUK_USE_EXEC_TIMEOUT_CHECK(ctx->thr->heap->heap_udata))) {
		ctx->limit_hit = 1;
		return NULL;
	}
	head = duk_realloc_raw(ctx->thr, head, size + sizeof(*head));
	if (!head) {
		ctx->limit_hit = 1;
		return NULL;
	}
	*head = size;
	ctx->allocated = ctx->allocated - old + size;
	return head + 1;
}

struct zenith_regexp_program {
	const uint8_t *code;
	int length;
	unsigned flags;
};

static duk_ret_t zenith_regexp_save(duk_hthread *thr, void *data)
{
	struct zenith_regexp_program *program = data;
	uint8_t *packed = duk_push_fixed_buffer(thr, (size_t)program->length + 1);
	packed[0] = (uint8_t)program->flags;
	memcpy(packed + 1, program->code, program->length);
	duk_buffer_to_string(thr, -1);
	return 1;
}

static void zenith_regexp_compile(duk_hthread *thr, duk_hstring *pattern, unsigned flags)
{
	struct zenith_regexp_context ctx = {thr, (uintptr_t)__builtin_frame_address(0), 0, 0, 0, 0};
	struct zenith_regexp_program program;
	const uint8_t *start = DUK_HSTRING_GET_DATA(pattern), *p = start;
	size_t length = DUK_HSTRING_GET_BYTELEN(pattern);
	const uint8_t *end = start + length;
	uint8_t *buf, *out, *code;
	char error[128];
	int status;
	if (length > ZENITH_REGEXP_MAX_PATTERN)
		duk_error(thr, DUK_ERR_RANGE_ERROR, "RegExp pattern too large");
	/* In legacy mode a literal surrogate pair is two independent atoms.
	 * Unicode mode combines the pair into a single pattern code point. */
	out = buf = duk_push_fixed_buffer(thr, length * 2 + 1);
	while (p < end) {
		duk_ucodepoint_t cp = duk_unicode_decode_xutf8_checked(thr, &p, start, end);
		if (!(flags & DUK_RE_FLAG_UNICODE) && cp > 0xffff) {
			cp -= 0x10000;
			out += duk_unicode_encode_xutf8(0xd800 + (cp >> 10), out);
			cp = 0xdc00 + (cp & 1023);
		} else if ((flags & DUK_RE_FLAG_UNICODE) && cp >= 0xd800 && cp <= 0xdbff && p < end) {
			const uint8_t *next = p;
			duk_ucodepoint_t lo = duk_unicode_decode_xutf8_checked(thr, &next, start, end);
			if (lo >= 0xdc00 && lo <= 0xdfff) {
				cp = 0x10000 + (cp - 0xd800) * 1024 + lo - 0xdc00;
				p = next;
			}
		}
		out += duk_unicode_encode_xutf8(cp, out);
	}
	*out = 0;
	code = lre_compile(&program.length, error, sizeof(error), (const char *)buf, out - buf,
	                   ((flags & DUK_RE_FLAG_UNICODE) ? LRE_FLAG_UNICODE : 0) |
	                   (flags & (DUK_RE_FLAG_GLOBAL | DUK_RE_FLAG_IGNORE_CASE | DUK_RE_FLAG_MULTILINE)), &ctx);
	if (!code)
		duk_error(thr, ctx.limit_hit ? DUK_ERR_RANGE_ERROR : DUK_ERR_SYNTAX_ERROR, "%s", error);
	program.code = code;
	program.flags = flags;
	/* Even a document heap exhaustion while interning the program must
	 * release the compiler-owned bytecode before propagating the exception. */
	status = duk_safe_call(thr, zenith_regexp_save, &program, 1, 1);
	lre_realloc(&ctx, code, 0);
	if (status != DUK_EXEC_SUCCESS)
		duk_throw(thr);
}

static void zenith_regexp_match(duk_hthread *thr, duk_hstring *input, const uint8_t *packed, int force_global)
{
	struct zenith_regexp_context ctx = {thr, (uintptr_t)__builtin_frame_address(0), 0, 0, 0, 0};
	const uint8_t *code = packed + 1, *str = DUK_HSTRING_GET_DATA(input);
	const uint8_t *p = str;
	size_t length = DUK_HSTRING_GET_BYTELEN(input);
	const uint8_t *end = str + length;
	duk_idx_t re = duk_get_top(thr) - 3, res, groups;
	int global = force_global || (packed[0] & DUK_RE_FLAG_GLOBAL);
	int wide = !DUK_HSTRING_HAS_ASCII(input);
	duk_double_t index;
	int n, rc, count, i;
	uint8_t **capture;
	const char *names;
	if (length > 16 * 1024 * 1024)
		duk_error(thr, DUK_ERR_RANGE_ERROR, "Unicode RegExp input too large");
	if (DUK_USE_EXEC_TIMEOUT_CHECK(thr->heap->heap_udata))
		duk_error(thr, DUK_ERR_RANGE_ERROR, "Unicode RegExp deadline");
	duk_get_prop_stridx_short(thr, re, DUK_STRIDX_LAST_INDEX);
	index = duk_to_number(thr, -1);
	duk_pop(thr);
	if (!global || !(index > 0)) index = 0;
	n = (int)length;
	if (wide) {
		uint16_t *buf = duk_push_fixed_buffer(thr, (length + 1) * sizeof(*buf));
		n = 0;
		while (p < end) {
			duk_ucodepoint_t cp = duk_unicode_decode_xutf8_checked(thr, &p, str, end);
			if ((n & 16383) == 0 && DUK_USE_EXEC_TIMEOUT_CHECK(thr->heap->heap_udata))
				duk_error(thr, DUK_ERR_RANGE_ERROR, "Unicode RegExp deadline");
			if (cp > 0xffff) {
				cp -= 0x10000;
				buf[n++] = 0xd800 + (cp >> 10);
				cp = 0xdc00 + (cp & 1023);
			}
			buf[n++] = (uint16_t)cp;
		}
		str = (const uint8_t *)buf;
	}
	capture = duk_push_fixed_buffer(thr, sizeof(*capture) * lre_get_alloc_count(code));
	rc = index >= (double)n + 1 ? 0 : lre_exec(capture, code, str, (int)index, n, wide, &ctx);
	if (rc < 0)
		duk_error(thr, DUK_ERR_RANGE_ERROR, rc == LRE_RET_TIMEOUT ? "Unicode RegExp deadline" : "Unicode RegExp memory limit");
	if (global) {
		duk_push_uint(thr, rc ? (duk_uint_t)((capture[1] - str) >> wide) : 0);
		duk_put_prop_stridx_short(thr, re, DUK_STRIDX_LAST_INDEX);
	}
	if (!rc) {
		duk_push_null(thr);
	} else {
		res = duk_push_array(thr);
		duk_push_uint(thr, (duk_uint_t)((capture[0] - str) >> wide));
		duk_xdef_prop_stridx_short_wec(thr, res, DUK_STRIDX_INDEX);
		duk_dup(thr, re + 1);
		duk_xdef_prop_stridx_short_wec(thr, res, DUK_STRIDX_INPUT);
		count = lre_get_capture_count(code);
		names = lre_get_groupnames(code);
		if (names) duk_push_bare_object(thr); else duk_push_undefined(thr);
		groups = duk_normalize_index(thr, -1);
		for (i = 0; i < count; i++) {
			if (!capture[2*i] || !capture[2*i+1]) {
				duk_push_undefined(thr);
			} else if (!wide) {
				duk_push_lstring(thr, (const char *)capture[2*i], capture[2*i+1] - capture[2*i]);
			} else {
				const uint16_t *a = (const uint16_t *)capture[2*i], *b = (const uint16_t *)capture[2*i+1];
				uint8_t *base = duk_push_fixed_buffer(thr, (size_t)(b-a)*3 + 1), *dst = base;
				while (a < b) dst += duk_unicode_encode_xutf8(*a++, dst);
				duk_push_lstring(thr, (const char *)base, dst - base);
				duk_remove(thr, -2);
			}
			if (i && names) {
				if (*names) {
					zenith_push_cesu8(thr, (const uint8_t *)names, strlen(names));
					duk_dup(thr, -1);
					if (!duk_has_prop(thr, groups) || !duk_is_undefined(thr, -2)) {
						duk_dup(thr, -2);
						duk_put_prop(thr, groups);
					} else {
						duk_pop(thr);
					}
				}
				names += strlen(names) + LRE_GROUP_NAME_TRAILER_LEN;
			}
			duk_push_uint(thr, (duk_uint_t)i);
			duk_swap_top(thr, -2);
			duk_def_prop(thr, res, DUK_DEFPROP_HAVE_VALUE | DUK_DEFPROP_SET_WEC);
		}
		duk_push_literal(thr, "groups");
		duk_swap_top(thr, -2);
		duk_def_prop(thr, res, DUK_DEFPROP_HAVE_VALUE | DUK_DEFPROP_SET_WEC);
	}
	duk_replace(thr, re);
	duk_set_top(thr, re + 1);
}
