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

// Demonstrates: combine two lookups that can each return different value tuples
// Key APIs: std::execution::when_all_with_variant, std::execution::let_error
// Requires: SENDERS, C++23
// See also: docs/backports/execution.md

#include <execution>
#include "../example_support.hpp"

#include <exception>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>

namespace {
namespace ex = std::execution;

struct directory {
    std::map<int, std::string> cache;
    std::map<int, std::pair<std::string, unsigned>> records;
};

// The directory stays alive and unchanged while its cached views are in use.
auto lookup(const directory& source, int key) {
    return ex::just(key)
        | ex::then([&source](int id) {
              return std::string_view{source.cache.at(id)};
          })
        | ex::let_error([&source, key](const std::exception_ptr& error) {
              try {
                  std::rethrow_exception(error);
              } catch (const std::out_of_range&) {
                  // A cache miss loads an owned value and its revision.
                  // Missing records and other errors reach the caller.
                  const auto& [text, revision] = source.records.at(key);
                  return ex::just(text, revision);
              }
          });
}

using hit = std::tuple<std::string_view>;
using loaded = std::tuple<std::string, unsigned>;

auto lookup_pair(const directory& names, const directory& cities, int key) {
    // One variant per input, in argument order. No scheduler is needed here.
    return std::this_thread::sync_wait(ex::when_all_with_variant(
        lookup(names, key), lookup(cities, key)));
}
} // namespace

int main() {
    using forge_example::require;
    const directory names{{{1, "Ana"}, {3, "Chen"}}, {{2, {"Ben", 7}}}};
    const directory cities{{{2, "Lima"}}, {{1, {"Oslo", 4}}}};

    auto first = lookup_pair(names, cities, 1);
    require(first);
    const auto& [name, city] = *first;
    require(std::get<hit>(name) == hit{"Ana"});
    require(std::get<loaded>(city) == loaded{"Oslo", 4});

    auto second = lookup_pair(names, cities, 2);
    require(second);
    const auto& [other_name, other_city] = *second;
    require(std::get<loaded>(other_name) == loaded{"Ben", 7});
    require(std::get<hit>(other_city) == hit{"Lima"});

    try {
        (void)lookup_pair(names, cities, 3);
        require(false, "missing city should reach the caller");
    } catch (const std::out_of_range&) {
        // No city in either location.
    }
}
