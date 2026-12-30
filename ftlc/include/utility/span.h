// FTLC shim: the pinned DAB-Radio engine uses tcb::span. ftlc's C++23 libc++
// exposes std::span correctly while tcb::span's SFINAE'd constructors fail to
// instantiate, so map the tcb namespace onto std::span under SDRPP_FTLC.
#pragma once

#include <span>
#include <utility>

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
