#include "address.h"
#include "images.h"
#include "page.h"
#include "../picture/picture.h"

/* The way of a picture: a file that nobody has asked for, one that comes, one
 * whose bytes are here, and dots in the page. See images.h. */

#define PIECE     4096          /* bytes that are read at a time */
#define FIRST     8192          /* room for the beginning of a file, */
#define ENOUGH    65536         /* and so much of it any file gets, */
#define LARGE     (256 * 1024)  /* but no more if the others have so much */
#define KEPT_MOST (1024 * 1024) /* bytes, for all pages together */
#define GREETING  65536         /* what one with https may need until it comes */
#define LATER     2             /* ticks: then more may have come */
#define SOON      (10 * SECOND) /* what happens later has other reasons */

static unsigned smaller(unsigned a, unsigned b)
{
    return a < b ? a : b;
}

static struct images *all;      /* those of all pages */
static unsigned looks;          /* a number for each look at one of them */
static unsigned budget;         /* how much may be kept */
int images_stay;

/* One is read at a time, as that can take much memory. */
static struct {
    struct picture_reader *reader;      /* or null */
    struct images *of;
    int image, w, h;            /* this one, in this size */
    int works;                  /* it does so just now */
} reading;

/* This one that comes needs memory just now, or it is null; and whether it can
 * wait for that. */
static struct coming *growing;
static int can_wait;

/* ---- memory ------------------------------------------------------------- */

/* Something that is kept though it isn't needed now: a file, or the dots of a
 * picture. */
struct spare {
    const struct images *m;     /* it is one of these, */
    int next;                   /* and the next one has this number */
    struct file *file;          /* it, or null */
    struct image *image;        /* the same */
    unsigned size, seen;
};

/* Find the next file, or with `dots` the next picture. 0 after the last. */
static int next_spare(struct spare *s, int dots)
{
    for (; s->m; s->m = s->m->next, s->next = 0) {
        const struct page *p = s->m->page;
        int count = dots ? p->image_list.count : p->file_list.count;
        while (s->next < count && !p->is_picture) {
            int i = s->next++, needed;
            s->file = dots ? 0 : &p->files[i];
            s->image = dots ? &p->images[i] : 0;
            if (dots) {
                const struct bitmap *b = &s->image->dots;
                s->size = b->words ? (unsigned)(b->h * WORDS(b->w)) * 4 : 0;
                s->seen = s->image->seen;
                needed = s->seen == s->m->seen;
            } else {
                s->size = s->file->bytes ? (unsigned)s->file->size : 0;
                s->seen = s->file->seen;
                needed = s->file->needed == s->m->seen ||
                         (reading.of == s->m &&
                          p->images[reading.image].file == i);
            }
            if (s->size && !needed)
                return 1;
        }
    }
    return 0;
}

static unsigned kept(void)
{
    unsigned sum = 0;
    for (int dots = 0; dots < 2; dots++)
        for (struct spare s = { .m = all }; next_spare(&s, dots); )
            sum += s.size;
    return sum;
}

/* Give back some of that, which is half of the time since the oldest was seen:
 * files, or if there are none, dots. 0 if there is nothing. */
static int make_room(void)
{
    for (int dots = 0; dots < 2; dots++) {
        unsigned first = looks;
        int any = 0;
        for (struct spare s = { .m = all }; next_spare(&s, dots); any = 1)
            first = smaller(first, s.seen);
        for (struct spare s = { .m = all }; any && next_spare(&s, dots); ) {
            if (s.seen > first + (looks - first) / 2)
                continue;
            if (dots) {
                free(s.image->dots.words);
                s.image->dots.words = 0;
            } else {
                free(s.file->bytes);
                s.file->bytes = 0;
            }
        }
        if (any)
            return 1;
    }
    return 0;
}

static void end_coming(struct images *m, struct coming *c)
{
    if (c->file < 0)
        return;
    http_close(c->http);
    if (c->fd >= 0)
        close(c->fd);
    free(c->bytes);
    m->page->files[c->file].coming = 0;
    *c = (struct coming){ .file = -1, .fd = -1 };
    m->look = 1;
}

static void end_reading(void)
{
    if (reading.of)
        reading.of->look = 1;
    picture_end(reading.reader);
    reading.reader = 0;
    reading.of = 0;
}

/* Somebody needs so much memory, perhaps in another window. What isn't here yet
 * can come once more, and what is being read can be read again. But who has got
 * all of that, and it wasn't enough, doesn't get it again and again: a program
 * in BASIC can wait for memory, and no picture would ever come. */
static int give_back(size_t size)
{
    static size_t in_vain;
    static unsigned since;
    struct images *of = 0;
    struct coming *most = 0;
    if (make_room())
        return 1;
    if (growing && can_wait)
        return 0;
    if (!growing && in_vain && size >= in_vain && ticks() - since < SOON) {
        since = ticks();
        return 0;
    }
    for (struct images *m = all; m; m = m->next)
        for (int i = 0; i < AT_ONCE; i++) {
            struct coming *c = &m->coming[i];
            if (c->room > (most ? most->room : 0) && c != growing) {
                most = c;
                of = m;
            }
        }
    if (most) {
        of->modest = 1;
        end_coming(of, most);
        return 1;
    }
    if (reading.reader && !reading.works) {
        end_reading();
        return 1;
    }
    if (!growing) {
        in_vain = size;
        since = ticks();
    }
    return 0;
}

/* ---- what is known about a file ----------------------------------------- */

/* Do the lines have to be made again for what is known now? */
static void compare_boxes(struct page *p, int file)
{
    for (int i = 0; i < p->image_list.count; i++) {
        struct image now = p->images[i];
        const struct image *was = &p->images[i];
        if (now.file != file)
            continue;
        fit_image(p, &now, p->making);
        p->changed |= now.box[p->making].w != was->box[p->making].w ||
                      now.box[p->making].h != was->box[p->making].h;
    }
}

static void lose(struct images *m, int file, const char *problem)
{
    struct page *p = m->page;
    if (!p->is_picture) {               /* there it can still be saved */
        free(p->files[file].bytes);
        p->files[file].bytes = 0;
    }
    p->files[file].lost = 1;
    m->problem = problem;
    compare_boxes(p, file);
}

/* ---- what comes --------------------------------------------------------- */

static int count_coming(const struct images *m)
{
    int n = 0;
    for (int i = 0; i < AT_ONCE; i++)
        n += m->coming[i].file >= 0;
    return n;
}

/* Is there one that wants to be read, and does so soon? */
static int asks(const struct images *m)
{
    return m->asked && ticks() - m->asked < 5 * LATER;
}

/* Is there something else that goes on, and has more memory for this one when
 * it is done? And how much have all the others that come, or are here to be
 * read? */
static int others_go_on(const struct coming *c, unsigned *room)
{
    int go_on = reading.reader != 0;
    *room = 0;
    for (const struct images *m = all; m; m = m->next) {
        const struct page *p = m->page;
        go_on |= asks(m);
        for (int i = 0; i < p->file_list.count && !p->is_picture; i++)
            if (p->files[i].bytes && p->files[i].needed == m->seen)
                *room += (unsigned)p->files[i].size;
        for (int i = 0; i < AT_ONCE; i++) {
            const struct coming *other = &m->coming[i];
            if (other != c && other->file >= 0) {
                go_on |= !other->waits;
                *room += (unsigned)other->room;
            }
        }
    }
    return go_on;
}

/* Open a connection. Null if there isn't enough memory. */
static struct http *connect(const struct images *m, const char *url)
{
    struct http *http = http_open(url);
    if (!http)
        return 0;
    if (m->encrypted)
        http_encrypt(http);
    if (starts(http_url(http), "https:")) {
        /* It is better to know that now than in the middle of it. */
        void *room = malloc(GREETING);
        free(room);
        if (!room) {
            http_close(http);
            return 0;
        }
    }
    http_accept(http, PICTURE_TYPES);
    return http;
}

/* Ask for a file. Returns 0 if that isn't possible now. The page may come from
 * somewhere else than its pictures, but one from the network gets nothing from
 * the disk: see join_address. */
static int begin_coming(struct images *m, struct coming *c, int file,
                        const char *base)
{
    static char url[LINK_SIZE], path[PATH_SIZE];
    static struct dir_entry entry;
    struct page *p = m->page;
    unsigned others;
    *c = (struct coming){ .file = file, .fd = -1, .alone = m->modest };
    p->files[file].coming = 1;
    if (!join_address(url, base, p->strings + p->files[file].address)) {
        url[0] = '\0';
    } else if (url[0] == '/') {
        if (path_of(path, url) && look_up(path, &entry)) {
            c->fd = open(path, O_TRY);
            c->length = entry.size;
        }
        forget();                       /* nobody has to hear why not */
    } else {
        int go_on = others_go_on(c, &others);
        growing = c;
        can_wait = go_on;
        c->http = connect(m, url);
        growing = 0;
        if (!c->http && go_on) {
            end_coming(m, c);
            return 0;
        }
    }
    if (!c->http && c->fd < 0) {
        lose(m, file, 0);
        end_coming(m, c);
    }
    return 1;
}

/* Null if there isn't enough memory: then it has what it had. */
static char *resize(struct coming *c, unsigned room, int modest)
{
    growing = c;
    can_wait = modest;
    char *new = realloc(c->bytes, room);
    growing = 0;
    return new;
}

/* Room for more of it. Returns 0 if it has to wait for that: then the others
 * have much already. Its connection stays, and one of them always goes on. */
static int grow(struct images *m, struct coming *c)
{
    const struct http_info *info = c->http ? http_info(c->http) : 0;
    unsigned length = info ? info->length : c->length, others;
    unsigned room = c->room ? (unsigned)c->room * 4 : FIRST;
    unsigned least = c->room ? (unsigned)c->room / 2 * 3 : FIRST;
    int go_on = others_go_on(c, &others);
    char *new = 0;
    /* A server can promise anything. It is believed when a quarter of that is
     * here. There is room for one byte more, to see the end. */
    if (length && length >= (unsigned)c->room &&
        (c->fd >= 0 || length / 4 <= (unsigned)c->size))
        room = least = length + 1;
    if (c->room < PICTURE_MOST) {
        room = smaller(room, PICTURE_MOST);
        least = smaller(least, PICTURE_MOST);
    }
    c->waits = go_on && room > ENOUGH && others > LARGE;
    if (!c->waits && room <= PICTURE_MOST) {
        new = resize(c, room, 1);
        if (!new)                       /* then only what has to be */
            new = resize(c, room = least, go_on);
        c->waits = !new && go_on;
    }
    if (new) {
        c->bytes = new;
        c->room = (int)room;
    } else if (c->waits) {
        c->waited = ticks() | 1;
    } else {                            /* it may have some if it is alone */
        if (c->alone || room > PICTURE_MOST)
            lose(m, c->file, 0);
        else
            m->modest = 1;
        end_coming(m, c);
    }
    return !c->waits;
}

/* The next bytes. Returns 0 if there are none yet. */
static int collect(struct images *m, struct coming *c)
{
    struct file *f = &m->page->files[c->file];
    if (c->size == c->room && !grow(m, c))
        return 0;
    if (c->file < 0)
        return 1;
    unsigned others;
    int n = min(c->room - c->size, PIECE), known = 0;
    int go_on = c->http && others_go_on(c, &others);
    growing = c;                        /* encryption needs memory, too */
    can_wait = go_on;
    n = c->http ? http_read(c->http, c->bytes + c->size, n)
                : read(c->fd, c->bytes + c->size, n);
    growing = 0;
    if (n == HTTP_LATER && c->http)     /* or it is busy with that */
        return http_wants(c->http) == HTTP_BUSY;
    if (n > 0) {
        c->size += n;
        const struct http_info *info = c->http ? http_info(c->http) : 0;
        if (!f->w)
            known = picture_size(c->bytes, c->size, &f->w, &f->h);
        if (known > 0)
            compare_boxes(m->page, c->file);
        if (known < 0 || (info && info->length > PICTURE_MOST)) {
            lose(m, c->file, 0);
            end_coming(m, c);
        }
        return 1;
    }
    /* If the connection has been cut, what there is can be shown. But it can
     * be that the server didn't want to wait for us: then it comes again. */
    forget();
    int poor = c->http && http_trouble(c->http) == TLS_NO_MEMORY;
    if (n < 0 && (poor ? go_on || !c->alone
                       : c->waited && ticks() - c->waited < SOON)) {
        m->modest |= poor;
        end_coming(m, c);
        return 1;
    }
    if (f->w) {
        /* No larger than it is: there can be hundreds of small ones. */
        char *less = resize(c, (unsigned)c->size, 1);
        f->bytes = less ? less : c->bytes;
        f->size = c->size;
        c->bytes = 0;
    } else {
        lose(m, c->file, 0);
    }
    end_coming(m, c);
    return 1;
}

/* ---- from the bytes to the dots ----------------------------------------- */

static void begin_reading(struct images *m, int i)
{
    const struct page *p = m->page;
    const struct image *image = &p->images[i];
    const struct file *f = &p->files[image->file];
    reading.of = m;
    reading.image = i;
    reading.w = image->box[p->making].w;
    reading.h = image->box[p->making].h;
    reading.works = 1;
    reading.reader = picture_begin(f->bytes, f->size, reading.w, reading.h);
    reading.works = 0;
    if (!reading.reader) {
        end_reading();
        lose(m, image->file, picture_no_memory);
    }
}

static int is_white(const struct bitmap *b)
{
    for (int i = 0; i < b->h * WORDS(b->w); i++)
        if (b->words[i])
            return 0;
    return 1;
}

static void read_on(struct images *m)
{
    struct page *p = m->page;
    struct image *image = &p->images[reading.image];
    struct file *f = &p->files[image->file];
    reading.works = 1;
    enum picture_state state = picture_work(reading.reader);
    reading.works = 0;
    if (state == PICTURE_BUSY)
        return;
    const char *problem = picture_problem(reading.reader);
    if (state == PICTURE_DONE) {
        free(image->dots.words);
        picture_take(reading.reader, &image->dots);
        m->arrived = 1;
        f->read = 1;
    }
    end_reading();
    if (state == PICTURE_FAILED) {
        lose(m, image->file, problem);
    } else if (!p->is_picture && is_white(&image->dots)) {
        /* White letters for a black page: their text says more. Or a dot that
         * only makes some room. */
        f->nothing = f->w <= 2 && f->h <= 2;
        lose(m, image->file, 0);
    }
}

/* ---- looking for something to do ---------------------------------------- */

/* What has been found. */
static struct {
    struct images *of;
    int image;                  /* to be read, or -1 */
    int files[AT_ONCE], count;  /* to be loaded */
} found;

static void look_at_image(int i)
{
    struct page *p = found.of->page;
    struct image *image = &p->images[i];
    struct file *f = &p->files[image->file];
    image->seen = f->seen = found.of->seen;
    if (!image->box[p->making].w && f->w)       /* it has none in this page */
        return;
    if (f->lost || f->nothing ||
        (image->dots.words && image->dots.w == image->box[p->making].w &&
         image->dots.h == image->box[p->making].h))
        return;
    f->needed = found.of->seen;
    if (f->bytes) {
        if (found.image < 0)
            found.image = i;
        return;
    }
    if (f->coming || found.count == AT_ONCE)
        return;
    for (int k = 0; k < found.count; k++)
        if (found.files[k] == image->file)
            return;
    found.files[found.count++] = image->file;
}

/* All pages take turns at that: next is the one that has waited for the longest
 * time, if it still does. */
static int is_its_turn(const struct images *m)
{
    for (const struct images *other = all; other; other = other->next)
        if (asks(other) && (int)(other->served - m->served) < 0)
            return 0;
    return 1;
}

/* Returns 1 if it has begun something. If there is something to do that isn't
 * possible now, it is looked at again soon. */
static int look(struct images *m, const char *base, int most)
{
    struct page *p = m->page;
    int room = m->modest ? 1 : AT_ONCE, begun = 0;
    m->look = 0;
    m->seen = ++looks;
    found.of = m;
    found.image = -1;
    found.count = 0;
    if (m->bottom == EACH_ONCE) {
        for (int i = 0; i < p->image_list.count; i++)
            if (!p->files[p->images[i].file].read)
                look_at_image(i);
    } else {
        each_image(p, m->top, m->bottom, look_at_image);
    }
    if (m->stopped || most == NOT_NOW) {        /* what is here can be read */
        m->look = !m->stopped;
        found.count = 0;
    }

    /* Nobody waits any more for what has been scrolled out of the window. */
    for (int i = 0, n = count_coming(m); i < AT_ONCE; i++) {
        struct coming *c = &m->coming[i];
        if (c->file >= 0 && p->files[c->file].seen != m->seen &&
            n + found.count > room)
            end_coming(m, c);
    }
    m->asked = 0;
    if (found.image >= 0 && !reading.reader && is_its_turn(m)) {
        m->served = looks;
        begin_reading(m, found.image);
        begun = 1;
    } else if (found.image >= 0 && reading.of != m) {
        m->asked = ticks() | 1;
    }
    room -= count_coming(m);
    m->wants = m->asked || min(found.count, room) > max(most, 0);
    m->look |= m->wants;
    for (int i = 0, k = 0; i < AT_ONCE && k < found.count; i++) {
        if (m->coming[i].file >= 0)
            continue;
        if (room-- <= 0 || most-- <= 0)
            break;
        begun |= begin_coming(m, &m->coming[i], found.files[k++], base);
    }
    while (!images_stay && kept() > budget && make_room())
        ;
    return begun;
}

/* ---- what others call --------------------------------------------------- */

void images_begin(struct images *m, struct page *p, int encrypted)
{
    struct machine now;
    memset(m, 0, sizeof(*m));
    for (int i = 0; i < AT_ONCE; i++)
        m->coming[i].file = m->coming[i].fd = -1;
    m->page = p;
    m->encrypted = encrypted;
    m->look = 1;
    m->next = all;
    all = m;
    out_of_memory = give_back;
    machine_info(&now);
    budget = (smaller(now.memory_for_programs, KEPT_MOST / 512) * 1024 +
              kept()) / 2;
    budget = smaller(budget, KEPT_MOST);
    if (p->is_picture && p->file_list.count && p->files[0].lost) {
        struct picture_reader *r = picture_begin(p->source, p->size, 1, 1);
        m->problem = r ? picture_problem(r) : picture_no_memory;
        picture_end(r);
    }
}

void images_end(struct images *m)
{
    struct images **at = &all;
    if (!m->page)
        return;
    images_pause(m, 1);
    while (*at != m)
        at = &(*at)->next;
    *at = m->next;
    m->page = 0;
}

void images_pause(struct images *m, int for_good)
{
    if (!m->page)
        return;
    for (int i = 0; i < AT_ONCE; i++)
        end_coming(m, &m->coming[i]);
    if (reading.of == m)
        end_reading();
    m->stopped |= for_good;
    m->asked = 0;
    m->wants = 0;
    m->look = 1;
}

int images_open(const struct images *m)
{
    return m->page ? count_coming(m) : 0;
}

int images_busy(const struct images *m)
{
    return images_open(m) ||
           (m->page && !m->stopped && (reading.of == m || m->wants));
}

int images_unread(const struct images *m)
{
    int n = 0;
    for (int i = 0; m->page && i < m->page->file_list.count; i++)
        n += !m->page->files[i].read && !m->page->files[i].lost;
    return n;
}

int images_give_way(struct images *m)
{
    for (int i = AT_ONCE - 1; i >= 0 && m->page; i--) {
        if (m->coming[i].file >= 0) {
            end_coming(m, &m->coming[i]);
            return 1;
        }
    }
    return 0;
}

unsigned images_work(struct images *m, const char *base, int top, int bottom,
                     int most)
{
    const struct page *p = m->page;
    unsigned next = FOREVER;
    if (!p)
        return FOREVER;
    if (reading.of == m &&
        (p->images[reading.image].box[p->making].w != reading.w ||
         p->images[reading.image].box[p->making].h != reading.h))
        end_reading();
    if (top != m->top || bottom != m->bottom || m->fitted != p->fitted)
        m->look = 1;
    m->top = top;
    m->bottom = bottom;
    m->fitted = p->fitted;

    /* One thing at a time, and all take turns: each file that comes, and
     * reading the one that is here. */
    for (int i = 0; i <= AT_ONCE && next; i++) {
        m->turn = (m->turn + 1) % (AT_ONCE + 1);
        if (m->turn == AT_ONCE && reading.of == m) {
            read_on(m);
            next = 0;
        } else if (m->turn < AT_ONCE && m->coming[m->turn].file >= 0) {
            next = collect(m, &m->coming[m->turn]) ? 0 : LATER;
        }
    }
    if (m->look)
        next = look(m, base, most) ? 0 : m->look ? smaller(next, LATER) : next;
    return next;
}
