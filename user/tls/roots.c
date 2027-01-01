#include "../lib.h"
#include "roots.h"

/* The certificates are text (PEM): lines of base64 between two that say where
 * it begins and ends, and anything at all around them. */
static const char begins[] = "-----BEGIN CERTIFICATE-----";
static const char ends[] = "-----END CERTIFICATE-----";

/* Where each is in the file. Mozilla has 113. */
#define PLACES 250
static struct {
    unsigned name;              /* a sum of its owner's name */
    unsigned at;
} places[PLACES];
static int count;
static int known;               /* all of them, */
static const void *found_by;    /* and who has just read the file for that */

/* The last one that was needed. Most connections of a program are to a few
 * sites, and it takes 25 ms in QEMU to read the file again. */
#define LAST_MAX 2048
static unsigned char last[LAST_MAX];
static int last_size, last_place;

#define CERTIFICATE_MAX 8192    /* bytes; the largest root has 2007 */

/* The file while it is read. */
static struct reading {
    const void *who;
    unsigned since;             /* his last step */
    int fd;
    unsigned at;                /* bytes of it before text[pos] */
    int pos, len;
    int inside;                 /* a certificate, */
    unsigned from;              /* that begins there */
    int size;                   /* bytes of it */
    unsigned bits;              /* and what isn't a whole byte yet */
    int bit_count;
    int n;                      /* letters of the line, also those that don't
                                 * fit */
    char line[80];
    char text[4096];
    unsigned char bytes[CERTIFICATE_MAX];
} *reading;

static const char *error = "";
static const char is_missing[] = "OctoOS can't check its certificate without "
                                 "the file " ROOTS_FILE;
static const char is_shut[] = "OctoOS can't check its certificate, as the file "
                              ROOTS_FILE " can't be read";
static const char is_broken[] = "OctoOS can't check its certificate, as the "
                                "file " ROOTS_FILE " is broken";
static const char no_memory[] = "there isn't enough memory to check its "
                                "certificate";

const char *roots_error(void)
{
    return error;
}

static void stop(void)
{
    if (reading) {
        close(reading->fd);
        free(reading);
    }
    reading = 0;
}

void roots_leave(const void *who)
{
    if (reading && reading->who == who)
        stop();
    if (found_by == who)
        found_by = 0;
}

/* Nothing that was found out counts any more. */
static int fail(const char *why)
{
    stop();
    count = known = last_size = 0;
    error = why;
    return why == no_memory ? ROOTS_NO_MEMORY : -1;
}

static int start(const void *who)
{
    int fd = open(ROOTS_FILE, O_TRY);
    if (fd < 0)
        return fail(fd == E_MISSING ? is_missing : is_shut);
    reading = malloc(sizeof(*reading));
    if (!reading) {
        close(fd);
        return fail(no_memory);
    }
    memset(reading, 0, offsetof(struct reading, line));
    reading->who = who;
    reading->since = ticks();
    reading->fd = fd;
    if (!known)
        count = 0;              /* somebody may have given up before the end */
    return 0;
}

static int base64_digit(char c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' :
           c >= 'a' && c <= 'z' ? c - 'a' + 26 :
           c >= '0' && c <= '9' ? c - '0' + 52 :
           c == '+' ? 62 : c == '/' ? 63 : -1;
}

/* A line inside a certificate. */
static int decode(struct reading *r)
{
    for (int i = 0; i < r->n; i++) {
        int digit = base64_digit(r->line[i]);
        if (digit < 0) {        /* the end is filled up with = */
            while (i < r->n && r->line[i] == '=')
                i++;
            return i == r->n;
        }
        r->bits = r->bits << 6 | (unsigned)digit;
        r->bit_count += 6;
        if (r->bit_count >= 8) {
            if (r->size == CERTIFICATE_MAX)
                return 0;
            r->bit_count -= 8;
            r->bytes[r->size++] = (unsigned char)(r->bits >> r->bit_count);
        }
    }
    return 1;
}

/* Read on until a certificate ends (1), or for as long as one call may take
 * (CRYPTO_BUSY). 0 at the end of the file, -1 if it is broken. */
static int read_on(struct reading *r)
{
    if (r->pos == r->len) {
        r->pos = 0;
        r->len = read(r->fd, r->text, sizeof(r->text));
        if (!r->len && r->n) {
            r->text[0] = '\n';  /* the last line has none */
            r->len = 1;
        }
        if (r->len <= 0) {
            int bad = r->len < 0 || r->inside;
            r->len = 0;
            return bad ? -1 : 0;
        }
    }
    while (r->pos < r->len) {
        char c = r->text[r->pos++];
        r->at++;
        if (c != '\n') {
            if (r->n < (int)sizeof(r->line) - 1)
                r->line[r->n] = c;
            r->n++;
            continue;
        }
        int n = r->n, whole = n < (int)sizeof(r->line);
        if (whole && n && r->line[n - 1] == '\r')
            r->n--;
        r->line[whole ? r->n : 0] = '\0';
        if (strcmp(r->line, begins) == 0) {
            if (r->inside)
                return -1;
            r->inside = 1;
            r->from = r->at - (unsigned)n - 1;
            r->size = r->bit_count = 0;
        } else if (r->inside && strcmp(r->line, ends) == 0) {
            r->inside = r->n = 0;
            return 1;
        } else if (r->inside && (!whole || !decode(r))) {
            return -1;
        }
        r->n = 0;
    }
    return CRYPTO_BUSY;
}

static unsigned sum_of(const struct bytes *name)
{
    unsigned sum = 0x811C9DC5;
    for (size_t i = 0; i < name->size; i++)
        sum = (sum ^ name->at[i]) * 0x01000193;
    return sum;
}

/* Take the next certificate down. */
static int index_step(void)
{
    struct reading *r = reading;
    struct certificate c;
    int got = read_on(r);
    if (got == CRYPTO_BUSY)
        return CRYPTO_BUSY;
    if (got < 0 || (!got && !count) || (got && count == PLACES) ||
        (got && !certificate_read(&c, r->bytes, (size_t)r->size)))
        return fail(is_broken);
    if (!got) {
        known = 1;
        found_by = r->who;
        stop();
        return CRYPTO_BUSY;
    }
    places[count].name = sum_of(&c.subject);
    places[count++].at = r->from;
    return CRYPTO_BUSY;
}

/* Go to the one that begins there, and read it. */
static int load_step(unsigned from)
{
    struct reading *r = reading;
    if (r->at + (unsigned)(r->len - r->pos) <= from) {
        r->at += (unsigned)(r->len - r->pos);
        r->pos = 0;
        r->len = read(r->fd, r->text, sizeof(r->text));
        return r->len > 0 ? CRYPTO_BUSY : -1;
    }
    if (r->at < from) {
        r->pos += (int)(from - r->at);
        r->at = from;
    }
    int got = read_on(r);
    return !got || (got == 1 && r->from != from) ? -1 : got;
}

/* Give the certificate away, if it is the one with this name. */
static int hand_over(const unsigned char *from, size_t size,
                     const struct bytes *name, struct certificate *c,
                     unsigned char **bytes)
{
    *bytes = malloc(size);
    if (!*bytes)
        return fail(no_memory);
    memcpy(*bytes, from, size);
    if (certificate_read(c, *bytes, size) && bytes_equal(&c->subject, name))
        return 1;
    free(*bytes);               /* only the same sum */
    *bytes = 0;
    return CRYPTO_BUSY;
}

int roots_find(const void *who, const struct bytes *name, int *from,
               struct certificate *c, unsigned char **bytes)
{
    unsigned sum = sum_of(name);
    if (known) {
        while (*from < count && places[*from].name != sum)
            ++*from;
        if (*from == count)
            return 0;
        if (last_size && last_place == *from) {
            ++*from;
            return hand_over(last, (size_t)last_size, name, c, bytes);
        }
    }
    if (reading && reading->who != who) {
        /* He may have other things to do, such as waiting for somebody. */
        if (ticks() - reading->since < SECOND)
            return CRYPTO_BUSY;
        stop();
    }
    if (!reading) {
        int rc = start(who);
        return rc < 0 ? rc : CRYPTO_BUSY;
    }
    reading->since = ticks();
    if (!known)
        return index_step();

    int got = load_step(places[*from].at);
    if (got == CRYPTO_BUSY)
        return CRYPTO_BUSY;
    if (got < 0) {
        int rc = fail(is_broken);
        if (found_by == who)
            return rc;
        *from = 0;              /* it isn't the file that it was: read all of */
        return CRYPTO_BUSY;     /* it again */
    }
    got = hand_over(reading->bytes, (size_t)reading->size, name, c, bytes);
    if (got < 0)
        return got;
    if (reading->size <= LAST_MAX) {
        last_size = reading->size;
        last_place = *from;
        memcpy(last, reading->bytes, (size_t)last_size);
    }
    stop();
    ++*from;
    return got;
}
