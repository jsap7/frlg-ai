// watch.m: ./fr watch, the FRLG AI window, drawn after the "Broadcast" designs. Two pages in one window: the fleet
// (every run's game, lead, goal, Pokédex and badges at a glance, the Pokédex they've filled between them, and a feed of
// what's happening) and one run up close (its game; what it's doing now and why; what's around it: wild Pokémon, a
// trainer's team, the story, its training; what the bot sees: the battle as it reckons it, or its map; its party against
// the next leader's levels; the next leader; its gyms and League). A third, the full Pokédex, opens from the fleet's. Each of the
// two has a stats page behind it, from the stats recorder (stats.h): the fleet's (every game kept, the records, how the
// runs compare) and a run's (a game's splits, team at each badge, battles, Pokédex, money and time). Hovering a species
// in a Pokédex, or a Pokémon in a party, shows a card about it. The badges', trainers' and Pokémon's pictures come from
// the ROM; everything else is drawn from the runs' snapshots (see fleet.h).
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
enum {
    HIT_RUN, HIT_BACK, HIT_SPEED, HIT_PAUSE, HIT_NEWGAME, HIT_DEX, HIT_SPECIES, HIT_DEX_TAB, HIT_FEED_TAB, HIT_LEADERS, HIT_STATS, HIT_GAME_TAB, HIT_SORT,
    HIT_GAME
};
enum { PAGE_FLEET = -1, PAGE_DEX = -2 }; /* what `selected` holds when it isn't a run */
enum { TIP_NONE, TIP_SPECIES, TIP_MON }; /* what a hover card is about: a species (fleet-wide), or one run's Pokémon */
static const unsigned RUNS[6] = {0xFF6B5E, 0xFF9F43, 0xFFD166, 0x5FD18B, 0x46C8FF, 0xB794FF}; /* the stats pages tell runs apart by these */

/* The gyms in badge order (the bot's order too), and the League. top: the leader's strongest Pokémon's level (there's no
   level cap: the bot trains till the fight's won with margin); read from the ROM when it's there, these if not. */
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
static BOOL laying;    /* the page being laid out in refresh, when hover cards' places are noted */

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
/* What wasn't kept: a box striped like the designs' repeating-linear-gradient(135deg, #0e1015 0 8px, #12151c 8px 16px). */
static void stripes(NSRect r, CGFloat radius) {
    if (measuring) return;
    [NSGraphicsContext saveGraphicsState];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius] addClip];
    fill(r, PANEL, 1, 0);
    [hex(0x0E1015, 1) setFill];
    CGFloat band = 8 * M_SQRT2; /* 8px measured across the stripe */
    for (CGFloat s = NSMinX(r) + NSMinY(r) - fmod(NSMinX(r) + NSMinY(r), 2 * band) - 2 * band; s < NSMaxX(r) + NSMaxY(r); s += 2 * band) {
        NSBezierPath *p = [NSBezierPath bezierPath]; /* the points where x + y runs from s to s + band */
        [p moveToPoint:NSMakePoint(s - NSMinY(r), NSMinY(r))], [p lineToPoint:NSMakePoint(s + band - NSMinY(r), NSMinY(r))];
        [p lineToPoint:NSMakePoint(s + band - NSMaxY(r), NSMaxY(r))], [p lineToPoint:NSMakePoint(s - NSMaxY(r), NSMaxY(r))];
        [p fill];
    }
    [NSGraphicsContext restoreGraphicsState];
}
static void dashed(NSRect r, unsigned color, CGFloat radius, CGFloat width) { /* a dashed border */
    if (measuring) return;
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, width / 2, width / 2) xRadius:radius yRadius:radius];
    CGFloat dash[2] = {3 * width, 3 * width};
    [p setLineDash:dash count:2 phase:0];
    p.lineWidth = width;
    [hex(color, 1) setStroke];
    [p stroke];
}
/* A label in a filled box, its top-left at x, y; returns its width. */
static CGFloat chip(NSString *s, NSFont *f, CGFloat kern, unsigned color, unsigned bg, CGFloat x, CGFloat y, CGFloat padX, CGFloat padY, CGFloat radius) {
    CGFloat w = widthOf(s, f, kern) + 2 * padX;
    fill(TL(x, y, w, lineOf(f) + 2 * padY), bg, 1, radius);
    text(s, f, color, kern, x + padX, y + padY, 0);
    return w;
}
/* A section's title (pixel 13, spaced) and a note at the right, on one baseline; returns the row's height. */
static CGFloat sectionHead(NSString *title, NSString *note, NSFont *nf, CGFloat x, CGFloat y, CGFloat w) {
    NSFont *tf = pixel(13);
    CGFloat tb = baseOf(tf, 0), nb = note ? baseOf(nf, 0) : 0, base = fmax(tb, nb);
    textAt(title, tf, hex(TEXT2, 1), 2, x, y + base, 0);
    if (note) textAt(note, nf, hex(TEXT2, 1), 0, x + w, y + base, 2);
    return base + fmax(lineOf(tf) - tb, note ? lineOf(nf) - nb : 0);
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
    } else if (b->trade) *label = @"TRADING", *color = GOLD; /* a trade lined up: on its way, at the Cable Club, or linked */
    else {
        static NSString *labels[] = {@"STORY", @"TRAVELING", @"HUNTING", @"TRAINING", @"HEALING", @"SHOPPING", @"TO THE GYM", @"BATTLE", @"CATCHING", @"CUTSCENE",
                                     @"EVOLVING", @"ITEM", @"TRAINER", @"TEAM", @"TRADING", @"TRADING"};
        static const unsigned colors[] = {SOFT, BLUE, CYAN, AMBER, GREEN, GREEN, FLAME, FLAME, CYAN, SOFT, VIOLET, CYAN, FLAME, VIOLET, GOLD, GOLD};
        int a = b->activity >= 0 && b->activity <= BOT_TRADE_WAIT ? b->activity : BOT_TRAVEL;
        *label = labels[a], *color = colors[a];
    }
}

/* For the stats pages. */
static unsigned runColor(int slot) { return RUNS[(slot % 6 + 6) % 6]; }
static NSString *typeName(FR *fr, int type) { /* the game keeps six letters: "ELECTR", "PSYCHC", "FIGHT" */
    NSString *t = @(frTypeName(fr, type));
    NSDictionary *full = @{@"ELECTR": @"ELECTRIC", @"PSYCHC": @"PSYCHIC", @"FIGHT": @"FIGHTING"};
    return full[t] ?: t;
}
static NSString *hm(uint32_t seconds) { return [NSString stringWithFormat:@"%u:%02u", seconds / 3600, seconds / 60 % 60]; }
static NSString *ordinal(int n) { return [NSString stringWithFormat:@"%d%s", n, n % 100 / 10 == 1 ? "th" : n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th"]; }
static NSString *money(long n) { return [@"₽" stringByAppendingString:number(n)]; }
static NSString *capitalized(NSString *s) { return s.length ? [[s substringToIndex:1].uppercaseString stringByAppendingString:[s substringFromIndex:1]] : s; }
static NSString *titled(const char *s) { /* the game's capitals as a name: "POKé BALL" as "Poké Ball" */
    NSString *t = @(s).lowercaseString.capitalizedString;
    for (NSString *keep in @[@"Hp", @"Pp", @"Tm", @"Hm"])
        if ([t hasPrefix:keep]) t = [keep.uppercaseString stringByAppendingString:[t substringFromIndex:2]];
    return t;
}
/* The bot's activities as the stats pages fold them: gyms, cutscenes and evolving count as the story, items as travel,
   catching as hunting, trainers as battles. */
static const struct { const char *name; unsigned color; } ACTS[9] = {
    {"Story", 0xC9D1DC}, {"Travel", 0x7C8390}, {"Hunt", 0x46C8FF}, {"Train", 0xFFC23D}, {"Heal", 0x3DDC84}, {"Shop", 0x7FDCA2}, {"Team", 0xB794FF},
    {"Battle", 0xFF5A36}, {"Trade", 0xF5C56A}};
static int actGroup(int activity) {
    switch (activity) {
    case BOT_TRAVEL: case BOT_ITEM: return 1;
    case BOT_HUNT: case BOT_CATCHING: return 2;
    case BOT_TRAIN: return 3;
    case BOT_HEAL: return 4;
    case BOT_SHOP: return 5;
    case BOT_TEAM: return 6;
    case BOT_BATTLE: case BOT_TRAINER: return 7;
    case BOT_TRADE: case BOT_TRADE_WAIT: return 8;
    default: return 0;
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

/* 4bpp 8 x 8 tiles (32 bytes each, the low nibble the left pixel), laid out row by row, wTiles across; white: as a
   silhouette. */
static NSImage *tiledAs(const uint8_t *data, int wTiles, int hTiles, const uint32_t colors[16], BOOL white) {
    int w = wTiles * 8, h = hTiles * 8;
    uint32_t *pixels = calloc(w * h, 4);
    for (int t = 0; t < wTiles * hTiles; t++)
        for (int i = 0; i < 32; i++) {
            int pair = data[32 * t + i], x = t % wTiles * 8 + i % 4 * 2, y = t / wTiles * 8 + i / 4;
            pixels[y * w + x] = colors[pair & 15], pixels[y * w + x + 1] = colors[pair >> 4];
        }
    NSImage *image = picture(pixels, w, h, white);
    free(pixels);
    return image;
}
static NSImage *tiled(const uint8_t *data, int wTiles, int hTiles, const uint32_t colors[16]) { return tiledAs(data, wTiles, hTiles, colors, NO); }

/* A Pokémon's battle picture from the front, 64 x 64 (its first frame), by species: gMonFrontPicTable and the palette
   tables are 8 bytes an entry, the data's address first. shiny: in its shiny colors; white: as a silhouette. */
static NSImage *frontPicture(FR *fr, int species, BOOL shiny, BOOL white) {
    uint32_t pics = frSym(fr, "gMonFrontPicTable"), palettes = frSym(fr, shiny ? "gMonShinyPaletteTable" : "gMonPaletteTable");
    uint8_t data[2048];
    uint32_t colors[16];
    if (!pics || !palettes || species <= 0 || lz77(fr, frRead(fr, pics + 8 * species, 4), data, sizeof data) < (int)sizeof data) return nil;
    palette16(fr, frRead(fr, palettes + 8 * species, 4), true, colors);
    return tiledAs(data, 8, 8, colors, white);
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

/* A hover card, over everything (the games' screens too): its owner draws it in page coordinates. */
@interface HoverView : NSView
@property (nonatomic, copy) void (^draw)(void);
@end

@implementation HoverView
- (BOOL)isFlipped { return YES; }
- (NSView *)hitTest:(NSPoint)p { return nil; }
- (void)drawRect:(NSRect)dirty {
    NSAffineTransform *t = [NSAffineTransform transform];
    [t translateXBy:-self.frame.origin.x yBy:-self.frame.origin.y];
    [t concat];
    if (self.draw) self.draw();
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
- (void)openStats;
- (void)openGame:(int)game sort:(int)sort;
- (void)hoverOn:(int)kind arg:(int)arg;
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
    /* Stats: the page's stats behind it; the game a run's stats show (0 its current one, -1 all its games); the archive's
       order (by slot, by badges, by how it ended). What's fetched (at most once a second each): every run's current
       game, the archive, the records, and one earlier game. */
    BOOL stats;
    int statsGame, archiveSort;
    StatsGame *games[FLEET_MAX], *past;
    BOOL haveGame[FLEET_MAX];
    double gameAt[FLEET_MAX], archiveAt, pastAt;
    int pastId;
    StatsSummary *archive;
    int archiveCount;
    StatsFleet records;
    NSMutableDictionary<NSNumber *, NSImage *> *fronts; /* front pictures, by species (+1000 shiny, +2000 silhouette) */
    /* Hover cards: where each can show, laid out with the page; the one showing (TIP_NONE for none), and its card. */
    struct { NSRect r; int kind, run, arg; } tips[512];
    int tipCount, tipKind, tipRun, tipArg;
    NSRect tipRect;
    int forceKind, forceArg; /* a card shown without the mouse (for snapshots) */
    HoverView *hoverView;
    BOOL dirty;    /* something was clicked or pressed: lay the page out now */
    double laidAt; /* a stats page changes once a second at most, so it's laid out about that often */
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
    fronts = [NSMutableDictionary new];
    hoverView = [HoverView new];
    hoverView.hidden = YES;
    __weak AppView *me = self;
    hoverView.draw = ^{ [me drawHoverCard]; };
    [self addSubview:hoverView];
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect
                                                       options:NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
                                                         owner:self
                                                      userInfo:nil]];
    FR *fireRed = self.rom, *leafGreen = self.leafGreen;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ /* the Pokédex tables, for the species cards, ahead of the first */
        dexTable(fireRed);
        if (leafGreen) dexTable(leafGreen);
    });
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
        g.hidden = selected != PAGE_FLEET || stats;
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
    big.hidden = selected < 0 || stats || views[selected].bot.blackedOut;
    [self refreshScreens];
    [self fetchStats];
    if (stats && !dirty && CACurrentMediaTime() - laidAt < 1) return [self hover];
    dirty = NO, laidAt = CACurrentMediaTime();
    /* the page's height, laid out without drawing, so the window scrolls just far enough (and where cards can show) */
    double began = CACurrentMediaTime();
    measuring = YES, laying = YES;
    tipCount = 0;
    pageHeight = [self drawPage] + 24;
    measuring = NO, laying = NO;
    [self hover];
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
    if (self.onTitle)
        self.onTitle(selected == PAGE_DEX ? @"FRLG AI · Pokédex" : selected < 0 ? (stats ? @"FRLG AI · Fleet stats" : @"FRLG AI · Fleet")
                                                                  : [NSString stringWithFormat:@"FRLG AI · Run %02d%@", selected + 1, stats ? @" stats" : @""]);
}

/* What the stats pages and cards showing need, fetched at most once a second each (a remote fleet is asked, and its last
   answer kept). Fetched here, before the page is laid out, so laying it out and drawing it see the same. */
- (void)fetchStats {
    BOOL fleetStats = stats && selected == PAGE_FLEET, runStats = stats && selected >= 0, everyone = fleetStats || tipKind == TIP_SPECIES;
    double t = CACurrentMediaTime();
    if ((fleetStats || runStats) && t - archiveAt > 1) {
        free(archive);
        archiveCount = fleetArchive(self.fleet, &archive), archiveAt = t;
    }
    fleetRecords(self.fleet, &records);
    for (int i = 0; i < count; i++) {
        if (!(everyone || (runStats && i == selected) || (tipKind == TIP_MON && i == tipRun)) || t - gameAt[i] < 1) continue;
        if (!games[i]) games[i] = calloc(1, sizeof(StatsGame));
        haveGame[i] |= fleetGame(self.fleet, i, games[i]), gameAt[i] = t;
    }
    if (runStats && statsGame > 0 && statsGame != views[selected].record.id && (pastId != statsGame || t - pastAt > 1)) {
        if (!past) past = calloc(1, sizeof(StatsGame));
        if (fleetGameById(self.fleet, statsGame, past)) pastId = statsGame;
        pastAt = t;
    }
}

/* The game a run's stats page shows (its current one, or an earlier one picked), NULL till it's come. */
- (const StatsGame *)shownGame {
    if (selected < 0) return NULL;
    if (statsGame <= 0 || statsGame == views[selected].record.id) return haveGame[selected] ? games[selected] : NULL;
    return pastId == statsGame ? past : NULL;
}

- (NSImage *)front:(int)species shiny:(BOOL)shiny white:(BOOL)white {
    NSNumber *key = @(species + (shiny ? 1000 : 0) + (white ? 2000 : 0));
    if (!fronts[key]) fronts[key] = frontPicture(self.rom, species, shiny, white) ?: (id)NSNull.null;
    return fronts[key] == (id)NSNull.null ? nil : fronts[key];
}

- (NSString *)place:(int)map { /* a map id (group << 8 | num) by name: "Mt Moon · B2F" */
    static NSMutableDictionary<NSNumber *, NSString *> *names;
    static NSRegularExpression *basement; /* worldPretty spaces a basement's floor: "B 2F" */
    if (!names) names = [NSMutableDictionary new], basement = [NSRegularExpression regularExpressionWithPattern:@"\\bB (\\d+F)" options:0 error:nil];
    if (names[@(map)]) return names[@(map)];
    char out[64] = "";
    const char *label = map > 0 ? frMapLabel(self.rom, map >> 8, map & 255) : NULL;
    if (label) worldPretty(label, out, sizeof out);
    NSString *name = out[0] ? @(out) : @"somewhere";
    return names[@(map)] = [basement stringByReplacingMatchesInString:name options:0 range:NSMakeRange(0, name.length) withTemplate:@"B$1"];
}

- (NSString *)placeShort:(int)map { /* ...just the place, not the floor or room: "Silph Co" */
    NSString *p = [self place:map];
    NSRange dot = [p rangeOfString:@" · "];
    return dot.location == NSNotFound ? p : [p substringToIndex:dot.location];
}
- (NSString *)placeTight:(int)map { /* ...with its floor run in: "Silph Co 7F" */
    return [[self place:map] stringByReplacingOccurrencesOfString:@" · " withString:@" "];
}

- (NSString *)speciesName:(int)species {
    char n[13] = "";
    frSpeciesName(self.rom, species, n);
    return @(n);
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
    selected = page, dirty = YES;
    stats = NO, statsGame = 0, tipKind = TIP_NONE;
    big.frames = -1;
    [self refresh];
    [self scrollPoint:NSZeroPoint];
}
- (void)openStats { /* the stats page behind the one showing (the Pokédex's is the fleet's) */
    if (selected == PAGE_DEX) selected = PAGE_FLEET;
    stats = YES, statsGame = 0, tipKind = TIP_NONE, dirty = YES;
    [self refresh];
    [self scrollPoint:NSZeroPoint];
}

- (void)openGame:(int)game sort:(int)sort { /* on a run's stats, a game (0 its current one, -1 all); the archive's order */
    statsGame = game, archiveSort = sort, dirty = YES;
    [self refresh];
}

/* Hover cards. Where one can show is noted as the page is laid out; the card under the mouse shows over everything. */
- (void)tip:(NSRect)r kind:(int)kind run:(int)run arg:(int)arg {
    if (laying && tipCount < 512) tips[tipCount].r = r, tips[tipCount].kind = kind, tips[tipCount].run = run, tips[tipCount++].arg = arg;
}
- (void)hoverOn:(int)kind arg:(int)arg { forceKind = kind, forceArg = arg; }
- (void)hover { /* the card for what's under the mouse (or the one asked for), placed beside it and kept in view */
    NSPoint p = [self convertPoint:self.window.mouseLocationOutsideOfEventStream fromView:nil];
    int found = -1;
    for (int i = tipCount - 1; i >= 0 && found < 0; i--)
        if (forceKind ? tips[i].kind == forceKind && tips[i].arg == forceArg : NSPointInRect(p, tips[i].r) && NSPointInRect(p, self.visibleRect)) found = i;
    int kind = found >= 0 ? tips[found].kind : TIP_NONE, run = found >= 0 ? tips[found].run : 0, arg = found >= 0 ? tips[found].arg : 0;
    if (kind != tipKind || run != tipRun || arg != tipArg) {
        tipKind = kind, tipRun = run, tipArg = arg;
        if (kind) gameAt[run] = 0, [self fetchStats]; /* what it's about, now, not in a second */
    }
    hoverView.hidden = !tipKind;
    if (!tipKind) return;
    tipRect = tips[found].r;
    measuring = YES;
    NSSize size = [self drawCardAt:NSZeroPoint];
    measuring = NO;
    NSRect v = forceKind ? self.bounds : self.visibleRect; /* one asked for (a snapshot's) shows beside its place, seen or not */
    CGFloat x = NSMaxX(tipRect) + 10, y = NSMinY(tipRect) - 10;
    if (x + size.width > WW - 12 || (tipKind == TIP_MON && NSMinX(tipRect) - 10 - size.width >= 12)) x = NSMinX(tipRect) - 10 - size.width; /* a run's own: left, if there's room */
    if (x < 12) x = fmin(WW - 12 - size.width, NSMaxX(tipRect) + 10);
    y = fmax(NSMinY(v) + 12, fmin(y, NSMaxY(v) - 12 - size.height));
    CGFloat m = 30; /* room for its shadow */
    hoverView.frame = TL(x - m, y - m, size.width + 2 * m, size.height + 2 * m);
    hoverView.needsDisplay = YES;
}
- (void)drawHoverCard {
    if (tipKind) [self drawCardAt:NSMakePoint(NSMinX(hoverView.frame) + 30, NSMinY(hoverView.frame) + 30)];
}
- (void)mouseMoved:(NSEvent *)e {
    [self hover];
}
- (void)mouseExited:(NSEvent *)e {
    tipKind = TIP_NONE, hoverView.hidden = YES;
}
- (void)scrollWheel:(NSEvent *)e {
    [super scrollWheel:e];
    [self hover];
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
        BOOL goal = [@(v->bot.goal) hasPrefix:label]; /* or what its goal starts with ("Trading ": a trade, linked) */
        if (!goal && (![now isEqualToString:label] || ([now isEqualToString:@"CATCHING"] && !v->battle.active) || ([now isEqualToString:@"EVOLVING"] && !v->state.evolving))) continue;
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
    dirty = YES;
    for (int i = hitCount - 1; i >= 0; i--) {
        if (!NSPointInRect(p, hits[i].r)) continue;
        int what = hits[i].what, arg = hits[i].arg;
        if (what == HIT_RUN) return [self show:arg];
        if (what == HIT_BACK) return [self show:stats && selected >= 0 ? selected : PAGE_FLEET];
        if (what == HIT_DEX) return [self show:PAGE_DEX];
        if (what == HIT_STATS) return [self openStats];
        if (what == HIT_GAME) { /* a game in the archive: its slot's stats, on that game */
            for (int k = 0; k < archiveCount; k++)
                if (archive[k].id == arg && archive[k].slot < count) {
                    [self show:archive[k].slot];
                    [self openStats];
                    statsGame = arg;
                }
            [self refresh];
            return;
        }
        if (what == HIT_GAME_TAB) statsGame = arg, [self scrollPoint:NSZeroPoint];
        else if (what == HIT_SORT) archiveSort = arg;
        else if (what == HIT_SPECIES) dexPick = arg;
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
    dirty = YES;
    unichar c = k.length ? [k characterAtIndex:0] : 0;
    if (c == ' ') [self togglePause];
    else if (c >= '1' && c <= '4') [self setSpeed:(int[]){1, 2, 4, 0}[c - '1']];
    else if (c == 27) return [self show:stats && selected >= 0 ? selected : PAGE_FLEET];
    else if (c == 'd') return [self show:selected == PAGE_DEX ? PAGE_FLEET : PAGE_DEX];
    else if (c == 's') return stats ? [self show:selected] : [self openStats];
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
    if (selected == PAGE_FLEET) return stats ? [self drawFleetStats] : [self drawFleet];
    if (selected == PAGE_DEX) return [self drawPokedex];
    return stats ? [self drawRunStats:&views[selected]] : [self drawRun:&views[selected]];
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
    CGFloat x = [self drawControls:[self button:@"Stats" right:1397 y:40 what:HIT_STATS arg:0] - 10 y:40 gap:10 pause:paused ? @"Resume all" : @"Pause all"] - 24;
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
    if (v->living >= 0) { /* the living dex: of Kanto's 150, in its party or PC (see living.h) */
        x += text(@"LIVING", pixel(12), TEXT2, 2, x, dy + (dh - lineOf(pixel(12))) / 2, 0) + 12;
        x += text(@(v->living).stringValue, pixel(20), v->living >= 150 ? GREEN : TEXT, 1, x, dy, 0) + 12;
    }
    CGFloat bx = ix + iw - 4 - (8 * 22 + 7 * 2);
    bar(TL(x, dy + dh / 2 - 2.5, fmax(40, bx - 12 - x), 5), v->living >= 0 ? v->living / 150.0 : dex / 151.0, v->living >= 0 ? GREEN : BLUE);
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
        [self tip:c kind:TIP_SPECIES run:0 arg:n];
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

static int feedGroup(const FeedLine *l) { /* the feed's tabs: catches (and trades), badges, trouble */
    if (l->kind == EVENT_TRADE) return [l->text containsString:@" failed: "] ? 3 : 1;
    return l->kind == EVENT_BADGE ? 2 : l->kind == EVENT_BLACKOUT || l->kind == EVENT_STUCK || l->kind == EVENT_LESSON ? 3 : 1;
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
    for (int i = 0; i < n; i++) counts[feedGroup(&lines[i])]++;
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
        if (feedFilter && feedGroup(l) != feedFilter) continue;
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
    int pic = 0, icon = l->species, fromSp = l->species, intoSp = l->into; /* pic: 1 a mon, 2 an evolution (or a trade's), 3 a badge, 4 an icon */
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
    else if (l->kind == EVENT_TRADE) { /* "Traded with run 4: KADABRA came back as ALAKAZAM, +2 in the Pokédex", "Trade with run 3 failed: why" */
        NSRange colon = [l->text rangeOfString:@": "], with = [l->text rangeOfString:@"with run "];
        BOOL failed = [l->text containsString:@" failed: "];
        NSString *detail = colon.location != NSNotFound ? [l->text substringFromIndex:NSMaxRange(colon)] : l->text;
        head = failed ? @"TRADE FAILED" : @"TRADED", headColor = failed ? PINK : GOLD;
        rest = with.location != NSNotFound ? [[l->text substringWithRange:NSMakeRange(with.location, (colon.location != NSNotFound ? colon.location : l->text.length) - with.location)]
                                                 stringByReplacingOccurrencesOfString:@" failed" withString:@""] : @"";
        sub = [detail stringByReplacingOccurrencesOfString:@", +" withString:@" · +"];
        if (failed) bg = 0x1D1112, line = 0x4A2226;
        NSRange back = [detail rangeOfString:@" came back as "];
        if (!failed && back.location != NSNotFound && l->species) /* what it lent, and what it came back as */
            fromSp = [self speciesNamed:[detail substringToIndex:back.location]], intoSp = l->species, pic = fromSp ? 2 : 1;
        else pic = l->species ? 1 : 4, iconBg = failed ? 0x2A1416 : GOLD_BG, sym = @"arrow.left.arrow.right";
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
        drawIcon([self icon:fromSp shadow:NO], TL(ix, cy - 16, 32, 32), 0.55);
        arrow(ix + 33, cy - 6, 12, l->kind == EVENT_TRADE ? GOLD : VIOLET, 3);
        drawIcon([self icon:intoSp shadow:NO], TL(ix + 46, cy - 16, 32, 32), 1);
        pw = 78;
    } else if (pic == 3) {
        int b = l->badge >= 1 && l->badge <= 8 ? l->badge - 1 : 0;
        drawIcon([self trainer:LEADERS[b].picture], TL(ix - 10, cy - 32, 64, 64), 1);
        drawIcon(badges[b], TL(ix + 50, cy - 16, 32, 32), 1);
        pw = 82;
    } else if (pic == 4) {
        fill(TL(ix + 4, cy - 16, 32, 32), iconBg, 1, 9);
        drawIcon(symbol(sym, headColor == GOLD ? 0xF5B544 : headColor == PINK ? PINK : 0xB48CFF), TL(ix + 11, cy - 9, 18, 18), 1);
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

/* The back button the pages under the fleet share, at the header's left ("Fleet", or a run's stats' "Run 03"). Returns
   its right edge. */
- (CGFloat)drawBack:(NSString *)label { return [self drawBack:label x:41 y:38]; }
- (CGFloat)drawBack:(NSString *)label x:(CGFloat)x y:(CGFloat)y {
    NSFont *f = sans(14, 600);
    CGFloat w = 14 + 16 + 6 + widthOf(label, f, 0) + 14;
    NSRect back = TL(x, y, w, 44);
    box(back, GROUND, 1, LINE, 1, 10);
    chevron(x + 14, y + 14, 16, 2, TEXT, 2.4);
    text(label, f, TEXT, 0, x + 36, y + (44 - lineOf(f)) / 2, 0);
    [self hit:back what:HIT_BACK arg:0];
    return NSMaxX(back);
}

/* An outlined button in a header ("New game", "Stats"), ending at x = right; returns where it starts. */
- (CGFloat)button:(NSString *)label right:(CGFloat)right y:(CGFloat)y what:(int)what arg:(int)arg {
    NSFont *f = sans(15, 600);
    CGFloat w = widthOf(label, f, 0) + 34;
    NSRect b = TL(right - w, y, w, 44);
    edge(b, GHOST, 1, 10, 1);
    text(label, f, TEXT, 0, NSMidX(b), y + (44 - lineOf(f)) / 2, 1);
    [self hit:b what:what arg:arg];
    return NSMinX(b);
}

- (CGFloat)drawPokedex {
    /* Header: back, the title, how far the fleet has got between them, and each run's count. */
    panel(TL(24, 24, 1392, 72));
    CGFloat x = [self drawBack:@"Fleet"] + 18;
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
        [self tip:c kind:TIP_SPECIES run:0 arg:n];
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
    NSString *type = typeName(self.rom, sp.types[0]);
    if (sp.types[1] != sp.types[0]) type = [type stringByAppendingFormat:@" / %@", typeName(self.rom, sp.types[1])];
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
    bool inGame[2] = {false};
    for (int i = 0; i < count; i++) inGame[views[i].game] = true;
    for (int g = 0; g < 2 && py < NSMaxY(d) - 60; g++) {
        if (!inGame[g]) continue;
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
    CGFloat x = [self drawBack:@"Fleet"] + 18;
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
    CGFloat buttons = [self button:@"New game" right:1399 y:38 what:HIT_NEWGAME arg:v->index];
    buttons = [self button:@"Stats" right:buttons - 10 y:38 what:HIT_STATS arg:0];
    CGFloat right = [self drawControls:buttons - 18 y:38 gap:18 pause:paused ? @"Resume" : @"Pause"] - 18;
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
    } else if (b->trade || activity == BOT_TRADE) { /* a loan by link cable: "Trade GRAVELER for run 3's MACHOKE, and back" */
        NSString *what = @(b->tradeWhat), *goal = @(b->goal), *mine = nil, *theirs = nil;
        int partner = 0;
        NSScanner *scan = [NSScanner scannerWithString:what];
        if ([scan scanString:@"Trade " intoString:nil] && [scan scanUpToString:@" for run " intoString:&mine] && [scan scanString:@"for run" intoString:nil] && [scan scanInt:&partner] &&
            [scan scanString:@"'s " intoString:nil])
            [scan scanUpToString:@", and back" intoString:&theirs];
        int mineSp = mine ? [self speciesNamed:mine] : 0, theirsSp = theirs ? [self speciesNamed:theirs] : 0;
        int (^tradedInto)(int) = ^int(int sp) { /* what trading evolves it into, 0 if nothing */
            const DexTable *t = dexTable([self romFor:v]);
            for (int i = 0; sp && i < t->count; i++)
                if (t->sources[i].how == DEX_EVOLVE && t->sources[i].method == 5 && t->sources[i].from == sp) return t->sources[i].species;
            return 0;
        };
        NSDictionary * (^chipFor)(int, NSString *) = ^NSDictionary *(int sp, NSString *sub) {
            int nat = frNational(self.rom, sp);
            BOOL have = nat > 0 && nat <= 386 && v->owned[nat];
            return @{@"sp": @(sp), @"name": [self speciesName:sp], @"sub": [sub stringByAppendingString:have ? @" · in the Pokédex" : @" · new"], @"lit": @(!have)};
        };
        int mineInto = tradedInto(mineSp), theirsInto = tradedInto(theirsSp);
        BOOL linked = [goal hasPrefix:@"Trading "];
        NSRange colon = [goal rangeOfString:@": " options:NSBackwardsSearch];
        NSString *stage = linked && colon.location != NSNotFound ? [goal substringFromIndex:NSMaxRange(colon)] : nil;
        title = partner ? [NSString stringWithFormat:@"TRADE · WITH RUN %02d", partner] : @"TRADE", note = linked ? @"linked by cable" : b->tradeReady ? @"at the Cable Club" : @"a loan, both ways";
        if (mineSp) [chips addObject:@{@"sp": @(mineSp), @"name": [self speciesName:mineSp], @"sub": mineInto ? @"lent, back evolved" : @"lent, and back"}];
        if (mineInto) [chips addObject:chipFor(mineInto, @"back as")];
        if (theirsSp) [chips addObject:chipFor(theirsSp, @"borrowed")];
        if (theirsInto) [chips addObject:chipFor(theirsInto, @"evolves here")];
        if (partner > 0 && partner <= count)
            [rows addObject:@{@"k": @"With", @"v": [NSString stringWithFormat:@"Run %02d · %s, %s start", partner, GAMES[views[partner - 1].game].name, botStarterName(views[partner - 1].starter)]}];
        [rows addObject:@{@"k": @"Now", @"v": stage ? capitalized(stage) : b->tradeReady ? [NSString stringWithFormat:@"Waiting at the Cable Club for run %02d", partner] : [@"To a Pokémon Center's 2F: " stringByAppendingString:where]}];
        [rows addObject:@{@"k": @"Then", @"v": nextStep ? [@"Back to " stringByAppendingString:@(nextStep)] : @"Back to the game"}];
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
        /* hunting: the table it's hunting from (a rod's own when it fishes); else where it stands */
        int how = activity == BOT_HUNT ? b->huntHow : -1;
        int habitat = how == DEX_SURF ? FR_WATER : how == DEX_OLD_ROD ? FR_OLD_ROD : how == DEX_GOOD_ROD ? FR_GOOD_ROD : how == DEX_SUPER_ROD ? FR_SUPER_ROD
                    : how == DEX_ROCK_SMASH ? FR_ROCK_SMASH : v->state.surfing ? FR_WATER : FR_LAND;
        static NSString *const RODS[] = {@"Old Rod", @"Good Rod", @"Super Rod"};
        NSString *rod = habitat >= FR_OLD_ROD && habitat <= FR_SUPER_ROD ? RODS[habitat - FR_OLD_ROD] : nil;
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
        note = activity == BOT_HUNT ? [NSString stringWithFormat:@"%@new ones lit · %d%% of %@ here", rod ? [rod stringByAppendingString:@" · "] : @"", odds,
                                                                 rod ? @"bites" : @"battles"]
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
    BOOL linked = b->trade && !strncmp(b->goal, "Trading ", 8); /* the fleet's stepping this game and the other together */
    text(linked ? @"Linked by cable: the fleet plays both games in step" : @"No map on screen (a menu or a scene)", sans(14, 400), TEXT3, 0, x + w / 2, y + 90, 1);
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
        NSString *type = typeName(self.rom, m->types[t]);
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
        NSString *detail = me->power[i] ? [NSString stringWithFormat:@"%@ · power %d · PP %d%s", typeName(self.rom, me->moveType[i]), me->power[i], me->pp[i], me->pp[i] ? "" : " · none left"]
                                        : [NSString stringWithFormat:@"%@ · status · PP %d", typeName(self.rom, me->moveType[i]), me->pp[i]];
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
    NSString *capText = cap ? [NSString stringWithFormat:@"%s's top Pokémon Lv %d", LEADERS[g].title, gymTop[g]] : @"The League";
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
        BOOL active = v->battle.active && i == v->battle.partySlot;
        CGFloat rh = 2 + 6 + 24 + 4 + lineOf(hf) + 6;
        if (active) box(TL(x, y, w, rh), FLAME, 0.08, FLAME, 0.35, 10);
        CGFloat ry = y + 7;
        drawIcon([self icon:m->speciesId shadow:NO], TL(x + 9, ry - 4, 32, 32), 1);
        CGFloat ty = ry + (24 - lineOf(nf)) / 2;
        NSString *lv = [NSString stringWithFormat:@"Lv%d", m->level];
        CGFloat lw = text(lv, nf, SOFT, 0, x + w - 9, ty, 2), chip = 0;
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
        [self tip:TL(x, y, w, rh) kind:TIP_MON run:v->index arg:-1 - i];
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
        *detail = [NSString stringWithFormat:@"%s · top Pokémon Lv %d", LEADERS[g].city, gymTop[g]];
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
        if (leadersOpen) { /* each leader: picture, badge, when it came (play time) or what's next, and their top level */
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
                text([NSString stringWithFormat:@"top Lv %d", gymTop[k]], sans(11, 400), TEXT2, 0, mx, cy, 1);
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
        struct { NSString *label; int value; } totals[7] = {{@"Battles", t->battles}, {@"Trainers", t->trainerBattles}, {@"Wins", t->wins}, {@"Caught", t->caught},
                                                          {@"Evolved", t->evolutions}, {@"Blackouts", t->blackouts}, {@"Stuck", t->stuck}};
        NSFont *sf = sans(14, 400), *vf = pixel(14);
        CGFloat sx = x, sb = baseOf(sf, y);
        for (int k = 0; k < 7; k++) {
            sx += textAt([totals[k].label stringByAppendingString:@" "], sf, hex(TEXT2, 1), 0, sx, sb, 0);
            sx += textAt(number(totals[k].value), vf, hex(TEXT, 1), 0, sx, sb, 0) + 28;
        }
        y += lineOf(sf) + 17;
        height = y - top;
    }
    measuring = was;
    return top + height;
}
#pragma mark Stats: the fleet

/* How a game that blacked out was lost: "Lost to RIVAL TERRY's VENUSAUR Lv40", "Lost to a wild ZUBAT Lv8". */
- (NSString *)lostTo:(const StatsSummary *)s {
    NSString *who = @(s->foe);
    if (!s->foeSpecies) return who.length ? [@"Lost to " stringByAppendingString:who] : @"Blacked out";
    NSString *species = [self speciesName:s->foeSpecies];
    if (!who.length || [who hasPrefix:@"wild "]) return [NSString stringWithFormat:@"Lost to a wild %@ Lv%d", species, s->foeLevel];
    return [NSString stringWithFormat:@"Lost to %@'s %@ Lv%d", who, species, s->foeLevel];
}

/* A game in short, as the archive shows it: how it stands or how it ended, its badges, its team. h: the card's height
   (0 to learn it, which is what it returns). */
- (CGFloat)gameCard:(const StatsSummary *)s x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w h:(CGFloat)h label:(NSString *)label {
    NSString *status, *line1, *line2, *where = [self placeTight:s->map];
    unsigned fg, bg, line;
    if (s->end == STATS_BLACKOUT) status = @"BLACKED OUT", fg = PINK, bg = 0x2A1416, line = 0x3A2226, line1 = [self lostTo:s], line2 = where;
    else if (s->end == STATS_CHAMPION) {
        status = @"CHAMPION", fg = 0xFFD166, bg = GOLD_BG, line = 0x4A3F22;
        line1 = [NSString stringWithFormat:@"Champion at %@ played", hm(s->championAt)];
        line2 = [NSString stringWithFormat:@"Playing on: %@ · %@", where, hm(s->play)];
    } else if (s->end == STATS_ABANDONED) {
        status = @"RESTARTED", fg = TEXT2, bg = 0x1A1D24, line = LINE;
        line1 = [NSString stringWithFormat:@"%@ · %@ played", where, hm(s->play)], line2 = @"Left for a new game";
    } else {
        status = @"PLAYING", fg = LEAFGREEN, bg = 0x11291C, line = 0x24493A;
        line1 = [NSString stringWithFormat:@"%@ · %@ played", where, hm(s->play)];
        line2 = s->badges < 8 ? [NSString stringWithFormat:@"Next: %s", LEADERS[s->badges].title] : @"Next: the Elite Four";
    }
    NSFont *lf = pixel(11), *cf = pixel(9), *f1 = sans(13, 400), *f2 = sans(12, 400);
    CGFloat ix = x + 13, iw = w - 26, head = fmax(lineOf(lf), lineOf(cf) + 6), team = s->teamCount ? 32 + lineOf(cf) : 0;
    CGFloat need = 13 + head + 8 + 16 + 8 + wrapHeight(line1, f1, iw) + 8 + wrapHeight(line2, f2, iw) + (team ? 8 + team : 0) + 13;
    if (h <= 0) return need;
    box(TL(x, y, w, h), GROUND, 1, line, 1, 12);
    CGFloat cy = y + 13;
    text(label, lf, TEXT2, 1.5, ix, cy + (head - lineOf(lf)) / 2, 0);
    chip(status, cf, 1, fg, bg, ix + iw - widthOf(status, cf, 1) - 14, cy + (head - lineOf(cf) - 6) / 2, 7, 3, 6);
    cy += head + 8;
    for (int b = 0; b < 8; b++) drawIcon(badges[b], TL(ix + b * 18, cy, 16, 16), b < s->badges ? 1 : 0.15);
    cy += 16 + 8;
    cy += wrap(line1, f1, TEXT, ix, cy, iw, 0) + 8;
    cy += wrap(line2, f2, TEXT3, ix, cy, iw, 0);
    for (int i = 0; team && i < s->teamCount && i < 6; i++) {
        CGFloat mx = ix + i * 34;
        drawIcon([self icon:s->team[i].species shadow:NO], TL(mx, cy + 8, 32, 32), 1);
        text(@(s->team[i].level).stringValue, cf, TEXT2, 0, mx + 16, cy + 8 + 32, 1);
    }
    return h;
}

/* Archive cards (indexes into it) in a grid as wide as w, each row as tall as its tallest card. mixed: from more than
   one run, so each says whose. Returns where it ends. */
- (CGFloat)gameGrid:(NSArray<NSNumber *> *)list x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w mixed:(BOOL)mixed {
    int cols = MAX(1, (int)((w + 10) / 240));
    CGFloat cw = (w - (cols - 1) * 10) / cols;
    for (NSUInteger r = 0; r < list.count; r += cols) {
        CGFloat rh = 0;
        for (NSUInteger k = r; k < list.count && k < r + cols; k++) rh = fmax(rh, [self gameCard:&archive[list[k].intValue] x:0 y:0 w:cw h:0 label:@""]);
        for (NSUInteger k = r; k < list.count && k < r + cols; k++) {
            const StatsSummary *s = &archive[list[k].intValue];
            NSString *label = mixed ? [NSString stringWithFormat:@"RUN %02d · GAME %d", s->slot + 1, s->attempt] : [NSString stringWithFormat:@"GAME %d", s->attempt];
            NSRect c = TL(x + (k - r) * (cw + 10), y, cw, rh);
            [self gameCard:s x:NSMinX(c) y:y w:cw h:rh label:label];
            [self hit:c what:HIT_GAME arg:s->id];
        }
        y += rh + 10;
    }
    return list.count ? y - 10 : y;
}

/* What sets a slot apart, under its name in the archive. */
- (NSString *)noteFor:(int)slot {
    int blackouts[FLEET_MAX] = {0}, earlier = 0, live = views[slot].record.badges, furthest = 0, tied = 0, most = 0, fewest = INT_MAX;
    for (int k = 0; k < archiveCount; k++) {
        const StatsSummary *s = &archive[k];
        if (s->slot < 0 || s->slot >= count) continue;
        blackouts[s->slot] += s->end == STATS_BLACKOUT;
        if (s->slot == slot && s->id != views[slot].record.id && s->badges > earlier) earlier = s->badges;
    }
    for (int i = 0; i < count; i++) {
        int b = views[i].record.badges;
        if (b > furthest) furthest = b, tied = 0;
        else if (b == furthest && i != slot) tied++;
        most = MAX(most, blackouts[i]), fewest = MIN(fewest, blackouts[i]);
    }
    int ties = 0;
    for (int i = 0; i < count; i++) ties += blackouts[i] == blackouts[slot];
    if (live && live == furthest && !tied) return @"Furthest of any game";
    if (earlier > live) return [NSString stringWithFormat:@"One earlier game reached %d badge%s", earlier, earlier == 1 ? "" : "s"];
    if (most && blackouts[slot] == most) return [NSString stringWithFormat:@"Most blackouts (%d%s)", most, ties > 1 ? ", tied" : ""];
    if (most > fewest && blackouts[slot] == fewest) return [NSString stringWithFormat:@"Fewest blackouts (%d%s)", fewest, ties > 1 ? ", tied" : ""];
    return [NSString stringWithFormat:@"%d badge%s this game", live, live == 1 ? "" : "s"];
}

- (CGFloat)drawFleetStats {
    /* Header: back, the title, how many games; what a dashed box means, when there are any. */
    NSFont *tf = pixel(22), *sf = sans(13, 400);
    CGFloat inner = fmax(44, lineOf(tf) + 2 + lineOf(sf)), mid = 24 + 1 + 14 + inner / 2; /* padding 14 by 18 */
    panel(TL(24, 24, 1392, 2 + 28 + inner));
    CGFloat x = [self drawBack:@"Fleet" x:43 y:mid - 22] + 20;
    CGFloat ty = mid - (lineOf(tf) + 2 + lineOf(sf)) / 2;
    text(@"FLEET STATS", tf, TEXT, 3, x, ty, 0);
    text([NSString stringWithFormat:@"Every run, every game · %d game%s over %d slot%s", archiveCount, archiveCount == 1 ? "" : "s", count, count == 1 ? "" : "s"], sf, TEXT2, 0, x,
         ty + lineOf(tf) + 2, 0);
    BOOL partly = NO;
    for (int i = 0; i < count; i++) partly |= views[i].record.recordedSince > 0;
    if (partly) { /* a game the recorder joined part way: what came before it wasn't kept */
        NSFont *cf = pixel(9), *nf = sans(12, 400);
        CGFloat nw = widthOf(@"not kept", nf, 0), cw = widthOf(@"BEFORE THE RECORDER", cf, 1) + 12, ch = lineOf(cf) + 4, cx = 1397 - nw - 6 - cw;
        fill(TL(cx, mid - ch / 2, cw, ch), 0x1A1D24, 1, 5);
        dashed(TL(cx, mid - ch / 2, cw, ch), GHOST, 5, 1);
        text(@"BEFORE THE RECORDER", cf, TEXT2, 1, cx + 6, mid - ch / 2 + 2, 0);
        text(@"not kept", nf, TEXT2, 0, 1397, mid - lineOf(nf) / 2, 2);
    }
    CGFloat y = [self drawTotals:24 + 2 + 28 + inner + 20] + 20;
    y = [self drawShinies:y] + 20;
    y = [self drawRace:y] + 20;
    y = [self drawArchive:y] + 20;
    CGFloat left = [self drawRecords:24 y:y w:795.2], right = [self drawVersus:839.2 y:y w:576.8];
    right = [self drawDexRace:839.2 y:right + 20 w:576.8];
    y = fmax(left, right) + 20;
    left = [self drawLuck:24 y:y w:686], right = [self drawHead:730 y:y w:686];
    y = fmax(left, right) + 20;
    return [self drawNumbers:y];
}

/* Every shiny the games playing now have met, in its shiny colors: who met it, where, and whether it was caught (dim: it
   got away). None, no panel. */
- (CGFloat)drawShinies:(CGFloat)top {
    typedef struct { int run, species, map; BOOL caught; } Shiny;
    Shiny shown[FLEET_MAX * STATS_SHINIES], *all = shown; /* (a block can't take an array) */
    int found = 0;
    for (int i = 0; i < count; i++)
        for (int k = 0; haveGame[i] && k < MIN(games[i]->shinyCount, STATS_SHINIES); k++)
            shown[found++] = (Shiny){i, games[i]->shinies[k].species, games[i]->shinies[k].map, games[i]->shinies[k].caught};
    if (!found) return top - 20;
    return [self panelAt:24 y:top width:1392 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        int caught = 0;
        for (int k = 0; k < found; k++) caught += all[k].caught;
        y += sectionHead(@"SHINY CASE", [NSString stringWithFormat:@"%d met by the games playing now · %d caught · 1 in 8,192 each", found, caught], sans(13, 400), x, y, w) + 14;
        NSFont *nf = pixel(13), *sf = sans(12, 400);
        CGFloat gap = 12, cw = 200, ch = 8 + 128 + 6 + lineOf(nf) + 4 + lineOf(sf) * 2 + 10;
        int across = MAX(1, (int)((w + gap) / (cw + gap)));
        for (int k = 0; k < found; k++) {
            CGFloat cx = x + (k % across) * (cw + gap), cy = y + (k / across) * (ch + gap);
            box(TL(cx, cy, cw, ch), GOLD_BG, all[k].caught ? 1 : 0.5, all[k].caught ? GOLD : LINE, 1, 12);
            drawIcon([self front:all[k].species shiny:YES white:NO], TL(cx + cw / 2 - 64, cy + 8, 128, 128), all[k].caught ? 1 : 0.35);
            char sn[16] = "";
            frSpeciesName(self.rom, all[k].species, sn);
            CGFloat ty = cy + 8 + 128 + 6;
            text(@(sn), nf, all[k].caught ? GOLD : TEXT3, 1.5, cx + cw / 2, ty, 1);
            ty += lineOf(nf) + 4;
            text([NSString stringWithFormat:@"Run %02d · %@", all[k].run + 1, all[k].caught ? @"caught" : @"got away"], sf, TEXT2, 0, cx + cw / 2, ty, 1);
            text(fit([self place:all[k].map], sf, 0, cw - 16), sf, TEXT3, 0, cx + cw / 2, ty + lineOf(sf), 1);
        }
        return y + (found + across - 1) / across * (ch + gap) - gap;
    }];
}

/* The fleet's totals, nine tiles across. */
- (CGFloat)drawTotals:(CGFloat)y {
    int live = 0, champions = 0, blackouts = 0, best = 0, battles = 0, trainers = 0, caught = 0, stalls = 0, evolved = 0, owned = 0, seen = 0, wild = 0, shinies = 0;
    for (int k = 0; k < archiveCount; k++) {
        const StatsSummary *s = &archive[k];
        champions += s->end == STATS_CHAMPION, blackouts += s->end == STATS_BLACKOUT, best = MAX(best, s->badges);
        battles += s->battles, trainers += s->trainerBattles, caught += s->captures, stalls += s->stalls, wild += s->wildBattles, shinies += s->shinies;
    }
    int furthest = -1;
    for (int i = 0; i < count; i++) {
        live += views[i].record.id > 0, evolved += views[i].stats.evolutions;
        if (views[i].record.id > 0 && (furthest < 0 || views[i].record.badges > views[furthest].record.badges)) furthest = i;
    }
    for (int n = 1; n <= 151; n++) {
        bool o = false, s = false;
        for (int i = 0; i < count; i++) o |= views[i].owned[n], s |= views[i].seen[n] || views[i].owned[n];
        owned += o, seen += s;
    }
    NSMutableArray *nowHolders = [NSMutableArray new], *earlier = [NSMutableArray new], *holders = [NSMutableArray new]; /* who has the most badges */
    for (int k = 0; k < archiveCount && best; k++) {
        const StatsSummary *s = &archive[k];
        BOOL now = s->slot >= 0 && s->slot < count && views[s->slot].record.id == s->id;
        if (s->badges == best) [now ? nowHolders : earlier addObject:[NSString stringWithFormat:@"%02d", s->slot + 1]];
    }
    if (nowHolders.count) [holders addObject:[NSString stringWithFormat:@"Run%@ %@ now", nowHolders.count > 1 ? @"s" : @"", [nowHolders componentsJoinedByString:@" and "]]];
    if (earlier.count) [holders addObject:[NSString stringWithFormat:@"an earlier Run %@", earlier.lastObject]];
    NSString *championNote = champions ? @"the Hall of Fame's" : furthest >= 0 ? [NSString stringWithFormat:@"Run %02d is at %@", furthest + 1, [self placeShort:views[furthest].record.map]] : @"none yet";
    struct { NSString *label, *value, *sub; unsigned color; } t[9] = {
        {@"GAMES", @(archiveCount).stringValue, [NSString stringWithFormat:@"%d playing · %d ended", live, MAX(0, archiveCount - live)], TEXT},
        {@"CHAMPIONS", @(champions).stringValue, championNote, 0xFFD166},
        {@"BLACKOUTS", @(blackouts).stringValue, blackouts ? @"every one ended a game" : @"none yet", RED},
        {@"BEST", [NSString stringWithFormat:@"%d badge%s", best, best == 1 ? "" : "s"], holders.count ? [holders componentsJoinedByString:@" · "] : @"none yet", AMBER},
        {@"BATTLES", number(battles), [NSString stringWithFormat:@"%@ wild · %@ trainers", number(wild), number(trainers)], TEXT},
        {@"CAUGHT", number(caught), [NSString stringWithFormat:@"%d more by evolving", evolved], CYAN},
        {@"FLEET DEX", [NSString stringWithFormat:@"%d/151", owned], [NSString stringWithFormat:@"%d seen", seen], CYAN},
        {@"STALLS", number(stalls), stalls ? @"every one repaired" : @"none yet", AMBER},
        {@"SHINIES", @(shinies).stringValue, [NSString stringWithFormat:@"in %@ wild · 1 in 8,192 each", number(wild)], 0xFFD166}};
    NSFont *lf = pixel(10), *vf = pixel(26), *nf = sans(12, 400);
    CGFloat w = (1392 - 80) / 9.0, h = 0;
    for (int i = 0; i < 9; i++) h = fmax(h, 15 + lineOf(lf) + 4 + wrapHeight(t[i].value, vf, w - 34) + 4 + wrapHeight(t[i].sub, nf, w - 34) + 15);
    for (int i = 0; i < 9; i++) {
        CGFloat tx = 24 + i * (w + 10), cy = y + 15;
        box(TL(tx, y, w, h), PANEL, 1, LINE, 1, 14);
        text(t[i].label, lf, TEXT2, 1.5, tx + 17, cy, 0);
        cy += lineOf(lf) + 4;
        cy += wrap(t[i].value, vf, t[i].color, tx + 17, cy, w - 34, 0) + 4;
        wrap(t[i].sub, nf, TEXT3, tx + 17, cy, w - 34, 0);
    }
    return y + h;
}

/* Each slot's current game: badges against play time. A game the recorder joined part way starts where it joined, a
   dotted line up to the badges it already had. */
- (CGFloat)drawRace:(CGFloat)top {
    return [self panelAt:24 y:top width:1392 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        BOOL partly = NO;
        double hours = 1;
        for (int i = 0; i < count; i++) partly |= views[i].record.recordedSince > 0, hours = fmax(hours, views[i].record.play / 3600.0);
        y += sectionHead(@"THE RACE · BADGES OVER PLAY TIME", partly ? @"This game of each slot · dotted: badges earned before times were kept" : @"This game of each slot",
                         sans(13, 400), x, y, w) + 14;
        NSFont *af = pixel(10);
        CGFloat ch = 300, cx = x + 28, cw = w - 28;
        for (int k = 0; k <= 4; k++) text(@(8 - 2 * k).stringValue, af, TEXT3, 0, x + 18, y + k * (ch - lineOf(af)) / 4, 2);
        fill(TL(cx, y, 1, ch), 0x2B3140, 1, 0);
        fill(TL(cx, y + ch - 1, cw, 1), 0x2B3140, 1, 0);
        for (int k = 1; k <= 3; k++) fill(TL(cx + 1, y + (ch - 1) * k / 4, cw - 1, 1), 0x1A1E27, 1, 0);
        static const int steps[] = {1, 2, 3, 6, 12, 24, 48, 96};
        int step = 96;
        for (int k = 0; k < 8; k++)
            if (ceil(hours / steps[k]) <= 7) {
                step = steps[k];
                break;
            }
        int ticks = MAX(1, (int)ceil(hours / step));
        double span = ticks * step;
        CGFloat px = cx + 2, pw = cw - 3, py = y + 1, ph = ch - 3; /* the lines' centers */
        CGFloat (^X)(double) = ^CGFloat(double h) { return px + h / span * pw; };
        CGFloat (^Y)(double) = ^CGFloat(double b) { return py + (1 - b / 8) * ph; };
        for (int i = 0; i < count; i++) {
            const StatsSummary *s = &views[i].record;
            if (s->id <= 0) continue;
            unsigned c = runColor(i);
            double t[8];
            int n = 0;
            for (int b = 0; b < 8; b++)
                if (s->badgeAt[b]) t[n++] = s->badgeAt[b] / 3600.0;
            for (int a = 0; a < n; a++) /* in the order they came */
                for (int b = a + 1; b < n; b++)
                    if (t[b] < t[a]) {
                        double swap = t[a];
                        t[a] = t[b], t[b] = swap;
                    }
            int pre = MAX(0, s->badges - n), held = pre;
            double from = s->recordedSince / 3600.0;
            BOOL fromStart = !s->recordedSince && !pre;
            if (!fromStart && pre && !measuring) {
                NSBezierPath *p = [NSBezierPath bezierPath];
                [p moveToPoint:NSMakePoint(X(from), Y(0))], [p lineToPoint:NSMakePoint(X(from), Y(pre))];
                CGFloat dash[2] = {2, 2};
                [p setLineDash:dash count:2 phase:0];
                p.lineWidth = 2;
                [hex(c, 0.5) setStroke];
                [p stroke];
            }
            NSBezierPath *p = [NSBezierPath bezierPath];
            [p moveToPoint:NSMakePoint(X(from), Y(held))];
            for (int k = 0; k < n; k++) [p lineToPoint:NSMakePoint(X(t[k]), Y(held))], held++, [p lineToPoint:NSMakePoint(X(t[k]), Y(held))];
            [p lineToPoint:NSMakePoint(X(s->play / 3600.0), Y(held))];
            if (!measuring) p.lineWidth = 2, p.lineJoinStyle = NSLineJoinStyleMiter, [hex(c, 1) setStroke], [p stroke];
            for (int k = fromStart ? 0 : -1; k < n; k++) {
                CGFloat dx = X(k < 0 ? from : t[k]), dy = Y(pre + k + 1);
                dot(dx - 6.5, dy - 6.5, 13, PANEL);
                dot(dx - 4.5, dy - 4.5, 9, c);
            }
            text([NSString stringWithFormat:@"R%02d", i + 1], af, c, 1, X(s->play / 3600.0) + 8, Y(held) - lineOf(af) / 2, 0);
        }
        y += ch + 6;
        /* the hours along the bottom, spread like the design's (space-between) */
        CGFloat widths = 0;
        for (int k = 0; k <= ticks; k++) widths += widthOf([NSString stringWithFormat:@"%dh", k * step], af, 0);
        CGFloat gap = ticks ? (cw - widths) / ticks : 0, lx = cx;
        for (int k = 0; k <= ticks; k++) lx += text([NSString stringWithFormat:@"%dh", k * step], af, TEXT3, 0, lx, y, 0) + gap;
        y += lineOf(af) + 14;
        NSFont *kf = sans(13, 400);
        CGFloat kx = x;
        for (int i = 0; i < count; i++) {
            NSString *label = [NSString stringWithFormat:@"Run %02d · %s", i + 1, GAMES[views[i].game].name];
            CGFloat iw = 14 + 6 + widthOf(label, kf, 0);
            if (kx + iw > x + w) kx = x, y += lineOf(kf) + 8;
            fill(TL(kx, y + lineOf(kf) / 2 - 1.5, 14, 3), runColor(i), 1, 0);
            text(label, kf, TEXT2, 0, kx + 20, y, 0);
            kx += iw + 18;
        }
        return y + lineOf(kf);
    }];
}

/* Every game kept: by slot (each slot's games in a row), by badges, or by how it ended. */
- (CGFloat)drawArchive:(CGFloat)top {
    return [self panelAt:24 y:top width:1392 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        NSFont *tf = pixel(13), *nf = sans(13, 400);
        CGFloat tb = baseOf(tf, 0), nb = baseOf(nf, 0), base = fmax(tb, nb);
        textAt(@"THE ARCHIVE · EVERY GAME EVER PLAYED", tf, hex(TEXT2, 1), 2, x, y + base, 0);
        NSString *sorts[3] = {@"by slot", @"by badges", @"by how it ended"};
        CGFloat sx = x + w;
        for (int k = 2; k >= 0; k--) {
            CGFloat sw = widthOf(sorts[k], nf, 0);
            sx -= sw;
            textAt(sorts[k], nf, hex(k == archiveSort ? TEXT : TEXT2, 1), 0, sx, y + base, 0);
            if (k == archiveSort) fill(TL(sx, y + base + 3, sw, 1), ACCENT, 1, 0);
            [self hit:TL(sx - 4, y, sw + 8, base + 8) what:HIT_SORT arg:k];
            sx -= widthOf(k ? @" · " : @"Sort: ", nf, 0);
            textAt(k ? @" · " : @"Sort: ", nf, hex(TEXT2, 1), 0, sx, y + base, 0);
        }
        y += base + fmax(lineOf(tf) - tb, lineOf(nf) - nb) + 16;
        if (!archiveCount) {
            text(@"No games kept yet: each one shows up here as it starts.", sans(13, 400), TEXT3, 0, x, y, 0);
            return y + lineOf(sans(13, 400));
        }
        if (archiveSort) { /* every game in one grid */
            NSMutableArray<NSNumber *> *list = [NSMutableArray new];
            for (int k = 0; k < archiveCount; k++) [list addObject:@(k)];
            static const int order[4] = {0, 2, 1, 3}; /* STATS_PLAYING, _BLACKOUT, _CHAMPION, _ABANDONED: playing, champions, blackouts, the rest */
            const StatsSummary *a = archive;
            int by = archiveSort;
            [list sortUsingComparator:^NSComparisonResult(NSNumber *p, NSNumber *q) {
                const StatsSummary *s = &a[p.intValue], *t = &a[q.intValue];
                int ks = by == 1 ? -s->badges : order[s->end & 3], kt = by == 1 ? -t->badges : order[t->end & 3];
                return ks != kt ? (ks < kt ? NSOrderedAscending : NSOrderedDescending) : s->id > t->id ? NSOrderedAscending : NSOrderedDescending;
            }];
            return [self gameGrid:list x:x y:y w:w mixed:YES];
        }
        for (int slot = 0; slot < count; slot++) {
            NSMutableArray<NSNumber *> *list = [NSMutableArray new];
            for (int k = 0; k < archiveCount; k++)
                if (archive[k].slot == slot) [list addObject:@(k)];
            /* its name, game, starter and what sets it apart; then its games, oldest first */
            CGFloat cy = y + 4;
            text([NSString stringWithFormat:@"RUN %02d", slot + 1], pixel(14), TEXT, 2, x, cy, 0);
            cy += lineOf(pixel(14)) + 4;
            text(@(GAMES[views[slot].game].name), sans(13, 600), gameColor(views[slot].game), 0, x, cy, 0);
            cy += lineOf(sans(13, 600)) + 4;
            drawIcon([self icon:(int[]){1, 7, 4}[views[slot].starter] shadow:NO], TL(x - 4, cy, 32, 32), 1);
            text(@(botStarterName(views[slot].starter)), sans(12, 400), TEXT2, 0, x + 32, cy + (32 - lineOf(sans(12, 400))) / 2, 0);
            cy += 32 + 4;
            cy += wrap([self noteFor:slot], sans(12, 400), TEXT3, x, cy, 150, 0);
            CGFloat end = y + 4 + lineOf(sans(13, 400));
            if (list.count) end = [self gameGrid:list x:x + 162 y:y w:w - 162 mixed:NO];
            else text(@"Nothing kept yet", sans(13, 400), TEXT3, 0, x + 162, y + 4, 0);
            y = fmax(cy, end) + 16;
        }
        return y - 16;
    }];
}

/* The fleet's records: who holds each, and who's next. */
- (CGFloat)drawRecords:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        y += sectionHead(@"THE RECORD BOOK", @"A broken record goes to the live feed", sans(12, 400), x, y, w) + 4 + 8;
        static NSString *names[RECORD_KINDS] = {@"Most badges in a game", @"", @"Fastest Champion", @"Highest level", @"Biggest Pokédex in a game", @"Most steps",
                                                @"Most Pokémon Center visits", @"Most ledges jumped", @"Most Safari Zone trips", @"Most blackouts", @"Luckiest catch",
                                                @"Longest stall-free stretch"};
        int fastest[2] = {0, 0}; /* the two highest badges anyone has a time for */
        for (int r = 0; r < records.recordCount; r++)
            if (records.records[r].what == RECORD_FASTEST_BADGE && records.records[r].game) fastest[0] = fastest[1], fastest[1] = records.records[r].n;
        NSFont *wf = sans(14, 400), *rf = pixel(11), *vf = pixel(14), *nf = sans(12, 400);
        CGFloat fr = w - 90 - 24, c1 = fr * 1.4 / 2.4, c3 = fr - c1;
        int rows = 0;
        for (int r = 0; r < records.recordCount; r++) {
            const StatsRecord *rec = &records.records[r];
            if (!rec->game || (rec->what == RECORD_FASTEST_BADGE && rec->n != fastest[0] && rec->n != fastest[1])) continue;
            BOOL timed = rec->what == RECORD_FASTEST_BADGE || rec->what == RECORD_FASTEST_CHAMPION || rec->what == RECORD_STALL_FREE;
            NSString *what = rec->what == RECORD_FASTEST_BADGE ? [NSString stringWithFormat:@"Fastest %@ badge", ordinal(rec->n)] : names[rec->what];
            NSString *value = timed ? hm((uint32_t)rec->value) : rec->what == RECORD_LEVEL ? [NSString stringWithFormat:@"Lv %lld", rec->value] : number((long)rec->value);
            NSString *note = @"";
            const StatsSummary *holder = NULL;
            for (int k = 0; k < archiveCount; k++)
                if (archive[k].id == rec->game) holder = &archive[k];
            if (rec->what == RECORD_LUCKY && holder) {
                value = holder->luckyEncounters == 1 ? @"1st try" : [NSString stringWithFormat:@"%u tries", holder->luckyEncounters];
                note = [NSString stringWithFormat:@"%@ at %d%%", [self speciesName:holder->luckySpecies], holder->luckyOdds];
            } else if (rec->what == RECORD_LEVEL) note = [self speciesName:rec->species];
            else if (rec->what == RECORD_STALL_FREE) note = @"of play time";
            else if (rec->game2) {
                NSString *second = timed ? hm((uint32_t)rec->value2) : number((long)rec->value2);
                note = rec->value2 == rec->value ? [NSString stringWithFormat:@"tied with Run %02d", rec->slot2 + 1] : [NSString stringWithFormat:@"Run %02d %@", rec->slot2 + 1, second];
            } else if (timed) note = @"the only one so far";
            BOOL earlier = rec->what != RECORD_BLACKOUTS && rec->slot >= 0 && rec->slot < count && views[rec->slot].record.id != rec->game;
            if (earlier) note = note.length ? [@"an earlier game · " stringByAppendingString:note] : @"an earlier game";
            CGFloat rh = fmax(lineOf(wf), fmax(lineOf(rf), fmax(lineOf(vf), lineOf(nf))));
            fill(TL(x, y, w, 1), ROW_LINE, 1, 0);
            CGFloat cy = y + 1 + 9, base = cy + rh / 2 + (wf.ascender + wf.descender) / 2;
            textAt(fit(what, wf, 0, c1), wf, hex(TEXT, 1), 0, x, base, 0);
            text([NSString stringWithFormat:@"RUN %02d", rec->slot + 1], rf, runColor(rec->slot), 1, x + c1 + 12, cy + (rh - lineOf(rf)) / 2, 0);
            CGFloat nw = textAt(fit(note, nf, 0, c3 - widthOf(value, vf, 0) - 6), nf, hex(TEXT3, 1), 0, x + w, base, 2);
            textAt(value, vf, hex(TEXT, 1), 0, x + w - nw - (nw ? 5 : 0), base, 2);
            y += 1 + 9 + rh + 9 + 8;
            rows++;
        }
        if (!rows) text(@"No records yet: the first games set them.", sans(13, 400), TEXT3, 0, x, y, 0), y += lineOf(sans(13, 400)) + 8;
        return y - 8;
    }];
}

/* FireRed against LeafGreen, and the three starters, over every game. */
- (CGFloat)drawVersus:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        text(@"HEAD TO HEAD", pixel(13), TEXT2, 2, x, y, 0);
        y += lineOf(pixel(13)) + 12;
        int played[2] = {0}, blackouts[2] = {0}, best[2] = {0}, battles[2] = {0}, caught[2] = {0};
        int sGames[3] = {0}, sBlackouts[3] = {0}, sBest[3] = {0};
        for (int k = 0; k < archiveCount; k++) {
            const StatsSummary *s = &archive[k];
            int g = s->game & 1, st = s->starter >= 0 && s->starter < 3 ? s->starter : 0;
            played[g]++, blackouts[g] += s->end == STATS_BLACKOUT, best[g] = MAX(best[g], s->badges), battles[g] += s->battles, caught[g] += s->captures;
            sGames[st]++, sBlackouts[st] += s->end == STATS_BLACKOUT, sBest[st] = MAX(sBest[st], s->badges);
        }
        NSFont *gf = pixel(13), *vf = pixel(16), *wf = sans(12, 400);
        text(@"FIRERED", gf, FIRERED, 0, x, y, 0);
        text(@"LEAFGREEN", gf, LEAFGREEN, 0, x + w, y, 2);
        y += lineOf(gf) + 8;
        struct { NSString *what; int l, r; } rows[5] = {{@"games", played[0], played[1]}, {@"blackouts", blackouts[0], blackouts[1]}, {@"best badges", best[0], best[1]},
                                                       {@"battles", battles[0], battles[1]}, {@"caught", caught[0], caught[1]}};
        for (int r = 0; r < 5; r++) {
            CGFloat rh = fmax(lineOf(vf), lineOf(wf)), base = y + rh / 2 + (vf.ascender + vf.descender) / 2;
            textAt(number(rows[r].l), vf, hex(PINK, 1), 0, x, base, 0);
            textAt(rows[r].what, wf, hex(TEXT2, 1), 0, x + w / 2, y + rh / 2 + (wf.ascender + wf.descender) / 2, 1);
            textAt(number(rows[r].r), vf, hex(0x7FDCA2, 1), 0, x + w, base, 2);
            y += rh + 8;
        }
        y -= 8; /* the last row's bottom; then a rule, 16 either side */
        fill(TL(x, y + 16, w, 1), ROW_LINE, 1, 0);
        y += 16 + 1 + 16;
        /* the starters: their games, blackouts, best, and the lessons their runs carry */
        CGFloat cw = (w - 16) / 3, ch = 0;
        NSFont *nf = pixel(12), *lf = sans(11, 400);
        NSString *lessons[3];
        for (int st = 0; st < 3; st++) {
            const Bot *b = NULL;
            for (int i = 0; i < count && !b; i++)
                if (views[i].starter == st) b = &views[i].bot;
            NSMutableArray *parts = [NSMutableArray new];
            if (b && b->lostCount) [parts addObject:[NSString stringWithFormat:@"%d to answer", b->lostCount]];
            if (b && b->healAt > 40) [parts addObject:[NSString stringWithFormat:@"heals at %d%%", b->healAt]];
            if (b && b->runAt > 25) [parts addObject:[NSString stringWithFormat:@"runs at %d%%", b->runAt]];
            lessons[st] = parts.count ? [parts componentsJoinedByString:@", "] : @"no lessons yet";
            ch = fmax(ch, 10 + 48 + 4 + lineOf(nf) + 4 + lineOf(wf) * 2 + 4 + wrapHeight(lessons[st], lf, cw - 20) + 10);
        }
        for (int st = 0; st < 3; st++) {
            CGFloat cx = x + st * (cw + 8), cy = y + 10, mid = cx + cw / 2;
            fill(TL(cx, y, cw, ch), GROUND, 1, 12);
            drawIcon([self icon:(int[]){1, 7, 4}[st] shadow:NO], TL(mid - 24, cy, 48, 48), 1);
            cy += 48 + 4;
            text(@(botStarterName(st)).uppercaseString, nf, TEXT, 0, mid, cy, 1);
            cy += lineOf(nf) + 4;
            text([NSString stringWithFormat:@"%d game%s · %d blackout%s", sGames[st], sGames[st] == 1 ? "" : "s", sBlackouts[st], sBlackouts[st] == 1 ? "" : "s"], wf, TEXT2, 0, mid, cy, 1);
            cy += lineOf(wf) + 4;
            text([NSString stringWithFormat:@"best %d badge%s", sBest[st], sBest[st] == 1 ? "" : "s"], wf, TEXT2, 0, mid, cy, 1);
            cy += lineOf(wf) + 4;
            wrap(lessons[st], lf, LILAC, cx + 10, cy, cw - 20, 1);
        }
        return y + ch;
    }];
}

/* Each run's Kanto Pokédex against the fleet's between them. */
- (CGFloat)drawDexRace:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        y += sectionHead(@"POKÉDEX RACE", @"Kanto 151 · this game", sans(12, 400), x, y, w) + 10;
        int owned[FLEET_MAX] = {0}, fleet = 0, order[FLEET_MAX];
        for (int n = 1; n <= 151; n++) {
            bool any = false;
            for (int i = 0; i < count; i++) owned[i] += views[i].owned[n], any |= views[i].owned[n];
            fleet += any;
        }
        for (int i = 0; i < count; i++) order[i] = i;
        for (int a = 0; a < count; a++)
            for (int b = a + 1; b < count; b++)
                if (owned[order[b]] > owned[order[a]]) {
                    int t = order[a];
                    order[a] = order[b], order[b] = t;
                }
        NSFont *lf = pixel(11), *nf = pixel(12);
        CGFloat rh = fmax(8, fmax(lineOf(lf), lineOf(nf)));
        for (int r = -1; r < count; r++) {
            int i = r < 0 ? -1 : order[r], n = r < 0 ? fleet : owned[i];
            unsigned c = r < 0 ? TEXT : runColor(i);
            text(r < 0 ? @"FLEET" : [NSString stringWithFormat:@"RUN %02d", i + 1], lf, c, 0, x, y + (rh - lineOf(lf)) / 2, 0);
            bar(TL(x + 74, y + rh / 2 - 4, w - 74 - 50, 8), n / 151.0, c);
            text(@(n).stringValue, nf, TEXT, 0, x + w, y + (rh - lineOf(nf)) / 2, 2);
            y += rh + 10;
        }
        return y - 10;
    }];
}

/* Catches against their odds: how many encounters each took, against the 100 / odds expected. */
- (CGFloat)drawLuck:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        text(@"LUCK METER", pixel(13), TEXT2, 2, x, y, 0);
        y += lineOf(pixel(13)) + 10;
        text(@"Encounters a catch took, against what its odds said to expect", sans(13, 400), TEXT2, 0, x, y, 0);
        y += lineOf(sans(13, 400)) + 10;
        typedef struct { int run, n; double luck; } Catch;
        Catch all[FLEET_MAX * 151];
        int found = 0;
        for (int i = 0; i < count; i++) {
            if (!haveGame[i]) continue;
            for (int n = 1; n <= 151; n++) {
                const StatsSpecies *sp = &games[i]->species[n];
                if (sp->caught.real && sp->how == GOT_WILD && sp->odds && sp->odds <= 100 && sp->encountersToCatch) /* (a chance over 100% isn't one) */
                    all[found++] = (Catch){i, n, log2(sp->encountersToCatch * sp->odds / 100.0)};
            }
        }
        for (int a = 0; a < found; a++) /* the furthest from what was expected, either way */
            for (int b = a + 1; b < found; b++)
                if (fabs(all[b].luck) > fabs(all[a].luck)) {
                    Catch t = all[a];
                    all[a] = all[b], all[b] = t;
                }
        NSFont *nf = pixel(12), *sf = sans(12, 400);
        CGFloat rh = fmax(36, lineOf(nf) + 2 + lineOf(sf));
        for (int k = 0; k < found && k < 5; k++) {
            const StatsSpecies *sp = &games[all[k].run]->species[all[k].n];
            double luck = all[k].luck;
            unsigned c = luck < -0.6 ? GREEN : luck > 0.6 ? RED : AMBER;
            drawIcon([self icon:all[k].n shadow:NO], TL(x, y + rh / 2 - 18, 36, 36), 1);
            CGFloat tx = x + 46, ty = y + (rh - lineOf(nf) - 2 - lineOf(sf)) / 2;
            CGFloat nw = text([self speciesName:all[k].n], nf, TEXT, 0, tx, ty, 0);
            text([NSString stringWithFormat:@" · RUN %02d", all[k].run + 1], nf, TEXT3, 0, tx + nw, ty, 0);
            text(fit([NSString stringWithFormat:@"%@ · %d%%", [self place:sp->caughtMap], sp->odds], sf, 0, w - 46 - 130), sf, TEXT2, 0, tx, ty + lineOf(nf) + 2, 0);
            NSString *took = sp->encountersToCatch == 1 ? @"found on the 1st" : [NSString stringWithFormat:@"%u tries · ~%.0f expected", sp->encountersToCatch, 100.0 / sp->odds];
            CGFloat my = y + (rh - lineOf(sf) - 4 - 6) / 2;
            text(took, sf, c, 0, x + w, my, 2);
            CGFloat mx = x + w - 110, my2 = my + lineOf(sf) + 4;
            fill(TL(mx, my2, 110, 6), TRACK, 1, 3);
            fill(TL(mx + 55, my2 - 3, 1, 12), TEXT3, 1, 0);
            dot(mx + 55 + fmax(-1, fmin(1, luck / 4)) * 50 - 5, my2 - 2, 10, c);
            y += rh + 10;
        }
        if (!found) text(@"No wild catches recorded yet.", sans(13, 400), TEXT3, 0, x, y, 0), y += lineOf(sans(13, 400)) + 10;
        text(@"Left of the line: luckier than the odds", sans(12, 400), TEXT3, 0, x, y, 0);
        return y + lineOf(sans(12, 400));
    }];
}

/* A bar of the bot's time by activity, with its key; returns where it ends. */
- (CGFloat)activityBar:(const uint32_t *)frames x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w {
    double sum[9] = {0}, total = 0;
    for (int a = 0; a < STATS_ACTIVITIES; a++) sum[actGroup(a)] += frames[a], total += frames[a];
    if (total <= 0) {
        text(@"Nothing timed yet.", sans(12, 400), TEXT3, 0, x, y, 0);
        return y + lineOf(sans(12, 400));
    }
    int shown = 0;
    for (int g = 0; g < 9; g++) shown += sum[g] > 0;
    if (!measuring) {
        [NSGraphicsContext saveGraphicsState];
        [[NSBezierPath bezierPathWithRoundedRect:TL(x, y, w, 14) xRadius:5 yRadius:5] addClip];
        CGFloat bx = x, room = w - 2 * (shown - 1);
        for (int g = 0; g < 9; g++) {
            if (sum[g] <= 0) continue;
            CGFloat bw = room * sum[g] / total;
            fill(TL(bx, y, bw, 14), ACTS[g].color, 1, 0);
            bx += bw + 2;
        }
        [NSGraphicsContext restoreGraphicsState];
    }
    y += 14 + 6;
    NSFont *kf = sans(12, 400);
    CGFloat kx = x;
    for (int g = 0; g < 9; g++) {
        NSString *label = [NSString stringWithFormat:@" %s %.0f%%", ACTS[g].name, 100 * sum[g] / total];
        CGFloat iw = widthOf(@"■", kf, 0) + widthOf(label, kf, 0);
        if (kx + iw > x + w) kx = x, y += lineOf(kf) + 4;
        kx += text(@"■", kf, ACTS[g].color, 0, kx, y, 0);
        kx += text(label, kf, TEXT2, 0, kx, y, 0) + 12;
    }
    return y + lineOf(kf);
}

/* The lessons a starter's runs carry, in words. */
- (NSString *)lessonsOf:(const Bot *)b {
    NSMutableArray *parts = [NSMutableArray new];
    for (int k = 0; k < b->lostCount && k < 2; k++) {
        char who[32];
        frTrainerName(self.rom, b->lostTo[k][0], who);
        NSString *line = [NSString stringWithFormat:@"%@'s %@", titled(who), [self speciesName:b->lostTo[k][1]]];
        if (b->lostTo[k][2]) line = [line stringByAppendingFormat:@": %@ answers", [self speciesName:b->lostTo[k][2]]];
        [parts addObject:line];
    }
    if (b->lostCount > 2) [parts addObject:[NSString stringWithFormat:@"%d more", b->lostCount - 2]];
    if (b->healAt > 40) [parts addObject:[NSString stringWithFormat:@"heal at %d%%", b->healAt]];
    if (b->runAt > 25) [parts addObject:[NSString stringWithFormat:@"run at %d%%", b->runAt]];
    return parts.count ? [parts componentsJoinedByString:@" · "] : @"nothing yet";
}

/* The bot itself: its time, its stalls and heal trips, the lessons it carries. */
- (CGFloat)drawHead:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        text(@"INSIDE THE BOT'S HEAD", pixel(13), TEXT2, 2, x, y, 0);
        y += lineOf(pixel(13)) + 12;
        NSFont *nf = sans(13, 400);
        text(@"A day in its life · every run, this game", nf, TEXT2, 0, x, y, 0);
        y += lineOf(nf) + 6;
        uint32_t frames[STATS_ACTIVITIES] = {0};
        for (int i = 0; i < count; i++)
            for (int a = 0; haveGame[i] && a < STATS_ACTIVITIES; a++) frames[a] += games[i]->activity[a];
        y = [self activityBar:frames x:x y:y w:w] + 12;
        fill(TL(x, y, w, 1), ROW_LINE, 1, 0);
        y += 1 + 12;
        text(@"Stalls it repaired, all games · and heal trips per hour, this game", nf, TEXT2, 0, x, y, 0);
        y += lineOf(nf) + 12;
        uint32_t stalls[FLEET_MAX] = {0}, most = 1;
        for (int k = 0; k < archiveCount; k++)
            if (archive[k].slot >= 0 && archive[k].slot < count) stalls[archive[k].slot] += archive[k].stalls;
        for (int i = 0; i < count; i++) most = MAX(most, stalls[i]);
        NSFont *rf = pixel(11), *vf = pixel(12), *hf = sans(12, 400);
        CGFloat rh = fmax(lineOf(rf), fmax(lineOf(vf), lineOf(hf)));
        for (int i = 0; i < count; i++) {
            const StatsSummary *s = &views[i].record;
            text([NSString stringWithFormat:@"RUN %02d", i + 1], rf, runColor(i), 0, x, y + (rh - lineOf(rf)) / 2, 0);
            fill(TL(x + 74, y + rh / 2 - 3, w - 74 - 156, 6), TRACK, 1, 3);
            if (stalls[i]) fill(TL(x + 74, y + rh / 2 - 3, fmax(6, (w - 74 - 156) * stalls[i] / most), 6), AMBER, 1, 3);
            text(number(stalls[i]), vf, TEXT, 0, x + w - 102, y + (rh - lineOf(vf)) / 2, 2);
            text(s->play >= 1800 ? [NSString stringWithFormat:@"%.1f heals/h", s->centers / (s->play / 3600.0)] : @"—", hf, TEXT2, 0, x + w, y + (rh - lineOf(hf)) / 2, 2);
            y += rh + 12;
        }
        fill(TL(x, y, w, 1), ROW_LINE, 1, 0);
        y += 1 + 12;
        text(@"Lessons it has learned from blackouts", nf, TEXT2, 0, x, y, 0);
        y += lineOf(nf) + 12;
        for (int st = 0; st < 3; st++) {
            const Bot *b = NULL;
            int played = 0;
            for (int i = 0; i < count && !b; i++)
                if (views[i].starter == st) b = &views[i].bot;
            for (int k = 0; k < archiveCount; k++) played += archive[k].starter == st;
            if (!b) continue;
            NSString *from = [NSString stringWithFormat:@"%d game%s", played, played == 1 ? "" : "s"];
            CGFloat fw = text(from, nf, TEXT3, 0, x + w, y, 2);
            CGFloat ww = text([NSString stringWithFormat:@"%s runs ", botStarterName(st)], sans(13, 700), TEXT, 0, x, y, 0);
            CGFloat lh = wrap([self lessonsOf:b], nf, TEXT2, x + ww, y, w - ww - fw - 10, 0);
            y += lh + 12;
        }
        return y - 12;
    }];
}

/* The games' own counters, picked out. */
- (CGFloat)drawNumbers:(CGFloat)top {
    return [self panelAt:24 y:top width:1392 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        y += sectionHead(@"BY THE NUMBERS", @"The games' own counters, every game kept", sans(13, 400), x, y, w) + 14;
        const StatsSummary *steps = NULL, *centers = NULL, *ledges = NULL, *safari = NULL, *battles = NULL, *caught = NULL, *longest = NULL;
        long allSteps = 0, allLedges = 0, allSafari = 0, allCaught = 0, allPlay = 0;
        for (int k = 0; k < archiveCount; k++) {
            const StatsSummary *s = &archive[k];
            allSteps += s->steps, allLedges += s->ledges, allSafari += s->safari, allCaught += s->captures, allPlay += s->play;
            if (!steps || s->steps > steps->steps) steps = s;
            if (!centers || s->centers > centers->centers) centers = s;
            if (!ledges || s->ledges > ledges->ledges) ledges = s;
            if (!safari || s->safari > safari->safari) safari = s;
            if (!battles || s->battles > battles->battles) battles = s;
            if (!caught || s->captures > caught->captures) caught = s;
            if (!longest || s->play > longest->play) longest = s;
        }
        if (!archiveCount) {
            text(@"Nothing counted yet.", sans(13, 400), TEXT3, 0, x, y, 0);
            return y + lineOf(sans(13, 400));
        }
        struct { NSString *big, *what, *aside; unsigned color; } f[8] = {
            {number(steps->steps), [NSString stringWithFormat:@"steps walked by Run %02d", steps->slot + 1], [NSString stringWithFormat:@"about %.0f km at a metre a step", steps->steps / 1000.0], FIRERED},
            {number(allSteps), @"steps, every game", [NSString stringWithFormat:@"over %d game%s", archiveCount, archiveCount == 1 ? "" : "s"], 0xFFD166},
            {number(centers->centers), [NSString stringWithFormat:@"Pokémon Center visits · Run %02d", centers->slot + 1],
             centers->play >= 1800 ? [NSString stringWithFormat:@"%.1f an hour", centers->centers / (centers->play / 3600.0)] : @"the nurse's best customer", GREEN},
            {number(allLedges), @"ledges jumped · every game", [NSString stringWithFormat:@"%@ of them Run %02d's", number(ledges->ledges), ledges->slot + 1], CYAN},
            {number(allSafari), @"Safari Zone trips", allSafari ? [NSString stringWithFormat:@"%@ of them Run %02d's", number(safari->safari), safari->slot + 1] : @"none yet", LEAFGREEN},
            {number(battles->battles), [NSString stringWithFormat:@"battles · Run %02d", battles->slot + 1],
             [NSString stringWithFormat:@"%@ wild, %@ trainers", number(battles->wildBattles), number(battles->trainerBattles)], TEXT},
            {number(allCaught), @"catches · every game", [NSString stringWithFormat:@"%@ of them Run %02d's", number(caught->captures), caught->slot + 1], CYAN},
            {hm((uint32_t)allPlay), @"played, every game", [NSString stringWithFormat:@"the longest: Run %02d, %@", longest->slot + 1, hm(longest->play)], TEXT}};
        NSFont *bf = pixel(22), *wf = sans(13, 400), *af = sans(12, 400);
        int cols = MAX(1, (int)((w + 10) / 230));
        CGFloat cw = (w - (cols - 1) * 10) / cols;
        for (int r = 0; r < 8; r += cols) {
            CGFloat rh = 0;
            for (int k = r; k < 8 && k < r + cols; k++) rh = fmax(rh, 14 + lineOf(bf) + 4 + wrapHeight(f[k].what, wf, cw - 28) + 4 + wrapHeight(f[k].aside, af, cw - 28) + 14);
            for (int k = r; k < 8 && k < r + cols; k++) {
                CGFloat cx = x + (k - r) * (cw + 10), cy = y + 14;
                fill(TL(cx, y, cw, rh), GROUND, 1, 12);
                text(f[k].big, bf, f[k].color, 0, cx + 14, cy, 0);
                cy += lineOf(bf) + 4;
                cy += wrap(f[k].what, wf, TEXT, cx + 14, cy, cw - 28, 0) + 4;
                wrap(f[k].aside, af, TEXT3, cx + 14, cy, cw - 28, 0);
            }
            y += rh + 10;
        }
        return y - 10;
    }];
}

#pragma mark Stats: a run

static NSString *realTime(int64_t unix) { /* "Nov 3 · 2:05" */
    static NSDateFormatter *f;
    if (!f) f = [NSDateFormatter new], f.dateFormat = @"MMM d · H:mm";
    return [f stringFromDate:[NSDate dateWithTimeIntervalSince1970:unix]];
}

/* How a species or a Pokémon came, in a word or two, and its color. */
/* The Pokémon of a game's that evolved into a species (by national number), if one did: from what, and at what level. */
static BOOL evolvedTo(FR *fr, const StatsGame *g, int n, int *from, int *level) {
    for (int i = 0; i < g->monCount; i++)
        for (int e = 0; e < g->mons[i].evolutionCount && e < 2; e++)
            if (frNational(fr, g->mons[i].evolutions[e].to) == n) return *from = g->mons[i].evolutions[e].from, *level = g->mons[i].evolutions[e].level, YES;
    return NO;
}
static NSString *gotHow(int how, unsigned *color) {
    static NSString *words[8] = {@"caught", @"one chance", @"a gift", @"traded", @"a fossil", @"evolved", @"hatched", @"a prize"};
    static const unsigned colors[8] = {CYAN, AMBER, GREEN, LILAC, GOLD, VIOLET, PINK, GOLD};
    int h = how >= 0 && how < 8 ? how : 0;
    if (color) *color = colors[h];
    return words[h];
}

/* A slot's games in the archive (indexes into it), oldest first. */
- (NSArray<NSNumber *> *)gamesOf:(int)slot {
    NSMutableArray<NSNumber *> *list = [NSMutableArray new];
    for (int k = 0; k < archiveCount; k++)
        if (archive[k].slot == slot) [list addObject:@(k)];
    return list;
}

/* A Pokémon of a game's by who it is (the same through evolutions and boxes), -1 if it's not there. */
static int monOf(const StatsGame *g, uint32_t personality, uint32_t otId) {
    for (int i = 0; i < g->monCount; i++)
        if (g->mons[i].now.personality == personality && g->mons[i].now.otId == otId) return i;
    return -1;
}

/* The game tabs at a run's stats header's right: its current game, up to four before it (the latest first), every game. */
- (void)drawGameTabs:(NSArray<NSNumber *> *)mine run:(const RunView *)v y:(CGFloat)y {
    NSFont *f = pixel(11);
    NSMutableArray *labels = [NSMutableArray new], *ids = [NSMutableArray new];
    for (NSInteger k = (NSInteger)mine.count - 1; k >= 0 && labels.count < 5; k--) {
        const StatsSummary *s = &archive[mine[k].intValue];
        BOOL now = s->id == v->record.id;
        [labels addObject:[NSString stringWithFormat:now ? @"GAME %d · NOW" : @"GAME %d", s->attempt]], [ids addObject:@(now ? 0 : s->id)];
    }
    if (!labels.count) [labels addObject:[NSString stringWithFormat:@"GAME %d · NOW", v->attempt]], [ids addObject:@0];
    [labels addObject:@"ALL GAMES"], [ids addObject:@-1];
    int on = statsGame == v->record.id ? 0 : statsGame;
    CGFloat w = 8 + 2 - 4;
    for (NSString *l in labels) w += widthOf(l, f, 1.5) + 24 + 4;
    NSRect well = TL(1399 - w, y, w, 46);
    box(well, GROUND, 1, LINE, 1, 10);
    CGFloat x = NSMinX(well) + 4;
    for (NSUInteger i = 0; i < labels.count; i++) {
        CGFloat bw = widthOf(labels[i], f, 1.5) + 24;
        NSRect b = TL(x, y + 4, bw, 38);
        BOOL lit = [ids[i] intValue] == on;
        if (lit) fill(b, ACCENT, 1, 8);
        text(labels[i], f, lit ? INK : TEXT2, 1.5, NSMidX(b) + 0.75, y + 4 + (38 - lineOf(f)) / 2, 1);
        [self hit:b what:HIT_GAME_TAB arg:[ids[i] intValue]];
        x += bw + 4;
    }
}

/* Tiles across the page, as many as there are; returns where they end. */
static CGFloat tileRow(int n, NSString *const *labels, NSString *const *values, NSString *const *subs, CGFloat y) {
    NSFont *lf = pixel(10), *vf = pixel(22), *sf = sans(11, 400);
    CGFloat w = (1392 - 10 * (n - 1)) / (CGFloat)n, h = 0;
    for (int i = 0; i < n; i++) h = fmax(h, 13 + lineOf(lf) + 4 + lineOf(vf) + 4 + wrapHeight(subs[i], sf, w - 30) + 13);
    for (int i = 0; i < n; i++) {
        CGFloat x = 24 + i * (w + 10), cy = y + 13;
        box(TL(x, y, w, h), PANEL, 1, LINE, 1, 14);
        text(labels[i], lf, TEXT2, 1.5, x + 15, cy, 0);
        NSFont *f = vf;
        for (CGFloat size = 20; size >= 16 && widthOf(values[i], f, 0) > w - 30; size -= 2) f = pixel(size);
        textAt(fit(values[i], f, 0, w - 30), f, hex(TEXT, 1), 0, x + 15, baseOf(vf, cy + lineOf(lf) + 4), 0);
        wrap(subs[i], sf, TEXT3, x + 15, cy + lineOf(lf) + 4 + lineOf(vf) + 4, w - 30, 0);
    }
    return y + h;
}

- (CGFloat)drawRunStats:(RunView *)v {
    NSArray<NSNumber *> *mine = [self gamesOf:v->index];
    const StatsGame *g = statsGame < 0 ? NULL : [self shownGame];
    /* Header: back to the run, its starter, the title and where the game shown stands; the game tabs. */
    NSFont *tf = pixel(22), *sf = sans(13, 400);
    CGFloat inner = fmax(46, lineOf(tf) + 2 + lineOf(sf)), mid = 24 + 1 + 12 + inner / 2, top = 24 + 2 + 24 + inner + 20; /* padding 12 by 16 */
    panel(TL(24, 24, 1392, 2 + 24 + inner));
    CGFloat x = [self drawBack:[NSString stringWithFormat:@"Run %02d", v->index + 1] x:41 y:mid - 22] + 18;
    drawIcon([self icon:(int[]){1, 7, 4}[v->starter] shadow:NO], TL(x, mid - 22, 44, 44), 1);
    x += 44 + 18;
    CGFloat ty = mid - (lineOf(tf) + 2 + lineOf(sf)) / 2;
    text([NSString stringWithFormat:@"RUN %02d STATS", v->index + 1], tf, TEXT, 3, x, ty, 0);
    CGFloat gw = text(@(GAMES[v->game].name), sans(13, 600), gameColor(v->game), 0, x, ty + lineOf(tf) + 2, 0);
    NSString *where = g ? [NSString stringWithFormat:@" · %s start · %@, %d badge%s", botStarterName(v->starter), [self placeShort:g->end == STATS_BLACKOUT || g->end == STATS_ABANDONED ? g->endMap : g->map],
                                    g->badges, g->badges == 1 ? "" : "s"]
                        : [NSString stringWithFormat:@" · %s start · %lu game%s", botStarterName(v->starter), (unsigned long)mine.count, mine.count == 1 ? "" : "s"];
    text(where, sf, TEXT2, 0, x + gw, ty + lineOf(tf) + 2, 0);
    [self drawGameTabs:mine run:v y:mid - 23];
    if (statsGame < 0) return [self drawSlotGames:v games:mine y:top];
    if (!g) {
        text(@"Fetching this game's stats…", sans(14, 400), TEXT3, 0, 24, top, 0);
        return top + 30;
    }
    const StatsSummary *previous = NULL; /* this slot's game before this one */
    for (NSNumber *k in mine)
        if (archive[k.intValue].id < g->id) previous = &archive[k.intValue];
    BOOL now = g->id == v->record.id;

    /* Tiles: the game's own counters and the recorder's. */
    int gymLosses = 0;
    for (NSNumber *k in mine)
        if (archive[k.intValue].id < g->id && !strncmp(archive[k.intValue].foe, "LEADER", 6)) gymLosses++;
    double hours = g->play / 3600.0;
    NSString *labels[9] = {@"PLAY TIME", @"BADGES", @"OWNED", @"STEPS", @"BATTLES", @"CAUGHT", @"CENTER VISITS", @"SHINIES", @"MONEY"};
    NSMutableArray<NSString *> *shinyNames = [NSMutableArray new];
    for (int i = 0; i < g->shinyCount; i++) {
        char sn[13] = "";
        frSpeciesName(self.rom, g->shinies[i].species, sn); /* (national is the species number for the first 251) */
        [shinyNames addObject:[NSString stringWithFormat:@"%s%s", sn, g->shinies[i].caught ? "" : " (got away)"]];
    }
    NSString *values[9] = {hm(g->play), @(g->badges).stringValue, @(g->owned).stringValue, number(g->counters[5]), number(g->counters[7]), number(g->counters[11]),
                           number(g->counters[15]), @(g->shinyCount).stringValue, money(g->money)};
    NSString *subs[9] = {[NSString stringWithFormat:@"game %d", g->attempt],
                         !g->badges ? @"none yet" : gymLosses ? [NSString stringWithFormat:@"%d gym loss%s before", gymLosses, gymLosses == 1 ? "" : "es"] : @"all in one try",
                         @"of 151", [NSString stringWithFormat:@"about %.0f km", g->counters[5] / 1000.0],
                         [NSString stringWithFormat:@"%@ wild · %@ trainers", number(g->counters[8]), number(g->counters[9])],
                         @"the game's count", hours >= 0.5 ? [NSString stringWithFormat:@"%.1f an hour", g->counters[15] / hours] : @"—",
                         shinyNames.count ? [shinyNames componentsJoinedByString:@", "] : [NSString stringWithFormat:@"in %@ wild · 1 in 8,192 each", number(g->counters[8])],
                         [NSString stringWithFormat:@"%@ from trainers", money(g->fromTrainers)]};
    CGFloat y = tileRow(9, labels, values, subs, top) + 20;

    CGFloat left = [self drawSplits:g run:v previous:previous now:now y:y], right = [self drawStory:g run:v previous:previous now:now y:y];
    y = fmax(left, right) + 20;
    y = [self drawFilmstrip:g run:v now:now y:y] + 20;
    left = [self drawBattles:g x:24 y:y w:686], right = [self drawClose:g x:730 y:y w:686];
    y = fmax(left, right) + 20;
    y = [self drawGyms:g run:v games:mine y:y] + 20;
    left = [self drawCatches:g run:v now:now x:24 y:y w:835.2], right = [self drawWallet:g x:879.2 y:y w:536.8];
    y = fmax(left, right) + 20;
    left = [self drawCounters:g x:24 y:y w:848], right = [self drawMaps:g x:892 y:y w:524];
    y = fmax(left, right) + 20;
    left = [self drawBot:g run:v now:now x:24 y:y w:686], right = [self drawPast:g run:v games:mine x:730 y:y w:686];
    return fmax(left, right);
}

/* Every game this slot has played: their totals, and each one. */
- (CGFloat)drawSlotGames:(RunView *)v games:(NSArray<NSNumber *> *)mine y:(CGFloat)top {
    long play = 0, steps = 0, battles = 0, caught = 0, centers = 0;
    int blackouts = 0, best = 0, dex = 0;
    for (NSNumber *k in mine) {
        const StatsSummary *s = &archive[k.intValue];
        play += s->play, steps += s->steps, battles += s->battles, caught += s->captures, centers += s->centers;
        blackouts += s->end == STATS_BLACKOUT, best = MAX(best, s->badges), dex = MAX(dex, s->owned);
    }
    NSString *labels[8] = {@"GAMES", @"BLACKOUTS", @"BEST", @"PLAYED", @"STEPS", @"BATTLES", @"CAUGHT", @"BEST DEX"};
    NSString *values[8] = {@(mine.count).stringValue, @(blackouts).stringValue, [NSString stringWithFormat:@"%d badge%s", best, best == 1 ? "" : "s"], hm((uint32_t)play), number(steps),
                           number(battles), number(caught), @(dex).stringValue};
    NSString *subs[8] = {[NSString stringWithFormat:@"%s, %s", GAMES[v->game].name, botStarterName(v->starter)], blackouts ? @"each one ended a game" : @"none yet", @"in one game",
                         @"every game", @"every game", @"every game", @"the games' count", @"owned in one game"};
    CGFloat y = tileRow(8, labels, values, subs, top) + 20;
    y = [self panelAt:24 y:y width:1392 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        y += sectionHead(@"EVERY GAME", @"Click one to see it", sans(12, 400), x, y, w) + 14;
        if (!mine.count) {
            text(@"Nothing kept yet.", sans(13, 400), TEXT3, 0, x, y, 0);
            return y + lineOf(sans(13, 400));
        }
        return [self gameGrid:mine x:x y:y w:w mixed:NO];
    }] + 20;
    return [self panelAt:24 y:y width:1392 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        y += sectionHead(@"RECORDS IT HOLDS", @"The fleet's, held by one of this slot's games", sans(12, 400), x, y, w) + 12;
        int held = 0;
        for (int r = 0; r < records.recordCount; r++) {
            const StatsRecord *rec = &records.records[r];
            if (!rec->game || rec->slot != v->index) continue;
            static NSString *names[RECORD_KINDS] = {@"Most badges in a game", @"", @"Fastest Champion", @"Highest level", @"Biggest Pokédex in a game", @"Most steps",
                                                    @"Most Pokémon Center visits", @"Most ledges jumped", @"Most Safari Zone trips", @"Most blackouts", @"Luckiest catch",
                                                    @"Longest stall-free stretch"};
            BOOL timed = rec->what == RECORD_FASTEST_BADGE || rec->what == RECORD_FASTEST_CHAMPION || rec->what == RECORD_STALL_FREE;
            NSString *what = rec->what == RECORD_FASTEST_BADGE ? [NSString stringWithFormat:@"Fastest %@ badge", ordinal(rec->n)] : names[rec->what];
            fill(TL(x, y, w, 1), ROW_LINE, 1, 0);
            text(what, sans(14, 400), TEXT, 0, x, y + 9, 0);
            text(timed ? hm((uint32_t)rec->value) : rec->what == RECORD_LUCKY ? @"" : number((long)rec->value), pixel(14), TEXT, 0, x + w, y + 9, 2);
            y += 1 + 9 + lineOf(sans(14, 400)) + 9;
            held++;
        }
        if (!held) text(@"None yet.", sans(13, 400), TEXT3, 0, x, y, 0), y += lineOf(sans(13, 400));
        return y;
    }];
}

/* The milestones: when each came, in play time and real time, against the fleet's best and this slot's game before. */
- (CGFloat)drawSplits:(const StatsGame *)g run:(const RunView *)v previous:(const StatsSummary *)previous now:(BOOL)now y:(CGFloat)top {
    NSMutableArray<NSDictionary *> *rows = [NSMutableArray new];
    void (^add)(NSImage *, NSString *, NSString *, NSString *, NSString *, unsigned, unsigned, CGFloat) =
        ^(NSImage *icon, NSString *what, NSString *play, NSString *real, NSString *vs, unsigned playColor, unsigned vsColor, CGFloat alpha) {
            [rows addObject:@{@"i": icon ?: (id)NSNull.null, @"w": what, @"p": play, @"r": real, @"v": vs, @"pc": @(playColor), @"vc": @(vsColor), @"a": @(alpha)}];
        };
    NSImage *lead = [self icon:g->partyCount ? g->party[0].species : (int[]){1, 7, 4}[g->starter] shadow:NO];
    NSString *story = !now ? @"Playing on" : v->bot.story[0] ? @(v->bot.story) : @(v->bot.goal);
    int starter = (int[]){1, 7, 4}[g->starter];
    add([self icon:starter shadow:NO], [[self speciesName:starter] stringByAppendingString:@" from Professor Oak"], g->recordedSince ? @"—" : @"0:00",
        g->recordedSince ? @"before the recorder" : g->startedAt ? realTime(g->startedAt) : @"game start", @"", g->recordedSince ? TEXT3 : TEXT, TEXT2, g->recordedSince ? 0.55 : 1);
    /* the steps in order (badges, the Elite Four, the Champion, the Hall of Fame), each HM after the step it came after */
    const StatsMilestone *byKey[MILESTONE_KEYS] = {NULL};
    for (int i = 0; i < g->milestoneCount; i++) {
        int key = statsMilestoneKey(g->milestones[i].kind, g->milestones[i].n);
        if (key >= 0) byKey[key] = &g->milestones[i];
    }
    static const int kinds[14] = {MILESTONE_BADGE, MILESTONE_BADGE, MILESTONE_BADGE, MILESTONE_BADGE, MILESTONE_BADGE, MILESTONE_BADGE, MILESTONE_BADGE, MILESTONE_BADGE,
                                  MILESTONE_ELITE_FOUR, MILESTONE_ELITE_FOUR, MILESTONE_ELITE_FOUR, MILESTONE_ELITE_FOUR, MILESTONE_CHAMPION, MILESTONE_HALL_OF_FAME};
    const StatsMilestone *steps[14];
    for (int step = 0; step < 14; step++) steps[step] = byKey[statsMilestoneKey(kinds[step], step < 8 ? step + 1 : step < 12 ? step - 7 : 0)];
    BOOL nowShown = !now || g->end != STATS_PLAYING;
    __block uint64_t listed = 0; /* HMs got from this frame on aren't listed yet */
    void (^hms)(uint64_t) = ^(uint64_t before) { /* ...those got before this frame */
        for (int i = 0; i < g->milestoneCount; i++) {
            const StatsMilestone *h = &g->milestones[i];
            if (h->kind == MILESTONE_HM && h->at.real && h->at.frame >= listed && h->at.frame < before)
                add(symbol(@"opticaldisc.fill", SKY), @(h->name), hm(h->at.play), realTime(h->at.real), @"", TEXT, TEXT2, 1);
        }
        listed = before;
    };
    for (int step = 0; step < 14; step++) {
        const StatsMilestone *m = steps[step];
        BOOL held = m || (step < 8 && step < g->badges);
        if (!held && !nowShown) hms(UINT64_MAX), add(lead, story, hm(g->play), @"now", @"in progress", AMBER, AMBER, 1), nowShown = YES;
        NSImage *icon = step < 8 ? badges[step] : step < 13 ? [self trainer:LEAGUE[step - 8].picture] : symbol(@"trophy.fill", GOLD);
        NSString *what = step < 8 ? [NSString stringWithFormat:@"%s Badge · %s", LEADERS[step].badge, LEADERS[step].title]
                         : step < 12 ? [NSString stringWithFormat:@"Elite Four · %s", LEAGUE[step - 8].title] : step == 12 ? @"Champion" : @"Hall of Fame";
        if (!held) {
            add(icon, what, @"—", @"", @"", TEXT3, TEXT3, 0.4);
            continue;
        }
        if (!m || !m->at.real) {
            add(icon, what, @"—", @"before the recorder", @"", TEXT3, TEXT3, 0.55);
            continue;
        }
        NSString *vs = @"";
        unsigned vsColor = TEXT2;
        int key = statsMilestoneKey(m->kind, m->n);
        if (records.best[key].game == g->id) vs = @"fleet best", vsColor = GREEN;
        else if (records.best[key].game) {
            int slot = -1;
            for (int k = 0; k < archiveCount; k++)
                if (archive[k].id == records.best[key].game) slot = archive[k].slot;
            vs = [NSString stringWithFormat:@"+%@ on Run %02d's best", hm(m->at.play - MIN(m->at.play, records.best[key].play)), slot + 1], vsColor = AMBER;
        }
        if (step < 8 && previous && previous->badgeAt[step]) vs = [vs stringByAppendingFormat:@"%@game %d %@", vs.length ? @" · " : @"", previous->attempt, hm(previous->badgeAt[step])];
        hms(m->at.frame);
        add(icon, what, hm(m->at.play), realTime(m->at.real), vs, TEXT, vsColor, 1);
    }
    hms(UINT64_MAX);
    if (!nowShown) add(lead, story, hm(g->play), @"now", @"in progress", AMBER, AMBER, 1);
    return [self panelAt:24 y:top width:819.2 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        y += sectionHead(@"SPLITS", @"Play time · real time · against the fleet's best and this slot's last game", sans(12, 400), x, y, w) + 6 + 6;
        CGFloat fr = w - 28 - 72 - 40, c1 = fr * 1.6 / 3.6, c2 = fr / 3.6, cx[5] = {x, x + 38, x + 38 + c1 + 10, x + 38 + c1 + 10 + 82, x + 38 + c1 + 10 + 82 + c2 + 10};
        NSFont *hf = pixel(9), *wf = sans(14, 400), *pf = pixel(12), *rf = sans(12, 400);
        NSString *heads[5] = {@"", @"MILESTONE", @"PLAY", @"REAL TIME", @"VS BEST"};
        for (int c = 1; c < 5; c++) text(heads[c], hf, TEXT3, 1, cx[c], y, 0);
        y += lineOf(hf) + 6 + 6;
        for (NSDictionary *s in rows) {
            CGFloat rh = fmax(24, lineOf(wf)), cy = y + 1 + 7, base = cy + rh / 2 + (wf.ascender + wf.descender) / 2;
            fill(TL(x, y, w, 1), ROW_LINE, 1, 0);
            if (!measuring) [NSGraphicsContext saveGraphicsState], CGContextSetAlpha(NSGraphicsContext.currentContext.CGContext, [s[@"a"] doubleValue]);
            if (s[@"i"] != NSNull.null) drawIcon(s[@"i"], TL(x, cy + rh / 2 - 12, 24, 24), 1);
            textAt(fit(s[@"w"], wf, 0, c1), wf, hex(TEXT, 1), 0, cx[1], base, 0);
            textAt(s[@"p"], pf, hex([s[@"pc"] unsignedIntValue], 1), 0, cx[2], base, 0);
            textAt(fit(s[@"r"], rf, 0, c2), rf, hex(TEXT2, 1), 0, cx[3], base, 0);
            textAt(fit(s[@"v"], rf, 0, x + w - cx[4]), rf, hex([s[@"vc"] unsignedIntValue], 1), 0, cx[4], base, 0);
            if (!measuring) [NSGraphicsContext restoreGraphicsState];
            y += 1 + 7 + rh + 7 + 6;
        }
        return y - 6;
    }];
}

/* The game as a timeline: badges, HMs, rare catches, evolutions, how it ended; the latest at the bottom, then what's next. */
- (CGFloat)drawStory:(const StatsGame *)g run:(const RunView *)v previous:(const StatsSummary *)previous now:(BOOL)now y:(CGFloat)top {
    NSMutableArray<NSDictionary *> *events = [NSMutableArray new];
    void (^add)(uint64_t, uint32_t, NSString *, NSString *, unsigned) = ^(uint64_t frame, uint32_t play, NSString *what, NSString *sub, unsigned color) {
        [events addObject:@{@"f": @(frame), @"t": hm(play), @"w": what, @"s": sub ?: @"", @"c": @(color)}];
    };
    NSString *starter = [self speciesName:(int[]){1, 7, 4}[g->starter]];
    if (!g->recordedSince)
        add(0, 0, [@"Picked " stringByAppendingString:starter], previous ? [NSString stringWithFormat:@"Game %d begins (game %d %@)", g->attempt, previous->attempt,
                                                                                                  previous->end == STATS_BLACKOUT ? @"blacked out" : @"was left"]
                                                                          : [NSString stringWithFormat:@"Game %d begins", g->attempt], TEXT);
    else {
        int kept = 0;
        for (int i = 0; i < g->milestoneCount; i++) kept += g->milestones[i].kind == MILESTONE_BADGE && g->milestones[i].at.real;
        int before = MAX(0, g->badges - kept);
        add(0, g->recordedSince, @"The recorder joined", before ? [NSString stringWithFormat:@"%d badge%s before it: times not kept", before, before == 1 ? "" : "s"] : @"What came before wasn't kept", GHOST);
    }
    for (int i = 0; i < g->milestoneCount; i++) {
        const StatsMilestone *m = &g->milestones[i];
        if (!m->at.real) continue;
        if (m->kind == MILESTONE_BADGE) {
            int key = statsMilestoneKey(m->kind, m->n);
            add(m->at.frame, m->at.play, [NSString stringWithFormat:@"%s Badge · beat %s", LEADERS[m->n - 1].badge, LEADERS[m->n - 1].title],
                records.best[key].game == g->id ? [NSString stringWithFormat:@"Fastest %@ badge in the fleet", ordinal(m->n)] : m->n == 8 ? @"All eight" : @"", m->n == 8 ? 0xFFD166 : AMBER);
        } else if (m->kind == MILESTONE_HM) add(m->at.frame, m->at.play, [@"Got " stringByAppendingString:@(m->name)], @"", SKY);
        else if (m->kind == MILESTONE_ELITE_FOUR) add(m->at.frame, m->at.play, [@"Beat " stringByAppendingString:@(m->name)], @"Elite Four", 0xFFD166);
        else if (m->kind == MILESTONE_CHAMPION) add(m->at.frame, m->at.play, @"Became Champion", @"", 0xFFD166);
        else if (m->kind == MILESTONE_HALL_OF_FAME) add(m->at.frame, m->at.play, @"Into the Hall of Fame", @"", 0xFFD166);
    }
    /* catches worth a line: anything but a common wild one; those in a row on one map share one */
    NSMutableArray<NSNumber *> *caught = [NSMutableArray new];
    for (int n = 1; n <= 386; n++) {
        const StatsSpecies *sp = &g->species[n];
        int from, level;
        if (n == frNational(self.rom, (int[]){1, 7, 4}[g->starter]) || evolvedTo(self.rom, g, n, &from, &level)) continue; /* told otherwise */
        if (sp->caught.real && sp->how != GOT_EVOLVED && (sp->how != GOT_WILD || (sp->odds && sp->odds <= 10))) [caught addObject:@(n)];
    }
    [caught sortUsingComparator:^NSComparisonResult(NSNumber *a, NSNumber *b) { return g->species[a.intValue].caught.frame < g->species[b.intValue].caught.frame ? NSOrderedAscending : NSOrderedDescending; }];
    for (NSUInteger i = 0; i < caught.count;) {
        const StatsSpecies *first = &g->species[caught[i].intValue];
        NSMutableArray *names = [NSMutableArray arrayWithObject:[self speciesName:caught[i].intValue]];
        NSUInteger j = i + 1;
        while (j < caught.count && g->species[caught[j].intValue].caughtMap == first->caughtMap && g->species[caught[j].intValue].caught.play - first->caught.play < 1200)
            [names addObject:[self speciesName:caught[j++].intValue]];
        NSString *sub = names.count > 1 ? [self place:first->caughtMap]
                        : first->how == GOT_WILD ? [NSString stringWithFormat:@"A %d%% encounter · %@", first->odds, first->encountersToCatch == 1 ? @"1st try" : [NSString stringWithFormat:@"%u tries", first->encountersToCatch]]
                                                 : capitalized(gotHow(first->how, NULL));
        add(first->caught.frame, first->caught.play, [NSString stringWithFormat:@"%@ %@ at %@", first->how == GOT_WILD || first->how == GOT_STATIC ? @"Caught" : @"Got",
                                                                               [names componentsJoinedByString:@", "], [self place:first->caughtMap]],
            names.count > 1 ? @"" : sub, CYAN);
        i = j;
    }
    for (int i = 0; i < g->monCount; i++)
        for (int e = 0; e < g->mons[i].evolutionCount && e < 2; e++) {
            const typeof(g->mons[i].evolutions[0]) *ev = &g->mons[i].evolutions[e];
            if (ev->at.real) add(ev->at.frame, ev->at.play, [NSString stringWithFormat:@"%@ evolved into %@", [self speciesName:ev->from], [self speciesName:ev->to]],
                                 [NSString stringWithFormat:@"at Lv %d", ev->level], VIOLET);
        }
    if (g->end == STATS_BLACKOUT) {
        StatsSummary s;
        statsSummarize(g, &s);
        add(g->frames, g->play, @"Blacked out", [self lostTo:&s], PINK);
    }
    [events sortUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b) { return [a[@"f"] compare:b[@"f"]]; }];
    while (events.count > 10) [events removeObjectAtIndex:1]; /* the start, and the latest */
    if (now && g->end == STATS_PLAYING) {
        int cap = v->bot.cap > 0 && v->bot.cap < 100 ? v->bot.cap : 0;
        [events addObject:@{@"f": @0, @"t": @"next", @"w": v->bot.story[0] ? @(v->bot.story) : @(v->bot.goal), @"s": cap ? [NSString stringWithFormat:@"Level cap %d", cap] : @"No level cap",
                            @"c": @(TEXT3)}];
    }
    return [self panelAt:863.2 y:top width:552.8 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        text(@"THE STORY SO FAR", pixel(13), TEXT2, 2, x, y, 0);
        y += lineOf(pixel(13)) + 8 + 4;
        NSFont *tf = mono(12), *wf = sans(14, 400), *sf = sans(12, 400);
        CGFloat tw = w - 54 - 14 - 20;
        for (NSUInteger i = 0; i < events.count; i++) {
            NSDictionary *e = events[i];
            NSString *sub = e[@"s"];
            CGFloat wh = wrapHeight(e[@"w"], wf, tw), sh = sub.length ? 2 + wrapHeight(sub, sf, tw) : 0, h = fmax(wh + sh + 12, 4 + 10 + 22);
            text(e[@"t"], tf, TEXT3, 0, x, y + 2, 0);
            dot(x + 54 + 10 + 2, y + 4, 10, [e[@"c"] unsignedIntValue]);
            if (i + 1 < events.count) fill(TL(x + 54 + 10 + 6, y + 14, 2, h - 14), 0x1E222C, 1, 0);
            wrap(e[@"w"], wf, TEXT, x + 54 + 14 + 20, y, tw, 0);
            if (sub.length) wrap(sub, sf, TEXT3, x + 54 + 14 + 20, y + wh + 2, tw, 0);
            y += h + 4;
        }
        return y - 4 - 12;
    }];
}

/* The party at each badge, and now (or at the end). */
- (CGFloat)drawFilmstrip:(const StatsGame *)g run:(const RunView *)v now:(BOOL)now y:(CGFloat)top {
    return [self panelAt:24 y:top width:1392 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        y += sectionHead(@"TEAM FILMSTRIP · THE PARTY AT EACH BADGE", @"Hover one for its card", sans(12, 400), x, y, w) + 14;
        CGFloat cw = (w - 80) / 9, ch = 270;
        NSFont *tf = pixel(11), *af = mono(11), *nf = pixel(10), *mf = sans(10, 400), *uf = sans(12, 400);
        BOOL ended = g->end == STATS_BLACKOUT || g->end == STATS_ABANDONED;
        for (int pass = 0; pass < 2; pass++) /* the cards' height first: the tallest one's */
            for (int c = 0; c < 9; c++) {
                const StatsMon *team = c < 8 ? g->badgeTeams[c].party : ended ? g->endTeam : g->party;
                int n = c < 8 ? g->badgeTeams[c].count : ended ? g->endTeamCount : g->partyCount;
                BOOL kept = c == 8 || g->badgeTeams[c].at.real, held = c == 8 || c < g->badges;
                CGFloat cx = x + c * (cw + 10), cy = y + 11, iw = cw - 22;
                NSString *moves = @"";
                if (n && kept && held) {
                    NSMutableArray *names = [NSMutableArray new];
                    for (int k = 0; k < 4; k++) {
                        FRMove mv;
                        if (team[0].moves[k] && frMoveInfo(self.rom, team[0].moves[k], &mv)) [names addObject:@(mv.name)];
                    }
                    moves = [NSString stringWithFormat:@"%@: %@", [self speciesName:team[0].species], [names componentsJoinedByString:@" · "]];
                }
                if (pass == 0) {
                    if (n && kept && held) ch = fmax(ch, 11 + 24 + 6 + n * (24 + 6) + wrapHeight(moves, mf, iw) + 11);
                    continue;
                }
                NSRect r = TL(cx, y, cw, ch);
                if (held && !kept) stripes(r, 12), dashed(r, 0x2B3140, 12, 1);
                else box(r, c == 8 ? 0x16243A : GROUND, 1, c == 8 ? 0x2C4A70 : LINE, 1, 12);
                CGFloat alpha = held ? 1 : 0.4;
                drawIcon(c < 8 ? badges[c] : badges[MAX(0, MIN(7, g->badges - 1))], TL(cx + 11, cy, 24, 24), held && kept ? 1 : 0.35);
                NSString *title = c < 8 ? @(LEADERS[c].badge).uppercaseString : ended ? @"THE END" : @"NOW";
                NSString *at = c == 8 ? hm(g->play) : kept ? hm(g->badgeTeams[c].at.play) : @(LEADERS[c].title);
                CGFloat th = lineOf(tf) + lineOf(af), tyy = cy + 12 - th / 2;
                if (!measuring) [NSGraphicsContext saveGraphicsState], CGContextSetAlpha(NSGraphicsContext.currentContext.CGContext, alpha);
                text(title, tf, TEXT, 1, cx + 11 + 30, tyy, 0);
                text(at, af, TEXT3, 0, cx + 11 + 30, tyy + lineOf(tf), 0);
                if (!measuring) [NSGraphicsContext restoreGraphicsState];
                cy += 24 + 6;
                if (held && !kept) {
                    CGFloat uh = wrapHeight(@"Not kept: this badge came before the recorder", uf, iw);
                    wrap(@"Not kept: this badge came before the recorder", uf, TEXT3, cx + 11, y + ch / 2 - uh / 2, iw, 1);
                    continue;
                }
                if (!held) {
                    text(@"not yet", uf, GHOST, 0, cx + cw / 2, y + ch / 2 - lineOf(uf) / 2, 1);
                    continue;
                }
                for (int k = 0; k < n; k++) {
                    drawIcon([self icon:team[k].species shadow:NO], TL(cx + 9, cy - 2, 28, 28), 1);
                    CGFloat lw = text(@(team[k].level).stringValue, nf, TEXT2, 0, cx + cw - 11, cy + (24 - lineOf(nf)) / 2, 2);
                    text(fit([self speciesName:team[k].species], nf, 0, iw - 30 - lw - 4), nf, TEXT, 0, cx + 11 + 30, cy + (24 - lineOf(nf)) / 2, 0);
                    if (now) {
                        int m = monOf(g, team[k].personality, team[k].otId);
                        if (m >= 0) [self tip:TL(cx, cy - 3, cw, 30) kind:TIP_MON run:v->index arg:m];
                    }
                    cy += 24 + 6;
                }
                wrap(moves, mf, TEXT3, cx + 11, cy, iw, 0);
            }
        return y + ch;
    }];
}

/* Battles by kind: won, got away, lost. */
- (CGFloat)drawBattles:(const StatsGame *)g x:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        text(@"BATTLES", pixel(13), TEXT2, 2, x, y, 0);
        y += lineOf(pixel(13)) + 10;
        BOOL lostToWild = g->end == STATS_BLACKOUT && !g->endTrainer;
        int wild = g->counters[8], trainer = g->counters[9], gymWon = 0, gymLost = 0, rivalWon = 0, rivalLost = 0, leagueWon = 0, leagueLost = 0;
        for (int i = 0; i < g->fightCount; i++) {
            const StatsFight *f = &g->fights[i];
            if (f->kind == FIGHT_GYM) gymWon += f->result == 1, gymLost += f->result == 2;
            else if (f->kind == FIGHT_RIVAL) rivalWon += f->result == 1, rivalLost += f->result == 2;
            else leagueWon += f->result == 1, leagueLost += f->result == 2;
        }
        int trainerLost = g->end == STATS_BLACKOUT && g->endTrainer ? 1 : 0, wildLost = lostToWild ? 1 : 0;
        struct { NSString *kind; int total, won, ran, lost; NSString *note; } rows[6] = {
            {@"Wild", wild, MAX(0, wild - (int)g->escapes - wildLost), (int)g->escapes, wildLost,
             [NSString stringWithFormat:@"%@ escape%s · %u failed", number(g->escapes), g->escapes == 1 ? "" : "s", g->escapeFails]},
            {@"Trainer", trainer, trainer - trainerLost, 0, trainerLost, trainerLost ? @"one lost" : @"all won"},
            {@"Gym", gymWon + gymLost, gymWon, 0, gymLost, gymLost ? @"one lost" : gymWon ? @"all won" : @"none yet"},
            {@"Rival", rivalWon + rivalLost, rivalWon, 0, rivalLost, rivalLost ? @"one lost" : rivalWon ? @"all won" : @"none yet"},
            {@"Double", (int)g->doubles, (int)g->doubles, 0, 0, g->doubles ? @"won" : @"none yet"},
            {@"League", leagueWon + leagueLost, leagueWon, 0, leagueLost, leagueLost ? @"one lost" : @"all won"}};
        NSFont *kf = sans(13, 400), *tf = pixel(13), *nf = sans(11, 400);
        CGFloat rh = fmax(10, fmax(lineOf(kf), lineOf(tf)));
        for (int r = 0; r < 6; r++) {
            if (r == 5 && !rows[r].total) continue;
            CGFloat base = y + rh / 2 + (kf.ascender + kf.descender) / 2, bx = x + 100, bw = w - 100 - 140;
            textAt(rows[r].kind, kf, hex(TEXT2, 1), 0, x, base, 0);
            fill(TL(bx, y + rh / 2 - 5, bw, 10), TRACK, 1, 4);
            if (rows[r].total && !measuring) {
                [NSGraphicsContext saveGraphicsState];
                [[NSBezierPath bezierPathWithRoundedRect:TL(bx, y + rh / 2 - 5, bw, 10) xRadius:4 yRadius:4] addClip];
                CGFloat a = bw * rows[r].won / rows[r].total, b = bw * rows[r].ran / rows[r].total, c = bw * rows[r].lost / rows[r].total;
                fill(TL(bx, y + rh / 2 - 5, a, 10), GREEN, 1, 0);
                fill(TL(bx + a, y + rh / 2 - 5, b, 10), CYAN, 1, 0);
                fill(TL(bx + a + b, y + rh / 2 - 5, c, 10), RED, 1, 0);
                [NSGraphicsContext restoreGraphicsState];
            }
            CGFloat nw = textAt(fit(rows[r].note, nf, 0, 130 - widthOf(number(rows[r].total), tf, 0) - 6), nf, hex(TEXT3, 1), 0, x + w, base, 2);
            textAt(number(rows[r].total), tf, hex(TEXT, 1), 0, x + w - nw - 5, base, 2);
            y += rh + 10;
        }
        NSFont *lf = sans(12, 400);
        CGFloat lx = x;
        NSString *keys[3] = {@" won", @" got away", @" lost or couldn't escape"};
        unsigned colors[3] = {GREEN, CYAN, RED};
        for (int k = 0; k < 3; k++) {
            lx += text(@"■", lf, colors[k], 0, lx, y, 0);
            lx += text(keys[k], lf, TEXT2, 0, lx, y, 0) + 14;
        }
        return y + lineOf(lf);
    }];
}

/* The closest won battles: the party's lowest HP in each. */
- (CGFloat)drawClose:(const StatsGame *)g x:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        text(@"CLUTCH MOMENTS", pixel(13), TEXT2, 2, x, y, 0);
        y += lineOf(pixel(13)) + 10;
        text(@"Wins where the team got lowest", sans(12, 400), TEXT2, 0, x, y, 0);
        y += lineOf(sans(12, 400)) + 10;
        NSFont *rf = pixel(14), *vf = sans(13, 400), *sf = sans(11, 400), *hf = pixel(16);
        CGFloat rh = fmax(lineOf(vf) + 2 + lineOf(sf), fmax(lineOf(rf), lineOf(hf)));
        for (int i = 0; i < g->closeCount && i < 5; i++) {
            const StatsClose *c = &g->close[i];
            NSString *foe = @(c->foe), *species = [self speciesName:c->species];
            NSString *vs = c->trainer ? [NSString stringWithFormat:@"%@'S %@", foe, species] : [NSString stringWithFormat:@"WILD %@", species];
            NSString *sub = [NSString stringWithFormat:@"%@ · %d fainted · %@", [self place:c->map], c->fainted, c->at.real ? hm(c->at.play) : @"not kept"];
            fill(TL(x, y, w, rh + 16), GROUND, 1, 10);
            text(@(i + 1).stringValue, rf, 0xFFD166, 0, x + 10, y + 8 + (rh - lineOf(rf)) / 2, 0);
            CGFloat tx = x + 10 + 40, ty = y + 8 + (rh - lineOf(vf) - 2 - lineOf(sf)) / 2;
            text(fit(vs, vf, 0, w - 20 - 40 - 74), vf, TEXT, 0, tx, ty, 0);
            text(fit(sub, sf, 0, w - 20 - 40 - 74), sf, TEXT3, 0, tx, ty + lineOf(vf) + 2, 0);
            text([NSString stringWithFormat:@"%.0f%%", c->hp * 100], hf, RED, 0, x + w - 10, y + 8 + (rh - lineOf(hf)) / 2, 2);
            y += rh + 16 + 10;
        }
        if (!g->closeCount) text(@"None close yet.", sans(13, 400), TEXT3, 0, x, y, 0), y += lineOf(sans(13, 400)) + 10;
        return y - 10;
    }];
}

/* A card for each gym: the leader, the result and which try, turns and when, and who went out. */
- (CGFloat)drawGyms:(const StatsGame *)g run:(const RunView *)v games:(NSArray<NSNumber *> *)mine y:(CGFloat)top {
    return [self panelAt:24 y:top width:1392 content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        y += sectionHead(@"GYM REPORT CARDS", @"A loss ends the game: a try is a game", sans(12, 400), x, y, w) + 14;
        CGFloat cw = (w - 70) / 8;
        NSFont *nf = pixel(12), *rf = sans(12, 400);
        CGFloat ch = 12 + 64 + 6 + lineOf(nf) + 6 + lineOf(rf) + 6 + lineOf(rf) + 6 + 28 + 12;
        for (int b = 0; b < 8; b++) {
            const StatsFight *fight = NULL;
            char want[40];
            snprintf(want, sizeof want, "LEADER %s", LEADERS[b].name);
            for (int i = 0; i < g->fightCount; i++)
                if (g->fights[i].kind == FIGHT_GYM && !strcmp(g->fights[i].name, want)) fight = &g->fights[i];
            int tries = 1; /* this slot's games before this one lost to them */
            for (NSNumber *k in mine)
                if (archive[k.intValue].id < g->id && archive[k.intValue].end == STATS_BLACKOUT && !strcmp(archive[k.intValue].foe, want)) tries++;
            BOOL held = b < g->badges, kept = fight && fight->at.real;
            CGFloat cx = x + b * (cw + 10), cy = y + 12, mid = cx + cw / 2;
            box(TL(cx, y, cw, ch), GROUND, 1, LINE, 1, 12);
            CGFloat alpha = held || fight ? 1 : 0.4;
            drawIcon([self trainer:LEADERS[b].picture], TL(mid - 45, cy, 64, 64), alpha);
            drawIcon(badges[b], TL(mid + 21, cy + 40, 24, 24), held ? 1 : 0.25);
            cy += 64 + 6;
            text(@(LEADERS[b].name), nf, held ? TEXT : TEXT3, 1, mid, cy, 1);
            cy += lineOf(nf) + 6;
            NSString *result = fight && fight->result == 2 ? @"Lost" : held ? [NSString stringWithFormat:@"Won · %@ try", ordinal(tries)] : fight ? @"In battle" : @"Not yet";
            text(result, rf, fight && fight->result == 2 ? RED : held ? GREEN : TEXT3, 0, mid, cy, 1);
            cy += lineOf(rf) + 6;
            NSString *detail = kept ? [NSString stringWithFormat:@"%d turns · %@", fight->turns, hm(fight->at.play)] : held ? @"not kept" : [NSString stringWithFormat:@"top Lv %d", gymTop[b]];
            text(detail, rf, TEXT2, 0, mid, cy, 1);
            cy += lineOf(rf) + 6;
            int out = 0;
            for (int k = 0; fight && k < 6 && fight->sentOut[k]; k++) out++;
            for (int k = 0; k < out; k++) drawIcon([self icon:fight->sentOut[k] shadow:NO], TL(mid - out * 14 + k * 28, cy, 28, 28), 1);
        }
        return y + ch;
    }];
}

/* The Pokédex as it filled up, and how each one came in, the latest first. */
- (CGFloat)drawCatches:(const StatsGame *)g run:(const RunView *)v now:(BOOL)now x:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        y += sectionHead(@"POKÉDEX · HOW EACH ONE CAME IN", [NSString stringWithFormat:@"%d owned · the latest first", g->owned], sans(12, 400), x, y, w) + 12;
        /* owned over play time, in twelve bars */
        int bars = 12, most = 1, at[12];
        for (int k = 0; k < bars; k++) {
            uint32_t t = (uint32_t)(g->play * (k + 1.0) / bars);
            at[k] = 0;
            for (int i = 0; i < g->dexCount && g->dex[i].play <= t; i++) at[k] = g->dex[i].owned;
            most = MAX(most, at[k]);
        }
        CGFloat bw = (w - 4 * (bars - 1)) / bars;
        for (int k = 0; k < bars; k++) {
            CGFloat bh = fmax(at[k] ? 3 : 0, 70.0 * at[k] / most);
            fill(TL(x + k * (bw + 4), y + 70 - bh, bw, bh), k == bars - 1 ? CYAN : 0x2C4A70, 1, 3);
        }
        y += 70 + 12;
        NSFont *af = pixel(9);
        text(@"0H", af, TEXT3, 0, x, y, 0);
        text(@"OWNED OVER PLAY TIME", af, TEXT3, 0, x + w / 2, y, 1);
        text([NSString stringWithFormat:@"%uH", (g->play + 1799) / 3600], af, TEXT3, 0, x + w, y, 2);
        y += lineOf(af) + 12 + 4;
        CGFloat fr = w - 32 - 64 - 52 - 74 - 40, cx[6] = {x, x + 40, x + 40 + fr / 2 + 8, x + 40 + fr + 16, x + 40 + fr + 16 + 72, x + 40 + fr + 16 + 72 + 60};
        NSString *heads[6] = {@"", @"SPECIES · HOW", @"WHERE", @"WHEN", @"ODDS", @"TOOK"};
        for (int c = 1; c < 6; c++) text(heads[c], af, TEXT3, 1, cx[c], y, 0);
        y += lineOf(af) + 12;
        NSMutableArray<NSNumber *> *list = [NSMutableArray new];
        for (int n = 1; n <= 386; n++)
            if (g->species[n].caught.real) [list addObject:@(n)];
        [list sortUsingComparator:^NSComparisonResult(NSNumber *a, NSNumber *b) { return g->species[a.intValue].caught.frame > g->species[b.intValue].caught.frame ? NSOrderedAscending : NSOrderedDescending; }];
        for (int i = 0; i < g->monCount && list.count < 8; i++) { /* ...and some from before the recorder */
            int n = frNational(self.rom, g->mons[i].now.species);
            if (g->mons[i].before && n > 0 && n <= 386 && ![list containsObject:@(n)]) [list addObject:@(n)];
        }
        NSFont *nf = pixel(12), *hf = sans(11, 400), *wf = sans(12, 400), *tf = mono(11);
        for (NSUInteger k = 0; k < list.count && k < 8; k++) {
            int n = list[k].intValue;
            const StatsSpecies *sp = &g->species[n];
            unsigned hc;
            int from, level;
            BOOL evolved = evolvedTo(self.rom, g, n, &from, &level) && !(sp->how == GOT_WILD && sp->odds);
            NSString *how = gotHow(evolved ? GOT_EVOLVED : sp->how, &hc), *where = [self place:sp->caughtMap];
            if (evolved) where = [NSString stringWithFormat:@"from %@ at Lv %d", [self speciesName:from], level];
            BOOL wild = sp->how == GOT_WILD && sp->caught.real && !evolved;
            CGFloat rh = 32, cy = y + 1 + 4, base = cy + rh / 2 + (wf.ascender + wf.descender) / 2;
            fill(TL(x, y, w, 1), ROW_LINE, 1, 0);
            drawIcon([self icon:n shadow:NO], TL(x, cy, 32, 32), 1);
            CGFloat nw = textAt([self speciesName:n], nf, hex(TEXT, 1), 0, cx[1], base, 0);
            textAt(sp->caught.real ? how : @"before the recorder", hf, hex(sp->caught.real ? hc : TEXT3, 1), 0, cx[1] + nw + 6, base, 0);
            textAt(fit(sp->caught.real ? where : @"—", wf, 0, cx[3] - cx[2] - 8), wf, hex(TEXT2, 1), 0, cx[2], base, 0);
            textAt(sp->caught.real ? hm(sp->caught.play) : @"not kept", tf, hex(TEXT2, 1), 0, cx[3], base, 0);
            textAt(wild && sp->odds && sp->odds <= 100 ? [NSString stringWithFormat:@"%d%%", sp->odds] : @"—", wf, hex(TEXT, 1), 0, cx[4], base, 0);
            textAt(wild && sp->encountersToCatch ? (sp->encountersToCatch == 1 ? @"1st try" : [NSString stringWithFormat:@"%u tries", sp->encountersToCatch]) : @"—", wf, hex(TEXT, 1), 0, cx[5], base, 0);
            if (now) {
                int m = -1;
                for (int i = 0; i < g->monCount && m < 0; i++)
                    if (frNational(self.rom, g->mons[i].now.species) == n) m = i;
                if (m >= 0) [self tip:TL(x, y, cx[3] - x, rh + 9) kind:TIP_MON run:v->index arg:m];
            }
            y += 1 + 4 + rh + 4;
        }
        if (!list.count) text(@"Nothing caught yet.", sans(13, 400), TEXT3, 0, x, y, 0), y += lineOf(sans(13, 400));
        return y;
    }];
}

/* Money over play time, its biggest jumps, and where it went. */
- (CGFloat)drawWallet:(const StatsGame *)g x:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        text(@"WALLET", pixel(13), TEXT2, 2, x, y, 0);
        y += lineOf(pixel(13)) + 10;
        NSFont *mf = pixel(28), *nf = sans(12, 400);
        CGFloat mw = textAt(money(g->money), mf, hex(TEXT, 1), 0, x, baseOf(mf, y), 0);
        textAt(@" now", nf, hex(TEXT2, 1), 0, x + mw, baseOf(mf, y), 0);
        y += lineOf(mf) + 10;
        /* the three biggest jumps, and who they came from (a fight that ended just then) */
        uint32_t jumpAt[3] = {0}, jump[3] = {0};
        for (int i = 1; i < g->walletCount; i++) {
            uint32_t up = g->wallet[i].money > g->wallet[i - 1].money ? g->wallet[i].money - g->wallet[i - 1].money : 0;
            for (int k = 0; k < 3; k++)
                if (up > jump[k]) {
                    for (int m = 2; m > k; m--) jump[m] = jump[m - 1], jumpAt[m] = jumpAt[m - 1];
                    jump[k] = up, jumpAt[k] = g->wallet[i].play;
                    break;
                }
        }
        int bars = 20;
        uint32_t most = 1, at[20];
        for (int k = 0; k < bars; k++) {
            uint32_t t = (uint32_t)(g->play * (k + 1.0) / bars);
            at[k] = 0;
            for (int i = 0; i < g->walletCount && g->wallet[i].play <= t; i++) at[k] = g->wallet[i].money;
            most = MAX(most, at[k]);
        }
        CGFloat bw = (w - 3 * (bars - 1)) / bars;
        for (int k = 0; k < bars; k++) {
            uint32_t from = (uint32_t)(g->play * (double)k / bars), to = (uint32_t)(g->play * (k + 1.0) / bars);
            BOOL spike = NO;
            for (int j = 0; j < 3; j++) spike |= jump[j] && jumpAt[j] > from && jumpAt[j] <= to;
            CGFloat bh = fmax(at[k] ? 2 : 0, 80.0 * at[k] / most);
            fill(TL(x + k * (bw + 3), y + 80 - bh, bw, bh), spike ? GREEN : 0x2A3A4A, 1, 2);
        }
        y += 80 + 10;
        NSMutableArray *spikes = [NSMutableArray new];
        for (int j = 0; j < 3 && jump[j]; j++) {
            NSString *who = nil;
            for (int i = 0; i < g->fightCount && !who; i++) {
                const StatsFight *f = &g->fights[i];
                if (f->at.play <= jumpAt[j] && jumpAt[j] <= f->at.play + f->frames / 60 + 120) who = titled(f->name);
            }
            [spikes addObject:[NSString stringWithFormat:@"%@%@ at %@", who ? [who stringByAppendingString:@" "] : @"", money(jump[j]), hm(jumpAt[j])]];
        }
        y += wrap(spikes.count ? [@"Biggest jumps: " stringByAppendingString:[spikes componentsJoinedByString:@" · "]] : @"No money changed hands yet", nf, TEXT2, x, y, w, 0) + 10;
        /* the receipt: what it bought, the most first, and what trainers paid */
        NSMutableArray<NSNumber *> *bought = [NSMutableArray new];
        for (int i = 0; i < g->boughtCount; i++) [bought addObject:@(i)];
        [bought sortUsingComparator:^NSComparisonResult(NSNumber *a, NSNumber *b) { return g->bought[a.intValue].spent > g->bought[b.intValue].spent ? NSOrderedAscending : NSOrderedDescending; }];
        NSFont *rf = mono(12), *lf = pixel(10);
        int lines = (int)MIN(bought.count, 6);
        CGFloat rh = lineOf(lf) + 6 + lines * (lineOf(rf) + 6) + 1 + 6 + lineOf(rf);
        fill(TL(x, y, w, rh + 24), GROUND, 1, 10);
        CGFloat cy = y + 12;
        text(@"RECEIPT · WHERE IT WENT", lf, TEXT2, 1.5, x + 12, cy, 0);
        cy += lineOf(lf) + 6;
        for (int k = 0; k < lines; k++) {
            const typeof(g->bought[0]) *b = &g->bought[bought[k].intValue];
            char item[16] = "";
            if (b->item != SPENT_SAFARI && b->item != SPENT_OTHER) frItemName(self.rom, b->item, item);
            NSString *what = b->item == SPENT_SAFARI ? @"Safari Zone" : b->item == SPENT_OTHER ? @"Other" : titled(item);
            if (b->count > 1 && b->item != SPENT_SAFARI && ![what hasSuffix:@"s"]) what = [what stringByAppendingString:@"s"];
            text([NSString stringWithFormat:@"%@ ×%u", what, b->count], rf, TEXT, 0, x + 12, cy, 0);
            text(money(b->spent), rf, TEXT, 0, x + w - 12, cy, 2);
            cy += lineOf(rf) + 6;
        }
        if (!measuring) {
            NSBezierPath *p = [NSBezierPath bezierPath];
            [p moveToPoint:NSMakePoint(x + 12, cy + 0.5)], [p lineToPoint:NSMakePoint(x + w - 12, cy + 0.5)];
            CGFloat dash[2] = {3, 3};
            [p setLineDash:dash count:2 phase:0];
            [hex(GHOST, 1) setStroke];
            [p stroke];
        }
        cy += 1 + 6;
        text(@"Earned from trainers", rf, TEXT, 0, x + 12, cy, 0);
        text(money(g->fromTrainers), rf, GREEN, 0, x + w - 12, cy, 2);
        return y + rh + 24;
    }];
}

/* The game's own counters. */
- (CGFloat)drawCounters:(const StatsGame *)g x:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        text(@"BY THE NUMBERS", pixel(13), TEXT2, 2, x, y, 0);
        y += lineOf(pixel(13)) + 12;
        struct { uint32_t v; NSString *k; } c[9] = {{g->counters[5], @"steps"}, {g->counters[43], @"ledges jumped"}, {g->counters[15], @"Pokémon Center visits"},
                                                   {g->counters[11], @"catches"}, {g->counters[17], @"Safari Zone trips"}, {g->counters[27], @"times it used Struggle"},
                                                   {g->counters[26], @"Splashes"}, {g->counters[28], @"slot jackpots"}, {g->counters[13] + g->counters[21], @"eggs hatched · trades"}};
        NSFont *vf = pixel(18), *kf = sans(12, 400);
        int cols = MAX(1, (int)((w + 8) / 158));
        CGFloat cw = (w - 8 * (cols - 1)) / cols;
        for (int r = 0; r < 9; r += cols) {
            CGFloat rh = 0;
            for (int k = r; k < 9 && k < r + cols; k++) rh = fmax(rh, 12 + lineOf(vf) + 2 + wrapHeight(c[k].k, kf, cw - 24) + 12);
            for (int k = r; k < 9 && k < r + cols; k++) {
                CGFloat cx = x + (k - r) * (cw + 8);
                fill(TL(cx, y, cw, rh), GROUND, 1, 10);
                text(number(c[k].v), vf, TEXT, 0, cx + 12, y + 12, 0);
                wrap(c[k].k, kf, TEXT2, cx + 12, y + 12 + lineOf(vf) + 2, cw - 24, 0);
            }
            y += rh + 8;
        }
        return y - 8;
    }];
}

/* Time on each map, by place (a building's floors together), the most first. */
- (CGFloat)drawMaps:(const StatsGame *)g x:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        text(@"WHERE IT SPENT ITS TIME", pixel(13), TEXT2, 2, x, y, 0);
        y += lineOf(pixel(13)) + 8;
        NSMutableDictionary<NSString *, NSNumber *> *by = [NSMutableDictionary new];
        for (int i = 0; i < g->mapCount; i++) {
            NSString *p = [self place:g->maps[i].map];
            NSRange dot = [p rangeOfString:@" · "];
            if (dot.location != NSNotFound) p = [p substringToIndex:dot.location];
            by[p] = @(by[p].doubleValue + g->maps[i].frames);
        }
        NSArray<NSString *> *places = [by keysSortedByValueUsingComparator:^NSComparisonResult(NSNumber *a, NSNumber *b) { return [b compare:a]; }];
        NSFont *nf = sans(13, 400), *tf = mono(12);
        CGFloat rh = fmax(lineOf(nf), lineOf(tf));
        double most = places.count ? by[places[0]].doubleValue : 1;
        for (NSUInteger k = 0; k < places.count && k < 8; k++) {
            double frames = by[places[k]].doubleValue;
            text(fit(places[k], nf, 0, w - 90 - 44 - 16), nf, TEXT, 0, x, y + (rh - lineOf(nf)) / 2, 0);
            bar(TL(x + w - 44 - 8 - 90, y + rh / 2 - 3, 90, 6), frames / most, CYAN);
            text(hm((uint32_t)(frames / 60)), tf, TEXT2, 0, x + w, y + (rh - lineOf(tf)) / 2, 2);
            y += rh + 8;
        }
        if (!places.count) text(@"Nothing timed yet.", nf, TEXT3, 0, x, y, 0), y += rh + 8;
        return y - 8;
    }];
}

/* The bot in this game: its time, stalls, heal trips, the lessons it carried, its speed. */
- (CGFloat)drawBot:(const StatsGame *)g run:(const RunView *)v now:(BOOL)now x:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        text(@"THE BOT, THIS GAME", pixel(13), TEXT2, 2, x, y, 0);
        y += lineOf(pixel(13)) + 10;
        y = [self activityBar:g->activity x:x y:y w:w] + 10;
        int longest = -1;
        for (int i = 0; i < g->stallCount; i++)
            if (longest < 0 || g->stalls[i].lost > g->stalls[longest].lost) longest = i;
        double hours = g->play / 3600.0;
        NSMutableArray *rows = [NSMutableArray new];
        [rows addObject:@[@"Stalls repaired", [NSString stringWithFormat:@"%@ · %@ lost to them", number(g->stallTotal), hm(g->stallLost / 60)]]];
        [rows addObject:@[@"Heal trips", hours >= 0.5 ? [NSString stringWithFormat:@"%.1f an hour (%u visits in %@)", g->counters[15] / hours, g->counters[15], hm(g->play)] : @"—"]];
        uint32_t traded = g->activity[BOT_TRADE], waited = g->activity[BOT_TRADE_WAIT];
        if (traded || waited) /* (frames: 60 a second) */
            [rows addObject:@[@"Trading", [NSString stringWithFormat:@"%@ to and at the Cable Club · %@ of it waiting for the other run", hm((traded + waited) / 60), hm(waited / 60)]]];
        if (now) [rows addObject:@[@"Lessons carried", [self lessonsOf:&v->bot]]];
        if (longest >= 0)
            [rows addObject:@[@"Longest stall", [NSString stringWithFormat:@"%@, %@: %@", [self placeTight:g->stalls[longest].map], hm(g->stalls[longest].lost / 60), @(g->stalls[longest].why)]]];
        [rows addObject:@[@"Stall-free stretch", hm(MAX(g->stallFree, g->play > g->lastStall ? g->play - g->lastStall : 0))]];
        if (g->fpsCount) [rows addObject:@[@"Emulation", [NSString stringWithFormat:@"%.0f frames a second (%.1f×)", g->fps[g->fpsCount - 1].fps, g->fps[g->fpsCount - 1].fps / 60]]];
        NSFont *f = sans(13, 400);
        for (NSArray *r in rows) {
            CGFloat h = wrapHeight(r[1], f, w - 180);
            fill(TL(x, y, w, 1), ROW_LINE, 1, 0);
            text(r[0], f, TEXT2, 0, x, y + 7, 0);
            wrap(r[1], f, TEXT, x + 180, y + 7, w - 180, 0);
            y += 1 + 6 + h + 6 + 10;
        }
        return y - 10;
    }];
}

/* This slot's other games, and its Hall of Fame. */
- (CGFloat)drawPast:(const StatsGame *)g run:(const RunView *)v games:(NSArray<NSNumber *> *)mine x:(CGFloat)left y:(CGFloat)top w:(CGFloat)width {
    return [self panelAt:left y:top width:width content:^CGFloat(CGFloat x, CGFloat y, CGFloat w) {
        text(@"THIS SLOT'S OTHER GAMES", pixel(13), TEXT2, 2, x, y, 0);
        y += lineOf(pixel(13)) + 12;
        NSMutableArray<NSNumber *> *others = [NSMutableArray new];
        for (NSInteger k = (NSInteger)mine.count - 1; k >= 0 && others.count < 4; k--)
            if (archive[mine[k].intValue].id != g->id) [others addObject:mine[k]];
        if (others.count) y = [self gameGrid:others x:x y:y w:w mixed:NO] + 12;
        else text(@"None: this is its first.", sans(13, 400), TEXT3, 0, x, y, 0), y += lineOf(sans(13, 400)) + 12;
        const StatsMon *fame = g->hallOfFameCount ? g->hallOfFame : NULL;
        int famous = g->hallOfFameCount;
        NSFont *tf = pixel(13), *nf = sans(13, 400);
        CGFloat h = 16 + lineOf(tf) + 8 + (fame ? 32 + lineOf(pixel(9)) : wrapHeight(@"When a game wins, its six go here: the ones that beat the Champion, and their levels.", nf, w - 34)) + 16;
        box(TL(x, y, w, h), 0x17150E, 1, 0x4A3F22, 1, 12);
        text(@"HALL OF FAME", tf, 0xFFD166, 1.5, x + 17, y + 16, 0);
        uint32_t championAt = 0;
        for (int i = 0; i < g->milestoneCount; i++)
            if (g->milestones[i].kind == MILESTONE_CHAMPION) championAt = g->milestones[i].at.play;
        text(fame ? [NSString stringWithFormat:@"Champion at %@", hm(championAt)] : @"empty so far", sans(12, 400), TEXT2, 0, x + w - 17, y + 16, 2);
        if (fame)
            for (int k = 0; k < famous && k < 6; k++) {
                drawIcon([self icon:fame[k].species shadow:NO], TL(x + 17 + k * 40, y + 16 + lineOf(tf) + 8, 32, 32), 1);
                text(@(fame[k].level).stringValue, pixel(9), TEXT2, 0, x + 17 + k * 40 + 16, y + 16 + lineOf(tf) + 8 + 32, 1);
            }
        else wrap(@"When a game wins, its six go here: the ones that beat the Champion, and their levels.", nf, 0xC9B98A, x + 17, y + 16 + lineOf(tf) + 8, w - 34, 0);
        return y + h;
    }];
}

#pragma mark Hover cards

/* The card showing, its top-left at o; returns its size (lay it out with measuring on to learn it). */
- (NSSize)drawCardAt:(NSPoint)o {
    if (tipKind == TIP_SPECIES) return [self speciesCard:tipArg at:o];
    if (tipKind == TIP_MON) return [self monCard:tipRun index:tipArg at:o];
    return NSZeroSize;
}

/* A card's shape with the designs' drop shadow under it. */
static void cardShadow(NSRect r, CGFloat radius) {
    if (measuring) return;
    [NSGraphicsContext saveGraphicsState];
    NSShadow *s = [NSShadow new];
    s.shadowOffset = NSMakeSize(0, -18), s.shadowBlurRadius = 40, s.shadowColor = [NSColor colorWithWhite:0 alpha:0.55];
    [s set];
    fill(r, GROUND, 1, radius);
    [NSGraphicsContext restoreGraphicsState];
}

/* Where a species lives in one game, from its Pokédex table: the wild places with their odds (a building's floors
   together, "Mt Moon 1F 1% · B2F 6%"), then the other ways. */
- (NSString *)livesIn:(int)n game:(int)game {
    FR *fr = game && self.leafGreen ? self.leafGreen : self.rom;
    const DexTable *t = dexTable(fr);
    NSMutableArray<NSDictionary *> *wild = [NSMutableArray new];
    NSMutableArray *other = [NSMutableArray new];
    for (int i = 0; i < t->count; i++) {
        const DexSource *s = &t->sources[i];
        if (s->species != n) continue;
        NSString *where = s->map >= 0 ? [self place:s->map] : @"";
        if (dexWild(s->how)) {
            NSString *way = s->how == DEX_GRASS ? @"" : [NSString stringWithFormat:@" (%s)", dexHowName(s->how)];
            [wild addObject:@{@"p": where, @"t": [NSString stringWithFormat:@"%d%%%@", s->percent, way], @"n": @(s->percent)}];
            continue;
        }
        NSString *what = nil;
        switch (s->how) {
        case DEX_STARTER: what = @"a starter, from Professor Oak"; break;
        case DEX_GIFT: what = [@"a gift at " stringByAppendingString:where]; break;
        case DEX_STATIC: what = [@"one chance at " stringByAppendingString:where]; break;
        case DEX_TRADE: what = [NSString stringWithFormat:@"an in-game trade for %@", [self speciesName:s->from]]; break;
        case DEX_FOSSIL: what = @"a fossil, revived on Cinnabar"; break;
        case DEX_PRIZE: what = [NSString stringWithFormat:@"a Celadon Game Corner prize (%d coins)", s->param]; break;
        case DEX_EVOLVE:
            what = s->method == 4 ? [NSString stringWithFormat:@"raise %@ to Lv %d", [self speciesName:s->from], s->param]
                   : s->method == 7 ? [NSString stringWithFormat:@"%@ with a stone", [self speciesName:s->from]]
                   : s->method == 5 ? [NSString stringWithFormat:@"trade %@ to evolve it", [self speciesName:s->from]]
                                    : [NSString stringWithFormat:@"evolve %@", [self speciesName:s->from]];
            break;
        }
        if (what && ![other containsObject:what]) [other addObject:what];
    }
    [wild sortUsingDescriptors:@[[NSSortDescriptor sortDescriptorWithKey:@"n" ascending:NO]]];
    NSMutableArray *parts = [NSMutableArray new];
    NSString *last = nil;
    for (NSUInteger k = 0; k < wild.count && k < 4; k++) {
        NSString *p = wild[k][@"p"], *head = p, *tail = nil;
        NSRange dot = [p rangeOfString:@" · "];
        if (dot.location != NSNotFound) head = [p substringToIndex:dot.location], tail = [p substringFromIndex:NSMaxRange(dot)];
        NSString *name = tail && [head isEqualToString:last] ? tail : tail ? [NSString stringWithFormat:@"%@ %@", head, tail] : p;
        [parts addObject:[NSString stringWithFormat:@"%@ %@", name, wild[k][@"t"]]];
        last = head;
    }
    if (wild.count > 4) [parts addObject:[NSString stringWithFormat:@"%lu more", (unsigned long)wild.count - 4]];
    [parts addObjectsFromArray:other];
    return parts.count ? [parts componentsJoinedByString:@" · "] : @"not in this game";
}

/* The plan for a species, from the runs that haven't got it: how most of them will, and which. */
- (NSString *)planFor:(int)n label:(NSString **)label {
    if (n < 1 || n > DEX_KANTO) return *label = nil, nil;
    int votes[DEX_ACTIONS] = {0}, pick = -1;
    for (int i = 0; i < count; i++)
        if (!views[i].owned[n]) votes[views[i].bot.dex.e[n].action]++;
    for (int a = 0; a < DEX_ACTIONS; a++)
        if (votes[a] && (pick < 0 || votes[a] > votes[pick])) pick = a;
    if (pick < 0) return *label = nil, nil;
    NSMutableArray *who = [NSMutableArray new];
    NSString *text = nil;
    int need = DEX_NEEDS;
    for (int i = 0; i < count; i++) {
        const DexEntry *e = &views[i].bot.dex.e[n];
        if (views[i].owned[n] || e->action != pick) continue;
        [who addObject:[NSString stringWithFormat:@"%02d", i + 1]];
        if (!text && e->text[0]) text = @(e->text), need = e->need;
    }
    static NSString *names[DEX_ACTIONS] = {@"OWNED", @"CATCH NOW", @"HUNTING", @"NEEDED NOW", @"GET NOW", @"LATER", @"NO WAY YET"};
    *label = pick == DEX_LATER && need >= DEX_NEED_CHAMPION && need < DEX_NEEDS ? @"POST-GAME" : names[pick];
    NSString *runs = (int)who.count == count && count > 1 ? @"every run" : who.count == 1 ? [@"Run " stringByAppendingString:who[0]]
                                                                                   : [@"Runs " stringByAppendingString:[who componentsJoinedByString:@", "]];
    return [NSString stringWithFormat:@"%@ (%@)", text ?: @"no plan yet", runs];
}

/* One species across every run: who has it and how they got it, where it lives, the plan, and any shiny. A species no
   one has gets the small card: where it lives and the plan. */
- (NSSize)speciesCard:(int)n at:(NSPoint)o {
    CGFloat W = 470, x = o.x, y = o.y, iw = W - 38;
    int owners = 0, spotted = 0;
    for (int i = 0; i < count; i++) owners += views[i].owned[n], spotted += views[i].seen[n] || views[i].owned[n];
    NSString *name = [self speciesName:n], *planLabel, *plan = [self planFor:n label:&planLabel];
    NSString *fr = [self livesIn:n game:0], *lg = self.leafGreen ? [self livesIn:n game:1] : nil;
    NSFont *nf = pixel(20), *numf = pixel(12), *cf = pixel(10), *sf = sans(13, 400), *bf = sans(12, 400), *lf = pixel(10), *rf = pixel(10), *chf = pixel(9);
    if (!owners) { /* the small card */
        NSFont *sn = pixel(16), *snum = pixel(11);
        NSString *seen = spotted ? [NSString stringWithFormat:@"Nobody owns it · %d ha%s seen it", spotted, spotted == 1 ? "s" : "ve"] : @"Nobody owns it · nobody has seen it";
        NSString *where = !lg || [fr isEqualToString:lg] ? fr : [NSString stringWithFormat:@"FireRed: %@ · LeafGreen: %@", fr, lg];
        NSAttributedString *(^line)(NSString *, NSString *) = ^NSAttributedString *(NSString *k, NSString *v) {
            NSMutableAttributedString *a = [[NSMutableAttributedString alloc] initWithString:[k stringByAppendingString:@" "] attributes:style(bf, hex(TEXT2, 1), 0)];
            [a appendAttributedString:[[NSAttributedString alloc] initWithString:v attributes:style(bf, hex(TEXT, 1), 0)]];
            return a;
        };
        NSAttributedString *a = line(@"Where:", where), *b = plan ? line(@"Plan:", plan) : nil;
        CGFloat ah = ceil([a boundingRectWithSize:NSMakeSize(iw, 1e4) options:NSStringDrawingUsesLineFragmentOrigin].size.height);
        CGFloat bh = b ? ceil([b boundingRectWithSize:NSMakeSize(iw, 1e4) options:NSStringDrawingUsesLineFragmentOrigin].size.height) : 0;
        CGFloat colH = lineOf(sn) + 4 + lineOf(bf), head = 14 + fmax(64, colH) + 14, h = head + ah + (b ? 6 + bh : 0) + 14 + 2;
        NSRect r = TL(x, y, W, h);
        cardShadow(r, 16);
        box(r, 0x151922, 1, 0x2B3140, 1, 16);
        drawIcon([self front:n shiny:NO white:YES], TL(x + 19, y + 1 + 14 + (head - 28 - 64) / 2, 64, 64), 0.22);
        CGFloat tx = x + 19 + 64 + 14, ty = y + 1 + 14 + (fmax(64, colH) - colH) / 2;
        CGFloat w1 = textAt(name, sn, hex(TEXT, 1), 1, tx, baseOf(sn, ty), 0);
        textAt([NSString stringWithFormat:@"#%03d", n], snum, hex(TEXT3, 1), 0, tx + w1 + 8, baseOf(sn, ty), 0);
        text(seen, bf, TEXT2, 0, tx, ty + lineOf(sn) + 4, 0);
        CGFloat cy = y + 1 + head;
        if (!measuring) [a drawWithRect:TL(x + 19, cy, iw, ah) options:NSStringDrawingUsesLineFragmentOrigin];
        if (b && !measuring) [b drawWithRect:TL(x + 19, cy + ah + 6, iw, bh) options:NSStringDrawingUsesLineFragmentOrigin];
        return NSMakeSize(W, h);
    }
    /* the rows: each run, its status and what it knows */
    NSMutableArray<NSArray *> *rows = [NSMutableArray new];
    for (int i = 0; i < count; i++) {
        const StatsSpecies *sp = haveGame[i] ? &games[i]->species[n] : NULL;
        NSString *status, *what;
        if (views[i].owned[n]) {
            status = @"CAUGHT";
            int from, level;
            if (sp && sp->caught.real && evolvedTo(self.rom, games[i], n, &from, &level) && !(sp->how == GOT_WILD && sp->odds))
                what = [NSString stringWithFormat:@"Evolved from %@ at Lv %d · %@ played", [self speciesName:from], level, hm(sp->caught.play)];
            else if (sp && sp->caught.real) {
                NSMutableArray *bits = [NSMutableArray arrayWithObject:capitalized(gotHow(sp->how, NULL))];
                [bits addObject:sp->how == GOT_WILD && sp->odds ? [NSString stringWithFormat:@"%@ at %d%%", [self place:sp->caughtMap], sp->odds] : [self place:sp->caughtMap]];
                [bits addObject:[NSString stringWithFormat:@"%@ played", hm(sp->caught.play)]];
                if (sp->how == GOT_WILD && sp->encountersToCatch)
                    [bits addObject:sp->encountersToCatch == 1 ? @"1st encounter" : [NSString stringWithFormat:@"%u encounters", sp->encountersToCatch]];
                char ball[16] = "";
                if (sp->ball) frItemName(self.rom, sp->ball, ball);
                if (ball[0]) [bits addObject:titled(ball)];
                what = [bits componentsJoinedByString:@" · "];
            } else what = @"Before the recorder: when and how weren't kept";
        } else if (views[i].seen[n]) {
            status = @"SEEN";
            what = sp && sp->seen.real ? [NSString stringWithFormat:@"Seen on %@", [self place:sp->seenMap]] : @"Seen, not caught";
            if (n <= DEX_KANTO && views[i].bot.dex.e[n].text[0]) what = [what stringByAppendingFormat:@" · %s", views[i].bot.dex.e[n].text];
        } else {
            status = @"NOT YET";
            what = n <= DEX_KANTO && views[i].bot.dex.e[n].text[0] ? @(views[i].bot.dex.e[n].text) : @"—";
        }
        [rows addObject:@[status, what]];
    }
    NSMutableArray<NSArray *> *lives = [NSMutableArray new];
    if (!lg || [fr isEqualToString:lg]) [lives addObject:@[@"Both", fr, @(TEXT2)]];
    else [lives addObject:@[@"FireRed", fr, @(PINK)]], [lives addObject:@[@"LeafGreen", lg, @(0x7FDCA2)]];
    NSString *shiny = nil;
    for (int i = 0; i < count && !shiny; i++)
        for (int k = 0; haveGame[i] && k < games[i]->shinyCount && !shiny; k++)
            if (games[i]->shinies[k].species == n)
                shiny = [NSString stringWithFormat:@"Run %02d met a shiny one on %@%@", i + 1, [self place:games[i]->shinies[k].map], games[i]->shinies[k].caught ? @" and caught it" : @""];
    /* measure */
    FRSpecies info;
    frSpeciesInfo(self.rom, n, &info);
    CGFloat colH = lineOf(nf) + 4 + lineOf(cf) + 6 + 4 + lineOf(sf), head = 16 + fmax(76, colH) + 16, textW = iw - 58 - 76 - 16;
    CGFloat body = lineOf(lf);
    for (NSArray *r in rows) body += 8 + fmax(lineOf(chf) + 4, wrapHeight(r[1], bf, textW));
    body += 8 + 4 + 1 + 4 + 8 + lineOf(lf);
    for (NSArray *hrow in lives) body += 4 + wrapHeight(hrow[1], bf, iw - 100);
    body -= 4;
    if (plan) body += 8 + 4 + 1 + 4 + 8 + fmax(lineOf(chf) + 6, wrapHeight(plan, bf, iw - 10 - widthOf(planLabel, chf, 1) - 14));
    body += 8 + 40;
    CGFloat h = 1 + head + 14 + body + 14 + 1;
    NSRect r = TL(x, y, W, h);
    cardShadow(r, 16);
    box(r, 0x151922, 1, 0x2B3140, 1, 16);
    if (!measuring) {
        [NSGraphicsContext saveGraphicsState];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 1, 1) xRadius:15 yRadius:15] addClip];
        fill(TL(x + 1, y + 1, W - 2, head), 0x1A1F2A, 1, 0);
        [NSGraphicsContext restoreGraphicsState];
    }
    CGFloat inner = fmax(76, colH), cy = y + 1 + 16;
    drawIcon([self front:n shiny:NO white:NO], TL(x + 1 + 18 - 10, cy + (inner - 76) / 2 - 10, 96, 96), 1);
    CGFloat tx = x + 1 + 18 - 10 + 96 - 6 + 14, ty = cy + (inner - colH) / 2;
    CGFloat w1 = textAt(name, nf, hex(TEXT, 1), 1, tx, baseOf(nf, ty), 0);
    textAt([NSString stringWithFormat:@"#%03d", n], numf, hex(TEXT3, 1), 0, tx + w1 + 8, baseOf(nf, ty), 0);
    ty += lineOf(nf) + 4;
    CGFloat chx = tx;
    for (int k = 0; k < 2; k++) {
        if (k && info.types[1] == info.types[0]) break;
        chx += chip(typeName(self.rom, info.types[k]), cf, 1, SOFT, TRACK, chx, ty, 8, 3, 6) + 6;
    }
    ty += lineOf(cf) + 6 + 4;
    text([NSString stringWithFormat:@"%d of %d runs own it · %d ha%s seen it", owners, count, spotted, spotted == 1 ? "s" : "ve"], sf, TEXT2, 0, tx, ty, 0);
    CGFloat bx = x + 1 + 18;
    cy = y + 1 + head + 14;
    text(@"IN EACH RUN", lf, TEXT3, 1.5, bx, cy, 0);
    cy += lineOf(lf);
    static NSDictionary *chips;
    if (!chips) chips = @{@"CAUGHT": @[@0x11291C, @0x5FD18B], @"SEEN": @[@0x16243A, @0x8CC4FF], @"NOT YET": @[@0x1A1D24, @0x7C8390]};
    for (int i = 0; i < count; i++) {
        NSArray *row = rows[i];
        CGFloat th = wrapHeight(row[1], bf, textW), ch = lineOf(chf) + 4, rh = fmax(ch, fmax(th, lineOf(rf)));
        cy += 8;
        text([NSString stringWithFormat:@"RUN %02d", i + 1], rf, runColor(i), 1, bx, cy + (rh - lineOf(rf)) / 2, 0);
        fill(TL(bx + 66, cy + (rh - ch) / 2, 76, ch), [chips[row[0]][0] unsignedIntValue], 1, 5);
        text(row[0], chf, [chips[row[0]][1] unsignedIntValue], 1, bx + 66 + 38 + 0.5, cy + (rh - ch) / 2 + 2, 1);
        wrap(row[1], bf, SOFT, bx + 66 + 76 + 8, cy + (rh - th) / 2, textW, 0);
        cy += rh;
    }
    cy += 8 + 4;
    fill(TL(bx, cy, iw, 1), LINE, 1, 0);
    cy += 1 + 4 + 8;
    text(@"WHERE IT LIVES · FROM THE ROM", lf, TEXT3, 1.5, bx, cy, 0);
    cy += lineOf(lf);
    for (NSArray *hrow in lives) {
        cy += 4;
        text(hrow[0], bf, [hrow[2] unsignedIntValue], 0, bx, cy, 0);
        cy += wrap(hrow[1], bf, TEXT, bx + 100, cy, iw - 100, 0);
    }
    if (plan) {
        cy += 8 + 4;
        fill(TL(bx, cy, iw, 1), LINE, 1, 0);
        cy += 1 + 4 + 8;
        CGFloat pw = chip(planLabel, chf, 1, LILAC, 0x2A2335, bx, cy, 7, 3, 6);
        cy += fmax(lineOf(chf) + 6, wrap(plan, bf, SOFT, bx + pw + 10, cy, iw - pw - 10, 0));
    }
    cy += 8;
    drawIcon([self front:n shiny:YES white:NO], TL(bx, cy, 40, 40), shiny ? 1 : 0.25);
    text(shiny ?: @"No shiny seen yet in any run", bf, shiny ? GOLD : TEXT3, 0, bx + 50, cy + 20 - lineOf(bf) / 2, 0);
    return NSMakeSize(W, h);
}

/* One of a run's Pokémon: its front (who it is, how it came, its moves) and its back (its battle record and where it
   stands in the team). One caught before the recorder gets a card that says what wasn't kept. arg: its index in the
   game's Pokémon, or -1 - its party slot. */
- (NSSize)monCard:(int)run index:(int)arg at:(NSPoint)o {
    if (run < 0 || run >= count || !haveGame[run]) return NSZeroSize;
    const StatsGame *g = games[run];
    int m = arg, slot = -1;
    if (arg < 0) m = -1 - arg < g->partyCount ? monOf(g, g->party[-1 - arg].personality, g->party[-1 - arg].otId) : -1;
    if (m < 0 || m >= g->monCount) return NSZeroSize;
    const StatsMonRecord *r = &g->mons[m];
    for (int i = 0; i < g->partyCount; i++)
        if (g->party[i].personality == r->now.personality && g->party[i].otId == r->now.otId) slot = i;
    int species = r->now.species;
    NSString *name = [self speciesName:species];
    char met[24] = "", ball[16] = "";
    frMapSectionName(self.rom, r->metLocation, met);
    if (r->ball) frItemName(self.rom, r->ball, ball);
    NSString *who = slot >= 0 ? [NSString stringWithFormat:@"RUN %02d · SLOT %d", run + 1, slot + 1] : [NSString stringWithFormat:@"RUN %02d · IN THE PC", run + 1];
    FRSpecies info;
    frSpeciesInfo(self.rom, species, &info);
    CGFloat x = o.x, y = o.y;
    if (r->before) { /* what the game itself keeps, and what's missing */
        CGFloat W = 700, rw = W - 3 - 28 - 150 - 16;
        NSFont *nf = pixel(16), *lvf = pixel(12), *cf = pixel(9), *bf = sans(14, 400), *kf = sans(11, 400), *vf = pixel(13), *sf = sans(12, 400), *uf = sans(11, 400);
        NSString *intro = @"Caught before the recorder existed. The card keeps what the game itself stores and says plainly what's missing.";
        NSString *from = @"From the Pokémon's own data, which every game keeps: where it was met, its level then, the ball";
        NSString *since = [NSString stringWithFormat:@"Since the recorder started: %u battle%s · %u knockout%s · fainted %u time%s", r->battles, r->battles == 1 ? "" : "s", r->kos,
                                                     r->kos == 1 ? "" : "s", r->fainted, r->fainted == 1 ? "" : "s"];
        NSArray *unknown = @[@"When it was caught", @"Throws it took", @"Battles before the recorder", @"Who it knocked out"];
        NSString *known[3][2] = {{@"Met at", met[0] ? @(met) : @"—"}, {@"Level then", r->metLevel ? [NSString stringWithFormat:@"Lv %d", r->metLevel] : @"hatched"},
                                 {@"Ball", ball[0] ? @(ball) : @"—"}};
        CGFloat tileH = 10 + lineOf(kf) + 2 + lineOf(vf) + 10, chipH = lineOf(uf) + 10;
        CGFloat ux = 0, rowsU = 1;
        for (NSString *u in unknown) {
            CGFloat uw = widthOf(u, uf, 0) + 18;
            if (ux + uw > rw) rowsU++, ux = 0;
            ux += uw + 6;
        }
        CGFloat right = wrapHeight(intro, bf, rw) + 10 + tileH + 10 + wrapHeight(from, sf, rw) + 10 + rowsU * chipH + (rowsU - 1) * 6 + 10 + wrapHeight(since, sf, rw);
        CGFloat leftH = 128 + 6 + lineOf(nf) + 6 + lineOf(cf) * 2 + 6 + 2;
        CGFloat h = 1.5 + 14 + fmax(right, leftH) + 14 + 1.5;
        NSRect box2 = TL(x, y, W, h);
        cardShadow(box2, 18);
        stripes(box2, 18);
        dashed(box2, GHOST, 18, 1.5);
        CGFloat lx = x + 1.5 + 14, cy = y + 1.5 + 14, mid = lx + 75;
        drawIcon([self front:species shiny:frShiny(r->now.personality, r->now.otId) white:NO], TL(mid - 64, cy, 128, 128), 1);
        cy += 128 + 6;
        CGFloat nw = widthOf(name, nf, 1), lw = widthOf([NSString stringWithFormat:@" Lv%d", r->now.level], lvf, 0);
        textAt(name, nf, hex(TEXT, 1), 1, mid - (nw + lw) / 2, baseOf(nf, cy), 0);
        textAt([NSString stringWithFormat:@" Lv%d", r->now.level], lvf, hex(TEXT2, 1), 0, mid - (nw + lw) / 2 + nw, baseOf(nf, cy), 0);
        cy += lineOf(nf) + 6;
        CGFloat bw = fmin(150, widthOf(@"BEFORE THE RECORDER", cf, 1) + 14), bh = (bw < 150 ? 1 : 2) * lineOf(cf) + 6;
        fill(TL(mid - bw / 2, cy, bw, bh), 0x1A1D24, 1, 6);
        dashed(TL(mid - bw / 2, cy, bw, bh), GHOST, 6, 1);
        text(@"BEFORE THE RECORDER", cf, TEXT2, 1, mid, cy + 3, 1);
        CGFloat rx = lx + 150 + 16;
        cy = y + 1.5 + 14;
        cy += wrap(intro, bf, TEXT, rx, cy, rw, 0) + 10;
        CGFloat tw = (rw - 16) / 3;
        for (int k = 0; k < 3; k++) {
            CGFloat kx = rx + k * (tw + 8);
            fill(TL(kx, cy, tw, tileH), GROUND, 1, 10);
            text(known[k][0], kf, TEXT2, 0, kx + 10, cy + 10, 0);
            text(fit(known[k][1], vf, 0, tw - 20), vf, TEXT, 0, kx + 10, cy + 10 + lineOf(kf) + 2, 0);
        }
        cy += tileH + 10;
        cy += wrap(from, sf, TEXT2, rx, cy, rw, 0) + 10;
        ux = 0;
        for (NSString *u in unknown) {
            CGFloat uw = widthOf(u, uf, 0) + 18;
            if (ux + uw > rw) ux = 0, cy += chipH + 6;
            dashed(TL(rx + ux, cy, uw, chipH), GHOST, 6, 1);
            text(u, uf, TEXT3, 0, rx + ux + 9, cy + 5, 0);
            ux += uw + 6;
        }
        cy += chipH + 10;
        wrap(since, sf, TEXT2, rx, cy, rw, 0);
        return NSMakeSize(W, h);
    }
    /* the team's MVPs: by knockouts, then damage dealt */
    int order[STATS_MONS], n = 0;
    for (int i = 0; i < g->monCount; i++)
        if (g->mons[i].battles) order[n++] = i;
    for (int a = 0; a < n; a++)
        for (int b = a + 1; b < n; b++) {
            const StatsMonRecord *p = &g->mons[order[a]], *q = &g->mons[order[b]];
            if (q->kos > p->kos || (q->kos == p->kos && q->damageDealt > p->damageDealt)) {
                int t = order[a];
                order[a] = order[b], order[b] = t;
            }
        }
    int rank = 0;
    for (int k = 0; k < n && k < 3; k++)
        if (order[k] == m) rank = k + 1;
    /* how it came: its first form, then each evolution */
    NSMutableArray<NSArray *> *chain = [NSMutableArray new];
    int first = r->evolutionCount ? r->evolutions[0].from : species;
    NSString *came;
    if (r->how == GOT_GIFT && r->metLevel == 5 && first == (int[]){1, 7, 4}[g->starter]) came = @"from Professor Oak · Pallet Town · Lv 5 · game start";
    else {
        NSMutableArray *bits = [NSMutableArray arrayWithObject:r->how == GOT_WILD ? @"caught" : gotHow(r->how, NULL)];
        if (r->caughtMap) bits[0] = [bits[0] stringByAppendingFormat:@" on %@", [self place:r->caughtMap]];
        else if (met[0]) bits[0] = [bits[0] stringByAppendingFormat:@" at %@", titled(met)];
        if (r->metLevel) [bits addObject:[NSString stringWithFormat:@"Lv %d", r->metLevel]];
        if (ball[0] && r->how == GOT_WILD) [bits addObject:titled(ball)];
        if (r->caught.real) [bits addObject:[NSString stringWithFormat:@"%@ played", hm(r->caught.play)]];
        if (r->how == GOT_WILD && r->throws) [bits addObject:[NSString stringWithFormat:@"%d throw%s", r->throws, r->throws == 1 ? "" : "s"]];
        came = [bits componentsJoinedByString:@" · "];
    }
    [chain addObject:@[@(first), came]];
    for (int e = 0; e < r->evolutionCount && e < 2; e++)
        [chain addObject:@[@(r->evolutions[e].to), [NSString stringWithFormat:@"at Lv %d · %@", r->evolutions[e].level, r->evolutions[e].at.real ? [hm(r->evolutions[e].at.play) stringByAppendingString:@" played"] : @"when: not kept"]]];
    NSMutableArray<NSArray *> *moves = [NSMutableArray new];
    for (int k = 0; k < 4; k++) {
        FRMove mv;
        if (r->now.moves[k] && frMoveInfo(self.rom, r->now.moves[k], &mv)) [moves addObject:@[@(mv.name), typeName(self.rom, mv.type)]];
    }
    int gyms = 0, led = 0;
    for (int i = 0; i < g->fightCount; i++) {
        if (g->fights[i].kind != FIGHT_GYM) continue;
        gyms++;
        int lead = g->fights[i].sentOut[0];
        BOOL ours = lead == species || lead == first;
        for (int e = 0; e < r->evolutionCount && e < 2; e++) ours |= lead == r->evolutions[e].to;
        led += ours;
    }
    struct { NSString *v, *k; unsigned c; } tiles[8] = {
        {number(r->battles), @"battles", TEXT}, {number(r->kos), @"knockouts", GREEN}, {number(r->fainted), @"times fainted", RED},
        {[NSString stringWithFormat:@"%d of %d", led, gyms], @"gym battles led", 0xFFD166}, {number(r->damageDealt), @"damage dealt", FLAME_TEXT},
        {number(r->damageTaken), @"damage taken", TEXT2}, {number(r->exp), @"EXP gained", CYAN},
        {number(MAX(0, r->now.level - (r->metLevel ? r->metLevel : r->now.level))), @"levels since it was met", AMBER}};
    /* both sides' heights, so they stand as tall as each other */
    CGFloat cw = 342, iw = cw - 3 - 28;
    NSFont *hf = pixel(10), *nf = pixel(20), *lvf = pixel(14), *tcf = pixel(10), *cbf = sans(12, 400), *cnf = pixel(12), *mf = pixel(10), *vf = pixel(17), *kf = sans(11, 400);
    CGFloat frontH = lineOf(hf) + 10 + lineOf(nf) + 10 + 144 + 10 + lineOf(tcf) + 6 + 10 + lineOf(hf) + 10;
    for (NSArray *c in chain) frontH += fmax(24, wrapHeight(c[1], cbf, iw - 40 - widthOf([self speciesName:[c[0] intValue]], cnf, 0) - 4)) + 6;
    frontH += -6 + 10 + lineOf(hf) + 10 + ((moves.count + 1) / 2) * (lineOf(mf) + 12 + 6) - 6;
    CGFloat tileH = 10 + lineOf(vf) + 2 + wrapHeight(@"levels since it was met", kf, (iw - 8) / 2 - 20) + 10;
    CGFloat backH = lineOf(hf) + 10 + 4 * tileH + 3 * 8 + 10 + lineOf(hf) + 10 + 120 + 10 + lineOf(kf);
    CGFloat h = 1.5 + 14 + fmax(frontH, backH) + 14 + 1.5;
    for (int side = 0; side < 2; side++) {
        CGFloat sx = x + side * (cw + 16), cx = sx + 1.5 + 14, cy = y + 1.5 + 14;
        NSRect r2 = TL(sx, y, cw, h);
        cardShadow(r2, 18);
        box(r2, CARD, 1, CARD_LINE, 1, 18);
        edge(r2, CARD_LINE, 1, 18, 1.5);
        if (side == 0) {
            text(who, hf, TEXT2, 1.5, cx, cy, 0);
            if (rank) {
                NSString *mvp = [NSString stringWithFormat:@"MVP #%d", rank];
                chip(mvp, pixel(9), 1, 0xFFD166, GOLD_BG, cx + iw - widthOf(mvp, pixel(9), 1) - 14, cy + lineOf(hf) / 2 - (lineOf(pixel(9)) + 6) / 2, 7, 3, 6);
            }
            cy += lineOf(hf) + 10;
            CGFloat w1 = textAt(name, nf, hex(TEXT, 1), 1, cx, baseOf(nf, cy), 0);
            textAt([NSString stringWithFormat:@"Lv%d", r->now.level], lvf, hex(TEXT2, 1), 0, cx + w1 + 8, baseOf(nf, cy), 0);
            cy += lineOf(nf) + 10;
            fill(TL(cx, cy, iw, 144), 0x1A1D26, 1, 12);
            drawIcon([self front:species shiny:frShiny(r->now.personality, r->now.otId) white:NO], TL(cx + iw / 2 - 64, cy + 8, 128, 128), 1);
            cy += 144 + 10;
            CGFloat chx = cx;
            for (int k = 0; k < 2; k++) {
                if (k && info.types[1] == info.types[0]) break;
                chx += chip(typeName(self.rom, info.types[k]), tcf, 0, SOFT, TRACK, chx, cy, 8, 3, 6) + 6;
            }
            cy += lineOf(tcf) + 6 + 10;
            text(@"HOW IT CAME", hf, TEXT3, 1.5, cx, cy, 0);
            cy += lineOf(hf) + 10;
            for (NSArray *c in chain) {
                NSString *who2 = [self speciesName:[c[0] intValue]];
                CGFloat ww = widthOf(who2, cnf, 0), th = wrapHeight(c[1], cbf, iw - 40 - ww - 4), rh = fmax(24, th);
                drawIcon([self icon:[c[0] intValue] shadow:NO], TL(cx, cy + rh / 2 - 16, 32, 32), 1);
                text(who2, cnf, TEXT, 0, cx + 40, cy + (rh - th) / 2 + (lineOf(cbf) - lineOf(cnf)) / 2, 0);
                wrap(c[1], cbf, TEXT2, cx + 40 + ww + 4, cy + (rh - th) / 2, iw - 40 - ww - 4, 0);
                cy += rh + 6;
            }
            cy += -6 + 10;
            text(@"MOVES NOW", hf, TEXT3, 1.5, cx, cy, 0);
            cy += lineOf(hf) + 10;
            CGFloat mw = (iw - 6) / 2;
            for (NSUInteger k = 0; k < moves.count; k++) {
                CGFloat mx = cx + k % 2 * (mw + 6), my = cy + k / 2 * (lineOf(mf) + 12 + 6);
                fill(TL(mx, my, mw, lineOf(mf) + 12), GROUND, 1, 8);
                CGFloat w2 = text(fit(moves[k][0], mf, 0.5, mw - 16), mf, TEXT, 0.5, mx + 8, my + 6, 0);
                if (w2 + 6 + widthOf(moves[k][1], mf, 0.5) <= mw - 16) text(moves[k][1], mf, TEXT3, 0.5, mx + 8 + w2 + 6, my + 6, 0); /* its type, if there's room */
            }
            continue;
        }
        text(@"THE BACK · BATTLE RECORD", hf, TEXT2, 1.5, cx, cy, 0);
        text(@"this game", kf, TEXT3, 0, cx + iw, cy + (lineOf(hf) - lineOf(kf)) / 2, 2);
        cy += lineOf(hf) + 10;
        CGFloat tw = (iw - 8) / 2;
        for (int k = 0; k < 8; k++) {
            CGFloat tx = cx + k % 2 * (tw + 8), ty = cy + k / 2 * (tileH + 8);
            fill(TL(tx, ty, tw, tileH), GROUND, 1, 10);
            text(fit(tiles[k].v, vf, 0, tw - 20), vf, tiles[k].c, 0, tx + 10, ty + 10, 0);
            wrap(tiles[k].k, kf, TEXT2, tx + 10, ty + 10 + lineOf(vf) + 2, tw - 20, 0);
        }
        cy += 4 * tileH + 3 * 8 + 10;
        text([NSString stringWithFormat:@"MVP PODIUM · RUN %02d", run + 1], hf, TEXT3, 1.5, cx, cy, 0);
        cy += lineOf(hf) + 10;
        static const int place[3] = {1, 0, 2}; /* second, first, third, left to right */
        static const CGFloat heights[3] = {84, 62, 46};
        static const unsigned colors[3] = {0xFFD166, SOFT, 0xC08A5A};
        CGFloat px = cx + iw / 2 - (3 * 84 + 16) / 2;
        for (int k = 0; k < 3; k++) {
            int p = place[k];
            CGFloat bx = px + k * (84 + 8), bh = heights[p];
            if (p >= n) continue;
            drawIcon([self icon:g->mons[order[p]].now.species shadow:NO], TL(bx + 26, cy + 120 - bh - 4 - 32, 32, 32), 1);
            fill(TL(bx, cy + 120 - bh, 84, bh), colors[p], 1, 8);
            fill(TL(bx, cy + 120 - 8, 84, 8), colors[p], 1, 0);
            text(@(p + 1).stringValue, pixel(14), GROUND, 0, bx + 42, cy + 120 - bh + 4, 1);
        }
        cy += 120 + 10;
        text(@"Ranked by knockouts, then damage dealt", kf, TEXT3, 0, cx, cy, 0);
    }
    return NSMakeSize(2 * cw + 16, h);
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
        if (getenv("FR_SNAPSHOT_STATS")) [view openStats];                            /* the stats page behind the one shown */
        if (getenv("FR_SNAPSHOT_GAME") || getenv("FR_SNAPSHOT_SORT"))                  /* ...on a game by its id (-1: all), the archive sorted */
            [view openGame:atoi(getenv("FR_SNAPSHOT_GAME") ?: "0") sort:atoi(getenv("FR_SNAPSHOT_SORT") ?: "0")];
        if (getenv("FR_SNAPSHOT_HOVER")) { /* a hover card: "species:35", or "mon:-1" (party slot 1) */
            NSArray *what = [@(getenv("FR_SNAPSHOT_HOVER")) componentsSeparatedByString:@":"];
            [view hoverOn:[what[0] isEqualToString:@"mon"] ? TIP_MON : TIP_SPECIES arg:[what.lastObject intValue]];
        }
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
        if (run >= 0) matchedLabel = until[i], matched = run, matchedAt = now;
        if (run >= 0 && !getenv("FR_SNAPSHOT_STAY")) [view openRun:run]; /* (stay: picture the page it's on, the fleet's) */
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
