// watch.m: ./fr watch, the FRLG AI window, drawn after the "Broadcast" designs. Two pages in one window: the fleet
// (every run's game, lead, goal, Pokédex and badges at a glance, the Pokédex they've filled between them, and a feed of
// what's happening) and one run up close (its game; what it's doing now and why; what's around it: wild Pokémon, a
// trainer's team, the story, its training; what the bot sees: the battle as it reckons it, or its map; its party against
// the level cap; the next leader; its gyms and League). A third, the full Pokédex, opens from the fleet's. The badges'
// and trainers' pictures come from the ROM; everything else is drawn from the runs' snapshots (see fleet.h).
#import <Cocoa/Cocoa.h>
#import <CoreText/CoreText.h>
#import <QuartzCore/QuartzCore.h>
#include "fleet.h"
#include "watch.h"
#include "world.h"

static const CGFloat WW = 1440, WH = 1050; /* the window: the designs' width; a page taller than it scrolls */
enum : unsigned {
    GROUND = 0x0B0D12, PANEL = 0x12151C, CARD = 0x121418, LINE = 0x232836, CARD_LINE = 0x5A4A24, ROW_LINE = 0x1C2029, TRACK = 0x232836,
    TEXT = 0xE8ECF2, SOFT = 0xC9D1DC, MUTED = 0xA3A9B4, TEXT2 = 0x9AA4B2, TEXT3 = 0x7C8390, DIM = 0x5E6573, GHOST = 0x3A4152,
    ACCENT = 0xF26B3A, INK = 0x1A0E08, FLAME = 0xFF5A36, FLAME_TEXT = 0xFF7A5C, CYAN = 0x46C8FF, GREEN = 0x3DDC84, AMBER = 0xFFC23D,
    RED = 0xFF6B6B, PINK = 0xFF8A80, VIOLET = 0xB794FF, LILAC = 0xC9A8FF, DOOR = 0xFFB020, BLUE = 0x5AA9FF, SKY = 0x8CC4FF,
    GOLD = 0xF5C56A, GOLD_BG = 0x2A2210, OVER = 0xFF9A62, FIRERED = 0xFF6B5E, LEAFGREEN = 0x5FD18B
};
enum { HIT_RUN, HIT_BACK, HIT_SPEED, HIT_PAUSE, HIT_NEWGAME, HIT_DEX, HIT_SPECIES, HIT_DEX_TAB, HIT_FEED_TAB, HIT_LEADERS };
enum { PAGE_FLEET = -1, PAGE_DEX = -2 }; /* what `selected` holds when it isn't a run */

/* The gyms in badge order (the bot's order too), and the League. top: the leader's strongest Pokémon's level, which sets
   the level cap (+2); read from the ROM when it's there, these if not. */
static const struct { const char *name, *title, *picture, *city, *badge; int top; } LEADERS[8] = {
    {"BROCK", "Brock", "LeaderBrock", "Pewter", "Boulder", 14}, {"MISTY", "Misty", "LeaderMisty", "Cerulean", "Cascade", 21},
    {"LT. SURGE", "Lt. Surge", "LeaderLtSurge", "Vermilion", "Thunder", 24}, {"ERIKA", "Erika", "LeaderErika", "Celadon", "Rainbow", 29},
    {"KOGA", "Koga", "LeaderKoga", "Fuchsia", "Soul", 43}, {"SABRINA", "Sabrina", "LeaderSabrina", "Saffron", "Marsh", 43},
    {"BLAINE", "Blaine", "LeaderBlaine", "Cinnabar", "Volcano", 47}, {"GIOVANNI", "Giovanni", "LeaderGiovanni", "Viridian", "Earth", 50}};
static const struct { const char *name, *title, *picture, *role; } LEAGUE[5] = {
    {"LORELEI", "Lorelei", "EliteFourLorelei", "Elite Four · 1"}, {"BRUNO", "Bruno", "EliteFourBruno", "Elite Four · 2"},
    {"AGATHA", "Agatha", "EliteFourAgatha", "Elite Four · 3"}, {"LANCE", "Lance", "EliteFourLance", "Elite Four · 4"},
    {"CHAMPION", "the Champion", "ChampionRival", "Your rival"}};

#pragma mark Drawing helpers

static BOOL measuring; /* laying something out to learn its size: the helpers below draw nothing */

static NSColor *hex(unsigned h, CGFloat a) { return [NSColor colorWithSRGBRed:(h >> 16 & 255) / 255.0 green:(h >> 8 & 255) / 255.0 blue:(h & 255) / 255.0 alpha:a]; }
static NSRect TL(CGFloat x, CGFloat y, CGFloat w, CGFloat h) { return NSMakeRect(x, y, w, h); } /* top-left, in the flipped views */

/* The designs' three typefaces, bundled in fonts/: Silkscreen for labels, Space Grotesk and JetBrains Mono (both variable,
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
static NSFont *mono(CGFloat size) { return face(@"JetBrains Mono", size, 500); }

static NSDictionary *style(NSFont *f, NSColor *color, CGFloat kern) {
    return @{NSFontAttributeName: f, NSForegroundColorAttributeName: color, NSKernAttributeName: @(kern)};
}
static CGFloat widthOf(NSString *s, NSFont *f, CGFloat kern) { return [s sizeWithAttributes:style(f, NSColor.whiteColor, kern)].width; }
static CGFloat lineOf(NSFont *f) { return ceil(f.ascender - f.descender + f.leading); } /* CSS's line-height: normal */
static CGFloat baseOf(NSFont *f, CGFloat top) { return top + (lineOf(f) - f.ascender + f.descender) / 2 + f.ascender; } /* its baseline */

/* A line of text with its baseline at y; align 0 left, 1 center, 2 right. kern: CSS's letter-spacing. Returns its width. */
static CGFloat textAt(NSString *s, NSFont *f, NSColor *color, CGFloat kern, CGFloat x, CGFloat baseline, int align) {
    NSDictionary *a = style(f, color, kern);
    CGFloat w = [s sizeWithAttributes:a].width;
    if (!measuring) [s drawAtPoint:NSMakePoint(x - (align == 1 ? w / 2 : align == 2 ? w : 0), baseline - f.ascender) withAttributes:a];
    return w;
}
/* ...placed the way CSS places a line: the top of its line box at y. */
static CGFloat text(NSString *s, NSFont *f, unsigned color, CGFloat kern, CGFloat x, CGFloat y, int align) {
    return textAt(s, f, hex(color, 1), kern, x, baseOf(f, y), align);
}
static NSString *fit(NSString *s, NSFont *f, CGFloat kern, CGFloat width) {
    if (widthOf(s, f, kern) <= width) return s;
    while (s.length > 1 && widthOf([s stringByAppendingString:@"…"], f, kern) > width) s = [s substringToIndex:s.length - 1];
    return [s stringByAppendingString:@"…"];
}
/* Text wrapped to a width, its first line's box at y. Returns its height. */
static CGFloat wrap(NSString *s, NSFont *f, unsigned color, CGFloat x, CGFloat y, CGFloat w, int align) {
    NSMutableParagraphStyle *p = [NSMutableParagraphStyle new];
    p.minimumLineHeight = p.maximumLineHeight = lineOf(f);
    p.alignment = align == 1 ? NSTextAlignmentCenter : align == 2 ? NSTextAlignmentRight : NSTextAlignmentLeft;
    NSMutableDictionary *a = [style(f, hex(color, 1), 0) mutableCopy];
    a[NSParagraphStyleAttributeName] = p;
    CGFloat h = ceil([s boundingRectWithSize:NSMakeSize(w, 1e4) options:NSStringDrawingUsesLineFragmentOrigin attributes:a].size.height);
    if (!measuring) [s drawWithRect:TL(x, y, w, h) options:NSStringDrawingUsesLineFragmentOrigin attributes:a];
    return h;
}
static CGFloat wrapHeight(NSString *s, NSFont *f, CGFloat w) { /* ...without drawing it */
    BOOL was = measuring;
    measuring = YES;
    CGFloat h = wrap(s, f, 0, 0, 0, w, 0);
    measuring = was;
    return h;
}

static void fill(NSRect r, unsigned color, CGFloat alpha, CGFloat radius) {
    if (measuring) return;
    [hex(color, alpha) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius] fill];
}
static void edge(NSRect r, unsigned color, CGFloat alpha, CGFloat radius, CGFloat width) {
    if (measuring) return;
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, width / 2, width / 2) xRadius:radius yRadius:radius];
    p.lineWidth = width;
    [hex(color, alpha) setStroke];
    [p stroke];
}
static void box(NSRect r, unsigned color, CGFloat alpha, unsigned line, CGFloat lineAlpha, CGFloat radius) { /* filled, with a 1px border */
    fill(r, color, alpha, radius);
    edge(r, line, lineAlpha, radius, 1);
}
static void panel(NSRect r) { box(r, PANEL, 1, LINE, 1, 16); }
static void bar(NSRect r, double fraction, unsigned color) {
    fill(r, TRACK, 1, r.size.height / 2);
    if (fraction > 0) fill(TL(r.origin.x, r.origin.y, fmax(r.size.height, r.size.width * fmin(fraction, 1)), r.size.height), color, 1, r.size.height / 2);
}
static unsigned hpColor(double f) { return f > 0.5 ? GREEN : f > 0.2 ? AMBER : RED; }
static void dot(CGFloat x, CGFloat y, CGFloat size, unsigned color) { /* its box's top-left at x, y */
    if (measuring) return;
    [hex(color, 1) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:TL(x, y, size, size)] fill];
}
static void ring(CGFloat x, CGFloat y, CGFloat size, unsigned color, CGFloat width) {
    if (measuring) return;
    NSBezierPath *p = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(TL(x, y, size, size), width / 2, width / 2)];
    p.lineWidth = width;
    [hex(color, 1) setStroke];
    [p stroke];
}
static void stroke(NSBezierPath *p, unsigned color, CGFloat width) {
    if (measuring) return;
    p.lineWidth = width, p.lineCapStyle = NSLineCapStyleRound, p.lineJoinStyle = NSLineJoinStyleRound;
    [hex(color, 1) setStroke];
    [p stroke];
}
/* A chevron in a size x size box at x, y, the way the designs' icons draw it (a 24-unit grid): pointing right, down or left. */
static void chevron(CGFloat x, CGFloat y, CGFloat size, int way, unsigned color, CGFloat width) {
    CGFloat u = size / 24;
    NSBezierPath *p = [NSBezierPath bezierPath];
    if (way == 0) [p moveToPoint:NSMakePoint(x + 9 * u, y + 6 * u)], [p lineToPoint:NSMakePoint(x + 15 * u, y + 12 * u)], [p lineToPoint:NSMakePoint(x + 9 * u, y + 18 * u)];
    else if (way == 1) [p moveToPoint:NSMakePoint(x + 6 * u, y + 9 * u)], [p lineToPoint:NSMakePoint(x + 12 * u, y + 15 * u)], [p lineToPoint:NSMakePoint(x + 18 * u, y + 9 * u)];
    else [p moveToPoint:NSMakePoint(x + 15 * u, y + 5 * u)], [p lineToPoint:NSMakePoint(x + 8 * u, y + 12 * u)], [p lineToPoint:NSMakePoint(x + 15 * u, y + 19 * u)];
    stroke(p, color, width * u);
}
static void arrow(CGFloat x, CGFloat y, CGFloat size, unsigned color, CGFloat width) { /* → */
    CGFloat u = size / 24;
    NSBezierPath *p = [NSBezierPath bezierPath];
    [p moveToPoint:NSMakePoint(x + 5 * u, y + 12 * u)], [p lineToPoint:NSMakePoint(x + 19 * u, y + 12 * u)];
    [p moveToPoint:NSMakePoint(x + 14 * u, y + 6 * u)], [p lineToPoint:NSMakePoint(x + 20 * u, y + 12 * u)], [p lineToPoint:NSMakePoint(x + 14 * u, y + 18 * u)];
    stroke(p, color, width * u);
}
static void tick(CGFloat x, CGFloat y, CGFloat size, unsigned color) { /* a check mark, its box's top-left at x, y */
    NSBezierPath *p = [NSBezierPath bezierPath];
    [p moveToPoint:NSMakePoint(x + size * 0.21, y + size * 0.52)];
    [p lineToPoint:NSMakePoint(x + size * 0.40, y + size * 0.71)];
    [p lineToPoint:NSMakePoint(x + size * 0.79, y + size * 0.31)];
    stroke(p, color, 2.2);
}
static void drawIcon(NSImage *icon, NSRect r, CGFloat alpha) {
    if (icon && !measuring)
        [icon drawInRect:r fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:alpha respectFlipped:YES hints:@{NSImageHintInterpolation: @(NSImageInterpolationNone)}];
}
static NSImage *symbol(NSString *name, unsigned color) { /* an SF Symbol, in one color */
    NSImage *i = [NSImage imageWithSystemSymbolName:name accessibilityDescription:nil];
    if (@available(macOS 12, *)) i = [i imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPaletteColors:@[hex(color, 1)]]];
    return i;
}

static NSString *played(const FRState *s) { return [NSString stringWithFormat:@"%d:%02d", s->hours, s->minutes]; }
static NSString *number(long n) {
    static NSNumberFormatter *nf;
    if (!nf) nf = [NSNumberFormatter new], nf.numberStyle = NSNumberFormatterDecimalStyle, nf.locale = [NSLocale localeWithLocaleIdentifier:@"en_US"];
    return [nf stringFromNumber:@(n)];
}
static unsigned gameColor(int game) { return game ? LEAFGREEN : FIRERED; }
static int nextGym(int badges) { /* the first badge not yet had, 8 with all of them */
    int g = 0;
    while (g < 8 && badges >> g & 1) g++;
    return g;
}

/* A run's status, as a label and a color. card: as a fleet card says it (a trainer battle is "TRAINER" there). */
static void status(const RunView *v, BOOL card, NSString **label, unsigned *color) {
    const Bot *b = &v->bot;
    if (b->blackedOut) *label = @"BLACKED OUT", *color = RED;
    else if (v->ended) *label = @"DONE", *color = AMBER;
    else if (v->state.evolving) *label = @"EVOLVING", *color = VIOLET;
    else if (v->battle.active) {
        *color = FLAME;
        if (!strncmp(v->foe, "LEADER", 6)) *label = @"GYM BATTLE";
        else if (!strncmp(v->foe, "ELITE FOUR", 10)) *label = @"ELITE FOUR";
        else if (!strncmp(v->foe, "CHAMPION", 8)) *label = @"CHAMPION";
        else if (v->battle.trainer) *label = card ? @"TRAINER" : @"BATTLE";
        else if (b->activity == BOT_CATCHING) *label = @"CATCHING", *color = CYAN;
        else *label = @"WILD BATTLE";
    } else {
        static NSString *labels[] = {@"STORY", @"TRAVELING", @"HUNTING", @"TRAINING", @"HEALING", @"SHOPPING", @"TO THE GYM", @"BATTLE", @"CATCHING", @"CUTSCENE",
                                     @"EVOLVING", @"ITEM", @"TRAINER", @"TEAM", @"TRADING"};
        static const unsigned colors[] = {SOFT, BLUE, CYAN, AMBER, GREEN, GREEN, FLAME, FLAME, CYAN, SOFT, VIOLET, CYAN, FLAME, VIOLET, GOLD};
        int a = b->activity >= 0 && b->activity <= BOT_TRADE ? b->activity : BOT_TRAVEL;
        *label = labels[a], *color = colors[a];
    }
}

#pragma mark Pictures from the ROM

/* The BIOS's LZ77 (type 0x10), which most of the game's pictures and palettes are packed with. Returns the size unpacked. */
static int lz77(FR *fr, uint32_t a, uint8_t *out, int max) {
    if (!a || frRead(fr, a, 1) != 0x10) return 0;
    int size = frRead(fr, a + 1, 3), n = 0;
    a += 4;
    while (n < size && n < max) {
        int flags = frRead(fr, a++, 1);
        for (int k = 0; k < 8 && n < size && n < max; k++, flags <<= 1)
            if (flags & 0x80) { /* a run copied from back in what's out: 4 bits of length (+3), 12 of distance (+1) */
                int b0 = frRead(fr, a, 1), b1 = frRead(fr, a + 1, 1), length = (b0 >> 4) + 3, back = ((b0 & 15) << 8 | b1) + 1;
                a += 2;
                for (int i = 0; i < length && n < size && n < max; i++, n++) out[n] = n >= back ? out[n - back] : 0;
            } else
                out[n++] = frRead(fr, a++, 1);
    }
    return n;
}

/* A 16-color BGR555 palette (packed or not) as R, G, B, A bytes; color 0 is see-through. */
static void palette16(FR *fr, uint32_t a, bool packed, uint32_t out[16]) {
    uint8_t raw[32] = {0};
    if (packed) lz77(fr, a, raw, 32);
    else for (int i = 0; i < 32; i++) raw[i] = frRead(fr, a + i, 1);
    for (int c = 0; c < 16; c++) {
        int bgr = raw[2 * c] | raw[2 * c + 1] << 8, r = bgr & 31, g = bgr >> 5 & 31, b = bgr >> 10 & 31;
        out[c] = c ? (r * 255 / 31) | (g * 255 / 31) << 8 | (b * 255 / 31) << 16 | 0xFFu << 24 : 0;
    }
}

/* R, G, B, A bytes (alpha all or nothing) as an image; white: every visible pixel white instead, for silhouettes. */
static NSImage *picture(const uint32_t *pixels, int w, int h, BOOL white) {
    uint32_t *copy = malloc(w * h * 4);
    for (int i = 0; i < w * h; i++) copy[i] = white && pixels[i] ? 0xFFFFFFFF : pixels[i];
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, w * 4, cs, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    memcpy(CGBitmapContextGetData(c), copy, w * h * 4); /* alpha is all or nothing, so already premultiplied */
    CGImageRef image = CGBitmapContextCreateImage(c);
    NSImage *out = [[NSImage alloc] initWithCGImage:image size:NSMakeSize(w, h)];
    CGImageRelease(image);
    CGContextRelease(c);
    CGColorSpaceRelease(cs);
    free(copy);
    return out;
}

/* 4bpp 8 x 8 tiles (32 bytes each, the low nibble the left pixel), laid out row by row, wTiles across. */
static NSImage *tiled(const uint8_t *data, int wTiles, int hTiles, const uint32_t colors[16]) {
    int w = wTiles * 8, h = hTiles * 8;
    uint32_t *pixels = calloc(w * h, 4);
    for (int t = 0; t < wTiles * hTiles; t++)
        for (int i = 0; i < 32; i++) {
            int pair = data[32 * t + i], x = t % wTiles * 8 + i % 4 * 2, y = t / wTiles * 8 + i / 4;
            pixels[y * w + x] = colors[pair & 15], pixels[y * w + x + 1] = colors[pair >> 4];
        }
    NSImage *image = picture(pixels, w, h, NO);
    free(pixels);
    return image;
}

/* A trainer's picture, 64 x 64, by the name the game's data gives it (gTrainerFrontPic_LeaderBrock: "LeaderBrock"). */
static NSImage *trainerPicture(FR *fr, const char *name) {
    char sym[64];
    uint8_t data[2048];
    uint32_t colors[16];
    snprintf(sym, sizeof sym, "gTrainerFrontPic_%s", name);
    if (lz77(fr, frSym(fr, sym), data, sizeof data) < (int)sizeof data) return nil;
    snprintf(sym, sizeof sym, "gTrainerPalette_%s", name);
    palette16(fr, frSym(fr, sym), true, colors);
    return tiled(data, 8, 8, colors);
}

/* A Kanto badge, 16 x 16, as the Trainer Card shows it: the sheet is 16 tiles across and 2 down, badge b's four tiles at
   2b and 2b + 1 over 16 + 2b and 17 + 2b. */
static NSImage *badgePicture(FR *fr, int b) {
    uint8_t sheet[32 * 32], four[4 * 32];
    uint32_t colors[16];
    if (lz77(fr, frSym(fr, "sKantoTrainerCardBadges_Gfx"), sheet, sizeof sheet) < 32 * 32) return nil;
    palette16(fr, frSym(fr, "sKantoTrainerCardBadges_Pal"), false, colors);
    int at[4] = {2 * b, 2 * b + 1, 16 + 2 * b, 17 + 2 * b};
    for (int k = 0; k < 4; k++) memcpy(four + 32 * k, sheet + 32 * at[k], 32);
    return tiled(four, 2, 2, colors);
}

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
        NSFont *f = pixel(13);
        CGFloat w = widthOf(self.runLabel, f, 2.5) + 24, h = lineOf(f) + 12;
        fill(TL(12, 12, w, h), 0x0E1014, 0.9, 9);
        text(self.runLabel, f, TEXT, 2.5, 24, 18, 0);
    }
    if (self.status) {
        NSFont *f = pixel(12);
        CGFloat w = widthOf(self.status, f, 2) + 40, h = lineOf(pixel(13)) + 12, x = r.size.width - 12 - w;
        fill(TL(x, 12, w, h), 0x0E1014, 0.9, 9);
        dot(x + 12, 12 + h / 2 - 4, 8, self.statusColor);
        text(self.status, f, self.statusColor, 2, x + 28, 12 + (h - lineOf(f)) / 2, 0);
    }
    if (self.blackedOut) {
        text(@"BLACKED OUT", pixel(22), PINK, 3, r.size.width / 2, r.size.height / 2 - 26, 1);
        text(@"A new game starts in a moment", sans(14, 500), TEXT2, 0, r.size.width / 2, r.size.height / 2 + 6, 1);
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

/* The fleet's cards, three across like the design (450 wide), each a 3:2 screen over its lead, goal and Pokédex. */
static CGFloat cardWidth(void) { return (1392 - 40) / 3.0; }
static CGFloat cardHeight(void) { return 1.5 + 12 + (cardWidth() - 27) * 2 / 3 + 12 + 48 + 12 + lineOf(sans(16, 400)) + 12 + lineOf(pixel(20)) + 16 + 1.5; }
static NSRect cardRect(int i) { return TL(24 + i % 3 * (cardWidth() + 20), 120 + i / 3 * (cardHeight() + 20), cardWidth(), cardHeight()); }
static NSRect screenRect(int i) {
    NSRect c = cardRect(i);
    return TL(NSMinX(c) + 13.5, NSMinY(c) + 13.5, c.size.width - 27, (c.size.width - 27) * 2 / 3);
}
static const NSRect BIG = {{25, 115}, {562, 375}}; /* a run up close: its screen, inside a 1px border */

/* A line of the feed: one event, or several folded into one (a run's stall reports in a row; a catch that's an evolution). */
typedef struct {
    int kind, run, species, into, count, badge;
    double at, since;
    NSString *text, *sub;
    BOOL fresh; /* new to the fleet, or (an evolution) new to the run */
} FeedLine;

@interface AppView : NSView
@property (nonatomic) Fleet *fleet;
@property (nonatomic) FR *rom;      /* FireRed's, for what both games share (names, icons, types, pictures) */
@property (nonatomic) FR *leafGreen; /* for what differs: the wild Pokémon */
@property (nonatomic, copy) void (^onTitle)(NSString *title);
- (void)setUp;
- (void)refresh;
- (void)refreshScreens;
- (void)openRun:(int)run;
- (void)openDex:(int)species;
- (void)setSpeed:(int)speed;
- (void)openLeaders;
- (int)runShowing:(NSString *)label only:(int)only;
- (BOOL)settled;
@end

@implementation AppView {
    RunView *views;
    int count, selected, speed; /* selected: the run shown up close, or a PAGE_ */
    int dexPick;                /* the Pokédex page: the species picked to read about, 0 for none */
    int dexFilter, feedFilter;  /* the fleet's Pokédex: all, caught, missing; its feed: all, catches, badges, trouble */
    BOOL leadersOpen;           /* a run up close: its gyms and League spread out */
    NSMutableArray<NSDictionary *> *homes[2][152]; /* where each lives, by game, worked out the first time it's asked */
    BOOL paused;
    NSMutableArray<GameView *> *screens;
    GameView *big;
    NSMutableDictionary<NSNumber *, NSImage *> *icons, *shadows;
    NSMutableDictionary<NSString *, NSImage *> *pictures;
    NSMutableDictionary<NSString *, NSNumber *> *speciesByName;
    NSImage *badges[8];
    int gymTop[8], leagueStep; /* leagueStep: the story's step for Lorelei, the League's first */
    struct { NSRect r; int what, arg; } hits[256];
    int hitCount;
    FleetEvent feed[FLEET_FEED];
    int feedCount;
    CGFloat pageHeight;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }

- (void)setUp {
    count = fleetCount(self.fleet);
    views = calloc(count, sizeof *views);
    selected = count == 1 ? 0 : PAGE_FLEET;
    speed = fleetSpeedNow(self.fleet, &paused);
    icons = [NSMutableDictionary new], shadows = [NSMutableDictionary new], pictures = [NSMutableDictionary new];
    for (int b = 0; b < 8; b++) badges[b] = badgePicture(self.rom, b);
    /* each leader's strongest Pokémon, from their teams in the ROM */
    for (int g = 0; g < 8; g++) gymTop[g] = LEADERS[g].top;
    bool found[8] = {false};
    for (int id = 1; id < 743; id++) {
        char name[32], want[40];
        frTrainerName(self.rom, id, name);
        for (int g = 0; g < 8; g++) {
            snprintf(want, sizeof want, "LEADER %s", LEADERS[g].name);
            if (found[g] || strcmp(name, want)) continue;
            int species[6], levels[6], n = frTrainerParty(self.rom, id, species, levels), top = 0;
            for (int k = 0; k < n; k++) top = levels[k] > top ? levels[k] : top;
            if (top) gymTop[g] = top, found[g] = true;
        }
    }
    leagueStep = -1;
    for (int i = 0; i < botStoryCount(); i++)
        if (!strcmp(botStoryName(i), "Elite Four · Lorelei")) leagueStep = i;
    screens = [NSMutableArray new];
    for (int i = 0; i < count; i++) {
        GameView *g = [[GameView alloc] initWithRadius:12 chips:YES];
        g.chips.runLabel = [NSString stringWithFormat:@"RUN %02d", i + 1];
        [screens addObject:g];
        [self addSubview:g];
    }
    big = [[GameView alloc] initWithRadius:15 chips:NO];
    big.frame = BIG;
    [self addSubview:big];
    [self refresh];
}

- (FR *)romFor:(const RunView *)v { return v->game && self.leafGreen ? self.leafGreen : self.rom; }

- (NSImage *)icon:(int)species shadow:(BOOL)shadow { /* its party icon; shadow: a white silhouette, drawn faint */
    if (species <= 0 || species >= 440) return nil;
    NSImage *i = (shadow ? shadows : icons)[@(species)];
    if (i) return i;
    uint32_t pixels[32 * 32];
    if (!frMonIcon(self.rom, species, 0, pixels)) return nil;
    icons[@(species)] = picture(pixels, 32, 32, NO);
    shadows[@(species)] = picture(pixels, 32, 32, YES);
    return (shadow ? shadows : icons)[@(species)];
}

- (NSImage *)trainer:(const char *)name {
    NSString *key = @(name);
    if (!pictures[key]) pictures[key] = trainerPicture(self.rom, name) ?: (id)NSNull.null;
    return pictures[key] == (id)NSNull.null ? nil : pictures[key];
}

- (int)speciesNamed:(NSString *)name {
    if (!speciesByName) {
        speciesByName = [NSMutableDictionary new];
        for (int s = 1; s < 412; s++) {
            char n[13];
            frSpeciesName(self.rom, s, n);
            if (n[0] && !speciesByName[@(n)]) speciesByName[@(n)] = @(s);
        }
    }
    return speciesByName[name].intValue;
}

/* The bot's last foe ("RIVAL TERRY's VENUSAUR Lv 40", "wild ZUBAT Lv 8"): who, which species, its level. */
static void splitFoe(NSString *foe, NSString **trainer, NSString **species, int *level) {
    NSRange lv = [foe rangeOfString:@" Lv " options:NSBackwardsSearch];
    *level = lv.location != NSNotFound ? [foe substringFromIndex:NSMaxRange(lv)].intValue : 0;
    NSString *who = lv.location != NSNotFound ? [foe substringToIndex:lv.location] : foe;
    NSRange of = [who rangeOfString:@"'s " options:NSBackwardsSearch];
    if (of.location != NSNotFound) *trainer = [who substringToIndex:of.location], *species = [who substringFromIndex:NSMaxRange(of)];
    else *trainer = nil, *species = [who hasPrefix:@"wild "] ? [who substringFromIndex:5] : who;
}

- (void)refresh {
    fleetFocus(self.fleet, selected >= 0 ? selected : -1);
    for (int i = 0; i < count; i++) fleetView(self.fleet, i, &views[i]);
    feedCount = fleetFeed(self.fleet, feed, FLEET_FEED);
    for (int i = 0; i < count; i++) {
        GameView *g = screens[i];
        g.hidden = selected != PAGE_FLEET;
        if (g.hidden) continue;
        g.frame = screenRect(i);
        NSString *label;
        unsigned color;
        status(&views[i], YES, &label, &color);
        if (![g.chips.status isEqualToString:label] || g.chips.statusColor != color || g.chips.blackedOut != views[i].bot.blackedOut) {
            g.chips.status = label, g.chips.statusColor = color, g.chips.blackedOut = views[i].bot.blackedOut;
            g.chips.needsDisplay = YES;
        }
        if (g.dim != views[i].bot.blackedOut) g.dim = views[i].bot.blackedOut, g.needsDisplay = YES;
    }
    big.hidden = selected < 0 || views[selected].bot.blackedOut;
    [self refreshScreens];
    /* the page's height, laid out without drawing, so the window scrolls just far enough */
    double began = CACurrentMediaTime();
    measuring = YES;
    pageHeight = [self drawPage] + 24;
    measuring = NO;
    if (getenv("FR_PROFILE")) { /* how long laying a page out takes, every couple of seconds */
        static double total, since;
        static int layouts;
        total += CACurrentMediaTime() - began, layouts++;
        if (CACurrentMediaTime() - since > 2) {
            fprintf(stderr, "window: %d layouts, %.1f ms each\n", layouts, total / layouts * 1000);
            total = 0, layouts = 0, since = CACurrentMediaTime();
        }
    }
    CGFloat h = fmax(pageHeight, self.enclosingScrollView ? self.enclosingScrollView.contentSize.height : WH);
    if (fabs(self.frame.size.height - h) > 0.5) [self setFrameSize:NSMakeSize(WW, h)];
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

- (void)show:(int)page { /* a page, from its top */
    selected = page;
    big.frames = -1;
    [self refresh];
    [self scrollPoint:NSZeroPoint];
}

- (void)openRun:(int)run { [self show:run]; }
- (void)openDex:(int)species {
    dexPick = species;
    [self show:PAGE_DEX];
}
- (void)openLeaders {
    leadersOpen = YES;
    [self refresh];
}

- (BOOL)settled { /* the open run has what it needs to be pictured: walking, its map has come */
    const RunView *v = selected >= 0 ? &views[selected] : NULL;
    return !v || v->battle.active || v->state.evolving || v->bot.blackedOut || v->state.locked || v->haveMap;
}

/* A run whose status says that (the open one first), -1 if none: catching in a battle, evolving on screen. */
- (int)runShowing:(NSString *)label only:(int)only {
    for (int i = -1; i < count; i++) {
        int r = i < 0 ? selected : i;
        if (r < 0 || (only >= 0 && r != only)) continue;
        const RunView *v = &views[r];
        NSString *now;
        unsigned color;
        status(v, NO, &now, &color);
        if (![now isEqualToString:label] || ([now isEqualToString:@"CATCHING"] && !v->battle.active) || ([now isEqualToString:@"EVOLVING"] && !v->state.evolving)) continue;
        return r;
    }
    return -1;
}

- (void)hit:(NSRect)r what:(int)what arg:(int)arg {
    if (!measuring && hitCount < 256) hits[hitCount].r = r, hits[hitCount].what = what, hits[hitCount++].arg = arg;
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
        int what = hits[i].what, arg = hits[i].arg;
        if (what == HIT_RUN) return [self show:arg];
        if (what == HIT_BACK) return [self show:PAGE_FLEET];
        if (what == HIT_DEX) return [self show:PAGE_DEX];
        if (what == HIT_SPECIES) dexPick = arg;
        else if (what == HIT_DEX_TAB) dexFilter = arg;
        else if (what == HIT_FEED_TAB) feedFilter = arg;
        else if (what == HIT_LEADERS) leadersOpen = !leadersOpen;
        else if (what == HIT_SPEED) [self setSpeed:arg];
        else if (what == HIT_PAUSE) [self togglePause];
        else if (what == HIT_NEWGAME) fleetNewGame(self.fleet, arg);
        [self refresh];
        return;
    }
}

- (void)keyDown:(NSEvent *)e {
    NSString *k = e.charactersIgnoringModifiers;
    unichar c = k.length ? [k characterAtIndex:0] : 0;
    if (c == ' ') [self togglePause];
    else if (c >= '1' && c <= '4') [self setSpeed:(int[]){1, 2, 4, 0}[c - '1']];
    else if (c == 27) return [self show:PAGE_FLEET];
    else if (c == 'd') return [self show:selected == PAGE_DEX ? PAGE_FLEET : PAGE_DEX];
    else if (c == NSRightArrowFunctionKey && selected >= 0) return [self show:(selected + 1) % count];
    else if (c == NSLeftArrowFunctionKey && selected >= 0) return [self show:(selected + count - 1) % count];
    else return [super keyDown:e];
    [self refresh];
}

- (void)drawRect:(NSRect)dirty {
    double began = CACurrentMediaTime();
    hitCount = 0;
    [hex(GROUND, 1) setFill];
    NSRectFill(self.bounds);
    [self drawPage];
    if (!fleetConnected(self.fleet)) { /* the Mac playing the runs went quiet: say so over everything */
        NSString *note = [NSString stringWithFormat:@"Lost the connection to %s · reconnecting…", fleetHost(self.fleet) ?: "the runs"];
        CGFloat w = widthOf(note, sans(14, 600), 0) + 40, y = NSMinY(self.visibleRect) + 104;
        fill(TL(WW / 2 - w / 2, y, w, 40), RED, 0.95, 12);
        text(note, sans(14, 600), GROUND, 0, WW / 2, y + (40 - lineOf(sans(14, 600))) / 2, 1);
    }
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

- (CGFloat)drawPage { /* returns where it ends */
    if (selected == PAGE_FLEET) return [self drawFleet];
    if (selected == PAGE_DEX) return [self drawPokedex];
    return [self drawRun:&views[selected]];
}

/* A panel sized to what's drawn in it (padding 18 by 20, as in the designs): `content` gets the inside's left, top and
   width, and returns where it ended. Returns the panel's bottom. */
- (CGFloat)panelAt:(CGFloat)x y:(CGFloat)y width:(CGFloat)w content:(CGFloat (^)(CGFloat x, CGFloat y, CGFloat w))content {
    BOOL was = measuring;
    measuring = YES;
    CGFloat end = content(x + 21, y + 19, w - 42);
    measuring = was;
    NSRect r = TL(x, y, w, end - y + 19);
    panel(r);
    content(x + 21, y + 19, w - 42);
    return NSMaxY(r);
}

/* Speed buttons and Pause, ending at x = right, the row's top at y (44 high); gap: between the two. Returns where they
   start. */
- (CGFloat)drawControls:(CGFloat)right y:(CGFloat)y gap:(CGFloat)gap pause:(NSString *)label {
    NSFont *f = sans(15, 700), *p = pixel(13);
    CGFloat pw = widthOf(label, f, 0) + 36;
    NSRect pause = TL(right - pw, y, pw, 44);
    fill(pause, TEXT, 1, 10);
    text(label, f, GROUND, 0, NSMidX(pause), y + (44 - lineOf(f)) / 2, 1);
    [self hit:pause what:HIT_PAUSE arg:0];
    CGFloat widths[] = {48, 48, 48, 52}, gw = 8 + 48 * 3 + 52;
    NSRect group = TL(NSMinX(pause) - gap - gw, y - 1, gw, 46);
    box(group, GROUND, 1, LINE, 1, 10);
    NSString *labels[] = {@"1×", @"2×", @"4×", @"MAX"};
    int speeds[] = {1, 2, 4, 0};
    CGFloat x = NSMinX(group) + 4;
    for (int i = 0; i < 4; i++) {
        NSRect b = TL(x, y + 3, widths[i], 38);
        BOOL on = speed == speeds[i];
        if (on) fill(b, ACCENT, 1, 8);
        text(labels[i], p, on ? INK : TEXT2, 1, NSMidX(b) + 0.5, y + 3 + (38 - lineOf(p)) / 2, 1);
        [self hit:b what:HIT_SPEED arg:speeds[i]];
        x += widths[i];
    }
    return NSMinX(group);
}

/* A row of tabs in a well (the fleet's Pokédex): returns its width; right-aligned at x. */
- (CGFloat)drawTabs:(NSArray<NSString *> *)labels on:(int)on right:(CGFloat)right y:(CGFloat)y what:(int)what {
    NSFont *f = pixel(12);
    CGFloat w = 8;
    for (NSString *l in labels) w += widthOf(l, f, 1.5) + 24 + 2;
    w -= 2;
    NSRect well = TL(right - w, y, w, 44);
    box(well, GROUND, 1, LINE, 1, 10);
    CGFloat x = NSMinX(well) + 4;
    for (NSUInteger i = 0; i < labels.count; i++) {
        CGFloat bw = widthOf(labels[i], f, 1.5) + 24;
        NSRect b = TL(x, y + 4, bw, 36);
        if ((int)i == on) fill(b, ACCENT, 1, 8);
        text(labels[i], f, (int)i == on ? INK : TEXT2, 1.5, NSMidX(b) + 0.75, y + 4 + (36 - lineOf(f)) / 2, 1);
        [self hit:b what:what arg:(int)i];
        x += bw + 2;
    }
    return w;
}

#pragma mark Fleet

- (CGFloat)drawFleet {
    /* Header: the name, four numbers, the controls. */
    NSRect h = TL(24, 24, 1392, 76);
    panel(h);
    fill(TL(43, 42, 40, 40), ACCENT, 1, 10);
    if (!measuring) { /* a Poké Ball, as the design's mark draws it */
        CGFloat u = 22 / 24.0, ox = 52, oy = 51;
        NSBezierPath *p = [NSBezierPath bezierPathWithOvalInRect:TL(ox + 3 * u, oy + 3 * u, 18 * u, 18 * u)];
        [p appendBezierPathWithOvalInRect:TL(ox + 9 * u, oy + 9 * u, 6 * u, 6 * u)];
        [p moveToPoint:NSMakePoint(ox + 3 * u, oy + 12 * u)], [p lineToPoint:NSMakePoint(ox + 9 * u, oy + 12 * u)];
        [p moveToPoint:NSMakePoint(ox + 15 * u, oy + 12 * u)], [p lineToPoint:NSMakePoint(ox + 21 * u, oy + 12 * u)];
        stroke(p, INK, 2 * u);
    }
    NSFont *title = pixel(20), *sub = sans(13, 400);
    CGFloat ty = 40 + (44 - lineOf(title) - 2 - lineOf(sub)) / 2;
    text(@"FRLG AI", title, TEXT, 3, 95, ty, 0);
    static NSString *host;
    if (!host) {
        host = fleetHost(self.fleet) ? @(fleetHost(self.fleet)) : NSHost.currentHost.localizedName ?: @"this Mac";
        if ([host hasSuffix:@".local"]) host = [host substringToIndex:host.length - 6];
    }
    text([NSString stringWithFormat:@"%d run%s live on %@", count, count == 1 ? "" : "s", host], sub, TEXT2, 0, 95, ty + lineOf(title) + 2, 0);

    int live = 0, best = 0, bestRun = -1, most = 0, mostRun = -1, blackouts = 0;
    for (int i = 0; i < count; i++) {
        live += !views[i].ended;
        int dex = 0;
        for (int n = 1; n <= 151; n++) dex += views[i].owned[n];
        if (dex > best) best = dex, bestRun = i;
        int b = __builtin_popcount(views[i].state.badges);
        if (b > most) most = b, mostRun = i;
        blackouts += views[i].stats.blackouts;
    }
    CGFloat x = [self drawControls:1397 y:40 gap:10 pause:paused ? @"Resume all" : @"Pause all"] - 24;
    struct { NSString *label, *value, *note; unsigned color; } chips[4] = {
        {@"LIVE", @(live).stringValue, [NSString stringWithFormat:@"of %d", count], LEAFGREEN},
        {@"BEST DEX", @(best).stringValue, bestRun >= 0 ? [NSString stringWithFormat:@"run %02d", bestRun + 1] : @"none yet", BLUE},
        {@"BADGES", @(most).stringValue, mostRun >= 0 ? [NSString stringWithFormat:@"run %02d", mostRun + 1] : @"none yet", 0xF5B544},
        {@"BLACKOUTS", @(blackouts).stringValue, @"all games", FIRERED}};
    NSFont *cl = pixel(11), *cv = pixel(18), *cn = sans(12, 400);
    CGFloat ch = lineOf(cv) + 18, cy = 40 + (44 - ch) / 2, base = baseOf(cv, cy + 9);
    for (int i = 3; i >= 0; i--) {
        CGFloat lw = widthOf(chips[i].label, cl, 1.5), vw = widthOf(chips[i].value, cv, 1), nw = widthOf(chips[i].note, cn, 0), w = 26 + lw + 8 + vw + 8 + nw;
        x -= w;
        box(TL(x, cy, w, ch), GROUND, 1, LINE, 1, 10);
        textAt(chips[i].label, cl, hex(TEXT2, 1), 1.5, x + 13, base, 0);
        textAt(chips[i].value, cv, hex(chips[i].color, 1), 1, x + 13 + lw + 8, base, 0);
        textAt(chips[i].note, cn, hex(TEXT2, 1), 0, x + 13 + lw + 8 + vw + 8, base, 0);
        x -= 8;
    }

    /* The cards: each run's screen (a subview) over its lead, game and attempt, goal, Pokédex and badges. */
    for (int i = 0; i < count; i++) [self drawCard:&views[i] at:cardRect(i)];

    /* The Pokédex they've filled between them, and the feed, side by side and as tall as each other. */
    CGFloat y = NSMaxY(cardRect(count - 1)) + 20;
    CGFloat dexW = 827.2, feedX = 24 + dexW + 20, feedW = 1392 - dexW - 20;
    BOOL was = measuring;
    measuring = YES;
    CGFloat dexBottom = [self drawFleetDex:TL(24, y, dexW, 0)], feedBottom = [self drawFeed:TL(feedX, y, feedW, 0)];
    measuring = was;
    CGFloat bottom = fmax(dexBottom, feedBottom);
    [self drawFleetDex:TL(24, y, dexW, bottom - y)];
    [self drawFeed:TL(feedX, y, feedW, bottom - y)];
    return bottom;
}

- (void)drawCard:(RunView *)v at:(NSRect)card {
    box(card, CARD, 1, v->bot.blackedOut ? 0x4A2226 : CARD_LINE, 1, 18);
    edge(card, v->bot.blackedOut ? 0x4A2226 : CARD_LINE, 1, 18, 1.5);
    [self hit:card what:HIT_RUN arg:v->index];
    CGFloat ix = NSMinX(card) + 13.5, iw = card.size.width - 27, ry = NSMinY(card) + 13.5 + iw * 2 / 3 + 12;
    int species = v->state.partyCount ? v->state.party[0].speciesId : (int[]){1, 7, 4}[v->starter];
    drawIcon([self icon:species shadow:NO], TL(ix - 6, ry - 8, 64, 64), 1);
    NSFont *nf = pixel(19), *sf = sans(14, 400), *tf = mono(15);
    CGFloat ty = ry + (48 - lineOf(nf) - 3 - lineOf(sf)) / 2;
    NSString *name = v->state.partyCount ? [@(v->state.party[0].species) stringByAppendingString:@" "] : @(botStarterName(v->starter)).uppercaseString;
    CGFloat tw = widthOf(played(&v->state), tf, 0);
    CGFloat nw = text(fit(name, nf, 1, iw - 64 - tw - 20), nf, TEXT, 1, ix + 64, ty, 0);
    if (v->state.partyCount) text([NSString stringWithFormat:@"Lv%d", v->state.party[0].level], nf, TEXT2, 1, ix + 64 + nw, ty, 0);
    CGFloat gw = text(@(GAMES[v->game].name), sans(14, 600), gameColor(v->game), 0, ix + 64, ty + lineOf(nf) + 3, 0);
    text(fit([NSString stringWithFormat:@" · %s start · attempt %d", botStarterName(v->starter), v->attempt], sf, 0, iw - 64 - gw - tw - 16), sf, TEXT2, 0, ix + 64 + gw,
         ty + lineOf(nf) + 3, 0);
    text(played(&v->state), tf, SOFT, 0, ix + iw - 2, ry + (48 - lineOf(tf)) / 2, 2);
    CGFloat gy = ry + 48 + 12;
    text(fit(@(v->bot.goal), sans(16, 400), 0, iw - 8), sans(16, 400), TEXT, 0, ix + 4, gy, 0);
    CGFloat dy = gy + lineOf(sans(16, 400)) + 12, dh = lineOf(pixel(20)), x = ix + 4;
    int dex = 0;
    for (int n = 1; n <= 151; n++) dex += v->owned[n];
    x += text(@"DEX", pixel(12), TEXT2, 2, x, dy + (dh - lineOf(pixel(12))) / 2, 0) + 12;
    x += text(@(dex).stringValue, pixel(20), TEXT, 1, x, dy, 0) + 12;
    CGFloat bx = ix + iw - 4 - (8 * 22 + 7 * 2);
    bar(TL(x, dy + dh / 2 - 2.5, fmax(40, bx - 12 - x), 5), dex / 151.0, BLUE);
    for (int b = 0; b < 8; b++) drawIcon(badges[b], TL(bx + b * 24, dy + dh / 2 - 11, 22, 22), v->state.badges >> b & 1 ? 1 : 0.18);
}

- (CGFloat)drawFleetDex:(NSRect)r {
    if (r.size.height > 0) panel(r);
    CGFloat x = NSMinX(r) + 21, y = NSMinY(r) + 19, w = r.size.width - 42;
    int owners[152] = {0}, caught = 0, seen = 0;
    for (int n = 1; n <= 151; n++) {
        bool spotted = false;
        for (int i = 0; i < count; i++) owners[n] += views[i].owned[n], spotted |= views[i].seen[n];
        caught += owners[n] > 0, seen += spotted || owners[n];
    }
    /* header: the title, the filter, the way to the full Pokédex */
    text(@"FLEET POKÉDEX", pixel(13), TEXT2, 2, x, y + (44 - lineOf(pixel(13))) / 2, 0);
    NSFont *lf = sans(14, 600);
    CGFloat lw = widthOf(@"Full Pokédex", lf, 0), ly = y + (44 - lineOf(lf)) / 2;
    text(@"Full Pokédex", lf, ACCENT, 0, x + w - lw, ly, 0);
    fill(TL(x + w - lw, baseOf(lf, ly) + 2, lw, 1), ACCENT, 1, 0);
    [self hit:TL(x + w - lw - 6, y, lw + 12, 44) what:HIT_DEX arg:0];
    [self drawTabs:@[@"ALL 151", [NSString stringWithFormat:@"CAUGHT %d", caught], [NSString stringWithFormat:@"MISSING %d", 151 - caught]] on:dexFilter
             right:x + w - lw - 16 y:y what:HIT_DEX_TAB];
    y += 44 + 16;
    /* how far they've got: caught, seen, and a bar of both */
    NSFont *digits = pixel(44), *of = sans(15, 400);
    CGFloat base = y + digits.ascender * 44 / lineOf(digits) + 2;
    CGFloat cw = textAt(@(caught).stringValue, digits, hex(TEXT, 1), 1, x, base, 0);
    CGFloat ow = textAt([NSString stringWithFormat:@"of 151 caught · %d seen", seen], of, hex(TEXT2, 1), 0, x + cw + 10, base, 0);
    CGFloat bx = x + cw + 10 + ow + 28, bw = x + w - bx, legend = lineOf(sans(12, 400)), by = y + 44 - legend - 6 - 10;
    if (!measuring) {
        [NSGraphicsContext saveGraphicsState];
        [[NSBezierPath bezierPathWithRoundedRect:TL(bx, by, bw, 10) xRadius:5 yRadius:5] addClip];
        CGFloat c = (bw - 4) * caught / 151, s = (bw - 4) * (seen - caught) / 151;
        fill(TL(bx, by, c, 10), BLUE, 1, 0);
        fill(TL(bx + c + 2, by, s, 10), 0x2B4A6B, 1, 0);
        fill(TL(bx + c + s + 4, by, bw - c - s - 4, 10), TRACK, 1, 0);
        [NSGraphicsContext restoreGraphicsState];
    }
    NSFont *lg = sans(12, 400);
    CGFloat lx = bx;
    struct { NSString *what; int n; unsigned color; } keys[3] = {{@"caught", caught, BLUE}, {@"seen", seen - caught, 0x4D7AA8}, {@"not seen", 151 - seen, GHOST}};
    for (int k = 0; k < 3; k++) {
        lx += text(@"■", lg, keys[k].color, 0, lx, by + 16, 0);
        lx += text([NSString stringWithFormat:@" %@ %d", keys[k].what, keys[k].n], lg, TEXT2, 0, lx, by + 16, 0) + 16;
    }
    y += 44 + 16;
    /* the grid: caught by anyone in color, seen as a faint silhouette, the rest fainter */
    int cols = (int)((w + 2) / 40);
    CGFloat cell = (w - (cols - 1) * 2) / cols;
    int k = 0;
    for (int n = 1; n <= 151; n++) {
        if ((dexFilter == 1 && !owners[n]) || (dexFilter == 2 && owners[n])) continue;
        bool spotted = false;
        for (int i = 0; i < count; i++) spotted |= views[i].seen[n];
        NSRect c = TL(x + k % cols * (cell + 2), y + k / cols * 40, cell, 36);
        drawIcon([self icon:n shadow:!owners[n]], TL(NSMidX(c) - 16, NSMinY(c) + 2, 32, 32), owners[n] ? 1 : spotted ? 0.2 : 0.07);
        k++;
    }
    return r.size.height > 0 ? NSMaxY(r) : y + (k + cols - 1) / cols * 40 - 4 + 19;
}

/* The feed as lines: stall reports from one run in a row fold into one, as does an evolution's catch into the evolution,
   and a new game's two events into one. */
- (int)feedLines:(FeedLine *)out max:(int)max {
    int n = 0, last[FLEET_MAX];
    for (int r = 0; r < FLEET_MAX; r++) last[r] = -1;
    BOOL blackoutSeen[FLEET_MAX] = {NO};
    for (int i = 0; i < feedCount && n < max; i++) {
        const FleetEvent *e = &feed[i];
        int run = e->run >= 0 && e->run < FLEET_MAX ? e->run : 0;
        NSString *t = @(e->text);
        if (e->kind == EVENT_STUCK && last[run] >= 0 && out[last[run]].kind == EVENT_STUCK) {
            out[last[run]].count++, out[last[run]].since = e->at;
            continue;
        }
        if (e->kind == EVENT_NEWGAME && !e->species && last[run] >= 0 && out[last[run]].kind == EVENT_NEWGAME && !out[last[run]].sub) {
            out[last[run]].sub = [t hasPrefix:@"New "] ? [t substringFromIndex:4] : t;
            continue;
        }
        if (e->kind == EVENT_CAUGHT) { /* the catch an evolution makes, folded into it */
            BOOL folded = NO;
            for (int j = i + 1; j < feedCount && !folded; j++) {
                const FleetEvent *x = &feed[j];
                int into = 0;
                if (x->run == e->run && x->kind == EVENT_EVOLVE && e->at - x->at < 600 && frEvolution(self.rom, x->species, &into) && into == e->species) folded = YES;
            }
            if (folded) continue;
        }
        FeedLine *l = &out[n];
        *l = (FeedLine){e->kind, run, e->species, 0, 1, 0, e->at, e->at, t, nil, NO};
        if (e->kind == EVENT_EVOLVE) {
            frEvolution(self.rom, e->species, &l->into);
            for (int j = i - 1; j >= 0; j--) /* its catch, newer in the feed */
                if (feed[j].run == e->run && feed[j].kind == EVENT_CAUGHT && feed[j].species == l->into) l->fresh = YES;
        }
        if (e->kind == EVENT_CAUGHT) {
            int owners = 0;
            for (int r = 0; r < count; r++) owners += views[r].owned[e->species > 0 && e->species <= 386 ? e->species : 0];
            l->fresh = owners == 1 && run < count && views[run].owned[e->species];
        }
        if (e->kind == EVENT_BADGE) l->badge = [t hasPrefix:@"Earned badge "] ? [t substringFromIndex:13].intValue : 1;
        if (e->kind == EVENT_BLACKOUT && !blackoutSeen[run]) { /* the run's latest: who and where, from its stats */
            blackoutSeen[run] = YES;
            if (run < count && views[run].stats.lastBlackout[0]) l->sub = @(views[run].stats.lastBlackout);
        }
        last[run] = n++;
    }
    return n;
}

static int feedGroup(int kind) { /* the feed's tabs: catches, badges, trouble */
    return kind == EVENT_BADGE ? 2 : kind == EVENT_BLACKOUT || kind == EVENT_STUCK || kind == EVENT_LESSON ? 3 : 1;
}

- (CGFloat)drawFeed:(NSRect)r {
    if (r.size.height > 0) panel(r);
    CGFloat x = NSMinX(r) + 21, y = NSMinY(r) + 19, w = r.size.width - 42;
    NSFont *tf = pixel(13);
    text(@"LIVE FEED", tf, TEXT2, 2, x, y, 0);
    NSFont *lf = sans(12, 400);
    CGFloat lw = widthOf(@"live", lf, 0);
    text(@"live", lf, LEAFGREEN, 0, x + w - lw, y + (lineOf(tf) - lineOf(lf)) / 2, 0);
    dot(x + w - lw - 13, y + lineOf(tf) / 2 - 3.5, 7, LEAFGREEN);
    y += lineOf(tf) + 14;
    static FeedLine lines[FLEET_FEED];
    int n = [self feedLines:lines max:FLEET_FEED], counts[4] = {n, 0, 0, 0};
    for (int i = 0; i < n; i++) counts[feedGroup(lines[i].kind)]++;
    NSString *tabs[4] = {@"ALL", @"CATCHES", @"BADGES", @"TROUBLE"};
    NSFont *bf = pixel(11);
    CGFloat bx = x;
    for (int t = 0; t < 4; t++) {
        NSString *c = @(counts[t]).stringValue;
        CGFloat bw = 22 + widthOf(tabs[t], bf, 1.5) + 6 + widthOf(c, bf, 1.5);
        NSRect b = TL(bx, y, bw, 38);
        box(b, t == feedFilter ? 0x1A1F2A : PANEL, 1, t == feedFilter ? ACCENT : LINE, 1, 9);
        CGFloat ty = y + (38 - lineOf(bf)) / 2;
        CGFloat lw2 = text(tabs[t], bf, t == feedFilter ? TEXT : TEXT2, 1.5, bx + 11, ty, 0);
        text(c, bf, TEXT2, 1.5, bx + 11 + lw2 + 6, ty, 0);
        [self hit:b what:HIT_FEED_TAB arg:t];
        bx += bw + 4;
    }
    y += 38 + 14;
    if (!n) {
        text(@"Catches, badges and blackouts show up here.", sans(13, 400), TEXT3, 0, x, y, 0);
        return y + 40;
    }
    CGFloat end = y + 640; /* the list's room, as the design gives it */
    static NSDateFormatter *clock;
    if (!clock) clock = [NSDateFormatter new], clock.dateFormat = @"H:mm";
    for (int i = 0; i < n; i++) {
        FeedLine *l = &lines[i];
        if (feedFilter && feedGroup(l->kind) != feedFilter) continue;
        CGFloat h = [self drawFeedLine:l x:x y:y w:w clock:clock measure:YES];
        if (y + h > end) break;
        [self drawFeedLine:l x:x y:y w:w clock:clock measure:NO];
        y += h + 6;
    }
    return r.size.height > 0 ? NSMaxY(r) : y - 6 + 19;
}

/* One line of the feed, its top at y; returns its height. */
- (CGFloat)drawFeedLine:(FeedLine *)l x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w clock:(NSDateFormatter *)clock measure:(BOOL)measure {
    static NSString *badgeNames[8] = {@"BOULDER", @"CASCADE", @"THUNDER", @"RAINBOW", @"SOUL", @"MARSH", @"VOLCANO", @"EARTH"};
    char name[13] = "", into[13] = "";
    frSpeciesName(self.rom, l->species, name);
    if (l->into) frSpeciesName(self.rom, l->into, into);
    NSString *head = @"", *rest = @"", *sub = l->sub;
    unsigned headColor = TEXT, bg = GROUND, line = ROW_LINE, iconBg = 0;
    int pic = 0, icon = l->species; /* pic: 1 a mon, 2 an evolution, 3 a badge, 4 an icon */
    NSString *sym = nil;
    if (l->kind == EVENT_CAUGHT) head = @(name), rest = [NSString stringWithFormat:@"caught · #%03d", l->species], pic = 1;
    else if (l->kind == EVENT_NEWGAME) {
        head = @"NEW GAME", pic = l->species ? 1 : 0;
        rest = l->species ? [@"picked " stringByAppendingString:@(name)] : [l->text hasPrefix:@"New "] ? [l->text substringFromIndex:4] : l->text;
    } else if (l->kind == EVENT_EVOLVE) {
        head = @(name), rest = l->into ? [@"evolved into " stringByAppendingString:@(into)] : @"is evolving", pic = l->into ? 2 : 1;
        if (l->fresh) sub = @"New to this run's Pokédex";
    } else if (l->kind == EVENT_BADGE) {
        int b = l->badge >= 1 && l->badge <= 8 ? l->badge - 1 : 0;
        head = [badgeNames[b] stringByAppendingString:@" BADGE"], rest = [NSString stringWithFormat:@"beat %s", LEADERS[b].title];
        sub = [NSString stringWithFormat:@"Badge %d of 8", b + 1], headColor = GOLD, bg = 0x17150E, line = 0x4A3F22, pic = 3;
    } else if (l->kind == EVENT_BLACKOUT) {
        head = @"BLACKED OUT", headColor = PINK, bg = 0x1D1112, line = 0x4A2226, rest = @"starting over";
        if (sub) { /* "RIVAL TERRY's VENUSAUR Lv 40 on Silph Co · 7F" */
            NSRange on = [sub rangeOfString:@" on " options:NSBackwardsSearch];
            NSString *foe = on.location != NSNotFound ? [sub substringToIndex:on.location] : sub, *trainer, *species;
            int level;
            splitFoe(foe, &trainer, &species, &level);
            rest = [@"to " stringByAppendingString:foe];
            sub = on.location != NSNotFound ? [[sub substringFromIndex:NSMaxRange(on)] stringByAppendingString:@" · starting over"] : @"starting over";
            icon = [self speciesNamed:species], pic = icon ? 1 : 0;
        }
    } else if (l->kind == EVENT_LESSON) head = @"LESSON", rest = l->text, headColor = LILAC, pic = 4, iconBg = 0x1E1830, sym = @"lightbulb";
    else if (l->kind == EVENT_RECORD) head = @"RECORD", rest = l->text, headColor = GOLD, pic = 4, iconBg = GOLD_BG, sym = @"trophy.fill";
    else if (l->kind == EVENT_TRADE) { /* "Traded with run 4: KADABRA came back as ALAKAZAM, +2 in the Pokédex" */
        NSRange colon = [l->text rangeOfString:@": "];
        head = [l->text containsString:@" failed: "] ? @"TRADE FAILED" : @"TRADED", headColor = GOLD, rest = colon.location != NSNotFound ? [l->text substringFromIndex:NSMaxRange(colon)] : l->text;
        sub = colon.location != NSNotFound ? [l->text substringToIndex:colon.location] : nil;
        pic = l->species ? 1 : 4, iconBg = GOLD_BG, sym = @"arrow.left.arrow.right";
    }
    else if (l->kind == EVENT_STUCK) {
        NSString *why = [l->text hasPrefix:@"Stuck, repairing: "] ? [l->text substringFromIndex:18] : l->text;
        head = l->count > 1 ? [NSString stringWithFormat:@"STUCK ×%d", l->count] : @"STUCK";
        rest = l->count > 1 ? [NSString stringWithFormat:@"since %@, repairing", [clock stringFromDate:[NSDate dateWithTimeIntervalSince1970:l->since]]] : @"repairing";
        sub = why, headColor = GOLD, bg = 0x16140E, line = 0x3A3220, pic = 4, iconBg = GOLD_BG, sym = @"wrench.adjustable";
    }
    NSFont *hf = pixel(13), *rf = sans(14, 400), *sf = sans(12, 400), *tf = mono(12), *nf = pixel(10);
    CGFloat textH = lineOf(rf) + (sub ? 2 + lineOf(sf) : 0), col1 = lineOf(tf) + 4 + lineOf(nf), picH = pic == 3 ? 44 : 32;
    CGFloat h = 22 + fmax(textH, fmax(col1, picH));
    if (measure) return h;
    box(TL(x, y, w, h), bg, 1, line, 1, 12);
    CGFloat cy = y + h / 2, ix = x + 11;
    NSString *when = l->at > 1e9 ? [clock stringFromDate:[NSDate dateWithTimeIntervalSince1970:l->at]] : @"";
    text(when, tf, TEXT2, 0, ix, cy - col1 / 2, 0);
    text([NSString stringWithFormat:@"RUN %02d", l->run + 1], nf, l->run < count ? gameColor(views[l->run].game) : TEXT2, 1, ix, cy - col1 / 2 + lineOf(tf) + 4, 0);
    ix += 56 + 12;
    CGFloat pw = 40;
    if (pic == 1) drawIcon([self icon:icon shadow:NO], TL(ix + 4, cy - 16, 32, 32), 1);
    else if (pic == 2) {
        drawIcon([self icon:l->species shadow:NO], TL(ix, cy - 16, 32, 32), 0.55);
        arrow(ix + 33, cy - 6, 12, VIOLET, 3);
        drawIcon([self icon:l->into shadow:NO], TL(ix + 46, cy - 16, 32, 32), 1);
        pw = 78;
    } else if (pic == 3) {
        int b = l->badge >= 1 && l->badge <= 8 ? l->badge - 1 : 0;
        drawIcon([self trainer:LEADERS[b].picture], TL(ix - 10, cy - 32, 64, 64), 1);
        drawIcon(badges[b], TL(ix + 50, cy - 16, 32, 32), 1);
        pw = 82;
    } else if (pic == 4) {
        fill(TL(ix + 4, cy - 16, 32, 32), iconBg, 1, 9);
        drawIcon(symbol(sym, headColor == GOLD ? 0xF5B544 : 0xB48CFF), TL(ix + 11, cy - 9, 18, 18), 1);
    }
    ix += pw + 12;
    CGFloat chipW = l->fresh && l->kind == EVENT_CAUGHT ? widthOf(@"NEW TO FLEET", pixel(9), 1) + 14 : 0, tw = x + w - 11 - ix - (chipW ? chipW + 12 : 0);
    CGFloat ty = cy - textH / 2, base = baseOf(rf, ty);
    CGFloat hw = textAt(fit(head, hf, 0.5, tw), hf, hex(headColor, 1), 0.5, ix, base, 0);
    textAt(fit([@" " stringByAppendingString:rest], rf, 0, tw - hw), rf, hex(TEXT, 1), 0, ix + hw, base, 0);
    if (sub) text(fit(sub, sf, 0, tw), sf, TEXT2, 0, ix, ty + lineOf(rf) + 2, 0);
    if (chipW) {
        NSFont *cf = pixel(9);
        NSRect chip = TL(x + w - 11 - chipW, cy - (lineOf(cf) + 8) / 2, chipW, lineOf(cf) + 8);
        fill(chip, GOLD_BG, 1, 6);
        text(@"NEW TO FLEET", cf, GOLD, 1, NSMinX(chip) + 7, NSMinY(chip) + 4, 0);
    }
    return h;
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
                            [homes[g][wild[i].species] addObject:@{@"t": [NSString stringWithFormat:@"%@ · %s %d%%", @(place), ways[way], wild[i].percent], @"p": @(wild[i].percent)}];
                }
            }
        for (int k = 1; k <= 151; k++) [homes[g][k] sortUsingDescriptors:@[[NSSortDescriptor sortDescriptorWithKey:@"p" ascending:NO]]];
    }
    return n >= 1 && n <= 151 ? (NSArray *)homes[g][n] : @[];
}

/* The back button the run and Pokédex pages share, at the header's left. Returns its right edge. */
- (CGFloat)drawBack {
    NSFont *f = sans(14, 600);
    CGFloat w = 14 + 16 + 6 + widthOf(@"Fleet", f, 0) + 14;
    NSRect back = TL(41, 38, w, 44);
    box(back, GROUND, 1, LINE, 1, 10);
    chevron(55, 52, 16, 2, TEXT, 2.4);
    text(@"Fleet", f, TEXT, 0, 77, 38 + (44 - lineOf(f)) / 2, 0);
    [self hit:back what:HIT_BACK arg:0];
    return NSMaxX(back);
}

- (CGFloat)drawPokedex {
    /* Header: back, the title, how far the fleet has got between them, and each run's count. */
    panel(TL(24, 24, 1392, 72));
    CGFloat x = [self drawBack] + 18;
    x += text(@"FLEET POKÉDEX", pixel(22), TEXT, 3, x, 38 + (44 - lineOf(pixel(22))) / 2, 0) + 20;
    int owners[152] = {0}, caught = 0, seen = 0;
    for (int n = 1; n <= 151; n++) {
        bool spotted = false;
        for (int i = 0; i < count; i++) owners[n] += views[i].owned[n], spotted |= views[i].seen[n];
        caught += owners[n] > 0, seen += spotted || owners[n];
    }
    NSFont *cf = pixel(22), *of = sans(14, 400);
    CGFloat base = baseOf(cf, 38 + (44 - lineOf(cf)) / 2);
    CGFloat cw = textAt(@(caught).stringValue, cf, hex(TEXT, 1), 1, x, base, 0);
    textAt([NSString stringWithFormat:@"of 151 caught · %d seen", seen], of, hex(TEXT2, 1), 0, x + cw + 10, base, 0);
    CGFloat rx = 1399;
    for (int i = count - 1; i >= 0; i--) { /* each run's own count, right to left */
        int dex = 0;
        for (int n = 1; n <= 151; n++) dex += views[i].owned[n];
        NSString *label = [NSString stringWithFormat:@"RUN %02d", i + 1], *value = @(dex).stringValue;
        CGFloat w = widthOf(label, pixel(10), 1) + widthOf(value, pixel(16), 1) + 40;
        rx -= w;
        box(TL(rx, 40, w, 40), GROUND, 1, LINE, 1, 10);
        dot(rx + 10, 57, 6, gameColor(views[i].game));
        text(label, pixel(10), TEXT2, 1, rx + 22, 40 + (40 - lineOf(pixel(10))) / 2, 0);
        text(value, pixel(16), TEXT, 1, rx + w - 12, 40 + (40 - lineOf(pixel(16))) / 2, 2);
        rx -= 6;
    }

    /* The grid: caught by anyone in color, seen in silhouette, the rest by number; a dot for each run that has it. */
    NSRect grid = TL(24, 114, 1008, 926);
    panel(grid);
    text(@"ALL 151", pixel(12), TEXT2, 2, 45, 133, 0);
    text(@"a dot for each run that has it · click one for more", sans(12, 400), TEXT3, 0, NSMaxX(grid) - 21, 133, 2);
    CGFloat pitch = (grid.size.width - 42 + 4) / 16;
    for (int n = 1; n <= 151; n++) {
        NSRect c = TL(45 + (n - 1) % 16 * pitch, 162 + (n - 1) / 16 * 87, pitch - 4, 82);
        bool spotted = false;
        for (int i = 0; i < count; i++) spotted |= views[i].seen[n];
        fill(c, owners[n] ? TRACK : 0x16181E, 1, 10);
        if (n == dexPick) edge(c, ACCENT, 0.9, 10, 2);
        if (owners[n] || spotted) drawIcon([self icon:n shadow:!owners[n]], TL(NSMidX(c) - 20, NSMinY(c) + 4, 40, 40), owners[n] ? 1 : 0.25);
        text([NSString stringWithFormat:@"%03d", n], mono(10), owners[n] ? TEXT2 : DIM, 0, NSMidX(c), NSMinY(c) + 46, 1);
        CGFloat dx = NSMidX(c) - (count * 8 - 2) / 2.0;
        for (int i = 0; i < count; i++) dot(dx + i * 8, NSMinY(c) + 68, 6, views[i].owned[n] ? gameColor(views[i].game) : 0x2A2E38);
        [self hit:c what:HIT_SPECIES arg:n];
    }

    /* The one picked: who has it, and where to find it. */
    NSRect d = TL(1048, 114, 368, 926);
    panel(d);
    CGFloat px = NSMinX(d) + 21, py = NSMinY(d) + 21;
    if (!dexPick) {
        text(@"PICK ONE", pixel(12), TEXT2, 2, px, py, 0);
        wrap(@"Click a Pokémon to see which runs have it and where it lives.", sans(14, 400), TEXT3, px, py + 30, d.size.width - 42, 0);
        return NSMaxY(d);
    }
    int n = dexPick;
    char name[16];
    frSpeciesName(self.rom, n, name);
    fill(TL(px, py, 72, 72), GROUND, 1, 14);
    drawIcon([self icon:n shadow:!owners[n]], TL(px + 4, py + 4, 64, 64), owners[n] ? 1 : 0.3);
    text(@(name), pixel(20), TEXT, 1, px + 88, py + 8, 0);
    FRSpecies sp;
    frSpeciesInfo(self.rom, n, &sp);
    NSString *type = @(frTypeName(self.rom, sp.types[0]));
    if (sp.types[1] != sp.types[0]) type = [type stringByAppendingFormat:@" / %s", frTypeName(self.rom, sp.types[1])];
    text([NSString stringWithFormat:@"#%03d · %@", n, type], sans(13, 400), TEXT2, 0, px + 88, py + 40, 0);
    py += 100;
    text([NSString stringWithFormat:@"CAUGHT BY %d OF %d", owners[n], count], pixel(12), owners[n] ? GREEN : TEXT2, 2, px, py, 0);
    py += 26;
    for (int i = 0; i < count; i++, py += 30) {
        dot(px, py + 6, 8, gameColor(views[i].game));
        text([NSString stringWithFormat:@"RUN %02d", i + 1], pixel(11), TEXT2, 1, px + 16, py + 2, 0);
        text([NSString stringWithFormat:@"%s · %s", GAMES[views[i].game].name, botStarterName(views[i].starter)], sans(12, 400), TEXT3, 0, px + 84, py + 2, 0);
        BOOL have = views[i].owned[n], spotted = views[i].seen[n];
        text(have ? @"caught" : spotted ? @"seen" : @"—", sans(13, 600), have ? GREEN : spotted ? AMBER : TEXT3, 0, NSMaxX(d) - 21, py + 1, 2);
    }
    py += 16;
    bool games[2] = {false};
    for (int i = 0; i < count; i++) games[views[i].game] = true;
    for (int g = 0; g < 2 && py < NSMaxY(d) - 60; g++) {
        if (!games[g]) continue;
        NSArray<NSDictionary *> *where = [self homesOf:n game:g];
        text([NSString stringWithFormat:@"WHERE · %s", GAMES[g].name].uppercaseString, pixel(12), gameColor(g), 2, px, py, 0);
        py += 24;
        if (!where.count) { /* not wild: what to raise it from, if it comes that way */
            int from = 0, at = 0, into;
            for (int k = 1; k <= 151 && !from; k++)
                if ((at = frEvolution(self.rom, k, &into)) && into == n) from = k;
            char was[16] = "";
            if (from) frSpeciesName(self.rom, from, was);
            NSString *note = from ? [NSString stringWithFormat:@"Not wild: raise %@ to Lv %d", @(was), at] : @"Not wild: a gift, a trade or a stone";
            text(fit(note, sans(13, 400), 0, d.size.width - 42), sans(13, 400), SOFT, 0, px, py, 0);
            py += 30;
            continue;
        }
        for (NSUInteger k = 0; k < where.count && k < 7 && py < NSMaxY(d) - 30; k++, py += 22)
            text(fit(where[k][@"t"], sans(13, 400), 0, d.size.width - 42), sans(13, 400), SOFT, 0, px, py, 0);
        if (where.count > 7) text([NSString stringWithFormat:@"+%lu more", (unsigned long)where.count - 7], sans(12, 400), TEXT3, 0, px, py, 0), py += 22;
        py += 12;
    }
    return NSMaxY(d);
}

#pragma mark One run

/* Where the run is in the League: the members beaten (0-5, from the story's steps), and the one it's fighting (-1 if none). */
- (int)leagueOf:(const RunView *)v fighting:(int *)fighting {
    *fighting = -1;
    if (v->battle.active && v->battle.trainer) {
        if (!strncmp(v->foe, "CHAMPION", 8)) *fighting = 4;
        else if (!strncmp(v->foe, "ELITE FOUR", 10))
            for (int k = 0; k < 4; k++)
                if (strstr(v->foe, LEAGUE[k].name)) *fighting = k;
    }
    int beaten = leagueStep >= 0 ? v->bot.storyDone - leagueStep : 0;
    return beaten < 0 ? 0 : beaten > 5 ? 5 : beaten;
}

/* The party Pokémon evolving now (the one that's reached its level), and into what. */
- (int)evolving:(const RunView *)v into:(int *)into {
    *into = 0;
    for (int i = 0; i < v->state.partyCount; i++) {
        int to, at = frEvolution(self.rom, v->state.party[i].speciesId, &to);
        if (at && v->state.party[i].level >= at) return *into = to, i;
    }
    return v->state.partyCount ? 0 : -1;
}

/* The bot's route as chips: a stop on the same building as the one before it shows just its floor ("Silph Co · 7F", "3F"). */
static NSArray<NSString *> *planStops(const Bot *b) {
    NSArray<NSString *> *stops = b->plan[0] ? [@(b->plan) componentsSeparatedByString:@" → "] : @[];
    NSMutableArray *out = [NSMutableArray new];
    NSString *before = nil;
    for (NSString *s in stops) {
        NSRange dot = [s rangeOfString:@" · " options:NSBackwardsSearch], last = before ? [before rangeOfString:@" · " options:NSBackwardsSearch] : (NSRange){NSNotFound, 0};
        if (dot.location != NSNotFound && last.location != NSNotFound && [[s substringToIndex:dot.location] isEqualToString:[before substringToIndex:last.location]])
            [out addObject:[s substringFromIndex:NSMaxRange(dot)]];
        else [out addObject:s];
        before = s;
    }
    return out;
}

- (CGFloat)drawRun:(RunView *)v {
    Bot *b = &v->bot;
    int badgeCount = __builtin_popcount(v->state.badges);
    /* Header: back, the run, its lead and game, its status, the controls. */
    panel(TL(24, 24, 1392, 72));
    CGFloat x = [self drawBack] + 18;
    x += text([NSString stringWithFormat:@"RUN %02d", v->index + 1], pixel(22), TEXT, 4, x, 38 + (44 - lineOf(pixel(22))) / 2, 0) + 18;
    int species = v->state.partyCount ? v->state.party[0].speciesId : (int[]){1, 7, 4}[v->starter];
    drawIcon([self icon:species shadow:NO], TL(x, 38, 44, 44), 1);
    x += 44 + 18;
    NSFont *nf = pixel(18), *sf = sans(13, 400);
    CGFloat ty = 38 + (44 - lineOf(nf) - 2 - lineOf(sf)) / 2;
    NSString *name = v->state.partyCount ? [@(v->state.party[0].species) stringByAppendingString:@" "] : @(botStarterName(v->starter)).uppercaseString;
    CGFloat nw = text(name, nf, TEXT, 1, x, ty, 0);
    if (v->state.partyCount) text([NSString stringWithFormat:@"Lv%d", v->state.party[0].level], nf, TEXT2, 1, x + nw, ty, 0);
    CGFloat gw = text(@(GAMES[v->game].name), sans(13, 600), gameColor(v->game), 0, x, ty + lineOf(nf) + 2, 0);
    text([NSString stringWithFormat:@" · %s start · attempt %d · %@ played", botStarterName(v->starter), v->attempt, played(&v->state)], sf, TEXT2, 0, x + gw, ty + lineOf(nf) + 2, 0);
    NSFont *bf = sans(15, 600);
    CGFloat fw = widthOf(@"New game", bf, 0) + 34;
    NSRect fresh = TL(1399 - fw, 38, fw, 44);
    edge(fresh, GHOST, 1, 10, 1);
    text(@"New game", bf, TEXT, 0, NSMidX(fresh), 38 + (44 - lineOf(bf)) / 2, 1);
    [self hit:fresh what:HIT_NEWGAME arg:v->index];
    CGFloat right = [self drawControls:NSMinX(fresh) - 18 y:38 gap:18 pause:paused ? @"Resume" : @"Pause"] - 18;
    NSString *label;
    unsigned color;
    status(v, NO, &label, &color);
    NSFont *pf = pixel(12);
    CGFloat sw = widthOf(label, pf, 2) + 40, sh = lineOf(pf) + 16;
    fill(TL(right - sw, 38 + (44 - sh) / 2, sw, sh), color, 0.12, 9);
    dot(right - sw + 12, 38 + 22 - 4, 8, color);
    text(label, pf, color, 2, right - sw + 28, 38 + (44 - lineOf(pf)) / 2, 0);

    /* Column one: the game (a subview), now, and what's around it. */
    fill(TL(24, 114, 564, 377), 0x000000, 1, 16);
    if (b->blackedOut) {
        fill(NSInsetRect(TL(24, 114, 564, 377), 1, 1), 0x050608, 1, 15);
        text(@"BLACKED OUT", pixel(26), PINK, 3, 306, 302 - lineOf(pixel(26)) - 5, 1);
        text(@"The game is over · a new one starts in a moment", sans(14, 400), TEXT2, 0, 306, 307, 1);
    }
    edge(TL(24, 114, 564, 377), LINE, 1, 16, 1);
    CGFloat left = [self drawNow:v y:509];
    left = [self drawAround:v y:left + 18];

    /* Column two: what the bot sees. Column three: the party, and who's next. */
    CGFloat middle = [self panelAt:606 y:114 width:459 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) { return [self drawSees:v x:x y:y w:w]; }];
    int cap = badgeCount < 8 ? gymTop[nextGym(v->state.badges)] + 2 : 0;
    CGFloat party = [self panelAt:1083 y:114 width:333 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) { return [self drawParty:v cap:cap x:x y:y w:w]; }];
    party = [self drawNext:v y:party + 18];

    return [self drawLeaders:v y:fmax(left, fmax(middle, party)) + 18];
}

- (CGFloat)drawNow:(RunView *)v y:(CGFloat)top {
    const Bot *b = &v->bot;
    return [self panelAt:24 y:top width:564 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        NSFont *lf = pixel(12), *wf = sans(13, 600);
        NSString *why = b->blackedOut ? @"Every Pokémon fainted" : b->why[0] ? @(b->why) : nil;
        CGFloat lw = widthOf(@"NOW", lf, 2), row = lineOf(lf);
        if (why) {
            NSString *chip = [@"Why: " stringByAppendingString:why];
            CGFloat cw = widthOf(chip, wf, 0) + 20, ch = lineOf(wf) + 12;
            if (cw <= w - lw - 10) { /* beside NOW, or under it if it won't fit (and wrapped, if it must) */
                row = fmax(row, ch);
                fill(TL(x + w - cw, y + (row - ch) / 2, cw, ch), GOLD_BG, 1, 8);
                text(chip, wf, GOLD, 0, x + w - cw + 10, y + (row - ch) / 2 + 6, 0);
                text(@"NOW", lf, TEXT2, 2, x, y + (row - lineOf(lf)) / 2, 0);
            } else {
                text(@"NOW", lf, TEXT2, 2, x, y, 0);
                CGFloat wy = y + lineOf(lf) + 10, wh = wrapHeight(chip, wf, w - 20) + 12;
                fill(TL(x, wy, w, wh), GOLD_BG, 1, 8);
                wrap(chip, wf, GOLD, x + 10, wy + 6, w - 20, 0);
                row = lineOf(lf) + 10 + wh;
            }
        } else text(@"NOW", lf, TEXT2, 2, x, y, 0);
        y += row + 12;
        NSString *goal = b->blackedOut ? [self blackoutGoal:v] : @(b->goal);
        CGFloat size = 28;
        while (size > 18 && widthOf(goal, sans(size, 700), 0) > w) size -= 1;
        NSFont *gf = sans(size, 700);
        textAt(fit(goal, gf, 0, w), gf, hex(b->done && !b->blackedOut ? AMBER : TEXT, 1), 0, x, y + (32 - (gf.ascender - gf.descender)) / 2 + gf.ascender, 0);
        y += 32;
        NSArray<NSString *> *stops = b->blackedOut || v->state.evolving ? @[] : planStops(b);
        if (stops.count) {
            y += 12;
            NSFont *cf = sans(13, 400);
            CGFloat cx = x, ch = lineOf(cf) + 14;
            for (NSUInteger i = 0; i < stops.count; i++) {
                NSString *stop = fit(stops[i], cf, 0, w - 40);
                CGFloat cw = widthOf(stop, cf, 0) + 22, more = i + 1 < stops.count ? 24 : 0;
                if (cx > x && cx + cw + more > x + w) cx = x, y += ch + 6;
                box(TL(cx, y, cw, ch), i ? GROUND : 0x16243A, 1, i ? LINE : 0x2C4A70, 1, 8);
                text(stop, cf, i ? SOFT : SKY, 0, cx + 11, y + 7, 0);
                cx += cw + 6;
                if (more) chevron(cx, y + ch / 2 - 6, 12, 0, 0x5C6474, 3), cx += 18;
            }
            y += ch;
        }
        return y;
    }];
}

- (NSString *)blackoutGoal:(const RunView *)v {
    NSString *trainer, *species;
    int level;
    splitFoe(@(v->bot.foe), &trainer, &species, &level);
    return trainer ? [@"Blacked out against " stringByAppendingString:trainer] : v->bot.foe[0] ? [@"Blacked out to a wild " stringByAppendingString:species] : @"Blacked out";
}

/* The panel under now: what's around the run, by what it's doing. */
- (CGFloat)drawAround:(RunView *)v y:(CGFloat)top {
    const Bot *b = &v->bot;
    NSString *title = @"", *note = @"";
    NSMutableArray<NSDictionary *> *chips = [NSMutableArray new], *rows = [NSMutableArray new];
    double barAt = -1;
    NSString *barText = @"";
    unsigned barColor = GREEN;
    NSArray<NSString *> *stops = planStops(b);
    NSString *where = stops.count > 1 ? [NSString stringWithFormat:@"%@, %lu maps away", stops.lastObject, (unsigned long)stops.count - 1] : stops.count ? stops[0] : @"Here";
    const char *nextStep = botStoryName(b->storyDone), *thenStep = nextStep ? botStoryName(b->storyDone + 1) : NULL;
    int activity = b->activity;
    if (b->blackedOut) {
        title = @"WHAT HAPPENS NOW", note = @"a blackout ends the game";
        int lost = __builtin_popcount(v->state.badges);
        [rows addObject:@{@"k": @"Lost", @"v": lost ? [NSString stringWithFormat:@"%d badge%s and everything with them", lost, lost == 1 ? "" : "s"] : @"Everything this game had"}];
        NSString *lesson = b->lesson[0] ? @(b->lesson) : [NSString stringWithFormat:@"%s runs heal at %d%% HP", botStarterName(b->starter), b->healAt];
        [rows addObject:@{@"k": @"Lesson", @"v": lesson}];
        [rows addObject:@{@"k": @"Next", @"v": [NSString stringWithFormat:@"A new %s game, attempt %d", GAMES[v->game].name, v->attempt + 1]}];
    } else if (v->state.evolving) {
        int into, i = [self evolving:v into:&into];
        title = @"POKÉDEX", note = @"an evolution counts as a catch";
        if (i >= 0 && into) {
            char n[13];
            frSpeciesName(self.rom, into, n);
            int nat = frNational(self.rom, into);
            BOOL have = nat > 0 && nat <= 386 && v->owned[nat];
            [chips addObject:@{@"sp": @(into), @"name": @(n), @"sub": have ? @"already in the Pokédex" : @"new to this run", @"lit": @(!have)}];
        }
        if (i >= 0)
            [chips addObject:@{@"sp": @(v->state.party[i].speciesId), @"name": @(v->state.party[i].species),
                               @"sub": [NSString stringWithFormat:@"evolving at Lv %d", v->state.party[i].level], @"lit": @NO}];
    } else if (v->battle.active && v->battle.trainer && v->enemyCount) {
        title = [@(v->foe) stringByAppendingString:@"’S TEAM"], note = @"read from the game";
        for (int i = 0; i < v->enemyCount; i++) {
            const FRMon *m = &v->enemy[i];
            BOOL fainted = !m->hp, now = !fainted && i == v->battle.foeSlot;
            [chips addObject:@{@"sp": @(m->speciesId), @"name": [NSString stringWithFormat:@"%@ Lv%d", @(m->species), m->level],
                               @"sub": fainted ? @"Fainted" : now ? @"In battle now" : @"Still to come", @"now": @(now), @"gone": @(fainted)}];
        }
    } else if (v->battle.active || activity == BOT_HUNT || activity == BOT_CATCHING) {
        int map = activity == BOT_HUNT && b->huntMap >= 0 ? b->huntMap : v->state.mapGroup << 8 | v->state.mapNum;
        int habitat = v->state.surfing ? FR_WATER : FR_LAND;
        FRWild wild[16];
        int n = frWild([self romFor:v], map >> 8, map & 255, habitat, wild, 16), odds = 0;
        for (int i = 1; i < n; i++) /* most common first */
            for (int j = i; j > 0 && wild[j].percent > wild[j - 1].percent; j--) {
                FRWild t = wild[j];
                wild[j] = wild[j - 1], wild[j - 1] = t;
            }
        char place[64];
        worldPretty(frMapLabel([self romFor:v], map >> 8, map & 255), place, sizeof place);
        title = [@"ENCOUNTERS · " stringByAppendingString:@(place)].uppercaseString;
        for (int i = 0; i < n; i++) {
            int nat = frNational(self.rom, wild[i].species);
            BOOL have = nat > 0 && nat <= 386 && v->owned[nat];
            char sn[13];
            frSpeciesName(self.rom, wild[i].species, sn);
            if (!have) odds += wild[i].percent;
            [chips addObject:@{@"sp": @(wild[i].species), @"name": @(sn), @"sub": [NSString stringWithFormat:@"%d%%", wild[i].percent], @"lit": @(!have)}];
        }
        note = activity == BOT_HUNT ? [NSString stringWithFormat:@"new ones lit · %d%% of battles here", odds]
             : habitat == FR_WATER ? @"odds per wild battle on the water" : @"odds per wild battle in the grass";
        if (!n) note = @"no wild Pokémon here";
    } else if (activity == BOT_TRAIN) {
        title = @"TRAINING", note = [@"on " stringByAppendingString:where];
        /* for whom: a trainer waiting up ahead, the one named in its goal, or the story's next step (then the one after) */
        NSString *goal = @(b->goal), *forWho = nil, *then = nextStep ? @(nextStep) : nil;
        NSRange colon = [goal rangeOfString:@":"];
        char trainer[32] = "";
        if (b->ambush && !b->ambushReady) frTrainerName(self.rom, b->ambushFor, trainer);
        if (trainer[0]) forWho = [@(trainer) stringByAppendingString:@", waiting up ahead"];
        else if ([goal hasPrefix:@"Train for "] && colon.location != NSNotFound) forWho = [goal substringWithRange:NSMakeRange(10, colon.location - 10)];
        else if ([goal hasPrefix:@"Raise "] && colon.location != NSNotFound) forWho = [@"Evolving " stringByAppendingString:[goal substringWithRange:NSMakeRange(6, colon.location - 6)]];
        else forWho = then ?: @"What's next", then = thenStep ? @(thenStep) : nil;
        [rows addObject:@{@"k": @"For", @"v": forWho}];
        if (v->state.partyCount) [rows addObject:@{@"k": @"Who", @"v": @(v->state.party[0].species)}];
        if (then) [rows addObject:@{@"k": @"Then", @"v": then}];
        if (v->state.partyCount && b->trainTo > 0)
            barAt = (double)v->state.party[0].level / b->trainTo, barText = [NSString stringWithFormat:@"%d → %d", v->state.party[0].level, b->trainTo], barColor = AMBER;
    } else if (activity == BOT_HEAL) {
        title = @"HEALING", note = [NSString stringWithFormat:@"heals below %d%%", b->healAt];
        int hp = 0, max = 0, low = -1;
        double lowest = 2;
        for (int i = 0; i < v->state.partyCount; i++) {
            const FRMon *m = &v->state.party[i];
            hp += m->hp, max += m->maxHp;
            if (m->maxHp && (double)m->hp / m->maxHp < lowest) lowest = (double)m->hp / m->maxHp, low = i;
        }
        if (low >= 0) [rows addObject:@{@"k": @"Lowest", @"v": [NSString stringWithFormat:@"%@, %d of %d HP", @(v->state.party[low].species), v->state.party[low].hp, v->state.party[low].maxHp]}];
        [rows addObject:@{@"k": @"Team", @"v": [NSString stringWithFormat:@"%d of %d HP", hp, max]}];
        [rows addObject:@{@"k": @"Where", @"v": where}];
        if (max) barAt = (double)hp / max, barText = [NSString stringWithFormat:@"%.0f%%", 100.0 * hp / max], barColor = GREEN;
    } else if (activity == BOT_SHOP) {
        title = @"SHOPPING LIST", note = @"its rule, in order";
        [rows addObject:@{@"k": @"First", @"v": [NSString stringWithFormat:@"Poké Balls up to %d (%d now)", b->shopFor > v->balls ? b->shopFor : v->balls, v->balls]}];
        [rows addObject:@{@"k": @"Then", @"v": [NSString stringWithFormat:@"Healing items up to %d (%d now)", b->healFor, v->heals]}];
        [rows addObject:@{@"k": @"Then", @"v": @"3 Revives"}];
        [rows addObject:@{@"k": @"Keeps", @"v": [NSString stringWithFormat:@"₽3,000 back, of ₽%@", number(v->money)]}];
    } else if (activity == BOT_TEAM && (b->raising || b->raise.found)) {
        title = @"PC PLAN", note = @"raising beats hunting for a new one";
        const TeamPick *p = &b->raise;
        int into = 0;
        frEvolution(self.rom, p->species, &into);
        [chips addObject:@{@"sp": @(p->species), @"name": @(p->name), @"sub": p->partySlot < 0 ? @"out of the PC" : @"to the front", @"lit": @YES}];
        if (into) {
            char n[13];
            frSpeciesName(self.rom, into, n);
            [chips addObject:@{@"sp": @(into), @"name": @(n), @"sub": [NSString stringWithFormat:@"at Lv %d · new", p->need], @"lit": @YES}];
        }
    } else if (activity == BOT_SCENE || (v->state.locked && activity != BOT_STORY)) {
        title = @"SCENE", note = @"nothing to decide";
        [rows addObject:@{@"k": @"Doing", @"v": @"Pressing on through the text"}];
        [rows addObject:@{@"k": @"Answers", @"v": @"YES to questions it expects, NO otherwise"}];
        [rows addObject:@{@"k": @"Then", @"v": @"Back to whatever it was doing"}];
    } else {
        title = @"THE STORY", note = nextStep ? [NSString stringWithFormat:@"step %d of %d", b->storyDone + 1, botStoryCount()] : @"all done";
        [rows addObject:@{@"k": @"Step", @"v": nextStep ? @(nextStep) : @"The Hall of Fame"}];
        [rows addObject:@{@"k": @"Where", @"v": where}];
        if (thenStep) [rows addObject:@{@"k": @"Then", @"v": @(thenStep)}];
    }
    return [self panelAt:24 y:top width:564 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        NSFont *lf = pixel(12), *nf = sans(13, 400);
        CGFloat nw = widthOf(note, nf, 0), base = baseOf(nf, y);
        textAt(fit(title, lf, 2, w - nw - 16), lf, hex(TEXT2, 1), 2, x, base, 0);
        textAt(note, nf, hex(TEXT2, 1), 0, x + w, base, 2);
        y += lineOf(nf) + 14;
        if (chips.count) { /* a grid of chips, as many across as fit 150 wide; a name too long for one goes onto two lines */
            int cols = (int)((w + 8) / 158);
            NSFont *cn = pixel(12), *cs = sans(12, 400);
            CGFloat cw = (w - (cols - 1) * 8) / cols, tw = cw - 60, rowH = 0;
            for (NSUInteger i = 0; i < chips.count; i++) {
                NSDictionary *c = chips[i];
                BOOL lit = [c[@"lit"] boolValue], now = [c[@"now"] boolValue], gone = [c[@"gone"] boolValue], dull = !lit && !now && c[@"lit"];
                NSArray<NSString *> *lines = @[c[@"name"]];
                NSRange space = [c[@"name"] rangeOfString:@" " options:NSBackwardsSearch];
                if (widthOf(c[@"name"], cn, 0.5) > tw && space.location != NSNotFound)
                    lines = @[[c[@"name"] substringToIndex:space.location], [c[@"name"] substringFromIndex:NSMaxRange(space)]];
                if (i % cols == 0) { /* the row's as tall as its tallest chip */
                    if (i) y += rowH + 8;
                    rowH = 50;
                    for (NSUInteger j = i; j < chips.count && j < i + cols; j++) {
                        NSString *n = chips[j][@"name"];
                        if (widthOf(n, cn, 0.5) > tw && [n rangeOfString:@" "].location != NSNotFound) rowH = 50 + lineOf(cn);
                    }
                }
                NSRect r = TL(x + i % cols * (cw + 8), y, cw, rowH);
                if (lit) box(r, CYAN, 0.10, CYAN, 0.45, 12);
                else if (now) box(r, FLAME, 0.10, FLAME, 0.45, 12);
                else box(r, 0x0F1116, 1, ROW_LINE, 1, 12);
                drawIcon([self icon:[c[@"sp"] intValue] shadow:NO], TL(NSMinX(r) + 5, NSMidY(r) - 18, 36, 36), dull || gone ? 0.4 : 1);
                CGFloat th = lines.count * lineOf(cn) + 2 + lineOf(cs), ty = NSMinY(r) + (rowH - th) / 2;
                for (NSString *line in lines) text(fit(line, cn, 0.5, tw), cn, dull || gone ? TEXT3 : TEXT, 0.5, NSMinX(r) + 49, ty, 0), ty += lineOf(cn);
                text(fit(c[@"sub"], cs, 0, tw), cs, lit ? CYAN : now ? FLAME_TEXT : dull || gone ? DIM : MUTED, 0, NSMinX(r) + 49, ty + 2, 0);
                if (gone) tick(NSMaxX(r) - 28, NSMidY(r) - 10, 20, GREEN);
            }
            y += rowH;
        }
        for (NSUInteger i = 0; i < rows.count; i++) { /* rows of what and how */
            NSFont *kf = sans(13, 400), *vf = sans(15, 400);
            if (i) y += 10;
            CGFloat vh = wrap(rows[i][@"v"], vf, TEXT, x + 164, y, w - 164, 0);
            textAt(rows[i][@"k"], kf, hex(TEXT2, 1), 0, x, baseOf(vf, y), 0);
            y += vh;
        }
        if (barAt >= 0) {
            NSFont *bf = pixel(13);
            CGFloat tw = widthOf(barText, bf, 1);
            y += 14;
            bar(TL(x, y + lineOf(bf) / 2 - 5, w - tw - 12, 10), barAt, barColor);
            text(barText, bf, TEXT, 1, x + w, y, 2);
            y += lineOf(bf);
        }
        return y;
    }];
}

#pragma mark What the bot sees

- (CGFloat)drawSees:(RunView *)v x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w {
    const Bot *b = &v->bot;
    const FRBattle *bt = &v->battle;
    NSString *right = @"";
    unsigned rightColor = TEXT3;
    int mode = b->blackedOut ? 3 : v->state.evolving ? 2 : bt->active ? 1 : v->haveMap ? 4 : 0;
    if (mode == 1) {
        right = bt->outcome == 1 ? @"WON" : bt->outcome == 2 ? @"LOST" : bt->phase == FR_CHOOSE_ACTION ? @"CHOOSING WHAT TO DO" : bt->phase == FR_CHOOSE_MOVE ? @"CHOOSING A MOVE"
              : bt->phase >= FR_LEARN_MOVE ? @"A NEW MOVE?" : @"WATCHING THE TURN";
        if (bt->phase != FR_WATCHING || bt->outcome) rightColor = FLAME_TEXT;
    } else if (mode == 4) {
        char place[64];
        worldPretty(frMapLabel(self.rom, v->map.group, v->map.num), place, sizeof place);
        right = [NSString stringWithFormat:@"%@ · (%d, %d)", @(place), v->state.x, v->state.y].uppercaseString;
    } else right = mode == 2 ? @"NO MAP · A SCENE" : mode == 3 ? @"GAME OVER" : @"NO MAP";
    NSFont *tf = pixel(12), *rf = pixel(11);
    CGFloat tw = text(@"WHAT THE BOT SEES", tf, CYAN, 2, x, y, 0);
    textAt(fit(right, rf, 1.5, w - tw - 12), rf, hex(rightColor, 1), 1.5, x + w, baseOf(tf, y), 2);
    y += lineOf(tf) + 14;
    if (mode == 1) return [self drawBattle:v x:x y:y w:w];
    if (mode == 4) return [self drawMap:v x:x y:y w:w];
    if (mode == 2) {
        int into, i = [self evolving:v into:&into], from = i >= 0 ? v->state.party[i].speciesId : 0;
        fill(TL(x, y, w, 260), GROUND, 1, 12);
        drawIcon([self icon:from shadow:NO], TL(x + w / 2 - 14 - 18 - 96, y + 82, 96, 96), 0.55);
        arrow(x + w / 2 - 14, y + 116, 28, VIOLET, 2.6);
        drawIcon([self icon:into shadow:NO], TL(x + w / 2 + 14 + 18, y + 82, 96, 96), 1);
        y += 260 + 14;
        char a[13] = "", c[13] = "";
        frSpeciesName(self.rom, from, a);
        frSpeciesName(self.rom, into, c);
        text(into ? [NSString stringWithFormat:@"%@ → %@", @(a), @(c)] : @(a), pixel(18), TEXT, 1, x + w / 2, y, 1);
        y += lineOf(pixel(18)) + 6;
        return y + wrap(@"No map while the evolution plays · B would cancel it, so the bot presses A", sans(14, 400), MUTED, x, y, w, 1);
    }
    if (mode == 3) {
        NSString *trainer, *species;
        int level;
        splitFoe(@(b->foe), &trainer, &species, &level);
        NSString *foe = !b->foe[0] ? @"EVERY POKÉMON FAINTED" : trainer ? [NSString stringWithFormat:@"%@'S %@ LV%d", trainer, species, level] : [NSString stringWithFormat:@"A WILD %@ LV%d", species, level];
        NSString *place = @(v->stats.lastBlackout);
        NSRange on = [place rangeOfString:@" on " options:NSBackwardsSearch];
        place = on.location != NSNotFound ? [place substringFromIndex:NSMaxRange(on)] : nil;
        NSString *line = place ? [@"The last of the team went down on " stringByAppendingString:place] : @"The last of the team went down";
        NSFont *ff = pixel(16), *lf = sans(14, 400);
        CGFloat fh = wrapHeight(foe.uppercaseString, ff, w - 48), lh = wrapHeight(line, lf, w - 48), h = 24 + 96 + 10 + fh + 10 + lh + 24;
        box(TL(x, y, w, h), 0x1D1112, 1, 0x4A2226, 1, 12);
        drawIcon([self icon:[self speciesNamed:species] shadow:NO], TL(x + w / 2 - 48, y + 24, 96, 96), 1);
        wrap(foe.uppercaseString, ff, PINK, x + 24, y + 130, w - 48, 1);
        wrap(line, lf, 0xC9B4B6, x + 24, y + 130 + fh + 10, w - 48, 1);
        y += h + 14;
        NSMutableString *team = [NSMutableString new];
        for (int i = 0; i < v->state.partyCount; i++) [team appendFormat:@"%@%@ %d", i ? @" · " : @"", @(v->state.party[i].species), v->state.party[i].level];
        int lost = __builtin_popcount(v->state.badges);
        NSArray *rows = @[@[@"Run", [NSString stringWithFormat:@"Run %02d, attempt %d", v->index + 1, v->attempt]],
                          @[@"Badges", lost ? [NSString stringWithFormat:@"%d, all lost", lost] : @"none yet"], @[@"Team", team]];
        for (NSUInteger i = 0; i < rows.count; i++) {
            NSFont *f = sans(14, 400);
            if (i) y += 8;
            CGFloat h2 = wrap(rows[i][1], f, TEXT, x + 142, y, w - 142, 0);
            text(rows[i][0], f, TEXT2, 0, x, y, 0);
            y += h2;
        }
        return y;
    }
    fill(TL(x, y, w, 200), GROUND, 1, 12);
    text(@"No map on screen (a menu or a scene)", sans(14, 400), TEXT3, 0, x + w / 2, y + 90, 1);
    return y + 200;
}

- (CGFloat)drawBattler:(const FRBattler *)m side:(NSString *)side x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w {
    NSFont *sf = pixel(10), *nf = pixel(18), *lf = pixel(14), *tf = pixel(10), *hf = mono(12);
    text(side, sf, TEXT3, 1.5, x, y, 0);
    y += lineOf(sf) + 8;
    drawIcon([self icon:m->species shadow:NO], TL(x, y, 36, 36), 1);
    CGFloat base = baseOf(nf, y + (36 - lineOf(nf)) / 2);
    CGFloat nw = textAt([@(m->name[0] ? m->name : "?") stringByAppendingString:@" "], nf, hex(TEXT, 1), 0.5, x + 46, base, 0);
    textAt([NSString stringWithFormat:@"Lv%d", m->level], lf, hex(TEXT2, 1), 0.5, x + 46 + nw, base, 0);
    CGFloat tx = x + w;
    for (int t = 1; t >= 0; t--) {
        if (t == 1 && m->types[1] == m->types[0]) continue;
        NSString *type = @(frTypeName(self.rom, m->types[t]));
        CGFloat tw = widthOf(type, tf, 1) + 16, th = lineOf(tf) + 8;
        fill(TL(tx - tw, y + 18 - th / 2, tw, th), TRACK, 1, 7);
        text(type, tf, SOFT, 1, tx - tw + 8, y + 18 - th / 2 + 4, 0);
        tx -= tw + 6;
    }
    y += 36 + 8;
    NSString *hp = [NSString stringWithFormat:@"%d/%d", m->hp, m->maxHp];
    CGFloat hw = widthOf(hp, hf, 0);
    double f = m->maxHp ? (double)m->hp / m->maxHp : 0;
    bar(TL(x, y + lineOf(hf) / 2 - 4, w - hw - 12, 8), f, hpColor(f));
    text(hp, hf, MUTED, 0, x + w, y, 2);
    return y + lineOf(hf);
}

- (CGFloat)drawBattle:(RunView *)v x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w {
    const FRBattle *bt = &v->battle;
    const Bot *b = &v->bot;
    const FRBattler *me = &bt->mon[0], *foe = &bt->mon[1];
    int nat = frNational(self.rom, foe->species);
    BOOL fresh = !bt->trainer && nat > 0 && nat <= 386 && !v->owned[nat];
    NSString *side = bt->trainer ? [@"FOE · " stringByAppendingString:@(v->foe)] : fresh ? @"WILD · NEW TO THE POKÉDEX" : @"WILD";
    y = [self drawBattler:foe side:side x:x y:y w:w] + 14;
    y = [self drawBattler:me side:@"YOURS" x:x y:y w:w] + 14;
    fill(TL(x, y, w, 1), 0x1E222C, 1, 0);
    y += 1 + 14;
    text(@"MOVES · EXPECTED DAMAGE", pixel(11), MUTED, 1.5, x, y, 0);
    y += lineOf(pixel(11)) + 14;
    int foeHp = foe->hp > 0 ? foe->hp : 1;
    NSFont *mf = pixel(13), *df = sans(11, 400), *gf = pixel(11), *hf = sans(13, 700);
    CGFloat rh = 18 + lineOf(mf) + 2 + lineOf(df), inner = w - 24 - 30 - 28 - 70, c1 = inner * 1.3 / 2.3, c2 = inner - c1;
    for (int i = 0; i < 4; i++) {
        if (!me->moves[i]) continue;
        BOOL pick = i == b->bestMove;
        NSRect row = TL(x, y, w, rh);
        if (pick) box(row, FLAME, 0.12, FLAME, 0.45, 12);
        unsigned fg = pick ? TEXT : me->pp[i] ? SOFT : DIM;
        CGFloat rx = x + 13;
        text(fit(@(me->moveNames[i]), mf, 0.5, c1), mf, fg, 0.5, rx, y + 9, 0);
        NSString *detail = me->power[i] ? [NSString stringWithFormat:@"%s · power %d · PP %d%s", frTypeName(self.rom, me->moveType[i]), me->power[i], me->pp[i], me->pp[i] ? "" : " · none left"]
                                        : [NSString stringWithFormat:@"%s · status · PP %d", frTypeName(self.rom, me->moveType[i]), me->pp[i]];
        text(fit(detail, df, 0, c1), df, TEXT3, 0, rx, y + 9 + lineOf(mf) + 2, 0);
        double damage = fmax(b->moveScore[i], 0), effect = frTypeEffect(self.rom, me->moveType[i], foe->types[0], foe->types[1]);
        bar(TL(rx + c1 + 10, y + rh / 2 - 4, c2, 8), damage / foeHp, pick ? FLAME : 0x4A505C);
        NSString *tag = !me->power[i] ? @"" : effect >= 4 ? @"×4" : effect >= 2 ? @"×2" : effect == 0 ? @"×0" : effect <= 0.25 ? @"×¼" : effect < 1 ? @"×½" : @"";
        text(tag, gf, effect > 1 ? GREEN : effect == 0 ? RED : AMBER, 0, rx + c1 + 10 + c2 + 10, y + (rh - lineOf(gf)) / 2, 0);
        text(damage > 0 ? [NSString stringWithFormat:@"~%.0f HP", damage] : me->power[i] ? @"0" : @"status", hf, fg, 0, x + w - 13, y + (rh - lineOf(hf)) / 2, 2);
        y += rh + 6;
    }
    y += 8;
    /* How the trade goes: the bot's best hit against the foe's, on average. */
    double mine = b->moveScore[b->bestMove] > 0 ? b->moveScore[b->bestMove] : 0, theirs = 0;
    int their = -1;
    for (int i = 0; i < 4; i++) {
        double d = foe->moves[i] ? botExpectedDamage(self.rom, foe, me, i) : 0;
        if (d > theirs) theirs = d, their = i;
    }
    NSFont *lf = pixel(10), *vf = sans(22, 700), *of = sans(12, 400);
    CGFloat bw = (w - 8) / 2, bh = 24 + lineOf(lf) + 4 + lineOf(vf) + 4 + lineOf(of);
    for (int k = 0; k < 2; k++) {
        NSRect r = TL(x + k * (bw + 8), y, bw, bh);
        fill(r, GROUND, 1, 12);
        double hit = k ? theirs : mine;
        int hp = k ? me->hp : foe->hp, turns = hit > 0 ? (int)ceil(hp / hit) : 0;
        NSString *label = k ? [@(me->name) stringByAppendingString:@" LASTS"] : [@(foe->name) stringByAppendingString:@" GOES DOWN IN"];
        NSString *of2 = k ? (their >= 0 ? [NSString stringWithFormat:@"of %@, ~%.0f each", @(foe->moveNames[their]), theirs] : @"")
                          : (mine > 0 ? [NSString stringWithFormat:@"of %@, ~%.0f each", @(me->moveNames[b->bestMove]), mine] : @"");
        CGFloat ry = y + 12;
        text(fit(label, lf, 1, bw - 24), lf, TEXT3, 1, NSMinX(r) + 12, ry, 0);
        ry += lineOf(lf) + 4;
        text(hit > 0 ? [NSString stringWithFormat:@"%d hit%s", turns, turns == 1 ? "" : "s"] : @"—", vf, k ? GREEN : FLAME_TEXT, 0, NSMinX(r) + 12, ry, 0);
        ry += lineOf(vf) + 4;
        text(fit(of2, of, 0, bw - 24), of, MUTED, 0, NSMinX(r) + 12, ry, 0);
    }
    y += bh;
    if (b->activity == BOT_CATCHING && !bt->trainer) { /* catching: weaken it first, then balls */
        char ball[16] = "Poké Ball";
        if (b->ball > 0) frItemName(self.rom, b->ball, ball);
        NSString *ballName = [@(ball) capitalizedString];
        int left = foe->maxHp ? 100 * foe->hp / foe->maxHp : 0;
        NSString *move = @(me->moveNames[b->bestMove]);
        NSString *plan = mine > 0 && mine < foe->hp ? [NSString stringWithFormat:@"%@ leaves it standing, then %@s", move, ballName]
                       : left > 50 ? [NSString stringWithFormat:@"%@s straight away: %@ would knock it out", ballName, move]
                                   : [NSString stringWithFormat:@"%@s now: it's down to %d%% HP", ballName, left];
        NSFont *cf = pixel(10), *pf = sans(13, 400);
        CGFloat lw = widthOf(@"CATCH PLAN", cf, 1), ph = wrapHeight(plan, pf, w - 24 - lw - 10), h = fmax(ph, lineOf(cf)) + 20;
        y += 14;
        box(TL(x, y, w, h), 0x0F2230, 1, 0x1F4A66, 1, 12);
        text(@"CATCH PLAN", cf, CYAN, 1, x + 12, y + (h - lineOf(cf)) / 2, 0);
        wrap(plan, pf, 0xC9E9FF, x + 12 + lw + 10, y + (h - ph) / 2, w - 24 - lw - 10, 0);
        y += h;
    }
    return y;
}

- (CGFloat)drawMap:(RunView *)v x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w {
    FRMap *m = &v->map;
    CGFloat t = floor(fmin(fmin((w - 16) / m->width, 504.0 / m->height), 16));
    if (t < 1) t = fmin((w - 16) / m->width, 504.0 / m->height);
    CGFloat mh = t * m->height, wellH = fmax(360, mh + 16), ox = x + w / 2 - t * m->width / 2, oy = y + wellH / 2 - mh / 2;
    fill(TL(x, y, w, wellH), GROUND, 1, 12);
    NSRect (^tile)(int, int) = ^NSRect(int tx, int ty) { return TL(ox + tx * t, oy + ty * t, t, t); };
    BOOL hasGrass = NO, hasWater = NO, hasTrigger = NO;
    for (int ty = 0; ty < m->height; ty++)
        for (int tx = 0; tx < m->width; tx++) {
            int i = ty * m->width + tx;
            if (m->wall[i]) continue;
            BOOL grass = m->behavior[i] == FR_GRASS, water = m->water[i];
            hasGrass |= grass, hasWater |= water;
            if (measuring) continue;
            [hex(water ? 0x1D5A8F : grass ? 0x2A7A57 : 0x2A303D, 1) setFill];
            NSRectFill(tile(tx, ty));
            if (t >= 5) {
                [hex(water ? 0x1A5283 : grass ? 0x23684A : 0x252A36, 1) setFill];
                NSRectFill(NSInsetRect(tile(tx, ty), 1, 1));
            }
        }
    for (int i = 0; i < m->coordCount; i++)
        if (m->coords[i].active) fill(NSInsetRect(tile(m->coords[i].x, m->coords[i].y), t * 0.25, t * 0.25), AMBER, 0.45, 1), hasTrigger = YES;
    for (int i = 0; i < m->warpCount; i++) fill(NSInsetRect(tile(m->warps[i].x, m->warps[i].y), t * 0.15, t * 0.15), DOOR, 1, 0);
    for (int i = 0; i < m->liveCount; i++) dot(ox + m->live[i].x * t + t * 0.18, oy + m->live[i].y * t + t * 0.18, t * 0.64, CYAN);
    const Bot *b = &v->bot;
    if (b->hasTarget && !b->done) {
        NSBezierPath *path = [NSBezierPath bezierPath];
        [path moveToPoint:NSMakePoint(NSMidX(tile(v->state.x, v->state.y)), NSMidY(tile(v->state.x, v->state.y)))];
        for (int i = 0; i < b->pathLength; i++) [path lineToPoint:NSMakePoint(NSMidX(tile(b->path[i][0], b->path[i][1])), NSMidY(tile(b->path[i][0], b->path[i][1])))];
        stroke(path, FLAME, fmax(2, t * 0.24));
        stroke([NSBezierPath bezierPathWithOvalInRect:NSInsetRect(tile(b->targetX, b->targetY), -t * 0.2, -t * 0.2)], FLAME, 2);
    }
    dot(ox + v->state.x * t + t * 0.12, oy + v->state.y * t + t * 0.12, t * 0.76, 0xFFFFFF);
    y += wellH + 14;
    BOOL pad = worldElevator(self.rom, m->group << 8 | m->num) || strstr(frMapLabel(self.rom, m->group, m->num), "SilphCo");
    struct { unsigned color; NSString *name; BOOL shown, round; } keys[] = {
        {0x2A7A57, @"grass", hasGrass, NO}, {0x2A303D, @"floor", YES, NO}, {0x1D5A8F, @"water", hasWater, NO}, {DOOR, pad ? @"warp pad" : @"door", m->warpCount > 0, NO},
        {AMBER, @"scene", hasTrigger, NO}, {CYAN, @"person", m->liveCount > 0, YES}, {TEXT, @"you", YES, YES}, {FLAME, @"route", b->hasTarget && !b->done, NO}};
    NSFont *f = sans(12, 400);
    CGFloat lx = x;
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        if (!keys[i].shown) continue;
        CGFloat kw = 16 + widthOf(keys[i].name, f, 0);
        if (lx > x && lx + kw > x + w) lx = x, y += lineOf(f) + 8;
        fill(TL(lx, y + lineOf(f) / 2 - 5, 10, 10), keys[i].color, 1, keys[i].round ? 5 : 3);
        text(keys[i].name, f, MUTED, 0, lx + 16, y, 0);
        lx += kw + 16;
    }
    return y + lineOf(f);
}

#pragma mark The party and who's next

- (CGFloat)drawParty:(RunView *)v cap:(int)cap x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w {
    NSFont *lf = pixel(12), *cf = sans(12, 400);
    int g = nextGym(v->state.badges);
    NSString *capText = cap ? [NSString stringWithFormat:@"Cap Lv %d · %s %d + 2", cap, LEADERS[g].title, gymTop[g]] : @"No level cap in the League";
    CGFloat base = baseOf(cf, y);
    textAt(@"PARTY", lf, hex(TEXT2, 1), 2, x, base, 0);
    textAt(capText, cf, hex(TEXT2, 1), 0, x + w, base, 2);
    y += lineOf(cf) + 10;
    if (!v->state.partyCount) {
        text(@"No Pokémon yet", sans(14, 400), TEXT3, 0, x, y, 0);
        return y + lineOf(sans(14, 400));
    }
    NSFont *nf = pixel(12), *hf = mono(11), *bf = pixel(9);
    for (int i = 0; i < v->state.partyCount; i++) {
        const FRMon *m = &v->state.party[i];
        BOOL active = v->battle.active && i == v->battle.partySlot, over = cap && m->level > cap;
        CGFloat rh = 2 + 6 + 24 + 4 + lineOf(hf) + 6;
        if (active) box(TL(x, y, w, rh), FLAME, 0.08, FLAME, 0.35, 10);
        CGFloat ry = y + 7;
        drawIcon([self icon:m->speciesId shadow:NO], TL(x + 9, ry - 4, 32, 32), 1);
        CGFloat ty = ry + (24 - lineOf(nf)) / 2;
        NSString *lv = [NSString stringWithFormat:@"Lv%d", m->level];
        CGFloat lw = text(lv, nf, over ? OVER : SOFT, 0, x + w - 9, ty, 2), chip = 0;
        if (active) {
            chip = widthOf(@"IN BATTLE", bf, 1) + 12;
            CGFloat ch = lineOf(bf) + 4;
            fill(TL(x + w - 9 - lw - 8 - chip, ry + 12 - ch / 2, chip, ch), 0x2A1712, 1, 5);
            text(@"IN BATTLE", bf, FLAME_TEXT, 1, x + w - 9 - lw - 8 - chip + 6, ry + 12 - ch / 2 + 2, 0);
        }
        text(fit(@(m->species), nf, 0.5, w - 18 - 40 - lw - chip - 16), nf, TEXT, 0.5, x + 49, ty, 0);
        ry += 24 + 4;
        NSString *hp = m->maxHp && m->hp ? [NSString stringWithFormat:@"%d/%d", m->hp, m->maxHp] : @"fainted";
        double f = m->maxHp ? (double)m->hp / m->maxHp : 0;
        bar(TL(x + 49, ry + lineOf(hf) / 2 - 2.5, w - 58 - 60, 5), f, m->hp ? hpColor(f) : GHOST);
        text(hp, hf, TEXT3, 0, x + w - 9, ry, 2);
        y += rh + (i + 1 < v->state.partyCount ? 10 : 0);
    }
    return y;
}

/* Who's next: the next gym's leader, the next of the League, or (blacked out) a new game. */
- (void)next:(const RunView *)v picture:(const char **)picture label:(NSString **)label who:(NSString **)who detail:(NSString **)detail {
    int badgeCount = __builtin_popcount(v->state.badges), fighting, beaten = [self leagueOf:v fighting:&fighting];
    if (v->bot.blackedOut) {
        *picture = "ChampionRival", *label = @"STARTING OVER", *who = @"A NEW GAME";
        *detail = [NSString stringWithFormat:@"Attempt %d · picks %s again", v->attempt + 1, botStarterName(v->starter)];
    } else if (badgeCount >= 8 && (beaten >= 5 || !botStoryName(v->bot.storyDone))) {
        *picture = "Red", *label = @"THE STORY'S DONE", *who = @"HALL OF FAME", *detail = @"Every badge, and the League";
    } else if (badgeCount >= 8) {
        int k = fighting >= 0 ? fighting + 1 : beaten;
        if (k > 4) k = 4;
        *picture = LEAGUE[k].picture, *who = @(LEAGUE[k].name);
        *label = k < 4 ? [NSString stringWithFormat:@"NEXT · ELITE FOUR %d OF 5", k + 1] : @"NEXT · THE CHAMPION";
        *detail = fighting >= 0 && fighting < 4 ? [NSString stringWithFormat:@"Once %s is beaten · no Center in between", LEAGUE[fighting].title]
                : fighting == 4 ? @"In battle now" : beaten ? @"The League goes on · no Center in between" : @"The League, after Victory Road";
    } else {
        int g = nextGym(v->state.badges);
        *picture = LEADERS[g].picture, *who = @(LEADERS[g].name), *label = [NSString stringWithFormat:@"NEXT GYM · %d OF 8", g + 1];
        *detail = [NSString stringWithFormat:@"%s · top Pokémon Lv %d · cap %d", LEADERS[g].city, gymTop[g], gymTop[g] + 2];
    }
}

- (CGFloat)drawNext:(RunView *)v y:(CGFloat)y {
    const char *pic;
    NSString *label, *who, *detail;
    [self next:v picture:&pic label:&label who:&who detail:&detail];
    NSFont *lf = pixel(10), *wf = pixel(15), *df = sans(12, 400);
    CGFloat x = 1083, w = 333, tx = x + 1 + 14 + 64 + 12, tw = x + w - 15 - tx;
    CGFloat dh = wrapHeight(detail, df, tw);
    CGFloat th = lineOf(lf) + 3 + lineOf(wf) + 3 + dh, h = 2 + 24 + fmax(64, th);
    box(TL(x, y, w, h), PANEL, 1, v->bot.blackedOut ? 0x4A2226 : ACCENT, 1, 16);
    drawIcon([self trainer:pic], TL(x + 15, y + h / 2 - 32, 64, 64), 1);
    CGFloat ty = y + h / 2 - th / 2;
    text(label, lf, ACCENT, 1.5, tx, ty, 0);
    text(fit(who, wf, 1, tw), wf, TEXT, 1, tx, ty + lineOf(lf) + 3, 0);
    wrap(detail, df, TEXT2, tx, ty + lineOf(lf) + 3 + lineOf(wf) + 3, tw, 0);
    return y + h;
}

/* The bottom: the badge case, the League, who's next, the leaders (spread out on a click), and the slot's totals. */
- (CGFloat)drawLeaders:(RunView *)v y:(CGFloat)top {
    const RunStats *t = &v->stats;
    int badgeCount = __builtin_popcount(v->state.badges), g = nextGym(v->state.badges), fighting, beaten = [self leagueOf:v fighting:&fighting];
    const char *pic;
    NSString *label, *who, *detail;
    [self next:v picture:&pic label:&label who:&who detail:&detail];
    NSRect r = TL(24, top, 1392, 0);
    CGFloat x = 45, y = top + 17, w = 1350;
    BOOL was = measuring;
    CGFloat height = 0;
    for (int pass = was ? 1 : 0; pass < 2; pass++) { /* lay out, then draw the panel and what's in it */
        measuring = was || pass == 0;
        if (pass == 1) {
            r.size.height = height;
            panel(r);
        }
        y = top + 17;
        CGFloat row = 40, cx = x;
        NSFont *lf = pixel(12);
        cx += text(@"BADGES", lf, TEXT2, 2, cx, y + (row - lineOf(lf)) / 2, 0) + 18;
        for (int b = 0; b < 8; b++) drawIcon(badges[b], TL(cx + b * 38, y + 4, 32, 32), v->state.badges >> b & 1 ? 1 : 0.18);
        cx += 8 * 32 + 7 * 6 + 18;
        fill(TL(cx, y + 6, 1, 28), 0x2B3140, 1, 0);
        cx += 1 + 18;
        for (int k = 0; k < 5; k++) {
            BOOL done = k < beaten, now = k == fighting;
            if (done) dot(cx + k * 18, y + 14, 12, GREEN);
            else ring(cx + k * 18, y + 14, 12, now ? ACCENT : GHOST, 2);
        }
        cx += 5 * 12 + 4 * 6 + 10;
        NSString *league = fighting >= 0 ? [NSString stringWithFormat:@"League %d/5 · fighting %s", beaten, LEAGUE[fighting].title]
                         : badgeCount >= 8 ? [NSString stringWithFormat:@"League %d/5", beaten] : @"League after 8 badges";
        text(league, sans(13, 400), TEXT2, 0, cx, y + (row - lineOf(sans(13, 400))) / 2, 0);
        NSFont *bf = pixel(12);
        NSString *toggle = leadersOpen ? @"HIDE LEADERS" : @"GYMS & LEAGUE";
        CGFloat bw = 28 + widthOf(toggle, bf, 1.5) + 8 + 14;
        NSRect button = TL(x + w - bw, y, bw, row);
        box(button, leadersOpen ? 0x1A1F2A : GROUND, 1, leadersOpen ? ACCENT : 0x2B3140, 1, 10);
        text(toggle, bf, TEXT, 1.5, NSMinX(button) + 14, y + (row - lineOf(bf)) / 2, 0);
        if (!measuring) {
            NSGraphicsContext *gc = NSGraphicsContext.currentContext;
            [gc saveGraphicsState];
            if (leadersOpen) { /* the chevron, flipped up */
                NSAffineTransform *flip = [NSAffineTransform transform];
                [flip translateXBy:0 yBy:2 * (y + row / 2)];
                [flip scaleXBy:1 yBy:-1];
                [flip concat];
            }
            chevron(NSMaxX(button) - 14 - 14, y + row / 2 - 7, 14, 1, TEXT, 2.6);
            [gc restoreGraphicsState];
        }
        [self hit:button what:HIT_LEADERS arg:0];
        NSFont *nf = sans(13, 400), *wf = pixel(13);
        CGFloat ww = widthOf(who, wf, 1), base = baseOf(wf, y + (row - lineOf(wf)) / 2);
        textAt(who, wf, hex(TEXT, 1), 1, NSMinX(button) - 18 - ww, base, 0);
        textAt(@"Next: ", nf, hex(TEXT2, 1), 0, NSMinX(button) - 18 - ww, base, 2);
        y += row;
        if (leadersOpen) { /* each leader: picture, badge, when it came (play time) or what's next, and the cap they set */
            y += 16;
            CGFloat cw = (w - 7 * 10) / 8, ch = 24 + 64 + 6 + lineOf(pixel(13)) + 6 + 32 + 6 + lineOf(mono(12)) + 6 + lineOf(sans(11, 400)) + 2;
            for (int k = 0; k < 8; k++) {
                NSRect c = TL(x + k * (cw + 10), y, cw, ch);
                box(c, GROUND, 1, k == g ? ACCENT : LINE, 1, 12);
                CGFloat cy = y + 13, mx = NSMidX(c);
                drawIcon([self trainer:LEADERS[k].picture], TL(mx - 32, cy, 64, 64), 1);
                cy += 64 + 6;
                text(@(LEADERS[k].name), pixel(13), TEXT, 1, mx, cy, 1);
                cy += lineOf(pixel(13)) + 6;
                drawIcon(badges[k], TL(mx - 16, cy, 32, 32), v->state.badges >> k & 1 ? 1 : 0.18);
                cy += 32 + 6;
                int at = t->badgeAt[k];
                NSString *when = v->state.badges >> k & 1 ? (at ? [NSString stringWithFormat:@"%d:%02d", at / 3600, at / 60 % 60] : @"earned") : k == g ? @"next" : @"—";
                text(when, mono(12), k == g ? ACCENT : TEXT2, 0, mx, cy, 1);
                cy += lineOf(mono(12)) + 6;
                text([NSString stringWithFormat:@"cap %d", gymTop[k] + 2], sans(11, 400), TEXT2, 0, mx, cy, 1);
            }
            y += ch + 10;
            cw = (w - 4 * 10) / 5, ch = 24 + 64 + 6 + lineOf(pixel(13)) + 6 + lineOf(sans(12, 400)) + 6 + lineOf(sans(12, 400)) + 2;
            for (int k = 0; k < 5; k++) {
                BOOL done = k < beaten, now = k == fighting;
                NSRect c = TL(x + k * (cw + 10), y, cw, ch);
                box(c, GROUND, 1, now ? ACCENT : LINE, 1, 12);
                CGFloat cy = y + 13, mx = NSMidX(c);
                drawIcon([self trainer:LEAGUE[k].picture], TL(mx - 32, cy, 64, 64), now || done ? 1 : 0.45);
                cy += 64 + 6;
                text(@(LEAGUE[k].name), pixel(13), TEXT, 1, mx, cy, 1);
                cy += lineOf(pixel(13)) + 6;
                text(@(LEAGUE[k].role), sans(12, 400), TEXT2, 0, mx, cy, 1);
                cy += lineOf(sans(12, 400)) + 6;
                text(now ? @"in battle now" : done ? @"beaten" : badgeCount >= 8 ? @"still to come" : @"after the 8th badge", sans(12, 400), now ? FLAME_TEXT : done ? GREEN : TEXT2, 0, mx, cy, 1);
            }
            y += ch;
        }
        /* the slot's totals, over all its games */
        y += 16;
        fill(TL(x, y, w, 1), LINE, 1, 0);
        y += 1 + 12;
        struct { NSString *label; int value; } stats[7] = {{@"Battles", t->battles}, {@"Trainers", t->trainerBattles}, {@"Wins", t->wins}, {@"Caught", t->caught},
                                                          {@"Evolved", t->evolutions}, {@"Blackouts", t->blackouts}, {@"Stuck", t->stuck}};
        NSFont *sf = sans(14, 400), *vf = pixel(14);
        CGFloat sx = x, sb = baseOf(sf, y);
        for (int k = 0; k < 7; k++) {
            sx += textAt([stats[k].label stringByAppendingString:@" "], sf, hex(TEXT2, 1), 0, sx, sb, 0);
            sx += textAt(number(stats[k].value), vf, hex(TEXT, 1), 0, sx, sb, 0) + 28;
        }
        y += lineOf(sf) + 17;
        height = y - top;
    }
    measuring = was;
    return top + height;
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
    NSMutableArray<NSString *> *until; /* FR_SNAPSHOT_UNTIL: statuses ("CATCHING,TRAINING") to wait for (up to
                                           FR_SNAPSHOT_SECONDS), picturing a run in each as it shows up */
    NSString *matchedLabel;
    double matchedAt;
    int matched;
    long ticks;
}

- (instancetype)initWithFleet:(Fleet *)fleet rom:(FR *)rom leafGreen:(FR *)leafGreen {
    if (!(self = [super init])) return nil;
    window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, WW, WH)
                                         styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                                           backing:NSBackingStoreBuffered
                                             defer:NO];
    window.title = @"FRLG AI";
    window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    window.backgroundColor = hex(GROUND, 1);
    window.contentMinSize = NSMakeSize(WW, 600), window.contentMaxSize = NSMakeSize(WW, 4000); /* taller or shorter, never wider */
    window.delegate = self;
    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, WW, WH)];
    scroll.hasVerticalScroller = YES, scroll.autohidesScrollers = YES, scroll.backgroundColor = hex(GROUND, 1);
    scroll.scrollerStyle = NSScrollerStyleOverlay; /* a page is exactly the window's width: a scroller mustn't take any of it */
    scroll.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    view = [[AppView alloc] initWithFrame:NSMakeRect(0, 0, WW, WH)];
    view.fleet = fleet, view.rom = rom, view.leafGreen = leafGreen;
    __weak NSWindow *w = window;
    view.onTitle = ^(NSString *title) { w.title = title; };
    scroll.documentView = view;
    window.contentView = scroll;
    [view setUp];
    started = CACurrentMediaTime();
    snapshotPath = getenv("FR_SNAPSHOT"); /* for checking the window, without showing it: after FR_SNAPSHOT_SECONDS, save a
                                             picture of the whole page and quit */
    if (!snapshotPath) {
        [window center];
        [window makeKeyAndOrderFront:nil];
        [window makeFirstResponder:view];
    }
    if (snapshotPath) {
        snapshotAt = atof(getenv("FR_SNAPSHOT_SECONDS") ?: "5");
        if (getenv("FR_SNAPSHOT_UNTIL")) until = [[@(getenv("FR_SNAPSHOT_UNTIL")) componentsSeparatedByString:@","] mutableCopy];
        if (getenv("FR_SNAPSHOT_RUN")) [view openRun:atoi(getenv("FR_SNAPSHOT_RUN")) - 1];
        if (getenv("FR_SNAPSHOT_DEX")) [view openDex:atoi(getenv("FR_SNAPSHOT_DEX"))]; /* the Pokédex page (a species picked, or 0) */
        if (getenv("FR_SNAPSHOT_LEADERS")) [view openLeaders];                        /* a run's gyms and League spread out */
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
    if (!snapshotPath) return;
    double now = CACurrentMediaTime() - started;
    if (!until) {
        if (now > snapshotAt) [self snapshot:@(snapshotPath)], [NSApp terminate:nil];
        return;
    }
    /* waiting for statuses: open a run showing one, give its map a moment to arrive, picture it as path-status.png */
    int only = getenv("FR_SNAPSHOT_RUN") ? atoi(getenv("FR_SNAPSHOT_RUN")) - 1 : -1;
    if (matchedLabel && [view runShowing:matchedLabel only:matched] != matched) matchedLabel = nil;
    for (NSUInteger i = 0; i < until.count && !matchedLabel; i++) {
        int run = [view runShowing:until[i] only:only];
        if (run >= 0) matchedLabel = until[i], matched = run, matchedAt = now, [view openRun:run];
    }
    if (matchedLabel && now - matchedAt > 1.5 && [view settled]) {
        NSString *name = [[matchedLabel.lowercaseString stringByReplacingOccurrencesOfString:@" " withString:@"-"] stringByAppendingString:@".png"];
        [self snapshot:[@(snapshotPath).stringByDeletingPathExtension stringByAppendingFormat:@"-%@", name]];
        [until removeObject:matchedLabel];
        matchedLabel = nil;
    }
    if (!until.count || now > snapshotAt) {
        for (NSString *label in until) fprintf(stderr, "No run showed %s in %.0f seconds\n", label.UTF8String, snapshotAt);
        [NSApp terminate:nil];
    }
}

- (void)snapshot:(NSString *)path { /* the whole page, as a PNG */
    [view displayIfNeeded];
    NSBitmapImageRep *rep = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
    [view cacheDisplayInRect:view.bounds toBitmapImageRep:rep];
    [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES];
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
            fprintf(stderr, "The window needs the FireRed ROM here, for names, icons, pictures and encounters\n");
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
