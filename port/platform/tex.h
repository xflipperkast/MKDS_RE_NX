#pragma once

#include "gpu2d.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TEX_WIDTH(teximage) (8u << (((teximage) >> 20) & 7))
#define TEX_HEIGHT(teximage) (8u << (((teximage) >> 23) & 7))

// Decodes the texture described by TEXIMAGE_PARAM / PLTT_BASE into out (width * height RGBA, alpha 0..31 in bits
// 24..31). Returns false for "no texture".
bool tex_decode(const VramMap *map, const uint8_t *vram, uint32_t teximage, uint32_t pltt, uint32_t *out);

#ifdef __SWITCH__
enum { TEX_DATA_SIZE = 0x80000, TEX_PALETTE_SIZE = 0x20000, TEX_CHANGE_BLOCK = 64 };
typedef struct TexVramChanges {
    uint8_t previous[TEX_DATA_SIZE + TEX_PALETTE_SIZE];
    uint16_t prefix[(TEX_DATA_SIZE + TEX_PALETTE_SIZE) / TEX_CHANGE_BLOCK + 1];
    bool mapped[(TEX_DATA_SIZE + TEX_PALETTE_SIZE) / 0x4000];
} TexVramChanges;

bool tex_find_changes(TexVramChanges *changes, const VramMap *map, const uint8_t *vram);
bool tex_uses_changes(const TexVramChanges *changes, const VramMap *map, const uint8_t *vram,
                      uint32_t teximage, uint32_t pltt);
#endif

#ifdef __cplusplus
}
#endif
