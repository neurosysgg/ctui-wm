#ifndef CTUI_WM_FILES_THUMB_H
#define CTUI_WM_FILES_THUMB_H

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

/* md5 of len bytes as 32 lowercase hex digits */
void ctui_wm_files_md5_hex(const void *data, size_t len, char out[33]);

/* a PNG's tEXt value for key (Thumb::MTime, ...): 0, or -1 */
int ctui_wm_files_png_text(const char *png, const char *key, char *out,
                           size_t cap);

/* what kind of preview type (a MIME type) gets: 'i' image, 's' SVG, 'p'
 * PDF, 'v' video, 0 none */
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
 * ctui_wm_files_thumb_argv_free(). NULL for kind 0. */
char **ctui_wm_files_thumb_argv(const char *path, int kind, time_t mtime,
                                const char *target);
void ctui_wm_files_thumb_argv_free(char **argv);

#endif
