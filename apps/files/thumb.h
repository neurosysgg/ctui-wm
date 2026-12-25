#ifndef CTUI_WM_FILES_THUMB_H
#define CTUI_WM_FILES_THUMB_H

#include "base/plugin.h"

#include <stddef.h>
#include <sys/types.h>
#include <time.h>

/* Previews of images, PDFs and videos: the freedesktop thumbnail cache
 * (the one nautilus and dolphin fill: $XDG_CACHE_HOME/thumbnails/SIZE/
 * <md5 of the file's URI>.png, valid while its Thumb::MTime is the file's
 * mtime), and the command that makes a missing one (magick, pdftoppm,
 * ffmpeg), run by the app in a child. */

/* the size ctui-files makes (x-large: 512 px) */
#define CTUI_WM_FILES_THUMB_PX 512

/* a PNG's tEXt value for key (Thumb::MTime, ...): 0, or -1 */
int ctui_wm_files_png_text(const char *png, const char *key, char *out,
                           size_t cap);

/* what kind of preview type (a MIME type) gets: 'i' image, 's' SVG, 'p'
 * PDF, 'v' video, 'a' audio (its cover: plugins/meta, then pix), 0 none */
int ctui_wm_files_thumb_kind(const char *type);

/* a valid thumbnail of path (mtime: its mtime) in cache (the thumbnails
 * dir), the biggest there is: 0 with out filled, or -1 */
int ctui_wm_files_thumb_find(const char *cache, const char *path, time_t mtime,
                             char *out, size_t cap);

/* where a new thumbnail of path goes (cache/x-large/<md5>.png, the dir
 * made) */
int ctui_wm_files_thumb_target(const char *cache, const char *path, char *out,
                               size_t cap);

/* argv making the thumbnail of path (kind from thumb_kind) at target: a
 * `sh -c SCRIPT` with its arguments, the strings malloc'd; free with
 * ctui_wm_files_thumb_argv_free(). NULL for kind 0 and 'a' (only
 * ctui-files itself makes those). */
char **ctui_wm_files_thumb_argv(const char *path, int kind, time_t mtime,
                                const char *target);
void ctui_wm_files_thumb_argv_free(char **argv);

/* argv making a picture's or a song's thumbnail (kind 'i', 'a') in
 * ctui-files itself:
 * `SELF --thumb PATH TARGET MTIME` (ctui_wm_files_thumb_make() through
 * plugins/pix, the command above when that can't), malloc'd as above */
char **ctui_wm_files_thumb_argv_self(const char *self, const char *path,
                                     time_t mtime, const char *target);

/* path's thumbnail made at target through `ops` (plugin.h's `ops` slot,
 * plugins/pix: ctui-rs's Rust codecs), tagged as the spec says
 * (Thumb::URI, Thumb::MTime), written to a temp file next to target and
 * renamed in: 0, or -1 with why in err (the caller falls back to the
 * command) */
int ctui_wm_files_thumb_make(const CTUI_WM_PIX_OPS *ops, const char *path,
                             time_t mtime, const char *target, char *err,
                             size_t err_cap);
/* the same from a picture's bytes (data, len) standing for path: a song's
 * cover */
int ctui_wm_files_thumb_make_data(const CTUI_WM_PIX_OPS *ops, const void *data,
                                  size_t len, const char *path, time_t mtime,
                                  const char *target, char *err,
                                  size_t err_cap);

/* the camera line of what pix's meta_json() says (its JSON): model (its
 * maker in front when the model doesn't say it), lens, exposure, f-number,
 * ISO, focal length, when taken -- those known, two spaces apart: 0, or -1
 * when it says none of them */
int ctui_wm_files_photo_line(const char *meta_json, char *out, size_t cap);

/* path's camera line (above) through `ops`: 0, or -1 */
int ctui_wm_files_photo_info(const CTUI_WM_PIX_OPS *ops, const char *path,
                             char *out, size_t cap);

#endif
