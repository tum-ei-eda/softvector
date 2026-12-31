//////////////////////////////////////////////////////////////////////////////////////
/// \file softfloat-include.hpp
/// \brief Includes softfloat, either the bundled (spike) one, or an external one
/// (see SOFTVECTOR_BUNDLED_SOFTFLOAT in CMakeLists.txt).
//////////////////////////////////////////////////////////////////////////////////////

#pragma once

#ifdef SOFTVECTOR_SOFTFLOAT_EXT_HEADER
// External softfloat: Berkeley's softfloat.h has no C++ guard, and lacks the
// declarations of spike's extensions (f*_classify, f*_recip7, ...), which come
// from the header given in SOFTVECTOR_SOFTFLOAT_EXT_HEADER.
extern "C"
{
#include "softfloat.h"
#include SOFTVECTOR_SOFTFLOAT_EXT_HEADER
}
#else
#include "softfloat.h"
#endif
