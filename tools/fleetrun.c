// fleetrun saves-folder [runs] [seconds] [trade|cut[N]|wait]: the fleet headless and flat out, as ./fr serve plays it, from the
// saves in a folder (copies: never the mini's own) for a while. Prints the fleet's log, each run's goal now and then, and
// the feed as it comes. trade: stops once a trade's done or failed; cut: stops the fleet 5 (or N) seconds into a linked trade
// (which puts both games back as they were); wait: stops it as soon as a run waits at a Cable Club for the other (which
// calls the trade off).
#include "fleet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 2) return fprintf(stderr, "fleetrun saves-folder [runs] [seconds] [trade]\n"), 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *roms[2] = {"1636 - Pokemon Fire Red (U)(Squirrels).gba", "Pokemon - Leaf Green Version (U) (V1.1).gba"};
    int runs = argc > 2 ? atoi(argv[2]) : 6, seconds = argc > 3 ? atoi(argv[3]) : 60;
    bool untilTrade = argc > 4 && !strcmp(argv[4], "trade"), cut = argc > 4 && !strncmp(argv[4], "cut", 3);
    int cutAfter = cut && argv[4][3] ? atoi(argv[4] + 3) : 5;
    bool waitStop = argc > 4 && !strcmp(argv[4], "wait");
    int linkedAt = 0;
    char lessons[600];
    snprintf(lessons, sizeof lessons, "%s/lessons.txt", argv[1]);
    Fleet *f = fleetOpen(runs, roms, NULL, lessons, argv[1]);
    if (!f) return fprintf(stderr, "the fleet didn't open\n"), 1;
    fleetSpeed(f, 0);
    static RunView view;
    double seen = 0;
    bool traded = false;
    for (int s = 1; s <= seconds && !traded; s++) {
        sleep(1);
        FleetEvent feed[FLEET_FEED];
        int n = fleetFeed(f, feed, FLEET_FEED);
        for (int i = n - 1; i >= 0; i--) /* (newest first) */
            if (feed[i].at > seen || (feed[i].at == seen && i == 0 && 0)) {
                printf("  feed: run %d: %s\n", feed[i].run + 1, feed[i].text);
                traded |= feed[i].kind == EVENT_TRADE && untilTrade;
            }
        if (n) seen = feed[0].at > seen ? feed[0].at : seen;
        for (int r = 0; r < fleetCount(f) && cut && !linkedAt; r++) {
            fleetView(f, r, &view);
            if (!strncmp(view.bot.goal, "Trading ", 8)) linkedAt = s, printf("%4ds run %d linked: %s\n", s, r + 1, view.bot.goal);
        }
        traded |= linkedAt && s - linkedAt >= cutAfter;
        for (int r = 0; r < fleetCount(f) && waitStop && !traded; r++) {
            fleetView(f, r, &view);
            if (strstr(view.bot.goal, "waiting at the Cable Club")) traded = true, printf("%4ds run %d: %s; stopping\n", s, r + 1, view.bot.goal);
        }
        if (s % 10 && !traded) continue;
        for (int r = 0; r < fleetCount(f); r++) {
            fleetView(f, r, &view);
            printf("%4ds run %d %s %s (%d,%d) frame %ld: %s\n", s, r + 1, view.state.player, view.haveMap ? view.map.name : "", view.state.x, view.state.y,
                   view.frames, view.bot.goal);
        }
    }
    fleetStop(f);
    return 0;
}
