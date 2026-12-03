// Bounded pre-write validation, FS read correlation, and local diagnostic capture for Yaz0 decompression.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <nx/cpu.h>

namespace nx {

struct FsReadRecord {
    uint64_t buf = 0;
    uint64_t requested = 0;
    uint64_t actual = 0;
    int64_t offset = 0;
    int64_t file_size = -1;
    uint64_t seq = 0;
    char path[256]{};
};

namespace detail {
struct FsReadHistory {
    static constexpr size_t kCapacity = 128;
    std::mutex lock;
    std::array<FsReadRecord, kCapacity> entries{};
    uint64_t next_seq = 1;
};

inline FsReadHistory& fs_read_history() {
    static FsReadHistory history;
    return history;
}
}  // namespace detail

inline void fs_note_read(const std::string& path, uint64_t buf, int64_t offset, uint64_t requested, uint64_t actual,
                         int64_t file_size) {
    if (!buf) return;
    auto& h = detail::fs_read_history();
    std::lock_guard lk(h.lock);
    const uint64_t seq = h.next_seq++;
    FsReadRecord& rec = h.entries[(seq - 1) % detail::FsReadHistory::kCapacity];
    rec = FsReadRecord{};
    rec.buf = buf;
    rec.requested = requested;
    rec.actual = actual;
    rec.offset = offset;
    rec.file_size = file_size;
    rec.seq = seq;
    const size_t n = std::min(path.size(), sizeof(rec.path) - 1);
    std::memcpy(rec.path, path.data(), n);
    rec.path[n] = '\0';
}

inline bool fs_lookup_read(uint64_t addr, FsReadRecord& out) {
    if (!addr) return false;
    auto& h = detail::fs_read_history();
    std::lock_guard lk(h.lock);
    bool found = false;
    uint64_t best_seq = 0;
    bool best_exact = false;
    for (const auto& rec : h.entries) {
        if (!rec.seq || !rec.buf) continue;
        const uint64_t span = std::max(rec.actual, rec.requested);
        const bool exact = (addr == rec.buf);
        const bool inside = span > 0 && addr >= rec.buf && (addr - rec.buf) < span;
        if (!exact && !inside) continue;
        if (!found || (exact && !best_exact) || (exact == best_exact && rec.seq > best_seq)) {
            out = rec;
            found = true;
            best_seq = rec.seq;
            best_exact = exact;
        }
    }
    return found;
}

enum class Yaz0Status {
    Ok = 0,
    NullPointer,
    TruncatedHeader,
    BadMagic,
    OutputExceedsCapacity,
    SourceTooLarge,
    UnreadableSource,
    TruncatedInput,
    InvalidBackreferenceDistance,
    RunLengthOverflow,
    ConcurrentMutation,
    DecoderMismatch,
};

struct Yaz0Validation {
    Yaz0Status status = Yaz0Status::Ok;
    uint32_t expected_size = 0;
    uint32_t align = 0;
    uint32_t src_offset = 0;
    uint32_t out_pos = 0;
    uint32_t distance = 0;
    uint32_t run_length = 0;
    uint32_t remaining_output = 0;
};

struct Yaz0CallContext {
    uint64_t dst = 0;
    uint32_t dst_cap = 0;
    uint64_t src = 0;
    uint32_t src_size = 0;
    uint64_t caller_lr = 0;
    char asset_path[256]{};
    std::vector<uint8_t> staged;
    std::string sha256;
};

const char* yaz0_status_name(Yaz0Status status);
Yaz0Validation validate_yaz0_stream(const uint8_t* src, uint32_t src_size, uint32_t dst_cap);

void yaz0_note_asset(uint64_t safe_string_ptr, uint64_t src, uint32_t src_size);
Yaz0CallContext yaz0_enter(CPU& c);
void yaz0_report_header_error(const Yaz0CallContext& ctx, int32_t code);
void yaz0_guarded_decode(CPU& c, const Yaz0CallContext& ctx, Fn decode_fn);

}  // namespace nx
