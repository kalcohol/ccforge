// MIT License
//
// Copyright (c) 2026 CC Forge Project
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

#pragma once

#include "../concepts.hpp"

// [exec.snd.general] Scope each answer to a possible completion. In
// particular, an inline completion describes the receiver's execution agent,
// not a request to reschedule on its start scheduler.
namespace std::execution::__forge_sites {

template<class Tag, class CS>
struct __has;
template<class Tag, class... Sigs>
struct __has<Tag, completion_signatures<Sigs...>> {
    template<class T, class... As>
    static consteval bool __match(T (*)(As...)) { return std::same_as<Tag, T>; }

    static constexpr bool value = (__match(static_cast<Sigs*>(nullptr)) || ...);
};

// Query the factory member directly. Its public alias would first consult
// these same attributes to select a transformation.
template<class Factory, class Tag, class Env>
concept __inline_channel =
    __forge_env_detail::__completion_tag<Tag> &&
    requires {
        requires __has<Tag, decltype(
            Factory::template get_completion_signatures<Factory, Env>())>::value;
    };

template<class Factory>
struct __inline_attrs {
    template<class Tag, class Env>
        requires __inline_channel<Factory, Tag, Env> &&
                 requires(Env&& e) { std::execution::get_scheduler(static_cast<Env&&>(e)); }
    constexpr decltype(auto) query(get_completion_scheduler_t<Tag>, Env&& e) const noexcept {
        return std::execution::get_scheduler(static_cast<Env&&>(e));
    }

    template<class Tag, class Env>
        requires __inline_channel<Factory, Tag, Env>
    constexpr auto query(get_completion_domain_t<Tag>, Env&& e) const noexcept
        -> decltype(std::execution::get_domain(static_cast<Env&&>(e))) {
        return std::execution::get_domain(static_cast<Env&&>(e));
    }
};
} // namespace std::execution::__forge_sites
