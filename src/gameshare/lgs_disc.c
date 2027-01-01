#include "lgs_disc.h"
#include "lgs_port.h"

#include <string.h>

#define SECTOR 2048u
#define BLOCK 4096u
/* A Data file: a table of its tables' hashes, then up to 203 times a table of 204 blocks' hashes and those blocks. */
#define BLOCKS_PER_TABLE 0xCCu
#define BLOCKS_PER_FILE 0xA1C4u
/* In the package's header. */
#define HEADER_LEN 0x3B0u
#define AT_CONTENT_TYPE 0x344u
#define AT_VOLUME 0x379u
#define AT_VOLUME_KIND 0x3A9u
/* The file system's own header, 20 bytes of magic, then the root directory's sector and size. */
#define MAGIC "MICROSOFT*XBOX*MEDIA"
#define MAGIC_LEN 20u
/* A directory's offsets are 16 bits of 4 bytes. */
#define DIRECTORY_MAX 0x40000u
#define ENTRY_LEN 14u
#define ATTRIBUTE_DIRECTORY 0x10u
#define NO_ENTRY 0xFFFFu

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

void lgs_disc_rest(lgs_disc *d)
{
    if (d->file != LGS_FH_NONE) {
        lgs_file_close(d->file);
        d->file = LGS_FH_NONE;
    }
}

/* len bytes of the image from at, over the hash tables and from one Data file to the next. */
static int image_read(lgs_disc *d, uint64_t at, uint8_t *buf, size_t len)
{
    if (at > d->length || len > d->length - at) {
        return -1;
    }
    while (len > 0u) {
        const uint64_t block = at / BLOCK;
        const uint32_t index = (uint32_t)(block / BLOCKS_PER_FILE);
        const uint32_t in_file = (uint32_t)(block % BLOCKS_PER_FILE);
        const uint32_t in_table = in_file % BLOCKS_PER_TABLE;
        const uint64_t place = (uint64_t)(in_file + in_file / BLOCKS_PER_TABLE + 2u) * BLOCK + at % BLOCK;
        /* As far as this table's blocks go. */
        const size_t run = (size_t)(BLOCKS_PER_TABLE - in_table) * BLOCK - (size_t)(at % BLOCK);
        const size_t n = len < run ? len : run;

        if (d->file == LGS_FH_NONE || d->file_index != index) {
            char name[16];
            char path[LGS_PATH_CAP];

            lgs_disc_rest(d);
            lgs_snprintf(name, sizeof(name), "Data%04u", (unsigned)index);
            if (lgs_path_join(path, sizeof(path), d->data, name) != 0) {
                return -1;
            }
            d->file = lgs_file_open(path, LGS_OPEN_READ);
            if (d->file == LGS_FH_NONE) {
                return -1;
            }
            d->file_index = index;
        }
        if (lgs_file_read_at(d->file, buf, n, place) != 0) {
            return -1;
        }
        at += n;
        buf += n;
        len -= n;
    }
    return 0;
}

int lgs_disc_read(lgs_disc *d, uint32_t sector, uint64_t offset, void *buf, size_t len)
{
    return image_read(d, (uint64_t)((int64_t)sector * (int64_t)SECTOR + d->bias) + offset, (uint8_t *)buf, len);
}

/* A file's or directory's place, when it's all within the image. */
static int inside(const lgs_disc *d, uint32_t sector, uint32_t size)
{
    const int64_t at = (int64_t)sector * (int64_t)SECTOR + d->bias;

    return at >= 0 && (uint64_t)at <= d->length && size <= d->length - (uint64_t)at;
}

/* The files in the directory at sector, into m; rel is its path, rel_len long, and has room for LGS_MAX_PATH. */
static int list_directory(lgs_disc *d, lgs_manifest *m, uint32_t sector, uint32_t size, char *rel, size_t rel_len)
{
    uint8_t *dir;
    uint16_t *todo;
    size_t todo_count = 0;
    /* Every entry is reached once, so a tree that leads back into itself ends here. */
    size_t left = size / ENTRY_LEN + 1u;
    const size_t todo_cap = left + 2u;
    int rc = 0;

    if (size == 0u) {
        return 0;
    }
    if (size > DIRECTORY_MAX || !inside(d, sector, size)) {
        return -1;
    }
    dir = (uint8_t *)lgs_malloc(size);
    todo = (uint16_t *)lgs_malloc(todo_cap * sizeof(*todo));
    if (dir == NULL || todo == NULL || lgs_disc_read(d, sector, 0u, dir, size) != 0) {
        lgs_free(dir);
        lgs_free(todo);
        return -1;
    }
    todo[todo_count++] = 0u;
    while (rc == 0 && todo_count > 0u) {
        const size_t at = (size_t)todo[--todo_count] * 4u;
        const uint8_t *e = dir + at;
        uint16_t before, after;
        uint32_t start, bytes;
        size_t name_len, len;

        if (left-- == 0u || at + ENTRY_LEN > size) {
            rc = -1;
            break;
        }
        before = lgs_get16(e);
        after = lgs_get16(e + 2);
        start = lgs_get32(e + 4);
        bytes = lgs_get32(e + 8);
        name_len = e[13];
        if (at == 0u && before == NO_ENTRY && after == NO_ENTRY && start == 0xFFFFFFFFu) {
            break; /* an empty directory, filled with 0xFF */
        }
        len = rel_len == 0u ? name_len : rel_len + 1u + name_len;
        if (name_len == 0u || at + ENTRY_LEN + name_len > size || len > LGS_MAX_PATH || !inside(d, start, bytes) ||
            todo_count + 2u > todo_cap) {
            rc = -1;
            break;
        }
        if (before != 0u && before != NO_ENTRY) {
            todo[todo_count++] = before;
        }
        if (after != 0u && after != NO_ENTRY) {
            todo[todo_count++] = after;
        }
        if (rel_len > 0u) {
            rel[rel_len] = '/';
        }
        memcpy(rel + len - name_len, e + ENTRY_LEN, name_len);
        rel[len] = '\0';
        if (e[12] & ATTRIBUTE_DIRECTORY) {
            rc = list_directory(d, m, start, bytes, rel, len);
        } else {
            rc = lgs_manifest_add(m, rel, len, bytes);
            if (rc == 0) {
                m->files[m->count - 1u].sector = start;
            }
        }
        rel[rel_len] = '\0';
    }
    lgs_free(dir);
    lgs_free(todo);
    return rc;
}

/* The root directory's place, when the file system's header is where it should be. */
static int root_of(lgs_disc *d, uint32_t *sector, uint32_t *size)
{
    uint8_t h[MAGIC_LEN + 8u];

    if (image_read(d, d->header, h, sizeof(h)) != 0 || memcmp(h, MAGIC, MAGIC_LEN) != 0) {
        return -1;
    }
    *sector = lgs_get32(h + MAGIC_LEN);
    *size = lgs_get32(h + MAGIC_LEN + 4u);
    return 0;
}

int lgs_disc_list(lgs_disc *d, lgs_manifest *m)
{
    char rel[LGS_MAX_PATH + 2u] = "";
    uint32_t sector, size;
    int rc = root_of(d, &sector, &size) != 0 ? -1 : list_directory(d, m, sector, size, rel, 0u);

    lgs_disc_rest(d);
    return rc;
}

/* Whether the root directory has a default.xbe, which says that the image is being read from the right place. */
static int has_xbe(lgs_disc *d)
{
    static const char NAME[] = "default.xbe";
    uint32_t sector, size;
    uint8_t *dir;
    size_t i, k;
    int found = 0;

    if (root_of(d, &sector, &size) != 0 || size < ENTRY_LEN || size > DIRECTORY_MAX || !inside(d, sector, size) ||
        (dir = (uint8_t *)lgs_malloc(size)) == NULL) {
        return 0;
    }
    if (lgs_disc_read(d, sector, 0u, dir, size) == 0) {
        for (i = 13u; !found && i + sizeof(NAME) <= size; i++) {
            if (dir[i] != sizeof(NAME) - 1u) {
                continue;
            }
            for (k = 0; k < sizeof(NAME) - 1u; k++) {
                const uint8_t c = dir[i + 1u + k];
                if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != (uint8_t)NAME[k]) {
                    break;
                }
            }
            found = k == sizeof(NAME) - 1u;
        }
    }
    lgs_free(dir);
    return found;
}

int lgs_disc_open(lgs_disc *d, const char *package, char *error, size_t cap)
{
    uint8_t h[HEADER_LEN];
    const uint8_t *volume = h + AT_VOLUME;
    lgs_fh f;
    uint32_t start;
    int rc;

    memset(d, 0, sizeof(*d));
    d->file = LGS_FH_NONE;
    f = lgs_file_open(package, LGS_OPEN_READ);
    rc = f == LGS_FH_NONE ? -1 : lgs_file_read_at(f, h, sizeof(h), 0u);
    if (f != LGS_FH_NONE) {
        lgs_file_close(f);
    }
    if (rc != 0 || (memcmp(h, "CON ", 4) != 0 && memcmp(h, "LIVE", 4) != 0 && memcmp(h, "PIRS", 4) != 0) ||
        be32(h + AT_CONTENT_TYPE) != 0x00005000u) {
        lgs_snprintf(error, cap, "not an original Xbox game's package");
        return -1;
    }
    if (be32(h + AT_VOLUME_KIND) != 1u || volume[0] != 0x24u) {
        lgs_snprintf(error, cap, "it doesn't hold a disc");
        return -1;
    }
    if ((size_t)lgs_snprintf(d->data, sizeof(d->data), "%s.data", package) >= sizeof(d->data)) {
        lgs_snprintf(error, cap, "its path is too long");
        return -1;
    }
    d->length = (uint64_t)((uint32_t)volume[0x19] << 16 | (uint32_t)volume[0x1A] << 8 | volume[0x1B]) * BLOCK;
    start = (uint32_t)volume[0x1C] | (uint32_t)volume[0x1D] << 8 | (uint32_t)volume[0x1E] << 16;
    /* The disc's image as it is, its header at sector 32; or an image made with the header first. */
    d->header = 32u * SECTOR;
    if (!has_xbe(d)) {
        d->header = 0u;
        d->bias = (int64_t)0x1000 - (int64_t)start * 0x1000;
        if (!has_xbe(d)) {
            lgs_disc_rest(d);
            lgs_snprintf(error, cap, "no default.xbe found on its disc");
            return -1;
        }
    }
    lgs_disc_rest(d);
    return 0;
}
