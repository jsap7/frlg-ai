// goals [socket [seconds]]: asks a fleet served on this Mac (./fr serve, its fleet.sock) for each run's per-frame summary (V, as a viewer gets it) and prints
// what every run says it is doing now: where, its money and balls, its goal and why, how long its hunts are put off, and what its stalls have set aside.
// With seconds, it stays and prints each change of a run's goal, reason, story step or map instead (to see what a run that waits does when the wait ends).
// ./mini.sh goals runs it on the mini. Found for the fleet that stood in Pokémon Centers for two days with no line in the log to say so.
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
#include <time.h>

static bool readAll(int fd, void *p, size_t n) {
    for (char *c = p; n;) {
        ssize_t r = read(fd, c, n);
        if (r <= 0) return false;
        c += r, n -= r;
    }
    return true;
}

int main(int argc, char **argv) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    snprintf(address.sun_path, sizeof address.sun_path, "%s", argc > 1 ? argv[1] : "fleet.sock");
    if (connect(fd, (struct sockaddr *)&address, sizeof address)) return perror("connect"), 1;
    static RunView view;
    int runs = 0, got = 0, watch = argc > 2 ? atoi(argv[2]) : 0;
    bool seen[FLEET_MAX] = {0};
    static char lastGoal[FLEET_MAX][96], lastWhy[FLEET_MAX][96], lastStory[FLEET_MAX][96];
    static int lastMap[FLEET_MAX];
    time_t end = time(NULL) + watch;
    for (int messages = 0; messages < 4000000 && (watch ? time(NULL) < end : !(runs && got >= runs)); messages++) {
        uint8_t header[5];
        if (!readAll(fd, header, 5)) return printf("connection closed\n"), 1;
        uint32_t length = header[1] | header[2] << 8 | header[3] << 16 | (uint32_t)header[4] << 24;
        uint8_t *data = malloc(length + 1);
        if (!readAll(fd, data, length)) return printf("connection closed\n"), 1;
        uLongf n;
        if (header[0] == 'H') runs = ((WireHello *)data)->runs;
        if (header[0] == 'V') {
            n = offsetof(RunView, map);
            if (watch && uncompress((Bytef *)&view, &n, data + 1, length - 1) == Z_OK && view.index >= 0 && view.index < FLEET_MAX) {
                int i = view.index, map = view.state.mapGroup << 8 | view.state.mapNum;
                if (strcmp(lastGoal[i], view.bot.goal) || strcmp(lastWhy[i], view.bot.why) || strcmp(lastStory[i], view.bot.story) || lastMap[i] != map) {
                    snprintf(lastGoal[i], 96, "%s", view.bot.goal), snprintf(lastWhy[i], 96, "%s", view.bot.why), snprintf(lastStory[i], 96, "%s", view.bot.story), lastMap[i] = map;
                    printf("[%ld] run %d map %d.%d (%d,%d) ₽%d balls %d | story: %s | goal: %s | why: %s | act %d | huntAfter %+.2fh\n", view.frames / 3600, i + 1, view.state.mapGroup,
                           view.state.mapNum, view.state.x, view.state.y, view.money, view.balls, view.bot.story, view.bot.goal, view.bot.why, (int)view.bot.activity,
                           (view.bot.huntAfter - view.frames) / 216000.0);
                    fflush(stdout);
                }
            } else if (!watch && uncompress((Bytef *)&view, &n, data + 1, length - 1) == Z_OK && view.index >= 0 && view.index < FLEET_MAX && !seen[view.index]) {
                seen[view.index] = true, got++;
                printf("run %d: map %d.%d (%d,%d) frames %ld  ₽%d  balls %d  heals %d  living %d  owned %d  team %d  top Lv %d\n    goal: %s\n    action: %s\n    stuckWhy: %s\n", view.index + 1,
                       view.state.mapGroup, view.state.mapNum, view.state.x, view.state.y, view.frames, view.money, view.balls, view.heals, view.living, view.ownedCount,
                       view.record.teamCount, view.record.topLevel, view.bot.goal, view.bot.action, view.bot.stuckWhy);
                printf("    huntAfter in %.1f game h, quietUntil in %.1f game h\n", (view.bot.huntAfter - view.frames) / 216000.0, (view.bot.quietUntil - view.frames) / 216000.0);
                for (int k = 0; k < 6; k++)
                    if (view.bot.stalled[k].key) printf("    stalled[%d] key %08x count %d until in %.1f game h\n", k, view.bot.stalled[k].key, view.bot.stalled[k].count,
                                                          (view.bot.stalled[k].until - view.frames) / 216000.0);
            }
        }
        free(data);
    }
    close(fd);
    return 0;
}
