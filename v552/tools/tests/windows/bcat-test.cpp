// Real IPC handlers, synthetic delivery data, no guest boot.
#include "ipc.h"
#include <cassert>
#include <cstdarg>
#include <fstream>
#include <iostream>
#include "svc_bcat.cpp"

namespace nx {
void log(const char*, ...) {}
std::map<std::string, ServiceFactory>& test_services() {
    static std::map<std::string, ServiceFactory> services;
    return services;
}
void register_service(const std::string& name, ServiceFactory factory) { test_services()[name] = std::move(factory); }
uint32_t Service::handle(IpcCtx&) { return 0; }
std::vector<std::shared_ptr<KObject>> test_handles;
uint32_t handle_add(std::shared_ptr<KObject> object) {
    test_handles.push_back(std::move(object)); return uint32_t(test_handles.size());
}
namespace plat {
FILE* fopen_utf8(const std::string& path, const char* mode) {
    std::wstring wide_mode(mode, mode + std::strlen(mode));
    return _wfopen(std::filesystem::u8path(path).c_str(), wide_mode.c_str());
}
int fseek64(FILE* file, int64_t offset, int origin) { return _fseeki64(file, offset, origin); }
}
}

using namespace nx;
IpcCtx request(uint32_t command, const void* input = nullptr, size_t size = 0,
               void* output = nullptr, size_t output_size = 0) {
    IpcCtx c;
    c.cmd = command; c.in = static_cast<const uint8_t*>(input); c.in_size = size;
    if (output || output_size) c.b.push_back({uint64_t(output), output_size});
    return c;
}
template<class T> T output(const IpcCtx& c) {
    assert(c.out.size() == sizeof(T)); T result;
    std::memcpy(&result, c.out.data(), sizeof(result)); return result;
}
std::shared_ptr<Service> child(Service& service, uint32_t command, uint64_t value = 0) {
    auto c = request(command, &value, sizeof(value));
    assert(service.handle(c) == 0 && c.out_objects.size() == 1); return c.out_objects[0];
}
int main(int argc, char** argv) {
    assert(argc == 2);
    assert(test_services().count("bcat:u") == 1);
    auto creator = test_services().at("bcat:u")();
    if (std::string(argv[1]) == "disabled") {
        auto bcat = child(*creator, 0);
        auto storage = child(*creator, 1);
        std::array<char, 32> names{};
        auto c = request(10, nullptr, 0, names.data(), names.size());
        assert(storage->handle(c) == 0 && output<int32_t>(c) == 0);
        uint64_t pid = 0; c = request(10100, &pid, 8);
        assert(bcat->handle(c) == not_found && c.out_objects.empty());
        auto file = child(*storage, 0);
        std::array<char, 64> path{};
        std::memcpy(path.data(), "fesdata", 7);
        std::memcpy(path.data() + 32, "Festival.byaml", 15);
        c = request(0, path.data(), path.size()); assert(file->handle(c) == not_found);
        std::cout << "PASS unconfigured BCAT initializes with empty cache; no fabricated delivery\n"; return 0;
    }
    const auto root = std::filesystem::u8path(std::getenv("NX_BCAT_ROOT"));
    if (std::string(argv[1]) == "escape") {
        auto storage = child(*creator, 1);
        std::array<char, 32> directories{};
        auto enumerate = request(10, nullptr, 0, directories.data(), directories.size());
        assert(storage->handle(enumerate) == invalid);
        std::array<char, 64> names{};
        std::memcpy(names.data(), "escape", 6); std::memcpy(names.data() + 32, "secret", 6);
        auto file = std::make_shared<DeliveryFile>(std::make_shared<DeliveryRoot>());
        auto c = request(0, names.data(), names.size());
        assert(file->handle(c) == not_found);
        std::cout << "PASS BCAT junction escape denied\n"; return 0;
    }
    auto storage = child(*creator, 1);
    std::filesystem::create_directory(root / "fesdata");
    std::ofstream(root / "fesdata/Festival.byaml", std::ios::binary) << "abc";
    std::array<char, 64> names{};
    auto c = request(10, nullptr, 0, names.data(), names.size());
    assert(storage->handle(c) == 0 && output<int32_t>(c) == 1);
    assert(std::string(names.data()) == "fesdata");
    c = request(10, nullptr, 0, names.data(), 31); assert(storage->handle(c) == invalid);
    auto file = child(*storage, 0);
    c = request(2); assert(file->handle(c) == not_open);
    names.fill(0);
    std::memcpy(names.data(), "fesdata", 7); std::memcpy(names.data() + 32, "Festival.byaml", 15);
    c = request(0, names.data(), 63); assert(file->handle(c) == invalid);
    names[0] = '/'; c = request(0, names.data(), 64); assert(file->handle(c) == invalid); names[0] = 'f';
    c = request(0, names.data(), 64); assert(file->handle(c) == 0);
    c = request(0, names.data(), 64); assert(file->handle(c) == already_open);
    c = request(2); assert(file->handle(c) == 0 && output<int64_t>(c) == 3);
    const std::array<uint8_t, 16> abc_md5{0x90,0x01,0x50,0x98,0x3c,0xd2,0x4f,0xb0,0xd6,0x96,0x3f,0x7d,0x28,0xe1,0x7f,0x72};
    c = request(3); assert((file->handle(c) == 0 && output<std::array<uint8_t, 16>>(c) == abc_md5));
    char bytes[8]{}; int64_t offset = 1;
    c = request(1, &offset, 8, bytes, sizeof(bytes));
    assert(file->handle(c) == 0 && output<int64_t>(c) == 2 && std::string(bytes, 2) == "bc");
    offset = -1; c = request(1, &offset, 8, bytes, 8); assert(file->handle(c) == invalid);
    offset = 3; c = request(1, &offset, 8); assert(file->handle(c) == 0 && output<int64_t>(c) == 0);
    offset = 0; c = request(1, &offset, 8, nullptr, 1); assert(file->handle(c) == invalid);
    c = request(1, nullptr, 8, bytes, 8); assert(file->handle(c) == invalid);
    auto directory = child(*storage, 1);
    c = request(0, names.data(), 32); assert(directory->handle(c) == 0);
    c = request(2); assert(directory->handle(c) == 0 && output<int32_t>(c) == 1);
    DeliveryEntry entry;
    for (int i = 0; i < 2; ++i) {
        c = request(1, nullptr, 0, &entry, sizeof(entry));
        assert(directory->handle(c) == 0 && output<int32_t>(c) == 1);
        assert(std::string(entry.name.data()) == "Festival.byaml" && entry.size == 3 && entry.digest == abc_md5);
    }
    auto bcat = child(*creator, 0);
    c = request(10100); assert(bcat->handle(c) == invalid);
    auto progress = child(*bcat, 10100);
    c = request(0); assert(progress->handle(c) == 0 && c.out_copy.size() == 1);
    assert(test_handles.back()->signaled());
    std::array<uint32_t, 128> state;
    state.fill(0xdeadbeef);
    c = request(1, nullptr, 0, state.data(), sizeof(state));
    assert(progress->handle(c) == 0 && state[0] == 9 && state[1] == 0 && state.back() == 0);
    c = request(1, nullptr, 0, state.data(), 511); assert(progress->handle(c) == invalid);
    c = request(999); assert(storage->handle(c) == unsupported);
    uint64_t wrong_title = 1; c = request(2, &wrong_title, 8); assert(creator->handle(c) == not_found);
    c = request(1, nullptr, 8); assert(creator->handle(c) == invalid);
    for (const char* name : {"../x", "NUL", "con.txt", "x.", "a:b", "x/y", "x\\y"}) assert(!valid_name(name, true));
    std::cout << "PASS production BCAT IPC: enumeration, reads, MD5, directory layout, progress and validation\n";
    return 0;
}
