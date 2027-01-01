#include "inside.h"

/*
 * A double has a sign, 11 bits of exponent and 52 of its fraction. All of
 * this looks at these bits, as the floating-point unit would need much longer
 * for it.
 */
static int exponent_of(const union number *n)
{
    return (int)(n->w.tag >> 20 & 0x7FF) - 1023;
}

/* What is in front of the point, without the sign, if that is less than 31
 * bits. */
static int before_the_point(const union number *n)
{
    int e = exponent_of(n);
    unsigned high = (n->w.tag & 0xFFFFF) | 0x100000, low = (unsigned)n->w.i;
    if (e < 0)
        return 0;
    if (e <= 20)
        return (int)(high >> (20 - e));
    return (int)(high << (e - 20) | low >> (52 - e));
}

int set_number(union number *to, double v)
{
    union number n;
    n.d = v;
    int e = exponent_of(&n), whole;
    unsigned high = n.w.tag, low = (unsigned)n.w.i;
    if (e == 1024)
        return 0;

    /* Is there anything behind the point? */
    if (e < 0)
        whole = !(high << 1 | low);             /* -0 is 0 */
    else if (e <= 20)
        whole = !(low | (high & 0xFFFFFu >> e));
    else
        whole = e <= 30 && !(low & 0xFFFFFFFFu >> (e - 20));

    if (whole) {
        int i = before_the_point(&n);
        set_whole(&n, high >> 31 ? -i : i);
    } else if (high == 0xC1E00000 && !low) {    /* the lowest int there is */
        set_whole(&n, -0x7FFFFFFF - 1);
    }
    copy_number(to, &n);
    return 1;
}

int whole_part(const union number *n)
{
    if (is_whole(n))
        return n->w.i;
    int minus = n->w.tag >> 31;
    if (exponent_of(n) > 30)
        return minus ? -0x7FFFFFFF - 1 : 0x7FFFFFFF;
    int i = before_the_point(n);
    return minus ? -i - 1 : i;
}

int text_cost(const union number *n)
{
    int e = exponent_of(n);
    return is_whole(n) ? 10 : 20 + max(e, -e);
}

static void write_number(char text[NUMBER_TEXT], const union number *n,
                         int digits)
{
    char all[DOUBLE_TEXT], *from, *to = text;
    if (is_whole(n)) {
        unsigned v = (unsigned)n->w.i;
        from = uint_text(all + sizeof(all), n->w.i < 0 ? 0 - v : v, 10);
        if (n->w.i < 0)
            *--from = '-';
        memcpy(text, from, strlen(from) + 1);
        return;
    }
    if (fabs(n->d) < 1e15 && floor(n->d) == n->d)
        double_text(all, n->d, 'f', 0);
    else
        double_text(all, n->d, 'g', digits);
    /* 1e+20 and 1e-05 are written 1e20 and 1e-5. */
    for (from = all; *from; from++) {
        *to++ = *from;
        if (*from != 'e')
            continue;
        if (*++from == '-')
            *to++ = '-';
        while (from[1] == '0')
            from++;
    }
    *to = '\0';
}

/* Nine digits, so that 0.1 + 0.2 is 0.3, but all of a whole number, as far as
 * a double has them. */
void number_text(char text[NUMBER_TEXT], const union number *n)
{
    write_number(text, n, 9);
}

void exact_text(char text[NUMBER_TEXT], const union number *n)
{
    union number same;
    const char *end;
    int digits = 15, found = 0;
    while (!found && digits <= 17) {
        write_number(text, n, digits++);
        found = read_number(text, &end, &same) && same.w.i == n->w.i &&
                same.w.tag == n->w.tag;
    }
}

int number_length(const char *s)
{
    int n = 0, points = 0;
    for (; is_digit(s[n]) || (s[n] == '.' && !points); n++)
        points += s[n] == '.';
    if (s[n] == 'e' || s[n] == 'E') {   /* only with a number behind it */
        int i = n + 1 + (s[n + 1] == '-' || s[n + 1] == '+');
        while (is_digit(s[i]))
            n = ++i;
    }
    return n;
}

int reading_cost(const char *s, int n)
{
    int power = 0, i = 0;
    while (i < n && s[i] != 'e' && s[i] != 'E')
        i++;
    for (; i < n; i++)
        if (is_digit(s[i]))
            power = min(power * 10 + s[i] - '0', 330);
    return 10 + 6 * (n + power);
}

int read_number(const char *s, const char **end, union number *n)
{
    /* Most are short and whole, and strtod takes its time. */
    int i = 0, digits = 0;
    const char *at = s + (*s == '-');
    for (; digits < 9 && is_digit(at[digits]); digits++)
        i = i * 10 + (at[digits] - '0');
    if (digits && digits < 9 &&
        (!at[digits] || !strchr(".eE", at[digits]))) {
        *end = at + digits;
        set_whole(n, *s == '-' ? -i : i);
        return 1;
    }
    return set_number(n, strtod(s, end));
}

int is_number(const char *s, int length, union number *n)
{
    const char *end;
    union number all;
    if (!length || !read_number(s, &end, &all) || end == s)
        return 0;
    while (end < s + length && (*end == ' ' || *end == '\t'))
        end++;
    if (end != s + length)
        return 0;
    copy_number(n, &all);
    return 1;
}
