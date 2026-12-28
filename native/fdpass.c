/* fd passing for the Wayland socket: the one syscall surface Blood's
 * stdlib does not wrap. Everything else (protocol, objects, rendering)
 * is implemented in Blood itself; this file only moves bytes+fds. */
#define _GNU_SOURCE
#include <errno.h>
#include <sys/msg.h>
#include <sys/socket.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <drm/drm.h>

/* Convert a DRM PRIME handle on drm_fd to a dma-buf fd (-1 on error).
 * Used to import wl_drm.create_buffer buffers for software rendering. */
int64_t wlood_drm_prime_fd(int32_t drm_fd, uint32_t handle)
{
    struct drm_prime_handle arg = { .handle = handle, .flags = 0, .fd = -1 };
    if (ioctl(drm_fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &arg) < 0)
        return -1;
    return arg.fd;
}

/* Receive up to len bytes and up to maxfds descriptors.
 * On success returns bytes read (>=0) and stores the descriptor count
 * in *nfds_out. Returns -1 with errno preserved on error. */
int64_t wlood_recv_fds(int fd, uint8_t *buf, uint64_t len,
                          int32_t *fds, uint64_t maxfds, uint32_t *nfds_out)
{
    char control[CMSG_SPACE(sizeof(int32_t) * 28)];
    struct iovec iov = { .iov_base = buf, .iov_len = len };
    struct msghdr msg = {
        .msg_iov = &iov,
        .msg_iovlen = 1,
        .msg_control = control,
        .msg_controllen = sizeof(control),
    };
    ssize_t n;
    do {
        n = recvmsg(fd, &msg, 0);
    } while (n < 0 && errno == EINTR);
    if (n < 0)
        return -1;

    uint32_t count = 0;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
            uint64_t got = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int32_t);
            int32_t *data = (int32_t *)CMSG_DATA(c);
            for (uint64_t i = 0; i < got && count < maxfds; i++)
                fds[count++] = data[i];
            for (uint64_t i = count; i < got; i++)
                close(data[i]); /* excess descriptors: drop them */
        }
    }
    *nfds_out = count;
    return (int64_t)n;
}

/* Send len bytes plus nfds descriptors (may be 0). Returns bytes
 * written or -1 with errno preserved. Retries short writes for the
 * data portion by looping in the caller (messages here are small). */
int64_t wlood_send_fds(int fd, const uint8_t *buf, uint64_t len,
                          const int32_t *fds, uint64_t nfds)
{
    char control[CMSG_SPACE(sizeof(int32_t) * 28)];
    struct iovec iov = { .iov_base = (void *)buf, .iov_len = len };
    struct msghdr msg = {
        .msg_iov = &iov,
        .msg_iovlen = 1,
        .msg_control = control,
        .msg_controllen = sizeof(control),
    };
    if (nfds > 0) {
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN((size_t)nfds * sizeof(int32_t));
        memcpy(CMSG_DATA(c), fds, (size_t)nfds * sizeof(int32_t));
        msg.msg_controllen = c->cmsg_len;
    } else {
        msg.msg_control = NULL;
        msg.msg_controllen = 0;
    }
    /* Send all bytes; ancillary data rides the first chunk only. */
    uint64_t sent = 0;
    while (sent < len) {
        struct iovec part = { .iov_base = (void *)(buf + sent), .iov_len = len - sent };
        struct msghdr m = msg;
        m.msg_iov = &part;
        ssize_t n;
        do {
            n = sendmsg(fd, &m, MSG_NOSIGNAL);
        } while (n < 0 && errno == EINTR);
        if (n < 0)
            return -1;
        sent += (uint64_t)n;
        msg.msg_control = NULL;
        msg.msg_controllen = 0;
    }
    return (int64_t)sent;
}
