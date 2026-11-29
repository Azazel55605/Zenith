/* Signed guest acceptance for the actual renderer ABI. The executable is
 * launched twice through the kernel, never through the desktop shell. */
#include "zenith_renderer.h"
#include "zenith_graphics.h"

struct reply { long pid, value; };
struct tls_command { char op; unsigned port; };
struct web_request {
    unsigned operation, secure;
    unsigned long input, input_bytes, target, target_bytes, output, capacity, port, extra, reserved;
};
_Static_assert(sizeof(struct web_request) == 80, "web connection request");
static int private_value;
static const char selected[] = "/root/renderer-document";
static const char asset[] = "/usr/share/zenith/renderer-probe/test.txt";
static long window;
static long now(void) { return zenith_call(628, 0, 0, 0); }
static int eq(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
static void poll_gui(void)
{
    struct zenith_gui_event event;
    zenith_gui_poll(window, &event);
}
static long open_file(const char *path, unsigned long size, long flags)
{ return zenith_call(2, (unsigned long)path, size, flags); }
static int child(void)
{
    if (private_value != 0 || zenith_renderer_spawn() != -13) return 41;
    long heap = zenith_renderer_heap(4096);
    if (heap <= 0 || *(volatile char *)heap != 0) return 51;
    if (zenith_renderer_heap(768 * 1024) != heap || zenith_renderer_heap(Z_RENDERER_HEAP_MAX + 1) != -12) return 52;
    if (zenith_renderer_utc_milliseconds() < 1577836800000L) return 53;
    *((volatile char *)heap + 768 * 1024 - 1) = 'R';
    if (zenith_gui_open(160, 100, "Child", 5) != -13) return 42;
    if (open_file(selected, sizeof(selected)-1, 0) >= 0) return 43;
    if (open_file(asset, sizeof(asset)-1, Z_OPEN_WRITE) >= 0) return 44;
    long fd = open_file(asset, sizeof(asset)-1, 0);
    char byte = 0;
    if (fd < 0 || zenith_call(0, fd, (unsigned long)&byte, 1) != 1 || byte != 'A') return 45;
    zenith_call(3, fd, 0, 0);
    struct reply reply = { zenith_identity(39), 0 };
    if (zenith_renderer_send(0, &reply, sizeof(reply)) != sizeof(reply)) return 46;
    for (;;) {
        struct tls_command command = {0};
        long got = zenith_renderer_receive(0, &command, sizeof(command));
        if (got == -11) continue;
        char op = command.op;
        if (got != 1 && (got != sizeof(command) || op != 't')) return 47;
        if (op == 'x') return 23;
        if (op == 'm') {
            /* Exercise a real mapping beyond the previous 128 MiB ceiling.
             * Check new pages are clear and retained bytes survive growth. */
            unsigned long size = 132UL * 1024 * 1024;
            if (zenith_renderer_heap(size) != heap) return 55;
            volatile unsigned char *bytes = (volatile unsigned char *)heap;
            if (bytes[size-1] || bytes[768*1024-1] != 'R') return 56;
            bytes[size-1] = 37;
            if (zenith_renderer_heap(Z_RENDERER_HEAP_MAX + 1) != -12 || bytes[size-1] != 37) return 57;
        }
        if (op == 'g') {
            fd = open_file(selected, sizeof(selected)-1, 0);
            if (fd < 0 || zenith_call(0, fd, (unsigned long)&byte, 1) != 1 || byte != 'D') return 48;
        }
        if (op == 'r' && zenith_call(0, fd, (unsigned long)&byte, 1) != -13) return 49;
        if (op == 't') {
            static const char host[] = "mirror.home";
            struct web_request connect = {.operation=12, .secure=1, .input=(unsigned long)host,
                .input_bytes=sizeof(host)-1, .port=command.port};
            long socket = zenith_call(500, (unsigned long)&connect, sizeof(connect), 0);
            if (socket < 0 || zenith_call(503, socket, 0, 0) < 0) return 54;
        }
        reply.value = op;
        if (zenith_renderer_send(0, &reply, sizeof(reply)) != sizeof(reply)) return 50;
    }
}
static int receive(long handle, struct reply *out)
{
    long deadline = now() + 40000;
    do {
        long n = zenith_renderer_receive(handle, out, sizeof(*out));
        if (n != -11) return n == sizeof(*out);
        if (zenith_renderer_status(handle) != 0) return 0;
        poll_gui();
    } while (now() < deadline);
    return 0;
}
static int exchange(long handle, char code)
{
    struct reply reply;
    return zenith_renderer_send(handle, &code, 1) == 1 && receive(handle, &reply) && reply.value == code;
}
static int file_access_during_handshake(long child, const char *port)
{
    struct tls_command request = {'t', 0};
    while (*port >= '0' && *port <= '9') request.port = request.port * 10 + (unsigned)(*port++ - '0');
    if (*port || !request.port || request.port > 65535) return 0;
    if (zenith_renderer_send(child, &request, sizeof(request)) != sizeof(request)) return 0;
    long deadline = now() + 45000;
    while (now() < deadline && zenith_renderer_status(child) == 0) {
        struct reply reply;
        long n = zenith_renderer_receive(child, &reply, sizeof(reply));
        if (n != -11) return n == sizeof(reply) && reply.value == 't';
        long fd = open_file(selected, sizeof(selected)-1, Z_OPEN_READ);
        char byte = 0;
        if (fd < 0 || zenith_call(0, fd, (unsigned long)&byte, 1) != 1 ||
            byte != 'D' || zenith_call(3, fd, 0, 0) < 0) return 0;
        static const char mark[] = "RENDERER_VFS_READY\n";
        zenith_write(mark, sizeof(mark)-1);
        poll_gui();
    }
    return 0;
}
int main(int argc, char **argv)
{
    if (argc == 2 && eq(argv[1], "--renderer")) return child();
    if (zenith_renderer_spawn() != -13) return 1;
    window = zenith_gui_open(160, 100, "Renderer test", 13);
    if (window < 1 || zenith_gui_interactive(window) != 0) return 2;
    long heap = zenith_renderer_heap(4096);
    if (heap <= 0) return 12;
    *(volatile char *)heap = 'P';
    private_value = 3;
    long a = zenith_renderer_spawn(), b = zenith_renderer_spawn();
    if (a <= 0 || b <= 0 || a == b || zenith_renderer_spawn() != -11) return 3;
    struct reply first, second;
    if (!receive(a, &first) || !receive(b, &second)) return 4;
    if (first.pid <= 0 || first.pid == second.pid || first.pid == zenith_identity(39) || second.pid == zenith_identity(39)) return 5;
    if (zenith_renderer_grant_file(a, selected, sizeof(selected)-1) != 0 || !exchange(a, 'g')) return 6;
    if (zenith_renderer_grant_file(a, 0, 0) != 0 || !exchange(a, 'r')) return 7;
    if (zenith_renderer_send(a, "x", 1) != 1) return 8;
    long deadline = now() + 10000;
    while (zenith_renderer_status(a) == 0 && now() < deadline) poll_gui();
    if (zenith_renderer_status(a) != 24 || zenith_renderer_close(a) != 0 || zenith_renderer_status(a) != -9) return 9;
    if (!exchange(b, 'm') || private_value != 3 || *(volatile char *)heap != 'P') return 10;
    if (argc != 2 || !file_access_during_handshake(b, argv[1])) return 13;
    if (zenith_renderer_close(b) != 0) return 11;
    zenith_gui_close(window);
    static const char pass[] = "RENDERER_GUEST_PASS\n";
    zenith_write(pass, sizeof(pass)-1);
    return 0;
}
