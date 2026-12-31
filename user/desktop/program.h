#ifndef DESKTOP_PROGRAM_H
#define DESKTOP_PROGRAM_H

#include "desktop.h"

/*
 * Programs in BASIC. Notes has the text of one, and program.c a window in
 * which it runs. This is what the two need of each other.
 */

/* Run what is in this window of Notes, in a new window or again in the one
 * that belongs to it. If something is wrong with it, that is said. */
void run_program(struct window *note);
/* This window of Notes has its name now, or another one. If a program has run
 * from its file before, it belongs to this window from now on. */
void program_has_note(struct window *note);
/* This window of Notes is going away. The program goes on. */
void program_loses_note(struct window *note);
/* What was at `from` is at `to` now. A program without a window of Notes looks
 * for its files beside its own. */
void programs_follow(const char *from, const char *to);

/* The bytes of a text, until somebody changes it. */
const char *note_text(struct window *note, int *size);
/* Select that line, counted from 1. The window stays where it is. Returns the
 * place of the line on the screen. */
struct rect note_select_line(struct window *note, int line);

#endif
