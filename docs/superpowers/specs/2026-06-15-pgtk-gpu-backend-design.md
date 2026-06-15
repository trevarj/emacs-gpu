# Native Wayland (pgtk) GPU backend — design

Date: 2026-06-15
Status: Approved design, pre-implementation

## Goal

Make the OpenGL/EGL GPU display backend work on the pure-GTK (pgtk) build under
**native Wayland**, with no XWayland, at **feature parity** with the existing
X11/OpenGL backend: text/faces, images, fringes, scrolling, inline video, GPU
cursor/scroll effects, and the pixel-parity test harness.

`--with-pgtk --with-gpu` becomes a supported configuration. The same sources
keep building the X11 GPU backend (`--with-x --with-gpu`) unchanged.

## Background: current architecture

The GPU backend is layered, and only the lowest layer is platform-bound:

- `src/gfxterm.c` + `src/gfxdrv.h` — platform-neutral drawing policy and the
  `struct gfx_driver` vtable. No platform types.
- `src/glterm.c` — EGL context, GLES3, FreeType glyph atlas, batching, present,
  swap-aging/dirty-ring, inline video. ~90% platform-neutral.
- `src/glfns.c` — the `gpu-*` Lisp builtins.

Critically, `gl_patch_terminal_rif` (glterm.c:2581) already operates on the
generic `FRAME_TERMINAL(f)->rif`: it copies whatever the platform RIF is, swaps
in the `gfx_*` functions, and saves the platform's originals in `gfx_fallback`
for unsupported-case fallback. The variable is named `gl_x_rif_copy` but the
logic is not X-specific. Pointed at the pgtk terminal it patches pgtk's cairo
RIF the same way, with cairo as the fallback. **No redisplay-routing changes are
needed.**

### Exhaustive X11 coupling (what must change)

1. `gl_global_init` (glterm.c:607,617,623) — EGL display from
   `x_display_list->display` + `EGL_PLATFORM_X11_KHR`.
2. `gl_present_to_window` (glterm.c:961,962,980-982) — `FRAME_X_WINDOW(f)` XID →
   `eglCreateWindowSurface`; X-style server-driven resize assumption.
3. `#include "xterm.h"` (glterm.c:86) and `FRAME_X_P` guards (glterm.c:959,961).
4. `glfns.c` — every `gpu-*` builtin guards on `FRAME_X_P` (lines 86, 167, 186,
   216, and the rest).
5. `configure.ac:5685` — `--with-gl` hard-errors without the X11 build.
6. `gl_free_frame_data` (glterm.c:2737) is defined but never wired into frame
   teardown (true on X today too; this design fixes it for pgtk and X).

### Why pgtk needs its own surface

pgtk's edit area is an `EmacsFixed` (a `GtkFixed` subclass) with no
Emacs-owned native window: glyphs are rendered into an offscreen cairo image
surface and blitted in the GTK `"draw"` signal callback (pgtkterm.c:6777,6831).
There is no GTK child window to attach EGL to, and GTK3's native-child-window
support on Wayland is unreliable. So we create and own a dedicated
`wl_subsurface` for the text area.

## Design decisions (approved)

- **Surface model: dedicated `wl_subsurface`** for the edit area (Approach A),
  using the **shared raw-EGL present path**. Rejected: rendering onto the
  toplevel surface (collides with GTK chrome); `GtkGLArea` (diverges the
  present/swap path from X and complicates zero-copy video).
- **Own the subsurface manually** via `wl_subcompositor`, rather than relying on
  GTK3 native child windows.
- **New file `src/glpgtk.c`** for the subsurface module, to keep platform
  `#ifdef`s out of `glterm.c`.
- **HiDPI:** integer `wl_surface_set_buffer_scale` in P1–P2; fractional-scale
  protocol is a P3 follow-up.

## Components

### 1. Platform abstraction in `glterm.c`

A small indirection (two function pointers, or a `switch` on
`FRAME_X_P`/`FRAME_PGTK_P`) chosen once at init. Two operations differ:

**EGL display bootstrap** (`gl_global_init`):

| | X11 | pgtk/Wayland |
|---|---|---|
| native display | `x_display_list->display` | `gdk_wayland_display_get_wl_display(gdpy)` |
| EGL platform | `EGL_PLATFORM_X11_KHR` | `EGL_PLATFORM_WAYLAND_KHR` |
| `EGL_SURFACE_TYPE` | `WINDOW \| PBUFFER` | `WINDOW` (keep PBUFFER/surfaceless fallback) |

Context creation, config selection, GLES binding, and the surfaceless fallback
stay shared.

**On-screen native window** (`gl_present_to_window`): behind
`gl_native_window(f)` returning an `EGLNativeWindowType`.
- X: the XID, as today.
- pgtk: a `wl_egl_window*` from `wl_egl_window_create(subsurface_surface, w, h)`.
  Resize is client-driven: the existing "window resized?" branch calls
  `wl_egl_window_resize(...)` instead of reading a server-reported size. The
  swap-aging/dirty-ring logic above it is untouched.

`#include "xterm.h"` becomes conditional alongside `pgtkterm.h`. The X-header
macros used in the present/update hooks (`MOUSE_HL_INFO`, `FRAME_MOUSE_UPDATE`)
exist for pgtk as well.

### 2. `src/glpgtk.c` — Wayland subsurface module (only substantial new code)

Owns the Wayland surface for a GPU'd pgtk frame; handle stored on
`struct gl_frame_data`.

- **Create:** toplevel `wl_surface` via `gdk_wayland_window_get_wl_surface` on
  the frame's GDK window; `wl_compositor` + `wl_subcompositor` via
  `gdk_wayland_display_get_wl_*`; create child `wl_surface` + `wl_subsurface`;
  set **desync**; `wl_subsurface_place_above` the parent; wrap with a
  `wl_egl_window`.
- **Geometry sync:** `wl_subsurface_set_position(x,y)` +
  `wl_egl_window_resize(w,h)` to the text-area rectangle (edit area minus
  menubar/toolbar/scrollbar regions), driven from pgtk's existing size/move
  handlers and the same geometry numbers pgtk computes for cairo.
- **Stacking vs. chrome:** GTK keeps drawing menubar/toolbar/scrollbars (real
  GtkWidgets) on the parent; the subsurface covers only the text rectangle, so
  there is no overlap. Child frames/tooltips/popups are separate toplevels, each
  getting its own subsurface through the same path.
- **Buffer scale / HiDPI:** `wl_surface_set_buffer_scale` from the GdkWindow
  scale factor; render the atlas at that scale (the frame-scale mechanism
  already exists). Fractional scale deferred to P3.
- **Damage & commit:** `eglSwapBuffers` on the subsurface; commit the parent on
  position change; reuse the existing dirty-region tracking for
  `wl_surface_damage_buffer`.
- **Teardown:** destroy `wl_egl_window`, `wl_subsurface`, `wl_surface`. Wire
  `gl_free_frame_data` into pgtk frame-resource cleanup (`pgtkterm.c`), closing
  the existing teardown leak.

### 3. Integration points (mechanical)

1. `glfns.c`: relax `if (!FRAME_X_P (f))` → `if (!FRAME_X_P (f) && !FRAME_PGTK_P
   (f))` across all `gpu-*` builtins.
2. Enable hook: `gpu-enable-for-frame` already calls `gl_enable_for_frame` +
   `gl_patch_terminal_rif`; with the guard relaxed it works for pgtk. Whatever
   elisp enables the backend for X frames extends to pgtk frames.
3. Input-time flush: replicate the `gfx_frame_gpu_p(f) → gfx_flush_display` hook
   (xterm.c:18050) in pgtk's `read_socket`/event path so deferred presents flush
   on input, matching X latency.
4. Expose/draw: the patched RIF bypasses the cairo blit for GPU frames; guard
   pgtk's `"draw"` signal handler to no-op when the frame is GPU'd (the server
   composites the GL subsurface).

### 4. Build system

- `configure.ac`: allow the GL objects when `window_system=pgtk` (remove the
  hard X11 requirement for that path); add `glpgtk.o` to `GL_OBJ` for pgtk
  builds; `EMACS_CHECK_MODULES` for `wayland-egl` in addition to `egl glesv2`.
- `--with-gpu` meta-flag unchanged; combined with `--with-pgtk` it resolves to
  the Wayland GL path instead of erroring. `--with-x --with-gpu` keeps working.

## Data flow (unchanged from X, except surface acquisition)

Redisplay → patched RIF → `gfx_draw_glyph_string` etc. (gfxterm.c policy) →
`gl_gfx_driver` vtable (glterm.c) → glyph atlas / batch → FBO render →
`gl_present_to_window` → `eglSwapBuffers` on the **subsurface** → server
composites subsurface over GTK-drawn chrome.

## Error handling

- EGL display / context / `wl_egl_window` creation failure → `gl_enable_for_frame`
  returns false; `gpu-enable-for-frame` errors; frame stays on the cairo path.
- Missing `wayland-egl` or subcompositor → backend reports unavailable
  (`gpu-backend-p` nil), cairo path used.
- Surface creation failure mid-run → present is skipped; the FBO still holds the
  frame (same contract as the X path at glterm.c:983).

## Testing

- Reuse the GPU-vs-cairo pixel-parity approach, now GPU-pgtk vs. cairo-pgtk,
  under a headless Wayland compositor (headless wlroots/weston, or niri) in the
  existing bench harness.
- Manual smoke under niri (the dev compositor): launch, resize, scroll, images,
  video, cursor effects, multi-frame, tooltips/child frames.

## Phasing (single spec, staged implementation plan)

- **P1** — `glpgtk.c` subsurface + EGL Wayland bootstrap + text/faces/cursor on
  screen end-to-end (riskiest path proven first).
- **P2** — images, fringes, scroll-blit, geometry/resize robustness.
- **P3** — inline video (GStreamer path already neutral once the texture target
  exists), GPU cursor/scroll effects, integer→fractional buffer-scale HiDPI.
- **P4** — parity test harness + bench integration.

## Constraints / non-goals

- Do not break or diverge the X11 GPU backend; shared code stays shared.
- GTK3 pgtk only (matches upstream Emacs pgtk); GTK4 is out of scope.
- Fractional-scale protocol beyond integer buffer-scale is P3, not a blocker.
- XWayland is the existing interim path and remains available; this design
  targets native Wayland.

## Risks

- GTK3/Wayland subsurface stacking and damage interaction with GTK-drawn chrome;
  mitigated by owning the subsurface and confining it to the text rectangle.
- Geometry sync drift between our subsurface and GTK layout during rapid
  resize/move; mitigated by driving position/size from the same numbers pgtk
  already computes for cairo.
- Compositor variance in subsurface/`wl_egl_window` behavior; primary target is
  wlroots (niri), with the cairo fallback always available.
