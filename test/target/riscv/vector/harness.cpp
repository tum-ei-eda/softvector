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
/// \brief The test program: softvector-reference-test [suite ...], all suites by default
//////////////////////////////////////////////////////////////////////////////////////

#include "harness.hpp"

#include <algorithm>
#include <array>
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
};

} // namespace

void svtest::check(std::string const &name, bool const ok, std::string const &detail)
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

auto main(int argc, char **argv) -> int
{
    // Line buffered, so that a crash does not lose the failures reported before it
    std::setvbuf(stdout, nullptr, _IOLBF, BUFSIZ);

    std::vector<std::string_view> const selected(argv + 1, argv + argc);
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
        suite.run();
        std::printf("%-15s %8u checks, %u failed\n", suite.name.data(), checks, failures);
        passed = passed && failures == 0;
    }
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
