/* glpgtk.h --- Wayland subsurface backing for the pgtk GPU backend. */
#ifndef EMACS_GLPGTK_H
#define EMACS_GLPGTK_H
#include <config.h>
#ifdef HAVE_GFX_GL_PGTK
#include <wayland-egl.h>
struct frame;

/* Ensure F has a child wl_subsurface + wl_egl_window.  (x,y) is the origin
   in the parent surface's logical coordinates; (w,h) is the buffer size in
   physical pixels; SCALE is the integer buffer scale (1 on lodpi, 2 on
   HiDPI).  Returns the wl_egl_window to use as EGLNativeWindowType, or NULL
   on failure.  */
struct wl_egl_window *gl_pgtk_ensure_window (struct frame *f, int x, int y,
                                             int w, int h, int scale);
/* Resize the existing window to (w,h); no-op if unchanged. */
void gl_pgtk_resize (struct frame *f, int w, int h);
/* Commit the parent surface (call after position changes). */
void gl_pgtk_commit_parent (struct frame *f);
/* Event-driven vsync: gl_pgtk_frame_ready returns false while F's previous
   frame is still in flight (caller defers the present); gl_pgtk_arm_frame
   arms a wl_surface.frame callback just after the swap. */
bool gl_pgtk_frame_ready (struct frame *f);
void gl_pgtk_arm_frame (struct frame *f);
/* Destroy all Wayland objects for F. */
void gl_pgtk_destroy (struct frame *f);
#endif
#endif /* EMACS_GLPGTK_H */
