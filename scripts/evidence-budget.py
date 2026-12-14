#!/usr/bin/env python3
"""Read-only phase-1 evidence audit."""

import sys

sys.dont_write_bytecode = True

import argparse
import json
import re
import tempfile
import bisect
import difflib
import io
import os
import posixpath
import subprocess
import unicodedata
from collections import defaultdict
from contextlib import contextmanager, redirect_stderr, redirect_stdout
from collections import Counter
from dataclasses import dataclass
from pathlib import Path, PurePosixPath
from unittest.mock import patch


SEP = " \t\n\v\f\r"
WORD = re.compile(r"[^ \t\n\v\f\r]+")
EDGE = "()[]{},.;:!?\"'*_`\u2018\u2019\u201c\u201d"
CLAIM = re.compile(r"\[claim:([A-Z]{2,4}-[0-9]{4})\]")
SIGNED = re.compile(r"\[signed:([A-Z][A-Za-z0-9]*(?:-[A-Za-z0-9]+)*:[0-9]+(?:-[0-9]+)?(?:#[a-z0-9]+)?)\]")
PREFIX = re.compile(r"[ >]*")
LIST = re.compile(r"(?:[-*+]|[0-9]+[.)]) +")
HEADING = re.compile(r"#{1,6} ")
FENCE = re.compile(r"`{3,}|~{3,}")
MARKER = re.compile(r"<!-- gen:(begin|end) ([a-z][a-z0-9-]*) -->")
INLINE_MARKER = re.compile(r"<!--g:([a-z][a-z0-9-]*)-->|<!--/g-->")
QUOTE_MARK = re.compile("[\u201c\u201d]")
SKIP_SEP = re.compile(r"[ \t\n\v\f\r]*")
PIPES = re.compile(r"(?<!\\)\|")
SEPARATOR_CELL = re.compile(r"[-: ]*")
TOOL = "evidence-budget"
CONFIG = "formal/evidence/parallel_backend/config.json"
EVIDENCE = ("claims", "excerpts", "templates", "extract")
LINE_RANGE = re.compile(r"([0-9]+)(?:-([0-9]+))?")
FOLD_QUOTES = str.maketrans("\u2018\u2019\u201c\u201d", "''\"\"")
LOCK_KEYS = ('  "assessment": ', '    "assessment": ')


class InputError(Exception):
    pass


def require(test, message):
    if not test:
        raise InputError(message)


def physical(text):
    lines = text.split("\n")
    if not lines[-1]:
        lines.pop()
    return [line[:-1] if line.endswith("\r") else line for line in lines]


def decode(data, label):
    try:
        return data.decode("utf-8")
    except UnicodeError:
        raise InputError("invalid UTF-8 in " + label) from None


def bad_constant(_):
    raise ValueError("not a JSON value")


def unique_members(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError("repeated JSON member")
        result[key] = value
    return result


def parse_json(text):
    return json.loads(text, object_pairs_hook=unique_members, parse_constant=bad_constant)


def json_data(text, label):
    try:
        return parse_json(text)
    except (ValueError, RecursionError):
        raise InputError("invalid JSON in " + label) from None


def read_bytes(path, label, absent=False):
    try:
        with open(path, "rb") as stream:
            return stream.read()
    except (FileNotFoundError, NotADirectoryError):
        if absent:
            return None
        raise InputError("missing file " + label) from None
    except (OSError, ValueError):
        raise InputError("cannot read " + label) from None


def strings(value):
    return isinstance(value, list) and all(isinstance(item, str) for item in value)


def entry_path(value):
    """ER-47 path identity is purely lexical and uses only slash as a separator."""
    if not isinstance(value, str) or not value or value.startswith("/"):
        return None
    path = posixpath.normpath(value)
    return None if path in (".", "..") or path.startswith("../") else path


def absolute_form(value):
    return tuple(part for part in os.path.abspath(value).split("/") if part)


def absolute_path(value):
    return Path("/" + "/".join(absolute_form(value)))


def check_excerpt_options(values):
    forms = [absolute_form(value) for value in values or ()]
    require(len(set(forms)) == len(forms), "repeated --excerpts option")


def span_lines(value):
    match = LINE_RANGE.fullmatch(value)
    if match:
        first = int(match[1])
        last = int(match[2]) if match[2] is not None else first
        if 1 <= first <= last:
            return first, last
    return None


def integer(value):
    return type(value) is int and value >= 0


def exact(obj, keys):
    return isinstance(obj, dict) and set(obj) == set(keys.split())


def literal_model(text):
    # str.replace makes one pass over literal markers, not format fields.
    return text.replace("{model}", "m")


def text_inputs(cfg):
    return {item["path"] for item in cfg["gated"]} | set(cfg["exempt"]) | {cfg["index"]["path"]}


def validate_config(cfg):
    def valid(test, key):
        require(test, "invalid config field " + key)

    def fields(obj, keys, key):
        valid(exact(obj, keys), key)
        return obj

    fields(cfg, "schema package gated exempt records evidence index budget limits patterns pointers quotation", "root")
    valid(type(cfg["schema"]) is int and cfg["schema"] == 1, "schema")
    valid(entry_path(cfg["package"]), "package")
    gated = cfg["gated"]
    valid(isinstance(gated, list), "gated")
    for entry in gated:
        fields(entry, "path role", "gated")
        valid(entry_path(entry["path"]) and entry["role"] in ("narrative", "procedure", "record", "lock"),
              "gated")
    valid(strings(cfg["exempt"]) and all(map(entry_path, cfg["exempt"])), "exempt")
    records = fields(cfg["records"], "lock results sensitivity", "records")
    valid(all(map(entry_path, records.values())), "records")
    evidence = fields(cfg["evidence"], "claims excerpts templates extract", "evidence")
    for key in ("claims", "templates", "extract"):
        valid(evidence[key] is None or entry_path(evidence[key]), "evidence." + key)
    excerpts = evidence["excerpts"]
    valid(excerpts is None or (strings(excerpts) and all(map(entry_path, excerpts))), "evidence.excerpts")
    index = fields(cfg["index"], "path link_suffix lock cell prefix", "index")
    valid(entry_path(index["path"]) and isinstance(index["lock"], str)
          and entry_path(literal_model(index["lock"])) and integer(index["cell"])
          and isinstance(index["prefix"], str) and isinstance(index["link_suffix"], str), "index")
    budget = fields(cfg["budget"],
                    "status package_max file_max count_markup count_registry count_templates net_basis", "budget")
    valid(budget["status"] in ("proposed", "confirmed") and budget["net_basis"] in ("all", "budget")
          and integer(budget["package_max"]) and isinstance(budget["file_max"], dict)
          and all(entry_path(k) and integer(v) for k, v in budget["file_max"].items())
          and all(type(budget["count_" + k]) is bool for k in ("markup", "registry", "templates")), "budget")
    limits = fields(cfg["limits"], "claim_max_words procedure_residual_max", "limits")
    valid(all(map(integer, limits.values())), "limits")
    pats = fields(cfg["patterns"], "quantifiers entities scope_window count_nouns count_window figure_nouns number_words",
                  "patterns")
    valid(all(strings(pats[k]) for k in ("quantifiers", "entities", "count_nouns", "figure_nouns"))
          and integer(pats["scope_window"]) and integer(pats["count_window"])
          and isinstance(pats["number_words"], dict) and all(map(integer, pats["number_words"].values())), "patterns")
    pointers = fields(cfg["pointers"], "repo_targets excerpt_authorities number_authorities", "pointers")
    valid(all(map(strings, pointers.values())), "pointers")
    quotation = fields(cfg["quotation"], "quotable rule_authorities", "quotation")
    quotable = fields(quotation["quotable"], "gated prompt", "quotation.quotable")
    authorities = fields(quotation["rule_authorities"], "procedure assertion", "quotation.rule_authorities")
    valid(all(map(strings, list(quotable.values()) + list(authorities.values()))), "quotation")
    def unique(paths, field):
        result = [entry_path(value) for value in paths]
        valid(len(set(result)) == len(result), field)
        return result

    gate_paths = unique((entry["path"] for entry in gated), "gated")
    exempt = unique(cfg["exempt"], "exempt")
    valid(not set(gate_paths).intersection(exempt), "gated/exempt")
    maxima = dict(zip(unique(budget["file_max"], "budget.file_max"), budget["file_max"].values()))
    normal_evidence = {key: entry_path(evidence[key]) for key in ("claims", "templates", "extract")}
    normal_evidence["excerpts"] = None if excerpts is None else unique(excerpts, "evidence.excerpts")
    evidence_paths = [path for name, path in normal_evidence.items() if name != "excerpts" and path is not None]
    evidence_paths.extend(normal_evidence["excerpts"] or ())
    valid(len(evidence_paths) == len(set(evidence_paths)), "evidence roles")
    valid(not set(evidence_paths).intersection(set(gate_paths) | set(exempt) | {entry_path(index["path"])}),
          "evidence/text overlap")
    return dict(cfg, package=entry_path(cfg["package"]),
                gated=[dict(entry, path=path) for entry, path in zip(gated, gate_paths)], exempt=exempt,
                records={key: entry_path(value) for key, value in records.items()},
                evidence=normal_evidence, index=dict(index, path=entry_path(index["path"]),
                                                    lock=entry_path(index["lock"])),
                budget=dict(budget, file_max=maxima))


@dataclass(frozen=True)
class File:
    path: object
    label: str
    key: object

    def read(self, absent=False):
        return read_bytes(self.path, self.label, absent)


def file_arg(root, value, option=False):
    if option:
        base = absolute_form(root)
        form = absolute_form(value)
        if len(form) <= len(base) or form[:len(base)] != base:
            return File(value, value.replace("\\", "/"), None)
        key = "/".join(form[len(base):])
    else:
        key = entry_path(value)
        require(key is not None, "invalid root-relative path")
    return File(root / key, key, key)


def config_file(root, args):
    return file_arg(root, CONFIG if args.config is None else args.config, args.config is not None)


def check_evidence_options(root, cfg, args):
    texts = text_inputs(cfg)
    for kind in EVIDENCE:
        values = getattr(args, kind)
        if values is not None:
            for value in values if kind == "excerpts" else (values,):
                require(file_arg(root, value, True).key not in texts,
                        "evidence option names a gated, exempt or index file")


def evidence_files(root, cfg, args, strict, note):
    result = {}
    for key in EVIDENCE:
        override = getattr(args, key)
        value = override if override is not None else cfg["evidence"][key]
        if value is None or value == []:
            require(not strict, "null evidence entry " + key)
            if note:
                note("empty evidence entry " + key)
            paths = []
        else:
            paths = value if key == "excerpts" else [value]
        result[key] = [file_arg(root, path, override is not None) for path in paths]
    forms = [absolute_form(file.path) for group in result.values() for file in group]
    require(len(forms) == len(set(forms)), "evidence entries name one file more than once")
    return result


def require_files(files):
    for group in files.values():
        for file in group:
            require(os.path.exists(file.path), "missing file " + file.label)
            require(os.path.isfile(file.path), "not a file " + file.label)


def data_entries(value, key, label):
    require(isinstance(value, dict) and isinstance(value.get(key), list)
            and all(isinstance(entry, dict) for entry in value[key]), "invalid " + key + " in " + label)
    return value[key]


def string_field(entry, key, label):
    value = entry.get(key)
    require(isinstance(value, str), "invalid " + key + " in " + label)
    return value


class EntryLocations:
    def __init__(self, text):
        self.lines = physical(text)
        self.ranks = Counter()
        self.matches = {}

    def line(self, value, key="id"):
        if value is None:
            return 1
        target = '"' + key + '": "' + value + '"'
        if target not in self.matches:
            self.matches[target] = [number for number, line in enumerate(self.lines, 1)
                                    for _ in range(line.count(target))]
        rank = self.ranks[target] if key == "id" else 0
        self.ranks[target] += 1
        lines = self.matches[target]
        return lines[rank] if rank < len(lines) else 1


def assessment_lines(text):
    lines = physical(text)
    return [next((n for n, line in enumerate(lines, 1) if line.startswith(key)), 1) for key in LOCK_KEYS]


def read_lock(text, label):
    data = json_data(text, label)
    require(isinstance(data, dict) and isinstance(data.get("last_full_qualification"), dict)
            and isinstance(data.get("assessment"), str)
            and isinstance(data["last_full_qualification"].get("assessment"), str)
            and text == json.dumps(data, indent=2, sort_keys=True) + "\n", "invalid lock format in " + label)
    return data, list(zip(assessment_lines(text), (data["assessment"], data["last_full_qualification"]["assessment"])))


def reduced(word):
    token = word.strip(EDGE)
    if token.endswith(("'s", "\u2019s")):
        token = token[:-2]
    return token.lower()


def normalized(text):
    lines = unicodedata.normalize("NFC", text).translate(FOLD_QUOTES).split("\n")
    text = "\n".join(lines[:1] + [PREFIX.sub("", line, count=1) for line in lines[1:]])
    return " ".join(WORD.findall(text.replace("\\|", "|")))


class JsonParagraph:
    """One paragraph, with each LEX-01 line mapped to the decoded string."""

    def __init__(self, text):
        self.lines = []
        offset = 0
        for raw in physical(text):
            self.lines.append((raw, offset, PREFIX.match(raw).end()))
            offset = text.find("\n", offset) + 1

    def quote_text(self):
        parts, offsets = [], []
        for line, base, prefix in self.lines:
            if prefix == len(line):
                continue
            if parts:
                offsets.append(base - 1)
            parts.append(line[prefix:])
            offsets.extend(range(base + prefix, base + len(line)))
        return "\n".join(parts), offsets


def original_spans(offsets, start, end):
    """Project a scanned span without including omitted prefix characters."""
    lo = previous = offsets[start]
    for i in range(start + 1, end):
        current = offsets[i]
        if current != previous + 1:
            yield lo, previous + 1
            lo = current
        previous = current
    yield lo, previous + 1


def quotation_spans(text):
    """Yield (start, end, id, inner text) using the QUO-01 recovery scan."""
    opening = None
    for mark in QUOTE_MARK.finditer(text):
        if mark[0] == "\u201c":
            if opening is None:
                opening = mark.start()
        elif opening is not None:
            token = SIGNED.match(text, SKIP_SEP.match(text, mark.end()).end())
            if token:
                yield opening, token.end(), token[1], text[opening + 1:mark.start()]
            opening = None


def signed_tokens(text, quotes):
    """A valid signed citation inside a formed quote's inner text is not a token."""
    current = iter(quotes)
    span = next(current, None)
    for token in SIGNED.finditer(text):
        while span and span[1] <= token.start():
            span = next(current, None)
        if not span or not span[0] < token.start() < span[0] + 1 + len(span[3]):
            yield token


def inline_pairs(markers):
    for opener, closer in zip(markers, markers[1:]):
        if opener[1] is not None and closer[1] is None:
            yield opener, closer


@dataclass
class Block:
    kind: str
    first: int
    last: int
    depth: int


class Markdown:
    """One physical line index; scopes retain offsets into LEX-01 text."""

    def __init__(self, text):
        self.lines = physical(text)
        self.prefixes = [PREFIX.match(line)[0] for line in self.lines]
        self.bodies = [line[len(prefix):] for line, prefix in zip(self.lines, self.prefixes)]
        self.starts = []
        offset = 0
        for line in self.lines:
            self.starts.append(offset)
            offset += len(line) + 1
        self.blocks = []
        self.markers = {}
        self.cells = {}
        self.raw_cells = {}
        self.unclosed_fence = None
        self._scan()

    def _scan(self):
        row = 0
        while row < len(self.lines):
            start = row
            body = self.bodies[row]
            depth = self.prefixes[row].count(">")
            fence = FENCE.match(body)
            marker = MARKER.fullmatch(body.rstrip(SEP))
            if fence:
                kind = "fence"
                row += 1
                while row < len(self.lines) and not self.bodies[row].startswith(fence[0]):
                    row += 1
                if row == len(self.lines):
                    self.unclosed_fence = start + 1
                else:
                    row += 1
            else:
                row += 1
                if marker:
                    kind = "marker"
                    self.markers[start] = marker.groups()
                elif HEADING.match(body):
                    kind = "heading"
                elif body.startswith("|"):
                    kind = self._table(start, body)
                elif not body:
                    kind = "blank"
                else:
                    kind = "list" if LIST.match(body) else "paragraph"
                    while row < len(self.lines) and self._continues(row, depth):
                        row += 1
            self.blocks.append(Block(kind, start, row, depth))

    def _continues(self, row, depth):
        body = self.bodies[row]
        return (self.prefixes[row].count(">") == depth and body and not body.startswith("|")
                and not (FENCE.match(body) or MARKER.fullmatch(body.rstrip(SEP)) or HEADING.match(body) or LIST.match(body)))

    def _table(self, row, body):
        end = len(body.rstrip(" "))
        closed = end > 1 and body[end - 1] == "|" and body[end - 2] != "\\"
        if closed:
            end -= 1
        start = 1
        cells, raw_cells = [], []
        prefix = len(self.prefixes[row])
        stops = [m.start() for m in PIPES.finditer(body, start, end)] + [end]
        for index, stop in enumerate(stops):
            segment = body[start:stop]
            lo = start + len(segment) - len(segment.lstrip(SEP))
            hi = max(lo, start + len(segment.rstrip(SEP)))
            cells.append((prefix + lo, prefix + hi))
            raw_end = len(body) if not closed and index == len(stops) - 1 else stop
            raw_cells.append((prefix + start, prefix + raw_end))
            start = stop + 1
        self.cells[row] = cells
        self.raw_cells[row] = raw_cells
        if all(SEPARATOR_CELL.fullmatch(self.lines[row][lo:hi]) for lo, hi in cells):
            if self.blocks and self.blocks[-1].kind == "body":
                self.blocks[-1].kind = "header"
            return "separator"
        return "body"

    def quote_scopes(self, block):
        if block.kind in ("fence", "marker", "blank"):
            return
        if block.kind in ("body", "header", "separator"):
            row = block.first
            for lo, hi in self.cells[row]:
                yield self.lines[row][lo:hi], list(range(self.starts[row] + lo, self.starts[row] + hi))
            return
        parts = []
        offsets = []
        for row in range(block.first, block.last):
            skip = len(self.prefixes[row])
            if row == block.first:
                leader = HEADING.match(self.bodies[row]) if block.kind == "heading" else LIST.match(self.bodies[row])
                if leader:
                    skip += leader.end()
            if parts:
                offsets.append(self.starts[row] - 1)
            parts.append(self.lines[row][skip:])
            offsets.extend(range(self.starts[row] + skip, self.starts[row] + len(self.lines[row])))
        yield "\n".join(parts), offsets


class Parser(argparse.ArgumentParser):
    def error(self, message):
        raise InputError(message)


def parser_for(tool, description, modes):
    parser = Parser(prog=tool, description=description, allow_abbrev=False)
    parser.add_argument("mode", choices=modes, nargs="?")
    parser.add_argument("--root", default=".", metavar="DIR", help="repository root (default: current directory)")
    parser.add_argument("--config", metavar="FILE", help="override the root's evidence configuration")
    parser.add_argument("--claims", metavar="FILE", help="override the claims registry")
    parser.add_argument("--excerpts", metavar="FILE", action="append", help="override excerpt files (repeatable)")
    parser.add_argument("--templates", metavar="FILE", help="override the template registry")
    parser.add_argument("--extract", metavar="FILE", help="override the run extract")
    parser.add_argument("--format", choices=("text", "json"), default="text", help="finding format (default: text)")
    parser.add_argument("--strict", action="store_true", help="reject null evidence entries")
    parser.add_argument("--self-test", action="store_true", help="run built-in conformance tests; takes no other arguments")
    return parser


def note(message):
    print("[" + TOOL + "] " + message, file=sys.stderr)


def one_line(text):
    return text.replace("\r", "\\r").replace("\n", "\\n")


class Findings:
    def __init__(self):
        self.items = []

    def add(self, rule, path, message, line=1, end_line=None, ident=None):
        self.items.append({
            "class": finding_class(rule), "end_line": line if end_line is None else end_line,
            "id": ident, "line": line, "message": message, "path": path, "rule": rule,
            "tool": TOOL, "unit": None,
        })

    def keys(self):
        return [(f["rule"], f["path"], f["line"], f["end_line"], f["id"]) for f in self.items]

    def emit(self, fmt):
        for finding in sorted(self.items, key=lambda f: (f["path"], f["line"], f["end_line"],
                                                        f["rule"], f["id"] or "", f["message"])):
            if fmt == "json":
                print(json.dumps(finding, sort_keys=True))
            else:
                print(one_line("{path}:{line}: {rule} {message}".format(**finding)))
        note(str(len(self.items)) + " finding(s)" if self.items else "clean")
        return int(bool(self.items))


def put(root, name, value):
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    if isinstance(value, bytes):
        path.write_bytes(value)
    else:
        text = value if isinstance(value, str) else json.dumps(value, indent=2) + "\n"
        path.write_bytes(text.encode("utf-8"))


def vector(number, *tests):
    assert all(tests), "VEC-" + str(number)
    VECTORS_PASSED.add(number)
    print("self-test VEC-" + str(number) + ": PASS")


FIXTURE_RUNS = {}
VECTOR_RUNS = Counter()
VECTORS_PASSED = set()


def cli_capture(argv, *, fixture=None, status=0, rule_ids=()):
    name = fixture or "mode-" + argv[0]
    marker = re.match(r"VEC-([0-9]+)(?: |$)", name)
    if marker:
        VECTOR_RUNS[int(marker[1])] += 1
    else:
        assert name not in FIXTURE_RUNS, ("fixture run twice", name)
        FIXTURE_RUNS[name] = (status, frozenset(rule_ids))
    out, err = io.StringIO(), io.StringIO()
    with redirect_stdout(out), redirect_stderr(err):
        code = main(argv)
    return code, out.getvalue(), err.getvalue()


def expected_bytes(expected):
    """Self-test oracle, built only from the fixture's nine stated values."""
    ordered = sorted(expected, key=lambda row: (row["path"], row["line"], row["end_line"],
                                                 row["rule"], row["id"] or "", row["message"]))
    return "".join(json.dumps(row, sort_keys=True) + "\n" for row in ordered).encode("ascii")


def compare_fixture(fixture, rules, code, stdout, expected_code, wanted):
    actual = stdout.encode("utf-8", errors="surrogatepass")
    if (code, actual) != (expected_code, wanted):
        raise AssertionError(f"{rules} fixture {fixture}: exit {code}, expected {expected_code}; "
                             f"stdout {actual!r}, expected {wanted!r}")


def check_cli(argv, expected=(), *, status=None, fixture=None, rules=None, stderr_contains=None):
    label = fixture or ("mode-" + argv[0])
    ids = rules or ", ".join(sorted({row["rule"] for row in expected})) or "CLI-04"
    try:
        expected_code = int(bool(expected)) if status is None else status
        code, raw, err = cli_capture(argv, fixture=label, status=expected_code,
                                     rule_ids=(row["rule"] for row in expected))
    except Exception as exc:
        raise AssertionError(f"{ids} fixture {label}: {type(exc).__name__}") from None
    compare_fixture(label, ids, code, raw, int(bool(expected)) if status is None else status, expected_bytes(expected))
    if stderr_contains is not None and stderr_contains not in err:
        raise AssertionError(f"{ids} fixture {label}: stderr lacks {stderr_contains!r}")


def check_report(argv, fixture, expected, select=None):
    try:
        code, output, _ = cli_capture(argv, fixture=fixture)
        if select is None:
            wanted = (json.dumps(expected, indent=2, sort_keys=True) + "\n").encode("ascii")
            compare_fixture(fixture, "BUD-08", code, output, 0, wanted)
        else:
            assert code == 0, f"exit {code}, expected 0"
            actual = select(json.loads(output))
            assert actual == expected, f"report value {actual!r}, expected {expected!r}"
    except Exception as exc:
        raise AssertionError(f"BUD-08 fixture {fixture}: {exc}") from None


# ER-48 inventory in rule-statement order. Independently ruled regressions
# of the same clause are listed alongside their primary alternative.
INVENTORY = [
    ("BUD-03", "whole: the budget total exceeds budget.package_max", "b001-bad", "b001-good"),
    ("BUD-04", "whole: hand count exceeds the file_max entry", "b002-bad", "b002-good"),
    ("BUD-04", "whole: the count exceeds the file_max entry (noncanonical path)", "b003-bad", "b003-good"),
    ("BUD-04", "whole: hand count exceeds the file_max entry (enumerator after separators)", "b006-bad", "b006-good"),
    ("BUD-04", "whole: hand count exceeds the file_max entry (enumerator in a table)", "b007-bad", "b007-good"),
    ("BUD-04", "or: hand count plus markup as switched exceeds the file_max entry", "b008-bad", "b008-good"),
    ("BUD-05", "value: .md file under PKG not gated, exempt, or a records path", "b010-bad", "b010-good"),
    ("BUD-05", "value: .txt file under PKG not gated, exempt, or a records path", "b011-bad", "b011-good"),
    ("BUD-05", "or: a gated file is missing", "b009-bad", "b009-good"),
    ("BUD-06", "or: region names a template id absent from the template file (inline)", "b012-bad", "b012-good"),
    ("BUD-06", "or: region names a template id absent from the template file (block)", "b013-bad", "b013-good"),
    ("BUD-06", "or: quotation names an id absent from the excerpt files", "b016-bad", "b016-good"),
    ("BUD-06", "or: signed token names an id absent from the excerpt files", "b014-bad", "b014-good"),
    ("BUD-06", "or: signed token names an id absent from the excerpt files (noncanonical path)", "b005-bad", "b005-good"),
    ("BUD-06", "place: the assessment of a gated lock", "b118-bad", "b118-good"),
    ("BUD-06", "or: with a null template entry every region is undiscounted", "b113-bad", "b113-good"),
    ("BUD-06", "or: without an excerpt file every signed id is unknown", "b114-bad", "b114-good"),
    ("BUD-22", "place: text file is gated Markdown", "b018-bad", "b018-good"),
    ("BUD-22", "place: text file is the index file", "b023-bad", "b023-good"),
    ("BUD-22", "place: text file is an exempt file", "b105-bad", "b105-good"),
    ("BUD-22", "or: replace covering base lines", "b018-bad", "b018-good"),
    ("BUD-22", "or: delete covering base lines", "b019-bad", "b019-good"),
    ("BUD-22", "or: insert after the kept base line", "b020-bad", "b020-good"),
    ("BUD-22", "or: changed region content is covered by a location naming its template", "b021-bad", "b021-good"),
    ("BUD-22", "or: changed region content is covered by allow_regeneration", "b022-bad", "b022-good"),
    ("BUD-22", "or: changed index cell needs a location naming the index template", "b023-bad", "b023-good"),
    ("BUD-22", "or: changed index cell is covered by allow_regeneration", "b106-bad", "b106-good"),
    ("BUD-22", "place: the lock", "b024-bad", "b024-good"),
    ("BUD-22", "or: changed assessment key (top)", "b024-bad", "b024-good"),
    ("BUD-22", "or: changed assessment key (nested)", "b025-bad", "b025-good"),
    ("BUD-22", "or: any other changed lock key", "b026-bad", "b026-good"),
    ("BUD-22", "or: any other changed lock key (last-full qualification)", "b027-bad", "b027-good"),
    ("BUD-22", "or: key is present at head only", "b119-bad", "b119-good"),
    ("BUD-22", "or: key is present at base only", "b120-bad", "b120-good"),
    ("BUD-22", "or: key is present at both sides with unequal values", "b121-bad", "b121-good"),
    ("BUD-22", "value: a list is one lock key value", "b121-bad", "b121-good"),
    ("BUD-22", "value: an empty object is one lock key value", "b122-bad", "b122-good"),
    ("BUD-22", "place: claims.json", "b028-bad", "b028-good"),
    ("BUD-22", "place: a claim entry in the entry list", "b028-bad", "b028-good"),
    ("BUD-22", "place: templates.json", "b029-bad", "b029-good"),
    ("BUD-22", "place: a template entry in the entry list", "b029-bad", "b029-good"),
    ("BUD-22", "place: excerpt files", "b030-bad", "b030-good"),
    ("BUD-22", "or: an added evidence entry is not named", "b028-bad", "b028-good"),
    ("BUD-22", "or: a removed evidence entry is not named", "b029-bad", "b029-good"),
    ("BUD-22", "or: a changed evidence entry is not named", "b030-bad", "b030-good"),
    ("BUD-22", "place: entries of the excerpt file named by document id", "b030-bad", "b030-good"),
    ("BUD-22", "place: entries of the excerpt file named by excerpt id", "b031-bad", "b031-good"),
    ("BUD-22", "place: entries of the excerpt file named by term", "b032-bad", "b032-good"),
    ("BUD-22", "or: a change outside the entry lists is never covered", "b033-bad", "b033-good"),
    ("BUD-22", "place: run-extract.json", "b034-bad", "b034-good"),
    ("BUD-22", "place: any other path", "b035-bad", "b035-good"),
    ("BUD-22", "place: any other path (paired external-config counterpart)", "b091-bad", "b091-good"),
    ("BUD-23", "clause: (a) the net total at head exceeds the net total at base", "b036-bad", "b036-good"),
    ("BUD-23", "clause: (b) an exempt file has more words at head than at base", "b037-bad", "b037-good"),
    ("BUD-24", "whole: the number of active claims at head exceeds the number at base", "b038-bad", "b038-good"),
    ("BUD-25", "or: reordered hand-written words are not a subsequence", "b039-bad", "b039-good"),
    ("BUD-25", "or: new hand-written words are not a subsequence (assessment)", "b040-bad", "b040-good"),
    ("BUD-25", "or: new hand-written words are not a subsequence (Markdown)", "b041-bad", "b041-good"),
    ("BUD-25", "value: words that became quoted are not hand", "b107-bad", "b107-good"),
    ("BUD-25", "value: words that became generated are not hand", "b108-bad", "b108-good"),
    ("BUD-25", "value: words that became citation tokens are not hand", "b109-bad", "b109-good"),
    ("BUD-26", "clause: (a) the config differs between base and head", "b042-bad", "b042-good"),
    ("BUD-26", "clause: (b) other_paths names a protected path", "b093-bad", "b093-good"),
    ("BUD-26", "or: exact entry equals a gated path", "b093-bad", "b093-good"),
    ("BUD-26", "or: exact entry equals the index path", "b044-bad", "b044-good"),
    ("BUD-26", "or: exact entry starts with the EV directory and /", "b045-bad", "b045-good"),
    ("BUD-26", "value: exact entry under the package ending in .md", "b046-bad", "b046-good"),
    ("BUD-26", "value: exact entry under the package ending in .txt", "b047-bad", "b047-good"),
    ("BUD-26", "or: exact entry equals one of the four tools", "b049-bad", "b049-good"),
    ("BUD-26", "value: exact budget tool path", "b049-bad", "b049-good"),
    ("BUD-26", "value: exact generate tool path", "b050-bad", "b050-good"),
    ("BUD-26", "value: exact quotes tool path", "b051-bad", "b051-good"),
    ("BUD-26", "value: exact registry tool path", "b052-bad", "b052-good"),
    ("BUD-26", "or: package text exact entry is not records.results", "b101-bad", "b101-good"),
    ("BUD-26", "or: package text exact entry is not records.sensitivity", "b102-bad", "b102-good"),
    ("BUD-26", "or: a gated path starts with the prefix entry", "b094-bad", "b094-good"),
    ("BUD-26", "or: the index path starts with the prefix entry", "b095-bad", "b095-good"),
    ("BUD-26", "or: a tool path starts with the prefix entry", "b096-bad", "b096-good"),
    ("BUD-26", "or: the EV directory with / appended starts with the prefix entry", "b097-bad", "b097-good"),
    ("BUD-26", "or: the package with / appended starts with the prefix entry", "b098-bad", "b098-good"),
    ("BUD-26", "or: the prefix entry starts with the EV directory and /", "b099-bad", "b099-good"),
    ("BUD-26", "or: the prefix entry starts with the package and /", "b100-bad", "b100-good"),
    ("BUD-26", "clause: (c) in conversion scope, a protected evidence file changed", "b110-bad", "b110-good"),
    ("BUD-26", "value: a registry changed", "b110-bad", "b110-good"),
    ("BUD-26", "value: an excerpt file changed", "b111-bad", "b111-good"),
    ("BUD-26", "value: an extract file changed", "b112-bad", "b112-good"),
    ("BUD-27", "whole: a claim active on both sides has a different assertion", "b056-bad", "b056-good"),
    ("HYG-01", "or: built-in pattern for a local absolute path (drive and program directory)", "b057-bad", "b057-good"),
    ("HYG-01", "or: built-in pattern for a local absolute path (drive and user directory)", "b058-bad", "b058-good"),
    ("HYG-01", "or: built-in pattern for a local absolute path (projects directory)", "b059-bad", "b059-good"),
    ("HYG-01", "or: built-in pattern for a local absolute path (data directory)", "b060-bad", "b060-good"),
    ("HYG-01", "or: built-in pattern for a local absolute path (home directory)", "b061-bad", "b061-good"),
    ("HYG-01", "or: built-in pattern for a local absolute path (agents directory)", "b062-bad", "b062-good"),
    ("HYG-01", "or: built-in pattern for a local absolute path (tool configuration directory)", "b063-bad", "b063-good"),
    ("HYG-01", "or: review-archive path (review build path)", "b064-bad", "b064-good"),
    ("HYG-01", "value: review build directory without a suffix or trailing slash", "b115-bad", "b115-good"),
    ("HYG-01", "or: review-archive path (stage directory segment)", "b065-bad", "b065-good"),
    ("HYG-01", "or: local absolute path (temporary directory)", "b066-bad", "b066-good"),
    ("HYG-01", "place: raw lines of each file in scope", "b057-bad", "b057-good"),
    ("HYG-01", "place: first decoded assessment string (top-level)", "b067-bad", "b067-good"),
    ("HYG-01", "place: second decoded assessment string (last-full)", "b103-bad", "b103-good"),
    ("HYG-02", "place: raw lines of each file in scope", "b068-bad", "b068-good"),
    ("HYG-02", "place: first decoded assessment string (top-level)", "b104-bad", "b104-good"),
    ("HYG-02", "place: second decoded assessment string (last-full)", "b069-bad", "b069-good"),
    ("HYG-03", "place: a gated file", "b070-bad", "b070-good"),
    ("HYG-03", "place: the index file", "b071-bad", "b071-good"),
    ("HYG-03", "place: an EV file", "b072-bad", "b072-good"),
    ("HYG-04", "value: U+FEFF", "b084-bad", "b084-good"),
    ("HYG-04", "value: U+00A0", "b073-bad", "b073-good"),
    ("HYG-04", "value: U+00AD", "b074-bad", "b074-good"),
    ("HYG-04", "value: U+1680", "b075-bad", "b075-good"),
    ("HYG-04", "end: U+2000 (start of U+2000 to U+200F)", "b076-bad", "b076-good"),
    ("HYG-04", "end: U+200F (end of U+2000 to U+200F)", "b078-bad", "b078-good"),
    ("HYG-04", "end: U+2028 (start of U+2028 to U+202F)", "b079-bad", "b079-good"),
    ("HYG-04", "end: U+202F (end of U+2028 to U+202F)", "b080-bad", "b080-good"),
    ("HYG-04", "end: U+205F (start of U+205F to U+2064)", "b081-bad", "b081-good"),
    ("HYG-04", "end: U+2064 (end of U+205F to U+2064)", "b082-bad", "b082-good"),
    ("HYG-04", "value: U+3000", "b083-bad", "b083-good"),
    ("HYG-04", "place: gated Markdown (noncanonical path)", "b004-bad", "b004-good"),
    ("HYG-04", "value: one of U+2000 to U+200F (interior U+200B)", "b077-bad", "b077-good"),
    ("HYG-04", "place: first decoded assessment string (top-level)", "b087-bad", "b087-good"),
    ("HYG-04", "place: second decoded assessment string (last-full)", "b088-bad", "b088-good"),
    ("LEX-90", "value: backtick fence is unterminated", "b089-bad", "b089-good"),
    ("LEX-90", "value: tilde fence is unterminated", "b090-bad", "b090-good"),
    ("LEX-90", "place: gated narrative", "b089-bad", "b089-good"),
    ("LEX-90", "place: gated procedure", "b123-bad", "b123-good"),
    ("LEX-90", "place: gated text without a Markdown suffix", "b124-bad", "b124-good"),
]


REGRESSIONS = [
    ("b015-bad", "ER-64 (b): BUD-06 skips an unknown bare pointer in a claim assertion"),
    ("b015-good", "ER-64 (b): BUD-06 skips a known bare pointer in a claim assertion"),
    ("b017-bad", "ER-64 (b): BUD-06 skips an unknown quotation in a claim assertion"),
    ("b017-good", "ER-64 (b): BUD-06 skips a known quotation in a claim assertion"),
    ("b092-bad", "ER-64 (b): BUD-06 skips an unknown assertion pointer with the registry switch off"),
    ("b092-good", "ER-64 (b): BUD-06 skips a known assertion pointer with the registry switch off"),
    ("b043-bad", "BUD-26 (b) overlapping gated file and package Markdown predicates"),
    ("b043-good", "BUD-26 (b) overlapping gated file and package Markdown predicates"),
    ("b048-bad", "BUD-26 (b) overlapping package prefix predicates"),
    ("b048-good", "BUD-26 (b) overlapping package prefix predicates"),
    ("b053-bad", "BUD-26 (c)/BUD-22 uncovered registry change and different manifest scope"),
    ("b053-good", "BUD-26 (c)/BUD-22 uncovered registry change and different manifest scope"),
    ("b054-bad", "BUD-26 (c)/BUD-22 uncovered excerpt change and different manifest scope"),
    ("b054-good", "BUD-26 (c)/BUD-22 uncovered excerpt change and different manifest scope"),
    ("b055-bad", "BUD-26 (c)/BUD-22 uncovered extract change and different manifest scope"),
    ("b055-good", "BUD-26 (c)/BUD-22 uncovered extract change and different manifest scope"),
    ("b116-bad", "P2-15 BUD-22 other path for gated binary-suffix file"),
    ("b116-good", "P2-15 BUD-22 other path for gated binary-suffix file"),
    ("b117-bad", "P2-15 BUD-22 other path for gated .txt file"),
    ("b117-good", "P2-15 BUD-22 other path for gated .txt file"),
    ("B03 readable traversal 1", "CLI-04/ER-55: EV directory"),
    ("B03 unreadable traversal 1", "CLI-04/ER-55: EV directory"),
    ("B03 readable traversal 2", "CLI-04/ER-55: package directory"),
    ("B03 unreadable traversal 2", "CLI-04/ER-55: package directory"),
    ("B03 readable traversal 3", "CLI-04/ER-55: base directory"),
    ("B03 unreadable traversal 3", "CLI-04/ER-55: base directory"),
    ("ER-42 invalid borrowed claims", "ER-42 duplicate members in claims input are an input error"),
    ("ER-42 valid borrowed claims", "ER-42 valid claims input remains accepted"),
    ("ER-34 unchanged config", "ER-34 equal configs leave correction clean"),
    ("ER-34 changed config", "ER-34/BUD-26 base config governs head evidence despite an incompatible head config"),
    ("ER-34 missing file", "ER-34 tests effective base-config evidence entries at head"),
    ("ER-34 invalid base config", "ER-34 validates the base config"),
    ("ER-34 absent base config", "ER-34 requires a base config"),
    ("ER-34 invalid head config", "ER-34 validates the head config even when the base config governs"),
    ("ER-34 option outside root", "ER-34 external option inside the base tree is shared on both sides"),
    ("ER-47 symlink gate", "ER-47 reads the gate through a link and reports BUD-06 under its path"),
    ("ER-47 distinct link and target", "ER-47 tests both lexical paths for BUD-06"),
    ("ER-53 report all off", "ER-53/BUD-08 reports unswitched class counts"),
    ("ER-53 count switch all off", "ER-53/ER-64 (b): switches do not bring assertions into BUD-06"),
    ("ER-53 report all on", "ER-53/BUD-08 reports unswitched class counts"),
    ("ER-53 count switch all on", "ER-53/ER-64 (b): switches do not bring assertions into BUD-06"),
    ("ER-53 report all registry", "ER-53/BUD-08 reports unswitched class counts"),
    ("ER-53 count switch all registry", "ER-53/ER-64 (b): switches do not bring assertions into BUD-06"),
    ("ER-53 report all template", "ER-53/BUD-08 reports unswitched class counts"),
    ("ER-53 count switch all template", "ER-53/ER-64 (b): switches do not bring assertions into BUD-06"),
    ("ER-53 report budget off", "ER-53/BUD-08 reports unswitched class counts"),
    ("ER-53 count switch budget off", "ER-53/ER-64 (b): switches do not bring assertions into BUD-06"),
    ("ER-53 report budget on", "ER-53/BUD-08 reports unswitched class counts"),
    ("ER-53 count switch budget on", "ER-53/ER-64 (b): switches do not bring assertions into BUD-06"),
    ("ER-53 report budget registry", "ER-53/BUD-08 reports unswitched class counts"),
    ("ER-53 count switch budget registry", "ER-53/ER-64 (b): switches do not bring assertions into BUD-06"),
    ("ER-53 report budget template", "ER-53/BUD-08 reports unswitched class counts"),
    ("ER-53 count switch budget template", "ER-53/ER-64 (b): switches do not bring assertions into BUD-06"),
    ("ER-55 Git tree directory", "ER-55/BUD-21 an exact base tree object is unreadable, not absent"),
    ("ER-55 Git tree absent file", "ER-55/BUD-21 an unlisted base path remains absent"),
    ("P2-09 external pair 1", "P2-09/ER-47/BUD-06 distinct excerpt identities with the same printable path"),
    ("P2-09 external pair 2", "P2-09/ER-47/BUD-06 distinct excerpt identities with the same printable path"),
    ("P2-09 external pair 3", "P2-09/ER-47/BUD-06 distinct excerpt identities with the same printable path"),
    ("P2-09 external pair 4", "P2-09/ER-47/BUD-06 distinct excerpt identities with the same printable path"),
    ("P2-09 inside and outside 1", "P2-09/ER-47/BUD-06 distinct excerpt identities with the same printable path"),
    ("P2-09 inside and outside 2", "P2-09/ER-47/BUD-06 distinct excerpt identities with the same printable path"),
    ("P2-09 inside and outside 3", "P2-09/ER-47/BUD-06 distinct excerpt identities with the same printable path"),
    ("P2-09 inside and outside 4", "P2-09/ER-47/BUD-06 distinct excerpt identities with the same printable path"),
    ("EXTRA3-20 label collision in correction 1", "EXTRA3-20/BUD-22 a change to the in-root excerpt survives the outside file with the same label"),
    ("EXTRA3-20 label collision in correction 2", "EXTRA3-20/BUD-22 a change to the in-root excerpt survives the outside file with the same label"),
    ("ER-60 boolean status", "BUD-02 and BUD-24 ignore a claim with a true status"),
    ("ER-60 missing status", "BUD-02 and BUD-24 ignore a claim without status"),
    ("ER-60 active status", "BUD-02 and BUD-24 still read a claim with active status"),
    ("ER-60 inactive rewrite", "BUD-27 does not compare assertions when the head status is not active"),
    ("ER-61 floating config schema", "CLI-04 requires an integer literal for config schema"),
    ("ER-61 exponent config schema", "CLI-04 requires an integer literal for config schema"),
    ("ER-61 boolean config schema", "CLI-04 excludes booleans from integer fields"),
    ("ER-61 string config schema", "CLI-04 excludes strings from integer fields"),
    ("ER-64 equal lock values", "BUD-22 compares lock floats by value and lists recursively"),
    ("ER-64 typed lock values", "BUD-22 distinguishes integer, float and boolean members in lists and objects"),
    ("ER-64 ungated package records", "BUD-06 ignores ungated records and other files under the package"),
    ("ER-64 gated index", "BUD-06 reads the index when a gate names it"),
    ("ER-64 template payload", "BUD-06 ignores the text of a template in the evidence file"),
    ("ER-54 option --templates check", "ER-54 disallows index text as templates data in check"),
    ("ER-54 option --excerpts check", "ER-54 disallows exempt text as excerpt data in check"),
    ("ER-54 option --extract check", "ER-54 disallows gated text as extract data in check"),
    ("ER-54 option --templates report", "ER-54 disallows index text as templates data in report"),
    ("ER-54 option --excerpts report", "ER-54 disallows exempt text as excerpt data in report"),
    ("ER-54 option --extract report", "ER-54 disallows gated text as extract data in report"),
    ("ER-54 option --templates correction", "ER-54 disallows index text as templates data in correction"),
    ("ER-54 option --excerpts correction", "ER-54 disallows exempt text as excerpt data in correction"),
    ("ER-54 option --extract correction", "ER-54 disallows gated text as extract data in correction"),
    ("R4-11 removed token leaves a subsequence", "BUD-25 still accepts the earlier deletion control"),
    ("ER-71 duplicate role in base config", "ER-71 (g) applies to the correction base config"),
    ("ER-71 duplicate role in head config", "ER-71 (g) applies to the correction head config"),
    ("ER-71 governing base roles exclude head entries", "ER-34 and ER-71 select effective entries from the base config"),
    ("ER-71 effective alias in base roles", "ER-34 and ER-71 reject a collision with a governing base entry"),
    ("ER-74 lock assessments", "LEX-90 scans neither decoded lock assessment"),
    ("ER-74 ungated records path", "LEX-90 skips an ungated records path"),
    ("ER-74 other package file", "BUD-05 does not bring an ungated package file into LEX-90"),
    ("ER-74 evidence directory", "hygiene reads evidence files without evaluating LEX-90"),
    ("ER-74 tool source", "hygiene reads tool sources without evaluating LEX-90"),
]


class FixtureBook:
    def __init__(self, prefix):
        self.prefix = prefix

    def run(self, serial, version, argv, expected, bad, vector_number=None, *, stderr_contains=None):
        name = f"{self.prefix}{serial:03d}-{version}"
        if vector_number is not None:
            name = f"VEC-{vector_number} {name}"
        assert bool(expected) == (version == "bad"), name
        rules = ", ".join(sorted({row["rule"] for row in bad}))
        return check_cli(argv, expected, fixture=name, rules=rules, stderr_contains=stderr_contains)


def verify_fixtures(own):
    assert {rule for rule, _, _, _ in INVENTORY} == own, "inventory misses or adds a rule"
    used = set()
    alternatives = set()
    for rule, description, failure, twin in INVENTORY:
        assert (rule, description) not in alternatives, (rule, description)
        assert description.split(":", 1)[0] in {"clause", "or", "value", "end", "exempt", "place", "whole"}
        code, ids = FIXTURE_RUNS.get(failure, (None, ()))
        assert failure != twin and code == 1 and rule in ids, (rule, description, failure)
        assert FIXTURE_RUNS.get(twin) == (0, frozenset()), (rule, description, twin)
        alternatives.add((rule, description))
        used.update((failure, twin))
    regressions = {name for name, _ in REGRESSIONS}
    assert len(regressions) == len(REGRESSIONS), "duplicate regression name"
    assert not used.intersection(regressions), ("fixture in both inventories", sorted(used & regressions))
    assert regressions <= FIXTURE_RUNS.keys(), ("missing regression(s)", sorted(regressions - FIXTURE_RUNS.keys()))
    assert used | regressions == FIXTURE_RUNS.keys(), (
        "unlisted fixture(s)",
        [(name, sorted(FIXTURE_RUNS[name][1])) for name in sorted(FIXTURE_RUNS.keys() - (used | regressions))],
    )
    assert VECTOR_RUNS.keys() <= VECTORS_PASSED, ("fixture has no passed vector", sorted(VECTOR_RUNS.keys() - VECTORS_PASSED))
    for rule in sorted(own):
        print("self-test " + rule + ": positive PASS, negative PASS")


def expected_finding(rule, path, message, line=1, ident=None, end=None):
    klass = rule if rule in ("BUD-03", "BUD-04", "BUD-22", "BUD-23", "BUD-24") else "support"
    return {"class": klass, "end_line": line if end is None else end,
            "id": ident, "line": line, "message": message, "path": path, "rule": rule, "tool": "evidence-budget", "unit": None}


def common_round5_vectors():
    texts = ("", "\n", "\n\n", "\r\n", "a", "a\n", "a\n\n")
    expected_lines = ([], [""], ["", ""], [""], ["a"], ["a"], ["a", ""])
    line_tests = [physical(text) == result for text, result in zip(texts, expected_lines)]
    assert not JsonParagraph("").lines and not WORD.findall("")

    def invalid_json(text):
        try:
            parse_json(text)
        except ValueError:
            return True
        return False

    invalid = ('{"a": 1, "a": 1}', '{"a": {"b": 1, "b": 2}}', '{"a": 1, "\\u0061": 2}',
               "[NaN]", "[Infinity]", "[-Infinity]")
    valid = (('[{"a": 1}, {"a": 1}]', [{"a": 1}, {"a": 1}]),
             ('{"a": 1, "A": 1}', {"a": 1, "A": 1}), ('{"a": {"a": 1}}', {"a": {"a": 1}}),
             ('["NaN", "-Infinity"]', ["NaN", "-Infinity"]))
    big = parse_json("[" + "1" * 4301 + "]")
    json_tests = [all(map(invalid_json, invalid)), all(parse_json(text) == value for text, value in valid),
                  type(big[0]) is int and big == [(10**4301 - 1) // 9] and big[0] % 1000000007 == 605878020]

    def output(fmt, path, message="m"):
        findings = Findings()
        findings.add("X", path, message)
        stdout, stderr = io.StringIO(), io.StringIO()
        with redirect_stdout(stdout), redirect_stderr(stderr):
            assert findings.emit(fmt) == 1
        return stdout.getvalue()

    text_tests = [len("a\\nb.md:1: X m") == 14,
                  output("text", "a\nb.md") == "a\\nb.md:1: X m\n",
                  output("text", "a\rb.md") == "a\\rb.md:1: X m\n",
                  output("text", "a\\b.md", "\\x\r\n") == "a\\b.md:1: X \\x\\r\\n\n",
                  all(json.loads(output("json", value))["path"] == value for value in ("a\nb.md", "a\rb.md"))]
    return line_tests, json_tests, text_tests


def vector_48():
    fixture = {"class": "support", "end_line": 1, "id": None, "line": 1, "message": "m", "path": "a.md",
               "rule": "X", "tool": "evidence-budget", "unit": None}
    wanted = ('{"class": "support", "end_line": 1, "id": null, "line": 1, "message": "m", "path": "a.md", '
              '"rule": "X", "tool": "' + "evidence-budget" + '", "unit": null}\n')
    wanted_accent = wanted.replace('"m"', '"caf\\u00e9"')
    suspect = (json.dumps(dict(sorted(fixture.items(), reverse=True))) + "\n",
               wanted.replace('"rule": "X"', '"rule": "X", "rule": "X"'),
               wanted.replace('"line": 1', '"line": true'))

    def render(message):
        output, silent = io.StringIO(), io.StringIO()
        actual = Findings()
        actual.add("X", "a.md", message)
        with redirect_stdout(output), redirect_stderr(silent):
            code = actual.emit("json")
        return code, output.getvalue()

    def rejects(raw):
        try:
            compare_fixture("VEC-48", "X", 1, raw, 1, expected_bytes([fixture]))
        except AssertionError:
            return True
        return False

    vector(48, render("m") == (1, wanted), render("caf\u00e9") == (1, wanted_accent),
           expected_bytes([fixture]) == wanted.encode("ascii"),
           expected_bytes([dict(fixture, message="caf\u00e9")]) == wanted_accent.encode("ascii"),
           all(map(rejects, suspect)))



def fixture_config():
    return json.loads(r'''
{
  "schema": 1,
  "package": "formal/parallel_backend",
  "gated": [
    {"path": "formal/parallel_backend/README.md", "role": "narrative"},
    {"path": "formal/parallel_backend/REQUALIFICATION.md", "role": "procedure"},
    {"path": "formal/parallel_backend/KIND-TABLE.md", "role": "record"},
    {"path": "formal/parallel_backend/FORM-RECORDS.md", "role": "record"},
    {"path": "formal/parallel_backend/RANKING-START-RETRY.md", "role": "record"},
    {"path": "formal/parallel_backend/FIDELITY-I1A-L.md", "role": "record"},
    {"path": "formal/parallel_backend/source.lock", "role": "lock"}
  ],
  "exempt": [
    "formal/parallel_backend/variants/README.md",
    "formal/parallel_backend/variants/OUTCOMES.md"
  ],
  "records": {
    "lock": "formal/parallel_backend/source.lock",
    "results": "formal/parallel_backend/expected/results.tsv",
    "sensitivity": "formal/parallel_backend/sensitivity.txt"
  },
  "evidence": {
    "claims": "formal/evidence/parallel_backend/claims.json",
    "excerpts": ["formal/evidence/parallel_backend/excerpts.json"],
    "templates": "formal/evidence/parallel_backend/templates.json",
    "extract": "formal/evidence/parallel_backend/run-extract.json"
  },
  "index": {
    "path": "formal/README.md",
    "link_suffix": "/README.md",
    "lock": "formal/{model}/source.lock",
    "cell": 2,
    "prefix": "{date}\uff1a{count} \u914d\u7f6e"
  },
  "budget": {
    "status": "proposed",
    "package_max": 9000,
    "file_max": {"formal/parallel_backend/README.md": 3000},
    "count_markup": false,
    "count_registry": true,
    "count_templates": true,
    "net_basis": "all"
  },
  "limits": {"claim_max_words": 40, "procedure_residual_max": 4},
  "patterns": {
    "quantifiers": ["every", "each", "all", "any", "only", "no", "none", "except"],
    "entities": ["scenario", "scenarios", "mutant", "mutants", "control", "controls", "configuration",
                 "configurations", "record", "records"],
    "scope_window": 4,
    "count_nouns": ["scenario", "scenarios", "mutant", "mutants", "control", "controls", "configuration",
                    "configurations", "record", "records", "state", "states", "anchor", "anchors", "pin", "pins",
                    "witness", "witnesses", "step", "steps", "kill", "kills"],
    "count_window": 3,
    "figure_nouns": ["s", "ms", "seconds", "KiB", "MiB", "GiB", "job", "jobs", "worker", "workers", "hours"],
    "number_words": {"zero": 0, "two": 2, "three": 3, "four": 4, "five": 5, "six": 6, "seven": 7, "eight": 8,
                     "nine": 9, "ten": 10, "eleven": 11, "twelve": 12, "thirteen": 13, "fourteen": 14,
                     "fifteen": 15, "sixteen": 16, "seventeen": 17, "eighteen": 18, "nineteen": 19, "twenty": 20,
                     "thirty": 30, "forty": 40, "fifty": 50, "sixty": 60, "seventy": 70, "eighty": 80,
                     "ninety": 90, "hundred": 100, "thousand": 1000}
  },
  "pointers": {
    "repo_targets": ["formal/parallel_backend/expected/*.tsv", "formal/parallel_backend/sensitivity.txt",
                     "formal/parallel_backend/variants/manifest.json",
                     "formal/parallel_backend/variants/OUTCOMES.md", "formal/parallel_backend/*.py",
                     "formal/*/source.lock", "src/*", "test/*", "backport/*", "include/*", "scripts/*"],
    "excerpt_authorities": ["user-signed", "owner-signed", "owner-accepted", "recorded", "record"],
    "number_authorities": ["user-signed", "owner-signed", "record"]
  },
  "quotation": {
    "quotable": {
      "gated": ["user-signed", "owner-signed", "owner-accepted", "recorded", "record"],
      "prompt": ["user-signed", "owner-signed", "owner-accepted", "recorded", "record", "finding"]
    },
    "rule_authorities": {
      "procedure": ["user-signed", "owner-signed", "owner-accepted"],
      "assertion": ["user-signed", "owner-signed"]
    }
  }
}
''')


CLASSES = ("citation", "generated", "hand", "machine", "marker", "markup", "quoted")
BUDGET_CLASSES = {"BUD-03", "BUD-04", "BUD-22", "BUD-23", "BUD-24"}
TOOLS = tuple("scripts/evidence-" + name + ".py" for name in ("budget", "generate", "quotes", "registry"))
MARKUP = re.compile(r"[|>#*+=~:-]+")
ENUMERATOR = re.compile(r"[0-9]+[.)]")
SUBSTITUTION = re.compile(r"\{\{[^{}]*\}\}")
INVISIBLE = re.compile("[\ufeff\u00a0\u00ad\u1680\u2000-\u200f\u2028-\u202f\u205f-\u2064\u3000]")
PRIVATE = re.compile("|".join((
    re.escape("D:" + chr(92) + "Program"), re.escape("C:" + chr(92) + "Users"),
    "/" + "data" + "/", "/" + "data" + "/projects", "/" + "home" + "/",
    re.escape("." + "agents" + "/"), re.escape("." + "codex" + "/"),
    "build" + "/review", r"(?:^|[^A-Za-z0-9_.-])" + "stage" + "3/",
    "/" + "tmp" + "/",
)))
MISSING = object()


def finding_class(rule):
    return rule if rule in BUDGET_CLASSES else "support"


@dataclass(frozen=True)
class Region:
    ident: str
    first: int
    last: int
    contents: object
    inline: object = None


@dataclass
class Count:
    classes: Counter
    words: int
    hand_tokens: list
    unknown: list
    fence: object = None


def classify(word, start, end, markers, generated, quoted, unknown, enum=False):
    def overlap(spans):
        return any(a < end and start < b for a, b in spans)

    def covers(spans):
        pos = start
        for a, b in spans:
            if b <= pos:
                continue
            if a > pos:
                return False
            pos = b
            if pos >= end:
                return True
        return False

    if overlap(unknown):
        return "hand"
    if covers(markers):
        return "marker"
    if overlap(generated) and covers(sorted(markers + generated)):
        return "generated"
    if overlap(quoted):
        return "quoted"
    citation = word.lstrip("(").rstrip(".,;:)")
    if CLAIM.fullmatch(citation) or SIGNED.fullmatch(citation):
        return "citation"
    if MARKUP.fullmatch(word) or (enum and ENUMERATOR.fullmatch(word)):
        return "markup"
    return "hand"


def counted_paragraph(text, line, excerpt_ids, template_ids=None):
    """Assertions have no markers. A decoded lock value may have inline markers."""
    paragraph = JsonParagraph(text)
    scan, offsets = paragraph.quote_text()
    quotes = list(quotation_spans(scan))
    known, unknown = [], []
    for a, b, ident, _ in quotes:
        (known if ident in excerpt_ids else unknown).extend(original_spans(offsets, a, b))
    inline_markers, inline_content, unresolved = [], [], []
    if template_ids is not None:
        for raw, offset, _ in paragraph.lines:
            markers, regions = inline_markup(raw, 0, offset)
            inline_markers.extend(markers)
            for region in regions:
                lo, a, b, hi = region.inline
                if region.ident in template_ids:
                    if a < b:
                        inline_content.append((a, b))
                else:
                    unknown.append((lo, hi))
                    unresolved.append((line, region.ident))
    classes = Counter()
    hand = []
    for raw, offset, prefix in paragraph.lines:
        first = WORD.search(raw, prefix)
        for word in WORD.finditer(raw):
            kind = classify(word[0], offset + word.start(), offset + word.end(), inline_markers,
                            inline_content, known, unknown, enum=first is not None and word.start() == first.start())
            classes[kind] += 1
            if kind == "hand":
                token = reduced(raw[max(word.start(), prefix):word.end()])
                if token:
                    hand.append((token, line))
    unresolved.extend((line, m[1]) for m in signed_tokens(scan, quotes) if m[1] not in excerpt_ids)
    return Count(classes, sum(classes.values()), hand, unresolved)


def block_regions(doc):
    """Pair a begin with the very next marker, even if their prefixes differ."""
    markers = list(doc.markers.items())
    for (start, (opener, ident)), (end, closing) in zip(markers, markers[1:]):
        if opener == "begin" and closing == ("end", ident):
            yield Region(ident, start, end, tuple(doc.lines[start + 1:end]))


def inline_markup(text, row, offset):
    matches = list(INLINE_MARKER.finditer(text))
    markers = [(offset + m.start(), offset + m.end()) for m in matches]
    regions = [
        Region(opener[1], row, row, text[opener.end():closer.start()],
               (offset + opener.start(), offset + opener.end(), offset + closer.start(), offset + closer.end()))
        for opener, closer in inline_pairs(matches)
    ]
    return markers, regions


def markdown_regions(doc):
    regions = list(block_regions(doc))
    covered = {row for r in regions for row in range(r.first + 1, r.last)}
    inline_markers = defaultdict(list)
    for block in doc.blocks:
        if block.kind in ("fence", "marker"):
            continue
        for row in range(block.first, block.last):
            if row in covered:
                continue
            raw = doc.lines[row]
            for lo, hi in doc.cells.get(row, [(0, len(raw))]):
                markers, inline = inline_markup(raw[lo:hi], row, doc.starts[row] + lo)
                inline_markers[row].extend(markers)
                regions.extend(inline)
    return sorted(regions, key=lambda r: (r.first, r.inline[0] if r.inline else -1)), inline_markers


def count_markdown(text, template_ids, excerpt_ids):
    doc = Markdown(text)
    regions, inline_markers = markdown_regions(doc)
    blocks_by_row = {row: b.kind for b in doc.blocks for row in range(b.first, b.last)}
    block_content = {}
    inline_content, unknown_spans, quotes_by_row = (defaultdict(list) for _ in range(3))
    unknown_ids = []
    for region in regions:
        known = region.ident in template_ids
        if not known:
            unknown_ids.append((region.first + 1, region.ident))
        if region.inline:
            lo, a, b, hi = region.inline
            if known:
                if a < b:
                    inline_content[region.first].append((a, b))
            else:
                unknown_spans[region.first].append((lo, hi))
        else:
            for row in range(region.first + int(known), region.last + int(not known)):
                block_content[row] = "generated" if known else "hand"

    for block in doc.blocks:
        if block.first in block_content:
            continue
        for scope, offsets in doc.quote_scopes(block):
            quotes = list(quotation_spans(scope))
            for a, b, ident, _ in quotes:
                first = bisect.bisect_right(doc.starts, offsets[a]) - 1
                last = bisect.bisect_right(doc.starts, offsets[b - 1]) - 1
                spans = quotes_by_row if ident in excerpt_ids else unknown_spans
                for row in range(first, last + 1):
                    # Prefixes were not copied into the scan text. Map the
                    # characters of the span per row, not its bounding box.
                    lo = bisect.bisect_left(offsets, doc.starts[row], a, b)
                    hi = bisect.bisect_left(offsets, doc.starts[row] + len(doc.lines[row]), lo, b)
                    if lo < hi:
                        spans[row].append((offsets[lo], offsets[hi - 1] + 1))
            for token in signed_tokens(scope, quotes):
                if token[1] not in excerpt_ids:
                    row = bisect.bisect_right(doc.starts, offsets[token.start()])
                    unknown_ids.append((row, token[1]))

    classes = Counter()
    hand = []
    for row, raw in enumerate(doc.lines):
        kind = blocks_by_row[row]
        prefix_end = len(doc.prefixes[row])
        first = WORD.search(raw, prefix_end)
        for word in WORD.finditer(raw):
            if kind == "fence":
                word_class = "hand"
            elif row in block_content:
                word_class = block_content[row]
            elif kind == "marker":
                word_class = "marker"
            elif kind == "separator":
                word_class = "markup"
            else:
                start, end = (doc.starts[row] + i for i in word.span())
                word_class = classify(word[0], start, end, inline_markers.get(row, []),
                                      inline_content.get(row, []), quotes_by_row.get(row, []),
                                      unknown_spans.get(row, []), first is not None and word.start() == first.start())
            classes[word_class] += 1
            if word_class == "hand" and kind != "fence":
                token = reduced(raw[max(word.start(), prefix_end):word.end()])
                if token:
                    hand.append((token, row + 1))
    return Count(classes, sum(classes.values()), hand, unknown_ids, doc.unclosed_fence)


def count_lock(text, label, excerpt_ids, template_ids=frozenset()):
    data, assessments = read_lock(text, label)
    line, paragraph = assessments[0]
    result = counted_paragraph(paragraph, line, excerpt_ids, template_ids)
    raw_words = len(WORD.findall(text))
    raw_line = physical(text)[line - 1]
    start = len(LOCK_KEYS[0])
    _, length = json.JSONDecoder().raw_decode(raw_line[start:])
    replaced = sum(word.start() < start + length and start < word.end() for word in WORD.finditer(raw_line))
    result.classes["machine"] = raw_words - replaced
    result.words = raw_words
    return result, data, assessments


@dataclass
class JsonFile:
    label: str
    text: str
    value: dict


LIST_KEYS = {"claims": ("claims",), "templates": ("templates",), "excerpts": ("documents", "excerpts", "terms")}
LOCATION_KEYS = {"claims": "claim", "templates": "template", "documents": "document", "excerpts": "excerpt", "terms": "term"}


class Tree:
    def __init__(self, root):
        self.root = root

    def read(self, file, absent=True):
        return file.read(absent)

    def paths(self, subdir):
        return files_under(self.root, subdir)


def files_under(root, subdir):
    top = root / subdir
    pending = [top]
    files = set()
    while pending:
        path = pending.pop()
        try:
            members = os.scandir(path)
        except (FileNotFoundError, NotADirectoryError):
            continue
        except OSError:
            raise InputError("cannot list " + path.relative_to(root).as_posix()) from None
        try:
            with members:
                for entry in members:
                    if entry.is_dir(follow_symlinks=False):
                        pending.append(Path(entry.path))
                    elif entry.is_file():
                        files.add(Path(entry.path).relative_to(root).as_posix())
        except OSError:
            raise InputError("cannot list " + path.relative_to(root).as_posix()) from None
    return files


def load_data(tree, files, correction=False):
    data = {kind: {} for kind in LIST_KEYS}
    for kind in LIST_KEYS:
        for file in files[kind]:
            raw = tree.read(file)
            if raw is None:
                continue
            text = decode(raw, file.label)
            value = json_data(text, file.label)
            for key in LIST_KEYS[kind]:
                # These lists are needed for entry-level correction diffs.
                # Only claims, templates and excerpt ids affect a count.
                if correction or key not in {"documents", "terms"}:
                    data_entries(value, key, file.label)
            identity = file.key if file.key is not None else ("outside", *absolute_form(file.path))
            data[kind][identity] = JsonFile(file.label, text, value)
    return data


def entries(files, key):
    for file in files.values():
        for entry in file.value.get(key, []):
            yield entry, file.label


def active_claims(data):
    for entry, label in entries(data["claims"], "claims"):
        if entry.get("status") == "active":
            yield entry, label


def aggregate(tree, cfg, data):
    template_ids = {string_field(entry, "id", label) for entry, label in entries(data["templates"], "templates")}
    excerpt_ids = {string_field(entry, "id", label) for entry, label in entries(data["excerpts"], "excerpts")}
    counts, locks, missing = {}, {}, set()
    for entry in cfg["gated"]:
        path, role = entry["path"], entry["role"]
        file = file_arg(tree.root, path)
        raw = tree.read(file)
        if raw is None:
            result = Count(Counter(), 0, [], [])
            missing.add(path)
        else:
            text = decode(raw, file.label)
            if role == "lock":
                result, value, assessments = count_lock(text, file.label, excerpt_ids, template_ids)
                locks[path] = (value, assessments)
            else:
                result = count_markdown(text, template_ids, excerpt_ids)
        counts[path] = result
    budget = cfg["budget"]
    registry_words = 0
    for entry, label in active_claims(data):
        text = string_field(entry, "assertion", label)
        registry_words += counted_paragraph(text, 1, excerpt_ids).classes["hand"]
    template_words = sum(len(WORD.findall(SUBSTITUTION.sub("", string_field(entry, "text", label))))
                         for entry, label in entries(data["templates"], "templates"))
    included = ((registry_words if budget["count_registry"] else 0)
                + (template_words if budget["count_templates"] else 0))
    total = sum(file_budget(c, budget) for c in counts.values()) + included
    net = total
    if budget["net_basis"] == "all":
        net = sum(sum(c.classes.values()) - c.classes["machine"] for c in counts.values()) + included
    report = {
        "budget": {"budget_total": total, "net_total": net,
                   "package_max": budget["package_max"], "status": budget["status"]},
        "files": [{"classes": {k: c.classes[k] for k in CLASSES}, "path": p, "words": c.words}
                  for p, c in counts.items()],
        "registry": registry_words,
        "template": template_words,
    }
    return report, counts, locks, missing


def file_budget(count, budget):
    return count.classes["hand"] + (count.classes["markup"] if budget["count_markup"] else 0)


def ceiling_findings(cfg, label, report, counts, findings):
    budget = cfg["budget"]
    total = report["budget"]["budget_total"]
    if total > budget["package_max"]:
        findings.add("BUD-03", label, f"package word count {total} exceeds {budget['package_max']}")
    for path, maximum in budget["file_max"].items():
        if path in counts:
            count = file_budget(counts[path], budget)
            if count > maximum:
                findings.add("BUD-04", path, f"file word count {count} exceeds {maximum}")


def evidence_directory(cfg):
    return "formal/evidence/" + PurePosixPath(cfg["package"]).name


def hygiene(raw, path, findings, deny, *, cr=False, markdown=False, assessments=()):
    text = decode(raw, path)
    if cr and b"\r" in raw:
        line = raw.count(b"\n", 0, raw.index(b"\r")) + 1
        findings.add("HYG-03", path, "file contains a CR byte", line)
    matched = set()
    for line, original in list(enumerate(physical(text), 1)) + list(assessments):
        if PRIVATE.search(original):
            matched.add(("HYG-01", line, "local or review-archive path"))
        if any(literal in original for literal in deny):
            matched.add(("HYG-02", line, "denied literal"))
    gated = list(enumerate(physical(text), 1)) if markdown else assessments
    for line, original in gated:
        if INVISIBLE.search(original):
            matched.add(("HYG-04", line, "invisible character in gated text"))
    for rule, line, message in sorted(matched):
        findings.add(rule, path, message, line)


def check_findings(tree, cfg, label, report, counts, locks, missing, deny):
    findings = Findings()
    ceiling_findings(cfg, label, report, counts, findings)
    allowed = set(counts) | set(cfg["records"].values()) | set(cfg["exempt"])
    ungated = {path for path in tree.paths(cfg["package"])
               if path.endswith((".md", ".txt")) and path not in allowed}
    for path in sorted(missing | ungated):
        message = "gated file is missing" if path in missing else "package text file is not gated or exempt"
        findings.add("BUD-05", path, message)
    for path, count in counts.items():
        for line, ident in count.unknown:
            findings.add("BUD-06", path, "unknown template or excerpt id", line, ident=ident)
        if count.fence:
            findings.add("LEX-90", path, "unterminated fence", count.fence)

    ev_files = tree.paths(evidence_directory(cfg))
    index = cfg["index"]["path"]
    roles = {entry["path"]: entry["role"] for entry in cfg["gated"]}
    for path in sorted(set(counts) | {index} | ev_files | set(TOOLS)):
        file = file_arg(tree.root, path)
        raw = tree.read(file)
        if raw is not None:
            hygiene(raw, path, findings, deny, cr=path in counts or path == index or path in ev_files,
                    markdown=path in roles and roles[path] != "lock" and path.endswith(".md"),
                    assessments=locks[path][1] if path in locks else ())
    return findings


class GitTree(Tree):
    def __init__(self, root, revision):
        super().__init__(root)
        require(not git(root, "status", "--porcelain", "--untracked-files=all", "--ignore-submodules=none"),
                "correction requires a clean git worktree")
        self.rev = decode(git(root, "rev-parse", "--verify", "--end-of-options", revision + "^{commit}"),
                          "git revision").strip(SEP)
        self.tracked = {}
        listing = decode(git(root, "ls-tree", "-r", "-t", "-z", self.rev), "git tree")
        for entry in listing.split("\x00"):
            if entry:
                fields, path = entry.split("\t", 1)
                self.tracked[path] = fields.split(" ")[1]
        self.cache = {}

    def read(self, file, absent=True):
        if file.key is None:
            return super().read(file, absent)
        if file.key not in self.tracked:
            if absent:
                return None
            raise InputError("missing base file " + file.label)
        require(self.tracked[file.key] != "tree", "cannot read base file " + file.label)
        if file.key not in self.cache:
            self.cache[file.key] = git(self.root, "show", self.rev + ":" + file.key)
        return self.cache[file.key]

    def changed(self, _external=()):
        return git_paths(git(self.root, "diff", "--name-only", "--no-renames", "--no-ext-diff",
                             "--no-textconv", "-z", self.rev, "HEAD", "--"))


def git(root, *args):
    command = ["git", "--no-optional-locks", "-c", "core.fsmonitor=false"]
    try:
        result = subprocess.run(command + list(args), cwd=root, capture_output=True, check=False)
    except OSError:
        raise InputError("cannot run git") from None
    require(result.returncode == 0, "git " + args[0] + " failed")
    return result.stdout


def git_paths(raw):
    return set(decode(raw, "git paths").split("\x00")) - {""}


class DirectoryBase(Tree):
    def __init__(self, head_root, base_root):
        super().__init__(head_root)
        self.base = base_root

    def read(self, file, absent=True):
        return (file_arg(self.base, file.key) if file.key is not None else file).read(absent)

    def changed(self, external=()):
        base = files_under(self.base, ".")
        head = files_under(self.root, ".")
        for file in external:
            resolved = absolute_path(file.path)
            if resolved.is_relative_to(self.base):
                path = resolved.relative_to(self.base).as_posix()
                if path not in head:
                    base.discard(path)
        return (base ^ head) | {p for p in base & head if self.read(file_arg(self.root, p))
                                != file_arg(self.root, p).read()}


@dataclass
class Manifest:
    conversion: bool
    regeneration: bool
    deletion: bool
    spans: dict
    named: dict
    other: list
    path: str

    def covers_path(self, path, cfg):
        return any((path.startswith(p) if p.endswith("/") else path == p)
                   for _, p in self.other if not protected(p, cfg))


def correction_text_paths(cfg):
    markdown = {e["path"] for e in cfg["gated"] if e["role"] != "lock" and e["path"].endswith(".md")}
    return markdown | {cfg["index"]["path"]} | set(cfg["exempt"])


def read_manifest(raw, path, cfg):
    data = json_data(decode(raw, path), path)
    keys = set("schema correction scope allow_regeneration deletion_only findings other_paths".split())
    # The optional "rules" value belongs exclusively to check-prompt (ER-15).
    require(isinstance(data, dict) and set(data) - {"rules"} == keys, "invalid manifest keys")
    require(type(data["schema"]) is int and data["schema"] == 1
            and isinstance(data["correction"], str) and data["scope"] in ("correction", "conversion")
            and type(data["allow_regeneration"]) is bool and type(data["deletion_only"]) is bool
            and isinstance(data["findings"], list) and strings(data["other_paths"]), "invalid manifest fields")
    other = []
    for written in data["other_paths"]:
        key = entry_path(written)
        require(key is not None, "invalid manifest other_paths entry")
        other.append((written, key + ("/" if written.endswith("/") else "")))
    conversion = data["scope"] == "conversion"
    require(not conversion or not data["other_paths"], "conversion manifest must have empty other_paths")
    spans = defaultdict(list)
    named = defaultdict(set)
    text_paths = correction_text_paths(cfg)
    lock_paths = {e["path"] for e in cfg["gated"] if e["role"] == "lock"}
    for finding in data["findings"]:
        require(isinstance(finding, dict) and set(finding) - {"quote"} == {"id", "tier", "locations"}
                and isinstance(finding["id"], str) and finding["tier"] in ("material", "editorial")
                and isinstance(finding["locations"], list)
                and ("quote" not in finding or isinstance(finding["quote"], str)), "invalid manifest finding")
        for location in finding["locations"]:
            if exact(location, "path lines"):
                p, value = entry_path(location["path"]), location["lines"]
                interval = span_lines(value) if isinstance(value, str) else None
                require(isinstance(p, str) and p in text_paths and interval, "invalid manifest line location")
                spans[p].append(interval)
            elif exact(location, "path assessment"):
                p = entry_path(location["path"])
                require(isinstance(p, str) and p in lock_paths and location["assessment"] is True,
                        "invalid manifest assessment location")
                named["assessment"].add(p)
            else:
                require(isinstance(location, dict) and len(location) == 1, "invalid manifest location")
                kind, ident = next(iter(location.items()))
                require(kind in LOCATION_KEYS.values() and isinstance(ident, str), "invalid manifest entry location")
                named[kind].add(ident)
    return Manifest(conversion, data["allow_regeneration"], data["deletion_only"], spans, named,
                    other, path)


def protected(path, cfg):
    gated = {entry["path"] for entry in cfg["gated"]}
    fixed = gated | set(TOOLS) | {cfg["index"]["path"]}
    ev = evidence_directory(cfg) + "/"
    pkg = cfg["package"].rstrip("/") + "/"
    if path.endswith("/"):
        return (any(p.startswith(path) for p in fixed | {ev, pkg}) or path.startswith((ev, pkg)))
    return (path in fixed or path.startswith(ev)
            or (path.startswith(pkg) and path.endswith((".md", ".txt"))
                and path not in {cfg["records"]["results"], cfg["records"]["sensitivity"]}))


def line_edits(base_lines, head_lines):
    base = [text for _, text in base_lines]
    head = [text for _, text in head_lines]
    for tag, lo, hi, _, _ in difflib.SequenceMatcher(None, base, head, autojunk=False).get_opcodes():
        if tag == "insert":
            previous = base_lines[lo - 1][0] if lo else 0
            yield tag, previous, previous
        elif tag != "equal":
            yield tag, base_lines[lo][0], base_lines[hi - 1][0]


def line_covered(tag, first, last, ranges):
    return any(low - 1 <= first <= high if tag == "insert" else low <= first and last <= high
               for low, high in ranges)


def index_targets(data, index):
    targets = defaultdict(dict)
    for entry, label in entries(data["templates"], "templates"):
        if entry.get("class") == "index":
            target = entry.get("target")
            if not isinstance(target, dict) or entry_path(target.get("path")) != index:
                continue
            require(isinstance(target.get("key"), str) and integer(target.get("cell")),
                    "invalid index target in " + label)
            targets[index].setdefault((target["key"], target["cell"]), string_field(entry, "id", label))
    return targets


def resolved_cells(doc, targets):
    cells = {}
    for key, column in targets:
        rows = [b.first for b in doc.blocks if b.kind == "body"
                and key in doc.lines[b.first][slice(*doc.cells[b.first][0])]]
        if len(rows) == 1 and column < len(doc.cells[rows[0]]):
            row = rows[0]
            a, b = doc.cells[row][column]
            cells[key, column] = (row, doc.lines[row][a:b], doc.raw_cells[row][column])
    return cells


def mask_text(doc, cell_masks=()):
    cells, patches = defaultdict(list), defaultdict(list)
    for row, _, span in cell_masks:
        cells[row].append(span)
        patches[row].append(span)
    removed = set()
    regions = defaultdict(list)
    for region in markdown_regions(doc)[0]:
        row = region.first
        if region.inline:
            offset = doc.starts[row]
            lo, a, b, hi = (n - offset for n in region.inline)
            if any(start <= lo and hi <= end for start, end in cells[row]):
                # A paired index target owns the entire cell, including any
                # inline region. Exclude it before pairing regions by id.
                continue
            patches[row].append((a, b))
        else:
            removed.update(range(row + 1, region.last))
        regions[region.ident].append((region.contents, row + 1))
    blank = {block.first for block in doc.blocks if block.kind == "blank"}
    result = []
    for row, raw in enumerate(doc.lines):
        if row in removed or row in blank:
            continue
        start = 0
        pieces = []
        for a, b in sorted(patches.get(row, [])):
            if start < a:
                pieces.append(raw[start:a])
            start = max(start, b)
        pieces.append(raw[start:])
        result.append((row + 1, "".join(pieces)))
    return result, regions


def text_changes(path, left, right, index_templates, manifest, findings, gated):
    old_doc, new_doc = Markdown(left), Markdown(right)
    old_targets, new_targets = index_templates
    targets = {**old_targets, **new_targets}
    old_cells = resolved_cells(old_doc, targets)
    new_cells = resolved_cells(new_doc, targets)
    paired_cells = sorted(old_cells.keys() & new_cells.keys())
    old_lines, old_regions = mask_text(old_doc, (old_cells[key] for key in paired_cells))
    new_lines, new_regions = mask_text(new_doc, (new_cells[key] for key in paired_cells))
    if not (manifest.conversion and gated and path.endswith(".md")):
        for tag, first, last in line_edits(old_lines, new_lines):
            if not line_covered(tag, first, last, manifest.spans[path]):
                findings.add("BUD-22", path, "uncovered text " + tag, max(first, 1), max(last, 1))
    if manifest.regeneration or manifest.conversion:
        return
    named = manifest.named["template"]
    for ident in sorted((old_regions.keys() & new_regions.keys()) - named):
        for (before, _), (after, line) in zip(old_regions[ident], new_regions[ident]):
            if before != after:
                findings.add("BUD-22", path, "uncovered region content change", line, ident=ident)
    for key in paired_cells:
        _, before, _ = old_cells[key]
        row, after, _ = new_cells[key]
        ident = targets[key]
        if before != after and ident not in named:
            findings.add("BUD-22", path, "uncovered index cell change", row + 1, ident=ident)


def same_json(left, right):
    if left is MISSING or right is MISSING:
        return left is right
    return json.dumps(left, sort_keys=True) == json.dumps(right, sort_keys=True)


def changed_keys(left, right):
    for key in sorted(set(left) | set(right)):
        before, after = left.get(key, MISSING), right.get(key, MISSING)
        if not same_json(before, after):
            yield key, before, after


def equal_lock_values(left, right):
    if type(left) is not type(right):
        return False
    if isinstance(left, dict):
        return left.keys() == right.keys() and all(equal_lock_values(left[k], right[k]) for k in left)
    if isinstance(left, list):
        return len(left) == len(right) and all(equal_lock_values(a, b) for a, b in zip(left, right))
    return left == right


def lock_keys(obj, prefix=()):
    for name, value in obj.items():
        key = prefix + (name,)
        if isinstance(value, dict) and value:
            yield from lock_keys(value, key)
        else:
            yield key, value


def lock_changes(path, before, after, manifest, findings):
    left = dict(lock_keys(before[0])) if before else {}
    right = dict(lock_keys(after[0])) if after else {}
    locations = [line for line, _ in after[1]] if after else [1, 1]
    assessments = {("assessment",): locations[0], ("last_full_qualification", "assessment"): locations[1]}
    for key in sorted(left.keys() | right.keys()):
        if key in left and key in right and equal_lock_values(left[key], right[key]):
            continue
        if key in assessments:
            if not manifest.conversion and path not in manifest.named["assessment"]:
                findings.add("BUD-22", path, "uncovered lock assessment change", assessments[key] if key in right else 1)
        elif not manifest.regeneration:
            message = ("uncovered last-full qualification key change" if key[0] == "last_full_qualification"
                       else "uncovered lock key change")
            findings.add("BUD-22", path, message)


def located_entries(file, key, locations):
    result = defaultdict(list)
    if file is None:
        return result
    id_key = "term" if key == "terms" else "id"
    for entry in data_entries(file.value, key, file.label):
        ident = string_field(entry, id_key, file.label)
        result[ident].append((entry, locations.line(ident, id_key) if locations else 1))
    return result


def data_changes(path, kind, left, right, manifest, findings):
    left_obj, right_obj = (left.value if left else {}), (right.value if right else {})
    for key, _, _ in changed_keys(left_obj, right_obj):
        if key not in LIST_KEYS[kind]:
            findings.add("BUD-22", path, "uncovered change outside entry lists")
    locations = EntryLocations(right.text) if right else None
    for key in LIST_KEYS[kind]:
        old = located_entries(left, key, None)
        new = located_entries(right, key, locations)
        for ident in sorted(set(old) | set(new)):
            if ident in manifest.named[LOCATION_KEYS[key]]:
                continue
            for rank in range(max(len(old[ident]), len(new[ident]))):
                before = old[ident][rank][0] if rank < len(old[ident]) else MISSING
                after, line = new[ident][rank] if rank < len(new[ident]) else (MISSING, 1)
                if not same_json(before, after):
                    findings.add("BUD-22", path, "uncovered evidence entry change", line, ident=ident)


def unmatched(base, head):
    available = defaultdict(list)
    for index, (token, _) in enumerate(base):
        available[token].append(index)
    previous = -1
    for token, line in head:
        offsets = available.get(token, ())
        index = bisect.bisect_right(offsets, previous)
        if index == len(offsets):
            yield line
        else:
            previous = offsets[index]


def claim_changes(base_data, head_data, files, findings):
    base = [(entry, label) for entry, label in active_claims(base_data)]
    head = [(entry, label) for entry, label in active_claims(head_data)]
    if len(head) > len(base):
        findings.add("BUD-24", files["claims"][0].label, "active registry entries increased")
    old = {string_field(entry, "id", label): string_field(entry, "assertion", label) for entry, label in base}
    for file in head_data["claims"].values():
        locations = EntryLocations(file.text)
        for entry in file.value["claims"]:
            ident = entry.get("id")
            line = locations.line(ident) if isinstance(ident, str) else 1
            if entry.get("status") != "active":
                continue
            ident = string_field(entry, "id", file.label)
            if ident in old and string_field(entry, "assertion", file.label) != old[ident]:
                findings.add("BUD-27", file.label, "active claim assertion was rewritten", line, ident=ident)


def correction(tree, base, cfg, config, files, manifest, changed):
    base_data = load_data(base, files, correction=True)
    head_data = load_data(tree, files, correction=True)
    old_report, old_counts, old_locks, _ = aggregate(base, cfg, base_data)
    report, counts, locks, _ = aggregate(tree, cfg, head_data)
    findings = Findings()
    ceiling_findings(cfg, config.label, report, counts, findings)
    if base.read(config, False) != tree.read(config):
        findings.add("BUD-26", config.label, "configuration changed")
    for written, path in manifest.other:
        if protected(path, cfg):
            findings.add("BUD-26", manifest.path, "protected other_paths entry " + json.dumps(written))
    if report["budget"]["net_total"] > old_report["budget"]["net_total"]:
        findings.add("BUD-23", config.label, "net package word count increased")
    for path in cfg["exempt"]:
        file = file_arg(tree.root, path)
        if len(WORD.findall(decode(tree.read(file) or b"", path))) > len(WORD.findall(decode(base.read(file) or b"", path))):
            findings.add("BUD-23", path, "exempt file word count increased")
    unplaced = 0
    for path, count in counts.items():
        missed = list(unmatched(old_counts[path].hand_tokens, count.hand_tokens))
        unplaced += len(missed)
        if missed and manifest.deletion:
            findings.add("BUD-25", path, "hand-written token was added or reordered", missed[0])
    claim_changes(base_data, head_data, files, findings)
    roles = {e["path"]: e["role"] for e in cfg["gated"]}
    index = cfg["index"]["path"]
    text_paths = correction_text_paths(cfg)
    before_targets, after_targets = index_targets(base_data, index), index_targets(head_data, index)
    input_kinds = {f.key: kind for kind in EVIDENCE for f in files[kind] if f.key is not None}
    for path in sorted(changed):
        if path == config.key:
            continue
        kind = input_kinds.get(path)
        if manifest.conversion and kind in {"claims", "excerpts", "extract"}:
            findings.add("BUD-26", path, "conversion changed a protected evidence file")
        elif roles.get(path) == "lock":
            lock_changes(path, old_locks.get(path), locks.get(path), manifest, findings)
        elif path in text_paths:
            file = file_arg(tree.root, path)
            left = decode(base.read(file) or b"", path)
            right = decode(tree.read(file) or b"", path)
            targets = before_targets.get(path, {}), after_targets.get(path, {})
            text_changes(path, left, right, targets, manifest, findings, path in roles)
        elif kind in LIST_KEYS:
            if not (kind == "templates" and manifest.conversion):
                data_changes(path, kind, base_data[kind].get(path), head_data[kind].get(path), manifest, findings)
        elif kind == "extract":
            if not manifest.regeneration:
                findings.add("BUD-22", path, "uncovered run extract change")
        elif not manifest.covers_path(path, cfg):
            findings.add("BUD-22", path, "uncovered path change")
    return findings, report, unplaced


def budget_vectors():
    def md(text, templates=(), excerpts=()):
        return count_markdown(text, set(templates), set(excerpts))

    def classes(result, total, **expected):
        return result.words == total and result.classes == Counter(expected)

    vector(1, classes(md("| a | b-c | 54 |"), 7, markup=4, hand=3))
    vector(2, classes(md("3. **Model.** Run it."), 4, markup=1, hand=3))
    vector(3, classes(md("- see [claim:PB-0001], \u201cA b.\u201d [signed:DOC:1] ok", excerpts=("DOC:1",)),
                      7, markup=1, hand=2, citation=1, quoted=3))
    vector(4, classes(md("x <!--g:n-->114<!--/g--> y(<!--g:m-->2<!--/g-->)z", ("n", "m")),
                      3, hand=2, generated=1))
    path = "check.md"
    findings = Findings()
    hygiene("a\u00a0b c".encode("utf-8"), path, findings, (), markdown=True)
    vector(5, md("a\u00a0b c").words == 2, findings.keys() == [("HYG-04", path, 1, 1, None)])

    base = list(enumerate(["a", "b", "c", "d"], 1))
    head = list(enumerate(["a", "B", "c", "x", "d"], 1))
    vector(10, list(line_edits(base, head)) == [("replace", 2, 2), ("insert", 3, 3)],
           line_covered("replace", 2, 2, [(2, 2)]), not line_covered("insert", 3, 3, [(2, 2)]),
           line_covered("insert", 3, 3, [(2, 3)]), line_covered("insert", 3, 3, [(4, 4)]))
    vector(11, classes(md("a <!--g:s-->ran on 12 rows<!--/g--> b", ("s",)), 6, hand=2, generated=4),
           classes(md("a <!--g:s--> 7 <!--/g--> b", ("s",)), 5, hand=2, marker=2, generated=1))
    example = "x\n\nt1\n\ny\n\nz"
    before = mask_text(Markdown(example))[0]
    after = mask_text(Markdown("x\n\ny\n\nz"))[0]
    vector(12, [line for line, _ in before] == [1, 3, 5, 7],
           list(line_edits(before, after)) == [("delete", 3, 3)], line_covered("delete", 3, 3, [(3, 3)]))
    sample = ("# T\n\n- a\n  b\n> c\n```\n| x |\n```\n| h |\n|---|\n| 1 |\n"
              "<!-- gen:begin t1 -->\n7\n<!-- gen:end t1 -->")
    doc = Markdown(sample)
    vector(13, [(b.kind, b.first + 1, b.last) for b in doc.blocks]
           == [("heading", 1, 1), ("blank", 2, 2), ("list", 3, 4), ("paragraph", 5, 5),
               ("fence", 6, 8), ("header", 9, 9), ("separator", 10, 10), ("body", 11, 11),
               ("marker", 12, 12), ("paragraph", 13, 13), ("marker", 14, 14)],
           doc.blocks[3].depth == 1, list(block_regions(doc))[0].contents == ("7",))
    findings = Findings()
    hygiene(b"a b\r\nc\r\n", path, findings, (), cr=True)
    vector(14, physical("a b\r\nc\r\n") == ["a b", "c"], md("a b\r\nc\r\n").words == 3,
           findings.keys() == [("HYG-03", path, 1, 1, None)])

    def quotes(text):
        document = Markdown(text)
        return [q for block in document.blocks for scope, _ in document.quote_scopes(block)
                for q in quotation_spans(scope)]

    q = "\u201cA b.\u201d [signed:DOC:1]"
    vector(15, len(quotes(q + " and \u201cc\u201d")) == 1,
           [normalized(span[3]) for span in quotes("> \u201cA\n> b.\u201d [signed:DOC:1]")] == ["A b."],
           len(quotes("| " + q + " | \u201cA b.\u201d |")) == 1,
           not quotes("\u201cA \u201cb\u201d c.\u201d [signed:DOC:1]"),
           [span[3] for span in quotes('\u201cA "b" c.\u201d [signed:DOC:1]')] == ['A "b" c.'])
    base = md("a b c d").hand_tokens
    vector(20, list(unmatched(base, md("a c d").hand_tokens)) == [],
           list(unmatched(base, md("a c\nb").hand_tokens)) == [2],
           list(unmatched(base, md("A, c.\ne").hand_tokens)) == [2])
    lock = ('{\n  "assessment": "a \\u201cq.\\u201d [signed:DOC:1] b",\n  "last_full_qualification": {\n'
            '    "assessment": "a \\u201cq.\\u201d [signed:DOC:1] b",\n    "tier": "full"\n  },\n  "tier": "full"\n}\n')
    result, _, paragraphs = count_lock(lock, "source.lock", {"DOC:1"})
    vector(23, [line for line, _ in paragraphs] == [2, 4], classes(result, 19, machine=15, hand=2, quoted=2))
    sample = "> <!-- gen:begin t1 -->\n> 7\n> <!-- gen:end t1 -->"
    doc = Markdown(sample)
    vector(27, [b.kind for b in doc.blocks] == ["marker", "paragraph", "marker"], doc.blocks[1].depth == 1,
           doc.prefixes[0] == "> ", list(block_regions(doc))[0].contents == ("> 7",),
           classes(md(sample, ("t1",)), 12, marker=10, generated=2),
           Markdown("- <!-- gen:begin t1 -->").blocks[0].kind == "list",
           classes(md("- <!-- gen:begin t1 -->"), 5, markup=2, hand=3))
    vector(28, not any(quotes(s) for s in ("a\u201d b", "a \u201cb c", "x\u201d [signed:DOC:1] y")),
           classes(md("a\u201d b"), 2, hand=2), classes(md("a \u201cb c"), 3, hand=3),
           classes(md("x\u201d [signed:DOC:1] y", excerpts=("DOC:1",)), 3, hand=2, citation=1))


    sample = ("<!-- gen:begin a -->\nx\n<!-- gen:begin b -->\n7\n<!-- gen:end b -->\n<!-- gen:end a -->\n"
              "p <!--g:c-->1<!--g:d-->2<!--/g--> q<!--/g-->")
    doc = Markdown(sample)
    regions = markdown_regions(doc)[0]
    vector(30, [(r.ident, r.first + 1, r.last + 1, r.contents) for r in regions]
           == [("b", 3, 5, ("7",)), ("d", 7, 7, "2")],
           [b.kind for b in doc.blocks] == ["marker", "paragraph", "marker", "paragraph",
                                             "marker", "marker", "paragraph"],
           classes(md(sample, ("a", "b", "c", "d")), 21, marker=16, generated=1, hand=4))
    # Trailing separators do not prevent recognition; a prefix defect does
    # not undo the extent or cause a nested inline marker to be scanned.
    doc = Markdown("> <!-- gen:begin b --> \t\n<!--g:d-->9<!--/g-->\n<!-- gen:end b -->\t")
    assert [(r.ident, r.contents) for r in markdown_regions(doc)[0]] == [("b", ("<!--g:d-->9<!--/g-->",))]

    nested = "\u201cA \u201cb c.\u201d [signed:DOC:1] d\u201d e"
    failed = "\u201cA b.\u201d x\n\u201cc d\ne [signed:DOC:1 f"
    pointer = "\u201cA \u201cb\u201d c.\u201d [signed:DOC:1]"
    cross = 'a \u201cB <!--g:t-->7<!--/g--> c.\u201d [signed:DOC:1]'
    inside = '<!--g:t-->\u201cB.\u201d [signed:DOC:1]<!--/g-->'

    def overlap(text):
        spans = quotes(text)
        regions = markdown_regions(Markdown(text))[0]
        return len(spans) == len(regions) == 1 and spans[0][0] < regions[0].inline[3] and regions[0].inline[0] < spans[0][1]

    vector(31, [normalized(span[3]) for span in quotes(nested)] == ['A "b c.'],
           classes(md(nested, excerpts=("DOC:1",)), 6, quoted=4, hand=2),
           not quotes(failed) and not list(signed_tokens(failed, [])),
           not quotes(pointer) and [m[1] for m in signed_tokens(pointer, [])] == ["DOC:1"],
           overlap(cross) and classes(md(cross, ("t",), ("DOC:1",)), 5, hand=1, quoted=3, generated=1),
           overlap(inside) and classes(md(inside, ("t",), ("DOC:1",)), 2, generated=2))
    assert not md("\u201cA [signed:DOC:9] b.\u201d [signed:DOC:1]", excerpts=("DOC:1",)).unknown
    assert not md("<!-- gen:begin b -->\n\u201cA b.\u201d [signed:DOC:9]\n<!-- gen:end b -->", ("b",)).unknown
    assert counted_paragraph("a <!--g:t--> x <!--/g--> b", 1, set()).classes == Counter(hand=5)

    quote = md("a \u201cB c.\u201d [signed:DOC:9] d")
    bare = md("a [signed:DOC:9] d")
    inline = md("x <!--g:zz-->7 8<!--/g--> y")
    block = md("<!-- gen:begin zz -->\n7 8\n<!-- gen:end zz -->")
    prefixed = md("> a \u201cB\n> c.\u201d [signed:DOC:9] d")
    vector(34, classes(quote, 5, hand=5) and quote.unknown == [(1, "DOC:9")],
           classes(bare, 3, hand=2, citation=1) and bare.unknown == [(1, "DOC:9")],
           classes(inline, 4, hand=4) and inline.unknown == [(1, "zz")],
           classes(block, 10, hand=10) and block.unknown == [(1, "zz")],
           classes(prefixed, 7, hand=5, markup=2) and prefixed.unknown == [(2, "DOC:9")])
    malformed = md("<!--g:zz--> outside <!--g:t-->ok<!--/g-->\n<!--/g-->", ("t",))
    assert classes(malformed, 4, marker=2, generated=1, hand=1) and not malformed.unknown

    base_text = ("a\n<!-- gen:begin t -->\n1\n<!-- gen:end t -->\nb <!--g:u-->2<!--/g--> c\n"
                 "d <!--g:u-->2<!--/g-->\ne")
    head_text = ("a\n<!-- gen:begin t -->\n9\n<!-- gen:end t -->\nd <!--g:u-->5<!--/g-->\ne\n"
                 "<!-- gen:begin t -->\n9\n<!-- gen:end t -->")
    before, _ = mask_text(Markdown(base_text))
    after, _ = mask_text(Markdown(head_text))
    manifest = Manifest(False, False, False, defaultdict(list), defaultdict(set), [], "manifest.json")
    found = Findings()
    text_changes(path, base_text, head_text, ({}, {}), manifest, found, False)
    record_changes = found.keys()
    manifest.spans[path].extend(((5, 5), (7, 7)))
    manifest.named["template"].update(("t", "u"))
    clean = Findings()
    text_changes(path, base_text, head_text, ({}, {}), manifest, clean, False)

    index = "index.md"
    left = "| id | n |\n|---|---|\n| k1 | 5 |"
    right = left + "\n| k1 x | 6 |"
    targets = {("k1", 1): "index-t"}
    cells = Findings()
    text_changes(index, left, right, (targets, targets), manifest, cells, False)
    manifest.spans[index].append((4, 4))
    text_changes(index, left, right, (targets, targets), manifest, clean, False)
    vector(35, [i for i, _ in before] == [1, 2, 4, 5, 6, 7],
           [i for i, _ in after] == [1, 2, 4, 5, 6, 7, 9],
           record_changes == [("BUD-22", path, 5, 5, None), ("BUD-22", path, 7, 7, None),
                              ("BUD-22", path, 2, 2, "t"), ("BUD-22", path, 5, 5, "u")],
           cells.keys() == [("BUD-22", index, 3, 3, None)], not clean.items,
           line_covered("insert", 7, 7, [(8, 8)]), line_covered("insert", 3, 3, [(3, 3)]))

    # With a unique target on both sides, mask the whole last cell even
    # without a closing pipe. Name the change from head, then from base.
    open_left = "| id | n |\n|---|---|\n| k1 | 5  "
    open_right = "| id | n |\n|---|---|\n| k1 | 6 "
    new_targets = {("k1", 1): "index-head"}
    for current, ident in ((new_targets, "index-head"), ({}, "index-t")):
        found = Findings()
        text_changes(index, open_left, open_right, (targets, current), manifest, found, False)
        assert found.keys() == [("BUD-22", index, 3, 3, ident)]


    base = md("a b c d").hand_tokens
    left = "a x c y b".split()
    right = "b a c".split()
    missing_left = list(unmatched(base, md("\n".join(left)).hand_tokens))
    missing_right = list(unmatched(base, md("\n".join(right)).hand_tokens))
    vector(36, missing_left[0] == 2, [left[i - 1] for i in missing_left] == ["x", "y", "b"],
           missing_right[0] == 2, [right[i - 1] for i in missing_right] == ["a"])


def budget_parser():
    parser = parser_for(TOOL, "Count package words, check committed text or audit a correction.",
                        ("check", "report", "correction"))
    parser.add_argument("--deny-file", metavar="FILE", help="check: one literal per line to deny")
    parser.add_argument("--manifest", metavar="FILE", help="correction: authorized findings and locations")
    bases = parser.add_mutually_exclusive_group()
    bases.add_argument("--base", metavar="REV", help="correction: base commit in a clean git tree")
    bases.add_argument("--base-dir", metavar="DIR", help="correction: base directory without git")
    return parser


def execute(args, note_):
    require(args.mode is not None, "a mode is required")
    require(args.mode == "check" or args.deny_file is None, "--deny-file requires check")
    require(args.mode == "correction" or not any((args.manifest, args.base, args.base_dir)),
            "--manifest and base options require correction")
    root = absolute_path(args.root)
    require(root.is_dir(), "root is not a directory")
    tree = Tree(root)
    config = config_file(root, args)
    head_cfg = validate_config(json_data(decode(config.read(), config.label), config.label))
    check_evidence_options(root, head_cfg, args)
    if args.mode == "correction":
        require(args.manifest and (args.base or args.base_dir), "correction needs --manifest and --base or --base-dir")
        if args.base is not None:
            base = GitTree(root, args.base)
        else:
            base_dir = absolute_path(args.base_dir)
            require(base_dir.is_dir(), "base directory does not exist")
            base = DirectoryBase(root, base_dir)
        cfg = validate_config(json_data(decode(base.read(config, False), config.label), config.label))
        check_evidence_options(root, cfg, args)
        files = evidence_files(root, cfg, args, args.strict, note_)
        require_files(files)
        manifest_file = file_arg(root, args.manifest, True)
        manifest = read_manifest(manifest_file.read(), manifest_file.label, cfg)
        inputs = [config] + [file for group in files.values() for file in group]
        external = [file for file in inputs if file.key is None]
        return correction(tree, base, cfg, config, files, manifest, base.changed(external))
    head_files = evidence_files(root, head_cfg, args, args.strict, note_)
    require_files(head_files)
    data = load_data(tree, head_files)
    report, counts, locks, missing = aggregate(tree, head_cfg, data)
    if args.mode == "report":
        return Findings(), report, None
    if args.deny_file is None:
        if note_:
            note_("HYG-02 skipped without --deny-file")
        deny = ()
    else:
        deny_file = file_arg(root, args.deny_file, True)
        deny = tuple(line for line in physical(decode(deny_file.read(), deny_file.label)) if line)
    return check_findings(tree, head_cfg, config.label, report, counts, locks, missing, deny), report, None


def fixture_tree(root, cfg, doc, markdown, claims=()):
    put(root, CONFIG, cfg)
    put(root, doc, markdown)
    if cfg["evidence"]["claims"]:
        put(root, cfg["evidence"]["claims"], {"schema": 1, "prefix": "PB", "claims": list(claims)})
    if cfg["evidence"]["templates"]:
        put(root, cfg["evidence"]["templates"],
            {"schema": 1, "templates": [{"id": "n", "class": "count", "paths": [doc], "text": "{{ count() }}"}]})


def fixture_manifest(doc):
    return {"schema": 1, "correction": "proof-01", "scope": "correction", "allow_regeneration": False,
            "deletion_only": False, "findings": [{"id": "proof", "tier": "editorial", "quote": "DOC:1",
                                                 "locations": [{"path": doc, "lines": "1-2"}]}],
            "other_paths": [], "rules": {"ignored": True}}


def correction_config_fixtures(temp):
    cfg = fixture_config()
    doc = cfg["gated"][0]["path"]
    cfg["gated"] = cfg["gated"][:1]
    cfg["evidence"] = dict.fromkeys(EVIDENCE)
    base, root = temp / "base", temp / "head"
    for tree in (base, root):
        fixture_tree(tree, cfg, doc, "steady light\n")
    put(temp, "manifest.json", fixture_manifest(doc))
    args = ["correction", "--root", str(root), "--base-dir", str(base), "--format", "json",
            "--manifest", str(temp / "manifest.json")]

    check_cli(args, fixture="ER-34 unchanged config")
    changed = dict(cfg, evidence=dict(cfg["evidence"], extract="missing.json"),
                   budget=dict(cfg["budget"], package_max=0))
    put(root, CONFIG, changed)
    check_cli(args, [expected_finding("BUD-26", CONFIG, "configuration changed")], fixture="ER-34 changed config")
    put(root, CONFIG, cfg)
    put(base, CONFIG, changed)
    check_cli(args, status=2, fixture="ER-34 missing file", stderr_contains="error: missing file missing.json")

    put(base, CONFIG, {})
    check_cli(args, status=2, fixture="ER-34 invalid base config")
    (base / CONFIG).unlink()
    check_cli(args, status=2, fixture="ER-34 absent base config")
    put(base, CONFIG, cfg)
    put(root, CONFIG, {})
    check_cli(args, status=2, fixture="ER-34 invalid head config")
    put(root, CONFIG, cfg)

    # The option values are outside the head root, even though they happen
    # to lie under --base-dir. They are not base-only changes.
    put(base, "opt-config.json", dict(cfg, budget=dict(cfg["budget"], package_max=3)))
    put(base, "opt-claims.json", {"schema": 1, "prefix": "PB", "claims": [
        {"id": "PB-0001", "status": "active", "assertion": "Steady.", "pointers": []},
    ]})
    opts = ["--config", str(base / "opt-config.json"), "--claims", str(base / "opt-claims.json")]
    check_cli(args + opts, fixture="ER-34 option outside root", stderr_contains="3/3 words")


def correction_scope_fixture(temp):
    cfg = fixture_config()
    cfg["gated"] = cfg["gated"][:4]
    cfg["evidence"] = dict.fromkeys(EVIDENCE)
    one, two, mixed, removed = (entry["path"] for entry in cfg["gated"])
    base, root = temp / "base", temp / "head"
    for tree in (base, root):
        old = tree == base
        fixture_tree(tree, cfg, one, "a b c d spare" if old else "a\nx\nc\ny\nb")
        put(tree, two, "a b c d" if old else "b\na\nc")
        put(tree, mixed, "[signed:DOC:9]\n~~~\na\u00a0b")
    put(base, removed, "removed text")
    manifest = fixture_manifest(one)
    manifest["scope"] = "conversion"
    command = ["--root", str(root), "--format", "json"]
    args = ["correction"] + command + ["--base-dir", str(base), "--manifest", str(temp / "manifest.json")]
    for deletion_only in (False, True):
        manifest["deletion_only"] = deletion_only
        put(temp, "manifest.json", manifest)
        expected = [expected_finding("BUD-25", path, "hand-written token was added or reordered", 2)
                    for path in (one, two)] if deletion_only else []
        check_cli(args, expected, fixture="VEC-36 correction modes",
                  stderr_contains="[evidence-budget] 4 unplaced head token(s)\n")

    # The same file conditions are real findings in check, not correction.
    check_cli(["check"] + command, [
        expected_finding("BUD-05", removed, "gated file is missing"),
        expected_finding("BUD-06", mixed, "unknown template or excerpt id", 1, "DOC:9"),
        expected_finding("LEX-90", mixed, "unterminated fence", 2),
        expected_finding("HYG-04", mixed, "invisible character in gated text", 3),
    ], fixture="VEC-36 check modes")


def correction_vector_changes(path, before, after, *, targets=None, lines=(), named=(), regeneration=False):
    manifest = Manifest(False, regeneration, False, defaultdict(list, {path: list(lines)}),
                        defaultdict(set, {"template": set(named)}), [], "manifest.json")
    findings = Findings()
    text_changes(path, before, after, (targets or {}, targets or {}), manifest, findings, True)
    return findings.keys()


def budget_round4_vectors(root):
    path = "check.md"

    def counts(text, **classes):
        result = count_markdown(text, {"a"}, set())
        return result.words == sum(classes.values()) and result.classes == Counter(classes)

    def blocks(doc):
        return [(b.kind, b.first + 1, b.last) for b in doc.blocks]

    def kept(doc):
        return [line for line, _ in mask_text(doc)[0]]

    # ER-36: a closed fence is still block-region content for BUD-22.
    balanced = "<!-- gen:begin a -->\nx\n```\n<!-- gen:end a -->\n```\ny\n<!-- gen:end a -->"
    unclosed = "<!-- gen:begin a -->\n```\n<!-- gen:end a -->"
    first, second = Markdown(balanced), Markdown(unclosed)
    cfg = fixture_config()
    gated = cfg["gated"][0]["path"]
    templates = cfg["evidence"]["templates"]
    cfg["gated"] = cfg["gated"][:1]
    cfg["evidence"] = dict.fromkeys(EVIDENCE)
    cfg["evidence"]["templates"] = templates
    fixture_tree(root, cfg, gated, unclosed)
    put(root, templates, {"schema": 1, "templates": [
        {"id": "a", "class": "scope", "paths": [gated], "text": "{{ count() }}"},
    ]})
    check_cli(["check", "--root", str(root), "--format", "json"],
              [expected_finding("LEX-90", gated, "unterminated fence", 2)], fixture="VEC-37 unclosed fence")
    vector(37, blocks(first) == [("marker", 1, 1), ("paragraph", 2, 2), ("fence", 3, 5),
                                 ("paragraph", 6, 6), ("marker", 7, 7)],
           list(block_regions(first)) == [Region("a", 0, 6, ("x", "```", "<!-- gen:end a -->", "```", "y"))],
           kept(first) == [1, 7], counts(balanced, marker=8, generated=2, hand=6),
           blocks(second) == [("marker", 1, 1), ("fence", 2, 3)] and not list(block_regions(second)),
           counts(unclosed, marker=4, hand=5))

    # ER-38: marker-line and content changes have independent coverage.
    before = "a\nb <!--g:t-->7<!--/g--> c\nd"
    after = "a\n<!-- gen:begin t -->\n7\n<!-- gen:end t -->\nd"
    left_kept, right_kept = kept(Markdown(before)), kept(Markdown(after))
    line_change = ("BUD-22", path, 2, 2, None)
    content_change = ("BUD-22", path, 2, 2, "t")
    changes = correction_vector_changes(path, before, after)
    named_line = correction_vector_changes(path, before, after, lines=[(2, 2)])
    named_region = correction_vector_changes(path, before, after, named=["t"])
    regenerated = correction_vector_changes(path, before, after, lines=[(2, 2)], regeneration=True)
    before = "<!-- gen:begin t -->\n7\n<!-- gen:end t -->\ne"
    after = "> <!-- gen:begin t -->\n> 7\n> <!-- gen:end t -->\ne"
    replaced = ("BUD-22", path, 1, 3, None)
    content = ("BUD-22", path, 1, 1, "t")
    vector(39, left_kept == [1, 2, 3] and right_kept == [1, 2, 4, 5],
           changes == [line_change, content_change], named_line == [content_change], named_region == [line_change],
           not regenerated, kept(Markdown(before)) == kept(Markdown(after)) == [1, 3, 4],
           correction_vector_changes(path, before, after) == [replaced, content],
           correction_vector_changes(path, before, after, lines=[(1, 3)]) == [content],
           all(correction_vector_changes(path, before, after, lines=[(i, i)]) == [replaced, content]
               for i in (1, 3)))
    empty_block = "<!-- gen:begin t -->\n<!-- gen:end t -->"
    empty_inline = "<!--g:t--><!--/g-->"
    prefixed_empty_block = "> <!-- gen:begin t -->\n> <!-- gen:end t -->"
    assert correction_vector_changes(path, empty_block, prefixed_empty_block) == [("BUD-22", path, 1, 2, None)]
    assert correction_vector_changes(path, empty_inline, empty_block) == [("BUD-22", path, 1, 1, None), content]
    markers_only = "> <!-- gen:begin t -->\n7\n> <!-- gen:end t -->\ne"
    content_only = "<!-- gen:begin t -->\n> 7\n<!-- gen:end t -->\ne"
    assert correction_vector_changes(path, before, markers_only) == [replaced]
    assert correction_vector_changes(path, before, content_only) == [content]

    q = "a \u201cB\n> c.\u201d [signed:DOC:1] d\n  > e"
    paragraph = JsonParagraph(q)
    scan, offsets = paragraph.quote_text()
    spans = list(quotation_spans(scan))
    prefix_positions = [base + i for line, base, end in paragraph.lines for i in range(end) if line[i] == ">"]
    covered = [part for a, b, _, _ in spans for part in original_spans(offsets, a, b)]
    counted = counted_paragraph(q, 2, {"DOC:1"}, set())
    unknown = counted_paragraph(q, 2, set(), set())
    raw_lock = json.dumps({"assessment": q, "last_full_qualification": {"assessment": "plain"}},
                          sort_keys=True, indent=2) + "\n"
    lock, _, _ = count_lock(raw_lock, "lock", {"DOC:1"})
    vector(40, len(paragraph.lines) == 3 and len(spans) == 1 and normalized(spans[0][3]) == "B c.",
           len(prefix_positions) == 2 and not any(a <= p < b for p in prefix_positions for a, b in covered),
           counted.words == 8 and counted.classes == Counter(hand=3, quoted=3, markup=2),
           counted.hand_tokens == [("a", 2), ("d", 2), ("e", 2)],
           all(lock.classes[key] == counted.classes[key] for key in CLASSES if key != "machine"),
           unknown.classes == Counter(hand=6, markup=2) and unknown.unknown == [(2, "DOC:1")])
    sample = ("> \u201cOuter\r\n> ```\r\n> # H\n> | x |\n> - item\n> <!-- gen:begin t -->\n"
              ">\n\n> end.\u201d [signed:DOC:1]\n")
    paragraph = JsonParagraph(sample)
    assert len(paragraph.lines) == 9
    scan, _ = paragraph.quote_text()
    assert scan == "\u201cOuter\n```\n# H\n| x |\n- item\n<!-- gen:begin t -->\nend.\u201d [signed:DOC:1]"
    for markers in (None, {"t"}):
        result = counted_paragraph(sample, 2, {"DOC:1"}, markers)
        assert result.classes == Counter(markup=8, quoted=result.words - 8) and result.fence is None
    result = counted_paragraph("> <!--g:t-->a\r\n> b<!--/g-->\n", 2, set(), {"t"})
    assert result.classes == Counter(markup=2, hand=2)

    # ER-40: paired cells erase markers from the line and from region pairing.
    targets = {("k1", 1): "x"}
    header = "| id | n |\n|---|---|"
    base = header + "\n| k1 | <!--g:u-->5<!--/g--> |\np <!--g:u-->1<!--/g-->"
    head = header + "\n| k1 | 5 |\np <!--g:u-->1<!--/g-->"
    bdoc, hdoc = Markdown(base), Markdown(head)
    bmasked, bregions = mask_text(bdoc, resolved_cells(bdoc, targets).values())
    hmasked, hregions = mask_text(hdoc, resolved_cells(hdoc, targets).values())
    cell_change = ("BUD-22", path, 3, 3, "x")
    first_part = (bmasked == hmasked and [i for i, _ in bmasked] == [1, 2, 3, 4]
                  and bmasked[2] == (3, "| k1 ||") and dict(bregions) == dict(hregions) == {"u": [("1", 4)]}
                  and correction_vector_changes(path, base, head, targets=targets) == [cell_change]
                  and correction_vector_changes(path, base, head, targets=targets, named=["u"]) == [cell_change]
                  and not correction_vector_changes(path, base, head, targets=targets, named=["x"])
                  and not correction_vector_changes(path, base, head, targets=targets, regeneration=True))

    head = header + "\n| k1 | <!--g:u-->6<!--/g--> |\n| k1 x | 7 |\np <!--g:u-->1<!--/g-->"
    hdoc = Markdown(head)
    bmasked, bregions = mask_text(bdoc)
    hmasked, hregions = mask_text(hdoc)
    inserted = ("BUD-22", path, 3, 3, None)
    inline = ("BUD-22", path, 3, 3, "u")
    second_part = (not resolved_cells(hdoc, targets)
                   and bmasked[2] == hmasked[2] == (3, "| k1 | <!--g:u--><!--/g--> |")
                   and bregions["u"] == [("5", 3), ("1", 4)] and hregions["u"] == [("6", 3), ("1", 5)]
                   and correction_vector_changes(path, base, head, targets=targets) == [inserted, inline]
                   and all(correction_vector_changes(path, base, head, targets=targets, lines=[(i, i)]) == [inline]
                           for i in (3, 4))
                   and correction_vector_changes(path, base, head, targets=targets, named=["u"]) == [inserted]
                   and correction_vector_changes(path, base, head, targets=targets, regeneration=True) == [inserted])

    base = header + "\n<!-- gen:begin t -->\n| k1 | 5 |\n<!-- gen:end t -->"
    head = header + "\n<!-- gen:begin t -->\n| k1 | 6 |\n<!-- gen:end t -->"
    bdoc, hdoc = Markdown(base), Markdown(head)
    bmasked, bregions = mask_text(bdoc, resolved_cells(bdoc, targets).values())
    hmasked, hregions = mask_text(hdoc, resolved_cells(hdoc, targets).values())
    block = ("BUD-22", path, 3, 3, "t")
    cell = ("BUD-22", path, 4, 4, "x")
    third_part = (bmasked == hmasked and [i for i, _ in bmasked] == [1, 2, 3, 5]
                  and bregions["t"] == [(("| k1 | 5 |",), 3)] and hregions["t"] == [(("| k1 | 6 |",), 3)]
                  and correction_vector_changes(path, base, head, targets=targets) == [block, cell]
                  and correction_vector_changes(path, base, head, targets=targets, lines=[(1, 5)]) == [block, cell]
                  and correction_vector_changes(path, base, head, targets=targets, named=["x"]) == [block]
                  and correction_vector_changes(path, base, head, targets=targets, named=["t"]) == [cell]
                  and not correction_vector_changes(path, base, head, targets=targets, regeneration=True))
    vector(41, first_part, second_part, third_part)
    unpartnered = head.replace(" t -->", " another -->")
    assert correction_vector_changes(path, base, unpartnered, targets=targets, lines=[(3, 5)]) == [cell]



def budget_rule_fixtures(root):
    """Exercise rule alternatives through the complete serialized CLI result."""
    cfg = fixture_config()
    doc, lock = cfg["gated"][0]["path"], cfg["records"]["lock"]
    procedure = next(entry for entry in cfg["gated"] if entry["role"] == "procedure")
    cfg["gated"] = [cfg["gated"][0], cfg["gated"][-1]]
    claim_path = cfg["evidence"]["claims"]
    excerpt_path = cfg["evidence"]["excerpts"][0]
    template_path = cfg["evidence"]["templates"]
    extract = cfg["evidence"]["extract"]
    index = cfg["index"]["path"]
    exempt = cfg["exempt"][0]
    pkg = cfg["package"]
    ev = str(PurePosixPath(claim_path).parent)
    manifest_key = "<manifest>"
    unknown = "unknown template or excerpt id"
    invisible = "invisible character in gated text"
    cr = "file contains a CR byte"
    miss = "uncovered "
    serial = 0
    book = FixtureBook("b")

    def lock_text(top="one", nested="one", tier="full", nested_tier="full"):
        return json.dumps({"assessment": top, "tier": tier,
                           "last_full_qualification": {"assessment": nested, "tier": nested_tier}},
                          sort_keys=True, indent=2) + "\n"

    def claim(assertion="Steady.", status="active", **fields):
        return dict({"id": "PB-0001", "assertion": assertion, "status": status, "pointers": []}, **fields)

    def claims(*rows, prefix="PB"):
        return {"schema": 1, "prefix": prefix, "claims": list(rows)}

    def excerpts(**values):
        return dict({"schema": 1, "documents": [], "excerpts": [], "terms": []}, **values)

    def templates(*rows):
        return {"schema": 1, "templates": list(rows)}

    common = {CONFIG: cfg, doc: "steady light\n", lock: lock_text(), index: "# Catalog\n",
              exempt: "dim light\n", claim_path: claims(), excerpt_path: excerpts(),
              template_path: templates(), extract: {"schema": 1}}

    def f(rule, path, message, line=1, ident=None, end=None):
        return expected_finding(rule, path, message, line, ident, end)

    def write_tree(path, changes):
        for name, value in {**common, **changes}.items():
            if value is not None:
                put(path, name, value)

    def check_pair(expected, bad, good, *, deny=None, strict=True, vector_number=None, clean_regression=False):
        nonlocal serial
        serial += 1
        current = root / str(serial)
        for version, changes, findings in (("bad", bad, expected), ("good", good, [])):
            work = current / version
            write_tree(work, changes)
            args = ["check", "--root", str(work), "--format", "json"] + (["--strict"] if strict else [])
            if deny is not None:
                put(current, "deny.lst", deny)
                args += ["--deny-file", str(current / "deny.lst")]
            if clean_regression:
                check_cli(args, fixture=f"b{serial:03d}-{version}")
            else:
                book.run(serial, version, args, findings, expected, vector_number)

    def manifest(*, locations=(), regeneration=False, deletion=False, other=(), conversion=False):
        return {"schema": 1, "correction": "fixture", "scope": "conversion" if conversion else "correction",
                "allow_regeneration": regeneration, "deletion_only": deletion,
                "findings": [{"id": "fix", "tier": "editorial", "locations": list(locations)}],
                "other_paths": list(other)}

    def correction_pair(expected, old, bad, good, bad_manifest=None, good_manifest=None, *, token_count=None):
        nonlocal serial
        serial += 1
        current = root / str(serial)
        before = current / "base"
        manifest_file = current / "manifest.json"
        write_tree(before, old)
        for version, changes, m, findings in (("bad", bad, bad_manifest, expected), ("good", good, good_manifest, [])):
            work = current / version
            write_tree(work, changes)
            put(current, "manifest.json", manifest() if m is None else m)
            args = ["correction", "--root", str(work), "--base-dir", str(before), "--strict", "--format", "json",
                    "--manifest", str(manifest_file)]
            findings = [dict(row, path=str(manifest_file)) if row["path"] == manifest_key else row for row in findings]
            summary = None
            if token_count is not None:
                summary = f"[evidence-budget] {token_count[version == 'good']} unplaced head token(s)\n"
            book.run(serial, version, args, findings, expected, stderr_contains=summary)

    check_pair([f("BUD-03", CONFIG, "package word count 3 exceeds 2")],
               {CONFIG: dict(cfg, budget=dict(cfg["budget"], package_max=2))},
               {CONFIG: dict(cfg, budget=dict(cfg["budget"], package_max=3))})
    check_pair([f("BUD-04", doc, "file word count 2 exceeds 1")],
               {CONFIG: dict(cfg, budget=dict(cfg["budget"], file_max={doc: 1}))},
               {CONFIG: dict(cfg, budget=dict(cfg["budget"], file_max={doc: 2}))})
    # X01 and EXTRA-1: aliases get the same class, path, count and ceiling.
    dotted = dict(cfg, gated=[dict(cfg["gated"][0], path="./" + doc), cfg["gated"][-1]])
    check_pair([f("BUD-04", doc, "file word count 2 exceeds 1")],
               {CONFIG: dict(dotted, budget=dict(cfg["budget"], file_max={"./" + doc: 1}, package_max=3))},
               {CONFIG: dict(dotted, budget=dict(cfg["budget"], file_max={"./" + doc: 2}, package_max=3))})
    check_pair([f("HYG-04", doc, invisible)], {CONFIG: dotted, doc: "a\u200bb"}, {CONFIG: dotted, doc: "a-b"})
    check_pair([f("BUD-06", doc, unknown, ident="DOC:9")],
               {CONFIG: dotted, doc: "[signed:DOC:9]"}, {CONFIG: dotted, doc: "DOC:9"})
    # X05: the tab is a separator, and a table's pipe is the first physical word.
    one_word = dict(cfg, budget=dict(cfg["budget"], file_max={doc: 1}))
    check_pair([f("BUD-04", doc, "file word count 2 exceeds 1")], {CONFIG: one_word, doc: "\t1x go"},
               {CONFIG: one_word, doc: "\t1. go"})
    four_words = dict(cfg, budget=dict(cfg["budget"], file_max={doc: 4}))
    check_pair([f("BUD-04", doc, "file word count 5 exceeds 4")], {CONFIG: four_words, doc: "| 1. a b c d |"},
               {CONFIG: four_words, doc: "| 1. a b c |"})

    with_markup = dict(cfg, budget=dict(cfg["budget"], file_max={doc: 1}, count_markup=True))
    check_pair([f("BUD-04", doc, "file word count 2 exceeds 1")], {CONFIG: with_markup, doc: "- go"},
               {CONFIG: with_markup, doc: "go"})

    check_pair([f("BUD-05", doc, "gated file is missing")], {doc: None}, {})
    for ext in (".md", ".txt"):
        new_path = pkg + "/extra" + ext
        check_pair([f("BUD-05", new_path, "package text file is not gated or exempt")],
                   {new_path: "word"}, {new_path: "word", CONFIG: dict(cfg, exempt=[*cfg["exempt"], new_path])})

    registered_template = {"id": "known", "class": "scope", "paths": [doc], "text": "{{ count() }}"}
    for bad, good in (("<!--g:missing-->7<!--/g-->", "<!--g:known-->7<!--/g-->"),
                      ("<!-- gen:begin missing -->\n7\n<!-- gen:end missing -->",
                       "<!-- gen:begin known -->\n7\n<!-- gen:end known -->")):
        template_data = templates(registered_template)
        check_pair([f("BUD-06", doc, unknown, ident="missing")],
                   {doc: bad, template_path: template_data}, {doc: good, template_path: template_data})
    excerpt_data = excerpts(excerpts=[{"id": "DOC:1", "text": "Green."}])
    for form in ("Read [signed:DOC:{}].", "Read \u201cGreen.\u201d [signed:DOC:{}]."):
        bad, good = form.format(9), form.format(1)
        check_pair([f("BUD-06", doc, unknown, ident="DOC:9")],
                   {doc: bad, excerpt_path: excerpt_data}, {doc: good, excerpt_path: excerpt_data})
        check_pair([],
                   {claim_path: claims(claim(bad)), excerpt_path: excerpt_data},
                   {claim_path: claims(claim(good)), excerpt_path: excerpt_data}, clean_regression=True)

    for tag, left, right, line, cover in (
        ("replace", "a\nb", "a\nc", 2, "2"),
        ("delete", "a\nb", "a", 2, "2"),
        ("insert", "a\nb", "a\nx\nb", 1, "2"),
    ):
        # A compensating, named shortening keeps the net word test orthogonal.
        base = {doc: left, lock: lock_text(top="two words")}
        head = {doc: right, lock: lock_text(top="one")}
        assessment = {"path": lock, "assessment": True}
        correction_pair([f("BUD-22", doc, miss + "text " + tag, line)], base, head, head,
                        manifest(locations=[assessment]),
                        manifest(locations=[assessment, {"path": doc, "lines": cover}]))
    for left, right, head_line in (
        ("p <!--g:known-->1<!--/g-->", "p <!--g:known-->2<!--/g-->", 1),
        ("lead\n<!-- gen:begin known -->\n1\n<!-- gen:end known -->",
         "lead\n<!-- gen:begin known -->\n2\n<!-- gen:end known -->", 2),
    ):
        a = {doc: left, template_path: templates(registered_template)}
        b = {doc: right, template_path: templates(registered_template)}
        correction_pair([f("BUD-22", doc, miss + "region content change", head_line, "known")], a, b, b,
                        good_manifest=manifest(regeneration=True) if head_line == 2 else
                        manifest(locations=[{"template": "known"}]))
    index_template = {"id": "index-fixture", "class": "index", "text": "{{ lock:date }}",
                      "target": {"path": index, "key": "k", "cell": 1}}
    a = {index: "| Key | N |\n|---|---|\n| k | 1 |", template_path: templates(index_template)}
    b = dict(a)
    b[index] = a[index].replace("1", "2")
    correction_pair([f("BUD-22", index, miss + "index cell change", 3, "index-fixture")], a, b, b,
                    good_manifest=manifest(locations=[{"template": "index-fixture"}]))
    for head, line, message, covers in (
        (lock_text(top="two"), 2, "lock assessment change", manifest(locations=[{"path": lock, "assessment": True}])),
        (lock_text(nested="two"), 4, "lock assessment change", manifest(locations=[{"path": lock, "assessment": True}])),
        (lock_text(tier="quick"), 1, "lock key change", manifest(regeneration=True)),
        (lock_text(nested_tier="quick"), 1, "last-full qualification key change", manifest(regeneration=True)),
    ):
        correction_pair([f("BUD-22", lock, miss + message, line)], {}, {lock: head}, {lock: head},
                        good_manifest=covers)

    for path, kind, ident, line, before, after in (
        (claim_path, "claim", "PB-0001", 6, claims(), claims(claim(status="retired"))),
        (template_path, "template", "known", 1, templates(registered_template), templates()),
        (excerpt_path, "document", "DOC", 5, excerpts(documents=[{"id": "DOC", "title": "Old"}]),
         excerpts(documents=[{"id": "DOC", "title": "New"}])),
        (excerpt_path, "excerpt", "DOC:1", 6, excerpts(excerpts=[{"id": "DOC:1", "text": "Old"}]),
         excerpts(excerpts=[{"id": "DOC:1", "text": "New"}])),
        (excerpt_path, "term", "light", 7, excerpts(terms=[{"term": "light", "excerpts": []}]),
         excerpts(terms=[{"term": "light", "excerpts": ["DOC:1"]}])),
    ):
        correction_pair([f("BUD-22", path, miss + "evidence entry change", line, ident)], {path: before},
                        {path: after}, {path: after}, good_manifest=manifest(locations=[{kind: ident}]))
    correction_pair([f("BUD-22", claim_path, miss + "change outside entry lists")],
                    {claim_path: claims(claim())}, {claim_path: claims(claim(), prefix="ALT")}, {claim_path: claims(claim())},
                    manifest(locations=[{"claim": "PB-0001"}]), manifest(locations=[{"claim": "PB-0001"}]))
    change = {extract: {"schema": 1, "payload": "changed"}}
    correction_pair([f("BUD-22", extract, miss + "run extract change")], {}, change, change,
                    good_manifest=manifest(regeneration=True))
    change = {"src/fixture.txt": "updated"}
    correction_pair([f("BUD-22", "src/fixture.txt", miss + "path change")], {}, change, change,
                    good_manifest=manifest(other=["src/fixture.txt"]))

    line_one = {"path": doc, "lines": "1"}
    correction_pair([f("BUD-23", CONFIG, "net package word count increased")], {},
                    {doc: "steady bright light"}, {doc: "bright light"}, manifest(locations=[line_one]),
                    manifest(locations=[line_one]))
    line_exempt = {"path": exempt, "lines": "1"}
    correction_pair([f("BUD-23", exempt, "exempt file word count increased")], {},
                    {exempt: "very dim light"}, {exempt: "dim light"}, manifest(locations=[line_exempt]),
                    manifest(locations=[line_exempt]))
    name = {"claim": "PB-0001"}
    both = manifest(locations=[line_one, name])
    correction_pair([f("BUD-24", claim_path, "active registry entries increased")], {},
                    {doc: "steady", claim_path: claims(claim())},
                    {doc: "steady", claim_path: claims(claim(status="retired"))}, both, both)
    deletion = manifest(locations=[line_one], deletion=True)
    correction_pair([f("BUD-25", doc, "hand-written token was added or reordered")], {},
                    {doc: "light steady\n"}, {doc: "steady light\n"}, deletion, deletion)
    current = root / "subsequence"
    write_tree(current / "base", {})
    write_tree(current / "head", {doc: "light"})
    put(current, "manifest.json", deletion)
    check_cli(["correction", "--root", str(current / "head"), "--base-dir", str(current / "base"),
               "--manifest", str(current / "manifest.json"), "--strict", "--format", "json"],
              fixture="R4-11 removed token leaves a subsequence")
    for path, old, bad, good, coverage, line in (
        (lock, lock_text(top="alpha"), lock_text(top=">beta"), lock_text(top=">alpha"),
         {"path": lock, "assessment": True}, 2),
        (doc, "alpha", ">beta", ">alpha", line_one, 1),
    ):
        deleting = manifest(locations=[coverage], deletion=True)
        correction_pair([f("BUD-25", path, "hand-written token was added or reordered", line)], {path: old},
                        {path: bad}, {path: good}, deleting, deleting, token_count=(1, 0))

    correction_pair([f("BUD-26", CONFIG, "configuration changed")], {},
                    {CONFIG: dict(cfg, budget=dict(cfg["budget"], status="confirmed"))}, {})
    for path in (doc, index, ev + "/extra.json", pkg + "/extra.md", pkg + "/extra.txt", pkg + "/", *TOOLS):
        correction_pair([f("BUD-26", manifest_key, "protected other_paths entry " + json.dumps(path))],
                        {}, {}, {}, manifest(other=[path]), manifest(other=[cfg["records"]["sensitivity"]]))
    for path, data, loc in (
        (claim_path, claims(claim(status="retired")), manifest(locations=[name])),
        (excerpt_path, excerpts(documents=[{"id": "DOC"}]), manifest(locations=[{"document": "DOC"}])),
        (extract, {"schema": 1, "binding": "probe"}, manifest(regeneration=True)),
    ):
        correction_pair([f("BUD-26", path, "conversion changed a protected evidence file")], {}, {path: data},
                        {path: data}, manifest(conversion=True), loc)
    correction_pair([f("BUD-27", claim_path, "active claim assertion was rewritten", 6, "PB-0001")],
                    {claim_path: claims(claim())}, {claim_path: claims(claim("Bright."))},
                    {claim_path: claims(claim("Bright.", status="retired"))}, both, both)

    for specimen in (
        "D:" + chr(92) + "Program" + chr(92) + "fixture",
        "C:" + chr(92) + "Users" + chr(92) + "fixture",
        "/".join(("", "data", "projects", "fixture")), "/".join(("", "data", "fixture")),
        "/".join(("", "home", "fixture")), "/".join((".", ".agents", "fixture")),
        "/".join((".", ".codex", "fixture")), "/".join(("build", "review", "fixture")),
        "/".join(("stage" + "3", "fixture")), "/".join(("", "tmp", "fixture")),
    ):
        check_pair([f("HYG-01", doc, "local or review-archive path")], {doc: "Path " + specimen}, {doc: "Path fixture"})
    escaped = "D:" + chr(92) + "Program" + chr(92) + "fixture"
    check_pair([f("HYG-01", lock, "local or review-archive path", 2)],
               {lock: lock_text(top=escaped)}, {lock: lock_text(top="fixture")})
    check_pair([f("HYG-02", doc, "denied literal")], {doc: "denied-fixture"}, {doc: "allowed-fixture"},
               deny="denied-fixture\n")
    check_pair([f("HYG-02", lock, "denied literal", 4)],
               {lock: lock_text(nested="denied-\u00e9")}, {lock: lock_text(nested="pass-\u00e9")}, deny="denied-\u00e9\n")
    for path in (doc, index, ev + "/loose.txt"):
        check_pair([f("HYG-03", path, cr, 2)], {path: "first\nlast\r\nmore\r\n"},
                   {path: "first\nlast\nmore\n"})

    offending = "\u00a0\u00ad\u1680\u2000\u200b\u200f\u2028\u202f\u205f\u2064\u3000\ufeff"
    acceptable = "\u00a1\u00ac\u00ae\u167f\u1681\u1fff\u2010\u2027\u2030\u205e\u2065\u3001"
    for bad, good in zip(offending, acceptable):
        check_pair([f("HYG-04", doc, invisible)], {doc: "a" + bad + "b"}, {doc: "a" + good + "b"})
    check_pair([f("HYG-04", doc, invisible, i) for i in range(1, 13)],
               {doc: "\n".join("a" + char + "b" for char in offending)},
               {doc: "\n".join("a" + char + "b" for char in acceptable)}, vector_number=46)
    check_pair([f("HYG-04", doc, invisible)], {doc: "a\u00a0b\u200bc"}, {doc: "a\u00a1b\u2010c"}, vector_number=46)
    for line, values in ((2, {"top": "a\u00a0b"}), (4, {"nested": "a\u00a0b"})):
        check_pair([f("HYG-04", lock, invisible, line)], {lock: lock_text(**values)}, {lock: lock_text()})
    vector(46, len(offending) == len(acceptable) == 12)
    for marker in ("```", "~~~"):
        check_pair([f("LEX-90", doc, "unterminated fence")], {doc: marker + "\nword"},
                   {doc: marker + "\nword\n" + marker})

    # B03: unreadable traversal is an input error, even where the test runs
    # with credentials that could otherwise read permission-denied fixtures.
    real_scandir = os.scandir
    left, right = root / "readable-base", root / "readable-head"
    extra = "nested/sample.txt"
    for work in (left, right):
        write_tree(work, {ev + "/" + extra: "ok", pkg + "/inner/record.dat": "ok", extra: "ok"})
    put(root, "manifest.json", manifest())
    put(root, "deny.lst", "not-present\n")
    options = ["--root", str(right), "--strict", "--format", "json"]
    for i, (route, blocked, more) in enumerate((
        ("check", right / ev / "nested", ["--deny-file", str(root / "deny.lst")]),
        ("check", right / pkg / "inner", []),
        ("correction", left / "nested", ["--base-dir", str(left), "--manifest", str(root / "manifest.json")]),
    ), 1):
        args = [route] + options + more
        check_cli(args, fixture=f"B03 readable traversal {i}")

        def inaccessible(path):
            if Path(path) == blocked:
                raise PermissionError("fixture")
            return real_scandir(path)

        with patch.object(os, "scandir", inaccessible):
            check_cli(args, status=2, fixture=f"B03 unreadable traversal {i}", stderr_contains="error: cannot list")

    # B05: a counterpart that exists at the same relative path is still
    # compared by bytes. An outside base-only option is covered separately.
    for work in (left, right):
        put(work, "option.json", cfg)
    args = ["correction"] + options + ["--base-dir", str(left), "--manifest", str(root / "manifest.json"),
                                      "--config", str(left / "option.json")]
    serial += 1
    changed_option = [f("BUD-22", "option.json", miss + "path change")]
    book.run(serial, "good", args, [], changed_option)
    put(right, "option.json", dict(cfg, budget=dict(cfg["budget"], status="confirmed")))
    book.run(serial, "bad", args, changed_option, changed_option)

    # ER-42: all keys of non-owned evidence parse, even when not inspected.
    put(right, claim_path, '{"schema":1,"prefix":"PB","claims":[],"claims":[]}')
    check_cli(["check"] + options, status=2, fixture="ER-42 invalid borrowed claims", stderr_contains="error: invalid JSON")
    put(right, claim_path, claims())
    check_cli(["check"] + options, fixture="ER-42 valid borrowed claims")

    off = dict(cfg, budget=dict(cfg["budget"], count_registry=False))
    check_pair([],
               {CONFIG: off, claim_path: claims(claim("Read [signed:DOC:9].")), excerpt_path: excerpt_data},
               {CONFIG: off, claim_path: claims(claim("Read [signed:DOC:1].")), excerpt_path: excerpt_data},
               clean_regression=True)

    def protected_pair(path, clean_path, overrides=None):
        same = {} if overrides is None else overrides
        correction_pair([f("BUD-26", manifest_key, "protected other_paths entry " + json.dumps(path))],
                        same, same, same, manifest(other=[path]), manifest(other=[clean_path]))

    protected_pair(lock, pkg + "/other.lock")
    separate_lock = "docket/probe.lock"
    separate_cfg = dict(cfg, gated=[{"path": separate_lock, "role": "lock"}])
    protected_pair("docket/", "docket-open/", {CONFIG: separate_cfg, separate_lock: lock_text()})
    protected_pair("catalog/", "catalog-open/", {CONFIG: dict(cfg, index=dict(cfg["index"], path="catalog/index.md"))})
    protected_pair("scripts/", "scripts-open/")
    protected_pair("formal/evidence/", "formal/evidence-open/")
    protected_pair("formal/staging/", "formal/staging-open/", {CONFIG: dict(cfg, package="formal/staging/probe")})
    protected_pair(ev + "/nested-only/", "formal/scratch/nested-only/")
    protected_pair(pkg + "/nested-only/", "formal/scratch/nested-only/")
    results_txt = pkg + "/results.txt"
    protected_pair(pkg + "/notes.txt", results_txt,
                   {CONFIG: dict(cfg, records=dict(cfg["records"], results=results_txt))})
    protected_pair(pkg + "/notes.txt", cfg["records"]["sensitivity"])

    escaped = "C:" + chr(92) + "Users" + chr(92) + "specimen"
    check_pair([f("HYG-01", lock, "local or review-archive path", 4)],
               {lock: lock_text(nested=escaped)}, {lock: lock_text(nested="specimen")})
    check_pair([f("HYG-02", lock, "denied literal", 2)], {lock: lock_text(top="touch-\u00e9")},
               {lock: lock_text(top="allow-\u00e9")}, deny="touch-\u00e9\n")

    correction_pair([f("BUD-22", exempt, miss + "text replace", 1)], {},
                    {exempt: "soft light"}, {exempt: "soft light"},
                    good_manifest=manifest(locations=[{"path": exempt, "lines": "1"}]))
    correction_pair([f("BUD-22", index, miss + "index cell change", 3, "index-fixture")], a, b, b,
                    good_manifest=manifest(regeneration=True))
    # BUD-25's permitted head forms: the same new word in hand prose is unplaced.
    for plain, visible in (("Novel.", "\u201cNovel.\u201d [signed:DOC:1]"),
                           ("novel", "<!--g:known-->novel<!--/g-->"), ("claim:PB-0001", "[claim:PB-0001]")):
        bypass = manifest(locations=[line_one], deletion=True)
        data = {template_path: templates(registered_template), excerpt_path: excerpt_data}
        correction_pair([f("BUD-25", doc, "hand-written token was added or reordered")],
                        {**data, doc: "steady lights leave room"}, {**data, doc: plain},
                        {**data, doc: visible}, bypass, bypass)
    for path, data, authorized in (
        (claim_path, claims(claim(status="retired")), manifest(conversion=True, locations=[name])),
        (excerpt_path, excerpts(documents=[{"id": "DOC"}]),
         manifest(conversion=True, locations=[{"document": "DOC"}])),
        (extract, {"schema": 1, "binding": "probe"}, manifest(conversion=True, regeneration=True)),
    ):
        correction_pair([f("BUD-26", path, "conversion changed a protected evidence file")],
                        {}, {path: data}, {}, authorized, authorized)
    no_templates = dict(cfg, evidence=dict(cfg["evidence"], templates=None))
    no_excerpts = dict(cfg, evidence=dict(cfg["evidence"], excerpts=None))
    check_pair([f("BUD-06", doc, unknown, ident="t")], {CONFIG: no_templates, doc: "<!--g:t-->7<!--/g-->"},
               {CONFIG: no_templates, doc: "7"}, strict=False)
    check_pair([f("BUD-06", doc, unknown, ident="DOC:9")], {CONFIG: no_excerpts, doc: "[signed:DOC:9]"},
               {CONFIG: no_excerpts, doc: "DOC:9"}, strict=False)
    check_pair([f("HYG-01", doc, "local or review-archive path")],
               {doc: "Path " + "/".join(("build", "review"))}, {doc: "Path build"})

    for ext in (".bin", ".txt"):
        path = pkg + "/trace" + ext
        adjusted = dict(cfg, gated=[*cfg["gated"], {"path": path, "role": "record"}])
        template = templates(dict(registered_template, paths=[path]))
        before = {CONFIG: adjusted, path: "one\ntwo\n<!--g:known-->a<!--/g-->", template_path: template}
        after = dict(before)
        after[path] = before[path].replace(">a<", ">b<")
        regen = manifest(regeneration=True)
        correction_pair([f("BUD-22", path, miss + "path change")], before, after, before, regen, regen)
    check_pair([f("BUD-06", lock, unknown, 2, "t")], {lock: lock_text(top="<!--g:t-->7<!--/g-->")},
               {lock: lock_text(top="7")})
    plain_lock = json.loads(lock_text())
    for before, after in (({}, {"details": {"hint": 1}}), ({"details": {"hint": 1}}, {}),
                          ({"detail": ["amber", "yellow"]}, {"detail": ["red", "white"]}),
                          ({}, {"detail": {}})):
        def with_keys(keys):
            return json.dumps(dict(plain_lock, **keys), indent=2, sort_keys=True) + "\n"

        correction_pair([f("BUD-22", lock, miss + "lock key change")], {lock: with_keys(before)},
                        {lock: with_keys(after)}, {lock: with_keys(before)})
    for entry in (procedure, {"path": pkg + "/notes.txt", "role": "record"}):
        path = entry["path"]
        adjusted = dict(cfg, gated=[*cfg["gated"], entry])
        check_pair([f("LEX-90", path, "unterminated fence", 2)],
                   {CONFIG: adjusted, path: "x\n```\n"},
                   {CONFIG: adjusted, path: "x\n```\n```\n"})
    return serial


def vector_47(root):
    cfg = fixture_config()
    p = "formal/parallel_backend"
    e = "formal/evidence/parallel_backend"
    a, b, v = (p + "/" + name + ".md" for name in ("a", "b", "v"))
    A = p + "/A.md"
    colon, slash = p + "/a:b.md", p + "/a\\b.md"
    xfile = e + "/x.json"
    initial = [item["path"] for item in cfg["gated"]]

    def config(g, x, m, ex=None):
        return dict(cfg, gated=[{"path": path, "role": role} for path, role in g], exempt=x,
                    budget=dict(cfg["budget"], file_max=m),
                    evidence=cfg["evidence"] if ex is None else dict(cfg["evidence"], excerpts=ex))

    plain = [(a, "record")]
    bad = [
        config([(a, "narrative"), ("./" + a, "record")], [], {}),
        config([*plain, ("./" + a, "record")], [], {}),
        config(plain * 2, [], {}),
        config([(p + "//a.md", "record"), (p + "/./a.md", "record")], [], {}),
        config([(p + "/x/../a.md", "record"), (a + "/", "record")], [], {}),
        config(plain, [v, "./" + v], {}),
        config(plain, [], {a: 10, "./" + a: 20}),
        config(plain, [], {a: 10, "./" + a: 10}),
        config(plain, ["./" + a], {}),
        dict(cfg, evidence=dict(cfg["evidence"], excerpts=[xfile, "./" + xfile])),
        config([("../" + a, "record")], [], {}),
        config([("/" + a, "record")], [], {}),
        config(plain, [p + "/../.."], {}),
        config(plain, [""], {}),
    ]
    good = [
        (config([("./" + a, "narrative")], [], {a: 10}), [a], []),
        (config([(p + "/x/../a.md", "narrative")], [".//" + v], {}), [a], [v]),
        (config([(a, "record"), (A, "record")], [], {}), [a, A], []),
        (config([(colon, "record"), (slash, "record")], [], {colon: 10}), [colon, slash], []),
        (config([(a, "record"), (b, "record")], [v], {a: 10, b: 10}), [a, b], [v]),
        (cfg, initial, cfg["exempt"]),
    ]
    claims = {"schema": 1, "prefix": "PB", "claims": []}
    evidence = {"schema": 1, "documents": [], "excerpts": [], "terms": []}
    fixture_files = {e + "/claims.json": claims, e + "/excerpts.json": evidence, xfile: evidence,
                     e + "/templates.json": {"schema": 1, "templates": []}, e + "/run-extract.json": {"schema": 1}}
    for path in cfg["records"].values():
        fixture_files[path] = "" if not path.endswith("/source.lock") else (
            '{"assessment": "quiet", "last_full_qualification": {"assessment": "quiet"}}')
    key = cfg["records"]["lock"]
    fixture_files[key] = json.dumps(json.loads(fixture_files[key]), sort_keys=True, indent=2) + "\n"
    manifest = root / "options" / "manifest.json"
    put(root / "options", "manifest.json",
        {"schema": 1, "correction": "vector", "scope": "correction", "allow_regeneration": False,
         "deletion_only": False, "findings": [], "other_paths": []})


    def tree(work, value, paths=(), exempt=()):
        put(work, CONFIG, value)
        for name in (*paths, *exempt):
            if name not in fixture_files:
                put(work, name, "light")
        for name, data in fixture_files.items():
            put(work, name, data)

    command = ["--format", "json"]

    def invocation(mode, work, base=None):
        args = [mode, "--root", str(work)] + command
        if mode == "correction":
            args.extend(["--manifest", str(manifest), "--base-dir", str(work if base is None else base)])
        return args

    modes = ("check", "report", "correction")
    for i, value in enumerate(bad):
        work = root / ("bad-" + str(i))
        tree(work, value, [a, b, v])
        for mode in modes:
            args = invocation(mode, work)
            for strict in ([], ["--strict"]):
                check_cli(args + strict, status=2, fixture="VEC-47 config " + str(i + 1))
    for i, (value, paths, exempt) in enumerate(good):
        work = root / ("good-" + str(i))
        tree(work, value, paths, exempt)
        check_cli(invocation("check", work) + ["--strict"], fixture="VEC-47 config " + str(i + 15))
        check_report(invocation("report", work) + ["--strict"], "VEC-47 report paths", paths,
                     select=lambda report: [file["path"] for file in report["files"]])
        if i == 0:
            put(work, a, "lamp " * 11)
            check_cli(invocation("check", work),
                      [expected_finding("BUD-04", a, "file word count 11 exceeds 10")], fixture="VEC-47 ceiling")

    work = root / "good-5"
    item = os.path.relpath(work / xfile)
    for mode in modes:
        args = invocation(mode, work)
        one = args + ["--excerpts", item]
        if mode == "report":
            check_report(one, "VEC-47 single report option", True, select=lambda report: isinstance(report, dict))
        else:
            check_cli(one, fixture="VEC-47 single option")
        for second in (item, "./" + item):
            check_cli(one + ["--excerpts", second], status=2, fixture="VEC-47 repeated option")
    check_cli(invocation("correction", work, root / "bad-1"), status=2, fixture="VEC-47 invalid base")

    # Role paths and option paths remain lexical even when they name a link.
    work = root / "links"
    cfg_link = config([(a, "record")], [b], {})
    tree(work, cfg_link, [], [b])
    (work / a).symlink_to("b.md")
    bad_text = "[signed:DOC:8]"
    put(work, b, bad_text)
    args = invocation("check", work)
    def named(path):
        return expected_finding("BUD-06", path, "unknown template or excerpt id", 1, "DOC:8")

    check_cli(args, [named(a)], fixture="ER-47 symlink gate")
    put(work, CONFIG, config([(a, "record"), (b, "record")], [], {}))
    check_cli(args, [named(a), named(b)], fixture="ER-47 distinct link and target")
    vector(47, len(bad) == 14 and len(good) == 6)



def budget_vector_49(root):
    cfg = fixture_config()
    doc, lock = cfg["gated"][0]["path"], cfg["records"]["lock"]
    index = cfg["index"]["path"]
    templates = cfg["evidence"]["templates"]
    cfg["gated"] = [cfg["gated"][0], cfg["gated"][-1]]
    cfg["evidence"] = dict.fromkeys(EVIDENCE)
    location = {"path": "./" + lock, "assessment": True}
    line = {"path": cfg["package"] + "/./README.md", "lines": "3"}
    source = "src/x.cpp"
    manifest = fixture_manifest(doc)

    def lock_data(assessment):
        return json.dumps({"assessment": assessment, "last_full_qualification": {"assessment": "quiet"}},
                          sort_keys=True, indent=2) + "\n"

    def run(serial, *, expected=(), status=None, other=(), where=(), old=None, new=None, template=None,
            internal_manifest=False):
        tmp = root / str(serial)
        base, head = tmp / "base", tmp / "head"
        shared = dict(cfg, evidence=dict(cfg["evidence"], templates=templates if template else None))
        for tree, patch_ in ((base, old or {}), (head, new or {})):
            fixture_tree(tree, shared, doc, "a\nb\nc")
            put(tree, lock, lock_data("alpha"))
            if template:
                put(tree, templates, {"schema": 1, "templates": [template]})
            for path, content in patch_.items():
                put(tree, path, content)
        m = dict(manifest, other_paths=list(other), findings=[dict(manifest["findings"][0], locations=list(where))])
        if internal_manifest:
            for tree in (base, head):
                put(tree, "audit.json", m)
            path = head / "audit.json"
            output_path = "audit.json"
        else:
            put(tmp, "manifest.json", m)
            path = tmp / "manifest.json"
            output_path = str(path)
        args = ["correction", "--root", str(head), "--base-dir", str(base), "--manifest", str(path), "--format", "json"]
        check_cli(args, [dict(row, path=output_path) if row["path"] == "@manifest" else row for row in expected],
                  status=status, fixture="VEC-49 correction " + str(serial))

    protected_entries = ("./" + doc, "formal//evidence/", "src/../scripts/")
    for i, path in enumerate(protected_entries):
        run(i, other=[path], expected=[expected_finding("BUD-26", "@manifest", "protected other_paths entry " + json.dumps(path))],
            internal_manifest=(i == 0))
    run(3, other=["./" + source], new={source: "record"})
    for i, path in enumerate(("./", "../x", ""), 4):
        run(i, other=[path], status=2)
    run(7, where=[location], new={lock: lock_data(">alpha")})
    run(8, where=[line], new={doc: "a\nb\nd"})
    run(9, where=[{"path": source, "lines": "1"}], status=2)
    run(10, where=[{"path": lock, "lines": "1"}], status=2)

    idx = {"id": "vector-index", "class": "index", "text": "{{ lock:date }}",
           "target": {"path": "./" + index, "key": "k1", "cell": 1}}
    row = "| id | n |\n|---|---|\n| k1 | "
    old, new = {index: row + "a |"}, {index: row + "b |"}
    named = [{"template": "vector-index"}]
    run(11, where=named, old=old, new=new, template=idx)
    for serial, invalid_path in enumerate(("formal/OTHER.md", "./"), 12):
        ignored = dict(idx, target=dict(idx["target"], path=invalid_path))
        run(serial, where=named, old=old, new=new, template=ignored,
            expected=[expected_finding("BUD-22", index, "uncovered text replace", 3)])
    vector(49, len(protected_entries) == 3)


def report_switches_fixture(root):
    cfg = fixture_config()
    doc = cfg["gated"][0]["path"]
    cfg["gated"] = cfg["gated"][:1]
    cfg["evidence"]["extract"] = None
    row = {"id": "PB-0001", "status": "active", "assertion": "Read [signed:DOC:9].", "pointers": []}
    fixture_tree(root, cfg, doc, "3. lamps", claims=[row])
    path = cfg["evidence"]["templates"]
    put(root, path, {"schema": 1, "templates": [{"id": "fixture", "text": "still {{ count() }} bright."}]})
    put(root, cfg["evidence"]["excerpts"][0], {"schema": 1, "documents": [], "excerpts": [], "terms": []})
    args = ["--root", str(root), "--format", "json"]
    variants = (
        ("off", False, False, False, 1, 2),
        ("on", True, True, True, 5, 5),
        ("registry", True, False, False, 2, 3),
        ("template", False, True, False, 3, 4),
    )
    for basis in ("all", "budget"):
        for label, reg, tmpl, markup, total, all_words in variants:
            value = dict(cfg, budget=dict(cfg["budget"], net_basis=basis, count_registry=reg,
                                          count_templates=tmpl, count_markup=markup))
            put(root, CONFIG, value)
            label = basis + " " + label
            fixture = "ER-53 report " + label
            document = {
                "budget": {"budget_total": total, "net_total": all_words if basis == "all" else total,
                           "package_max": 9000, "status": "proposed"},
                "files": [{"path": doc, "words": 2, "classes": {"citation": 0, "generated": 0, "hand": 1,
                                                               "machine": 0, "marker": 0, "markup": 1, "quoted": 0}}],
                "registry": 1, "template": 2,
            }
            check_report(["report"] + args, fixture, document)
            check_cli(["check"] + args, fixture="ER-53 count switch " + label)


def round8_tree(root, cfg=None):
    cfg = fixture_config() if cfg is None else cfg
    defaults = fixture_config()
    for entry in defaults["gated"]:
        if entry["role"] == "lock":
            canonical = {"assessment": "Quiet.", "last_full_qualification": {"assessment": "Quiet."}}
            put(root, entry["path"], json.dumps(canonical, indent=2, sort_keys=True) + "\n")
        else:
            put(root, entry["path"], "Quiet.\n")
    put(root, defaults["index"]["path"], "Index.\n")
    evidence = defaults["evidence"]
    put(root, evidence["claims"], {"schema": 1, "prefix": "PB", "claims": []})
    put(root, evidence["excerpts"][0], {"schema": 1, "documents": [], "excerpts": [], "terms": []})
    put(root, evidence["templates"], {"schema": 1, "templates": []})
    put(root, evidence["extract"], {"schema": 1})
    put(root, CONFIG, cfg)


@contextmanager
def fixture_cwd(root):
    previous = Path.cwd()
    os.chdir(root)
    try:
        yield
    finally:
        os.chdir(previous)


def vector_52(root):
    cfg = fixture_config()
    evidence = cfg["evidence"]

    def gate(path, role="record"):
        return dict(cfg, gated=cfg["gated"] + [{"path": path, "role": role}])

    bad = (gate(evidence["claims"]), gate("./" + evidence["templates"]), gate(evidence["extract"]),
           dict(cfg, exempt=cfg["exempt"] + evidence["excerpts"]),
           dict(cfg, index=dict(cfg["index"], path=evidence["templates"])))
    good = (dict(gate(evidence["claims"]), evidence=dict(evidence, claims=None)),
            gate(cfg["index"]["path"], "narrative"))
    manifest = root / "manifest.json"
    put(root, "manifest.json", fixture_manifest(cfg["gated"][0]["path"]))

    def command(mode, tree):
        args = [mode, "--root", str(tree), "--format", "json"]
        if mode == "correction":
            args.extend(["--base-dir", str(tree), "--manifest", str(manifest.absolute())])
        return args

    for i, config in enumerate(bad):
        tree = root / f"bad-{i}"
        round8_tree(tree, config)
        for args in ("check", "report", "correction"):
            check_cli(command(args, tree), status=2, fixture="VEC-52 config collision")
    for i, config in enumerate(good):
        tree = root / f"good-{i}"
        round8_tree(tree, config)
        check_cli(["check", "--root", str(tree), "--format", "json"], fixture="VEC-52 distinct data and text")

    tree = root / "option"
    round8_tree(tree)
    put(tree, cfg["gated"][0]["path"], {"schema": 1, "prefix": "PB", "claims": []})
    put(tree, cfg["index"]["path"], {"schema": 1, "templates": []})
    put(tree, cfg["exempt"][0], {"schema": 1, "documents": [], "excerpts": [], "terms": []})
    with fixture_cwd(tree):
        for mode in ("check", "report", "correction"):
            args = command(mode, ".")
            for option, name in (
                ("--claims", cfg["gated"][0]["path"]),
                ("--templates", "./" + cfg["index"]["path"]),
                ("--excerpts", "./" + cfg["exempt"][0]),
                ("--extract", cfg["gated"][0]["path"]),
            ):
                label = "VEC-52 effective overlap" if option == "--claims" else f"ER-54 option {option} {mode}"
                check_cli(args + [option, name], status=2, fixture=label)
    vector(52, VECTOR_RUNS[52] == 20)


def vector_54(root):
    cfg = fixture_config()
    round8_tree(root)
    patterns = ("formal/{model}/rec{x}.lock", "formal/{model}/rec{.lock", "formal/{{model}}.lock",
                "formal/{model}/{model}.lock", "formal/parallel_backend/source.lock")
    for pattern in patterns:
        put(root, CONFIG, dict(cfg, index=dict(cfg["index"], lock=pattern)))
        check_cli(["check", "--root", str(root), "--strict", "--format", "json"], fixture="VEC-54 literal lock marker")
    vector(54, len(patterns) == 5)



def vector_53(root):
    cfg = fixture_config()
    doc = cfg["gated"][0]["path"]
    claims = cfg["evidence"]["claims"]
    paths = ("nodir/a.md", "leaf/a.md", "d.md", "dir.md")

    def args(work, mode="check"):
        return [mode, "--root", str(work), "--strict", "--format", "json"]

    for i, path in enumerate(paths):
        work = root / str(i)
        extra = {"path": path, "role": "record"}
        round8_tree(work, dict(cfg, gated=[*cfg["gated"], extra]))
        if i == 1:
            put(work, "leaf", "file")
        elif i == 2:
            (work / path).symlink_to("missing")
        elif i == 3:
            (work / path).mkdir()
        reports = [] if i == 3 else [expected_finding("BUD-05", path, "gated file is missing")]
        check_cli(args(work), reports, status=2 if i == 3 else 1, fixture="VEC-53 gate " + path)
    record = {"path": paths[0], "words": 0,
              "classes": {"citation": 0, "generated": 0, "hand": 0, "machine": 0, "marker": 0, "markup": 0, "quoted": 0}}
    check_report(args(root / "0", "report"), "VEC-53 absent gated report", record,
                 select=lambda report: report["files"][-1])

    work = root / "index"
    alternate = dict(cfg, index=dict(cfg["index"], path="leaf/README.md"))
    round8_tree(work, alternate)
    put(work, "leaf", "file")
    check_cli(args(work), fixture="VEC-53 absent index")
    put(work, "scripts", "file")
    check_cli(args(work), fixture="VEC-53 tool sources absent")
    (work / "scripts").unlink()
    source = work / "scripts/evidence-budget.py"
    source.mkdir(parents=True)
    check_cli(args(work), status=2, fixture="VEC-53 directory at tool source")
    source.rmdir()

    base, head = root / "base", root / "head"
    alternative = dict(alternate, gated=[*cfg["gated"], {"path": "leaf/a.md", "role": "record"}])
    for side in (base, head):
        round8_tree(side, alternative)
        put(side, "leaf", "file")
    plan = root / "manifest.json"
    put(root, "manifest.json", dict(fixture_manifest(doc), findings=[]))
    correction = args(head, "correction") + ["--base-dir", str(base), "--manifest", str(plan)]
    check_cli(correction, fixture="VEC-53 equal missing gates and index")
    for side in (base, head):
        put(side, CONFIG, cfg)
    check_cli(correction, fixture="VEC-53 exempt absent on both sides")
    exempt = cfg["exempt"][0]
    put(base, exempt, "dim light\n")
    check_cli(correction, [expected_finding("BUD-22", exempt, "uncovered text delete")],
              fixture="VEC-53 exempt absent at head")
    (head / claims).unlink()
    (head / claims).mkdir()
    for command in (args(head), args(head, "report"), correction):
        check_cli(command, status=2, fixture="VEC-53 directory at evidence input")
    vector(53, len(paths) == 4)


def git_tree_directory_fixture(root):
    cfg = fixture_config()
    gate = "folder/item.md"
    cfg["gated"] = [{"path": gate, "role": "record"}]
    cfg["evidence"] = dict.fromkeys(EVIDENCE)
    cfg["exempt"] = []
    work = root / "head"
    put(work, CONFIG, cfg)
    put(root, "manifest.json", dict(fixture_manifest(gate), findings=[]))
    args = ["correction", "--root", str(work), "--base", "ref", "--manifest", str(root / "manifest.json"),
            "--format", "json"]
    for directory in (False, True):
        def git_fixture(_root, action, *params):
            if action in ("status", "diff"):
                return b""
            if action == "rev-parse":
                return b"commit\n"
            if action == "ls-tree":
                names = f"100644 blob sample\t{CONFIG}\x00"
                if directory:
                    names += f"040000 tree sample\t{gate}\x00"
                return names.encode("ascii")
            if action == "show" and params == ("commit:" + CONFIG,):
                return (work / CONFIG).read_bytes()
            raise AssertionError(("unexpected mocked git command", action, params))

        label = "ER-55 Git tree directory" if directory else "ER-55 Git tree absent file"
        with patch.dict(globals(), git=git_fixture):
            check_cli(args, status=2 if directory else 0, fixture=label)


def vector_56(root):
    cfg = fixture_config()
    claims = cfg["evidence"]["claims"]
    base, head = root / "base", root / "head"
    doc = cfg["gated"][0]["path"]
    active = {"id": "PB-0001", "status": "active", "assertion": "Quiet.", "pointers": []}
    retired = dict(active, id="PB-0002", status="retired")

    def claim_list(*items):
        return ('{\n  "schema": 1,\n  "prefix": "PB",\n  "claims": [\n'
                + ",\n".join("    " + json.dumps(item) for item in items) + "\n  ]\n}\n")

    for side, content in ((base, claim_list(active)), (head, claim_list(active, retired))):
        round8_tree(side, cfg)
        put(side, claims, content)
    plan_path = root / "manifest.json"
    for scope in ("conversion", "correction"):
        for named in (False, True):
            if scope == "conversion":
                expected = [expected_finding("BUD-26", claims, "conversion changed a protected evidence file")]
            elif not named:
                expected = [expected_finding("BUD-22", claims, "uncovered evidence entry change", 6, "PB-0002")]
            else:
                expected = []
            put(root, "manifest.json", dict(fixture_manifest(doc), scope=scope, findings=[
                {"id": "case", "tier": "editorial", "locations": [{"claim": "PB-0002"}] if named else []}
            ]))
            check_cli(["correction", "--root", str(head), "--base-dir", str(base), "--manifest", str(plan_path),
                       "--strict", "--format", "json"], expected, fixture="VEC-56 conversion and correction")
    vector(56, True)


def evidence_label_collision_fixture(root):
    cfg = fixture_config()
    doc = cfg["gated"][0]["path"]
    cfg["gated"] = cfg["gated"][:1]
    cfg["evidence"] = dict.fromkeys(EVIDENCE)
    head, base = root / "head", root / "base"
    empty = {"schema": 1, "documents": [], "excerpts": [], "terms": []}
    known = dict(empty, excerpts=[{"id": "DOC:1", "text": "green"}])
    absent = expected_finding("BUD-06", doc, "unknown template or excerpt id", 1, "DOC:1")
    put(root, "ext/source\\excerpt.json", known)
    put(root, "ext/source/excerpt.json", empty)
    for side in (head, base):
        fixture_tree(side, cfg, doc, "[signed:DOC:1]\n")
        put(side, "sub/excerpts.json", known)
    put(root, "sub/excerpts.json", empty)
    put(root, "manifest.json", dict(fixture_manifest(doc), findings=[]))
    with fixture_cwd(root):
        options = ["--root", "head", "--format", "json"]
        for descriptor, one, two in (
            ("external pair", "ext/source\\excerpt.json", "ext/source/excerpt.json"),
            ("inside and outside", "head/sub/excerpts.json", "sub/excerpts.json"),
        ):
            for i, values in enumerate(((one, two), (two, one), (one,), (two,)), 1):
                argv = ["check"] + options
                for value in values:
                    argv.extend(["--excerpts", value])
                check_cli(argv, [absent] if i == 4 else [], fixture=f"P2-09 {descriptor} {i}")

        put(head, "sub/excerpts.json", dict(known, excerpts=[{"id": "DOC:1", "text": "blue"}]))
        for i, pair in enumerate((("head/sub/excerpts.json", "sub/excerpts.json"),
                                  ("sub/excerpts.json", "head/sub/excerpts.json")), 1):
            argv = ["correction"] + options + ["--base-dir", "base", "--manifest", "manifest.json",
                                               "--excerpts", pair[0], "--excerpts", pair[1]]
            check_cli(argv, [expected_finding("BUD-22", "sub/excerpts.json", "uncovered evidence entry change", 6, "DOC:1")],
                      fixture=f"EXTRA3-20 label collision in correction {i}")



def budget_round8b_vectors(root):
    cfg = fixture_config()
    claims = cfg["evidence"]["claims"]
    templates = cfg["evidence"]["templates"]
    doc = cfg["gated"][0]["path"]
    lock = cfg["records"]["lock"]
    index = cfg["index"]["path"]
    exempt = cfg["exempt"][0]
    base, head = root / "base", root / "head"
    for side in (base, head):
        round8_tree(side)
    root_args = ["--root", str(head), "--strict", "--format", "json"]
    plan = root / "manifest.json"
    check = ["check"] + root_args
    correction_args = ["correction"] + root_args + ["--base-dir", str(base), "--manifest", str(plan)]
    report_args = ["report"] + root_args
    manifest = dict(fixture_manifest(doc), findings=[])
    put(root, "manifest.json", manifest)
    record = {"id": "PB-0002", "status": "Active", "assertion": "Lamps glow.", "pointers": []}
    empty = {"schema": 1, "prefix": "PB", "claims": []}

    def head_claim(row):
        put(head, claims, dict(empty, claims=[row]))

    entry_change = expected_finding("BUD-22", claims, "uncovered evidence entry change", 6, "PB-0002")
    head_claim(record)
    check_cli(correction_args, [entry_change], fixture="VEC-58 inactive correction entry")
    check_report(report_args, "VEC-58 inactive registry report", 0, select=lambda report: report["registry"])
    vector(58, True)
    for name, row in (("boolean", dict(record, status=True)),
                      ("missing", {key: value for key, value in record.items() if key != "status"})):
        head_claim(row)
        check_cli(correction_args, [entry_change], fixture="ER-60 " + name + " status")
    head_claim(dict(record, status="active"))
    check_cli(correction_args, [entry_change, expected_finding("BUD-24", claims, "active registry entries increased"),
                               expected_finding("BUD-23", CONFIG, "net package word count increased")],
              fixture="ER-60 active status")
    first = dict(record, id="PB-0001", status="active")
    put(base, claims, dict(empty, claims=[first]))
    head_claim(dict(first, assertion="A lamp glows.", status="Active"))
    named = {"id": "fixture", "tier": "editorial", "locations": [{"claim": "PB-0001"}]}
    put(root, "manifest.json", dict(manifest, findings=[named]))
    check_cli(correction_args, fixture="ER-60 inactive rewrite")
    put(root, "manifest.json", manifest)
    put(base, claims, empty)
    put(head, claims, empty)

    for text, wanted in (
        ("({{ count(kind=base) }})", 1),
        ("x{{ count(kind=base) }}y {{ count(mode=sc) }} z", 2),
        ("{{ count(kind=base) }}/{{ count(mode=sc) }} ok", 2),
        ("n={{ count(kind=base) }}", 1),
        ("{{ count(kind=base) }} {{ count(mode=sc) }}", 0),
    ):
        put(head, templates, {"schema": 1, "templates": [{"id": "tt", "text": text}]})
        check_report(report_args, "VEC-71 template words", wanted, select=lambda report: report["template"])
    put(head, templates, {"schema": 1, "templates": []})
    vector(71, True)

    def write_lock(side, value):
        put(side, lock, json.dumps(value, indent=2, sort_keys=True) + "\n")

    lock_base = {"assessment": "p", "date": "2031-03-04",
                 "last_full_qualification": {"assessment": "q", "tier": "full"},
                 "outcome_summary": {"fail": 2, "pass": 7}}
    unknown = "unknown template or excerpt id"
    write_lock(head, dict(lock_base, assessment="k [signed:DOC:7] m",
                         last_full_qualification={"assessment": "n [signed:DOC:7] p", "tier": "full"}))
    check_cli(check, [expected_finding("BUD-06", lock, unknown, 2, "DOC:7")], fixture="VEC-72 lock assessments")
    write_lock(head, lock_base)
    put(head, index, "r <!--g:qq-->4<!--/g-->")
    check_cli(check, fixture="VEC-72 ungated index")
    put(head, CONFIG, dict(cfg, gated=[*cfg["gated"], {"path": index, "role": "record"}]))
    check_cli(check, [expected_finding("BUD-06", index, unknown, 1, "qq")], fixture="ER-64 gated index")
    put(head, CONFIG, cfg)
    put(head, exempt, "s [signed:DOC:7] t")
    check_cli(check, fixture="VEC-72 exempt text")
    record_path = next(entry["path"] for entry in cfg["gated"] if entry["role"] == "record")
    original = (head / record_path).read_bytes()
    put(head, record_path, "s [signed:DOC:7] t")
    check_cli(check, [expected_finding("BUD-06", record_path, unknown, 1, "DOC:7")], fixture="VEC-72 gated record")
    put(head, record_path, original)
    vector(72, True)
    extra = cfg["package"] + "/extra.note"
    results = cfg["records"]["results"]
    for path in (extra, results):
        put(head, path, "s [signed:DOC:7] t")
    check_cli(check, fixture="ER-64 ungated package records")
    for path in (extra, results):
        (head / path).unlink()
    put(head, templates, {"schema": 1, "templates": [{"id": "tt", "text": "s [signed:DOC:7] t"}]})
    check_cli(check, fixture="ER-64 template payload")
    for path in (index, exempt, lock, templates):
        if (base / path).is_file():
            put(head, path, (base / path).read_bytes())
        else:
            (head / path).unlink()

    for scope, other, status in (("conversion", ["src/q.cpp"], 2),
                                 ("conversion", [], 0), ("correction", ["src/q.cpp"], 0)):
        put(root, "manifest.json", dict(manifest, scope=scope, other_paths=other))
        check_cli(correction_args, status=status, fixture="VEC-73 conversion other_paths")
    vector(73, True)

    write_lock(base, lock_base)
    write_lock(head, dict(lock_base, date="2031-03-05", last_full_qualification={"assessment": "r", "tier": "full"},
                          outcome_summary={"fail": 3, "pass": 6}))
    machine = expected_finding("BUD-22", lock, "uncovered lock key change")
    assessment = expected_finding("BUD-22", lock, "uncovered lock assessment change", 5)
    for locations, regen, expected in (([], False, [machine] * 3 + [assessment]),
                                        ([{"path": lock, "assessment": True}], False, [machine] * 3),
                                        ([], True, [assessment])):
        finding = {"id": "fixture", "tier": "editorial", "locations": locations}
        put(root, "manifest.json", dict(manifest, findings=[finding], allow_regeneration=regen))
        check_cli(correction_args, expected, fixture="VEC-74 changed lock keys")
    vector(74, True)
    put(root, "manifest.json", manifest)
    write_lock(base, dict(lock_base, detail=[-0.0, {"empty": {}}]))
    write_lock(head, dict(lock_base, detail=[0.0, {"empty": {}}]))
    check_cli(correction_args, fixture="ER-64 equal lock values")
    write_lock(base, dict(lock_base, detail={"array": [True, {"leaf": 0}], "number": 0, "switch": False}))
    write_lock(head, dict(lock_base, detail={"array": [1, {"leaf": 0.0}], "number": 0.0, "switch": 0}))
    check_cli(correction_args, [machine] * 3, fixture="ER-64 typed lock values")

    expected = cfg["package"] + "/expected/"
    for path, explicitly_exempt, bad in (
        (expected + "LAYOUT.md", False, True), (expected + "LAYOUT.md", True, False),
        (expected + "sub/hints.txt", False, True), (expected + "trace.tsv", False, False),
        (cfg["records"]["sensitivity"], False, False),
    ):
        put(head, CONFIG, dict(cfg, exempt=[*cfg["exempt"], path]) if explicitly_exempt else cfg)
        put(head, path, "Light.\n")
        check_cli(check, [expected_finding("BUD-05", path, "package text file is not gated or exempt")] if bad else [],
                  fixture="VEC-75 package text")
        (head / path).unlink()
    vector(75, True)

    plain = json.dumps(cfg, indent=2)
    for kind, token in (("floating", "1.0"), ("exponent", "1e0"), ("boolean", "true"), ("string", '"1"')):
        put(head, CONFIG, plain.replace('"schema": 1', '"schema": ' + token, 1))
        check_cli(check, status=2, fixture="ER-61 " + kind + " config schema")


def round9_evidence_tree(root):
    """A VEC-79 baseline with the four data files valid and an empty bound run."""
    cfg = fixture_config()
    round8_tree(root, cfg)
    digests = {"checker_digest": "1" * 64, "expected_digest": "2" * 64, "source_digest": "3" * 64}
    fields = ("name kind who scenario mode outcome states transitions drain assert_coverage acyclic "
              "livelock_checked first witnesses").split()
    constants = dict.fromkeys(("anchors controls controls_declared_fail max_states mutants pins_count "
                               "pins_line scenarios steps_i1a steps_i1b").split(), 0)
    run = dict.fromkeys(("jobs", "max_worker_rss_kib", "summary_sha256", "wall_seconds"))
    binding = dict(digests, configuration_count=0, journal_sha256="4" * 64)
    extract = {"schema": 1, "binding": binding, "constants": constants, "run": run, "fields": fields, "records": []}
    put(root, cfg["evidence"]["extract"], extract)
    snapshot = dict(digests, assessment="Quiet.", configuration_count=0, date="2032-03-04",
                    outcome_summary={"fail": 0, "pass": 0}, tier="full")
    lock = dict(snapshot, last_full_qualification=snapshot)
    put(root, cfg["records"]["lock"], json.dumps(lock, indent=2, sort_keys=True) + "\n")
    put(root, cfg["records"]["results"], "name\tstates\ttransitions\tterminal_states\toutcome\tsemantic_sha256\n")
    put(root, cfg["records"]["sensitivity"], "")
    return cfg


def vector_79(root):
    base, head = root / "base", root / "head"
    cfg = round9_evidence_tree(head)
    round9_evidence_tree(base)
    document = cfg["gated"][0]["path"]
    manifest_path = root / "manifest.json"
    evidence = cfg["evidence"]
    claims, templates = evidence["claims"], evidence["templates"]
    plan = fixture_manifest(document)
    argv_modes = ("check", "report", "correction", "conversion")
    config_error = "error: invalid config field evidence roles"
    options_error = "error: evidence entries name one file more than once"

    def invocation(mode):
        verb = "correction" if mode == "conversion" else mode
        args = [verb, "--root", ".", "--format", "json"]
        if verb == "correction":
            args += ["--base-dir", str(base), "--manifest", str(manifest_path)]
            put(root, "manifest.json", dict(plan, scope=mode))
        return args

    def clean(args, label):
        if args[0] == "report":
            check_report(args, label, True, select=lambda report: isinstance(report, dict))
        else:
            check_cli(args, fixture=label)

    invalid = (dict(evidence, templates=claims), dict(evidence, extract="./" + claims),
               dict(evidence, excerpts=[*evidence["excerpts"], templates]))
    with fixture_cwd(head):
        for bindings in invalid:
            for tree in (base, head):
                put(tree, CONFIG, dict(cfg, evidence=bindings))
            for mode in argv_modes:
                check_cli(invocation(mode), status=2, fixture="VEC-79 config roles", stderr_contains=config_error)
        for tree in (base, head):
            put(tree, CONFIG, dict(cfg, evidence=dict(evidence, templates=claims, claims=None)))
            put(tree, claims, {"schema": 1, "templates": []})
        for mode in argv_modes:
            clean(invocation(mode), "VEC-79 null role")

        extra = "supplement.json"
        for tree in (base, head):
            round9_evidence_tree(tree)
            put(tree, extra, {"schema": 1, "prefix": "PB", "claims": [], "templates": []})
        for mode in argv_modes:
            strict = invocation(mode) + ["--strict"]
            clean(strict, "VEC-79 argv premise")
            for options in (["--templates", claims], ["--claims", extra, "--templates", "./" + extra]):
                check_cli(strict + options, status=2, fixture="VEC-79 effective roles", stderr_contains=options_error)

        for side, other in ((base, head), (head, base)):
            put(other, CONFIG, cfg)
            put(side, CONFIG, dict(cfg, evidence=invalid[2]))
            check_cli(invocation("correction"), status=2, fixture=f"ER-71 duplicate role in {side.name} config",
                      stderr_contains=config_error)
        put(head, CONFIG, dict(cfg, evidence=dict(evidence, claims=extra)))
        args = invocation("correction")
        check_cli(args + ["--templates", extra],
                  [expected_finding("BUD-26", CONFIG, "configuration changed")],
                  fixture="ER-71 governing base roles exclude head entries")
        check_cli(args + ["--templates", claims], status=2, fixture="ER-71 effective alias in base roles",
                  stderr_contains=options_error)
    vector(79, VECTOR_RUNS[79] == 28)


def vector_81(root):
    cfg = fixture_config()
    index = cfg["index"]["path"]
    fence = "x\n```\n"
    record = cfg["package"] + "/KIND-TABLE.md"
    for n, (path, gate_index, found) in enumerate((
        (record, False, True),
        (index, False, False),
        (cfg["exempt"][0], False, False),
        (index, True, True),
    )):
        work = root / str(n)
        config = dict(cfg, gated=[*cfg["gated"], {"path": index, "role": "record"}]) if gate_index else cfg
        round8_tree(work, config)
        put(work, path, fence)
        expected = [expected_finding("LEX-90", path, "unterminated fence", 2)] if found else []
        check_cli(["check", "--root", str(work), "--strict", "--format", "json"],
                  expected, fixture="VEC-81 fence scope")
    vector(81, VECTOR_RUNS[81] == 4)

    # The remaining exclusions have no failing LEX-90 result to enroll.
    lock = {"assessment": fence, "last_full_qualification": {"assessment": fence}}
    stray = cfg["package"] + "/ungated.md"
    evidence_dir = str(PurePosixPath(cfg["evidence"]["claims"]).parent)
    for n, (name, path, text, expected) in enumerate((
        ("lock assessments", cfg["records"]["lock"], json.dumps(lock, indent=2, sort_keys=True) + "\n", []),
        ("ungated records path", cfg["records"]["sensitivity"], fence, []),
        ("other package file", stray, fence,
         [expected_finding("BUD-05", stray, "package text file is not gated or exempt")]),
        ("evidence directory", evidence_dir + "/loose.md", fence, []),
        ("tool source", "scripts/evidence-budget.py", fence, []),
    )):
        work = root / ("excluded-" + str(n))
        round8_tree(work, cfg)
        put(work, path, text)
        check_cli(["check", "--root", str(work), "--strict", "--format", "json"],
                  expected, fixture="ER-74 " + name)


def self_test():
    FIXTURE_RUNS.clear()
    VECTOR_RUNS.clear()
    VECTORS_PASSED.clear()
    # CLI-06: even the full correction suite must not start a subprocess.
    with patch.object(subprocess, "run", side_effect=AssertionError("self-test started a subprocess")):
        budget_vectors()
        with tempfile.TemporaryDirectory() as directory:
            temp = Path(directory)
            budget_round4_vectors(temp / "round4")
            lines, integers, text_form = common_round5_vectors()
            vector(42, *lines, count_markdown("", set(), set()).words == 0)
            vector(43, *integers)
            vector(44, *text_form)
            vector_47(temp / "paths")
            vector_48()
            budget_vector_49(temp / "manifest-paths")
            report_switches_fixture(temp / "report-switches")
            vector_52(temp / "overlap")
            vector_53(temp / "missing-paths")
            git_tree_directory_fixture(temp / "git-tree")
            vector_54(temp / "index-braces")
            vector_56(temp / "conversion")
            evidence_label_collision_fixture(temp / "labels")
            vector_81(temp / "fence-scope")
            budget_rule_fixtures(temp / "round5")
            correction_config_fixtures(temp / "config")
            correction_scope_fixture(temp / "modes")
            budget_round8b_vectors(temp / "round8b")
            vector_79(temp / "roles")
    verify_fixtures({"BUD-03", "BUD-04", "BUD-05", "BUD-06", "BUD-22", "BUD-23", "BUD-24", "BUD-25",
                 "BUD-26", "BUD-27", "HYG-01", "HYG-02", "HYG-03", "HYG-04", "LEX-90"})
    return 0


def main(argv):
    try:
        if argv == ["--self-test"]:
            try:
                return self_test()
            except Exception as exc:
                note("self-test failed: " + one_line(str(exc)))
                return 1
        require("--self-test" not in argv, "--self-test takes no other arguments")
        args = budget_parser().parse_args(argv)
        check_excerpt_options(args.excerpts)
        findings, report, unplaced = execute(args, note)
        budget = report["budget"]
        note(f"budget {budget['status']}: {budget['budget_total']}/{budget['package_max']} words"
             f" (net {budget['net_total']})")
        if unplaced is not None:
            note(f"{unplaced} unplaced head token(s)")
        if args.mode == "report":
            print(json.dumps(report, sort_keys=True, indent=2))
            note("clean")
            return 0
        return findings.emit(args.format)
    except InputError as exc:
        note("error: " + one_line(str(exc)))
    except (OSError, UnicodeError, ValueError, RecursionError):
        note("error: invalid or unreadable input")
    return 2


if __name__ == "__main__":
    if hasattr(sys, "set_int_max_str_digits"):
        sys.set_int_max_str_digits(0)
    sys.exit(main(sys.argv[1:]))
