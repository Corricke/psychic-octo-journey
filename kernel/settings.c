#include "settings.h"
#include "string.h"

/* The desktop links this file too: see user/desktop/settings.c. */

const char *const setting_names[SETTINGS] = {
    "keyboard", "sound", "background", "windows", "clock"
};

int settings_line(const char *text, int size, int *pos,
                  char value[SETTING_SIZE])
{
    char words[2][SETTING_SIZE];
    int i = *pos, word = 0, n = 0, which = 0;
    memset(words, 0, sizeof(words));
    for (; i < size && text[i] != '\n'; i++) {
        if (text[i] == ' ' || text[i] == '\t' || text[i] == '\r') {
            word += n > 0;
            n = 0;
        } else if (word < 2 && n < SETTING_SIZE - 1) {
            words[word][n++] = text[i];
        } else {
            words[word > 0][0] = '\0';  /* one too many, or too long */
        }
    }
    *pos = i < size ? i + 1 : size;
    memcpy(value, words[1], SETTING_SIZE);
    while (which < SETTINGS && strcmp(words[0], setting_names[which]))
        which++;
    return which;
}

/* "+2:00", "-11:30" or "+2". */
static int minutes(const char *word)
{
    int sign = *word == '-' ? -1 : 1, parts[2] = { 0, 0 };
    if (*word == '+' || *word == '-')
        word++;
    for (int i = 0; i < 2; i++) {
        int digits = 0;
        for (; *word >= '0' && *word <= '9' && digits < 2; word++, digits++)
            parts[i] = parts[i] * 10 + *word - '0';
        if (!digits || (i && digits < 2))
            return -1;
        if (i || *word != ':')
            break;
        word++;
    }
    int n = CLOCK_RIGHT + sign * (parts[0] * 60 + parts[1]);
    return *word || parts[1] > 59 || n > CLOCK_MOST ? -1 : n;
}

int setting_value(int which, const char *word)
{
    int n = 0;
    if (which == SET_CLOCK)
        return minutes(word);
    if (which == SET_SOUND || which == SET_WINDOWS)
        return strcmp(word, "on") == 0 || strcmp(word, "yes") == 0 ? 1 :
               strcmp(word, "off") == 0 || strcmp(word, "no") == 0 ? 0 : -1;
    if (which != SET_BACKGROUND || !*word)
        return -1;
    for (; *word >= '0' && *word <= '9' && n < BACKGROUNDS; word++)
        n = n * 10 + *word - '0';
    return *word || n >= BACKGROUNDS ? -1 : n;
}
