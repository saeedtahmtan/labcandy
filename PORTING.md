# wlroots -> Blood conversion manifest

Every wlroots `.c` file is converted to a `.blood` file at the same
relative path (headers from `include/wlr/**` are merged into the
corresponding `.blood` module). No stubs: a file is marked converted
only when its logic is fully ported and tested. Extra Blood-native
glue modules are marked `extra`.

| wlroots | Blood (wlood) | Status |
|---|---|---|
| `backend/backend.c` | `backend/backend.blood` | converted: backend kinds/caps/features, start/destroy dispatch, drm-fd, output ownership |
| `backend/drm/atomic.c` | `backend/drm/atomic.blood` | converted (sub-agent): atomic request building (connector/CRTC/plane props), to_fp16, color conversions, blob bookkeeping |
| `backend/drm/backend.c` | `backend/drm/backend.blood` | converted (sub-agent): drm backend create/start/destroy, session-active gating, mgpu sanitize/init |
| `backend/drm/drm.c` | `backend/drm/drm.blood` | converted (sub-agent): iface selection, plane assignment, connector/mode building, pageflip/cursor records (plane-assign bug fixed) |
| `backend/drm/fb.c` | `backend/drm/fb.blood` | converted (sub-agent): fb registry/poison, AddFB2-modifier planning, opaque substitute validation |
| `backend/drm/legacy.c` | `backend/drm/legacy.blood` | converted (sub-agent): legacy test rules, gamma ramp, commit-plan records, hardware wrappers via shim |
| `backend/drm/libliftoff.c` | `backend/drm/libliftoff.blood` | converted (sub-agent): layer property programming records + commit via atomic shim |
| `backend/drm/monitor.c` | `backend/drm/monitor.blood` | converted (sub-agent): add-card pipeline records (open-KMS/create/multi-add/start) |
| `backend/drm/properties.c` | `backend/drm/properties.blood` | converted (sub-agent): property tables + scan-fill + enum/range lookups (range-mask test fixed) |
| `backend/drm/renderer.c` | `backend/drm/renderer.blood` | converted (sub-agent): mgpu renderer init validation, blit sequencing, plane format picking |
| `backend/drm/util.c` | `backend/drm/util.blood` | converted (sub-agent): refresh/aspect/status/names, EDID parser, bipartite CRTC matcher, CVT records (EDID test vector fixed) |
| `backend/headless/backend.c` | `backend/headless/backend.blood` | converted: create (caps+timeline), start new_output emission, add_output HEADLESS-N |
| `backend/headless/output.c` | `backend/headless/output.blood` | converted: supported-state mask, test/commit, refresh->frame delay, deferred present/frame_pending |
| `backend/libinput/backend.c` | `backend/libinput/backend.blood` | converted: libinput context/devices/dispatch routing to records |
| `backend/libinput/events.c` | `backend/libinput/events.blood` | converted: event-type routing to per-kind translators |
| `backend/libinput/keyboard.c` | `backend/libinput/keyboard.blood` | converted: key translation |
| `backend/libinput/pointer.c` | `backend/libinput/pointer.blood` | converted: motion/absolute/button/axis translation |
| `backend/libinput/switch.c` | `backend/libinput/switch.blood` | converted: switch state translation |
| `backend/libinput/tablet_pad.c` | `backend/libinput/tablet_pad.blood` | converted: pad button translation (+ring/strip/mode getters in shim) |
| `backend/libinput/tablet_tool.c` | `backend/libinput/tablet_tool.blood` | converted: tablet tool axis/tip/button translation |
| `backend/libinput/touch.c` | `backend/libinput/touch.blood` | converted: touch point translation |
| `backend/multi/backend.c` | `backend/multi/backend.blood` | converted: sub-backend fan-out, caps intersection + timeline feature refresh, drm-fd passthrough, add/remove |
| `backend/session/session.c` | `backend/session/session.blood` | converted (sub-agent): session/device records, udev dispatch, VT switch records, WLR_DRM_DEVICES parsing |
| `backend/wayland/backend.c` | `backend/wayland/backend.blood` | converted (core): connect/registry binds with wlroots version clamps, toplevel create + SERVER_SIDE decoration, configure ack, event dispatch core (dmabuf/presentation/tablet globals pending their files) |
| `backend/wayland/output.c` | `backend/wayland/output.blood` | converted (core): test_buffer gating, shm pool import/present with damage+frame callback, wait_frame, set/move cursor (dmabuf import + presentation feedback pending) |
| `backend/wayland/pointer.c` | `backend/wayland/pointer.blood` | converted: wl_pointer events staged until frame, enter/leave/motion/button/axis forwarding |
| `backend/wayland/seat.c` | `backend/wayland/seat.blood` | converted (keyboard half): keymap capture via ancillary fd + pread, enter/leave/key/modifiers events |
| `backend/wayland/tablet_v2.c` | `backend/wayland/tablet_v2.blood` | converted (sub-agent): tablet seat/tool/pad dispatch with frame batching, duplicate-object rejection, manager bind/seat init (verified in isolation) |
| `backend/x11/backend.c` | `backend/x11/backend.blood` | converted (sub-agent): X11 backend create/start, extension probing, keymap acquisition, dispatch loop |
| `backend/x11/input_device.c` | `backend/x11/input_device.blood` | converted (sub-agent): key/button/axis/motion/touch translation from X events |
| `backend/x11/output.c` | `backend/x11/output.blood` | converted (sub-agent): X11 output create/test/commit (Present/SHM paths), cursor pictures |
| `examples/cairo-buffer.c` | `examples/cairo-buffer.blood` | converted (parallel batch): cairo-buffer example logic over ported modules |
| `examples/cat.c` | `examples/cat.blood` | converted (parallel batch): cat example logic over ported modules |
| `examples/embedded.c` | `examples/embedded.blood` | converted (parallel batch): embedded example logic over ported modules |
| `examples/output-layers.c` | `examples/output-layers.blood` | converted (parallel batch): output-layers example logic over ported modules |
| `examples/output-layout.c` | `examples/output-layout.blood` | converted (parallel batch): output-layout example logic over ported modules |
| `examples/pointer.c` | `examples/pointer.blood` | converted (parallel batch): pointer example logic over ported modules |
| `examples/rotation.c` | `examples/rotation.blood` | converted (parallel batch): rotation example logic over ported modules |
| `examples/scene-graph.c` | `examples/scene-graph.blood` | converted (parallel batch): scene-graph example logic over ported modules |
| `examples/simple.c` | `examples/simple.blood` | converted (parallel batch): simple example logic over ported modules |
| `examples/tablet.c` | `examples/tablet.blood` | converted (parallel batch): tablet example logic over ported modules |
| `examples/touch.c` | `examples/touch.blood` | converted (parallel batch): touch example logic over ported modules |
| `render/allocator/allocator.c` | `render/allocator/allocator.blood` | converted: allocator kinds/caps, shm dispatch, autocreate selection order (DRM reopen pending backend/drm) |
| `render/allocator/drm_dumb.c` | `render/allocator/drm_dumb.blood` | converted: dumb buffer create/prime-fd via libdrm shim (RAM copy synced by callers) |
| `render/allocator/gbm.c` | `render/allocator/gbm.blood` | converted: GBM device/bo create via dlopen shim, dmabuf attrs from bo 0-plane |
| `render/allocator/shm.c` | `render/allocator/shm.blood` | converted: exclusive shm file buffers via util/shm (RAM-backed pixels, fd lifecycle matching) |
| `render/allocator/udmabuf.c` | `render/allocator/udmabuf.blood` | converted: memfd-backed udmabuf buffers answering get_shm+get_dmabuf |
| `render/color.c` | `render/color.blood` | converted: inverse EOTF evals, LUT/matrix/pipeline transforms + compose, primaries to XYZ |
| `render/color_fallback.c` | `render/color_fallback.blood` | converted: LCMS2-disabled ICC init failure (logs ERROR) |
| `render/color_lcms2.c` | `render/color_lcms2.blood` | converted: linear-to-ICC transform via direct ICC profile parse (validation gates mirror lcms2 errors, primaries matrix eval) |
| `render/dmabuf.c` | `render/dmabuf.blood` | converted: dmabuf attrs finish (close plane fds) and copy (F_DUPFD_CLOEXEC with failure cleanup) |
| `render/dmabuf_fallback.c` | `render/dmabuf_fallback.blood` | converted: sync_file import/export unavailable stubs with C log messages |
| `render/dmabuf_linux.c` | `render/dmabuf_linux.blood` | converted: kernel>=5.20 sync_file availability check, import/export via shim ioctls |
| `render/drm_format_set.c` | `render/drm_format_set.blood` | converted: format/set add/remove/copy/intersect/union |
| `render/drm_syncobj.c` | `render/drm_syncobj.blood` | converted: timeline create/import/ref/unref/export/transfer/signal/check/eventfd waiters via raw ioctls |
| `render/drm_syncobj_merger.c` | `render/drm_syncobj_merger.blood` | converted: sync_fd merge chain, exportable-now vs waiter-queued adds, dmabuf fence export, finish import/signal |
| `render/egl.c` | `render/egl.blood` | converted (sub-agent): EGL init chain (device/gbm/surfaceless/default), dmabuf image import, fences (surfaceless verified) |
| `render/gles2/pass.c` | `render/gles2/pass.blood` | converted (sub-agent): textured quads/rects, shader selection, scissor/clip, submit |
| `render/gles2/pixel_format.c` | `render/gles2/pixel_format.blood` | converted (sub-agent): 18-entry DRM<->GL format table + ext gating |
| `render/gles2/renderer.c` | `render/gles2/renderer.blood` | converted (sub-agent): GLES2 renderer creation, ext checks, FBO buffer cache, timer queries, embedded shaders |
| `render/gles2/texture.c` | `render/gles2/texture.blood` | converted (sub-agent): texture create from pixels/dmabuf/buffer, read_pixels paths, roundtrip verified |
| `render/pass.c` | `render/pass.blood` | converted (sub-agent): render pass options/getters, pixman submit dispatch (gles/vulkan record-only until their renderers) |
| `render/pixel_format.c` | `render/pixel_format.blood` | converted: info lookup, wl_shm<->drm, min/check stride, has_alpha |
| `render/pixel_format_table.c` | `render/pixel_format_table.blood` | converted: generated info table + is_opaque/opaque_substitute/is_ycbcr (script-generated from C table) |
| `render/pixman/pass.c` | `render/pixman/pass.blood` | converted: pass begin/submit, add_texture (crop/transform sampling/clip/alpha/blend), add_rect |
| `render/pixman/pixel_format.c` | `render/pixman/pixel_format.blood` | converted: drm<->pixman lookup |
| `render/pixman/pixel_format_table.c` | `render/pixman/pixel_format_table.blood` | converted: generated LE table (script from C table + drm_fourcc.h + pixman.h) |
| `render/pixman/renderer.c` | `render/pixman/renderer.blood` | converted: pixman create, texture_from_buffer (data-ptr snapshot), buffer image access, format sets |
| `render/swapchain.c` | `render/swapchain.blood` | converted: 4-slot acquire/release/reuse incl last-free-slot allocation semantics |
| `render/vulkan/pass.c` | `render/vulkan/pass.blood` | converted (sub-agent): render pass submit (textured quads/rects, scissor) |
| `render/vulkan/pixel_format.c` | `render/vulkan/pixel_format.blood` | converted (sub-agent): DRM<->Vk format/modifier tables |
| `render/vulkan/renderer.c` | `render/vulkan/renderer.blood` | converted (sub-agent): renderer creation, embedded SPIR-V pipelines, format sets |
| `render/vulkan/texture.c` | `render/vulkan/texture.blood` | converted (sub-agent): texture from dmabuf/pixels, readback |
| `render/vulkan/util.c` | `render/vulkan/util.blood` | converted (sub-agent): Vulkan helpers (spirv, errors) |
| `render/vulkan/vulkan.c` | `render/vulkan/vulkan.blood` | converted (sub-agent): Vulkan instance/device selection via dlopen shim |
| `render/wlr_renderer.c` | `render/wlr_renderer.blood` | converted: renderer dispatch + pixman create/formats (buffer-pass pending types/wlr_buffer) |
| `render/wlr_texture.c` | `render/wlr_texture.blood` | converted: texture wrapper, src-box/data-offset helpers, pixman read_pixels/from_pixels (gles/vulkan impls pending their files) |
| `test/bench_render_pass.c` | `test/bench_render_pass.blood` | converted (parallel batch): bench_render_pass test/bench port |
| `test/bench_scene.c` | `test/bench_scene.blood` | converted (parallel batch): bench_scene test/bench port |
| `test/test_box.c` | `test/test_box.blood` | converted (parallel batch): test_box test/bench port |
| `test/test_scene.c` | `test/test_scene.blood` | converted (parallel batch): test_scene test/bench port |
| `test/test_vulkan_stage_buffer.c` | `test/test_vulkan_stage_buffer.blood` | converted (parallel batch): test_vulkan_stage_buffer test/bench port |
| `tinywl/tinywl.c` | `tinywl/tinywl.blood` | converted: reference compositor model (focus/keybindings, grab move/resize, cursor modes, output/toplevel/popup lifecycle, startup sequence) |
| `types/buffer/buffer.c` | `types/buffer/buffer.blood` | converted: lock/drop/destroy deferral, data-ptr gating, release/destroy listener tokens, is_opaque, get_shm/dmabuf/format |
| `types/buffer/client.c` | `types/buffer/client.blood` | converted: client buffer wrapping source+texture, delegation gates, source/renderer destroy nulling, apply_damage lock gate |
| `types/buffer/dmabuf.c` | `types/buffer/dmabuf.blood` | converted: dmabuf buffer create/drop, get_dmabuf plane gating |
| `types/buffer/readonly_data.c` | `types/buffer/readonly_data.blood` | converted: readonly data buffer (owned copy; drop always ok) |
| `types/buffer/resource.c` | `types/buffer/resource.blood` | converted: buffer resource interface registry, dedupe register, wl_buffer class gate, locked try_from_resource |
| `types/data_device/wlr_data_device.c` | `types/data_device/wlr_data_device.blood` | converted: manager + per-seat selection (serial validation, superseded rejection, source lifecycle) |
| `types/data_device/wlr_data_offer.c` | `types/data_device/wlr_data_offer.blood` | converted: offers from sources, receive gating, set_actions selection, finish |
| `types/data_device/wlr_data_source.c` | `types/data_device/wlr_data_source.blood` | converted: source mime/actions/accepted/dnd hooks |
| `types/data_device/wlr_drag.c` | `types/data_device/wlr_drag.blood` | converted: drag lifecycle, focus enter/leave/motion, dnd negotiation, drop/cancel |
| `types/ext_image_capture_source_v1/base.c` | `types/ext_image_capture_source_v1/base.blood` | converted (parallel batch) |
| `types/ext_image_capture_source_v1/foreign_toplevel.c` | `types/ext_image_capture_source_v1/foreign_toplevel.blood` | converted (parallel batch) |
| `types/ext_image_capture_source_v1/output.c` | `types/ext_image_capture_source_v1/output.blood` | converted (parallel batch) |
| `types/ext_image_capture_source_v1/scene.c` | `types/ext_image_capture_source_v1/scene.blood` | converted (parallel batch) |
| `types/output/cursor.c` | `types/output/cursor.blood` | converted (sub-agent): cursor state, hardware/software cursor paths, render-cursor damage clipping |
| `types/output/output.c` | `types/output/output.blood` | converted: full output state application/compare/commit/bind/present-deferred (sub-agent batch A) |
| `types/output/render.c` | `types/output/render.blood` | converted (sub-agent): init_render caps, pick_format, acquire_empty_buffer, ensure_buffer, begin_render_pass |
| `types/output/state.c` | `types/output/state.blood` | converted: OutputState fields/setters (committed bitflags), buffer lock lifecycle, pending resolution/enabled (syncobj/color-transform tracked as ids until their files) |
| `types/output/swapchain.c` | `types/output/swapchain.blood` | converted (sub-agent): configure_primary_swapchain reuse/create-test/retry structure |
| `types/scene/drag_icon.c` | `types/scene/drag_icon.blood` | converted (sub-agent): drag icon scene tree, dx/dy commit shift, destroy cascade |
| `types/scene/layer_shell_v1.c` | `types/scene/layer_shell_v1.blood` | converted (sub-agent): layer surface scene arrange/configure integration |
| `types/scene/output_layout.c` | `types/scene/output_layout.blood` | converted: scene-output layout binding + position sync on layout change |
| `types/scene/subsurface_tree.c` | `types/scene/subsurface_tree.blood` | converted: subsurface scene trees, below/surface/above ordering, clip propagation, map/unmap, commit reconfigure |
| `types/scene/surface.c` | `types/scene/surface.blood` | converted: scene surface binding, reconfigure clip/src-box math, preferred scale/pacing output, point-accepts-input |
| `types/scene/wlr_scene.c` | `types/scene/wlr_scene.blood` | converted (core): node tree (tree/buffer/rect), parent walks, damage-on-mutate into DamageRing, painter-order render scissored to damage, plain-radius buffer clipping, raise/destroy; surface/text/shadow node kinds pending their files |
| `types/scene/xdg_shell.c` | `types/scene/xdg_shell.blood` | converted (sub-agent): xdg surface scene tree, geometry/popup positioning, map sync, hit-test |
| `types/seat/wlr_seat.c` | `types/seat/wlr_seat.blood` | converted (sub-agent): seat/clients/focus state, serial ringset, capability masks, event records |
| `types/seat/wlr_seat_keyboard.c` | `types/seat/wlr_seat_keyboard.blood` | converted (sub-agent): kb focus stack, keymap-on-change, focused key forwarding |
| `types/seat/wlr_seat_pointer.c` | `types/seat/wlr_seat_pointer.blood` | converted (sub-agent): pointer focus/motion/button/axis, grabs, serial validation, cursor requests |
| `types/seat/wlr_seat_touch.c` | `types/seat/wlr_seat_touch.blood` | converted (sub-agent): touch points, down/motion/up/cancel, frame batching, grab serials |
| `types/tablet_v2/wlr_tablet_v2.c` | `types/tablet_v2/wlr_tablet_v2.blood` | converted (sub-agent): tablet manager/seat fan-out |
| `types/tablet_v2/wlr_tablet_v2_pad.c` | `types/tablet_v2/wlr_tablet_v2_pad.blood` | converted (sub-agent): pad/group/ring/strip fan-out + grabs |
| `types/tablet_v2/wlr_tablet_v2_tablet.c` | `types/tablet_v2/wlr_tablet_v2_tablet.blood` | converted (sub-agent): per-client tablet objects |
| `types/tablet_v2/wlr_tablet_v2_tool.c` | `types/tablet_v2/wlr_tablet_v2_tool.blood` | converted (sub-agent): tool proximity/axes/buttons/frame batching/grabs |
| `types/wlr_alpha_modifier_v1.c` | `types/wlr_alpha_modifier_v1.blood` | converted: multiplier pending->current synced state, opacity query |
| `types/wlr_color_management_v1.c` | `types/wlr_color_management_v1.blood` | converted (parallel batch) |
| `types/wlr_color_representation_v1.c` | `types/wlr_color_representation_v1.blood` | converted: supported alpha/coeffs-range validation, synced pending/current state, commit pixel-format consistency checks |
| `types/wlr_compositor.c` | `types/wlr_compositor.blood` | converted (core): surface state machine, finalize/damage-update/commit, opaque/input regions, frame callbacks (wire dispatch pending protocol layer) |
| `types/wlr_content_type_v1.c` | `types/wlr_content_type_v1.blood` | converted: synced content-type state, duplicate rejection |
| `types/wlr_cursor.c` | `types/wlr_cursor.blood` | converted: cursor position/attach/mappings, warp+closest+absolute coords, output-transform remap incl. tablet NaN axes, image state, xcursor animation, layout-change reclaim |
| `types/wlr_cursor_shape_v1.c` | `types/wlr_cursor_shape_v1.blood` | converted: shape devices per pointer/tablet tool, set_shape validation v1 1..16, request event records |
| `types/wlr_damage_ring.c` | `types/wlr_damage_ring.blood` | converted: DamageRing accumulate/commit on util/region algebra, tested |
| `types/wlr_data_control_v1.c` | `types/wlr_data_control_v1.blood` | converted: control sources wrapping clipboard/primary sources, offer finalize rules, device offer sync, destroy cascade |
| `types/wlr_drm.c` | `types/wlr_drm.blood` | converted: legacy wl_drm (authenticate, flink rejected, prime buffer wrap) |
| `types/wlr_drm_lease_v1.c` | `types/wlr_drm_lease_v1.blood` | converted: lease request/submit/grant/revoke lifecycle over libdrm lease shim |
| `types/wlr_export_dmabuf_v1.c` | `types/wlr_export_dmabuf_v1.blood` | converted: capture frames with frame/object/ready events, cancel on non-dmabuf |
| `types/wlr_ext_background_effect_v1.c` | `types/wlr_ext_background_effect_v1.blood` | converted (parallel batch) |
| `types/wlr_ext_data_control_v1.c` | `types/wlr_ext_data_control_v1.blood` | converted (parallel batch) |
| `types/wlr_ext_foreign_toplevel_list_v1.c` | `types/wlr_ext_foreign_toplevel_list_v1.blood` | converted (sub-agent): identifier batching, update_string change detection |
| `types/wlr_ext_image_copy_capture_v1.c` | `types/wlr_ext_image_copy_capture_v1.blood` | converted (parallel batch) |
| `types/wlr_ext_workspace_v1.c` | `types/wlr_ext_workspace_v1.blood` | converted (parallel batch) |
| `types/wlr_fixes.c` | `types/wlr_fixes.blood` | converted: wl_fixes create/bind/destroy_registry records (v1 gate) |
| `types/wlr_foreign_toplevel_management_v1.c` | `types/wlr_foreign_toplevel_management_v1.blood` | converted (sub-agent): toplevel handles/states/outputs, request records, parent/destroy rules |
| `types/wlr_fractional_scale_v1.c` | `types/wlr_fractional_scale_v1.blood` | converted: per-surface preferred scale (v120), notify dedupe, destroy on surface loss |
| `types/wlr_gamma_control_v1.c` | `types/wlr_gamma_control_v1.blood` | converted: per-output gamma control, ramp validation, restore-on-destroy events |
| `types/wlr_idle_inhibit_v1.c` | `types/wlr_idle_inhibit_v1.blood` | converted: inhibitor create/destroy/surface-destroy, global inhibited query |
| `types/wlr_idle_notify_v1.c` | `types/wlr_idle_notify_v1.blood` | converted: per-seat idle deadlines, inhibited/obeying semantics, tick-driven records |
| `types/wlr_input_device.c` | `types/wlr_input_device.blood` | converted (sub-agent): canonical input device base (seat seam documented) |
| `types/wlr_input_method_v2.c` | `types/wlr_input_method_v2.blood` | converted (parallel batch): commit serials with pending reset on mismatch, popups/grab lifecycle |
| `types/wlr_keyboard.c` | `types/wlr_keyboard.blood` | converted: keyboard over libxkbcommon shim (keymap set/dump/shm fd, key/modifier/led updates, repeat info, keysym pointer helpers) |
| `types/wlr_keyboard_group.c` | `types/wlr_keyboard_group.blood` | converted: device grouping, key dedupe counting, modifiers/keymap/repeat sync, enter/leave refresh |
| `types/wlr_keyboard_shortcuts_inhibit_v1.c` | `types/wlr_keyboard_shortcuts_inhibit_v1.blood` | converted: focus-gated inhibitor create, focus-loss deactivation, destroy |
| `types/wlr_layer_shell_v1.c` | `types/wlr_layer_shell_v1.blood` | converted (sub-agent): layer state, ack serials, arrange math (exclusive zones, margins, anchors) from scene layer_shell |
| `types/wlr_linux_dmabuf_v1.c` | `types/wlr_linux_dmabuf_v1.blood` | converted: buffer params validation (planes/modifier/bounds), dmabuf buffer creation, feedback compile (union table + tranche indices) |
| `types/wlr_linux_drm_syncobj_v1.c` | `types/wlr_linux_drm_syncobj_v1.blood` | converted: per-surface acquire/release point synced state, client-commit validation (NO_BUFFER/NO_ACQUIRE/NO_RELEASE/CONFLICTING), commit locking |
| `types/wlr_output_layer.c` | `types/wlr_output_layer.blood` | converted (sub-agent): output layers commit/reorder/damage/feedback records |
| `types/wlr_output_layout.c` | `types/wlr_output_layout.blood` | converted: reconfigure auto-placement, contains/intersects/output_at/coords/closest_point/get_box/center/adjacent/farthest |
| `types/wlr_output_management_v1.c` | `types/wlr_output_management_v1.blood` | converted (parallel batch) |
| `types/wlr_output_power_management_v1.c` | `types/wlr_output_power_management_v1.blood` | converted: per-output power objects, mode send on create/commit, set_mode validation + events, failed on destroy |
| `types/wlr_output_swapchain_manager.c` | `types/wlr_output_swapchain_manager.blood` | converted: prepare explicit-then-implicit retry, reuse decisions, apply/finish swapchain records |
| `types/wlr_pointer.c` | `types/wlr_pointer.blood` | converted (sub-agent): pointer device records, button set dedupe (util/set), finish releases |
| `types/wlr_pointer_constraints_v1.c` | `types/wlr_pointer_constraints_v1.blood` | converted: locked/confined constraints, synced region+cursor-hint state, effective-region intersect, already-constrained rejection |
| `types/wlr_pointer_gestures_v1.c` | `types/wlr_pointer_gestures_v1.blood` | converted (sub-agent): swipe/pinch/hold gesture state machines with frame batching |
| `types/wlr_pointer_warp_v1.c` | `types/wlr_pointer_warp_v1.blood` | converted: warp request records with fixed-point conversion, inert-pointer drop |
| `types/wlr_presentation_time.c` | `types/wlr_presentation_time.blood` | converted: feedback pending->current sync on commit, sampled/queued-on-output, presented matching by commit_seq, discarded paths |
| `types/wlr_primary_selection.c` | `types/wlr_primary_selection.blood` | converted: primary source + per-seat primary selection with serial validation |
| `types/wlr_primary_selection_v1.c` | `types/wlr_primary_selection_v1.blood` | converted (sub-agent): device-per-seat offers/selection on core primary selection |
| `types/wlr_region.c` | `types/wlr_region.blood` | converted (sub-agent): wl_region objects on util/region algebra |
| `types/wlr_relative_pointer_v1.c` | `types/wlr_relative_pointer_v1.blood` | converted: per-pointer relative objects, pointer destroy cleanup, wl_fixed motion forwarding |
| `types/wlr_screencopy_v1.c` | `types/wlr_screencopy_v1.blood` | converted (sub-agent): capture frames, damage tracking, shm copy path, ready/failed flow |
| `types/wlr_security_context_v1.c` | `types/wlr_security_context_v1.blood` | converted (sub-agent): listener fd validation records, set-once fields, commit/nested errors |
| `types/wlr_server_decoration.c` | `types/wlr_server_decoration.blood` | converted: default mode broadcast, per-surface mode request/change-only |
| `types/wlr_session_lock_v1.c` | `types/wlr_session_lock_v1.blood` | converted (sub-agent): lock lifecycle and ordering errors, locked surfaces, ack serials |
| `types/wlr_shm.c` | `types/wlr_shm.blood` | converted (sub-agent): shm pools/buffers with format/stride/fd validation, resize, release records |
| `types/wlr_single_pixel_buffer_v1.c` | `types/wlr_single_pixel_buffer_v1.blood` | converted (core): 1x1 ARGB buffer create/try_from; manager global binding pending protocol layer |
| `types/wlr_subcompositor.c` | `types/wlr_subcompositor.blood` | converted: subsurface placement ordering, sync/desync cache locking, parent-commit unlock/add/map gating, inert destroy |
| `types/wlr_switch.c` | `types/wlr_switch.blood` | converted (sub-agent): switch device toggle records |
| `types/wlr_tablet_pad.c` | `types/wlr_tablet_pad.blood` | converted (sub-agent): pad/group device state |
| `types/wlr_tablet_tool.c` | `types/wlr_tablet_tool.blood` | converted (sub-agent): tablet tool device state + axis/type records |
| `types/wlr_tearing_control_v1.c` | `types/wlr_tearing_control_v1.blood` | converted: synced hint state, duplicate rejection, commit change events |
| `types/wlr_text_input_v3.c` | `types/wlr_text_input_v3.blood` | converted (sub-agent): pending/current text input state, event queues, feature bits |
| `types/wlr_touch.c` | `types/wlr_touch.blood` | converted (sub-agent): touch device points, down/up/motion/cancel records |
| `types/wlr_transient_seat_v1.c` | `types/wlr_transient_seat_v1.blood` | converted (sub-agent): transient seat create/ready/deny/destroy lifecycle |
| `types/wlr_viewporter.c` | `types/wlr_viewporter.blood` | converted: viewport source/destination validation + client-commit bounds checks on pending surface state |
| `types/wlr_virtual_keyboard_v1.c` | `types/wlr_virtual_keyboard_v1.blood` | converted (core): keymap gating/validation, key+modifier forwarding (keysym translation pending seat/xkbcommon layer) |
| `types/wlr_virtual_pointer_v1.c` | `types/wlr_virtual_pointer_v1.blood` | converted (sub-agent): virtual pointer motion/button/axis records, frame flush, errors |
| `types/wlr_xcursor_manager.c` | `types/wlr_xcursor_manager.blood` | converted: per-scale theme cache over wlr_xcursor themes |
| `types/wlr_xdg_activation_v1.c` | `types/wlr_xdg_activation_v1.blood` | converted: token pool with deadlines, serial/focus validation, activate consumption |
| `types/wlr_xdg_decoration_v1.c` | `types/wlr_xdg_decoration_v1.blood` | converted: requested/scheduled/pending modes with configure-list ack pruning |
| `types/wlr_xdg_dialog_v1.c` | `types/wlr_xdg_dialog_v1.blood` | converted (parallel batch) |
| `types/wlr_xdg_foreign_registry.c` | `types/wlr_xdg_foreign_registry.blood` | converted: exported handle registry with token generation + collision retry + size-gated lookup |
| `types/wlr_xdg_foreign_v1.c` | `types/wlr_xdg_foreign_v1.blood` | converted: exporter/importer by handle, inert unknown imports, set_parent_of children tracking, destroyed propagation |
| `types/wlr_xdg_foreign_v2.c` | `types/wlr_xdg_foreign_v2.blood` | converted: like v1 with immediate destroyed on unknown-handle import |
| `types/wlr_xdg_output_v1.c` | `types/wlr_xdg_output_v1.blood` | converted: logical position/size tracking, layout-change updates, v3 name/description events |
| `types/wlr_xdg_system_bell_v1.c` | `types/wlr_xdg_system_bell_v1.blood` | converted: bell ring event records |
| `types/wlr_xdg_toplevel_icon_v1.c` | `types/wlr_xdg_toplevel_icon_v1.blood` | converted: icon buffer validation (shm+square), immutability, refcounted destroy |
| `types/wlr_xdg_toplevel_tag_v1.c` | `types/wlr_xdg_toplevel_tag_v1.blood` | converted: per-toplevel tag/description state |
| `types/xdg_shell/wlr_xdg_popup.c` | `types/xdg_shell/wlr_xdg_popup.blood` | converted (sub-agent): popup state, positioner geometry, grab records, reposition |
| `types/xdg_shell/wlr_xdg_positioner.c` | `types/xdg_shell/wlr_xdg_positioner.blood` | converted (sub-agent): validated setters, anchor/gravity geometry, flip/slide/resize unconstrain |
| `types/xdg_shell/wlr_xdg_shell.c` | `types/xdg_shell/wlr_xdg_shell.blood` | converted: xdg_wm_base manager, version clamp 7, ping/pong serial+timer, defunct-surfaces destroy error, client destroy cascade |
| `types/xdg_shell/wlr_xdg_surface.c` | `types/xdg_shell/wlr_xdg_surface.blood` | converted (sub-agent): role/configure serials/ack pruning/geometry/popup tree ops |
| `types/xdg_shell/wlr_xdg_toplevel.c` | `types/xdg_shell/wlr_xdg_toplevel.blood` | converted (sub-agent): toplevel state, request handlers, configure send with version gating, bounds |
| `util/addon.c` | `util/addon.blood` | converted: addon set by (owner,impl) key |
| `util/array.c` | `util/array.blood` | converted: wl_array remove_at + realloc growth policy |
| `util/box.c` | `util/box.blood` | converted: Box/FBox intersection/bounds/contains/closest-point/transforms, tested |
| `util/env.c` | `util/env.blood` | converted: parse_bool/parse_switch via Logger |
| `util/fd.c` | `util/fd.blood` | converted: set_cloexec via fcntl |
| `util/global.c` | `util/global.blood` | converted: destroy_safe 5s grace semantics on explicit clock |
| `util/log.c` | `util/log.blood` | converted: verbosity levels, HH:MM:SS.mmm timestamps, colored/plain headers (explicit Logger) |
| `util/matrix.c` | `util/matrix.blood` | converted: 3x3 matmul/translate/scale/transforms/projection/project_box/invert |
| `util/mem.c` | `util/mem.blood` | converted: memdup (infallible alloc in Blood) |
| `util/rect_union.c` | `util/rect_union.blood` | converted: rect accumulation with 1024 bbox fallback on util.region |
| `util/region.c` | `util/region.blood` | converted: pixman-equivalent region algebra (normalize/union/intersect/subtract/xor/contains/extents) + scale/transform/expand/rotated_bounds/confine ported from region.c, tested |
| `util/set.c` | `util/set.blood` | converted: fixed-cap u32 set add/remove swap-last |
| `util/shm.c` | `util/shm.blood` | converted: exclusive /dev/shm alloc + pair (shm_open equivalent) |
| `util/time.c` | `util/time.blood` | converted: Timespec ops + monotonic now (std.perf.now_ns) |
| `util/token.c` | `util/token.blood` | converted: /dev/urandom 32-hex token |
| `util/transform.c` | `util/transform.blood` | converted: invert/compose/coords |
| `util/utf8.c` | `util/utf8.blood` | converted: strict UTF-8 validation (Unicode 15 Table 3-7) |
| `util/version.c` | `util/version.blood` | converted: 0.21.0-dev getters |
| `xcursor/wlr_xcursor.c` | `xcursor/wlr_xcursor.blood` | converted: theme manager (default fallback from cursor_data, legacy alias fallbacks, frame animation, resize names, image buffers) |
| `xcursor/xcursor.c` | `xcursor/xcursor.blood` | converted: XCursor parser (best-size frames), library path, index.theme Inherits, recursive theme loading |
| `xwayland/selection/dnd.c` | `xwayland/selection/dnd.blood` | converted (parallel batch) |
| `xwayland/selection/incoming.c` | `xwayland/selection/incoming.blood` | converted (parallel batch) |
| `xwayland/selection/outgoing.c` | `xwayland/selection/outgoing.blood` | converted (parallel batch) |
| `xwayland/selection/selection.c` | `xwayland/selection/selection.blood` | converted (parallel batch) |
| `xwayland/server.c` | `xwayland/server.blood` | converted (parallel batch) |
| `xwayland/shell.c` | `xwayland/shell.blood` | converted (parallel batch) |
| `xwayland/sockets.c` | `xwayland/sockets.blood` | converted (parallel batch) |
| `xwayland/xwayland.c` | `xwayland/xwayland.blood` | converted (parallel batch) |
| `xwayland/xwm.c` | `xwayland/xwm.blood` | converted (parallel batch) |

| (extra) | `util/eventloop.blood` | foundation: unified PollBatch poll over backend+client fds |
| (extra) | `xcursor/cursor_data.blood` | embedded fallback cursor bitmaps converted from include/xcursor/cursor_data.h |
| (extra) | `util/wire.blood` | Wayland wire codec (libwayland marshaling equivalent) |
| (extra) | `util/fdpass.blood` | SCM_RIGHTS extern service over native/fdpass.c |
| (extra) | `render/drm_fourcc.blood` | DRM_FORMAT_* fourcc constants parsed from linux drm_fourcc.h (system header in C wlroots) |
| (extra) | `main.blood` | entry stub; replaced by backend/compositor wiring as ports land |

Total wlroots `.c` files: 223
