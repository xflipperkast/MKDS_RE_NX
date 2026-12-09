#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Only map memory owned by the current homebrew process.
void *nx_map_low(uint32_t address, size_t size, const void *contents,
                 size_t content_size, bool executable);
bool nx_unmap_low_all(void);
