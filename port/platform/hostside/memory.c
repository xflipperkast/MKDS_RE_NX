// The DS address space, reserved at the DS addresses in this 32-bit process.
//
// The game reads and writes main RAM, the shared area at 0x027ff000, the I/O registers, palettes, VRAM and OAM by
// absolute address, exactly as on the console. Every region is ordinary memory here; VRAM is the only one with a
// mapping that changes: banks A..I live in one shared-memory object and are mapped into the CPU's view
// (0x06000000..0x068a3fff) as the VRAMCNT registers say, the same way the console's memory controller does.
#include "port.h"

#include <string.h>
#ifdef __SWITCH__
#include "../switch/low_memory.h"
#include <pthread.h>
#else
#include <errno.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#endif

uint8_t *g_vram_banks;
const uint32_t g_vram_bank_offset[VRAM_BANK_COUNT] = {0x00000, 0x20000, 0x40000, 0x60000, 0x80000,
                                                      0x90000, 0x94000, 0x98000, 0xa0000};
const uint32_t g_vram_bank_size[VRAM_BANK_COUNT] = {0x20000, 0x20000, 0x20000, 0x20000, 0x10000,
                                                    0x4000,  0x4000,  0x8000,  0x4000};
// LCDC addresses of the banks (VRAMCNT MST 0).
static const uint32_t s_lcdc_addr[VRAM_BANK_COUNT] = {PORT_DS_ADDR(0x06800000), PORT_DS_ADDR(0x06820000), PORT_DS_ADDR(0x06840000), PORT_DS_ADDR(0x06860000), PORT_DS_ADDR(0x06880000),
                                                      PORT_DS_ADDR(0x06890000), PORT_DS_ADDR(0x06894000), PORT_DS_ADDR(0x06898000), PORT_DS_ADDR(0x068a0000)};
#ifdef __SWITCH__
static pthread_mutex_t s_vram_lock = PTHREAD_MUTEX_INITIALIZER;
#else
static int s_vram_fd = -1;
#endif

// The CPU-visible VRAM is managed in 16 KiB pages, the size of the smallest bank.
#define VPAGE 0x4000u
#define VPAGE_COUNT (DS_VRAM_SIZE / VPAGE)
static int8_t s_page_bank[VPAGE_COUNT];     // bank mapped at each page, -1 = none
static uint32_t s_page_offset[VPAGE_COUNT]; // offset of that page in the bank

static bool reserve(uint32_t addr, uint32_t size) {
#ifdef __SWITCH__
    return nx_map_low(addr, size, NULL, 0, false) != NULL;
#else
    void *p = mmap((void *) (uintptr_t) addr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,
                   -1, 0);
    if (p == MAP_FAILED || p != (void *) (uintptr_t) addr) {
        port_log("memory: cannot reserve %08x+%x (%s, got %p)", addr, size, strerror(errno), p);
        if (p != MAP_FAILED) {
            munmap(p, size);
        }
        return false;
    }
    return true;
#endif
}

#ifndef __SWITCH__
int port_shared_create(const char *name, size_t size) {
    int fd = (int) syscall(SYS_memfd_create, name, 0);
    if (fd >= 0 && ftruncate(fd, (off_t) size) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}
#endif

bool port_mem_init(void) {
#ifdef __SWITCH__
    return port_mem_init_fd(-1);
#else
    int fd = port_shared_create("ds-vram", VRAM_TOTAL_SIZE);
    if (fd < 0) {
        port_log("memory: cannot create the VRAM object");
        return false;
    }
    return port_mem_init_fd(fd);
#endif
}

static const struct { uint32_t base, size; } ds_regions[] = {
    {DS_ITCM_BASE, DS_ITCM_SIZE}, {DS_MAIN_BASE, DS_MAIN_SIZE}, {DS_IO_BASE, DS_IO_SIZE},
    {DS_IO2_BASE, 0x4000}, {DS_PLTT_BASE, 0x4000}, {DS_VRAM_BASE, DS_VRAM_SIZE},
    {DS_OAM_BASE, 0x4000}, {DS_GBA_BASE, 0x4000},
};

static void init_ds_registers(void) {
    memset(s_page_bank, -1, sizeof(s_page_bank));
    IO16(0x130) = 0x03ff; // KEYINPUT: nothing pressed
    for (int bank = 0; bank < VRAM_BANK_COUNT; bank++) port_vram_remap(bank);
}

#ifdef __SWITCH__
void port_mem_reset(void) {
    // The guest and its renderer have stopped using these mappings.
    for (unsigned i = 0; i < sizeof(ds_regions) / sizeof(*ds_regions); i++) {
        memset((void *) (uintptr_t) ds_regions[i].base, 0, ds_regions[i].size);
    }
    memset(g_vram_banks, 0, VRAM_TOTAL_SIZE);
    init_ds_registers();
}
#endif

bool port_mem_init_fd(int vram_fd) {
    for (unsigned i = 0; i < sizeof(ds_regions) / sizeof(*ds_regions); i++) {
        if (!reserve(ds_regions[i].base, ds_regions[i].size)) return false;
    }
    // A second view of the banks for the renderer and the capture, also below 4 GiB (the arm64 guest reads it).
#ifdef __SWITCH__
    (void) vram_fd;
#ifndef PORT_VRAM_BASE
#define PORT_VRAM_BASE 0x0c000000u
#endif
    g_vram_banks = nx_map_low(PORT_SWITCH_FIXED_ADDR(PORT_VRAM_BASE), VRAM_TOTAL_SIZE, NULL, 0, false);
    if (!g_vram_banks) return false;
#else
    s_vram_fd = vram_fd;
    g_vram_banks = mmap((void *) (uintptr_t) 0x0c000000, VRAM_TOTAL_SIZE, PROT_READ | PROT_WRITE,
                        MAP_SHARED | MAP_FIXED_NOREPLACE, s_vram_fd, 0);
    if (g_vram_banks == MAP_FAILED) {
        port_log("memory: cannot map the VRAM object");
        return false;
    }
#endif
    init_ds_registers();
    return true;
}

// Where the bank is visible to the CPU for a VRAMCNT value: base address, or 0 when it is not CPU-visible
// (texture image / palette slots, extended palettes, disabled).
static uint32_t cpu_address(int bank, uint8_t cnt) {
    if (!(cnt & 0x80)) {
        return 0;
    }
    uint32_t mst = cnt & 7, ofs = (cnt >> 3) & 3;
    switch (bank) {
    case VRAM_A:
    case VRAM_B:
    case VRAM_C:
    case VRAM_D:
        if (bank >= VRAM_C && mst == 4) {
            return bank == VRAM_C ? PORT_DS_ADDR(0x06200000) : PORT_DS_ADDR(0x06600000); // C: BG engine B, D: OBJ engine B
        }
        switch (mst & 3) { // A/B: MST is 2 bits
        case 0:
            return s_lcdc_addr[bank];
        case 1:
            return PORT_DS_ADDR(0x06000000) + ofs * 0x20000;
        case 2:
            // A/B: OBJ engine A; C/D: ARM7 work RAM, not visible here
            return bank <= VRAM_B ? PORT_DS_ADDR(0x06400000) + (ofs & 1) * 0x20000 : 0;
        default:
            return 0; // texture image slot
        }
    case VRAM_E:
        switch (mst) {
        case 0: return s_lcdc_addr[bank];
        case 1: return PORT_DS_ADDR(0x06000000);
        case 2: return PORT_DS_ADDR(0x06400000);
        default: return 0; // texture palette, BG / OBJ extended palette
        }
    case VRAM_F:
    case VRAM_G:
        switch (mst) {
        case 0: return s_lcdc_addr[bank];
        case 1: return PORT_DS_ADDR(0x06000000) + (ofs & 1) * 0x4000 + (ofs >> 1) * 0x10000;
        case 2: return PORT_DS_ADDR(0x06400000) + (ofs & 1) * 0x4000 + (ofs >> 1) * 0x10000;
        default: return 0;
        }
    case VRAM_H:
        switch (mst & 3) {
        case 0: return s_lcdc_addr[bank];
        case 1: return PORT_DS_ADDR(0x06200000);
        default: return 0; // BG extended palette of engine B
        }
    case VRAM_I:
        switch (mst & 3) {
        case 0: return s_lcdc_addr[bank];
        case 1: return PORT_DS_ADDR(0x06208000);
        case 2: return PORT_DS_ADDR(0x06600000);
        default: return 0; // OBJ extended palette of engine B
        }
    }
    return 0;
}

#ifdef __SWITCH__
static uint8_t *page_view(uint32_t page) {
    return (uint8_t *) (uintptr_t) (DS_VRAM_BASE + page * VPAGE);
}

static uint8_t *page_store(uint32_t page) {
    return g_vram_banks + g_vram_bank_offset[s_page_bank[page]] + s_page_offset[page];
}

// CPU accesses are direct. Copy a bank's visible pages back before a remap
// or frame snapshot. The renderer commits display captures through the reverse path.
void port_vram_capture_begin(void) { pthread_mutex_lock(&s_vram_lock); }

void port_vram_capture_end(int bank, uint32_t offset, uint32_t width, uint32_t height) {
    for (uint32_t y = 0; y < height; y++) {
        uint32_t row = (offset + y * 512) & 0x1ffff;
        for (uint32_t page = 0; page < VPAGE_COUNT; page++) {
            if (s_page_bank[page] == bank && s_page_offset[page] == (row & ~(VPAGE - 1))) {
                uint32_t col = row & (VPAGE - 1);
                memcpy(page_view(page) + col, page_store(page) + col, width * 2);
                break;
            }
        }
    }
    pthread_mutex_unlock(&s_vram_lock);
}

void port_vram_sync(void) {
    pthread_mutex_lock(&s_vram_lock);
    for (uint32_t page = 0; page < VPAGE_COUNT; page++) {
        if (s_page_bank[page] >= 0) memcpy(page_store(page), page_view(page), VPAGE);
    }
    pthread_mutex_unlock(&s_vram_lock);
}
#endif

static void map_page(uint32_t page, int bank, uint32_t offset) {
#ifdef __SWITCH__
    if (s_page_bank[page] >= 0) memcpy(page_store(page), page_view(page), VPAGE);
#endif
    s_page_bank[page] = (int8_t) bank;
    s_page_offset[page] = offset;
#ifdef __SWITCH__
    if (bank < 0) memset(page_view(page), 0, VPAGE);
    else memcpy(page_view(page), page_store(page), VPAGE);
#else
    void *addr = (void *) (uintptr_t) (DS_VRAM_BASE + page * VPAGE);
    void *p;
    if (bank < 0) {
        p = mmap(addr, VPAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    } else {
        p = mmap(addr, VPAGE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, s_vram_fd,
                 (off_t) (g_vram_bank_offset[bank] + offset));
    }
    if (p != addr) {
        port_fatal("memory: VRAM page %08x remap failed", (unsigned) (uintptr_t) addr);
    }
#endif
}

void port_vram_remap(int bank) {
    static const uint32_t cnt_offset[VRAM_BANK_COUNT] = {0x240, 0x241, 0x242, 0x243, 0x244, 0x245, 0x246, 0x248, 0x249};
#ifdef __SWITCH__
    pthread_mutex_lock(&s_vram_lock);
#endif
    // Drop the bank's previous pages.
    for (uint32_t page = 0; page < VPAGE_COUNT; page++) {
        if (s_page_bank[page] == bank) {
            map_page(page, -1, 0);
        }
    }
    uint32_t base = cpu_address(bank, IO8(cnt_offset[bank]));
    for (uint32_t off = 0; base && off < g_vram_bank_size[bank]; off += VPAGE) {
        uint32_t page = (base - DS_VRAM_BASE + off) / VPAGE;
        if (page >= VPAGE_COUNT) {
            break;
        }
        map_page(page, bank, off);
    }
#ifdef __SWITCH__
    pthread_mutex_unlock(&s_vram_lock);
#endif
}
