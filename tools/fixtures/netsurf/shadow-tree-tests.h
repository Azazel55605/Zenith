struct shadow_event_expectation {
    dom_node *current, *target, *first_visible, *hidden;
    size_t calls;
    bool at_target;
};

static void check_shadow_listener(dom_event *event, void *context)
{
    struct shadow_event_expectation *e = context;
    dom_event_target *target = NULL, *current = NULL, **path = NULL;
    size_t length = 0;
    dom_event_flow_phase phase;
    assert(dom_event_get_target(event, &target) == DOM_NO_ERR && (dom_node *)target == e->target);
    assert(dom_event_get_current_target(event, &current) == DOM_NO_ERR && (dom_node *)current == e->current);
    assert(dom_event_get_event_phase(event, &phase) == DOM_NO_ERR);
    assert((phase == DOM_AT_TARGET) == e->at_target);
    assert(dom_event_composed_path(event, &path, &length) == DOM_NO_ERR && length >= 2);
    assert((dom_node *)path[0] == e->first_visible);
    bool saw_current = false;
    for (size_t i = 0; i < length; ++i) {
        saw_current |= (dom_node *)path[i] == e->current;
        assert((dom_node *)path[i] != e->hidden);
        dom_node_unref(path[i]);
    }
    assert(saw_current);
    free(path);
    dom_node_unref(target);
    dom_node_unref(current);
    ++e->calls;
}

static void check_shadow_event_path(dom_document *doc)
{
    dom_string *id = NULL, *type = NULL;
    dom_element *host = NULL;
    dom_node *root = NULL, *slot = NULL, *text = NULL;
    assert(dom_string_create((const uint8_t *)"closed", 6, &id) == DOM_NO_ERR);
    assert(dom_document_get_element_by_id(doc, id, &host) == DOM_NO_ERR && host);
    assert(dom_shadow_get_root((dom_node *)host, true, &root) == DOM_NO_ERR && root);
    assert(dom_node_get_first_child(root, &slot) == DOM_NO_ERR && slot);
    assert(dom_node_get_first_child(host, &text) == DOM_NO_ERR && text);
    assert(dom_string_create((const uint8_t *)"test-route", 10, &type) == DOM_NO_ERR);
    struct shadow_event_expectation e[] = {
        {root, slot, slot, NULL, 0, false},
        {(dom_node *)host, (dom_node *)host, (dom_node *)host, slot, 0, true},
        {(dom_node *)doc, (dom_node *)host, (dom_node *)host, root, 0, false}
    };
    dom_event_listener *listeners[3];
    for (size_t i = 0; i < 3; ++i) {
        assert(dom_event_listener_create(check_shadow_listener, &e[i], &listeners[i]) == DOM_NO_ERR);
        assert(dom_event_target_add_event_listener(e[i].current, type, listeners[i], false) == DOM_NO_ERR);
    }
    dom_event *ev = NULL;
    bool accepted = false;
    assert(dom_event_create(&ev) == DOM_NO_ERR && dom_event_init(ev, type, true, true) == DOM_NO_ERR);
    assert(dom_event_target_dispatch_event(slot, ev, &accepted) == DOM_NO_ERR && accepted);
    assert(e[0].calls == 1 && e[1].calls == 0 && e[2].calls == 0);
    dom_event_set_composed(ev, true);
    assert(dom_event_target_dispatch_event(slot, ev, &accepted) == DOM_NO_ERR && accepted);
    assert(e[0].calls == 2 && e[1].calls == 1 && e[2].calls == 1);
    /* An event from a slotted light node enters and leaves the closed tree
     * even when the event itself does not compose across its own root. */
    dom_event_set_composed(ev, false);
    for (size_t i = 0; i < 3; ++i) {
        e[i].target = e[i].first_visible = text;
        e[i].at_target = false;
    }
    assert(dom_event_target_dispatch_event(text, ev, &accepted) == DOM_NO_ERR && accepted);
    assert(e[0].calls == 3 && e[1].calls == 2 && e[2].calls == 2);
    dom_event_target **path = NULL;
    size_t length = SIZE_MAX;
    assert(dom_event_composed_path(ev, &path, &length) == DOM_NO_ERR && length == 0 && !path);
    dom_event_unref(ev);
    for (size_t i = 0; i < 3; ++i) {
        dom_event_target_remove_event_listener(e[i].current, type, listeners[i], false);
        dom_event_listener_unref(listeners[i]);
    }
    dom_node_unref(text);
    dom_node_unref(slot);
    dom_node_unref(root);
    dom_node_unref(host);
    dom_string_unref(id);
    dom_string_unref(type);
}

/* Use ordinary DOM queries and inspect the independently generated box tree:
 * distributing a light child never moves it out of its original DOM parent. */
static void check_shadow_trees(void)
{
    char file[] = "/tmp/nebula-shadow-XXXXXX.html";
    int fd = mkstemps(file, 5);
    FILE *out = fd < 0 ? NULL : fdopen(fd, "w");
    assert(out);
    fputs("<!doctype html><meta charset=utf-8><title>Component slots</title>"
          "<style>body{margin:0;background:white}.swatch{display:block;width:64px;height:48px;background:#af3054}</style>"
          "<x-component id=host><span id=light slot=caption>Projected label</span><b slot=missing>Unassigned label</b></x-component>"
          "<div id=closed>Private label</div><div class=swatch id=outside></div><p id=result>Pending</p>"
          "<script>var result=document.getElementById('result');try{"
          "var host=document.getElementById('host'), light=host.firstChild, privateHost=document.getElementById('closed');"
          "var root=host.attachShadow({mode:'open'}), hidden=privateHost.attachShadow({mode:'closed'});"
          "function check(ok,msg){if(!ok)throw Error(msg)}"
          "var frag=document.createDocumentFragment(), children=frag.children;"
          "var child=document.createElement('button');child.id='chosen';child.setAttribute('name','go');"
          "child.appendChild(document.createElement('i'));frag.appendChild(document.createTextNode('one'));"
          "frag.appendChild(child);check(frag.children===children&&children.length===1,'live element count');"
          "check(frag.firstElementChild===child&&frag.lastElementChild===child&&frag.childElementCount===1,'fragment elements');"
          "check(children[0]===child&&children.go===child&&children.namedItem('chosen')===child,'indexed and named collection');"
          "check(children.item(1)===null&&children[1]===undefined&&Array.from(children)[0]===child,'array conversion');"
          "var temp=document.createElement('div');temp.appendChild(frag);"
          "check(!children.length&&temp.children[0]===child&&document.children[0]===document.documentElement,'live fragment transfer');"
          "check(root.host===host && root.mode==='open' && host.shadowRoot===root,'open root');"
          "check(privateHost.shadowRoot===null && hidden.host===privateHost && hidden.mode==='closed','closed root');"
          "hidden.innerHTML='<slot></slot>';"
          "check(privateHost.firstChild.assignedSlot===null && hidden.querySelector('slot').assignedNodes()[0]===privateHost.firstChild,'closed slot');"
          "root.innerHTML='<style>.swatch{display:block;width:64px;height:48px;background:#2d836b}</style>"
          "<div id=inside class=swatch></div><slot name=caption><b>Unused fallback</b></slot>"
          "<slot name=caption><i>Second fallback</i></slot><slot>Empty fallback</slot>';"
          "var slot=root.querySelector('slot'), all=root.querySelectorAll('slot');"
          "check(root instanceof DocumentFragment && root.parentNode===null,'root fragment');"
          "check(document.querySelector('#inside')===null && root.querySelector('#light')===null,'scope');"
          "check(light.parentNode===host && light.assignedSlot===slot && slot.assignedElements()[0]===light,'assignment');"
          "check(!all.item(1).assignedNodes().length && all.item(1).assignedElements({flatten:true})[0]===all.item(1).firstElementChild,'fallback');"
          "check(root.innerHTML.indexOf('id=')!==-1,'serialization');"
          "var denied=false;try{host.attachShadow({mode:'open'})}catch(e){denied=e.name==='NotSupportedError'}check(denied,'second root');"
          "denied=false;try{root.cloneNode(true)}catch(e){denied=e.name==='NotSupportedError'}check(denied,'clone root');"
          "check(!host.cloneNode(true).shadowRoot,'host clone');"
          "var tile=root.querySelector('#inside'),innerClicks=0;"
          "tile.addEventListener('click',function(e){if(e.target===tile)innerClicks++});"
          "host.addEventListener('click',function(e){"
          "if(innerClicks===1&&e.target===host){result.textContent='Component activated'}});"
          "result.textContent='Component verified';"
          "}catch(e){result.textContent='Component failed '+e}</script>", out);
    assert(!fclose(out));
    bool scripting = nsoption_bool(enable_javascript);
    int dpi = browser_get_dpi();
    assert(browser_set_dpi(96) == NSERROR_OK);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    nsurl *url = NULL;
    assert(netsurf_path_to_nsurl(file, &url) == NSERROR_OK);
    nsoption_set_bool(enable_javascript, true);
    assert(allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(file);
    await_document("Component slots");
    wait_for_script_text("Component verified");
    script_expect_text("Projected label", true);
    script_expect_text("Unassigned label", false);
    script_expect_text("Unused fallback", false);
    script_expect_text("Second fallback", true);
    script_expect_text("Empty fallback", true);
    script_expect_text("Private label", true);
    assert(render_page(&window, page_rect()));
    hlcache_handle *page = browser_window_get_content(window.browser);
    check_shadow_event_path(html_get_document(page));
    struct box *inside = live_media_box(page, "inside"), *outside = live_media_box(page, "outside");
    assert(inside && outside && inside->width == 64 && outside->width == 64);
    int x, y;
    box_coords(inside, &x, &y);
    assert(W.page[(y+16)*W.page_w+x+16] == 0xff2d836b);
    box_coords(outside, &x, &y);
    assert(W.page[(y+16)*W.page_w+x+16] == 0xffaf3054);
    script_click("inside");
    wait_for_script_text("Component activated");
    close_tab(W.active);
    run_alarms();
    nsoption_set_bool(enable_javascript, scripting);
    assert(browser_set_dpi(dpi) == NSERROR_OK);
    assert(!unlink(file));
    puts("PASS shadow-root ownership, scoped queries/styles, projected light children and rendered fallback slots");
}
