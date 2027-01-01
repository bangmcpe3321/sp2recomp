#!/usr/bin/env python3
"""Fast pure-PyTorch Offline 4v4 PPO Self-Play RL Trainer on baked Splatoon 2 .nav maps.

No numpy dependency (uses only Python stdlib + torch).
Exports exact little-endian SP2W binary weights matching C++ bots26 inference:
  - Architecture: 36 -> 96 (ReLU) -> 96 (ReLU) -> 8 (tanh[0..3], sigmoid[4..7])
  - Standardization: identity (mean=0.0, inv_std=1.0)
  - Size: 20 + (36+36 + 96*36+96 + 96*96+96 + 8*96+8) * 4 = 54,868 bytes
"""

import argparse
from collections import deque
import math
import os
import random
import struct
import sys
import time

import torch
import torch.nn as nn
import torch.nn.functional as F

IN_DIM = 36
H1_DIM = 96
H2_DIM = 96
OUT_DIM = 8
EXPECTED_POLICY_BYTES = 20 + (
    IN_DIM + IN_DIM
    + H1_DIM * IN_DIM + H1_DIM
    + H2_DIM * H1_DIM + H2_DIM
    + OUT_DIM * H2_DIM + OUT_DIM
) * 4  # 54,868 bytes

DEFAULT_NAV_DIR = (
    r"C:\Users\Hexa\.codex\worktrees\sp2-pipeline-prewarm-20261210"
    r"\sp2recomp\v552\build\mods\local-delivery-20261221\versus-nav"
)
DEFAULT_OUT = (
    r"C:\Users\Hexa\.codex\worktrees\sp2-pipeline-prewarm-20261210"
    r"\sp2recomp\v552\build\mods\local-delivery-20261221\imitation\rl_policy.bin"
)

TRAIN_STAGES = [
    "Fld_Pillar00",
    "Fld_Upland00",
    "Fld_Amida01",
    "Fld_Nagasaki00",
    "Fld_Tuzura00",
    "Fld_Maze01",
]
EVAL_STAGES = [
    "Fld_Court00",
    "Fld_Warehouse01",
    "Fld_Tunnel00",
    "Fld_Line00",
]

WEAPON_POOL = [
    (105.0, 320.0, False),  # short brush/sploosh
    (135.0, 290.0, False),  # short shooter
    (185.0, 260.0, False),  # mid shooter
    (240.0, 235.0, False),  # long shooter
    (350.0, 340.0, True),   # charger
]

COS45 = math.sqrt(0.5)
DIR_OFFSETS = (
    (1.0, 0.0),         # F
    (COS45, COS45),     # FR
    (0.0, 1.0),         # R
    (-COS45, COS45),    # BR
    (-1.0, 0.0),        # B
    (-COS45, -COS45),   # BL
    (0.0, -1.0),        # L
    (COS45, -COS45),    # FL
)


def clamp(v, lo, hi):
    if v < lo:
        return lo
    if v > hi:
        return hi
    return v


class NavStage:
    """Loaded SP2N stage with O(1) XZ spatial hash and fast BFS routing."""

    def __init__(self, name, path, cell_size=60.0):
        self.name = name
        self.cell_size = cell_size
        self.inv_cell = 1.0 / cell_size

        with open(path, "rb") as f:
            data = f.read()
        if len(data) < 12:
            raise ValueError(f"Nav file too small: {path}")
        magic, node_count, edge_count = struct.unpack_from("<4sII", data, 0)
        if magic != b"SP2N":
            raise ValueError(f"Bad nav magic {magic!r} in {path}")

        offset = 12
        nodes_end = offset + node_count * 12
        edges_end = nodes_end + edge_count * 6
        if len(data) < edges_end:
            raise ValueError(f"Truncated nav file: {path}")

        self.node_count = node_count
        self.nx = [0.0] * node_count
        self.ny = [0.0] * node_count
        self.nz = [0.0] * node_count
        self.grid = {}
        self.adj = [[] for _ in range(node_count)]

        unpack_node = struct.Struct("<fff").unpack_from
        for i in range(node_count):
            x, y, z = unpack_node(data, offset + i * 12)
            self.nx[i] = x
            self.ny[i] = y
            self.nz[i] = z
            key = (int(math.floor(x * self.inv_cell)), int(math.floor(z * self.inv_cell)))
            bucket = self.grid.get(key)
            if bucket is None:
                self.grid[key] = [i]
            else:
                bucket.append(i)

        unpack_edge = struct.Struct("<HHBB").unpack_from
        for i in range(edge_count):
            u, v, _flags, _pad = unpack_edge(data, nodes_end + i * 6)
            if u < node_count and v < node_count:
                self.adj[u].append(v)

        # Pick team spawns at opposite Z ends (matching Splatoon 2 layouts)
        order_z = sorted(range(node_count), key=lambda i: self.nz[i])
        k = max(4, min(16, node_count // 20))
        self.spawns = (order_z[:k], order_z[-k:])
        # Mid-map nodes for turf/engagement goals
        mid_lo = max(0, node_count // 4)
        mid_hi = min(node_count, (3 * node_count) // 4)
        self.mid_nodes = order_z[mid_lo:mid_hi] if mid_hi > mid_lo else list(range(node_count))

        # Mid-map combat-cluster spawns:
        # Alpha (team 0) near (0, *, +160..+260), Bravo (team 1) near (0, *, -160..-260)
        alpha_mid = [
            i for i in range(node_count)
            if abs(self.nx[i]) <= 220.0 and 160.0 <= self.nz[i] <= 260.0
        ]
        bravo_mid = [
            i for i in range(node_count)
            if abs(self.nx[i]) <= 220.0 and -260.0 <= self.nz[i] <= -160.0
        ]
        if len(alpha_mid) < 4:
            alpha_mid = sorted(
                range(node_count),
                key=lambda i: self.nx[i] * self.nx[i] + (self.nz[i] - 210.0) ** 2,
            )[:k]
        if len(bravo_mid) < 4:
            bravo_mid = sorted(
                range(node_count),
                key=lambda i: self.nx[i] * self.nx[i] + (self.nz[i] + 210.0) ** 2,
            )[:k]
        self.combat_spawns = (alpha_mid, bravo_mid)

        # BFS cache: (src_node, goal_node) -> (hop1, hop2)
        self._hop_cache = {}
        self._hop_cache_limit = 16384

    def nearest_node(self, x, y, z, max_xz, max_dy):
        """Return index of nearest node within max_xz and |dy| <= max_dy, or -1."""
        cs = self.inv_cell
        cx = int(math.floor(x * cs))
        cz = int(math.floor(z * cs))
        max_xz2 = max_xz * max_xz
        best_i = -1
        best_d2 = max_xz2
        grid = self.grid
        nx = self.nx
        ny = self.ny
        nz = self.nz
        for dx in (-1, 0, 1):
            gx = cx + dx
            for dz in (-1, 0, 1):
                bucket = grid.get((gx, cz + dz))
                if bucket is None:
                    continue
                for i in bucket:
                    dy = ny[i] - y
                    if dy > max_dy or dy < -max_dy:
                        continue
                    ex = nx[i] - x
                    ez = nz[i] - z
                    d2 = ex * ex + ez * ez
                    if d2 <= best_d2:
                        best_d2 = d2
                        best_i = i
        return best_i

    def has_floor(self, x, y, z, max_xz=36.0, max_dy=24.0):
        """Fast existence check for walkable floor node."""
        cs = self.inv_cell
        cx = int(math.floor(x * cs))
        cz = int(math.floor(z * cs))
        max_xz2 = max_xz * max_xz
        grid = self.grid
        nx = self.nx
        ny = self.ny
        nz = self.nz
        for dx in (-1, 0, 1):
            gx = cx + dx
            for dz in (-1, 0, 1):
                bucket = grid.get((gx, cz + dz))
                if bucket is None:
                    continue
                for i in bucket:
                    dy = ny[i] - y
                    if dy > max_dy or dy < -max_dy:
                        continue
                    ex = nx[i] - x
                    ez = nz[i] - z
                    if ex * ex + ez * ez <= max_xz2:
                        return True
        return False

    def has_los(self, ax, ay, az, bx, by, bz):
        """5 midpoint probes checking floor continuity within 46u XZ and |dy| <= 28."""
        dx = bx - ax
        dy = by - ay
        dz = bz - az
        for s in (0.167, 0.333, 0.5, 0.667, 0.833):
            if not self.has_floor(ax + dx * s, ay + dy * s, az + dz * s, 46.0, 28.0):
                return False
        return True

    def next_hops(self, src, goal, max_depth=12):
        """Lightweight cached BFS (<= max_depth steps) returning (hop1, hop2)."""
        if src == goal or src < 0 or goal < 0:
            return (goal if goal >= 0 else src, -1)
        key = (src, goal)
        cached = self._hop_cache.get(key)
        if cached is not None:
            return cached

        # Fast bounded BFS
        adj = self.adj
        q = deque([(src, 0)])
        parent = {src: -1}
        found = -1
        best_node = src
        gx, gz = self.nx[goal], self.nz[goal]
        nx, nz = self.nx, self.nz
        dx0 = gx - nx[src]
        dz0 = gz - nz[src]
        best_d2 = dx0 * dx0 + dz0 * dz0

        while q:
            u, d = q.popleft()
            if d >= max_depth:
                continue
            for v in adj[u]:
                if v in parent:
                    continue
                parent[v] = u
                if v == goal:
                    found = v
                    break
                ex = gx - nx[v]
                ez = gz - nz[v]
                d2 = ex * ex + ez * ez
                if d2 < best_d2:
                    best_d2 = d2
                    best_node = v
                q.append((v, d + 1))
            if found >= 0:
                break

        target = found if found >= 0 else best_node
        if target == src:
            res = (src, -1)
        else:
            # Walk back to find hop1 and hop2
            chain = []
            cur = target
            while cur != src and cur != -1:
                chain.append(cur)
                cur = parent[cur]
            hop1 = chain[-1]
            hop2 = chain[-2] if len(chain) >= 2 else -1
            res = (hop1, hop2)

        if len(self._hop_cache) >= self._hop_cache_limit:
            self._hop_cache.clear()
        self._hop_cache[key] = res
        return res


class Agent:
    __slots__ = (
        "team", "x", "y", "z", "yaw", "fx", "fz", "node", "goal",
        "prev_mf", "prev_mr", "hp", "ink", "speed_xz", "sp_gauge",
        "alive", "respawn_t", "fire_range", "dps", "is_charger",
        "fighting", "turf_flips", "wall_bumps", "splats", "far_shots",
        "smooth_steps", "shoot_steps", "squid_steps", "consec_squid", "total_steps",
    )

    def __init__(self, team):
        self.team = team
        self.x = self.y = self.z = 0.0
        self.yaw = 0.0
        self.fx = 0.0
        self.fz = 1.0
        self.node = 0
        self.goal = 0
        self.prev_mf = 0.0
        self.prev_mr = 0.0
        self.hp = 1000.0
        self.ink = 1.0
        self.speed_xz = 0.0
        self.sp_gauge = 0.0
        self.alive = True
        self.respawn_t = 0
        self.fire_range = 185.0
        self.dps = 260.0
        self.is_charger = False
        self.fighting = 0.0
        self.turf_flips = 0
        self.wall_bumps = 0
        self.splats = 0
        self.far_shots = 0
        self.smooth_steps = 0
        self.shoot_steps = 0
        self.squid_steps = 0
        self.consec_squid = 0
        self.total_steps = 0


class VersusArenaEnv:
    """Fast 4v4 Splatoon 2 .nav arena simulator (8 agents, 180 steps/episode)."""

    def __init__(self, stages, ep_len=180, seed=42):
        self.stages = stages
        self.ep_len = ep_len
        self.rng = random.Random(seed)
        self.stage_idx = 0
        self.stage = stages[0]
        self.mid_combat = False
        self.turf = []
        self.agents = [Agent(i // 4) for i in range(8)]
        self.step_count = 0
        self.reset()

    def _spawn_agent(self, a):
        s = self.stage
        if self.mid_combat:
            sp = self.rng.choice(s.combat_spawns[a.team])
            a.yaw = math.pi if a.team == 0 else 0.0
        else:
            sp = self.rng.choice(s.spawns[a.team])
            a.yaw = 0.0 if a.team == 0 else math.pi
        a.node = sp
        a.x = s.nx[sp] + self.rng.uniform(-14.0, 14.0)
        a.y = s.ny[sp]
        a.z = s.nz[sp] + self.rng.uniform(-14.0, 14.0)
        a.yaw += self.rng.uniform(-0.35, 0.35)
        a.fx = math.sin(a.yaw)
        a.fz = math.cos(a.yaw)
        a.goal = self._pick_goal(a)
        a.prev_mf = 0.0
        a.prev_mr = 0.0
        a.hp = 1000.0
        a.ink = 1.0
        a.speed_xz = 0.0
        a.alive = True
        a.respawn_t = 0
        a.fighting = 0.0
        a.consec_squid = 0

    def _pick_goal(self, a):
        s = self.stage
        if self.mid_combat:
            if self.rng.random() < 0.70:
                return self.rng.choice(s.combat_spawns[1 - a.team])
            return self.rng.choice(s.mid_nodes)
        # Mix mid-map objective and opponent side so bots converge and fight
        if self.rng.random() < 0.72:
            return self.rng.choice(s.mid_nodes)
        return self.rng.choice(s.spawns[1 - a.team])

    def reset(self, stage_idx=None, mid_combat=None):
        if stage_idx is None:
            self.stage_idx = (self.stage_idx + 1) % len(self.stages)
        else:
            self.stage_idx = stage_idx % len(self.stages)
        if mid_combat is None:
            self.mid_combat = self.rng.random() < 0.5
        else:
            self.mid_combat = bool(mid_combat)
        self.stage = self.stages[self.stage_idx]
        s = self.stage
        self.turf = [-1] * s.node_count
        # Seed spawn pads with friendly turf
        for team in (0, 1):
            for n in s.spawns[team]:
                self.turf[n] = team

        for a in self.agents:
            fr, dps, is_ch = self.rng.choice(WEAPON_POOL)
            a.fire_range = fr
            a.dps = dps
            a.is_charger = is_ch
            a.sp_gauge = 0.0
            a.turf_flips = 0
            a.wall_bumps = 0
            a.splats = 0
            a.far_shots = 0
            a.smooth_steps = 0
            a.shoot_steps = 0
            a.squid_steps = 0
            a.consec_squid = 0
            a.total_steps = 0
            self._spawn_agent(a)

        self.step_count = 0
        return self.get_obs()

    def _nearest_enemies_and_ally(self, idx):
        a = self.agents[idx]
        ax, ay, az = a.x, a.y, a.z
        e1_idx = -1
        e1_d2 = 1e18
        e2_idx = -1
        e2_d2 = 1e18
        ally_d2 = 1e18
        ally_fight = 0.0
        for j, b in enumerate(self.agents):
            if j == idx or not b.alive:
                continue
            dx = b.x - ax
            dy = b.y - ay
            dz = b.z - az
            d2 = dx * dx + dy * dy + dz * dz
            if b.team != a.team:
                if d2 < e1_d2:
                    e2_d2 = e1_d2
                    e2_idx = e1_idx
                    e1_d2 = d2
                    e1_idx = j
                elif d2 < e2_d2:
                    e2_d2 = d2
                    e2_idx = j
            else:
                if d2 < ally_d2:
                    ally_d2 = d2
                    ally_fight = b.fighting
        return e1_idx, e1_d2, e2_idx, e2_d2, ally_d2, ally_fight

    def get_obs(self):
        """Build exact 36 egocentric features for all 8 agents."""
        s = self.stage
        nx, ny, nz = s.nx, s.ny, s.nz
        has_floor = s.has_floor
        obs = []
        for idx, a in enumerate(self.agents):
            if not a.alive:
                obs.append([0.0] * IN_DIM)
                continue

            px, py, pz = a.x, a.y, a.z
            fx, fz = a.fx, a.fz
            rx, rz = fz, -fx  # right = (fz, -fx)

            if a.node == a.goal or a.goal < 0 or self.rng.random() < 0.015:
                a.goal = self._pick_goal(a)

            hop1, hop2 = s.next_hops(a.node, a.goal, max_depth=12)
            dx1 = nx[hop1] - px
            dy1 = ny[hop1] - py
            dz1 = nz[hop1] - pz
            dist1 = math.sqrt(dx1 * dx1 + dz1 * dz1)
            if dist1 > 1e-4:
                inv1 = 1.0 / dist1
                h1x, h1z = dx1 * inv1, dz1 * inv1
            else:
                h1x, h1z = fx, fz

            nav_fwd = h1x * fx + h1z * fz
            nav_right = h1x * rx + h1z * rz
            nav_dy = clamp(dy1 / 60.0, -1.0, 1.0)
            nav_dist = clamp(dist1 / 200.0, 0.0, 1.0)

            if hop2 >= 0:
                dx2 = nx[hop2] - nx[hop1]
                dz2 = nz[hop2] - nz[hop1]
                d2 = math.sqrt(dx2 * dx2 + dz2 * dz2)
                if d2 > 1e-4:
                    h2x, h2z = dx2 / d2, dz2 / d2
                else:
                    h2x, h2z = h1x, h1z
            else:
                h2x, h2z = h1x, h1z
            hop2_fwd = h2x * fx + h2z * fz
            hop2_right = h2x * rx + h2z * rz

            # 8-direction 360-degree local .nav clearance sensors (features 6..13)
            feat = [
                nav_fwd, nav_right, nav_dy, nav_dist,
                hop2_fwd, hop2_right,
                0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0,
                a.prev_mf, a.prev_mr,
            ]
            for k in range(8):
                cf, cr = DIR_OFFSETS[k]
                dkx = fx * cf + rx * cr
                dkz = fz * cf + rz * cr
                if has_floor(px + dkx * 55.0, py, pz + dkz * 55.0, 36.0, 24.0):
                    if has_floor(px + dkx * 95.0, py, pz + dkz * 95.0, 36.0, 24.0):
                        feat[6 + k] = 1.0
                    else:
                        feat[6 + k] = 0.5

            # Nearest enemies & ally (features 16..26)
            e1_idx, e1_d2, e2_idx, e2_d2, ally_d2, ally_fight = self._nearest_enemies_and_ally(idx)
            if e1_idx >= 0:
                e1 = self.agents[e1_idx]
                e_dist = math.sqrt(e1_d2)
                edx = e1.x - px
                edz = e1.z - pz
                exz = math.sqrt(edx * edx + edz * edz)
                if exz > 1e-4:
                    ex_u, ez_u = edx / exz, edz / exz
                else:
                    ex_u, ez_u = fx, fz
                e_los = 1.0 if (e_dist < 460.0 and s.has_los(px, py, pz, e1.x, e1.y, e1.z)) else 0.0
                e_fwd = ex_u * fx + ez_u * fz
                e_right = ex_u * rx + ez_u * rz
                e_dy = clamp((e1.y - py) / 100.0, -1.0, 1.0)
                e_spd = clamp(e1.speed_xz / 5.0, 0.0, 1.0)
                feat.extend([1.0, e_los, clamp(e_dist / 400.0, 0.0, 1.0), e_fwd, e_right, e_dy, e_spd])
            else:
                feat.extend([0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0])

            if e2_idx >= 0:
                e2 = self.agents[e2_idx]
                e2_dist = math.sqrt(e2_d2)
                dx2e = e2.x - px
                dz2e = e2.z - pz
                exz2 = math.sqrt(dx2e * dx2e + dz2e * dz2e)
                e2_fwd = ((dx2e * fx + dz2e * fz) / exz2) if exz2 > 1e-4 else 0.0
                feat.extend([clamp(e2_dist / 400.0, 0.0, 1.0), e2_fwd])
            else:
                feat.extend([1.0, 0.0])

            ally_dist = math.sqrt(ally_d2) if ally_d2 < 1e17 else 400.0
            feat.extend([clamp(ally_dist / 400.0, 0.0, 1.0), ally_fight])

            # Self state (features 27..35)
            on_friendly = 1.0 if self.turf[a.node] == a.team else 0.0
            feat.extend([
                clamp(a.hp / 1000.0, 0.0, 1.0),
                clamp(a.ink, 0.0, 1.0),
                clamp(a.speed_xz / 3.0, 0.0, 1.0),
                1.0,  # grounded
                on_friendly,
                clamp(a.fire_range / 400.0, 0.0, 1.0),
                1.0 if a.fire_range <= 140.0 else 0.0,
                1.0 if a.is_charger else 0.0,
                clamp(a.sp_gauge, 0.0, 1.0),
            ])
            obs.append(feat)
        return obs

    def step(self, cont_actions, btn_actions):
        """Step all 8 agents by 1 tick (4 game frames).

        cont_actions: list of 8 [move_fwd, move_right, yaw_delta, pitch] in [-1, 1]
        btn_actions:  list of 8 [shoot, squid, jump, sub] in {0, 1}
        Returns: (next_obs, rewards[8], dones[8], info_dict)
        """
        s = self.stage
        nx, ny, nz = s.nx, s.ny, s.nz
        turf = self.turf
        rewards = [0.0] * 8
        alive_mask = [a.alive for a in self.agents]

        # Pre-compute nearest enemies for combat consistency within the tick
        nearest_info = [self._nearest_enemies_and_ally(i) if alive_mask[i] else None for i in range(8)]

        for idx, a in enumerate(self.agents):
            if not a.alive:
                a.respawn_t -= 1
                if a.respawn_t <= 0:
                    self._spawn_agent(a)
                continue

            a.total_steps += 1
            mf, mr, yaw_d, _pitch = cont_actions[idx]
            shoot, squid, _jump, _sub = btn_actions[idx]
            mf = clamp(mf, -1.0, 1.0)
            mr = clamp(mr, -1.0, 1.0)
            yaw_d = clamp(yaw_d, -1.0, 1.0)

            # Update heading
            a.yaw += yaw_d * 0.42
            a.fx = math.sin(a.yaw)
            a.fz = math.cos(a.yaw)
            fx, fz = a.fx, a.fz
            rx, rz = fz, -fx

            # Compute hop1 before move for progress shaping
            hop1, _hop2 = s.next_hops(a.node, a.goal, max_depth=12)
            hx = nx[hop1] - a.x
            hz = nz[hop1] - a.z
            d_before = math.sqrt(hx * hx + hz * hz)

            # Real Splatoon 2 ZL vs ZR mutual exclusion
            squid_active = bool(squid)
            if squid_active:
                shoot = 0

            # Surface state & move speed
            cur_turf = turf[a.node]
            on_friendly = cur_turf == a.team
            on_enemy = cur_turf == (1 - a.team)
            if squid_active:
                a.consec_squid += 1
                a.squid_steps += 1
                if on_friendly:
                    max_spd = 7.5
                    a.ink = min(1.0, a.ink + 0.09)
                else:
                    max_spd = 2.2
                    rewards[idx] -= 0.10
                if a.consec_squid > 12 and a.ink > 0.85:
                    rewards[idx] -= 0.08
            else:
                a.consec_squid = 0
                if on_enemy:
                    max_spd = 2.0
                else:
                    max_spd = 4.6

            # Normalize move vector
            mag = math.sqrt(mf * mf + mr * mr)
            if mag > 1.0:
                mv_f, mv_r = mf / mag, mr / mag
                mv_mag = 1.0
            else:
                mv_f, mv_r = mf, mr
                mv_mag = mag

            wx = fx * mv_f + rx * mv_r
            wz = fz * mv_f + rz * mv_r
            step_dist = max_spd * mv_mag
            prop_x = a.x + wx * step_dist
            prop_z = a.z + wz * step_dist

            # Track pre-move distance to nearest enemy & fighting ally for combat/squad shaping
            e1_idx, e1_d2, _e2_idx, _e2_d2, _ally_d2, ally_fight = nearest_info[idx]
            e_dist_before = math.sqrt(e1_d2) if e1_idx >= 0 else 9999.0
            ally_fight_pos = None
            if ally_fight > 0.5:
                best_af_d2 = 1e18
                for j, b in enumerate(self.agents):
                    if j != idx and b.alive and b.team == a.team and b.fighting > 0.5:
                        dx_a = b.x - a.x
                        dz_a = b.z - a.z
                        da2 = dx_a * dx_a + dz_a * dz_a
                        if da2 < best_af_d2:
                            best_af_d2 = da2
                            ally_fight_pos = (b.x, b.z, math.sqrt(da2))

            next_node = s.nearest_node(prop_x, a.y, prop_z, 42.0, 28.0)
            wall_bump = False
            if next_node < 0:
                wall_bump = True
                a.wall_bumps += 1
                rewards[idx] -= 0.16
                a.speed_xz = 0.0
            else:
                a.x = prop_x
                a.y = ny[next_node]
                a.z = prop_z
                a.node = next_node
                a.speed_xz = step_dist
                # Progress along hop1
                hx2 = nx[hop1] - a.x
                hz2 = nz[hop1] - a.z
                d_after = math.sqrt(hx2 * hx2 + hz2 * hz2)
                if d_before > 1.0:
                    rewards[idx] += 0.12 * clamp((d_before - d_after) / 8.0, -1.0, 1.0)

            # Smooth movement bonus
            dot_mv = mv_f * a.prev_mf + mv_r * a.prev_mr
            if not wall_bump and dot_mv > 0.7 and a.speed_xz > 2.5:
                rewards[idx] += 0.05
                a.smooth_steps += 1
            a.prev_mf = mv_f
            a.prev_mr = mv_r

            # Nearest enemy checks (post-move)
            e_dist = 9999.0
            e_los = False
            aim_dot = 0.0
            if e1_idx >= 0:
                e1 = self.agents[e1_idx]
                if e1.alive:
                    ex = e1.x - a.x
                    ey = e1.y - a.y
                    ez = e1.z - a.z
                    e_dist = math.sqrt(ex * ex + ey * ey + ez * ez)
                    if e_dist < 460.0:
                        e_los = s.has_los(a.x, a.y, a.z, e1.x, e1.y, e1.z)
                        exz = math.sqrt(ex * ex + ez * ez)
                        if exz > 1e-4:
                            aim_dot = (ex * fx + ez * fz) / exz

            # Closing-in bonus when enemy is spotted outside lethal range
            if e_los and e_dist > a.fire_range and e_dist < e_dist_before - 0.5:
                rewards[idx] += 0.15

            # Penalize hiding in squid instead of fighting a winnable duel
            if squid_active and e_los and e_dist <= a.fire_range and a.ink > 0.25 and a.hp > 450.0:
                rewards[idx] -= 0.12

            a.fighting = 1.0 if (e_los and e_dist <= a.fire_range + 40.0) else 0.0

            # Squad-assist bonus when an ally is fighting and this agent closes in toward the fight
            assist_rewarded = False
            if ally_fight_pos is not None and not wall_bump:
                afx, afz, af_d_before = ally_fight_pos
                af_dx = afx - a.x
                af_dz = afz - a.z
                af_d_after = math.sqrt(af_dx * af_dx + af_dz * af_dz)
                if af_d_after < af_d_before - 0.5:
                    rewards[idx] += 0.25
                    assist_rewarded = True

            # Idle/stall penalty
            if a.speed_xz < 1.2 and not (e_los and e_dist <= a.fire_range):
                rewards[idx] -= 0.08

            # Shooting: ink drain, turf painting, combat, far-shot penalty
            if shoot and a.ink > 0.05:
                a.shoot_steps += 1
                a.ink = max(0.0, a.ink - 0.035)
                # Paint current node
                if turf[a.node] != a.team:
                    turf[a.node] = a.team
                    a.turf_flips += 1
                    a.sp_gauge = min(1.0, a.sp_gauge + 0.04)
                    rewards[idx] += 0.35
                # Paint node 65u ahead along fwd
                ahead = s.nearest_node(a.x + fx * 65.0, a.y, a.z + fz * 65.0, 42.0, 28.0)
                if ahead >= 0 and turf[ahead] != a.team:
                    turf[ahead] = a.team
                    a.turf_flips += 1
                    a.sp_gauge = min(1.0, a.sp_gauge + 0.04)
                    rewards[idx] += 0.35

                if e1_idx >= 0 and e_los:
                    if e_dist <= a.fire_range and aim_dot > 0.88:
                        e1 = self.agents[e1_idx]
                        if e1.alive:
                            e1.hp -= a.dps
                            rewards[idx] += 0.80
                            if ally_fight_pos is not None and not assist_rewarded:
                                rewards[idx] += 0.25
                                assist_rewarded = True
                            if e1.hp <= 0.0:
                                e1.alive = False
                                e1.respawn_t = 8
                                e1.hp = 0.0
                                a.splats += 1
                                rewards[idx] += 5.0
                                rewards[e1_idx] -= 2.5
                    elif e_dist > a.fire_range + 15.0:
                        a.far_shots += 1
                        rewards[idx] -= 0.14
            elif shoot and a.ink <= 0.05:
                rewards[idx] -= 0.04
            elif not squid_active and not shoot:
                # Slow kid-form ink regen when neither firing nor swimming
                a.ink = min(1.0, a.ink + 0.015)

        self.step_count += 1
        done = self.step_count >= self.ep_len
        dones = [done] * 8
        info = {}
        if done:
            total_steps = max(1, sum(a.total_steps for a in self.agents))
            info = {
                "wall_bumps": sum(a.wall_bumps for a in self.agents) / 8.0,
                "turf_flips": sum(a.turf_flips for a in self.agents) / 8.0,
                "splats": sum(a.splats for a in self.agents) / 8.0,
                "far_shots": sum(a.far_shots for a in self.agents) / 8.0,
                "smooth_pct": 100.0 * sum(a.smooth_steps for a in self.agents) / total_steps,
                "shoot_pct": 100.0 * sum(a.shoot_steps for a in self.agents) / total_steps,
                "squid_pct": 100.0 * sum(a.squid_steps for a in self.agents) / total_steps,
            }
            self.reset()
        return self.get_obs(), rewards, dones, info


class ActorCriticPolicy(nn.Module):
    """Exact 36->96->96->8 MLP matching C++ bots26 + training-only value head."""

    def __init__(self):
        super().__init__()
        self.fc1 = nn.Linear(IN_DIM, H1_DIM)
        self.fc2 = nn.Linear(H1_DIM, H2_DIM)
        self.fc3 = nn.Linear(H2_DIM, OUT_DIM)
        self.v_head = nn.Linear(H2_DIM, 1)
        self.log_std = nn.Parameter(torch.full((4,), -0.85))

        # Clean orthogonal initialization for stable PPO
        for m in (self.fc1, self.fc2):
            nn.init.orthogonal_(m.weight, gain=math.sqrt(2.0))
            nn.init.zeros_(m.bias)
        nn.init.orthogonal_(self.fc3.weight, gain=0.1)
        nn.init.zeros_(self.fc3.bias)
        nn.init.orthogonal_(self.v_head.weight, gain=1.0)
        nn.init.zeros_(self.v_head.bias)

    def forward_trunk(self, x):
        h = F.relu(self.fc1(x))
        h = F.relu(self.fc2(h))
        return h

    def forward(self, x):
        h = self.forward_trunk(x)
        return self.fc3(h), self.v_head(h).squeeze(-1)

    def act(self, x, deterministic=False):
        out, val = self.forward(x)
        mean = torch.tanh(out[:, 0:4])
        logits = out[:, 4:8]
        if deterministic:
            cont = mean
            btns = (torch.sigmoid(logits) > 0.5).float()
            return cont, btns, None, val

        std = torch.exp(self.log_std.clamp(-2.0, 0.2))
        cont_dist = torch.distributions.Normal(mean, std)
        cont_raw = cont_dist.sample()
        cont = cont_raw.clamp(-1.0, 1.0)
        logp_c = cont_dist.log_prob(cont_raw).sum(dim=-1)

        btn_dist = torch.distributions.Bernoulli(logits=logits)
        btns = btn_dist.sample()
        logp_b = btn_dist.log_prob(btns).sum(dim=-1)
        return cont, btns, (logp_c + logp_b), val, cont_raw

    def evaluate(self, x, cont_raw, btns):
        out, val = self.forward(x)
        mean = torch.tanh(out[:, 0:4])
        logits = out[:, 4:8]
        std = torch.exp(self.log_std.clamp(-2.0, 0.2))

        cont_dist = torch.distributions.Normal(mean, std)
        logp_c = cont_dist.log_prob(cont_raw).sum(dim=-1)
        ent_c = cont_dist.entropy().sum(dim=-1)

        btn_dist = torch.distributions.Bernoulli(logits=logits)
        logp_b = btn_dist.log_prob(btns).sum(dim=-1)
        ent_b = btn_dist.entropy().sum(dim=-1)
        return (logp_c + logp_b), (ent_c + ent_b), val


def export_sp2w(path, model):
    """Atomically export exact little-endian SP2W binary weights with identity standardization."""
    abs_path = os.path.abspath(path)
    parent = os.path.dirname(abs_path)
    if parent:
        os.makedirs(parent, exist_ok=True)
    with torch.no_grad():
        mean_l = [0.0] * IN_DIM
        inv_std_l = [1.0] * IN_DIM
        w1 = model.fc1.weight.cpu().contiguous().view(-1).tolist()
        b1 = model.fc1.bias.cpu().contiguous().view(-1).tolist()
        w2 = model.fc2.weight.cpu().contiguous().view(-1).tolist()
        b2 = model.fc2.bias.cpu().contiguous().view(-1).tolist()
        w3 = model.fc3.weight.cpu().contiguous().view(-1).tolist()
        b3 = model.fc3.bias.cpu().contiguous().view(-1).tolist()

    for name, arr in (("w1", w1), ("b1", b1), ("w2", w2), ("b2", b2), ("w3", w3), ("b3", b3)):
        if not all(math.isfinite(v) for v in arr):
            raise RuntimeError(f"Non-finite weight detected in {name}")

    tmp_path = f"{abs_path}.tmp.{os.getpid()}"
    try:
        with open(tmp_path, "wb") as f:
            f.write(struct.pack("<4sIIII", b"SP2W", IN_DIM, H1_DIM, H2_DIM, OUT_DIM))
            for arr in (mean_l, inv_std_l, w1, b1, w2, b2, w3, b3):
                f.write(struct.pack(f"<{len(arr)}f", *arr))
            f.flush()
            os.fsync(f.fileno())
        size = os.path.getsize(tmp_path)
        if size != EXPECTED_POLICY_BYTES:
            raise RuntimeError(f"SP2W size mismatch: expected {EXPECTED_POLICY_BYTES}, got {size}")
        os.replace(tmp_path, abs_path)
    except Exception:
        if os.path.exists(tmp_path):
            os.remove(tmp_path)
        raise
    return size


def evaluate_policy(model, stages, episodes=10, ep_len=180, seed=999):
    """Evaluate policy deterministically (50% full-map + 50% mid-combat spawns)."""
    env = VersusArenaEnv(stages, ep_len=ep_len, seed=seed)
    model.eval()
    keys = ("mean_ret", "wall_bumps", "turf_flips", "splats", "far_shots", "smooth_pct", "shoot_pct", "squid_pct")
    totals = {k: 0.0 for k in keys}
    full_totals = {k: 0.0 for k in keys}
    mid_totals = {k: 0.0 for k in keys}
    half = episodes // 2
    n_full = 0
    n_mid = 0
    with torch.no_grad():
        for ep in range(episodes):
            is_mid = ep >= half
            obs = env.reset(stage_idx=ep, mid_combat=is_mid)
            ep_ret = 0.0
            for _ in range(ep_len):
                x = torch.tensor(obs, dtype=torch.float32)
                cont, btns, _, _ = model.act(x, deterministic=True)
                obs, rews, dones, info = env.step(cont.tolist(), btns.tolist())
                ep_ret += sum(rews) / 8.0
                if dones[0]:
                    totals["mean_ret"] += ep_ret
                    bucket = mid_totals if is_mid else full_totals
                    bucket["mean_ret"] += ep_ret
                    for k in ("wall_bumps", "turf_flips", "splats", "far_shots", "smooth_pct", "shoot_pct", "squid_pct"):
                        totals[k] += info[k]
                        bucket[k] += info[k]
                    if is_mid:
                        n_mid += 1
                    else:
                        n_full += 1
                    break
    res = {k: v / episodes for k, v in totals.items()}
    res["full"] = {k: v / max(1, n_full) for k, v in full_totals.items()}
    res["mid"] = {k: v / max(1, n_mid) for k, v in mid_totals.items()}
    return res


def load_stages(nav_dir, names):
    stages = []
    for name in names:
        p = os.path.join(nav_dir, f"{name}.nav")
        if not os.path.exists(p):
            raise FileNotFoundError(f"Missing nav file: {p}")
        stages.append(NavStage(name, p))
    return stages


def main():
    parser = argparse.ArgumentParser(description="4v4 PPO Self-Play RL Trainer on .nav maps")
    parser.add_argument("--nav-dir", default=DEFAULT_NAV_DIR)
    parser.add_argument("--out", default=DEFAULT_OUT)
    parser.add_argument("--updates", type=int, default=160)
    parser.add_argument("--batch-steps", type=int, default=2048, help="Agent-steps per PPO update")
    parser.add_argument("--ppo-epochs", type=int, default=4)
    parser.add_argument("--minibatch", type=int, default=256)
    parser.add_argument("--ep-len", type=int, default=180)
    parser.add_argument("--eval-episodes", type=int, default=10)
    parser.add_argument("--seed", type=int, default=42)
    args = parser.parse_args()

    torch.manual_seed(args.seed)
    random.seed(args.seed)

    t0 = time.perf_counter()
    train_stages = load_stages(args.nav_dir, TRAIN_STAGES)
    eval_stages = load_stages(args.nav_dir, EVAL_STAGES)
    print(
        f"Loaded {len(train_stages)} train stages + {len(eval_stages)} held-out eval stages "
        f"in {time.perf_counter() - t0:.2f}s"
    )

    model = ActorCriticPolicy()
    untrained_eval = evaluate_policy(model, eval_stages, episodes=args.eval_episodes, ep_len=args.ep_len)
    print(
        f"BEFORE (untrained) | ret={untrained_eval['mean_ret']:6.2f} | "
        f"bumps={untrained_eval['wall_bumps']:5.1f} | flips={untrained_eval['turf_flips']:5.1f} | "
        f"splats={untrained_eval['splats']:4.2f} | far={untrained_eval['far_shots']:5.1f} | "
        f"smooth={untrained_eval['smooth_pct']:4.1f}% | "
        f"shoot={untrained_eval['shoot_pct']:4.1f}% | squid={untrained_eval['squid_pct']:4.1f}%"
    )

    env = VersusArenaEnv(train_stages, ep_len=args.ep_len, seed=args.seed)
    obs = env.reset()

    ticks_per_update = max(1, args.batch_steps // 8)
    gamma = 0.97
    lam = 0.95
    clip_eps = 0.2
    ent_coef = 0.01
    vf_coef = 0.5
    lr_start = 5e-4
    lr_end = 5e-5
    optimizer = torch.optim.Adam(model.parameters(), lr=lr_start, eps=1e-5)

    ep_ret_acc = [0.0] * 8
    recent_rets = deque(maxlen=40)
    recent_info = deque(maxlen=10)

    train_t0 = time.perf_counter()
    for upd in range(1, args.updates + 1):
        # Linear LR anneal
        frac = (upd - 1) / max(1, args.updates - 1)
        lr = lr_start + (lr_end - lr_start) * frac
        for pg in optimizer.param_groups:
            pg["lr"] = lr

        model.eval()
        buf_obs = []
        buf_cont_raw = []
        buf_btns = []
        buf_logp = []
        buf_val = []
        buf_rew = []
        buf_done = []

        with torch.no_grad():
            for _ in range(ticks_per_update):
                x = torch.tensor(obs, dtype=torch.float32)
                cont, btns, logp, val, cont_raw = model.act(x, deterministic=False)
                next_obs, rews, dones, info = env.step(cont.tolist(), btns.tolist())

                buf_obs.append(x)
                buf_cont_raw.append(cont_raw)
                buf_btns.append(btns)
                buf_logp.append(logp)
                buf_val.append(val)
                buf_rew.append(torch.tensor(rews, dtype=torch.float32))
                buf_done.append(torch.tensor(dones, dtype=torch.float32))

                for i in range(8):
                    ep_ret_acc[i] += rews[i]
                if dones[0]:
                    recent_rets.append(sum(ep_ret_acc) / 8.0)
                    ep_ret_acc = [0.0] * 8
                    recent_info.append(info)
                obs = next_obs

            # Bootstrap value
            _, last_val = model.forward(torch.tensor(obs, dtype=torch.float32))

        # Compute GAE across the 8 parallel agents
        T = ticks_per_update
        obs_t = torch.stack(buf_obs)         # [T, 8, 36]
        cont_t = torch.stack(buf_cont_raw)   # [T, 8, 4]
        btns_t = torch.stack(buf_btns)       # [T, 8, 4]
        logp_t = torch.stack(buf_logp)       # [T, 8]
        val_t = torch.stack(buf_val)         # [T, 8]
        rew_t = torch.stack(buf_rew)         # [T, 8]
        done_t = torch.stack(buf_done)       # [T, 8]

        adv_t = torch.zeros((T, 8), dtype=torch.float32)
        gae = torch.zeros(8, dtype=torch.float32)
        for t in range(T - 1, -1, -1):
            non_term = 1.0 - done_t[t]
            nv = last_val if t == T - 1 else val_t[t + 1]
            delta = rew_t[t] + gamma * nv * non_term - val_t[t]
            gae = delta + gamma * lam * non_term * gae
            adv_t[t] = gae
        ret_t = adv_t + val_t

        # Flatten [T*8, ...]
        f_obs = obs_t.reshape(-1, IN_DIM)
        f_cont = cont_t.reshape(-1, 4)
        f_btns = btns_t.reshape(-1, 4)
        f_logp = logp_t.reshape(-1)
        f_adv = adv_t.reshape(-1)
        f_ret = ret_t.reshape(-1)
        f_adv = (f_adv - f_adv.mean()) / (f_adv.std() + 1e-8)

        # PPO epochs
        model.train()
        n = f_obs.shape[0]
        for _ in range(args.ppo_epochs):
            perm = torch.randperm(n)
            for start in range(0, n, args.minibatch):
                idx = perm[start : start + args.minibatch]
                new_logp, ent, new_val = model.evaluate(f_obs[idx], f_cont[idx], f_btns[idx])
                ratio = torch.exp(new_logp - f_logp[idx])
                surr1 = ratio * f_adv[idx]
                surr2 = ratio.clamp(1.0 - clip_eps, 1.0 + clip_eps) * f_adv[idx]
                pg_loss = -torch.min(surr1, surr2).mean()
                vf_loss = F.mse_loss(new_val, f_ret[idx])
                loss = pg_loss + vf_coef * vf_loss - ent_coef * ent.mean()

                optimizer.zero_grad()
                loss.backward()
                nn.utils.clip_grad_norm_(model.parameters(), 0.5)
                optimizer.step()

        if upd == 1 or upd % 5 == 0 or upd == args.updates:
            mr = sum(recent_rets) / len(recent_rets) if recent_rets else 0.0
            if recent_info:
                wb = sum(d["wall_bumps"] for d in recent_info) / len(recent_info)
                tf = sum(d["turf_flips"] for d in recent_info) / len(recent_info)
                sp = sum(d["splats"] for d in recent_info) / len(recent_info)
                fs = sum(d["far_shots"] for d in recent_info) / len(recent_info)
                sm = sum(d["smooth_pct"] for d in recent_info) / len(recent_info)
                sh = sum(d["shoot_pct"] for d in recent_info) / len(recent_info)
                sq = sum(d["squid_pct"] for d in recent_info) / len(recent_info)
            else:
                wb = tf = sp = fs = sm = sh = sq = 0.0
            elapsed = time.perf_counter() - train_t0
            print(
                f"upd {upd:2d}/{args.updates} | mean_ret={mr:6.2f} | bumps={wb:5.1f} | "
                f"flips={tf:5.1f} | splats={sp:4.2f} | far={fs:5.1f} | "
                f"smooth={sm:4.1f}% | shoot={sh:4.1f}% | squid={sq:4.1f}% | {elapsed:5.1f}s",
                flush=True,
            )

    train_elapsed = time.perf_counter() - train_t0
    saved_bytes = export_sp2w(args.out, model)
    print(f"Saved SP2W policy: {args.out} ({saved_bytes} bytes) in {train_elapsed:.1f}s")

    trained_eval = evaluate_policy(model, eval_stages, episodes=args.eval_episodes, ep_len=args.ep_len)
    print(
        f"AFTER  (trained)   | ret={trained_eval['mean_ret']:6.2f} | "
        f"bumps={trained_eval['wall_bumps']:5.1f} | flips={trained_eval['turf_flips']:5.1f} | "
        f"splats={trained_eval['splats']:4.2f} | far={trained_eval['far_shots']:5.1f} | "
        f"smooth={trained_eval['smooth_pct']:4.1f}% | "
        f"shoot={trained_eval['shoot_pct']:4.1f}% | squid={trained_eval['squid_pct']:4.1f}%"
    )
    for label, key in (("  full-map (5ep) ", "full"), ("  mid-combat (5ep)", "mid")):
        b = trained_eval[key]
        print(
            f"{label}  | ret={b['mean_ret']:6.2f} | "
            f"bumps={b['wall_bumps']:5.1f} | flips={b['turf_flips']:5.1f} | "
            f"splats={b['splats']:4.2f} | far={b['far_shots']:5.1f} | "
            f"smooth={b['smooth_pct']:4.1f}% | "
            f"shoot={b['shoot_pct']:4.1f}% | squid={b['squid_pct']:4.1f}%"
        )


if __name__ == "__main__":
    main()
