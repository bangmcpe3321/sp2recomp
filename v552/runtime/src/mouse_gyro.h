// Timestamped mouse movement becomes a coherent 200 Hz virtual motion sensor.
// Z-up R = Rz(yaw) * Rx(pitch) orientation & rate formulation adapted from
// PintoBeanV/Splat2nRecomp (GPL-3.0-or-later).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
namespace nx::plat {
struct MouseGyroSample {
    uint64_t delta_ns = 5000000;
    uint64_t sampling_number = 0;
    float acceleration[3] = {0, 0, -1};
    float velocity[3] = {}; // body-axis revolutions/second, as required by nn::hid
    float angle[3] = {};    // integrated body-axis revolutions
    // HID stores the transpose of the body-to-world matrix (the sensor axes).
    float direction[9] = {1,0,0, 0,1,0, 0,0,1};
};
// Caller serializes UI events and reads. Reads never consume motion: both sensors
// see identical numbered samples, including when queried repeatedly in one tick.
class MouseGyro {
    static constexpr uint64_t tick_ns = 5000000;
    static constexpr double tau = 6.2831853071795864769;
    std::array<MouseGyroSample,16> history_{};
    unsigned count_=0, head_=0;
    uint64_t tick_=0;
    bool initialized_=false, captured_=false;
    double yaw_=0.0, pitch_=0.0; // revolutions
    double pending_yaw_=0.0, pending_pitch_=0.0; // revolutions

    void publish_step(double sp, double sy) {
        const double p = std::clamp(pitch_ + sp, -0.24, 0.24);
        const double wp = (p - pitch_) / 0.005;
        pitch_ = p;
        yaw_ += sy;
        const double wy = sy / 0.005;
        const double ty = yaw_ * tau, tp = pitch_ * tau;
        const double cy = std::cos(ty), sy_ = std::sin(ty), cp = std::cos(tp), sp_ = std::sin(tp);
        // R = Rz(yaw) * Rx(pitch)
        const double R[3][3] = {
            { cy,  -sy_ * cp,  sy_ * sp_ },
            { sy_,  cy * cp,  -cy * sp_  },
            { 0.0,  sp_,       cp        }
        };
        MouseGyroSample s;
        s.delta_ns = tick_ns;
        s.sampling_number = tick_ + 1;
        s.acceleration[0] = float(-R[2][0]);
        s.acceleration[1] = float(-R[2][1]);
        s.acceleration[2] = float(-R[2][2]);
        s.velocity[0] = float(wp);
        s.velocity[1] = 0.0f;
        s.velocity[2] = float(wy);
        s.angle[0] = float(pitch_);
        s.angle[1] = 0.0f;
        s.angle[2] = float(yaw_);
        for (int r = 0; r < 3; ++r) {
            for (int k = 0; k < 3; ++k) {
                s.direction[3 * r + k] = float(R[k][r]);
            }
        }
        if (count_) head_ = (head_ + 1) % 16;
        history_[head_] = s;
        count_ = std::min(count_ + 1, 16u);
    }
    void advance(uint64_t now) {
        const uint64_t target = now / tick_ns;
        if (!initialized_) {
            initialized_ = true;
            tick_ = target;
            publish_step(0.0, 0.0);
            return;
        }
        if (target <= tick_) return;
        uint64_t steps = target - tick_;
        if (steps > 16) {
            steps = 16;
            tick_ = target - 16;
        }
        const double sp = pending_pitch_ / double(steps);
        const double sy = pending_yaw_ / double(steps);
        pending_pitch_ = 0.0;
        pending_yaw_ = 0.0;
        while (tick_ < target) {
            ++tick_;
            publish_step(sp, sy);
        }
    }
public:
    void capture(bool on, uint64_t now) {
        advance(now);
        captured_ = on;
    }
    void move(int32_t dx, int32_t dy, double degrees_per_pixel, uint64_t now) {
        advance(now);
        if (!captured_ || !std::isfinite(degrees_per_pixel) || degrees_per_pixel <= 0 || degrees_per_pixel > 10) return;
        pending_pitch_ -= double(dy) * degrees_per_pixel / 360.0; // mouse up (-dy) -> positive dpitch
        pending_yaw_ -= double(dx) * degrees_per_pixel / 360.0;   // mouse right (+dx) -> negative dyaw
    }
    unsigned samples(unsigned sensor, uint64_t now, MouseGyroSample* out, unsigned capacity) {
        if (sensor >= 2 || !out || capacity == 0) return 0;
        advance(now);
        const unsigned n = std::min({capacity, count_, 16u});
        for (unsigned i = 0; i < n; i++) out[i] = history_[(head_ + 16 - i) % 16];
        return n;
    }
    MouseGyroSample sample(unsigned sensor, uint64_t now) {
        MouseGyroSample s;
        samples(sensor, now, &s, 1);
        return s;
    }
};
bool read_mouse_gyro(unsigned sensor, MouseGyroSample& sample);
unsigned read_mouse_gyro_states(unsigned sensor, MouseGyroSample* samples, unsigned capacity);
} // namespace nx::plat
