// Reuse the production BCAT fixture, then exercise the local reader boundary.
#define main bcat_fixture_main
#include "bcat-test.cpp"
#undef main
#include "local_festival.cpp"

namespace nx {
bool fixture_clock = false;
bool guest_festival_clock_enabled() { return fixture_clock; }
}
void run_local_entry_checks();

int main(int argc, char** argv) {
    assert(argc == 2);
    if (std::string(argv[1]) == "escape") {
        bcat_fixture_main(argc, argv);
        std::vector<uint8_t> bytes{42};
        assert(!read_local_bcat_file("escape", "secret", bytes) && bytes.empty());
        return 0;
    }
    bcat_fixture_main(argc, argv);
    std::vector<uint8_t> bytes;
    assert(read_local_bcat_file("fesdata", "Festival.byaml", bytes));
    assert(std::string(bytes.begin(), bytes.end()) == "abc");
    bytes = {42};
    assert(!read_local_bcat_file("../fesdata", "Festival.byaml", bytes) && bytes.empty());
    assert(!read_local_bcat_file("fesdata", "CON", bytes));
    assert(!read_local_bcat_file("fesdata", "missing", bytes));

    CPU cpu{};
    for (int i = 0; i < 32; ++i) cpu.x[i] = 0x12340000 + i;
    CPU original = cpu;
    assert(!local_festival_read(cpu));
    assert(std::memcmp(&cpu, &original, sizeof(cpu)) == 0);
    _putenv_s("NX_LOCAL_SPLATFEST", "10");
    bool rejected = false;
    try { local_festival_read(cpu); } catch (const std::runtime_error&) { rejected = true; }
    assert(rejected && std::memcmp(&cpu, &original, sizeof(cpu)) == 0);
    _putenv_s("NX_LOCAL_SPLATFEST", "1");
    rejected = false;
    try { local_festival_read(cpu); } catch (const std::runtime_error&) { rejected = true; }
    assert(rejected);
    fixture_clock = true;
    run_local_entry_checks();
    const char* directory = "fesdata";
    const char* name = "Festival.byaml";
    std::array<uint64_t, 2> dir_string{0, uint64_t(directory)}, file_string{0, uint64_t(name)};
    uint64_t size = UINT64_MAX;
    cpu = original;
    cpu.x[1] = uint64_t(dir_string.data());
    cpu.x[2] = uint64_t(file_string.data());
    cpu.x[4] = uint64_t(&size);
    const CPU before = cpu;
    assert(local_festival_read(cpu) && size == 3 && cpu.x[0]);
    assert(std::memcmp(reinterpret_cast<void*>(cpu.x[0]), "abc", 3) == 0);
    const auto snapshot = cpu.x[0];
    CPU expected = before; expected.x[0] = snapshot;
    assert(std::memcmp(&cpu, &expected, sizeof(cpu)) == 0);
    // The caller may retain the bytes through guest allocations and subsequent reads.
    const auto root = std::filesystem::u8path(std::getenv("NX_BCAT_ROOT"));
    std::ofstream(root / "fesdata/Festival.byaml", std::ios::binary | std::ios::trunc) << "changed";
    cpu = before;
    assert(local_festival_read(cpu) && cpu.x[0] == snapshot && size == 3);
    assert(std::memcmp(reinterpret_cast<void*>(snapshot), "abc", 3) == 0);
    for (const char* invalid_name : {"missing", "../outside", "CON"}) {
        file_string[1] = uint64_t(invalid_name); cpu = before; size = UINT64_MAX;
        assert(local_festival_read(cpu) && !cpu.x[0] && !size);
    }
    const char unterminated[32] = {'x','x','x','x','x','x','x','x','x','x','x','x','x','x','x','x',
                                 'x','x','x','x','x','x','x','x','x','x','x','x','x','x','x','x'};
    file_string[1] = uint64_t(unterminated); cpu = before;
    assert(local_festival_read(cpu) && !cpu.x[0] && !size);
    file_string[1] = uint64_t(name); dir_string[1] = uint64_t("other"); cpu = before;
    assert(local_festival_read(cpu) && !cpu.x[0]);
    dir_string[1] = uint64_t(directory); cpu = before; cpu.x[4] = 0;
    assert(local_festival_read(cpu) && cpu.x[0] == snapshot);
    std::vector<std::string> names;
    assert(list_local_bcat_files("fesdata", names) && names == std::vector<std::string>{"Festival.byaml"});
    std::array<uint8_t, 0x38> node{};
    std::array<uint64_t, 1> entries{};
    std::array<uint64_t, 4> pool{};
    auto address = [](auto& value) { return reinterpret_cast<uint64_t>(value.data()); };
    const auto pool_address = address(pool), node_address = address(node);
    st<uint32_t>(pool_address + 4, 1);
    st<uint64_t>(pool_address + 8, address(entries));
    st<uint64_t>(pool_address + 0x10, node_address);
    cpu = before;
    assert(local_festival_list(cpu, pool_address, uint64_t(dir_string.data()), 0x12345678));
    assert(cpu.x[0] == 1 && ld<uint32_t>(pool_address) == 1 && !ld<uint64_t>(pool_address + 0x10));
    assert(entries[0] == node_address && ld<uint64_t>(node_address) == 0x12345678);
    assert(ld<uint64_t>(node_address + 8) == node_address + 0x14 && ld<uint32_t>(node_address + 0x10) == 32);
    assert(std::strcmp(reinterpret_cast<const char*>(node_address + 0x14), "Festival.byaml") == 0);
    expected = before; expected.x[0] = 1;
    assert(std::memcmp(&cpu, &expected, sizeof(cpu)) == 0);
    // Reject insufficient/cyclic pools before consuming any nodes or writing entries.
    for (bool cyclic : {false, true}) {
        std::ofstream(root / "fesdata/extra.bin", std::ios::binary) << "x";
        st<uint32_t>(pool_address, 0); st<uint32_t>(pool_address + 4, cyclic ? 2 : 0);
        st<uint64_t>(pool_address + 0x10, node_address); st<uint64_t>(node_address, node_address);
        const auto saved_pool = pool; const auto saved_node = node;
        rejected = false;
        try { local_festival_list(cpu, pool_address, uint64_t(dir_string.data()), 0x12345678); }
        catch (const std::runtime_error&) { rejected = true; }
        assert(rejected && saved_pool == pool && saved_node == node);
    }
    std::cout << "PASS opt-in local festival reads, immutable bounded lifetime, failure isolation and register preservation\n";
}
