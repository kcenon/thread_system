// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#pragma once

// Deprecated: include <kcenon/thread/utils/convert_string.h> instead.
// This forwarding header will be removed in the next minor release.

#if defined(__GNUC__) || defined(__clang__)
#  pragma GCC warning "utilities/include/convert_string.h is deprecated; include <kcenon/thread/utils/convert_string.h> instead"
#elif defined(_MSC_VER)
#  pragma message("warning: utilities/include/convert_string.h is deprecated; include <kcenon/thread/utils/convert_string.h> instead")
#endif

#include <kcenon/thread/utils/convert_string.h>
