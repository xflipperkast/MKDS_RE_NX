#include "mods.h"
#include "vcdiff.h"
#include "ctgp.h"

#include <dirent.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h>

bool switch_mod_name_valid(const char *name) {
    size_t size = strlen(name);
    if (size <= 7 || size >= SWITCH_MOD_NAME_SIZE || strcasecmp(name + size - 7, ".xdelta")) return false;
    for (const unsigned char *p = (const unsigned char *) name; *p; p++) {
        if (*p < 32 || *p == 127 || strchr("/\\:", *p)) return false;
    }
    return true;
}

static int compare_names(const void *a, const void *b) { return strcasecmp(a, b); }

void switch_mod_scan(SwitchMods *mods, const char *directory) {
    free(mods->files);
    mods->files = NULL;
    mods->count = 0;
    char path[SWITCH_MOD_PATH_SIZE];
    snprintf(path, sizeof(path), "%s/Mods", directory);
    if (mkdir(path, 0777) != 0 && errno != EEXIST) {
        snprintf(mods->status, sizeof(mods->status), "Could not create the Mods folder.");
        return;
    }
    DIR *folder = opendir(path);
    if (!folder) {
        snprintf(mods->status, sizeof(mods->status), "Could not open the Mods folder.");
        return;
    }
    size_t capacity = 0;
    struct dirent *entry;
    while ((entry = readdir(folder))) {
        if (!switch_mod_name_valid(entry->d_name)) continue;
        struct stat st;
        snprintf(path, sizeof(path), "%s/Mods/%s", directory, entry->d_name);
        if (stat(path, &st) || !S_ISREG(st.st_mode)) continue;
        if ((size_t) mods->count == capacity) {
            capacity = capacity ? capacity * 2 : 16;
            void *files = realloc(mods->files, capacity * sizeof(*mods->files));
            if (!files) {
                snprintf(mods->status, sizeof(mods->status), "Could not list all patches.");
                break;
            }
            mods->files = files;
        }
        strcpy(mods->files[mods->count++], entry->d_name);
    }
    closedir(folder);
    if (mods->count > 1) qsort(mods->files, mods->count, sizeof(*mods->files), compare_names);
}

typedef struct {
    FILE *file;
    uint8_t header[0x60], *fnt, *fat;
    uint32_t size, fnt_size, fat_count, fat_offset, dir_count;
} NitroFs;

typedef struct {
    const uint8_t *next, *end;
    uint32_t file_id;
} Directory;

typedef struct {
    const uint8_t *name;
    uint32_t size, id;
    bool directory;
} Entry;

typedef struct {
    NitroFs base, patch;
    FILE *out;
    uint32_t end;
    bool base_sounds, ctgp_nitro_110;
    bool seen[4096];
    uint8_t a[16384], b[16384];
} Merge;

static uint32_t le(const uint8_t *p, unsigned count) {
    uint32_t result = 0;
    while (count) result = (result << 8) | p[--count];
    return result;
}

static bool range(uint32_t offset, uint32_t size, uint32_t limit) {
    return offset <= limit && size <= limit - offset;
}

static bool read_at(FILE *file, uint32_t offset, void *data, size_t size) {
    return fseek(file, offset, SEEK_SET) == 0 && fread(data, 1, size, file) == size;
}

static bool read_fs(NitroFs *fs, FILE *file) {
    if (fseek(file, 0, SEEK_END)) return false;
    long size = ftell(file);
    if (size < 0x4000 || size > SWITCH_MOD_ROM_LIMIT) return false;
    fs->file = file;
    fs->size = (uint32_t) size;
    if (!read_at(file, 0, fs->header, sizeof(fs->header)) || memcmp(fs->header + 0x0c, "AMCP", 4)) return false;
    uint32_t fnt_offset = le(fs->header + 0x40, 4), fat_size = le(fs->header + 0x4c, 4);
    fs->fnt_size = le(fs->header + 0x44, 4);
    fs->fat_offset = le(fs->header + 0x48, 4);
    fs->fat_count = fat_size / 8;
    if (fs->fnt_size < 8 || fs->fnt_size > (16u << 20) || fat_size % 8 || fs->fat_count > 65536 ||
        !range(fnt_offset, fs->fnt_size, fs->size) || !range(fs->fat_offset, fat_size, fs->size)) return false;
    fs->fnt = malloc(fs->fnt_size);
    fs->fat = malloc(fat_size);
    if (!fs->fnt || !fs->fat || !read_at(file, fnt_offset, fs->fnt, fs->fnt_size) ||
        !read_at(file, fs->fat_offset, fs->fat, fat_size)) return false;
    fs->dir_count = le(fs->fnt + 6, 2);
    return fs->dir_count && fs->dir_count <= 4096 && fs->dir_count * 8 <= fs->fnt_size;
}

static bool open_dir(const NitroFs *fs, uint32_t id, Directory *dir) {
    if (id >= fs->dir_count) return false;
    const uint8_t *p = fs->fnt + id * 8;
    uint32_t offset = le(p, 4);
    if (offset < fs->dir_count * 8 || offset >= fs->fnt_size) return false;
    *dir = (Directory) {fs->fnt + offset, fs->fnt + fs->fnt_size, le(p + 4, 2)};
    return true;
}

static bool next_entry(const NitroFs *fs, Directory *dir, Entry *entry) {
    if (dir->next == dir->end) return false;
    unsigned tag = *dir->next++;
    entry->size = tag & 127;
    if (!tag) return true;
    entry->directory = tag & 128;
    if (!entry->size || entry->size + (entry->directory ? 2 : 0) > dir->end - dir->next) return false;
    entry->name = dir->next;
    dir->next += entry->size;
    if (entry->directory) {
        unsigned id = le(dir->next, 2);
        dir->next += 2;
        if (id < 0xf000) return false;
        entry->id = id - 0xf000;
        return entry->id < fs->dir_count;
    }
    entry->id = dir->file_id++;
    return entry->id < fs->fat_count;
}

static bool file_extent(const NitroFs *fs, uint32_t id, uint32_t *offset, uint32_t *size) {
    const uint8_t *p = fs->fat + id * 8;
    *offset = le(p, 4);
    uint32_t end = le(p + 4, 4);
    if (end < *offset || end > fs->size) return false;
    *size = end - *offset;
    return true;
}

static bool named(const Entry *entry, const char *name) {
    return entry->size == strlen(name) && !memcmp(entry->name, name, entry->size);
}

static bool is_ctgp_nitro_110(const NitroFs *fs) {
    // The EU 1.1.0 release's buildinfo.txt identifies it even when the patch is renamed.
    static const char stamp[] = "commit ee789393d8113c57069f4c70a7676e1f6bf1694c\n";
    Directory root;
    if (!open_dir(fs, 0, &root)) return false;
    Entry entry;
    while (next_entry(fs, &root, &entry) && entry.size) {
        if (entry.directory || !named(&entry, "buildinfo.txt")) continue;
        uint32_t start, size;
        char actual[sizeof(stamp) - 1];
        return file_extent(fs, entry.id, &start, &size) && size >= sizeof(actual) &&
               read_at(fs->file, start, actual, sizeof(actual)) && !memcmp(actual, stamp, sizeof(actual));
    }
    return false;
}

static bool same_contents(Merge *m, uint32_t base, uint32_t patch, uint32_t size) {
    if (!range(base, size, m->base.size) || !range(patch, size, m->patch.size) ||
        fseek(m->base.file, base, SEEK_SET) || fseek(m->patch.file, patch, SEEK_SET)) return false;
    while (size) {
        size_t n = size < sizeof(m->a) ? size : sizeof(m->a);
        if (fread(m->a, 1, n, m->base.file) != n || fread(m->b, 1, n, m->patch.file) != n ||
            memcmp(m->a, m->b, n)) return false;
        size -= n;
    }
    return true;
}

static bool copy_contents(Merge *m, FILE *from, uint32_t offset, uint32_t size, uint32_t dest) {
    if (fseek(from, offset, SEEK_SET) || fseek(m->out, dest, SEEK_SET)) return false;
    while (size) {
        size_t n = size < sizeof(m->a) ? size : sizeof(m->a);
        if (fread(m->a, 1, n, from) != n || fwrite(m->a, 1, n, m->out) != n) return false;
        size -= n;
    }
    return true;
}

static bool replace_file(Merge *m, const Entry *base, const Entry *patch) {
    if (m->base_sounds && base->size >= 5 && !memcmp(base->name + base->size - 5, ".sdat", 5)) return true;
    uint32_t a, b, a_size, b_size;
    if (!file_extent(&m->base, base->id, &a, &a_size) || !file_extent(&m->patch, patch->id, &b, &b_size)) return false;
    if (a_size == b_size && same_contents(m, a, b, a_size)) return true;
    uint32_t begin = b_size ? (m->end + 0x1ff) & ~0x1ffu : m->end;
    if (!range(begin, b_size, SWITCH_MOD_ROM_LIMIT)) return false;
    // FAT on the Switch cannot seek past EOF, so write alignment bytes explicitly.
    static const uint8_t zeroes[0x200];
    if (begin != m->end && (fseek(m->out, m->end, SEEK_SET) ||
                            fwrite(zeroes, 1, begin - m->end, m->out) != begin - m->end)) return false;
    if (!copy_contents(m, m->patch.file, b, b_size, begin)) return false;
    m->end = begin + b_size;
    uint8_t fat[8];
    for (unsigned i = 0; i < 4; i++) {
        fat[i] = begin >> (8 * i);
        fat[4 + i] = m->end >> (8 * i);
    }
    return fseek(m->out, m->base.fat_offset + base->id * 8, SEEK_SET) == 0 &&
           fwrite(fat, 1, sizeof(fat), m->out) == sizeof(fat);
}

// Keep the base directory table and file IDs that the native game references.
static bool merge_dir(Merge *m, uint32_t base_id, uint32_t patch_id, unsigned depth) {
    Directory base, start;
    if (depth >= 32 || !open_dir(&m->base, base_id, &base) || !open_dir(&m->patch, patch_id, &start) ||
        m->seen[base_id]) return false;
    m->seen[base_id] = true;
    Entry a, b;
    while (next_entry(&m->base, &base, &a)) {
        if (!a.size) return true;
        Directory patch = start;
        do {
            if (!next_entry(&m->patch, &patch, &b)) return false;
            if (!b.size) break;
            if (a.directory != b.directory || a.size != b.size || memcmp(a.name, b.name, a.size)) continue;
            if (a.directory) {
                if (!merge_dir(m, a.id, b.id, depth + 1)) return false;
            } else if (!replace_file(m, &a, &b)) return false;
            break;
        } while (true);
    }
    return false;
}

static bool merge_assets(FILE *base, FILE *patched, FILE *out, bool *ctgp_nitro_110) {
    Merge *m = calloc(1, sizeof(*m));
    if (!m) return false;
    m->out = out;
    bool ok = read_fs(&m->base, base) && read_fs(&m->patch, patched);
    if (ok) {
        const uint8_t *a = m->base.header, *b = m->patch.header;
        m->base_sounds = le(a + 0x2c, 4) != le(b + 0x2c, 4) || le(a + 0x54, 4) != le(b + 0x54, 4) ||
                         !same_contents(m, le(a + 0x20, 4), le(b + 0x20, 4), le(a + 0x2c, 4));
        m->ctgp_nitro_110 = is_ctgp_nitro_110(&m->patch);
        m->end = m->base.size;
        ok = copy_contents(m, base, 0, m->end, 0) && merge_dir(m, 0, 0, 0);
        if (ok && m->ctgp_nitro_110) {
            CtgpRomTrailer trailer = {CTGP_ROM_MARKER, m->end, m->patch.size};
            ok = range(m->end, m->patch.size + sizeof(trailer), SWITCH_MOD_ROM_LIMIT) &&
                 copy_contents(m, patched, 0, m->patch.size, m->end) &&
                 fwrite(&trailer, 1, sizeof(trailer), out) == sizeof(trailer);
        }
        *ctgp_nitro_110 = ok && m->ctgp_nitro_110;
    }
    free(m->base.fnt);
    free(m->base.fat);
    free(m->patch.fnt);
    free(m->patch.fat);
    free(m);
    return ok;
}

// Bump the version if the merged ROM layout or CTGP detection changes.
enum { CACHE_VERSION = 1 };
typedef struct {
    uint32_t version, base_crc, patch_crc, rom_crc, rom_size, ctgp, checksum;
} ModCache;

// FAT timestamps can be missing or unchanged after replacing a file.
static bool file_crc(FILE *file, uint32_t *result) {
    const size_t chunk = 256 * 1024;
    uint8_t *buffer = malloc(chunk);
    if (!buffer) return false;
    uint32_t crc = 0;
    size_t count;
    while ((count = fread(buffer, 1, chunk, file)) != 0)
        crc = crc32(crc, buffer, count);
    free(buffer);
    *result = crc;
    bool ok = !ferror(file);
    rewind(file);
    return ok;
}

static uint32_t cache_checksum(const ModCache *cache) {
    return crc32(0, (const Bytef *) cache, offsetof(ModCache, checksum));
}

static bool load_cache(const char *metadata, const char *rom, const ModCache *key, SwitchModLoadRom load, bool *ctgp) {
    FILE *file = fopen(metadata, "rb");
    if (!file) return false;
    ModCache saved;
    bool ok = fread(&saved, sizeof(saved), 1, file) == 1 && fgetc(file) == EOF;
    fclose(file);
    struct stat st;
    if (!ok || saved.version != CACHE_VERSION || saved.checksum != cache_checksum(&saved) ||
        saved.base_crc != key->base_crc || saved.patch_crc != key->patch_crc ||
        saved.rom_size < 0x4000 || saved.rom_size > SWITCH_MOD_ROM_LIMIT ||
        stat(rom, &st) || st.st_size != saved.rom_size) return false;
    // Check the bytes already loaded for the game, avoiding a second SD read.
    uint32_t size;
    const uint8_t *data = load(rom, &size);
    if (!data || size != saved.rom_size || crc32(0, data, size) != saved.rom_crc) return false;
    *ctgp = saved.ctgp != 0;
    return true;
}

// Publish the small record last. An interrupted write is always a cache miss.
static void save_cache(const char *metadata, const uint8_t *data, ModCache *cache, bool ctgp) {
    cache->rom_crc = crc32(0, data, cache->rom_size);
    cache->ctgp = ctgp;
    cache->checksum = cache_checksum(cache);
    FILE *file = fopen(metadata, "wb");
    if (!file) return;
    bool ok = fwrite(cache, sizeof(*cache), 1, file) == 1;
    if (fclose(file) || !ok) remove(metadata);
}

const char *switch_mod_prepare(const char *directory, const char *name, SwitchModLoadRom load,
                               bool *ctgp_nitro_110, bool *cache_hit) {
    *ctgp_nitro_110 = false;
    *cache_hit = false;
    if (!switch_mod_name_valid(name)) return "Invalid patch filename.";
    char path[SWITCH_MOD_PATH_SIZE];
    snprintf(path, sizeof(path), "%s/mkds.nds", directory);
    FILE *base = fopen(path, "rb");
    if (!base) return "Could not read the original ROM.";
    snprintf(path, sizeof(path), "%s/Mods/%s", directory, name);
    FILE *patch = fopen(path, "rb");
    if (!patch) {
        fclose(base);
        return "The selected patch is missing.";
    }
    char merged[SWITCH_MOD_PATH_SIZE], metadata[SWITCH_MOD_PATH_SIZE];
    snprintf(merged, sizeof(merged), "%s/Mods/.game.nds.cache", directory);
    snprintf(metadata, sizeof(metadata), "%s/Mods/.game.meta", directory);
    ModCache key = {.version = CACHE_VERSION};
    bool cacheable = file_crc(base, &key.base_crc) && file_crc(patch, &key.patch_crc);
    if (cacheable && load_cache(metadata, merged, &key, load, ctgp_nitro_110)) {
        *cache_hit = true;
        fclose(patch);
        fclose(base);
        return NULL;
    }
    // Reclaim the previous slot before creating the two patch work files.
    remove(metadata);
    remove(merged);
    snprintf(path, sizeof(path), "%s/Mods/.patch.nds.tmp", directory);
    FILE *patched = fopen(path, "w+b");
    const char *error = patched ? vcdiff_apply(base, patch, patched) : "Could not create a temporary ROM.";
    if (!error) {
        FILE *out = fopen(merged, "wb");
        if (!out) error = "Could not create a temporary ROM.";
        else {
            if (fflush(patched) || !merge_assets(base, patched, out, ctgp_nitro_110))
                error = "Could not merge patch assets into the ROM.";
            if (fclose(out) && !error) error = "Could not write the temporary ROM.";
            if (error) remove(merged);
        }
    }
    if (patched) {
        fclose(patched);
        remove(path);
    }
    fclose(patch);
    fclose(base);
    if (error) return error;
    const uint8_t *data = load(merged, &key.rom_size);
    if (!data) return "Could not load the patched game.";
    if (cacheable) save_cache(metadata, data, &key, *ctgp_nitro_110);
    return NULL;
}
