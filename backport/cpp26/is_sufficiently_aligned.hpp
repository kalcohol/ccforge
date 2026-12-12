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

#ifndef FORGE_BACKPORT_IS_SUFFICIENTLY_ALIGNED_HPP_INCLUDED
#define FORGE_BACKPORT_IS_SUFFICIENTLY_ALIGNED_HPP_INCLUDED

// Included by <memory> after the host has supplied std::align.
namespace std {

template<size_t Alignment, class T>
[[nodiscard]] inline bool is_sufficiently_aligned(T* ptr) {
    static_assert(Alignment != 0 && (Alignment & (Alignment - 1)) == 0,
                  "Alignment must be a power of two");
    // One byte of storage leaves no room to adjust the address. std::align
    // examines the pointer only, never the object (including a cv-qualified T).
    void* address = const_cast<void*>(static_cast<const volatile void*>(ptr));
    size_t space = 1;
    return std::align(Alignment, 1, address, space) != nullptr;
}

} // namespace std

#define __cpp_lib_is_sufficiently_aligned 202411L

#endif
