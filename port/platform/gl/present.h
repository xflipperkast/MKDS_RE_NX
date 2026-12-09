#pragma once

#include "frame.h"

// Needs a current OpenGL ES 3 context.
void present_init(void);
// Takes a new snapshot (2D drawn now; 3D at 192*scale lines, drawn by present_draw).
void present_update(const FrameSnapshot *f, int scale);
#ifdef __SWITCH__
void present_set_scale(int scale);
void present_start_worker(void);
void present_stop_worker(void);
bool present_prepare(const FrameSnapshot *frame, int scale);
void present_finish(void);
void present_stage_3d(const FrameSnapshot *frame, int scale);
void present_set_bottom_visible(bool visible);
void present_draw_minimap(const int view[4], int width, int height, bool full_course);
void present_draw_shared_minimap(int width, int height, bool align_right);
bool present_draw_solo_race_hud(const int view[4], int width, int height, bool show_hud, bool small_timer);
// Draw a split-screen column into an already-cleared window.
void present_draw_region(const int layout[8], int x, int w, int h);
#endif
// Draws the top and bottom screens into the rectangles (x, y, w, h each, y down) of a w x h framebuffer 0, each
// screen as large as fits. t in 0..1: how far between the previous and the last snapshot the 3D is drawn (1: the
// last one; less for frames in between at display rates above 60 Hz).
void present_draw(const int layout[8], int w, int h, float t);
// The framebuffer present_draw draws into, when it is not the window's (0): a headset's swapchain image.
void present_set_target(uint32_t framebuffer);
// Widescreen: the aspect ratio the race cameras use (guest_set_aspect); race frames are drawn that wide.
void present_set_wide(float aspect);
bool present_is_race(void); // the last snapshot was a race frame
bool present_engine_a_on_top(void);
// One screen (the layout's two rectangles the same): where the touch screen's part is, surface pixels (x, y, w, h;
// w = 0: nothing to touch).
void present_one_touch_rect(float *out);
// Races: the map's size in percent (0 hidden) and its corner (0 lower right, 1 lower left, 2 upper right, 3 upper left).
// Menus: 0 both screens side by side, 1 the touch screen alone.
void present_set_hud(int size_percent, int corner, int menu_mode);
// The screens drawn as the layout says (no one-screen composition).
void present_draw_screens(const int layout[8], int w, int h, float t);
