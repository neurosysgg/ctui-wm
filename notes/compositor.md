# A compositor of ctui-wm's own: parked

Not started; this is where it gets picked up once ctui's core work is
done. The idea, from ctui's VK_DESIGN.md ("Open, the user's call"):
ctui-wm fully (within reason) independent -- no river, no tuigreet -- a
Vulkan desktop presenting ctui apps through ctui's `src/vk/` backend, a
login of its own, a Wayland compositor of its own or straight to
KMS/DRM. The backend owns no window or swapchain, which keeps that open.

## Observed so far

- **river's CPU jumps at high refresh rates** (2026-11-09, the user, on
  the 240 Hz panel): seen once ctui-mus `-w` started presenting between
  its ticks (the seek bar a wipe the card moves, a frame presented per
  pixel column it crosses; the visualizers at the app's 50 Hz). The
  client side stays small (ctui-mus's main thread ~5 % of a core); the
  jumps are in river itself. Not measured yet: how much per presented
  frame, whether it scales with the rate, the window's size or the
  damage, and how another compositor does on the same frames. Worth
  measuring before deciding what a compositor of our own has to beat.
  Measured 2026-11-10, below.

## Measured (2026-11-10): it's the GLES renderer on nvidia

River 0.5.0 on wlroots 0.20, nvidia 615.78.08, the RTX 3070 Ti; river
draws with wlroots' GLES2 renderer through nvidia's EGL (no
`WLR_RENDERER` set).

**Live**, the user playing syNESthesia at 3840x2160@240 (HDMI-A-1,
scale 1.5), sampled once a second from /proc (river is one thread):

| | river | wakeups/s |
|---|---|---|
| idle, nothing presenting | ~2 % | |
| typing in a kitty | ~7 % | |
| a video playing | 20-30 % | |
| emulator on HDMI-A-1 (4K, 240 Hz) | ~50 % (44 user + 6 sys) | ~340 |
| emulator on DP-1 (1440p, 120 Hz) | ~39 % (36 + 3) | ~235 |

**Where it goes** (`sudo perf record -g -p RIVER`, 10 s; perf can't
attach as the user: Yama's `ptrace_scope` is 1): **80 % is nvidia's EGL
driver spinning on the clock** -- `__vdso_clock_gettime` 42.6 %, a tight
loop in `libnvidia-eglcore` 37.4 % -- with wlroots 1.2 %, river's own
code ~0, the kernel 11 %. The blob has no frame pointers, so the spin's
caller isn't resolved; what is resolved around it is the output commit
and wlroots' explicit sync (`wlr_drm_syncobj_*`): a fence waited on by
polling, not slept on.

**A/B, a headless river of its own** (its own short runtime dir,
`WLR_BACKENDS=headless`, the output 3840x2160@240, ctui-wm's WM on a
private bus so the window shows; one 4K vkcube, FIFO; river's CPU over
8 s; the script was scratch, the method is this):

| river's environment | river | per frame |
|---|---|---|
| default (GLES2) | 20-21 % | ~0.85 ms |
| `__GL_YIELD=USLEEP` / `NOTHING` | 19-20 % | the same |
| **`WLR_RENDERER=vulkan`** | **3 %** | ~0.13 ms |
| `WLR_RENDERER=pixman` (CPU) | 46 % | (vkcube 675 %: a readback) |

Both GLES and Vulkan composited the same picture (grim shots of each:
vkcube in the WM's frame). `__GL_YIELD` changing nothing says the spin
isn't the driver's yield policy but a wait in the GLES path itself.

So most of river's cost here isn't composition, and not river: it's a
renderer choice.

## Live on Vulkan (2026-11-10)

`export WLR_RENDERER=vulkan` in ~/.zprofile (the greeter's login shell),
`unset` again in ~/.config/river/init so nothing river starts inherits
it (the supervisor, the kitties, headless sways in tests); a logout and
in. River on nvidia's Vulkan driver (its `[vk*]` threads, `C+G` in
nvidia-smi; lavapipe is loaded by the loader, not used).

| syNESthesia at 4K 240 Hz on HDMI-A-1 | GLES | Vulkan |
|---|---|---|
| river, user | 44 % | 3 % |
| river, sys | 6 % | 5 % |
| river's wakeups / s (all threads) | ~340 | ~870 |
| the emulator | 18 % | 18 % |
| the GPU | ~45-50 %, 140 W | 49 %, 146 W |

The user: every case (DP-1, a video, typing) "significantly less", still
scaling per frame but at a much lower rate. What's left is mostly the
kernel side of submitting and flipping 240 frames a second; that, not
50 %, is what a compositor of our own would have to beat.

**One visible change: colour management.** wlroots offers
`wp_color_manager_v1` only with the Vulkan renderer (a bare headless
river: GLES2 lists `wp_color_representation_manager_v1` alone, Vulkan
both), and Zen/Firefox use it when offered -- the user saw Zen's
self-drawn window's colour slightly off, nothing else. Left as is (the
user's call); if it matters later, Firefox's `gfx.wayland.hdr` /
colour-management prefs are where to look.
