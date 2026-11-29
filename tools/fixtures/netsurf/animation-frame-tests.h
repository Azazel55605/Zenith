/* Hold the original node across navigation so delayed callbacks are observable. */
static bool frame_state(dom_element *state, const char *expected)
{
    dom_string *text = NULL;
    assert(dom_node_get_text_content(state, &text) == DOM_NO_ERR && text);
    bool same = dom_string_byte_length(text) == strlen(expected) &&
                !memcmp(dom_string_data(text), expected, strlen(expected));
    dom_string_unref(text);
    return same;
}

static dom_element *frame_state_node(void)
{
    dom_string *id = NULL;
    dom_element *state = NULL;
    dom_document *doc = html_get_document(browser_window_get_content(window.browser));
    assert(dom_string_create((const uint8_t *)"state", 5, &id) == DOM_NO_ERR);
    assert(dom_document_get_element_by_id(doc, id, &state) == DOM_NO_ERR && state);
    dom_string_unref(id);
    return state;
}

static void check_animation_frames(void)
{
    char path[] = "/tmp/nebula-animation-XXXXXX.html";
    int fd = mkstemps(path, 5);
    assert(fd >= 0);
    FILE *file = fdopen(fd, "w");
    assert(file);
    fputs("<!doctype html><title>Frame clock</title><p id=state>Loading</p><script>"
          "var state=document.getElementById('state'),trace='',first,start=performance.now();"
          "function fail(){trace+='!'}"
          "function submit(){"
          "var ids=[],limited=false,bad=false;try{requestAnimationFrame(0)}catch(e){bad=e instanceof TypeError}"
          "try{for(var i=0;i<300;i++)ids.push(requestAnimationFrame(fail))}catch(e){limited=e instanceof RangeError}"
          "if(!limited||!bad||ids.length!==256)throw Error('capacity or callback type');"
          "ids.forEach(function(id){cancelAnimationFrame(String(id))});cancelAnimationFrame(0);"
          "var h=requestAnimationFrame(function(t){'use strict';first=t;"
          "trace+=this===undefined&&t>=start&&t<=performance.now()?'A':'!';"
          "requestAnimationFrame(function(next){trace+=next>first?'N':'!';state.textContent=trace});"
          "queueMicrotask(function(){trace+='M';cancelAnimationFrame(later)})});"
          "var cancelled=requestAnimationFrame(fail),later=requestAnimationFrame(fail);cancelAnimationFrame(cancelled);"
          "var last=requestAnimationFrame(function(t){if(t!==first)fail();throw Error('fixture exception')});"
          "requestAnimationFrame(function(t){trace+=t===first?'B':'!';state.textContent=trace});"
          "state.textContent=h>0&&last>h?'Pending':'Bad handles'}"
          "submit()</script>", file);
    assert(fclose(file) == 0);
    nsoption_set_bool(enable_javascript, true);
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    nsurl *url = NULL;
    assert(netsurf_path_to_nsurl(path, &url) == NSERROR_OK && allow_page_scripts(url));
    nsurl_unref(url);
    enter_address(path);
    await_document("Frame clock");
    struct gui_window *page = active_tab();
    dom_element *state = frame_state_node();
    assert(frame_state(state, "Pending"));
    assert(new_tab("about:blank", true, NULL));
    await_document("about:blank");
    for (unsigned i = 0; i < 30; i++) {
        run_alarms();
        active_animation_frame();
        usleep(1000);
    }
    assert(frame_state(state, "Pending"));
    activate(tab_index(page));
    active_animation_frame();
    assert(frame_state(state, "AMB"));
    long until = zui_motion_clock() + 2000;
    do {
        active_animation_frame();
        usleep(1000);
    } while (!frame_state(state, "AMBN") && zui_motion_clock() < until);
    assert(frame_state(state, "AMBN"));
    struct html_script_errors errors = html_get_script_errors(browser_window_get_content(page->browser));
    assert(errors.compile == 0 && errors.runtime == 1);
    assert(errors.last_runtime == HTML_SCRIPT_FAILURE_OTHER && errors.runtime_callback == HTML_SCRIPT_CALLBACK_ANIMATION);
    dom_node_unref(state);
    ui_action(page, RELOAD);
    await_document("Frame clock");
    state = frame_state_node();
    assert(frame_state(state, "Pending"));
    enter_address("about:blank");
    await_document("about:blank");
    active_animation_frame();
    assert(frame_state(state, "Pending"));
    dom_node_unref(state);
    close_tab(W.active);
    close_tab(W.active);
    nsoption_set_bool(enable_javascript, false);
    assert(unlink(path) == 0);
    puts("PASS animation frame batching, document clock, cancellation, nested frames, hidden tabs and navigation");
}
