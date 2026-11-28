#pragma GCC optimize("O3,omit-frame-pointer,inline")
// Tron Battle bot v4 (C++, 2-4 players).
// Board: 30x20 stored with stride 32 and one padding row above and below (index = (y+1)*32+x),
// so a cell index is also its bit in an 11-word bitboard; padding cells are never free.
// - Trails rebuilt from the head seen every turn (the input only gives tail + head).
// - 2 players in one region: iterative-deepening alpha-beta over the sequential moves,
//   leaf = chamber-aware Voronoi difference (side to move wins distance ties).
// - Separated: space filling (longest-path DFS with a parity bound, Warnsdorff ordering).
// - 3-4 players: paranoid alpha-beta (every opponent minimises my score), Voronoi leaf; only the
//   opponents in my region are searched, and of those only the ones bordering my territory move
//   (one opponent left in my region: the 2-player search).
#include <bits/stdc++.h>
using namespace std;
using Clock = chrono::steady_clock;
typedef unsigned long long u64;

static const int W = 30, H = 20, S = 32, NC = 22 * 32, NW = NC / 64;  // 704 cells, 11 words
static const int OFF[4] = {-S, S, -1, 1};
static const char* DNAME[4] = {"UP", "DOWN", "LEFT", "RIGHT"};
inline int idx(int x, int y) { return (y + 1) * S + x; }
inline int colour(int c) { return ((c & 31) + (c >> 5)) & 1; }

struct BB {
    u64 w[NW];
};
inline void bbClear(BB& b) { memset(b.w, 0, sizeof b.w); }
inline void bbSet(BB& b, int c) { b.w[c >> 6] |= 1ULL << (c & 63); }
inline void bbReset(BB& b, int c) { b.w[c >> 6] &= ~(1ULL << (c & 63)); }
inline bool bbTest(const BB& b, int c) { return (b.w[c >> 6] >> (c & 63)) & 1; }
inline int bbCount(const BB& b) {
    int n = 0;
    for (int i = 0; i < NW; i++) n += __builtin_popcountll(b.w[i]);
    return n;
}
// 4-neighbours of s, not masked
inline void bbExpand(const BB& s, BB& o) {
    for (int i = 0; i < NW; i++) {
        u64 v = s.w[i];
        u64 l = (v << 1) | (i ? s.w[i - 1] >> 63 : 0);
        u64 r = (v >> 1) | (i + 1 < NW ? s.w[i + 1] << 63 : 0);
        u64 u = (v << 32) | (i ? s.w[i - 1] >> 32 : 0);
        u64 d = (v >> 32) | (i + 1 < NW ? s.w[i + 1] << 32 : 0);
        o.w[i] = l | r | u | d;
    }
}

unsigned char grid[NC];  // 0 free, 255 wall/padding, else owner+1
BB freeB;                 // free cells
int head[4];
bool alive[4];
int nP, me;
vector<int> trailCells[4];

inline void occupy(int c, int v) { grid[c] = v; bbReset(freeB, c); }
inline void release(int c) { grid[c] = 0; bbSet(freeB, c); }

Clock::time_point t0;
const double DEFAULT_BUDGET_MS = 40.0;  // server turns spiked to 89.6 ms with a 50 ms budget; 40 ms costs no strength (sim 51%)
double budgetMs = DEFAULT_BUDGET_MS;
bool timeUp = false;
long long nodes = 0;
inline double elapsed() { return chrono::duration<double, milli>(Clock::now() - t0).count(); }
inline bool checkTime() {
    if ((++nodes & 63) == 0 && elapsed() > budgetMs) timeUp = true;
    return timeUp;
}

void initGrid() {
    for (int c = 0; c < NC; c++) grid[c] = 255;
    bbClear(freeB);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) release(idx(x, y));
}

// ---------- Voronoi on bitboards ----------
// heads in move order (first wins distance ties). own[i] = cells player i reaches first.
// Returns true when no player's region touches another's (all separated).
BB own[4];
bool voronoi(const int* heads, int k) {
    BB fr[4], vis, nx[4], ex;
    bbClear(vis);
    for (int i = 0; i < k; i++) {
        bbClear(own[i]); bbClear(fr[i]);
        if (heads[i] >= 0) { bbSet(fr[i], heads[i]); bbSet(vis, heads[i]); }
    }
    while (true) {
        for (int i = 0; i < k; i++) {
            bbExpand(fr[i], ex);
            for (int w = 0; w < NW; w++) nx[i].w[w] = ex.w[w] & freeB.w[w] & ~vis.w[w];
        }
        bool any = false;
        for (int i = 0; i < k; i++)  // ties: earlier player in move order takes the cell
            for (int w = 0; w < NW; w++) {
                u64 v = nx[i].w[w] & ~vis.w[w];
                vis.w[w] |= v;
                own[i].w[w] |= v;
                fr[i].w[w] = v;
                any |= v != 0;
            }
        if (!any) break;
    }
    for (int i = 0; i < k; i++) {
        if (heads[i] < 0) continue;
        BB a = own[i];
        bbSet(a, heads[i]);
        bbExpand(a, ex);
        for (int j = 0; j < k; j++) {
            if (j == i || heads[j] < 0) continue;
            BB b = own[j];
            bbSet(b, heads[j]);
            for (int w = 0; w < NW; w++)
                if (ex.w[w] & b.w[w]) return false;
        }
    }
    return true;
}

// cells reachable from s (s excluded) inside mask
void flood(int s, const BB& mask, BB& out) {
    BB fr, ex;
    bbClear(fr); bbClear(out);
    bbSet(fr, s);
    while (true) {
        bbExpand(fr, ex);
        bool any = false;
        for (int w = 0; w < NW; w++) {
            u64 v = ex.w[w] & mask.w[w] & ~out.w[w];
            fr.w[w] = v;
            out.w[w] |= v;
            any |= v != 0;
        }
        if (!any) break;
    }
}

BB parityMask[2];
// Upper bound on the length of a path starting at s inside region r (s not in r).
int parityBoundRegion(int s, const BB& r) {
    BB t;
    int cnt[2];
    for (int p = 0; p < 2; p++) {
        for (int w = 0; w < NW; w++) t.w[w] = r.w[w] & parityMask[p].w[w];
        cnt[p] = bbCount(t);
    }
    int sc = colour(s);
    int other = cnt[sc ^ 1], same = cnt[sc];
    return other > same ? 2 * same + 1 : 2 * other;
}
int parityBound(int s) {
    BB r;
    flood(s, freeB, r);
    return parityBoundRegion(s, r);
}

// ---------- chamber (articulation point) estimate ----------
// Space a player can actually use inside region R: DFS tree from the head with Tarjan low-links.
// A subtree hanging off an articulation point can be entered but not left: only the best one counts.
static int disc[NC], low[NC], chm[NC], hng[NC], tstamp[NC];
static int curT, tsGen = 1;
static const BB* region;
void chDFS(int u, int parent) {
    tstamp[u] = tsGen; disc[u] = low[u] = ++curT;
    int ch = 1, hg = 0;
    for (int j = 0; j < 4; j++) {
        int v = u + OFF[j];
        if (v == parent || !bbTest(*region, v)) continue;
        if (tstamp[v] != tsGen) {
            chDFS(v, u);
            if (low[v] < low[u]) low[u] = low[v];
            if (low[v] >= disc[u]) {
                int b = chm[v] + hng[v];
                if (b > hg) hg = b;
            } else {
                ch += chm[v];
                if (hng[v] > hg) hg = hng[v];
            }
        } else if (disc[v] < low[u]) low[u] = disc[v];
    }
    chm[u] = ch; hng[u] = hg;
}
int chamberSpace(int root, const BB& R) {
    region = &R; tsGen++; curT = 0;
    tstamp[root] = tsGen; disc[root] = low[root] = ++curT;
    int best = 0;
    for (int j = 0; j < 4; j++) {
        int v = root + OFF[j];
        if (!bbTest(R, v) || tstamp[v] == tsGen) continue;
        chDFS(v, root);
        int b = chm[v] + hng[v];
        if (b > best) best = b;
    }
    return best;
}
int chamberFree(int root) {
    BB r;
    flood(root, freeB, r);
    return chamberSpace(root, r);
}

bool reachable(int a, int b) {
    BB r, ex;
    flood(a, freeB, r);
    bbSet(r, a);
    bbExpand(r, ex);
    return bbTest(ex, b);
}

// ---------- endgame: longest path ----------
long long fillNodes;
double fillDeadline;
int fillDFS(int s) {
    if (timeUp) return 0;
    if ((++fillNodes & 255) == 0 && elapsed() > fillDeadline) { timeUp = true; return 0; }
    int best = 0;
    int moves[4], deg[4], m = 0;
    for (int j = 0; j < 4; j++) {
        int n = s + OFF[j];
        if (grid[n]) continue;
        int dg = 0;
        for (int k = 0; k < 4; k++) dg += grid[n + OFF[k]] == 0;
        moves[m] = n; deg[m] = dg; m++;
    }
    for (int i = 0; i < m; i++)  // Warnsdorff: fewest onward exits first
        for (int j = i + 1; j < m; j++)
            if (deg[j] < deg[i]) { swap(deg[i], deg[j]); swap(moves[i], moves[j]); }
    int ubs[4], nodeUB = 0;
    for (int i = 0; i < m; i++) {
        occupy(moves[i], 9);
        ubs[i] = 1 + parityBound(moves[i]);
        release(moves[i]);
        nodeUB = max(nodeUB, ubs[i]);
    }
    for (int i = 0; i < m; i++) {
        if (ubs[i] <= best) continue;
        int n = moves[i];
        occupy(n, 9);
        int v = 1 + fillDFS(n);
        if (v > best) best = v;
        release(n);
        if (timeUp) break;
        if (best >= nodeUB) break;  // proven optimal for this node
    }
    return best;
}

int chooseFill(int s) {
    vector<array<int, 3>> cand;  // chamber estimate, -degree, move
    for (int j = 0; j < 4; j++) {
        int n = s + OFF[j];
        if (grid[n]) continue;
        occupy(n, 9);
        int est = 1 + chamberFree(n);
        int dg = 0;
        for (int k = 0; k < 4; k++) dg += grid[n + OFF[k]] == 0;
        release(n);
        cand.push_back({est, -dg, j});
    }
    if (cand.empty()) return 0;
    sort(cand.rbegin(), cand.rend());
    int bestMove = cand[0][2], bestVal = -1;
    // every legal move gets an equal share of the remaining time; a cut-off search still
    // returns the length of a path it actually walked (a lower bound)
    for (size_t i = 0; i < cand.size(); i++) {
        auto& c = cand[i];
        int n = s + OFF[c[2]];
        double now = elapsed();
        fillDeadline = now + (budgetMs - now) / (cand.size() - i);
        occupy(n, 9);
        fillNodes = 0; timeUp = false;
        int v = 1 + fillDFS(n);
        release(n);
        timeUp = false;
        if (v > bestVal) { bestVal = v; bestMove = c[2]; }
    }
    return bestMove;
}

// ---------- 2-player alpha-beta ----------
const int INF = 1000000;
int hd[2];

int CW = 4, EW = 2;
// open edges of a region: free neighbours of its cells, counted per cell (wall-hugging term)
int edgeCount(const BB& r) {
    int n = 0;
    for (int i = 0; i < NW; i++) {
        u64 v = r.w[i];
        u64 l = (v << 1) | (i ? r.w[i - 1] >> 63 : 0);
        u64 rr = (v >> 1) | (i + 1 < NW ? r.w[i + 1] << 63 : 0);
        u64 u = (v << 32) | (i ? r.w[i - 1] >> 32 : 0);
        u64 d = (v >> 32) | (i + 1 < NW ? r.w[i + 1] << 32 : 0);
        u64 f = freeB.w[i];
        n += __builtin_popcountll(l & f) + __builtin_popcountll(rr & f) + __builtin_popcountll(u & f) +
             __builtin_popcountll(d & f);
    }
    return n;
}
int evalLeaf(int toMove) {
    int heads[2] = {hd[toMove], hd[1 - toMove]};
    bool sep = voronoi(heads, 2);
    int oMe = toMove == 0 ? 0 : 1;
    if (sep) {
        int fa = chamberFree(hd[0]), fb = chamberFree(hd[1]);
        int diff = fa - fb;
        if (diff == 0) return toMove == 0 ? -5000 : 5000;  // equal room: side to move runs out first
        return diff > 0 ? 5000 + diff * 10 : -5000 + diff * 10;
    }
    int cd = chamberSpace(hd[0], own[oMe]) - chamberSpace(hd[1], own[1 - oMe]);
    if (!EW) return cd * CW;
    return cd * CW + EW * (edgeCount(own[oMe]) - edgeCount(own[1 - oMe]));
}

int killer[128];
// Transposition table: Zobrist hash of occupied cells + the two heads + side to move.
u64 zCell[NC], zHead[2][NC], zSide, zKey;
struct TTE { u64 key; int val; signed char depth, flag, move; };
const int TTBITS = 20;
static TTE tt[1 << TTBITS];
bool useTT = true;
void initZobrist() {
    mt19937_64 rng(12345);
    for (int c = 0; c < NC; c++) { zCell[c] = rng(); zHead[0][c] = rng(); zHead[1][c] = rng(); }
    zSide = rng();
}
int alphabeta(int depth, int side, int alpha, int beta, int ply) {
    if (checkTime()) return 0;
    int h = hd[side];
    int moves[4], m = 0;
    for (int j = 0; j < 4; j++)
        if (!grid[h + OFF[j]]) moves[m++] = j;
    if (m == 0) return side == 0 ? -INF + ply : INF - ply;
    if (depth == 0) return evalLeaf(side);
    u64 key = zKey ^ zHead[0][hd[0]] ^ zHead[1][hd[1]] ^ (side ? zSide : 0);
    TTE& e = tt[key & ((1 << TTBITS) - 1)];
    int ttMove = -1, a0 = alpha, b0 = beta;
    if (useTT && e.key == key) {
        ttMove = e.move;
        if (e.depth >= depth) {
            if (e.flag == 0) return e.val;
            if (e.flag == 1 && e.val >= beta) return e.val;   // lower bound
            if (e.flag == 2 && e.val <= alpha) return e.val;  // upper bound
        }
    }
    int k = ttMove >= 0 ? ttMove : killer[ply];
    for (int i = 1; i < m; i++)
        if (moves[i] == k) { swap(moves[0], moves[i]); break; }
    int best = side == 0 ? -INF - 1 : INF + 1, bestM = moves[0];
    for (int i = 0; i < m; i++) {
        int n = h + OFF[moves[i]];
        occupy(n, side + 1); hd[side] = n; zKey ^= zCell[n];
        int v = alphabeta(depth - 1, side ^ 1, alpha, beta, ply + 1);
        release(n); hd[side] = h; zKey ^= zCell[n];
        if (timeUp) return 0;
        if (side == 0) {
            if (v > best) { best = v; bestM = moves[i]; }
            if (best > alpha) alpha = best;
        } else {
            if (v < best) { best = v; bestM = moves[i]; }
            if (best < beta) beta = best;
        }
        if (alpha >= beta) { killer[ply] = moves[i]; break; }
    }
    if (useTT && best > -INF + 1000 && best < INF - 1000) {  // mate scores depend on ply: not stored
        e.key = key; e.val = best; e.depth = depth; e.move = bestM;
        e.flag = best <= a0 ? 2 : best >= b0 ? 1 : 0;
    }
    return best;
}

string rootDbg;
int searchTwo(int& reachedDepth) {
    int h = hd[0];
    vector<int> order;
    for (int j = 0; j < 4; j++) if (!grid[h + OFF[j]]) order.push_back(j);
    if (order.empty()) return 0;
    if (order.size() == 1) { reachedDepth = 0; return order[0]; }
    int bestMove = order[0];
    vector<int> scores(4, -INF - 1);
    memset(killer, -1, sizeof killer);
    zKey = 0;
    for (int c = 0; c < NC; c++) if (grid[c] && grid[c] != 255) zKey ^= zCell[c];
    for (int depth = 1; depth <= 60; depth++) {
        int alpha = -INF - 1, itBest = -1, itVal = -INF - 1;
        for (int j : order) {
            int n = h + OFF[j];
            occupy(n, 1); hd[0] = n; zKey ^= zCell[n];
            int v = alphabeta(2 * depth - 1, 1, alpha, INF + 1, 1);
            release(n); hd[0] = h; zKey ^= zCell[n];
            if (timeUp) break;
            scores[j] = v;
            if (v > itVal) { itVal = v; itBest = j; }
            if (v > alpha) alpha = v;
        }
        if (timeUp) break;
        bestMove = itBest;
        reachedDepth = depth;
        rootDbg.clear();
        for (int j : order) rootDbg += string(DNAME[j]).substr(0, 1) + to_string(scores[j]) + " ";
        stable_sort(order.begin(), order.end(), [&](int a, int b) { return scores[a] > scores[b]; });
        if (itVal >= INF - 1000 || itVal <= -INF + 1000) break;  // solved
    }
    return bestMove;
}

// ---------- multi-player: paranoid alpha-beta ----------
// mh[0] = me, then the other live players in seat order (the order they move after me).
// Every opponent minimises my score. A player with no move dies (its ribbon is kept: pessimistic).
int mk, mh[4];
// 3-4 players: opponents of my region that do not border my territory stay as static heads
int nStatic = 0, stHeads[3];
int MBEST = 2, MSUM = 1;  // multi-player leaf weights (env MBEST/MSUM for tests)
bool neigh = true;  // search only the opponents bordering my territory (env NEIGH=0: all of my region)
bool conn[4];  // opponents that share my region; the others cannot reach me and are left out of the search
bool mdead[4];
int evalMulti(int toMove) {
    int heads[4], who[4], k = 0;
    for (int t = 0; t < mk; t++) {
        int i = (toMove + t) % mk;
        if (!mdead[i]) { heads[k] = mh[i]; who[k] = i; k++; }
    }
    for (int i = 0; i < nStatic; i++) heads[k++] = stHeads[i];  // far opponents: claim cells, never move
    voronoi(heads, k);
    k -= nStatic;
    int mine = 0, best = 0, sum = 0;
    for (int t = 0; t < k; t++) {
        if (who[t] == 0) mine = chamberSpace(mh[0], own[t]);
        else { int c = bbCount(own[t]); best = max(best, c); sum += c; }
    }
    return mine * 4 - best * MBEST - sum * MSUM;
}
int abMulti(int depth, int side, int alpha, int beta, int ply) {
    if (checkTime()) return 0;
    if (mdead[side]) return abMulti(depth, (side + 1) % mk, alpha, beta, ply);
    int alive = 0;
    for (int i = 1; i < mk; i++) alive += !mdead[i];
    if (alive == 0) return INF - ply;
    int h = mh[side];
    int moves[4], m = 0;
    for (int j = 0; j < 4; j++)
        if (!grid[h + OFF[j]]) moves[m++] = j;
    if (m == 0) {
        if (side == 0) return -INF + ply;
        mdead[side] = true;
        int v = depth == 0 ? evalMulti((side + 1) % mk) : abMulti(depth - 1, (side + 1) % mk, alpha, beta, ply + 1);
        mdead[side] = false;
        return v + 2000;  // an opponent dying is good for me
    }
    if (depth == 0) return evalMulti(side);
    int best = side == 0 ? -INF - 1 : INF + 1;
    for (int i = 0; i < m; i++) {
        int n = h + OFF[moves[i]];
        occupy(n, side + 1); mh[side] = n;
        int v = abMulti(depth - 1, (side + 1) % mk, alpha, beta, ply + 1);
        release(n); mh[side] = h;
        if (timeUp) return 0;
        if (side == 0) { if (v > best) best = v; if (best > alpha) alpha = best; }
        else { if (v < best) best = v; if (best < beta) beta = best; }
        if (alpha >= beta) break;
    }
    return best;
}
int searchMulti(int& reachedDepth) {
    mk = 0;
    mh[mk] = head[me]; mdead[mk++] = false;
    // neigh: only the opponents whose Voronoi region touches mine are searched; the other
    // opponents of my region stay as static heads in the leaf
    bool border[4] = {};
    if (neigh) {
        int hs[4], who[4], k = 0;
        hs[k] = head[me]; who[k++] = me;
        for (int t = 1; t < nP; t++) { int p = (me + t) % nP; if (alive[p] && conn[p]) { hs[k] = head[p]; who[k++] = p; } }
        voronoi(hs, k);
        BB a = own[0], ex;
        bbSet(a, head[me]);
        bbExpand(a, ex);
        for (int i = 1; i < k; i++) {
            BB b = own[i];
            bbSet(b, hs[i]);
            for (int w = 0; w < NW; w++) if (ex.w[w] & b.w[w]) { border[who[i]] = true; break; }
        }
        bool anyB = false;
        for (int i = 0; i < 4; i++) anyB |= border[i];
        if (!anyB) for (int i = 1; i < k; i++) border[who[i]] = true;  // nobody borders me: search them all
    }
    nStatic = 0;
    for (int t = 1; t < nP; t++) {
        int p = (me + t) % nP;
        if (!alive[p] || !conn[p]) continue;
        if (!neigh || border[p]) { mh[mk] = head[p]; mdead[mk++] = false; }
        else stHeads[nStatic++] = head[p];
    }
    int h = mh[0];
    vector<int> order;
    for (int j = 0; j < 4; j++) if (!grid[h + OFF[j]]) order.push_back(j);
    if (order.empty()) return 0;
    if (order.size() == 1) { reachedDepth = 0; return order[0]; }
    int bestMove = order[0];
    vector<int> scores(4, -INF - 1);
    for (int depth = 1; depth <= 40; depth++) {
        int alpha = -INF - 1, itBest = -1, itVal = -INF - 1;
        for (int j : order) {
            int n = h + OFF[j];
            occupy(n, 1); mh[0] = n;
            int v = abMulti(depth * mk - 1, 1, alpha, INF + 1, 1);
            release(n); mh[0] = h;
            if (timeUp) break;
            scores[j] = v;
            if (v > itVal) { itVal = v; itBest = j; }
            if (v > alpha) alpha = v;
        }
        if (timeUp) break;
        bestMove = itBest;
        reachedDepth = depth;
        rootDbg.clear();
        for (int j : order) rootDbg += string(DNAME[j]).substr(0, 1) + to_string(scores[j]) + " ";
        stable_sort(order.begin(), order.end(), [&](int a, int b) { return scores[a] > scores[b]; });
        if (itVal <= -INF + 1000) break;
    }
    return bestMove;
}

int main() {
    initGrid();
    initZobrist();
    if (getenv("NOTT")) useTT = false;
    if (getenv("CW")) CW = atoi(getenv("CW"));
    if (getenv("EW")) EW = atoi(getenv("EW"));
    if (getenv("MBEST")) MBEST = atoi(getenv("MBEST"));
    if (getenv("MSUM")) MSUM = atoi(getenv("MSUM"));
    if (getenv("NEIGH")) neigh = atoi(getenv("NEIGH"));
    for (int p = 0; p < 2; p++) bbClear(parityMask[p]);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) bbSet(parityMask[colour(idx(x, y))], idx(x, y));
    while (true) {
        int n, p;
        if (!(cin >> n >> p)) return 0;
        t0 = Clock::now();
        nP = n; me = p;
        // read every record first: a survivor may already stand on a cell of a player who died
        // this round, so free all dead trails before marking the survivors' cells
        int X0[4], Y0[4], X1[4], Y1[4];
        for (int i = 0; i < n; i++) cin >> X0[i] >> Y0[i] >> X1[i] >> Y1[i];
        for (int i = 0; i < n; i++)
            if (X0[i] < 0) {
                for (int c : trailCells[i]) release(c);
                trailCells[i].clear();
                alive[i] = false;
                head[i] = -1;
            }
        for (int i = 0; i < n; i++) {
            if (X0[i] < 0) continue;
            alive[i] = true;
            int t = idx(X0[i], Y0[i]), hh = idx(X1[i], Y1[i]);
            if (grid[t] != i + 1) { occupy(t, i + 1); trailCells[i].push_back(t); }
            if (grid[hh] != i + 1) { occupy(hh, i + 1); trailCells[i].push_back(hh); }
            head[i] = hh;
        }
        if (head[me] < 0) { cout << "UP" << endl; continue; }  // should not happen: dead seats get no turn
        budgetMs = getenv("BUDGET") ? atof(getenv("BUDGET")) : DEFAULT_BUDGET_MS;
        timeUp = false;
        nodes = 0;
        rootDbg.clear();

        int others = 0, opp = -1;  // opponents that share my region
        for (int i = 0; i < n; i++) {
            conn[i] = i != me && alive[i] && reachable(head[me], head[i]);
            if (conn[i]) { others++; opp = i; }
        }
        int move = -1, depth = -1;
        const char* mode = "";
        if (others == 0) {
            mode = "fill";
            move = chooseFill(head[me]);
        } else if (others == 1) {
            mode = "ab";
            hd[0] = head[me]; hd[1] = head[opp];
            move = searchTwo(depth);
        } else {
            mode = "multi";
            move = searchMulti(depth);
            nStatic = 0;
        }
        if (grid[head[me] + OFF[move]])  // safety: never pick a blocked cell when a free one exists
            for (int j = 0; j < 4; j++)
                if (!grid[head[me] + OFF[j]]) { move = j; break; }
        cerr << mode << " d=" << depth << " nodes=" << nodes << " t=" << elapsed() << "ms free=" << bbCount(freeB) << " " << rootDbg << endl;
        cout << DNAME[move] << endl;
    }
}
