// Portable validation-memo regression test; no Vulkan/device/game required.
#include "../../../runtime/src/nvn/descriptor_input_memo.h"
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <type_traits>

using namespace nx::nvn;
namespace {
unsigned checks = 0;
#define CHECK(expression) do { ++checks; if (!(expression)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expression); \
    std::exit(1); } } while (false)

DescriptorMemoInputs inputs() {
    DescriptorMemoInputs key;
    key.memory_epoch = 7;
    key.submit_generation = 11;
    key.replay_mark = 13;
    key.resource_epoch = 17;
    key.program = 19;
    key.layout = 23;
    key.dynamic = 0x42;
    key.shaders = {29, 31};
    for (size_t i = 0; i < key.uniforms.size(); ++i) key.uniforms[i] = 100 + i;
    for (size_t i = 0; i < key.storage.size(); ++i) key.storage[i] = 1000 + i;
    key.viewport_w = 0x44f00000;
    key.viewport_h = 0x44870000;
    key.buffers = 2;
    return key;
}

DescriptorMemoOutputs outputs() {
    DescriptorMemoOutputs out;
    out.count = 2;
    out.dynamic = 0x42;
    out.buffers[0] = {0x1234, 256, 128, 0, 1, 8, 512};
    out.buffers[1] = {0x5678, 768, 64, 1, 6, 6, 1024};
    return out;
}

void seed(DescriptorInputMemo& memo, const DescriptorMemoInputs& key,
          const DescriptorMemoOutputs& out) {
    CHECK(!memo.candidate(key, true));
    CHECK(memo.observe(key, out, false, key.memory_epoch));
}

template <class Change> void key_change(Change change) {
    const auto key = inputs();
    const auto out = outputs();
    DescriptorInputMemo memo;
    seed(memo, key, out);
    CHECK(memo.candidate(key, true));
    auto changed = key;
    change(changed);
    CHECK(!(changed == key));
    CHECK(!memo.candidate(changed, true));
    CHECK(memo.attempts == 3 && memo.eligible == 3 && memo.candidates == 1);
    CHECK(memo.matches == 0 && memo.mismatches == 0 && memo.unstable == 0);
}

template <class Change> void output_change(Change change) {
    const auto key = inputs();
    const auto out = outputs();
    DescriptorInputMemo memo;
    seed(memo, key, out);
    const bool hit = memo.candidate(key, true);
    CHECK(hit);
    auto changed = out;
    change(changed);
    CHECK(!(out == changed));
    CHECK(!memo.observe(key, changed, hit, key.memory_epoch));
    CHECK(memo.matches == 0 && memo.mismatches == 1 && memo.unstable == 0);
    // A mismatch records the actual newly built values as the next baseline.
    CHECK(memo.candidate(key, true));
    CHECK(memo.observe(key, changed, true, key.memory_epoch));
    CHECK(memo.matches == 1 && memo.mismatches == 1);
}

void key_fields() {
    uint64_t DescriptorMemoInputs::* const fields[] = {
        &DescriptorMemoInputs::memory_epoch, &DescriptorMemoInputs::submit_generation,
        &DescriptorMemoInputs::replay_mark, &DescriptorMemoInputs::resource_epoch,
        &DescriptorMemoInputs::program, &DescriptorMemoInputs::layout,
        &DescriptorMemoInputs::dynamic};
    for (const auto field : fields)
        key_change([field](auto& key) { ++(key.*field); });
    uint32_t DescriptorMemoInputs::* const small_fields[] = {
        &DescriptorMemoInputs::viewport_w, &DescriptorMemoInputs::viewport_h,
        &DescriptorMemoInputs::buffers};
    for (const auto field : small_fields)
        key_change([field](auto& key) { ++(key.*field); });
    for (size_t i = 0; i < inputs().shaders.size(); ++i)
        key_change([i](auto& key) { ++key.shaders[i]; });
    // Visit every slot, including the last stage and address/size halves.
    for (size_t i = 0; i < inputs().uniforms.size(); ++i)
        key_change([i](auto& key) { ++key.uniforms[i]; });
    for (size_t i = 0; i < inputs().storage.size(); ++i)
        key_change([i](auto& key) { ++key.storage[i]; });
}

void output_fields() {
    for (size_t slot = 0; slot < outputs().count; ++slot) {
        uint64_t DescriptorMemoBuffer::* const wide_fields[] = {
            &DescriptorMemoBuffer::buffer, &DescriptorMemoBuffer::offset,
            &DescriptorMemoBuffer::range};
        for (const auto field : wide_fields)
            output_change([slot, field](auto& out) { ++(out.buffers[slot].*field); });
        uint32_t DescriptorMemoBuffer::* const fields[] = {
            &DescriptorMemoBuffer::set, &DescriptorMemoBuffer::binding,
            &DescriptorMemoBuffer::type, &DescriptorMemoBuffer::dynamic_offset};
        for (const auto field : fields)
            output_change([slot, field](auto& out) { ++(out.buffers[slot].*field); });
    }
    output_change([](auto& out) { out.dynamic ^= uint64_t{1} << 63; });
    auto out = outputs();
    auto other = out;
    ++other.count;
    CHECK(!(out == other));
    --other.count;
    // Unused scratch slots must not manufacture false mismatches.
    for (size_t i = out.count; i < out.limit; ++i)
        other.buffers[i] = {i + 1, i + 2, i + 3, 4, 5, 6, 7};
    CHECK(out == other);
    DescriptorInputMemo memo;
    seed(memo, inputs(), out);
    CHECK(memo.candidate(inputs(), true));
    CHECK(memo.observe(inputs(), other, true, inputs().memory_epoch));
    CHECK(memo.matches == 1 && memo.mismatches == 0);
}

void lifecycle_and_counters() {
    const auto key = inputs();
    const auto out = outputs();
    DescriptorInputMemo memo;
    CHECK(memo.attempts == 0 && memo.eligible == 0 && memo.candidates == 0);
    CHECK(memo.matches == 0 && memo.mismatches == 0 && memo.unstable == 0);
    seed(memo, key, out);
    CHECK(memo.candidate(key, true));
    CHECK(memo.observe(key, out, true, key.memory_epoch));
    CHECK(memo.matches == 1);
    CHECK(!memo.candidate(key, false));
    CHECK(!memo.candidate(key, true));
    CHECK(memo.attempts == 4 && memo.eligible == 3 && memo.candidates == 1);
    CHECK(memo.observe(key, out, false, key.memory_epoch));
    memo.invalidate();
    CHECK(!memo.candidate(key, true));
    CHECK(memo.matches == 1 && memo.mismatches == 0 && memo.unstable == 0);
    CHECK(memo.observe(key, out, false, key.memory_epoch));
    CHECK(memo.candidate(key, true));
    // A reset during building must reject even an otherwise equal output.
    CHECK(!memo.observe(key, out, true, key.memory_epoch + 1));
    CHECK(memo.unstable == 1 && memo.matches == 1 && memo.mismatches == 0);
    CHECK(!memo.candidate(key, true));
    auto next_key = key;
    ++next_key.memory_epoch;
    CHECK(memo.observe(next_key, out, false, next_key.memory_epoch));
    CHECK(memo.candidate(next_key, true));
    CHECK(memo.observe(next_key, out, true, next_key.memory_epoch));
    CHECK(memo.matches == 2 && memo.unstable == 1);
    // A key change between lookup and comparison is never a validated match.
    CHECK(!memo.observe(key, out, true, key.memory_epoch));
    CHECK(memo.mismatches == 1);
    const auto epoch = g_descriptor_input_epoch;
    descriptor_input_barrier();
    CHECK(g_descriptor_input_epoch == epoch + 1);
    CHECK(&descriptor_input_memo() == &descriptor_input_memo());
}

void count_bounds_and_ownership() {
    auto key = inputs();
    auto out = outputs();
    DescriptorInputMemo memo;
    seed(memo, key, out);
    auto wrong_count = out;
    --wrong_count.count;
    CHECK(!memo.observe(key, wrong_count, true, key.memory_epoch));
    CHECK(memo.unstable == 1 && memo.matches == 0 && memo.mismatches == 0);
    CHECK(!memo.candidate(key, true));
    key.buffers = out.count = out.limit;
    for (size_t i = 0; i < out.limit; ++i)
        out.buffers[i] = {i + 10, i * 256, 16, 0, static_cast<uint32_t>(i), 6, 0};
    seed(memo, key, out);
    CHECK(memo.candidate(key, true));
    CHECK(memo.observe(key, out, true, key.memory_epoch));
    auto too_many = out;
    too_many.count = too_many.limit + 1;
    CHECK(!(too_many == too_many)); // Must not read past the fixed array.
    key.buffers = too_many.count;
    CHECK(!memo.observe(key, too_many, false, key.memory_epoch));
    CHECK(memo.unstable == 2);
    CHECK(!memo.candidate(key, true));
    key.buffers = out.count = 0;
    seed(memo, key, out);
    CHECK(memo.candidate(key, true));
    CHECK(memo.observe(key, out, true, key.memory_epoch));

    key = inputs();
    out = outputs();
    DescriptorInputMemo owned;
    seed(owned, key, out);
    const auto saved_key = key;
    const auto saved_out = out;
    ++key.uniforms[0];
    ++out.buffers[0].buffer;
    CHECK(owned.candidate(saved_key, true));
    CHECK(owned.observe(saved_key, saved_out, true, saved_key.memory_epoch));
    static_assert(std::is_trivially_copyable_v<DescriptorMemoInputs>);
    static_assert(std::is_trivially_copyable_v<DescriptorMemoOutputs>);
    static_assert(DescriptorMemoOutputs::limit == 128);
    static_assert(sizeof(DescriptorInputMemo) <= 12 * 1024);
    CHECK(sizeof(DescriptorInputMemo) <= 12 * 1024);
}

void diagnostic_differences_and_snapshot() {
    const auto original = outputs().buffers[0];
    // Every individual bit and all combinations, including equal (zero).
    for (uint32_t mask = 0; mask < 128; ++mask) {
        auto changed = original;
        if (mask & 1) ++changed.buffer;
        if (mask & 2) ++changed.offset;
        if (mask & 4) ++changed.range;
        if (mask & 8) ++changed.set;
        if (mask & 16) ++changed.binding;
        if (mask & 32) ++changed.type;
        if (mask & 64) ++changed.dynamic_offset;
        CHECK(descriptor_buffer_difference(original, changed) == mask);
        CHECK(descriptor_buffer_difference(changed, original) == mask);
    }

    DescriptorInputMemo memo;
    const auto key = inputs();
    auto out = outputs();
    CHECK(memo.previous_outputs() == nullptr);
    CHECK(!memo.candidate(key, true));
    CHECK(memo.previous_outputs() == nullptr);
    CHECK(memo.observe(key, out, false, key.memory_epoch));
    CHECK(memo.previous_outputs() != nullptr);
    CHECK(memo.previous_outputs() != &out);
    CHECK(*memo.previous_outputs() == out);
    const auto saved = *memo.previous_outputs();
    ++out.buffers[0].offset;
    CHECK(*memo.previous_outputs() == saved);
    CHECK(descriptor_buffer_difference(memo.previous_outputs()->buffers[0],
                                       out.buffers[0]) == 2);
    CHECK(memo.candidate(key, true));
    // Read the old owned snapshot before observe replaces it.
    CHECK(*memo.previous_outputs() == saved);
    CHECK(!memo.observe(key, out, true, key.memory_epoch));
    CHECK(*memo.previous_outputs() == out);
    CHECK(!(saved == *memo.previous_outputs()));
    memo.invalidate();
    CHECK(memo.previous_outputs() == nullptr);
    CHECK(memo.observe(key, out, false, key.memory_epoch));
    CHECK(!memo.candidate(key, false));
    CHECK(memo.previous_outputs() == nullptr);
    CHECK(memo.observe(key, out, false, key.memory_epoch));
    CHECK(!memo.observe(key, out, false, key.memory_epoch + 1));
    CHECK(memo.previous_outputs() == nullptr);
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 2) {
        const bool expected = std::string_view(argv[1]) == "enabled";
        CHECK(descriptor_input_validation_on() == expected);
        CHECK(descriptor_input_validation_on() == expected);
        std::printf("PASS environment (%u checks)\n", checks);
        return 0;
    }
    key_fields();
    output_fields();
    lifecycle_and_counters();
    count_bounds_and_ownership();
    diagnostic_differences_and_snapshot();
    std::printf("PASS descriptor input memo (%u checks, %zu bytes)\n",
                checks, sizeof(DescriptorInputMemo));
}
