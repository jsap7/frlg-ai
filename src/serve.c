// serve.c: ./fr serve, and the message framing both ends use (see wire.h). Each viewer gets its own thread. Every run's
// screen goes out as soon as it has a new frame, as just what changed; the rest of each run 15 times a second, with its
// map for the run open up close.
#include "fleet.h"
#include "wire.h"
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

static bool writeAll(int fd, const void *p, size_t n) {
    for (const char *c = p; n;) {
        ssize_t w = write(fd, c, n);
        if (w <= 0) return false;
        c += w, n -= w;
    }
    return true;
}

static bool readAll(int fd, void *p, size_t n) {
    for (char *c = p; n;) {
        ssize_t r = read(fd, c, n);
        if (r <= 0) return false;
        c += r, n -= r;
    }
    return true;
}

bool wireSend(int fd, char type, const void *data, uint32_t length) {
    uint8_t header[5] = {(uint8_t)type, length & 255, length >> 8 & 255, length >> 16 & 255, length >> 24};
    return writeAll(fd, header, 5) && writeAll(fd, data, length);
}

bool wireReceive(int fd, char *type, void **data, uint32_t *length) {
    uint8_t header[5];
    if (!readAll(fd, header, 5)) return false;
    *type = header[0];
    *length = header[1] | header[2] << 8 | header[3] << 16 | (uint32_t)header[4] << 24;
    if (*length > 64 << 20 || !(*data = malloc(*length ? *length : 1))) return false;
    if (readAll(fd, *data, *length)) return true;
    free(*data);
    return false;
}

typedef struct {
    Fleet *fleet;
    int fd;
    const char *lessons;
    volatile int focus;
    volatile bool gone;
    pthread_mutex_t asks;         /* the stats asked for, till sent: */
    unsigned wantGames;           /* runs' current games (bits) */
    int wantIds[8], wantIdCount;  /* games by id */
    bool wantArchive;
    StatsGame game;               /* for sending one */
    uint8_t *buffer; /* for squeezing */
    size_t capacity;
    RunView view;
    uint32_t pixels[240 * 160];
    uint16_t screen[4 + 240 * 160];          /* the frame number, then the picture */
    uint16_t last[FLEET_MAX][240 * 160];     /* each run's last picture sent, which the next is sent against */
    FleetEvent feed[FLEET_FEED];
} Viewer;

/* A screen: the run's index and frame number as they are, then the picture squeezed. */
static bool sendScreen(Viewer *v, int run, const uint16_t *screen) {
    uLongf size = compressBound(240 * 160 * 2);
    if (size + 9 > v->capacity) v->buffer = realloc(v->buffer, v->capacity = size + 9);
    v->buffer[0] = run;
    memcpy(v->buffer + 1, screen, 8);
    if (compress2(v->buffer + 9, &size, (const Bytef *)(screen + 4), 240 * 160 * 2, 1) != Z_OK) return false;
    return wireSend(v->fd, 'P', v->buffer, (uint32_t)size + 9);
}

/* A message of some bytes as they are (a run's index, an id...), then some squeezed. */
static bool sendWith(Viewer *v, char type, const void *head, size_t headSize, const void *data, size_t n) {
    uLongf size = compressBound(n);
    if (size + headSize > v->capacity) v->buffer = realloc(v->buffer, v->capacity = size + headSize);
    memcpy(v->buffer, head, headSize);
    if (n && compress2(v->buffer + headSize, &size, data, n, 1) != Z_OK) return false;
    return wireSend(v->fd, type, v->buffer, (uint32_t)((n ? size : 0) + headSize));
}

static bool sendPacked(Viewer *v, char type, int run, const void *data, size_t n) { return sendWith(v, type, &(uint8_t){run}, 1, data, n); }

/* The stats asked for since the last time. */
static bool sendStats(Fleet *f, Viewer *v) {
    pthread_mutex_lock(&v->asks);
    unsigned games = v->wantGames;
    int ids[8], idCount = v->wantIdCount;
    memcpy(ids, v->wantIds, sizeof ids);
    bool archive = v->wantArchive;
    v->wantGames = 0, v->wantIdCount = 0, v->wantArchive = false;
    pthread_mutex_unlock(&v->asks);
    bool ok = true;
    for (int i = 0; ok && i < fleetCount(f); i++)
        if (games >> i & 1 && fleetGame(f, i, &v->game)) ok = sendPacked(v, 'G', i, &v->game, sizeof v->game);
    for (int k = 0; ok && k < idCount; k++) {
        int32_t id = ids[k];
        bool have = fleetGameById(f, id, &v->game);
        ok = sendWith(v, 'B', &id, 4, &v->game, have ? sizeof v->game : 0);
    }
    if (ok && archive) {
        StatsSummary *list;
        uint32_t n = fleetArchive(f, &list);
        ok = sendWith(v, 'A', &n, 4, list, n * sizeof *list);
        free(list);
    }
    return ok;
}

static void *commands(void *arg) { /* what the viewer asks for */
    Viewer *v = arg;
    char type;
    void *data;
    uint32_t length;
    while (wireReceive(v->fd, &type, &data, &length)) {
        int32_t value = length >= 4 ? *(int32_t *)data : 0;
        if (type == 'F') v->focus = value, fleetFocus(v->fleet, value);
        else if (type == 'S') fleetSpeed(v->fleet, value);
        else if (type == 'Z') fleetPause(v->fleet, value);
        else if (type == 'N') fleetNewGame(v->fleet, value);
        else if (type == 'G' || type == 'B' || type == 'A') {
            pthread_mutex_lock(&v->asks);
            if (type == 'G' && value >= 0 && value < 32) v->wantGames |= 1u << value;
            if (type == 'B' && v->wantIdCount < 8) v->wantIds[v->wantIdCount++] = value;
            if (type == 'A') v->wantArchive = true;
            pthread_mutex_unlock(&v->asks);
        }
        free(data);
    }
    v->gone = true;
    return NULL;
}

static void stream(Fleet *f, Viewer *viewer) {
    int runs = fleetCount(f);
    bool paused;
    WireHello hello = {WIRE_VERSION, runs, sizeof(RunView), fleetSpeedNow(f, &paused), 0};
    hello.paused = paused;
    gethostname(hello.host, sizeof hello.host - 1);
    if (!wireSend(viewer->fd, 'H', &hello, sizeof hello)) return;
    RunView *view = &viewer->view;
    uint16_t *screen = viewer->screen;
    long sent[FLEET_MAX];
    for (int i = 0; i < runs; i++) sent[i] = -1;
    FleetEvent *feed = viewer->feed;
    int feedSent = -1, recordsSent = -1;
    double feedAt = -1;
    for (long tick = 0; !viewer->gone; tick++) { /* 120 a second, so each new frame goes out within a few ms of existing */
        struct timespec began;
        clock_gettime(CLOCK_MONOTONIC, &began);
        bool ok = true;
        for (int i = 0; i < runs && ok; i++) { /* screens, as they change: each a few KB, being only what changed */
            long frames = fleetScreen(f, i, viewer->pixels, sent[i]);
            if (frames == sent[i]) continue;
            for (int p = 0; p < 240 * 160; p++) { /* the GBA's own 5 bits a channel, as the change from the last one sent */
                uint32_t c = viewer->pixels[p];
                uint16_t color = (c >> 3 & 31) | (c >> 11 & 31) << 5 | (c >> 19 & 31) << 10;
                screen[p + 4] = color ^ viewer->last[i][p];
                viewer->last[i][p] = color;
            }
            memcpy(screen, &frames, 8);
            ok = sendScreen(viewer, i, screen);
            sent[i] = frames;
        }
        for (int i = 0; i < runs && ok && tick % 8 == 0; i++) { /* the rest of each run, 15 times a second */
            fleetView(f, i, view);
            ok = sendPacked(viewer, 'V', i, view, offsetof(RunView, map));
            if (ok && i == viewer->focus && view->haveMap) ok = sendPacked(viewer, 'M', i, &view->map, sizeof view->map);
        }
        if (ok && tick % 16 == 0) {
            int n = fleetFeed(f, feed, FLEET_FEED);
            if (n != feedSent || (n && feed[0].at != feedAt)) ok = sendPacked(viewer, 'E', 0, feed, n * sizeof *feed), feedSent = n, feedAt = n ? feed[0].at : -1;
        }
        if (ok && tick % 16 == 8) { /* stats: what was asked for, and the records when they change */
            ok = sendStats(f, viewer);
            StatsFleet records;
            if (ok && fleetRecords(f, &records) && records.changes != recordsSent)
                ok = sendPacked(viewer, 'K', 0, &records, sizeof records), recordsSent = records.changes;
        }
        if (ok && tick % 240 == 0) {
            char text[8192] = "";
            FILE *file = fopen(viewer->lessons, "r");
            size_t n = file ? fread(text, 1, sizeof text - 1, file) : 0;
            if (file) fclose(file);
            ok = wireSend(viewer->fd, 'L', text, (uint32_t)n);
        }
        if (!ok) return;
        struct timespec done;
        clock_gettime(CLOCK_MONOTONIC, &done);
        long spent = (done.tv_sec - began.tv_sec) * 1000000 + (done.tv_nsec - began.tv_nsec) / 1000;
        if (spent < 8333) usleep(8333 - spent);
    }
}

static void *serveViewer(void *arg) {
    Viewer *viewer = arg;
    pthread_t reader;
    pthread_create(&reader, NULL, commands, viewer);
    printf("A viewer connected\n");
    fflush(stdout);
    stream(viewer->fleet, viewer);
    shutdown(viewer->fd, SHUT_RDWR);
    close(viewer->fd);
    pthread_join(reader, NULL);
    printf("A viewer left\n");
    fflush(stdout);
    free(viewer->buffer);
    free(viewer);
    return NULL;
}

typedef struct {
    Fleet *fleet;
    const char *socket;
    sigset_t signals;
} Stopper;

static void *stopper(void *arg) { /* asked to stop (./mini.sh stop): every run saves first */
    Stopper *s = arg;
    int signal;
    sigwait(&s->signals, &signal);
    printf("Saving every run and stopping\n");
    fflush(stdout);
    fleetStop(s->fleet);
    unlink(s->socket);
    exit(0);
}

int fleetServe(int runs, int speed, const char *roms[2], const char *socketPath, const char *lessons) {
    signal(SIGPIPE, SIG_IGN);
    static Stopper stop;
    sigemptyset(&stop.signals); /* blocked here, so every thread leaves them to the stopper */
    sigaddset(&stop.signals, SIGTERM), sigaddset(&stop.signals, SIGINT), sigaddset(&stop.signals, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &stop.signals, NULL);
    Fleet *f = fleetOpen(runs, roms, NULL, lessons, "states/fleet");
    if (!f) {
        fprintf(stderr, "Couldn't start the runs\n");
        return 1;
    }
    fleetSpeed(f, speed >= 0 ? speed : fleetSpeedSaved("states/fleet", 0));
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    snprintf(address.sun_path, sizeof address.sun_path, "%s", socketPath);
    unlink(socketPath);
    if (s < 0 || bind(s, (struct sockaddr *)&address, sizeof address) || listen(s, 2)) {
        perror(socketPath);
        return 1;
    }
    stop.fleet = f, stop.socket = socketPath;
    pthread_t stopping;
    pthread_create(&stopping, NULL, stopper, &stop);
    printf("Playing %d runs; watch from another Mac with ./fr watch --remote <this Mac>\n", fleetCount(f));
    fflush(stdout);
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) continue;
        Viewer *viewer = calloc(1, sizeof *viewer);
        viewer->fleet = f, viewer->fd = c, viewer->lessons = lessons, viewer->focus = -1;
        pthread_mutex_init(&viewer->asks, NULL);
        pthread_t thread;
        pthread_create(&thread, NULL, serveViewer, viewer);
        pthread_detach(thread);
    }
}
