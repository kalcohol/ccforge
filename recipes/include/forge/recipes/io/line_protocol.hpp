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
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace forge::recipes {

// One LF-delimited record, with LF included in the wire limit. Preserve all
// bytes on error or EOF for diagnostics. An oversized record is not skipped.
template<forge::io::read_stream Input>
[[nodiscard]] auto read_line(Input& input, std::size_t max_bytes)
    -> forge::io::io_result<std::string> {
    using result = forge::io::io_result<std::string>;
    std::string line;
    auto read = forge::io::read_until(input, line, '\n', max_bytes);
    if (read.eof()) return result::end_of_file(std::move(line));
    if (!read) return result::failure(read.error(), std::move(line));

    line.pop_back(); // read_until succeeds only after appending the delimiter.
    return result::success(std::move(line));
}

// Both streams are borrowed only for each call. Reject embedded LF before
// writing anything. The returned byte count includes the LF if transferred.
template<forge::io::write_stream Output>
[[nodiscard]] auto write_line(Output& output, std::string_view line)
    -> forge::io::io_result<std::size_t> {
    if (line.contains('\n')) {
        return forge::io::io_result<std::size_t>::failure(
            std::make_error_code(std::errc::invalid_argument), 0);
    }
    std::string record{line};
    record.push_back('\n');
    return forge::io::write_all(
        output, forge::io::const_buffer{record.data(), record.size()});
}

} // namespace forge::recipes
