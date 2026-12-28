# wlood — wlroots rewritten in the Blood programming language

A complete, file-by-file recreation of [wlroots](https://gitlab.freedesktop.org/wlroots/wlroots)
in [Blood](https://blood-lang.org), as a Blood library package named `wlood`.

Every one of the **223 wlroots `.c` files** is converted to a `.blood` file at the
same relative path — backends (DRM, libinput, Wayland, X11, headless, multi),
renderers (pixman software, GLES2/EGL, Vulkan), allocators (shm, udmabuf, GBM,
drm-dumb), the scene graph, seat, and the full protocol surface (xdg-shell,
layer-shell, data-device, dmabuf/syncobj, text-input, tablet, ext-*, and more) —
plus XWayland, the wlroots examples and tests, and tinywl. `PORTING.md` is the
per-file conversion manifest/audit.

Where wlroots links C libraries, wlood either reimplements them in Blood
(e.g. pixman region algebra in `util/region.blood`, the Wayland wire codec in
`util/wire.blood`) or calls them through small dlopen shims in `native/`
(libxkbcommon, libdrm/GBM, libinput, EGL/GLES2, Vulkan, X11).

## Build & test

Requires the Blood toolchain (`blood` on `PATH`):

```sh
blood check      # type/borrow check
blood test       # full test suite (292 tests)
blood build --dev
./wlood
```

## Status

- Library conversion: **223/223 files**, `blood check` clean, 292/292 tests passing.
- `main.blood` is still a stub entry point — wiring the modules into a running
  compositor (backend autocreate → seat → scene output loop, as in tinywl) is
  the next step. Upstream tinywl reaches socket-ready in ~10 ms (pixman) /
  ~140 ms (GLES2) in this environment; those are the startup targets to match.
