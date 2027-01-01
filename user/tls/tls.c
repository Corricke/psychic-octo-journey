#include "../lib.h"
#include "../http.h"             /* HOST_MAX, and net_address */
#include "../screen.h"
#include "certificate.h"
#include "cipher.h"
#include "tls.h"

/* The names in here are those of the standards, or close to them. What a
 * server sends is believed only as far as it has been checked: each message has
 * its place in a list (see `messages`), its size has to agree with what is in
 * it, and whatever else comes is the end of the connection. */

#define TLS_12 0x0303
#define TLS_13 0x0304

#define RECORD_MAX  16384       /* bytes in one before it is encrypted */
#define RECORD_MORE 256         /* and what that may add */
#define HEAD        5
#define MESSAGE_HEAD 4
#define COOKIE_MAX  2048
#define WRITE_MAX   4000        /* the kernel has room for 4096, and with this
                                 * go its head and its tag, or a new key */
#define WARNINGS    4

#define COST_MAX    4096        /* for one call; decrypting a byte costs 1 or
                                 * more, see cost_of_byte, */
#define COST_RECORD 256         /* and looking at a record that much more */
#define COST_STEP   COST_MAX    /* a step of something long */

/* The kinds of records, */
#define CHANGE_CIPHER 20
#define ALERT         21
#define HANDSHAKE     22
#define DATA          23

/* of messages in the handshake, */
#define HELLO_REQUEST        0
#define CLIENT_HELLO         1
#define SERVER_HELLO         2
#define NEW_SESSION_TICKET   4
#define ENCRYPTED_EXTENSIONS 8
#define CERTIFICATE          11
#define SERVER_KEY_EXCHANGE  12
#define CERTIFICATE_REQUEST  13
#define SERVER_HELLO_DONE    14
#define CERTIFICATE_VERIFY   15
#define CLIENT_KEY_EXCHANGE  16
#define FINISHED             20
#define KEY_UPDATE           24
#define MESSAGE_HASH         254

/* and of alerts. */
#define CLOSE_NOTIFY         0
#define UNEXPECTED_MESSAGE   10
#define BAD_RECORD_MAC       20
#define RECORD_OVERFLOW      22
#define HANDSHAKE_FAILURE    40
#define ILLEGAL_PARAMETER    47
#define DECODE_ERROR         50
#define DECRYPT_ERROR        51
#define PROTOCOL_VERSION     70
#define INSUFFICIENT_SECURITY 71
#define INTERNAL_ERROR       80
#define USER_CANCELED        90
#define NO_RENEGOTIATION     100
#define MISSING_EXTENSION    109
#define UNSUPPORTED_EXTENSION 110
#define UNRECOGNIZED_NAME    112
#define CERTIFICATE_REQUIRED 116
#define NO_ALERT             (-1)

/* What we can do, the best first: ChaCha20 is the quickest without help from
 * the processor. */
static const struct suite {
    unsigned short number, version, cipher;
    unsigned char hash;
    unsigned char rsa;          /* in 1.2: whose signature it is for */
} suites[] = {
    { 0x1303, TLS_13, CIPHER_CHACHA20_POLY1305, HASH_256, 0 },
    { 0x1301, TLS_13, CIPHER_AES_128_GCM,       HASH_256, 0 },
    { 0x1302, TLS_13, CIPHER_AES_256_GCM,       HASH_384, 0 },
    { 0xCCA9, TLS_12, CIPHER_CHACHA20_POLY1305, HASH_256, 0 },
    { 0xCCA8, TLS_12, CIPHER_CHACHA20_POLY1305, HASH_256, 1 },
    { 0xC02B, TLS_12, CIPHER_AES_128_GCM,       HASH_256, 0 },
    { 0xC02F, TLS_12, CIPHER_AES_128_GCM,       HASH_256, 1 },
    { 0xC02C, TLS_12, CIPHER_AES_256_GCM,       HASH_384, 0 },
    { 0xC030, TLS_12, CIPHER_AES_256_GCM,       HASH_384, 1 },
};

static const unsigned short groups[] = { GROUP_X25519, GROUP_P256,
                                         GROUP_P384 };

/* The ways to sign. 1.3 knows the curve that belongs to each. PKCS1 is there
 * only for 1.2, and for certificates. */
static const struct {
    unsigned short number;
    unsigned char hash, padding, key;
} schemes[] = {
    { 0x0403, HASH_256, 0, KEY_P256 },
    { 0x0503, HASH_384, 0, KEY_P384 },
    { 0x0804, HASH_256, PADDING_PSS, KEY_RSA },
    { 0x0805, HASH_384, PADDING_PSS, KEY_RSA },
    { 0x0806, HASH_512, PADDING_PSS, KEY_RSA },
    { 0x0401, HASH_256, PADDING_PKCS1, KEY_RSA },
    { 0x0501, HASH_384, PADDING_PKCS1, KEY_RSA },
    { 0x0601, HASH_512, PADDING_PKCS1, KEY_RSA },
};

#define COUNT(array) ((int)(sizeof(array) / sizeof((array)[0])))

/* The extensions that we know, and a bit for each. */
static const unsigned short extensions[] = {
    0, 10, 11, 13, 16, 23, 43, 44, 51, 0xFF01,
};
#define SERVER_NAME  (1 << 0)
#define GROUPS       (1 << 1)
#define POINTS       (1 << 2)
#define SCHEMES      (1 << 3)
#define PROTOCOLS    (1 << 4)   /* ALPN */
#define MASTER       (1 << 5)   /* extended_master_secret */
#define VERSIONS     (1 << 6)
#define COOKIE       (1 << 7)
#define SHARE        (1 << 8)
#define RENEGOTIATION (1 << 9)
#define EXTENSIONS   10

/* The way of 1.3 is
 *     MAKE_SHARE WAIT_HELLO MAKE_SECRET WAIT_EXTENSIONS WAIT_CERTIFICATE
 *     CHECK_CHAIN WAIT_PROOF CHECK_PROOF WAIT_FINISHED OPEN
 * and if the server wants another share, it goes back from WAIT_HELLO to
 * MAKE_SHARE once. That of 1.2 is
 *     MAKE_SHARE WAIT_HELLO WAIT_CERTIFICATE CHECK_CHAIN WAIT_PROOF
 *     CHECK_PROOF WAIT_DONE MAKE_OTHER_SHARE MAKE_SECRET MAKE_KEYS
 *     WAIT_CHANGE WAIT_FINISHED OPEN
 * WAIT says which message has to come next, and the others that there is
 * something to compute. */
enum state {
    MAKE_SHARE,                 /* our public value */
    WAIT_HELLO,
    MAKE_SECRET,                /* what only we and they know */
    WAIT_EXTENSIONS,
    WAIT_CERTIFICATE,
    CHECK_CHAIN,                /* who vouches for that? */
    WAIT_PROOF,                 /* that they have the key for it */
    CHECK_PROOF,
    WAIT_DONE,
    MAKE_OTHER_SHARE,           /* if they want another group */
    MAKE_KEYS,
    WAIT_CHANGE,                /* ChangeCipherSpec */
    WAIT_FINISHED,
    OPEN,
    ENDED,
    FAILED,
};

/* The records in one direction. */
struct flow {
    int encrypted;
    struct cipher cipher;
    unsigned char iv[CIPHER_NONCE];
    unsigned long long number;  /* of the next one */
    unsigned char secret[HASH_MAX];     /* 1.3: the next key comes from it */
};

/* What is only needed until the connection is there. */
struct setup {
    unsigned char random[32], session[32], their_random[32];
    struct exchange share;
    int made;                   /* our public value is there */
    unsigned char theirs[PUBLIC_MAX];   /* 1.2: their public value */
    int theirs_size;
    struct hash all;            /* of the messages in the handshake, */
    unsigned char before[HASH_MAX];     /* and that of those before the one that
                                         * is coming */
    unsigned char *again;       /* HelloRetryRequest, if there was one, */
    struct bytes cookie;        /* and what we shall send back from it */
    unsigned char *certificates;        /* the message with those */
    struct chain chain;
    struct check proof;
    unsigned char master[HASH_MAX];
    int extended;               /* extended_master_secret */
    int asked;                  /* they want a certificate of ours */
    int changed;                /* we have sent ChangeCipherSpec */
};

struct tls {
    enum state state;
    int sock;
    int version;                /* 0 as long as nobody knows */
    const struct suite *suite;
    struct setup *setup;
    enum tls_trouble trouble;
    char why[256];
    unsigned heard;
    int cost, looked;           /* of this call */
    int busy;
    int warnings;
    int must_update;            /* a new key before we write again */
    char host[HOST_MAX];

    /* A message of the handshake, piece by piece. */
    unsigned char head[MESSAGE_HEAD];
    unsigned char *message;     /* with its head */
    unsigned size, got;

    struct flow in, out;
    /* What came is from pos to end. The record that we are at begins at pos,
     * and is taken away when nothing of it is left. */
    int pos, end;
    int opening;                /* so much has been decrypted, or -1 */
    int kind;                   /* of the record, or 0: it isn't there yet */
    const unsigned char *data;  /* what is left of it */
    int left;
    int out_end;                /* what isn't sent yet */
    unsigned char out_bytes[WRITE_MAX + 64];
    unsigned char bytes[HEAD + RECORD_MAX + RECORD_MORE];
};

/* ---- the end ------------------------------------------------------------- */

static void send_record(struct tls *t, int kind, const void *bytes, int n);
static int flush(struct tls *t);

static void fail(struct tls *t, int alert, enum tls_trouble trouble,
                 const char *why)
{
    unsigned char bytes[2] = { 2, (unsigned char)alert };
    if (t->state == FAILED)
        return;
    if (alert != NO_ALERT && !t->out_end) {
        send_record(t, ALERT, bytes, 2);
        flush(t);
    }
    t->out_end = 0;
    t->state = FAILED;
    t->trouble = trouble;
    snprintf(t->why, sizeof(t->why), "%s", why);
}

/* They don't do what the standard says. */
static void broken(struct tls *t, int alert, const char *what)
{
    char why[128];
    snprintf(why, sizeof(why), "its encryption doesn't follow the rules (%s)",
             what);
    fail(t, alert, TLS_BROKEN, why);
}

static void nonsense(struct tls *t)
{
    broken(t, DECODE_ERROR, "a message that makes no sense");
}

/* With a mistake of the network, or 0. Some do that without a word if they find
 * nothing that they know in what we offer. */
static void hung_up(struct tls *t, int error)
{
    fail(t, NO_ALERT, t->version ? TLS_BROKEN : TLS_FOREIGN, error ?
         net_error(error) : "it hung up before the encryption was there");
}

static void no_memory(struct tls *t)
{
    fail(t, INTERNAL_ERROR, TLS_NO_MEMORY, "there isn't enough memory");
}

/* ---- records that go ----------------------------------------------------- */

static void put_16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

static unsigned get_16(const unsigned char *p)
{
    return (unsigned)p[0] << 8 | p[1];
}

/* In 1.2, AES-GCM sends half of its nonce with each record. */
static int explicit_nonce(const struct tls *t)
{
    return t->version == TLS_12 &&
           t->suite->cipher != CIPHER_CHACHA20_POLY1305 ? 8 : 0;
}

/* AES takes more than twice as long as ChaCha20. */
static int cost_of_byte(const struct tls *t)
{
    return t->suite->cipher == CIPHER_CHACHA20_POLY1305 ? 1 : 2;
}

static void put_number(unsigned char p[8], unsigned long long number)
{
    for (int i = 7; i >= 0; i--, number >>= 8)
        p[i] = (unsigned char)number;
}

/* The nonce of the record that begins at p, and what else its tag speaks for: n
 * is the size of what is in it. Returns how much that is. */
static int prepare(const struct tls *t, const struct flow *f,
                   const unsigned char *p, int n,
                   unsigned char nonce[CIPHER_NONCE], unsigned char extra[13])
{
    unsigned char number[8];
    put_number(number, f->number);
    memcpy(nonce, f->iv, CIPHER_NONCE);
    if (explicit_nonce(t))
        memcpy(nonce + 4, p + HEAD, 8);
    else
        for (int i = 0; i < 8; i++)
            nonce[4 + i] ^= number[i];
    if (t->version == TLS_13) {
        memcpy(extra, p, HEAD);
        return HEAD;
    }
    memcpy(extra, number, 8);
    memcpy(extra + 8, p, 3);
    put_16(extra + 11, (unsigned)n);
    return 13;
}

/* Put a record behind those that wait. Whoever calls this knows that there is
 * room. */
static void send_record(struct tls *t, int kind, const void *bytes, int n)
{
    unsigned char *p = t->out_bytes + t->out_end, *text = p + HEAD;
    unsigned char nonce[CIPHER_NONCE], extra[13];
    int encrypted = t->out.encrypted && kind != CHANGE_CIPHER;
    int more = encrypted ? explicit_nonce(t) : 0, size = n;
    text += more;
    memmove(text, bytes, (size_t)n);    /* a long one is there already */
    if (encrypted && t->version == TLS_13) {
        text[size++] = (unsigned char)kind;     /* and nobody else sees that */
        kind = DATA;
    }
    p[0] = (unsigned char)kind;
    put_16(p + 1, TLS_12);
    put_16(p + 3, (unsigned)(more + size + (encrypted ? CIPHER_TAG : 0)));
    if (encrypted) {
        if (more)
            put_number(p + HEAD, t->out.number);
        int extra_size = prepare(t, &t->out, p, size, nonce, extra);
        seal(&t->out.cipher, nonce, extra, (size_t)extra_size,
             text, (size_t)size, text + size);
        t->out.number++;
        size += CIPHER_TAG;
    }
    t->out_end += HEAD + more + size;
}

/* 0 if something still has to wait. */
static int flush(struct tls *t)
{
    if (!t->out_end)
        return 1;
    if (net_wait(CAN_WRITE(t->sock), 0) <= 0)
        return 0;
    /* If it can't be written, they have hung up: what they have said before
     * that is still to be read, and it tells more. */
    write(t->sock, t->out_bytes, t->out_end);
    t->out_end = 0;
    return 1;
}

/* A message of the handshake, which has room for its head in front. */
static void send_message(struct tls *t, int kind, unsigned char *message, int n)
{
    message[0] = (unsigned char)kind;
    message[1] = 0;
    put_16(message + 2, (unsigned)n);
    if (t->suite)
        hash_add(&t->setup->all, message, (size_t)(MESSAGE_HEAD + n));
    send_record(t, HANDSHAKE, message, MESSAGE_HEAD + n);
}

/* ---- keys ---------------------------------------------------------------- */

/* What all messages until now are together. */
static void digest(const struct tls *t, unsigned char out[HASH_MAX])
{
    struct hash copy = t->setup->all;
    hash_end(&copy, out);
}

static void set_key(struct tls *t, struct flow *f, const unsigned char *key,
                    const unsigned char *iv, int iv_size)
{
    cipher_begin(&f->cipher, t->suite->cipher, key);
    memcpy(f->iv, iv, (size_t)iv_size);
    f->number = 0;
    f->encrypted = 1;
}

/* 1.3: from f->secret. */
static void next_key(struct tls *t, struct flow *f)
{
    unsigned char key[CIPHER_KEY_MAX], iv[CIPHER_NONCE];
    int hash = t->suite->hash;
    hkdf_expand_label(hash, f->secret, "key", "", 0, key,
                      (size_t)cipher_key_size(t->suite->cipher));
    hkdf_expand_label(hash, f->secret, "iv", "", 0, iv, sizeof(iv));
    set_key(t, f, key, iv, sizeof(iv));
    wipe(key, sizeof(key));
    wipe(iv, sizeof(iv));
}

static void update_key(struct tls *t, struct flow *f)
{
    int hash = t->suite->hash;
    hkdf_expand_label(hash, f->secret, "traffic upd", "", 0,
                      f->secret, (size_t)hash_size(hash));
    next_key(t, f);
}

/* 1.3: the next of the three secrets that everything comes from. *with is what
 * is new in it, or null. */
static void next_master(struct tls *t, const unsigned char *with, int n)
{
    struct setup *s = t->setup;
    int hash = t->suite->hash;
    size_t size = (size_t)hash_size(hash);
    unsigned char nothing[HASH_MAX], zeros[HASH_MAX];
    struct hash empty;
    hash_begin(&empty, hash);
    hash_end(&empty, nothing);
    memset(zeros, 0, sizeof(zeros));
    hkdf_expand_label(hash, s->master, "derived", nothing, size,
                      s->master, size);
    hkdf_extract(hash, s->master, size, with ? with : zeros,
                 with ? (size_t)n : size, s->master);
}

/* 1.3: the secrets for both directions. `now` is all messages until now. */
static void next_secrets(struct tls *t, const char *client, const char *server,
                         const unsigned char *now)
{
    int hash = t->suite->hash;
    size_t size = (size_t)hash_size(hash);
    hkdf_expand_label(hash, t->setup->master, client, now, size,
                      t->out.secret, size);
    hkdf_expand_label(hash, t->setup->master, server, now, size,
                      t->in.secret, size);
}

/* 1.2: all of them at once. */
static void set_keys_12(struct tls *t)
{
    struct setup *s = t->setup;
    int size = cipher_key_size(t->suite->cipher);
    int iv = explicit_nonce(t) ? 4 : CIPHER_NONCE;
    unsigned char block[2 * (CIPHER_KEY_MAX + CIPHER_NONCE)], random[64];
    memcpy(random, s->their_random, 32);
    memcpy(random + 32, s->random, 32);
    prf_12(t->suite->hash, s->master, 48, "key expansion", random, 64,
           block, (size_t)(2 * (size + iv)));
    set_key(t, &t->out, block, block + 2 * size, iv);
    set_key(t, &t->in, block + size, block + 2 * size + iv, iv);
    t->in.encrypted = 0;        /* not before they say so */
    wipe(block, sizeof(block));
}

/* What proves that both have seen the same messages: `now` is all of them. */
static int finished_value(const struct tls *t, const struct flow *f,
                          const char *label, const unsigned char *now,
                          unsigned char out[HASH_MAX])
{
    int hash = t->suite->hash;
    size_t size = (size_t)hash_size(hash);
    unsigned char key[HASH_MAX];
    if (t->version == TLS_12) {
        prf_12(hash, t->setup->master, 48, label, now, size, out, 12);
        return 12;
    }
    hkdf_expand_label(hash, f->secret, "finished", "", 0, key, size);
    hmac(hash, key, size, now, size, out);
    wipe(key, sizeof(key));
    return (int)size;
}

static void send_finished(struct tls *t)
{
    unsigned char message[MESSAGE_HEAD + HASH_MAX], now[HASH_MAX];
    digest(t, now);
    int n = finished_value(t, &t->out, "client finished", now,
                           message + MESSAGE_HEAD);
    send_message(t, FINISHED, message, n);
}

/* A record that means nothing in 1.3, but there are things on the way that only
 * let through what looks like 1.2. */
static void send_change(struct tls *t)
{
    static const unsigned char one = 1;
    if (!t->setup->changed)
        send_record(t, CHANGE_CIPHER, &one, 1);
    t->setup->changed = 1;
}

/* ---- the first message --------------------------------------------------- */

static unsigned char *add_16(unsigned char *p, unsigned v)
{
    put_16(p, v);
    return p + 2;
}

static unsigned char *add(unsigned char *p, const void *bytes, size_t n)
{
    memcpy(p, bytes, n);
    return p + n;
}

static unsigned char *add_extension(unsigned char *p, unsigned number,
                                    unsigned n)
{
    return add_16(add_16(p, number), n);
}

/* Its record stays in out_bytes until the answer is there: only then we know
 * with which hash it is to be remembered. Nothing else is sent before that. */
static void send_hello(struct tls *t)
{
    static const unsigned char http[] = { 0, 9, 8, 'h', 't', 't', 'p',
                                          '/', '1', '.', '1' };
    struct setup *s = t->setup;
    unsigned char *message = t->out_bytes + t->out_end + HEAD, *list;
    unsigned char *p = message + MESSAGE_HEAD;
    size_t host = strlen(t->host);
    int share = s->share.ours_size;
    unsigned ip;
    if (host && t->host[host - 1] == '.')
        host--;

    p = add_16(p, TLS_12);
    p = add(p, s->random, 32);
    *p++ = 32;                  /* as if we had been here before: see */
    p = add(p, s->session, 32); /* send_change */
    p = add_16(p, sizeof(suites) / sizeof(suites[0]) * 2);
    for (int i = 0; i < COUNT(suites); i++)
        p = add_16(p, suites[i].number);
    *p++ = 1;                   /* no compression */
    *p++ = 0;

    list = p;
    p += 2;
    if (!net_address(t->host, &ip)) {
        p = add_extension(p, 0, (unsigned)host + 5);    /* server_name */
        p = add_16(p, (unsigned)host + 3);
        *p++ = 0;
        p = add_16(p, (unsigned)host);
        p = add(p, t->host, host);
    }
    p = add_extension(p, 10, sizeof(groups) + 2);
    p = add_16(p, sizeof(groups));
    for (int i = 0; i < COUNT(groups); i++)
        p = add_16(p, groups[i]);
    p = add_extension(p, 11, 2);        /* points: as they are */
    *p++ = 1;
    *p++ = 0;
    p = add_extension(p, 13, sizeof(schemes) / sizeof(schemes[0]) * 2 + 2);
    p = add_16(p, sizeof(schemes) / sizeof(schemes[0]) * 2);
    for (int i = 0; i < COUNT(schemes); i++)
        p = add_16(p, schemes[i].number);
    p = add_extension(p, 16, sizeof(http));
    p = add(p, http, sizeof(http));
    p = add_extension(p, 23, 0);        /* extended_master_secret */
    p = add_extension(p, 0xFF01, 1);    /* renegotiation_info */
    *p++ = 0;
    p = add_extension(p, 43, 5);        /* supported_versions */
    *p++ = 4;
    p = add_16(p, TLS_13);
    p = add_16(p, TLS_12);
    p = add_extension(p, 51, (unsigned)share + 6);
    p = add_16(p, (unsigned)share + 4);
    p = add_16(p, (unsigned)s->share.group);
    p = add_16(p, (unsigned)share);
    p = add(p, s->share.ours, (size_t)share);
    if (s->cookie.size) {
        p = add_extension(p, 44, (unsigned)s->cookie.size + 2);
        p = add_16(p, (unsigned)s->cookie.size);
        p = add(p, s->cookie.at, s->cookie.size);
    }
    put_16(list, (unsigned)(p - list - 2));
    send_message(t, CLIENT_HELLO, message, (int)(p - message - MESSAGE_HEAD));
    if (!t->version)            /* some old servers want to see 1.0 there */
        message[-3] = 1;
    t->state = WAIT_HELLO;
}

/* ---- reading a message --------------------------------------------------- */

/* What is left of one. As soon as something doesn't fit, it is bad, and all
 * that is taken after that is nothing. */
struct part {
    const unsigned char *at;
    unsigned left;
    int bad;
};

static const unsigned char *take(struct part *p, unsigned n)
{
    static const unsigned char nothing[32];     /* the most that anybody looks
                                                 * at without asking */
    const unsigned char *at = p->at;
    if (n > p->left)
        p->bad = 1;
    if (p->bad) {
        p->left = 0;
        return nothing;
    }
    p->at += n;
    p->left -= n;
    return at;
}

static unsigned take_number(struct part *p, int bytes)
{
    unsigned v = 0;
    const unsigned char *at = take(p, (unsigned)bytes);
    for (int i = 0; i < bytes; i++)
        v = v << 8 | at[i];
    return v;
}

/* Something of any size, which stands in front of it in so many bytes. */
static struct part take_part(struct part *p, int bytes)
{
    struct part in = { 0, take_number(p, bytes), 0 };
    in.at = take(p, in.left);
    if (p->bad)
        in.left = 0;
    return in;
}

/* All right, and nothing left over? */
static int is_done(const struct part *p)
{
    return !p->bad && !p->left;
}

/* Take the extensions to the end of the message: only those in `allowed`, each
 * once, and what is in them to found[]. Those that we don't know are allowed
 * only if `others` says so. Returns which there are, or -1 after a mistake. */
static int take_extensions(struct tls *t, struct part *p, int allowed,
                           int others, struct part found[EXTENSIONS])
{
    struct part list = take_part(p, 2);
    int there = 0;
    while (list.left) {
        unsigned number = take_number(&list, 2);
        struct part in = take_part(&list, 2);
        int i = 0;
        while (i < EXTENSIONS && extensions[i] != number)
            i++;
        if (list.bad)
            break;
        if (i == EXTENSIONS && others)
            continue;
        if (i == EXTENSIONS || !(allowed >> i & 1)) {
            broken(t, UNSUPPORTED_EXTENSION, "something we haven't asked for");
            return -1;
        }
        if (there >> i & 1) {
            broken(t, ILLEGAL_PARAMETER, "it says something twice");
            return -1;
        }
        there |= 1 << i;
        found[i] = in;
    }
    if (list.bad || !is_done(p)) {
        nonsense(t);
        return -1;
    }
    return there;
}

/* The number of an extension in found[]. */
static int bit(int which)
{
    int i = 0;
    while (which >> i != 1)
        i++;
    return i;
}

/* What several messages may say: 0 if it is wrong. */
static int common_is_right(struct tls *t, int there, struct part *found)
{
    if (there & SERVER_NAME && found[bit(SERVER_NAME)].left) {
        nonsense(t);
        return 0;
    }
    if (there & PROTOCOLS) {
        struct part *p = &found[bit(PROTOCOLS)], list = take_part(p, 2);
        struct part name = take_part(&list, 1);
        if (!is_done(p) || !is_done(&list) || !name.left) {
            nonsense(t);
            return 0;
        }
        if (name.left != 8 || memcmp(name.at, "http/1.1", 8) != 0) {
            broken(t, ILLEGAL_PARAMETER, "something we haven't asked for");
            return 0;
        }
    }
    return 1;
}

/* ---- the messages -------------------------------------------------------- */

/* HelloRetryRequest is a ServerHello with this in the place of the random
 * number: the SHA-256 of its name. */
static const unsigned char retry[32] = {
    0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11,
    0xBE, 0x1D, 0x8C, 0x02, 0x1E, 0x65, 0xB8, 0x91,
    0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB, 0x8C, 0x5E,
    0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C,
};

static const struct suite *find_suite(unsigned number, int version)
{
    for (int i = 0; i < COUNT(suites); i++)
        if (suites[i].number == number && suites[i].version == version)
            return &suites[i];
    return 0;
}

static int is_our_group(unsigned number)
{
    for (int i = 0; i < COUNT(groups); i++)
        if (groups[i] == number)
            return 1;
    return 0;
}

/* They want another share, or their cookie back. */
static void server_retries(struct tls *t, int there, struct part *found)
{
    struct setup *s = t->setup;
    unsigned group = 0;
    if (s->again) {
        broken(t, UNEXPECTED_MESSAGE, "a message out of turn");
        return;
    }
    if (there & COOKIE) {
        struct part *p = &found[bit(COOKIE)], in = take_part(p, 2);
        if (!is_done(p) || !in.left) {
            nonsense(t);
            return;
        }
        if (in.left > COOKIE_MAX) {
            broken(t, ILLEGAL_PARAMETER, "a cookie that is too large");
            return;
        }
        s->cookie.at = in.at;
        s->cookie.size = in.left;
    }
    if (there & SHARE) {
        struct part *p = &found[bit(SHARE)];
        group = take_number(p, 2);
        if (!is_done(p)) {
            nonsense(t);
            return;
        }
    }
    if ((there & SHARE && (!is_our_group(group) ||
                           group == (unsigned)s->share.group)) ||
        !(there & (SHARE | COOKIE))) {
        broken(t, ILLEGAL_PARAMETER, "it asks for what it has already");
        return;
    }

    /* From now on, our first message counts only as its hash. */
    unsigned char first[MESSAGE_HEAD + HASH_MAX] = { MESSAGE_HASH, 0, 0 };
    int size = hash_size(t->suite->hash);
    first[3] = (unsigned char)size;
    digest(t, first + MESSAGE_HEAD);
    hash_begin(&s->all, t->suite->hash);
    hash_add(&s->all, first, (size_t)(MESSAGE_HEAD + size));
    hash_add(&s->all, t->message, t->size);
    s->again = t->message;      /* the cookie is in there */
    t->message = 0;
    send_change(t);
    if (group) {
        exchange_begin(&s->share, (int)group);
        s->made = 0;
        t->state = MAKE_SHARE;
    } else {
        send_hello(t);
    }
}

static void hello_13(struct tls *t, int there, struct part *found)
{
    struct setup *s = t->setup;
    struct part *p = &found[bit(SHARE)];
    if (!(there & SHARE)) {
        broken(t, MISSING_EXTENSION, "it leaves something out");
        return;
    }
    unsigned group = take_number(p, 2);
    struct part theirs = take_part(p, 2);
    if (!is_done(p) || !theirs.left) {
        nonsense(t);
    } else if (group != (unsigned)s->share.group ||
               !exchange_with(&s->share, theirs.at, theirs.left)) {
        broken(t, ILLEGAL_PARAMETER, "a wrong number for the key");
    } else if (t->left) {
        /* What follows must be encrypted with what we shall find out. */
        broken(t, UNEXPECTED_MESSAGE, "a message out of turn");
    } else {
        hash_add(&s->all, t->message, t->size);
        t->state = MAKE_SECRET;
    }
}

static void hello_12(struct tls *t, int there, struct part *found)
{
    static const char downgrade[] = "DOWNGRD";
    struct setup *s = t->setup;
    if (memcmp(s->their_random + 24, downgrade, 7) == 0 &&
        s->their_random[31] <= 1) {
        fail(t, ILLEGAL_PARAMETER, TLS_UNPROVEN, "somebody in between wants us "
             "to use older encryption than both of us know");
        return;
    }
    if (!common_is_right(t, there, found))
        return;
    /* Who doesn't know this one lets others put something in front of what we
     * say. */
    struct part *p = &found[bit(RENEGOTIATION)];
    if (!(there & RENEGOTIATION)) {
        fail(t, HANDSHAKE_FAILURE, TLS_FOREIGN,
             "it only has old encryption that isn't safe");
        return;
    }
    if (p->left != 1 || *p->at) {
        broken(t, HANDSHAKE_FAILURE, "it goes on with something old");
        return;
    }
    if (there & POINTS) {
        struct part list = take_part(p = &found[bit(POINTS)], 1);
        int plain = 0;
        while (list.left)
            plain |= take_number(&list, 1) == 0;
        if (!is_done(p) || !plain) {
            nonsense(t);
            return;
        }
    }
    if (there & MASTER && found[bit(MASTER)].left) {
        nonsense(t);
        return;
    }
    s->extended = there & MASTER;
    hash_add(&s->all, t->message, t->size);
    t->state = WAIT_CERTIFICATE;
}

static void server_hello(struct tls *t, struct part *p)
{
    struct setup *s = t->setup;
    struct part found[EXTENSIONS];
    unsigned legacy = take_number(p, 2);
    memcpy(s->their_random, take(p, 32), 32);
    struct part session = take_part(p, 1);
    unsigned number = take_number(p, 2), packed = take_number(p, 1);
    int same = session.left == 32 && memcmp(session.at, s->session, 32) == 0;
    int again = memcmp(s->their_random, retry, 32) == 0, there = 0;
    if (p->bad || session.left > 32) {
        nonsense(t);
        return;
    }
    if (legacy != TLS_12) {
        fail(t, PROTOCOL_VERSION, TLS_FOREIGN,
             "it only has old encryption that isn't safe");
        return;
    }
    /* In 1.2 some repeat what we have said about groups; that means nothing. */
    if (p->left && (there = take_extensions(t, p, SERVER_NAME | GROUPS |
                    POINTS | PROTOCOLS | MASTER | VERSIONS | COOKIE | SHARE |
                    RENEGOTIATION, 0, found)) < 0)
        return;

    int version = TLS_12, allowed = SERVER_NAME | GROUPS | POINTS | PROTOCOLS |
                                    MASTER | RENEGOTIATION;
    if (there & VERSIONS) {
        struct part *in = &found[bit(VERSIONS)];
        version = (int)take_number(in, 2);
        if (!is_done(in)) {
            nonsense(t);
            return;
        }
        allowed = again ? VERSIONS | SHARE | COOKIE : VERSIONS | SHARE;
    }
    const struct suite *suite = find_suite(number, version);
    if ((there & VERSIONS && version != TLS_13) || !suite || packed ||
        (version == TLS_13) != same || (version == TLS_12 && again) ||
        (t->version && (version != t->version || suite != t->suite))) {
        broken(t, ILLEGAL_PARAMETER, "it chooses what we haven't offered");
        return;
    }
    if (there & ~allowed) {
        broken(t, UNSUPPORTED_EXTENSION, "something we haven't asked for");
        return;
    }
    t->version = version;
    if (!t->suite) {
        t->suite = suite;
        hash_begin(&s->all, suite->hash);
        hash_add(&s->all, t->out_bytes + HEAD, get_16(t->out_bytes + 3));
    }
    if (again)
        server_retries(t, there, found);
    else if (version == TLS_13)
        hello_13(t, there, found);
    else
        hello_12(t, there, found);
}

static void encrypted_extensions(struct tls *t, struct part *p)
{
    struct part found[EXTENSIONS];
    int there = take_extensions(t, p, SERVER_NAME | GROUPS | PROTOCOLS, 0,
                                found);
    if (there < 0 || !common_is_right(t, there, found))
        return;
    if (there & GROUPS) {
        struct part *in = &found[bit(GROUPS)], list = take_part(in, 2);
        if (!is_done(in) || !list.left || list.left % 2) {
            nonsense(t);
            return;
        }
    }
    t->state = WAIT_CERTIFICATE;
}

/* We have none, and say so later. */
static void certificate_request(struct tls *t, struct part *p)
{
    struct part list, one, found[EXTENSIONS];
    if (t->setup->asked++) {
        broken(t, UNEXPECTED_MESSAGE, "a message out of turn");
        return;
    }
    if (t->version == TLS_13) {
        one = take_part(p, 1);
        if (one.left) {
            broken(t, ILLEGAL_PARAMETER, "a question out of place");
            return;
        }
        int there = take_extensions(t, p, SCHEMES, 1, found);
        if (there < 0)
            return;
        if (!(there & SCHEMES)) {
            broken(t, MISSING_EXTENSION, "it leaves something out");
            return;
        }
        p = &found[bit(SCHEMES)];
        list = take_part(p, 2);
        if (!is_done(p) || !list.left || list.left % 2)
            nonsense(t);
        return;
    }
    one = take_part(p, 1);
    struct part ways = take_part(p, 2);
    list = take_part(p, 2);
    while (list.left)
        one.bad |= !take_part(&list, 2).left;
    if (!is_done(p) || list.bad || one.bad || !one.left || !ways.left ||
        ways.left % 2)
        nonsense(t);
}

static void certificates(struct tls *t, struct part *p)
{
    struct setup *s = t->setup;
    struct machine m;
    struct date now;
    if (t->version == TLS_13 && take_part(p, 1).left) {
        broken(t, ILLEGAL_PARAMETER, "an answer out of place");
        return;
    }
    if (machine_info(&m) < 0 || !date_set(&now, m.year, m.month, m.day, m.hour,
                                          m.minute, m.second)) {
        fail(t, INTERNAL_ERROR, TLS_BROKEN, "its certificate can't be "
             "checked, as this computer's clock doesn't know the day");
        return;
    }
    chain_begin(&s->chain, t->host, &now);
    struct part list = take_part(p, 3);
    while (list.left) {
        struct part one = take_part(&list, 3);
        struct part more = { 0, 0, 0 };
        if (t->version == TLS_13)
            more = take_part(&list, 2);
        if (!one.left)
            list.bad = 1;
        if (list.bad)
            break;
        if (more.left) {
            broken(t, UNSUPPORTED_EXTENSION, "something we haven't asked for");
            return;
        }
        chain_add(&s->chain, one.at, one.left);
    }
    if (list.bad || !is_done(p)) {
        nonsense(t);
        return;
    }
    s->certificates = t->message;       /* they are still in there */
    t->message = 0;
    t->state = CHECK_CHAIN;
}

/* What they have signed to prove that the certificate is theirs, and how. */
static void begin_proof(struct tls *t, struct part *p, const void *what,
                        size_t size)
{
    struct setup *s = t->setup;
    const struct certificate *own = &s->chain.sent[0];
    unsigned number = take_number(p, 2);
    struct part in = take_part(p, 2);
    struct bytes signature = { in.at, in.left };
    unsigned char result[HASH_MAX];
    struct hash hash;
    int i = 0;
    if (!is_done(p)) {
        nonsense(t);
        return;
    }
    while (i < COUNT(schemes) && schemes[i].number != number)
        i++;
    if (i < COUNT(schemes) &&
        !(t->version == TLS_13 && (schemes[i].key != own->key ||
                                   schemes[i].padding == PADDING_PKCS1))) {
        struct scheme how = { schemes[i].hash, schemes[i].padding };
        hash_begin(&hash, how.hash);
        hash_add(&hash, what, size);
        hash_end(&hash, result);
        if (certificate_check(&s->proof, own, &how, result, &signature)) {
            t->state = CHECK_PROOF;
            return;
        }
    }
    broken(t, ILLEGAL_PARAMETER, "a signature that we haven't offered");
}

/* 1.3: all messages until now. */
static void certificate_verify(struct tls *t, struct part *p)
{
    static const char says[] = "TLS 1.3, server CertificateVerify";
    unsigned char what[64 + sizeof(says) + HASH_MAX];
    size_t size = (size_t)hash_size(t->suite->hash);
    memset(what, ' ', 64);
    memcpy(what + 64, says, sizeof(says));      /* with the 0 */
    memcpy(what + 64 + sizeof(says), t->setup->before, size);
    begin_proof(t, p, what, 64 + sizeof(says) + size);
}

/* 1.2: the random numbers, and their public value. */
static void server_key_exchange(struct tls *t, struct part *p)
{
    struct setup *s = t->setup;
    unsigned char what[64 + 4 + PUBLIC_MAX];
    const unsigned char *from = p->at;
    unsigned kind = take_number(p, 1);
    int group = (int)take_number(p, 2);
    struct part theirs = take_part(p, 1);
    if (p->bad) {
        nonsense(t);
        return;
    }
    if (kind != 3 || !is_our_group((unsigned)group) || !theirs.left ||
        theirs.left > PUBLIC_MAX ||
        (s->chain.sent[0].key == KEY_RSA) != t->suite->rsa) {
        broken(t, ILLEGAL_PARAMETER, "it chooses what we haven't offered");
        return;
    }
    /* If it isn't the group for which we have a share already. */
    if (group != s->share.group) {
        exchange_begin(&s->share, group);
        s->made = 0;
    }
    memcpy(s->theirs, theirs.at, theirs.left);
    s->theirs_size = (int)theirs.left;
    memcpy(what, s->random, 32);
    memcpy(what + 32, s->their_random, 32);
    memcpy(what + 64, from, 4 + theirs.left);
    begin_proof(t, p, what, 64 + 4 + theirs.left);
}

/* There is nothing in it. */
static void server_hello_done(struct tls *t, struct part *p)
{
    (void)p;
    t->state = MAKE_OTHER_SHARE;
}

/* The connection is there. */
static void open_up(struct tls *t)
{
    struct setup *s = t->setup;
    chain_end(&s->chain);
    free(s->again);
    free(s->certificates);
    wipe(s, sizeof(*s));
    free(s);
    t->setup = 0;
    t->state = OPEN;
}

static void finished(struct tls *t, struct part *p)
{
    unsigned char right[HASH_MAX], nobody[MESSAGE_HEAD + 4] = { 0 };
    int n = finished_value(t, &t->in, "server finished", t->setup->before,
                           right);
    if (p->left != (unsigned)n) {
        nonsense(t);
        return;
    }
    if (!same_bytes(p->at, right, (size_t)n)) {
        broken(t, DECRYPT_ERROR, "somebody has changed what we said");
        return;
    }
    if (t->version == TLS_12) {
        open_up(t);
        return;
    }
    if (t->left) {
        broken(t, UNEXPECTED_MESSAGE, "a message out of turn");
        return;
    }
    /* What we answer is still encrypted with the old keys, and the new ones
     * don't depend on it. */
    unsigned char now[HASH_MAX];
    digest(t, now);
    next_master(t, 0, 0);
    send_change(t);
    if (t->setup->asked)
        send_message(t, CERTIFICATE, nobody, 4);
    send_finished(t);
    next_secrets(t, "c ap traffic", "s ap traffic", now);
    next_key(t, &t->out);
    next_key(t, &t->in);
    open_up(t);
}

/* For coming back without a certificate: we don't. */
static void new_session_ticket(struct tls *t, struct part *p)
{
    struct part found[EXTENSIONS];
    take(p, 8);
    take_part(p, 1);
    if (!take_part(p, 2).left)
        p->bad = 1;
    if (take_extensions(t, p, 0, 1, found) < 0)
        return;
}

static void key_update(struct tls *t, struct part *p)
{
    unsigned wants = take_number(p, 1);
    if (!is_done(p)) {
        nonsense(t);
    } else if (wants > 1) {
        broken(t, ILLEGAL_PARAMETER, "a message that makes no sense");
    } else if (t->left) {
        broken(t, UNEXPECTED_MESSAGE, "a message out of turn");
    } else {
        update_key(t, &t->in);
        t->must_update |= (int)wants;
    }
}

/* 1.2: they want to begin once more. We don't, and as long as they can live with
 * that, all goes on. */
static void hello_request(struct tls *t, struct part *p)
{
    static const unsigned char no[] = { 1, NO_RENEGOTIATION };
    (void)p;
    if (t->warnings++ == WARNINGS) {
        broken(t, UNEXPECTED_MESSAGE, "a question too many");
    } else if (!t->out_end) {
        send_record(t, ALERT, no, sizeof(no));
        flush(t);
    }
}

/* Which message may come when, and how large it may be. */
static const struct {
    enum state state;
    int version;                /* 0: either */
    int kind;
    unsigned most;
    void (*handle)(struct tls *t, struct part *p);
} messages[] = {
    { WAIT_HELLO,       0,      SERVER_HELLO,         4096,  server_hello },
    { WAIT_EXTENSIONS,  TLS_13, ENCRYPTED_EXTENSIONS, 4096,
      encrypted_extensions },
    { WAIT_CERTIFICATE, TLS_13, CERTIFICATE_REQUEST,  32768,
      certificate_request },
    { WAIT_CERTIFICATE, 0,      CERTIFICATE,          65536, certificates },
    { WAIT_PROOF,       TLS_13, CERTIFICATE_VERIFY,   1024,
      certificate_verify },
    { WAIT_PROOF,       TLS_12, SERVER_KEY_EXCHANGE,  1024,
      server_key_exchange },
    { WAIT_DONE,        TLS_12, CERTIFICATE_REQUEST,  32768,
      certificate_request },
    { WAIT_DONE,        TLS_12, SERVER_HELLO_DONE,    0,
      server_hello_done },
    { WAIT_FINISHED,    0,      FINISHED,             HASH_MAX, finished },
    { OPEN,             TLS_13, NEW_SESSION_TICKET,   32768,
      new_session_ticket },
    { OPEN,             TLS_13, KEY_UPDATE,           1,     key_update },
    { OPEN,             TLS_12, HELLO_REQUEST,        0,     hello_request },
};

/* Is the message with this head one that may come now? Returns its place in the
 * list. */
static int find_message(struct tls *t)
{
    for (int i = 0; i < COUNT(messages); i++)
        if (messages[i].state == t->state && messages[i].kind == t->head[0] &&
            (!messages[i].version || messages[i].version == t->version))
            return i;
    return -1;
}

/* All messages of the greeting count for its last ones. But not that of the
 * server's choice: before that, nobody knows with which hash. */
static int is_remembered(const struct tls *t)
{
    return t->setup && t->state != WAIT_HELLO;
}

/* Take what this record has of a message, or a piece of that: a hash takes as
 * long as decrypting does. */
static void take_handshake(struct tls *t)
{
    while (t->got < MESSAGE_HEAD && t->left) {
        t->head[t->got++] = *t->data++;
        t->left--;
    }
    if (t->got < MESSAGE_HEAD)
        return;
    int i = find_message(t);
    if (i < 0) {
        broken(t, UNEXPECTED_MESSAGE, "a message out of turn");
        return;
    }
    if (!t->message) {
        unsigned n = (unsigned)t->head[1] << 16 | get_16(t->head + 2);
        if (n > messages[i].most) {
            broken(t, ILLEGAL_PARAMETER, "a message that is too long");
            return;
        }
        t->size = MESSAGE_HEAD + n;
        t->message = malloc(t->size);
        if (!t->message) {
            no_memory(t);
            return;
        }
        memcpy(t->message, t->head, MESSAGE_HEAD);
        if (is_remembered(t)) {
            digest(t, t->setup->before);
            hash_add(&t->setup->all, t->head, MESSAGE_HEAD);
        }
    }
    unsigned n = t->size - t->got;
    if (n > (unsigned)t->left)
        n = (unsigned)t->left;
    if (n > COST_MAX)
        n = COST_MAX;
    memcpy(t->message + t->got, t->data, n);
    if (is_remembered(t))
        hash_add(&t->setup->all, t->data, n);
    t->got += n;
    t->data += n;
    t->left -= (int)n;
    t->cost += (int)n;
    if (t->got < t->size)
        return;

    struct part p = { t->message + MESSAGE_HEAD, t->size - MESSAGE_HEAD, 0 };
    messages[i].handle(t, &p);
    free(t->message);           /* unless somebody has kept it */
    t->message = 0;
    t->got = 0;
}

/* ---- other records ------------------------------------------------------- */

static void take_change(struct tls *t)
{
    if (t->left != 1 || *t->data != 1 || t->got) {
        broken(t, UNEXPECTED_MESSAGE, "a message out of turn");
    } else if (t->version == TLS_12 && t->state == WAIT_CHANGE) {
        t->in.encrypted = 1;
        t->state = WAIT_FINISHED;
    } else if (t->version == TLS_12 || t->state >= OPEN) {
        broken(t, UNEXPECTED_MESSAGE, "a message out of turn");
    }
    t->left = 0;                /* it means nothing in 1.3, also before they
                                 * have chosen that */
}

static void take_alert(struct tls *t)
{
    int level = t->data[0], what = t->left == 2 ? t->data[1] : -1;
    char why[64];
    t->left = 0;
    if (what < 0 || t->got) {
        broken(t, UNEXPECTED_MESSAGE, "a message out of turn");
        return;
    }
    if (what == CLOSE_NOTIFY && t->state == OPEN) {
        t->state = ENDED;
        return;
    }
    if (t->version == TLS_13 ? what == USER_CANCELED
                             : level == 1 && what != CLOSE_NOTIFY) {
        if (t->warnings++ == WARNINGS)
            broken(t, UNEXPECTED_MESSAGE, "a warning too many");
        return;
    }
    int early = !t->suite, asked = t->setup && t->setup->asked;
    if (what == CLOSE_NOTIFY) {
        hung_up(t, 0);
        return;
    }
    if (early && (what == HANDSHAKE_FAILURE || what == INSUFFICIENT_SECURITY)) {
        fail(t, NO_ALERT, TLS_FOREIGN,
             "it knows no encryption that OctoOS knows");
        return;
    }
    if (early && what == PROTOCOL_VERSION) {
        fail(t, NO_ALERT, TLS_FOREIGN,
             "it only has old encryption that isn't safe");
        return;
    }
    if (what == UNRECOGNIZED_NAME) {
        fail(t, NO_ALERT, TLS_BROKEN, "it doesn't know this name");
        return;
    }
    if (what == CERTIFICATE_REQUIRED || (asked && what == HANDSHAKE_FAILURE)) {
        fail(t, NO_ALERT, TLS_BROKEN,
             "it only talks to those who have a certificate themselves");
        return;
    }
    if (t->state == OPEN && what == HANDSHAKE_FAILURE) {
        fail(t, NO_ALERT, TLS_BROKEN, "it insists on beginning the encryption "
             "anew, and OctoOS doesn't do that");
        return;
    }
    snprintf(why, sizeof(why), "it has broken off the encryption (alert %d)",
             what);
    fail(t, NO_ALERT, TLS_BROKEN, why);
}

/* ---- records that come --------------------------------------------------- */

/* Get more bytes. 0 if there are none now. */
static int fill(struct tls *t)
{
    if (t->looked++)
        return 0;               /* once in a call is enough */
    if (t->pos) {
        memmove(t->bytes, t->bytes + t->pos, (size_t)(t->end - t->pos));
        t->end -= t->pos;
        t->pos = 0;
    }
    int n = net_wait(CAN_READ(t->sock), 0);
    if (!n)
        return 0;
    if (n > 0)
        n = read(t->sock, t->bytes + t->end,
                 (int)sizeof(t->bytes) - t->end);
    if (n > 0) {
        t->end += n;
        t->heard = ticks();
    } else if (!n && t->state == OPEN) {
        fail(t, NO_ALERT, TLS_CUT, "the connection ended too early");
    } else if (!n || n == NET_RESET) {
        hung_up(t, n);
    } else {
        fail(t, NO_ALERT, TLS_BROKEN, net_error(n));
    }
    return 1;
}

/* What the record at pos says about its size, or -1. */
static int record_size(struct tls *t)
{
    const unsigned char *p = t->bytes + t->pos;
    int n = (int)get_16(p + 3);
    if (p[0] < CHANGE_CIPHER || p[0] > DATA || p[1] != 3) {
        if (!t->version)
            fail(t, UNEXPECTED_MESSAGE, TLS_FOREIGN,
                 "what it says isn't encryption");
        else
            broken(t, UNEXPECTED_MESSAGE, "a record that makes no sense");
        return -1;
    }
    if (n > RECORD_MAX + (t->in.encrypted ? RECORD_MORE : 0)) {
        broken(t, RECORD_OVERFLOW, "a record that is too long");
        return -1;
    }
    return n;
}

/* The next piece of the record, which is there. */
static void decrypt(struct tls *t, int size)
{
    unsigned char *p = t->bytes + t->pos;
    int more = explicit_nonce(t), n = size - more - CIPHER_TAG;
    unsigned char *text = p + HEAD + more;
    unsigned char nonce[CIPHER_NONCE], extra[13];
    if (t->opening < 0) {
        if (n < (t->version == TLS_13)) {
            broken(t, DECODE_ERROR, "a record that is too short");
            return;
        }
        int extra_size = prepare(t, &t->in, p, n, nonce, extra);
        unseal_begin(&t->in.cipher, nonce, extra, (size_t)extra_size);
        t->opening = 0;
        t->cost += COST_RECORD;
    }
    int piece = n - t->opening, most = COST_MAX / 2 / cost_of_byte(t);
    if (piece > most)
        piece = most;
    if (piece)
        unseal_add(&t->in.cipher, text + t->opening, (size_t)piece);
    t->opening += piece;
    t->cost += piece * cost_of_byte(t);
    if (t->opening < n)
        return;

    t->opening = -1;
    if (!unseal_end(&t->in.cipher, text + n)) {
        wipe(text, (size_t)n);
        broken(t, BAD_RECORD_MAC, "somebody has changed what it said");
        return;
    }
    t->in.number++;
    t->kind = p[0];
    if (t->version == TLS_13) {         /* what it is stands at its end */
        while (n && !text[n - 1])
            n--;
        t->kind = n ? text[--n] : 0;
        if (t->kind < ALERT || t->kind > DATA) {
            broken(t, UNEXPECTED_MESSAGE, "a record that makes no sense");
            return;
        }
    }
    if (n > RECORD_MAX) {
        broken(t, RECORD_OVERFLOW, "a record that is too long");
        return;
    }
    t->data = text;
    t->left = n;
}

/* Get the next record, or a piece of it. 0 if there is nothing to be had. */
static int next_record(struct tls *t)
{
    int size = 0;
    if (t->end - t->pos >= HEAD && (size = record_size(t)) < 0)
        return 1;
    if (t->end - t->pos < HEAD + size || t->end - t->pos < HEAD)
        return fill(t);
    if (t->in.encrypted) {
        int kind = t->bytes[t->pos];
        /* The only one in 1.3 that may still come as it is. */
        if (t->version == TLS_12 || kind == DATA) {
            decrypt(t, size);
            return 1;
        }
        if (kind != CHANGE_CIPHER) {
            broken(t, UNEXPECTED_MESSAGE, "a record that isn't encrypted");
            return 1;
        }
    }
    t->kind = t->bytes[t->pos];
    t->data = t->bytes + t->pos + HEAD;
    t->left = size;
    t->cost += COST_RECORD;
    return 1;
}

/* Go on with the record that is there. */
static void take_record(struct tls *t)
{
    if (t->kind != DATA && !t->left) {
        broken(t, UNEXPECTED_MESSAGE, "a record with nothing in it");
        return;
    }
    if (t->kind == HANDSHAKE)
        take_handshake(t);
    else if (t->kind == ALERT)
        take_alert(t);
    else if (t->kind == CHANGE_CIPHER)
        take_change(t);
    else if (t->state != OPEN || t->got)
        broken(t, UNEXPECTED_MESSAGE, "a message out of turn");
}

/* ---- what has to be computed --------------------------------------------- */

/* 1.3: both of us know the secret. */
static void use_secret_13(struct tls *t)
{
    struct setup *s = t->setup;
    int hash = t->suite->hash;
    unsigned char now[HASH_MAX] = { 0 };
    hkdf_extract(hash, "", 0, now, (size_t)hash_size(hash), s->master);
    next_master(t, s->share.secret, s->share.secret_size);
    digest(t, now);
    next_secrets(t, "c hs traffic", "s hs traffic", now);
    next_key(t, &t->in);
    next_key(t, &t->out);
    t->state = WAIT_EXTENSIONS;
}

/* 1.2: the same. */
static void use_secret_12(struct tls *t)
{
    struct setup *s = t->setup;
    int hash = t->suite->hash, n = s->share.ours_size;
    unsigned char message[MESSAGE_HEAD + 1 + PUBLIC_MAX], seed[HASH_MAX];
    if (s->asked) {
        memset(message + MESSAGE_HEAD, 0, 3);
        send_message(t, CERTIFICATE, message, 3);
    }
    message[MESSAGE_HEAD] = (unsigned char)n;
    memcpy(message + MESSAGE_HEAD + 1, s->share.ours, (size_t)n);
    send_message(t, CLIENT_KEY_EXCHANGE, message, 1 + n);
    if (s->extended) {
        digest(t, seed);
        prf_12(hash, s->share.secret, (size_t)s->share.secret_size,
               "extended master secret", seed, (size_t)hash_size(hash),
               s->master, 48);
    } else {
        memcpy(seed, s->random, 32);
        memcpy(seed + 32, s->their_random, 32);
        prf_12(hash, s->share.secret, (size_t)s->share.secret_size,
               "master secret", seed, 64, s->master, 48);
    }
    t->state = MAKE_KEYS;       /* only then, or this would take too long */
}

/* A step of the long work that this state is about. */
static void compute(struct tls *t)
{
    struct setup *s = t->setup;
    int done;
    t->cost += COST_STEP;
    switch (t->state) {
    case MAKE_SHARE:
        if (exchange_step(&s->share) != CRYPTO_BUSY) {
            s->made = 1;
            send_hello(t);
        }
        break;
    case MAKE_OTHER_SHARE:
        if (!s->made)
            s->made = exchange_step(&s->share) != CRYPTO_BUSY;
        else if (exchange_with(&s->share, s->theirs, (size_t)s->theirs_size))
            t->state = MAKE_SECRET;
        else
            broken(t, ILLEGAL_PARAMETER, "a wrong number for the key");
        break;
    case MAKE_SECRET:
        done = exchange_step(&s->share);
        if (done == CRYPTO_BUSY)
            break;
        if (!done)
            broken(t, ILLEGAL_PARAMETER, "a wrong number for the key");
        else if (t->version == TLS_13)
            use_secret_13(t);
        else
            use_secret_12(t);
        wipe(&s->share, sizeof(s->share));
        break;
    case MAKE_KEYS:
        send_change(t);
        set_keys_12(t);
        send_finished(t);
        t->state = WAIT_CHANGE;
        break;
    case CHECK_CHAIN:
        done = chain_step(&s->chain);
        if (done == CRYPTO_BUSY)
            break;
        chain_end(&s->chain);
        if (done)
            t->state = WAIT_PROOF;
        else                    /* it can also be our own fault */
            fail(t, s->chain.alert, s->chain.no_memory ? TLS_NO_MEMORY :
                 s->chain.alert == INTERNAL_ERROR ? TLS_BROKEN : TLS_UNPROVEN,
                 s->chain.why);
        break;
    default:                    /* CHECK_PROOF */
        done = check_step(&s->proof);
        if (done == CRYPTO_BUSY)
            break;
        if (done)
            t->state = t->version == TLS_13 ? WAIT_FINISHED : WAIT_DONE;
        else
            fail(t, DECRYPT_ERROR, TLS_UNPROVEN,
                 "it can't prove that the certificate is its own");
        break;
    }
}

/* Take the record away if nothing is left of it. */
static void end_record(struct tls *t)
{
    if (!t->left && t->state != FAILED) {
        t->pos += HEAD + (int)get_16(t->bytes + t->pos + 3);
        t->kind = 0;
    }
}

/* Go on until there is something to read, or an end: then 1. 0 if there is
 * nothing to do now, or no more time in this call. */
static int work(struct tls *t)
{
    t->cost = t->looked = t->busy = 0;
    for (;;) {
        if (t->state >= ENDED ||
            (t->state == OPEN && t->kind == DATA && t->left && !t->got))
            return 1;
        if (t->cost >= COST_MAX) {
            t->busy = 1;
            return 0;
        }
        if (!flush(t) && t->state != OPEN)
            return 0;
        switch (t->state) {
        case MAKE_SHARE:
        case MAKE_OTHER_SHARE:
        case MAKE_SECRET:
        case MAKE_KEYS:
        case CHECK_CHAIN:
        case CHECK_PROOF:
            compute(t);
            break;
        default:
            if (!t->kind) {
                if (!next_record(t))
                    return 0;
            } else {
                take_record(t);
                end_record(t);
            }
        }
    }
}

/* ---- for the caller ------------------------------------------------------ */

struct tls *tls_open(int sock, const char *host)
{
    struct tls *t = malloc(sizeof(*t));
    struct setup *s = malloc(sizeof(*s));
    if (!t || !s || strlen(host) >= sizeof(t->host)) {
        free(t);
        free(s);
        return 0;
    }
    memset(t, 0, offsetof(struct tls, out_bytes));
    memset(s, 0, sizeof(*s));
    memcpy(t->host, host, strlen(host));
    t->sock = sock;
    t->setup = s;
    t->opening = -1;
    t->heard = ticks();
    random_bytes(s->random, sizeof(s->random));
    random_bytes(s->session, sizeof(s->session));
    exchange_begin(&s->share, GROUP_X25519);
    return t;
}

int tls_read(struct tls *t, void *buf, int n)
{
    if (!work(t))
        return TLS_LATER;
    if (t->state != OPEN)
        return t->state == ENDED ? 0 : -1;
    if (n > t->left)
        n = t->left;
    memcpy(buf, t->data, (size_t)n);
    t->data += n;
    t->left -= n;
    end_record(t);
    return n;
}

int tls_write(struct tls *t, const void *buf, int n)
{
    static const unsigned char update[] = { KEY_UPDATE, 0, 0, 1, 0 };
    if (t->state < OPEN)
        work(t);
    else
        t->busy = 0;
    if (t->state == ENDED)
        fail(t, NO_ALERT, TLS_CUT, "it has hung up");
    if (t->state == FAILED)
        return -1;
    if (t->state != OPEN || !flush(t))
        return TLS_LATER;
    if (t->must_update) {
        send_record(t, HANDSHAKE, update, sizeof(update));
        update_key(t, &t->out);
        t->must_update = 0;
    }
    if (n > WRITE_MAX / cost_of_byte(t))
        n = WRITE_MAX / cost_of_byte(t);
    send_record(t, DATA, buf, n);
    flush(t);
    return n;
}

unsigned tls_wants(const struct tls *t)
{
    unsigned wants = t->out_end ? CAN_WRITE(t->sock) : 0;
    if (t->busy)
        return TLS_BUSY;
    return t->state == OPEN || !wants ? wants | CAN_READ(t->sock) : wants;
}

unsigned tls_heard(const struct tls *t)
{
    return t->heard;
}

const char *tls_error(const struct tls *t)
{
    return t->why;
}

enum tls_trouble tls_trouble(const struct tls *t)
{
    return t->trouble;
}

void tls_close(struct tls *t)
{
    static const unsigned char bye[] = { 1, CLOSE_NOTIFY };
    if (!t)
        return;
    if ((t->state == OPEN || t->state == ENDED) && !t->out_end) {
        send_record(t, ALERT, bye, sizeof(bye));
        flush(t);
    }
    if (t->setup)
        open_up(t);             /* gives all of that back */
    free(t->message);
    wipe(t, sizeof(*t));
    free(t);
}
