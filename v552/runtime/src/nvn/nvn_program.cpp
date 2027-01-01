#include "cpu_replay_profile.h"
// NVN programs (docs/NVN.md, N5): the shader stages the game binds. Each stage arrives as Maxwell code at a GPU
// address in one of its memory pools, plus the NVN control section (docs/nvn/SHADERS.md). The code was translated
// to cached SPIR-V, or queued for background translation on its first use.
//
// nvnProgramSetShaders(NVNprogram*, int count, const NVNshaderData*): {NVNbufferAddress code; const void* control}
// per stage (0x10 bytes); the Ext variant's entries have a third, zero word (0x18 bytes).
#include <atomic>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

#include "nvn.h"
#include "nvn_shaders.h"

namespace nx::nvn {

void gpl_prewarm_enqueue_program(const std::vector<const ShaderInfo*>& stages);

namespace {

struct Program : Object {
    std::mutex lock;
    std::vector<const ShaderInfo*> requested;
    std::shared_ptr<const std::vector<const ShaderInfo*>> shaders;
    uint64_t generation = uint64_t(-1);
    bool complete = false;
    std::string missing_fragments; // provenance for opt-in occlusion diagnostics, not a replacement shader
};

std::mutex g_prog_map_mu;
std::unordered_map<uint64_t, Program*> g_prog_map;

std::atomic<uint64_t> g_program_cache_epoch{1};
struct ProgramCacheEntry {
    uint64_t program = 0;
    uint64_t epoch = 0;
    uint64_t shader_gen = 0;
    bool complete = false;
    std::shared_ptr<const std::vector<const ShaderInfo*>> shaders;
};
constexpr size_t kProgramCacheSize = 2048;
thread_local ProgramCacheEntry t_program_cache[kProgramCacheSize];

inline size_t program_cache_slot(uint64_t program) {
    return size_t(((program * 0x9E3779B97F4A7C15ull) >> 53) & (kProgramCacheSize - 1));
}

// Called under the program lock. Published ShaderInfos and stage lists are
// immutable, so a render already in flight keeps its original snapshot safely.
void refresh(Program& p) {
    const uint64_t generation = shader_generation();
    if (p.complete || p.generation == generation) return;
    auto stages = std::make_shared<std::vector<const ShaderInfo*>>();
    bool pending = false;
    p.missing_fragments.clear();
    for (const ShaderInfo*& s : p.requested) {
        if (!s) { pending = true; continue; }
        if (!s->usable)
            if (const auto* ready = shader_by_hash(s->hash); ready && ready->usable) s = ready;
        if (s->usable) stages->push_back(s);
        else {
            pending = true;
            if (s->stage == ShaderStage::Fragment) p.missing_fragments += s->hash + " ";
        }
    }
    // An intentionally vertex-only depth program is valid. A program that
    // REQUESTED a fragment stage must not temporarily become a depth-only
    // writer while that stage builds: skip only that program until complete.
    if (pending) stages->clear();
    p.complete = !pending;
    p.shaders = std::move(stages);
    p.generation = generation;
    if (p.complete && p.shaders && !p.shaders->empty()) {
        gpl_prewarm_enqueue_program(*p.shaders);
    }
}

void ProgramInitialize(CPU& c) {  // NVNboolean (NVNprogram*, NVNdevice*)
    Program* p = &make<Program>(c.x[0]);
    {
        std::lock_guard lk(g_prog_map_mu);
        g_prog_map[c.x[0]] = p;
    }
    c.x[0] = 1;
}

void ProgramFinalize(CPU& c) {
    {
        std::lock_guard lk(g_prog_map_mu);
        g_prog_map.erase(c.x[0]);
    }
    destroy(c.x[0]);
    g_program_cache_epoch.fetch_add(1, std::memory_order_release);
}

void set_shaders(CPU& c, size_t stride) {
    std::vector<const ShaderInfo*> shaders;
    std::string skipped;  // Pending stages are recorded, never partially bound.
    for (int k = 0; k < int(c.x[1]); k++) {
        uint64_t entry = c.x[2] + uint64_t(k) * stride;
        uint64_t code = ld<uint64_t>(entry), control = ld<uint64_t>(entry + 8);
        uint64_t offset = 0;
        MemoryPool* pool = pool_at_gpu(code, &offset);
        if (!pool || !control) {
            log("nvn: program %llx stage %d: code %llx control %llx not found", (unsigned long long)c.x[0], k,
                (unsigned long long)code, (unsigned long long)control);
            shaders.push_back(nullptr);
            continue;
        }
        const ShaderInfo* s = shader_for(pool->memory + offset, control);
        shaders.push_back(s); // Invalid inputs also prevent partially binding this program.
        if (s && !s->usable) {
            skipped += " " + s->hash + "(" + stage_name(s->stage) + ")";
        }
    }
    if (!skipped.empty()) {
        static uint64_t programs = 0;
        if (programs++ < 60)
            log("nvn: program %llx awaiting SPIR-V for%s: pending stages refresh when ready", (unsigned long long)c.x[0],
                skipped.c_str());
    }
    static const bool trace = std::getenv("NX_TRACE_PROGRAMS") != nullptr;  // each program's stages when set
    if (trace) {
        std::string line;
        for (const ShaderInfo* s : shaders) if (s) line += " " + s->hash;
        log("nvn: program %llx set:%s", (unsigned long long)c.x[0], line.c_str());
    }
    bool changed = true;
    if (auto* p = get<Program>(c.x[0])) {
        std::lock_guard guard(p->lock);
        if (p->complete && p->requested == shaders) {
            changed = false;
        } else {
            p->requested = std::move(shaders);
            p->complete = false;
            p->generation = uint64_t(-1);
            refresh(*p);
        }
    }
    if (changed) {
        g_program_cache_epoch.fetch_add(1, std::memory_order_release);
    }
    c.x[0] = 1;
}

void ProgramSetShaders(CPU& c) { set_shaders(c, 0x10); }
void ProgramSetShadersExt(CPU& c) { set_shaders(c, 0x18); }

}  // namespace

std::shared_ptr<const std::vector<const ShaderInfo*>> program_shaders(uint64_t program) {
    CpuReplayScope detail_scope(CpuReplayStage::ProgramLookup);
    if (!program) return {};
    const uint64_t epoch = g_program_cache_epoch.load(std::memory_order_acquire);
    ProgramCacheEntry& entry = t_program_cache[program_cache_slot(program)];
    if (entry.epoch == epoch && entry.program == program) {
        if (entry.complete) return entry.shaders;
        if (entry.shader_gen == shader_generation()) return entry.shaders;
    }
    Program* p = nullptr;
    {
        std::lock_guard lk(g_prog_map_mu);
        auto it = g_prog_map.find(program);
        if (it != g_prog_map.end()) p = it->second;
    }
    if (!p) p = get<Program>(program);
    if (!p) return {};
    std::lock_guard guard(p->lock);
    refresh(*p);
    entry.program = program;
    entry.epoch = epoch;
    entry.shader_gen = p->generation;
    entry.complete = p->complete;
    entry.shaders = p->shaders;
    return p->shaders;
}

std::string program_missing_fragments(uint64_t program) {
    auto* p=get<Program>(program);
    if (!p) return {};
    std::lock_guard guard(p->lock);
    refresh(*p);
    return p->missing_fragments;
}

NX_HLE("nvnProgramInitialize", ProgramInitialize);
NX_HLE("nvnProgramFinalize", ProgramFinalize);
NX_HLE("nvnProgramSetShaders", ProgramSetShaders);
NX_HLE("nvnProgramSetShadersExt", ProgramSetShadersExt);

}  // namespace nx::nvn
