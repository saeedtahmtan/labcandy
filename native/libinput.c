/* libinput shim for Blood: dlopen("libinput.so.0") and expose
 * per-event scalar getters (handles cross FFI as u64, 0=null).
 * Event types mirror libinput_event_type values:
 * 0 DEVICE_ADDED, 1 DEVICE_REMOVED, 2 KEYBOARD_KEY,
 * 3 POINTER_BUTTON, 4 POINTER_AXIS, 5 POINTER_MOTION,
 * 6 POINTER_MOTION_ABSOLUTE, 7 TOUCH_DOWN, 8 TOUCH_UP,
 * 9 TOUCH_MOTION, 10 TOUCH_FRAME, 11 TOUCH_CANCEL,
 * 12 TABLET_TOOL_AXIS, 13 TABLET_TOOL_PROXIMITY,
 * 14 TABLET_TOOL_TIP, 15 TABLET_TOOL_BUTTON,
 * 16 TABLET_PAD_BUTTON, 17 TABLET_PAD_STRIP, 18 TABLET_PAD_RING,
 * 19 SWITCH_TOGGLE.
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef void *(*create_context_fn)(void *, void *);
typedef void *(*udev_create_context_fn)(void *, void *, void *);
typedef int (*get_fd_fn)(void *);
typedef int (*dispatch_fn)(void *);
typedef void *(*next_event_fn)(void *);
typedef int (*event_type_fn)(void *);
typedef void *(*get_device_fn)(void *);
typedef void (*unref_fn)(void *);
typedef double (*get_double_fn)(void *);
typedef uint32_t (*get_u32_fn)(void *);
typedef int (*get_int_fn)(void *);
typedef const char *(*get_string_fn)(void *);
typedef void (*event_destroy_fn)(void *);
typedef int (*device_has_capability_fn)(void *, int);
typedef void *(*get_pointer_event_fn)(void *);
typedef void *(*get_keyboard_event_fn)(void *);
typedef void *(*get_touch_event_fn)(void *);
typedef void *(*get_tablet_tool_event_fn)(void *);
typedef void *(*get_tablet_pad_event_fn)(void *);
typedef void *(*get_switch_event_fn)(void *);
typedef int (*device_get_id_fn)(void *, char *, size_t);

static void *g_lib;
static create_context_fn p_create_context;
static udev_create_context_fn p_udev_create_context;
static get_fd_fn p_get_fd;
static dispatch_fn p_dispatch;
static next_event_fn p_next_event;
static event_type_fn p_event_type;
static get_device_fn p_get_device;
static unref_fn p_unref, p_lib_unref;
static event_destroy_fn p_event_destroy;
static device_has_capability_fn p_has_cap;
static get_pointer_event_fn p_get_pointer;
static get_keyboard_event_fn p_get_keyboard;
static get_touch_event_fn p_get_touch;
static get_tablet_tool_event_fn p_get_tablet_tool;
static get_tablet_pad_event_fn p_get_tablet_pad;
static get_switch_event_fn p_get_switch;
static get_string_fn p_device_name;
static device_get_id_fn p_device_id;
static get_double_fn p_ptr_dx, p_ptr_dy, p_ptr_abs_x, p_ptr_abs_y;
static get_double_fn p_ptr_axis_value, p_touch_x, p_touch_y;
static get_double_fn p_tablet_x, p_tablet_y, p_tablet_dx, p_tablet_dy;
static get_double_fn p_tablet_pressure, p_tablet_distance;
static get_double_fn p_tablet_tilt_x, p_tablet_tilt_y, p_tablet_rotation;
static get_double_fn p_tablet_slider;
static get_u32_fn p_event_u32_a, p_event_u32_b;
static get_int_fn p_event_int_a;

static int load_lib(void) {
    if (p_create_context) return 1;
    g_lib = dlopen("libinput.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!g_lib) return 0;
    p_create_context = (create_context_fn)dlsym(g_lib, "libinput_create_context");
    p_udev_create_context = (udev_create_context_fn)dlsym(g_lib, "libinput_udev_create_context");
    p_get_fd = (get_fd_fn)dlsym(g_lib, "libinput_get_fd");
    p_dispatch = (dispatch_fn)dlsym(g_lib, "libinput_dispatch");
    p_next_event = (next_event_fn)dlsym(g_lib, "libinput_next_event");
    p_event_type = (event_type_fn)dlsym(g_lib, "libinput_event_get_type");
    p_get_device = (get_device_fn)dlsym(g_lib, "libinput_event_get_device");
    p_unref = (unref_fn)dlsym(g_lib, "libinput_unref");
    p_lib_unref = (unref_fn)dlsym(g_lib, "libinput_unref");
    p_event_destroy = (event_destroy_fn)dlsym(g_lib, "libinput_event_destroy");
    p_has_cap = (device_has_capability_fn)dlsym(g_lib, "libinput_device_has_capability");
    p_get_pointer = (get_pointer_event_fn)dlsym(g_lib, "libinput_event_get_pointer_event");
    p_get_keyboard = (get_keyboard_event_fn)dlsym(g_lib, "libinput_event_get_keyboard_event");
    p_get_touch = (get_touch_event_fn)dlsym(g_lib, "libinput_event_get_touch_event");
    p_get_tablet_tool = (get_tablet_tool_event_fn)dlsym(g_lib, "libinput_event_get_tablet_tool_event");
    p_get_tablet_pad = (get_tablet_pad_event_fn)dlsym(g_lib, "libinput_event_get_tablet_pad_event");
    p_get_switch = (get_switch_event_fn)dlsym(g_lib, "libinput_event_get_switch_event");
    p_device_name = (get_string_fn)dlsym(g_lib, "libinput_device_get_name");
    p_device_id = (device_get_id_fn)dlsym(g_lib, "libinput_device_get_id");
    p_ptr_dx = (get_double_fn)dlsym(g_lib, "libinput_event_pointer_get_dx");
    p_ptr_dy = (get_double_fn)dlsym(g_lib, "libinput_event_pointer_get_dy");
    p_ptr_abs_x = (get_double_fn)dlsym(g_lib, "libinput_event_pointer_get_absolute_x");
    p_ptr_abs_y = (get_double_fn)dlsym(g_lib, "libinput_event_pointer_get_absolute_y");
    p_ptr_axis_value = (get_double_fn)dlsym(g_lib, "libinput_event_pointer_get_axis_value");
    p_touch_x = (get_double_fn)dlsym(g_lib, "libinput_event_touch_get_x");
    p_touch_y = (get_double_fn)dlsym(g_lib, "libinput_event_touch_get_y");
    p_tablet_x = (get_double_fn)dlsym(g_lib, "libinput_event_tablet_tool_get_x");
    p_tablet_y = (get_double_fn)dlsym(g_lib, "libinput_event_tablet_tool_get_y");
    p_tablet_dx = (get_double_fn)dlsym(g_lib, "libinput_event_tablet_tool_get_dx");
    p_tablet_dy = (get_double_fn)dlsym(g_lib, "libinput_event_tablet_tool_get_dy");
    p_tablet_pressure = (get_double_fn)dlsym(g_lib, "libinput_event_tablet_tool_get_pressure");
    p_tablet_distance = (get_double_fn)dlsym(g_lib, "libinput_event_tablet_tool_get_distance");
    p_tablet_tilt_x = (get_double_fn)dlsym(g_lib, "libinput_event_tablet_tool_get_tilt_x");
    p_tablet_tilt_y = (get_double_fn)dlsym(g_lib, "libinput_event_tablet_tool_get_tilt_y");
    p_tablet_rotation = (get_double_fn)dlsym(g_lib, "libinput_event_tablet_tool_get_rotation");
    p_tablet_slider = (get_double_fn)dlsym(g_lib, "libinput_event_tablet_tool_get_slider");
    return p_create_context && p_get_fd && p_dispatch && p_next_event;
}

unsigned long wlood_libinput_create_context(void) {
    if (!load_lib() || !p_create_context) return 0;
    void *ctx = p_create_context(NULL, NULL);
    return (unsigned long)(uintptr_t)ctx;
}
unsigned long wlood_libinput_udev_create_context(void) {
    if (!load_lib() || !p_udev_create_context) return 0;
    void *ctx = p_udev_create_context(NULL, NULL, NULL);
    return (unsigned long)(uintptr_t)ctx;
}
int wlood_libinput_get_fd(unsigned long ctx) {
    return (ctx && p_get_fd) ? p_get_fd((void *)(uintptr_t)ctx) : -1;
}
int wlood_libinput_dispatch(unsigned long ctx) {
    return (ctx && p_dispatch) ? p_dispatch((void *)(uintptr_t)ctx) : -1;
}
unsigned long wlood_libinput_next_event(unsigned long ctx) {
    if (!ctx || !p_next_event) return 0;
    return (unsigned long)(uintptr_t)p_next_event((void *)(uintptr_t)ctx);
}
void wlood_libinput_event_destroy(unsigned long ev) {
    if (ev && p_event_destroy) p_event_destroy((void *)(uintptr_t)ev);
}
void wlood_libinput_unref(unsigned long ctx) {
    if (ctx && p_lib_unref) p_lib_unref((void *)(uintptr_t)ctx);
}
int wlood_libinput_event_type(unsigned long ev) {
    return (ev && p_event_type) ? p_event_type((void *)(uintptr_t)ev) : -1;
}
unsigned long wlood_libinput_event_get_device(unsigned long ev) {
    if (!ev || !p_get_device) return 0;
    return (unsigned long)(uintptr_t)p_get_device((void *)(uintptr_t)ev);
}
int wlood_libinput_device_has_capability(unsigned long dev, int cap) {
    return (dev && p_has_cap) ? p_has_cap((void *)(uintptr_t)dev, cap) : 0;
}
long wlood_libinput_device_get_name(unsigned long dev, char *out, unsigned long cap) {
    if (!dev || !p_device_name) return -1;
    const char *s = p_device_name((void *)(uintptr_t)dev);
    if (!s) return -1;
    size_t len = strlen(s);
    if (len + 1 > cap) return -1;
    memcpy(out, s, len + 1);
    return (long)len;
}
long wlood_libinput_device_get_id(unsigned long dev, char *out, unsigned long cap) {
    if (!dev || !p_device_id) return -1;
    return p_device_id((void *)(uintptr_t)dev, out, cap);
}

/* sub-event accessors: kind 0 pointer, 1 keyboard, 2 touch, 3 tablet_tool, 4 tablet_pad, 5 switch */
static void *sub_event(unsigned long ev, int kind) {
    if (!ev) return NULL;
    switch (kind) {
    case 0: return p_get_pointer ? p_get_pointer((void *)(uintptr_t)ev) : NULL;
    case 1: return p_get_keyboard ? p_get_keyboard((void *)(uintptr_t)ev) : NULL;
    case 2: return p_get_touch ? p_get_touch((void *)(uintptr_t)ev) : NULL;
    case 3: return p_get_tablet_tool ? p_get_tablet_tool((void *)(uintptr_t)ev) : NULL;
    case 4: return p_get_tablet_pad ? p_get_tablet_pad((void *)(uintptr_t)ev) : NULL;
    case 5: return p_get_switch ? p_get_switch((void *)(uintptr_t)ev) : NULL;
    }
    return NULL;
}

double wlood_libinput_pointer_get_dx(unsigned long ev) {
    void *p = sub_event(ev, 0);
    return (p && p_ptr_dx) ? p_ptr_dx(p) : 0;
}
double wlood_libinput_pointer_get_dy(unsigned long ev) {
    void *p = sub_event(ev, 0);
    return (p && p_ptr_dy) ? p_ptr_dy(p) : 0;
}
double wlood_libinput_pointer_get_absolute_x(unsigned long ev) {
    void *p = sub_event(ev, 0);
    return (p && p_ptr_abs_x) ? p_ptr_abs_x(p) : 0;
}
double wlood_libinput_pointer_get_absolute_y(unsigned long ev) {
    void *p = sub_event(ev, 0);
    return (p && p_ptr_abs_y) ? p_ptr_abs_y(p) : 0;
}
double wlood_libinput_pointer_get_axis_value(unsigned long ev) {
    void *p = sub_event(ev, 0);
    return (p && p_ptr_axis_value) ? p_ptr_axis_value(p) : 0;
}
unsigned int wlood_libinput_generic_event_u32(unsigned long ev, int kind, int which) {
    (void)kind; (void)which; (void)ev;
    return 0;
}
uint32_t wlood_libinput_pointer_get_button(unsigned long ev) {
    void *p = sub_event(ev, 0);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_pointer_get_button");
    return fn ? fn(p) : 0;
}
uint32_t wlood_libinput_pointer_get_button_state(unsigned long ev) {
    void *p = sub_event(ev, 0);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_pointer_get_button_state");
    return fn ? fn(p) : 0;
}
uint32_t wlood_libinput_pointer_get_axis(unsigned long ev, int which) {
    void *p = sub_event(ev, 0);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_pointer_get_axis");
    return fn ? fn(p) : 0;
}
uint32_t wlood_libinput_event_time_msec(unsigned long ev) {
    static uint32_t (*fn)(void *);
    if (!fn && g_lib) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_get_time_msec");
    return (ev && fn) ? fn((void *)(uintptr_t)ev) : 0;
}
uint32_t wlood_libinput_keyboard_get_key(unsigned long ev) {
    void *p = sub_event(ev, 1);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_keyboard_get_key");
    return fn ? fn(p) : 0;
}
uint32_t wlood_libinput_keyboard_get_key_state(unsigned long ev) {
    void *p = sub_event(ev, 1);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_keyboard_get_key_state");
    return fn ? fn(p) : 0;
}
int32_t wlood_libinput_touch_get_slot(unsigned long ev) {
    void *p = sub_event(ev, 2);
    if (!p) return 0;
    static int32_t (*fn)(void *);
    if (!fn) fn = (int32_t (*)(void *))dlsym(g_lib, "libinput_event_touch_get_slot");
    return fn ? fn(p) : 0;
}
double wlood_libinput_touch_get_x(unsigned long ev) {
    void *p = sub_event(ev, 2);
    return (p && p_touch_x) ? p_touch_x(p) : 0;
}
double wlood_libinput_touch_get_y(unsigned long ev) {
    void *p = sub_event(ev, 2);
    return (p && p_touch_y) ? p_touch_y(p) : 0;
}
double wlood_libinput_tablet_tool_get_x(unsigned long ev) {
    void *p = sub_event(ev, 3);
    return (p && p_tablet_x) ? p_tablet_x(p) : 0;
}
double wlood_libinput_tablet_tool_get_y(unsigned long ev) {
    void *p = sub_event(ev, 3);
    return (p && p_tablet_y) ? p_tablet_y(p) : 0;
}
double wlood_libinput_tablet_tool_get_dx(unsigned long ev) {
    void *p = sub_event(ev, 3);
    return (p && p_tablet_dx) ? p_tablet_dx(p) : 0;
}
double wlood_libinput_tablet_tool_get_dy(unsigned long ev) {
    void *p = sub_event(ev, 3);
    return (p && p_tablet_dy) ? p_tablet_dy(p) : 0;
}
double wlood_libinput_tablet_tool_get_pressure(unsigned long ev) {
    void *p = sub_event(ev, 3);
    return (p && p_tablet_pressure) ? p_tablet_pressure(p) : 0;
}
double wlood_libinput_tablet_tool_get_distance(unsigned long ev) {
    void *p = sub_event(ev, 3);
    return (p && p_tablet_distance) ? p_tablet_distance(p) : 0;
}
double wlood_libinput_tablet_tool_get_tilt_x(unsigned long ev) {
    void *p = sub_event(ev, 3);
    return (p && p_tablet_tilt_x) ? p_tablet_tilt_x(p) : 0;
}
double wlood_libinput_tablet_tool_get_tilt_y(unsigned long ev) {
    void *p = sub_event(ev, 3);
    return (p && p_tablet_tilt_y) ? p_tablet_tilt_y(p) : 0;
}
double wlood_libinput_tablet_tool_get_rotation(unsigned long ev) {
    void *p = sub_event(ev, 3);
    return (p && p_tablet_rotation) ? p_tablet_rotation(p) : 0;
}
double wlood_libinput_tablet_tool_get_slider(unsigned long ev) {
    void *p = sub_event(ev, 3);
    return (p && p_tablet_slider) ? p_tablet_slider(p) : 0;
}
uint32_t wlood_libinput_tablet_tool_get_button(unsigned long ev) {
    void *p = sub_event(ev, 3);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_tablet_tool_get_button");
    return fn ? fn(p) : 0;
}
uint32_t wlood_libinput_tablet_tool_get_button_state(unsigned long ev) {
    void *p = sub_event(ev, 3);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_tablet_tool_get_button_state");
    return fn ? fn(p) : 0;
}
uint32_t wlood_libinput_tablet_pad_get_button(unsigned long ev) {
    void *p = sub_event(ev, 4);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_tablet_pad_get_button");
    return fn ? fn(p) : 0;
}
uint32_t wlood_libinput_tablet_pad_get_button_state(unsigned long ev) {
    void *p = sub_event(ev, 4);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_tablet_pad_get_button_state");
    return fn ? fn(p) : 0;
}

uint32_t wlood_libinput_switch_get_state(unsigned long ev) {
    void *p = sub_event(ev, 5);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_switch_get_switch_state");
    return fn ? fn(p) : 0;
}
double wlood_libinput_tablet_pad_get_ring_position(unsigned long ev) {
    void *p = sub_event(ev, 4);
    if (!p) return 0;
    static double (*fn)(void *);
    if (!fn) fn = (double (*)(void *))dlsym(g_lib, "libinput_event_tablet_pad_get_ring_position");
    return fn ? fn(p) : 0;
}
double wlood_libinput_tablet_pad_get_strip_position(unsigned long ev) {
    void *p = sub_event(ev, 4);
    if (!p) return 0;
    static double (*fn)(void *);
    if (!fn) fn = (double (*)(void *))dlsym(g_lib, "libinput_event_tablet_pad_get_strip_position");
    return fn ? fn(p) : 0;
}
uint32_t wlood_libinput_tablet_pad_get_ring_source(unsigned long ev) {
    void *p = sub_event(ev, 4);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_tablet_pad_get_ring_source");
    return fn ? fn(p) : 0;
}
uint32_t wlood_libinput_tablet_pad_get_strip_source(unsigned long ev) {
    void *p = sub_event(ev, 4);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_tablet_pad_get_strip_source");
    return fn ? fn(p) : 0;
}
uint32_t wlood_libinput_tablet_pad_get_mode_value(unsigned long ev) {
    void *p = sub_event(ev, 4);
    if (!p) return 0;
    static uint32_t (*fn)(void *);
    if (!fn) fn = (uint32_t (*)(void *))dlsym(g_lib, "libinput_event_tablet_pad_get_mode_value");
    return fn ? fn(p) : 0;
}
