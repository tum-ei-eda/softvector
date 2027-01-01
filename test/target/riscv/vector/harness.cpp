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
/// \file harness.cpp
/// \brief The test program: softvector-reference-test [--seed N] [--iterations N] [suite ...], all suites by
///        default
//////////////////////////////////////////////////////////////////////////////////////

#include "harness.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace
{

// Of the current suite
unsigned checks = 0;
unsigned failures = 0;

std::map<std::string, unsigned> printed;

struct Suite
{
    std::string_view name;
    void (*run)();
};

constexpr std::array suites{
    Suite{ "vtype", test_vtype },
    Suite{ "load_store", test_load_store },
};

} // namespace

namespace svtest
{

Random rng;
unsigned iterations = 1000;

auto Config::vtype() const -> uint16_t
{
    auto const vsew = static_cast<unsigned>(std::countr_zero(sew / 8));
    auto const vlmul = static_cast<unsigned>(lmul_log2) & 0b111U;
    return static_cast<uint16_t>((vsew << 3U) | vlmul);
}

auto Config::vlmax() const -> uint32_t
{
    return lmul_log2 >= 0 ? (vlen << lmul_log2) / sew : (vlen >> -lmul_log2) / sew;
}

auto Config::describe() const -> std::string
{
    auto const lmul = lmul_log2 >= 0 ? "m" + std::to_string(1 << lmul_log2) : "mf" + std::to_string(1 << -lmul_log2);
    return "e" + std::to_string(sew) + " " + lmul + " VLEN=" + std::to_string(vlen) + " vl=" + std::to_string(vl) +
           " vstart=" + std::to_string(vstart) + (masked ? " masked" : "");
}

auto random_config() -> Config
{
    Config config;
    do
    {
        config.sew = rng.pick(std::array{ 8U, 16U, 32U, 64U });
        config.lmul_log2 = static_cast<int>(rng.below(7)) - 3;
        config.vlen = rng.pick(std::array{ 64U, 128U, 256U, 512U, 1024U });
    } while (config.vlmax() == 0);

    auto const vlmax = config.vlmax();
    auto const vl_choice = rng.below(100);
    config.vl = vl_choice < 5 ? 0 : vl_choice < 35 ? vlmax : 1 + static_cast<uint32_t>(rng.below(vlmax));
    config.vstart = rng.chance(70) ? 0 : static_cast<uint16_t>(rng.below(vlmax));
    config.masked = rng.chance(50);
    return config;
}

Machine::Machine(unsigned const vlen) : vlen(vlen), v(size_t{ n_registers } * vlen / 8)
{
    std::generate(v.begin(), v.end(), [] { return static_cast<uint8_t>(rng.next()); });
    if (rng.chance(50))
    {
        std::fill_n(v.begin(), vlenb(), rng.pick(std::array<uint8_t, 3>{ 0xff, 0x00, 0x55 }));
    }
}

void check(std::string const &name, bool const ok, std::string const &detail)
{
    ++checks;
    if (ok)
    {
        return;
    }
    ++failures;
    if (++printed[name] <= 3)
    {
        std::printf("FAIL %s: %s\n", name.c_str(), detail.c_str());
    }
}

void compare(std::string const &name, Config const &config, std::string const &detail, Machine const &actual,
             Machine const &expected)
{
    std::string difference;
    if (actual.ret != expected.ret)
    {
        difference = "returned " + std::to_string(actual.ret) + ", expected " + std::to_string(expected.ret);
    }
    else if (actual.v != expected.v)
    {
        auto const first = std::mismatch(actual.v.begin(), actual.v.end(), expected.v.begin());
        auto const byte = static_cast<size_t>(first.first - actual.v.begin());
        difference = "v" + std::to_string(byte / actual.vlenb()) + " byte " + std::to_string(byte % actual.vlenb()) +
                     " is " + std::to_string(*first.first) + ", expected " + std::to_string(*first.second);
    }
    check(name, difference.empty(), config.describe() + " [" + detail + "]: " + difference);
}

} // namespace svtest

auto main(int argc, char **argv) -> int
{
    // Line buffered, so that a crash does not lose the failures reported before it
    std::setvbuf(stdout, nullptr, _IOLBF, BUFSIZ);

    uint64_t seed = 1;
    std::vector<std::string_view> selected;
    for (int i = 1; i < argc; ++i)
    {
        std::string_view const arg = argv[i];
        if (arg == "--seed" && i + 1 < argc)
        {
            seed = std::strtoull(argv[++i], nullptr, 0);
        }
        else if (arg == "--iterations" && i + 1 < argc)
        {
            svtest::iterations = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 0));
        }
        else
        {
            selected.push_back(arg);
        }
    }
    for (auto const name : selected)
    {
        if (std::none_of(suites.begin(), suites.end(), [name](Suite const &suite) { return suite.name == name; }))
        {
            std::fprintf(stderr, "unknown suite: %s\n", name.data());
            return EXIT_FAILURE;
        }
    }

    bool passed = true;
    for (auto const &suite : suites)
    {
        if (!selected.empty() && std::find(selected.begin(), selected.end(), suite.name) == selected.end())
        {
            continue;
        }
        checks = 0;
        failures = 0;
        svtest::rng.seed(seed);
        suite.run();
        std::printf("%-15s %8u checks, %u failed\n", suite.name.data(), checks, failures);
        passed = passed && failures == 0;
    }
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
