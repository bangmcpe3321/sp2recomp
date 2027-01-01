#pragma once
#include <nx/cpu.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>

#ifdef _WIN32
extern "C" __declspec(dllimport) short __stdcall GetAsyncKeyState(int vKey);
extern "C" void nx_versus_debug_udp_send(const char* data, int len);
#endif

// Splatoon 2 native collision raycast query ctor & raycast (code_027.cpp:2319, 2717).
void main_0014F7C0(nx::CPU& c);
void main_0014FD68(nx::CPU& c);
// Splatoon 2 native weapon set resolver: fills {MainId, SubId, SpecialId} at x0 from MainId in w1 (code_018.cpp:7377).
void main_000E90B0(nx::CPU& c);
// Splatoon 2 native table lookup *(info_mgr + 0x30) by (model_type/kind, id) (code_010.cpp:6702).
void main_0008A174(nx::CPU& c);
// Splatoon 2 native model_type -> species/gender index and Bottoms (+0xC8) lookup/default (code_017.cpp:13285, code_010.cpp:1010, 1334).
void main_000E25D8(nx::CPU& c);
void main_00084FB4(nx::CPU& c);
void main_00085424(nx::CPU& c);
// Splatoon 2 native obfuscated Special gauge (+0x11a8) & timer/state (+0x11ac) accessors (code_015.cpp).
void main_000C04E8(nx::CPU& c); // get float: x0 = player + 0x11a8 -> s0
void main_000C031C(nx::CPU& c); // set float: x0 = player + 0x11a8, s0 = val
void main_000BFEAC(nx::CPU& c); // get uint32/int32: x0 = player + 0x11ac -> w0
// Splatoon 2 native Tenta Missiles launch (code_104.cpp:5874): x0 = missile_obj.
void main_005702F8(nx::CPU& c);
// Splatoon 2 native button-held query (code_339.cpp:6794): x0 = *(player + 0xef0), x1 = mask -> w0 bit 0.
void main_0107BBC4(nx::CPU& c);

namespace nx {
void log(const char*, ...);

struct VersusReconVec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct VersusReconBotMem {
    VersusReconVec3 waypoint{};
    VersusReconVec3 last_pos{};
    VersusReconVec3 flank_wp{};
    uint32_t waypoint_frame = 0;
    uint32_t stuck_frames = 0;
    uint32_t rng = 0;
    int32_t last_target = -1;
    int32_t reaction_frames = 0;
    int32_t strafe_dir = 1;
    uint32_t strafe_flip_frame = 0;
    uint32_t sub_cd_frames = 0;
    uint32_t sub_hold_frames = 0;
    uint32_t dodge_cd_frames = 0;
    uint32_t jump_pulse_frames = 0;
    uint32_t dodge_roll_frames = 0;
    int32_t main_weapon_id = -1;
    int32_t special_id = -1;
    float special_charge = 0.0f; // 0.0..1.0 cached native Special gauge (player+0x11a8)
    int32_t cached_sp_timer = 0; // cached native Special timer/state (player+0x11ac)
    int32_t prev_sp_timer = 0;
    uint16_t special_pulse = 0u;
    uint16_t special_active_timer = 0u;
    uint16_t special_cd = 0u;
    uint16_t charger_charge_frames = 0u;
    uint16_t charger_release_frames = 0u;
    bool sp_full_logged = false;
    bool tenta_probe_logged = false;
    int32_t los_enemy = -1;
    uint32_t flank_timer = 0;
    int flank_sign = 1;
    int climb_timer = 0;
    int climb_finish_timer = 0;
    int climb_cooldown = 0;
    int climb_stall_frames = 0;
    float climb_dx = 0.0f;
    float climb_dz = 0.0f;
    float climb_start_y = 0.0f;
    float climb_last_y = 0.0f;
    float smooth_aim_x = 0.0f;
    float smooth_aim_y = 0.0f;
    float smooth_aim_z = 1.0f;
    float aim_pitch = 0.0f;
    bool has_smooth_aim = false;
    bool has_los = false;
    bool wall_ahead = false;
    bool has_waypoint = false;
    bool has_last_pos = false;
    bool active = false;
    int32_t nav_next_node = -1;
    int32_t nav_next_node2 = -1;
    int16_t nav_next_edge = -1;
    uint8_t nav_next_flags = 0u;
    uint8_t nav_next_flags2 = 0u;
    uint32_t nav_refresh_frame = 0u;
    int32_t nav_goal_node = -1;
    uint32_t nav_goal_frame = 0u;
    float ink_est = 1.0f;
    uint16_t refill_timer = 0u;
    uint16_t retreat_timer = 0u;
    uint16_t slow_frames = 0u;
    uint16_t slide_timer = 0u;
    int8_t slide_sign = 1;
    uint16_t rhythm_timer = 0u;
    bool rhythm_swim = false;
    uint16_t turn_swim_timer = 0u;
    float prev_mv_x = 0.0f;
    float prev_mv_z = 0.0f;
    float smooth_mv_x = 0.0f;
    float smooth_mv_z = 0.0f;
    bool has_smooth_mv = false;
    int prev_hp = 1000;
    uint16_t hurt_react_timer = 0u;
    uint16_t swim_strafe_timer = 0u;
    float aim_err_x = 0.0f;
    float aim_err_y = 0.0f;
    uint16_t shark_timer = 0u;
    uint16_t shark_cd = 0u;
    float last_tx = 0.0f;
    float last_tz = 0.0f;
    float prev_nn_fwd = 0.0f;
    float prev_nn_right = 0.0f;
    uint8_t last_state = 0u; // 0=ROAM, 1=FIGHT, 2=CLIMB, 3=REFILL, 4=STUCK
};

static constexpr int kVersusReconMaxNavNodes = 1024;
static constexpr int kVersusReconMaxLearnedNavNodes = 128;
static constexpr int kVersusReconMaxNavEdges = 32768;
static constexpr uint32_t kVersusReconNavHashSize = 2048u;
static constexpr float kVersusReconNavHashCellSize = 60.0f;

static constexpr uint32_t kVersusReconNNIn = 36u;
static constexpr uint32_t kVersusReconNNH1 = 96u;
static constexpr uint32_t kVersusReconNNH2 = 96u;
static constexpr uint32_t kVersusReconNNOut = 8u;
static constexpr size_t kVersusReconNNFileBytes = 54868u;

struct VersusReconNNPolicy {
    bool loaded = false;
    float mean[kVersusReconNNIn]{};
    float inv_std[kVersusReconNNIn]{};
    float W1[kVersusReconNNH1 * kVersusReconNNIn]{};
    float b1[kVersusReconNNH1]{};
    float W2[kVersusReconNNH2 * kVersusReconNNH1]{};
    float b2[kVersusReconNNH2]{};
    float W3[kVersusReconNNOut * kVersusReconNNH2]{};
    float b3[kVersusReconNNOut]{};
};

struct VersusReconBotsState {
    std::mutex mu;
    uint64_t frame = 1;
    uint32_t team[8]{};
    uint64_t player_ptrs[8]{};
    VersusReconVec3 pos[8]{};
    VersusReconVec3 prev_pos[8]{};
    VersusReconVec3 vel[8]{};
    bool has_pos[8]{};
    uint64_t seen_frame[8]{};
    uint32_t respawn_cd[8]{};
    uint64_t last_nav_sample_frame[8]{};
    int32_t prev_nav_node[8]{};
    bool spawn_valid[2] = {false, false};
    VersusReconVec3 spawn[2]{};
    VersusReconBotMem bot[8]{};
    bool active_logged = false;

    // Baked SP2N CSR nav graph (preferred) + runtime self-learning fallback (<=128 nodes).
    VersusReconVec3 nav_nodes[kVersusReconMaxNavNodes]{};
    uint64_t nav_adj[kVersusReconMaxLearnedNavNodes][2]{};
    int nav_count = 0;
    bool nav_baked = false;
    bool nav_retry_done = false;
    uint32_t nav_edge_count = 0;
    uint32_t nav_head[kVersusReconMaxNavNodes + 1]{};
    uint16_t nav_edge_to[kVersusReconMaxNavEdges]{};
    uint8_t nav_edge_flags[kVersusReconMaxNavEdges]{};
    uint8_t nav_edge_bad[kVersusReconMaxNavEdges]{};
    uint8_t nav_paint_owner[kVersusReconMaxNavNodes]{}; // 0=unpainted, 1=Alpha, 2=Bravo
    uint32_t nav_paint_frame[kVersusReconMaxNavNodes]{};
    int16_t nav_hash_head[kVersusReconNavHashSize]{};
    int16_t nav_hash_next[kVersusReconMaxNavNodes]{};
    bool nav_hash_valid = false;
    char nav_map_name[64]{};

    // Live adaptive skill & mode cycle (F10).
    int skill_mode = 0; // 0=Auto, 1=Easy, 2=Normal, 3=Hard, 4=X-Rank
    float skill = 0.50f;
    uint32_t human_deaths = 0;
    uint32_t alpha_deaths = 0;
    uint32_t bravo_deaths = 0;
    uint32_t deaths[8]{};
    int last_hp[8]{1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000};
    uint32_t human_alive_frames = 0;
    uint64_t last_status_log_frame = 0;
    uint64_t hurt_ray_frame = 0;
    uint32_t los_blocked = 0;
    uint32_t wall_avoid = 0;
    uint32_t climbs = 0;
    uint32_t specials_used = 0;
    uint32_t match_frames_left = 10800u; // 3:00 at 60 FPS
    bool match_finished = false;
    float final_alpha_pct = 50.0f;
    float final_bravo_pct = 50.0f;

    // Real-Time C++ PPO RL Policy (SP2W, 36->96->96->8).
    VersusReconNNPolicy nn{};
    uint8_t nn_mode = 0u; // 0=OFF, 1=BLEND (60% RL), 2=FULL (100% RL)
    bool nn_init_tried = false;
    float prev_human_yaw = 0.0f;
    bool has_prev_human_yaw = false;
    bool human_los = false;
    int32_t human_los_enemy = -1;
};

inline const char* versus_recon_nn_mode_name(uint8_t mode) {
    switch (mode) {
    case 1u: return "BLEND";
    case 2u: return "FULL";
    default: return "OFF";
    }
}

inline float versus_recon_wrap_angle(float a) {
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kTwoPi = 6.28318530717958647692f;
    while (a > kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

inline float versus_recon_calc_fire_range(int32_t main_id) {
    if (main_id >= 1000 && main_id < 2000) return (main_id == 1000) ? 95.0f : 110.0f;
    if (main_id == 0 || main_id == 10 || main_id == 20 || main_id == 5000) return 135.0f;
    if (main_id == 30 || main_id == 40 || main_id == 60 || main_id == 210 ||
        main_id == 3000 || main_id == 3010 || main_id == 5010 || main_id == 6000) {
        return (main_id == 3010) ? 150.0f : 185.0f;
    }
    if (main_id == 70 || main_id == 4000) return 240.0f;
    if (main_id >= 2000 && main_id < 3000) return 350.0f;
    return 185.0f;
}

inline bool versus_recon_load_nn_unlocked(VersusReconBotsState& s) {
    s.nn_init_tried = true;
    const char* path = std::getenv("NX_VERSUS_NN_WEIGHTS");
    if (!path || path[0] == '\0') return false;
    std::FILE* fp = std::fopen(path, "rb");
    if (!fp) return false;
    std::fseek(fp, 0, SEEK_END);
    const long sz = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    if (sz != static_cast<long>(kVersusReconNNFileBytes)) {
        std::fclose(fp);
        log("[sp2] versus recon bots: NN weights size mismatch (%ld != %zu): %s",
            sz, kVersusReconNNFileBytes, path);
        return false;
    }
    char magic[4]{};
    uint32_t dims[4]{};
    if (std::fread(magic, 1, 4, fp) != 4 ||
        std::memcmp(magic, "SP2W", 4) != 0 ||
        std::fread(dims, sizeof(uint32_t), 4, fp) != 4 ||
        dims[0] != kVersusReconNNIn ||
        dims[1] != kVersusReconNNH1 ||
        dims[2] != kVersusReconNNH2 ||
        dims[3] != kVersusReconNNOut) {
        std::fclose(fp);
        log("[sp2] versus recon bots: NN weights header invalid: %s", path);
        return false;
    }
    VersusReconNNPolicy tmp{};
    const bool ok =
        std::fread(tmp.mean, sizeof(float), kVersusReconNNIn, fp) == kVersusReconNNIn &&
        std::fread(tmp.inv_std, sizeof(float), kVersusReconNNIn, fp) == kVersusReconNNIn &&
        std::fread(tmp.W1, sizeof(float), kVersusReconNNH1 * kVersusReconNNIn, fp) == kVersusReconNNH1 * kVersusReconNNIn &&
        std::fread(tmp.b1, sizeof(float), kVersusReconNNH1, fp) == kVersusReconNNH1 &&
        std::fread(tmp.W2, sizeof(float), kVersusReconNNH2 * kVersusReconNNH1, fp) == kVersusReconNNH2 * kVersusReconNNH1 &&
        std::fread(tmp.b2, sizeof(float), kVersusReconNNH2, fp) == kVersusReconNNH2 &&
        std::fread(tmp.W3, sizeof(float), kVersusReconNNOut * kVersusReconNNH2, fp) == kVersusReconNNOut * kVersusReconNNH2 &&
        std::fread(tmp.b3, sizeof(float), kVersusReconNNOut, fp) == kVersusReconNNOut;
    std::fclose(fp);
    if (!ok) {
        log("[sp2] versus recon bots: NN weights read failed: %s", path);
        return false;
    }
    tmp.loaded = true;
    s.nn = tmp;
    log("[sp2] versus recon bots: NN policy loaded (%s, 36->96->96->8, %zu bytes)",
        path, kVersusReconNNFileBytes);
    return true;
}

inline void versus_recon_nn_forward(const VersusReconNNPolicy& nn,
                                    const float x[kVersusReconNNIn],
                                    float out[kVersusReconNNOut]) {
    float z0[kVersusReconNNIn];
    for (uint32_t i = 0u; i < kVersusReconNNIn; ++i) {
        const float v = (x[i] - nn.mean[i]) * nn.inv_std[i];
        z0[i] = std::isfinite(v) ? v : 0.0f;
    }
    float h1[kVersusReconNNH1];
    for (uint32_t j = 0u; j < kVersusReconNNH1; ++j) {
        float acc = nn.b1[j];
        const float* row = nn.W1 + j * kVersusReconNNIn;
        for (uint32_t i = 0u; i < kVersusReconNNIn; ++i) acc += row[i] * z0[i];
        h1[j] = (acc > 0.0f) ? acc : 0.0f;
    }
    float h2[kVersusReconNNH2];
    for (uint32_t k = 0u; k < kVersusReconNNH2; ++k) {
        float acc = nn.b2[k];
        const float* row = nn.W2 + k * kVersusReconNNH1;
        for (uint32_t j = 0u; j < kVersusReconNNH1; ++j) acc += row[j] * h1[j];
        h2[k] = (acc > 0.0f) ? acc : 0.0f;
    }
    for (uint32_t o = 0u; o < kVersusReconNNOut; ++o) {
        float acc = nn.b3[o];
        const float* row = nn.W3 + o * kVersusReconNNH2;
        for (uint32_t k = 0u; k < kVersusReconNNH2; ++k) acc += row[k] * h2[k];
        if (!std::isfinite(acc)) acc = 0.0f;
        if (o < 4u) {
            out[o] = std::tanh(acc);
        } else {
            const float z = std::clamp(acc, -20.0f, 20.0f);
            out[o] = 1.0f / (1.0f + std::exp(-z));
        }
    }
}

inline uint32_t versus_recon_nav_hash_bucket(int32_t cx, int32_t cz) {
    const uint32_t h = (static_cast<uint32_t>(cx) * 73856093u) ^
                       (static_cast<uint32_t>(cz) * 19349663u);
    return h & (kVersusReconNavHashSize - 1u);
}

inline void versus_recon_nav_build_hash_unlocked(VersusReconBotsState& s) {
    for (uint32_t i = 0u; i < kVersusReconNavHashSize; ++i) s.nav_hash_head[i] = -1;
    const float inv_cell = 1.0f / kVersusReconNavHashCellSize;
    const int n = std::clamp(s.nav_count, 0, kVersusReconMaxNavNodes);
    for (int i = 0; i < n; ++i) {
        const int32_t cx = static_cast<int32_t>(std::floor(s.nav_nodes[i].x * inv_cell));
        const int32_t cz = static_cast<int32_t>(std::floor(s.nav_nodes[i].z * inv_cell));
        const uint32_t b = versus_recon_nav_hash_bucket(cx, cz);
        s.nav_hash_next[i] = s.nav_hash_head[b];
        s.nav_hash_head[b] = static_cast<int16_t>(i);
    }
    s.nav_hash_valid = (n > 0);
}

inline bool versus_recon_nav_has_floor_unlocked(
    const VersusReconBotsState& s, float x, float y, float z,
    float max_xz = 36.0f, float max_dy = 24.0f, float max_dy_down = -1.0f) {
    if (!s.nav_hash_valid || s.nav_count <= 0) return false;
    const float down_lim = (max_dy_down >= 0.0f) ? max_dy_down : max_dy;
    const float inv_cell = 1.0f / kVersusReconNavHashCellSize;
    const int32_t cx = static_cast<int32_t>(std::floor(x * inv_cell));
    const int32_t cz = static_cast<int32_t>(std::floor(z * inv_cell));
    const float max_xz2 = max_xz * max_xz;
    for (int32_t dx = -1; dx <= 1; ++dx) {
        for (int32_t dz = -1; dz <= 1; ++dz) {
            const uint32_t b = versus_recon_nav_hash_bucket(cx + dx, cz + dz);
            for (int idx = s.nav_hash_head[b]; idx >= 0; idx = s.nav_hash_next[idx]) {
                const float dy = s.nav_nodes[idx].y - y;
                if (dy > max_dy || dy < -down_lim) continue;
                const float ex = s.nav_nodes[idx].x - x;
                const float ez = s.nav_nodes[idx].z - z;
                if (ex * ex + ez * ez <= max_xz2) return true;
            }
        }
    }
    return false;
}

inline void versus_recon_build_nn_features(
    const VersusReconBotsState& s,
    const VersusReconVec3& pos, const VersusReconVec3& vel, int hp, float ink_est, bool grounded,
    float aim_hx, float aim_hz, int32_t main_id, float sp_gauge,
    bool has_nav_hop, const VersusReconVec3& nav_hop_pos,
    bool has_nav_hop2, const VersusReconVec3& nav_hop2_pos,
    float prev_nn_fwd, float prev_nn_right,
    bool on_friendly_turf,
    bool has_e1, bool e1_los, const VersusReconVec3& e1_pos, const VersusReconVec3& e1_vel,
    bool has_e2, const VersusReconVec3& e2_pos,
    bool has_ally, const VersusReconVec3& ally_pos, bool ally_fight,
    float fire_range, float x[kVersusReconNNIn]) {
    // Exact 36-feature schema matching v552/tools/train_versus_rl.py bit-for-bit.
    float fx = aim_hx, fz = aim_hz;
    const float flen = std::sqrt(fx * fx + fz * fz);
    if (flen > 1e-4f) {
        fx /= flen;
        fz /= flen;
    } else {
        fx = 0.0f;
        fz = 1.0f;
    }
    const float rx = fz;
    const float rz = -fx;

    // Features 0..3: hop1 egocentric direction, dy, dist
    float h1x = fx, h1z = fz, nav_dy = 0.0f, nav_dist = 0.0f;
    if (has_nav_hop) {
        const float dx1 = nav_hop_pos.x - pos.x;
        nav_dy = nav_hop_pos.y - pos.y;
        const float dz1 = nav_hop_pos.z - pos.z;
        nav_dist = std::sqrt(dx1 * dx1 + dz1 * dz1);
        if (nav_dist > 1e-4f) {
            const float inv1 = 1.0f / nav_dist;
            h1x = dx1 * inv1;
            h1z = dz1 * inv1;
        }
    }
    x[0] = h1x * fx + h1z * fz;
    x[1] = h1x * rx + h1z * rz;
    x[2] = std::clamp(nav_dy / 60.0f, -1.0f, 1.0f);
    x[3] = std::clamp(nav_dist / 200.0f, 0.0f, 1.0f);

    // Features 4..5: hop2 egocentric direction relative to hop1
    float h2x = h1x, h2z = h1z;
    if (has_nav_hop && has_nav_hop2) {
        const float dx2 = nav_hop2_pos.x - nav_hop_pos.x;
        const float dz2 = nav_hop2_pos.z - nav_hop_pos.z;
        const float d2 = std::sqrt(dx2 * dx2 + dz2 * dz2);
        if (d2 > 1e-4f) {
            h2x = dx2 / d2;
            h2z = dz2 / d2;
        }
    }
    x[4] = h2x * fx + h2z * fz;
    x[5] = h2x * rx + h2z * rz;

    // Features 6..13: 8-direction 360-degree local .nav clearance sensors (55u / 95u, 36u XZ, dy in [-140u, +24u])
    constexpr float kCos45 = 0.7071067811865475f;
    static constexpr float kDirOffsets[8][2] = {
        { 1.0f,    0.0f},    // F
        { kCos45,  kCos45},  // FR
        { 0.0f,    1.0f},    // R
        {-kCos45,  kCos45},  // BR
        {-1.0f,    0.0f},    // B
        {-kCos45, -kCos45},  // BL
        { 0.0f,   -1.0f},    // L
        { kCos45, -kCos45},  // FL
    };
    for (int k = 0; k < 8; ++k) {
        const float cf = kDirOffsets[k][0];
        const float cr = kDirOffsets[k][1];
        const float dkx = fx * cf + rx * cr;
        const float dkz = fz * cf + rz * cr;
        float clr = 0.0f;
        if (versus_recon_nav_has_floor_unlocked(s, pos.x + dkx * 55.0f, pos.y, pos.z + dkz * 55.0f, 36.0f, 24.0f, 140.0f)) {
            clr = versus_recon_nav_has_floor_unlocked(s, pos.x + dkx * 95.0f, pos.y, pos.z + dkz * 95.0f, 36.0f, 24.0f, 140.0f)
                ? 1.0f : 0.5f;
        }
        x[6 + k] = clr;
    }

    // Features 14..15: previous NN move command
    x[14] = std::clamp(prev_nn_fwd, -1.0f, 1.0f);
    x[15] = std::clamp(prev_nn_right, -1.0f, 1.0f);

    // Features 16..22: nearest enemy e1
    if (has_e1) {
        const float edx = e1_pos.x - pos.x;
        const float edy = e1_pos.y - pos.y;
        const float edz = e1_pos.z - pos.z;
        const float e_dist = std::sqrt(edx * edx + edy * edy + edz * edz);
        const float exz = std::sqrt(edx * edx + edz * edz);
        const float ex_u = (exz > 1e-4f) ? (edx / exz) : fx;
        const float ez_u = (exz > 1e-4f) ? (edz / exz) : fz;
        const float e_spd = std::sqrt(e1_vel.x * e1_vel.x + e1_vel.z * e1_vel.z);
        x[16] = 1.0f;
        x[17] = e1_los ? 1.0f : 0.0f;
        x[18] = std::clamp(e_dist / 400.0f, 0.0f, 1.0f);
        x[19] = ex_u * fx + ez_u * fz;
        x[20] = ex_u * rx + ez_u * rz;
        x[21] = std::clamp(edy / 100.0f, -1.0f, 1.0f);
        x[22] = std::clamp(e_spd / 5.0f, 0.0f, 1.0f);
    } else {
        x[16] = 0.0f; x[17] = 0.0f; x[18] = 1.0f;
        x[19] = 0.0f; x[20] = 0.0f; x[21] = 0.0f; x[22] = 0.0f;
    }

    // Features 23..24: second nearest enemy e2
    if (has_e2) {
        const float dx2e = e2_pos.x - pos.x;
        const float dy2e = e2_pos.y - pos.y;
        const float dz2e = e2_pos.z - pos.z;
        const float e2_dist = std::sqrt(dx2e * dx2e + dy2e * dy2e + dz2e * dz2e);
        const float exz2 = std::sqrt(dx2e * dx2e + dz2e * dz2e);
        const float e2_fwd = (exz2 > 1e-4f) ? ((dx2e * fx + dz2e * fz) / exz2) : 0.0f;
        x[23] = std::clamp(e2_dist / 400.0f, 0.0f, 1.0f);
        x[24] = e2_fwd;
    } else {
        x[23] = 1.0f;
        x[24] = 0.0f;
    }

    // Features 25..26: nearest ally
    float ally_dist = 400.0f;
    if (has_ally) {
        const float adx = ally_pos.x - pos.x;
        const float ady = ally_pos.y - pos.y;
        const float adz = ally_pos.z - pos.z;
        ally_dist = std::sqrt(adx * adx + ady * ady + adz * adz);
    }
    x[25] = std::clamp(ally_dist / 400.0f, 0.0f, 1.0f);
    x[26] = (has_ally && ally_fight) ? 1.0f : 0.0f;

    // Features 27..35: self state
    const float spd_xz = std::sqrt(vel.x * vel.x + vel.z * vel.z);
    const bool is_short = (fire_range <= 140.0f);
    const bool is_charger = (main_id >= 2000 && main_id < 3000);
    x[27] = std::clamp(static_cast<float>(hp) / 1000.0f, 0.0f, 1.0f);
    x[28] = std::clamp(ink_est, 0.0f, 1.0f);
    x[29] = std::clamp(spd_xz / 3.0f, 0.0f, 1.0f);
    x[30] = grounded ? 1.0f : 0.0f;
    x[31] = on_friendly_turf ? 1.0f : 0.0f;
    x[32] = std::clamp(fire_range / 400.0f, 0.0f, 1.0f);
    x[33] = is_short ? 1.0f : 0.0f;
    x[34] = is_charger ? 1.0f : 0.0f;
    x[35] = std::clamp(sp_gauge, 0.0f, 1.0f);

    for (uint32_t i = 0u; i < kVersusReconNNIn; ++i) {
        if (!std::isfinite(x[i])) x[i] = 0.0f;
    }
}

inline const char* versus_recon_mode_name(int mode) {
    switch (mode) {
    case 0: return "Auto";
    case 1: return "Easy";
    case 2: return "Normal";
    case 3: return "Hard";
    case 4: return "X-Rank";
    default: return "Auto";
    }
}

inline float versus_recon_effective_skill_unlocked(const VersusReconBotsState& s) {
    switch (s.skill_mode) {
    case 1: return 0.20f;
    case 2: return 0.50f;
    case 3: return 0.78f;
    case 4: return 0.95f;
    default: return std::clamp(s.skill, 0.10f, 0.95f);
    }
}

inline bool versus_recon_bots_enabled() {
    static const bool enabled = []() {
        const char* v = std::getenv("NX_VERSUS_RECON_BOTS");
        return v && std::strcmp(v, "1") == 0;
    }();
    return enabled;
}

inline uint64_t versus_recon_global(uint64_t offset) {
    const uint64_t slot = ld<uint64_t>(NX_BASE + offset);
    return slot ? ld<uint64_t>(slot) : 0ull;
}

inline uint32_t versus_recon_current_mode() {
    const uint64_t app = versus_recon_global(0x2cfeea0ull);
    if (!app) return 0xffffffffu;
    const int32_t idx = ld<int32_t>(app + 0x340ull);
    if (idx < 0 || idx >= 256) return 0xffffffffu;
    const uint64_t mode_mgr = versus_recon_global(0x2cff950ull);
    if (!mode_mgr) return 0xffffffffu;
    return ld<uint32_t>(mode_mgr + 0x70ull + static_cast<uint64_t>(idx) * 4ull);
}

inline bool versus_recon_is_walkthrough() {
    if (!versus_recon_bots_enabled()) return false;
    return versus_recon_current_mode() == 7u;
}

inline VersusReconBotsState& versus_recon_bots_state() {
    static VersusReconBotsState state;
    return state;
}

inline void versus_recon_cycle_nn_mode() {
    auto& st_ = versus_recon_bots_state();
    uint8_t new_mode = 0u;
    bool loaded = false;
    {
        std::lock_guard<std::mutex> lock(st_.mu);
        loaded = versus_recon_load_nn_unlocked(st_);
        if (!loaded) loaded = st_.nn.loaded;
        st_.nn_mode = static_cast<uint8_t>((st_.nn_mode + 1u) % 3u);
        new_mode = st_.nn_mode;
    }
    log("[sp2] versus recon bots: F8 NN mode -> %s (loaded=%d)",
        versus_recon_nn_mode_name(new_mode), loaded ? 1 : 0);
}

inline float versus_recon_dist3(const VersusReconVec3& a, const VersusReconVec3& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline float versus_recon_frand(uint32_t& rng) {
    rng = rng * 1664525u + 1013904223u;
    const float u = static_cast<float>((rng >> 8) & 0x00ffffffu) / static_cast<float>(0x01000000u);
    return u * 2.0f - 1.0f;
}

inline void versus_recon_write_utf16_name(uint64_t player_info_ptr, const char* ascii_name) {
    // Verified from code_327.cpp:9940 -> main_01727DE8 (code_479.cpp:7778 ldrh): PlayerInfo+0x16 is UTF-16LE[11].
    constexpr size_t kMaxChars = 10;
    for (size_t i = 0; i < 11; ++i) {
        st<uint16_t>(player_info_ptr + 0x16ull + i * 2ull, 0u);
    }
    for (size_t i = 0; i < kMaxChars && ascii_name[i] != '\0'; ++i) {
        st<uint16_t>(player_info_ptr + 0x16ull + i * 2ull,
                     static_cast<uint16_t>(static_cast<unsigned char>(ascii_name[i])));
    }
}

// Verified Rival AI pitch formula (code_362.cpp:11740): maps vertical aim angle to stick/input pitch in [-1, 1].
inline float versus_recon_rival_pitch(float dy, float hlen) {
    return std::clamp(0.50036f * std::atan2(dy, hlen) - 0.06978f, -1.0f, 1.0f);
}

inline int versus_recon_read_hp(uint64_t player_ptr) {
    const uint64_t dmg_obj = player_ptr ? ld<uint64_t>(player_ptr + 0x1000ull) : 0ull;
    const uint32_t dmg = (dmg_obj >= 0x10000ull) ? ld<uint32_t>(dmg_obj + 0x30ull) : 0u;
    return (dmg < 1000u) ? static_cast<int>(1000u - dmg) : 0;
}

// Verified from code_345.cpp:6495-6501 (main_010C3988): returns true when player special state is non-zero
// (active/engaged special, NOT idle gauge-full). Kept as fallback check alongside earned special_charge.
inline bool versus_recon_is_special_ready(uint64_t player) {
    if (player < 0x10000ull) return false;
    const uint64_t p_f80 = ld<uint64_t>(player + 0xf80ull);
    if (p_f80 < 0x10000ull) return false;
    const uint64_t p_290 = ld<uint64_t>(p_f80 + 0x290ull);
    if (p_290 < 0x10000ull) return false;
    const uint64_t p_obj = ld<uint64_t>(p_290);
    if (p_obj < 0x10000ull) return false;
    return ld<uint32_t>(p_obj + 0x30ull) != 0u;
}

inline float versus_recon_get_special_gauge(nx::CPU& c, uint64_t player) {
    if (player < 0x10000ull) return 0.0f;
    const nx::CPU saved = c;
    c.x[0] = player + 0x11a8ull;
    main_000C04E8(c);
    const float val = c.v[0].f32[0];
    c = saved;
    return std::isfinite(val) ? val : 0.0f;
}

inline void versus_recon_set_special_gauge(nx::CPU& c, uint64_t player, float val) {
    if (player < 0x10000ull) return;
    val = std::clamp(val, 0.0f, 1.0f);
    const nx::CPU saved = c;
    c.x[0] = player + 0x11a8ull;
    c.v[0] = nx::vzero();
    c.v[0].f32[0] = val;
    main_000C031C(c);
    c = saved;
}

inline int32_t versus_recon_get_special_timer(nx::CPU& c, uint64_t player) {
    if (player < 0x10000ull) return 0;
    const nx::CPU saved = c;
    c.x[0] = player + 0x11acull;
    main_000BFEAC(c);
    const int32_t val = static_cast<int32_t>(static_cast<uint32_t>(c.x[0]));
    c = saved;
    return val;
}

inline void versus_recon_count_turf_unlocked(const VersusReconBotsState& s,
                                             uint32_t& out_a, uint32_t& out_b) {
    out_a = 0u;
    out_b = 0u;
    const int n = std::clamp(s.nav_count, 0, kVersusReconMaxNavNodes);
    for (int i = 0; i < n; ++i) {
        const uint8_t own = s.nav_paint_owner[i];
        if (own == 1u) ++out_a;
        else if (own == 2u) ++out_b;
    }
}

inline void versus_recon_compute_turf_pct_unlocked(const VersusReconBotsState& s,
                                                    float& out_alpha, float& out_bravo) {
    if (s.match_finished) {
        out_alpha = s.final_alpha_pct;
        out_bravo = s.final_bravo_pct;
        return;
    }
    uint32_t a = 0u, b = 0u;
    versus_recon_count_turf_unlocked(s, a, b);
    if (a + b == 0u) {
        out_alpha = 50.0f;
        out_bravo = 50.0f;
    } else {
        out_alpha = 100.0f * static_cast<float>(a) / static_cast<float>(a + b);
        out_bravo = 100.0f - out_alpha;
    }
}

inline void versus_recon_reset_match() {
    auto& st_ = versus_recon_bots_state();
    {
        std::lock_guard<std::mutex> lock(st_.mu);
        st_.match_frames_left = 10800u;
        st_.match_finished = false;
        st_.final_alpha_pct = 50.0f;
        st_.final_bravo_pct = 50.0f;
        st_.alpha_deaths = 0u;
        st_.bravo_deaths = 0u;
        st_.human_deaths = 0u;
        st_.specials_used = 0u;
        std::memset(st_.deaths, 0, sizeof(st_.deaths));
        std::memset(st_.nav_paint_owner, 0, sizeof(st_.nav_paint_owner));
        std::memset(st_.nav_paint_frame, 0, sizeof(st_.nav_paint_frame));
        for (int i = 0; i < 8; ++i) {
            st_.bot[i].special_charge = 0.0f;
            st_.bot[i].cached_sp_timer = 0;
            st_.bot[i].prev_sp_timer = 0;
            st_.bot[i].special_pulse = 0u;
            st_.bot[i].special_active_timer = 0u;
            st_.bot[i].tenta_probe_logged = false;
            st_.bot[i].special_cd = 0u;
            st_.bot[i].charger_charge_frames = 0u;
            st_.bot[i].charger_release_frames = 0u;
            st_.bot[i].has_smooth_mv = false;
            st_.bot[i].prev_nn_fwd = 0.0f;
            st_.bot[i].prev_nn_right = 0.0f;
            st_.bot[i].sp_full_logged = false;
        }
    }
    log("[sp2] versus recon bots: F9 rematch started (3:00 Turf War)");
}

inline void versus_recon_nav_connect(VersusReconBotsState& s, int a, int b) {
    if (s.nav_baked) return;
    if (a < 0 || b < 0 || a == b || a >= s.nav_count || b >= s.nav_count ||
        a >= kVersusReconMaxLearnedNavNodes || b >= kVersusReconMaxLearnedNavNodes) return;
    s.nav_adj[a][b >> 6] |= (1ull << (b & 63));
    s.nav_adj[b][a >> 6] |= (1ull << (a & 63));
}

inline int versus_recon_nav_nearest(const VersusReconBotsState& s, const VersusReconVec3& p, float* out_dist = nullptr) {
    int best = -1;
    float best_d2 = 1e30f;
    for (int i = 0; i < s.nav_count; ++i) {
        const float dx = s.nav_nodes[i].x - p.x;
        const float dy = s.nav_nodes[i].y - p.y;
        const float dz = s.nav_nodes[i].z - p.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    if (out_dist) *out_dist = (best >= 0) ? std::sqrt(best_d2) : 1e15f;
    return best;
}

inline int versus_recon_nav_nearest_floor(const VersusReconBotsState& s, const VersusReconVec3& p,
                                          float max_dy_up = 28.0f, float max_dy_down = 90.0f,
                                          float* out_dist = nullptr) {
    int best = -1;
    float best_d2 = 1e30f;
    for (int i = 0; i < s.nav_count; ++i) {
        const float dy = s.nav_nodes[i].y - p.y;
        if (dy > max_dy_up || dy < -max_dy_down) continue;
        const float dx = s.nav_nodes[i].x - p.x;
        const float dz = s.nav_nodes[i].z - p.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    if (best >= 0) {
        if (out_dist) *out_dist = std::sqrt(best_d2);
        return best;
    }
    return versus_recon_nav_nearest(s, p, out_dist);
}

inline bool versus_recon_mark_turf_unlocked(VersusReconBotsState& s, uint32_t team,
                                            const VersusReconVec3& pos, uint64_t frame,
                                            float radius = 95.0f) {
    if (s.nav_count <= 0 || team >= 2u || s.match_finished) return false;
    float nd = 1e15f;
    const int n = versus_recon_nav_nearest(s, pos, &nd);
    if (n >= 0 && n < kVersusReconMaxNavNodes && nd <= radius) {
        const uint8_t new_owner = static_cast<uint8_t>(team + 1u);
        const bool flipped = (s.nav_paint_owner[n] != new_owner);
        s.nav_paint_owner[n] = new_owner;
        s.nav_paint_frame[n] = static_cast<uint32_t>(frame);
        return flipped;
    }
    return false;
}

inline void versus_recon_nav_sample(VersusReconBotsState& s, uint32_t slot, const VersusReconVec3& pos) {
    if (s.nav_baked) return;
    if (s.frame % 15u != 0u || s.last_nav_sample_frame[slot] == s.frame) return;
    if (std::fabs(s.vel[slot].y) >= 4.0f) return; // grounded / not falling
    s.last_nav_sample_frame[slot] = s.frame;

    float nearest_dist = 1e15f;
    int cur_node = versus_recon_nav_nearest(s, pos, &nearest_dist);
    if (nearest_dist > 45.0f && s.nav_count < kVersusReconMaxLearnedNavNodes) {
        cur_node = s.nav_count++;
        s.nav_nodes[cur_node] = pos;
        s.nav_adj[cur_node][0] = 0ull;
        s.nav_adj[cur_node][1] = 0ull;
    }

    const int prev = s.prev_nav_node[slot];
    if (cur_node >= 0 && prev >= 0 && prev != cur_node) {
        const float d = versus_recon_dist3(s.nav_nodes[prev], s.nav_nodes[cur_node]);
        const float dy = std::fabs(s.nav_nodes[prev].y - s.nav_nodes[cur_node].y);
        if (d < 115.0f && dy < 35.0f) {
            versus_recon_nav_connect(s, prev, cur_node);
        }
    }
    s.prev_nav_node[slot] = cur_node;
}

inline int versus_recon_bfs_next(const VersusReconBotsState& s, int start, int goal) {
    if (start < 0 || goal < 0 || start == goal || start >= s.nav_count || goal >= s.nav_count ||
        start >= kVersusReconMaxLearnedNavNodes || goal >= kVersusReconMaxLearnedNavNodes) {
        return -1;
    }
    int parent[kVersusReconMaxLearnedNavNodes];
    int queue[kVersusReconMaxLearnedNavNodes];
    for (int i = 0; i < s.nav_count; ++i) parent[i] = -1;
    int head = 0, tail = 0;
    queue[tail++] = start;
    parent[start] = start;

    bool found = false;
    while (head < tail) {
        const int u = queue[head++];
        if (u == goal) {
            found = true;
            break;
        }
        for (int word = 0; word < 2; ++word) {
            uint64_t mask = s.nav_adj[u][word];
            while (mask) {
                const int bit = __builtin_ctzll(mask);
                mask &= mask - 1ull;
                const int v = (word << 6) + bit;
                if (v < s.nav_count && parent[v] == -1) {
                    parent[v] = u;
                    queue[tail++] = v;
                }
            }
        }
    }
    if (!found) return -1;

    int step = goal;
    while (parent[step] != start && parent[step] != step) {
        step = parent[step];
    }
    return (parent[step] == start) ? step : -1;
}

inline int versus_recon_find_next_hop(const VersusReconBotsState& s, int start, int goal,
                                      uint8_t* out_edge_flags, int* out_edge_idx = nullptr,
                                      int* out_hop2 = nullptr, uint8_t* out_flags2 = nullptr) {
    if (out_edge_flags) *out_edge_flags = 0u;
    if (out_edge_idx) *out_edge_idx = -1;
    if (out_hop2) *out_hop2 = -1;
    if (out_flags2) *out_flags2 = 0u;
    if (!s.nav_baked) {
        return versus_recon_bfs_next(s, start, goal);
    }
    const int n = s.nav_count;
    if (start < 0 || goal < 0 || start == goal || start >= n || goal >= n) {
        return -1;
    }

    // 32-bucket Dial's queue: walk(0) cost 1, drop(2) cost 2, climb(1) cost 14, plus nav_edge_bad[e] * 5 (max 29 < 32).
    // Soft penalty only (NO permanent edge blacklisting) so the graph never fractures into islands.
    static constexpr int kInf = 0x3fffffff;
    static thread_local int dist[kVersusReconMaxNavNodes];
    static thread_local int16_t parent[kVersusReconMaxNavNodes];
    static thread_local int16_t parent_edge[kVersusReconMaxNavNodes];
    static thread_local uint8_t parent_flags[kVersusReconMaxNavNodes];
    static thread_local uint16_t buckets[32][kVersusReconMaxNavNodes];
    int bhead[32]{};
    int btail[32]{};
    for (int i = 0; i < n; ++i) {
        dist[i] = kInf;
        parent[i] = -1;
        parent_edge[i] = -1;
        parent_flags[i] = 0u;
    }

    dist[start] = 0;
    parent[start] = static_cast<int16_t>(start);
    buckets[0][btail[0]++] = static_cast<uint16_t>(start);

    int queued = 1;
    int cur_d = 0;
    bool found = false;
    while (queued > 0) {
        int b = cur_d & 31;
        while (bhead[b] == btail[b]) {
            ++cur_d;
            b = cur_d & 31;
        }
        const int u = buckets[b][bhead[b]++];
        --queued;
        if (dist[u] != cur_d) continue;
        if (u == goal) {
            found = true;
            break;
        }
        const uint32_t e_begin = s.nav_head[u];
        const uint32_t e_end = s.nav_head[u + 1];
        for (uint32_t e = e_begin; e < e_end; ++e) {
            const uint8_t bad_raw = (e < static_cast<uint32_t>(kVersusReconMaxNavEdges)) ? s.nav_edge_bad[e] : 0u;
            const uint8_t bad = (bad_raw > 3u) ? 3u : bad_raw;
            const int v = s.nav_edge_to[e];
            if (v >= n) continue;
            const uint8_t fl = s.nav_edge_flags[e];
            const int base_w = (fl == 1u) ? 14 : ((fl == 2u) ? 2 : 1);
            const int w = base_w + static_cast<int>(bad) * 5;
            const int nd = cur_d + w;
            if (nd < dist[v]) {
                dist[v] = nd;
                parent[v] = static_cast<int16_t>(u);
                parent_edge[v] = static_cast<int16_t>(e);
                parent_flags[v] = fl;
                const int nb = nd & 31;
                if (btail[nb] < kVersusReconMaxNavNodes) {
                    buckets[nb][btail[nb]++] = static_cast<uint16_t>(v);
                    ++queued;
                } else {
                    // Wrap overflow safety (rare duplicate relaxations).
                    bhead[nb] = 0;
                    btail[nb] = 1;
                    buckets[nb][0] = static_cast<uint16_t>(v);
                }
            }
        }
    }
    if (!found) return -1;

    int step = goal;
    int next_after = -1;
    while (parent[step] != start && parent[step] != step && parent[step] >= 0) {
        next_after = step;
        step = parent[step];
    }
    if (parent[step] != start) return -1;
    if (out_edge_flags) *out_edge_flags = parent_flags[step];
    if (out_edge_idx) *out_edge_idx = parent_edge[step];
    if (out_hop2) *out_hop2 = next_after;
    if (out_flags2) *out_flags2 = (next_after >= 0) ? parent_flags[next_after] : 0u;
    return step;
}

// 3-hop look-ahead string-pulling on flat, gentle walk(0) corners (0 extra raycasts).
inline VersusReconVec3 versus_recon_smooth_hop(const VersusReconBotsState& s,
                                               const VersusReconVec3& pos,
                                               int hop1_idx, uint8_t flags1,
                                               int hop2_idx, uint8_t flags2) {
    const VersusReconVec3 hop1 = s.nav_nodes[hop1_idx];
    if (flags1 != 0u || std::fabs(hop1.y - pos.y) > 16.0f) return hop1;
    if (hop2_idx < 0 || hop2_idx >= s.nav_count || flags2 != 0u) return hop1;
    const VersusReconVec3 hop2 = s.nav_nodes[hop2_idx];
    if (std::fabs(hop2.y - hop1.y) > 14.0f) return hop1;

    const float v1x = hop1.x - pos.x, v1z = hop1.z - pos.z;
    const float v2x = hop2.x - hop1.x, v2z = hop2.z - hop1.z;
    const float l1 = std::sqrt(v1x * v1x + v1z * v1z);
    const float l2 = std::sqrt(v2x * v2x + v2z * v2z);
    if (l1 < 1.0f || l2 < 1.0f) return hop1;
    const float dot = (v1x / l1) * (v2x / l2) + (v1z / l1) * (v2z / l2);
    if (dot <= 0.75f) return hop1;

    const VersusReconVec3 mid{
        0.5f * (pos.x + hop2.x),
        0.5f * (pos.y + hop2.y),
        0.5f * (pos.z + hop2.z),
    };
    const int mn = versus_recon_nav_nearest(s, mid);
    if (mn >= 0 && mn < s.nav_count) {
        const float mdx = s.nav_nodes[mn].x - mid.x;
        const float mdz = s.nav_nodes[mn].z - mid.z;
        const float mdy = std::fabs(s.nav_nodes[mn].y - mid.y);
        if (mdx * mdx + mdz * mdz <= 38.0f * 38.0f && mdy <= 20.0f) {
            return VersusReconVec3{
                0.30f * hop1.x + 0.70f * hop2.x,
                0.30f * hop1.y + 0.70f * hop2.y,
                0.30f * hop1.z + 0.70f * hop2.z,
            };
        }
    }
    return hop1;
}

inline bool versus_recon_load_baked_nav(VersusReconBotsState& s) {
    s.nav_baked = false;
    s.nav_hash_valid = false;
    s.nav_count = 0;
    s.nav_edge_count = 0;
    s.nav_map_name[0] = '\0';

    const uint64_t status = versus_recon_global(0x2cfcf88ull);
    const uint64_t map_ptr_primary = status ? ld<uint64_t>(status + 0x50ull) : 0ull;
    const uint64_t map_ptr_fallback = status ? ld<uint64_t>(status + 0x280ull) : 0ull;
    auto read_stage_str = [](uint64_t ptr, char* out, size_t cap) -> size_t {
        out[0] = '\0';
        if (!ptr || cap == 0u) return 0u;
        size_t len = 0u;
        for (; len + 1u < cap; ++len) {
            const uint8_t ch = ld<uint8_t>(ptr + len);
            if (ch == 0u || ch < 32u || ch > 126u) break;
            out[len] = static_cast<char>(ch);
        }
        out[len] = '\0';
        return len;
    };

    char raw_map[64]{};
    const char* map_src = "status+0x50";
    size_t mlen = read_stage_str(map_ptr_primary, raw_map, sizeof(raw_map));
    if (mlen == 0u) {
        map_src = "status+0x280";
        mlen = read_stage_str(map_ptr_fallback, raw_map, sizeof(raw_map));
    }
    if (mlen == 0u) {
        log("[sp2] versus recon bots: empty map name for baked nav (status=0x%llx +0x50=0x%llx +0x280=0x%llx)",
            static_cast<unsigned long long>(status),
            static_cast<unsigned long long>(map_ptr_primary),
            static_cast<unsigned long long>(map_ptr_fallback));
        return false;
    }
    log("[sp2] versus recon bots: raw stage name '%s' from %s", raw_map, map_src);

    char map_base[64]{};
    std::strncpy(map_base, raw_map, sizeof(map_base) - 1u);
    map_base[sizeof(map_base) - 1u] = '\0';
    if (mlen >= 4u && std::strcmp(map_base + mlen - 4u, ".szs") == 0) {
        mlen -= 4u;
        map_base[mlen] = '\0';
    }
    if (mlen >= 4u &&
        (std::strcmp(map_base + mlen - 4u, "_Vss") == 0 ||
         std::strcmp(map_base + mlen - 4u, "_Cop") == 0 ||
         std::strcmp(map_base + mlen - 4u, "_Msn") == 0)) {
        mlen -= 4u;
        map_base[mlen] = '\0';
    }
    if (map_base[0] == '\0') {
        log("[sp2] versus recon bots: empty base map name after stripping '%s'", raw_map);
        return false;
    }
    std::strncpy(s.nav_map_name, map_base, sizeof(s.nav_map_name) - 1u);
    s.nav_map_name[sizeof(s.nav_map_name) - 1u] = '\0';

    const char* nav_dir = std::getenv("NX_VERSUS_NAV_DIR");
    if (!nav_dir || nav_dir[0] == '\0') {
        log("[sp2] versus recon bots: NX_VERSUS_NAV_DIR not set, falling back to self-learning nav (%s)", map_base);
        return false;
    }

    char path[512]{};
    const int pn = std::snprintf(path, sizeof(path), "%s\\%s.nav", nav_dir, map_base);
    if (pn <= 0 || static_cast<size_t>(pn) >= sizeof(path)) return false;

    std::FILE* fp = std::fopen(path, "rb");
    if (!fp) {
        log("[sp2] versus recon bots: nav file not found: %s (falling back to self-learning nav)", path);
        return false;
    }

    uint8_t hdr[12]{};
    if (std::fread(hdr, 1, 12, fp) != 12) {
        std::fclose(fp);
        log("[sp2] versus recon bots: invalid nav header: %s", path);
        return false;
    }
    if (std::memcmp(hdr, "SP2N", 4) != 0) {
        std::fclose(fp);
        log("[sp2] versus recon bots: bad nav magic: %s", path);
        return false;
    }
    uint32_t node_count = 0u, edge_count = 0u;
    std::memcpy(&node_count, hdr + 4, 4);
    std::memcpy(&edge_count, hdr + 8, 4);
    if (node_count == 0u || node_count > static_cast<uint32_t>(kVersusReconMaxNavNodes) ||
        edge_count > static_cast<uint32_t>(kVersusReconMaxNavEdges)) {
        std::fclose(fp);
        log("[sp2] versus recon bots: nav bounds invalid (%u nodes, %u edges): %s", node_count, edge_count, path);
        return false;
    }

    for (uint32_t i = 0; i < node_count; ++i) {
        float xyz[3]{};
        if (std::fread(xyz, sizeof(float), 3, fp) != 3 ||
            !std::isfinite(xyz[0]) || !std::isfinite(xyz[1]) || !std::isfinite(xyz[2])) {
            std::fclose(fp);
            log("[sp2] versus recon bots: nav node read failed at %u: %s", i, path);
            return false;
        }
        s.nav_nodes[i] = VersusReconVec3{xyz[0], xyz[1], xyz[2]};
    }

    uint32_t counts[kVersusReconMaxNavNodes]{};
    struct RawEdge { uint16_t from; uint16_t to; uint8_t flags; };
    static thread_local RawEdge tmp_edges[kVersusReconMaxNavEdges];
    uint32_t valid_edges = 0u;
    for (uint32_t i = 0; i < edge_count; ++i) {
        uint8_t eb[6]{};
        if (std::fread(eb, 1, 6, fp) != 6) {
            std::fclose(fp);
            log("[sp2] versus recon bots: nav edge read failed at %u: %s", i, path);
            return false;
        }
        uint16_t from = 0u, to = 0u;
        std::memcpy(&from, eb + 0, 2);
        std::memcpy(&to, eb + 2, 2);
        const uint8_t flags = eb[4];
        if (from < node_count && to < node_count && from != to) {
            tmp_edges[valid_edges++] = RawEdge{from, to, flags};
            ++counts[from];
        }
    }
    std::fclose(fp);

    s.nav_head[0] = 0u;
    uint32_t cursor[kVersusReconMaxNavNodes]{};
    for (uint32_t i = 0; i < node_count; ++i) {
        cursor[i] = s.nav_head[i];
        s.nav_head[i + 1u] = s.nav_head[i] + counts[i];
    }
    for (uint32_t i = 0; i < valid_edges; ++i) {
        const uint32_t dst = cursor[tmp_edges[i].from]++;
        s.nav_edge_to[dst] = tmp_edges[i].to;
        s.nav_edge_flags[dst] = tmp_edges[i].flags;
    }

    s.nav_count = static_cast<int>(node_count);
    s.nav_edge_count = valid_edges;
    std::memset(s.nav_edge_bad, 0, sizeof(s.nav_edge_bad));
    std::memset(s.nav_paint_owner, 0, sizeof(s.nav_paint_owner));
    std::memset(s.nav_paint_frame, 0, sizeof(s.nav_paint_frame));
    s.nav_baked = true;
    versus_recon_nav_build_hash_unlocked(s);
    return true;
}

inline bool versus_recon_hud_line(char* buf, size_t cap) {
    if (!buf || cap == 0) return false;
    buf[0] = '\0';
    if (!versus_recon_is_walkthrough()) return false;
    auto& st_ = versus_recon_bots_state();
    std::lock_guard<std::mutex> lock(st_.mu);
    float alpha_pct = 50.0f, bravo_pct = 50.0f;
    versus_recon_compute_turf_pct_unlocked(st_, alpha_pct, bravo_pct);
    const uint32_t alpha_splats = st_.bravo_deaths;
    const uint32_t bravo_splats = st_.alpha_deaths;
    int n = 0;
    if (st_.match_finished) {
        const char* verdict = (alpha_pct > bravo_pct + 0.05f) ? "ALPHA WINS!"
                            : (bravo_pct > alpha_pct + 0.05f) ? "BRAVO WINS!"
                            : "TIE!";
        n = std::snprintf(
            buf, cap,
            "TIME UP! %s | %.1f%% - %.1f%% | F9",
            verdict, alpha_pct, bravo_pct);
    } else {
        n = std::snprintf(
            buf, cap,
            "Alpha %.1f%% vs Bravo %.1f%% | %u-%u",
            alpha_pct, bravo_pct, alpha_splats, bravo_splats);
    }
    return n > 0 && static_cast<size_t>(n) < cap;
}

inline bool versus_recon_raycast_hit(nx::CPU& c, float ox, float oy, float oz,
                                     float dx, float dy, float dz, float max_dist) {
    if (!std::isfinite(ox) || !std::isfinite(oy) || !std::isfinite(oz) ||
        !std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz) ||
        !std::isfinite(max_dist) || max_dist <= 1.0f) {
        return false;
    }
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 1e-4f) return false;
    dx /= len;
    dy /= len;
    dz /= len;
    if (max_dist > 1000.0f) max_dist = 1000.0f;

    const uint64_t ws = ld<uint64_t>(NX_BASE + 0x2d00838ull);
    if (!ws || !ld<uint64_t>(ws)) return false;
    const uint64_t tls_key = ld<uint64_t>(NX_BASE + 0x2cffa78ull);
    if (!tls_key) return false;
    const uint64_t ms = ld<uint64_t>(NX_BASE + 0x2d00868ull);
    float margin = ms ? ld<float>(ms) : 0.0f;
    if (!std::isfinite(margin) || margin < 0.0f) margin = 0.0f;

    const nx::CPU saved = c;
    const uint64_t sp = (c.x[31] - 0x480ull) & ~0xfull;
    c.x[31] = sp;
    // Zero query struct conservatively before ctor (sp+0x00..sp+0x7f).
    for (uint64_t off = 0; off < 0x80ull; off += 8ull) {
        st<uint64_t>(sp + off, 0ull);
    }

    // Exact guest query constructor: main_0014F7C0(query, nullptr) (code_345.cpp:6807-6809).
    // Populates query+0x08 with the per-thread 0x284+ hit buffer from *(world + 0x2018 + slot*8).
    // No destructor is called after main_0014FD68 in code_345.cpp.
    c.x[0] = sp;
    c.x[1] = 0ull;
    main_0014F7C0(c);
    // Match code_345.cpp:6880: str w8, [sp, #0x78] -> query+0x28 = 1 (with query at sp+0x50).
    st<uint32_t>(sp + 0x28ull, 1u);

    // Non-overlapping origin (sp+0x400) and dir (sp+0x410).
    st<float>(sp + 0x400ull, ox);
    st<float>(sp + 0x404ull, oy);
    st<float>(sp + 0x408ull, oz);
    st<float>(sp + 0x40cull, 0.0f);
    st<float>(sp + 0x410ull, dx);
    st<float>(sp + 0x414ull, dy);
    st<float>(sp + 0x418ull, dz);
    st<float>(sp + 0x41cull, 0.0f);

    c.x[0] = sp;
    c.x[1] = sp + 0x400ull;
    c.x[2] = sp + 0x410ull;
    c.x[3] = 0x0u;   // layer filter = 0 (native Rival AI: code_363.cpp:10664, code_364.cpp:1697, code_370.cpp:79)
    c.x[4] = 0x4ffu; // hit_mask = 0x4ff (includes bit 0x400 stage objects like CenterPillar)
    c.v[0] = nx::vzero(); c.v[0].f32[0] = max_dist; // s0 = ray length
    c.v[1] = nx::vzero(); c.v[1].f32[0] = 2.0f;     // s1 = sweep radius
    c.v[2] = nx::vzero(); c.v[2].f32[0] = margin;   // s2 = margin
    c.v[3] = nx::vzero(); c.v[3].f32[0] = 1.0f;     // s3 = 1.0f

    main_0014FD68(c);
    const bool hit = (c.x[0] & 1u) != 0u;
    c = saved;

    static std::atomic<bool> first_raycast_logged{false};
    if (!first_raycast_logged.exchange(true, std::memory_order_relaxed)) {
        log("[sp2] versus recon bots: first raycast ok hit=%d", hit ? 1 : 0);
    }
    return hit;
}

// Called from main_000B24F0 (private code_013.cpp) right before main_001B3EC8 so weapons are preloaded
// before scene/player asset loading (main_0170626C).
inline void versus_recon_on_preload_players(nx::CPU& c) {
    if (!versus_recon_is_walkthrough()) return;
    const uint64_t status = versus_recon_global(0x2cfcf88ull);
    const uint64_t roster_ptr = status ? ld<uint64_t>(status + 0x38ull) : 0ull;
    if (!roster_ptr) return;

    const uint64_t slot0 = ld<uint64_t>(roster_ptr + 0x8ull);
    if (!slot0 || ld<uint8_t>(slot0 + 0x14ull) == 0u) return;

    static constexpr const char* kBotNames[8] = {
        nullptr,
        "Bot-A1", "Bot-A2", "Bot-A3",
        "Bot-B1", "Bot-B2", "Bot-B3", "Bot-B4",
    };
    // Curated 17-weapon base-game pool (verified from Mush/WeaponInfo_Main.release.byml).
    int32_t pool[] = {0, 10, 20, 30, 40, 60, 70, 210, 1000, 1010, 2010, 3000, 3010, 4000, 5000, 5010, 6000};
    constexpr int kPoolLen = static_cast<int>(sizeof(pool) / sizeof(pool[0]));

    static uint32_t match_seq = 0u;
    uint32_t rng = (++match_seq) * 2654435761u ^ static_cast<uint32_t>(std::time(nullptr));
    auto next_u32 = [&]() -> uint32_t {
        rng = rng * 1664525u + 1013904223u;
        return rng >> 8;
    };
    for (int i = kPoolLen - 1; i > 0; --i) {
        const int j = static_cast<int>(next_u32() % static_cast<uint32_t>(i + 1));
        std::swap(pool[i], pool[j]);
    }

    const uint64_t info_mgr = versus_recon_global(0x2cfd4c0ull);
    const uint64_t weapon_tbl = info_mgr ? ld<uint64_t>(info_mgr + 0x50ull) : 0ull;
    const uint64_t hair_tbl = info_mgr ? ld<uint64_t>(info_mgr + 0x30ull) : 0ull;
    const uint64_t bottom_tbl = info_mgr ? ld<uint64_t>(info_mgr + 0x48ull) : 0ull;
    const bool can_resolve = (weapon_tbl >= 0x10000ull);
    const bool can_validate_look = (hair_tbl >= 0x10000ull);
    const bool can_validate_bottom = (bottom_tbl >= 0x10000ull);
    const uint32_t slot0_m = ld<uint32_t>(slot0 + 0x3cull);
    const uint32_t slot0_h = ld<uint32_t>(slot0 + 0x40ull);
    const uint32_t slot0_c8 = ld<uint32_t>(slot0 + 0xc8ull);
    auto is_valid_look = [&](uint32_t m, uint32_t h) -> bool {
        if (!can_validate_look) return false;
        const nx::CPU saved = c;
        c.x[0] = hair_tbl;
        c.x[1] = static_cast<uint64_t>(m);
        c.x[2] = static_cast<uint64_t>(h);
        main_0008A174(c);
        const bool ok = (c.x[0] != 0ull);
        c = saved;
        return ok;
    };
    auto resolve_valid_bottom = [&](uint32_t m, uint32_t want_b, bool& out_ok) -> uint32_t {
        out_ok = false;
        if (!can_validate_bottom) return slot0_c8;
        const nx::CPU saved = c;
        c.x[0] = static_cast<uint64_t>(m);
        main_000E25D8(c);
        const uint32_t kind = static_cast<uint32_t>(c.x[0] & 0xffffffffull);
        c.x[0] = bottom_tbl;
        c.x[1] = static_cast<uint64_t>(kind);
        c.x[2] = static_cast<uint64_t>(want_b);
        main_00084FB4(c);
        uint32_t res_b = want_b;
        if (c.x[0] != 0ull) {
            out_ok = true;
        } else {
            c.x[0] = bottom_tbl;
            c.x[1] = static_cast<uint64_t>(kind);
            main_00085424(c);
            res_b = static_cast<uint32_t>(c.x[0] & 0xffffffffull);
            // Verify default fallback is non-null.
            c.x[0] = bottom_tbl;
            c.x[1] = static_cast<uint64_t>(kind);
            c.x[2] = static_cast<uint64_t>(res_b);
            main_00084FB4(c);
            out_ok = (c.x[0] != 0ull);
        }
        c = saved;
        return out_ok ? res_b : slot0_c8;
    };

    uint32_t alpha = 1u;
    uint32_t bravo = 0u;
    for (uint64_t i = 1ull; i < 8ull; ++i) {
        const uint64_t slot = ld<uint64_t>(roster_ptr + 0x8ull + i * 8ull);
        if (!slot) continue;
        // Clone PlayerInfo fields 0x14..0x1a0 while preserving each slot's +0x10 index.
        for (uint64_t off = 0x14ull; off < 0x1a0ull; off += 4ull) {
            st<uint32_t>(slot + off, ld<uint32_t>(slot0 + off));
        }
        const uint32_t team = (i < 4ull) ? 0u : 1u;
        st<uint8_t>(slot + 0x14ull, 1u);
        st<uint32_t>(slot + 0x38ull, team);
        versus_recon_write_utf16_name(slot, kBotNames[i]);

        // Verified PlayerInfo appearance offsets (code_035.cpp:7008-7021, 10837-10851;
        // code_010.cpp:6543-6560; code_348.cpp:11234, 11395; code_349.cpp:1794):
        // +0x3c model_type (0=Girl, 1=Boy), +0x40 id validated via main_0008A174(*(info_mgr+0x30), +0x3c, +0x40)!
        // bots18 crashed in main_010EF9F4 because it randomized +0x3c while leaving +0x40 cloned from slot0.
        uint32_t model_type = slot0_m;
        uint32_t look_h = slot0_h;
        uint32_t look_c8 = slot0_c8;
        bool look_ok = false;
        bool bottom_ok = false;
        if (can_validate_look && can_validate_bottom) {
            const uint32_t pref_m = next_u32() & 1u;
            const uint32_t try_m[2] = {pref_m, pref_m ^ 1u};
            uint32_t try_h[7] = {0u, 1u, 2u, 3u, 4u, 5u, 6u};
            for (int a = 6; a > 0; --a) {
                const int b = static_cast<int>(next_u32() % static_cast<uint32_t>(a + 1));
                std::swap(try_h[a], try_h[b]);
            }
            for (int mi = 0; mi < 2 && !look_ok; ++mi) {
                bool b_ok = false;
                const uint32_t cand_c8 = resolve_valid_bottom(try_m[mi], slot0_c8, b_ok);
                if (!b_ok) continue;
                for (int hi = 0; hi < 7; ++hi) {
                    if (is_valid_look(try_m[mi], try_h[hi])) {
                        model_type = try_m[mi];
                        look_h = try_h[hi];
                        look_c8 = cand_c8;
                        look_ok = true;
                        bottom_ok = true;
                        break;
                    }
                }
            }
            if (look_ok && bottom_ok) {
                st<uint32_t>(slot + 0x3cull, model_type);
                st<uint32_t>(slot + 0x40ull, look_h);
                st<uint32_t>(slot + 0xc8ull, look_c8);
            } else {
                model_type = slot0_m;
                look_h = slot0_h;
                look_c8 = slot0_c8;
                look_ok = is_valid_look(slot0_m, slot0_h);
                resolve_valid_bottom(slot0_m, slot0_c8, bottom_ok);
            }
        }
        const uint32_t look_44 = next_u32() % 7u;
        const uint32_t look_48 = next_u32() % 14u;
        st<uint32_t>(slot + 0x44ull, look_44);
        st<uint32_t>(slot + 0x48ull, look_48);

        // bots20 Option A: do not randomize gear IDs (+0x64, +0x84, +0xA4); clone slot0's gear cleanly.

        int32_t final_main = ld<int32_t>(slot0 + 0x4cull);
        int32_t final_sub = ld<int32_t>(slot0 + 0x50ull);
        int32_t final_sp = ld<int32_t>(slot0 + 0x54ull);
        const int32_t want_main = pool[i - 1ull];
        if (can_resolve && want_main >= 0) {
            const nx::CPU saved = c;
            const uint64_t sp = (c.x[31] - 0x40ull) & ~0xfull;
            c.x[31] = sp;
            st<int32_t>(sp + 0x0ull, final_main);
            st<int32_t>(sp + 0x4ull, final_sub);
            st<int32_t>(sp + 0x8ull, final_sp);
            c.x[0] = sp;
            c.x[1] = static_cast<uint64_t>(static_cast<uint32_t>(want_main));
            main_000E90B0(c);
            const int32_t res_main = ld<int32_t>(sp + 0x0ull);
            const int32_t res_sub = ld<int32_t>(sp + 0x4ull);
            const int32_t res_sp = ld<int32_t>(sp + 0x8ull);
            c = saved;
            if (res_main == want_main) {
                final_main = res_main;
                final_sub = res_sub;
                final_sp = res_sp;
                st<int32_t>(slot + 0x4cull, final_main);
                st<int32_t>(slot + 0x50ull, final_sub);
                st<int32_t>(slot + 0x54ull, final_sp);
            } else {
                log("[sp2] versus recon bots: preload weapon lookup fallback for slot=%llu want=%d got=%d",
                    static_cast<unsigned long long>(i), want_main, res_main);
            }
        }
        log("[sp2] versus recon bots: preload slot=%llu %s team=%u weapon=(main=%d sub=%d sp=%d) look=(m=%u,h=%u,b=%u,p44=%u,p48=%u,ok=%d,bok=%d)",
            static_cast<unsigned long long>(i), kBotNames[i], team,
            final_main, final_sub, final_sp, model_type, look_h, look_c8, look_44, look_48, look_ok ? 1 : 0, bottom_ok ? 1 : 0);
        if (team == 0u) ++alpha;
        else ++bravo;
    }
    log("[sp2] versus recon bots: preload complete (match=%u alpha=%u bravo=%u weapon_tbl=%d hair_tbl=%d bottom_tbl=%d slot0=(m=%u,h=%u,b=%u))",
        match_seq, alpha, bravo, can_resolve ? 1 : 0, can_validate_look ? 1 : 0, can_validate_bottom ? 1 : 0, slot0_m, slot0_h, slot0_c8);
}

inline void versus_recon_on_create_players(uint64_t roster_ptr) {
    if (!versus_recon_bots_enabled()) return;
    const uint32_t mode = versus_recon_current_mode();
    log("[sp2] versus recon bots: check mode=%u", mode);
    if (mode != 7u) return;
    if (!roster_ptr) {
        const uint64_t status = versus_recon_global(0x2cfcf88ull);
        roster_ptr = status ? ld<uint64_t>(status + 0x38ull) : 0ull;
    }
    if (!roster_ptr) return;

    const uint64_t slot0 = ld<uint64_t>(roster_ptr + 0x8ull);
    if (!slot0 || ld<uint8_t>(slot0 + 0x14ull) == 0u) return;

    static constexpr const char* kBotNames[8] = {
        nullptr,
        "Bot-A1", "Bot-A2", "Bot-A3",
        "Bot-B1", "Bot-B2", "Bot-B3", "Bot-B4",
    };

    bool already_populated = true;
    for (uint64_t i = 1ull; i < 8ull; ++i) {
        const uint64_t slot = ld<uint64_t>(roster_ptr + 0x8ull + i * 8ull);
        if (!slot || ld<uint8_t>(slot + 0x14ull) == 0u) {
            already_populated = false;
            break;
        }
    }

    uint32_t alpha = 1u;
    uint32_t bravo = 0u;
    if (already_populated) {
        for (uint64_t i = 1ull; i < 8ull; ++i) {
            const uint64_t slot = ld<uint64_t>(roster_ptr + 0x8ull + i * 8ull);
            const uint32_t team = ld<uint32_t>(slot + 0x38ull);
            if (team == 0u) ++alpha;
            else ++bravo;
            log("[sp2] versus recon bots: keep preloaded slot=%llu %s team=%u main=%d sub=%d sp=%d",
                static_cast<unsigned long long>(i), kBotNames[i], team,
                ld<int32_t>(slot + 0x4cull), ld<int32_t>(slot + 0x50ull), ld<int32_t>(slot + 0x54ull));
        }
    } else {
        for (uint64_t i = 1ull; i < 8ull; ++i) {
            const uint64_t slot = ld<uint64_t>(roster_ptr + 0x8ull + i * 8ull);
            if (!slot) continue;
            // Clone PlayerInfo fields 0x14..0x1a0 while preserving each slot's +0x10 index.
            for (uint64_t off = 0x14ull; off < 0x1a0ull; off += 4ull) {
                st<uint32_t>(slot + off, ld<uint32_t>(slot0 + off));
            }
            const uint32_t team = (i < 4ull) ? 0u : 1u;
            st<uint8_t>(slot + 0x14ull, 1u);
            st<uint32_t>(slot + 0x38ull, team);
            versus_recon_write_utf16_name(slot, kBotNames[i]);
            if (team == 0u) ++alpha;
            else ++bravo;
        }
    }

    auto& st_ = versus_recon_bots_state();
    bool loaded_nav = false;
    char loaded_map[64]{};
    uint32_t loaded_nodes = 0u, loaded_edges = 0u;
    {
        std::lock_guard<std::mutex> lock(st_.mu);
        st_.frame = 1;
        for (uint32_t i = 0; i < 8u; ++i) {
            st_.team[i] = (i < 4u) ? 0u : 1u;
            st_.player_ptrs[i] = 0ull;
            st_.pos[i] = {};
            st_.prev_pos[i] = {};
            st_.vel[i] = {};
            st_.has_pos[i] = false;
            st_.seen_frame[i] = 0;
            st_.respawn_cd[i] = 0;
            st_.last_nav_sample_frame[i] = 0;
            st_.prev_nav_node[i] = -1;
            st_.bot[i] = VersusReconBotMem{};
            st_.bot[i].rng = 0x9e3779b9u ^ (i * 0x85ebca6bu + 17u);
            st_.bot[i].strafe_dir = (i & 1u) ? 1 : -1;
            st_.bot[i].flank_sign = (i & 1u) ? 1 : -1;
            st_.bot[i].slide_sign = (i & 1u) ? 1 : -1;
            st_.bot[i].rhythm_timer = static_cast<uint16_t>(10u + (i * 11u) % 25u);
            const uint64_t slot_info = ld<uint64_t>(roster_ptr + 0x8ull + i * 8ull);
            if (slot_info) {
                st_.bot[i].main_weapon_id = ld<int32_t>(slot_info + 0x4cull);
                st_.bot[i].special_id = ld<int32_t>(slot_info + 0x54ull);
            }
        }
        st_.spawn_valid[0] = false;
        st_.spawn_valid[1] = false;
        st_.spawn[0] = {};
        st_.spawn[1] = {};
        st_.active_logged = false;
        st_.human_deaths = 0;
        st_.alpha_deaths = 0;
        st_.bravo_deaths = 0;
        st_.specials_used = 0;
        st_.match_frames_left = 10800u;
        st_.match_finished = false;
        st_.final_alpha_pct = 50.0f;
        st_.final_bravo_pct = 50.0f;
        std::memset(st_.deaths, 0, sizeof(st_.deaths));
        for (int i = 0; i < 8; ++i) st_.last_hp[i] = 1000;
        st_.human_alive_frames = 0;
        st_.last_status_log_frame = 0;
        st_.hurt_ray_frame = 0;
        st_.los_blocked = 0;
        st_.wall_avoid = 0;
        st_.climbs = 0;
        st_.nav_retry_done = false;
        st_.has_prev_human_yaw = false;
        st_.human_los = false;
        st_.human_los_enemy = -1;
        if (!st_.nn_init_tried) {
            st_.nn_mode = versus_recon_load_nn_unlocked(st_) ? 1u : 0u;
        }
        std::memset(st_.nav_edge_bad, 0, sizeof(st_.nav_edge_bad));
        std::memset(st_.nav_paint_owner, 0, sizeof(st_.nav_paint_owner));
        std::memset(st_.nav_paint_frame, 0, sizeof(st_.nav_paint_frame));
        loaded_nav = versus_recon_load_baked_nav(st_);
        if (loaded_nav) {
            std::strncpy(loaded_map, st_.nav_map_name, sizeof(loaded_map) - 1u);
            loaded_nodes = static_cast<uint32_t>(st_.nav_count);
            loaded_edges = st_.nav_edge_count;
        }
    }
    if (loaded_nav) {
        log("[sp2] versus recon bots: loaded nav %s.nav (nodes=%u edges=%u)",
            loaded_map, loaded_nodes, loaded_edges);
    }
    log("[sp2] versus recon bots: populated 4v4 (alpha=%u bravo=%u) preloaded=%d names=Bot-A1..A3,Bot-B1..B4",
        alpha, bravo, already_populated ? 1 : 0);
}

inline void versus_recon_track_player(VersusReconBotsState& s, uint32_t slot, uint32_t team,
                                      const VersusReconVec3& pos, bool valid_pos) {
    s.team[slot] = team;
    if (s.respawn_cd[slot] > 0u) --s.respawn_cd[slot];

    if (valid_pos) {
        if (s.has_pos[slot]) {
            const VersusReconVec3 prev = s.pos[slot];
            s.prev_pos[slot] = prev;
            const float dx = pos.x - prev.x;
            const float dy = pos.y - prev.y;
            const float dz = pos.z - prev.z;
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d < 120.0f) {
                s.vel[slot] = VersusReconVec3{dx, dy, dz};
            } else {
                s.vel[slot] = VersusReconVec3{};
            }

            // Respawn teleport detection for adaptive skill.
            if (team < 2u && s.spawn_valid[team] && s.respawn_cd[slot] == 0u) {
                const float cur_sd = versus_recon_dist3(pos, s.spawn[team]);
                const float prev_sd = versus_recon_dist3(prev, s.spawn[team]);
                if (cur_sd < 65.0f && prev_sd > 180.0f) {
                    s.respawn_cd[slot] = 120u;
                    s.bot[slot].charger_charge_frames = 0u;
                    s.bot[slot].charger_release_frames = 0u;
                    s.bot[slot].prev_nn_fwd = 0.0f;
                    s.bot[slot].prev_nn_right = 0.0f;
                    ++s.deaths[slot];
                    if (slot == 0u) {
                        ++s.human_deaths;
                        ++s.alpha_deaths;
                        s.human_alive_frames = 0u;
                        if (s.skill_mode == 0) {
                            s.skill = std::max(0.10f, s.skill - 0.08f);
                        }
                    } else if (slot < 4u) {
                        ++s.alpha_deaths;
                    } else if (slot >= 4u) {
                        ++s.bravo_deaths;
                        if (s.skill_mode == 0) {
                            s.skill = std::min(0.95f, s.skill + 0.05f);
                        }
                    }
                }
            }
        }
        s.pos[slot] = pos;
        s.has_pos[slot] = true;
        s.seen_frame[slot] = s.frame;
        versus_recon_nav_sample(s, slot, pos);
    }
}

inline void versus_recon_on_player_calc(nx::CPU& c, uint64_t player_ptr) {
    if (!versus_recon_is_walkthrough() || !player_ptr) return;

    const uint32_t slot = ld<uint32_t>(player_ptr + 0x480ull);
    if (slot >= 8u) return;

    const uint32_t team = ld<uint32_t>(player_ptr + 0x328ull);
    const VersusReconVec3 pos{
        ld<float>(player_ptr + 0x748ull),
        ld<float>(player_ptr + 0x74cull),
        ld<float>(player_ptr + 0x750ull),
    };
    const bool valid_pos =
        std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z) &&
        (pos.x != 0.0f || pos.y != 0.0f || pos.z != 0.0f);

    if (slot == 0u) {
        bool log_status = false;
        float st_eff = 0.50f;
        int st_mode = 0;
        int st_nav = 0;
        uint32_t st_turf_a = 0, st_turf_b = 0;
        uint32_t st_hd = 0, st_bd = 0;
        uint32_t st_los_b = 0, st_wall_a = 0, st_climbs = 0;
        uint64_t s0_frame = 0;
        bool s0_match_finished = false;
        bool s0_do_los = false;
        int32_t s0_los_cand = -1;
        VersusReconVec3 s0_los_pos{};
        float s0_los_dist = 0.0f;
        bool s0_need_sp = false;
        const int s0_hp = versus_recon_read_hp(player_ptr);
        const int32_t s0_main_id = ld<int32_t>(player_ptr + 0x448ull);

        {
            auto& st_ = versus_recon_bots_state();
            std::lock_guard<std::mutex> lock(st_.mu);

            if (!st_.nn_init_tried) st_.nn_mode = versus_recon_load_nn_unlocked(st_) ? 1u : 0u;

            if (!st_.spawn_valid[0] && valid_pos) {
                st_.spawn[0] = pos;
                st_.spawn_valid[0] = true;
            }
            versus_recon_track_player(st_, 0u, team, pos, valid_pos);
            st_.last_hp[0] = s0_hp;
            st_.player_ptrs[0] = player_ptr;
            if (valid_pos) {
                versus_recon_mark_turf_unlocked(st_, team, pos, st_.frame, 95.0f);
            }
            st_.bot[0].last_tx = 0.0f;
            st_.bot[0].last_tz = 0.0f;
            st_.bot[0].last_state = 0u;
            st_.bot[0].main_weapon_id = s0_main_id;

            s0_frame = st_.frame;
            s0_match_finished = st_.match_finished;
            s0_need_sp = ((s0_frame % 6u) == 0u) && valid_pos && !s0_match_finished;

            // Snapshot nearest enemy for Slot 0 LOS ray (1 ray every 6 frames = 0.16 rays/frame).
            if (valid_pos && !s0_match_finished && (s0_frame % 6u) == 0u) {
                float best_d = 380.0f;
                for (int j = 0; j < 8; ++j) {
                    if (j == 0 || st_.team[j] == team) continue;
                    if (st_.seen_frame[j] == 0 || s0_frame - st_.seen_frame[j] > 60u) continue;
                    const float d = versus_recon_dist3(pos, st_.pos[j]);
                    if (d < best_d) {
                        best_d = d;
                        s0_los_cand = j;
                        s0_los_pos = st_.pos[j];
                        s0_los_dist = d;
                    }
                }
                s0_do_los = (s0_los_cand >= 0);
                if (!s0_do_los) {
                    st_.human_los = false;
                    st_.human_los_enemy = -1;
                }
            }

            // Gentle survival ramp while human stays alive outside own spawn.
            if (valid_pos && st_.spawn_valid[0] &&
                versus_recon_dist3(pos, st_.spawn[0]) > 140.0f) {
                ++st_.human_alive_frames;
                if (st_.human_alive_frames >= 900u) {
                    st_.human_alive_frames = 0u;
                    if (st_.skill_mode == 0) {
                        st_.skill = std::min(0.95f, st_.skill + 0.02f);
                    }
                }
            }

            if (st_.frame - st_.last_status_log_frame >= 600u) {
                st_.last_status_log_frame = st_.frame;
                log_status = true;
                st_eff = versus_recon_effective_skill_unlocked(st_);
                st_mode = st_.skill_mode;
                st_nav = st_.nav_count;
                versus_recon_count_turf_unlocked(st_, st_turf_a, st_turf_b);
                st_hd = st_.human_deaths;
                st_bd = st_.bravo_deaths;
                st_los_b = st_.los_blocked;
                st_wall_a = st_.wall_avoid;
                st_climbs = st_.climbs;
            }

            ++st_.frame;
        }

        // Execute Slot 0 raycast, special gauge read & button queries outside st_.mu.
        if (s0_do_los) {
            const float ox = pos.x, oy = pos.y + 14.0f, oz = pos.z;
            const float max_d = s0_los_dist - 12.0f;
            bool ok = true;
            if (max_d > 1.0f) {
                ok = !versus_recon_raycast_hit(c, ox, oy, oz,
                                               s0_los_pos.x - ox, (s0_los_pos.y + 14.0f) - oy,
                                               s0_los_pos.z - oz, max_d);
            }
            auto& st_ = versus_recon_bots_state();
            std::lock_guard<std::mutex> lock(st_.mu);
            st_.human_los = ok;
            st_.human_los_enemy = ok ? s0_los_cand : -1;
        }
        if (s0_need_sp) {
            const float sg = versus_recon_get_special_gauge(c, player_ptr);
            auto& st_ = versus_recon_bots_state();
            std::lock_guard<std::mutex> lock(st_.mu);
            st_.bot[0].special_charge = sg;
        }
        if (log_status) {
            log("[sp2] versus recon bots: skill=%.2f (%s) nav=%d turf(A=%u B=%u / %d) deaths(H=%u B=%u) los_blocked=%u wall_avoid=%u climbs=%u",
                st_eff, versus_recon_mode_name(st_mode), st_nav, st_turf_a, st_turf_b, st_nav, st_hd, st_bd, st_los_b, st_wall_a, st_climbs);
        }
        return;
    }

    // Drive slots 1..7 through the local input path using *(player + 0xef8).
    st<uint32_t>(player_ptr + 0x350ull, 0u);
    st<uint8_t>(player_ptr + 0x10e0ull, 1u);
    const uint64_t ai_ptr = ld<uint64_t>(player_ptr + 0xef8ull);
    if (!ai_ptr) return;

    const int32_t main_id = ld<int32_t>(player_ptr + 0x448ull);
    const bool is_slosher   = (main_id >= 3000 && main_id < 4000);
    const bool is_blaster   = (main_id >= 200 && main_id < 300);
    const bool is_roller    = (main_id >= 1000 && main_id < 2000);
    const bool is_charger   = (main_id >= 2000 && main_id < 3000);
    const bool is_splatling = (main_id >= 4000 && main_id < 5000);
    const bool is_dualies   = (main_id >= 5000 && main_id < 6000);
    const bool is_brella    = (main_id >= 6000 && main_id < 7000);
    const bool is_pro       = (main_id == 70);

    auto calc_fire_range = [&]() -> float {
        return versus_recon_calc_fire_range(main_id);
    };
    auto calc_engage_range = [&](float /*eff*/) -> float {
        return std::max(calc_fire_range(), 280.0f);
    };

    struct EnemyCand {
        int32_t slot;
        float dist;
        VersusReconVec3 pos;
    };
    EnemyCand cands[4]{};
    int cand_count = 0;
    bool do_raycast = false;
    bool check_flank_clear = false;
    float mv_dx = 0.0f, mv_dz = 1.0f;
    bool has_mv_dir = false;
    float goal_dx = 0.0f, goal_dz = 1.0f;
    bool has_goal_dir = false;
    int snap_flank_sign = 1;
    int snap_climb_timer = 0;
    int snap_climb_cooldown = 0;
    uint32_t snap_flank_timer = 0;
    uint64_t snap_frame = 0;
    bool snap_nav_baked = false;
    bool need_sp_read = false;
    float cur_sp_gauge = 0.0f;
    int32_t cur_sp_timer = 0;

    // Phase 1: snapshot candidate enemies and movement direction under lock (never hold mutex across guest raycasts).
    bool retry_loaded_nav = false;
    char retry_map[64]{};
    uint32_t retry_nodes = 0u, retry_edges = 0u;
    {
        auto& st_ = versus_recon_bots_state();
        std::lock_guard<std::mutex> lock(st_.mu);
        if (!st_.nav_baked && !st_.nav_retry_done && slot == 1u) {
            st_.nav_retry_done = true;
            retry_loaded_nav = versus_recon_load_baked_nav(st_);
            if (retry_loaded_nav) {
                std::strncpy(retry_map, st_.nav_map_name, sizeof(retry_map) - 1u);
                retry_nodes = static_cast<uint32_t>(st_.nav_count);
                retry_edges = st_.nav_edge_count;
            }
        }
        snap_frame = st_.frame;
        if (slot == 1u && st_.nav_baked && (snap_frame % 480u) == 0u) {
            const uint32_t ec = std::min<uint32_t>(st_.nav_edge_count, static_cast<uint32_t>(kVersusReconMaxNavEdges));
            for (uint32_t e = 0; e < ec; ++e) {
                if (st_.nav_edge_bad[e] > 0u) --st_.nav_edge_bad[e];
            }
        }
        snap_nav_baked = st_.nav_baked;
        const float base_skill = versus_recon_effective_skill_unlocked(st_);
        const float eff = (slot >= 4u) ? base_skill : std::clamp(0.35f + 0.45f * base_skill, 0.10f, 0.95f);
        const float engage_range = calc_engage_range(eff);
        const auto& b = st_.bot[slot];
        snap_flank_sign = (b.flank_sign >= 0) ? 1 : -1;
        snap_climb_timer = b.climb_timer;
        snap_climb_cooldown = b.climb_cooldown;
        snap_flank_timer = b.flank_timer;
        cur_sp_gauge = b.special_charge;
        cur_sp_timer = b.cached_sp_timer;
        need_sp_read = ((snap_frame % 8u) == 0u) || (b.cached_sp_timer > 0) ||
                       (b.special_pulse > 0u) || (b.special_charge >= 0.95f);

        // Round-robin: 2 bots/frame cast LOS (hurt bots get priority) — cuts acquisition latency in half!
        const bool is_hurt_prio = (b.hurt_react_timer > 0u) && (st_.hurt_ray_frame != snap_frame);
        const bool is_rr_turn = is_hurt_prio ||
            (slot == ((snap_frame * 2u) % 7u) + 1u) ||
            (slot == ((snap_frame * 2u + 1u) % 7u) + 1u);
        if (is_hurt_prio && valid_pos) {
            st_.hurt_ray_frame = snap_frame;
        }
        do_raycast = valid_pos && is_rr_turn;
        check_flank_clear = !snap_nav_baked && valid_pos && is_rr_turn &&
                            (snap_flank_timer > 0u) && (snap_climb_timer == 0);
        if (do_raycast || check_flank_clear) {
            for (int j = 0; j < 8; ++j) {
                if (static_cast<uint32_t>(j) == slot) continue;
                if (st_.team[j] == team) continue;
                if (st_.seen_frame[j] == 0 || snap_frame - st_.seen_frame[j] > 60u) continue;
                const float dx = st_.pos[j].x - pos.x;
                const float dy = st_.pos[j].y - pos.y;
                const float dz = st_.pos[j].z - pos.z;
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d <= engage_range && cand_count < 4) {
                    cands[cand_count++] = EnemyCand{j, d, st_.pos[j]};
                }
            }
            // Sort nearest-first (tiny insertion sort, max 4 items).
            for (int i = 1; i < cand_count; ++i) {
                const EnemyCand key = cands[i];
                int k = i - 1;
                while (k >= 0 && cands[k].dist > key.dist) {
                    cands[k + 1] = cands[k];
                    --k;
                }
                cands[k + 1] = key;
            }

            if (snap_nav_baked && cand_count == 0) {
                // Baked nav handles geometry: skip raycast entirely when no enemy is in engage_range!
                do_raycast = false;
            } else if (!snap_nav_baked) {
                VersusReconVec3 goal_target = b.has_waypoint ? b.waypoint : pos;
                if (cand_count > 0) {
                    goal_target = cands[0].pos;
                }
                const float gdx = goal_target.x - pos.x;
                const float gdz = goal_target.z - pos.z;
                const float glen = std::sqrt(gdx * gdx + gdz * gdz);
                if (glen > 0.5f) {
                    goal_dx = gdx / glen;
                    goal_dz = gdz / glen;
                    has_goal_dir = true;
                }

                const VersusReconVec3 mv_target = (b.flank_timer > 0u) ? b.flank_wp : goal_target;
                const float dx = mv_target.x - pos.x;
                const float dz = mv_target.z - pos.z;
                const float hlen = std::sqrt(dx * dx + dz * dz);
                if (hlen > 0.5f) {
                    mv_dx = dx / hlen;
                    mv_dz = dz / hlen;
                    has_mv_dir = true;
                }
            }
        }
    }

    // Phase 2: execute AT MOST 1 native collision raycast per frame (outside mutex).
    if (retry_loaded_nav) {
        log("[sp2] versus recon bots: lazy-loaded nav %s.nav (nodes=%u edges=%u)",
            retry_map, retry_nodes, retry_edges);
    }
    bool new_has_los = false;
    int32_t new_los_enemy = -1;
    bool any_los_blocked = false;
    bool new_wall_ahead = false;
    bool new_start_climb = false;
    float new_climb_dx = 0.0f;
    float new_climb_dz = 0.0f;
    bool new_flank = false;
    int new_flank_sign = snap_flank_sign;
    bool new_cancel_flank = false;
    VersusReconVec3 new_flank_wp{};

    if (do_raycast) {
        const float ox = pos.x;
        const float oy = pos.y + 14.0f;
        const float oz = pos.z;
        const int max_checks = snap_nav_baked ? std::min(cand_count, 2) : cand_count;
        for (int i = 0; i < max_checks; ++i) {
            const float edx = cands[i].pos.x - ox;
            const float edy = (cands[i].pos.y + 14.0f) - oy;
            const float edz = cands[i].pos.z - oz;
            const float max_d = cands[i].dist - 12.0f;
            if (max_d <= 1.0f) {
                new_has_los = true;
                new_los_enemy = cands[i].slot;
                break;
            }
            const bool blocked = versus_recon_raycast_hit(c, ox, oy, oz, edx, edy, edz, max_d);
            if (!blocked) {
                new_has_los = true;
                new_los_enemy = cands[i].slot;
                break;
            }
            any_los_blocked = true;
        }

        // Only run forward/high/5-ray wall feelers in runtime self-learning fallback (nav_baked == false).
        if (!snap_nav_baked && has_mv_dir && snap_climb_timer == 0) {
            const float fx = pos.x;
            const float fy_low = pos.y + 10.0f;
            const float fz = pos.z;
            new_wall_ahead = versus_recon_raycast_hit(c, fx, fy_low, fz, mv_dx, 0.0f, mv_dz, 40.0f);
            if (new_wall_ahead) {
                bool can_climb = false;
                if (!new_has_los && snap_climb_cooldown == 0) {
                    const bool high_hit = versus_recon_raycast_hit(c, fx, pos.y + 75.0f, fz, mv_dx, 0.0f, mv_dz, 60.0f);
                    if (!high_hit) {
                        can_climb = true;
                        new_start_climb = true;
                        new_climb_dx = mv_dx;
                        new_climb_dz = mv_dz;
                    }
                }
                if (!can_climb) {
                    const float base_dx = has_goal_dir ? goal_dx : mv_dx;
                    const float base_dz = has_goal_dir ? goal_dz : mv_dz;
                    const int sgn = snap_flank_sign;
                    const float angles_deg[5] = {
                        static_cast<float>(sgn * 45),
                        static_cast<float>(sgn * 90),
                        static_cast<float>(-sgn * 45),
                        static_cast<float>(-sgn * 90),
                        180.0f,
                    };
                    const int angle_signs[5] = {sgn, sgn, -sgn, -sgn, sgn};
                    constexpr float kDegToRad = 3.14159265f / 180.0f;

                    float pick_dx = -base_dx;
                    float pick_dz = -base_dz;
                    int pick_sign = sgn;
                    const float fy_fan = pos.y + 12.0f;
                    for (int k = 0; k < 5; ++k) {
                        const float rad = angles_deg[k] * kDegToRad;
                        const float cs = std::cos(rad);
                        const float sn = std::sin(rad);
                        const float rdx = base_dx * cs - base_dz * sn;
                        const float rdz = base_dx * sn + base_dz * cs;
                        const bool hit = versus_recon_raycast_hit(c, fx, fy_fan, fz, rdx, 0.0f, rdz, 95.0f);
                        if (!hit) {
                            pick_dx = rdx;
                            pick_dz = rdz;
                            pick_sign = angle_signs[k];
                            break;
                        }
                    }
                    new_flank_wp = VersusReconVec3{
                        pos.x + pick_dx * 180.0f,
                        pos.y,
                        pos.z + pick_dz * 180.0f,
                    };
                    new_flank_sign = pick_sign;
                    new_flank = true;
                }
            }
        }
    }

    if (check_flank_clear && has_goal_dir && !new_flank) {
        const bool goal_blocked = versus_recon_raycast_hit(c, pos.x, pos.y + 12.0f, pos.z, goal_dx, 0.0f, goal_dz, 90.0f);
        if (!goal_blocked) {
            new_cancel_flank = true;
        }
    }

    if (need_sp_read) {
        cur_sp_gauge = versus_recon_get_special_gauge(c, player_ptr);
        cur_sp_timer = versus_recon_get_special_timer(c, player_ptr);
    }

    VersusReconVec3 target = pos;
    float stop_radius = 1.0f;
    float aim_x = 0.0f, aim_z = 1.0f;
    float target_pitch = 0.0f; // Verified from main_01192B6C -> main_01192874 (ai+0x28): positive aims UP.
    float out_pitch = 0.0f;
    uint8_t btn_shoot = 0u;   // +0x2d (0x01 -> cPadIdx_ZR, Main Shoot)
    uint8_t btn_jump = 0u;    // +0x2c (0x08 -> cPadIdx_B, Jump)
    uint8_t btn_sub = 0u;     // +0x2e (0x02 -> cPadIdx_R, Sub Weapon)
    uint8_t btn_squid = 0u;   // +0x2f (0x10 -> cPadIdx_ZL, Squid / Submerge)
    uint8_t btn_special = 0u; // +0x33 (bots18: patched code_328.cpp L_FF4328 -> w26)

    // Real HP read from *(player + 0x1000) -> +0x30 (damage out of 1000).
    const int hp = versus_recon_read_hp(player_ptr);

    bool log_active = false;
    bool log_time_up = false;
    bool log_sp_full = false;
    bool log_special_activated = false;
    int32_t act_sp_id = -1;
    int32_t act_sp_timer = 0;
    uint32_t act_sp_total = 0u;
    bool write_sp_gauge = false;
    float new_sp_gauge = 0.0f;
    bool try_launch_tenta = false;
    bool log_tenta_probe = false;
    uint8_t tenta_target_count = 0u;
    uint64_t tenta_targets[4]{};
    bool do_stuck_feeler = false;
    float feeler_hx = 0.0f, feeler_hz = 1.0f;
    int8_t feeler_fallback_sign = 1;
    float tu_alpha = 50.0f, tu_bravo = 50.0f;
    uint32_t tu_aspl = 0u, tu_bspl = 0u, tu_sp = 0u;
    VersusReconVec3 s0{}, s1{};

    // Phase 3: update bot memory and choose actions using cached LOS & wall feelers.
    {
        auto& st_ = versus_recon_bots_state();
        std::lock_guard<std::mutex> lock(st_.mu);
        const uint64_t f = st_.frame;
        if (slot == 1u && !st_.match_finished) {
            if (st_.match_frames_left > 0u) {
                --st_.match_frames_left;
            }
            if (st_.match_frames_left == 0u) {
                // Compute final turf percentages BEFORE setting match_finished = true!
                versus_recon_compute_turf_pct_unlocked(st_, st_.final_alpha_pct, st_.final_bravo_pct);
                st_.match_finished = true;
                log_time_up = true;
                tu_alpha = st_.final_alpha_pct;
                tu_bravo = st_.final_bravo_pct;
                tu_aspl = st_.bravo_deaths;
                tu_bspl = st_.alpha_deaths;
                tu_sp = st_.specials_used;
            }
        }
        if (slot == 4u && !st_.spawn_valid[1] && valid_pos) {
            st_.spawn[1] = pos;
            st_.spawn_valid[1] = true;
        }
        versus_recon_track_player(st_, slot, team, pos, valid_pos);
        st_.last_hp[slot] = hp;
        st_.player_ptrs[slot] = player_ptr;

        if (st_.match_finished) {
            auto& bf = st_.bot[slot];
            bf.last_tx = pos.x;
            bf.last_tz = pos.z;
            bf.last_state = 0u;
            if (bf.special_pulse > 0u) --bf.special_pulse;
            if (bf.special_active_timer > 0u) --bf.special_active_timer;
            target = pos;
            stop_radius = 50.0f;
            btn_shoot = 0u;
            btn_sub = 0u;
            btn_squid = 0u;
            btn_jump = 0u;
            btn_special = 0u;
        } else {

        const float base_skill = versus_recon_effective_skill_unlocked(st_);
        const float eff = (slot >= 4u) ? base_skill : std::clamp(0.35f + 0.45f * base_skill, 0.10f, 0.95f);

        auto& b = st_.bot[slot];
        b.active = true;
        if (b.rng == 0u) b.rng = 0x9e3779b9u ^ (slot * 0x85ebca6bu + 17u);
        if (b.sub_cd_frames > 0u) --b.sub_cd_frames;
        if (b.dodge_cd_frames > 0u) --b.dodge_cd_frames;
        if (b.jump_pulse_frames > 0u) --b.jump_pulse_frames;
        if (b.dodge_roll_frames > 0u) --b.dodge_roll_frames;
        if (b.climb_cooldown > 0) --b.climb_cooldown;
        if (b.slide_timer > 0u) --b.slide_timer;
        if (b.turn_swim_timer > 0u) --b.turn_swim_timer;
        if (b.hurt_react_timer > 0u) --b.hurt_react_timer;
        if (b.swim_strafe_timer > 0u) --b.swim_strafe_timer;
        if (b.shark_cd > 0u) --b.shark_cd;
        if (b.special_pulse > 0u) --b.special_pulse;
        if (b.special_cd > 0u) --b.special_cd;
        b.main_weapon_id = main_id;

        // Instant turn-on-damage reaction.
        const bool took_damage = (hp < b.prev_hp - 15);
        if (took_damage) {
            b.hurt_react_timer = 35u;
            b.strafe_dir = -b.strafe_dir;
            b.shark_timer = 0u;
        }
        b.prev_hp = hp;

        if (do_raycast) {
            b.has_los = new_has_los;
            b.los_enemy = new_los_enemy;
            b.wall_ahead = new_wall_ahead;
            if (any_los_blocked) ++st_.los_blocked;
            if (new_start_climb && b.climb_timer == 0 && b.climb_cooldown == 0) {
                b.climb_timer = 55;
                b.climb_finish_timer = 0;
                b.climb_dx = new_climb_dx;
                b.climb_dz = new_climb_dz;
                b.climb_start_y = pos.y;
                b.climb_last_y = pos.y;
                b.climb_stall_frames = 0;
                b.climb_cooldown = 260;
                b.flank_timer = 0u;
                b.has_smooth_mv = false;
                ++st_.climbs;
            } else if (new_flank) {
                b.flank_wp = new_flank_wp;
                b.flank_sign = new_flank_sign;
                b.flank_timer = 135u;
                ++st_.wall_avoid;
            }
        }

        if (b.flank_timer > 0u) {
            --b.flank_timer;
            if (valid_pos && (versus_recon_dist3(pos, b.flank_wp) < 35.0f || new_cancel_flank)) {
                b.flank_timer = 0u;
            }
        }

        if (b.has_last_pos && valid_pos) {
            const float mx = pos.x - b.last_pos.x;
            const float mz = pos.z - b.last_pos.z;
            const float mv2 = mx * mx + mz * mz;
            const float thresh2 = st_.nav_baked ? 9.0f : 0.64f;
            if (mv2 < thresh2) ++b.stuck_frames;
            else b.stuck_frames = 0u;

            // Fast 6-frame corner slide detection while moving.
            if (b.climb_timer == 0 && b.climb_finish_timer == 0 &&
                b.refill_timer == 0u && b.shark_timer == 0u) {
                if (mv2 < 1.35f * 1.35f) { // < 1.35f per frame
                    ++b.slow_frames;
                    if (b.slow_frames >= 6u) {
                        b.slide_timer = 16u;
                        b.slow_frames = 0u;
                        b.has_smooth_mv = false;
                        b.slide_sign = static_cast<int8_t>(-b.slide_sign);
                        do_stuck_feeler = true;
                        feeler_fallback_sign = b.slide_sign;
                    }
                } else {
                    b.slow_frames = 0u;
                }
            } else {
                b.slow_frames = 0u;
            }
        }
        if (valid_pos) {
            b.last_pos = pos;
            b.has_last_pos = true;
        }

        VersusReconVec3 center = pos;
        if (st_.spawn_valid[0] && st_.spawn_valid[1]) {
            center = VersusReconVec3{
                0.5f * (st_.spawn[0].x + st_.spawn[1].x),
                0.5f * (st_.spawn[0].y + st_.spawn[1].y),
                0.5f * (st_.spawn[0].z + st_.spawn[1].z),
            };
        } else if (st_.spawn_valid[0]) {
            center = st_.spawn[0];
        } else if (st_.spawn_valid[1]) {
            center = st_.spawn[1];
        }

        const float fire_range = calc_fire_range();
        const float engage_range = calc_engage_range(eff);
        int closest_enemy = -1;
        float closest_d2 = 640.0f * 640.0f;
        float closest_eff_d = 640.0f;
        int nearest_alive_enemy = -1;
        float nearest_alive_d2 = 1e30f;
        for (int j = 0; j < 8; ++j) {
            if (static_cast<uint32_t>(j) == slot) continue;
            if (st_.team[j] == team) continue;
            if (st_.seen_frame[j] == 0 || f - st_.seen_frame[j] > 60u) continue;
            const float dx = st_.pos[j].x - pos.x;
            const float dy = st_.pos[j].y - pos.y;
            const float dz = st_.pos[j].z - pos.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            const float d = std::sqrt(d2);
            const bool wounded = (st_.last_hp[j] > 0 && st_.last_hp[j] < 550);
            const float eff_d = std::max(0.0f, d - (wounded ? 140.0f : 0.0f));
            if (d <= 640.0f && eff_d < closest_eff_d) {
                closest_eff_d = eff_d;
                closest_d2 = d2;
                closest_enemy = j;
            }
            if (d2 < nearest_alive_d2) {
                nearest_alive_d2 = d2;
                nearest_alive_enemy = j;
            }
        }

        // CRITICAL RULE: Only engage (aim & fire) an enemy when cached LOS is clear!
        int los_target = -1;
        float los_d2 = engage_range * engage_range;
        if (b.has_los && b.los_enemy >= 0 && b.los_enemy < 8) {
            const int j = b.los_enemy;
            if (static_cast<uint32_t>(j) != slot && st_.team[j] != team &&
                st_.seen_frame[j] != 0 && f - st_.seen_frame[j] <= 60u) {
                const float dx = st_.pos[j].x - pos.x;
                const float dy = st_.pos[j].y - pos.y;
                const float dz = st_.pos[j].z - pos.z;
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 <= engage_range * engage_range) {
                    los_target = j;
                    los_d2 = d2;
                }
            }
        }

        if (los_target != b.last_target) {
            b.last_target = los_target;
            if (los_target >= 0) {
                b.reaction_frames = static_cast<int32_t>((1.0f - eff) * 24.0f);
            } else {
                b.reaction_frames = 0;
            }
        } else if (b.reaction_frames > 0) {
            --b.reaction_frames;
        }
        if (los_target < 0) {
            b.charger_charge_frames = 0u;
            b.charger_release_frames = 0u;
        }

        bool is_combat_aim = false;
        if (b.climb_timer > 0) {
            b.shark_timer = 0u;
            // Active wall climb state: 18f paint wall aiming UP (+0.65 rad), then 37f squid climb + hop onto ledge.
            if (valid_pos && pos.y > b.climb_start_y + 28.0f) {
                b.climb_timer = 0;
                b.climb_finish_timer = 10;
                target = VersusReconVec3{
                    pos.x + b.climb_dx * 45.0f,
                    pos.y,
                    pos.z + b.climb_dz * 45.0f,
                };
                stop_radius = 1.0f;
                aim_x = b.climb_dx;
                aim_z = b.climb_dz;
                target_pitch = -0.10f;
            } else if (b.climb_timer > 37) {
                // First 18 frames: paint wall ahead aiming UP (verified Rival wall-paint pitch +0.35).
                target = VersusReconVec3{
                    pos.x + b.climb_dx * 35.0f,
                    pos.y,
                    pos.z + b.climb_dz * 35.0f,
                };
                stop_radius = 1.0f;
                aim_x = b.climb_dx;
                aim_z = b.climb_dz;
                target_pitch = 0.35f;
                btn_shoot = 1u;
                btn_squid = 0u;
                btn_jump = 0u;
                --b.climb_timer;
            } else {
                // Remaining 37 frames: squid swim up the wall, hop onto the ledge.
                target = VersusReconVec3{
                    pos.x + b.climb_dx * 65.0f,
                    pos.y,
                    pos.z + b.climb_dz * 65.0f,
                };
                stop_radius = 1.0f;
                aim_x = b.climb_dx;
                aim_z = b.climb_dz;
                target_pitch = 0.35f;
                btn_squid = 1u;
                btn_shoot = 0u;
                if (valid_pos && pos.y <= b.climb_last_y + 0.1f) ++b.climb_stall_frames;
                else b.climb_stall_frames = 0;
                if (valid_pos) b.climb_last_y = pos.y;
                if (b.climb_timer <= 12) {
                    btn_jump = 1u;
                } else if (b.climb_stall_frames >= 16) {
                    btn_jump = 1u;
                    b.climb_stall_frames = 0;
                }
                --b.climb_timer;
                if (b.climb_timer == 0 && valid_pos && pos.y < b.climb_start_y + 15.0f) {
                    if (st_.nav_baked && b.nav_next_edge >= 0 &&
                        static_cast<uint32_t>(b.nav_next_edge) < st_.nav_edge_count) {
                        auto& bad = st_.nav_edge_bad[b.nav_next_edge];
                        bad = static_cast<uint8_t>(std::min<int>(3, static_cast<int>(bad) + 2));
                    }
                    b.nav_next_edge = -1;
                    b.nav_next_node = -1;
                    b.nav_goal_node = -1;
                }
            }
        } else if (b.climb_finish_timer > 0) {
            target = VersusReconVec3{
                pos.x + b.climb_dx * 45.0f,
                pos.y,
                pos.z + b.climb_dz * 45.0f,
            };
            stop_radius = 1.0f;
            aim_x = b.climb_dx;
            aim_z = b.climb_dz;
            target_pitch = -0.10f;
            --b.climb_finish_timer;
        } else if (los_target >= 0) {
            is_combat_aim = true;
            b.shark_timer = 0u;
            const VersusReconVec3 ep = st_.pos[los_target];
            const VersusReconVec3 ev = st_.vel[los_target];
            const float dist = std::sqrt(los_d2);
            const float lead = is_charger ? 0.0f : (std::clamp(dist / 22.0f, 0.0f, 14.0f) * eff);
            const float arc_dy = is_charger ? 0.0f : (dist * 0.00035f);
            const float chest_y = is_charger ? 10.0f : 12.0f;
            const VersusReconVec3 aim_pt{
                ep.x + ev.x * lead,
                ep.y + chest_y + arc_dy + ev.y * lead * 0.5f,
                ep.z + ev.z * lead,
            };

            const float dx = aim_pt.x - pos.x;
            const float dy = aim_pt.y - (pos.y + chest_y);
            const float dz = aim_pt.z - pos.z;
            const float hlen = std::sqrt(dx * dx + dz * dz);
            // Organic damped random-walk micro-corrections scaled by (1 - eff) * 0.07f (tighter for Chargers).
            const float err_scale = (1.0f - eff) * (is_charger ? 0.035f : 0.07f);
            b.aim_err_x = b.aim_err_x * 0.88f + versus_recon_frand(b.rng) * err_scale;
            b.aim_err_y = b.aim_err_y * 0.88f + versus_recon_frand(b.rng) * err_scale;
            float want_hx = 0.0f, want_hz = 1.0f;
            if (hlen > 0.001f) {
                want_hx = dx / hlen;
                want_hz = dz / hlen;
                float hx = want_hx + b.aim_err_x;
                float hz = want_hz + b.aim_err_x * 0.65f;
                const float nhlen = std::sqrt(hx * hx + hz * hz);
                if (nhlen > 0.001f) {
                    aim_x = hx / nhlen;
                    aim_z = hz / nhlen;
                }
                const float pitch_arc = is_slosher ? 0.04f : 0.0f;
                target_pitch = std::clamp(
                    versus_recon_rival_pitch(dy, hlen) + b.aim_err_y * 0.35f + pitch_arc,
                    -1.0f, 1.0f);
            } else {
                target_pitch = (dy >= 0.0f) ? 1.0f : -1.0f;
            }

            // Weapon-class aggressive ideal engagement distance.
            float ideal_min = 75.0f;
            float ideal_max = 135.0f;
            if (is_roller) {
                ideal_min = 25.0f; ideal_max = 65.0f;
            } else if (main_id == 0 || main_id == 10 || main_id == 20 || main_id == 5000) {
                ideal_min = 50.0f; ideal_max = 95.0f;
            } else if (main_id == 70 || main_id == 4000) {
                ideal_min = 120.0f; ideal_max = 185.0f;
            } else if (is_charger) {
                ideal_min = 180.0f; ideal_max = 285.0f;
            }

            const bool outside_fire_range = (dist > fire_range);

            // Close-in rush when enemy is visible but outside authentic weapon reach!
            if (b.flank_timer > 0u) {
                target = b.flank_wp;
                stop_radius = 1.0f;
            } else if (outside_fire_range) {
                target = ep;
                if (st_.nav_count >= 2 && valid_pos) {
                    const int start_node = versus_recon_nav_nearest_floor(st_, pos);
                    const int goal_node = versus_recon_nav_nearest(st_, ep);
                    bool arrived_hop = false;
                    if (b.nav_next_node >= 0 && b.nav_next_node < st_.nav_count) {
                        const float hdx = st_.nav_nodes[b.nav_next_node].x - pos.x;
                        const float hdz = st_.nav_nodes[b.nav_next_node].z - pos.z;
                        arrived_hop = (hdx * hdx + hdz * hdz <= 42.0f * 42.0f);
                    }
                    if (b.nav_next_node < 0 || b.nav_next_node >= st_.nav_count ||
                        arrived_hop || (f - b.nav_refresh_frame >= 24u)) {
                        uint8_t eflags = 0u, eflags2 = 0u;
                        int eidx = -1, hop2 = -1;
                        const int next_node = versus_recon_find_next_hop(
                            st_, start_node, goal_node, &eflags, &eidx, &hop2, &eflags2);
                        b.nav_next_node = next_node;
                        b.nav_next_node2 = hop2;
                        b.nav_next_edge = static_cast<int16_t>(eidx);
                        b.nav_next_flags = eflags;
                        b.nav_next_flags2 = eflags2;
                        b.nav_refresh_frame = static_cast<uint32_t>(f);
                    }
                    if (b.nav_next_node >= 0 && b.nav_next_node < st_.nav_count) {
                        const VersusReconVec3 hop = st_.nav_nodes[b.nav_next_node];
                        target = st_.nav_baked
                            ? versus_recon_smooth_hop(st_, pos, b.nav_next_node, b.nav_next_flags,
                                                      b.nav_next_node2, b.nav_next_flags2)
                            : hop;
                    }
                }
                stop_radius = 1.0f;
            } else {
                target = ep;
                stop_radius = 1.0f;
                if (eff >= 0.35f && hlen > 0.001f) {
                    if (f >= b.strafe_flip_frame) {
                        b.strafe_dir = -b.strafe_dir;
                        const uint32_t span = 35u + static_cast<uint32_t>((b.rng >> 16) % 51u); // 35..85f
                        b.rng = b.rng * 1664525u + 1013904223u;
                        b.strafe_flip_frame = static_cast<uint32_t>(f) + span;
                        if (eff >= 0.55f && !is_roller && !is_charger) {
                            b.swim_strafe_timer = 12u;
                        }
                    }
                    const float ex = dx / hlen;
                    const float ez = dz / hlen;
                    const float px = -ez;
                    const float pz = ex;
                    float push_x = 0.0f, push_z = 0.0f;
                    const bool target_wounded = (st_.last_hp[los_target] > 0 && st_.last_hp[los_target] < 450);
                    if (is_roller && hlen > 65.0f) {
                        push_x = ex * 55.0f;
                        push_z = ez * 55.0f;
                    } else if (target_wounded && hlen > ideal_min) {
                        // Relentless finish-the-kill push toward ideal_min.
                        push_x = ex * 48.0f;
                        push_z = ez * 48.0f;
                    } else if (hlen < ideal_min) {
                        push_x = -ex * 42.0f;
                        push_z = -ez * 42.0f;
                    } else if (hlen > ideal_max) {
                        push_x = ex * 42.0f;
                        push_z = ez * 42.0f;
                    }
                    const float strafe_scale = (is_roller && hlen > 65.0f) ? 20.0f : 75.0f;
                    const VersusReconVec3 desired{
                        pos.x + push_x + px * static_cast<float>(b.strafe_dir) * strafe_scale,
                        pos.y,
                        pos.z + push_z + pz * static_cast<float>(b.strafe_dir) * strafe_scale,
                    };
                    if (st_.nav_baked && st_.nav_count >= 2 && valid_pos) {
                        const int dn = versus_recon_nav_nearest_floor(st_, desired);
                        if (dn >= 0 && dn < st_.nav_count) {
                            const VersusReconVec3& sn = st_.nav_nodes[dn];
                            const float ndx = sn.x - desired.x;
                            const float ndz = sn.z - desired.z;
                            const float ndy = sn.y - desired.y;
                            if (ndx * ndx + ndz * ndz <= 44.0f * 44.0f && ndy >= -90.0f && ndy <= 24.0f) {
                                target = desired; // safe continuous deck or drop-down step!
                            } else {
                                target = sn;      // clamp smoothly toward safe nav node
                            }
                        } else {
                            target = desired;
                        }
                    } else {
                        target = desired;
                    }
                    stop_radius = 1.0f;
                }
            }

            // Weapon-class-aware firing with confirmed clear LOS after reaction delay.
            if (outside_fire_range) {
                // Stop shooting air from 280u: rush in aggressively (swim on friendly ink or fast ink->swim sprint)!
                b.charger_charge_frames = 0u;
                b.charger_release_frames = 0u;
                const int cur_rush_node = (st_.nav_count > 0 && valid_pos) ? versus_recon_nav_nearest(st_, pos) : -1;
                const bool rush_friendly =
                    (cur_rush_node >= 0 && cur_rush_node < kVersusReconMaxNavNodes &&
                     st_.nav_paint_owner[cur_rush_node] == static_cast<uint8_t>(team + 1u));
                if (rush_friendly) {
                    btn_shoot = 0u;
                    btn_squid = 1u;
                } else {
                    if (b.rhythm_timer > 0u) --b.rhythm_timer;
                    if (b.rhythm_timer == 0u) {
                        b.rhythm_swim = !b.rhythm_swim;
                        b.rhythm_timer = b.rhythm_swim ? 18u : 12u;
                    }
                    btn_squid = b.rhythm_swim ? 1u : 0u;
                    btn_shoot = b.rhythm_swim ? 0u : (is_slosher ? (((f % 16u) < 7u) ? 1u : 0u) : 1u);
                }
            } else if (b.swim_strafe_timer > 0u) {
                // Squid-strafe dart: briefly submerge while shifting sideways.
                btn_shoot = 0u;
                btn_squid = 1u;
            } else if (b.reaction_frames <= 0) {
                if (is_slosher) {
                    // CRITICAL: holding ZR on a Slosher only swings once — tap-fire to slosh continuously!
                    btn_shoot = ((f % 16u) < 7u) ? 1u : 0u;
                } else if (is_blaster) {
                    btn_shoot = ((f % 18u) < 9u) ? 1u : 0u;
                } else if (is_roller) {
                    if (dist <= 85.0f) {
                        btn_shoot = 1u; // hold ZR to roll-crush!
                    } else {
                        btn_shoot = ((f % 24u) < 8u) ? 1u : 0u; // flick
                        if ((f % 24u) < 2u) btn_jump = 1u;      // jump-flick
                    }
                } else if (is_charger) {
                    if (cur_sp_timer > 0) {
                        b.charger_charge_frames = 0u;
                        b.charger_release_frames = 0u;
                    } else if (b.charger_release_frames > 0u) {
                        --b.charger_release_frames;
                        btn_shoot = 0u;
                    } else {
                        btn_shoot = 1u;
                        if (b.charger_charge_frames < 120u) ++b.charger_charge_frames;
                        const uint16_t full_charge = (main_id >= 2000 && main_id < 2010) ? 36u
                                                   : (main_id >= 2030 && main_id < 2040) ? 68u
                                                   : 52u;
                        const float cur_hx = b.has_smooth_aim ? b.smooth_aim_x : aim_x;
                        const float cur_hz = b.has_smooth_aim ? b.smooth_aim_z : aim_z;
                        const float cur_pitch = b.has_smooth_aim ? b.aim_pitch : target_pitch;
                        const float aim_dot = cur_hx * want_hx + cur_hz * want_hz;
                        const float pitch_tol = 0.08f + (1.0f - eff) * 0.08f;
                        if (b.charger_charge_frames >= full_charge &&
                            ((aim_dot > 0.985f && std::fabs(cur_pitch - target_pitch) < pitch_tol) ||
                             b.charger_charge_frames >= static_cast<uint16_t>(full_charge + 35u))) {
                            btn_shoot = 0u;
                            b.charger_charge_frames = 0u;
                            b.charger_release_frames = 8u;
                        }
                    }
                    if (b.charger_charge_frames > 0u) {
                        btn_squid = 0u;
                    }
                } else if (is_splatling) {
                    // Charge ZR=1 for 28 frames, release ZR=0 for 36 frames to unleash stream!
                    btn_shoot = ((f % 64u) < 28u) ? 1u : 0u;
                } else if (is_brella) {
                    // Rhythmic burst (auto-pops canopy briefly between bursts).
                    btn_shoot = ((f % 20u) < 12u) ? 1u : 0u;
                } else {
                    // Shooters & Dualies: full-auto ZR=1.
                    btn_shoot = 1u;
                }
            }

            // Aggressive sub-bomb (R) throw in combat.
            if (b.sub_hold_frames > 0u) {
                btn_sub = 1u;
                --b.sub_hold_frames;
            } else if (eff >= 0.45f && b.sub_cd_frames == 0u && b.ink_est > 0.55f &&
                       b.reaction_frames <= 0 && dist >= 130.0f && dist <= 310.0f) {
                b.sub_hold_frames = 3u;
                b.sub_cd_frames = 200u;
                btn_sub = 1u;
            }

            // Dualies dodge-roll pulse (B while strafing) & Shooter jump-shooting pulse.
            if (b.stuck_frames >= 25u) {
                if (!st_.nav_baked) btn_jump = 1u;
                b.strafe_dir = -b.strafe_dir;
                b.stuck_frames = 0u;
            } else if (b.dodge_roll_frames > 0u) {
                btn_jump = 1u;
                --b.dodge_roll_frames;
            } else if (b.jump_pulse_frames > 0u) {
                btn_jump = 1u;
                --b.jump_pulse_frames;
            } else if (is_dualies && eff >= 0.55f && b.dodge_cd_frames == 0u) {
                b.dodge_roll_frames = 1u;
                b.dodge_cd_frames = 70u;
                btn_jump = 1u;
            } else if (!is_roller && !is_charger && eff >= 0.65f && b.dodge_cd_frames == 0u) {
                b.jump_pulse_frames = 1u;
                b.dodge_cd_frames = 55u;
                btn_jump = 1u;
            }
        } else if (closest_enemy >= 0) {
            // Enemy within 520.0f (out of LOS / behind wall): flank straight via baked .nav path!
            if (b.flank_timer > 0u) {
                target = b.flank_wp;
            } else {
                target = st_.pos[closest_enemy];
                if (st_.nav_count >= 2 && valid_pos) {
                    const int start_node = versus_recon_nav_nearest_floor(st_, pos);
                    const int goal_node = versus_recon_nav_nearest(st_, st_.pos[closest_enemy]);
                    bool arrived_hop = false;
                    if (b.nav_next_node >= 0 && b.nav_next_node < st_.nav_count) {
                        const float hdx = st_.nav_nodes[b.nav_next_node].x - pos.x;
                        const float hdz = st_.nav_nodes[b.nav_next_node].z - pos.z;
                        arrived_hop = (hdx * hdx + hdz * hdz <= 42.0f * 42.0f);
                    }
                    if (b.nav_next_node < 0 || b.nav_next_node >= st_.nav_count ||
                        arrived_hop || (f - b.nav_refresh_frame >= 24u)) {
                        uint8_t eflags = 0u, eflags2 = 0u;
                        int eidx = -1, hop2 = -1;
                        const int next_node = versus_recon_find_next_hop(
                            st_, start_node, goal_node, &eflags, &eidx, &hop2, &eflags2);
                        b.nav_next_node = next_node;
                        b.nav_next_node2 = hop2;
                        b.nav_next_edge = static_cast<int16_t>(eidx);
                        b.nav_next_flags = eflags;
                        b.nav_next_flags2 = eflags2;
                        b.nav_refresh_frame = static_cast<uint32_t>(f);
                    }
                    if (b.nav_next_node >= 0 && b.nav_next_node < st_.nav_count) {
                        const VersusReconVec3 hop = st_.nav_nodes[b.nav_next_node];
                        target = st_.nav_baked
                            ? versus_recon_smooth_hop(st_, pos, b.nav_next_node, b.nav_next_flags,
                                                      b.nav_next_node2, b.nav_next_flags2)
                            : hop;
                        if (st_.nav_baked && b.nav_next_flags == 1u &&
                            b.climb_timer == 0 && b.climb_cooldown == 0) {
                            const float cdx = hop.x - pos.x;
                            const float cdz = hop.z - pos.z;
                            const float cd2 = cdx * cdx + cdz * cdz;
                            if (cd2 <= 55.0f * 55.0f && hop.y > pos.y + 20.0f) {
                                const float clen = std::sqrt(cd2);
                                b.climb_dx = (clen > 0.1f) ? (cdx / clen) : 0.0f;
                                b.climb_dz = (clen > 0.1f) ? (cdz / clen) : 1.0f;
                                b.climb_timer = 55;
                                b.climb_finish_timer = 0;
                                b.climb_cooldown = 260;
                                b.climb_start_y = pos.y;
                                b.climb_last_y = pos.y;
                                b.climb_stall_frames = 0;
                                ++st_.climbs;
                            }
                        }
                    }
                }
            }
            stop_radius = 1.0f;
            const float dx = target.x - pos.x;
            const float dz = target.z - pos.z;
            const float len = std::sqrt(dx * dx + dz * dz);
            if (len > 0.001f) {
                aim_x = dx / len;
                aim_z = dz / len;
            }
            target_pitch = -0.10f;
            btn_shoot = 0u;
            // Toss sub-bomb over cover when enemy is close behind cover.
            if (b.sub_hold_frames > 0u) {
                btn_sub = 1u;
                --b.sub_hold_frames;
                const float cdx = st_.pos[closest_enemy].x - pos.x;
                const float cdz = st_.pos[closest_enemy].z - pos.z;
                const float clen = std::sqrt(cdx * cdx + cdz * cdz);
                if (clen > 0.001f) { aim_x = cdx / clen; aim_z = cdz / clen; }
                target_pitch = 0.25f;
            } else if (eff >= 0.45f && b.sub_cd_frames == 0u && b.ink_est > 0.55f &&
                       closest_d2 < 220.0f * 220.0f) {
                b.sub_hold_frames = 3u;
                b.sub_cd_frames = 200u;
                btn_sub = 1u;
                const float cdx = st_.pos[closest_enemy].x - pos.x;
                const float cdz = st_.pos[closest_enemy].z - pos.z;
                const float clen = std::sqrt(cdx * cdx + cdz * cdz);
                if (clen > 0.001f) { aim_x = cdx / clen; aim_z = cdz / clen; }
                target_pitch = 0.25f;
            }
            const uint32_t stuck_limit = st_.nav_baked ? 26u : 25u;
            if (b.stuck_frames >= stuck_limit) {
                if (st_.nav_baked && b.nav_next_edge >= 0 &&
                    static_cast<uint32_t>(b.nav_next_edge) < st_.nav_edge_count) {
                    auto& bad = st_.nav_edge_bad[b.nav_next_edge];
                    bad = static_cast<uint8_t>(std::min<int>(3, static_cast<int>(bad) + 2));
                }
                if (!st_.nav_baked) btn_jump = 1u;
                b.stuck_frames = 0u;
                b.nav_next_edge = -1;
                b.nav_next_node = -1;
                b.nav_next_node2 = -1;
                b.nav_goal_node = -1;
            }
            // Instant glance toward closest enemy when hurt out of LOS.
            if (b.hurt_react_timer > 0u && nearest_alive_enemy >= 0) {
                const float hdx = st_.pos[nearest_alive_enemy].x - pos.x;
                const float hdz = st_.pos[nearest_alive_enemy].z - pos.z;
                const float hlen = std::sqrt(hdx * hdx + hdz * hdz);
                if (hlen > 0.001f) { aim_x = hdx / hlen; aim_z = hdz / hlen; }
            }
            // Signature Splatoon 2 ink -> swim -> pop-up rhythm during flanking.
            const float flk_d = std::sqrt(dx * dx + dz * dz);
            const int cur_flk_node = (st_.nav_count > 0 && valid_pos) ? versus_recon_nav_nearest(st_, pos) : -1;
            const bool flk_friendly =
                (cur_flk_node >= 0 && cur_flk_node < kVersusReconMaxNavNodes &&
                 st_.nav_paint_owner[cur_flk_node] == static_cast<uint8_t>(team + 1u));
            const float ne_dist = (nearest_alive_enemy >= 0) ? std::sqrt(nearest_alive_d2) : 1e9f;
            if (b.shark_timer > 0u) {
                if (ne_dist <= 95.0f) {
                    b.shark_timer = 0u;
                } else {
                    --b.shark_timer;
                    target = pos;
                    stop_radius = 25.0f;
                    btn_shoot = 0u;
                    btn_squid = 1u;
                }
            } else if ((main_id == 1010 || main_id == 5010) && eff >= 0.65f &&
                       b.shark_cd == 0u && ne_dist < 190.0f && ne_dist > 85.0f && flk_friendly) {
                b.shark_timer = 38u;
                b.shark_cd = 260u;
                target = pos;
                stop_radius = 25.0f;
                btn_shoot = 0u;
                btn_squid = 1u;
            } else if (b.sub_hold_frames == 0u && b.climb_timer == 0 && b.climb_finish_timer == 0) {
                if (b.rhythm_timer > 0u) --b.rhythm_timer;
                if (flk_friendly && flk_d > 85.0f) {
                    if (b.rhythm_timer == 0u) {
                        b.rhythm_swim = !b.rhythm_swim;
                        b.rhythm_timer = b.rhythm_swim ? 95u : 10u;
                    }
                    btn_squid = b.rhythm_swim ? 1u : 0u;
                    btn_shoot = b.rhythm_swim ? 0u : (is_slosher ? (((f % 16u) < 7u) ? 1u : 0u)
                                                    : is_charger ? (((f % 18u) < 10u) ? 1u : 0u)
                                                    : 1u);
                } else if (!is_roller) {
                    if (b.rhythm_timer == 0u) {
                        b.rhythm_swim = !b.rhythm_swim;
                        b.rng = b.rng * 1664525u + 1013904223u;
                        const uint16_t j = static_cast<uint16_t>((b.rng >> 16) % 13u);
                        b.rhythm_timer = b.rhythm_swim ? static_cast<uint16_t>(22u + j) : static_cast<uint16_t>(28u + j);
                    }
                    btn_squid = b.rhythm_swim ? 1u : 0u;
                    btn_shoot = b.rhythm_swim ? 0u : (is_slosher ? (((f % 16u) < 7u) ? 1u : 0u)
                                                    : is_charger ? (((f % 18u) < 10u) ? 1u : 0u)
                                                    : 1u);
                } else {
                    btn_shoot = 1u;
                    btn_squid = 0u;
                }
            }
        } else {
            if (st_.nav_baked && st_.nav_count >= 4 && valid_pos) {
                bool reached_goal = false;
                if (b.nav_goal_node >= 0 && b.nav_goal_node < st_.nav_count) {
                    const float gdx = st_.nav_nodes[b.nav_goal_node].x - pos.x;
                    const float gdz = st_.nav_nodes[b.nav_goal_node].z - pos.z;
                    reached_goal = (gdx * gdx + gdz * gdz <= 48.0f * 48.0f);
                }
                if (b.stuck_frames >= 26u) {
                    if (b.nav_next_edge >= 0 &&
                        static_cast<uint32_t>(b.nav_next_edge) < st_.nav_edge_count) {
                        auto& bad = st_.nav_edge_bad[b.nav_next_edge];
                        bad = static_cast<uint8_t>(std::min<int>(3, static_cast<int>(bad) + 2));
                    }
                    b.stuck_frames = 0u;
                    b.nav_goal_node = -1;
                    b.nav_next_node = -1;
                    b.nav_next_node2 = -1;
                    b.nav_next_edge = -1;
                }
                // bots27: Squad Assist check (2v1 / 3v2 collapsing within 650.0f).
                int assist_mate = -1;
                float assist_d2 = 650.0f * 650.0f;
                for (uint32_t o = 1u; o < 8u; ++o) {
                    if (o == slot || st_.team[o] != team) continue;
                    if (st_.seen_frame[o] == 0 || f - st_.seen_frame[o] > 60u) continue;
                    if (st_.bot[o].last_state != 1u) continue;
                    const float adx = st_.pos[o].x - pos.x;
                    const float adz = st_.pos[o].z - pos.z;
                    const float ad2 = adx * adx + adz * adz;
                    if (ad2 < assist_d2) {
                        assist_d2 = ad2;
                        assist_mate = static_cast<int>(o);
                    }
                }
                const bool pivot_to_fight = (assist_mate >= 0) && (b.last_state == 0u) && (f - b.nav_goal_frame >= 60u);
                const bool need_goal =
                    b.nav_goal_node < 0 ||
                    b.nav_goal_node >= st_.nav_count ||
                    (f - b.nav_goal_frame >= 360u) ||
                    pivot_to_fight ||
                    reached_goal;
                if (need_goal) {
                    const uint32_t enemy_team = (team == 0u) ? 1u : 0u;
                    const uint8_t my_owner = static_cast<uint8_t>(team + 1u);
                    float alpha_pct_now = 50.0f, bravo_pct_now = 50.0f;
                    versus_recon_compute_turf_pct_unlocked(st_, alpha_pct_now, bravo_pct_now);
                    const float my_pct = (team == 0u) ? alpha_pct_now : bravo_pct_now;
                    const float opp_pct = (team == 0u) ? bravo_pct_now : alpha_pct_now;
                    const bool urgency_push = (my_pct < opp_pct - 2.0f) || (st_.match_frames_left < 5400u);
                    const bool post_opening = (st_.match_frames_left < 9300u);

                    b.rng = b.rng * 1664525u + 1013904223u;
                    const bool assist_now = (assist_mate >= 0) && (((b.rng >> 16) % 100u) < 80u);
                    // Active Hunter role: slots 1 & 4 (and 2 & 5 when eff >= 0.65); under urgency_push ALL 7 bot slots hunt at 80%!
                    const bool is_hunter = urgency_push ||
                                           (slot == 1u || slot == 4u) ||
                                           ((slot == 2u || slot == 5u) && eff >= 0.65f);
                    const uint32_t hunt_prob = urgency_push ? 80u : 60u;
                    b.rng = b.rng * 1664525u + 1013904223u;
                    const bool hunt_now = !assist_now && is_hunter && nearest_alive_enemy >= 0 && ((b.rng >> 16) % 100u) < hunt_prob;

                    VersusReconVec3 bias = center;
                    if (assist_now) {
                        const VersusReconVec3 mp = st_.pos[assist_mate];
                        const float mx = mp.x - pos.x, mz = mp.z - pos.z;
                        const float ml = std::sqrt(mx * mx + mz * mz);
                        const float lx = (ml > 1.0f) ? (-mz / ml) : 1.0f;
                        const float lz = (ml > 1.0f) ? (mx / ml) : 0.0f;
                        const float side = (slot & 1u) ? 90.0f : -90.0f;
                        bias = VersusReconVec3{mp.x + lx * side, mp.y, mp.z + lz * side};
                    } else if (hunt_now) {
                        bias = st_.pos[nearest_alive_enemy];
                    } else if (st_.spawn_valid[enemy_team]) {
                        const float push = 0.25f + 0.15f * static_cast<float>(slot & 3u);
                        bias = VersusReconVec3{
                            (1.0f - push) * center.x + push * st_.spawn[enemy_team].x,
                            pos.y,
                            (1.0f - push) * center.z + push * st_.spawn[enemy_team].z,
                        };
                        if (st_.spawn_valid[team]) {
                            const float ax = st_.spawn[enemy_team].x - st_.spawn[team].x;
                            const float az = st_.spawn[enemy_team].z - st_.spawn[team].z;
                            const float alen = std::sqrt(ax * ax + az * az);
                            if (alen > 1.0f) {
                                const float rx = -az / alen;
                                const float rz = ax / alen;
                                static constexpr float kLane[8] = {0.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.0f, 1.0f, 0.0f};
                                const float lane_off = kLane[slot] * 260.0f;
                                bias.x += rx * lane_off;
                                bias.z += rz * lane_off;
                            }
                        }
                    }

                    const bool have_axis = st_.spawn_valid[team] && st_.spawn_valid[enemy_team];
                    const float axis_x = have_axis ? (st_.spawn[enemy_team].x - st_.spawn[team].x) : 0.0f;
                    const float axis_z = have_axis ? (st_.spawn[enemy_team].z - st_.spawn[team].z) : 0.0f;
                    const float axis_len2 = axis_x * axis_x + axis_z * axis_z;

                    int best_node = -1;
                    float best_score = -1e30f;
                    for (int k = 0; k < 24; ++k) {
                        b.rng = b.rng * 1664525u + 1013904223u;
                        const int cand = static_cast<int>((b.rng >> 8) % static_cast<uint32_t>(st_.nav_count));
                        const VersusReconVec3& cp = st_.nav_nodes[cand];
                        const float d_bias = versus_recon_dist3(cp, bias);
                        // Turf War paint score (bots27: frontline push after opening 25s).
                        const uint8_t owner = st_.nav_paint_owner[cand];
                        float paint_bonus = 0.0f;
                        if (owner == 0u) {
                            if (post_opening) {
                                float t_axis = 0.5f;
                                if (have_axis && axis_len2 > 1.0f) {
                                    t_axis = ((cp.x - st_.spawn[team].x) * axis_x +
                                              (cp.z - st_.spawn[team].z) * axis_z) / axis_len2;
                                }
                                paint_bonus = (t_axis < 0.35f) ? -1.0f : 1.6f;
                            } else {
                                paint_bonus = 3.0f;
                            }
                        } else if (owner != my_owner) {
                            paint_bonus = post_opening ? 3.4f : 2.4f;
                        } else if (f >= st_.nav_paint_frame[cand] && (f - st_.nav_paint_frame[cand]) < 1800u) {
                            paint_bonus = -1.2f;
                        }
                        // Mid/forward territory + lane proximity bonus.
                        const float terr_bonus = 1.4f * std::max(0.0f, 1.0f - d_bias / 900.0f);
                        // Anti-clump penalty (bots27: shrunk from 220u/-2.8f to 95u/-1.4f for side-by-side squad pushes).
                        float clump_pen = 0.0f;
                        for (uint32_t o = 1u; o < 8u; ++o) {
                            if (o == slot || st_.team[o] != team) continue;
                            const int og = st_.bot[o].nav_goal_node;
                            if (og >= 0 && og < st_.nav_count) {
                                if (versus_recon_dist3(cp, st_.nav_nodes[og]) < 95.0f) {
                                    clump_pen = 1.4f;
                                    break;
                                }
                            }
                        }
                        const float score = paint_bonus + terr_bonus - clump_pen - d_bias * 0.0015f;
                        if (score > best_score) {
                            best_score = score;
                            best_node = cand;
                        }
                    }
                    b.nav_goal_node = (best_node >= 0) ? best_node : 0;
                    b.nav_goal_frame = static_cast<uint32_t>(f);
                    b.nav_next_node = -1;
                    b.nav_next_edge = -1;
                    b.waypoint = st_.nav_nodes[b.nav_goal_node];
                    b.has_waypoint = true;
                }

                bool arrived_hop = false;
                if (b.nav_next_node >= 0 && b.nav_next_node < st_.nav_count) {
                    const float hdx = st_.nav_nodes[b.nav_next_node].x - pos.x;
                    const float hdz = st_.nav_nodes[b.nav_next_node].z - pos.z;
                    arrived_hop = (hdx * hdx + hdz * hdz <= 42.0f * 42.0f);
                }
                if (b.nav_next_node < 0 || b.nav_next_node >= st_.nav_count ||
                    arrived_hop || (f - b.nav_refresh_frame >= 24u)) {
                    const int start_node = versus_recon_nav_nearest_floor(st_, pos);
                    uint8_t eflags = 0u, eflags2 = 0u;
                    int eidx = -1, hop2 = -1;
                    const int next_node = versus_recon_find_next_hop(
                        st_, start_node, b.nav_goal_node, &eflags, &eidx, &hop2, &eflags2);
                    b.nav_next_node = next_node;
                    b.nav_next_node2 = hop2;
                    b.nav_next_edge = static_cast<int16_t>(eidx);
                    b.nav_next_flags = eflags;
                    b.nav_next_flags2 = eflags2;
                    b.nav_refresh_frame = static_cast<uint32_t>(f);
                }

                if (b.nav_next_node >= 0 && b.nav_next_node < st_.nav_count) {
                    const VersusReconVec3 hop = st_.nav_nodes[b.nav_next_node];
                    target = versus_recon_smooth_hop(st_, pos, b.nav_next_node, b.nav_next_flags,
                                                     b.nav_next_node2, b.nav_next_flags2);
                    if (b.nav_next_flags == 1u && b.climb_timer == 0 && b.climb_cooldown == 0) {
                        const float cdx = hop.x - pos.x;
                        const float cdz = hop.z - pos.z;
                        const float cd2 = cdx * cdx + cdz * cdz;
                        if (cd2 <= 55.0f * 55.0f && hop.y > pos.y + 20.0f) {
                            const float clen = std::sqrt(cd2);
                            b.climb_dx = (clen > 0.1f) ? (cdx / clen) : 0.0f;
                            b.climb_dz = (clen > 0.1f) ? (cdz / clen) : 1.0f;
                            b.climb_timer = 55;
                            b.climb_finish_timer = 0;
                            b.climb_cooldown = 260;
                            b.climb_start_y = pos.y;
                            b.climb_last_y = pos.y;
                            b.climb_stall_frames = 0;
                            ++st_.climbs;
                        }
                    }
                } else {
                    target = st_.nav_nodes[b.nav_goal_node];
                }
            } else {
                const float wdx = b.waypoint.x - pos.x;
                const float wdz = b.waypoint.z - pos.z;
                const float wp_d2 = wdx * wdx + wdz * wdz;
                const bool need_wp =
                    !b.has_waypoint ||
                    (f - b.waypoint_frame >= 180u) ||
                    (wp_d2 <= 35.0f * 35.0f) ||
                    (b.stuck_frames >= 25u);
                if (need_wp) {
                    if (b.stuck_frames >= 25u) btn_jump = 1u;
                    VersusReconVec3 anchor = center;
                    const uint32_t enemy_team = (team == 0u) ? 1u : 0u;
                    if (st_.spawn_valid[enemy_team] && ((slot + static_cast<uint32_t>(f / 180u)) % 2u == 0u)) {
                        anchor = VersusReconVec3{
                            0.35f * center.x + 0.65f * st_.spawn[enemy_team].x,
                            pos.y,
                            0.35f * center.z + 0.65f * st_.spawn[enemy_team].z,
                        };
                    }
                    b.waypoint.x = anchor.x + versus_recon_frand(b.rng) * 220.0f;
                    b.waypoint.y = pos.y;
                    b.waypoint.z = anchor.z + versus_recon_frand(b.rng) * 220.0f;
                    b.waypoint_frame = static_cast<uint32_t>(f);
                    b.stuck_frames = 0u;
                    b.has_waypoint = true;
                }

                if (b.flank_timer > 0u) {
                    target = b.flank_wp;
                } else {
                    target = b.waypoint;
                    if (st_.nav_count >= 2 && valid_pos) {
                        const int start_node = versus_recon_nav_nearest_floor(st_, pos);
                        const int goal_node = versus_recon_nav_nearest(st_, b.waypoint);
                        const int next_node = versus_recon_bfs_next(st_, start_node, goal_node);
                        if (next_node >= 0) {
                            target = st_.nav_nodes[next_node];
                        }
                    }
                }
            }

            stop_radius = 1.0f;
            const float dx = target.x - pos.x;
            const float dz = target.z - pos.z;
            const float len = std::sqrt(dx * dx + dz * dz);
            if (len > 0.001f) {
                aim_x = dx / len;
                aim_z = dz / len;
            }
            target_pitch = -0.10f;

            // Signature Splatoon 2 "Ink -> Swim -> Pop-Up" rhythm + Roller/Dualie sharking.
            const float dist_to_goal = (b.has_waypoint)
                ? std::sqrt((b.waypoint.x - pos.x) * (b.waypoint.x - pos.x) +
                            (b.waypoint.z - pos.z) * (b.waypoint.z - pos.z))
                : std::sqrt(dx * dx + dz * dz);
            const int cur_turf_node = (st_.nav_count > 0 && valid_pos) ? versus_recon_nav_nearest(st_, pos) : -1;
            const bool on_friendly_ink =
                (cur_turf_node >= 0 && cur_turf_node < kVersusReconMaxNavNodes &&
                 st_.nav_paint_owner[cur_turf_node] == static_cast<uint8_t>(team + 1u));
            const float ne_dist = (nearest_alive_enemy >= 0) ? std::sqrt(nearest_alive_d2) : 1e9f;
            if (b.shark_timer > 0u) {
                if (ne_dist <= 95.0f) {
                    b.shark_timer = 0u;
                } else {
                    --b.shark_timer;
                    target = pos;
                    stop_radius = 25.0f;
                    btn_shoot = 0u;
                    btn_squid = 1u;
                    target_pitch = -0.10f;
                }
            } else if ((main_id == 1010 || main_id == 5010) && eff >= 0.65f &&
                       b.shark_cd == 0u && ne_dist < 190.0f && ne_dist > 85.0f && on_friendly_ink) {
                b.shark_timer = 38u;
                b.shark_cd = 260u;
                target = pos;
                stop_radius = 25.0f;
                btn_shoot = 0u;
                btn_squid = 1u;
                target_pitch = -0.10f;
            } else if (b.wall_ahead || b.climb_timer != 0 || b.climb_finish_timer != 0) {
                btn_shoot = 0u;
                btn_squid = (b.climb_timer == 0 && b.climb_finish_timer == 0) ? 1u : 0u;
                target_pitch = -0.10f;
            } else if (b.ink_est < 0.35f) {
                btn_shoot = 0u;
                btn_squid = 1u;
                target_pitch = -0.10f;
            } else {
                if (b.rhythm_timer > 0u) --b.rhythm_timer;
                bool swim_now = false;
                if (on_friendly_ink && dist_to_goal > 85.0f) {
                    // Swim smoothly across friendly ink, popping up briefly (~10f every 95f) to re-ink gaps.
                    if (b.rhythm_timer == 0u) {
                        b.rhythm_swim = !b.rhythm_swim;
                        b.rhythm_timer = b.rhythm_swim ? 95u : 10u;
                    }
                    swim_now = b.rhythm_swim;
                } else if (!is_roller) {
                    // Alternate 28..40f forward paint -> 22..34f squid-swim through fresh ink trail.
                    if (b.rhythm_timer == 0u) {
                        b.rhythm_swim = !b.rhythm_swim;
                        b.rng = b.rng * 1664525u + 1013904223u;
                        const uint16_t j = static_cast<uint16_t>((b.rng >> 16) % 13u);
                        b.rhythm_timer = b.rhythm_swim
                            ? static_cast<uint16_t>(22u + j)
                            : static_cast<uint16_t>(28u + j);
                    }
                    swim_now = b.rhythm_swim;
                }
                if (swim_now) {
                    btn_shoot = 0u;
                    btn_squid = 1u;
                    target_pitch = -0.10f;
                } else {
                    btn_shoot = is_slosher ? (((f % 16u) < 7u) ? 1u : 0u)
                              : is_charger ? (((f % 18u) < 10u) ? 1u : 0u)
                              : 1u;
                    btn_squid = 0u;
                    // Aggressive horizontal sine sweep while painting wide turf ahead.
                    if (len > 0.001f) {
                        const float sweep = std::sin(static_cast<float>(f) * 0.11f) * 0.42f;
                        const float cs = std::cos(sweep);
                        const float sn = std::sin(sweep);
                        const float bx = dx / len;
                        const float bz = dz / len;
                        aim_x = bx * cs - bz * sn;
                        aim_z = bx * sn + bz * cs;
                    }
                    target_pitch = -0.22f;
                }
            }
            // Instant glance toward closest enemy if hurt while roaming.
            if (b.hurt_react_timer > 0u && nearest_alive_enemy >= 0) {
                const float hdx = st_.pos[nearest_alive_enemy].x - pos.x;
                const float hdz = st_.pos[nearest_alive_enemy].z - pos.z;
                const float hlen = std::sqrt(hdx * hdx + hdz * hdz);
                if (hlen > 0.001f) { aim_x = hdx / hlen; aim_z = hdz / hlen; }
            }
        }

        // Sharp direction-reversal squid dip, corner slide offset, teammate separation & peripheral glancing.
        if (b.climb_timer == 0 && b.climb_finish_timer == 0 && b.shark_timer == 0u && valid_pos) {
            const float mvx = target.x - pos.x;
            const float mvz = target.z - pos.z;
            const float mvlen = std::sqrt(mvx * mvx + mvz * mvz);
            if (mvlen > 0.5f) {
                const float ndx = mvx / mvlen;
                const float ndz = mvz / mvlen;
                if (los_target < 0 && (b.prev_mv_x != 0.0f || b.prev_mv_z != 0.0f)) {
                    const float rev_dot = ndx * b.prev_mv_x + ndz * b.prev_mv_z;
                    if (rev_dot < -0.25f && eff >= 0.50f) {
                        b.turn_swim_timer = 9u;
                    }
                }
                b.prev_mv_x = ndx;
                b.prev_mv_z = ndz;
                if (do_stuck_feeler) {
                    feeler_hx = ndx;
                    feeler_hz = ndz;
                }

                // Corner slide lateral offset (refined outside lock when do_stuck_feeler triggers).
                if (b.slide_timer > 0u && !do_stuck_feeler) {
                    const float px = -ndz * static_cast<float>(b.slide_sign);
                    const float pz = ndx * static_cast<float>(b.slide_sign);
                    target.x += px * 65.0f;
                    target.z += pz * 65.0f;
                }
            } else {
                do_stuck_feeler = false;
            }
            // Teammate separation (boids): nudge laterally away from teammates within 40.0f XZ.
            for (uint32_t o = 1u; o < 8u; ++o) {
                if (o == slot || st_.team[o] != team) continue;
                if (st_.seen_frame[o] == 0 || f - st_.seen_frame[o] > 30u) continue;
                const float tx = pos.x - st_.pos[o].x;
                const float ty = std::fabs(pos.y - st_.pos[o].y);
                const float tz = pos.z - st_.pos[o].z;
                if (ty >= 30.0f) continue;
                const float d2 = tx * tx + tz * tz;
                if (d2 > 0.01f && d2 < 40.0f * 40.0f) {
                    const float d = std::sqrt(d2);
                    const float push = (40.0f - d) * 1.1f;
                    target.x += (tx / d) * push;
                    target.z += (tz / d) * push;
                }
            }
            // Snappy sub-strafe turn dip.
            if (los_target < 0 && b.turn_swim_timer > 0u) {
                btn_shoot = 0u;
                btn_squid = 1u;
            }
            // Peripheral glancing while squid-swimming in roam (not painting a line).
            if (los_target < 0 && btn_squid == 1u && b.hurt_react_timer == 0u) {
                const VersusReconVec3 look_ref = (nearest_alive_enemy >= 0) ? st_.pos[nearest_alive_enemy] : center;
                const float ldx = look_ref.x - pos.x;
                const float ldz = look_ref.z - pos.z;
                const float llen = std::sqrt(ldx * ldx + ldz * ldz);
                const float alen = std::sqrt(aim_x * aim_x + aim_z * aim_z);
                if (llen > 1.0f && alen > 0.001f) {
                    const float ax = aim_x / alen, az = aim_z / alen;
                    const float bx = ldx / llen, bz = ldz / llen;
                    const float cross = ax * bz - az * bx;
                    const float dot = std::clamp(ax * bx + az * bz, -1.0f, 1.0f);
                    const float ang = std::clamp(std::atan2(cross, dot), -0.32f, 0.32f);
                    const float cs = std::cos(ang), sn = std::sin(ang);
                    aim_x = ax * cs - az * sn;
                    aim_z = ax * sn + az * cs;
                }
            }
        }

        // Track live turf ownership when shooting (pos + ~75u ahead along aim dir within 95u) or moving near a nav node.
        bool painted_new = false;
        if (valid_pos && (btn_shoot == 1u || btn_sub == 1u)) {
            if (versus_recon_mark_turf_unlocked(st_, team, pos, f, 95.0f)) painted_new = true;
            const float alen = std::sqrt(aim_x * aim_x + aim_z * aim_z);
            if (alen > 0.001f) {
                const VersusReconVec3 ahead{
                    pos.x + (aim_x / alen) * 75.0f,
                    pos.y,
                    pos.z + (aim_z / alen) * 75.0f,
                };
                if (versus_recon_mark_turf_unlocked(st_, team, ahead, f, 95.0f)) painted_new = true;
            }
        } else if (valid_pos && b.has_last_pos) {
            if (versus_recon_mark_turf_unlocked(st_, team, pos, f, 85.0f)) painted_new = true;
        }
        // Sync native Special gauge (+0x11a8) & timer/state (+0x11ac) cached outside lock.
        if (need_sp_read) {
            b.special_charge = cur_sp_gauge;
            b.cached_sp_timer = cur_sp_timer;
        }
        if (cur_sp_gauge >= 1.0f && !b.sp_full_logged) {
            b.sp_full_logged = true;
            log_sp_full = true;
            act_sp_id = b.special_id;
        }
        // Gently charge native Special gauge (+0x11a8) by painting new turf nodes (+0.045/flip) + shooting trickle (+0.004/8f).
        if (!st_.match_finished && valid_pos && cur_sp_timer == 0 && cur_sp_gauge < 1.0f) {
            float delta = 0.0f;
            if (painted_new) delta += 0.045f;
            if (btn_shoot == 1u && (f % 8u) == 0u) delta += 0.004f;
            if (delta > 0.0f) {
                new_sp_gauge = std::min(1.0f, cur_sp_gauge + delta);
                b.special_charge = new_sp_gauge;
                cur_sp_gauge = new_sp_gauge;
                write_sp_gauge = true;
            }
        }

        // Feature 3: REAL native Bot Specials via player+0x11a8, player+0x4f0 (L_FF6D14), and player+0x11ac!
        const bool sp_cond = (los_target >= 0) ||
                             (nearest_alive_enemy >= 0 && nearest_alive_d2 < 380.0f * 380.0f) ||
                             (hp > 0 && hp < 520);
        if (cur_sp_gauge >= 0.999f && cur_sp_timer == 0 && !st_.match_finished &&
            b.special_cd == 0u && b.special_pulse == 0u && sp_cond) {
            b.special_pulse = 10u;
        }
        if (cur_sp_timer > 0 && b.prev_sp_timer == 0) {
            b.special_pulse = 0u;
            b.special_cd = 240u;
            b.special_active_timer = 1u;
            b.sp_full_logged = false;
            ++st_.specials_used;
            log_special_activated = true;
            act_sp_id = b.special_id;
            act_sp_timer = cur_sp_timer;
            act_sp_total = st_.specials_used;
        } else if (cur_sp_timer > 0) {
            b.special_pulse = 0u;
            if (b.special_active_timer < 60000u) ++b.special_active_timer;
        } else {
            b.special_active_timer = 0u;
            b.tenta_probe_logged = false;
        }
        b.prev_sp_timer = cur_sp_timer;
        btn_special = (b.special_pulse > 0u && cur_sp_timer == 0) ? 1u : 0u;

        // Active native Special steering & firing while player+0x11ac > 0!
        if (cur_sp_timer > 0) {
            b.charger_charge_frames = 0u;
            b.charger_release_frames = 0u;
            btn_squid = 0u; // don't cancel/stall active Special
            float sdx = aim_x, sdz = aim_z;
            float sdist = 1e9f;
            if (nearest_alive_enemy >= 0) {
                const float ex = st_.pos[nearest_alive_enemy].x - pos.x;
                const float ez = st_.pos[nearest_alive_enemy].z - pos.z;
                const float elen = std::sqrt(ex * ex + ez * ez);
                sdist = elen;
                if (elen > 0.001f) {
                    sdx = ex / elen;
                    sdz = ez / elen;
                }
            }
            if (b.special_id == 0) {
                // Tenta Missiles: aim toward nearest enemy cluster, lock on up to 4 alive enemies & launch via main_005702F8!
                if (!b.tenta_probe_logged) {
                    b.tenta_probe_logged = true;
                    log_tenta_probe = true;
                }
                aim_x = sdx;
                aim_z = sdz;
                btn_shoot = 0u;
                if (b.special_active_timer >= 24u) {
                    tenta_target_count = 0u;
                    for (int e = 0; e < 8 && tenta_target_count < 4u; ++e) {
                        if (static_cast<uint32_t>(e) == slot || st_.team[e] == team) continue;
                        if (st_.seen_frame[e] == 0 || f - st_.seen_frame[e] > 60u) continue;
                        if (st_.player_ptrs[e] >= 0x10000ull) {
                            tenta_targets[tenta_target_count++] = st_.player_ptrs[e];
                        }
                    }
                    try_launch_tenta = (tenta_target_count > 0u);
                }
            } else if (b.special_id == 10) {
                // Ink Storm: aim slightly up (+0.14f pitch) toward enemies/mid; 24f alternating R & ZR hold-release cycle.
                aim_x = sdx;
                aim_z = sdz;
                target_pitch = 0.14f;
                const uint32_t phase = b.special_active_timer % 24u;
                if (phase < 6u) {
                    btn_sub = 1u;
                    btn_shoot = 0u;
                } else if (phase < 12u) {
                    btn_sub = 0u;
                    btn_shoot = 0u;
                } else if (phase < 18u) {
                    btn_sub = 0u;
                    btn_shoot = 1u;
                } else {
                    btn_sub = 0u;
                    btn_shoot = 0u;
                }
            } else if (b.special_id == 4) {
                // Bubble Blower: aim toward enemy/mid and press ZR to blow bubbles.
                aim_x = sdx;
                aim_z = sdz;
                btn_shoot = ((b.special_active_timer % 16u) < 6u) ? 1u : 0u;
            } else if (b.special_id == 7) {
                // Sting Ray: hold ZR tracking nearest enemy (pierces walls!).
                aim_x = sdx;
                aim_z = sdz;
                btn_shoot = 1u;
            } else if (b.special_id == 3) {
                // Baller: roll straight toward nearest enemy and hold ZR when close to detonate!
                if (nearest_alive_enemy >= 0) {
                    target = st_.pos[nearest_alive_enemy];
                    stop_radius = 1.0f;
                    aim_x = sdx;
                    aim_z = sdz;
                }
                btn_shoot = (sdist < 95.0f) ? 1u : 0u;
            } else if (b.special_id == 5 || b.special_id == 6 || b.special_id == 11 ||
                       b.special_id == 12 || b.special_id == 13 || b.special_id == 14 ||
                       b.special_id == 15 || b.special_id == 16) {
                // Bomb Rush variants: aim toward enemy/mid and spam R!
                aim_x = sdx;
                aim_z = sdz;
                btn_sub = ((b.special_active_timer % 10u) < 4u) ? 1u : 0u;
            }
        }

        // Real HP-aware retreat & heal (never override active climb or active Special; finish kill if enemy is also low HP!).
        if (b.climb_timer == 0 && b.climb_finish_timer == 0 && cur_sp_timer == 0) {
            const bool enemy_low_hp = (los_target >= 0 && los_target < 8 && st_.last_hp[los_target] < 450);
            if (b.retreat_timer == 0u && hp > 0 && hp < 320 && eff >= 0.40f && !enemy_low_hp) {
                b.retreat_timer = 45u;
            }
            if (b.retreat_timer > 0u) {
                --b.retreat_timer;
                btn_shoot = 0u;
                btn_squid = 1u;
                if (st_.nav_baked && st_.nav_count >= 2 && valid_pos) {
                    const int cur_node = versus_recon_nav_nearest_floor(st_, pos);
                    const VersusReconVec3 cn = st_.nav_nodes[cur_node];
                    const int ref_enemy = (los_target >= 0) ? los_target : closest_enemy;
                    float ax = 0.0f, az = 0.0f;
                    if (ref_enemy >= 0) {
                        ax = pos.x - st_.pos[ref_enemy].x;
                        az = pos.z - st_.pos[ref_enemy].z;
                    } else if (st_.spawn_valid[team]) {
                        ax = st_.spawn[team].x - pos.x;
                        az = st_.spawn[team].z - pos.z;
                    }
                    const float alen = std::sqrt(ax * ax + az * az);
                    if (alen > 0.001f) {
                        ax /= alen;
                        az /= alen;
                        int best_v = -1;
                        float best_dot = -1.0f;
                        const uint32_t e_begin = st_.nav_head[cur_node];
                        const uint32_t e_end = st_.nav_head[cur_node + 1];
                        for (uint32_t e = e_begin; e < e_end; ++e) {
                            if (e < static_cast<uint32_t>(kVersusReconMaxNavEdges) && st_.nav_edge_bad[e] >= 3u) continue;
                            if (st_.nav_edge_flags[e] != 0u) continue;
                            const int v = st_.nav_edge_to[e];
                            if (v >= st_.nav_count) continue;
                            const float ndx = st_.nav_nodes[v].x - cn.x;
                            const float ndz = st_.nav_nodes[v].z - cn.z;
                            const float nlen = std::sqrt(ndx * ndx + ndz * ndz);
                            if (nlen < 1.0f) continue;
                            const float dot = (ndx / nlen) * ax + (ndz / nlen) * az;
                            if (dot > best_dot) {
                                best_dot = dot;
                                best_v = v;
                            }
                        }
                        if (best_v >= 0) {
                            target = st_.nav_nodes[best_v];
                            stop_radius = 1.0f;
                        }
                    }
                }
            }
        }

        // Ink tank estimation & forced refill dip (never override active climb or active Special).
        if (b.climb_timer == 0 && b.climb_finish_timer == 0 && cur_sp_timer == 0) {
            if (b.refill_timer > 0u) {
                --b.refill_timer;
                btn_shoot = 0u;
                btn_squid = 1u;
                if (los_target >= 0 && st_.nav_baked && st_.nav_count >= 2 && valid_pos) {
                    const int cur_node = versus_recon_nav_nearest_floor(st_, pos);
                    target = st_.nav_nodes[cur_node];
                    stop_radius = 1.0f;
                }
            } else if (los_target >= 0 && b.ink_est < 0.08f) {
                b.refill_timer = 30u;
                btn_shoot = 0u;
                btn_squid = 1u;
            } else if (los_target < 0 && b.ink_est < 0.15f) {
                b.refill_timer = 45u;
                btn_shoot = 0u;
                btn_squid = 1u;
            }
        }
        if (btn_squid == 1u) {
            b.charger_charge_frames = 0u;
        }
        if (btn_shoot == 1u) {
            b.ink_est = std::max(0.0f, b.ink_est - 0.0045f);
        } else if (btn_squid == 1u) {
            b.ink_est = std::min(1.0f, b.ink_est + 0.018f);
        } else {
            b.ink_est = std::min(1.0f, b.ink_est + 0.002f);
        }

        // Smoothly lerp horizontal aim unit vector + scalar pitch (+0x28).
        {
            const float dlen = std::sqrt(aim_x * aim_x + aim_z * aim_z);
            if (dlen > 0.001f) {
                aim_x /= dlen;
                aim_z /= dlen;
            } else {
                aim_x = 0.0f;
                aim_z = 1.0f;
            }
            const float clamped_pitch = std::clamp(target_pitch, -1.0f, 1.0f);
            if (!b.has_smooth_aim) {
                b.smooth_aim_x = aim_x;
                b.smooth_aim_y = 0.0f;
                b.smooth_aim_z = aim_z;
                b.aim_pitch = clamped_pitch;
                b.has_smooth_aim = true;
            } else {
                const float alpha = is_combat_aim
                    ? (is_charger ? (0.38f + eff * 0.45f) : (0.25f + eff * 0.40f))
                    : 0.16f;
                b.smooth_aim_x += (aim_x - b.smooth_aim_x) * alpha;
                b.smooth_aim_y = 0.0f;
                b.smooth_aim_z += (aim_z - b.smooth_aim_z) * alpha;
                const float slen = std::sqrt(
                    b.smooth_aim_x * b.smooth_aim_x +
                    b.smooth_aim_z * b.smooth_aim_z);
                if (slen > 0.001f) {
                    b.smooth_aim_x /= slen;
                    b.smooth_aim_z /= slen;
                }
                b.aim_pitch = std::clamp(b.aim_pitch + (clamped_pitch - b.aim_pitch) * alpha, -1.0f, 1.0f);
            }
            aim_x = b.smooth_aim_x;
            aim_z = b.smooth_aim_z;
            out_pitch = b.aim_pitch;
        }

        // Smooth exponential arc steering on flat ground (0 extra raycasts).
        if (!do_stuck_feeler && b.climb_timer == 0 && b.climb_finish_timer == 0 &&
            b.slide_timer == 0u && b.shark_timer == 0u && b.nav_next_flags == 0u && valid_pos) {
            const float mx = target.x - pos.x;
            const float mz = target.z - pos.z;
            const float raw_dist = std::sqrt(mx * mx + mz * mz);
            if (raw_dist > 2.0f) {
                const float raw_dx = mx / raw_dist;
                const float raw_dz = mz / raw_dist;
                if (!b.has_smooth_mv) {
                    b.smooth_mv_x = raw_dx;
                    b.smooth_mv_z = raw_dz;
                    b.has_smooth_mv = true;
                } else {
                    const float lerp = is_combat_aim ? 0.32f : 0.24f;
                    b.smooth_mv_x += (raw_dx - b.smooth_mv_x) * lerp;
                    b.smooth_mv_z += (raw_dz - b.smooth_mv_z) * lerp;
                    const float slen = std::sqrt(
                        b.smooth_mv_x * b.smooth_mv_x + b.smooth_mv_z * b.smooth_mv_z);
                    if (slen > 0.001f) {
                        b.smooth_mv_x /= slen;
                        b.smooth_mv_z /= slen;
                    } else {
                        b.smooth_mv_x = raw_dx;
                        b.smooth_mv_z = raw_dz;
                    }
                }
                const float proj = std::min(raw_dist, 90.0f);
                target.x = pos.x + b.smooth_mv_x * proj;
                target.z = pos.z + b.smooth_mv_z * proj;
            }
        }

        // Wall-Aware PPO RL Control for Bots (SP2W 36->96->96->8, 54868 bytes) when loaded & F8 mode > OFF.
        // Bypass RL & cliff-clamp when executing a verified EDGE_CLIMB (1) / EDGE_DROP (2) hop from the KCL NavGraph.
        if (st_.nn.loaded && st_.nn_mode > 0u && !do_stuck_feeler && b.slide_timer == 0u &&
            b.climb_timer == 0 && b.climb_finish_timer == 0 && cur_sp_timer == 0 &&
            b.nav_next_flags == 0u && !st_.match_finished && valid_pos) {
            const float cur_fx = b.has_smooth_aim ? b.smooth_aim_x : aim_x;
            const float cur_fz = b.has_smooth_aim ? b.smooth_aim_z : aim_z;
            float bfx = cur_fx, bfz = cur_fz;
            const float bflen = std::sqrt(bfx * bfx + bfz * bfz);
            if (bflen > 1e-4f) { bfx /= bflen; bfz /= bflen; }
            else { bfx = 0.0f; bfz = 1.0f; }
            const float brx = bfz, brz = -bfx;

            int e1_idx = (los_target >= 0) ? los_target : ((closest_enemy >= 0) ? closest_enemy : nearest_alive_enemy);
            int e2_idx = -1;
            float e2_d = 1e30f;
            for (int j = 0; j < 8; ++j) {
                if (static_cast<uint32_t>(j) == slot || j == e1_idx || st_.team[j] == team) continue;
                if (st_.seen_frame[j] == 0 || f - st_.seen_frame[j] > 60u) continue;
                const float d = versus_recon_dist3(pos, st_.pos[j]);
                if (d < e2_d) { e2_d = d; e2_idx = j; }
            }
            int ally_idx = -1;
            float ally_d = 1e30f;
            for (int j = 0; j < 8; ++j) {
                if (static_cast<uint32_t>(j) == slot || st_.team[j] != team) continue;
                if (st_.seen_frame[j] == 0 || f - st_.seen_frame[j] > 60u) continue;
                const float d = versus_recon_dist3(pos, st_.pos[j]);
                if (d < ally_d) { ally_d = d; ally_idx = j; }
            }

            bool on_friendly = false;
            if (st_.nav_count > 0) {
                const int cn = versus_recon_nav_nearest(st_, pos);
                if (cn >= 0 && cn < kVersusReconMaxNavNodes) {
                    on_friendly = (st_.nav_paint_owner[cn] == static_cast<uint8_t>(team + 1u));
                }
            }
            const bool has_hop = (b.nav_next_node >= 0 && b.nav_next_node < st_.nav_count);
            const VersusReconVec3 hop_pos = has_hop ? st_.nav_nodes[b.nav_next_node] : target;
            const bool has_hop2 = (b.nav_next_node2 >= 0 && b.nav_next_node2 < st_.nav_count);
            const VersusReconVec3 hop2_pos = has_hop2 ? st_.nav_nodes[b.nav_next_node2] : hop_pos;

            float nn_x[kVersusReconNNIn];
            float nn_out[kVersusReconNNOut];
            versus_recon_build_nn_features(
                st_, pos, st_.vel[slot], hp, b.ink_est, (std::fabs(st_.vel[slot].y) < 1.5f),
                bfx, bfz, main_id, cur_sp_gauge,
                true, hop_pos, has_hop2, hop2_pos,
                b.prev_nn_fwd, b.prev_nn_right,
                on_friendly,
                e1_idx >= 0, (e1_idx >= 0 && e1_idx == los_target),
                (e1_idx >= 0) ? st_.pos[e1_idx] : VersusReconVec3{},
                (e1_idx >= 0) ? st_.vel[e1_idx] : VersusReconVec3{},
                e2_idx >= 0, (e2_idx >= 0) ? st_.pos[e2_idx] : VersusReconVec3{},
                ally_idx >= 0, (ally_idx >= 0) ? st_.pos[ally_idx] : VersusReconVec3{},
                (ally_idx >= 0 && st_.bot[ally_idx].last_state == 1u),
                fire_range, nn_x);
            versus_recon_nn_forward(st_.nn, nn_x, nn_out);
            b.prev_nn_fwd = nn_out[0];
            b.prev_nn_right = nn_out[1];

            // Rotate RL egocentric move (fwd, right) back into world XZ and cliff-clamp <= 44u from KCL nav node.
            const float nn_wx = bfx * nn_out[0] + brx * nn_out[1];
            const float nn_wz = bfz * nn_out[0] + brz * nn_out[1];
            VersusReconVec3 nn_target{
                pos.x + nn_wx * 75.0f,
                pos.y,
                pos.z + nn_wz * 75.0f,
            };
            if (st_.nav_baked && st_.nav_count >= 2) {
                const int dn = versus_recon_nav_nearest_floor(st_, nn_target);
                if (dn >= 0 && dn < st_.nav_count) {
                    const float ndx = st_.nav_nodes[dn].x - nn_target.x;
                    const float ndz = st_.nav_nodes[dn].z - nn_target.z;
                    if (ndx * ndx + ndz * ndz > 44.0f * 44.0f) {
                        nn_target = st_.nav_nodes[dn];
                    }
                }
            }

            const bool in_combat_range = (los_target >= 0 && std::sqrt(los_d2) <= fire_range);

            if (in_combat_range) {
                // Pro Hybrid RL Split (In Combat):
                // RL drives smooth movement/strafe-dodging (60% in BLEND, 100% in FULL, cliff-clamped against .nav!)
                // + optional dodge-jump for non-Chargers, while preserving lethal combat aim & weapon-class firing!
                if (st_.nn_mode == 1u) {
                    target.x = 0.40f * target.x + 0.60f * nn_target.x;
                    target.z = 0.40f * target.z + 0.60f * nn_target.z;
                    if (st_.nav_baked && st_.nav_count >= 2) {
                        const int bn = versus_recon_nav_nearest_floor(st_, target);
                        if (bn >= 0 && bn < st_.nav_count) {
                            const float bdx = st_.nav_nodes[bn].x - target.x;
                            const float bdz = st_.nav_nodes[bn].z - target.z;
                            if (bdx * bdx + bdz * bdz > 44.0f * 44.0f) {
                                target = st_.nav_nodes[bn];
                            }
                        }
                    }
                } else {
                    target = nn_target;
                    stop_radius = 1.0f;
                }
                if (!is_charger && nn_out[6] > 0.72f) {
                    btn_jump = 1u;
                }
                if (btn_shoot != 0u && b.swim_strafe_timer == 0u && b.refill_timer == 0u && b.retreat_timer == 0u) {
                    btn_squid = 0u;
                }
            } else if (st_.nn_mode == 1u) {
                // Out of Combat BLEND: 60% RL smooth wall-aware movement + 40% classical nav steering.
                target.x = 0.40f * target.x + 0.60f * nn_target.x;
                target.z = 0.40f * target.z + 0.60f * nn_target.z;
                if (st_.nav_baked && st_.nav_count >= 2) {
                    const int bn = versus_recon_nav_nearest_floor(st_, target);
                    if (bn >= 0 && bn < st_.nav_count) {
                        const float bdx = st_.nav_nodes[bn].x - target.x;
                        const float bdz = st_.nav_nodes[bn].z - target.z;
                        if (bdx * bdx + bdz * bdz > 44.0f * 44.0f) {
                            target = st_.nav_nodes[bn];
                        }
                    }
                }
                const float yaw_nudge = nn_out[2] * 0.42f * 0.5f;
                const float cs = std::cos(yaw_nudge), sn = std::sin(yaw_nudge);
                const float rax = aim_x * cs + aim_z * sn;
                const float raz = -aim_x * sn + aim_z * cs;
                aim_x = rax;
                aim_z = raz;
                out_pitch = std::clamp(0.5f * out_pitch + 0.5f * nn_out[3], -1.0f, 1.0f);
                const bool rl_shoot = (nn_out[4] > 0.50f);
                if (rl_shoot && los_target < 0) btn_shoot = 1u;
                if (nn_out[5] > 0.55f && !btn_shoot) btn_squid = 1u;
                if (nn_out[6] > 0.65f) btn_jump = 1u;
                if (nn_out[7] > 0.65f && b.sub_cd_frames == 0u) {
                    btn_sub = 1u;
                    b.sub_cd_frames = 200u;
                }
            } else {
                // Out of Combat FULL: 100% RL wall-aware movement, ink-vs-swim rhythm, jump, sub, and roam aim.
                target = nn_target;
                stop_radius = 1.0f;
                const float yaw_delta = nn_out[2] * 0.42f;
                const float cs = std::cos(yaw_delta), sn = std::sin(yaw_delta);
                const float rax = bfx * cs + bfz * sn;
                const float raz = -bfx * sn + bfz * cs;
                aim_x = rax;
                aim_z = raz;
                b.smooth_aim_x = rax;
                b.smooth_aim_z = raz;
                b.has_smooth_aim = true;
                out_pitch = std::clamp(nn_out[3], -1.0f, 1.0f);
                b.aim_pitch = out_pitch;
                btn_shoot = (nn_out[4] > 0.50f) ? 1u : 0u;
                btn_squid = (nn_out[5] > 0.55f) ? 1u : 0u;
                btn_jump = (nn_out[6] > 0.65f) ? 1u : 0u;
                btn_sub = (nn_out[7] > 0.65f && b.sub_cd_frames == 0u) ? 1u : 0u;
                if (btn_sub == 1u) b.sub_cd_frames = 200u;
            }
        }

        b.last_tx = target.x;
        b.last_tz = target.z;
        if (b.climb_timer > 0 || b.climb_finish_timer > 0) {
            b.last_state = 2u;
        } else if (b.refill_timer > 0u || b.retreat_timer > 0u) {
            b.last_state = 3u;
        } else if (los_target >= 0) {
            b.last_state = 1u;
        } else if (b.stuck_frames >= 25u) {
            b.last_state = 4u;
        } else {
            b.last_state = 0u;
        }

        if (!st_.active_logged) {
            uint32_t active_count = 0u;
            for (uint32_t i = 1u; i < 8u; ++i) {
                if (st_.bot[i].active) ++active_count;
            }
            if (active_count == 7u && st_.spawn_valid[0] && st_.spawn_valid[1]) {
                st_.active_logged = true;
                log_active = true;
                s0 = st_.spawn[0];
                s1 = st_.spawn[1];
            }
        }
        } // end if (!st_.match_finished)
    }

    // Smart 6f KCL wall-clip feeler: ONLY when actually stuck (2 short 42.0f rays at +/-60 deg, outside mutex).
    if (do_stuck_feeler && valid_pos) {
        constexpr float kCos60 = 0.5f;
        constexpr float kSin60 = 0.8660254f;
        const float ox = pos.x;
        const float oy = pos.y + 14.0f;
        const float oz = pos.z;
        const float left_x = feeler_hx * kCos60 + feeler_hz * kSin60;
        const float left_z = -feeler_hx * kSin60 + feeler_hz * kCos60;
        const float right_x = feeler_hx * kCos60 - feeler_hz * kSin60;
        const float right_z = feeler_hx * kSin60 + feeler_hz * kCos60;
        const bool hit_left = versus_recon_raycast_hit(c, ox, oy, oz, left_x, 0.0f, left_z, 42.0f);
        const bool hit_right = versus_recon_raycast_hit(c, ox, oy, oz, right_x, 0.0f, right_z, 42.0f);
        int8_t pick = feeler_fallback_sign;
        if (!hit_left && hit_right) pick = -1;
        else if (hit_left && !hit_right) pick = 1;
        const float px = -feeler_hz * static_cast<float>(pick);
        const float pz = feeler_hx * static_cast<float>(pick);
        target.x += px * 65.0f;
        target.z += pz * 65.0f;
        auto& st_ = versus_recon_bots_state();
        std::lock_guard<std::mutex> lock(st_.mu);
        st_.bot[slot].slide_sign = pick;
        st_.bot[slot].last_tx = target.x;
        st_.bot[slot].last_tz = target.z;
    }

    // 1-time-per-activation Tenta Missiles diagnostic probe outside mutex.
    if (log_tenta_probe) {
        const uint64_t p_f80 = ld<uint64_t>(player_ptr + 0xf80ull);
        const uint64_t missile_obj = (p_f80 >= 0x10000ull) ? ld<uint64_t>(p_f80 + 0x3e0ull) : 0ull;
        const uint32_t m_state = (missile_obj >= 0x10000ull) ? ld<uint32_t>(missile_obj + 0x348ull) : 0u;
        const uint8_t m_flags = (missile_obj >= 0x10000ull) ? ld<uint8_t>(missile_obj + 0x651ull) : 0u;
        log("[sp2] versus recon bots: TENTA MISSILES probe slot=%u obj=0x%llx state=%u flags=0x%02x",
            slot, static_cast<unsigned long long>(missile_obj), m_state, static_cast<unsigned>(m_flags));
    }

    // Real Tenta Missiles lock-on & native launch outside mutex.
    bool log_tenta_launched = false;
    uint8_t tenta_launched_count = 0u;
    if (try_launch_tenta && tenta_target_count > 0u) {
        const uint64_t p_f80 = ld<uint64_t>(player_ptr + 0xf80ull);
        const uint64_t missile_obj = (p_f80 >= 0x10000ull) ? ld<uint64_t>(p_f80 + 0x3e0ull) : 0ull;
        if (missile_obj >= 0x10000ull &&
            ld<uint32_t>(missile_obj + 0x348ull) == 1u &&
            (ld<uint8_t>(missile_obj + 0x651ull) & 0x13u) == 0u) {
            for (uint8_t k = 0u; k < tenta_target_count; ++k) {
                const uint64_t eptr = tenta_targets[k];
                const uint64_t entry = missile_obj + 0x350ull + static_cast<uint64_t>(k) * 0x20ull;
                st<uint16_t>(entry + 0x00ull, static_cast<uint16_t>(ld<uint32_t>(eptr + 0x480ull)));
                st<uint16_t>(entry + 0x02ull, static_cast<uint16_t>(ld<uint32_t>(eptr + 0x1228ull)));
                st<uint32_t>(entry + 0x04ull, 0u);
                st<uint64_t>(entry + 0x08ull, 0ull);
                st<uint64_t>(entry + 0x10ull, 0ull);
                st<uint64_t>(entry + 0x18ull, 0ull);
            }
            st<uint8_t>(missile_obj + 0x650ull, tenta_target_count);
            st<uint8_t>(missile_obj + 0x651ull, static_cast<uint8_t>(ld<uint8_t>(missile_obj + 0x651ull) | 0x04u));
            const nx::CPU saved = c;
            c.x[0] = missile_obj;
            main_005702F8(c);
            c = saved;
            log_tenta_launched = true;
            tenta_launched_count = tenta_target_count;
        }
    }

    st<float>(ai_ptr + 0x08ull, target.x);
    st<float>(ai_ptr + 0x0cull, target.y);
    st<float>(ai_ptr + 0x10ull, target.z);
    st<float>(ai_ptr + 0x14ull, stop_radius);
    st<float>(ai_ptr + 0x18ull, 1.0f);
    st<float>(ai_ptr + 0x1cull, aim_x);
    st<float>(ai_ptr + 0x20ull, 0.0f);
    st<float>(ai_ptr + 0x24ull, aim_z);
    st<float>(ai_ptr + 0x28ull, out_pitch);
    st<uint8_t>(ai_ptr + 0x2cull, btn_jump);    // 0x08 -> cPadIdx_B (Jump)
    st<uint8_t>(ai_ptr + 0x2dull, btn_shoot);   // 0x01 -> cPadIdx_ZR (Main Shoot)
    st<uint8_t>(ai_ptr + 0x2eull, btn_sub);     // 0x02 -> cPadIdx_R (Sub Weapon)
    st<uint8_t>(ai_ptr + 0x2full, btn_squid);   // 0x10 -> cPadIdx_ZL (Squid / Submerge)
    st<uint8_t>(ai_ptr + 0x33ull, btn_special); // bots22: L_FF6D14 -> player+0x4f0 -> native Special trigger

    if (write_sp_gauge) {
        versus_recon_set_special_gauge(c, player_ptr, new_sp_gauge);
    }

    if (log_sp_full) {
        log("[sp2] versus recon bots: SPECIAL GAUGE FULL slot=%u sp=%d gauge=%.3f",
            slot, act_sp_id, cur_sp_gauge);
    }

    if (log_special_activated) {
        log("[sp2] versus recon bots: SPECIAL ACTIVATED slot=%u sp=%d timer=%d total=%u",
            slot, act_sp_id, act_sp_timer, act_sp_total);
    }

    if (log_tenta_launched) {
        log("[sp2] versus recon bots: TENTA MISSILES LAUNCHED slot=%u targets=%u",
            slot, static_cast<unsigned>(tenta_launched_count));
    }

    if (log_time_up) {
        const char* verdict = (tu_alpha > tu_bravo + 0.05f) ? "ALPHA WINS"
                            : (tu_bravo > tu_alpha + 0.05f) ? "BRAVO WINS"
                            : "TIE";
        log("[sp2] versus recon bots: TIME UP! Alpha %.1f%% vs Bravo %.1f%% (%s) splats(A=%u B=%u) specials=%u",
            tu_alpha, tu_bravo, verdict, tu_aspl, tu_bspl, tu_sp);
    }

    if (log_active) {
        log("[sp2] versus recon bots: active bots=7 alpha_spawn=(%.1f,%.1f,%.1f) bravo_spawn=(%.1f,%.1f,%.1f)",
            s0.x, s0.y, s0.z, s1.x, s1.y, s1.z);
    }
}

}  // namespace nx
