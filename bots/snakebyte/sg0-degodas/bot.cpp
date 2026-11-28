#pragma GCC optimize("O3,omit-frame-pointer,inline")
// SnakeByte (Winter Challenge 2026) bot.
// Started from the kit's starters/cpp/bot.cpp (constants on top, VERSION and t= on stderr).
// The engine (step) follows the referee source github.com/CodinGame/WinterChallenge2026-Exotec,
// Game.java performGameUpdate: moves, eats, beheadings, falls, in that order.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace std;
using Clock = chrono::steady_clock;

// ---- Constants (statement + referee) ----
const char* VERSION = "v1";
constexpr int TURN_LIMIT_MS = 50;
constexpr int FIRST_TURN_LIMIT_MS = 1000;
static double BUDGET_MS = 22;          // about half the limit (lesson: server is slower)
constexpr int MAX_TURNS = 200;
constexpr int MAXW = 48, MAXH = 32;
constexpr int OFF = 32;                 // margin around the grid: snakes may leave the grid
constexpr int GW = MAXW + 2 * OFF, GH = MAXH + 2 * OFF;
constexpr int MAXS = 8;                 // snakes in total
constexpr int MAXL = 256;               // max body length (ring buffer)

int W, H, myId;
bool wallG[GH * GW];                    // true only for in-grid walls (out of grid = not wall)
inline int P(int x, int y) { return (y + OFF) * GW + (x + OFF); }
inline int PX(int p) { return p % GW - OFF; }
inline int PY(int p) { return p / GW - OFF; }
inline bool inExt(int x, int y) { return x >= -OFF && x < GW - OFF && y >= -OFF && y < GH - OFF; }
inline bool inGrid(int x, int y) { return x >= 0 && x < W && y >= 0 && y < H; }
const int DX[4] = {0, 1, 0, -1}, DY[4] = {-1, 0, 1, 0};  // UP RIGHT DOWN LEFT
const char* DN[4] = {"UP", "RIGHT", "DOWN", "LEFT"};

struct Snake {
    int16_t b[MAXL];   // ring buffer of packed cells; b[(h+i)&(MAXL-1)] is part i (0 = head)
    int16_t h = 0, len = 0;
    int8_t owner = 0, alive = 0, id = -1;
    int cell(int i) const { return b[(h + i) & (MAXL - 1)]; }
    int head() const { return b[h]; }
    int facing() const {
        int a = cell(0), c = cell(1);
        int dx = PX(a) - PX(c), dy = PY(a) - PY(c);
        for (int d = 0; d < 4; d++) if (DX[d] == dx && DY[d] == dy) return d;
        return 0;
    }
};

struct State {
    Snake s[MAXS];
    int n = 0;
    uint64_t apple[(MAXW * MAXH + 63) / 64];
    int appleCount = 0;
    int turn = 0;
    int loss[2] = {0, 0};
    bool hasApple(int x, int y) const {
        if (!inGrid(x, y)) return false;
        int i = y * W + x;
        return apple[i >> 6] >> (i & 63) & 1;
    }
    void setApple(int x, int y, bool v) {
        int i = y * W + x;
        if (v) apple[i >> 6] |= 1ULL << (i & 63); else apple[i >> 6] &= ~(1ULL << (i & 63));
    }
    int score(int o) const { int t = 0; for (int i = 0; i < n; i++) if (s[i].alive && s[i].owner == o) t += s[i].len; return t; }
    int aliveCount(int o) const { int t = 0; for (int i = 0; i < n; i++) if (s[i].alive && s[i].owner == o) t++; return t; }
};

// Occupancy with a generation stamp (no memset per step).
static uint32_t occStamp[GH * GW];
static int8_t occId[GH * GW];
static uint32_t stampGen = 1;
inline void occClear() { stampGen++; }
inline void occSet(int p, int id) { occStamp[p] = stampGen; occId[p] = id; }
inline int occGet(int p) { return occStamp[p] == stampGen ? occId[p] : -1; }

inline bool isWall(int x, int y) { return inGrid(x, y) && wallG[P(x, y)]; }

// One game turn. dir[i] in 0..3 for each snake (already resolved: invalid/backward -> facing).
void step(State& st, const int* dir) {
    // doMoves (apples as at the start of the turn)
    bool ate[MAXS] = {};
    for (int i = 0; i < st.n; i++) {
        Snake& s = st.s[i];
        if (!s.alive) continue;
        int hp = s.head();
        int nx = PX(hp) + DX[dir[i]], ny = PY(hp) + DY[dir[i]];
        if (!inExt(nx, ny)) { s.alive = 0; st.loss[s.owner] += s.len; continue; }  // far outside: treat as lost
        bool eat = st.hasApple(nx, ny);
        if (!eat) s.len--;
        s.h = (s.h - 1) & (MAXL - 1);
        s.b[s.h] = P(nx, ny);
        s.len++;
        if (s.len >= MAXL - 1) s.len = MAXL - 2;
        ate[i] = eat;
    }
    // doEats
    for (int i = 0; i < st.n; i++) {
        if (!st.s[i].alive || !ate[i]) continue;
        int hp = st.s[i].head();
        int x = PX(hp), y = PY(hp);
        if (st.hasApple(x, y)) { st.setApple(x, y, false); st.appleCount--; }
    }
    // doBeheadings (decided for all, then applied)
    occClear();
    for (int i = 0; i < st.n; i++) {
        const Snake& s = st.s[i];
        if (!s.alive) continue;
        for (int k = 1; k < s.len; k++) {
            int c = s.cell(k);
            // count body parts (not heads) for "in another body"; heads handled below
            if (occGet(c) == -1) occSet(c, i);
            else occSet(c, 100);  // several
        }
    }
    bool behead[MAXS] = {};
    for (int i = 0; i < st.n; i++) {
        const Snake& s = st.s[i];
        if (!s.alive) continue;
        int hp = s.head();
        int x = PX(hp), y = PY(hp);
        bool hit = isWall(x, y);
        if (!hit && occGet(hp) != -1) hit = true;          // a non-head part of any snake (self included)
        if (!hit) {
            for (int j = 0; j < st.n; j++)                  // another snake's head on the same cell
                if (j != i && st.s[j].alive && st.s[j].head() == hp) { hit = true; break; }
        }
        behead[i] = hit;
    }
    for (int i = 0; i < st.n; i++) {
        if (!behead[i]) continue;
        Snake& s = st.s[i];
        if (s.len <= 3) { s.alive = 0; st.loss[s.owner] += s.len; }
        else { s.h = (s.h + 1) & (MAXL - 1); s.len--; st.loss[s.owner]++; }
    }
    // doFalls
    int airborne[MAXS], na = 0;
    bool grounded[MAXS] = {};
    for (int i = 0; i < st.n; i++) if (st.s[i].alive) airborne[na++] = i;
    occClear();  // occupancy of grounded snakes only
    while (na > 0) {
        bool changed = true;
        while (changed) {
            changed = false;
            for (int a = 0; a < na; a++) {
                int i = airborne[a];
                const Snake& s = st.s[i];
                bool g = false;
                for (int k = 0; k < s.len && !g; k++) {
                    int c = s.cell(k);
                    int x = PX(c), y = PY(c) + 1;
                    if (isWall(x, y) || st.hasApple(x, y)) g = true;
                    else if (inExt(x, y) && occGet(P(x, y)) != -1) g = true;
                }
                if (g) {
                    grounded[i] = true;
                    for (int k = 0; k < s.len; k++) occSet(s.cell(k), i);
                    airborne[a] = airborne[--na];
                    a--;
                    changed = true;
                }
            }
        }
        if (na == 0) break;
        for (int a = 0; a < na; a++) {
            Snake& s = st.s[airborne[a]];
            bool allOut = true;
            for (int k = 0; k < s.len; k++) {
                int idx = (s.h + k) & (MAXL - 1);
                int x = PX(s.b[idx]), y = PY(s.b[idx]) + 1;
                if (y >= GH - OFF) y = GH - OFF - 1;   // clamp far below (dead anyway)
                s.b[idx] = P(x, y);
                if (y < H + 1) allOut = false;
            }
            if (allOut) { s.alive = 0; airborne[a] = airborne[--na]; a--; }
        }
    }
    st.turn++;
}

bool gameOver(const State& st) {
    return st.appleCount == 0 || st.aliveCount(0) == 0 || st.aliveCount(1) == 0 || st.turn >= MAX_TURNS;
}

// ---- Heuristics ----
// Gravity-aware BFS distance from a head to the nearest apple.
// A cell is usable if free and its height above the nearest solid cell below is < len.
static int bfsDist[GH * GW];
static uint32_t bfsStamp[GH * GW];
static uint32_t bfsGen = 1;
static int bfsQ[GH * GW];

int nearestAppleDist(const State& st, int si, int maxD) {
    const Snake& s = st.s[si];
    // occupancy of all live bodies (tail cells count as free: they move away)
    occClear();
    for (int i = 0; i < st.n; i++) {
        if (!st.s[i].alive) continue;
        for (int k = 0; k < st.s[i].len - 1; k++) occSet(st.s[i].cell(k), i);
    }
    bfsGen++;
    int qh = 0, qt = 0;
    int start = s.head();
    bfsStamp[start] = bfsGen; bfsDist[start] = 0; bfsQ[qt++] = start;
    while (qh < qt) {
        int c = bfsQ[qh++];
        int d = bfsDist[c];
        if (d >= maxD) continue;
        int x = PX(c), y = PY(c);
        for (int k = 0; k < 4; k++) {
            int nx = x + DX[k], ny = y + DY[k];
            if (!inGrid(nx, ny)) continue;
            int np = P(nx, ny);
            if (bfsStamp[np] == bfsGen) continue;
            if (wallG[np]) continue;
            if (occGet(np) != -1) continue;
            bfsStamp[np] = bfsGen;
            if (st.hasApple(nx, ny)) return d + 1;
            // height above support
            int hgt = 0, yy = ny + 1;
            while (yy < H && !wallG[P(nx, yy)] && !st.hasApple(nx, yy) && occGet(P(nx, yy)) == -1) { hgt++; yy++; }
            if (yy >= H) continue;           // nothing below: falls out
            if (hgt >= s.len) continue;      // too high to hold
            bfsDist[np] = d + 1;
            bfsQ[qt++] = np;
        }
    }
    return -1;
}

// ---- Policy for snakes we do not search (opponents, own snakes not planned yet) ----
// Greedy: avoid immediate wall/body, prefer moving toward the closest apple (manhattan), else straight.
int greedyDir(const State& st, int si) {
    const Snake& s = st.s[si];
    int f = s.facing();
    int hp = s.head();
    int hx = PX(hp), hy = PY(hp);
    int best = f; int bestScore = -1000000;
    for (int d = 0; d < 4; d++) {
        if (d == (f + 2) % 4) continue;
        int nx = hx + DX[d], ny = hy + DY[d];
        int sc = 0;
        if (isWall(nx, ny)) sc -= 1000;
        else {
            for (int j = 0; j < st.n && sc > -1000; j++) {
                if (!st.s[j].alive) continue;
                for (int k = 0; k < st.s[j].len - 1; k++) if (st.s[j].cell(k) == P(nx, ny)) { sc -= 1000; break; }
            }
        }
        if (st.hasApple(nx, ny)) sc += 50;
        // closest apple, manhattan (cheap)
        int bd = 1000;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
            if (st.hasApple(x, y)) bd = min(bd, abs(x - nx) + abs(y - ny));
        sc -= bd;
        if (d == f) sc += 1;
        if (sc > bestScore) { bestScore = sc; best = d; }
    }
    return best;
}

// ---- Search ----
struct Planner {
    Clock::time_point deadline;
    bool timeUp = false;
    long nodes = 0;
    int me;
    int baseDir[MAXS];          // directions used for the other snakes at ply 0
    vector<int> plan[MAXS];     // planned sequences for own snakes already decided
    int depth = 6;

    double leafEval(const State& st, int si) {
        double v = 0;
        v += 100.0 * (st.score(me) - st.score(1 - me));
        const Snake& s = st.s[si];
        if (!s.alive) return v - 500;
        int d = nearestAppleDist(st, si, 60);
        if (d < 0) v -= 30; else v -= 0.8 * d;
        return v;
    }

    // other snakes' directions at ply t
    void fillDirs(const State& st, int si, int t, int* dir) {
        for (int j = 0; j < st.n; j++) {
            if (!st.s[j].alive) { dir[j] = 0; continue; }
            if (j == si) continue;
            if (st.s[j].owner == me && t < (int)plan[j].size()) dir[j] = plan[j][t];
            else if (t == 0) dir[j] = baseDir[j];
            else dir[j] = greedyDir(st, j);
        }
    }

    double dfs(const State& st, int si, int t, double acc, int* bestFirst, vector<int>& seq, vector<int>& bestSeq, double& bestVal) {
        if ((++nodes & 63) == 0 && Clock::now() > deadline) timeUp = true;
        if (t == depth || gameOver(st) || !st.s[si].alive) {
            double v = acc + leafEval(st, si) * 1.0;
            if (v > bestVal) { bestVal = v; bestSeq = seq; }
            return v;
        }
        int f = st.s[si].facing();
        double best = -1e18;
        int dirs[MAXS];
        fillDirs(st, si, t, dirs);
        for (int d = 0; d < 4; d++) {
            if (d == (f + 2) % 4) continue;
            if (timeUp && t > 0) break;
            State nx = st;
            dirs[si] = d;
            step(nx, dirs);
            // reward eating early: small bonus per own length gained at ply t
            double gain = (nx.s[si].alive ? nx.s[si].len - st.s[si].len : -st.s[si].len);
            seq.push_back(d);
            double v = dfs(nx, si, t + 1, acc + gain * (6.0 - 0.5 * t), bestFirst, seq, bestSeq, bestVal);
            seq.pop_back();
            if (v > best) { best = v; if (t == 0) *bestFirst = d; }
        }
        return best;
    }
};

// ---- I/O ----
int snakesPerPlayer;
vector<int> myIds, oppIds;

#ifndef NO_MAIN
int main() {
    ios::sync_with_stdio(false);
    if (getenv("SNAKE_BUDGET_MS")) BUDGET_MS = atof(getenv("SNAKE_BUDGET_MS"));
    cin >> myId >> W >> H;
    memset(wallG, 0, sizeof wallG);
    for (int y = 0; y < H; y++) {
        string row; cin >> row;
        for (int x = 0; x < W; x++) wallG[P(x, y)] = row[x] == '#';
    }
    cin >> snakesPerPlayer;
    myIds.resize(snakesPerPlayer); oppIds.resize(snakesPerPlayer);
    for (auto& v : myIds) cin >> v;
    for (auto& v : oppIds) cin >> v;
    cerr << "VERSION " << VERSION << endl;

    int turn = 0;
    while (true) {
        int pc;
        if (!(cin >> pc)) break;
        auto start = Clock::now();
        turn++;
        State st;
        memset(st.apple, 0, sizeof st.apple);
        for (int i = 0; i < pc; i++) { int x, y; cin >> x >> y; st.setApple(x, y, true); }
        st.appleCount = pc;
        int sc; cin >> sc;
        st.n = 0;
        for (int i = 0; i < sc; i++) {
            int id; string body; cin >> id >> body;
            Snake& s = st.s[st.n++];
            s.id = id; s.alive = 1;
            s.owner = (find(myIds.begin(), myIds.end(), id) != myIds.end()) ? myId : 1 - myId;
            vector<int> cells;
            stringstream ss(body); string part;
            while (getline(ss, part, ':')) {
                int x = stoi(part.substr(0, part.find(','))), y = stoi(part.substr(part.find(',') + 1));
                cells.push_back(P(x, y));
            }
            s.h = 0; s.len = cells.size();
            for (int k = 0; k < s.len; k++) s.b[k] = cells[k];
        }
        st.turn = turn - 1;

        double budget = (turn == 1 ? FIRST_TURN_LIMIT_MS * 0.4 : BUDGET_MS);
        Planner pl;
        pl.me = myId;
        pl.deadline = start + chrono::microseconds((long long)(budget * 1000));
        for (int j = 0; j < st.n; j++) pl.baseDir[j] = st.s[j].alive ? greedyDir(st, j) : 0;

        string out;
        int mine = 0;
        for (int i = 0; i < st.n; i++) if (st.s[i].owner == myId) mine++;
        int done = 0;
        for (int i = 0; i < st.n; i++) {
            if (st.s[i].owner != myId) continue;
            // share the remaining time between my remaining snakes
            auto now = Clock::now();
            auto left = pl.deadline - now;
            Planner sub = pl;
            sub.deadline = now + left / max(1, mine - done);
            sub.timeUp = false;
            int bestFirst = st.s[i].facing();
            vector<int> seq, bestSeq; double bestVal = -1e18;
            // iterative deepening on depth
            for (int d = 3; d <= 12; d++) {
                sub.depth = d; sub.timeUp = false;
                int bf = bestFirst; vector<int> bs; double bv = -1e18;
                sub.dfs(st, i, 0, 0, &bf, seq, bs, bv);
                if (sub.timeUp) break;
                bestFirst = bf; bestSeq = bs; bestVal = bv;
                if (Clock::now() > sub.deadline - (sub.deadline - now) / 2) break;  // next depth ~3x longer
            }
            pl.nodes += sub.nodes;
            pl.plan[i] = bestSeq.empty() ? vector<int>{bestFirst} : bestSeq;
            pl.baseDir[i] = pl.plan[i][0];
            done++;
            if (!out.empty()) out += ";";
            out += to_string(st.s[i].id) + " " + DN[pl.plan[i][0]];
        }
        if (out.empty()) out = "WAIT";
        cout << out << endl;
        double ms = chrono::duration<double, milli>(Clock::now() - start).count();
        cerr << "T" << turn << " t=" << ms << "ms nodes=" << pl.nodes << endl;
    }
}
#endif
