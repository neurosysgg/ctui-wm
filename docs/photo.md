# ctui-photo: a photo editor

`ctui-photo` edits a photo in the terminal, in Photoshop 5's window: the
menu bar, the options bar under it, the toolbox down the left, the
Navigator, Info, Color and History palettes down the right, the picture
in its own window between them, the status bar at the bottom. Its
filters and adjustments are photocraft's, its Camera Raw is lightcraft's
develop (storytold's Craft apps, through ctui-rs: `plugins/photo.so`).
One picture at a time, no layers. Open it from the launcher (Meta, type
`photo`), or run it in kitty:

```sh
ctui-photo              # empty: ctrl+o opens a picture, ctrl+n makes one
ctui-photo beach.jpg    # that picture
ctui-photo DSC_0042.NEF # a camera RAW: Camera Raw first, then the picture
```

It opens JPEG, PNG, TIFF, WebP, GIF, BMP, PSD (its flattened picture),
JPEG XL and camera RAW (Nikon, Canon, Sony, Fujifilm, Olympus, DNG, ...),
and saves JPEG, PNG and TIFF. It needs kitty's graphics: everything you
see is drawn, the words over it are text.

ctui-photo is only built when ctui-rs is there (`../ctui-rs`, see the
README's "Building"); without `plugins/photo.so` it says so and stops.

## The window

- **The menu bar.** File, Edit, Image, Select, Filter, View, Window, Help,
  as Photoshop's. F10 or Alt opens File, Alt + an underlined letter its
  menu; the arrows move (Right goes into a submenu), Enter picks, Esc
  closes. Image > Adjustments and Filter's submenus are the engine's own
  list (below). What can't be done right now is greyed (most of it
  without a picture, the selection's commands without one), and Edit's
  first item names the step it undoes ("Undo Gaussian Blur").
- **The options bar** says which tool is picked and shows its options:
  a brush's size, hardness, opacity and flow, the magic wand's tolerance,
  a marquee's feather. Drag a slider, or click a check box.
- **The toolbox.** Click a tool or press its letter (below). Under the
  tools the foreground colour (front) and the background colour (behind);
  click the little arrows to swap them, the little squares for black and
  white.
- **The picture's window**: its name (a `*` while something isn't saved),
  the zoom, the picture over Photoshop's grey, scroll bars to drag.
- **Navigator**: the whole picture small, a red box where the window is;
  click or drag in it to go there. Under it the zoom, and a slider for it
  (3% to 3200%).
- **Info**: the red, green and blue of the pixel under the pointer, where
  it is, and the selection's width and height.
- **Color**: the foreground colour's red, green and blue sliders.
- **History**: every step since the picture was opened. Click one to go
  back to how the picture was then (the steps after it greyed); doing
  something new from there drops them. The oldest steps go when the
  history gets past 1 GB.
- **The status bar**: the zoom, the picture's size, and what the tool
  does (or what just happened).

Window shows and hides each palette; a narrow terminal leaves them out.
Tab hides the toolbox, the options bar and the palettes at once (Shift+Tab
only the palettes), as in Photoshop.

## The tools

| Tool | Key | What it does |
|---|---|---|
| Rectangular / Elliptical Marquee | M (again: the other) | drag to select a box or an ellipse |
| Lasso / Polygonal Lasso | L (again: the other) | drag round what to select / click its corners, double-click, Enter or a click on the first corner closes it |
| Magic Wand | W | click a colour: the pixels like it (Tolerance: how alike, Contiguous: only those touching) |
| Crop | C | drag the box (the rest dims), Enter crops, Esc cancels |
| Spot Healing Brush | J | paint over a spot: when you let go, it's filled from around it (content-aware) |
| Dodge / Burn / Sponge | O (again: the next) | drag to lighten, darken, or make more / less colourful, in the shadows, midtones or highlights at an exposure (photocraft's kernels) |
| Clone Stamp | S | Alt+click where to copy from, then paint: the picture there is painted here (Aligned: the source keeps its distance from stroke to stroke; a cross shows it) |
| Paintbrush | B | paint the foreground colour, soft edges |
| Pencil | N | paint hard-edged lines |
| Eraser | E | paint the background colour |
| Gradient | G | drag from where the foreground colour starts to where the background colour ends (linear, radial, angle, reflected, diamond) |
| Paint Bucket | K | fill the colour you click with the foreground |
| Eyedropper | I | click to pick the foreground colour (Alt: the background) |
| Hand | H | drag to scroll |
| Zoom | Z | click to zoom in, Alt+click to zoom out |

With a selection tool, Shift adds to the selection, Alt takes away from
it, both keep what's in both. A click without a drag deselects. Painting,
filters and adjustments only change what's selected (a feathered edge
blends).

The mouse works to the pixel: kitty tells where the pointer is in
pixels, not just which character cell (ctui's pixel mouse). The pointer
takes the tool's shape over the picture.

## The menus

- **File**: New (width, height, white / the background colour /
  transparent), Open, Revert (F12), Save (JPEG asks for the quality),
  Save As (a TIFF beside a RAW or another format), Exit. Opening and
  saving go through ctui-files' chooser.
- **Edit**: Undo (Ctrl+Z; again: redo, as in Photoshop), Step Forward
  (Ctrl+Shift+Z), Step Backward (Ctrl+Alt+Z), Cut / Copy (Ctrl+X / Ctrl+C:
  the selection -- else the whole picture -- onto the clipboard as a PNG,
  clear outside a selection's shape; Cut leaves the background colour),
  Paste (Ctrl+V: a picture on the clipboard opens as a new picture: there
  are no layers to paste into), Fill (foreground,
  background, content-aware, black, 50% grey, white, at an opacity),
  Content-Aware Fill (the selection filled from around it), Clear (Del:
  the selection to the background colour; nothing without a selection).
- **Image**: Adjustments (below), Camera Raw, Image Size, Canvas Size
  (anchored where you say), Rotate Canvas (180°, 90° either way, flips),
  Crop (to the selection).
- **Select**: All, Deselect, Reselect, Inverse; Subject and Sky (found by
  the engine's rules, no AI model); Modify: Border, Smooth, Expand,
  Contract, Feather.
- **Filter**: Last Filter (Ctrl+F), Camera Raw Filter, and the filters by
  Photoshop 5's menus: Artistic, Blur, Blur Gallery (Tilt-Shift, Iris
  Blur), Brush Strokes, Distort, Noise, Pixelate, Render, Sharpen,
  Sketch, Stylize, Texture, Video, Other -- 50-odd of photocraft's own
  and Filter Gallery's 47 looks (Colored Pencil, Watercolor, Dark
  Strokes, Plastic Wrap, ...).
- **View**: Zoom In / Out (Ctrl++ / Ctrl+-), Fit on Screen (Ctrl+0),
  Actual Pixels (Ctrl+1), Selection Edges (Ctrl+H: the marching ants).
- **Window**: the palettes. **Help**: the keys (F1, ?), About.

Image > Adjustments: Levels (Ctrl+L), Auto Levels, Curves (Ctrl+M),
Brightness/Contrast,
Exposure, Vibrance, Hue/Saturation (Ctrl+U), Color Balance (Ctrl+B),
Black & White, Photo Filter, Channel Mixer, Invert (Ctrl+I), Posterize,
Threshold, Shadows/Highlights, Desaturate (Ctrl+Shift+U), Equalize.

## Dialogs

A filter's dialog shows Photoshop's preview square: the picture at 100%
around a point, with the filter applied as you change it; drag in the
square to look elsewhere. A filter placed by a centre or a band
(Tilt-Shift, Radial Blur, Twirl, Lens Flare...) previews the whole
picture made small. An adjustment previews on the picture itself.
**Preview** turns it off.

Curves draws Photoshop's graph: click the line to add a point, drag a
point to bend it, drag one off the graph to take it away; the channel
picks the RGB, red, green or blue curve, each kept while you switch.

Each row is a slider with its number in a box: drag the slider, click
the box and type a number (Enter), or use the keys: Up / Down pick a row,
Left / Right change it (Shift: ten steps), Tab moves round the buttons,
Enter is OK, Esc Cancel. Wide ranges (a blur's radius, 0.1 to 1000 px)
move slowly at the low end, where pictures need it.

Big filters on big pictures take seconds (a 36-megapixel photo: a
Gaussian blur under a second, Oil Paint three or four): the status bar
says "Working... 40%" meanwhile, and Esc stops it, the picture as it
was.

## Camera Raw

Opening a camera RAW opens Camera Raw first; Filter > Camera Raw Filter
(Ctrl+Shift+A) opens it over the picture you're editing. It fills the
window: the picture on the left, on the right its histogram (red, green
and blue) and lightcraft's 114 develop controls in Adobe's groups --
Basic (profile, white balance in Kelvin, tint, vibrance, saturation,
exposure, contrast, highlights, shadows, whites, blacks), Curve, HSL,
B&W, Grading, Detail (sharpening, noise reduction), Effects (texture,
clarity, dehaze, vignette, grain), Optics, Geometry, Calibration.

Up / Down pick a control, Left / Right move it (Shift: ten steps), Tab
the next group; or drag a slider, click a label to put it back. The
picture follows as you drag (a quicker draft while dragging, the full
render when you let go: tens of milliseconds). **Auto** sets the tone
the way Lightroom's Auto does, **Default** puts everything back (a RAW's
white balance as shot), **Cancel** (Esc) leaves it, **Open** / **OK**
(Enter) develops the whole picture at full size -- a RAW becomes the
picture you edit, the filter becomes a History step.

A RAW's settings are remembered: open it again and Camera Raw starts
where you left it ("as you last developed it"). They're kept in
ctui-photo's own state (`~/.local/state/ctui-wm/photo/raw/`), never
written beside your files.

## Keys

| Keys | Does |
|---|---|
| M L W C J S O B N E G K I H Z | the tools (above) |
| [ ] | the brush smaller / bigger |
| D / X | default colours / swap them |
| Del, Alt+Del | clear the selection to the background / fill it with the foreground |
| Enter / Esc | crop or close the polygon / cancel it |
| arrows | scroll (Shift: half a window) |
| the wheel | scroll; Shift+wheel across; Ctrl+wheel zooms at the pointer |
| the middle button | drag to scroll, whatever the tool |
| Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S, Ctrl+Q | new, open, save, save as, exit |
| Ctrl+X, Ctrl+C, Ctrl+V | cut, copy, paste (as a new picture) |
| Ctrl+Z, Ctrl+Shift+Z, Ctrl+Alt+Z | undo / redo, step forward, step backward |
| Ctrl+A, Ctrl+D, Ctrl+Shift+D, Ctrl+Shift+I | select all, deselect, reselect, inverse |
| Ctrl+L, Ctrl+M, Ctrl+U, Ctrl+B, Ctrl+I, Ctrl+Shift+U | levels, curves, hue/saturation, colour balance, invert, desaturate |
| Ctrl+F, Ctrl+Shift+A | the last filter again, Camera Raw |
| Ctrl+0, Ctrl+1, Ctrl++, Ctrl+- | fit, 100%, zoom in, zoom out |
| Ctrl+H | selection edges on / off |
| Tab, Shift+Tab | hide the toolbox, options bar and palettes (the picture gets the window) / just the palettes; again shows them |
| F1, ? | the keys |

## What it doesn't do (yet)

Layers (so a paste is a new picture), text, the Blur
Gallery's pins on the picture, saving the Camera Raw settings beside a
RAW (an XMP file), and more than one picture at a time.
