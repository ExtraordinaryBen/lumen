#ifndef LGS_ISVR_H
#define LGS_ISVR_H

#include <stddef.h>
#include <stdint.h>

#include "lgs_plat.h"

/* Net Disc's server: the ISO files in the shared folders (and folders in them, three deep), served over NetISO's ISVR
 * protocol, so a console's virtual disc drive (cOz's NetISO.xex, NetDisc360, or Lumen's own, to come) plays them as
 * discs. Lumen's research notes have the protocol (docs/research.md, "Streaming games over the network"):
 *
 *   request, 20 bytes, big-endian: "ISVR", u16 command, u16 ISO index, u64 offset, u32 length
 *   0 ping          -> "ISVRokOK"
 *   1 ISO size      -> u32 sectors of the mounted ISO (0 when none), u32 2048
 *   2 type 1 file   -> u32 0
 *   3 read          -> length bytes of the mounted ISO from offset (zeros past its end, or with none mounted)
 *   4 ISO name      -> the name of ISO index, zero-padded to length ("" past the last)
 *   5 mount         -> length more bytes follow: a name, "\Mount" and backslashes ignored; u32 1 when mounted, 0
 *                      when not; "[Disable Current ISO]" unmounts, answering 0
 *
 * Each connection mounts its own ISO, as netiso-srv's do. Replies are written whole, however the socket takes them,
 * and a read of up to 16 MB is answered in one go. */

typedef struct lgs_isvr lgs_isvr;

#define LGS_ISVR_PORT 4323
/* The most a connection can ask for in one read. */
#define LGS_ISVR_MAX_READ (16u * 1024u * 1024u)
#define LGS_ISVR_MAX_CONNS 8

/* The most folders it serves the ISOs of. */
#define LGS_ISVR_MAX_FOLDERS 16

/* Listens on ip:port (0 for every address) and lists the ISOs in folders, count of them; NULL when the port can't be
 * opened. */
lgs_isvr *lgs_isvr_open(const char (*folders)[LGS_PATH_CAP], size_t count, uint32_t ip, uint16_t port);
void lgs_isvr_close(lgs_isvr *server);
/* How many ISOs it serves. */
size_t lgs_isvr_count(const lgs_isvr *server);

/* Its sockets into ents (at most cap of them), for lgs_poll: how many it put there. */
size_t lgs_isvr_poll_fill(lgs_isvr *server, lgs_pollent *ents, size_t cap);
/* After lgs_poll, the same entries back: what was ready is handled. */
void lgs_isvr_poll_done(lgs_isvr *server, const lgs_pollent *ents, size_t count);

#endif
