#!/usr/bin/env python3
"""Read-only phase-1 evidence audit."""

import sys

sys.dont_write_bytecode = True

import argparse
import json
import re
import stat
import tempfile
import fnmatch
import hashlib
import io
import os
import posixpath
import unicodedata
from collections import Counter
from contextlib import contextmanager, redirect_stderr, redirect_stdout
from dataclasses import dataclass
from pathlib import Path, PurePosixPath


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
TOOL = "evidence-registry"
CONFIG = "formal/evidence/parallel_backend/config.json"
EVIDENCE = ("claims", "excerpts", "templates", "extract")
LINE_RANGE = re.compile(r"([0-9]+)(?:-([0-9]+))?")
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
    # Older configurations can still carry package_max as metadata.
    budget = cfg["budget"]
    budget_keys = "status file_max count_markup count_registry count_templates net_basis"
    if isinstance(budget, dict) and "package_max" in budget:
        valid(integer(budget["package_max"]), "budget")
        budget_keys += " package_max"
    fields(budget, budget_keys, "budget")
    valid(budget["status"] in ("proposed", "confirmed") and budget["net_basis"] in ("all", "budget")
          and isinstance(budget["file_max"], dict)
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
        if end > 1 and body[end - 1] == "|" and body[end - 2] != "\\":
            end -= 1
        start = 1
        cells = []
        for stop in [m.start() for m in PIPES.finditer(body, start, end)] + [end]:
            segment = body[start:stop]
            lo = start + len(segment) - len(segment.lstrip(SEP))
            hi = max(lo, start + len(segment.rstrip(SEP)))
            cells.append((len(self.prefixes[row]) + lo, len(self.prefixes[row]) + hi))
            start = stop + 1
        self.cells[row] = cells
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


# ER-48 inventory in rule-statement order. Independently ruled regressions
# of the same clause are listed alongside their primary alternative.
INVENTORY = [
    ("REG-01", "or: the file does not parse", "r001-bad", "r001-good"),
    ("REG-01", "or: the file does not parse (repeated top-level member)", "r002-bad", "r002-good"),
    ("REG-01", "or: the file does not parse (repeated entry member)", "r003-bad", "r003-good"),
    ("REG-01", "or: the file does not parse (non-JSON constant)", "r004-bad", "r004-good"),
    ("REG-01", "or: schema is not 1", "r005-bad", "r005-good"),
    ("REG-01", "or: a value has the wrong JSON type", "r006-bad", "r006-good"),
    ("REG-01", "or: a value has the wrong JSON type (null pointers value)", "r025-bad", "r025-good"),
    ("REG-01", "or: the entry lacks pointers", "r024-bad", "r024-good"),
    ("REG-01", "or: the entry lacks assertion", "r091-bad", "r091-good"),
    ("REG-01", "or: a pointers element is not an object", "r092-bad", "r092-good"),
    ("REG-01", "or: a repo pointer lacks path", "r093-bad", "r093-good"),
    ("REG-01", "or: an excerpt pointer lacks excerpt", "r094-bad", "r094-good"),
    ("REG-01", "or: a repo digest has the wrong type", "r095-bad", "r095-good"),
    ("REG-01", "or: a repo path has the wrong type", "r096-bad", "r096-good"),
    ("REG-01", "or: the entry lacks id", "r097-bad", "r097-good"),
    ("REG-01", "or: an object has a key outside its key set", "r007-bad", "r007-good"),
    ("REG-01", "or: an object has a key outside its key set (integer expectation)", "r052-bad", "r052-good"),
    ("REG-02", "or: id does not match ^<prefix>-[0-9]{4}$", "r008-bad", "r008-good"),
    ("REG-02", "or: repeats an earlier id", "r009-bad", "r009-good"),
    ("REG-03", "whole: ids are not contiguous from 0001 in file order, tombstones included", "r010-bad", "r010-good"),
    ("REG-04", "or: assertion is empty", "r011-bad", "r011-good"),
    ("REG-04", "or: has a newline", "r012-bad", "r012-good"),
    ("REG-04", "or: does not end with .", "r013-bad", "r013-good"),
    ("REG-04", "or: does not end with . (one terminal CR)", "r016-bad", "r016-good"),
    ("REG-04", "or: is not exactly one sentence", "r014-bad", "r014-good"),
    ("REG-04", "or: more than limits.claim_max_words words outside quotation spans", "r015-bad", "r015-good"),
    ("REG-05", "or: T contains ;", "r017-bad", "r017-good"),
    ("REG-05", "or: a list marker matching the stated regex", "r018-bad", "r018-good"),
    ("REG-05", "or: one of the listed tokens", "r019-bad", "r019-good"),
    ("REG-05", "value: also", "r019-bad", "r019-good"),
    ("REG-05", "value: additionally", "r020-bad", "r020-good"),
    ("REG-05", "value: respectively", "r021-bad", "r021-good"),
    ("REG-05", "value: and/or", "r022-bad", "r022-good"),
    ("REG-06", "or: an active claim has no pointer", "r023-bad", "r023-good"),
    ("REG-06", "or: a pointer's kind is missing", "r026-bad", "r026-good"),
    ("REG-06", "or: a pointer's kind is not one of the three", "r027-bad", "r027-good"),
    ("REG-06", "or: a pointer kind is null", "r028-bad", "r028-good"),
    ("REG-06", "or: a pointer kind is a list", "r029-bad", "r029-good"),
    ("REG-07", "or: no lines+digest and no fragment", "r030-bad", "r030-good"),
    ("REG-07", "or: both locator forms", "r031-bad", "r031-good"),
    ("REG-07", "or: an absolute path", "r032-bad", "r032-good"),
    ("REG-07", "or: a path with ..", "r033-bad", "r033-good"),
    ("REG-07", "or: a file absent under the root", "r034-bad", "r034-good"),
    ("REG-07", "or: lines outside the file", "r035-bad", "r035-good"),
    ("REG-07", "or: a digest that differs", "r036-bad", "r036-good"),
    ("REG-07", "or: a fragment not found exactly once (absent)", "r037-bad", "r037-good"),
    ("REG-07", "or: a fragment not found exactly once (repeated)", "r038-bad", "r038-good"),
    ("REG-08", "or: id absent from the excerpt files", "r046-bad", "r046-good"),
    ("REG-08", "or: document authority is not in pointers.excerpt_authorities", "r047-bad", "r047-good"),
    ("REG-09", "or: lacks a non-empty selector string", "r049-bad", "r049-good"),
    ("REG-09", "or: selector is not a string with integer expectation", "r050-bad", "r050-good"),
    ("REG-09", "or: lacks an expect key", "r048-bad", "r048-good"),
    ("REG-10", "or: each number token of a number-noun match", "r053-bad", "r053-good"),
    ("REG-10", "or: each part of each ratio token (denominator)", "r054-bad", "r054-good"),
    ("REG-10", "or: each part of each ratio token (numerator)", "r055-bad", "r055-good"),
    ("REG-10", "or: both numbers of an N-of-M match (N)", "r056-bad", "r056-good"),
    ("REG-10", "or: both numbers of an N-of-M match (M)", "r057-bad", "r057-good"),
    ("REG-10", "or: equals the integer expect of one run pointer", "r053-bad", "r053-good"),
    ("REG-10", "or: same value occurs in the text of an excerpt the claim points at", "r058-bad", "r058-good"),
    ("REG-10", "or: same value occurs as a number token in the excerpt text", "r058-bad", "r058-good"),
    ("REG-10", "or: same value occurs as a ratio part in the excerpt text", "r085-bad", "r085-good"),
    ("REG-12", "or: its path is a gated file of role narrative or procedure", "r059-bad", "r059-good"),
    ("REG-12", "value: narrative", "r059-bad", "r059-good"),
    ("REG-12", "value: procedure", "r060-bad", "r060-good"),
    ("REG-12", "or: neither a gated record or lock nor matched by repo_targets", "r061-bad", "r061-good"),
    ("REG-12", "value: record", "r086-bad", "r086-good"),
    ("REG-12", "value: lock", "r087-bad", "r087-good"),
    ("REG-12", "or: it cites a lock's key line (top)", "r065-bad", "r065-good"),
    ("REG-12", "or: it cites a lock's key line (nested)", "r066-bad", "r066-good"),
    ("REG-12", "or: every cited line is blank", "r088-bad", "r088-good"),
    ("REG-12", "or: every cited line is blank or comment-only (fragment ends with a line break)", "r044-bad", "r044-good"),
    ("REG-12", "or: every cited line is comment-only", "r067-bad", "r067-good"),
    ("REG-12", "or: every cited line is comment-only (CMake filename)", "r068-bad", "r068-good"),
    ("REG-12", "or: every cited line is comment-only (sensitivity path)", "r069-bad", "r069-good"),
    ("REG-12", "or: every cited line is comment-only (line comment)", "r070-bad", "r070-good"),
    ("REG-12", "or: every cited line is comment-only (block opener)", "r071-bad", "r071-good"),
    ("REG-12", "or: every cited line is comment-only (continuation)", "r072-bad", "r072-good"),
    ("REG-13", "place: in a gated file", "r073-bad", "r073-good"),
    ("REG-13", "place: in a gated file (noncanonical spelling)", "r082-bad", "r082-good"),
    ("REG-13", "place: in the index file", "r074-bad", "r074-good"),
    ("REG-13", "place: in a template's text", "r075-bad", "r075-good"),
    ("REG-14", "whole: two active claims have the same assertion after N", "r079-bad", "r079-good"),
    ("REG-15", "place: a gated file contains malformed claim text outside a fence", "r076-bad", "r076-good"),
    ("REG-15", "place: the index file contains malformed claim text outside a fence", "r077-bad", "r077-good"),
    ("REG-15", "place: a template's text contains malformed claim text outside a fence", "r078-bad", "r078-good"),
    ("REG-16", "whole: T contains a sentence matching the quantifier form", "r080-bad", "r080-good"),
    ("REG-17", "whole: a quotation cites an excerpt not among the claim's excerpt pointers", "r081-bad", "r081-good"),
]


REGRESSIONS = [
    ("r045-bad", "REG-07/REG-12 missing digest and comment-only line"),
    ("r045-good", "REG-07/REG-12 missing digest and comment-only line"),
    ("r051-bad", "REG-01/REG-09 unexpected key and missing selector"),
    ("r051-good", "REG-01/REG-09 unexpected key and missing selector"),
    ("r062-bad", "REG-07/REG-12 missing locator and vetoed role"),
    ("r062-good", "REG-07/REG-12 missing locator and vetoed role"),
    ("r063-bad", "REG-01/REG-12 extra field and vetoed role"),
    ("r063-good", "REG-01/REG-12 extra field and vetoed role"),
    ("r064-bad", "REG-01/REG-12 locator type and vetoed role"),
    ("r064-good", "REG-01/REG-12 locator type and vetoed role"),
    ("r083-bad", "ER-60 (c): null path withholds REG-07 for missing locator"),
    ("r083-good", "ER-60 (c): null path withholds REG-07 for missing locator"),
    ("r084-bad", "ER-60 (c): wrong lines type withholds REG-07 for absent file"),
    ("r084-good", "ER-60 (c): wrong lines type withholds REG-07 for absent file"),
    ("r089-bad", "REG-07/REG-12 absolute path outside the root"),
    ("r089-good", "REG-07/REG-12 absolute path outside the root"),
    ("r090-bad", "REG-07/REG-12 parent path outside the root"),
    ("r090-good", "REG-07/REG-12 parent path outside the root"),
    ("ER-42 valid foreign data", "ER-42 accepts well-formed borrowed data"),
    ("ER-42 invalid foreign data", "ER-42 borrowed data with duplicate keys exits 2"),
    ("ER-47 symlink gate", "ER-47 reports REG-13 under the lexical name of a gated link"),
    ("ER-47 distinct link and target", "ER-47 and REG-13 do not coalesce different names"),
    ("ER-47 linked option", "ER-47 reports REG-01 under the lexical name of a linked option"),
    ("ER-47 gated index alias", "ER-47 visits a gated index once for REG-13"),
    ("ER-60 one finding per entry", "REG-01 coalesces shape and pointer defects within one entry only"),
    ("ER-60 missing list rules", "REG-05 continues when REG-10 and REG-17 cannot read a missing pointer list"),
    ("ER-60 unknown pointer per occurrence", "REG-06 reports each unknown pointer and REG-01 skips its other keys"),
    ("ER-60 gated lock ambiguous locator", "REG-07 reports both locators and REG-12 does not read cited lines"),
    ("ER-61 floating config schema", "CLI-04 requires an integer literal for config schema"),
    ("ER-61 exponent config schema", "CLI-04 requires an integer literal for config schema"),
    ("ER-61 boolean config schema", "CLI-04 excludes booleans from integer fields"),
    ("ER-61 string config schema", "CLI-04 excludes strings from integer fields"),
    ("ER-61 float does not back a count", "REG-01 and REG-10 remain independent for a float expect"),
    ("ER-54 check overlap --templates", "ER-54 disallows using index text as templates data"),
    ("ER-54 check overlap --excerpts", "ER-54 disallows using exempt text as excerpt data"),
    ("ER-54 check overlap --extract", "ER-54 disallows using gated text as extract data"),
    ("ER-70 parent-spelled lock fragment", "REG-07 spelling does not hide REG-12 on a lock key fragment"),
    ("R4-09 code fragment without LF", "REG-12 accepts the earlier code fragment without its terminal LF"),
    ("REG-10 recorded authority does not back numbers", "REG-10 uses number_authorities, not excerpt_authorities"),
    ("REG-10 unpointed excerpt does not back numbers", "REG-10 ignores otherwise eligible unpointed excerpts"),
    ("REG-10 pointed record backs numbers", "REG-10 accepts the count with both backing prerequisites met"),
]


class FixtureBook:
    def __init__(self, prefix):
        self.prefix = prefix

    def run(self, serial, version, argv, expected, bad, vector_number=None):
        name = f"{self.prefix}{serial:03d}-{version}"
        if vector_number is not None:
            name = f"VEC-{vector_number} {name}"
        assert bool(expected) == (version == "bad"), name
        rules = ", ".join(sorted({row["rule"] for row in bad}))
        return check_cli(argv, expected, fixture=name, rules=rules)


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
    return {"class": "registry", "end_line": line if end is None else end,
            "id": ident, "line": line, "message": message, "path": path, "rule": rule, "tool": "evidence-registry", "unit": None}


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
               "rule": "X", "tool": "evidence-registry", "unit": None}
    wanted = ('{"class": "support", "end_line": 1, "id": null, "line": 1, "message": "m", "path": "a.md", '
              '"rule": "X", "tool": "' + "evidence-registry" + '", "unit": null}\n')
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
    "file_max": {},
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


# LEX-04, LEX-09 to LEX-14. Offsets survive replacement of an exempt span.
STOP = re.compile(r"[.?!][)\"'\u2019\u201d*_`]*$")
ABBREVIATIONS = {"e.g.", "i.e.", "cf.", "vs.", "etc.", "approx."}
DIGITS = re.compile(r"[0-9]+|[0-9]{1,3}(?:,[0-9]{3})+")
RATIO = re.compile(r"[0-9][0-9,]*/[0-9][0-9,]*")
HEX = re.compile(r"[0-9a-f]{12,64}")
FIGURE = re.compile(r"(?:[0-9]+|[0-9]{1,3}(?:,[0-9]{3})*)(?:\.[0-9]+)?|[0-9]+:[0-9]{2}:[0-9]{2}")
FOLD_QUOTES = str.maketrans("\u2018\u2019\u201c\u201d", "''\"\"")
CLAIM_START = re.compile(r"\[claim:")
LIST_IN_ASSERTION = re.compile(r"\((?:[a-z]|[ivx]+|[0-9]+)\)")
ENTRY_KEYS = set("id status assertion pointers".split())
POINTER_KEYS = {
    "repo": set("kind path lines digest fragment".split()),
    "run": set("kind selector expect".split()),
    "excerpt": set("kind excerpt".split()),
}


def normalized(text):
    lines = unicodedata.normalize("NFC", text).translate(FOLD_QUOTES).split("\n")
    text = "\n".join(lines[:1] + [PREFIX.sub("", line, count=1) for line in lines[1:]])
    return " ".join(WORD.findall(text.replace("\\|", "|")))


def digest(text):
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def masked(text, quotes, inline_spans=()):
    spans = [(a, b) for a, b, _, _ in quotes]
    spans.extend(m.span() for m in CLAIM.finditer(text))
    spans.extend(m.span() for m in signed_tokens(text, quotes))
    spans.extend(inline_spans)
    merged = []
    for a, b in sorted(spans):
        if merged and a < merged[-1][1]:
            merged[-1] = (merged[-1][0], max(merged[-1][1], b))
        else:
            merged.append((a, b))
    placeholder = "\x00"
    while placeholder in text:
        placeholder += "\x00"
    output = []
    mapping = []
    pos = 0
    for a, b in merged:
        output.extend((text[pos:a], placeholder))
        mapping.extend((i, i + 1) for i in range(pos, a))
        mapping.extend([(a, b)] * len(placeholder))
        pos = b
    output.append(text[pos:])
    mapping.extend((i, i + 1) for i in range(pos, len(text)))
    return "".join(output), mapping, placeholder


@dataclass
class Sentence:
    text: str
    original: str
    start: int
    end: int


def sentences(text, masked_text, mapping, placeholder, heading=False):
    def sentence(a, b):
        lo, hi = mapping[a][0], mapping[b - 1][1]
        return Sentence(masked_text[a:b], text[lo:hi], lo, hi)

    start = None
    end = 0
    for number, word in enumerate(WORD.finditer(masked_text)):
        if start is None:
            start = word.start()
        end = word.end()
        if heading or not STOP.search(word[0]):
            continue
        if placeholder not in word[0]:
            value = word[0].lstrip("([\"'*_`").lower()
            if (value in ABBREVIATIONS or re.fullmatch(r"[a-z]\.", value)
                    or (number == 0 and re.fullmatch(r"[0-9]+\.", value))):
                continue
        yield sentence(start, end)
        start = None
    if start is not None:
        yield sentence(start, end)
    elif heading and not end:
        yield Sentence("", "", 0, 0)


def words_and_tokens(text, placeholder=None):
    for word in WORD.findall(text):
        token = placeholder if placeholder and placeholder in word else reduced(word)
        if token:
            yield word, token


def number(token, pats):
    return int(token.replace(",", "")) if DIGITS.fullmatch(token) else pats["number_words"].get(token)


def ratio_parts(token):
    if RATIO.fullmatch(token):
        return [int(part.replace(",", "")) for part in token.split("/")]
    return []


def window(tokens, clause_marks, start, limit, nouns):
    for index in range(start + 1, min(len(tokens), start + limit + 2)):
        if clause_marks[tokens[index][0]] != clause_marks[tokens[start][0]]:
            break
        if tokens[index][1] in nouns:
            return True
    return False


def patterns(text, placeholder, pats):
    tokens = []
    clause_marks = []
    marks = 0
    for index, word in enumerate(WORD.findall(text)):
        token = placeholder if placeholder in word else reduced(word)
        clause_marks.append(marks)
        if token:
            tokens.append((index, token))
        if word.rstrip("*_`").endswith((",", ";", ":", ")")):
            marks += 1
    quantifier = False
    n_of_m, counts = [], []
    entities = set(pats["entities"])
    nouns = set(pats["count_nouns"])
    for index, (_, token) in enumerate(tokens):
        if token == placeholder:
            continue
        if token in pats["quantifiers"] and window(tokens, clause_marks, index, pats["scope_window"], entities):
            quantifier = True
        counts.extend(ratio_parts(token))
        value = number(token, pats)
        if value is None:
            continue
        if window(tokens, clause_marks, index, pats["count_window"], nouns):
            counts.append(value)
        if index + 1 < len(tokens) and tokens[index + 1][1] == "of":
            other = index + 2
            if other < len(tokens) and tokens[other][1] == "the":
                other += 1
            if other < len(tokens) and tokens[other][1] != placeholder:
                second = number(tokens[other][1], pats)
                if second is not None and window(tokens, clause_marks, other, pats["scope_window"], entities):
                    n_of_m.extend((value, second))
    return quantifier, n_of_m, counts


def figure_pattern(text, placeholder, pats):
    nouns = {noun.lower() for noun in pats["figure_nouns"]}
    tokens = [token for _, token in words_and_tokens(text, placeholder)]
    for index, token in enumerate(tokens):
        if token == placeholder:
            continue
        if HEX.fullmatch(token) and re.search("[0-9]", token) and re.search("[a-f]", token):
            return True
        if FIGURE.fullmatch(token) and index + 1 < len(tokens) and tokens[index + 1] in nouns:
            return True
    return False


def assertion_sentences(text):
    scan, offsets = JsonParagraph(text).quote_text()
    scope_text = scan.replace("\n", " ")
    quotes = list(quotation_spans(scan))
    temporary, mapping, placeholder = masked(scope_text, quotes)
    original = [part for a, b, _, _ in quotes for part in original_spans(offsets, a, b)]
    outside = sum(1 for word in WORD.finditer(text)
                  if not any(a < word.end() and word.start() < b for a, b in original))
    return list(sentences(scope_text, temporary, mapping, placeholder)), temporary, placeholder, quotes, outside


def finding_class(rule):
    return "registry" if rule.startswith("REG-") else "support"


def excerpt_records(files):
    authorities, excerpts = {}, {}
    for file in files:
        data = json_data(decode(file.read(), file.label), file.label)
        for entry in data_entries(data, "documents", file.label):
            ident = string_field(entry, "id", file.label)
            authorities[ident] = string_field(entry, "authority", file.label)
        for entry in data_entries(data, "excerpts", file.label):
            ident = string_field(entry, "id", file.label)
            excerpts[ident] = string_field(entry, "text", file.label)
    return {ident: (text, authorities.get(ident.split(":", 1)[0])) for ident, text in excerpts.items()}


def valid_expect(value):
    return value is None or type(value) in (int, str, bool) or strings(value)


def pointer_fields(pointer):
    """REG-01 owns only the fields not assigned to another REG rule."""
    if not isinstance(pointer, dict):
        return False
    kind = pointer.get("kind")
    if not isinstance(kind, str) or kind not in POINTER_KEYS:
        return True
    if set(pointer) - POINTER_KEYS[kind]:
        return False
    if kind == "repo":
        return isinstance(pointer.get("path"), str) and repo_locator_types(pointer)
    if kind == "run":
        return "expect" not in pointer or valid_expect(pointer["expect"])
    return isinstance(pointer.get("excerpt"), str)


def repo_locator_types(pointer):
    return all(key not in pointer or isinstance(pointer[key], str) for key in ("lines", "digest", "fragment"))


def check_repo(root, cfg, pointer, add):
    written = pointer.get("path")
    if not isinstance(written, str):
        return
    has_lines, has_digest, has_fragment = (key in pointer for key in ("lines", "digest", "fragment"))
    bad_locator = (has_lines or has_digest) == has_fragment or has_lines != has_digest
    path = entry_path(written)
    banned = ".." in written.split("/")
    problem = ("repo pointer has no valid path and locator"
               if bad_locator or not path or banned else None)

    # The path-only clauses do not depend on locator validity.
    role = next((e["role"] for e in cfg["gated"] if e["path"] == path), None)
    is_record = path and (role in ("record", "lock") or (
        role not in ("narrative", "procedure")
        and any(fnmatch.fnmatchcase(path, pattern) for pattern in cfg["pointers"]["repo_targets"])))
    if isinstance(written, str) and not is_record:
        add("REG-12", "repo pointer does not name an allowed record")
    if not repo_locator_types(pointer):
        return  # REG-01 owns the type defect. Only REG-12's path clauses apply.
    if not path:
        if problem:
            add("REG-07", problem)
        return

    target = file_arg(root, path)
    try:
        mode = target.path.stat().st_mode
    except (FileNotFoundError, NotADirectoryError):
        add("REG-07", problem or "repo pointer file is absent")
        return
    if not stat.S_ISREG(mode):
        add("REG-07", problem or "repo pointer does not name a regular file")
        return
    if problem:
        add("REG-07", problem)
    if has_lines == has_fragment:
        return
    locator = pointer["lines"] if has_lines else pointer["fragment"]
    data = target.read()
    text = decode(data, target.label)
    lines = physical(text)
    if has_lines:
        span = span_lines(locator)
        if span is None or span[1] > len(lines):
            if not problem:
                add("REG-07", "repo pointer has a line range outside the file")
            return
        first, last = span
        expected = pointer.get("digest")
        if not problem and isinstance(expected, str) and digest("".join(line + "\n" for line in lines[first - 1:last]))[:16] != expected:
            add("REG-07", "repo pointer line digest differs")
    else:
        text = "\n".join(lines) + ("\n" if text.endswith("\n") else "")
        offset = text.find(locator)
        if not locator or offset < 0 or text.find(locator, offset + 1) >= 0:
            if not problem:
                add("REG-07", "repo pointer fragment does not occur exactly once")
            return
        first = text.count("\n", 0, offset) + 1
        last = text.count("\n", 0, offset + len(locator) - 1) + 1
    if not is_record:
        return
    if (path.endswith((".py", ".sh", ".cmake")) or PurePosixPath(path).name == "CMakeLists.txt"
            or path == cfg["records"]["sensitivity"]):
        starters = ("#",)
    elif path.endswith((".md", ".txt", ".json", ".tsv", ".lock")):
        starters = ()
    else:
        starters = ("//", "/*", "*")
    stripped = (line.strip(SEP) for line in lines[first - 1:last])
    blank_or_comment = all(not line or line.startswith(starters) for line in stripped)
    key_lines = assessment_lines(text) if role == "lock" else []
    if blank_or_comment or any(first <= line <= last
                               and lines[line - 1].startswith(LOCK_KEYS) for line in key_lines):
        add("REG-12", "repo pointer cites only blank or comment lines, or a lock assessment")


def check_claim(root, cfg, entry, excerpts, add):
    pointers = entry.get("pointers")
    has_pointer_list = isinstance(pointers, list)
    if has_pointer_list and not pointers:
        add("REG-06", "active claim has no pointer")
    pointers = pointers if has_pointer_list else []
    for pointer in pointers:
        if not isinstance(pointer, dict):
            continue
        kind = pointer.get("kind")
        if not isinstance(kind, str) or kind not in POINTER_KEYS:
            add("REG-06", "missing or unknown pointer kind")
        elif kind == "repo":
            check_repo(root, cfg, pointer, add)
        elif kind == "run":
            selector = pointer.get("selector")
            if not isinstance(selector, str) or not selector or "expect" not in pointer:
                add("REG-09", "run pointer needs a nonempty selector and an expect value")
        elif isinstance(pointer.get("excerpt"), str):
            ident = pointer["excerpt"]
            if ident not in excerpts or excerpts[ident][1] not in cfg["pointers"]["excerpt_authorities"]:
                add("REG-08", "excerpt pointer is unknown or has an ineligible authority")
    text = entry.get("assertion")
    if not isinstance(text, str):
        return
    scope, temporary, placeholder, quotes, outside_words = assertion_sentences(text)
    last = text[:-1] if text.endswith("\r") else text
    if (not text or "\n" in text or not last.endswith(".") or len(scope) != 1
            or outside_words > cfg["limits"]["claim_max_words"]):
        add("REG-04", "assertion is not one bounded sentence ending in a period")
    if (";" in temporary or LIST_IN_ASSERTION.search(temporary)
            or any(token in {"also", "additionally", "respectively", "and/or"}
                   for _, token in words_and_tokens(temporary, placeholder))):
        add("REG-05", "assertion combines claims")
    records = [p for p in pointers if isinstance(p, dict)]
    excerpt_ids = {p["excerpt"] for p in records
                   if p.get("kind") == "excerpt" and isinstance(p.get("excerpt"), str)}
    if has_pointer_list and any(ident not in excerpt_ids for _, _, ident, _ in quotes):
        add("REG-17", "assertion quotes an excerpt it does not point at")
    pats = cfg["patterns"]
    needed = set()
    quantifier = False
    for sentence in scope:
        q, n_of_m, counts = patterns(sentence.text, placeholder, pats)
        quantifier |= q
        needed.update(n_of_m)
        needed.update(counts)
    if quantifier:
        add("REG-16", "assertion contains a scope quantifier")
    if has_pointer_list and needed:
        backed = {p["expect"] for p in records if p.get("kind") == "run" and type(p.get("expect")) is int}
        for ident in excerpt_ids:
            if ident in excerpts and excerpts[ident][1] in cfg["pointers"]["number_authorities"]:
                for _, token in words_and_tokens(normalized(excerpts[ident][0])):
                    value = number(token, pats)
                    if value is not None:
                        backed.add(value)
                    backed.update(ratio_parts(token))
        if needed - backed:
            add("REG-10", "assertion contains an unbacked number")


def lint_claims(root, cfg, files, excerpts, findings):
    active = set()
    if not files:
        return active
    file = files[0]
    raw = decode(file.read(), file.label)
    try:
        data = parse_json(raw)
    except (ValueError, RecursionError):
        findings.add("REG-01", file.label, "claims file does not parse")
        return active
    if (not exact(data, "schema prefix claims") or type(data["schema"]) is not int or data["schema"] != 1
            or not isinstance(data["prefix"], str) or not isinstance(data["claims"], list)):
        findings.add("REG-01", file.label, "claims file has invalid top-level fields")
        if (not isinstance(data, dict) or not isinstance(data.get("claims"), list)
                or not isinstance(data.get("prefix"), str)):
            return active
    seen = set()
    assertions = set()
    sequence_reported = False
    locations = EntryLocations(raw)
    id_pattern = re.compile(re.escape(data["prefix"]) + r"-[0-9]{4}")
    for index, entry in enumerate(data["claims"], 1):
        if not isinstance(entry, dict):
            findings.add("REG-01", file.label, "claim entry is not an object")
            continue
        ident = entry.get("id")
        ident = ident if isinstance(ident, str) else None
        line = locations.line(ident)

        def add(rule, message):
            findings.add(rule, file.label, message, line, ident=ident)

        status = entry.get("status")
        pointers = entry.get("pointers")
        if (ident is None or status not in ("active", "retired") or not isinstance(entry.get("assertion"), str)
                or set(entry) != ENTRY_KEYS or not isinstance(pointers, list)):
            add("REG-01", "claim entry has a wrong type, missing field or unexpected key")
        elif any(not pointer_fields(pointer) for pointer in pointers):
            add("REG-01", "pointer has a wrong type, missing field or unexpected key")
        if ident is not None:
            if not id_pattern.fullmatch(ident) or ident in seen:
                add("REG-02", "claim id has the wrong form or is repeated")
            seen.add(ident)
            if (id_pattern.fullmatch(ident) and not sequence_reported
                    and ident != data["prefix"] + "-" + format(index, "04d")):
                add("REG-03", "claim ids are not consecutive from 0001")
                sequence_reported = True
        if status != "active":
            continue
        if ident is not None:
            active.add(ident)
        check_claim(root, cfg, entry, excerpts, add)
        if isinstance(entry.get("assertion"), str):
            text = normalized(entry["assertion"])
            if text in assertions:
                add("REG-14", "active claim duplicates an earlier assertion")
            assertions.add(text)
    return active


def lint_citations(root, cfg, files, active, findings):
    def scan(text, label, line):
        for start in CLAIM_START.finditer(text):
            token = CLAIM.match(text, start.start())
            if not token:
                findings.add("REG-15", label, "malformed claim citation", line)
            elif token[1] not in active:
                findings.add("REG-13", label, "citation does not name an active claim", line, ident=token[1])

    def markdown(text, label, fixed=None):
        doc = Markdown(text)
        for block in doc.blocks:
            if block.kind == "fence":
                continue
            for row in range(block.first, block.last):
                scan(doc.lines[row], label, row + 1 if fixed is None else fixed)

    gated = {entry["path"]: entry["role"] for entry in cfg["gated"]}
    gated.setdefault(cfg["index"]["path"], "record")
    for path, role in gated.items():
        file = file_arg(root, path)
        data = file.read(absent=True)
        if data is not None:
            text = decode(data, file.label)
            if role == "lock":
                _, assessments = read_lock(text, file.label)
                for line, paragraph in assessments:
                    scan(paragraph, file.label, line)
            else:
                markdown(text, file.label)
    for file in files:
        text = decode(file.read(), file.label)
        data = json_data(text, file.label)
        locations = EntryLocations(text)
        for entry in data_entries(data, "templates", file.label):
            line = locations.line(string_field(entry, "id", file.label))
            markdown(string_field(entry, "text", file.label), file.label, line)


def check(root, cfg, files):
    findings = Findings()
    excerpts = excerpt_records(files["excerpts"])
    active = lint_claims(root, cfg, files["claims"], excerpts, findings)
    lint_citations(root, cfg, files["templates"], active, findings)
    return findings


def registry_vectors():
    pats = fixture_config()["patterns"]

    def observed(text):
        scope, _, placeholder, _, _ = assertion_sentences(text)
        return [patterns(s.text, placeholder, pats) for s in scope]

    vector(6, normalized("The  **gate**\n   > artefact\u2019s \\| x") == "The **gate** artefact's | x")
    scope_yes = ("every red and blue record", "each of the 40 alpha mutants",
                 "12 of the 40 alpha configurations", "all nine controls")
    scope_no = ("every listed row", "Only the lock lands.",
                "every part of the five long and detailed arguments about a control", "for every row, the control")
    vector(7, all(any(q or n for q, n, _ in observed(s)) for s in scope_yes),
           all(not any(q or n for q, n, _ in observed(s)) for s in scope_no))
    count_yes = ("on 31/40 of them", "the 40 alpha mutants", "7,000,000 states", "the nine beta scenarios")
    count_no = ("row T3-65 of the configuration", "2031-01-02", "part 4 names the kinds",
                "(its part 4); the X records")
    vector(8, all(any(c for _, _, c in observed(s)) for s in count_yes),
           all(not any(c for _, _, c in observed(s)) for s in count_no))
    scope, _, _, _, _ = assertion_sentences("**Gate (Q-06).** The check runs, e.g. on `ab`. Done.")
    vector(9, [s.original for s in scope] == ["**Gate (Q-06).**", "The check runs, e.g. on `ab`.", "Done."])

    quote = "\u201cA b.\u201d [signed:DOC:1]"
    table = Markdown("| " + quote + " | \u201cA b.\u201d |")
    quoted = Markdown("> \u201cA\n> b.\u201d [signed:DOC:1]")
    vector(15, len(list(quotation_spans(quote + " and \u201cc\u201d"))) == 1,
           [normalized(q[3]) for part, _ in quoted.quote_scopes(quoted.blocks[0])
            for q in quotation_spans(part)] == ["A b."],
           [len(list(quotation_spans(part))) for part, _ in table.quote_scopes(table.blocks[0])] == [1, 0],
           not list(quotation_spans("\u201cA \u201cb\u201d c.\u201d [signed:DOC:1]")),
           [normalized(q[3]) for q in quotation_spans('\u201cA "b" c.\u201d [signed:DOC:1]')] == ['A "b" c.'])
    vector(21, digest("a\nb\n")[:16] == "911169ddaaf146af",
           digest(normalized("A  b.")) == "013343fcb3eb9579ec8ca03e09b8c079e98c92cea0aa7d23f180f8f22b5cd111")
    vector(25, observed("The run killed 12 of the 40 alpha mutants.")[0][1] == [12, 40],
           observed("Every alpha mutant is killed.")[0][0],
           observed("Part 4 names the kinds.") == [(False, [], [])])
    text = "See \u201cA b. C d.\u201d [signed:DOC:1]. Every red record passed."
    scope, _, placeholder, _, _ = assertion_sentences(text)
    vector(26, len(scope) == 2, digest(normalized(scope[0].original))[:16] == "f985cbc35fabbb01",
           patterns(scope[0].text, placeholder, pats) == (False, [], []),
           not figure_pattern(scope[0].text, placeholder, pats), observed(text)[1][0],
           observed("See " + quote + " every red record passed.") == [(True, [], [])],
           observed("every " + quote + " record")[0][0], not observed("every " + quote + ", record")[0][0],
           len(observed("The rule is \u201cA b. C d.\u201d [signed:DOC:1].")) == 1)
    vector(28, all(not list(quotation_spans(s)) for s in ("a\u201d b", "a \u201cb c", "x\u201d [signed:DOC:1] y")))

    nested = "\u201cA \u201cb c.\u201d [signed:DOC:1] d\u201d e"
    failed = "\u201cA b.\u201d x\n\u201cc d\ne [signed:DOC:1 f"
    pointer = "\u201cA \u201cb\u201d c.\u201d [signed:DOC:1]"
    crossings = ('a \u201cB <!--g:t-->7<!--/g--> c.\u201d [signed:DOC:1]',
                 '<!--g:t-->\u201cB.\u201d [signed:DOC:1]<!--/g-->')

    def overlap_case(text):
        spans = list(quotation_spans(text))
        inline = [(a.start(), b.end()) for a, b in inline_pairs(list(INLINE_MARKER.finditer(text)))]
        if len(spans) != 1 or len(inline) != 1:
            return False
        a, b, _, _ = spans[0]
        lo, hi = inline[0]
        temporary, _, mark = masked(text, spans, inline)
        return a < hi and lo < b and temporary.count(mark) == 1

    vector(31, [normalized(q[3]) for q in quotation_spans(nested)] == ['A "b c.'],
           not list(quotation_spans(failed)) and not list(signed_tokens(failed, [])),
           not list(quotation_spans(pointer)) and [m[1] for m in signed_tokens(pointer, [])] == ["DOC:1"],
           all(map(overlap_case, crossings)),
           observed("The task <!--g:t--> used 2 records <!--/g-->.") == [(False, [], [2])])


def registry_id_vector(root):
    cfg = fixture_config()
    path = cfg["evidence"]["claims"]
    file = file_arg(root, path)
    cases = (
        (["PB-0001", "PB-2", "PB-0003"], [("REG-02", path, 12, 12, "PB-2")]),
        (["PB-0001", "PB-0003", "PB-0004"], [("REG-03", path, 12, 12, "PB-0003")]),
        (["PB-0001", "PB-0001", "PB-0003"],
         [("REG-02", path, 12, 12, "PB-0001"), ("REG-03", path, 12, 12, "PB-0001")]),
        (["PB-0001", "XY-0002", "PB-0004"],
         [("REG-02", path, 12, 12, "XY-0002"), ("REG-03", path, 18, 18, "PB-0004")]),
    )
    matches = []
    for ids, expected in cases:
        entries = [{"id": ident, "status": "retired", "assertion": "", "pointers": []} for ident in ids]
        put(root, path, {"schema": 1, "prefix": "PB", "claims": entries})
        findings = Findings()
        lint_claims(root, cfg, [file], {}, findings)
        matches.append(findings.keys() == expected)
    vector(33, *matches)

    # ER-29 does not make compact JSON or CRLF a registry defect.
    valid = {"schema": 1, "prefix": "PB",
             "claims": [{"id": "PB-0001", "status": "retired", "assertion": "", "pointers": []}]}
    put(root, path, json.dumps(valid, separators=(",", ":")) + "\r\n")
    findings = Findings()
    lint_claims(root, cfg, [file], {}, findings)
    assert not findings.items, findings.keys()


    doc = cfg["gated"][0]["path"]
    cfg["gated"] = cfg["gated"][:1]
    put(root, doc, "[claim:PB-0001] [claim:PB-0002 [claim: [claim:PB-0001\n")
    findings = Findings()
    lint_citations(root, cfg, [], {"PB-0001"}, findings)
    assert findings.keys() == [("REG-15", doc, 1, 1, None)] * 3


def registry_paragraph_vector(root):
    cfg = fixture_config()
    path = cfg["evidence"]["claims"]
    file = file_arg(root, path)
    q = "a \u201cB\n> c.\u201d [signed:DOC:1] d\n  > e"
    quantifier = "Every\n> red and blue big record passed."
    paragraph = JsonParagraph(q)
    scan, offsets = paragraph.quote_text()
    _, _, _, quotes, outside = assertion_sentences(q)
    spans = [part for a, b, _, _ in quotes for part in original_spans(offsets, a, b)]
    quoted = [word[0] for word in WORD.finditer(q)
              if any(lo < word.end() and word.start() < hi for lo, hi in spans)]
    prefix_words = [word[0] for word in WORD.finditer(q)
                    if any(base <= word.start() and word.end() <= base + end for _, base, end in paragraph.lines)]
    scope, _, placeholder, _, _ = assertion_sentences(quantifier)
    unit = "Every red and blue big record passed."

    def check_assertion(text):
        entry = {"id": "PB-0001", "status": "active", "assertion": text,
                 "pointers": [{"kind": "excerpt", "excerpt": "DOC:1"}]}
        put(root, path, {"schema": 1, "prefix": "PB", "claims": [entry]})
        findings = Findings()
        lint_claims(root, cfg, [file], {"DOC:1": ("B c.", "record")}, findings)
        return findings.keys()

    reg04 = ("REG-04", path, 6, 6, "PB-0001")
    reg16 = ("REG-16", path, 6, 6, "PB-0001")
    vector(40, len(paragraph.lines) == 3, len(quotes) == 1 and normalized(quotes[0][3]) == "B c.",
           quoted == ["\u201cB", "c.\u201d", "[signed:DOC:1]"] and prefix_words == [">", ">"],
           len(WORD.findall(q)) == 8 and outside == 5,
           [word for word in WORD.findall(q) if word not in quoted + prefix_words] == ["a", "d", "e"],
           scan.replace("\n", " ") == "a \u201cB c.\u201d [signed:DOC:1] d e",
           "\n" in q and not q.endswith(".") and check_assertion(q) == [reg04],
           [sentence.original for sentence in scope] == [unit],
           patterns(scope[0].text, placeholder, cfg["patterns"]) == (True, [], []),
           "\n" in quantifier and quantifier.endswith(".") and check_assertion(quantifier) == [reg04, reg16],
           check_assertion(unit) == [reg16])
    assert check_assertion(">also runs.") == [("REG-05", path, 6, 6, "PB-0001")]
    assert check_assertion(">2 scenarios ran.") == [("REG-10", path, 6, 6, "PB-0001")]

    # JSON stays one paragraph even when its lines resemble Markdown blocks.
    sample = ("> \u201cOuter\r\n> ```\r\n> # H\n> | x |\n> - item\n> <!-- gen:begin t -->\n"
              ">\n\n> end.\u201d [signed:DOC:1]\n")
    paragraph = JsonParagraph(sample)
    assert len(paragraph.lines) == 9
    quote_text, _ = paragraph.quote_text()
    assert quote_text == "\u201cOuter\n```\n# H\n| x |\n- item\n<!-- gen:begin t -->\nend.\u201d [signed:DOC:1]"
    assert [q[1] for q in signed_tokens(quote_text, list(quotation_spans(quote_text)))] == ["DOC:1"]
    assert len(assertion_sentences(sample)[3]) == 1


def registry_rule_fixtures(root):
    """ER-45: each accepted twin and each complete JSON result go through main."""
    cfg = fixture_config()
    narrative, procedure, *_, lock = [e["path"] for e in cfg["gated"]]
    claims = cfg["evidence"]["claims"]
    excerpts = cfg["evidence"]["excerpts"][0]
    templates = cfg["evidence"]["templates"]
    index = cfg["index"]["path"]
    cfg["evidence"]["extract"] = None
    source = "scripts/proof.py"
    excerpt_records_json = {"schema": 1, "documents": [{"id": "DOC", "authority": "record"},
                                                        {"id": "FND", "authority": "finding"}],
                            "excerpts": [{"id": "DOC:1", "text": "A green light."},
                                         {"id": "DOC:2", "text": "A blue light."},
                                         {"id": "FND:1", "text": "A reported light."}], "terms": []}
    lock_text = json.dumps({"assessment": "Top.", "last_full_qualification": {"assessment": "Nested."},
                            "tier": "full"}, sort_keys=True, indent=2) + "\n"

    def run_pointer(expect=0, **changes):
        return dict({"kind": "run", "selector": "count()", "expect": expect}, **changes)

    def excerpt(ident="DOC:1"):
        return {"kind": "excerpt", "excerpt": ident}

    def repo(path=source, **locator):
        return dict({"kind": "repo", "path": path}, **locator)

    def claim(**changes):
        return dict({"id": "PB-0001", "status": "active", "assertion": "The light is green.",
                     "pointers": [run_pointer()]}, **changes)

    def document(*entries, schema=1):
        rows = ",\n".join("    " + json.dumps(entry) for entry in entries)
        return '{"schema": ' + str(schema) + ',\n "prefix": "PB",\n "claims": [\n\n' + rows + "\n ]}\n"

    common = {CONFIG: cfg, claims: document(claim()), excerpts: excerpt_records_json,
              templates: {"schema": 1, "templates": []}, source: "# fixture note\ntally = 2\n",
              narrative: "Open light.\n", procedure: "Second light.\n", lock: lock_text,
              "test/proof.cpp": "// tally\n/* block\n* continuation\nint tally = 2;\n",
              "test/sample/CMakeLists.txt": "# tally note\ntally = 2\n",
              cfg["records"]["sensitivity"]: "# tally note\nprobe.sc\n",
              "elsewhere.dat": "tally = 2\n"}

    msg = {
        "parse": "claims file does not parse", "top": "claims file has invalid top-level fields",
        "entry": "claim entry has a wrong type, missing field or unexpected key",
        "pointer": "pointer has a wrong type, missing field or unexpected key",
        "id": "claim id has the wrong form or is repeated", "sequence": "claim ids are not consecutive from 0001",
        "sentence": "assertion is not one bounded sentence ending in a period", "combined": "assertion combines claims",
        "empty": "active claim has no pointer", "kind": "missing or unknown pointer kind",
        "locator": "repo pointer has no valid path and locator", "absent": "repo pointer file is absent",
        "range": "repo pointer has a line range outside the file", "digest": "repo pointer line digest differs",
        "fragment": "repo pointer fragment does not occur exactly once",
        "excerpt": "excerpt pointer is unknown or has an ineligible authority",
        "run": "run pointer needs a nonempty selector and an expect value",
        "unbacked": "assertion contains an unbacked number", "target": "repo pointer does not name an allowed record",
        "record": "repo pointer cites only blank or comment lines, or a lock assessment",
        "citation": "citation does not name an active claim", "duplicate": "active claim duplicates an earlier assertion",
        "malformed": "malformed claim citation", "scope": "assertion contains a scope quantifier",
        "quote": "assertion quotes an excerpt it does not point at",
    }

    def f(rule, key, line=5, ident="PB-0001", path=claims):
        return expected_finding("REG-" + rule, path, msg[key], line, ident)

    serial = 0
    book = FixtureBook("r")

    def twin(expected, bad, good=None, vector_number=None):
        nonlocal serial
        serial += 1
        for version, changes, findings in (("bad", bad, expected), ("good", good or {}, [])):
            if vector_number == 42 and version == "good":
                continue  # VEC-42 states only the repo-pointer runs.
            work = root / str(serial) / version
            values = changes(work) if callable(changes) else changes
            for path, value in {**common, **values}.items():
                if value is not None:
                    put(work, path, value)
            book.run(serial, version, ["check", "--root", str(work), "--format", "json"], findings, expected, vector_number)

    def change(expected, bad, good=None, *, vector_number=None, **shared):
        bad_overrides = {claims: document(claim(**bad)), **shared}
        clean = {claims: document(claim(**(good or {}))), **shared}
        twin(expected, bad_overrides, clean, vector_number)

    def locator(path, line, text):
        return repo(path, lines=str(line), digest=digest(text + "\n")[:16])

    # REG-01: parse, schema, types, and unexpected keys.
    compact = '{"schema":1,"prefix":"PB","claims":[]}'
    twin([f("01", "parse", 1, None)], {claims: compact[:-1]}, {claims: compact})
    twin([f("01", "parse", 1, None)], {claims: compact.replace('"schema":1', '"schema":1,"schema":1')},
         {claims: compact})
    valid = document(claim())
    twin([f("01", "parse", 1, None)], {claims: valid.replace('"id": "PB-0001"',
                                                           '"id": "PB-0001", "id": "PB-0001"')},
         {claims: valid})
    valid = document(claim(pointers=[run_pointer()]))
    twin([f("01", "parse", 1, None)], {claims: valid.replace('"expect": 0', '"expect": NaN')}, {claims: valid})
    twin([f("01", "top", 1, None)], {claims: document(claim(), schema=2)})
    change([f("01", "entry")], {"assertion": False})
    change([f("01", "entry")], {"comment": "metadata"})
    twin([f("02", "id", ident="PB-01")], {claims: document(claim(id="PB-01"))})
    second = claim(id="PB-0002", status="retired", assertion="", pointers=[])
    twin([f("02", "id", 6), f("03", "sequence", 6)],
         {claims: document(claim(), dict(second, id="PB-0001"))}, {claims: document(claim(), second)})
    twin([f("03", "sequence", 6, "PB-0003")],
         {claims: document(claim(), dict(second, id="PB-0003"))}, {claims: document(claim(), second)})

    for bad, good in (("", "Glows."), ("Light\nglows.", "Light glows."), ("Light glows!", "Light glows."),
                      ("Light glows. Night fades.", "Light glows, Night fades."),
                      ("word " * 40 + "last.", "word " * 39 + "last."),
                      ("Light glows!\r", "Light glows.\r")):
        change([f("04", "sentence")], {"assertion": bad}, {"assertion": good})
    for bad, good in (("Lights glow; then fade.", "Lights glow, then fade."),
                      ("The (i) lamp glows.", "The lamp glows.")):
        change([f("05", "combined")], {"assertion": bad}, {"assertion": good})
    for token in ("also", "additionally", "respectively", "and/or"):
        change([f("05", "combined")], {"assertion": "A lamp " + token + " glows."}, {"assertion": "A lamp glows."})

    change([f("06", "empty")], {"pointers": []})
    twin([f("01", "entry")], {claims: document({k: v for k, v in claim().items() if k != "pointers"})})
    change([f("01", "entry")], {"pointers": None})
    for pointer in ({}, {"kind": "other"}, {"kind": None}, {"kind": []}):
        change([f("06", "kind")], {"pointers": [dict(pointer, selector="count()", expect=0)]})
    clean_repo = repo(fragment="tally = 2")
    change([f("07", "locator")], {"pointers": [repo()]}, {"pointers": [clean_repo]})
    change([f("07", "locator")], {"pointers": [repo(lines="2", digest=digest("tally = 2\n")[:16], fragment="tally")]},
           {"pointers": [repo(fragment="tally")]})
    twin([f("07", "locator"), f("12", "target")],
         lambda work: {claims: document(claim(pointers=[repo(str(work / source), fragment="tally")]))},
         {claims: document(claim(pointers=[repo(fragment="tally")]))})
    change([f("07", "locator")], {"pointers": [repo("scripts/../scripts/proof.py", fragment="tally")]},
           {"pointers": [repo(fragment="tally")]})
    missing_source = "scripts/absent.py"
    payload = document(claim(pointers=[repo(missing_source, fragment="tally")]))
    twin([f("07", "absent")], {claims: payload}, {claims: payload, missing_source: "tally"})
    cited = locator(source, 2, "tally = 2")
    change([f("07", "range")], {"pointers": [dict(cited, lines="3")]}, {"pointers": [cited]})
    change([f("07", "digest")], {"pointers": [dict(cited, digest="0" * 16)]}, {"pointers": [cited]})
    for fragment in ("nonexistent", "t"):
        change([f("07", "fragment")], {"pointers": [repo(fragment=fragment)]}, {"pointers": [clean_repo]})
    for text, pointer, expected in (
        ("", repo(lines="1", digest="0" * 16), f("07", "range")),
        ("\n", repo(lines="1", digest="01ba4719c80b6fe9"), f("12", "record")),
        ("\n", repo(lines="1-2", digest="0" * 16), f("07", "range")),
        ("\n", repo(lines="2", digest="0" * 16), f("07", "range")),
        ("\n", repo(lines="1", digest="01ba4719c80b6fe9", fragment="x"), f("07", "locator")),
    ):
        change([expected], {"pointers": [pointer]}, vector_number=42, **{source: text})
    # The newline is the last character of the comment and not part of the next line.
    change([f("12", "record")], {"pointers": [repo(fragment="# fixture note\n")]},
           {"pointers": [repo(fragment="tally = 2\n")]})
    change([f("07", "locator"), f("12", "record")], {"pointers": [repo(lines="1")]})
    for bad in ("DOC:9", "FND:1"):
        change([f("08", "excerpt")], {"pointers": [excerpt(bad)]}, {"pointers": [excerpt()]})
    twin([f("09", "run")], {claims: document(claim(pointers=[{"kind": "run", "selector": "count()"}]))})
    for selector in ("", False):
        change([f("09", "run")], {"assertion": "Two records exist.", "pointers": [run_pointer(2, selector=selector)]},
               {"assertion": "Two records exist.", "pointers": [run_pointer(2)]})
    change([f("01", "pointer"), f("09", "run")],
           {"assertion": "Two records exist.", "pointers": [{"kind": "run", "expect": 2, "note": "x"}]},
           {"assertion": "Two records exist.", "pointers": [run_pointer(2)]})
    change([f("01", "pointer")], {"assertion": "Two records exist.", "pointers": [run_pointer(2, note="x")]},
           {"assertion": "Two records exist.", "pointers": [run_pointer(2)]})
    for assertion, missing, backed in (
        ("Two green scenarios ran.", [3], [2]),
        ("On 31/40 of them.", [31, 41], [31, 40]),
        ("On 31/40 of them.", [32, 40], [31, 40]),
        ("The run killed 12 of the 40 alpha mutants.", [13, 40], [12, 40]),
        ("The run killed 12 of the 40 alpha mutants.", [12, 41], [12, 40]),
    ):
        change([f("10", "unbacked")], {"assertion": assertion, "pointers": list(map(run_pointer, missing))},
               {"assertion": assertion, "pointers": list(map(run_pointer, backed))})
    old = dict(excerpt_records_json, excerpts=[{"id": "DOC:1", "text": "Signal\n>3"}])
    new = dict(excerpt_records_json, excerpts=[{"id": "DOC:1", "text": "Signal\n>2"}])
    numbered = document(claim(assertion="Two green scenarios ran.", pointers=[excerpt()]))
    twin([f("10", "unbacked")], {claims: numbered, excerpts: old}, {claims: numbered, excerpts: new})

    target_cfg = dict(cfg, pointers=dict(cfg["pointers"], repo_targets=[*cfg["pointers"]["repo_targets"],
                                                                     cfg["package"] + "/*.md"]))
    for path, fragment in ((narrative, "Open"), (procedure, "Second")):
        payload = document(claim(pointers=[repo(path, fragment=fragment)]))
        allow_cfg = dict(target_cfg, gated=[entry for entry in cfg["gated"] if entry["path"] != path])
        twin([f("12", "target")], {CONFIG: target_cfg, claims: payload}, {CONFIG: allow_cfg, claims: payload})
    payload = document(claim(pointers=[repo("elsewhere.dat", fragment="tally")]))
    allowing = dict(cfg, pointers=dict(cfg["pointers"], repo_targets=[*cfg["pointers"]["repo_targets"], "elsewhere.dat"]))
    twin([f("12", "target")], {claims: payload}, {claims: payload, CONFIG: allowing})
    for pointer, extra in ((repo(narrative), f("07", "locator")),
                           (repo(narrative, fragment="Open", note="x"), f("01", "pointer")),
                           (repo(narrative, lines=1, digest="x"), f("01", "pointer"))):
        change([f("12", "target"), extra], {"pointers": [pointer]}, {"pointers": [clean_repo]})
    for field in ('"assessment": "Top."', '"assessment": "Nested."'):
        change([f("12", "record")], {"pointers": [repo(lock, fragment=field)]},
               {"pointers": [repo(lock, fragment='"tier": "full"')]})
    for target in (source, "test/sample/CMakeLists.txt", cfg["records"]["sensitivity"]):
        clean_text = "probe.sc" if target == cfg["records"]["sensitivity"] else "tally = 2"
        comment = "# tally note" if target != source else "# fixture note"
        change([f("12", "record")], {"pointers": [locator(target, 1, comment)]},
               {"pointers": [locator(target, 2, clean_text)]})
    for fragment in ("// tally", "/* block", "* continuation"):
        change([f("12", "record")], {"pointers": [repo("test/proof.cpp", fragment=fragment)]},
               {"pointers": [repo("test/proof.cpp", fragment="int tally")]})

    for rule, word, key, bad_id in (("13", "[claim:PB-0002]", "citation", "PB-0002"),
                                    ("15", "[claim:PB-0001", "malformed", None)):
        for path in (narrative, index, templates):
            if path == templates:
                def template(text):
                    return {"schema": 1, "templates": [{"id": "fixture", "text": text}]}
                twin([f(rule, key, 5, bad_id, path)], {path: template(word)}, {path: template("[claim:PB-0001]")})
            else:
                twin([f(rule, key, 1, bad_id, path)], {path: word}, {path: "[claim:PB-0001]"})
    twin([f("14", "duplicate", 6, "PB-0002")],
         {claims: document(claim(), claim(id="PB-0002", assertion="The  light is green."))},
         {claims: document(claim(), claim(id="PB-0002", assertion="The  lamp is green."))})
    change([f("16", "scope")], {"assertion": "Every red scenario ran."}, {"assertion": "Every red lamp ran."})
    assertion = "It says \u201cEvery red scenario ran.\u201d [signed:DOC:1]."
    quoted_excerpt = dict(excerpt_records_json, excerpts=[{"id": "DOC:1", "text": "Every red scenario ran."},
                                                           {"id": "DOC:2", "text": "A blue light."}])
    change([f("17", "quote")], {"assertion": assertion, "pointers": [excerpt("DOC:2")]},
           {"assertion": assertion, "pointers": [excerpt()]}, **{excerpts: quoted_excerpt})

    # X01: root-relative dot spelling still has one canonical finding path.
    dotted = dict(cfg, gated=[dict(e, path="./" + e["path"]) for e in cfg["gated"]])
    twin([f("13", "citation", 1, "PB-0002", narrative)],
         {CONFIG: dotted, narrative: "[claim:PB-0002]"}, {CONFIG: dotted, narrative: "[claim:PB-0001]"})

    # Duplicate members in non-owned input are an input error, not REG-01.
    foreign = root / "foreign"
    for path, value in common.items():
        put(foreign, path, value)
    args = ["check", "--root", str(foreign), "--format", "json"]
    check_cli(args, fixture="ER-42 valid foreign data")
    put(foreign, templates, '{"schema":1,"templates":[],"templates":[]}')
    check_cli(args, status=2, fixture="ER-42 invalid foreign data", stderr_contains="error: invalid JSON")
    change([f("01", "pointer")],
           {"pointers": [repo(None)]}, {"pointers": [clean_repo]})
    absent = "scripts/probe-absent.py"
    twin([f("01", "pointer")],
         {claims: document(claim(pointers=[repo(absent, lines=1, digest="irrelevant")]))},
         {claims: document(claim(pointers=[repo(absent, fragment="ready")])), absent: "ready"})

    ratio = document(claim(assertion="Two records exist.", pointers=[excerpt()]))
    unbacked = dict(excerpt_records_json, excerpts=[{"id": "DOC:1", "text": "Ratio 1/3."}])
    backed = dict(excerpt_records_json, excerpts=[{"id": "DOC:1", "text": "Ratio 1/2."}])
    twin([f("10", "unbacked")], {claims: ratio, excerpts: unbacked}, {claims: ratio, excerpts: backed})

    record = cfg["gated"][2]["path"]
    nondefault_lock = cfg["package"] + "/run.lock"
    for path, data, fragment, role in ((record, "proof", "proof", "record"),
                                        (nondefault_lock, lock_text, '"tier": "full"', "lock")):
        payload = document(claim(pointers=[repo(path, fragment=fragment)]))
        disabled = [entry for entry in cfg["gated"] if entry["path"] != path]
        twin([f("12", "target")], {claims: payload, path: data, CONFIG: dict(cfg, gated=disabled)},
             {claims: payload, path: data, CONFIG: dict(cfg, gated=[*disabled, {"path": path, "role": role}])})

    change([f("12", "record")], {"pointers": [locator(source, 1, "")]},
           {"pointers": [locator(source, 2, "tally")]}, **{source: "\ntally\n"})
    # Preserve the old independent out-of-root shape regressions.
    for written in ("/" + "missing-record.py", "../record.py"):
        change([f("07", "locator"), f("12", "target")], {"pointers": [repo(written, fragment="tally")]},
               {"pointers": [clean_repo]})

    twin([f("01", "entry")], {claims: document({k: v for k, v in claim().items() if k != "assertion"})})
    change([f("01", "pointer")], {"pointers": [False]})
    change([f("01", "pointer")], {"pointers": [{"kind": "repo", "fragment": "tally = 2"}]}, {"pointers": [clean_repo]})
    change([f("01", "pointer")], {"pointers": [{"kind": "excerpt"}]}, {"pointers": [excerpt()]})
    change([f("01", "pointer")], {"pointers": [dict(cited, digest=1)]}, {"pointers": [cited]})
    change([f("01", "pointer")], {"pointers": [dict(clean_repo, path=None)]}, {"pointers": [clean_repo]})
    twin([f("01", "entry", 1, None)], {claims: document({k: v for k, v in claim().items() if k != "id"})})
    control = root / "no-lf"
    for path, value in {**common, claims: document(claim(pointers=[clean_repo]))}.items():
        put(control, path, value)
    check_cli(["check", "--root", str(control), "--format", "json"], fixture="R4-09 code fragment without LF")

    for i, (authority, ident, expected, label) in enumerate((
        ("recorded", "DOC:1", [f("10", "unbacked")], "REG-10 recorded authority does not back numbers"),
        ("record", "DOC:2", [f("10", "unbacked")], "REG-10 unpointed excerpt does not back numbers"),
        ("record", "DOC:1", [], "REG-10 pointed record backs numbers"),
    )):
        work = root / f"number-authority-{i}"
        records = dict(excerpt_records_json, documents=[{"id": "DOC", "authority": authority}],
                       excerpts=[{"id": "DOC:1", "text": "Count 2."}, {"id": "DOC:2", "text": "Quiet."}])
        values = {**common, excerpts: records,
                  claims: document(claim(assertion="Two records exist.", pointers=[excerpt(ident)]))}
        for path, value in values.items():
            put(work, path, value)
        check_cli(["check", "--root", str(work), "--format", "json"], expected, fixture=label)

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
    def tree(work, value, paths=(), exempt=()):
        put(work, CONFIG, value)
        for name in (*paths, *exempt):
            if name not in fixture_files:
                put(work, name, "light")
        for name, data in fixture_files.items():
            put(work, name, data)

    command = ["--format", "json"]

    def invocation(work):
        return ["check", "--root", str(work)] + command

    for i, value in enumerate(bad):
        work = root / ("bad-" + str(i))
        tree(work, value, [a, b, v])
        for strict in ([], ["--strict"]):
            check_cli(invocation(work) + strict, status=2, fixture="VEC-47 config " + str(i + 1))
    for i, (value, paths, exempt) in enumerate(good):
        work = root / ("good-" + str(i))
        tree(work, value, paths, exempt)
        check_cli(invocation(work) + ["--strict"], fixture="VEC-47 config " + str(i + 15))
        if i in (0, 1, 2, 3):
            for path in paths:
                put(work, path, "[claim:PB-0009]\n")
            check_cli(invocation(work), [
                expected_finding("REG-13", path, "citation does not name an active claim", 1, "PB-0009")
                for path in paths
            ], fixture="VEC-47 citation paths")

    work = root / "good-5"
    item = os.path.relpath(work / xfile)
    one = invocation(work) + ["--excerpts", item]
    check_cli(one, fixture="VEC-47 single option")
    for second in (item, "./" + item):
        check_cli(one + ["--excerpts", second], status=2, fixture="VEC-47 repeated option")

    # Role paths and option paths remain lexical even when they name a link.
    work = root / "links"
    cfg_link = config([(a, "record")], [b], {})
    tree(work, cfg_link, [], [b])
    (work / a).symlink_to("b.md")
    bad_text = "[claim:PB-0009]"
    put(work, b, bad_text)
    args = invocation(work)
    def named(path):
        return expected_finding("REG-13", path, "citation does not name an active claim", 1, "PB-0009")

    check_cli(args, [named(a)], fixture="ER-47 symlink gate")
    put(work, CONFIG, config([(a, "record"), (b, "record")], [], {}))
    check_cli(args, [named(a), named(b)], fixture="ER-47 distinct link and target")
    ext = work / "linked-claims.json"
    ext.symlink_to(e + "/claims.json")
    put(work, e + "/claims.json", "not JSON")
    check_cli(args + ["--claims", str(ext)], [
        expected_finding("REG-01", "linked-claims.json", "claims file does not parse"), named(a), named(b)
    ], fixture="ER-47 linked option")
    # The gated/index union reads the same lexical file only once.
    index = cfg["index"]["path"]
    put(work, CONFIG, config([("./" + index, "record")], [], {}))
    put(work, e + "/claims.json", claims)
    put(work, index, "[claim:PB-0009]")
    check_cli(args, [named(index)], fixture="ER-47 gated index alias")
    vector(47, len(bad) == 14 and len(good) == 6)



def registry_vector_49(root):
    cfg = fixture_config()
    cfg["evidence"] = dict.fromkeys(EVIDENCE)
    claims = "claims-vector.json"
    cfg["evidence"]["claims"] = claims
    put(root, CONFIG, cfg)
    put(root, "scripts/x.py", "ready\n")
    args = ["check", "--root", str(root), "--format", "json"]
    cases = (("./scripts/x.py", ()), ("scripts/../scripts/x.py", ("REG-07",)), ("./", ("REG-07", "REG-12")))
    for path, rules in cases:
        put(root, claims, {"schema": 1, "prefix": "PB", "claims": [
            {"id": "PB-0001", "status": "active", "assertion": "Ready.",
             "pointers": [{"kind": "repo", "path": path, "fragment": "ready"}]},
        ]})
        check_cli(args, [expected_finding(rule, claims, "repo pointer has no valid path and locator"
                                         if rule == "REG-07" else "repo pointer does not name an allowed record",
                                         6, "PB-0001") for rule in rules], fixture="VEC-49 repo path")
    vector(49, len(cases) == 3)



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
    for i, config in enumerate(bad):
        tree = root / f"bad-{i}"
        round8_tree(tree, config)
        check_cli(["check", "--root", str(tree), "--format", "json"], status=2, fixture="VEC-52 config collision")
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
        args = ["check", "--root", ".", "--format", "json"]
        for option, name in (
            ("--claims", cfg["gated"][0]["path"]),
            ("--templates", "./" + cfg["index"]["path"]),
            ("--excerpts", "./" + cfg["exempt"][0]),
            ("--extract", cfg["gated"][0]["path"]),
        ):
            label = "VEC-52 effective overlap" if option == "--claims" else "ER-54 check overlap " + option
            check_cli(args + [option, name], status=2, fixture=label)
    vector(52, VECTOR_RUNS[52] == 8)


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
    claims = cfg["evidence"]["claims"]
    paths = ("nodir/a.md", "leaf/a.md", "d.md", "dir.md")
    for i, path in enumerate(paths):
        work = root / str(i)
        round8_tree(work, dict(cfg, gated=[*cfg["gated"], {"path": path, "role": "record"}]))
        if i == 1:
            put(work, "leaf", "file")
        elif i == 2:
            (work / path).symlink_to("missing")
        elif i == 3:
            (work / path).mkdir()
        check_cli(["check", "--root", str(work), "--strict", "--format", "json"],
                  status=2 if i == 3 else 0, fixture="VEC-53 gate " + path)
    work = root / "index"
    round8_tree(work, dict(cfg, index=dict(cfg["index"], path="leaf/README.md")))
    put(work, "leaf", "file")
    args = ["check", "--root", str(work), "--strict", "--format", "json"]
    check_cli(args, fixture="VEC-53 absent index")
    (work / claims).unlink()
    (work / claims).mkdir()
    check_cli(args, status=2, fixture="VEC-53 evidence directory")
    (work / claims).rmdir()
    put(work, "src/leaf", "file")
    (work / "src/dir").mkdir()
    for path, message in (("src/leaf/x.py", "repo pointer file is absent"),
                          ("src/dir", "repo pointer does not name a regular file")):
        put(work, claims, {"schema": 1, "prefix": "PB", "claims": [
            {"id": "PB-0001", "status": "active", "assertion": "Ready.",
             "pointers": [{"kind": "repo", "path": path, "fragment": "evidence"}]},
        ]})
        check_cli(args, [expected_finding("REG-07", claims, message, 6, "PB-0001")], fixture="VEC-53 pointer")
    vector(53, len(paths) == 4)



def vector_lock_text():
    value = {"assessment": "Top.", "date": "2031-03-04", "digest": "d", "format": "sample", "label": "L",
             "last_full_qualification": {"assessment": "Nested.", "tier": "full"},
             **{"value_" + str(i): i for i in range(20)}}
    return json.dumps(value, indent=2, sort_keys=True) + "\n"


def registry_round8b_vectors(root):
    cfg = fixture_config()
    round8_tree(root)
    path = cfg["evidence"]["claims"]
    doc = cfg["gated"][0]["path"]
    lock = cfg["records"]["lock"]
    args = ["check", "--root", str(root), "--strict", "--format", "json"]
    run = {"kind": "run", "selector": "count()", "expect": 1}
    entry = {"id": "PB-0001", "status": "active", "assertion": "Light glows.", "pointers": [run]}
    entry_error = "claim entry has a wrong type, missing field or unexpected key"
    pointer_error = "pointer has a wrong type, missing field or unexpected key"
    kind_error = "missing or unknown pointer kind"
    range_error = "repo pointer has a line range outside the file"
    lock_error = "repo pointer cites only blank or comment lines, or a lock assessment"

    def write(*rows):
        put(root, path, '{"schema": 1,\n "prefix": "PB",\n "claims": [\n\n'
            + ",\n".join(json.dumps(row) for row in rows) + "\n ]}\n")

    def finding(rule, message, line=5, ident="PB-0001"):
        return expected_finding("REG-" + rule, path, message, line, ident)

    def check_row(name, row, *expected):
        write(row)
        check_cli(args, expected, fixture=name)

    def without(row, key):
        return {k: value for k, value in row.items() if k != key}

    for row, expected in (
        (without(entry, "pointers"), [finding("01", entry_error)]),
        (dict(entry, pointers=[]), [finding("06", "active claim has no pointer")]),
        (dict(entry, pointers={}, note="x"), [finding("01", entry_error)]),
        (without(dict(entry, status="retired"), "pointers"), [finding("01", entry_error)]),
        (dict(entry, status="retired", pointers=[without(run, "expect")]), []),
        (dict(entry, status="retired", pointers=[{"kind": "wire"}]), []),
    ):
        check_row("VEC-57 entry shape", row, *expected)
    vector(57, True)
    write(dict(entry, assertion=False, note=1, pointers=[False, dict(run, expect=2.0)]),
          dict(entry, id="PB-0002", pointers=[dict(run, note=1), {"kind": "excerpt"}]))
    check_cli(args, [finding("01", entry_error), finding("01", pointer_error, 6, "PB-0002")],
              fixture="ER-60 one finding per entry")
    check_row("ER-60 missing list rules", without(dict(entry, assertion=
              "Two scenarios and also \u201cA b.\u201d [signed:DOC:1]."), "pointers"),
              finding("01", entry_error), finding("05", "assertion combines claims"))

    first = dict(entry, status="retired")
    second = dict(entry, id="PB-0002", pointers=[])
    put(root, doc, "[claim:PB-0002]")
    for row in (dict(second, status="Active"), dict(second, status=True), dict(second, status="withdrawn"),
                without(second, "status")):
        write(first, row)
        check_cli(args, [finding("01", entry_error, 6, "PB-0002"), expected_finding(
            "REG-13", doc, "citation does not name an active claim", ident="PB-0002")], fixture="VEC-58 inactive claim")
    put(root, doc, "Quiet light.\n")
    vector(58, True)

    source = "scripts/measure.py"
    code = "indicator = 7"
    put(root, source, "# note\n" * 13 + code + "\n" + "# note\n" * 6)
    repo = {"kind": "repo", "path": source}
    line = dict(repo, lines="14", digest=digest(code + "\n")[:16])
    line_cases = [(dict(line, lines=14), [finding("01", pointer_error)])]
    line_cases += [(dict(line, lines=value), []) for value in ("14", "014")]
    line_cases += [(dict(line, lines=value), [finding("07", range_error)])
                   for value in ("14-", " 14", "14-9", "0", "+14", "fourteen")]
    line_cases += [
        (dict(repo, fragment=["x"]), [finding("01", pointer_error)]),
        ({"kind": "excerpt", "excerpt": 7}, [finding("01", pointer_error)]),
        (dict(run, selector=7), [finding("09", "run pointer needs a nonempty selector and an expect value")]),
        (dict(run, selector=""), [finding("09", "run pointer needs a nonempty selector and an expect value")]),
        (dict(line, digest="0" * 16, note=1),
         [finding("01", pointer_error), finding("07", "repo pointer line digest differs")]),
    ]
    for pointer, expected in line_cases:
        check_row("VEC-59 typed locator", dict(entry, pointers=[pointer]), *expected)
    vector(59, True)

    unknowns = ({"kind": "wire", "selector": 7, "zz": True}, {"path": source, "lines": 3},
                {"kind": 3}, dict(repo, kind="Repo", fragment="q"))
    for pointer in unknowns:
        check_row("VEC-60 unknown kind", dict(entry, pointers=[pointer]), finding("06", kind_error))
    check_row("ER-60 unknown pointer per occurrence", dict(entry, pointers=list(unknowns)),
              *[finding("06", kind_error)] * len(unknowns))
    vector(60, True)

    put(root, CONFIG, dict(cfg, limits=dict(cfg["limits"], claim_max_words=4)))
    quoted = {"kind": "excerpt", "excerpt": "DOC:1"}
    put(root, cfg["evidence"]["excerpts"][0], {"schema": 1, "documents": [{"id": "DOC", "authority": "record"}],
        "excerpts": [{"id": "DOC:1", "text": "Ab c."}], "terms": []})
    word_cases = (
        ("Kiln logs say plainly \u201cAb c.\u201d [signed:DOC:1].", 4, 7),
        ("Kiln logs say (\u201cAb c.\u201d [signed:DOC:1]).", 3, 6),
        ("Kiln logs say quite plainly \u201cAb c.\u201d [signed:DOC:1].", 5, 8),
        ("Kiln logs say [claim:PB-0002] \u201cAb c.\u201d [signed:DOC:1].", 4, 7),
        ("Kiln logs say plainly [signed:DOC:1].", 5, 5),
        ("Kiln logs say so\u201cAb c.\u201d [signed:DOC:1].", 3, 6),
    )
    for text, count, total in word_cases:
        assert assertion_sentences(text)[4] == count and len(WORD.findall(text)) == total, "VEC-61 words"
        expected = [finding("04", "assertion is not one bounded sentence ending in a period")] if count > 4 else []
        check_row("VEC-61 word cap", dict(entry, assertion=text, pointers=[quoted]), *expected)
    vector(61, True)
    put(root, CONFIG, cfg)

    lock_text = vector_lock_text()
    lock_lines = lock_text.splitlines(keepends=True)
    assert len(lock_lines) == 31 and assessment_lines(lock_text) == [2, 8], "VEC-62 key lines"
    other_lock = "formal/other_model/source.lock"
    put(root, lock, lock_text)
    put(root, other_lock, lock_text)
    for target, value, start, stop, expected in (
        (lock, "2", 2, 2, [finding("12", lock_error)]), (lock, "8", 8, 8, [finding("12", lock_error)]),
        (lock, "1-3", 1, 3, [finding("12", lock_error)]), (lock, "5", 5, 5, []),
        (lock, "2-400", 2, 400, [finding("07", range_error)]), (other_lock, "2", 2, 2, []),
    ):
        pointer = {"kind": "repo", "path": target, "lines": value,
                   "digest": digest("".join(lock_lines[start - 1:stop]))[:16]}
        check_row("VEC-62 cited line", dict(entry, pointers=[pointer]), *expected)
    pointer = {"kind": "repo", "path": lock, "lines": "2", "digest": digest(lock_lines[1])[:16], "fragment": "Top."}
    check_row("ER-60 gated lock ambiguous locator", dict(entry, pointers=[pointer]),
              finding("07", "repo pointer has no valid path and locator"))
    vector(62, True)

    for token, bad in (("3", False), ('"3"', False), ("true", False), ("null", False), ('["mc", "sc"]', False),
                       ("3.0", True), ("3e0", True), ('{"n": 3}', True), ('["mc", 3]', True)):
        # Keep the original JSON spelling, particularly the exponent.
        write(dict(entry, pointers=[dict(run, expect="NUMBER")]))
        raw = (root / path).read_text(encoding="utf-8")
        put(root, path, raw.replace('"NUMBER"', token))
        check_cli(args, [finding("01", pointer_error)] if bad else [], fixture="VEC-63 expect type")
    vector(63, True)
    check_row("ER-61 float does not back a count",
              dict(entry, assertion="Three scenarios ran.", pointers=[dict(run, expect=3.0)]),
              finding("01", pointer_error), finding("10", "assertion contains an unbacked number"))
    write(entry)
    plain = json.dumps(cfg, indent=2)
    for kind, token in (("floating", "1.0"), ("exponent", "1e0"), ("boolean", "true"), ("string", '"1"')):
        put(root, CONFIG, plain.replace('"schema": 1', '"schema": ' + token, 1))
        check_cli(args, status=2, fixture="ER-61 " + kind + " config schema")


def vector_78(root):
    cfg = fixture_config()
    round8_tree(root)
    claims = cfg["evidence"]["claims"]
    code = "scripts/kiln.py"
    lock = cfg["records"]["lock"]
    narrative = cfg["gated"][0]["path"]
    put(root, code, "# kiln remark\nwidth = 3\n")
    text = vector_lock_text()
    put(root, lock, text)
    parts = text.splitlines(keepends=True)

    def line(n):
        return {"lines": str(n), "digest": hashlib.sha256(parts[n - 1].encode("utf-8")).hexdigest()[:16]}

    def finding(rule, message):
        return expected_finding(rule, claims, message, 6, "PB-0001")

    spelling = finding("REG-07", "repo pointer has no valid path and locator")
    allowed = finding("REG-12", "repo pointer does not name an allowed record")
    cited = finding("REG-12", "repo pointer cites only blank or comment lines, or a lock assessment")

    def run(path, locator, expected, fixture):
        pointer = {"kind": "repo", "path": path, **locator}
        entry = {"id": "PB-0001", "status": "active", "assertion": "A lamp glows.", "pointers": [pointer]}
        put(root, claims, {"schema": 1, "prefix": "PB", "claims": [entry]})
        check_cli(["check", "--root", str(root), "--strict", "--format", "json"], expected, fixture=fixture)

    parent_lock = "formal/x/../" + lock.split("/", 1)[1]
    parent_narrative = "formal/x/../" + narrative.split("/", 1)[1]
    for path, locator, expected in (
        (code, {"fragment": "# kiln remark"}, [cited]),
        ("scripts/../" + code, {"fragment": "# kiln remark"}, [spelling, cited]),
        ("scripts/../" + code, {"fragment": "width = 3"}, [spelling]),
        (parent_lock, line(2), [spelling, cited]),
        (parent_lock, line(5), [spelling]),
        (parent_narrative, {"fragment": "Quiet."}, [spelling, allowed]),
        ("scripts/../../" + code, {"fragment": "width = 3"}, [spelling, allowed]),
    ):
        run(path, locator, expected, "VEC-78 parent spelling")
    run(parent_lock, {"fragment": '"assessment": "Top."'}, [spelling, cited], "ER-70 parent-spelled lock fragment")
    vector(78, VECTOR_RUNS[78] == 7)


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
    cfg = round9_evidence_tree(root)
    evidence = cfg["evidence"]
    claims, templates = evidence["claims"], evidence["templates"]
    args = ["check", "--root", ".", "--format", "json"]
    with fixture_cwd(root):
        for bindings in (dict(evidence, templates=claims), dict(evidence, extract="./" + claims),
                         dict(evidence, excerpts=[*evidence["excerpts"], templates])):
            put(root, CONFIG, dict(cfg, evidence=bindings))
            check_cli(args, status=2, fixture="VEC-79 config roles",
                      stderr_contains="error: invalid config field evidence roles")
        valid = dict(evidence, templates=claims, claims=None)
        put(root, CONFIG, dict(cfg, evidence=valid))
        put(root, claims, {"schema": 1, "templates": []})
        check_cli(args, fixture="VEC-79 null role")

        round9_evidence_tree(root)
        extra = "supplement.json"
        put(root, extra, {"schema": 1, "prefix": "PB", "claims": [], "templates": []})
        strict = args + ["--strict"]
        check_cli(strict, fixture="VEC-79 argv premise")
        for options in (["--templates", claims], ["--claims", extra, "--templates", "./" + extra]):
            check_cli(strict + options, status=2, fixture="VEC-79 effective roles",
                      stderr_contains="error: evidence entries name one file more than once")
    vector(79, VECTOR_RUNS[79] == 7)


def self_test():
    FIXTURE_RUNS.clear()
    VECTOR_RUNS.clear()
    VECTORS_PASSED.clear()
    registry_vectors()
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        registry_id_vector(root)
        registry_paragraph_vector(root)
        lines, integers, text_form = common_round5_vectors()
        # The REG cases of VEC-42 are CLI fixtures in the rule suite.
        registry_rule_fixtures(root / "rules")
        vector(42, *lines, VECTOR_RUNS[42] == 5)
        vector(43, *integers)
        vector(44, *text_form)
        vector_47(root / "paths")
        vector_48()
        registry_vector_49(root / "repo-paths")
        vector_52(root / "overlap")
        vector_53(root / "missing-paths")
        vector_54(root / "index-braces")
        registry_round8b_vectors(root / "round8b")
        vector_78(root / "parent-path")
        vector_79(root / "roles")
    verify_fixtures({"REG-" + format(i, "02d") for i in range(1, 18) if i != 11})
    return 0


def main(argv):
    parser = parser_for(TOOL, "Lint claim assertions, record pointers and claim citations.", ("check",))
    try:
        if argv == ["--self-test"]:
            try:
                return self_test()
            except Exception as exc:
                note("self-test failed: " + one_line(str(exc)))
                return 1
        require("--self-test" not in argv, "--self-test takes no other arguments")
        args = parser.parse_args(argv)
        check_excerpt_options(args.excerpts)
        require(args.mode is not None, "a mode is required")
        root = absolute_path(args.root)
        require(root.is_dir(), "root is not a directory")
        file = config_file(root, args)
        cfg = validate_config(json_data(decode(file.read(), file.label), file.label))
        check_evidence_options(root, cfg, args)
        files = evidence_files(root, cfg, args, args.strict, note)
        require_files(files)
        return check(root, cfg, files).emit(args.format)
    except InputError as exc:
        note("error: " + one_line(str(exc)))
    except (OSError, UnicodeError, ValueError, RecursionError):
        note("error: invalid or unreadable input")
    return 2


if __name__ == "__main__":
    if hasattr(sys, "set_int_max_str_digits"):
        sys.set_int_max_str_digits(0)
    sys.exit(main(sys.argv[1:]))
