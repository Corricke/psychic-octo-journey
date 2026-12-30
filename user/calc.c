#include "lib.h"
#include "math.h"

/* calc [EXPRESSION]: a calculator. Without an expression it reads one from
 * each line of its input. */

#define NAME_SIZE 16
#define MAX_DEPTH 50            /* takes about 9 of the 16 KiB of stack */

static const char help[] =
    "  + - * / %                  % is the remainder\n"
    "  2^10  2^-1  9^0.5          powers\n"
    "  sqrt(2) abs floor ceil     exp ln log log2: ln is base e, log base 10\n"
    "  sin cos tan asin acos atan atan2(y, x): angles are in radians\n"
    "  pi  e  ans                 ans is the last result\n"
    "  x = 3                      a name for a number\n"
    "  1.5e-3  0x1f\n";

static const struct function {
    const char *name;
    double (*of)(double);
} functions[] = {
    { "sqrt", sqrt }, { "abs", fabs }, { "floor", floor },
    { "ceil", ceil }, { "exp", exp }, { "ln", log }, { "log", log10 },
    { "log2", log2 }, { "sin", sin }, { "cos", cos }, { "tan", tan },
    { "asin", asin }, { "acos", acos }, { "atan", atan },
};
#define FUNCTIONS (sizeof(functions) / sizeof(functions[0]))

static struct variable {
    char name[NAME_SIZE];
    double value;
} variables[100] = {
    { "ans", 0 }, { "pi", M_PI }, { "e", M_E },
};
#define FIXED 3                 /* the user can't set these */
static int variable_count = FIXED;

static int console;             /* the input is the console */
static char line[1000];
static const char *pos;         /* what comes next in it */
static int failed, depth;

static double expression(int level);

/* ---- errors ------------------------------------------------------------ */

/*
 * Point at the place in the line where something is wrong; the caller then
 * says what. Only the first error counts: this returns 0 for the others.
 * The rest of the line is skipped, so everybody is done soon.
 */
static int error_at(const char *at)
{
    int column = (int)(at - line), length = (int)strlen(line), start = 0;
    if (failed)
        return 0;
    failed = 1;
    pos = line + length;

    if (console && length < 76 && !strchr(line, '\t')) {
        column += 2;            /* it is on the screen, after the prompt */
    } else {
        if (column > 50)        /* show the part around the place */
            start = column - 50;
        for (int i = start; i < length && i < start + 78; i++)
            fdprintf(2, "%c", (unsigned char)line[i] < ' ' ? ' ' : line[i]);
        fdprintf(2, "\n");
    }
    for (int i = start; i < column; i++)
        fdprintf(2, " ");
    fdprintf(2, "^ ");
    return 1;
}

static double error(const char *at, const char *what)
{
    if (error_at(at))
        fdprintf(2, "%s\n", what);
    return 0;
}

/* Pass on the result of the operator or function at that place. */
static double checked(const char *at, double v)
{
    if (isnan(v))
        return error(at, "not a real number");
    if (isinf(v))
        return error(at, "the result is too big");
    return v;
}

/* ---- parts of the line ------------------------------------------------- */

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int is_letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int hex_digit(char c)
{
    const char *digits = "0123456789abcdef";
    const char *d = strchr(digits, c >= 'A' && c <= 'F' ? c - 'A' + 'a' : c);
    return c && d ? (int)(d - digits) : -1;
}

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

static char next_char(void)
{
    while (is_space(*pos))
        pos++;
    return *pos;
}

static int accept(char c)
{
    if (next_char() != c)
        return 0;
    pos++;
    return 1;
}

static void expect(char c)
{
    if (!accept(c) && error_at(pos))
        fdprintf(2, "missing %c\n", c);
}

/* The digits after 0x. */
static double hex_number(void)
{
    unsigned long long v = 0;
    long double unit = 1;
    for (; hex_digit(*pos) >= 0; pos++) {
        if (v >> 60 == 0) {
            v = v * 16 + (unsigned)hex_digit(*pos);
        } else {
            /* No room for more. They only matter for the rounding: is it
             * exactly in the middle between two doubles, or more? */
            v |= hex_digit(*pos) != 0;
            unit *= 16;
        }
    }
    return (double)(v * unit);
}

static double number(void)
{
    const char *start = pos;
    double v;
    if (pos[0] == '0' && (pos[1] == 'x' || pos[1] == 'X') &&
        hex_digit(pos[2]) >= 0) {
        pos += 2;
        v = hex_number();
    } else {
        v = strtod(pos, &pos);
    }
    if (isinf(v))
        return error(start, "this number is too big");
    if (pos == start)
        return error(start, *start ? "expected a number"
                                   : "something is missing here");
    return v;
}

static void read_name(char name[NAME_SIZE])
{
    const char *start = pos;
    int n = 0;
    for (; is_letter(*pos) || (n && is_digit(*pos)); pos++)
        if (n + 1 < NAME_SIZE)
            name[n++] = *pos;
    name[n] = '\0';
    if (pos - start >= NAME_SIZE)
        error(start, "this name is too long");
}

static struct variable *find_variable(const char *name)
{
    for (int i = 0; i < variable_count; i++)
        if (strcmp(variables[i].name, name) == 0)
            return &variables[i];
    return 0;
}

static const struct function *find_function(const char *name)
{
    for (unsigned i = 0; i < FUNCTIONS; i++)
        if (strcmp(functions[i].name, name) == 0)
            return &functions[i];
    return 0;
}

/* ---- the expression ---------------------------------------------------- */

/* A variable, or a function with what it is applied to. */
static double named(void)
{
    const char *start = pos;
    char name[NAME_SIZE];
    read_name(name);

    int two = strcmp(name, "atan2") == 0;
    const struct function *f = find_function(name);
    struct variable *variable = find_variable(name);
    if (!f && !two) {
        if (variable)
            return variable->value;
        if (error_at(start))
            fdprintf(2, "unknown name %s\n", name);
        return 0;
    }

    expect('(');
    double x = expression(1), result;
    if (two) {
        expect(',');
        result = atan2(x, expression(1));
    } else {
        result = f->of(x);
    }
    expect(')');
    if ((isnan(result) || result == -INFINITY) && error_at(start))
        fdprintf(2, "%s is not defined for %.15g\n", name, x);
    return checked(start, result);
}

static double power(const char *at, double x, double y)
{
    if (x == 0 && y < 0)
        return error(at, "division by zero");
    return checked(at, pow(x, y));
}

/* What stands between two of the operators + - * / %. A power binds tighter
 * than the sign in front of it: -2^2 is -4. */
static double operand(void)
{
    double v;
    char c = next_char();
    if (++depth > MAX_DEPTH) {
        v = error(pos, "nested too deep");
    } else if (accept('-')) {
        v = -operand();
    } else if (accept('+')) {
        v = operand();
    } else {
        if (accept('(')) {
            v = expression(1);
            expect(')');
        } else {
            v = is_letter(c) ? named() : number();
        }
        next_char();
        const char *at = pos;
        if (accept('^'))
            v = power(at, v, operand());
    }
    depth--;
    return v;
}

static double calculate(const char *at, double x, double y)
{
    if (y == 0 && (*at == '/' || *at == '%'))
        return error(at, "division by zero");
    return checked(at, *at == '+' ? x + y :
                       *at == '-' ? x - y :
                       *at == '*' ? x * y :
                       *at == '/' ? x / y : fmod(x, y));
}

/* Level 1 is a sum of products, level 2 only one of these products. */
static double expression(int level)
{
    double v = operand();
    for (;;) {
        char c = next_char();
        int binds = c == '+' || c == '-' ? 1 :
                    c == '*' || c == '/' || c == '%' ? 2 : 0;
        if (!binds || binds < level)
            return v;
        const char *at = pos++;
        v = calculate(at, v, binds == 1 ? expression(2) : operand());
    }
}

/* ---- lines ------------------------------------------------------------- */

/* For "name = ..." the variable to set, a new one if need be. */
static struct variable *assignment(void)
{
    const char *start = pos;
    char name[NAME_SIZE];
    read_name(name);
    if (!*name || !accept('=')) {
        if (!failed)
            pos = start;
        return 0;
    }

    struct variable *v = find_variable(name);
    if (find_function(name) || strcmp(name, "atan2") == 0 ||
        (v && v < variables + FIXED)) {
        if (error_at(start))
            fdprintf(2, "%s can't be changed\n", name);
    } else if (!v && variable_count == sizeof(variables) / sizeof(*v)) {
        error(start, "too many names");
    } else if (!v) {
        /* It only counts when there is a value for it. */
        v = &variables[variable_count];
        memcpy(v->name, name, NAME_SIZE);
    }
    return v;
}

static void print_result(double v)
{
    /* Up to 2^53 a double has every digit of a whole number. */
    if (floor(v) == v && fabs(v) <= 9007199254740992.0)
        printf("%.0f\n", v == 0 ? 0 : v);       /* no -0 */
    else
        printf("%.15g\n", v);
}

/* Returns 1 if the line was all right. */
static int do_line(void)
{
    /* Nothing after the last word, not even the \r of a DOS text file. */
    for (int n = (int)strlen(line); n && is_space(line[n - 1]); )
        line[--n] = '\0';
    pos = line;
    failed = depth = 0;
    next_char();
    if (strcmp(pos, "help") == 0) {
        printf("%s", help);
        return 1;
    }
    struct variable *variable = assignment();
    double v = expression(1);
    char c = next_char();
    if (c)
        error(pos, c == ')' ? "missing (" : "expected an operator");
    if (failed)
        return 0;

    if (variable) {
        variable->value = v;
        if (variable == variables + variable_count)
            variable_count++;
    }
    variables[0].value = v;     /* ans */
    print_result(v);
    return 1;
}

/* Read a line. Returns -1 at the end of the input, or if there is only a part
 * of one because of an error; 0 if it is too long. */
static int get_line(struct reader *r)
{
    const int max = sizeof(line) - 1;
    int n = 0, c;
    while ((c = read_byte(r)) >= 0 && c != '\n') {
        if (n < max)
            line[n] = (char)(c ? c : ' ');      /* a 0 would end it */
        if (n <= max)
            n++;
    }
    line[n < max ? n : max] = '\0';
    if (c < 0 && console)
        fdprintf(0, "\n");      /* Ctrl-D leaves the cursor in the line */
    return r->failed || (c < 0 && !n) ? -1 : n <= max;
}

int main(const char *args)
{
    static struct reader in;
    int ok = 1, got;

    if (strcmp(args, "-h") == 0)
        args = "help";
    if (*args) {
        for (char *to = line; (*to = *args); to++, args++)
            if (*to == QUOTED_SPACE)
                *to = ' ';
        return !do_line() || close(1) < 0;
    }

    /* Only the console can also be written to. It gets a prompt there, even
     * if the results go to a file. */
    console = write(0, "", 0) == 0;
    if (console)
        fdprintf(0, "help shows what calc knows, an empty line ends it.\n> ");
    reader_init(&in, 0);
    while ((got = get_line(&in)) >= 0) {
        pos = line;
        if (!got) {
            fdprintf(2, "calc: line too long\n");
            ok = 0;
        } else if (next_char()) {
            ok &= do_line();
        } else if (console) {
            return close(1) < 0;
        }
        if (console)
            fdprintf(0, "> ");
    }
    /* At the console the user has seen the errors and gone on. */
    return close(1) < 0 || in.failed || !(ok || console);
}
