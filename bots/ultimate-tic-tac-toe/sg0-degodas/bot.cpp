#pragma GCC optimize("O3,omit-frame-pointer,inline")
// Ultimate Tic-Tac-Toe bot (CodinGame "tic-tac-toe"). Wood: exact 3x3 minimax. Bronze+: MCTS (UCT, solver, tree reuse).
#include <bits/stdc++.h>
#include <atomic>
#include <thread>
using namespace std;
typedef unsigned long long u64;
typedef unsigned int u32;

static const double FIRST_MS = 850, TURN_MS = 75;
static double UCT_C = 0.7;
static float UCT_Cf = 0.7f;
static inline double nowMs() {
    return chrono::duration<double, milli>(chrono::steady_clock::now().time_since_epoch()).count();
}
static u64 rngS = 88172645463325252ULL;
static inline u32 rnd() { rngS ^= rngS << 13; rngS ^= rngS >> 7; rngS ^= rngS << 17; return (u32)(rngS >> 11); }

static bool WIN[512];
static unsigned char KTH[512][9];   // KTH[m][k] = index of the k-th set bit of m
static unsigned short WC[512];   // cells that would complete a line for a player owning mask m (occupancy not checked)
static float LOGT[1 << 16];
static void initTables() {
    static const int L[8] = {7, 56, 448, 73, 146, 292, 273, 84};
    for (int m = 0; m < 512; m++) { WIN[m] = false; for (int l : L) if ((m & l) == l) WIN[m] = true; }
    for (int m = 0; m < 512; m++) { WC[m] = 0; for (int c = 0; c < 9; c++) if (WIN[m | (1 << c)] && !WIN[m]) WC[m] |= 1 << c; }
    for (int m = 0; m < 512; m++) { int k = 0; for (int c = 0; c < 9; c++) if (m >> c & 1) KTH[m][k++] = c; }
    LOGT[0] = 0; for (int i = 1; i < (1 << 16); i++) LOGT[i] = logf((float)i);
}
static inline int kthBit(u32 m, int k) { return KTH[m][k]; }

// ---------------- Ultimate board ----------------
struct State {
    u32 x[9], o[9];
    u32 wx, wo, wd;   // macro masks: won by X, by O, drawn (full without line)
    int next;         // forced board or -1
    int turn;         // 0 = X to move, 1 = O to move
    int result;       // -1 running, 0 X wins, 1 O wins, 2 draw
    void init() { memset(x, 0, sizeof x); memset(o, 0, sizeof o); wx = wo = wd = 0; next = -1; turn = 0; result = -1; }
    inline u32 decided() const { return wx | wo | wd; }
    inline void play(int b, int c) {
        u32 bit = 1u << c;
        if (turn == 0) {
            x[b] |= bit;
            if (WIN[x[b]]) { wx |= 1u << b; if (WIN[wx]) { result = 0; return; } }
        } else {
            o[b] |= bit;
            if (WIN[o[b]]) { wo |= 1u << b; if (WIN[wo]) { result = 1; return; } }
        }
        if (!((wx | wo) >> b & 1) && (x[b] | o[b]) == 511) wd |= 1u << b;
        if (decided() == 511) {
            int a = __builtin_popcount(wx), d = __builtin_popcount(wo);
            result = a > d ? 0 : (d > a ? 1 : 2);
            return;
        }
        next = ((decided() >> c) & 1) ? -1 : c;
        turn ^= 1;
    }
    inline int countMoves() const {
        if (next >= 0) return 9 - __builtin_popcount(x[next] | o[next]);
        int n = 0;
        for (int b = 0; b < 9; b++) if (!((decided() >> b) & 1)) n += 9 - __builtin_popcount(x[b] | o[b]);
        return n;
    }
    // k-th legal move, 0 <= k < countMoves()
    inline void nth(int k, int &b, int &c) const {
        if (next >= 0) { b = next; c = kthBit(~(x[b] | o[b]) & 511, k); return; }
        for (b = 0; b < 9; b++) {
            if ((decided() >> b) & 1) continue;
            u32 fr = ~(x[b] | o[b]) & 511;
            int n = __builtin_popcount(fr);
            if (k < n) { c = kthBit(fr, k); return; }
            k -= n;
        }
    }
};

// ---------------- MCTS ----------------
struct Node {
    int parent, firstChild;
    int move;        // b*9+c that led here
    short nChild;
    signed char res; // solved value for the player who moved into this node: 1 win, -1 loss, 2 proven draw, 0 unknown
    signed char term;// 1 if terminal
    float w;         // sum of rewards for the player who moved into this node
    int n;
};
static const int POOL = 3000000;
static Node *pool;
static int poolN;
static int root;

static int newNode(int parent, int move) {
    Node &nd = pool[poolN];
    nd.parent = parent; nd.firstChild = -1; nd.move = move; nd.nChild = 0; nd.res = 0; nd.term = 0; nd.w = 0; nd.n = 0;
    return poolN++;
}

static inline float rewardX(int result) { return result == 2 ? 0.5f : (result == 0 ? 1.f : 0.f); }

// random playout; returns the reward of player X (0 / 0.5 / 1)
static bool PLAY_WIN = true;    // playouts take an immediate game-winning move (env PLAYWIN=0 disables; local 200 games: 59.8% vs off)

// a move that wins a small board and thereby completes a macro line, if any
static inline bool findWinningMove(const State &s, int &b, int &c) {
    u32 mine = s.turn ? s.wo : s.wx;
    u32 cand = WC[mine] & ~s.decided() & (s.next >= 0 ? (1u << s.next) : 511u);
    while (cand) {
        int bb = __builtin_ctz(cand); cand &= cand - 1;
        u32 own = s.turn ? s.o[bb] : s.x[bb];
        u32 cells = WC[own] & ~(s.x[bb] | s.o[bb]) & 511;
        if (cells) { b = bb; c = __builtin_ctz(cells); return true; }
    }
    return false;
}

static int PLAY_HEUR = 1;   // 1: when sent to one board, take a small-board win, else block the opponent's (env PLAYHEUR)
// winning cell of `own` in board bb for a line completion, or -1
static inline int lineCell(u32 own, u32 free_) {
    u32 cells = WC[own] & free_;
    return cells ? __builtin_ctz(cells) : -1;
}

static int AVOID_TRIES = 1;  // (800 local games: 54.0%) redraws of a random playout move that lets the opponent win the game at once (env AVOID)

// after the move, can the side to move win the game immediately?
static inline bool givesWin(const State &s, int b, int c) {
    State t = s; t.play(b, c);
    if (t.result >= 0) return false;
    int bb, cc;
    return findWinningMove(t, bb, cc);
}

static float playout(State s) {
    while (s.result < 0) {
        int b, c;
        if (!(PLAY_WIN && findWinningMove(s, b, c))) {
            int cc = -1;
            if (PLAY_HEUR && s.next >= 0) {
                int bb = s.next;
                u32 fr = ~(s.x[bb] | s.o[bb]) & 511;
                u32 own = s.turn ? s.o[bb] : s.x[bb], opp = s.turn ? s.x[bb] : s.o[bb];
                cc = lineCell(own, fr);
                if (cc < 0) cc = lineCell(opp, fr);
                if (cc >= 0) { b = bb; c = cc; }
            }
            if (cc < 0) {
                int nm = s.countMoves();
                s.nth(rnd() % nm, b, c);
                for (int tr = 0; tr < AVOID_TRIES && givesWin(s, b, c); tr++) s.nth(rnd() % nm, b, c);
            }
        }
        s.play(b, c);
    }
    return rewardX(s.result);
}

static bool SOLVE_DRAWS = true;   // propagate proven draws (env DRAWS=0 disables)
static void expand(int id, const State &s) {
    int nm = s.countMoves();
    pool[id].firstChild = poolN;
    pool[id].nChild = nm;
    u32 boards = s.next >= 0 ? (1u << s.next) : (~s.decided() & 511);
    for (u32 bm = boards; bm; bm &= bm - 1) {
      int b = __builtin_ctz(bm);
      for (u32 fr = ~(s.x[b] | s.o[b]) & 511; fr; fr &= fr - 1) {
        int c = __builtin_ctz(fr);
        int ch = newNode(id, b * 9 + c);
        // only a move that completes a small-board line or fills a board can end the game
        u32 own = s.turn ? s.o[b] : s.x[b];
        if (!((WC[own] >> c) & 1) && __builtin_popcount(s.x[b] | s.o[b]) != 8) continue;
        State t = s; t.play(b, c);
        if (t.result >= 0) {
            pool[ch].term = 1;
            int mover = s.turn;
            pool[ch].res = t.result == 2 ? (SOLVE_DRAWS ? 2 : 0) : (t.result == mover ? 1 : -1);
        }
      }
    }
}

static void solveUp(int id) {
    // update res of id from its children (id's res is for the player who moved into id)
    while (id >= 0) {
        Node &nd = pool[id];
        if (nd.nChild == 0) return;
        bool allLoss = true, allSolved = true, anyWin = false;
        for (int i = 0; i < nd.nChild; i++) {
            int r = pool[nd.firstChild + i].res;
            if (r == 1) { anyWin = true; break; }
            if (r != -1) allLoss = false;
            if (r == 0) allSolved = false;
        }
        // the mover's best child decides: a win → this node is lost for whoever moved into it;
        // all children lost → won; all solved with at least one draw → draw
        signed char nr = anyWin ? -1 : (allLoss ? 1 : (SOLVE_DRAWS && allSolved ? 2 : 0));
        if (nr == nd.res) return;
        nd.res = nr;
        id = nd.parent;
    }
}

static int bestRootChild(bool byVisits) {
    Node &r = pool[root];
    int best = -1; double bs = -1e18;
    for (int i = 0; i < r.nChild; i++) {
        int ch = r.firstChild + i; Node &c = pool[ch];
        if (c.res == 1) return ch;
        double sc = c.res == -1 ? -1e9 + c.n : (byVisits ? c.n : c.w / max(1, c.n));
        if (sc > bs) { bs = sc; best = ch; }
    }
    return best;
}

// budgetMs < 0: pondering (search until ponderStop is set, i.e. while the opponent thinks)
static std::atomic<bool> ponderStop(false);
static int mcts(const State &rootState, double budgetMs, long long &iters) {
    double t0 = nowMs();
    const bool pondering = budgetMs < 0;
    if (pool[root].nChild == 0 && !pool[root].term) expand(root, rootState);
    iters = 0;
    while (true) {
        if ((iters & 127) == 0) {
            if (pondering ? (ponderStop.load(std::memory_order_relaxed) || poolN > POOL - 1000) : nowMs() - t0 > budgetMs) break;
        }
        if (pool[root].res != 0) break;
        iters++;
        State s = rootState;
        int id = root, depth = 0;
        // selection
        while (pool[id].nChild > 0 && s.result < 0) {
            Node &nd = pool[id];
            float lg = nd.n < (1 << 16) ? LOGT[nd.n] : logf((float)nd.n);
            int best = -1; float bs = -1e30f;
            for (int i = 0; i < nd.nChild; i++) {
                int ch = nd.firstChild + i; Node &c = pool[ch];
                if (c.res == -1) continue;      // losing move for the mover
                float sc;
                if (c.res == 1) { best = ch; break; }
                if (c.n == 0) sc = 1e9f + (rnd() & 1023);
                else sc = c.w / c.n + UCT_Cf * sqrtf(lg / c.n);
                if (sc > bs) { bs = sc; best = ch; }
            }
            if (best < 0) break;
            id = best; depth++;
            s.play(pool[id].move / 9, pool[id].move % 9);
        }
        float rX;
        if (s.result >= 0) {
            rX = rewardX(s.result);
        } else {
            if (pool[id].n > 0 && pool[id].nChild == 0 && poolN + 90 < POOL) {
                expand(id, s);
                solveUp(id);
                if (pool[id].nChild > 0) {
                    int k = rnd() % pool[id].nChild;
                    id = pool[id].firstChild + k; depth++;
                    s.play(pool[id].move / 9, pool[id].move % 9);
                }
            }
            rX = s.result >= 0 ? rewardX(s.result) : playout(s);
        }
        // backprop: node's mover = opposite of turn at parent; reward for mover
        if (pool[id].term) solveUp(pool[id].parent);
        // backprop in one pass: the mover into a node at odd depth is rootState.turn, at even depth the other player
        for (int cur = id; cur >= 0; cur = pool[cur].parent, depth--) {
            int mover = (depth & 1) ? rootState.turn : (rootState.turn ^ 1);
            pool[cur].n++;
            pool[cur].w += mover == 0 ? rX : 1.f - rX;
        }
    }
    int b = bestRootChild(true);
    return b;
}

// ---------------- 3x3 exact ----------------
static int ttt[9]; // 0 empty, 1 X, 2 O
static bool lineWin(int p) {
    static const int L[8][3] = {{0,1,2},{3,4,5},{6,7,8},{0,3,6},{1,4,7},{2,5,8},{0,4,8},{2,4,6}};
    for (auto &l : L) if (ttt[l[0]] == p && ttt[l[1]] == p && ttt[l[2]] == p) return true;
    return false;
}
// value for player p to move: >0 win (sooner = bigger), <0 loss, 0 draw
static int negamax(int p, int depth) {
    if (lineWin(3 - p)) return -(10 - depth);
    int best = -100; bool any = false;
    for (int i = 0; i < 9; i++) if (!ttt[i]) {
        any = true; ttt[i] = p;
        int v = -negamax(3 - p, depth + 1);
        ttt[i] = 0;
        best = max(best, v);
    }
    return any ? best : 0;
}

int main() {
    initTables();
    pool = (Node *)malloc(sizeof(Node) * (size_t)POOL);
    if (const char *e = getenv("UCT_C")) UCT_C = atof(e);
    UCT_Cf = (float)UCT_C;
    if (const char *e = getenv("PLAYWIN")) PLAY_WIN = atoi(e) != 0;
    if (const char *e = getenv("PLAYHEUR")) PLAY_HEUR = atoi(e);
    if (const char *e = getenv("AVOID")) AVOID_TRIES = atoi(e);
    if (const char *e = getenv("DRAWS")) SOLVE_DRAWS = atoi(e) != 0;
    double tmul = 1.0;
    if (const char *e = getenv("TIME_MS")) tmul = atof(e) / TURN_MS;
    rngS ^= (u64)chrono::steady_clock::now().time_since_epoch().count() * 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < 10; i++) rnd();

    std::thread ponderer;
    bool usePonder = true;
    if (const char *e = getenv("PONDER")) usePonder = atoi(e) != 0;
    State st; st.init();
    bool first = true, small = false;
    int myPlayer = 0;
    poolN = 0; root = newNode(-1, -1);
    while (true) {
        int orow, ocol, n;
        bool more = (bool)(cin >> orow >> ocol);
        if (ponderer.joinable()) { ponderStop = true; ponderer.join(); }
        if (!more) return 0;
        double t0 = nowMs();   // the turn clock starts at the first input line
        cin >> n;
        vector<pair<int,int>> valid(n);
        for (auto &v : valid) cin >> v.first >> v.second;
        if (first) {
            int mx = 0; for (auto &v : valid) mx = max(mx, max(v.first, v.second));
            // 3x3: first player sees 9 legal cells, second player 8. Ultimate: >= 9 (a board has 9 cells) as second player, 81 as first.
            // Only the first player's 9-cell list is unambiguous: as second player, X opening "0 0" in Ultimate
            // also gives 8 cells with coords <= 2. From Bronze up the game is always Ultimate, so 3x3 only as first player.
            small = mx <= 2 && n == 9 && orow < 0;
            myPlayer = (orow < 0) ? 0 : 1;
        }
        int outR = valid[0].first, outC = valid[0].second;
        if (small) {
            if (orow >= 0 && orow < 3 && ocol < 3) ttt[orow * 3 + ocol] = 3 - (myPlayer + 1);
            int bestV = -1000, bestI = -1;
            for (auto &v : valid) {
                int i = v.first * 3 + v.second;
                ttt[i] = myPlayer + 1;
                int val = -negamax(3 - (myPlayer + 1), 1);
                ttt[i] = 0;
                if (val > bestV || (val == bestV && (i == 4))) { bestV = val; bestI = i; }
            }
            if (bestI < 0) bestI = valid[0].first * 3 + valid[0].second;
            ttt[bestI] = myPlayer + 1;
            outR = bestI / 3; outC = bestI % 3;
        } else {
            // sync opponent move into state / tree
            if (orow >= 0) {
                int b = (orow / 3) * 3 + ocol / 3, c = (orow % 3) * 3 + ocol % 3;
                int mv = b * 9 + c, found = -1;
                Node &r = pool[root];
                for (int i = 0; i < r.nChild; i++) if (pool[r.firstChild + i].move == mv) found = r.firstChild + i;
                st.play(b, c);
                if (found >= 0) { root = found; pool[root].parent = -1; }
                else { poolN = 0; root = newNode(-1, -1); }
            }
            if (poolN > POOL - 200000) { poolN = 0; root = newNode(-1, -1); }
            long long it;
            if (first && orow < 0) {
                // X opening: the centre of the centre board, and the first-turn time goes to O's replies
                st.play(4, 4);
                mcts(st, FIRST_MS - (nowMs() - t0), it);
                fprintf(stderr, "open 4 4 it=%lld root.n=%d t=%.1f\n", it, pool[root].n, nowMs() - t0);
                printf("4 4\n");
                fflush(stdout);
                first = false;
                if (usePonder) { ponderStop = false; ponderer = std::thread([&st]() { long long it2; State s2 = st; mcts(s2, -1, it2); }); }
                continue;
            }
            // never <= 0: a negative budget would mean pondering mode
            double budget = max(1.0, (first ? FIRST_MS : TURN_MS * tmul) - (nowMs() - t0));
            int pre = pool[root].n;
            int ch = mcts(st, budget, it);
            int mv = pool[ch].move;
            int b = mv / 9, c = mv % 9;
            outR = (b / 3) * 3 + c / 3; outC = (b % 3) * 3 + c % 3;
            bool ok = false;
            for (auto &v : valid) if (v.first == outR && v.second == outC) ok = true;
            if (!ok) {   // safety: never play illegal
                fprintf(stderr, "ILLEGAL from search, fallback\n");
                outR = valid[0].first; outC = valid[0].second;
                b = (outR / 3) * 3 + outC / 3; c = (outR % 3) * 3 + outC % 3;
                poolN = 0; root = newNode(-1, -1); ch = -1;
            }
            st.play(b, c);
            if (ch >= 0) { root = ch; pool[root].parent = -1; }
            fprintf(stderr, "pre=%d it=%lld root.n=%d win=%.3f res=%d t=%.1f\n", pre, it, pool[root].n, pool[root].n ? 1 - pool[root].w / pool[root].n : 0.f, pool[root].res, nowMs() - t0);
        }
        printf("%d %d\n", outR, outC);
        fflush(stdout);
        first = false;
        if (usePonder && !small && st.result < 0) {
            ponderStop = false;
            ponderer = std::thread([&st]() { long long it; State s2 = st; mcts(s2, -1, it); });
        }
    }
}
