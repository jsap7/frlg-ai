// wire.h: how ./fr serve (playing the runs on one Mac) and ./fr watch --remote (showing them on another) talk, over a
// Unix socket on the serving Mac that the viewer reaches through ssh. Each message is a type byte, a little-endian u32
// length, and that many bytes. Both ends are the same build, so snapshots travel as their raw structs.
//   serve to watch: 'H' hello: WireHello
//                   'V' a run's snapshot up to its map: the run's index (u8), then zlib
//                   'M' that run's map: index, then zlib(FRMap); only for the run being watched up close
//                   'P' its screen: index, its frame number (i64), then zlib(240 x 160 x u16 RGB555, each XORed with
//                       the last one sent for that run), whenever the run has a new frame
//                   'E' the feed, newest first: zlib(FleetEvent[n])
//                   'L' the lessons file
//                   stats (stats.h), as asked for: 'G' a run's current game: its index (u8), then zlib(StatsGame)
//                                                  'B' a game by its id: the id (i32), then zlib(StatsGame), or nothing
//                                                  'A' every game in short: how many (u32), then zlib(StatsSummary[n])
//                                    and whenever they change: 'K' the records: 0 (u8), then zlib(StatsFleet)
//   watch to serve: 'F' the run open up close (i32, -1: none), 'S' speed (i32), 'Z' paused (i32), 'N' new game (i32 run),
//                   'G' a run's game (i32 run), 'B' a game (i32 id), 'A' the archive (i32, unused)
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { WIRE_VERSION = 12 };
typedef struct {
    uint32_t version, runs, viewSize, speed, paused;
    char host[64];
} WireHello;

bool wireSend(int fd, char type, const void *data, uint32_t length);
bool wireReceive(int fd, char *type, void **data, uint32_t *length); /* data is malloc'd; free it */

/* ./fr serve: plays `runs` runs here and streams them to whoever connects to `socket`, until killed. */
int fleetServe(int runs, int speed, const char *roms[2], const char *socket, const char *lessons);
