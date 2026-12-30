// Force-included into every C++ translation unit built by ftlc (see
// shlibs/ftlc/build_ftlc.py). The pinned DAB-Radio engine reaches its
// tcb::span header both through the include path and through relative
// includes; providing the std::span mapping here and pre-setting tcb's
// include guard makes every path resolve to the same definition.
#pragma once

#include <span>
#include <utility>

#ifndef TCB_SPAN_HPP_INCLUDED
#define TCB_SPAN_HPP_INCLUDED
#endif

#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif

namespace tcb {

using std::span;
using std::dynamic_extent;
using std::as_bytes;
using std::as_writable_bytes;

template <typename... Args>
auto make_span(Args&&... args) {
    return std::span(std::forward<Args>(args)...);
}

} // namespace tcb
