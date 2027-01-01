// Scripted input for unattended runs: NX_INPUT_SCRIPT="<seconds>:<button>:<hold seconds>;..." presses buttons at
// fixed times after the first pad read, e.g. "70:A:0.2;74:A:0.2;80:RIGHT:5" (buttons: A B X Y L R ZL ZR PLUS MINUS
// LEFT RIGHT UP DOWN; the directions also push the left stick). Added on top of the real pad and keyboard.
//
// NX_INPUT_RECORD=1 (or a NEW file path): lossless HID poll tape, including both sticks and six-axis responses.
// NX_INPUT_REPLAY=<path> replaces live input using that tape. Legacy NX_INPUT_SCRIPT remains additive.
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <array>
#include <mutex>
#include <stdexcept>
#include <cmath>

#include "platform.h"

namespace nx::plat {

namespace {

struct Press {
    double at = 0, hold = 0;
    uint64_t bits = 0;
    int lx = 0, ly = 0;
};

std::vector<Press> parse(const char* s) {
    struct Name {
        const char* name;
        uint64_t bits;
        int lx, ly;
    };
    static const Name names[] = {
        {"A", kA, 0, 0},          {"B", kB, 0, 0},          {"X", kX, 0, 0},          {"Y", kY, 0, 0},
        {"L", kL, 0, 0},          {"R", kR, 0, 0},          {"ZL", kZL, 0, 0},        {"ZR", kZR, 0, 0},
        {"PLUS", kPlus, 0, 0},    {"MINUS", kMinus, 0, 0},  {"LEFT", kLeft, -kStickMax, 0},
        {"RIGHT", kRight, kStickMax, 0}, {"UP", kUp, 0, kStickMax}, {"DOWN", kDown, 0, -kStickMax},
    };
    std::vector<Press> v;
    std::string all = s;
    size_t pos = 0;
    while (pos < all.size()) {
        size_t end = all.find(';', pos);
        if (end == std::string::npos) end = all.size();
        std::string item = all.substr(pos, end - pos);
        pos = end + 1;
        size_t a = item.find(':'), b = item.find(':', a + 1);
        if (a == std::string::npos || b == std::string::npos) continue;
        Press p;
        p.at = std::atof(item.substr(0, a).c_str());
        p.hold = std::atof(item.substr(b + 1).c_str());
        std::string button = item.substr(a + 1, b - a - 1);
        for (const Name& n : names)
            if (button == n.name) p.bits = n.bits, p.lx = n.lx, p.ly = n.ly;
        if (p.bits) v.push_back(p);
    }
    return v;
}

// ponytail: bounded poll-order replay, not simulation determinism or cross-thread scheduling replay.
// Independent pad/sensor cursors tolerate interleaving changes; each sensor's request capacity must match.
struct Tape {
    struct Motion { unsigned capacity, count; std::vector<unsigned char> bytes; };
    static constexpr size_t limit = 64 * 1024 * 1024;
    FILE* file = nullptr;
    bool replay = false;
    bool ended = false;
    size_t size = 8, pad_at = 0, records = 0;
    std::array<size_t, 2> motion_at{};
    std::vector<PadState> pads;
    std::array<std::vector<Motion>, 2> motion;
    std::mutex mutex;
    [[noreturn]] static void fail(const char* message) { log_line(message); throw std::runtime_error(message); }
    static uint64_t get(FILE* f, unsigned n) {
        uint64_t v = 0;
        for (unsigned i = 0; i < n; ++i) { int b = std::fgetc(f); if (b == EOF) fail("input tape: truncated/read error"); v |= uint64_t(b) << (8*i); }
        return v;
    }
    static void put(FILE* f, uint64_t v, unsigned n) {
        for (unsigned i = 0; i < n; ++i) if (std::fputc(unsigned(v >> (8*i)) & 255, f) == EOF) fail("input tape: write failed");
    }
    void reserve(size_t n) { if (n > limit - size) fail("input tape: 64 MiB limit reached"); size += n; }
    void next() { if (++records > 1000000) fail("input tape: one million poll limit reached"); }
    static void validate_motion(const void* data, unsigned count) {
        const auto* p = static_cast<const unsigned char*>(data);
        for (unsigned i = 0; i < count; ++i)
            for (unsigned at = 0x10; at < 0x58; at += 4) {
                float v; std::memcpy(&v, p + i * 0x60 + at, 4);
                if (!std::isfinite(v)) fail("input tape: nonfinite motion value");
            }
    }
    void flush() { if (std::fflush(file)) fail("input tape: flush failed"); }
    Tape() {
        const char* rec = std::getenv("NX_INPUT_RECORD");
        const char* play = std::getenv("NX_INPUT_REPLAY");
        if (!rec && !play) return;
        if ((rec && play) || (rec && !*rec) || (play && !*play)) fail("input tape: choose one nonempty record/replay path");
        for (auto key : {"NX_INPUT_SCRIPT", "NX_INPUT", "NX_ZLZR_HOLD", "NX_STICK_SEEK"})
            if (std::getenv(key)) fail("input tape: conflicting input script override");
        replay = play != nullptr;
        std::string path = play ? play : std::strcmp(rec, "1") ? rec : data_root() + "/input_record.nxi";
        FILE* f = fopen_utf8(path, replay ? "rb" : "wbx");
        if (!f) fail("input tape: cannot open file (recording requires a NEW path)");
        try {
            const char magic[] = "NXINP002";
            if (!replay) {
                if (std::fwrite(magic, 1, 8, f) != 8 || std::fflush(f)) fail("input tape: header write failed");
                file = f; return;
            }
            if (fseek64(f, 0, SEEK_END)) fail("input tape: seek failed");
            auto length = ftell64(f);
            if (length < 8 || uint64_t(length) > limit || fseek64(f, 0, SEEK_SET)) fail("input tape: invalid size");
            for (unsigned i = 0; i < 8; ++i) if (get(f, 1) != unsigned(magic[i])) fail("input tape: unsupported format");
            while (size < size_t(length)) {
                next();
                auto type = get(f, 1); reserve(1);
                if (type == 0) {
                    reserve(24); PadState p; p.buttons = get(f, 8);
                    for (auto axis : {&p.lx, &p.ly, &p.rx, &p.ry}) {
                        auto raw = uint32_t(get(f, 4)); std::memcpy(axis, &raw, 4);
                        if (*axis < -kStickMax || *axis > kStickMax) fail("input tape: axis out of range");
                    }
                    pads.push_back(p);
                } else if (type <= 2) {
                    Motion m; m.capacity = unsigned(get(f, 1)); m.count = unsigned(get(f, 1)); reserve(2);
                    if (!m.capacity || m.capacity > 16 || m.count > m.capacity) fail("input tape: invalid motion count");
                    reserve(m.count * 0x60); m.bytes.resize(m.count * 0x60);
                    if (std::fread(m.bytes.data(), 1, m.bytes.size(), f) != m.bytes.size()) fail("input tape: truncated motion");
                    validate_motion(m.bytes.data(), m.count);
                    motion[type-1].push_back(std::move(m));
                } else fail("input tape: unknown record type");
            }
            if (size != size_t(length)) fail("input tape: invalid record size");
            std::fclose(f);
        } catch (...) { std::fclose(f); throw; }
    }
    ~Tape() { if (file) std::fclose(file); }
};
Tape& tape() { static Tape t; return t; }

}  // namespace

void input_tape_pad(PadState& p) {
    auto& t = tape(); if (!t.replay && !t.file) return; std::lock_guard lock(t.mutex);
    if (t.replay) {
        if (t.pad_at < t.pads.size()) p = t.pads[t.pad_at++];
        else { p = {}; if (!t.ended) { log_line("input tape: pad replay complete; neutral input, no automatic shutdown"); t.ended = true; } }
        return;
    }
    if (!t.file) return;
    for (auto a : {p.lx, p.ly, p.rx, p.ry}) if (a < -kStickMax || a > kStickMax) Tape::fail("input tape: axis out of range");
    t.next(); t.reserve(25); Tape::put(t.file, 0, 1); Tape::put(t.file, p.buttons, 8);
    for (auto a : {p.lx, p.ly, p.rx, p.ry}) Tape::put(t.file, uint32_t(a), 4);
    t.flush();
}

bool input_tape_motion(unsigned sensor, unsigned capacity, void* out, unsigned& count, bool record) {
    auto& t = tape(); if (!t.replay && !t.file) return false; std::lock_guard lock(t.mutex);
    if (sensor >= 2 || !capacity || capacity > 16) Tape::fail("input tape: invalid sensor request");
    if (t.replay) {
        if (t.motion_at[sensor] == t.motion[sensor].size()) { count = 0; return true; }
        const auto& m = t.motion[sensor][t.motion_at[sensor]++];
        if (m.capacity != capacity) Tape::fail("input tape: motion request capacity diverged");
        count = m.count; if (count) std::memcpy(out, m.bytes.data(), m.bytes.size());
        return true;
    }
    if (!record || !t.file) return false;
    if (count > capacity) Tape::fail("input tape: motion result exceeds capacity");
    Tape::validate_motion(out, count);
    t.next(); t.reserve(3 + count * 0x60); Tape::put(t.file, sensor+1, 1); Tape::put(t.file, capacity, 1); Tape::put(t.file, count, 1);
    if (count && std::fwrite(out, 0x60, count, t.file) != count) Tape::fail("input tape: motion write failed");
    t.flush(); return false;
}

void input_script(PadState& p) {
    static const char* env = std::getenv("NX_INPUT_SCRIPT");
    if (std::getenv("NX_INPUT_RECORD") || std::getenv("NX_INPUT_REPLAY")) { (void)tape(); return; }
    if (!env) return;
    static const uint64_t start = monotonic_ns();
    double t = double(monotonic_ns() - start) / 1e9;
    static const std::vector<Press> script = parse(env);
    for (const Press& s : script)
        if (t >= s.at && t < s.at + s.hold) {
            p.buttons |= s.bits;
            if (s.lx) p.lx = s.lx;
            if (s.ly) p.ly = s.ly;
        }
}

}  // namespace nx::plat
