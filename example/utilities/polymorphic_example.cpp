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

// Demonstrates: Copy a subscription plan without losing its pricing rule
// Key APIs: std::polymorphic, std::in_place_type
// Requires: C++23 and injected or complete native std::polymorphic
// See also: docs/backports/value-ownership.md

#include <memory>
#include <utility>

#include "../example_support.hpp"

struct plan {
    int seats = 1;
    virtual int monthly_cost() const = 0;
    virtual ~plan() = default;
};

struct team_plan final : plan {
    int monthly_cost() const override { return 12 * seats; }
};

int main() {
    std::polymorphic<plan> current(std::in_place_type<team_plan>);
    auto quote = current;
    quote->seats = 3;

    // Both plans retain the derived pricing rule and own their seat counts.
    forge_example::require(current->monthly_cost() == 12);
    forge_example::require(quote->monthly_cost() == 36);
}
