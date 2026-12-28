#ifndef FATNAME_H
#define FATNAME_H

#include <stdint.h>

/*
 * File names on a FAT disk. Every file has a short name: 8 characters and
 * an extension of 3, in capitals, with two bits to say that either should
 * be shown in small letters. If that isn't what the file is called, its
 * directory entry comes after others that hold parts of the long name,
 * 13 characters each and the end of the name first. The short name is then
 * something like LONGNA~1.TXT, by which the file can be found as well.
 */

#define NAME_LEN   255          /* the longest name FAT allows */
#define PART_CHARS 13
#define MAX_PARTS  20

#define ATTR_RDONLY 0x01
#define ATTR_VOLUME 0x08
#define ATTR_DIR    0x10
#define ATTR_LFN    0x0F        /* a part of a long name... */
#define ATTR_MASK   0x3F        /* ...if these bits are just that */

#define SMALL_BASE  0x08        /* in small */
#define SMALL_EXT   0x10

struct dirent {
    uint8_t  name[11];          /* the short name, without the dot */
    uint8_t  attr;
    uint8_t  small;             /* what to show in small letters */
    uint8_t  ctime_10ms;
    uint16_t ctime;
    uint16_t cdate;
    uint16_t adate;
    uint16_t cluster_hi;
    uint16_t mtime;
    uint16_t mdate;
    uint16_t cluster_lo;
    uint32_t size;
} __attribute__((packed));

/* A name as long ones are on the disk, in 16-bit characters. */
struct name {
    int len;
    uint16_t text[MAX_PARTS * PART_CHARS];
};

/* Fails if the text is longer than a name can be. */
int name_set(struct name *n, const char *text, uint32_t len);

/* May a new file be called this? */
int name_ok(const struct name *n);
int name_is_dots(const struct name *n);         /* "." or ".." */
/* Without regard to the case of ASCII letters. */
int name_equal(const struct name *a, const struct name *b);
int name_equal_text(const struct name *n, const char *text);

/* What a file is called here: by its long name if that can be typed, else
 * by the short one. out has room for NAME_LEN + 1, or for SHORT_SHOWN. */
#define SHORT_SHOWN 36
void name_show(const struct name *long_name, const struct dirent *d,
               char *out);
void short_show(const struct dirent *d, char *out);

/* Turn a name into a short one, if it has that form. Returns whether it
 * has; *exact says whether that shows it just as it was. */
int short_from_name(const struct name *n, struct dirent *d, int *exact);
/* The number-th short name to try for a long one, LONGNA~1.TXT. And what
 * the number was, 0 if d has no such name. */
void alias_make(const struct name *n, uint32_t number, struct dirent *d);
uint32_t alias_number(const struct dirent *d);
#define MAX_ALIAS 999999

/* How many entries a long name takes, and the one that goes i entries
 * before the file's own. */
int parts_needed(const struct name *n);
void part_make(const struct name *n, int i, const struct dirent *file,
               struct dirent *part);

/* Collects the parts of a long name on the way to the file's entry. */
struct part_reader {
    int next;                   /* the part to come, 0 after the last */
    int bad;
    uint8_t sum;                /* of the short name it belongs to */
};

void parts_begin(struct part_reader *r);
void parts_add(struct part_reader *r, const struct dirent *part,
               struct name *n);
/* The file's entry has come: n->len is 0 if it has no good long name. */
void parts_end(struct part_reader *r, const struct dirent *file,
               struct name *n);

#endif
