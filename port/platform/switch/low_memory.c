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
