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

#if !defined(FORGE_HAS_FORGE_IO_BACKEND)
#error "forge::io::context requires FORGE_HAS_FORGE_IO_BACKEND"
#endif

#if defined(FORGE_HAS_FORGE_IO_LINUX_EPOLL_BACKEND)
#include "detail/linux_context.hpp"
#elif defined(FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND)
#include "detail/macos_kqueue_context.hpp"
#elif defined(FORGE_HAS_FORGE_IO_WINDOWS_IOCP_BACKEND)
#include "detail/windows_iocp_context.hpp"
#else
#error "forge::io::context has no selected backend"
#endif
