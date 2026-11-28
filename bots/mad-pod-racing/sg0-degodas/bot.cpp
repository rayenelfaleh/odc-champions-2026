#pragma GCC optimize("O3,omit-frame-pointer,inline")
#include <bits/stdc++.h>
using namespace std;
// Mad Pod Racing, Gold rules (two pods per player, collisions, SHIELD, BOOST).
// v5: exact physics simulation + (1+1) hill climbing over a 6-turn plan for both pods,
// against an opponent predicted by its own short search (v4 used an aim-ahead heuristic).
// Fitness: racer progress lead (checkpoints passed, then distance) and an interceptor that
// sits on the opponent racer's next checkpoint (tcourreges / Magus / pb4608 write-ups).
static const double PI = acos(-1.0);
static const int HMAX = 12;                   // plan array size
static int H = 6;                             // plan horizon in turns (local arena, 14-game runs x4: H=6 beat 4 (41-15) and 9 (36-20), tied with 7, beat 5)
static const double CPR = 600, PR = 400;      // checkpoint and pod radius
static const double BIG = 30000;              // one checkpoint is worth more than any distance

struct Pod { double x, y, vx, vy, ang; int p; int sh; };   // p: next index = p % n; sh: no-thrust turns left
struct Move { double da; int th; bool shield, boost; };    // da: rotation in degrees (clamped to +-18)
struct State { Pod pod[4]; bool boost[2]; };               // pods 0,1 mine; 2,3 opponent
static int LAPS, NCP; static int CX[8], CY[8];

static inline double norm180(double a) { while (a > 180) a -= 360; while (a <= -180) a += 360; return a; }
static inline int cpx(const Pod& q) { return CX[q.p % NCP]; }
static inline int cpy(const Pod& q) { return CY[q.p % NCP]; }
static inline bool finished(const Pod& q) { return q.p > LAPS * NCP; }

// distance from point c to segment a-b
static inline double segDist(double ax, double ay, double bx, double by, double cx, double cy) {
    double dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
    double t = l < 1e-9 ? 0 : ((cx - ax) * dx + (cy - ay) * dy) / l;
    t = max(0.0, min(1.0, t));
    return hypot(ax + t * dx - cx, ay + t * dy - cy);
}

static void step(State& s, const Move m[4]) {
    double mass[4];
    for (int i = 0; i < 4; i++) {
        Pod& q = s.pod[i]; mass[i] = 1;
        double da = max(-18.0, min(18.0, m[i].da));
        q.ang += da; if (q.ang >= 360) q.ang -= 360; if (q.ang < 0) q.ang += 360;
        double th = m[i].th;
        if (q.sh > 0) { q.sh--; th = 0; }
        else if (m[i].shield) { mass[i] = 10; q.sh = 3; th = 0; }
        else if (m[i].boost && s.boost[i >> 1]) { s.boost[i >> 1] = false; th = 650; }
        else th = max(0.0, min(100.0, th));
        double r = q.ang * PI / 180;
        q.vx += cos(r) * th; q.vy += sin(r) * th;
    }
    double tl = 1; bool passed[4] = {false, false, false, false};
    auto move = [&](double dt) {   // advance every pod by dt, testing checkpoints on this segment
        for (int i = 0; i < 4; i++) {
            Pod& q = s.pod[i]; double nx = q.x + q.vx * dt, ny = q.y + q.vy * dt;
            if (!passed[i] && !finished(q) && segDist(q.x, q.y, nx, ny, cpx(q), cpy(q)) < CPR) { q.p++; passed[i] = true; }
            q.x = nx; q.y = ny;
        }
    };
    for (int it = 0; it < 8 && tl > 1e-9; it++) {
        double best = tl + 1; int ba = -1, bb = -1;
        for (int a = 0; a < 4; a++) for (int b = a + 1; b < 4; b++) {
            const Pod &A = s.pod[a], &B = s.pod[b];
            double dx = B.x - A.x, dy = B.y - A.y, dvx = B.vx - A.vx, dvy = B.vy - A.vy;
            double aa = dvx * dvx + dvy * dvy; if (aa < 1e-9) continue;
            double bq = dx * dvx + dy * dvy; if (bq >= 0) continue;
            double c = dx * dx + dy * dy - 4 * PR * PR;
            double disc = bq * bq - aa * c; if (disc < 0) continue;
            double dt = c <= 0 ? 0 : (-bq - sqrt(disc)) / aa;
            if (dt <= tl && dt < best) { best = dt; ba = a; bb = b; }
        }
        if (ba < 0) break;
        move(best); tl -= best;
        Pod &A = s.pod[ba], &B = s.pod[bb];
        double dx = B.x - A.x, dy = B.y - A.y, d = hypot(dx, dy); if (d < 1e-9) break;
        double ux = dx / d, uy = dy / d;
        double mu = mass[ba] * mass[bb] / (mass[ba] + mass[bb]);
        double j = -mu * ((B.vx - A.vx) * ux + (B.vy - A.vy) * uy);   // referee: push j, then push max(j, 120) again
        double imp = j + max(j, 120.0);
        A.vx -= imp / mass[ba] * ux; A.vy -= imp / mass[ba] * uy;
        B.vx += imp / mass[bb] * ux; B.vy += imp / mass[bb] * uy;
    }
    move(tl);
    for (int i = 0; i < 4; i++) {
        Pod& q = s.pod[i];
        q.vx = trunc(q.vx * 0.85); q.vy = trunc(q.vy * 0.85);
        q.x = round(q.x); q.y = round(q.y);
    }
}

// Rule-based move toward the next checkpoint: aim ahead (checkpoint - 4*velocity), full thrust
// unless the target is more than 90 deg off. Used for the opponent model and as a search seed.
static void heur(const Pod& q, Move& m) {
    double tx = cpx(q) - 4.0 * q.vx, ty = cpy(q) - 4.0 * q.vy;
    double d = norm180(atan2(ty - q.y, tx - q.x) * 180 / PI - q.ang);
    m.da = d; m.th = fabs(d) > 90 ? 0 : 100; m.shield = false; m.boost = false;
}

static inline double score(const Pod& q) { return q.p * BIG - hypot(cpx(q) - q.x, cpy(q) - q.y); }

typedef Move Plan[HMAX][2];
static double IW = 1.0;                       // weight of the interceptor term (local arena: 0.3 vs 1 made no difference)
static int RACER, ORACER;                     // roles fixed at the root of one search

static double OPPF = 0.3;                     // share of the turn budget spent predicting the opponent (0 = heuristic opponent)
static double OIW = 0;                        // interceptor weight assumed for the opponent: 0 = it only races (no imagined attacks)

// opp: predicted opponent plan (moves of pods 2,3), or nullptr for the aim-ahead heuristic
static double posFit(const State& s) {
    const Pod& me = s.pod[RACER]; const Pod& it = s.pod[1 - RACER]; const Pod& op = s.pod[2 + ORACER];
    return 2 * (score(me) - score(op)) - IW * hypot(it.x - cpx(op), it.y - cpy(op));
}

static double evalOne(const State& root, const Plan pl, const Plan* opp) {
    State s = root; Move m[4];
    for (int t = 0; t < H; t++) {
        m[0] = pl[t][0]; m[1] = pl[t][1];
        if (opp) { m[2] = (*opp)[t][0]; m[3] = (*opp)[t][1]; }
        else { heur(s.pod[2], m[2]); heur(s.pod[3], m[3]); }
        step(s, m);
        // race over inside the plan: a win (sooner is better) or a loss (later is better) outweighs position,
        // but position still counts so a predicted loss never makes the racer give up (a prediction can be wrong)
        if (finished(s.pod[0]) || finished(s.pod[1])) return 1e9 - t * 1e7 + posFit(s);
        if (finished(s.pod[2]) || finished(s.pod[3])) return -1e9 + t * 1e7 + posFit(s);
    }
    return posFit(s);
}

// robust score: a plan must be good against both the predicted opponent and the plain heuristic one,
// so moves that only pay against one guess (e.g. a racer SHIELD for a predicted bump) are not chosen
static bool ROBUST = true;
static double evalPlan(const State& root, const Plan pl, const Plan* opp) {
    double f = evalOne(root, pl, opp);
    return opp && ROBUST ? min(f, evalOne(root, pl, nullptr)) : f;
}

// the same state seen from the other team (its pods become 0,1)
static State swapTeams(const State& s) {
    State v = s;
    for (int i = 0; i < 2; i++) { v.pod[i] = s.pod[2 + i]; v.pod[2 + i] = s.pod[i]; }
    v.boost[0] = s.boost[1]; v.boost[1] = s.boost[0];
    return v;
}

static uint64_t rs = 88172645463325252ULL;
static inline uint32_t rnd() { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 11); }
static inline double rf() { return (rnd() & 0xFFFFFF) / 16777216.0; }

static void mutate(Plan pl) {
    int n = 1 + rnd() % 3;
    while (n--) {
        Move& m = pl[rnd() % H][rnd() & 1];
        int w = rnd() % 10;
        if (w < 4) { double r = rf(); m.da = r < 0.35 ? -18 : r < 0.7 ? 18 : r < 0.8 ? 0 : -18 + 36 * rf(); }
        else if (w < 8) { double r = rf(); m.th = r < 0.45 ? 100 : r < 0.6 ? 0 : (int)(100 * rf()); }
        else if (w < 9) { if (rnd() % 4 == 0) m.shield = !m.shield; }
        else { if (rnd() % 4 == 0) m.boost = !m.boost; }
    }
}

// (1+1) hill climbing over one team's plan, keeping the last plan to seed the next turn
struct Searcher {
    Plan best, prev; bool have = false; long iters = 0;
    void run(const State& root, const Plan* opp, chrono::steady_clock::time_point end) {
        RACER = score(root.pod[0]) >= score(root.pod[1]) ? 0 : 1;
        ORACER = score(root.pod[2]) >= score(root.pod[3]) ? 0 : 1;
        Plan seed;
        {   // heuristic seed: both pods race
            State s = root; Move m[4];
            for (int t = 0; t < H; t++) {
                for (int i = 0; i < 4; i++) heur(s.pod[i], m[i]);
                if (opp) { m[2] = (*opp)[t][0]; m[3] = (*opp)[t][1]; }
                seed[t][0] = m[0]; seed[t][1] = m[1];
                step(s, m);
            }
        }
        double bf = evalPlan(root, seed, opp); memcpy(best, seed, sizeof(Plan));
        if (have) {   // shift last plan by one turn
            Plan sh; for (int t = 0; t + 1 < H; t++) { sh[t][0] = prev[t + 1][0]; sh[t][1] = prev[t + 1][1]; }
            sh[H - 1][0] = sh[H - 2][0]; sh[H - 1][1] = sh[H - 2][1];
            sh[H - 1][0].shield = sh[H - 1][1].shield = false; sh[H - 1][0].boost = sh[H - 1][1].boost = false;
            double f = evalPlan(root, sh, opp); if (f >= bf) { bf = f; memcpy(best, sh, sizeof(Plan)); }
        }
        Plan c;
        for (iters = 0;; iters++) {
            if ((iters & 63) == 0 && chrono::steady_clock::now() > end) break;
            memcpy(c, best, sizeof(Plan)); mutate(c);
            double f = evalPlan(root, c, opp);
            if (f >= bf) { bf = f; memcpy(best, c, sizeof(Plan)); }
        }
        memcpy(prev, best, sizeof(Plan)); have = true;
    }
};

struct Brain {
    Searcher me, them; long lastIters = 0;
    // which opponent model predicted the opponent's last moves better (running error, in units):
    // simple bots (most of Gold, the boss) follow the heuristic almost exactly; strong ones are closer to a search
    State last; Move lastMine[2], lastOppS[2]; bool hasLast = false; double errH = 0, errS = 0; bool useSearch = false;
    void judge(const State& root) {
        State h = last, q = last; Move mh[4], mq[4];
        mh[0] = mq[0] = lastMine[0]; mh[1] = mq[1] = lastMine[1];
        heur(last.pod[2], mh[2]); heur(last.pod[3], mh[3]); mq[2] = lastOppS[0]; mq[3] = lastOppS[1];
        step(h, mh); step(q, mq);
        double eh = 0, es = 0;
        for (int i = 2; i < 4; i++) {
            eh += hypot(h.pod[i].x - root.pod[i].x, h.pod[i].y - root.pod[i].y);
            es += hypot(q.pod[i].x - root.pod[i].x, q.pod[i].y - root.pod[i].y);
        }
        errH = 0.9 * errH + eh; errS = 0.9 * errS + es;
        useSearch = errS < errH;
    }
    // plan one turn: predict the opponent with its own search (against my heuristic pods), then search my plan
    // against the better of the two opponent models (the plan is also scored against the heuristic: ROBUST)
    void think(const State& root, double budgetMs, Move out[2]) {
        auto t0 = chrono::steady_clock::now();
        auto ms = [&](double x) { return t0 + chrono::microseconds((long)(x * 1000)); };
        if (hasLast && OPPF > 0) judge(root);
        const Plan* opp = nullptr;
        if (OPPF > 0) {
            double iw = IW; IW = OIW; them.run(swapTeams(root), nullptr, ms(budgetMs * OPPF)); IW = iw;
            if (useSearch) opp = &them.best;
        }
        me.run(root, opp, ms(budgetMs));
        lastIters = me.iters;
        out[0] = me.best[0][0]; out[1] = me.best[0][1];
        last = root; lastMine[0] = out[0]; lastMine[1] = out[1];
        if (OPPF > 0) { lastOppS[0] = them.best[0][0]; lastOppS[1] = them.best[0][1]; }
        hasLast = true;
    }
};

#ifndef ARENA
int main() {
    cin >> LAPS >> NCP;
    for (int i = 0; i < NCP; i++) cin >> CX[i] >> CY[i];
    State pred; bool hasPred = false;
    Brain brain; int turn = 0; int pcount[4] = {1, 1, 1, 1}; int myShield[2] = {0, 0}; bool boostLeft = true; bool oppBoost = true; double prevV[4][2] = {};
    while (true) {
        State s; int id[4];
        for (int i = 0; i < 4; i++) {
            Pod& q = s.pod[i]; int x, y, vx, vy, a, nid;
            if (!(cin >> x >> y >> vx >> vy >> a >> nid)) return 0;
            q.x = x; q.y = y; q.vx = vx; q.vy = vy; q.ang = a; id[i] = nid;
            if (turn > 0) pcount[i] += ((nid - pcount[i] % NCP) % NCP + NCP) % NCP;
            q.p = pcount[i]; q.sh = i < 2 ? myShield[i] : 0;
            if (turn == 0 || a < 0) {                 // first turn: orientation is free, face the checkpoint
                q.ang = atan2(CY[1 % NCP] - q.y, CX[1 % NCP] - q.x) * 180 / PI; if (q.ang < 0) q.ang += 360;
            }
        }
        if (hasPred) {   // physics check: predicted vs actual state of my pods (large error = collision or model bug)
            double e = 0, ea = 0;
            for (int i = 0; i < 2; i++) { e = max(e, max(fabs(pred.pod[i].x - s.pod[i].x), fabs(pred.pod[i].y - s.pod[i].y)));
                e = max(e, max(fabs(pred.pod[i].vx - s.pod[i].vx), fabs(pred.pod[i].vy - s.pod[i].vy)));
                ea = max(ea, fabs(norm180(pred.pod[i].ang - s.pod[i].ang))); }
            fprintf(stderr, "PHYS err pos/vel %.1f ang %.2f\n", e, ea);
        }
        if (hasPred) for (int i = 2; i < 4; i++) {   // enemy BOOST: a speed gain no thrust of 100 can give, away from contact
            double near = 1e9; for (int j = 0; j < 4; j++) if (j != i) near = min(near, hypot(s.pod[j].x - s.pod[i].x, s.pod[j].y - s.pod[i].y));
            double gain = hypot(s.pod[i].vx / 0.85 - prevV[i][0], s.pod[i].vy / 0.85 - prevV[i][1]);
            if (near > 1000 && gain > 300) oppBoost = false;
        }
        for (int i = 0; i < 4; i++) { prevV[i][0] = s.pod[i].vx; prevV[i][1] = s.pod[i].vy; }
        s.boost[0] = boostLeft; s.boost[1] = oppBoost;
        Move mv[2]; brain.think(s, turn == 0 ? 600 : 40, mv);
        for (int i = 0; i < 2; i++) {
            const Pod& q = s.pod[i]; double r = (q.ang + max(-18.0, min(18.0, mv[i].da))) * PI / 180;
            int tx = (int)round(q.x + cos(r) * 10000), ty = (int)round(q.y + sin(r) * 10000);
            if (myShield[i] > 0) { myShield[i]--; mv[i].shield = false; mv[i].boost = false; mv[i].th = 0; }
            if (mv[i].shield) { printf("%d %d SHIELD\n", tx, ty); myShield[i] = 3; }
            else if (mv[i].boost && boostLeft) { printf("%d %d BOOST\n", tx, ty); boostLeft = false; }
            else printf("%d %d %d\n", tx, ty, max(0, min(100, mv[i].th)));
        }
        fflush(stdout);
        { State ps = s; Move all[4]; all[0] = mv[0]; all[1] = mv[1]; heur(ps.pod[2], all[2]); heur(ps.pod[3], all[3]);
          step(ps, all); pred = ps; hasPred = true; }
        fprintf(stderr, "t%d iters %ld p %d %d | %d %d model %s boost %d\n", turn, brain.lastIters, pcount[0], pcount[1], pcount[2], pcount[3], brain.useSearch ? "search" : "heur", (int)oppBoost);
        turn++;
    }
}
#endif
