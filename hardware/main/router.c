/* Negotiated congestion router (PathFinder) for the two outer layers on a 0.05 mm grid.
   All nets are laid with 0.12 mm tracks and 0.45 mm vias. Nets may first share room; what
   is shared gets dearer every round until nobody shares. Input and output: router.py.

   gcc -O3 -o router router.c -lm */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { float f; int n; } Entry;
static Entry *heap; static int count, room;
static int w, h, size, nets;
static int16_t *fixedT, *fixedV;        /* owner of the only net that may pass: 0 all, -1 none */
static uint8_t *quietZone, *noisyZone, *split;  /* closed to quiet nets, to noisy nets, to fast ones */
static uint8_t *dear;                    /* how many times the usual price a via costs here */
static uint8_t *useT, *useV, *ringQ, *ringN;   /* how many nets take this place */
static float *history;
static int32_t *mark, stamp = 0;
static float *best; static int32_t *back, *seen, *done, round_ = 0;

typedef struct { int group; int cell; } Pin;
typedef struct { int kind, fast, pins, groups; Pin *pin; int *cells; int length, cap; int failed; } Net;
static Net *net;

static void push(float f, int n) {
    if (count == room) { room = room ? room * 2 : 1 << 20; heap = realloc(heap, room * sizeof *heap); }
    int i = count++;
    while (i) { int p = (i - 1) / 2; if (heap[p].f <= f) break; heap[i] = heap[p]; i = p; }
    heap[i].f = f; heap[i].n = n;
}
static int pop(void) {
    int n = heap[0].n; Entry x = heap[--count]; int i = 0;
    for (;;) {
        int c = 2 * i + 1;
        if (c >= count) break;
        if (c + 1 < count && heap[c + 1].f < heap[c].f) c++;
        if (heap[c].f >= x.f) break;
        heap[i] = heap[c]; i = c;
    }
    heap[i] = x;
    return n;
}

/* Centres closer than this (in 0.05 mm) are too close: track to track 0.24 mm, via to track
   0.405 mm, via to via 0.57 mm, noisy to quiet 0.64 mm (0.8 mm from a via). */
static void disc(uint8_t *map, int offset, int cell, float r, int add) {
    int cx = cell % w, cy = cell / w, m = (int)r;
    for (int dy = -m; dy <= m; dy++) for (int dx = -m; dx <= m; dx++) {
        int x = cx + dx, y = cy + dy;
        if (dx * dx + dy * dy >= r * r - 1e-3 || x < 0 || y < 0 || x >= w || y >= h) continue;
        int n = offset + y * w + x;
        if (mark[n] == stamp) continue;
        mark[n] = stamp;
        map[n] += add;
    }
}
static int isvia(Net *a, int i) {
    return i + 1 < a->length && a->cells[i] >= 0 && a->cells[i + 1] >= 0 && a->cells[i] % size == a->cells[i + 1] % size;
}
static void lay(Net *a, int add) {
    stamp++;
    for (int i = 0; i < a->length; i++) if (a->cells[i] >= 0) {
        int c = a->cells[i], p = c % size, l = c / size;
        disc(useT, l * size, p, 4.8f, add);
        if (isvia(a, i)) { disc(useT, 0, p, 8.1f, add); disc(useT, size, p, 8.1f, add); }
    }
    stamp++;
    for (int i = 0; i < a->length; i++) if (a->cells[i] >= 0) disc(useV, 0, a->cells[i] % size, isvia(a, i) ? 11.4f : 8.1f, add);
    if (a->kind) {
        uint8_t *ring = a->kind == 1 ? ringQ : ringN;
        stamp++;
        for (int i = 0; i < a->length; i++) if (a->cells[i] >= 0) {
            int c = a->cells[i], p = c % size, l = c / size;
            disc(ring, l * size, p, 12.8f, add);
            if (isvia(a, i)) { disc(ring, 0, p, 16.0f, add); disc(ring, size, p, 16.0f, add); }
        }
    }
}

static float pressure, growth = 1.35f, memory = 0.6f; static int again = 30;
static inline int shared(int id, int cell) {
    int kind = net[id].kind;
    return useT[cell] + (kind == 1 ? ringN[cell] : kind == 2 ? ringQ[cell] : 0);
}
static inline float track(int id, int cell) {
    int o = fixedT[cell];
    if (o && o != id) return INFINITY;
    if (net[id].kind == 1 && quietZone[cell]) return INFINITY;
    if (net[id].kind == 2 && noisyZone[cell]) return INFINITY;
    if (net[id].fast && split[cell]) return INFINITY;
    return (1 + history[cell]) * (1 + pressure * shared(id, cell));
}
/* A via is 0.165 mm wider to each side than a track: is what a track may touch near it? */
static int nearby(int id, int p, uint8_t *quiet, uint8_t *noisy) {
    uint8_t *map = net[id].kind == 1 ? quiet : net[id].kind == 2 ? noisy : 0;
    if (!map) return 0;
    for (int dy = -3; dy <= 3; dy++) for (int dx = -3; dx <= 3; dx++) {
        int x = p % w + dx, y = p / w + dy;
        if (x < 0 || y < 0 || x >= w || y >= h) continue;
        if (map[y * w + x] || map[size + y * w + x]) return 1;
    }
    return 0;
}
static inline int crowded(int id, int p) {
    return useV[p] + nearby(id, p, ringN, ringQ);
}
static inline float via(int id, int p) {
    int o = fixedV[p];
    if (o && o != id || nearby(id, p, quietZone, noisyZone)) return INFINITY;
    return 40 * dear[p] * (1 + pressure * crowded(id, p));
}

/* Join the groups of pins of one net; its own copper must be taken off the maps before. */
static int connect(int id) {
    Net *a = &net[id];
    static uint8_t *joined; static int32_t *tree; static int cap;
    if (!joined) joined = malloc(100000);
    memset(joined, 0, a->groups);
    a->length = 0; a->failed = 0;
    joined[0] = 1;
    static int32_t *goal; static int32_t goalstamp = 0;
    if (!goal) goal = calloc(2 * size, 4);
    (void)tree; (void)cap;
    for (int left = a->groups - 1; left; left--) {
        int gx0 = 1 << 30, gy0 = 1 << 30, gx1 = -1, gy1 = -1;
        goalstamp++;
        round_++;
        count = 0;
        for (int i = 0; i < a->pins; i++) if (!joined[a->pin[i].group]) {
            int c = a->pin[i].cell, x = c % size % w, y = c % size / w;
            goal[c] = goalstamp;
            if (x < gx0) gx0 = x;
            if (x > gx1) gx1 = x;
            if (y < gy0) gy0 = y;
            if (y > gy1) gy1 = y;
        }
#define REST(c) ({ int p_ = (c) % size, x_ = p_ % w, y_ = p_ / w; \
        int dx_ = x_ < gx0 ? gx0 - x_ : x_ > gx1 ? x_ - gx1 : 0, dy_ = y_ < gy0 ? gy0 - y_ : y_ > gy1 ? y_ - gy1 : 0; \
        dx_ + dy_ - 0.586f * (dx_ < dy_ ? dx_ : dy_); })
#define OPEN(c, cost, from) do { int c_ = (c); float v_ = (cost); \
        if (seen[c_] != round_ || v_ < best[c_]) { seen[c_] = round_; best[c_] = v_; back[c_] = (from); push(v_ + REST(c_), c_); } } while (0)
        for (int i = 0; i < a->pins; i++) if (joined[a->pin[i].group]) OPEN(a->pin[i].cell, 0, -1);
        for (int i = 0; i < a->length; i++) if (a->cells[i] >= 0) OPEN(a->cells[i], 0, -1);
        static const int mx[8] = {1, 1, 0, -1, -1, -1, 0, 1}, my[8] = {0, 1, 1, 1, 0, -1, -1, -1};
        int hit = -1;
        while (count) {
            int c = pop();
            if (done[c] == round_) continue;
            done[c] = round_;
            if (goal[c] == goalstamp) { hit = c; break; }
            int l = c / size, p = c % size, x = p % w, y = p / w, was = -1;
            if (back[c] >= 0 && back[c] / size == l) {
                int q = back[c] % size;
                for (int d = 0; d < 8; d++) if (q % w + mx[d] == x && q / w + my[d] == y) was = d;
            }
            for (int d = 0; d < 8; d++) {
                int X = x + mx[d], Y = y + my[d];
                if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                int turn = was < 0 ? 0 : (d - was + 8) % 8;
                if (turn >= 3 && turn <= 5) continue;                   /* no sharp corners */
                int m = l * size + Y * w + X;
                if (done[m] == round_) continue;
                float t = track(id, m);
                if (!isfinite(t)) continue;
                float along = (l ? my[d] : mx[d]) ? 1.0f : 1.25f;       /* front across, back down */
                OPEN(m, best[c] + t * (d & 1 ? 1.4142f : along) + (turn ? 0.4f : 0), c);
            }
            int m = (1 - l) * size + p;
            if (done[m] != round_) {
                float t = track(id, m) * 0 + via(id, p);
                if (isfinite(t) && isfinite(track(id, m))) OPEN(m, best[c] + t, c);
            }
        }
        if (hit < 0) { a->failed = 1; return 0; }
        int g = -1;
        for (int i = 0; i < a->pins; i++) if (a->pin[i].cell == hit && !joined[a->pin[i].group]) g = a->pin[i].group;
        joined[g] = 1;
        int n = 1;
        for (int c = hit; c >= 0; c = back[c]) n++;
        if (a->length + n > a->cap) { a->cap = 2 * (a->length + n); a->cells = realloc(a->cells, a->cap * sizeof(int)); }
        for (int c = hit; c >= 0; c = back[c]) a->cells[a->length++] = c;
        a->cells[a->length++] = -1;
    }
    return 1;
}

static int conflicts(int id, int learn) {
    Net *a = &net[id];
    int bad = 0;
    lay(a, -1);
    for (int i = 0; i < a->length; i++) if (a->cells[i] >= 0) {
        int c = a->cells[i], s = shared(id, c) > 0;
        if (isvia(a, i) && crowded(id, c % size)) s = 1;
        if (s) { bad++; if (learn) history[c] += memory; }
    }
    lay(a, 1);
    return bad;
}

#define LOAD(p, n) do { p = malloc((size_t)(n) * sizeof *p); if (fread(p, sizeof *p, n, in) != (size_t)(n)) return 2; } while (0)

int main(int argc, char **argv) {
    if (argc < 4) return 1;
    FILE *in = fopen(argv[1], "rb");
    int head[3];
    if (!in || fread(head, 4, 3, in) != 3) return 2;
    w = head[0]; h = head[1]; nets = head[2]; size = w * h;
    int rounds = atoi(argv[3]);
    if (argc > 5) { growth = atof(argv[4]); memory = atof(argv[5]); }
    if (argc > 6) again = atoi(argv[6]);
    LOAD(fixedT, 2 * size); LOAD(fixedV, size); LOAD(quietZone, 2 * size); LOAD(noisyZone, 2 * size); LOAD(split, 2 * size); LOAD(dear, size);
    net = calloc(nets + 1, sizeof *net);
    for (int i = 1; i <= nets; i++) {
        int a[4];
        if (fread(a, 4, 4, in) != 4) return 2;
        net[i].kind = a[0]; net[i].fast = a[1]; net[i].groups = a[2]; net[i].pins = a[3];
        LOAD(net[i].pin, a[3]);
    }
    fclose(in);
    useT = calloc(2 * size, 1); useV = calloc(size, 1); ringQ = calloc(2 * size, 1); ringN = calloc(2 * size, 1);
    history = calloc(2 * size, 4); mark = calloc(2 * size, 4);
    best = malloc(8L * size); back = malloc(8L * size); seen = calloc(2 * size, 4); done = calloc(2 * size, 4);
    pressure = 0.3f;
    int bad = 0;
    for (int r = 0; r < rounds; r++) {
        int moved = 0;
        for (int i = 1; i <= nets; i++) {
            if (r && !net[i].failed && !conflicts(i, 0)) continue;
            if (r) lay(&net[i], -1);
            if (!connect(i) && !r) printf("no way at all for net %d\n", i);
            lay(&net[i], 1);
            moved++;
        }
        bad = 0; int cells = 0;
        for (int i = 1; i <= nets; i++) { int c = conflicts(i, 1); cells += c; bad += c > 0 || net[i].failed; }
        printf("round %d: %d nets laid, %d in conflict at %d places\n", r, moved, bad, cells);
        fflush(stdout);
        if (!bad) break;
        pressure = pressure * growth > 60 ? 60 : pressure * growth;
        if (r % again == again - 1) pressure = 1;       /* start over with what was learnt */
    }
    for (int i = 1; i <= nets; i++) if (conflicts(i, 0)) {          /* where it is too tight */
        lay(&net[i], -1);
        printf("net %d:", i);
        int lx = -99, ly = -99;
        for (int k = 0; k < net[i].length; k++) {
            int c = net[i].cells[k];
            if (c < 0 || !(shared(i, c) || (isvia(&net[i], k) && crowded(i, c % size)))) continue;
            int x = c % size % w, y = c % size / w;
            if (abs(x - lx) + abs(y - ly) < 50) continue;
            lx = x; ly = y;
            printf(" %.2f,%.2f%c", x / 20.0, y / 20.0, c < size ? 'F' : 'B');
        }
        printf("\n");
        lay(&net[i], 1);
    }
    FILE *out = fopen(argv[2], "wb");
    for (int i = 1; i <= nets; i++) {
        int a[3] = {i, net[i].length, net[i].failed ? -1 : conflicts(i, 0)};
        fwrite(a, 4, 3, out); fwrite(net[i].cells, 4, net[i].length, out);
    }
    fclose(out);
    return bad ? 3 : 0;
}
