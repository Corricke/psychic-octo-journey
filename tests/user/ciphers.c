#include "lib.h"
#include "tls/hash.h"
#include "tls/cipher.h"
#include "tls/curve.h"

/*
 * Answers questions about the ciphers and curves in user/tls, one in each line
 * of the input, so that the test can compare with what the standards say. All
 * numbers of bytes are hexadecimal, and - stands for none.
 *
 *   hash N TEXT                      N is 256, 384 or 512, as in all others
 *   again N TEXT                     the hash of so many, after each byte
 *   hmac N KEY TEXT
 *   extract N SALT KEY
 *   expand N SECRET INFO SIZE
 *   label N SECRET LABEL CONTEXT SIZE
 *   prf N SECRET LABEL SEED SIZE
 *   seal WHICH KEY NONCE EXTRA TEXT PIECE      what it is, and the tag
 *   unseal WHICH KEY NONCE EXTRA TEXT TAG PIECE       the text, or "wrong"
 *   exchange GROUP KEY THEIRS        our public value and the secret
 *   both GROUP                       two with random keys: the same secret?
 *   ecdsa GROUP PUBLIC DIGEST SIGNATURE        right or wrong
 *   rsa MODULUS EXPONENT N DIGEST PADDING SIGNATURE   the same
 *   time NAME                        how long that takes
 */

#define FIELDS 8

static unsigned char *field[FIELDS];    /* where it was, as bytes */
static size_t size[FIELDS];
static char *word[FIELDS];
static int fields;

/* The line in words, and each of them also as bytes, if it can be. */
static int split(char *line)
{
    fields = 0;
    while (*line && fields < FIELDS) {
        char *start = line;
        while (*line && *line != ' ')
            line++;
        size_t n = (size_t)(line - start);
        if (*line)
            *line++ = 0;
        unsigned char *bytes = malloc(n / 2 + 1);
        if (!bytes)
            return 0;
        for (size_t i = 0; i < n / 2; i++)
            bytes[i] = (unsigned char)(hex_digit(start[2 * i]) * 16 +
                                       hex_digit(start[2 * i + 1]));
        word[fields] = start;
        size[fields] = n / 2;           /* also 0 for - */
        field[fields++] = bytes;
    }
    return 1;
}

static void show(const unsigned char *bytes, size_t n)
{
    static const char digits[] = "0123456789abcdef";
    char text[129];
    for (size_t i = 0; i < n; ) {
        size_t some = 0;
        for (; some < 64 && i < n; some++, i++) {
            text[2 * some] = digits[bytes[i] >> 4];
            text[2 * some + 1] = digits[bytes[i] & 15];
        }
        text[2 * some] = 0;
        printf("%s", text);
    }
}

static int is(const char *name) { return strcmp(word[0], name) == 0; }
static int number(int i) { return parse_count(word[i]); }

static void about_hashes(void)
{
    static unsigned char out[1024];
    int which = number(1) / 8;
    size_t n = (size_t)hash_size(which);
    struct hash h;

    if (is("hash")) {
        hash_begin(&h, which);
        hash_add(&h, field[2], size[2]);
        hash_end(&h, out);
    } else if (is("again")) {
        struct hash all, copy;
        hash_begin(&h, which);
        hash_begin(&all, which);
        for (size_t i = 0; i < size[2]; i++) {
            hash_add(&h, field[2] + i, 1);
            copy = h;
            hash_end(&copy, out);
            hash_add(&all, out, n);
        }
        hash_end(&all, out);
    } else if (is("hmac")) {
        hmac(which, field[2], size[2], field[3], size[3], out);
    } else if (is("extract")) {
        hkdf_extract(which, field[2], size[2], field[3], size[3], out);
    } else if (is("expand")) {
        n = (size_t)number(4);
        hkdf_expand(which, field[2], field[3], size[3], out, n);
    } else if (is("label")) {
        n = (size_t)number(5);
        for (char *p = word[3]; *p; p++)
            if (*p == '_')
                *p = ' ';
        hkdf_expand_label(which, field[2], word[3], field[4], size[4], out,
                          n);
    } else {
        n = (size_t)number(5);
        for (char *p = word[3]; *p; p++)
            if (*p == '_')
                *p = ' ';
        prf_12(which, field[2], size[2], word[3], field[4], size[4], out, n);
    }
    show(out, n);
}

static void about_ciphers(void)
{
    static const char *const names[] = { "aes128", "aes256", "chacha" };
    static struct cipher c;
    unsigned char tag[CIPHER_TAG];
    int which = 0, sealing = is("seal");
    size_t n = size[5], piece = (size_t)number(sealing ? 6 : 7);

    while (strcmp(word[1], names[which]))
        which++;
    cipher_begin(&c, CIPHER_AES_128_GCM + which, field[2]);
    /* The second time it has a key and a nonce already. */
    if (sealing) {
        if (piece) {
            seal_begin(&c, field[3], field[4], size[4]);
            for (size_t i = 0; i < n; i += piece)
                seal_add(&c, field[5] + i, n - i < piece ? n - i : piece);
            seal_end(&c, tag);
        } else {
            seal(&c, field[3], field[4], size[4], field[5], n, tag);
        }
        show(field[5], n);
        printf(" ");
        show(tag, CIPHER_TAG);
        return;
    }
    int right;
    if (piece) {
        unseal_begin(&c, field[3], field[4], size[4]);
        for (size_t i = 0; i < n; i += piece)
            unseal_add(&c, field[5] + i, n - i < piece ? n - i : piece);
        right = unseal_end(&c, field[6]);
    } else {
        right = unseal(&c, field[3], field[4], size[4], field[5], n,
                       field[6]);
        for (size_t i = 0; !right && i < n; i++)
            if (field[5][i])
                printf("not zero ");
    }
    if (right)
        show(field[5], n);
    else
        printf("wrong");
}

static int group_of(const char *name)
{
    return strcmp(name, "x25519") == 0 ? GROUP_X25519
         : strcmp(name, "p256") == 0 ? GROUP_P256 : GROUP_P384;
}

static int steps(struct exchange *e)
{
    int r;
    while ((r = exchange_step(e)) == CRYPTO_BUSY)
        ;
    return r;
}

static void about_exchanges(void)
{
    static struct exchange e, other;
    int group = group_of(word[1]);

    if (is("both")) {
        exchange_begin(&e, group);
        exchange_begin(&other, group);
        printf("%d%d", steps(&e), steps(&other));
        printf("%d", exchange_with(&e, other.ours, (size_t)other.ours_size));
        printf("%d", exchange_with(&other, e.ours, (size_t)e.ours_size));
        printf("%d%d", steps(&e), steps(&other));
        printf("%d", same_bytes(e.secret, other.secret,
                                (size_t)e.secret_size));
        printf("%d ", !same_bytes(e.ours, other.ours, (size_t)e.ours_size));
        show(e.ours, (size_t)e.ours_size);
        return;
    }
    exchange_begin_with(&e, group, field[2]);
    if (steps(&e) != 1) {
        printf("no");
        return;
    }
    show(e.ours, (size_t)e.ours_size);
    printf(" ");
    if (!exchange_with(&e, field[3], size[3]) || steps(&e) != 1)
        printf("refused");
    else
        show(e.secret, (size_t)e.secret_size);
}

static void about_signatures(void)
{
    static struct check k;
    int r;

    if (is("ecdsa"))
        check_ecdsa(&k, group_of(word[1]), field[2], size[2], field[3],
                    size[3], field[4], size[4]);
    else
        check_rsa(&k, field[1], size[1], (uint32_t)strtod(word[2], 0),
                  number(3) / 8, field[4],
                  strcmp(word[5], "pss") ? PADDING_PKCS1 : PADDING_PSS,
                  field[6], size[6]);
    while ((r = check_step(&k)) == CRYPTO_BUSY)
        ;
    /* What it is stays so. */
    printf("%s", r != check_step(&k) ? "?" : r ? "right" : "wrong");
}

int main(const char *args)
{
    static struct reader in;
    char *line;

    (void)args;
    reader_init(&in, 0);
    while ((line = read_line(&in))) {
        if (!split(line)) {
            printf("no memory\n");
            return 1;
        }
        if (!fields)
            ;
        else if (is("seal") || is("unseal"))
            about_ciphers();
        else if (is("exchange") || is("both"))
            about_exchanges();
        else if (is("ecdsa") || is("rsa"))
            about_signatures();
        else
            about_hashes();
        printf("\n");
        while (fields)
            free(field[--fields]);
        free(line);
    }
    return 0;
}
