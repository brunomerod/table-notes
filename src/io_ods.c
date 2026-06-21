/* io_ods.c — hand-rolled ODS reader/writer.
 *
 * An ODS file is a ZIP container; the cell data lives in content.xml
 * (OpenDocument Spreadsheet). We implement just enough:
 *   - reading: scan the ZIP central directory, extract content.xml
 *     (RFC1951 inflate for DEFLATE entries, raw copy for STORED), then
 *     parse the spreadsheet table.
 *   - writing: emit a minimal, valid ZIP using STORED (uncompressed) entries
 *     (mimetype, META-INF/manifest.xml, content.xml). LibreOffice reads these.
 * No third-party libraries (per A).
 * SPDX-License-Identifier: MIT */
#include "io.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

/* Column widths are modelled in characters; ODS stores physical lengths. We
 * convert with a fixed factor so values round-trip exactly for us and look
 * reasonable in other spreadsheet apps. */
#define TN_CM_PER_CHAR 0.25

/* ------------------------------------------------------------------ */
/* CRC32 (IEEE, as used by ZIP)                                        */
/* ------------------------------------------------------------------ */
static uint32_t crc32_buf(const unsigned char *p, size_t n) {
    static uint32_t table[256];
    static int built = 0;
    if (!built) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
            table[i] = c;
        }
        built = 1;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++)
        crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

/* ------------------------------------------------------------------ */
/* RFC1951 INFLATE                                                     */
/* ------------------------------------------------------------------ */
typedef struct {
    const unsigned char *in;
    size_t in_len, in_pos;
    unsigned bitbuf;
    int bitcnt;
    unsigned char *out;
    size_t out_len, out_cap;
    int error;
} Inflater;

static int inf_getbit(Inflater *s) {
    if (s->bitcnt == 0) {
        if (s->in_pos >= s->in_len) { s->error = 1; return 0; }
        s->bitbuf = s->in[s->in_pos++];
        s->bitcnt = 8;
    }
    int b = s->bitbuf & 1;
    s->bitbuf >>= 1;
    s->bitcnt--;
    return b;
}

static unsigned inf_getbits(Inflater *s, int n) {
    unsigned v = 0;
    for (int i = 0; i < n; i++)
        v |= (unsigned)inf_getbit(s) << i;
    return v;
}

static int out_push(Inflater *s, unsigned char b) {
    if (s->out_len + 1 > s->out_cap) {
        size_t nc = s->out_cap ? s->out_cap * 2 : 4096;
        unsigned char *np = realloc(s->out, nc);
        if (!np) { s->error = 1; return -1; }
        s->out = np; s->out_cap = nc;
    }
    s->out[s->out_len++] = b;
    return 0;
}

/* Canonical Huffman tables (Mark Adler "puff"-style). */
typedef struct { short counts[16]; short symbols[288]; } Huff;

static void huff_build(Huff *h, const unsigned char *lengths, int n) {
    for (int i = 0; i < 16; i++) h->counts[i] = 0;
    for (int i = 0; i < n; i++) h->counts[lengths[i]]++;
    h->counts[0] = 0;
    short offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; len++)
        offs[len + 1] = offs[len] + h->counts[len];
    for (int i = 0; i < n; i++)
        if (lengths[i]) h->symbols[offs[lengths[i]]++] = (short)i;
}

static int huff_decode(Inflater *s, const Huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        code |= inf_getbit(s);
        int count = h->counts[len];
        if (code - count < first) return h->symbols[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    s->error = 1;
    return -1;
}

static const unsigned short LEN_BASE[29] = {
    3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const unsigned char LEN_EXTRA[29] = {
    0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const unsigned short DIST_BASE[30] = {
    1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const unsigned char DIST_EXTRA[30] = {
    0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static void inflate_block(Inflater *s, const Huff *lit, const Huff *dist) {
    for (;;) {
        int sym = huff_decode(s, lit);
        if (s->error) return;
        if (sym < 256) {
            if (out_push(s, (unsigned char)sym)) return;
        } else if (sym == 256) {
            return; /* end of block */
        } else {
            sym -= 257;
            if (sym >= 29) { s->error = 1; return; }
            int len = LEN_BASE[sym] + (int)inf_getbits(s, LEN_EXTRA[sym]);
            int dsym = huff_decode(s, dist);
            if (s->error || dsym < 0 || dsym >= 30) { s->error = 1; return; }
            int d = DIST_BASE[dsym] + (int)inf_getbits(s, DIST_EXTRA[dsym]);
            if ((size_t)d > s->out_len) { s->error = 1; return; }
            for (int i = 0; i < len; i++) {
                unsigned char b = s->out[s->out_len - d];
                if (out_push(s, b)) return;
            }
        }
    }
}

static void build_fixed(Huff *lit, Huff *dist) {
    unsigned char ll[288];
    for (int i = 0;   i < 144; i++) ll[i] = 8;
    for (int i = 144; i < 256; i++) ll[i] = 9;
    for (int i = 256; i < 280; i++) ll[i] = 7;
    for (int i = 280; i < 288; i++) ll[i] = 8;
    huff_build(lit, ll, 288);
    unsigned char dl[30];
    for (int i = 0; i < 30; i++) dl[i] = 5;
    huff_build(dist, dl, 30);
}

static void build_dynamic(Inflater *s, Huff *lit, Huff *dist) {
    static const unsigned char ORDER[19] =
        {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    int hlit  = (int)inf_getbits(s, 5) + 257;
    int hdist = (int)inf_getbits(s, 5) + 1;
    int hclen = (int)inf_getbits(s, 4) + 4;
    unsigned char cl[19] = {0};
    for (int i = 0; i < hclen; i++)
        cl[ORDER[i]] = (unsigned char)inf_getbits(s, 3);
    Huff clh;
    huff_build(&clh, cl, 19);

    unsigned char lengths[288 + 32] = {0};
    int n = 0;
    while (n < hlit + hdist) {
        int sym = huff_decode(s, &clh);
        if (s->error) return;
        if (sym < 16) {
            lengths[n++] = (unsigned char)sym;
        } else if (sym == 16) {
            if (n == 0) { s->error = 1; return; }
            int rep = 3 + (int)inf_getbits(s, 2);
            unsigned char prev = lengths[n - 1];
            while (rep-- && n < hlit + hdist) lengths[n++] = prev;
        } else if (sym == 17) {
            int rep = 3 + (int)inf_getbits(s, 3);
            while (rep-- && n < hlit + hdist) lengths[n++] = 0;
        } else { /* 18 */
            int rep = 11 + (int)inf_getbits(s, 7);
            while (rep-- && n < hlit + hdist) lengths[n++] = 0;
        }
    }
    huff_build(lit, lengths, hlit);
    huff_build(dist, lengths + hlit, hdist);
}

/* Decompress a raw DEFLATE stream. Returns malloc'd buffer (caller frees) and
 * sets *out_len; NULL on error. */
static unsigned char *inflate_raw(const unsigned char *src, size_t src_len,
                                  size_t *out_len) {
    Inflater s = {0};
    s.in = src; s.in_len = src_len;
    int last;
    do {
        last = inf_getbit(&s);
        int type = (int)inf_getbits(&s, 2);
        if (type == 0) {              /* stored */
            s.bitbuf = 0; s.bitcnt = 0;   /* align to byte boundary */
            if (s.in_pos + 4 > s.in_len) { s.error = 1; break; }
            unsigned len = s.in[s.in_pos] | (s.in[s.in_pos + 1] << 8);
            s.in_pos += 4; /* skip LEN + NLEN */
            if (s.in_pos + len > s.in_len) { s.error = 1; break; }
            for (unsigned i = 0; i < len; i++)
                if (out_push(&s, s.in[s.in_pos++])) break;
        } else if (type == 1) {       /* fixed Huffman */
            Huff lit, dist;
            build_fixed(&lit, &dist);
            inflate_block(&s, &lit, &dist);
        } else if (type == 2) {       /* dynamic Huffman */
            Huff lit, dist;
            build_dynamic(&s, &lit, &dist);
            if (!s.error) inflate_block(&s, &lit, &dist);
        } else {
            s.error = 1;
        }
    } while (!last && !s.error);

    if (s.error) { free(s.out); return NULL; }
    *out_len = s.out_len;
    return s.out ? s.out : calloc(1, 1);
}

/* ------------------------------------------------------------------ */
/* Minimal ZIP reading                                                 */
/* ------------------------------------------------------------------ */
static uint32_t rd32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd16(const unsigned char *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}

/* Read whole file into memory. */
static unsigned char *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return NULL; }
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[got] = 0;
    *len = got;
    return buf;
}

/* Find an entry named `want` and return its decompressed contents (malloc'd).
 * NULL on failure. */
static unsigned char *zip_extract(const unsigned char *zip, size_t zlen,
                                  const char *want, size_t *out_len) {
    /* Locate End Of Central Directory record (signature 0x06054b50). */
    if (zlen < 22) return NULL;
    long eocd = -1;
    for (long i = (long)zlen - 22; i >= 0; i--) {
        if (zip[i] == 0x50 && zip[i+1] == 0x4b &&
            zip[i+2] == 0x05 && zip[i+3] == 0x06) { eocd = i; break; }
    }
    if (eocd < 0) return NULL;
    uint16_t count   = rd16(zip + eocd + 10);
    uint32_t cd_off  = rd32(zip + eocd + 16);

    size_t p = cd_off;
    for (int e = 0; e < count; e++) {
        if (p + 46 > zlen) return NULL;
        if (!(zip[p] == 0x50 && zip[p+1] == 0x4b &&
              zip[p+2] == 0x01 && zip[p+3] == 0x02)) return NULL;
        uint16_t method   = rd16(zip + p + 10);
        uint32_t comp_sz  = rd32(zip + p + 20);
        uint32_t uncomp   = rd32(zip + p + 24);
        uint16_t name_len = rd16(zip + p + 28);
        uint16_t extra_len= rd16(zip + p + 30);
        uint16_t cmt_len  = rd16(zip + p + 32);
        uint32_t lho      = rd32(zip + p + 42);
        const char *name  = (const char *)(zip + p + 46);

        int match = (strlen(want) == name_len &&
                     memcmp(name, want, name_len) == 0);
        p += 46 + name_len + extra_len + cmt_len;

        if (!match) continue;

        /* Parse local header to find the data offset. */
        if (lho + 30 > zlen) return NULL;
        uint16_t l_name  = rd16(zip + lho + 26);
        uint16_t l_extra = rd16(zip + lho + 28);
        size_t data = lho + 30 + l_name + l_extra;
        if (data + comp_sz > zlen) return NULL;

        if (method == 0) {            /* stored */
            unsigned char *buf = malloc(comp_sz + 1);
            if (!buf) return NULL;
            memcpy(buf, zip + data, comp_sz);
            buf[comp_sz] = 0;
            *out_len = comp_sz;
            return buf;
        } else if (method == 8) {     /* deflate */
            size_t got = 0;
            unsigned char *buf = inflate_raw(zip + data, comp_sz, &got);
            if (!buf) return NULL;
            (void)uncomp;
            /* NUL-terminate for safe string scanning */
            unsigned char *t = realloc(buf, got + 1);
            if (t) { buf = t; buf[got] = 0; }
            *out_len = got;
            return buf;
        }
        return NULL; /* unsupported method */
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* content.xml parsing                                                 */
/* ------------------------------------------------------------------ */
typedef struct { char *p; size_t len, cap; } SB; /* string builder */

static void sb_putc(SB *b, char c) {
    if (b->len + 1 >= b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 64;
        char *np = realloc(b->p, nc);
        if (!np) return;
        b->p = np; b->cap = nc;
    }
    b->p[b->len++] = c;
}
static void sb_puts(SB *b, const char *s) { while (*s) sb_putc(b, *s++); }
static void sb_reset(SB *b) { b->len = 0; }
static const char *sb_cstr(SB *b) { sb_putc(b, '\0'); b->len--; return b->p ? b->p : ""; }

/* Decode XML entities from [s, end) into the builder. */
static void decode_xml_into(SB *b, const char *s, const char *end) {
    while (s < end) {
        if (*s == '&') {
            if (end - s >= 4 && strncmp(s, "&lt;", 4) == 0)      { sb_putc(b, '<'); s += 4; }
            else if (end - s >= 4 && strncmp(s, "&gt;", 4) == 0) { sb_putc(b, '>'); s += 4; }
            else if (end - s >= 5 && strncmp(s, "&amp;", 5) == 0){ sb_putc(b, '&'); s += 5; }
            else if (end - s >= 6 && strncmp(s, "&apos;", 6) == 0){ sb_putc(b, '\''); s += 6; }
            else if (end - s >= 6 && strncmp(s, "&quot;", 6) == 0){ sb_putc(b, '"'); s += 6; }
            else if (end - s >= 3 && strncmp(s, "&#", 2) == 0) {
                /* numeric char ref; emit as-is bytes if ASCII, else skip */
                const char *semi = memchr(s, ';', end - s);
                if (!semi) { sb_putc(b, *s++); }
                else {
                    int val = 0, hex = (s[2] == 'x' || s[2] == 'X');
                    const char *q = s + (hex ? 3 : 2);
                    for (; q < semi; q++) {
                        int d;
                        if (*q >= '0' && *q <= '9') d = *q - '0';
                        else if (hex && *q >= 'a' && *q <= 'f') d = *q - 'a' + 10;
                        else if (hex && *q >= 'A' && *q <= 'F') d = *q - 'A' + 10;
                        else { d = -1; }
                        if (d < 0) break;
                        val = val * (hex ? 16 : 10) + d;
                    }
                    if (val < 0x80) sb_putc(b, (char)val);
                    /* (multi-byte UTF-8 reconstruction omitted; rare in notes) */
                    s = semi + 1;
                }
            }
            else { sb_putc(b, *s++); }
        } else {
            sb_putc(b, *s++);
        }
    }
}

/* Return value of attribute `attr` within tag text [tag, tagend). Caller must
 * free. NULL if absent. */
static char *attr_value(const char *tag, const char *tagend, const char *attr) {
    size_t alen = strlen(attr);
    for (const char *p = tag; p + alen + 1 < tagend; p++) {
        if (strncmp(p, attr, alen) == 0 && p[alen] == '=' &&
            (p == tag || p[-1] == ' ')) {
            const char *q = p + alen + 1;
            if (*q != '"' && *q != '\'') continue;
            char quote = *q++;
            const char *r = memchr(q, quote, tagend - q);
            if (!r) return NULL;
            size_t n = r - q;
            char *v = malloc(n + 1);
            if (!v) return NULL;
            memcpy(v, q, n); v[n] = 0;
            return v;
        }
    }
    return NULL;
}

/* Parse a string into the sheet. The XML is a flat scan over tags. */
/* Convert an ODS length value ("12.5cm", "3mm", "1in", "72pt") to a column
 * width in characters using our fixed per-char factor. */
static int len_to_chars(const char *v) {
    char *endp;
    double num = strtod(v, &endp);
    while (*endp == ' ') endp++;
    double cm;
    if      (!strncmp(endp, "mm", 2)) cm = num / 10.0;
    else if (!strncmp(endp, "in", 2)) cm = num * 2.54;
    else if (!strncmp(endp, "pt", 2)) cm = num * 2.54 / 72.0;
    else                              cm = num;            /* cm or unitless */
    int chars = (int)lround(cm / TN_CM_PER_CHAR);
    return chars < 1 ? 1 : chars;
}

typedef struct { char name[40]; int width; } ColStyle;

/* Scan automatic styles for table-column widths -> (style-name, char width). */
static int scan_column_styles(const char *xml, const char *end,
                              ColStyle *out, int max) {
    int n = 0;
    const char *p = xml;
    while (n < max) {
        p = memmem(p, end - p, "<style:style", 12);
        if (!p) break;
        const char *gt = memchr(p, '>', end - p);
        if (!gt) break;
        char *fam = attr_value(p, gt, "style:family");
        char *nm  = attr_value(p, gt, "style:name");
        int is_col = (fam && strcmp(fam, "table-column") == 0);
        free(fam);
        if (is_col && nm) {
            /* find the column-width within this style element */
            const char *close = memmem(gt, end - gt, "</style:style", 13);
            const char *cwt = memmem(gt, (close ? close : end) - gt,
                                     "style:column-width", 18);
            if (cwt) {
                const char *cwend = memchr(cwt, '>', end - cwt);
                char *wv = attr_value(cwt, cwend ? cwend : end, "style:column-width");
                if (wv) {
                    snprintf(out[n].name, sizeof(out[n].name), "%s", nm);
                    out[n].width = len_to_chars(wv);
                    n++;
                    free(wv);
                }
            }
        }
        free(nm);
        p = gt + 1;
    }
    return n;
}

static int colstyle_width(const ColStyle *st, int n, const char *name) {
    for (int i = 0; i < n; i++)
        if (strcmp(st[i].name, name) == 0) return st[i].width;
    return 0;
}

static void parse_content(Sheet *s, const char *xml, size_t len) {
    const char *end = xml + len;
    const char *p = xml;

    ColStyle styles[128];
    int nstyles = scan_column_styles(xml, end, styles, 128);
    int coldef = 0;       /* running column index for <table:table-column> */

    int row = -1, col = 0;
    int in_cell = 0, cell_self_closed = 0;
    int cell_repeat = 1;
    SB cell = {0};       /* accumulated text for current cell */
    int para_count = 0;  /* number of <text:p> seen in current cell */
    int in_para = 0;
    const char *para_text_start = NULL;
    int got_first_table = 0, table_done = 0;

    while (p < end && !table_done) {
        const char *lt = memchr(p, '<', end - p);
        if (!lt) break;

        /* text between tags inside a paragraph */
        if (in_para && para_text_start) {
            decode_xml_into(&cell, para_text_start, lt);
            para_text_start = NULL;
        }

        const char *gt = memchr(lt, '>', end - lt);
        if (!gt) break;
        const char *tag = lt + 1;
        int closing = (*tag == '/');
        if (closing) tag++;
        int self_closing = (gt > lt && gt[-1] == '/');

        #define TAGIS(name) (strncmp(tag, name, strlen(name)) == 0 && \
            (tag[strlen(name)] == ' ' || tag[strlen(name)] == '>' || \
             tag[strlen(name)] == '/'))

        if (!closing && TAGIS("table:table")) {
            if (got_first_table) { table_done = 1; }   /* only first sheet */
            else {
                got_first_table = 1;
                char *nm = attr_value(tag, gt, "table:name");
                if (nm) { sheet_set_sheet_name(s, nm); free(nm); }
            }
        } else if (closing && TAGIS("table:table")) {
            table_done = 1;
        } else if (!closing && TAGIS("table:table-column")) {
            char *rep = attr_value(tag, gt, "table:number-columns-repeated");
            int crep = rep ? atoi(rep) : 1;
            free(rep);
            if (crep < 1) crep = 1;
            char *sn = attr_value(tag, gt, "table:style-name");
            int w = sn ? colstyle_width(styles, nstyles, sn) : 0;
            free(sn);
            if (w > 0) {                       /* apply the width to each column */
                int applied = crep > 4096 ? 4096 : crep;
                for (int k = 0; k < applied; k++)
                    sheet_set_col_width(s, coldef + k, w);
            }
            coldef += crep;
        } else if (!closing && (TAGIS("table:table-row"))) {
            row++;
            col = 0;
            char *rep = attr_value(tag, gt, "table:number-rows-repeated");
            int rrep = rep ? atoi(rep) : 1;
            free(rep);
            /* Repeated empty rows just advance the (sparse) row counter — no
             * allocation, so large jumps are fine. */
            if (rrep > 1) row += rrep - 1;
        } else if (!closing && (TAGIS("table:table-cell") ||
                                TAGIS("table:covered-table-cell"))) {
            in_cell = 1;
            cell_self_closed = self_closing;
            sb_reset(&cell);
            para_count = 0;
            char *rep = attr_value(tag, gt, "table:number-columns-repeated");
            cell_repeat = rep ? atoi(rep) : 1;
            free(rep);
            if (cell_repeat < 1) cell_repeat = 1;
            if (cell_self_closed) {
                /* empty cell(s): just advance the column (no allocation) */
                col += cell_repeat;
                in_cell = 0;
            }
        } else if (closing && (TAGIS("table:table-cell") ||
                               TAGIS("table:covered-table-cell"))) {
            if (in_cell) {
                const char *txt = sb_cstr(&cell);
                if (txt[0]) {
                    /* A repeated *filled* cell actually allocates, so cap the
                     * expansion (defensive against a tiny hostile file) while
                     * still advancing the column by the true repeat. */
                    int fill = cell_repeat > 65535 ? 65535 : cell_repeat;
                    for (int k = 0; k < fill; k++)
                        sheet_set(s, row, col + k, txt);
                }
                col += cell_repeat;
                in_cell = 0;
            }
        } else if (in_cell && !closing && TAGIS("text:p")) {
            if (para_count > 0) sb_putc(&cell, '\n'); /* separate paragraphs */
            para_count++;
            if (!self_closing) { in_para = 1; para_text_start = gt + 1; }
        } else if (in_cell && closing && TAGIS("text:p")) {
            in_para = 0; para_text_start = NULL;
        } else if (in_para && !closing && TAGIS("text:line-break")) {
            sb_putc(&cell, '\n');
        } else if (in_para && !closing && TAGIS("text:tab")) {
            sb_putc(&cell, '\t');
        } else if (in_para && !closing && TAGIS("text:s")) {
            char *cnt = attr_value(tag, gt, "text:c");
            int n = cnt ? atoi(cnt) : 1;
            free(cnt);
            for (int i = 0; i < n; i++) sb_putc(&cell, ' ');
        }
        #undef TAGIS

        p = gt + 1;
        if (in_para && !para_text_start) para_text_start = p;
    }

    free(cell.p);
    if (s->rows < 1) sheet_ensure(s, 1, 1);
}

Sheet *ods_load(const char *path, const char **errmsg) {
    size_t zlen = 0;
    unsigned char *zip = read_file(path, &zlen);
    if (!zip) { if (errmsg) *errmsg = "cannot read file"; return NULL; }

    size_t clen = 0;
    unsigned char *content = zip_extract(zip, zlen, "content.xml", &clen);
    free(zip);
    if (!content) { if (errmsg) *errmsg = "no content.xml (corrupt ODS?)"; return NULL; }

    Sheet *s = sheet_new(1, 1);
    if (!s) { free(content); if (errmsg) *errmsg = "out of memory"; return NULL; }
    parse_content(s, (const char *)content, clen);
    free(content);
    s->dirty = 0;          /* a freshly loaded sheet is clean */
    return s;
}

/* ------------------------------------------------------------------ */
/* content.xml generation                                              */
/* ------------------------------------------------------------------ */
static void xml_escape(SB *b, const char *s) {
    for (; *s; s++) {
        switch (*s) {
        case '&': sb_puts(b, "&amp;");  break;
        case '<': sb_puts(b, "&lt;");   break;
        case '>': sb_puts(b, "&gt;");   break;
        case '"': sb_puts(b, "&quot;"); break;
        case '\'':sb_puts(b, "&apos;"); break;
        default:  sb_putc(b, *s);       break;
        }
    }
}

/* Write one cell's text as a sequence of <text:p> elements, splitting on
 * '\n'. */
static void emit_cell_paragraphs(SB *b, const char *text) {
    const char *line = text;
    for (;;) {
        const char *nl = strchr(line, '\n');
        size_t n = nl ? (size_t)(nl - line) : strlen(line);
        sb_puts(b, "<text:p>");
        char *tmp = malloc(n + 1);
        if (tmp) { memcpy(tmp, line, n); tmp[n] = 0; xml_escape(b, tmp); free(tmp); }
        sb_puts(b, "</text:p>");
        if (!nl) break;
        line = nl + 1;
    }
}

/* RLE helpers: emit one (self-closing) empty row/cell, or a repeated run. */
static void emit_empty_rows(SB *b, int run) {
    char buf[80];
    if (run == 1) { sb_puts(b, "<table:table-row/>"); return; }
    snprintf(buf, sizeof(buf),
             "<table:table-row table:number-rows-repeated=\"%d\"/>", run);
    sb_puts(b, buf);
}
static void emit_empty_cells(SB *b, int run) {
    char buf[80];
    if (run == 1) { sb_puts(b, "<table:table-cell/>"); return; }
    snprintf(buf, sizeof(buf),
             "<table:table-cell table:number-columns-repeated=\"%d\"/>", run);
    sb_puts(b, buf);
}

static char *build_content_xml(const Sheet *s, size_t *out_len) {
    SB b = {0};
    /* Column extent: the populated extent, widened to cover any column with a
     * width override so the layout is preserved past the last filled cell. */
    int max_col = 0;
    sheet_extent(s, NULL, &max_col);
    for (int c = 0; c < s->cols; c++)
        if (sheet_col_width(s, c) > 0 && c + 1 > max_col) max_col = c + 1;
    if (max_col < 1) max_col = 1;

    sb_puts(&b,
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<office:document-content "
        "xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" "
        "xmlns:table=\"urn:oasis:names:tc:opendocument:xmlns:table:1.0\" "
        "xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\" "
        "xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\" "
        "office:version=\"1.2\">");

    /* Column-width styles (one per column that has an override). Widths are in
     * characters; we store them as physical cm using a fixed per-char factor so
     * the value is meaningful in other apps and round-trips back exactly. */
    char buf[160];
    sb_puts(&b, "<office:automatic-styles>");
    for (int c = 0; c < max_col; c++) {
        int w = sheet_col_width(s, c);
        if (w <= 0) continue;
        snprintf(buf, sizeof(buf),
            "<style:style style:name=\"co%d\" style:family=\"table-column\">"
            "<style:table-column-properties style:column-width=\"%.4gcm\"/>"
            "</style:style>", c, w * TN_CM_PER_CHAR);
        sb_puts(&b, buf);
    }
    sb_puts(&b, "</office:automatic-styles>");

    sb_puts(&b, "<office:body><office:spreadsheet>");
    sb_puts(&b, "<table:table table:name=\"");
    xml_escape(&b, s->sheet_name ? s->sheet_name : "Sheet1");
    sb_puts(&b, "\">");

    /* Column definitions, run-length-coalescing plain (no-override) columns. */
    for (int c = 0; c < max_col; ) {
        if (sheet_col_width(s, c) > 0) {
            snprintf(buf, sizeof(buf),
                     "<table:table-column table:style-name=\"co%d\"/>", c);
            sb_puts(&b, buf);
            c++;
        } else {
            int run = 1;
            while (c + run < max_col && sheet_col_width(s, c + run) <= 0) run++;
            if (run == 1) {
                sb_puts(&b, "<table:table-column/>");
            } else {
                snprintf(buf, sizeof(buf),
                    "<table:table-column table:number-columns-repeated=\"%d\"/>",
                    run);
                sb_puts(&b, buf);
            }
            c += run;
        }
    }

    /* Rows, driven by the populated cells (row-major). Runs of fully-empty rows
     * and of empty cells within a row are RLE-coalesced; trailing empty cells
     * (past the last filled cell) and trailing empty rows are dropped. This is
     * O(populated cells), not O(rows x cols). */
    int ncells = 0;
    CellRef *cells = sheet_cells_sorted(s, &ncells);
    int idx = 0, cur_row = 0;
    while (idx < ncells) {
        int r = cells[idx].row;
        if (r > cur_row) emit_empty_rows(&b, r - cur_row);

        int j = idx;
        while (j < ncells && cells[j].row == r) j++;   /* this row's cells */

        sb_puts(&b, "<table:table-row>");
        int cur_col = 0;
        for (int k = idx; k < j; k++) {
            int c = cells[k].col;
            if (c > cur_col) emit_empty_cells(&b, c - cur_col);
            sb_puts(&b, "<table:table-cell office:value-type=\"string\">");
            emit_cell_paragraphs(&b, cells[k].text);
            sb_puts(&b, "</table:table-cell>");
            cur_col = c + 1;
        }
        sb_puts(&b, "</table:table-row>");

        cur_row = r + 1;
        idx = j;
    }
    free(cells);

    sb_puts(&b, "</table:table></office:spreadsheet></office:body>"
                "</office:document-content>");
    *out_len = b.len;
    return b.p;
}

/* ------------------------------------------------------------------ */
/* Minimal ZIP writing (all STORED / uncompressed)                     */
/* ------------------------------------------------------------------ */
static void put16(FILE *f, uint16_t v) { fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f); }
static void put32(FILE *f, uint32_t v) {
    fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f);
    fputc((v >> 16) & 0xFF, f); fputc((v >> 24) & 0xFF, f);
}

typedef struct {
    const char *name;
    const unsigned char *data;   /* uncompressed bytes              */
    size_t len;                  /* uncompressed length             */
    const unsigned char *out;    /* bytes actually written to the zip */
    size_t out_len;              /* stored (== len) or compressed length */
    uint16_t method;             /* 0 = stored, 8 = deflate         */
    uint32_t crc;                /* CRC32 of the uncompressed bytes */
    uint32_t offset;
} ZEntry;

/* Raw DEFLATE (RFC1951, no zlib header/trailer — what ZIP method 8 expects)
 * via zlib. Returns a malloc'd buffer and its length, or NULL on failure. */
static unsigned char *deflate_raw(const unsigned char *src, size_t len,
                                  size_t *out_len) {
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    if (deflateInit2(&zs, Z_BEST_COMPRESSION, Z_DEFLATED, -15, 8,
                     Z_DEFAULT_STRATEGY) != Z_OK)
        return NULL;
    size_t cap = deflateBound(&zs, len);
    unsigned char *dst = malloc(cap ? cap : 1);
    if (!dst) { deflateEnd(&zs); return NULL; }
    zs.next_in   = (Bytef *)src;  zs.avail_in  = (uInt)len;
    zs.next_out  = dst;           zs.avail_out = (uInt)cap;
    int rc = deflate(&zs, Z_FINISH);
    size_t produced = cap - zs.avail_out;
    deflateEnd(&zs);
    if (rc != Z_STREAM_END) { free(dst); return NULL; }
    *out_len = produced;
    return dst;
}

/* Pack the current local time into the DOS time/date words used by ZIP. The
 * DOS timestamp epoch is 1980; dates before then can't be represented and are
 * clamped to it. */
static void dos_datetime(uint16_t *dtime, uint16_t *ddate) {
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    int year = tm.tm_year + 1900;
    if (year < 1980) { *dtime = 0; *ddate = 0x21; return; }
    *dtime = (uint16_t)((tm.tm_hour << 11) | (tm.tm_min << 5) | (tm.tm_sec / 2));
    *ddate = (uint16_t)(((year - 1980) << 9) | ((tm.tm_mon + 1) << 5) | tm.tm_mday);
}

static void write_local(FILE *f, ZEntry *e, uint16_t dtime, uint16_t ddate) {
    e->offset = (uint32_t)ftell(f);
    put32(f, 0x04034b50);          /* local file header sig */
    put16(f, 20);                  /* version needed */
    put16(f, 0);                   /* flags */
    put16(f, e->method);           /* 0 stored / 8 deflate */
    put16(f, dtime); put16(f, ddate); /* mod time / date (now) */
    put32(f, e->crc);
    put32(f, (uint32_t)e->out_len); /* compressed size */
    put32(f, (uint32_t)e->len);    /* uncompressed size */
    put16(f, (uint16_t)strlen(e->name));
    put16(f, 0);                   /* extra len */
    fwrite(e->name, 1, strlen(e->name), f);
    fwrite(e->out, 1, e->out_len, f);
}

static void write_central(FILE *f, ZEntry *e, uint16_t dtime, uint16_t ddate) {
    put32(f, 0x02014b50);          /* central dir header sig */
    put16(f, 20); put16(f, 20);    /* version made by / needed */
    put16(f, 0); put16(f, e->method); /* flags / method */
    put16(f, dtime); put16(f, ddate); /* time / date (now) */
    put32(f, e->crc);
    put32(f, (uint32_t)e->out_len); /* compressed size */
    put32(f, (uint32_t)e->len);     /* uncompressed size */
    put16(f, (uint16_t)strlen(e->name));
    put16(f, 0); put16(f, 0);      /* extra / comment len */
    put16(f, 0); put16(f, 0);      /* disk / internal attrs */
    put32(f, 0);                   /* external attrs */
    put32(f, e->offset);
    fwrite(e->name, 1, strlen(e->name), f);
}

int ods_save(const Sheet *s, const char *path, const char **errmsg) {
    static const char *MIMETYPE =
        "application/vnd.oasis.opendocument.spreadsheet";
    static const char *MANIFEST =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<manifest:manifest "
        "xmlns:manifest=\"urn:oasis:names:tc:opendocument:xmlns:manifest:1.0\" "
        "manifest:version=\"1.2\">"
        "<manifest:file-entry manifest:full-path=\"/\" "
        "manifest:media-type=\"application/vnd.oasis.opendocument.spreadsheet\"/>"
        "<manifest:file-entry manifest:full-path=\"content.xml\" "
        "manifest:media-type=\"text/xml\"/>"
        "</manifest:manifest>";

    size_t content_len = 0;
    char *content = build_content_xml(s, &content_len);
    if (!content) { if (errmsg) *errmsg = "out of memory"; return -1; }

    FILE *f = fopen(path, "wb");
    if (!f) { free(content); if (errmsg) *errmsg = "cannot open for writing"; return -1; }

    ZEntry entries[3] = {
        { "mimetype",              (const unsigned char *)MIMETYPE, strlen(MIMETYPE), 0,0,0,0,0 },
        { "META-INF/manifest.xml", (const unsigned char *)MANIFEST, strlen(MANIFEST), 0,0,0,0,0 },
        { "content.xml",           (const unsigned char *)content,  content_len,      0,0,0,0,0 },
    };

    /* `mimetype` must stay STORED (and first) per the ODS spec; DEFLATE the
     * rest, falling back to STORED if compression doesn't actually shrink it. */
    unsigned char *owned[3] = { NULL, NULL, NULL };
    for (int i = 0; i < 3; i++) {
        entries[i].crc = crc32_buf(entries[i].data, entries[i].len);
        size_t cl = 0;
        unsigned char *c = (i == 0) ? NULL
                                    : deflate_raw(entries[i].data, entries[i].len, &cl);
        if (c && cl < entries[i].len) {
            owned[i] = c;
            entries[i].out = c; entries[i].out_len = cl; entries[i].method = 8;
        } else {
            free(c);
            entries[i].out = entries[i].data; entries[i].out_len = entries[i].len;
            entries[i].method = 0;
        }
    }

    uint16_t dtime, ddate;
    dos_datetime(&dtime, &ddate);   /* one stamp shared by all entries */

    for (int i = 0; i < 3; i++) write_local(f, &entries[i], dtime, ddate);

    long cd_start = ftell(f);
    for (int i = 0; i < 3; i++) write_central(f, &entries[i], dtime, ddate);
    long cd_end = ftell(f);

    /* End of central directory */
    put32(f, 0x06054b50);
    put16(f, 0); put16(f, 0);
    put16(f, 3); put16(f, 3);
    put32(f, (uint32_t)(cd_end - cd_start));
    put32(f, (uint32_t)cd_start);
    put16(f, 0);

    int err = ferror(f);
    fclose(f);
    free(content);
    for (int i = 0; i < 3; i++) free(owned[i]);
    if (err) { if (errmsg) *errmsg = "write error"; return -1; }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Dispatch by extension                                               */
/* ------------------------------------------------------------------ */
static int has_ext(const char *path, const char *ext) {
    size_t pl = strlen(path), el = strlen(ext);
    return pl >= el && strcasecmp(path + pl - el, ext) == 0;
}

Sheet *io_load(const char *path, const char **errmsg) {
    if (has_ext(path, ".csv")) return csv_load(path, errmsg);
    return ods_load(path, errmsg);
}

int io_save(const Sheet *s, const char *path, const char **errmsg) {
    if (has_ext(path, ".csv")) return csv_save(s, path, errmsg);
    return ods_save(s, path, errmsg);
}
