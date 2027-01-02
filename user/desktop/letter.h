#ifndef DESKTOP_LETTER_H
#define DESKTOP_LETTER_H

/* Letters and words, for files that may know nothing of windows or the disk. */

/* The next letter in the source of a page, or in an attribute, with "&eacute;"
 * for one. Returns how many bytes it takes. What isn't UTF-8 is taken for
 * windows-1252, and with `windows` everything is. ENTITY bytes are always
 * enough to know. */
#define ENTITY 16
int next_letter(const char *s, int n, int windows, unsigned *c);

/* Less than 0, 0 or more, for sorting. Small and capital letters are the
 * same, as they are for the kernel. */
int compare(const char *a, const char *b);
int begins_with(const char *s, const char *start);

#endif
