#pragma GCC optimize("O3,omit-frame-pointer,inline")
// Back Track King (CodinGame Summer Challenge 2026) - heuristic bot.
// Rules copied from the referee source (github.com/CGjupoulton/SummerChallenge2026):
//   3 paint per turn (plains 1, river 2, mountain 3), 1 disrupt per turn,
//   a region is inked when instability >= 4 (town regions cannot be disrupted),
//   each turn every desired (ordered) town pair with a track path pays each player
//   1 point per own track on the BFS shortest path (neighbour order N, E, S, W).
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <queue>
#include <sstream>
#include <string>
#include <vector>

using namespace std;
using Clock = chrono::steady_clock;

static const char* VERSION = "v1";
static const int MAX_TURNS = 100;
static const int PAINT = 3;
static const int INK_THRESHOLD = 4;
static const double TURN_BUDGET_MS = 20.0;  // limit 50 ms; keep well under half

int myId, W, H, N;
vector<int> zoneOf, typeOf, costOf, townAt;
int nZones;
vector<vector<int>> zoneCells;
vector<char> zoneHasTown;
struct Town { int id, x, y, cell; };
vector<Town> towns;
vector<pair<int, int>> pairsList;  // (from town, to town), from requests to

// per-turn state
int myScore, foeScore, turnNo = 0;
vector<int> track;        // -1 none, 0/1 owner, 2 neutral
vector<int> zoneInst;
vector<char> zoneInked;

static const int DX[4] = {0, 1, 0, -1};
static const int DY[4] = {-1, 0, 1, 0};
vector<array<int, 4>> nb;  // neighbours in N,E,S,W order, -1 if outside

// ---------- train paths (exact referee BFS) ----------
vector<int> bfsPrev, bfsQ;
vector<int> bfsSeen;
int bfsStamp = 0;

// Fills path (cells from town a to town b inclusive). Returns false if none.
bool trainPath(const vector<int>& tr, int a, int b, vector<int>& path) {
    ++bfsStamp;
    int head = 0, tail = 0;
    int s = towns[a].cell, g = towns[b].cell;
    bfsQ[tail++] = s;
    bfsSeen[s] = bfsStamp;
    bfsPrev[s] = -1;
    while (head < tail) {
        int c = bfsQ[head++];
        if (c == g) {
            path.clear();
            for (int x = c; x != -1; x = bfsPrev[x]) path.push_back(x);
            reverse(path.begin(), path.end());
            return true;
        }
        for (int d = 0; d < 4; d++) {
            int n = nb[c][d];
            if (n < 0 || bfsSeen[n] == bfsStamp) continue;
            if (townAt[n] < 0 && tr[n] < 0) continue;
            bfsSeen[n] = bfsStamp;
            bfsPrev[n] = c;
            bfsQ[tail++] = n;
        }
    }
    return false;
}

// income per player under a track layout
void income(const vector<int>& tr, int out[2]) {
    out[0] = out[1] = 0;
    static vector<int> path;
    for (auto& p : pairsList) {
        if (!trainPath(tr, p.first, p.second, path)) continue;
        for (int c : path) if (tr[c] == 0 || tr[c] == 1) out[tr[c]]++;
    }
}

// ---------- build planning: Dijkstra over paint cost ----------
// cost to enter a cell: 0 if track/town, inf if inked, else paint + risk.
vector<double> dist;
vector<int> dprev;
double stepCost(const vector<int>& tr, int c) {
    if (townAt[c] >= 0 || tr[c] >= 0) return 0.0;
    int z = zoneOf[c];
    if (zoneInked[z]) return 1e18;
    double k = costOf[c];
    if (!zoneHasTown[z]) k += 0.15 + 0.35 * zoneInst[z];
    return k;
}

bool cheapestPath(const vector<int>& tr, int a, int b, vector<int>& path) {
    fill(dist.begin(), dist.end(), 1e18);
    typedef pair<double, int> P;
    priority_queue<P, vector<P>, greater<P>> pq;
    int s = towns[a].cell, g = towns[b].cell;
    dist[s] = 0;
    dprev[s] = -1;
    pq.push({0, s});
    while (!pq.empty()) {
        auto [d, c] = pq.top();
        pq.pop();
        if (d > dist[c]) continue;
        if (c == g) break;
        for (int k = 0; k < 4; k++) {
            int n = nb[c][k];
            if (n < 0) continue;
            double sc = stepCost(tr, n);
            if (sc >= 1e17) continue;
            double nd = d + sc + 1e-4;  // tiny length term: prefer fewer cells
            if (nd < dist[n]) { dist[n] = nd; dprev[n] = c; pq.push({nd, n}); }
        }
    }
    if (dist[g] >= 1e17) return false;
    path.clear();
    for (int x = g; x != -1; x = dprev[x]) path.push_back(x);
    reverse(path.begin(), path.end());
    return true;
}

string actions;
void addAction(const string& s) {
    if (!actions.empty()) actions += ";";
    actions += s;
}

int main() {
    ios::sync_with_stdio(false);
    cin >> myId >> W >> H;
    N = W * H;
    zoneOf.assign(N, 0); typeOf.assign(N, 0); costOf.assign(N, 1); townAt.assign(N, -1);
    nZones = 0;
    for (int i = 0; i < N; i++) {
        cin >> zoneOf[i] >> typeOf[i];
        costOf[i] = typeOf[i] == 0 ? 1 : typeOf[i] == 1 ? 2 : 3;
        nZones = max(nZones, zoneOf[i] + 1);
    }
    zoneCells.assign(nZones, {});
    zoneHasTown.assign(nZones, 0);
    for (int i = 0; i < N; i++) zoneCells[zoneOf[i]].push_back(i);
    int tc;
    cin >> tc;
    vector<string> desiredStr(tc);
    for (int i = 0; i < tc; i++) {
        Town t;
        cin >> t.id >> t.x >> t.y >> desiredStr[i];
        t.cell = t.y * W + t.x;
        towns.push_back(t);
    }
    for (int i = 0; i < tc; i++) {
        townAt[towns[i].cell] = i;
        zoneHasTown[zoneOf[towns[i].cell]] = 1;
        if (desiredStr[i] == "x") continue;
        stringstream ss(desiredStr[i]);
        string tok;
        while (getline(ss, tok, ',')) pairsList.push_back({i, stoi(tok)});
    }
    nb.assign(N, {-1, -1, -1, -1});
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            for (int d = 0; d < 4; d++) {
                int nx = x + DX[d], ny = y + DY[d];
                if (nx >= 0 && nx < W && ny >= 0 && ny < H) nb[y * W + x][d] = ny * W + nx;
            }
    bfsPrev.assign(N, -1); bfsQ.assign(N, 0); bfsSeen.assign(N, 0);
    dist.assign(N, 0); dprev.assign(N, -1);
    track.assign(N, -1); zoneInst.assign(nZones, 0); zoneInked.assign(nZones, 0);
    cerr << "VERSION " << VERSION << " me=" << myId << " " << W << "x" << H << " towns=" << tc
         << " pairs=" << pairsList.size() << endl;

    int foe = 1 - myId;
    while (cin >> myScore >> foeScore) {
        auto t0 = Clock::now();
        auto elapsed = [&]() { return chrono::duration<double, milli>(Clock::now() - t0).count(); };
        for (int i = 0; i < N; i++) {
            int inst, ink;
            string conn;
            cin >> track[i] >> inst >> ink >> conn;
            zoneInst[zoneOf[i]] = inst;
            zoneInked[zoneOf[i]] = ink;
        }
        turnNo++;
        int left = MAX_TURNS - turnNo + 1;  // turns that still pay, this one included
        actions.clear();

        // ---- disruption: best zone by (foe income lost - my income lost) per hit left ----
        int base[2];
        income(track, base);
        int bestZone = -1;
        double bestZoneVal = 0;
        {
            vector<int> tr2;
            for (int z = 0; z < nZones; z++) {
                if (zoneInked[z] || zoneHasTown[z]) continue;
                int mine = 0, theirs = 0;
                for (int c : zoneCells[z]) {
                    if (track[c] == myId) mine++;
                    else if (track[c] == foe) theirs++;
                }
                if (theirs == 0) continue;
                tr2 = track;
                for (int c : zoneCells[z]) tr2[c] = -1;
                int after[2];
                income(tr2, after);
                double foeLoss = base[foe] - after[foe], myLoss = base[myId] - after[myId];
                int hits = INK_THRESHOLD - zoneInst[z];
                int payTurns = left - hits;
                if (payTurns <= 0) continue;
                double v = (foeLoss - myLoss) * payTurns / hits;
                // tracks not yet on a path: future value, small weight
                v += 0.4 * (theirs - mine) * payTurns / hits / 10.0;
                if (v > bestZoneVal) { bestZoneVal = v; bestZone = z; }
            }
            if (elapsed() > TURN_BUDGET_MS) cerr << "slow disrupt" << endl;
        }

        // ---- building: greedy over plans (cheapest path per unconnected pair) and steals ----
        vector<int> tr = track;  // my placements are written as myId
        int paint = PAINT;
        static vector<int> path;
        while (paint > 0 && elapsed() < TURN_BUDGET_MS) {
            int cur[2];
            income(tr, cur);
            double bestVal = 0;
            int bestCell = -1;
            // A) plans
            for (auto& p : pairsList) {
                if (trainPath(tr, p.first, p.second, path)) continue;  // already connected
                if (!cheapestPath(tr, p.first, p.second, path)) continue;
                int cost = 0, mineAfter = 0;
                for (int c : path) {
                    if (townAt[c] >= 0) continue;
                    if (tr[c] < 0) { cost += costOf[c]; mineAfter++; }
                    else if (tr[c] == myId) mineAfter++;
                }
                if (cost == 0) continue;
                int turnsNeeded = (cost + PAINT - 1) / PAINT;
                int payTurns = left - turnsNeeded + 1;
                if (payTurns <= 0) continue;
                double val = (double)mineAfter * payTurns / cost;
                // first affordable unbuilt cell: town-region cells first, then path order
                int pick = -1;
                for (int pass = 0; pass < 2 && pick < 0; pass++)
                    for (int c : path)
                        if (townAt[c] < 0 && tr[c] < 0 && costOf[c] <= paint &&
                            (pass == 1 || zoneHasTown[zoneOf[c]])) { pick = c; break; }
                if (pick < 0) continue;
                if (val > bestVal) { bestVal = val; bestCell = pick; }
            }
            // B) immediate income steals: empty cells next to a track or town
            for (int c = 0; c < N && elapsed() < TURN_BUDGET_MS; c++) {
                if (tr[c] >= 0 || townAt[c] >= 0 || costOf[c] > paint || zoneInked[zoneOf[c]]) continue;
                bool adj = false;
                for (int d = 0; d < 4; d++) {
                    int n = nb[c][d];
                    if (n >= 0 && (tr[n] >= 0 || townAt[n] >= 0)) adj = true;
                }
                if (!adj) continue;
                tr[c] = myId;
                int after[2];
                income(tr, after);
                tr[c] = -1;
                double gain = (after[myId] - cur[myId]) - (after[foe] - cur[foe]);
                if (gain <= 0) continue;
                double val = gain * left / costOf[c];
                if (val > bestVal) { bestVal = val; bestCell = c; }
            }
            if (bestCell < 0) break;
            tr[bestCell] = myId;
            paint -= costOf[bestCell];
            addAction("PLACE_TRACKS " + to_string(bestCell % W) + " " + to_string(bestCell / W));
        }
        if (bestZone >= 0) addAction("DISRUPT " + to_string(bestZone));
        if (actions.empty()) actions = "WAIT";
        cout << actions << endl;
        cerr << "T" << turnNo << " t=" << elapsed() << "ms inc=" << base[myId] << "/" << base[foe] << endl;
    }
}
