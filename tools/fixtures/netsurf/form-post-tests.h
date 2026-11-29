/* Submit a real form using the native input path. Inspect both sides of
 * redirects on the wire, including empty bodies and policy-rejected actions. */
static unsigned form_posts, form_destinations;
static const char *form_fixture(const char *path, const char *method, const char *request,
                                const char **headers, int *status)
{
    static char html[1000], location[160];
    const char *route = path + strlen("/form-tests/");
    if (!strncmp(route, "start/", 6)) {
        const char *name = route + 6;
        if (!strcmp(name, "self") || !strcmp(name, "outside") || !strncmp(name, "redirect-", 9))
            *headers = "Content-Security-Policy: form-action 'self'\r\n";
        if (!strcmp(name, "blocked")) *headers = "Content-Security-Policy: form-action 'none'\r\n";
        if (!strcmp(name, "sandbox")) *headers = "Content-Security-Policy: sandbox\r\n";
        if (!strcmp(name, "allowed-sandbox")) *headers = "Content-Security-Policy: sandbox allow-forms\r\n";
        const char *meta = !strcmp(name, "meta") ? "<meta http-equiv='Content-Security-Policy' content=\"form-action 'none'\">" : "";
        if (!strcmp(name, "override") || !strcmp(name, "override-text")) {
            snprintf(html, sizeof(html), "<!doctype html><title>Form %s</title><form method=get action='/wrong'>"
                     "<input name=q value='two words'><input name=literal value='a&amp;b*~'>"
                     "<input type=submit id=submit value=Send formmethod=post formenctype='%s' "
                     "formaction='/form-tests/submit/%s?scope=web'></form>", name,
                     !strcmp(name, "override") ? "application/x-www-form-urlencoded" : "text/plain", name);
            return html;
        }
        const char *host = !strcmp(name, "outside") ? "https://other.test" : "";
        const char *encoding = !strcmp(name, "multipart") ? "multipart/form-data" :
                               !strcmp(name, "text") ? "text/plain" : "application/x-www-form-urlencoded";
        assert(!strcmp(method, "GET"));
        snprintf(html, sizeof(html), "<!doctype html>%s<title>Form %s</title><form method=post "
                 "action='%s/form-tests/submit/%s?scope=web' enctype='%s'>%s"
                 "<input type=submit id=submit value=Send></form>", meta, name, host, name, encoding,
                 !strcmp(name, "empty") ? "" : "<input name=q value='two words'><input name=literal value='a&amp;b*~'>");
        return html;
    }
    bool submitting = !strncmp(route, "submit/", 7);
    assert(submitting || !strncmp(route, "done/", 5));
    const char *name = route + (submitting ? 7 : 5);
    int redirect = atoi(name);
    if (!strncmp(name, "redirect-", 9)) redirect = 307;
    bool expect_post = submitting || redirect == 307 || redirect == 308;
    assert(!strcmp(method, expect_post ? "POST" : "GET"));
    const char *body = strstr(request, "\r\n\r\n");
    assert(body && !strcmp(body + 4, !expect_post || !strncmp(name, "empty", 5) ? "" : "q=two+words&literal=a%26b*%7E"));
    if (expect_post) {
        assert(strstr(request, "\r\nOrigin: https://scripts.test\r\n"));
        assert(strstr(request, "\r\nContent-Type: application/x-www-form-urlencoded\r\n"));
    } else assert(!strstr(request, "\r\nContent-Length:") && !strstr(request, "\r\nOrigin:"));
    if (submitting) {
        form_posts++;
        const char *query = strchr(name, '?');
        assert(query && !strcmp(query, "?scope=web"));
        if (redirect) {
            *status = redirect;
            snprintf(location, sizeof(location), "Location: %s/form-tests/done/%.*s\r\n",
                     !strncmp(name, "redirect-outside", 16) ? "https://other.test" : "",
                     (int)(query - name), name);
            *headers = location;
            return "";
        }
    }
    form_destinations++;
    return "<!doctype html><title>Form received</title><p>Received</p>";
}

static void check_form_submissions(void)
{
    const struct { const char *name; bool accepted; } cases[] = {
        {"301", true}, {"302", true}, {"303", true}, {"307", true}, {"308", true}, {"empty", true},
        {"self", true}, {"override", true}, {"redirect-inside", true}, {"allowed-sandbox", true},
        {"multipart", false}, {"text", false}, {"outside", false}, {"blocked", false},
        {"redirect-outside", false}, {"meta", false}, {"override-text", false}, {"sandbox", false}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char url[128], title[80];
        snprintf(url, sizeof(url), "https://scripts.test/form-tests/start/%s", cases[i].name);
        snprintf(title, sizeof(title), "Form %s", cases[i].name);
        enter_address(url);
        await_document(title);
        unsigned posts = form_posts, destinations = form_destinations;
        script_click("submit");
        if (cases[i].accepted) {
            await_document("Form received");
            assert(form_posts == posts + 1 && form_destinations == destinations + 1);
        } else {
            long until = zui_motion_clock() + 150;
            while (zui_motion_clock() < until) { run_alarms(); usleep(1000); }
            assert(form_posts == posts + (!strcmp(cases[i].name, "redirect-outside")) &&
                   form_destinations == destinations);
        }
    }
    puts("PASS native HTML POST, encoded and empty bodies, five redirect statuses, unsupported encodings and CSP");
}
