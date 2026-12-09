#!/usr/bin/env python3
"""Generate and check Phase 1 evidence without importing the model in the audit."""

import sys

sys.dont_write_bytecode = True
if hasattr(sys, "set_int_max_str_digits"):
    sys.set_int_max_str_digits(0)

import argparse
from collections import Counter, defaultdict
from contextlib import redirect_stderr, redirect_stdout
from dataclasses import dataclass, field
import difflib
import hashlib
import importlib
import io
import json
import math
import os
from pathlib import Path, PurePosixPath
import re
import stat
import string
import tempfile
import unicodedata


TOOL = "evidence-generate"
CONFIG_PATH = "formal/evidence/parallel_backend/config.json"
SEP = " \t\n\v\f\r"
WORD = re.compile(r"[^ \t\n\v\f\r]+")
SPACES = re.compile(r"[ \t\n\v\f\r]+")
PREFIX = re.compile(r"[ >]*")
LIST_MARK = re.compile(r"(?:[-*+]|[0-9]+[.)]) +")
HEADING = re.compile(r"#{1,6} ")
FENCE = re.compile(r"`{3,}|~{3,}")
PIPE = re.compile(r"(?<!\\)\|")
TEMPLATE_ID = r"[a-z][a-z0-9-]*"
BLOCK_MARK = re.compile(r"<!-- gen:(begin|end) (" + TEMPLATE_ID + r") -->")
INLINE_MARK = re.compile(r"<!--g:(" + TEMPLATE_ID + r")-->|<!--/g-->")
CLAIM = re.compile(r"\[claim:([A-Z]{2,4}-[0-9]{4})\]")
SIGNED = re.compile(r"\[signed:([A-Z][A-Za-z0-9]*(?:-[A-Za-z0-9]+)*:[0-9]+(?:-[0-9]+)?(?:#[a-z0-9]+)?)\]")
QUOTE_EVENT = re.compile(r"\u201c|\u201d|\[signed:")
QUOTES = str.maketrans("\u2018\u2019\u201c\u201d", "''\"\"")
# The terminator group excludes any closing characters that follow it.
TERMINATOR = re.compile(r"""([.?!])[)"'\u2019\u201d*_\`]*(?=[ \t\n\v\f\r]|$)""")
TOKEN_STRIP = "()[]{}.,;:!?\"'*_`\u2018\u2019\u201c\u201d"
ABBREVIATIONS = {"e.g.", "i.e.", "cf.", "vs.", "etc.", "approx."}
NUMBER = re.compile(r"(?:[0-9]{1,3}(?:,[0-9]{3})+|[0-9]+)")
RATIO = re.compile(r"[0-9][0-9,]*/[0-9][0-9,]*")
FIGURE = re.compile(r"(?:[0-9]{1,3}(?:,[0-9]{3})*|[0-9]+)(?:\.[0-9]+)?|[0-9]+:[0-9]{2}:[0-9]{2}")
HEX_FIGURE = re.compile(r"(?=[0-9a-f]*[0-9])(?=[0-9a-f]*[a-f])[0-9a-f]{12,64}")

FIELDS = (
    "name", "kind", "who", "scenario", "mode", "outcome", "states", "transitions", "drain",
    "assert_coverage", "acyclic", "livelock_checked", "first", "witnesses",
)
INT_FIELDS = {"states", "transitions"}
BOOL_FIELDS = {"drain", "assert_coverage", "acyclic", "livelock_checked"}
STR_FIELDS = set(FIELDS) - INT_FIELDS - BOOL_FIELDS - {"witnesses"}
TSV = ("name", "states", "transitions", "terminal_states", "outcome", "semantic_sha256")
DIGESTS = ("checker_digest", "expected_digest", "source_digest")
BINDING = ("checker_digest", "configuration_count", "expected_digest", "journal_sha256", "source_digest")
CONSTANTS = (
    "anchors", "controls", "controls_declared_fail", "max_states", "mutants", "pins_count", "pins_line",
    "scenarios", "steps_i1a", "steps_i1b",
)
RUN = ("jobs", "max_worker_rss_kib", "summary_sha256", "wall_seconds")
EVIDENCE = ("claims", "excerpts", "templates", "extract")
CLASSES = {"figure", "count", "scope", "index"}
LOCK_FIELDS = (*DIGESTS, "configuration_count", "outcome_summary", "date", "tier")
SUMMARY_LINE = re.compile(
    r"\u914d\u7f6e\u6570\uff1a([0-9]+)\uff1bwall\uff1a([0-9.]+) s\uff1bworkers\uff1a([0-9]+)"
    r"\uff1b\u6700\u5927 worker RSS\uff1a(?:([0-9.]+) KiB|unavailable)"
)


class InputError(ValueError):
    """A usage, I/O or input-format error, rather than a finding."""


class ParseError(ValueError):
    """A malformed template or selector."""


class EvaluationError(ValueError):
    """A well-formed selector or format could not yield a value."""


def split_lines(source):
    lines = source.split("\n")
    if lines[-1] == "":
        lines.pop()
    return [line[:-1] if line.endswith("\r") else line for line in lines]


def norm(source):
    source = unicodedata.normalize("NFC", source).translate(QUOTES)
    lines = source.split("\n")
    source = "\n".join([lines[0]] + [line.lstrip(" >") for line in lines[1:]])
    return SPACES.sub(" ", source.replace(r"\|", "|")).strip(" ")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def unit_hash(source):
    return sha(norm(source).encode("utf-8"))[:16]


def reduce_word(word):
    word = word.strip(TOKEN_STRIP)
    if word.endswith(("'s", "\u2019s")):
        word = word[:-2]
    return word.lower()


@dataclass
class FileRef:
    path: Path
    label: str

    def read(self):
        try:
            raw = self.path.read_bytes()
        except OSError as exc:
            raise InputError(f"{self.label}: {exc.strerror or 'cannot read file'}") from None
        try:
            return raw, raw.decode("utf-8")
        except UnicodeError:
            raise InputError(f"{self.label}: not UTF-8") from None

    def exists(self):
        return self.path.exists()


def reject_constant(token):
    raise ValueError("not a JSON value: " + token)


def unique_members(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError("duplicate JSON member")
        result[key] = value
    return result


def read_json(text):
    return json.loads(text, object_pairs_hook=unique_members, parse_constant=reject_constant)


def keys(obj, expected):
    return isinstance(obj, dict) and obj.keys() == set(expected)


def list_of(value, test):
    return isinstance(value, list) and all(test(item) for item in value)


def is_str(value):
    return isinstance(value, str)


def nonempty(value):
    return is_str(value) and bool(value)


def natural(value):
    return type(value) is int and value >= 0


def is_number(value):
    return type(value) is int or type(value) is float and math.isfinite(value)


def json_equal(a, b):
    if type(a) is not type(b):
        return False
    if isinstance(a, list):
        return len(a) == len(b) and all(json_equal(x, y) for x, y in zip(a, b))
    if isinstance(a, dict):
        return a.keys() == b.keys() and all(json_equal(a[k], b[k]) for k in a)
    return a == b


def repo_path(value):
    return (nonempty(value) and not value.startswith("/") and ".." not in value.split("/") and
            not any(c in value for c in ("\\", ":", "\x00")))


def normalized_path(value):
    return PurePosixPath(value).as_posix()


def enum(value, choices):
    return is_str(value) and value in choices


def validate_config(config):
    def need(condition, where):
        if not condition:
            raise InputError(f"invalid config at {where}")

    def obj(parent, name, expected):
        child = parent[name]
        need(keys(child, expected), name)
        return child

    def string_lists(parent, names, where):
        need(all(list_of(parent[k], is_str) for k in names), where)

    need(keys(config, ("schema", "package", "gated", "exempt", "records", "evidence",
                       "index", "budget", "limits", "patterns", "pointers", "quotation")), "top level")
    need(json_equal(config["schema"], 1), "schema")
    need(repo_path(config["package"]), "package")
    need(list_of(config["gated"], lambda x: keys(x, ("path", "role")) and repo_path(x["path"]) and
                 enum(x["role"], ("narrative", "procedure", "record", "lock"))), "gated")
    need(len({normalized_path(x["path"]) for x in config["gated"]}) == len(config["gated"]), "gated")
    need(list_of(config["exempt"], repo_path), "exempt")
    records = obj(config, "records", ("lock", "results", "sensitivity"))
    need(all(repo_path(value) for value in records.values()), "records")
    evidence = obj(config, "evidence", EVIDENCE)
    need(all(evidence[k] is None or repo_path(evidence[k]) for k in ("claims", "templates", "extract")) and
         (evidence["excerpts"] is None or list_of(evidence["excerpts"], repo_path)), "evidence")
    index = obj(config, "index", ("path", "link_suffix", "lock", "cell", "prefix"))
    need(repo_path(index["path"]) and nonempty(index["link_suffix"]) and natural(index["cell"]) and
         is_str(index["lock"]) and is_str(index["prefix"]), "index")
    for key, fields in (("lock", {"model"}), ("prefix", {"date", "count"})):
        try:
            parts = list(string.Formatter().parse(index[key]))
        except ValueError:
            raise InputError(f"invalid config at index.{key}") from None
        need({name for _, name, _, _ in parts if name is not None} == fields and
             all(not spec and conversion is None for _, _, spec, conversion in parts), f"index.{key}")
    need(repo_path(index["lock"].format(model="x")), "index.lock")

    switches = ("count_markup", "count_registry", "count_templates")
    budget = obj(config, "budget", ("status", "package_max", "file_max", "net_basis", *switches))
    need(enum(budget["status"], ("proposed", "confirmed")) and natural(budget["package_max"]) and
         isinstance(budget["file_max"], dict) and
         all(repo_path(k) and natural(v) for k, v in budget["file_max"].items()) and
         all(type(budget[k]) is bool for k in switches) and enum(budget["net_basis"], ("all", "budget")), "budget")
    limits = obj(config, "limits", ("claim_max_words", "procedure_residual_max"))
    need(all(natural(v) for v in limits.values()), "limits")
    lists = ("quantifiers", "entities", "count_nouns", "figure_nouns")
    patterns = obj(config, "patterns", (*lists, "scope_window", "count_window", "number_words"))
    string_lists(patterns, lists, "patterns")
    number_words = patterns["number_words"]
    need(all(natural(patterns[k]) for k in ("scope_window", "count_window")) and
         isinstance(number_words, dict) and all(natural(v) for v in number_words.values()), "patterns")
    fields = ("repo_targets", "excerpt_authorities", "number_authorities")
    string_lists(obj(config, "pointers", fields), fields, "pointers")
    quotation = obj(config, "quotation", ("quotable", "rule_authorities"))
    for name, fields in (("quotable", ("gated", "prompt")), ("rule_authorities", ("procedure", "assertion"))):
        string_lists(obj(quotation, name, fields), fields, f"quotation.{name}")


@dataclass
class Cell:
    start: int
    end: int
    text: str


@dataclass
class Block:
    kind: str
    first: int
    last: int
    parts: list = field(default_factory=list)
    cells: list = field(default_factory=list)
    depth: int = 0
    unterminated: bool = False


def table_cells(line, prefix):
    end = len(line.rstrip(" "))
    if end == prefix + 1:
        return [Cell(end, end, "")]
    if PIPE.match(line, end - 1):
        end -= 1
    start = prefix + 1
    cells = []
    for pipe in PIPE.finditer(line, start, end):
        cells.append(Cell(start, pipe.start(), line[start:pipe.start()].strip(SEP)))
        start = pipe.end()
    cells.append(Cell(start, end, line[start:end].strip(SEP)))
    return cells


def blocks_for(lines):
    blocks = []
    fence = None
    for n, line in enumerate(lines, 1):
        prefix = PREFIX.match(line).group()
        start = len(prefix)
        rest = line[start:]
        depth = prefix.count(">")
        if fence is not None:
            blocks[-1].last = n
            if rest.startswith(fence):
                blocks[-1].unterminated = False
                fence = None
            continue
        block = Block("paragraph", n, n, depth=depth)
        opening = FENCE.match(rest)
        marker = BLOCK_MARK.fullmatch(rest.rstrip(SEP))
        heading = HEADING.match(rest)
        item = LIST_MARK.match(rest)
        if opening:
            block.kind = "fence"
            block.unterminated = True
            fence = opening.group()
        elif marker:
            block.kind = "marker"
        elif heading:
            block.kind = "heading"
            block.parts.append((n, start + heading.end()))
        elif rest.startswith("|"):
            block.cells = table_cells(line, start)
            block.kind = "body"
            if all(re.fullmatch(r"[-: ]*", cell.text) for cell in block.cells):
                block.kind = "separator"
                if blocks and blocks[-1].kind == "body":
                    blocks[-1].kind = "header"
        elif not rest:
            block.kind = "blank"
        elif item:
            block.kind = "list"
            block.parts.append((n, start + item.end()))
        elif blocks and blocks[-1].kind in ("paragraph", "list") and blocks[-1].depth == depth:
            blocks[-1].last = n
            blocks[-1].parts.append((n, start))
            continue
        else:
            block.parts.append((n, start))
        blocks.append(block)
    return blocks


@dataclass
class Scope:
    text: str
    # (scope offset, physical line, column, length) for each part.
    parts: list
    heading: bool = False
    table: bool = False
    inline: list = field(default_factory=list)

    def line_at(self, pos):
        for offset, line, _, size in self.parts:
            if pos < offset + size:
                return line
        return self.parts[-1][1]

    def quotation_text(self):
        # ER-24 joins the same parts with line breaks, not LEX-04's spaces.
        # They have identical offsets, and neither includes the line prefixes.
        return "\n".join(self.text[offset:offset + size] for offset, _, _, size in self.parts)


def scopes_for(blocks, lines):
    for block in blocks:
        if block.cells:
            line = lines[block.first - 1]
            for cell in block.cells:
                col = cell.start + len(line[cell.start:cell.end]) - len(line[cell.start:cell.end].lstrip(SEP))
                yield Scope(cell.text, [(0, block.first, col, len(cell.text))], table=True)
        elif block.parts:
            parts = []
            pieces = []
            offset = 0
            for n, col in block.parts:
                txt = lines[n - 1][col:]
                parts.append((offset, n, col, len(txt)))
                pieces.append(txt)
                offset += len(txt) + 1
            yield Scope(" ".join(pieces), parts, heading=block.kind == "heading")


@dataclass
class QuoteScan:
    spans: list = field(default_factory=list)
    pointers: list = field(default_factory=list)
    defects: list = field(default_factory=list)


def scan_quotations(txt):
    result = QuoteScan()
    signed_tokens = []
    opening = None
    pos = 0
    while True:
        event = QUOTE_EVENT.search(txt, pos)
        if event is None:
            break
        at = event.start()
        pos = event.end()
        if event.group() == "[signed:":
            signed = SIGNED.match(txt, at)
            if signed:
                signed_tokens.append(signed.span())
                pos = signed.end()
            else:
                result.defects.append(at)
        elif event.group() == "\u201c":
            if opening is None:
                opening = at
            else:
                result.defects.append(at)
        elif opening is None:
            result.defects.append(at)
        else:
            after = pos
            while after < len(txt) and txt[after] in SEP:
                after += 1
            signed = SIGNED.match(txt, after)
            if signed:
                pos = signed.end()
                result.spans.append((opening, pos))
            else:
                result.defects.append(at)
            opening = None
    if opening is not None:
        result.defects.append(opening)
    # Tokens inside successful quotations are text. If the span never formed,
    # the same tokens are pointers. Closing tokens were consumed by the scan.
    span = iter(result.spans)
    current = next(span, None)
    for start, end in signed_tokens:
        while current is not None and current[1] <= start:
            current = next(span, None)
        if current is None or start < current[0]:
            result.pointers.append((start, end))
    result.defects.sort()
    return result


def overlaps(a, b):
    return a[0] < b[1] and b[0] < a[1]


def merged_spans(spans):
    merged = []
    for start, end in sorted(spans):
        if merged and start < merged[-1][1]:
            merged[-1] = (merged[-1][0], max(merged[-1][1], end))
        else:
            merged.append((start, end))
    return merged


def exempt_spans(scope, quotes):
    spans = [(a, b) for a, b, _ in scope.inline] + quotes.spans + quotes.pointers
    spans.extend(m.span() for m in CLAIM.finditer(scope.text))
    return merged_spans(spans)


def mask(source, spans, replacement):
    chunks = []
    locations = []
    pos = 0
    for start, end in spans:
        chunks.extend((source[pos:start], replacement))
        locations.extend((i, i + 1) for i in range(pos, start))
        locations.extend([(start, end)] * len(replacement))
        pos = end
    chunks.append(source[pos:])
    locations.extend((i, i + 1) for i in range(pos, len(source)))
    return "".join(chunks), locations


def placeholder_for(source):
    # Keep the placeholder distinct even if the source contains private-use characters.
    for value in range(0xE000, 0xF900):
        if chr(value) not in source:
            return chr(value)
    return "\ud800"  # Not a character in a strictly decoded UTF-8 file.


def sentence_bounds(text, heading, placeholder):
    words = list(WORD.finditer(text))
    if not words:
        return
    if heading:
        yield words[0].start(), words[-1].end()
        return
    first = 0
    i = 0
    for mark in TERMINATOR.finditer(text):
        while words[i].end() < mark.end():
            i += 1
        word = words[i].group()
        if placeholder not in word:
            test = word.lstrip("([\"'*_`").lower()
            if (test in ABBREVIATIONS or re.fullmatch(r"[a-z]\.", test) or
                    i == 0 and re.fullmatch(r"[0-9]+\.", test)):
                continue
        yield words[first].start(), mark.end()
        first = i + 1
    if first < len(words):
        yield words[first].start(), words[-1].end()


def sentences(scope, spans=()):
    placeholder = placeholder_for(scope.text)
    masked, offsets = mask(scope.text, spans, placeholder)
    for start, end in sentence_bounds(masked, scope.heading, placeholder):
        a, b = offsets[start][0], offsets[end - 1][1]
        yield masked[start:end], placeholder, scope.text[a:b], scope.line_at(a), scope.line_at(b - 1)


class Patterns:
    def __init__(self, cfg):
        self.quantifiers = set(cfg["quantifiers"])
        self.entities = set(cfg["entities"])
        self.count_nouns = set(cfg["count_nouns"])
        self.figure_nouns = {w.lower() for w in cfg["figure_nouns"]}
        self.number_words = cfg["number_words"]
        self.scope_window = cfg["scope_window"]
        self.count_window = cfg["count_window"]

    def number(self, token):
        return token is not None and (token in self.number_words or NUMBER.fullmatch(token) is not None)

    def matches(self, text, placeholder, quantifier_only=False):
        tokens = []
        # Token distance ignores empty reductions. Clause boundaries do not:
        # a punctuation-only intervening word can still end the window.
        clauses = []
        clause = 0
        for m in WORD.finditer(text):
            word = m.group()
            token = None if placeholder in word else reduce_word(word)
            if token != "":
                tokens.append(token)
                clauses.append(clause)
            if word.rstrip("*_`").endswith((",", ";", ":", ")")):
                clause += 1

        def window(i, limit, nouns):
            for j in range(i + 1, min(i + limit + 2, len(tokens))):
                if clauses[j] != clauses[i]:
                    break
                if tokens[j] in nouns:
                    return True
            return False

        scoped = counted = figured = False
        for i, token in enumerate(tokens):
            if token is None:
                continue
            if token in self.quantifiers and window(i, self.scope_window, self.entities):
                scoped = True
            if quantifier_only:
                continue
            if self.number(token):
                if window(i, self.count_window, self.count_nouns):
                    counted = True
                if tokens[i + 1:i + 2] == ["of"]:
                    j = i + (3 if tokens[i + 2:i + 3] == ["the"] else 2)
                    if j < len(tokens) and self.number(tokens[j]) and window(j, self.scope_window, self.entities):
                        scoped = True
            if RATIO.fullmatch(token):
                counted = True
            if HEX_FIGURE.fullmatch(token) or (FIGURE.fullmatch(token) and
                    i + 1 < len(tokens) and tokens[i + 1] in self.figure_nouns):
                figured = True
        return scoped, counted, figured


@dataclass
class Region:
    id: str
    line: int
    end_line: int
    actual: object
    prefix: str = ""
    inline: bool = False
    table: bool = False
    start: int = 0
    end: int = 0
    bad_close: bool = False
    quoted: bool = False
    fenced: bool = False

    def rendering(self, text):
        return text if self.inline else [self.prefix + line for line in text.split("\n")]


@dataclass
class Document:
    ref: FileRef
    raw: bytes
    text: str
    lines: list
    blocks: list
    scopes: list
    regions: list = field(default_factory=list)
    hidden: set = field(default_factory=set)

    @classmethod
    def read(cls, ref, source=None):
        raw, text = ref.read() if source is None else (source.encode("utf-8"), source)
        lines = split_lines(text)
        blocks = blocks_for(lines)
        return cls(ref, raw, text, lines, blocks, list(scopes_for(blocks, lines)))


def pair_blocks(marker_lines, lines):
    regions = []
    strays = []
    pending = None
    for n in marker_lines:
        prefix = PREFIX.match(lines[n - 1]).group()
        rest = lines[n - 1][len(prefix):].rstrip(SEP)
        direction, name = BLOCK_MARK.fullmatch(rest).groups()
        if pending is not None:
            first, opening_prefix, ident = pending
            pending = None
            if direction == "end" and name == ident:
                regions.append(Region(name, first, n, lines[first:n - 1], opening_prefix,
                                      bad_close=prefix != opening_prefix))
                continue
            strays.append((first, ident, "unpaired begin marker"))
        if direction == "begin":
            pending = (n, prefix, name)
        else:
            strays.append((n, name, "unpaired end marker"))
    if pending is not None:
        strays.append((pending[0], pending[2], "unpaired begin marker"))
    return regions, strays


def scan_inline(scope):
    regions = []
    strays = []
    for offset, n, col, length in scope.parts:
        opening = None
        for marker in INLINE_MARK.finditer(scope.text, offset, offset + length):
            ident = marker.group(1)
            if ident is not None:
                if opening is not None:
                    strays.append((n, opening.group(1), "unpaired inline begin marker"))
                opening = marker
            elif opening is not None:
                a, b = opening.start(), marker.end()
                region = Region(opening.group(1), n, n, scope.text[opening.end():marker.start()],
                                inline=True, table=scope.table, start=col + opening.end() - offset,
                                end=col + marker.start() - offset)
                scope.inline.append((a, b, region))
                regions.append(region)
                opening = None
            else:
                strays.append((n, None, "unpaired inline end marker"))
        if opening is not None:
            strays.append((n, opening.group(1), "unpaired inline begin marker"))
    return regions, strays


def note_quotation_overlaps(scope, quotes):
    for a, b, region in scope.inline:
        region.quoted = any(overlaps((a, b), span) for span in quotes.spans)


def markdown_markers(doc):
    block_regions, strays = pair_blocks((b.first for b in doc.blocks if b.kind == "marker"), doc.lines)
    doc.regions.extend(block_regions)
    fence_lines = {n for b in doc.blocks if b.kind == "fence" for n in range(b.first, b.last + 1)}
    for region in block_regions:
        doc.hidden.update(range(region.line, region.end_line + 1))
        region.fenced = any(n in fence_lines for n in range(region.line + 1, region.end_line))
    for scope in doc.scopes:
        if scope.parts[0][1] in doc.hidden:
            continue
        inline, unpaired = scan_inline(scope)
        doc.regions.extend(inline)
        strays.extend(unpaired)
    return strays


def paragraph_scope(text, key_line, strip_prefix=True):
    pieces = []
    parts = []
    offset = 0
    for line in split_lines(text):
        col = PREFIX.match(line).end() if strip_prefix else 0
        txt = line[col:]
        if not txt:
            continue
        pieces.append(txt)
        parts.append((offset, key_line, col, len(txt)))
        offset += len(txt) + 1
    return Scope(" ".join(pieces), parts)


def assessment_scope(text, key_line):
    scope = paragraph_scope(text, key_line)
    regions, strays = scan_inline(scope)
    return scope, regions, strays


def id_lines(source, entries):
    occurrences = Counter()
    lines = split_lines(source)
    for entry in entries:
        ident = entry.get("id") if isinstance(entry, dict) else None
        if not is_str(ident):
            yield None, 1
            continue
        occurrences[ident] += 1
        rank = occurrences[ident]
        needle = '"id": "' + ident + '"'
        for n, line in enumerate(lines, 1):
            rank -= line.count(needle)
            if rank <= 0:
                yield ident, n
                break
        else:
            yield ident, 1


@dataclass
class Finding:
    rule: str
    path: str
    line: int
    end_line: int
    id: object
    message: str
    classification: str
    unit: object

    def sort_key(self):
        return self.path, self.line, self.end_line, self.rule, self.id or "", self.message

    def as_json(self):
        return {
            "class": self.classification, "end_line": self.end_line, "id": self.id, "line": self.line,
            "message": self.message, "path": self.path, "rule": self.rule, "tool": TOOL, "unit": self.unit,
        }


class Findings(list):
    def add(self, rule, ref, message, line=1, end=None, ident=None, classification="support", unit=None):
        self.append(Finding(rule, ref.label, line, line if end is None else end, ident, message, classification, unit))

    def emit(self, fmt):
        for finding in sorted(self, key=Finding.sort_key):
            if fmt == "json":
                print(json.dumps(finding.as_json(), sort_keys=True))
            else:
                line = f"{finding.path}:{finding.line}: {finding.rule} {finding.message}"
                print(line.replace("\n", r"\n").replace("\r", r"\r"))


def note(message):
    print(f"[{TOOL}] {message}", file=sys.stderr)


class Context:
    def __init__(self, args):
        self.args = args
        self.root = Path(args.root).resolve()
        config = self.option_ref(args.config) if args.config is not None else self.repo_ref(CONFIG_PATH)
        self.config = self.json_input(config)
        validate_config(self.config)
        self.records = {k: self.repo_ref(v) for k, v in self.config["records"].items()}
        self.findings = Findings()
        self.patterns = Patterns(self.config["patterns"])
        self.evidence = {}

    def option_ref(self, value, as_given=False):
        path = Path(value)
        resolved = path.resolve()
        label = value.replace("\\", "/")
        if not as_given and resolved.is_relative_to(self.root):
            label = resolved.relative_to(self.root).as_posix()
        return FileRef(path, label)

    def repo_ref(self, path):
        path = normalized_path(path)
        return FileRef(self.root / path, path)

    @staticmethod
    def json_input(ref):
        _, source = ref.read()
        try:
            return read_json(source)
        except ValueError:
            raise InputError(f"{ref.label}: invalid JSON") from None

    def load_evidence(self):
        for k in EVIDENCE:
            override = getattr(self.args, k)
            value = override if override is not None else self.config["evidence"][k]
            if value is None or k == "excerpts" and value == []:
                if self.args.strict:
                    raise InputError(f"null evidence entry: {k}")
                note(f"null evidence entry: {k}")
                self.evidence[k] = None
                continue
            locate = self.option_ref if override is not None else self.repo_ref
            refs = [locate(p) for p in value] if k == "excerpts" else [locate(value)]
            for ref in refs:
                if not ref.path.is_file():
                    raise InputError(f"{ref.label}: evidence file is missing or not a file")
            self.evidence[k] = refs if k == "excerpts" else refs[0]


def read_lock(ref):
    _, source = ref.read()
    try:
        lock = read_json(source)
    except ValueError:
        raise InputError(f"{ref.label}: invalid lock JSON") from None
    if not isinstance(lock, dict) or source != json.dumps(lock, indent=2, sort_keys=True) + "\n":
        raise InputError(f"{ref.label}: not in the runner's lock format")
    return lock, source


def lock_fields_valid(record):
    return (isinstance(record, dict) and all(k in record for k in LOCK_FIELDS) and
            natural(record["configuration_count"]) and enum(record["tier"], ("quick", "full")) and
            all(is_str(record[k]) for k in (*DIGESTS, "date")) and
            keys(record["outcome_summary"], ("fail", "pass")) and
            all(natural(x) for x in record["outcome_summary"].values()))


def assessments(ref, lock, source):
    lfq = lock.get("last_full_qualification")
    lines = split_lines(source)
    for obj, start in ((lock, '  "assessment": '), (lfq, '    "assessment": ')):
        if not isinstance(obj, dict) or not is_str(obj.get("assessment")):
            raise InputError(f"{ref.label}: invalid assessment")
        key_line = next((i for i, line in enumerate(lines, 1) if line.startswith(start)), 1)
        yield obj["assessment"], key_line


@dataclass
class ResultRow:
    name: str
    states: int
    transitions: int
    outcome: str
    digest: str

    @property
    def status(self):
        return "pass" if self.outcome == "pass" else "fail"


def result_rows(ref):
    _, content = ref.read()
    lines = split_lines(content)
    if not lines or tuple(lines[0].split("\t")) != TSV:
        raise InputError(f"{ref.label}: invalid results header")
    rows = []
    for n, line in enumerate(lines[1:], 2):
        if not line:
            continue
        columns = line.split("\t")
        if len(columns) != 6 or not columns[0] or any(
                re.fullmatch(r"[0-9]+", columns[i]) is None for i in (1, 2)):
            raise InputError(f"{ref.label}:{n}: invalid results row")
        try:
            rows.append(ResultRow(columns[0], int(columns[1]), int(columns[2]), columns[4], columns[5]))
        except ValueError:
            raise InputError(f"{ref.label}:{n}: invalid results integer") from None
    return rows


def sensitivity_names(ref):
    _, source = ref.read()
    return [name for name in split_lines(source) if name and not name.startswith("#")]


def check_lock(ctx, lock, rows, sensitivity):
    lfq = lock["last_full_qualification"]
    names = [r.name for r in rows]
    counts = Counter(r.status for r in rows)
    failed_names = [r.name for r in rows if r.status == "fail"]
    tests = (
        (len(rows) == lfq["configuration_count"], "a: results count differs from LFQ"),
        (all(counts[k] == lfq["outcome_summary"][k] for k in ("fail", "pass")),
         "b: results outcomes differ from LFQ"),
        (all(a < b for a, b in zip(names, names[1:])), "c: results names are not strictly ascending"),
        (sensitivity == failed_names, "d: sensitivity names differ from failing results"),
        (lock["tier"] != "full" or all(lock[k] == lfq[k] for k in (*DIGESTS, "configuration_count", "outcome_summary")),
         "e: full top-level lock fields differ from LFQ"),
    )
    for passed, message in tests:
        if not passed:
            ctx.findings.add("GEN-10", ctx.records["lock"], message)


def typed_record(values):
    if not isinstance(values, list) or len(values) != len(FIELDS):
        return False
    record = dict(zip(FIELDS, values))
    return (all(is_str(record[k]) for k in STR_FIELDS) and
            all(type(record[k]) is int for k in INT_FIELDS) and
            all(type(record[k]) is bool or k == "acyclic" and record[k] is None for k in BOOL_FIELDS) and
            list_of(record["witnesses"], is_str))


def load_extract(ctx, lfq, rows):
    ref = ctx.evidence["extract"]
    if ref is None:
        return None
    _, source = ref.read()
    try:
        value = read_json(source)
    except (ValueError, RecursionError):
        value = None
    is_obj = isinstance(value, dict)
    binding = value.get("binding") if is_obj else None
    records = value.get("records") if is_obj else None
    constants = value.get("constants") if is_obj else None
    run = value.get("run") if is_obj else None
    valid_binding = keys(binding, BINDING) and type(binding["configuration_count"]) is int and all(
        is_str(v) for k, v in binding.items() if k != "configuration_count")
    valid_run = (keys(run, RUN) and (run["jobs"] is None or type(run["jobs"]) is int) and
                 (run["summary_sha256"] is None or is_str(run["summary_sha256"])) and all(
                     run[k] is None or is_number(run[k]) for k in ("wall_seconds", "max_worker_rss_kib")))
    valid_records = list_of(records, typed_record)
    valid_fields = is_obj and value.get("fields") == list(FIELDS)
    valid = (keys(value, ("schema", "binding", "constants", "run", "fields", "records")) and
             json_equal(value["schema"], 1) and valid_fields and valid_binding and valid_run and
             valid_records and keys(constants, CONSTANTS) and all(type(v) is int for v in constants.values()))
    if not valid:
        ctx.findings.add("GEN-11", ref, "a: extract does not have the GEN-08 structure")
        return None
    names = [row[0] for row in records]
    results = {r.name: r for r in rows}
    tests = (
        (all(binding[k] == lfq[k] for k in DIGESTS), "b: extract digests differ from LFQ"),
        (binding["configuration_count"] == lfq["configuration_count"], "c: extract count differs from LFQ"),
        (names == [r.name for r in rows], "d: extract names differ from results"),
        (all((v[5], v[6], v[7]) == (results[v[0]].status, results[v[0]].states, results[v[0]].transitions)
             for v in records if v[0] in results), "e: extract outcome, states or transitions differ"),
    )
    for passed, message in tests:
        if not passed:
            ctx.findings.add("GEN-11", ref, message)
    return value


KEY = r"[A-Za-z0-9_]+"
VALUE = r"[A-Za-z0-9_.-]+"
PAD = r"[ \t\n\v\f\r]*"
AGGREGATE = re.compile(r"(" + KEY + r")" + PAD + r"\(([^()]*)\)")
TERM = re.compile(r"(" + KEY + r")" + PAD + r"(!=|=)" + PAD + r"(.+)", re.DOTALL)
SCALAR = re.compile(r"(lock|const|run)" + PAD + r":" + PAD + r"(.+)", re.DOTALL)
FORMATS = {"thousands", "code", "join", "codejoin"}


class Selectors:
    def __init__(self, lock, extract):
        self.lock = lock
        self.extract = extract
        self.records = [] if extract is None else [dict(zip(FIELDS, r)) for r in extract["records"]]
        self.names = {r["name"]: r for r in self.records}

    def parse(self, source):
        if not is_str(source):
            raise ParseError("selector is not a string")
        source = source.strip(SEP)
        m = SCALAR.fullmatch(source)
        if m:
            kind, arg = m.groups()
            if kind == "lock":
                parts = tuple(x.strip(SEP) for x in arg.split("."))
                if not all(re.fullmatch(KEY, k) for k in parts):
                    raise ParseError("invalid lock path")
                record = self.lock
                for key in parts:
                    if not isinstance(record, dict) or key not in record:
                        raise ParseError("unknown lock path")
                    record = record[key]
                return (kind, parts)
            if re.fullmatch(KEY, arg):
                return (kind, arg)
            raise ParseError("invalid scalar key")
        m = AGGREGATE.fullmatch(source)
        if not m:
            raise ParseError("invalid selector")
        name, args = m.groups()
        args = [x.strip(SEP) for x in args.split(",")] if args.strip(SEP) else []
        if name == "field":
            if len(args) == 2 and args[0] in FIELDS and re.fullmatch(VALUE, args[1]):
                return name, args[0], args[1]
            raise ParseError("invalid record field selector")
        if name not in ("count", "distinct", "list", "min", "max", "uniform"):
            raise ParseError("unknown selector function")
        column = args.pop(0) if args and args[0] in FIELDS else None
        if (name == "count") != (column is None):
            raise ParseError("wrong number of field arguments")
        if name in ("min", "max") and column not in INT_FIELDS or name == "list" and column not in STR_FIELDS:
            raise ParseError("aggregate field has the wrong type")
        terms = []
        for arg in args:
            term = TERM.fullmatch(arg)
            if not term:
                raise ParseError("invalid filter term")
            k, operator, raw = term.groups()
            if k not in FIELDS:
                raise ParseError("unknown filter field")
            vals = []
            for value in raw.split("|"):
                value = value.strip(SEP)
                if not re.fullmatch(VALUE, value):
                    raise ParseError("invalid filter value")
                if k in INT_FIELDS:
                    if not re.fullmatch(r"[0-9]+", value):
                        raise ParseError("invalid integer filter value")
                    try:
                        value = int(value)
                    except ValueError:
                        raise ParseError("invalid integer filter value") from None
                elif k in BOOL_FIELDS:
                    if k == "acyclic" and value == "null":
                        value = None
                    elif value in ("true", "false"):
                        value = value == "true"
                    else:
                        raise ParseError("invalid boolean filter value")
                vals.append(value)
            terms.append((k, operator == "=", tuple(vals)))
        return name, column, terms

    def evaluate(self, selector):
        name, arg = selector[:2]
        if name == "lock":
            value = self.lock
            for k in arg:
                value = value[k]
            if value is None:
                raise EvaluationError("lock value is null")
            return value
        if self.extract is None:
            raise EvaluationError("selector needs an extract")
        if name in ("const", "run"):
            value = self.extract["constants" if name == "const" else "run"].get(arg)
            if value is None:
                raise EvaluationError("record key is missing or null")
            return value
        if name == "field":
            if selector[2] not in self.names:
                raise EvaluationError("record is missing")
            return self.names[selector[2]][arg]
        filtered = []
        for record in self.records:
            if all(equal == (any(v in record[k] for v in vals) if k == "witnesses" else record[k] in vals)
                   for k, equal, vals in selector[2]):
                filtered.append(record)
        if name == "count":
            return len(filtered)
        values = [r[arg] for r in filtered]
        if name in ("min", "max"):
            if not values:
                raise EvaluationError("extreme of an empty selection")
            return (min if name == "min" else max)(values)
        if arg == "witnesses":
            values = [tuple(v) for v in values]
        if name == "distinct":
            return len(set(values))
        if name == "list":
            return sorted(set(values))
        sizes = set(Counter(values).values())
        if len(sizes) != 1:
            raise EvaluationError("selection does not have a common group size")
        return sizes.pop()


def render_value(value, fmt):
    if fmt is None and type(value) in (int, str):
        return str(value)
    if fmt == "thousands" and type(value) is int:
        return f"{value:,}"
    if fmt == "code" and type(value) in (int, str):
        return "`" + str(value) + "`"
    if fmt in ("join", "codejoin") and list_of(value, is_str):
        return ", ".join(value if fmt == "join" else ["`" + v + "`" for v in value])
    raise EvaluationError("value is not accepted by the format")


def substitution(source, selectors):
    depth = 0
    boundary = None
    for i, ch in enumerate(source):
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        elif ch == "|" and depth == 0:
            boundary = i
        if depth < 0:
            raise ParseError("unbalanced selector parentheses")
    if depth:
        raise ParseError("unbalanced selector parentheses")
    fmt = None
    if boundary is not None:
        fmt = source[boundary + 1:].strip(SEP)
        source = source[:boundary]
        if fmt not in FORMATS:
            raise ParseError("unknown format")
    return selectors.parse(source), fmt


def template_parts(text):
    pos = 0
    while True:
        start = text.find("{{", pos)
        if start < 0:
            break
        close = text.find("}}", start + 2)
        if close < 0:
            raise ParseError("unterminated substitution")
        yield start, close + 2, text[start + 2:close]
        pos = close + 2


def template_form_text(text, line):
    source = paragraph_scope(text, line).quotation_text()
    pieces = []
    pos = 0
    for sub in re.finditer(r"\{\{.*?\}\}", source, re.DOTALL):
        start, end = sub.span()
        pieces.append(source[pos:start])
        if start > pos and source[start - 1] not in SEP:
            pieces.append(" ")
        pieces.append("0")
        if end < len(source) and source[end] not in SEP:
            pieces.append(" ")
        pos = end
    pieces.append(source[pos:])
    scope = paragraph_scope("".join(pieces), line, strip_prefix=False)
    scan_inline(scope)
    ph = placeholder_for(scope.text)
    quotes = scan_quotations(scope.quotation_text())
    masked, _ = mask(scope.text, exempt_spans(scope, quotes), ph)
    return masked, ph


@dataclass
class Template:
    id: object
    cls: str
    line: int
    paths: object = None
    target: object = None
    rendered: object = None
    target_hits: int = 0
    has_block: bool = False
    parsed_text: bool = False


def check_requirements(selectors, raw, report):
    try:
        if not isinstance(raw, list):
            raise ParseError("require is not a list")
        parsed = []
        for req in raw:
            if not keys(req, ("selector", "equals")):
                raise ParseError("invalid require entry")
            parsed.append((selectors.parse(req["selector"]), req["equals"]))
    except ParseError as exc:
        report("GEN-14", str(exc))
        return
    try:
        for selector, equals in parsed:
            if not json_equal(selectors.evaluate(selector), equals):
                raise EvaluationError("template requirement is false")
    except EvaluationError as exc:
        report("GEN-15", str(exc))


def read_templates(ctx, selectors):
    ref = ctx.evidence["templates"]
    if ref is None:
        return []
    _, source = ref.read()
    try:
        value = read_json(source)
    except (ValueError, RecursionError):
        value = None
    if (not keys(value, ("schema", "templates")) or not json_equal(value["schema"], 1) or
            not isinstance(value["templates"], list)):
        ctx.findings.add("GEN-14", ref, "invalid template file")
        return []
    entries = value["templates"]
    id_counts = Counter(entry["id"] for entry in entries if isinstance(entry, dict) and is_str(entry.get("id")))
    templates = []
    seen = set()
    for entry, (ident, line) in zip(entries, id_lines(source, entries)):
        cls = entry.get("class") if isinstance(entry, dict) else None
        template = Template(ident, cls if enum(cls, CLASSES) else "support", line)
        if isinstance(entry, dict):
            if list_of(entry.get("paths"), repo_path):
                template.paths = [normalized_path(p) for p in entry["paths"]]
            target = entry.get("target")
            if (cls == "index" and keys(target, ("path", "key", "cell")) and
                    repo_path(target["path"]) and nonempty(target["key"]) and natural(target["cell"]) and
                    normalized_path(target["path"]) == normalized_path(ctx.config["index"]["path"])):
                template.target = target
        templates.append(template)

        def report(rule, message):
            ctx.findings.add(rule, ref, message, line, ident=ident, classification=template.cls)

        required = {"id", "class", "text", "target" if cls == "index" else "paths"}
        valid_id = ident is not None and re.fullmatch(TEMPLATE_ID, ident) is not None
        duplicate = ident in seen
        if valid_id:
            seen.add(ident)
        if (not isinstance(entry, dict) or not required <= entry.keys() <= required | {"require"} or
                not valid_id or not enum(cls, CLASSES) or not is_str(entry["text"])):
            report("GEN-14", "invalid template entry" + (" and duplicate id" if duplicate else ""))
            continue
        if duplicate:
            report("GEN-14", "duplicate template id")
            continue
        if cls == "index" and template.target is None:
            report("GEN-14", "invalid index target")
            continue
        if cls != "index" and template.paths is None:
            report("GEN-14", "invalid template paths")
            continue
        text = entry["text"]
        check_requirements(selectors, entry.get("require", []), report)
        masked, ph = template_form_text(text, line)
        if any(ctx.patterns.matches(masked[a:b], ph, quantifier_only=True)[0]
               for a, b in sentence_bounds(masked, False, ph)):
            report("GEN-18", "template contains a quantifier scope statement")
        forbidden = any(x in text for x in ("\u201c", "\u201d", "[signed:", "<!--"))
        if forbidden:
            report("GEN-14", "template text contains forbidden markup")
        try:
            parts = list(template_parts(text))
            selectors_and_formats = [substitution(src, selectors) for _, _, src in parts]
        except ParseError as exc:
            report("GEN-14", str(exc))
            continue
        template.parsed_text = True
        if not forbidden:
            if not parts:
                report("GEN-14", "template has no substitution")
            elif cls in ("count", "figure"):
                literal, _ = mask(text, [(a, b) for a, b, _ in parts], "")
                if len(parts) != 1 or WORD.search(literal):
                    report("GEN-14", "figure and count templates need one substitution and no literal word")

        if id_counts[ident] != 1:
            continue
        try:
            pos = 0
            chunks = []
            for (start, end, _), (selector, fmt) in zip(parts, selectors_and_formats):
                chunks.extend((text[pos:start], render_value(selectors.evaluate(selector), fmt)))
                pos = end
            template.rendered = "".join(chunks) + text[pos:]
        except EvaluationError as exc:
            report("GEN-15", str(exc))
    return templates


def check_claims(ctx, selectors):
    ref = ctx.evidence["claims"]
    if ref is None:
        return
    _, source = ref.read()
    try:
        data = read_json(source)
        entries = data["claims"]
        if not isinstance(entries, list) or not all(isinstance(c, dict) for c in entries):
            raise ValueError
    except (ValueError, TypeError, KeyError):
        raise InputError(f"{ref.label}: invalid claims data") from None
    for entry, (ident, line) in zip(entries, id_lines(source, entries)):
        if entry.get("status") != "active":
            continue
        pointers = entry.get("pointers", [])
        if not list_of(pointers, lambda p: isinstance(p, dict)):
            raise InputError(f"{ref.label}:{line}: invalid claim pointers")
        for pointer in pointers:
            if pointer.get("kind") != "run":
                continue
            try:
                value = selectors.evaluate(selectors.parse(pointer.get("selector")))
                if "expect" not in pointer or not json_equal(value, pointer["expect"]):
                    raise EvaluationError("run pointer differs from its expectation")
            except (ParseError, EvaluationError) as exc:
                ctx.findings.add("GEN-17", ref, str(exc), line, ident=ident, classification="registry")


def check_scope(ctx, ref, scope, quotes):
    spans = exempt_spans(scope, quotes)
    for text, placeholder, unit, first, last in sentences(scope, spans):
        tests = ctx.patterns.matches(text, placeholder)
        for clause, cls, matched in zip((30, 31, 32), ("scope", "count", "figure"), tests):
            if matched:
                ctx.findings.add(f"GEN-{clause}", ref, f"hand-written {cls} statement",
                                 first, last, classification=cls, unit=unit_hash(unit))


def report_stray_markers(ctx, ref, templates, strays):
    for line, ident, defect in strays:
        template = templates.get(ident)
        ctx.findings.add("GEN-13", ref, defect, line, ident=ident,
                         classification=template.cls if template is not None else "support")


def report_region_defects(ctx, ref, region, template, in_lock=False):
    cls = template.cls if template is not None else "support"

    def report(message, line=region.line):
        ctx.findings.add("GEN-13", ref, message, line, ident=region.id, classification=cls)

    if region.bad_close:
        report("block marker prefixes differ", region.end_line)
    if template is None:
        report("unknown template id")
    else:
        if template.paths is not None and ref.label not in template.paths:
            report("region is outside template paths")
        if cls == "index" or not region.inline and cls in ("figure", "count"):
            report("marker form does not fit template class")
    if in_lock:
        report("region is in a lock assessment")
    if region.fenced:
        report("block region contains a fence")
    if region.quoted:
        report("region overlaps a quotation")


def check_lock_text(ctx, ref, lock, source, templates, diffs, region_paths):
    for text, key_line in assessments(ref, lock, source):
        scope, regions, strays = assessment_scope(text, key_line)
        quotes = scan_quotations(scope.quotation_text())
        note_quotation_overlaps(scope, quotes)
        report_stray_markers(ctx, ref, templates, strays)
        for region in regions:
            check_region(ctx, ref, region, templates.get(region.id), diffs, region_paths)
        check_scope(ctx, ref, scope, quotes)


def check_index(ctx, doc):
    index = ctx.config["index"]
    pattern = re.compile(r"\]\(([A-Za-z0-9_]+)" + re.escape(index["link_suffix"]) + r"\)")
    locks = {}
    for row in doc.blocks:
        if row.kind != "body":
            continue
        seen_models = set()
        for match in pattern.finditer(row.cells[0].text):
            model = match.group(1)
            if model in seen_models:
                continue
            seen_models.add(model)
            if model not in locks:
                ref = ctx.repo_ref(index["lock"].format(model=model))
                locks[model] = read_lock(ref)[0] if ref.exists() else None
            lock = locks[model]
            if lock is None:
                continue
            lfq = lock.get("last_full_qualification")
            if lfq is None:
                message = f"index lock has no LFQ for {model}"
            else:
                if (not isinstance(lfq, dict) or not is_str(lfq.get("date")) or
                        not natural(lfq.get("configuration_count"))):
                    raise InputError(f"invalid index LFQ for {model}")
                expected = index["prefix"].format(date=lfq["date"], count=f'{lfq["configuration_count"]:,}')
                col = index["cell"]
                if col < len(row.cells) and row.cells[col].text.startswith(expected):
                    continue
                message = f"index cell does not start with the LFQ prefix for {model}"
            ctx.findings.add("GEN-21", doc.ref, message, row.first, classification="index")


@dataclass
class Edits:
    doc: Document
    lines: dict = field(default_factory=lambda: defaultdict(list))
    blocks: list = field(default_factory=list)
    targeted: bool = False
    unresolved: bool = False

    def apply(self):
        changed = self.doc.lines.copy()
        for n, edits in self.lines.items():
            cursor = len(changed[n - 1])
            line = changed[n - 1]
            for start, end, text in sorted(set(edits), reverse=True):
                if end > cursor:
                    raise InputError(f"{self.doc.ref.label}:{n}: conflicting generation targets")
                line = line[:start] + text + line[end:]
                cursor = start
            changed[n - 1] = line
        for start, end, replacement in sorted(self.blocks, reverse=True):
            changed[start:end] = replacement
        return "\n".join(changed) + ("\n" if self.doc.text.endswith("\n") else "")


def invalid_rendering(text, single_line, table):
    if "\r" in text or single_line and "\n" in text:
        return "rendering has a line break"
    if table and PIPE.search(text):
        return "rendering has an unescaped pipe"
    return None


def check_region(ctx, ref, region, template, diffs, region_paths, edits=None):
    region_paths[region.id].add(ref.label)
    report_region_defects(ctx, ref, region, template, in_lock=edits is None)
    if template is None:
        return
    if not region.inline:
        template.has_block = True
    cls = template.cls
    target = (edits is not None and template.parsed_text and not region.bad_close and cls != "index" and
              ref.label in template.paths and (region.inline or cls == "scope"))
    if target:
        edits.targeted = True
    if template.rendered is None:
        return

    error = invalid_rendering(template.rendered, region.inline, region.table)
    if error:
        ctx.findings.add("GEN-14", ctx.evidence["templates"], error, template.line,
                         ident=template.id, classification=cls)
    expected = region.rendering(template.rendered)
    mismatch = expected != region.actual
    if mismatch:
        ctx.findings.add("GEN-12", ref, "region differs from rendering", region.line, region.end_line,
                         ident=region.id, classification=cls)
        actual_lines = [region.actual] if region.inline else region.actual
        expected_lines = expected.split("\n") if region.inline else expected
        diffs.append((ref.label, region.line, region.id, expected_lines, actual_lines))

    # Checking applies to every region. Editing still needs an eligible
    # Markdown region and is refused by write if any blocking finding exists.
    if not target or error or not mismatch:
        return
    if region.inline:
        edits.lines[region.line].append((region.start, region.end, expected))
    else:
        edits.blocks.append((region.line, region.end_line - 1, expected))


def check_markdown(ctx, doc, templates, edits, diffs, region_paths, form_rules):
    report_stray_markers(ctx, doc.ref, templates, markdown_markers(doc))
    for scope in doc.scopes:
        if scope.parts[0][1] not in doc.hidden:
            quotes = scan_quotations(scope.quotation_text())
            note_quotation_overlaps(scope, quotes)
            if form_rules:
                check_scope(ctx, doc.ref, scope, quotes)

    for region in doc.regions:
        check_region(ctx, doc.ref, region, templates.get(region.id), diffs, region_paths, edits)


def check_targets(ctx, doc, templates, edits):
    for template in templates:
        if template.target is None:
            continue
        target = template.target
        rows = [b for b in doc.blocks if b.kind == "body" and target["key"] in b.cells[0].text]
        template.target_hits = len(rows)
        if len(rows) != 1:
            edits.unresolved = True
            ctx.findings.add("GEN-20", doc.ref, "index row target is not unique", ident=template.id,
                             classification="index")
            continue
        row = rows[0]
        if target["cell"] >= len(row.cells):
            edits.unresolved = True
            ctx.findings.add("GEN-20", doc.ref, "index target cell is missing", row.first, ident=template.id,
                             classification="index")
            continue
        edits.targeted = True
        if template.rendered is None:
            continue
        error = invalid_rendering(template.rendered, True, True)
        if error:
            ctx.findings.add("GEN-14", ctx.evidence["templates"], error, template.line, ident=template.id,
                             classification="index")
        cell = row.cells[target["cell"]]
        if cell.text != template.rendered:
            ctx.findings.add("GEN-20", doc.ref, "index cell differs from rendering", row.first, ident=template.id,
                             classification="index")
        if error:
            continue
        new = " " + template.rendered + " "
        line = doc.lines[row.first - 1]
        end = len(line) if cell.end == len(line.rstrip(" ")) else cell.end
        if line[cell.start:end] != new:
            edits.lines[row.first].append((cell.start, end, new))


def load_record_lock(ctx):
    ref = ctx.records["lock"]
    lock, source = read_lock(ref)
    if not lock_fields_valid(lock) or not lock_fields_valid(lock.get("last_full_qualification")):
        raise InputError(f"{ref.label}: invalid lock record fields")
    return lock, source


def audit(ctx, preview=None):
    preview = preview or {}
    lock, lock_text = load_record_lock(ctx)
    rows = result_rows(ctx.records["results"])
    check_lock(ctx, lock, rows, sensitivity_names(ctx.records["sensitivity"]))
    selectors = Selectors(lock, load_extract(ctx, lock["last_full_qualification"], rows))
    templates = read_templates(ctx, selectors)
    known = {}
    for t in templates:
        if t.id is not None and re.fullmatch(TEMPLATE_ID, t.id):
            known.setdefault(t.id, t)
    check_claims(ctx, selectors)
    diffs = []
    edits = {}
    region_paths = defaultdict(set)

    for item in ctx.config["gated"]:
        ref = ctx.repo_ref(item["path"])
        if not ref.exists():
            continue
        if item["role"] == "lock":
            data, text = (lock, lock_text) if ref.label == ctx.records["lock"].label else read_lock(ref)
            check_lock_text(ctx, ref, data, text, known, diffs, region_paths)
            continue
        doc = Document.read(ref, preview.get(ref.label))
        edit = Edits(doc)
        edits[ref.label] = edit
        check_markdown(ctx, doc, known, edit, diffs, region_paths, form_rules=True)

    index = ctx.repo_ref(ctx.config["index"]["path"])
    if index.label in edits:
        edit = edits[index.label]
        doc = edit.doc
    else:
        doc = Document.read(index, preview.get(index.label) if index.exists() else "")
        edit = Edits(doc)
        edits[index.label] = edit
        check_markdown(ctx, doc, known, edit, diffs, region_paths, form_rules=False)
    check_targets(ctx, doc, templates, edit)
    check_index(ctx, doc)

    for t in templates:
        if (t.target is not None and not t.target_hits or t.paths is not None and t.id is not None and
                re.fullmatch(TEMPLATE_ID, t.id) and not region_paths[t.id].intersection(t.paths)):
            ctx.findings.add("GEN-14", ctx.evidence["templates"], "template has no region or target hit",
                             t.line, ident=t.id, classification=t.cls)
        if (t.has_block and t.rendered is not None and
                any(FENCE.match(line.lstrip(" >")) for line in t.rendered.split("\n"))):
            ctx.findings.add("GEN-14", ctx.evidence["templates"], "block rendering contains a fence line",
                             t.line, ident=t.id, classification=t.cls)
    return edits, diffs


def show_diffs(diffs):
    for path, line, ident, expected, actual in sorted(diffs):
        location = f"{path}:{line} ({ident})"
        for change in difflib.unified_diff(expected, actual, "expected " + location, "actual " + location, lineterm=""):
            print(change, file=sys.stderr)


def atomic_write(ref, content):
    destination = ref.path
    try:
        try:
            mode = stat.S_IMODE(destination.stat().st_mode)
        except FileNotFoundError:
            mode = 0o644
        fd, tmp = tempfile.mkstemp(prefix="." + destination.name + ".", dir=destination.parent)
        try:
            with os.fdopen(fd, "wb") as output:
                if hasattr(os, "fchmod"):
                    os.fchmod(output.fileno(), mode)
                else:
                    os.chmod(tmp, mode)
                output.write(content.encode("utf-8"))
            os.replace(tmp, destination)
        finally:
            if os.path.exists(tmp):
                os.unlink(tmp)
    except (OSError, UnicodeError) as exc:
        reason = exc.strerror if isinstance(exc, OSError) else "output cannot be encoded as UTF-8"
        raise InputError(f"{ref.label}: {reason or 'cannot write file'}") from None


def protect_write(ctx, ref):
    # Replacing a symlink would not regenerate the file that check read.
    if not ref.path.resolve().is_relative_to(ctx.root) or ref.path.is_symlink():
        raise InputError(f"{ref.label}: generation target must be a regular file inside the root")
    if ref.path.resolve() in {record.path.resolve() for record in ctx.records.values()}:
        raise InputError(f"{ref.label}: generation target is a record")
    guarded = ctx.root / "formal" / "evidence"
    if (ref.path.resolve().is_relative_to(guarded) or not ref.path.is_file() or ref.path.suffix != ".md" or
            "expected" in ref.path.resolve().relative_to(ctx.root).parts or
            any(item["role"] == "lock" and (ctx.root / item["path"]).resolve() == ref.path.resolve()
                for item in ctx.config["gated"])):
        raise InputError(f"{ref.label}: protected generation target")


def write_regions(ctx, edits):
    for edit in edits.values():
        if edit.targeted and b"\r" in edit.doc.raw:
            raise InputError(f"{edit.doc.ref.label}: CR in generation target")
    blocking = {"GEN-10", "GEN-11", "GEN-13", "GEN-14", "GEN-15", "GEN-18"}
    if any(f.rule in blocking for f in ctx.findings) or any(edit.unresolved for edit in edits.values()):
        return finish(ctx.findings, ctx.args.format)
    updates = {}
    for label, edit in edits.items():
        if edit.lines or edit.blocks:
            protect_write(ctx, edit.doc.ref)
            updates[label] = edit.apply()

    # Some inputs cannot be regenerated, for example a row key in the cell
    # being replaced. Check the staged bytes before changing any file.
    original = ctx.findings
    ctx.findings = Findings()
    if updates:
        audit(ctx, updates)
    else:
        ctx.findings.extend(original)
    cannot_write = blocking | {"GEN-12", "GEN-20"}
    if any(f.rule in cannot_write for f in ctx.findings):
        return finish(ctx.findings, ctx.args.format)
    for label, content in sorted(updates.items()):
        atomic_write(edits[label].doc.ref, content)
        note(f"changed {label}")
    return finish(Findings(), ctx.args.format)


def import_model(ctx):
    formal = ctx.root / "formal"
    package = PurePosixPath(ctx.config["package"]).name
    if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", package):
        raise InputError("invalid package module name")
    sys.path.insert(0, str(formal))
    try:
        with redirect_stdout(sys.stderr):
            runner = importlib.import_module("engine.runner")
            mutants, pins, model = [importlib.import_module(package + "." + part)
                                    for part in ("mutants", "source_pins", "model")]
        return runner, mutants, pins, model
    except KeyboardInterrupt:
        raise
    except BaseException:
        raise InputError("cannot import the model and runner from the root") from None
    finally:
        sys.path.pop(0)


def journal_record(runner, record, expected):
    name = record["name"]
    who, scenario, mode = name.split(".")
    if not all((who, scenario, mode)):
        raise ValueError
    semantic = record["semantic"]
    configuration = semantic["configuration"]
    cfg = configuration["cfg"]
    kind = "mutant" if cfg["mut"] else "control" if cfg["control"] else "base"
    if who != (cfg["mut"] or cfg["control"] or "base"):
        raise ValueError
    if expected is not None and (sha(runner.canonical(semantic).encode("utf-8")) != expected.digest or
                                 runner.outcome(record) != expected.outcome):
        raise ValueError
    top_violations = record["violations"]
    violations = semantic["violations"]
    first = ""
    if top_violations:
        v = top_violations[0]
        if [runner.category(v["category"]), v["length"]] not in violations:
            raise ValueError
        first = v["category"].split(":")[0].split(" ")[0]
    prefix = "fair.witness."
    coverage = semantic["coverage"]
    witnesses = sorted({tag[len(prefix):].split(":")[0] for tag in coverage if tag.startswith(prefix)})
    values = [
        name, kind, who, scenario, mode, "fail" if violations else "pass", semantic["states"], semantic["transitions"],
        cfg["fair"], cfg["assert_coverage"], semantic.get("acyclic"),
        "states_that_cannot_reach_completion" in semantic, first, witnesses,
    ]
    if not typed_record(values):
        raise ValueError
    return values


def run_summary(ctx, count):
    if ctx.args.summary is None:
        return dict.fromkeys(RUN)
    ref = ctx.option_ref(ctx.args.summary)
    raw, content = ref.read()
    matches = [m for line in split_lines(content) for m in [SUMMARY_LINE.search(line)] if m]
    if len(matches) != 1:
        raise InputError(f"{ref.label}: expected one run summary line")
    total, wall, jobs, rss = matches[0].groups()
    try:
        total, wall, jobs = int(total), float(wall), int(jobs)
        rss = None if rss is None else float(rss)
        if not is_number(wall) or rss is not None and not is_number(rss):
            raise ValueError
    except ValueError:
        raise InputError(f"{ref.label}: invalid run summary number") from None
    if total != count:
        raise InputError(f"{ref.label}: run summary count differs from binding")
    return {"jobs": jobs, "max_worker_rss_kib": rss, "summary_sha256": sha(raw), "wall_seconds": wall}


def extract_json(binding, constants, run, records):
    def compact(value):
        return json.dumps(value, sort_keys=True, ensure_ascii=True, separators=(", ", ": "), allow_nan=False)

    lines = ["{", '  "schema": 1,']
    for key, obj in (("binding", binding), ("constants", constants), ("run", run), ("fields", list(FIELDS))):
        lines.append(f'  "{key}": {compact(obj)},')
    lines.append('  "records": [')
    for i, row in enumerate(records):
        lines.append("    " + compact(row) + ("," if i + 1 < len(records) else ""))
    return "\n".join(lines + ["  ]", "}", ""])


def protect_extract(ctx, output, inputs):
    path = output.path.resolve()
    if output.path.is_symlink() or path in {ref.path.resolve() for ref in inputs}:
        raise InputError(f"{output.label}: output would overwrite an input")
    parts = path.relative_to(ctx.root).parts if path.is_relative_to(ctx.root) else ()
    if (path.name in ("source.lock", "sensitivity.txt") or path.suffix in (".py", ".pyc") or
            parts[:2] == ("formal", "engine") or
            len(parts) > 3 and parts[0] == "formal" and parts[2] == "expected"):
        raise InputError(f"{output.label}: protected extract destination")
    if any(path == (ctx.root / item["path"]).resolve() for item in ctx.config["gated"]) or (
            path == ctx.repo_ref(ctx.config["index"]["path"]).path.resolve()):
        raise InputError(f"{output.label}: extract destination is gated text")


def matching_journal_names(journal, rows):
    valid = all(isinstance(r, dict) and nonempty(r.get("name")) for r in journal)
    if not valid:
        return False
    names = Counter(r["name"] for r in journal)
    return all(n == 1 for n in names.values()) and names == Counter(r.name for r in rows)


def common_maximum(journal):
    maxima = set()
    for record in journal:
        maximum = record["semantic"]["configuration"]["max_states"]
        if not natural(maximum):
            raise ValueError
        maxima.add(maximum)
    if len(maxima) != 1:
        raise ValueError
    return maxima.pop()


def extract_constants(mutants, pins, model, records, maximum):
    return {
        "mutants": len(mutants.CATALOG),
        "controls": len(mutants.CONTROLS),
        "controls_declared_fail": sum(x["fail"] is True for x in mutants.CONTROLS.values()),
        "pins_count": len(pins.COUNTS),
        "pins_line": len(pins.LINES),
        "anchors": sum(model.PLANNED[a][0].count(" | ") for a in model.I1A_SOURCE_STEPS),
        "steps_i1a": len(model.I1A_SOURCE_STEPS),
        "steps_i1b": len(model.I1B_SOURCE_STEPS),
        "scenarios": len({v[3] for v in records if v[1] == "base"}),
        "max_states": maximum,
    }


def extract_mode(ctx):
    lock, _ = load_record_lock(ctx)
    lfq = lock["last_full_qualification"]
    rows = result_rows(ctx.records["results"])
    sensitivity_names(ctx.records["sensitivity"])
    ref = ctx.option_ref(ctx.args.journal, as_given=True)
    raw, text = ref.read()
    journal = []
    for n, line in enumerate(split_lines(text), 1):
        if line:
            try:
                journal.append(read_json(line))
            except (ValueError, RecursionError):
                raise InputError(f"{ref.label}:{n}: invalid journal JSON") from None
    binding = {k: lfq[k] for k in (*DIGESTS, "configuration_count")}
    binding["journal_sha256"] = sha(raw)
    run = run_summary(ctx, binding["configuration_count"])
    runner, mutants, pins, model = import_model(ctx)
    expected = {r.name: r for r in rows}
    try:
        valid_names = matching_journal_names(journal, rows)
    except KeyboardInterrupt:
        raise
    except BaseException:
        valid_names = False
    if not valid_names:
        ctx.findings.add("GEN-51", ref, "a: journal names do not match results exactly once each")

    records = []
    invalid_record = False
    for record in journal:
        try:
            with redirect_stdout(sys.stderr):
                records.append(journal_record(runner, record, expected.get(record["name"])))
        except KeyboardInterrupt:
            raise
        except BaseException:
            invalid_record = True
    if invalid_record:
        ctx.findings.add("GEN-51", ref, "b: journal record failed authentication or projection")
    try:
        maximum = common_maximum(journal)
    except KeyboardInterrupt:
        raise
    except BaseException:
        ctx.findings.add("GEN-51", ref, "c: journal lacks a common max_states value")
    else:
        try:
            with redirect_stdout(sys.stderr):
                constants = extract_constants(mutants, pins, model, records, maximum)
        except KeyboardInterrupt:
            raise
        except BaseException:
            ctx.findings.add("GEN-51", ref, "c: cannot compute model constants")
    if ctx.findings:
        return finish(ctx.findings, ctx.args.format)
    output = ctx.option_ref(ctx.args.out)
    inputs = [*ctx.records.values(), ref,
              ctx.option_ref(ctx.args.config) if ctx.args.config is not None else ctx.repo_ref(CONFIG_PATH)]
    if ctx.args.summary is not None:
        inputs.append(ctx.option_ref(ctx.args.summary))
    protect_extract(ctx, output, inputs)
    records.sort(key=lambda row: row[0])
    atomic_write(output, extract_json(binding, constants, run, records))
    return finish(ctx.findings, ctx.args.format)


class Parser(argparse.ArgumentParser):
    def error(self, message):
        raise InputError(message)


def parser():
    ap = Parser(description="Check, write, or extract Phase 1 evidence.")
    ap.add_argument("--self-test", action="store_true", help="run synthetic rule fixtures and conformance vectors alone")
    modes = ap.add_subparsers(dest="mode", required=True)
    check = modes.add_parser("check", help="check evidence binding, templates, and generation rules")
    check.add_argument("--diff", action="store_true", help="show expected versus actual regions on stderr")
    write = modes.add_parser("write", help="regenerate Markdown regions and the index cell")
    extract = modes.add_parser("extract", help="authenticate a model journal and write a run extract")
    extract.add_argument("--journal", required=True, help="model results journal (JSON Lines)")
    extract.add_argument("--summary", help="optional run summary")
    extract.add_argument("--out", required=True, help="run extract destination")
    for mode in (check, write, extract):
        mode.add_argument("--root", default=".", help="root tree (default: current directory)")
        mode.add_argument("--config", help=f"config file (default: under root at {CONFIG_PATH})")
        mode.add_argument("--claims", help="override the claims file")
        mode.add_argument("--excerpts", action="append", help="override excerpt files (repeatable)")
        mode.add_argument("--templates", help="override the templates file")
        mode.add_argument("--extract", help="override the run extract file")
        mode.add_argument("--format", choices=("text", "json"), default="text", help="findings format (default: text)")
        mode.add_argument("--strict", action="store_true", help="reject null evidence entries (except in extract mode)")
    return ap


def finish(findings, fmt):
    findings.emit(fmt)
    note(f"{len(findings)} finding(s)" if findings else "clean")
    return 1 if findings else 0


def main(argv):
    try:
        if argv == ["--self-test"]:
            return self_test()
        if "--self-test" in argv:
            raise InputError("--self-test must be used alone")
        args = parser().parse_args(argv)
        ctx = Context(args)
        if args.mode == "extract":
            return extract_mode(ctx)
        ctx.load_evidence()
        edits, diffs = audit(ctx)
        if args.mode == "write":
            return write_regions(ctx, edits)
        if args.diff:
            show_diffs(diffs)
        return finish(ctx.findings, args.format)
    except (InputError, UnicodeError, RecursionError) as exc:
        message = str(exc) if isinstance(exc, InputError) else "input cannot be processed"
        note(f"error: {message}")
        return 2
    except OSError as exc:
        note(f"error: {exc.strerror or 'file operation failed'}")
        return 2


# Synthetic integration fixtures. Temporary roots exercise the public interface,
# including file locations and streams, without any of the surrounding checkout.
TEST_PACKAGE = "formal/parallel_backend"
TEST_DOC = TEST_PACKAGE + "/README.md"
TEST_LOCK = TEST_PACKAGE + "/source.lock"
TEST_RESULTS = TEST_PACKAGE + "/expected/results.tsv"
TEST_SENSITIVITY = TEST_PACKAGE + "/sensitivity.txt"
TEST_EV = "formal/evidence/parallel_backend"
TEST_EXTRACT = TEST_EV + "/run-extract.json"
TEST_TEMPLATES = TEST_EV + "/templates.json"
TEST_CLAIMS = TEST_EV + "/claims.json"
TEST_INDEX = "formal/README.md"
TEST_HEADER = "| Model | Status | Run |\n|---|---|---|\n"
TEST_PREFIX = "{date}\uff1a{count} \u914d\u7f6e"
TEST_ROW = "| [PB](parallel_backend/README.md) | ready | 2032-05-06\uff1a1 \u914d\u7f6e |\n"
VECTOR_RECORDS = [
    ["base.s1.sc", "base", "base", "s1", "sc", "pass", 10, 12, True, True, True, False, "", []],
    ["base.s2.sc", "base", "base", "s2", "sc", "pass", 20, 30, False, False, None, False, "", []],
    ["c1.s3.sc_hb", "control", "c1", "s3", "sc_hb", "fail", 5, 6, False, False, None, False, "A-1", []],
    ["m1.s1.sc", "mutant", "m1", "s1", "sc", "fail", 7, 9, True, False, None, True, "S1", ["FAIR"]],
]


def test_config():
    basic_numbers = (
        "zero two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen "
        "sixteen seventeen eighteen nineteen twenty"
    ).split()
    numbers = dict(zip(basic_numbers, [0] + list(range(2, 21))))
    numbers.update(zip("thirty forty fifty sixty seventy eighty ninety hundred thousand".split(),
                       [30, 40, 50, 60, 70, 80, 90, 100, 1000]))
    entities = "scenario scenarios mutant mutants control controls configuration configurations record records".split()
    return {
        "schema": 1,
        "package": TEST_PACKAGE,
        "gated": [{"path": TEST_DOC, "role": "narrative"}, {"path": TEST_LOCK, "role": "lock"}],
        "exempt": [],
        "records": {"lock": TEST_LOCK, "results": TEST_RESULTS, "sensitivity": TEST_SENSITIVITY},
        "evidence": {"claims": TEST_CLAIMS, "excerpts": None, "templates": TEST_TEMPLATES, "extract": TEST_EXTRACT},
        "index": {"path": TEST_INDEX, "link_suffix": "/README.md", "lock": "formal/{model}/source.lock",
                  "cell": 2, "prefix": TEST_PREFIX},
        "budget": {"status": "proposed", "package_max": 9000, "file_max": {}, "net_basis": "all",
                   "count_markup": False, "count_registry": True, "count_templates": True},
        "limits": {"claim_max_words": 40, "procedure_residual_max": 4},
        "patterns": {
            "quantifiers": "every each all any only no none except".split(), "entities": entities, "scope_window": 4,
            "count_nouns": entities + "state states anchor anchors pin pins witness witnesses step steps kill kills".split(),
            "count_window": 3, "figure_nouns": "s ms seconds KiB MiB GiB job jobs worker workers hours".split(),
            "number_words": numbers,
        },
        "pointers": {"repo_targets": [], "excerpt_authorities": [], "number_authorities": []},
        "quotation": {"quotable": {"gated": [], "prompt": []}, "rule_authorities": {"procedure": [], "assertion": []}},
    }


def test_template(text="{{ count() }}", ident="t1", cls="scope", **overrides):
    value = {"id": ident, "class": cls, "text": text}
    if cls == "index":
        value["target"] = {"path": TEST_INDEX, "key": "](parallel_backend/README.md)", "cell": 2}
    else:
        value["paths"] = [TEST_DOC]
    value.update(overrides)
    return value


class Fixture:
    def __init__(self, parent, name):
        self.root = parent / name
        self.cfg = test_config()
        self.put_json(CONFIG_PATH, self.cfg)
        self.lock = {k: k[0] * 64 for k in DIGESTS}
        self.lock.update(configuration_count=1, outcome_summary={"pass": 1, "fail": 0},
                         date="2032-05-06", tier="full", assessment="The ledger was filed.")
        self.lock["last_full_qualification"] = self.lock.copy()
        self.put_json(TEST_LOCK, self.lock, canonical=True)
        self.records = [VECTOR_RECORDS[0].copy()]
        self.semantic = {
            "configuration": {"cfg": {"mut": "", "control": "", "fair": True, "assert_coverage": True}, "max_states": 90},
            "states": 10, "transitions": 12, "violations": [], "acyclic": True, "coverage": [],
        }
        self.journal = {"name": self.records[0][0], "semantic": self.semantic, "violations": []}
        self.results()
        self.put(TEST_SENSITIVITY, "# None.\n")
        self.put(TEST_DOC, "The ledger was filed.\n")
        self.put(TEST_INDEX, TEST_HEADER + TEST_ROW)
        self.templates()
        self.claims()
        self.extract()

    def put(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(text.encode("utf-8"))

    def put_json(self, name, data, canonical=False):
        self.put(name, json.dumps(data, indent=2, sort_keys=canonical) + "\n")

    def results(self):
        digest = sha(json.dumps(self.semantic, sort_keys=True, separators=(",", ":")).encode("utf-8"))
        self.put(TEST_RESULTS, "\t".join(TSV) + f"\nbase.s1.sc\t10\t12\t2\tpass\t{digest}\n")

    def templates(self, *templates):
        self.put_json(TEST_TEMPLATES, {"schema": 1, "templates": list(templates)})

    def claims(self, *claims):
        self.put_json(TEST_CLAIMS, {"schema": 1, "prefix": "PB", "claims": list(claims)})

    def extract(self):
        binding = {k: self.lock[k] for k in (*DIGESTS, "configuration_count")}
        binding["journal_sha256"] = "a" * 64
        self.put(TEST_EXTRACT, extract_json(binding, dict.fromkeys(CONSTANTS, 1), dict.fromkeys(RUN), self.records))

    def fake_modules(self):
        self.put("formal/engine/__init__.py", "")
        self.put("formal/engine/runner.py", """import json

def canonical(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"))

def category(value):
    return value.split(":")[0]

def outcome(record):
    return ",".join(category(v["category"]) + ":" + str(v["length"]) for v in record["violations"]) or "pass"
""")
        self.put(TEST_PACKAGE + "/__init__.py", "")
        self.put(TEST_PACKAGE + "/mutants.py", "CATALOG = {'m': {}}\nCONTROLS = {'c': {'fail': True}}\n")
        self.put(TEST_PACKAGE + "/source_pins.py", "COUNTS = {'a': 0, 'b': 1}\nLINES = ('pin',)\n")
        self.put(TEST_PACKAGE + "/model.py",
                 "PLANNED = {'a': ('a | b | c', None)}\nI1A_SOURCE_STEPS = {'a'}\nI1B_SOURCE_STEPS = {'b'}\n")
        self.put("journal.jsonl", json.dumps(self.journal) + "\n")

    def invoke(self, mode="check", *args):
        stdout, stderr = io.StringIO(), io.StringIO()
        with redirect_stdout(stdout), redirect_stderr(stderr):
            status = main([mode, "--root", str(self.root), "--format", "json", *args])
        return status, [read_json(line) for line in split_lines(stdout.getvalue())], stderr.getvalue()


def verify(condition, message):
    if not condition:
        raise AssertionError(message)


def expect_fixture(fixture, expected=None, mode="check", *args):
    status, findings, err = fixture.invoke(mode, *args)
    if expected is None:
        expected = []
    elif isinstance(expected, (tuple, dict)):
        expected = [expected]
    if expected and isinstance(expected[0], tuple):
        # Original vectors may specify only their listed fields.
        actual = [(f["rule"], f["path"], f["line"], f["end_line"], f["id"]) for f in findings]
        equal = actual == expected
    else:
        actual = findings
        equal = json_equal(actual, expected)
    verify(status == (1 if expected else 0) and equal,
           f"{fixture.root.name}: status {status}, findings {actual!r}, expected {expected!r}; {err.strip()}")
    return findings


def expected_finding(rule, path, message, line=1, end=None, ident=None, cls="support", unit_text=None):
    unit = None if unit_text is None else hashlib.sha256(unit_text.encode("utf-8")).hexdigest()[:16]
    return {"rule": rule, "path": path, "line": line, "end_line": line if end is None else end, "id": ident,
            "class": cls, "unit": unit, "message": message, "tool": "evidence-generate"}


def change_json(fixture, name, mutation):
    value = read_json((fixture.root / name).read_text(encoding="utf-8"))
    mutation(value)
    fixture.put_json(name, value, canonical=name == TEST_LOCK)


class RulePairs:
    def __init__(self, parent):
        self.parent = parent
        self.count = Counter()

    def pair(self, rule, setup, defect, findings, mode="check"):
        self.count[rule] += 1
        label = f"{rule}-{self.count[rule]}"
        for failing in (False, True):
            fixture = Fixture(self.parent, label + ("-defect" if failing else "-twin"))
            setup(fixture)
            if failing:
                defect(fixture)
            args = ()
            if mode == "extract":
                args = ("--journal", (fixture.root / "journal.jsonl").as_posix(),
                        "--out", (fixture.root / "out.json").as_posix())
            expected = findings(fixture) if callable(findings) else findings
            try:
                expect_fixture(fixture, expected if failing else None, mode, *args)
                if mode == "extract":
                    output = fixture.root / "out.json"
                    verify(output.exists() != failing, "GEN-51: only a clean extract writes output")
                    if not failing:
                        result = read_json(output.read_text(encoding="utf-8"))
                        binding = {key: fixture.lock[key] for key in (*DIGESTS, "configuration_count")}
                        binding["journal_sha256"] = sha((fixture.root / "journal.jsonl").read_bytes())
                        verify(result["binding"] == binding and result["records"] == fixture.records and
                               result["fields"] == list(FIELDS) and result["run"] == dict.fromkeys(RUN) and
                               result["constants"] == {"anchors": 2, "controls": 1, "controls_declared_fail": 1,
                                                       "max_states": 90, "mutants": 1, "pins_count": 2, "pins_line": 1,
                                                       "scenarios": 1, "steps_i1a": 1, "steps_i1b": 1}, "extract data")
            finally:
                if mode == "extract":
                    clear_fake_modules()


def clear_fake_modules():
    for name in list(sys.modules):
        if name.split(".")[0] in ("engine", "parallel_backend"):
            del sys.modules[name]


def no_setup(fixture):
    pass


def check_record_pairs(pairs):
    def skip_binding(f):
        f.cfg["evidence"]["extract"] = None
        f.put_json(CONFIG_PATH, f.cfg)
        (f.root / TEST_INDEX).unlink()

    def quick(f):
        skip_binding(f)
        change_json(f, TEST_LOCK, lambda data: data.update(tier="quick"))

    def lfq(f, **field):
        change_json(f, TEST_LOCK, lambda data: data["last_full_qualification"].update(field))

    def tsv(f, reversed_names=False):
        rows = ["base.s1.sc\t10\t12\t2\tpass\ta", "base.s2.sc\t10\t12\t2\tpass\tb"]
        if reversed_names:
            rows.reverse()
        f.put(TEST_RESULTS, "\n".join(["\t".join(TSV), *rows, ""]))

    def two_rows(f):
        quick(f)
        lfq(f, configuration_count=2, outcome_summary={"fail": 0, "pass": 2})
        tsv(f)

    tests = [
        (quick, lambda f: lfq(f, configuration_count=2), "a: results count differs from LFQ"),
        (quick, lambda f: lfq(f, outcome_summary={"fail": 0, "pass": 2}), "b: results outcomes differ from LFQ"),
        (quick, lambda f: lfq(f, outcome_summary={"fail": 1, "pass": 1}), "b: results outcomes differ from LFQ"),
        (two_rows, lambda f: tsv(f, True), "c: results names are not strictly ascending"),
        (quick, lambda f: f.put(TEST_SENSITIVITY, "m2.s5.sc\n"), "d: sensitivity names differ from failing results"),
    ]
    top_edits = [("configuration_count", 2), ("outcome_summary", {"fail": 1, "pass": 1})]
    top_edits.extend((key, "other") for key in DIGESTS)
    for key, wrong in top_edits:
        tests.append((skip_binding, lambda f, k=key, v=wrong: change_json(f, TEST_LOCK, lambda d: d.update({k: v})),
                      "e: full top-level lock fields differ from LFQ"))
    for clean, defective, message in tests:
        pairs.pair("GEN-10", clean, defective, expected_finding("GEN-10", TEST_LOCK, message))

    structural = "a: extract does not have the GEN-08 structure"
    for source in ("{", "[]", '{"schema": 1, "schema": 1}'):
        pairs.pair("GEN-11", no_setup, lambda f, text=source: f.put(TEST_EXTRACT, text),
                   expected_finding("GEN-11", TEST_EXTRACT, structural))
    variations = [
        (lambda d: d.update(schema=2), structural),
        (lambda d: d.update(other=0), structural),
        (lambda d: d["binding"].pop("journal_sha256"), structural),
        (lambda d: d["constants"].pop("anchors"), structural),
        (lambda d: d["run"].pop("jobs"), structural),
        (lambda d: d["fields"].reverse(), structural),
        (lambda d: d["records"][0].__setitem__(6, True), structural),
        (lambda d: d["binding"].update(configuration_count=2), "c: extract count differs from LFQ"),
        (lambda d: d["records"][0].__setitem__(0, "base.s2.sc"), "d: extract names differ from results"),
    ]
    variations.extend((lambda d, k=k: d["binding"].update({k: "other"}), "b: extract digests differ from LFQ")
                      for k in DIGESTS)
    variations.extend((lambda d, i=i, v=v: d["records"][0].__setitem__(i, v),
                       "e: extract outcome, states or transitions differ") for i, v in ((5, "fail"), (6, 11), (7, 13)))
    for change, message in variations:
        pairs.pair("GEN-11", no_setup, lambda f, fn=change: change_json(f, TEST_EXTRACT, fn),
                   expected_finding("GEN-11", TEST_EXTRACT, message))


def template_rule_pairs(pairs):
    def inline(text, ident="t1"):
        return f"<!--g:{ident}-->{text}<!--/g-->\n"

    def block(text):
        return f"<!-- gen:begin t1 -->\n{text}\n<!-- gen:end t1 -->\n"

    def marked(f, entry=None, text="1", region=inline):
        f.templates(test_template() if entry is None else entry)
        f.put(TEST_DOC, region(text))

    def index_entry(text, key="ledger"):
        return test_template(text, "idx", "index", target={"path": TEST_INDEX, "key": key, "cell": 2})

    def cell_row(content, key="ledger"):
        return f"| {key} | ready | {content} |\n"

    def index_marked(f, content="1", source="{{ count() }}"):
        f.put(TEST_INDEX, TEST_HEADER + cell_row(content))
        f.templates(index_entry(source))

    def t_error(message, cls="scope", ident="t1", line=5):
        return expected_finding("GEN-14", TEST_TEMPLATES, message, line, ident=ident, cls=cls)

    def r_error(path=TEST_DOC, line=1, end=None, cls="scope", ident="t1"):
        return expected_finding("GEN-12", path, "region differs from rendering", line, end, ident, cls)

    def m_error(message, line=1, cls="scope", ident="t1", path=TEST_DOC):
        return expected_finding("GEN-13", path, message, line, ident=ident, cls=cls)

    def i_error(message, line=3):
        return expected_finding("GEN-20", TEST_INDEX, message, line, ident="idx", cls="index")

    for cls, region, end in (("figure", inline, 1), ("count", inline, 1), ("scope", block, 3)):
        pairs.pair("GEN-12", lambda f: marked(f, test_template(cls=cls), region=region),
                   lambda f: f.put(TEST_DOC, region("4")), r_error(end=end, cls=cls))

    def allowed_elsewhere(f):
        f.templates(test_template(paths=[TEST_INDEX]))
        f.put(TEST_INDEX, TEST_HEADER + TEST_ROW + inline("1"))

    def lock_reference(f):
        marked(f, test_template(paths=[TEST_DOC, TEST_LOCK]))

    marker_tests = [
        (marked, lambda f: f.put(TEST_DOC, inline("1") + "<!--g:t1-->\n"),
         m_error("unpaired inline begin marker", line=2)),
        (marked, lambda f: f.put(TEST_DOC, inline("1") + "<!--/g-->\n"),
         m_error("unpaired inline end marker", line=2, cls="support", ident=None)),
        (marked, lambda f: f.put(TEST_DOC, inline("1") + "<!-- gen:end t1 -->\n"),
         m_error("unpaired end marker", line=2)),
        (lambda f: marked(f, region=lambda t: "> " + block(t).replace("\n", "\n> ").removesuffix("> ")),
         lambda f: f.put(TEST_DOC, "> <!-- gen:begin t1 -->\n> 1\n<!-- gen:end t1 -->\n"),
         m_error("block marker prefixes differ", line=3)),
        (no_setup, lambda f: f.put(TEST_DOC, inline("1", "zz")),
         m_error("unknown template id", ident="zz", cls="support")),
        (allowed_elsewhere, lambda f: f.put(TEST_DOC, inline("1")),
         m_error("region is outside template paths")),
        (index_marked, lambda f: f.put(TEST_DOC, inline("1", "idx")),
         m_error("marker form does not fit template class", cls="index", ident="idx")),
        (lock_reference, lambda f: change_json(f, TEST_LOCK, lambda d: d.update(assessment=inline("1"))),
         m_error("region is in a lock assessment", line=2, path=TEST_LOCK)),
        (marked, lambda f: f.put(TEST_DOC, "\u201c" + inline("1").strip() + "\u201d [signed:DOC:1]\n"),
         m_error("region overlaps a quotation")),
        (lambda f: marked(f, region=block), lambda f: f.put(TEST_DOC, block("```\n1\n```")),
         [m_error("block region contains a fence"), r_error(end=5)]),
    ]
    for clean, defective, finding in marker_tests:
        pairs.pair("GEN-13", clean, defective, finding)
    for cls in ("figure", "count"):
        pairs.pair("GEN-13", lambda f: marked(f, test_template(cls=cls)), lambda f: f.put(TEST_DOC, block("1")),
                   m_error("marker form does not fit template class", cls=cls))

    pairs.pair("GEN-14", no_setup, lambda f: f.put(TEST_TEMPLATES, "{"), t_error("invalid template file",
                                                                             cls="support", ident=None, line=1))
    for entry, cls in (({k: v for k, v in test_template().items() if k != "text"}, "scope"),
                       (test_template(extra_key=0), "scope"), (test_template(text=1), "scope"),
                       (test_template(cls="not-a-class"), "support")):
        pairs.pair("GEN-14", marked, lambda f: f.templates(entry), t_error("invalid template entry", cls=cls))
    pairs.pair("GEN-14", marked, lambda f: f.templates(test_template(), test_template()),
               t_error("duplicate template id", line=13))
    pairs.pair("GEN-14", marked, lambda f: f.put(TEST_DOC, "A note.\n"), t_error("template has no region or target hit"))
    pairs.pair("GEN-14", index_marked, lambda f: f.put(TEST_INDEX, TEST_HEADER),
               [i_error("index row target is not unique", 1),
                t_error("template has no region or target hit", cls="index", ident="idx")])
    pairs.pair("GEN-14", marked, lambda f: f.templates(test_template("1")), t_error("template has no substitution"))
    for cls, display, source in (("figure", "Item 1", "Item {{ count() }}"),
                                 ("count", "1 1", "{{ count() }} {{ count() }}")):
        def literal_twin(f):
            change_json(f, TEST_LOCK, lambda d: d.update(display=display))
            marked(f, test_template("{{ lock:display }}", cls=cls), display)

        pairs.pair("GEN-14", literal_twin, lambda f: f.templates(test_template(source, cls=cls)),
                   t_error("figure and count templates need one substitution and no literal word", cls=cls))
    for source, message in [
        ("{{ broken }}", "invalid selector"),
        ("{{ count(states=oops) }}", "invalid integer filter value"),
        ("{{ count(unknown=base) }}", "unknown filter field"),
        ("{{ unknown() }}", "unknown selector function"),
        ("{{ count() | unknown }}", "unknown format"),
        ("{{ lock:unlisted }}", "unknown lock path"),
    ]:
        pairs.pair("GEN-14", marked, lambda f: f.templates(test_template(source)), t_error(message))
    pairs.pair("GEN-14", lambda f: marked(f, test_template(require=[{"selector": "count()", "equals": 1}])),
               lambda f: f.templates(test_template(require=[{"selector": "no-selector", "equals": 1}])),
               t_error("invalid selector"))
    pairs.pair("GEN-14", lambda f: marked(f, test_template(require=[])),
               lambda f: f.templates(test_template(require=False)), t_error("require is not a list"))
    for literal in ("\u201c", "\u201d", "[signed:", "<!--"):
        def banned_text_twin(f):
            change_json(f, TEST_LOCK, lambda d: d.update(display=literal + " 1"))
            marked(f, test_template("{{ lock:display }}"), literal + " 1")

        pairs.pair("GEN-14", banned_text_twin, lambda f: f.templates(test_template(literal + " {{ count() }}")),
                   t_error("template text contains forbidden markup"))
    pairs.pair("GEN-14", marked, lambda f: f.templates(test_template("{{ count() }}\nx")),
               [t_error("rendering has a line break"), r_error()])
    for valid, invalid, message in (
        ("{{ count() }}", "{{ count() }}\nx", "rendering has a line break"),
        ("{{ count() }}\\|x", "{{ count() }}|x", "rendering has an unescaped pipe"),
    ):
        original = "1" + valid[len("{{ count() }}"):]
        pairs.pair("GEN-14", lambda f: index_marked(f, original, valid),
                   lambda f: f.templates(index_entry(invalid)),
                   [i_error("index cell differs from rendering"), t_error(message, cls="index", ident="idx")])
    pairs.pair("GEN-14", lambda f: marked(f, test_template("{{ count() }}\\|x"), "1\\|x",
                                        lambda text: "| " + inline(text).strip() + " |\n"),
               lambda f: f.templates(test_template("{{ count() }}|x")), [t_error("rendering has an unescaped pipe"), r_error()])
    pairs.pair("GEN-14", lambda f: marked(f, test_template("{{ count() }}\n~~ x"), "1\n~~ x", block),
               lambda f: f.templates(test_template("{{ count() }}\n~~~ x")),
               [t_error("block rendering contains a fence line"), r_error(end=4)])

    for entry, message in ((test_template("{{ min(states, kind=absent) }}"), "extreme of an empty selection"),
                           (test_template(require=[{"selector": "count()", "equals": 9}]), "template requirement is false")):
        pairs.pair("GEN-15", marked, lambda f: f.templates(entry),
                   expected_finding("GEN-15", TEST_TEMPLATES, message, 5, ident="t1", cls="scope"))
    def scope_twin(f):
        text = "Each 1 amber scenario."
        change_json(f, TEST_LOCK, lambda d: d.update(display=text))
        marked(f, test_template("{{ lock:display }}"), text)

    pairs.pair("GEN-18", scope_twin, lambda f: f.templates(test_template("Each {{ count() }} amber scenario.")),
               expected_finding("GEN-18", TEST_TEMPLATES, "template contains a quantifier scope statement", 5,
                                ident="t1", cls="scope"))
    pairs.pair("GEN-20", index_marked, lambda f: f.put(TEST_INDEX, TEST_HEADER + cell_row("1") * 2),
               i_error("index row target is not unique", 1))
    pairs.pair("GEN-20", index_marked, lambda f: f.put(TEST_INDEX, TEST_HEADER + "| ledger |\n"),
               i_error("index target cell is missing"))
    pairs.pair("GEN-20", index_marked, lambda f: f.put(TEST_INDEX, TEST_HEADER + cell_row("stale")),
               i_error("index cell differs from rendering"))


def text_rule_pairs(pairs):
    def claim(f, selector="count()", expect=1):
        f.claims({"id": "PB-0001", "status": "active", "assertion": "A ledger entry exists.",
                  "pointers": [{"kind": "run", "selector": selector, "expect": expect}]})

    for selector, expect, message in [
        ("broken", 1, "invalid selector"),
        ("field(states,missing.s1.sc)", 1, "record is missing"),
        ("count()", 2, "run pointer differs from its expectation"),
        ("count()", True, "run pointer differs from its expectation"),
    ]:
        pairs.pair("GEN-17", claim, lambda f: claim(f, selector, expect),
                   expected_finding("GEN-17", TEST_CLAIMS, message, 6, ident="PB-0001", cls="registry"))

    def alternate_index(f):
        f.put(TEST_INDEX, TEST_HEADER + TEST_ROW.replace("](parallel_backend/", "](m/"))
        f.put_json("formal/m/source.lock",
                   {"last_full_qualification": {"date": "2032-05-06", "configuration_count": 1}}, True)

    pairs.pair("GEN-21", no_setup, lambda f: f.put(TEST_INDEX, TEST_HEADER + TEST_ROW.replace("\uff1a1 ", "\uff1a9 ")),
               expected_finding("GEN-21", TEST_INDEX, "index cell does not start with the LFQ prefix for parallel_backend",
                                3, cls="index"))
    pairs.pair("GEN-21", alternate_index, lambda f: f.put_json("formal/m/source.lock", {}, True),
               expected_finding("GEN-21", TEST_INDEX, "index lock has no LFQ for m", 3, cls="index"))

    def ratio_word(f):
        f.cfg["patterns"]["number_words"]["1/2"] = 1
        f.put_json(CONFIG_PATH, f.cfg)
        f.put(TEST_DOC, "A 1:2 ratio.\n")

    for rule, cls, near, bad, unit, end in [
        ("GEN-30", "scope", "Each blue page\nwas sent.", "Each blue scenario\nwas sent.",
         "Each blue scenario was sent.", 2),
        ("GEN-30", "scope", "Two of the six brisk pale wide new pages passed.",
         "Two of the six brisk pale wide new records passed.", "Two of the six brisk pale wide new records passed.", 1),
        ("GEN-31", "count", "| Seven, quiet states |", "| Seven quiet states |", "Seven quiet states", 1),
        ("GEN-32", "figure", "# Measured 6.5 ticks", "# Measured 6.5 seconds", "Measured 6.5 seconds", 1),
        ("GEN-32", "figure", "Digest deadbeefcafe.", "Digest 0a1b2c3d4e5f.", "Digest 0a1b2c3d4e5f.", 1),
    ]:
        pairs.pair(rule, lambda f: f.put(TEST_DOC, near + "\n"), lambda f: f.put(TEST_DOC, bad + "\n"),
                   expected_finding(rule, TEST_DOC, f"hand-written {cls} statement", end=end, cls=cls, unit_text=unit))
    pairs.pair("GEN-31", ratio_word, lambda f: f.put(TEST_DOC, "A 1/2 ratio.\n"),
               expected_finding("GEN-31", TEST_DOC, "hand-written count statement", cls="count", unit_text="A 1/2 ratio."))


def extract_rule_pairs(pairs):
    def duplicate_row(f):
        record = json.dumps(f.journal) + "\n"
        f.put("journal.jsonl", record * 2)

    def stale_state(f):
        f.semantic["states"] = 11
        f.put("journal.jsonl", json.dumps(f.journal) + "\n")

    def missing_plan(f):
        f.put(TEST_PACKAGE + "/model.py", "PLANNED = {}\nI1A_SOURCE_STEPS = {'a'}\nI1B_SOURCE_STEPS = {'b'}\n")

    def bad_runner(f):
        path = "formal/engine/runner.py"
        good = (f.root / path).read_text(encoding="utf-8")
        f.put(path, good.replace("return json.dumps(value,", "return missing_helper(value,"))

    def bad_projection(f):
        f.semantic["coverage"] = [True]
        f.results()  # Authenticate the faulty field so only projection fails.
        f.put("journal.jsonl", json.dumps(f.journal) + "\n")

    def raising_attribute(f):
        f.put(TEST_PACKAGE + "/model.py", "def __getattr__(name):\n    raise SystemExit(7)\n")

    for defect, message in [
        (duplicate_row, "a: journal names do not match results exactly once each"),
        (stale_state, "b: journal record failed authentication or projection"),
        (bad_runner, "b: journal record failed authentication or projection"),
        (bad_projection, "b: journal record failed authentication or projection"),
        (missing_plan, "c: cannot compute model constants"),
        (raising_attribute, "c: cannot compute model constants"),
    ]:
        pairs.pair("GEN-51", Fixture.fake_modules, defect,
                   lambda f: expected_finding("GEN-51", (f.root / "journal.jsonl").as_posix(), message), "extract")


def rule_fixtures(parent):
    pairs = RulePairs(parent)
    check_record_pairs(pairs)
    template_rule_pairs(pairs)
    text_rule_pairs(pairs)
    extract_rule_pairs(pairs)
    verify(sorted(pairs.count) == ["GEN-10", "GEN-11", "GEN-12", "GEN-13", "GEN-14", "GEN-15", "GEN-17",
                                   "GEN-18", "GEN-20", "GEN-21", "GEN-30", "GEN-31", "GEN-32", "GEN-51"],
           "ER-45: every reporting rule has a paired fixture")
    for rule in sorted(pairs.count):
        print(f"self-test {rule}: positive PASS, negative PASS")
    return dict(sorted(pairs.count.items()))


def vector_tests(parent):
    patterns = Patterns(test_config()["patterns"])
    placeholder = "\ue000"

    def parsed(text):
        return Document.read(FileRef(Path("vector.md"), "vector.md"), text)

    def vector(number, condition):
        verify(condition, f"VEC-{number}")
        print(f"self-test VEC-{number}: PASS")

    def inline_counts(text):
        doc = parsed(text)
        verify(not markdown_markers(doc) and len(doc.scopes) == 1, "inline vector has valid markers")
        counts = Counter()
        scope = doc.scopes[0]
        ranges = []
        for a, b, r in scope.inline:
            ranges.append((a, r.start, r.end, b))
        for word in WORD.finditer(text):
            start, end = word.span()
            kind = "hand"
            for a, content, close, b in ranges:
                if a <= start and end <= b:
                    kind = "generated" if overlaps((start, end), (content, close)) and content < close else "marker"
                    break
            counts[kind] += 1
        return sum(counts.values()), counts

    vector(4, inline_counts("x <!--g:n-->114<!--/g--> y(<!--g:m-->2<!--/g-->)z") ==
           (3, {"hand": 2, "generated": 1}))

    def match_group(matches, misses, column):
        return (all(patterns.matches(s, placeholder)[column] for s in matches) and
                not any(patterns.matches(s, placeholder)[column] for s in misses))

    vector(7, match_group(
        ["every red and blue record", "each of the 40 alpha mutants", "12 of the 40 alpha configurations",
         "all nine controls"],
        ["every listed row", "Only the lock lands.",
         "every part of the five long and detailed arguments about a control", "for every row, the control"], 0
    ) and all(patterns.matches(s, placeholder, quantifier_only=True)[0] for s in
              ("every red and blue record", "each of the 40 alpha mutants", "all nine controls")) and
           not patterns.matches("12 of the 40 alpha configurations", placeholder, quantifier_only=True)[0])
    vector(8, match_group(
        ["on 31/40 of them", "the 40 alpha mutants", "7,000,000 states", "the nine beta scenarios"],
        ["row T3-65 of the configuration", "2031-01-02", "part 4 names the kinds", "(its part 4); the X records"], 1
    ))

    def units(text):
        return [unit for scope in parsed(text).scopes for _, _, unit, _, _ in sentences(scope)]

    vector(9, units("**Gate (Q-06).** The check runs, e.g. on `ab`. Done.") ==
           ["**Gate (Q-06).**", "The check runs, e.g. on `ab`.", "Done."])
    vector(11, inline_counts("a <!--g:s-->ran on 12 rows<!--/g--> b") == (6, {"hand": 2, "generated": 4}) and
           inline_counts("a <!--g:s--> 7 <!--/g--> b") == (5, {"hand": 2, "marker": 2, "generated": 1}))

    doc = parsed("# T\n\n- a\n  b\n> c\n```\n| x |\n```\n| h |\n|---|\n| 1 |\n<!-- gen:begin t1 -->\n7\n"
                 "<!-- gen:end t1 -->")
    shape = [(b.kind, b.first, b.last) for b in doc.blocks]
    marker_strays = markdown_markers(doc)
    vector(13, shape == [
        ("heading", 1, 1), ("blank", 2, 2), ("list", 3, 4), ("paragraph", 5, 5),
        ("fence", 6, 8), ("header", 9, 9), ("separator", 10, 10), ("body", 11, 11),
        ("marker", 12, 12), ("paragraph", 13, 13), ("marker", 14, 14),
    ] and doc.blocks[3].depth == 1 and not marker_strays and 13 in doc.hidden and doc.regions[0].actual == ["7"])
    lines = split_lines("a b\r\nc\r\n")
    vector(14, lines == ["a b", "c"] and sum(len(WORD.findall(line)) for line in lines) == 3)

    def quotations(text):
        found = []
        for scope in parsed(text).scopes:
            scan_text = scope.quotation_text()
            for a, b in scan_quotations(scan_text).spans:
                found.append((scope.line_at(a), scope.line_at(b - 1), norm(scan_text[a + 1:scan_text.index("\u201d", a)])))
        return found

    broken = "\u201cA \u201cb\u201d c.\u201d [signed:DOC:1]"
    broken_scan = scan_quotations(broken)
    vector(15, quotations("\u201cA b.\u201d [signed:DOC:1] and \u201cc\u201d") == [(1, 1, "A b.")] and
           quotations("> \u201cA\n> b.\u201d [signed:DOC:1]") == [(1, 2, "A b.")] and
           quotations("| \u201cA b.\u201d [signed:DOC:1] | \u201cA b.\u201d |") == [(1, 1, "A b.")] and
           not broken_scan.spans and broken_scan.defects == [3, 5, 9] and
           broken_scan.pointers == [SIGNED.search(broken).span()] and
           quotations('\u201cA "b" c.\u201d [signed:DOC:1]') == [(1, 1, 'A "b" c.')])
    vector(16, match_group(
        ["took 7,304.5 s", "peak 12 MiB", "digest 0a1b2c3d4e5f", "ran 1:02:03 hours"],
        ["part 12 of it", "deadbeefcafe", "123456789012"], 2
    ))

    def form_results(text):
        doc = parsed(text)
        markdown_markers(doc)
        results = []
        for scope in doc.scopes:
            if scope.parts[0][1] in doc.hidden:
                continue
            spans = exempt_spans(scope, scan_quotations(scope.quotation_text()))
            for masked, ph, unit, _, _ in sentences(scope, spans):
                results.append((patterns.matches(masked, ph), unit_hash(unit)))
        return results

    sample = ("Ran on <!--g:a-->12<!--/g--> of the <!--g:b-->40<!--/g--> alpha records. "
              "Every <!--g:c-->x<!--/g--> record passed.")
    vector(17, [match for match, _ in form_results(sample)] == [(False, False, False), (True, False, False)])
    selectors = Selectors({}, {"records": VECTOR_RECORDS})
    values = {
        "count(kind=base,mode=sc)": 2, "count(kind=base,drain=true)": 1, "count()": 4, "distinct(scenario)": 3,
        "distinct(scenario, kind!=mutant|control)": 2, "max(states, kind=base)": 20, "uniform(mode, kind=base)": 2,
        "field(states, m1.s1.sc)": 7, "count(witnesses=FAIR)": 1, "count(acyclic=null)": 3, "count(mode=sc|sc_hb)": 4,
    }

    def raises(exception, fn, *args):
        try:
            fn(*args)
        except exception:
            return True
        return False

    _, _, sub = next(template_parts("{{ list(who, kind!=base) | codejoin }}"))
    selection, fmt = substitution(sub, selectors)
    vector(18, all(selectors.evaluate(selectors.parse(s)) == v for s, v in values.items()) and
           render_value(selectors.evaluate(selection), fmt) == "`c1`, `m1`" and
           all(raises(EvaluationError, selectors.evaluate, selectors.parse(s)) for s in
               ("uniform(kind)", "min(states, kind=none)", "field(states, zz.s1.sc)")) and
           all(raises(ParseError, substitution, s, selectors) for s in
               ("count(scenario)", "min(kind=base)", "count(states=abc)", "list(who) | nosuch")))

    fixture = Fixture(parent, "VEC-19")
    row = "| [m](m/README.md) | s | 2031-01-02\uff1a1,234 \u914d\u7f6e\uff0cx |"
    fixture.put(TEST_INDEX, TEST_HEADER + row + "\n")
    fixture.put_json("formal/m/source.lock", {"last_full_qualification": {"date": "2031-01-02",
                                                                         "configuration_count": 1234}}, True)
    expect_fixture(fixture)
    fixture.put_json("formal/m/source.lock", {"last_full_qualification": {"date": "2031-01-02",
                                                                         "configuration_count": 1235}}, True)
    expect_fixture(fixture, ("GEN-21", TEST_INDEX, 3, 3, None))
    cells = parsed(row).blocks[0].cells
    vector(19, len(cells) == 3 and cells[2].text == "2031-01-02\uff1a1,234 \u914d\u7f6e\uff0cx")

    fixture = Fixture(parent, "VEC-22")
    fixture.put(TEST_DOC, "Every  red record passed.\n")
    finding = expect_fixture(fixture, ("GEN-30", TEST_DOC, 1, 1, None))[0]
    vector(22, finding["unit"] == "bf9bba91af37577e")

    fixture = Fixture(parent, "VEC-23")
    sample = ('{\n  "assessment": "a \\u201cq.\\u201d [signed:DOC:1] b",\n  "last_full_qualification": {\n'
              '    "assessment": "a \\u201cq.\\u201d [signed:DOC:1] b",\n    "tier": "full"\n  },\n  "tier": "full"\n}\n')
    fixture.put(TEST_LOCK, sample)
    ref = FileRef(fixture.root / TEST_LOCK, TEST_LOCK)
    lock, source = read_lock(ref)
    aa = list(assessments(ref, lock, source))
    assess_words = WORD.findall(aa[0][0])
    assess_quotes = scan_quotations(aa[0][0]).spans
    quoted_words = sum(any(overlaps(m.span(), span) for span in assess_quotes) for m in WORD.finditer(aa[0][0]))
    raw_words = WORD.findall(sample)
    raw_assessment_words = WORD.findall(sample.splitlines()[1].split(": ", 1)[1])
    vector(23, quoted_words == 2 and len(assess_words) - quoted_words == 2 and
           len(raw_words) - len(raw_assessment_words) == 15 and aa == [("a \u201cq.\u201d [signed:DOC:1] b", 2), ("a \u201cq.\u201d [signed:DOC:1] b", 4)] and
           len(WORD.findall(sample)) == 19 and all(len(scan_quotations(text).spans) == 1 for text, _ in aa))

    sample = "See \u201cA b. C d.\u201d [signed:DOC:1]. Every red record passed."
    vector(26, form_results(sample) == [((False, False, False), "f985cbc35fabbb01"),
                                        ((True, False, False), unit_hash("Every red record passed."))] and
           [m for m, _ in form_results("See \u201cA b.\u201d [signed:DOC:1] every red record passed.")] ==
           [(True, False, False)] and
           [m for m, _ in form_results("every \u201cA b.\u201d [signed:DOC:1] record")] == [(True, False, False)] and
           [m for m, _ in form_results("every \u201cA b.\u201d [signed:DOC:1], record")] == [(False, False, False)] and
           len(form_results("The rule is \u201cA b. C d.\u201d [signed:DOC:1].")) == 1)

    fixture = Fixture(parent, "VEC-27")
    opening, closing = "> <!-- gen:begin t1 -->", "> <!-- gen:end t1 -->"
    sample = f"{opening}\n> 7\n{closing}\n"
    doc = parsed(sample)
    strays = markdown_markers(doc)
    fixture.put(TEST_DOC, sample)
    fixture.templates(test_template("{{ lock:configuration_count }}"))
    fixture.lock["configuration_count"] = 7
    fixture.lock["tier"] = "quick"
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    expect_fixture(fixture)
    fixture.put(TEST_DOC, sample.replace("> 7", ">7"))
    expect_fixture(fixture, ("GEN-12", TEST_DOC, 1, 3, "t1"))
    fixture.put(TEST_DOC, f"{opening}\n7\n{closing[2:]}\n")
    expect_fixture(fixture, [("GEN-12", TEST_DOC, 1, 3, "t1"), ("GEN-13", TEST_DOC, 3, 3, "t1")])
    fixture.put(TEST_DOC, sample)
    fixture.lock["assessment"] = "a\nb"
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    fixture.templates(test_template("{{ lock:assessment }}"))
    expect_fixture(fixture, None, "write")
    expect_fixture(fixture)
    vector(27, not strays and [(b.kind, b.depth) for b in doc.blocks] ==
           [("marker", 1), ("paragraph", 1), ("marker", 1)] and doc.regions[0].prefix == "> " and
           doc.regions[0].actual == ["> 7"] and len(WORD.findall(sample)) == 12 and
           sum(len(WORD.findall(doc.lines[b.first - 1])) for b in doc.blocks if b.kind == "marker") == 10 and
           sum(len(WORD.findall(txt)) for txt in doc.regions[0].actual) == 2 and
           (fixture.root / TEST_DOC).read_bytes() == f"{opening}\n> a\n> b\n{closing}\n".encode("utf-8") and
           parsed("- <!-- gen:begin t1 -->").blocks[0].kind == "list")
    sample = "x\u201d [signed:DOC:1] y"
    scope = parsed(sample).scopes[0]
    misses = ("a\u201d b", "a \u201cb c", sample)
    vector(28, all(not quotations(s) for s in misses) and
           [len(WORD.findall(s)) for s in misses] == [2, 3, 3] and
           exempt_spans(scope, scan_quotations(sample)) == [SIGNED.search(sample).span()])

    fixture = Fixture(parent, "VEC-30")
    sample = ("<!-- gen:begin a -->\nx\n<!-- gen:begin b -->\n7\n<!-- gen:end b -->\n"
              "<!-- gen:end a -->\np <!--g:c-->1<!--g:d-->2<!--/g--> q<!--/g-->\n")
    fixture.put(TEST_DOC, sample)
    fixture.lock.update(b=7, d=2)
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    fixture.templates(test_template(ident="a"), test_template("{{ lock:b }}", "b"),
                      test_template(ident="c"), test_template("{{ lock:d }}", "d", "figure"))
    findings = expect_fixture(fixture, [
        ("GEN-14", TEST_TEMPLATES, 5, 5, "a"), ("GEN-14", TEST_TEMPLATES, 21, 21, "c"),
        ("GEN-13", TEST_DOC, 1, 1, "a"), ("GEN-13", TEST_DOC, 6, 6, "a"),
        ("GEN-13", TEST_DOC, 7, 7, None), ("GEN-13", TEST_DOC, 7, 7, "c"),
    ])
    doc = parsed(sample)
    strays = markdown_markers(doc)
    shape = [(b.kind, b.first, b.last) for b in doc.blocks]
    all_words = len(WORD.findall(sample))
    marker_words = sum(len(WORD.findall(doc.lines[b.first - 1])) for b in doc.blocks if b.kind == "marker")
    generated_words = sum(len(WORD.findall(doc.lines[n - 1])) for r in doc.regions if not r.inline
                          for n in range(r.line + 1, r.end_line))
    vector(30, len(strays) == 4 and all("unpaired" in f["message"] for f in findings if f["rule"] == "GEN-13") and
           [(r.id, r.line, r.end_line, r.actual) for r in doc.regions] == [("b", 3, 5, ["7"]), ("d", 7, 7, "2")] and
           shape == [(k, n, n) for n, k in enumerate(
               ("marker", "paragraph", "marker", "paragraph", "marker", "marker", "paragraph"), 1)] and
           4 in doc.hidden and (all_words, marker_words, generated_words, all_words - marker_words - generated_words)
           == (21, 16, 1, 4))

    sample = "\u201cA \u201cb c.\u201d [signed:DOC:1] d\u201d e"
    scan = scan_quotations(sample)
    quoted_words = sum(overlaps(m.span(), scan.spans[0]) for m in WORD.finditer(sample))
    verify(quotations(sample) == [(1, 1, 'A "b c.')] and not scan.pointers and scan.defects == [3, 26] and
           (len(WORD.findall(sample)), quoted_words) == (6, 4), "VEC-31: recover to form a span")
    sample = "\u201cA b.\u201d x\n\u201cc d\ne [signed:DOC:1 f"
    scope = parsed(sample).scopes[0]
    scan = scan_quotations(scope.quotation_text())
    verify(not scan.spans and not scan.pointers and [scope.line_at(i) for i in scan.defects] == [1, 2, 3],
           "VEC-31: close, unmatched opener, and malformed token")

    fixture = Fixture(parent, "VEC-31")
    fixture.templates(test_template("{{ lock:chosen }}", "t", "figure"))
    for rendered, sample in (
        ("7", "a \u201cB <!--g:t-->7<!--/g--> c.\u201d [signed:DOC:1]"),
        ("\u201cB.\u201d [signed:DOC:1]", "<!--g:t-->\u201cB.\u201d [signed:DOC:1]<!--/g-->"),
    ):
        fixture.lock["chosen"] = rendered
        fixture.put_json(TEST_LOCK, fixture.lock, True)
        fixture.put(TEST_DOC, sample + "\n")
        findings = expect_fixture(fixture, ("GEN-13", TEST_DOC, 1, 1, "t"))
        doc = parsed(sample)
        markdown_markers(doc)
        scope = doc.scopes[0]
        scan = scan_quotations(scope.quotation_text())
        a, b, _ = scope.inline[0]
        verify(len(scan.spans) == len(scope.inline) == 1 and overlaps((a, b), scan.spans[0]) and
               exempt_spans(scope, scan) == [(min(a, scan.spans[0][0]), max(b, scan.spans[0][1]))] and
               findings[0]["message"] == "region overlaps a quotation", "VEC-31: overlap and placeholder union")
    vector(31, not broken_scan.spans and broken_scan.defects == [3, 5, 9] and
           broken_scan.pointers == [SIGNED.search(broken).span()])
    return 19


def interface_tests(parent):
    fixture = Fixture(parent, "interfaces")
    verify(not Patterns(fixture.cfg["patterns"]).matches("every , scenario", "\ue000")[0],
           "LEX-10: punctuation-only clause mark")
    fixture.cfg["evidence"]["templates"] = "missing.json"
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    status, findings, err = fixture.invoke()
    verify(status == 2 and not findings and "error:" in err, "ER-02: named missing evidence")
    fixture.cfg["evidence"]["templates"] = None
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    expect_fixture(fixture)
    status, findings, _ = fixture.invoke("check", "--strict")
    verify(status == 2 and not findings, "ER-02: strict null evidence")
    fixture.cfg["evidence"]["templates"] = TEST_TEMPLATES
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    fixture.templates(test_template("{{ count() }}"))
    fixture.put(TEST_DOC, "| A | <!--g:t1-->old<!--/g--> |\r\n")
    _, findings, err = fixture.invoke("check", "--diff")
    verify([f["rule"] for f in findings] == ["GEN-12"] and "-1\n+old\n" in err, "GEN-41: expected-to-actual diff")
    status, findings, _ = fixture.invoke("write")
    verify(status == 2 and not findings, "CLI-09: CR in write target")
    fixture.put(TEST_DOC, "| A | <!--g:t1-->old<!--/g--> |\n")
    expect_fixture(fixture, None, "write")
    expect_fixture(fixture)
    verify((fixture.root / TEST_DOC).read_bytes() == b"| A | <!--g:t1-->1<!--/g--> |\n", "inline table edit")
    fixture.templates(test_template("{{ lock:date }}\uff1a{{ count() }} \u914d\u7f6e, archived", "idx", "index"))
    fixture.put(TEST_DOC, "An entry was filed.\n")
    expect_fixture(fixture, None, "write")
    expect_fixture(fixture)
    verify((fixture.root / TEST_INDEX).read_bytes() ==
           (TEST_HEADER + TEST_ROW.replace(" |\n", ", archived |\n")).encode("utf-8"), "index cell edit")

    fixture.fake_modules()
    fixture.cfg["evidence"]["claims"] = "missing.json"
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    journal, summary, out = (str(fixture.root / name) for name in ("journal.jsonl", "summary.md", "out.json"))
    args = ("--journal", journal, "--summary", summary, "--out", out, "--strict")
    prefix = "\u914d\u7f6e\u6570\uff1a1\uff1bwall\uff1a2.5 s\uff1bworkers\uff1a4\uff1b\u6700\u5927 worker RSS\uff1a"
    try:
        for rss in ("unavailable", "12.5 KiB"):
            sample = "prefix " + prefix + rss + "\u3002 suffix\n"
            fixture.put("summary.md", sample)
            expect_fixture(fixture, None, "extract", *args)
            actual = read_json((fixture.root / "out.json").read_text(encoding="utf-8"))["run"]
            verify(actual == {"jobs": 4, "max_worker_rss_kib": None if rss == "unavailable" else 12.5,
                              "summary_sha256": sha(sample.encode("utf-8")), "wall_seconds": 2.5}, "ER-14: summary")
        original = (fixture.root / "out.json").read_bytes()
        for bad in ("no matching line", sample * 2, sample.replace("\uff1a1\uff1b", "\uff1a2\uff1b"),
                    sample.replace("2.5 s", ".. s")):
            fixture.put("summary.md", bad)
            status, findings, _ = fixture.invoke("extract", *args)
            verify(status == 2 and not findings and (fixture.root / "out.json").read_bytes() == original,
                   "ER-14: invalid summary must not write")
    finally:
        for name in list(sys.modules):
            if name.split(".")[0] in ("engine", "parallel_backend"):
                del sys.modules[name]


def round_three_tests(parent):
    fixture = Fixture(parent, "ER-19")
    fixture.lock["configuration_count"] = 2
    fixture.lock["outcome_summary"] = {"fail": 2, "pass": 0}
    fixture.lock["last_full_qualification"].update(configuration_count=2, outcome_summary={"fail": 2, "pass": 0})
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    fixture.put(TEST_INDEX, TEST_HEADER + TEST_ROW.replace("\uff1a1 ", "\uff1a2 "))
    fixture.cfg["evidence"]["extract"] = None
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    fixture.put(TEST_RESULTS, "\t".join(TSV) + "\n"
                "m1.s1.sc\t7\t9\t1\tdefect:1\ta\nm2.s1.sc\t7\t9\t1\tdefect:1\tb\n")
    fixture.put(TEST_SENSITIVITY, "m1.s1.sc\nm2.s1.sc\n")
    expect_fixture(fixture)
    for names in ("m1.s1.sc\nm1.s1.sc\nm2.s1.sc\n", "m2.s1.sc\nm1.s1.sc\n"):
        fixture.put(TEST_SENSITIVITY, names)
        findings = expect_fixture(fixture, ("GEN-10", TEST_LOCK, 1, 1, None))
        verify(findings[0]["message"].startswith("d:"), "ER-19: one finding for the sequence")
    print("self-test ER-19: PASS")

    fixture = Fixture(parent, "ER-20")
    fixture.templates(test_template())
    fixture.put(TEST_DOC, "<!-- gen:begin t1 -->\t \n1\n<!-- gen:end t1 -->\v\f\n")
    fixture.claims({"id": "PB-0001", "status": "active", "assertion": "<!--g:unknown-->",
                    "pointers": [{"kind": "run", "selector": "count()", "expect": 1}]})
    expect_fixture(fixture)
    fixture.put(TEST_DOC, "| <!--g:t1--> | <!--/g--> | <!--g:t1-->1<!--/g--> |\n")
    expect_fixture(fixture, [("GEN-13", TEST_DOC, 1, 1, None), ("GEN-13", TEST_DOC, 1, 1, "t1")])
    fixture.put(TEST_DOC, "A note.\n")
    fixture.templates(test_template(paths=[TEST_LOCK]))
    fixture.lock["assessment"] = ("<!-- gen:begin z -->\n<!--g:t1-->\u201cB.\u201d [signed:DOC:1]<!--/g-->\n"
                                  "<!-- gen:end z -->")
    fixture.lock["last_full_qualification"]["assessment"] = "<!--/g-->"
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    lock_expected = [("GEN-12", TEST_LOCK, 2, 2, "t1"), ("GEN-13", TEST_LOCK, 2, 2, "t1"),
                     ("GEN-13", TEST_LOCK, 2, 2, "t1"), ("GEN-13", TEST_LOCK, 8, 8, None)]
    findings = expect_fixture(fixture, lock_expected)
    verify({f["message"] for f in findings[1:3]} == {"region is in a lock assessment", "region overlaps a quotation"},
           "ER-20: one finding per clause, with the lock's key line")
    fixture.put(TEST_INDEX, TEST_HEADER + TEST_ROW + "Every record passed. <!--g:unknown-->7<!--/g-->\n")
    expect_fixture(fixture, [("GEN-13", TEST_INDEX, 4, 4, "unknown"), *lock_expected])
    print("self-test ER-20: PASS")

    fixture = Fixture(parent, "ER-21")
    fixture.templates(test_template("{{ count() | code }}", "f", "figure"),
                      test_template("{{ lock:configuration_count }}", "c", "count"))
    fixture.put(TEST_DOC, "Filed <!--g:f-->`1`<!--/g--> and <!--g:c-->1<!--/g-->.\n")
    expect_fixture(fixture)
    print("self-test ER-21: PASS")

    fixture = Fixture(parent, "ER-22")
    index = test_template(ident="idx", cls="index", target={"path": TEST_INDEX, "key": "ledger", "cell": 2})
    fixture.templates(index)
    no_hit = ("GEN-14", TEST_TEMPLATES, 5, 5, "idx")
    (fixture.root / TEST_INDEX).unlink()
    missing = [("GEN-20", TEST_INDEX, 1, 1, "idx"), no_hit]
    expect_fixture(fixture, missing)
    expect_fixture(fixture, missing, "write")
    for content, line in ((TEST_HEADER + "| ledger |\n| ledger |\n", 1), (TEST_HEADER + "| ledger |\n", 3)):
        fixture.put(TEST_INDEX, content)
        expected = ("GEN-20", TEST_INDEX, line, line, "idx")
        expect_fixture(fixture, expected)
        expect_fixture(fixture, expected, "write")
        verify((fixture.root / TEST_INDEX).read_bytes() == content.encode("utf-8"), "ER-22: refusing write")
    fixture.templates(index, test_template())
    fixture.put(TEST_DOC, "<!--g:t1-->old<!--/g-->\n")
    expect_fixture(fixture, [("GEN-20", TEST_INDEX, 3, 3, "idx"), ("GEN-12", TEST_DOC, 1, 1, "t1")], "write")
    verify((fixture.root / TEST_DOC).read_bytes() == b"<!--g:t1-->old<!--/g-->\n", "ER-22: no other file changed")
    fixture.templates(test_template(cls="figure", paths=[TEST_INDEX]))
    fixture.put(TEST_DOC, "<!-- gen:begin t1 -->\n<!--g:ignored-->\u201cB.\u201d [signed:DOC:1]<!--/g-->\n"
                "<!-- gen:end t1 -->\n")
    shape_defect = ("GEN-13", TEST_DOC, 1, 1, "t1")
    content_defect = ("GEN-12", TEST_DOC, 1, 3, "t1")
    expect_fixture(fixture, [("GEN-14", TEST_TEMPLATES, 5, 5, "t1"), shape_defect, shape_defect, content_defect])
    fixture.templates(test_template(cls="figure"))
    expect_fixture(fixture, [shape_defect, content_defect])
    print("self-test ER-22: PASS")

    fixture = Fixture(parent, "ER-23")
    valid = (fixture.root / TEST_EXTRACT).read_bytes().decode("utf-8")
    fixture.put(TEST_EXTRACT, json.dumps(read_json(valid), separators=(",", ":")))
    expect_fixture(fixture)
    expected = ("GEN-11", TEST_EXTRACT, 1, 1, None)
    for path in (("schema",), ("binding", "configuration_count"), ("constants", "anchors"),
                 ("run", "jobs"), ("run", "wall_seconds"), ("run", "max_worker_rss_kib")):
        data = read_json(valid)
        obj = data if len(path) == 1 else data[path[0]]
        obj[path[-1]] = True
        fixture.put_json(TEST_EXTRACT, data)
        findings = expect_fixture(fixture, expected)
        verify(findings[0]["message"].startswith("a:"), f"ER-23: reject a boolean at {path}")
    fixture.put(TEST_EXTRACT, "not JSON")
    expect_fixture(fixture, expected)
    data = read_json(valid)
    data["binding"].update(checker_digest="other", configuration_count=7)
    data["records"][0][6] += 1
    data["records"].append(VECTOR_RECORDS[1])
    fixture.put_json(TEST_EXTRACT, data)
    findings = expect_fixture(fixture, [expected] * 4)
    verify([f["message"][0] for f in findings] == list("bcde"), "ER-23: well-typed binding mismatches")
    data["run"]["jobs"] = True
    data["binding"]["journal_sha256"] = False
    fixture.put_json(TEST_EXTRACT, data)
    fixture.templates(test_template())
    fixture.claims({"id": "PB-0001", "status": "active", "assertion": "The entry is present.",
                    "pointers": [{"kind": "run", "selector": "count()", "expect": 1}]})
    fixture.put(TEST_DOC, "<!--g:t1-->1<!--/g-->\n")
    findings = expect_fixture(fixture, [("GEN-17", TEST_CLAIMS, 6, 6, "PB-0001"), expected,
                                        ("GEN-15", TEST_TEMPLATES, 5, 5, "t1")])
    verify(findings[1]["message"].startswith("a:") and all("needs an extract" in findings[i]["message"] for i in (0, 2)),
           "ER-23: malformed extract suppresses (b) to (e) and is absent from evaluation")
    print("self-test ER-23: PASS")

    fixture = Fixture(parent, "ER-24")
    # A block's quote depth must remain constant, although its prefix can vary.
    sample = "> Left \u201cB [signed:DOC:2]\n   >c.\u201d\n  > [signed:DOC:1] [signed:DOC:3]"
    doc = Document.read(FileRef(fixture.root / TEST_DOC, TEST_DOC), sample)
    scope = doc.scopes[0]
    txt = scope.quotation_text()
    quotes = scan_quotations(txt)
    verify(txt == "Left \u201cB [signed:DOC:2]\nc.\u201d\n[signed:DOC:1] [signed:DOC:3]" and
           [txt[a:b] for a, b in quotes.spans] == ["\u201cB [signed:DOC:2]\nc.\u201d\n[signed:DOC:1]"] and
           [txt[a:b] for a, b in quotes.pointers] == ["[signed:DOC:3]"] and not quotes.defects,
           "ER-24: span excludes later prefixes and inner token is quoted text")
    print("self-test ER-24: PASS")

    fixture = Fixture(parent, "ER-29")
    entry = test_template()
    fixture.put(TEST_DOC, "<!--g:t1-->1<!--/g-->\n")
    data = {"templates": [entry], "schema": 1}
    fixture.put(TEST_TEMPLATES, json.dumps(data, indent="\t", sort_keys=True).replace("\n", "\r\n") + "\r\n")
    expect_fixture(fixture)
    fixture.put(TEST_TEMPLATES, json.dumps(data, separators=(",", ":")))
    expect_fixture(fixture)
    entry["text"] = "{{ not-a-selector }}"
    fixture.put(TEST_TEMPLATES, json.dumps(data, separators=(",", ":")))
    expect_fixture(fixture, ("GEN-14", TEST_TEMPLATES, 1, 1, "t1"))
    print("self-test ER-29: PASS")
    return 7


def round_four_vectors(parent):
    fixture = Fixture(parent, "VEC-37")
    opening, closing = "<!-- gen:begin a -->", "<!-- gen:end a -->"
    sample = f"{opening}\nx\n```\n{closing}\n```\ny\n{closing}\n"
    fixture.lock["chosen"] = "x"
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    fixture.templates(test_template("{{ lock:chosen }}", "a"))
    fixture.put(TEST_DOC, sample)
    ref = FileRef(fixture.root / TEST_DOC, TEST_DOC)
    doc = Document.read(ref)
    strays = markdown_markers(doc)
    verify(not strays and [(b.kind, b.first, b.last, b.unterminated) for b in doc.blocks] ==
           [("marker", 1, 1, False), ("paragraph", 2, 2, False), ("fence", 3, 5, False),
            ("paragraph", 6, 6, False), ("marker", 7, 7, False)] and
           [(r.id, r.line, r.end_line, r.actual, r.fenced) for r in doc.regions] ==
           [("a", 1, 7, ["x", "```", closing, "```", "y"], True)], "VEC-37: fence hides the inner end marker")
    words = [len(WORD.findall(line)) for line in doc.lines]
    verify((sum(words), words[0] + words[6], words[1] + words[5], sum(words[2:5])) == (16, 8, 2, 6),
           "VEC-37: closed fence word counts")
    fenced = [("GEN-13", TEST_DOC, 1, 1, "a"), ("GEN-12", TEST_DOC, 1, 7, "a")]
    findings = expect_fixture(fixture, fenced)
    verify(findings[0]["message"] == "block region contains a fence", "VEC-37: clause (c) only")
    expect_fixture(fixture, fenced, "write")
    verify(ref.path.read_bytes() == sample.encode("utf-8"), "ER-36: write refuses an existing fence")

    fixture.put(TEST_DOC, f"{opening}\n```\n{closing}\n")
    doc = Document.read(ref)
    strays = markdown_markers(doc)
    words = [len(WORD.findall(line)) for line in doc.lines]
    verify([(b.kind, b.first, b.last, b.unterminated) for b in doc.blocks] ==
           [("marker", 1, 1, False), ("fence", 2, 3, True)] and not doc.regions and
           strays == [(1, "a", "unpaired begin marker")] and (sum(words), words[0], sum(words[1:])) == (9, 4, 5),
           "VEC-37: unterminated fence leaves no region")
    findings = expect_fixture(fixture, [("GEN-14", TEST_TEMPLATES, 5, 5, "a"), ("GEN-13", TEST_DOC, 1, 1, "a")])
    verify(findings[1]["message"] == "unpaired begin marker", "VEC-37: clause (a) only")

    safe_render = "p\n`` q\nq"
    sample = f"{opening}\n{safe_render}\n{closing}\n"
    fixture.put(TEST_DOC, sample)
    fixture.lock["chosen"] = "p\n> ~~~~\nq"
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    rejected = [("GEN-14", TEST_TEMPLATES, 5, 5, "a"), ("GEN-12", TEST_DOC, 1, 5, "a")]
    findings = expect_fixture(fixture, rejected, "write")
    verify(findings[0]["message"] == "block rendering contains a fence line" and
           ref.path.read_bytes() == sample.encode("utf-8"), "VEC-37: write refuses a rendering with a fence")
    fixture.lock["chosen"] = safe_render
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    expect_fixture(fixture)
    print("self-test VEC-37: PASS")

    fixture = Fixture(parent, "VEC-38")
    p, q = TEST_DOC, TEST_PACKAGE + "/Other.md"
    fixture.cfg["gated"].append({"path": q, "role": "narrative"})
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    fixture.lock["chosen"] = 7
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    fixture.templates(test_template("{{ lock:chosen }}", "f", "figure"),
                      test_template("{{ lock:chosen }}", "s"))
    cases = [
        (q, "a <!--g:f-->8<!--/g--> b", [("GEN-12", 1, 1, "f"), ("GEN-13", 1, 1, "f")], "outside template paths"),
        (q, "a <!--g:f-->7<!--/g--> b", [("GEN-13", 1, 1, "f")], "outside template paths"),
        (p, "<!-- gen:begin f -->\n8\n<!-- gen:end f -->",
         [("GEN-13", 1, 1, "f"), ("GEN-12", 1, 3, "f")], "form does not fit"),
        (p, "<!-- gen:begin f -->\n7\n<!-- gen:end f -->", [("GEN-13", 1, 1, "f")], "form does not fit"),
        (p, "> <!-- gen:begin s -->\n> 7\n<!-- gen:end s -->", [("GEN-13", 3, 3, "s")], "prefixes differ"),
        (p, "> <!-- gen:begin s -->\n7\n<!-- gen:end s -->",
         [("GEN-12", 1, 3, "s"), ("GEN-13", 3, 3, "s")], "prefixes differ"),
        (p, "a <!--g:zz-->8<!--/g--> b", [("GEN-13", 1, 1, "zz")], "unknown template id"),
    ]
    for path, content, expected, cause in cases:
        fixture.put(q if path == p else p, "A note.\n")
        fixture.put(path, content + "\n")
        status, findings, err = fixture.invoke()
        findings = [f for f in findings if f["message"] != "template has no region or target hit"]
        verify(status == 1 and all(f["path"] == path for f in findings) and
               [(f["rule"], f["line"], f["end_line"], f["id"]) for f in findings] == expected and
               all(cause in f["message"] for f in findings if f["rule"] == "GEN-13"), f"VEC-38: {cause}; {err}")
    print("self-test VEC-38: PASS")

    fixture = Fixture(parent, "VEC-40")
    sample = "a \u201cB\n> c.\u201d [signed:DOC:1] d\n  > e"
    scope, regions, strays = assessment_scope(sample, 2)
    txt = scope.quotation_text()
    quotes = scan_quotations(txt)
    verify(not regions and not strays and len(scope.parts) == 3 and len(quotes.spans) == 1 and
           not quotes.defects and not quotes.pointers and
           scope.text == "a \u201cB c.\u201d [signed:DOC:1] d e" and
           txt == "a \u201cB\nc.\u201d [signed:DOC:1] d\ne", "VEC-40: assessment scope and quotation text")
    a, b = quotes.spans[0]
    verify(norm(txt[a + 1:txt.index("\u201d", a, b)]) == "B c.", "VEC-40: quote content")
    words = defaultdict(list)
    for line, (offset, _, col, _) in zip(split_lines(sample), scope.parts):
        for m in WORD.finditer(line):
            span = offset + m.start() - col, offset + m.end() - col
            kind = "markup" if m.end() <= col else "quoted" if overlaps(span, (a, b)) else "hand"
            words[kind].append(m.group())
    verify(words == {"hand": ["a", "d", "e"], "quoted": ["\u201cB", "c.\u201d", "[signed:DOC:1]"], "markup": [">", ">"]}
           and sum(map(len, words.values())) == 8, "VEC-40: a prefix word is not part of a quote")
    fixture.lock["assessment"] = sample
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    expect_fixture(fixture)

    sample = "Every\n> red and blue big record passed."
    scope, _, _ = assessment_scope(sample, 2)
    units = list(sentences(scope))
    verify(len(units) == 1 and units[0][2:] == ("Every red and blue big record passed.", 2, 2) and
           Patterns(fixture.cfg["patterns"]).matches(units[0][0], units[0][1])[0],
           "VEC-40: quote prefix does not count in the scope window")
    fixture.lock["assessment"] = sample
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    finding = expect_fixture(fixture, ("GEN-30", TEST_LOCK, 2, 2, None))[0]
    verify(finding["unit"] == "c115a97d0fcb8682", "VEC-40: assessment unit hash")
    print("self-test VEC-40: PASS")
    return 3


def round_four_tests(parent):
    fixture = Fixture(parent, "ER-36")
    opening, closing = "<!-- gen:begin a -->", "<!-- gen:end a -->"
    two_fences = "```\n```\n~~~~\n~~~~"
    fixture.put(TEST_DOC, f"{opening}\n{two_fences}\n{closing}\n")
    unknown = ("GEN-13", TEST_DOC, 1, 1, "a")
    findings = expect_fixture(fixture, [unknown, unknown])
    verify({f["message"] for f in findings} == {"unknown template id", "block region contains a fence"},
           "ER-36: one fence finding, independent of unknown id")
    fixture.templates(test_template("{{ lock:chosen }}", "a"))
    fixture.lock["chosen"] = two_fences
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    fixture.put(TEST_DOC, (f"{opening}\n{two_fences}\n{closing}\n") * 2)
    expect_fixture(fixture, [("GEN-14", TEST_TEMPLATES, 5, 5, "a"), unknown, ("GEN-13", TEST_DOC, 7, 7, "a")])
    print("self-test ER-36: PASS")

    fixture = Fixture(parent, "ER-37")
    fixture.put(TEST_DOC, "<!--g:t1-->stale<!--/g-->\n")
    mismatch = ("GEN-12", TEST_DOC, 1, 1, "t1")
    template = ("GEN-14", TEST_TEMPLATES, 5, 5, "t1")
    requirement = ("GEN-15", TEST_TEMPLATES, 5, 5, "t1")
    quantifier = ("GEN-18", TEST_TEMPLATES, 5, 5, "t1")
    for entry, finding in [
        (test_template(require=False), template),
        (test_template(require=[{"selector": "not-a-selector", "equals": 1}]), template),
        (test_template(require=[{"selector": "run:jobs", "equals": 1}]), requirement),
        (test_template(require=[{"selector": "count()", "equals": 2}]), requirement),
        (test_template("literal"), template),
        (test_template("Literal {{ count() }}", cls="figure"), template),
        (test_template("{{ count() }} {{ count() }}", cls="count"), template),
        (test_template("\u201c{{ count() }}\u201d"), template),
        (test_template("Each {{ count() }} scenario"), quantifier),
        (test_template("{{ count() }}\nmore"), template),
    ]:
        fixture.templates(entry)
        expect_fixture(fixture, [finding, mismatch])
    for entry, finding in [
        (test_template(other_key="not allowed"), template),
        ({**test_template(), "class": "other"}, template),
        (test_template("{{ count(states=abc) }}"), template),
        (test_template("{{ count() | missing }}"), template),
        (test_template("{{ run:jobs }}"), requirement),
    ]:
        fixture.templates(entry)
        expect_fixture(fixture, finding)
    fixture.templates(test_template(), test_template())
    expect_fixture(fixture, ("GEN-14", TEST_TEMPLATES, 13, 13, "t1"))
    fixture.put(TEST_TEMPLATES, "not JSON")
    expect_fixture(fixture, [("GEN-14", TEST_TEMPLATES, 1, 1, None), ("GEN-13", TEST_DOC, 1, 1, "t1")])
    fixture.templates(test_template("{{ count() }}| extra"))
    fixture.put(TEST_DOC, "| <!--g:t1-->stale<!--/g--> |\n")
    expect_fixture(fixture, [template, mismatch])

    fixture.templates(test_template("{{ lock:date }}\uff1a{{ count() }} \u914d\u7f6e", "idx", "index"))
    fixture.put(TEST_DOC, "<!--g:idx-->stale<!--/g-->\n")
    expect_fixture(fixture, [("GEN-12", TEST_DOC, 1, 1, "idx"), ("GEN-13", TEST_DOC, 1, 1, "idx")])
    fixture.templates(test_template(paths=[TEST_LOCK]))
    fixture.put(TEST_DOC, "A note.\n")
    for value in ("stale", "1"):
        fixture.lock["assessment"] = f"  > <!--g:t1-->{value}<!--/g-->"
        fixture.put_json(TEST_LOCK, fixture.lock, True)
        expected = [("GEN-13", TEST_LOCK, 2, 2, "t1")]
        if value == "stale":
            expected.insert(0, ("GEN-12", TEST_LOCK, 2, 2, "t1"))
        expect_fixture(fixture, expected)
    print("self-test ER-37: PASS")

    fixture = Fixture(parent, "ER-39")
    sample = "Seven\r\n  > quick blue pale states ran.\r\n  > \r\n"
    fixture.lock["assessment"] = sample
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    finding = expect_fixture(fixture, ("GEN-31", TEST_LOCK, 2, 2, None))[0]
    verify(finding["unit"] == unit_hash("Seven quick blue pale states ran."),
           "ER-39: no prefix in the count window or unit's text")
    sample = ("  > 1. note\n    # T\n```\n| a | b |\n<!-- gen:begin z -->\n- words\n"
              "<!-- gen:end z -->\n```\n  > \n")
    scope, regions, strays = assessment_scope(sample, 2)
    verify(not scope.heading and not scope.table and not regions and not strays and len(scope.parts) == 8 and
           scope.text == "1. note # T ``` | a | b | <!-- gen:begin z --> - words <!-- gen:end z --> ```",
           "ER-39: assessment is one paragraph without Markdown classification")
    fixture.lock["assessment"] = sample
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    expect_fixture(fixture)
    fixture.lock["assessment"] = "> <!--g:t1-->\r\n > value<!--/g-->\r\n"
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    expect_fixture(fixture, [("GEN-13", TEST_LOCK, 2, 2, None), ("GEN-13", TEST_LOCK, 2, 2, "t1")])
    print("self-test ER-39: PASS")
    return 3


def round_five_vectors(parent):
    for sample, lines in (("", []), ("\n", [""]), ("\n\n", ["", ""]), ("\r\n", [""]),
                          ("a", ["a"]), ("a\n", ["a"]), ("a\n\n", ["a", ""])):
        verify(split_lines(sample) == lines, "VEC-42: physical lines")
    verify(not WORD.findall("") and not paragraph_scope("", 1).parts and
           Region("t", 1, 2, []).rendering("") == [""] and Region("t", 1, 2, []).rendering("a\n") == ["a", ""],
           "VEC-42: empty text versus output lines")
    print("self-test VEC-42: PASS")

    for sample in ('{"a": 1, "a": 1}', '{"a": {"b": 1, "b": 2}}', '{"a": 1, "\\u0061": 2}',
                   "[NaN]", "[Infinity]", "[-Infinity]"):
        try:
            read_json(sample)
        except ValueError:
            pass
        else:
            raise AssertionError(f"VEC-43: {sample!r} parsed")
    for sample, parsed in (
        ('[{"a": 1}, {"a": 1}]', [{"a": 1}, {"a": 1}]), ('{"a": 1, "A": 1}', {"a": 1, "A": 1}),
        ('{"a": {"a": 1}}', {"a": {"a": 1}}), ('["NaN", "-Infinity"]', ["NaN", "-Infinity"]),
    ):
        verify(json_equal(read_json(sample), parsed), "VEC-43: permitted JSON")
    value = read_json("[" + "1" * 4301 + "]")
    verify(type(value[0]) is int and value == [(10**4301 - 1) // 9] and value[0] % 1000000007 == 605878020,
           "VEC-43: exact unbounded integer")
    print("self-test VEC-43: PASS")

    for path, line in (("a\nb.md", "a\\nb.md:1: X m"), ("a\rb.md", "a\\rb.md:1: X m")):
        findings = Findings()
        findings.add("X", FileRef(Path(path), path), "m")
        txt, js = io.StringIO(), io.StringIO()
        with redirect_stdout(txt):
            findings.emit("text")
        with redirect_stdout(js):
            findings.emit("json")
        verify(len(line) == 14 and txt.getvalue() == line + "\n" and
               json_equal(read_json(js.getvalue()), expected_finding("X", path, "m")), "VEC-44: text and JSON paths")
    findings = Findings()
    # Raw LF sorts before a dot, whereas a backslash does not.
    for path in ("a.z", "a\nb"):
        findings.add("X", FileRef(Path(path), path), "m\rn\np\\q")
    txt = io.StringIO()
    with redirect_stdout(txt):
        findings.emit("text")
    verify(txt.getvalue() == "a\\nb:1: X m\\rn\\np\\q\na.z:1: X m\\rn\\np\\q\n",
           "ER-43: sort before escaping, and escape only CR and LF")
    print("self-test VEC-44: PASS")

    fixture = Fixture(parent, "VEC-45")
    cases = [
        ("| Every | record {{ count() }} |", "| Every | record 0 |", "| Every | record 1 |", True, False),
        ("Every | a | b record {{ count() }}", "Every | a | b record 0", "Every | a | b record 1", True, False),
        ("Every | a | b | record {{ count() }}", "Every | a | b | record 0", "Every | a | b | record 1", False, False),
        ("\u201cEvery record.\u201d [signed:DOC:1] {{ count() }}", "@ 0",
         "\u201cEvery record.\u201d [signed:DOC:1] 1", False, True),
        ("Every\n> record {{ count() }}", "Every record 0", "Every\n> record 1", True, False),
        ("A <!--g:z-->Every record.<!--/g--> {{ count() }}", "A @ 0",
         "A <!--g:z-->Every record.<!--/g--> 1", False, True),
        ("Every [signed:DOC:1], record {{ count() }}", "Every @, record 0",
         "Every [signed:DOC:1], record 1", False, True),
    ]
    patterns = Patterns(fixture.cfg["patterns"])
    for source, masked, rendering, scope_hit, forbidden in cases:
        text, ph = template_form_text(source, 5)
        bounds = list(sentence_bounds(text, False, ph))
        verify(text.replace(ph, "@") == masked and len(bounds) == 1 and
               patterns.matches(text, ph, quantifier_only=True)[0] == scope_hit, "VEC-45: masked paragraph")
        fixture.templates(test_template(source))
        fixture.put(TEST_DOC, f"<!-- gen:begin t1 -->\n{rendering}\n<!-- gen:end t1 -->\n")
        expected = []
        if forbidden:
            expected.append(expected_finding("GEN-14", TEST_TEMPLATES, "template text contains forbidden markup",
                                             5, ident="t1", cls="scope"))
        if scope_hit:
            expected.append(expected_finding("GEN-18", TEST_TEMPLATES, "template contains a quantifier scope statement",
                                             5, ident="t1", cls="scope"))
        expect_fixture(fixture, expected)
    print("self-test VEC-45: PASS")
    return 4


def review_fixtures(parent):
    fixture = Fixture(parent, "X01")
    fixture.templates(test_template())
    fixture.put(TEST_DOC, "<!--g:t1-->1<!--/g-->\n")
    expect_fixture(fixture)
    fixture.cfg["gated"][0]["path"] = "./" + TEST_DOC
    fixture.cfg["records"]["results"] = "./" + TEST_RESULTS
    fixture.cfg["index"]["path"] = "./" + TEST_INDEX
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    expect_fixture(fixture)
    fixture.templates(test_template(paths=["./" + TEST_DOC]))
    fixture.put(TEST_DOC, "<!--g:t1-->old<!--/g-->\n")
    expect_fixture(fixture, expected_finding("GEN-12", TEST_DOC, "region differs from rendering", ident="t1", cls="scope"))
    print("self-test X01: PASS")

    fixture = Fixture(parent, "ER-42")
    fixture.cfg["budget"]["package_max"] = (10**4301 - 1) // 9
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    expect_fixture(fixture)
    for name, repeats in (
        (TEST_TEMPLATES, '{"schema": 1, "templates": [], "templates": []}'),
        (TEST_EXTRACT, '{"schema": 1, "\\u0073chema": 1}'),
    ):
        original = (fixture.root / name).read_text(encoding="utf-8")
        fixture.put(name, repeats)
        if name == TEST_TEMPLATES:
            expected = expected_finding("GEN-14", TEST_TEMPLATES, "invalid template file")
        else:
            expected = expected_finding("GEN-11", TEST_EXTRACT, "a: extract does not have the GEN-08 structure")
        expect_fixture(fixture, expected)
        fixture.put(name, original)
        expect_fixture(fixture)
    for name, repeats in (
        (TEST_CLAIMS, '{"schema": 1, "prefix": "PB", "prefix": "PB", "claims": []}'),
        (CONFIG_PATH, '{"schema": 1, "schema": 1}'),
        (TEST_LOCK, '{"assessment": "note", "assessment": "note"}'),
    ):
        original = (fixture.root / name).read_text(encoding="utf-8")
        fixture.put(name, repeats)
        status, findings, err = fixture.invoke()
        verify(status == 2 and not findings and err.splitlines()[-1].startswith("[evidence-generate] error: "),
               "ER-42: duplicate members in an input that the tool does not own")
        fixture.put(name, original)
        expect_fixture(fixture)
    print("self-test ER-42: PASS")

    for directory in ("plain", "expected", "engine"):
        fixture = Fixture(parent / directory, "G02")
        fixture.fake_modules()
        journal = (fixture.root / "journal.jsonl").as_posix()
        out = (fixture.root / TEST_EXTRACT).as_posix()
        try:
            expect_fixture(fixture, None, "extract", "--journal", journal, "--out", out)
            data = read_json((fixture.root / TEST_EXTRACT).read_text(encoding="utf-8"))
            verify(data["binding"]["journal_sha256"] == sha((fixture.root / "journal.jsonl").read_bytes()),
                   "G02: extract is written even under a protected-looking ancestor")
        finally:
            clear_fake_modules()
    print("self-test G02: PASS")

    for statement in (None, "PLANNED = undefined_table\n", "raise SystemExit(7)\n"):
        fixture = Fixture(parent, "G04-" + ("twin" if statement is None else statement.split()[0]))
        fixture.fake_modules()
        if statement is not None:
            fixture.put(TEST_PACKAGE + "/model.py", statement)
        journal = (fixture.root / "journal.jsonl").as_posix()
        out = fixture.root / "out.json"
        try:
            status, findings, err = fixture.invoke("extract", "--journal", journal, "--out", out.as_posix())
            verify(not findings and status == (0 if statement is None else 2) and out.exists() == (statement is None) and
                   err == ("[evidence-generate] clean\n" if statement is None else
                           "[evidence-generate] error: cannot import the model and runner from the root\n"),
                   "G04: import failure is an input error with no traceback or output")
        finally:
            clear_fake_modules()
    print("self-test G04: PASS")
    return 4


def self_test():
    try:
        with tempfile.TemporaryDirectory() as tmp:
            parent = Path(tmp)
            pairs = rule_fixtures(parent)
            count = vector_tests(parent)
            interface_tests(parent)
            regressions = round_three_tests(parent)
            count += round_four_vectors(parent)
            regressions += round_four_tests(parent)
            count += round_five_vectors(parent)
            regressions += review_fixtures(parent)
    except (AssertionError, InputError) as exc:
        note(f"self-test FAIL: {exc}")
        return 1
    total = sum(pairs.values())
    print("self-test pairs per rule: " + ", ".join(f"{rule}={n}" for rule, n in pairs.items()))
    print(f"self-test: {count} vectors, {total} planted fixtures and {total} passing twins, {regressions} regression groups")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
