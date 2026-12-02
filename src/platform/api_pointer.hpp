// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// decltype of C functions carries attributes such as nonnull that template arguments drop.
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wignored-attributes"
#endif

namespace wolng {

// Function pointer type without noexcept, so tests can assign lambdas (C libraries declare
// their functions noexcept in C++).
template <class F>
struct plain_function;
template <class R, class... A>
struct plain_function<R(A...)> {
    using type = R (*)(A...);
};
template <class R, class... A>
struct plain_function<R(A...) noexcept> {
    using type = R (*)(A...);
};
template <class R, class... A>
struct plain_function<R(A..., ...)> {
    using type = R (*)(A..., ...);
};
template <class R, class... A>
struct plain_function<R(A..., ...) noexcept> {
    using type = R (*)(A..., ...);
};

} // namespace wolng

// Member of an API table: pointer to the system function of the same name.
#define WOLNG_API_FN(name) typename ::wolng::plain_function<decltype(::name)>::type name = &::name
