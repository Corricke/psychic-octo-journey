#include "desktop.h"
#include "disk.h"
#include "find.h"

/* Find and Find Next, for all windows that have a text. */

/* ---- the word in the text ----------------------------------------------- */

static unsigned same_letter(unsigned c)
{
    if (c >= 'a' && c <= 'z')           /* most are, and there can be many */
        return c;
    if (c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == 0xA0)
        return ' ';
    if (c >= 0x2018 && c < 0x2020)      /* “it’s”: no keyboard has these */
        return c < 0x201C ? '\'' : '"';
    return utf8_small(c);
}

/* So many letters are there, and now this one. */
static int after_letter(const struct finder *f, int matched, unsigned c)
{
    while (matched && f->word[matched] != c)
        matched = f->still[matched];
    return matched + (f->word[matched] == c);
}

void find_begin(struct finder *f, const char *word,
                unsigned letter_of(unsigned c))
{
    memset(f, 0, sizeof(*f));
    f->last = ' ';              /* none at the beginning */
    while (*word) {
        uint32_t c = 0xFFFD;
        word += max(utf8_get(word, 4, &c), 1);
        c = same_letter(letter_of ? letter_of(c) : c);
        if (c && !(c == ' ' && f->last == ' '))
            f->word[f->length++] = f->last = c;
    }
    if (f->length && f->last == ' ')
        f->length--;
    if (!f->length)
        f->word[0] = 0xFFFFFFFF;        /* it is nowhere */
    for (int i = 1; i < f->length; i++)
        f->still[i + 1] = (unsigned char)after_letter(f, f->still[i],
                                                      f->word[i]);
    f->last = ' ';
}

int find_letter(struct finder *f, unsigned c, int place)
{
    c = same_letter(c);
    if (c == ' ' && f->last == ' ')
        return 0;
    f->last = c;
    if (!f->matched && c != f->word[0])
        return 0;
    f->places[f->count++ % PLACES] = place;
    f->matched = after_letter(f, f->matched, c);
    if (f->matched < f->length)
        return 0;
    f->from = f->places[(f->count - (unsigned)f->length) % PLACES];
    f->matched = 0;
    return 1;
}

/* ---- the question ------------------------------------------------------- */

static char word[WORD_SIZE];

int has_word(void)
{
    return *word;
}

void find_word(struct window *w, int again)
{
    char answer[sizeof(word)], text[sizeof(word) + 40];
    if (!again) {
        snprintf(answer, sizeof(answer), "%s", word);
        if (ask_text(NOTE, "Find what?", answer, sizeof(answer),
                     "Find|Cancel") != 0 || !*trim(answer))
            return;
        snprintf(word, sizeof(word), "%s", trim(answer));
    }
    int found = w->kind->find(w, word);
    if (found == FOUND)
        return;
    snprintf(text, sizeof(text), found ? "“%s” is only here." :
             "“%s” isn't here.", word);
    ask(NOTE, text, "OK");
    keep_in_sight.h = 0;
}
