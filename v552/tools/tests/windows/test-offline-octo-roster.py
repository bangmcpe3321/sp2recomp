"""Check offline Octoling balanced roster toggle, team flipping, squad assignment, UI string, and patchers."""
import argparse
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include <nx/offline_octo_roster.h>
#include <nx/offline_octo_round_ui.h>

static std::vector<std::string> g_logs;
namespace nx {
bool local_festival_enabled() { return false; }
void log(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    g_logs.emplace_back(buf);
}
}

struct FakeSlot {
    uint8_t pad0[0x10]{};
    uint32_t id = 0;
    uint8_t valid = 0;
    uint8_t pad1[0x38 - 0x15]{};
    uint32_t team = 0;
    uint32_t payload_3c = 0;
    uint8_t pad2[0x64 - 0x40]{};
    uint32_t payload_64 = 0;
    uint8_t pad3[0x1a0 - 0x68]{};
};
static_assert(sizeof(FakeSlot) == 0x1a0, "FakeSlot must be 0x1a0 bytes");

struct FakeRoster {
    uint64_t header = 0;
    uint64_t slots[10]{};
};

struct FakeSquad {
    uint8_t pad0[0x328]{};
    uint32_t team = 1;
    uint8_t pad1[0x36c - 0x32c]{};
    float pos_36c[3]{};
    uint8_t pad2[0x39c - 0x378]{};
    float pos_39c[3]{};
    uint8_t pad3[0x5bc - 0x3a8]{};
    float pos_5bc = 0.0f;
    uint8_t pad4[0x5cc - 0x5c0]{};
    float pos_5cc = 0.0f;
    uint8_t pad5[0x5dc - 0x5d0]{};
    float pos_5dc = 0.0f;
    uint8_t pad6[0x630 - 0x5e0]{};
    uint32_t route_count_630 = 0;
    uint32_t pad6b = 0;
    uint64_t route_arr_638 = 0;
    uint8_t pad7[0xe90 - 0x640]{};
    uint8_t flag_e90 = 0;
    uint8_t pad8[0x10]{};
};

struct FakePlayer {
    uint8_t pad0[0x748]{};
    float pos[3]{};
};

struct FakePlayerMgr {
    uint8_t pad0[0x660]{};
    int32_t count = 0;
    uint32_t pad1 = 0;
    uint64_t arr = 0;
};

static void reset() {
    auto& svc = nx::offline_octo_roster_service();
    svc.balanced_active.store(false, std::memory_order_release);
    svc.state = {};
    svc.next_squad_resets = false;
    svc.base_captured = false;
    svc.base_x = svc.base_y = svc.base_z = 0.0f;
    svc.floor_point_count = 0;
    for (auto& pt : svc.floor_points) pt = {};
    svc.alpha_squad_ptrs[0] = svc.alpha_squad_ptrs[1] = svc.alpha_squad_ptrs[2] = 0;
    svc.alpha_squad_ptr_count = 0;
    svc.spawn_logs_in_gen = 0;
    svc.toggle_logs = 0;
    svc.squad_logs_in_gen = 0;
    g_logs.clear();
}

static FakeRoster make_roster(std::array<FakeSlot, 10>& slots, unsigned valid_count) {
    FakeRoster roster{};
    for (unsigned i = 0; i < 10; ++i) {
        slots[i] = {};
        slots[i].id = i;
        if (i < valid_count) {
            slots[i].valid = 1;
            slots[i].team = (i == 0) ? 0u : 1u;
            slots[i].payload_3c = 0x3c00u + i;
            slots[i].payload_64 = 0x6400u + i;
        }
        roster.slots[i] = reinterpret_cast<uint64_t>(&slots[i]);
    }
    return roster;
}

int main() {
    // 1. Default OFF preserves all teams (1v7).
    reset();
    std::array<FakeSlot, 10> slots{};
    FakeRoster roster = make_roster(slots, 8);
    nx::offline_octo_roster_on_create_players(reinterpret_cast<uint64_t>(&roster));
    assert(!nx::offline_octo_roster_is_balanced_active());
    auto snap = nx::offline_octo_roster_snapshot();
    assert(!snap.balanced_enabled);
    assert(snap.valid_slots == 8 && snap.alpha_slots == 1 && snap.bravo_slots == 7 && snap.alpha_ai_target == 0);
    assert(slots[0].team == 0u);
    for (unsigned i = 1; i < 8; ++i) assert(slots[i].team == 1u);
    for (unsigned s = 0; s < 7; ++s) {
        FakeSquad sq{};
        sq.team = 1u;
        nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&sq), s);
        assert(sq.team == 1u);
    }
    snap = nx::offline_octo_roster_snapshot();
    assert(snap.squads_seen == 7 && snap.alpha_squads == 0 && snap.bravo_squads == 7);

    // 2. Null pointers are safely ignored.
    nx::offline_octo_roster_on_create_players(0);
    nx::offline_octo_roster_on_squad_team(0, 0);
    assert(nx::offline_octo_roster_snapshot().generation == 1);

    // 3. Toggle ON with 8 valid slots (1 Alpha + 7 Bravo) -> 4v4 (3 Alpha AI + 4 Bravo AI squads).
    assert(nx::offline_octo_roster_toggle() == true);
    roster = make_roster(slots, 8);
    nx::offline_octo_roster_on_create_players(reinterpret_cast<uint64_t>(&roster));
    assert(nx::offline_octo_roster_is_balanced_active());
    snap = nx::offline_octo_roster_snapshot();
    assert(snap.balanced_enabled && snap.generation == 2);
    assert(snap.valid_slots == 8 && snap.alpha_slots == 4 && snap.bravo_slots == 4 && snap.alpha_ai_target == 3);
    assert(slots[0].team == 0u);
    assert(slots[1].team == 0u && slots[2].team == 0u && slots[3].team == 0u);
    assert(slots[4].team == 1u && slots[5].team == 1u && slots[6].team == 1u && slots[7].team == 1u);
    for (unsigned s = 0; s < 7; ++s) {
        FakeSquad sq{};
        sq.team = 1u;
        nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&sq), s);
        assert(sq.team == (s < 3 ? 0u : 1u));
    }
    snap = nx::offline_octo_roster_snapshot();
    assert(snap.squads_seen == 7 && snap.alpha_squads == 3 && snap.bravo_squads == 4);

    // 4. UI formatting shows exact roster count and F2 mode.
    wchar_t out[512]{};
    nx::OfflineOctoRoundSnapshot round{};
    round.owner = 1;
    round.attempt = 1;
    round.phase = nx::OfflineOctoRoundPhase::Playing;
    assert(nx::format_offline_octo_round(out, 512, round));
    assert(std::wcsstr(out, L"Roster: 4v4 (F2:4v4 | F1:Day)") != nullptr);

    // 5. ON with 5 valid slots -> 3v2 (alpha_ai_target=2); squad counts persist until next on_squad_team.
    roster = make_roster(slots, 5);
    nx::offline_octo_roster_on_create_players(reinterpret_cast<uint64_t>(&roster));
    assert(nx::offline_octo_roster_is_balanced_active());
    snap = nx::offline_octo_roster_snapshot();
    assert(snap.valid_slots == 5 && snap.alpha_slots == 3 && snap.bravo_slots == 2 && snap.alpha_ai_target == 2);
    assert(snap.squads_seen == 7 && snap.alpha_squads == 3 && snap.bravo_squads == 4);
    for (unsigned s = 0; s < 4; ++s) {
        FakeSquad sq{};
        sq.team = 1u;
        nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&sq), s);
        assert(sq.team == (s < 3 ? 0u : 1u));
    }
    snap = nx::offline_octo_roster_snapshot();
    assert(snap.squads_seen == 4 && snap.alpha_squads == 3 && snap.bravo_squads == 1);

    // 6. Real call order: toggle ON -> 8 squads init BEFORE create_players -> create_players(7) clones slot6 -> slot7 (4v4).
    reset();
    assert(nx::offline_octo_roster_toggle() == true);
    for (unsigned s = 0; s < 8; ++s) {
        FakeSquad sq{};
        sq.team = 1u;
        nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&sq), s);
        assert(sq.team == (s < 3 ? 0u : 1u));
    }
    snap = nx::offline_octo_roster_snapshot();
    assert(snap.squads_seen == 8 && snap.alpha_squads == 3 && snap.bravo_squads == 5);
    roster = make_roster(slots, 7);
    nx::offline_octo_roster_on_create_players(reinterpret_cast<uint64_t>(&roster));
    assert(nx::offline_octo_roster_is_balanced_active());
    snap = nx::offline_octo_roster_snapshot();
    assert(snap.valid_slots == 8 && snap.alpha_slots == 4 && snap.bravo_slots == 4 && snap.alpha_ai_target == 3);
    assert(slots[7].valid == 1 && slots[7].id == 7u && slots[7].team == 1u);
    assert(slots[7].payload_3c == slots[6].payload_3c && slots[7].payload_64 == slots[6].payload_64);
    assert(slots[0].team == 0u && slots[1].team == 0u && slots[2].team == 0u && slots[3].team == 0u);
    assert(slots[4].team == 1u && slots[5].team == 1u && slots[6].team == 1u && slots[7].team == 1u);
    assert(nx::format_offline_octo_round(out, 512, round));
    assert(std::wcsstr(out, L"Roster: 4v4 (F2:4v4 | F1:Day)") != nullptr);
    assert(!g_logs.empty() && g_logs.back().find("cloned_slot7=1") != std::string::npos);
    assert(snap.squads_seen == 8 && snap.alpha_squads == 3 && snap.bravo_squads == 5);
    {
        FakeSquad sq{};
        sq.team = 1u;
        nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&sq), 0);
        assert(sq.team == 0u);
    }
    snap = nx::offline_octo_roster_snapshot();
    assert(snap.squads_seen == 1 && snap.alpha_squads == 1 && snap.bravo_squads == 0);

    // 6b. Default OFF with 7 valid slots leaves slot7 untouched (1v6).
    reset();
    roster = make_roster(slots, 7);
    nx::offline_octo_roster_on_create_players(reinterpret_cast<uint64_t>(&roster));
    assert(!nx::offline_octo_roster_is_balanced_active());
    snap = nx::offline_octo_roster_snapshot();
    assert(!snap.balanced_enabled);
    assert(snap.valid_slots == 7 && snap.alpha_slots == 1 && snap.bravo_slots == 6 && snap.alpha_ai_target == 0);
    assert(slots[7].valid == 0 && slots[7].id == 7u && slots[7].payload_3c == 0u && slots[7].payload_64 == 0u);
    assert(!g_logs.empty() && g_logs.back().find("cloned_slot7=0") != std::string::npos);

    // 7. ON with 1 or 2 valid slots -> unchanged (alpha_ai_target=0).
    assert(nx::offline_octo_roster_toggle() == true);
    for (unsigned valid : {1u, 2u}) {
        roster = make_roster(slots, valid);
        nx::offline_octo_roster_on_create_players(reinterpret_cast<uint64_t>(&roster));
        assert(!nx::offline_octo_roster_is_balanced_active());
        snap = nx::offline_octo_roster_snapshot();
        assert(snap.valid_slots == valid && snap.alpha_ai_target == 0);
        assert(snap.alpha_slots == 1 && snap.bravo_slots == (valid - 1));
    }

    // 8. Toggle back OFF -> 1vN UI label and bounded toggle logs (max 64).
    assert(nx::offline_octo_roster_toggle() == false);
    assert(nx::format_offline_octo_round(out, 512, round));
    assert(std::wcsstr(out, L"(F2:1vN | F1:Day)") != nullptr);

    reset();
    for (int i = 0; i < 80; ++i) {
        nx::offline_octo_roster_toggle();
    }
    assert(g_logs.size() == 64);

    // 9. Squad log cap per generation (max 16).
    g_logs.clear();
    roster = make_roster(slots, 8);
    nx::offline_octo_roster_on_create_players(reinterpret_cast<uint64_t>(&roster));
    assert(g_logs.size() == 1);
    for (unsigned s = 0; s < 25; ++s) {
        FakeSquad sq{};
        sq.team = 1u;
        nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&sq), s);
    }
    assert(g_logs.size() == 1 + 16);

    // 10. Alpha arena-floor spawn selection (Player[0] on high launch pad is XZ ref only),
    //     Bravo untouched, frozen ref pos, and reset on next match's on_squad_team batch.
    reset();
    assert(nx::offline_octo_roster_toggle() == true);
    // 6 arena-floor squad spawns registered via on_squad_team BEFORE on_create_players:
    // 3 near Alpha side (Z ~ 900..1050), 3 far on Bravo side (Z ~ -900..-1050), all Y = 10.0f.
    FakeSquad a0{}, a1{}, a2{}, b0{}, b1{}, b2{};
    a0.pos_36c[0] = -150.0f; a0.pos_36c[1] = 10.0f; a0.pos_36c[2] = 1000.0f;
    a1.pos_36c[0] = -210.0f; a1.pos_36c[1] = 10.0f; a1.pos_36c[2] = 980.0f;
    a2.pos_36c[0] = -120.0f; a2.pos_36c[1] = 10.0f; a2.pos_36c[2] = 950.0f;
    b0.pos_36c[0] = 150.0f;  b0.pos_36c[1] = 10.0f; b0.pos_36c[2] = -950.0f;
    b1.pos_36c[0] = 190.0f;  b1.pos_36c[1] = 10.0f; b1.pos_36c[2] = -1000.0f;
    b2.pos_36c[0] = 220.0f;  b2.pos_36c[1] = 10.0f; b2.pos_36c[2] = -1050.0f;
    // Register in scrambled order (Bravo first, Alpha second).
    nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&b0), 0);
    nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&b1), 1);
    nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&b2), 2);
    nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&a0), 3);
    nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&a1), 4);
    nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&a2), 5);
    assert(nx::offline_octo_roster_service().floor_point_count == 6u);

    // on_create_players runs AFTER on_squad_team and must NOT wipe floor_points.
    roster = make_roster(slots, 8);
    nx::offline_octo_roster_on_create_players(reinterpret_cast<uint64_t>(&roster));
    assert(nx::offline_octo_roster_is_balanced_active());
    assert(nx::offline_octo_roster_service().floor_point_count == 6u);

    // Player[0] is high on the fenced launch pad.
    FakePlayer p0{};
    p0.pos[0] = -184.7f;
    p0.pos[1] = 284.0f;
    p0.pos[2] = 1124.7f;
    uint64_t parr[1] = {reinterpret_cast<uint64_t>(&p0)};
    FakePlayerMgr pmgr{};
    pmgr.count = 1;
    pmgr.arr = reinterpret_cast<uint64_t>(parr);
    uint64_t pmgr_ptr = reinterpret_cast<uint64_t>(&pmgr);
    uint64_t pmgr_got_slot = reinterpret_cast<uint64_t>(&pmgr_ptr);
    uint64_t pmgr_got = reinterpret_cast<uint64_t>(&pmgr_got_slot);

    // Re-assign teams to match Alpha allies (a0, a1, a2) and untouched Bravo (b0).
    a0.team = 0u; a0.route_count_630 = 5u; a0.flag_e90 = 1u;
    a1.team = 0u; a1.route_count_630 = 6u; a1.flag_e90 = 1u;
    a2.team = 0u; a2.route_count_630 = 7u; a2.flag_e90 = 1u;
    b0.team = 1u; b0.route_count_630 = 9u; b0.flag_e90 = 1u;
    b0.pos_36c[0] = 1.0f; b0.pos_36c[1] = 2.0f; b0.pos_36c[2] = 3.0f;

    assert(nx::offline_octo_roster_relocate_alpha_spawn(reinterpret_cast<uint64_t>(&a0), pmgr_got));
    // Move Player[0] later; captured ref must remain frozen for this match.
    p0.pos[0] = 190.0f; p0.pos[1] = 500.0f; p0.pos[2] = -1000.0f;
    assert(nx::offline_octo_roster_relocate_alpha_spawn(reinterpret_cast<uint64_t>(&a1), pmgr_got));
    assert(nx::offline_octo_roster_relocate_alpha_spawn(reinterpret_cast<uint64_t>(&a2), pmgr_got));
    assert(!nx::offline_octo_roster_relocate_alpha_spawn(reinterpret_cast<uint64_t>(&b0), pmgr_got));

    auto check_pos = [](const FakeSquad& s, float x, float y, float z) {
        assert(s.pos_36c[0] == x && s.pos_36c[1] == y && s.pos_36c[2] == z);
        assert(s.pos_39c[0] == x && s.pos_39c[1] == y && s.pos_39c[2] == z);
        assert(s.pos_5bc == x && s.pos_5cc == y && s.pos_5dc == z);
        assert(s.route_count_630 == 0u && s.flag_e90 == 0u);
    };
    // Sorted by XZ dist^2 to (-184.7, 1124.7):
    // (-150, 1000): 34.7^2 + 124.7^2 = 16754.18
    // (-210, 980):  25.3^2 + 144.7^2 = 21578.18
    // (-120, 950):  64.7^2 + 174.7^2 = 34706.18
    check_pos(a0, -150.0f, 10.0f, 1000.0f);
    check_pos(a1, -210.0f, 10.0f, 980.0f);
    check_pos(a2, -120.0f, 10.0f, 950.0f);
    assert(b0.pos_36c[0] == 1.0f && b0.pos_36c[1] == 2.0f && b0.pos_36c[2] == 3.0f);
    assert(b0.route_count_630 == 9u && b0.flag_e90 == 1u);

    // No floor points -> returns false without overwriting squad position.
    reset();
    assert(nx::offline_octo_roster_toggle() == true);
    roster = make_roster(slots, 8);
    nx::offline_octo_roster_on_create_players(reinterpret_cast<uint64_t>(&roster));
    FakeSquad empty_sq{};
    empty_sq.team = 0u;
    empty_sq.pos_36c[0] = 42.0f; empty_sq.pos_36c[1] = 11.0f; empty_sq.pos_36c[2] = -7.0f;
    assert(!nx::offline_octo_roster_relocate_alpha_spawn(reinterpret_cast<uint64_t>(&empty_sq), pmgr_got));
    assert(empty_sq.pos_36c[0] == 42.0f && empty_sq.pos_36c[1] == 11.0f && empty_sq.pos_36c[2] == -7.0f);

    // New match's on_squad_team batch resets floor points (via next_squad_resets).
    FakeSquad n0{};
    n0.team = 0u; n0.pos_36c[0] = 15.0f; n0.pos_36c[1] = 10.0f; n0.pos_36c[2] = 25.0f;
    nx::offline_octo_roster_on_squad_team(reinterpret_cast<uint64_t>(&n0), 0);
    assert(nx::offline_octo_roster_service().floor_point_count == 1u);
    assert(nx::offline_octo_roster_relocate_alpha_spawn(reinterpret_cast<uint64_t>(&n0), pmgr_got));
    check_pos(n0, 15.0f, 10.0f, 25.0f);

    std::puts("PASS octo roster OFF/ON 4v4, 3v2, real call order, 1/2 unchanged, squad team sync, alpha spawn, UI label, and bounded logs");
    return 0;
}
'''


def wsl(path):
    path = Path(path).resolve()
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', nargs='?', type=Path,
                        default=Path(r'\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main'))
    args = parser.parse_args()
    roster_patch = load('roster_patch', ROOT / 'v552/patch_offline_octo_roster.py')
    combat_patch = load('combat_patch', ROOT / 'v552/patch_offline_octo_4v4_combat.py')

    def check_diff(before_text, after_text, allowed_fns):
        def bodies(text):
            return dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', text, re.M | re.S))
        before, after = bodies(before_text), bodies(after_text)
        assert before.keys() == after.keys()
        expected = {allowed_fns} if isinstance(allowed_fns, str) else set(allowed_fns)
        assert {name[5:] for name in before if before[name] != after[name]} == expected

    # Test code_348.cpp and code_365.cpp patchers via WSL or direct path.
    def read_gen(name):
        p = args.generated / name
        if p.exists():
            return p.read_text()
        res = subprocess.run(['wsl.exe', 'cat', f'/home/hexa/sp2port-v552/gen/main/{name}'],
                             capture_output=True, text=True, check=True)
        return res.stdout

    norm346 = read_gen('code_346.cpp').replace('\r\n', '\n')
    norm348 = read_gen('code_348.cpp').replace('\r\n', '\n')
    norm365 = read_gen('code_365.cpp').replace('\r\n', '\n')
    turf368 = (ROOT / 'v552/build/mods/local-delivery-20261221/candidate-offline-octo-turf/code_368.cpp').read_text().replace('\r\n', '\n')

    with tempfile.TemporaryDirectory(prefix='sp2-octo-roster-patch-') as tmp_patch:
        c348 = Path(tmp_patch) / 'code_348.cpp'
        c348.write_text(norm348, newline='\n')
        p348 = roster_patch.patch_code_348(c348.read_text())
        assert roster_patch.INCLUDE in p348
        assert roster_patch.CREATE_ADAPTER in p348
        assert roster_patch.patch_code_348(p348) == p348, 'code_348 patcher not idempotent'
        check_diff(norm348, p348, '010E73EC')
        for bad in (
            p348.replace(roster_patch.CREATE_ADAPTER, '', 1),
            p348.replace(roster_patch.CREATE_ADAPTER, roster_patch.CREATE_ADAPTER * 2, 1),
            p348.replace(roster_patch.CREATE_ADAPTER, roster_patch.CREATE_ADAPTER.replace('c.x[0]', 'c.x[1]'), 1),
            p348.replace(roster_patch.INCLUDE, '', 1),
            norm348.replace('ldr x0, [x8, #0x38]', 'ldr x0, [x8, #0x40]', 1),
        ):
            try:
                roster_patch.patch_code_348(bad)
            except ValueError:
                pass
            else:
                raise AssertionError('Accepted drifted/modified/partial code_348 roster patch')

        c365 = Path(tmp_patch) / 'code_365.cpp'
        c365.write_text(norm365, newline='\n')
        p365 = roster_patch.patch_code_365(c365.read_text())
        assert roster_patch.INCLUDE in p365
        assert roster_patch.SQUAD_ADAPTER in p365
        assert roster_patch.patch_code_365(p365) == p365, 'code_365 patcher not idempotent'
        check_diff(norm365, p365, '011B0A80')
        for bad in (
            p365.replace(roster_patch.SQUAD_ADAPTER, '', 1),
            p365.replace(roster_patch.SQUAD_ADAPTER, roster_patch.SQUAD_ADAPTER * 2, 1),
            p365.replace(roster_patch.SQUAD_ADAPTER, roster_patch.SQUAD_ADAPTER.replace('0xe9cull', '0xea0ull'), 1),
            p365.replace(roster_patch.INCLUDE, '', 1),
            norm365.replace('str w28, [x19, #0x328]', 'str w28, [x19, #0x32c]', 1),
        ):
            try:
                roster_patch.patch_code_365(bad)
            except ValueError:
                pass
            else:
                raise AssertionError('Accepted drifted/modified/partial code_365 roster patch')

        c346 = Path(tmp_patch) / 'code_346.cpp'
        c346.write_text(norm346, newline='\n')
        p346 = combat_patch.patch_code_346(c346.read_text())
        assert combat_patch.INCLUDE in p346
        assert combat_patch.PLAYER_GET_ADAPTER in p346
        assert combat_patch.patch_code_346(p346) == p346, 'code_346 patcher not idempotent'
        check_diff(norm346, p346, '010CF340')
        for bad in (
            p346.replace(combat_patch.PLAYER_GET_ADAPTER, '', 1),
            p346.replace(combat_patch.PLAYER_GET_ADAPTER, combat_patch.PLAYER_GET_ADAPTER * 2, 1),
            p346.replace(combat_patch.PLAYER_GET_ADAPTER, combat_patch.PLAYER_GET_ADAPTER.replace('main_010CF368', 'main_010CF318'), 1),
            p346.replace(combat_patch.INCLUDE, '', 1),
            norm346.replace('0x658ull', '0x660ull', 1) if '0x658ull' not in norm346[:norm346.index('void main_010CF340')] else norm346[:norm346.index('void main_010CF340')] + norm346[norm346.index('void main_010CF340'):].replace('0x658ull', '0x660ull', 1),
        ):
            try:
                combat_patch.patch_code_346(bad)
            except ValueError:
                pass
            else:
                raise AssertionError('Accepted drifted/modified/partial code_346 combat patch')

        c368 = Path(tmp_patch) / 'code_368.cpp'
        c368.write_text(turf368, newline='\n')
        p368 = combat_patch.patch_code_368(c368.read_text())
        assert combat_patch.INCLUDE in p368
        assert combat_patch.INIT_SPAWN_ADAPTER in p368
        assert combat_patch.RESPAWN_ADAPTER in p368
        assert combat_patch.patch_code_368(p368) == p368, 'code_368 patcher not idempotent'
        check_diff(turf368, p368, {'011CFB7C', '011D4E3C'})
        for bad in (
            p368.replace(combat_patch.INIT_SPAWN_ADAPTER, '', 1),
            p368.replace(combat_patch.RESPAWN_ADAPTER, '', 1),
            p368.replace(combat_patch.INIT_SPAWN_ADAPTER, combat_patch.INIT_SPAWN_ADAPTER.replace('c.x[19]', 'c.x[20]'), 1),
            p368.replace(combat_patch.RESPAWN_ADAPTER, combat_patch.RESPAWN_ADAPTER.replace('c.x[0]', 'c.x[1]'), 1),
            p368.replace(combat_patch.INCLUDE, '', 1),
            turf368.replace('add x20, x19, #0x36c', 'add x20, x19, #0x370', 1),
        ):
            try:
                combat_patch.patch_code_368(bad)
            except ValueError:
                pass
            else:
                raise AssertionError('Accepted drifted/modified/partial code_368 combat patch')

    subprocess.run(['powershell.exe', '-NoProfile', '-Command',
        "$p=Get-CimInstance Win32_Process | Where-Object { $_.Name -match 'sp2-v552|pipeline-native-driver' }; if($p){throw 'Game/driver active; refusing compilation'}"], check=True)
    with tempfile.TemporaryDirectory(prefix='sp2-octo-roster-') as temp:
        cpp, exe = Path(temp) / 'roster.cpp', Path(temp) / 'roster.exe'
        cpp.write_text(FIXTURE, encoding='utf-8')
        result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
            wsl(cpp), '-o', wsl(exe)], text=True, capture_output=True)
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        env = {k: v for k, v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
        subprocess.run([str(exe)], env=env, check=True)


if __name__ == '__main__':
    main()
