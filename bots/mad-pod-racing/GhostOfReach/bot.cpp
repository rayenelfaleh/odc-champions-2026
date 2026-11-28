// Mad Pod Racing, v11 (Legend): v9 racer/blocker with Legend thrust and team BOOST.
//
// Gold input: laps, checkpoints once; then each turn x y vx vy angle nextCheckPointId for
// our 2 pods and the opponent's 2. Physics as measured on the server (tools/check_gold.py,
// 867 turns, zero error): 18 degrees/turn, thrust, collisions (radius 400, half closing
// speed + 120 when gentle, full closing speed otherwise), friction 0.85, round/truncate;
// SHIELD = mass x10 on that turn and engine off for 3 turns; one BOOST (650) shared by our two pods.
//
// Each turn:
//   1. roles: our more advanced pod races, the other blocks; their more advanced pod is
//      the one to stop;
//   2. racer: v7's driving (aim at the checkpoint minus DRIFT turns of speed, turn early
//      toward the next one when coasting would carry us through), BOOST on a long straight;
//   3. blocker: go to a checkpoint the opponent's leader still has to reach, wait on its
//      approach line, ram it when close (BOOST to get there when far);
//   4. collisions: for each of our pods with an opponent within ENGAGE, try ~10 moves
//      (its move, +-9/+-18 degrees, brake, SHIELD, rams on each opponent pod), play each
//      HORIZON turns ahead with all 4 pods (their leader racing, their other pod hunting
//      our leader), keep the move with the best (our best pod - their best pod), with
//      pods valued where they head (position + PROJ turns of speed).
// Cost per turn: O(1) (a fixed number of 4-pod steps); memory O(n), n <= 8 checkpoints.
//
// Local variants (not for submission): -DNO_PLAN, -DNO_BLOCKER (two racers), -DSTARTER.
// Build: g++ -std=c++17 -O2 -o build/bot_v9 bot_v9.cpp

#pragma GCC optimize("O3")
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

constexpr double DRIFT = 4.0;
constexpr int COAST = 6;
constexpr double MARGIN = 0.7;
constexpr int FULL = 50;
constexpr int ZERO = 100;
constexpr double BOOST_DIST = 6000;
constexpr double BOOST_ANGLE = 8;
constexpr double ENGAGE = 4000;
constexpr int HORIZON = 6;
constexpr double GAIN = 200;
constexpr double PROJ = 1.0;
constexpr double WAIT_DIST = 1200;   // blocker waits this far in front of the checkpoint
constexpr double RAM_DIST = 2500;    // blocker rams when the leader is this close

constexpr double W = 50000;
constexpr double R2 = 600.0 * 600.0;
constexpr double POD_R2 = 800.0 * 800.0;
constexpr double PI = 3.14159265358979323846;
constexpr double RAD2DEG = 180.0 / PI;
constexpr double DEG2RAD = PI / 180.0;
constexpr int BOOST_POWER = 650;
constexpr int MAX_THRUST = 200;
constexpr int SHIELD_CMD = -1;  // thrust value meaning SHIELD

int laps = 3, ncp = 0;
double cpx[8], cpy[8];

inline double mod360(double x) {
    double r = std::fmod(x, 360.0);
    if (r < 0) r += 360.0;
    return r;
}
inline double jround(double v) { return std::floor(v + 0.5); }
inline double angGap(double a, double b) { return std::fabs(mod360(a - b + 540.0) - 180.0); }

struct Pod {
    double x, y, vx, vy, a;
    bool hasA;
    int next, passes;
    double mass;
    int shield;      // engine off while > 0 (4 on the turn SHIELD is used)
    bool boost;      // BOOST still available
};

inline double turnTo(const Pod& p, double tx, double ty) {
    if (tx == p.x && ty == p.y) return p.a;
    const double d = mod360(std::atan2(ty - p.y, tx - p.x) * RAD2DEG);
    if (!p.hasA) return d;
    double diff = mod360(d - p.a + 540.0) - 180.0;
    diff = diff > 18.0 ? 18.0 : (diff < -18.0 ? -18.0 : diff);
    return mod360(p.a + diff);
}

struct Move {
    double tx, ty;
    int thrust;  // 0..200, BOOST_POWER, or SHIELD_CMD
};

// Apply a move's rotation and thrust (engine off while shielded).
inline void apply(Pod& p, const Move& m) {
    p.a = turnTo(p, m.tx, m.ty);
    p.hasA = true;
    p.mass = 1.0;
    int power = m.thrust;
    if (power == SHIELD_CMD) {
        p.shield = 4;
        power = 0;
    } else if (power == BOOST_POWER) {
        if (!p.boost) power = MAX_THRUST;
        p.boost = false;
    }
    if (p.shield > 0) {
        power = 0;
        if (p.shield == 4) p.mass = 10.0;
    }
    const double r = p.a * DEG2RAD;
    p.vx += power * std::cos(r);
    p.vy += power * std::sin(r);
}

inline bool segHits(double x0, double y0, double x1, double y1, double cx, double cy) {
    const double dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
    double t = 0.0;
    if (l2 != 0) {
        t = ((cx - x0) * dx + (cy - y0) * dy) / l2;
        t = t > 1.0 ? 1.0 : (t < 0.0 ? 0.0 : t);
    }
    const double px = x0 + t * dx - cx, py = y0 + t * dy - cy;
    return px * px + py * py < R2;
}

// One turn of movement for 4 pods with collisions (sim2's rules), then checkpoints,
// rounding, friction and shield timers.
void move4(Pod* p) {
    double sx[4], sy[4];
    for (int i = 0; i < 4; ++i) sx[i] = p[i].x, sy[i] = p[i].y;
    double rem = 1.0;
    while (rem > 0.0) {
        double first = rem;
        int ci = -1, cj = -1;
        for (int i = 3; i > 0; --i) {
            for (int j = i - 1; j >= 0; --j) {
                const double px = p[j].x - p[i].x, py = p[j].y - p[i].y, p2 = px * px + py * py;
                double ct;
                if (p2 <= POD_R2) {
                    ct = 0.0;
                } else {
                    const double vx = p[j].vx - p[i].vx, vy = p[j].vy - p[i].vy;
                    const double dot = px * vx + py * vy, vv = vx * vx + vy * vy;
                    if (dot > 0 || vv == 0) continue;
                    const double disc = dot * dot - vv * (p2 - POD_R2);
                    if (disc < 0) continue;
                    ct = (-dot - std::sqrt(disc)) / vv;
                    if (ct > first) continue;
                }
                if (ct <= first) first = ct, ci = i, cj = j;
            }
        }
        for (int i = 0; i < 4; ++i) p[i].x += p[i].vx * first, p[i].y += p[i].vy * first;
        rem -= first;
        if (ci < 0) break;
        Pod& a = p[ci];
        Pod& b = p[cj];
        double nx = b.x - a.x, ny = b.y - a.y;
        const double dd = std::sqrt(nx * nx + ny * ny);
        if (dd == 0) break;
        nx /= dd, ny /= dd;
        const double m1 = 1.0 / a.mass, m2 = 1.0 / b.mass;
        double f = (nx * (a.vx - b.vx) + ny * (a.vy - b.vy)) / (m1 + m2);
        f = f < 120.0 ? f + 120.0 : 2 * f;
        a.vx -= nx * f * m1, a.vy -= ny * f * m1;
        b.vx += nx * f * m2, b.vy += ny * f * m2;
        if (dd <= 800) {
            const double s = (800 - dd) / 2 + 0.00001;
            a.x -= nx * s, a.y -= ny * s;
            b.x += nx * s, b.y += ny * s;
        }
    }
    for (int i = 0; i < 4; ++i) {
        Pod& q = p[i];
        if (segHits(sx[i], sy[i], q.x, q.y, cpx[q.next], cpy[q.next])) {
            ++q.passes;
            q.next = (q.next + 1) % ncp;
        }
        q.x = jround(q.x), q.y = jround(q.y);
        q.vx = std::trunc(q.vx * 0.85), q.vy = std::trunc(q.vy * 0.85);
        if (q.shield > 0) --q.shield;
    }
}

inline double dist(double ax, double ay, double bx, double by) {
    const double dx = ax - bx, dy = ay - by;
    return std::sqrt(dx * dx + dy * dy);
}
inline double progress(const Pod& p) { return p.passes * W - dist(p.x, p.y, cpx[p.next], cpy[p.next]); }
inline double value(const Pod& p) {
    return p.passes * W - dist(p.x + PROJ * p.vx, p.y + PROJ * p.vy, cpx[p.next], cpy[p.next]);
}

// Thrust from the angle left after this turn's rotation.
inline int angleThrust(const Pod& p, double tx, double ty, double& off) {
    const double na = turnTo(p, tx, ty);
    off = angGap(std::atan2(ty - p.y, tx - p.x) * RAD2DEG, na);
    if (!p.hasA || off <= FULL) return MAX_THRUST;
    if (off >= ZERO) return 0;
    return static_cast<int>(MAX_THRUST * (ZERO - off) / (ZERO - FULL));
}

// v7's racing move toward the pod's next checkpoint.
Move race(const Pod& p, bool allowBoost) {
    const int nx = p.next, af = (p.next + 1) % ncp;
    double gx = cpx[nx], gy = cpy[nx];
    bool atCp = true;
    if (p.hasA) {
        double px = p.x, py = p.y, qx = p.vx, qy = p.vy;
        for (int k = 0; k < COAST; ++k) {
            px += qx, py += qy;
            if ((px - cpx[nx]) * (px - cpx[nx]) + (py - cpy[nx]) * (py - cpy[nx]) < R2 * MARGIN) {
                gx = cpx[af], gy = cpy[af], atCp = false;
                break;
            }
            qx *= 0.85, qy *= 0.85;
        }
    }
    const double tx = jround(gx - DRIFT * p.vx), ty = jround(gy - DRIFT * p.vy);
    double off;
    int th = angleThrust(p, tx, ty, off);
    if (allowBoost && p.boost && atCp && off <= BOOST_ANGLE &&
        dist(p.x, p.y, cpx[nx], cpy[nx]) >= BOOST_DIST)
        th = BOOST_POWER;
    return {tx, ty, th};
}

// Blocker: wait on the approach line of a checkpoint the leader still has to reach; ram when close.
Move block(const Pod& b, const Pod& lead, bool allowBoost) {
    const double dLB = dist(lead.x, lead.y, b.x, b.y);
    if (dLB < RAM_DIST) {
        double k = dLB / 600.0;
        k = k < 1 ? 1 : (k > 4 ? 4 : k);
        const double tx = jround(lead.x + k * lead.vx - b.vx), ty = jround(lead.y + k * lead.vy - b.vy);
        double off;
        return {tx, ty, angleThrust(b, tx, ty, off)};
    }
    int c = lead.next;
    const double sL = std::sqrt(lead.vx * lead.vx + lead.vy * lead.vy) + 100;
    const double sB = std::sqrt(b.vx * b.vx + b.vy * b.vy) + 300;
    if (dist(b.x, b.y, cpx[c], cpy[c]) / sB > dist(lead.x, lead.y, cpx[c], cpy[c]) / sL - 1) c = (c + 1) % ncp;
    // a point in front of checkpoint c, toward where the leader comes from
    const int prev = (c + ncp - 1) % ncp;
    const double fx = (c == lead.next) ? lead.x : cpx[prev], fy = (c == lead.next) ? lead.y : cpy[prev];
    double dx = fx - cpx[c], dy = fy - cpy[c];
    const double l = std::sqrt(dx * dx + dy * dy) + 1e-9;
    const double wx = cpx[c] + dx / l * WAIT_DIST, wy = cpy[c] + dy / l * WAIT_DIST;
    const double dW = dist(b.x, b.y, wx, wy);
    const double tx = jround(wx - DRIFT * b.vx), ty = jround(wy - DRIFT * b.vy);
    double off;
    int th = angleThrust(b, tx, ty, off);
    if (dW < 2000) th = static_cast<int>(th * dW / 2000.0);  // slow down to wait
    if (allowBoost && b.boost && off <= BOOST_ANGLE && dW > BOOST_DIST) th = BOOST_POWER;
    return {tx, ty, th};
}

struct Game {
    Pod pod[4];  // 0-1 ours, 2-3 theirs
    int racer = 0;

    int leader(int base) const { return progress(pod[base]) >= progress(pod[base + 1]) ? base : base + 1; }

    // Policy moves for the current state (ours and the opponent models).
    void policy(const Pod* p, int racerIdx, Move* m, bool forBoost) const {
#if defined(STARTER)
        for (int i = 0; i < 2; ++i) m[i] = {cpx[p[i].next], cpy[p[i].next], MAX_THRUST};
        (void)racerIdx, (void)forBoost;
#elif defined(NO_BLOCKER)
        for (int i = 0; i < 2; ++i) m[i] = race(p[i], forBoost);
        (void)racerIdx;
#else
        const int bl = 1 - racerIdx;
        const int theirLead = progress(p[2]) >= progress(p[3]) ? 2 : 3;
        m[racerIdx] = race(p[racerIdx], forBoost);
        m[bl] = block(p[bl], p[theirLead], false);
#endif
    }

    void oppModel(const Pod* p, Move* m) const {
        const int theirLead = progress(p[2]) >= progress(p[3]) ? 2 : 3;
        const int ourLead = progress(p[0]) >= progress(p[1]) ? 0 : 1;
        for (int i = 2; i < 4; ++i) {
            if (i == theirLead) {
                m[i] = {cpx[p[i].next] - 3 * p[i].vx, cpy[p[i].next] - 3 * p[i].vy, MAX_THRUST};
            } else {
                m[i] = {p[ourLead].x + p[ourLead].vx, p[ourLead].y + p[ourLead].vy, MAX_THRUST};
            }
        }
    }

    double rollout(int who, const Move& first, const Move& other) const {
        Pod p[4];
        for (int i = 0; i < 4; ++i) p[i] = pod[i];
        Move m[4];
        for (int t = 0; t < HORIZON; ++t) {
            if (t == 0) {
                m[who] = first;
                m[1 - who] = other;
            } else {
                policy(p, racer, m, false);
            }
            oppModel(p, m);
            for (int i = 0; i < 4; ++i) apply(p[i], m[i]);
            move4(p);
        }
        const double us = value(p[0]) > value(p[1]) ? value(p[0]) : value(p[1]);
        const double them = value(p[2]) > value(p[3]) ? value(p[2]) : value(p[3]);
        return us - them;
    }

    Move plan(int who, const Move& base, const Move& other) const {
        Move c[12];
        int nc = 0;
        c[nc++] = base;
        const Pod& me = pod[who];
        if (me.hasA) {
            const int offs[4] = {-18, -9, 9, 18};
            for (int k = 0; k < 4; ++k) {
                const double r = (me.a + offs[k]) * DEG2RAD;
                c[nc++] = {jround(me.x + 10000 * std::cos(r)), jround(me.y + 10000 * std::sin(r)), MAX_THRUST};
            }
            c[nc++] = {base.tx, base.ty, 0};
        }
        if (me.shield == 0) c[nc++] = {base.tx, base.ty, SHIELD_CMD};
        for (int i = 2; i < 4; ++i) {
            for (int k = 1; k <= 2; ++k)
                c[nc++] = {jround(pod[i].x + k * pod[i].vx), jround(pod[i].y + k * pod[i].vy), MAX_THRUST};
        }
        int best = 0;
        double bestS = rollout(who, c[0], other), baseS = bestS;
        for (int i = 1; i < nc; ++i) {
            const double s = rollout(who, c[i], other);
            if (s > bestS) best = i, bestS = s;
        }
        return (best != 0 && bestS > baseS + GAIN) ? c[best] : base;
    }

    void decide(Move* out) {
        racer = leader(0);
        Move m[4];
        policy(pod, racer, m, true);
#if !defined(NO_PLAN) && !defined(STARTER)
        for (int pass = 0; pass < 2; ++pass) {
            const int who = pass == 0 ? racer : 1 - racer;
            bool near = false;
            for (int i = 2; i < 4; ++i)
                near |= dist(pod[who].x, pod[who].y, pod[i].x, pod[i].y) < ENGAGE;
            if (near) m[who] = plan(who, m[who], m[1 - who]);
        }
#endif
        out[0] = m[0], out[1] = m[1];
    }
};

int readLine(long long* v, int cap) {
    char buf[256];
    if (!std::fgets(buf, sizeof buf, stdin)) return -1;
    int n = 0;
    const char* p = buf;
    while (n < cap) {
        while (*p && *p != '-' && (*p < '0' || *p > '9')) ++p;
        if (!*p) break;
        const bool neg = *p == '-';
        if (neg) ++p;
        long long x = 0;
        while (*p >= '0' && *p <= '9') x = x * 10 + (*p++ - '0');
        v[n++] = neg ? -x : x;
    }
    return n;
}

}  // namespace

int main() {
    long long v[6];
    if (readLine(v, 1) < 1) return 0;
    laps = static_cast<int>(v[0]);
    if (readLine(v, 1) < 1) return 0;
    ncp = static_cast<int>(v[0]);
    for (int i = 0; i < ncp; ++i) {
        readLine(v, 2);
        cpx[i] = double(v[0]), cpy[i] = double(v[1]);
    }
    Game g;
    double exactA[2] = {0, 0};
    bool known[2] = {false, false};
    int prevNext[4] = {1, 1, 1, 1}, passes[4] = {0, 0, 0, 0};
    int shield[2] = {0, 0};
    bool boostLeft = true;
    for (;;) {
        for (int i = 0; i < 4; ++i) {
            if (readLine(v, 6) < 6) return 0;
            Pod& p = g.pod[i];
            p.x = double(v[0]), p.y = double(v[1]), p.vx = double(v[2]), p.vy = double(v[3]);
            const int a = static_cast<int>(v[4]);
            p.next = static_cast<int>(v[5]);
            if (p.next != prevNext[i]) ++passes[i], prevNext[i] = p.next;
            p.passes = passes[i];
            p.hasA = a >= 0;
            p.a = double(a);
            if (i < 2 && p.hasA && known[i] && angGap(exactA[i], double(a)) <= 0.5 + 1e-9) p.a = exactA[i];
            p.mass = 1.0;
            p.shield = i < 2 ? shield[i] : 0;
            p.boost = i < 2 ? boostLeft : false;
        }
        Move out[2];
        g.decide(out);
        // Only one pod can spend the team BOOST in this race.
        if (out[0].thrust == BOOST_POWER && out[1].thrust == BOOST_POWER) out[1].thrust = MAX_THRUST;
        char line[64];
        for (int i = 0; i < 2; ++i) {
            Pod p = g.pod[i];
            exactA[i] = turnTo(p, out[i].tx, out[i].ty), known[i] = true;
            if (out[i].thrust == SHIELD_CMD) shield[i] = 4;
            if (out[i].thrust == BOOST_POWER) boostLeft = false;
            if (shield[i] > 0) --shield[i];
            const long long tx = static_cast<long long>(out[i].tx), ty = static_cast<long long>(out[i].ty);
            if (out[i].thrust == SHIELD_CMD) std::snprintf(line, sizeof line, "%lld %lld SHIELD\n", tx, ty);
            else if (out[i].thrust == BOOST_POWER) std::snprintf(line, sizeof line, "%lld %lld BOOST\n", tx, ty);
            else std::snprintf(line, sizeof line, "%lld %lld %d\n", tx, ty, out[i].thrust);
            std::fputs(line, stdout);
        }
        std::fflush(stdout);
    }
}
