#include "local_players.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>
#include <switch.h>

// Keep discovery and directed game traffic separate so both use the same station address.
enum { BEACON_PORT = 23535 };
static int station_socket = -1, beacon_socket = -1;
static uint32_t local_ip, subnet_mask, broadcast_ip;
static pthread_mutex_t lan_lock = PTHREAD_MUTEX_INITIALIZER;

static int open_udp(uint16_t port) {
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return -1;
    int enabled = 1;
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &enabled, sizeof(enabled)) == 0 &&
        bind(fd, (const struct sockaddr *) &addr, sizeof(addr)) == 0 &&
        fcntl(fd, F_SETFL, O_NONBLOCK) == 0) return fd;
    close(fd);
    return -1;
}

bool switch_lan_start(void) {
    pthread_mutex_lock(&lan_lock);
    if (station_socket >= 0) {
        pthread_mutex_unlock(&lan_lock);
        return true;
    }
    if (!switch_sockets_acquire()) {
        pthread_mutex_unlock(&lan_lock);
        return false;
    }
    local_ip = subnet_mask = 0;
    if (R_SUCCEEDED(nifmInitialize(NifmServiceType_User))) {
        uint32_t gateway, dns1, dns2;
        if (R_FAILED(nifmGetCurrentIpConfigInfo(&local_ip, &subnet_mask, &gateway, &dns1, &dns2))) {
            local_ip = subnet_mask = 0;
        }
        nifmExit();
    }
    broadcast_ip = (local_ip & subnet_mask) | ~subnet_mask;
    station_socket = open_udp(0);
    beacon_socket = open_udp(BEACON_PORT);
    bool ready = station_socket >= 0 && beacon_socket >= 0;
    if (!ready) {
        if (station_socket >= 0) close(station_socket);
        if (beacon_socket >= 0) close(beacon_socket);
        station_socket = beacon_socket = -1;
        switch_sockets_release();
    }
    pthread_mutex_unlock(&lan_lock);
    return ready;
}

void switch_lan_stop(void) {
    pthread_mutex_lock(&lan_lock);
    if (station_socket >= 0) {
        close(station_socket);
        close(beacon_socket);
        station_socket = beacon_socket = -1;
        switch_sockets_release();
    }
    pthread_mutex_unlock(&lan_lock);
}

void switch_lan_send(const HostNetAddr *to, const void *data, uint32_t size) {
    if (to && (!to->ip || !to->port || to->port > UINT16_MAX)) return;
    pthread_mutex_lock(&lan_lock);
    if (station_socket >= 0) {
        struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(to ? to->port : BEACON_PORT)};
        addr.sin_addr.s_addr = to ? to->ip : broadcast_ip;
        if ((addr.sin_addr.s_addr & subnet_mask) == (local_ip & subnet_mask)) {
            sendto(station_socket, data, size, 0, (const struct sockaddr *) &addr, sizeof(addr));
        }
    }
    pthread_mutex_unlock(&lan_lock);
}

int32_t switch_lan_recv(void *data, uint32_t capacity, HostNetAddr *from) {
    int32_t size = -1;
    pthread_mutex_lock(&lan_lock);
    if (station_socket >= 0) {
        struct sockaddr_in addr;
        socklen_t len = sizeof(addr);
        size = recvfrom(station_socket, data, capacity, 0, (struct sockaddr *) &addr, &len);
        if (size < 0) {
            len = sizeof(addr);
            size = recvfrom(beacon_socket, data, capacity, 0, (struct sockaddr *) &addr, &len);
        }
        if (size >= 0) {
            uint32_t ip = addr.sin_addr.s_addr;
            if ((ip & subnet_mask) == (local_ip & subnet_mask)) {
                *from = (HostNetAddr) {ip, ntohs(addr.sin_port)};
            } else {
                size = -1;
            }
        }
    }
    pthread_mutex_unlock(&lan_lock);
    return size;
}
