#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <unistd.h>
#include <sysutil/sysutil.h>
#include <sysutil/video.h>
#include <rsx/rsx.h>
#include <io/pad.h>

#define CB_SIZE   (0x100000)
#define HOST_SIZE (32 * 1024 * 1024)

/* All drawing uses a logical 1280x720 canvas that is scaled to the real TV resolution. */
#define LW 1280
#define LH 720
#define SX(v) ((int)((long)(v) * (long)screen_width / LW))
#define SY(v) ((int)((long)(v) * (long)screen_height / LH))

#define ITEM_MAP  1
#define ITEM_LAMP 2
#define MAX_HEARTS 3

/* ------------------------------------------------------------------ */
/*                              STORY DATA                              */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *label;   /* text shown on the button                  */
    const char *msg;     /* feedback line after choosing              */
    int next;            /* next scene                                */
    int hearts;          /* hearts gained (+) or lost (-)             */
    int give;            /* item given                                */
    int need;            /* item required                             */
    int hero;            /* 0 = anyone, 1 = Ahmed must lead, 2 = Louay */
    int reset;           /* 1 = start a fresh game                    */
} Choice;

typedef struct {
    const char *text;
    int n;
    Choice ch[3];
} Scene;

enum { S_TITLE, S_ATTIC, S_WATERFALL, S_CRYSTAL, S_FORK, S_WINDY, S_GATE,
       S_TUNNEL, S_DRAGON, S_LOCK, S_WIN, S_OVER };

static const Scene SC[] = {
    /* 0 TITLE */
    { "Two best friends. One magic map.\nOne giant adventure!\nHelp Ahmed and Louay find the Lost Treasure!", 1,
      { {"Start the adventure", "Good luck, heroes!", S_ATTIC, 0, 0, 0, 0, 1} } },

    /* 1 ATTIC */
    { "Ahmed and Louay find a glowing map in the attic!\nIt shows a hidden treasure beyond Waterfall Valley.\nWhat do they do first?", 2,
      { {"Grab the map and run to Waterfall Valley!", "Map collected! Adventure time!", S_WATERFALL, 0, ITEM_MAP, 0, 0, 0},
        {"Eat snacks first", "Yummy! But the map glows brighter. Hurry!", S_ATTIC, 0, 0, 0, 0, 0} } },

    /* 2 WATERFALL */
    { "Waterfall Valley! The old bridge has 6 safe planks\nand 4 broken planks. Count the good ones!\nHow many safe planks can they step on?", 3,
      { {"4 planks",  "Crack! A broken plank! Ouch! Try again.", S_WATERFALL, -1, 0, 0, 0, 0},
        {"10 planks", "Crack! That is too many! Try again.",     S_WATERFALL, -1, 0, 0, 0, 0},
        {"6 planks",  "Correct! They cross the bridge safely!",  S_CRYSTAL,    0, 0, 0, 0, 0} } },

    /* 3 CRYSTAL PATH */
    { "Crystal Path! Louay finds 5 blue crystals.\nAhmed finds 3 more. Together they can build\na magic lamp. How many crystals in total?", 3,
      { {"7 crystals", "Not enough for the lamp. Count again!", S_CRYSTAL, -1, 0, 0, 0, 0},
        {"8 crystals", "Crystal Lamp made! It glows bright blue!", S_FORK,   0, ITEM_LAMP, 0, 0, 0},
        {"9 crystals", "Too many! Count again.",                  S_CRYSTAL, -1, 0, 0, 0, 0} } },

    /* 4 FORK */
    { "The path splits in two!\nLEFT: a windy tunnel. Louay is brave and fast.\nRIGHT: a stone gate. Ahmed loves riddles.", 2,
      { {"Go LEFT to the Windy Hall (Louay must lead)",  "Louay dashes into the wind!",    S_WINDY, 0, 0, 0, 2, 0},
        {"Go RIGHT to the Temple Gate (Ahmed must lead)", "Ahmed studies the stone gate!",  S_GATE,  0, 0, 0, 1, 0} } },

    /* 5 WINDY HALL */
    { "Windy Torch Hall! Whoosh! The wind blows out torches.\n9 torches were burning and 4 blew out.\nHow many torches are still lit?", 3,
      { {"4 torches", "Hmm, count again!",                     S_WINDY,  -1, 0, 0, 0, 0},
        {"6 torches", "Not quite! Count again!",               S_WINDY,  -1, 0, 0, 0, 0},
        {"5 torches", "Right! The hall is safe to cross!",     S_TUNNEL,  0, 0, 0, 0, 0} } },

    /* 6 TEMPLE GATE */
    { "Ancient Temple Gate! A stone tablet says:\nWhich planet is known as the Red Planet?", 3,
      { {"Earth",   "Earth is blue and green. Try again!", S_GATE,   -1, 0, 0, 0, 0},
        {"Mars",    "Correct! The gate rumbles open!",     S_TUNNEL,  0, 0, 0, 0, 0},
        {"Mercury", "Mercury is grey. Try again!",         S_GATE,   -1, 0, 0, 0, 0} } },

    /* 7 DARK TUNNEL */
    { "Both paths meet in a pitch dark tunnel.\nStrange eyes blink in the shadows...\nWhat do they do?", 3,
      { {"Light the Crystal Lamp", "The lamp glows. It was a friendly bat!", S_DRAGON, 0, 0, ITEM_LAMP, 0, 0},
        {"Walk in the dark",       "Bonk! They hit a wall. Ouch!",          S_TUNNEL, -1, 0, 0, 0, 0},
        {"Go back to the fork",    "Back to the fork in the path.",         S_FORK,   0, 0, 0, 0, 0} } },

    /* 8 DRAGON */
    { "Treasure Room! A sleepy dragon guards the chest.\nZzz... Zzz...\nHow do they get past it?", 3,
      { {"Tiptoe past it very quietly", "Shhh... The dragon keeps sleeping!",        S_LOCK,   0, 0, 0, 0, 0},
        {"Shout HELLO DRAGON!",         "Achoo! The dragon sneezed and woke up!",    S_DRAGON, -1, 0, 0, 0, 0},
        {"Ahmed sings a lullaby",       "What a sweet song. The dragon sleeps on!",  S_LOCK,   0, 0, 0, 1, 0} } },

    /* 9 MAGIC LOCK */
    { "The chest has a magic lock! Choose the largest\nnumber to open it.", 3,
      { {"21", "Click! The chest opens!",         S_WIN,  0, 0, 0, 0, 0},
        {"15", "The lock shakes. Try again!",     S_LOCK, -1, 0, 0, 0, 0},
        {"18", "The lock shakes. Try again!",     S_LOCK, -1, 0, 0, 0, 0} } },

    /* 10 WIN */
    { "VICTORY! The chest opens and gold sparkles!\nAhmed and Louay share the treasure with friends.\nBest friends always win together!", 1,
      { {"Play again", "A new adventure begins!", S_TITLE, 0, 0, 0, 0, 1} } },

    /* 11 GAME OVER */
    { "Oh no! No hearts left!\nBut real adventurers never give up.\nLet us try again!", 1,
      { {"Try again", "Back to the attic!", S_ATTIC, 0, 0, 0, 0, 1} } }
};

/* ------------------------------------------------------------------ */
/*                          GRAPHICS BASICS                            */
/* ------------------------------------------------------------------ */

static gcmContextData *context = NULL;
static void *host_addr = NULL;
static u32 *fb[2] = {NULL, NULL};
static u32 pitch = 0;
static u32 screen_width = 1280;
static u32 screen_height = 720;
static int cur = 0;
static int running = 1;
static int frame = 0;

static const u8 FONT8X8[128][8] = {
    [' '] = {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
    ['!'] = {0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x00},
    ['&'] = {0x38,0x44,0x38,0x76,0x44,0x44,0x3A,0x00},
    ['\'']= {0x18,0x18,0x10,0x00,0x00,0x00,0x00,0x00},
    ['('] = {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00},
    [')'] = {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00},
    ['+'] = {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00},
    [','] = {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30},
    ['-'] = {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00},
    ['.'] = {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00},
    ['/'] = {0x06,0x0C,0x18,0x30,0x60,0x40,0x00,0x00},
    ['0'] = {0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0x00},
    ['1'] = {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00},
    ['2'] = {0x3C,0x66,0x06,0x1C,0x30,0x60,0x7E,0x00},
    ['3'] = {0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0x00},
    ['4'] = {0x0C,0x1C,0x3C,0x6C,0x7E,0x0C,0x0C,0x00},
    ['5'] = {0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00},
    ['6'] = {0x3C,0x60,0x7C,0x66,0x66,0x66,0x3C,0x00},
    ['7'] = {0x7E,0x66,0x0C,0x18,0x18,0x18,0x18,0x00},
    ['8'] = {0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0x00},
    ['9'] = {0x3C,0x66,0x66,0x3E,0x06,0x0C,0x38,0x00},
    ['='] = {0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00},
    ['|'] = {0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00},
    ['>'] = {0x60,0x30,0x18,0x0C,0x18,0x30,0x60,0x00},
    [':'] = {0x00,0x18,0x18,0x00,0x18,0x18,0x00,0x00},
    ['?'] = {0x3C,0x66,0x06,0x1C,0x18,0x00,0x18,0x00},
    ['A'] = {0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0x00},
    ['B'] = {0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0x00},
    ['C'] = {0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00},
    ['D'] = {0x78,0x6C,0x66,0x66,0x66,0x6C,0x78,0x00},
    ['E'] = {0x7E,0x60,0x60,0x7C,0x60,0x60,0x7E,0x00},
    ['F'] = {0x7E,0x60,0x60,0x7C,0x60,0x60,0x60,0x00},
    ['G'] = {0x3C,0x66,0x60,0x6E,0x66,0x66,0x3E,0x00},
    ['H'] = {0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x00},
    ['I'] = {0x7E,0x18,0x18,0x18,0x18,0x18,0x7E,0x00},
    ['J'] = {0x1E,0x0C,0x0C,0x0C,0x6C,0x6C,0x38,0x00},
    ['K'] = {0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x00},
    ['L'] = {0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0x00},
    ['M'] = {0x63,0x77,0x7F,0x6B,0x63,0x63,0x63,0x00},
    ['N'] = {0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0x00},
    ['O'] = {0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00},
    ['P'] = {0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00},
    ['Q'] = {0x3C,0x66,0x66,0x66,0x6A,0x6C,0x36,0x00},
    ['R'] = {0x7C,0x66,0x66,0x7C,0x6C,0x66,0x66,0x00},
    ['S'] = {0x3C,0x66,0x60,0x3C,0x06,0x66,0x3C,0x00},
    ['T'] = {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00},
    ['U'] = {0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00},
    ['V'] = {0x66,0x66,0x66,0x66,0x66,0x3C,0x18,0x00},
    ['W'] = {0x63,0x63,0x63,0x6B,0x7F,0x77,0x63,0x00},
    ['X'] = {0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00},
    ['Y'] = {0x66,0x66,0x66,0x3C,0x18,0x18,0x18,0x00},
    ['Z'] = {0x7E,0x06,0x0C,0x18,0x30,0x60,0x7E,0x00},
    ['a'] = {0x00,0x00,0x3C,0x06,0x3E,0x66,0x3E,0x00},
    ['b'] = {0x60,0x60,0x7C,0x66,0x66,0x66,0x7C,0x00},
    ['c'] = {0x00,0x00,0x3C,0x66,0x60,0x66,0x3C,0x00},
    ['d'] = {0x06,0x06,0x3E,0x66,0x66,0x66,0x3E,0x00},
    ['e'] = {0x00,0x00,0x3C,0x66,0x7E,0x60,0x3C,0x00},
    ['f'] = {0x1C,0x36,0x30,0x7C,0x30,0x30,0x30,0x00},
    ['g'] = {0x00,0x00,0x3E,0x66,0x66,0x3E,0x06,0x3C},
    ['h'] = {0x60,0x60,0x7C,0x66,0x66,0x66,0x66,0x00},
    ['i'] = {0x18,0x00,0x38,0x18,0x18,0x18,0x7E,0x00},
    ['j'] = {0x0C,0x00,0x1C,0x0C,0x0C,0x0C,0x6C,0x38},
    ['k'] = {0x60,0x60,0x66,0x6C,0x78,0x6C,0x66,0x00},
    ['l'] = {0x38,0x18,0x18,0x18,0x18,0x18,0x7E,0x00},
    ['m'] = {0x00,0x00,0x76,0x7F,0x6B,0x63,0x63,0x00},
    ['n'] = {0x00,0x00,0x7C,0x66,0x66,0x66,0x66,0x00},
    ['o'] = {0x00,0x00,0x3C,0x66,0x66,0x66,0x3C,0x00},
    ['p'] = {0x00,0x00,0x7C,0x66,0x66,0x7C,0x60,0x60},
    ['q'] = {0x00,0x00,0x3E,0x66,0x66,0x3E,0x06,0x06},
    ['r'] = {0x00,0x00,0x76,0x66,0x60,0x60,0x60,0x00},
    ['s'] = {0x00,0x00,0x3E,0x60,0x3C,0x06,0x7C,0x00},
    ['t'] = {0x30,0x30,0x7C,0x30,0x30,0x36,0x1C,0x00},
    ['u'] = {0x00,0x00,0x66,0x66,0x66,0x66,0x3E,0x00},
    ['v'] = {0x00,0x00,0x66,0x66,0x66,0x3C,0x18,0x00},
    ['w'] = {0x00,0x00,0x63,0x63,0x6B,0x7F,0x36,0x00},
    ['x'] = {0x00,0x00,0x66,0x3C,0x18,0x3C,0x66,0x00},
    ['y'] = {0x00,0x00,0x66,0x66,0x66,0x3E,0x06,0x3C},
    ['z'] = {0x00,0x00,0x7E,0x0C,0x18,0x30,0x7E,0x00}
};



static void draw_rect(u32 *buf, int x, int y, int w, int h, u32 argb) {
    int x0 = SX(x), x1 = SX(x + w), y0 = SY(y), y1 = SY(y + h);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)screen_width) x1 = (int)screen_width;
    if (y1 > (int)screen_height) y1 = (int)screen_height;
    for (int py = y0; py < y1; py++) {
        u32 *row = buf + py * (pitch / 4);
        for (int px = x0; px < x1; px++) row[px] = argb;
    }
}

static void draw_disc(u32 *buf, int cx, int cy, int r, u32 argb) {
    for (int dy = -r; dy <= r; dy++) {
        int hw = 0;
        while ((hw + 1) * (hw + 1) + dy * dy <= r * r) hw++;
        draw_rect(buf, cx - hw, cy + dy, 2 * hw + 1, 1, argb);
    }
}

static void draw_diamond(u32 *buf, int cx, int cy, int r, u32 argb) {
    for (int dy = -r; dy <= r; dy++) {
        int hw = r - (dy < 0 ? -dy : dy);
        draw_rect(buf, cx - hw, cy + dy, 2 * hw + 1, 1, argb);
    }
}

static void draw_char(u32 *buf, int x, int y, char ch, int scale, u32 argb) {
    unsigned char uc = (unsigned char)ch;
    if (uc >= 128) uc = '?';
    const u8 *glyph = FONT8X8[uc];
    for (int row = 0; row < 8; row++) {
        u8 bits = glyph[row];
        int col = 0;
        while (col < 8) {
            if (bits & (0x80 >> col)) {
                int start = col;
                while (col < 8 && (bits & (0x80 >> col))) col++;
                draw_rect(buf, x + start * scale, y + row * scale, (col - start) * scale, scale, argb);
            } else {
                col++;
            }
        }
    }
}

static void draw_text_n(u32 *buf, int x, int y, const char *str, int scale, u32 argb, int maxn) {
    int cx = x, cy = y;
    for (int i = 0; str[i] != '\0' && i < maxn; i++) {
        if (str[i] == '\n') { cx = x; cy += 8 * scale + 6; continue; }
        draw_char(buf, cx, cy, str[i], scale, argb);
        cx += 8 * scale + scale;
    }
}

static void draw_text(u32 *buf, int x, int y, const char *str, int scale, u32 argb) {
    draw_text_n(buf, x, y, str, scale, argb, 100000);
}

static void draw_heart(u32 *buf, int x, int y, int s, u32 argb) {
    static const u8 H[6] = {0x36, 0x7F, 0x7F, 0x3E, 0x1C, 0x08};
    for (int r = 0; r < 6; r++)
        for (int c = 0; c < 7; c++)
            if (H[r] & (0x40 >> c)) draw_rect(buf, x + c * s, y + r * s, s, s, argb);
}

/* ------------------------------------------------------------------ */
/*                         CHARACTERS & SCENES                         */
/* ------------------------------------------------------------------ */

static void draw_hero(u32 *buf, int x, int y, u32 shirt, u32 hair, int step) {
    u32 skin = 0xFFF5C99B, pants = 0xFF1E3A8A, dark = 0xFF111827;
    int lift = (step % 2) ? 4 : 0;
    draw_rect(buf, x + 4,  y,      32, 10, hair);
    draw_rect(buf, x + 6,  y + 8,  28, 24, skin);
    draw_rect(buf, x + 12, y + 16, 5,  6,  dark);
    draw_rect(buf, x + 24, y + 16, 5,  6,  dark);
    draw_rect(buf, x + 15, y + 26, 10, 3,  0xFF9B2C2C);
    draw_rect(buf, x + 2,  y + 32, 36, 26, shirt);
    draw_rect(buf, x - 6,  y + 34, 8,  20, skin);
    draw_rect(buf, x + 38, y + 34, 8,  20, skin);
    draw_rect(buf, x + 6,  y + 58, 12, 18 - lift, pants);
    draw_rect(buf, x + 22, y + 58, 12, 14 + lift, pants);
}

static void draw_chest(u32 *buf, int x, int y, int open) {
    draw_rect(buf, x, y + 24, 80, 46, 0xFFB45309);
    draw_rect(buf, x, y + 24, 80, 6,  0xFF78350F);
    if (open) {
        draw_rect(buf, x, y - 16, 80, 14, 0xFF92400E);
        draw_rect(buf, x + 6, y + 6, 68, 18, 0xFFFACC15);
    } else {
        draw_rect(buf, x, y, 80, 26, 0xFF92400E);
    }
    draw_rect(buf, x + 34, y + 26, 12, 14, 0xFFFACC15);
}

static void draw_background(u32 *buf, int id, int has_lamp) {
    int f = frame;
    /* default illustration frame */
    u32 sky = 0xFF16203A, ground = 0xFF2E3B55;
    switch (id) {
        case S_ATTIC:     sky = 0xFF5B3A29; ground = 0xFF3B2416; break;
        case S_WATERFALL: sky = 0xFF6EC1F0; ground = 0xFF2B6CB0; break;
        case S_CRYSTAL:   sky = 0xFF1B1030; ground = 0xFF2A1A4A; break;
        case S_FORK:      sky = 0xFF3F4A57; ground = 0xFF55606B; break;
        case S_WINDY:     sky = 0xFF2B1B14; ground = 0xFF4A3426; break;
        case S_GATE:      sky = 0xFF3A3A46; ground = 0xFF52525E; break;
        case S_TUNNEL:    sky = 0xFF05060A; ground = 0xFF10121A; break;
        case S_DRAGON:    sky = 0xFF2B0F0F; ground = 0xFF4A2A1A; break;
        case S_LOCK:      sky = 0xFF1F1A10; ground = 0xFF3A2E14; break;
        case S_WIN:       sky = 0xFF0F3D2E; ground = 0xFF14532D; break;
        case S_OVER:      sky = 0xFF2A0A0A; ground = 0xFF3B1212; break;
        default: break;
    }
    draw_rect(buf, 30, 80, 1220, 220, sky);
    draw_rect(buf, 30, 268, 1220, 32, ground);

    switch (id) {
    case S_TITLE:
        for (int i = 0; i < 30; i++) {
            int x = 40 + (i * 397) % 1200, y = 90 + (i * 131) % 160;
            if (((f / 15) + i) % 3 != 0) draw_rect(buf, x, y, 4, 4, 0xFFFDE047);
        }
        draw_chest(buf, 930, 200, 0);
        break;
    case S_ATTIC: {
        draw_rect(buf, 1000, 110, 120, 100, 0xFF9CC9F0);
        draw_rect(buf, 1056, 110, 6, 100, 0xFF5B3A29);
        draw_rect(buf, 1000, 158, 120, 6, 0xFF5B3A29);
        int pulse = (f / 10) % 2;
        draw_rect(buf, 596 - pulse * 3, 166 - pulse * 3, 128 + pulse * 6, 88 + pulse * 6, 0xFFFDE047);
        draw_rect(buf, 600, 170, 120, 80, 0xFFF5E6B0);
        draw_text(buf, 646, 192, "X", 4, 0xFFDC2626);
        break; }
    case S_WATERFALL:
        draw_rect(buf, 700, 80, 220, 120, 0xFF6B7280);
        draw_rect(buf, 750, 80, 120, 188, 0xFF3A8FD6);
        for (int i = 0; i < 8; i++) {
            int off = (f * 4 + i * 37) % 160;
            draw_rect(buf, 756 + i * 14, 80 + off, 8, 30, 0xFFFFFFFF);
        }
        for (int i = 0; i < 10; i++) {
            int broken = (i == 1 || i == 4 || i == 6 || i == 8);
            if (!broken) draw_rect(buf, 400 + i * 54, 244, 50, 12, 0xFF8B5A2B);
        }
        break;
    case S_CRYSTAL:
        for (int i = 0; i < 8; i++) {
            int cx = 520 + i * 80, cy = 220 - (i % 3) * 18;
            u32 col = (i < 5) ? 0xFF38BDF8 : 0xFF86EFAC;
            if (((f / 12) + i) % 4 == 0) col = 0xFFFFFFFF;
            draw_diamond(buf, cx, cy, 22, col);
        }
        break;
    case S_FORK:
        draw_rect(buf, 330, 150, 170, 120, 0xFF0B0F14);
        draw_disc(buf, 415, 150, 85, 0xFF0B0F14);
        draw_rect(buf, 800, 150, 170, 120, 0xFF0B0F14);
        draw_disc(buf, 885, 150, 85, 0xFF0B0F14);
        draw_text(buf, 360, 92, "LEFT", 3, 0xFFFDE047);
        draw_text(buf, 810, 92, "RIGHT", 3, 0xFFFDE047);
        for (int i = 0; i < 5; i++) {
            int x = 560 - ((f * 5 + i * 60) % 240);
            draw_rect(buf, x, 140 + i * 22, 40, 4, 0xFFE5E7EB);
        }
        break;
    case S_WINDY:
        for (int i = 0; i < 9; i++) {
            int x = 330 + i * 95;
            int out = (i == 1 || i == 3 || i == 5 || i == 8);
            draw_rect(buf, x, 200, 10, 68, 0xFF7C4A21);
            if (out) {
                draw_rect(buf, x + 2, 186 - (f / 4 + i * 3) % 18, 6, 6, 0xFF6B7280);
            } else {
                int h = 18 + ((f / 3 + i * 5) % 3) * 4;
                draw_rect(buf, x - 4, 200 - h, 18, h, 0xFFF97316);
                draw_rect(buf, x, 200 - h / 2, 10, h / 2, 0xFFFDE047);
            }
        }
        for (int i = 0; i < 4; i++) {
            int x = 1180 - ((f * 9 + i * 170) % 1100);
            draw_rect(buf, x, 120 + i * 24, 60, 3, 0xFFE5E7EB);
        }
        break;
    case S_GATE:
        draw_rect(buf, 520, 100, 240, 170, 0xFF6B7280);
        draw_rect(buf, 570, 150, 140, 120, 0xFF111827);
        draw_disc(buf, 560, 125, 12, 0xFF3B82F6);
        draw_disc(buf, 640, 125, 18, 0xFFDC2626);
        draw_disc(buf, 720, 125, 8, 0xFF9CA3AF);
        break;
    case S_TUNNEL:
        if (has_lamp) {
            draw_disc(buf, 230, 230, 120, 0xFF10202C);
            draw_disc(buf, 230, 230, 80,  0xFF1B3A4F);
        }
        for (int i = 0; i < 3; i++) {
            if (((f / 25) + i) % 4 != 0) {
                int x = 640 + i * 190, y = 150 + (i % 2) * 40;
                draw_rect(buf, x, y, 10, 10, 0xFFFDE047);
                draw_rect(buf, x + 30, y, 10, 10, 0xFFFDE047);
            }
        }
        break;
    case S_DRAGON: {
        int br = (f / 20) % 2;
        draw_rect(buf, 640, 200 - br * 3, 230, 70 + br * 3, 0xFF16A34A);
        draw_rect(buf, 600, 215, 60, 55, 0xFF15803D);
        draw_rect(buf, 610, 232, 18, 4, 0xFF111827);
        draw_rect(buf, 700, 170 - br * 3, 80, 34, 0xFF166534);
        draw_rect(buf, 870, 240, 60, 20, 0xFF16A34A);
        draw_text(buf, 590, 190 - (f / 4) % 60, "Z", 3, 0xFFE5E7EB);
        draw_text(buf, 625, 170 - (f / 5) % 50, "z", 3, 0xFFE5E7EB);
        draw_chest(buf, 1040, 200, 0);
        break; }
    case S_LOCK:
        draw_rect(buf, 520, 140, 240, 40, 0xFFA16207);
        draw_rect(buf, 520, 170, 240, 98, 0xFFCA8A04);
        draw_rect(buf, 620, 190, 40, 46, 0xFFD1D5DB);
        draw_rect(buf, 636, 204, 8, 18, 0xFF111827);
        draw_text(buf, 440 + ((f / 10) % 2) * 4, 100, "21", 3, 0xFFFDE047);
        draw_text(buf, 640, 96 + ((f / 10) % 2) * 4, "15", 3, 0xFFFDE047);
        draw_text(buf, 840, 100 + ((f / 12) % 2) * 4, "18", 3, 0xFFFDE047);
        break;
    case S_WIN: {
        static const u32 pal[5] = {0xFFEF4444, 0xFFFACC15, 0xFF38BDF8, 0xFF4ADE80, 0xFFF472B6};
        draw_chest(buf, 600, 190, 1);
        for (int i = 0; i < 40; i++) {
            int x = 40 + (i * 271 + f * (1 + i % 3)) % 1200;
            int y = 85 + (i * 97 + f * (2 + i % 4)) % 180;
            draw_rect(buf, x, y, 8, 8, pal[i % 5]);
        }
        break; }
    case S_OVER:
        draw_heart(buf, 560, 120, 20, 0xFF6B7280);
        draw_rect(buf, 622, 120, 6, 130, 0xFF2A0A0A);
        break;
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/*                              VIDEO                                  */
/* ------------------------------------------------------------------ */

static void sysutil_cb(u64 status, u64 param, void *usrdata) {
    (void)param; (void)usrdata;
    if (status == SYSUTIL_EXIT_GAME) running = 0;
}

static void wait_flip(void) {
    while (gcmGetFlipStatus() != 0) usleep(200);
    gcmResetFlipStatus();
}

static void flip_frame(int id) {
    static int first = 1;
    if (first) gcmResetFlipStatus(); else wait_flip();
    first = 0;
    if (gcmSetFlip(context, id) == 0) {
        rsxFlushBuffer(context);
        gcmSetWaitFlip(context);
    }
}

static int init_video(void) {
    host_addr = memalign(1024 * 1024, HOST_SIZE);
    if (!host_addr) return -1;
    rsxInit(&context, CB_SIZE, HOST_SIZE, host_addr);
    if (!context) return -1;

    videoState state;
    if (videoGetState(0, 0, &state) != 0) return -1;
    videoResolution res;
    if (videoGetResolution(state.displayMode.resolution, &res) != 0) return -1;

    videoConfiguration vcfg;
    memset(&vcfg, 0, sizeof(vcfg));
    vcfg.resolution = state.displayMode.resolution;
    vcfg.format = VIDEO_BUFFER_FORMAT_XRGB;
    vcfg.pitch = res.width * sizeof(u32);
    vcfg.aspect = state.displayMode.aspect;
    if (videoConfigure(0, &vcfg, NULL, 0) != 0) return -1;
    if (videoGetState(0, 0, &state) != 0) return -1;

    screen_width = res.width;
    screen_height = res.height;
    pitch = vcfg.pitch;

    gcmSetFlipMode(GCM_FLIP_VSYNC);
    for (int i = 0; i < 2; i++) {
        fb[i] = (u32 *)rsxMemalign(64, pitch * screen_height);
        if (!fb[i]) return -1;
        u32 offset = 0;
        if (rsxAddressToOffset(fb[i], &offset) != 0) return -1;
        if (gcmSetDisplayBuffer(i, offset, pitch, screen_width, screen_height) != 0) return -1;
    }
    gcmResetFlipStatus();
    return 0;
}

/* ------------------------------------------------------------------ */
/*                           GAME STATE                                */
/* ------------------------------------------------------------------ */

typedef struct {
    int scene;
    int sel;
    int hearts;
    int items;
    int lead;          /* 1 = Ahmed, 2 = Louay */
    int chars;         /* typewriter progress  */
    int msg_good;
    char msg[160];
} Game;

static void game_reset(Game *g) {
    g->hearts = MAX_HEARTS;
    g->items = 0;
    g->lead = 1;
}

static int text_len(const Game *g) { return (int)strlen(SC[g->scene].text); }

static void do_choice(Game *g) {
    const Scene *sc = &SC[g->scene];
    const Choice *c = &sc->ch[g->sel];

    if (c->hero && c->hero != g->lead) {
        snprintf(g->msg, sizeof(g->msg), "This needs %s to lead! Press Square to swap.",
                 c->hero == 1 ? "AHMED" : "LOUAY");
        g->msg_good = 0;
        return;
    }
    if (c->need && !(g->items & c->need)) {
        snprintf(g->msg, sizeof(g->msg), "You are missing an item for that!");
        g->msg_good = 0;
        return;
    }
    if (c->reset) game_reset(g);
    g->hearts += c->hearts;
    if (g->hearts > MAX_HEARTS) g->hearts = MAX_HEARTS;
    g->items |= c->give;
    snprintf(g->msg, sizeof(g->msg), "%s", c->msg);
    g->msg_good = (c->hearts >= 0);

    int next = c->next;
    if (g->hearts <= 0) {
        next = S_OVER;
        snprintf(g->msg, sizeof(g->msg), "The last heart is gone!");
        g->msg_good = 0;
    }
    g->scene = next;
    g->sel = 0;
    g->chars = 0;
}

static void render(const Game *g) {
    u32 *buf = fb[cur];
    const Scene *sc = &SC[g->scene];

    draw_rect(buf, 0, 0, LW, LH, 0xFF0A1D2B);

    /* header */
    draw_rect(buf, 30, 16, 1220, 56, 0xFF133348);
    draw_rect(buf, 30, 70, 1220, 4, 0xFFEAB308);
    draw_text(buf, 50, 32, "AHMED & LOUAY: THE LOST TREASURE", 3, 0xFFFACC15);
    for (int i = 0; i < MAX_HEARTS; i++)
        draw_heart(buf, 1090 + i * 50, 28, 4, i < g->hearts ? 0xFFEF4444 : 0xFF374151);

    /* illustration */
    draw_background(buf, g->scene, (g->items & ITEM_LAMP) != 0);
    int win = (g->scene == S_WIN);
    int hop = win ? (((frame / 6) % 2) ? -18 : 0) : 0;
    int a_bob = ((frame / 14) % 2) * 3;
    int l_bob = (((frame / 14) + 1) % 2) * 3;
    int ay = 192 - a_bob + (win ? hop : 0);
    int ly = 192 - l_bob + (win ? hop : 0);
    draw_hero(buf, 140, ay, 0xFF2563EB, 0xFF3B2A1A, frame / 10);
    draw_hero(buf, 240, ly, 0xFFDC2626, 0xFF111827, frame / 10 + 1);
    draw_text(buf, 128, 276, "AHMED", 2, 0xFFFFFFFF);
    draw_text(buf, 230, 276, "LOUAY", 2, 0xFFFFFFFF);
    {   /* bouncing arrow over the leader */
        int lx = (g->lead == 1) ? 160 : 260;
        int ty = ((g->lead == 1) ? ay : ly) - 26 + ((frame / 8) % 2) * 4;
        for (int r = 0; r < 6; r++) draw_rect(buf, lx + r * 2, ty + r * 2, 20 - r * 4, 2, 0xFFFDE047);
    }
    if (win) {
        char sc_txt[64];
        snprintf(sc_txt, sizeof(sc_txt), "SCORE: %d", g->hearts * 100);
        draw_text(buf, 470, 110, "YOU WIN!", 5, (frame / 6) % 2 ? 0xFFFACC15 : 0xFFFFFFFF);
        draw_text(buf, 520, 240, sc_txt, 3, 0xFFFFFFFF);
    }
    if (g->scene == S_TITLE) {
        draw_text(buf, 330, 110, "THE LOST TREASURE", 4, 0xFFFACC15);
    }
    if (g->scene == S_OVER) {
        draw_text(buf, 470, 90, "GAME OVER", 4, 0xFFFFFFFF);
    }

    /* story text (typewriter) */
    draw_rect(buf, 30, 308, 1220, 112, 0xFF0F2737);
    draw_text_n(buf, 50, 320, sc->text, 2, 0xFFFFFFFF, g->chars);

    /* choices */
    int done = (g->chars >= text_len(g));
    if (done) {
        for (int i = 0; i < sc->n; i++) {
            int y = 428 + i * 48;
            int on = (i == g->sel);
            draw_rect(buf, 30, y, 1220, 42, on ? 0xFFEAB308 : 0xFF1E293B);
            if (on && ((frame / 15) % 2 == 0)) draw_text(buf, 44, y + 13, ">", 2, 0xFF0F172A);
            draw_text(buf, 80, y + 13, sc->ch[i].label, 2, on ? 0xFF0F172A : 0xFFFFFFFF);
        }
    } else {
        draw_text(buf, 50, 440, "Press X to skip the text...", 2, 0xFF94A3B8);
    }

    /* feedback + status */
    draw_rect(buf, 30, 578, 1220, 36, 0xFF081620);
    draw_text(buf, 50, 588, g->msg, 2, g->msg_good ? 0xFF4ADE80 : 0xFFF87171);

    char inv[96];
    snprintf(inv, sizeof(inv), "Items: %s%s%s",
             (g->items & ITEM_MAP) ? "Map  " : "",
             (g->items & ITEM_LAMP) ? "Crystal Lamp" : "",
             g->items ? "" : "none");
    draw_text(buf, 50, 626, inv, 2, 0xFFFDE047);
    draw_text(buf, 760, 626, g->lead == 1 ? "Leader: AHMED" : "Leader: LOUAY", 2, 0xFF38BDF8);
    draw_text(buf, 50, 664, "Up/Down Choose   X Select   Square Swap leader   Start Exit", 2, 0xFFCBD5E1);

    flip_frame(cur);
    cur ^= 1;
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;

    sysUtilRegisterCallback(0, sysutil_cb, NULL);
    if (init_video() != 0) return -1;

    padInfo padinfo;
    padData paddata;
    ioPadInit(7);

    Game g;
    memset(&g, 0, sizeof(g));
    game_reset(&g);
    g.scene = S_TITLE;
    snprintf(g.msg, sizeof(g.msg), "Welcome, brave explorers!");
    g.msg_good = 1;

    int p_up = 0, p_down = 0, p_left = 0, p_right = 0, p_cross = 0, p_square = 0;

    while (running) {
        sysUtilCheckCallback();
        frame++;
        if (g.chars < text_len(&g)) g.chars += 2;

        ioPadGetInfo(&padinfo);
        for (int i = 0; i < MAX_PADS; i++) {
            if (!padinfo.status[i]) continue;
            ioPadGetData(i, &paddata);

            int up = paddata.BTN_UP, down = paddata.BTN_DOWN;
            int left = paddata.BTN_LEFT, right = paddata.BTN_RIGHT;
            int cross = paddata.BTN_CROSS, square = paddata.BTN_SQUARE;
            int n = SC[g.scene].n;
            int done = (g.chars >= text_len(&g));

            if ((up && !p_up) || (left && !p_left))        g.sel = (g.sel + n - 1) % n;
            if ((down && !p_down) || (right && !p_right))  g.sel = (g.sel + 1) % n;
            if (square && !p_square) {
                g.lead = (g.lead == 1) ? 2 : 1;
                snprintf(g.msg, sizeof(g.msg), "%s is now leading the way!", g.lead == 1 ? "Ahmed" : "Louay");
                g.msg_good = 1;
            }
            if (cross && !p_cross) {
                if (!done) g.chars = text_len(&g);
                else do_choice(&g);
            }
            p_up = up; p_down = down; p_left = left; p_right = right;
            p_cross = cross; p_square = square;
            if (paddata.BTN_START) running = 0;
            break; /* first connected pad only */
        }
        render(&g);
    }

    ioPadEnd();
    sysUtilUnregisterCallback(0);
    return 0;
}
