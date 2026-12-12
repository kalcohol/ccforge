// MIT License
//
// Copyright (c) 2026 Forge Project
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#ifndef FORGE_BACKPORT_ALIGNED_ACCESSOR_HPP_INCLUDED
#define FORGE_BACKPORT_ALIGNED_ACCESSOR_HPP_INCLUDED

#include <memory>
#include <type_traits>

namespace std {

template<class ElementType, size_t ByteAlignment>
struct aligned_accessor {
    static_assert(is_object_v<ElementType> && !is_array_v<ElementType> &&
                  !is_abstract_v<ElementType>);
    static_assert(ByteAlignment != 0 && (ByteAlignment & (ByteAlignment - 1)) == 0,
                  "ByteAlignment must be a power of two");
    static_assert(ByteAlignment >= alignof(ElementType),
                  "ByteAlignment must respect the element alignment");

    // An arbitrary offset need not preserve the base pointer's alignment.
    using offset_policy = default_accessor<ElementType>;
    using element_type = ElementType;
    using reference = ElementType&;
    using data_handle_type = ElementType*;
    static constexpr size_t byte_alignment = ByteAlignment;

    constexpr aligned_accessor() noexcept = default;

    template<class OtherElementType, size_t OtherByteAlignment>
        requires (is_convertible_v<OtherElementType(*)[], element_type(*)[]> &&
                  OtherByteAlignment >= byte_alignment)
    constexpr aligned_accessor(aligned_accessor<OtherElementType, OtherByteAlignment>) noexcept {}

    template<class OtherElementType>
        requires is_convertible_v<OtherElementType(*)[], element_type(*)[]>
    constexpr explicit aligned_accessor(default_accessor<OtherElementType>) noexcept {}

    template<class OtherElementType>
        requires is_convertible_v<element_type(*)[], OtherElementType(*)[]>
    constexpr operator default_accessor<OtherElementType>() const noexcept {
        return {};
    }

    constexpr reference access(data_handle_type p, size_t i) const noexcept {
        return std::assume_aligned<byte_alignment>(p)[i];
    }

    constexpr typename offset_policy::data_handle_type
    offset(data_handle_type p, size_t i) const noexcept {
        return std::assume_aligned<byte_alignment>(p) + i;
    }
};

} // namespace std

#define __cpp_lib_aligned_accessor 202411L

#endif
