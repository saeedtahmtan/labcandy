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

/* ---- backend/drm + backend/session additions (append-only) ---- */
/* Mirrored libdrm ABI structs (xf86drmMode.h needs -I/usr/include/libdrm,
 * which the Blood build does not pass; layouts are stable ABI). */
#include <linux/kd.h>
#include <linux/vt.h>
typedef struct { int count_fbs; uint32_t *fbs; int count_crtcs; uint32_t *crtcs; int count_connectors; uint32_t *connectors; int count_encoders; uint32_t *encoders; uint32_t min_width, max_width, min_height, max_height; } drmModeRes;
typedef struct { uint32_t clock; uint16_t hdisplay, hsync_start, hsync_end, htotal, hskew; uint16_t vdisplay, vsync_start, vsync_end, vtotal, vscan; uint32_t vrefresh; uint32_t flags; uint32_t type; char name[32]; } drmModeModeInfo;
typedef struct { uint32_t fb_id, width, height, pitch, bpp, depth, handle; } drmModeFB;
typedef struct { uint32_t id, length; void *data; } drmModePropertyBlobRes;
typedef struct { uint32_t prop_id, flags; char name[32]; int count_values; uint64_t *values; int count_enums; struct { uint64_t value; char name[32]; } *enums; int count_blobs; uint32_t *blob_ids; } drmModePropertyRes;
typedef struct { uint32_t crtc_id, buffer_id, x, y, width, height; int mode_valid; drmModeModeInfo mode; int gamma_size; } drmModeCrtc;
typedef struct { uint32_t encoder_id, encoder_type, crtc_id, possible_crtcs, possible_clones; } drmModeEncoder;
typedef struct { uint32_t connector_id, encoder_id, connector_type, connector_type_id; int connection; uint32_t mmWidth, mmHeight; int subpixel; int count_modes; drmModeModeInfo *modes; int count_props; uint32_t *props; uint64_t *prop_values; int count_encoders; uint32_t *encoders; } drmModeConnector;
typedef struct { uint32_t count_props; uint32_t *props; uint64_t *prop_values; } drmModeObjectProperties;
typedef struct { uint32_t count_formats; uint32_t *formats; uint32_t plane_id, crtc_id, fb_id, crtc_x, crtc_y, x, y, possible_crtcs, gamma_size; } drmModePlane;
typedef struct { uint32_t count_planes; uint32_t *planes; } drmModePlaneRes;
typedef struct { uint32_t count; uint32_t *lessees; } drmModeLesseeListRes;
typedef struct { int version_major, version_minor, version_patchlevel, name_len; char *name; int date_len; char *date; int desc_len; char *desc; } drmVersion;
typedef struct _drmEventContext { int version; void (*vblank_handler)(int, unsigned int, unsigned int, unsigned int, void *); void (*page_flip_handler)(int, unsigned int, unsigned int, unsigned int, void *); void (*page_flip_handler2)(int, unsigned int, unsigned int, unsigned int, unsigned int, void *); void (*sequence_handler)(int, unsigned int, uint64_t, uint64_t, uint64_t, void *); } drmEventContext;
#undef DRM_MODE_PROP_RANGE
#undef DRM_MODE_PROP_LEGACY_TYPE
#undef DRM_MODE_FB_MODIFIERS
#define DRM_MODE_OBJECT_ANY 0
#define DRM_MODE_OBJECT_CONNECTOR 0xc0c0c0c0
#define DRM_MODE_OBJECT_CRTC 0xcccccccc
#define DRM_MODE_OBJECT_PLANE 0xeeeeeeee
#define DRM_MODE_PROP_RANGE (1u << 1)
#define DRM_MODE_PROP_LEGACY_TYPE 0x3a
#define DRM_MODE_PROP_EXTENDED_TYPE 0x0000ffc0
#define DRM_MODE_FB_MODIFIERS (1u << 1)

static void *g_drm_full;
typedef drmModeRes *(*get_resources_fn)(int);
typedef drmModeConnector *(*get_connector_fn)(int, uint32_t);
typedef drmModeEncoder *(*get_encoder_fn)(int, uint32_t);
typedef drmModeCrtc *(*get_crtc_fn)(int, uint32_t);
typedef drmModePlaneRes *(*get_plane_res_fn)(int);
typedef drmModePlane *(*get_plane_fn)(int, uint32_t);
typedef drmModeObjectProperties *(*get_obj_props_fn)(int, uint32_t, uint32_t);
typedef drmModePropertyRes *(*get_prop_fn)(int, uint32_t);
typedef drmModePropertyBlobRes *(*get_blob_fn)(int, uint32_t);
typedef int (*get_cap_fn)(int, int, uint64_t *);
typedef int (*set_client_cap_fn)(int, uint64_t, uint64_t);
typedef int (*create_blob_fn)(int, const void *, size_t, uint32_t *);
typedef int (*destroy_blob_fn)(int, uint32_t);
typedef int (*prime_fd_to_handle_fn)(int, int, uint32_t *);
typedef int (*close_handle_fn)(int, uint32_t);
typedef int (*addfb2_fn)(int, unsigned int, unsigned int, uint32_t, uint32_t *, uint32_t *, uint32_t *, uint64_t *, uint32_t *, unsigned int);
typedef int (*addfb_fn)(int, unsigned int, unsigned int, unsigned int, unsigned int, unsigned int, unsigned int, uint32_t *);
typedef int (*rmfb_fn)(int, uint32_t);
typedef int (*set_crtc_fn)(int, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *, int, drmModeModeInfo *);
typedef int (*conn_set_prop_fn)(int, uint32_t, uint32_t, uint64_t);
typedef int (*obj_set_prop_fn)(int, uint32_t, uint32_t, uint32_t, uint64_t);
typedef int (*crtc_set_gamma_fn)(int, uint32_t, int, uint16_t *, uint16_t *, uint16_t *);
typedef int (*set_cursor_fn)(int, uint32_t, uint32_t, unsigned int, unsigned int);
typedef int (*move_cursor_fn)(int, uint32_t, int, int);
typedef int (*page_flip_fn)(int, uint32_t, uint32_t, unsigned int, void *);
typedef drmModeFB *(*get_fb_fn)(int, uint32_t);
typedef int (*is_kms_fn)(int);
typedef int (*is_master_fn)(int);
typedef int (*drop_master_fn)(int);
typedef char *(*dev_name_fn)(int);
typedef drmVersion *(*get_version_fn)(int);
typedef drmModeLesseeListRes *(*list_lessees_fn)(int);
typedef int (*create_lease_fn)(int, const uint32_t *, int, int, uint32_t *);
typedef int (*revoke_lease_fn)(int, uint32_t);
typedef int (*handle_event_fn)(int, drmEventContext *);

static get_resources_fn q_get_resources;
static get_connector_fn q_get_connector;
static get_encoder_fn q_get_encoder;
static get_crtc_fn q_get_crtc;
static get_plane_res_fn q_get_plane_res;
static get_plane_fn q_get_plane;
static get_obj_props_fn q_get_obj_props;
static get_prop_fn q_get_prop;
static get_blob_fn q_get_blob;
static get_cap_fn q_get_cap;
static set_client_cap_fn q_set_client_cap;
static create_blob_fn q_create_blob;
static destroy_blob_fn q_destroy_blob;
static prime_fd_to_handle_fn q_prime_fd_to_handle;
static close_handle_fn q_close_handle;
static addfb2_fn q_addfb2;
static addfb_fn q_addfb;
static rmfb_fn q_rmfb;
static set_crtc_fn q_set_crtc;
static conn_set_prop_fn q_conn_set_prop;
static obj_set_prop_fn q_obj_set_prop;
static crtc_set_gamma_fn q_crtc_set_gamma;
static set_cursor_fn q_set_cursor;
static move_cursor_fn q_move_cursor;
static page_flip_fn q_page_flip;
static get_fb_fn q_get_fb;
static is_kms_fn q_is_kms;
static is_master_fn q_is_master;
static drop_master_fn q_drop_master;
static dev_name_fn q_dev_name;
static get_version_fn q_get_version;
static list_lessees_fn q_list_lessees;
static create_lease_fn q_create_lease;
static revoke_lease_fn q_revoke_lease;
static handle_event_fn q_handle_event;
typedef void (*free_ptr_fn)(void *);
typedef uint32_t (*possible_crtcs_fn)(int, drmModeConnector *);
static free_ptr_fn q_free_resources, q_free_connector, q_free_encoder, q_free_crtc, q_free_plane, q_free_plane_res, q_free_obj_props, q_free_prop, q_free_fb, q_free_version, q_free_generic;
static possible_crtcs_fn q_possible_crtcs;
#define drmModeFreeResources(p) q_free_resources(p)
#define drmModeFreeConnector(p) q_free_connector(p)
#define drmModeFreeEncoder(p) q_free_encoder(p)
#define drmModeFreeCrtc(p) q_free_crtc(p)
#define drmModeFreePlane(p) q_free_plane(p)
#define drmModeFreePlaneResources(p) q_free_plane_res(p)
#define drmModeFreeObjectProperties(p) q_free_obj_props(p)
#define drmModeFreeProperty(p) q_free_prop(p)
#define drmModeFreeFB(p) q_free_fb(p)
#define drmFreeVersion(p) q_free_version(p)
#define drmModeConnectorGetPossibleCrtcs(fd_, c_) q_possible_crtcs(fd_, c_)
static inline uint32_t drmModeGetPropertyType(const drmModePropertyRes *prop) {
    return prop->flags & (DRM_MODE_PROP_LEGACY_TYPE | DRM_MODE_PROP_EXTENDED_TYPE);
}

static unsigned long g_pf_seq, g_pf_sec, g_pf_usec;
static uint32_t g_pf_crtc;
static void pf_handler(int fd, unsigned seq, unsigned tv_sec, unsigned tv_usec, unsigned crtc_id, void *data) { (void)fd;
    (void)data; g_pf_seq = seq; g_pf_sec = tv_sec; g_pf_usec = tv_usec; g_pf_crtc = crtc_id;
}

static int load_drm_full(void) {
    if (q_get_resources) return 1;
    g_drm_full = dlopen("libdrm.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!g_drm_full) return 0;
#define SYM(field, name) field = (field##_fn)dlsym(g_drm_full, name)
    /* function-pointer typedefs above are named *_fn; assign via macro below */
    q_get_resources = (get_resources_fn)dlsym(g_drm_full, "drmModeGetResources");
    q_get_connector = (get_connector_fn)dlsym(g_drm_full, "drmModeGetConnector");
    q_get_encoder = (get_encoder_fn)dlsym(g_drm_full, "drmModeGetEncoder");
    q_get_crtc = (get_crtc_fn)dlsym(g_drm_full, "drmModeGetCrtc");
    q_get_plane_res = (get_plane_res_fn)dlsym(g_drm_full, "drmModeGetPlaneResources");
    q_get_plane = (get_plane_fn)dlsym(g_drm_full, "drmModeGetPlane");
    q_get_obj_props = (get_obj_props_fn)dlsym(g_drm_full, "drmModeObjectGetProperties");
    q_get_prop = (get_prop_fn)dlsym(g_drm_full, "drmModeGetProperty");
    q_get_blob = (get_blob_fn)dlsym(g_drm_full, "drmModeGetPropertyBlob");
    q_get_cap = (get_cap_fn)dlsym(g_drm_full, "drmGetCap");
    q_set_client_cap = (set_client_cap_fn)dlsym(g_drm_full, "drmSetClientCap");
    q_create_blob = (create_blob_fn)dlsym(g_drm_full, "drmModeCreatePropertyBlob");
    q_destroy_blob = (destroy_blob_fn)dlsym(g_drm_full, "drmModeDestroyPropertyBlob");
    q_prime_fd_to_handle = (prime_fd_to_handle_fn)dlsym(g_drm_full, "drmPrimeFDToHandle");
    q_close_handle = (close_handle_fn)dlsym(g_drm_full, "drmCloseBufferHandle");
    q_addfb2 = (addfb2_fn)dlsym(g_drm_full, "drmModeAddFB2WithModifiers");
    q_addfb = (addfb_fn)dlsym(g_drm_full, "drmModeAddFB");
    q_rmfb = (rmfb_fn)dlsym(g_drm_full, "drmModeRmFB");
    q_set_crtc = (set_crtc_fn)dlsym(g_drm_full, "drmModeSetCrtc");
    q_conn_set_prop = (conn_set_prop_fn)dlsym(g_drm_full, "drmModeConnectorSetProperty");
    q_obj_set_prop = (obj_set_prop_fn)dlsym(g_drm_full, "drmModeObjectSetProperty");
    q_crtc_set_gamma = (crtc_set_gamma_fn)dlsym(g_drm_full, "drmModeCrtcSetGamma");
    q_set_cursor = (set_cursor_fn)dlsym(g_drm_full, "drmModeSetCursor");
    q_move_cursor = (move_cursor_fn)dlsym(g_drm_full, "drmModeMoveCursor");
    q_page_flip = (page_flip_fn)dlsym(g_drm_full, "drmModePageFlip");
    q_get_fb = (get_fb_fn)dlsym(g_drm_full, "drmModeGetFB");
    q_is_kms = (is_kms_fn)dlsym(g_drm_full, "drmIsKMS");
    q_is_master = (is_master_fn)dlsym(g_drm_full, "drmIsMaster");
    q_drop_master = (drop_master_fn)dlsym(g_drm_full, "drmDropMaster");
    q_dev_name = (dev_name_fn)dlsym(g_drm_full, "drmGetDeviceNameFromFd2");
    q_get_version = (get_version_fn)dlsym(g_drm_full, "drmGetVersion");
    q_list_lessees = (list_lessees_fn)dlsym(g_drm_full, "drmModeListLessees");
    q_create_lease = (create_lease_fn)dlsym(g_drm_full, "drmModeCreateLease");
    q_revoke_lease = (revoke_lease_fn)dlsym(g_drm_full, "drmModeRevokeLease");
    q_handle_event = (handle_event_fn)dlsym(g_drm_full, "drmHandleEvent");
    q_free_resources = (free_ptr_fn)dlsym(g_drm_full, "drmModeFreeResources");
    q_free_connector = (free_ptr_fn)dlsym(g_drm_full, "drmModeFreeConnector");
    q_free_encoder = (free_ptr_fn)dlsym(g_drm_full, "drmModeFreeEncoder");
    q_free_crtc = (free_ptr_fn)dlsym(g_drm_full, "drmModeFreeCrtc");
    q_free_plane = (free_ptr_fn)dlsym(g_drm_full, "drmModeFreePlane");
    q_free_plane_res = (free_ptr_fn)dlsym(g_drm_full, "drmModeFreePlaneResources");
    q_free_obj_props = (free_ptr_fn)dlsym(g_drm_full, "drmModeFreeObjectProperties");
    q_free_prop = (free_ptr_fn)dlsym(g_drm_full, "drmModeFreeProperty");
    q_free_fb = (free_ptr_fn)dlsym(g_drm_full, "drmModeFreeFB");
    q_free_version = (free_ptr_fn)dlsym(g_drm_full, "drmFreeVersion");
    q_free_generic = (free_ptr_fn)dlsym(g_drm_full, "drmFree");
    q_possible_crtcs = (possible_crtcs_fn)dlsym(g_drm_full, "drmModeConnectorGetPossibleCrtcs");
#undef SYM
    return q_get_resources && q_get_connector;
}

struct mode_pack { int32_t vals[12]; };
static void pack_mode(const drmModeModeInfo *m, int64_t *o) {
    o[0]=m->clock; o[1]=m->hdisplay; o[2]=m->vdisplay; o[3]=m->hsync_start;
    o[4]=m->hsync_end; o[5]=m->htotal; o[6]=m->vsync_start; o[7]=m->vsync_end;
    o[8]=m->vtotal; o[9]=m->vrefresh; o[10]=m->flags; o[11]=m->type;
}
static void unpack_mode(const int64_t *o, drmModeModeInfo *m) {
    memset(m, 0, sizeof(*m));
    m->clock=(uint32_t)o[0]; m->hdisplay=(uint16_t)o[1]; m->vdisplay=(uint16_t)o[2];
    m->hsync_start=(uint16_t)o[3]; m->hsync_end=(uint16_t)o[4]; m->htotal=(uint16_t)o[5];
    m->vsync_start=(uint16_t)o[6]; m->vsync_end=(uint16_t)o[7]; m->vtotal=(uint16_t)o[8];
    m->vrefresh=(uint16_t)o[9]; m->flags=(uint32_t)o[10]; m->type=(uint32_t)o[11];
    snprintf(m->name, sizeof(m->name), "%dx%d", m->hdisplay, m->vdisplay);
}

static int copy_str(const char *s, unsigned char *buf, int cap, uint32_t *len_out) {
    if (!s) return -1;
    size_t n = strlen(s); if ((int)n > cap) n = cap;
    memcpy(buf, s, n); *len_out = (uint32_t)n; return 0;
}

int wlood_drm_get_cap(int fd, int cap, uint64_t *out) {
    if (!load_drm_full() || !q_get_cap) return -1;
    uint64_t v = 0; if (q_get_cap(fd, cap, &v) != 0) return -1; *out = v; return 0;
}
int wlood_drm_set_client_cap(int fd, uint64_t cap, uint64_t val) {
    if (!load_drm_full() || !q_set_client_cap) return -1;
    return q_set_client_cap(fd, cap, val);
}
int wlood_drm_is_kms(int fd) { return (load_drm_full() && q_is_kms) ? q_is_kms(fd) : 0; }
int wlood_drm_device_name(int fd, unsigned char *buf, int cap, uint32_t *len_out) {
    if (!load_drm_full() || !q_dev_name) return -1;
    char *s = q_dev_name(fd); if (!s) return -1;
    int r = copy_str(s, buf, cap, len_out); free(s); return r;
}
int wlood_drm_version_name(int fd, unsigned char *buf, int cap, uint32_t *len_out) {
    if (!load_drm_full() || !q_get_version) return -1;
    drmVersion *v = q_get_version(fd); if (!v) return -1;
    int r = copy_str(v->name, buf, cap, len_out); drmFreeVersion(v); return r;
}
int wlood_drm_get_resources(int fd, uint32_t *conns, uint32_t *crtcs, uint32_t *encs, uint64_t *counts, uint32_t cap) {
    if (!load_drm_full()) return -1;
    drmModeRes *r = q_get_resources(fd); if (!r) return -1;
    counts[0]=r->count_connectors; counts[1]=r->count_crtcs; counts[2]=r->count_encoders; counts[3]=r->min_width; counts[4]=r->min_height; counts[5]=r->max_width; counts[6]=r->max_height;
    uint32_t n;
    n = r->count_connectors < cap ? r->count_connectors : cap; memcpy(conns, r->connectors, n*sizeof(uint32_t));
    n = r->count_crtcs < cap ? r->count_crtcs : cap; memcpy(crtcs, r->crtcs, n*sizeof(uint32_t));
    n = r->count_encoders < cap ? r->count_encoders : cap; memcpy(encs, r->encoders, n*sizeof(uint32_t));
    drmModeFreeResources(r); return 0;
}
int wlood_drm_get_connector(int fd, uint32_t id, int64_t *out) {
    if (!load_drm_full()) return -1;
    drmModeConnector *c = q_get_connector(fd, id); if (!c) return -1;
    out[0]=c->connector_type; out[1]=c->connector_type_id; out[2]=c->connection;
    out[3]=c->encoder_id; out[4]=c->mmWidth; out[5]=c->mmHeight; out[6]=c->subpixel; out[7]=c->count_modes;
    drmModeFreeConnector(c); return 0;
}
int wlood_drm_connector_mode(int fd, uint32_t id, int idx, int64_t *out) {
    if (!load_drm_full()) return -1;
    drmModeConnector *c = q_get_connector(fd, id); if (!c) return -1;
    if (idx < 0 || idx >= c->count_modes) { drmModeFreeConnector(c); return -1; }
    pack_mode(&c->modes[idx], out); drmModeFreeConnector(c); return 0;
}
int wlood_drm_connector_possible_crtcs(int fd, uint32_t id, uint32_t *out) {
    if (!load_drm_full()) return -1;
    drmModeConnector *c = q_get_connector(fd, id); if (!c) return -1;
    *out = drmModeConnectorGetPossibleCrtcs(fd, c); drmModeFreeConnector(c); return 0;
}
int wlood_drm_get_encoder(int fd, uint32_t id, int64_t *out) {
    if (!load_drm_full() || !q_get_encoder) return -1;
    drmModeEncoder *e = q_get_encoder(fd, id); if (!e) return -1;
    out[0]=e->crtc_id; out[1]=e->possible_crtcs; out[2]=e->possible_clones;
    drmModeFreeEncoder(e); return 0;
}
int wlood_drm_get_crtc(int fd, uint32_t id, int64_t *out) {
    if (!load_drm_full() || !q_get_crtc) return -1;
    drmModeCrtc *c = q_get_crtc(fd, id); if (!c) return -1;
    out[0]=c->gamma_size; out[1]=c->mode_valid; out[2]=c->x; out[3]=c->y; out[4]=c->width; out[5]=c->height;
    if (c->mode_valid) pack_mode(&c->mode, out+6);
    drmModeFreeCrtc(c); return 0;
}
int wlood_drm_get_planes(int fd, uint32_t *ids, uint64_t *count_out, uint32_t cap) {
    if (!load_drm_full() || !q_get_plane_res) return -1;
    drmModePlaneRes *r = q_get_plane_res(fd); if (!r) return -1;
    *count_out = r->count_planes;
    uint32_t n = r->count_planes < cap ? r->count_planes : cap;
    memcpy(ids, r->planes, n*sizeof(uint32_t));
    drmModeFreePlaneResources(r); return 0;
}
int wlood_drm_get_plane(int fd, uint32_t id, int64_t *out) {
    if (!load_drm_full() || !q_get_plane) return -1;
    drmModePlane *p = q_get_plane(fd, id); if (!p) return -1;
    out[0]=p->crtc_id; out[1]=p->possible_crtcs; out[2]=p->count_formats;
    drmModeFreePlane(p); return 0;
}
int wlood_drm_plane_format(int fd, uint32_t id, int idx, uint32_t *out) {
    if (!load_drm_full() || !q_get_plane) return -1;
    drmModePlane *p = q_get_plane(fd, id); if (!p) return -1;
    if (idx < 0 || idx >= p->count_formats) { drmModeFreePlane(p); return -1; }
    *out = p->formats[idx]; drmModeFreePlane(p); return 0;
}
int wlood_drm_object_properties(int fd, uint32_t obj, uint32_t type, uint32_t *ids, uint64_t *vals, uint64_t *count_out, uint32_t cap) {
    if (!load_drm_full() || !q_get_obj_props) return -1;
    drmModeObjectProperties *p = q_get_obj_props(fd, obj, type); if (!p) return -1;
    *count_out = p->count_props;
    uint32_t n = p->count_props < cap ? p->count_props : cap;
    memcpy(ids, p->props, n*sizeof(uint32_t)); memcpy(vals, p->prop_values, n*sizeof(uint64_t));
    drmModeFreeObjectProperties(p); return 0;
}
int wlood_drm_property_info(int fd, uint32_t prop, unsigned char *name_buf, int cap, uint64_t *out) {
    if (!load_drm_full() || !q_get_prop) return -1;
    drmModePropertyRes *p = q_get_prop(fd, prop); if (!p) return -1;
    uint32_t len = 0; copy_str(p->name, name_buf, cap, &len);
    out[0]=len; out[1]=p->flags; out[2]=p->count_enums; out[3]=p->count_values;
    if (p->count_values >= 2) { out[4]=p->values[0]; out[5]=p->values[1]; }
    drmModeFreeProperty(p); return 0;
}
int wlood_drm_property_is_range(int fd, uint32_t prop, uint64_t *minv, uint64_t *maxv) {
    if (!load_drm_full() || !q_get_prop) return -1;
    drmModePropertyRes *p = q_get_prop(fd, prop); if (!p) return -1;
    int ok = drmModeGetPropertyType(p) == DRM_MODE_PROP_RANGE && p->count_values >= 2;
    if (ok) { *minv=p->values[0]; *maxv=p->values[1]; }
    drmModeFreeProperty(p); return ok ? 0 : -1;
}
int wlood_drm_property_enum_name(int fd, uint32_t obj, uint32_t prop, unsigned char *buf, int cap, uint32_t *len_out) {
    int64_t dummy[1]; (void)dummy;
    if (!load_drm_full() || !q_get_prop || !q_get_obj_props) return -1;
    uint64_t value = 0; int found = 0;
    drmModeObjectProperties *op = q_get_obj_props(fd, obj, DRM_MODE_OBJECT_ANY);
    if (!op) return -1;
    for (uint32_t i=0;i<op->count_props;i++) if (op->props[i]==prop) { value=op->prop_values[i]; found=1; break; }
    drmModeFreeObjectProperties(op);
    if (!found) return -1;
    drmModePropertyRes *p = q_get_prop(fd, prop); if (!p) return -1;
    int r = -1;
    for (int i=0;i<p->count_enums;i++) if (p->enums[i].value==value) { r = copy_str(p->enums[i].name, buf, cap, len_out); break; }
    drmModeFreeProperty(p); return r;
}
int wlood_drm_create_mode_blob(int fd, int64_t *mode, uint32_t *id_out) {
    if (!load_drm_full() || !q_create_blob) return -1;
    drmModeModeInfo m; unpack_mode(mode, &m);
    return q_create_blob(fd, &m, sizeof(m), id_out);
}
int wlood_drm_create_gamma_blob(int fd, uint32_t *lut, uint64_t size, uint32_t *id_out) {
    if (!load_drm_full() || !q_create_blob || size==0) { *id_out=0; return size==0?0:-1; }
    struct drm_color_lut *g = malloc(size*sizeof(*g));
    if (!g) return -1;
    for (uint64_t i=0;i<size;i++){ g[i].red=(uint16_t)lut[i]; g[i].green=(uint16_t)lut[i+size]; g[i].blue=(uint16_t)lut[i+2*size]; }
    int r = q_create_blob(fd, g, size*sizeof(*g), id_out); free(g); return r;
}
int wlood_drm_create_damage_blob(int fd, int64_t *rects, uint64_t count, uint32_t *id_out) {
    if (count==0) { *id_out=0; return 0; }
    if (!load_drm_full() || !q_create_blob) return -1;
    struct drm_clip_rect { int32_t x1,y1,x2,y2; } *r = malloc(count*sizeof(*r));
    if (!r) return -1;
    for (uint64_t i=0;i<count;i++){ r[i].x1=(int32_t)rects[i*4]; r[i].y1=(int32_t)rects[i*4+1]; r[i].x2=(int32_t)rects[i*4+2]; r[i].y2=(int32_t)rects[i*4+3]; }
    int ret = q_create_blob(fd, r, count*sizeof(*r), id_out); free(r); return ret;
}
int wlood_drm_destroy_blob(int fd, uint32_t id) {
    if (id==0) return 0;
    if (!load_drm_full() || !q_destroy_blob) return -1;
    return q_destroy_blob(fd, id);
}
int wlood_drm_prime_fd_to_handle(int fd, int prime_fd, uint32_t *handle_out) {
    if (!load_drm_full() || !q_prime_fd_to_handle) return -1;
    return q_prime_fd_to_handle(fd, prime_fd, handle_out);
}
int wlood_drm_close_handle(int fd, uint32_t handle) {
    if (!load_drm_full() || !q_close_handle) return -1;
    return q_close_handle(fd, handle);
}
int wlood_drm_addfb2(int fd, unsigned int w, unsigned int h, uint32_t format, uint32_t *handles, uint64_t *strides, uint64_t *offsets, uint64_t *modifiers, int use_modifiers, uint32_t *fb_out) {
    if (!load_drm_full() || !q_addfb2) return -1;
    uint32_t strides32[4], offsets32[4]; uint64_t mods[4] = {0,0,0,0};
    for (int i=0;i<4;i++){ strides32[i]=(uint32_t)strides[i]; offsets32[i]=(uint32_t)offsets[i]; mods[i]=modifiers[i]; }
    return q_addfb2(fd, w, h, format, handles, strides32, offsets32, mods, fb_out, use_modifiers ? DRM_MODE_FB_MODIFIERS : 0);
}
int wlood_drm_addfb_legacy(int fd, unsigned int w, unsigned int h, unsigned int depth, unsigned int bpp, unsigned int stride, uint32_t handle, uint32_t *fb_out) {
    if (!load_drm_full() || !q_addfb) return -1;
    return q_addfb(fd, w, h, depth, bpp, stride, handle, fb_out);
}
int wlood_drm_rmfb(int fd, uint32_t fb) {
    if (!load_drm_full() || !q_rmfb) return -1;
    return q_rmfb(fd, fb);
}
int wlood_drm_set_crtc(int fd, uint32_t crtc, uint32_t fb, unsigned int x, unsigned int y, uint32_t *conns, int count, int64_t *mode /*nullable*/, int has_mode) {
    if (!load_drm_full() || !q_set_crtc) return -1;
    drmModeModeInfo m; drmModeModeInfo *mp = NULL;
    if (has_mode) { unpack_mode(mode, &m); mp = &m; }
    return q_set_crtc(fd, crtc, fb, x, y, conns, count, mp);
}
int wlood_drm_connector_set_property(int fd, uint32_t conn, uint32_t prop, uint64_t val) {
    if (!load_drm_full() || !q_conn_set_prop) return -1;
    return q_conn_set_prop(fd, conn, prop, val);
}
int wlood_drm_object_set_property(int fd, uint32_t obj, uint32_t type, uint32_t prop, uint64_t val) {
    if (!load_drm_full() || !q_obj_set_prop) return -1;
    return q_obj_set_prop(fd, obj, type, prop, val);
}
int wlood_drm_crtc_set_gamma(int fd, uint32_t crtc, int size, uint16_t *r, uint16_t *g, uint16_t *b) {
    if (!load_drm_full() || !q_crtc_set_gamma) return -1;
    return q_crtc_set_gamma(fd, crtc, size, r, g, b);
}
int wlood_drm_set_cursor(int fd, uint32_t crtc, uint32_t handle, unsigned int w, unsigned int h) {
    if (!load_drm_full() || !q_set_cursor) return -1;
    return q_set_cursor(fd, crtc, handle, w, h);
}
int wlood_drm_move_cursor(int fd, uint32_t crtc, int x, int y) {
    if (!load_drm_full() || !q_move_cursor) return -1;
    return q_move_cursor(fd, crtc, x, y);
}
int wlood_drm_page_flip(int fd, uint32_t crtc, uint32_t fb, unsigned int flags, uint64_t user_data) {
    if (!load_drm_full() || !q_page_flip) return -1;
    return q_page_flip(fd, crtc, fb, flags, (void *)(uintptr_t)user_data);
}
int wlood_drm_get_fb_handle(int fd, uint32_t fb, uint64_t *out) {
    if (!load_drm_full() || !q_get_fb) return -1;
    drmModeFB *f = q_get_fb(fd, fb); if (!f) return -1;
    out[0]=f->handle; out[1]=f->width; out[2]=f->height; out[3]=f->pitch;
    drmModeFreeFB(f); return 0;
}
int wlood_drm_list_lessees(int fd, uint32_t *ids, uint64_t *count_out, uint32_t cap) {
    if (!load_drm_full() || !q_list_lessees) return -1;
    drmModeLesseeListRes *l = q_list_lessees(fd); if (!l) return -1;
    *count_out = l->count;
    uint32_t n = l->count < cap ? l->count : cap; memcpy(ids, l->lessees, n*sizeof(uint32_t));
    if (q_free_generic) q_free_generic(l); return 0;
}
int wlood_drm_create_lease(int fd, uint32_t *objects, int count, int flags, uint32_t *lessee_out) {
    if (!load_drm_full() || !q_create_lease) return -1;
    return q_create_lease(fd, objects, count, flags, lessee_out);
}
int wlood_drm_revoke_lease(int fd, uint32_t lessee_id) {
    if (!load_drm_full() || !q_revoke_lease) return -1;
    return q_revoke_lease(fd, lessee_id);
}
int wlood_drm_handle_event(int fd, uint64_t *out) {
    if (!load_drm_full() || !q_handle_event) return -1;
    drmEventContext ctx = { .version = 3, .page_flip_handler2 = pf_handler };
    g_pf_seq = g_pf_sec = g_pf_usec = 0; g_pf_crtc = 0;
    int r = q_handle_event(fd, &ctx);
    out[0]=g_pf_seq; out[1]=g_pf_sec; out[2]=g_pf_usec; out[3]=g_pf_crtc;
    return r;
}
int wlood_drm_open_nonmaster(const char *path) {
    int fd = open(path, O_RDWR | O_CLOEXEC); if (fd < 0) return -1;
    if (load_drm_full() && q_is_master && q_is_master(fd) && q_drop_master && q_drop_master(fd) < 0) { close(fd); return -1; }
    return fd;
}
int wlood_session_change_vt(int fd, int vt) {
    if (ioctl(fd, VT_ACTIVATE, vt) != 0) return -1;
    return ioctl(fd, VT_WAITACTIVE, vt);
}
int wlood_session_vt_get_active(int fd, int64_t *out) {
    struct vt_stat st; memset(&st, 0, sizeof(st));
    if (ioctl(fd, VT_GETSTATE, &st) != 0) return -1;
    *out = st.v_active; return 0;
}
int wlood_session_open_device(const char *path, int *device_id_out) {
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    *device_id_out = fd;
    return fd;
}
int wlood_drm_atomic_commit(int fd, uint32_t *ids, uint32_t *props, uint64_t *vals, uint32_t count, unsigned int flags, uint64_t user_data) {
    if (count == 0) {
        struct drm_mode_atomic empty = {0};
        empty.flags = flags; empty.user_data = user_data;
        return ioctl(fd, DRM_IOCTL_MODE_ATOMIC, &empty) ? -errno : 0;
    }
    /* Group entries by object id preserving first-seen order. */
    uint32_t *objs = malloc(count*sizeof(uint32_t));
    uint32_t *counts = calloc(count, sizeof(uint32_t));
    uint32_t *prop_arr = malloc(count*sizeof(uint32_t));
    uint64_t *val_arr = malloc(count*sizeof(uint64_t));
    if (!objs || !counts || !prop_arr || !val_arr) { free(objs); free(counts); free(prop_arr); free(val_arr); return -ENOMEM; }
    uint32_t nobj = 0;
    for (uint32_t i=0;i<count;i++) {
        uint32_t idx = nobj;
        for (uint32_t j=0;j<nobj;j++) if (objs[j]==ids[i]) { idx=j; break; }
        if (idx==nobj) objs[nobj++]=ids[i];
        counts[idx]++; prop_arr[i]=props[i]; val_arr[i]=vals[i];
    }
    /* Reorder props/vals grouped by object order. */
    uint32_t *p2 = malloc(count*sizeof(uint32_t)); uint64_t *v2 = malloc(count*sizeof(uint64_t));
    if (!p2 || !v2) { free(objs);free(counts);free(prop_arr);free(val_arr);free(p2);free(v2); return -ENOMEM; }
    uint32_t pos = 0;
    for (uint32_t o=0;o<nobj;o++) for (uint32_t i=0;i<count;i++) if (ids[i]==objs[o]) { p2[pos]=props[i]; v2[pos]=vals[i]; pos++; }
    struct drm_mode_atomic args = {0};
    args.flags = flags; args.count_objs = nobj;
    args.objs_ptr = (uint64_t)(uintptr_t)objs;
    args.count_props_ptr = (uint64_t)(uintptr_t)counts;
    args.props_ptr = (uint64_t)(uintptr_t)p2;
    args.prop_values_ptr = (uint64_t)(uintptr_t)v2;
    args.user_data = user_data;
    int ret = ioctl(fd, DRM_IOCTL_MODE_ATOMIC, &args);
    int e = errno;
    free(objs); free(counts); free(prop_arr); free(val_arr); free(p2); free(v2);
    return ret ? -e : 0;
}

long wlood_lseek(int fd, long offset, int whence) {
    return (long)lseek(fd, (off_t)offset, whence);
}
