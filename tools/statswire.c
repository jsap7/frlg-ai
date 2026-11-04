// statswire [socket [run]]: asks a fleet served on this Mac (./fr serve, its fleet.sock) for its stats, the way a remote
// viewer does (wire.h): each run's current game (G), the archive (A), a game by id (B, the first in the archive), and
// waits for the records (K) and each run's per-frame summary (V). Prints what came back. With a run (1 up), first asks
// for a new game there (N), as the viewer's button does.
#include "fleet.h"
#include "wire.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <zlib.h>

static bool readAll(int fd, void *p, size_t n) {
    for (char *c = p; n;) {
        ssize_t r = read(fd, c, n);
        if (r <= 0) return false;
        c += r, n -= r;
    }
    return true;
}

static bool ask(int fd, char type, int32_t value) {
    uint8_t m[9] = {(uint8_t)type, 4, 0, 0, 0};
    memcpy(m + 5, &value, 4);
    return write(fd, m, 9) == 9;
}

int main(int argc, char **argv) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    snprintf(address.sun_path, sizeof address.sun_path, "%s", argc > 1 ? argv[1] : "fleet.sock");
    if (connect(fd, (struct sockaddr *)&address, sizeof address)) return perror("connect"), 1;
    static StatsGame game;
    static RunView view;
    int runs = 0, games = 0, views = 0, firstId = 0, asked = 0;
    bool archive = false, byId = false, records = false;
    for (int messages = 0; messages < 200000 && !(games == runs && runs && archive && byId && records && views >= runs); messages++) {
        uint8_t header[5];
        if (!readAll(fd, header, 5)) return printf("connection closed\n"), 1;
        uint32_t length = header[1] | header[2] << 8 | header[3] << 16 | (uint32_t)header[4] << 24;
        uint8_t *data = malloc(length + 1);
        if (!readAll(fd, data, length)) return printf("connection closed\n"), 1;
        uLongf n;
        switch (header[0]) {
        case 'H': {
            WireHello *h = (WireHello *)data;
            runs = h->runs;
            printf("hello: version %u (this build %d), %u runs, RunView %u bytes (here %zu, %zu before the map)\n", h->version, WIRE_VERSION, h->runs, h->viewSize,
                   sizeof(RunView), offsetof(RunView, map));
            if (argc > 2) ask(fd, 'N', atoi(argv[2]) - 1);
            for (int i = 0; i < runs; i++) ask(fd, 'G', i);
            ask(fd, 'A', 0);
            break;
        }
        case 'V':
            n = offsetof(RunView, map);
            if (uncompress((Bytef *)&view, &n, data + 1, length - 1) == Z_OK && views < runs && view.index == views) {
                printf("V run %d: game %d attempt %d, %u play s, %d badges, owned %d, steps %u, battles %u, wins %u, team %d, top Lv %d\n", view.index + 1, view.record.id,
                       view.record.attempt, view.record.play, view.record.badges, view.record.owned, view.record.steps, view.record.battles, view.record.wins,
                       view.record.teamCount, view.record.topLevel);
                views++;
            }
            break;
        case 'G':
            n = sizeof game;
            if (uncompress((Bytef *)&game, &n, data + 1, length - 1) == Z_OK && n == sizeof game) {
                printf("G run %d: %u bytes on the wire for %zu: game %d, %d milestones, %d Pokémon, %d maps, %d species seen\n", data[0] + 1, length, sizeof game, game.id,
                       game.milestoneCount, game.monCount, game.mapCount, game.seen);
                games++;
            }
            break;
        case 'A': {
            uint32_t count;
            memcpy(&count, data, 4);
            StatsSummary *list = malloc((count + 1) * sizeof *list);
            n = count * sizeof *list;
            if (!count || uncompress((Bytef *)list, &n, data + 4, length - 4) == Z_OK) {
                printf("A: %u games:", count);
                for (uint32_t i = 0; i < count; i++) printf(" %d (Run %02d #%d, %s, %u shinies, %u wild)", list[i].id, list[i].slot + 1, list[i].attempt, list[i].end ? "ended" : "playing", list[i].shinies, list[i].wildBattles);
                printf("\n");
                archive = true;
                if (count && !asked) firstId = list[0].id, ask(fd, 'B', firstId), ask(fd, 'B', 99999), asked = 1;
            }
            free(list);
            break;
        }
        case 'B': {
            int32_t id;
            memcpy(&id, data, 4);
            n = sizeof game;
            if (length == 4) printf("B %d: no such game\n", id);
            else if (uncompress((Bytef *)&game, &n, data + 4, length - 4) == Z_OK && n == sizeof game) printf("B %d: game %d, Run %02d attempt %d\n", id, game.id, game.slot + 1, game.attempt);
            byId |= id == firstId;
            break;
        }
        case 'K': {
            StatsFleet f;
            n = sizeof f;
            if (uncompress((Bytef *)&f, &n, data + 1, length - 1) == Z_OK) {
                printf("K: %d records (changes %d):\n", f.recordCount, f.changes);
                for (int i = 0; i < f.recordCount; i++)
                    if (f.records[i].game) printf("  record %d.%d: game %d (Run %02d) %lld, species %d; then game %d (Run %02d) %lld\n", f.records[i].what, f.records[i].n,
                                                  f.records[i].game, f.records[i].slot + 1, (long long)f.records[i].value, f.records[i].species, f.records[i].game2,
                                                  f.records[i].slot2 + 1, (long long)f.records[i].value2);
                int bests = 0;
                for (int k = 0; k < MILESTONE_KEYS; k++) bests += f.best[k].game != 0;
                printf("  bests for %d milestones\n", bests);
                records = true;
            }
            break;
        }
        }
        free(data);
    }
    close(fd);
    printf("done\n");
    return 0;
}
