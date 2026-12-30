#include "inside.h"

/* ---- memory ------------------------------------------------------------- */

/* All blocks hang together, so that they can be given back without looking
 * for them in the program. */
struct block {
    struct block *next, *before;
    size_t size, unused;        /* 16 bytes, so that a double fits behind */
};

void *take_memory(struct basic *b, size_t size)
{
    struct block *new = 0;
    if (size <= b->host.memory &&
        b->used + size + sizeof(*new) <= b->host.memory)
        new = malloc(size + sizeof(*new));
    if (!new)
        return 0;
    new->size = size + sizeof(*new);
    new->next = 0;
    new->before = b->last;
    if (b->last)
        b->last->next = new;
    else
        b->first = new;
    b->last = new;
    b->used += new->size;
    return new + 1;
}

void give_memory(struct basic *b, void *p)
{
    if (!p)
        return;
    struct block *old = (struct block *)p - 1;
    if (old->before)
        old->before->next = old->next;
    else
        b->first = old->next;
    if (old->next)
        old->next->before = old->before;
    else
        b->last = old->before;
    b->used -= old->size;
    free(old);
}

/* The oldest first: free() takes longest for what lies behind all others. */
void give_all_memory(struct basic *b)
{
    while (b->first)
        give_memory(b, b->first + 1);
}

int grow_list(struct basic *b, void *list, int *room, int count, size_t each)
{
    void *old, *new;
    if (count < *room)
        return 1;
    int more = count < 8 ? 8 : count * 2;
    memcpy(&old, list, sizeof(old));
    new = take_memory(b, (size_t)more * each);
    if (!new) {                 /* not so many, perhaps? */
        more = count + 8;
        new = take_memory(b, (size_t)more * each);
    }
    if (!new)
        return memory_is_full(b);
    if (old)
        memcpy(new, old, (size_t)count * each);
    give_memory(b, old);
    memcpy(list, &new, sizeof(new));
    *room = more;
    return 1;
}

/* ---- texts -------------------------------------------------------------- */

/*
 * Small texts come and go all the time, and malloc looks at each block that
 * there is. So they lie in pages, each for texts of one size. A page without
 * any goes back, except for the last one of its size.
 */
#define PAGE 2048

static const short sizes[] = { 24, 32, 48, 64, 96, 128, 192, 256 };
#define SIZES ((int)(sizeof(sizes) / sizeof(sizes[0])))

struct page {
    struct page *next, *before; /* of those with room, of this size */
    void *free;                 /* each free place has the next one in it */
    int used, size;             /* which of `sizes` */
};

static void add_page(struct basic *b, struct page *p)
{
    p->before = 0;
    p->next = b->pages[p->size];
    if (p->next)
        p->next->before = p;
    b->pages[p->size] = p;
}

static void remove_page(struct basic *b, struct page *p)
{
    if (p->before)
        p->before->next = p->next;
    else
        b->pages[p->size] = p->next;
    if (p->next)
        p->next->before = p->before;
}

static struct page *new_page(struct basic *b, int size)
{
    struct page *p = take_memory(b, PAGE);
    if (!p)
        return 0;
    p->free = 0;
    p->used = 0;
    p->size = size;
    size_t first = (sizeof(*p) + 7) & ~(size_t)7;
    for (size_t at = first; at + (size_t)sizes[size] <= PAGE;
         at += (size_t)sizes[size]) {
        void **place = (void **)(void *)((char *)p + at);
        *place = p->free;
        p->free = place;
    }
    add_page(b, p);
    return p;
}

struct text *new_text(struct basic *b, int bytes)
{
    size_t size = sizeof(struct text) + (size_t)bytes + 1;
    struct text *t;
    struct page *p = 0;
    int i = 0;
    while (i < SIZES && size > (size_t)sizes[i])
        i++;
    if (i < SIZES) {
        p = b->pages[i];
        if (!p)
            p = new_page(b, i);
        t = p ? p->free : 0;
        if (t) {
            memcpy(&p->free, t, sizeof(p->free));
            p->used++;
            if (!p->free)
                remove_page(b, p);
        }
    } else {
        t = take_memory(b, size);
    }
    if (!t) {
        memory_is_full(b);
        return 0;
    }
    t->page = p;
    t->refs = 1;
    t->bytes = t->chars = bytes;
    t->s[bytes] = '\0';
    return t;
}

void release_text(struct basic *b, struct text *t)
{
    if (!t || --t->refs)
        return;
    struct page *p = t->page;
    if (!p) {
        give_memory(b, t);
        return;
    }
    int was_full = !p->free;
    memcpy(t, &p->free, sizeof(p->free));
    p->free = t;
    if (was_full)
        add_page(b, p);
    if (--p->used == 0 && (p->next || p->before)) {
        remove_page(b, p);
        give_memory(b, p);
    }
}

int is_first_byte(char c)
{
    return (c & 0xC0) != 0x80;
}

struct text *set_chars(struct text *t)
{
    int n = 0;
    for (int i = 0; i < t->bytes; i++)
        n += is_first_byte(t->s[i]);
    t->chars = n;
    return t;
}

struct text *text_of(struct basic *b, const char *s, int bytes)
{
    struct text *t;
    int c = bytes == 1 ? (unsigned char)*s : 128;
    if (!bytes)
        return 0;
    if (c < 128 && b->letters[c])
        return hold(b->letters[c]);
    t = new_text(b, bytes);
    if (!t)
        return 0;
    memcpy(t->s, s, (size_t)bytes);
    if (c < 128)                /* once more for next time */
        b->letters[c] = hold(t);
    return set_chars(t);
}

int byte_of_char(const struct text *t, int n)
{
    int at = 0;
    if (n >= chars_of(t))
        return bytes_of(t);
    if (t->bytes == t->chars)
        return n;
    for (n++; at < t->bytes; at++)
        if (is_first_byte(t->s[at]) && !--n)
            break;
    return at;
}
