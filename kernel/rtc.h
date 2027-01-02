#ifndef RTC_H
#define RTC_H

/* The battery-backed clock on the mainboard. */

struct datetime {               /* a part of struct fat_entry, see there */
    int year, month, day;       /* 1980 to 2107, as in a FAT date */
    int hour, minute, second;
};

int datetime_ok(const struct datetime *t);

/* The date and time of day. If the clock makes no sense, returns -1 and
 * gives the first moment that FAT knows, 1980-01-01 00:00:00. */
int rtc_read(struct datetime *t);

/* By how many minutes the clock is wrong, which rtc_read adds. */
void rtc_shift(int minutes);

#endif
