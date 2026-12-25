/* ctui-photo's toolbox icons (photoicons.h): 16 x 16, each pixel a role of
 * the look (ctui's paint.h masks: '.' clear, t text -- the outlines, black
 * in 95, light in a dark look -- s shadow, h highlight, l light, a accent,
 * w warm), so they take the user's look like every drawn control. Our own,
 * drawn in the late-90s toolbox style. */

#include "photoicons.h"

#include <stddef.h>

static const char MARQUEE[] = "................"
                              "................"
                              "..tt.tt.tt.tt..."
                              "..t..........t.."
                              "..............t."
                              "..t..........t.."
                              "..t............."
                              "..............t."
                              "..t..........t.."
                              "..t............."
                              "..............t."
                              "..t..........t.."
                              "..tt.tt.tt.tt..."
                              "................"
                              "................"
                              "................";

static const char ELLIPSE[] = "................"
                              "................"
                              ".....tt.tt......"
                              "...t........t..."
                              "..t..........t.."
                              "................"
                              ".t............t."
                              ".t............t."
                              "................"
                              "..t..........t.."
                              "...t........t..."
                              ".....tt.tt......"
                              "................"
                              "................"
                              "................"
                              "................";

static const char LASSO[] = "................"
                            "................"
                            ".....tttttt....."
                            "...tt......tt..."
                            "..t..........t.."
                            ".t............t."
                            ".t............t."
                            "..t..........t.."
                            "...tt......tt..."
                            ".....ttt.tt....."
                            "......t.t......."
                            ".....t..t......."
                            ".....t.t........"
                            "......t........."
                            "................"
                            "................";

static const char POLYGON[] = "................"
                              "................"
                              "......tttt......"
                              ".....t....tt...."
                              "....t.......tt.."
                              "...t..........t."
                              "..t...........t."
                              ".t...........t.."
                              ".t..........t..."
                              "..tt.......t...."
                              "....tt....t....."
                              "......tt.t......"
                              "........t......."
                              "................"
                              "................"
                              "................";

static const char WAND[] = "................"
                           "..........w....."
                           "......w...w...w."
                           ".......w.www.w.."
                           "........wwwww..."
                           "......wwwwhwww.."
                           "........wwwww..."
                           ".......tw.www.w."
                           "......ttw..w...."
                           ".....ttt...w...."
                           "....ttt........."
                           "...ttt.........."
                           "..ttt..........."
                           ".ttt............"
                           ".tt............."
                           "................";

static const char CROP[] = "................"
                           "...tt..........."
                           "...tt..........."
                           ".ttttttttttt...."
                           ".ttttttttttt...."
                           "...tt......tt..."
                           "...tt......tt..."
                           "...tt......tt..."
                           "...tt......tt..."
                           "...tt......tt..."
                           "...tt......tt..."
                           "...ttttttttttttt"
                           "...ttttttttttttt"
                           "...........tt..."
                           "...........tt..."
                           "................";

static const char HEAL[] = "................"
                           "..........tt...."
                           ".........tllt..."
                           "........tllsst.."
                           ".......tllssst.."
                           "......tlsasast.."
                           ".....tlsasast..."
                           "....tlsasast...."
                           "...tlsasast....."
                           "..tlsssst......."
                           "..tlssst........"
                           "..tssst........."
                           "...ttt.........."
                           "................"
                           "................"
                           "................";

static const char STAMP[] = "................"
                            "......tttt......"
                            ".....tsssst....."
                            ".....tsssst....."
                            "......tsst......"
                            "......tsst......"
                            "......tsst......"
                            "....tttttttt...."
                            "...tllllllllt..."
                            "...tssssssssst.."
                            "..tttttttttttt.."
                            "..taaaaaaaaaat.."
                            "..tttttttttttt.."
                            "................"
                            "................"
                            "................";

static const char DODGE[] = "................"
                            "..........ttt..."
                            ".........tlllt.."
                            "........tlllllt."
                            "........tlllllt."
                            "........tlllllt."
                            ".........tlllt.."
                            "........t.ttt..."
                            ".......t........"
                            "......t........."
                            ".....t.........."
                            "....t..........."
                            "...t............"
                            "..t............."
                            "................"
                            "................";

static const char BRUSH[] = "................"
                            "............tt.."
                            "...........thst."
                            "..........thst.."
                            ".........thst..."
                            "........thst...."
                            ".......thst....."
                            "......tttt......"
                            ".....tsst......."
                            "....tsst........"
                            "...tsstt........"
                            "..tsst.........."
                            "..tst..........."
                            ".tt............."
                            "................"
                            "................";

static const char PENCIL[] = "................"
                             "............tt.."
                             "...........tast."
                             "..........twwat."
                             ".........twwwt.."
                             "........twwwt..."
                             ".......twwwt...."
                             "......twwwt....."
                             ".....twwwt......"
                             "....twwwt......."
                             "...tlwwt........"
                             "...tlllt........"
                             "..tttt.........."
                             "..tt............"
                             "................"
                             "................";

static const char ERASER[] = "................"
                             "................"
                             "................"
                             "........ttttttt."
                             ".......thhhhhtt."
                             "......thhhhhtst."
                             ".....thhhhhtsst."
                             "....tttttttssst."
                             "....thhhhhtsst.."
                             "....thhhhhtst..."
                             "....thhhhhtt...."
                             "....ttttttt....."
                             "................"
                             "................"
                             "................"
                             "................";

static const char GRADIENT[] = "................"
                               "................"
                               ".tttttttttttttt."
                               ".thhhlhlslststt."
                               ".thhlhlslststtt."
                               ".thhhlhlslststt."
                               ".thhlhlslststtt."
                               ".thhhlhlslststt."
                               ".thhlhlslststtt."
                               ".thhhlhlslststt."
                               ".thhlhlslststtt."
                               ".thhhlhlslststt."
                               ".tttttttttttttt."
                               "................"
                               "................"
                               "................";

static const char BUCKET[] = "................"
                             "......tt........"
                             ".....t..t......."
                             ".....t..tt......"
                             "....tttthht....."
                             "...thhhhhhht...."
                             "..thhhhhhhhht..."
                             ".thhhhhhhhhhht.."
                             "..thhhhhhhhhtaa."
                             "...thhhhhhhtaaa."
                             "....thhhhht.aaa."
                             ".....thhht...aa."
                             "......tht....a.."
                             ".......t........"
                             "................"
                             "................";

static const char EYEDROPPER[] = "................"
                                 "............tt.."
                                 "...........tttt."
                                 "..........ttttt."
                                 ".........ttttt.."
                                 "........thttt..."
                                 ".......thht....."
                                 "......thht......"
                                 ".....thht......."
                                 "....thht........"
                                 "...thht........."
                                 "..thht.........."
                                 "..tat..........."
                                 ".tt............."
                                 "................"
                                 "................";

static const char HAND[] = "................"
                           "......tt........"
                           "...tt.tht.tt...."
                           "..thhttht.tht..."
                           "..thhtthtthht..."
                           "...thhthtthht.tt"
                           "...thhthtthhttht"
                           ".tt.thhhhhhhthht"
                           "thhtthhhhhhhhht."
                           "thhhthhhhhhhhht."
                           ".thhhhhhhhhhht.."
                           "..thhhhhhhhhht.."
                           "...thhhhhhhht..."
                           "....thhhhhhht..."
                           ".....thhhhht...."
                           "................";

static const char ZOOM[] = "................"
                           "....tttt........"
                           "..tt....tt......"
                           ".t..hhh...t....."
                           ".t.h.......t...."
                           "t..h.......t...."
                           "t..........t...."
                           "t..........t...."
                           ".t........t....."
                           ".t........t....."
                           "..tt....tttt...."
                           "....tttt.tttt..."
                           "..........tttt.."
                           "...........tttt."
                           "............tt.."
                           "................";

/* the swap arrows and the default colours' little squares (the swatches'
 * corners) */
static const char SWAP[] = "........"
                           "..tttt.."
                           ".t....t."
                           "tt....tt"
                           ".......t"
                           "......tt"
                           "........"
                           "........";

static const CTUI_LOOK_MASK MASKS[] = {
    {16, 16, MARQUEE},  {16, 16, ELLIPSE}, {16, 16, LASSO},
    {16, 16, POLYGON},  {16, 16, WAND},    {16, 16, CROP},
    {16, 16, HEAL},     {16, 16, STAMP},   {16, 16, DODGE},
    {16, 16, BRUSH},    {16, 16, PENCIL},  {16, 16, ERASER},
    {16, 16, GRADIENT}, {16, 16, BUCKET},  {16, 16, EYEDROPPER},
    {16, 16, HAND},     {16, 16, ZOOM},
};

const CTUI_LOOK_MASK *ctui_wm_photo_icon(int tool) {
  if (tool < 0 || tool >= (int)(sizeof MASKS / sizeof *MASKS)) {
    return NULL;
  }

  return &MASKS[tool];
}

const CTUI_LOOK_MASK *ctui_wm_photo_icon_swap(void) {
  static const CTUI_LOOK_MASK mask = {8, 8, SWAP};
  return &mask;
}

int ctui_wm_photo_icons(void) { return (int)(sizeof MASKS / sizeof *MASKS); }
