#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Only map memory owned by the current homebrew process.
void *nx_map_low(uint32_t address, size_t size, const void *contents,
                 size_t content_size, bool executable);
void *nx_map_low_buffer(size_t size);
bool nx_low_map_failed(void);
bool nx_unmap_low_all(void);
