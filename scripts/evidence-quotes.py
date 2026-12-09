#!/usr/bin/env python3
"""Check quotations, correction prompts, and excerpt provenance."""

import sys

sys.dont_write_bytecode = True
if hasattr(sys, "set_int_max_str_digits"):
    sys.set_int_max_str_digits(0)

import argparse
import hashlib
import io
import json
import re
import tempfile
import unicodedata
from bisect import bisect_right
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

TOOL = "evidence-quotes"
CONFIG = "formal/evidence/parallel_backend/config.json"
SEP = " \t\n\v\f\r"
WORDS = re.compile(r"[^ \t\n\v\f\r]+")
PREFIX = re.compile(r"[ >]*")
LIST = re.compile(r"(?:[-*+]|[0-9]+[.)]) +")
HEADING = re.compile(r"#{1,6} ")
FENCE = re.compile(r"`{3,}|~{3,}")
TEMPLATE_ID = r"[a-z][a-z0-9-]*"
BLOCK_MARK = re.compile(r"<!-- gen:(begin|end) (" + TEMPLATE_ID + r") -->")
INLINE_MARK = re.compile(r"<!--g:(" + TEMPLATE_ID + r")-->|<!--/g-->")
DOC_ID = r"[A-Z][A-Za-z0-9]*(?:-[A-Za-z0-9]+)*"
EXCERPT_ID = DOC_ID + r":[0-9]+(?:-[0-9]+)?(?:#[a-z0-9]+)?"
CITED_LINES = re.compile(r"(" + DOC_ID + r"):([0-9]+)(?:-([0-9]+))?(?:#[a-z0-9]+)?")
SIGNED = re.compile(r"\[signed:(" + EXCERPT_ID + r")\]")
CLAIM = re.compile(r"\[claim:([A-Z]{2,4}-[0-9]{4})\]")
QUOTE_EVENTS = re.compile(r"\u201c|\u201d|\[signed:")
REDACT_NAME = r"[a-z][a-z0-9-]*"
REDACTION = re.compile(r"\[redacted:(" + REDACT_NAME + r")\]")
AUTHORITY = {"user-signed", "owner-signed", "owner-accepted", "recorded", "finding", "record"}
TOKEN_TRIM = "()[]{}.,;:!?\"'*_`\u2018\u2019\u201c\u201d"
FOLD_QUOTES = str.maketrans("\u2018\u2019\u201c\u201d", "''\"\"")
SENT_END = re.compile(r"""[.?!][)"'\u2019\u201d*_`]*(?=[ \t\n\v\f\r]|$)""")
ABBREVIATIONS = {"e.g.", "i.e.", "cf.", "vs.", "etc.", "approx."}
PLACEHOLDER = "\ufffc"
NUMBER = re.compile(r"(?:[0-9]{1,3}(?:,[0-9]{3})+|[0-9]+)")
RATIO = re.compile(r"[0-9][0-9,]*/[0-9][0-9,]*")
FIGURE = re.compile(r"(?:[0-9]{1,3}(?:,[0-9]{3})*|[0-9]+)(?:\.[0-9]+)?|[0-9]+:[0-9]{2}:[0-9]{2}")


class InputError(Exception):
    """The arguments or a required input cannot be used."""


def sha(data):
    return hashlib.sha256(data).hexdigest()


def lines_of(text):
    lines = text.split("\n")
    if lines[-1] == "":
        lines.pop()
    return [line[:-1] if line.endswith("\r") else line for line in lines]


def normalize(text):
    text = unicodedata.normalize("NFC", text).translate(FOLD_QUOTES)
    lines = text.split("\n")
    text = "\n".join([lines[0]] + [PREFIX.sub("", line, count=1) for line in lines[1:]])
    return " ".join(WORDS.findall(text.replace("\\|", "|")))


def reduce_word(word):
    word = word.strip(TOKEN_TRIM)
    if word.endswith(("'s", "\u2019s")):
        word = word[:-2]
    return word.lower()


@dataclass
class Block:
    kind: str
    first: int
    lines: list
    cuts: list
    depth: int

    @property
    def last(self):
        return self.first + len(self.lines) - 1

    def scopes(self):
        if self.kind.endswith(" row"):
            raw = self.lines[0]
            col = self.cuts[0] + 1
            row = raw[self.cuts[0]:].rstrip(" ")
            cells = row[1:-1] if row.endswith("|") and not row.endswith("\\|") else row[1:]
            for cell in re.split(r"(?<!\\)\|", cells):
                text = cell.lstrip(SEP)
                # A cell's first word need not be first on the physical line.
                head = raw[:col + len(cell) - len(text)]
                yield Scope.single(text.rstrip(SEP), self.first, line_head=head)
                col += len(cell) + 1
        else:
            yield Scope.from_lines(self.lines, self.cuts, self.first)


@dataclass
class Scope:
    text: str
    raw: str
    offsets: list
    starts: list
    first: int
    fixed_line: bool = False
    line_head: str = ""

    @classmethod
    def single(cls, text, first, line_head=""):
        return cls(text, text, range(len(text)), [0], first, line_head=line_head)

    @classmethod
    def from_lines(cls, lines, cuts, first, fixed_line=False):
        parts, offsets, starts = [], [], []
        offset = 0
        for line, cut in zip(lines, cuts):
            if parts:
                offsets.append(offset - 1)
            starts.append(offset)
            parts.append(line[cut:])
            offsets.extend(range(offset + cut, offset + len(line)))
            offset += len(line) + 1
        return cls("\n".join(parts), "\n".join(lines), offsets, starts, first, fixed_line)

    @classmethod
    def json_paragraph(cls, text, line):
        lines = lines_of(text)
        cuts = [PREFIX.match(item).end() for item in lines]
        return cls.from_lines(lines, cuts, line, fixed_line=True)

    def sentence_text(self):
        return self.text.replace("\n", " ") if len(self.starts) > 1 else self.text

    def at(self, offset):
        if self.fixed_line:
            return self.first
        return self.first + bisect_right(self.starts, self.offsets[offset]) - 1

    def raw_spans(self, start, end):
        """Project a span without including prefixes removed from later lines."""
        a = previous = self.offsets[start]
        for i in range(start + 1, end):
            offset = self.offsets[i]
            if offset != previous + 1:
                yield a, previous + 1
                a = offset
            previous = offset
        yield a, previous + 1

    def one_line(self, start, end):
        return self.text.find("\n", start, end) == -1


def markdown_blocks(lines):
    blocks = []
    idx = 0
    while idx < len(lines):
        line = lines[idx]
        prefix = PREFIX.match(line).group()
        text = line[len(prefix):]
        depth = prefix.count(">")
        cut = len(prefix)
        fence = FENCE.match(text)
        heading = HEADING.match(text)
        item = LIST.match(text)
        if fence:
            delimiter = fence.group()
            end = idx + 1
            while end < len(lines):
                if lines[end][PREFIX.match(lines[end]).end():].startswith(delimiter):
                    end += 1
                    break
                end += 1
            blocks.append(Block("fence", idx + 1, lines[idx:end], [], depth))
            idx = end
            continue
        if BLOCK_MARK.fullmatch(text.rstrip(SEP)):
            kind = "marker"
        elif heading:
            kind, cut = "heading", cut + heading.end()
        elif text.startswith("|"):
            kind = "body row"
        elif not text:
            kind = "blank"
        elif item:
            kind, cut = "list item", cut + item.end()
        elif blocks and blocks[-1].kind in ("paragraph", "list item") and blocks[-1].depth == depth:
            blocks[-1].lines.append(line)
            blocks[-1].cuts.append(cut)
            idx += 1
            continue
        else:
            kind = "paragraph"
        block = Block(kind, idx + 1, [line], [cut], depth)
        if kind == "body row" and all(
            set(cell.text) <= set("-: ") for cell in block.scopes()
        ):
            block.kind = "separator row"
            if blocks and blocks[-1].kind == "body row":
                blocks[-1].kind = "header row"
        blocks.append(block)
        idx += 1
    return blocks


def block_regions(blocks):
    """Yield the matched GEN-01 marker pairs outside fences."""
    opening = None
    for block in blocks:
        if block.kind != "marker":
            continue
        line = block.lines[0]
        prefix = prefix_of(line)
        direction, name = BLOCK_MARK.fullmatch(line[len(prefix):].rstrip(SEP)).groups()
        if direction == "begin":
            opening = (block.first, name)
        else:
            if opening and opening[1] == name:
                yield opening[0], block.first
            opening = None


def prefix_of(line):
    return PREFIX.match(line).group()


@dataclass
class Quote:
    start: int
    end: int
    ident: str
    inner: str = None


@dataclass
class Scan:
    inline: list
    markers: list
    quotes: list
    syntax: list
    claims: list

    def placeholders(self):
        return (
            self.inline
            + [(q.start, q.end) for q in self.quotes]
            + [m.span() for m in self.claims]
        )


def inline_regions(scope):
    regions, markers = [], []
    opener = None
    for marker in INLINE_MARK.finditer(scope.text):
        markers.append(marker.span())
        if marker[1] is not None:
            opener = marker.start()
        else:
            if opener is not None and scope.one_line(opener, marker.end()):
                regions.append((opener, marker.end()))
            opener = None
    return regions, markers


def scan_scope(scope, recognize_markers=True):
    text = scope.text
    inline, markers = inline_regions(scope) if recognize_markers else ([], [])
    quotes, syntax = [], []
    opening = None
    skip = 0
    for m in QUOTE_EVENTS.finditer(text):
        pos = m.start()
        if pos < skip:
            continue
        if m.group() == "\u201c":
            if opening is None:
                opening = pos
            else:
                syntax.append((pos, "opening mark inside a quotation"))
        elif m.group() == "\u201d":
            if opening is None:
                syntax.append((pos, "closing mark without an opening mark"))
                continue
            token_at = pos + 1
            while token_at < len(text) and text[token_at] in SEP:
                token_at += 1
            token = SIGNED.match(text, token_at)
            if not token:
                syntax.append((pos, "closing mark without a signed token"))
            else:
                quotes.append(Quote(opening, token.end(), token[1], text[opening + 1:pos]))
                skip = token.end()
            opening = None
        else:
            token = SIGNED.match(text, pos)
            if not token:
                syntax.append((pos, "malformed signed token"))
    if opening is not None:
        syntax.append((opening, "opening mark without a closing mark"))

    starts = [a for a, _ in inline]
    for quote in quotes:
        i = bisect_right(starts, quote.end - 1) - 1
        if i >= 0 and inline[i][1] > quote.start:
            syntax.append((quote.start, "quotation overlaps a generated region"))

    pointers = []
    cursor = 0
    for token in SIGNED.finditer(text):
        while cursor < len(quotes) and quotes[cursor].end <= token.start():
            cursor += 1
        if cursor == len(quotes) or token.end() <= quotes[cursor].start:
            pointers.append(Quote(token.start(), token.end(), token[1]))
    quotes.extend(pointers)
    quotes.sort(key=lambda q: q.start)
    syntax.sort()
    # ER-26 licenses any claim-regex match in the scanned block.
    return Scan(inline, markers, quotes, syntax, list(CLAIM.finditer(text)))


def mask_text(text, spans):
    """Return LEX-14 text and original ranges for every resulting character."""
    marker = PLACEHOLDER
    while marker in text:
        marker += PLACEHOLDER
    parts, origins = [], []
    previous = 0
    merged = []
    for a, b in sorted(spans):
        if merged and a < merged[-1][1]:
            merged[-1] = (merged[-1][0], max(b, merged[-1][1]))
        else:
            merged.append((a, b))
    for a, b in merged:
        parts.extend((text[previous:a], marker))
        origins.extend((i, i + 1) for i in range(previous, a))
        origins.extend([(a, b)] * len(marker))
        previous = b
    parts.append(text[previous:])
    origins.extend((i, i + 1) for i in range(previous, len(text)))
    return "".join(parts), origins, marker


@dataclass
class Sentence:
    masked: str
    unit: str
    first: int
    last: int
    placeholder: str


def sentences(scope, spans=(), heading=False):
    original = scope.sentence_text()
    text, origins, marker = mask_text(original, spans)

    def sentence(a, b):
        chunk = text[a:b]
        start = a + len(chunk) - len(chunk.lstrip(SEP))
        end = a + len(chunk.rstrip(SEP))
        if start < end:
            ostart, oend = origins[start][0], origins[end - 1][1]
            return Sentence(text[start:end], original[ostart:oend],
                            scope.at(ostart), scope.at(oend - 1), marker)
        return None

    if heading:
        item = sentence(0, len(text))
        if item is not None:
            yield item
        return

    ends = iter(SENT_END.finditer(text))
    terminator = next(ends, None)
    start = 0
    for n, word in enumerate(WORDS.finditer(text)):
        while terminator and terminator.start() < word.end():
            reduced = word.group().lstrip("([\"'*_`").lower()
            if not (
                reduced in ABBREVIATIONS or re.fullmatch(r"[a-z]\.", reduced)
                or (n == 0 and re.fullmatch(r"[0-9]+\.", reduced))
            ):
                item = sentence(start, terminator.end())
                if item is not None:
                    yield item
                start = terminator.end()
            terminator = next(ends, None)
    item = sentence(start, len(text))
    if item is not None:
        yield item


def reduced_words(text, marker=None):
    return [(word, None if marker and marker in word else reduce_word(word)) for word in WORDS.findall(text)]


def pattern_hits(text, patterns, marker=None):
    words = reduced_words(text, marker)
    kept = [i for i, (_, token) in enumerate(words) if token != ""]
    tokens = [words[i][1] for i in kept]
    # Empty reductions are free in the window, but a clause mark on one
    # of their original words still stops the window.
    clause = [0]
    for word, _ in words:
        clause.append(clause[-1] + word.rstrip("*_`").endswith((",", ";", ":", ")")))

    def number(token):
        return token is not None and (token in patterns["number_words"] or NUMBER.fullmatch(token))

    def window(start, limit, nouns):
        for i in range(start + 1, min(len(tokens), start + 2 + limit)):
            if clause[kept[i]] != clause[kept[start]]:
                break
            if tokens[i] is not None and tokens[i] in nouns:
                return True
        return False

    scope = count = figure = False
    figure_nouns = {n.lower() for n in patterns["figure_nouns"]}
    for i, token in enumerate(tokens):
        if token is None:
            continue
        if token in patterns["quantifiers"] and window(i, patterns["scope_window"], patterns["entities"]):
            scope = True
        if number(token):
            if window(i, patterns["count_window"], patterns["count_nouns"]):
                count = True
            if tokens[i + 1:i + 2] == ["of"]:
                second = i + 2 + (tokens[i + 2:i + 3] == ["the"])
                if second < len(tokens) and number(tokens[second]):
                    if window(second, patterns["scope_window"], patterns["entities"]):
                        scope = True
        if RATIO.fullmatch(token):
            count = True
        if re.fullmatch(r"[0-9a-f]{12,64}", token) and re.search(r"[0-9]", token) and re.search(r"[a-f]", token):
            figure = True
        if FIGURE.fullmatch(token) and i + 1 < len(tokens):
            if tokens[i + 1] is not None and tokens[i + 1] in figure_nouns:
                figure = True
    return scope, count, figure


def word_classes(text, quotes=(), inline=(), inline_markers=(), whole=None, line_head=""):
    """BUD-02 by offsets. For QUO-13 all syntactically complete ids are known."""
    content = []
    for a, b in inline:
        opening_end = text.index("-->", a, b) + 3
        closing_start = b - len("<!--/g-->")
        content.append((opening_end, closing_start))

    def covered(a, b, intervals):
        return sum(max(0, min(b, y) - max(a, x)) for x, y in intervals)

    def first_word(a):
        last_break = text.rfind("\n", 0, a)
        preceding = text[last_break + 1:a]
        if last_break == -1:
            preceding = line_head + preceding
        return not preceding[PREFIX.match(preceding).end():].strip(SEP)

    for word in WORDS.finditer(text):
        a, b = word.span()
        value = word.group()
        marked = covered(a, b, inline_markers)
        generated = covered(a, b, content)
        if whole is not None:
            yield whole
        elif marked == b - a:
            yield "marker"
        elif generated and generated + marked == b - a:
            yield "generated"
        elif any(a < y and b > x for x, y in quotes):
            yield "quoted"
        elif SIGNED.fullmatch(value.lstrip("(").rstrip(".,;:)")) or CLAIM.fullmatch(
            value.lstrip("(").rstrip(".,;:)")
        ):
            yield "citation"
        elif re.fullmatch(r"[|>#*+=~:-]+", value) or (
            re.fullmatch(r"[0-9]+[.)]", value) and first_word(a)
        ):
            yield "markup"
        else:
            yield "hand"


def residual_count(scope, scan):
    return sum(k == "hand" for k in scope_word_classes(scope, scan))


def scope_word_classes(scope, scan):
    quotes = [span for q in scan.quotes if q.inner is not None for span in scope.raw_spans(q.start, q.end)]
    inline = [span for a, b in scan.inline for span in scope.raw_spans(a, b)]
    markers = [span for a, b in scan.markers for span in scope.raw_spans(a, b)]
    return word_classes(scope.raw, quotes, inline, markers, line_head=scope.line_head)


def text_field(value):
    return value.replace("\n", r"\n").replace("\r", r"\r")


class Reporter:
    def __init__(self, root):
        self.root = self.resolve(root)
        self.findings = []
        self.notes = []

    @staticmethod
    def resolve(value):
        try:
            return Path(value).resolve()
        except RuntimeError as exc:
            raise InputError("cannot resolve input path") from exc

    def path(self, value):
        try:
            return self.resolve(value).relative_to(self.root).as_posix()
        except ValueError:
            return str(value).replace("\\", "/")

    def add(self, rule, path, line, message, ident=None, end=None):
        self.findings.append({
            "class": "quotation", "end_line": line if end is None else end, "id": ident,
            "line": line, "message": message, "path": path, "rule": rule, "tool": TOOL, "unit": None,
        })

    def emit(self, fmt, out, err):
        keys = ("path", "line", "end_line", "rule", "id", "message")
        for finding in sorted(self.findings, key=lambda f: tuple(f[k] if f[k] is not None else "" for k in keys)):
            if fmt == "json":
                print(json.dumps(finding, sort_keys=True), file=out)
            else:
                path = text_field(finding["path"])
                message = text_field(finding["message"])
                print(f"{path}:{finding['line']}: {finding['rule']} {message}", file=out)
        for note in self.notes:
            print(f"[{TOOL}] {note}", file=err)
        summary = f"{len(self.findings)} finding(s)" if self.findings else "clean"
        print(f"[{TOOL}] {summary}", file=err)
        return int(bool(self.findings))


def read_file(file, label):
    try:
        raw = Path(file).read_bytes()
        return raw, raw.decode("utf-8")
    except (OSError, UnicodeError, ValueError) as exc:
        raise InputError(f"cannot read UTF-8 input {label!r}") from exc


def parse_json(text):
    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError("duplicate JSON key")
            result[key] = value
        return result

    def not_json(value):
        raise ValueError(f"{value} is not JSON")

    return json.loads(text, object_pairs_hook=unique, parse_constant=not_json)


def read_json(file, label):
    raw, text = read_file(file, label)
    try:
        return raw, text, parse_json(text)
    except (ValueError, RecursionError) as exc:
        raise InputError(f"invalid JSON in {label!r}") from exc


def keys(value, names):
    return isinstance(value, dict) and value.keys() == set(names.split())


def schema_one(value):
    return type(value) is int and value == 1


def strings(value):
    return isinstance(value, list) and all(isinstance(x, str) for x in value)


def nonnegative(value):
    return type(value) is int and value >= 0


def relative_path(value):
    return (
        isinstance(value, str) and bool(value) and not value.startswith("/")
        and not re.match(r"^[A-Za-z]:", value) and "\\" not in value
        and "\0" not in value and ".." not in value.split("/")
    )


def load_config(file, label):
    _, _, cfg = read_json(file, label)

    def require(condition, section):
        if not condition:
            raise InputError(f"invalid configuration section {section} in {label!r}")

    require(keys(cfg, "schema package gated exempt records evidence index budget limits patterns pointers quotation"),
            "top-level keys")
    require(schema_one(cfg["schema"]) and relative_path(cfg["package"]), "schema or package")
    require(isinstance(cfg["gated"], list) and all(
        keys(item, "path role") and relative_path(item["path"])
        and item["role"] in ("narrative", "procedure", "record", "lock") for item in cfg["gated"]
    ), "gated")
    require(strings(cfg["exempt"]) and all(map(relative_path, cfg["exempt"])), "exempt")

    expected = {
        "records": "lock results sensitivity",
        "evidence": "claims excerpts templates extract",
        "index": "path link_suffix lock cell prefix",
        "budget": "status package_max file_max count_markup count_registry count_templates net_basis",
        "limits": "claim_max_words procedure_residual_max",
        "patterns": "quantifiers entities scope_window count_nouns count_window figure_nouns number_words",
        "pointers": "repo_targets excerpt_authorities number_authorities",
        "quotation": "quotable rule_authorities",
    }
    for section, names in expected.items():
        require(keys(cfg[section], names), section)

    require(all(map(relative_path, cfg["records"].values())), "records")
    for name, value in cfg["evidence"].items():
        require(value is None or (
            strings(value) and all(map(relative_path, value)) if name == "excerpts" else relative_path(value)
        ), "evidence")
    index = cfg["index"]
    require(relative_path(index["path"]) and relative_path(index["lock"]) and nonnegative(index["cell"])
            and all(isinstance(index[k], str) for k in ("link_suffix", "prefix")), "index")
    budget = cfg["budget"]
    require(budget["status"] in ("proposed", "confirmed") and budget["net_basis"] in ("all", "budget")
            and nonnegative(budget["package_max"]) and isinstance(budget["file_max"], dict)
            and all(relative_path(k) and nonnegative(v) for k, v in budget["file_max"].items())
            and all(type(budget[k]) is bool for k in ("count_markup", "count_registry", "count_templates")),
            "budget")
    require(all(map(nonnegative, cfg["limits"].values())), "limits")
    patterns = cfg["patterns"]
    require(all(strings(patterns[k]) for k in ("quantifiers", "entities", "count_nouns", "figure_nouns"))
            and all(nonnegative(patterns[k]) for k in ("scope_window", "count_window"))
            and isinstance(patterns["number_words"], dict)
            and all(map(nonnegative, patterns["number_words"].values())), "patterns")
    require(all(map(strings, cfg["pointers"].values())), "pointers")
    for section, names in (("quotable", "gated prompt"), ("rule_authorities", "procedure assertion")):
        mapping = cfg["quotation"][section]
        require(keys(mapping, names) and all(strings(v) and set(v) <= AUTHORITY for v in mapping.values()),
                f"quotation.{section}")
    return cfg


def effective_evidence(args, cfg, reporter):
    result = {}
    for key, entry in cfg["evidence"].items():
        override = getattr(args, key)
        if override is not None:
            value = override
        elif key == "excerpts":
            value = [Path(args.root) / name for name in (entry or [])]
        else:
            value = Path(args.root) / entry if entry else None
        if not value:
            if args.strict:
                raise InputError(f"missing effective evidence entry {key}")
            reporter.notes.append(f"no {key} evidence")
        else:
            for file in value if key == "excerpts" else (value,):
                if not Path(file).is_file():
                    raise InputError(f"missing evidence file {reporter.path(file)!r}")
        result[key] = value
    return result


class EntryLines:
    def __init__(self, text):
        self.lines = lines_of(text)
        self.ranks = Counter()
        self.cache = {}

    def ident(self, value):
        if not isinstance(value, str):
            return 1
        if value not in self.cache:
            target = '"id": "' + value + '"'
            self.cache[value] = [
                i for i, line in enumerate(self.lines, 1) for _ in range(line.count(target))
            ]
        rank = self.ranks[value]
        self.ranks[value] += 1
        matches = self.cache[value]
        return matches[rank] if rank < len(matches) else 1

    def term(self, value):
        if not isinstance(value, str):
            return 1
        target = '"term": "' + value + '"'
        return next((i for i, line in enumerate(self.lines, 1) if target in line), 1)


@dataclass
class Document:
    ident: str
    authority: str
    digest: str
    mutable: bool
    aliases: list
    path: str
    line: int


@dataclass
class Excerpt:
    ident: str
    document: str
    statement: str
    normalized: str
    redactions: list
    start: str
    end: str
    path: str
    line: int


class Registry:
    def __init__(self, files, reporter, log_digests=False):
        self.documents = {}
        self.excerpts = {}
        self.by_text = {}
        self.terms = []
        seen_docs, seen_excerpts = set(), set()
        pending, pending_terms = [], []

        def entry_ids(items, locations):
            for obj in items:
                ident = string_or_none(obj.get("id")) if isinstance(obj, dict) else None
                yield locations.ident(ident), ident, obj

        def report_repeat(seen, ident, kind, path, line):
            if ident is not None:
                if ident in seen:
                    reporter.add("QUO-03", path, line, f"duplicate {kind} id", ident)
                seen.add(ident)

        for file in files:
            path = reporter.path(file)
            raw, text = read_file(file, path)
            if log_digests:
                reporter.notes.append(f"sha256 {path!r} {sha(raw)}")
            try:
                data = parse_json(text)
            except (ValueError, RecursionError):
                reporter.add("QUO-03", path, 1, "invalid excerpt registry JSON")
                continue
            if not (
                keys(data, "schema documents excerpts terms") and schema_one(data["schema"])
                and all(isinstance(data[k], list) for k in ("documents", "excerpts", "terms"))
            ):
                reporter.add("QUO-03", path, 1, "invalid excerpt registry structure or schema")
                continue
            locations = EntryLines(text)
            # Assign the textual occurrence ranks before validating by kind.
            ranked = {
                kind: list(entry_ids(items, locations)) for kind, items in data.items()
                if kind in ("documents", "excerpts")
            }
            for line, ident, obj in ranked["documents"]:
                report_repeat(seen_docs, ident, "document", path, line)
                if not (
                    keys(obj, "id title authority sha256 mutable aliases") and isinstance(ident, str)
                    and re.fullmatch(DOC_ID, ident) and isinstance(obj["title"], str)
                    and isinstance(obj["authority"], str) and obj["authority"] in AUTHORITY
                    and isinstance(obj["sha256"], str) and re.fullmatch(r"[0-9a-fA-F]{64}", obj["sha256"])
                    and type(obj["mutable"]) is bool and strings(obj["aliases"])
                ):
                    reporter.add("QUO-03", path, line, "invalid document entry", ident)
                    continue
                if ident in self.documents:
                    continue
                self.documents[ident] = Document(
                    ident, obj["authority"], obj["sha256"].lower(), obj["mutable"], obj["aliases"], path, line
                )
            pending.extend((path, line, ident, obj) for line, ident, obj in ranked["excerpts"])
            pending_terms.extend(
                (path, locations.term(obj.get("term") if isinstance(obj, dict) else None), obj)
                for obj in data["terms"]
            )
        for path, line, ident, obj in pending:
            report_repeat(seen_excerpts, ident, "excerpt", path, line)
            span = CITED_LINES.fullmatch(ident) if isinstance(ident, str) else None
            if not (
                (keys(obj, "id statement text text_sha256") or keys(obj, "id statement text text_sha256 redactions"))
                and span and obj["statement"] in ("normative", "descriptive")
                and isinstance(obj["text"], str) and isinstance(obj["text_sha256"], str)
                and strings(obj.get("redactions", []))
            ):
                reporter.add("QUO-03", path, line, "invalid excerpt entry", ident)
                continue
            if ident in self.excerpts:
                continue
            doc, first, last = span.groups()
            if doc not in self.documents:
                reporter.add("QUO-03", path, line, "excerpt document is not registered", ident)
                continue
            normalized = normalize(obj["text"])
            try:
                digest = sha(normalized.encode("utf-8"))
            except UnicodeError:
                reporter.add("QUO-03", path, line, "excerpt text is not valid Unicode", ident)
                continue
            if digest != obj["text_sha256"]:
                reporter.add("QUO-03", path, line, "excerpt text digest differs", ident)
            names = obj.get("redactions", [])
            declared = set(names)
            placeholders = set(REDACTION.findall(obj["text"]))
            if declared != placeholders:
                reporter.add("QUO-03", path, line, "redaction names do not match the placeholders", ident)
                continue
            self.excerpts[ident] = Excerpt(
                ident, doc, obj["statement"], normalized, names, first, last or first, path, line
            )
            self.by_text.setdefault(normalized, []).append(ident)
        for path, line, obj in pending_terms:
            if not (
                keys(obj, "term excerpts") and isinstance(obj["term"], str) and strings(obj["excerpts"])
            ):
                reporter.add("QUO-03", path, line, "invalid term entry")
            elif any(ident not in self.excerpts for ident in obj["excerpts"]):
                reporter.add("QUO-03", path, line, "term refers to an unregistered excerpt")
            else:
                term = obj["term"]
                if len(WORDS.findall(term)) > 1:
                    tokens = split_hyphens(term)
                    if tokens:
                        self.terms.append((tokens, set(obj["excerpts"])))
        self.aliases = [
            tuple(split_hyphens(alias)) for doc in self.documents.values() for alias in doc.aliases
        ]


def string_or_none(value):
    return value if isinstance(value, str) else None


def split_hyphens(text, strip_extension=False, marker=None):
    result = []
    for _, token in reduced_words(text, marker):
        if token is None:
            result.append(None)
        elif token:
            if strip_extension and token.endswith(".md"):
                token = token[:-3]
            result.extend(token.split("-"))
    return result


def has_phrase(tokens, phrase, plurals=False):
    width = len(phrase)
    if not width:
        return False
    endings = (phrase[-1], phrase[-1] + "s", phrase[-1] + "es") if plurals else (phrase[-1],)
    return any(
        tuple(tokens[i:i + width - 1]) == tuple(phrase[:-1]) and tokens[i + width - 1] in endings
        for i in range(len(tokens) - width + 1)
    )


class QuoteCheck:
    def __init__(self, config, registry, reporter):
        self.config = config
        self.registry = registry
        self.reporter = reporter
        self.verbatim = set()
        self.numeric_excerpts = {}

    def needs_generation(self, excerpt):
        if excerpt.ident not in self.numeric_excerpts:
            scope = Scope.single(excerpt.normalized, 1)
            self.numeric_excerpts[excerpt.ident] = any(
                any(pattern_hits(sentence.unit, self.config["patterns"]))
                for sentence in sentences(scope)
            )
        return self.numeric_excerpts[excerpt.ident]

    def check_citation(self, path, scope, quote, context):
        excerpt = self.registry.excerpts.get(quote.ident)
        line, end = scope.at(quote.start), scope.at(quote.end - 1)

        def add(rule, message):
            self.reporter.add(rule, path, line, message, quote.ident, end)

        if excerpt is None:
            add("QUO-05", f"unknown excerpt {quote.ident}")
            return
        document = self.registry.documents[excerpt.document]
        if quote.inner is not None:
            normalized = normalize(quote.inner)
            if normalized == excerpt.normalized:
                self.verbatim.add(quote.ident)
            else:
                matches = self.registry.by_text.get(normalized)
                if matches:
                    add("QUO-08", "quotation matches " + ", ".join(sorted(matches)) + f", not {quote.ident}")
                else:
                    add("QUO-06", f"quotation differs from {quote.ident}")
            allowed = self.config["quotation"]["rule_authorities"].get(context, ())
            if context != "prompt" and not (
                excerpt.statement == "normative" and document.authority in allowed
            ) and self.needs_generation(excerpt):
                add("QUO-07", f"generate the scope, count or figure rather than quoting {quote.ident}")
        quotable = self.config["quotation"]["quotable"]["prompt" if context == "prompt" else "gated"]
        if document.authority not in quotable:
            add("QUO-09", f"{document.authority} is not a permitted authority for {quote.ident} in this context")

    def check_block(self, path, scopes, first, last, kind, context):
        scans = [(scope, scan_scope(scope, recognize_markers=context != "assertion")) for scope in scopes]
        mask = []
        has_claim = False
        quoted = set()
        for scope, scan in scans:
            for pos, reason in scan.syntax:
                self.reporter.add("QUO-04", path, scope.at(pos), reason)
            for quote in scan.quotes:
                self.check_citation(path, scope, quote, context)
                if quote.inner is not None:
                    quoted.add(quote.ident)
            has_claim |= bool(scan.claims)
            masked, _, marker = mask_text(scope.text, scan.placeholders())
            mask.append((masked, marker))

        def add(rule, message):
            self.reporter.add(rule, path, first, message, end=last)

        if not has_claim:
            tokens = [split_hyphens(text, marker=marker) for text, marker in mask]
            if any(
                not quoted.intersection(ids) and any(has_phrase(seq, term, True) for seq in tokens)
                for term, ids in self.registry.terms
            ):
                add("QUO-11", "registered term without its quotation or a claim citation")
            if not quoted:
                aliases = [split_hyphens(text, strip_extension=True, marker=marker) for text, marker in mask]
                if any("signed" in seq for seq in tokens) or any(
                    has_phrase(seq, alias) for seq in aliases for alias in self.registry.aliases
                ):
                    add("QUO-12", "signed attribution without a quotation or a claim citation")

        if context == "procedure" and kind in ("paragraph", "list item", "body row"):
            limit = self.config["limits"]["procedure_residual_max"]
            maximum = max((residual_count(scope, scan) for scope, scan in scans), default=0)
            if maximum > limit:
                add("QUO-13", f"{maximum} hand-written words exceed the procedure limit of {limit}")

    def check_markdown(self, path, text, context):
        blocks = markdown_blocks(lines_of(text))
        regions = iter(block_regions(blocks))
        region = next(regions, None)
        for block in blocks:
            while region and region[1] < block.first:
                region = next(regions, None)
            if block.kind in ("blank", "marker", "fence", "separator row"):
                continue
            if region and region[0] < block.first < region[1]:
                continue
            self.check_block(path, block.scopes(), block.first, block.last, block.kind, context)

    def check_string(self, path, text, line, context):
        self.check_block(path, (Scope.json_paragraph(text, line),), line, line, "paragraph", context)


def lock_texts(raw, path):
    try:
        lock = parse_json(raw)
        top = lock["assessment"]
        nested = lock["last_full_qualification"]["assessment"]
        if isinstance(top, str) and isinstance(nested, str) and raw == json.dumps(
            lock, indent=2, sort_keys=True
        ) + "\n":
            lines = lines_of(raw)
            top_line = next(i for i, line in enumerate(lines, 1) if line.startswith('  "assessment": '))
            nested_line = next(i for i, line in enumerate(lines, 1) if line.startswith('    "assessment": '))
            return ((top_line, top), (nested_line, nested))
    except (ValueError, KeyError, TypeError, RecursionError, StopIteration):
        pass
    raise InputError(f"invalid runner lock {path!r}")


def check_gated(checker, root, evidence):
    reporter = checker.reporter
    for entry in checker.config["gated"]:
        file = Path(root) / entry["path"]
        path = reporter.path(file)
        try:
            file.stat()
        except FileNotFoundError:
            continue
        _, text = read_file(file, path)
        if entry["role"] == "lock":
            for loc, assessment in lock_texts(text, path):
                checker.check_string(path, assessment, loc, "lock")
        else:
            checker.check_markdown(path, text, entry["role"])
    if evidence["claims"] is None:
        return
    file = evidence["claims"]
    path = reporter.path(file)
    _, text, data = read_json(file, path)
    if not isinstance(data, dict) or not isinstance(data.get("claims"), list):
        raise InputError(f"invalid claims input {path!r}")
    locations = EntryLines(text)
    for claim in data["claims"]:
        if not isinstance(claim, dict) or claim.get("status") not in ("active", "retired"):
            raise InputError(f"invalid claim entry in {path!r}")
        line = locations.ident(claim.get("id"))
        if claim["status"] == "active":
            if not isinstance(claim.get("assertion"), str) or not isinstance(claim.get("id"), str):
                raise InputError(f"invalid active claim in {path!r}")
            checker.check_string(path, claim["assertion"], line, "assertion")


def check_prompt(checker, prompt, manifest):
    reporter = checker.reporter
    _, _, data = read_json(manifest, reporter.path(manifest))
    if not isinstance(data, dict) or not schema_one(data.get("schema")):
        raise InputError("invalid prompt manifest schema")
    findings = data.get("findings")
    if not isinstance(findings, list) or not findings:
        raise InputError("prompt manifest must name at least one finding")
    for entry in findings:
        if not isinstance(entry, dict) or not isinstance(entry.get("id"), str) or not entry["id"]:
            raise InputError("invalid prompt manifest finding id")
        if "quote" in entry and not isinstance(entry["quote"], str):
            raise InputError("prompt manifest finding quote is not a string")
    rules = data.get("rules", [])
    if not strings(rules):
        raise InputError("prompt manifest rules must be a list of strings")
    path = reporter.path(prompt)
    _, text = read_file(prompt, path)
    checker.check_markdown(path, text, "prompt")
    for entry in findings:
        if entry.get("quote") not in checker.verbatim:
            reporter.add("QUO-22", path, 1, "manifest finding is not quoted verbatim", entry["id"])
    for ident in sorted(set(rules) - checker.verbatim):
        reporter.add("QUO-23", path, 1, "manifest rule is not quoted verbatim", ident)


def source_inputs(args, reporter):
    if args.source_map is not None:
        label = reporter.path(args.source_map)
        raw, _, sources = read_json(args.source_map, label)
        if not isinstance(sources, dict) or not all(
            re.fullmatch(DOC_ID, ident) and isinstance(file, str) and file
            for ident, file in sources.items()
        ):
            raise InputError("source map must map document ids to paths")
        reporter.notes.append(f"sha256 {label!r} {sha(raw)}")
    else:
        sources = {}
        for entry in (item for group in args.source for item in group):
            ident, sep, file = entry.partition("=")
            if not sep or not re.fullmatch(DOC_ID, ident) or not file or ident in sources:
                raise InputError("each --source must give one distinct DOC=PATH binding")
            sources[ident] = file

    redact = {}
    if args.redact is not None:
        label = reporter.path(args.redact)
        raw, _, redact = read_json(args.redact, label)
        if not isinstance(redact, dict) or not all(
            re.fullmatch(REDACT_NAME, k) and strings(v) and all(v) for k, v in redact.items()
        ):
            raise InputError("redact file must map redaction names to lists of nonempty literals")
        reporter.notes.append(f"sha256 {label!r} {sha(raw)}")
    return sources, redact


class Redactor:
    def __init__(self, names, redact):
        self.replacements = {}
        for name in names:
            for literal in redact.get(name, ()):
                self.replacements.setdefault(literal, "[redacted:" + name + "]")
        self.literals = sorted(self.replacements, key=lambda v: (-len(v), v))
        self.multiline = any("\n" in literal for literal in self.literals)

    def __call__(self, text):
        if not self.literals:
            return text
        parts = [(text, False)]
        for literal in self.literals:
            updated = []
            for part, replaced in parts:
                if replaced or literal not in part:
                    updated.append((part, replaced))
                    continue
                for i, piece in enumerate(part.split(literal)):
                    if i:
                        updated.append((self.replacements[literal], True))
                    if piece:
                        updated.append((piece, False))
            parts = updated
        return "".join(part for part, _ in parts)


def relocated_span(lines, needle, redact):
    """Find the first matching prefix end, then the tightest start at that end."""
    def contains(a, b):
        return needle in normalize(redact("\n".join(lines[a - 1:b])))

    if not lines or not contains(1, len(lines)):
        return None
    if redact.multiline:
        # A replacement can change an earlier prefix when a line is added.
        end = next(b for b in range(1, len(lines) + 1) if contains(1, b))
    else:
        # Without multiline replacements, normalized prefixes only grow.
        lo, hi = 1, len(lines)
        while lo < hi:
            mid = (lo + hi) // 2
            if contains(1, mid):
                hi = mid
            else:
                lo = mid + 1
        end = lo
    # Each candidate normalizes its own first line, so test starts in order.
    return next(a for a in range(end, 0, -1) if contains(a, end)), end


def line_number(digits, length):
    # Avoid converting unbounded decimal strings into integers.
    digits = digits.lstrip("0")
    if len(digits) > len(str(length)):
        return length + 1
    return int(digits or "0")


def verify(args, reporter):
    sources, redactions = source_inputs(args, reporter)
    registry = Registry([f for group in args.excerpts for f in group], reporter, log_digests=True)
    available = {}
    for doc in registry.documents.values():
        if doc.ident not in sources:
            reporter.add("QUO-31", doc.path, doc.line, "registered document has no source", doc.ident)
            continue
        file = sources[doc.ident]
        raw, text = read_file(file, f"source for {doc.ident}")
        available[doc.ident] = lines_of(text)
        if not doc.mutable and sha(raw) != doc.digest:
            reporter.add("QUO-32", doc.path, doc.line, "source digest differs", doc.ident)

    for excerpt in registry.excerpts.values():
        def add(rule, message):
            reporter.add(rule, excerpt.path, excerpt.line, message, excerpt.ident)

        if excerpt.document not in available:
            continue
        missing = sorted(set(excerpt.redactions) - redactions.keys())
        if missing:
            add("QUO-35", "redaction definitions missing for " + ", ".join(missing))
            continue
        lines = available[excerpt.document]
        first, last = (line_number(n, len(lines)) for n in (excerpt.start, excerpt.end))
        redact = Redactor(excerpt.redactions, redactions)
        if 1 <= first <= last <= len(lines):
            cited = redact("\n".join(lines[first - 1:last]))
            if excerpt.normalized in normalize(cited):
                continue
        doc = registry.documents[excerpt.document]
        moved = relocated_span(lines, excerpt.normalized, redact) if doc.mutable else None
        if moved is None:
            add("QUO-33", "excerpt text is absent from the cited lines")
        else:
            a, b = moved
            target = str(a) if a == b else f"{a}-{b}"
            add("QUO-34", f"excerpt text moved to source lines {target}")


class Parser(argparse.ArgumentParser):
    def error(self, message):
        raise InputError(message)


def parser_for_cli():
    parser = Parser(prog=TOOL, description=__doc__)
    parser.add_argument("--self-test", action="store_true", help="run built-in conformance tests (alone)")
    modes = parser.add_subparsers(dest="mode")
    for name, help_text in (
        ("check", "check gated text and active claim assertions"),
        ("check-prompt", "check a prompt and the quotations its manifest requires"),
        ("verify-excerpts", "verify registered excerpts against explicit source files"),
    ):
        sub = modes.add_parser(name, help=help_text, description=help_text)
        sub.add_argument("--root", default=".", metavar="DIR", help="repository root (default: current directory)")
        sub.add_argument("--format", choices=("text", "json"), default="text", help="finding format (default: text)")
        sub.add_argument("--config", metavar="FILE", help=f"config file (default: under root, {CONFIG})")
        sub.add_argument("--strict", action="store_true", help="require non-null effective evidence entries")
        for kind in ("claims", "templates", "extract"):
            sub.add_argument("--" + kind, metavar="FILE", help=f"override the {kind} evidence file")
        if name == "verify-excerpts":
            sub.epilog = "This mode reads no configuration or other evidence."
            sub.add_argument("--excerpts", action="append", nargs="+", required=True, metavar="FILE",
                             help="excerpt registry file(s), repeatable")
            group = sub.add_mutually_exclusive_group(required=True)
            group.add_argument("--source", action="append", nargs="+", metavar="DOC=PATH",
                               help="explicit source binding(s), repeatable")
            group.add_argument("--source-map", metavar="FILE", help="JSON mapping of document ids to paths")
            sub.add_argument("--redact", metavar="FILE", help="JSON mapping of redaction names to literals")
        else:
            sub.add_argument("--excerpts", action="append", metavar="FILE",
                             help="override excerpt registry files, repeatable")
        if name == "check-prompt":
            sub.add_argument("prompt", metavar="FILE", help="prompt to scan")
            sub.add_argument("--manifest", metavar="FILE", required=True, help="finding and signed-rule manifest")
    return parser


def run(argv, out, err):
    try:
        if "--self-test" in argv and argv != ["--self-test"]:
            raise InputError("--self-test takes no other arguments")
        parser = parser_for_cli()
        args = parser.parse_args(argv)
        if args.self_test:
            return self_test(out, err)
        if args.mode is None:
            raise InputError("a mode is required (see --help)")
        reporter = Reporter(args.root)
        if args.mode == "verify-excerpts":
            verify(args, reporter)
        else:
            config_path = args.config if args.config is not None else Path(args.root) / CONFIG
            config = load_config(config_path, reporter.path(config_path))
            evidence = effective_evidence(args, config, reporter)
            registry = Registry(evidence["excerpts"], reporter)
            checker = QuoteCheck(config, registry, reporter)
            if args.mode == "check":
                check_gated(checker, args.root, evidence)
            else:
                check_prompt(checker, args.prompt, args.manifest)
        return reporter.emit(args.format, out, err)
    except InputError as exc:
        print(f"[{TOOL}] error: {exc}", file=err)
    except (OSError, UnicodeError, ValueError) as exc:
        print(f"[{TOOL}] error: unusable input ({type(exc).__name__})", file=err)
    return 2


def test_config(role):
    return {
        "schema": 1, "package": "pkg", "gated": [{"path": "prose.md", "role": role}], "exempt": [],
        "records": {"lock": "pkg/lock", "results": "pkg/results", "sensitivity": "pkg/sensitivity"},
        "evidence": {"claims": None, "excerpts": ["excerpts.json"], "templates": None, "extract": None},
        "index": {"path": "index.md", "link_suffix": "/README.md", "lock": "pkg/{model}/lock",
                  "cell": 2, "prefix": "{date}\uff1a{count} \u914d\u7f6e"},
        "budget": {"status": "proposed", "package_max": 9000, "file_max": {}, "count_markup": False,
                   "count_registry": True, "count_templates": True, "net_basis": "all"},
        "limits": {"claim_max_words": 40, "procedure_residual_max": 4},
        "patterns": {
            "quantifiers": ["every", "each", "all", "any", "only", "no", "none", "except"],
            "entities": ["scenario", "scenarios", "mutant", "mutants", "control", "controls",
                         "configuration", "configurations", "record", "records"],
            "scope_window": 4,
            "count_nouns": ["scenario", "scenarios", "mutant", "mutants", "control", "controls",
                            "configuration", "configurations", "record", "records", "state", "states",
                            "anchor", "anchors", "pin", "pins", "witness", "witnesses", "step", "steps",
                            "kill", "kills"],
            "count_window": 3,
            "figure_nouns": ["s", "ms", "seconds", "KiB", "MiB", "GiB", "job", "jobs", "worker", "workers", "hours"],
            "number_words": dict(zip(
                ("zero two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen "
                 "sixteen seventeen eighteen nineteen twenty thirty forty fifty sixty seventy eighty ninety "
                 "hundred thousand").split(),
                [0] + list(range(2, 21)) + list(range(30, 101, 10)) + [1000],
            )),
        },
        "pointers": {"repo_targets": [], "excerpt_authorities": sorted(AUTHORITY - {"finding"}),
                     "number_authorities": ["user-signed", "owner-signed", "record"]},
        "quotation": {"quotable": {"gated": sorted(AUTHORITY - {"finding"}), "prompt": sorted(AUTHORITY)},
                      "rule_authorities": {"procedure": ["user-signed", "owner-signed", "owner-accepted"],
                                           "assertion": ["user-signed", "owner-signed"]}},
    }


def quoted(text, ident="DOC:1"):
    return f"\u201c{text}\u201d [signed:{ident}]"


def fixture_registry(excerpts=None, authority="owner-signed", aliases=(), terms=(), source=None, mutable=False):
    if excerpts is None:
        excerpts = [("DOC:1", "Paddles turn.")]
    if source is None:
        source = excerpts[0][1] + "\n"
    return {
        "schema": 1,
        "documents": [{"id": "DOC", "title": "Synthetic document", "authority": authority,
                       "sha256": sha(source.encode("utf-8")), "mutable": mutable, "aliases": list(aliases)}],
        "excerpts": [
            {"id": ident, "statement": "normative", "text": text, "text_sha256": sha(normalize(text).encode("utf-8"))}
            for ident, text in excerpts
        ],
        "terms": list(terms),
    }


def fixture_manifest(findings=None, **extra):
    if findings is None:
        findings = [{"id": "FIX-1", "tier": "editorial", "quote": "DOC:1", "locations": []}]
    return {
        "schema": 1, "correction": "example-fix", "scope": "correction", "allow_regeneration": False,
        "deletion_only": True, "findings": findings, "other_paths": [], **extra,
    }


def ensure(condition, detail):
    if not condition:
        raise AssertionError(detail)


def vector_checks(folder, fixtures):
    def counts(text, **kwargs):
        return dict(Counter(word_classes(text, **kwargs)))

    def scanned_counts(text):
        scope = Scope.single(text, 1)
        return dict(Counter(scope_word_classes(scope, scan_scope(scope))))

    def shapes(blocks):
        return [(b.kind, b.first, b.last, b.depth) for b in blocks]

    ensure(counts("| a | b-c | 54 |") == {"markup": 4, "hand": 3}, "table words")
    yield 1
    ensure(counts("3. **Model.** Run it.") == {"markup": 1, "hand": 3}, "list words")
    yield 2
    ensure(scanned_counts("- see [claim:PB-0001], \u201cA b.\u201d [signed:DOC:1] ok") ==
           {"markup": 1, "hand": 2, "citation": 1, "quoted": 3}, "quotation words")
    yield 3
    ensure(scanned_counts("x <!--g:n-->114<!--/g--> y(<!--g:m-->2<!--/g-->)z") ==
           {"hand": 2, "generated": 1}, "glued inline regions")
    yield 4
    ensure(normalize("The  **gate**\n   > artefact\u2019s \\| x") ==
           "The **gate** artefact's | x", "normalization")
    yield 6
    example = "**Gate (Q-06).** The check runs, e.g. on `ab`. Done."
    ensure([s.unit for s in sentences(Scope.single(example, 1))] ==
           ["**Gate (Q-06).**", "The check runs, e.g. on `ab`.", "Done."], "sentence splitting")
    yield 9
    ensure(scanned_counts("a <!--g:s-->ran on 12 rows<!--/g--> b") ==
           {"hand": 2, "generated": 4}, "multi-word inline region")
    ensure(scanned_counts("a <!--g:s--> 7 <!--/g--> b") ==
           {"hand": 2, "marker": 2, "generated": 1}, "separate inline markers")
    yield 11
    blocks = markdown_blocks([
        "# T", "", "- a", "  b", "> c", "```", "| x |", "```", "| h |", "|---|",
        "| 1 |", "<!-- gen:begin t1 -->", "7", "<!-- gen:end t1 -->",
    ])
    ensure(shapes(blocks) == [
        ("heading", 1, 1, 0), ("blank", 2, 2, 0), ("list item", 3, 4, 0), ("paragraph", 5, 5, 1),
        ("fence", 6, 8, 0), ("header row", 9, 9, 0), ("separator row", 10, 10, 0), ("body row", 11, 11, 0),
        ("marker", 12, 12, 0), ("paragraph", 13, 13, 0), ("marker", 14, 14, 0),
    ] and list(block_regions(blocks)) == [(12, 14)], "block types and spans")
    yield 13
    lines = lines_of("a b\r\nc\r\n")
    ensure(lines == ["a b", "c"] and sum(len(WORDS.findall(line)) for line in lines) == 3, "CRLF lines")
    yield 14

    def quote_spans(scope):
        scan = scan_scope(scope)
        return [(q.inner, scope.at(q.start), scope.at(q.end - 1)) for q in scan.quotes
                if q.inner is not None], [(scope.at(pos), reason) for pos, reason in scan.syntax]

    a = "\u201cA b.\u201d [signed:DOC:1]"
    spans, errors = quote_spans(Scope.single(a + " and \u201cc\u201d", 1))
    ensure(spans == [("A b.", 1, 1)] and errors == [(1, "closing mark without a signed token")], "close needs token")
    block, = markdown_blocks(["> \u201cA", "> b.\u201d [signed:DOC:1]"])
    scope, = block.scopes()
    spans, errors = quote_spans(scope)
    ensure([(normalize(t), x, y) for t, x, y in spans] == [("A b.", 1, 2)] and not errors, "prefixed quote")
    block, = markdown_blocks(["| " + a + " | \u201cA b.\u201d |"])
    cell_a, cell_b = block.scopes()
    ensure(quote_spans(cell_a) == ([("A b.", 1, 1)], []) and
           quote_spans(cell_b) == ([], [(1, "closing mark without a signed token")]), "table quote scopes")
    spans, errors = quote_spans(Scope.single('\u201cA \u201cb\u201d c.\u201d [signed:DOC:1]', 1))
    ensure(not spans and errors == [
        (1, "opening mark inside a quotation"),
        (1, "closing mark without a signed token"),
        (1, "closing mark without an opening mark"),
    ], "failed nested quotation")
    spans, errors = quote_spans(Scope.single('\u201cA "b" c.\u201d [signed:DOC:1]', 1))
    ensure(len(spans) == 1 and normalize(spans[0][0]) == 'A "b" c.' and not errors, "inner straight quotes")
    yield 15
    ensure(sha(b"a\nb\n")[:16] == "911169ddaaf146af" and sha(normalize("A  b.").encode("utf-8")) ==
           "013343fcb3eb9579ec8ca03e09b8c079e98c92cea0aa7d23f180f8f22b5cd111", "digests")
    yield 21
    lock = ('{\n  "assessment": "a \\u201cq.\\u201d [signed:DOC:1] b",\n  "last_full_qualification": {\n'
            '    "assessment": "a \\u201cq.\\u201d [signed:DOC:1] b",\n    "tier": "full"\n  },\n  "tier": "full"\n}\n')
    assessments = lock_texts(lock, "fixture.lock")
    ensure(assessments == ((2, 'a \u201cq.\u201d [signed:DOC:1] b'), (4, 'a \u201cq.\u201d [signed:DOC:1] b')),
           "assessment key lines")
    first_line = lines_of(lock)[1]
    value_offset = first_line.index(": ") + 2
    _, n = json.JSONDecoder().raw_decode(first_line[value_offset:])
    machine = sum(
        not (value_offset < m.end() and value_offset + n > m.start())
        for m in WORDS.finditer(first_line)
    ) + len(WORDS.findall(lock)) - len(WORDS.findall(first_line))
    ensure(len(WORDS.findall(lock)) == 19 and machine == 15 and
           scanned_counts(assessments[0][1]) == {"hand": 2, "quoted": 2}, "machine and assessment words")
    yield 23
    term, alias = ("gate", "artefact"), ("plan", "p9")
    ensure(has_phrase(split_hyphens("The gate-artefacts change."), term, True), "plural hyphenated term")
    ensure("signed" in split_hyphens("an owner-signed note"), "hyphenated signed")
    ensure(has_phrase(split_hyphens("see PLAN-P9.md for it", strip_extension=True), alias), "alias extension")
    none = split_hyphens("the gate and the artefact")
    ensure(not has_phrase(none, term, True) and not has_phrase(none, alias) and "signed" not in none, "near miss")
    yield 24

    def sentence_vectors(text):
        scope = Scope.single(text, 1)
        return [(s.unit, pattern_hits(s.masked, test_config("narrative")["patterns"], s.placeholder))
                for s in sentences(scope, scan_scope(scope).placeholders())]

    example = "See \u201cA b. C d.\u201d [signed:DOC:1]. Every red record passed."
    both = sentence_vectors(example)
    ensure(both == [(example[:example.index(" Every")], (False, False, False)),
                    ("Every red record passed.", (True, False, False))] and
           sha(normalize(both[0][0]).encode("utf-8"))[:16] == "f985cbc35fabbb01", "adjacent terminator and unit")
    example = "See \u201cA b.\u201d [signed:DOC:1] every red record passed."
    ensure(sentence_vectors(example) == [(example, (True, False, False))], "no terminator inside placeholder")
    ensure(sentence_vectors("every " + a + " record")[0][1][0], "one intervening token")
    ensure(not sentence_vectors("every " + a + ", record")[0][1][0], "placeholder clause mark")
    example = "The rule is \u201cA b. C d.\u201d [signed:DOC:1]."
    ensure(sentence_vectors(example) == [(example, (False, False, False))], "one assertion sentence")
    yield 26

    lines = ["> <!-- gen:begin t1 -->", "> 7", "> <!-- gen:end t1 -->"]
    blocks = markdown_blocks(lines)
    ensure(shapes(blocks) == [("marker", 1, 1, 1), ("paragraph", 2, 2, 1), ("marker", 3, 3, 1)] and
           list(block_regions(blocks)) == [(1, 3)] and prefix_of(lines[0]) == "> " and lines[1] == "> 7" and
           len(WORDS.findall("\n".join(lines))) == 12, "prefixed marker and content extent")
    ensure([list(word_classes(line, whole=k)).count(k) for line, k in
            zip(lines, ("marker", "generated", "marker"))] == [5, 2, 5], "block region word classes")
    example = "- <!-- gen:begin t1 -->"
    ensure(shapes(markdown_blocks([example])) == [("list item", 1, 1, 0)] and
           counts(example) == {"markup": 2, "hand": 3}, "marker-like list item")
    yield 27
    for example, hand, citation in (("a\u201d b", 2, 0), ("a \u201cb c", 3, 0), ("x\u201d [signed:DOC:1] y", 2, 1)):
        spans, errors = quote_spans(Scope.single(example, 1))
        ensure(not spans and len(errors) == 1 and scanned_counts(example) ==
               ({"hand": hand, "citation": citation} if citation else {"hand": hand}), "stray marks")
    yield 28
    vector_data = [
        ("- Run the full tier \u201cA b.\u201d [signed:DOC:9].", 8, 4),
        ("- Run the full tier now \u201cA b.\u201d [signed:DOC:9].", 9, 5),
        ("- Run it (\u201cA b.\u201d [signed:DOC:9]), then stop.", 8, 4),
        ("[claim:PB-0001], [claim:PB-0002], ([claim:PB-0003]); [signed:DOC:9].", 4, 0),
    ]
    for example, total, hand in vector_data:
        block, = markdown_blocks([example if example.startswith("-") else f"| {example} |"])
        scope, = block.scopes()
        ensure(len(WORDS.findall(example)) == total and residual_count(scope, scan_scope(scope)) == hand,
               "procedure residual offsets")
        reporter = Reporter(folder)
        checker = QuoteCheck(test_config("procedure"), Registry([], reporter), reporter)
        checker.check_markdown("vector.md", example if example.startswith("-") else f"| {example} |", "procedure")
        ensure([f["rule"] for f in reporter.findings] == ["QUO-05"] + (["QUO-13"] if hand > 4 else []),
               "procedure reports unknown quotations independently")
    yield 29

    lines = [
        "<!-- gen:begin a -->", "x", "<!-- gen:begin b -->", "7", "<!-- gen:end b -->",
        "<!-- gen:end a -->", "p <!--g:c-->1<!--g:d-->2<!--/g--> q<!--/g-->",
    ]
    blocks = markdown_blocks(lines)
    ensure(shapes(blocks) == [
        ("marker", 1, 1, 0), ("paragraph", 2, 2, 0), ("marker", 3, 3, 0),
        ("paragraph", 4, 4, 0), ("marker", 5, 5, 0), ("marker", 6, 6, 0), ("paragraph", 7, 7, 0),
    ] and list(block_regions(blocks)) == [(3, 5)] and lines[3] == "7", "next block marker pairing")
    scope, = blocks[-1].scopes()
    scan = scan_scope(scope)
    ensure([scope.text[a:b] for a, b in scan.inline] == ["<!--g:d-->2<!--/g-->"] and len(scan.markers) == 4,
           "next inline marker pairing")
    classes = Counter(scope_word_classes(scope, scan))
    for block in blocks[:-1]:
        for line in block.lines:
            kind = "marker" if block.kind == "marker" else ("generated" if block.first == 4 else None)
            classes.update(word_classes(line, whole=kind))
    ensure(classes == {"marker": 16, "generated": 1, "hand": 4} and
           sum(classes.values()) == 21, "defective and paired marker counts")
    yield 30

    example = '\u201cA \u201cb c.\u201d [signed:DOC:1] d\u201d e'
    spans, errors = quote_spans(Scope.single(example, 1))
    ensure([(normalize(t), a, b) for t, a, b in spans] == [('A "b c.', 1, 1)] and errors == [
        (1, "opening mark inside a quotation"),
        (1, "closing mark without an opening mark"),
    ] and scanned_counts(example) == {"quoted": 4, "hand": 2}, "nested opening with a successful close")
    block, = markdown_blocks(['\u201cA b.\u201d x', '\u201cc d', 'e [signed:DOC:1 f'])
    scope, = block.scopes()
    ensure(quote_spans(scope) == ([], [
        (1, "closing mark without a signed token"),
        (2, "opening mark without a closing mark"),
        (3, "malformed signed token"),
    ]), "failed close, unclosed quote and malformed token locations")
    scope = Scope.single('\u201cA \u201cb\u201d c.\u201d [signed:DOC:1]', 1)
    scan = scan_scope(scope)
    ensure(len(scan.syntax) == 3 and [(q.ident, q.inner) for q in scan.quotes] == [("DOC:1", None)],
           "failed nested quotation leaves a pointer")
    for example in (
        'a \u201cB <!--g:t-->7<!--/g--> c.\u201d [signed:DOC:1]',
        '<!--g:t-->\u201cB.\u201d [signed:DOC:1]<!--/g-->',
    ):
        scope = Scope.single(example, 1)
        scan = scan_scope(scope)
        ensure(len(scan.inline) == len(scan.quotes) == 1 and scan.quotes[0].inner is not None and
               scan.syntax == [(scan.quotes[0].start, "quotation overlaps a generated region")],
               "both extents survive overlap")
        masked, origins, marker = mask_text(scope.text, scan.placeholders())
        union = (min(scan.inline[0][0], scan.quotes[0].start), max(scan.inline[0][1], scan.quotes[0].end))
        ensure(masked.count(marker) == 1 and origins[masked.index(marker)] == union, "overlap placeholder union")
    yield 31

    for lines, excerpt, span in [
        (["x", "A", "b. C", "d", "A b."], "A b.", "2-3"),
        (["x", "B", "c. B c."], "B c.", "3"),
    ]:
        matches, _ = fixtures.case(
            mode="verify-excerpts", sources={"DOC": "\n".join(lines)},
            registry=fixture_registry([("DOC:1", excerpt)], mutable=True),
            expected=[("QUO-34", "excerpts.json", 15, 15, "DOC:1", f"excerpt text moved to source lines {span}")],
        )
        ensure(matches[0]["message"].endswith("source lines " + span), "first-ending, tightest relocation")
    yield 32

    given = 'a \u201cB\n> c.\u201d [signed:DOC:1] d\n  > e'
    lock = fixture_lock(given)
    (key_line, assessment), _ = lock_texts(lock, "prose.md")
    scope = Scope.json_paragraph(assessment, key_line)
    scan = scan_scope(scope)
    ensure(scope.raw.split("\n") == ['a \u201cB', '> c.\u201d [signed:DOC:1] d', '  > e'] and
           scope.text == 'a \u201cB\nc.\u201d [signed:DOC:1] d\ne', "decoded lines form one prefix-free paragraph")
    ensure(not scan.syntax and len(scan.quotes) == 1, "one quotation across decoded lines")
    quote = scan.quotes[0]
    ensure(quote.ident == "DOC:1" and normalize(quote.inner) == "B c.", "assessment quotation")
    second_prefix = scope.raw.index(">")
    ensure(not any(a <= second_prefix < b for a, b in scope.raw_spans(quote.start, quote.end)),
           "decoded prefix is not part of the quote")
    classes = list(scope_word_classes(scope, scan))
    ensure(len(classes) == 8 and Counter(classes) == {"hand": 3, "quoted": 3, "markup": 2} and
           [word for word, kind in zip(WORDS.findall(scope.raw), classes) if kind == "hand"] == ["a", "d", "e"],
           "word classes in the decoded assessment")
    ensure(scope.sentence_text() == 'a \u201cB c.\u201d [signed:DOC:1] d e', "assessment scope before LEX-14")
    fixtures.case(prose=lock, role="lock", registry=fixture_registry([("DOC:1", "B c.")]))
    scope = Scope.json_paragraph("Every\n> red and blue big record passed.", key_line)
    items = list(sentences(scope, scan_scope(scope).placeholders()))
    ensure([(s.unit, s.first, s.last) for s in items] ==
           [("Every red and blue big record passed.", key_line, key_line)], "one decoded sentence and its unit")
    yield 40

    for text, expected_lines in (
        ("", []), ("\n", [""]), ("\n\n", ["", ""]), ("\r\n", [""]),
        ("a", ["a"]), ("a\n", ["a"]), ("a\n\n", ["a", ""]),
    ):
        ensure(lines_of(text) == expected_lines and len(Scope.json_paragraph(text, 1).starts) == len(expected_lines),
               f"physical line split of {text!r}")
    ensure(not WORDS.findall(""), "empty text has zero words")
    yield 42

    for text in (
        '{"a": 1, "a": 1}', '{"a": {"b": 1, "b": 2}}', '{"a": 1, "\\u0061": 2}',
        "[NaN]", "[Infinity]", "[-Infinity]",
    ):
        try:
            parse_json(text)
        except ValueError:
            continue
        raise AssertionError(f"non-JSON text parsed: {text!r}")
    for text, value in (
        ('[{"a": 1}, {"a": 1}]', [{"a": 1}, {"a": 1}]),
        ('{"a": 1, "A": 1}', {"a": 1, "A": 1}),
        ('{"a": {"a": 1}}', {"a": {"a": 1}}),
        ('["NaN", "-Infinity"]', ["NaN", "-Infinity"]),
    ):
        ensure(parse_json(text) == value, f"JSON parse of {text!r}")
    large, = parse_json("[" + "1" * 4301 + "]")
    ensure(type(large) is int and large == (10**4301 - 1) // 9 and large % 1000000007 == 605878020,
           "unbounded JSON integer parses exactly")
    yield 43

    for path, expected_text in (("a\nb.md", r"a\nb.md:1: X m"), ("a\rb.md", r"a\rb.md:1: X m")):
        reporter = Reporter(folder)
        reporter.add("X", path, 1, "m")
        out, err = io.StringIO(), io.StringIO()
        ensure(reporter.emit("text", out, err) == 1 and out.getvalue() == expected_text + "\n" and
               len(expected_text) == 14, "one physical line in text format")
        out = io.StringIO()
        expected_json = json.dumps(fixture_finding(("X", path, 1, 1, None, "m")), sort_keys=True) + "\n"
        ensure(reporter.emit("json", out, err) == 1 and out.getvalue() == expected_json,
               "JSON format preserves the original path value")
    yield 44


def fixture_lock(top, nested=""):
    return json.dumps({"assessment": top, "last_full_qualification": {"assessment": nested}},
                      indent=2, sort_keys=True) + "\n"


class Fixtures:
    def __init__(self, folder):
        self.folder = folder
        self.count = 0

    def case(self, *, mode="check", prose="", role="narrative", registry=None, extra_registries=(), claims=None,
             manifest=None, sources=None, redact=None, override=None, config_text=None, tail=(), expected=(),
             status=None, use_source_map=False):
        self.count += 1
        root = self.folder / str(self.count)
        root.mkdir()

        def put(name, value):
            path = root / name
            if not isinstance(value, (str, bytes)):
                value = json.dumps(value, indent=2) + "\n"
            path.write_bytes(value.encode("utf-8") if isinstance(value, str) else value)
            return str(path)

        argv = [mode, "--root", str(root), "--format", "json"]
        registry = fixture_registry() if registry is None else registry
        registry_paths = ["excerpts.json"] + [f"more-{n}.json" for n in range(len(extra_registries))]
        registry_files = [put(name, data) for name, data in zip(registry_paths, (registry, *extra_registries))]
        if mode == "verify-excerpts":
            argv += ["--excerpts", *registry_files]
            sources = {doc: put(f"{doc}.md", value) for doc, value in (sources or {}).items()}
            if use_source_map or not sources or redact is not None:
                argv += ["--source-map", put("sources.json", sources)]
            else:
                for doc, file in sources.items():
                    argv += ["--source", f"{doc}={file}"]
            if redact is not None:
                argv += ["--redact", put("redact.json", redact)]
        else:
            config = test_config(role)
            config["evidence"]["excerpts"] = registry_paths
            if claims is not None:
                data = {"schema": 1, "prefix": "PB", "claims": claims} if isinstance(claims, list) else claims
                put("claims.json", data)
                config["evidence"]["claims"] = "claims.json"
            if override is not None:
                override(config)
            argv += ["--config", put("config.json", config if config_text is None else config_text(config))]
            file = put("prose.md", prose)
            if mode == "check-prompt":
                argv += [file, "--manifest", put("manifest.json", fixture_manifest() if manifest is None else manifest)]
        out, err = io.StringIO(), io.StringIO()
        code = run(argv + list(tail), out, err)
        target = int(bool(expected)) if status is None else status
        ensure(code == target, f"fixture {self.count}: expected status {target}, got {code}; {err.getvalue()}")
        expected_stdout = "".join(json.dumps(fixture_finding(record), sort_keys=True) + "\n" for record in expected)
        actual = out.getvalue()
        ensure(actual == expected_stdout,
               f"fixture {self.count}: expected stdout {expected_stdout!r}, got {actual!r}")
        if code == 2:
            ensure(not out.getvalue() and err.getvalue().startswith(f"[{TOOL}] error: "), "input-error streams")
        else:
            summary = f"{len(expected)} finding(s)" if expected else "clean"
            ensure(err.getvalue().endswith(f"[{TOOL}] {summary}\n"), "missing summary")
        return [json.loads(line) for line in actual.splitlines()], err.getvalue()


def fixture_finding(record):
    rule, path, line, end_line, ident, *messages = record
    if messages:
        message, = messages
    else:
        defaults = {
            "QUO-05": f"unknown excerpt {ident}",
            "QUO-06": f"quotation differs from {ident}",
            "QUO-07": f"generate the scope, count or figure rather than quoting {ident}",
            "QUO-11": "registered term without its quotation or a claim citation",
            "QUO-12": "signed attribution without a quotation or a claim citation",
            "QUO-22": "manifest finding is not quoted verbatim",
            "QUO-23": "manifest rule is not quoted verbatim",
            "QUO-31": "registered document has no source",
            "QUO-32": "source digest differs",
            "QUO-33": "excerpt text is absent from the cited lines",
        }
        ensure(rule in defaults, f"test must specify the expected message for {record!r}")
        message = defaults[rule]
    return {"class": "quotation", "end_line": end_line, "id": ident, "line": line,
            "message": message, "path": path, "rule": rule, "tool": "evidence-quotes", "unit": None}


def registry_rule_checks(fixtures):
    base = fixture_registry()

    def finding(message, line=1, ident=None, path="excerpts.json"):
        return ("QUO-03", path, line, line, ident, message)

    def pair(good, bad, *expected):
        fixtures.case(registry=bad, expected=expected)
        fixtures.case(registry=good)

    def amended(data, field, value):
        result = json.loads(json.dumps(data))
        member, *parts = field.split(".")
        if parts:
            result[member][0][parts[0]] = value
        else:
            result[member] = value
        return result

    empty = '{"schema":1,"documents":[],"excerpts":[],"terms":[]}'
    pair(empty, empty[:-1], finding("invalid excerpt registry JSON"))
    for value in (2, True):
        pair(base, dict(base, schema=value), finding("invalid excerpt registry structure or schema"))
    pair(base, dict(base, surplus="ignored nowhere"), finding("invalid excerpt registry structure or schema"))

    document_only = dict(base, excerpts=[])
    for field, value in (("id", "doc"), ("authority", "unapproved")):
        bad = amended(document_only, f"documents.{field}", value)
        pair(document_only, bad, finding("invalid document entry", 5, bad["documents"][0]["id"]))
    pair(document_only, amended(document_only, "documents.extra", 7), finding("invalid document entry", 5, "DOC"))
    for field, value in (("id", "DOC:x"), ("statement", "opinion"), ("extra", 7)):
        bad = amended(base, f"excerpts.{field}", value)
        pair(base, bad, finding("invalid excerpt entry", 15, bad["excerpts"][0]["id"]))
    pair(base, amended(base, "excerpts.id", "ARCH:1"), finding("excerpt document is not registered", 15, "ARCH:1"))
    pair(base, amended(base, "excerpts.text_sha256", "0" * 64), finding("excerpt text digest differs", 15, "DOC:1"))
    pair(base, amended(base, "excerpts.redactions", ["paint"]),
         finding("redaction names do not match the placeholders", 15, "DOC:1"))
    redacted = fixture_registry([("DOC:1", "Painted [redacted:paint].")])
    pair(amended(redacted, "excerpts.redactions", ["paint"]), redacted,
         finding("redaction names do not match the placeholders", 15, "DOC:1"))

    term_base = dict(base, terms=[{"term": "safety latch", "excerpts": ["DOC:1"]}])
    pair(term_base, amended(term_base, "terms.extra", 7), finding("invalid term entry", 23))
    pair(term_base, amended(term_base, "terms.excerpts", ["DOC:9"]),
         finding("term refers to an unregistered excerpt", 23))

    doc, = base["documents"]
    excerpt, = base["excerpts"]
    docs = dict(document_only, documents=[doc, dict(doc, id="DOC-TWO")])
    excerpts = dict(base, excerpts=[excerpt, dict(excerpt, id="DOC:2")])
    pair(docs, dict(docs, documents=[doc, dict(doc)]), finding("duplicate document id", 13, "DOC"))
    pair(excerpts, dict(excerpts, excerpts=[excerpt, dict(excerpt)]), finding("duplicate excerpt id", 21, "DOC:1"))

    # Q02: a bad earlier entry does not cancel the later entry's own repeat.
    fixtures.case(registry=dict(docs, documents=[dict(doc, authority="unapproved"), doc]), expected=[
        finding("invalid document entry", 5, "DOC"), finding("duplicate document id", 13, "DOC"),
    ])
    fixtures.case(registry=dict(excerpts, excerpts=[dict(excerpt, statement="opinion"), excerpt]), expected=[
        finding("invalid excerpt entry", 15, "DOC:1"), finding("duplicate excerpt id", 21, "DOC:1"),
    ])
    fixtures.case(registry=dict(excerpts, excerpts=[excerpt, dict(excerpt, statement="opinion")]), expected=[
        finding("duplicate excerpt id", 21, "DOC:1"), finding("invalid excerpt entry", 21, "DOC:1"),
    ])
    fixtures.case(registry=base, extra_registries=[dict(document_only, documents=[], excerpts=[excerpt])],
                  expected=[finding("duplicate excerpt id", 6, "DOC:1", "more-0.json")])
    fixtures.case(registry=base, extra_registries=[dict(document_only, documents=[],
                                                      excerpts=[dict(excerpt, id="DOC:2")])])

    # Q03: the first textual ID occurrence belongs to the excerpt, even
    # when the document is validated before it.
    reordered = {"schema": 1, "excerpts": [excerpt], "documents": [doc], "terms": []}
    pair(reordered, amended(reordered, "excerpts.id", "DOC"), finding("invalid excerpt entry", 5, "DOC"))


def rule_checks(fixtures):
    prose = "prose.md"
    registry_file = "excerpts.json"
    exact = quoted("Paddles turn.")

    def check(text, **kw):
        return fixtures.case(prose=text, **kw)

    def finding(rule, ident=None, first=1, last=None, path=prose, message=None):
        fields = (rule, path, first, first if last is None else last, ident)
        return fields if message is None else fields + (message,)

    def defect(rule, text, ident=None, first=1, last=None, message=None, **kw):
        return fixtures.case(prose=text, expected=[finding(rule, ident, first, last, message=message)], **kw)

    registry_rule_checks(fixtures)
    yield "QUO-03"

    defect("QUO-04", "| id | \u201cPaddles turn.\u201d |\n", message="closing mark without a signed token")
    check("| id | " + exact + " |\n")
    for text, message in (
        (exact.replace("\u201d", ""), "opening mark without a closing mark"),
        (exact.replace("\u201c", ""), "closing mark without an opening mark"),
    ):
        defect("QUO-04", text, message=message)
        check(exact)
    defect("QUO-04", "[signed:doc:1]", message="malformed signed token")
    check("[signed:DOC:1]")
    nested = fixture_registry([("DOC:1", 'Paddles "turn.')])
    defect("QUO-04", quoted("Paddles \u201cturn."), registry=nested, message="opening mark inside a quotation")
    check(quoted('Paddles "turn.'), registry=nested)
    region_end = "<!--/g-->"
    overlap = "quotation overlaps a generated region"
    defect("QUO-04", "<!--g:r-->" + exact + " " + region_end, message=overlap)
    check("<!--g:r-->" + exact + "\n" + region_end)
    contained = "Paddles <!--g:r-->turn. " + region_end
    contained_reg = fixture_registry([("DOC:1", contained)])
    defect("QUO-04", quoted(contained), registry=contained_reg, message=overlap)
    check(quoted(contained.replace(" " + region_end, "\n" + region_end)), registry=contained_reg)
    crossing = "Paddles <!--g:r-->turn."
    crossing_reg = fixture_registry([("DOC:1", crossing)])
    defect("QUO-04", quoted(crossing) + " " + region_end, registry=crossing_reg, message=overlap)
    check(quoted(crossing) + "\n" + region_end, registry=crossing_reg)
    yield "QUO-04"

    defect("QUO-05", "> \u201cPaddles\r\n> turn.\u201d [signed:DOC:9]", "DOC:9", 1, 2)
    check("> \u201cPaddles\r\n> turn.\u201d [signed:DOC:1]")
    defect("QUO-05", "[signed:DOC:9]", "DOC:9")
    check("[signed:DOC:1]")
    yield "QUO-05"

    defect("QUO-06", quoted("Paddles shift."), "DOC:1")
    check(exact)
    check(quoted("Paddles   turn."))
    yield "QUO-06"

    for text, non_match in (
        ("Every blue record passed.", "Every blue sail passed."),
        ("Two blue states persist.", "Two blue boats persist."),
        ("Elapsed 12 seconds.", "Elapsed 12 rounds."),
    ):
        numeric = fixture_registry([("DOC:1", text)])
        defect("QUO-07", quoted(text), "DOC:1", registry=numeric)
        check(quoted(non_match), registry=fixture_registry([("DOC:1", non_match)]))
    text = "Two blue states persist."
    numeric = fixture_registry([("DOC:1", text)])
    check(quoted(text), registry=numeric, role="procedure")
    descriptive = fixture_registry([("DOC:1", text)])
    descriptive["excerpts"][0]["statement"] = "descriptive"
    defect("QUO-07", quoted(text), "DOC:1", registry=descriptive, role="procedure")
    check(quoted(text), registry=numeric, role="procedure")
    claim = {"id": "PB-0001", "status": "active", "assertion": quoted(text),
             "pointers": [{"kind": "excerpt", "excerpt": "DOC:1"}]}
    fixtures.case(claims=[claim], registry=fixture_registry([("DOC:1", text)], authority="owner-accepted"),
                  expected=[finding("QUO-07", "DOC:1", 6, path="claims.json")])
    fixtures.case(claims=[claim], registry=numeric)
    yield "QUO-07"

    two = fixture_registry([("DOC:1", "Paddles turn."), ("DOC:2", "Sails rise.")])
    defect("QUO-08", quoted("Sails rise."), "DOC:1", registry=two, message="quotation matches DOC:2, not DOC:1")
    check(quoted("Sails rise.", "DOC:2"), registry=two)
    yield "QUO-08"

    review = fixture_registry(authority="finding")
    permission = "finding is not a permitted authority for DOC:1 in this context"
    defect("QUO-09", exact, "DOC:1", registry=review, message=permission)
    check(exact)
    quote_claim = dict(claim, assertion=exact)
    fixtures.case(claims=[quote_claim], registry=review,
                  expected=[finding("QUO-09", "DOC:1", 6, path="claims.json", message=permission)])
    fixtures.case(claims=[quote_claim])
    defect("QUO-09", exact, "DOC:1", mode="check-prompt", registry=review, message=permission,
           override=lambda cfg: cfg["quotation"]["quotable"]["prompt"].remove("finding"))
    check(exact, mode="check-prompt", registry=review)
    yield "QUO-09"

    rules = fixture_registry(terms=[{"term": "safety latch", "excerpts": ["DOC:1"]}])
    defect("QUO-11", "Move the safety-latches\nand stop.", registry=rules, last=2)
    check("Move the safety-latches\nand stop. " + exact, registry=rules)
    simple = fixture_registry(terms=[{"term": "panel seam", "excerpts": ["DOC:1"]}])
    for text in ("Check the panel seam.", "Check the panel seams."):
        defect("QUO-11", text, registry=simple)
        check(text + " [claim:PB-0001]", registry=simple)
    yield "QUO-11"

    alias = fixture_registry(aliases=["MAP-X"])
    defect("QUO-12", "See MAP-X.md before departure.", registry=alias)
    check("See MAP-X.md before departure. [claim:PB-0001]", registry=alias)
    defect("QUO-12", "Read the owner-signed note.")
    check("Read the owner-signed note. " + exact)
    yield "QUO-12"

    residual = "5 hand-written words exceed the procedure limit of 4"
    for pattern in ("{}", "1. {}", "| {} | Right. |"):
        defect("QUO-13", pattern.format("Turn this little red wheel."), role="procedure", message=residual)
        check(pattern.format("Turn this red wheel."), role="procedure")
    defect("QUO-13", "| 1. Turn this red wheel. |", role="procedure", message=residual)
    check("| 1. Turn this wheel. |", role="procedure")
    limit = lambda config: config["limits"].update(procedure_residual_max=1)
    defect("QUO-13", "\t1st. Turn.", role="procedure", override=limit,
           message="2 hand-written words exceed the procedure limit of 1")
    check("\t1. Turn.", role="procedure", override=limit)
    yield "QUO-13"

    defect("QUO-22", "[signed:DOC:1]", "FIX-1", mode="check-prompt")
    check(exact, mode="check-prompt")
    for item in ({"id": "FIX-1"}, {"id": "FIX-1", "quote": ""}, {"id": "FIX-1", "quote": "DOC:9"}):
        defect("QUO-22", exact, "FIX-1", mode="check-prompt", manifest=fixture_manifest(findings=[item]))
        check(exact, mode="check-prompt", manifest=fixture_manifest(findings=[dict(item, quote="DOC:1")]))
    yield "QUO-22"

    manifest = fixture_manifest(rules=["DOC:2", "DOC:2"])
    defect("QUO-23", exact, "DOC:2", mode="check-prompt", manifest=manifest, registry=two)
    check(exact + " " + quoted("Sails rise.", "DOC:2"), mode="check-prompt", manifest=manifest, registry=two)
    yield "QUO-23"

    verify_mode = "verify-excerpts"
    source = {"DOC": "Paddles turn.\n"}
    verify_clean = {"mode": verify_mode, "sources": source}
    fixtures.case(mode=verify_mode, sources={}, expected=[finding("QUO-31", "DOC", 5, path=registry_file)])
    fixtures.case(**verify_clean, use_source_map=True)
    yield "QUO-31"

    fixtures.case(mode=verify_mode, sources={"DOC": "Paddles turn.\r\n"},
                  expected=[finding("QUO-32", "DOC", 5, path=registry_file)])
    fixtures.case(**verify_clean)
    yield "QUO-32"

    source = {"DOC": "Paddles stop.\nPaddles turn.\n"}
    not_at_line = fixture_registry(source=source["DOC"])
    fixtures.case(mode=verify_mode, sources=source, registry=not_at_line,
                  expected=[finding("QUO-33", "DOC:1", 15, path=registry_file)])
    fixtures.case(mode=verify_mode, sources=source,
                  registry=fixture_registry([("DOC:2", "Paddles turn.")], source=source["DOC"]))
    yield "QUO-33"

    moved = {"DOC": "Clouds pass.\n> Paddles\n> turn.\n"}
    fixtures.case(mode=verify_mode, sources=moved, registry=fixture_registry(mutable=True),
                  expected=[finding("QUO-34", "DOC:1", 15, path=registry_file,
                                    message="excerpt text moved to source lines 2-3")])
    fixtures.case(mode=verify_mode, sources=moved, registry=fixture_registry([("DOC:2-3", "Paddles turn.")],
                                                                          mutable=True))
    yield "QUO-34"

    source = {"DOC": "Painted riverblue.\n"}
    redacted = fixture_registry([("DOC:1", "Painted [redacted:colour].")], source=source["DOC"])
    redacted["excerpts"][0]["redactions"] = ["colour"]
    fixtures.case(mode=verify_mode, sources=source, registry=redacted, redact={},
                  expected=[finding("QUO-35", "DOC:1", 15, path=registry_file,
                                    message="redaction definitions missing for colour")])
    _, log = fixtures.case(mode=verify_mode, sources=source, registry=redacted,
                           redact={"colour": ["river", "riverblue"]})
    ensure(all(f"sha256 '{name}' " in log for name in ("excerpts.json", "sources.json", "redact.json")),
           "owner-side digests")
    yield "QUO-35"


def interface_checks(fixtures):
    exact = quoted("Paddles turn.")
    registry = fixture_registry([("DOC:1", "Paddles turn."), ("DOC:2", "Sails rise.")])

    def hit(rule, ident=None, line=1, end=None, path="prose.md", message=None):
        fields = (rule, path, line, line if end is None else end, ident)
        return fields if message is None else fields + (message,)

    text = "Paddles <!--g:x-->turn<!--/g-->."
    fixtures.case(prose=quoted(text), registry=fixture_registry([("DOC:1", text)]),
                  expected=[hit("QUO-04", message="quotation overlaps a generated region")])
    fixtures.case(prose="\u201cUnclosed\n\n\u201d [signed:DOC:1]\n[signed:bad]",
                  expected=[hit("QUO-04", line=i, message=m) for i, m in (
                      (1, "opening mark without a closing mark"), (3, "closing mark without an opening mark"),
                      (4, "malformed signed token"),
                  )])
    fixtures.case(prose="~~~\n\u201d [signed:MISSING:1]\n<!-- gen:begin x -->\n")
    fixtures.case(prose="> <!-- gen:begin x -->\n> [signed:BAD:9] \u201d\n> <!-- gen:end x -->\n" + exact)
    fixtures.case(prose="| " + quoted("A \\| B.") + " | other |", registry=fixture_registry([("DOC:1", "A | B.")]))
    fixtures.case(prose="Consult signed.md for the draft.")
    redactor = Redactor(["colour", "shade"], {"colour": ["ab"], "shade": ["bcd"]})
    ensure(redactor("abcd") == "a[redacted:shade]", "a longer redaction takes precedence across offsets")
    text = "\u201cSails rise.\u201d [signed:DOC:1]"
    fixtures.case(mode="check-prompt", prose=text, registry=registry, manifest=fixture_manifest(rules=["DOC:1"]),
                  expected=[hit("QUO-08", "DOC:1", message="quotation matches DOC:2, not DOC:1"),
                            hit("QUO-22", "FIX-1"), hit("QUO-23", "DOC:1")])
    fixtures.case(mode="check-prompt", prose=exact, manifest=fixture_manifest(rules=None), status=2)
    fixtures.case(mode="check-prompt", prose=exact, manifest=fixture_manifest(findings=[]), status=2)
    fixtures.case(mode="check-prompt", prose=quoted("Two bright scenarios."),
                  registry=fixture_registry([("DOC:1", "Two bright scenarios.")], authority="finding"))
    fixtures.case(mode="check-prompt", prose=exact, manifest=fixture_manifest(findings=[{"id": "FIX-2"}]),
                  expected=[hit("QUO-22", "FIX-2")])
    fixtures.case(prose="[signed:ABSENT:1]",
                  override=lambda c: c["evidence"].update(templates="absent.json"), status=2)
    fixtures.case(prose="[signed:ABSENT:1]", tail=("--strict",), status=2)
    fixtures.case(prose="[signed:ABSENT:1]", override=lambda c: c["evidence"].pop("extract"), status=2)
    fixtures.case(prose=b"\xff", status=2)
    fixtures.case(registry=b"not JSON",
                  expected=[hit("QUO-03", path="excerpts.json", message="invalid excerpt registry JSON")])
    fixtures.case(
        claims=[{"id": "PB-0001", "status": "active", "assertion": quoted("Paddles halt."), "pointers": []},
                {"id": "PB-0002", "status": "retired", "assertion": "\u201d", "pointers": []}],
        expected=[hit("QUO-06", "DOC:1", 6, path="claims.json")],
    )
    fixtures.case(prose=json.dumps({"assessment": "[signed:MISSING:1]",
                                   "last_full_qualification": {"assessment": "\u201d"}},
                                  indent=2, sort_keys=True) + "\n", role="lock",
                  expected=[hit("QUO-05", "MISSING:1", 2),
                            hit("QUO-04", line=4, message="closing mark without an opening mark")])
    fixtures.case(prose='{"assessment":"[signed:MISSING:1]"}\n', role="lock", status=2)


def round_three_checks(fixtures):
    def hit(rule, ident=None, line=1, end=None, path="prose.md", message=None):
        fields = (rule, path, line, line if end is None else end, ident)
        return fields if message is None else fields + (message,)

    exact = quoted("Paddles turn.")
    marked = '<!--g:t-->' + exact + '<!--/g-->'
    claim = {"id": "PB-0001", "status": "active", "pointers": []}

    # ER-20: mismatched prefixes and intervening fences do not affect pairing.
    fixtures.case(prose="> <!-- gen:begin x -->\t \n\u201d\n~~~\n<!-- gen:end x -->\n~~~\n"
                        "[signed:MISSING:1]\n<!-- gen:end x -->\v\n" + exact)
    fixtures.case(prose="<!-- gen:begin x -->\n[signed:MISSING:1]\n<!-- gen:end y -->",
                  expected=[hit("QUO-05", "MISSING:1", 2)])
    fixtures.case(prose="- <!-- gen:begin x -->\n[signed:MISSING:1]\n<!-- gen:end x -->",
                  expected=[hit("QUO-05", "MISSING:1", 2)])
    fixtures.case(claims=[dict(claim, assertion=marked)])
    fixtures.case(claims=[dict(claim, assertion="<!--g:t--> owner-signed <!--/g-->")],
                  expected=[hit("QUO-12", line=6, path="claims.json")])
    fixtures.case(prose=json.dumps({"assessment": marked, "last_full_qualification": {"assessment": ""}},
                                  indent=2, sort_keys=True) + "\n", role="lock",
                  expected=[hit("QUO-04", line=2, message="quotation overlaps a generated region")])
    fixtures.case(prose="Read <!----> <!--/g--> and stop.\n", role="procedure")
    for text in ("<!--g:t-->\nowner-signed\n<!--/g-->", "| <!--g:t--> owner-signed | <!--/g--> |"):
        fixtures.case(prose=text, expected=[hit("QUO-12", end=3 if "\n" in text else 1)])

    # ER-24: overlaps preserve both spans, while prefixes stay outside them.
    overlap = hit("QUO-04", message="quotation overlaps a generated region")
    fixtures.case(prose=marked, expected=[overlap])
    fixtures.case(prose="<!--g:t-->[signed:MISSING:1]<!--/g-->",
                  expected=[hit("QUO-05", "MISSING:1")])
    text = "Before <!--g:a-->A<!--/g--> and <!--g:b-->B<!--/g-->."
    fixtures.case(prose=quoted(text), registry=fixture_registry([("DOC:1", text)]), expected=[overlap])
    text = "Before. [signed:MISSING:1] After."
    fixtures.case(prose=quoted(text), registry=fixture_registry([("DOC:1", text)]))
    fixtures.case(prose="\u201cBefore. [signed:MISSING:1] After.",
                  expected=[hit("QUO-04", message="opening mark without a closing mark"), hit("QUO-05", "MISSING:1")])
    block, = markdown_blocks(["> a \u201cPaddles", "> turn.\u201d [signed:DOC:1] b"])
    scope, = block.scopes()
    scan = scan_scope(scope)
    ensure(scan.quotes[0].inner == "Paddles\nturn." and
           Counter(scope_word_classes(scope, scan)) == {"markup": 2, "quoted": 3, "hand": 2},
           "quote preserves line breaks but does not cover later prefixes")
    fixtures.case(prose="> a b \u201cPaddles\n> turn.\u201d\n> [signed:DOC:1] c d", role="procedure")

    # ER-25: use N(text) as one paragraph, without recognizing exempt spans.
    for text in ('Every\n> blue and green checked record persists.',
                 '\u201c12 blue states persist.\u201d [signed:MISSING:1]'):
        fixtures.case(prose=quoted(normalize(text)), registry=fixture_registry([("DOC:1", text)]),
                      expected=[hit("QUO-07", "DOC:1")])

    # ER-26: token matching is cell-local, exemptions and counts are row-wide.
    terms = [{"term": "safety latch", "excerpts": ["DOC:1"]},
             {"term": "spare wheel", "excerpts": ["DOC:2"]},
             {"term": "repair pin", "excerpts": ["DOC:2"]}]
    registry = fixture_registry([("DOC:1", "Paddles turn."), ("DOC:2", "Sails rise.")],
                                aliases=["MAP-X"], terms=terms)
    fixtures.case(prose="| safety | latch | MAP | X |", registry=registry)
    fixtures.case(prose=f"| safety latch signed MAP-X | {quoted('Paddles stall.')} |", registry=registry,
                  expected=[hit("QUO-06", "DOC:1")])
    fixtures.case(prose=f"| safety latch, spare wheel | repair pin | {exact} |", registry=registry,
                  expected=[hit("QUO-11")])
    fixtures.case(prose="| safety latch signed MAP-X | [signed:DOC:1] |", registry=registry,
                  expected=[hit("QUO-11"), hit("QUO-12")])
    fixtures.case(prose="| safety latch signed MAP-X | [claim:QQ-9876] |", registry=registry)
    fixtures.case(prose="| safety latch signed MAP-X | <!--g:t-->[claim:QQ-9876]<!--/g--> |", registry=registry)
    fixtures.case(prose="| Safety latch MAP-X is named here. | Right. |\n|---|---|", registry=registry,
                  role="procedure", expected=[hit("QUO-11"), hit("QUO-12")])
    fixtures.case(prose="| A blue sail hangs low. | A red boat sails east. |", role="procedure",
                  expected=[hit("QUO-13", message="5 hand-written words exceed the procedure limit of 4")])

    # ER-27: malformed consumed fields are errors; unused fields are ignored.
    fixtures.case(mode="check-prompt", prose=exact, manifest=fixture_manifest(
        findings=[{"id": "PAINT", "quote": "DOC:1", "tier": 7, "locations": False}],
        scope=None, extra_key=["ignored"],
    ))
    for findings in ([{}], [{"id": ""}], [{"id": 7}], [{"id": "PAINT", "quote": None}]):
        fixtures.case(mode="check-prompt", prose=exact, manifest=fixture_manifest(findings=findings), status=2)
    fixtures.case(mode="check-prompt", prose=exact, manifest=fixture_manifest(
        findings=[{"id": "EMPTY", "quote": ""}, {"id": "UNKNOWN", "quote": "MISSING:1"}],
    ), expected=[hit("QUO-22", "EMPTY"), hit("QUO-22", "UNKNOWN")])

    # ER-28: source availability comes first, and missing names yield one finding.
    source = {"DOC": "Painted riverblue and sandgold.\n"}
    redacted = fixture_registry([("DOC:1", "Painted [redacted:sea] and [redacted:land].")], source=source["DOC"])
    redacted["excerpts"][0]["redactions"] = ["sea", "land"]
    fixtures.case(mode="verify-excerpts", registry=redacted,
                  expected=[hit("QUO-31", "DOC", 5, path="excerpts.json")])
    fixtures.case(mode="verify-excerpts", sources=source, registry=redacted,
                  expected=[hit("QUO-35", "DOC:1", 15, path="excerpts.json",
                                message="redaction definitions missing for land, sea")])
    redact = Redactor(["shade"], {"shade": ["amber", "amber.\nclay"]})
    ensure(relocated_span(["x", "A amber.", "clay"], "A [redacted:shade].", redact) is None,
           "a prefix-only match erased by longer redaction does not relocate")

    # ER-29: serialization is not a defect, but id locations remain textual.
    fixtures.case(prose=exact, registry=json.dumps(registry, sort_keys=True, indent=4).replace("\n", "\r\n"))
    registry["excerpts"][0]["text_sha256"] = "0" * 64
    compact = json.dumps(registry, sort_keys=True, indent=3, separators=(",", ":"))
    fixtures.case(registry=compact,
                  expected=[hit("QUO-03", "DOC:1", path="excerpts.json", message="excerpt text digest differs")])


def round_four_checks(fixtures):
    registry = fixture_registry(aliases=["MAP-X"], terms=[{"term": "safety latch", "excerpts": ["DOC:1"]}])
    text = ">safety\r\n >>\r\n>latch\r\n>MAP-X.md\r\n"
    fixtures.case(prose=fixture_lock(text), role="lock", registry=registry,
                  expected=[("QUO-11", "prose.md", 2, 2, None), ("QUO-12", "prose.md", 2, 2, None)])
    fixtures.case(claims=[{"id": "PB-0001", "status": "active", "assertion": text, "pointers": []}],
                  registry=registry,
                  expected=[("QUO-11", "claims.json", 6, 6, None), ("QUO-12", "claims.json", 6, 6, None)])

    text = '>>\u201cPaddles\r\n>\r\n> turn.\u201d\r\n>[signed:MISSING:1]\r\n'
    fixtures.case(prose=fixture_lock("", text), role="lock",
                  expected=[("QUO-05", "prose.md", 4, 4, "MISSING:1")])

    text = "># Heading\r\n> - item\r\n> | cell |\r\n> ~~~\r\n> <!-- gen:begin t -->\r\n> >\r\n"
    scope = Scope.json_paragraph(text, 2)
    ensure(len(scope.starts) == 6 and scope.text == "# Heading\n- item\n| cell |\n~~~\n<!-- gen:begin t -->\n",
           "decoded lines keep their marks and drop one trailing CR")
    fixtures.case(prose=fixture_lock(text + ">[signed:MISSING:1]\r\n> <!-- gen:end t -->"), role="lock",
                  expected=[("QUO-05", "prose.md", 2, 2, "MISSING:1")])
    text = "> <!--g:t-->\r\n>" + quoted("Paddles turn.") + "\r\n> <!--/g-->\r\n"
    fixtures.case(prose=fixture_lock(text), role="lock")


def tools_review_checks(fixtures, folder):
    # ER-42: owned JSON syntax defects are findings; non-owned inputs fail
    # before emitting anything. Neither path treats an equal repeat as valid.
    clean = '{"schema":1,"documents":[],"excerpts":[],"terms":[]}'
    parse_finding = ("QUO-03", "excerpts.json", 1, 1, None, "invalid excerpt registry JSON")
    for bad in (
        clean.replace('"schema":1', '"schema":1,"schema":1'),
        clean.replace('"schema":1', '"schema":1,"\\u0073chema":1'),
        *(clean.replace('"schema":1', '"schema":' + constant) for constant in ("NaN", "Infinity", "-Infinity")),
    ):
        fixtures.case(registry=bad, expected=[parse_finding])
        fixtures.case(registry=clean)
    claims = '{"schema":1,"claims":[],"unread":1}'
    fixtures.case(claims=claims[:-1] + ',"unread":1}', status=2)
    fixtures.case(claims=claims)
    fixtures.case(config_text=lambda cfg: json.dumps(cfg).replace('"schema": 1', '"schema": 1,"schema": 1'),
                  status=2)
    fixtures.case(config_text=json.dumps)
    fixtures.case(override=lambda cfg: cfg["budget"].update(package_max=(10**4301 - 1) // 9))
    fixtures.case(override=lambda cfg: cfg["budget"].update(package_max=(10**4300 - 1) // 9))

    # ER-43: escape the message too, without escaping other characters or
    # changing the order determined by the raw values.
    reporter = Reporter(folder)
    reporter.add("X", "a!b.md", 1, "ordinary")
    reporter.add("X", "a\nb.md", 1, "left\r\nright\\tail")
    out, err = io.StringIO(), io.StringIO()
    ensure(reporter.emit("text", out, err) == 1 and out.getvalue() ==
           r"a\nb.md:1: X left\r\nright\tail" + "\n" + "a!b.md:1: X ordinary\n",
           "text escapes CR and LF after sorting by the raw value")


def self_test(out, err):
    try:
        with tempfile.TemporaryDirectory() as folder:
            fixtures = Fixtures(Path(folder))
            vectors = list(vector_checks(folder, fixtures))
            rules = list(rule_checks(fixtures))
            interface_checks(fixtures)
            round_three_checks(fixtures)
            round_four_checks(fixtures)
            tools_review_checks(fixtures, folder)
            for number in vectors:
                print(f"self-test VEC-{number}: PASS", file=out)
            for rule in rules:
                print(f"self-test {rule}: positive PASS, negative PASS", file=out)
    except (AssertionError, InputError, OSError) as exc:
        print(f"[{TOOL}] self-test failed: {exc}", file=err)
        return 1
    return 0


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8", newline="\n")
    sys.stderr.reconfigure(encoding="utf-8", newline="\n")
    sys.exit(run(sys.argv[1:], sys.stdout, sys.stderr))
