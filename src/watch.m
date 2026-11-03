// watch.m: ./fr watch, the FRLG AI window. Two screens in one window: the fleet (every run's game and status, the
// Pokédex they've filled between them, the lessons they've learned, a feed of what's happening) and one run up close
// (its game, its goal and why, what it can catch here, the map or battle as the bot reads it, its party, what's left
// to do within reach, its Pokédex). Everything is drawn from the runs' snapshots; see fleet.h.
#import <Cocoa/Cocoa.h>
#import <CoreText/CoreText.h>
#import <QuartzCore/QuartzCore.h>
#include "fleet.h"
#include "watch.h"
#include "world.h"

static const CGFloat WW = 1600, WH = 1050;
enum : unsigned {
    GROUND = 0x0A0B0F, PANEL = 0x111319, RAISED = 0x181B23, TRACK = 0x232733, TEXT = 0xF2F3F5, BODY = 0xE3E5E9, SOFT = 0xC9CDD4,
    TEXT2 = 0xA3A9B4, TEXT3 = 0x7C8390, DIM = 0x4A505C, FLAME = 0xFF5A36, FLAME_TEXT = 0xFF7A5C, CYAN = 0x46C8FF, GREEN = 0x3DDC84,
    AMBER = 0xFFC23D, RED = 0xFF6B6B, VIOLET = 0xB794FF, DOOR = 0xFFB020
};
enum { HIT_RUN, HIT_BACK, HIT_SPEED, HIT_PAUSE, HIT_NEWGAME, HIT_DEX, HIT_SPECIES, HIT_TAB };
enum { PAGE_FLEET = -1, PAGE_DEX = -2 }; /* what `selected` holds when it isn't a run */

#pragma mark Drawing helpers

static NSColor *hex(unsigned h, CGFloat a) { return [NSColor colorWithSRGBRed:(h >> 16 & 255) / 255.0 green:(h >> 8 & 255) / 255.0 blue:(h & 255) / 255.0 alpha:a]; }
static NSRect TL(CGFloat x, CGFloat y, CGFloat w, CGFloat h) { return NSMakeRect(x, y, w, h); } /* top-left, in the flipped views */

/* The design's three typefaces, bundled in fonts/: Silkscreen for labels, Space Grotesk and JetBrains Mono (both variable,
   by weight) for the rest. */
static void registerFonts(void) {
    NSString *dir = [[NSProcessInfo.processInfo.arguments[0] stringByDeletingLastPathComponent] stringByAppendingPathComponent:@"fonts"];
    for (NSString *name in @[@"Silkscreen-Regular.ttf", @"SpaceGrotesk.ttf", @"JetBrainsMono.ttf"])
        CTFontManagerRegisterFontsForURL((__bridge CFURLRef)[NSURL fileURLWithPath:[dir stringByAppendingPathComponent:name]], kCTFontManagerScopeProcess, NULL);
}

static NSFont *face(NSString *family, CGFloat size, CGFloat weight) {
    static NSMutableDictionary *cache;
    if (!cache) cache = [NSMutableDictionary new];
    NSString *key = [NSString stringWithFormat:@"%@-%.1f-%.0f", family, size, weight];
    NSFont *f = cache[key];
    if (f) return f;
    NSDictionary *attributes = weight ? @{NSFontFamilyAttribute: family, NSFontVariationAttribute: @{@(0x77676874): @(weight)}} : @{NSFontFamilyAttribute: family};
    f = [NSFont fontWithDescriptor:[NSFontDescriptor fontDescriptorWithFontAttributes:attributes] size:size];
    if (![f.familyName isEqualToString:family]) f = [NSFont systemFontOfSize:size weight:weight >= 650 ? NSFontWeightBold : weight >= 550 ? NSFontWeightSemibold : NSFontWeightMedium];
    return cache[key] = f;
}
static NSFont *pixel(CGFloat size) { return face(@"Silkscreen", size, 0); }
static NSFont *sans(CGFloat size, CGFloat weight) { return face(@"Space Grotesk", size, weight); }
static NSFont *mono(CGFloat size) { return face(@"JetBrains Mono", size, 450); }

static NSDictionary *style(NSFont *f, unsigned color, CGFloat kern) {
    return @{NSFontAttributeName: f, NSForegroundColorAttributeName: hex(color, 1), NSKernAttributeName: @(kern)};
}
static CGFloat kernOf(NSFont *f) { return f.familyName && [f.familyName isEqualToString:@"Silkscreen"] ? 1 : 0; } /* the pixel font gets air */
static CGFloat widthOf(NSString *s, NSFont *f) { return [s sizeWithAttributes:style(f, 0, kernOf(f))].width; }

/* Draws at a top-left point; align 0 left, 1 center, 2 right. Returns the width. */
static CGFloat text(NSString *s, NSFont *f, unsigned color, CGFloat x, CGFloat y, int align) {
    NSDictionary *a = style(f, color, kernOf(f));
    CGFloat w = [s sizeWithAttributes:a].width;
    [s drawAtPoint:NSMakePoint(x - (align == 1 ? w / 2 : align == 2 ? w : 0), y) withAttributes:a];
    return w;
}
static NSString *fit(NSString *s, NSFont *f, CGFloat width) {
    if (widthOf(s, f) <= width) return s;
    while (s.length > 1 && widthOf([s stringByAppendingString:@"…"], f) > width) s = [s substringToIndex:s.length - 1];
    return [s stringByAppendingString:@"…"];
}
static void caps(NSString *s, CGFloat x, CGFloat y, unsigned color) { text(s.uppercaseString, pixel(12), color, x, y, 0); }
static void fill(NSRect r, unsigned color, CGFloat alpha, CGFloat radius) {
    [hex(color, alpha) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius] fill];
}
static void edge(NSRect r, NSColor *color, CGFloat radius, CGFloat width) {
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, width / 2, width / 2) xRadius:radius yRadius:radius];
    p.lineWidth = width;
    [color setStroke];
    [p stroke];
}
static void panel(NSRect r) {
    fill(r, PANEL, 1, 18);
    edge(r, [NSColor colorWithWhite:1 alpha:0.07], 18, 1);
}
static void bar(NSRect r, double fraction, unsigned color) {
    fill(r, TRACK, 1, r.size.height / 2);
    if (fraction > 0) fill(TL(r.origin.x, r.origin.y, fmax(r.size.height, r.size.width * fmin(fraction, 1)), r.size.height), color, 1, r.size.height / 2);
}
static unsigned hpColor(double f) { return f > 0.5 ? GREEN : f > 0.2 ? AMBER : RED; }
static void tick(CGFloat x, CGFloat y, CGFloat size, unsigned color) { /* a check mark, its box's top-left at x, y */
    NSBezierPath *p = [NSBezierPath bezierPath];
    [p moveToPoint:NSMakePoint(x + size * 0.21, y + size * 0.52)];
    [p lineToPoint:NSMakePoint(x + size * 0.40, y + size * 0.71)];
    [p lineToPoint:NSMakePoint(x + size * 0.79, y + size * 0.31)];
    p.lineWidth = 2.4;
    p.lineCapStyle = NSLineCapStyleRound;
    p.lineJoinStyle = NSLineJoinStyleRound;
    [hex(color, 1) setStroke];
    [p stroke];
}
static void circle(CGFloat x, CGFloat y, CGFloat size, unsigned color) {
    NSBezierPath *p = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(TL(x, y, size, size), size * 0.22, size * 0.22)];
    p.lineWidth = 2;
    [hex(color, 1) setStroke];
    [p stroke];
}
static NSString *hms(long hours, long minutes, long seconds) { return [NSString stringWithFormat:@"%ld:%02ld:%02ld", hours, minutes, seconds]; }

/* A 32 x 32 icon from R, G, B, A bytes; shadow: every visible pixel in one flat gray instead. */
static NSImage *iconImage(const uint32_t *pixels, BOOL shadow) {
    uint32_t copy[32 * 32];
    for (int i = 0; i < 32 * 32; i++) copy[i] = shadow && pixels[i] ? 0xFF453D3A : pixels[i]; /* bytes 3A 3D 45 FF */
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, 32, 32, 8, 32 * 4, cs, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    memcpy(CGBitmapContextGetData(c), copy, sizeof copy); /* alpha is all or nothing, so already premultiplied */
    CGImageRef image = CGBitmapContextCreateImage(c);
    NSImage *icon = [[NSImage alloc] initWithCGImage:image size:NSMakeSize(32, 32)];
    CGImageRelease(image);
    CGContextRelease(c);
    CGColorSpaceRelease(cs);
    return icon;
}
static void drawIcon(NSImage *icon, NSRect r, CGFloat alpha) {
    if (icon) [icon drawInRect:r fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:alpha respectFlipped:YES hints:@{NSImageHintInterpolation: @(NSImageInterpolationNone)}];
}

/* A run's status, as a label and a color. */
static void status(const RunView *v, NSString **label, unsigned *color) {
    const Bot *b = &v->bot;
    if (b->blackedOut) *label = @"BLACKED OUT", *color = RED;
    else if (v->ended) *label = v->state.badges ? @"BADGE" : @"DONE", *color = AMBER;
    else if (v->state.evolving) *label = @"EVOLVING", *color = VIOLET;
    else if (v->battle.active) {
        bool leader = !strncmp(v->foe, "LEADER", 6);
        *label = leader ? @"GYM BATTLE" : v->battle.trainer ? @"BATTLE" : b->activity == BOT_CATCHING ? @"CATCHING" : @"WILD BATTLE";
        *color = b->activity == BOT_CATCHING && !v->battle.trainer ? CYAN : FLAME;
    } else {
        static NSString *labels[] = {@"STORY", @"TRAVEL", @"HUNTING", @"TRAINING", @"HEALING", @"SHOPPING", @"TO THE GYM", @"BATTLE", @"CATCHING", @"CUTSCENE",
                                     @"EVOLVING", @"ITEM", @"TRAINER", @"TEAM"};
        static const unsigned colors[] = {TEXT2, TEXT2, CYAN, AMBER, GREEN, GREEN, FLAME, FLAME, CYAN, TEXT2, VIOLET, CYAN, FLAME, VIOLET};
        int a = b->activity >= 0 && b->activity <= BOT_TEAM ? b->activity : BOT_TRAVEL;
        *label = labels[a], *color = colors[a];
    }
}

/* The fleet's cards: three across for up to 6 runs (bigger), four across for more; screens are 3:2 like the GBA's. */
static int columns(int count) { return count <= 6 ? 3 : 4; }
static NSRect cardRect(int i, int count) {
    int n = columns(count);
    CGFloat w = (1184 - (n - 1) * 16.0) / n, h = (w - 20) * 2 / 3 + 118;
    return TL(28 + i % n * (w + 16), 108 + i / n * (h + 16), w, h);
}
static NSRect screenRect(int i, int count) {
    NSRect c = cardRect(i, count);
    return TL(NSMinX(c) + 10, NSMinY(c) + 10, c.size.width - 20, (c.size.width - 20) * 2 / 3);
}
static unsigned gameColor(int game) { return game ? GREEN : FLAME; }

#pragma mark Game screens

/* What sits on a fleet card's screen: its run number and status, and the blackout notice. Clicks go through it. */
@interface Chips : NSView
@property (nonatomic, copy) NSString *runLabel, *status;
@property (nonatomic) unsigned statusColor;
@property (nonatomic) BOOL blackedOut;
@end

@implementation Chips
- (BOOL)isFlipped { return YES; }
- (NSView *)hitTest:(NSPoint)p { return nil; }

- (void)drawRect:(NSRect)dirty {
    NSRect r = self.bounds;
    if (self.runLabel) {
        CGFloat w = widthOf(self.runLabel, pixel(11)) + 18;
        fill(TL(8, 8, w, 22), GROUND, 0.82, 7);
        text(self.runLabel, pixel(11), TEXT, 17, 11, 0);
    }
    if (self.status) {
        CGFloat w = widthOf(self.status, pixel(11)) + 31, x = r.size.width - 8 - w;
        fill(TL(x, 8, w, 22), GROUND, 0.82, 7);
        fill(TL(x + 9, 15.5, 7, 7), self.statusColor, 1, 3.5);
        text(self.status, pixel(11), self.statusColor, x + 22, 11, 0);
    }
    if (self.blackedOut) {
        text(@"BLACKED OUT", pixel(20), RED, r.size.width / 2, r.size.height / 2 - 22, 1);
        text(@"New game in a moment", sans(13, 500), TEXT, r.size.width / 2, r.size.height / 2 + 6, 1);
    }
}
@end

/* One run's game: its latest frame as the layer's contents, scaled up on the GPU without smoothing, so it can change
   60 times a second for next to nothing. (Drawn the slow way only for FR_SNAPSHOT pictures.) */
@interface GameView : NSView
@property (nonatomic, readonly) uint32_t *pixels;
@property (nonatomic) long frames; /* which frame the pixels are */
@property (nonatomic) BOOL dim;
@property (nonatomic, readonly) Chips *chips;
- (instancetype)initWithRadius:(CGFloat)radius chips:(BOOL)chips;
@end

@implementation GameView {
    uint32_t buffer[240 * 160];
    CGFloat corner;
}

- (instancetype)initWithRadius:(CGFloat)radius chips:(BOOL)chips {
    if (!(self = [super initWithFrame:NSZeroRect])) return nil;
    corner = radius;
    self.frames = -1;
    self.wantsLayer = YES;
    self.layerContentsRedrawPolicy = NSViewLayerContentsRedrawOnSetNeedsDisplay;
    if (chips) {
        _chips = [[Chips alloc] initWithFrame:NSZeroRect];
        _chips.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        [self addSubview:_chips];
    }
    return self;
}

- (uint32_t *)pixels { return buffer; }
- (BOOL)isFlipped { return YES; }
- (BOOL)wantsUpdateLayer { return !getenv("FR_SNAPSHOT"); }

- (void)setFrame:(NSRect)frame {
    [super setFrame:frame];
    self.chips.frame = self.bounds;
}

static CGImageRef screenImage(const uint32_t *pixels) {
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)pixels, 240 * 160 * 4);
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGImageRef image = CGImageCreate(240, 160, 8, 32, 240 * 4, cs, (CGBitmapInfo)kCGImageAlphaNoneSkipLast, provider, NULL, false, kCGRenderingIntentDefault);
    CGColorSpaceRelease(cs);
    CGDataProviderRelease(provider);
    CFRelease(data);
    return image;
}

- (void)updateLayer {
    CGImageRef image = screenImage(buffer);
    self.layer.contents = (__bridge id)image;
    self.layer.magnificationFilter = kCAFilterNearest;
    self.layer.cornerRadius = corner;
    self.layer.masksToBounds = YES;
    self.layer.opacity = self.dim ? 0.25 : 1;
    CGImageRelease(image);
}

- (void)drawRect:(NSRect)dirty {
    NSRect r = self.bounds;
    [NSGraphicsContext saveGraphicsState];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:corner yRadius:corner] addClip];
    CGImageRef image = screenImage(buffer);
    CGContextRef c = NSGraphicsContext.currentContext.CGContext;
    CGContextSetInterpolationQuality(c, kCGInterpolationNone);
    CGContextTranslateCTM(c, 0, r.size.height); /* the view's flipped; the image isn't */
    CGContextScaleCTM(c, 1, -1);
    CGContextSetAlpha(c, self.dim ? 0.25 : 1);
    CGContextDrawImage(c, CGRectMake(0, 0, r.size.width, r.size.height), image);
    CGImageRelease(image);
    [NSGraphicsContext restoreGraphicsState];
}
@end

#pragma mark The window's view

@interface AppView : NSView
@property (nonatomic) Fleet *fleet;
@property (nonatomic) FR *rom;      /* FireRed's, for what both games share (names, icons, types) */
@property (nonatomic) FR *leafGreen; /* for what differs: the wild Pokémon */
@property (nonatomic, copy) void (^onTitle)(NSString *title);
- (void)setUp;
- (void)refresh;
- (void)refreshScreens;
- (void)openRun:(int)run;
- (void)openDex:(int)species;
- (void)setSpeed:(int)speed;
@end

@implementation AppView {
    RunView *views;
    int count, selected, speed; /* selected: the run shown up close, or a PAGE_ */
    int dexPick;                /* the Pokédex page: the species picked to read about, 0 for none */
    int cornerTab;              /* a run up close, its bottom-right panel: 0 its stats, 1 its Pokédex */
    NSMutableArray<NSDictionary *> *homes[2][152]; /* where each lives, by game, worked out the first time it's asked */
    BOOL paused;
    NSMutableArray<GameView *> *screens;
    GameView *big;
    NSMutableDictionary<NSNumber *, NSImage *> *icons, *shadows;
    struct { NSRect r; int what, arg; } hits[256];
    int hitCount;
    FleetEvent feed[FLEET_FEED];
    int feedCount;
    struct { int species, runs; NSString *who, *what; } lessons[32]; /* one card per lesson learned */
    int lessonCount;
    double lessonsRead;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }

- (void)setUp {
    count = fleetCount(self.fleet);
    views = calloc(count, sizeof *views);
    selected = count == 1 ? 0 : -1;
    speed = fleetSpeedNow(self.fleet, &paused);
    icons = [NSMutableDictionary new], shadows = [NSMutableDictionary new];
    screens = [NSMutableArray new];
    for (int i = 0; i < count; i++) {
        GameView *g = [[GameView alloc] initWithRadius:10 chips:YES];
        g.chips.runLabel = [NSString stringWithFormat:@"RUN %02d", i + 1];
        [screens addObject:g];
        [self addSubview:g];
    }
    big = [[GameView alloc] initWithRadius:16 chips:NO];
    big.frame = TL(28, 104, 720, 480);
    [self addSubview:big];
    [self refresh];
}

- (FR *)romFor:(const RunView *)v { return v->game && self.leafGreen ? self.leafGreen : self.rom; }

- (NSImage *)icon:(int)species shadow:(BOOL)shadow {
    if (species <= 0 || species >= 440) return nil;
    NSImage *i = (shadow ? shadows : icons)[@(species)];
    if (i) return i;
    uint32_t pixels[32 * 32];
    if (!frMonIcon(self.rom, species, 0, pixels)) return nil;
    icons[@(species)] = iconImage(pixels, NO);
    shadows[@(species)] = iconImage(pixels, YES);
    return (shadow ? shadows : icons)[@(species)];
}

/* lessons.txt: "play.charmander 3 20 50 35" per line (see bot.h). Each setting past where runs start is a lesson. */
- (void)readLessons {
    lessonCount = 0;
    static char text[8192];
    fleetLessons(self.fleet, text, sizeof text);
    char key[48], *save = NULL;
    int runs, bonus, healAt, runAt;
    for (char *line = strtok_r(text, "\n", &save); line && lessonCount < 30; line = strtok_r(NULL, "\n", &save)) {
        healAt = 40, runAt = 25;
        const char *dot;
        if (sscanf(line, "%47s %d %d %d %d", key, &runs, &bonus, &healAt, &runAt) < 3 || !(dot = strchr(key, '.')) || bonus > 20) continue;
        NSString *starter = @(dot + 1).uppercaseString;
        int species = [starter isEqualToString:@"BULBASAUR"] ? 1 : [starter isEqualToString:@"SQUIRTLE"] ? 7 : 4;
        if (bonus > 0)
            lessons[lessonCount++] = (typeof(lessons[0])){species, runs, [starter stringByAppendingString:@" · TRAINERS"],
                                                          [NSString stringWithFormat:@"Trains %d levels more before gyms and trainers", bonus]};
        if (healAt > 40)
            lessons[lessonCount++] = (typeof(lessons[0])){species, runs, [starter stringByAppendingString:@" · WILD BATTLES"],
                                                          [NSString stringWithFormat:@"Heals at %d%% HP and runs at %d%%", healAt, runAt]};
    }
}

- (void)refresh {
    fleetFocus(self.fleet, selected >= 0 ? selected : -1);
    for (int i = 0; i < count; i++) fleetView(self.fleet, i, &views[i]);
    feedCount = fleetFeed(self.fleet, feed, FLEET_FEED);
    if (fleetClock(self.fleet) - lessonsRead > 2) [self readLessons], lessonsRead = fleetClock(self.fleet);
    for (int i = 0; i < count; i++) {
        GameView *g = screens[i];
        g.hidden = selected != PAGE_FLEET || i >= 12;
        if (g.hidden) continue;
        g.frame = screenRect(i, count);
        NSString *label;
        unsigned color;
        status(&views[i], &label, &color);
        if (![g.chips.status isEqualToString:label] || g.chips.statusColor != color || g.chips.blackedOut != views[i].bot.blackedOut) {
            g.chips.status = label, g.chips.statusColor = color, g.chips.blackedOut = views[i].bot.blackedOut;
            g.chips.needsDisplay = YES;
        }
        if (g.dim != views[i].bot.blackedOut) g.dim = views[i].bot.blackedOut, g.needsDisplay = YES;
    }
    big.hidden = selected < 0;
    [self refreshScreens];
    self.needsDisplay = YES;
    if (self.onTitle) self.onTitle(selected == PAGE_DEX ? @"FRLG AI · Pokédex" : selected < 0 ? @"FRLG AI · Fleet" : [NSString stringWithFormat:@"FRLG AI · Run %02d", selected + 1]);
}

/* Just the games' pictures: each visible one copied when its run has a new frame. */
- (void)refreshScreens {
    for (int i = 0; i < count; i++) {
        GameView *g = i == selected ? big : screens[i];
        if (g.hidden) continue;
        long frames = fleetScreen(self.fleet, i, g.pixels, g.frames);
        if (frames != g.frames) g.frames = frames, g.needsDisplay = YES;
    }
}

- (void)openRun:(int)run {
    selected = run;
    big.frames = -1;
    [self refresh];
}

- (void)openDex:(int)species {
    selected = PAGE_DEX, dexPick = species;
    [self refresh];
}

- (void)hit:(NSRect)r what:(int)what arg:(int)arg {
    if (hitCount < 256) hits[hitCount].r = r, hits[hitCount].what = what, hits[hitCount++].arg = arg;
}

- (void)setSpeed:(int)s {
    speed = s;
    paused = NO;
    fleetPause(self.fleet, NO);
    fleetSpeed(self.fleet, s);
}

- (void)togglePause {
    paused = !paused;
    fleetPause(self.fleet, paused);
}

- (void)mouseUp:(NSEvent *)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    for (int i = hitCount - 1; i >= 0; i--) {
        if (!NSPointInRect(p, hits[i].r)) continue;
        if (hits[i].what == HIT_RUN) selected = hits[i].arg, big.frames = -1;
        else if (hits[i].what == HIT_BACK) selected = PAGE_FLEET;
        else if (hits[i].what == HIT_DEX) selected = PAGE_DEX;
        else if (hits[i].what == HIT_SPECIES) dexPick = hits[i].arg;
        else if (hits[i].what == HIT_TAB) cornerTab = hits[i].arg;
        else if (hits[i].what == HIT_SPEED) [self setSpeed:hits[i].arg];
        else if (hits[i].what == HIT_PAUSE) [self togglePause];
        else if (hits[i].what == HIT_NEWGAME) fleetNewGame(self.fleet, hits[i].arg);
        [self refresh];
        return;
    }
}

- (void)keyDown:(NSEvent *)e {
    NSString *k = e.charactersIgnoringModifiers;
    unichar c = k.length ? [k characterAtIndex:0] : 0;
    if (c == ' ') [self togglePause];
    else if (c >= '1' && c <= '4') [self setSpeed:(int[]){1, 2, 4, 0}[c - '1']];
    else if (c == 27) selected = PAGE_FLEET;
    else if (c == 'd') selected = selected == PAGE_DEX ? PAGE_FLEET : PAGE_DEX;
    else if (c == NSRightArrowFunctionKey && selected >= 0) selected = (selected + 1) % count, big.frames = -1;
    else if (c == NSLeftArrowFunctionKey && selected >= 0) selected = (selected + count - 1) % count, big.frames = -1;
    else return [super keyDown:e];
    [self refresh];
}

- (void)drawRect:(NSRect)dirty {
    double began = CACurrentMediaTime();
    [self drawEverything];
    if (getenv("FR_PROFILE")) { /* how long a redraw takes, every couple of seconds */
        static double total, since;
        static int frames;
        total += CACurrentMediaTime() - began, frames++;
        if (CACurrentMediaTime() - since > 2) {
            fprintf(stderr, "window: %d redraws, %.1f ms each\n", frames, total / frames * 1000);
            total = 0, frames = 0, since = CACurrentMediaTime();
        }
    }
}

- (void)drawEverything {
    hitCount = 0;
    [hex(GROUND, 1) setFill];
    NSRectFill(self.bounds);
    if (selected == PAGE_FLEET) [self drawFleet];
    else if (selected == PAGE_DEX) [self drawPokedex];
    else [self drawRun:&views[selected]];
    if (!fleetConnected(self.fleet)) { /* the Mac playing the runs went quiet: say so over everything */
        NSString *note = [NSString stringWithFormat:@"Lost the connection to %s · reconnecting…", fleetHost(self.fleet) ?: "the runs"];
        CGFloat w = widthOf(note, sans(14, 600)) + 40;
        fill(TL(WW / 2 - w / 2, 96, w, 40), RED, 0.95, 12);
        text(note, sans(14, 600), GROUND, WW / 2, 106, 1);
    }
}

/* Speed buttons and Pause, right-aligned to x; returns where they start. */
- (CGFloat)drawControls:(CGFloat)right y:(CGFloat)y pauseLabel:(NSString *)pauseLabel {
    CGFloat pw = widthOf(pauseLabel, sans(14, 700)) + 36;
    NSRect pause = TL(right - pw, y, pw, 44);
    fill(pause, TEXT, 1, 12);
    text(pauseLabel, sans(14, 700), GROUND, NSMidX(pause), y + 13, 1);
    [self hit:pause what:HIT_PAUSE arg:0];
    NSRect group = TL(NSMinX(pause) - 12 - 228, y, 228, 44);
    fill(group, RAISED, 1, 12);
    NSString *labels[] = {@"1×", @"2×", @"4×", @"MAX"};
    int speeds[] = {1, 2, 4, 0};
    for (int i = 0; i < 4; i++) {
        NSRect b = TL(NSMinX(group) + 4 + i * 56, y + 4, 52, 36);
        BOOL on = speed == speeds[i];
        if (on) fill(b, FLAME, 1, 9);
        text(labels[i], pixel(12), on ? GROUND : TEXT2, NSMidX(b), y + 15, 1);
        [self hit:b what:HIT_SPEED arg:speeds[i]];
    }
    return NSMinX(group);
}

#pragma mark Fleet

- (void)drawFleet {
    /* Header: name, stats, controls. */
    NSRect h = TL(28, 20, 1544, 72);
    panel(h);
    fill(TL(46, 36, 40, 40), FLAME, 1, 10);
    NSImage *flame = [NSImage imageWithSystemSymbolName:@"flame.fill" accessibilityDescription:nil];
    if (@available(macOS 12, *)) flame = [flame imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPaletteColors:@[hex(GROUND, 1)]]];
    drawIcon(flame, TL(56, 45, 20, 22), 1);
    text(@"FRLG AI", pixel(22), TEXT, 100, 33, 0);
    static NSString *host;
    if (!host) host = fleetHost(self.fleet) ? @(fleetHost(self.fleet)) : NSHost.currentHost.localizedName ?: @"this Mac";
    text([NSString stringWithFormat:@"Fleet · %d run%s on %@", count, count == 1 ? "" : "s", host], sans(13, 500), TEXT2, 100, 60, 0);

    int live = 0, best = 0, bestRun = -1, badges = 0, badgeRun = -1, blackouts = 0;
    for (int i = 0; i < count; i++) {
        live += !views[i].ended;
        if (views[i].ownedCount > best) best = views[i].ownedCount, bestRun = i;
        int b = __builtin_popcount(views[i].state.badges);
        if (b > badges) badges = b, badgeRun = i;
        blackouts += views[i].stats.blackouts;
    }
    struct { NSString *label, *value, *note; unsigned color; } stats[] = {
        {@"LIVE", @(live).stringValue, [NSString stringWithFormat:@"/ %d", count], GREEN},
        {@"BEST DEX", @(best).stringValue, bestRun >= 0 ? [NSString stringWithFormat:@"run %02d", bestRun + 1] : @"", CYAN},
        {@"BADGES", @(badges).stringValue, badgeRun >= 0 ? [NSString stringWithFormat:@"run %02d", badgeRun + 1] : @"none yet", AMBER},
        {@"BLACKOUTS", @(blackouts).stringValue, @"all games", RED},
        {@"LESSONS", @(lessonCount).stringValue, @"learned", FLAME}};
    CGFloat x = 360;
    for (int i = 0; i < 5; i++) {
        CGFloat vw = widthOf(stats[i].value, sans(22, 700)), nw = widthOf(stats[i].note, sans(12, 500)), w = fmax(widthOf(stats[i].label, pixel(10)), vw + 6 + nw) + 28;
        fill(TL(x, 30, w, 52), RAISED, 1, 12);
        text(stats[i].label, pixel(10), TEXT2, x + 14, 36, 0);
        text(stats[i].value, sans(22, 700), stats[i].color, x + 14, 50, 0);
        text(stats[i].note, sans(12, 500), TEXT3, x + 20 + vw, 58, 0);
        x += w + 10;
    }
    [self drawControls:1554 y:34 pauseLabel:paused ? @"Resume all" : @"Pause all"];

    /* Cards, under each run's screen (a subview): its lead, game and attempt, goal, Pokédex and badges. */
    for (int i = 0; i < count && i < 12; i++) {
        RunView *v = &views[i];
        NSRect card = cardRect(i, count);
        CGFloat cx = NSMinX(card), cy = NSMaxY(screenRect(i, count)) + 10, cw = card.size.width;
        fill(card, PANEL, 1, 16);
        int badgeCount = __builtin_popcount(v->state.badges);
        edge(card, v->bot.blackedOut ? hex(RED, 0.45) : badgeCount ? hex(AMBER, 0.45) : [NSColor colorWithWhite:1 alpha:0.07], 16, 1);
        [self hit:card what:HIT_RUN arg:i];
        int species = v->state.partyCount ? v->state.party[0].speciesId : (int[]){1, 7, 4}[v->starter];
        drawIcon([self icon:species shadow:NO], TL(cx + 12, cy, 32, 32), 1);
        NSString *name = v->state.partyCount ? @(v->state.party[0].species) : @(botStarterName(v->starter)).uppercaseString;
        CGFloat nw = text(name, sans(15, 700), TEXT, cx + 52, cy, 0);
        if (v->state.partyCount) text([NSString stringWithFormat:@"Lv %d", v->state.party[0].level], sans(15, 500), TEXT2, cx + 58 + nw, cy, 0);
        CGFloat gw = text(@(GAMES[v->game].name), sans(12, 700), gameColor(v->game), cx + 52, cy + 20, 0);
        text([NSString stringWithFormat:@" · %s start · attempt %d", botStarterName(v->starter), v->attempt], sans(12, 500), TEXT3, cx + 52 + gw, cy + 20, 0);
        text(hms(v->state.hours, v->state.minutes, v->state.seconds), mono(12), TEXT2, cx + cw - 12, cy + 8, 2);
        text(fit(@(v->bot.goal), sans(13, 500), cw - 28), sans(13, 500), SOFT, cx + 14, cy + 44, 0);
        text(@"DEX", pixel(10), TEXT2, cx + 14, cy + 72, 0);
        text(@(v->ownedCount).stringValue, sans(13, 700), TEXT, cx + 44, cy + 69, 0);
        bar(TL(cx + 72, cy + 75, cw - 72 - 14 - 106, 4), v->ownedCount / 151.0, CYAN);
        for (int b = 0; b < 8; b++) {
            NSBezierPath *d = [NSBezierPath bezierPath];
            CGFloat bx = cx + cw - 14 - 99 + b * 13 + 4, by = cy + 77;
            [d moveToPoint:NSMakePoint(bx, by - 5)], [d lineToPoint:NSMakePoint(bx + 5, by)], [d lineToPoint:NSMakePoint(bx, by + 5)], [d lineToPoint:NSMakePoint(bx - 5, by)];
            [d closePath];
            [hex(b < badgeCount ? AMBER : 0x2A2E38, 1) setFill];
            [d fill];
        }
    }

    /* The rail: the Pokédex they've filled between them, lessons, the feed. */
    CGFloat rx = 1232, rw = 340, y = 108;
    bool fleetOwned[152] = {0};
    int union_ = 0, shown[151], shownCount = 0;
    for (int i = 0; i < count; i++)
        for (int n = 1; n <= 151; n++) fleetOwned[n] |= views[i].owned[n];
    for (int n = 1; n <= 151; n++)
        if (fleetOwned[n]) union_++, shown[shownCount++] = n;
    int iconRows = shownCount > 7 ? 2 : 1;
    NSRect dex = TL(rx, y, rw, 154 + iconRows * 40);
    panel(dex);
    [self hit:dex what:HIT_DEX arg:0];
    caps(@"Fleet Pokédex", rx + 18, y + 18, TEXT2);
    text(@"every run · open ›", sans(12, 600), CYAN, rx + rw - 18, y + 18, 2);
    CGFloat dw = text(@(union_).stringValue, sans(40, 700), TEXT, rx + 18, y + 40, 0);
    text(@"/ 151 caught", sans(15, 500), TEXT2, rx + 26 + dw, y + 62, 0);
    bar(TL(rx + 18, y + 98, rw - 36, 6), union_ / 151.0, CYAN);
    for (int i = 0; i < shownCount && i < iconRows * 7; i++) {
        NSRect cell = TL(rx + 18 + i % 7 * 40, y + 118 + i / 7 * 40, 36, 36);
        if (i == iconRows * 7 - 1 && shownCount > iconRows * 7) {
            fill(cell, RAISED, 1, 9);
            text([NSString stringWithFormat:@"+%d", shownCount - i], sans(12, 700), TEXT2, NSMidX(cell), NSMinY(cell) + 10, 1);
            break;
        }
        fill(cell, RAISED, 1, 9);
        drawIcon([self icon:shown[i] shadow:NO], NSInsetRect(cell, 2, 2), 1);
    }
    y = NSMaxY(dex) + 16;

    CGFloat lh = 56 + (lessonCount ? fmin(lessonCount, 3) * 86 : 40);
    NSRect lessonsPanel = TL(rx, y, rw, lh);
    panel(lessonsPanel);
    caps(@"Lessons", rx + 18, y + 18, TEXT2);
    text(@"kept for every new game", sans(12, 500), TEXT3, rx + rw - 18, y + 18, 2);
    if (!lessonCount) text(@"None yet: a run learns one when it blacks out.", sans(13, 500), TEXT3, rx + 18, y + 50, 0);
    for (int i = 0; i < lessonCount && i < 3; i++) {
        NSRect c = TL(rx + 18, y + 46 + i * 86, rw - 36, 78);
        fill(c, RAISED, 1, 12);
        drawIcon([self icon:lessons[i].species shadow:NO], TL(NSMinX(c) + 12, NSMinY(c) + 12, 32, 32), 1);
        text(lessons[i].who, pixel(11), FLAME, NSMinX(c) + 54, NSMinY(c) + 12, 0);
        text(fit(lessons[i].what, sans(13, 500), NSMaxX(c) - NSMinX(c) - 66), sans(13, 500), BODY, NSMinX(c) + 54, NSMinY(c) + 30, 0);
        text([NSString stringWithFormat:@"From blackouts · %d run%s so far", lessons[i].runs, lessons[i].runs == 1 ? "" : "s"], sans(12, 500), TEXT3, NSMinX(c) + 54, NSMinY(c) + 50, 0);
    }
    y = NSMaxY(lessonsPanel) + 16;

    NSRect feedPanel = TL(rx, y, rw, WH - 20 - y);
    panel(feedPanel);
    caps(@"Live feed", rx + 18, y + 18, TEXT2);
    if (!feedCount) text(@"Catches, badges and blackouts show up here.", sans(13, 500), TEXT3, rx + 18, y + 50, 0);
    static const unsigned kinds[] = {CYAN, AMBER, RED, VIOLET, TEXT2, FLAME, RED, AMBER}; /* by EVENT_..., a record last */
    for (int i = 0; i < feedCount && y + 46 + (i + 1) * 36 < NSMaxY(feedPanel) - 8; i++) {
        CGFloat ry = y + 46 + i * 36;
        [[NSColor colorWithWhite:1 alpha:0.05] setFill];
        NSRectFill(TL(rx + 18, ry, rw - 36, 1));
        fill(TL(rx + 18, ry + 14, 8, 8), kinds[feed[i].kind], 1, 4);
        text([NSString stringWithFormat:@"RUN %02d", feed[i].run + 1], pixel(11), TEXT2, rx + 34, ry + 11, 0);
        static NSDateFormatter *clock;
        if (!clock) clock = [NSDateFormatter new], clock.dateFormat = @"H:mm";
        NSString *when = feed[i].at > 1e9 ? [clock stringFromDate:[NSDate dateWithTimeIntervalSince1970:feed[i].at]] : @"";
        CGFloat tw = text(when, mono(11), TEXT3, rx + rw - 18, ry + 11, 2);
        text(fit(@(feed[i].text), sans(13, 500), rw - 36 - 72 - tw - 8), sans(13, 500), BODY, rx + 96, ry + 9, 0);
    }
}

#pragma mark The Pokédex

/* Where a species lives in a game, from its wild tables: "Route 1 · wild 45%", most likely first. */
- (NSArray<NSDictionary *> *)homesOf:(int)n game:(int)g {
    if (!homes[g][1]) {
        FR *fr = g && self.leafGreen ? self.leafGreen : self.rom;
        static const char *ways[4] = {"wild", "surfing", "Rock Smash", "fishing"}; /* FR_LAND, FR_WATER, FR_ROCK_SMASH, FR_FISHING */
        for (int k = 1; k <= 151; k++) homes[g][k] = [NSMutableArray new];
        for (int group = 0; group < 43; group++)
            for (int num = 0; num < 128; num++) {
                int w, h;
                if (!frMapSize(fr, group, num, &w, &h)) continue;
                char place[64];
                worldPretty(frMapLabel(fr, group, num), place, sizeof place);
                for (int way = 0; way < 4; way++) {
                    FRWild wild[16];
                    int found = frWild(fr, group, num, way, wild, 16);
                    for (int i = 0; i < found; i++)
                        if (wild[i].species >= 1 && wild[i].species <= 151)
                            [homes[g][wild[i].species] addObject:@{@"t": [NSString stringWithFormat:@"%s · %s %d%%", place, ways[way], wild[i].percent], @"p": @(wild[i].percent)}];
                }
            }
        for (int k = 1; k <= 151; k++) [homes[g][k] sortUsingDescriptors:@[[NSSortDescriptor sortDescriptorWithKey:@"p" ascending:NO]]];
    }
    return n >= 1 && n <= 151 ? (NSArray *)homes[g][n] : @[];
}

- (void)drawPokedex {
    /* Header: back, the title, how far the fleet has got between them, and each run's count. */
    panel(TL(28, 20, 1544, 68));
    NSRect back = TL(44, 32, 98, 44);
    fill(back, RAISED, 1, 12);
    NSBezierPath *chevron = [NSBezierPath bezierPath];
    [chevron moveToPoint:NSMakePoint(64, 47)], [chevron lineToPoint:NSMakePoint(58, 54)], [chevron lineToPoint:NSMakePoint(64, 61)];
    chevron.lineWidth = 2.2, chevron.lineCapStyle = NSLineCapStyleRound, chevron.lineJoinStyle = NSLineJoinStyleRound;
    [hex(TEXT, 1) setStroke];
    [chevron stroke];
    text(@"Fleet", sans(14, 600), TEXT, 74, 45, 0);
    [self hit:back what:HIT_BACK arg:0];
    CGFloat x = 160 + text(@"FLEET POKÉDEX", pixel(24), TEXT, 160, 39, 0) + 24;
    int owners[152] = {0}, caught = 0, seen = 0;
    for (int n = 1; n <= 151; n++) {
        bool spotted = false;
        for (int i = 0; i < count; i++) owners[n] += views[i].owned[n], spotted |= views[i].seen[n];
        caught += owners[n] > 0, seen += spotted;
    }
    CGFloat cw = text(@(caught).stringValue, sans(26, 700), TEXT, x, 34, 0);
    text([NSString stringWithFormat:@"/ 151 caught · %d seen · %d to go", seen, 151 - caught], sans(14, 500), TEXT2, x + cw + 8, 44, 0);
    CGFloat rx = 1556;
    for (int i = count - 1; i >= 0; i--) { /* each run's own count, right to left */
        NSString *label = [NSString stringWithFormat:@"RUN %02d", i + 1], *value = @(views[i].ownedCount).stringValue;
        CGFloat w = widthOf(label, pixel(10)) + widthOf(value, sans(15, 700)) + 44;
        rx -= w;
        fill(TL(rx, 34, w, 40), RAISED, 1, 10);
        fill(TL(rx + 10, 50, 6, 6), gameColor(views[i].game), 1, 3);
        text(label, pixel(10), TEXT2, rx + 22, 47, 0);
        text(value, sans(15, 700), TEXT, rx + w - 12, 43, 2);
        rx -= 8;
    }

    /* The grid: caught by anyone in color, seen in silhouette, the rest by number; a dot for each run that has it. */
    NSRect grid = TL(28, 104, 1160, 926);
    panel(grid);
    caps(@"All 151", 46, 122, TEXT2);
    text(@"a dot for each run that has it · click one for more", sans(12, 500), TEXT3, NSMaxX(grid) - 18, 122, 2);
    for (int n = 1; n <= 151; n++) {
        NSRect c = TL(44 + (n - 1) % 16 * 70.5, 150 + (n - 1) / 16 * 87, 66, 82);
        bool spotted = false;
        for (int i = 0; i < count; i++) spotted |= views[i].seen[n];
        fill(c, owners[n] ? TRACK : 0x16181E, 1, 10);
        if (n == dexPick) edge(c, hex(FLAME, 0.9), 10, 2);
        if (owners[n] || spotted) drawIcon([self icon:n shadow:!owners[n]], TL(NSMinX(c) + 13, NSMinY(c) + 4, 40, 40), owners[n] ? 1 : 0.6);
        text([NSString stringWithFormat:@"%03d", n], mono(10), owners[n] ? TEXT2 : DIM, NSMidX(c), NSMinY(c) + 48, 1);
        CGFloat dx = NSMidX(c) - (count * 8 - 2) / 2.0;
        for (int i = 0; i < count; i++)
            fill(TL(dx + i * 8, NSMinY(c) + 68, 6, 6), views[i].owned[n] ? gameColor(views[i].game) : 0x2A2E38, 1, 3);
        [self hit:c what:HIT_SPECIES arg:n];
    }

    /* The one picked: who has it, and where to find it. */
    NSRect d = TL(1204, 104, 368, 926);
    panel(d);
    CGFloat px = NSMinX(d) + 20, py = NSMinY(d) + 20;
    if (!dexPick) {
        caps(@"Pick one", px, py, TEXT2);
        text(@"Click a Pokémon to see which runs", sans(14, 500), TEXT3, px, py + 30, 0);
        text(@"have it and where it lives.", sans(14, 500), TEXT3, px, py + 50, 0);
        return;
    }
    int n = dexPick;
    char name[16];
    frSpeciesName(self.rom, n, name);
    fill(TL(px, py, 72, 72), RAISED, 1, 14);
    drawIcon([self icon:n shadow:!owners[n]], TL(px + 4, py + 4, 64, 64), 1);
    text(@(name), sans(22, 700), TEXT, px + 88, py + 8, 0);
    static NSString *types[18] = {@"NORMAL", @"FIGHTING", @"FLYING", @"POISON", @"GROUND", @"ROCK", @"BUG", @"GHOST", @"STEEL", @"???",
                                  @"FIRE", @"WATER", @"GRASS", @"ELECTRIC", @"PSYCHIC", @"ICE", @"DRAGON", @"DARK"};
    FRSpecies sp;
    frSpeciesInfo(self.rom, n, &sp);
    NSString *type = sp.types[0] < 18 ? types[sp.types[0]] : @"";
    if (sp.types[1] != sp.types[0] && sp.types[1] < 18) type = [type stringByAppendingFormat:@" / %@", types[sp.types[1]]];
    text([NSString stringWithFormat:@"#%03d · %@", n, type], sans(13, 500), TEXT2, px + 88, py + 40, 0);
    py += 100;
    caps([NSString stringWithFormat:@"Caught by %d of %d", owners[n], count], px, py, owners[n] ? GREEN : TEXT2);
    py += 26;
    for (int i = 0; i < count; i++, py += 30) {
        fill(TL(px, py + 6, 8, 8), gameColor(views[i].game), 1, 4);
        text([NSString stringWithFormat:@"RUN %02d", i + 1], pixel(11), TEXT2, px + 16, py + 3, 0);
        text([NSString stringWithFormat:@"%s · %s", GAMES[views[i].game].name, botStarterName(views[i].starter)], sans(12, 500), TEXT3, px + 84, py + 2, 0);
        BOOL have = views[i].owned[n], spotted = views[i].seen[n];
        text(have ? @"caught" : spotted ? @"seen" : @"—", sans(13, 600), have ? GREEN : spotted ? AMBER : TEXT3, NSMaxX(d) - 20, py + 1, 2);
    }
    py += 16;
    bool games[2] = {false};
    for (int i = 0; i < count; i++) games[views[i].game] = true;
    for (int g = 0; g < 2 && py < NSMaxY(d) - 60; g++) {
        if (!games[g]) continue;
        NSArray<NSDictionary *> *where = [self homesOf:n game:g];
        caps([NSString stringWithFormat:@"Where · %s", GAMES[g].name], px, py, gameColor(g));
        py += 24;
        if (!where.count) { /* not wild: what to raise it from, if it comes that way */
            int from = 0, at = 0, into;
            for (int k = 1; k <= 151 && !from; k++)
                if ((at = frEvolution(self.rom, k, &into)) && into == n) from = k;
            char was[16] = "";
            if (from) frSpeciesName(self.rom, from, was);
            NSString *note = from ? [NSString stringWithFormat:@"Not wild: raise %s to Lv %d", was, at] : @"Not wild: a gift, a trade or a stone";
            text(fit(note, sans(13, 500), NSMaxX(d) - px - 20), sans(13, 500), BODY, px, py, 0);
            py += 30;
            continue;
        }
        for (NSUInteger k = 0; k < where.count && k < 7 && py < NSMaxY(d) - 30; k++, py += 22)
            text(fit(where[k][@"t"], sans(13, 500), NSMaxX(d) - px - 20), sans(13, 500), BODY, px, py, 0);
        if (where.count > 7) text([NSString stringWithFormat:@"+%lu more", (unsigned long)where.count - 7], sans(12, 500), TEXT3, px, py, 0), py += 22;
        py += 12;
    }
}

#pragma mark One run

- (void)drawRun:(RunView *)v {
    Bot *b = &v->bot;
    /* Header. */
    panel(TL(28, 20, 1544, 68));
    NSRect back = TL(44, 32, 98, 44);
    fill(back, RAISED, 1, 12);
    NSBezierPath *chevron = [NSBezierPath bezierPath];
    [chevron moveToPoint:NSMakePoint(64, 47)], [chevron lineToPoint:NSMakePoint(58, 54)], [chevron lineToPoint:NSMakePoint(64, 61)];
    chevron.lineWidth = 2.2, chevron.lineCapStyle = NSLineCapStyleRound, chevron.lineJoinStyle = NSLineJoinStyleRound;
    [hex(TEXT, 1) setStroke];
    [chevron stroke];
    text(@"Fleet", sans(14, 600), TEXT, 74, 45, 0);
    [self hit:back what:HIT_BACK arg:0];
    CGFloat x = 160 + text([NSString stringWithFormat:@"RUN %02d", v->index + 1], pixel(24), TEXT, 160, 39, 0) + 14;
    int species = v->state.partyCount ? v->state.party[0].speciesId : (int[]){1, 7, 4}[v->starter];
    drawIcon([self icon:species shadow:NO], TL(x, 38, 32, 32), 1);
    x += 42;
    NSString *name = v->state.partyCount ? @(v->state.party[0].species) : @(botStarterName(v->starter)).uppercaseString;
    CGFloat nw = text(name, sans(15, 700), TEXT, x, 36, 0);
    if (v->state.partyCount) nw += 6 + text([NSString stringWithFormat:@"Lv %d", v->state.party[0].level], sans(15, 500), TEXT2, x + nw + 6, 36, 0);
    CGFloat gw = text(@(GAMES[v->game].name), sans(12, 700), gameColor(v->game), x, 56, 0);
    NSString *line = [NSString stringWithFormat:@" · %s start · attempt %d · seed %06X", botStarterName(v->starter), v->attempt, v->seed & 0xFFFFFF];
    CGFloat lw = gw + text(line, sans(12, 500), TEXT3, x + gw, 56, 0);
    x += fmax(nw, lw) + 18;
    NSString *label;
    unsigned color;
    status(v, &label, &color);
    CGFloat sw = widthOf(label, pixel(11)) + 34;
    fill(TL(x, 42, sw, 26), color, 0.13, 8);
    fill(TL(x + 10, 51.5, 7, 7), color, 1, 3.5);
    text(label, pixel(11), color, x + 24, 47, 0);
    NSRect fresh = TL(1572 - 16 - 118, 32, 118, 44);
    edge(fresh, [NSColor colorWithWhite:1 alpha:0.12], 12, 1);
    text(@"New game", sans(14, 600), BODY, NSMidX(fresh), 45, 1);
    [self hit:fresh what:HIT_NEWGAME arg:v->index];
    [self drawControls:NSMinX(fresh) - 10 y:32 pauseLabel:paused ? @"Resume" : @"Pause"];

    /* Column one: the game (a subview), the goal, then encounters or the other side's team. */
    NSRect goal = TL(28, 600, 720, 176);
    panel(goal);
    caps(@"Goal", 50, 620, TEXT2);
    if (b->why[0]) {
        NSString *why = fit([@"Why: " stringByAppendingString:@(b->why)], sans(12, 500), 560);
        CGFloat ww = widthOf(why, sans(12, 500)) + 20;
        fill(TL(726 - ww, 615, ww, 24), AMBER, 0.12, 8);
        text(why, sans(12, 500), AMBER, 736 - ww, 619, 0);
    }
    NSString *goalText = @(b->goal);
    CGFloat size = 30;
    while (size > 18 && widthOf(goalText, sans(size, 700)) > 676) size -= 1;
    text(fit(goalText, sans(size, 700), 676), sans(size, 700), b->done && !b->blackedOut ? AMBER : TEXT, 50, 646 + (30 - size) / 2, 0);
    NSArray<NSString *> *stops = b->plan[0] ? [@(b->plan) componentsSeparatedByString:@" → "] : @[];
    CGFloat cx = 50;
    for (NSUInteger i = 0; i < stops.count; i++) {
        BOOL first = i == 0, last = i == stops.count - 1 && stops.count > 1;
        NSString *stop = fit(stops[i], sans(13, 600), 200);
        CGFloat w = widthOf(stop, sans(13, 600)) + 24;
        if (cx + w > 726) {
            text(@"…", sans(13, 600), TEXT3, cx, 698, 0);
            break;
        }
        NSRect chip = TL(cx, 692, w, 30);
        fill(chip, first ? CYAN : last ? FLAME : RAISED, first ? 0.12 : last ? 0.14 : 1, 9);
        if (first) edge(chip, hex(CYAN, 0.35), 9, 1);
        text(stop, sans(13, 600), first ? CYAN : last ? FLAME_TEXT : BODY, cx + 12, 698, 0);
        cx += w + 8;
        if (i + 1 < stops.count) {
            NSBezierPath *c = [NSBezierPath bezierPath];
            [c moveToPoint:NSMakePoint(cx, 702)], [c lineToPoint:NSMakePoint(cx + 5, 707)], [c lineToPoint:NSMakePoint(cx, 712)];
            c.lineWidth = 2, c.lineCapStyle = NSLineCapStyleRound;
            [hex(TEXT3, 1) setStroke];
            [c stroke];
            cx += 13;
        }
    }
    NSString *stats = [NSString stringWithFormat:@"frame %ld · %@ of game time%@", v->frames, hms(v->state.hours, v->state.minutes, v->state.seconds),
                                                 b->hasTarget ? [NSString stringWithFormat:@" · %d steps planned", b->pathLength] : @""];
    text(stats, mono(12), TEXT3, 50, 742, 0);

    if (v->battle.active && v->battle.trainer && v->enemyCount) [self drawTeam:v in:TL(28, 792, 720, 182)];
    else [self drawEncounters:v in:TL(28, 792, 720, 182)];

    /* Column two: the map or the battle, then the party. */
    if (v->battle.active) [self drawBattle:v in:TL(768, 104, 440, 566)];
    else [self drawMap:v in:TL(768, 104, 440, 566)];
    [self drawParty:v in:TL(768, 686, 440, 300)];

    /* Column three: what's left in reach, then the Pokédex. */
    [self drawFrontier:v in:TL(1228, 104, 344, 560)];
    [self drawCorner:v in:TL(1228, 680, 344, 350)];
}

- (void)drawEncounters:(RunView *)v in:(NSRect)r {
    int map = v->bot.huntMap >= 0 ? v->bot.huntMap : v->haveMap ? v->map.group << 8 | v->map.num : -1;
    FRWild wild[16];
    int n = map >= 0 ? frWild([self romFor:v], map >> 8, map & 255, FR_LAND, wild, 16) : 0;
    if (!n) {
        panel(TL(r.origin.x, r.origin.y, r.size.width, 76));
        caps(@"Encounters", NSMinX(r) + 22, NSMinY(r) + 18, TEXT2);
        text(@"No wild Pokémon here", sans(13, 500), TEXT3, NSMinX(r) + 22, NSMinY(r) + 44, 0);
        return;
    }
    for (int i = 1; i < n; i++) /* most common first */
        for (int j = i; j > 0 && wild[j].percent > wild[j - 1].percent; j--) {
            FRWild t = wild[j];
            wild[j] = wild[j - 1], wild[j - 1] = t;
        }
    int rows = n > 4 ? 2 : 1;
    NSRect p = TL(r.origin.x, r.origin.y, r.size.width, 70 + rows * 56);
    panel(p);
    char place[64];
    worldPretty(frMapLabel(self.rom, map >> 8, map & 255), place, sizeof place);
    caps([NSString stringWithFormat:@"Encounters · %s", place], NSMinX(r) + 22, NSMinY(r) + 18, TEXT2);
    text(@"odds per wild battle in the grass", sans(12, 500), TEXT3, NSMaxX(r) - 22, NSMinY(r) + 18, 2);
    CGFloat w = (r.size.width - 44 - 24) / 4;
    for (int i = 0; i < n && i < 8; i++) {
        int national = frNational(self.rom, wild[i].species);
        BOOL have = national > 0 && national <= 386 && v->owned[national];
        NSRect chip = TL(NSMinX(r) + 22 + i % 4 * (w + 8), NSMinY(r) + 48 + i / 4 * 56, w, 48);
        fill(chip, have ? 0x14161C : CYAN, have ? 1 : 0.10, 12);
        edge(chip, have ? [NSColor colorWithWhite:1 alpha:0.05] : hex(CYAN, 0.45), 12, 1);
        drawIcon([self icon:wild[i].species shadow:NO], TL(NSMinX(chip) + 6, NSMinY(chip) + 8, 32, 32), have ? 0.4 : 1);
        char name[16];
        frSpeciesName(self.rom, wild[i].species, name);
        text(fit(@(name), sans(13, 700), w - 50), sans(13, 700), have ? TEXT3 : TEXT, NSMinX(chip) + 44, NSMinY(chip) + 7, 0);
        NSString *odds = wild[i].minLevel == wild[i].maxLevel ? [NSString stringWithFormat:@"%d%% · Lv %d", wild[i].percent, wild[i].minLevel]
                                                               : [NSString stringWithFormat:@"%d%% · Lv %d–%d", wild[i].percent, wild[i].minLevel, wild[i].maxLevel];
        text(odds, sans(12, 600), have ? 0x5E6573 : CYAN, NSMinX(chip) + 44, NSMinY(chip) + 25, 0);
    }
}

- (void)drawTeam:(RunView *)v in:(NSRect)r {
    int rows = (v->enemyCount + 2) / 3;
    NSRect p = TL(r.origin.x, r.origin.y, r.size.width, 70 + rows * 62);
    panel(p);
    caps([NSString stringWithFormat:@"%s's team", v->foe], NSMinX(r) + 22, NSMinY(r) + 18, TEXT2);
    text(@"read from the game", sans(12, 500), TEXT3, NSMaxX(r) - 22, NSMinY(r) + 18, 2);
    CGFloat w = (r.size.width - 44 - 16) / 3;
    for (int i = 0; i < v->enemyCount; i++) {
        const FRMon *m = &v->enemy[i];
        BOOL fainted = !m->hp, active = !fainted && m->speciesId == v->battle.mon[1].species;
        NSRect t = TL(NSMinX(r) + 22 + i % 3 * (w + 8), NSMinY(r) + 48 + i / 3 * 62, w, 54);
        fill(t, active ? FLAME : 0x14161C, active ? 0.10 : 1, 12);
        edge(t, active ? hex(FLAME, 0.45) : [NSColor colorWithWhite:1 alpha:0.05], 12, 1);
        drawIcon([self icon:m->speciesId shadow:NO], TL(NSMinX(t) + 8, NSMinY(t) + 11, 32, 32), fainted ? 0.4 : 1);
        CGFloat nw = text(@(m->species), sans(14, 700), fainted ? TEXT3 : TEXT, NSMinX(t) + 48, NSMinY(t) + 9, 0);
        text([NSString stringWithFormat:@"Lv %d", m->level], sans(14, 500), TEXT3, NSMinX(t) + 54 + nw, NSMinY(t) + 9, 0);
        text(fainted ? @"Fainted" : active ? @"In battle now" : @"Still to come", sans(12, 500), fainted ? 0x5E6573 : active ? FLAME_TEXT : TEXT2, NSMinX(t) + 48, NSMinY(t) + 29, 0);
        if (fainted) tick(NSMaxX(t) - 30, NSMinY(t) + 17, 20, GREEN);
    }
}

- (void)drawMap:(RunView *)v in:(NSRect)r {
    panel(r);
    caps(@"What the bot sees", NSMinX(r) + 20, NSMinY(r) + 18, CYAN);
    if (!v->haveMap) {
        text(@"No map on screen (a menu or a scene)", sans(13, 500), TEXT3, NSMidX(r), NSMidY(r), 1);
        return;
    }
    FRMap *m = &v->map;
    char place[64];
    worldPretty(frMapLabel(self.rom, m->group, m->num), place, sizeof place);
    text([NSString stringWithFormat:@"%s · (%d, %d)", place, v->state.x, v->state.y], mono(12), TEXT2, NSMaxX(r) - 20, NSMinY(r) + 19, 2);
    CGFloat t = fmin(fmin(400.0 / m->width, 470.0 / m->height), 16);
    CGFloat ox = NSMidX(r) - t * m->width / 2, oy = NSMinY(r) + 50;
    NSRect (^tile)(int, int) = ^NSRect(int x, int y) { return TL(ox + x * t, oy + y * t, t, t); };
    fill(TL(ox, oy, t * m->width, t * m->height), 0x0B0D12, 1, 6);
    BOOL hasGrass = NO, hasWater = NO, hasTrigger = NO;
    for (int y = 0; y < m->height; y++)
        for (int x = 0; x < m->width; x++) {
            int i = y * m->width + x;
            if (m->wall[i]) continue;
            BOOL grass = m->behavior[i] == FR_GRASS, water = m->water[i];
            [hex(water ? 0x1D5A8F : grass ? 0x2A7A57 : 0x2A303D, 1) setFill];
            NSRectFill(tile(x, y));
            if (t >= 5) {
                [hex(water ? 0x1A5283 : grass ? 0x23684A : 0x252A36, 1) setFill];
                NSRectFill(NSInsetRect(tile(x, y), 1, 1));
            }
            hasGrass |= grass, hasWater |= water;
        }
    for (int i = 0; i < m->coordCount; i++)
        if (m->coords[i].active) fill(NSInsetRect(tile(m->coords[i].x, m->coords[i].y), t * 0.25, t * 0.25), AMBER, 0.45, 1), hasTrigger = YES;
    for (int i = 0; i < m->warpCount; i++) fill(NSInsetRect(tile(m->warps[i].x, m->warps[i].y), t * 0.15, t * 0.15), DOOR, 1, t * 0.15);
    for (int i = 0; i < m->liveCount; i++) {
        [hex(CYAN, 1) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(tile(m->live[i].x, m->live[i].y), t * 0.18, t * 0.18)] fill];
    }
    Bot *b = &v->bot;
    if (b->hasTarget && !b->done) {
        NSBezierPath *path = [NSBezierPath bezierPath];
        [path moveToPoint:NSMakePoint(NSMidX(tile(v->state.x, v->state.y)), NSMidY(tile(v->state.x, v->state.y)))];
        for (int i = 0; i < b->pathLength; i++) [path lineToPoint:NSMakePoint(NSMidX(tile(b->path[i][0], b->path[i][1])), NSMidY(tile(b->path[i][0], b->path[i][1])))];
        path.lineWidth = fmax(2, t * 0.24), path.lineCapStyle = NSLineCapStyleRound, path.lineJoinStyle = NSLineJoinStyleRound;
        [hex(FLAME, 1) setStroke];
        [path stroke];
        NSBezierPath *goalRing = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(tile(b->targetX, b->targetY), -t * 0.2, -t * 0.2)];
        goalRing.lineWidth = 2;
        [goalRing stroke];
    }
    [NSColor.whiteColor setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(tile(v->state.x, v->state.y), t * 0.12, t * 0.12)] fill];

    struct { unsigned color; NSString *name; BOOL shown, round; } keys[] = {
        {0x2A7A57, @"grass", hasGrass, NO}, {0x2A303D, @"floor", YES, NO}, {0x1D5A8F, @"water", hasWater, NO}, {DOOR, @"door", m->warpCount > 0, NO},
        {AMBER, @"scene", hasTrigger, NO}, {CYAN, @"person", m->liveCount > 0, YES}, {TEXT, @"you", YES, YES}, {FLAME, @"route", b->hasTarget, NO}};
    CGFloat lx = NSMinX(r) + 20, ly = NSMaxY(r) - 32;
    for (int i = 0; i < 8; i++) {
        if (!keys[i].shown) continue;
        fill(TL(lx, ly + 3, 10, 10), keys[i].color, 1, keys[i].round ? 5 : 3);
        lx += 16 + text(keys[i].name, sans(12, 500), TEXT2, lx + 16, ly, 0) + 12;
    }
}

- (void)drawBattler:(const FRBattler *)m side:(NSString *)side at:(CGFloat)y in:(NSRect)r {
    text(side, pixel(10), TEXT3, NSMinX(r) + 20, y, 0);
    drawIcon([self icon:m->species shadow:NO], TL(NSMinX(r) + 20, y + 16, 32, 32), 1);
    CGFloat nw = text(@(m->name[0] ? m->name : "?"), sans(19, 700), TEXT, NSMinX(r) + 60, y + 20, 0);
    text([NSString stringWithFormat:@"Lv %d", m->level], sans(14, 500), TEXT2, NSMinX(r) + 66 + nw, y + 25, 0);
    CGFloat tx = NSMaxX(r) - 20;
    for (int t = 1; t >= 0; t--) {
        if (t == 1 && m->types[1] == m->types[0]) continue;
        NSString *type = @(frTypeName(self.rom, m->types[t]));
        CGFloat w = widthOf(type, pixel(10)) + 18;
        fill(TL(tx - w, y + 22, w, 22), TRACK, 1, 7);
        text(type, pixel(10), SOFT, tx - w + 9, y + 26, 0);
        tx -= w + 6;
    }
    double f = m->maxHp ? (double)m->hp / m->maxHp : 0;
    bar(TL(NSMinX(r) + 20, y + 58, r.size.width - 40 - 64, 8), f, hpColor(f));
    text([NSString stringWithFormat:@"%d/%d", m->hp, m->maxHp], mono(12), TEXT2, NSMaxX(r) - 20, y + 54, 2);
}

- (void)drawBattle:(RunView *)v in:(NSRect)r {
    panel(r);
    FRBattle *bt = &v->battle;
    Bot *b = &v->bot;
    caps(@"What the bot sees", NSMinX(r) + 20, NSMinY(r) + 18, CYAN);
    NSString *phase = bt->outcome == 1 ? @"WON" : bt->outcome == 2 ? @"LOST" : bt->phase == FR_CHOOSE_ACTION ? @"CHOOSING WHAT TO DO"
                    : bt->phase == FR_CHOOSE_MOVE ? @"CHOOSING A MOVE" : bt->phase >= FR_LEARN_MOVE ? @"A NEW MOVE?" : @"WATCHING THE TURN";
    text(phase, pixel(11), bt->phase != FR_WATCHING || bt->outcome ? FLAME_TEXT : TEXT3, NSMaxX(r) - 20, NSMinY(r) + 19, 2);
    const FRBattler *me = &bt->mon[0], *foe = &bt->mon[1];
    [self drawBattler:foe side:bt->trainer ? [NSString stringWithFormat:@"FOE · %s", v->foe] : @"WILD" at:NSMinY(r) + 46 in:r];
    [self drawBattler:me side:@"YOURS" at:NSMinY(r) + 126 in:r];
    [[NSColor colorWithWhite:1 alpha:0.06] setFill];
    NSRectFill(TL(NSMinX(r) + 20, NSMinY(r) + 204, r.size.width - 40, 1));
    text(@"MOVES · EXPECTED DAMAGE", pixel(11), TEXT2, NSMinX(r) + 20, NSMinY(r) + 216, 0);
    int foeHp = foe->hp > 0 ? foe->hp : 1;
    for (int i = 0; i < 4; i++) {
        CGFloat y = NSMinY(r) + 240 + i * 54;
        NSRect row = TL(NSMinX(r) + 14, y, r.size.width - 28, 46);
        if (!me->moves[i]) {
            text(@"—", sans(14, 500), DIM, NSMinX(row) + 12, y + 13, 0);
            continue;
        }
        BOOL pick = i == b->bestMove;
        if (pick) fill(row, FLAME, 0.12, 12), edge(row, hex(FLAME, 0.45), 12, 1);
        text(@(me->moveNames[i]), sans(14, 700), pick ? TEXT : SOFT, NSMinX(row) + 12, y + 6, 0);
        NSString *detail = me->power[i] ? [NSString stringWithFormat:@"%s · power %d · PP %d", frTypeName(self.rom, me->moveType[i]), me->power[i], me->pp[i]]
                                        : [NSString stringWithFormat:@"%s · status · PP %d", frTypeName(self.rom, me->moveType[i]), me->pp[i]];
        text(detail, sans(11, 500), TEXT3, NSMinX(row) + 12, y + 25, 0);
        double damage = fmax(b->moveScore[i], 0), effect = frTypeEffect(self.rom, me->moveType[i], foe->types[0], foe->types[1]);
        bar(TL(NSMinX(row) + 170, y + 19, row.size.width - 170 - 116, 8), damage / foeHp, pick ? FLAME : DIM);
        NSString *tag = !me->power[i] ? @"" : effect >= 4 ? @"×4" : effect >= 2 ? @"×2" : effect == 0 ? @"×0" : effect <= 0.25 ? @"×¼" : effect < 1 ? @"×½" : @"";
        text(tag, pixel(11), effect > 1 ? GREEN : effect == 0 ? RED : AMBER, NSMaxX(row) - 104, y + 17, 0);
        text(damage > 0 ? [NSString stringWithFormat:@"~%.0f HP", damage] : me->power[i] ? @"0" : @"status", sans(13, 700), pick ? TEXT : SOFT, NSMaxX(row) - 12, y + 15, 2);
    }
    /* How the trade goes: the bot's best hit against the foe's, on average. */
    double mine = b->moveScore[b->bestMove] > 0 ? b->moveScore[b->bestMove] : 0, theirs = 0;
    int their = -1;
    for (int i = 0; i < 4; i++) {
        double d = foe->moves[i] ? botExpectedDamage(self.rom, foe, me, i) : 0;
        if (d > theirs) theirs = d, their = i;
    }
    CGFloat w = (r.size.width - 48) / 2, y = NSMaxY(r) - 108;
    NSRect left = TL(NSMinX(r) + 20, y, w, 88), right = TL(NSMinX(r) + 28 + w, y, w, 88);
    fill(left, RAISED, 1, 12), fill(right, RAISED, 1, 12);
    text(fit([NSString stringWithFormat:@"%s GOES DOWN IN", foe->name], pixel(10), w - 24), pixel(10), TEXT3, NSMinX(left) + 12, y + 12, 0);
    text(mine > 0 ? [NSString stringWithFormat:@"%d hit%s", (int)ceil(foe->hp / mine), (int)ceil(foe->hp / mine) == 1 ? "" : "s"] : @"—", sans(22, 700), FLAME_TEXT, NSMinX(left) + 12, y + 28, 0);
    if (mine > 0) text(fit([NSString stringWithFormat:@"of %s, ~%.0f each", me->moveNames[b->bestMove], mine], sans(12, 500), w - 24), sans(12, 500), TEXT2, NSMinX(left) + 12, y + 60, 0);
    text(fit([NSString stringWithFormat:@"%s LASTS", me->name], pixel(10), w - 24), pixel(10), TEXT3, NSMinX(right) + 12, y + 12, 0);
    text(theirs > 0 ? [NSString stringWithFormat:@"%d hit%s", (int)ceil(me->hp / theirs), (int)ceil(me->hp / theirs) == 1 ? "" : "s"] : @"—", sans(22, 700), GREEN, NSMinX(right) + 12, y + 28, 0);
    if (their >= 0) text(fit([NSString stringWithFormat:@"of %s, ~%.0f each", foe->moveNames[their], theirs], sans(12, 500), w - 24), sans(12, 500), TEXT2, NSMinX(right) + 12, y + 60, 0);
}

- (void)drawParty:(RunView *)v in:(NSRect)r {
    panel(r);
    caps(@"Party", NSMinX(r) + 20, NSMinY(r) + 18, TEXT2);
    NSNumberFormatter *nf = [NSNumberFormatter new];
    nf.numberStyle = NSNumberFormatterDecimalStyle;
    text([NSString stringWithFormat:@"₽%@ · %d Poké Ball%s", [nf stringFromNumber:@(v->money)], v->balls, v->balls == 1 ? "" : "s"], sans(12, 500), TEXT3, NSMaxX(r) - 20, NSMinY(r) + 19, 2);
    if (!v->state.partyCount) text(@"No Pokémon yet", sans(14, 500), TEXT3, NSMinX(r) + 20, NSMinY(r) + 56, 0);
    for (int i = 0; i < v->state.partyCount; i++) {
        const FRMon *m = &v->state.party[i];
        CGFloat y = NSMinY(r) + 48 + i * 40;
        drawIcon([self icon:m->speciesId shadow:NO], TL(NSMinX(r) + 18, y, 32, 32), 1);
        text(fit(@(m->species), sans(14, 700), 116), sans(14, 700), TEXT, NSMinX(r) + 58, y + 7, 0);
        text([NSString stringWithFormat:@"Lv %d", m->level], sans(13, 500), TEXT2, NSMinX(r) + 180, y + 8, 0);
        BOOL low = i == 0 && v->bot.lowPP;
        CGFloat barRight = NSMaxX(r) - 20 - 62 - (low ? 50 : 0);
        double f = m->maxHp ? (double)m->hp / m->maxHp : 0;
        bar(TL(NSMinX(r) + 228, y + 13, barRight - NSMinX(r) - 228, 6), f, hpColor(f));
        text([NSString stringWithFormat:@"%d/%d", m->hp, m->maxHp], mono(12), TEXT2, barRight + 58, y + 8, 2);
        if (low) {
            fill(TL(NSMaxX(r) - 20 - 44, y + 7, 44, 18), AMBER, 0.14, 6);
            text(@"PP", pixel(10), AMBER, NSMaxX(r) - 20 - 22, y + 10, 1);
        }
    }
}

- (void)drawFrontier:(RunView *)v in:(NSRect)r {
    panel(r);
    Frontier *fx = &v->frontier;
    caps(@"Frontier", NSMinX(r) + 20, NSMinY(r) + 18, TEXT2);
    text(@"Everything in reach right now", sans(13, 500), TEXT3, NSMinX(r) + 20, NSMinY(r) + 38, 0);
    if (!fx->count) {
        text(@"Mapping what's in reach…", sans(13, 500), TEXT3, NSMinX(r) + 20, NSMinY(r) + 76, 0);
    } else {
        CGFloat nw = text(@(fx->done).stringValue, sans(28, 700), fx->done == fx->count ? GREEN : TEXT, NSMinX(r) + 20, NSMinY(r) + 62, 0);
        CGFloat dw = text([NSString stringWithFormat:@" / %d", fx->count], sans(15, 500), TEXT2, NSMinX(r) + 20 + nw, NSMinY(r) + 74, 0);
        bar(TL(NSMinX(r) + 32 + nw + dw, NSMinY(r) + 81, r.size.width - 52 - nw - dw, 6), (double)fx->done / fx->count, fx->done == fx->count ? GREEN : FLAME);
    }
    /* Each kind's list, what's left first, sharing the room left above the story step. */
    CGFloat y = NSMinY(r) + 110, bottom = NSMaxY(r) - 18 - 64 - 12;
    int lines = (int)((bottom - y - 3 * 30) / 24), caps_[3] = {0};
    for (int give = 0, left = lines; left > 0 && give < 40; give++)
        for (int k = 0; k < 3 && left > 0; k++)
            if (caps_[k] < fx->kinds[k]) caps_[k]++, left--;
    NSString *names[] = {@"CATCH", @"TRAINERS", @"ITEMS"};
    for (int k = 0; k < 3; k++) {
        if (!fx->kinds[k]) continue;
        text(names[k], pixel(11), TEXT2, NSMinX(r) + 20, y, 0);
        text([NSString stringWithFormat:@"%d / %d", fx->kindsDone[k], fx->kinds[k]], pixel(11), TEXT2, NSMaxX(r) - 20, y, 2);
        y += 22;
        int shown = 0, more = 0;
        for (int i = 0; i < fx->count; i++) {
            FrontierItem *it = &fx->items[i];
            if (it->kind != k) continue;
            if (shown >= caps_[k] - (fx->kinds[k] > caps_[k] ? 1 : 0)) {
                more++;
                continue;
            }
            if (it->done) tick(NSMinX(r) + 18, y + 1, 20, GREEN);
            else circle(NSMinX(r) + 18, y + 1, 20, FLAME);
            NSString *note = k == FRONTIER_CATCH && !it->done ? [NSString stringWithFormat:@"%d%%", it->odds] : @"";
            CGFloat noteW = text(note, sans(12, 500), TEXT3, NSMaxX(r) - 20, y + 3, 2);
            text(fit(@(it->name), sans(13, 500), r.size.width - 70 - noteW), sans(13, 500), it->done ? TEXT3 : TEXT, NSMinX(r) + 46, y + 2, 0);
            y += 24, shown++;
        }
        if (more) text([NSString stringWithFormat:@"+%d more", more], sans(12, 500), TEXT3, NSMinX(r) + 46, y + 2, 0), y += 24;
        y += 8;
    }
    /* The story step the frontier leads up to. */
    NSRect step = TL(NSMinX(r) + 16, NSMaxY(r) - 18 - 64, r.size.width - 32, 64);
    Bot *b = &v->bot;
    BOOL won = b->done && !b->blackedOut, fighting = v->battle.active && !strncmp(v->foe, "LEADER", 6);
    const char *next = botStoryName(b->storyDone);
    NSString *gym = next ? @(next) : @"the Hall of Fame";
    NSString *title = won ? @"The story's done: Hall of Fame" : fighting ? [@"Story step: " stringByAppendingString:gym]
                    : [NSString stringWithFormat:@"Next (%d of %d): %@", b->storyDone + 1, botStoryCount(), gym];
    NSString *sub = won ? @"Every step there is, done" : fighting ? @"In battle now"
                  : b->activity == BOT_TRAIN ? [NSString stringWithFormat:@"Training first: Lv %d of %d", v->state.partyCount ? v->state.party[0].level : 0, b->trainTo]
                  : b->activity == BOT_GYM ? @"Heading there now" : @"Once everything in reach is done";
    if (won || fighting) {
        fill(step, won ? GREEN : FLAME, 0.10, 12);
        edge(step, hex(won ? GREEN : FLAME, 0.45), 12, 1);
    } else {
        NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(step, 0.5, 0.5) xRadius:12 yRadius:12];
        CGFloat dash[] = {5, 4};
        [p setLineDash:dash count:2 phase:0];
        [[NSColor colorWithWhite:1 alpha:0.16] setStroke];
        [p stroke];
    }
    if (won) tick(NSMinX(step) + 12, NSMinY(step) + 20, 24, GREEN);
    else { /* a padlock */
        unsigned c = fighting ? FLAME_TEXT : TEXT2;
        fill(TL(NSMinX(step) + 16, NSMinY(step) + 31, 16, 12), c, 1, 2.5);
        NSBezierPath *shackle = [NSBezierPath bezierPath];
        [shackle appendBezierPathWithArcWithCenter:NSMakePoint(NSMinX(step) + 24, NSMinY(step) + 29) radius:5 startAngle:180 endAngle:0 clockwise:NO];
        shackle.lineWidth = 2;
        [hex(c, 1) setStroke];
        [shackle stroke];
    }
    text(fit(title, sans(13, 700), step.size.width - 58), sans(13, 700), TEXT, NSMinX(step) + 46, NSMinY(step) + 14, 0);
    text(fit(sub, sans(12, 500), step.size.width - 58), sans(12, 500), won ? GREEN : fighting ? FLAME_TEXT : TEXT3, NSMinX(step) + 46, NSMinY(step) + 34, 0);
}

/* The slot's totals over every game, this game's badges (with the play time each came at), and what's in the bag. */
/* The bottom-right panel of a run up close: its stats or its Pokédex, by the tab picked. */
- (void)drawCorner:(RunView *)v in:(NSRect)r {
    panel(r);
    NSString *tabs[2] = {@"STATS", @"POKÉDEX"};
    CGFloat x = NSMinX(r) + 20;
    for (int t = 0; t < 2; t++) {
        CGFloat w = widthOf(tabs[t], pixel(12));
        text(tabs[t], pixel(12), t == cornerTab ? TEXT : TEXT3, x, NSMinY(r) + 18, 0);
        if (t == cornerTab) fill(TL(x, NSMinY(r) + 36, w, 2), FLAME, 1, 1);
        [self hit:TL(x - 6, NSMinY(r) + 10, w + 12, 32) what:HIT_TAB arg:t];
        x += w + 22;
    }
    if (cornerTab) [self drawDex:v in:r];
    else [self drawStats:v in:r];
}

- (void)drawStats:(RunView *)v in:(NSRect)r {
    const RunStats *t = &v->stats;
    text(@"all its games", sans(12, 500), TEXT3, NSMaxX(r) - 20, NSMinY(r) + 18, 2);
    struct { NSString *label, *value; unsigned color; } cells[9] = {
        {@"GAMES", @(t->games).stringValue, TEXT}, {@"BLACKOUTS", @(t->blackouts).stringValue, t->blackouts ? RED : TEXT}, {@"STUCK", @(t->stuck).stringValue, TEXT},
        {@"BATTLES", @(t->battles).stringValue, TEXT}, {@"WINS", @(t->wins).stringValue, GREEN}, {@"TRAINERS", @(t->trainerBattles).stringValue, TEXT},
        {@"CAUGHT", @(t->caught).stringValue, CYAN}, {@"EVOLVED", @(t->evolutions).stringValue, VIOLET}, {@"BEST DEX", @(t->bestDex).stringValue, CYAN}};
    CGFloat cw = (r.size.width - 40) / 3;
    for (int i = 0; i < 9; i++) {
        CGFloat x = NSMinX(r) + 20 + i % 3 * cw, y = NSMinY(r) + 58 + i / 3 * 40;
        text(cells[i].label, pixel(10), TEXT2, x, y, 0);
        text(cells[i].value, sans(15, 700), cells[i].color, x, y + 13, 0);
    }
    CGFloat by = NSMinY(r) + 190;
    text(@"BADGES", pixel(10), TEXT2, NSMinX(r) + 20, by + 2, 0);
    int have = __builtin_popcount(v->state.badges);
    for (int b = 0; b < 8; b++) { /* a diamond each, and when it came */
        CGFloat bx = NSMinX(r) + 96 + b * 30, cy = by + 7;
        NSBezierPath *d = [NSBezierPath bezierPath];
        [d moveToPoint:NSMakePoint(bx, cy - 5)], [d lineToPoint:NSMakePoint(bx + 5, cy)], [d lineToPoint:NSMakePoint(bx, cy + 5)], [d lineToPoint:NSMakePoint(bx - 5, cy)];
        [d closePath];
        [hex(b < have ? AMBER : 0x2A2E38, 1) setFill];
        [d fill];
        if (t->badgeAt[b]) text([NSString stringWithFormat:@"%d:%02d", t->badgeAt[b] / 3600, t->badgeAt[b] / 60 % 60], mono(9), TEXT3, bx, cy + 9, 1);
    }
    text([NSString stringWithFormat:@"₽%d · %d balls · %d healing items", v->money, v->balls, v->heals], sans(12, 500), TEXT2, NSMinX(r) + 20, NSMaxY(r) - 40, 0);
    NSString *last = t->lastBlackout[0] ? [@"Last blackout: " stringByAppendingString:@(t->lastBlackout)]
                   : t->blackouts ? @"Last blackout: before these stats were kept" : @"No blackouts yet in this slot";
    text(fit(last, sans(12, 500), r.size.width - 40), sans(12, 500), t->lastBlackout[0] ? RED : TEXT3, NSMinX(r) + 20, NSMaxY(r) - 22, 0);
}

- (void)drawDex:(RunView *)v in:(NSRect)r {
    CGFloat sw = text([NSString stringWithFormat:@" / 151 · %d seen", v->seenCount], sans(13, 500), TEXT2, NSMaxX(r) - 20, NSMinY(r) + 18, 2);
    text(@(v->ownedCount).stringValue, sans(20, 700), TEXT, NSMaxX(r) - 20 - sw, NSMinY(r) + 12, 2);
    CGFloat cell = (r.size.width - 40 - 12 * 2) / 13;
    for (int n = 1; n <= 151; n++) {
        NSRect c = TL(NSMinX(r) + 20 + (n - 1) % 13 * (cell + 2), NSMinY(r) + 50 + (n - 1) / 13 * (cell + 2), cell, cell);
        BOOL have = v->owned[n], spotted = v->seen[n];
        fill(c, have ? TRACK : 0x16181E, 1, 5);
        if (have || spotted) drawIcon([self icon:n shadow:!have], c, 1);
        else text([NSString stringWithFormat:@"%d", n], mono(7), DIM, NSMidX(c), NSMinY(c) + 6, 1);
    }
}
@end

#pragma mark Window

@interface Watch : NSObject <NSWindowDelegate, NSApplicationDelegate>
@end

@implementation Watch {
    NSWindow *window;
    AppView *view;
    NSTimer *timer;
    const char *snapshotPath;
    double snapshotAt, started;
    long ticks;
}

- (instancetype)initWithFleet:(Fleet *)fleet rom:(FR *)rom leafGreen:(FR *)leafGreen {
    if (!(self = [super init])) return nil;
    window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, WW, WH)
                                         styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable
                                           backing:NSBackingStoreBuffered
                                             defer:NO];
    window.title = @"FRLG AI";
    window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    window.backgroundColor = hex(GROUND, 1);
    window.delegate = self;
    view = [[AppView alloc] initWithFrame:NSMakeRect(0, 0, WW, WH)];
    view.fleet = fleet, view.rom = rom, view.leafGreen = leafGreen;
    __weak NSWindow *w = window;
    view.onTitle = ^(NSString *title) { w.title = title; };
    window.contentView = view;
    [view setUp];
    started = CACurrentMediaTime();
    snapshotPath = getenv("FR_SNAPSHOT"); /* for checking the window, without showing it: after FR_SNAPSHOT_SECONDS, save a
                                             picture and quit */
    if (!snapshotPath) {
        [window center];
        [window makeKeyAndOrderFront:nil];
        [window makeFirstResponder:view];
    }
    if (snapshotPath) {
        snapshotAt = atof(getenv("FR_SNAPSHOT_SECONDS") ?: "5");
        if (getenv("FR_SNAPSHOT_RUN")) [view openRun:atoi(getenv("FR_SNAPSHOT_RUN")) - 1];
        if (getenv("FR_SNAPSHOT_DEX")) [view openDex:atoi(getenv("FR_SNAPSHOT_DEX"))]; /* the Pokédex page (a species picked, or 0) */
        if (getenv("FR_SNAPSHOT_SPEED")) [view setSpeed:atoi(getenv("FR_SNAPSHOT_SPEED"))];
    }
    timer = [NSTimer timerWithTimeInterval:1 / 60.0 target:self selector:@selector(tick) userInfo:nil repeats:YES];
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
    return self;
}

- (void)tick { /* the games' pictures every tick, the rest of the window every sixth */
    if (ticks++ % 6) {
        [view refreshScreens];
        return;
    }
    [view refresh];
    if (snapshotPath && CACurrentMediaTime() - started > snapshotAt) {
        [view displayIfNeeded];
        NSBitmapImageRep *rep = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
        [view cacheDisplayInRect:view.bounds toBitmapImageRep:rep];
        [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(snapshotPath) atomically:YES];
        [NSApp terminate:nil];
    }
}

- (void)applicationWillTerminate:(NSNotification *)note { /* runs playing here save before the window goes */
    fleetStop(view.fleet);
}

- (void)windowWillClose:(NSNotification *)note {
    [timer invalidate];
    [NSApp terminate:nil];
}
@end

int frWatch(const char *roms[2], int runs, const char *from, const char *lessons, const char *remote, const char *socket) {
    @autoreleasepool {
        registerFonts();
        FR *fireRed = roms[0] ? frOpen(roms[0], GAMES[0].symbols) : NULL, *leafGreen = roms[1] ? frOpen(roms[1], GAMES[1].symbols) : NULL;
        if (!fireRed) {
            fprintf(stderr, "The window needs the FireRed ROM here, for names, icons and encounters\n");
            return 1;
        }
        Fleet *fleet = remote ? fleetConnect(remote, socket) : fleetOpen(runs, roms, from, lessons, "states/fleet");
        if (!fleet) {
            if (remote) fprintf(stderr, "Couldn't reach the runs on %s (is ./fr serve running there? try ./mini.sh status)\n", remote);
            else fprintf(stderr, "Couldn't start the runs\n");
            return 1;
        }
        NSApplication *app = NSApplication.sharedApplication;
        app.activationPolicy = NSApplicationActivationPolicyRegular;
        NSMenu *bar = [NSMenu new], *menu = [NSMenu new];
        [menu addItemWithTitle:@"Quit FRLG AI" action:@selector(terminate:) keyEquivalent:@"q"];
        [bar addItemWithTitle:@"" action:nil keyEquivalent:@""].submenu = menu;
        app.mainMenu = bar;
        Watch *watch = [[Watch alloc] initWithFleet:fleet rom:fireRed leafGreen:leafGreen];
        app.delegate = watch;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        if (!getenv("FR_SNAPSHOT")) [app activateIgnoringOtherApps:YES];
        else app.activationPolicy = NSApplicationActivationPolicyProhibited;
#pragma clang diagnostic pop
        [app run];
    }
    return 0;
}
