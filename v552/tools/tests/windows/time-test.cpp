// Production time IPC with a synthetic steady tick and shared-memory allocation.
#include "ipc.h"
#include <array>
#include <cassert>
#include <iostream>
#include "svc_time.cpp"

namespace nx {
uint64_t test_tick = 19200000ull * 100;
uint64_t system_tick() { return test_tick; }
void log(const char*, ...) {}
void register_service(const std::string&, ServiceFactory) {}
uint32_t Service::handle(IpcCtx& c) { return cmds.at(c.cmd)(c); }
uint32_t handle_add(std::shared_ptr<KObject>) { return 1; }
std::array<uint8_t, 0x1000> test_shared{};
std::shared_ptr<KSharedMemory> make_shared_memory(const std::string&, uint64_t size) {
    assert(size == test_shared.size());
    auto memory = std::make_shared<KSharedMemory>();
    memory->host = uint64_t(test_shared.data());
    return memory;
}
}

int main(int argc, char** argv) {
    using namespace nx;
    assert(argc == 2);
    const bool invalid = std::string(argv[1]) == "invalid";
    const bool normal = std::string(argv[1]) == "normal";
    const auto host_before = std::time(nullptr);
    try {
        const auto first = unix_now();
        assert(!invalid);
        assert(guest_festival_clock_enabled() == !normal);
        if (normal) {
            assert(first >= host_before && first <= std::time(nullptr));
            assert(!guest_clock_offset());
        } else {
            constexpr int64_t epoch = 1563451200; // 2019-07-18T12:00:00Z
            assert(first == epoch && guest_clock_offset());
            const auto offset = system_clock_offset();
            assert(offset == epoch - 100);
            const auto shared = time_shared_memory();
            auto clock = system_clock();
            for (int elapsed : {0, 1, 59, 86400}) {
                test_tick = 19200000ull * (100 + elapsed);
                assert(unix_now() == epoch + elapsed);
                IpcCtx c; c.cmd = 0;
                assert(clock->handle(c) == 0 && c.out.size() == 8);
                int64_t now; std::memcpy(&now, c.out.data(), 8);
                assert(now == epoch + elapsed);
                c = {}; c.cmd = 2;
                assert(clock->handle(c) == 0 && c.out.size() == 32);
                int64_t ipc_offset; std::memcpy(&ipc_offset, c.out.data(), 8);
                assert(ipc_offset == offset && ipc_offset + steady_seconds() == now);
                for (uint64_t base : {0x38ull, 0x80ull})
                    for (int k = 0; k < 2; ++k)
                        assert(ld<int64_t>(shared->host + base + 8 + k * 0x20) == offset);
                auto steady = steady_clock(); c = {}; c.cmd = 0;
                assert(steady->handle(c) == 0);
                int64_t value; std::memcpy(&value, c.out.data(), 8);
                assert(value == 100 + elapsed);
            }
        }
    } catch (const std::runtime_error&) {
        assert(invalid);
        std::cout << "PASS malformed or unisolated guest-time configuration rejected\n";
        return 0;
    }
    assert(std::time(nullptr) >= host_before);
    std::cout << "PASS production time IPC/shared-memory consistency; host clock untouched\n";
}
