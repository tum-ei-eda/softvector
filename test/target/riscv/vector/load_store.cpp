// SPDX-License-Identifier: Apache-2.0
//////////////////////////////////////////////////////////////////////////////////////
/// \file load_store.cpp
/// \brief The loads and stores (VLSU), with access faults
//////////////////////////////////////////////////////////////////////////////////////

#include "harness.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "lsu/lsu.hpp"

using namespace svtest;

namespace
{

// Every access stays in the memory: indices have at most 16 bits, and strided accesses VLMAX (1024) elements with a
// stride of up to 3 segments of 64 bytes, in both directions
constexpr uint64_t memory_middle = uint64_t{ 200 } * 1024;
constexpr size_t memory_size = 2 * memory_middle;
constexpr uint64_t no_fault = ~uint64_t{ 0 };

// A memory that faults on every access to one byte
struct Memory
{
    std::vector<uint8_t> bytes;
    uint64_t fault = no_fault;

    [[nodiscard]] auto ok(uint64_t const address, size_t const n) const -> bool
    {
        return fault < address || fault >= address + n;
    }
    auto read(uint64_t const address, uint8_t *const dest, size_t const n) const -> bool
    {
        return ok(address, n) && std::memcpy(dest, &bytes.at(address), n) != nullptr;
    }
    auto write(uint64_t const address, uint8_t const *const src, size_t const n) -> bool
    {
        return ok(address, n) && std::memcpy(&bytes.at(address), src, n) != nullptr;
    }
};

// The registers of an access: nf fields from vd, each a group of registers
struct Group
{
    unsigned vd;
    unsigned nf;
    unsigned registers;
};

auto group_registers(int const emul_log2) -> unsigned
{
    return emul_log2 <= 0 ? 1 : 1U << static_cast<unsigned>(emul_log2);
}

// Random aligned registers, or nf = 0 if the instruction has no legal ones
auto random_group(int const emul_log2) -> Group
{
    auto const registers = group_registers(emul_log2);
    if (emul_log2 < -3 || emul_log2 > 3)
    {
        return { .vd = 0, .nf = 0, .registers = 0 };
    }
    auto const nf = rng.chance(50) ? 1 : 1 + static_cast<unsigned>(rng.below(8 / registers));
    auto const vd = static_cast<unsigned>(rng.below(((n_registers - (nf * registers)) / registers) + 1)) * registers;
    return { .vd = vd, .nf = nf, .registers = registers };
}

// Address of the segment of an element
using Address = std::function<uint64_t(uint32_t element)>;

// The specification: copies field by field, until an access faults
auto reference(bool const load, Config const &config, Group const &group, unsigned const eew_bytes,
               Address const &address, Machine &machine, Memory &memory) -> VLSU::Result
{
    auto const before = machine;
    for (uint32_t i = config.vstart; i < config.vl; ++i)
    {
        if (config.masked && !before.mask_bit(i))
        {
            continue;
        }
        for (unsigned field = 0; field < group.nf; ++field)
        {
            auto const reg = group.vd + (field * group.registers);
            auto *const element = &machine.v.at((reg * machine.vlenb()) + (i * eew_bytes));
            auto const field_address = address(i) + (field * eew_bytes);
            if (!(load ? memory.read(field_address, element, eew_bytes)
                       : memory.write(field_address, element, eew_bytes)))
            {
                return { .ok = false, .element = i };
            }
        }
    }
    return {};
}

void run(bool const load, bool const indexed)
{
    auto const name = std::string(indexed ? "indexed" : "strided") + (load ? " load" : " store");
    Memory memory{ .bytes = std::vector<uint8_t>(memory_size) };
    std::generate(memory.bytes.begin(), memory.bytes.end(), [] { return static_cast<uint8_t>(rng.next()); });

    for (unsigned iteration = 0; iteration < iterations; ++iteration)
    {
        // The width in the instruction is the one of the data (strided) or of the indices (indexed)
        auto config = random_config();
        auto const width = rng.pick(std::array{ 8U, 16U, 32U, 64U });
        int const emul_log2 = config.lmul_log2 + std::countr_zero(width) - std::countr_zero(config.sew);
        auto const eew_bytes = (indexed ? config.sew : width) / 8;
        auto const group = random_group(indexed ? config.lmul_log2 : emul_log2);
        auto const index_group = random_group(emul_log2);
        bool const overlap = index_group.vd < group.vd + (group.nf * group.registers) &&
                             group.vd < index_group.vd + index_group.registers;
        if (group.nf == 0 || (indexed && (index_group.nf == 0 || overlap)))
        {
            --iteration;
            continue;
        }
        if (group.vd == 0)
        {
            config.masked = false; // v0 cannot be the mask and the destination
        }

        Machine before(config.vlen);
        auto const index_bytes = width / 8;
        auto const index_offset = [&](uint32_t const i)
        { return (size_t{ index_group.vd } * before.vlenb()) + (size_t{ i } * index_bytes); };
        for (uint32_t i = 0; indexed && index_bytes > 2 && i < config.vlmax(); ++i)
        {
            uint64_t const index = rng.below(0x10000);
            std::memcpy(&before.v.at(index_offset(i)), &index, index_bytes);
        }

        auto const base = memory_middle + rng.below(64);
        auto const segment_bytes = static_cast<int64_t>(group.nf * eew_bytes);
        // Often unit-stride
        auto const stride = rng.chance(50)
                                ? segment_bytes
                                : static_cast<int64_t>(rng.below((6 * segment_bytes) + 1)) - (3 * segment_bytes);
        Address const address = [&](uint32_t const i) -> uint64_t
        {
            if (!indexed)
            {
                return base + static_cast<uint64_t>(int64_t{ i } * stride);
            }
            uint64_t index = 0;
            std::memcpy(&index, &before.v.at(index_offset(i)), index_bytes);
            return base + index;
        };
        memory.fault = no_fault;
        if (rng.chance(30))
        {
            auto const element = static_cast<uint32_t>(rng.below(config.vlmax()));
            memory.fault = address(element) + rng.below(segment_bytes);
        }

        Machine expected = before;
        Memory expected_memory = memory;
        auto const expected_result = reference(load, config, group, eew_bytes, address, expected, expected_memory);

        Machine actual = before;
        Memory actual_memory = memory;
        VLSU::Access const access{
            .vector_field = actual.v.data(),
            .vlen_bytes = config.vlen / 8,
            .vl = config.vl,
            .vstart = config.vstart,
            .masked = config.masked,
            .vd = static_cast<uint8_t>(group.vd),
            .nf = static_cast<uint8_t>(group.nf),
            .field_registers = static_cast<uint8_t>(group.registers),
        };
        auto const call = [&]<VLSU::Direction Dir>() -> VLSU::Result
        {
            return indexed ? VLSU::indexed<Dir>(actual_memory, access, eew_bytes, static_cast<uint8_t>(index_group.vd),
                                                index_bytes, base)
                           : VLSU::strided<Dir>(actual_memory, access, eew_bytes, base, stride);
        };
        auto const actual_result = load ? call.template operator()<VLSU::Direction::Load>()
                                        : call.template operator()<VLSU::Direction::Store>();

        auto detail = "eew=" + std::to_string(eew_bytes * 8) + " nf=" + std::to_string(group.nf) + " vd=v" +
                      std::to_string(group.vd);
        detail += indexed ? " index=e" + std::to_string(width) + ",v" + std::to_string(index_group.vd)
                          : " stride=" + std::to_string(stride);
        detail += memory.fault != no_fault ? " with a faulting address" : "";
        compare(name, config, detail, actual, expected);
        check(name, actual_memory.bytes == expected_memory.bytes, config.describe() + " [" + detail + "]: memory");
        check(name, actual_result.ok == expected_result.ok && actual_result.element == expected_result.element,
              config.describe() + " [" + detail + "]: faulting element " + std::to_string(actual_result.element) +
                  ", expected " + std::to_string(expected_result.element));
    }
}

} // namespace

void test_load_store()
{
    for (bool const indexed : { false, true })
    {
        run(true, indexed);
        run(false, indexed);
    }
    // EMUL = EEW / SEW * LMUL, at least one register
    check("field_registers",
          VLSU::field_registers(32, 8, 2, 1) == 8 && VLSU::field_registers(8, 64, 8, 1) == 1 &&
              VLSU::field_registers(16, 16, 1, 8) == 1,
          "");
}
