#pragma once

#include <concepts>
#include <ranges>
#include <utility>

namespace size_adl {

struct token {};

// A type associated with this namespace can have an integer-valued ADL
// size even if its member returns a noninteger.
template<class T> requires requires(T& t) { t.size(); }
int size(T&);

struct sample {
    token size() const;
};

static_assert(std::same_as<decltype(std::ranges::size(std::declval<sample&>())), int>);

} // namespace size_adl
