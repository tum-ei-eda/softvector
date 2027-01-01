/*
 * Copyright [2020] [Technical University of Munich]
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
//////////////////////////////////////////////////////////////////////////////////////
/// \file lsu.hpp
/// \brief Defines helpers implementing load/stores after
/// https://github.com/riscv/riscv-v-spec/blob/0.9/v-spec.adoc#vector-loads-and-stores
/// \date 06/23/2020
//////////////////////////////////////////////////////////////////////////////////////

#ifndef __RVVHL_VLSU_H__
#define __RVVHL_VLSU_H__

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include "base/base.hpp"

namespace VLSU
{

// Loads and stores after the RISC-V V specification 1.0, chapter 7
// (https://github.com/riscv/riscv-v-spec/blob/v1.0/v-spec.adoc#vector-loads-and-stores).
//
// All functions are templates on a memory accessor, see MemoryAccessor, so that the simulator can provide its own
// memory model (bus, MMU, MMIO, access faults) without the overhead of a type erased function call per element.
//
// The functions only implement the data movement. Checking the legality of the instruction (EMUL, register group
// alignment and overlap, vill) and updating vl (fault-only-first) or vstart (on a fault) is left to the caller.

//////////////////////////////////////////////////////////////////////////////////////
/// \brief Memory accessor used by all loads and stores.
///
/// read/write access n_bytes at address and return false on an access fault, in which
/// case the access must not have had a (visible) effect. Accesses are at most one
/// element (1, 2, 4 or 8 bytes), except for contiguous accesses (unit-stride,
/// unmasked, no segments), which are attempted as one access first. If such a
/// contiguous access fails, it is repeated element by element to find the faulting
/// element.
template <typename T>
concept MemoryAccessor = requires(T &memory, uint64_t address, uint8_t *dest, uint8_t const *src, size_t n_bytes) {
    { memory.read(address, dest, n_bytes) } -> std::convertible_to<bool>;
    { memory.write(address, src, n_bytes) } -> std::convertible_to<bool>;
};

/// \brief Memory accessor for a plain host memory array, without access checks.
struct RawMemory
{
    uint8_t *memory;

    bool read(uint64_t const address, uint8_t *const dest, size_t const n_bytes) const
    {
        std::memcpy(dest, memory + address, n_bytes);
        return true;
    }

    bool write(uint64_t const address, uint8_t const *const src, size_t const n_bytes) const
    {
        std::memcpy(memory + address, src, n_bytes);
        return true;
    }
};

enum class Direction
{
    Load,
    Store
};

/// \brief Result of a load or store.
struct Result
{
    /// False if an access fault occurred
    bool ok = true;
    /// Element index of the faulting access. For a fault-only-first load this is the new vl
    /// (if > 0), otherwise the vstart of the trap.
    uint32_t element = 0;
};

/// \brief Common parameters of all loads and stores.
struct Access
{
    uint8_t *vector_field;     //!< Vector register file. One dimensional [0..32*VLEN/8-1] byte array
    uint32_t vlen_bytes;       //!< VLEN [bytes]
    uint32_t vl;               //!< Vector length [elements], i.e. evl for mask and whole register accesses
    uint32_t vstart;           //!< Starting element [index]
    bool masked;               //!< Masked by v0, i.e. vm == 0
    uint8_t vd;                //!< Destination (load) or source (store, vs3) register [index]
    uint8_t nf;                //!< Number of fields (segments), 1 for non-segment accesses
    uint8_t field_registers;   //!< Registers per field, max(1, EMUL) (max(1, LMUL) for indexed accesses)
};

namespace detail
{

inline bool is_active(Access const &access, uint32_t const element)
{
    return !access.masked || ((access.vector_field[element >> 3] >> (element & 0b111)) & 1);
}

inline uint8_t *element_pointer(Access const &access, uint32_t const field, uint32_t const element,
                                uint32_t const element_bytes)
{
    auto const reg = access.vd + field * access.field_registers;
    return access.vector_field + reg * access.vlen_bytes + element * element_bytes;
}

template <Direction Dir, MemoryAccessor Memory>
bool transfer(Memory &memory, uint64_t const address, uint8_t *const reg, size_t const n_bytes)
{
    if constexpr (Dir == Direction::Load)
    {
        return memory.read(address, reg, n_bytes);
    }
    else
    {
        return memory.write(address, reg, n_bytes);
    }
}

} // namespace detail

//////////////////////////////////////////////////////////////////////////////////////
/// \brief Unit-stride and strided accesses, including segments, mask (vlm/vsm: eew 1,
/// evl = ceil(vl / 8)) and whole register accesses (vl<nf>r/vs<nf>r: evl = nf * VLEN /
/// EEW, unmasked, nf = 1, field_registers = 1).
///
/// Field f of element i is at base + i * stride + f * eew_bytes in memory, for a
/// unit-stride access the stride is nf * eew_bytes.
template <Direction Dir, MemoryAccessor Memory>
Result strided(Memory &memory, Access const &access, uint32_t const eew_bytes, uint64_t const base,
               int64_t const stride)
{
    if (access.vstart >= access.vl)
    {
        return {};
    }

    // Fast path for the common case: one contiguous access
    if (!access.masked && access.nf == 1 && stride == static_cast<int64_t>(eew_bytes))
    {
        auto const n_bytes = (access.vl - access.vstart) * eew_bytes;
        if (detail::transfer<Dir>(memory, base + access.vstart * eew_bytes,
                                  detail::element_pointer(access, 0, access.vstart, eew_bytes), n_bytes))
        {
            return {};
        }
        // Repeat element by element to find the faulting element
    }

    for (uint32_t i = access.vstart; i < access.vl; ++i)
    {
        if (!detail::is_active(access, i))
        {
            continue;
        }
        auto address = base + static_cast<uint64_t>(static_cast<int64_t>(i) * stride);
        for (uint32_t field = 0; field < access.nf; ++field)
        {
            if (!detail::transfer<Dir>(memory, address, detail::element_pointer(access, field, i, eew_bytes),
                                       eew_bytes))
            {
                return { .ok = false, .element = i };
            }
            address += eew_bytes;
        }
    }
    return {};
}

//////////////////////////////////////////////////////////////////////////////////////
/// \brief Indexed (ordered and unordered) accesses, including segments.
///
/// The index vector (vs2) has EEW index_eew_bytes and EMUL = (EEW / SEW) * LMUL, the
/// data has SEW sew_bytes and LMUL. Indices are zero extended (and truncated to 64 bit).
/// Field f of element i is at base + index[i] + f * sew_bytes in memory.
template <Direction Dir, MemoryAccessor Memory>
Result indexed(Memory &memory, Access const &access, uint32_t const sew_bytes, uint8_t const vs2,
               uint32_t const index_eew_bytes, uint64_t const base)
{
    auto const *const indices = access.vector_field + vs2 * access.vlen_bytes;
    for (uint32_t i = access.vstart; i < access.vl; ++i)
    {
        if (!detail::is_active(access, i))
        {
            continue;
        }
        uint64_t offset = 0;
        // Little endian host: the low bytes of offset are the index
        std::memcpy(&offset, indices + i * index_eew_bytes, index_eew_bytes);
        auto address = base + offset;
        for (uint32_t field = 0; field < access.nf; ++field)
        {
            if (!detail::transfer<Dir>(memory, address, detail::element_pointer(access, field, i, sew_bytes),
                                       sew_bytes))
            {
                return { .ok = false, .element = i };
            }
            address += sew_bytes;
        }
    }
    return {};
}

//////////////////////////////////////////////////////////////////////////////////////
/// \brief Registers per field of a (segment) access, max(1, EMUL) with EMUL = (EEW / SEW)
/// * LMUL = (eew * lmul_num) / (sew * lmul_denom).
constexpr uint8_t field_registers(uint32_t const eew, uint32_t const sew, uint32_t const lmul_num,
                                  uint32_t const lmul_denom)
{
    auto const num = eew * lmul_num;
    auto const denom = sew * lmul_denom;
    return num <= denom ? 1 : static_cast<uint8_t>(num / denom);
}

//////////////////////////////////////////////////////////////////////////////////////
// The old functions, to be replaced by the ones above

using MemoryAccessFunction = std::function<void(size_t, uint8_t *, size_t)>;
using IndexCalcFunction = std::function<size_t(size_t)>;

/* EEW-based */
//////////////////////////////////////////////////////////////////////////////////////
/// @brief Load <vl>-times <eew>-elements through readMem function into vector register file
VILL::vpu_return_t load_eew(
    MemoryAccessFunction func_read_mem, //!< Function for memory read access
    uint8_t *const vec_reg_mem, //!< Vector register file memory space. One dimensional [0..32*VLEN-1] byte array
    [[maybe_unused]] uint64_t const emul_num,   //!< Effective register multiplicity numerator
    [[maybe_unused]] uint64_t const emul_denom, //!< Effective register multiplicity denominator
    uint16_t const eew_bytes,                   //!< Effective element width [bytes]
    uint32_t const vec_len,                     //!< Vector length [elements]
    uint16_t const vec_reg_len_bytes,           //!< Vector register length [bytes]
    uint16_t const vd,                          //!< Destination vector [index]
    uint64_t const src_mem_start,               //!< Source memory start address
    uint16_t const vec_elem_start,              //!< Starting element [index]
    uint8_t const mask_f,                       //!< Vector mask flag. 1: masking 0: no masking
    int16_t const stride_bytes                  //!< Stride length [bytes]
);

//////////////////////////////////////////////////////////////////////////////////////
/// @brief Load <vl>-times <eew>-elements through readMem function into vector register file, but not
///        necessarily sequentially. the func_index_calc function is used to calculate which element of the vector 
///        register should be written to. else identical to load_eew.
VILL::vpu_return_t load_eew_indexcalc(
    VLSU::MemoryAccessFunction func_read_mem, 
    VLSU::IndexCalcFunction func_index_calc,
    uint8_t *const vector_field,
    uint64_t const emul_num,
    uint64_t const emul_denom,
    uint16_t const eew_bytes,
    uint32_t const vec_len,
    uint16_t const vec_reg_len_bytes,
    uint16_t const vd,
    uint64_t const src_mem_start,
    uint16_t const vstart,
    uint8_t const mask_f,
    int16_t const stride_bytes
);

template <bool Masked>
VILL::vpu_return_t load_unitstride(
    MemoryAccessFunction func_read_mem, //!< Function for memory read access
    uint8_t *const vector_field, //!< Vector register file memory space. One dimensional [0..32*VLEN-1] byte array
    uint16_t const eew_bytes,    //!< Effective element width [bytes]
    uint16_t const vl,           //!< Vector length [elements]
    uint16_t const vlen_bytes,   //!< Vector register length [bytes]
    uint16_t const vd,           //!< Destination vector [index]
    uint64_t src_mem_offset,     //!< Source memory start address
    uint16_t const vstart        //!< Starting element [index]
)
{
    auto const vd_base = vd * vlen_bytes;
    src_mem_offset += (vstart * eew_bytes);

    // Fast path for common case
    // Unmasked loads with stride = eew can be done in one go
    if constexpr (!Masked)
    {
        // We can do it with one request
        func_read_mem(src_mem_offset, vector_field + vd_base + (vstart * eew_bytes), (vl - vstart) * eew_bytes);
        return VILL::VPU_RETURN::NO_EXCEPT;
    }

    for (size_t i = vstart; i < vl; ++i)
    {
        if constexpr (Masked)
        {
            if (!(vector_field[i >> 3] >> (i & 0b111) & 1))
            {
                src_mem_offset += eew_bytes;
                continue;
            }
        }
        func_read_mem(src_mem_offset, vector_field + vd_base + (i * eew_bytes), eew_bytes);
        src_mem_offset += eew_bytes;
    }

    return VILL::VPU_RETURN::NO_EXCEPT;
}

template <bool Masked>
VILL::vpu_return_t load_eew_v2(
    MemoryAccessFunction func_read_mem, //!< Function for memory read access
    uint8_t *const vector_field, //!< Vector register file memory space. One dimensional [0..32*VLEN-1] byte array
    uint16_t const eew_bytes,    //!< Effective element width [bytes]
    uint16_t const vl,           //!< Vector length [elements]
    uint16_t const vlen_bytes,   //!< Vector register length [bytes]
    uint16_t const vd,           //!< Destination vector [index]
    uint64_t src_mem_offset,     //!< Source memory start address
    uint16_t const vstart,       //!< Starting element [index]
    int16_t const stride_bytes   //!< Stride length [bytes]
)
{
    auto const vd_base = vd * vlen_bytes;
    src_mem_offset += (vstart * stride_bytes);

    // Fast path for common case
    // Unmasked loads with stride = eew can be done in one go
    if constexpr (!Masked)
    {
        if (eew_bytes == stride_bytes)
        {
            // We can do it with one request
            func_read_mem(src_mem_offset, vector_field + vd_base + (vstart * eew_bytes), (vl - vstart) * eew_bytes);
            return VILL::VPU_RETURN::NO_EXCEPT;
        }
    }

    for (size_t i = vstart; i < vl; ++i)
    {
        if constexpr (Masked)
        {
            if (!(vector_field[i >> 3] >> (i & 0b111) & 1))
            {
                src_mem_offset += stride_bytes;
                continue;
            }
        }
        func_read_mem(src_mem_offset, vector_field + vd_base + (i * eew_bytes), eew_bytes);
        src_mem_offset += stride_bytes;
    }

    return VILL::VPU_RETURN::NO_EXCEPT;
}

//////////////////////////////////////////////////////////////////////////////////////
/// \brief Store <vl>-times <eew>-elements through func_write_mem function from vector register file
VILL::vpu_return_t store_eew(
    MemoryAccessFunction func_write_mem, //!< Function for memory write access
    uint8_t *vec_reg_mem,       //!< Vector register file memory space. One dimensional [0..32*VLEN-1] byte array
    uint64_t emul_num,          //!< Effective register multiplicity numerator
    uint64_t emul_denom,        //!< Effective register multiplicity denominator
    uint16_t eew_bytes,         //!< Effective element width [bytes]
    uint32_t vec_len,           //!< Vector length [elements]
    uint16_t vec_reg_len_bytes, //!< Vector register length [bytes]
    uint16_t src_vec_reg,       //!< Source vector register [index]
    uint64_t dst_mem_start,     //!< Destination memory start address
    uint16_t vec_elem_start,    //!< Starting element [index]
    uint8_t mask_f,             //!< Vector mask flag. 1: masking 0: no masking
    int16_t stride_bytes        //!< Stride length [bytes]
);

////////////////////////////////////////////////////////////////////////////////////
/// @brief see load_eew_indexcalc
VILL::vpu_return_t store_eew_indexcalc(
    VLSU::MemoryAccessFunction func_write_mem,
    VLSU::IndexCalcFunction func_index_calc,
    uint8_t *vec_reg_mem, 
    uint64_t emul_num,
    uint64_t emul_denom,
    uint16_t eew_bytes,
    uint32_t vec_len,
    uint16_t vec_reg_len_bytes,
    uint16_t src_vec_reg,
    uint64_t dst_mem_start,
    uint16_t vec_elem_start,
    uint8_t mask_f,
    int16_t stride_bytes
);



template <bool Masked>
VILL::vpu_return_t store_eew_v2(
    MemoryAccessFunction func_write_mem, //!< Function for memory read access
    uint8_t *const vector_field, //!< Vector register file memory space. One dimensional [0..32*VLEN-1] byte array
    uint16_t const eew_bytes,    //!< Effective element width [bytes]
    uint16_t const vl,           //!< Vector length [elements]
    uint16_t const vlen_bytes,   //!< Vector register length [bytes]
    uint16_t const vs3,          //!< Destination vector [index]
    uint64_t dest_mem_offset,    //!< Source memory start address
    uint16_t const vstart,       //!< Starting element [index]
    int16_t const stride_bytes   //!< Stride length [bytes]
)
{
    auto const vs3_base = vs3 * vlen_bytes;
    dest_mem_offset += (vstart * stride_bytes);

    // Fast path for common case
    // Unmasked stores with stride = eew can be done in one go
    if constexpr (!Masked)
    {
        if (eew_bytes == stride_bytes)
        {
            // We can do it with one request
            func_write_mem(dest_mem_offset, vector_field + vs3_base + (vstart * eew_bytes), (vl - vstart) * eew_bytes);
            return VILL::VPU_RETURN::NO_EXCEPT;
        }
    }

    for (size_t i = vstart; i < vl; ++i)
    {
        if constexpr (Masked)
        {
            if (!(vector_field[i >> 3] >> (i & 0b111) & 1))
            {
                dest_mem_offset += stride_bytes;
                continue;
            }
        }
        func_write_mem(dest_mem_offset, vector_field + vs3_base + (i * eew_bytes), eew_bytes);
        dest_mem_offset += stride_bytes;
    }

    return VILL::VPU_RETURN::NO_EXCEPT;
}

//////////////////////////////////////////////////////////////////////////////////////
/// @brief Load <vl>-times <sew>-elements with <eew>-offsets (vs2) through readMem function into vector register
/// file
auto load_indices(
    MemoryAccessFunction func_read_mem, //!< Function for memory read access
    uint8_t *vec_reg_mem,           //!< Vector register file memory space. One dimensional [0..32*VLEN-1] byte array
    VInstrInfo const &v_instr_info, //!< Struct containing vector instruction information
    uint16_t reg_vd,                //!< Destination vector register [index]
    uint16_t reg_vs2,               //!< Index source vector register [index]
    uint64_t src_mem_start,         //!< Source memory start address
    uint16_t eew                    //!< Effective element width [bits]
    ) -> VILL::vpu_return_t;

//////////////////////////////////////////////////////////////////////////////////////
/// @brief Store <vl>-times <sew>-elements with <eew>-offsets (vs2) through func_write_mem function from vector
/// register file
auto store_indices(
    MemoryAccessFunction func_write_mem, //!< Function for memory read access
    uint8_t *vec_reg_mem,           //!< Vector register file memory space. One dimensional [0..32*VLEN-1] byte array
    VInstrInfo const &v_instr_info, //!< Struct containing vector instruction information
    uint16_t reg_vs3,               //!< Source vector register [index]
    uint16_t reg_vs2,               //!< Index source vector registers [index]
    uint64_t dst_mem_start,         //!< Source memory start address
    uint16_t eew,                   //!< Effective element width [bits]
    uint8_t nf                      //!< Number of fields
    ) -> VILL::vpu_return_t;

template <bool Masked>
VILL::vpu_return_t load_indices_v2(MemoryAccessFunction func_read_mem, uint8_t *const vector_field,
                                   VInstrInfo const &v_instr_info, uint16_t const vd, uint16_t const vs2,
                                   uint64_t const src_mem_start, uint16_t const eew)
{
    auto const sew = v_instr_info.sew;
    auto const sew_bytes = v_instr_info.sew >> 3;
    auto const eew_bytes = eew >> 3;
    auto const vlen = v_instr_info.vector_register_length;
    auto const vl = v_instr_info.vector_length;
    auto const vstart = v_instr_info.start_element;
    auto const vs2_base = vs2 * (vlen / eew); // Offsets
    auto const vd_base = vd * (vlen / sew);   // Destination

    for (size_t i = vstart; i < vl; ++i)
    {
        if constexpr (Masked)
        {
            if ((vector_field[i >> 3] >> (i % 0b111)) & 1)
            {
                continue;
            }
        }
        // TODO: Overflow possible? Checking?
        uint64_t vs2_offset = 0;
        std::memcpy(&vs2_offset, vector_field + vs2_base + (i * eew_bytes), eew_bytes);
        size_t mem_offset = src_mem_start + vs2_offset;
        func_read_mem(mem_offset, vector_field + vd_base + (i * sew_bytes), sew_bytes);
    }

    return VILL::VPU_RETURN::NO_EXCEPT;
}

template <bool Masked>
VILL::vpu_return_t store_indices_v2(MemoryAccessFunction func_write_mem, uint8_t *const vector_field,
                                    VInstrInfo const &v_instr_info, uint16_t const vs3, uint16_t const vs2,
                                    uint64_t const dest_mem_start, uint16_t const eew, uint8_t const nf)
{
    auto const sew = v_instr_info.sew;
    auto const sew_bytes = v_instr_info.sew >> 3;
    auto const eew_bytes = eew >> 3;
    auto const vlen = v_instr_info.vector_register_length;
    auto const vl = v_instr_info.vector_length;
    auto const vstart = v_instr_info.start_element;
    auto const vs2_base = vs2 * (vlen / eew); // Offsets
    auto const vs3_base = vs3 * (vlen / sew); // Source

    for (size_t i = vstart; i < vl; ++i)
    {
        if constexpr (Masked)
        {
            if ((vector_field[i >> 3] >> (i % 0b111)) & 1)
            {
                continue;
            }
        }

        uint64_t vs2_offset = 0;
        std::memcpy(&vs2_offset, vector_field + vs2_base + (i * eew_bytes), eew_bytes);

        size_t mem_offset = dest_mem_start + vs2_offset;

        // TODO: Check if this is still relevant (ChipsAlliance Tests)
        // This ordering is done to match the store order in the testing repository.
        // However, the speficiation states that stores can occur in any order,
        // so the tests should reflect that in the future.
        for (size_t field = 0; field < nf; field++)
        {
            auto const field_reg_base =
                vs3_base + std::max(field * (vlen / sew),
                                    field * (v_instr_info.lmul_num / v_instr_info.lmul_denom) * (vlen / sew));

            func_write_mem(mem_offset, vector_field + field_reg_base + (i * sew_bytes), sew_bytes);
            mem_offset += sew_bytes;
        }
    }

    return VILL::VPU_RETURN::NO_EXCEPT;
}

} // namespace VLSU

#endif /* __RVVHL_VLSU_H__ */
