/* POSIX transport for the real parent and real renderer loops. Exec gives each
 * child a clean NetSurf core, allocator and scheduler, just as the ELF ABI does. */
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../../../userland/include/zenith_renderer.h"
struct fixture_peer {
    pid_t pid;
    int fd;
};
static struct fixture_peer peers[2];
static int child_fd = -1;
static char *fixture_binary, *fixture_resources, *fixture_messages;

static long fixture_spawn(void)
{
    int slot;
    for (slot = 0; slot < 2 && peers[slot].pid; slot++) {
    }
    if (slot == 2)
        return -11;
    int fd[2];
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, fd) == 0);
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        close(fd[0]);
        for (int i = 0; i < 2; ++i)
            if (peers[i].pid)
                close(peers[i].fd);
        char channel[24];
        snprintf(channel, sizeof(channel), "%d", fd[1]);
        execl(fixture_binary, fixture_binary, "--renderer-host", channel, fixture_resources, fixture_messages,
              NULL);
        _exit(127);
    }
    close(fd[1]);
    peers[slot] = (struct fixture_peer){pid, fd[0]};
    return slot + 1;
}
static long fixture_send(long h, const void *p, unsigned long n)
{
    int fd = h ? peers[h - 1].fd : child_fd;
    ssize_t rc = send(fd, p, n, MSG_DONTWAIT | MSG_NOSIGNAL);
    return rc < 0 ? -errno : rc;
}
static long fixture_receive(long h, void *p, unsigned long n)
{
    int fd = h ? peers[h - 1].fd : child_fd;
    ssize_t rc = recv(fd, p, n, MSG_DONTWAIT);
    if (rc < 0 && !h && errno == EAGAIN) {
        usleep(1000);
        return -11;
    }
    return rc < 0 ? -errno : rc ? rc : -32;
}
static long fixture_status(long h)
{
    siginfo_t si = {0};
    int rc = waitid(P_PID, peers[h - 1].pid, &si, WEXITED | WNOHANG | WNOWAIT);
    return rc == 0 && !si.si_pid ? 0 : 1;
}
static long fixture_close(long h)
{
    struct fixture_peer *p = peers + h - 1;
    close(p->fd);
    kill(p->pid, SIGTERM);
    waitpid(p->pid, NULL, 0);
    p->pid = 0;
    return 0;
}
static long fixture_grant(long h, const char *p, unsigned long n)
{
    (void)h;
    (void)p;
    (void)n;
    return 0;
}
#define zenith_renderer_spawn fixture_spawn
#define zenith_renderer_send fixture_send
#define zenith_renderer_receive fixture_receive
#define zenith_renderer_close fixture_close
#define zenith_renderer_status fixture_status
#define zenith_renderer_grant_file fixture_grant
