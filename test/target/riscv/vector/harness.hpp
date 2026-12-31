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

#include <string>

namespace svtest
{

// Counts a check. If it failed, prints the name and the detail, at most 3 times per name.
void check(std::string const &name, bool ok, std::string const &detail);

} // namespace svtest

// One suite per chapter of the specification
void test_vtype();
