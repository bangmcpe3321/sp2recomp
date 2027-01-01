#!/usr/bin/env python3
"""Pure-PyTorch imitation-learning trainer for Splatoon 2 versus bots.

Reads 128-byte `<32f` demo records, applies left-right mirror augmentation,
trains a 24->64->64->8 MLP, and writes a little-endian `SP2W` weights file.
No numpy dependency.
"""

import argparse
import math
import os
import random
import struct
import sys

import torch
import torch.nn as nn
import torch.nn.functional as F

IN_DIM = 24
H1_DIM = 64
H2_DIM = 64
OUT_DIM = 8
RECORD_FLOATS = IN_DIM + OUT_DIM
RECORD_BYTES = RECORD_FLOATS * 4
EXPECTED_POLICY_BYTES = 20 + (
    IN_DIM + IN_DIM
    + H1_DIM * IN_DIM + H1_DIM
    + H2_DIM * H1_DIM + H2_DIM
    + OUT_DIM * H2_DIM + OUT_DIM
) * 4

DEFAULT_DEMOS = (
    r"C:\Users\Hexa\.codex\worktrees\sp2-pipeline-prewarm-20261210"
    r"\sp2recomp\v552\build\mods\local-delivery-20261221\imitation\human_demos.bin"
)
DEFAULT_OUT = (
    r"C:\Users\Hexa\.codex\worktrees\sp2-pipeline-prewarm-20261210"
    r"\sp2recomp\v552\build\mods\local-delivery-20261221\imitation\policy.bin"
)


class PolicyMLP(nn.Module):
    def __init__(self, dropout=0.1):
        super().__init__()
        self.fc1 = nn.Linear(IN_DIM, H1_DIM)
        self.fc2 = nn.Linear(H1_DIM, H2_DIM)
        self.fc3 = nn.Linear(H2_DIM, OUT_DIM)
        self.drop = nn.Dropout(dropout)

    def forward(self, x):
        x = self.drop(F.relu(self.fc1(x)))
        x = self.drop(F.relu(self.fc2(x)))
        return self.fc3(x)


def load_demos(path):
    """Load `<32f` records and drop any containing NaN or Inf."""
    xs = []
    ys = []
    with open(path, "rb") as f:
        data = f.read()
    count = len(data) // RECORD_BYTES
    unpack = struct.Struct("<32f").unpack_from
    for i in range(count):
        vals = unpack(data, i * RECORD_BYTES)
        if not all(math.isfinite(v) for v in vals):
            continue
        xs.append(list(vals[:IN_DIM]))
        ys.append(list(vals[IN_DIM:]))
    if not xs:
        raise RuntimeError(f"No valid 128-byte records found in {path}")
    return torch.tensor(xs, dtype=torch.float32), torch.tensor(ys, dtype=torch.float32)


def mirror_augment(x, y):
    """Double dataset via left-right mirror flip."""
    xm = x.clone()
    ym = y.clone()
    xm[:, 1] = -xm[:, 1]  # nav_right
    xm[:, 8] = -xm[:, 8]  # enemy_right
    ym[:, 1] = -ym[:, 1]  # move_right
    ym[:, 2] = -ym[:, 2]  # aim_yaw_delta
    return torch.cat([x, xm], dim=0), torch.cat([y, ym], dim=0)


def compute_loss(out, y, pos_weight):
    cont_loss = F.mse_loss(torch.tanh(out[:, 0:4]), y[:, 0:4])
    btn_loss = F.binary_cross_entropy_with_logits(
        out[:, 4:8], y[:, 4:8], pos_weight=pos_weight
    )
    return cont_loss + 0.6 * btn_loss


def compute_pos_weights(y_train):
    """Gently reweight buttons (shoot, squid, jump, sub) clamped to [0.8, 2.0]."""
    btns = y_train[:, 4:8]
    pos = btns.sum(dim=0).clamp(min=1.0)
    neg = (btns.shape[0] - btns.sum(dim=0)).clamp(min=1.0)
    return (neg / pos).clamp(min=0.8, max=2.0)


def export_policy(path, model, mean, inv_std):
    """Write exact little-endian SP2W binary format."""
    parent = os.path.dirname(os.path.abspath(path))
    if parent:
        os.makedirs(parent, exist_ok=True)
    with torch.no_grad():
        mean_l = mean.cpu().tolist()
        inv_std_l = inv_std.cpu().tolist()
        w1 = model.fc1.weight.cpu().contiguous().view(-1).tolist()
        b1 = model.fc1.bias.cpu().contiguous().view(-1).tolist()
        w2 = model.fc2.weight.cpu().contiguous().view(-1).tolist()
        b2 = model.fc2.bias.cpu().contiguous().view(-1).tolist()
        w3 = model.fc3.weight.cpu().contiguous().view(-1).tolist()
        b3 = model.fc3.bias.cpu().contiguous().view(-1).tolist()

    with open(path, "wb") as f:
        f.write(struct.pack("<4sIIII", b"SP2W", IN_DIM, H1_DIM, H2_DIM, OUT_DIM))
        for arr in (mean_l, inv_std_l, w1, b1, w2, b2, w3, b3):
            f.write(struct.pack(f"<{len(arr)}f", *arr))


def train_model(x_raw, y_raw, epochs=60, batch_size=128, seed=42):
    torch.manual_seed(seed)
    random.seed(seed)

    x_aug, y_aug = mirror_augment(x_raw, y_raw)
    y_aug[:, 0:2] = (y_aug[:, 0:2] * 2.0).clamp(-1.0, 1.0)
    mean = x_aug.mean(dim=0)
    std = x_aug.std(dim=0, unbiased=False)
    inv_std = torch.where(
        std < 0.02,
        torch.zeros_like(std),
        (1.0 / std.clamp(min=1e-6)).clamp(max=4.0),
    )
    x_norm = (x_aug - mean) * inv_std

    n = x_norm.shape[0]
    perm = torch.randperm(n)
    n_val = max(1, int(round(0.1 * n)))
    val_idx = perm[:n_val]
    tr_idx = perm[n_val:]

    x_tr, y_tr = x_norm[tr_idx], y_aug[tr_idx]
    x_val, y_val = x_norm[val_idx], y_aug[val_idx]

    pos_weight = compute_pos_weights(y_tr)
    model = PolicyMLP(dropout=0.1)
    optimizer = torch.optim.AdamW(model.parameters(), lr=2e-3, weight_decay=1e-4)
    scheduler = torch.optim.lr_scheduler.CosineAnnealingLR(optimizer, T_max=max(1, epochs))

    model.eval()
    with torch.no_grad():
        init_loss = compute_loss(model(x_val), y_val, pos_weight).item()

    val_loss = init_loss
    n_tr = x_tr.shape[0]
    for epoch in range(1, epochs + 1):
        model.train()
        order = torch.randperm(n_tr)
        for start in range(0, n_tr, batch_size):
            idx = order[start : start + batch_size]
            xb, yb = x_tr[idx], y_tr[idx]
            optimizer.zero_grad()
            loss = compute_loss(model(xb), yb, pos_weight)
            loss.backward()
            optimizer.step()
        scheduler.step()

        model.eval()
        with torch.no_grad():
            val_loss = compute_loss(model(x_val), y_val, pos_weight).item()
        if epoch == 1 or epoch % 10 == 0 or epoch == epochs:
            print(f"epoch {epoch:3d}/{epochs} val_loss={val_loss:.5f}")

    return model, mean, inv_std, init_loss, val_loss


def make_synthetic_demos(n=600, seed=123):
    rng = random.Random(seed)
    xs = []
    ys = []
    for _ in range(n):
        x = [rng.uniform(-1.0, 1.0) for _ in range(IN_DIM)]
        has_enemy = 1.0 if rng.random() > 0.35 else 0.0
        enemy_los = 1.0 if (has_enemy > 0.5 and rng.random() > 0.3) else 0.0
        x[4] = has_enemy
        x[5] = enemy_los
        move_fwd = max(-1.0, min(1.0, 0.8 * x[0]))
        move_right = max(-1.0, min(1.0, 0.8 * x[1]))
        aim_yaw = max(-1.0, min(1.0, 0.9 * x[8] if has_enemy else 0.3 * x[1]))
        aim_pitch = max(-1.0, min(1.0, 0.4 * x[9] if has_enemy else 0.0))
        btn_shoot = 1.0 if (has_enemy > 0.5 and enemy_los > 0.5) else 0.0
        btn_squid = 1.0 if (has_enemy < 0.5 and x[19] > 0.0) else 0.0
        btn_jump = 1.0 if (rng.random() < 0.08) else 0.0
        btn_sub = 1.0 if (has_enemy > 0.5 and rng.random() < 0.1) else 0.0
        xs.append(x)
        ys.append([move_fwd, move_right, aim_yaw, aim_pitch, btn_shoot, btn_squid, btn_jump, btn_sub])
    return torch.tensor(xs, dtype=torch.float32), torch.tensor(ys, dtype=torch.float32)


def run_self_test():
    x_raw, y_raw = make_synthetic_demos(600)
    model, mean, inv_std, init_loss, final_val_loss = train_model(
        x_raw, y_raw, epochs=15, batch_size=128
    )
    tmp_path = os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "_tmp_selftest_policy.bin"
    )
    try:
        export_policy(tmp_path, model, mean, inv_std)
        size = os.path.getsize(tmp_path)
    finally:
        if os.path.exists(tmp_path):
            os.remove(tmp_path)

    assert size == EXPECTED_POLICY_BYTES, f"expected {EXPECTED_POLICY_BYTES}, got {size}"
    assert final_val_loss < init_loss, (
        f"val_loss did not decrease: init={init_loss:.5f} final={final_val_loss:.5f}"
    )
    print(f"SELF_TEST_OK size={size} init_loss={init_loss:.5f} final_val_loss={final_val_loss:.5f}")


def main():
    parser = argparse.ArgumentParser(description="Train SP2W versus bot imitation policy")
    parser.add_argument("--demos", default=DEFAULT_DEMOS, help="Path to human_demos.bin")
    parser.add_argument("--out", default=DEFAULT_OUT, help="Path to output policy.bin")
    parser.add_argument("--epochs", type=int, default=60, help="Training epochs")
    parser.add_argument("--batch-size", type=int, default=128, help="Batch size")
    parser.add_argument("--self-test", action="store_true", help="Run synthetic self-test")
    args = parser.parse_args()

    if args.self_test:
        run_self_test()
        return

    x_raw, y_raw = load_demos(args.demos)
    print(f"loaded {x_raw.shape[0]} valid demos from {args.demos}")
    model, mean, inv_std, init_loss, final_val_loss = train_model(
        x_raw, y_raw, epochs=args.epochs, batch_size=args.batch_size
    )
    export_policy(args.out, model, mean, inv_std)
    size = os.path.getsize(args.out)
    print(
        f"saved {args.out} size={size} init_loss={init_loss:.5f} final_val_loss={final_val_loss:.5f}"
    )


if __name__ == "__main__":
    main()
