#!/usr/bin/env bash
#
# audit-docs-and-examples.sh — lightweight documentation/example consistency
# checks.
#
# This script is intentionally small and local. It does not prove API
# correctness; it catches stale documentation references, leaked private paths,
# and example registration drift before those issues reach reviews.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO_ROOT}"

failures=0
mkdir -p "${REPO_ROOT}/build/review"
audit_tmp="$(mktemp -d "${REPO_ROOT}/build/review/doc-audit.XXXXXX")"
# Keep audit scratch output for inspection; no source-tree cleanup is needed.

log() {
    printf '[doc-audit] %s\n' "$*"
}

fail() {
    printf '[doc-audit] ERROR: %s\n' "$*" >&2
    failures=$((failures + 1))
}

check_no_private_paths() {
    log "check private host/path leaks"
    if rg -n 'px13|D:\\Program|/data/projects|/home/|C:\\Users' \
        docs formal README* scripts test \
        --glob '!scripts/audit-docs-and-examples.sh' \
        >"${audit_tmp}/private-paths"; then
        cat "${audit_tmp}/private-paths" >&2
        fail "private host/path pattern found in committed docs/scripts/tests"
    fi
}

check_example_refs_exist() {
    log "check documented example references exist"
    local refs
    refs="${audit_tmp}/example-refs"
    rg --no-filename -o 'example/[A-Za-z0-9_./+-]+\.(cpp|cc|cxx)' docs README*.md >"${refs}" || true
    while IFS= read -r ref; do
        [[ -z "${ref}" ]] && continue
        if [[ ! -f "${ref}" ]]; then
            fail "documented example does not exist: ${ref}"
        fi
    done < <(sort -u "${refs}")
}

check_all_examples_are_indexed() {
    log "check every example is indexed"
    local refs all_examples
    refs="${audit_tmp}/indexed-example-refs"
    all_examples="${audit_tmp}/all-indexed-examples"

    rg --no-filename -o 'example/[A-Za-z0-9_./+-]+\.(cpp|cc|cxx)' docs/examples.md |
        sort -u >"${refs}" || true
    rg --files example -g '*.cpp' -g '*.cc' -g '*.cxx' | sort -u >"${all_examples}"

    while IFS= read -r src; do
        [[ -z "${src}" ]] && continue
        if ! grep -qxF "${src}" "${refs}"; then
            fail "example is not indexed in documentation: ${src}"
        fi
    done <"${all_examples}"

}

check_forge_header_refs_exist() {
    log "check documented Forge header references"
    local headers
    headers="${audit_tmp}/forge-header-refs"
    rg --no-filename -o '<forge/[A-Za-z0-9_./+-]+\.hpp>' \
        docs README*.md example recipes |
        tr -d '<>' | sort -u >"${headers}" || true

    while IFS= read -r header; do
        [[ -z "${header}" ]] && continue
        local root=include
        if [[ "${header}" == forge/recipes/* ]]; then root=recipes/include; fi
        if [[ ! -f "${root}/${header}" ]]; then
            fail "documented Forge header does not exist: <${header}>"
        fi
    done <"${headers}"
}

check_example_cmake_sources() {
    log "check example CMake registrations"
    local registered all_examples
    registered="${audit_tmp}/registered-examples"
    all_examples="${audit_tmp}/all-examples"

    # Each registration spells out its source, including its subdirectory.
    sed -n -E \
        -e 's/.*forge_add_(standard_)?example\((([A-Z_]+) )?[^ ]* ([^ )]*\.(cpp|cc|cxx)).*/\4/p' \
        -e 's/.*forge_add_threaded_example\(([^ )]*\.(cpp|cc|cxx)).*/\1/p' \
        example/CMakeLists.txt >"${registered}"
    sed -n 's/.*PRIVATE \([^ )]*\.cc\).*/\1/p' example/CMakeLists.txt >>"${registered}"
    sort -u "${registered}" -o "${registered}"
    rg --files example -g '*.cpp' -g '*.cc' -g '*.cxx' | sed 's|^example/||' |
        sort -u >"${all_examples}"

    while IFS= read -r src; do
        [[ -z "${src}" ]] && continue
        if [[ ! -f "example/${src}" ]]; then
            fail "example/CMakeLists.txt registers missing source: ${src}"
        fi
    done <"${registered}"

    while IFS= read -r src; do
        [[ -z "${src}" ]] && continue
        if ! grep -qxF "${src}" "${registered}"; then
            fail "example source is not registered in example/CMakeLists.txt: ${src}"
        fi
    done <"${all_examples}"

}

check_stale_execution_names() {
    log "check stale std::execution extension names"
    if rg -n 'std::execution::(ensure_started|start_detached)' \
        docs README*.md >"${audit_tmp}/stale-execution-names"; then
        if rg -v 'Removed non-WD extension name|No longer exposed' \
            "${audit_tmp}/stale-execution-names" |
            rg -v '非 WD|已移除|不再.*暴露' >&2; then
            fail "stale std::execution extension reference found"
        fi
    fi
}

check_split_uses_standard_execution() {
    log "check that Forge split uses the public execution API"
    local header="include/forge/split.hpp"
    if [[ ! -f "${header}" ]]; then
        fail "Forge split header is missing: ${header}"
        return
    fi
    # Reject the declarations themselves so qualified aliases and unqualified
    # imports cannot hide a backport member from the direct-name checks.
    local trivia='(\s|//[^\n]*\n|/\*([^*]|\*+[^*/])*\*+/)'
    if rg -n -U \
        -e '\b(execution|this_thread|std)\s*::\s*__|\b__forge_[[:alnum:]_]*|\b(__empty_env|__concat_unique_cs_t|__single_value_tuple_t|__split)\b|backport/|detail/value_result\.hpp' \
        -e "\bnamespace${trivia}+\w+${trivia}*=${trivia}*(::${trivia}*)?std\b" \
        -e "\busing${trivia}+namespace${trivia}*(::${trivia}*)?std${trivia}*(;|::${trivia}*(execution|this_thread)\b)" \
        "${header}" >"${audit_tmp}/split-execution-internals"; then
        cat "${audit_tmp}/split-execution-internals" >&2
        fail "Forge split must use the public execution API"
    fi
}

check_portable_sync_wait_spelling() {
    log "check portable sync_wait spelling"
    : >"${audit_tmp}/sync-wait-spelling"
    rg -n '[A-Za-z_][A-Za-z0-9_:]*::sync_wait(_with_variant)?' \
        docs README*.md example >>"${audit_tmp}/sync-wait-spelling" || true
    # forge::sync_wait aliases std::this_thread::sync_wait.
    if rg -v '(std::this_thread|\bforge)::sync_wait(_with_variant)?' \
        "${audit_tmp}/sync-wait-spelling" \
        >"${audit_tmp}/nonportable-sync-wait"; then
        cat "${audit_tmp}/nonportable-sync-wait" >&2
        fail "public docs/examples must use std::this_thread::sync_wait"
    fi
}

check_readme_parity() {
    log "check multilingual README structure"

    local readmes=(README.md README.zh-CN.md README.ja.md)
    local reference_features reference_fences reference_links current
    reference_features="${audit_tmp}/readme-features"
    reference_fences="${audit_tmp}/readme-fences"
    reference_links="${audit_tmp}/readme-links"
    current="${audit_tmp}/readme-current"

    if ! rg '^\| `[^`]+`' "${readmes[0]}" >"${current}"; then
        fail "${readmes[0]}: feature table is missing"
    fi
    sed -E 's/^\| (`[^`]+`).*/\1/' "${current}" >"${reference_features}"
    if ! rg '^```' "${readmes[0]}" >"${reference_fences}"; then
        fail "${readmes[0]}: fenced code blocks are missing"
    fi
    { rg --no-filename -o '\]\([^)]*\)' "${readmes[0]}" || true; } |
        sed -E 's/^\]\((.*)\)$/\1/' |
        { grep -Ev '^README(\.zh-CN|\.ja)?\.md$' || true; } |
        sort -u >"${reference_links}"

    for readme in "${readmes[@]:1}"; do
        if ! rg '^\| `[^`]+`' "${readme}" >"${current}.raw"; then
            fail "${readme}: feature table is missing"
        fi
        sed -E 's/^\| (`[^`]+`).*/\1/' "${current}.raw" >"${current}"
        if ! cmp -s "${reference_features}" "${current}"; then
            fail "${readme}: feature table keys differ from README.md"
        fi

        if ! rg '^```' "${readme}" >"${current}"; then
            fail "${readme}: fenced code blocks are missing"
        fi
        if ! cmp -s "${reference_fences}" "${current}"; then
            fail "${readme}: fenced code block structure differs from README.md"
        fi

        { rg --no-filename -o '\]\([^)]*\)' "${readme}" || true; } |
            sed -E 's/^\]\((.*)\)$/\1/' |
            { grep -Ev '^README(\.zh-CN|\.ja)?\.md$' || true; } |
            sort -u >"${current}"
        if ! cmp -s "${reference_links}" "${current}"; then
            fail "${readme}: local documentation links differ from README.md"
        fi
    done

    local marker
    for marker in \
            'C++23' \
            'CMake 3.20' \
            'find_package(CCForge CONFIG REQUIRED)' \
            'forge::forge' \
            'forge::std' \
            'include(/path/to/ccforge/forge.cmake)' \
            'add_subdirectory(ccforge)' \
            'GoogleTest' \
            '3rdparty/googletest' \
            'scripts/verify-native.sh' \
            'scripts/verify-install-package.sh'; do
        for readme in "${readmes[@]}"; do
            if ! grep -qF "${marker}" "${readme}"; then
                fail "${readme}: missing shared README marker: ${marker}"
            fi
        done
    done

}

check_test_switch_docs() {
    log "check documented test switches"

    local declared documented
    declared="${audit_tmp}/declared-test-options"
    documented="${audit_tmp}/documented-test-options"

    sed -n 's/^option(\(FORGE_TEST_ENABLE_[A-Z_]*\).*/\1/p' \
        test/CMakeLists.txt | sort -u >"${declared}"
    { rg --no-filename -o 'FORGE_TEST_ENABLE_[A-Z_]*[A-Z]' docs/testing.md docs/install-options.md || true; } |
        sort -u >"${documented}"

    if ! cmp -s "${declared}" "${documented}"; then
        diff -u "${declared}" "${documented}" >&2 || true
        fail "docs/testing.md test switches differ from test/CMakeLists.txt"
    fi

}

check_feature_gate_docs() {
    log "check documented Forge feature gates"

    local declared documented
    declared="${audit_tmp}/declared-feature-options"
    documented="${audit_tmp}/documented-feature-options"

    sed -n -E \
        's/^(option|_forge_define_tristate_option)\((FORGE_ENABLE_(EXTENSIONS|FORGE_[A-Z_]+)).*/\2/p' \
        forge.cmake cmake/ForgeExtensions.cmake | sort -u >"${declared}"
    { rg --no-filename -o 'FORGE_ENABLE_(EXTENSIONS|FORGE_[A-Z_]+)' docs/testing.md docs/install-options.md || true; } |
        sort -u >"${documented}"

    if ! cmp -s "${declared}" "${documented}"; then
        diff -u "${declared}" "${documented}" >&2 || true
        fail "documented Forge feature gates differ from forge.cmake and ForgeExtensions.cmake"
    fi

}


check_governance_guards() {
    log "check governance guards and positive/negative self-tests"
    if ! python3 - <<'PYGUARDS'
from pathlib import Path
import re
import subprocess
import posixpath
import fnmatch
import tempfile

errors = []
def require(ok, message):
    if not ok: errors.append(message)
def force_ok(flag, native, page):
    return flag in native and flag in page
def macro_ok(macro, page):
    return macro in page
def macro_page(macro):
    if macro in {'__cpp_lib_senders', '__cpp_lib_task', '__cpp_lib_parallel_scheduler'}:
        return 'SENDERS'
    if macro in {'__cpp_lib_indirect', '__cpp_lib_polymorphic'}:
        return 'MEMORY'
    if macro == '__cpp_lib_saturation_arithmetic':
        return 'SATURATION_ARITHMETIC'
    if macro == '__cpp_lib_function_ref':
        return 'FUNCTION_REF'
    if macro == '__cpp_lib_ranges_concat':
        return 'RANGES_CONCAT'
    if macro == '__cpp_lib_ranges_as_input':
        return 'RANGES_AS_INPUT'
    if macro == '__cpp_lib_ranges_indices':
        return 'RANGES_INDICES'
    if macro == '__cpp_lib_ranges_cache_latest':
        return 'RANGES_CACHE_LATEST'
    if macro == '__cpp_lib_inplace_vector':
        return 'INPLACE_VECTOR'
    if macro in {'__cpp_lib_aligned_accessor', '__cpp_lib_is_sufficiently_aligned'}:
        return 'MDSPAN_ALIGNMENT'
    if macro == '__cpp_lib_linalg':
        return 'LINALG'
    return 'SIMD' if 'simd' in macro else 'CONSTANT_WRAPPER' if 'constant_wrapper' in macro else 'SUBMDSPAN' if 'submdspan' in macro else 'HIVE'
def example_ok(name, page):
    return bool(re.search(r'\]\([^)]*example/' + re.escape(name) + r'\)', page))
def repository_inventory():
    return set(subprocess.check_output(['git', 'ls-files', '--cached', '--others', '--exclude-standard', '-z']).decode().split('\0')) - {''}
inventory = repository_inventory()
tracked_roots = {x.split('/')[0] for x in subprocess.check_output(['git', 'ls-files', '-z']).decode().split('\0') if '/' in x}
# This text guard checks links and inline paths rooted in tracked top-level
# directories, regardless of suffix. Unknown roots and prose outside backticks
# can escape it; URLs, system paths, headers and inline build outputs are exempt.
# Inventory includes untracked nonignored files so staging does not affect results.
fences = re.compile(r'^[ \t]*(`{3,}|~{3,})[ \t]*([^\n]*)\n(.*?)^[ \t]*\1[ \t]*$', re.M | re.S)

def markdown_links(text):
    # In a C++ example, a lambda capture and its parameters look like a link.
    prose = fences.sub(lambda m: '\n' * m[0].count('\n'), text)
    for link in re.finditer(r'\[[^\]]+\]\(([^)]+)\)', prose):
        yield prose.count('\n', 0, link.start()) + 1, link[1]

def path_ok(text, tracked=None, page='docs/guide.md'):
    tracked = inventory if tracked is None else tracked
    if re.search(r'build/review/|/data/|/home/|\.agents/|\.codex/', text):
        return False
    def source_ok(ref):
        ref = ref.split('#')[0]
        if ref.startswith('/tmp/'): return False
        if not ref or re.match(r'\w+://|mailto:', ref): return True
        candidates = {posixpath.normpath(ref), posixpath.normpath(posixpath.join(posixpath.dirname(page), ref))}
        if ref.startswith('forge/'): candidates.add('include/' + ref)
        return any(c in tracked or any(x.startswith(c.rstrip('/') + '/') or fnmatch.fnmatchcase(x, c) for x in tracked) for c in candidates)
    for _, ref in markdown_links(text):
        if not source_ok(ref): return False
    roots = tracked_roots if tracked is inventory else {x.split('/')[0] for x in tracked if '/' in x}
    for match in re.finditer(r'(?<!`)`([^`\n]+)`(?!`)', text):
        span = match[1]
        if '/tmp/' in span: return False
        if span.startswith('<') and span.endswith('>'): continue
        prefix = text[text.rfind('\n', 0, match.start()) + 1:match.start()]
        if re.search(r'(?:不会添加|没有)\s*$', prefix): continue
        for ref in re.findall(r'(?<![\w:])/?(?:[.\w*+-]+/)+[\w.*+/-]+', span):
            # Unknown roots may be C++ expressions or API name pairs.
            if '://' in span or ref.startswith(('/usr/', '/etc/', '/dev/')): continue
            if ref.split('/')[0] not in roots | {'build'}: continue
            if ref.startswith('build/'): continue
            if not source_ok(ref): return False
    return True
def status_ok(text, status):
    lines = [line for line in text.splitlines() if line.startswith('> 状态：')]
    if len(lines) != 1:
        return False
    if status == 'superseded':
        # The usual path check also verifies that the replacement exists.
        return lines[0].startswith('> 状态：superseded。') and any(
            ref.split('#')[0].endswith('.md') for _, ref in markdown_links(lines[0]))
    return status in ('active', 'done') and lines[0] == '> 状态：' + status
# A draft closure takes three arguments and a direct call takes four.
# Recognize common sender factories in three-argument calls. The guard cannot
# infer the type of an arbitrary first argument or parse template arguments.
def spelling_ok(text):
    # The character literal must start at a token boundary to leave digit separators alone.
    comments_and_literals = (
        r'//[^\n]*|/\*.*?\*/'
        r'|R"(?P<delimiter>[^ ()\\\t\v\f\r\n]{0,16})\(.*?\)(?P=delimiter)"'
        r'|"(?:\\.|[^"\\])*"'
        r"|(?<![\w'])(?:u8|[uUL])?'(?:\\.|[^'\\])*'"
    )
    clean = re.sub(comments_and_literals, lambda m: re.sub(r'[^\n]', ' ', m[0]), text, flags=re.S)
    if re.search(r'(?:std::execution|ex)::(?:empty_env|make_env|make_prop)\b', clean): return False
    for call in re.finditer(r'(?:ex|std::execution)::bulk\s*\(', clean):
        args, start, stack = [], call.end(), []
        top_level_angles = False
        for i in range(start, len(clean)):
            ch = clean[i]
            if ch in '([{': stack.append(ch)
            elif ch in ')]}':
                if not stack:
                    args.append(clean[start:i]); break
                stack.pop()
            elif ch == ',' and not stack:
                args.append(clean[start:i]); start = i + 1
            elif ch in '<>' and not stack and clean[i - 1:i + 1] != '->':
                top_level_angles = True
        else:
            continue
        # A template comma can only lower the actual arity, so two is invalid.
        if len(args) == 2: return False
        if top_level_angles: continue
        if len(args) == 3 and re.match(
                r'\s*(?:ex|std::execution)::(?:just(?:_error|_stopped)?|schedule)\s*\(', args[0]):
            return False
    return True
def markdown_spelling_ok(text):
    for fence in fences.finditer(text):
        if fence[2].strip() in {'cpp', 'c++', 'cc', 'cxx'} and not spelling_ok(fence[3]):
            return False

    # Skip the old-spelling column of the migration tables only.
    lines = []
    migration = False
    for line in fences.sub('\n', text).splitlines():
        row = line.lstrip()
        if row.startswith('|'):
            cells = re.split(r'(?<!\\)\|', row[1:], maxsplit=1)
            if len(cells) == 2:
                if cells[0].strip() in {'旧用法', '旧写法', '移除的形式'}:
                    migration = True
                if migration:
                    line = cells[1]
        else:
            migration = False
        lines.append(line)
    inline_code = re.finditer(r'(?<![\\`])(`+)(?!`)(.+?)(?<!`)\1(?!`)', '\n'.join(lines), re.S)
    return all(spelling_ok(span[2]) for span in inline_code)
def header_ok(text):
    return all(re.search(r'^// '+key+r': .+', text, re.M) for key in ['Demonstrates','Key APIs','Requires','See also'])

require(list(markdown_links("~~~cpp\n[&x](auto a) {}\n~~~\n[real](doc.md)")) == [(4, 'doc.md')],
        'Markdown link next to fenced lambda')
# Each predicate gets one passing and one rejecting fixture.
pairs = [
 ('force', force_ok('FORCE', 'FORCE', 'FORCE'), force_ok('FORCE', 'FORCE', '')),
 ('macro', macro_ok('__cpp_lib_x', '__cpp_lib_x = 1'), macro_ok('__cpp_lib_x', '')),
 ('examples', example_ok('demo.cc', '[demo](../../example/demo.cc)'), example_ok('demo.cc', '')),
 ('paths', path_ok('[guide](testing.md)', {'docs/testing.md'}), path_ok('`build/review/log`', set())),
 ('status', status_ok('> 状态：done','done'), status_ok('> 状态：active','done')),
 ('unique status', status_ok('> 状态：active','active'),
                   status_ok('> 状态：active\n> 状态：done','active')),
 ('replacement', status_ok('> 状态：superseded。见[用法](guide.md)。','superseded'),
                 status_ok('> 状态：superseded。无。','superseded')),
 ('spellings', spelling_ok('ex::bulk(ex::seq, 5, fn);'), spelling_ok('ex::bulk(5, fn);')),
 ('links', list(markdown_links('[demo](demo.cc)')) == [(1, 'demo.cc')],
           list(markdown_links('```cpp\n[&x](int n) {}\n```'))),
 ('headers', header_ok('// Demonstrates: demo\n// Key APIs: api\n// Requires: C++23\n// See also: docs/x.md'), header_ok('// Demonstrates: demo')),
]
for name, positive, negative in pairs:
    require(positive and not negative, name + ': self-test failed')
    print('[doc-audit] self-test ' + name + ': positive PASS, negative PASS')

for macro in ['__cpp_lib_senders', '__cpp_lib_task', '__cpp_lib_parallel_scheduler']:
    execution_only = {'SENDERS': macro, 'HIVE': ''}
    hive_only = {'SENDERS': '', 'HIVE': macro}
    require(macro_ok(macro, execution_only[macro_page(macro)]), macro + ': execution-page positive fixture')
    require(not macro_ok(macro, hive_only[macro_page(macro)]), macro + ': hive-page negative fixture')
print('[doc-audit] self-test execution macro routing: positive PASS, negative PASS')

require(path_ok('[model](stop_token/README.md)', {'formal/stop_token/README.md'}, page='formal/README.md'), 'formal path positive fixture')
require(not path_ok('[model](missing/README.md)', {'formal/stop_token/README.md'}, page='formal/README.md'), 'formal path negative fixture')

# Additional regression fixtures cover generated outputs versus private files,
# both bulk overloads, multiline arguments and the removed fallback.
for text, expected in [
    ('`build/llvm/example/demo`', True),
    ('`build/review/log.txt`', False),
    ('`scripts/untracked.md`', False),
    ('`scripts/untracked.unusual-suffix`', False),
    ('[private](../notes/untracked.md)', False),
    ('`scripts/verify-native.sh`', True),
    ('[output](../build/llvm/log.txt)', False),
]:
    require(path_ok(text, {'scripts/verify-native.sh'}) == expected, 'path regression: ' + text)
for text, expected in [
    ('ex::bulk(sender, ex::par, 5, fn)', True),
    ('ex::bulk(policy, 5, fn)', True),
    ('ex::bulk(sender, policy, 5, fn)', True),
    ('ex::bulk(make_policy<A, B>(), 5, fn)', True),
    ('ex::bulk(sender, make_policy<A, B>(), 5, fn)', True),
    ('ex::bulk(ex::just(1), 5, fn)', False),
    ('ex::bulk(ex::just(make_value<A, B>()), 5, fn)', False),
    ('ex::bulk(ex::schedule(sch), 5, fn)', False),
    ('ex::bulk(ex::schedule(sch), state->count, fn)', False),
    ('ex::bulk(shape, fn)', False),
    ('ex::bulk(shape, [](int i) { return i < limit; })', False),
    ('ex::bulk(ex::seq, shape, [](int i) { return i > limit; })', True),
    ("ex::bulk(ex::seq, count(')'), fn)", True),
    ('ex::bulk(\n ex::seq,\n 5, fn)', True),
    ('std::execution::bulk(\n ex::just(1),\n std::execution::par,\n 5, fn)', True),
    ('std::execution::bulk(ex::schedule(sch), std::execution::par, 5, fn)', True),
    ('forge::bulk(shape, fn)', True),
    ('forge::bulk(ex::just(1), shape, fn)', True),
    ('#if FORGE_HAS_NATIVE_EXECUTION_POLICIES\nex::bulk(ex::seq, 5, fn);\n#else\nex::bulk(5, fn);\n#endif', False),
]:
    require(spelling_ok(text) == expected, 'bulk regression: ' + text)
old_bulk = '`std::execution::bulk(shape, fn)`'
forge_bulk = '`forge::bulk(shape, fn)`'
migration_table = '| 旧用法 | 迁移后的用法 |\n| --- | --- |\n'
for text, expected in [
    ('Use ' + old_bulk + '.', False),
    ('Use `ex::bulk(ex::seq, shape, fn)` or ' + forge_bulk + '.', True),
    ('```cpp\nstd::execution::bulk(shape, fn);\n```', False),
    (migration_table + f'| {old_bulk} | {forge_bulk} |', True),
    (migration_table + f'| {old_bulk} | {old_bulk} |', False),
    (f'| 示例 |\n| --- |\n| {old_bulk} |', False),
    (migration_table + f'| {old_bulk} | {forge_bulk} |\n\nUse {old_bulk}.', False),
]:
    require(markdown_spelling_ok(text) == expected, 'Markdown bulk regression: ' + text)
print('[doc-audit] path and bulk regression fixtures checked')

# Simulate ls-files output before staging: a new nonignored file is usable.
from unittest.mock import patch
with patch('subprocess.check_output', return_value=b'docs/tracked.md\0docs/new.odd\0') as listing:
    unstaged = repository_inventory()
    listing.assert_called_once_with(['git', 'ls-files', '--cached', '--others', '--exclude-standard', '-z'])
    require(path_ok('[new](new.odd)', unstaged), 'untracked nonignored inventory fixture failed')
    require(not path_ok('[ignored](ignored.odd)', unstaged), 'ignored inventory fixture failed')
print('[doc-audit] unstaged inventory fixture: PASS')

# Execute the actual startup block against a checkout with no build directory.
startup = Path('scripts/audit-docs-and-examples.sh').read_text().split('failures=0\n', 1)[1].split('\nlog() {', 1)[0]
with tempfile.TemporaryDirectory(dir='build/review') as fresh:
    result = subprocess.run(['bash', '-c', 'set -eu\nREPO_ROOT="$1"\n' + startup, 'audit-startup', str(Path(fresh).resolve())], capture_output=True, text=True)
    require(result.returncode == 0 and bool(list(Path(fresh).glob('build/review/doc-audit.*'))), 'fresh-checkout startup failed: ' + result.stderr)
print('[doc-audit] fresh-checkout startup: PASS')

pages = {k: Path('docs/backports/'+v+'.md').read_text() for k,v in {
 'SIMD':'simd','SENDERS':'execution','CONSTANT_WRAPPER':'mdspan','MDSPAN_ALIGNMENT':'mdspan',
 'MDSPAN_PADDED_LAYOUTS':'mdspan','SUBMDSPAN':'mdspan','LINALG':'linalg','HIVE':'hive',
 'SATURATION_ARITHMETIC':'saturation-arithmetic',
 'RANGES_CONCAT':'concat',
 'RANGES_AS_INPUT':'as-input',
 'RANGES_INDICES':'indices',
 'RANGES_CACHE_LATEST':'cache-latest',
 'INPLACE_VECTOR':'inplace-vector','OPTIONAL_REF':'inplace-vector',
 'INDIRECT':'value-ownership','POLYMORPHIC':'value-ownership',
 'MEMORY':'value-ownership','FUNCTION_REF':'function-ref'}.items()}
native = Path('docs/native-handoff.md').read_text()
for suffix in re.findall(r'option\(FORGE_FORCE_(\w+)_BACKPORT', Path('cmake/ForgeBackportProbes.cmake').read_text()):
    flag='FORGE_FORCE_'+suffix+'_BACKPORT'
    require(force_ok(flag,native,pages.get(suffix,'')), flag+': missing documentation')
for p in Path('backport').rglob('*'):
    if not p.is_file(): continue
    for macro in re.findall(r'^\s*#\s*define\s+(__cpp_lib_\w+)', p.read_text(), re.M):
        require(macro_ok(macro, pages[macro_page(macro)]), str(p)+': '+macro+' missing')
# Example ownership comes from the public standard-example registrations.
cmake=Path('example/CMakeLists.txt').read_text()
for suffix, target, src in re.findall(r'forge_add_standard_example\((\w+) (\w+) ([\w./]+)', cmake):
    require(example_ok(src,pages[suffix]), src+': missing backport-page link')
for p in list(Path('docs').rglob('*.md')) + list(Path('formal').rglob('*.md')) + list(Path('recipes').rglob('*.md')):
    require(path_ok(p.read_text(), page=str(p)), str(p)+': private/untracked path')
index=Path('docs/roadmap/README.md').read_text()
for p in Path('docs/roadmap').glob('*.md'):
    if p.name=='README.md':
        require(status_ok(p.read_text(),'active'),str(p)+': missing index status')
        continue
    row=re.search(r'\]\('+re.escape(p.name)+r'\) \| [^|]+ \| (\w+) \|',index)
    require(bool(row) and status_ok(p.read_text(),row[1]),str(p)+': status/index mismatch')
for p in Path('example').rglob('*'):
    if p.suffix not in {'.cpp','.cc','.cxx'}: continue
    require(spelling_ok(p.read_text()),str(p)+': nonportable env/bulk')
    require(header_ok(p.read_text()),str(p)+': missing purpose header')
for p in list(Path('docs').rglob('*.md')) + list(Path('recipes').rglob('*.md')) + list(Path('.').glob('README*.md')):
    require(markdown_spelling_ok(p.read_text()), str(p)+': nonportable env/bulk in Markdown code')
# Use the same link extraction for inventory and on-disk checks.
files = [Path('ROADMAP.md'), Path('containers/README.md'), *Path('.').glob('README*.md')]
for root in ('docs', 'formal', 'recipes', 'test'):
    files.extend(Path(root).rglob('*.md'))
    files.extend(Path(root).rglob('*.txt'))
for p in files:
    for line, target in markdown_links(p.read_text()):
        target = target.split('#')[0]
        if not target or re.match(r'\w+://|mailto:', target): continue
        resolved = Path(target[1:]) if target.startswith('/') else p.parent / target
        require(resolved.exists(), f'{p}:{line}: broken link {target}')
if errors:
    for e in errors: print('[doc-audit] ERROR: '+e)
    raise SystemExit(1)
PYGUARDS
    then
        fail "governance guards failed"
    fi
}

check_formal_sources() {
    log "check formal source locks (fail-closed discovery)"
    if ! python3 -B formal/engine/discover.py --self-test; then
        fail "formal model discovery self-test failed"
        return
    fi
    local models
    if ! models="$(python3 -B formal/engine/discover.py)"; then
        fail "formal model discovery failed"
        return
    fi
    while IFS= read -r checker; do
        if ! python3 -B "${checker}" --check-source; then
            fail "${checker}: source lock failed"
        fi
    done <<<"${models}"
}

check_no_private_paths
check_formal_sources
if ! python3 -I -B scripts/test_replay_witness.py; then
    fail "parallel backend witness replay self-test failed"
fi
check_example_refs_exist
check_all_examples_are_indexed
check_forge_header_refs_exist
check_example_cmake_sources
check_stale_execution_names
check_split_uses_standard_execution
check_portable_sync_wait_spelling
check_readme_parity
check_test_switch_docs
check_feature_gate_docs
check_governance_guards
if ! python3 -B test/execution/parallel_backend_review_checks.py; then
    fail "I1a source and documentation guards failed"
fi

if ! python3 -I -B scripts/check-parallel-backend-comments.py --self-test; then
    fail "parallel backend comment checker self-test failed"
fi

# Keep an explicit list so a missing evidence tool fails the audit.
for tool in evidence-generate evidence-quotes evidence-registry evidence-budget; do
    if ! python3 -I -B "scripts/${tool}.py" --self-test; then
        fail "scripts/${tool}.py: self-test failed"
    elif ! python3 -I -B "scripts/${tool}.py" check --root . --strict; then
        fail "scripts/${tool}.py: check failed"
    fi
done

if [[ "${failures}" -ne 0 ]]; then
    fail "${failures} audit check(s) failed"
    exit 1
fi

log "audit passed"
