#!/usr/bin/env python3
"""Read-only phase-1 evidence audit."""

import sys

sys.dont_write_bytecode = True

import argparse
import json
import re
import tempfile
import fnmatch
import hashlib
import unicodedata
from collections import Counter
from dataclasses import dataclass
from pathlib import Path, PurePosixPath, PureWindowsPath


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
    if text.endswith("\n"):
        lines.pop()
    return [line[:-1] if line.endswith("\r") else line for line in lines]


def decode(data, label):
    try:
        return data.decode("utf-8")
    except UnicodeError:
        raise InputError("invalid UTF-8 in " + label) from None


def bad_constant(_):
    raise ValueError("not a JSON value")


def parse_json(text):
    return json.loads(text, parse_constant=bad_constant)


def json_data(text, label):
    try:
        return parse_json(text)
    except (ValueError, RecursionError):
        raise InputError("invalid JSON in " + label) from None


def read_bytes(path, label, absent=False):
    try:
        return path.read_bytes()
    except FileNotFoundError:
        if absent:
            return None
        raise InputError("missing file " + label) from None
    except (OSError, ValueError):
        raise InputError("cannot read " + label) from None


def strings(value):
    return isinstance(value, list) and all(isinstance(item, str) for item in value)


def relative_path(value):
    return (isinstance(value, str) and bool(value) and "\x00" not in value
            and not PurePosixPath(value).is_absolute() and not PureWindowsPath(value).drive
            and not PureWindowsPath(value).root and ".." not in PurePosixPath(value).parts
            and ".." not in PureWindowsPath(value).parts)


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


def validate_config(cfg):
    def valid(test, key):
        require(test, "invalid config field " + key)

    def fields(obj, keys, key):
        valid(exact(obj, keys), key)
        return obj

    fields(cfg, "schema package gated exempt records evidence index budget limits patterns pointers quotation", "root")
    valid(type(cfg["schema"]) is int and cfg["schema"] == 1, "schema")
    valid(relative_path(cfg["package"]), "package")
    gated = cfg["gated"]
    valid(isinstance(gated, list), "gated")
    for entry in gated:
        fields(entry, "path role", "gated")
        valid(relative_path(entry["path"]) and entry["role"] in ("narrative", "procedure", "record", "lock"),
              "gated")
    valid(len({entry["path"] for entry in gated}) == len(gated), "gated")
    valid(strings(cfg["exempt"]) and all(map(relative_path, cfg["exempt"])), "exempt")
    records = fields(cfg["records"], "lock results sensitivity", "records")
    valid(all(map(relative_path, records.values())), "records")
    evidence = fields(cfg["evidence"], "claims excerpts templates extract", "evidence")
    for key in ("claims", "templates", "extract"):
        valid(evidence[key] is None or relative_path(evidence[key]), "evidence." + key)
    excerpts = evidence["excerpts"]
    valid(excerpts is None or (strings(excerpts) and all(map(relative_path, excerpts))), "evidence.excerpts")
    index = fields(cfg["index"], "path link_suffix lock cell prefix", "index")
    valid(relative_path(index["path"]) and relative_path(index["lock"]) and integer(index["cell"])
          and isinstance(index["prefix"], str) and isinstance(index["link_suffix"], str), "index")
    budget = fields(cfg["budget"],
                    "status package_max file_max count_markup count_registry count_templates net_basis", "budget")
    valid(budget["status"] in ("proposed", "confirmed") and budget["net_basis"] in ("all", "budget")
          and integer(budget["package_max"]) and isinstance(budget["file_max"], dict)
          and all(relative_path(k) and integer(v) for k, v in budget["file_max"].items())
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
    return cfg


@dataclass(frozen=True)
class File:
    path: Path
    label: str
    key: object

    def read(self, absent=False):
        return read_bytes(self.path, self.label, absent)


def file_arg(root, value, option=False):
    path = Path(value) if option else root / value
    try:
        key = path.resolve().relative_to(root).as_posix()
        return File(path, key, key)
    except ValueError:
        require(option, "root-relative path resolves outside root")
        return File(path, value.replace("\\", "/"), None)


def config_file(root, args):
    return file_arg(root, args.config or CONFIG, args.config is not None)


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
    return result


def require_files(files):
    for group in files.values():
        for file in group:
            require(file.path.exists(), "missing file " + file.label)
            require(file.path.is_file(), "not a file " + file.label)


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
    print("self-test VEC-" + str(number) + ": PASS")


def pair(rule, defective, clean, expected):
    assert defective.keys() == [expected], (rule, defective.keys(), expected)
    assert not clean.items, (rule, clean.keys())
    print("self-test " + rule + ": positive PASS, negative PASS")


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


def finding_class(_rule):
    return "registry"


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


def pointer_fields(pointer, retired):
    """REG-01 checks shape and types. Resolution-specific holes have their own rules."""
    if not isinstance(pointer, dict):
        return False
    kind = pointer.get("kind")
    if "kind" in pointer and not isinstance(kind, str):
        return False
    if kind not in POINTER_KEYS:
        return not retired and set(pointer) <= set().union(*POINTER_KEYS.values())
    if set(pointer) - POINTER_KEYS[kind]:
        return False
    if kind == "repo":
        if any(key in pointer and not isinstance(pointer[key], str) for key in ("path", "lines", "digest", "fragment")):
            return False
        if retired:
            return (set(pointer) == {"kind", "path", "lines", "digest"}
                    or set(pointer) == {"kind", "path", "fragment"})
        return True
    if kind == "run":
        return (("selector" not in pointer or isinstance(pointer["selector"], str))
                and ("expect" not in pointer or valid_expect(pointer["expect"]))
                and (not retired or set(pointer) == POINTER_KEYS[kind]))
    return isinstance(pointer.get("excerpt"), str)


def check_repo(root, cfg, pointer, add):
    path = pointer.get("path")
    lines_form = "lines" in pointer or "digest" in pointer
    fragment_form = "fragment" in pointer
    if (not relative_path(path) or lines_form == fragment_form
            or (lines_form and not {"lines", "digest"} <= set(pointer))):
        add("REG-07", "repo pointer has no valid path and locator")
        return
    written = path
    path = PurePosixPath(path).as_posix()
    roles = {entry["path"]: entry["role"] for entry in cfg["gated"]}
    role = roles.get(path)
    is_record = role in ("record", "lock") or (
        role not in ("narrative", "procedure")
        and any(fnmatch.fnmatchcase(path, pattern) for pattern in cfg["pointers"]["repo_targets"]))
    if not is_record:
        add("REG-12", "repo pointer does not name an allowed record")
    try:
        target = file_arg(root, path)
    except InputError:
        add("REG-07", "repo pointer resolves outside the root")
        return
    if target.path.is_dir():
        add("REG-07", "repo pointer does not name a regular file")
        return
    data = target.read(absent=True)
    if data is None:
        add("REG-07", "repo pointer file is absent")
        return
    text = decode(data, target.label)
    lines = physical(text)
    if lines_form:
        span = span_lines(pointer["lines"])
        if span is None or span[1] > len(lines):
            add("REG-07", "repo pointer has a line range outside the file")
            return
        first, last = span
        if digest("".join(line + "\n" for line in lines[first - 1:last]))[:16] != pointer["digest"]:
            add("REG-07", "repo pointer line digest differs")
    else:
        text = "\n".join(lines) + ("\n" if text.endswith("\n") else "")
        fragment = pointer["fragment"]
        offset = text.find(fragment)
        if not fragment or offset < 0 or text.find(fragment, offset + 1) >= 0:
            add("REG-07", "repo pointer fragment does not occur exactly once")
            return
        first = text.count("\n", 0, offset) + 1
        last = text.count("\n", 0, offset + len(fragment.rstrip("\n"))) + 1
    if not is_record:
        return
    if (written.endswith((".py", ".sh", ".cmake")) or PurePosixPath(written).name == "CMakeLists.txt"
            or written == cfg["records"]["sensitivity"]):
        starters = ("#",)
    elif written.endswith((".md", ".txt", ".json", ".tsv", ".lock")):
        starters = ()
    else:
        starters = ("//", "/*", "*")
    stripped = (line.strip(SEP) for line in lines[first - 1:last])
    blank_or_comment = all(not line or line.startswith(starters) for line in stripped)
    key_lines = assessment_lines(text) if role == "lock" or path.endswith("/source.lock") else []
    if blank_or_comment or any(first <= line <= last
                               and lines[line - 1].startswith(LOCK_KEYS) for line in key_lines):
        add("REG-12", "repo pointer cites only blank or comment lines, or a lock assessment")


def check_claim(root, cfg, entry, excerpts, add):
    pointers = entry.get("pointers")
    valid_pointers = []
    if "pointers" not in entry or pointers == []:
        add("REG-06", "active claim has no pointer")
    if isinstance(pointers, list):
        for pointer in pointers:
            kind = pointer.get("kind") if isinstance(pointer, dict) else None
            if isinstance(pointer, dict) and ("kind" not in pointer
                                              or isinstance(kind, str) and kind not in POINTER_KEYS):
                add("REG-06", "missing or unknown pointer kind")
            if not pointer_fields(pointer, False):
                add("REG-01", "pointer has a wrong type, missing field or unexpected key")
                continue
            if kind not in POINTER_KEYS:
                continue
            valid_pointers.append(pointer)
            if kind == "repo":
                check_repo(root, cfg, pointer, add)
            elif kind == "run":
                if not pointer.get("selector") or "expect" not in pointer:
                    add("REG-09", "run pointer needs a nonempty selector and an expect value")
            elif (pointer["excerpt"] not in excerpts
                  or excerpts[pointer["excerpt"]][1] not in cfg["pointers"]["excerpt_authorities"]):
                add("REG-08", "excerpt pointer is unknown or has an ineligible authority")
    text = entry.get("assertion")
    if not isinstance(text, str):
        return
    scope, temporary, placeholder, quotes, outside_words = assertion_sentences(text)
    if not text or "\n" in text or not text.endswith(".") or len(scope) != 1 or outside_words > cfg["limits"]["claim_max_words"]:
        add("REG-04", "assertion is not one bounded sentence ending in a period")
    if (";" in temporary or LIST_IN_ASSERTION.search(temporary)
            or any(token in {"also", "additionally", "respectively", "and/or"}
                   for _, token in words_and_tokens(temporary, placeholder))):
        add("REG-05", "assertion combines claims")
    excerpt_ids = {p["excerpt"] for p in valid_pointers if p["kind"] == "excerpt"}
    if any(ident not in excerpt_ids for _, _, ident, _ in quotes):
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
    if needed:
        backed = {p["expect"] for p in valid_pointers if p["kind"] == "run" and p.get("selector")
                  and type(p.get("expect")) is int}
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
        retired = status == "retired"
        if (ident is None or status not in ("active", "retired") or not isinstance(entry.get("assertion"), str)
                or set(entry) - ENTRY_KEYS or ("pointers" in entry and not isinstance(entry["pointers"], list))
                or (retired and "pointers" not in entry)):
            add("REG-01", "claim entry has a wrong type, missing field or unexpected key")
        if ident is not None:
            if not id_pattern.fullmatch(ident) or ident in seen:
                add("REG-02", "claim id has the wrong form or is repeated")
            seen.add(ident)
            if (id_pattern.fullmatch(ident) and not sequence_reported
                    and ident != data["prefix"] + "-" + format(index, "04d")):
                add("REG-03", "claim ids are not consecutive from 0001")
                sequence_reported = True
        if retired:
            for pointer in entry["pointers"] if isinstance(entry.get("pointers"), list) else []:
                if not pointer_fields(pointer, True):
                    add("REG-01", "tombstone pointer has invalid fields")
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


def registry_pair(root, rule):
    cfg = fixture_config()
    doc = cfg["gated"][0]["path"]
    claims = cfg["evidence"]["claims"]
    excerpts = cfg["evidence"]["excerpts"][0]
    templates = cfg["evidence"]["templates"]
    cfg["gated"] = cfg["gated"][:1]
    cfg["evidence"]["extract"] = None
    put(root, CONFIG, cfg)
    put(root, "scripts/proof.py", "# tally note\ntally = 2\n")
    put(root, "test/sample/CMakeLists.txt", "# tally note\ntally = 2\n")
    put(root, cfg["records"]["sensitivity"], "# tally note\nprobe.sc\n")
    put(root, excerpts, {"schema": 1, "documents": [{"id": "DOC", "authority": "record"}],
                         "excerpts": [{"id": "DOC:1", "text": "A green light."}], "terms": []})
    put(root, templates, {"schema": 1, "templates": []})

    def run(bad):
        entry = {"id": "PB-0001", "status": "active", "assertion": "The light is green.",
                 "pointers": [{"kind": "excerpt", "excerpt": "DOC:1"}]}
        data = {"schema": 1, "prefix": "PB", "claims": [entry]}
        markdown = "```\n[claim:NO-1234]\n```\n[claim:PB-0001]\n"
        if rule == "REG-01":
            if bad:
                entry["extra"] = False
        elif rule == "REG-02":
            entry["id"], entry["status"] = ("PB-001" if bad else "PB-0001"), "retired"
            markdown = ""
        elif rule == "REG-03":
            entry["id"], entry["status"] = ("PB-0002" if bad else "PB-0001"), "retired"
            markdown = ""
        elif rule == "REG-04":
            entry["assertion"] = "Green lights persist" + ("" if bad else ".")
        elif rule == "REG-05":
            entry["assertion"] = "The light " + ("also " if bad else "") + "stays green."
        elif rule == "REG-06":
            if bad:
                entry["pointers"] = []
        elif rule == "REG-07":
            entry["pointers"] = [{"kind": "repo", "path": "scripts/proof.py", "lines": "2",
                                  "digest": "0" * 16 if bad else digest("tally = 2\n")[:16]}]
        elif rule == "REG-08":
            entry["pointers"][0]["excerpt"] = "DOC:2" if bad else "DOC:1"
        elif rule == "REG-09":
            entry["pointers"] = [{"kind": "run", "selector": "count()"}]
            if not bad:
                entry["pointers"][0]["expect"] = 2
        elif rule == "REG-10":
            entry["assertion"] = "Two green scenarios ran."
            entry["pointers"] = [{"kind": "run", "selector": "count()", "expect": 3 if bad else 2}]
        elif rule == "REG-10/excerpt":
            entry["assertion"] = "Two green scenarios ran."
            excerpt_data = {"documents": [{"id": "DOC", "authority": "record"}],
                            "excerpts": [{"id": "DOC:1", "text": "Signal\n>" + ("3" if bad else "2")}]}
            put(root, excerpts, excerpt_data)
        elif rule == "REG-12":
            entry["pointers"] = [{"kind": "repo", "path": "scripts/proof.py",
                                  "fragment": "tally note" if bad else "tally = 2"}]
        elif rule in ("REG-12/cmake", "REG-12/sensitivity"):
            target = "test/sample/CMakeLists.txt" if rule.endswith("cmake") else cfg["records"]["sensitivity"]
            row = 0 if bad else 1
            cited = physical((root / target).read_text(encoding="utf-8"))[row]
            entry["pointers"] = [{"kind": "repo", "path": target, "lines": str(row + 1),
                                  "digest": digest(cited + "\n")[:16]}]
        elif rule == "REG-13":
            markdown += "[claim:PB-0002]\n" if bad else "[claim:PB-0001]\n"
        elif rule == "REG-14":
            second = dict(entry, id="PB-0002", assertion="The  light is green." if bad else "The lamp is green.")
            data["claims"].append(second)
        elif rule == "REG-15":
            markdown += "[claim:PB-0001" if bad else "[claim:PB-0001]"
        elif rule == "REG-16":
            entry["assertion"] = "Every red scenario ran." if bad else "Each red lamp glows."
        elif rule == "REG-17":
            entry["assertion"] = "It says \u201cA green light.\u201d [signed:DOC:1]."
            if bad:
                entry["pointers"] = [{"kind": "run", "selector": "count()", "expect": 2}]
        put(root, claims, data)
        put(root, doc, markdown)
        args = parser_for(TOOL, "", ("check",)).parse_args(["check"])
        files = evidence_files(root, cfg, args, False, None)
        require_files(files)
        return check(root, cfg, files)

    bad, clean = run(True), run(False)
    rule_id = rule.split("/")[0]
    expected = (rule_id, claims, 6, 6, "PB-0001")
    if rule == "REG-02":
        expected = (rule, claims, 6, 6, "PB-001")
    elif rule == "REG-03":
        expected = (rule, claims, 6, 6, "PB-0002")
    elif rule == "REG-13":
        expected = (rule, doc, 5, 5, "PB-0002")
    elif rule == "REG-14":
        expected = (rule, claims, 17, 17, "PB-0002")
    elif rule == "REG-15":
        expected = (rule, doc, 5, 5, None)
    if rule_id == rule:
        pair(rule, bad, clean, expected)
    else:
        assert bad.keys() == [expected] and not clean.items, (rule, bad.keys(), clean.keys())


def self_test():
    registry_vectors()
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        registry_id_vector(root)
        registry_paragraph_vector(root)
        for number_ in list(range(1, 11)) + list(range(12, 18)):
            registry_pair(root, "REG-" + format(number_, "02d"))
        for rule in ("REG-10/excerpt", "REG-12/cmake", "REG-12/sensitivity"):
            registry_pair(root, rule)
    return 0


def main(argv):
    parser = parser_for(TOOL, "Lint claim assertions, record pointers and claim citations.", ("check",))
    try:
        if argv == ["--self-test"]:
            try:
                return self_test()
            except (AssertionError, InputError, OSError) as exc:
                note("self-test failed: " + str(exc))
                return 1
        require("--self-test" not in argv, "--self-test takes no other arguments")
        args = parser.parse_args(argv)
        require(args.mode is not None, "a mode is required")
        root = Path(args.root).resolve()
        require(root.is_dir(), "root is not a directory")
        file = config_file(root, args)
        cfg = validate_config(json_data(decode(file.read(), file.label), file.label))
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
