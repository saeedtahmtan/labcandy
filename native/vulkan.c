/* Vulkan shim for Blood: dlopen libvulkan.so.1, resolves entry points
 * via vkGetInstanceProcAddr / vkGetDeviceProcAddr. ABI: each Blood slice
 * expands to (ptr,len); handles cross FFI as u64. Port of wlroots
 * render/vulkan/{vulkan,renderer,pass,texture,pixel_format,util}.c
 * Vulkan-object plumbing; Blood owns the wlroots-level logic (device
 * selection bookkeeping, format-set population, descriptor pool growth,
 * stage ring buffer, command-buffer pool, render passes). */
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
/* minimal libdrm drmDevice mirror (xf86drm.h needs -I libdrm; avoid) */
typedef struct vk_drm_device {
    char **nodes;
    int available_nodes;
    int bustype;
    void *businfo;
    void *deviceinfo;
} vk_drm_device;
#define VK_DRM_NODE_PRIMARY 0
#define VK_DRM_NODE_RENDER 2
#define VK_DRM_BUS_PLATFORM 2

static void *g_lib;
static PFN_vkGetInstanceProcAddr p_gipa;
static PFN_vkGetDeviceProcAddr p_gdpa_sentinel;

static int load_lib(void) {
    if (g_lib) return 1;
    g_lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!g_lib) g_lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!g_lib) return 0;
    p_gipa = (PFN_vkGetInstanceProcAddr)dlsym(g_lib, "vkGetInstanceProcAddr");
    return p_gipa != NULL;
}
#define CORE(name) ((typeof(&name))dlsym(g_lib, #name))

static int ext_has_str(const char *exts, const char *ext) {
    if (!exts || !ext) return 0;
    size_t el = strlen(ext);
    while (*exts) {
        if (*exts == ' ') { exts++; continue; }
        size_t n = strcspn(exts, " ");
        if (n == el && strncmp(ext, exts, n) == 0) return 1;
        exts += n;
    }
    return 0;
}
static int ext_in_list(const VkExtensionProperties *a, uint32_t n, const char *name) {
    for (uint32_t i = 0; i < n; i++) if (strcmp(a[i].extensionName, name) == 0) return 1;
    return 0;
}

struct devinfo {
    VkInstance inst;
    VkPhysicalDevice phdev;
    VkDevice dev;
    VkQueue queue;
    uint32_t qfam;
    int drm_fd;
    PFN_vkGetMemoryFdPropertiesKHR getMemFdProps;
    PFN_vkGetImageMemoryRequirements2KHR getImgMemReq2;
    PFN_vkBindImageMemory2KHR bindImgMem2;
    PFN_vkWaitSemaphoresKHR waitSems;
    PFN_vkGetSemaphoreCounterValueKHR semCounter;
    PFN_vkGetSemaphoreFdKHR getSemFd;
    PFN_vkImportSemaphoreFdKHR importSemFd;
    PFN_vkQueueSubmit2KHR queueSubmit2;
    PFN_vkCreateSamplerYcbcrConversionKHR createYcbcr;
    PFN_vkDestroySamplerYcbcrConversionKHR destroyYcbcr;
    VkPhysicalDeviceMemoryProperties memProps;
    int memPropsInit;
};
#define DEV(d) ((struct devinfo *)(uintptr_t)(d))
#define HANDLE(h) ((void *)(uintptr_t)(h))

static VkPhysicalDeviceMemoryProperties *mem_props(struct devinfo *d) {
    if (!d->memPropsInit) {
        typeof(&vkGetPhysicalDeviceMemoryProperties) f = CORE(vkGetPhysicalDeviceMemoryProperties);
        if (f) f(d->phdev, &d->memProps);
        d->memPropsInit = 1;
    }
    return &d->memProps;
}
static void *dev_proc(struct devinfo *d, const char *name) {
    if (!p_gdpa_sentinel) {
        typedef void *(*gdpa_fn)(VkDevice, const char *);
        p_gdpa_sentinel = (PFN_vkGetDeviceProcAddr)dlsym(g_lib, "vkGetDeviceProcAddr");
        (void)p_gdpa_sentinel;
    }
    typedef void *(*gdpa_fn)(VkDevice, const char *);
    gdpa_fn f = (gdpa_fn)dlsym(g_lib, "vkGetDeviceProcAddr");
    return f ? f(d->dev, name) : NULL;
}

/* ---------- instance / physical device ---------- */
int wlood_vk_instance_create(int debug, uint64_t *out, unsigned long out_len) {
    if (!load_lib() || !out || out_len < 1) return -1;
    *out = 0;
    typeof(&vkEnumerateInstanceExtensionProperties) enumExt = CORE(vkEnumerateInstanceExtensionProperties);
    typeof(&vkCreateInstance) createInst = CORE(vkCreateInstance);
    if (!enumExt || !createInst) return -1;
    uint32_t n = 0;
    VkResult res = enumExt(NULL, &n, NULL);
    if (res != VK_SUCCESS || n == 0) return (int)res ? (int)res : -3;
    VkExtensionProperties *props = calloc(n, sizeof(*props));
    if (!props) return -2;
    res = enumExt(NULL, &n, props);
    if (res != VK_SUCCESS) { free(props); return (int)res; }
    const char *exts[8]; size_t n_ext = 0;
    exts[n_ext++] = VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME;
    exts[n_ext++] = VK_KHR_EXTERNAL_SEMAPHORE_CAPABILITIES_EXTENSION_NAME;
    exts[n_ext++] = VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME;
    for (size_t i = 0; i < n_ext; i++) if (!ext_in_list(props, n, exts[i])) { free(props); return -4; }
    int debug_found = debug && ext_in_list(props, n, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    if (debug_found) exts[n_ext++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    free(props);
    VkApplicationInfo app = {0};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pEngineName = "wlroots";
    app.apiVersion = VK_API_VERSION_1_0;
    VkDebugUtilsMessengerCreateInfoEXT dbg = {0};
    dbg.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    dbg.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dbg.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dbg.pfnUserCallback = NULL; /* no messenger created: debug logging dropped (adaptation) */
    VkInstanceCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = (uint32_t)n_ext;
    info.ppEnabledExtensionNames = exts;
    (void)debug_found; (void)dbg; /* messenger not created in shim (adaptation) */
    VkInstance inst = VK_NULL_HANDLE;
    res = createInst(&info, NULL, &inst);
    if (res != VK_SUCCESS) return (int)res;
    /* create messenger if callback-less path not taken is skipped; messenger dropped */
    *out = (uint64_t)(uintptr_t)inst;
    return 0;
}
void wlood_vk_instance_destroy(uint64_t inst_u) {
    if (!inst_u || !load_lib()) return;
    typeof(&vkDestroyInstance) f = CORE(vkDestroyInstance);
    if (f) f(HANDLE(inst_u), NULL);
}
int wlood_vk_enumerate_phdevs(uint64_t inst_u, uint64_t *out, unsigned long out_len, int cap) {
    if (!load_lib()) return -1;
    typeof(&vkEnumeratePhysicalDevices) f = CORE(vkEnumeratePhysicalDevices);
    if (!f) return -1;
    uint32_t n = 0;
    if (f(HANDLE(inst_u), &n, NULL) != VK_SUCCESS) return -1;
    if (!out || n == 0) return (int)n;
    VkPhysicalDevice *tmp = calloc(n, sizeof(*tmp));
    if (!tmp) return -1;
    if (f(HANDLE(inst_u), &n, tmp) != VK_SUCCESS) { free(tmp); return -1; }
    int m = cap < (int)n ? cap : (int)n;
    if ((unsigned long)m > out_len) m = (int)out_len;
    for (int i = 0; i < m; i++) out[i] = (uint64_t)(uintptr_t)tmp[i];
    free(tmp);
    return (int)n;
}
int wlood_vk_phdev_props(uint64_t phdev_u, uint64_t *out, unsigned long out_len, unsigned char *name, unsigned long name_len) {
    if (!load_lib() || !out || out_len < 6) return -1;
    typeof(&vkGetPhysicalDeviceProperties) f = CORE(vkGetPhysicalDeviceProperties);
    if (!f) return -1;
    VkPhysicalDeviceProperties p; memset(&p, 0, sizeof(p));
    f(HANDLE(phdev_u), &p);
    out[0] = p.deviceType; out[1] = p.apiVersion; out[2] = p.driverVersion;
    float tp = p.limits.timestampPeriod; uint32_t bits; memcpy(&bits, &tp, 4);
    out[3] = bits; out[4] = p.vendorID; out[5] = p.deviceID;
    if (name && name_len) {
        size_t l = strlen(p.deviceName);
        if (l >= name_len) l = name_len - 1;
        memcpy(name, p.deviceName, l); name[l] = 0;
    }
    return 0;
}
int wlood_vk_phdev_drm_props(uint64_t inst_u, uint64_t phdev_u, uint64_t *out, unsigned long out_len) {
    if (!load_lib() || !out || out_len < 6) return 0;
    void *fn = p_gipa(HANDLE(inst_u), "vkGetPhysicalDeviceProperties2KHR");
    if (!fn) fn = dlsym(g_lib, "vkGetPhysicalDeviceProperties2KHR");
    if (!fn) return 0;
    /* check VK_EXT_physical_device_drm presence */
    typeof(&vkEnumerateDeviceExtensionProperties) enumDev = CORE(vkEnumerateDeviceExtensionProperties);
    if (!enumDev) return 0;
    uint32_t n = 0;
    if (enumDev(HANDLE(phdev_u), NULL, &n, NULL) != VK_SUCCESS || n == 0) return 0;
    VkExtensionProperties *props = calloc(n, sizeof(*props));
    if (!props) return 0;
    int has = enumDev(HANDLE(phdev_u), NULL, &n, props) == VK_SUCCESS && ext_in_list(props, n, VK_EXT_PHYSICAL_DEVICE_DRM_EXTENSION_NAME);
    free(props);
    if (!has) return 0;
    VkPhysicalDeviceDrmPropertiesEXT drm = {0};
    drm.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT;
    VkPhysicalDeviceProperties2 p2 = {0};
    p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    p2.pNext = &drm;
    ((PFN_vkGetPhysicalDeviceProperties2KHR)fn)(HANDLE(phdev_u), &p2);
    out[0] = drm.hasRender; out[1] = drm.hasPrimary;
    out[2] = drm.primaryMajor; out[3] = drm.primaryMinor;
    out[4] = drm.renderMajor; out[5] = drm.renderMinor;
    return 1;
}
int wlood_vk_device_ext_has(uint64_t phdev_u, const char *name) {
    if (!load_lib()) return 0;
    typeof(&vkEnumerateDeviceExtensionProperties) f = CORE(vkEnumerateDeviceExtensionProperties);
    if (!f) return 0;
    uint32_t n = 0;
    if (f(HANDLE(phdev_u), NULL, &n, NULL) != VK_SUCCESS) return 0;
    VkExtensionProperties *props = calloc(n ? n : 1, sizeof(*props));
    if (!props) return 0;
    int r = f(HANDLE(phdev_u), NULL, &n, props) == VK_SUCCESS && ext_in_list(props, n, name);
    free(props);
    return r;
}

static void *drm_lib_handle(void) {
    void *l = dlopen("libdrm.so.2", RTLD_NOW | RTLD_LOCAL);
    return l ? l : dlopen("libdrm.so", RTLD_NOW | RTLD_LOCAL);
}
uint64_t wlood_vk_find_drm_phdev(uint64_t inst_u, int drm_fd) {
    if (!load_lib()) return 0;
    typeof(&vkEnumeratePhysicalDevices) enumPh = CORE(vkEnumeratePhysicalDevices);
    typeof(&vkGetPhysicalDeviceProperties) getProps = CORE(vkGetPhysicalDeviceProperties);
    if (!enumPh || !getProps) return 0;
    uint32_t n = 0;
    if (enumPh(HANDLE(inst_u), &n, NULL) != VK_SUCCESS || n == 0) return 0;
    VkPhysicalDevice *phdevs = calloc(n, sizeof(*phdevs));
    if (!phdevs) return 0;
    if (enumPh(HANDLE(inst_u), &n, phdevs) != VK_SUCCESS) { free(phdevs); return 0; }
    struct { VkPhysicalDeviceType type; int has_drm, has_render; dev_t prim, rend; } *infos = calloc(n, sizeof(*infos));
    if (!infos) { free(phdevs); return 0; }
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p; getProps(phdevs[i], &p);
        infos[i].type = p.deviceType;
        uint64_t out[6] = {0};
        if (wlood_vk_phdev_drm_props(inst_u, (uint64_t)(uintptr_t)phdevs[i], out, 6)) {
            infos[i].has_drm = 1; infos[i].has_render = (int)out[0];
            infos[i].prim = makedev(out[2], out[3]);
            infos[i].rend = makedev(out[4], out[5]);
        }
    }
    uint64_t found = 0;
    if (drm_fd >= 0) {
        struct stat st;
        if (fstat(drm_fd, &st) != 0) { free(phdevs); free(infos); return 0; }
        for (uint32_t i = 0; i < n; i++) {
            if (!infos[i].has_drm) continue;
            if (infos[i].prim == st.st_rdev || infos[i].rend == st.st_rdev) { found = (uint64_t)(uintptr_t)phdevs[i]; break; }
        }
    } else {
        for (uint32_t i = 0; i < n; i++) if (infos[i].type == VK_PHYSICAL_DEVICE_TYPE_CPU) { found = (uint64_t)(uintptr_t)phdevs[i]; break; }
    }
    if (!found && drm_fd >= 0) {
        void *lib = drm_lib_handle();
        if (lib) {
            typedef int (*getdev2_fn)(int, uint32_t, vk_drm_device **);
            typedef void (*freedev_fn)(vk_drm_device **);
            getdev2_fn get2 = (getdev2_fn)dlsym(lib, "drmGetDevice2");
            freedev_fn freed = (freedev_fn)dlsym(lib, "drmFreeDevice");
            typedef int (*iskms_fn)(int);
            iskms_fn iskms = (iskms_fn)dlsym(lib, "drmIsKMS");
            vk_drm_device *dd = NULL;
            int lone = 0;
            if (get2 && get2(drm_fd, 0, &dd) == 0 && dd) {
                lone = dd->bustype == VK_DRM_BUS_PLATFORM && !(dd->available_nodes & (1 << VK_DRM_NODE_RENDER)) && (!iskms || iskms(drm_fd));
                if (freed) freed(&dd);
            }
            if (lone) {
                typedef int (*getfromdevid_fn)(dev_t, uint32_t, vk_drm_device **);
                getfromdevid_fn getid = (getfromdevid_fn)dlsym(lib, "drmGetDeviceFromDevId");
                for (uint32_t i = 0; i < n && getid; i++) {
                    if (!infos[i].has_render) continue;
                    vk_drm_device *d2 = NULL;
                    if (getid(infos[i].rend, 0, &d2) != 0) { free(phdevs); free(infos); return 0; }
                    int plat = d2 && d2->bustype == VK_DRM_BUS_PLATFORM;
                    if (freed && d2) freed(&d2);
                    if (plat) { found = (uint64_t)(uintptr_t)phdevs[i]; break; }
                }
            }
        }
    }
    free(phdevs); free(infos);
    return found;
}
int wlood_vk_open_phdev_drm_fd(uint64_t inst_u, uint64_t phdev_u) {
    uint64_t out[6] = {0};
    if (!wlood_vk_phdev_drm_props(inst_u, phdev_u, out, 6)) return -1;
    dev_t devid;
    if (out[0]) devid = makedev(out[4], out[5]);
    else if (out[1]) devid = makedev(out[2], out[3]);
    else return -1;
    void *lib = drm_lib_handle();
    if (!lib) return -1;
    typedef int (*getid_fn)(dev_t, uint32_t, vk_drm_device **);
    typedef void (*free_fn)(vk_drm_device **);
    getid_fn getid = (getid_fn)dlsym(lib, "drmGetDeviceFromDevId");
    free_fn freed = (free_fn)dlsym(lib, "drmFreeDevice");
    if (!getid) return -1;
    vk_drm_device *d = NULL;
    if (getid(devid, 0, &d) != 0 || !d) return -1;
    const char *name = NULL;
    if (d->available_nodes & (1 << VK_DRM_NODE_RENDER)) name = d->nodes[VK_DRM_NODE_RENDER];
    else if (d->available_nodes & (1 << VK_DRM_NODE_PRIMARY)) name = d->nodes[VK_DRM_NODE_PRIMARY];
    int fd = name ? open(name, O_RDWR | O_NONBLOCK | O_CLOEXEC) : -1;
    if (freed) freed(&d);
    return fd;
}

/* ---------- device ---------- */
int wlood_vk_device_create(uint64_t inst_u, uint64_t phdev_u, uint64_t *out_dev, unsigned long od_len, uint64_t *out_info, unsigned long oi_len, double *out_f, unsigned long of_len) {
    (void)od_len; (void)oi_len; (void)of_len;
    if (!load_lib() || !out_dev || !out_info) return -1;
    *out_dev = 0;
    VkPhysicalDevice phdev = HANDLE(phdev_u);
    typeof(&vkEnumerateDeviceExtensionProperties) enumDev = CORE(vkEnumerateDeviceExtensionProperties);
    typeof(&vkCreateDevice) createDev = CORE(vkCreateDevice);
    typeof(&vkGetPhysicalDeviceQueueFamilyProperties) getQFP = CORE(vkGetPhysicalDeviceQueueFamilyProperties);
    typeof(&vkGetPhysicalDeviceProperties) getProps = CORE(vkGetPhysicalDeviceProperties);
    if (!enumDev || !createDev || !getQFP || !getProps) return -1;
    uint32_t n = 0;
    VkResult res = enumDev(phdev, NULL, &n, NULL);
    if (res != VK_SUCCESS || n == 0) return (int)res ? (int)res : -3;
    VkExtensionProperties *avail = calloc(n, sizeof(*avail));
    if (!avail) return -2;
    res = enumDev(phdev, NULL, &n, avail);
    if (res != VK_SUCCESS) { free(avail); return (int)res; }
    const char *exts[32]; size_t n_ext = 0;
    const char *required[] = {
        VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
        VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME,
        VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
        VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME,
        VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME,
        VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME,
        VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME,
        VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
        VK_KHR_BIND_MEMORY_2_EXTENSION_NAME,
        VK_KHR_SAMPLER_YCBCR_CONVERSION_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_EXTENSION_NAME,
        VK_KHR_MAINTENANCE_1_EXTENSION_NAME,
        VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME,
    };
    for (size_t i = 0; i < sizeof(required)/sizeof(required[0]); i++) {
        if (!ext_in_list(avail, n, required[i])) { free(avail); return -4; }
        exts[n_ext++] = required[i];
    }
    uint32_t qn = 0; getQFP(phdev, &qn, NULL);
    if (qn == 0) { free(avail); return -5; }
    VkQueueFamilyProperties *qps = calloc(qn, sizeof(*qps));
    if (!qps) { free(avail); return -2; }
    getQFP(phdev, &qn, qps);
    uint32_t qfam = 0; uint32_t tsbits = 0; int gfx = 0;
    for (uint32_t i = 0; i < qn; i++) if (qps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { qfam = i; tsbits = qps[i].timestampValidBits; gfx = 1; break; }
    free(qps);
    if (!gfx) { free(avail); return -5; }
    VkPhysicalDeviceProperties pp; getProps(phdev, &pp);
    int exportable = 0, importable = 0, has_ext_sem_fd = 0;
    if (ext_in_list(avail, n, VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME)) {
        has_ext_sem_fd = 1;
        typeof(&vkGetPhysicalDeviceExternalSemaphoreProperties) f = CORE(vkGetPhysicalDeviceExternalSemaphoreProperties);
        if (f) {
            VkPhysicalDeviceExternalSemaphoreInfo ei = {0};
            ei.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO;
            ei.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
            VkExternalSemaphoreProperties ep = {0};
            ep.sType = VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES;
            f(phdev, &ei, &ep);
            exportable = !!(ep.externalSemaphoreFeatures & VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT);
            importable = !!(ep.externalSemaphoreFeatures & VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT);
        }
        exts[n_ext++] = VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME;
    }
    int sync_ie = exportable && importable;
    /* dmabuf sync_file import/export (kernel>=5.20 check in C via uname): assume true on modern kernels; Blood passes no flag - shim approximates C dmabuf_check_sync_file_import_export by attempting sync_file ioctl availability is not checked here. wlroots falls back to blocking when false; we set implicit = sync_ie (documented adaptation, see util/vulkan). */
    int implicit = sync_ie;
    int ycbcr = 0;
    {
        void *fn = p_gipa(HANDLE(inst_u), "vkGetPhysicalDeviceFeatures2KHR");
        if (fn) {
            VkPhysicalDeviceSamplerYcbcrConversionFeatures f2 = {0};
            f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES;
            VkPhysicalDeviceFeatures2 feats = {0};
            feats.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
            feats.pNext = &f2;
            ((PFN_vkGetPhysicalDeviceFeatures2KHR)fn)(phdev, &feats);
            ycbcr = f2.samplerYcbcrConversion;
        }
    }
    float prio = 1.f;
    VkDeviceQueueCreateInfo qinfo = {0};
    qinfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qinfo.queueFamilyIndex = qfam; qinfo.queueCount = 1; qinfo.pQueuePriorities = &prio;
    VkDeviceQueueGlobalPriorityCreateInfoEXT gp = {0};
    int has_gp = ext_in_list(avail, n, VK_EXT_GLOBAL_PRIORITY_EXTENSION_NAME);
    if (has_gp) {
        gp.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_EXT;
        gp.globalPriority = VK_QUEUE_GLOBAL_PRIORITY_HIGH_EXT;
        qinfo.pNext = &gp;
        exts[n_ext++] = VK_EXT_GLOBAL_PRIORITY_EXTENSION_NAME;
    }
    free(avail);
    VkPhysicalDeviceSamplerYcbcrConversionFeatures sy = {0};
    sy.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES;
    sy.samplerYcbcrConversion = ycbcr;
    VkPhysicalDeviceSynchronization2FeaturesKHR s2 = {0};
    s2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR;
    s2.pNext = &sy; s2.synchronization2 = VK_TRUE;
    VkPhysicalDeviceTimelineSemaphoreFeaturesKHR tl = {0};
    tl.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR;
    tl.pNext = &s2; tl.timelineSemaphore = VK_TRUE;
    VkDeviceCreateInfo dinfo = {0};
    dinfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dinfo.pNext = &tl;
    dinfo.queueCreateInfoCount = 1; dinfo.pQueueCreateInfos = &qinfo;
    dinfo.enabledExtensionCount = (uint32_t)n_ext; dinfo.ppEnabledExtensionNames = exts;
    VkDevice dev = VK_NULL_HANDLE;
    res = createDev(phdev, &dinfo, NULL, &dev);
    if (has_gp && (res == VK_ERROR_NOT_PERMITTED_EXT || res == VK_ERROR_INITIALIZATION_FAILED)) {
        qinfo.pNext = NULL;
        dinfo.enabledExtensionCount = (uint32_t)n_ext; /* keep ext enabled like C retry (C leaves it) */
        res = createDev(phdev, &dinfo, NULL, &dev);
    }
    if (res != VK_SUCCESS) {
        /* Fallback: many drivers accept the extensions (core in 1.2/1.3) but reject feature chain; retry without pNext. */
        dinfo.pNext = NULL; qinfo.pNext = NULL;
        res = createDev(phdev, &dinfo, NULL, &dev);
        if (res != VK_SUCCESS) return (int)res;
    }
    struct devinfo *d = calloc(1, sizeof(*d));
    if (!d) { typeof(&vkDestroyDevice) f = CORE(vkDestroyDevice); if (f) f(dev, NULL); return -2; }
    d->inst = HANDLE(inst_u); d->phdev = phdev; d->dev = dev; d->qfam = qfam; d->drm_fd = -1;
    typeof(&vkGetDeviceQueue) getQ = CORE(vkGetDeviceQueue);
    if (getQ) getQ(dev, qfam, 0, &d->queue);
    d->getMemFdProps = (PFN_vkGetMemoryFdPropertiesKHR)dev_proc(d, "vkGetMemoryFdPropertiesKHR");
    d->waitSems = (PFN_vkWaitSemaphoresKHR)dev_proc(d, "vkWaitSemaphoresKHR");
    d->semCounter = (PFN_vkGetSemaphoreCounterValueKHR)dev_proc(d, "vkGetSemaphoreCounterValueKHR");
    d->queueSubmit2 = (PFN_vkQueueSubmit2KHR)dev_proc(d, "vkQueueSubmit2KHR");
    if (!d->queueSubmit2) d->queueSubmit2 = (PFN_vkQueueSubmit2KHR)dev_proc(d, "vkQueueSubmit2KHR");
    d->bindImgMem2 = (PFN_vkBindImageMemory2KHR)dev_proc(d, "vkBindImageMemory2KHR");
    d->createYcbcr = (PFN_vkCreateSamplerYcbcrConversionKHR)dev_proc(d, "vkCreateSamplerYcbcrConversionKHR");
    d->destroyYcbcr = (PFN_vkDestroySamplerYcbcrConversionKHR)dev_proc(d, "vkDestroySamplerYcbcrConversionKHR");
    d->getImgMemReq2 = (PFN_vkGetImageMemoryRequirements2KHR)dev_proc(d, "vkGetImageMemoryRequirements2KHR");
    if (has_ext_sem_fd) {
        d->getSemFd = (PFN_vkGetSemaphoreFdKHR)dev_proc(d, "vkGetSemaphoreFdKHR");
        d->importSemFd = (PFN_vkImportSemaphoreFdKHR)dev_proc(d, "vkImportSemaphoreFdKHR");
    }
    out_info[0] = qfam; out_info[1] = tsbits; out_info[2] = sync_ie; out_info[3] = implicit; out_info[4] = ycbcr; out_info[5] = has_ext_sem_fd;
    if (out_f && of_len >= 1) out_f[0] = pp.limits.timestampPeriod;
    *out_dev = (uint64_t)(uintptr_t)d;
    return 0;
}
void wlood_vk_device_destroy(uint64_t dev_u) {
    if (!dev_u || !load_lib()) return;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkDestroyDevice) f = CORE(vkDestroyDevice);
    if (f && d->dev) f(d->dev, NULL);
    if (d->drm_fd >= 0) close(d->drm_fd);
    free(d);
}
int wlood_vk_device_wait_idle(uint64_t dev_u) {
    if (!dev_u || !load_lib()) return -1;
    typeof(&vkDeviceWaitIdle) f = CORE(vkDeviceWaitIdle);
    return f ? (int)f(DEV(dev_u)->dev) : -1;
}
int wlood_vk_queue_wait_idle(uint64_t dev_u) {
    if (!dev_u || !load_lib()) return -1;
    typeof(&vkQueueWaitIdle) f = CORE(vkQueueWaitIdle);
    return f ? (int)f(DEV(dev_u)->queue) : -1;
}
int wlood_vk_find_mem_type(uint64_t dev_u, uint32_t flags, uint32_t req_bits) {
    if (!dev_u) return -1;
    VkPhysicalDeviceMemoryProperties *p = mem_props(DEV(dev_u));
    for (uint32_t i = 0; i < p->memoryTypeCount; i++)
        if ((req_bits & (1u << i)) && ((p->memoryTypes[i].propertyFlags & flags) == flags)) return (int)i;
    return -1;
}

/* ---------- format queries ---------- */
static int get_fmt_props2(struct devinfo *d, VkFormat fmt, VkFormatProperties2 *out, VkDrmFormatModifierPropertiesListEXT *modp) {
    typedef void (*fn_t)(VkPhysicalDevice, VkFormat, VkFormatProperties2 *);
    fn_t f = (fn_t)dlsym(g_lib, "vkGetPhysicalDeviceFormatProperties2");
    if (!f) return -1;
    memset(out, 0, sizeof(*out)); out->sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
    if (modp) { memset(modp, 0, sizeof(*modp)); modp->sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT; out->pNext = modp; }
    f(d->phdev, fmt, out);
    return 0;
}
int wlood_vk_format_features(uint64_t dev_u, int fmt, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !out || out_len < 4) return -1;
    VkFormatProperties2 fp; VkDrmFormatModifierPropertiesListEXT modp;
    if (get_fmt_props2(DEV(dev_u), (VkFormat)fmt, &fp, &modp) != 0) return -1;
    out[0] = fp.formatProperties.optimalTilingFeatures;
    out[1] = fp.formatProperties.linearTilingFeatures;
    out[2] = fp.formatProperties.bufferFeatures;
    out[3] = modp.drmFormatModifierCount;
    return 0;
}
int wlood_vk_drm_modifiers(uint64_t dev_u, int fmt, uint64_t *mods, unsigned long mods_len, uint64_t *feats, unsigned long feats_len, uint32_t *planes, unsigned long planes_len, int cap) {
    if (!dev_u) return -1;
    VkFormatProperties2 fp; VkDrmFormatModifierPropertiesListEXT modp;
    if (get_fmt_props2(DEV(dev_u), (VkFormat)fmt, &fp, &modp) != 0) return -1;
    uint32_t count = modp.drmFormatModifierCount;
    if (count == 0) return 0;
    VkDrmFormatModifierPropertiesEXT *tmp = calloc(count, sizeof(*tmp));
    if (!tmp) return -1;
    modp.pDrmFormatModifierProperties = tmp;
    modp.drmFormatModifierCount = count;
    typedef void (*fn_t)(VkPhysicalDevice, VkFormat, VkFormatProperties2 *);
    fn_t f = (fn_t)dlsym(g_lib, "vkGetPhysicalDeviceFormatProperties2");
    if (!f) { free(tmp); return -1; }
    memset(&fp, 0, sizeof(fp)); fp.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2; fp.pNext = &modp;
    f(DEV(dev_u)->phdev, (VkFormat)fmt, &fp);
    int n = cap < (int)count ? cap : (int)count;
    if ((unsigned long)n > mods_len) n = (int)mods_len;
    if ((unsigned long)n > feats_len) n = (int)feats_len;
    if ((unsigned long)n > planes_len) n = (int)planes_len;
    for (int i = 0; i < n; i++) { mods[i] = tmp[i].drmFormatModifier; feats[i] = tmp[i].drmFormatModifierTilingFeatures; planes[i] = tmp[i].drmFormatModifierPlaneCount; }
    free(tmp);
    return (int)count;
}
int wlood_vk_query_shm(uint64_t dev_u, int fmt, int variant, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !out || out_len < 3) return -1;
    out[0] = 0; out[1] = 0; out[2] = 0;
    typedef VkResult (*fn_t)(VkPhysicalDevice, VkPhysicalDeviceImageFormatInfo2 *, VkImageFormatProperties2 *);
    fn_t f = (fn_t)dlsym(g_lib, "vkGetPhysicalDeviceImageFormatProperties2");
    if (!f) return -1;
    VkFormat view[2] = { (VkFormat)fmt, (VkFormat)variant };
    VkImageFormatListCreateInfoKHR listi = {0};
    listi.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR;
    listi.pViewFormats = view; listi.viewFormatCount = variant ? 2 : 1;
    VkPhysicalDeviceImageFormatInfo2 fmti = {0};
    fmti.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2;
    fmti.type = VK_IMAGE_TYPE_2D; fmti.format = (VkFormat)fmt;
    fmti.tiling = VK_IMAGE_TILING_OPTIMAL;
    fmti.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    fmti.flags = variant ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0;
    fmti.pNext = &listi;
    VkImageFormatProperties2 ifmtp = {0};
    ifmtp.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2;
    VkResult res = f(DEV(dev_u)->phdev, &fmti, &ifmtp);
    if (res != VK_SUCCESS) return (int)res;
    out[0] = 1; out[1] = ifmtp.imageFormatProperties.maxExtent.width; out[2] = ifmtp.imageFormatProperties.maxExtent.height;
    return 0;
}
int wlood_vk_query_modifier(uint64_t dev_u, int fmt, int variant, uint32_t usage, uint64_t modifier, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !out || out_len < 3) return -1;
    out[0] = 0; out[1] = 0; out[2] = 0;
    typedef VkResult (*fn_t)(VkPhysicalDevice, VkPhysicalDeviceImageFormatInfo2 *, VkImageFormatProperties2 *);
    fn_t f = (fn_t)dlsym(g_lib, "vkGetPhysicalDeviceImageFormatProperties2");
    if (!f) return -1;
    VkFormat view[2] = { (VkFormat)fmt, (VkFormat)variant };
    VkImageFormatListCreateInfoKHR listi = {0};
    listi.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR;
    listi.pViewFormats = view; listi.viewFormatCount = variant ? 2 : 1;
    VkPhysicalDeviceImageDrmFormatModifierInfoEXT modi = {0};
    modi.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT;
    modi.drmFormatModifier = modifier; modi.sharingMode = VK_SHARING_MODE_EXCLUSIVE; modi.pNext = &listi;
    VkPhysicalDeviceExternalImageFormatInfo efmti = {0};
    efmti.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO;
    efmti.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT; efmti.pNext = &modi;
    VkPhysicalDeviceImageFormatInfo2 fmti = {0};
    fmti.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2;
    fmti.type = VK_IMAGE_TYPE_2D; fmti.format = (VkFormat)fmt; fmti.usage = usage;
    fmti.flags = variant ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0;
    fmti.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT; fmti.pNext = &efmti;
    VkExternalImageFormatProperties efmtp = {0};
    efmtp.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES;
    VkImageFormatProperties2 ifmtp = {0};
    ifmtp.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2; ifmtp.pNext = &efmtp;
    VkResult res = f(DEV(dev_u)->phdev, &fmti, &ifmtp);
    if (res != VK_SUCCESS) return (int)res;
    if (!(efmtp.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT)) return -9;
    out[0] = 1; out[1] = ifmtp.imageFormatProperties.maxExtent.width; out[2] = ifmtp.imageFormatProperties.maxExtent.height;
    return 0;
}
int wlood_vk_format_blit_ok(uint64_t dev_u, int src_fmt, int dst_fmt) {
    if (!dev_u) return 0;
    VkFormatProperties sp = {0}, dp = {0};
    typeof(&vkGetPhysicalDeviceFormatProperties) f = CORE(vkGetPhysicalDeviceFormatProperties);
    if (!f) return 0;
    f(DEV(dev_u)->phdev, (VkFormat)src_fmt, &sp);
    f(DEV(dev_u)->phdev, (VkFormat)dst_fmt, &dp);
    return (sp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) && (dp.linearTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT);
}

/* ---------- shaders / pipelines / layouts ---------- */
uint64_t wlood_vk_create_shader_module(uint64_t dev_u, const uint32_t *words, unsigned long words_len) {
    if (!dev_u || !words || words_len == 0) return 0;
    typeof(&vkCreateShaderModule) f = CORE(vkCreateShaderModule);
    if (!f) return 0;
    VkShaderModuleCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = words_len * 4; info.pCode = words;
    VkShaderModule m = VK_NULL_HANDLE;
    return f(DEV(dev_u)->dev, &info, NULL, &m) == VK_SUCCESS ? (uint64_t)(uintptr_t)m : 0;
}
void wlood_vk_destroy_shader_module(uint64_t dev_u, uint64_t mod) {
    if (!dev_u || !mod) return;
    typeof(&vkDestroyShaderModule) f = CORE(vkDestroyShaderModule);
    if (f) f(DEV(dev_u)->dev, HANDLE(mod), NULL);
}
int wlood_vk_create_tex_layout(uint64_t dev_u, int filter, int ycbcr_fmt, int model, int range, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !out || out_len < 4) return -1;
    struct devinfo *d = DEV(dev_u);
    VkFilter filt = filter == 1 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    VkSamplerYcbcrConversion conversion = VK_NULL_HANDLE;
    VkSamplerYcbcrConversionInfo conv_info = {0};
    conv_info.sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO;
    if (ycbcr_fmt != 0 && ycbcr_fmt != -1) {
        if (!d->createYcbcr) return -3;
        VkSamplerYcbcrConversionCreateInfo ci = {0};
        ci.sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO;
        ci.format = (VkFormat)ycbcr_fmt; ci.ycbcrModel = (VkSamplerYcbcrModelConversion)model;
        ci.ycbcrRange = (VkSamplerYcbcrRange)range;
        ci.xChromaOffset = VK_CHROMA_LOCATION_MIDPOINT; ci.yChromaOffset = VK_CHROMA_LOCATION_MIDPOINT;
        ci.chromaFilter = VK_FILTER_LINEAR;
        VkResult res = d->createYcbcr(d->dev, &ci, NULL, &conversion);
        if (res != VK_SUCCESS) return (int)res;
        conv_info.conversion = conversion;
    }
    VkSamplerCreateInfo si = {0};
    si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter = filt; si.minFilter = filt; si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.minLod = 0.f; si.maxLod = 0.25f;
    if (conversion) si.pNext = &conv_info;
    VkSampler sampler = VK_NULL_HANDLE;
    typeof(&vkCreateSampler) cs = CORE(vkCreateSampler);
    if (!cs || cs(d->dev, &si, NULL, &sampler) != VK_SUCCESS) {
        if (conversion && d->destroyYcbcr) d->destroyYcbcr(d->dev, conversion, NULL);
        return -2;
    }
    VkDescriptorSetLayoutBinding binding = {0};
    binding.binding = 0; binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1; binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    binding.pImmutableSamplers = &sampler;
    VkDescriptorSetLayoutCreateInfo dsi = {0};
    dsi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dsi.bindingCount = 1; dsi.pBindings = &binding;
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    typeof(&vkCreateDescriptorSetLayout) cdsl = CORE(vkCreateDescriptorSetLayout);
    if (!cdsl || cdsl(d->dev, &dsi, NULL, &dsl) != VK_SUCCESS) { typeof(&vkDestroySampler) ds = CORE(vkDestroySampler); if (ds) ds(d->dev, sampler, NULL); return -2; }
    /* vert PCR 48 bytes + frag texture PCR 72 bytes */
    VkPushConstantRange ranges[2];
    ranges[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT; ranges[0].offset = 0; ranges[0].size = 48;
    ranges[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT; ranges[1].offset = 48; ranges[1].size = 72;
    VkPipelineLayoutCreateInfo pli = {0};
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pli.setLayoutCount = 1; pli.pSetLayouts = &dsl;
    pli.pushConstantRangeCount = 2; pli.pPushConstantRanges = ranges;
    VkPipelineLayout pl = VK_NULL_HANDLE;
    typeof(&vkCreatePipelineLayout) cpl = CORE(vkCreatePipelineLayout);
    if (!cpl || cpl(d->dev, &pli, NULL, &pl) != VK_SUCCESS) return -2;
    out[0] = (uint64_t)(uintptr_t)pl; out[1] = (uint64_t)(uintptr_t)dsl;
    out[2] = (uint64_t)(uintptr_t)sampler; out[3] = (uint64_t)(uintptr_t)conversion;
    return 0;
}
void wlood_vk_destroy_tex_layout(uint64_t dev_u, uint64_t layout, uint64_t ds_layout, uint64_t sampler, uint64_t conversion) {
    if (!dev_u) return;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkDestroyPipelineLayout) a = CORE(vkDestroyPipelineLayout);
    typeof(&vkDestroyDescriptorSetLayout) b = CORE(vkDestroyDescriptorSetLayout);
    typeof(&vkDestroySampler) c = CORE(vkDestroySampler);
    if (a && layout) a(d->dev, HANDLE(layout), NULL);
    if (b && ds_layout) b(d->dev, HANDLE(ds_layout), NULL);
    if (c && sampler) c(d->dev, HANDLE(sampler), NULL);
    if (conversion && d->destroyYcbcr) d->destroyYcbcr(d->dev, HANDLE(conversion), NULL);
}
int wlood_vk_create_output_layouts(uint64_t dev_u, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !out || out_len < 4) return -1;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkCreateDescriptorSetLayout) cdsl = CORE(vkCreateDescriptorSetLayout);
    typeof(&vkCreateSampler) cs = CORE(vkCreateSampler);
    typeof(&vkCreatePipelineLayout) cpl = CORE(vkCreatePipelineLayout);
    if (!cdsl || !cs || !cpl) return -1;
    VkDescriptorSetLayoutBinding b_in = {0};
    b_in.binding = 0; b_in.descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
    b_in.descriptorCount = 1; b_in.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dsi = {0};
    dsi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dsi.bindingCount = 1; dsi.pBindings = &b_in;
    VkDescriptorSetLayout ds_srgb = VK_NULL_HANDLE;
    if (cdsl(d->dev, &dsi, NULL, &ds_srgb) != VK_SUCCESS) return -2;
    VkSamplerCreateInfo si = {0};
    si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter = VK_FILTER_LINEAR; si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.minLod = 0.f; si.maxLod = 0.25f;
    VkSampler sampler = VK_NULL_HANDLE;
    if (cs(d->dev, &si, NULL, &sampler) != VK_SUCCESS) return -2;
    VkDescriptorSetLayoutBinding b_lut = {0};
    b_lut.binding = 0; b_lut.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b_lut.descriptorCount = 1; b_lut.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    b_lut.pImmutableSamplers = &sampler;
    VkDescriptorSetLayoutCreateInfo dsi2 = {0};
    dsi2.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dsi2.bindingCount = 1; dsi2.pBindings = &b_lut;
    VkDescriptorSetLayout ds_lut = VK_NULL_HANDLE;
    if (cdsl(d->dev, &dsi2, NULL, &ds_lut) != VK_SUCCESS) return -2;
    VkPushConstantRange ranges[2];
    ranges[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT; ranges[0].offset = 0; ranges[0].size = 48;
    ranges[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT; ranges[1].offset = 48; ranges[1].size = 72;
    VkDescriptorSetLayout layouts[2] = { ds_srgb, ds_lut };
    VkPipelineLayoutCreateInfo pli = {0};
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pli.setLayoutCount = 2; pli.pSetLayouts = layouts;
    pli.pushConstantRangeCount = 2; pli.pPushConstantRanges = ranges;
    VkPipelineLayout pl = VK_NULL_HANDLE;
    if (cpl(d->dev, &pli, NULL, &pl) != VK_SUCCESS) return -2;
    out[0] = (uint64_t)(uintptr_t)pl; out[1] = (uint64_t)(uintptr_t)ds_srgb;
    out[2] = (uint64_t)(uintptr_t)ds_lut; out[3] = (uint64_t)(uintptr_t)sampler;
    return 0;
}
void wlood_vk_destroy_output_layouts(uint64_t dev_u, uint64_t layout, uint64_t ds1, uint64_t ds2, uint64_t sampler) {
    if (!dev_u) return;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkDestroyPipelineLayout) a = CORE(vkDestroyPipelineLayout);
    typeof(&vkDestroyDescriptorSetLayout) b = CORE(vkDestroyDescriptorSetLayout);
    typeof(&vkDestroySampler) c = CORE(vkDestroySampler);
    if (a && layout) a(d->dev, HANDLE(layout), NULL);
    if (b && ds1) b(d->dev, HANDLE(ds1), NULL);
    if (b && ds2) b(d->dev, HANDLE(ds2), NULL);
    if (c && sampler) c(d->dev, HANDLE(sampler), NULL);
}
uint64_t wlood_vk_create_pipeline(uint64_t dev_u, uint64_t vert, uint64_t frag, uint64_t layout, uint64_t rp, int subpass, int premult, int64_t spec) {
    if (!dev_u) return 0;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkCreateGraphicsPipelines) f = CORE(vkCreateGraphicsPipelines);
    if (!f) return 0;
    uint32_t spec_val = (uint32_t)spec;
    VkSpecializationMapEntry entry = {0};
    entry.constantID = 0; entry.offset = 0; entry.size = sizeof(uint32_t);
    VkSpecializationInfo spec_info = {0};
    spec_info.mapEntryCount = 1; spec_info.pMapEntries = &entry;
    spec_info.dataSize = sizeof(uint32_t); spec_info.pData = &spec_val;
    VkPipelineShaderStageCreateInfo stages[2];
    stages[0] = (VkPipelineShaderStageCreateInfo){0};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = HANDLE(vert); stages[0].pName = "main";
    stages[1] = (VkPipelineShaderStageCreateInfo){0};
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = HANDLE(frag); stages[1].pName = "main";
    if (spec >= 0) stages[1].pSpecializationInfo = &spec_info;
    VkPipelineInputAssemblyStateCreateInfo assembly = {0};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
    VkPipelineRasterizationStateCreateInfo rast = {0};
    rast.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rast.polygonMode = VK_POLYGON_MODE_FILL; rast.cullMode = VK_CULL_MODE_NONE;
    rast.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rast.lineWidth = 1.f;
    VkPipelineColorBlendAttachmentState blend_att = {0};
    blend_att.blendEnable = premult ? VK_TRUE : VK_FALSE;
    if (premult) {
        blend_att.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend_att.colorBlendOp = VK_BLEND_OP_ADD;
        blend_att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend_att.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    blend_att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend = {0};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 1; blend.pAttachments = &blend_att;
    VkPipelineMultisampleStateCreateInfo ms = {0};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineViewportStateCreateInfo vp = {0};
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyninfo = {0};
    dyninfo.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyninfo.dynamicStateCount = 2; dyninfo.pDynamicStates = dyn;
    VkVertexInputBindingDescription vbind = {0};
    vbind.binding = 0; vbind.stride = sizeof(float) * 4; vbind.inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;
    VkVertexInputAttributeDescription vattr = {0};
    vattr.location = 0; vattr.binding = 0; vattr.format = VK_FORMAT_R32G32B32A32_SFLOAT; vattr.offset = 0;
    VkPipelineVertexInputStateCreateInfo vinput = {0};
    vinput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vinput.vertexBindingDescriptionCount = 1; vinput.pVertexBindingDescriptions = &vbind;
    vinput.vertexAttributeDescriptionCount = 1; vinput.pVertexAttributeDescriptions = &vattr;
    VkGraphicsPipelineCreateInfo pinfo = {0};
    pinfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pinfo.layout = HANDLE(layout); pinfo.renderPass = HANDLE(rp); pinfo.subpass = (uint32_t)subpass;
    pinfo.stageCount = 2; pinfo.pStages = stages;
    pinfo.pInputAssemblyState = &assembly; pinfo.pRasterizationState = &rast;
    pinfo.pColorBlendState = &blend; pinfo.pMultisampleState = &ms;
    pinfo.pViewportState = &vp; pinfo.pDynamicState = &dyninfo; pinfo.pVertexInputState = &vinput;
    VkPipeline pipe = VK_NULL_HANDLE;
    return f(d->dev, VK_NULL_HANDLE, 1, &pinfo, NULL, &pipe) == VK_SUCCESS ? (uint64_t)(uintptr_t)pipe : 0;
}
void wlood_vk_destroy_pipeline(uint64_t dev_u, uint64_t pipe) {
    if (!dev_u || !pipe) return;
    typeof(&vkDestroyPipeline) f = CORE(vkDestroyPipeline);
    if (f) f(DEV(dev_u)->dev, HANDLE(pipe), NULL);
}
int wlood_vk_create_render_setup(uint64_t dev_u, int fmt, int srgb_fmt, int blending, int srgb, uint64_t vert, uint64_t out_mod, uint64_t out_layout, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !out || out_len < 8) return -1;
    for (int i = 0; i < 8; i++) out[i] = 0;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkCreateRenderPass) crp = CORE(vkCreateRenderPass);
    if (!crp) return -1;
    VkRenderPass rp = VK_NULL_HANDLE, rp_clear = VK_NULL_HANDLE;
    if (blending) {
        VkAttachmentDescription atts[2];
        atts[0] = (VkAttachmentDescription){0};
        atts[0].format = VK_FORMAT_R16G16B16A16_SFLOAT; atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; atts[0].stencilStoreOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[0].initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; atts[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        atts[1] = (VkAttachmentDescription){0};
        atts[1].format = (VkFormat)fmt; atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; atts[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; atts[1].stencilStoreOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[1].initialLayout = VK_IMAGE_LAYOUT_GENERAL; atts[1].finalLayout = VK_IMAGE_LAYOUT_GENERAL;
        VkAttachmentReference bw = {0}; bw.attachment = 0; bw.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference br = {0}; br.attachment = 0; br.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentReference cr = {0}; cr.attachment = 1; cr.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkSubpassDescription subs[2];
        subs[0] = (VkSubpassDescription){0};
        subs[0].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; subs[0].colorAttachmentCount = 1; subs[0].pColorAttachments = &bw;
        subs[1] = (VkSubpassDescription){0};
        subs[1].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; subs[1].inputAttachmentCount = 1; subs[1].pInputAttachments = &br;
        subs[1].colorAttachmentCount = 1; subs[1].pColorAttachments = &cr;
        VkSubpassDependency deps[3];
        deps[0] = (VkSubpassDependency){0};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].srcAccessMask = VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[0].dstSubpass = 0;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT;
        deps[0].dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
        deps[1] = (VkSubpassDependency){0};
        deps[1].srcSubpass = 0; deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].dstSubpass = 1; deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT; deps[1].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
        deps[2] = (VkSubpassDependency){0};
        deps[2].srcSubpass = 1; deps[2].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[2].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[2].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[2].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        deps[2].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_MEMORY_READ_BIT;
        VkRenderPassCreateInfo rpi = {0};
        rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpi.attachmentCount = 2; rpi.pAttachments = atts;
        rpi.subpassCount = 2; rpi.pSubpasses = subs;
        rpi.dependencyCount = 3; rpi.pDependencies = deps;
        if (crp(d->dev, &rpi, NULL, &rp) != VK_SUCCESS) return -2;
        atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (crp(d->dev, &rpi, NULL, &rp_clear) != VK_SUCCESS) return -2;
        out[0] = (uint64_t)(uintptr_t)rp; out[1] = (uint64_t)(uintptr_t)rp_clear;
        int transforms[6] = {0, 3, 1, 2, 4, 5}; /* identity, lut3d, srgb, pq, gamma22, bt1886 */
        for (int i = 0; i < 6; i++) {
            uint64_t p = wlood_vk_create_pipeline(dev_u, vert, out_mod, out_layout, (uint64_t)(uintptr_t)rp, 1, 0, transforms[i]);
            if (!p) return -3;
            out[2 + i] = p;
        }
        return 0;
    } else {
        VkAttachmentDescription att = {0};
        att.format = srgb ? (VkFormat)srgb_fmt : (VkFormat)fmt;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; att.stencilStoreOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_GENERAL; att.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
        VkAttachmentReference cr = {0};
        cr.attachment = 0; cr.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkSubpassDescription sub = {0};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1; sub.pColorAttachments = &cr;
        VkSubpassDependency deps[2];
        deps[0] = (VkSubpassDependency){0};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].srcAccessMask = VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[0].dstSubpass = 0; deps[0].dstStageMask = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT;
        deps[0].dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
        deps[1] = (VkSubpassDependency){0};
        deps[1].srcSubpass = 0; deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        deps[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_MEMORY_READ_BIT;
        VkRenderPassCreateInfo rpi = {0};
        rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpi.attachmentCount = 1; rpi.pAttachments = &att;
        rpi.subpassCount = 1; rpi.pSubpasses = &sub;
        rpi.dependencyCount = 2; rpi.pDependencies = deps;
        if (crp(d->dev, &rpi, NULL, &rp) != VK_SUCCESS) return -2;
        out[0] = (uint64_t)(uintptr_t)rp; out[1] = 0;
        return 0;
    }
}
void wlood_vk_destroy_render_setup(uint64_t dev_u, const uint64_t *handles, unsigned long handles_len) {
    if (!dev_u || !handles) return;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkDestroyRenderPass) a = CORE(vkDestroyRenderPass);
    typeof(&vkDestroyPipeline) b = CORE(vkDestroyPipeline);
    if (handles_len > 0 && handles[0] && a) a(d->dev, HANDLE(handles[0]), NULL);
    if (handles_len > 1 && handles[1] && a) a(d->dev, HANDLE(handles[1]), NULL);
    for (unsigned long i = 2; i < handles_len && i < 8; i++) if (handles[i] && b) b(d->dev, HANDLE(handles[i]), NULL);
}

/* ---------- descriptor pools ---------- */
uint64_t wlood_vk_create_ds_pool(uint64_t dev_u, int dtype, int count) {
    if (!dev_u || count <= 0) return 0;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkCreateDescriptorPool) f = CORE(vkCreateDescriptorPool);
    if (!f) return 0;
    VkDescriptorType t = dtype == 2 ? VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    VkDescriptorPoolSize ps = {0};
    ps.type = t; ps.descriptorCount = (uint32_t)count;
    VkDescriptorPoolCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    info.maxSets = (uint32_t)count; info.poolSizeCount = 1; info.pPoolSizes = &ps;
    info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    return f(d->dev, &info, NULL, &pool) == VK_SUCCESS ? (uint64_t)(uintptr_t)pool : 0;
}
int wlood_vk_alloc_ds(uint64_t dev_u, uint64_t pool, uint64_t layout, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !out || out_len < 1) return -1;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkAllocateDescriptorSets) f = CORE(vkAllocateDescriptorSets);
    if (!f) return -1;
    VkDescriptorSetLayout l = HANDLE(layout);
    VkDescriptorSetAllocateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    info.descriptorPool = HANDLE(pool); info.descriptorSetCount = 1; info.pSetLayouts = &l;
    VkDescriptorSet ds = VK_NULL_HANDLE;
    VkResult res = f(d->dev, &info, &ds);
    *out = (uint64_t)(uintptr_t)ds;
    return (int)res;
}
void wlood_vk_free_ds(uint64_t dev_u, uint64_t pool, uint64_t ds) {
    if (!dev_u || !pool || !ds) return;
    typeof(&vkFreeDescriptorSets) f = CORE(vkFreeDescriptorSets);
    if (f) { VkDescriptorSet s = HANDLE(ds); f(DEV(dev_u)->dev, HANDLE(pool), 1, &s); }
}
void wlood_vk_destroy_ds_pool(uint64_t dev_u, uint64_t pool) {
    if (!dev_u || !pool) return;
    typeof(&vkDestroyDescriptorPool) f = CORE(vkDestroyDescriptorPool);
    if (f) f(DEV(dev_u)->dev, HANDLE(pool), NULL);
}
void wlood_vk_update_ds_image(uint64_t dev_u, uint64_t ds, uint64_t view, int layout, int dtype) {
    if (!dev_u || !ds) return;
    typeof(&vkUpdateDescriptorSets) f = CORE(vkUpdateDescriptorSets);
    if (!f) return;
    VkDescriptorImageInfo ii = {0};
    ii.imageView = HANDLE(view); ii.imageLayout = (VkImageLayout)layout;
    VkWriteDescriptorSet w = {0};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.descriptorCount = 1;
    w.descriptorType = dtype == 2 ? VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.dstSet = HANDLE(ds); w.pImageInfo = &ii;
    f(DEV(dev_u)->dev, 1, &w, 0, NULL);
}

/* ---------- command pool / buffers / semaphores / submit ---------- */
uint64_t wlood_vk_create_command_pool(uint64_t dev_u, uint32_t qfam) {
    if (!dev_u) return 0;
    typeof(&vkCreateCommandPool) f = CORE(vkCreateCommandPool);
    if (!f) return 0;
    VkCommandPoolCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    info.queueFamilyIndex = qfam;
    VkCommandPool pool = VK_NULL_HANDLE;
    return f(DEV(dev_u)->dev, &info, NULL, &pool) == VK_SUCCESS ? (uint64_t)(uintptr_t)pool : 0;
}
void wlood_vk_destroy_command_pool(uint64_t dev_u, uint64_t pool) {
    if (!dev_u || !pool) return;
    typeof(&vkDestroyCommandPool) f = CORE(vkDestroyCommandPool);
    if (f) f(DEV(dev_u)->dev, HANDLE(pool), NULL);
}
uint64_t wlood_vk_alloc_command_buffer(uint64_t dev_u, uint64_t pool) {
    if (!dev_u || !pool) return 0;
    typeof(&vkAllocateCommandBuffers) f = CORE(vkAllocateCommandBuffers);
    if (!f) return 0;
    VkCommandBufferAllocateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    info.commandPool = HANDLE(pool); info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; info.commandBufferCount = 1;
    VkCommandBuffer cb = VK_NULL_HANDLE;
    return f(DEV(dev_u)->dev, &info, &cb) == VK_SUCCESS ? (uint64_t)(uintptr_t)cb : 0;
}
int wlood_vk_begin_cb(uint64_t cb) {
    if (!cb) return -1;
    typeof(&vkBeginCommandBuffer) f = CORE(vkBeginCommandBuffer);
    if (!f) return -1;
    VkCommandBufferBeginInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    return (int)f(HANDLE(cb), &info);
}
int wlood_vk_end_cb(uint64_t cb) {
    if (!cb) return -1;
    typeof(&vkEndCommandBuffer) f = CORE(vkEndCommandBuffer);
    return f ? (int)f(HANDLE(cb)) : -1;
}
int wlood_vk_reset_cb(uint64_t cb) {
    if (!cb) return -1;
    typeof(&vkResetCommandBuffer) f = CORE(vkResetCommandBuffer);
    return f ? (int)f(HANDLE(cb), 0) : -1;
}
uint64_t wlood_vk_create_semaphore(uint64_t dev_u, int timeline, int exportable) {
    if (!dev_u) return 0;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkCreateSemaphore) f = CORE(vkCreateSemaphore);
    if (!f) return 0;
    VkSemaphoreTypeCreateInfoKHR tinfo = {0};
    tinfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO_KHR;
    tinfo.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE_KHR; tinfo.initialValue = 0;
    VkExportSemaphoreCreateInfoKHR einfo = {0};
    einfo.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO_KHR;
    einfo.handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
    VkSemaphoreCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    void *next = NULL;
    if (timeline) { tinfo.pNext = next; next = &tinfo; }
    if (exportable) { einfo.pNext = next; next = &einfo; }
    info.pNext = next;
    VkSemaphore sem = VK_NULL_HANDLE;
    return f(d->dev, &info, NULL, &sem) == VK_SUCCESS ? (uint64_t)(uintptr_t)sem : 0;
}
void wlood_vk_destroy_semaphore(uint64_t dev_u, uint64_t sem) {
    if (!dev_u || !sem) return;
    typeof(&vkDestroySemaphore) f = CORE(vkDestroySemaphore);
    if (f) f(DEV(dev_u)->dev, HANDLE(sem), NULL);
}
int wlood_vk_semaphore_counter(uint64_t dev_u, uint64_t sem, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !sem || !out || out_len < 1) return -1;
    struct devinfo *d = DEV(dev_u);
    if (!d->semCounter) return -2;
    return (int)d->semCounter(d->dev, HANDLE(sem), out);
}
int wlood_vk_wait_semaphore(uint64_t dev_u, uint64_t sem, uint64_t value) {
    if (!dev_u || !sem) return -1;
    struct devinfo *d = DEV(dev_u);
    if (!d->waitSems) return -2;
    VkSemaphoreWaitInfoKHR info = {0};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO_KHR;
    info.semaphoreCount = 1; info.pSemaphores = (VkSemaphore[]){ HANDLE(sem) };
    info.pValues = &value;
    return (int)d->waitSems(d->dev, &info, UINT64_MAX);
}
int wlood_vk_import_semaphore_fd(uint64_t dev_u, uint64_t sem, int fd) {
    if (!dev_u || !sem) return -1;
    struct devinfo *d = DEV(dev_u);
    if (!d->importSemFd) return -2;
    VkImportSemaphoreFdInfoKHR info = {0};
    info.sType = VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR;
    info.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
    info.flags = VK_SEMAPHORE_IMPORT_TEMPORARY_BIT;
    info.semaphore = HANDLE(sem); info.fd = fd;
    return (int)d->importSemFd(d->dev, &info);
}
int wlood_vk_export_semaphore_fd(uint64_t dev_u, uint64_t sem) {
    if (!dev_u || !sem) return -1;
    struct devinfo *d = DEV(dev_u);
    if (!d->getSemFd) return -1;
    VkSemaphoreGetFdInfoKHR info = {0};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR;
    info.semaphore = HANDLE(sem);
    info.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
    int fd = -1;
    return d->getSemFd(d->dev, &info, &fd) == VK_SUCCESS ? fd : -1;
}
static VkResult submit2_fallback(struct devinfo *d, uint32_t n_submit, VkSubmitInfo2KHR *subs) {
    (void)n_submit; (void)subs; (void)d;
    return VK_ERROR_FEATURE_NOT_PRESENT;
}
int wlood_vk_submit_one(uint64_t dev_u, uint64_t cb, uint64_t timeline_sem, uint64_t point, uint64_t wait_sem, uint64_t wait_value, uint64_t signal_sem) {
    if (!dev_u || !cb) return -1;
    struct devinfo *d = DEV(dev_u);
    if (d->queueSubmit2) {
        VkCommandBufferSubmitInfoKHR cbi = {0};
        cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO_KHR; cbi.commandBuffer = HANDLE(cb);
        VkSemaphoreSubmitInfoKHR sig[2] = {0}; uint32_t nsig = 0;
        if (timeline_sem) { sig[nsig].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR; sig[nsig].semaphore = HANDLE(timeline_sem); sig[nsig].value = point; sig[nsig].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT_KHR; nsig++; }
        if (signal_sem) { sig[nsig].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR; sig[nsig].semaphore = HANDLE(signal_sem); sig[nsig].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT_KHR; nsig++; }
        VkSemaphoreSubmitInfoKHR wait = {0};
        VkSubmitInfo2KHR sub = {0};
        sub.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2_KHR;
        sub.commandBufferInfoCount = 1; sub.pCommandBufferInfos = &cbi;
        sub.signalSemaphoreInfoCount = nsig; sub.pSignalSemaphoreInfos = sig;
        if (wait_sem) {
            wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR;
            wait.semaphore = HANDLE(wait_sem); wait.value = wait_value;
            wait.stageMask = wait_value ? VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT_KHR : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
            sub.waitSemaphoreInfoCount = 1; sub.pWaitSemaphoreInfos = &wait;
        }
        return (int)d->queueSubmit2(d->queue, 1, &sub, VK_NULL_HANDLE);
    }
    /* classic vkQueueSubmit fallback (no timeline waits): waits use binary sem when value==0 */
    typeof(&vkQueueSubmit) f = CORE(vkQueueSubmit);
    if (!f) return -1;
    VkSemaphore waits[1]; VkPipelineStageFlags stages[1] = { VK_PIPELINE_STAGE_ALL_COMMANDS_BIT };
    VkSemaphore sigs[1]; uint32_t nsig = 0;
    VkSubmitInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    info.commandBufferCount = 1; info.pCommandBuffers = (VkCommandBuffer[]){ HANDLE(cb) };
    if (wait_sem && wait_value == 0) { waits[0] = HANDLE(wait_sem); info.waitSemaphoreCount = 1; info.pWaitSemaphores = waits; info.pWaitDstStageMask = stages; }
    if (signal_sem) { sigs[0] = HANDLE(signal_sem); nsig = 1; }
    else if (timeline_sem) { sigs[0] = HANDLE(timeline_sem); nsig = 1; }
    info.signalSemaphoreCount = nsig; info.pSignalSemaphores = sigs;
    return (int)f(d->queue, 1, &info, VK_NULL_HANDLE);
}
int wlood_vk_submit_two(uint64_t dev_u, uint64_t stage_cb, uint64_t stage_point, uint64_t stage_wait_value, uint64_t render_cb, uint64_t render_point, uint64_t timeline_sem, uint64_t render_signal_sem, const uint64_t *wait_sems, unsigned long wait_len) {
    if (!dev_u) return -1;
    struct devinfo *d = DEV(dev_u);
    if (!d->queueSubmit2) return (int)submit2_fallback(d, 0, NULL);
    VkSemaphoreSubmitInfoKHR waits[64];
    uint32_t nwaits = 0;
    for (unsigned long i = 0; i < wait_len && nwaits < 64; i++) if (wait_sems[i]) {
        waits[nwaits].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR;
        waits[nwaits].semaphore = HANDLE(wait_sems[i]);
        waits[nwaits].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT_KHR;
        nwaits++;
    }
    VkCommandBufferSubmitInfoKHR stage_cbi = {0};
    stage_cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO_KHR; stage_cbi.commandBuffer = HANDLE(stage_cb);
    VkSemaphoreSubmitInfoKHR stage_sig = {0};
    stage_sig.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR;
    stage_sig.semaphore = HANDLE(timeline_sem); stage_sig.value = stage_point;
    stage_sig.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT_KHR;
    VkSemaphoreSubmitInfoKHR stage_wait = {0};
    VkSubmitInfo2KHR stage_sub = {0};
    stage_sub.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2_KHR;
    stage_sub.commandBufferInfoCount = stage_cb ? 1 : 0; stage_sub.pCommandBufferInfos = &stage_cbi;
    if (stage_cb) { stage_sub.signalSemaphoreInfoCount = 1; stage_sub.pSignalSemaphoreInfos = &stage_sig; }
    if (stage_wait_value) {
        stage_wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR;
        stage_wait.semaphore = HANDLE(timeline_sem); stage_wait.value = stage_wait_value;
        stage_wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT_KHR;
        stage_sub.waitSemaphoreInfoCount = 1; stage_sub.pWaitSemaphoreInfos = &stage_wait;
    }
    VkCommandBufferSubmitInfoKHR render_cbi = {0};
    render_cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO_KHR; render_cbi.commandBuffer = HANDLE(render_cb);
    VkSemaphoreSubmitInfoKHR render_sig[2] = {0};
    render_sig[0].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR;
    render_sig[0].semaphore = HANDLE(timeline_sem); render_sig[0].value = render_point;
    render_sig[0].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT_KHR;
    uint32_t nsig = 1;
    if (render_signal_sem) {
        render_sig[1].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR;
        render_sig[1].semaphore = HANDLE(render_signal_sem);
        render_sig[1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT_KHR;
        nsig = 2;
    }
    VkSubmitInfo2KHR render_sub = {0};
    render_sub.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2_KHR;
    render_sub.waitSemaphoreInfoCount = nwaits; render_sub.pWaitSemaphoreInfos = waits;
    render_sub.commandBufferInfoCount = 1; render_sub.pCommandBufferInfos = &render_cbi;
    render_sub.signalSemaphoreInfoCount = nsig; render_sub.pSignalSemaphoreInfos = render_sig;
    VkSubmitInfo2KHR subs[2] = { stage_sub, render_sub };
    uint32_t nsubs = stage_cb ? 2 : 1;
    VkSubmitInfo2KHR *ptr = stage_cb ? subs : &render_sub;
    return (int)d->queueSubmit2(d->queue, nsubs, ptr, VK_NULL_HANDLE);
}
uint64_t wlood_vk_create_query_pool(uint64_t dev_u, int count) {
    if (!dev_u || count <= 0) return 0;
    typeof(&vkCreateQueryPool) f = CORE(vkCreateQueryPool);
    if (!f) return 0;
    VkQueryPoolCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP; info.queryCount = (uint32_t)count;
    VkQueryPool pool = VK_NULL_HANDLE;
    return f(DEV(dev_u)->dev, &info, NULL, &pool) == VK_SUCCESS ? (uint64_t)(uintptr_t)pool : 0;
}
void wlood_vk_destroy_query_pool(uint64_t dev_u, uint64_t pool) {
    if (!dev_u || !pool) return;
    typeof(&vkDestroyQueryPool) f = CORE(vkDestroyQueryPool);
    if (f) f(DEV(dev_u)->dev, HANDLE(pool), NULL);
}
int wlood_vk_query_results(uint64_t dev_u, uint64_t pool, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !pool || !out || out_len < 4) return -1;
    typeof(&vkGetQueryPoolResults) f = CORE(vkGetQueryPoolResults);
    if (!f) return -1;
    uint64_t data[4] = {0, 0, 0, 0};
    VkResult res = f(DEV(dev_u)->dev, HANDLE(pool), 0, 2, sizeof(data), data, 2 * sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    for (int i = 0; i < 4; i++) out[i] = data[i];
    return (int)res;
}

/* ---------- recording ---------- */
void wlood_vk_cmd_begin_renderpass(uint64_t cb, uint64_t rp, uint64_t fb, int w, int h, int clear) {
    if (!cb) return;
    typeof(&vkCmdBeginRenderPass) f = CORE(vkCmdBeginRenderPass);
    if (!f) return;
    VkClearValue zero = {0};
    VkRect2D rect = {0};
    rect.extent.width = (uint32_t)w; rect.extent.height = (uint32_t)h;
    VkRenderPassBeginInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    info.renderPass = HANDLE(rp); info.framebuffer = HANDLE(fb);
    info.renderArea = rect;
    info.clearValueCount = clear ? 1 : 0;
    info.pClearValues = clear ? &zero : NULL;
    f(HANDLE(cb), &info, VK_SUBPASS_CONTENTS_INLINE);
}
void wlood_vk_cmd_end_renderpass(uint64_t cb) {
    if (!cb) return;
    typeof(&vkCmdEndRenderPass) f = CORE(vkCmdEndRenderPass);
    if (f) f(HANDLE(cb));
}
void wlood_vk_cmd_next_subpass(uint64_t cb) {
    if (!cb) return;
    typeof(&vkCmdNextSubpass) f = CORE(vkCmdNextSubpass);
    if (f) f(HANDLE(cb), VK_SUBPASS_CONTENTS_INLINE);
}
void wlood_vk_cmd_bind_pipeline(uint64_t cb, uint64_t pipe) {
    if (!cb || !pipe) return;
    typeof(&vkCmdBindPipeline) f = CORE(vkCmdBindPipeline);
    if (f) f(HANDLE(cb), VK_PIPELINE_BIND_POINT_GRAPHICS, HANDLE(pipe));
}
void wlood_vk_cmd_push_constants(uint64_t cb, uint64_t layout, uint32_t stage, uint32_t offset, const float *data, unsigned long data_len) {
    if (!cb || !layout || !data) return;
    typeof(&vkCmdPushConstants) f = CORE(vkCmdPushConstants);
    if (f) f(HANDLE(cb), HANDLE(layout), (VkShaderStageFlags)stage, offset, (uint32_t)(data_len * 4), data);
}
void wlood_vk_cmd_bind_descriptor_sets(uint64_t cb, uint64_t layout, const uint64_t *sets, unsigned long sets_len) {
    if (!cb || !layout) return;
    typeof(&vkCmdBindDescriptorSets) f = CORE(vkCmdBindDescriptorSets);
    if (!f) return;
    VkDescriptorSet ss[8];
    uint32_t n = sets_len > 8 ? 8 : (uint32_t)sets_len;
    for (uint32_t i = 0; i < n; i++) ss[i] = HANDLE(sets[i]);
    f(HANDLE(cb), VK_PIPELINE_BIND_POINT_GRAPHICS, HANDLE(layout), 0, n, ss, 0, NULL);
}
void wlood_vk_cmd_bind_vertex_buffer(uint64_t cb, uint64_t buffer, uint64_t offset) {
    if (!cb || !buffer) return;
    typeof(&vkCmdBindVertexBuffers) f = CORE(vkCmdBindVertexBuffers);
    if (f) { VkBuffer b = HANDLE(buffer); f(HANDLE(cb), 0, 1, &b, &offset); }
}
void wlood_vk_cmd_draw(uint64_t cb, int verts, int instances) {
    if (!cb) return;
    typeof(&vkCmdDraw) f = CORE(vkCmdDraw);
    if (f) f(HANDLE(cb), (uint32_t)verts, (uint32_t)instances, 0, 0);
}
void wlood_vk_cmd_set_viewport_scissor(uint64_t cb, int w, int h) {
    if (!cb) return;
    typeof(&vkCmdSetViewport) fv = CORE(vkCmdSetViewport);
    typeof(&vkCmdSetScissor) fs = CORE(vkCmdSetScissor);
    VkViewport vp = {0};
    vp.width = (float)w; vp.height = (float)h; vp.maxDepth = 1.f;
    VkRect2D rect = {0};
    rect.extent.width = (uint32_t)w; rect.extent.height = (uint32_t)h;
    if (fv) fv(HANDLE(cb), 0, 1, &vp);
    if (fs) fs(HANDLE(cb), 0, 1, &rect);
}
void wlood_vk_cmd_clear_attachment(uint64_t cb, double r, double g, double b, double a, int x, int y, int w, int h) {
    if (!cb) return;
    typeof(&vkCmdClearAttachments) f = CORE(vkCmdClearAttachments);
    if (!f) return;
    VkClearAttachment att = {0};
    att.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; att.colorAttachment = 0;
    att.clearValue.color.float32[0] = (float)r; att.clearValue.color.float32[1] = (float)g;
    att.clearValue.color.float32[2] = (float)b; att.clearValue.color.float32[3] = (float)a;
    VkClearRect rect = {0};
    rect.rect.offset.x = x; rect.rect.offset.y = y;
    rect.rect.extent.width = (uint32_t)w; rect.rect.extent.height = (uint32_t)h;
    rect.layerCount = 1;
    f(HANDLE(cb), 1, &att, 1, &rect);
}
void wlood_vk_cmd_barrier_image(uint64_t cb, uint64_t img, uint32_t src_stage, uint32_t dst_stage, uint32_t src_q, uint32_t dst_q, int old_layout, int new_layout, uint32_t src_access, uint32_t dst_access) {
    if (!cb || !img) return;
    typeof(&vkCmdPipelineBarrier) f = CORE(vkCmdPipelineBarrier);
    if (!f) return;
    VkImageMemoryBarrier bar = {0};
    bar.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    bar.srcQueueFamilyIndex = src_q; bar.dstQueueFamilyIndex = dst_q;
    bar.image = HANDLE(img);
    bar.oldLayout = (VkImageLayout)old_layout; bar.newLayout = (VkImageLayout)new_layout;
    bar.srcAccessMask = src_access; bar.dstAccessMask = dst_access;
    bar.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    bar.subresourceRange.layerCount = 1; bar.subresourceRange.levelCount = 1;
    f(HANDLE(cb), src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &bar);
}
void wlood_vk_cmd_change_layout(uint64_t cb, uint64_t img, int old_layout, int new_layout, uint32_t src_stage, uint32_t src_access, uint32_t dst_stage, uint32_t dst_access) {
    wlood_vk_cmd_barrier_image(cb, img, src_stage, dst_stage, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, old_layout, new_layout, src_access, dst_access);
}
void wlood_vk_cmd_copy_buffer_to_image(uint64_t cb, uint64_t buf, uint64_t img, uint64_t buf_off, int img_x, int img_y, int w, int h, int row_length, int img_height) {
    if (!cb || !buf || !img) return;
    typeof(&vkCmdCopyBufferToImage) f = CORE(vkCmdCopyBufferToImage);
    if (!f) return;
    VkBufferImageCopy copy = {0};
    copy.bufferOffset = buf_off;
    copy.bufferRowLength = (uint32_t)row_length;
    copy.bufferImageHeight = (uint32_t)img_height;
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1;
    copy.imageOffset.x = img_x; copy.imageOffset.y = img_y;
    copy.imageExtent.width = (uint32_t)w; copy.imageExtent.height = (uint32_t)h; copy.imageExtent.depth = 1;
    f(HANDLE(cb), HANDLE(buf), HANDLE(img), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
}
void wlood_vk_cmd_copy_buffer_to_image_3d(uint64_t cb, uint64_t buf, uint64_t img, uint64_t buf_off, int extent) {
    if (!cb || !buf || !img) return;
    typeof(&vkCmdCopyBufferToImage) f = CORE(vkCmdCopyBufferToImage);
    if (!f) return;
    VkBufferImageCopy copy = {0};
    copy.bufferOffset = buf_off;
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1;
    copy.imageExtent.width = (uint32_t)extent; copy.imageExtent.height = (uint32_t)extent; copy.imageExtent.depth = (uint32_t)extent;
    f(HANDLE(cb), HANDLE(buf), HANDLE(img), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
}
void wlood_vk_cmd_copy_image(uint64_t cb, uint64_t src, uint64_t dst, int src_x, int src_y, int w, int h) {
    if (!cb || !src || !dst) return;
    typeof(&vkCmdCopyImage) f = CORE(vkCmdCopyImage);
    if (!f) return;
    VkImageCopy region = {0};
    region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.srcSubresource.layerCount = 1;
    region.srcOffset.x = src_x; region.srcOffset.y = src_y;
    region.extent.width = (uint32_t)w; region.extent.height = (uint32_t)h; region.extent.depth = 1;
    region.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.dstSubresource.layerCount = 1;
    f(HANDLE(cb), HANDLE(src), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, HANDLE(dst), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}
void wlood_vk_cmd_blit_image(uint64_t cb, uint64_t src, uint64_t dst, int src_x, int src_y, int w, int h) {
    if (!cb || !src || !dst) return;
    typeof(&vkCmdBlitImage) f = CORE(vkCmdBlitImage);
    if (!f) return;
    VkImageBlit region = {0};
    region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.srcSubresource.layerCount = 1;
    region.srcOffsets[0].x = src_x; region.srcOffsets[0].y = src_y;
    region.srcOffsets[1].x = src_x + w; region.srcOffsets[1].y = src_y + h; region.srcOffsets[1].z = 1;
    region.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.dstSubresource.layerCount = 1;
    region.dstOffsets[1].x = w; region.dstOffsets[1].y = h; region.dstOffsets[1].z = 1;
    f(HANDLE(cb), HANDLE(src), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, HANDLE(dst), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_NEAREST);
}
void wlood_vk_cmd_write_timestamp(uint64_t cb, uint32_t stage, uint64_t pool, int query) {
    if (!cb || !pool) return;
    typeof(&vkCmdWriteTimestamp) f = CORE(vkCmdWriteTimestamp);
    if (f) f(HANDLE(cb), (VkPipelineStageFlagBits)stage, HANDLE(pool), (uint32_t)query);
}
void wlood_vk_cmd_reset_query_pool(uint64_t cb, uint64_t pool, int first, int count) {
    if (!cb || !pool) return;
    typeof(&vkCmdResetQueryPool) f = CORE(vkCmdResetQueryPool);
    if (f) f(HANDLE(cb), HANDLE(pool), (uint32_t)first, (uint32_t)count);
}

/* ---------- images / views / framebuffers / memory ---------- */
uint64_t wlood_vk_create_image_view(uint64_t dev_u, uint64_t img, int fmt, int is3d, int alpha_one, uint64_t conversion) {
    if (!dev_u || !img) return 0;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkCreateImageView) f = CORE(vkCreateImageView);
    if (!f) return 0;
    VkSamplerYcbcrConversionInfo conv = {0};
    conv.sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO;
    conv.conversion = HANDLE(conversion);
    VkImageViewCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    info.image = HANDLE(img);
    info.viewType = is3d ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
    info.format = (VkFormat)fmt;
    info.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
    info.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
    info.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
    info.components.a = alpha_one ? VK_COMPONENT_SWIZZLE_ONE : VK_COMPONENT_SWIZZLE_IDENTITY;
    info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    info.subresourceRange.levelCount = 1; info.subresourceRange.layerCount = 1;
    if (conversion) info.pNext = &conv;
    VkImageView view = VK_NULL_HANDLE;
    return f(d->dev, &info, NULL, &view) == VK_SUCCESS ? (uint64_t)(uintptr_t)view : 0;
}
void wlood_vk_destroy_image_view(uint64_t dev_u, uint64_t view) {
    if (!dev_u || !view) return;
    typeof(&vkDestroyImageView) f = CORE(vkDestroyImageView);
    if (f) f(DEV(dev_u)->dev, HANDLE(view), NULL);
}
uint64_t wlood_vk_create_framebuffer(uint64_t dev_u, uint64_t rp, const uint64_t *views, unsigned long views_len, int w, int h) {
    if (!dev_u || !rp || !views || views_len == 0) return 0;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkCreateFramebuffer) f = CORE(vkCreateFramebuffer);
    if (!f) return 0;
    VkImageView atts[4];
    uint32_t n = views_len > 4 ? 4 : (uint32_t)views_len;
    for (uint32_t i = 0; i < n; i++) atts[i] = HANDLE(views[i]);
    VkFramebufferCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    info.renderPass = HANDLE(rp); info.attachmentCount = n; info.pAttachments = atts;
    info.width = (uint32_t)w; info.height = (uint32_t)h; info.layers = 1;
    VkFramebuffer fb = VK_NULL_HANDLE;
    return f(d->dev, &info, NULL, &fb) == VK_SUCCESS ? (uint64_t)(uintptr_t)fb : 0;
}
void wlood_vk_destroy_framebuffer(uint64_t dev_u, uint64_t fb) {
    if (!dev_u || !fb) return;
    typeof(&vkDestroyFramebuffer) f = CORE(vkDestroyFramebuffer);
    if (f) f(DEV(dev_u)->dev, HANDLE(fb), NULL);
}
uint64_t wlood_vk_create_image(uint64_t dev_u, int fmt, uint32_t w, uint32_t h, uint32_t usage, int tiling, int mutable_srgb, int srgb_fmt, int is3d, int disjoint) {
    if (!dev_u) return 0;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkCreateImage) f = CORE(vkCreateImage);
    if (!f) return 0;
    VkFormat viewfmts[2] = { (VkFormat)fmt, (VkFormat)srgb_fmt };
    VkImageFormatListCreateInfoKHR listi = {0};
    listi.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR;
    listi.pViewFormats = viewfmts; listi.viewFormatCount = 2;
    VkImageCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = is3d ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    info.format = (VkFormat)fmt; info.mipLevels = 1; info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT; info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    info.extent.width = w; info.extent.height = h; info.extent.depth = is3d ? w : 1;
    info.tiling = (VkImageTiling)tiling; info.usage = usage;
    if (mutable_srgb) { info.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT; info.pNext = &listi; }
    if (disjoint) info.flags |= VK_IMAGE_CREATE_DISJOINT_BIT;
    VkImage img = VK_NULL_HANDLE;
    return f(d->dev, &info, NULL, &img) == VK_SUCCESS ? (uint64_t)(uintptr_t)img : 0;
}
void wlood_vk_destroy_image(uint64_t dev_u, uint64_t img) {
    if (!dev_u || !img) return;
    typeof(&vkDestroyImage) f = CORE(vkDestroyImage);
    if (f) f(DEV(dev_u)->dev, HANDLE(img), NULL);
}
int wlood_vk_image_alloc(uint64_t dev_u, uint64_t img, uint32_t memflags, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !img || !out || out_len < 2) return -1;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkGetImageMemoryRequirements) gr = CORE(vkGetImageMemoryRequirements);
    typeof(&vkAllocateMemory) al = CORE(vkAllocateMemory);
    if (!gr || !al) return -1;
    VkMemoryRequirements req = {0};
    gr(d->dev, HANDLE(img), &req);
    int mt = wlood_vk_find_mem_type(dev_u, memflags, req.memoryTypeBits);
    if (mt < 0) return -2;
    VkMemoryAllocateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    info.allocationSize = req.size; info.memoryTypeIndex = (uint32_t)mt;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkResult res = al(d->dev, &info, NULL, &mem);
    out[0] = (uint64_t)(uintptr_t)mem; out[1] = req.size;
    return (int)res;
}
int wlood_vk_bind_image_memory(uint64_t dev_u, uint64_t img, uint64_t mem) {
    if (!dev_u || !img || !mem) return -1;
    typeof(&vkBindImageMemory) f = CORE(vkBindImageMemory);
    return f ? (int)f(DEV(dev_u)->dev, HANDLE(img), HANDLE(mem), 0) : -1;
}
void wlood_vk_free_memory(uint64_t dev_u, uint64_t mem) {
    if (!dev_u || !mem) return;
    typeof(&vkFreeMemory) f = CORE(vkFreeMemory);
    if (f) f(DEV(dev_u)->dev, HANDLE(mem), NULL);
}
int wlood_vk_get_image_subresource_layout(uint64_t dev_u, uint64_t img, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !img || !out || out_len < 3) return -1;
    typeof(&vkGetImageSubresourceLayout) f = CORE(vkGetImageSubresourceLayout);
    if (!f) return -1;
    VkImageSubresource sub = {0};
    sub.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; sub.mipLevel = 0; sub.arrayLayer = 0;
    VkSubresourceLayout lay = {0};
    f(DEV(dev_u)->dev, HANDLE(img), &sub, &lay);
    out[0] = lay.offset; out[1] = lay.rowPitch; out[2] = lay.size;
    return 0;
}
int wlood_vk_memory_write(uint64_t dev_u, uint64_t mem, uint64_t offset, const unsigned char *data, unsigned long data_len) {
    if (!dev_u || !mem || !data) return -1;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkMapMemory) mp = CORE(vkMapMemory);
    typeof(&vkUnmapMemory) up = CORE(vkUnmapMemory);
    if (!mp || !up) return -1;
    void *p = NULL;
    if (mp(d->dev, HANDLE(mem), offset, data_len, 0, &p) != VK_SUCCESS) return -2;
    memcpy(p, data, data_len);
    up(d->dev, HANDLE(mem));
    return 0;
}
int wlood_vk_memory_write_f32(uint64_t dev_u, uint64_t mem, uint64_t offset, const float *data, unsigned long data_len) {
    if (!dev_u || !mem || !data) return -1;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkMapMemory) mp = CORE(vkMapMemory);
    typeof(&vkUnmapMemory) up = CORE(vkUnmapMemory);
    if (!mp || !up) return -1;
    void *p = NULL;
    if (mp(d->dev, HANDLE(mem), offset, data_len * 4, 0, &p) != VK_SUCCESS) return -2;
    memcpy(p, data, data_len * 4);
    up(d->dev, HANDLE(mem));
    return 0;
}
int wlood_vk_memory_read(uint64_t dev_u, uint64_t mem, uint64_t offset, unsigned char *out, unsigned long out_len) {
    if (!dev_u || !mem || !out) return -1;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkMapMemory) mp = CORE(vkMapMemory);
    typeof(&vkUnmapMemory) up = CORE(vkUnmapMemory);
    typeof(&vkInvalidateMappedMemoryRanges) inv = CORE(vkInvalidateMappedMemoryRanges);
    if (!mp || !up) return -1;
    void *p = NULL;
    if (mp(d->dev, HANDLE(mem), offset, out_len, 0, &p) != VK_SUCCESS) return -2;
    if (inv) {
        VkMappedMemoryRange r = {0};
        r.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
        r.memory = HANDLE(mem); r.offset = offset; r.size = out_len;
        inv(d->dev, 1, &r);
    }
    memcpy(out, p, out_len);
    up(d->dev, HANDLE(mem));
    return 0;
}
int wlood_vk_stage_create(uint64_t dev_u, uint64_t size, uint64_t *out, unsigned long out_len) {
    if (!dev_u || !out || out_len < 2) return -1;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkCreateBuffer) cb = CORE(vkCreateBuffer);
    typeof(&vkGetBufferMemoryRequirements) gr = CORE(vkGetBufferMemoryRequirements);
    typeof(&vkAllocateMemory) al = CORE(vkAllocateMemory);
    typeof(&vkBindBufferMemory) bb = CORE(vkBindBufferMemory);
    if (!cb || !gr || !al || !bb) return -1;
    VkBufferCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = size;
    info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buf = VK_NULL_HANDLE;
    VkResult res = cb(d->dev, &info, NULL, &buf);
    if (res != VK_SUCCESS) return (int)res;
    VkMemoryRequirements req = {0};
    gr(d->dev, buf, &req);
    int mt = wlood_vk_find_mem_type(dev_u, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, req.memoryTypeBits);
    if (mt < 0) return -2;
    VkMemoryAllocateInfo ai = {0};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size; ai.memoryTypeIndex = (uint32_t)mt;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    res = al(d->dev, &ai, NULL, &mem);
    if (res != VK_SUCCESS) return (int)res;
    res = bb(d->dev, buf, mem, 0);
    if (res != VK_SUCCESS) return (int)res;
    out[0] = (uint64_t)(uintptr_t)buf; out[1] = (uint64_t)(uintptr_t)mem;
    return 0;
}
void wlood_vk_stage_destroy(uint64_t dev_u, uint64_t buf, uint64_t mem) {
    if (!dev_u) return;
    struct devinfo *d = DEV(dev_u);
    typeof(&vkDestroyBuffer) a = CORE(vkDestroyBuffer);
    typeof(&vkFreeMemory) b = CORE(vkFreeMemory);
    if (buf && a) a(d->dev, HANDLE(buf), NULL);
    if (mem && b) b(d->dev, HANDLE(mem), NULL);
}
static VkImageAspectFlagBits mem_plane_aspect(unsigned i) {
    switch (i) {
    case 0: return VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT;
    case 1: return VK_IMAGE_ASPECT_MEMORY_PLANE_1_BIT_EXT;
    case 2: return VK_IMAGE_ASPECT_MEMORY_PLANE_2_BIT_EXT;
    default: return VK_IMAGE_ASPECT_MEMORY_PLANE_3_BIT_EXT;
    }
}
uint64_t wlood_vk_import_dmabuf(uint64_t dev_u, int fmt, uint64_t modifier, int w, int h, int for_render, int mutable_srgb, int srgb_fmt, const int32_t *fds, unsigned long fds_len, const uint64_t *offsets, unsigned long offsets_len, const uint64_t *strides, unsigned long strides_len, uint64_t *mems, unsigned long mems_len, uint64_t *info, unsigned long info_len, int plane_count) {
    (void)fds_len; (void)offsets_len; (void)strides_len; (void)mems_len; (void)info_len;
    if (!dev_u || !fds) return 0;
    struct devinfo *d = DEV(dev_u);
    if (!d->getMemFdProps || !d->getImgMemReq2 || !d->bindImgMem2) return 0;
    if (plane_count > 4) plane_count = 4;
    if (plane_count <= 0) return 0;
    int disjoint = 0;
    if (plane_count > 1) {
        struct stat first;
        if (fstat(fds[0], &first) != 0) disjoint = 1;
        else for (int i = 1; i < plane_count && !disjoint; i++) {
            struct stat st;
            if (fstat(fds[i], &st) != 0 || st.st_ino != first.st_ino) disjoint = 1;
        }
    }
    VkFormat viewfmts[2] = { (VkFormat)fmt, (VkFormat)srgb_fmt };
    VkImageFormatListCreateInfoKHR listi = {0};
    listi.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR;
    listi.pViewFormats = viewfmts; listi.viewFormatCount = 2;
    VkSubresourceLayout layouts[4];
    for (int i = 0; i < plane_count; i++) {
        memset(&layouts[i], 0, sizeof(layouts[i]));
        layouts[i].offset = offsets[i]; layouts[i].rowPitch = strides[i];
    }
    VkImageDrmFormatModifierExplicitCreateInfoEXT modinfo = {0};
    modinfo.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT;
    modinfo.drmFormatModifierPlaneCount = (uint32_t)plane_count;
    modinfo.drmFormatModifier = modifier;
    modinfo.pPlaneLayouts = layouts;
    if (mutable_srgb) modinfo.pNext = &listi;
    VkExternalMemoryImageCreateInfo eimg = {0};
    eimg.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    eimg.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    eimg.pNext = &modinfo;
    VkImageCreateInfo imginfo = {0};
    imginfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imginfo.imageType = VK_IMAGE_TYPE_2D; imginfo.format = (VkFormat)fmt;
    imginfo.mipLevels = 1; imginfo.arrayLayers = 1;
    imginfo.samples = VK_SAMPLE_COUNT_1_BIT; imginfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imginfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imginfo.extent.width = (uint32_t)w; imginfo.extent.height = (uint32_t)h; imginfo.extent.depth = 1;
    imginfo.usage = for_render ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    imginfo.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    imginfo.pNext = &eimg;
    if (disjoint) imginfo.flags |= VK_IMAGE_CREATE_DISJOINT_BIT;
    if (mutable_srgb) imginfo.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    typeof(&vkCreateImage) ci = CORE(vkCreateImage);
    typeof(&vkDestroyImage) di = CORE(vkDestroyImage);
    typeof(&vkAllocateMemory) al = CORE(vkAllocateMemory);
    typeof(&vkFreeMemory) fm = CORE(vkFreeMemory);
    if (!ci || !al) return 0;
    VkImage image = VK_NULL_HANDLE;
    if (ci(d->dev, &imginfo, NULL, &image) != VK_SUCCESS) return 0;
    unsigned mem_count = disjoint ? (unsigned)plane_count : 1u;
    VkBindImageMemoryInfo bindi[4]; VkBindImagePlaneMemoryInfo planei[4];
    uint32_t n_mems = 0;
    for (unsigned i = 0; i < mem_count; i++) {
        VkMemoryFdPropertiesKHR fdp = {0};
        fdp.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR;
        if (d->getMemFdProps(d->dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fds[i], &fdp) != VK_SUCCESS) goto fail;
        VkImagePlaneMemoryRequirementsInfo planeri = {0};
        planeri.sType = VK_STRUCTURE_TYPE_IMAGE_PLANE_MEMORY_REQUIREMENTS_INFO;
        planeri.planeAspect = mem_plane_aspect(i);
        VkImageMemoryRequirementsInfo2 memri = {0};
        memri.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2;
        memri.image = image;
        if (disjoint) memri.pNext = &planeri;
        VkMemoryRequirements2 memr = {0};
        memr.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2;
        d->getImgMemReq2(d->dev, &memri, &memr);
        int mem = wlood_vk_find_mem_type(dev_u, 0, memr.memoryRequirements.memoryTypeBits & fdp.memoryTypeBits);
        if (mem < 0) goto fail;
        int dfd = fcntl(fds[i], F_DUPFD_CLOEXEC, 0);
        if (dfd < 0) goto fail;
        VkImportMemoryFdInfoKHR importi = {0};
        importi.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR;
        importi.fd = dfd; importi.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        VkMemoryDedicatedAllocateInfo dedi = {0};
        dedi.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO; dedi.image = image;
        importi.pNext = &dedi;
        VkMemoryAllocateInfo ai = {0};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = memr.memoryRequirements.size;
        ai.memoryTypeIndex = (uint32_t)mem; ai.pNext = &importi;
        VkDeviceMemory m = VK_NULL_HANDLE;
        if (al(d->dev, &ai, NULL, &m) != VK_SUCCESS) { close(dfd); goto fail; }
        mems[i] = (uint64_t)(uintptr_t)m;
        n_mems++;
        memset(&bindi[i], 0, sizeof(bindi[i]));
        bindi[i].sType = VK_STRUCTURE_TYPE_BIND_IMAGE_MEMORY_INFO;
        bindi[i].image = image; bindi[i].memory = m; bindi[i].memoryOffset = 0;
        if (disjoint) {
            memset(&planei[i], 0, sizeof(planei[i]));
            planei[i].sType = VK_STRUCTURE_TYPE_BIND_IMAGE_PLANE_MEMORY_INFO;
            planei[i].planeAspect = planeri.planeAspect;
            bindi[i].pNext = &planei[i];
        }
    }
    if (d->bindImgMem2(d->dev, mem_count, bindi) != VK_SUCCESS) goto fail;
    if (info && info_len >= 1) info[0] = n_mems;
    return (uint64_t)(uintptr_t)image;
fail:
    if (di) di(d->dev, image, NULL);
    for (uint32_t i = 0; i < n_mems; i++) { if (fm) fm(d->dev, HANDLE(mems[i]), NULL); mems[i] = 0; }
    if (info && info_len >= 1) info[0] = 0;
    return 0;
}
