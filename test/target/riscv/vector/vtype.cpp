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
/// \file vtype.cpp
/// \brief The vtype helpers of the C interface, for every value of the vtype fields of the V extension
//////////////////////////////////////////////////////////////////////////////////////

#include "harness.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

#include "softvector.h"

using namespace svtest;

namespace
{

auto hex(unsigned const value) -> std::string
{
    char text[16];
    std::snprintf(text, sizeof text, "0x%x", value);
    return text;
}

} // namespace

void test_vtype()
{
    // vtype: [2:0] vlmul (0b100 is reserved), [5:3] vsew (SEW = 8 << vsew, also the reserved codes), [6] vta, [7] vma
    constexpr std::array<unsigned, 8> lmul_numerator{ 1, 2, 4, 8, 1, 1, 1, 1 };
    constexpr std::array<unsigned, 8> lmul_denominator{ 1, 1, 1, 1, 1, 8, 4, 2 };
    for (unsigned vtype = 0; vtype < 0x10000; ++vtype)
    {
        auto const v = static_cast<uint16_t>(vtype);
        unsigned const vlmul = vtype & 7U;
        unsigned const vsew = (vtype >> 3U) & 7U;
        check("vtype_extract",
              vtype_extractLMUL(v) == vlmul && vtype_extractSEW(v) == vsew &&
                  vtype_extractTA(v) == ((vtype >> 6U) & 1U) && vtype_extractMA(v) == ((vtype >> 7U) & 1U),
              hex(vtype));

        uint8_t ta = 0;
        uint8_t ma = 0;
        uint32_t sew = 0;
        uint8_t z_lmul = 0;
        uint8_t n_lmul = 0;
        uint8_t lambda = 0; // matrix extension, not checked here
        int8_t const valid = vtype_decode(v, &ta, &ma, &sew, &z_lmul, &n_lmul, &lambda);
        check("vtype_decode",
              valid == (vlmul == 4 ? -1 : 1) && ta == ((vtype >> 6U) & 1U) && ma == ((vtype >> 7U) & 1U) &&
                  sew == (8U << vsew) && z_lmul == lmul_numerator.at(vlmul) && n_lmul == lmul_denominator.at(vlmul),
              hex(vtype));

        // encode is the inverse of decode on the defined fields
        if (vlmul != 4 && vtype < 0x100)
        {
            check("vtype_encode", vtype_encode(static_cast<uint16_t>(sew), z_lmul, n_lmul, ta, ma, 0) == vtype,
                  hex(vtype));
        }
    }

    // {mew, width}: 0 is EEW 8, 5 to 7 are 16 to 64, with mew the same times 16; the other codes are no vector access
    constexpr std::array<unsigned, 8> eew_of_width{ 8, 0, 0, 0, 0, 16, 32, 64 };
    for (unsigned mew = 0; mew < 256; ++mew)
    {
        for (unsigned width = 0; width < 256; ++width)
        {
            unsigned const eew = eew_of_width.at(width & 7U) << ((mew & 1U) * 4);
            check("vcfg_concatEEW", vcfg_concatEEW(static_cast<uint8_t>(mew), static_cast<uint8_t>(width)) == eew,
                  hex(mew) + " " + hex(width));
        }
    }
}
