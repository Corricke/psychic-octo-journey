#ifndef MACHINE_H
#define MACHINE_H

#include <stdint.h>

/* The computer as a whole: what there is to know about it, and its end. */

#define VERSION "1.0"           /* of OctoOS */

struct machine {                /* also in user/screen.h */
    int year, month, day, hour, minute, second;
    uint32_t disk_total, disk_free;
    uint32_t memory_total, memory_free, memory_for_programs;
    uint32_t disk_changes;
    char version[16];
};

void machine_info(struct machine *m);

/* How it is to be until it is switched off: the number of the keyboard's
 * layout, whether there is any sound, the background of the desktop, which
 * is only kept here, or how the clock is put right. `which` is one of
 * settings.h. Less than 0 changes nothing. Returns what it is now, or -1 if
 * that isn't possible. */
int machine_setting(int which, int value);

/* End all programs, so that their redirected output gets saved, and switch
 * off or start again. This only returns if the current task is told to end
 * itself meanwhile. */
#define POWER_OFF     1
#define POWER_RESTART 2
void machine_power(int how);
void machine_restart(void);     /* at once, whatever goes on */

#endif
