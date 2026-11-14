# HDR and deeper colour: a study (session 347)

The user's question: HDR (or, more generally, more than 8 bits of
colour) for syNESthesia first -- our other apps gain little from it --
and for outside HDR apps (games, films). Then: is this the moment to drop
river, and maybe other layers, for our own? **Agreed: after ctui-daw's
v0.1 beta**, not before it; syNESthesia's own steps (h1, h3) go ahead
now as the testbed (its notes/hdr.md), since they don't depend on which
compositor ends up underneath.

## Where it stands (checked, 2026-11-14)

- **river 0.5.0 never switches an output to HDR.** Its binary imports
  `wlr_color_manager_v1_create`, `wlr_scene_set_color_manager_v1`
  and the colour-representation manager, but not
  `wlr_output_state_set_image_description` (session 31 found the same in
  its source). Clients can tag their surfaces (Zen does since the Vulkan
  renderer: notes/compositor.md), and wlroots' scene converts each to the
  output's description: SDR. So an HDR video in mpv reaches the glass
  tone-mapped to SDR today.
- **wlroots 0.20.2 has the rest**: `wlr_output_state_set_image_description`,
  the Vulkan renderer's PQ shaders (`linear_color_to_pq`), the
  `HDR_OUTPUT_METADATA` KMS property, the EDID's HDR metadata (libdisplay-info).
  The colour manager is only offered with the Vulkan renderer, which is
  live since 2026-11-10 (notes/compositor.md).
- **sway 1.12 (installed) has `output NAME hdr on`** (BT.2020 + PQ,
  10-bit render implied) and `render_bit_depth 10`: the same wlroots path
  we'd use, with no code of ours.
- **nvidia's Vulkan WSI offers HDR10 on river already**: on the live
  river, `vulkaninfo`'s Wayland surface lists `A2B10G10R10` /
  `A2R10G10B10` / `R16G16B16A16_SFLOAT` in sRGB, BT.709, BT.2020 linear
  and **HDR10 ST.2084** (from river's colour manager). So an HDR client
  of ours needs no colour-management code: the swapchain's colour space
  tags the surface (syNESthesia's notes/hdr.md).
- **Unknown: HDR through wlroots on nvidia** (615.78, the RTX 3070 Ti,
  HDMI-A-1 at 4K 240 Hz). Whatever compositor we end on, this is the
  risk, and nothing here removes it.

## The steps (agreed order)

1. **h0 -- nvidia's go / no-go, no code** (the user's, at the monitor):
   a sway session from a TTY, `WLR_RENDERER=vulkan`, `output HDMI-A-1
   hdr on`, mpv (`--vo=gpu-next`, it uses color-management-v1) on a
   known HDR clip; then SDR windows beside it (where's white?), a
   game through Proton if wanted. A no-go stops h2 and h4 until the
   driver moves.
2. **h1 -- syNESthesia, 10-bit SDR** (its notes/hdr.md): the swapchain
   A2B10G10R10, the encoding packing 10 bits; works on river today.
   **Built** (session 347): `-b 8|10`, 10 by default; ctui's painter
   writes 10-bit words for the GUI (`CTUI_VK_WORDS_*`); checked headless.
3. **h2 -- river switches HDMI-A-1 to HDR**: a small Zig patch (a 10-bit
   render format, a PQ / BT.2020 image description, a knob -- an env var
   or river's own setting, since wlr-output-management has no HDR field
   --, where SDR white sits). Sway's `hdr on` is its size: about a
   session. Upstream first; a local package if they don't want it.
   Outside HDR apps (mpv, games) work from here on with nothing of ours.
4. **h3 -- syNESthesia in PQ** (its notes/hdr.md): the encoding to
   BT.2020 + PQ at a paper white and peak, the surface's image
   description through the WSI's `HDR10_ST2084` colour space (no
   protocol code of ours), the GUI's sRGB8 overlay mapped to paper
   white. Buildable before h2
   (wlroots maps it down to SDR, a check in itself); seen at its best
   only after.
5. **h4 -- the compositor question, written up properly** (as STACK.md
   was): below.

## The compositor question (h4, after v0.1)

HDR alone doesn't justify a compositor of our own: h2 is a session, ours
is months (STACK.md option D) and lands on the same wlroots HDR. What
changed since session 31 is ctui-host: one Vulkan process already
painting every zone, popup and app window (notes/kittyless.md), and
ctui-term replacing the last kitty (notes/terminal.md). Its natural end
is **ctui-host as the compositor**: wlroots for KMS, input, Xwayland and
the protocols; our renderer for our cells (no Wayland round trip, no
second VkDevice, the display's own timing for the wipes and the beam),
and HDR policy ours (HDR only while an HDR surface is fullscreen, SDR
white, the night light HDR-aware).

The shape that keeps it reversible: the compositor serves **river's own
WM protocol** (`river-window-management-v1`), so ctui-wm's WM runs on
either unchanged and river stays the fallback (STACK.md D: "C is a
stepping stone to D").

The layers, as seen now:

| Layer | Call |
|---|---|
| kitty | going already (ctui-host, ctui-term) |
| river | the candidate: ctui-host as compositor, river's WM protocol, river the fallback; months |
| wlroots | keep: protocols, KMS, explicit sync, HDR plumbing; replacing it is KWin-sized |
| greeter (tuigreet) | cheap to own: the lock screen's PAM and drawing are the same pieces |
| Xwayland | keep (Steam, wine, looking-glass) |
| PipeWire, systemd / basu, the driver | keep |

What's still against it (STACK.md D, still true): a wlroots bump every
~10 months, one of us maintaining what river's developer maintains now,
and the things wlroots lacks anyway (xdg-toplevel-drag, fifo).
