/*
 * Copyright (c) Emmo "mo2000" Emminghaus, mo2000 at mo2000 dot de
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published
 * by the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

// decltype of C functions carries attributes such as nonnull that template arguments drop.
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wignored-attributes"
#endif

namespace wolng {

// Function pointer type without noexcept, so tests can assign lambdas (C libraries declare
// their functions noexcept in C++).
template <class F> struct plain_function;
template <class R, class... A> struct plain_function<R(A...)> {
    using type = R (*)(A...);
};
template <class R, class... A> struct plain_function<R(A...) noexcept> {
    using type = R (*)(A...);
};
template <class R, class... A> struct plain_function<R(A..., ...)> {
    using type = R (*)(A..., ...);
};
template <class R, class... A> struct plain_function<R(A..., ...) noexcept> {
    using type = R (*)(A..., ...);
};

} // namespace wolng

// Member of an API table: pointer to the system function of the same name.
#define WOLNG_API_FN(name) typename ::wolng::plain_function<decltype(::name)>::type name = &::name
