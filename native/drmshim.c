/* DRM/GBM/udmabuf/sync_file shim for Blood: dlopen libdrm and
 * libgbm (no link flags needed), raw ioctls for udmabuf and
 * dma-buf sync_file. Handles cross FFI as u64 (0 = null). */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <linux/dma-buf.h>
#include <linux/sync_file.h>
#include <linux/udmabuf.h>

/* ---- udmabuf ---- */
int wlood_udmabuf_open(void) {
    return open("/dev/udmabuf", O_RDWR | O_CLOEXEC);
}
int wlood_udmabuf_create(int ufd, int memfd, unsigned long size) {
    struct udmabuf_create args = {
        .memfd = (uint32_t)memfd,
        .flags = UDMABUF_FLAGS_CLOEXEC,
        .offset = 0,
        .size = size,
    };
    return ioctl(ufd, UDMABUF_CREATE, &args);
}

/* ---- dma-buf sync_file (drmIoctl equivalent via ioctl) ---- */
int wlood_dmabuf_import_sync_file(int dmabuf_fd, unsigned int flags, int sync_file_fd) {
    struct dma_buf_import_sync_file data = { .flags = flags, .fd = sync_file_fd };
    if (ioctl(dmabuf_fd, DMA_BUF_IOCTL_IMPORT_SYNC_FILE, &data) != 0)
        return errno == ENOTTY ? -2 : -1;
    return 0;
}
int wlood_dmabuf_export_sync_file(int dmabuf_fd, unsigned int flags) {
    struct dma_buf_export_sync_file data = { .flags = flags, .fd = -1 };
    if (ioctl(dmabuf_fd, DMA_BUF_IOCTL_EXPORT_SYNC_FILE, &data) != 0)
        return -1;
    return data.fd;
}

/* ---- libdrm dumb buffers ---- */
typedef int (*drm_mode_create_dumb_fn)(int, void *);
typedef int (*drm_mode_destroy_dumb_fn)(int, uint32_t);
typedef int (*drm_mode_map_dumb_fn)(int, uint32_t, uint64_t *);
typedef int (*drm_prime_handle_to_fd_fn)(int, uint32_t, uint32_t, int *);

static void *g_drm;
static drm_mode_create_dumb_fn p_create_dumb;
static drm_mode_destroy_dumb_fn p_destroy_dumb;
static drm_mode_map_dumb_fn p_map_dumb;
static drm_prime_handle_to_fd_fn p_prime_to_fd;

struct create_dumb_args {
    uint32_t height, width, bpp, flags;
    uint64_t handle, pitch, size;
};

static int load_drm(void) {
    if (p_create_dumb) return 1;
    g_drm = dlopen("libdrm.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!g_drm) return 0;
    p_create_dumb = (drm_mode_create_dumb_fn)dlsym(g_drm, "drmModeCreateDumb");
    p_destroy_dumb = (drm_mode_destroy_dumb_fn)dlsym(g_drm, "drmModeDestroyDumb");
    p_map_dumb = (drm_mode_map_dumb_fn)dlsym(g_drm, "drmModeMapDumb");
    p_prime_to_fd = (drm_prime_handle_to_fd_fn)dlsym(g_drm, "drmPrimeHandleToFD");
    return p_create_dumb && p_destroy_dumb && p_map_dumb && p_prime_to_fd;
}

/* Returns 0 ok; out: handle(u32), pitch(u64-compatible), size. */
int wlood_drm_dumb_create(int fd, unsigned int w, unsigned int h, unsigned int bpp,
                          unsigned int *handle_out, unsigned long *pitch_out, unsigned long *size_out) {
    if (!load_drm()) return -1;
    struct create_dumb_args args = { .height = h, .width = w, .bpp = bpp };
    if (p_create_dumb(fd, &args) != 0) return -1;
    *handle_out = (unsigned int)args.handle;
    *pitch_out = args.pitch;
    *size_out = args.size;
    return 0;
}
int wlood_drm_dumb_destroy(int fd, unsigned int handle) {
    if (!load_drm()) return -1;
    return p_destroy_dumb(fd, handle);
}
unsigned long wlood_drm_dumb_map(int fd, unsigned int handle, unsigned long size) {
    if (!load_drm()) return 0;
    uint64_t offset = 0;
    if (p_map_dumb(fd, handle, &offset) != 0) return 0;
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)offset);
    if (p == MAP_FAILED) return 0;
    return (unsigned long)(uintptr_t)p;
}
void wlood_drm_dumb_unmap(unsigned long ptr, unsigned long size) {
    if (ptr) munmap((void *)(uintptr_t)ptr, size);
}
int wlood_drm_prime_fd(int fd, unsigned int handle) {
    if (!load_drm()) return -1;
    int out = -1;
    if (p_prime_to_fd(fd, handle, 0, &out) != 0) return -1;
    return out;
}

/* ---- GBM ---- */
typedef void *(*gbm_device_create_fn)(int);
typedef void *(*gbm_bo_create_with_modifiers_fn)(void *, unsigned int, unsigned int, uint32_t, const uint64_t *, unsigned int);
typedef void *(*gbm_bo_create_fn)(void *, unsigned int, unsigned int, uint32_t, uint32_t);
typedef void (*gbm_bo_destroy_fn)(void *);
typedef uint32_t (*gbm_bo_get_stride_fn)(void *);
typedef uint32_t (*gbm_bo_get_offset_fn)(void *, int);
typedef uint32_t (*gbm_bo_get_format_fn)(void *);
typedef uint64_t (*gbm_bo_get_modifier_fn)(void *);
typedef int (*gbm_bo_get_fd_fn)(void *);
typedef uint32_t (*gbm_bo_get_handle_fn)(void *);
typedef void *(*gbm_bo_map_fn)(void *, int, int, unsigned int, unsigned int, uint32_t, uint32_t *, void **);
typedef void (*gbm_bo_unmap_fn)(void *, void *);
typedef void (*gbm_device_destroy_fn)(void *);

static void *g_gbm;
static gbm_device_create_fn p_gbm_create;
static gbm_bo_create_with_modifiers_fn p_gbm_bo_create_mod;
static gbm_bo_create_fn p_gbm_bo_create;
static gbm_bo_destroy_fn p_gbm_bo_destroy;
static gbm_bo_get_stride_fn p_gbm_stride;
static gbm_bo_get_offset_fn p_gbm_offset;
static gbm_bo_get_format_fn p_gbm_format;
static gbm_bo_get_modifier_fn p_gbm_modifier;
static gbm_bo_get_fd_fn p_gbm_fd;
static gbm_bo_map_fn p_gbm_map;
static gbm_bo_unmap_fn p_gbm_unmap;
static gbm_device_destroy_fn p_gbm_dev_destroy;

static int load_gbm(void) {
    if (p_gbm_create) return 1;
    g_gbm = dlopen("libgbm.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!g_gbm) return 0;
    p_gbm_create = (gbm_device_create_fn)dlsym(g_gbm, "gbm_device_create");
    p_gbm_bo_create_mod = (gbm_bo_create_with_modifiers_fn)dlsym(g_gbm, "gbm_bo_create_with_modifiers");
    p_gbm_bo_create = (gbm_bo_create_fn)dlsym(g_gbm, "gbm_bo_create");
    p_gbm_bo_destroy = (gbm_bo_destroy_fn)dlsym(g_gbm, "gbm_bo_destroy");
    p_gbm_stride = (gbm_bo_get_stride_fn)dlsym(g_gbm, "gbm_bo_get_stride");
    p_gbm_offset = (gbm_bo_get_offset_fn)dlsym(g_gbm, "gbm_bo_get_offset");
    p_gbm_format = (gbm_bo_get_format_fn)dlsym(g_gbm, "gbm_bo_get_format");
    p_gbm_modifier = (gbm_bo_get_modifier_fn)dlsym(g_gbm, "gbm_bo_get_modifier");
    p_gbm_fd = (gbm_bo_get_fd_fn)dlsym(g_gbm, "gbm_bo_get_fd");
    p_gbm_map = (gbm_bo_map_fn)dlsym(g_gbm, "gbm_bo_map");
    p_gbm_unmap = (gbm_bo_unmap_fn)dlsym(g_gbm, "gbm_bo_unmap");
    p_gbm_dev_destroy = (gbm_device_destroy_fn)dlsym(g_gbm, "gbm_device_destroy");
    return p_gbm_create && p_gbm_bo_create;
}

unsigned long wlood_gbm_device_create(int fd) {
    if (!load_gbm()) return 0;
    return (unsigned long)(uintptr_t)p_gbm_create(fd);
}
void wlood_gbm_device_destroy(unsigned long dev) {
    if (dev && p_gbm_dev_destroy) p_gbm_dev_destroy((void *)(uintptr_t)dev);
}
unsigned long wlood_gbm_bo_create(unsigned long dev, unsigned int w, unsigned int h, unsigned int format, unsigned long modifier, unsigned int use_flags, int with_modifier) {
    if (!dev || !load_gbm()) return 0;
    void *bo = NULL;
    if (with_modifier && p_gbm_bo_create_mod) {
        uint64_t mods[1] = { modifier };
        bo = p_gbm_bo_create_mod((void *)(uintptr_t)dev, w, h, format, mods, 1);
    } else {
        bo = p_gbm_bo_create((void *)(uintptr_t)dev, w, h, format, use_flags);
    }
    return (unsigned long)(uintptr_t)bo;
}
void wlood_gbm_bo_destroy(unsigned long bo) {
    if (bo && p_gbm_bo_destroy) p_gbm_bo_destroy((void *)(uintptr_t)bo);
}
unsigned int wlood_gbm_bo_get_stride(unsigned long bo) {
    return (bo && p_gbm_stride) ? p_gbm_stride((void *)(uintptr_t)bo) : 0;
}
unsigned int wlood_gbm_bo_get_offset(unsigned long bo, int plane) {
    return (bo && p_gbm_offset) ? p_gbm_offset((void *)(uintptr_t)bo, plane) : 0;
}
unsigned int wlood_gbm_bo_get_format(unsigned long bo) {
    return (bo && p_gbm_format) ? p_gbm_format((void *)(uintptr_t)bo) : 0;
}
unsigned long wlood_gbm_bo_get_modifier(unsigned long bo) {
    return (bo && p_gbm_modifier) ? p_gbm_modifier((void *)(uintptr_t)bo) : 0xffffffffffffffffUL;
}
int wlood_gbm_bo_get_fd(unsigned long bo) {
    return (bo && p_gbm_fd) ? p_gbm_fd((void *)(uintptr_t)bo) : -1;
}
unsigned long wlood_gbm_bo_map(unsigned long bo, int x, int y, unsigned int w, unsigned int h, unsigned int flags, unsigned int *stride_out, void **map_out) {
    if (!bo || !p_gbm_map) return 0;
    void *map = NULL;
    uint32_t stride = 0;
    void *result = p_gbm_map((void *)(uintptr_t)bo, x, y, w, h, flags, &stride, &map);
    if (!result) return 0;
    *stride_out = stride;
    *map_out = map;
    return (unsigned long)(uintptr_t)result;
}
void wlood_gbm_bo_unmap(unsigned long bo, unsigned long map) {
    if (bo && map && p_gbm_unmap) p_gbm_unmap((void *)(uintptr_t)bo, (void *)(uintptr_t)map);
}

/* ---- DRM sync objects (raw ioctls via <drm/drm.h>) ---- */
#include <drm/drm.h>

int wlood_drm_syncobj_create(int fd, unsigned int flags, unsigned int *handle_out) {
    struct drm_syncobj_create args = { .flags = flags };
    if (ioctl(fd, DRM_IOCTL_SYNCOBJ_CREATE, &args) != 0) return -errno;
    *handle_out = args.handle;
    return 0;
}
int wlood_drm_syncobj_destroy(int fd, unsigned int handle) {
    struct drm_syncobj_destroy args = { .handle = handle };
    return ioctl(fd, DRM_IOCTL_SYNCOBJ_DESTROY, &args) ? -errno : 0;
}
int wlood_drm_syncobj_handle_to_fd(int fd, unsigned int handle, unsigned int flags, int *out_fd) {
    struct drm_syncobj_handle args = { .handle = handle, .flags = flags };
    if (ioctl(fd, DRM_IOCTL_SYNCOBJ_HANDLE_TO_FD, &args) != 0) return -errno;
    *out_fd = args.fd;
    return 0;
}
int wlood_drm_syncobj_fd_to_handle(int fd, int in_fd, unsigned int flags, unsigned int *handle_out) {
    struct drm_syncobj_handle args = { .fd = in_fd, .flags = flags };
    if (ioctl(fd, DRM_IOCTL_SYNCOBJ_FD_TO_HANDLE, &args) != 0) return -errno;
    *handle_out = args.handle;
    return 0;
}
int wlood_drm_syncobj_transfer(int fd, unsigned int dst_handle, unsigned long dst_point,
                               unsigned int src_handle, unsigned long src_point, unsigned int flags) {
    struct drm_syncobj_transfer args = {
        .src_handle = src_handle, .src_point = src_point,
        .dst_handle = dst_handle, .dst_point = dst_point, .flags = flags,
    };
    return ioctl(fd, DRM_IOCTL_SYNCOBJ_TRANSFER, &args) ? -errno : 0;
}
int wlood_drm_syncobj_timeline_signal(int fd, unsigned int *handles, unsigned long *points, unsigned int count) {
    struct drm_syncobj_timeline_array args = {
        .handles = (uint64_t)(uintptr_t)handles,
        .points = (uint64_t)(uintptr_t)points,
        .count_handles = count,
    };
    return ioctl(fd, DRM_IOCTL_SYNCOBJ_TIMELINE_SIGNAL, &args) ? -errno : 0;
}
int wlood_drm_syncobj_timeline_wait(int fd, unsigned int *handles, unsigned long *points, unsigned int count,
                                    long long timeout_nsec, unsigned int flags, unsigned int *first_signaled) {
    struct drm_syncobj_timeline_wait args = {
        .handles = (uint64_t)(uintptr_t)handles,
        .points = (uint64_t)(uintptr_t)points,
        .timeout_nsec = timeout_nsec,
        .count_handles = count,
        .flags = flags,
    };
    int ret = ioctl(fd, DRM_IOCTL_SYNCOBJ_TIMELINE_WAIT, &args);
    *first_signaled = args.first_signaled;
    return ret ? -errno : 0;
}
int wlood_drm_syncobj_timeline_query(int fd, unsigned int *handles, unsigned long *points, unsigned int count, unsigned int flags, unsigned long *max_point_out) {
    struct drm_syncobj_timeline_array args = {
        .handles = (uint64_t)(uintptr_t)handles,
        .points = (uint64_t)(uintptr_t)points,
        .count_handles = count,
        .flags = flags,
    };
    if (ioctl(fd, DRM_IOCTL_SYNCOBJ_QUERY, &args) != 0) return -errno;
    *max_point_out = points[0];
    return 0;
}
int wlood_drm_syncobj_eventfd(int fd, unsigned int handle, unsigned long point, int evfd, unsigned int flags) {
    struct drm_syncobj_eventfd args = { .handle = handle, .flags = flags, .point = point, .fd = evfd };
    return ioctl(fd, DRM_IOCTL_SYNCOBJ_EVENTFD, &args) ? -errno : 0;
}
int wlood_sync_file_merge(int fd1, int fd2) {
    struct sync_merge_data args = { .fd2 = fd2, .fence = -1 };
    if (ioctl(fd1, SYNC_IOC_MERGE, &args) != 0) return -1;
    return args.fence;
}
