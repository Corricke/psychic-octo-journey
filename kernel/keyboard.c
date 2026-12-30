#include <stdint.h>
#include "keyboard.h"
#include "console.h"
#include "screen.h"
#include "string.h"
#include "utf8.h"

/* PS/2 keyboard, scancode set 1. Translated characters are pushed into
 * the console input buffer, in UTF-8; special keys become escape
 * sequences. While a program has the screen as a picture, it gets them
 * instead. */

/* ---- layouts ------------------------------------------------------------- */

/*
 * A dead key does nothing until the next one: ´ and then e make é, and
 * with the space bar it is ´ itself. In the layouts, these stand for them.
 */
#define ACUTE      "\1"
#define GRAVE      "\2"
#define CIRCUMFLEX "\3"
#define TILDE      "\4"
#define DIAERESIS  "\5"
#define QUOTE      "\6"         /* ' as an acute and " as a diaeresis: */
#define QUOTES     "\7"         /* the American international layout */

static const struct accent {
    const char *alone;
    const char *with;           /* small letters, before and after */
} accents[] = {
    { 0, 0 },
    { "´", "aáeéiíoóuúyýcćlĺnńrŕsśzź" },
    { "`", "aàeèiìoòuùnǹ" },
    { "^", "aâeêiîoôuûcĉgĝhĥjĵsŝwŵyŷ" },
    { "~", "aãnñoõiĩuũ" },
    { "¨", "aäeëiïoöuüyÿ" },
    { "'", "aáeéiíoóuúyýcç" },
    { "\"", "aäeëiïoöuüyÿ" },
};

/*
 * What is on the keys, row by row: the one with the digits, from the key
 * left of the 1 on, and the three below it. The third ends with the key
 * next to Enter (which on American keyboards is above it), and the fourth
 * begins with the one between Shift and Z that these don't have. AltGr has
 * pairs: the key without Shift, and what AltGr makes of it. Windows has a
 * few more dead keys there, but at a prompt ~ and ` are needed as they are.
 */
struct layout {
    const char *name, *country;
    const char *normal, *shift, *altgr, *altgr_shift;
};

static const struct layout layouts[] = {
    { "us", "USA",
      "`1234567890-="           "qwertyuiop[]"
      "asdfghjkl;'\\"           "\\zxcvbnm,./",
      "~!@#$%^&*()_+"           "QWERTYUIOP{}"
      "ASDFGHJKL:\"|"           "|ZXCVBNM<>?",
      "", "" },
    { "us-intl", "USA, international",
      GRAVE "1234567890-="      "qwertyuiop[]"
      "asdfghjkl;" QUOTE "\\"   "\\zxcvbnm,./",
      TILDE "!@#$%" CIRCUMFLEX "&*()_+"         "QWERTYUIOP{}"
      "ASDFGHJKL:" QUOTES "|"   "|ZXCVBNM<>?",
      "1¡2²3³4¤5€6¼7½8¾9‘0’-¥=×qäwåeér®tþyüuúiíoópö[«]»"
      "aásßdðlø;¶" QUOTE "´\\¬zæc©nñmµ,ç/¿",
      "1¹4£=÷s§;°" QUOTE "¨\\¦c¢" },
    { "uk", "United Kingdom",
      "`1234567890-="           "qwertyuiop[]"
      "asdfghjkl;'#"            "\\zxcvbnm,./",
      "¬!\"£$%^&*()_+"          "QWERTYUIOP{}"
      "ASDFGHJKL:@~"            "|ZXCVBNM<>?",
      "`¦4€aáeéiíoóuú", "" },
    { "de", "Germany, Austria",
      CIRCUMFLEX "1234567890ß" ACUTE            "qwertzuiopü+"
      "asdfghjklöä#"            "<yxcvbnm,.-",
      "°!\"§$%&/()=?" GRAVE     "QWERTZUIOPÜ*"
      "ASDFGHJKLÖÄ'"            ">YXCVBNM;:_",
      "2²3³7{8[9]0}ß\\q@e€+~<|mµ", "" },
    { "ch", "Switzerland (German)",
      "§1234567890'" CIRCUMFLEX "qwertzuiopü" DIAERESIS
      "asdfghjklöä$"            "<yxcvbnm,.-",
      "°+\"*ç%&/()=?" GRAVE     "QWERTZUIOPè!"
      "ASDFGHJKLéà£"            ">YXCVBNM;:_",
      "1¦2@3#6¬7|8¢'" ACUTE CIRCUMFLEX TILDE "e€ü[" DIAERESIS "]ä{$}<\\",
      "" },
    { "fr", "France",
      "²&é\"'(-è_çà)="          "azertyuiop" CIRCUMFLEX "$"
      "qsdfghjklmù*"            "<wxcvbn,;:!",
      " 1234567890°+"           "AZERTYUIOP" DIAERESIS "£"
      "QSDFGHJKLM%µ"            ">WXCVBN?./§",
      "é~\"#'{([-|è`_\\ç^à@)]=}e€$¤", "" },
    { "es", "Spain",
      "º1234567890'¡"           "qwertyuiop" GRAVE "+"
      "asdfghjklñ" ACUTE "ç"    "<zxcvbnm,.-",
      "ª!\"·$%&/()=?¿"          "QWERTYUIOP" CIRCUMFLEX "*"
      "ASDFGHJKLÑ" DIAERESIS "Ç"                ">ZXCVBNM;:_",
      "º\\1|2@3#4~6¬e€" GRAVE "[+]" ACUTE "{ç}", "" },
    { "it", "Italy",
      "\\1234567890'ì"          "qwertyuiopè+"
      "asdfghjklòàù"            "<zxcvbnm,.-",
      "|!\"£$%&/()=?^"          "QWERTYUIOPé*"
      "ASDFGHJKLç°§"            ">ZXCVBNM;:_",
      "'`ì~e€è[+]ò@à#", "è{+}" },
};

#define NLAYOUTS (int)(sizeof(layouts) / sizeof(layouts[0]))

static const struct layout *volatile layout = layouts;

int keyboard_set(const char *name)
{
    for (int i = 0; i < NLAYOUTS; i++)
        if (strcmp(layouts[i].name, name) == 0) {
            layout = &layouts[i];
            return 0;
        }
    return -1;
}

int keyboard_use(int i)
{
    if (i >= NLAYOUTS)
        return -1;
    if (i >= 0)
        layout = &layouts[i];
    return (int)(layout - layouts);
}

const char *keyboard_layout(int i, const char **country, int *used)
{
    if (i < 0 || i >= NLAYOUTS)
        return 0;
    *country = layouts[i].country;
    *used = layout == &layouts[i];
    return layouts[i].name;
}

/* Which key of a layout is this, counted from 0? -1 if it isn't there. */
static int place(uint8_t sc)
{
    return sc == 0x29 ? 0 :
           sc >= 0x02 && sc <= 0x0D ? sc - 0x02 + 1 :
           sc >= 0x10 && sc <= 0x1B ? sc - 0x10 + 13 :
           sc >= 0x1E && sc <= 0x28 ? sc - 0x1E + 25 :
           sc == 0x2B ? 36 : sc == 0x56 ? 37 :
           sc >= 0x2C && sc <= 0x35 ? sc - 0x2C + 38 : -1;
}

/* The next character in a string, 0 at its end. */
static uint32_t take(const char **s)
{
    uint32_t c;
    int n = utf8_get(*s, 4, &c);
    if (!n || !c)
        return 0;
    *s += n;
    return c;
}

static uint32_t nth(const char *s, int n)
{
    while (n-- > 0)
        take(&s);
    return take(&s);
}

/* In a string of pairs: what comes after c, or 0. */
static uint32_t partner(const char *s, uint32_t c)
{
    uint32_t first;
    while ((first = take(&s)) != 0) {
        uint32_t second = take(&s);
        if (first == c)
            return second;
    }
    return 0;
}

/* ---- keys ---------------------------------------------------------------- */

static int shift, ctrl, alt;    /* a bit for each of the two keys */
static int caps, ext;
static const struct accent *dead;       /* the dead key before this one, or 0 */
static int repeats;             /* how often an arrow has moved the pointer */

int keyboard_mods(void)
{
    return (shift ? MOD_SHIFT : 0) | (ctrl ? MOD_CTRL : 0) |
           (alt & 1 ? MOD_ALT : 0);     /* the right one is AltGr */
}

static void send(const char *s)
{
    if (dead) {                 /* it didn't get a letter */
        const char *accent = dead->alone;
        dead = 0;
        send(accent);
    }
    if (*s && !screen_key(s))
        while (*s)
            console_input(*s++);
}

/* A character of the layout, with the accent that waits for it. */
static void send_char(uint32_t c)
{
    char text[5];
    if (c < sizeof(accents) / sizeof(accents[0])) {
        send("");
        dead = &accents[c];
        return;
    }
    if (dead) {
        uint32_t small = utf8_small(c);
        uint32_t both = c == ' ' ? (uint32_t)' ' : partner(dead->with, small);
        if (both == ' ') {
            send("");
            return;
        }
        if (both) {
            dead = 0;
            c = c == small ? both : utf8_capital(both);
        }
    }
    text[utf8_put(c, text)] = '\0';
    send(text);
}

/* An arrow. For those without a mouse it moves the pointer if Ctrl is held:
 * the longer, the faster, or with Shift dot by dot. */
static void arrow(const char *keys, int dx, int dy)
{
    int step = shift ? 1 : 8 + 4 * repeats;
    if (!ctrl || !screen_push(dx * step, dy * step))
        send(keys);
    else if (repeats < 6)
        repeats++;
}

/* Scancodes after an E0 prefix: right Ctrl and Alt, and the grey keys. */
static void extended(uint8_t sc)
{
    switch (sc) {
    case 0x1D: ctrl |= 2; break;
    case 0x9D: ctrl &= ~2; break;
    case 0x38: alt |= 2; break;
    case 0xB8: alt &= ~2; break;
    case 0x1C: send("\n"); break;       /* keypad Enter */
    case 0x35: send("/"); break;        /* keypad / */
    case 0x48: arrow("\x1b[A", 0, -1); break;
    case 0x50: arrow("\x1b[B", 0, 1); break;
    case 0x4D: arrow("\x1b[C", 1, 0); break;
    case 0x4B: arrow("\x1b[D", -1, 0); break;
    case 0xC8: case 0xD0: case 0xCD: case 0xCB: repeats = 0; break;
    case 0x47: send("\x1b[H"); break;
    case 0x4F: send("\x1b[F"); break;
    case 0x53: send("\x1b[3~"); break;
    case 0x49: send("\x1b[5~"); break;
    case 0x51: send("\x1b[6~"); break;
    }
}

/* The keys that are the same everywhere. The numeric keypad always types
 * digits; Num Lock is ignored. */
static char common(uint8_t sc)
{
    if (sc >= 0x47 && sc <= 0x53)
        return "789-456+1230."[sc - 0x47];
    return sc == 0x01 ? 27 : sc == 0x0E ? '\b' : sc == 0x0F ? '\t' :
           sc == 0x1C ? '\n' : sc == 0x37 ? '*' : sc == 0x39 ? ' ' : 0;
}

/* A key of the layout. */
static void layout_key(uint8_t sc)
{
    const struct layout *l = layout;
    int n = place(sc);
    if (n < 0)
        return;
    uint32_t c = nth(l->normal, n);

    /* Ctrl and Alt together are AltGr, too: some computers that pass their
     * keys on to a virtual machine send them for it. */
    if (alt) {
        if (!(alt & 2) && !ctrl)
            return;
        uint32_t big = shift ? partner(l->altgr_shift, c) : 0;
        c = partner(l->altgr, c);
        if (big || !c)
            c = big;
        else if (shift)
            c = utf8_capital(c);
    } else if (ctrl) {
        /* Ctrl-4 is Ctrl-\ in terminals as well. Many layouts have no key
         * for that. */
        if (sc == 0x05)
            c = '\\';
        if ((c >= 'a' && c <= 'z') || c == '\\')
            send((const char[]){ (char)CTRL(c), 0 });
        return;
    } else if (shift) {
        c = nth(l->shift, n);
        if (c == ' ')           /* nothing there */
            return;
    }
    if (!c)
        return;
    if (caps)                   /* a small letter, or for Shift a capital */
        c = utf8_small(c) != c ? utf8_small(c) : utf8_capital(c);
    send_char(c);
}

void keyboard_byte(uint8_t sc)
{
    if (sc == 0xE0) {           /* extended prefix */
        ext = 1;
        return;
    }
    if (ext) {
        ext = 0;
        extended(sc);
        return;
    }

    switch (sc) {
    case 0x2A: shift |= 1; return;
    case 0xAA: shift &= ~1; return;
    case 0x36: shift |= 2; return;
    case 0xB6: shift &= ~2; return;
    case 0x1D: ctrl |= 1; return;
    case 0x9D: ctrl &= ~1; return;
    case 0x38: alt |= 1; return;
    case 0xB8: alt &= ~1; return;
    case 0x3A: caps = !caps; return;
    case 0x39:                  /* Ctrl and the space bar are the button */
        if (ctrl && screen_buttons(MOUSE_KEYS, 1))
            return;
        break;
    case 0xB9: screen_buttons(MOUSE_KEYS, 0); return;
    }
    if (sc & 0x80)              /* other key release */
        return;

    char c = common(sc);
    if (!c)
        layout_key(sc);
    else if (alt & 2 || !(alt || ctrl)) /* AltGr is often let go late */
        send_char((uint8_t)c);
}
