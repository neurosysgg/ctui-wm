#ifndef CTUI_WM_GIT_GRAPH_H
#define CTUI_WM_GIT_GRAPH_H

/* ctui-git's commit graph: lanes laid out one row per commit, fed the
 * commits in git log's order (children before parents: --date-order).
 * A lane waits for a commit (its hash); lanes keep their column for their
 * whole life, so a row never needs the diagonal rows git log --graph
 * draws between commits (tig's compact graph).
 *
 * A row is two cells per lane: the lane's glyph, then what fills the gap
 * to the next lane (a horizontal line or nothing). A lane that waited for
 * the commit and isn't the commit's own ends in a turn towards it; a
 * parent the commit adds starts in a turn from it (a merge's second
 * parent), or joins a lane already waiting for it (a tee). A lane freed
 * on a row is reused by a later row only, so one cell never holds both
 * a lane's end and another's start. */

enum {
  CTUI_WM_GIT_G_NONE = 0,
  CTUI_WM_GIT_G_VERT,       /* a lane passing by */
  CTUI_WM_GIT_G_COMMIT,     /* the row's commit */
  CTUI_WM_GIT_G_UP_LEFT,    /* ends, turning left to the commit */
  CTUI_WM_GIT_G_UP_RIGHT,   /* ends, turning right to it */
  CTUI_WM_GIT_G_DOWN_LEFT,  /* starts, coming from the commit on its left */
  CTUI_WM_GIT_G_DOWN_RIGHT, /* starts, from the commit on its right */
  CTUI_WM_GIT_G_TEE_LEFT,   /* a lane joined from the commit on its left */
  CTUI_WM_GIT_G_TEE_RIGHT,  /* ... from the right */
  CTUI_WM_GIT_G_CROSS,      /* a lane crossed by a horizontal line */
  CTUI_WM_GIT_G_HORIZ,      /* a horizontal line over no lane */
};

typedef struct {
  unsigned char glyph, color;     /* color: 1..CTUI_WM_GIT_COLORS, per lane */
  unsigned char fill, fill_color; /* the gap to the right: HORIZ or NONE */
} CTUI_WM_GIT_GCELL;

#define CTUI_WM_GIT_COLORS 6
#define CTUI_WM_GIT_HASH 65 /* SHA-256 in hex, + NUL */

typedef struct {
  char want[CTUI_WM_GIT_HASH]; /* "" = a free lane */
  unsigned char color;
  int freed_row; /* the row it was freed on (not reused on it) */
} CTUI_WM_GIT_LANE;

typedef struct {
  CTUI_WM_GIT_LANE *lanes;
  int count, cap; /* lanes in use up to count (free ones among them) */
  int row;
  unsigned char next_color;
} CTUI_WM_GIT_GRAPH;

/* lays out the next commit: *cells (malloc'd, the caller's) gets *total
 * cells, one per lane up to the last one in use on this row; *col_out = the
 * commit's lane. 0, or -1 without memory. */
int ctui_wm_git_graph_add(CTUI_WM_GIT_GRAPH *graph, const char *hash,
                          const char *const *parents, int parent_count,
                          CTUI_WM_GIT_GCELL **cells, int *total, int *col_out);
void ctui_wm_git_graph_free(CTUI_WM_GIT_GRAPH *graph);

#endif
