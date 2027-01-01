#!/usr/bin/env python3
"""Standalone tkinter live 2D debug map viewer for Splatoon 2 versus nav telemetry."""

import argparse
import json
import os
import socket
import struct
import sys
import time

DEFAULT_PORT = 60055
DEFAULT_NAV_DIR = (
    r"C:\Users\Hexa\.codex\worktrees\sp2-pipeline-prewarm-20261210"
    r"\sp2recomp\v552\build\mods\local-delivery-20261221\versus-nav"
)

SKILL_MODES = {
    0: "Auto",
    1: "Easy",
    2: "Normal",
    3: "Hard",
    4: "X-Rank",
}

BOT_STATES = {
    0: "ROAM",
    1: "FIGHT",
    2: "CLIMB",
    3: "REFILL",
    4: "STUCK",
}

BG_COLOR = "#12141a"
WALK_COLOR = "#2a303c"
DROP_COLOR = "#244a54"
CLIMB_COLOR = "#b86b20"
NODE_COLOR = "#3f4756"
BAD_EDGE_COLOR = "#ef4444"

YOU_COLOR = "#22c55e"
ALPHA_COLOR = "#facc15"
BRAVO_COLOR = "#ec4899"
DEAD_COLOR = "#6b7280"
GOAL_ALPHA = "#78691e"
GOAL_BRAVO = "#70244a"
GOAL_YOU = "#195e33"

PADDING_PX = 40


def load_nav_file(path):
    """Load an SP2N binary .nav file.

    Returns (nodes, edges) where:
      - nodes: list of (x, y, z) float tuples
      - edges: list of (u, v, flags) int tuples
    """
    with open(path, "rb") as f:
        data = f.read()

    if len(data) < 12:
        raise ValueError(f"Nav file too small: {path} ({len(data)} bytes)")

    magic, node_count, edge_count = struct.unpack_from("<4sII", data, 0)
    if magic != b"SP2N":
        raise ValueError(f"Invalid nav magic {magic!r} in {path}")

    offset = 12
    nodes_end = offset + node_count * 12
    edges_end = nodes_end + edge_count * 6
    if len(data) < edges_end:
        raise ValueError(
            f"Truncated nav file {path}: expected {edges_end} bytes, got {len(data)}"
        )

    nodes = [
        struct.unpack_from("<fff", data, offset + i * 12)
        for i in range(node_count)
    ]
    edges = []
    for i in range(edge_count):
        u, v, flags, _pad = struct.unpack_from("<HHBB", data, nodes_end + i * 6)
        edges.append((u, v, flags))

    return nodes, edges


class Projector:
    """Maps world (x, z) coordinates to canvas (sx, sy) preserving aspect ratio."""

    def __init__(self, width=800, height=640, padding=PADDING_PX):
        self.width = max(1, int(width))
        self.height = max(1, int(height))
        self.padding = padding
        self.min_x = -1.0
        self.max_x = 1.0
        self.min_z = -1.0
        self.max_z = 1.0
        self.scale = 1.0
        self.offset_x = 0.0
        self.offset_y = 0.0
        self._recompute()

    def set_bounds_from_nodes(self, nodes):
        if not nodes:
            self.min_x, self.max_x = -10.0, 10.0
            self.min_z, self.max_z = -10.0, 10.0
        else:
            xs = [n[0] for n in nodes]
            zs = [n[2] for n in nodes]
            self.min_x, self.max_x = min(xs), max(xs)
            self.min_z, self.max_z = min(zs), max(zs)
            if self.max_x - self.min_x < 1e-3:
                self.min_x -= 1.0
                self.max_x += 1.0
            if self.max_z - self.min_z < 1e-3:
                self.min_z -= 1.0
                self.max_z += 1.0
        self._recompute()

    def set_viewport(self, width, height):
        self.width = max(1, int(width))
        self.height = max(1, int(height))
        self._recompute()

    def _recompute(self):
        span_x = max(self.max_x - self.min_x, 1e-3)
        span_z = max(self.max_z - self.min_z, 1e-3)
        avail_w = max(self.width - 2 * self.padding, 1)
        avail_h = max(self.height - 2 * self.padding, 1)
        self.scale = min(avail_w / span_x, avail_h / span_z)
        used_w = span_x * self.scale
        used_h = span_z * self.scale
        self.offset_x = (self.width - used_w) * 0.5
        self.offset_y = (self.height - used_h) * 0.5

    def to_screen(self, x, z):
        sx = self.offset_x + (x - self.min_x) * self.scale
        sy = self.offset_y + (z - self.min_z) * self.scale
        return sx, sy


def decode_paint_bits(pt_b64, node_count):
    """Decode base64-packed 2-bit turf owner array (0=unpainted, 1=Alpha, 2=Bravo)."""
    import base64

    if not pt_b64 or node_count <= 0:
        return []
    raw = base64.b64decode(pt_b64)
    out = []
    for i in range(node_count):
        byte_idx = i >> 2
        if byte_idx >= len(raw):
            break
        shift = (i & 3) << 1
        out.append((raw[byte_idx] >> shift) & 0x3)
    return out


def parse_packet(raw):
    """Parse a UDP JSON telemetry packet."""
    if isinstance(raw, (bytes, bytearray)):
        raw = raw.decode("utf-8", errors="replace")
    pkt = json.loads(raw)
    if not isinstance(pkt, dict):
        raise ValueError("Telemetry packet must be a JSON object")
    return pkt


def player_label(slot, team, state):
    if slot == 0:
        base = "You"
    elif team == 0:
        # Alpha team bots: A1..A3 (or slot index fallback)
        base = f"A{slot}"
    else:
        # Bravo team bots: B1..B4
        b_idx = max(1, slot - 3) if slot >= 4 else slot + 1
        base = f"B{b_idx}"

    st_name = BOT_STATES.get(state, "")
    if state in (1, 2, 3, 4) and st_name:
        return f"{base} [{st_name}]"
    return base


class NavViewerApp:
    def __init__(self, root, port, nav_dir):
        import tkinter as tk

        self.tk = tk
        self.root = root
        self.port = port
        self.nav_dir = nav_dir
        self.projector = Projector(820, 660, PADDING_PX)

        self.current_map = None
        self.nodes = []
        self.edges = []
        self.last_pkt = None
        self.last_pkt_time = 0.0

        self.root.title(f"SP2 Versus Nav Viewer (UDP :{self.port})")
        self.root.geometry("820x740")
        self.root.configure(bg=BG_COLOR)

        # Top status bar
        top_frame = tk.Frame(root, bg="#1b1e28", padx=8, pady=6)
        top_frame.pack(side=tk.TOP, fill=tk.X)

        self.status_var = tk.StringVar(
            value=f"Stage: — | 03:00 | Alpha 50.0% vs Bravo 50.0% | Specials: 0 | Skill: —"
        )
        self.status_label = tk.Label(
            top_frame,
            textvariable=self.status_var,
            bg="#1b1e28",
            fg="#e5e7eb",
            font=("Consolas", 10, "bold"),
            anchor="w",
        )
        self.status_label.pack(side=tk.TOP, fill=tk.X)

        legend_frame = tk.Frame(top_frame, bg="#1b1e28")
        legend_frame.pack(side=tk.TOP, fill=tk.X, pady=(4, 0))
        for text, color in [
            ("■ You", YOU_COLOR),
            ("■ Alpha", ALPHA_COLOR),
            ("■ Bravo", BRAVO_COLOR),
            ("━ Bad edge", BAD_EDGE_COLOR),
            ("━ Climb", CLIMB_COLOR),
            ("━ Drop", DROP_COLOR),
            ("━ Walk", WALK_COLOR),
        ]:
            tk.Label(
                legend_frame,
                text=text,
                bg="#1b1e28",
                fg=color,
                font=("Consolas", 9),
                padx=6,
            ).pack(side=tk.LEFT)

        self.canvas = tk.Canvas(
            root, bg=BG_COLOR, highlightthickness=0, bd=0
        )
        self.canvas.pack(side=tk.TOP, fill=tk.BOTH, expand=True)
        self.canvas.bind("<Configure>", self._on_resize)

        # Non-blocking UDP socket
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", self.port))
        self.sock.setblocking(False)

        self.root.protocol("WM_DELETE_WINDOW", self._on_close)
        self.root.after(50, self._poll_socket)

    def _on_close(self):
        try:
            self.sock.close()
        except OSError:
            pass
        self.root.destroy()

    def _on_resize(self, event):
        self.projector.set_viewport(event.width, event.height)
        self._draw_static()
        if self.last_pkt is not None:
            self._draw_dynamic(self.last_pkt)

    def _load_map(self, map_name):
        self.current_map = map_name
        nav_path = os.path.join(self.nav_dir, f"{map_name}.nav")
        if os.path.isfile(nav_path):
            try:
                self.nodes, self.edges = load_nav_file(nav_path)
            except Exception as exc:
                print(f"[viewer] Failed to load {nav_path}: {exc}", file=sys.stderr)
                self.nodes, self.edges = [], []
        else:
            self.nodes, self.edges = [], []
        self.projector.set_bounds_from_nodes(self.nodes)
        self._draw_static()

    def _draw_static(self):
        self.canvas.delete("static")
        if not self.nodes:
            return

        # Edges grouped by color/layer: walk, drop, climb
        walk_edges = []
        drop_edges = []
        climb_edges = []
        nlen = len(self.nodes)
        for u, v, flags in self.edges:
            if u >= nlen or v >= nlen:
                continue
            if flags == 1:
                climb_edges.append((u, v))
            elif flags == 2:
                drop_edges.append((u, v))
            else:
                walk_edges.append((u, v))

        pts = [self.projector.to_screen(x, z) for x, _y, z in self.nodes]

        for edge_list, color, width in (
            (walk_edges, WALK_COLOR, 1),
            (drop_edges, DROP_COLOR, 1),
            (climb_edges, CLIMB_COLOR, 1.5),
        ):
            for u, v in edge_list:
                x1, y1 = pts[u]
                x2, y2 = pts[v]
                self.canvas.create_line(
                    x1, y1, x2, y2, fill=color, width=width, tags="static"
                )

        r = 1.5
        for sx, sy in pts:
            self.canvas.create_oval(
                sx - r, sy - r, sx + r, sy + r,
                fill=NODE_COLOR, outline="", tags="static"
            )

    def _draw_dynamic(self, pkt):
        self.canvas.delete("dyn")

        nlen = len(self.nodes)
        pt_b64 = pkt.get("pt")
        if pt_b64 and nlen > 0:
            owners = decode_paint_bits(pt_b64, nlen)
            r_pt = 2.6
            for idx, own in enumerate(owners):
                if idx >= nlen:
                    break
                if own == 1:
                    c_pt = ALPHA_COLOR
                elif own == 2:
                    c_pt = BRAVO_COLOR
                else:
                    continue
                sx, sy = self.projector.to_screen(self.nodes[idx][0], self.nodes[idx][2])
                self.canvas.create_oval(
                    sx - r_pt, sy - r_pt, sx + r_pt, sy + r_pt,
                    fill=c_pt, outline="", tags="dyn"
                )

        bad_edges = pkt.get("be") or []
        elen = len(self.edges)
        for eidx in bad_edges:
            if 0 <= eidx < elen:
                u, v, _flags = self.edges[eidx]
                if u < nlen and v < nlen:
                    x1, y1 = self.projector.to_screen(self.nodes[u][0], self.nodes[u][2])
                    x2, y2 = self.projector.to_screen(self.nodes[v][0], self.nodes[v][2])
                    self.canvas.create_line(
                        x1, y1, x2, y2,
                        fill=BAD_EDGE_COLOR, width=2, tags="dyn"
                    )

        players = pkt.get("p") or []
        for p in players:
            slot = int(p.get("s", 0))
            team = int(p.get("t", 0))
            alive = int(p.get("a", 0))
            x = float(p.get("x", 0.0))
            z = float(p.get("z", 0.0))
            tx = float(p.get("tx", x))
            tz = float(p.get("tz", z))
            gx = float(p.get("gx", x))
            gz = float(p.get("gz", z))
            state = int(p.get("st", 0))
            ink = float(p.get("ik", 100.0))

            sx, sy = self.projector.to_screen(x, z)

            if slot == 0:
                color = YOU_COLOR
                goal_color = GOAL_YOU
            elif team == 0:
                color = ALPHA_COLOR
                goal_color = GOAL_ALPHA
            else:
                color = BRAVO_COLOR
                goal_color = GOAL_BRAVO

            if alive:
                # Goal line (thin dotted/faint)
                if abs(gx - x) > 0.05 or abs(gz - z) > 0.05:
                    gsx, gsy = self.projector.to_screen(gx, gz)
                    self.canvas.create_line(
                        sx, sy, gsx, gsy,
                        fill=goal_color, width=1, dash=(3, 4), tags="dyn"
                    )
                # Target line (solid bright)
                if abs(tx - x) > 0.05 or abs(tz - z) > 0.05:
                    tsx, tsy = self.projector.to_screen(tx, tz)
                    self.canvas.create_line(
                        sx, sy, tsx, tsy,
                        fill=color, width=1.5, tags="dyn"
                    )

                r = 6 if slot == 0 else 5
                outline = "#ffffff" if slot == 0 else "#111827"
                self.canvas.create_oval(
                    sx - r, sy - r, sx + r, sy + r,
                    fill=color, outline=outline, width=1.5, tags="dyn"
                )

                # Tiny ink bar under bot
                bw = 16
                bh = 3
                bx = sx - bw * 0.5
                by = sy + r + 3
                frac = max(0.0, min(1.0, ink / 100.0))
                self.canvas.create_rectangle(
                    bx, by, bx + bw, by + bh,
                    fill="#1f2937", outline="", tags="dyn"
                )
                if frac > 0:
                    self.canvas.create_rectangle(
                        bx, by, bx + bw * frac, by + bh,
                        fill=color, outline="", tags="dyn"
                    )

                label = player_label(slot, team, state)
                self.canvas.create_text(
                    sx, sy - r - 8,
                    text=label, fill=color, font=("Consolas", 8, "bold"), tags="dyn"
                )
            else:
                r = 5
                self.canvas.create_line(
                    sx - r, sy - r, sx + r, sy + r,
                    fill=DEAD_COLOR, width=2, tags="dyn"
                )
                self.canvas.create_line(
                    sx - r, sy + r, sx + r, sy - r,
                    fill=DEAD_COLOR, width=2, tags="dyn"
                )
                label = "You" if slot == 0 else (f"A{slot}" if team == 0 else f"B{max(1, slot - 3) if slot >= 4 else slot + 1}")
                self.canvas.create_text(
                    sx, sy - r - 8,
                    text=label, fill=DEAD_COLOR, font=("Consolas", 8), tags="dyn"
                )

    def _poll_socket(self):
        latest = None
        while True:
            try:
                data, _addr = self.sock.recvfrom(65535)
                latest = data
            except BlockingIOError:
                break
            except OSError:
                break

        if latest is not None:
            try:
                pkt = parse_packet(latest)
            except Exception as exc:
                print(f"[viewer] Bad packet: {exc}", file=sys.stderr)
            else:
                self.last_pkt = pkt
                self.last_pkt_time = time.monotonic()
                map_name = str(pkt.get("m", ""))
                if map_name and map_name != self.current_map:
                    self._load_map(map_name)
                sk = float(pkt.get("sk", 0.0))
                sm = int(pkt.get("sm", 0))
                sm_name = SKILL_MODES.get(sm, str(sm))
                nc = int(pkt.get("nc", len(self.nodes)))
                frame = int(pkt.get("f", 0))
                be_count = len(pkt.get("be") or [])
                tm = int(pkt.get("tm", 180))
                ap = float(pkt.get("ap", 50.0))
                bp = float(pkt.get("bp", 50.0))
                sp = int(pkt.get("sp", 0))
                fin = int(pkt.get("fin", 0))
                mm, ss = divmod(max(0, tm), 60)
                time_str = f"{mm:02d}:{ss:02d}" + (" [END]" if fin else "")
                self.status_var.set(
                    f"{time_str} | Alpha {ap:.1f}% vs Bravo {bp:.1f}% | Specials: {sp} | "
                    f"Stage: {map_name or '—'} | Skill: {sk:.2f} ({sm_name}) | Bad: {be_count} | F: {frame}"
                )
                self._draw_dynamic(pkt)

        self.root.after(50, self._poll_socket)


def run_self_test(nav_dir):
    import base64

    nav_path = os.path.join(nav_dir, "Fld_Pillar00.nav")
    nodes, edges = load_nav_file(nav_path)
    # Encode 4 nodes: 0=unpainted, 1=Alpha, 2=Bravo, 1=Alpha
    raw_pt = bytes([(0) | (1 << 2) | (2 << 4) | (1 << 6)])
    pt_b64 = base64.b64encode(raw_pt).decode("ascii")
    sample = (
        '{"m":"Fld_Pillar00","sk":0.67,"sm":0,"nb":1,"nc":451,"f":1234,'
        '"tm":134,"ap":48.2,"bp":51.8,"sp":4,"fin":0,'
        f'"pt":"{pt_b64}",'
        '"p":[{"s":0,"t":0,"a":1,"x":12.3,"y":4.5,"z":-67.8,'
        '"tx":0,"tz":0,"gx":0,"gz":0,"st":0,"ik":100,"d":0}],"be":[12,45]}'
    )
    pkt = parse_packet(sample)
    assert pkt["m"] == "Fld_Pillar00"
    assert len(pkt["p"]) == 1
    assert len(pkt["be"]) == 2
    assert pkt["tm"] == 134 and pkt["sp"] == 4
    owners = decode_paint_bits(pkt["pt"], 4)
    assert owners == [0, 1, 2, 1], f"unexpected owners: {owners}"

    proj = Projector(820, 660, PADDING_PX)
    proj.set_bounds_from_nodes(nodes)
    for x, _y, z in (nodes[0], nodes[-1]):
        sx, sy = proj.to_screen(x, z)
        assert 0.0 <= sx <= 820.0, f"sx out of bounds: {sx}"
        assert 0.0 <= sy <= 660.0, f"sy out of bounds: {sy}"

    print(f"SELF_TEST_OK nodes={len(nodes)} edges={len(edges)}")
    return 0


def main():
    parser = argparse.ArgumentParser(description="Live 2D debug map viewer for SP2 versus nav.")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"UDP listen port (default {DEFAULT_PORT})")
    parser.add_argument("--nav-dir", default=DEFAULT_NAV_DIR, help="Directory containing <stage>.nav files")
    parser.add_argument("--self-test", action="store_true", help="Run headless self-test and exit")
    args = parser.parse_args()

    if args.self_test:
        sys.exit(run_self_test(args.nav_dir))

    import tkinter as tk
    root = tk.Tk()
    NavViewerApp(root, args.port, args.nav_dir)
    root.mainloop()


if __name__ == "__main__":
    main()
