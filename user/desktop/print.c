#include "address.h"
#include "paper.h"
#include "print.h"

/* Save as PDF: the question, and then page after page. The file itself is made
 * in pdf.c, and what is on the pages is drawn by the window. */

static const char ending[] = ".pdf";

void link_area(const struct rect *r, const char *address)
{
    struct rect seen = seen_part(r->x, r->y, r->w, r->h);
    if (on_paper && seen.w > 0 && seen.h > 0)
        pdf_link(&seen, address);
}

/* Perhaps something for this page, or ALL_PAGES, isn't there yet. Returns 0 if
 * somebody doesn't want to wait for it. */
static int wait_for(struct window *w, const struct printing *p, int page,
                    const char *path)
{
    char text[60];
    int left = p->waits ? p->waits(w, page) : 0, go_on = 1;
    if (left && page == ALL_PAGES) {
        snprintf(text, sizeof(text), "Loading the rest of this %s first",
                 p->what);
        work_begins(PDF_FILE, text, left);
    }
    while (left && go_on) {
        int now = p->waits(w, page);
        go_on = work_goes_on(path, page == ALL_PAGES ? left - now : 0);
        hold_on(1);
        left = now;
    }
    forget();                   /* what the kernel has said about that */
    return go_on;
}

/* All pages. 0 if that didn't work or was stopped. */
static int write_pages(struct window *w, const struct printing *p, int fd,
                       const char *path)
{
    int w_dots = p->width ? p->width : PAPER_W, more = 1;
    int h_dots = p->height ? p->height : PAPER_H, before = 0;
    char name[NAME_SIZE];
    snprintf(name, sizeof(name), "%s", name_of(path));
    name[ending_of(name) - name] = '\0';
    pdf_begin(fd, p->unnamed ? name : p->name);
    for (int page = 0; wait_for(w, p, page, path) && pdf_page(w_dots, h_dots);
         page++) {
        more = p->draw(w, page);
        pdf_page_ends(more || page == 0);       /* there has to be one */
        if (!more || !pdf_works())      /* the kernel has just said why */
            break;
        int now = p->done ? p->done(w) : 0;
        if (!work_goes_on(path, now - before))
            break;
        before = now;
    }
    return pdf_ends(!more);
}

/* Returns 0 if another name can be tried. */
static int write_file(struct window *w, struct printing *p, const char *path)
{
    char text[NAME_SIZE + 300];
    int done = 0, fd = -1;
    if (!wait_for(w, p, ALL_PAGES, path))
        return work_ends();
    snprintf(text, sizeof(text), "Saving “%s”", name_of(path));
    work_begins(PDF_FILE, text, p->done ? 1000 : 0);
    forget();
    if (w->kind->print(w, p))           /* it is still there */
        fd = open(path, O_WRONLY);
    if (fd >= 0) {
        done = write_pages(w, p, fd, path);
        if (done)
            done = close(fd) == 0;
        else
            discard(fd);                /* no half of a file stays */
    }
    /* In work_ends, others could do something that the kernel complains of. */
    const char *why = done ? "" : kernel_says();
    snprintf(text, sizeof(text), "“%s” couldn't be saved.\n%s", name_of(path),
             *why ? why : "There isn't enough memory for it.");
    if (work_ends() || done)
        return 1;
    ask(CAUTION, text, "OK");
    return 0;
}

void save_as_pdf(struct window *w)
{
    char folder[PATH_SIZE], path[PATH_SIZE], text[400], name[256];
    struct printing p = { 0 };
    if (!w->kind->print(w, &p))
        return;
    if (p.hold)
        p.hold(w, 1);
    folder_beside(folder, p.path ? p.path : "");
    name_for(text, p.name);
    snprintf(name, NAME_SIZE - sizeof(ending), "%s", text);
    snprintf(name + strlen(name), sizeof(ending), "%s", ending);
    snprintf(text, sizeof(text), "Save this %s as PDF in “%s” as:", p.what,
             name_of(folder));
    while (ask_for_path(text, folder, name, ending, 1, path) &&
           !write_file(w, &p, path))
        ;
    if (p.hold)
        p.hold(w, 0);
}
