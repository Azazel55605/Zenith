static void wait_renderer_frame(struct gui_window *g, const char *name, uint32_t color)
{
    long deadline = zui_motion_clock() + 6000;
    while (zui_motion_clock() < deadline) {
        renderer_pump();
        if (displayed_tab == g && !g->loading && !strcmp(g->title, name) && W.page[60 * W.page_w + 60] == color)
            return;
        usleep(1000);
    }
    fprintf(stderr, "renderer expected %s; got %s (%s) endpoint=%ld failed=%d frame=%p\n", name, g->title,
            g->status, g->endpoint, g->renderer_failed, (void *)displayed_tab);
    assert(0);
}

static void check_renderer_processes(void)
{
    W.coordinator = true;
    char path[] = "/tmp/nebula-renderer-script-XXXXXX.html";
    int fd = mkstemps(path, 5);
    assert(fd >= 0);
    FILE *file = fdopen(fd, "w");
    assert(file);
    fputs("<!doctype html><title>Script grant</title><style>html,body{margin:0}"
          "#page{width:200px;height:200px;background:#497bab}#page.on{background:#289b62}</style>"
          "<div id=page></div><script>requestAnimationFrame(function(first){"
          "requestAnimationFrame(function(next){if(next>first)document.getElementById('page').className='on'})})"
          "</script>", file);
    assert(fclose(file) == 0);
    nsurl *scope = NULL;
    assert(netsurf_path_to_nsurl(path, &scope) == NSERROR_OK && allow_page_scripts(scope));
    struct gui_window *granted = new_tab(nsurl_access(scope), true, NULL);
    wait_renderer_frame(granted, "Script grant", 0xff289b62);
    assert(tab_allows_scripts(granted, script_page(granted)));
    struct gui_window *denied = new_tab(nsurl_access(scope), true, NULL);
    wait_renderer_frame(denied, "Script grant", 0xff497bab);
    assert(!tab_allows_scripts(denied, script_page(denied)));
    close_tab(W.active);
    close_tab(W.active);
    W.done = false;
    nsurl_unref(scope);
    assert(unlink(path) == 0);
    puts("PASS a granted renderer paints a nested animation frame; the ungranted renderer retains its original pixels");
    const char *green = "data:text/html,%3Ctitle%3EGreen%3C/title%3E%3Cbody%20style='background:%23289b62'%3Eone";
    const char *blue = "data:text/html,%3Ctitle%3EBlue%3C/title%3E%3Cbody%20style='background:%23497bab'%3Etwo";
    struct gui_window *one = new_tab(green, true, NULL);
    assert(one && one->endpoint);
    wait_renderer_frame(one, "Green", 0xff289b62);
    pid_t first_pid = peers[one->endpoint - 1].pid;
    assert(kill(first_pid, SIGSTOP) == 0);
    struct gui_window *two = new_tab(blue, true, NULL);
    assert(two && two->endpoint && peers[two->endpoint - 1].pid != first_pid);
    wait_renderer_frame(two, "Blue", 0xff497bab);
    open_address(two, green);
    wait_renderer_frame(two, "Green", 0xff289b62);
    toggle_sidebar();
    wait_renderer_frame(two, "Green", 0xff289b62);
    assert(W.page_w == page_rect().w && W.page_h == page_rect().h);
    int original_width = W.ui.width, original_height = W.ui.height;
    W.ui.width = 3840;
    W.ui.height = 2160;
    relayout_all();
    wait_renderer_frame(two, "Green", 0xff289b62);
    assert(W.page[(size_t)(W.page_h - 1) * W.page_w + W.page_w - 1] == 0xff289b62);
    W.ui.width = original_width;
    W.ui.height = original_height;
    relayout_all();
    wait_renderer_frame(two, "Green", 0xff289b62);
    kill(first_pid, SIGKILL);
    long deadline = zui_motion_clock() + 2000;
    while (!one->renderer_failed && zui_motion_clock() < deadline) {
        renderer_pump();
        usleep(1000);
    }
    assert(one->renderer_failed && !one->endpoint && two->endpoint);
    open_address(two, blue);
    wait_renderer_frame(two, "Blue", 0xff497bab);
    activate(tab_index(one));
    ui_action(one, RELOAD);
    wait_renderer_frame(one, "Green", 0xff289b62);
    struct gui_window *three = new_tab(blue, true, NULL);
    assert(three && three->endpoint && two->sleeping && !two->endpoint);
    wait_renderer_frame(three, "Blue", 0xff497bab);
    activate(tab_index(two));
    wait_renderer_frame(two, "Blue", 0xff497bab);
    while (W.count)
        close_tab(W.count - 1);
    assert(!peers[0].pid && !peers[1].pid);
    W.coordinator = W.done = false;
    W.sidebar_hidden = false;
    puts("PASS independent renderer processes navigate and paint while another is suspended, resize, present "
         "complete 4K frames, recover a stopped tab, sleep and wake within the two-process budget");
}
