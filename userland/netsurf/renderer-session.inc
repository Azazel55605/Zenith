/* Included by the frontend so that an isolated engine uses exactly the same
 * navigation, keyboard, pointer, source and find callbacks as a local engine. */
struct renderer_packet {
    struct renderer_packet *next;
    size_t length;
    unsigned char data[];
};
struct renderer_queue {
    struct renderer_packet *head, *tail;
    unsigned count;
};
static struct renderer_queue outbox[TABS_MAX], child_outbox;
static struct renderer_band wire;
static struct {
    struct gui_window *owner;
    uint32_t generation, frame, next;
    uint32_t *pixels;
    size_t capacity;
} incoming;
static struct gui_window *displayed_tab;
static uint32_t sending_copy;

static void discard_packets(struct renderer_queue *q)
{
    while (q->head) {
        struct renderer_packet *p = q->head;
        q->head = p->next;
        free(p);
    }
    *q = (struct renderer_queue){0};
}

static bool flush_packets(long endpoint, struct renderer_queue *q)
{
    while (q->head) {
        struct renderer_packet *p = q->head;
        long rc = zenith_renderer_send(endpoint, p->data, p->length);
        if (rc == -11)
            return true;
        if (rc < 0)
            return false;
        q->head = p->next;
        if (!q->head)
            q->tail = NULL;
        q->count--;
        free(p);
    }
    return true;
}

static bool queue_packet(long endpoint, struct renderer_queue *q, const void *data, size_t length)
{
    if (!q->head) {
        long rc = zenith_renderer_send(endpoint, data, length);
        if (rc >= 0)
            return true;
        if (rc != -11)
            return false;
    }
    if (q->count == 128)
        return false;
    struct renderer_packet *p = malloc(sizeof(*p) + length);
    if (!p)
        return false;
    p->next = NULL;
    p->length = length;
    memcpy(p->data, data, length);
    if (q->tail)
        q->tail->next = p;
    else
        q->head = p;
    q->tail = p;
    q->count++;
    return true;
}

static void renderer_stop(struct gui_window *g)
{
    if (g->endpoint)
        zenith_renderer_close(g->endpoint);
    discard_packets(&outbox[g - W.slots]);
    free(g->copy_buffer);
    g->copy_buffer = NULL;
    g->copy_size = g->copy_received = 0;
    g->copy_requested = false;
    g->endpoint = 0;
    g->spawning = false;
    if (incoming.owner == g)
        incoming.owner = NULL;
    if (displayed_tab == g)
        displayed_tab = NULL;
}

static void renderer_lost(struct gui_window *g)
{
    renderer_stop(g);
    g->renderer_failed = true;
    g->loading = false;
    g->page_dirty = true;
    g->caret_height = 0;
    copy_text(g->status, sizeof(g->status), "This tab stopped. Reload to try again.");
    repaint(g);
}

static void renderer_send(struct gui_window *g, const void *data, size_t n)
{
    if (g->endpoint && !queue_packet(g->endpoint, &outbox[g - W.slots], data, n))
        renderer_lost(g);
}

/* Send the view of saved pages used to build the trusted start document
 * only when the coordinator navigates there. The child cannot request a
 * profile, and only the coordinator performs profile reads and writes. */
static bool renderer_home_profile(struct gui_window *g)
{
    struct {
        uint32_t type;
        struct nebula_profile profile;
    } *p = malloc(sizeof(*p));
    if (!p)
        return false;
    p->type = R_PROFILE;
    p->profile = W.profile;
    renderer_send(g, p, sizeof(*p));
    free(p);
    return g->endpoint > 0;
}

static void renderer_message(struct gui_window *g, int op, int a, int b, const char *text)
{
    struct renderer_command m = {.type = op, .generation = W.view_generation, .a = a, .b = b};
    if (text)
        copy_text(m.text, sizeof(m.text), text);
    if (((op == R_NAVIGATE && !strcmp(m.text, NEBULA_START_URL)) ||
         (op == R_ACTION && a == RELOAD && !strcmp(g->current, NEBULA_START_URL))) &&
        !renderer_home_profile(g)) {
        renderer_lost(g);
        return;
    }
    if (op == R_NAVIGATE && a && g->endpoint) {
        /* Only a coordinator address-bar/CLI decision can grant a new file.
         * A hyperlink, redirect or child-created tab cannot grant a path. */
        nsurl *url = NULL;
        char *path = NULL;
        if (nsurl_create(m.text, &url) == NSERROR_OK) {
            if (nsurl_get_scheme_type(url) == NSURL_SCHEME_FILE)
                netsurf_nsurl_to_path(url, &path);
            nsurl_unref(url);
        }
        zenith_renderer_grant_file(g->endpoint, path, path ? strlen(path) : 0);
        copy_text(g->chosen_file, sizeof(g->chosen_file), path);
        free(path);
    }
    renderer_send(g, &m, sizeof(m));
}

static bool renderer_emit(int op, int a, int b, const char *text)
{
    struct renderer_command m = {.type = op, .generation = W.view_generation, .a = a, .b = b};
    if (text)
        copy_text(m.text, sizeof(m.text), text);
    if (queue_packet(0, &child_outbox, &m, sizeof(m)))
        return true;
    W.done = true;
    return false;
}

static bool renderer_start(struct gui_window *g, const char *address, bool chosen)
{
    if (g->endpoint)
        return true;
    int live = 0;
    struct gui_window *oldest = NULL;
    for (int i = 0; i < W.count; i++) {
        struct gui_window *other = W.tabs[i];
        if (other == g || (!other->endpoint && !other->spawning))
            continue;
        live++;
        if (other != active_tab() && (!oldest || other->used_at < oldest->used_at))
            oldest = other;
    }
    if (live >= RENDERER_COUNT) {
        if (!oldest)
            return false;
        sleep_tab(oldest);
    }
    if (address != g->current)
        copy_text(g->current, sizeof(g->current), address);
    if (chosen) {
        nsurl *url = NULL;
        char *path = NULL;
        if (nsurl_create(address, &url) == NSERROR_OK) {
            if (nsurl_get_scheme_type(url) == NSURL_SCHEME_FILE)
                netsurf_nsurl_to_path(url, &path);
            nsurl_unref(url);
        }
        copy_text(g->chosen_file, sizeof(g->chosen_file), path);
        free(path);
    }
    long ep = zenith_renderer_spawn();
    if (ep == -11) {
        /* A cancelled child keeps its kernel slot until teardown completes. */
        g->spawning = true;
        g->sleeping = false;
        g->spawn_after = zui_motion_clock() + 50;
        return true;
    }
    if (ep <= 0) {
        renderer_lost(g);
        return false;
    }
    g->endpoint = ep;
    g->presented_remote = 0;
    g->spawning = false;
    g->sleeping = g->renderer_failed = false;
    g->loading = true;
    g->remote = (struct renderer_state){0};
    if (g->remote_script) {
        nsurl_unref(g->remote_script);
        g->remote_script = NULL;
    }
    if (!strcmp(address, NEBULA_START_URL) && !renderer_home_profile(g)) {
        renderer_lost(g);
        return false;
    }
    if (g->script_scope)
        renderer_message(g, R_GRANT, 0, 0, nsurl_access(g->script_scope));
    if (*g->chosen_file)
        zenith_renderer_grant_file(g->endpoint, g->chosen_file, strlen(g->chosen_file));
    struct zui_rect page = page_rect();
    struct renderer_command m = {.type = R_OPEN, .a = page.w, .b = page.h, .c = g->wake_sy, .theme = W.ui.theme};
    copy_text(m.text, sizeof(m.text), address);
    renderer_send(g, &m, sizeof(m));
    return g->endpoint > 0;
}

static void renderer_viewport(void)
{
    struct zui_rect page = page_rect();
    W.view_generation++;
    incoming.owner = displayed_tab = NULL;
    for (int i = 0; i < W.count; ++i) {
        struct gui_window *g = W.tabs[i];
        g->copy_requested = false;
        free(g->copy_buffer);
        g->copy_buffer = NULL;
        g->copy_received = g->copy_size = 0;
        if (!g->endpoint)
            continue;
        struct renderer_command m = {.type = R_VIEW,
                                     .generation = W.view_generation,
                                     .a = page.w,
                                     .b = page.h,
                                     .c = (g == active_tab()),
                                     .theme = W.ui.theme};
        renderer_send(g, &m, sizeof(m));
    }
}

static void renderer_input(struct gui_window *g, const struct zenith_gui_event *e)
{
    struct renderer_command m = {.type = R_INPUT, .generation = W.view_generation, .input = *e};
    if (g->copy_requested && e->type == Z_GUI_KEY) {
        if (++g->copy_request == 0)
            ++g->copy_request;
        m.a = g->copy_request;
        free(g->copy_buffer);
        g->copy_buffer = NULL;
        g->copy_received = g->copy_size = 0;
    }
    if (e->type != Z_GUI_KEY) {
        struct zui_rect page = page_rect();
        m.input.x -= page.x;
        m.input.y -= page.y;
    }
    renderer_send(g, &m, sizeof(m));
}

/* The kernel allows up to 1 MiB of selected text. Bind the ordered chunks
 * to the specific foreground Ctrl+C before touching the system clipboard. */
static void renderer_copy(const char *data, size_t n)
{
    if (!sending_copy || !n || n > R_CLIP_LIMIT)
        return;
    static struct renderer_clip part;
    part.type = R_COPY;
    part.request = sending_copy;
    part.total = n;
    for (size_t at = 0; at < n;) {
        size_t count = n - at < sizeof(part.text) ? n - at : sizeof(part.text);
        part.offset = at;
        memcpy(part.text, data + at, count);
        if (!queue_packet(0, &child_outbox, &part, offsetof(struct renderer_clip, text) + count)) {
            W.done = true;
            return;
        }
        at += count;
    }
}

static bool receive_selection(struct gui_window *g, size_t n)
{
    size_t header = offsetof(struct renderer_clip, text);
    if (n <= header || n > header + R_CLIP_CHUNK)
        return false;
    struct {
        uint32_t type, request, total, offset;
    } prefix;
    _Static_assert(sizeof(prefix) == offsetof(struct renderer_clip, text), "clipboard header size");
    memcpy(&prefix, &wire, header);
    if (g != active_tab() || !g->copy_requested || prefix.request != g->copy_request)
        return true;
    size_t length = n - header;
    if (prefix.total == 0 || prefix.total > R_CLIP_LIMIT || prefix.offset != g->copy_received ||
        prefix.offset > prefix.total || length > prefix.total - prefix.offset)
        return false;
    if (!g->copy_buffer) {
        g->copy_buffer = malloc(prefix.total);
        if (!g->copy_buffer) {
            g->copy_requested = false;
            return true;
        }
        g->copy_size = prefix.total;
    }
    if (prefix.total != g->copy_size)
        return false;
    memcpy(g->copy_buffer + prefix.offset, (char *)&wire + header, length);
    g->copy_received += length;
    if (g->copy_received == g->copy_size) {
        copy_to_clipboard(g->copy_buffer, g->copy_size);
        free(g->copy_buffer);
        g->copy_buffer = NULL;
        g->copy_received = g->copy_size = 0;
        g->copy_requested = false;
    }
    return true;
}

/* Only a complete frame with the active viewport's generation becomes visible.
 * No coordinates or lengths from a renderer address the desktop framebuffer. */
static bool receive_band(struct gui_window *g, size_t n)
{
    struct zui_rect page = page_rect();
    if (n < offsetof(struct renderer_band, pixels))
        return false;
    if (g != active_tab() || wire.generation != W.view_generation)
        return true;
    if (wire.width != (unsigned)page.w || wire.height != (unsigned)page.h || !wire.width || !wire.height ||
        wire.first >= wire.height || !wire.count || wire.count > wire.height - wire.first ||
        wire.width > R_BAND_BYTES / 4 / wire.count)
        return false;
    size_t pixels = (size_t)wire.width * wire.count;
    if (n != offsetof(struct renderer_band, pixels) + pixels * 4)
        return false;
    if (!wire.first) {
        size_t total = (size_t)page.w * page.h;
        if (total > incoming.capacity) {
            uint32_t *tmp = realloc(incoming.pixels, total * 4);
            if (!tmp)
                return false;
            incoming.pixels = tmp;
            incoming.capacity = total;
        }
        incoming.owner = g;
        incoming.generation = wire.generation;
        incoming.frame = wire.frame;
        incoming.next = 0;
    }
    if (incoming.owner != g || incoming.generation != wire.generation || incoming.frame != wire.frame ||
        incoming.next != wire.first)
        return false;
    memcpy(incoming.pixels + (size_t)wire.first * wire.width, wire.pixels, pixels * 4);
    incoming.next += wire.count;
    if (incoming.next == wire.height) {
        uint32_t *old = W.page;
        size_t cap = W.page_capacity;
        W.page = incoming.pixels;
        W.page_capacity = incoming.capacity;
        incoming.pixels = old;
        incoming.capacity = cap;
        incoming.owner = NULL;
        W.page_w = page.w;
        W.page_h = page.h;
        displayed_tab = g;
        if (wire.document && g->presented_remote != wire.document) {
            g->presented_remote = wire.document;
            g->present_document = true;
        }
        repaint(g);
    }
    return true;
}

static bool renderer_has_frame(struct gui_window *g, struct zui_rect page)
{
    return displayed_tab == g && W.page_w == page.w && W.page_h == page.h;
}

static void get_state(struct gui_window *g, const struct renderer_state *s)
{
    /* All strings are length-delimited by their fixed destination fields. */
    bool visit = g->remote.document != s->document && s->document;
    if (strcmp(g->remote.script_page, s->script_page)) {
        if (g->remote_script)
            nsurl_unref(g->remote_script);
        g->remote_script = NULL;
        if (*s->script_page)
            nsurl_create(s->script_page, &g->remote_script);
    }
    bool url_changed = strcmp(g->remote.current, s->current) != 0;
    bool title_changed = strcmp(g->remote.title, s->title) != 0;
    g->remote = *s;
    g->sx = s->sx;
    g->sy = s->sy;
    g->ex = s->ex;
    g->ey = s->ey;
    g->caret_x = s->caret_x;
    g->caret_y = s->caret_y;
    g->caret_height = s->caret_height;
    g->loading = s->loading;
    g->find_missing = s->find_missing;
    if (s->scale >= .5f && s->scale <= 3.f)
        g->scale = s->scale;
    if (url_changed) {
        copy_text(g->current, sizeof(g->current), s->current);
        if (!g->address_focus)
            reset_address(g, s->current);
    }
    if (title_changed)
        title(g, s->title);
    copy_text(g->status, sizeof(g->status), s->status);
    if (strcmp(g->card.url, s->card_url)) {
        copy_text(g->card.url, sizeof(g->card.url), s->card_url);
        copy_text(g->card.name, sizeof(g->card.name), s->card_name);
        copy_text(g->card.detail, sizeof(g->card.detail), s->card_detail);
        g->card.open = *s->card_url != 0;
    }
    if (visit && profile_url(g))
        nebula_profile_visit(&W.profile, profile_url(g), g->title);
    W.ui.dirty = 1;
}

static bool read_reply(struct gui_window *g, size_t n)
{
    if (n < sizeof(uint32_t))
        return false;
    if (wire.type == R_FRAME)
        return receive_band(g, n);
    if (wire.type == R_COPY)
        return receive_selection(g, n);
    if (wire.type == R_STATE && n == sizeof(struct renderer_state)) {
        struct renderer_state s;
        memcpy(&s, &wire, sizeof(s));
        s.current[sizeof(s.current) - 1] = s.committed[sizeof(s.committed) - 1] = 0;
        s.script_page[sizeof(s.script_page) - 1] = s.title[sizeof(s.title) - 1] = 0;
        s.status[sizeof(s.status) - 1] = s.card_url[sizeof(s.card_url) - 1] = 0;
        s.card_detail[sizeof(s.card_detail) - 1] = s.card_name[sizeof(s.card_name) - 1] = 0;
        if (s.kind < PAGE_INTERNAL || s.kind > PAGE_MIXED || s.caret_x < 0 || s.caret_x > INT_MAX / 2 ||
            s.caret_y < 0 || s.caret_y > INT_MAX / 2 || s.sx < 0 || s.sy < 0 || s.caret_height < 0 ||
            s.caret_height > 10000)
            return false;
        get_state(g, &s);
        return true;
    }
    if (wire.type == R_HISTORY_REPLY && n == sizeof(struct renderer_history)) {
        struct renderer_history h;
        memcpy(&h, &wire, sizeof(h));
        if (g != active_tab() || h.generation != history_generation)
            return true;
        if (h.count < 0 || h.count > HISTORY_ROWS || (h.which != POPOVER_BACK && h.which != POPOVER_FORWARD))
            return false;
        W.entry_count = h.count;
        for (int i = 0; i < h.count; i++) {
            h.titles[i][sizeof(h.titles[i]) - 1] = 0;
            copy_text(history_titles[i], sizeof(history_titles[i]), h.titles[i]);
        }
        W.popover = h.count ? h.which : POPOVER_NONE;
        repaint(g);
        return true;
    }
    if (n != sizeof(struct renderer_command))
        return false;
    struct renderer_command m;
    memcpy(&m, &wire, sizeof(m));
    m.text[sizeof(m.text) - 1] = 0;
    if (m.type == R_NEW_TAB) {
        if (!strncmp(m.text, "http://", 7) || !strncmp(m.text, "https://", 8) || !strncmp(m.text, "file://", 7))
            new_tab(m.text, g == active_tab() && m.a, NULL);
        return true;
    }
    if (m.type == R_LINK_REPLY) {
        if (g == active_tab() && m.generation == W.view_generation && *m.text) {
            if (W.context_link)
                nsurl_unref(W.context_link);
            W.context_link = NULL;
            if (nsurl_create(m.text, &W.context_link) == NSERROR_OK)
                W.popover = POPOVER_LINK;
            repaint(g);
        }
        return true;
    }
    return false;
}

static void renderer_pump(void)
{
    for (int i = 0; i < W.count; ++i) {
        struct gui_window *g = W.tabs[i];
        if (g->spawning && zui_motion_clock() >= g->spawn_after) {
            if (renderer_start(g, g->current, false) && g->endpoint)
                renderer_viewport();
        }
        if (!g->endpoint)
            continue;
        if (!flush_packets(g->endpoint, &outbox[g - W.slots])) {
            renderer_lost(g);
            continue;
        }
        for (int j = 0; j < 8 && g->endpoint; ++j) {
            long n = zenith_renderer_receive(g->endpoint, &wire, sizeof(wire));
            if (n == -11)
                break;
            if (n <= 0 || !read_reply(g, n)) {
                renderer_lost(g);
                break;
            }
        }
        if (g->endpoint && zenith_renderer_status(g->endpoint) != 0)
            renderer_lost(g);
    }
}

static void snapshot(struct gui_window *g, struct renderer_state *s)
{
    memset(s, 0, sizeof(*s));
    s->type = R_STATE;
    s->document = W.child_document;
    s->loading = g->loading;
    s->back = browser_window_history_back_available(g->browser);
    s->forward = browser_window_history_forward_available(g->browser);
    s->kind = displayed_kind(g);
    s->sx = g->sx;
    s->sy = g->sy;
    s->ex = g->ex;
    s->ey = g->ey;
    s->caret_x = g->caret_x;
    s->caret_y = g->caret_y;
    s->caret_height = g->caret_height;
    s->scale = g->scale;
    s->find_missing = g->find_missing;
    s->source = g->source.bytes != NULL;
    s->attempts = zenith_web_attempts();
    copy_text(s->current, sizeof(s->current), g->current);
    copy_text(s->committed, sizeof(s->committed), profile_url(g));
    nsurl *url = script_page(g);
    if (url) {
        copy_text(s->script_page, sizeof(s->script_page), nsurl_access(url));
        struct hlcache_handle *content = browser_window_get_content(g->browser);
        struct html_script_errors errors = html_get_script_errors(content);
        s->compile_errors = errors.compile;
        s->runtime_errors = errors.runtime;
        s->last_compile = errors.last_compile;
        s->last_runtime = errors.last_runtime;
        s->runtime_callback = errors.runtime_callback;
        s->policy = html_get_script_policy(content);
    }
    copy_text(s->title, sizeof(s->title), g->title);
    copy_text(s->status, sizeof(s->status), g->status);
    if (g->card.open) {
        copy_text(s->card_url, sizeof(s->card_url), g->card.url);
        copy_text(s->card_name, sizeof(s->card_name), g->card.name);
        copy_text(s->card_detail, sizeof(s->card_detail), g->card.detail);
    }
}

static bool size_ok(int w, int h)
{
    return w > 0 && h > 0 && (size_t)w <= R_BAND_BYTES / 4 && (size_t)h <= 16u * 1024 * 1024 / (size_t)w;
}

static bool child_command(struct gui_window *g, size_t n)
{
    if (wire.type == R_PROFILE && n == sizeof(uint32_t) + sizeof(W.profile)) {
        memcpy(&W.profile, (char *)&wire + sizeof(uint32_t), sizeof(W.profile));
        return W.profile.bookmark_count <= NEBULA_BOOKMARKS && W.profile.recent_count <= NEBULA_RECENT;
    }
    if (n != sizeof(struct renderer_command))
        return false;
    struct renderer_command m;
    memcpy(&m, &wire, sizeof(m));
    m.text[sizeof(m.text) - 1] = 0;
    switch (m.type) {
    case R_OPEN:
        if (g || !size_ok(m.a, m.b))
            return false;
        W.render_w = m.a;
        W.render_h = m.b;
        W.ui.theme = m.theme;
        g = new_tab(m.text, true, NULL);
        if (!g)
            return false;
        g->wake_sy = m.c;
        return true;
    case R_GRANT: {
        nsurl *url = NULL;
        if (*m.text && nsurl_create(m.text, &url) == NSERROR_OK) {
            allow_page_scripts(url);
            nsurl_unref(url);
        } else if (g && g->script_scope) {
            nsurl_unref(g->script_scope);
            g->script_scope = NULL;
            browser_window_revoke_scripts(g->browser);
        }
        if (g && m.a)
            browser_window_reload(g->browser, false);
        return true;
    }
    default:
        if (!g)
            return false;
    }
    switch (m.type) {
    case R_VIEW:
        if (!size_ok(m.a, m.b))
            return false;
        W.render_w = m.a;
        W.render_h = m.b;
        W.ui.theme = m.theme;
        W.render_visible = m.c;
        W.view_generation = m.generation;
        relayout_all();
        return true;
    case R_NAVIGATE:
        open_address(g, m.text);
        break;
    case R_INPUT:
        if (m.input.type == Z_GUI_KEY) {
            sending_copy = m.a;
            key(g, &m.input);
            sending_copy = 0;
        } else
            pointer(g, &m.input);
        break;
    case R_FIND:
        if (!g->find.text)
            zui_input_init(&g->find, g->find_text, sizeof(g->find_text));
        copy_text(g->find_text, sizeof(g->find_text), m.text);
        g->find.length = strlen(g->find_text);
        find(g, m.a != 0);
        break;
    case R_ACTION:
        ui_action(g, m.a);
        break;
    case R_LINK: {
        nsurl *url = link_at(g, m.a, m.b);
        renderer_emit(R_LINK_REPLY, 0, 0, url ? nsurl_access(url) : "");
        break;
    }
    case R_HISTORY: {
        struct renderer_history h = {.type = R_HISTORY_REPLY, .generation = m.generation, .which = m.a};
        W.entry_count = 0;
        if (m.a == POPOVER_BACK)
            browser_window_history_enumerate_back(g->browser, collect_entry, g);
        else
            browser_window_history_enumerate_forward(g->browser, collect_entry, g);
        h.count = W.entry_count;
        for (int i = 0; i < h.count; i++)
            copy_text(h.titles[i], sizeof(h.titles[i]), browser_window_history_entry_get_title(W.entries[i]));
        return queue_packet(0, &child_outbox, &h, sizeof(h));
    }
    case R_HISTORY_GO:
        if (m.a >= 0 && m.a < W.entry_count)
            browser_window_history_go(g->browser, (struct history_entry *)W.entries[m.a], false);
        W.entry_count = 0;
        break;
    default:
        return false;
    }
    return true;
}

static int renderer_loop(void)
{
    zui_init(&W.ui, starting_pixels, START_W, START_H);
    static struct renderer_state last, state;
    bool state_pending = true;
    uint32_t next = 0, frame = 0, generation = 0, document = 0;
    while (!W.done) {
        struct gui_window *g = active_tab();
        if (!flush_packets(0, &child_outbox))
            break;
        long n = zenith_renderer_receive(0, &wire, sizeof(wire));
        if (n != -11 && (n < 0 || !child_command(g, n)))
            break;
        run_alarms();
        g = active_tab();
        if (!g || !g->browser)
            continue;
        for (int i = W.count - 1; i > 0; --i)
            if (W.tabs[i]->handoff)
                browser_window_destroy(W.tabs[i]->browser);
        g = W.tabs[0];
        if (W.ui.dirty || g->page_dirty || state_pending) {
            W.ui.dirty = 0;
            snapshot(g, &state);
            if (memcmp(&state, &last, sizeof(state))) {
                long rc = zenith_renderer_send(0, &state, sizeof(state));
                if (rc >= 0) {
                    last = state;
                    state_pending = false;
                } else if (rc == -11)
                    state_pending = true;
                else
                    break;
            } else
                state_pending = false;
        }
        if (generation != W.view_generation) {
            next = 0;
            frame = 0;
            generation = W.view_generation;
        }
        if (!W.render_visible) {
            /* Activation will invalidate it. Inactive tabs only report metadata. */
            g->page_dirty = false;
            continue;
        }
        if (child_outbox.head)
            continue;
        if (!frame) {
            active_animation_frame();
            if (!g->page_dirty)
                continue;
            g->page_dirty = false;
            bool painted = render_page(g, page_rect());
            if (!W.page || W.page_w != W.render_w || W.page_h != W.render_h)
                continue;
            document = painted ? W.child_document : 0;
            frame = 1;
            next = 0;
        }
        wire.type = R_FRAME;
        wire.generation = generation;
        wire.frame = frame;
        wire.first = next;
        wire.width = W.page_w;
        wire.height = W.page_h;
        wire.document = document;
        wire.count = R_BAND_BYTES / 4 / wire.width;
        if (wire.count > wire.height - next)
            wire.count = wire.height - next;
        size_t bytes = (size_t)wire.width * wire.count * 4;
        memcpy(wire.pixels, W.page + (size_t)wire.width * next, bytes);
        long rc = zenith_renderer_send(0, &wire, offsetof(struct renderer_band, pixels) + bytes);
        if (rc == -11)
            continue;
        if (rc < 0)
            break;
        next += wire.count;
        if (next == wire.height) {
            next = 0;
            frame = 0;
        }
    }
    discard_packets(&child_outbox);
    while (W.count)
        browser_window_destroy(W.tabs[W.count - 1]->browser);
    free(W.page);
    return 0;
}
