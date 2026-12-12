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

// Included after the scheduler and its attributes are complete.
namespace std::execution::__forge_env_detail {
// [exec.run.loop.types] specifies both unary queries. With an environment
// only a cancellable operation can finish stopped, and none can send error.
template<class... Envs>
struct __completion_query_allowed<run_loop::scheduler, set_error_t, Envs...> : std::false_type {};

template<class Env, class... Rest>
struct __completion_query_allowed<run_loop::scheduler, set_stopped_t, Env, Rest...>
    : std::bool_constant<!std::unstoppable_token<std::stop_token_of_t<Env>>> {};

template<class Tag, class... Envs>
struct __completion_query_allowed<__forge_run_loop::__env, Tag, Envs...>
    : __completion_query_allowed<run_loop::scheduler, Tag, Envs...> {};
} // namespace std::execution::__forge_env_detail
