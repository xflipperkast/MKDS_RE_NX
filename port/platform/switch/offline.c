#include "local_players.h"

#include <pthread.h>
#include <string.h>

// The game's local wireless protocol runs between the guests on this Switch.
enum { PACKET_COUNT = 128, PACKET_BYTES = 2048 };
typedef struct LocalPacket {
    uint32_t size;
    unsigned sender;
    uint8_t data[PACKET_BYTES];
} LocalPacket;

static struct LocalEndpoint {
    bool open;
    unsigned head, count;
    LocalPacket packets[PACKET_COUNT];
} endpoints[SWITCH_MAX_LOCAL_PLAYERS];
static pthread_mutex_t net_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned active_players;

void switch_local_net_set_players(unsigned count) {
    pthread_mutex_lock(&net_lock);
    active_players = count;
    for (unsigned player = 0; player < SWITCH_MAX_LOCAL_PLAYERS; player++) {
        endpoints[player].head = endpoints[player].count = 0;
    }
    pthread_mutex_unlock(&net_lock);
}

static bool net_open(unsigned player) {
    pthread_mutex_lock(&net_lock);
    endpoints[player].open = true;
    pthread_mutex_unlock(&net_lock);
    return true;
}

static void net_close(unsigned player) {
    pthread_mutex_lock(&net_lock);
    endpoints[player].open = false;
    endpoints[player].head = endpoints[player].count = 0;
    pthread_mutex_unlock(&net_lock);
}

static void net_mac(unsigned player, uint8_t *mac) {
    mac = (void *) (uintptr_t) (uint32_t) (uintptr_t) mac;
    if (player == 0) {
        switch_lan_mac(mac);
        return;
    }
    // Keep station addresses distinct from the WFC access point in wfc.c.
    const uint8_t address[6] = {0x02, 0x4d, 0x4b, 0x44, 0x4c, player + 1};
    memcpy(mac, address, sizeof(address));
}

static void net_send(unsigned player, const HostNetAddr *to, const void *data, uint32_t size) {
    to = (const HostNetAddr *) (uintptr_t) (uint32_t) (uintptr_t) to;
    data = (const void *) (uintptr_t) (uint32_t) (uintptr_t) data;
    if (size > PACKET_BYTES) return;
    pthread_mutex_lock(&net_lock);
    if (!active_players && player == 0 && endpoints[0].open) {
        switch_lan_send(to, data, size);
    } else if (player < active_players && endpoints[player].open) {
        for (unsigned peer = 0; peer < active_players; peer++) {
            struct LocalEndpoint *target = &endpoints[peer];
            if (peer == player || (to && to->port != peer + 1) || !target->open || target->count == PACKET_COUNT)
                continue;
            LocalPacket *packet = &target->packets[(target->head + target->count) % PACKET_COUNT];
            packet->size = size;
            packet->sender = player;
            memcpy(packet->data, data, size);
            target->count++;
        }
    }
    pthread_mutex_unlock(&net_lock);
}

static int32_t net_recv(unsigned player, void *data, uint32_t capacity, HostNetAddr *from) {
    data = (void *) (uintptr_t) (uint32_t) (uintptr_t) data;
    from = (HostNetAddr *) (uintptr_t) (uint32_t) (uintptr_t) from;
    pthread_mutex_lock(&net_lock);
    struct LocalEndpoint *source = &endpoints[player];
    int32_t size = -1;
    if (!active_players && player == 0 && source->open) {
        size = switch_lan_recv(data, capacity, from);
    } else if (source->count) {
        LocalPacket *packet = &source->packets[source->head];
        source->head = (source->head + 1) % PACKET_COUNT;
        source->count--;
        if (packet->size <= capacity) {
            size = packet->size;
            memcpy(data, packet->data, size);
            *from = (HostNetAddr) {0, packet->sender + 1};
        }
    }
    pthread_mutex_unlock(&net_lock);
    return size;
}

bool hapi_net_open(void) { return net_open(0); }
void hapi_net_close(void) { net_close(0); }
void hapi_net_mac(uint8_t *mac) { net_mac(0, mac); }
void hapi_net_send(const HostNetAddr *to, const void *data, uint32_t size) { net_send(0, to, data, size); }
int32_t hapi_net_recv(void *data, uint32_t capacity, HostNetAddr *from) { return net_recv(0, data, capacity, from); }

bool player2_net_open(void) { return net_open(1); }
void player2_net_close(void) { net_close(1); }
void player2_net_mac(uint8_t *mac) { net_mac(1, mac); }
void player2_net_send(const HostNetAddr *to, const void *data, uint32_t size) { net_send(1, to, data, size); }
int32_t player2_net_recv(void *data, uint32_t capacity, HostNetAddr *from) { return net_recv(1, data, capacity, from); }

bool player3_net_open(void) { return net_open(2); }
void player3_net_close(void) { net_close(2); }
void player3_net_mac(uint8_t *mac) { net_mac(2, mac); }
void player3_net_send(const HostNetAddr *to, const void *data, uint32_t size) { net_send(2, to, data, size); }
int32_t player3_net_recv(void *data, uint32_t capacity, HostNetAddr *from) { return net_recv(2, data, capacity, from); }

bool player4_net_open(void) { return net_open(3); }
void player4_net_close(void) { net_close(3); }
void player4_net_mac(uint8_t *mac) { net_mac(3, mac); }
void player4_net_send(const HostNetAddr *to, const void *data, uint32_t size) { net_send(3, to, data, size); }
int32_t player4_net_recv(void *data, uint32_t capacity, HostNetAddr *from) { return net_recv(3, data, capacity, from); }
