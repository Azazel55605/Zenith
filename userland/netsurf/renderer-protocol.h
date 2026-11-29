#ifndef NEBULA_RENDERER_PROTOCOL_H
#define NEBULA_RENDERER_PROTOCOL_H

#include <stdint.h>
#include "../include/zenith_graphics.h"
#include "../ui/ui.h"

/* Private to this signed image. Each authenticated endpoint serves exactly one
 * tab. Wire records contain values only and sizes are checked before use. */
enum renderer_op {
    R_OPEN = 1,
    R_NAVIGATE,
    R_VIEW,
    R_INPUT,
    R_ACTION,
    R_FIND,
    R_GRANT,
    R_LINK,
    R_HISTORY,
    R_HISTORY_GO,
    R_PROFILE,
    R_STATE,
    R_FRAME,
    R_NEW_TAB,
    R_LINK_REPLY,
    R_HISTORY_REPLY,
    R_COPY
};
enum { RENDERER_COUNT = 2, R_URL = 2048, R_BAND_BYTES = 128 * 1024 };
struct renderer_command {
    uint32_t type, generation;
    int a, b, c, d;
    struct zenith_gui_event input;
    struct zui_theme theme;
    char text[R_URL];
};
struct renderer_state {
    uint32_t type, document;
    int sx, sy, ex, ey, caret_x, caret_y, caret_height;
    int loading, back, forward, kind, policy, source, find_missing;
    unsigned compile_errors, runtime_errors, attempts;
    unsigned last_compile, last_runtime, runtime_callback;
    float scale;
    char current[R_URL], committed[R_URL], script_page[R_URL], title[96], status[256];
    char card_url[R_URL], card_name[96], card_detail[96];
};
struct renderer_band {
    uint32_t type, generation, first, count, frame, width, height, document;
    uint32_t pixels[R_BAND_BYTES / 4];
};
enum { R_CLIP_LIMIT = 1 << 20, R_CLIP_CHUNK = 32768 };
struct renderer_clip {
    uint32_t type, request, total, offset;
    char text[R_CLIP_CHUNK];
};
struct renderer_history {
    uint32_t type, generation;
    int which, count;
    char titles[8][128];
};
#endif
