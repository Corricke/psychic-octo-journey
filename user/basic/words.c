#include "compile.h"

/* The text, taken apart into words, numbers and signs. */

/* In the order of the alphabet, to find them quickly. */
static const struct word words[] = {
    { "ABS", A_FUNCTION, DO_ABS, 0, "n", "ABS(x)" },
    { "AND", AND, 0, 0, 0, 0 },
    { "ASC", A_FUNCTION, DO_ASC, 0, "t", "ASC(a$)" },
    { "ATN", A_FUNCTION, DO_ATN, 0, "n", "ATN(x)" },
    { "ATN2", A_FUNCTION, DO_ATN2, 0, "nn", "ATN2(y, x)" },
    { "BEEP", AN_ACTION, DO_BEEP, 0, "", "BEEP" },
    { "BOX", AN_ACTION, DO_BOX, 1, "nnnn", "BOX x, y, w, h" },
    { "CALL", CALL, 0, 0, 0, 0 },
    { "CHR$", A_FUNCTION, DO_CHR, 0, "n", "CHR$(n)" },
    { "CIRCLE", AN_ACTION, DO_CIRCLE, 1, "nnn", "CIRCLE x, y, r" },
    { "CLOSE", AN_ACTION, DO_CLOSE, 0, "|n", "CLOSE #1" },
    { "CLS", AN_ACTION, DO_CLS, 0, "", "CLS" },
    { "COLOR", AN_ACTION, DO_COLOR, 1, "n", "COLOR n" },
    { "COS", A_FUNCTION, DO_COS, 0, "n", "COS(x)" },
    { "DATA", DATA, 0, 0, 0, 0 },
    { "DATE$", A_FUNCTION, DO_DATE, 0, "", "DATE$" },
    { "DIM", DIM, 0, 0, 0, 0 },
    { "DO", DO, 0, 0, 0, 0 },
    { "ELSE", ELSE, 0, 0, 0, 0 },
    { "ELSEIF", ELSEIF, 0, 0, 0, 0 },
    { "END", END, 0, 0, 0, 0 },
    { "ENDIF", ENDIF, 0, 0, 0, 0 },
    { "EOF", A_FUNCTION, DO_EOF, 0, "n", "EOF(1)" },
    { "ERROR", AN_ACTION, DO_ERROR, 0, "n", "ERROR n" },
    { "ERROR$", A_FUNCTION, DO_ERROR_TEXT, 0, "", "ERROR$" },
    { "EXISTS", A_FUNCTION, DO_EXISTS, 0, "t", "EXISTS(\"a.txt\")" },
    { "EXIT", EXIT, 0, 0, 0, 0 },
    { "EXP", A_FUNCTION, DO_EXP, 0, "n", "EXP(x)" },
    { "FALSE", A_FUNCTION, DO_MORE, 0, "", "FALSE" },   /* a constant */
    { "FILLBOX", AN_ACTION, DO_FILLBOX, 1, "nnnn", "FILLBOX x, y, w, h" },
    { "FILLCIRCLE", AN_ACTION, DO_FILLCIRCLE, 1, "nnn",
      "FILLCIRCLE x, y, r" },
    { "FILLOVAL", AN_ACTION, DO_FILLOVAL, 1, "nnnn", "FILLOVAL x, y, w, h" },
    { "FIX", A_FUNCTION, DO_FIX, 0, "n", "FIX(x)" },
    { "FOR", FOR, 0, 0, 0, 0 },
    { "FUNCTION", FUNCTION, 0, 0, 0, 0 },
    { "GO", GO, 0, 0, 0, 0 },
    { "GOSUB", GOSUB, 0, 0, 0, 0 },
    { "GOTO", GOTO, 0, 0, 0, 0 },
    { "HEIGHT", A_FUNCTION, DO_HEIGHT, 1, "", "HEIGHT" },
    { "IF", IF, 0, 0, 0, 0 },
    { "INKEY$", A_FUNCTION, DO_INKEY, 0, "", "INKEY$" },
    { "INPUT", INPUT, 0, 0, 0, 0 },
    { "INSTR", A_FUNCTION, DO_INSTR, 0, "tt", "INSTR(from, a$, b$)" },
    { "INT", A_FUNCTION, DO_INT, 0, "n", "INT(x)" },
    { "KILL", AN_ACTION, DO_KILL, 0, "t", "KILL \"a.txt\"" },
    { "LEFT$", A_FUNCTION, DO_LEFT, 0, "tn", "LEFT$(a$, n)" },
    { "LEN", A_FUNCTION, DO_LEN, 0, "t", "LEN(a$)" },
    { "LET", LET, 0, 0, 0, 0 },
    { "LINE", AN_ACTION, DO_LINE, 1, "nnnn", "LINE x1, y1, x2, y2" },
    { "LOCAL", LOCAL, 0, 0, 0, 0 },
    { "LOCATE", AN_ACTION, DO_LOCATE, 0, "nn", "LOCATE row, column" },
    { "LOG", A_FUNCTION, DO_LOG, 0, "n", "LOG(x)" },
    { "LOOP", LOOP, 0, 0, 0, 0 },
    { "LOWER$", A_FUNCTION, DO_LOWER, 0, "t", "LOWER$(a$)" },
    { "MAX", A_FUNCTION, DO_MAX, 0, "nn+", "MAX(a, b)" },
    { "MID$", A_FUNCTION, DO_MID, 0, "tn|n", "MID$(a$, from, n)" },
    { "MIN", A_FUNCTION, DO_MIN, 0, "nn+", "MIN(a, b)" },
    { "MOD", MOD, 0, 0, 0, 0 },
    { "MOUSEB", A_FUNCTION, DO_MOUSEB, 1, "", "MOUSEB" },
    { "MOUSEX", A_FUNCTION, DO_MOUSEX, 1, "", "MOUSEX" },
    { "MOUSEY", A_FUNCTION, DO_MOUSEY, 1, "", "MOUSEY" },
    { "NEXT", NEXT, 0, 0, 0, 0 },
    { "NOT", NOT, 0, 0, 0, 0 },
    { "ON", ON, 0, 0, 0, 0 },
    { "OPEN", AN_ACTION, DO_OPEN, 0, "tn",
      "OPEN \"a.txt\" FOR INPUT AS #1" },
    { "OR", OR, 0, 0, 0, 0 },
    { "OVAL", AN_ACTION, DO_OVAL, 1, "nnnn", "OVAL x, y, w, h" },
    { "PAINT", AN_ACTION, DO_PAINT, 1, "nn", "PAINT x, y" },
    { "PAUSE", AN_ACTION, DO_PAUSE, 0, "n", "PAUSE seconds" },
    { "PEN", AN_ACTION, DO_PEN, 1, "n", "PEN n" },
    { "PI", A_FUNCTION, DO_MORE, 0, "", "PI" },
    { "PICTURE", AN_ACTION, DO_PICTURE, 1, "tnn", "PICTURE name$, x, y" },
    { "PLAY", AN_ACTION, DO_PLAY, 0, "t", "PLAY a$" },
    { "PLOT", AN_ACTION, DO_PLOT, 1, "nn", "PLOT x, y" },
    { "POINT", A_FUNCTION, DO_POINT, 1, "nn", "POINT(x, y)" },
    { "PRINT", PRINT, 0, 0, 0, 0 },
    { "RANDOMIZE", AN_ACTION, DO_RANDOMIZE, 0, "|n", "RANDOMIZE n" },
    { "READ", READ, 0, 0, 0, 0 },
    { "REM", REM, 0, 0, 0, 0 },
    { "RESTORE", RESTORE, 0, 0, 0, 0 },
    { "RESUME", AN_ACTION, DO_RESUME, 0, "", "RESUME NEXT" },
    { "RETURN", RETURN, 0, 0, 0, 0 },
    { "RIGHT$", A_FUNCTION, DO_RIGHT, 0, "tn", "RIGHT$(a$, n)" },
    { "RND", A_FUNCTION, DO_RND, 0, "|n", "RND(n)" },
    { "ROUND", A_FUNCTION, DO_ROUND, 0, "n|n", "ROUND(x, digits)" },
    { "SGN", A_FUNCTION, DO_SGN, 0, "n", "SGN(x)" },
    { "SIN", A_FUNCTION, DO_SIN, 0, "n", "SIN(x)" },
    { "SOUND", AN_ACTION, DO_SOUND, 0, "n|n", "SOUND hz, seconds" },
    { "SPACE$", A_FUNCTION, DO_SPACE, 0, "n", "SPACE$(n)" },
    { "SQR", A_FUNCTION, DO_SQR, 0, "n", "SQR(x)" },
    { "STEP", STEP, 0, 0, 0, 0 },
    { "STOP", STOP, 0, 0, 0, 0 },
    { "STR$", A_FUNCTION, DO_STR, 0, "n", "STR$(x)" },
    { "STRING$", A_FUNCTION, DO_STRING, 0, "nx", "STRING$(n, a$)" },
    { "SUB", SUB, 0, 0, 0, 0 },
    { "SWAP", SWAP, 0, 0, 0, 0 },
    { "TAB", TAB, 0, 0, 0, 0 },
    { "TAN", A_FUNCTION, DO_TAN, 0, "n", "TAN(x)" },
    { "TEXT", AN_ACTION, DO_TEXT, 1, "nnt|n", "TEXT x, y, a$, font" },
    { "THEN", THEN, 0, 0, 0, 0 },
    { "TIME$", A_FUNCTION, DO_TIME, 0, "", "TIME$" },
    { "TIMER", A_FUNCTION, DO_TIMER, 0, "", "TIMER" },
    { "TO", TO, 0, 0, 0, 0 },
    { "TRUE", A_FUNCTION, DO_MORE, 0, "", "TRUE" },
    { "UNTIL", UNTIL, 0, 0, 0, 0 },
    { "UPPER$", A_FUNCTION, DO_UPPER, 0, "t", "UPPER$(a$)" },
    { "VAL", A_FUNCTION, DO_VAL, 0, "t", "VAL(a$)" },
    { "WEND", WEND, 0, 0, 0, 0 },
    { "WHILE", WHILE, 0, 0, 0, 0 },
    { "WIDTH", A_FUNCTION, DO_WIDTH, 1, "", "WIDTH" },
    { "WINDOW", AN_ACTION, DO_WINDOW, 1, "nn", "WINDOW w, h" },
    { "WRITE", AN_ACTION, DO_WRITE, 0, "x", "WRITE #1, a, b$" },
    { "XOR", XOR, 0, 0, 0, 0 },
};
#define WORDS ((int)(sizeof(words) / sizeof(words[0])))

/* Words of other BASICs, and what is there instead. */
static const struct {
    const char *name, *instead;
} others[] = {
    { "BREAK", "EXIT does it" }, { "CASE", "IF and ELSEIF do it" },
    { "CHDIR", "" }, { "COLOUR", "COLOR does it" },
    { "CONST", "LET does it" }, { "CONTINUE", "GOTO does it" },
    { "DEF", "FUNCTION does it" },
    { "DRAW", "LINE does it" }, { "ERR$", "ERROR$ does it" },
    { "FREEFILE", "a number from 1 to 8 does it" },
    { "GET", "INKEY$ does it" }, { "INPUT$", "INKEY$ does it" },
    { "LCASE$", "LOWER$ does it" },
    { "LN", "LOG does it" }, { "LOF", "EOF does it" },
    { "LPRINT", "PRINT does it" }, { "MKDIR", "" },
    { "PEEK", "" }, { "POKE", "" }, { "PRESET", "PLOT does it" },
    { "PSET", "PLOT does it" }, { "PUT", "PICTURE does it" },
    { "REPEAT", "DO does it" }, { "RMDIR", "" }, { "RUN", "" },
    { "SCREEN", "WINDOW does it" }, { "SELECT", "IF and ELSEIF do it" },
    { "SLEEP", "PAUSE does it" }, { "SPC", "SPACE$ does it" },
    { "SQRT", "SQR does it" }, { "UCASE$", "UPPER$ does it" },
    { "USING", "ROUND does it" }, { "WAIT", "PAUSE does it" },
    /* The $ is easily forgotten. */
    { "CHR", "CHR$ does it" }, { "DATE", "DATE$ does it" },
    { "INKEY", "INKEY$ does it" }, { "LEFT", "LEFT$ does it" },
    { "LOWER", "LOWER$ does it" }, { "MID", "MID$ does it" },
    { "RIGHT", "RIGHT$ does it" }, { "SPACE", "SPACE$ does it" },
    { "STR", "STR$ does it" }, { "STRING", "STRING$ does it" },
    { "TIME", "TIME$ does it" }, { "UPPER", "UPPER$ does it" },
};

/* The same for signs. Those of two letters come first. */
static const struct {
    char sign[3];
    const char *instead;
} signs[] = {
    { "==", "= does it" }, { "!=", "<> does it" }, { "&&", "AND does it" },
    { "||", "OR does it" }, { "**", "^ does it" },
    { "//", "' begins a comment, and \\ divides" },
    { "++", "a = a + 1 does it" }, { "+=", "a = a + 1 does it" },
    { "--", "a = a - 1 does it" }, { "-=", "a = a - 1 does it" },
    { "*=", "a = a * 2 does it" }, { "/=", "a = a / 2 does it" },
    { "&H", "" }, { "&", "+ does it" }, { "!", "NOT does it" },
    { "%", "MOD does it" }, { "[", "( does it" }, { "#", "' begins a comment" },
};

/* ---- letters ------------------------------------------------------------ */

static int is_letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

static char capital(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/* The letter at this place, or a newline behind the last one. */
static char letter(const struct compiler *c, int at)
{
    return at < c->size ? c->text[at] : '\n';
}

/* ---- mistakes ----------------------------------------------------------- */

/* The number that the current line has in an old program, or -1. */
static int number_of_line(const struct compiler *c)
{
    int at = utf8_mark(c->text, (uint32_t)c->size), n = 0, digits = 0;
    for (int line = 1; line < c->line && at < c->size; at++)
        line += c->text[at] == '\n';
    while (is_space(letter(c, at)))
        at++;
    for (; is_digit(letter(c, at)) && digits < 9; at++, digits++)
        n = n * 10 + (c->text[at] - '0');
    return digits ? n : -1;
}

int give_up(struct compiler *c)
{
    if (!c->gave_up) {
        c->b->line = c->line;
        c->b->line_number = number_of_line(c);
    }
    c->gave_up = 1;
    c->at = c->size;
    c->now.kind = THE_END;
    return 0;
}

const char *name_text(const struct compiler *c, int start, int length,
                      char text[NAME_SIZE])
{
    /* snprintf doesn't cut a character in two. */
    char all[NAME_SIZE + 4];
    int n = length < NAME_SIZE ? length : NAME_SIZE;
    memcpy(all, c->text + start, (size_t)n);
    all[n] = '\0';
    snprintf(text, NAME_SIZE, "%s", all);
    return text;
}

static int no_such(struct compiler *c, const char *what, const char *instead)
{
    return mistake(c, "this BASIC has no %s%s%s.", what,
                   *instead ? ": " : "", instead);
}

int out_of_place(struct compiler *c)
{
    char text[NAME_SIZE];
    int start = c->now.start;
    const char *s = c->text + start;
    if ((c->now.kind == THE_END || c->now.kind == LINE_END) && c->comment)
        return mistake(c, "something is missing in front of the '. It begins a "
                       "comment, and a text stands between two \".");
    if (c->now.kind == THE_END || c->now.kind == LINE_END)
        return mistake(c, "something is missing at the end.");
    if (c->now.kind == ':')
        return mistake(c, "something is missing in front of the :");
    if (c->now.kind == ';')
        return mistake(c, "; doesn't belong here. Between two statements "
                       "there is a :, and nothing at the end of a line.");
    if (*s == ',' && start && is_digit(s[-1]) && is_digit(s[1]))
        return mistake(c, ", doesn't belong here. In a number there is a "
                       "point: 3.5");
    if (*s == '.' && start && is_letter(s[-1]) && is_letter(s[1]))
        return mistake(c, ". doesn't belong here. A text, such as the name of "
                       "a file, stands between two \".");
    for (unsigned i = 0; i < sizeof(signs) / sizeof(signs[0]); i++) {
        const char *sign = signs[i].sign;
        size_t n = strlen(sign);
        if (*sign == '#' && is_digit(s[1]))
            break;              /* that of a file, in a wrong place */
        /* As in a == 5, it may be the second one that can't be here. */
        if (memcmp(s, sign, n) == 0 ||
            (n == 2 && start && memcmp(s - 1, sign, n) == 0))
            return no_such(c, sign, signs[i].instead);
    }
    return mistake(c, "%s doesn't belong here.",
                   name_text(c, start, c->now.length, text));
}

int is_strange(const struct compiler *c)
{
    int kind = c->now.kind;
    return kind != THE_END && kind != LINE_END && kind != ':' &&
           (kind < NUMBER || kind >= NOT_EQUAL);
}

/* ---- finding words ------------------------------------------------------ */

/* -1, 0 or 1: how the name there compares to this one, in capitals. */
static int compare(const struct compiler *c, const struct token *t,
                   const char *name)
{
    int i = 0;
    while (i < t->length && name[i] &&
           capital(c->text[t->start + i]) == name[i])
        i++;
    int a = i < t->length ? capital(c->text[t->start + i]) : 0;
    return a < name[i] ? -1 : a > name[i];
}

static const struct word *find_word(const struct compiler *c,
                                    const struct token *t)
{
    int low = 0, high = WORDS;
    while (low < high) {
        int middle = (low + high) / 2;
        int order = compare(c, t, words[middle].name);
        if (!order)
            return &words[middle];
        if (order < 0)
            high = middle;
        else
            low = middle + 1;
    }
    return 0;
}

const char *absent(const struct compiler *c, const struct token *t)
{
    for (unsigned i = 0; i < sizeof(others) / sizeof(others[0]); i++)
        if (compare(c, t, others[i].name) == 0)
            return others[i].instead;
    return 0;
}

int not_here(struct compiler *c, const struct token *t)
{
    char text[NAME_SIZE];
    const char *instead = absent(c, t);
    name_text(c, t->start, t->length, text);
    if (peek(c) == '#')         /* GET, PUT and FIELD, for a file */
        return mistake(c, "this BASIC has no %s #: INPUT # and WRITE # do it.",
                       text);
    return no_such(c, text, instead ? instead : "");
}

/* ---- the next token ----------------------------------------------------- */

static void name_token(struct compiler *c, struct token *t)
{
    char last, text[NAME_SIZE];
    while (is_letter(letter(c, c->at)) || is_digit(letter(c, c->at)))
        c->at++;
    if (c->at - t->start > 40) {
        mistake(c, "a name can't have more than 40 letters.");
        return;
    }
    last = letter(c, c->at);
    if (last == '$')
        c->at++;
    t->length = c->at - t->start;
    t->word = find_word(c, t);
    t->kind = t->word ? WORD : NAME;
    /* Other BASICs have these at the end of a name. But a%2, a!=2 and a&&b
     * are from other languages. */
    char next = letter(c, c->at + 1);
    if (!t->word && last && last != '\n' && strchr("%!#&", last) &&
        letter(c, c->at) == last && !is_letter(next) && !is_digit(next) &&
        next != '&' && !(last == '!' && next == '='))
        mistake(c, "a name can't end with %c: %s", last,
                name_text(c, t->start, t->length + 1, text));
}

static void number_token(struct compiler *c, struct token *t)
{
    const char *s = c->text + t->start, *end;
    union number n;
    t->kind = NUMBER;
    c->at += number_length(s);
    if (c->only_names)
        return;
    /* A text full of the slowest ones would take a minute. */
    c->effort += reading_cost(s, c->at - t->start);
    if (c->effort > 10000000)
        mistake(c, "this program is too long.");
    else if (!read_number(s, &end, &n))
        mistake(c, "this number is too big.");
    else
        t->number = value_of(&n);
}

static void text_token(struct compiler *c, struct token *t)
{
    t->kind = TEXT;
    for (;;) {
        char ch = letter(c, c->at++);
        if (ch == '\n') {
            mistake(c, "the \" at the end of this text is missing.");
            return;
        }
        if (ch == '"') {        /* two of them are one in the text */
            if (letter(c, c->at) != '"')
                return;
            c->at++;
        }
    }
}

static int sign(char first, char second)
{
    if (first == '<' && second == '>')
        return NOT_EQUAL;
    if ((first == '<' && second == '=') || (first == '=' && second == '<'))
        return LESS_EQUAL;
    if ((first == '>' && second == '=') || (first == '=' && second == '>'))
        return MORE_EQUAL;
    return 0;
}

void next_token(struct compiler *c)
{
    struct token *t = &c->now;
    if (t->kind == LINE_END)
        c->line++;
    while (c->at < c->size && is_space(c->text[c->at]))
        c->at++;
    c->comment = letter(c, c->at) == '\'';
    if (c->comment)
        while (letter(c, c->at) != '\n')
            c->at++;
    t->start = c->at;
    t->word = 0;
    if (c->at >= c->size) {
        t->kind = THE_END;
        t->length = 0;
        return;
    }

    char first = c->text[c->at], second = letter(c, c->at + 1);
    if (is_letter(first)) {
        name_token(c, t);
    } else if (is_digit(first) || (first == '.' && is_digit(second))) {
        number_token(c, t);
    } else if (first == '"') {
        c->at++;
        text_token(c, t);
    } else if ((t->kind = sign(first, second))) {
        c->at += 2;
    } else {
        /* All of a character in UTF-8, so that a message can show it. */
        t->kind = first ? (unsigned char)first : '\1';
        c->at++;
        while (c->at < c->size && !is_first_byte(c->text[c->at]))
            c->at++;
    }
    t->length = c->at - t->start;
}

char peek(const struct compiler *c)
{
    int at = c->at;
    while (is_space(letter(c, at)))
        at++;
    return letter(c, at) == '\'' ? '\n' : letter(c, at);
}

int is_word(const struct compiler *c, enum word_kind kind)
{
    return c->now.kind == WORD && c->now.word->kind == kind;
}

int is_called(const struct compiler *c, const char *name)
{
    return c->now.kind == NAME && compare(c, &c->now, name) == 0;
}

int accept(struct compiler *c, int kind)
{
    if (c->now.kind != kind)
        return 0;
    next_token(c);
    return 1;
}

int accept_word(struct compiler *c, enum word_kind kind)
{
    if (!is_word(c, kind))
        return 0;
    next_token(c);
    return 1;
}

void skip_line(struct compiler *c)
{
    while (letter(c, c->at) != '\n')
        c->at++;
    next_token(c);
}

int unquote(char *to, const char *from, int n)
{
    int length = 0;
    for (int i = 0; i < n; i++) {
        to[length++] = from[i];
        i += from[i] == '"';
    }
    return length;
}

int next_item(struct compiler *c, int *start, int *length)
{
    int end;
    while (is_space(letter(c, c->at)))
        c->at++;
    *start = c->at;
    if (letter(c, c->at) == '"') {
        ++*start;
        c->at++;
        while (letter(c, c->at) != '\n' &&
               (letter(c, c->at) != '"' || letter(c, c->at + 1) == '"'))
            c->at += letter(c, c->at) == '"' ? 2 : 1;
        end = c->at;
        if (letter(c, c->at) == '"')
            c->at++;
        while (is_space(letter(c, c->at)))
            c->at++;
    } else {
        /* A ' is a comment only at the beginning of a word: don't. */
        while (!strchr(",:\n", letter(c, c->at)) &&
               (letter(c, c->at) != '\'' ||
                (c->at > *start && !is_space(c->text[c->at - 1]))))
            c->at++;
        end = c->at;
        while (end > *start && is_space(c->text[end - 1]))
            end--;
    }
    *length = end - *start;
    if (letter(c, c->at) == ',') {
        c->at++;
        return 1;
    }
    next_token(c);
    return 0;
}
