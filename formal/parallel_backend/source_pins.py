"""Fail-closed lexical regression pins for the I1b source shape."""
import re
import sys
from pathlib import Path


COUNTS = {
    # A. Pre-registered pins
    'try_query': 1, 'stop_requested': 1, 'fetch_sub': 1, '__credits_': 3,
    'compare_exchange_weak': 0, 'compare_exchange_strong': 4, '__phase_.store': 2,
    '__phase_.load': 1, 'notify_one': 0, 'operator new': 1, '__detach(': 2, '__launch(': 2,
    # B. Owner additions
    '__stopped_': 3, 'if (__retire<_Policy>())': 1, 'memory_order_release': 2, '__allocate_slots(': 2,
    # C. Additional forms
    'memory_order_relaxed': 4, 'notify_all': 3, 'yield': 0, '(void)': 0,
    'fetch_sub(1, std::memory_order_acq_rel)': 1,
    # D. Wait primitives and loops
    '.wait(': 2, 'wait_for': 0, 'wait_until': 0, 'sleep_': 0, '.join(': 0, '.lock(': 0,
    'try_lock': 0, 'try_to_lock': 0, 'unique_lock': 2, 'lock_guard': 0, 'scoped_lock': 0,
    '.unlock(': 2, 'condition_variable': 2, 'std::mutex': 1, '__mtx_': 3, '__cv_': 3,
    'semaphore': 0, 'latch': 0, 'barrier': 0, 'future': 0, 'promise': 0, 'atomic_flag': 0,
    'chrono': 0, 'while (': 3, 'for (': 4, 'do {': 0, 'goto': 0, '__on_publish(': 2,
    '__before_phase_wait(': 2,
    # E. Worker entry
    '.load(': 4, '->load(': 0, 'memory_order_acquire': 7, 'std::atomic<': 4,
    'static_cast<void>': 0, '__phase_': 19, '__phase_.': 7, '__worker_main': 2,
    '__engine': 2, '__run(': 2, 'std::thread(': 1,
}
LINES = (
    'if (__retire<_Policy>()) {',
    '__cv_.wait(__lk);',
    '__phase_.wait(__phase_t::__attempting, std::memory_order_acquire);',
    '__policy_.__on_publish();',
    '__core.__cv_.notify_all();',
    '__publish(*__core_, __first, __last);',
    'static void __worker_main(__pool_type& __core, std::size_t __slot) noexcept { __core.__run(__slot); }',
    '[[noreturn]] void __run(std::size_t __index) noexcept {',
    '::new (__where.__storage_) std::thread(__entry, std::ref(__pool), __index);',
    'struct __core {',
    'std::mutex __mtx_;',
    'typename _Policy::__condition __cv_;',
    '__queue __queue_;',
    'const bool __won = __cursor_.compare_exchange_strong(__b, __n_, std::memory_order_acq_rel, std::memory_order_acquire);',
    'const std::size_t __e = __b + (std::min)(__chunk_, __n_ - __b);',
    'const bool __won = __cursor_.compare_exchange_strong(__b, __e, std::memory_order_acq_rel, std::memory_order_acquire);',
    '__items_->execute(__b, __e);',
    'const auto __old = __credits_.fetch_sub(1, std::memory_order_acq_rel);',
    'return __old == 1;',
    'using __condition = std::condition_variable;',
)


def identifier_char(c):
    return c == '_' or c.isalnum()


def stripped(text):
    """Erase comments and literal contents without accepting ambiguous lexical forms."""
    # A splice may separate the backslash from the newline by any horizontal whitespace that GCC (space, tab, form
    # feed, vertical tab, NUL) or Clang (space, tab, form feed, vertical tab) accepts.
    if re.search(r'\\[ \t\f\v\x00]*[\r\n]', text):
        raise ValueError('line splice')
    out = []
    mode = ''
    escaped = False
    i = 0
    while i < len(text):
        c = text[i]
        pair = text[i:i + 2]
        if pair == '??':
            raise ValueError('ambiguous ?? sequence')
        if mode in ('"', "'"):
            if c in '\r\n':
                raise ValueError('physical newline in ordinary literal')
            if escaped:
                escaped = False
            elif c == '\\':
                escaped = True
            elif c == mode:
                mode = ''
        elif mode == '//':
            if c in '\r\n':
                out.append(c)
                mode = ''
        elif mode == '/*':
            if pair == '*/':
                mode = ''
                i += 1
        elif pair == '//':
            mode = pair
            i += 1
        elif pair == '/*':
            mode = pair
            out.append(' ')
            i += 1
        elif c in ('"', "'"):
            if c == "'" and i and identifier_char(text[i - 1]):
                raise ValueError('digit separator or prefixed character literal')
            if c == '"':
                j = i
                while j and identifier_char(text[j - 1]):
                    j -= 1
                if text[j:i] in ('R', 'LR', 'uR', 'UR', 'u8R'):
                    raise ValueError('raw string literal')
            mode = c
            out.append(c * 2)
        else:
            out.append(c)
        i += 1
    if mode and mode != '//':
        raise ValueError('unclosed comment' if mode == '/*' else 'unclosed literal')
    return ''.join(out)


def findings(text):
    code = stripped(text)
    lines = [line.strip() for line in code.splitlines()]
    issues = []
    for token, expected in COUNTS.items():
        actual = code.count(token)
        if actual != expected:
            issues.append('%s: expected %d, found %d' % (token, expected, actual))
    for line in LINES:
        actual = lines.count(line)
        if actual != 1:
            issues.append('line %s: expected 1, found %d' % (line, actual))
    return issues


def check(path):
    try:
        issues = findings(Path(path).read_text(encoding='utf-8'))
    except (ValueError, OSError) as exc:
        raise ValueError('source pins: %s' % exc) from exc
    if issues:
        raise ValueError('source pins: ' + '\n'.join(issues))


def self_test():
    assert len(COUNTS) == 61 and len(LINES) == len(set(LINES)) == 20
    assert stripped("""try_query/* notify_one */"stop_requested" '__credits_' // fetch_sub
.operator new""") == """try_query "" '' \n.operator new"""
    for bad in ('R"(a)"', 'u8R"(a)"', "1'000", '\\\n', '// \\ \n', '/* \\\t\r\n */',
                '// \\\f\n', 'x \\\v\r\n', '// \\\x00\n', '/* \\ \f\v\t\n */',
                '/* unclosed', '"unclosed', '// ??', "L'a'", '"a\nb"', "'a\rb'"):
        try:
            stripped(bad)
        except ValueError:
            continue
        raise AssertionError('source pins accepted %r' % bad)


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('usage: source_pins.py <file>')
    try:
        check(sys.argv[1])
    except ValueError as exc:
        raise SystemExit(str(exc))
    print('source pins: PASS (61 counts, 20 lines)')
