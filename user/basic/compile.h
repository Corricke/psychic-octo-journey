#ifndef BASIC_COMPILE_H
#define BASIC_COMPILE_H

#include "inside.h"

/* What the files share that turn the text into steps: words.c takes it apart,
 * expression.c compiles what gives a value, and compile.c all statements. */

/* ---- words -------------------------------------------------------------- */

enum {                          /* and all signs as they are, such as '+' */
    THE_END, LINE_END = '\n',
    NUMBER = 256, TEXT, NAME, WORD, NOT_EQUAL, LESS_EQUAL, MORE_EQUAL,
};

/* What a word of BASIC is. A program can use the first two kinds for names of
 * its own: PI = 3.14 or SUB box(a). They mean that then. */
enum word_kind {
    A_FUNCTION, AN_ACTION,
    CALL, DATA, DIM, DO, ELSE, ELSEIF, END, ENDIF, EXIT, FOR, FUNCTION, GO,
    GOSUB, GOTO, IF, INPUT, LET, LOCAL, LOOP, NEXT, ON, PRINT, READ, REM,
    RESTORE, RETURN, STEP, STOP, SUB, SWAP, TAB, THEN, TO, UNTIL, WEND,
    WHILE, AND, MOD, NOT, OR, XOR,
};

struct word {
    char name[12];
    unsigned char kind;
    unsigned char op;           /* of the first two kinds: their step */
    unsigned char in_window;    /* needs a picture */
    /* What it needs: n is a number, t a text, x one of the two. Behind | it
     * may be missing, and + is any number of others like the last one. */
    const char *args;
    const char *form;           /* how it is written */
};

struct token {
    int kind;
    int start, length;          /* its place in the text */
    const struct word *word;
    double number;
};

/* ---- names -------------------------------------------------------------- */

enum { VARIABLE, ARRAY, ROUTINE, LABEL };

struct symbol {
    int start;                  /* its name in the text. A line's number has */
    int number;                 /* a length of 0 instead */
    int next;                   /* with the same hash, or -1 */
    short length;
    short scope;                /* 0: everywhere, or outside of all routines;
                                 * else 1 + the number of its routine */
    short used;                 /* a variable: in this scope, at last */
    unsigned short index;       /* where it is in the program */
    unsigned char kind;
};

struct label {
    int start, item, line;
};

/* A place in the code that needs to know where a label is. */
struct reference {
    int step;
    int start, number, line;
    short length, scope;
};

/* ---- what stays open ---------------------------------------------------- */

/* FOR, WHILE and DO, an IF of several lines, and with THEN one of a single
 * line. */
struct block {
    int kind, line;
    int again;                  /* where a loop begins once more */
    int leave;                  /* steps that jump behind it, */
    int skip;                   /* and to the next ELSE: see jump() */
    int after;                  /* FOR: the step after a NEXT behind THEN */
    int heads;                  /* statements that are over with all of it:
                                 * see whole_block() */
    int had_else;
    unsigned short variable, limit, step;
};
#define MOST_BLOCKS 100

/* ---- values ------------------------------------------------------------- */

/* A number is somewhere in `numbers`, and a text on the stack. */
struct value {
    unsigned char type;         /* NUMBERS or TEXTS */
    unsigned char origin;
    unsigned short at;
};
enum { A_CONSTANT, A_VARIABLE, BETWEEN };

/* An operator or bracket that waits for its second part. */
struct waiting {
    int kind;                   /* the step of an operator, or whose bracket
                                 * it is: see expression.c */
    const struct word *word;    /* that of a function of BASIC, */
    int index;                  /* or of this array or FUNCTION */
    int base;                   /* the first of its values */
};
#define MOST_VALUES 100         /* at once */
#define MOST_PARTS  50          /* of a PRINT # that wait for the others */

struct compiler {
    struct basic *b;
    const char *text;
    int size, at;               /* what comes next in it */
    int line;
    int gave_up;                /* after a mistake */
    int only_names;             /* the first look: no number matters yet */
    int effort;                 /* what reading the numbers has cost */
    struct token now;
    int comment;                /* there is one in front of it */

    struct symbol *symbols;
    int symbol_count, symbol_room;
    int hash[256];

    struct label *labels;
    int label_count, label_room;
    struct reference *references;
    int reference_count, reference_room;

    int code_count, code_room;
    int number_count, number_room;
    int text_count, text_room;
    int array_count, array_room;
    int routine_count, routine_room;
    int slot_count, slot_room;
    int line_room;
    int name_size, name_room;
    int data_size, data_room;
    int item_room;
    unsigned short constants[256];      /* some of them, by a hash */

    struct value values[MOST_VALUES];
    int value_count, text_values;
    unsigned char parts[MOST_PARTS];    /* see add_part(): their steps, */
    int part_count, written;            /* and how many are done already */
    int text_need;              /* the most of these at once */
    struct waiting waiting[MOST_VALUES];
    int waiting_count;
    const struct word *action;  /* its values are being compiled */
    char is_name[OPS];          /* a statement, by its step, that the program
                                 * also has as the name of a variable, */
    char is_goal[OPS];          /* or that something jumps to */
    int catches;                /* there is an ON ERROR in the program */
    int statement;              /* 1 + the number of this one, if there is */
    int statement_room;

    struct block blocks[MOST_BLOCKS];
    int block_count;
    int goes_on;                /* THEN: another statement without a : */
    int over;                   /* the line of the last IF of one line */
    int else_if;                /* this IF comes right after an ELSE */

    /* The SUB or FUNCTION that is being compiled: 0, or 1 + its number. */
    int scope, around;          /* the jump around it */
    unsigned short *own_numbers, *own_texts;    /* its places */
    int own_number_count, own_number_room, own_text_count, own_text_room;
    /* For the value with the same number in `values`, and at the end one for
     * mark(); here and outside. */
    unsigned short between[MOST_VALUES + 1], outside[MOST_VALUES + 1];
    int text_need_outside;
};

/* ---- words.c ------------------------------------------------------------ */

/* Something is wrong in the current line. The rest of the text is skipped, so
 * everybody is done soon. Always returns 0. */
#define mistake(c, ...) (stop((c)->b, 0, __VA_ARGS__), give_up(c))
int give_up(struct compiler *c);
/* The current token can't be here. */
int out_of_place(struct compiler *c);
/* Is it a sign? Then nothing is missing in front of it, but it isn't right
 * itself, as in IF a != 5 THEN. */
int is_strange(const struct compiler *c);
/* The name of something in the text, not too long, for a message. */
#define NAME_SIZE 48
const char *name_text(const struct compiler *c, int start, int length,
                      char text[NAME_SIZE]);

void next_token(struct compiler *c);    /* the next one to c->now */
char peek(const struct compiler *c);    /* what comes behind that */
int is_word(const struct compiler *c, enum word_kind kind);
/* Is it this name, in capitals, that means something only in its place? */
int is_called(const struct compiler *c, const char *name);
int accept(struct compiler *c, int kind);
int accept_word(struct compiler *c, enum word_kind kind);
/* Up to the end of the line. */
void skip_line(struct compiler *c);
/* Behind DATA: the next item, or what is left of the line. Returns 0 if that
 * was the last. */
int next_item(struct compiler *c, int *start, int *length);
/* What does this instead, if BASIC here doesn't have it: null if there is
 * nothing to say, "" if nothing does. */
const char *absent(const struct compiler *c, const struct token *t);
int not_here(struct compiler *c, const struct token *t);    /* a mistake */

/* ---- expression.c ------------------------------------------------------- */

/* Room for one more in a list of the program or of the compiler. */
int room_for(struct compiler *c, void *list, int *room, int count,
             size_t each);

struct symbol *find_symbol(struct compiler *c, int kind, int scope,
                           const struct token *t);
struct symbol *add_symbol(struct compiler *c, int kind, int scope, int index,
                          const struct token *t);
int type_of(const struct compiler *c, const struct token *t);
/* The variable of this name, a new one if need be: its place in `numbers` or
 * `texts`. */
int variable(struct compiler *c, const struct token *t);
int is_variable(struct compiler *c, const struct token *t);
/* The same for one that belongs to the routine only. */
int own_variable(struct compiler *c, const struct token *t);
/* A new place in `numbers` or `texts`. The second one belongs to the routine,
 * if this is in one. */
int new_number(struct compiler *c);
int own_number(struct compiler *c);
int new_text_place(struct compiler *c);
/* The place of a constant: of this number, or of the text in c->now. */
int constant(struct compiler *c, double v);
int text_constant(struct compiler *c);

/* Add a step. Returns its place, or 0 if something is wrong. */
int emit(struct compiler *c, enum op op, int x, int a, int b, int to);
/* The same for a step that gives a number or text: one more value. */
int push_number(struct compiler *c, enum op op, int x, int a, int b);
void push_text(struct compiler *c);
void push_constant(struct compiler *c, double v);
/* The last value, which has to be of this type, is used up. */
struct value take_value(struct compiler *c, int type);
/* Where the number of value i goes, if it is worked out. */
int between(struct compiler *c, int i);
/* The first values, so many, are still needed, but if they are variables these
 * may change now. */
void keep_values(struct compiler *c, int count);

/* Compile an expression: its result is one more value. Returns 0 if there is
 * something wrong. */
int expression(struct compiler *c);
int number_expression(struct compiler *c);
int close_bracket(struct compiler *c);
/* Mistakes, so these return 0: a name with a bracket behind it isn't known,
 * and a word is used in a wrong way. */
int not_known(struct compiler *c, const struct token *t, const char *what);
int show_form(struct compiler *c, const struct word *w);
int show_use(struct compiler *c, const char *name, const char *form);
#define INPUT_FORM "INPUT \"Your name? \"; n$"
/* The values from this one on are what the word needs. */
void finish_word(struct compiler *c, const struct word *w, int base);
/* An element of an array, with the indexes from this one on. For DO_LOAD the
 * result is one more value. */
void finish_index(struct compiler *c, enum op op, int array, int base,
                  int number);
/* Only the step: the indexes are still needed. */
void emit_index(struct compiler *c, enum op op, int array, int base,
                int number);
/* The same for a routine: what a FUNCTION gives is one more value. */
void finish_call(struct compiler *c, int routine, int base);

#endif
