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

// Demonstrates: linalg level3
// Key APIs: std::mdspan, std::linalg::matrix_product
// Requires: LINALG: injected backport or complete native; mdspan ; C++23
// See also: docs/backports/linalg.md

#include <version>
#if defined(__cpp_lib_mdspan)
#include <linalg>
#include <mdspan>
#endif
#include "../example_support.hpp"
int main() {
#if defined(__cpp_lib_mdspan)
    int a[] = {2, 1, 0, 0, 1, 3, 4, 0, 1}, b[] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, c[9]{};
    std::mdspan A(a, std::extents<int, 3, 3>{});
    std::mdspan B(b, std::extents<int, 3, 3>{});
    std::mdspan C(c, std::extents<int, 3, 3>{});

    std::linalg::matrix_product(A, B, C);

    for (int i = 0; i < 9; ++i) {
        forge_example::require(c[i] == a[i]);
    }
#endif
    return 0;
}
