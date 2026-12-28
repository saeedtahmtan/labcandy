# labcandy

A macOS-like Wayland compositor written entirely in [Blood](https://blood-lang.org/),
using only Blood itself: its standard library, its FFI layer for the one
syscall it doesn't wrap (descriptor passing), and a matching C shim
(`native/fdpass.c`). No wlroots, no smithay, no external Wayland libraries —
the Wayland wire protocol is implemented by hand in `wire.blood`.

One process, one scene: client surfaces and the compositor's own
decorations (window border, titlebar, shadow — drawn from a signed
distance field) are rendered together into a single framebuffer in
`scene.blood`. UI is never a separate window.

The previous C implementation (a labwc fork) is archived on the `lean`
branch and is no longer developed.

## Layout

| File | What it does |
|---|---|
| `main.blood` | Entry point: listen on `$XDG_RUNTIME_DIR/wayland-1`, serve clients |
| `wire.blood` | Wayland wire codec (headers, strings, arrays, fixed point) |
| `fdpass.blood` + `native/fdpass.c` | `SCM_RIGHTS` send/receive via Blood FFI |
| `server.blood` | Object table and request dispatch (display, registry, surfaces, shm, xdg-shell, seat, output) |
| `scene.blood` | Software framebuffer: client blits + SSD decoration (border, titlebar, soft shadow) |
| `nested.blood` | Optional nested output: labcandy as a Wayland client of the host compositor, presenting frames in a host window |
| `protocols.blood` | Protocol coverage table (`all()`) and per-protocol tests |

## Build and run

Needs Blood (`curl -fsSL https://blood-lang.org/install.sh | sh`) and
Clang 16+ for native builds (`sudo pacman -S clang lld` on Arch).

    blood check     # type-check
    blood test --engine vm   # unit tests (no native toolchain needed)
    blood run       # native build + run (needs Clang)

Clients connect to `$XDG_RUNTIME_DIR/wayland-1` as usual.

To inspect it nested inside your current session (so you can see a
window), give it a distinct socket name and point it at the host:

    LABCANDY_SOCKET=wayland-9 \
    LABCANDY_HOST_SOCKET=$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY \
    blood run --dev
    # then, in another terminal:
    WAYLAND_DISPLAY=wayland-9 foot    # or kitty, weston-terminal, ...

Without `LABCANDY_HOST_SOCKET` it runs headless: frames render into
the framebuffer but are not displayed.

## Status / roadmap

- [x] Wire codec, handshake, registry, seat/output/shm/xdg object tracking
- [x] `wl_shm` buffers via descriptor passing, committed-surface tracking
- [x] Scene rendering into a framebuffer (client pixels + decoration)
- [x] Present frames nested (same wire code as a client of the host
      compositor, `nested.blood`); DRM/KMS still TODO
- [ ] Input: pointer/keyboard forwarding, focus, drag/resize via SSD
- [ ] DMA-BUF buffers, fractional scaling, damage tracking, multi-seat
- [ ] Menus/OSDs drawn by the compositor (same scene pass as SSD)
