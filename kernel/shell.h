#ifndef SHELL_H
#define SHELL_H

void shell_run(void);
int shell_is_idle(void);        /* at its prompt, and the line is empty */
/* Is it busy with a command whose output goes to a file or a pipe? */
int shell_is_writing(void);

#endif
