import sys
from collections import deque

# Troll Farm, Wood 2 bot: harvest fruit, rate each tree by items per turn of the full round trip.
TOTAL_TURNS = 300
CD = {"PLUM": 8, "LEMON": 8, "APPLE": 9, "BANANA": 6}
DH = {"PLUM": 2, "LEMON": 2, "APPLE": 3, "BANANA": 1}
CDW = {"PLUM": 3, "LEMON": 3, "APPLE": 2, "BANANA": 4}


def log(*a):
    print(*a, file=sys.stderr)


W, H = map(int, input().split())
grid = [input() for _ in range(H)]
shack = None
for y in range(H):
    for x in range(W):
        if grid[y][x] == "0":
            shack = (x, y)


def walk(x, y):
    return 0 <= x < W and 0 <= y < H and grid[y][x] == "."


def near_water(x, y):
    return any(0 <= x + dx < W and 0 <= y + dy < H and grid[y + dy][x + dx] == "~"
               for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))


def bfs(src):
    d = {src: 0}
    q = deque([src])
    while q:
        c = q.popleft()
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            n = (c[0] + dx, c[1] + dy)
            if n not in d and walk(*n):
                d[n] = d[c] + 1
                q.append(n)
    return d


# distance from any cell next to the shack (the shack cell itself is not walkable after leaving)
home_cells = [(shack[0] + dx, shack[1] + dy) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))
              if walk(shack[0] + dx, shack[1] + dy)]
home_d = {}
for hc in home_cells:
    for c, v in bfs(hc).items():
        if c not in home_d or v < home_d[c]:
            home_d[c] = v
dist_cache = {}


def dist_from(c):
    if c not in dist_cache:
        dist_cache[c] = bfs(c)
    return dist_cache[c]


def nearest_home_step(pos, speed, blocked=()):
    """Best cell next to the shack reachable fastest from pos, avoiding cells in `blocked` (friendly trolls)."""
    d = dist_from(pos) if pos != shack else {c: 1 for c in home_cells}
    free_cells = [c for c in home_cells if c not in blocked] or home_cells
    return min(free_cells, key=lambda c: d.get(c, 999))


def resolve_moves(cmds, mine):
    """Turn each MOVE target into a concrete cell within reach that no friendly troll holds or claims."""
    pos_of = {t["id"]: (t["x"], t["y"]) for t in mine}
    ms_of = {t["id"]: t["ms"] for t in mine}
    moving = set()
    for c in cmds:
        w = c.split()
        if w and w[0] == "MOVE":
            moving.add(int(w[1]))
    occupied = {p for i, p in pos_of.items() if i not in moving}
    out = []
    for c in cmds:
        w = c.split()
        if not w or w[0] != "MOVE":
            out.append(c)
            continue
        tid, tx, ty = int(w[1]), int(w[2]), int(w[3])
        src = pos_of[tid]
        # cells within reach, avoiding friends
        reach = {}
        q = deque()
        if src == shack:
            for hc in home_cells:
                if hc not in occupied:
                    reach[hc] = 1
                    q.append(hc)
        else:
            reach[src] = 0
            q.append(src)
        while q:
            cc = q.popleft()
            if reach[cc] >= ms_of[tid]:
                continue
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nb = (cc[0] + dx, cc[1] + dy)
                if nb not in reach and walk(*nb) and nb not in occupied:
                    reach[nb] = reach[cc] + 1
                    q.append(nb)
        td = dist_from((tx, ty)) if walk(tx, ty) else None
        cands = [cc for cc in reach if cc not in occupied]
        if not cands:
            out.append("WAIT")
            continue
        if td is None:
            dest = min(cands, key=lambda cc: abs(cc[0] - tx) + abs(cc[1] - ty))
        else:
            dest = min(cands, key=lambda cc: (td.get(cc, 999), reach[cc]))
        occupied.add(dest)
        out.append("MOVE %d %d %d" % (tid, dest[0], dest[1]) if dest != src else "WAIT")
    return out


def fruits_at(tree, steps):
    """Fruits on the tree after `steps` ticks (tree = dict)."""
    size, fruits, cd = tree["size"], tree["fruits"], tree["cd"]
    t = tree["type"]
    water = near_water(tree["x"], tree["y"])
    base = CD[t] - (CDW[t] if water else 0)
    for _ in range(steps):
        if cd > 0:
            cd -= 1
        if cd == 0:
            if size < 4:
                size += 1
                cd = base
            elif fruits < 3:
                fruits += 1
                cd = base
    return fruits, size, cd


def design_rate(ms, cap, hp, ch, dist=6.0, tree_hp=6):
    """Points per turn of a typical trip for a troll design (fruit trip or wood trip, best of both)."""
    r = 0.0
    if hp > 0:
        r = cap / (2 * dist / ms + 1 + -(-cap // hp))
    if ch > 0:
        r = max(r, 4 * min(cap, 3) / (2 * dist / ms + -(-tree_hp // ch) + 1))
    return r


planting = {}  # troll id -> fruit type picked last turn, to plant now
FRUIT_ORDER = (3, 2, 0, 1)  # banana, apple, plum, lemon
FRUIT_NAME = ["PLUM", "LEMON", "APPLE", "BANANA"]
PLANT_RATE = 2.5  # plant when the best known job pays less than this (points per turn)
PLANT_MIN_LEFT = 20
FARMER = True
FARM_R = 1  # the farmer plants and harvests within this distance of the shack


def farmer_action(tr, pos, left, tree_cells, others, reserved, taken_home):
    """Starting troll (speed 1, carry 1) stays home: plant fruit near the shack, harvest nearby fruit, pick fruit.
    Returns a command, or None to fall back to the general planner."""
    if left <= PLANT_MIN_LEFT:
        return None
    tid = tr["id"]
    ft = next((k for k in range(4) if tr["fr"][k] > 0), None)
    if ft is not None:
        if pos not in tree_cells and pos != shack and home_d.get(pos, 99) <= FARM_R and pos not in reserved:
            reserved.add(pos)
            return "PLANT %d %s" % (tid, FRUIT_NAME[ft])
        d = dist_from(pos) if pos != shack else {c: 1 for c in home_cells}
        cells = [c for c, dv in home_d.items() if dv <= FARM_R and c in d and c not in tree_cells
                 and c not in others and c not in reserved]
        if not cells:
            return None
        c = min(cells, key=lambda c: d[c] + (0 if near_water(*c) else 0.5))
        reserved.add(c)
        return "MOVE %d %d %d" % (tid, c[0], c[1])
    if tr["carry"] > 0:
        return None
    ripe = [t for t in trees if t["fruits"] > 0 and home_d.get((t["x"], t["y"]), 99) <= FARM_R
            and (t["x"], t["y"]) not in reserved and (t["x"], t["y"]) not in others]
    if ripe:
        d = dist_from(pos) if pos != shack else {c: 1 for c in home_cells}
        t = min(ripe, key=lambda t: d.get((t["x"], t["y"]), 99))
        tp = (t["x"], t["y"])
        reserved.add(tp)
        return "HARVEST %d" % tid if pos == tp else "MOVE %d %d %d" % (tid, tp[0], tp[1])
    fk = next((k for k in FRUIT_ORDER if inv[0][k] > 0), None)
    if fk is None:
        return None
    if abs(pos[0] - shack[0]) + abs(pos[1] - shack[1]) == 1:
        inv[0][fk] -= 1
        return "PICK %d %s" % (tid, FRUIT_NAME[fk])
    hc = nearest_home_step(pos, tr["ms"], others | taken_home)
    taken_home.add(hc)
    return "MOVE %d %d %d" % (tid, hc[0], hc[1])


first = True
turn = 0
while True:
    inv = [list(map(int, input().split())) for _ in range(2)]
    n = int(input())
    trees = []
    for _ in range(n):
        t, x, y, s, hp, f, c = input().split()
        trees.append({"type": t, "x": int(x), "y": int(y), "size": int(s), "hp": int(hp), "fruits": int(f), "cd": int(c)})
    m = int(input())
    mine = []
    for _ in range(m):
        v = list(map(int, input().split()[:14]))
        i, p, x, y, ms, cc, hpw, chp = v[:8]
        carry = sum(v[8:14])
        val = sum(v[8:12]) + 4 * v[13]
        if p == 0:
            mine.append({"id": i, "x": x, "y": y, "ms": ms, "cap": cc, "hpw": hpw, "chp": chp,
                         "carry": carry, "val": val, "fr": v[8:12]})
    turn += 1
    left = TOTAL_TURNS - turn + 1  # turns including this one
    cmds = []
    reserved = set()
    taken_home = set()
    for tr in mine:
        pos = (tr["x"], tr["y"])
        free = tr["cap"] - tr["carry"]
        tree_cells = {(t["x"], t["y"]) for t in trees}
        others = {(o["x"], o["y"]) for o in mine if o is not tr}
        if tr["id"] in planting:
            ftype = planting.pop(tr["id"])
            if pos not in tree_cells and pos != shack and tr["carry"] > 0:
                cmds.append("PLANT %d %s" % (tr["id"], FRUIT_NAME[ftype]))
                reserved.add(pos)
                continue
        if FARMER and len(mine) >= 2 and tr["ms"] == 1 and tr["cap"] == 1 and tr["hpw"] >= 1:
            c = farmer_action(tr, pos, left, tree_cells, others, reserved, taken_home)
            if c:
                cmds.append(c)
                continue
        adj_home = abs(pos[0] - shack[0]) + abs(pos[1] - shack[1]) == 1
        to_home = home_d.get(pos, 0 if pos == shack else 999)
        ret_turns = -(-to_home // tr["ms"]) + 1  # walk + drop turn
        d = dist_from(pos) if pos != shack else {}
        if pos == shack:  # on the shack cell at start: neighbours are start points
            d = {}
            for hc in home_cells:
                for c, v in dist_from(hc).items():
                    if c not in d or v + 1 < d[c]:
                        d[c] = v + 1
            d[pos] = 0
        best = None  # (rate, kind, tree, mode)
        if tr["carry"] > 0:
            t_total = ret_turns if not adj_home else 1
            if t_total <= left:
                best = (tr["val"] / t_total, "home", None, None)
        for tree in trees:
            tp = (tree["x"], tree["y"])
            if tp not in d or (tp in reserved and tp != pos) or (tp != pos and tp in others):
                continue
            walk_t = -(-d[tp] // tr["ms"])
            back = -(-home_d.get(tp, 999) // tr["ms"]) + 1
            cands = []
            if tr["hpw"] > 0 and free > 0:  # harvest fruit
                for j1 in range(walk_t, min(walk_t + 12, left)):
                    fr, _, _ = fruits_at(tree, j1)
                    if fr > 0:
                        cands.append((j1 + 1, min(fr, free, tr["hpw"]), "harvest"))
                        break
            if tr["chp"] > 0 and free > 0:  # chop for wood (4 points each)
                fr, sz, _ = fruits_at(tree, walk_t)
                hp_now = tree["hp"] + DH[tree["type"]] * (sz - tree["size"])
                ct = -(-hp_now // tr["chp"])
                cands.append((walk_t + ct, 4 * min(sz, free) - (0.6 * 4 * (min(4, free) - min(sz, free)) if left > 130 and sz < 4 else 0), "chop"))
            for h_turn, got, mode in cands:
                t_total = h_turn + back
                if t_total > left:
                    continue
                rate = (tr["val"] + got) / t_total
                if best is None or rate > best[0] + 1e-9:
                    best = (rate, "tree", tree, mode)
        if (adj_home and tr["carry"] == 0 and pos not in tree_cells and left > PLANT_MIN_LEFT
                and (best is None or best[0] < PLANT_RATE)):
            ftype = next((k for k in FRUIT_ORDER if inv[0][k] > 0), None)
            if ftype is not None:
                planting[tr["id"]] = ftype
                inv[0][ftype] -= 1
                cmds.append("PICK %d %s" % (tr["id"], FRUIT_NAME[ftype]))
                continue
        if best is None:
            if tr["carry"] > 0:
                best = (0, "home", None, None)
            else:
                cmds.append("WAIT")
                continue
        if best[1] == "home" or free == 0:
            if adj_home:
                cmds.append("DROP %d" % tr["id"])
            else:
                hc = nearest_home_step(pos, tr["ms"], {(o["x"], o["y"]) for o in mine if o is not tr} | taken_home)
                taken_home.add(hc)
                cmds.append("MOVE %d %d %d" % (tr["id"], hc[0], hc[1]))
            continue
        tree = best[2]
        tp = (tree["x"], tree["y"])
        reserved.add(tp)
        if pos != tp:
            cmds.append("MOVE %d %d %d" % (tr["id"], tp[0], tp[1]))
        elif best[3] == "chop":
            cmds.append("CHOP %d" % tr["id"])
        elif tree["fruits"] > 0:
            cmds.append("HARVEST %d" % tr["id"])
        else:
            cmds.append("WAIT")

    # training: best affordable design by estimated trip throughput (points per turn)
    ntr = len(mine)
    if ntr < 4 and left > 80:
        have = inv[0]
        best_d, best_r = None, 0.0
        cur = max((design_rate(t["ms"], t["cap"], t["hpw"], t["chp"]) for t in mine), default=0)
        for ms in range(1, 5):
            for cap in range(1, 6):
                for hp in range(0, 4):
                    for ch in range(0, 4):
                        if hp == 0 and ch == 0:
                            continue
                        if (ntr + ms * ms > have[0] or ntr + cap * cap > have[1] or ntr + hp * hp > have[2]
                                or ntr + ch * ch > have[4]):
                            continue
                        r = design_rate(ms, cap, hp, ch)
                        if r > best_r:
                            best_r, best_d = r, (ms, cap, hp, ch)
        if best_d and best_r > 0.3 * cur:
            cmds.append("TRAIN %d %d %d %d" % best_d)
    cmds = resolve_moves(cmds, mine)
    cmds = [c for c in cmds if c != "WAIT"]
    print(";".join(cmds) if cmds else "WAIT")
    sys.stdout.flush()
