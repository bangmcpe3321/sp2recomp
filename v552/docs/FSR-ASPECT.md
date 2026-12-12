# Aspect-preserving presentation and FSR 1 — local v1.0.6

Both presentation paths fit the selected game aspect inside the window/display:
16:9 normally, or 3440:1440 (43:18) with the existing ultrawide option. Extra space
is black. The blit fallback clears its destination before fitting the picture;
a transfer-write barrier orders the clear before the blit. The graphics/FSR pass
uses the same geometry. This corrects differing output/display proportions even
when the legacy 2580x1080 mod is active without an ultrawide camera.

Under **Game Settings → Display**:

- **FSR 1 upscaling:** Off (default) or On. Uses the existing EASU/RCAS pass.

The experimental 720p/900p/1080p override has been removed. Changing only the
docked-size getter left other render/UI coordinates inconsistent and could crop
the picture. The generated game getter now keeps its original behavior. Saved
`--render-resolution` arguments are accepted but ignored, and an inherited
`NX_SP2_RENDER_HEIGHT` is removed before starting the game. Lower-resolution
rendering needs a complete mapping of the game's render and UI sizing first.

Changes apply on next launch. Dynamic resolution stays off by default, and the
selected memory guards/controls remain intact. FSR runs only when both display
picture dimensions exceed the source crop dimensions; equal-size/downscaling
uses ordinary presentation. Unsupported FSR resources fall back to plain scaling.
The current FSR path is for unrotated outputs and scales the composed frame,
including HUD. This is spatial FSR 1, not temporal upscaling or frame generation.

## In-game display panel

A separate **Internal rendering → 720p handheld (experimental)** startup option
now uses the game's complete handheld profile, preserving its coordinated render,
UI and crop paths. It can be paired with FSR 1. Native remains the default; the
old getter-only resolution override stays removed. See
[native 720p and temporal upscaling research](TEMPORAL-UPSCALING.md).

On Windows, **Ctrl+F3** opens/closes a session display panel. Use Up/Down to select,
Left/Right or Enter to change, and Esc to close; rows can also be clicked.
FSR 1, sharpening strength, fullscreen and FPS/RAM visibility apply live.
The Windows helper enables the aspect-fit presentation pass from startup so FSR
can be enabled later. Its pipelines are created lazily on the GPU thread; this
first toggle can hitch. Unsupported creation falls back to ordinary scaling.

The game is **not paused** by this panel. Pause first if needed. Gamepad/keyboard
game input is suppressed while open; focus loss closes it. Opening releases mouse
capture; closing the panel automatically restores capture while focused. Live choices last only for this
session. RecompLauncher holds the saved startup defaults. Language, ultrawide and memory settings still require a restart and are labeled
accordingly; the panel does not pretend to rebuild these resources live.

FSR runs only when the game supplies a smaller image than the output picture.
It does not reduce internal rendering resolution itself. It may soften text or
add sharpening artifacts; no performance improvement is implied. An RGBA16F output
intermediate consumes additional GPU memory. No FPS gain is claimed yet.

## Validation and limits

- All changed native units built and linked. The generated size getter is restored
  from the verified baseline; the main and SDK objects are checked separately.
  The linker also verifies that the current window-input object is included.
- Aspect geometry passed ASan/UBSan checks, including
  pillarbox/letterbox cases, ultrawide, invalid inputs and tiny output dimensions.
- Both embedded EASU and RCAS modules pass `spirv-val --target-env vulkan1.0`.
- 126 synthetic startup checks pass, including forwarding FSR/aspect options, clearing inherited size overrides,
  invalid-option errors and prepared shader reuse. The tiny-child harness bypasses
  Standard's host-RAM preflight; real selected memory guards are unchanged.
- Both manifests match and validate against the current RecompLauncher schema.
  Shader compatibility identity is unchanged.
- Live display state passed concurrent-access and sharpening-boundary checks
  under ASan/UBSan. A hidden Windows fixture using the actual panel procedures
  passed toggle/click, mouse-release, repaint GDI-resource and close/reopen checks.
  This is not visual verification over a running Vulkan game.

The source-level regression checks do not prove the reported crop is gone in
actual gameplay. Fullscreen visuals, resizing behavior and
performance still require gameplay verification. This local build is not pushed
or published. The local v1.0.6 package is updated in place. Player data is preserved;
the published v1.0.5 release is unchanged.
