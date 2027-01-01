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
/// \file harness.hpp
/// \brief Tests of the C interface against the specification
//////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace svtest
{

constexpr unsigned n_registers = 32;

// Pseudo-random numbers, the same sequence for a seed
class Random
{
  public:
    void seed(uint64_t const value) { engine_.seed(value); }
    auto next() -> uint64_t { return engine_(); }
    // In [0, n)
    auto below(uint64_t const n) -> uint64_t { return next() % n; }
    auto chance(unsigned const percent) -> bool { return below(100) < percent; }
    template <typename T, size_t N>
    auto pick(std::array<T, N> const &values) -> T
    {
        return values.at(below(N));
    }

  private:
    std::mt19937_64 engine_;
};

extern Random rng;

// Random cases per instruction
extern unsigned iterations;

// The configuration of an instruction
struct Config
{
    unsigned sew = 8;
    int lmul_log2 = 0;
    unsigned vlen = 128;
    uint32_t vl = 0;
    uint16_t vstart = 0;
    bool masked = false;

    [[nodiscard]] auto vtype() const -> uint16_t;
    [[nodiscard]] auto vlmax() const -> uint32_t;
    // The vm bit of the instruction
    [[nodiscard]] auto vm() const -> uint8_t { return masked ? 0 : 1; }
    [[nodiscard]] auto describe() const -> std::string;
};

// A random configuration with VLMAX >= 1. vl and vstart are often edge cases, vstart can be larger than vl.
auto random_config() -> Config;

// The state that an instruction changes: the vector registers and the return value
struct Machine
{
    // Random registers, v0 is often a regular mask (all ones, all zeros, alternating)
    explicit Machine(unsigned vlen);

    [[nodiscard]] auto vlenb() const -> unsigned { return vlen / 8; }
    // Bit i of the mask in v0
    [[nodiscard]] auto mask_bit(size_t i) const -> bool { return ((v.at(i / 8) >> (i % 8)) & 1U) != 0; }

    unsigned vlen;
    std::vector<uint8_t> v;
    uint8_t ret = 0;
};

// Counts a check. If it failed, prints the name and the detail, at most 3 times per name.
void check(std::string const &name, bool ok, std::string const &detail);

// Checks that the state after an instruction (actual) is the expected one. A failure prints the configuration, the
// detail and the first difference.
void compare(std::string const &name, Config const &config, std::string const &detail, Machine const &actual,
             Machine const &expected);

} // namespace svtest

// One suite per chapter of the specification
void test_vtype();
void test_load_store();
