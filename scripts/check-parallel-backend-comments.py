#!/usr/bin/env python3
"""Prove a narrow comment-only change against a qualified pool commit (Python 3.9+)."""
import argparse
import json
from pathlib import Path
import re
import runpy
import subprocess
import sys

REPLAY = runpy.run_path(str(Path(__file__).with_name("replay-parallel-backend-variants.py")))
ROOT = REPLAY["ROOT"]
SOURCE = REPLAY["SOURCE"]
VARIANTS = REPLAY["VARIANTS"].relative_to(ROOT).as_posix()
LOCK = "formal/parallel_backend/source.lock"
MIRROR = VARIANTS + "/input/default_pool.orig.cpp"
MANIFEST = VARIANTS + "/manifest.json"
require = REPLAY["require"]
sha = REPLAY["sha"]
apply_diff = REPLAY["apply_diff"]
HUNK = REPLAY["HUNK"]

# This is intentionally a subset of C++ source. Keep spelling, whitespace
# between tokens, directive boundaries and all literal bytes. A block comment
# contributes a space. A line comment never consumes its terminating newline.
DIRECTIVE = re.compile(rb"#(?:include <[a-zA-Z0-9_]+>|if defined\(FORGE_EXECUTION_BACKPORT_ACTIVE\)|endif)")
LITERAL = re.compile(rb'''"(?:[^"\\\n]|\\[^\n])*"|'(?:[^'\\\n]|\\[^\n])*' '''.rstrip())


def spelling(data):
    data.decode("utf-8")
    require(data.endswith(b"\n") and not re.search(rb"[\x00-\x08\x0b-\x1f\x7f]", data),
            "need LF-terminated lines without control bytes")
    require(not re.search(rb"\\[ \t]*\n|\?\?[=/()'<!>-]", data), "line splice or trigraph")
    out = bytearray()
    i = 0
    while i < len(data):
        if data.startswith(b"//", i):
            i = data.index(b"\n", i)
        elif data.startswith(b"/*", i):
            j = data.find(b"*/", i + 2)
            require(j >= 0, "unclosed comment")
            out.append(32)  # Newlines inside a comment do not terminate directives.
            i = j + 2
        elif data[i] in b"'\"":
            if i and data[i] == 34:
                require(data[i - 1] != ord("R"), "raw string")
            if i and data[i] == 39:
                require(not data[i - 1:i].isalnum(), "digit separator or prefixed character")
            literal = LITERAL.match(data, i)
            require(literal, "unsupported literal")
            out.extend(literal[0])
            i = literal.end()
        else:
            require(data[i] < 128 and data[i] != 92, "non-ASCII code or escape outside literal")
            out.append(data[i])
            i += 1
    lines = []
    for raw in bytes(out).split(b"\n"):
        line = raw.rstrip(b" \t")
        if not line:
            continue
        if b"#" in line:
            require(DIRECTIVE.fullmatch(line), "unsupported directive")
        require(not re.search(rb"%:|__LINE__|__builtin_LINE|source_location", line),
                "line-sensitive or unsupported spelling")
        lines.append(line)
    return lines


def prove(old, new):
    require(spelling(old) == spelling(new), "non-comment spelling changed")


class MissingContext(ValueError):
    pass


def shifted(patch, old, new):
    """Keep entire hunk bodies. Move a hunk only to an unambiguous exact match."""
    before = apply_diff(old, patch)
    lines = REPLAY["lf_lines"](patch)
    source = REPLAY["lf_lines"](new)
    offsets = [k for k, line in enumerate(lines) if HUNK.fullmatch(line)]
    for k, end in zip(offsets, offsets[1:] + [len(lines)]):
        m = HUNK.fullmatch(lines[k])
        a, ac, b, bc = (int(x) if x is not None else 1 for x in m.groups())
        body = [s[1:] for s in lines[k+1:end] if s[:1] in (b" ", b"-")]
        require(len(body) == ac and ac and bc, "unsupported hunk form")
        matches = [j for j in range(len(source)) if source[j:j+ac] == body]
        if not matches:
            raise MissingContext("no exact context")
        require(len(matches) == 1, "ambiguous exact context")
        delta = matches[0] + 1 - a
        for group, pos in ((3, b), (1, a)):
            line = lines[k]
            lines[k] = line[:m.start(group)] + str(pos + delta).encode() + line[m.end(group):]
    result = b"".join(lines)
    prove(before, apply_diff(new, result))
    return result


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT)


def checked_patch(patch, old, new, rebase):
    try:
        result = shifted(patch, old, new)
    except MissingContext:
        require(rebase is not None, "missing context, rebase and name with --rebased")
        prove(apply_diff(old, patch), apply_diff(new, rebase))
        return rebase
    require(rebase is None, "unnecessary manual rebase")
    return result


def check(base, sync, rebased):
    rev = git("rev-parse", "--verify", "--end-of-options", base + "^{commit}").decode().strip()

    def previous(path):
        return git("show", rev + ":" + path)

    old = previous(SOURCE)
    new = (ROOT / SOURCE).read_bytes()
    require(sha(old) == json.loads(previous(LOCK))["source_digest"], "base source lock mismatch")
    manifest = json.loads(previous(MANIFEST))
    require(manifest["schema"] == 1 and manifest["source"] == SOURCE, "unexpected manifest")
    require(previous(MIRROR) == old and manifest["original_sha256"] == sha(old), "base V00 mismatch")
    prove(old, new)
    paths = {name: VARIANTS + "/" + name + ".patch" for name in manifest["variants"] if name != "V00"}
    require(paths and set(paths.values()) ==
            {p.relative_to(ROOT).as_posix() for p in (ROOT / VARIANTS).glob("*.patch")},
            "patch set differs")
    require(set(rebased) <= paths.keys() and len(rebased) == len(set(rebased)),
            "unknown or repeated --rebased variant")
    changed = set(git("diff", "--no-renames", "--name-only", "-z", rev, "--").decode().split("\0"))
    changed.update(git("ls-files", "--others", "--exclude-standard", "-z").decode().split("\0"))
    require(changed <= {"", SOURCE, MIRROR, MANIFEST, *paths.values()}, "unrelated changes in tree")
    expected = {MIRROR: new}
    hashes = {"V00": sha(new)}
    failures = []
    for name, path in sorted(paths.items()):
        patch = previous(path)
        require(sha(apply_diff(old, patch)) == manifest["variants"][name], name + ": base mismatch")
        try:
            manual = (ROOT / path).read_bytes() if name in rebased else None
            expected[path] = checked_patch(patch, old, new, manual)
            hashes[name] = sha(apply_diff(new, expected[path]))
        except ValueError as exc:
            failures.append(f"{name}: {exc}")
    require(not failures, "variant proof failed: " + ", ".join(failures))
    require(manifest["variants"]["V00"] == sha(old), "base hash mismatch")
    manifest.update(original_sha256=sha(new), variants=hashes)
    expected[MANIFEST] = (json.dumps(manifest, indent=2) + "\n").encode()
    pending = {}
    for path, data in expected.items():
        dest = ROOT / path
        require(not dest.is_symlink(), "unexpected symlink")
        current = dest.read_bytes()
        if current != data:
            require(sync and current == previous(path), path + ": not synchronized or edited separately")
            pending[dest] = data
    for dest, data in pending.items():
        REPLAY["write_atomic"](dest, data, 0o644)
    if rebased:
        print("Required replay with V00 on all ten configurations: --variants", *sorted(rebased))
    print(f"{rev}: spelling verified for V00 and {len(paths)} variants, {len(pending)} files synchronized")


def self_test():
    def reject(fn, *args):
        try:
            fn(*args)
        except ValueError:
            return
        raise AssertionError("negative control passed")

    program = b'#include <thread>\nint a; // original\nchar c = \'/\';\n"//\\"/*";\n'
    prove(program, b"// title\n" + program.replace(b"original", b"new").replace(b"int ", b"int/**/"))
    prove(b"int a;\n", b"/*a\n*/\nint a;\n")
    for old, new in ((b"a;", b"b;"), (b"thread", b"atomic"), (b"//\\\"", b"/*\\\""),
                     (b"'/'", b"'x'"), (b"int ", b"int"), (b"#include", b"#define")):
        reject(prove, program, program.replace(old, new))
    reject(prove, b"#include <mutex>\n#include <new>\n",
           b"#include <mutex>/*\n*/#include <new>\n")
    prove(b"#include <mutex>\n", b"/*multi\nline*/\n#include <mutex>\n")
    reject(prove, b"x + +y;\n", b"x ++y;\n")
    reject(prove, b"x/**/y;\n", b"xy;\n")
    for data in (b"//x\\ \nx;\n", b"//x??/\nx;\n", b'R"(x)"\n', b"/*\n",
                 b"#include <a//b>\n", b"%:line 1\n", b"__LINE__\n", b"1'000\n"):
        reject(spelling, data)
    src = SOURCE.encode()
    diff = b"--- a/" + src + b"\n+++ b/" + src + b"\n@@ -1 +1 @@\n-x;\n+y;\n"
    require(shifted(diff, b"x;\n", b"// title\nx;\n") ==
            diff.replace(b"-1 +1", b"-2 +2"), "wrong offset")
    reject(shifted, diff, b"x;\n", b"x;\nx;\n")
    reject(shifted, diff, b"x;\n", b"x; // context\n")
    change = b"x; // context\n"
    replacement = diff.replace(b"-x;\n", b"-" + change)
    require(checked_patch(diff, b"x;\n", change, replacement) == replacement, "manual rebase")
    reject(checked_patch, diff, b"x;\n", change, None)
    reject(checked_patch, diff, b"x;\n", change, replacement.replace(b"+y", b"+z"))
    reject(checked_patch, diff, b"x;\n", b"x;\n", diff)
    reject(checked_patch, diff, b"x;\n", b"x;\nx;\n", diff)
    print("parallel backend comment checks passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--base", help="qualified Git commit before the comment edit")
    action.add_argument("--self-test", action="store_true")
    parser.add_argument("--sync-variants", action="store_true",
                        help="update V00, exact offsets and hashes after proof, before lock refresh")
    parser.add_argument("--rebased", action="append", default=[], metavar="ID",
                        help="check a manually rebased patch, requiring targeted replay (repeatable)")
    args = parser.parse_args()
    try:
        if args.self_test:
            require(not args.sync_variants and not args.rebased, "variant options require --base")
            self_test()
        else:
            check(args.base, args.sync_variants, args.rebased)
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(f"comment shortcut unavailable: {error}")
