#ifndef LGS_DISC_H
#define LGS_DISC_H

#include "lgs_manifest.h"
#include "lgs_plat.h"

/* The files of an original Xbox game kept as a content package, read where they are. Such a package (type 00005000) is a
 * header and a folder beside it, "<package>.data", holding the game's disc as Data0000, Data0001...: an SVOD volume, the
 * disc's image in 4 KiB blocks with tables of their hashes between them. The image's file system is the Xbox's own (GDF,
 * which others call XISO): directories are trees of entries, and each file is in one piece.
 * (Free60's SVOD page; xenia:src/xenia/vfs/devices/stfs_container_device.cc and disc_image_device.cc.) */
typedef struct {
    /* The folder of the Data files. */
    char data[LGS_PATH_CAP];
    /* The image's length, and what to add to a sector's place, by its number, to find it in the image. */
    uint64_t length;
    int64_t bias;
    /* Where the file system's header is. */
    uint64_t header;
    /* The Data file last read, kept open until lgs_disc_rest. */
    lgs_fh file;
    uint32_t file_index;
} lgs_disc;

/* Opens package: 0 when it holds an original Xbox disc with a default.xbe; -1 when not, with why in error. */
int lgs_disc_open(lgs_disc *d, const char *package, char *error, size_t cap);
/* Adds every file on the disc to m, each with the sector it starts at (lgs_file.sector). m isn't finished. */
int lgs_disc_list(lgs_disc *d, lgs_manifest *m);
/* Exactly len bytes from offset of a file that starts at sector: 0, or -1. */
int lgs_disc_read(lgs_disc *d, uint32_t sector, uint64_t offset, void *buf, size_t len);
/* Closes the file kept open between reads, so that the package can be moved or deleted. */
void lgs_disc_rest(lgs_disc *d);

#endif
