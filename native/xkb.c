/* libxkbcommon shim for Blood: dlopen("libxkbcommon.so.0") and
 * resolve the handful of entry points wlr_keyboard needs.
 * Handles cross the FFI boundary as opaque pointers (u64).
 * All functions fail soft (0/NULL) when libxkbcommon is absent.
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef void *(*ctx_new_fn)(int);
typedef void *(*keymap_new_from_string_fn)(void *, const char *, size_t, int, int);
typedef void *(*state_new_fn)(void *);
typedef void (*unref_fn)(void *);
typedef int (*state_update_key_fn)(void *, uint32_t, int);
typedef int (*key_get_syms_fn)(void *, uint32_t, const uint32_t **);
typedef uint32_t (*serialize_mods_fn)(void *, int);
typedef void (*update_mask_fn)(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
typedef int (*led_active_fn)(void *, uint32_t);
typedef uint32_t (*map_led_get_index_fn)(void *, const char *);
typedef uint32_t (*map_mod_get_index_fn)(void *, const char *);
typedef char *(*keymap_get_as_string_fn)(void *, int);
typedef uint32_t (*keysym_from_name_fn)(const char *);
typedef void (*free_fn)(void *);

static void *g_lib;
static ctx_new_fn p_ctx_new;
static keymap_new_from_string_fn p_keymap_new_from_string;
static state_new_fn p_state_new;
static unref_fn p_keymap_unref, p_state_unref;
static state_update_key_fn p_update_key;
static key_get_syms_fn p_key_get_syms;
static serialize_mods_fn p_serialize_mods, p_serialize_layout;
static update_mask_fn p_update_mask;
static led_active_fn p_led_active;
static map_led_get_index_fn p_led_get_index;
static map_mod_get_index_fn p_mod_get_index;
static keymap_get_as_string_fn p_keymap_get_as_string;
static keysym_from_name_fn p_keysym_from_name;
static free_fn p_free;

static int load_lib(void) {
    if (p_ctx_new) return 1;
    g_lib = dlopen("libxkbcommon.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!g_lib) return 0;
    p_ctx_new = (ctx_new_fn)dlsym(g_lib, "xkb_context_new");
    p_keymap_new_from_string = (keymap_new_from_string_fn)dlsym(g_lib, "xkb_keymap_new_from_buffer");
    p_state_new = (state_new_fn)dlsym(g_lib, "xkb_state_new");
    p_keymap_unref = (unref_fn)dlsym(g_lib, "xkb_keymap_unref");
    p_state_unref = (unref_fn)dlsym(g_lib, "xkb_state_unref");
    p_update_key = (state_update_key_fn)dlsym(g_lib, "xkb_state_update_key");
    p_key_get_syms = (key_get_syms_fn)dlsym(g_lib, "xkb_state_key_get_syms");
    p_serialize_mods = (serialize_mods_fn)dlsym(g_lib, "xkb_state_serialize_mods");
    p_serialize_layout = (serialize_mods_fn)dlsym(g_lib, "xkb_state_serialize_layout");
    p_update_mask = (update_mask_fn)dlsym(g_lib, "xkb_state_update_mask");
    p_led_active = (led_active_fn)dlsym(g_lib, "xkb_state_led_index_is_active");
    p_led_get_index = (map_led_get_index_fn)dlsym(g_lib, "xkb_map_led_get_index");
    p_mod_get_index = (map_mod_get_index_fn)dlsym(g_lib, "xkb_map_mod_get_index");
    p_keymap_get_as_string = (keymap_get_as_string_fn)dlsym(g_lib, "xkb_keymap_get_as_string");
    p_keysym_from_name = (keysym_from_name_fn)dlsym(g_lib, "xkb_keysym_from_name");
    p_free = (free_fn)dlsym(g_lib, "free");
    return p_ctx_new && p_keymap_new_from_string && p_state_new;
}

unsigned long wlood_xkb_context_new(void) {
    if (!load_lib()) return 0;
    void *ctx = p_ctx_new(0);
    return (unsigned long)(uintptr_t)ctx;
}

unsigned long wlood_xkb_keymap_new_from_string(unsigned long ctx, const char *str, unsigned long len, int format) {
    if (!load_lib() || !ctx) return 0;
    /* xkbcommon needs a NUL-terminated copy when len given? It
     * copies internally using the length; pass through. */
    void *km = p_keymap_new_from_string((void *)(uintptr_t)ctx, str, (size_t)len, format, 0);
    return (unsigned long)(uintptr_t)km;
}

unsigned long wlood_xkb_state_new(unsigned long keymap) {
    if (!load_lib() || !keymap) return 0;
    void *st = p_state_new((void *)(uintptr_t)keymap);
    return (unsigned long)(uintptr_t)st;
}

void wlood_xkb_keymap_unref(unsigned long h) {
    if (h && p_keymap_unref) p_keymap_unref((void *)(uintptr_t)h);
}
void wlood_xkb_state_unref(unsigned long h) {
    if (h && p_state_unref) p_state_unref((void *)(uintptr_t)h);
}
void wlood_xkb_context_unref(unsigned long h) {
    /* xkb_context_unref resolved lazily same slot as unref fns */
    if (!load_lib() || !h) return;
    static unref_fn p_ctx_unref;
    if (!p_ctx_unref) p_ctx_unref = (unref_fn)dlsym(g_lib, "xkb_context_unref");
    if (p_ctx_unref) p_ctx_unref((void *)(uintptr_t)h);
}

int wlood_xkb_state_update_key(unsigned long state, unsigned int keycode, int dir) {
    if (!state || !p_update_key) return 0;
    return p_update_key((void *)(uintptr_t)state, keycode, dir);
}

int wlood_xkb_state_key_get_syms(unsigned long state, unsigned int keycode, unsigned int *out, int max) {
    if (!state || !p_key_get_syms) return 0;
    const uint32_t *syms = NULL;
    int n = p_key_get_syms((void *)(uintptr_t)state, keycode, &syms);
    if (n <= 0 || !syms) return 0;
    if (n > max) n = max;
    memcpy(out, syms, sizeof(uint32_t) * n);
    return n;
}

unsigned int wlood_xkb_state_serialize_mods(unsigned long state, int type) {
    if (!state || !p_serialize_mods) return 0;
    return p_serialize_mods((void *)(uintptr_t)state, type);
}
unsigned int wlood_xkb_state_serialize_layout(unsigned long state, int type) {
    if (!state || !p_serialize_layout) return 0;
    return p_serialize_layout((void *)(uintptr_t)state, type);
}

void wlood_xkb_state_update_mask(unsigned long state, unsigned int depressed, unsigned int latched, unsigned int locked, unsigned int depressed_layout, unsigned int latched_layout, unsigned int locked_layout, unsigned int group) {
    if (!state || !p_update_mask) return;
    p_update_mask((void *)(uintptr_t)state, depressed, latched, locked, depressed_layout, latched_layout, locked_layout, group);
}

int wlood_xkb_state_led_index_is_active(unsigned long state, unsigned int idx) {
    if (!state || !p_led_active) return 0;
    return p_led_active((void *)(uintptr_t)state, idx);
}

unsigned int wlood_xkb_map_led_get_index(unsigned long keymap, const char *name) {
    if (!keymap || !p_led_get_index) return 0xffffffffu;
    return p_led_get_index((void *)(uintptr_t)keymap, name);
}
unsigned int wlood_xkb_map_mod_get_index(unsigned long keymap, const char *name) {
    if (!keymap || !p_mod_get_index) return 0xffffffffu;
    return p_mod_get_index((void *)(uintptr_t)keymap, name);
}

/* Writes the keymap dump into out (caller buffer), returns length
 * or -1 on failure. The returned string is freed internally. */
long wlood_xkb_keymap_get_as_string(unsigned long keymap, char *out, unsigned long cap) {
    if (!keymap || !p_keymap_get_as_string) return -1;
    char *s = p_keymap_get_as_string((void *)(uintptr_t)keymap, 1);
    if (!s) return -1;
    size_t len = strlen(s);
    if (len + 1 > cap) { if (p_free) p_free(s); return -1; }
    memcpy(out, s, len + 1);
    if (p_free) p_free(s);
    return (long)len;
}

struct xkb_rule_names_shim {
    const char *rules, *model, *layout, *variant, *options;
};
typedef void *(*keymap_new_from_names_fn)(void *, const struct xkb_rule_names_shim *, int);

unsigned long wlood_xkb_keymap_new_from_names(unsigned long ctx, const char *rules, const char *model, const char *layout, const char *variant, const char *options) {
    if (!load_lib() || !ctx) return 0;
    static keymap_new_from_names_fn p_new_from_names;
    if (!p_new_from_names) p_new_from_names = (keymap_new_from_names_fn)dlsym(g_lib, "xkb_keymap_new_from_names");
    if (!p_new_from_names) return 0;
    struct xkb_rule_names_shim names = { rules, model, layout, variant, options };
    void *km = p_new_from_names((void *)(uintptr_t)ctx, &names, 0);
    return (unsigned long)(uintptr_t)km;
}

unsigned int wlood_xkb_keysym_from_name(const char *name) {
    if (!load_lib() || !p_keysym_from_name) return 0;
    return p_keysym_from_name(name);
}
