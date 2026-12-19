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

#include <forge/io/stream.hpp>

#include <array>
#include <cstddef>
#include <system_error>

namespace forge::recipes {

// A two-octet big-endian payload length, followed by exactly that many bytes.
// Return progress in the prefix and payload separately, including on failure.
// The caller supplies the entire payload budget and owns the storage.
// On oversize only the prefix has been consumed. Do not read a new frame
// until the caller has dealt with the unread payload.
template<forge::io::read_stream Input>
[[nodiscard]] auto read_frame16(Input& input, forge::io::mutable_buffer storage)
    -> forge::io::io_result<std::size_t, std::size_t> {
    using result = forge::io::io_result<std::size_t, std::size_t>;
    std::array<unsigned char, 2> prefix{};
    auto header = forge::io::read_exactly(input, {prefix.data(), prefix.size()});
    auto [error, count] = header;
    if (header.eof()) return result::end_of_file(count, 0);
    if (!header) return result::failure(error, count, 0);

    const std::size_t size = prefix[0] * 256u + prefix[1];
    if (size > storage.size()) {
        return result::failure(std::make_error_code(std::errc::message_size), count, 0);
    }

    auto body = forge::io::read_exactly(input, {storage.data(), size});
    auto [body_error, copied] = body;
    if (body.eof()) return result::end_of_file(count, copied);
    if (!body) return result::failure(body_error, count, copied);
    return result::success(count, copied);
}

// Validate the size before writing any bytes. A partial frame must not be
// retried from the beginning on the same stream.
template<forge::io::write_stream Output>
[[nodiscard]] auto write_frame16(Output& output, forge::io::const_buffer payload)
    -> forge::io::io_result<std::size_t, std::size_t> {
    using result = forge::io::io_result<std::size_t, std::size_t>;
    if (payload.size() > 0xffffu) {
        return result::failure(std::make_error_code(std::errc::message_size), 0, 0);
    }
    const std::array prefix{static_cast<unsigned char>(payload.size() >> 8),
                            static_cast<unsigned char>(payload.size() & 0xffu)};
    auto header = forge::io::write_all(output, {prefix.data(), prefix.size()});
    auto [error, count] = header;
    if (!header) return result::failure(error, count, 0);

    auto body = forge::io::write_all(output, payload);
    auto [body_error, written] = body;
    if (!body) return result::failure(body_error, count, written);
    return result::success(count, written);
}

} // namespace forge::recipes
