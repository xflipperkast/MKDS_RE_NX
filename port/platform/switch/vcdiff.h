#pragma once

#include <stdio.h>

// Keep the effective ROM within the Switch guest's 192 MiB shared arena, with room for runtime allocations.
#define SWITCH_MOD_ROM_LIMIT (160u << 20)

const char *vcdiff_apply(FILE *source, FILE *patch, FILE *target);
