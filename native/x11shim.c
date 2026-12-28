/* X11/XCB shim for Blood: dlopen("libxcb.so.1") (+ shm/dri3/present/
 * render/xfixes/xinput, optional ewmh/icccm/xkb-x11) and resolve the
 * entry points wlroots backend/x11 uses. All functions fail soft
 * (0/-1) when a library/entry point is absent, so connect-failure is
 * a clean (false) result in Blood, never a crash.
 *
 * Connection handles cross as u64 (opaque wrapper struct*).
 * Event records: wlood_x11_poll_event fills a caller u32[>=32] slot
 * array (layout documented in util/x11.blood) from one
 * xcb_poll_for_event message and frees the original. */
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xcb/xcb.h>
#include <xcb/dri3.h>
#include <xcb/present.h>
#include <xcb/render.h>
#include <xcb/shm.h>
#include <xcb/xfixes.h>
#include <xcb/xinput.h>

typedef void *(*sym_fn)(void);

static void *g_xcb, *g_shm, *g_dri3, *g_present, *g_render, *g_xfixes, *g_xinput;
static void *g_ewmh, *g_icccm, *g_xkb, *g_xkbcommon_x11, *g_xkbcommon, *g_drm;

#define R(lib, name) ((sym_fn)dlsym(lib, name))

typedef xcb_connection_t *(*connect_fn)(const char *, int *);
typedef void (*disconnect_fn)(xcb_connection_t *);
typedef int (*has_error_fn)(xcb_connection_t *);
typedef int (*get_fd_fn)(xcb_connection_t *);
typedef const xcb_setup_t *(*get_setup_fn)(xcb_connection_t *);
typedef int (*flush_fn)(xcb_connection_t *);
typedef uint32_t (*generate_id_fn)(xcb_connection_t *);
typedef xcb_intern_atom_cookie_t (*intern_atom_fn)(xcb_connection_t *, uint8_t, uint16_t, const char *);
typedef xcb_intern_atom_reply_t *(*intern_reply_fn)(xcb_connection_t *, xcb_intern_atom_cookie_t, xcb_generic_error_t **);
typedef const xcb_query_extension_reply_t *(*get_ext_fn)(xcb_connection_t *, xcb_extension_t *);
typedef xcb_generic_event_t *(*poll_for_event_fn)(xcb_connection_t *);
typedef xcb_void_cookie_t (*request_check_fn)(xcb_connection_t *, xcb_void_cookie_t);
typedef xcb_generic_error_t *(*void_reply_fn)(xcb_connection_t *, xcb_void_cookie_t);

/* shm */
typedef xcb_shm_query_version_cookie_t (*shm_query_cookie_fn)(xcb_connection_t *);
typedef xcb_shm_query_version_reply_t *(*shm_query_reply_fn)(xcb_connection_t *, xcb_shm_query_version_cookie_t, xcb_generic_error_t **);
typedef void (*shm_attach_fd_fn)(xcb_connection_t *, xcb_shm_seg_t, int, uint8_t);
typedef void (*shm_detach_fn)(xcb_connection_t *, xcb_shm_seg_t);
typedef void (*shm_create_pixmap_fn)(xcb_connection_t *, xcb_pixmap_t, xcb_window_t, uint16_t, uint16_t, uint8_t, xcb_shm_seg_t, uint32_t);

/* dri3 */
typedef xcb_dri3_query_version_cookie_t (*dri3_query_cookie_fn)(xcb_connection_t *, uint32_t, uint32_t);
typedef xcb_dri3_query_version_reply_t *(*dri3_query_reply_fn)(xcb_connection_t *, xcb_dri3_query_version_cookie_t, xcb_generic_error_t **);
typedef xcb_dri3_open_cookie_t (*dri3_open_fn)(xcb_connection_t *, xcb_window_t, uint32_t);
typedef xcb_dri3_open_reply_t *(*dri3_open_reply_fn)(xcb_connection_t *, xcb_dri3_open_cookie_t, xcb_generic_error_t **);
typedef int *(*dri3_open_fds_fn)(xcb_connection_t *, xcb_dri3_open_reply_t *);
typedef xcb_dri3_get_supported_modifiers_cookie_t (*dri3_mods_cookie_fn)(xcb_connection_t *, xcb_window_t, uint8_t, uint8_t);
typedef xcb_dri3_get_supported_modifiers_reply_t *(*dri3_mods_reply_fn)(xcb_connection_t *, xcb_dri3_get_supported_modifiers_cookie_t, xcb_generic_error_t **);
typedef const uint64_t *(*dri3_mods_list_fn)(const xcb_dri3_get_supported_modifiers_reply_t *);
typedef int (*dri3_mods_len_fn)(const xcb_dri3_get_supported_modifiers_reply_t *);
typedef void (*dri3_pixmap_from_buffer_fn)(xcb_connection_t *, xcb_pixmap_t, xcb_window_t, uint32_t, uint16_t, uint16_t, uint32_t, uint8_t, uint8_t, int);
typedef void (*dri3_pixmap_from_buffers_fn)(xcb_connection_t *, xcb_pixmap_t, xcb_window_t, uint8_t, uint16_t, uint16_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint8_t, uint8_t, uint64_t, const int32_t *);

/* present */
typedef xcb_present_query_version_cookie_t (*present_query_cookie_fn)(xcb_connection_t *, uint32_t, uint32_t);
typedef xcb_present_query_version_reply_t *(*present_query_reply_fn)(xcb_connection_t *, xcb_present_query_version_cookie_t, xcb_generic_error_t **);
typedef void (*present_select_input_fn)(xcb_connection_t *, xcb_present_event_t, xcb_window_t, uint32_t);
typedef void (*present_pixmap_fn)(xcb_connection_t *, xcb_window_t, xcb_pixmap_t, uint32_t, xcb_xfixes_region_t, uint16_t, uint16_t, xcb_window_t, xcb_pixmap_t, xcb_pixmap_t, uint32_t, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, const xcb_present_notify_t *);
typedef void (*present_notify_msc_fn)(xcb_connection_t *, xcb_window_t, uint32_t, uint64_t, uint64_t, uint64_t);

/* render */
typedef xcb_render_query_pict_formats_cookie_t (*render_query_cookie_fn)(xcb_connection_t *);
typedef xcb_render_query_pict_formats_reply_t *(*render_query_reply_fn)(xcb_connection_t *, xcb_render_query_pict_formats_cookie_t, xcb_generic_error_t **);
typedef void (*render_create_picture_fn)(xcb_connection_t *, xcb_render_picture_t, xcb_pixmap_t, xcb_render_pictformat_t, uint32_t, const uint32_t *);
typedef void (*render_free_picture_fn)(xcb_connection_t *, xcb_render_picture_t);
typedef void (*render_create_cursor_fn)(xcb_connection_t *, xcb_cursor_t, xcb_render_picture_t, int16_t, int16_t);

/* xfixes */
typedef xcb_xfixes_query_version_cookie_t (*xfixes_query_cookie_fn)(xcb_connection_t *, uint32_t, uint32_t);
typedef xcb_xfixes_query_version_reply_t *(*xfixes_query_reply_fn)(xcb_connection_t *, xcb_xfixes_query_version_cookie_t, xcb_generic_error_t **);
typedef void (*xfixes_create_region_fn)(xcb_connection_t *, xcb_xfixes_region_t, uint32_t, const xcb_rectangle_t *);
typedef void (*xfixes_destroy_region_fn)(xcb_connection_t *, xcb_xfixes_region_t);

/* xinput */
typedef xcb_input_xi_query_version_cookie_t (*xi_query_cookie_fn)(xcb_connection_t *, uint16_t, uint16_t);
typedef xcb_input_xi_query_version_reply_t *(*xi_query_reply_fn)(xcb_connection_t *, xcb_input_xi_query_version_cookie_t, xcb_generic_error_t **);
typedef void (*xi_select_events_fn)(xcb_connection_t *, xcb_window_t, uint16_t, const xcb_input_event_mask_t *);

static connect_fn p_connect;
static disconnect_fn p_disconnect;
static has_error_fn p_has_error;
static get_fd_fn p_get_fd;
static get_setup_fn p_get_setup;
static flush_fn p_flush;
static generate_id_fn p_generate_id;
static intern_atom_fn p_intern_atom;
static intern_reply_fn p_intern_reply;
static get_ext_fn p_get_ext;
static poll_for_event_fn p_poll_for_event;
static shm_query_cookie_fn p_shm_query_cookie;
static shm_query_reply_fn p_shm_query_reply;
static shm_attach_fd_fn p_shm_attach_fd;
static shm_detach_fn p_shm_detach;
static shm_create_pixmap_fn p_shm_create_pixmap;
static dri3_query_cookie_fn p_dri3_query_cookie;
static dri3_query_reply_fn p_dri3_query_reply;
static dri3_open_fn p_dri3_open;
static dri3_open_reply_fn p_dri3_open_reply;
static dri3_open_fds_fn p_dri3_open_fds;
static dri3_mods_cookie_fn p_dri3_mods_cookie;
static dri3_mods_reply_fn p_dri3_mods_reply;
static dri3_mods_list_fn p_dri3_mods_list;
static dri3_mods_len_fn p_dri3_mods_len;
static dri3_pixmap_from_buffer_fn p_dri3_from_buffer;
static dri3_pixmap_from_buffers_fn p_dri3_from_buffers;
static present_query_cookie_fn p_present_query_cookie;
static present_query_reply_fn p_present_query_reply;
static present_select_input_fn p_present_select_input;
static present_pixmap_fn p_present_pixmap;
static present_notify_msc_fn p_present_notify_msc;
static render_query_cookie_fn p_render_query_cookie;
static render_query_reply_fn p_render_query_reply;
static render_create_picture_fn p_render_create_picture;
static render_free_picture_fn p_render_free_picture;
static render_create_cursor_fn p_render_create_cursor;
static xfixes_query_cookie_fn p_xfixes_query_cookie;
static xfixes_query_reply_fn p_xfixes_query_reply;
static xfixes_create_region_fn p_xfixes_create_region;
static xfixes_destroy_region_fn p_xfixes_destroy_region;
static xi_query_cookie_fn p_xi_query_cookie;
static xi_query_reply_fn p_xi_query_reply;
static xi_select_events_fn p_xi_select_events;

static int g_loaded;

static void *open_lib(const char *name) { return dlopen(name, RTLD_NOW | RTLD_LOCAL); }

static int load_libs(void) {
    if (g_loaded) return p_connect != NULL;
    g_loaded = 1;
    g_xcb = open_lib("libxcb.so.1");
    if (!g_xcb) return 0;
    g_shm = open_lib("libxcb-shm.so.0");
    g_dri3 = open_lib("libxcb-dri3.so.0");
    g_present = open_lib("libxcb-present.so.0");
    g_render = open_lib("libxcb-render.so.0");
    g_xfixes = open_lib("libxcb-xfixes.so.0");
    g_xinput = open_lib("libxcb-xinput.so.0");
    g_ewmh = open_lib("libxcb-ewmh.so.2"); /* optional, probed only */
    g_icccm = open_lib("libxcb-icccm.so.4"); /* optional, probed only */
    (void)g_ewmh; (void)g_icccm;
    p_connect = (connect_fn)R(g_xcb, "xcb_connect");
    p_disconnect = (disconnect_fn)R(g_xcb, "xcb_disconnect");
    p_has_error = (has_error_fn)R(g_xcb, "xcb_connection_has_error");
    p_get_fd = (get_fd_fn)R(g_xcb, "xcb_get_file_descriptor");
    p_get_setup = (get_setup_fn)R(g_xcb, "xcb_get_setup");
    p_flush = (flush_fn)R(g_xcb, "xcb_flush");
    p_generate_id = (generate_id_fn)R(g_xcb, "xcb_generate_id");
    p_intern_atom = (intern_atom_fn)R(g_xcb, "xcb_intern_atom");
    p_intern_reply = (intern_reply_fn)R(g_xcb, "xcb_intern_atom_reply");
    p_get_ext = (get_ext_fn)R(g_xcb, "xcb_get_extension_data");
    p_poll_for_event = (poll_for_event_fn)R(g_xcb, "xcb_poll_for_event");
    if (g_shm) {
        p_shm_query_cookie = (shm_query_cookie_fn)R(g_shm, "xcb_shm_query_version");
        p_shm_query_reply = (shm_query_reply_fn)R(g_shm, "xcb_shm_query_version_reply");
        p_shm_attach_fd = (shm_attach_fd_fn)R(g_shm, "xcb_shm_attach_fd");
        p_shm_detach = (shm_detach_fn)R(g_shm, "xcb_shm_detach");
        p_shm_create_pixmap = (shm_create_pixmap_fn)R(g_shm, "xcb_shm_create_pixmap");
    }
    if (g_dri3) {
        p_dri3_query_cookie = (dri3_query_cookie_fn)R(g_dri3, "xcb_dri3_query_version");
        p_dri3_query_reply = (dri3_query_reply_fn)R(g_dri3, "xcb_dri3_query_version_reply");
        p_dri3_open = (dri3_open_fn)R(g_dri3, "xcb_dri3_open");
        p_dri3_open_reply = (dri3_open_reply_fn)R(g_dri3, "xcb_dri3_open_reply");
        p_dri3_open_fds = (dri3_open_fds_fn)R(g_dri3, "xcb_dri3_open_reply_fds");
        p_dri3_mods_cookie = (dri3_mods_cookie_fn)R(g_dri3, "xcb_dri3_get_supported_modifiers");
        p_dri3_mods_reply = (dri3_mods_reply_fn)R(g_dri3, "xcb_dri3_get_supported_modifiers_reply");
        p_dri3_mods_list = (dri3_mods_list_fn)R(g_dri3, "xcb_dri3_get_supported_modifiers_screen_modifiers");
        p_dri3_mods_len = (dri3_mods_len_fn)R(g_dri3, "xcb_dri3_get_supported_modifiers_screen_modifiers_length");
        p_dri3_from_buffer = (dri3_pixmap_from_buffer_fn)R(g_dri3, "xcb_dri3_pixmap_from_buffer");
        p_dri3_from_buffers = (dri3_pixmap_from_buffers_fn)R(g_dri3, "xcb_dri3_pixmap_from_buffers");
    }
    if (g_present) {
        p_present_query_cookie = (present_query_cookie_fn)R(g_present, "xcb_present_query_version");
        p_present_query_reply = (present_query_reply_fn)R(g_present, "xcb_present_query_version_reply");
        p_present_select_input = (present_select_input_fn)R(g_present, "xcb_present_select_input");
        p_present_pixmap = (present_pixmap_fn)R(g_present, "xcb_present_pixmap");
        p_present_notify_msc = (present_notify_msc_fn)R(g_present, "xcb_present_notify_msc");
    }
    if (g_render) {
        p_render_query_cookie = (render_query_cookie_fn)R(g_render, "xcb_render_query_pict_formats");
        p_render_query_reply = (render_query_reply_fn)R(g_render, "xcb_render_query_pict_formats_reply");
        p_render_create_picture = (render_create_picture_fn)R(g_render, "xcb_render_create_picture");
        p_render_free_picture = (render_free_picture_fn)R(g_render, "xcb_render_free_picture");
        p_render_create_cursor = (render_create_cursor_fn)R(g_render, "xcb_render_create_cursor");
    }
    if (g_xfixes) {
        p_xfixes_query_cookie = (xfixes_query_cookie_fn)R(g_xfixes, "xcb_xfixes_query_version");
        p_xfixes_query_reply = (xfixes_query_reply_fn)R(g_xfixes, "xcb_xfixes_query_version_reply");
        p_xfixes_create_region = (xfixes_create_region_fn)R(g_xfixes, "xcb_xfixes_create_region");
        p_xfixes_destroy_region = (xfixes_destroy_region_fn)R(g_xfixes, "xcb_xfixes_destroy_region");
    }
    if (g_xinput) {
        p_xi_query_cookie = (xi_query_cookie_fn)R(g_xinput, "xcb_input_xi_query_version");
        p_xi_query_reply = (xi_query_reply_fn)R(g_xinput, "xcb_input_xi_query_version_reply");
        p_xi_select_events = (xi_select_events_fn)R(g_xinput, "xcb_input_xi_select_events");
    }
    return p_connect != NULL;
}

typedef struct {
    xcb_connection_t *conn;
    const xcb_setup_t *setup;
    xcb_screen_t *screen;
    uint32_t *depths;    /* depth values */
    uint32_t *visuals;   /* true-color visual per depth, 0 if none */
    int n_depths;
    uint64_t *dri3_mods; /* cache for last modifiers query */
    int n_mods;
    uint8_t xinput_opcode, present_opcode;
} Conn;

static Conn *as_conn(unsigned long h) { return (Conn *)(uintptr_t)h; }

/* Extension-descriptor objects live in each extension library;
 * resolve by dlsym so the shim needs no link-time libxcb-* deps. */
static xcb_extension_t *ext_desc(void *lib, const char *sym) {
    static int dummy;
    (void)dummy;
    if (!lib || !sym) return NULL;
    return (xcb_extension_t *)dlsym(lib, sym);
}
typedef const char *(*setup_vendor_fn)(const xcb_setup_t *);
typedef uint32_t (*setup_vendor_len_fn)(const xcb_setup_t *);
static uint32_t vendor_len_of(const xcb_setup_t *st) {
    static setup_vendor_len_fn p = NULL;
    if (!p && g_xcb) p = (setup_vendor_len_fn)R(g_xcb, "xcb_setup_vendor_length");
    return p ? p(st) : 0;
}
typedef xcb_screen_iterator_t (*roots_iter_fn)(const xcb_setup_t *);
typedef xcb_depth_iterator_t (*depths_iter_fn)(const xcb_screen_t *);
typedef void (*depth_next_fn)(xcb_depth_iterator_t *);
typedef xcb_visualtype_t *(*depth_visuals_fn)(const xcb_depth_t *);
typedef int (*depth_visuals_len_fn)(const xcb_depth_t *);
static roots_iter_fn p_roots_iter;
static depths_iter_fn p_depths_iter;
static depth_next_fn p_depth_next;
static depth_visuals_fn p_depth_visuals;
static depth_visuals_len_fn p_depth_visuals_len;
static const char *vendor_of(const xcb_setup_t *st) {
    static setup_vendor_fn p = NULL;
    if (!p && g_xcb) p = (setup_vendor_fn)R(g_xcb, "xcb_setup_vendor");
    return p ? p(st) : "";
}

int wlood_x11_available(void) { return load_libs() ? 1 : 0; }

static void resolve_iterators(void) {
    if (p_roots_iter || !g_xcb) return;
    p_roots_iter = (roots_iter_fn)R(g_xcb, "xcb_setup_roots_iterator");
    p_depths_iter = (depths_iter_fn)R(g_xcb, "xcb_screen_allowed_depths_iterator");
    p_depth_next = (depth_next_fn)R(g_xcb, "xcb_depth_next");
    p_depth_visuals = (depth_visuals_fn)R(g_xcb, "xcb_depth_visuals");
    p_depth_visuals_len = (depth_visuals_len_fn)R(g_xcb, "xcb_depth_visuals_length");
}

unsigned long wlood_x11_connect(const char *display) {
    if (!load_libs() || !p_connect) return 0;
    resolve_iterators();
    int err = 0;
    xcb_connection_t *c = p_connect(display, &err);
    if (!c || err != 0 || (p_has_error && p_has_error(c))) {
        if (c && p_disconnect) p_disconnect(c);
        return 0;
    }
    Conn *w = (Conn *)calloc(1, sizeof(Conn));
    if (!w) { if (p_disconnect) p_disconnect(c); return 0; }
    w->conn = c;
    w->setup = p_get_setup ? p_get_setup(c) : NULL;
    if (w->setup) {
        xcb_screen_iterator_t it;
        memset(&it, 0, sizeof(it));
        if (p_roots_iter) it = p_roots_iter(w->setup);
        w->screen = it.data;
        if (w->screen) {
            xcb_depth_iterator_t dit;
            memset(&dit, 0, sizeof(dit));
            if (p_depths_iter) dit = p_depths_iter(w->screen);
            int cap = 4, n = 0;
            w->depths = (uint32_t *)malloc(sizeof(uint32_t) * cap);
            w->visuals = (uint32_t *)calloc(cap, sizeof(uint32_t));
            while (dit.rem > 0) {
                if (n >= cap) {
                    cap *= 2;
                    w->depths = (uint32_t *)realloc(w->depths, sizeof(uint32_t) * cap);
                    w->visuals = (uint32_t *)realloc(w->visuals, sizeof(uint32_t) * cap);
                    memset(w->visuals + n, 0, sizeof(uint32_t) * (cap - n));
                }
                w->depths[n] = dit.data->depth;
                xcb_visualtype_t *vis = p_depth_visuals ? p_depth_visuals(dit.data) : NULL;
                int nv = p_depth_visuals_len ? p_depth_visuals_len(dit.data) : 0;
                uint32_t pick = 0;
                for (int i = 0; i < nv; i++) {
                    if (vis[i]._class == XCB_VISUAL_CLASS_TRUE_COLOR) { pick = vis[i].visual_id; break; }
                }
                w->visuals[n] = pick;
                n++;
                if (p_depth_next) p_depth_next(&dit); else break;
            }
            w->n_depths = n;
        }
    }
    if (p_get_ext) {
        const xcb_query_extension_reply_t *e;
        xcb_extension_t *xi_desc = ext_desc(g_xinput, "xcb_input_id");
        xcb_extension_t *pr_desc = ext_desc(g_present, "xcb_present_id");
        if (xi_desc) { e = p_get_ext(c, xi_desc); if (e && e->present) w->xinput_opcode = e->major_opcode; }
        if (pr_desc) { e = p_get_ext(c, pr_desc); if (e && e->present) w->present_opcode = e->major_opcode; }
    }
    return (unsigned long)(uintptr_t)w;
}

void wlood_x11_disconnect(unsigned long h) {
    Conn *w = as_conn(h);
    if (!w) return;
    if (p_disconnect && w->conn) p_disconnect(w->conn);
    free(w->depths); free(w->visuals); free(w->dri3_mods); free(w);
}
int wlood_x11_fd(unsigned long h) { Conn *w = as_conn(h); return (w && w->conn && p_get_fd) ? p_get_fd(w->conn) : -1; }
int wlood_x11_has_error(unsigned long h) { Conn *w = as_conn(h); return (w && w->conn && p_has_error) ? p_has_error(w->conn) : 1; }
int wlood_x11_flush(unsigned long h) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_flush) return 0;
    return p_flush(w->conn);
}
unsigned int wlood_x11_generate_id(unsigned long h) {
    Conn *w = as_conn(h);
    return (w && w->conn && p_generate_id) ? p_generate_id(w->conn) : 0;
}

int wlood_x11_screen_info(unsigned long h, uint32_t *out, unsigned long cap) {
    Conn *w = as_conn(h);
    if (!w || !w->setup || !w->screen || cap < 12) return 0;
    memset(out, 0, sizeof(uint32_t) * 12);
    out[0] = w->screen->root;
    out[1] = w->screen->width_in_pixels;
    out[2] = w->screen->height_in_pixels;
    out[3] = w->screen->root_visual;
    out[4] = w->screen->root_depth;
    out[5] = w->setup->protocol_major_version;
    out[6] = w->setup->protocol_minor_version;
    out[7] = (uint32_t)w->n_depths;
    out[8] = w->xinput_opcode;
    out[9] = w->present_opcode;
    out[10] = vendor_len_of(w->setup);
    out[11] = w->screen->min_installed_maps;
    return 1;
}
long wlood_x11_vendor(unsigned long h, char *out_buf, unsigned long cap) {
    Conn *w = as_conn(h);
    if (!w || !w->setup) return -1;
    uint32_t len = vendor_len_of(w->setup);
    if (len + 1 > cap) return -1;
    memcpy(out_buf, vendor_of(w->setup), len);
    out_buf[len] = 0;
    return (long)len;
}
int wlood_x11_depths(unsigned long h, uint32_t *depths, uint32_t *visuals, unsigned long cap) {
    Conn *w = as_conn(h);
    if (!w || !w->depths) return 0;
    int n = w->n_depths;
    if ((unsigned long)n > cap) n = (int)cap;
    for (int i = 0; i < n; i++) { depths[i] = w->depths[i]; visuals[i] = w->visuals[i]; }
    return w->n_depths;
}
unsigned int wlood_x11_intern_atom(unsigned long h, const char *name, int only_if_exists) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_intern_atom || !p_intern_reply || !name) return 0;
    xcb_intern_atom_cookie_t ck = p_intern_atom(w->conn, only_if_exists ? 1 : 0, (uint16_t)strlen(name), name);
    xcb_intern_atom_reply_t *r = p_intern_reply(w->conn, ck, NULL);
    if (!r) return 0;
    uint32_t a = r->atom;
    free(r);
    return a;
}
int wlood_x11_extension_opcode(unsigned long h, const char *name) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_get_ext || !name) return -1;
    xcb_extension_t *ext = NULL;
    if (strcmp(name, "DRI3") == 0) ext = ext_desc(g_dri3, "xcb_dri3_id");
    else if (strcmp(name, "SHM") == 0) ext = ext_desc(g_shm, "xcb_shm_id");
    else if (strcmp(name, "Present") == 0) ext = ext_desc(g_present, "xcb_present_id");
    else if (strcmp(name, "XFIXES") == 0) ext = ext_desc(g_xfixes, "xcb_xfixes_id");
    else if (strcmp(name, "XInputExtension") == 0) ext = ext_desc(g_xinput, "xcb_input_id");
    else if (strcmp(name, "RENDER") == 0) ext = ext_desc(g_render, "xcb_render_id");
    else return -1;
    if (!ext) return -1;
    const xcb_query_extension_reply_t *r = p_get_ext(w->conn, ext);
    if (!r || !r->present) return -1;
    return r->major_opcode;
}
/* kind: 0 dri3 1 shm 2 present 3 xfixes 4 xinput. Returns packed
 * (major<<16)|minor, or -1. For shm also encodes shared_pixmaps in
 * minor flag bit 31 of packed? Kept separate: see shm_shared_pixmaps. */
int wlood_x11_query_version(unsigned long h, int kind, int major, int minor) {
    Conn *w = as_conn(h);
    if (!w || !w->conn) return -1;
    if (kind == 0 && p_dri3_query_cookie && p_dri3_query_reply) {
        xcb_dri3_query_version_reply_t *r = p_dri3_query_reply(w->conn, p_dri3_query_cookie(w->conn, (uint32_t)major, (uint32_t)minor), NULL);
        if (!r) return -1;
        int v = (int)((r->major_version << 16) | (r->minor_version & 0xffff));
        free(r); return v;
    }
    if (kind == 1 && p_shm_query_cookie && p_shm_query_reply) {
        xcb_shm_query_version_reply_t *r = p_shm_query_reply(w->conn, p_shm_query_cookie(w->conn), NULL);
        if (!r) return -1;
        int v = (int)((r->major_version << 16) | (r->minor_version & 0xffff));
        free(r); return v;
    }
    if (kind == 2 && p_present_query_cookie && p_present_query_reply) {
        xcb_present_query_version_reply_t *r = p_present_query_reply(w->conn, p_present_query_cookie(w->conn, (uint32_t)major, (uint32_t)minor), NULL);
        if (!r) return -1;
        int v = (int)((r->major_version << 16) | (r->minor_version & 0xffff));
        free(r); return v;
    }
    if (kind == 3 && p_xfixes_query_cookie && p_xfixes_query_reply) {
        xcb_xfixes_query_version_reply_t *r = p_xfixes_query_reply(w->conn, p_xfixes_query_cookie(w->conn, (uint32_t)major, (uint32_t)minor), NULL);
        if (!r) return -1;
        int v = (int)((r->major_version << 16) | (r->minor_version & 0xffff));
        free(r); return v;
    }
    if (kind == 4 && p_xi_query_cookie && p_xi_query_reply) {
        xcb_input_xi_query_version_reply_t *r = p_xi_query_reply(w->conn, p_xi_query_cookie(w->conn, (uint16_t)major, (uint16_t)minor), NULL);
        if (!r) return -1;
        int v = (int)((r->major_version << 16) | (r->minor_version & 0xffff));
        free(r); return v;
    }
    return -1;
}
int wlood_x11_shm_shared_pixmaps(unsigned long h) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_shm_query_cookie || !p_shm_query_reply) return 0;
    xcb_shm_query_version_reply_t *r = p_shm_query_reply(w->conn, p_shm_query_cookie(w->conn), NULL);
    if (!r) return 0;
    int v = r->shared_pixmaps ? 1 : 0;
    free(r);
    return v;
}
int wlood_x11_render_argb32(unsigned long h) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_render_query_cookie || !p_render_query_reply) return 0;
    xcb_render_query_pict_formats_reply_t *r = p_render_query_reply(w->conn, p_render_query_cookie(w->conn), NULL);
    if (!r) return 0;
    typedef xcb_render_pictforminfo_t *(*fmts_fn)(const xcb_render_query_pict_formats_reply_t *);
    typedef int (*fmts_len_fn)(const xcb_render_query_pict_formats_reply_t *);
    static fmts_fn p_fmts = NULL;
    static fmts_len_fn p_fmts_len = NULL;
    if (!p_fmts && g_render) p_fmts = (fmts_fn)R(g_render, "xcb_render_query_pict_formats_formats");
    if (!p_fmts_len && g_render) p_fmts_len = (fmts_len_fn)R(g_render, "xcb_render_query_pict_formats_formats_length");
    if (!p_fmts || !p_fmts_len) { free(r); return 0; }
    xcb_render_pictforminfo_t *fmts = p_fmts(r);
    int n = p_fmts_len(r);
    uint32_t found = 0;
    for (int i = 0; i < n; i++) {
        /* XCB_PICT_STANDARD_ARGB_32: type direct, depth 32,
         * red 16/255, green 8/255, blue 0/255, alpha 24/255. */
        if (fmts[i].depth == 32 && fmts[i].type == XCB_RENDER_PICT_TYPE_DIRECT &&
            fmts[i].direct.red_shift == 16 && fmts[i].direct.red_mask == 255 &&
            fmts[i].direct.green_shift == 8 && fmts[i].direct.green_mask == 255 &&
            fmts[i].direct.blue_shift == 0 && fmts[i].direct.blue_mask == 255 &&
            fmts[i].direct.alpha_shift == 24 && fmts[i].direct.alpha_mask == 255) {
            found = fmts[i].id; break;
        }
    }
    free(r);
    return (int)found;
}

unsigned int wlood_x11_create_colormap(unsigned long h, unsigned int visual) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !w->screen || !p_generate_id) return 0;
    uint32_t cmap = p_generate_id(w->conn);
    /* xcb_create_colormap is in libxcb core */
    typedef void (*create_cmap_fn)(xcb_connection_t *, uint8_t, xcb_colormap_t, xcb_window_t, xcb_visualid_t);
    static create_cmap_fn p = NULL;
    if (!p && g_xcb) p = (create_cmap_fn)R(g_xcb, "xcb_create_colormap");
    if (!p) return 0;
    p(w->conn, XCB_COLORMAP_ALLOC_NONE, cmap, w->screen->root, visual);
    if (p_flush) p_flush(w->conn);
    return cmap;
}
unsigned int wlood_x11_create_gc(unsigned long h, unsigned int drawable) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_generate_id || !g_xcb) return 0;
    typedef void (*create_gc_fn)(xcb_connection_t *, xcb_gcontext_t, xcb_drawable_t, uint32_t, const uint32_t *);
    static create_gc_fn p = NULL;
    if (!p) p = (create_gc_fn)R(g_xcb, "xcb_create_gc");
    if (!p) return 0;
    uint32_t gc = p_generate_id(w->conn);
    p(w->conn, gc, drawable, 0, NULL);
    return gc;
}
void wlood_x11_free_gc(unsigned long h, unsigned int gc) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !g_xcb || !gc) return;
    typedef void (*free_gc_fn)(xcb_connection_t *, xcb_gcontext_t);
    static free_gc_fn p = NULL;
    if (!p) p = (free_gc_fn)R(g_xcb, "xcb_free_gc");
    if (p) p(w->conn, gc);
}
unsigned int wlood_x11_create_pixmap(unsigned long h, int depth, unsigned long w_, unsigned long h_, unsigned int root) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_generate_id || !g_xcb) return 0;
    typedef void (*create_pm_fn)(xcb_connection_t *, uint8_t, xcb_pixmap_t, xcb_drawable_t, uint16_t, uint16_t);
    static create_pm_fn p = NULL;
    if (!p) p = (create_pm_fn)R(g_xcb, "xcb_create_pixmap");
    if (!p) return 0;
    uint32_t pm = p_generate_id(w->conn);
    p(w->conn, (uint8_t)depth, pm, root ? root : w->screen->root, (uint16_t)w_, (uint16_t)h_);
    return pm;
}
void wlood_x11_free_pixmap(unsigned long h, unsigned int pm) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !g_xcb || !pm) return;
    typedef void (*free_pm_fn)(xcb_connection_t *, xcb_pixmap_t);
    static free_pm_fn p = NULL;
    if (!p) p = (free_pm_fn)R(g_xcb, "xcb_free_pixmap");
    if (p) p(w->conn, pm);
}
void wlood_x11_put_image(unsigned long h, unsigned int pixmap, unsigned int gc, int w_, int h_, int depth, const unsigned char *data, unsigned long len) {
    Conn *w = as_conn(h);
    (void)len;
    if (!w || !w->conn || !g_xcb || !data) return;
    typedef void (*put_image_fn)(xcb_connection_t *, uint8_t, xcb_drawable_t, xcb_gcontext_t, uint16_t, uint16_t, int16_t, int16_t, uint8_t, uint8_t, uint32_t, const void *);
    static put_image_fn p = NULL;
    if (!p) p = (put_image_fn)R(g_xcb, "xcb_put_image");
    if (!p) return;
    /* stride = w*bytes_per_pixel at depth; wlroots cursor path uses
     * tightly packed ARGB at depth 32 (4 bytes/px). */
    uint32_t n = (uint32_t)((depth >= 24 ? 4 : 1) * (uint32_t)w_ * (uint32_t)h_);
    p(w->conn, XCB_IMAGE_FORMAT_Z_PIXMAP, pixmap, gc, (uint16_t)w_, (uint16_t)h_, 0, 0, 0, (uint8_t)depth, n, data);
}
void wlood_x11_poly_fill_rect(unsigned long h, unsigned int pixmap, unsigned int gc) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !g_xcb) return;
    typedef void (*poly_fn)(xcb_connection_t *, xcb_drawable_t, xcb_gcontext_t, uint32_t, const xcb_rectangle_t *);
    static poly_fn p = NULL;
    if (!p) p = (poly_fn)R(g_xcb, "xcb_poly_fill_rectangle");
    if (!p) return;
    xcb_rectangle_t r; r.x = 0; r.y = 0; r.width = 1; r.height = 1;
    p(w->conn, pixmap, gc, 1, &r);
}
unsigned int wlood_x11_create_transparent_cursor(unsigned long h) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !w->screen) return 0;
    /* Mirrors backend.c: 1x1 blank pixmap filled via GC, cursor from it. */
    uint32_t blank = wlood_x11_create_pixmap(h, 1, 1, 1, w->screen->root);
    if (!blank) return 0;
    uint32_t gc = wlood_x11_create_gc(h, blank);
    if (gc) wlood_x11_poly_fill_rect(h, blank, gc);
    if (!p_generate_id || !g_xcb) return 0;
    typedef void (*create_cursor_fn)(xcb_connection_t *, xcb_cursor_t, xcb_pixmap_t, xcb_pixmap_t, uint16_t, uint16_t, uint16_t, uint16_t, uint16_t, uint16_t, uint16_t);
    static create_cursor_fn p = NULL;
    if (!p) p = (create_cursor_fn)R(g_xcb, "xcb_create_cursor");
    uint32_t cur = p_generate_id(w->conn);
    if (p) p(w->conn, cur, blank, blank, 0, 0, 0, 0, 0, 0, 0);
    if (gc) wlood_x11_free_gc(h, gc);
    wlood_x11_free_pixmap(h, blank);
    if (p_flush) p_flush(w->conn);
    return cur;
}
void wlood_x11_free_cursor(unsigned long h, unsigned int cur) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !g_xcb || !cur) return;
    typedef void (*free_cursor_fn)(xcb_connection_t *, xcb_cursor_t);
    static free_cursor_fn p = NULL;
    if (!p) p = (free_cursor_fn)R(g_xcb, "xcb_free_cursor");
    if (p) p(w->conn, cur);
}
unsigned int wlood_x11_create_window(unsigned long h, int depth, int x, int y, int width, int height, unsigned int visual, unsigned int colormap, unsigned int cursor) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !w->screen || !p_generate_id || !g_xcb) return 0;
    typedef void (*create_win_fn)(xcb_connection_t *, uint8_t, xcb_window_t, xcb_window_t, int16_t, int16_t, uint16_t, uint16_t, uint16_t, uint16_t, xcb_visualid_t, uint32_t, const uint32_t *);
    static create_win_fn p = NULL;
    if (!p) p = (create_win_fn)R(g_xcb, "xcb_create_window");
    if (!p) return 0;
    uint32_t mask = XCB_CW_BORDER_PIXEL | XCB_CW_EVENT_MASK | XCB_CW_COLORMAP | XCB_CW_CURSOR;
    uint32_t values[4];
    values[0] = 0;
    values[1] = XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_STRUCTURE_NOTIFY;
    values[2] = colormap;
    values[3] = cursor;
    uint32_t win = p_generate_id(w->conn);
    p(w->conn, (uint8_t)depth, win, w->screen->root, (int16_t)x, (int16_t)y, (uint16_t)width, (uint16_t)height, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, visual, mask, values);
    return win;
}
void wlood_x11_destroy_window(unsigned long h, unsigned int win) {
    Conn *w = as_conn(h); if (!w || !w->conn || !g_xcb || !win) return;
    typedef void (*fn)(xcb_connection_t *, xcb_window_t);
    static fn p = NULL; if (!p) p = (fn)R(g_xcb, "xcb_destroy_window");
    if (p) p(w->conn, win);
}
void wlood_x11_map_window(unsigned long h, unsigned int win) {
    Conn *w = as_conn(h); if (!w || !w->conn || !g_xcb || !win) return;
    typedef void (*fn)(xcb_connection_t *, xcb_window_t);
    static fn p = NULL; if (!p) p = (fn)R(g_xcb, "xcb_map_window");
    if (p) p(w->conn, win);
}
void wlood_x11_unmap_window(unsigned long h, unsigned int win) {
    Conn *w = as_conn(h); if (!w || !w->conn || !g_xcb || !win) return;
    typedef void (*fn)(xcb_connection_t *, xcb_window_t);
    static fn p = NULL; if (!p) p = (fn)R(g_xcb, "xcb_unmap_window");
    if (p) p(w->conn, win);
}
int wlood_x11_configure_window(unsigned long h, unsigned int win, int width, int height) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !g_xcb) return 0;
    typedef xcb_void_cookie_t (*fn)(xcb_connection_t *, xcb_window_t, uint32_t, const uint32_t *);
    static fn p = NULL; if (!p) p = (fn)R(g_xcb, "xcb_configure_window_checked");
    if (!p) return 0;
    uint32_t values[2]; values[0] = (uint32_t)width; values[1] = (uint32_t)height;
    xcb_void_cookie_t ck = p(w->conn, win, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, values);
    typedef xcb_generic_error_t *(*check_fn)(xcb_connection_t *, xcb_void_cookie_t);
    static check_fn pc = NULL; if (!pc) pc = (check_fn)R(g_xcb, "xcb_request_check");
    if (pc) {
        xcb_generic_error_t *e = pc(w->conn, ck);
        if (e) { free(e); return 0; }
    }
    return 1;
}
void wlood_x11_change_window_cursor(unsigned long h, unsigned int win, unsigned int cursor) {
    Conn *w = as_conn(h); if (!w || !w->conn || !g_xcb) return;
    typedef void (*fn)(xcb_connection_t *, xcb_window_t, uint32_t, const uint32_t *);
    static fn p = NULL; if (!p) p = (fn)R(g_xcb, "xcb_change_window_attributes");
    if (!p) return;
    uint32_t v[1]; v[0] = cursor;
    p(w->conn, win, XCB_CW_CURSOR, v);
}
void wlood_x11_change_property_u32(unsigned long h, unsigned int win, unsigned int atom, unsigned int type_atom, unsigned int value) {
    Conn *w = as_conn(h); if (!w || !w->conn || !g_xcb) return;
    typedef void (*fn)(xcb_connection_t *, uint8_t, xcb_window_t, xcb_atom_t, xcb_atom_t, uint8_t, uint32_t, const void *);
    static fn p = NULL; if (!p) p = (fn)R(g_xcb, "xcb_change_property");
    if (!p) return;
    uint32_t v = value;
    p(w->conn, XCB_PROP_MODE_REPLACE, win, atom, type_atom, 32, 1, &v);
}
void wlood_x11_change_property_bytes(unsigned long h, unsigned int win, unsigned int atom, unsigned int type_atom, const unsigned char *data, unsigned long len) {
    Conn *w = as_conn(h); if (!w || !w->conn || !g_xcb || !data) return;
    typedef void (*fn)(xcb_connection_t *, uint8_t, xcb_window_t, xcb_atom_t, xcb_atom_t, uint8_t, uint32_t, const void *);
    static fn p = NULL; if (!p) p = (fn)R(g_xcb, "xcb_change_property");
    if (!p) return;
    p(w->conn, XCB_PROP_MODE_REPLACE, win, atom, type_atom, 8, (uint32_t)len, data);
}
int wlood_x11_select_xinput(unsigned long h, unsigned int win) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_xi_select_events) return 0;
    struct { xcb_input_event_mask_t head; xcb_input_xi_event_mask_t mask; } m;
    memset(&m, 0, sizeof(m));
    m.head.deviceid = XCB_INPUT_DEVICE_ALL_MASTER;
    m.head.mask_len = 1;
    m.mask = XCB_INPUT_XI_EVENT_MASK_KEY_PRESS | XCB_INPUT_XI_EVENT_MASK_KEY_RELEASE |
             XCB_INPUT_XI_EVENT_MASK_BUTTON_PRESS | XCB_INPUT_XI_EVENT_MASK_BUTTON_RELEASE |
             XCB_INPUT_XI_EVENT_MASK_MOTION | XCB_INPUT_XI_EVENT_MASK_TOUCH_BEGIN |
             XCB_INPUT_XI_EVENT_MASK_TOUCH_END | XCB_INPUT_XI_EVENT_MASK_TOUCH_UPDATE;
    p_xi_select_events(w->conn, win, 1, &m.head);
    return 1;
}
int wlood_x11_present_select_input(unsigned long h, unsigned int event_id, unsigned int win, unsigned int mask) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_present_select_input) return 0;
    p_present_select_input(w->conn, event_id, win, mask);
    return 1;
}
unsigned int wlood_x11_xfixes_create_region(unsigned long h, const int *rects, unsigned long nrects) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_xfixes_create_region || !p_generate_id || nrects == 0) return 0;
    xcb_rectangle_t *arr = (xcb_rectangle_t *)malloc(sizeof(xcb_rectangle_t) * nrects);
    if (!arr) return 0;
    for (unsigned long i = 0; i < nrects; i++) {
        arr[i].x = (int16_t)rects[i * 4];
        arr[i].y = (int16_t)rects[i * 4 + 1];
        arr[i].width = (uint16_t)rects[i * 4 + 2];
        arr[i].height = (uint16_t)rects[i * 4 + 3];
    }
    uint32_t region = p_generate_id(w->conn);
    p_xfixes_create_region(w->conn, region, (uint32_t)nrects, arr);
    free(arr);
    return region;
}
void wlood_x11_xfixes_destroy_region(unsigned long h, unsigned int region) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_xfixes_destroy_region || !region) return;
    p_xfixes_destroy_region(w->conn, region);
}
void wlood_x11_present_pixmap(unsigned long h, unsigned int win, unsigned int pixmap, unsigned int serial, unsigned int region, unsigned long target_msc) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_present_pixmap) return;
    p_present_pixmap(w->conn, win, pixmap, serial, 0, region, 0, 0, XCB_NONE, XCB_NONE, XCB_NONE, 0, (uint64_t)target_msc, 0, 0, 0, NULL);
}
void wlood_x11_present_notify_msc(unsigned long h, unsigned int win, unsigned int serial, unsigned long target_msc) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_present_notify_msc) return;
    p_present_notify_msc(w->conn, win, serial, (uint64_t)target_msc, 0, 0);
}
unsigned int wlood_x11_render_create_picture(unsigned long h, unsigned int pixmap, unsigned int pictformat) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_render_create_picture || !p_generate_id) return 0;
    uint32_t pic = p_generate_id(w->conn);
    p_render_create_picture(w->conn, pic, pixmap, pictformat, 0, NULL);
    return pic;
}
void wlood_x11_render_free_picture(unsigned long h, unsigned int pic) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_render_free_picture || !pic) return;
    p_render_free_picture(w->conn, pic);
}
unsigned int wlood_x11_render_create_cursor(unsigned long h, unsigned int picture, int hotx, int hoty) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_render_create_cursor || !p_generate_id) return 0;
    uint32_t cur = p_generate_id(w->conn);
    p_render_create_cursor(w->conn, cur, picture, (int16_t)hotx, (int16_t)hoty);
    return cur;
}
unsigned int wlood_x11_shm_create_pixmap(unsigned long h, unsigned int win, int width, int height, int depth, int fd, long offset) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_shm_attach_fd || !p_shm_create_pixmap || !p_shm_detach || !p_generate_id || fd < 0) return 0;
    int dupfd = fcntl(fd, F_DUPFD_CLOEXEC, 0);
    if (dupfd < 0) return 0;
    uint32_t seg = p_generate_id(w->conn);
    p_shm_attach_fd(w->conn, seg, dupfd, 0);
    uint32_t pm = p_generate_id(w->conn);
    p_shm_create_pixmap(w->conn, pm, win, (uint16_t)width, (uint16_t)height, (uint8_t)depth, seg, (uint32_t)offset);
    p_shm_detach(w->conn, seg);
    return pm;
}
unsigned int wlood_x11_dri3_pixmap_from_buffers(unsigned long h, unsigned int win, int n_planes, int width, int height, int depth, int bpp, unsigned long modifier, const int *fds, const unsigned long *strides_offs) {
    /* strides_offs packs stride[i],offset[i] pairs (len 2*n_planes). */
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_generate_id) return 0;
    if (n_planes == 1 && p_dri3_from_buffer) {
        int dupfd = fcntl(fds[0], F_DUPFD_CLOEXEC, 0);
        if (dupfd < 0) return 0;
        uint32_t pm = p_generate_id(w->conn);
        uint32_t size = (uint32_t)((unsigned long)height * strides_offs[0]);
        p_dri3_from_buffer(w->conn, pm, win, size, (uint16_t)width, (uint16_t)height, (uint32_t)strides_offs[0], (uint8_t)depth, (uint8_t)bpp, dupfd);
        return pm;
    }
    if (!p_dri3_from_buffers || n_planes > 4) return 0;
    int dupfds[4]; uint32_t strides[4] = {0,0,0,0}, offs[4] = {0,0,0,0};
    for (int i = 0; i < n_planes; i++) {
        dupfds[i] = fcntl(fds[i], F_DUPFD_CLOEXEC, 0);
        if (dupfds[i] < 0) return 0;
        strides[i] = (uint32_t)strides_offs[i * 2];
        offs[i] = (uint32_t)strides_offs[i * 2 + 1];
    }
    uint32_t pm = p_generate_id(w->conn);
    p_dri3_from_buffers(w->conn, pm, win, (uint8_t)n_planes, (uint16_t)width, (uint16_t)height,
        strides[0], offs[0], strides[1], offs[1], strides[2], offs[2], strides[3], offs[3],
        (uint8_t)depth, (uint8_t)bpp, (uint64_t)modifier, dupfds);
    return pm;
}
int wlood_x11_dri3_open_fd(unsigned long h) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !w->screen || !p_dri3_open || !p_dri3_open_reply || !p_dri3_open_fds) return -1;
    xcb_dri3_open_reply_t *r = p_dri3_open_reply(w->conn, p_dri3_open(w->conn, w->screen->root, 0), NULL);
    if (!r) return -1;
    int *fds = p_dri3_open_fds(w->conn, r);
    if (!fds || r->nfd < 1) { free(r); return -1; }
    int fd = fds[0];
    free(r);
    int flags = fcntl(fd, F_GETFD);
    if (flags < 0) { close(fd); return -1; }
    if (fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) { close(fd); return -1; }
    /* Render-node fixup (drmGetNodeTypeFromFd) when libdrm present. */
    if (!g_drm) g_drm = open_lib("libdrm.so.2");
    if (g_drm) {
        typedef int (*node_type_fn)(int);
        typedef char *(*render_name_fn)(int);
        static node_type_fn p_type = NULL;
        static render_name_fn p_name = NULL;
        if (!p_type) p_type = (node_type_fn)R(g_drm, "drmGetNodeTypeFromFd");
        if (!p_name) p_name = (render_name_fn)R(g_drm, "drmGetRenderDeviceNameFromFd");
        if (p_type && p_name && p_type(fd) != 3 /* DRM_NODE_RENDER */) {
            char *name = p_name(fd);
            if (!name) { close(fd); return -1; }
            close(fd);
            int nfd = open(name, O_RDWR | O_CLOEXEC);
            free(name);
            return nfd;
        }
    }
    return fd;
}
int wlood_x11_dri3_modifiers(unsigned long h, unsigned int drm_format, int depth, int bpp) {
    (void)drm_format;
    Conn *w = as_conn(h);
    if (!w || !w->conn || !w->screen || !p_dri3_mods_cookie || !p_dri3_mods_reply || !p_dri3_mods_list || !p_dri3_mods_len) return 0;
    xcb_dri3_get_supported_modifiers_reply_t *r = p_dri3_mods_reply(w->conn, p_dri3_mods_cookie(w->conn, w->screen->root, (uint8_t)depth, (uint8_t)bpp), NULL);
    if (!r) return -1;
    const uint64_t *mods = p_dri3_mods_list(r);
    int n = p_dri3_mods_len(r);
    free(w->dri3_mods);
    w->dri3_mods = NULL; w->n_mods = 0;
    if (n > 0 && mods) {
        w->dri3_mods = (uint64_t *)malloc(sizeof(uint64_t) * (size_t)n);
        memcpy(w->dri3_mods, mods, sizeof(uint64_t) * (size_t)n);
        w->n_mods = n;
    }
    free(r);
    return w->n_mods;
}
unsigned long wlood_x11_dri3_modifier_at(unsigned long h, int idx) {
    Conn *w = as_conn(h);
    if (!w || idx < 0 || idx >= w->n_mods || !w->dri3_mods) return 0;
    return (unsigned long)w->dri3_mods[idx];
}
int wlood_x11_modifier_mapping(unsigned long h, uint32_t *out, unsigned long cap) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !g_xcb) return -1;
    typedef xcb_get_modifier_mapping_cookie_t (*fn)(xcb_connection_t *, xcb_keycode_t);
    typedef xcb_get_modifier_mapping_reply_t *(*reply_fn)(xcb_connection_t *, xcb_get_modifier_mapping_cookie_t, xcb_generic_error_t **);
    static fn p = NULL; static reply_fn pr = NULL;
    if (!p) p = (fn)R(g_xcb, "xcb_get_modifier_mapping");
    if (!pr) pr = (reply_fn)R(g_xcb, "xcb_get_modifier_mapping_reply");
    if (!p || !pr || !w->setup) return -1;
    xcb_get_modifier_mapping_reply_t *r = pr(w->conn, p(w->conn, w->setup->min_keycode), NULL);
    if (!r) return -1;
    typedef xcb_keycode_t *(*kc_fn)(const xcb_get_modifier_mapping_reply_t *);
    static kc_fn p_kc = NULL;
    if (!p_kc && g_xcb) p_kc = (kc_fn)R(g_xcb, "xcb_get_modifier_mapping_keycodes");
    if (!p_kc) { free(r); return -1; }
    xcb_keycode_t *kc = p_kc(r);
    int per = r->keycodes_per_modifier;
    unsigned long total = (unsigned long)per * 8ul;
    unsigned long n = total < cap ? total : cap;
    for (unsigned long i = 0; i < n; i++) out[i] = kc[i];
    free(r);
    return per;
}
int wlood_x11_query_pointer(unsigned long h, unsigned int win, uint32_t *out, unsigned long cap) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !g_xcb || cap < 5) return 0;
    typedef xcb_query_pointer_cookie_t (*fn)(xcb_connection_t *, xcb_window_t);
    typedef xcb_query_pointer_reply_t *(*reply_fn)(xcb_connection_t *, xcb_query_pointer_cookie_t, xcb_generic_error_t **);
    static fn p = NULL; static reply_fn pr = NULL;
    if (!p) p = (fn)R(g_xcb, "xcb_query_pointer");
    if (!pr) pr = (reply_fn)R(g_xcb, "xcb_query_pointer_reply");
    if (!p || !pr) return 0;
    xcb_query_pointer_reply_t *r = pr(w->conn, p(w->conn, win), NULL);
    if (!r) return 0;
    out[0] = (uint32_t)(int32_t)r->win_x;
    out[1] = (uint32_t)(int32_t)r->win_y;
    out[2] = 0; /* reply has no timestamp */
    out[3] = r->child;
    out[4] = r->mask;
    free(r);
    return 1;
}

/* Event slot layout (32 u32s) - see util/x11.blood. */
int wlood_x11_poll_event(unsigned long h, uint32_t *out, unsigned long cap) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !p_poll_for_event || cap < 32) return 0;
    xcb_generic_event_t *ev = p_poll_for_event(w->conn);
    if (!ev) return 0;
    memset(out, 0, sizeof(uint32_t) * 32);
    uint8_t rt = ev->response_type;
    uint8_t masked = rt & 0x7f;
    out[0] = rt;
    out[28] = ev->sequence;
    if (masked == 0) {
        xcb_value_error_t *e = (xcb_value_error_t *)ev;
        out[25] = e->error_code;
        out[26] = e->major_opcode;
        out[27] = e->minor_opcode;
        out[29] = e->bad_value;
    } else if (masked == XCB_EXPOSE) {
        xcb_expose_event_t *e = (xcb_expose_event_t *)ev;
        out[3] = e->window; out[5] = (uint32_t)(int32_t)e->x; out[6] = (uint32_t)(int32_t)e->y;
        out[7] = e->width; out[8] = e->height; out[24] = e->count;
    } else if (masked == XCB_CONFIGURE_NOTIFY) {
        xcb_configure_notify_event_t *e = (xcb_configure_notify_event_t *)ev;
        out[3] = e->window; out[4] = e->above_sibling;
        out[5] = (uint32_t)(int32_t)e->x; out[6] = (uint32_t)(int32_t)e->y;
        out[7] = (uint32_t)e->width; out[8] = (uint32_t)e->height;
        out[24] = e->border_width;
    } else if (masked == XCB_CLIENT_MESSAGE) {
        xcb_client_message_event_t *e = (xcb_client_message_event_t *)ev;
        out[3] = e->window; out[9] = e->data.data32[0]; out[10] = e->type;
        out[1] = e->data.data32[1];
    } else if (masked == XCB_GE_GENERIC) {
        xcb_ge_generic_event_t *e = (xcb_ge_generic_event_t *)ev;
        out[10] = e->extension;
        out[11] = e->event_type;
        if (e->extension == w->xinput_opcode) {
            /* All XI events share this prefix in the generated structs. */
            xcb_input_key_press_event_t *k = (xcb_input_key_press_event_t *)ev;
            out[1] = k->detail;
            out[2] = k->time;
            out[4] = k->event;
            out[3] = k->root;
            out[24] = k->flags;
            out[12] = k->mods.base;
            out[13] = k->mods.latched;
            out[14] = k->mods.locked;
            out[15] = k->group.effective;
            if (e->event_type == XCB_INPUT_MOTION || e->event_type == 18 /*TOUCH_BEGIN*/ ||
                e->event_type == 19 /*TOUCH_UPDATE*/ || e->event_type == 20 /*TOUCH_END*/) {
                xcb_input_motion_event_t *mo = (xcb_input_motion_event_t *)ev;
                out[5] = (uint32_t)(int32_t)(mo->event_x >> 16);
                out[6] = (uint32_t)(int32_t)(mo->event_y >> 16);
            }
        } else if (e->extension == w->present_opcode) {
            if (e->event_type == XCB_PRESENT_EVENT_IDLE_NOTIFY) {
                xcb_present_idle_notify_event_t *id = (xcb_present_idle_notify_event_t *)ev;
                out[3] = id->window; out[16] = id->pixmap; out[17] = id->serial; out[4] = id->event;
            } else if (e->event_type == XCB_PRESENT_EVENT_COMPLETE_NOTIFY) {
                xcb_present_complete_notify_event_t *cp = (xcb_present_complete_notify_event_t *)ev;
                out[3] = cp->window; out[17] = cp->serial; out[22] = cp->mode;
                out[18] = (uint32_t)(cp->msc & 0xffffffffu); out[19] = (uint32_t)(cp->msc >> 32);
                out[20] = (uint32_t)(cp->ust & 0xffffffffu); out[21] = (uint32_t)(cp->ust >> 32);
                out[4] = cp->event;
            }
        }
    } else {
        /* MAP/UNMAP/DESTROY etc: window often at offset 8 in core structs */
        out[9] = rt;
    }
    free(ev);
    return 1;
}

int wlood_x11_xkb_available(void) {
    if (!load_libs()) return 0;
    if (!g_xkb) g_xkb = open_lib("libxcb-xkb.so.1");
    if (!g_xkbcommon_x11) g_xkbcommon_x11 = open_lib("libxkbcommon-x11.so.0");
    if (!g_xkbcommon) g_xkbcommon = open_lib("libxkbcommon.so.0");
    return (g_xkb && g_xkbcommon_x11 && g_xkbcommon) ? 1 : 0;
}
/* Dump keymap string via libxcb-xkb + xkbcommon-x11 when present.
 * Returns length or -1 (Blood falls back to a default keymap). */
long wlood_x11_xkb_keymap_dump(unsigned long h, char *out_buf, unsigned long cap) {
    Conn *w = as_conn(h);
    if (!w || !w->conn || !wlood_x11_xkb_available()) return -1;
    typedef uint32_t (*use_ext_fn)(xcb_connection_t *, uint16_t, uint16_t);
    typedef int32_t (*core_kb_fn)(xcb_connection_t *);
    typedef void *(*new_from_device_fn)(void *, xcb_connection_t *, int32_t, int);
    typedef char *(*get_as_string_fn)(void *, int);
    typedef void (*unref_fn)(void *);
    typedef void *(*ctx_new_fn)(int);
    typedef void (*ctx_unref_fn)(void *);
    static use_ext_fn p_use = NULL;
    static core_kb_fn p_core = NULL;
    static new_from_device_fn p_new = NULL;
    static get_as_string_fn p_str = NULL;
    static unref_fn p_unref = NULL;
    static ctx_new_fn p_ctx_new = NULL;
    static ctx_unref_fn p_ctx_unref = NULL;
    if (!p_use) p_use = (use_ext_fn)R(g_xkb, "xcb_xkb_use_extension");
    if (!p_core) p_core = (core_kb_fn)R(g_xkbcommon_x11, "xkb_x11_get_core_keyboard_device_id");
    if (!p_new) p_new = (new_from_device_fn)R(g_xkbcommon_x11, "xkb_x11_keymap_new_from_device");
    if (!p_str) p_str = (get_as_string_fn)R(g_xkbcommon, "xkb_keymap_get_as_string");
    if (!p_unref) p_unref = (unref_fn)R(g_xkbcommon, "xkb_keymap_unref");
    if (!p_ctx_new) p_ctx_new = (ctx_new_fn)R(g_xkbcommon, "xkb_context_new");
    if (!p_ctx_unref) p_ctx_unref = (ctx_unref_fn)R(g_xkbcommon, "xkb_context_unref");
    if (!p_use || !p_core || !p_new || !p_str || !p_unref || !p_ctx_new || !p_ctx_unref) return -1;
    (void)p_use(w->conn, 1, 0); /* xcb_xkb_use_extension(conn,1,0) */
    int32_t dev = p_core(w->conn);
    if (dev < 0) return -1;
    void *ctx = p_ctx_new(0);
    if (!ctx) return -1;
    void *km = p_new(ctx, w->conn, dev, 0);
    if (!km) { p_ctx_unref(ctx); return -1; }
    char *s = p_str(km, 1);
    long ret = -1;
    if (s) {
        size_t len = strlen(s);
        if (len + 1 <= cap) { memcpy(out_buf, s, len + 1); ret = (long)len; }
        free(s);
    }
    p_unref(km);
    p_ctx_unref(ctx);
    return ret;
}
