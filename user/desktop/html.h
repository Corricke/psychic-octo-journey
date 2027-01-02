#ifndef DESKTOP_HTML_H
#define DESKTOP_HTML_H

#include "draw.h"

/*
 * A page: from its source in HTML to what a window shows of it. This knows
 * nothing of windows, files or the network, and it trusts nothing that is in
 * the source.
 *
 * The source comes in pieces of any size, at any time. html_work does a little
 * with it at each call, for a millisecond or so: first it makes contents out of
 * all of the source, then it breaks these into lines for the width of a
 * window. From then on there is something to be seen, long before the last
 * line is done.
 *
 * A place is a number of bytes from the beginning of the contents. It stays the
 * same when the width changes.
 *
 * Of a picture it only knows how much room it takes. images.c brings the rest.
 */

struct page;

#define SOURCE_MOST (1024 * 1024)       /* bytes. What is after them is left
                                         * out, and the page says so */
#define LINK_SIZE   2048                /* of a link's address, with its NUL */

/* Null if there isn't enough memory. The source needn't be HTML: a text is
 * shown as it is, in the terminal's font, and there can be a page with nothing
 * else than a picture. */
enum source { SOURCE_HTML, SOURCE_TEXT, SOURCE_PICTURE };
#define PICTURE_MOST (2 * 1024 * 1024)  /* bytes, for the last one */
struct page *html_new(enum source kind);
void html_free(struct page *p);

/* What the server says about the letters: "iso-8859-1". That counts more than
 * what is in the page. */
void html_charset(struct page *p, const char *name);
/* How large the source is said to be. That saves memory, and is all that is
 * done with it. */
void html_size(struct page *p, unsigned size);
/* The next piece of the source. Returns 0 if there is no room for more. */
int html_add(struct page *p, const char *bytes, int n);
/* There are no more of them. The page has to say so at its end if something is
 * missing, such as "The connection has ended too early.", or else that is
 * null. */
void html_end(struct page *p, const char *missing);
/* So many dots wide, with its margins: before html_work, and when that
 * changes. Then all is broken into lines once more. */
void html_width(struct page *p, int width);

enum page_state {
    HTML_FAILED,                /* there isn't enough memory for it */
    HTML_WAITS,                 /* for more of the source */
    HTML_WORKS,                 /* call html_work again */
    HTML_READY
};
enum page_state html_work(struct page *p);
/* There wasn't enough memory for all of its lines: it ends before them, and
 * says so. */
int html_is_short(const struct page *p);

/* Pictures have another size now than in the lines that are there: with
 * html_again all of them are made once more, by html_work. Until they are all
 * done and html_replace takes them, the old ones stay, unless there isn't
 * enough memory for both. */
int html_is_changed(const struct page *p);
void html_again(struct page *p);
int html_has_old(const struct page *p);
void html_replace(struct page *p);

/* All that has come so far, and at the end whether that is the whole page. */
const char *html_source(const struct page *p, int *size);
int html_is_whole(const struct page *p);
/* Without a title it is "". So is the base if there is none: the address that
 * all links begin at, instead of the page's own one. */
const char *html_title(const struct page *p);
const char *html_base(const struct page *p);

/* ---- what is where ------------------------------------------------------ */

/* The lines that are done are so high together: 0 as long as the source hasn't
 * been read to its end. */
int html_height(const struct page *p);
/* The first place in the line at this height, and where the line with a place
 * begins and ends: -1 if that isn't done yet. */
int html_place(const struct page *p, int y);
int html_top_of(const struct page *p, int place);
int html_end_of(const struct page *p, int place);
/* The foot of its letters. */
int html_foot_of(const struct page *p, int place);
/* What somebody reads who looks at these lines: the first one with a letter
 * that begins between two heights, or else, without is_text, the one at y. */
int html_text_at(const struct page *p, int y, int bottom, int *is_text);
/* The place that a link with #name leads to, or -1. */
int html_name(const struct page *p, const char *name);

struct spot {
    int place;                  /* the closest one between two letters */
    int link;                   /* what is at this very dot, or -1 */
    int control;                /* also for the words beside a box to tick */
    int image;                  /* also if that isn't there, or is a link */
};
struct spot html_look(const struct page *p, int x, int y);

/* Where a link leads, as it is written in the page. */
const char *html_link(const struct page *p, int link);
/* The same for the file of a picture. */
const char *html_image(const struct page *p, int image);

/* The text between two places. With `to` null it only says how long that
 * is. */
int html_copy(const struct page *p, int from, int to, char *text);
/* If there is nothing else between them than a picture, its dots, or null. */
const struct bitmap *html_picture(const struct page *p, int from, int to);
/* All places are from 0 to this one. */
int html_last(const struct page *p);
/* The first place from *from on where a word is, in the text as it is shown:
 * see find.h. Returns 0 if there is none, or 1 with both its ends. */
int html_find(const struct page *p, const char *word, int *from, int *to);
/* The next link behind *to, and both ends of its words. -1 if there is none. */
int html_next_link(const struct page *p, int *from, int *to);
/* The word that is there. */
void html_word(const struct page *p, int place, int *from, int *to);

/* What isn't as usual when it is drawn. */
struct marks {
    int from, to;               /* these places are selected */
    int link;                   /* the button is held on this one, or -1 */
    int control;                /* somebody types in this one: then only its
                                 * frame is drawn here. Or -1 */
    /* If it isn't null, this is called for each link that is drawn, in each
     * line. */
    void (*at_link)(int link, const struct rect *r);
};
/* What lies between two heights, at the origin. */
void html_draw(const struct page *p, int top, int bottom,
               const struct marks *m);
/* Raised and lowered letters reach so far into the lines beside them. */
#define OVER 2
/* On paper, a page is so high and begins with the first line that has something
 * in it, from this height on: -1 if there is none. It ends before the next line
 * that it hasn't room for. Only one that is higher than a page goes on on the
 * next one. */
int html_page_start(const struct page *p, int y);
int html_page_end(const struct page *p, int start, int h);

/* ---- forms -------------------------------------------------------------- */

struct control {
    enum { FIELD, BUTTON, BOX, CHOICE, PICK, HIDDEN } kind;
    int form;                   /* -1: it is in none */
    int on;                     /* the tick of a BOX, or of one CHOICE among
                                 * those with the same name */
    int name;                   /* for html.c */
    char *value;
    int first, items;           /* of a PICK: a list to choose from */
    int many;                   /* more than one of them */
    int grey;                   /* it can't be used */
    int at;                     /* its place, or -1 if it has none */
};
/* Null if there aren't so many. */
const struct control *html_control(const struct page *p, int i);
/* Where it is, with its frame. No width: it can't be seen. */
struct rect html_rect(const struct page *p, int control);
/* What has been typed in a field. 0 if there isn't enough memory. */
int html_type(struct page *p, int control, const char *text);
/* A click on a BOX or a CHOICE. */
void html_tick(struct page *p, int control);
/* What a PICK has in its list, and choosing that. If there can be many of them,
 * it is one more or one less. */
enum {
    ITEM_ON = 1,
    ITEM_GREY = 2,              /* it can't be chosen, */
    ITEM_TITLE = 4              /* and this is only a name for what follows */
};
const char *html_item(const struct page *p, int control, int i, int *state);
void html_pick(struct page *p, int control, int i);
/* What to load when this button is pressed, or Enter in this field: the
 * address in the form, relative to the page, and what is typed in it, as
 * "find?words=red+fish". 0 if that is too long, and -1 if the form wants to
 * send it with POST or has a password, or if there is no form. */
int html_query(const struct page *p, int control, char to[LINK_SIZE]);

#endif
