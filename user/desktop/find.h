#ifndef DESKTOP_FIND_H
#define DESKTOP_FIND_H

/*
 * Looking for a word in a text of any length, which comes letter by letter,
 * once: that takes the same time whatever is in the word and in the text. This
 * knows nothing of windows, nor of how the text is kept.
 *
 * Small and capital letters are the same, and so are straight and curly quotes.
 * All blanks and line ends are, too, and any number of them counts as one.
 */

#define WORD_SIZE 80            /* bytes, with the NUL */
#define PLACES    128           /* at least as many, and quick to divide by */

struct finder {
    unsigned word[WORD_SIZE];   /* its letters, all of them small */
    /* When so many of them were there, and the next letter is another one: the
     * last ones can still be the beginning of the word. It is so many. */
    unsigned char still[WORD_SIZE + 1];
    int length, matched;
    unsigned last;
    /* Where the last letters were that can belong to the word. */
    int places[PLACES];
    unsigned count;
    int from;                   /* where the word begins that was found */
};

/* A word or several. Blanks at both ends don't count. If the text doesn't have
 * all letters as they are in the word, `letter_of` says what one is there, or 0
 * for none. */
void find_begin(struct finder *f, const char *word,
                unsigned letter_of(unsigned c));
/* The next letter of the text, and its place. 1 if that is the end of the word.
 * A 0 is something else than a letter, which no word has. */
int find_letter(struct finder *f, unsigned c, int place);

#endif
