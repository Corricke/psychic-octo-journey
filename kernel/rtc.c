#include "rtc.h"
#include "io.h"
#include "string.h"

#define CMOS_INDEX 0x70
#define CMOS_DATA  0x71

#define REG_SECOND  0x00
#define REG_MINUTE  0x02
#define REG_HOUR    0x04
#define REG_DAY     0x07
#define REG_MONTH   0x08
#define REG_YEAR    0x09
#define REG_A       0x0A
#define REG_B       0x0B
#define REG_CENTURY 0x32        /* on most machines */

#define A_UPDATING 0x80         /* the registers are about to change */
#define B_24_HOURS 0x02
#define B_BINARY   0x04
#define HOUR_PM    0x80         /* in the hour, if it counts to 12 */

/* An update takes 2 ms at most. No clock at all reads as one that never
 * finishes. */
#define PATIENCE 20000

static uint8_t cmos_read(uint8_t reg)
{
    outb(CMOS_INDEX, reg);
    return inb(CMOS_DATA);
}

static int from_bcd(int v)
{
    return (v & 0x0F) < 10 && (v >> 4) < 10 ? (v >> 4) * 10 + (v & 0x0F) : -1;
}

static const uint8_t days[] = { 31, 29, 31, 30, 31, 30,
                                31, 31, 30, 31, 30, 31 };

int datetime_ok(const struct datetime *t)
{
    return t->year >= 1980 && t->year <= 2107 &&
           t->month >= 1 && t->month <= 12 &&
           t->day >= 1 && t->day <= days[t->month - 1] &&
           t->hour >= 0 && t->hour < 24 &&
           t->minute >= 0 && t->minute < 60 &&
           t->second >= 0 && t->second < 60;
}

/* Read all registers, not during an update. */
static int read_registers(uint8_t *raw)
{
    static const uint8_t regs[] = { REG_SECOND, REG_MINUTE, REG_HOUR, REG_DAY,
                                    REG_MONTH, REG_YEAR, REG_CENTURY };
    int tries = 0;
    while (cmos_read(REG_A) & A_UPDATING)
        if (++tries == PATIENCE)
            return -1;
    for (uint32_t i = 0; i < sizeof(regs); i++)
        raw[i] = cmos_read(regs[i]);
    return 0;
}

static int shift;

void rtc_shift(int minutes)
{
    shift = minutes;
}

static int days_in_month(const struct datetime *t)
{
    return t->month == 2 && (t->year % 4 || t->year == 2100)
           ? 28 : days[t->month - 1];
}

/* Less than a day, so the date changes by one at most. */
static void add_shift(struct datetime *t)
{
    struct datetime was = *t;
    int now = t->hour * 60 + t->minute + shift, day = 24 * 60;
    if (now < 0) {
        now += day;
        if (!--t->day) {
            t->month = t->month > 1 ? t->month - 1 : 12;
            t->year -= t->month == 12;
            t->day = days_in_month(t);
        }
    } else if (now >= day) {
        now -= day;
        if (++t->day > days_in_month(t)) {
            t->day = 1;
            t->month = t->month % 12 + 1;
            t->year += t->month == 1;
        }
    }
    t->hour = now / 60;
    t->minute = now % 60;
    if (!datetime_ok(t))
        *t = was;
}

int rtc_read(struct datetime *t)
{
    static const struct datetime unknown = { 1980, 1, 1, 0, 0, 0 };
    uint8_t raw[7], again[7];
    int v[7], tries = 0;

    /* An update can begin right after the check for one, so only believe
     * what comes out twice. */
    if (read_registers(raw) < 0)
        goto fail;
    for (;;) {
        if (read_registers(again) < 0 || ++tries == 10)
            goto fail;
        if (memcmp(raw, again, sizeof(raw)) == 0)
            break;
        memcpy(raw, again, sizeof(raw));
    }

    uint8_t format = cmos_read(REG_B);
    int pm = !(format & B_24_HOURS) && (raw[2] & HOUR_PM);
    if (pm)
        raw[2] &= (uint8_t)~HOUR_PM;
    for (int i = 0; i < 7; i++)
        v[i] = format & B_BINARY ? raw[i] : from_bcd(raw[i]);

    t->second = v[0];
    t->minute = v[1];
    t->hour = v[2];
    if (!(format & B_24_HOURS)) {       /* 12 is the hour before 1 */
        if (t->hour < 1 || t->hour > 12)
            goto fail;
        t->hour = t->hour % 12 + (pm ? 12 : 0);
    }
    t->day = v[3];
    t->month = v[4];
    if (v[5] < 0 || v[5] > 99)
        goto fail;
    t->year = v[6] * 100 + v[5];
    if (t->year < 1980 || t->year > 2107)       /* no century, or an old one */
        t->year = v[5] + (v[5] < 80 ? 2000 : 1900);
    if (datetime_ok(t)) {
        add_shift(t);
        return 0;
    }

fail:
    *t = unknown;
    return -1;
}
