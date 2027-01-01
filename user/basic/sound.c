#include "inside.h"

/* Everything that has to do with time: PAUSE, SOUND, BEEP and PLAY. */

int wait_seconds(struct basic *b, const union number *seconds)
{
    double ticks = floor(value_of(seconds) * 100 + 0.5);
    /* Also half a tick is a wait, and the longest one is for some months. */
    unsigned n = ticks > 1e9 ? 1000000000 : ticks > 0 ? (unsigned)ticks :
                 value_of(seconds) > 0;
    b->wake = b->host.ticks(b->host.data) + n;
    b->state = BASIC_WAITS;
    return PAUSED;
}

static void sound(struct basic *b, unsigned hz)
{
    b->sounding = hz != 0;
    b->host.tone(b->host.data, hz);
}

void silence(struct basic *b)
{
    if (b->sounding)
        sound(b, 0);
}

/* ---- PLAY --------------------------------------------------------------- */

/* Not worked out yet: PLAY first looks at the whole tune, and that has to be
 * quick. */
struct note {
    int tone;                   /* in half tones from the A of 440 Hz on, */
    int length, dots;           /* or it is a REST */
};
#define REST 1000

/* The number behind this letter, or `usual` if there is none. */
static int number_there(struct basic *b, int usual)
{
    const char *s = b->tune->s;
    int n = 0, digits = 0;
    while (s[b->tune_at] == ' ')
        b->tune_at++;
    for (; s[b->tune_at] >= '0' && s[b->tune_at] <= '9'; digits++)
        n = min(n * 10 + (s[b->tune_at++] - '0'), 100000);
    return digits ? n : usual;
}

/* T, O or L: such a number goes from low to high. */
static void change(struct basic *b, char letter, int *what, int low, int high)
{
    int n = number_there(b, -1);
    if (n < low || n > high)
        stop(b, BAD_VALUE, "%c in PLAY needs a number from %d to %d.", letter,
             low, high);
    else
        *what = n;
}

/* The next note or rest. 0 if there is none, or a mistake. */
static int next_note(struct basic *b, struct note *note)
{
    /* In half tones, from C on. */
    static const signed char tones[] = { 9, 11, 0, 2, 4, 5, 7 };
    const char *s = b->tune->s;
    while (b->tune_at < b->tune->bytes) {
        char c = s[b->tune_at++];
        int tone = 0;
        c = c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
        switch (c) {
        case ' ':
            continue;
        case 'T':
            change(b, c, &b->tempo, 32, 255);
            break;
        case 'O':
            change(b, c, &b->octave, 1, 8);
            break;
        case 'L':
            change(b, c, &b->length, 1, 64);
            break;
        case '<':
        case '>':
            b->octave += c == '<' ? -1 : 1;
            if (b->octave < 1 || b->octave > 8)
                stop(b, BAD_VALUE, "PLAY has octaves from 1 to 8 only.");
            break;
        case 'P':
        case 'R':
        case 'A': case 'B': case 'C': case 'D': case 'E': case 'F': case 'G':
            for (; strchr("#+-", s[b->tune_at]) && s[b->tune_at] &&
                   c <= 'G'; b->tune_at++)
                tone += s[b->tune_at] == '-' ? -1 : 1;
            note->length = number_there(b, b->length);
            if (note->length < 1 || note->length > 64) {
                stop(b, BAD_VALUE, "a note in PLAY has a length from 1 to "
                                   "64.");
                return 0;
            }
            for (note->dots = 0; s[b->tune_at] == '.'; b->tune_at++)
                note->dots++;
            note->tone = REST;
            if (c <= 'G')       /* the A is in octave 4 */
                note->tone = min(max(tone, -2), 2) + tones[c - 'A'] - 9 +
                             12 * (b->octave - 4);
            return 1;
        default:
            if (c > ' ' && c < 127)
                stop(b, BAD_VALUE, "PLAY doesn't know %c.", c);
            else
                stop(b, BAD_VALUE, "PLAY only knows notes such as C D E F G A "
                                   "B.");
        }
        if (b->state == BASIC_MISTAKE)
            return 0;
    }
    return 0;
}

static void wait_in_tune(struct basic *b, double until)
{
    b->wake = b->tune_start + (unsigned)(until + 0.5);
    b->state = BASIC_WAITS;
}

void play_on(struct basic *b)
{
    struct note note;
    /* If the host comes late, the rest is late as well, and not faster. */
    unsigned late = b->host.ticks(b->host.data) - b->wake;
    if (late > 5)
        b->tune_start += late;

    if (!b->resting) {          /* a little of each note is silent */
        b->resting = 1;
        silence(b);
        wait_in_tune(b, b->tune_time);
    } else if (next_note(b, &note)) {
        /* A whole note is four beats, and T is how many of these are in a
         * minute. A dot adds half of what was added last. */
        double all = 24000.0 / b->tempo / note.length, more = all / 2;
        for (int i = min(note.dots, 20); i; i--, more /= 2)
            all += more;
        b->resting = 0;
        if (note.tone != REST)
            sound(b, (unsigned)(440 * pow(2, note.tone / 12.0) + 0.5));
        else
            silence(b);         /* a SOUND without an end may still be on */
        wait_in_tune(b, b->tune_time + all * 7 / 8);
        b->tune_time += all;
    } else {
        release_text(b, b->tune);
        b->tune = 0;
    }
}

static int play(struct basic *b)
{
    struct note note;
    int tempo = b->tempo, octave = b->octave, length = b->length;
    int cost = 10 + bytes_of(b->stack[b->top - 1]);
    b->tune = b->stack[--b->top];
    if (!b->tune)
        return 1;
    /* Is all of it right? Nobody wants to hear one half. */
    b->tune_at = 0;
    while (next_note(b, &note))
        ;
    b->tempo = tempo;
    b->octave = octave;
    b->length = length;
    if (b->state == BASIC_MISTAKE) {
        release_text(b, b->tune);
        b->tune = 0;
        return 0;
    }

    b->tune_at = 0;
    b->tune_time = 0;
    b->tune_start = b->wake = b->host.ticks(b->host.data);
    b->resting = 1;
    play_on(b);
    return b->state == BASIC_WAITS ? PAUSED : cost;
}

/* ---- SOUND and BEEP ----------------------------------------------------- */

int do_sound(struct basic *b, const struct step *s)
{
    const union number *hz = &b->numbers[s->a], *seconds = &b->numbers[s->b];
    union number beep;
    if (s->op == DO_PLAY)
        return play(b);
    if (s->op == DO_BEEP) {
        sound(b, 800);
        set_number(&beep, 0.2);
        b->quiet_then = 1;
        return wait_seconds(b, &beep);
    }

    int whole = whole_part(hz);
    if (whole && (whole < 20 || whole > 20000))
        return stop(b, BAD_VALUE, "SOUND goes from 20 to 20000, and 0 is "
                                  "silence.");
    if (s->x == 1) {            /* until another one */
        if (whole)
            sound(b, (unsigned)whole);
        else
            silence(b);
        return 10;
    }
    if (whole && value_of(seconds) > 0)
        sound(b, (unsigned)whole);
    else
        silence(b);
    b->quiet_then = 1;
    return wait_seconds(b, seconds);
}
