#define _POSIX_C_SOURCE 200809L

/* agsd: a Game Share node on a PC, from the command line, for Lumen's tests and as another
 * console to share with. The node itself (src/gameshare/ags_node.c) is the one Lumen runs. */

#include "ags_isvr.h"
#include "ags_node.h"
#include "ags_port.h"
#include "ags_wire.h"

#include <arpa/inet.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

void ags_plat_log(const char *line)
{
    printf("%s\n", line);
}

void ags_plat_notify(const char *text)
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

static void usage(void)
{
    printf("usage: agsd [--name N] [--share DIR] [--peer IP[:UDPPORT]]...\n"
           "            [--udp-port P] [--tcp-port P] [--broadcast IP]\n"
           "            [--request GAMEID] [--scan] [--throttle-ms MS]\n"
           "            [--http-port P] [--netdisc-port P]\n"
           "Each subdirectory of the share is one game. --scan prints the ids and\n"
           "exits. Downloads land in the share and are seeded once verified.\n"
           "The control API listens on 127.0.0.1:--http-port (default 49702,\n"
           "0 disables); see Lumen's docs/gameshare/API.md.\n"
           "--throttle-ms delays every served chunk (testing only).\n"
           "Net Disc serves the share's ISOs to consoles' virtual disc drives over\n"
           "NetISO's protocol on tcp --netdisc-port (default 4323, 0 disables).\n");
}

int main(int argc, char **argv)
{
    ags_node_config cfg;
    ags_node *node;
    uint8_t want[AGS_GAME_ID_LEN];
    int request = 0;
    int scan_only = 0;
    int i;

    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    ags_node_config_defaults(&cfg);
    cfg.isvr_port = AGS_ISVR_PORT;
    snprintf(cfg.name, sizeof(cfg.name), "ags-%ld", (long)getpid());

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) {
            snprintf(cfg.name, sizeof(cfg.name), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--share") == 0 && i + 1 < argc) {
            snprintf(cfg.share, sizeof(cfg.share), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--udp-port") == 0 && i + 1 < argc) {
            cfg.udp_port = (uint16_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "--tcp-port") == 0 && i + 1 < argc) {
            cfg.tcp_port = (uint16_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "--http-port") == 0 && i + 1 < argc) {
            cfg.http_port = (uint16_t)atoi(argv[++i]);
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
            if (cfg.seed_count < AGS_NODE_MAX_SEEDS) {
                ags_seed *seed = &cfg.seeds[cfg.seed_count++];
                memset(seed, 0, sizeof(*seed));
                seed->ipv4 = ip;
                seed->port = port;
            }
        } else if (strcmp(argv[i], "--request") == 0 && i + 1 < argc) {
            if (ags_id_from_hex(want, argv[++i]) != 0) {
                fprintf(stderr, "bad game id\n");
                return 1;
            }
            request = 1;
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
        const ags_game *g;
        size_t k;

        node = ags_node_create_offline(&cfg);
        if (node == NULL) {
            return 1;
        }
        for (k = 0; (g = ags_node_local_game(node, k)) != NULL; k++) {
            char hex[AGS_GAME_ID_LEN * 2u + 1u];
            ags_id_hex(hex, g->id);
            printf("%s %llu %s\n", hex, (unsigned long long)g->size, g->title);
        }
        ags_node_destroy(node);
        return 0;
    }

    node = ags_node_create(&cfg);
    if (node == NULL) {
        return 1;
    }
    if (request) {
        ags_node_start_download(node, want);
    }
    while (!g_stop) {
        ags_node_step(node, 100);
    }
    ags_node_destroy(node);
    return 0;
}
