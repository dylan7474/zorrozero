/* reader.h: Skywave (a web browser for the Amiga) without a browser engine. Reads a page as it streams past, never keeps it, and sends the Amiga its headings, text, links and search
   fields (pocket.h). No scripts, no style sheets, no pictures. Everything it needs is in struct Reader, so that it fits a Pico.
   The caller gives send(); feeds the page with rd_feed(). */
#pragma once
#include <string.h>
#include <stddef.h>
#include <strings.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
#include "widths.h"
#define POOL 34000                              /* the addresses of the page's links and fields */
#define LINKS 1500
#define PICS 120                                /* pictures of a page: Skywave has room for 400 */
#define PICW 320                                /* no wider than this: the cable is slow */
#define OUT 2000
typedef void (*RdSend)(char type, const unsigned char *d, int n);
struct Reader {
    RdSend send; int w, ph, zoom, tall;           /* the Amiga's window */
    char url[512], base[512], title[120];
    int pooln; unsigned short link[LINKS]; int nlinks;
    unsigned char out[OUT]; int outn;
    int st, q, ntag, close, inattr; char tag[12], attr[12], val[512]; int nattr, nval;      /* the tag being read */
    char href[512], name[40], type[12], value[80]; int hidden;
    char skip[12]; int skipd, intitle, started;
    char action[256], extra[300]; int post;
    char ent[10]; int entn, u8, u8n;
    unsigned char word[200]; int wordn, space;
    unsigned char run[200]; int runn, runx, runf, runc, runl;      /* a piece of a line, all of one kind */
    int x, y, lineh, indent, bold, big, cur, pre, quote, li, h0, anch; long read; int texts; int iw, ih, wantpics, npics; unsigned short pic[PICS + 1]; int bullet, cell, strip, flat, waslink, go, gone;      /* go: where the page proper begins; the menus above it are a scroll away */
    char pool[POOL];                              /* the last thing in here: rd_shrink() */
};
static int rd_size(struct Reader *r, int css) { static const unsigned char s[19] = { 9,10,11,12,13,14,15,16,17,18,20,22,24,26,28,32,36,42,48 }; int want = css * r->zoom * (r->tall ? 13 : 10) / 1000, i, b = 0; for (i = 1; i < 19; i++) if (abs(s[i] - want) < abs(s[b] - want)) b = i; return b; }
static const unsigned char rd_px[19] = { 9,10,11,12,13,14,15,16,17,18,20,22,24,26,28,32,36,42,48 };
static int rd_font(struct Reader *r) { return rd_size(r, r->big ? r->big : 16) + (r->bold || r->big ? 19 : 0); }
static int rd_wid(int f, const unsigned char *t, int n) { int w = 0; while (n--) w += adv[f][(unsigned char)(*t++ - 32)]; return w; }
static int rd_rows(struct Reader *r, int f) { int p = rd_px[f % 19] * 14 / 10; return r->tall ? (p + 1) / 2 + 1 : p; }
static void p16(unsigned char **p, int v) { *(*p)++ = v >> 8; *(*p)++ = v; }
static void rd_height(struct Reader *r, int h) { unsigned char b[2], *p = b; if (h > 65000) h = 65000; p16(&p, h); r->send('H', b, 2); r->h0 = h; }
static void rd_flush(struct Reader *r) { if (r->outn) { r->send('D', r->out, r->outn); r->outn = 0; if (r->y + r->ph > r->h0) rd_height(r, r->y + r->ph / 2); if (r->go > 0 && !r->gone && r->y > r->go + r->ph) { unsigned char b[2], *p = b; p16(&p, r->go); r->send('V', b, 2); r->gone = 1; } } }
static void rd_start(struct Reader *r)          /* the page begins, once there is something to show */
{
    static unsigned char b[700]; unsigned char *p = b; int n = strlen(r->title), k = strlen(r->url); if (r->started) return;
    r->started = 1; if (n > 118) n = 118;
    p16(&p, r->ph); *p++ = 2; *p++ = 0; *p++ = n; memcpy(p, r->title, n); p += n; memcpy(p, r->url, k); p += k; r->send('P', b, p - b); r->h0 = r->ph;
}
static void rd_run(struct Reader *r)            /* the piece of line goes out */
{
    unsigned char *p; int f = r->runf, px = rd_px[f % 19]; if (!r->runn) return;
    if (r->outn + 13 + r->runn > OUT) rd_flush(r);
    p = r->out + r->outn; *p++ = 'T'; p16(&p, r->runx); p16(&p, r->y + (r->tall ? px * 55 / 100 : px * 11 / 10)); p16(&p, rd_wid(f, r->run, r->runn)); *p++ = f; *p++ = r->runc; *p++ = r->runl ? 1 : 0; p16(&p, r->runl); *p++ = r->runn; memcpy(p, r->run, r->runn); p += r->runn;
    r->outn = p - r->out; r->runn = 0; r->texts++;
}
static void rd_line(struct Reader *r) { rd_run(r); if (r->x > r->indent) { r->y += r->lineh; } r->x = r->indent; r->lineh = 0; r->space = 0; }
static void rd_put(struct Reader *r)            /* a whole word: on this line or the next */
{
    if (r->bullet && r->wordn && r->wordn < 199) { static unsigned char keep[200]; int k = r->wordn; memcpy(keep, r->word, k); r->bullet = 0; r->word[0] = 134; r->wordn = 1; rd_put(r); r->space = 1; memcpy(r->word, keep, k); r->wordn = k; }      /* only when something follows it */
    int f = rd_font(r), w, sp, n = r->wordn, c = r->cur ? 34 : r->quote ? 9 : 1, k; r->wordn = 0; if (!n || r->y > 64000) return;
    rd_start(r); r->cell = 0; r->waslink = r->cur; w = rd_wid(f, r->word, n); sp = r->space && r->x > r->indent ? adv[f][0] : 0;
    if (r->x + sp + w > r->w - 8 && r->x > r->indent) { rd_line(r); sp = 0; }
    for (k = n; k > 1 && r->x + rd_wid(f, r->word, k) > r->w - 8; k--);      /* longer than a line: cut */
    if (r->runn && (r->runf != f || r->runl != r->cur || r->runc != c || r->runn + k + 1 > 199)) { rd_run(r); }
    if (!r->runn) { r->x += sp; sp = 0; r->runx = r->x; r->runf = f; r->runc = c; r->runl = r->cur; } else if (sp) r->run[r->runn++] = ' ';
    memcpy(r->run + r->runn, r->word, k); r->runn += k; r->x += sp + rd_wid(f, r->word, k); r->space = 0; k = k;
    if (rd_rows(r, f) > r->lineh) r->lineh = rd_rows(r, f);
}
static void rd_block(struct Reader *r, int gap) { rd_put(r); rd_line(r); if (gap && r->started && r->anch != r->y) r->y += r->tall ? gap / 2 : gap; r->anch = r->y; r->bold = 0; }
static void rd_letter(struct Reader *r, int c)  /* in Unicode */
{
    static const unsigned short sig[] = { 0x2013,0x2014,0x2018,0x2019,0x201C,0x201D,0x2022,0x2026,0x20AC,0x2122,0x2039,0x203A,0x2192,0x2190,0x2212,0x2032,0x2033,0x2713,0x25B6,0x25BC,0x25B2,0xFB01,0xD7,0x25A0,0x25A1,0x25CB,0x25CF,0x2191,0x2193,0x2264,0x2265,0x2260 }; int i;
    if (r->intitle) { int n = strlen(r->title); if (n < 118 && (c > 32 || (n && r->title[n - 1] != ' '))) { r->title[n] = c <= 32 || c == 160 ? ' ' : c == 0x2013 || c == 0x2014 ? '-' : c < 127 || (c > 160 && c < 256) ? c : c == 0x2019 ? '\'' : '-'; r->title[n + 1] = 0; } return; }
    if (c == '\n' && r->pre) { rd_put(r); rd_start(r); if (r->x == r->indent) r->y += rd_rows(r, rd_font(r)); rd_line(r); return; }
    if (c <= 32 || c == 160) { rd_put(r); r->space = 1; r->waslink = 0; return; }
    if (c > 126) { for (i = 0; i < 32 && sig[i] != c; i++); if (i < 32) c = 128 + i; else if (c < 161 || (c >= 0x200B && c <= 0x200F) || c == 0xAD || c == 0xFEFF || c >= 0xE000) return; else if (c > 255) c = '?'; }
    if (r->wordn > 190) rd_put(r);
    r->word[r->wordn++] = c;
}
static void rd_byte(struct Reader *r, int c)    /* UTF-8 */
{
    if (c < 128) { r->u8n = 0; rd_letter(r, c); return; }
    if (c >= 0xC0) { r->u8n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1; r->u8 = c & (0x3F >> r->u8n); return; }
    if (r->u8n) { r->u8 = r->u8 << 6 | (c & 63); if (!--r->u8n) rd_letter(r, r->u8); } else rd_letter(r, c);
}
static int rd_entity(const char *e)
{
    static const struct { const char *n; int c; } t[] = { {"amp",'&'},{"lt",'<'},{"gt",'>'},{"quot",'"'},{"apos",'\''},{"nbsp",160},{"copy",169},{"reg",174},{"pound",163},{"euro",0x20AC},{"mdash",0x2014},{"ndash",0x2013},{"hellip",0x2026},{"rsquo",0x2019},{"lsquo",0x2018},{"rdquo",0x201D},{"ldquo",0x201C},{"middot",183},{"bull",0x2022},{"raquo",187},{"laquo",171},{"times",0xD7},{"eacute",233},{"trade",0x2122},{"deg",176} }; unsigned i;
    if (*e == '#') return e[1] == 'x' || e[1] == 'X' ? strtol(e + 2, 0, 16) : atoi(e + 1);
    for (i = 0; i < sizeof(t) / sizeof(*t); i++) if (!strcmp(e, t[i].n)) return t[i].c;
    return 0;
}
static void rd_unent(char *s) { char *d = s; while (*s) { if (*s == '&') { char e[10]; int n = 0, c; while (n < 9 && s[n + 1] && s[n + 1] != ';' && s[n + 1] != '&' && s[n + 1] != '=') { e[n] = s[n + 1]; n++; } e[n] = 0; if (s[n + 1] == ';' && (c = rd_entity(e)) && c < 128) { *d++ = c; s += n + 2; continue; } } *d++ = *s++; } *d = 0; }
static void rd_join(char *out, int room, const char *base, const char *h)      /* the full address of a link */
{
    const char *host = strstr(base, "://"), *path, *e; int n;
    if (!strncmp(h, "http://", 7) || !strncmp(h, "https://", 8)) { snprintf(out, room, "%s", h); return; }
    host = host ? host + 3 : base; path = host + strcspn(host, "/?#");
    if (h[0] == '/' && h[1] == '/') { n = strcspn(base, ":"); snprintf(out, room, "%.*s:%s", n, base, h); return; }
    if (h[0] == '/') { snprintf(out, room, "%.*s%s", (int)(path - base), base, h); return; }
    if (h[0] == '?') { n = strcspn(base, "?#"); snprintf(out, room, "%.*s%s", n, base, h); return; }
    if (h[0] == '#') { n = strcspn(base, "#"); snprintf(out, room, "%.*s%s", n, base, h); return; }
    n = strcspn(base, "?#"); e = base + n; while (e > path && e[-1] != '/') e--;
    if (e <= path) snprintf(out, room, "%.*s/%s", (int)(path - base), base, h); else snprintf(out, room, "%.*s%s", (int)(e - base), base, h);
}
/* A shorter address for the same thing: without the website when it is this one, and without the notes for those who count visitors. The pool is small, and Wikipedia writes every link in full */
static char *rd_short(struct Reader *r, char *h)
{
    char *s = strstr(r->base, "://"), *u = strstr(h, "?utm_"); int n, k; if (u) *u = 0; if (!s) return h;
    k = s + 1 - r->base; n = s + 3 - r->base; n += strcspn(r->base + n, "/?#"); if (h[0] == '/' && h[1] == '/') return !strncmp(h, r->base + k, n - k) && h[n - k] == '/' && h[n - k + 1] != '/' ? h + n - k : h;
    return !strncmp(h, r->base, n) && h[n] == '/' && h[n + 1] != '/' ? h + n : h;
}
static int rd_keep(struct Reader *r, char kind, const char *a, const char *b, const char *c)      /* a link or field; its number, or 0 when there is no room */
{
    int n = strlen(a) + strlen(b) + strlen(c) + 2; if (r->nlinks >= LINKS || r->pooln + n > (r->wantpics ? POOL - 4500 : POOL)) return 0;       /* some of it is for the pictures */
    r->link[r->nlinks++] = r->pooln; r->pool[r->pooln] = kind; sprintf(r->pool + r->pooln + 1, "%s%s%s", a, b, c); r->pooln += n; return r->nlinks;
}
/* A place for a picture; it comes later, when it can be seen. In the pool: 'I', 1 = sent, y, w, h, address */
static void rd_pic(struct Reader *r)
{
    char *a = r->href, *e, *b; unsigned char *p; int n = strlen(a), k = strcspn(a, "?#"), w, h; if (!r->wantpics || r->npics >= PICS || r->iw < 60 || r->ih < 40) return;
    if (!((k > 4 && (!strncasecmp(a + k - 4, ".jpg", 4) || !strncasecmp(a + k - 4, ".png", 4))) || (k > 5 && !strncasecmp(a + k - 5, ".jpeg", 5)))) return;
    rd_unent(a); a = rd_short(r, a); n = strlen(a); if (r->pooln + n + 9 > POOL) return;
    rd_block(r, 4); rd_start(r); w = r->iw * r->zoom / 100; k = r->w - r->indent - 8; if (k > PICW) k = PICW; if (w > k) w = k; h = r->ih * w / r->iw; if (h > 400) { h = 400; w = r->iw * h / r->ih; } if (r->tall) h /= 2; if (w < 8 || h < 8) return;
    b = r->pool + r->pooln; r->pic[++r->npics] = r->pooln; e = b; *e++ = 'I'; *e++ = 0; *e++ = r->y >> 8; *e++ = r->y; *e++ = w >> 8; *e++ = w; *e++ = h >> 8; *e++ = h; memcpy(e, a, n + 1); r->pooln += n + 9;
    if (r->outn + 13 > OUT) rd_flush(r);
    p = r->out + r->outn; *p++ = 'I'; p16(&p, r->indent); p16(&p, r->y); p16(&p, w); p16(&p, h); p16(&p, r->npics); p16(&p, r->cur); r->outn = p - r->out; r->y += h + (r->tall ? 3 : 6); r->anch = r->y;
}
static int rd_is(struct Reader *r, const char *list) { char k[16]; snprintf(k, sizeof(k), " %s ", r->tag); return strstr(list, k) != 0; }
/* The class of a tag. Some things are only for the programs that read a page aloud, or for people who edit it; `strip` = a row of small facts */
static void rd_class(struct Reader *r)
{
    static const char *const off[] = { "visually-hidden", "visuallyhidden", "sr-only", "screen-reader-text", "noprint", "mw-editsection", "mw-ref", "vector-dropdown", "mw-jump-link", 0 }; const char *p = r->val; int n, i;
    for (; *p; p += n) { while (*p == ' ' || *p == '\n') p++; n = strcspn(p, " \n"); for (i = 0; off[i]; i++) if (n == (int)strlen(off[i]) && !strncmp(p, off[i], n)) r->hidden = 1; }
    if (strstr(r->val, "MetadataStripContainer")) r->strip = 1;
}
static void rd_field(struct Reader *r)
{
    unsigned char *p; int id, w = r->w - 40 < 300 ? r->w - 40 : 300, h = r->tall ? 14 : 26, n = strlen(r->value); if (r->post || !*r->action || !*r->name) return;
    id = rd_keep(r, 'F', r->action, r->extra, r->name); if (!id) return;
    rd_block(r, 6); rd_start(r); if (r->outn + 210 > OUT) rd_flush(r);
    p = r->out + r->outn; *p++ = 'F'; p16(&p, r->indent); p16(&p, r->y); p16(&p, w); p16(&p, h); *p++ = 0; *p++ = rd_size(r, 16); p16(&p, id); *p++ = n; memcpy(p, r->value, n); p += n; r->outn = p - r->out; r->y += h + (r->tall ? 3 : 6); r->anch = r->y;
}
static void rd_tag(struct Reader *r)            /* a tag is complete */
{
    int o = !r->close; char *t = r->tag;
    if (r->skip[0]) { if (!strcmp(t, r->skip)) { r->skipd += o ? 1 : -1; if (r->skipd <= 0) r->skip[0] = 0; } return; }
    if (o && (rd_is(r, " script style svg noscript template iframe select button ") || (!strcmp(t, "nav") && r->go > 0 && r->y < r->go + r->ph) || (r->hidden && !rd_is(r, " input img br hr meta link source area base col embed wbr html body main ")))) { rd_put(r); strcpy(r->skip, t); r->skipd = 1; return; }
    if (!strcmp(t, "img")) { if (o) rd_pic(r); return; }
    if (r->flat) { if (rd_is(r, " div p ")) { rd_put(r); return; } if (!strcmp(t, "li")) { rd_put(r); if (o && r->flat++ > 1) { r->space = 1; r->cur = 0; r->word[0] = 183; r->wordn = 1; rd_put(r); r->space = 1; } return; } if (rd_is(r, " ul ol ")) r->flat = 0; }
    if (r->cell && rd_is(r, " div center p ")) { rd_put(r); if (r->cell) return; }                  /* the cell of a table is still empty */
    if (!strcmp(t, "title")) { r->intitle = o && !r->title[0] && !r->started; return; }
    if (!strcmp(t, "base") && o && *r->href) { rd_unent(r->href); rd_join(r->base, sizeof(r->base), r->url, r->href); return; }
    if (!strcmp(t, "a")) { rd_put(r); r->cur = 0; if (o && r->waslink) r->space = 1; if (o && *r->href && *r->href != '#' && strncmp(r->href, "javascript", 10) && strncmp(r->href, "mailto", 6)) { rd_unent(r->href); char *h = rd_short(r, r->href); int wiki = !strncmp(h, "/wiki/", 6); r->cur = rd_keep(r, 'L', wiki ? "\1" : "", wiki ? h + 6 : h, ""); } return; }
    if (t[0] == 'h' && t[1] >= '1' && t[1] <= '6' && !t[2]) { rd_block(r, 12); if (o && t[1] == '1' && !r->go) r->go = r->y; r->big = o ? t[1] == '1' ? 28 : t[1] == '2' ? 22 : t[1] == '3' ? 18 : 16 : 0; if (!o) r->anch = -1; return; }
    if (rd_is(r, " b strong th ")) { rd_put(r); r->bold = o; if (!strcmp(t, "th")) r->space = 1; return; }
    if (!strcmp(t, "td")) { rd_put(r); r->space = 1; r->cell = o; return; }
    if (!strcmp(t, "tr")) r->cell = 0;
    if (!strcmp(t, "br")) { rd_put(r); if (r->started) { if (r->x == r->indent) r->y += rd_rows(r, rd_font(r)); rd_line(r); } return; }
    if (!strcmp(t, "hr")) { unsigned char *p; rd_block(r, 6); if (!r->started) return; if (r->outn + 12 > OUT) rd_flush(r); p = r->out + r->outn; *p++ = 'B'; p16(&p, 8); p16(&p, r->y); p16(&p, r->w - 16); p16(&p, 1); *p++ = 11; r->outn = p - r->out; r->y += 7; r->anch = r->y; return; }
    if (!strcmp(t, "pre")) { rd_block(r, 8); r->pre = o; return; }
    if (!strcmp(t, "blockquote")) { rd_block(r, 8); r->quote = o; r->indent = r->x = o ? 28 : 8; return; }
    if (rd_is(r, " ul ol dl ")) { rd_block(r, r->li ? 0 : 6); r->li += o ? 1 : -1; if (r->li < 0) r->li = 0; r->indent = r->x = 8 + 16 * (r->li > 4 ? 4 : r->li); r->flat = o && r->strip; return; }
    if (!strcmp(t, "li")) { rd_block(r, 2); r->bullet = o && r->li; return; }
    if (!strcmp(t, "form")) { r->action[0] = r->extra[0] = 0; r->post = !o; if (o) { static char a[256]; rd_unent(r->href); rd_join(a, sizeof(a), r->base, *r->href ? r->href : r->base); a[strcspn(a, "?#")] = 0; strcpy(r->action, a); strcpy(r->extra, "?"); if (tolower((unsigned char)r->type[0]) == 'p') r->post = 1; } rd_block(r, 4); return; }
    if (!strcmp(t, "input") && o) {
        if (!strcmp(r->type, "hidden") && *r->name && !r->post && strlen(r->extra) + strlen(r->name) + strlen(r->value) + 3 < sizeof(r->extra)) sprintf(r->extra + strlen(r->extra), "%s=%s&", r->name, r->value);
        else if (!*r->type || !strcmp(r->type, "text") || !strcmp(r->type, "search")) rd_field(r);
        return; }
    if (rd_is(r, " p figure table article section header footer main nav form fieldset aside ")) { rd_block(r, 8); if (o && !strcmp(t, "main")) r->go = r->y; return; }
    if (rd_is(r, " div tr dt dd figcaption address option center body ")) { rd_block(r, 0); return; }
}
static void rd_attr(struct Reader *r)
{
    r->attr[r->nattr] = 0; r->val[r->nval] = 0;
    if (!strcmp(r->attr, "href") || !strcmp(r->attr, "src") || !strcmp(r->attr, "action")) strcpy(r->href, r->val); else if (!strcmp(r->attr, "name")) snprintf(r->name, sizeof(r->name), "%s", r->val); else if (!strcmp(r->attr, "type") || !strcmp(r->attr, "method")) { int i; snprintf(r->type, sizeof(r->type), "%s", r->val); for (i = 0; r->type[i]; i++) r->type[i] = tolower((unsigned char)r->type[i]); }
    else if (!strcmp(r->attr, "value")) snprintf(r->value, sizeof(r->value), "%s", r->val); else if (!strcmp(r->attr, "width")) r->iw = strchr(r->val, '%') ? 0 : atoi(r->val); else if (!strcmp(r->attr, "height")) r->ih = strchr(r->val, '%') ? 0 : atoi(r->val); else if (!strcmp(r->attr, "class")) rd_class(r); else if (!strcmp(r->attr, "hidden") || !strcmp(r->attr, "hreflang") /* the same page in another language: Wikipedia has 300 */ || (!strcmp(r->attr, "style") && (strstr(r->val, "display:none") || strstr(r->val, "display: none")))) r->hidden = 1;
    r->nattr = r->nval = 0;
}
enum { R_TEXT, R_OPEN, R_NAME, R_ATTR, R_EQ, R_VAL, R_BANG, R_COMMENT, R_ENT };
static void rd_feed(struct Reader *r, const char *d, int n)
{
    for (r->read += n; n-- > 0; d++) { int c = (unsigned char)*d;
    again:
        switch (r->st) {
        case R_TEXT: if (c == '<') { r->st = R_OPEN; r->ntag = r->close = 0; } else if (r->skip[0]) break; else if (c == '&') { r->st = R_ENT; r->entn = 0; } else rd_byte(r, c); break;
        case R_ENT: if (c == ';' || r->entn == 9 || !(isalnum(c) || c == '#')) { int e; r->ent[r->entn] = 0; r->st = R_TEXT; if ((e = rd_entity(r->ent))) { rd_letter(r, e); if (c != ';') goto again; } else { int i; rd_letter(r, '&'); for (i = 0; i < r->entn; i++) rd_letter(r, r->ent[i]); goto again; } } else r->ent[r->entn++] = c; break;
        case R_OPEN: if (c == '/') { r->close = 1; r->st = R_NAME; } else if (c == '!' || c == '?') { r->st = R_BANG; r->q = 0; } else if (isalpha(c)) { r->st = R_NAME; goto again; } else { r->st = R_TEXT; if (!r->skip[0]) rd_letter(r, '<'); goto again; } r->href[0] = r->name[0] = r->type[0] = r->value[0] = 0; r->hidden = r->strip = r->iw = r->ih = 0; r->nattr = r->nval = 0; break;
        case R_NAME: if (r->ntag == 0 && !r->close) { r->href[0] = r->name[0] = r->type[0] = r->value[0] = 0; r->hidden = r->strip = r->iw = r->ih = 0; r->nattr = r->nval = 0; }
            if (isalnum(c) || c == '-') { if (r->ntag < 11) r->tag[r->ntag++] = tolower(c); } else { r->tag[r->ntag] = 0; r->st = R_ATTR; goto again; } break;
        case R_ATTR: if (c == '>') { if (r->nattr) rd_attr(r); r->st = R_TEXT; rd_tag(r); } else if (c == '=') { r->st = R_EQ; } else if (isspace(c) || c == '/') { if (r->nattr) rd_attr(r); } else if (r->skip[0] && (c == '"' || c == '\'')) break; else if (r->nattr < 11) r->attr[r->nattr++] = tolower(c); break;
        case R_EQ: if (isspace(c)) break; r->st = R_VAL; if (c == '"' || c == '\'') { r->q = c; break; } r->q = 0; goto again;
        case R_VAL: if (r->q ? c == r->q : isspace(c) || c == '>') { rd_attr(r); r->st = R_ATTR; if (c == '>' && !r->q) goto again; } else if (r->nval < 511) r->val[r->nval++] = c; break;
        case R_BANG: if (c == '-' && r->q < 2) { if (++r->q == 2) { r->st = R_COMMENT; r->q = 0; } } else if (c == '>') r->st = R_TEXT; else r->q = 3; break;
        case R_COMMENT: if (c == '-') r->q++; else { if (c == '>' && r->q >= 2) r->st = R_TEXT; r->q = 0; } break;
        } }
}
static void rd_open(struct Reader *r, RdSend send, const char *url, int w, int ph, int zoom, int tall)
{
    memset(r, 0, sizeof(*r)); r->send = send; r->w = w; r->ph = ph; r->zoom = zoom; r->tall = tall; snprintf(r->url, sizeof(r->url), "%s", url); strcpy(r->base, r->url); r->indent = r->x = 8; r->y = 4; r->post = 1; r->anch = -1;
}
/* The page is done: gives back the memory that its addresses do not need. It may only be followed and read after this, not fed */
static struct Reader *rd_shrink(struct Reader *r) { struct Reader *n = (struct Reader *)realloc(r, offsetof(struct Reader, pool) + r->pooln + 1); return n ? n : r; }
static void rd_end(struct Reader *r) { rd_block(r, 0); if (!r->started) { const char *m = "There is nothing to read on this page without its scripts."; for (; *m; m++) rd_letter(r, *m); rd_block(r, 0); } rd_flush(r); rd_height(r, r->y + 10); if (r->go > 0 && !r->gone) { unsigned char b[2], *p = b; p16(&p, r->go); r->send('V', b, 2); } r->send('E', 0, 0); }
static int rd_follow(struct Reader *r, int id, const char *text, char *out, int room)      /* the address behind a link, or behind a filled-in field */
{
    char *e; int n; if (id < 1 || id > r->nlinks) return 0;
    e = r->pool + r->link[id - 1]; if (*e == 'I') return 0; if (*e == 'L') { static char h[520]; snprintf(h, sizeof h, "%s%s", e[1] == 1 ? "/wiki/" : "", e + (e[1] == 1 ? 2 : 1)); rd_join(out, room, r->base, h); return 1; }
    snprintf(out, room - 3, "%s=", e + 1); n = strlen(out); for (; *text && n < room - 4; text++) if (isalnum((unsigned char)*text)) out[n++] = *text; else n += sprintf(out + n, "%%%02X", (unsigned char)*text); out[n] = 0; return 1;
}
