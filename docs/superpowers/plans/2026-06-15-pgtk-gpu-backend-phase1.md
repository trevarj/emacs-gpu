# Native Wayland (pgtk) GPU backend — Phase 1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Render an Emacs pgtk frame's text/faces/cursor through the OpenGL GPU backend on native Wayland (no XWayland), proving the `wl_subsurface` + EGL + present path end-to-end.

**Architecture:** Reuse the platform-neutral `gfxterm.c` policy and `gl_patch_terminal_rif` unchanged. Add a per-platform branch to the two X11-bound EGL functions in `glterm.c` (`gl_global_init`, `gl_present_to_window`). Add a new `src/glpgtk.c` that owns a dedicated `wl_subsurface` over the frame's text area and wraps it in a `wl_egl_window`. Relax the `FRAME_X_P` guards in `glfns.c` to accept pgtk frames.

**Tech Stack:** C, EGL/OpenGL ES 3, Wayland (`wayland-egl`, `wl_subcompositor`), GTK3/GDK Wayland (`gdk_wayland_*`), GNU Emacs pgtk build, Guix shell, niri (wlroots) for on-screen testing.

**Reference spec:** `docs/superpowers/specs/2026-06-15-pgtk-gpu-backend-design.md`

**Verification note (graphics domain):** Pure unit TDD does not fit GPU/Wayland surface code. The "test" for each task is the tightest observable check available: a successful configure with the right defines, a clean build of the target objects, `gpu-backend-p` returning `t` under a native-Wayland (no-`DISPLAY`) Emacs, and a final on-screen smoke render under niri. Each task ends with a commit.

**Environment for all build/run steps:** run inside
`guix shell -D emacs -m manifest.scm -- <cmd>` from the repo root. On-screen runs
additionally need `env -u EMACSLOADPATH -u XAUTHORITY` and a Wayland display.

---

### Task 1: Build system — Wayland EGL deps + allow `--with-pgtk --with-gpu`

**Files:**
- Modify: `manifest.scm`
- Modify: `configure.ac:5681-5694` (the `--with-gl` block) and `configure.ac:5696` (`GL_OBJ`)

- [ ] **Step 1: Add the Wayland EGL dev package to the manifest**

Edit `manifest.scm` to add `wayland` (provides `wayland-egl.pc`) to the list. The
list should read (additions in context):

```scheme
(specifications->manifest
 (list "mesa"
       "libglvnd"
       "wayland"
       "gstreamer"
       "gst-plugins-base"
       "gst-plugins-good"
       "pkg-config"
       "autoconf"
       "automake"
       "texinfo"
       "make"
       "gcc-toolchain"))
```

- [ ] **Step 2: Relax the X11-only guard in `configure.ac`**

Read `configure.ac:5681-5716` first. Replace the hard X11 requirement so the GL
backend is allowed on either X11 or pgtk. Change this block (currently at
`configure.ac:5685-5687`):

```m4
  if test "${HAVE_X_WINDOWS}" != yes; then
    AC_MSG_ERROR([--with-gl requires the X11 build (do not pass --without-x).])
  fi
```

to:

```m4
  if test "${HAVE_X_WINDOWS}" != yes && test "${window_system}" != pgtk; then
    AC_MSG_ERROR([--with-gl requires the X11 or pgtk build.])
  fi
```

- [ ] **Step 3: Detect `wayland-egl` and add the pgtk GL object**

After the existing `EMACS_CHECK_MODULES([GFX_GL], [egl glesv2], ...)` call
(`configure.ac:5691-5694`), add a pgtk-only Wayland-EGL check and extend
`GL_OBJ`. Insert immediately after that `EMACS_CHECK_MODULES` block:

```m4
  if test "${window_system}" = pgtk; then
    EMACS_CHECK_MODULES([GFX_WL], [wayland-egl],
      [HAVE_GFX_WL=yes],
      [AC_MSG_ERROR([--with-gl on pgtk requires wayland-egl development files.])])
    GL_LIBS="$GL_LIBS $GFX_WL_LIBS"
    CFLAGS="$CFLAGS $GFX_WL_CFLAGS"
    AC_DEFINE([HAVE_GFX_GL_PGTK], [1],
      [Define to 1 when the OpenGL GPU backend targets the pgtk/Wayland build.])
  fi
```

Then change the `GL_OBJ` assignment (`configure.ac:5696`) from:

```m4
    GL_OBJ="gfxterm.o glterm.o glfns.o"
```

to:

```m4
    GL_OBJ="gfxterm.o glterm.o glfns.o"
    if test "${window_system}" = pgtk; then
      GL_OBJ="$GL_OBJ glpgtk.o"
    fi
```

- [ ] **Step 4: Add `glpgtk.c` to the source/object lists**

Read `src/Makefile.in` and find the line listing `glterm.o`/`glfns.o` style GL
objects (search for `GL_OBJ` usage — it is substituted from configure, so the
object is already wired via `GL_OBJ`). No Makefile edit is required if `GL_OBJ`
is the single source of truth; confirm by grepping:

Run: `guix shell -D emacs -m manifest.scm -- sh -c 'grep -n "GL_OBJ" src/Makefile.in'`
Expected: a line referencing `$(GL_OBJ)` in the object list. If `glpgtk.o` is
covered transitively by `$(GL_OBJ)`, nothing else is needed.

- [ ] **Step 5: Create a stub `src/glpgtk.c` so the build links**

Create `src/glpgtk.c` with a minimal translation unit (filled in by Task 3):

```c
/* glpgtk.c --- Wayland wl_subsurface backing for the pgtk GPU backend. */
#include <config.h>

#ifdef HAVE_GFX_GL_PGTK
/* Implementation added in Task 3. */
#endif
```

- [ ] **Step 6: Regenerate configure and configure the pgtk GPU build**

Run:
```bash
guix shell -D emacs -m manifest.scm -- sh -c './autogen.sh && ./configure --with-pgtk --with-gpu'
```
Expected: configure completes; no "requires the X11" error.

- [ ] **Step 7: Verify the right defines and objects are selected**

Run:
```bash
guix shell -D emacs -m manifest.scm -- sh -c 'grep -E "HAVE_GFX_GL|HAVE_GFX_GL_PGTK|HAVE_PGTK|HAVE_X_WINDOWS" src/config.h; grep -E "^GL_OBJ" src/Makefile'
```
Expected: `HAVE_GFX_GL 1`, `HAVE_GFX_GL_PGTK 1`, `HAVE_PGTK 1`, no
`HAVE_X_WINDOWS`; `GL_OBJ` includes `glpgtk.o`.

- [ ] **Step 8: Build (stub) to confirm it links**

Run: `guix shell -D emacs -m manifest.scm -- sh -c 'make -j"$(nproc)"'`
Expected: build completes, `src/emacs` produced.

- [ ] **Step 9: Commit**

```bash
git add manifest.scm configure.ac src/glpgtk.c
git commit -S -m "build(gpu): allow --with-pgtk --with-gpu and add glpgtk stub

- detect wayland-egl on the pgtk GL path; define HAVE_GFX_GL_PGTK
- add glpgtk.o to GL_OBJ for pgtk builds
- relax the --with-gl X11-only guard to accept window_system=pgtk"
```

---

### Task 2: EGL display bootstrap on Wayland

**Files:**
- Modify: `src/glterm.c` — includes near line 86; `gl_global_init` (594-695); the
  `g_dpy_is_x11` flag and its uses.

- [ ] **Step 1: Add the pgtk/Wayland includes**

Read `src/glterm.c:80-90`. After the existing `#include "xterm.h"`, add a pgtk
branch so the file compiles in both builds. Replace the single include with:

```c
#ifdef HAVE_PGTK
#include "pgtkterm.h"
#include <gdk/gdkwayland.h>
#include <wayland-egl.h>
#else
#include "xterm.h"
#endif
```

- [ ] **Step 2: Generalize the on-screen-display flag**

Find the declaration of `g_dpy_is_x11` (search `g_dpy_is_x11` in `src/glterm.c`).
Add, next to it, a neutral flag that means "the EGL display can create window
surfaces":

```c
static bool g_dpy_onscreen = false;   /* display supports window surfaces */
```

Leave `g_dpy_is_x11` in place (X-only code paths may still read it); set
`g_dpy_onscreen = true` everywhere `g_dpy_is_x11 = true` is currently set
(glterm.c:619 and 625).

- [ ] **Step 3: Add the Wayland display branch to `gl_global_init`**

Read `src/glterm.c:602-631`. Under `#ifdef HAVE_PGTK`, obtain the Wayland display
from GDK and use the Wayland EGL platform. Replace the X-display acquisition
(lines 607-625) with a platform-conditional version:

```c
#ifdef HAVE_PGTK
  struct wl_display *wldpy = NULL;
  GdkDisplay *gdpy = gdk_display_get_default ();
  if (gdpy && GDK_IS_WAYLAND_DISPLAY (gdpy))
    wldpy = gdk_wayland_display_get_wl_display (gdpy);
  if (getenv ("GL_FORCE_SURFACELESS"))
    wldpy = NULL;
  if (wldpy && get_dpy)
    {
      g_dpy = get_dpy (EGL_PLATFORM_WAYLAND_KHR, wldpy, NULL);
      if (g_dpy != EGL_NO_DISPLAY)
        g_dpy_onscreen = true;
    }
#else
  Display *xdpy = x_display_list ? x_display_list->display : NULL;
  if (getenv ("GL_FORCE_SURFACELESS"))
    xdpy = NULL;
  if (xdpy && get_dpy)
    {
      g_dpy = get_dpy (EGL_PLATFORM_X11_KHR, xdpy, NULL);
      if (g_dpy != EGL_NO_DISPLAY)
        { g_dpy_is_x11 = true; g_dpy_onscreen = true; }
    }
  if (g_dpy == EGL_NO_DISPLAY && xdpy)
    {
      g_dpy = eglGetDisplay ((EGLNativeDisplayType) xdpy);
      if (g_dpy != EGL_NO_DISPLAY)
        { g_dpy_is_x11 = true; g_dpy_onscreen = true; }
    }
#endif
```

Leave the surfaceless fallback (lines 627-631) unchanged — it runs for both
platforms when no on-screen display was obtained.

- [ ] **Step 4: Enable the window config bit when on-screen**

Change the EGL config attribute (glterm.c:638) from keying on `g_dpy_is_x11` to
`g_dpy_onscreen`:

```c
    EGL_SURFACE_TYPE, g_dpy_onscreen ? (EGL_WINDOW_BIT | EGL_PBUFFER_BIT)
                                     : EGL_PBUFFER_BIT,
```

- [ ] **Step 5: Build**

Run: `guix shell -D emacs -m manifest.scm -- sh -c 'make -j"$(nproc)"'`
Expected: clean build.

- [ ] **Step 6: Verify EGL initializes under native Wayland**

Launch a no-`DISPLAY` (native Wayland) Emacs and query the backend:
```bash
guix shell -D emacs -m manifest.scm -- env -u EMACSLOADPATH -u XAUTHORITY -u DISPLAY \
  GDK_BACKEND=wayland WAYLAND_DISPLAY=wayland-1 XDG_RUNTIME_DIR=/run/user/$(id -u) \
  ./src/emacs -Q --batch --eval '(princ (gpu-backend-p))'
```
Expected: prints `t` (EGL came up via the Wayland platform with no X connection).

- [ ] **Step 7: Commit**

```bash
git add src/glterm.c
git commit -S -m "feat(gpu): bring up EGL via the Wayland platform on pgtk

- acquire wl_display from GDK and use EGL_PLATFORM_WAYLAND_KHR
- generalize the on-screen flag (g_dpy_onscreen) so window configs are
  selected on both X11 and Wayland"
```

---

### Task 3: `glpgtk.c` — the `wl_subsurface` module

**Files:**
- Modify: `src/glpgtk.c` (fill in the stub from Task 1)
- Create: `src/glpgtk.h` (declarations consumed by `glterm.c`)
- Modify: `src/glterm.c` — add a `wl_egl_window *wl_win` and `struct wl_surface
  *wl_surf`/`struct wl_subsurface *wl_sub` to `struct gl_frame_data` (485-530)

- [ ] **Step 1: Add Wayland handles to `struct gl_frame_data`**

In `src/glterm.c:494-496`, alongside `EGLSurface surf;`, add (guarded so the X
build is unaffected):

```c
#ifdef HAVE_PGTK
  struct wl_surface   *wl_surf;   /* our child surface (NULL = none) */
  struct wl_subsurface *wl_sub;   /* its subsurface role object */
  struct wl_egl_window *wl_win;   /* EGLNativeWindowType for `surf' */
  int wl_x, wl_y;                 /* last committed subsurface position */
#endif
```

- [ ] **Step 2: Declare the module interface in `src/glpgtk.h`**

Create `src/glpgtk.h`:

```c
/* glpgtk.h --- Wayland subsurface backing for the pgtk GPU backend. */
#ifndef EMACS_GLPGTK_H
#define EMACS_GLPGTK_H
#include <config.h>
#ifdef HAVE_GFX_GL_PGTK
#include <wayland-egl.h>
struct frame;

/* Ensure F has a child wl_subsurface + wl_egl_window sized (w,h) at the
   text-area origin (x,y), all in physical pixels.  Returns the
   wl_egl_window to use as EGLNativeWindowType, or NULL on failure.  */
struct wl_egl_window *gl_pgtk_ensure_window (struct frame *f, int x, int y,
                                             int w, int h);
/* Resize the existing window to (w,h); no-op if unchanged. */
void gl_pgtk_resize (struct frame *f, int w, int h);
/* Commit the parent surface (call after position changes). */
void gl_pgtk_commit_parent (struct frame *f);
/* Destroy all Wayland objects for F. */
void gl_pgtk_destroy (struct frame *f);
#endif
#endif /* EMACS_GLPGTK_H */
```

- [ ] **Step 3: Implement the module**

Replace the body of `src/glpgtk.c` with:

```c
/* glpgtk.c --- Wayland wl_subsurface backing for the pgtk GPU backend. */
#include <config.h>

#ifdef HAVE_GFX_GL_PGTK
#include "lisp.h"
#include "frame.h"
#include "pgtkterm.h"
#include "glpgtk.h"
#include <gdk/gdkwayland.h>
#include <wayland-client.h>
#include <wayland-egl.h>

/* Per-frame Wayland objects live on struct gl_frame_data (glterm.c); this
   module reaches them through small accessors there.  To avoid a circular
   include we keep our own side table keyed by frame.  */
#define GL_PGTK_MAX 64
struct gl_pgtk_rec {
  struct frame *f;
  struct wl_surface *surf;
  struct wl_subsurface *sub;
  struct wl_egl_window *win;
  int x, y, w, h;
};
static struct gl_pgtk_rec g_recs[GL_PGTK_MAX];

static struct gl_pgtk_rec *
rec_for (struct frame *f, bool create)
{
  for (int i = 0; i < GL_PGTK_MAX; i++)
    if (g_recs[i].f == f) return &g_recs[i];
  if (!create) return NULL;
  for (int i = 0; i < GL_PGTK_MAX; i++)
    if (!g_recs[i].f) { g_recs[i].f = f; return &g_recs[i]; }
  return NULL;
}

/* GDK gives us the toplevel wl_surface and the global registry objects. */
static struct wl_surface *
parent_surface (struct frame *f)
{
  GdkWindow *gw = gtk_widget_get_window (FRAME_GTK_WIDGET (f));
  if (!gw) gw = gtk_widget_get_window (FRAME_GTK_OUTER_WIDGET (f));
  if (!gw || !GDK_IS_WAYLAND_WINDOW (gw)) return NULL;
  return gdk_wayland_window_get_wl_surface (gw);
}

static struct wl_compositor *
wl_comp (void)
{
  GdkDisplay *d = gdk_display_get_default ();
  return d && GDK_IS_WAYLAND_DISPLAY (d)
    ? gdk_wayland_display_get_wl_compositor (GDK_WAYLAND_DISPLAY (d)) : NULL;
}

/* GTK does not expose wl_subcompositor; bind it from the registry once. */
static struct wl_subcompositor *g_subcomp;
static void
reg_global (void *data, struct wl_registry *reg, uint32_t name,
            const char *iface, uint32_t ver)
{
  (void) data; (void) ver;
  if (!strcmp (iface, "wl_subcompositor"))
    g_subcomp = wl_registry_bind (reg, name, &wl_subcompositor_interface, 1);
}
static void reg_remove (void *d, struct wl_registry *r, uint32_t n)
{ (void) d; (void) r; (void) n; }
static const struct wl_registry_listener reg_listener =
  { reg_global, reg_remove };

static struct wl_subcompositor *
wl_subcomp (void)
{
  if (g_subcomp) return g_subcomp;
  GdkDisplay *d = gdk_display_get_default ();
  if (!d || !GDK_IS_WAYLAND_DISPLAY (d)) return NULL;
  struct wl_display *dpy = gdk_wayland_display_get_wl_display (GDK_WAYLAND_DISPLAY (d));
  struct wl_registry *reg = wl_display_get_registry (dpy);
  wl_registry_add_listener (reg, &reg_listener, NULL);
  wl_display_roundtrip (dpy);
  return g_subcomp;
}

struct wl_egl_window *
gl_pgtk_ensure_window (struct frame *f, int x, int y, int w, int h)
{
  if (w < 1) w = 1;
  if (h < 1) h = 1;
  struct gl_pgtk_rec *r = rec_for (f, true);
  if (!r) return NULL;

  if (!r->surf)
    {
      struct wl_surface *parent = parent_surface (f);
      struct wl_compositor *comp = wl_comp ();
      struct wl_subcompositor *sc = wl_subcomp ();
      if (!parent || !comp || !sc) return NULL;
      r->surf = wl_compositor_create_surface (comp);
      if (!r->surf) return NULL;
      r->sub = wl_subcompositor_get_subsurface (sc, r->surf, parent);
      if (!r->sub) { wl_surface_destroy (r->surf); r->surf = NULL; return NULL; }
      wl_subsurface_set_desync (r->sub);
      wl_subsurface_place_above (r->sub, parent);
      r->win = wl_egl_window_create (r->surf, w, h);
      if (!r->win)
        {
          wl_subsurface_destroy (r->sub); wl_surface_destroy (r->surf);
          r->sub = NULL; r->surf = NULL; return NULL;
        }
      r->w = w; r->h = h;
    }

  if (r->x != x || r->y != y)
    {
      wl_subsurface_set_position (r->sub, x, y);
      r->x = x; r->y = y;
    }
  if (r->w != w || r->h != h)
    {
      wl_egl_window_resize (r->win, w, h, 0, 0);
      r->w = w; r->h = h;
    }
  return r->win;
}

void
gl_pgtk_resize (struct frame *f, int w, int h)
{
  struct gl_pgtk_rec *r = rec_for (f, false);
  if (r && r->win && (r->w != w || r->h != h))
    { wl_egl_window_resize (r->win, w < 1 ? 1 : w, h < 1 ? 1 : h, 0, 0);
      r->w = w; r->h = h; }
}

void
gl_pgtk_commit_parent (struct frame *f)
{
  struct wl_surface *parent = parent_surface (f);
  if (parent) wl_surface_commit (parent);
}

void
gl_pgtk_destroy (struct frame *f)
{
  struct gl_pgtk_rec *r = rec_for (f, false);
  if (!r) return;
  if (r->win) wl_egl_window_destroy (r->win);
  if (r->sub) wl_subsurface_destroy (r->sub);
  if (r->surf) wl_surface_destroy (r->surf);
  memset (r, 0, sizeof *r);
}
#endif /* HAVE_GFX_GL_PGTK */
```

- [ ] **Step 4: Build the module**

Run: `guix shell -D emacs -m manifest.scm -- sh -c 'make -j"$(nproc)"'`
Expected: `glpgtk.o` compiles and links; `src/emacs` builds.

- [ ] **Step 5: Commit**

```bash
git add src/glpgtk.c src/glpgtk.h src/glterm.c
git commit -S -m "feat(gpu): wl_subsurface module for the pgtk GPU edit area

- create/resize/destroy a child wl_subsurface + wl_egl_window over the
  text rect, bound above the GTK-drawn parent surface
- bind wl_subcompositor from the registry (GTK does not expose it)"
```

---

### Task 4: Route `gl_present_to_window` to the Wayland surface

**Files:**
- Modify: `src/glterm.c` — `gl_present_to_window` (957-993) and its
  surface-creation branch (971-990).

- [ ] **Step 1: Add a native-window helper**

Above `gl_present_to_window` (glterm.c:957), add a platform helper that returns
the `EGLNativeWindowType` for F and the target physical size:

```c
/* Return the native window for F's on-screen present, and its physical
   (w,h).  X: the frame's window XID.  pgtk: a wl_egl_window over the text
   area.  Returns 0/NULL when unavailable.  */
static EGLNativeWindowType
gl_native_window (struct frame *f, int *w, int *h)
{
#ifdef HAVE_PGTK
  int pw = FRAME_PIXEL_WIDTH (f), ph = FRAME_PIXEL_HEIGHT (f);
  /* Text area origin/size: full frame minus internal border.  Chrome
     (menu/tool/scrollbars) is GTK-drawn on the parent and excluded by the
     origin offset; refined in Phase 2.  */
  int bx = FRAME_INTERNAL_BORDER_WIDTH (f);
  int by = FRAME_INTERNAL_BORDER_WIDTH (f);
  int tw = pw - 2 * bx, th = ph - 2 * by;
  struct wl_egl_window *win = gl_pgtk_ensure_window (f, bx, by, tw, th);
  if (w) *w = tw;
  if (h) *h = th;
  return (EGLNativeWindowType) win;
#else
  if (!FRAME_X_P (f)) return (EGLNativeWindowType) 0;
  Window xwin = FRAME_X_WINDOW (f);
  if (w) *w = FRAME_PIXEL_WIDTH (f);
  if (h) *h = FRAME_PIXEL_HEIGHT (f);
  return (EGLNativeWindowType) xwin;
#endif
}
```

Add `#include "glpgtk.h"` under the `HAVE_PGTK` include block from Task 2.

- [ ] **Step 2: Generalize the present guard**

Replace the entry guard of `gl_present_to_window` (glterm.c:959-963):

```c
  if (!g_dpy_onscreen) return;
  struct frame *f = fd->f;
#ifdef HAVE_PGTK
  if (!f || !FRAME_PGTK_P (f)) return;
#else
  if (!f || !FRAME_X_P (f)) return;
#endif
  int nat_w = 0, nat_h = 0;
  EGLNativeWindowType nwin = gl_native_window (f, &nat_w, &nat_h);
  if (!nwin) return;
```

- [ ] **Step 3: Use the native handle for surface (re)creation**

Replace the X-specific surface block (glterm.c:971-982) so it keys on the
native handle rather than an XID. Read 970-990 first, then replace 971-982 with:

```c
  if (fd->surf == EGL_NO_SURFACE || fd->surf_win != (unsigned long) nwin)
    {
      if (fd->surf != EGL_NO_SURFACE)
        {
          if (g_bound_known && g_bound_surf == fd->surf)
            { eglMakeCurrent (g_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, g_ctx);
              g_bound_surf = EGL_NO_SURFACE; }
          eglDestroySurface (g_dpy, fd->surf);
        }
      fd->surf = eglCreateWindowSurface (g_dpy, g_cfg,
                                         (EGLNativeWindowType) nwin, NULL);
      fd->surf_win = (unsigned long) nwin;
```

The remainder of that block (the swap-ring poison loop at 983-989) is unchanged.

- [ ] **Step 4: Keep the Wayland buffer sized on resize**

On pgtk, after the surface exists, ensure the `wl_egl_window` tracks the text
size. Immediately before `gl_bind_surface (fd->surf)` (glterm.c:992) add:

```c
#ifdef HAVE_PGTK
  gl_pgtk_resize (f, nat_w, nat_h);
#endif
```

- [ ] **Step 5: Build**

Run: `guix shell -D emacs -m manifest.scm -- sh -c 'make -j"$(nproc)"'`
Expected: clean build.

- [ ] **Step 6: Commit**

```bash
git add src/glterm.c
git commit -S -m "feat(gpu): present pgtk GPU frames to the wl_subsurface

- gl_native_window() abstracts XID (X) vs wl_egl_window (pgtk)
- present guard and surface (re)creation key on the native handle
- resize the wl_egl_window to the text rect each present"
```

---

### Task 5: Enable the backend for pgtk frames + suppress the cairo blit

**Files:**
- Modify: `src/glfns.c` — relax `FRAME_X_P` guards (86, 167, 186, 216, …)
- Modify: `src/pgtkterm.c` — the `"draw"` signal handler (6777/6831) to no-op on
  GPU frames; frame-resource free to call teardown; input flush hook.

- [ ] **Step 1: Relax the enable guard in `glfns.c`**

Read `src/glfns.c:80-100`. Change the guard in `Fgl_enable_for_frame` (line 86)
from:

```c
  if (!FRAME_X_P (f))
```

to:

```c
  if (!FRAME_X_P (f) && !FRAME_PGTK_P (f))
```

- [ ] **Step 2: Relax the remaining `gpu-*` guards**

Apply the same replacement to every other `if (!FRAME_X_P (f))` /
`if (!FRAME_X_P (f)) return Qnil;` in `src/glfns.c`. Find them:

Run: `guix shell -D emacs -m manifest.scm -- sh -c 'grep -n "FRAME_X_P" src/glfns.c'`

For each match, replace `FRAME_X_P (f)` with `(FRAME_X_P (f) || FRAME_PGTK_P (f))`,
preserving the surrounding `!`/`return` form. (P1 only needs enable + capture to
work, but relaxing all of them now keeps the file consistent and avoids a
half-ported builtin set.)

- [ ] **Step 3: No-op the cairo blit on GPU frames**

Read the `"draw"` signal handler connected at `src/pgtkterm.c:6777` (find its
function — search upward for the `static gboolean ..._draw_cb`/handler it
connects). At the top of that handler, return early when the frame is GPU'd so
GTK does not blit the (now unused) cairo surface over the GL subsurface:

```c
  {
    struct frame *f = pgtk_any_window_to_frame (gtk_widget_get_window (widget));
    if (f && gfx_frame_gpu_p (f))
      return TRUE;   /* GL subsurface is composited by the server */
  }
```

Add `#include "gfxdrv.h"` near the top of `src/pgtkterm.c` if not already
present (it declares `gfx_frame_gpu_p`).

Run first: `guix shell -D emacs -m manifest.scm -- sh -c 'grep -n "gfxdrv.h\|pgtk_any_window_to_frame\|g_signal_connect.*\"draw\"" src/pgtkterm.c'`
to confirm the exact handler name and the frame-lookup helper, and adapt the
snippet to the real handler signature (`widget`, `cr`, `user_data`).

- [ ] **Step 4: Wire teardown**

Find pgtk's frame-resource free (search `pgtk_free_frame_resources` in
`src/pgtkterm.c`). Add, near where other per-frame GPU/cairo state is released:

```c
#ifdef HAVE_GFX_GL_PGTK
  if (gl_get_frame_data (f))
    {
      gl_free_frame_data (f);
      gl_pgtk_destroy (f);
    }
#endif
```

Add `extern void gl_free_frame_data (struct frame *);` via the existing glterm
declarations header if not visible, plus `#include "glpgtk.h"`. Confirm
`gl_free_frame_data` is declared:

Run: `guix shell -D emacs -m manifest.scm -- sh -c 'grep -rn "gl_free_frame_data" src/*.h src/glterm.c'`

If it is `static` in `glterm.c`, make it non-static and add a declaration to the
glterm-facing header used by `glfns.c` (search how `gl_enable_for_frame` is
declared and mirror it).

- [ ] **Step 5: Replicate the input-time flush hook**

Read `src/xterm.c:18044-18054` (the `gfx_frame_gpu_p (f) → gfx_flush_display`
block). Find pgtk's input handler equivalent (search `pgtk_read_socket` in
`src/pgtkterm.c`) and add the same flush near the end of event processing:

```c
  {
    struct frame *f = some_event_frame;   /* the frame handled this pass */
    if (f && gfx_frame_gpu_p (f))
      gfx_flush_display (f);
  }
```

Adapt `some_event_frame` to the frame variable already in scope in that handler.

- [ ] **Step 6: Build**

Run: `guix shell -D emacs -m manifest.scm -- sh -c 'make -j"$(nproc)"'`
Expected: clean build.

- [ ] **Step 7: Commit**

```bash
git add src/glfns.c src/pgtkterm.c src/glterm.c
git commit -S -m "feat(gpu): enable the GPU backend on pgtk frames

- accept pgtk frames in the gpu-* builtins
- skip the cairo draw-signal blit on GPU frames (server composites the
  GL subsurface)
- wire gl_free_frame_data + gl_pgtk_destroy into pgtk frame teardown
- flush deferred presents on input, matching the X path"
```

---

### Task 6: End-to-end on-screen smoke under niri

**Files:** none (verification + docs)

- [ ] **Step 1: Launch a native-Wayland GPU frame and enable the backend**

Run:
```bash
guix shell -D emacs -m manifest.scm -- env -u EMACSLOADPATH -u XAUTHORITY -u DISPLAY \
  GDK_BACKEND=wayland WAYLAND_DISPLAY=wayland-1 XDG_RUNTIME_DIR=/run/user/$(id -u) \
  ./src/emacs -Q --eval '(progn (gpu-enable-for-frame) (insert "pgtk GPU: hello\n") (dotimes (i 40) (insert (format "line %d the quick brown fox\n" i))))' \
  >/tmp/pgtk-gpu.log 2>&1 &
sleep 6
```

- [ ] **Step 2: Confirm the process is up with no EGL/Wayland errors**

Run: `cat /tmp/pgtk-gpu.log; pgrep -af "[s]rc/emacs"`
Expected: no `eglCreateWindowSurface` / `wl_` errors; an emacs process running.

- [ ] **Step 3: Capture and eyeball the frame**

Run:
```bash
guix shell grim -- env WAYLAND_DISPLAY=wayland-1 XDG_RUNTIME_DIR=/run/user/$(id -u) \
  grim /tmp/pgtk-gpu-shot.png
```
Open `/tmp/pgtk-gpu-shot.png`. Expected: the inserted text renders in the Emacs
frame (GPU path); chrome (modeline, menubar if enabled) present and not
corrupted; resizing the window keeps text correct.

- [ ] **Step 4: Confirm it is actually the GPU path, not cairo fallback**

Run (same env as Step 1, batch):
```bash
... ./src/emacs -Q --eval '(progn (gpu-enable-for-frame) (princ (gpu-opengl-p)))' --batch
```
Expected: prints `t` (the GL driver is active for the frame).

- [ ] **Step 5: Record Phase 1 status in the spec**

Append a short "Phase 1: done" note (date + commit hash) to
`docs/superpowers/specs/2026-06-15-pgtk-gpu-backend-design.md` under Phasing.

- [ ] **Step 6: Commit**

```bash
git add docs/superpowers/specs/2026-06-15-pgtk-gpu-backend-design.md
git commit -S -m "docs(gpu): mark pgtk GPU backend Phase 1 complete"
```

---

## Self-Review

**Spec coverage (Phase 1 scope):**
- Surface model (wl_subsurface) → Task 3. ✓
- EGL Wayland bootstrap → Task 2. ✓
- Native-window abstraction / present → Task 4. ✓
- FRAME_X_P guard relaxation → Task 5 Steps 1-2. ✓
- Cairo-blit suppression → Task 5 Step 3. ✓
- Teardown wiring (gl_free_frame_data) → Task 5 Step 4. ✓
- Input-time flush → Task 5 Step 5. ✓
- Build system / wayland-egl → Task 1. ✓
- On-screen smoke → Task 6. ✓
- Deferred to later phases (correctly out of P1): images/fringes/scroll (P2),
  video/effects/HiDPI fractional (P3), parity harness (P4). ✓

**Type/name consistency:** `gl_pgtk_ensure_window`, `gl_pgtk_resize`,
`gl_pgtk_commit_parent`, `gl_pgtk_destroy` match between `glpgtk.h` (Task 3
Step 2), `glpgtk.c` (Step 3), and callers in `glterm.c` (Task 4). `g_dpy_onscreen`
introduced in Task 2 Step 2 and used in Tasks 2/4. `gl_native_window` defined and
used in Task 4. `HAVE_GFX_GL_PGTK` defined in Task 1 Step 3 and gated on in Tasks
3-5.

**Known investigate-then-adapt steps (not placeholders — exact code depends on
local signatures the worker must read first):** the pgtk `"draw"` handler
signature (Task 5 Step 3) and `pgtk_read_socket` frame variable (Task 5 Step 5).
Both name the exact file, search term, and the precise code to insert; only the
surrounding identifier is adapted from the grep result.
