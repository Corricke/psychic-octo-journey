#ifndef BASIC_INSIDE_H
#define BASIC_INSIDE_H

#include "../lib.h"
#include "../math.h"
#include "basic.h"

/*
 * What the files of the interpreter share. compile.c turns the text into
 * steps, with expression.c and words.c, and run.c takes one after another,
 * with functions.c, files.c, picture.c and sound.c for the slower ones.
 * mistakes.c says how it goes on when something is wrong.
 */

static inline int min(int a, int b) { return a < b ? a : b; }
static inline int max(int a, int b) { return a > b ? a : b; }

/* ---- numbers ------------------------------------------------------------ */

/*
 * A number is a double, but one that is whole and fits into an int is kept as
 * that: without floating point, most work is many times quicker, above all in
 * QEMU. It is always kept so if it can be. So two numbers are the same if
 * their bits are, and what isn't whole isn't 0.
 */
union number {
    double d;
    struct {
        int i;
        unsigned tag;           /* WHOLE, which is no double's upper half: */
    } w;                        /* there is never a NAN or an INFINITY */
};
#define WHOLE 0x7FF90000u

static inline int is_whole(const union number *n)
{
    return n->w.tag == WHOLE;
}

static inline void set_whole(union number *n, int i)
{
    n->w.i = i;
    n->w.tag = WHOLE;
}

static inline double value_of(const union number *n)
{
    return is_whole(n) ? n->w.i : n->d;
}

/* As two halves: QEMU takes ten times as long for a double. */
static inline void copy_number(union number *to, const union number *from)
{
    to->w.i = from->w.i;
    to->w.tag = from->w.tag;
}

/* 0 if v is too big, or no number: then n stays as it was. */
int set_number(union number *n, double v);
/* Rounded down, and at most what an int can hold. */
int whole_part(const union number *n);

/* As PRINT writes it. */
#define NUMBER_TEXT 32
void number_text(char text[NUMBER_TEXT], const union number *n);
/* With as many digits as read_number needs to get the very same number. */
void exact_text(char text[NUMBER_TEXT], const union number *n);
/* The number at the beginning of a text, and where that ends: at s if there is
 * none. 0 if it is too big. */
int read_number(const char *s, const char **end, union number *n);
/* How many steps are worth as much as one of these two: the first one works on
 * more digits the further the number is from 1, and the other one on those of
 * the n bytes that it reads. */
int text_cost(const union number *n);
int reading_cost(const char *s, int n);
/* How many bytes of a text are a number, if it begins with a digit or with a
 * point before one. */
int number_length(const char *s);
/* Is this all of a number, with nothing but spaces around it? If not, n stays
 * as it was. */
int is_number(const char *s, int length, union number *n);

static inline int is_digit(char c) { return c >= '0' && c <= '9'; }

/* ---- memory and texts --------------------------------------------------- */

/* Memory of this program. A null pointer if there is none left, or if it has
 * had its share. */
void *take_memory(struct basic *b, size_t size);
void give_memory(struct basic *b, void *p);
void give_all_memory(struct basic *b);
/* Room for one more in a list that has `count` of so many bytes each. If
 * there is no memory for it the old list stays, and this returns 0. */
int grow_list(struct basic *b, void *list, int *room, int count, size_t each);

#define TEXT_MOST 32767         /* bytes in a text */

/* A null pointer is the empty text. Nobody changes a text after it was made,
 * so that many can use the same. */
struct text {
    struct page *page;          /* where it lies, if it is small */
    int refs;                   /* how many use it */
    int bytes, chars;
    char s[];                   /* and a NUL */
};

/* For so many bytes, to be filled in, with set_chars at the end. Null and a
 * mistake if there is no memory for it. */
struct text *new_text(struct basic *b, int bytes);
struct text *set_chars(struct text *t);
struct text *text_of(struct basic *b, const char *s, int bytes);
void release_text(struct basic *b, struct text *t);

static inline struct text *hold(struct text *t)
{
    if (t)
        t->refs++;
    return t;
}

static inline int bytes_of(const struct text *t) { return t ? t->bytes : 0; }
static inline int chars_of(const struct text *t) { return t ? t->chars : 0; }
static inline const char *chars_in(const struct text *t)
{
    return t ? t->s : "";
}

/* Where that character begins, counted from 0. */
int byte_of_char(const struct text *t, int n);
int is_first_byte(char c);
/* n bytes from between two quotation marks: two of these are one. Returns how
 * many it are then. */
int unquote(char *to, const char *from, int n);

/* ---- the steps ---------------------------------------------------------- */

/*
 * What a step does. a, b and c say where its numbers are: a place in the list
 * `numbers`, which has the variables, the constants and what is in between in
 * an expression. The result goes to c. Texts are on a stack, where a step
 * takes them from and puts its result. If three aren't enough, MORE has
 * others. Whatever jumps has its goal in c.
 */
enum op {
    DO_COPY,
    DO_ADD, DO_SUBTRACT, DO_MULTIPLY, DO_DIVIDE, DO_WHOLE_DIVIDE, DO_MOD,
    DO_POWER, DO_NEGATE, DO_NOT, DO_AND, DO_OR, DO_XOR,
    /* Each second one is the opposite of that before it. */
    DO_EQUAL, DO_NOT_EQUAL, DO_LESS, DO_NOT_LESS, DO_MORE_THAN,
    DO_NOT_MORE,
    /* Jump unless a and b are so, in the same order. */
    DO_UNLESS_EQUAL, DO_UNLESS_NOT_EQUAL, DO_UNLESS_LESS, DO_UNLESS_NOT_LESS,
    DO_UNLESS_MORE_THAN, DO_UNLESS_NOT_MORE,
    DO_JUMP, DO_JUMP_IF, DO_JUMP_UNLESS,
    DO_FOR, DO_NEXT,            /* variable, limit, step; MORE: the goal */
    DO_MORE,

    DO_LOAD, DO_STORE,          /* array, index, number; MORE: indexes */
    DO_LOAD_TEXT, DO_STORE_TEXT,
    DO_PUSH, DO_SET,            /* text variable */
    DO_DROP,

    DO_GOSUB, DO_RETURN, DO_ON, DO_CALL, DO_LEAVE, DO_RESUME,

    /* From here on, functions.c does it. */
    DO_END,
    DO_JOIN, DO_COMPARE,        /* x: which of the six from DO_EQUAL on */
    DO_DIM, DO_READ_NUMBER, DO_READ_TEXT, DO_RESTORE,
    /* PRINT writes into the file with the number b, or on the screen: the
     * number a, or the text that is the a-th from the top, and then the c texts
     * at the top are over. */
    DO_PRINT_NUMBER, DO_PRINT_TEXT, DO_PRINT_LINE, DO_PRINT_COMMA,
    DO_PRINT_TAB, DO_INPUT, DO_INPUT_NUMBER, DO_INPUT_TEXT,
    DO_ABS, DO_INT, DO_FIX, DO_SGN, DO_SQR, DO_SIN, DO_COS, DO_TAN, DO_ATN,
    DO_ATN2, DO_EXP, DO_LOG, DO_MIN, DO_MAX, DO_ROUND, DO_RND, DO_TIMER,
    DO_LEN, DO_LEFT, DO_RIGHT, DO_MID, DO_CHR, DO_ASC, DO_STR, DO_VAL,
    DO_UPPER, DO_LOWER, DO_INSTR, DO_STRING, DO_SPACE, DO_TIME, DO_DATE,
    DO_INKEY,
    DO_RANDOMIZE, DO_PAUSE, DO_CLS, DO_LOCATE,
    DO_CATCH, DO_ERROR, DO_ERROR_TEXT,
    /* From here on, files.c. For WRITE # and INPUT #, x is 1 if this isn't the
     * first value of the statement, and for PRINT # and READ as well.
     * Those that read note in b where that begins, if it is the first. */
    DO_OPEN, DO_CLOSE, DO_KILL, DO_EXISTS, DO_EOF, DO_WRITE, DO_WRITE_TEXT,
    DO_FILE_NUMBER, DO_FILE_TEXT, DO_FILE_LINE,
    /* From here on, sound.c. */
    DO_SOUND, DO_BEEP, DO_PLAY,
    /* From here on, picture.c. */
    DO_WINDOW, DO_COLOR, DO_PEN, DO_PLOT, DO_LINE, DO_BOX, DO_FILLBOX,
    DO_CIRCLE, DO_FILLCIRCLE, DO_OVAL, DO_FILLOVAL, DO_PAINT, DO_TEXT,
    DO_PICTURE, DO_POINT, DO_WIDTH, DO_HEIGHT, DO_MOUSEX, DO_MOUSEY,
    DO_MOUSEB,
    OPS
};

struct step {
    unsigned char op, x;
    unsigned short a, b, c;
};

/* x of DO_INPUT_TEXT, if a text is the last value: up to the end of the line,
 * and also the spaces in front of it. */
enum { THE_REST = 1, WHOLE_LINE };
/* x of DO_OPEN. */
enum { FOR_INPUT = 1, FOR_OUTPUT, FOR_APPEND };
/* x of DO_RESUME, and of DO_CATCH, which is ON ERROR: that goes to the step c,
 * or with 0 nowhere. */
enum { THE_SAME, THE_NEXT, ELSEWHERE };

/* ---- a program ---------------------------------------------------------- */

struct array {
    void *data;                 /* null until its DIM */
    unsigned size[3];           /* one more than the largest index */
    int count;                  /* of all that is in it */
    int name;                   /* in `names` */
    unsigned char dimensions, is_text;
};

struct places {                 /* some of those in `slots` */
    int first, count;
};

struct routine {                /* a SUB or FUNCTION */
    int start;
    /* All that is its own, so that it can call itself: these places in
     * `slots`, beginning with its parameters. */
    int numbers, number_count, number_args;
    int texts, text_count, text_args;
    int text_need;              /* room on the stack for texts */
    struct places between;      /* those of its numbers that have no name */
    unsigned types;             /* of its parameters: 1 for each text */
    int name;
    int line;                   /* where it begins */
    unsigned char gives;        /* NUMBERS or TEXTS, or 0: a SUB */
    unsigned char catches;      /* there is an ON ERROR in it */
};
enum { NUMBERS = 1, TEXTS };    /* the two types */
#define MOST_ARGS     16
#define MOST_ROUTINES 10000     /* their numbers have to fit into a short */

struct call {                   /* or a GOSUB: then routine is less than 0 */
    int back;
    int top;                    /* of the texts on the stack, when it began */
    short routine;
    unsigned short result;
};
#define MOST_CALLS 10000

/* All that is in a file, or is going to be, lies in the memory of the program
 * while the file is open. */
struct file {
    int way;                    /* FOR_INPUT and so on, or 0: it isn't open */
    struct text *name;
    char *bytes;                /* and a NUL, or null if there are none */
    int size, room;
    int at;                     /* INPUT: the next one to be read */
    int column;                 /* PRINT: see below */
    /* The same before the last statement that writes there. */
    int size_before, column_before;
    int unsaved;                /* CLOSE or END couldn't do it */
};
#define FILES 8

struct line {                   /* that begins with this step */
    int start, line;
    int number;                 /* its own, or -1 */
};

/* Only for programs with an ON ERROR in them. */
struct statement {
    unsigned short start;       /* its first step, */
    unsigned short behind;      /* and the one for RESUME NEXT */
};

struct basic {
    struct basic_host host;
    int state;
    int number;                 /* of the last mistake, as ERR has it */
    int line, line_number;      /* where it was, and the number that this
                                 * line has itself, or -1 */
    char message[200];
    char sentence[300];

    /* What it was compiled to. */
    struct step *code;
    union number *numbers;
    struct text **texts;        /* variables and constants; 0 is "" */
    struct array *arrays;
    struct routine *routines;
    unsigned short *slots;
    struct line *lines;
    int line_count;
    struct statement *statements;
    int statement_count;
    struct places between;      /* as in struct routine, but outside */
    int err, erl;               /* the variables ERR and ERL, or 0 */
    char *names;                /* one after another, each with its NUL */
    char *data;                 /* what is in DATA, in the same way */
    int *items;                 /* where they begin */
    int item_count, item;       /* the next one for READ */

    /* Where it is. */
    int step;
    int again;                  /* it isn't finished: do it once more, */
    int done;                   /* from this byte of a text on */
    int text_need;
    struct text **stack;
    int top, stack_room;
    union number *saved;        /* what a call has put away */
    int saved_top, saved_room;
    struct call *calls;
    int depth, call_room;
    int column;                 /* where PRINT goes on, from 0. Behind the
                                 * last one, the next letter begins a row */
    int asks;                   /* this INPUT waits for a line, */
    char *answer;               /* which is this, */
    int answer_at;              /* and used up to here */
    int no_answers;             /* nobody types any more */
    unsigned long long chance;

    struct file files[FILES];
    struct file *taking;        /* what is in this one comes now */

    /* What ON ERROR has said. A routine that has one of its own puts away
     * what it finds, as it does with its variables. So this looks like a
     * number: i is the step to go on with after a mistake, 0, or NEXT_ONE.
     * The tag tells whose step that is, by 1 + the number of the routine, or 0
     * for what is outside of them. */
    union number handler;
    /* The handler that works on a mistake now: see mistakes.c. */
    struct {
        int works;
        int whose;              /* as above */
        int step;               /* that went wrong */
        int depth;              /* so many calls there were then, */
        int under;              /* and from this one on they came later than
                                 * the last one of the handler's routine */
        int saved_top;
        /* If its statement has read something that it needs once more: where
         * that is counted, b->item or the `at` of a file, and from where to
         * where it has read. Or null. */
        int *moved, from, to;
    } mistake;

    /* Time and sound. */
    unsigned wake;
    int sounding;
    int quiet_then;             /* at that time */
    struct text *tune;          /* that PLAY is playing */
    int tune_at;
    int resting;                /* the pause behind a note has come */
    unsigned tune_start;
    double tune_time;           /* the next note, in ticks since then */
    int tempo, octave, length;

    /* The picture. */
    int width, height, color, pen;

    /* Memory. */
    struct piece *first, *last;
    struct page *pages[8];      /* with room for texts of each size */
    struct text *letters[128];  /* the texts of one character */
    size_t used;
};

#define NEXT_ONE -1             /* the next statement */

/* Something is wrong: say what, and stop. Only the first counts. Behind a '\n'
 * can be some advice for who has written the program. If that handles its
 * mistakes itself, others may read them, so it is left out. Returns 0. */
#define stop(b, number, ...)                                                \
    ((b)->state == BASIC_MISTAKE ? 0 :                                      \
     (snprintf((b)->message, sizeof((b)->message), __VA_ARGS__),            \
      stopped(b, number)))
int stopped(struct basic *b, int number);
int memory_is_full(struct basic *b);
/* The same with what a function of the host has returned. */
int host_says(struct basic *b, const char *wrong);

/* After a mistake: let the program go on if it handles that itself. */
void go_on(struct basic *b);
/* ON ERROR and ERROR, as the functions below. */
int on_error(struct basic *b, const struct step *s);
int cause_error(struct basic *b, const struct step *s);
/* ERROR$: the sentence, or "" if there was none, or if ERR = 0 has said that
 * it is over. */
const char *last_mistake(const struct basic *b);
/* RESUME: then b->step is where it goes on. 0 and a mistake if there is nothing
 * to go back to. */
int resume(struct basic *b, const struct step *s);
/* While a handler works: does this RETURN or the like leave it? Then it is
 * over, and so is all that waits for it. */
int leaves_handler(const struct basic *b, const struct step *s);
void leave_handler(struct basic *b);

/* Room for so many more texts on the stack, or numbers in `saved`. 0 and a
 * mistake if there is no memory for that. */
int more_texts(struct basic *b, int count);
int more_numbers(struct basic *b, int count);
static inline int need_texts(struct basic *b, int count)
{
    return b->top + count <= b->stack_room || more_texts(b, count);
}
static inline int need_numbers(struct basic *b, int count)
{
    return b->saved_top + count <= b->saved_room || more_numbers(b, count);
}
/* All texts on the stack from this one on are over. */
void drop_texts(struct basic *b, int top);
/* Where those of the routine begin that runs now. */
int first_text(const struct basic *b);
/* The last call is over, wherever it is now. */
void break_off_call(struct basic *b);

/* The program from the text; b->state tells whether that went well. */
void compile(struct basic *b, const char *text, int size);

/*
 * These do one step. They return what it has cost, in the time of a simple
 * one, or less than 0 if the program can't go on now, as b->state tells.
 */
#define PAUSED -1
#define OTHERS_TURN (1 << 20)   /* it can go on, but the host has a look at
                                 * its events first */
int do_function(struct basic *b, const struct step *s);
int do_file(struct basic *b, const struct step *s);
int do_picture(struct basic *b, const struct step *s);
int do_sound(struct basic *b, const struct step *s);

/* The file whose number is at this place, if it is open to be written. Else
 * null and a mistake. */
struct file *file_to_write(struct basic *b, int place);
/* At its end. 0 if there is no memory for that. */
int add_to_file(struct basic *b, struct file *f, const char *s, int n);
/* A statement begins to write there. If there is a mistake, undo() leaves the
 * file as it was. */
void begin_with(struct file *f);
void undo(struct file *f);
/* Close one of those that are still open. 0 if there is none any more, or
 * after a mistake. At the end of the program, what couldn't be saved before is
 * tried once more, and then given up. */
int close_next(struct basic *b, int at_end);

/* The next note of a tune, or the pause behind one. */
void play_on(struct basic *b);
void silence(struct basic *b);
/* The next step comes after so many seconds. Returns PAUSED. */
int wait_seconds(struct basic *b, const union number *seconds);
/* From now on the numbers of RND can't be known. */
void shuffle(struct basic *b);

#endif
