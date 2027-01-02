#include "desktop.h"

/* Find and Find Next, for all windows that have a text. */

static char word[80];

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
                     "Find|Cancel") != 0 || !*answer)
            return;
        snprintf(word, sizeof(word), "%s", answer);
    }
    int found = w->kind->find(w, word);
    if (found == FOUND)
        return;
    snprintf(text, sizeof(text), found ? "“%s” is only here." :
             "“%s” isn't here.", word);
    ask(NOTE, text, "OK");
}
