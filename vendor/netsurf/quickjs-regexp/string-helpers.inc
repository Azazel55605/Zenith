/* A regex operates on UTF-16 code units. The normal Duktape JS string uses
 * CESU-8, but existing C DOM bindings may deliver UTF-8 with four-byte
 * scalars. Canonicalize those inputs before the String algorithms use
 * Duktape's character-to-byte index cache. */
static unsigned zenith_regexp_flags(duk_hthread *thr)
{
	duk_xget_owndataprop_stridx_short(thr, 0, DUK_STRIDX_INT_BYTECODE);
	duk_hstring *bc = duk_known_hstring(thr, -1);
	unsigned flags = DUK_HSTRING_GET_DATA(bc)[0];
	duk_pop(thr);
	return flags;
}

static duk_bool_t zenith_regexp_unicode(duk_hthread *thr)
{
	return (zenith_regexp_flags(thr) & DUK_RE_FLAG_UNICODE) != 0;
}

static void zenith_push_cesu8(duk_hthread *thr, const uint8_t *start, size_t length)
{
	const uint8_t *p = start, *end = start + length;
	uint8_t *buf = duk_push_fixed_buffer(thr, length + length / 2 + 1), *out = buf;
	while (p < end) {
		duk_ucodepoint_t cp = duk_unicode_decode_xutf8_checked(thr, &p, start, end);
		out += duk_unicode_encode_cesu8(cp, out);
	}
	duk_push_lstring(thr, (const char *)buf, out - buf);
	duk_remove(thr, -2);
}

static duk_hstring *zenith_regexp_text(duk_hthread *thr, duk_idx_t input)
{
	duk_hstring *str = duk_known_hstring(thr, input);
	const uint8_t *bytes = DUK_HSTRING_GET_DATA(str);
	size_t length = DUK_HSTRING_GET_BYTELEN(str);
	if (!DUK_HSTRING_HAS_ASCII(str) && zenith_regexp_unicode(thr)) {
		if (length > 16 * 1024 * 1024)
			duk_error(thr, DUK_ERR_RANGE_ERROR, "Unicode RegExp input too large");
		for (size_t i = 0; i < length; i++) {
			if (bytes[i] >= 0xf0) {
				zenith_push_cesu8(thr, bytes, length);
				duk_replace(thr, input);
				return duk_known_hstring(thr, input);
			}
		}
	}
	return str;
}

/* AdvanceStringIndex after an empty RegExp match. */
static duk_uint_t zenith_regexp_advance(duk_hthread *thr, duk_idx_t input, duk_uint_t index)
{
	if (zenith_regexp_unicode(thr) && index + 1 < duk_get_length(thr, input)) {
		duk_codepoint_t hi = duk_char_code_at(thr, input, index);
		duk_codepoint_t lo = duk_char_code_at(thr, input, index + 1);
		if (hi >= 0xd800 && hi <= 0xdbff && lo >= 0xdc00 && lo <= 0xdfff)
			return index + 2;
	}
	return index + 1;
}
