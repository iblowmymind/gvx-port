/*
 * vfs_index.c - the release index: build it from layer directories, map it, look up.
 *
 * File layout (native byte order, all release platforms are little-endian; the header
 * records it): header, layer table (string offsets), entries, string table.  Entry 0 is
 * the root directory.  Entries are in breadth-first order and the children of each
 * directory are contiguous and sorted by name (byte order), so a lookup is one binary
 * search per path component and a directory listing is a slice.
 */
#include "vfs_internal.h"
#include "sha256.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

struct vfs_idx {
    void *map;
    size_t len;
    const struct vfs_idx_header *h;
    const struct vfs_ientry *e;
    const uint32_t *layers;
    const char *str;
};

/* ------------------------------------------------------------------ reading */
struct vfs_idx *vfs_idx_open(const char *path)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) < 0 || (size_t)st.st_size < sizeof(struct vfs_idx_header)) {
        close(fd);
        errno = EINVAL;
        return NULL;
    }
    void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return NULL;
    const struct vfs_idx_header *h = m;
    if (memcmp(h->magic, VFS_IDX_MAGIC, 8) || h->version != VFS_IDX_VERSION || h->endian != 0x01020304 ||
        h->file_len != (uint64_t)st.st_size || h->entries_off + (uint64_t)h->nentries * sizeof(struct vfs_ientry) > h->file_len ||
        h->strtab_off + h->strtab_len > h->file_len || h->nentries == 0) {
        munmap(m, (size_t)st.st_size);
        errno = EINVAL;
        return NULL;
    }
    struct vfs_idx *ix = calloc(1, sizeof *ix);
    ix->map = m;
    ix->len = (size_t)st.st_size;
    ix->h = h;
    ix->e = (const struct vfs_ientry *)((const char *)m + h->entries_off);
    ix->layers = (const uint32_t *)((const char *)m + h->layers_off);
    ix->str = (const char *)m + h->strtab_off;
    return ix;
}

void vfs_idx_close(struct vfs_idx *ix)
{
    if (!ix) return;
    munmap(ix->map, ix->len);
    free(ix);
}

uint32_t vfs_idx_count(const struct vfs_idx *ix) { return ix->h->nentries; }
const struct vfs_ientry *vfs_idx_entry(const struct vfs_idx *ix, uint32_t n) { return n < ix->h->nentries ? &ix->e[n] : NULL; }
const char *vfs_idx_str(const struct vfs_idx *ix, uint32_t off) { return off < ix->h->strtab_len ? ix->str + off : ""; }
uint32_t vfs_idx_nlayers(const struct vfs_idx *ix) { return ix->h->nlayers; }
const char *vfs_idx_layer(const struct vfs_idx *ix, uint32_t n) { return n < ix->h->nlayers ? vfs_idx_str(ix, ix->layers[n]) : ""; }

const struct vfs_ientry *vfs_idx_child(const struct vfs_idx *ix, const struct vfs_ientry *dir, const char *name)
{
    if (!dir || dir->type != VFS_T_DIR) return NULL;
    uint32_t lo = dir->child_start, hi = dir->child_start + dir->child_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        int c = strcmp(name, ix->str + ix->e[mid].name);
        if (!c) return &ix->e[mid];
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return NULL;
}

const struct vfs_ientry *vfs_idx_lookup(const struct vfs_idx *ix, const char *path)
{
    const struct vfs_ientry *e = &ix->e[0];
    char comp[256];
    for (const char *p = path; *p;) {
        while (*p == '/') p++;
        if (!*p) break;
        size_t l = strcspn(p, "/");
        if (l >= sizeof comp) return NULL;
        memcpy(comp, p, l);
        comp[l] = 0;
        if (!(e = vfs_idx_child(ix, e, comp))) return NULL;
        p += l;
    }
    return e;
}

const char *vfs_idx_path(const struct vfs_idx *ix, const struct vfs_ientry *e, char *buf, size_t n)
{
    const struct vfs_ientry *chain[256];
    int d = 0;
    while (e != &ix->e[0] && d < 256) { chain[d++] = e; e = &ix->e[e->parent]; }
    size_t o = 0;
    if (!d) { snprintf(buf, n, "/"); return buf; }
    buf[0] = 0;
    while (d--) o += snprintf(buf + o, o < n ? n - o : 0, "/%s", ix->str + chain[d]->name);
    return buf;
}

/* ------------------------------------------------------------------ building */
struct bnode {
    char *name, *disk, *link, *native;
    struct bnode **kids;
    int nkids, cap;
    int layer;
    char type;
    uint8_t klass, flags, has_sha;
    uint32_t mode, uid, gid;
    uint64_t size;
    int64_t mtime;
    uint8_t sha[32];
};

static void bfree(struct bnode *b)
{
    if (!b) return;
    for (int i = 0; i < b->nkids; i++) bfree(b->kids[i]);
    free(b->kids); free(b->name); free(b->disk); free(b->link); free(b->native); free(b);
}

static struct bnode *bkid(struct bnode *d, const char *name)
{
    for (int i = 0; i < d->nkids; i++) if (!strcmp(d->kids[i]->name, name)) return d->kids[i];
    return NULL;
}

static struct bnode *badd(struct bnode *d, const char *name)
{
    if (d->nkids == d->cap) {
        d->cap = d->cap ? d->cap * 2 : 8;
        d->kids = realloc(d->kids, d->cap * sizeof *d->kids);
    }
    struct bnode *b = calloc(1, sizeof *b);
    b->name = strdup(name);
    d->kids[d->nkids++] = b;
    return b;
}

static void breset(struct bnode *b)
{
    for (int i = 0; i < b->nkids; i++) bfree(b->kids[i]);
    b->nkids = 0;
    free(b->disk); free(b->link);
    b->disk = b->link = NULL;
}

struct bctx { char *err; size_t errlen; const char *layerdir; int layer; };

static int bwalk(struct bctx *c, struct bnode *dir, const char *rel_disk, const char *rel_guest)
{
    char hp[VFS_PATH_MAX];
    snprintf(hp, sizeof hp, "%s%s%s", c->layerdir, *rel_disk ? "/" : "", rel_disk);
    DIR *d = opendir(hp);
    if (!d) { snprintf(c->err, c->errlen, "%s: %s", hp, strerror(errno)); return -1; }
    struct dirent *de;
    int rc = 0;
    while (rc == 0 && (de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        /* port-root's native builds of SPARC programs: not part of the guest's view */
        if (!*rel_disk && !strcmp(de->d_name, VFS_NATIVE_DIR)) continue;
        char tname[256];
        const char *name = de->d_name;
        if (vfs_name_decode(de->d_name, tname, sizeof tname)) name = tname;
        else if (vfs_name_reserved(de->d_name)) {
            snprintf(c->err, c->errlen, "%s/%s: a reserved name in a release layer", hp, de->d_name);
            rc = -1;
            break;
        }
        char cdisk[VFS_PATH_MAX], cguest[VFS_PATH_MAX], cp[VFS_PATH_MAX];
        if ((size_t)snprintf(cdisk, sizeof cdisk, "%s%s%s", rel_disk, *rel_disk ? "/" : "", de->d_name) >= sizeof cdisk ||
            (size_t)snprintf(cguest, sizeof cguest, "%s%s%s", rel_guest, *rel_guest ? "/" : "", name) >= sizeof cguest ||
            (size_t)snprintf(cp, sizeof cp, "%s/%s", hp, de->d_name) >= sizeof cp) {
            snprintf(c->err, c->errlen, "%s/%s: path too long", hp, de->d_name);
            rc = -1;
            break;
        }
        struct stat st;
        if (lstat(cp, &st) < 0) { snprintf(c->err, c->errlen, "%s: %s", cp, strerror(errno)); rc = -1; break; }
        char type = S_ISDIR(st.st_mode) ? VFS_T_DIR : S_ISLNK(st.st_mode) ? VFS_T_LINK : S_ISREG(st.st_mode) ? VFS_T_FILE : 0;
        if (!type) { snprintf(c->err, c->errlen, "%s: not a file, directory or symbolic link", cp); rc = -1; break; }
        struct bnode *b = bkid(dir, name);
        if (!b) b = badd(dir, name);
        else if (b->type != VFS_T_DIR || type != VFS_T_DIR) breset(b);
        b->layer = c->layer;
        b->type = type;
        b->mode = st.st_mode & 07777;
        b->size = type == VFS_T_FILE ? (uint64_t)st.st_size : 0;
        b->mtime = st.st_mtime;
        b->has_sha = 0;
        free(b->disk);
        b->disk = strcmp(cdisk, cguest) ? strdup(cdisk) : NULL;
        if (type == VFS_T_LINK) {
            char t[VFS_PATH_MAX];
            ssize_t l = readlink(cp, t, sizeof t - 1);
            if (l < 0) { snprintf(c->err, c->errlen, "%s: %s", cp, strerror(errno)); rc = -1; break; }
            t[l] = 0;
            free(b->link);
            b->link = strdup(t);
            b->size = (uint64_t)l;
        }
        if (type == VFS_T_DIR) rc = bwalk(c, b, cdisk, cguest);
    }
    closedir(d);
    return rc;
}

static struct bnode *bfind(struct bnode *root, const char *path)
{
    struct bnode *b = root;
    char comp[256];
    for (const char *p = path; *p && b;) {
        while (*p == '/') p++;
        if (!*p) break;
        size_t l = strcspn(p, "/");
        if (l >= sizeof comp) return NULL;
        memcpy(comp, p, l);
        comp[l] = 0;
        b = bkid(b, comp);
        p += l;
    }
    return b;
}

static int load_attrs(struct bnode *root, const char *attrs, char *err, size_t errlen)
{
    FILE *f = fopen(attrs, "r");
    if (!f) { snprintf(err, errlen, "%s: %s", attrs, strerror(errno)); return -1; }
    char line[VFS_PATH_MAX + 512];
    int ln = 0, rc = 0;
    while (fgets(line, sizeof line, f)) {
        ln++;
        char *s = line;
        s[strcspn(s, "\r\n")] = 0;
        if (!*s || *s == '#') continue;
        char path[VFS_PATH_MAX], klass[32], flags[128], native[VFS_PATH_MAX];
        unsigned uid, gid, mode;
        if (sscanf(s, "%4095s %u %u %o %31s %127s %4095s", path, &uid, &gid, &mode, klass, flags, native) != 7) {
            snprintf(err, errlen, "%s:%d: expected: path uid gid mode class flags native", attrs, ln);
            rc = -1;
            break;
        }
        struct bnode *b = bfind(root, path);
        if (!b) { snprintf(err, errlen, "%s:%d: %s is in no layer", attrs, ln, path); rc = -1; break; }
        b->uid = uid; b->gid = gid; b->mode = mode & 07777;
        if (!strcmp(klass, "program")) b->klass = VFS_C_PROGRAM;
        else if (!strcmp(klass, "config")) b->klass = VFS_C_CONFIG;
        else if (!strcmp(klass, "data")) b->klass = VFS_C_DATA;
        else { snprintf(err, errlen, "%s:%d: unknown class %s", attrs, ln, klass); rc = -1; break; }
        b->flags &= ~VFS_F_PINNED;
        if (strstr(flags, "pinned")) b->flags |= VFS_F_PINNED;
        free(b->native);
        b->native = strcmp(native, "-") ? strdup(native) : NULL;
    }
    fclose(f);
    return rc;
}

struct sbuf { char *p; size_t n, cap; };
static uint32_t sput(struct sbuf *s, const char *str)
{
    if (!str) return 0;
    size_t l = strlen(str) + 1;
    if (s->n + l > s->cap) {
        while (s->n + l > s->cap) s->cap = s->cap ? s->cap * 2 : 65536;
        s->p = realloc(s->p, s->cap);
    }
    memcpy(s->p + s->n, str, l);
    uint32_t off = (uint32_t)s->n;
    s->n += l;
    return off;
}

static int kidcmp(const void *a, const void *b)
{
    return strcmp((*(struct bnode *const *)a)->name, (*(struct bnode *const *)b)->name);
}

static int hash_files(struct bnode *b, const struct vfs_build_layer *layers, const char *gpath, char *err, size_t errlen)
{
    if (b->type == VFS_T_FILE && !b->has_sha) {
        char hp[VFS_PATH_MAX];
        snprintf(hp, sizeof hp, "%s/%s", layers[b->layer].dir, b->disk ? b->disk : gpath + 1);
        if (vfs_sha256_file(hp, b->sha) < 0) { snprintf(err, errlen, "%s: %s", hp, strerror(errno)); return -1; }
        b->has_sha = 1;
    }
    for (int i = 0; i < b->nkids; i++) {
        char cp[VFS_PATH_MAX];
        snprintf(cp, sizeof cp, "%s/%s", strcmp(gpath, "/") ? gpath : "", b->kids[i]->name);
        if (hash_files(b->kids[i], layers, cp, err, errlen) < 0) return -1;
    }
    return 0;
}

int vfs_idx_build(const char *out, const struct vfs_build_layer *layers, int nlayers, const char *attrs,
                  char *err, size_t errlen)
{
    struct bnode *root = calloc(1, sizeof *root);
    root->name = strdup("");
    root->type = VFS_T_DIR;
    root->mode = 0755;
    int rc = 0;
    for (int i = 0; i < nlayers && rc == 0; i++) {
        struct bctx c = {err, errlen, layers[i].dir, i};
        struct stat st;
        if (stat(layers[i].dir, &st) < 0 || !S_ISDIR(st.st_mode)) {
            snprintf(err, errlen, "%s: not a directory", layers[i].dir);
            rc = -1;
            break;
        }
        root->layer = i;
        root->mode = st.st_mode & 07777;
        root->mtime = st.st_mtime;
        rc = bwalk(&c, root, "", "");
    }
    if (rc == 0 && attrs) rc = load_attrs(root, attrs, err, errlen);
    if (rc == 0) rc = hash_files(root, layers, "/", err, errlen);
    if (rc) { bfree(root); return -1; }

    /* breadth-first serialization */
    size_t qcap = 1024, qn = 0;
    struct bnode **q = malloc(qcap * sizeof *q);
    uint32_t *parent = malloc(qcap * sizeof *parent);
    q[qn] = root; parent[qn++] = 0;
    struct sbuf s = {0};
    sput(&s, "");
    struct vfs_ientry *ents = NULL;
    size_t ecap = 0;
    for (size_t i = 0; i < qn; i++) {
        struct bnode *b = q[i];
        if (i >= ecap) { ecap = ecap ? ecap * 2 : 1024; ents = realloc(ents, ecap * sizeof *ents); }
        struct vfs_ientry *e = &ents[i];
        memset(e, 0, sizeof *e);
        e->name = sput(&s, b->name);
        e->parent = parent[i];
        e->disk = b->disk ? sput(&s, b->disk) : 0;
        e->link = b->link ? sput(&s, b->link) : 0;
        e->native = b->native ? sput(&s, b->native) : 0;
        e->layer = (uint8_t)b->layer;
        e->type = (uint8_t)b->type;
        e->klass = b->klass;
        e->flags = b->flags | (b->disk ? VFS_F_ESCAPED : 0);
        e->mode = b->mode; e->uid = b->uid; e->gid = b->gid;
        e->size = b->size; e->mtime = b->mtime;
        memcpy(e->sha256, b->sha, 32);
        if (b->type == VFS_T_DIR) {
            qsort(b->kids, b->nkids, sizeof *b->kids, kidcmp);
            e->child_start = (uint32_t)qn;
            e->child_count = (uint32_t)b->nkids;
            for (int k = 0; k < b->nkids; k++) {
                if (qn == qcap) {
                    qcap *= 2;
                    q = realloc(q, qcap * sizeof *q);
                    parent = realloc(parent, qcap * sizeof *parent);
                }
                q[qn] = b->kids[k];
                parent[qn++] = (uint32_t)i;
            }
        }
    }
    uint32_t *lay = malloc(nlayers * sizeof *lay);
    for (int i = 0; i < nlayers; i++) lay[i] = sput(&s, layers[i].name);

    struct vfs_idx_header h;
    memset(&h, 0, sizeof h);
    memcpy(h.magic, VFS_IDX_MAGIC, 8);
    h.version = VFS_IDX_VERSION;
    h.endian = 0x01020304;
    h.nentries = (uint32_t)qn;
    h.nlayers = (uint32_t)nlayers;
    h.layers_off = sizeof h;
    h.entries_off = (h.layers_off + nlayers * sizeof(uint32_t) + 7) & ~7ull;
    h.strtab_off = h.entries_off + qn * sizeof(struct vfs_ientry);
    h.strtab_len = s.n;
    h.file_len = h.strtab_off + s.n;

    char tmp[VFS_PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s.tmp%d", out, (int)getpid());
    FILE *f = fopen(tmp, "wb");
    if (!f) { snprintf(err, errlen, "%s: %s", tmp, strerror(errno)); rc = -1; }
    else {
        static const char zero[8];
        fwrite(&h, sizeof h, 1, f);
        fwrite(lay, sizeof *lay, nlayers, f);
        fwrite(zero, 1, h.entries_off - (h.layers_off + nlayers * sizeof(uint32_t)), f);
        fwrite(ents, sizeof *ents, qn, f);
        fwrite(s.p, 1, s.n, f);
        if (fclose(f) != 0 || rename(tmp, out) != 0) {
            snprintf(err, errlen, "%s: %s", out, strerror(errno));
            unlink(tmp);
            rc = -1;
        }
    }
    free(lay); free(ents); free(s.p); free(q); free(parent);
    bfree(root);
    return rc;
}

/* ------------------------------------------------------------------ the manifest */
static void jstr(FILE *f, const char *s)
{
    fputc('"', f);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '"' || *p == '\\') fprintf(f, "\\%c", *p);
        else if (*p < 0x20) fprintf(f, "\\u%04x", *p);
        else fputc(*p, f);
    }
    fputc('"', f);
}

int vfs_idx_manifest(const struct vfs_idx *ix, const char *out, const char *head_json)
{
    FILE *f = fopen(out, "w");
    if (!f) return -1;
    static const char *const cls[] = {"data", "config", "program"};
    fprintf(f, "{\n%s%s  \"schema\": 1,\n  \"layers\": [", head_json ? head_json : "", head_json && *head_json ? "" : "");
    for (uint32_t i = 0; i < vfs_idx_nlayers(ix); i++) {
        if (i) fputs(", ", f);
        jstr(f, vfs_idx_layer(ix, i));
    }
    fputs("],\n  \"files\": [\n", f);
    char path[VFS_PATH_MAX];
    for (uint32_t i = 1; i < vfs_idx_count(ix); i++) {
        const struct vfs_ientry *e = vfs_idx_entry(ix, i);
        vfs_idx_path(ix, e, path, sizeof path);
        fputs("    {\"layer\": ", f);
        jstr(f, vfs_idx_layer(ix, e->layer));
        fputs(", \"path\": ", f);
        jstr(f, path + 1);
        fprintf(f, ", \"type\": \"%c\", \"mode\": \"%04o\", \"uid\": %u, \"gid\": %u", e->type, e->mode, e->uid, e->gid);
        if (e->type == VFS_T_FILE) {
            char hx[65];
            vfs_sha256_hex(e->sha256, hx);
            fprintf(f, ", \"size\": %llu, \"sha256\": \"%s\"", (unsigned long long)e->size, hx);
        }
        if (e->type == VFS_T_LINK) { fputs(", \"target\": ", f); jstr(f, vfs_idx_str(ix, e->link)); }
        fprintf(f, ", \"class\": \"%s\"", cls[e->klass < 3 ? e->klass : 0]);
        if (e->native) { fputs(", \"native\": ", f); jstr(f, vfs_idx_str(ix, e->native)); }
        if (e->flags & VFS_F_PINNED) fputs(", \"pinned\": true", f);
        if (e->disk) { fputs(", \"disk\": ", f); jstr(f, vfs_idx_str(ix, e->disk)); }
        fprintf(f, "}%s\n", i + 1 < vfs_idx_count(ix) ? "," : "");
    }
    fputs("  ]\n}\n", f);
    return fclose(f);
}

/* ------------------------------------------------------------------ helpers */
int vfs_sha256_file(const char *path, uint8_t out[32])
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    struct sha256 s;
    sha256_init(&s);
    char b[65536];
    ssize_t r;
    while ((r = read(fd, b, sizeof b)) > 0) sha256_update(&s, b, (size_t)r);
    int e = errno;
    close(fd);
    if (r < 0) { errno = e; return -1; }
    sha256_final(&s, out);
    return 0;
}

void vfs_sha256_hex(const uint8_t h[32], char out[65])
{
    static const char hx[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) { out[2 * i] = hx[h[i] >> 4]; out[2 * i + 1] = hx[h[i] & 15]; }
    out[64] = 0;
}

static int namecmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int vfs_disk_escape_tree(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return -1;
    char **names = NULL;
    size_t n = 0, cap = 0;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (n == cap) { cap = cap ? cap * 2 : 64; names = realloc(names, cap * sizeof *names); }
        names[n++] = strdup(de->d_name);
    }
    closedir(d);
    qsort(names, n, sizeof *names, namecmp);
    int renamed = 0, rc = 0;
    for (size_t i = 0; i < n; i++) {
        char tn[256];
        int escaped = vfs_name_decode(names[i], tn, sizeof tn);
        int need = !escaped && vfs_name_reserved(names[i]);
        for (size_t k = 0; k < i && !need && !escaped; k++) {
            char kn[256];
            const char *other = vfs_name_decode(names[k], kn, sizeof kn) ? NULL : names[k];
            if (other && vfs_case_eq(other, names[i])) need = 1;
        }
        char from[VFS_PATH_MAX], to[VFS_PATH_MAX], esc[600];
        snprintf(from, sizeof from, "%s/%s", dir, names[i]);
        if (need) {
            vfs_name_escape(names[i], esc, sizeof esc);
            snprintf(to, sizeof to, "%s/%s", dir, esc);
            if (rename(from, to) < 0) { rc = -1; break; }
            renamed++;
            snprintf(from, sizeof from, "%s", to);
        }
        struct stat st;
        if (lstat(from, &st) == 0 && S_ISDIR(st.st_mode)) {
            int r = vfs_disk_escape_tree(from);
            if (r < 0) { rc = -1; break; }
            renamed += r;
        }
    }
    for (size_t i = 0; i < n; i++) free(names[i]);
    free(names);
    return rc < 0 ? -1 : renamed;
}
