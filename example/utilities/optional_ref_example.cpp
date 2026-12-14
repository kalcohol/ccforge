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

// Demonstrates: Look up stock by name and edit it through an optional reference
// Key APIs: std::optional<T&>, std::nullopt
// Requires: C++23 and injected or complete native std::optional<T&>
// See also: docs/backports/inplace-vector.md

#include <optional>
#include <span>
#include <string_view>

#include "../example_support.hpp"

struct item {
    std::string_view name;
    int stock;
};

std::optional<int&> find_stock(std::span<item> inventory, std::string_view name) {
    for (auto& entry : inventory) {
        if (entry.name == name) return entry.stock;
    }
    return std::nullopt;
}

int main() {
    item inventory[]{{"pen", 5}, {"pad", 2}};
    auto stock = find_stock(inventory, "pen");
    forge_example::require(stock);
    --*stock;

    // Assignment rebinds the reference. The previous item keeps its stock.
    stock = find_stock(inventory, "pad");
    forge_example::require(stock);
    *stock += 3;

    forge_example::require(inventory[0].stock == 4 && inventory[1].stock == 5);
    forge_example::require(!find_stock(inventory, "clip"));
}
