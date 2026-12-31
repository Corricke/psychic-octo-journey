#include "address.h"
#include "images.h"
#include "page.h"
#include "../picture/picture.h"

/* The way of a picture: a file that nobody has asked for, one that comes, one
 * whose bytes are here, and dots in the page. See images.h. */

#define PIECE     4096          /* bytes that are read at a time */
#define FIRST     8192          /* room for a file whose size nobody knows */
#define KEPT_MOST (1024 * 1024) /* bytes, for all pages together */
#define LATER     2             /* ticks: then more may have come */

static unsigned smaller(unsigned a, unsigned b)
{
    return a < b ? a : b;
}

static struct images *all;      /* those of all pages */
static unsigned looks;          /* a number for each look at one of them */
static unsigned budget;         /* how much may be kept */

/* One is read at a time, as that can take much memory. */
static struct {
    struct picture_reader *reader;      /* or null */
    struct images *of;
    int image;
} reading;

/* ---- memory ------------------------------------------------------------- */

static unsigned dots_size(const struct bitmap *b)
{
    return b->words ? (unsigned)(b->h * WORDS(b->w)) * 4 : 0;
}

static unsigned kept(void)
{
    unsigned sum = 0;
    for (const struct images *m = all; m; m = m->next) {
        const struct page *p = m->page;
        for (int i = 0; i < p->file_list.count && !p->is_picture; i++)
            sum += p->files[i].bytes ? (unsigned)p->files[i].size : 0;
        for (int i = 0; i < p->image_list.count; i++)
            sum += dots_size(&p->images[i].dots);
    }
    return sum;
}

/* Give something back that isn't needed now: the file or, if there is none,
 * the dots that nobody has seen for the longest time. 0 if there is nothing. */
static int make_room(void)
{
    struct file *file = 0;
    struct image *image = 0;
    for (const struct images *m = all; m; m = m->next) {
        const struct page *p = m->page;
        for (int i = 0; i < p->file_list.count && !p->is_picture; i++) {
            struct file *f = &p->files[i];
            if (f->bytes && f->needed != m->seen &&
                (!file || f->seen < file->seen) &&
                !(reading.of == m && p->images[reading.image].file == i))
                file = f;
        }
        for (int i = 0; i < p->image_list.count; i++) {
            struct image *new = &p->images[i];
            if (new->dots.words && new->seen != m->seen &&
                (!image || new->seen < image->seen))
                image = new;
        }
    }
    if (file) {
        free(file->bytes);
        file->bytes = 0;
    } else if (image) {
        free(image->dots.words);
        image->dots = (struct bitmap){ 0, 0, 0 };
    }
    return file || image;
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

static void end_coming(struct images *m, struct coming *c)
{
    if (c->file < 0)
        return;
    http_close(c->http);
    if (c->fd >= 0)
        close(c->fd);
    free(c->bytes);
    m->page->files[c->file].coming = 0;
    *c = (struct coming){ -1, 0, -1, 0, 0, 0 };
    m->look = 1;
}

static int count_coming(const struct images *m)
{
    int n = 0;
    for (int i = 0; i < AT_ONCE; i++)
        n += m->coming[i].file >= 0;
    return n;
}

/* How many come or are read just now, for all pages. When there isn't enough
 * memory, there may be more when these are done. */
static int count_all(void)
{
    int n = reading.reader != 0;
    for (const struct images *m = all; m; m = m->next)
        n += count_coming(m);
    return n;
}

/* There isn't enough memory for one that comes. If it isn't the only one, it
 * can be tried again when the others are done. */
static int can_wait(struct images *m)
{
    m->alone = 1;
    return count_all() > 1;
}

/* Ask for a file. The page may come from somewhere else than its pictures, but
 * one from the network gets nothing from the disk: see join_address. */
static void begin_coming(struct images *m, struct coming *c, int file,
                         const char *base)
{
    static char url[LINK_SIZE], path[PATH_SIZE];
    struct page *p = m->page;
    *c = (struct coming){ file, 0, -1, 0, 0, 0 };
    p->files[file].coming = 1;
    /* If the page is encrypted and this isn't, here is the place to ask for it
     * with https as well. */
    if (!join_address(url, base, p->strings + p->files[file].address)) {
        url[0] = '\0';
    } else if (url[0] == '/') {
        c->fd = path_of(path, url) ? open(path, O_TRY) : -1;
        forget();                       /* nobody has to hear why not */
    } else {
        while (!(c->http = http_open(url)) && make_room())
            ;
    }
    if (c->http) {
        http_accept(c->http, PICTURE_TYPES);
    } else if (c->fd < 0) {
        if (!url[0] || url[0] == '/' || !can_wait(m))
            lose(m, file, 0);
        end_coming(m, c);
    }
}

/* Room for more of it. 0 if there is none. */
static int grow(struct images *m, struct coming *c)
{
    const struct http_info *info = c->http ? http_info(c->http) : 0;
    unsigned room = c->room ? (unsigned)c->room / 2 * 3 : FIRST;
    if (info && info->length > (unsigned)c->size)
        room = info->length + 1;        /* one more, to see the end */
    if (room > PICTURE_MOST && c->room < PICTURE_MOST)
        room = PICTURE_MOST;
    char *new = 0;
    while (room <= PICTURE_MOST && !(new = realloc(c->bytes, room)) &&
           make_room())
        ;
    if (new) {
        c->bytes = new;
        c->room = (int)room;
        return 1;
    }
    if (room > PICTURE_MOST || !can_wait(m))
        lose(m, c->file, 0);
    end_coming(m, c);
    return 0;
}

/* The next bytes. Returns 0 if there are none yet. */
static int collect(struct images *m, struct coming *c)
{
    struct file *f = &m->page->files[c->file];
    if (c->size == c->room && !grow(m, c))
        return 1;
    int n = min(c->room - c->size, PIECE), known = 0;
    n = c->http ? http_read(c->http, c->bytes + c->size, n)
                : read(c->fd, c->bytes + c->size, n);
    if (n == HTTP_LATER)
        return 0;
    if (n > 0) {
        c->size += n;
        const struct http_info *info = c->http ? http_info(c->http) : 0;
        if (!f->w)
            known = picture_size(c->bytes, c->size, &f->w, &f->h);
        if (known > 0) {
            f->nothing = f->w <= 2 && f->h <= 2;
            compare_boxes(m->page, c->file);
        }
        if (known < 0 || (info && info->length > PICTURE_MOST))
            lose(m, c->file, 0);
        if (f->lost || f->nothing)
            end_coming(m, c);
        return 1;
    }
    /* If the connection has been cut, what there is can be shown. */
    forget();
    if (f->w) {
        f->bytes = c->bytes;
        f->size = c->size;
        c->bytes = 0;
    } else {
        lose(m, c->file, 0);
    }
    end_coming(m, c);
    return 1;
}

/* ---- from the bytes to the dots ----------------------------------------- */

static void end_reading(void)
{
    picture_end(reading.reader);
    reading.reader = 0;
    reading.of = 0;
}

static void begin_reading(struct images *m, int i)
{
    const struct page *p = m->page;
    const struct image *image = &p->images[i];
    struct file *f = &p->files[image->file];
    reading.of = m;
    reading.image = i;
    do
        reading.reader = picture_begin(f->bytes, f->size,
                                       image->box[p->making].w,
                                       image->box[p->making].h);
    while (!reading.reader && make_room());
    if (!reading.reader) {
        reading.of = 0;
        lose(m, image->file, 0);
    }
}

static void read_on(struct images *m)
{
    struct page *p = m->page;
    struct image *image = &p->images[reading.image];
    enum picture_state state = picture_work(reading.reader);
    if (state == PICTURE_BUSY)
        return;
    const char *problem = picture_problem(reading.reader);
    if (state == PICTURE_DONE) {
        free(image->dots.words);
        picture_take(reading.reader, &image->dots);
        m->arrived = 1;
    }
    end_reading();
    m->look = 1;
    /* It can be read again, if there is more memory then. */
    if (state == PICTURE_FAILED) {
        m->alone |= problem == picture_no_memory;
        if (problem != picture_no_memory || !(make_room() || count_all()))
            lose(m, image->file, problem);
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

/* Returns 1 if it has begun something. If there is something to do that isn't
 * possible now, it is looked at again soon. */
static int look(struct images *m, const char *base, int most)
{
    struct page *p = m->page;
    int room = AT_ONCE, begun = 0;
    m->look = 0;
    m->seen = ++looks;
    found.of = m;
    found.image = -1;
    found.count = 0;
    each_image(p, m->top, m->bottom, look_at_image);

    /* Nobody waits any more for what has been scrolled out of the window. */
    for (int i = 0, n = count_coming(m); i < AT_ONCE; i++) {
        struct coming *c = &m->coming[i];
        if (c->file >= 0 && p->files[c->file].seen != m->seen &&
            n + found.count > room)
            end_coming(m, c);
    }
    if (found.image >= 0 && !reading.reader && !(m->alone && count_all())) {
        begin_reading(m, found.image);
        begun = 1;
    } else if (found.image >= 0 && reading.of != m) {
        m->look = 1;
    }
    room -= count_coming(m);
    if (m->alone && count_all()) {
        m->look |= found.count > 0;
        room = 0;
    }
    for (int i = 0, k = 0; i < AT_ONCE && k < found.count; i++) {
        if (m->coming[i].file >= 0)
            continue;
        if (room <= 0)
            break;
        if (most <= 0) {
            m->look = 1;
            break;
        }
        room -= m->alone ? AT_ONCE : 1;
        most--;
        begun = 1;
        begin_coming(m, &m->coming[i], found.files[k++], base);
    }
    while (kept() > budget && make_room())
        ;
    return begun;
}

/* ---- what others call --------------------------------------------------- */

void images_begin(struct images *m, struct page *p)
{
    struct machine now;
    memset(m, 0, sizeof(*m));
    for (int i = 0; i < AT_ONCE; i++)
        m->coming[i].file = m->coming[i].fd = -1;
    m->page = p;
    m->look = 1;
    m->next = all;
    all = m;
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
    m->look = 1;
}

int images_open(const struct images *m)
{
    return m->page ? count_coming(m) : 0;
}

int images_busy(const struct images *m)
{
    return images_open(m) || (m->page && reading.of == m);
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
    if (!p || m->stopped)
        return FOREVER;
    if (m->fitted != p->fitted && reading.of == m)
        end_reading();                  /* perhaps it has another size now */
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
