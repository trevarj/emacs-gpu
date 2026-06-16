/* glpgtk.c --- Wayland wl_subsurface backing for the pgtk GPU backend. */
#include <config.h>

#ifdef HAVE_GFX_GL_PGTK
#include <string.h>
#include "lisp.h"
#include "frame.h"
#include "pgtkterm.h"
#include "glpgtk.h"
#include <gdk/gdkwayland.h>
#include <wayland-client.h>
#include <wayland-egl.h>

/* Per-frame Wayland objects.  Kept in a side table keyed by frame so this
   module does not need glterm.c's struct gl_frame_data layout.  */
#define GL_PGTK_MAX 64
struct gl_pgtk_rec {
  struct frame *f;
  struct wl_surface *surf;
  struct wl_subsurface *sub;
  struct wl_egl_window *win;
  int x, y, w, h, scale;
  struct wl_callback *frame_cb;   /* in-flight wl_surface.frame callback */
  bool frame_ready;               /* compositor ready for the next frame */
  bool armed;                     /* a frame callback has ever been armed */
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

/* The toplevel wl_surface GTK draws the frame's chrome onto. */
/* The wl_surface our subsurface attaches to.  In GTK3/Wayland the edit
   widget's child GdkWindow has no wl_surface of its own; GDK returns the
   toplevel's shared surface for it (confirmed: edit and outer resolve to the
   same wl_surface), which is exactly the surface GTK draws the chrome onto.  */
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
  struct wl_display *dpy =
    gdk_wayland_display_get_wl_display (GDK_WAYLAND_DISPLAY (d));
  struct wl_registry *reg = wl_display_get_registry (dpy);
  wl_registry_add_listener (reg, &reg_listener, NULL);
  wl_display_roundtrip (dpy);
  return g_subcomp;
}

struct wl_egl_window *
gl_pgtk_ensure_window (struct frame *f, int x, int y, int w, int h, int scale)
{
  if (w < 1) w = 1;
  if (h < 1) h = 1;
  if (scale < 1) scale = 1;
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
      if (!r->sub)
        { wl_surface_destroy (r->surf); r->surf = NULL; return NULL; }
      wl_subsurface_set_desync (r->sub);
      wl_subsurface_place_above (r->sub, parent);
      /* The buffer is SCALE x oversampled physical pixels; tell the
         compositor so a 2x buffer is shown at logical (1x) size, crisp.  */
      wl_surface_set_buffer_scale (r->surf, scale);
      r->scale = scale;
      r->win = wl_egl_window_create (r->surf, w, h);
      if (!r->win)
        {
          wl_subsurface_destroy (r->sub); wl_surface_destroy (r->surf);
          r->sub = NULL; r->surf = NULL; return NULL;
        }
      r->w = w; r->h = h;
      r->x = x; r->y = y;
      wl_subsurface_set_position (r->sub, x, y);
    }

  if (r->scale != scale)
    {
      wl_surface_set_buffer_scale (r->surf, scale);
      r->scale = scale;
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
    {
      wl_egl_window_resize (r->win, w < 1 ? 1 : w, h < 1 ? 1 : h, 0, 0);
      r->w = w; r->h = h;
    }
}

void
gl_pgtk_commit_parent (struct frame *f)
{
  struct wl_surface *parent = parent_surface (f);
  if (parent) wl_surface_commit (parent);
}

static struct wl_display *
wl_dpy (void)
{
  GdkDisplay *d = gdk_display_get_default ();
  return (d && GDK_IS_WAYLAND_DISPLAY (d))
    ? gdk_wayland_display_get_wl_display (GDK_WAYLAND_DISPLAY (d)) : NULL;
}

static void
frame_done (void *data, struct wl_callback *cb, uint32_t t)
{
  (void) cb; (void) t;
  struct gl_pgtk_rec *r = data;
  r->frame_ready = true;
  if (r->frame_cb) { wl_callback_destroy (r->frame_cb); r->frame_cb = NULL; }
}
static const struct wl_callback_listener frame_listener = { frame_done };

/* Event-driven vsync gate.  True when the compositor has signalled (via the
   wl_surface.frame callback) that it is ready for the next frame -- i.e. our
   previous buffer is on screen.  The caller (gl_drv_end_frame /
   gl_frame_up_to_date) presents when ready and DEFERS (needs_present=true)
   when not, so a frame submitted faster than a vblank coalesces into the next
   present instead of being dropped or torn.  Ready until the first arm.  */
bool
gl_pgtk_frame_ready (struct frame *f)
{
  struct gl_pgtk_rec *r = rec_for (f, false);
  if (!r || !r->armed) return true;
  return r->frame_ready;
}

/* Arm a wl_surface.frame callback right after the swap that commits this
   frame.  The callback is dispatched on GDK's default event queue by the
   GTK/pgtk main loop (pgtk_read_socket), so frame_ready is updated between
   redisplays without us pumping the Wayland socket ourselves.  Flush so the
   request reaches the compositor before the next loop iteration.  */
void
gl_pgtk_arm_frame (struct frame *f)
{
  struct gl_pgtk_rec *r = rec_for (f, false);
  struct wl_display *dpy = wl_dpy ();
  if (!r || !r->surf || !dpy) return;
  if (r->frame_cb) { wl_callback_destroy (r->frame_cb); r->frame_cb = NULL; }
  r->frame_cb = wl_surface_frame (r->surf);
  if (!r->frame_cb) return;
  wl_callback_add_listener (r->frame_cb, &frame_listener, r);
  r->frame_ready = false;
  r->armed = true;
  wl_display_flush (dpy);
}

void
gl_pgtk_destroy (struct frame *f)
{
  struct gl_pgtk_rec *r = rec_for (f, false);
  if (!r) return;
  if (r->frame_cb) wl_callback_destroy (r->frame_cb);
  if (r->win) wl_egl_window_destroy (r->win);
  if (r->sub) wl_subsurface_destroy (r->sub);
  if (r->surf) wl_surface_destroy (r->surf);
  memset (r, 0, sizeof *r);
}
#endif /* HAVE_GFX_GL_PGTK */
