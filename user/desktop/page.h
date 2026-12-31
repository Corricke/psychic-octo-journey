#ifndef DESKTOP_PAGE_H
#define DESKTOP_PAGE_H

#include "html.h"

/*
 * What html.c, which reads the source, and page.c, which lays it out and draws
 * it, know of a page.
 *
 * The contents are text in UTF-8 with codes in it: a byte below a space, and
 * after it as many as code_length says. Nobody ever has to go backwards in it.
 * Everything that doesn't depend on the width is decided when it is written:
 * for example it has no space where one would only be seen by its absence.
 *
 * They are in pieces of the same size, so that no long ones have to be copied
 * when there are more. No letter and no code lies across the end of a piece.
 */
#define PIECE_BITS 13
#define PIECE_SIZE (1 << PIECE_BITS)
#define PIECES     256          /* together 2 MB */

enum code {
    C_STYLE = 1,                /* the style from here on */
    C_LINK,                     /* 3: the number of the link, + 1 */
    C_BREAK,                    /* a new line in the same block */
    C_BLOCK,                    /* and one in a new block: how many lines
                                 * further down, the gap above it, how far it is
                                 * indented at the left and the right, and
                                 * whether it is centred */
    C_MARK,                     /* the mark of a list's item, so wide, in front
                                 * of the block */
    C_SPACE,                    /* so many dots */
    C_OBJECT,                   /* 2: its number */
    C_RULE,                     /* a line across */
    C_TABLE,                    /* 2: its number; and how far it is indented */
    C_CELL,                     /* 2: the table; its column; TALL or LONG */
    C_END_TABLE,                /* 2: the table */
    C_NOTHING,                  /* at the end of a piece */
    CODES
};
extern const unsigned char code_length[CODES];

/* A style. No bit means the small font. */
#define THICK   1
#define CODE    2               /* the terminal's font */
#define BIG     4               /* the system font */
#define RAISED  8
#define LOWERED 16
#define STRUCK  32
#define EXACT   64              /* all spaces and line ends count */

/* Of a picture there is only the text that describes it. */
struct object {
    int control;                /* or -1 for a picture */
    int text;                   /* in strings */
    short wide;                 /* if the window is wide enough for that */
};

/*
 * In a table whose cells are single lines, but for the last ones of the rows,
 * and which isn't too wide, the columns are below each other. Any other one
 * is there for the layout of the page, or has no room: then its cells follow
 * each other, and one that is TALL or LONG begins a new line, as does the next
 * one.
 */
#define COLUMNS   14
#define NO_COLUMN 255           /* for what isn't in a cell */
#define TALL      1             /* has several lines */
#define LONG      2             /* or one that takes much of the window */
struct table {
    short wide[COLUMNS];        /* the widest cell of each */
    unsigned char columns;
    unsigned char tall;         /* the first column with a cell that has
                                 * several lines */

    /* While it is read: */
    unsigned char next;         /* the column of the next cell */
    unsigned char column, span; /* of the cell that is open */
    unsigned char begun;        /* there is something in it */
    unsigned char new_row, is_tall;
    int cell;                   /* its code */

    /* For the present width: */
    unsigned char aligned, gap; /* and so much between two cells */
    short left;                 /* where it begins */
    short around;               /* and the area that it is in */
    unsigned char around_aligned;
};

struct line {
    int at;                     /* its first place */
    int y;
    unsigned link : 24, style : 8;      /* as they are at its beginning */
    short x;
    unsigned char above, height;        /* the foot of its letters is so far
                                         * below y */
};

/* They are in pieces, too. Where there are too many of them, or no memory for
 * more, the page ends. */
#define LINE_BITS   9
#define LINE_PIECES 200                 /* 102400 lines */

/* At one place in the contents. */
struct cursor {
    int at, x;
    int link;                   /* + 1 */
    int indent;                 /* of a block that begins within a line, */
    unsigned char style;
    unsigned char begun;        /* there is something in this line, */
    unsigned char fresh;        /* but not in this cell */
};

/* An element that is open in the source. */
struct open {
    unsigned char tag;          /* its place in the table of them */
    unsigned char style;
    unsigned char left, right;  /* indents what is in it */
    unsigned char align;
    int number;                 /* the link, the table, a list's next number */
    int start;                  /* how long the contents were */
};
#define DEEPEST 100

struct place {                  /* that has a name */
    int name, at;
};
struct form {
    int action;
    int post;                   /* so it can't be sent */
};
/* An array that grows. */
struct list {
    int count, room;
};

struct page {
    /* The source, read as far as `read`. */
    char *source;
    int size, room, ended, read;
    int plain, windows;         /* its letters are those of windows-1252 */
    int looked;                 /* for the letters that it says it has */
    int seen;                   /* so much of what comes next is known not to
                                 * have the end of a tag in it, */
    char quote;                 /* and it ends in such a quote, or after = */
    int inside;                 /* the element whose end is looked for: all up
                                 * to there isn't HTML. Or -1 */
    int tag, start;             /* its attributes, and what is in it */
    int comment;                /* the end of one of these is looked for */
    int endless;                /* the end of one of them wasn't there */
    int cut, full;              /* there was more of it than there may be; and
                                 * the contents are too long */
    int filled, scripts;        /* there is something to be seen; and what
                                 * isn't shown has scripts */
    int missing;                /* in strings: what else isn't there, or 0 */
    int failed, done;           /* no memory; and all is read */

    struct open open[DEEPEST];
    int depth;
    /* What the open ones say together. */
    int style, link, left, right, align, table;
    /* What comes before the next letter, if there is one. */
    int block, gap, breaks, space;
    int line_align;             /* of a paragraph, which isn't in `open` */
    char mark[12];
    int column;                 /* for tabs */
    int after_return;           /* the last character was a CR; or with 2, a
                                 * line end now doesn't count */
    int bare;                   /* the link had a picture without a text */
    int box, box_id;            /* the last BOX or CHOICE, and in strings what
                                 * the words for it call it */
    /* What the contents have now. */
    int now_style, now_link, now_left, now_right, now_align;
    int width_now;              /* of what is in this line */
    int form;                   /* that is open, or -1 */

    unsigned char *contents[PIECES];
    int length;
    char *strings;
    int strings_size, strings_room;
    int title, base;            /* in strings */
    int *links;                 /* in strings as well; or less than 0: these
                                 * are the words for a control, see box_of */
    struct list link_list;
    struct place *places;
    struct list place_list;
    struct object *objects;
    struct list object_list;
    struct table *tables;
    struct list table_list;
    struct control *controls;
    struct list control_list;
    struct form *forms;
    struct list form_list;

    /* The lines so far, and the one that is being made. */
    int width;                  /* 0: nobody has asked yet */
    struct line *lines[LINE_PIECES];
    int line_count;
    int laid_out;               /* all of them are there */
    int stopped, is_short;      /* the rest isn't shown; for want of memory */
    struct cursor cursor, first, bend;  /* now; at the line's beginning; and
                                         * after its last space */
    int can_bend, bend_x;       /* the line ends here then */
    int y, gap_done;            /* so much of the gaps above it is in y */
    int area;                   /* where blocks begin: at the page's margin, or
                                 * in a column of a table */
    int indent, edge, centred;  /* of this block */
    int aligned;                /* this cell is in a column */
    int cell_before;            /* TALL, LONG or 0 */
    int first_x;                /* what is in the line begins here, */
    int above, below;           /* and takes so much */
    int bend_above, bend_below;
    int has_control;
};

static inline unsigned char *contents_at(const struct page *p, int place)
{
    return p->contents[place >> PIECE_BITS] + (place & (PIECE_SIZE - 1));
}

static inline struct line *line_at(const struct page *p, int i)
{
    return &p->lines[i >> LINE_BITS][i & ((1 << LINE_BITS) - 1)];
}

/* The words for a box are like a link (its number + 1) that doesn't lead
 * anywhere: this is the control that a click there ticks, or -1. */
static inline int box_of(const struct page *p, int link)
{
    return link && p->links[link - 1] < 0 ? ~p->links[link - 1] : -1;
}

static inline int is_link(const struct page *p, int link)
{
    return link && p->links[link - 1] >= 0;
}

static inline int is_blank(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

/* Does this leave any dot on the screen? */
static inline int is_seen_letter(unsigned c)
{
    return c > ' ' && c != 0xA0;
}

static inline int is_letter(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static inline int is_digit(int c)
{
    return c >= '0' && c <= '9';
}

/* The next letter in the source, or in an attribute, with "&eacute;" for one.
 * Returns how many bytes it takes. ENTITY bytes are always enough to know. */
#define ENTITY 16
int next_letter(const char *s, int n, int windows, unsigned *c);
/* What the fonts can show of it, or 0 for nothing. All spaces where a line can
 * be bent are the same, but for tabs and line ends. */
unsigned plain_letter(unsigned c);

/* With the free dot at its right. */
int letter_width(int style, unsigned c);

/* A few lines more. */
void start_lines(struct page *p);
void make_lines(struct page *p);
/* From this line on there is only one that says that the rest isn't shown. */
void cut_contents(struct page *p, const struct line *l);

#endif
