// VCDIFF's default instruction table, following the Android port's Vcdiff.java.
#include "vcdiff.h"

#include <lzma.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define WINDOW_LIMIT (64u << 20)

typedef struct {
    const uint8_t *next, *end;
} Bytes;

typedef struct {
    unsigned type, size, mode;
} Instruction;

enum { RUN, ADD, COPY };

static void code_table(Instruction table[256][2]) {
    unsigned code = 0;
    table[code++][0] = (Instruction) {RUN, 0, 0};
    for (unsigned size = 0; size <= 17; size++) table[code++][0] = (Instruction) {ADD, size, 0};
    for (unsigned mode = 0; mode < 9; mode++) {
        table[code++][0] = (Instruction) {COPY, 0, mode};
        for (unsigned size = 4; size <= 18; size++) table[code++][0] = (Instruction) {COPY, size, mode};
    }
    for (unsigned mode = 0; mode < 9; mode++) {
        for (unsigned add = 1; add <= 4; add++) {
            for (unsigned copy = 4; copy <= (mode < 6 ? 6u : 4u); copy++) {
                table[code][0] = (Instruction) {ADD, add, 0};
                table[code++][1] = (Instruction) {COPY, copy, mode};
            }
        }
    }
    for (unsigned mode = 0; mode < 9; mode++) {
        table[code][0] = (Instruction) {COPY, 4, mode};
        table[code++][1] = (Instruction) {ADD, 1, 0};
    }
}

static int next_byte(Bytes *bytes) {
    return bytes->next == bytes->end ? EOF : *bytes->next++;
}

static bool varint(FILE *file, Bytes *bytes, uint32_t *value) {
    uint32_t result = 0;
    for (unsigned i = 0; i < 5; i++) {
        int byte = file ? fgetc(file) : next_byte(bytes);
        if (byte == EOF || result > UINT32_MAX >> 7) return false;
        result = (result << 7) | (byte & 127);
        if (!(byte & 128)) {
            *value = result;
            return true;
        }
    }
    return false;
}

static bool decode_instructions(const Instruction table[256][2], Bytes sections[3], const uint8_t *source,
                                uint32_t source_size, uint8_t *target, uint32_t target_size) {
    Bytes *data = &sections[0], *instructions = &sections[1], *addresses = &sections[2];
    uint32_t near[4] = {0}, same[3 * 256] = {0}, next_near = 0, written = 0;
    int code;
    while ((code = next_byte(instructions)) != EOF) {
        for (unsigned half = 0; half < (code < 163 ? 1u : 2u); half++) {
            Instruction instruction = table[code][half];
            uint32_t size = instruction.size;
            if (!size && !varint(NULL, instructions, &size)) return false;
            if (!size || size > target_size - written) return false;
            switch (instruction.type) {
            case ADD:
                if (size > data->end - data->next) return false;
                memcpy(target + written, data->next, size);
                data->next += size;
                break;
            case RUN: {
                int byte = next_byte(data);
                if (byte == EOF) return false;
                memset(target + written, byte, size);
                break;
            }
            case COPY: {
                unsigned mode = instruction.mode;
                uint32_t here = source_size + written;
                uint32_t address;
                if (mode >= 6) {
                    int byte = next_byte(addresses);
                    if (byte == EOF) return false;
                    address = same[(mode - 6) * 256 + byte];
                } else {
                    if (!varint(NULL, addresses, &address)) return false;
                    if (mode == 1) {
                        if (address > here) return false;
                        address = here - address;
                    } else if (mode >= 2) {
                        if (address > UINT32_MAX - near[mode - 2]) return false;
                        address += near[mode - 2];
                    }
                }
                if (address >= here) return false;
                near[next_near] = address;
                next_near = (next_near + 1) % 4;
                same[address % (sizeof(same) / sizeof(*same))] = address;
                uint32_t copied = 0;
                if (address < source_size) {
                    copied = source_size - address;
                    if (copied > size) copied = size;
                    memcpy(target + written, source + address, copied);
                }
                // COPY may refer to bytes produced by this same instruction.
                for (; copied < size; copied++) target[written + copied] = target[address + copied - source_size];
                break;
            }
            }
            written += size;
        }
    }
    return written == target_size && data->next == data->end && addresses->next == addresses->end;
}

static bool decompress(Bytes *input, lzma_stream *stream, uint8_t **buffer, uint64_t *remaining) {
    uint32_t size;
    if (!varint(NULL, input, &size) || !size || size > *remaining) return false;
    *remaining -= size;
    *buffer = malloc(size + 1);
    if (!*buffer) return false;
    if (!stream->internal && lzma_stream_decoder(stream, 128u << 20, 0) != LZMA_OK) return false;
    // xdelta3 flushes the same XZ stream after each window, separately for data, instructions and addresses.
    stream->next_in = input->next;
    stream->avail_in = input->end - input->next;
    stream->next_out = *buffer;
    stream->avail_out = size + 1;
    while (stream->avail_out != 1 || stream->avail_in) {
        size_t in = stream->avail_in, out = stream->avail_out;
        lzma_ret result = lzma_code(stream, LZMA_RUN);
        if (!stream->avail_out) return false;
        if (result == LZMA_STREAM_END) {
            if (stream->avail_out != 1 || stream->avail_in) return false;
            lzma_end(stream);
            *stream = (lzma_stream) LZMA_STREAM_INIT;
            break;
        }
        if (result != LZMA_OK || (in == stream->avail_in && out == stream->avail_out)) return false;
    }
    *input = (Bytes) {*buffer, *buffer + size};
    return true;
}

static const char *apply_window(Bytes window, unsigned flags, const uint8_t *source, uint32_t source_size,
                                FILE *target, uint32_t limit, uint32_t *written, unsigned secondary,
                                lzma_stream streams[3], const Instruction table[256][2]) {
    uint32_t size, lengths[3], checksum = 0;
    if (!varint(NULL, &window, &size) || !size || size > WINDOW_LIMIT || size > limit) return "Invalid patch window size.";
    int compressed = next_byte(&window);
    if (compressed < 0 || compressed > 7) return "Invalid patch section flags.";
    if (compressed && secondary != 2) return "Patch compression must be LZMA or none.";
    for (unsigned i = 0; i < 3; i++) {
        if (!varint(NULL, &window, &lengths[i])) return "Invalid patch section length.";
    }
    if (flags & 4) {
        if (window.end - window.next < 4) return "Missing patch checksum.";
        for (unsigned i = 0; i < 4; i++) checksum = (checksum << 8) | *window.next++;
    }
    Bytes sections[3];
    for (unsigned i = 0; i < 3; i++) {
        if (lengths[i] > window.end - window.next) return "Truncated patch section.";
        sections[i] = (Bytes) {window.next, window.next + lengths[i]};
        window.next += lengths[i];
    }
    if (window.next != window.end) return "Invalid patch window length.";
    uint8_t *buffers[3] = {0};
    uint64_t remaining = WINDOW_LIMIT;
    uint8_t *output = malloc(size);
    const char *error = output ? NULL : "Out of memory while applying patch.";
    for (unsigned i = 0; i < 3 && !error; i++) {
        if ((compressed & (1u << i)) && !decompress(&sections[i], &streams[i], &buffers[i], &remaining))
            error = "Could not decode LZMA patch section.";
    }
    if (!error && !decode_instructions(table, sections, source, source_size, output, size))
        error = "Invalid patch instructions.";
    if (!error && (flags & 4) && adler32(1, output, size) != checksum)
        error = "Patch checksum failed. Check your European ROM revision.";
    if (!error && fwrite(output, 1, size, target) != size) error = "Could not write patched ROM.";
    for (unsigned i = 0; i < 3; i++) free(buffers[i]);
    free(output);
    if (!error) *written += size;
    return error;
}

const char *vcdiff_apply(FILE *source, FILE *patch, FILE *target) {
    uint8_t header[5];
    if (fread(header, 1, sizeof(header), patch) != sizeof(header) || memcmp(header, "\xd6\xc3\xc4\0", 4))
        return "Invalid xdelta header.";
    if (header[4] & ~5u) return "Unsupported xdelta header or code table.";
    int secondary = header[4] & 1 ? fgetc(patch) : 0;
    if (secondary != 0 && secondary != 2) return "Patch compression must be LZMA or none.";
    uint32_t app_size;
    if ((header[4] & 4) && (!varint(patch, NULL, &app_size) || fseek(patch, app_size, SEEK_CUR)))
        return "Invalid xdelta application header.";
    if (fseek(source, 0, SEEK_END)) return "Could not read the original ROM.";
    long source_size = ftell(source);
    if (source_size < 0 || source_size > SWITCH_MOD_ROM_LIMIT) return "Invalid original ROM size.";

    Instruction table[256][2];
    code_table(table);
    lzma_stream streams[3] = {LZMA_STREAM_INIT, LZMA_STREAM_INIT, LZMA_STREAM_INIT};
    uint32_t written = 0;
    const char *error = NULL;
    int flags;
    while (!error && (flags = fgetc(patch)) != EOF) {
        uint32_t segment_size = 0, offset = 0, size;
        if (flags > 6 || (flags & 3) == 3 ||
            ((flags & 3) && (!varint(patch, NULL, &segment_size) || !varint(patch, NULL, &offset))) ||
            !varint(patch, NULL, &size) || !size || size > WINDOW_LIMIT) {
            error = "Invalid xdelta window header.";
            break;
        }
        FILE *from = flags & 1 ? source : target;
        uint32_t available = flags & 1 ? (uint32_t) source_size : written;
        if (offset > available || segment_size > available - offset || segment_size > WINDOW_LIMIT) {
            error = "Patch source is outside the ROM. Check your European ROM revision.";
            break;
        }
        uint8_t *window = malloc(size);
        uint8_t *segment = segment_size ? malloc(segment_size) : NULL;
        if (!window || (segment_size && !segment)) error = "Out of memory while applying patch.";
        else if (fread(window, 1, size, patch) != size) error = "Truncated xdelta patch.";
        else if (segment_size && (fseek(from, offset, SEEK_SET) || fread(segment, 1, segment_size, from) != segment_size ||
                                   (from == target && fseek(target, written, SEEK_SET))))
            error = "Could not read the patch source.";
        else error = apply_window((Bytes) {window, window + size}, flags, segment, segment_size, target,
                                  SWITCH_MOD_ROM_LIMIT - written, &written, secondary, streams, table);
        free(segment);
        free(window);
    }
    for (unsigned i = 0; i < 3; i++) lzma_end(&streams[i]);
    return error ? error : !written || ferror(patch) ? "Incomplete xdelta patch." : NULL;
}
