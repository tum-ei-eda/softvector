/*
 * Copyright [2020] [Technical University of Munich]
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *    http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
//////////////////////////////////////////////////////////////////////////////////////
/// \file bench.cpp
/// \brief Time per call of instructions of each chapter: svbench [--vlen N] [--lmul 1|2|4] [--rounds N] [filter]
///
/// Uses only the C interface, so that versions of the library can be compared.
//////////////////////////////////////////////////////////////////////////////////////

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <limits>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "softvector.h"

namespace
{

// Register groups, with room for LMUL = 4 and a widened (or narrowed) operand
constexpr uint8_t vd = 8;
constexpr uint8_t vs1 = 16;
constexpr uint8_t vs2 = 24;
constexpr uint8_t rs1 = 1;
constexpr uint8_t xlen = 64;
constexpr uint8_t flen = 64;
constexpr uint8_t rounding_mode = 0;

struct Options
{
    uint32_t vlen = 128;
    uint32_t lmul = 1;
    uint32_t rounds = 50;
    std::string_view filter;
};

// The state and the arguments of the calls
struct Machine
{
    std::vector<uint8_t> v;
    std::vector<uint8_t> memory;
    uint64_t x[32]{};
    double f[32]{};
    uint16_t sew = 0;
    uint16_t vtype = 0;
    uint32_t vlen = 0;
    uint32_t vl = 0;
    uint8_t vm = 1; // 0: masked
};

using Call = std::function<void(Machine &)>;

enum class Operands
{
    Integer, // random bits
    Index,   // vs1 holds element indices
    Float,   // random numbers in [1, 2)
};

struct Case
{
    std::string name;
    Call call;
    Operands operands;
    uint16_t sew;
    bool masked;
    uint64_t repetitions = 0;
    double ns = std::numeric_limits<double>::max();
};

// Adapters for the common parameter lists

auto call(uint8_t (*fn)(void *, uint16_t, uint8_t, uint8_t, uint8_t, uint8_t, uint16_t, uint32_t, uint32_t)) -> Call
{
    return [fn](Machine &m) { fn(m.v.data(), m.vtype, m.vm, vd, vs1, vs2, 0, m.vlen, m.vl); };
}

auto call(uint8_t (*fn)(void *, uint16_t, uint8_t, uint8_t, uint8_t, uint8_t, uint16_t, uint32_t, uint32_t, uint8_t))
    -> Call
{
    return [fn](Machine &m) { fn(m.v.data(), m.vtype, m.vm, vd, vs1, vs2, 0, m.vlen, m.vl, rounding_mode); };
}

auto call(uint8_t (*fn)(void *, void *, uint16_t, uint8_t, uint8_t, uint8_t, uint8_t, uint16_t, uint32_t, uint32_t,
                        uint8_t)) -> Call
{
    return [fn](Machine &m) { fn(m.v.data(), m.x, m.vtype, m.vm, vd, vs2, rs1, 0, m.vlen, m.vl, xlen); };
}

// Without a mask, or with v0 as an operand
auto call(uint8_t (*fn)(void *, uint16_t, uint8_t, uint8_t, uint8_t, uint16_t, uint32_t, uint32_t)) -> Call
{
    return [fn](Machine &m) { fn(m.v.data(), m.vtype, vd, vs1, vs2, 0, m.vlen, m.vl); };
}

auto make_cases() -> std::vector<Case>
{
    std::vector<Case> cases;
    auto const add = [&](std::string const &name, Call const &fn, std::initializer_list<uint16_t> const sews,
                         Operands const operands, bool const maskable = true)
    {
        for (auto const sew : sews)
        {
            auto const with_sew = name + " e" + std::to_string(sew);
            cases.push_back({ .name = with_sew, .call = fn, .operands = operands, .sew = sew, .masked = false });
            if (maskable)
            {
                cases.push_back(
                    { .name = with_sew + " masked", .call = fn, .operands = operands, .sew = sew, .masked = true });
            }
        }
    };
    using enum Operands;

    // Integer
    add("vadd_vv", call(vadd_vv), { 8, 32, 64 }, Integer);
    add("vadd_vx", call(vadd_vx), { 8, 32 }, Integer);
    add("vsll_vv", call(vsll_vv), { 8, 32 }, Integer);
    add("vmul_vv", call(vmul_vv), { 8, 32 }, Integer);
    add("vdiv_vv", call(vdiv_vv), { 8, 32 }, Integer);
    add("vmacc_vv", call(vmacc_vv), { 8, 32 }, Integer);
    add("vwadd_vv", call(vwadd_vv), { 8, 32 }, Integer);
    add("vmseq_vv", call(vmseq_vv), { 8, 32 }, Integer);
    add("vmerge_vv", call(vmerge_vv), { 8, 32 }, Integer, false);

    // Fixed point
    add("vsadd_vv", call(vsadd_vv), { 8, 32 }, Integer);
    add("vssra_vv", call(vssra_vv), { 8, 32 }, Integer);
    add("vnclip_wv", call(vnclip_wv), { 8, 32 }, Integer);

    // Floating point
    add("vfadd_vv", call(vfadd_vv), { 32, 64 }, Float);
    add("vfmacc_vv", call(vfmacc_vv), { 32, 64 }, Float);
    add(
        "vfmacc_vf", [](Machine &m)
        { vfmacc_vf(m.v.data(), m.f, m.vtype, m.vm, vd, vs2, rs1, 0, m.vlen, m.vl, flen, rounding_mode); }, { 64 },
        Float);
    add(
        "vfsqrt_v", [](Machine &m) { vfsqrt_v(m.v.data(), m.vtype, m.vm, vd, vs2, 0, m.vlen, m.vl, rounding_mode); },
        { 32 }, Float);
    add("vfmin_vv", call(vfmin_vv), { 32 }, Float);
    add("vmflt_vv", call(vmflt_vv), { 32 }, Float);
    add("vfwadd_vv", call(vfwadd_vv), { 32 }, Float);
    add(
        "vfcvt_x_f_v", [](Machine &m)
        { vfcvt_x_f_v(m.v.data(), m.vtype, m.vm, vd, vs2, 0, m.vlen, m.vl, rounding_mode); }, { 32 }, Float);

    // Reductions
    add("vredsum_vs", call(vredsum_vs), { 8, 32 }, Integer);
    add("vfredosum_vs", call(vfredosum_vs), { 32 }, Float);

    // Masks
    add("vmand_mm", call(vmand_mm), { 8 }, Integer, false);
    add(
        "vcpop_m", [](Machine &m) { vcpop_m(m.v.data(), m.x, m.vtype, m.vm, rs1 + 1, vs2, 0, m.vlen, m.vl, xlen); },
        { 8 }, Integer);
    add(
        "viota_m", [](Machine &m) { viota_m(m.v.data(), m.vtype, m.vm, vd, vs2, 0, m.vlen, m.vl); }, { 8, 32 },
        Integer);

    // Permutation
    add("vslideup_vx", call(vslideup_vx), { 8, 32 }, Integer);
    add("vslidedown_vx", call(vslidedown_vx), { 8, 32 }, Integer);
    add("vslide1down_vx", call(vslide1down_vx), { 8, 32 }, Integer);
    add("vrgather_vv", call(vrgather_vv), { 8, 32 }, Index);
    add("vcompress_vm", call(vcompress_vm), { 8, 32 }, Integer, false);

    // Loads and stores
    add(
        "vle", [](Machine &m)
        { vload_encoded_unitstride(m.v.data(), m.memory.data(), m.vtype, m.vm, m.sew, vd, 0, m.vlen, m.vl, 0); },
        { 8, 32 }, Integer);
    add(
        "vse", [](Machine &m)
        { vstore_encoded_unitstride(m.v.data(), m.memory.data(), m.vtype, m.vm, m.sew, vd, 0, m.vlen, m.vl, 0); },
        { 8, 32 }, Integer);
    add(
        "vlse", [](Machine &m)
        { vload_encoded_stride(m.v.data(), m.memory.data(), m.vtype, m.vm, m.sew, vd, 0, m.vlen, m.vl, 0, 16); },
        { 8, 32 }, Integer);
    return cases;
}

template <typename T>
void set(Machine &m, size_t const reg, size_t const i, T const value)
{
    std::memcpy(&m.v.at((reg * m.vlen / 8) + (i * sizeof(T))), &value, sizeof(T));
}

// The same state in every round and for every version of the library
auto make_machine(Case const &c, Options const &options) -> Machine
{
    std::mt19937_64 random(1);
    Machine m;
    m.sew = c.sew;
    m.vlen = options.vlen;
    m.vl = options.vlen * options.lmul / c.sew;
    m.vtype = static_cast<uint16_t>((std::countr_zero(c.sew / 8U) << 3) | std::countr_zero(options.lmul));
    m.vm = c.masked ? 0 : 1;
    m.x[rs1] = 1;
    m.f[rs1] = 1.5;
    m.v.resize(size_t{ 32 } * m.vlen / 8);
    m.memory.resize(size_t{ m.vl } * 16);
    std::generate(m.v.begin(), m.v.end(), [&] { return static_cast<uint8_t>(random()); });
    std::fill_n(m.v.begin(), m.vlen / 8, uint8_t{ 0x66 }); // v0: half of the elements, also for vl = 2

    size_t const size = m.v.size() - (size_t{ 8 } * m.vlen / 8); // from v8, v0 is the mask
    if (c.operands == Operands::Float)
    {
        for (size_t i = 0; i < size / (c.sew / 8); ++i)
        {
            if (c.sew == 32)
            {
                set(m, vd, i, static_cast<uint32_t>(0x3f800000U | (random() >> 41U)));
            }
            else
            {
                set(m, vd, i, uint64_t{ 0x3ff0000000000000U } | (random() >> 12U));
            }
        }
    }
    else if (c.operands == Operands::Index)
    {
        for (size_t i = 0; i < m.vl; ++i)
        {
            auto const index = random() % m.vl;
            c.sew == 8 ? set(m, vs1, i, static_cast<uint8_t>(index)) : set(m, vs1, i, static_cast<uint32_t>(index));
        }
    }
    return m;
}

auto measure(Case const &c, Options const &options, uint64_t const repetitions) -> double
{
    auto m = make_machine(c, options);
    c.call(m); // warm up
    auto const start = std::chrono::steady_clock::now();
    for (uint64_t i = 0; i < repetitions; ++i)
    {
        c.call(m);
    }
    std::chrono::duration<double, std::nano> const time = std::chrono::steady_clock::now() - start;
    return time.count();
}

[[noreturn]] void usage()
{
    std::fprintf(stderr, "Usage: svbench [--vlen N] [--lmul 1|2|4] [--rounds N] [filter]\n"
                         "Prints the shortest time per call (ns) of all rounds, for vl = VLMAX.\n");
    std::exit(EXIT_FAILURE);
}

auto parse(int const argc, char **argv) -> Options
{
    Options options;
    for (int i = 1; i < argc; ++i)
    {
        std::string_view const arg = argv[i];
        if (!arg.starts_with("--"))
        {
            options.filter = arg;
            continue;
        }
        if (i + 1 == argc)
        {
            usage();
        }
        auto const value = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 0));
        if (arg == "--vlen" && std::has_single_bit(value) && value >= 64)
        {
            options.vlen = value;
        }
        else if (arg == "--lmul" && std::has_single_bit(value) && value <= 4)
        {
            options.lmul = value;
        }
        else if (arg == "--rounds" && value > 0)
        {
            options.rounds = value;
        }
        else
        {
            usage();
        }
    }
    return options;
}

} // namespace

auto main(int argc, char **argv) -> int
{
    constexpr double round_ns = 100'000;

    auto const options = parse(argc, argv);
    auto cases = make_cases();
    std::erase_if(cases, [&](Case const &c) { return c.name.find(options.filter) == std::string::npos; });

    for (auto &c : cases)
    {
        uint64_t repetitions = 1;
        while (measure(c, options, repetitions) < round_ns)
        {
            repetitions *= 2;
        }
        c.repetitions = repetitions;
    }
    // All cases in each round, so that a disturbance does not hit all measurements of one case
    for (uint32_t round = 0; round < options.rounds; ++round)
    {
        for (auto &c : cases)
        {
            c.ns = std::min(c.ns, measure(c, options, c.repetitions) / static_cast<double>(c.repetitions));
        }
    }
    for (auto const &c : cases)
    {
        std::printf("%-26s %9.2f\n", c.name.c_str(), c.ns);
    }
    return EXIT_SUCCESS;
}
