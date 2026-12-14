#!/usr/bin/env python3
"""Generate and check Phase 1 evidence without importing the model in the audit."""

import sys

sys.dont_write_bytecode = True
if hasattr(sys, "set_int_max_str_digits"):
    sys.set_int_max_str_digits(0)

import argparse
from collections import Counter, defaultdict
from contextlib import redirect_stderr, redirect_stdout
import copy
from dataclasses import dataclass, field
import difflib
import hashlib
import importlib
import io
import json
import math
import os
from pathlib import Path
import posixpath
import re
import stat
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
    path: object
    label: str

    def read(self, optional=False):
        try:
            with open(self.path, "rb") as source:
                raw = source.read()
        except OSError as exc:
            if optional and isinstance(exc, (FileNotFoundError, NotADirectoryError)):
                return None
            raise InputError(f"{self.label}: {exc.strerror or 'cannot read file'}") from None
        except ValueError:
            raise InputError(f"{self.label}: cannot open file") from None
        try:
            return raw, raw.decode("utf-8")
        except UnicodeError:
            raise InputError(f"{self.label}: not UTF-8") from None

    def require_file(self):
        try:
            mode = os.stat(self.path).st_mode
        except (OSError, ValueError):
            raise InputError(f"{self.label}: evidence file is missing or unreadable") from None
        if not stat.S_ISREG(mode):
            raise InputError(f"{self.label}: evidence file is not a regular file")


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
    return type(value) in (int, float)


def json_equal(a, b):
    if type(a) is not type(b):
        return False
    if isinstance(a, list):
        return len(a) == len(b) and all(json_equal(x, y) for x, y in zip(a, b))
    if isinstance(a, dict):
        return a.keys() == b.keys() and all(json_equal(a[k], b[k]) for k in a)
    return a == b


def repo_path(value):
    return normalized_path(value) is not None


def normalized_path(value):
    if not nonempty(value) or value.startswith("/"):
        return None
    path = posixpath.normpath(value)
    return None if path in (".", "..") or path.startswith("../") else path


def absolute_form(value):
    return tuple(part for part in os.path.abspath(value).split("/") if part)


def text_paths(config):
    return ({normalized_path(item["path"]) for item in config["gated"]} |
            {normalized_path(path) for path in config["exempt"]} |
            {normalized_path(config["index"]["path"])})


def evidence_values(key, value):
    return () if value is None else value if key == "excerpts" else (value,)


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
    need(repo_path(index["lock"].replace("{model}", "m")), "index.lock")

    switches = ("count_markup", "count_registry", "count_templates")
    # Older configurations can still carry package_max as metadata.
    budget_keys = ("status", "file_max", "net_basis", *switches)
    if isinstance(config["budget"], dict) and "package_max" in config["budget"]:
        need(natural(config["budget"]["package_max"]), "budget")
        budget_keys += ("package_max",)
    budget = obj(config, "budget", budget_keys)
    need(enum(budget["status"], ("proposed", "confirmed")) and
         isinstance(budget["file_max"], dict) and
         all(repo_path(k) and natural(v) for k, v in budget["file_max"].items()) and
         all(type(budget[k]) is bool for k in switches) and enum(budget["net_basis"], ("all", "budget")), "budget")
    gated = {normalized_path(entry["path"]) for entry in config["gated"]}
    exempt = {normalized_path(path) for path in config["exempt"]}
    file_max = {normalized_path(path) for path in budget["file_max"]}
    excerpts = [normalized_path(path) for path in evidence["excerpts"] or ()]
    need(len(exempt) == len(config["exempt"]), "exempt: duplicate path")
    need(len(file_max) == len(budget["file_max"]), "budget.file_max: duplicate path")
    need(not gated & exempt, "gated and exempt: shared path")
    need(len(set(excerpts)) == len(excerpts), "evidence.excerpts: duplicate path")
    entry_paths = [normalized_path(path) for key in EVIDENCE for path in evidence_values(key, evidence[key])]
    need(not set(entry_paths) & text_paths(config), "evidence and text: shared path")
    need(len(set(entry_paths)) == len(entry_paths), "evidence: shared path")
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
    def read(cls, ref, source=None, optional=False):
        data = ref.read(optional) if source is None else (source.encode("utf-8"), source)
        if data is None:
            return None
        raw, text = data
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
        self.root_form = absolute_form(args.root)
        self.root = Path("/").joinpath(*self.root_form)
        config = self.option_ref(args.config) if args.config is not None else self.repo_ref(CONFIG_PATH)
        self.config = self.json_input(config)
        validate_config(self.config)
        paths = text_paths(self.config)
        form = []
        for key in EVIDENCE:
            values = getattr(args, key)
            if values is None:
                for path in evidence_values(key, self.config["evidence"][key]):
                    form.append(self.root_form + tuple(normalized_path(path).split("/")))
                continue
            for value in evidence_values(key, values):
                if self.path_under_root(value) in paths:
                    raise InputError(f"--{key}: evidence option names a configured text file")
                form.append(absolute_form(value))
        if len(form) != len(set(form)):
            raise InputError("effective evidence entries share a path")
        self.records = {k: self.repo_ref(v) for k, v in self.config["records"].items()}
        self.findings = Findings()
        self.patterns = Patterns(self.config["patterns"])
        self.evidence = {}

    def path_under_root(self, value):
        form = absolute_form(value)
        n = len(self.root_form)
        if len(form) > n and form[:n] == self.root_form:
            return "/".join(form[n:])
        return None

    def option_ref(self, value):
        path = self.path_under_root(value)
        if path is not None:
            return self.repo_ref(path)
        return FileRef(value, value.replace("\\", "/"))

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
                ref.require_file()
            self.evidence[k] = refs if k == "excerpts" else refs[0]


def read_lock(ref, optional=False):
    data = ref.read(optional)
    if data is None:
        return None
    _, source = data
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
    result_names = [r.name for r in rows]
    record_counts, result_counts = Counter(names), Counter(result_names)
    results = {r.name: r for r in rows}
    tests = (
        (all(binding[k] == lfq[k] for k in DIGESTS), "b: extract digests differ from LFQ"),
        (binding["configuration_count"] == lfq["configuration_count"], "c: extract count differs from LFQ"),
        (names == result_names, "d: extract names differ from results"),
        (all((v[5], v[6], v[7]) == (results[v[0]].status, results[v[0]].states, results[v[0]].transitions)
             for v in records if record_counts[v[0]] == result_counts[v[0]] == 1),
         "e: extract outcome, states or transitions differ"),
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
            if isinstance(value, dict):
                raise EvaluationError("lock selector names an object")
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
    if not isinstance(raw, list):
        report("GEN-14", "require is not a list")
        return
    for req in raw:
        try:
            if not keys(req, ("selector", "equals")):
                raise ParseError("invalid require entry")
            selector = selectors.parse(req["selector"])
        except ParseError as exc:
            report("GEN-14", str(exc))
            continue
        try:
            if not json_equal(selectors.evaluate(selector), req["equals"]):
                raise EvaluationError("template requirement is false")
        except EvaluationError as exc:
            report("GEN-15", str(exc))


def template_rendering(selectors, entry, text, line, patterns, report):
    masked, ph = template_form_text(text, line)
    if any(patterns.matches(masked[a:b], ph, quantifier_only=True)[0]
           for a, b in sentence_bounds(masked, False, ph)):
        report("GEN-18", "template contains a quantifier scope statement")
    forbidden = any(x in text for x in ("\u201c", "\u201d", "[signed:", "<!--"))
    if forbidden:
        report("GEN-14", "template text contains forbidden markup")
    spans = []
    substitutions = []
    parsed = evaluated = True
    try:
        for start, end, source in template_parts(text):
            spans.append((start, end))
            try:
                selector, fmt = substitution(source, selectors)
            except ParseError as exc:
                report("GEN-14", str(exc))
                parsed = False
                continue
            try:
                rendered = render_value(selectors.evaluate(selector), fmt)
            except EvaluationError as exc:
                report("GEN-15", str(exc))
                evaluated = False
                continue
            substitutions.append((start, end, rendered))
    except ParseError as exc:
        report("GEN-14", str(exc))
        parsed = False
    if parsed and not forbidden:
        if not spans:
            report("GEN-14", "template has no substitution")
        elif entry.get("class") in ("count", "figure"):
            literal, _ = mask(text, spans, "")
            if len(spans) != 1 or WORD.search(literal):
                report("GEN-14", "figure and count templates need one substitution and no literal word")
    if not (parsed and evaluated):
        return parsed, None
    chunks = []
    pos = 0
    for start, end, rendered in substitutions:
        chunks.extend((text[pos:start], rendered))
        pos = end
    return parsed, "".join(chunks) + text[pos:]


def read_templates(ctx, selectors):
    ref = ctx.evidence["templates"]
    if ref is None:
        return []
    _, source = ref.read()
    try:
        value = read_json(source)
    except (ValueError, RecursionError):
        value = None
    if not isinstance(value, dict) or not isinstance(value.get("templates"), list):
        ctx.findings.add("GEN-14", ref, "invalid template file")
        return []
    file_valid = keys(value, ("schema", "templates")) and json_equal(value["schema"], 1)
    if not file_valid:
        ctx.findings.add("GEN-14", ref, "invalid template file")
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
        shape_valid = (isinstance(entry, dict) and required <= entry.keys() <= required | {"require"} and
                       valid_id and enum(cls, CLASSES) and is_str(entry["text"]))
        if not shape_valid:
            report("GEN-14", "invalid template entry" + (" and duplicate id" if duplicate else ""))
        elif duplicate:
            report("GEN-14", "duplicate template id")
        elif cls == "index" and template.target is None:
            report("GEN-14", "invalid index target")
            shape_valid = False
        elif cls != "index" and template.paths is None:
            report("GEN-14", "invalid template paths")
            shape_valid = False
        if not isinstance(entry, dict):
            continue
        check_requirements(selectors, entry.get("require", []), report)
        text = entry.get("text")
        if is_str(text):
            parsed, rendering = template_rendering(selectors, entry, text, line, ctx.patterns, report)
            if file_valid and shape_valid and id_counts[ident] == 1:
                template.parsed_text = parsed
                template.rendered = rendering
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
        status = entry.get("status")
        if not is_str(status) or status != "active":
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


def render_index_prefix(text, date, count):
    values = {"{date}": date, "{count}": f"{count:,}"}
    return re.sub(r"\{(?:date|count)\}", lambda match: values[match.group()], text)


def check_index(ctx, doc):
    index = ctx.config["index"]
    pattern = re.compile(r"\]\(([A-Za-z0-9_]+)" + re.escape(index["link_suffix"]) + r"\)")
    col = index["cell"]
    locks = {}
    for row in doc.blocks:
        if row.kind != "body":
            continue
        seen_models = set()
        row_failure = None
        for match in pattern.finditer(row.cells[0].text):
            model = match.group(1)
            if model in seen_models:
                continue
            seen_models.add(model)
            if model not in locks:
                ref = ctx.repo_ref(index["lock"].replace("{model}", model))
                lock_data = read_lock(ref, optional=True)
                locks[model] = lock_data[0] if lock_data is not None else None
            lock = locks[model]
            if lock is None:
                continue
            lfq = lock.get("last_full_qualification")
            if lfq is not None and (not isinstance(lfq, dict) or not is_str(lfq.get("date")) or
                                    not natural(lfq.get("configuration_count"))):
                raise InputError(f"invalid index LFQ for {model}")
            if col >= len(row.cells):
                message = f"index cell is missing for {model}"
            elif lfq is None:
                message = f"index lock has no LFQ for {model}"
            else:
                expected = render_index_prefix(index["prefix"], lfq["date"], lfq["configuration_count"])
                if row.cells[col].text.startswith(expected):
                    continue
                message = f"index cell does not start with the LFQ prefix for {model}"
            if row_failure is None:
                row_failure = message
        if row_failure is not None:
            ctx.findings.add("GEN-21", doc.ref, row_failure, row.first, classification="index")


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
        if item["role"] == "lock":
            lock_data = (lock, lock_text) if ref.label == ctx.records["lock"].label else read_lock(ref, optional=True)
            if lock_data is not None:
                check_lock_text(ctx, ref, *lock_data, known, diffs, region_paths)
            continue
        doc = Document.read(ref, preview.get(ref.label), optional=True)
        if doc is None:
            continue
        edit = Edits(doc)
        edits[ref.label] = edit
        check_markdown(ctx, doc, known, edit, diffs, region_paths, form_rules=True)

    index = ctx.repo_ref(ctx.config["index"]["path"])
    if index.label in edits:
        edit = edits[index.label]
        doc = edit.doc
    else:
        doc = Document.read(index, preview.get(index.label), optional=True)
        if doc is None:
            doc = Document.read(index, "")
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
    region_files = {path for paths in region_paths.values() for path in paths}
    targets = {normalized_path(item["path"]) for item in ctx.config["gated"]}
    targets = {path for path in targets & region_files if path.endswith(".md")}
    if any(t.target is not None for t in templates):
        targets.add(index.label)
    return edits, diffs, targets


def show_diffs(diffs):
    for path, line, ident, expected, actual in sorted(diffs):
        location = f"{path}:{line} ({ident})"
        for change in difflib.unified_diff(expected, actual, "expected " + location, "actual " + location, lineterm=""):
            print(change, file=sys.stderr)


def atomic_write(ref, content):
    destination = os.fspath(ref.path)
    parent = os.path.dirname(destination) or "."
    try:
        try:
            mode = stat.S_IMODE(os.stat(destination).st_mode)
        except FileNotFoundError:
            mode = 0o644
        if not stat.S_ISDIR(os.stat(parent).st_mode):
            raise NotADirectoryError("output parent is not a directory")
        # mkstemp normalizes its dir argument. Resolve the actual parent first
        # so symlink-plus-parent components are traversed as in the final rename.
        fd, tmp = tempfile.mkstemp(prefix="." + os.path.basename(destination) + ".", dir=os.path.realpath(parent))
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


def index_lock_path(pattern, path):
    def matches(model):
        return normalized_path(pattern.replace("{model}", model)) == path

    if matches("m"):
        return True
    if "{model}" not in pattern:
        return False
    # A surviving model spelling must be a substring of an ASCII model run.
    return any(matches(run[i:j]) for run in re.findall(r"[A-Za-z0-9_]+", path)
               for i in range(len(run)) for j in range(i + 1, len(run) + 1))


def protected_write_path(ctx, path):
    parts = path.split("/")
    evidence_root = ("formal", "evidence", normalized_path(ctx.config["package"]).split("/")[-1])
    return (parts[:2] == ["formal", "engine"] or
            tuple(parts[:3]) == evidence_root or "expected" in parts[:-1] or
            parts[-1] in ("sensitivity.txt", "source.lock") or path.endswith(".py") or
            any(ref.label == path for ref in ctx.records.values()) or
            any(item["role"] == "lock" and normalized_path(item["path"]) == path for item in ctx.config["gated"]) or
            index_lock_path(ctx.config["index"]["lock"], path))


def protect_write(ctx, ref):
    # A rename replaces the last directory entry, not the referent of
    # a file link. A linked parent, on the other hand, controls where it lands.
    path = ref.path.parent.resolve() / ref.path.name
    root = ctx.root.resolve()
    if not path.is_relative_to(root) or not ref.path.is_file():
        raise InputError(f"{ref.label}: generation target must be a regular file inside the root")
    if (protected_write_path(ctx, ref.label) or protected_write_path(ctx, path.relative_to(root).as_posix()) or
            any(path == record.path.resolve() for record in ctx.records.values()) or
            ref.label != normalized_path(ctx.config["index"]["path"]) and not ref.label.endswith(".md")):
        raise InputError(f"{ref.label}: protected generation target")


def write_regions(ctx, edits, targets):
    for label in sorted(targets):
        if protected_write_path(ctx, label):
            raise InputError(f"{label}: protected generation target")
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
    package = normalized_path(ctx.config["package"]).split("/")[-1]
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


def journal_name_parts(name):
    who, scenario, mode = name.split(".")
    if not all((who, scenario, mode)):
        raise ValueError
    return who, scenario, mode


def journal_record(runner, record, expected):
    name = record["name"]
    who, scenario, mode = journal_name_parts(name)
    semantic = record["semantic"]
    configuration = semantic["configuration"]
    cfg = configuration["cfg"]
    kind = "mutant" if cfg["mut"] else "control" if cfg["control"] else "base"
    if who != (cfg["mut"] or cfg["control"] or "base"):
        raise ValueError
    if (expected is None or sha(runner.canonical(semantic).encode("utf-8")) != expected.digest or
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
        if not math.isfinite(wall) or rss is not None and not math.isfinite(rss):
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
    path = Path(os.path.realpath(output.path))
    if os.path.islink(output.path) or path in {Path(os.path.realpath(ref.path)) for ref in inputs}:
        raise InputError(f"{output.label}: output would overwrite an input")
    root = ctx.root.resolve()
    parts = path.relative_to(root).parts if path.is_relative_to(root) else ()
    if (path.name in ("source.lock", "sensitivity.txt") or path.suffix in (".py", ".pyc") or
            parts[:2] == ("formal", "engine") or
            len(parts) > 3 and parts[0] == "formal" and parts[2] == "expected"):
        raise InputError(f"{output.label}: protected extract destination")
    if any(path == ctx.repo_ref(item["path"]).path.resolve() for item in ctx.config["gated"]) or (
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


def extract_constants(mutants, pins, model, journal, maximum):
    scenarios = set()
    for record in journal:
        cfg = record["semantic"]["configuration"]["cfg"]
        if not cfg["mut"] and not cfg["control"]:
            _, scenario, _ = journal_name_parts(record["name"])
            scenarios.add(scenario)
    return {
        "mutants": len(mutants.CATALOG),
        "controls": len(mutants.CONTROLS),
        "controls_declared_fail": sum(x["fail"] is True for x in mutants.CONTROLS.values()),
        "pins_count": len(pins.COUNTS),
        "pins_line": len(pins.LINES),
        "anchors": sum(model.PLANNED[a][0].count(" | ") for a in model.I1A_SOURCE_STEPS),
        "steps_i1a": len(model.I1A_SOURCE_STEPS),
        "steps_i1b": len(model.I1B_SOURCE_STEPS),
        "scenarios": len(scenarios),
        "max_states": maximum,
    }


def extract_mode(ctx):
    lock, _ = load_record_lock(ctx)
    lfq = lock["last_full_qualification"]
    rows = result_rows(ctx.records["results"])
    sensitivity_names(ctx.records["sensitivity"])
    ref = ctx.option_ref(ctx.args.journal)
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
                constants = extract_constants(mutants, pins, model, journal, maximum)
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
        excerpts = [absolute_form(value) for value in args.excerpts or ()]
        if len(excerpts) != len(set(excerpts)):
            raise InputError("duplicate --excerpts path")
        ctx = Context(args)
        if args.mode == "extract":
            return extract_mode(ctx)
        ctx.load_evidence()
        edits, diffs, targets = audit(ctx)
        if args.mode == "write":
            return write_regions(ctx, edits, targets)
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
        "budget": {"status": "proposed", "file_max": {}, "net_basis": "all",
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


class FixtureFailure(AssertionError):
    pass


class Fixture:
    runbook = None

    def __init__(self, parent, name, kind="regression", vector=None):
        self.root = parent / name
        self.kind = "vector" if vector is not None else kind
        self.vector = vector
        self.runs = 0
        self.run_name = self.fixture_name = name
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
        self.put(TEST_RESULTS, "\t".join(TSV) + f"\n{self.journal['name']}\t10\t12\t2\tpass\t{digest}\n")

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

    def check(self, condition, message):
        if not condition:
            name = self.run_name
            if self.kind == "rule":
                name += f" ({name.rsplit('-', 2)[0]})"
            raise FixtureFailure(f"{name}: {message}")

    def write_snapshot(self):
        return {path.relative_to(self.root).as_posix(): path.read_bytes()
                for path in self.root.rglob("*") if path.is_file()}

    def capture(self, mode="check", *args, written=None):
        self.runs += 1
        self.run_name = f"{self.fixture_name}-{self.runs}" if self.kind == "regression" else self.fixture_name
        self.runbook.record(self.kind, self.run_name, self.vector)
        stdout, stderr = io.StringIO(), io.StringIO()

        def output_bytes(path):
            try:
                return path.read_bytes()
            except (FileNotFoundError, NotADirectoryError):
                return None
            except IsADirectoryError:
                return "directory"

        try:
            if mode == "write":
                before = self.write_snapshot()
            elif mode == "extract":
                destination = Path(args[args.index("--out") + 1])
                before = output_bytes(destination)
            with redirect_stdout(stdout), redirect_stderr(stderr):
                status = main([mode, "--root", str(self.root), "--format", "json", *args])
            if mode == "write":
                expected = {**before, **(written or {})}
                after = self.write_snapshot()
                differences = [path for path in sorted(expected.keys() | after.keys())
                               if expected.get(path) != after.get(path)]
                self.check(not differences, f"write bytes differ for {differences}")
            elif mode == "extract":
                if self.kind == "regression" and status == 0:
                    self.check(written is not None, "missing expected extract bytes")
                if written is not None or status != 0:
                    after = output_bytes(destination)
                    self.check(after == (before if written is None else written),
                               "extract bytes differ from the stated result" if written is not None else
                               "a refused extract changed its destination")
        except FixtureFailure:
            raise
        except Exception as exc:
            self.check(False, str(exc))
        return status, stdout.getvalue().encode("utf-8"), stderr.getvalue()

    def regression_view(self, name):
        # Reuse the vector's already prepared tree, not its tag.
        other = copy.copy(self)
        other.kind, other.vector = "regression", None
        other.fixture_name = other.run_name = name
        other.runs = 0
        return other



def verify(condition, message):
    if not condition:
        raise AssertionError(message)


def expected_rows(expected):
    return [] if expected is None else [expected] if isinstance(expected, dict) else expected


def expected_stdout(expected):
    # ER-48 oracle. The fixture supplies the nine values and the row order.
    return "".join(json.dumps(row, sort_keys=True) + "\n" for row in expected_rows(expected)).encode("ascii")


def expected_extract(fixture, *, journal=None, summary=None, rss=None, records=None, scenarios=1):
    # Assert the byte layout from GEN-08 independently of extract_json.
    if journal is None:
        journal = fixture.root / "journal.jsonl"
    lfq = fixture.lock["last_full_qualification"]
    binding = {name: lfq[name] for name in ("checker_digest", "configuration_count", "expected_digest", "source_digest")}
    binding["journal_sha256"] = hashlib.sha256(journal.read_bytes()).hexdigest()
    constants = {"anchors": 2, "controls": 1, "controls_declared_fail": 1, "max_states": 90,
                 "mutants": 1, "pins_count": 2, "pins_line": 1, "scenarios": scenarios, "steps_i1a": 1, "steps_i1b": 1}
    run = {"jobs": None, "max_worker_rss_kib": None, "summary_sha256": None, "wall_seconds": None}
    if summary is not None:
        run.update(jobs=4, max_worker_rss_kib=rss, summary_sha256=hashlib.sha256(summary).hexdigest(), wall_seconds=2.5)
    fields = ["name", "kind", "who", "scenario", "mode", "outcome", "states", "transitions", "drain",
              "assert_coverage", "acyclic", "livelock_checked", "first", "witnesses"]
    members = {"schema": 1, "binding": binding, "constants": constants, "run": run, "fields": fields}
    head = "".join(f"  {json.dumps(key)}: {json.dumps(value, sort_keys=True)},\n" for key, value in members.items())
    rows = ",\n".join("    " + json.dumps(row) for row in (fixture.records if records is None else records))
    return ("{\n" + head + '  "records": [\n' + rows + ("\n" if rows else "") + "  ]\n}\n").encode("ascii")


def matches_stdout(actual_status, actual_stdout, expected_status, expected_bytes):
    return actual_status == expected_status and actual_stdout == expected_bytes


def expect_fixture(fixture, expected=None, mode="check", *args, written=None):
    rules = ", ".join(row["rule"] for row in expected_rows(expected)) or "clean"
    status, stdout, err = fixture.capture(mode, *args, written=written)
    wanted = expected_stdout(expected)
    fixture.check(matches_stdout(status, stdout, 1 if wanted else 0, wanted),
                  f"({rules}) status {status}, stdout {stdout!r}, expected {wanted!r}; {err.strip()}")
    return expected_rows(expected)


def expect_input_error(fixture, mode="check", args=(), message=None):
    status, stdout, err = fixture.capture(mode, *args)
    fixture.check(matches_stdout(status, stdout, 2, b"") and "[evidence-generate] error: " in err and
                  (message is None or message in err),
                  f"(CLI-04) wanted exit 2 and empty stdout, got {status}, {stdout!r}; {err}")


def expected_finding(rule, path, message, line=1, end=None, ident=None, cls="support", unit=None):
    return {"rule": rule, "path": path, "line": line, "end_line": line if end is None else end, "id": ident,
            "class": cls, "unit": unit, "message": message, "tool": "evidence-generate"}


def expected_region(line=1, end=None, ident="t1", cls="scope", path=TEST_DOC):
    return expected_finding("GEN-12", path, "region differs from rendering", line, end, ident, cls)


def expected_marker(message, line=1, ident="t1", cls="scope", path=TEST_DOC):
    return expected_finding("GEN-13", path, message, line, ident=ident, cls=cls)


def expected_template(message, line=5, ident="t1", cls="scope", rule="GEN-14"):
    return expected_finding(rule, TEST_TEMPLATES, message, line, ident=ident, cls=cls)


def expected_index(message, line=3, path=TEST_INDEX):
    return expected_finding("GEN-20", path, message, line, ident="idx", cls="index")


def change_json(fixture, name, mutation):
    value = read_json((fixture.root / name).read_text(encoding="utf-8"))
    mutation(value)
    fixture.put_json(name, value, canonical=name == TEST_LOCK)


# ER-48 inventory. Scope permits both forms, so it cannot fail the form clause.
# Form-rule scope details in GEN-33 and the titled notes are not alternatives.
INVENTORY = [
    ('GEN-10', 'clause: (a) number of data rows differs', 'GEN-10-1-defect', 'GEN-10-1-twin'),
    ('GEN-10', 'clause: (b) passing and failing row counts differ', 'GEN-10-2-defect', 'GEN-10-2-twin'),
    ('GEN-10', 'clause: (c) names are not strictly ascending', 'GEN-10-3-defect', 'GEN-10-3-twin'),
    ('GEN-10', 'clause: (d) sequence of sensitivity names differs', 'GEN-10-4-defect', 'GEN-10-4-twin'),
    ('GEN-10', 'clause: (e) top-level tier is full and fields differ', 'GEN-10-5-defect', 'GEN-10-5-twin'),
    ('GEN-10', 'or: top-level count', 'GEN-10-5-defect', 'GEN-10-5-twin'),
    ('GEN-10', 'or: top-level outcome summary', 'GEN-10-6-defect', 'GEN-10-6-twin'),
    ('GEN-10', 'or: one of the three digests', 'GEN-10-7-defect', 'GEN-10-7-twin'),
    ('GEN-10', 'place: checker_digest', 'GEN-10-7-defect', 'GEN-10-7-twin'),
    ('GEN-10', 'place: expected_digest', 'GEN-10-8-defect', 'GEN-10-8-twin'),
    ('GEN-10', 'place: source_digest', 'GEN-10-9-defect', 'GEN-10-9-twin'),
    ('GEN-11', 'clause: (a) extract is not valid by GEN-08', 'GEN-11-1-defect', 'GEN-11-1-twin'),
    ('GEN-11', 'or: does not parse as a JSON object', 'GEN-11-1-defect', 'GEN-11-1-twin'),
    ('GEN-11', 'or: schema is not 1', 'GEN-11-2-defect', 'GEN-11-2-twin'),
    ('GEN-11', 'or: top-level key set is not exact', 'GEN-11-3-defect', 'GEN-11-3-twin'),
    ('GEN-11', 'value: schema', 'GEN-11-18-defect', 'GEN-11-18-twin'),
    ('GEN-11', 'value: binding', 'GEN-11-19-defect', 'GEN-11-19-twin'),
    ('GEN-11', 'value: constants', 'GEN-11-20-defect', 'GEN-11-20-twin'),
    ('GEN-11', 'value: run', 'GEN-11-21-defect', 'GEN-11-21-twin'),
    ('GEN-11', 'value: fields', 'GEN-11-22-defect', 'GEN-11-22-twin'),
    ('GEN-11', 'value: records', 'GEN-11-23-defect', 'GEN-11-23-twin'),
    ('GEN-11', 'or: key set of binding differs', 'GEN-11-4-defect', 'GEN-11-4-twin'),
    ('GEN-11', 'or: key set of constants differs', 'GEN-11-5-defect', 'GEN-11-5-twin'),
    ('GEN-11', 'or: key set of run differs', 'GEN-11-6-defect', 'GEN-11-6-twin'),
    ('GEN-11', 'or: fields list differs', 'GEN-11-7-defect', 'GEN-11-7-twin'),
    ('GEN-11', 'or: a value has the wrong type', 'GEN-11-8-defect', 'GEN-11-8-twin'),
    ('GEN-11', 'clause: (b) one of its three digests differs from LFQ', 'GEN-11-11-defect', 'GEN-11-11-twin'),
    ('GEN-11', 'place: checker_digest', 'GEN-11-11-defect', 'GEN-11-11-twin'),
    ('GEN-11', 'place: expected_digest', 'GEN-11-16-defect', 'GEN-11-16-twin'),
    ('GEN-11', 'place: source_digest', 'GEN-11-17-defect', 'GEN-11-17-twin'),
    ('GEN-11', 'clause: (c) count differs from LFQ', 'GEN-11-9-defect', 'GEN-11-9-twin'),
    ('GEN-11', 'clause: (d) record names in order differ from results', 'GEN-11-10-defect', 'GEN-11-10-twin'),
    ('GEN-11', 'clause: (e) record differs from its row', 'GEN-11-12-defect', 'GEN-11-12-twin'),
    ('GEN-11', 'or: outcome differs', 'GEN-11-12-defect', 'GEN-11-12-twin'),
    ('GEN-11', 'value: pass', 'GEN-11-15-defect', 'GEN-11-15-twin'),
    ('GEN-11', 'value: fail', 'GEN-11-12-defect', 'GEN-11-12-twin'),
    ('GEN-11', 'or: states differs', 'GEN-11-13-defect', 'GEN-11-13-twin'),
    ('GEN-11', 'or: transitions differs', 'GEN-11-14-defect', 'GEN-11-14-twin'),
    ('GEN-12', 'whole: region content differs from its rendering', 'GEN-12-1-defect', 'GEN-12-1-twin'),
    ('GEN-13', 'clause: (a) defective marker', 'GEN-13-1-defect', 'GEN-13-1-twin'),
    ('GEN-13', 'clause: (b) block marker prefixes differ', 'GEN-13-2-defect', 'GEN-13-2-twin'),
    ('GEN-13', 'clause: (c) a block or inline region is defective', 'GEN-13-3-defect', 'GEN-13-3-twin'),
    ('GEN-13', 'place: block region', 'GEN-13-8-defect', 'GEN-13-8-twin'),
    ('GEN-13', 'place: inline region', 'GEN-13-3-defect', 'GEN-13-3-twin'),
    ('GEN-13', 'or: template id is not in the template file', 'GEN-13-3-defect', 'GEN-13-3-twin'),
    ('GEN-13', 'or: file is not in paths', 'GEN-13-4-defect', 'GEN-13-4-twin'),
    ('GEN-13', 'or: form does not fit the template class', 'GEN-13-5-defect', 'GEN-13-5-twin'),
    ('GEN-13', 'value: figure (inline only)', 'GEN-13-9-defect', 'GEN-13-9-twin'),
    ('GEN-13', 'value: count (inline only)', 'GEN-13-10-defect', 'GEN-13-10-twin'),
    ('GEN-13', 'value: index (no region)', 'GEN-13-5-defect', 'GEN-13-5-twin'),
    ('GEN-13', 'or: assessment string of a role-lock file', 'GEN-13-6-defect', 'GEN-13-6-twin'),
    ('GEN-13', 'or: a content line belongs to a fence block', 'GEN-13-8-defect', 'GEN-13-8-twin'),
    ('GEN-13', 'or: shares a character with a quotation span', 'GEN-13-7-defect', 'GEN-13-7-twin'),
    ('GEN-14', 'or: file does not parse', 'GEN-14-1-defect', 'GEN-14-1-twin'),
    ('GEN-14', 'or: entry has a wrong or unknown key or class', 'GEN-14-2-defect', 'GEN-14-2-twin'),
    ('GEN-14', 'or: wrong key', 'GEN-14-2-defect', 'GEN-14-2-twin'),
    ('GEN-14', 'or: wrong key value (text is not a string)', 'GEN-14-28-defect', 'GEN-14-28-twin'),
    ('GEN-14', 'or: unknown key', 'GEN-14-3-defect', 'GEN-14-3-twin'),
    ('GEN-14', 'or: wrong or unknown class', 'GEN-14-4-defect', 'GEN-14-4-twin'),
    ('GEN-14', 'or: duplicate id', 'GEN-14-5-defect', 'GEN-14-5-twin'),
    ('GEN-14', 'or: template with paths has no region in any file of its paths', 'GEN-14-6-defect', 'GEN-14-6-twin'),
    ('GEN-14', 'or: index template has no matching body row', 'GEN-14-7-defect', 'GEN-14-7-twin'),
    ('GEN-14', 'or: no substitution', 'GEN-14-8-defect', 'GEN-14-8-twin'),
    ('GEN-14', 'or: figure or count with a literal word or more than one substitution', 'GEN-14-9-defect', 'GEN-14-9-twin'),
    ('GEN-14', 'value: figure', 'GEN-14-9-defect', 'GEN-14-9-twin'),
    ('GEN-14', 'value: count', 'GEN-14-10-defect', 'GEN-14-10-twin'),
    ('GEN-14', 'or: a literal word', 'GEN-14-9-defect', 'GEN-14-9-twin'),
    ('GEN-14', 'or: more than one substitution', 'GEN-14-10-defect', 'GEN-14-10-twin'),
    ('GEN-14', 'or: a selector or require has a defect', 'GEN-14-11-defect', 'GEN-14-11-twin'),
    ('GEN-14', 'place: selector in text', 'GEN-14-11-defect', 'GEN-14-11-twin'),
    ('GEN-14', 'place: require', 'GEN-14-17-defect', 'GEN-14-17-twin'),
    ('GEN-14', 'or: does not parse', 'GEN-14-11-defect', 'GEN-14-11-twin'),
    ('GEN-14', 'or: has a value of the wrong type', 'GEN-14-12-defect', 'GEN-14-12-twin'),
    ('GEN-14', 'or: names an unknown field', 'GEN-14-13-defect', 'GEN-14-13-twin'),
    ('GEN-14', 'or: names an unknown function', 'GEN-14-14-defect', 'GEN-14-14-twin'),
    ('GEN-14', 'or: names an unknown format', 'GEN-14-15-defect', 'GEN-14-15-twin'),
    ('GEN-14', 'or: names an unknown lock path', 'GEN-14-16-defect', 'GEN-14-16-twin'),
    ('GEN-14', 'or: text contains a forbidden literal', 'GEN-14-18-defect', 'GEN-14-18-twin'),
    ('GEN-14', 'value: U+201C', 'GEN-14-18-defect', 'GEN-14-18-twin'),
    ('GEN-14', 'value: U+201D', 'GEN-14-19-defect', 'GEN-14-19-twin'),
    ('GEN-14', 'value: [signed:', 'GEN-14-20-defect', 'GEN-14-20-twin'),
    ('GEN-14', 'value: <!--', 'GEN-14-21-defect', 'GEN-14-21-twin'),
    ('GEN-14', 'or: rendering with a line break', 'GEN-14-22-defect', 'GEN-14-22-twin'),
    ('GEN-14', 'place: inline region', 'GEN-14-22-defect', 'GEN-14-22-twin'),
    ('GEN-14', 'place: cell', 'GEN-14-23-defect', 'GEN-14-23-twin'),
    ('GEN-14', 'or: rendering with an unescaped pipe', 'GEN-14-24-defect', 'GEN-14-24-twin'),
    ('GEN-14', 'place: table cell', 'GEN-14-24-defect', 'GEN-14-24-twin'),
    ('GEN-14', 'place: region inside a table cell', 'GEN-14-25-defect', 'GEN-14-25-twin'),
    ('GEN-14', 'or: block rendering with a fence line', 'GEN-14-26-defect', 'GEN-14-26-twin'),
    ('GEN-14', 'value: three or more backticks', 'GEN-14-27-defect', 'GEN-14-27-twin'),
    ('GEN-14', 'value: three or more tildes', 'GEN-14-26-defect', 'GEN-14-26-twin'),
    ('GEN-15', 'or: template selector has an evaluation error', 'GEN-15-1-defect', 'GEN-15-1-twin'),
    ('GEN-15', 'or: one of its require entries is false', 'GEN-15-2-defect', 'GEN-15-2-twin'),
    ('GEN-17', 'or: run pointer does not parse', 'GEN-17-1-defect', 'GEN-17-1-twin'),
    ('GEN-17', 'or: run pointer has an evaluation error', 'GEN-17-2-defect', 'GEN-17-2-twin'),
    ('GEN-17', 'or: run pointer does not equal its expect', 'GEN-17-3-defect', 'GEN-17-3-twin'),
    ('GEN-18', 'whole: template text has a quantifier-form sentence', 'GEN-18-1-defect', 'GEN-18-1-twin'),
    ('GEN-20', 'or: target is not resolved', 'GEN-20-1-defect', 'GEN-20-1-twin'),
    ('GEN-20', 'or: target cell text differs from rendering', 'GEN-20-2-defect', 'GEN-20-2-twin'),
    ('GEN-21', 'or: index cell does not start with its LFQ prefix', 'GEN-21-1-defect', 'GEN-21-1-twin'),
    ('GEN-21', 'or: lock has no LFQ', 'GEN-21-2-defect', 'GEN-21-2-twin'),
    ('GEN-21', 'or: row has no index cell (ER-62)', 'GEN-21-3-defect', 'GEN-21-3-twin'),
    ('GEN-30', 'or: either form of LEX-10 (quantifier form)', 'GEN-30-1-defect', 'GEN-30-1-twin'),
    ('GEN-30', 'or: either form of LEX-10 (N-of-M form)', 'GEN-30-2-defect', 'GEN-30-2-twin'),
    ('GEN-31', 'whole: hand-written sentence matches LEX-11', 'GEN-31-1-defect', 'GEN-31-1-twin'),
    ('GEN-32', 'whole: hand-written sentence matches LEX-12', 'GEN-32-1-defect', 'GEN-32-1-twin'),
    ('GEN-51', 'clause: failure of (a)', 'GEN-51-1-defect', 'GEN-51-1-twin'),
    ('GEN-51', 'clause: failure of (b)', 'GEN-51-2-defect', 'GEN-51-2-twin'),
    ('GEN-51', 'clause: failure of (c)', 'GEN-51-3-defect', 'GEN-51-3-twin'),
]


# ER-58: named non-vector runs that guard interactions, inputs and side effects.
REGRESSIONS = [
    ('interfaces-1', 'GEN-34 named evidence missing'),
    ('interfaces-2', 'GEN-34 non-strict null evidence'),
    ('interfaces-3', 'GEN-34 strict null evidence'),
    ('interfaces-4', 'GEN-41 expected-to-actual diff on CRLF input'),
    ('interfaces-5', 'CLI-09 CRLF target refused'),
    ('interfaces-6', 'GEN-40 generated inline table content'),
    ('interfaces-7', 'GEN-12 regenerated table checks clean'),
    ('interfaces-8', 'GEN-40 index cell spacing and replacement'),
    ('interfaces-9', 'GEN-20 regenerated index checks clean'),
    ('interfaces-10', 'ER-14 unavailable RSS and GEN-34 extract exception'),
    ('interfaces-11', 'ER-14 numeric RSS and GEN-34 extract exception'),
    ('interfaces-12', 'ER-14 no matching summary line'),
    ('interfaces-13', 'ER-14 two matching summary lines'),
    ('interfaces-14', 'ER-14 summary count disagrees'),
    ('interfaces-15', 'ER-14 malformed summary number'),
    ('ER-19-1', 'GEN-10(d) matching sensitivity sequence'),
    ('ER-19-2', 'GEN-10(d) duplicate name'),
    ('ER-19-3', 'GEN-10(d) reordered names'),
    ('ER-20-1', 'GEN-13 trailing separators and assertions do not count as markers'),
    ('ER-20-2', 'GEN-13 table-cell boundaries and later valid marker'),
    ('ER-20-3', 'GEN-13 and GEN-12 in both lock assessments'),
    ('ER-20-4', 'GEN-13 also scans the index while retaining lock findings'),
    ('ER-21-1', 'GEN-05 class does not restrict selector families'),
    ('ER-22-1', 'GEN-14 and GEN-20 absent index'),
    ('ER-22-2', 'GEN-40 refusal with absent index'),
    ('ER-22-3', 'GEN-20 duplicate index rows'),
    ('ER-22-4', 'GEN-40 refusal with duplicate index rows'),
    ('ER-22-5', 'GEN-20 target row has too few cells'),
    ('ER-22-6', 'GEN-40 refusal when target cell is missing'),
    ('ER-22-7', 'GEN-40 unresolved target prevents an otherwise eligible edit'),
    ('ER-22-8', 'GEN-14 no hit and GEN-13 path/form with GEN-12 mismatch'),
    ('ER-22-9', 'GEN-13 wrong form still counts as an in-path hit for GEN-14'),
    ('ER-23-1', 'GEN-11 accepts alternate serialization'),
    ('ER-23-2', 'GEN-11(a) boolean schema'),
    ('ER-23-3', 'GEN-11(a) boolean binding count'),
    ('ER-23-4', 'GEN-11(a) boolean constant'),
    ('ER-23-5', 'GEN-11(a) boolean jobs'),
    ('ER-23-6', 'GEN-11(a) boolean wall seconds'),
    ('ER-23-7', 'GEN-11(a) boolean peak RSS'),
    ('ER-23-8', 'GEN-11(a) invalid JSON file'),
    ('ER-23-9', 'GEN-11(a) JSON that is not an object'),
    ('ER-23-10', 'GEN-11(b) through (e) independent valid-structure failures'),
    ('ER-23-11', 'GEN-11(a) suppresses (b)-(e); malformed extract is unavailable to GEN-15 and GEN-17'),
    ('ER-29-1', 'GEN-14 ignores CRLF and tab indentation in JSON'),
    ('ER-29-2', 'GEN-14 ignores compact serialization'),
    ('ER-29-3', 'CLI-11 id line falls back to line one'),
    ('ER-36-write-1', 'GEN-40 refusal for fence in existing content'),
    ('ER-36-write-2', 'GEN-40 refusal for fence in proposed rendering'),
    ('ER-36-1', 'GEN-13 multiple fences count once, independently of unknown id'),
    ('ER-36-2', 'GEN-14 counts proposed fence lines once per template over several regions'),
    ('ER-37-1', 'GEN-12 still compares with malformed require list'),
    ('ER-37-2', 'GEN-12 still compares with invalid require selector'),
    ('ER-37-3', 'GEN-12 still compares when evaluating require fails'),
    ('ER-37-4', 'GEN-12 still compares with false require'),
    ('ER-37-5', 'GEN-12 still compares literal rendering without substitution'),
    ('ER-37-6', 'GEN-12 still compares with a figure literal'),
    ('ER-37-7', 'GEN-12 still compares with two count substitutions'),
    ('ER-37-8', 'GEN-12 still compares with forbidden markup'),
    ('ER-37-9', 'GEN-12 is independent of GEN-18'),
    ('ER-37-10', 'GEN-12 still compares multiline inline rendering'),
    ('ER-37-11', 'GEN-14 extra key prevents a GEN-12 comparison'),
    ('ER-37-12', 'GEN-14 unknown class prevents a GEN-12 comparison'),
    ('ER-37-13', 'GEN-14 invalid selector prevents a GEN-12 comparison'),
    ('ER-37-14', 'GEN-14 invalid format prevents a GEN-12 comparison'),
    ('ER-37-15', 'GEN-15 substitution error prevents a GEN-12 comparison'),
    ('ER-37-16', 'GEN-14 duplicate id prevents a GEN-12 comparison'),
    ('ER-37-17', 'GEN-14 invalid template file and GEN-13 unknown id, no GEN-12'),
    ('ER-37-18', 'GEN-12 compares an unescaped-pipe rendering'),
    ('ER-37-19', 'GEN-12 compares a region with an index template'),
    ('ER-37-20', 'GEN-12 and GEN-13 when lock region does not match'),
    ('ER-37-21', 'GEN-13 remains when lock region matches'),
    ('ER-39-1', 'LEX-11 count window across stripped assessment prefixes'),
    ('ER-39-2', 'LEX-03 no block interpretation in assessments'),
    ('ER-39-3', 'GEN-13 markers cannot pair across decoded lines'),
    ('ER-44-extra-1', 'GEN-18 masks an inline region in template text'),
    ('ER-44-extra-2', 'GEN-18 keeps punctuation after a signed placeholder'),
    ('X01-1', 'CLI-02 canonical configured path'),
    ('X01-2', 'CLI-02 dotted config references'),
    ('X01-3', 'CLI-03 canonical label for dotted reference'),
    ('ER-42-1', 'PLC-04 handles large config integer'),
    ('ER-42-2', 'GEN-14 rejects repeated template member'),
    ('ER-42-3', 'GEN-14 template repair control'),
    ('ER-42-4', 'GEN-11 rejects repeated decoded extract member'),
    ('ER-42-5', 'GEN-11 extract repair control'),
    ('ER-42-6', 'CLI-04 rejects duplicate claims member'),
    ('ER-42-7', 'CLI-04 claims repair control'),
    ('ER-42-8', 'CLI-04 rejects duplicate config member'),
    ('ER-42-9', 'CLI-04 config repair control'),
    ('ER-42-10', 'CLI-04 rejects duplicate lock member'),
    ('ER-42-11', 'CLI-04 lock repair control'),
    ('G02-plain-1', 'GEN-50 ordinary destination control'),
    ('G02-expected-1', 'GEN-50 expected ancestor outside root is permitted'),
    ('G02-engine-1', 'GEN-50 engine ancestor outside root is permitted'),
    ('G04-twin-1', 'GEN-50 module import control'),
    ('G04-PLANNED-1', 'ER-46 NameError during import is a CLI-04 error'),
    ('G04-raise-1', 'ER-46 SystemExit during import is a CLI-04 error'),
    ('ER-49-extra-1', 'ER-49 in-root parent component resolves index target'),
    ('ER-49-extra-2', 'GEN-20 and GEN-21 report that aliased target mismatch'),
    ('ER-49-extra-3', 'GEN-40 refuses off-index template with no write'),
    ('ER-49-extra-4', 'GEN-14 target with no path'),
    ('ER-49-extra-5', 'GEN-40 refuses index target with no path'),
    ('ER-49-extra-6', 'ER-49 normalized template paths preserve colon and backslash'),
    ('ER-49-extra-7', 'GEN-14 template path that leaves root is invalid'),
    ('ER-52-extra-1', 'GEN-18 clean control for unknown class'),
    ('ER-52-extra-2', 'GEN-18 survives unknown class'),
    ('ER-52-extra-3', 'GEN-18 clean control for missing key'),
    ('ER-52-extra-4', 'GEN-18 survives missing key'),
    ('ER-52-extra-5', 'GEN-15 clean control for independent substitutions and requirements'),
    ('ER-52-extra-6', 'GEN-15 evaluates valid substitutions and requirements alongside malformed ones'),
    ('ER-52-extra-7', 'GEN-18 clean control for malformed id'),
    ('ER-52-extra-8', 'GEN-18 survives malformed id'),
    ('ER-52-extra-9', 'GEN-18 clean control for invalid index target'),
    ('ER-52-extra-10', 'GEN-18 survives invalid index target'),
    ('ER-50-gated-False-False-1', 'GEN-40 and PLC-03 allow eligible stale gated target'),
    ('ER-50-gated-False-True-1', 'GEN-40 and PLC-03 refuse protected stale gated target'),
    ('ER-50-gated-True-False-1', 'GEN-40 and PLC-03 allow eligible current gated target'),
    ('ER-50-gated-True-True-1', 'GEN-40 and PLC-03 refuse protected current gated target'),
    ('ER-50-index-False-False-1', 'GEN-40 and PLC-03 allow eligible stale index target'),
    ('ER-50-index-False-True-1', 'GEN-40 and PLC-03 refuse protected stale index target'),
    ('ER-50-index-True-False-1', 'GEN-40 and PLC-03 allow eligible current index target'),
    ('ER-50-index-True-True-1', 'GEN-40 and PLC-03 refuse protected current index target'),
    ('GEN-51-missing-row-1', 'GEN-50 matched-row control'),
    ('GEN-51-missing-row-2', 'GEN-51(a,b) record name has no TSV row'),
    ('GEN-51-extra-record-1', 'GEN-50 without an extra record'),
    ('GEN-51-extra-record-2', 'GEN-51(a,b) extra unmatched record with failing canonicalizer'),
    ('GEN-51-missing-kind-1', 'GEN-50 kind metadata present'),
    ('GEN-51-missing-kind-2', 'GEN-51(b,c) missing kind prevents projection and scenario count'),
    ('ER-55-extra-1', 'CLI-13 directory where index should open is unreadable'),
    ('ER-55-extra-2', 'GEN-21 missing model lock through regular file'),
    ('ER-55-extra-3', 'GEN-21 directory at model lock path is unreadable'),
    ('ER-55-extra-4', 'GEN-34 check rejects excerpt directory even without opening it'),
    ('ER-55-extra-5', 'GEN-34 write rejects excerpt directory even without opening it'),
    ('P2-03-1', 'ER-56 unmatched closing brace in lock path'),
    ('P2-03-2', 'ER-56 matching doubled-brace lock and decoy'),
    ('P2-03-3', 'GEN-21 observes literal doubled-brace lock, not its valid decoy'),
    ('P2-04-1', 'ER-47 config canonical external control'),
    ('P2-04-2', 'ER-47 and CLI-04 config preserves invalid external slash'),
    ('P2-04-3', 'ER-47 config normalizes internal slash'),
    ('P2-04-4', 'ER-47 and CLI-04 config preserves invalid external dot'),
    ('P2-04-5', 'ER-47 config normalizes internal dot'),
    ('P2-04-6', 'ER-47 claims canonical external control'),
    ('P2-04-7', 'ER-47 and CLI-04 claims preserves invalid external slash'),
    ('P2-04-8', 'ER-47 claims normalizes internal slash'),
    ('P2-04-9', 'ER-47 and CLI-04 claims preserves invalid external dot'),
    ('P2-04-10', 'ER-47 claims normalizes internal dot'),
    ('P2-04-11', 'ER-47 templates canonical external control'),
    ('P2-04-12', 'ER-47 and CLI-04 templates preserves invalid external slash'),
    ('P2-04-13', 'ER-47 templates normalizes internal slash'),
    ('P2-04-14', 'ER-47 and CLI-04 templates preserves invalid external dot'),
    ('P2-04-15', 'ER-47 templates normalizes internal dot'),
    ('P2-04-16', 'ER-47 extract canonical external control'),
    ('P2-04-17', 'ER-47 and CLI-04 extract preserves invalid external slash'),
    ('P2-04-18', 'ER-47 extract normalizes internal slash'),
    ('P2-04-19', 'ER-47 and CLI-04 extract preserves invalid external dot'),
    ('P2-04-20', 'ER-47 extract normalizes internal dot'),
    ('P2-04-21', 'ER-47 excerpts canonical external control'),
    ('P2-04-22', 'ER-47 and CLI-04 excerpts preserves invalid external slash'),
    ('P2-04-23', 'ER-47 excerpts normalizes internal slash'),
    ('P2-04-24', 'ER-47 and CLI-04 excerpts preserves invalid external dot'),
    ('P2-04-25', 'ER-47 excerpts normalizes internal dot'),
    ('P2-04-26', 'ER-47 relative external config control'),
    ('P2-04-27', 'ER-47 and CLI-04 relative config preserves external slash'),
    ('P2-04-28', 'ER-47 and CLI-04 relative config preserves external dot'),
    ('P2-04-29', 'GEN-50 cannot create absent output by stripping external slash'),
    ('P2-04-30', 'GEN-50 cannot create absent output by stripping external dot'),
    ('P2-04-31', 'GEN-50 canonical external journal, summary and output'),
    ('P2-04-32', 'GEN-50 preserves external journal slash'),
    ('P2-04-33', 'GEN-50 preserves external journal dot'),
    ('P2-04-34', 'GEN-50 preserves external summary slash'),
    ('P2-04-35', 'GEN-50 preserves external summary dot'),
    ('P2-04-36', 'GEN-50 cannot rewrite existing output by stripping external slash'),
    ('P2-04-37', 'GEN-50 cannot rewrite existing output by stripping external dot'),
    ('P2-05-1', 'GEN-12 regular-file stale control'),
    ('P2-05-2', 'GEN-40 regular-file rewrite control'),
    ('P2-05-3', 'GEN-12 reads link while reporting lexical path'),
    ('P2-05-4', 'GEN-40 replaces same-directory file link without touching referent'),
    ('P2-05-5', 'GEN-12 check after replacing same-directory link'),
    ('P2-05-6', 'GEN-12 reads link to a file named with lock suffix'),
    ('P2-05-7', 'GEN-40 replaces link to another directory and preserves referent'),
    ('P2-05-8', 'GEN-12 check after replacing link to another directory'),
    ('P2-05-9', 'GEN-12 reads stale content through linked parent'),
    ('P2-05-10', 'GEN-40 and PLC-03 refuse rename into formal/engine through a linked parent'),
    ('P2-06-1', 'GEN-20 and GEN-21 detect stale ordinary text index'),
    ('P2-06-2', 'GEN-40 ordinary text index control'),
    ('P2-06-3', 'GEN-20 and GEN-21 clear after text index write'),
    ('P2-06-4', 'GEN-20 and GEN-21 detect stale lock-suffix index'),
    ('P2-06-5', 'GEN-40 permits lock-suffix index that is not a lock'),
    ('P2-06-6', 'GEN-20 and GEN-21 clear after lock-suffix index write'),
    ('P2-06-7', 'GEN-20 and GEN-21 detect stale protected source.lock index'),
    ('P2-06-8', 'PLC-03 refuses writes to actual source.lock path'),
    ('P2-07-mutant-1', 'GEN-50 valid mutant does not add a base scenario'),
    ('P2-07-mutant-2', 'GEN-51(b) only for one-part mutant name'),
    ('P2-07-mutant-3', 'GEN-51(b) only for two-part mutant name'),
    ('P2-07-control-1', 'GEN-50 valid control does not add a base scenario'),
    ('P2-07-control-2', 'GEN-51(b) only for a malformed control name'),
    ('P2-07-base-1', 'GEN-50 valid base record adds its scenario'),
    ('P2-07-base-2', 'GEN-51(b,c) for a malformed base name'),
    ('GEN-10-failing-count-1', 'GEN-10(b) quick top tier matching control'),
    ('GEN-10-failing-count-2', 'GEN-10(b) correct passing count, wrong failing count'),
    ('GEN-17-value-1', 'GEN-17 matching integer value'),
    ('GEN-17-value-2', 'GEN-17 same JSON type but wrong integer value'),
    ('GEN-51-stale-digest-1', 'GEN-50(b) authenticated journal control'),
    ('GEN-51-stale-digest-2', 'GEN-51(b) ordinary stale TSV digest without exception'),
    ('ER-60-status-1', 'GEN-17 ignores a boolean status'),
    ('ER-60-status-2', 'GEN-17 ignores an unrecognized string status'),
    ('ER-60-status-3', 'GEN-17 ignores a missing status'),
    ('ER-60-status-4', 'GEN-17 evaluates the same pointer with active status'),
    ('ER-61-extract-types-1', 'GEN-11(a) admits integer and float run numbers'),
    ('ER-61-extract-types-2', 'GEN-11(a) admits a numeric exponent in an unbounded number position'),
    ('ER-61-extract-types-3', 'GEN-11(a) rejects a float schema'),
    ('ER-61-extract-types-4', 'GEN-11(a) rejects an exponent-form schema'),
    ('ER-61-extract-types-5', 'GEN-11(a) rejects a string schema'),
    ('ER-61-extract-types-6', 'GEN-11(a) requires an integer binding count'),
    ('ER-61-extract-types-7', 'GEN-11(a) requires integer constants'),
    ('ER-61-extract-types-8', 'GEN-11(a) requires an integer job count'),
    ('ER-61-extract-types-9', 'GEN-11(a) requires integer states'),
    ('ER-61-extract-types-10', 'GEN-11(a) requires integer transitions'),
    ('ER-61-config-schema-1', 'CLI-04 rejects a float config schema'),
    ('ER-61-config-schema-2', 'CLI-04 rejects an exponent-form config schema'),
    ('ER-61-config-schema-3', 'CLI-04 rejects a boolean config schema'),
    ('ER-61-config-schema-4', 'CLI-04 rejects a string config schema'),
    ('ER-61-config-schema-5', 'CLI-04 accepts an integer config schema'),
    ('ER-61-template-schema-1', 'GEN-14 rejects a float template schema'),
    ('ER-61-template-schema-2', 'GEN-14 rejects an exponent-form template schema'),
    ('ER-61-template-schema-3', 'GEN-14 rejects a boolean template schema'),
    ('ER-61-template-schema-4', 'GEN-14 rejects a string template schema'),
    ('ER-61-template-schema-5', 'GEN-14 accepts an integer template schema'),
    ('ER-61-values-1', 'GEN-15/17 equal floats with different spellings, even with a wrong REG-01 expect type'),
    ('ER-61-values-2', 'GEN-15/17 integer does not match an equal-magnitude float selector'),
    ('ER-61-values-3', 'GEN-15/17 null record field equals null'),
    ('ER-61-values-4', 'ER-67 distinguishes unequal decimal values that parse as unequal floats'),
    ('ER-61-values-5', 'ER-67 equal decimal values with different signs of zero'),
    ('ER-62-pairing-1', 'GEN-11(e) ignores matches to a duplicated extract name'),
    ('ER-62-pairing-2', 'GEN-11(e) ignores matches to a duplicated results name'),
    ('ER-62-pairing-3', 'GEN-11(e) gives one finding for multiple unique mismatches beside a duplicate'),
    ('ER-62-index-1', 'GEN-21 empty cell meets an empty prefix with an LFQ'),
    ('ER-62-index-2', 'GEN-21 short row fails even without an LFQ'),
    ('ER-62-index-3', 'GEN-21 one finding for a short row with two qualifying locks'),
    ('ER-62-index-4', 'GEN-21 one finding for a present cell failing against two locks'),
    ('ER-62-index-5', 'GEN-21 tests a later lock even if the earlier one passed'),
    ('ER-68-record-lock-1', 'check leaves a gated record subject to GEN-12 despite its index lock path'),
    ('ER-68-record-lock-2', 'write refuses a gated record lock with a trailing cancelled model component'),
    ('ER-68-record-lock-3', 'write regenerates the same record when it has no lock path'),
    ('ER-71-effective-1', 'an excerpt option cannot give the configured templates file a second role'),
    ('ER-71-effective-2', 'replacing the configured templates entry frees its path for another role'),
]


class FixtureRuns:
    def __init__(self):
        self.named = {}
        self.vectors = Counter()

    def record(self, kind, name, vector):
        if kind == "vector":
            verify(type(vector) is int and name == f"VEC-{vector}", f"ER-58: invalid vector fixture {name}")
            self.vectors[vector] += 1
        else:
            verify(name not in self.named, f"ER-58: duplicate fixture name {name}")
            self.named[name] = kind

    def verify(self):
        rules = {name for _, _, defect, twin in INVENTORY for name in (defect, twin)}
        regressions = {name for name, guards in REGRESSIONS if guards}
        verify(len(regressions) == len(REGRESSIONS), "ER-58: empty or repeated regression entry")
        verify(not rules & regressions, f"ER-58: names in both lists: {sorted(rules & regressions)}")
        expected = rules | regressions
        verify(self.named.keys() == expected, f"ER-58: unlisted fixtures: {sorted(self.named.keys() - expected)}; "
               f"listed fixtures not run: {sorted(expected - self.named.keys())}")
        for name, kind in self.named.items():
            verify(kind == ("rule" if name in rules else "regression"), f"ER-58: wrong kind for {name}")


class RulePairs:
    def __init__(self, parent):
        self.parent = parent
        self.count = Counter()
        self.ran = {}

    def pair(self, rule, setup, defect, findings, mode="check"):
        self.count[rule] += 1
        label = f"{rule}-{self.count[rule]}"
        for failing in (False, True):
            fixture = Fixture(self.parent, label + ("-defect" if failing else "-twin"), kind="rule")
            setup(fixture)
            if failing:
                defect(fixture)
            args = ()
            if mode == "extract":
                args = ("--journal", (fixture.root / "journal.jsonl").as_posix(),
                        "--out", (fixture.root / "out.json").as_posix())
            expected = findings(fixture) if callable(findings) else findings
            try:
                written = expected_extract(fixture) if mode == "extract" and not failing else None
                expect_fixture(fixture, expected if failing else None, mode, *args, written=written)
                self.ran[fixture.root.name] = (rule, failing, {row["rule"] for row in expected_rows(expected)}
                                               if failing else set())
            finally:
                if mode == "extract":
                    clear_fake_modules()

    def verify_inventory(self, rules):
        rows = Counter()
        covered = set()
        alternatives = set()
        for rule, alternative, defect, twin in INVENTORY:
            alt = rule, alternative
            kind, sep, reason = alternative.partition(": ")
            verify(sep and reason and kind in {"clause", "or", "value", "end", "exempt", "place", "whole"} and
                   rule in rules and alt not in alternatives, f"ER-48 {rule}: invalid inventory alternative {alternative}")
            alternatives.add(alt)
            verify(defect != twin and defect in self.ran and twin in self.ran,
                   f"ER-48 {rule}: missing fixture or twin for {alternative}: {defect}, {twin}")
            verify(self.ran[defect][0:2] == (rule, True) and rule in self.ran[defect][2] and
                   self.ran[twin] == (rule, False, set()),
                   f"ER-48 {rule}: wrong fixture or twin for {alternative}: {defect}, {twin}")
            rows[rule] += 1
            covered.update((defect, twin))
        verify(set(rows) == rules, f"ER-48: rules missing from inventory: {sorted(rules - rows.keys())}")
        verify(covered == self.ran.keys(), f"ER-48: fixtures missing from inventory: {sorted(self.ran.keys() - covered)}")
        return dict(sorted(rows.items()))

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
        (two_rows, lambda f: tsv(f, True), "c: results names are not strictly ascending"),
        (quick, lambda f: f.put(TEST_SENSITIVITY, "m2.s5.sc\n"), "d: sensitivity names differ from failing results"),
    ]
    top_edits = [("configuration_count", 2), ("outcome_summary", {"fail": 1, "pass": 1})]
    top_edits += [(key, "other") for key in ("checker_digest", "expected_digest", "source_digest")]
    for key, wrong in top_edits:
        tests.append((skip_binding, lambda f, k=key, v=wrong: change_json(f, TEST_LOCK, lambda d: d.update({k: v})),
                      "e: full top-level lock fields differ from LFQ"))
    for clean, defective, message in tests:
        pairs.pair("GEN-10", clean, defective, expected_finding("GEN-10", TEST_LOCK, message))

    structural = "a: extract does not have the GEN-08 structure"
    pairs.pair("GEN-11", no_setup, lambda f: f.put(TEST_EXTRACT, "{"),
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
    variations.append((lambda d: d["binding"].update(checker_digest="other"), "b: extract digests differ from LFQ"))
    variations.extend((lambda d, i=i, v=v: d["records"][0].__setitem__(i, v),
                       "e: extract outcome, states or transitions differ") for i, v in ((5, "fail"), (6, 11), (7, 13)))
    for change, message in variations:
        pairs.pair("GEN-11", no_setup, lambda f, fn=change: change_json(f, TEST_EXTRACT, fn),
                   expected_finding("GEN-11", TEST_EXTRACT, message))

    def failed_row(f):
        def fail_outcomes(lock):
            for side in (lock, lock["last_full_qualification"]):
                side["outcome_summary"] = {"fail": 1, "pass": 0}

        path = f.root / TEST_RESULTS
        f.put(TEST_RESULTS, path.read_text(encoding="utf-8").replace("\tpass\t", "\tfailure\t"))
        f.put(TEST_SENSITIVITY, "base.s1.sc\n")
        change_json(f, TEST_LOCK, fail_outcomes)
        change_json(f, TEST_EXTRACT, lambda d: d["records"][0].__setitem__(5, "fail"))

    pairs.pair("GEN-11", failed_row, lambda f: change_json(f, TEST_EXTRACT, lambda d: d["records"][0].__setitem__(5, "pass")),
               expected_finding("GEN-11", TEST_EXTRACT, "e: extract outcome, states or transitions differ"))
    for key in ("expected_digest", "source_digest"):
        pairs.pair("GEN-11", no_setup, lambda f: change_json(f, TEST_EXTRACT, lambda d: d["binding"].update({key: "other"})),
                   expected_finding("GEN-11", TEST_EXTRACT, "b: extract digests differ from LFQ"))
    for key in ("schema", "binding", "constants", "run", "fields", "records"):
        pairs.pair("GEN-11", no_setup, lambda f: change_json(f, TEST_EXTRACT, lambda data: data.pop(key)),
                   expected_finding("GEN-11", TEST_EXTRACT, structural))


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

    pairs.pair("GEN-12", lambda f: marked(f, test_template(cls="figure")),
               lambda f: f.put(TEST_DOC, inline("4")), r_error(cls="figure"))

    def allowed_elsewhere(f):
        f.templates(test_template(paths=[TEST_INDEX]))
        f.put(TEST_INDEX, TEST_HEADER + TEST_ROW + inline("1"))

    def lock_reference(f):
        marked(f, test_template(paths=[TEST_DOC, TEST_LOCK]))

    marker_tests = [
        (marked, lambda f: f.put(TEST_DOC, inline("1") + "<!--g:t1-->\n"),
         m_error("unpaired inline begin marker", line=2)),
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

    def incomplete_json(f):
        valid = (f.root / TEST_TEMPLATES).read_text(encoding="utf-8")
        f.put(TEST_TEMPLATES, valid[:-2] + "\n")

    pairs.pair("GEN-14", no_setup, incomplete_json, t_error("invalid template file", cls="support", ident=None, line=1))
    for entry, cls in (({k: v for k, v in test_template().items() if k != "text"}, "scope"),
                       (test_template(extra_key=0), "scope"),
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
    for fence in ("~", "`"):
        pairs.pair("GEN-14", lambda f: marked(f, test_template("{{ count() }}\n" + fence * 2 + " x"),
                                            "1\n" + fence * 2 + " x", block),
                   lambda f: f.templates(test_template("{{ count() }}\n" + fence * 3 + " x")),
                   [t_error("block rendering contains a fence line"), r_error(end=4)])
    pairs.pair("GEN-14", marked, lambda f: f.templates(test_template(1)), t_error("invalid template entry"))

    pairs.pair("GEN-15", lambda f: marked(f, test_template("{{ min(states, kind=base) }}"), "10"),
               lambda f: f.templates(test_template("{{ min(states, kind=absent) }}")),
               expected_template("extreme of an empty selection", rule="GEN-15"))
    pairs.pair("GEN-15", lambda f: marked(f, test_template(require=[{"selector": "count()", "equals": 1}])),
               lambda f: f.templates(test_template(require=[{"selector": "count()", "equals": 9}])),
               expected_template("template requirement is false", rule="GEN-15"))
    def scope_twin(f):
        text = "Each 1 amber scenario."
        change_json(f, TEST_LOCK, lambda d: d.update(display=text))
        marked(f, test_template("{{ lock:display }}"), text)

    pairs.pair("GEN-18", scope_twin, lambda f: f.templates(test_template("Each {{ count() }} amber scenario.")),
               expected_finding("GEN-18", TEST_TEMPLATES, "template contains a quantifier scope statement", 5,
                                ident="t1", cls="scope"))
    pairs.pair("GEN-20", index_marked, lambda f: f.put(TEST_INDEX, TEST_HEADER + cell_row("1") * 2),
               i_error("index row target is not unique", 1))
    pairs.pair("GEN-20", index_marked, lambda f: f.put(TEST_INDEX, TEST_HEADER + cell_row("stale")),
               i_error("index cell differs from rendering"))


def text_rule_pairs(pairs):
    def claim(f, selector="count()", expect=1):
        f.claims({"id": "PB-0001", "status": "active", "assertion": "A ledger entry exists.",
                  "pointers": [{"kind": "run", "selector": selector, "expect": expect}]})

    for selector, expect, good_selector, good_expect, message in [
        ("count(", 1, "count()", 1, "invalid selector"),
        ("field(states,missing.s1.sc)", 10, "field(states,base.s1.sc)", 10, "record is missing"),
        ("count()", True, "count()", 1, "run pointer differs from its expectation"),
    ]:
        pairs.pair("GEN-17", lambda f: claim(f, good_selector, good_expect), lambda f: claim(f, selector, expect),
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

    def empty_index(f):
        f.cfg["index"]["prefix"] = ""
        f.put_json(CONFIG_PATH, f.cfg)
        f.put(TEST_INDEX, TEST_HEADER + "| [PB](parallel_backend/README.md) | ready | |\n")

    pairs.pair("GEN-21", empty_index,
               lambda f: f.put(TEST_INDEX, TEST_HEADER + "| [PB](parallel_backend/README.md) | ready |\n"),
               expected_finding("GEN-21", TEST_INDEX, "index cell is missing for parallel_backend", 3, cls="index"))

    def ratio_word(f):
        f.cfg["patterns"]["number_words"]["1/2"] = 1
        f.put_json(CONFIG_PATH, f.cfg)
        f.put(TEST_DOC, "A 1:2 ratio.\n")

    for rule, cls, near, bad, unit, end in [
        ("GEN-30", "scope", "Each blue page\nwas sent.", "Each blue scenario\nwas sent.",
         "1ce4e44137b72f65", 2),
        ("GEN-30", "scope", "Two of the six brisk pale wide new pages passed.",
         "Two of the six brisk pale wide new records passed.", "04481e03baacc6ea", 1),
        ("GEN-32", "figure", "# Measured 6.5 ticks", "# Measured 6.5 seconds", "095ef6783e46f0ff", 1),
    ]:
        pairs.pair(rule, lambda f: f.put(TEST_DOC, near + "\n"), lambda f: f.put(TEST_DOC, bad + "\n"),
                   expected_finding(rule, TEST_DOC, f"hand-written {cls} statement", end=end, cls=cls, unit=unit))
    pairs.pair("GEN-31", ratio_word, lambda f: f.put(TEST_DOC, "A 1/2 ratio.\n"),
               expected_finding("GEN-31", TEST_DOC, "hand-written count statement", cls="count", unit="172ec05bb7b4e124"))


def extract_rule_pairs(pairs):
    def duplicate_row(f):
        record = json.dumps(f.journal) + "\n"
        f.put("journal.jsonl", record * 2)

    def bad_runner(f):
        path = "formal/engine/runner.py"
        good = (f.root / path).read_text(encoding="utf-8")
        f.put(path, good.replace("return json.dumps(value,", "return missing_helper(value,"))

    def raising_attribute(f):
        f.put(TEST_PACKAGE + "/model.py", "def __getattr__(name):\n    raise SystemExit(7)\n")

    for defect, message in [
        (duplicate_row, "a: journal names do not match results exactly once each"),
        (bad_runner, "b: journal record failed authentication or projection"),
        (raising_attribute, "c: cannot compute model constants"),
    ]:
        pairs.pair("GEN-51", Fixture.fake_modules, defect,
                   expected_finding("GEN-51", "journal.jsonl", message), "extract")


def rule_fixtures(parent):
    pairs = RulePairs(parent)
    check_record_pairs(pairs)
    template_rule_pairs(pairs)
    text_rule_pairs(pairs)
    extract_rule_pairs(pairs)
    return pairs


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

    fixture = Fixture(parent, "VEC-19", vector=19)
    row = "| [m](m/README.md) | s | 2031-01-02\uff1a1,234 \u914d\u7f6e\uff0cx |"
    fixture.put(TEST_INDEX, TEST_HEADER + row + "\n")
    fixture.put_json("formal/m/source.lock", {"last_full_qualification": {"date": "2031-01-02",
                                                                         "configuration_count": 1234}}, True)
    expect_fixture(fixture)
    fixture.put_json("formal/m/source.lock", {"last_full_qualification": {"date": "2031-01-02",
                                                                         "configuration_count": 1235}}, True)
    expect_fixture(fixture, expected_finding("GEN-21", TEST_INDEX, "index cell does not start with the LFQ prefix for m",
                                             3, cls="index"))
    cells = parsed(row).blocks[0].cells
    vector(19, len(cells) == 3 and cells[2].text == "2031-01-02\uff1a1,234 \u914d\u7f6e\uff0cx")

    fixture = Fixture(parent, "VEC-22", vector=22)
    fixture.put(TEST_DOC, "Every  red record passed.\n")
    expect_fixture(fixture, expected_finding("GEN-30", TEST_DOC, "hand-written scope statement",
                                             cls="scope", unit="bf9bba91af37577e"))
    vector(22, True)

    fixture = Fixture(parent, "VEC-23", vector=23)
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
                                        ((True, False, False), "bf9bba91af37577e")] and
           [m for m, _ in form_results("See \u201cA b.\u201d [signed:DOC:1] every red record passed.")] ==
           [(True, False, False)] and
           [m for m, _ in form_results("every \u201cA b.\u201d [signed:DOC:1] record")] == [(True, False, False)] and
           [m for m, _ in form_results("every \u201cA b.\u201d [signed:DOC:1], record")] == [(False, False, False)] and
           len(form_results("The rule is \u201cA b. C d.\u201d [signed:DOC:1].")) == 1)

    fixture = Fixture(parent, "VEC-27", vector=27)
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
    expect_fixture(fixture, expected_region(end=3))
    fixture.put(TEST_DOC, f"{opening}\n7\n{closing[2:]}\n")
    expect_fixture(fixture, [expected_region(end=3), expected_marker("block marker prefixes differ", 3)])
    fixture.put(TEST_DOC, sample)
    fixture.lock["assessment"] = "a\nb"
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    fixture.templates(test_template("{{ lock:assessment }}"))
    expect_fixture(fixture, None, "write", written={TEST_DOC: f"{opening}\n> a\n> b\n{closing}\n".encode("utf-8")})
    expect_fixture(fixture)
    vector(27, not strays and [(b.kind, b.depth) for b in doc.blocks] ==
           [("marker", 1), ("paragraph", 1), ("marker", 1)] and doc.regions[0].prefix == "> " and
           doc.regions[0].actual == ["> 7"] and len(WORD.findall(sample)) == 12 and
           sum(len(WORD.findall(doc.lines[b.first - 1])) for b in doc.blocks if b.kind == "marker") == 10 and
           sum(len(WORD.findall(txt)) for txt in doc.regions[0].actual) == 2 and
           parsed("- <!-- gen:begin t1 -->").blocks[0].kind == "list")
    sample = "x\u201d [signed:DOC:1] y"
    scope = parsed(sample).scopes[0]
    misses = ("a\u201d b", "a \u201cb c", sample)
    vector(28, all(not quotations(s) for s in misses) and
           [len(WORD.findall(s)) for s in misses] == [2, 3, 3] and
           exempt_spans(scope, scan_quotations(sample)) == [SIGNED.search(sample).span()])

    fixture = Fixture(parent, "VEC-30", vector=30)
    sample = ("<!-- gen:begin a -->\nx\n<!-- gen:begin b -->\n7\n<!-- gen:end b -->\n"
              "<!-- gen:end a -->\np <!--g:c-->1<!--g:d-->2<!--/g--> q<!--/g-->\n")
    fixture.put(TEST_DOC, sample)
    fixture.lock.update(b=7, d=2)
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    fixture.templates(test_template(ident="a"), test_template("{{ lock:b }}", "b"),
                      test_template(ident="c"), test_template("{{ lock:d }}", "d", "figure"))
    findings = expect_fixture(fixture, [
        expected_template("template has no region or target hit", 5, "a"),
        expected_template("template has no region or target hit", 21, "c"),
        expected_marker("unpaired begin marker", 1, "a"), expected_marker("unpaired end marker", 6, "a"),
        expected_marker("unpaired inline end marker", 7, None, "support"),
        expected_marker("unpaired inline begin marker", 7, "c"),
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

    fixture = Fixture(parent, "VEC-31", vector=31)
    fixture.templates(test_template("{{ lock:chosen }}", "t", "figure"))
    for rendered, sample in (
        ("7", "a \u201cB <!--g:t-->7<!--/g--> c.\u201d [signed:DOC:1]"),
        ("\u201cB.\u201d [signed:DOC:1]", "<!--g:t-->\u201cB.\u201d [signed:DOC:1]<!--/g-->"),
    ):
        fixture.lock["chosen"] = rendered
        fixture.put_json(TEST_LOCK, fixture.lock, True)
        fixture.put(TEST_DOC, sample + "\n")
        findings = expect_fixture(fixture, expected_marker("region overlaps a quotation", ident="t", cls="figure"))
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
    expect_input_error(fixture, message="missing.json")
    fixture.cfg["evidence"]["templates"] = None
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    expect_fixture(fixture)
    expect_input_error(fixture, args=("--strict",), message="null evidence entry")
    fixture.cfg["evidence"]["templates"] = TEST_TEMPLATES
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    fixture.templates(test_template("{{ count() }}"))
    fixture.put(TEST_DOC, "| A | <!--g:t1-->old<!--/g--> |\r\n")
    status, stdout, err = fixture.capture("check", "--diff")
    fixture.check(matches_stdout(status, stdout, 1, expected_stdout(expected_region())) and "-1\n+old\n" in err,
                  "GEN-41 expected-to-actual diff")
    expect_input_error(fixture, "write", message="CR in generation target")
    fixture.put(TEST_DOC, "| A | <!--g:t1-->old<!--/g--> |\n")
    expect_fixture(fixture, None, "write", written={TEST_DOC: b"| A | <!--g:t1-->1<!--/g--> |\n"})
    expect_fixture(fixture)
    fixture.templates(test_template("{{ lock:date }}\uff1a{{ count() }} \u914d\u7f6e, archived", "idx", "index"))
    fixture.put(TEST_DOC, "An entry was filed.\n")
    index_bytes = (TEST_HEADER + TEST_ROW.replace(" |\n", ", archived |\n")).encode("utf-8")
    expect_fixture(fixture, None, "write", written={TEST_INDEX: index_bytes})
    expect_fixture(fixture)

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
            written = expected_extract(fixture, summary=sample.encode("utf-8"),
                                       rss=None if rss == "unavailable" else 12.5)
            expect_fixture(fixture, None, "extract", *args, written=written)
        for bad in ("no matching line", sample * 2, sample.replace("\uff1a1\uff1b", "\uff1a2\uff1b"),
                    sample.replace("2.5 s", ".. s")):
            fixture.put("summary.md", bad)
            expect_input_error(fixture, "extract", args)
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
        expect_fixture(fixture, expected_finding("GEN-10", TEST_LOCK, "d: sensitivity names differ from failing results"))

    fixture = Fixture(parent, "ER-20")
    fixture.templates(test_template())
    fixture.put(TEST_DOC, "<!-- gen:begin t1 -->\t \n1\n<!-- gen:end t1 -->\v\f\n")
    fixture.claims({"id": "PB-0001", "status": "active", "assertion": "<!--g:unknown-->",
                    "pointers": [{"kind": "run", "selector": "count()", "expect": 1}]})
    expect_fixture(fixture)
    fixture.put(TEST_DOC, "| <!--g:t1--> | <!--/g--> | <!--g:t1-->1<!--/g--> |\n")
    expect_fixture(fixture, [expected_marker("unpaired inline end marker", ident=None, cls="support"),
                             expected_marker("unpaired inline begin marker")])
    fixture.put(TEST_DOC, "A note.\n")
    fixture.templates(test_template(paths=[TEST_LOCK]))
    fixture.lock["assessment"] = ("<!-- gen:begin z -->\n<!--g:t1-->\u201cB.\u201d [signed:DOC:1]<!--/g-->\n"
                                  "<!-- gen:end z -->")
    fixture.lock["last_full_qualification"]["assessment"] = "<!--/g-->"
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    lock_expected = [expected_region(2, path=TEST_LOCK),
                     expected_marker("region is in a lock assessment", 2, path=TEST_LOCK),
                     expected_marker("region overlaps a quotation", 2, path=TEST_LOCK),
                     expected_marker("unpaired inline end marker", 8, None, "support", TEST_LOCK)]
    expect_fixture(fixture, lock_expected)
    fixture.put(TEST_INDEX, TEST_HEADER + TEST_ROW + "Every record passed. <!--g:unknown-->7<!--/g-->\n")
    expect_fixture(fixture, [expected_marker("unknown template id", 4, "unknown", "support", TEST_INDEX), *lock_expected])

    fixture = Fixture(parent, "ER-21")
    fixture.templates(test_template("{{ count() | code }}", "f", "figure"),
                      test_template("{{ lock:configuration_count }}", "c", "count"))
    fixture.put(TEST_DOC, "Filed <!--g:f-->`1`<!--/g--> and <!--g:c-->1<!--/g-->.\n")
    expect_fixture(fixture)

    fixture = Fixture(parent, "ER-22")
    index = test_template(ident="idx", cls="index", target={"path": TEST_INDEX, "key": "ledger", "cell": 2})
    fixture.templates(index)
    no_hit = expected_template("template has no region or target hit", ident="idx", cls="index")
    (fixture.root / TEST_INDEX).unlink()
    missing = [expected_index("index row target is not unique", 1), no_hit]
    expect_fixture(fixture, missing)
    expect_fixture(fixture, missing, "write")
    for content, line in ((TEST_HEADER + "| ledger |\n| ledger |\n", 1), (TEST_HEADER + "| ledger |\n", 3)):
        fixture.put(TEST_INDEX, content)
        expected = expected_index("index row target is not unique" if line == 1 else "index target cell is missing", line)
        expect_fixture(fixture, expected)
        expect_fixture(fixture, expected, "write")
    fixture.templates(index, test_template())
    fixture.put(TEST_DOC, "<!--g:t1-->old<!--/g-->\n")
    expect_fixture(fixture, [expected_index("index target cell is missing"), expected_region()], "write")
    fixture.templates(test_template(cls="figure", paths=[TEST_INDEX]))
    fixture.put(TEST_DOC, "<!-- gen:begin t1 -->\n<!--g:ignored-->\u201cB.\u201d [signed:DOC:1]<!--/g-->\n"
                "<!-- gen:end t1 -->\n")
    shape_defect = expected_marker("marker form does not fit template class", cls="figure")
    content_defect = expected_region(end=3, cls="figure")
    expect_fixture(fixture, [expected_template("template has no region or target hit", cls="figure"), shape_defect,
                             expected_marker("region is outside template paths", cls="figure"), content_defect])
    fixture.templates(test_template(cls="figure"))
    expect_fixture(fixture, [shape_defect, content_defect])

    fixture = Fixture(parent, "ER-23")
    valid = (fixture.root / TEST_EXTRACT).read_bytes().decode("utf-8")
    fixture.put(TEST_EXTRACT, json.dumps(read_json(valid), separators=(",", ":")))
    expect_fixture(fixture)
    expected = expected_finding("GEN-11", TEST_EXTRACT, "a: extract does not have the GEN-08 structure")
    for path in (("schema",), ("binding", "configuration_count"), ("constants", "anchors"),
                 ("run", "jobs"), ("run", "wall_seconds"), ("run", "max_worker_rss_kib")):
        data = read_json(valid)
        obj = data if len(path) == 1 else data[path[0]]
        obj[path[-1]] = True
        fixture.put_json(TEST_EXTRACT, data)
        expect_fixture(fixture, expected)
    for source in ("not JSON", "[]"):
        fixture.put(TEST_EXTRACT, source)
        expect_fixture(fixture, expected)
    data = read_json(valid)
    data["binding"].update(checker_digest="other", configuration_count=7)
    data["records"][0][6] += 1
    data["records"].append(VECTOR_RECORDS[1])
    fixture.put_json(TEST_EXTRACT, data)
    expect_fixture(fixture, [expected_finding("GEN-11", TEST_EXTRACT, message) for message in (
        "b: extract digests differ from LFQ", "c: extract count differs from LFQ",
        "d: extract names differ from results", "e: extract outcome, states or transitions differ")])
    data["run"]["jobs"] = True
    data["binding"]["journal_sha256"] = False
    fixture.put_json(TEST_EXTRACT, data)
    fixture.templates(test_template())
    fixture.claims({"id": "PB-0001", "status": "active", "assertion": "The entry is present.",
                    "pointers": [{"kind": "run", "selector": "count()", "expect": 1}]})
    fixture.put(TEST_DOC, "<!--g:t1-->1<!--/g-->\n")
    expect_fixture(fixture, [expected_finding("GEN-17", TEST_CLAIMS, "selector needs an extract",
                                              6, ident="PB-0001", cls="registry"), expected,
                             expected_template("selector needs an extract", rule="GEN-15")])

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
    expect_fixture(fixture, expected_template("invalid selector", line=1))
    return 7


def round_four_vectors(parent):
    fixture = Fixture(parent, "VEC-37", vector=37)
    writes = fixture.regression_view("ER-36-write")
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
    fenced = [expected_marker("block region contains a fence", ident="a"), expected_region(end=7, ident="a")]
    expect_fixture(fixture, fenced)
    expect_fixture(writes, fenced, "write")

    fixture.put(TEST_DOC, f"{opening}\n```\n{closing}\n")
    doc = Document.read(ref)
    strays = markdown_markers(doc)
    words = [len(WORD.findall(line)) for line in doc.lines]
    verify([(b.kind, b.first, b.last, b.unterminated) for b in doc.blocks] ==
           [("marker", 1, 1, False), ("fence", 2, 3, True)] and not doc.regions and
           strays == [(1, "a", "unpaired begin marker")] and (sum(words), words[0], sum(words[1:])) == (9, 4, 5),
           "VEC-37: unterminated fence leaves no region")
    expect_fixture(fixture, [expected_template("template has no region or target hit", ident="a"),
                             expected_marker("unpaired begin marker", ident="a")])

    safe_render = "p\n`` q\nq"
    sample = f"{opening}\n{safe_render}\n{closing}\n"
    fixture.put(TEST_DOC, sample)
    fixture.lock["chosen"] = "p\n> ~~~~\nq"
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    rejected = [expected_template("block rendering contains a fence line", ident="a"), expected_region(end=5, ident="a")]
    expect_fixture(fixture, rejected)
    expect_fixture(writes, rejected, "write")
    fixture.lock["chosen"] = safe_render
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    expect_fixture(fixture)
    print("self-test VEC-37: PASS")

    fixture = Fixture(parent, "VEC-38", vector=38)
    p, q = TEST_DOC, TEST_PACKAGE + "/Other.md"
    fixture.cfg["gated"].append({"path": q, "role": "narrative"})
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    fixture.lock["chosen"] = 7
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    fixture.templates(test_template("{{ lock:chosen }}", "f", "figure"),
                      test_template("{{ lock:chosen }}", "s"))
    cases = [
        (q, "a <!--g:f-->8<!--/g--> b", [("GEN-12", 1, 1, "f"), ("GEN-13", 1, 1, "f")], "region is outside template paths"),
        (q, "a <!--g:f-->7<!--/g--> b", [("GEN-13", 1, 1, "f")], "region is outside template paths"),
        (p, "<!-- gen:begin f -->\n8\n<!-- gen:end f -->",
         [("GEN-13", 1, 1, "f"), ("GEN-12", 1, 3, "f")], "marker form does not fit template class"),
        (p, "<!-- gen:begin f -->\n7\n<!-- gen:end f -->",
         [("GEN-13", 1, 1, "f")], "marker form does not fit template class"),
        (p, "> <!-- gen:begin s -->\n> 7\n<!-- gen:end s -->",
         [("GEN-13", 3, 3, "s")], "block marker prefixes differ"),
        (p, "> <!-- gen:begin s -->\n7\n<!-- gen:end s -->",
         [("GEN-12", 1, 3, "s"), ("GEN-13", 3, 3, "s")], "block marker prefixes differ"),
        (p, "a <!--g:zz-->8<!--/g--> b", [("GEN-13", 1, 1, "zz")], "unknown template id"),
    ]
    for path, content, expected, cause in cases:
        fixture.put(q if path == p else p, "A note.\n")
        fixture.put(path, content + "\n")
        used = expected[0][3] if path == p else None
        rows = [expected_template("template has no region or target hit", line, ident, cls)
                for line, ident, cls in ((5, "f", "figure"), (13, "s", "scope")) if ident != used]
        for rule, first, last, ident in expected:
            cls = {"f": "figure", "s": "scope", "zz": "support"}[ident]
            rows.append(expected_region(first, last, ident, cls, path) if rule == "GEN-12" else
                        expected_marker(cause, first, ident, cls, path))
        expect_fixture(fixture, rows)
    print("self-test VEC-38: PASS")

    fixture = Fixture(parent, "VEC-40", vector=40)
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
    expect_fixture(fixture, expected_finding("GEN-30", TEST_LOCK, "hand-written scope statement",
                                              2, cls="scope", unit="c115a97d0fcb8682"))
    print("self-test VEC-40: PASS")
    return 3


def round_four_tests(parent):
    fixture = Fixture(parent, "ER-36")
    opening, closing = "<!-- gen:begin a -->", "<!-- gen:end a -->"
    two_fences = "```\n```\n~~~~\n~~~~"
    fixture.put(TEST_DOC, f"{opening}\n{two_fences}\n{closing}\n")
    expect_fixture(fixture, [expected_marker("block region contains a fence", ident="a", cls="support"),
                             expected_marker("unknown template id", ident="a", cls="support")])
    fixture.templates(test_template("{{ lock:chosen }}", "a"))
    fixture.lock["chosen"] = two_fences
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    fixture.put(TEST_DOC, (f"{opening}\n{two_fences}\n{closing}\n") * 2)
    expect_fixture(fixture, [expected_template("block rendering contains a fence line", ident="a"),
                             expected_marker("block region contains a fence", ident="a"),
                             expected_marker("block region contains a fence", 7, "a")])

    fixture = Fixture(parent, "ER-37")
    fixture.put(TEST_DOC, "<!--g:t1-->stale<!--/g-->\n")
    message = "figure and count templates need one substitution and no literal word"
    for entry, finding in [
        (test_template(require=False), expected_template("require is not a list")),
        (test_template(require=[{"selector": "not-a-selector", "equals": 1}]), expected_template("invalid selector")),
        (test_template(require=[{"selector": "run:jobs", "equals": 1}]),
         expected_template("record key is missing or null", rule="GEN-15")),
        (test_template(require=[{"selector": "count()", "equals": 2}]),
         expected_template("template requirement is false", rule="GEN-15")),
        (test_template("literal"), expected_template("template has no substitution")),
        (test_template("Literal {{ count() }}", cls="figure"), expected_template(message, cls="figure")),
        (test_template("{{ count() }} {{ count() }}", cls="count"), expected_template(message, cls="count")),
        (test_template("\u201c{{ count() }}\u201d"), expected_template("template text contains forbidden markup")),
        (test_template("Each {{ count() }} scenario"),
         expected_template("template contains a quantifier scope statement", rule="GEN-18")),
        (test_template("{{ count() }}\nmore"), expected_template("rendering has a line break")),
    ]:
        fixture.templates(entry)
        expect_fixture(fixture, [finding, expected_region(cls=entry["class"])])
    for entry, finding in [
        (test_template(other_key="not allowed"), expected_template("invalid template entry")),
        ({**test_template(), "class": "other"}, expected_template("invalid template entry", cls="support")),
        (test_template("{{ count(states=abc) }}"), expected_template("invalid integer filter value")),
        (test_template("{{ count() | missing }}"), expected_template("unknown format")),
        (test_template("{{ run:jobs }}"), expected_template("record key is missing or null", rule="GEN-15")),
    ]:
        fixture.templates(entry)
        expect_fixture(fixture, finding)
    fixture.templates(test_template(), test_template())
    expect_fixture(fixture, expected_template("duplicate template id", line=13))
    fixture.put(TEST_TEMPLATES, "not JSON")
    expect_fixture(fixture, [expected_template("invalid template file", 1, None, "support"),
                             expected_marker("unknown template id", cls="support")])
    fixture.templates(test_template("{{ count() }}| extra"))
    fixture.put(TEST_DOC, "| <!--g:t1-->stale<!--/g--> |\n")
    expect_fixture(fixture, [expected_template("rendering has an unescaped pipe"), expected_region()])

    fixture.templates(test_template("{{ lock:date }}\uff1a{{ count() }} \u914d\u7f6e", "idx", "index"))
    fixture.put(TEST_DOC, "<!--g:idx-->stale<!--/g-->\n")
    expect_fixture(fixture, [expected_region(ident="idx", cls="index"),
                             expected_marker("marker form does not fit template class", ident="idx", cls="index")])
    fixture.templates(test_template(paths=[TEST_LOCK]))
    fixture.put(TEST_DOC, "A note.\n")
    for value in ("stale", "1"):
        fixture.lock["assessment"] = f"  > <!--g:t1-->{value}<!--/g-->"
        fixture.put_json(TEST_LOCK, fixture.lock, True)
        expected = [expected_marker("region is in a lock assessment", 2, path=TEST_LOCK)]
        if value == "stale":
            expected.insert(0, expected_region(2, path=TEST_LOCK))
        expect_fixture(fixture, expected)

    fixture = Fixture(parent, "ER-39")
    sample = "Seven\r\n  > quick blue pale states ran.\r\n  > \r\n"
    fixture.lock["assessment"] = sample
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    expect_fixture(fixture, expected_finding("GEN-31", TEST_LOCK, "hand-written count statement", 2,
                                              cls="count", unit="e50217fdeaad5d3e"))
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
    expect_fixture(fixture, [expected_marker("unpaired inline end marker", 2, None, "support", TEST_LOCK),
                             expected_marker("unpaired inline begin marker", 2, cls="support", path=TEST_LOCK)])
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
               js.getvalue().encode("ascii") == expected_stdout(expected_finding("X", path, "m")), "VEC-44: text and JSON paths")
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

    fixture = Fixture(parent, "VEC-45", vector=45)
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
    extra = fixture.regression_view("ER-44-extra")
    for i, (source, masked, rendering, scope_hit, forbidden) in enumerate(cases):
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
        expect_fixture(fixture if i < 5 else extra, expected)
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
        status, stdout, err = fixture.capture()
        fixture.check(matches_stdout(status, stdout, 2, b"") and
                      err.rstrip("\n").split("\n")[-1].startswith("[evidence-generate] error: "),
                      "ER-42 duplicate members in an input the tool does not own")
        fixture.put(name, original)
        expect_fixture(fixture)

    for directory in ("plain", "expected", "engine"):
        fixture = Fixture(parent / directory, "G02-" + directory)
        fixture.fake_modules()
        journal = (fixture.root / "journal.jsonl").as_posix()
        out = (fixture.root / TEST_EXTRACT).as_posix()
        try:
            expect_fixture(fixture, None, "extract", "--journal", journal, "--out", out,
                           written=expected_extract(fixture))
        finally:
            clear_fake_modules()

    for statement in (None, "PLANNED = undefined_table\n", "raise SystemExit(7)\n"):
        fixture = Fixture(parent, "G04-" + ("twin" if statement is None else statement.split()[0]))
        fixture.fake_modules()
        if statement is not None:
            fixture.put(TEST_PACKAGE + "/model.py", statement)
        journal = (fixture.root / "journal.jsonl").as_posix()
        out = fixture.root / "out.json"
        try:
            written = expected_extract(fixture) if statement is None else None
            status, stdout, err = fixture.capture("extract", "--journal", journal, "--out", out.as_posix(),
                                                  written=written)
            fixture.check(not stdout and status == (0 if statement is None else 2) and
                          err == ("[evidence-generate] clean\n" if statement is None else
                                  "[evidence-generate] error: cannot import the model and runner from the root\n"),
                          "G04 import failure is an input error with no traceback or output")
        finally:
            clear_fake_modules()
    return 4


def appendix_fixture(parent, number):
    fixture = Fixture(parent, f"VEC-{number}", vector=number)
    p = "formal/parallel_backend"
    e = "formal/evidence/parallel_backend"
    fixture.cfg["gated"] = [
        {"path": p + "/" + name, "role": role} for name, role in (
            ("README.md", "narrative"), ("REQUALIFICATION.md", "procedure"), ("KIND-TABLE.md", "record"),
            ("FORM-RECORDS.md", "record"), ("RANKING-START-RETRY.md", "record"), ("FIDELITY-I1A-L.md", "record"),
            ("source.lock", "lock"),
        )
    ]
    fixture.cfg["exempt"] = [p + "/variants/README.md", p + "/variants/OUTCOMES.md"]
    fixture.cfg["budget"]["file_max"] = {p + "/README.md": 3000}
    fixture.cfg["pointers"] = {
        "repo_targets": [p + "/expected/*.tsv", p + "/sensitivity.txt", p + "/variants/manifest.json",
                         p + "/variants/OUTCOMES.md", p + "/*.py", "formal/*/source.lock", "src/*", "test/*",
                         "backport/*", "include/*", "scripts/*"],
        "excerpt_authorities": ["user-signed", "owner-signed", "owner-accepted", "recorded", "record"],
        "number_authorities": ["user-signed", "owner-signed", "record"],
    }
    authorities = ["user-signed", "owner-signed", "owner-accepted", "recorded", "record"]
    fixture.cfg["quotation"] = {
        "quotable": {"gated": authorities, "prompt": authorities + ["finding"]},
        "rule_authorities": {"procedure": authorities[:3], "assertion": authorities[:2]},
    }
    fixture.cfg["evidence"]["excerpts"] = [e + "/excerpts.json"]
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    data = {"schema": 1, "documents": [], "excerpts": [], "terms": []}
    for path in (e + "/excerpts.json", e + "/x.json", "x.json"):
        fixture.put_json(path, data)
    for gate in fixture.cfg["gated"]:
        if gate["role"] != "lock":
            fixture.put(gate["path"], "A note.\n")
    return fixture


def vec47(parent):
    fixture = appendix_fixture(parent, 47)
    p, e = TEST_PACKAGE, TEST_EV
    appendix = json.dumps(fixture.cfg)
    for path in fixture.cfg["exempt"] + [p + "/b.md", p + "/v.md"]:
        fixture.put(path, "A note.\n")
    for path in (p + "/a.md", p + "/A.md", p + "/a:b.md", p + "/a\\b.md"):
        fixture.put(path, "Every record.\n")
    a = p + "/a.md"
    v = p + "/v.md"
    a_record = (a, "record")
    gated = [a_record]
    cases = [
        ([(a, "narrative"), ("./" + a, "record")], [], {}, None, None),
        ([a_record, ("./" + a, "record")], [], {}, None, None),
        ([a_record, a_record], [], {}, None, None),
        ([(p + "//a.md", "record"), (p + "/./a.md", "record")], [], {}, None, None),
        ([(p + "/x/../a.md", "record"), (a + "/", "record")], [], {}, None, None),
        (gated, [v, "./" + v], {}, None, None),
        (gated, [], {a: 10, "./" + a: 20}, None, None),
        (gated, [], {a: 10, "./" + a: 10}, None, None),
        (gated, ["./" + a], {}, None, None),
        (None, None, None, [e + "/x.json", "./" + e + "/x.json"], None),
        ([("../" + a, "record")], [], {}, None, None),
        ([("/" + a, "record")], [], {}, None, None),
        (gated, [p + "/../.."], {}, None, None),
        (gated, [""], {}, None, None),
        ([("./" + a, "narrative")], [], {a: 10}, None, [a]),
        ([(p + "/x/../a.md", "narrative")], [".//" + v], {}, None, [a]),
        ([a_record, (p + "/A.md", "record")], [], {}, None, [p + "/A.md", a]),
        ([(p + "/a:b.md", "record"), (p + "/a\\b.md", "record")], [], {p + "/a:b.md": 10}, None,
         [p + "/a:b.md", p + "/a\\b.md"]),
        ([a_record, (p + "/b.md", "record")], [v], {a: 10, p + "/b.md": 10}, None, [a]),
        (None, None, None, None, []),
    ]
    fixture.fake_modules()
    journal = (fixture.root / "journal.jsonl").as_posix()
    out = (fixture.root / "out.json").as_posix()
    modes = [("check", ()), ("write", ()), ("extract", ("--journal", journal, "--out", out))]
    valid = invalid = 0
    try:
        for i, (g, x, m, entries, paths) in enumerate(cases, 1):
            cfg = json.loads(appendix)
            if g is not None:
                cfg["gated"] = [{"path": path, "role": role} for path, role in g]
                cfg["exempt"] = x
                cfg["budget"]["file_max"] = m
            if entries is not None:
                cfg["evidence"]["excerpts"] = entries
            fixture.put_json(CONFIG_PATH, cfg)
            if paths is None:
                invalid += 1
                for mode, args in modes:
                    status, stdout, err = fixture.capture(mode, *args)
                    fixture.check(matches_stdout(status, stdout, 2, b"") and "invalid config at " in err,
                                  f"config {i} ({mode}) should be invalid")
            else:
                valid += 1
                expect_fixture(fixture, [expected_finding("GEN-30", path, "hand-written scope statement",
                                                          cls="scope", unit="3312ccc2a53ed373") for path in paths])
        verify((invalid, valid) == (14, 6), "VEC-47: config counts")

        cwd = Path.cwd()
        os.chdir(fixture.root)
        try:
            for mode, args in modes:
                written = expected_extract(fixture) if mode == "extract" else None
                expect_fixture(fixture, None, mode, *args, "--excerpts", "x.json", written=written)
                for second in ("x.json", "./x.json"):
                    status, stdout, err = fixture.capture(mode, *args, "--excerpts", "x.json", "--excerpts", second)
                    fixture.check(matches_stdout(status, stdout, 2, b"") and "duplicate --excerpts path" in err,
                                  f"argv ({mode}) repeat is a usage error")
        finally:
            os.chdir(cwd)
    finally:
        clear_fake_modules()
    print("self-test VEC-47: PASS")


def vec48():
    base = (b'{"class": "support", "end_line": 1, "id": null, "line": 1, "message": "m", "path": "a.md", '
            b'"rule": "X", "tool": "evidence-generate", "unit": null}\n')
    ref = FileRef(Path("a.md"), "a.md")
    for message, line in (("m", base), ("caf\u00e9", base.replace(b'"m"', b'"caf\\u00e9"'))):
        rows = Findings()
        rows.add("X", ref, message)
        stdout = io.StringIO()
        with redirect_stdout(stdout):
            rows.emit("json")
        actual = stdout.getvalue().encode("utf-8")
        wanted = expected_stdout(expected_finding("X", "a.md", message))
        verify(actual == wanted == line, "VEC-48: independent CLI-03 serialization")
    reversed_fields = b"{" + b", ".join(reversed(base[1:-2].split(b", "))) + b"}\n"
    wanted = expected_stdout(expected_finding("X", "a.md", "m"))
    verify(matches_stdout(1, base, 1, wanted) and all(not matches_stdout(1, mutant, 1, wanted) for mutant in (
        reversed_fields, base.replace(b'"rule": "X",', b'"rule": "X", "rule": "X",'),
        base.replace(b'"line": 1', b'"line": true'),
    )), "VEC-48: the oracle rejects reversed, repeated and wrong-type members")
    print("self-test VEC-48: PASS")


def vec49(parent):
    fixture = Fixture(parent, "VEC-49", vector=49)
    extra = fixture.regression_view("ER-49-extra")
    source = "{{ lock:date }}\uff1a{{ count() }} \u914d\u7f6e"
    key = "](parallel_backend/README.md)"
    stale = TEST_HEADER + "| [PB](parallel_backend/README.md) | ready | old |\n"
    for path in ("formal/README.md", "./formal/README.md", "formal/x/../README.md"):
        case = extra if "/../" in path else fixture
        fixture.templates(test_template(source, "idx", "index", target={"path": path, "key": key, "cell": 2}))
        fixture.put(TEST_INDEX, TEST_HEADER + TEST_ROW)
        expect_fixture(case)
        fixture.put(TEST_INDEX, stale)
        expect_fixture(case, [expected_index("index cell differs from rendering"),
                              expected_finding("GEN-21", TEST_INDEX,
                                               "index cell does not start with the LFQ prefix for parallel_backend",
                                               3, cls="index")])
    for path in ("formal/OTHER.md", "./"):
        fixture.put("formal/OTHER.md", TEST_HEADER + TEST_ROW)
        fixture.put(TEST_INDEX, TEST_HEADER + TEST_ROW)
        fixture.templates(test_template(source, "idx", "index", target={"path": path, "key": key, "cell": 2}))
        finding = expected_template("invalid index target", ident="idx", cls="index")
        expect_fixture(fixture if path == "formal/OTHER.md" else extra, finding)
        expect_fixture(extra, finding, "write")
    literal = TEST_PACKAGE + "/q:a\\b.md"
    fixture.cfg["gated"].append({"path": literal, "role": "narrative"})
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    fixture.put(literal, "<!--g:t1-->1<!--/g-->\n")
    fixture.templates(test_template(paths=[TEST_PACKAGE + "/x/../q:a\\b.md"]))
    expect_fixture(extra)
    fixture.templates(test_template(paths=["../not-a-path"]))
    expect_fixture(extra, expected_template("invalid template paths"))
    print("self-test VEC-49: PASS")


def vec51(parent):
    fixture = Fixture(parent, "VEC-51", vector=51)
    extra = fixture.regression_view("ER-52-extra")
    plain, scope = "Seen {{ count() }}.", "Every record {{ count() }}."
    region = "<!--g:t1-->Seen 1.<!--/g-->\n"
    fixture.put(TEST_DOC, region)
    quantifier = expected_template("template contains a quantifier scope statement", rule="GEN-18")
    false_req = expected_template("template requirement is false", rule="GEN-15")
    req = [{"selector": "count()", "equals": 5}]
    cases = [
        ([test_template(scope, note=0)], [expected_template("invalid template entry"), quantifier]),
        ([test_template(scope, paths=TEST_DOC)], [expected_template("invalid template paths"), quantifier]),
        ([test_template(plain), test_template(scope)],
         [expected_template("duplicate template id", 13),
          expected_template("template contains a quantifier scope statement", 13, rule="GEN-18")]),
        ([test_template(plain, require=req, note=0)], [expected_template("invalid template entry"), false_req]),
        ([test_template(plain, require=req)], [false_req]),
        ([test_template("Seen {{ lock:nosuch }}.")], [expected_template("unknown lock path")]),
        ([test_template(scope, cls="invalid")],
         [expected_template("invalid template entry", cls="support"),
          expected_template("template contains a quantifier scope statement", cls="support", rule="GEN-18")]),
        ([{k: v for k, v in test_template(scope).items() if k != "paths"}],
         [expected_template("invalid template entry"), quantifier]),
        ([test_template("Seen {{ broken }} {{ run:jobs }}.", require=[{}, *req], extra=0)],
         [expected_template("invalid require entry"), expected_template("invalid selector"),
          expected_template("invalid template entry"), expected_template("record key is missing or null", rule="GEN-15"),
          false_req]),
    ]
    for i, (entries, found) in enumerate(cases):
        case = fixture if i < 6 else extra
        fixture.templates(test_template(plain))
        expect_fixture(case)
        fixture.templates(*entries)
        expect_fixture(case, found)
    fixture.put(TEST_DOC, "A note.\n")
    for entry, message, label, cls in (
        (test_template(scope, "T1"), "invalid template entry", "T1", "scope"),
        (test_template(scope, "idx", "index", target={"path": TEST_INDEX, "key": "", "cell": 2}),
         "invalid index target", "idx", "index"),
    ):
        fixture.templates()
        expect_fixture(extra)
        fixture.templates(entry)
        expect_fixture(extra, [expected_template(message, ident=label, cls=cls),
                               expected_template("template contains a quantifier scope statement",
                                                 ident=label, cls=cls, rule="GEN-18")])
    print("self-test VEC-51: PASS")


def round_seven_fixtures(parent):
    for role in ("gated", "index"):
        for settled in (False, True):
            for protected in (False, True):
                fixture = Fixture(parent, f"ER-50-{role}-{settled}-{protected}")
                target = "formal/" + ("engine/" if protected else "") + ("t.md" if role == "gated" else "t.txt")
                cell = "1" if settled else "old"
                if role == "gated":
                    fixture.cfg["gated"].append({"path": "./" + target, "role": "record"})
                    fixture.templates(test_template(paths=[target]))
                    contents = f"<!--g:t1-->{cell}<!--/g-->\n"
                else:
                    fixture.cfg["index"]["path"] = "./" + target
                    fixture.templates(test_template(ident="idx", cls="index",
                                                     target={"path": target, "key": "ledger", "cell": 2}),
                                      test_template())
                    contents = TEST_HEADER + f"| ledger | ok | {cell} |\n"
                    fixture.put(TEST_DOC, "<!--g:t1-->old<!--/g-->\n")
                fixture.put(target, contents)
                fixture.put_json(CONFIG_PATH, fixture.cfg)
                if protected:
                    expect_input_error(fixture, "write", message="protected generation target")
                else:
                    written = {target: contents.replace("old", "1").encode("utf-8")}
                    if role == "index":
                        written[TEST_DOC] = b"<!--g:t1-->1<!--/g-->\n"
                    expect_fixture(fixture, None, "write", written=written)

    for case in ("missing-row", "extra-record", "missing-kind"):
        fixture = Fixture(parent, "GEN-51-" + case)
        fixture.fake_modules()
        if case == "extra-record":
            runner = "formal/engine/runner.py"
            source = (fixture.root / runner).read_text(encoding="utf-8")
            fixture.put(runner, source.replace("def canonical(value):", "def canonical(value):\n"
                                              "    if value.get('unlisted'):\n        raise ValueError('extra record')"))
        journal = (fixture.root / "journal.jsonl").as_posix()
        out = fixture.root / "out.json"
        args = ("--journal", journal, "--out", out.as_posix())
        try:
            expect_fixture(fixture, None, "extract", *args, written=expected_extract(fixture))
        finally:
            clear_fake_modules()
        if case == "missing-kind":
            del fixture.semantic["configuration"]["cfg"]
            fixture.results()
            records = [fixture.journal]
            messages = ["b: journal record failed authentication or projection", "c: cannot compute model constants"]
        else:
            record = {**fixture.journal, "name": "base.other.sc"}
            if case == "extra-record":
                record["semantic"] = {**fixture.semantic, "unlisted": True}
            records = [record] if case == "missing-row" else [fixture.journal, record]
            messages = ["a: journal names do not match results exactly once each",
                        "b: journal record failed authentication or projection"]
        fixture.put("journal.jsonl", "".join(json.dumps(record) + "\n" for record in records))
        try:
            expect_fixture(fixture, [expected_finding("GEN-51", "journal.jsonl", message) for message in messages],
                           "extract", *args)
        finally:
            clear_fake_modules()
    return 2


def vec52(parent):
    fixture = appendix_fixture(parent, 52)
    appendix = json.dumps(fixture.cfg)
    fixture.fake_modules()
    extract = ("--journal", (fixture.root / "journal.jsonl").as_posix(), "--out", (fixture.root / "out.json").as_posix())
    modes = (("check", ()), ("write", ()), ("extract", extract))
    for group, path in (
        ("gated", TEST_CLAIMS), ("gated", "./" + TEST_TEMPLATES), ("gated", TEST_EXTRACT),
        ("exempt", TEST_EV + "/excerpts.json"), ("index", TEST_TEMPLATES),
    ):
        cfg = json.loads(appendix)
        if group == "gated":
            cfg[group].append({"path": path, "role": "record"})
        elif group == "exempt":
            cfg[group].append(path)
        else:
            cfg["index"]["path"] = path
        fixture.put_json(CONFIG_PATH, cfg)
        for mode, args in modes:
            expect_input_error(fixture, mode, args, "evidence and text: shared path")
    cfg = json.loads(appendix)
    cfg["gated"].append({"path": TEST_CLAIMS, "role": "record"})
    cfg["evidence"]["claims"] = None
    fixture.put_json(CONFIG_PATH, cfg)
    expect_fixture(fixture)
    cfg = json.loads(appendix)
    cfg["gated"].append({"path": TEST_INDEX, "role": "narrative"})
    fixture.put_json(CONFIG_PATH, cfg)
    expect_fixture(fixture)
    fixture.put(TEST_INDEX, TEST_HEADER + TEST_ROW + "<!--g:z-->q<!--/g-->\n")
    expect_fixture(fixture, expected_marker("unknown template id", 4, "z", "support", TEST_INDEX))
    fixture.put_json(CONFIG_PATH, json.loads(appendix))
    fixture.put(TEST_INDEX, TEST_HEADER + TEST_ROW)
    cwd = Path.cwd()
    os.chdir(fixture.root)
    try:
        for mode, args in modes:
            expect_input_error(fixture, mode, (*args, "--claims", TEST_DOC), "evidence option names a configured text file")
    finally:
        os.chdir(cwd)
    print("self-test VEC-52: PASS")


def vec53(parent):
    fixture = appendix_fixture(parent, 53)
    extra = fixture.regression_view("ER-55-extra")
    appendix = json.dumps(fixture.cfg)
    fixture.put("leaf", "a regular file\n")
    (fixture.root / "dir.md").mkdir()
    try:
        (fixture.root / "d.md").symlink_to("missing.md")
    except (OSError, NotImplementedError):
        absent = ["nodir/a.md", "leaf/a.md"]
    else:
        absent = ["nodir/a.md", "leaf/a.md", "d.md"]
    for path in absent + ["dir.md"]:
        cfg = json.loads(appendix)
        cfg["gated"].append({"path": path, "role": "record"})
        fixture.put_json(CONFIG_PATH, cfg)
        if path == "dir.md":
            expect_input_error(fixture)
        else:
            expect_fixture(fixture)

    cfg = json.loads(appendix)
    cfg["index"]["path"] = "leaf/README.md"
    fixture.put_json(CONFIG_PATH, cfg)
    expect_fixture(fixture)
    cfg["index"]["path"] = "dir.md"
    fixture.put_json(CONFIG_PATH, cfg)
    expect_input_error(extra)

    cfg = json.loads(appendix)
    cfg["index"]["lock"] = "leaf/{model}.lock"
    fixture.put_json(CONFIG_PATH, cfg)
    expect_fixture(extra)  # An absent model lock gives no GEN-21 test.
    cfg["index"]["lock"] = "dir.md"
    fixture.put_json(CONFIG_PATH, cfg)
    expect_input_error(extra)

    fixture.put_json(CONFIG_PATH, json.loads(appendix))
    for path in (TEST_CLAIMS, TEST_EV + "/excerpts.json"):
        (fixture.root / path).unlink()
        (fixture.root / path).mkdir()
        for mode in ("check", "write"):
            expect_input_error(fixture if path == TEST_CLAIMS else extra, mode,
                               message="evidence file is not a regular file")
        (fixture.root / path).rmdir()
        fixture.put_json(path, {"schema": 1, "prefix": "PB", "claims": []} if path == TEST_CLAIMS else
                         {"schema": 1, "documents": [], "excerpts": [], "terms": []})
    print("self-test VEC-53: PASS")


def vec54(parent):
    fixture = Fixture(parent, "VEC-54", vector=54)
    date = "2031-01-02"
    lfq = {"last_full_qualification": {"date": date, "configuration_count": 1234}}
    row = "| [M](m/README.md) | ok | {} |\n"
    fixture.put_json("formal/m/source.lock", lfq, True)
    for text, rendered in (
        ("{date}", "2031-01-02"), ("{count} {count}", "1,234 1,234"), ("n{ {date} }", "n{ 2031-01-02 }"),
        ("{{date}}", "{2031-01-02}"), ("{dates} {Count} {", "{dates} {Count} {"),
    ):
        verify(render_index_prefix(text, date, 1234) == rendered, "VEC-54: exact prefix rendering")
        fixture.cfg["index"]["prefix"] = text
        fixture.put_json(CONFIG_PATH, fixture.cfg)
        fixture.put(TEST_INDEX, TEST_HEADER + row.format(rendered))
        expect_fixture(fixture)
    verify(render_index_prefix("{date} {count}", "{count}", 1234) == "{count} 1,234",
           "ER-56: an inserted value is not expanded")
    fixture.cfg["index"]["prefix"] = "{date}"
    fixture.put(TEST_INDEX, TEST_HEADER + row.format(date))
    for pattern, path, value in (
        ("formal/{model}/rec{x}.lock", "formal/m/rec{x}.lock", lfq),
        ("formal/{model}/rec{.lock", "formal/m/rec{.lock", lfq),
        ("formal/{{model}}.lock", "formal/{m}.lock", lfq),
        ("formal/{model}/{model}.lock", "formal/m/m.lock", lfq),
        (TEST_LOCK, TEST_LOCK, lfq),
    ):
        if path == TEST_LOCK:
            records_lock = TEST_PACKAGE + "/records.lock"
            fixture.put_json(records_lock, fixture.lock, True)
            fixture.cfg["records"]["lock"] = records_lock
            fixture.cfg["gated"][1]["path"] = records_lock
        fixture.cfg["index"]["lock"] = pattern
        fixture.put_json(CONFIG_PATH, fixture.cfg)
        fixture.put_json(path, value, True)
        expect_fixture(fixture)
    fixture = fixture.regression_view("P2-03")
    fixture.cfg["index"]["lock"] = "formal/{model}/rec}.lock"
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    fixture.put_json("formal/m/rec}.lock", lfq, True)
    expect_fixture(fixture)
    fixture.cfg["index"]["lock"] = "formal/{model}/{{draft}}.lock"
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    fixture.put_json("formal/m/{{draft}}.lock", lfq, True)
    fixture.put_json("formal/m/{draft}.lock", lfq, True)
    expect_fixture(fixture)
    fixture.put_json("formal/m/{{draft}}.lock", {}, True)
    expect_fixture(fixture, expected_finding("GEN-21", TEST_INDEX, "index lock has no LFQ for m", 3, cls="index"))
    print("self-test VEC-54: PASS")


def external_options_fixtures(parent):
    fixture = Fixture(parent, "P2-04")
    external = parent / "external"
    external.mkdir()
    options = {"config": CONFIG_PATH, "claims": TEST_CLAIMS, "templates": TEST_TEMPLATES, "extract": TEST_EXTRACT}
    fixture.put_json(TEST_EV + "/excerpts.json", {"schema": 1, "documents": [], "excerpts": [], "terms": []})
    options["excerpts"] = TEST_EV + "/excerpts.json"
    for key, source in options.items():
        arg = "--" + key
        disk_path = external / Path(source).name
        disk_path.write_bytes((fixture.root / source).read_bytes())
        expect_fixture(fixture, None, "check", arg, disk_path.as_posix())
        for suffix in ("/", "/."):
            expect_input_error(fixture, args=(arg, disk_path.as_posix() + suffix))
            expect_fixture(fixture, None, "check", arg, (fixture.root / source).as_posix() + suffix)
    cwd = Path.cwd()
    os.chdir(parent)
    try:
        expect_fixture(fixture, None, "check", "--config", "external/config.json")
        for suffix in ("/", "/."):
            expect_input_error(fixture, args=("--config", "external/config.json" + suffix))
    finally:
        os.chdir(cwd)

    fixture.fake_modules()
    journal = external / "journal.jsonl"
    journal.write_bytes((fixture.root / "journal.jsonl").read_bytes())
    summary = external / "summary.md"
    sample = ("\u914d\u7f6e\u6570\uff1a1\uff1bwall\uff1a2.5 s\uff1bworkers\uff1a4\uff1b"
              "\u6700\u5927 worker RSS\uff1aunavailable\u3002\n").encode("utf-8")
    summary.write_bytes(sample)
    out = external / "out.json"
    args = ("--journal", journal.as_posix(), "--summary", summary.as_posix(), "--out", out.as_posix())
    # A bad output argument must not create the file under its stripped name.
    try:
        for suffix in ("/", "/."):
            expect_input_error(fixture, "extract", args[:-1] + (args[-1] + suffix,))
        expect_fixture(fixture, None, "extract", *args,
                       written=expected_extract(fixture, journal=journal, summary=sample))
        for index in (1, 3, 5):
            for suffix in ("/", "/."):
                bad = list(args)
                bad[index] += suffix
                expect_input_error(fixture, "extract", bad)
    finally:
        clear_fake_modules()


def write_boundary_fixtures(parent):
    fixture = Fixture(parent, "P2-05")
    stale = b"<!--g:t1-->old<!--/g-->\n"
    generated = b"<!--g:t1-->1<!--/g-->\n"
    path = fixture.root / TEST_DOC
    fixture.templates(test_template(cls="count"))
    path.write_bytes(stale)
    finding = expected_region(cls="count")
    expect_fixture(fixture, finding)
    expect_fixture(fixture, None, "write", written={TEST_DOC: generated})
    for target in ("NOTES.md", "sub/NOTES.lock"):
        referent = path.parent / target
        referent.parent.mkdir(parents=True, exist_ok=True)
        referent.write_bytes(stale)
        path.unlink()
        path.symlink_to(target)
        expect_fixture(fixture, finding)
        expect_fixture(fixture, None, "write", written={TEST_DOC: generated})
        fixture.check(not path.is_symlink(), "GEN-40 rename must replace the link")
        expect_fixture(fixture)

    target = "formal/alias/NOTES.md"
    fixture.put("formal/engine/NOTES.md", stale.decode("ascii"))
    (fixture.root / "formal/alias").symlink_to("engine", target_is_directory=True)
    fixture.cfg["gated"].append({"path": target, "role": "record"})
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    fixture.templates(test_template(paths=[TEST_DOC, target], cls="count"))
    expect_fixture(fixture, expected_region(cls="count", path=target))
    expect_input_error(fixture, "write", message="protected generation target")

    fixture = Fixture(parent, "P2-06")
    for basename in ("TABLE.txt", "TABLE.lock", "source.lock"):
        index = "formal/" + basename
        fixture.cfg["index"]["path"] = index
        fixture.put_json(CONFIG_PATH, fixture.cfg)
        fixture.templates(test_template("{{ lock:date }}\uff1a{{ count() }} \u914d\u7f6e", "idx", "index",
                                         target={"path": index, "key": "[PB]", "cell": 2}))
        initial = TEST_HEADER + "| [PB](parallel_backend/README.md) | ready | old |\n"
        fixture.put(index, initial)
        expect_fixture(fixture, [expected_index("index cell differs from rendering", path=index),
                                 expected_finding("GEN-21", index,
                                                  "index cell does not start with the LFQ prefix for parallel_backend",
                                                  3, cls="index")])
        if basename == "source.lock":
            expect_input_error(fixture, "write", message="protected generation target")
        else:
            expect_fixture(fixture, None, "write", written={index: (TEST_HEADER + TEST_ROW).encode("utf-8")})
            expect_fixture(fixture)


def extract_scope_fixtures(parent):
    for kind, who, names in (("mutant", "m1", ["m1", "m1.s1"]), ("control", "c1", ["c1"]), ("base", "base", ["base"])):
        fixture = Fixture(parent, "P2-07-" + kind)
        fixture.fake_modules()
        journal = (fixture.root / "journal.jsonl").as_posix()
        out = fixture.root / "out.json"
        args = ("--journal", journal, "--out", out.as_posix())
        cfg = fixture.semantic["configuration"]["cfg"]
        cfg.update(mut=who if kind == "mutant" else "", control=who if kind == "control" else "")
        for name in [who + ".s1.sc", *names]:
            fixture.journal["name"] = name
            fixture.results()
            fixture.put("journal.jsonl", json.dumps(fixture.journal) + "\n")
            try:
                if name == who + ".s1.sc":
                    records = [[name, kind, who, "s1", "sc", "pass", 10, 12, True, True, True, False, "", []]]
                    expect_fixture(fixture, None, "extract", *args,
                                   written=expected_extract(fixture, records=records, scenarios=int(kind == "base")))
                else:
                    rows = [expected_finding("GEN-51", "journal.jsonl", "b: journal record failed authentication or projection")]
                    if kind == "base":
                        rows.append(expected_finding("GEN-51", "journal.jsonl", "c: cannot compute model constants"))
                    expect_fixture(fixture, rows, "extract", *args)
            finally:
                clear_fake_modules()


def restored_coverage(parent):
    fixture = Fixture(parent, "GEN-10-failing-count")
    (fixture.root / TEST_INDEX).unlink()
    fixture.cfg["evidence"]["extract"] = None
    fixture.put_json(CONFIG_PATH, fixture.cfg)
    fixture.lock["tier"] = "quick"
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    expect_fixture(fixture)
    fixture.lock["last_full_qualification"]["outcome_summary"]["fail"] = 1
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    expect_fixture(fixture, expected_finding("GEN-10", TEST_LOCK, "b: results outcomes differ from LFQ"))

    fixture = Fixture(parent, "GEN-17-value")
    for count in (1, 2):
        fixture.claims({"id": "PB-0001", "status": "active", "assertion": "The form was filed.",
                        "pointers": [{"kind": "run", "selector": "count()", "expect": count}]})
        expected = expected_finding("GEN-17", TEST_CLAIMS, "run pointer differs from its expectation",
                                    6, ident="PB-0001", cls="registry") if count == 2 else None
        expect_fixture(fixture, expected)

    fixture = Fixture(parent, "GEN-51-stale-digest")
    fixture.fake_modules()
    out = fixture.root / "out.json"
    args = ("--journal", (fixture.root / "journal.jsonl").as_posix(), "--out", out.as_posix())
    try:
        expect_fixture(fixture, None, "extract", *args, written=expected_extract(fixture))
        contents = (fixture.root / TEST_RESULTS).read_text(encoding="ascii")
        fixture.put(TEST_RESULTS, contents.rsplit("\t", 1)[0] + "\t" + "0" * 64 + "\n")
        expect_fixture(fixture, expected_finding("GEN-51", "journal.jsonl",
                                                  "b: journal record failed authentication or projection"), "extract", *args)
    finally:
        clear_fake_modules()


def put_token_data(fixture, path, value, token):
    fixture.put(path, json.dumps(value, indent=2).replace('"raw-token"', token) + "\n")


def comparison_claim(selector, expect, status="active"):
    return {"id": "PB-0002", "status": status, "assertion": "The ledger is ready.",
            "pointers": [{"kind": "run", "selector": selector, "expect": expect}]}


def comparison_pointer_finding(message="run pointer differs from its expectation"):
    return expected_finding("GEN-17", TEST_CLAIMS, message, 6, ident="PB-0002", cls="registry")


def vec58(parent):
    fixture = Fixture(parent, "VEC-58", vector=58)
    claim = comparison_claim("count()", 0, "Active")
    fixture.claims(claim)
    expect_fixture(fixture)

    other = fixture.regression_view("ER-60-status")
    for status in (True, "withdrawn"):
        claim["status"] = status
        other.claims(claim)
        expect_fixture(other)
    del claim["status"]
    other.claims(claim)
    expect_fixture(other)
    claim["status"] = "active"
    other.claims(claim)
    expect_fixture(other, comparison_pointer_finding())
    print("self-test VEC-58: PASS")


def json_types_fixtures(parent):
    fixture = Fixture(parent, "ER-61-extract-types")
    original = json.loads((fixture.root / TEST_EXTRACT).read_bytes())
    data = copy.deepcopy(original)
    data["run"].update(jobs=1, wall_seconds="raw-token", max_worker_rss_kib=20)
    put_token_data(fixture, TEST_EXTRACT, data, "1e0")
    expect_fixture(fixture)
    put_token_data(fixture, TEST_EXTRACT, data, "1e400")
    expect_fixture(fixture)
    structural = expected_finding("GEN-11", TEST_EXTRACT, "a: extract does not have the GEN-08 structure")
    for path, token in (
        (("schema",), "1.0"), (("schema",), "1e0"), (("schema",), '"1"'),
        (("binding", "configuration_count"), "1.0"), (("constants", "anchors"), "1e0"),
        (("run", "jobs"), "1.0"), (("records", 0, 6), "10.0"), (("records", 0, 7), "12e0"),
    ):
        data = copy.deepcopy(original)
        member = data
        for key in path[:-1]:
            member = member[key]
        member[path[-1]] = "raw-token"
        put_token_data(fixture, TEST_EXTRACT, data, token)
        expect_fixture(fixture, structural)

    config = Fixture(parent, "ER-61-config-schema")
    template = Fixture(parent, "ER-61-template-schema")
    for token in ("1.0", "1e0", "true", '"1"', "1"):
        put_token_data(config, CONFIG_PATH, dict(config.cfg, schema="raw-token"), token)
        put_token_data(template, TEST_TEMPLATES, {"schema": "raw-token", "templates": []}, token)
        if token == "1":
            expect_fixture(config)
            expect_fixture(template)
        else:
            expect_input_error(config, message="invalid config at schema")
            expect_fixture(template, expected_finding("GEN-14", TEST_TEMPLATES, "invalid template file"))


def write_passing_rows(fixture, records):
    rows = [(row[0], row[6], row[7], 1, "pass", "d" * 64) for row in records]
    fixture.put(TEST_RESULTS, "\t".join(TSV) + "\n" +
                "".join("\t".join(map(str, row)) + "\n" for row in rows))
    counts = {"configuration_count": len(rows), "outcome_summary": {"pass": len(rows), "fail": 0}}
    fixture.lock.update(counts)
    fixture.lock["last_full_qualification"].update(counts)
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    fixture.put(TEST_INDEX, TEST_HEADER)


def comparison_records(fixture, names):
    records = []
    for i, name in enumerate(names):
        who, scenario, mode = name.split(".")
        records.append([name, "base", who, scenario, mode, "pass", 40 + i, 70 + i,
                        True, True, None, False, "", []])
    write_passing_rows(fixture, records)
    fixture.records = records
    fixture.extract()
    return records


def expect_comparison(fixture, selector, token, matches):
    entry = test_template(require=[{"selector": selector, "equals": "raw-token"}])
    claim = comparison_claim(selector, "raw-token")
    put_token_data(fixture, TEST_TEMPLATES, {"schema": 1, "templates": [entry]}, token)
    put_token_data(fixture, TEST_CLAIMS, {"schema": 1, "prefix": "PB", "claims": [claim]}, token)
    expect_fixture(fixture, None if matches else [
        comparison_pointer_finding(), expected_template("template requirement is false", rule="GEN-15")])


def vec63(parent):
    fixture = Fixture(parent, "VEC-63", vector=63)
    comparison_records(fixture, ("base.k0.mc", "base.k1.sc", "base.k2.sc"))
    fixture.put(TEST_DOC, "<!--g:t1-->3<!--/g-->\n")
    for selector, equal, unequal in (
        ("count(outcome=fail)", "0", ("0.0", "0e0", "false", '"0"', "null")),
        ("count()", "3", ("3.0", "3e0", '{"n": 3}', "{}")),
        ("field(drain, base.k1.sc)", "true", ("1",)),
        ("list(mode)", '["mc", "sc"]', ('["sc", "mc"]', '"mc, sc"')),
    ):
        expect_comparison(fixture, selector, equal, True)
        for token in unequal:
            expect_comparison(fixture, selector, token, False)

    fixture.templates(test_template())
    fixture.claims(comparison_claim("list(mode)", ["mc", 3]))
    expect_fixture(fixture, comparison_pointer_finding())

    other = fixture.regression_view("ER-61-values")
    change_json(other, TEST_EXTRACT, lambda data: data["run"].update(wall_seconds=1.0))
    expect_comparison(other, "run:wall_seconds", "1e0", True)
    expect_comparison(other, "run:wall_seconds", "1", False)
    expect_comparison(other, "field(acyclic, base.k1.sc)", "null", True)
    change_json(other, TEST_EXTRACT, lambda data: data["run"].update(wall_seconds=2.5, max_worker_rss_kib=0.0))
    expect_comparison(other, "run:wall_seconds", "2.51", False)
    expect_comparison(other, "run:max_worker_rss_kib", "-0.0", True)

    tally = {"hi": 4, "lo": 1}
    fixture.lock["tally"] = tally
    fixture.put_json(TEST_LOCK, fixture.lock, True)
    message = "lock selector names an object"
    template_finding = expected_template(message, rule="GEN-15")
    fixture.claims()
    for suffix in ("", " | code"):
        fixture.templates(test_template("{{ lock:tally" + suffix + " }}"))
        expect_fixture(fixture, template_finding)
    for operand in (tally, {}, None, 4):
        fixture.templates(test_template(require=[{"selector": "lock:tally", "equals": operand}]))
        fixture.claims(comparison_claim("lock:tally", operand))
        expect_fixture(fixture, [comparison_pointer_finding(message), template_finding])
    fixture.templates(test_template("{{ lock:tally.hi }}"))
    fixture.claims(comparison_claim("lock:tally.lo", 1))
    fixture.put(TEST_DOC, "<!--g:t1-->4<!--/g-->\n")
    expect_fixture(fixture)
    print("self-test VEC-63: PASS")


def record_edits(record, states=None, transitions=None):
    changed = record.copy()
    if states is not None:
        changed[6] = states
    if transitions is not None:
        changed[7] = transitions
    return changed


def vec64(parent):
    fixture = Fixture(parent, "VEC-64", vector=64)
    names = expected_finding("GEN-11", TEST_EXTRACT, "d: extract names differ from results")
    values = expected_finding("GEN-11", TEST_EXTRACT, "e: extract outcome, states or transitions differ")
    k1, k2, k3 = comparison_records(fixture, tuple(f"base.k{i}.sc" for i in (1, 2, 3)))
    for records, expected in (
        ([k1, k3], names), ([k1, record_edits(k3, states=43)], [names, values]),
        ([k2, k1, k3], names), ([k1, record_edits(k2, transitions=77), k3], values),
    ):
        fixture.records = records
        fixture.extract()
        expect_fixture(fixture, expected)

    other = fixture.regression_view("ER-62-pairing")
    duplicate = record_edits(k1, states=99)
    other.records = [k1, duplicate, k2, k3]
    other.extract()
    expect_fixture(other, names)

    write_passing_rows(other, [k1, duplicate, k2, k3])
    other.records = [k1, k2, k3]
    other.extract()
    expect_fixture(other, [names, expected_finding("GEN-10", TEST_LOCK,
                                                   "c: results names are not strictly ascending")])

    write_passing_rows(other, [k1, k2, k3])
    other.records = [k1, duplicate, record_edits(k2, states=99), record_edits(k3, transitions=99)]
    other.extract()
    expect_fixture(other, [names, values])
    print("self-test VEC-64: PASS")


def vec65(parent):
    fixture = Fixture(parent, "VEC-65", vector=65)
    short = "| [q](q/README.md) | t |"
    empty = "| [q](q/README.md) | t | |"
    prefix = "2032-03-04\uff1a5,678 \u914d\u7f6e"
    lock_path = "formal/q/source.lock"
    lfq = {"last_full_qualification": {"date": "2032-03-04", "configuration_count": 5678}}
    missing = expected_finding("GEN-21", TEST_INDEX, "index cell is missing for q", 3, cls="index")
    different = expected_finding("GEN-21", TEST_INDEX, "index cell does not start with the LFQ prefix for q",
                                 3, cls="index")
    fixture.put_json(lock_path, lfq, True)
    for row, expected in ((short, missing), (empty, different), (f"| [q](q/README.md) | t | {prefix} |", None)):
        fixture.put(TEST_INDEX, TEST_HEADER + row + "\n")
        expect_fixture(fixture, expected)
    (fixture.root / lock_path).unlink()
    fixture.put(TEST_INDEX, TEST_HEADER + short + "\n")
    expect_fixture(fixture)

    other = fixture.regression_view("ER-62-index")
    other.cfg["index"]["prefix"] = ""
    other.put_json(CONFIG_PATH, other.cfg)
    other.put_json(lock_path, lfq, True)
    other.put(TEST_INDEX, TEST_HEADER + empty + "\n")
    expect_fixture(other)
    other.put_json(lock_path, {}, True)
    other.put(TEST_INDEX, TEST_HEADER + short + "\n")
    expect_fixture(other, missing)
    other.put_json("formal/r/source.lock", lfq, True)
    linked = "| [q](q/README.md), [r](r/README.md) | t |"
    other.put(TEST_INDEX, TEST_HEADER + linked + "\n")
    expect_fixture(other, missing)
    other.cfg["index"]["prefix"] = TEST_PREFIX
    other.put_json(CONFIG_PATH, other.cfg)
    other.put_json(lock_path, lfq, True)
    other.put(TEST_INDEX, TEST_HEADER + linked + " old |\n")
    expect_fixture(other, different)
    other.put_json("formal/r/source.lock", {}, True)
    other.put(TEST_INDEX, TEST_HEADER + linked + f" {prefix} |\n")
    expect_fixture(other, expected_finding("GEN-21", TEST_INDEX, "index lock has no LFQ for r", 3, cls="index"))
    print("self-test VEC-65: PASS")


def vec76(parent):
    fixture = appendix_fixture(parent, 76)
    source = "<!--g:t1-->old<!--/g-->\n"
    # A canonical lock is also readable as narrative, so the same input works
    # when the index links the target and GEN-21 reads it for that link.
    content = {"assessment": source.rstrip("\n"),
               "last_full_qualification": {"date": "2032-05-06", "configuration_count": 1}}
    generated = (b'{\n  "assessment": "<!--g:t1-->1<!--/g-->",\n  "last_full_qualification": {\n'
                 b'    "configuration_count": 1,\n    "date": "2032-05-06"\n  }\n}\n')
    # No index template, so a missing body row is immaterial to rendering.
    fixture.templates(test_template())
    for row in ("", TEST_ROW, TEST_ROW.replace("parallel_backend/README.md", "other/README.md")):
        fixture.put(TEST_INDEX, TEST_HEADER + row)
        for pattern, is_lock in (
            ("formal/{model}/source.lock", False),
            ("formal/{model}/README.md", True),
            ("formal/parallel_backend/README.md", True),
            ("formal/{model}/../parallel_backend/README.md", True),
            ("formal/{model}_backend/README.md", True),
            ("formal/parallel{model}/README.md", True),
            ("{model}/parallel_backend/README.md", True),
            ("formal/{model}/{model}.md", False),
            ("formal/parallel-{model}/README.md", False),
            ("formal/{model}{model}/README.md", False),
        ):
            fixture.put_json(TEST_DOC, content, True)
            fixture.cfg["index"]["lock"] = pattern
            fixture.put_json(CONFIG_PATH, fixture.cfg)
            if is_lock:
                expect_input_error(fixture, "write", message="protected generation target")
            else:
                expect_fixture(fixture, None, "write", written={TEST_DOC: generated})
    print("self-test VEC-76: PASS")

    other = fixture.regression_view("ER-68-record-lock")
    other.cfg["gated"][0]["role"] = "record"
    other.cfg["index"]["lock"] = TEST_DOC + "/{model}/.."
    other.put_json(CONFIG_PATH, other.cfg)
    other.put(TEST_INDEX, TEST_HEADER)
    lock = {"assessment": source.rstrip("\n")}
    other.put_json(TEST_DOC, lock, True)
    expect_fixture(other, expected_region(2))
    expect_input_error(other, "write", message="protected generation target")
    other.cfg["index"]["lock"] = "formal/{model}/source.lock"
    other.put_json(CONFIG_PATH, other.cfg)
    expected = b'{\n  "assessment": "<!--g:t1-->1<!--/g-->"\n}\n'
    expect_fixture(other, None, "write", written={TEST_DOC: expected})


def vec79(parent):
    fixture = appendix_fixture(parent, 79)
    base = copy.deepcopy(fixture.cfg)
    fixture.fake_modules()
    journal = fixture.root / "journal.jsonl"
    out = fixture.root / "out.json"
    modes = (("check", ()), ("write", ()), ("extract", ("--journal", str(journal), "--out", str(out))))
    cases = (
        {"templates": TEST_CLAIMS},
        {"extract": "./" + TEST_CLAIMS},
        {"excerpts": [TEST_EV + "/excerpts.json", TEST_TEMPLATES]},
        {"templates": TEST_CLAIMS, "claims": None},
    )
    try:
        for change in cases:
            cfg = copy.deepcopy(base)
            cfg["evidence"].update(change)
            fixture.put_json(CONFIG_PATH, cfg)
            for mode, args in modes:
                if "claims" not in change:
                    expect_input_error(fixture, mode, args, "invalid config at evidence: shared path")
                elif mode == "extract":
                    expect_fixture(fixture, None, mode, *args, written=expected_extract(fixture))
                else:
                    expect_fixture(fixture, expected_finding("GEN-14", TEST_CLAIMS, "invalid template file"),
                                   mode, *args)
        fixture.put_json(CONFIG_PATH, base)
        cwd = Path.cwd()
        os.chdir(fixture.root)
        try:
            for mode, args in modes:
                written = expected_extract(fixture) if mode == "extract" else None
                expect_fixture(fixture, None, mode, *args, written=written)
                for options in (("--templates", TEST_CLAIMS), ("--claims", "x.json", "--templates", "./x.json")):
                    expect_input_error(fixture, mode, (*args, *options), "effective evidence entries share a path")

            other = fixture.regression_view("ER-71-effective")
            expect_input_error(other, args=("--excerpts", TEST_TEMPLATES),
                               message="effective evidence entries share a path")
            # The excerpt reader of this mode checks file presence, not excerpt data.
            extra_templates = TEST_EV + "/new-templates.json"
            other.put_json(extra_templates, {"schema": 1, "templates": []})
            expect_fixture(other, None, "check", "--excerpts", TEST_TEMPLATES, "--templates", extra_templates)
        finally:
            os.chdir(cwd)
    finally:
        clear_fake_modules()
    print("self-test VEC-79: PASS")


def self_test():
    runs = FixtureRuns()
    Fixture.runbook = runs
    try:
        with tempfile.TemporaryDirectory() as tmp:
            parent = Path(tmp)
            pairs = rule_fixtures(parent)
            count = vector_tests(parent)
            interface_tests(parent)
            round_three_tests(parent)
            count += round_four_vectors(parent)
            round_four_tests(parent)
            count += round_five_vectors(parent)
            review_fixtures(parent)
            vec47(parent)
            vec48()
            vec49(parent)
            vec51(parent)
            count += 4
            round_seven_fixtures(parent)
            vec52(parent)
            vec53(parent)
            vec54(parent)
            count += 3
            external_options_fixtures(parent)
            write_boundary_fixtures(parent)
            extract_scope_fixtures(parent)
            restored_coverage(parent)
            vec58(parent)
            json_types_fixtures(parent)
            vec63(parent)
            vec64(parent)
            vec65(parent)
            count += 4
            vec76(parent)
            vec79(parent)
            count += 2
            rules = {"GEN-10", "GEN-11", "GEN-12", "GEN-13", "GEN-14", "GEN-15", "GEN-17", "GEN-18",
                     "GEN-20", "GEN-21", "GEN-30", "GEN-31", "GEN-32", "GEN-51"}
            inventory = pairs.verify_inventory(rules)
            runs.verify()
    except Exception as exc:
        note(f"self-test FAIL: {exc}")
        return 1
    finally:
        Fixture.runbook = None
    pair_counts = dict(sorted(pairs.count.items()))
    for rule in pair_counts:
        print(f"self-test {rule}: positive PASS, negative PASS")
    total = sum(pair_counts.values())
    print("self-test inventory per rule: " + ", ".join(f"{rule}={n}" for rule, n in inventory.items()))
    print("self-test pairs per rule: " + ", ".join(f"{rule}={n}" for rule, n in pair_counts.items()))
    print(f"self-test: {count} vectors, {total} planted fixtures and {total} passing twins, {len(REGRESSIONS)} regression fixtures")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
