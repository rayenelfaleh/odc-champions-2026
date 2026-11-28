#pragma GCC optimize("O3,omit-frame-pointer,inline")
// Hypersonic bot: single-agent beam search with a survivability check (space-time BFS over
// the passive blast timeline) and a passive tail that credits bombs placed late in the horizon.
#include <bits/stdc++.h>
#include <unordered_set>
#include <unordered_map>
using namespace std;
typedef unsigned char u8;

static const int W = 13, H = 11, N = W * H;
enum { FLOOR = 0, WALL = 1, BOX = 2, BOXR = 3, BOXB = 4, ITR = 5, ITB = 6 };
static double GAMMA = 0.96, PEND_W = 0.8, DIST_W = 0.02;
static double BUDGET_MS = 35.0;
static int DEPTH = 12;

struct Bomb { int16_t pos; int8_t timer, owner, range; };
struct St {
    u8 cell[N];
    Bomb b[40];
    int nb, pos, bl, range;
};

static int nbr[N][5];  // 0 = self, 1..4 = U D L R, -1 outside
static int ME = 0;
static double ITEM_R = 0.3, ITEM_B = 0.3;  // value of an item pickup in boxes
static bool FAKE = false;  // pessimistic model: each opponent with a bomb left drops one on its cell now
static double GP[64];

static inline bool walkable(u8 c) { return c == FLOOR || c == ITR || c == ITB; }
static inline bool isBox(u8 c) { return c >= BOX && c <= BOXB; }

// One explosion phase: timers drop, bombs at 0 explode (chains), boxes/items hit are removed.
// hit (optional, N bytes) receives every blasted cell. Returns boxes credited to ME.
static int blast(St& s, u8* hit, bool* dead, int16_t* defer = nullptr, int* ndefer = nullptr) {
    if (hit) memset(hit, 0, N);
    if (dead) *dead = false;
    int q[40], qn = 0;
    bool exf[40];
    for (int i = 0; i < s.nb; i++) {
        exf[i] = false;
        if (--s.b[i].timer <= 0) { exf[i] = true; q[qn++] = i; }
    }
    if (ndefer) *ndefer = 0;
    if (!qn) return 0;
    int8_t at[N];
    memset(at, -1, sizeof at);
    for (int i = 0; i < s.nb; i++) at[s.b[i].pos] = i;
    u8 bh[N], ih[N], hh[N];
    memset(bh, 0, N); memset(ih, 0, N); memset(hh, 0, N);
    for (int qi = 0; qi < qn; qi++) {
        const Bomb& bo = s.b[q[qi]];
        hh[bo.pos] = 1;
        for (int d = 1; d <= 4; d++) {
            int cur = bo.pos;
            for (int k = 1; k < bo.range; k++) {
                cur = nbr[cur][d];
                if (cur < 0) break;
                u8 c = s.cell[cur];
                if (c == WALL) break;
                hh[cur] = 1;
                if (isBox(c)) { bh[cur] |= (bo.owner == ME) ? 2 : 1; break; }
                if (c == ITR || c == ITB) { ih[cur] = 1; break; }
                if (at[cur] >= 0) {
                    for (int j = 0; j < s.nb; j++)
                        if (s.b[j].pos == cur && !exf[j]) { exf[j] = true; q[qn++] = j; }
                    break;
                }
            }
        }
    }
    int mine = 0;
    for (int p = 0; p < N; p++) {
        if (bh[p]) {
            if (defer) defer[(*ndefer)++] = (int16_t)p;
            else { u8 c = s.cell[p]; s.cell[p] = c == BOXR ? ITR : c == BOXB ? ITB : FLOOR; }
            if (bh[p] & 2) mine++;
        } else if (ih[p]) s.cell[p] = FLOOR;
    }
    int w = 0;
    for (int i = 0; i < s.nb; i++) {
        if (exf[i]) { if (s.b[i].owner == ME) s.bl++; }
        else s.b[w++] = s.b[i];
    }
    s.nb = w;
    if (dead) *dead = hh[s.pos] != 0;
    if (hit) memcpy(hit, hh, N);
    return mine;
}

struct Res { int boxes, items; bool ok; };

// Opponent bombs predicted by a short search from each opponent's seat: inserted at their depth.
struct Pred { int8_t depth; int16_t pos; int8_t range, owner; };
static Pred g_pred[64];
static int g_npred = 0;

// Full round for ME: blast, then action (0..4 move dir, 5..9 same + bomb). ok=false: illegal or dead.
static Res step(St& s, int a, int depth = 0) {
    Res r{0, 0, false};
    bool dead;
    int16_t defer[N];
    int ndefer = 0;
    r.boxes = blast(s, nullptr, &dead, defer, &ndefer);
    if (dead) return r;
    int dir = a % 5;
    bool bomb = a >= 5;
    int old = s.pos;
    bool bombHere = false;
    for (int i = 0; i < s.nb; i++) if (s.b[i].pos == old) bombHere = true;
    bool place = false;
    if (bomb) {
        if (s.bl <= 0 || bombHere || s.nb >= 40) return r;
        place = true;
    }
    int q = old;
    if (dir) {
        q = nbr[old][dir];
        if (q < 0 || !walkable(s.cell[q])) return r;
        for (int i = 0; i < s.nb; i++) if (s.b[i].pos == q) return r;
    }
    int placeRange = s.range;
    s.pos = q;
    if (s.cell[q] == ITR) { s.range++; s.cell[q] = FLOOR; r.items = 1; }
    else if (s.cell[q] == ITB) { s.bl++; s.cell[q] = FLOOR; r.items = 2; }
    int preDrop = s.nb;  // simultaneous drops: occupancy is checked against bombs from before this round's drops
    if (place) {
        s.b[s.nb++] = Bomb{(int16_t)old, 8, (int8_t)ME, (int8_t)placeRange};
        s.bl--;
    }
    for (int i = 0; i < g_npred; i++) if (g_pred[i].depth == depth && s.nb < 40) {
        bool occ = false;
        for (int j = 0; j < preDrop; j++) if (s.b[j].pos == g_pred[i].pos) occ = true;
        if (!occ) s.b[s.nb++] = Bomb{g_pred[i].pos, 8, g_pred[i].owner, g_pred[i].range};
    }
    for (int i = 0; i < ndefer; i++) {  // destroyed boxes leave only now (after the moves)
        int p = defer[i]; u8 c = s.cell[p];
        s.cell[p] = c == BOXR ? ITR : c == BOXB ? ITB : FLOOR;
    }
    r.ok = true;
    return r;
}

// Can ME stay alive until every bomb on the board is gone, whatever it does with its moves?
static bool survivableFrom(const St& s0, const bool* start);
static bool survivable(const St& s0) {
    if (s0.nb == 0) return true;
    bool start[N] = {};
    start[s0.pos] = true;
    return survivableFrom(s0, start);
}

// Space-time BFS: can a player starting anywhere in `start` stay alive until every bomb is gone?
static bool survivableFrom(const St& s0, const bool* start) {
    if (s0.nb == 0) return true;
    St s = s0;
    static u8 danger[12][N], pass[12][N];
    int K = 0;
    while (s.nb > 0 && K < 11) {
        K++;
        u8 before[N];
        memcpy(before, s.cell, N);
        blast(s, danger[K], nullptr);
        for (int p = 0; p < N; p++) pass[K][p] = walkable(before[p]);
        for (int i = 0; i < s.nb; i++) pass[K][s.b[i].pos] = 0;
    }
    bool cur[N], nxt[N];
    memcpy(cur, start, sizeof cur);
    for (int k = 1; k <= K; k++) {
        bool any = false;
        for (int p = 0; p < N; p++) if (cur[p] && danger[k][p]) cur[p] = false;
        memcpy(nxt, cur, sizeof cur);
        for (int p = 0; p < N; p++) if (cur[p]) {
            any = true;
            for (int d = 1; d <= 4; d++) { int q = nbr[p][d]; if (q >= 0 && pass[k][q]) nxt[q] = true; }
        }
        if (!any) return false;
        memcpy(cur, nxt, sizeof cur);
    }
    return true;
}

// Value of the boxes my bombs still on the board will break if nothing else changes.
static double tail(St s, int depth) {
    double v = 0;
    for (int k = 1; s.nb > 0 && k <= 10; k++)
        v += blast(s, nullptr, nullptr) * GP[depth + k];
    return v;
}

static int nearestBoxDist(const St& s) {
    int px = s.pos % W, py = s.pos / W, best = 99;
    for (int p = 0; p < N; p++) if (isBox(s.cell[p])) {
        int d = abs(p % W - px) + abs(p / W - py);
        if (d < best) best = d;
    }
    return best == 99 ? 0 : best;
}

static bool PTAIL = false;
static unordered_map<uint64_t, double> g_tailCache;
static uint64_t hashBoard(const St& s) {
    uint64_t h = 1469598103934665603ULL;
    for (int p = 0; p < N; p++) { h ^= s.cell[p]; h *= 1099511628211ULL; }
    uint64_t bs = 0;
    for (int i = 0; i < s.nb; i++)
        bs += ((uint64_t)(s.b[i].pos * 16 + s.b[i].timer) * 0x9E3779B97F4A7C15ULL) ^ ((uint64_t)s.b[i].owner << 40) ^ ((uint64_t)s.b[i].range << 48);
    return h ^ (bs * 31);
}
// Boxes my bombs on the board will really break (timeline with chains and enemy-first blasts), discounted from now.
static double pendingExact(const St& s) {
    uint64_t k = hashBoard(s);
    auto it = g_tailCache.find(k);
    if (it != g_tailCache.end()) return it->second;
    double v = tail(s, 0);
    g_tailCache[k] = v;
    return v;
}

struct Node { St s; double acc, val; int first; bool fs, parentFs; u8 path[24]; };

// Pessimistic opponent model as a soft penalty: nearby opponents with a bomb left may drop one on their cell now.
struct Fake { int pos, range, owner; };
static Fake g_fakes[4];
static int g_nfakes = 0;
static double FAKE_PENALTY = 3.0;
static double TRAP_BONUS = 0.0;
static int POS_CAP_DIV = 0;
static bool ICURVE = false;  // local beams: at most max(2, width/POS_CAP_DIV) states per cell
static int g_oppPos[4], g_nopp = 0;
static bool g_oppDoomed[4];

// Opponent at `op` (it may still take one step this round): no escape from the bombs of state s?
static bool oppTrapped(const St& s, int op) {
    bool start[N] = {};
    start[op] = true;
    for (int d = 1; d <= 4; d++) {
        int q = nbr[op][d];
        if (q < 0 || !walkable(s.cell[q])) continue;
        bool bomb = false;
        for (int i = 0; i < s.nb; i++) if (s.b[i].pos == q) bomb = true;
        if (!bomb) start[q] = true;
    }
    return !survivableFrom(s, start);
}

static bool survivableWithFakes(St s, int depth) {
    int t = 9 - depth;
    if (t < 1) return true;
    for (int i = 0; i < g_nfakes && s.nb < 40; i++) {
        bool occ = false;
        for (int j = 0; j < s.nb; j++) if (s.b[j].pos == g_fakes[i].pos) occ = true;
        if (!occ) s.b[s.nb++] = Bomb{(int16_t)g_fakes[i].pos, (int8_t)t, (int8_t)g_fakes[i].owner, (int8_t)g_fakes[i].range};
    }
    return survivable(s);
}

static uint64_t hashSt(const St& s) {
    uint64_t h = 1469598103934665603ULL;
    for (int p = 0; p < N; p++) { h ^= s.cell[p]; h *= 1099511628211ULL; }
    uint64_t bs = 0;
    for (int i = 0; i < s.nb; i++)
        bs += ((uint64_t)(s.b[i].pos * 16 + s.b[i].timer) * 0x9E3779B97F4A7C15ULL) ^ ((uint64_t)s.b[i].owner << 40) ^ ((uint64_t)s.b[i].range << 48);
    h ^= bs; h *= 1099511628211ULL;
    h ^= (uint64_t)s.pos * 1048576ULL + (uint64_t)s.bl * 1024ULL + (uint64_t)s.range; h *= 1099511628211ULL;
    return h;
}

using Clock = chrono::steady_clock;
static double msSince(Clock::time_point t0) {
    return chrono::duration<double, milli>(Clock::now() - t0).count();
}

struct Out { int fallback = -1; int action = 0; double val = -1e18; int depth = 0; bool complete = false; long nodes = 0; u8 path[24]; int plen = 0; };

static Out search(const St& root, int width, int D, Clock::time_point t0, double budget) {
    Out out;
    vector<Node> beam(1), kids;
    beam[0].s = root; beam[0].acc = 0; beam[0].val = 0; beam[0].first = -1; beam[0].fs = true;
    int lastGood = -1;
    for (int d = 1; d <= D; d++) {
        kids.clear();
        for (const Node& nd : beam) {
            for (int a = 0; a < 10; a++) {
                Node c = nd;
                Res r = step(c.s, a, d);
                if (!r.ok) continue;
                out.nodes++;
                double itemv = r.items == 1 ? ITEM_R : r.items == 2 ? ITEM_B : 0;
                if (ICURVE && r.items) {
                    if (r.items == 1) itemv = c.s.range <= 5 ? 0.7 : 0.1;  // range after pickup
                    else {
                        int total = c.s.bl;
                        for (int i = 0; i < c.s.nb; i++) if (c.s.b[i].owner == ME) total++;
                        itemv = total <= 3 ? 0.9 : total <= 5 ? 0.4 : 0.1;
                    }
                }
                double gain = r.boxes + itemv;
                c.acc += gain * GP[d];
                c.first = (d == 1) ? a : nd.first;
                if (d == 1 && a >= 5 && TRAP_BONUS > 0)
                    for (int o = 0; o < g_nopp; o++)
                        if (!g_oppDoomed[o] && oppTrapped(c.s, g_oppPos[o])) c.acc += TRAP_BONUS;
                c.parentFs = nd.fs;
                c.path[d - 1] = (u8)a;
                double pend = 0;
                if (PTAIL) pend = PEND_W * GP[d] * pendingExact(c.s);
                else {
                    u8 credited[N] = {};
                    bool bombAt[N] = {};
                    for (int i = 0; i < c.s.nb; i++) bombAt[c.s.b[i].pos] = true;
                    for (int i = 0; i < c.s.nb; i++) if (c.s.b[i].owner == ME) {
                        const Bomb& bo = c.s.b[i];
                        int cnt = 0;
                        for (int dd = 1; dd <= 4; dd++) {
                            int cur = bo.pos;
                            for (int k = 1; k < bo.range; k++) {
                                cur = nbr[cur][dd];
                                if (cur < 0 || c.s.cell[cur] == WALL) break;
                                if (isBox(c.s.cell[cur])) { if (!credited[cur]) { credited[cur] = 1; cnt++; } break; }
                                if (c.s.cell[cur] == ITR || c.s.cell[cur] == ITB || bombAt[cur]) break;
                            }
                        }
                        pend += PEND_W * cnt * GP[d + bo.timer];
                    }
                }
                c.val = c.acc + pend - DIST_W * nearestBoxDist(c.s) * GP[d];
                kids.push_back(c);
            }
        }
        if (kids.empty()) break;
        sort(kids.begin(), kids.end(), [](const Node& x, const Node& y) { return x.val > y.val; });
        vector<Node> next;
        unordered_set<uint64_t> seen;
        int checked = 0;
        int cap = FAKE_PENALTY > 0 ? width * 2 : width;
        int posCount[N] = {};
        int POS_CAP = POS_CAP_DIV > 0 ? max(2, width / POS_CAP_DIV) : 0;
        for (Node& c : kids) {
            if ((int)next.size() >= cap || checked > width * 4) break;
            if (!seen.insert(hashSt(c.s)).second) continue;
            checked++;
            if (POS_CAP > 0 && posCount[c.s.pos] >= POS_CAP) continue;
            if (!survivable(c.s)) continue;
            posCount[c.s.pos]++;
            if (FAKE_PENALTY > 0 && g_nfakes > 0) {
                c.fs = survivableWithFakes(c.s, d);
            }
            next.push_back(c);
            if ((checked & 31) == 0 && msSince(t0) > budget) { out.fallback = lastGood; return out; }
        }
        if (FAKE_PENALTY > 0 && g_nfakes > 0) {
            for (Node& c : next) if (!c.fs && c.parentFs) { c.acc -= FAKE_PENALTY * GP[d]; c.val -= FAKE_PENALTY * GP[d]; }
            sort(next.begin(), next.end(), [](const Node& x, const Node& y) { return x.val > y.val; });
            if ((int)next.size() > width) next.resize(width);
        }
        if (msSince(t0) > budget) { out.fallback = lastGood; return out; }  // incomplete: caller keeps the previous result
        if (next.empty()) {
            // every continuation dies: keep the best first action found so far
            out.action = lastGood >= 0 ? lastGood : kids[0].first;  // doomed: best-scoring first move
            out.depth = d - 1; out.complete = true;
            return out;
        }
        beam.swap(next);
        lastGood = beam[0].first;
    }
    double best = -1e18;
    for (const Node& nd : beam) {
        double v = nd.acc + tail(nd.s, D);
        if (v > best) { best = v; out.action = nd.first; memcpy(out.path, nd.path, sizeof out.path); out.plen = D; }
    }
    out.val = best; out.depth = D; out.complete = true;
    return out;
}

static int PRED_DEPTH = 4;     // 0 = off
static double PRED_SLICE = 0.12; // share of the budget per opponent

// Run our own search from an opponent's seat and record the bombs it plans in the next PRED_DEPTH turns.
static void predictOpponent(const St& root, int pos, int bl, int range, int id, Clock::time_point t0, double deadline) {
    St so = root;
    so.pos = pos; so.bl = bl; so.range = range;
    int saveME = ME, saveNopp = g_nopp, saveFakes = g_nfakes, saveNpred = g_npred;
    double saveFP = FAKE_PENALTY;
    ME = id; g_nopp = 0; g_nfakes = 0; g_npred = 0; FAKE_PENALTY = 0;
    Out o = search(so, 24, 8, t0, deadline);
    ME = saveME; g_nopp = saveNopp; g_nfakes = saveFakes; g_npred = saveNpred; FAKE_PENALTY = saveFP;
    if (!o.complete || o.plen == 0) return;
    St sim = so;
    ME = id;
    int n = min(PRED_DEPTH, o.plen);
    Pred found[24]; int nf = 0;
    int keep = g_npred; g_npred = 0;
    for (int d = 1; d <= n; d++) {
        int a = o.path[d - 1];
        int before = sim.pos, r = sim.range;
        Res res = step(sim, a, 0);
        if (!res.ok) break;
        if (a >= 5) found[nf++] = Pred{(int8_t)d, (int16_t)before, (int8_t)r, (int8_t)id};
    }
    ME = saveME; g_npred = keep;
    for (int i = 0; i < nf && g_npred < 64; i++) g_pred[g_npred++] = found[i];
}

int main() {
    for (int p = 0; p < N; p++) {
        int x = p % W, y = p / W;
        nbr[p][0] = p;
        nbr[p][1] = y > 0 ? p - W : -1;
        nbr[p][2] = y < H - 1 ? p + W : -1;
        nbr[p][3] = x > 0 ? p - 1 : -1;
        nbr[p][4] = x < W - 1 ? p + 1 : -1;
    }
    FAKE = getenv("HS_FAKE") != nullptr;
    if (const char* e = getenv("HS_GAMMA")) GAMMA = atof(e);
    if (const char* e = getenv("HS_PEND")) PEND_W = atof(e);
    if (const char* e = getenv("HS_DIST")) DIST_W = atof(e);
    if (const char* e = getenv("HS_DEPTH")) DEPTH = atoi(e);
    ICURVE = getenv("HS_ICURVE") != nullptr;
    PTAIL = getenv("HS_PTAIL") != nullptr;
    if (const char* e = getenv("HS_PRED")) PRED_DEPTH = atoi(e);
    if (const char* e = getenv("HS_POSCAP")) POS_CAP_DIV = atoi(e);
    if (const char* e = getenv("HS_TRAP")) TRAP_BONUS = atof(e);
    if (const char* e = getenv("HS_FP")) FAKE_PENALTY = atof(e);
    if (const char* e = getenv("HS_ITEM")) ITEM_R = ITEM_B = atof(e);
    if (const char* e = getenv("HS_BUDGET")) BUDGET_MS = atof(e);
    GP[0] = 1;
    for (int i = 1; i < 64; i++) GP[i] = GP[i - 1] * GAMMA;
    if (DEPTH > 20) DEPTH = 20;
    int w, h;
    if (scanf("%d %d %d", &w, &h, &ME) != 3) return 0;
    while (true) {
        char row[64];
        St s;
        memset(&s, 0, sizeof s);
        if (scanf("%s", row) != 1) return 0;
        auto t0 = Clock::now();
        for (int y = 0; y < H; y++) {
            if (y > 0 && scanf("%s", row) != 1) return 0;
            for (int x = 0; x < W; x++) {
                char c = row[x];
                u8 v = FLOOR;
                if (c == 'X') v = WALL;
                else if (c == '0') v = BOX;
                else if (c == '1') v = BOXR;
                else if (c == '2') v = BOXB;
                s.cell[y * W + x] = v;
            }
        }
        int ne;
        if (scanf("%d", &ne) != 1) return 0;
        struct Opp { int pos, bl, range, id; } opps[4];
        int nopp = 0;
        for (int i = 0; i < ne; i++) {
            int t, o, x, y, p1, p2;
            if (scanf("%d %d %d %d %d %d", &t, &o, &x, &y, &p1, &p2) != 6) return 0;
            int p = y * W + x;
            if (t == 0) {
                if (o == ME) { s.pos = p; s.bl = p1; s.range = p2; }
                else if (nopp < 4) opps[nopp++] = Opp{p, p1, p2, o};
            } else if (t == 1) {
                if (s.nb < 40) s.b[s.nb++] = Bomb{(int16_t)p, (int8_t)p1, (int8_t)o, (int8_t)p2};
            } else if (t == 2) {
                s.cell[p] = (p1 == 1) ? ITR : ITB;
            }
        }
        g_nopp = 0;
        for (int i = 0; i < nopp; i++) {
            g_oppPos[g_nopp] = opps[i].pos;
            g_oppDoomed[g_nopp] = TRAP_BONUS > 0 && oppTrapped(s, opps[i].pos);
            g_nopp++;
        }

        if (FAKE) for (int i = 0; i < nopp; i++) {
            bool occupied = false;
            for (int j = 0; j < s.nb; j++) if (s.b[j].pos == opps[i].pos) occupied = true;
            if (opps[i].bl > 0 && !occupied && s.nb < 36)
                s.b[s.nb++] = Bomb{(int16_t)opps[i].pos, 9, (int8_t)opps[i].id, (int8_t)opps[i].range};
        }
        {
            fprintf(stderr, "IN pos=%d bl=%d r=%d nb=%d:", s.pos, s.bl, s.range, s.nb);
            for (int i = 0; i < s.nb; i++) fprintf(stderr, " (%d,%d t%d o%d r%d)", s.b[i].pos % W, s.b[i].pos / W, s.b[i].timer, s.b[i].owner, s.b[i].range);
            fprintf(stderr, "\n");
        }
        g_npred = 0;
        if (PRED_DEPTH > 0)
            for (int i = 0; i < nopp; i++)
                predictOpponent(s, opps[i].pos, opps[i].bl, opps[i].range, opps[i].id, t0, msSince(t0) + BUDGET_MS * PRED_SLICE);
        g_nfakes = 0;
        for (int i = 0; i < nopp; i++) {
            int dist = abs(opps[i].pos % W - s.pos % W) + abs(opps[i].pos / W - s.pos / W);
            bool predicted = false;  // an opponent already modelled by prediction gets no fake bomb
            for (int k = 0; k < g_npred; k++) if (g_pred[k].owner == opps[i].id && g_pred[k].depth <= 2) predicted = true;
            if (opps[i].bl > 0 && dist <= 8 && !predicted)
                g_fakes[g_nfakes++] = Fake{opps[i].pos, opps[i].range, opps[i].id};
        }
        Out best;
        long nodes = 0;
        int usedW = 0;
        for (int width = 24; width <= 3000; width *= 2) {
            double before = msSince(t0);
            Out o = search(s, width, DEPTH, t0, width == 24 ? min(2 * BUDGET_MS, 60.0) : BUDGET_MS);
            nodes += o.nodes;
            if (!o.complete) {
                if (usedW == 0 && o.fallback >= 0) best.action = o.fallback;  // first width timed out: keep its best layer
                break;
            }
            best = o; usedW = width;
            double took = msSince(t0) - before;
            if (msSince(t0) + took * 2.3 > BUDGET_MS) break;
        }
        int a = best.action < 0 ? 0 : best.action;  // search found nothing legal: stay
        int dir = a % 5;
        int tgt = nbr[s.pos][dir];
        if (tgt < 0) tgt = s.pos;
        printf("%s %d %d\n", a >= 5 ? "BOMB" : "MOVE", tgt % W, tgt / W);
        fflush(stdout);
        fprintf(stderr, "t=%.1fms w=%d nodes=%ld val=%.2f a=%d pred=%d\n", msSince(t0), usedW, nodes, best.val, a, g_npred);
    }
}
