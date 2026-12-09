#pragma once

#include "frame.h"

void gl3d_init(void);
// Texture filtering: 0 the DS's (nearest), 1 smooth, 2 HD (Scale2x twice, then smooth). Any thread; applies at the
// next frame.
void gl3d_set_texture_filter(int mode);
// Renders the polygon list at (256 * wide * scale) x (192 * scale): `wide` > 1 for a list the game projected wider
// than 4:3. With `prev`, polygons found in both lists are drawn at fraction `t` from prev to frame (interpolated
// frames). Returns the colour texture (RGBA, alpha 0..1 as the DS 3D alpha).
uint32_t gl3d_render(const Gx3dFrame *frame, const Gx3dFrame *prev, float t, const FrameSnapshot *snap, int scale,
                     float wide);
typedef enum Gl3dTarget {
    GL3D_TARGET_MAIN, GL3D_TARGET_ALT_BOTTOM, GL3D_TARGET_CAPTURE, GL3D_TARGET_INTRO_TOP, GL3D_TARGET_COUNT
} Gl3dTarget;

void gl3d_use_target(Gl3dTarget slot);
#ifdef __SWITCH__
void gl3d_reset(void);
// GPU rasterized 3D colors and alpha in DS scanline order for display capture.
void gl3d_capture(const FrameSnapshot *frame, uint32_t *pixels);
#endif
