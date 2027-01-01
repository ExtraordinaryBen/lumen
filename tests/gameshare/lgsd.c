#define _POSIX_C_SOURCE 200809L

/* lgsd: a Game Share node on a PC, from the command line, for Lumen's tests and as another
 * console to share with. The node itself (src/gameshare/lgs_node.c) is the one Lumen runs. */

#include "lgs_isvr.h"
#include "lgs_node.h"
#include "lgs_port.h"
#include "lgs_wire.h"
#include "lm_stfs.h"
#include "lm_xbe.h"

#include <arpa/inet.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

void lgs_plat_log(const char *line)
{
    printf("%s\n", line);
}

void lgs_plat_notify(const char *text)
{
    printf("notify: %s\n", text);
}

static int parse_peer(const char *value, uint32_t *ip, uint16_t *port)
{
    const char *colon = strchr(value, ':');
    char host[64];
    size_t n;

    if (colon == NULL) {
        n = strlen(value);
        *port = 0u;
    } else {
        n = (size_t)(colon - value);
        *port = (uint16_t)atoi(colon + 1);
    }
    if (n == 0u || n >= sizeof(host)) {
        return -1;
    }
    memcpy(host, value, n);
    host[n] = '\0';
    *ip = ntohl(inet_addr(host));
    return *ip == INADDR_NONE ? -1 : 0;
}

/* A content package named by its header, and left out when it isn't a game, as Lumen does (src/core/lm_stfs.c); an
 * original Xbox game by its default.xbe's certificate (src/core/lm_xbe.c), and another folder game by its folder. */
static int game_title(void *ctx, const char *path, char *title, size_t cap, uint32_t *title_id)
{
    lm_stfs_info info;
    char error[128];
    size_t length = strlen(path);
    int game;

    (void)ctx;
    if (length >= 11u && strcasecmp(path + length - 11u, "default.xex") == 0) {
        return 1;
    }
    if (length >= 11u && strcasecmp(path + length - 11u, "default.xbe") == 0) {
        lm_xbe_info xbe;
        if (lm_xbe_read(path, &xbe, error, sizeof(error)) == 0) {
            snprintf(title, cap, "%s", xbe.name);
            *title_id = xbe.title_id;
            lm_xbe_info_free(&xbe);
        }
        return 1;
    }
    game = lm_stfs_read(path, &info, error, sizeof(error)) == 0 && lm_stfs_is_game(info.content_type);
    if (game) {
        snprintf(title, cap, "%s", info.name);
        *title_id = info.title_id;
    }
    lm_stfs_info_free(&info);
    return game;
}

static void usage(void)
{
    printf("usage: lgsd [--name N] [--share DIR] [--content DIR] [--folder DIR]...\n"
           "            [--covers DIR] [--rescan SECONDS] [--system pc|xbox360|xbox]\n"
           "            [--peer IP[:UDPPORT]]...\n"
           "            [--udp-port P] [--tcp-port P] [--broadcast IP]\n"
           "            [--request GAMEID]... [--scan] [--throttle-ms MS]\n"
           "            [--http-port P] [--netdisc-port P]\n"
           "The share and each --folder are shared as Lumen's game folders are: a\n"
           "folder in one holding a default.xex or default.xbe is a game, and so is each\n"
           "<title ID>/<type> folder of content packages (Games on Demand, arcade,\n"
           "original Xbox), there or in a folder in it. --scan prints the ids and\n"
           "exits. Folder games download into the share, content packages into\n"
           "--content (the share unless given) as <title ID>/<type>; each is\n"
           "seeded once verified. --covers shares the covers in DIR, as\n"
           "<title ID>.jpg or .png, and fills it from the other consoles'.\n"
           "The folders are scanned again every --rescan seconds (60; 0 never);\n"
           "a game a rescan finds is shared once the next finds it unchanged.\n"
           "--system is what the node says it runs on (pc): as xbox, it's offered only\n"
           "original Xbox games, as an original Xbox is.\n"
           "The control API listens on 127.0.0.1:--http-port (default 49702,\n"
           "0 disables); see Lumen's docs/gameshare/API.md.\n"
           "--throttle-ms delays every served chunk (testing only).\n"
           "Net Disc serves the shared folders' ISOs to consoles' virtual disc drives over\n"
           "NetISO's protocol on tcp --netdisc-port (default 4323, 0 disables).\n");
}

int main(int argc, char **argv)
{
    lgs_node_config cfg;
    lgs_node *node;
    /* Downloads to start, in turn: each after the first queued behind it. */
    uint8_t want[LGS_NODE_MAX_QUEUE + 1][LGS_GAME_ID_LEN];
    int request = 0;
    int scan_only = 0;
    int i;

    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    lgs_node_config_defaults(&cfg);
    cfg.title_fn = game_title;
    /* A server's folders are added to while it runs: scanned again every minute unless --rescan says otherwise. */
    cfg.rescan_ms = 60000u;
    cfg.isvr_port = LGS_ISVR_PORT;
    snprintf(cfg.name, sizeof(cfg.name), "lgs-%ld", (long)getpid());

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) {
            snprintf(cfg.name, sizeof(cfg.name), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--share") == 0 && i + 1 < argc) {
            snprintf(cfg.share, sizeof(cfg.share), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--rescan") == 0 && i + 1 < argc) {
            cfg.rescan_ms = (unsigned)atoi(argv[++i]) * 1000u;
        } else if (strcmp(argv[i], "--covers") == 0 && i + 1 < argc) {
            snprintf(cfg.covers, sizeof(cfg.covers), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--content") == 0 && i + 1 < argc) {
            snprintf(cfg.content, sizeof(cfg.content), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--folder") == 0 && i + 1 < argc) {
            if (cfg.folder_count == LGS_NODE_MAX_FOLDERS) {
                fprintf(stderr, "too many --folder options\n");
                return 2;
            }
            snprintf(cfg.folders[cfg.folder_count++], sizeof(cfg.folders[0]), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--udp-port") == 0 && i + 1 < argc) {
            cfg.udp_port = (uint16_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "--tcp-port") == 0 && i + 1 < argc) {
            cfg.tcp_port = (uint16_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "--http-port") == 0 && i + 1 < argc) {
            cfg.http_port = (uint16_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "--system") == 0 && i + 1 < argc) {
            const char *system = argv[++i];
            if (strcmp(system, "pc") != 0 && strcmp(system, "xbox360") != 0 && strcmp(system, "xbox") != 0) {
                fprintf(stderr, "--system is pc, xbox360 or xbox\n");
                return 2;
            }
            cfg.system = strcmp(system, "pc") == 0 ? LGS_SYSTEM_PC :
                         strcmp(system, "xbox") == 0 ? LGS_SYSTEM_XBOX : LGS_SYSTEM_XBOX360;
        } else if (strcmp(argv[i], "--netdisc-port") == 0 && i + 1 < argc) {
            cfg.isvr_port = (uint16_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "--broadcast") == 0 && i + 1 < argc) {
            cfg.broadcast = ntohl(inet_addr(argv[++i]));
        } else if (strcmp(argv[i], "--throttle-ms") == 0 && i + 1 < argc) {
            cfg.throttle_ms = (unsigned)atoi(argv[++i]);
        } else if (strcmp(argv[i], "--scan") == 0) {
            scan_only = 1;
        } else if (strcmp(argv[i], "--peer") == 0 && i + 1 < argc) {
            uint32_t ip = 0u;
            uint16_t port = 0u;

            if (parse_peer(argv[++i], &ip, &port) != 0) {
                fprintf(stderr, "bad peer address\n");
                return 1;
            }
            if (cfg.seed_count < LGS_NODE_MAX_SEEDS) {
                lgs_seed *seed = &cfg.seeds[cfg.seed_count++];
                memset(seed, 0, sizeof(*seed));
                seed->ipv4 = ip;
                seed->port = port;
            }
        } else if (strcmp(argv[i], "--request") == 0 && i + 1 < argc) {
            if (request == LGS_NODE_MAX_QUEUE + 1) {
                fprintf(stderr, "too many --request options\n");
                return 2;
            }
            if (lgs_id_from_hex(want[request], argv[++i]) != 0) {
                fprintf(stderr, "bad game id\n");
                return 1;
            }
            request++;
        } else if (strcmp(argv[i], "--help") == 0) {
            usage();
            return 0;
        } else {
            fprintf(stderr, "unknown option: %s\n", argv[i]);
            return 1;
        }
    }
    /* unicast announcements to a --peer without a port go to our own UDP port */
    for (i = 0; i < (int)cfg.seed_count; i++) {
        if (cfg.seeds[i].port == 0u) {
            cfg.seeds[i].port = cfg.udp_port;
        }
    }

    if (scan_only) {
        const lgs_game *g;
        size_t k;

        node = lgs_node_create_offline(&cfg);
        if (node == NULL) {
            return 1;
        }
        for (k = 0; (g = lgs_node_local_game(node, k)) != NULL; k++) {
            char hex[LGS_GAME_ID_LEN * 2u + 1u];
            lgs_id_hex(hex, g->id);
            printf("%s %llu %s\n", hex, (unsigned long long)g->size, g->title);
        }
        lgs_node_destroy(node);
        return 0;
    }

    node = lgs_node_create(&cfg);
    if (node == NULL) {
        return 1;
    }
    for (i = 0; i < request; i++) {
        lgs_node_start_download(node, want[i]);
    }
    while (!g_stop) {
        lgs_node_step(node, 100);
    }
    lgs_node_destroy(node);
    return 0;
}
