#include "low_memory.h"
#include "port.h"

#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

typedef struct LowMapping {
    struct LowMapping *next;
    uintptr_t address;
    void *backing;
    size_t size;
} LowMapping;

static LowMapping *s_mappings;
static bool s_map_failed;

bool nx_low_map_failed(void) {
    return s_map_failed;
}

static uint32_t find_low_buffer_address(size_t size) {
    // Start after Horizon's null guard and stop before the first fixed game mapping (VRAM backing).
    uint64_t address = UINT64_C(0x08000000);
    const uint64_t limit = PORT_SWITCH_FIXED_START;
    u64 heap_start, heap_size, alias_start, alias_size;
    if (R_FAILED(svcGetInfo(&heap_start, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0)) ||
        R_FAILED(svcGetInfo(&heap_size, InfoType_HeapRegionSize, CUR_PROCESS_HANDLE, 0)) ||
        R_FAILED(svcGetInfo(&alias_start, InfoType_AliasRegionAddress, CUR_PROCESS_HANDLE, 0)) ||
        R_FAILED(svcGetInfo(&alias_size, InfoType_AliasRegionSize, CUR_PROCESS_HANDLE, 0))) return 0;

    while (address < limit && size <= limit - address) {
        // Horizon excludes the entire heap and alias regions, including unmapped pages.
        if (heap_size && address < heap_start + heap_size && heap_start < address + size) {
            address = heap_start + heap_size;
            continue;
        }
        if (alias_size && address < alias_start + alias_size && alias_start < address + size) {
            address = alias_start + alias_size;
            continue;
        }

        MemoryInfo region;
        u32 page_info;
        if (R_FAILED(svcQueryMemory(&region, &page_info, address))) break;
        uint64_t end = region.addr + region.size;
        if (end <= address) break;
        if (region.type == MemType_Unmapped && size <= end - address) return (uint32_t)address;
        address = end;
    }
    return 0;
}

void *nx_map_low_buffer(size_t size) {
    virtmemLock();
    uint32_t address = find_low_buffer_address(size);
    void *buffer = address ? nx_map_low(address, size, NULL, 0, false) : NULL;
    virtmemUnlock();
    if (!address) port_log("MKDS cannot find a free address for a %zu-byte guest buffer", size);
    return buffer;
}

void *nx_map_low(uint32_t address, size_t size, const void *contents,
                 size_t content_size, bool executable) {
    const size_t page_size = 0x1000;
    if (!size || ((address | size) & (page_size - 1)) ||
        (uint64_t)address + size > (UINT64_C(1) << 32) ||
        content_size > size || (content_size && !contents)) {
        port_log("Invalid game memory range at %#x (%zu bytes)", address, size);
        return NULL;
    }

    const Handle process = envGetOwnProcessHandle();
    if (!process || !envIsSyscallHinted(0x77) ||
        !envIsSyscallHinted(0x73) || !envIsSyscallHinted(0x78)) {
        port_log("MKDS needs a homebrew loader with process memory mapping support");
        return NULL;
    }

    LowMapping *mapping = malloc(sizeof(*mapping));
    if (!mapping) return NULL;
    void *backing = memalign(page_size, size);
    if (!backing) {
        free(mapping);
        port_log("Could not allocate %zu MiB for game memory at %#x", (size + (1 << 20) - 1) >> 20, address);
        return NULL;
    }
    memset(backing, 0, size);
    if (content_size) memcpy(backing, contents, content_size);
    if (executable) armDCacheFlush(backing, size);

    const uintptr_t source = (uintptr_t)backing;
    Result rc = svcMapProcessCodeMemory(process, address, source, size);
    if (R_FAILED(rc)) {
        s_map_failed = true;
        port_log("MKDS cannot map memory at %#x (%#x)", address, rc);
        free(backing);
        free(mapping);
        return NULL;
    }

    rc = svcSetProcessMemoryPermission(process, address, size, executable ? Perm_Rx : Perm_Rw);
    if (R_FAILED(rc)) {
        port_log("MKDS cannot set permissions at %#x (%#x)", address, rc);
        if (R_SUCCEEDED(svcUnmapProcessCodeMemory(process, address, source, size))) {
            free(backing);
            free(mapping);
        } else {
            *mapping = (LowMapping) {s_mappings, address, backing, size};
            s_mappings = mapping;
        }
        return NULL;
    }

    void *mapped = (void *)(uintptr_t)address;
    if (executable) armICacheInvalidate(mapped, size);
    *mapping = (LowMapping) {s_mappings, address, backing, size};
    s_mappings = mapping;
    return mapped;
}

bool nx_unmap_low_all(void) {
    Handle process = envGetOwnProcessHandle();
    while (s_mappings) {
        LowMapping *mapping = s_mappings;
        Result rc = svcUnmapProcessCodeMemory(process, mapping->address, (uintptr_t) mapping->backing, mapping->size);
        if (R_FAILED(rc)) {
            port_log("MKDS cannot unmap game memory at %#lx (%#x)", (unsigned long) mapping->address, rc);
            return false;
        }
        s_mappings = mapping->next;
        free(mapping->backing);
        free(mapping);
    }
    return true;
}
