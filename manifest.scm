;; Dev dependencies for building emacs-gpu (X11 + OpenGL GPU backend).
;;
;; Use together with the `emacs` package's own build inputs, which supply the
;; X11/GTK/FreeType/HarfBuzz stack the GPU build rides on:
;;
;;   guix shell -D emacs -m manifest.scm
;;
;; This manifest adds only what the GPU/X11 backend needs on top of a stock
;; X build:
;;   - mesa + libglvnd: EGL + OpenGL ES (configure.ac: `--with-gl` needs `egl glesv2`)
;;   - gstreamer trio:  optional inline-video decode into GL textures
;;   - autotools/texinfo/pkg-config/toolchain: run autogen.sh and configure
;;     (explicit so a `--pure` shell still works).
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
