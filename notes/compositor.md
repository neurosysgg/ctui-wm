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
