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

#include <cstddef>
#include <system_error>

namespace forge::recipes {

// Borrow both the stream and exclusive scratch space. Pass this reader by
// reference between parsers so the unread suffix stays with the stream.
template<forge::io::read_stream Input>
class read_ahead {
    using result = forge::io::io_result<std::size_t>;

public:
    read_ahead(Input& input, forge::io::mutable_buffer window) noexcept
        : input_(input), window_(window) {}

    read_ahead(const read_ahead&) = delete;
    read_ahead& operator=(const read_ahead&) = delete;

    [[nodiscard]] auto buffered() const noexcept -> std::size_t {
        return forge::io::get<1>(batch_) - offset_;
    }

    // The destination must not overlap the window.
    [[nodiscard]] auto read_some(forge::io::mutable_buffer output) -> result {
        if (output.empty()) return result::success(0);
        if (buffered() == 0) {
            if (output.size() >= window_.size()) {
                return input_.read_some(forge::io::mutable_buffer{output});
            }
            auto next = input_.read_some(forge::io::mutable_buffer{window_});
            const auto size = forge::io::get<1>(next);
            if (size == 0) return next;
            if (size > window_.size()) {
                return result::failure(std::make_error_code(std::errc::io_error), 0);
            }
            batch_ = next;
            offset_ = 0;
        }

        const auto copied = forge::io::buffer_copy(
            output, forge::io::const_buffer{window_.data() + offset_, buffered()});
        offset_ += copied;
        // A partial transfer reports its terminal status with its last byte.
        if (buffered() == 0) {
            if (batch_.eof()) return result::end_of_file(copied);
            if (!batch_) return result::failure(batch_.error(), copied);
        }
        return result::success(copied);
    }

private:
    Input& input_;
    forge::io::mutable_buffer window_;
    result batch_ = result::success(0);
    std::size_t offset_ = 0;
};

} // namespace forge::recipes
