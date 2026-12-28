/* EGL/GLES2 shim for Blood: dlopen libEGL.so.1 + libGLESv2.so.2
 * ABI: each Blood slice param expands to (ptr, len) in C, in order.
 * (fallback libGLESv2.so.1), no link flags needed. Handles cross
 * FFI as u64 (0 = null). Port of the wlroots render/egl.c display
 * init chain (DEVICE -> GBM -> surfaceless -> default) and the
 * GLES2 entry points used by render/gles2 sources. */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

typedef void *(*egl_get_platform_display_fn)(EGLenum, void *, const EGLint *);
typedef void *(*egl_create_image_fn)(EGLDisplay, EGLContext, EGLenum, void *, const EGLint *);
typedef unsigned char (*egl_destroy_image_fn)(EGLDisplay, void *);
typedef unsigned char (*egl_query_dmabuf_formats_fn)(EGLDisplay, EGLint, EGLint *, EGLint *);
typedef unsigned char (*egl_query_dmabuf_modifiers_fn)(EGLDisplay, EGLint, EGLint, uint64_t *, EGLBoolean *, EGLint *);
typedef unsigned char (*egl_query_devices_fn)(EGLint, EGLDeviceEXT *, EGLint *);
typedef const char *(*egl_query_device_string_fn)(EGLDeviceEXT, EGLint);
typedef unsigned char (*egl_query_device_attrib_fn)(EGLDeviceEXT, EGLint, EGLAttrib *);
typedef unsigned char (*egl_query_display_attrib_fn)(EGLDisplay, EGLint, EGLAttrib *);
typedef void *(*egl_create_sync_fn)(EGLDisplay, EGLenum, const EGLint *);
typedef unsigned char (*egl_destroy_sync_fn)(EGLDisplay, void *);
typedef int (*egl_dup_fence_fd_fn)(EGLDisplay, void *);
typedef unsigned char (*egl_wait_sync_fn)(EGLDisplay, void *, EGLint);
typedef void (*gl_debug_group_push_fn)(GLenum, GLint, GLsizei, const char *);
typedef void (*gl_debug_group_pop_fn)(void);
typedef void (*gl_gen_queries_fn)(GLsizei, GLuint *);
typedef void (*gl_delete_queries_fn)(GLsizei, const GLuint *);
typedef void (*gl_query_counter_fn)(GLuint, GLenum);
typedef void (*gl_get_query_objectiv_fn)(GLuint, GLenum, GLint *);
typedef void (*gl_get_query_objectui64v_fn)(GLuint, GLenum, GLuint64 *);
typedef void (*gl_get_integer64v_fn)(GLenum, GLint64 *);
typedef GLenum (*gl_get_graphics_reset_status_fn)(void);
typedef void (*gl_egl_image_target_texture_fn)(GLenum, void *);
typedef void (*gl_egl_image_target_renderbuffer_fn)(GLenum, void *);

static void *g_egl_lib, *g_gl_lib;
static egl_get_platform_display_fn p_egl_get_platform_display;
static egl_create_image_fn p_egl_create_image;
static egl_destroy_image_fn p_egl_destroy_image;
static egl_query_dmabuf_formats_fn p_egl_query_dmabuf_formats;
static egl_query_dmabuf_modifiers_fn p_egl_query_dmabuf_modifiers;
static egl_query_devices_fn p_egl_query_devices;
static egl_query_device_string_fn p_egl_query_device_string;
static egl_query_device_attrib_fn p_egl_query_device_attrib;
static egl_query_display_attrib_fn p_egl_query_display_attrib;
static egl_create_sync_fn p_egl_create_sync;
static egl_destroy_sync_fn p_egl_destroy_sync;
static egl_dup_fence_fd_fn p_egl_dup_fence;
static egl_wait_sync_fn p_egl_wait_sync;
static gl_debug_group_push_fn p_gl_push_group;
static gl_debug_group_pop_fn p_gl_pop_group;
static gl_gen_queries_fn p_gl_gen_queries;
static gl_delete_queries_fn p_gl_delete_queries;
static gl_query_counter_fn p_gl_query_counter;
static gl_get_query_objectiv_fn p_gl_get_query_objectiv;
static gl_get_query_objectui64v_fn p_gl_get_query_objectui64v;
static gl_get_integer64v_fn p_gl_get_integer64v;
static gl_get_graphics_reset_status_fn p_gl_reset_status;
static gl_egl_image_target_texture_fn p_gl_image_target_texture;
static gl_egl_image_target_renderbuffer_fn p_gl_image_target_renderbuffer;

/* Core EGL/GL entry points resolved via dlsym (no link-time libs). */
static const char *(*p_eglQueryString)(void *, int);
static unsigned char (*p_eglInitialize)(void *, EGLint *, EGLint *);
static unsigned char (*p_eglTerminate)(void *);
static unsigned char (*p_eglBindAPI)(unsigned int);
static void *(*p_eglCreateContext)(void *, void *, void *, const EGLint *);
static unsigned char (*p_eglDestroyContext)(void *, void *);
static unsigned char (*p_eglMakeCurrent)(void *, void *, void *, void *);
static void *(*p_eglGetCurrentDisplay)(void);
static void *(*p_eglGetCurrentContext)(void);
static void *(*p_eglGetCurrentSurface)(int);
static void *(*p_eglGetDisplay)(void *);
static unsigned char (*p_eglReleaseThread)(void);
static unsigned char (*p_eglChooseConfig)(void *, const EGLint *, void **, EGLint, EGLint *);
static unsigned char (*p_eglQueryContext)(void *, void *, int, EGLint *);
static unsigned int (*p_eglGetError)(void);
static const unsigned char *(*p_glGetString)(unsigned int);

#define GLFN(name) ((void *)dlsym(g_gl_lib, #name))
static const char *gl_last_image_target_err;

static void *(*p_eglGetProcAddress)(const char *);
static void *egl_proc(const char *name) {
    if (!p_eglGetProcAddress)
        p_eglGetProcAddress = (typeof(p_eglGetProcAddress))dlsym(g_egl_lib, "eglGetProcAddress");
    if (!p_eglGetProcAddress) return NULL;
    return p_eglGetProcAddress(name);
}

static int load_egl(void) {
    if (p_egl_get_platform_display) return 1;
    g_egl_lib = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!g_egl_lib) g_egl_lib = dlopen("libEGL.so", RTLD_NOW | RTLD_LOCAL);
    if (!g_egl_lib) return 0;
    g_gl_lib = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!g_gl_lib) g_gl_lib = dlopen("libGLESv2.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!g_gl_lib) g_gl_lib = dlopen("libGLESv2.so", RTLD_NOW | RTLD_LOCAL);
    if (!g_gl_lib) return 0;
    p_egl_get_platform_display = (egl_get_platform_display_fn)egl_proc("eglGetPlatformDisplayEXT");
    p_egl_create_image = (egl_create_image_fn)egl_proc("eglCreateImageKHR");
    p_egl_destroy_image = (egl_destroy_image_fn)egl_proc("eglDestroyImageKHR");
    p_egl_query_dmabuf_formats = (egl_query_dmabuf_formats_fn)egl_proc("eglQueryDmaBufFormatsEXT");
    p_egl_query_dmabuf_modifiers = (egl_query_dmabuf_modifiers_fn)egl_proc("eglQueryDmaBufModifiersEXT");
    p_egl_query_devices = (egl_query_devices_fn)egl_proc("eglQueryDevicesEXT");
    p_egl_query_device_string = (egl_query_device_string_fn)egl_proc("eglQueryDeviceStringEXT");
    p_egl_query_device_attrib = (egl_query_device_attrib_fn)egl_proc("eglQueryDeviceAttribEXT");
    p_egl_query_display_attrib = (egl_query_display_attrib_fn)egl_proc("eglQueryDisplayAttribEXT");
    p_egl_create_sync = (egl_create_sync_fn)egl_proc("eglCreateSyncKHR");
    p_egl_destroy_sync = (egl_destroy_sync_fn)egl_proc("eglDestroySyncKHR");
    p_egl_dup_fence = (egl_dup_fence_fd_fn)egl_proc("eglDupNativeFenceFDANDROID");
    p_egl_wait_sync = (egl_wait_sync_fn)egl_proc("eglWaitSyncKHR");
    p_gl_push_group = (gl_debug_group_push_fn)egl_proc("glPushDebugGroupKHR");
    p_gl_pop_group = (gl_debug_group_pop_fn)egl_proc("glPopDebugGroupKHR");
    p_gl_gen_queries = (gl_gen_queries_fn)egl_proc("glGenQueriesEXT");
    p_gl_delete_queries = (gl_delete_queries_fn)egl_proc("glDeleteQueriesEXT");
    p_gl_query_counter = (gl_query_counter_fn)egl_proc("glQueryCounterEXT");
    p_gl_get_query_objectiv = (gl_get_query_objectiv_fn)egl_proc("glGetQueryObjectivEXT");
    p_gl_get_query_objectui64v = (gl_get_query_objectui64v_fn)egl_proc("glGetQueryObjectui64vEXT");
    p_gl_get_integer64v = (gl_get_integer64v_fn)egl_proc("glGetInteger64vEXT");
    if (!p_gl_get_integer64v) p_gl_get_integer64v = (gl_get_integer64v_fn)GLFN(glGetInteger64v);
    p_gl_reset_status = (gl_get_graphics_reset_status_fn)egl_proc("glGetGraphicsResetStatusKHR");
    p_gl_image_target_texture = (gl_egl_image_target_texture_fn)egl_proc("glEGLImageTargetTexture2DOES");
    p_gl_image_target_renderbuffer = (gl_egl_image_target_renderbuffer_fn)egl_proc("glEGLImageTargetRenderbufferStorageOES");

    p_eglQueryString = (typeof(p_eglQueryString))dlsym(g_egl_lib, "eglQueryString");
    p_eglInitialize = (typeof(p_eglInitialize))dlsym(g_egl_lib, "eglInitialize");
    p_eglTerminate = (typeof(p_eglTerminate))dlsym(g_egl_lib, "eglTerminate");
    p_eglBindAPI = (typeof(p_eglBindAPI))dlsym(g_egl_lib, "eglBindAPI");
    p_eglCreateContext = (typeof(p_eglCreateContext))dlsym(g_egl_lib, "eglCreateContext");
    p_eglDestroyContext = (typeof(p_eglDestroyContext))dlsym(g_egl_lib, "eglDestroyContext");
    p_eglMakeCurrent = (typeof(p_eglMakeCurrent))dlsym(g_egl_lib, "eglMakeCurrent");
    p_eglGetCurrentDisplay = (typeof(p_eglGetCurrentDisplay))dlsym(g_egl_lib, "eglGetCurrentDisplay");
    p_eglGetCurrentContext = (typeof(p_eglGetCurrentContext))dlsym(g_egl_lib, "eglGetCurrentContext");
    p_eglGetCurrentSurface = (typeof(p_eglGetCurrentSurface))dlsym(g_egl_lib, "eglGetCurrentSurface");
    p_eglGetDisplay = (typeof(p_eglGetDisplay))dlsym(g_egl_lib, "eglGetDisplay");
    p_eglReleaseThread = (typeof(p_eglReleaseThread))dlsym(g_egl_lib, "eglReleaseThread");
    p_eglChooseConfig = (typeof(p_eglChooseConfig))dlsym(g_egl_lib, "eglChooseConfig");
    p_eglQueryContext = (typeof(p_eglQueryContext))dlsym(g_egl_lib, "eglQueryContext");
    p_eglGetError = (typeof(p_eglGetError))dlsym(g_egl_lib, "eglGetError");
    p_glGetString = (typeof(p_glGetString))dlsym(g_gl_lib, "glGetString");
    return p_egl_get_platform_display != NULL;
}

static int ext_has(const char *exts, const char *ext) {
    if (!exts || !ext) return 0;
    size_t extlen = strlen(ext);
    const char *end = exts + strlen(exts);
    while (exts < end) {
        if (*exts == ' ') { exts++; continue; }
        size_t n = strcspn(exts, " ");
        if (n == extlen && strncmp(ext, exts, n) == 0) return 1;
        exts += n;
    }
    return 0;
}

static int env_bool(const char *name) {
    const char *v = getenv(name);
    if (!v) return 0;
    return !(strcmp(v, "0") == 0 || strcmp(v, "false") == 0 || strcmp(v, "") == 0);
}

/* Per-display bookkeeping for GBM fallback + device fd (egl.c). */
struct disp_info {
    EGLDisplay display;
    void *gbm_device;
    int gbm_fd;
    EGLDeviceEXT device;
    int has_modifiers; /* -1 unknown */
};
static struct disp_info g_displays[8];
static int g_n_displays;

static struct disp_info *find_info(EGLDisplay d) {
    for (int i = 0; i < g_n_displays; i++)
        if (g_displays[i].display == d) return &g_displays[i];
    struct disp_info *info = &g_displays[g_n_displays++];
    memset(info, 0, sizeof(*info));
    info->display = d; info->gbm_fd = -1; info->has_modifiers = -1;
    return info;
}
static void forget_info(EGLDisplay d) {
    for (int i = 0; i < g_n_displays; i++) {
        if (g_displays[i].display == d) {
            g_displays[i] = g_displays[g_n_displays - 1];
            g_n_displays--;
            return;
        }
    }
}

static int compute_has_modifiers(EGLDisplay display) {
    struct disp_info *info = find_info(display);
    if (info->has_modifiers >= 0) return info->has_modifiers;
    int result = 0;
    const char *exts = p_eglQueryString(display, EGL_EXTENSIONS);
    if (exts && ext_has(exts, "EGL_EXT_image_dma_buf_import") &&
        ext_has(exts, "EGL_EXT_image_dma_buf_import_modifiers") && p_egl_query_dmabuf_formats && p_egl_query_dmabuf_modifiers) {
        EGLint num = 0;
        if (p_egl_query_dmabuf_formats(display, 0, NULL, &num) && num > 0) {
            EGLint *fmts = calloc(num, sizeof(EGLint));
            if (fmts && p_egl_query_dmabuf_formats(display, num, fmts, &num)) {
                for (int i = 0; i < num && !result; i++) {
                    EGLint mn = 0;
                    if (p_egl_query_dmabuf_modifiers(display, fmts[i], 0, NULL, NULL, &mn) && mn > 0) result = 1;
                }
            }
            free(fmts);
        }
    }
    info->has_modifiers = result;
    return result;
}

static int device_is_software(EGLDeviceEXT dev) {
    if (!dev || !p_egl_query_device_string) return 0;
    const char *exts = p_egl_query_device_string(dev, EGL_EXTENSIONS);
    if (exts && ext_has(exts, "EGL_MESA_device_software")) return 1;
#ifdef EGL_DEVICE_TYPE_EXT
    if (exts && ext_has(exts, "EGL_EXT_device_type") && p_egl_query_device_attrib) {
        EGLAttrib t = 0;
        if (p_egl_query_device_attrib(dev, EGL_DEVICE_TYPE_EXT, &t))
            return t == EGL_DEVICE_TYPE_CPU_EXT;
    }
#endif
    return 0;
}

/* Validate a display like egl_init_display (egl.c): -5 init/ext query,
 * -6 missing no-config/surfaceless, -8 software rejected. 0 ok. */
static int validate_display(EGLDisplay display, int allow_software, EGLDeviceEXT *dev_out) {
    EGLint major = 0, minor = 0;
    if (p_eglInitialize(display, &major, &minor) == EGL_FALSE) return -5;
    const char *exts = p_eglQueryString(display, EGL_EXTENSIONS);
    if (!exts) return -5;
    if (!ext_has(exts, "EGL_KHR_no_config_context") && !ext_has(exts, "EGL_MESA_configless_context")) return -6;
    if (!ext_has(exts, "EGL_KHR_surfaceless_context")) return -6;
    if (p_egl_query_display_attrib && p_egl_query_device_string) {
        EGLAttrib dev_attrib = 0;
        if (p_egl_query_display_attrib(display, EGL_DEVICE_EXT, &dev_attrib)) {
            EGLDeviceEXT dev = (EGLDeviceEXT)(uintptr_t)dev_attrib;
            if (dev_out) *dev_out = dev;
            find_info(display)->device = dev;
            if (device_is_software(dev) && !allow_software && !env_bool("WLR_RENDERER_ALLOW_SOFTWARE"))
                return -8;
        }
    }
    (void)major; (void)minor;
    return 0;
}

static EGLConfig choose_any_config(EGLDisplay display) {
    static const EGLint attribs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig cfg = NULL; EGLint n = 0;
    if (p_eglChooseConfig(display, attribs, &cfg, 1, &n) && n > 0) return cfg;
    return NULL;
}

static int create_context_for(EGLDisplay display, EGLContext *ctx_out) {
    const char *exts = p_eglQueryString(display, EGL_EXTENSIONS);
    EGLint attribs[16]; int n = 0;
    attribs[n++] = EGL_CONTEXT_CLIENT_VERSION; attribs[n++] = 2;
    if (exts && ext_has(exts, "EGL_IMG_context_priority")) {
        attribs[n++] = EGL_CONTEXT_PRIORITY_LEVEL_IMG; attribs[n++] = EGL_CONTEXT_PRIORITY_HIGH_IMG;
    }
    if (exts && ext_has(exts, "EGL_EXT_create_context_robustness")) {
        attribs[n++] = EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY_EXT;
        attribs[n++] = EGL_LOSE_CONTEXT_ON_RESET_EXT;
    }
    if (exts && ext_has(exts, "EGL_KHR_context_flush_control")) {
        attribs[n++] = EGL_CONTEXT_RELEASE_BEHAVIOR_KHR;
        attribs[n++] = EGL_CONTEXT_RELEASE_BEHAVIOR_NONE_KHR;
    }
    attribs[n++] = EGL_NONE;
    EGLConfig cfg = EGL_NO_CONFIG_KHR;
    if (!(exts && (ext_has(exts, "EGL_KHR_no_config_context") || ext_has(exts, "EGL_MESA_configless_context"))))
        cfg = choose_any_config(display);
    EGLContext ctx = p_eglCreateContext(display, cfg, EGL_NO_CONTEXT, attribs);
    if (ctx == EGL_NO_CONTEXT) {
        if (cfg != EGL_NO_CONFIG_KHR) {
            cfg = EGL_NO_CONFIG_KHR;
            ctx = p_eglCreateContext(display, cfg, EGL_NO_CONTEXT, attribs);
        }
    }
    if (ctx == EGL_NO_CONTEXT) return -7;
    *ctx_out = ctx;
    return 0;
}

static int try_platform(EGLenum platform, void *native, int allow_software,
                        uint64_t *disp_out, uint64_t *ctx_out, void *gbm_dev, int gbm_fd) {
    EGLint display_attribs[3] = {0};
    /* EGL_TRACK_REFERENCES_KHR only when client ext present; harmless to
     * always pass on Mesa but keep NULL attribs for widest compat. */
    EGLDisplay display = p_egl_get_platform_display(platform, native, display_attribs[0] ? display_attribs : NULL);
    (void)native;
    if (display == EGL_NO_DISPLAY) return -4;
    EGLDeviceEXT dev = NULL;
    int rc = validate_display(display, allow_software, &dev);
    if (rc != 0) { p_eglTerminate(display); return rc; }
    EGLContext ctx = NULL;
    rc = create_context_for(display, &ctx);
    if (rc != 0) { p_eglTerminate(display); return rc; }
    struct disp_info *info = find_info(display);
    info->gbm_device = gbm_dev; info->gbm_fd = gbm_fd; info->device = dev;
    *disp_out = (uint64_t)(uintptr_t)display;
    *ctx_out = (uint64_t)(uintptr_t)ctx;
    return 0;
}

static char *readlink_fd_name(int fd) {
    char path[64]; snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
    static char buf[256];
    ssize_t n = readlink(path, buf, sizeof(buf) - 1);
    if (n < 0) return NULL;
    buf[n] = 0;
    return buf;
}

/* GBM device creation via dlopened libgbm + libdrm render-name lookup. */
static void *gbm_create_dev(int drm_fd, int *fd_out) {
    void *gbm_lib = dlopen("libgbm.so.1", RTLD_NOW | RTLD_LOCAL);
    void *drm_lib = dlopen("libdrm.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!gbm_lib) return NULL;
    typedef void *(*gbm_create_fn)(int);
    typedef char *(*drm_name_fn)(int);
    gbm_create_fn p_gbm_create = (gbm_create_fn)dlsym(gbm_lib, "gbm_create_device");
    if (!p_gbm_create) return NULL;
    char *render_name = NULL;
    if (drm_lib) {
        drm_name_fn p = (drm_name_fn)dlsym(drm_lib, "drmGetRenderDeviceNameFromFd");
        if (p) render_name = p(drm_fd);
        if (!render_name) {
            p = (drm_name_fn)dlsym(drm_lib, "drmGetPrimaryDeviceNameFromFd");
            if (p) render_name = p(drm_fd);
        }
    }
    if (!render_name) {
        char *primary = readlink_fd_name(drm_fd);
        if (!primary) return NULL;
        /* /dev/dri/cardN -> /dev/dri/renderDN (guess, mirrors fallback) */
        static char guess[256];
        const char *card = strstr(primary, "card");
        if (!card) return NULL;
        int minor = atoi(card + 4);
        snprintf(guess, sizeof(guess), "/dev/dri/renderD%d", minor);
        render_name = guess;
    }
    int fd = open(render_name, O_RDWR | O_CLOEXEC);
    if (drm_lib && render_name[0]) { /* libdrm names are malloc'd; guess is static - leak-free enough */ }
    if (fd < 0) return NULL;
    void *dev = p_gbm_create(fd);
    if (!dev) { close(fd); return NULL; }
    *fd_out = fd;
    return dev;
}

/* wlr_egl_create_with_drm_fd: DEVICE -> GBM -> surfaceless -> default.
 * Returns 0 ok; negative stage codes documented in util/egl.blood. */
int wlood_egl_init(int drm_fd, int allow_software, uint64_t *disp_out, unsigned long disp_len, uint64_t *ctx_out, unsigned long ctx_len) {
    (void)disp_len; (void)ctx_len;
    *disp_out = 0; *ctx_out = 0;
    if (!load_egl()) return -1;
    const char *client_exts = p_eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
    if (!client_exts) return -2;
    if (!ext_has(client_exts, "EGL_EXT_platform_base")) return -2;
    if (p_eglBindAPI(EGL_OPENGL_ES_API) == EGL_FALSE) return -3;
    int allow_sw = allow_software || drm_fd < 0;

    /* 1. DEVICE platform */
    if (ext_has(client_exts, "EGL_EXT_platform_device") && p_egl_query_devices) {
        EGLint ndev = 0;
        if (p_egl_query_devices(0, NULL, &ndev) && ndev > 0) {
            EGLDeviceEXT *devs = calloc(ndev, sizeof(EGLDeviceEXT));
            if (devs && p_egl_query_devices(ndev, devs, &ndev)) {
                char *want = drm_fd >= 0 ? readlink_fd_name(drm_fd) : NULL;
                for (int i = 0; i < ndev; i++) {
                    int sw = device_is_software(devs[i]);
                    const char *name = NULL;
                    if (p_egl_query_device_string)
                        name = p_egl_query_device_string(devs[i], EGL_DRM_DEVICE_FILE_EXT);
                    int found;
                    if (want) found = name && strcmp(name, want) == 0;
                    else found = sw;
                    if (!found) continue;
                    if (sw && !allow_sw && !env_bool("WLR_RENDERER_ALLOW_SOFTWARE")) continue;
                    int rc = try_platform(EGL_PLATFORM_DEVICE_EXT, (void *)(uintptr_t)devs[i],
                                          allow_sw, disp_out, ctx_out, NULL, -1);
                    if (rc == 0) { free(devs); compute_has_modifiers((EGLDisplay)(uintptr_t)*disp_out); return 0; }
                    break;
                }
            }
            free(devs);
        }
    }

    /* 2. GBM platform */
    if (ext_has(client_exts, "EGL_KHR_platform_gbm") && drm_fd >= 0) {
        int gbm_fd = -1;
        void *gbm_dev = gbm_create_dev(drm_fd, &gbm_fd);
        if (gbm_dev) {
            int rc = try_platform(EGL_PLATFORM_GBM_KHR, gbm_dev, allow_sw,
                                  disp_out, ctx_out, gbm_dev, gbm_fd);
            if (rc == 0) { compute_has_modifiers((EGLDisplay)(uintptr_t)*disp_out); return 0; }
            /* leak gbm_dev on failure path cleanup */
            void *gbm_lib = dlopen("libgbm.so.1", RTLD_NOW | RTLD_LOCAL);
            if (gbm_lib) {
                typedef void (*gbm_destroy_fn)(void *);
                gbm_destroy_fn p = (gbm_destroy_fn)dlsym(gbm_lib, "gbm_device_destroy");
                if (p) p(gbm_dev);
            }
            close(gbm_fd);
        }
    }

    /* 3. Surfaceless platform (headless fallback; not in C chain but
     * required for software/headless compositors in this port). */
    {
        int rc = try_platform(EGL_PLATFORM_SURFACELESS_MESA, NULL, allow_sw,
                              disp_out, ctx_out, NULL, -1);
        if (rc == 0) { compute_has_modifiers((EGLDisplay)(uintptr_t)*disp_out); return 0; }
    }

    /* 4. Default display */
    {
        EGLDisplay display = p_eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display != EGL_NO_DISPLAY) {
            EGLDeviceEXT dev = NULL;
            int rc = validate_display(display, allow_sw, &dev);
            if (rc == 0) {
                EGLContext ctx = NULL;
                rc = create_context_for(display, &ctx);
                if (rc == 0) {
                    find_info(display)->device = dev;
                    *disp_out = (uint64_t)(uintptr_t)display;
                    *ctx_out = (uint64_t)(uintptr_t)ctx;
                    compute_has_modifiers(display);
                    return 0;
                }
            }
            p_eglTerminate(display);
        }
    }
    return -9;
}

/* wlr_egl_create_with_context validation (display already initialized by caller). */
int wlood_egl_init_with_context(uint64_t display_u, uint64_t context_u) {
    if (!load_egl()) return -1;
    EGLDisplay display = (EGLDisplay)(uintptr_t)display_u;
    EGLContext context = (EGLContext)(uintptr_t)context_u;
    EGLint client_type = 0, client_version = 0;
    if (!p_eglQueryContext(display, context, EGL_CONTEXT_CLIENT_TYPE, &client_type) ||
        client_type != EGL_OPENGL_ES_API) return -10;
    if (!p_eglQueryContext(display, context, EGL_CONTEXT_CLIENT_VERSION, &client_version) ||
        client_version < 2) return -10;
    EGLint major = 0, minor = 0;
    if (p_eglInitialize(display, &major, &minor) == EGL_FALSE) return -5;
    const char *exts = p_eglQueryString(display, EGL_EXTENSIONS);
    if (!exts) return -5;
    if (!ext_has(exts, "EGL_KHR_no_config_context") && !ext_has(exts, "EGL_MESA_configless_context")) return -6;
    if (!ext_has(exts, "EGL_KHR_surfaceless_context")) return -6;
    compute_has_modifiers(display);
    return 0;
}

void wlood_egl_destroy(uint64_t display_u, uint64_t context_u) {
    if (!display_u) return;
    EGLDisplay display = (EGLDisplay)(uintptr_t)display_u;
    p_eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (context_u) p_eglDestroyContext(display, (EGLContext)(uintptr_t)context_u);
    struct disp_info *info = NULL;
    for (int i = 0; i < g_n_displays; i++)
        if (g_displays[i].display == display) info = &g_displays[i];
    p_eglTerminate(display);
    p_eglReleaseThread();
    if (info && info->gbm_device) {
        void *gbm_lib = dlopen("libgbm.so.1", RTLD_NOW | RTLD_LOCAL);
        if (gbm_lib) {
            typedef void (*gbm_destroy_fn)(void *);
            gbm_destroy_fn p = (gbm_destroy_fn)dlsym(gbm_lib, "gbm_device_destroy");
            if (p) p(info->gbm_device);
        }
        if (info->gbm_fd >= 0) close(info->gbm_fd);
    }
    forget_info(display);
}

int wlood_egl_make_current(uint64_t display_u, uint64_t context_u) {
    return p_eglMakeCurrent((EGLDisplay)(uintptr_t)display_u, EGL_NO_SURFACE, EGL_NO_SURFACE,
                          (EGLContext)(uintptr_t)context_u) ? 0 : -1;
}
int wlood_egl_unset_current(uint64_t display_u) {
    return p_eglMakeCurrent((EGLDisplay)(uintptr_t)display_u, EGL_NO_SURFACE, EGL_NO_SURFACE,
                          EGL_NO_CONTEXT) ? 0 : -1;
}
void wlood_egl_get_current(uint64_t *disp, unsigned long disp_len, uint64_t *ctx, unsigned long ctx_len, uint64_t *draw, unsigned long draw_len, uint64_t *read_, unsigned long read_len) {
    (void)disp_len; (void)ctx_len; (void)draw_len; (void)read_len;
    *disp = (uint64_t)(uintptr_t)p_eglGetCurrentDisplay();
    *ctx = (uint64_t)(uintptr_t)p_eglGetCurrentContext();
    *draw = (uint64_t)(uintptr_t)p_eglGetCurrentSurface(EGL_DRAW);
    *read_ = (uint64_t)(uintptr_t)p_eglGetCurrentSurface(EGL_READ);
}
int wlood_egl_restore(uint64_t disp_u, uint64_t ctx_u, uint64_t draw_u, uint64_t read_u) {
    EGLDisplay display = (EGLDisplay)(uintptr_t)disp_u;
    if (display == EGL_NO_DISPLAY) display = p_eglGetCurrentDisplay();
    if (display == EGL_NO_DISPLAY) return 0;
    return p_eglMakeCurrent(display, (EGLSurface)(uintptr_t)draw_u,
                          (EGLSurface)(uintptr_t)read_u,
                          (EGLContext)(uintptr_t)ctx_u) ? 0 : -1;
}
int wlood_egl_ext_has(uint64_t display_u, const char *name) {
    if (!load_egl()) return 0;
    const char *exts = p_eglQueryString((EGLDisplay)(uintptr_t)display_u, EGL_EXTENSIONS);
    return ext_has(exts, name);
}
int wlood_egl_has_modifiers(uint64_t display_u) {
    return compute_has_modifiers((EGLDisplay)(uintptr_t)display_u);
}
unsigned int wlood_egl_get_error(void) { return (unsigned int)p_eglGetError(); }

/* dmabuf format/modifier queries: cap = capacity of out; returns count
 * (may exceed cap; caller re-queries) or -1. */
int wlood_egl_dmabuf_formats(uint64_t display_u, uint32_t *out, unsigned long out_len, int cap) {
    if ((unsigned long)cap > out_len) cap = (int)out_len;
    EGLDisplay display = (EGLDisplay)(uintptr_t)display_u;
    const char *exts = p_eglQueryString(display, EGL_EXTENSIONS);
    if (!exts || !ext_has(exts, "EGL_EXT_image_dma_buf_import")) return -1;
    if (!ext_has(exts, "EGL_EXT_image_dma_buf_import_modifiers") || !p_egl_query_dmabuf_formats) {
        /* C fallback guess: ARGB8888 + XRGB8888 */
        uint32_t fb[2] = { 0x34325241u, 0x34325258u };
        int n = cap < 2 ? cap : 2;
        for (int i = 0; i < n; i++) out[i] = fb[i];
        return 2;
    }
    EGLint num = 0;
    if (!p_egl_query_dmabuf_formats(display, 0, NULL, &num)) return -1;
    if (num <= 0) return 0;
    EGLint *fmts = calloc(num, sizeof(EGLint));
    if (!fmts) return -1;
    if (!p_egl_query_dmabuf_formats(display, num, fmts, &num)) { free(fmts); return -1; }
    int n = cap < num ? cap : (int)num;
    for (int i = 0; i < n; i++) out[i] = (uint32_t)fmts[i];
    free(fmts);
    return (int)num;
}
int wlood_egl_dmabuf_modifiers(uint64_t display_u, uint32_t format,
                               uint64_t *mods_out, unsigned long mods_len, uint32_t *ext_only_out, unsigned long ext_len, int cap) {
    unsigned long capl = mods_len < ext_len ? mods_len : ext_len;
    if ((unsigned long)cap > capl) cap = (int)capl;
    EGLDisplay display = (EGLDisplay)(uintptr_t)display_u;
    const char *exts = p_eglQueryString(display, EGL_EXTENSIONS);
    if (!exts || !ext_has(exts, "EGL_EXT_image_dma_buf_import")) return -1;
    if (!ext_has(exts, "EGL_EXT_image_dma_buf_import_modifiers") || !p_egl_query_dmabuf_modifiers) return 0;
    EGLint num = 0;
    if (!p_egl_query_dmabuf_modifiers(display, (EGLint)format, 0, NULL, NULL, &num)) return -1;
    if (num <= 0) return 0;
    uint64_t *mods = calloc(num, sizeof(uint64_t));
    EGLBoolean *ext = calloc(num, sizeof(EGLBoolean));
    if (!mods || !ext) { free(mods); free(ext); return -1; }
    if (!p_egl_query_dmabuf_modifiers(display, (EGLint)format, num, mods, ext, &num)) {
        free(mods); free(ext); return -1;
    }
    int n = cap < num ? cap : (int)num;
    for (int i = 0; i < n; i++) { mods_out[i] = mods[i]; ext_only_out[i] = ext[i] ? 1 : 0; }
    free(mods); free(ext);
    return (int)num;
}

/* wlr_egl_create_image_from_dmabuf. planes arrays: fds(i32), offsets(u64),
 * strides(u64), each len n_planes (<=4). has_modifiers_flag: -1 auto. */
uint64_t wlood_egl_create_image_from_dmabuf(uint64_t display_u,
        int width, int height, uint32_t format, uint64_t modifier, int has_modifiers_flag,
        const int32_t *fds, unsigned long fds_len, const uint64_t *offsets, unsigned long offsets_len, const uint64_t *strides, unsigned long strides_len, int n_planes) {
    (void)fds_len; (void)offsets_len; (void)strides_len;
    EGLDisplay display = (EGLDisplay)(uintptr_t)display_u;
    const char *exts = p_eglQueryString(display, EGL_EXTENSIONS);
    if (!exts || !ext_has(exts, "EGL_KHR_image_base") || !ext_has(exts, "EGL_EXT_image_dma_buf_import"))
        return 0;
    if (!p_egl_create_image) return 0;
    int has_mods = has_modifiers_flag < 0 ? compute_has_modifiers(display) : has_modifiers_flag;
    const uint64_t MOD_INVALID = 0x00ffffffffffffffULL;
    if (modifier != MOD_INVALID && modifier != 0 && !has_mods) return 0;
    static const EGLint attr_names[4][5] = {
        { EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGL_DMA_BUF_PLANE0_PITCH_EXT,
          EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT },
        { EGL_DMA_BUF_PLANE1_FD_EXT, EGL_DMA_BUF_PLANE1_OFFSET_EXT, EGL_DMA_BUF_PLANE1_PITCH_EXT,
          EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT },
        { EGL_DMA_BUF_PLANE2_FD_EXT, EGL_DMA_BUF_PLANE2_OFFSET_EXT, EGL_DMA_BUF_PLANE2_PITCH_EXT,
          EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT },
        { EGL_DMA_BUF_PLANE3_FD_EXT, EGL_DMA_BUF_PLANE3_OFFSET_EXT, EGL_DMA_BUF_PLANE3_PITCH_EXT,
          EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_HI_EXT },
    };
    EGLint attribs[64]; int n = 0;
    attribs[n++] = EGL_WIDTH; attribs[n++] = width;
    attribs[n++] = EGL_HEIGHT; attribs[n++] = height;
    attribs[n++] = EGL_LINUX_DRM_FOURCC_EXT; attribs[n++] = (EGLint)format;
    if (n_planes > 4) n_planes = 4;
    for (int i = 0; i < n_planes; i++) {
        attribs[n++] = attr_names[i][0]; attribs[n++] = fds[i];
        attribs[n++] = attr_names[i][1]; attribs[n++] = (EGLint)offsets[i];
        attribs[n++] = attr_names[i][2]; attribs[n++] = (EGLint)strides[i];
        if (has_mods && modifier != MOD_INVALID) {
            attribs[n++] = attr_names[i][3]; attribs[n++] = (EGLint)(modifier & 0xffffffffULL);
            attribs[n++] = attr_names[i][4]; attribs[n++] = (EGLint)(modifier >> 32);
        }
    }
    attribs[n++] = EGL_IMAGE_PRESERVED_KHR; attribs[n++] = EGL_TRUE;
    attribs[n++] = EGL_NONE;
    void *image = p_egl_create_image(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attribs);
    return (uint64_t)(uintptr_t)image;
}
int wlood_egl_destroy_image(uint64_t display_u, uint64_t image_u) {
    if (!image_u) return 0;
    if (!p_egl_destroy_image) return -1;
    return p_egl_destroy_image((EGLDisplay)(uintptr_t)display_u, (void *)(uintptr_t)image_u) ? 0 : -1;
}
int wlood_egl_dup_drm_fd(uint64_t display_u) {
    EGLDisplay display = (EGLDisplay)(uintptr_t)display_u;
    struct disp_info *info = NULL;
    for (int i = 0; i < g_n_displays; i++)
        if (g_displays[i].display == display) info = &g_displays[i];
    if (info && info->device && p_egl_query_device_string) {
        const char *name = NULL;
#ifdef EGL_DRM_RENDER_NODE_FILE_EXT
        name = p_egl_query_device_string(info->device, EGL_DRM_RENDER_NODE_FILE_EXT);
#endif
        if (name) {
            int fd = open(name, O_RDWR | O_NONBLOCK | O_CLOEXEC);
            if (fd >= 0) return fd;
        }
    }
    if (info && info->gbm_fd >= 0) {
        int fd = fcntl(info->gbm_fd, F_DUPFD_CLOEXEC, 0);
        return fd;
    }
    return -1;
}
uint64_t wlood_egl_create_sync(uint64_t display_u, int fence_fd) {
    if (!p_egl_create_sync) return 0;
    EGLint attribs[3] = { EGL_NONE, 0, EGL_NONE };
    int dup_fd = -1;
    if (fence_fd >= 0) {
        dup_fd = fcntl(fence_fd, F_DUPFD_CLOEXEC, 0);
        if (dup_fd < 0) return 0;
        attribs[0] = EGL_SYNC_NATIVE_FENCE_FD_ANDROID;
        attribs[1] = dup_fd;
        attribs[2] = EGL_NONE;
    }
    void *sync = p_egl_create_sync((EGLDisplay)(uintptr_t)display_u, EGL_SYNC_NATIVE_FENCE_ANDROID, attribs);
    if (!sync && dup_fd >= 0) close(dup_fd);
    return (uint64_t)(uintptr_t)sync;
}
void wlood_egl_destroy_sync(uint64_t display_u, uint64_t sync_u) {
    if (sync_u && p_egl_destroy_sync)
        p_egl_destroy_sync((EGLDisplay)(uintptr_t)display_u, (void *)(uintptr_t)sync_u);
}
int wlood_egl_dup_fence_fd(uint64_t display_u, uint64_t sync_u) {
    if (!p_egl_dup_fence || !sync_u) return -1;
    return p_egl_dup_fence((EGLDisplay)(uintptr_t)display_u, (void *)(uintptr_t)sync_u);
}
int wlood_egl_wait_sync(uint64_t display_u, uint64_t sync_u) {
    if (!p_egl_wait_sync || !sync_u) return -1;
    return p_egl_wait_sync((EGLDisplay)(uintptr_t)display_u, (void *)(uintptr_t)sync_u, 0) ? 0 : -1;
}

/* ---- GLES2 ---- */
#define LOADFN(name) static typeof(&name) p_##name; if (!p_##name) p_##name = (typeof(&name))GLFN(name)
#define CALL0(name, ...) do { LOADFN(name); if (p_##name) p_##name(__VA_ARGS__); } while (0)

int wlood_gles_get_string(unsigned int pname, unsigned char *out, unsigned long out_len, int cap) {
    if ((unsigned long)cap > out_len) cap = (int)out_len;
    const unsigned char *s = p_glGetString(pname);
    if (!s) return -1;
    int len = (int)strlen((const char *)s);
    int n = len < cap ? len : cap;
    if (n > 0) memcpy(out, s, n);
    return len;
}
int wlood_gles_ext_has(const char *name) {
    const char *exts = (const char *)p_glGetString(GL_EXTENSIONS);
    return ext_has(exts, name);
}
unsigned int wlood_gles_link_program(const char *vert_src, const char *frag_src) {
    LOADFN(glCreateShader); LOADFN(glShaderSource); LOADFN(glCompileShader);
    LOADFN(glGetShaderiv); LOADFN(glDeleteShader); LOADFN(glCreateProgram);
    LOADFN(glAttachShader); LOADFN(glDetachShader); LOADFN(glLinkProgram); LOADFN(glGetProgramiv);
    const char *srcs[2];
    GLuint vert = p_glCreateShader(GL_VERTEX_SHADER);
    srcs[0] = vert_src; p_glShaderSource(vert, 1, srcs, NULL); p_glCompileShader(vert);
    GLint ok = 0; p_glGetShaderiv(vert, GL_COMPILE_STATUS, &ok);
    if (!ok) { p_glDeleteShader(vert); return 0; }
    GLuint frag = p_glCreateShader(GL_FRAGMENT_SHADER);
    srcs[0] = frag_src; p_glShaderSource(frag, 1, srcs, NULL); p_glCompileShader(frag);
    p_glGetShaderiv(frag, GL_COMPILE_STATUS, &ok);
    if (!ok) { p_glDeleteShader(vert); p_glDeleteShader(frag); return 0; }
    GLuint prog = p_glCreateProgram();
    p_glAttachShader(prog, vert); p_glAttachShader(prog, frag);
    p_glLinkProgram(prog);
    p_glDetachShader(prog, vert); p_glDetachShader(prog, frag);
    p_glDeleteShader(vert); p_glDeleteShader(frag);
    p_glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOADFN(glDeleteProgram); p_glDeleteProgram(prog); return 0;
    }
    return prog;
}
void wlood_gles_delete_program(unsigned int prog) { CALL0(glDeleteProgram, prog); }
int wlood_gles_get_uniform_location(unsigned int prog, const char *name) {
    LOADFN(glGetUniformLocation); return p_glGetUniformLocation ? p_glGetUniformLocation(prog, name) : -1;
}
int wlood_gles_get_attrib_location(unsigned int prog, const char *name) {
    LOADFN(glGetAttribLocation); return p_glGetAttribLocation ? p_glGetAttribLocation(prog, name) : -1;
}
void wlood_gles_use_program(unsigned int prog) { CALL0(glUseProgram, prog); }
void wlood_gles_uniform1i(int loc, int val) { CALL0(glUniform1i, loc, val); }
void wlood_gles_uniform1f(int loc, double val) { CALL0(glUniform1f, loc, (GLfloat)val); }
void wlood_gles_uniform4f(int loc, double r, double g, double b, double a) {
    CALL0(glUniform4f, loc, (GLfloat)r, (GLfloat)g, (GLfloat)b, (GLfloat)a);
}
void wlood_gles_uniform_matrix3fv(int loc, const float *data, unsigned long data_len) {
    (void)data_len;
    CALL0(glUniformMatrix3fv, loc, 1, GL_FALSE, data);
}
void wlood_gles_enable(unsigned int cap) { CALL0(glEnable, cap); }
void wlood_gles_disable(unsigned int cap) { CALL0(glDisable, cap); }
void wlood_gles_blend_func(unsigned int src, unsigned int dst) { CALL0(glBlendFunc, src, dst); }
void wlood_gles_viewport(int x, int y, int w, int h) { CALL0(glViewport, x, y, w, h); }
void wlood_gles_clear_color(double r, double g, double b, double a) {
    CALL0(glClearColor, (GLfloat)r, (GLfloat)g, (GLfloat)b, (GLfloat)a);
}
void wlood_gles_clear(unsigned int mask) { CALL0(glClear, mask); }
void wlood_gles_active_texture(unsigned int unit) { CALL0(glActiveTexture, unit); }
void wlood_gles_bind_texture(unsigned int target, unsigned int tex) { CALL0(glBindTexture, target, tex); }
void wlood_gles_tex_parameteri(unsigned int target, unsigned int pname, int param) {
    CALL0(glTexParameteri, target, pname, param);
}
void wlood_gles_pixel_storei(unsigned int pname, int param) { CALL0(glPixelStorei, pname, param); }
unsigned int wlood_gles_gen_texture(void) {
    LOADFN(glGenTextures); GLuint t = 0; if (p_glGenTextures) p_glGenTextures(1, &t); return t;
}
void wlood_gles_delete_texture(unsigned int tex) { CALL0(glDeleteTextures, 1, &tex); }
void wlood_gles_tex_image2d(unsigned int target, int level, int internalformat,
                            int w, int h, int border, unsigned int format,
                            unsigned int type, const unsigned char *data, unsigned long data_slice_len, int data_len) {
    (void)data_slice_len;
    CALL0(glTexImage2D, target, level, internalformat, w, h, border, format, type,
          data_len > 0 ? (const void *)data : NULL);
}
void wlood_gles_tex_sub_image2d(unsigned int target, int level, int x, int y,
                                int w, int h, unsigned int format, unsigned int type,
                                const unsigned char *data, unsigned long data_slice_len, int data_len) {
    (void)data_slice_len;
    CALL0(glTexSubImage2D, target, level, x, y, w, h, format, type,
          data_len > 0 ? (const void *)data : NULL);
}
void wlood_gles_vertex_attrib_pointer(int attrib, const float *verts, unsigned long verts_len) {
    (void)verts_len;
    LOADFN(glVertexAttribPointer);
    if (p_glVertexAttribPointer) p_glVertexAttribPointer(attrib, 2, GL_FLOAT, GL_FALSE, 0, verts);
}
void wlood_gles_enable_attrib(int attrib) { CALL0(glEnableVertexAttribArray, attrib); }
void wlood_gles_disable_attrib(int attrib) { CALL0(glDisableVertexAttribArray, attrib); }
void wlood_gles_draw_arrays(unsigned int mode, int first, int count) { CALL0(glDrawArrays, mode, first, count); }
void wlood_gles_flush(void) { CALL0(glFlush); }
void wlood_gles_finish(void) { CALL0(glFinish); }
unsigned int wlood_gles_get_error(void) { LOADFN(glGetError); return p_glGetError ? p_glGetError() : 0; }
int wlood_gles_read_pixels(int x, int y, int w, int h, unsigned int format,
                           unsigned int type, unsigned char *out, unsigned long out_len) {
    (void)out_len;
    LOADFN(glReadPixels); LOADFN(glGetError);
    if (!p_glReadPixels) return -1;
    p_glReadPixels(x, y, w, h, format, type, out);
    if (p_glGetError && p_glGetError() != GL_NO_ERROR) return -1;
    return 0;
}
int wlood_gles_get_integerv(unsigned int pname, int32_t *out, unsigned long out_len) {
    (void)out_len;
    LOADFN(glGetIntegerv);
    if (!p_glGetIntegerv) return -1;
    GLint v = 0; p_glGetIntegerv(pname, &v); *out = v; return 0;
}
unsigned int wlood_gles_gen_framebuffer(void) {
    LOADFN(glGenFramebuffers); GLuint t = 0; if (p_glGenFramebuffers) p_glGenFramebuffers(1, &t); return t;
}
void wlood_gles_bind_framebuffer(unsigned int target, unsigned int fbo) { CALL0(glBindFramebuffer, target, fbo); }
void wlood_gles_delete_framebuffer(unsigned int fbo) { CALL0(glDeleteFramebuffers, 1, &fbo); }
void wlood_gles_framebuffer_texture2d(unsigned int target, unsigned int attachment,
                                      unsigned int tex_target, unsigned int tex, int level) {
    CALL0(glFramebufferTexture2D, target, attachment, tex_target, tex, level);
}
unsigned int wlood_gles_check_framebuffer_status(unsigned int target) {
    LOADFN(glCheckFramebufferStatus);
    return p_glCheckFramebufferStatus ? p_glCheckFramebufferStatus(target) : 0;
}
unsigned int wlood_gles_gen_renderbuffer(void) {
    LOADFN(glGenRenderbuffers); GLuint t = 0; if (p_glGenRenderbuffers) p_glGenRenderbuffers(1, &t); return t;
}
void wlood_gles_bind_renderbuffer(unsigned int target, unsigned int rbo) { CALL0(glBindRenderbuffer, target, rbo); }
void wlood_gles_delete_renderbuffer(unsigned int rbo) { CALL0(glDeleteRenderbuffers, 1, &rbo); }
void wlood_gles_framebuffer_renderbuffer(unsigned int target, unsigned int attachment,
                                         unsigned int rb_target, unsigned int rbo) {
    CALL0(glFramebufferRenderbuffer, target, attachment, rb_target, rbo);
}
int wlood_gles_image_target_texture(unsigned int target, uint64_t image_u) {
    if (!p_gl_image_target_texture) { gl_last_image_target_err = "no glEGLImageTargetTexture2DOES"; return -1; }
    p_gl_image_target_texture(target, (void *)(uintptr_t)image_u);
    LOADFN(glGetError);
    return (p_glGetError && p_glGetError() != GL_NO_ERROR) ? -1 : 0;
}
int wlood_gles_image_target_renderbuffer(unsigned int target, uint64_t image_u) {
    if (!p_gl_image_target_renderbuffer) return -1;
    p_gl_image_target_renderbuffer(target, (void *)(uintptr_t)image_u);
    LOADFN(glGetError);
    return (p_glGetError && p_glGetError() != GL_NO_ERROR) ? -1 : 0;
}
unsigned int wlood_gles_gen_query(void) {
    GLuint q = 0; if (p_gl_gen_queries) p_gl_gen_queries(1, &q); return q;
}
void wlood_gles_delete_query(unsigned int q) { if (p_gl_delete_queries) p_gl_delete_queries(1, &q); }
void wlood_gles_query_counter(unsigned int q, unsigned int target) {
    if (p_gl_query_counter) p_gl_query_counter(q, target);
}
int wlood_gles_get_query_objectiv(unsigned int q, unsigned int pname, int32_t *out, unsigned long out_len) {
    (void)out_len;
    if (!p_gl_get_query_objectiv) return -1;
    GLint v = 0; p_gl_get_query_objectiv(q, pname, &v); *out = v; return 0;
}
uint64_t wlood_gles_get_query_objectui64v(unsigned int q, unsigned int pname) {
    if (!p_gl_get_query_objectui64v) return 0;
    GLuint64 v = 0; p_gl_get_query_objectui64v(q, pname, &v); return (uint64_t)v;
}
int64_t wlood_gles_get_integer64v(unsigned int pname) {
    if (!p_gl_get_integer64v) return 0;
    GLint64 v = 0; p_gl_get_integer64v(pname, &v); return (int64_t)v;
}
unsigned int wlood_gles_graphics_reset_status(void) {
    return p_gl_reset_status ? (unsigned int)p_gl_reset_status() : 0;
}
void wlood_gles_debug_group_push(const char *msg) {
    if (p_gl_push_group) p_gl_push_group(GL_DEBUG_SOURCE_APPLICATION_KHR, 1, -1, msg);
}
void wlood_gles_debug_group_pop(void) {
    if (p_gl_pop_group) p_gl_pop_group();
}
