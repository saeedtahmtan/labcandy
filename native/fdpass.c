/* SCM_RIGHTS fd passing for the Wayland wire (Blood has no
 * recvmsg/sendmsg-with-ancillary binding). Mirrors the design
 * wlroots gets from libwayland-client:
 *  - recvmsg blocks (flags 0) so a poll-then-read never loses
 *    ancillary data; EINTR retried.
 *  - sendmsg uses MSG_NOSIGNAL; ancillary data rides only the
 *    first chunk of a short-write loop.
 * ABI: (fd, buf, len, fds, maxfds, *nfds_out) -> bytes read or -1.
 */
#include <errno.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>

long wlood_recv_fds(int fd, void *buf, unsigned long len,
                    int *fds, unsigned long maxfds, unsigned long *nfds_out) {
    char cbuf[CMSG_SPACE(sizeof(int) * 32)];
    struct iovec iov = { .iov_base = buf, .iov_len = len };
    struct msghdr msg;
    memset(&msg, 0, sizeof(msg));
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cbuf;
    msg.msg_controllen = sizeof(cbuf);
    ssize_t n;
    do {
        n = recvmsg(fd, &msg, 0);
    } while (n < 0 && errno == EINTR);
    *nfds_out = 0;
    if (n < 0)
        return -1;
    for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg); cmsg != NULL;
         cmsg = CMSG_NXTHDR(&msg, cmsg)) {
        if (cmsg->cmsg_level == SOL_SOCKET && cmsg->cmsg_type == SCM_RIGHTS) {
            unsigned long count = (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            int *data = (int *)CMSG_DATA(cmsg);
            for (unsigned long i = 0; i < count; i++) {
                if (*nfds_out < maxfds)
                    fds[(*nfds_out)++] = data[i];
                else
                    close(data[i]);
            }
        }
    }
    return (long)n;
}

long wlood_send_fds(int fd, const void *buf, unsigned long len,
                    const int *fds, unsigned long nfds) {
    const char *p = (const char *)buf;
    unsigned long remaining = len;
    int first = 1;
    while (remaining > 0) {
        char cbuf[CMSG_SPACE(sizeof(int) * 32)];
        struct iovec iov = { .iov_base = (void *)p, .iov_len = remaining };
        struct msghdr msg;
        memset(&msg, 0, sizeof(msg));
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        if (first && nfds > 0) {
            msg.msg_control = cbuf;
            msg.msg_controllen = CMSG_SPACE(sizeof(int) * nfds);
            struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
            cmsg->cmsg_level = SOL_SOCKET;
            cmsg->cmsg_type = SCM_RIGHTS;
            cmsg->cmsg_len = CMSG_LEN(sizeof(int) * nfds);
            memcpy(CMSG_DATA(cmsg), fds, sizeof(int) * nfds);
        }
        ssize_t n;
        do {
            n = sendmsg(fd, &msg, MSG_NOSIGNAL);
        } while (n < 0 && errno == EINTR);
        if (n < 0)
            return -1;
        if (n == 0)
            return -1;
        p += n;
        remaining -= (unsigned long)n;
        first = 0;
    }
    return (long)len;
}
