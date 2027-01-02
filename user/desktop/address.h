#ifndef DESKTOP_ADDRESS_H
#define DESKTOP_ADDRESS_H

#include "../http.h"
#include "disk.h"
#include "html.h"

/*
 * Addresses of pages, as Web shows them: "http://example.com/a?b#there", the
 * same with https, or "/web/page.html#there" for a file on the disk. All of
 * them have less than LINK_SIZE bytes.
 */
_Static_assert(LINK_SIZE == URL_MAX, "html.h doesn't know http.h");

int length_until(const char *s, const char *marks);

/* What a link in the page `base` leads to. 0 if that is nothing for Web, or if
 * it is too long. In a page from the network, a / isn't that of the disk. If
 * there can't be such a computer, the answer is an address nevertheless, and
 * http_open says what is wrong with it. */
int join_address(char to[LINK_SIZE], const char *base, const char *link);
/* What somebody has typed, without spaces around it: "example.com" and
 * "http:/example.com" are "http://example.com/", and what is nothing for Web
 * stays as it is. 0 if there is nothing. */
int typed_address(char to[LINK_SIZE], char *text);
/* The same page, perhaps at another place in it. */
int same_page(const char *a, const char *b);

/* The text that this part of an address stands for: "red fish" for
 * "red%20fish". */
void decode(char to[LINK_SIZE], const char *coded);
/* The file that an address is about, and the other way round: a name can have
 * a # in it. 0 if that is too long. */
int path_of(char path[PATH_SIZE], const char *address);
void address_of(char address[LINK_SIZE], const char *path);
/* What to call something from there, if it has no better name: the last name in
 * the address, or that of the computer. A file can be called so: what OctoOS
 * doesn't have in names is left out, or replaced. */
void name_in(char name[NAME_SIZE], const char *address);
/* The same for something that has a title. */
void name_for(char name[NAME_SIZE], const char *title);

/* The next part of a text as HTML has it, such as "&lt;", and how long that is;
 * the text begins after it then. Null at the end. */
const char *next_escaped(const char **text, int *n);

/* Add a link to the start page, and say so, or why not. */
#define START "/web/start.html"
void keep_page(const char *title, const char *address);

#endif
