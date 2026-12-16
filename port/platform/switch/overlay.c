#include "options.h"
#include "frame.h"
#include "gpu2d.h"
#include "port.h"
#include "switch_controls.h"
#include "Main/System/scene_numbers.h"

#include <GLES3/gl3.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <switch.h>

#include <math.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { CELL = 48, ATLAS_W = 1024, ATLAS_H = 256, FONT_SIZE = 32, VERTICES = 24576 };

typedef struct Glyph {
    int x, y, w, h, left, top, advance;
} Glyph;

typedef struct Vertex {
    float x, y, u, v;
    uint8_t rgba[4];
} Vertex;

static Glyph s_glyph[127];
static Vertex s_vertices[VERTICES];
static size_t s_count;
static GLuint s_program, s_atlas, s_vao, s_vbo;
static GLint s_viewport;
static float s_scale, s_x, s_y;

static const char *vertex_source =
    "#version 300 es\n"
    "uniform vec2 viewport;\n"
    "layout(location=0) in vec2 position;\n"
    "layout(location=1) in vec2 texcoord;\n"
    "layout(location=2) in vec4 color;\n"
    "out vec2 uv; out vec4 tint;\n"
    "void main() { uv=texcoord; tint=color; gl_Position=vec4(position/viewport*vec2(2.,-2.)+vec2(-1.,1.),0.,1.); }\n";
static const char *fragment_source =
    "#version 300 es\n"
    "precision mediump float;\n"
    "uniform sampler2D atlas;\n"
    "in vec2 uv; in vec4 tint; out vec4 pixel;\n"
    "void main() { pixel=vec4(tint.rgb,tint.a*texture(atlas,uv).r); }\n";

static GLuint compile(GLenum type, const char *source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint success;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (success) return shader;
    char log[512];
    glGetShaderInfoLog(shader, sizeof(log), NULL, log);
    port_log("Settings shader: %s", log);
    glDeleteShader(shader);
    return 0;
}

static bool make_font(void) {
    if (R_FAILED(plInitialize(PlServiceType_User))) return false;
    PlFontData data;
    FT_Library library = NULL;
    FT_Face face = NULL;
    bool ok = R_SUCCEEDED(plGetSharedFontByType(&data, PlSharedFontType_Standard)) &&
              FT_Init_FreeType(&library) == 0 && FT_New_Memory_Face(library, data.address, data.size, 0, &face) == 0 &&
              FT_Set_Pixel_Sizes(face, 0, FONT_SIZE) == 0;
    uint8_t *pixels = ok ? calloc(ATLAS_W, ATLAS_H) : NULL;
    if (pixels) {
        // A white region also supplies coverage for panels and divider lines.
        for (int y = 0; y < 3; y++) memset(pixels + y * ATLAS_W, 255, 3);
        for (int c = ' '; c <= '~'; c++) {
            if (FT_Load_Char(face, c, FT_LOAD_RENDER) != 0) continue;
            FT_GlyphSlot slot = face->glyph;
            int grid = c - ' ' + 1;
            int columns = ATLAS_W / CELL;
            Glyph g = {.x = grid % columns * CELL + 1, .y = grid / columns * CELL + 1,
                       .w = (int) slot->bitmap.width, .h = (int) slot->bitmap.rows,
                       .left = slot->bitmap_left, .top = slot->bitmap_top, .advance = slot->advance.x >> 6};
            if (g.w >= CELL - 1 || g.h >= CELL - 1 || slot->bitmap.pitch < 0) continue;
            s_glyph[c] = g;
            for (int y = 0; y < g.h && g.w; y++)
                memcpy(pixels + (g.y + y) * ATLAS_W + g.x, slot->bitmap.buffer + y * slot->bitmap.pitch, g.w);
        }
        glGenTextures(1, &s_atlas);
        glBindTexture(GL_TEXTURE_2D, s_atlas);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, ATLAS_W, ATLAS_H, 0, GL_RED, GL_UNSIGNED_BYTE, pixels);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        free(pixels);
    }
    if (face) FT_Done_Face(face);
    if (library) FT_Done_FreeType(library);
    plExit();
    return s_atlas != 0 && s_glyph['A'].advance != 0;
}

bool switch_overlay_init(void) {
    GLuint vs = compile(GL_VERTEX_SHADER, vertex_source);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fragment_source);
    s_program = glCreateProgram();
    if (vs) glAttachShader(s_program, vs);
    if (fs) glAttachShader(s_program, fs);
    glLinkProgram(s_program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint linked;
    glGetProgramiv(s_program, GL_LINK_STATUS, &linked);
    if (!linked || !make_font()) return false;
    s_viewport = glGetUniformLocation(s_program, "viewport");
    glGenVertexArrays(1, &s_vao);
    glBindVertexArray(s_vao);
    glGenBuffers(1, &s_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *) offsetof(Vertex, x));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *) offsetof(Vertex, u));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vertex), (void *) offsetof(Vertex, rgba));
    for (int i = 0; i < 3; i++) glEnableVertexAttribArray(i);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

void switch_overlay_quit(void) {
    glDeleteBuffers(1, &s_vbo);
    glDeleteVertexArrays(1, &s_vao);
    glDeleteTextures(1, &s_atlas);
    glDeleteProgram(s_program);
}

static void vertex(float x, float y, float u, float v, uint32_t color) {
    s_vertices[s_count++] = (Vertex) {s_x + x * s_scale, s_y + y * s_scale, u, v,
                                      {color >> 24, color >> 16, color >> 8, color}};
}

static void quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t color) {
    assert(s_count + 6 <= VERTICES);
    vertex(x, y, u0, v0, color);
    vertex(x + w, y, u1, v0, color);
    vertex(x, y + h, u0, v1, color);
    vertex(x, y + h, u0, v1, color);
    vertex(x + w, y, u1, v0, color);
    vertex(x + w, y + h, u1, v1, color);
}

static void rect(float x, float y, float w, float h, uint32_t color) {
    quad(x, y, w, h, 1.5f / ATLAS_W, 1.5f / ATLAS_H, 1.5f / ATLAS_W, 1.5f / ATLAS_H, color);
}

static unsigned int shy_guy_pixel(const SwitchShyGuyPortrait *portrait, int x, int y) {
    // The DS stores a 4x4 block, then the right column and bottom row.
    int tile_x = x / 8, tile_y = y / 8;
    int tile = tile_y == 4 ? 20 + tile_x : tile_x == 4 ? 16 + tile_y : tile_y * 4 + tile_x;
    unsigned int pair = portrait->tiles[tile * 32 + (y % 8) * 4 + (x % 8) / 2];
    return (pair >> ((x % 2) * 4)) & 15;
}

static uint32_t bgr555_rgba(unsigned bgr) {
    unsigned red = (bgr & 31) * 255 / 31;
    unsigned green = ((bgr >> 5) & 31) * 255 / 31;
    unsigned blue = ((bgr >> 10) & 31) * 255 / 31;
    return (red << 24) | (green << 16) | (blue << 8) | 255;
}

static void draw_shy_guy_portrait(const SwitchShyGuyPortrait *portrait, int x, int y, int size) {
    uint32_t colors[16];
    for (int i = 1; i < 16; i++) {
        colors[i] = bgr555_rgba(portrait->colors[i]);
    }
    float step = size / (float) SWITCH_SHY_GUY_PORTRAIT_SIZE;
    for (int row = 0; row < SWITCH_SHY_GUY_PORTRAIT_SIZE; row++) {
        for (int col = 0; col < SWITCH_SHY_GUY_PORTRAIT_SIZE;) {
            unsigned int index = shy_guy_pixel(portrait, col, row);
            int end = col + 1;
            while (end < SWITCH_SHY_GUY_PORTRAIT_SIZE && shy_guy_pixel(portrait, end, row) == index) end++;
            if (index) rect(x + col * step, y + row * step, (end - col) * step, step, colors[index]);
            col = end;
        }
    }
}

static void draw_speedometer(const SwitchSpeedometer *meter, float right, float top, float scale) {
    float left = right - SWITCH_SPEEDOMETER_WIDTH * scale;
    for (int y = 0; y < SWITCH_SPEEDOMETER_HEIGHT; y++) {
        const unsigned short *row = meter->pixels[y];
        for (int x = 0; x < SWITCH_SPEEDOMETER_WIDTH;) {
            unsigned color = row[x];
            int end = x + 1;
            while (end < SWITCH_SPEEDOMETER_WIDTH && row[end] == color) end++;
            if (color) rect(left + x * scale, top + y * scale, (end - x) * scale, scale, bgr555_rgba(color));
            x = end;
        }
    }
}

static void panel(float x, float y, float w, float h, float r, uint32_t color) {
    assert(s_count + 114 <= VERTICES);
    rect(x, y + r, w, h - 2 * r, color);
    rect(x + r, y, w - 2 * r, r, color);
    rect(x + r, y + h - r, w - 2 * r, r, color);
    static const float sin_table[9] = {0, .1951f, .3827f, .5556f, .7071f, .8315f, .9239f, .9808f, 1};
    const float u = 1.5f / ATLAS_W, v = 1.5f / ATLAS_H;
    for (int corner = 0; corner < 4; corner++) {
        int sx = (corner & 1) ? 1 : -1;
        int sy = (corner & 2) ? 1 : -1;
        float cx = x + (sx > 0 ? w - r : r), cy = y + (sy > 0 ? h - r : r);
        for (int i = 0; i < 8; i++) {
            vertex(cx, cy, u, v, color);
            vertex(cx + sx * r * sin_table[i], cy + sy * r * sin_table[8 - i], u, v, color);
            vertex(cx + sx * r * sin_table[i + 1], cy + sy * r * sin_table[7 - i], u, v, color);
        }
    }
}

static Glyph glyph(unsigned char c) { return s_glyph[c < 127 ? c : '?']; }

static float text_width(const char *text, float size) {
    float width = 0;
    for (; *text; text++) width += glyph(*text).advance * size / FONT_SIZE;
    return width;
}

static void label(float x, float baseline, float size, uint32_t color, const char *text) {
    float f = size / FONT_SIZE;
    for (; *text; text++) {
        Glyph g = glyph(*text);
        if (g.w && g.h)
            quad(x + f * g.left, baseline - f * g.top, f * g.w, f * g.h, (float) g.x / ATLAS_W,
                 (float) g.y / ATLAS_H, (float) (g.x + g.w) / ATLAS_W, (float) (g.y + g.h) / ATLAS_H, color);
        x += g.advance * f;
    }
}

static const struct { const char *title; enum SwitchOption first; int count; } pages[] = {
    {"Display", OPTION_RESOLUTION, OPTION_VOLUME - OPTION_RESOLUTION},
    {"Audio", OPTION_VOLUME, OPTION_FPS - OPTION_VOLUME},
    {"Controls & HUD", OPTION_FPS, OPTION_COMPLETE - OPTION_FPS},
    {"Controller", OPTION_COUNT, CONTROL_COUNT + 1},
    {"Kart cheats", OPTION_COMPLETE, OPTION_MUSHROOMS - OPTION_COMPLETE},
    {"Item cheats", OPTION_MUSHROOMS, OPTION_PLAYER_SIZE - OPTION_MUSHROOMS},
    {"Character cheats", OPTION_PLAYER_SIZE, OPTION_COUNT - OPTION_PLAYER_SIZE},
    {"Mods", OPTION_COUNT, 0},
};
enum { PAGE_COUNT = sizeof(pages) / sizeof(*pages), PAGE_CONTROLLER = 3, PAGE_MODS = PAGE_COUNT - 1, VISIBLE_ROWS = 5 };

static const struct { const char *name, *detail; } rows[OPTION_COUNT] = {
    [OPTION_COMPLETE] = {"100% completed", "Unlock everything in solo menus. Keeps your save intact."},
    [OPTION_RESOLUTION] = {"3D resolution", "Internal resolution of the 3D renderer"},
    [OPTION_LAYOUT] = {"Screen layout", "Size and position of both DS screens"},
    [OPTION_SOLO_WIDESCREEN] = {"Race widescreen", "Fill the screen in solo, LAN and online races"},
    [OPTION_SOLO_RACE_HUD] = {"Race HUD", "Show the map and selected readouts in fullscreen races"},
    [OPTION_RACE_TIMER] = {"Race timer", "Show the clock with Race HUD or Small race timer"},
    [OPTION_SMALL_RACE_TIMER] = {"Small race timer", "Put the clock below the lap counter, even with Race HUD off"},
    [OPTION_SPEEDOMETER] = {"Speedometer", "Show your speed while driving, including in split-screen"},
    [OPTION_RANK_LIST] = {"Rank list", "Show standings on the left when Race HUD is on"},
    [OPTION_SCREEN_GAP] = {"Screen spacing", "Space between or around the DS screens"},
    [OPTION_SWAP_SCREENS] = {"Swap screens", "Reverse the top and bottom screens in DS layouts"},
    [OPTION_FILTER] = {"Texture filtering", "Choose how 3D textures are sampled"},
    [OPTION_LOCAL_RESOLUTION] = {"Split-screen resolution", "Auto follows 3D resolution. 4x adapts in four-player races."},
    [OPTION_KART_BOUNCE] = {"Bouncing Yaris", "Squash and stretch player and CPU karts as they bounce"},
    [OPTION_FIRST_PERSON] = {"First-person view", "Drive with the camera at the driver's eye level"},
    [OPTION_VOLUME] = {"Master volume", "All game audio"},
    [OPTION_MUSIC] = {"Music volume", "One Switch races use music from the highest lap"},
    [OPTION_EFFECTS] = {"Sound effects volume", "Engines, voices, items and menu sounds"},
    [OPTION_LOCAL_EFFECTS] = {"Guest effects level", "Race sounds from Players 2 to 4 in One Switch"},
    [OPTION_FPS] = {"FPS counter", "Show the rate of unique game frames"},
    [OPTION_FPS_POSITION] = {"FPS counter position", "Choose a corner for the counter"},
    [OPTION_MINIMAP] = {"Four-player minimap", "Choose a shared center map or individual overlays"},
    [OPTION_AUTO_ACCEL] = {"Auto accelerate", "Hold acceleration while driving unless braking"},
    [OPTION_SWAP_SHOULDERS] = {"Swap item and drift", "Reverse the shoulder buttons while driving"},
    [OPTION_TURBO] = {"Turbo button", "Enable the Turbo binding from the Controller tab"},
    [OPTION_ALWAYS_TURBO] = {"Always turbo", "Boost again when the current one ends"},
    [OPTION_STAR] = {"Permanent star", "Renew star power while racing"},
    [OPTION_OFFROAD] = {"No terrain slowdown", "Maintain speed on slower ground"},
    [OPTION_MINI_TURBO] = {"Easy mini-turbo", "Release a drift to get its boost immediately"},
    [OPTION_NO_SPIN] = {"No spinouts", "Block spin reactions from hazards"},
    [OPTION_NO_SHRINK] = {"No lightning shrink", "Prevent lightning from shrinking your kart"},
    [OPTION_NO_INK] = {"No Blooper ink", "Keep your view clear when a Blooper strikes"},
    [OPTION_SPEED] = {"Top speed", "Raise your speed and acceleration up to 400%"},
    [OPTION_MOON_JUMP] = {"Moon jump", "Tap your drift button for a much higher hop"},
    [OPTION_FAST_RESPAWN] = {"Quick respawn", "Return to the track sooner after a fall"},
    [OPTION_PERFECT_START] = {"Perfect rocket start", "Get the strongest boost when the race starts"},
    [OPTION_GHOST_TRAFFIC] = {"Drive through traffic", "Pass through cars, buses and trucks"},
    [OPTION_LAP_COUNT] = {"VS lap count", "Applies when the next solo VS race loads"},
    [OPTION_MUSHROOMS] = {"Infinite mushrooms", "Keep regular and triple mushrooms after use"},
    [OPTION_FAST_ROULETTE] = {"Instant roulette", "Skip the item box spin"},
    [OPTION_ITEM_OVERRIDE] = {"Item box override", "Choose what your item boxes award"},
    [OPTION_REFILL_ITEM] = {"Refill item", "Keep the chosen item ready when your slot is empty"},
    [OPTION_RAPID_FIRE] = {"Rapid fire", "Hold the item button to use items repeatedly"},
    [OPTION_NO_CPU_ITEMS] = {"No CPU items", "CPU rivals skip item boxes in solo races and battles"},
    [OPTION_CPU_ITEM_OVERRIDE] = {"CPU item boxes", "Choose the item CPU rivals roll when available"},
    [OPTION_MEGA_BOMBS] = {"Mega Bob-ombs", "Double the blast radius of your Bob-ombs"},
    [OPTION_SHORT_FUSE] = {"Short Bob-omb fuse", "Detonate your Bob-ombs shortly after they land"},
    [OPTION_FAST_BLUE_SHELL] = {"Fast blue shells", "Your blue shells chase rivals faster"},
    [OPTION_BLUE_SHELL_SHIELD] = {"Blue shell shield", "Protect your kart from blue shell blasts"},
    [OPTION_LONG_BOO] = {"Longer Boo", "Double the duration of your Boo effect"},
    [OPTION_LONG_BULLET_BILL] = {"Longer Bullet Bill", "Keep Bullet Bill active for up to twice as long"},
    [OPTION_PLAYER_SIZE] = {"Player size", "Change how large your driver and kart look"},
    [OPTION_CPU_SIZE] = {"CPU size", "Change how large CPU drivers and karts look"},
    [OPTION_GHOST_RACERS] = {"Drive through racers", "Your kart passes through other racers"},
};

enum SwitchOption switch_menu_input(OptionMenu *menu, SwitchOptions *options, uint64_t down, uint64_t button_input,
                                    enum SwitchController controller, int mod_count, bool multiplayer) {
    if (menu->binding) {
        if (menu->controller != controller) {
            menu->binding = false;
            menu->controller = controller;
            return OPTION_COUNT;
        }
        if (!menu->binding_armed) {
            menu->binding_armed = !button_input;
        } else if (button_input) {
            if (__builtin_popcountll(button_input) > __builtin_popcountll(menu->captured_chord)) {
                menu->captured_chord = button_input;
            }
        } else if (menu->captured_chord) {
            uint64_t chord = menu->captured_chord;
            menu->binding = false;
            menu->binding_conflict = !switch_assign_binding(&options->bindings, controller, menu->row, chord);
            if (!menu->binding_conflict) menu->dirty = true;
        }
        return OPTION_COUNT;
    }
    menu->controller = controller;
    if (down) menu->binding_conflict = false;
    if (down & (HidNpadButton_L | HidNpadButton_R)) {
        menu->page = (menu->page + ((down & HidNpadButton_R) ? 1 : PAGE_COUNT - 1)) % PAGE_COUNT;
        menu->row = 0;
        return OPTION_COUNT;
    }
    bool mods = menu->page == PAGE_MODS;
    int count = mods ? mod_count + 1 : pages[menu->page].count;
    if (menu->row >= count) menu->row = 0;
    if (down & (HidNpadButton_Up | HidNpadButton_StickLUp)) menu->row = (menu->row + count - 1) % count;
    if (down & (HidNpadButton_Down | HidNpadButton_StickLDown)) menu->row = (menu->row + 1) % count;
    if (mods) return down & HidNpadButton_A ? OPTION_MOD_SELECT : OPTION_COUNT;
    if (menu->page == PAGE_CONTROLLER) {
        if (down & HidNpadButton_A) {
            if (menu->row == CONTROL_COUNT) {
                options->bindings = (SwitchBindings) {0};
                options->value[OPTION_SWAP_SHOULDERS] = 0;
                menu->dirty = true;
            } else {
                menu->binding = true;
                menu->binding_armed = false;
                menu->captured_chord = 0;
            }
        }
        return OPTION_COUNT;
    }
    if (!(down & (HidNpadButton_A | HidNpadButton_Left | HidNpadButton_Right |
                   HidNpadButton_StickLLeft | HidNpadButton_StickLRight))) return OPTION_COUNT;
    enum SwitchOption option = pages[menu->page].first + menu->row;
    int direction = down & (HidNpadButton_Left | HidNpadButton_StickLLeft) ? -1 : 1;
    int previous = options->value[option];
    switch_option_adjust(options, option, direction, multiplayer);
    if (options->value[option] == previous) return OPTION_COUNT;
    menu->dirty = true;
    return option;
}

static const char *option_text(enum SwitchOption option, int value, char buffer[32]) {
    static const char *const layouts[LAYOUT_COUNT] = {"Stacked", "Side by side", "Large top", "Large bottom",
        "Top only", "Bottom only", "Bottom inset", "Top inset"};
    static const char *const gaps[] = {"None", "Default", "Narrow", "Medium", "Wide"};
    static const char *const corners[] = {"Top right", "Top left", "Bottom right", "Bottom left"};
    static const char *const minimaps[] = {"Shared center map", "Hold only", "Always full map", "Hidden",
                                           "Hold or double-click"};
    static const char *const items[SWITCH_ITEM_CHOICES] = {"Off", "Green shell", "Red shell", "Banana", "Fake item box",
        "Mushroom", "Triple mushrooms", "Bob-omb", "Blue shell", "Lightning", "Triple green shells",
        "Triple bananas", "Triple red shells", "Star", "Golden mushroom", "Bullet Bill", "Blooper", "Boo"};
    switch (option) {
        case OPTION_RESOLUTION: snprintf(buffer, 32, "%dx  %d x %d", value, 256 * value, 192 * value); return buffer;
        case OPTION_LOCAL_RESOLUTION:
            if (!value) return "Auto";
            snprintf(buffer, 32, "%dx", value);
            return buffer;
        case OPTION_LAYOUT: return layouts[value];
        case OPTION_LAP_COUNT:
            if (!value) return "Course default";
            snprintf(buffer, 32, "%d", value);
            return buffer;
        case OPTION_SCREEN_GAP: return gaps[value];
        case OPTION_FILTER: return value ? "Smooth" : "Sharp";
        case OPTION_FPS_POSITION: return corners[value];
        case OPTION_MINIMAP: return minimaps[value];
        case OPTION_ITEM_OVERRIDE:
        case OPTION_CPU_ITEM_OVERRIDE:
        case OPTION_REFILL_ITEM: return items[value];
        case OPTION_VOLUME:
        case OPTION_MUSIC:
        case OPTION_EFFECTS:
        case OPTION_LOCAL_EFFECTS:
        case OPTION_PLAYER_SIZE:
        case OPTION_CPU_SIZE:
        case OPTION_SPEED: snprintf(buffer, 32, "%d%%", value); return buffer;
        default: return value ? "On" : "Off";
    }
}

void switch_overlay_draw(const OptionMenu *menu, const SwitchOptions *options, const SwitchMods *mods,
                         const char *mod_notice, int width, int height, int fps,
                         int controllers_ready, bool lan_unavailable, bool splash, bool race_grid, unsigned race_hud,
                         const FrameSnapshot *const frames[], unsigned players, const int screens[][8]) {
    const uint32_t white = 0xf2f7ffff, muted = 0x9cadbdff, accent = 0x79efd1ff;
    float solo_readout_bottom = 0;
    bool two_player_panels = players == 2 && ((screens[0][2] && screens[0][6]) || (screens[1][2] && screens[1][6]));
    s_count = 0;
    if (mods->ctgp_nitro_110 && players && frames[0] && frames[0]->scene == SCENE_TITLE && screens[0][2] > 0) {
        // The fallback CTGP title background has a placeholder baked into its upper-right corner.
        const int *top = screens[0];
        s_x = top[0];
        s_y = top[1];
        s_scale = top[2] / 256.0f;
        rect(201, 0, 55, 14, 0x10182fff);
        const char *version = "Ver. 1.1.0";
        label(254 - text_width(version, 10), 11, 10, white, version);
    }
    s_scale = 1;
    s_x = s_y = 0;
    if (controllers_ready >= 0) {
        s_scale = fminf(width / 1280.0f, height / 720.0f);
        s_x = (width - 1280 * s_scale) * .5f;
        s_y = (height - 720 * s_scale) * .5f;
        panel(256, 545, 768, 136, 18, 0x111b2bf5);
        char status[48];
        snprintf(status, sizeof(status), "%d controllers ready", controllers_ready);
        label(282, 582, 26, white, status);
        label(282, 614, 20, muted, "HOME > Controllers > Change Grip/Order");
        label(282, 648, 19, accent, controllers_ready >= 2 ? "A  Start group     B  Back"
                                                          : "Pair 2 to 4 controllers, then return     B  Back");
    } else if (mod_notice && !menu->open) {
        s_scale = fminf(width / 1280.0f, height / 720.0f);
        s_x = (width - 1280 * s_scale) * .5f;
        s_y = (height - 720 * s_scale) * .5f;
        panel(256, 545, 768, 82, 18, 0x111b2bf5);
        label(282, 594, 22, white, mod_notice);
    } else if (lan_unavailable && !menu->open) {
        s_scale = height / 720.0f;
        label(12, 704, 20, white, "Local wireless unavailable. Check your Wi-Fi connection.");
    } else if (splash && !menu->open) {
        const char *credit = "ported by: xFlippy";
        s_scale = height / 720.0f;
        label(width / (2 * s_scale) - text_width(credit, 24) / 2, 698, 24, white, credit);
    } else if (menu->open) {
        rect(0, 0, width, height, 0x060b16bc);
        s_scale = fminf(width / 1280.0f, height / 720.0f);
        s_x = (width - 1280 * s_scale) * .5f;
        s_y = (height - 720 * s_scale) * .5f;
        panel(124, 77, 1032, 580, 25, 0x090d18da);
        panel(128, 69, 1024, 578, 24, 0x35485fff);
        panel(129, 70, 1022, 576, 23, 0x111b2bff);
        label(163, 138, 42, white, "Settings");
        rect(162, 162, 956, 1, 0x364459ff);
        rect(392, 187, 1, 381, 0x364459ff);
        for (int i = 0; i < PAGE_COUNT; i++) {
            int y = 199 + 44 * i;
            if (i == menu->page) {
                panel(162, y, 208, 40, 12, 0x243b4aff);
                rect(162, y + 10, 3, 20, accent);
            }
            label(183, y + 29, 22, i == menu->page ? accent : muted, pages[i].title);
        }
        if (menu->page == 0) {
            int screens[8];
            switch_display_layout(options, 176, 99, screens);
            panel(176, 465, 180, 103, 9, 0x536983ff);
            panel(178, 467, 176, 99, 7, 0x0b1322ff);
            int first = screens[2] * screens[3] < screens[6] * screens[7] ? 1 : 0;
            for (int i = 0; i < 2; i++) {
                int index = i ^ first;
                const int *screen = screens + index * 4;
                if (screen[2] > 2 && screen[3] > 2)
                    rect(179 + screen[0], 468 + screen[1], screen[2] - 2, screen[3] - 2,
                         index == 0 ? 0x79efd1ff : 0x657d94ff);
            }
        }
        label(420, 217, 30, white, pages[menu->page].title);
        bool mod_page = menu->page == PAGE_MODS;
        bool controller_page = menu->page == PAGE_CONTROLLER;
        if (controller_page) label(780, 215, 16, muted,
                                  menu->controller == CONTROLLER_SIDEWAYS ? "Sideways Joy-Con" : "Full controller");
        if (menu->page > PAGE_CONTROLLER && !mod_page) {
            label(706, 215, 15, muted, pages[menu->page].first + menu->row == OPTION_COMPLETE
                  ? "Reopen the game menu to refresh." : "Solo only. Disabled in Time Trials.");
        }
        int item_count = mod_page ? mods->count + 1 : pages[menu->page].count;
        int scroll = item_count > VISIBLE_ROWS ? menu->row - VISIBLE_ROWS / 2 : 0;
        if (scroll < 0) scroll = 0;
        if (item_count > VISIBLE_ROWS && scroll > item_count - VISIBLE_ROWS) scroll = item_count - VISIBLE_ROWS;
        for (int i = scroll; i < item_count && i < scroll + VISIBLE_ROWS; i++) {
            enum SwitchOption option = pages[menu->page].first + i;
            bool selected = i == menu->row;
            int y = 234 + (i - scroll) * 67;
            panel(415, y, 702, 61, 13, selected ? 0x446977ff : 0x202c3dff);
            panel(416, y + 1, 700, 59, 12, selected ? 0x263e4dff : 0x1b2739ff);
            panel(863, y + 10, 234, 41, 10, selected ? 0x152a38ff : 0x111a2aff);
            char value_buffer[384];
            const char *value;
            if (mod_page) {
                const char *file = i ? mods->files[i - 1] : "";
                char name[SWITCH_MOD_NAME_SIZE];
                snprintf(name, sizeof(name), "%s", i ? file : "Vanilla");
                if (i) name[strlen(name) - 7] = '\0';
                size_t length = strlen(name);
                if (text_width(name, 22) > 400) {
                    do { name[--length] = '\0'; } while (text_width(name, 22) > 375);
                    strcat(name, "...");
                }
                bool active = !strcasecmp(file, options->active_mod);
                label(437, y + 25, 22, white, name);
                label(437, y + 46, 15, muted, i ? (active ? "A  Disable and restart" : "A  Enable and restart")
                     : (active ? "Original game" : "A  Return to the original game"));
                value = active ? "Active" : "Off";
            } else if (controller_page) {
                if (i == CONTROL_COUNT) {
                    label(437, y + 37, 22, white, "Restore default controls");
                    value = "A  Reset";
                } else {
                    label(437, y + 37, 22, white, switch_control_names[i]);
                    if (selected && menu->binding) {
                        if (menu->captured_chord) {
                            switch_describe_chord(menu->controller, menu->captured_chord, value_buffer, sizeof(value_buffer));
                        } else {
                            snprintf(value_buffer, sizeof(value_buffer), "%s",
                                     menu->binding_armed ? "Press buttons" : "Release buttons");
                        }
                    } else {
                        switch_describe_binding(&options->bindings, menu->controller, i,
                                                options->value[OPTION_SWAP_SHOULDERS], value_buffer, sizeof(value_buffer));
                    }
                    value = value_buffer;
                }
            } else {
                label(437, y + 25, 22, white, rows[option].name);
                label(437, y + 46, 15, muted, rows[option].detail);
                int setting = options->value[option];
                if (option == OPTION_RESOLUTION && (players > 1 || (players && frames[0] && frames[0]->net)) &&
                    setting > SWITCH_MULTIPLAYER_SCALE_MAX) {
                    setting = SWITCH_MULTIPLAYER_SCALE_MAX;
                }
                value = option_text(option, setting, value_buffer);
            }
            float value_size = controller_page ? fminf(18, 218.0f * 18 / fmaxf(1, text_width(value, 18))) : 18;
            label(980 - text_width(value, value_size) / 2, y + 37, value_size, selected ? accent : white, value);
            if (selected && !mod_page && !controller_page) {
                label(878, y + 37, 19, accent, "<");
                label(1073, y + 37, 19, accent, ">");
            }
        }
        if (item_count > VISIBLE_ROWS) {
            rect(1126, 234, 3, 329, 0x364459ff);
            rect(1126, 234 + scroll * 329 / item_count, 3, VISIBLE_ROWS * 329 / item_count, accent);
        }
        if (mod_page && *mods->status) label(420, 577, 16, accent, mods->status);
        else if (mod_page && !mods->count) label(420, 331, 19, muted, "Add .xdelta patches to the Mods folder beside mkds.nds.");
        if (controller_page && menu->binding_conflict) {
            label(420, 577, 16, accent, "Choose another combination to keep Open Settings available.");
        } else if (controller_page && menu->binding) {
            label(420, 577, 16, accent, "Press buttons together, then release them to save.");
        }
        rect(162, 583, 956, 1, 0x364459ff);
        if (!menu->binding) {
            label(163, 617, 19, muted, "L / R   Tabs");
            label(418, 617, 19, muted, "D-pad   Navigate");
            label(649, 617, 19, muted, mod_page ? "A   Select" : controller_page ? "A   Bind" : "A   Change");
            label(907, 617, 19, accent, "B   Resume");
        }
    } else {
        for (unsigned player = 0; player < players; player++) {
            const FrameSnapshot *frame = frames[player];
            const int *view = screens[player];
            if (!frame || !frame->driving || !gpu2d_engine_a_on_top(frame) || !view[2] ||
                (players > 1 && (!race_grid || two_player_panels))) continue;

            s_x = view[0];
            s_y = view[1];
            s_scale = view[3] / 192.0f;
            float right = view[2] / s_scale - 8;
            float top = SWITCH_LAP_Y + 12;
            if (players == SWITCH_MAX_LOCAL_PLAYERS) {
                if (player % 2 == 0) right = SWITCH_LAP_LEFT_X;
                top = SWITCH_LAP_FOUR_PLAYER_Y + 10;
            } else if (players == 2 && player == 1) {
                top = SWITCH_LAP_TWO_PLAYER_BOTTOM_Y + 12;
            }

            if (race_hud & SWITCH_HUD_SMALL_TIMER) top += 14;
            if (options->value[OPTION_SPEEDOMETER]) {
                draw_speedometer(&frame->speedometer, right, top, SWITCH_SMALL_RACE_HUD_SCALE);
                top += SWITCH_SPEEDOMETER_HEIGHT * SWITCH_SMALL_RACE_HUD_SCALE;
            }
            if (players == 1 && !view[6]) {
                solo_readout_bottom = s_y + (top + 2) * s_scale;
            }
        }
        for (unsigned player = 0; player < players; player++) {
            const FrameSnapshot *frame = frames[player];
            if (!frame || frame->shy_guy_pick == SWITCH_SHY_GUY_UNAVAILABLE) continue;
            const int *layout = screens[player];
            const int *screen = layout + (layout[6] > 0 ? 4 : 0);
            const bool preview = frame->shy_guy_pick == SWITCH_SHY_GUY_PREVIEW;
            const bool selected = preview || frame->shy_guy_pick == SWITCH_SHY_GUY_SELECTED;
            const SwitchShyGuyPortrait *portrait = &frame->shy_guy_portrait;
            s_x = screen[0];
            s_y = screen[1];
            s_scale = screen[2] / 256.0f;
            panel(SWITCH_SHY_GUY_X, SWITCH_SHY_GUY_Y, SWITCH_SHY_GUY_SIZE, SWITCH_SHY_GUY_SIZE, 4,
                  selected ? 0xffe231ff : 0xd6e8efff);
            panel(SWITCH_SHY_GUY_X + 2, SWITCH_SHY_GUY_Y + 2, SWITCH_SHY_GUY_SIZE - 4, SWITCH_SHY_GUY_SIZE - 4, 3,
                  0x315475ff);
            draw_shy_guy_portrait(portrait, SWITCH_SHY_GUY_X + 3, SWITCH_SHY_GUY_Y + 3, SWITCH_SHY_GUY_SIZE - 6);
            if (selected) {
                int hint_x = SWITCH_SHY_GUY_X + SWITCH_SHY_GUY_SIZE + 4;
                panel(hint_x, SWITCH_SHY_GUY_Y + 8, 63, 16, 3, 0x0b1628dc);
                label(hint_x + 5, SWITCH_SHY_GUY_Y + 20, 10, white, "L/R  Color");
            }
            if (selected && !preview && layout[2] > 0) {
                s_x = layout[0];
                s_y = layout[1];
                s_scale = layout[2] / 256.0f;
                draw_shy_guy_portrait(portrait, 88, 52, 80);
            }
        }
    }
    if (!menu->open && controllers_ready < 0 && !lan_unavailable && !splash && options->value[OPTION_FPS] && fps >= 0) {
        char number[24];
        snprintf(number, sizeof(number), "%d FPS", fps);
        s_scale = height / 720.0f;
        int position = options->value[OPTION_FPS_POSITION];
        s_x = position & 1 ? 15 * s_scale : width - 113 * s_scale;
        s_y = position & 2 ? height - 49 * s_scale : 13 * s_scale;
        if (race_grid && players == 2 && !two_player_panels) {
            s_x = (width - 98 * s_scale) * 0.5f;
        } else if (race_grid && players <= SWITCH_SHARED_MAP_PLAYERS) {
            if (players == SWITCH_SHARED_MAP_PLAYERS) s_x = width - 113 * s_scale;
            s_y = height - 49 * s_scale;
        } else if (race_grid) {
            // Offset the counter from the item, lap, and position HUD at the outer edges.
            s_x += (position & 1 ? 150 : -150) * s_scale;
        } else if (race_hud & SWITCH_HUD_MAP) {
            const int *view = screens[0];
            s_x = position & 1 ? view[0] + 174 * s_scale :
                  view[0] + view[2] - ((position & 2) ? 348 : 113) * s_scale;
            if (position == 0) s_y = view[1] + 98 * s_scale;
        }
        if (position == 0 && solo_readout_bottom > s_y) s_y = solo_readout_bottom;
        panel(0, 0, 98, 36, 8, 0x0b1628dc);
        label(49 - text_width(number, 20) / 2, 25, 20, accent, number);
    }
    if (!s_count) return;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(s_program);
    glUniform2f(s_viewport, width, height);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_atlas);
    glBindVertexArray(s_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
    glBufferData(GL_ARRAY_BUFFER, s_count * sizeof(Vertex), s_vertices, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, s_count);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisable(GL_BLEND);
}
