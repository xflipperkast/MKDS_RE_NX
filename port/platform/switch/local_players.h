#pragma once

#include "guest_if.h"
#include "hostapi.h"

#include "switch_local.h"

void switch_local_net_set_players(unsigned count);
bool switch_sockets_acquire(void);
void switch_sockets_release(void);
bool switch_lan_start(void);
void switch_lan_stop(void);
void switch_sockets_shutdown(void);
void switch_lan_mac(uint8_t mac[6]);
void switch_lan_send(const HostNetAddr *to, const void *data, uint32_t size);
int32_t switch_lan_recv(void *data, uint32_t capacity, HostNetAddr *from);

#define DECLARE_LOCAL_PLAYER(player) \
    bool player##_mem_init(void); \
    void player##_mem_reset(void); \
    extern uint8_t *player##_vram_banks; \
    void player##_vram_sync(void); \
    void player##_vram_remap(int bank); \
    bool player##_net_open(void); \
    void player##_net_close(void); \
    void player##_net_mac(uint8_t *mac); \
    void player##_net_send(const HostNetAddr *to, const void *data, uint32_t size); \
    int32_t player##_net_recv(void *data, uint32_t capacity, HostNetAddr *from); \
    void player##_present_init(void); \
    void player##_present_reset(void); \
    void player##_present_update(const FrameSnapshot *frame, int scale); \
    void player##_present_start_worker(void); \
    void player##_present_stop_worker(void); \
    bool player##_present_prepare(const FrameSnapshot *frame, int scale); \
    void player##_present_stage_3d(const FrameSnapshot *frame, int scale); \
    void player##_present_finish(void); \
    void player##_present_set_scale(int scale); \
    void player##_present_set_wide(float aspect); \
    void player##_present_set_bottom_visible(bool visible); \
    void player##_present_draw_region(const int layout[8], int x, int width, int height); \
    void player##_present_draw_minimap(const int view[4], int width, int height, bool full_course); \
    void player##_gl3d_set_texture_filter(int filter);

DECLARE_LOCAL_PLAYER(player2)
DECLARE_LOCAL_PLAYER(player3)
DECLARE_LOCAL_PLAYER(player4)
#undef DECLARE_LOCAL_PLAYER
