/* jrun - starts Java programs.
 *
 *   jrun -jar program.jar [arguments]
 *   jrun -cp classes MainClass [arguments]
 *
 * EXTRA_JVM_OPTS and EXTRA_CLASSPATH come from EV3BOOT.INI through ev3_init. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>

/* ==================================================================== */
/* Mini inflate (DEFLATE, RFC 1951) — puff-style, purely for reading        */
/* manifestu z JARu (small data, output do predznameho bufferu).          */
/* ==================================================================== */
typedef struct {
    const unsigned char *in; /* vstup                                 */
    size_t inlen, incnt; /* length, position                          */
    int bitbuf, bitcnt; /* bit buffer memory (LSB first)   */
    unsigned char *out; /* output buffer                        */
    size_t outlen, outcnt; /* jeho size / current position        */
} inflate_t;

static int inf_bits(inflate_t *s, int need) {
    long val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->incnt == s->inlen) return -1;
        val |= (long) (s->in[s->incnt++]) << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = (int) (val >> need);
    s->bitcnt -= need;
    return (int) (val & ((1L << need) - 1));
}

typedef struct {
    short count[16];
    short symbol[288];
} huff_t;

static int h_decode(inflate_t *s, const huff_t *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        int b = inf_bits(s, 1);
        if (b < 0) return -1;
        code |= b;
        int cnt = h->count[len];
        if (code - cnt < first)
            return h->symbol[index + (code - first)];
        index += cnt;
        first += cnt;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int h_build(huff_t *h, const short *length, int n) {
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) h->count[length[i]]++;
    if (h->count[0] == n) return 0;
    int left = 1;
    for (int i = 1; i < 16; i++) {
        left <<= 1;
        left -= h->count[i];
        if (left < 0) return -1;
    }
    short offs[16];
    offs[1] = 0;
    for (int i = 1; i < 15; i++) offs[i + 1] = offs[i] + h->count[i];
    for (int i = 0; i < n; i++)
        if (length[i]) h->symbol[offs[length[i]]++] = (short) i;
    return 0;
}

static const short LBASE[] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const short LEXT[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const short DBASE[] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
    8193, 12289, 16385, 24577
};
static const short DEXT[] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static int inf_put(inflate_t *s, unsigned char c) {
    if (s->outcnt >= s->outlen) return -1;
    s->out[s->outcnt++] = c;
    return 0;
}

static int inf_copy(inflate_t *s, unsigned dist, unsigned len) {
    if (dist > s->outcnt) return -1;
    size_t from = s->outcnt - dist;
    while (len--) {
        if (inf_put(s, s->out[from++])) return -1;
    }
    return 0;
}

static int inf_codes(inflate_t *s, const huff_t *lencode, const huff_t *distcode) {
    for (;;) {
        int sym = h_decode(s, lencode);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (inf_put(s, (unsigned char) sym)) return -1;
        } else if (sym == 256) {
            return 0;
        } else {
            sym -= 257;
            if (sym >= 29) return -1;
            int len = LBASE[sym] + inf_bits(s, LEXT[sym]);
            int dsym = h_decode(s, distcode);
            if (dsym < 0 || dsym >= 30) return -1;
            int dist = DBASE[dsym] + inf_bits(s, DEXT[dsym]);
            if (dist < 1) return -1;
            if (inf_copy(s, (unsigned) dist, (unsigned) len)) return -1;
        }
    }
}

static int inf_fixed(inflate_t *s) {
    huff_t lencode, distcode;
    short lengths[288];
    int i = 0;
    for (; i < 144; i++) lengths[i] = 8;
    for (; i < 256; i++) lengths[i] = 9;
    for (; i < 280; i++) lengths[i] = 7;
    for (; i < 288; i++) lengths[i] = 8;
    if (h_build(&lencode, lengths, 288)) return -1;
    for (i = 0; i < 30; i++) lengths[i] = 5;
    if (h_build(&distcode, lengths, 30)) return -1;
    return inf_codes(s, &lencode, &distcode);
}

static int inf_dynamic(inflate_t *s) {
    static const short lensym[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    huff_t lencode, distcode;
    short lengths[320];
    int nlen = inf_bits(s, 5) + 257;
    if (nlen < 0 || nlen > 286) return -1;
    int ndist = inf_bits(s, 5) + 1;
    if (ndist < 0 || ndist > 30) return -1;
    int ncode = inf_bits(s, 4) + 4;
    if (ncode < 0) return -1;
    short clens[19] = {0};
    for (int i = 0; i < ncode; i++) {
        int b = inf_bits(s, 3);
        if (b < 0) return -1;
        clens[lensym[i]] = (short) b;
    }
    huff_t clencode;
    if (h_build(&clencode, clens, 19)) return -1;
    int i = 0;
    while (i < nlen + ndist) {
        int sym = h_decode(s, &clencode);
        if (sym < 0) return -1;
        if (sym < 16) {
            lengths[i++] = (short) sym;
        } else {
            int len = 0, cnt;
            if (sym == 16) {
                if (i == 0) return -1;
                len = lengths[i - 1];
                cnt = inf_bits(s, 2);
                if (cnt < 0) return -1;
                cnt += 3;
            } else if (sym == 17) {
                cnt = inf_bits(s, 3);
                if (cnt < 0) return -1;
                cnt += 3;
            } else {
                cnt = inf_bits(s, 7);
                if (cnt < 0) return -1;
                cnt += 11;
            }
            if (i + cnt > nlen + ndist) return -1;
            while (cnt--) lengths[i++] = (short) len;
        }
    }
    if (lengths[256] == 0) return -1;
    if (h_build(&lencode, lengths, nlen)) return -1;
    if (h_build(&distcode, lengths + nlen, ndist)) return -1;
    return inf_codes(s, &lencode, &distcode);
}

/* inflate raw DEFLATE stream do out (velikost outlen = uncompressed size z ZIPu) */
static int inflate_raw(const unsigned char *in, size_t inlen,
                       unsigned char *out, size_t outlen) {
    inflate_t s = {in, inlen, 0, 0, 0, out, outlen, 0};
    int last;
    do {
        int type;
        last = inf_bits(&s, 1);
        if (last < 0) return -1;
        type = inf_bits(&s, 2);
        if (type < 0) return -1;
        if (type == 0) {
            /* stored: skip na byte boundary */
            s.bitbuf = 0;
            s.bitcnt = 0;
            if (s.incnt + 4 > s.inlen) return -1;
            unsigned len = s.in[s.incnt] | ((unsigned) s.in[s.incnt + 1] << 8);
            unsigned nlen = s.in[s.incnt + 2] | ((unsigned) s.in[s.incnt + 3] << 8);
            s.incnt += 4;
            if (len != (~nlen & 0xffff)) return -1;
            if (s.incnt + len > s.inlen || s.outcnt + len > s.outlen) return -1;
            memcpy(s.out + s.outcnt, s.in + s.incnt, len);
            s.incnt += len;
            s.outcnt += len;
        } else if (type == 1) {
            if (inf_fixed(&s)) return -1;
        } else if (type == 2) {
            if (inf_dynamic(&s)) return -1;
        } else {
            return -1;
        }
    } while (!last);
    return (int) s.outcnt;
}

/* ==================================================================== */
/* Mini ZIP reader — finds META-INF/MANIFEST.MF a returns Main-Class       */
/* ==================================================================== */
static unsigned rd16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned rd32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned) p[3] << 24); }

static int ascii_ieq(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

/* Only the pages that are needed are read from the card. */
static unsigned char *map_file(const char *path, size_t *size) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0) return NULL;
    void *p = fstat(fd, &st) == 0 && st.st_size > 0
        ? mmap(NULL, (size_t) st.st_size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
    close(fd);
    if (p == MAP_FAILED) return NULL;
    *size = (size_t) st.st_size;
    return p;
}

/* returns content META-INF/MANIFEST.MF (malloc, length *outlen) nebo NULL. */
static unsigned char *zip_read_manifest(const unsigned char *z, size_t zlen, size_t *outlen) {
    unsigned char *manifest = NULL;
    /* EOCD: sken od konce (zlen < 4 by podteklo size_t — audit v4/OS-11) */
    if (zlen < 4) return NULL;
    size_t eocd = 0;
    size_t scan_from = zlen > 66000 ? zlen - 66000 : 0;
    for (size_t i = zlen - 4; i >= scan_from + 1 && i > 0; i--) {
        if (z[i - 1] == 'P' && z[i] == 'K' && i + 2 < zlen && z[i + 1] == 5 && z[i + 2] == 6) {
            /* EOCD signature = 50 4B 05 06 (LE) na pozici i-1 */
            eocd = i - 1;
            break;
        }
    }
    if (!eocd) return NULL;
    unsigned entries = rd16(z + eocd + 10);
    unsigned cd_off = rd32(z + eocd + 16);
    if (cd_off >= zlen) return NULL;

    const unsigned char *cd = z + cd_off;
    for (unsigned e = 0; e < entries; e++) {
        if (cd + 46 > z + zlen) return NULL;
        if (rd32(cd) != 0x02014b50UL) return NULL; /* central dir entry sig */
        unsigned method = rd16(cd + 10);
        unsigned csize = rd32(cd + 20);
        unsigned usize = rd32(cd + 24);
        unsigned fnlen = rd16(cd + 28);
        unsigned eflen = rd16(cd + 30);
        unsigned clen = rd16(cd + 32);
        unsigned lhoff = rd32(cd + 42);
        if (cd + 46 + fnlen > z + zlen) return NULL;
        char name[256];
        size_t nc = fnlen < sizeof name - 1 ? fnlen : sizeof name - 1;
        memcpy(name, cd + 46, nc);
        name[nc] = 0;
        if (!manifest && ascii_ieq(name, "META-INF/MANIFEST.MF")) {
            /* local file header */
            /* All offset math in 64 bits: 32-bit wrap let a crafted central
             * directory read outside the mapped JAR (audit v5/OS-04). */
            uint64_t lh = lhoff;
            if (lh + 30 > (uint64_t) zlen) return NULL;
            if (rd32(z + (size_t) lh) != 0x04034b50UL) return NULL;
            unsigned lfn = rd16(z + (size_t) lh + 26);
            unsigned lef = rd16(z + (size_t) lh + 28);
            uint64_t data = lh + 30 + lfn + lef;
            if (data + csize > (uint64_t) zlen || usize > (1 << 20)) return NULL;
            unsigned char *out = malloc(usize + 1);
            if (!out) return NULL;
            if (method == 0) {
                /* csize > usize would make out[*outlen] = 0 write outside the
                 * allocation (audit v4/OS-03). */
                if (csize > usize) {
                    free(out);
                    return NULL;
                }
                memcpy(out, z + (size_t) data, csize);
                *outlen = csize;
            } else if (method == 8) {
                int r = inflate_raw(z + (size_t) data, csize, out, usize);
                if (r < 0) {
                    free(out);
                    return NULL;
                }
                *outlen = (size_t) r;
            } else {
                free(out);
                return NULL;
            }
            out[*outlen] = 0;
            manifest = out;
        }
        cd += 46 + fnlen + eflen + clen;
    }
    return manifest;
}

/* Z manifestu extracts Main-Class (including wrapped lines). 0 = OK. */
static int manifest_main_class(const unsigned char *mf, size_t len,
                               char *out, size_t outn) {
    char line[1024];
    size_t li = 0;
    int have = 0;
    int in_main_class = 0;
    out[0] = 0;
    for (size_t i = 0; i <= len; i++) {
        char c = (i < len) ? (char) mf[i] : '\n';
        if (c == '\r') continue;
        if (c != '\n') {
            if (li < sizeof line - 1) line[li++] = c;
            continue;
        }
        line[li] = 0;
        if (line[0] == ' ') {
            if (in_main_class) {
                /* continuation of Main-Class attribute */
                const char *cont = line + 1;
                if (strlen(out) + strlen(cont) < outn) strcat(out, cont);
            }
        } else if (strncasecmp(line, "Main-Class:", 11) == 0) {
            const char *v = line + 11;
            while (*v == ' ' || *v == '\t') v++;
            snprintf(out, outn, "%s", v);
            have = 1;
            in_main_class = 1;
        } else {
            in_main_class = 0;
        }
        li = 0;
    }
    return have && out[0] ? 0 : -1;
}

static int jar_main_class(const char *jar, char *out, size_t outn) {
    size_t size = 0, length = 0;
    unsigned char *z = map_file(jar, &size);
    if (!z) return -1;
    unsigned char *mf = zip_read_manifest(z, size, &length);
    munmap(z, size);
    if (!mf) return -1;
    int rc = manifest_main_class(mf, length, out, outn);
    free(mf);
    return rc;
}

/* ==================================================================== */

/* Options for the small memory and one slow core:
 *   UsePerfData      writes statistics for jstat into a file all the time
 * The rest of the defaults of the client VM is right, it was measured. */
static const char *const vm_options[] = {"-Xshare:auto", "-XX:-UsePerfData", NULL};

int main(int argc, char **argv) {
    const char *home = getenv("BRICKED_HOME");
    if (!home || !*home) home = "/home/root/bricked";
    const char *extra_cp = getenv("EXTRA_CLASSPATH");
    const char *user_cp = "";
    char main_class[512] = "";
    int first = 1;

    /* the debugger of ev3link */
    const char *agent = NULL;
    if (argc >= 2 && strncmp(argv[1], "-agentlib:", 10) == 0) {
        agent = argv[1];
        argv++;
        argc--;
    }

    setenv("LC_ALL", "C.UTF-8", 0);

    if (argc >= 3 && (strcmp(argv[1], "-cp") == 0 || strcmp(argv[1], "-classpath") == 0)) {
        user_cp = argv[2];
        first = 3;
    } else if (argc >= 3 && strcmp(argv[1], "-jar") == 0) {
        if (access(argv[2], R_OK) != 0) {
            fprintf(stderr, "jrun: %s: %s\n", argv[2], strerror(errno));
            return 125;
        }
        if (jar_main_class(argv[2], main_class, sizeof main_class) != 0) {
            fprintf(stderr, "jrun: %s does not say which class to start "
                    "(Main-Class in its manifest)\n", argv[2]);
            return 125;
        }
        user_cp = argv[2];
        first = 3;
    }

    /* The API of the brick is a part of the system classes, so it comes from the
     * archive made by scripts/build_java_cache.sh. CLASSES_JAR in EV3BOOT.INI
     * replaces parts of it, then without the archive. */
    char api[512];
    snprintf(api, sizeof api, "-Xbootclasspath/a:%s%s%s/lib/bricked.jar",
             extra_cp ? extra_cp : "", extra_cp && *extra_cp ? ":" : "", home);
    if (!*user_cp) user_cp = ".";

    char java[512], libraries[512];
    snprintf(java, sizeof java, "%s/jre/bin/java", home);
    if (access(java, X_OK) != 0) {
        fprintf(stderr, "jrun: Java is not installed in %s/jre. On the computer run: ev3 java\n", home);
        return 127;
    }
    snprintf(libraries, sizeof libraries, "-Djava.library.path=%s/lib:/usr/lib:/lib", home);

    const char *args[64 + argc];
    int n = 0;
    args[n++] = java;
    for (const char *const *o = vm_options; *o; o++) args[n++] = *o;
    args[n++] = api;
    args[n++] = libraries;
    char extra[512];
    snprintf(extra, sizeof extra, "%s", getenv("EXTRA_JVM_OPTS") ? getenv("EXTRA_JVM_OPTS") : "");
    for (char *o = strtok(extra, " "); o && n < 48; o = strtok(NULL, " ")) args[n++] = o;
    if (agent) args[n++] = agent;
    args[n++] = "-classpath";
    args[n++] = user_cp;
    if (*main_class) args[n++] = main_class;
    for (int i = first; i < argc; i++) args[n++] = argv[i];
    args[n] = NULL;

    execv(java, (char *const *) args);
    fprintf(stderr, "jrun: cannot run %s: %s\n", java, strerror(errno));
    return 127;
}
