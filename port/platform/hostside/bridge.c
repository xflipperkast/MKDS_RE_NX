// Host side of the arm64 build: loads the guest image (the game and the DS platform layer compiled with 32-bit
// pointers, tools/build_guest.py) below 4 GiB and connects it to the host.
//
// - The image is an ELF32 AArch64 executable linked at GUEST_BASE, embedded in this library; its segments are
//   copied to their addresses.
// - Everything the guest can see must be below 4 GiB: its image, the DS memory map, the memory the host gives it
//   (host_low_alloc) and the stacks it runs on. Threads the host creates for the guest get stacks there; host threads
//   that call into the guest (renderer, audio) switch to a stack there for the call (guest_call).
// - The guest calls the host through an import table of 64-bit function addresses (HOST_IMPORTS).
#include "port.h"
#include "hostapi.h"
#include "guest_if.h"
#include "guest_abi.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#ifdef __SWITCH__
#include "../switch/low_memory.h"
#include "../switch/local_players.h"
#else
#include <sys/mman.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#endif

extern const uint8_t guest_image_start[], guest_image_end[]; // guest_image.S

// ------------------------------------------------------------------------------------------------ low memory
#define LOW_ARENA_SIZE (192u << 20)
#define STACK_SIZE (2u << 20)
#define STACK_COUNT 64

#ifdef __SWITCH__
#define GUEST_ARENA_SIZE (256u << 10)
static __thread unsigned t_guest_player;
static size_t s_guest_arena_used[SWITCH_MAX_LOCAL_PLAYERS];
#endif

static uint8_t *s_arena;
static size_t s_arena_used;
static pthread_mutex_t s_arena_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *s_stacks;
static uint64_t s_stack_used; // bit per stack

void *host_low_alloc(size_t size) {
    pthread_mutex_lock(&s_arena_lock);
    size = (size + 63) & ~(size_t) 63;
    void *p = NULL;
    size_t shared_capacity = LOW_ARENA_SIZE;
#ifdef __SWITCH__
    shared_capacity -= (SWITCH_MAX_LOCAL_PLAYERS - 1) * GUEST_ARENA_SIZE;
    if (t_guest_player != 0) {
        size_t *used = &s_guest_arena_used[t_guest_player];
        if (s_arena && *used + size <= GUEST_ARENA_SIZE) {
            p = s_arena + shared_capacity + (t_guest_player - 1) * GUEST_ARENA_SIZE + *used;
            *used += size;
        }
    } else
#endif
    if (s_arena && s_arena_used + size <= shared_capacity) {
        p = s_arena + s_arena_used;
        s_arena_used += size;
    }
    pthread_mutex_unlock(&s_arena_lock);
    if (!p) port_log("bridge: low memory exhausted (%zu bytes)", size);
    return p;
}

// The stacks of the guest's threads: a thread that ended gives its stack back once it is joined (it ran on it until
// the very end), so that the game can start threads again and again (online play starts one per connection).
static pthread_t s_stack_thread[STACK_COUNT];
static uint64_t s_stack_ended; // threads that ended and wait to be joined
static uint64_t s_stack_reaping;
#ifdef __SWITCH__
static unsigned s_stack_owner[STACK_COUNT]; // player + 1 for guest threads, zero for host call stacks
#endif
static pthread_key_t s_stack_key;
static pthread_once_t s_stack_once = PTHREAD_ONCE_INIT;

static void stack_thread_ended(void *slot) {
    pthread_mutex_lock(&s_arena_lock);
    s_stack_ended |= 1ull << ((uintptr_t) slot - 1);
    pthread_mutex_unlock(&s_arena_lock);
}

static void stack_key_init(void) { pthread_key_create(&s_stack_key, stack_thread_ended); }

// The caller claims the slot in s_stack_reaping before joining.
static void join_stack_thread(unsigned slot) {
    pthread_join(s_stack_thread[slot], NULL);
    uint64_t bit = 1ull << slot;
    pthread_mutex_lock(&s_arena_lock);
    s_stack_used &= ~bit;
    s_stack_ended &= ~bit;
    s_stack_reaping &= ~bit;
#ifdef __SWITCH__
    s_stack_owner[slot] = 0;
#endif
    pthread_mutex_unlock(&s_arena_lock);
}

static uint8_t *alloc_stack(void) {
    for (int pass = 0; pass < 2; pass++) {
        pthread_mutex_lock(&s_arena_lock);
        for (int i = 0; i < STACK_COUNT; i++) {
            if (!(s_stack_used & (1ull << i))) {
                s_stack_used |= 1ull << i;
                pthread_mutex_unlock(&s_arena_lock);
                return s_stacks + (size_t) i * STACK_SIZE;
            }
        }
        uint64_t ended = s_stack_ended & ~s_stack_reaping;
        s_stack_reaping |= ended;
        pthread_mutex_unlock(&s_arena_lock);
        // All in use: the stacks of the threads that ended come back.
        for (int i = 0; i < STACK_COUNT; i++) {
            if (!(ended & (1ull << i))) continue;
            join_stack_thread(i);
        }
    }
    port_fatal("bridge: out of guest stacks");
}

#ifndef __SWITCH__
static void *map_low(uint32_t addr, size_t size) {
    void *p = mmap((void *) (uintptr_t) addr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,
                   -1, 0);
    if (p != (void *) (uintptr_t) addr) {
        port_log("bridge: cannot map %08x+%zx", addr, size);
        if (p != MAP_FAILED) munmap(p, size);
        return NULL;
    }
    return p;
}
#endif

// ------------------------------------------------------------------------------------------------ calls
// Calls fn(a0, a1, a2) with the stack pointer at stack_top (guest_call.S).
uint64_t guest_call_on_stack(uint64_t fn, uint64_t a0, uint64_t a1, uint64_t a2, void *stack_top);
__asm__(".text\n.globl guest_call_on_stack\n.type guest_call_on_stack, %function\n"
        "guest_call_on_stack:\n"
        "  stp x29, x30, [sp, #-32]!\n"
        "  str x19, [sp, #16]\n"
        "  mov x29, sp\n"
        "  mov x19, sp\n"
        "  mov x16, x0\n"
        "  mov x0, x1\n"
        "  mov x1, x2\n"
        "  mov x2, x3\n"
        "  mov sp, x4\n"
        "  blr x16\n"
        "  mov sp, x19\n"
        "  ldr x19, [sp, #16]\n"
        "  ldp x29, x30, [sp], #32\n"
        "  ret\n");

static __thread uint8_t *t_call_stack; // this host thread's stack for calls into the guest
static __thread bool t_on_guest_stack;  // threads started for the guest already run on one

static uint64_t guest_call(uint32_t fn, uint64_t a0, uint64_t a1, uint64_t a2) {
    if (t_on_guest_stack) {
        return ((uint64_t (*)(uint64_t, uint64_t, uint64_t)) (uintptr_t) fn)(a0, a1, a2);
    }
    if (!t_call_stack) t_call_stack = alloc_stack();
    return guest_call_on_stack(fn, a0, a1, a2, t_call_stack + STACK_SIZE);
}

typedef struct Start {
    void (*fn)(void *);
    void *arg;
    uint8_t *stack;
#ifdef __SWITCH__
    unsigned player;
#endif
} Start;

static void *thread_main(void *p) {
    Start *s = p;
    t_on_guest_stack = true;
    uint8_t *stack = s->stack;
    pthread_setspecific(s_stack_key, (void *) (uintptr_t) ((stack - s_stacks) / STACK_SIZE + 1));
    void (*fn)(void *) = s->fn;
    void *arg = s->arg;
#ifdef __SWITCH__
    t_guest_player = s->player;
#endif
    free(s);
#ifdef __SWITCH__
    // libnx manages its own pthread stacks. Keep that stack for the host thread
    // and switch to the low stack while running the game and its host imports.
    guest_call_on_stack((uintptr_t) fn, (uintptr_t) arg, 0, 0, stack + STACK_SIZE);
#else
    fn(arg);
#endif
    return NULL;
}

void host_start_guest_thread(void (*fn)(void *), void *arg) {
    Start *s = malloc(sizeof(*s));
    s->fn = fn;
    s->arg = arg;
    pthread_once(&s_stack_once, stack_key_init);
    s->stack = alloc_stack();
    unsigned slot = (s->stack - s_stacks) / STACK_SIZE;
#ifdef __SWITCH__
    s->player = t_guest_player;
#endif
    pthread_attr_t attr;
    pthread_attr_init(&attr);
#ifndef __SWITCH__
    pthread_attr_setstack(&attr, s->stack, STACK_SIZE);
#endif
    pthread_t t;
    // The slot's thread is set before the thread can end (the lock is held while it starts).
    pthread_mutex_lock(&s_arena_lock);
    if (pthread_create(&t, &attr, thread_main, s) != 0) {
        pthread_mutex_unlock(&s_arena_lock);
        port_fatal("bridge: pthread_create failed");
    }
    s_stack_thread[slot] = t;
#ifdef __SWITCH__
    s_stack_owner[slot] = t_guest_player + 1;
#endif
    pthread_mutex_unlock(&s_arena_lock);
    pthread_attr_destroy(&attr);
}

// ------------------------------------------------------------------------------------------------ loading
typedef struct Elf32Header {
    uint8_t ident[16];
    uint16_t type, machine;
    uint32_t version, entry, phoff, shoff, flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
} Elf32Header;
typedef struct Elf32Phdr {
    uint32_t type, offset, vaddr, paddr, filesz, memsz, flags, align;
} Elf32Phdr;

static const GuestHeader *s_header;

static const GuestHeader *load_image(const uint8_t *img, size_t image_size, uint32_t base, bool mapped) {
    if (image_size < sizeof(Elf32Header)) return false;
    const Elf32Header *eh = (const Elf32Header *) img;
    if (memcmp(eh->ident, "\x7f" "ELF", 4) != 0 || eh->ident[4] != 1 || eh->machine != 183) {
        port_log("bridge: the embedded guest is not an ELF32 AArch64 image");
        return false;
    }
    if (eh->phentsize != sizeof(Elf32Phdr) ||
        eh->phoff > image_size || eh->phnum > (image_size - eh->phoff) / eh->phentsize)
        return false;
    for (int i = 0; i < eh->phnum; i++) {
        const Elf32Phdr *ph = (const Elf32Phdr *) (img + eh->phoff + i * eh->phentsize);
        if (ph->type != 1) continue; // PT_LOAD
        if (ph->offset > image_size || ph->filesz > image_size - ph->offset ||
            ph->filesz > ph->memsz || (uint64_t)ph->vaddr + ph->memsz > UINT32_MAX - 0xffff)
            return false;
        uint32_t start = ph->vaddr & ~0xffffu, end = (ph->vaddr + ph->memsz + 0xffff) & ~0xffffu;
#ifdef __SWITCH__
        // The fixed-address linker script aligns both segments to 64 KiB.
        if (start != ph->vaddr || (ph->flags & 3) == 3) return NULL;
        if (mapped) {
            if (ph->flags & 2) {
                uint8_t *p = (void *) (uintptr_t) start;
                memcpy(p, img + ph->offset, ph->filesz);
                memset(p + ph->filesz, 0, end - start - ph->filesz);
            }
        } else if (!nx_map_low(start, end - start, img + ph->offset, ph->filesz, ph->flags & 1)) {
            return false;
        }
#else
        (void) mapped;
        uint8_t *p = map_low(start, end - start);
        if (!p) return false;
        memcpy((void *) (uintptr_t) ph->vaddr, img + ph->offset, ph->filesz);
        int prot = PROT_READ | (ph->flags & 2 ? PROT_WRITE : 0) | (ph->flags & 1 ? PROT_EXEC : 0);
        if (mprotect(p, end - start, prot) != 0) {
            port_log("bridge: mprotect of the guest image failed");
            return false;
        }
        if (ph->flags & 1) __builtin___clear_cache((char *) p, (char *) p + (end - start));
#endif
    }
    const GuestHeader *header = (const GuestHeader *) (uintptr_t) base;
    if (header->magic != GUEST_MAGIC) {
        port_log("bridge: no guest header");
        return false;
    }
    uint64_t *imports = (uint64_t *) (uintptr_t) header->imports;
    int n = 0;
#define FILL(name) imports[n++] = (uint64_t) (uintptr_t) name;
    HOST_IMPORTS(FILL)
    if ((uint32_t) n != header->import_count) {
        port_log("bridge: import count mismatch (%d, guest %u)", n, header->import_count);
        return false;
    }
    port_log("bridge: guest image loaded (%zu KiB)", image_size / 1024);
    return header;
}

bool guest_load(void) {
#ifdef __SWITCH__
    s_arena = nx_map_low_buffer(LOW_ARENA_SIZE);
    if (!s_arena) return false;
    s_stacks = nx_map_low_buffer((size_t) STACK_SIZE * STACK_COUNT);
    const uint32_t guest_base = PORT_SWITCH_FIXED_ADDR(GUEST_BASE);
#else
    s_arena = map_low(0x40000000u, LOW_ARENA_SIZE);
    if (!s_arena) return false;
    s_stacks = map_low(0x50000000u, (size_t) STACK_SIZE * STACK_COUNT);
    const uint32_t guest_base = GUEST_BASE;
#endif
    if (!s_stacks) return false;
    s_header = load_image(guest_image_start, guest_image_end - guest_image_start, guest_base, false);
    return s_header != NULL;
}

// ------------------------------------------------------------------------------------------------ interface
static void start_thread(void *arg) {
    const GuestHeader *header = arg;
    ((void (*)(void)) (uintptr_t) header->start)();
}

void guest_start_game(void) { host_start_guest_thread(start_thread, (void *) s_header); }

#ifdef __SWITCH__
extern const uint8_t guest_player2_image_start[], guest_player2_image_end[];
extern const uint8_t guest_player3_image_start[], guest_player3_image_end[];
extern const uint8_t guest_player4_image_start[], guest_player4_image_end[];
static const GuestHeader *s_local_guests[SWITCH_MAX_LOCAL_PLAYERS];

void guest_set_mod_kind(enum SwitchModKind kind) {
    *(uint32_t *) (uintptr_t) s_header->switch_mod_kind = kind;
}

static uint8_t *player2_vram_view(void) {
    player2_vram_sync();
    return player2_vram_banks;
}

static uint8_t *player3_vram_view(void) {
    player3_vram_sync();
    return player3_vram_banks;
}

static uint8_t *player4_vram_view(void) {
    player4_vram_sync();
    return player4_vram_banks;
}

static bool local_discard_save(const void *data, uint32_t size) {
    (void) data;
    (void) size;
    return true;
}

static int32_t local_inet_unavailable(int32_t tcp) {
    (void) tcp;
    return -1;
}

static uint32_t local_dns_unavailable(const char *name) {
    (void) name;
    return 0;
}

bool guest_local_load(unsigned player) {
    static const struct {
        const uint8_t *start, *end;
        uint32_t base;
        bool (*mem_init)(void);
        void (*mem_reset)(void);
        uint8_t *(*vram_view)(void);
        void (*vram_remap)(int);
        bool (*net_open)(void);
        void (*net_close)(void);
        void (*net_mac)(uint8_t *);
        void (*net_send)(const HostNetAddr *, const void *, uint32_t);
        int32_t (*net_recv)(void *, uint32_t, HostNetAddr *);
    } images[] = {
        {guest_player2_image_start, guest_player2_image_end, 0x18000000u,
         player2_mem_init, player2_mem_reset, player2_vram_view, player2_vram_remap, player2_net_open,
         player2_net_close, player2_net_mac, player2_net_send, player2_net_recv},
        {guest_player3_image_start, guest_player3_image_end, 0x1c000000u,
         player3_mem_init, player3_mem_reset, player3_vram_view, player3_vram_remap, player3_net_open,
         player3_net_close, player3_net_mac, player3_net_send, player3_net_recv},
        {guest_player4_image_start, guest_player4_image_end, 0x14000000u,
         player4_mem_init, player4_mem_reset, player4_vram_view, player4_vram_remap, player4_net_open,
         player4_net_close, player4_net_mac, player4_net_send, player4_net_recv},
    };
    unsigned image = player - 1;
    bool mapped = s_local_guests[player] != NULL;
    const GuestHeader *header = load_image(images[image].start, images[image].end - images[image].start,
                                           PORT_SWITCH_FIXED_ADDR(images[image].base), mapped);
    if (!header) return false;
    if (mapped) images[image].mem_reset();
    else if (!images[image].mem_init()) return false;
    images[image].net_close();
    s_local_guests[player] = header;
    uint64_t *imports = (uint64_t *) (uintptr_t) header->imports;
#define IMPORT_INDEX(name) IMPORT_##name,
    enum { HOST_IMPORTS(IMPORT_INDEX) };
#undef IMPORT_INDEX
#define SET_IMPORT(name, fn) imports[IMPORT_##name] = (uint64_t) (uintptr_t) fn
    SET_IMPORT(hapi_vram_banks, images[image].vram_view);
    SET_IMPORT(hapi_vram_remap, images[image].vram_remap);
    SET_IMPORT(hapi_save_write, local_discard_save);
    SET_IMPORT(hapi_fw_write, local_discard_save);
    SET_IMPORT(hapi_net_open, images[image].net_open);
    SET_IMPORT(hapi_net_close, images[image].net_close);
    SET_IMPORT(hapi_net_mac, images[image].net_mac);
    SET_IMPORT(hapi_net_send, images[image].net_send);
    SET_IMPORT(hapi_net_recv, images[image].net_recv);
    SET_IMPORT(hapi_inet_open, local_inet_unavailable);
    SET_IMPORT(hapi_inet_resolve, local_dns_unavailable);
#undef SET_IMPORT
    const uint16_t name[PORT_PLAYER_NAME] = {'P', 'l', 'a', 'y', 'e', 'r', ' ', '1' + player};
    memcpy((void *) (uintptr_t) header->player_name, name, sizeof(name));
    *(uint32_t *) (uintptr_t) header->switch_mod_kind = *(uint32_t *) (uintptr_t) s_header->switch_mod_kind;
    return true;
}

void guest_local_start(unsigned player) {
    const GuestHeader *header = s_local_guests[player];
    unsigned count = atomic_load_explicit((atomic_uint *) (uintptr_t) s_header->switch_local_players, memory_order_acquire);
    *(int32_t *) (uintptr_t) header->aspect = *(int32_t *) (uintptr_t) s_header->aspect;
    *(int32_t *) (uintptr_t) header->language = *(int32_t *) (uintptr_t) s_header->language;
    atomic_store_explicit((atomic_uint *) (uintptr_t) header->switch_local_players, count, memory_order_release);
    t_guest_player = player;
    host_start_guest_thread(start_thread, (void *) header);
    t_guest_player = 0;
}
static void stop_guest(unsigned player, const GuestHeader *header) {
    atomic_store_explicit((atomic_bool *) (uintptr_t) header->quit, true, memory_order_release);
    for (;;) {
        int slot = -1;
        bool pending = false;
        pthread_mutex_lock(&s_arena_lock);
        for (int i = 0; i < STACK_COUNT; i++) {
            if (s_stack_owner[i] != player + 1) continue;
            pending = true;
            uint64_t bit = 1ull << i;
            if (s_stack_reaping & bit) continue;
            s_stack_reaping |= bit;
            slot = i;
            break;
        }
        if (!pending) s_guest_arena_used[player] = 0;
        pthread_mutex_unlock(&s_arena_lock);
        if (!pending) return;
        if (slot >= 0) join_stack_thread(slot);
        else hapi_sleep_ns(1000000);
    }
}
void guest_stop_game(void) { stop_guest(0, s_header); }
void guest_local_stop(unsigned player) { stop_guest(player, s_local_guests[player]); }
void guest_local_input(unsigned player, const PortInput *in) {
    t_guest_player = player;
    guest_call(s_local_guests[player]->input_set, (uintptr_t) in, 0, 0);
    t_guest_player = 0;
}
void guest_local_pause(unsigned player, bool paused) {
    atomic_store_explicit((atomic_bool *) (uintptr_t) s_local_guests[player]->paused, paused, memory_order_relaxed);
}
void guest_local_share_unlocks(unsigned player) {
    uint32_t flags = guest_call(s_header->switch_get_backup_flags, 0, 0, 0);
    atomic_store_explicit((atomic_uint *) (uintptr_t) s_local_guests[player]->switch_backup_flags,
                          flags, memory_order_release);
}
const FrameSnapshot *guest_local_frame(unsigned player) {
    return (const FrameSnapshot *) (uintptr_t) (uint32_t) guest_call(s_local_guests[player]->frame_acquire, 0, 0, 0);
}

int guest_group_state(unsigned player) {
    const GuestHeader *header = player ? s_local_guests[player] : s_header;
    return atomic_load_explicit((atomic_int *) (uintptr_t) header->switch_group_state, memory_order_acquire);
}
void guest_set_group_state(unsigned player, int state) {
    const GuestHeader *header = player ? s_local_guests[player] : s_header;
    atomic_store_explicit((atomic_int *) (uintptr_t) header->switch_group_state, state, memory_order_release);
}
void guest_set_local_players(unsigned count) {
    atomic_store_explicit((atomic_uint *) (uintptr_t) s_header->switch_local_players, count, memory_order_release);
}
#endif

const FrameSnapshot *guest_frame_acquire(void) {
    return (const FrameSnapshot *) (uintptr_t) (uint32_t) guest_call(s_header->frame_acquire, 0, 0, 0);
}
static void render_guest_sound(const GuestHeader *header, int16_t *out, int frames, int rate) {
    // The guest writes into a buffer it can address.
    static __thread int16_t *buf;
    static __thread int cap;
    if (frames > cap) {
        int next_cap = frames < 4096 ? 4096 : frames;
        int16_t *next_buf = host_low_alloc((size_t) next_cap * 4);
        if (!next_buf) {
            memset(out, 0, (size_t) frames * 4);
            return;
        }
        cap = next_cap;
        buf = next_buf;
    }
    guest_call(header->snd_render, (uintptr_t) buf, (uint64_t) frames, (uint64_t) rate);
    memcpy(out, buf, (size_t) frames * 4);
}

void guest_snd_render(int16_t *out, int frames, int rate) { render_guest_sound(s_header, out, frames, rate); }

#ifdef __SWITCH__
void guest_snd_render_player(unsigned player, int16_t *out, int frames, int rate, unsigned mix) {
    const GuestHeader *header = player ? s_local_guests[player] : s_header;
    atomic_store_explicit((atomic_uint *) (uintptr_t) header->switch_audio_mix, mix, memory_order_relaxed);
    render_guest_sound(header, out, frames, rate);
}
#endif
void guest_input_set(const PortInput *in) { guest_call(s_header->input_set, (uintptr_t) in, 0, 0); }
void guest_save_flush(void) { guest_call(s_header->save_flush, 0, 0, 0); }
void guest_set_paused(bool paused) {
#ifdef __SWITCH__
    atomic_store_explicit((atomic_bool *) (uintptr_t) s_header->paused, paused, memory_order_relaxed);
#else
    *(volatile bool *) (uintptr_t) s_header->paused = paused;
#endif
}
void guest_set_vblank_rate(uint32_t mhz) { *(volatile uint32_t *) (uintptr_t) s_header->vblank_rate = mhz; }
void guest_set_aspect(int32_t fx12) { *(volatile int32_t *) (uintptr_t) s_header->aspect = fx12; }
void guest_set_language(int language) { *(volatile int32_t *) (uintptr_t) s_header->language = language; }
void guest_set_player_name(const uint16_t *name) {
    memcpy((void *) (uintptr_t) s_header->player_name, name, PORT_PLAYER_NAME * sizeof(uint16_t));
}

uint64_t guest_frame_count(void) { return *(volatile uint64_t *) (uintptr_t) s_header->frame_count; }
void guest_set_lockstep(void *ready, void *done) {
    *(uint32_t *) (uintptr_t) s_header->lockstep_ready = (uint32_t) (uintptr_t) ready;
    *(uint32_t *) (uintptr_t) s_header->lockstep_done = (uint32_t) (uintptr_t) done;
}

// ------------------------------------------------------------------------------------------------ logging
#include <stdarg.h>
#include <stdio.h>

void port_log(const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    hapi_log(line);
}

void port_fatal(const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    port_log("FATAL: %s", line);
    abort();
}
