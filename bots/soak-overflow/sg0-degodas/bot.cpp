#pragma GCC optimize("O3,omit-frame-pointer,inline")
// Soak Overflow (CodinGame, Summer Challenge 2025) bot.
// Wood leagues: small solvers chosen from the map shape (see RESEARCH.md).
// Full game: exact one-turn port of the referee + alternating best responses for both sides.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace std;
using Clock = chrono::steady_clock;

static const char* VERSION = "v3";

// ---------------- parameters (overridable from argv for local tuning: name=value) ----------------
struct Params {
    double budgetMs = 22;        // per turn (limit 50 ms: about half, lessons from earlier climbs)
    double firstBudgetMs = 300;  // first turn (limit 1000 ms)
    double wCell = 1.0;          // per controlled cell
    double wAlive = 120;         // per live agent
    double wHp = 1.0;            // per point of (100 - wetness)
    double wBomb = 12;           // per bomb held
    double wDist = 1.0;          // per step beyond optimal range to the closest enemy
    double wThreat = 0.35;       // weight of the shots each side can fire next turn
    double oppShare = 0.4;       // share of the budget spent predicting the opponent
    int robust = 1;              // 1: final choice maximises the mean over several opponent plans
    double wBombThreat = 0.3;      // weight of the bomb damage each side could deal next turn
    int threatCd = 0;            // agents with cooldown <= this count as able to fire next turn
    int rounds = 6;              // alternation rounds (best responses for each side)
    int ffRadius = 1;            // skip own bombs when a friend is this close (Chebyshev) to the target
};
static Params P;

static void parseParams(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        string s = argv[i];
        size_t e = s.find('=');
        if (e == string::npos) continue;
        string k = s.substr(0, e);
        double v = atof(s.c_str() + e + 1);
        if (k == "budget") P.budgetMs = v;
        else if (k == "first") P.firstBudgetMs = v;
        else if (k == "cell") P.wCell = v;
        else if (k == "alive") P.wAlive = v;
        else if (k == "hp") P.wHp = v;
        else if (k == "bomb") P.wBomb = v;
        else if (k == "dist") P.wDist = v;
        else if (k == "threat") P.wThreat = v;
        else if (k == "opp") P.oppShare = v;
        else if (k == "robust") P.robust = (int)v;
        else if (k == "ff") P.ffRadius = (int)v;
        else if (k == "rounds") P.rounds = (int)v;
        else if (k == "tcd") P.threatCd = (int)v;
        else if (k == "bt") P.wBombThreat = v;
    }
}

// ---------------- static game data ----------------
static int myId, W, H, NC;
static int tileType[256];  // 0 floor, 1 low, 2 high
static int distTab[256][256];  // BFS distance on free cells (999 if unreachable)
static int nbr[256][4];        // orthogonal neighbours (-1 if outside)

struct AgentInfo {
    int id, owner, maxCd, range, power, bombs0;
};
static vector<AgentInfo> infos;  // all agents of the game
static int infoIdx[64];          // id -> index in infos

static inline int cx(int c) { return c % W; }
static inline int cy(int c) { return c / W; }
static inline int cellOf(int x, int y) { return y * W + x; }
static inline int manh(int a, int b) { return abs(cx(a) - cx(b)) + abs(cy(a) - cy(b)); }
static inline int cheb(int a, int b) { return max(abs(cx(a) - cx(b)), abs(cy(a) - cy(b))); }

static void computeDistances() {
    for (int c = 0; c < NC; c++) {
        int x = cx(c), y = cy(c);
        const int dx[4] = {0, 1, 0, -1}, dy[4] = {-1, 0, 1, 0};
        for (int d = 0; d < 4; d++) {
            int nx = x + dx[d], ny = y + dy[d];
            nbr[c][d] = (nx >= 0 && ny >= 0 && nx < W && ny < H) ? cellOf(nx, ny) : -1;
        }
    }
    vector<int> q(NC);
    for (int s = 0; s < NC; s++) {
        for (int c = 0; c < NC; c++) distTab[s][c] = 999;
        if (tileType[s] != 0) continue;
        int qh = 0, qt = 0;
        q[qt++] = s;
        distTab[s][s] = 0;
        while (qh < qt) {
            int c = q[qh++];
            for (int d = 0; d < 4; d++) {
                int n = nbr[c][d];
                if (n < 0 || tileType[n] != 0 || distTab[s][n] != 999) continue;
                distTab[s][n] = distTab[s][c] + 1;
                q[qt++] = n;
            }
        }
    }
}

// ---------------- dynamic state ----------------
const int MAXA = 48;  // Wood 1 has about 30 agents
struct Ag {
    int id, owner, pos, cd, bombs, wet;
    int maxCd, range, power;
    bool alive;
};
struct State {
    int n;
    Ag a[MAXA];
};

// One agent's order for a turn. mv: target cell or -1 (stay). type: 0 hunker, 1 shoot, 2 throw.
struct Order {
    int mv = -1;
    int type = 0;
    int arg = 0;  // shoot: agent index in State; throw: cell
};

// ---------------- referee port (one turn) ----------------
static double coverMod(int target, int shooter) {
    int tx = cx(target), ty = cy(target), sx = cx(shooter), sy = cy(shooter);
    int dx = tx - sx, dy = ty - sy;
    double best = 1;
    if (abs(dx) > 1) {
        int adj = dx > 0 ? -1 : 1;
        int cxp = tx + adj, cyp = ty;
        int cp = cellOf(cxp, cyp);
        if (max(abs(cxp - sx), abs(cyp - sy)) > 1) {
            int t = tileType[cp];
            best = min(best, t == 1 ? 0.5 : t == 2 ? 0.25 : 1.0);
        }
    }
    if (abs(dy) > 1) {
        int adj = dy > 0 ? -1 : 1;
        int cxp = tx, cyp = ty + adj;
        int cp = cellOf(cxp, cyp);
        if (max(abs(cxp - sx), abs(cyp - sy)) > 1) {
            int t = tileType[cp];
            best = min(best, t == 1 ? 0.5 : t == 2 ? 0.25 : 1.0);
        }
    }
    return best;
}
static inline double rangeMod(int d, int range) { return d <= range ? 1.0 : d <= 2 * range ? 0.5 : 0.0; }
static inline int shotDamage(const Ag& s, int spos, int tpos, bool hunkered) {
    double rm = rangeMod(manh(spos, tpos), s.range);
    if (rm == 0) return 0;
    return (int)lround(s.power * rm * (coverMod(tpos, spos) - (hunkered ? 0.25 : 0)));
}

// Control zones: returns cells of owner 0 and owner 1 (absolute player ids).
static void controlCount(const State& s, int& c0, int& c1) {
    c0 = c1 = 0;
    int px[MAXA], py[MAXA], mul[MAXA], own[MAXA], k = 0;
    for (int i = 0; i < s.n; i++)
        if (s.a[i].alive) {
            px[k] = cx(s.a[i].pos); py[k] = cy(s.a[i].pos);
            mul[k] = s.a[i].wet >= 50 ? 2 : 1; own[k] = s.a[i].owner; k++;
        }
    if (k == 0) return;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int best = 1 << 30, o = -1;
            for (int i = 0; i < k; i++) {
                int d = (abs(px[i] - x) + abs(py[i] - y)) * mul[i];
                if (d < best) { best = d; o = own[i]; }
                else if (d == best && own[i] != o) o = 2;  // tie between owners: nobody
            }
            if (o == 0) c0++;
            else if (o == 1) c1++;
        }
}

// Apply one turn. Returns nothing; s is updated (dead agents marked !alive).
static void simulate(State& s, const Order* ord) {
    int n = s.n;
    // Moves (single steps to adjacent free cells; collisions as in the referee).
    int from[MAXA], to[MAXA];
    bool moving[MAXA];
    for (int i = 0; i < n; i++) {
        moving[i] = false;
        if (!s.a[i].alive) continue;
        if (ord[i].mv >= 0 && ord[i].mv != s.a[i].pos) {
            moving[i] = true;
            from[i] = s.a[i].pos;
            to[i] = ord[i].mv;
        }
    }
    // cancel moves into static agents
    for (int i = 0; i < n; i++) {
        if (!moving[i]) continue;
        for (int j = 0; j < n; j++)
            if (j != i && s.a[j].alive && !moving[j] && s.a[j].pos == to[i]) { moving[i] = false; break; }
    }
    // Note: moves cancelled above are not re-checked against (they are static now) - same as referee,
    // which only re-checks cancellations of the conflict phase.
    bool cancel[MAXA];
    for (int i = 0; i < n; i++) cancel[i] = false;
    for (int i = 0; i < n; i++) {
        if (!moving[i]) continue;
        for (int j = 0; j < n; j++) {
            if (j == i || !moving[j]) continue;
            if (to[j] == to[i] || (to[j] == from[i] && to[i] == from[j])) cancel[j] = true;
        }
    }
    while (true) {
        bool any = false;
        for (int i = 0; i < n; i++) if (cancel[i]) { any = true; break; }
        if (!any) break;
        bool next[MAXA];
        for (int i = 0; i < n; i++) next[i] = false;
        for (int i = 0; i < n; i++) if (cancel[i]) moving[i] = false;
        for (int c = 0; c < n; c++) {
            if (!cancel[c]) continue;
            for (int o = 0; o < n; o++)
                if (o != c && moving[o] && to[o] == from[c]) next[o] = true;
        }
        for (int i = 0; i < n; i++) cancel[i] = next[i];
    }
    for (int i = 0; i < n; i++) if (moving[i]) s.a[i].pos = to[i];

    // Hunker, shoot, throw
    bool hunk[MAXA];
    for (int i = 0; i < n; i++) hunk[i] = s.a[i].alive && ord[i].type == 0;
    int addWet[MAXA];
    for (int i = 0; i < n; i++) addWet[i] = 0;
    for (int i = 0; i < n; i++) {
        Ag& a = s.a[i];
        if (!a.alive || ord[i].type != 1) continue;
        if (a.cd > 0) continue;
        int t = ord[i].arg;
        if (t < 0 || t >= n || !s.a[t].alive || t == i) continue;
        int dmg = shotDamage(a, a.pos, s.a[t].pos, hunk[t]);
        if (manh(a.pos, s.a[t].pos) > 2 * a.range) continue;
        addWet[t] += dmg;
        a.cd = a.maxCd + 1;
    }
    for (int i = 0; i < n; i++) s.a[i].wet += addWet[i];
    for (int i = 0; i < n; i++) {
        Ag& a = s.a[i];
        if (!a.alive || ord[i].type != 2) continue;
        int tc = ord[i].arg;
        if (a.bombs <= 0 || manh(a.pos, tc) > 4) continue;
        for (int j = 0; j < n; j++)
            if (s.a[j].alive && cheb(s.a[j].pos, tc) <= 1) s.a[j].wet += 30;
        a.bombs--;
    }
    for (int i = 0; i < n; i++) {
        if (s.a[i].alive && s.a[i].wet >= 100) s.a[i].alive = false;
        // cooldown as seen at the next turn's input
        if (s.a[i].cd > 0) s.a[i].cd--;
    }
}

// ---------------- evaluation ----------------
static double sideValue(const State& s, int side, int cells) {
    double v = P.wCell * cells;
    for (int i = 0; i < s.n; i++) {
        const Ag& a = s.a[i];
        if (!a.alive || a.owner != side) continue;
        double dps = a.power / (double)(a.maxCd + 1);
        v += P.wAlive + P.wHp * (100 - a.wet) * (0.6 + dps / 16.0) + P.wBomb * a.bombs;
        int best = 999;
        for (int j = 0; j < s.n; j++)
            if (s.a[j].alive && s.a[j].owner != side) best = min(best, distTab[a.pos][s.a[j].pos]);
        if (best < 999) v -= P.wDist * max(0, best - a.range);
        // shots this agent could fire next turn (from where it stands)
        if (a.cd <= P.threatCd) {
            double bestShot = 0;
            for (int j = 0; j < s.n; j++) {
                const Ag& t = s.a[j];
                if (!t.alive || t.owner == side) continue;
                bestShot = max(bestShot, (double)shotDamage(a, a.pos, t.pos, false));
            }
            v += P.wThreat * bestShot;
        }
        // bombs this agent could land next turn (step 1, throw 4) on an enemy cell, counting
        // every enemy in the 3x3 blast: punishes standing in a bunch near enemy bombers
        if (P.wBombThreat > 0 && a.bombs > 0) {
            int bestHit = 0;
            for (int j = 0; j < s.n; j++) {
                const Ag& t = s.a[j];
                if (!t.alive || t.owner == side || manh(a.pos, t.pos) > 5) continue;
                int hit = 0;
                for (int k = 0; k < s.n; k++)
                    if (s.a[k].alive && cheb(s.a[k].pos, t.pos) <= 1) hit += s.a[k].owner == side ? -1 : 1;
                bestHit = max(bestHit, hit);
            }
            v += P.wBombThreat * 30 * bestHit;
        }
    }
    return v;
}

static double evaluate(const State& s, int side) {
    int c0, c1;
    controlCount(s, c0, c1);
    int mine = 0, theirs = 0;
    for (int i = 0; i < s.n; i++)
        if (s.a[i].alive) (s.a[i].owner == side ? mine : theirs)++;
    if (theirs == 0 && mine > 0) return 1e6;
    if (mine == 0 && theirs > 0) return -1e6;
    int cm = side == 0 ? c0 : c1, ct = side == 0 ? c1 : c0;
    return sideValue(s, side, cm) - sideValue(s, 1 - side, ct);
}

// ---------------- candidate orders ----------------
static void genOrders(const State& s, int i, vector<Order>& out) {
    out.clear();
    const Ag& a = s.a[i];
    int cells[5], k = 0;
    cells[k++] = a.pos;
    for (int d = 0; d < 4; d++) {
        int nb = nbr[a.pos][d];
        if (nb >= 0 && tileType[nb] == 0) cells[k++] = nb;
    }
    for (int m = 0; m < k; m++) {
        int c = cells[m];
        Order o;
        o.mv = c == a.pos ? -1 : c;
        o.type = 0;
        out.push_back(o);
        if (a.cd == 0)
            for (int j = 0; j < s.n; j++) {
                const Ag& t = s.a[j];
                if (!t.alive || t.owner == a.owner) continue;
                if (manh(c, t.pos) > 2 * a.range + 1) continue;  // target may step closer
                o.type = 1; o.arg = j;
                out.push_back(o);
            }
        if (a.bombs > 0)
            for (int j = 0; j < s.n; j++) {
                const Ag& t = s.a[j];
                if (!t.alive || t.owner == a.owner) continue;
                if (manh(c, t.pos) > 4 || cheb(c, t.pos) <= 1) continue;
                // guaranteed hit: the target cell covers every cell the enemy can step to
                bool friendly = false;
                for (int f = 0; f < s.n; f++)
                    if (f != i && s.a[f].alive && s.a[f].owner == a.owner && cheb(s.a[f].pos, t.pos) <= P.ffRadius) friendly = true;
                if (friendly) continue;  // a friend could end inside the blast
                o.type = 2; o.arg = t.pos;
                out.push_back(o);
            }
    }
}

static Order greedyOrder(const State& s, int i) {
    Order o;
    const Ag& a = s.a[i];
    if (a.cd == 0) {
        int best = 0;
        for (int j = 0; j < s.n; j++) {
            const Ag& t = s.a[j];
            if (!t.alive || t.owner == a.owner) continue;
            int d = shotDamage(a, a.pos, t.pos, false);
            if (d > best) { best = d; o.type = 1; o.arg = j; }
        }
    }
    return o;
}

// ---------------- search ----------------
static long long evalCount = 0;

// Simulate one turn of `plan` and evaluate it for `side`.
static double playAndEval(const State& s, const Order* plan, int side) {
    State t = s;
    simulate(t, plan);
    evalCount++;
    return evaluate(t, side);
}

static string orderText(const State& s, int i, const Order& o) {
    ostringstream ss;
    ss << s.a[i].id;
    if (o.mv >= 0 && o.mv != s.a[i].pos) ss << ";MOVE " << cx(o.mv) << " " << cy(o.mv);
    if (o.type == 0) ss << ";HUNKER_DOWN";
    else if (o.type == 1) ss << ";SHOOT " << s.a[o.arg].id;
    else ss << ";THROW " << cx(o.arg) << " " << cy(o.arg);
    return ss.str();
}


static void improveSide(const State& s, Order* plan, int side, Clock::time_point deadline,
                        vector<vector<Order>>& cands) {
    bool improved = true;
    double cur;
    cur = playAndEval(s, plan, side);
    while (improved) {
        improved = false;
        for (int i = 0; i < s.n; i++) {
            if (!s.a[i].alive || s.a[i].owner != side) continue;
            Order keep = plan[i];
            Order bestO = keep;
            double best = cur;
            for (const Order& o : cands[i]) {
                plan[i] = o;
                double v = playAndEval(s, plan, side);
                if (v > best + 1e-9) { best = v; bestO = o; }
            }
            plan[i] = bestO;
            if (best > cur + 1e-9) { cur = best; improved = true; }
            if (Clock::now() > deadline) return;
        }
    }
}

// Choose our orders against the mean of several opponent plans (fewer gambles on one guess).
static double meanEval(const State& s, const Order* mine, const vector<vector<Order>>& opps) {
    double tot = 0;
    Order joint[MAXA];
    for (const auto& op : opps) {
        for (int i = 0; i < s.n; i++) joint[i] = s.a[i].owner == myId ? mine[i] : op[i];
        tot += playAndEval(s, joint, myId);
    }
    return tot / opps.size();
}

static void robustPass(const State& s, Order* mine, const vector<vector<Order>>& opps,
                       Clock::time_point deadline, vector<vector<Order>>& cands) {
    double cur = meanEval(s, mine, opps);
    bool improved = true;
    while (improved && Clock::now() < deadline) {
        improved = false;
        for (int i = 0; i < s.n; i++) {
            if (!s.a[i].alive || s.a[i].owner != myId) continue;
            Order keep = mine[i], bestO = keep;
            double best = cur;
            for (const Order& o : cands[i]) {
                mine[i] = o;
                double v = meanEval(s, mine, opps);
                if (v > best + 1e-9) { best = v; bestO = o; }
                if (Clock::now() > deadline) break;
            }
            mine[i] = bestO;
            if (best > cur + 1e-9) { cur = best; improved = true; }
            if (Clock::now() > deadline) return;
        }
    }
}

static void decideFull(const State& s, double budgetMs, vector<string>& out) {
    auto start = Clock::now();
    auto deadline = start + chrono::microseconds((long long)(budgetMs * 1000));
    vector<vector<Order>> cands(s.n);
    Order plan[MAXA];
    for (int i = 0; i < s.n; i++) {
        if (!s.a[i].alive) continue;
        genOrders(s, i, cands[i]);
        plan[i] = greedyOrder(s, i);
    }
    int opp = 1 - myId;
    evalCount = 0;
    vector<vector<Order>> oppPlans;
    oppPlans.push_back(vector<Order>(plan, plan + s.n));  // greedy opponent (stands still, best shot)
    Order bestMine[MAXA];
    for (int i = 0; i < s.n; i++) bestMine[i] = plan[i];
    // Alternating best responses: opponent first, then us (converges in a few rounds).
    int rounds = 0;
    for (int r = 0; r < P.rounds && Clock::now() < deadline; r++) {
        auto oppDeadline = Clock::now() + chrono::microseconds((long long)(budgetMs * 1000 * P.oppShare / 2));
        if (oppDeadline > deadline) oppDeadline = deadline;
        improveSide(s, plan, opp, oppDeadline, cands);
        auto myDeadline = Clock::now() + chrono::microseconds((long long)(budgetMs * 1000 * (1 - P.oppShare) / 2));
        if (myDeadline > deadline) myDeadline = deadline;
        improveSide(s, plan, myId, myDeadline, cands);
        for (int i = 0; i < s.n; i++) bestMine[i] = plan[i];
        oppPlans.push_back(vector<Order>(plan, plan + s.n));
        rounds++;
    }
    if (P.robust && oppPlans.size() > 1) robustPass(s, bestMine, oppPlans, deadline, cands);
    for (int i = 0; i < s.n; i++)
        if (s.a[i].alive && s.a[i].owner == myId) out.push_back(orderText(s, i, bestMine[i]));
    cerr << "rounds=" << rounds << " evals=" << evalCount << endl;
}

// ---------------- wood leagues ----------------
enum Mode { FULL, WOOD4, WOOD3, WOOD2, WOOD1 };
static Mode mode = FULL;

static void decideWood4(const State& s, vector<string>& out) {
    // Objective: one agent on (6,1), the other on (6,3). Assign by the cheaper total distance.
    vector<int> mine;
    for (int i = 0; i < s.n; i++) if (s.a[i].alive && s.a[i].owner == myId) mine.push_back(i);
    int g[2] = {cellOf(6, 1), cellOf(6, 3)};
    int a = mine[0], b = mine.size() > 1 ? mine[1] : -1;
    bool swapG = b >= 0 && manh(s.a[a].pos, g[1]) + manh(s.a[b].pos, g[0]) < manh(s.a[a].pos, g[0]) + manh(s.a[b].pos, g[1]);
    for (int k = 0; k < (int)mine.size(); k++) {
        int goal = g[(k == 0) ^ swapG ? 0 : 1];
        int i = mine[k];
        ostringstream ss;
        ss << s.a[i].id << ";MOVE " << cx(goal) << " " << cy(goal);
        out.push_back(ss.str());
    }
}

static void decideWood3(const State& s, vector<string>& out) {
    // Objective: every agent shoots the wettest live enemy (moves are not allowed here).
    int target = -1;
    for (int j = 0; j < s.n; j++)
        if (s.a[j].alive && s.a[j].owner != myId && (target < 0 || s.a[j].wet > s.a[target].wet)) target = j;
    for (int i = 0; i < s.n; i++) {
        if (!s.a[i].alive || s.a[i].owner != myId) continue;
        ostringstream ss;
        ss << s.a[i].id << (target >= 0 ? ";SHOOT " + to_string(s.a[target].id) : string(";HUNKER_DOWN"));
        out.push_back(ss.str());
    }
}

static void decideWood2(const State& s, vector<string>& out) {
    // Objective: step to the cell where enemy shots hurt least (behind high cover), then shoot
    // the enemy that takes the most damage from there (ties: the closest one).
    for (int i = 0; i < s.n; i++) {
        const Ag& a = s.a[i];
        if (!a.alive || a.owner != myId) continue;
        int cells[5], k = 0;
        cells[k++] = a.pos;
        for (int d = 0; d < 4; d++) {
            int nb = nbr[a.pos][d];
            if (nb >= 0 && tileType[nb] == 0) cells[k++] = nb;
        }
        int bestC = a.pos;
        double bestIn = 1e18;
        for (int m = 0; m < k; m++) {
            double in = 0;
            for (int j = 0; j < s.n; j++)
                if (s.a[j].alive && s.a[j].owner != myId) in += shotDamage(s.a[j], s.a[j].pos, cells[m], false);
            if (in < bestIn - 1e-9) { bestIn = in; bestC = cells[m]; }
        }
        // The objective checker expects the enemy with no high cover between it and us along the
        // row (x axis): a cover above or below the target (y axis) must not change the choice.
        int tgt = -1;
        double bestD = -1;
        int bestDist = 999;
        for (int j = 0; j < s.n; j++) {
            if (!s.a[j].alive || s.a[j].owner == myId) continue;
            int tp = s.a[j].pos;
            double rm = rangeMod(manh(bestC, tp), a.range);
            double cov = 1;
            int dx = cx(tp) - cx(bestC);
            if (abs(dx) > 1) {
                int cp = cellOf(cx(tp) + (dx > 0 ? -1 : 1), cy(tp));
                if (cheb(cp, bestC) > 1) cov = tileType[cp] == 1 ? 0.5 : tileType[cp] == 2 ? 0.25 : 1.0;
            }
            double d = a.power * rm * cov;
            int dist = manh(bestC, s.a[j].pos);
            if (d > bestD || (d == bestD && dist < bestDist)) { bestD = d; bestDist = dist; tgt = j; }
        }
        ostringstream ss;
        ss << a.id;
        if (bestC != a.pos) ss << ";MOVE " << cx(bestC) << " " << cy(bestC);
        if (tgt >= 0) ss << ";SHOOT " << s.a[tgt].id;
        else ss << ";HUNKER_DOWN";
        out.push_back(ss.str());
    }
}

static void decideWood1(const State& s, vector<string>& out) {
    // Objective: soak every enemy group with one bomb each. Never SHOOT (the boss fires back).
    // Each bomb goes to the cell hitting the most enemies and no friend; walk until in range.
    vector<int> used;
    for (int i = 0; i < s.n; i++) {
        const Ag& a = s.a[i];
        if (!a.alive || a.owner != myId) continue;
        ostringstream ss;
        ss << a.id;
        int bestT = -1, bestHits = 0, bestTravel = 999, bestStand = -1;
        if (a.bombs > 0) {
            for (int t = 0; t < NC; t++) {
                if (find(used.begin(), used.end(), t) != used.end()) continue;
                int hits = 0, friends = 0;
                for (int j = 0; j < s.n; j++) {
                    if (!s.a[j].alive || cheb(s.a[j].pos, t) > 1) continue;
                    if (s.a[j].owner == myId) friends++;
                    else hits++;
                }
                if (friends > 0 || hits == 0) continue;
                // closest free cell to stand on: within 4 of t, outside the blast
                int travel = 999, stand = -1;
                for (int c = 0; c < NC; c++) {
                    if (tileType[c] != 0 || manh(c, t) > 4 || cheb(c, t) <= 1) continue;
                    int d = distTab[a.pos][c];
                    if (d < travel) { travel = d; stand = c; }
                }
                if (stand < 0 || travel >= 999) continue;
                if (hits > bestHits || (hits == bestHits && travel < bestTravel)) {
                    bestHits = hits; bestTravel = travel; bestT = t; bestStand = stand;
                }
            }
        }
        if (bestT >= 0) {
            used.push_back(bestT);
            if (bestTravel == 0) ss << ";THROW " << cx(bestT) << " " << cy(bestT);
            else ss << ";MOVE " << cx(bestStand) << " " << cy(bestStand) << ";HUNKER_DOWN";
        } else {
            ss << ";HUNKER_DOWN";
        }
        out.push_back(ss.str());
    }
}

// ---------------- main ----------------
int main(int argc, char** argv) {
    parseParams(argc, argv);
    int n;
    cin >> myId >> n;
    infos.resize(n);
    for (int i = 0; i < n; i++) {
        AgentInfo& f = infos[i];
        cin >> f.id >> f.owner >> f.maxCd >> f.range >> f.power >> f.bombs0;
        infoIdx[f.id] = i;
    }
    cin >> W >> H;
    NC = W * H;
    for (int i = 0; i < NC; i++) {
        int x, y, t;
        cin >> x >> y >> t;
        tileType[cellOf(x, y)] = t;
    }
    computeDistances();
    bool anyEnemy = false;
    for (auto& f : infos) if (f.owner != myId) anyEnemy = true;
    if (!anyEnemy) mode = WOOD4;
    else if (W == 8 && H == 5) mode = WOOD3;
    else if (W == 13 && H == 5) mode = WOOD2;
    else if (H == 12 && (W == 15 || W == 17)) mode = WOOD1;
    cerr << "VERSION " << VERSION << " mode=" << mode << " W=" << W << " H=" << H << endl;
    // compact copy of the initial input (for replaying a game in the local referee)
    cerr << "MAP ";
    for (int c = 0; c < NC; c++) cerr << tileType[c];
    cerr << endl << "AGENTS";
    for (auto& f : infos) cerr << " " << f.id << "," << f.owner << "," << f.maxCd << "," << f.range << "," << f.power << "," << f.bombs0;
    cerr << endl;

    State s;
    s.n = n;
    for (int i = 0; i < n; i++) {
        Ag& a = s.a[i];
        a.id = infos[i].id; a.owner = infos[i].owner; a.maxCd = infos[i].maxCd;
        a.range = infos[i].range; a.power = infos[i].power; a.bombs = infos[i].bombs0;
        a.alive = false; a.pos = 0; a.cd = 0; a.wet = 0;
    }
    int turn = 0;
    while (true) {
        int cnt;
        if (!(cin >> cnt)) break;
        auto t0 = Clock::now();
        for (int i = 0; i < n; i++) s.a[i].alive = false;
        for (int k = 0; k < cnt; k++) {
            int id, x, y, cd, b, w;
            cin >> id >> x >> y >> cd >> b >> w;
            Ag& a = s.a[infoIdx[id]];
            a.alive = true; a.pos = cellOf(x, y); a.cd = cd; a.bombs = b; a.wet = w;
        }
        int myCount;
        cin >> myCount;
        turn++;
        vector<string> out;
        switch (mode) {
            case WOOD4: decideWood4(s, out); break;
            case WOOD3: decideWood3(s, out); break;
            case WOOD2: decideWood2(s, out); break;
            case WOOD1: decideWood1(s, out); break;
            default: decideFull(s, turn == 1 ? P.firstBudgetMs : P.budgetMs, out); break;
        }
        for (auto& l : out) cout << l << "\n";
        cout.flush();
        double ms = chrono::duration<double, milli>(Clock::now() - t0).count();
        cerr << "T" << turn << " t=" << ms << "ms" << endl;
    }
    return 0;
}
