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
import os
import posixpath
import re
import tempfile
import unicodedata
from bisect import bisect_right
from collections import Counter
from dataclasses import dataclass
from pathlib import Path
from typing import Optional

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
                start = col + len(cell) - len(text)
                text = text.rstrip(SEP)
                yield Scope(text, raw, range(start, start + len(text)), [0], self.first,
                            cell_bounds=(col, col + len(cell)))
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
    cell_bounds: tuple = None

    @classmethod
    def single(cls, text, first):
        return cls(text, text, range(len(text)), [0], first)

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


def classified_words(text, quotes=(), inline=(), inline_markers=(), whole=None):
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
        return not preceding[PREFIX.match(preceding).end():].strip(SEP)

    for word in WORDS.finditer(text):
        a, b = word.span()
        value = word.group()
        marked = covered(a, b, inline_markers)
        generated = covered(a, b, content)
        if whole is not None:
            kind = whole
        elif marked == b - a:
            kind = "marker"
        elif generated and generated + marked == b - a:
            kind = "generated"
        elif any(a < y and b > x for x, y in quotes):
            kind = "quoted"
        elif SIGNED.fullmatch(value.lstrip("(").rstrip(".,;:)")) or CLAIM.fullmatch(
            value.lstrip("(").rstrip(".,;:)")
        ):
            kind = "citation"
        elif re.fullmatch(r"[|>#*+=~:-]+", value) or (
            re.fullmatch(r"[0-9]+[.)]", value) and first_word(a)
        ):
            kind = "markup"
        else:
            kind = "hand"
        yield a, b, kind


def word_classes(*args, **kwargs):
    return (kind for _, _, kind in classified_words(*args, **kwargs))


def residual_count(scope, scan):
    return sum(k == "hand" for k in scope_word_classes(scope, scan))


def raw_word_spans(scans):
    quotes, inline, markers = [], [], []
    for scope, scan in scans:
        quotes.extend(span for q in scan.quotes if q.inner is not None for span in scope.raw_spans(q.start, q.end))
        inline.extend(span for a, b in scan.inline for span in scope.raw_spans(a, b))
        markers.extend(span for a, b in scan.markers for span in scope.raw_spans(a, b))
    return quotes, inline, markers


def scope_word_classes(scope, scan):
    return word_classes(scope.raw, *raw_word_spans([(scope, scan)]))


def table_hand_counts(scans):
    counts = [0] * len(scans)
    if scans:
        # Classify the row once, before assigning each whole word to every
        # cell with which it shares a character.
        words = classified_words(scans[0][0].raw, *raw_word_spans(scans))
        for a, b, kind in words:
            if kind == "hand":
                for i, (scope, _) in enumerate(scans):
                    start, end = scope.cell_bounds
                    if max(a, start) < min(b, end):
                        counts[i] += 1
    return counts


def text_field(value):
    return value.replace("\n", r"\n").replace("\r", r"\r")


def absolute_form(value):
    return tuple(component for component in os.path.abspath(value).split("/") if component)


class Reporter:
    def __init__(self, root):
        self.root_parts = absolute_form(root)
        self.root = Path("/").joinpath(*self.root_parts)
        self.findings = []
        self.notes = []

    def under_root(self, value):
        parts = absolute_form(value)
        depth = len(self.root_parts)
        if len(parts) > depth and parts[:depth] == self.root_parts:
            return parts[depth:]

    def input_path(self, value):
        tail = self.under_root(value)
        return self.root.joinpath(*tail) if tail else value

    def path(self, value):
        tail = self.under_root(value)
        return "/".join(tail) if tail else str(value).replace("\\", "/")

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


def read_file(file, label, *, absent_ok=False):
    try:
        with open(file, "rb") as reader:
            raw = reader.read()
        return raw, raw.decode("utf-8")
    except (FileNotFoundError, NotADirectoryError) as exc:
        if absent_ok:
            return None
        raise InputError(f"cannot read UTF-8 input {label!r}") from exc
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


def entry_path(value):
    if isinstance(value, str) and value and not value.startswith("/"):
        path = posixpath.normpath(value)
        if path not in (".", "..") and not path.startswith("../"):
            return path


def relative_path(value):
    return entry_path(value) is not None


def text_paths(config):
    return {entry["path"] for entry in config["gated"]} | set(config["exempt"]) | {config["index"]["path"]}


def evidence_paths(name, entry):
    if entry is None:
        return ()
    return entry if name == "excerpts" else (entry,)


def require_distinct_evidence(evidence):
    seen = set()
    for key, entry in evidence.items():
        for file in evidence_paths(key, entry):
            form = absolute_form(file)
            if form in seen:
                raise InputError("effective evidence entries name one file more than once")
            seen.add(form)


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
        "budget": "status file_max count_markup count_registry count_templates net_basis",
        "limits": "claim_max_words procedure_residual_max",
        "patterns": "quantifiers entities scope_window count_nouns count_window figure_nouns number_words",
        "pointers": "repo_targets excerpt_authorities number_authorities",
        "quotation": "quotable rule_authorities",
    }
    # Older configurations can still carry package_max as metadata.
    if isinstance(cfg["budget"], dict) and "package_max" in cfg["budget"]:
        require(nonnegative(cfg["budget"]["package_max"]), "budget")
        expected["budget"] += " package_max"
    for section, names in expected.items():
        require(keys(cfg[section], names), section)

    require(all(map(relative_path, cfg["records"].values())), "records")
    for name, value in cfg["evidence"].items():
        require(value is None or (
            strings(value) and all(map(relative_path, value)) if name == "excerpts" else relative_path(value)
        ), "evidence")
    index = cfg["index"]
    require(relative_path(index["path"]) and isinstance(index["lock"], str)
            and relative_path(index["lock"].replace("{model}", "m")) and nonnegative(index["cell"])
            and all(isinstance(index[k], str) for k in ("link_suffix", "prefix")), "index")
    budget = cfg["budget"]
    require(budget["status"] in ("proposed", "confirmed") and budget["net_basis"] in ("all", "budget")
            and isinstance(budget["file_max"], dict)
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

    def unique(paths, section):
        require(len(paths) == len(set(paths)), f"{section} (repeated path)")

    cfg["package"] = entry_path(cfg["package"])
    for item in cfg["gated"]:
        item["path"] = entry_path(item["path"])
    gated = [item["path"] for item in cfg["gated"]]
    cfg["exempt"] = [entry_path(path) for path in cfg["exempt"]]
    ceilings = [entry_path(path) for path in budget["file_max"]]
    unique(gated, "gated")
    unique(cfg["exempt"], "exempt")
    unique(ceilings, "budget.file_max")
    require(set(gated).isdisjoint(cfg["exempt"]), "gated and exempt (same path)")
    budget["file_max"] = dict(zip(ceilings, budget["file_max"].values()))
    for name, path in cfg["records"].items():
        cfg["records"][name] = entry_path(path)
    for name, path in cfg["evidence"].items():
        if path is not None:
            if name == "excerpts":
                paths = [entry_path(value) for value in path]
                unique(paths, "evidence.excerpts")
                cfg["evidence"][name] = paths
            else:
                cfg["evidence"][name] = entry_path(path)
    index["path"] = entry_path(index["path"])
    text = text_paths(cfg)
    data_paths = []
    for name, entry in cfg["evidence"].items():
        require(not text.intersection(evidence_paths(name, entry)), f"evidence.{name} (also a text path)")
        data_paths.extend(evidence_paths(name, entry))
    unique(data_paths, "evidence")
    return cfg


def effective_evidence(args, cfg, reporter):
    text = text_paths(cfg)
    for key in cfg["evidence"]:
        for value in evidence_paths(key, getattr(args, key)):
            parts = reporter.under_root(value)
            if parts and "/".join(parts) in text:
                raise InputError(f"--{key} names a gated, exempt or index file")

    result = {}
    for key, entry in cfg["evidence"].items():
        override = getattr(args, key)
        if override is not None:
            value = override
        elif key == "excerpts":
            value = [reporter.root / name for name in (entry or [])]
        else:
            value = reporter.root / entry if entry else None
        result[key] = value

    require_distinct_evidence(result)
    for key, value in result.items():
        if not value:
            if args.strict:
                raise InputError(f"missing effective evidence entry {key}")
            reporter.notes.append(f"no {key} evidence")
        else:
            for file in evidence_paths(key, value):
                if not os.path.isfile(reporter.input_path(file)):
                    raise InputError(f"missing evidence file {reporter.path(file)!r}")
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
    valid: bool


@dataclass
class Excerpt:
    ident: str
    document: Optional[str]
    statement: str
    normalized: str
    redactions: list
    start: str
    end: str
    path: str
    line: int
    valid: bool


class Registry:
    def __init__(self, files, reporter, *, for_verification=False):
        self.documents = {}
        self.excerpts = {}
        self.by_text = {}
        self.terms = []
        seen_docs, seen_excerpts = set(), set()
        pending_docs, pending, pending_terms = [], [], []

        # Count ids across the files that can register entries. ER-73 gives
        # well-shaped entries a registration guarantee, separate from their
        # eligibility for source verification under ER-63 (e).
        def entry_ids(items, locations):
            for obj in items:
                ident = string_or_none(obj.get("id")) if isinstance(obj, dict) else None
                yield locations.ident(ident), ident, obj

        def report_repeat(seen, ident, kind, path, line):
            if ident is None:
                return False
            repeated = ident in seen
            if repeated:
                reporter.add("QUO-03", path, line, f"duplicate {kind} id", ident)
            seen.add(ident)
            return repeated

        for file in files:
            path = reporter.path(file)
            raw, text = read_file(reporter.input_path(file), path)
            if for_verification:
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
            pending_docs.extend((path, line, ident, obj) for line, ident, obj in ranked["documents"])
            pending.extend((path, line, ident, obj) for line, ident, obj in ranked["excerpts"])
            for obj in data["terms"]:
                term = string_or_none(obj.get("term")) if isinstance(obj, dict) else None
                pending_terms.append((path, locations.term(term), term, obj))

        doc_counts = Counter(ident for _, _, ident, _ in pending_docs if ident is not None)
        excerpt_counts = Counter(ident for _, _, ident, _ in pending if ident is not None)
        term_counts = Counter(term for _, _, term, _ in pending_terms if term is not None)
        for path, line, ident, obj in pending_docs:
            repeated = report_repeat(seen_docs, ident, "document", path, line)
            shaped = (
                ident is not None and isinstance(obj.get("title"), str) and isinstance(obj.get("authority"), str)
                and isinstance(obj.get("sha256"), str) and type(obj.get("mutable")) is bool
                and strings(obj.get("aliases"))
            )
            valid = (
                shaped and keys(obj, "id title authority sha256 mutable aliases")
                and re.fullmatch(DOC_ID, ident) and obj["authority"] in AUTHORITY
                and re.fullmatch(r"[0-9a-fA-F]{64}", obj["sha256"])
            )
            if not valid:
                reporter.add("QUO-03", path, line, "invalid document entry", ident)
            if ident not in self.documents and (valid or (shaped and doc_counts[ident] == 1)):
                self.documents[ident] = Document(
                    ident, obj["authority"], obj["sha256"].lower(), obj["mutable"], obj["aliases"], path, line,
                    bool(valid) and not repeated,
                )

        for path, line, ident, obj in pending:
            repeated = report_repeat(seen_excerpts, ident, "excerpt", path, line)
            span = CITED_LINES.fullmatch(ident) if isinstance(ident, str) else None
            shaped = (
                ident is not None and isinstance(obj.get("statement"), str)
                and isinstance(obj.get("text"), str) and isinstance(obj.get("text_sha256"), str)
            )
            names = obj.get("redactions", []) if shaped else []
            valid = (
                shaped
                and (keys(obj, "id statement text text_sha256") or keys(obj, "id statement text text_sha256 redactions"))
                and span and obj["statement"] in ("normative", "descriptive")
                and strings(names)
            )
            if not valid:
                reporter.add("QUO-03", path, line, "invalid excerpt entry", ident)
            preserve = shaped and excerpt_counts[ident] == 1
            if ident in self.excerpts or not (valid or preserve):
                continue

            doc, first, last = span.groups() if span else (None, "", None)
            normalized = normalize(obj["text"])
            findings, usable = self.excerpt_findings(obj, doc, normalized, names) if valid else ([], False)
            for message in findings:
                reporter.add("QUO-03", path, line, message, ident)
            if not (usable or preserve):
                continue
            self.excerpts[ident] = Excerpt(
                ident, doc, obj["statement"], normalized, names if strings(names) else [], first, last or first,
                path, line, usable and not repeated and not findings,
            )
            if not for_verification:
                self.by_text.setdefault(normalized, []).append(ident)
        for path, line, ident, obj in pending_terms:
            shaped = ident is not None and strings(obj.get("excerpts"))
            valid = shaped and keys(obj, "term excerpts")
            if not valid:
                reporter.add("QUO-03", path, line, "invalid term entry", ident)
            elif any(excerpt_id not in self.excerpts for excerpt_id in obj["excerpts"]):
                reporter.add("QUO-03", path, line, "term refers to an unregistered excerpt", ident)
                valid = False
            if not for_verification and (valid or (shaped and term_counts[ident] == 1)):
                if len(WORDS.findall(ident)) > 1:
                    tokens = split_hyphens(ident)
                    if tokens:
                        self.terms.append((tokens, set(obj["excerpts"])))
        self.aliases = [] if for_verification else [
            tuple(split_hyphens(alias)) for doc in self.documents.values() for alias in doc.aliases
        ]

    def excerpt_findings(self, obj, doc, normalized, names):
        if doc not in self.documents:
            return ["excerpt document is not registered"], False
        try:
            digest = sha(normalized.encode("utf-8"))
        except UnicodeError:
            return ["excerpt text is not valid Unicode"], False
        findings = []
        if digest != obj["text_sha256"]:
            findings.append("excerpt text digest differs")
        if set(names) != set(REDACTION.findall(obj["text"])):
            findings.append("redaction names do not match the placeholders")
            return findings, False
        return findings, True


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
        if quote.inner is not None:
            document = self.registry.documents.get(excerpt.document)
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
                excerpt.statement == "normative" and document is not None and document.authority in allowed
            ) and self.needs_generation(excerpt):
                add("QUO-07", f"generate the scope, count or figure rather than quoting {quote.ident}")
            quotable = self.config["quotation"]["quotable"]["prompt" if context == "prompt" else "gated"]
            if document is not None and document.authority not in quotable:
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
            if kind == "body row":
                counts = table_hand_counts(scans)
            else:
                counts = [residual_count(scope, scan) for scope, scan in scans]
            maximum = max(counts, default=0)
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


def check_gated(checker, evidence):
    reporter = checker.reporter
    for entry in checker.config["gated"]:
        path = entry["path"]
        file = reporter.root / path
        data = read_file(file, path, absent_ok=True)
        if data is None:
            continue
        _, text = data
        if entry["role"] == "lock":
            for loc, assessment in lock_texts(text, path):
                checker.check_string(path, assessment, loc, "lock")
        else:
            checker.check_markdown(path, text, entry["role"])
    if evidence["claims"] is None:
        return
    file = evidence["claims"]
    path = reporter.path(file)
    _, text, data = read_json(reporter.input_path(file), path)
    if not isinstance(data, dict) or not isinstance(data.get("claims"), list):
        raise InputError(f"invalid claims input {path!r}")
    locations = EntryLines(text)
    for claim in data["claims"]:
        if not isinstance(claim, dict):
            raise InputError(f"invalid claim entry in {path!r}")
        line = locations.ident(claim.get("id"))
        if claim.get("status") == "active":
            if not isinstance(claim.get("assertion"), str) or not isinstance(claim.get("id"), str):
                raise InputError(f"invalid active claim in {path!r}")
            checker.check_string(path, claim["assertion"], line, "assertion")


def check_prompt(checker, prompt, manifest):
    reporter = checker.reporter
    _, _, data = read_json(reporter.input_path(manifest), reporter.path(manifest))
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
    _, text = read_file(reporter.input_path(prompt), path)
    checker.check_markdown(path, text, "prompt")
    for entry in findings:
        if entry.get("quote") not in checker.verbatim:
            reporter.add("QUO-22", path, 1, "manifest finding is not quoted verbatim", entry["id"])
    for ident in sorted(set(rules) - checker.verbatim):
        reporter.add("QUO-23", path, 1, "manifest rule is not quoted verbatim", ident)


def source_inputs(args, reporter):
    if args.source_map is not None:
        label = reporter.path(args.source_map)
        raw, _, sources = read_json(reporter.input_path(args.source_map), label)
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
        raw, _, redact = read_json(reporter.input_path(args.redact), label)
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
    # A supplied binding must be readable even if no valid entry uses it.
    contents = {ident: read_file(file, f"source for {ident}") for ident, file in sources.items()}
    registry = Registry(args.excerpts, reporter, for_verification=True)
    available = {}
    for doc in registry.documents.values():
        if not doc.valid:
            continue
        if doc.ident not in contents:
            reporter.add("QUO-31", doc.path, doc.line, "registered document has no source", doc.ident)
            continue
        raw, text = contents[doc.ident]
        available[doc.ident] = lines_of(text)
        if not doc.mutable and sha(raw) != doc.digest:
            reporter.add("QUO-32", doc.path, doc.line, "source digest differs", doc.ident)

    for excerpt in registry.excerpts.values():
        def add(rule, message):
            reporter.add(rule, excerpt.path, excerpt.line, message, excerpt.ident)

        if not excerpt.valid or excerpt.document not in available:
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
        if args.mode == "verify-excerpts":
            args.excerpts = [file for group in args.excerpts for file in group]
        if args.excerpts is not None and len({absolute_form(value) for value in args.excerpts}) != len(args.excerpts):
            raise InputError("--excerpts names one file more than once")
        reporter = Reporter(args.root)
        if args.mode == "verify-excerpts":
            require_distinct_evidence({key: getattr(args, key) for key in ("claims", "excerpts", "templates", "extract")})
            verify(args, reporter)
        else:
            config_path = args.config if args.config is not None else reporter.root / CONFIG
            config = load_config(reporter.input_path(config_path), reporter.path(config_path))
            evidence = effective_evidence(args, config, reporter)
            registry = Registry(evidence["excerpts"], reporter)
            checker = QuoteCheck(config, registry, reporter)
            if args.mode == "check":
                check_gated(checker, evidence)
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
        "budget": {"status": "proposed", "file_max": {}, "count_markup": False,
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
        scan = scan_scope(scope)
        actual = residual_count(scope, scan) if example.startswith("-") else table_hand_counts([(scope, scan)])[0]
        ensure(len(WORDS.findall(example)) == total and actual == hand, "procedure residual offsets")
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
        fixtures.case(
            mode="verify-excerpts", sources={"DOC": "\n".join(lines)},
            registry=fixture_registry([("DOC:1", excerpt)], mutable=True),
            expected=[("QUO-34", "excerpts.json", 15, 15, "DOC:1", f"excerpt text moved to source lines {span}")],
            vector=32,
        )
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
    fixtures.case(prose=lock, role="lock", registry=fixture_registry([("DOC:1", "B c.")]), vector=40)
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
               len(expected_text) == 14, "VEC-44 one physical line in text format")
        out = io.StringIO()
        expected_json = json.dumps(fixture_finding(("X", path, 1, 1, None, "m")), sort_keys=True) + "\n"
        ensure(reporter.emit("json", out, err) == 1 and out.getvalue() == expected_json,
               "VEC-44 JSON format preserves the original path value")
    yield 44

    vector_paths(fixtures, Path(folder))
    yield 47

    vector_serialization(Path(folder))
    yield 48

    for row, expected_counts in (
        ("| [claim:PB-0001] a b c d |", [4]),
        ("|[claim:PB-0001] a b c d |", [5]),
        ("| a b c d [claim:PB-0001]|", [5]),
        ("| x |[claim:PB-0001] a b c d |", [1, 5]),
        ("|<!--g:t-->7<!--/g--> a b c d |", [5]),
        ("| <!--g:t-->7<!--/g--> a b c d |", [4]),
        ("| \u201cA b.\u201d [signed:DOC:9]|a b c d e |", [0, 4]),
        ("| a b c d|e f g h |", [4, 4]),
        ("| a b c d e|f |", [5, 1]),
    ):
        block, = markdown_blocks([row])
        ensure(block.kind == "body row", "VEC-50 body row")
        scans = [(cell, scan_scope(cell)) for cell in block.scopes()]
        ensure(table_hand_counts(scans) == expected_counts, f"VEC-50 counts for {row!r}")
        expected = [test_hit("QUO-05", "DOC:9")] if "DOC:9" in row else []
        if max(expected_counts) > 4:
            expected.append(test_hit("QUO-13", message="5 hand-written words exceed the procedure limit of 4"))
        fixtures.case(prose=row, role="procedure", expected=expected, vector=50)
    for name, row in (("table-spaced-tail", "| a b c d [claim:PB-0001] |"),
                      ("table-spaced-middle", "| x | [claim:PB-0001] a b c d |")):
        fixtures.case(prose=row, role="procedure", name=name)
    yield 50

    vector_sources(fixtures, Path(folder))
    yield 52
    yield 53
    yield 54
    yield 55
    yield from round_8b_vectors(fixtures)
    vector_source_bindings(fixtures, Path(folder))
    yield 77
    yield 79
    vector_well_shaped_entries(fixtures)
    yield 80


def vector_well_shaped_entries(fixtures):
    registry = fixture_registry([("DOC:3", "A b."), ("DOC:5", "C d."), ("NOD:2", "E f.")],
                                authority="user-signed")
    registry["excerpts"][0]["text_sha256"] = "0" * 64
    registry_findings = [
        test_hit("QUO-03", "DOC:3", 15, path="excerpts.json", message="excerpt text digest differs"),
        test_hit("QUO-03", "NOD:2", 27, path="excerpts.json", message="excerpt document is not registered"),
    ]
    for text, findings in (
        (quoted("A b.", "DOC:3"), []),
        (quoted("X y.", "DOC:3"), [test_hit("QUO-06", "DOC:3")]),
        (quoted("A b.", "DOC:5"), [test_hit("QUO-08", "DOC:5", message="quotation matches DOC:3, not DOC:5")]),
        ("See [signed:DOC:3] for the count.", []),
        (quoted("E f.", "NOD:2"), []),
        (quoted("E f.", "NOD:4"), [test_hit("QUO-05", "NOD:4")]),
    ):
        fixtures.case(prose=text, registry=registry, expected=registry_findings + findings, vector=80)


def finding_registry():
    signed = fixture_registry([("DOC:3", "A b.")], authority="user-signed")
    finding = fixture_registry([("FND:2", "C d.")], authority="finding")
    finding["documents"][0]["id"] = "FND"
    signed["documents"].extend(finding["documents"])
    signed["excerpts"].extend(finding["excerpts"])
    return signed


def round_8b_vectors(fixtures):
    claim = {"id": "PB-0002", "status": "Active", "assertion": "Read the \u201cnotice.", "pointers": []}
    fixtures.case(claims=[claim], vector=58)
    yield 58

    registry = fixture_registry([("DOC:6", "A b.")], terms=[{"term": "halt rule", "excerpts": ["DOC:6"]}])
    for text, expected in (
        ("The halt rule holds <!--g:t-->4 [claim:PB-0007]<!--/g--> here.", ()),
        ("The halt rule holds <!--g:t-->4<!--/g--> here.", [test_hit("QUO-11")]),
        ("| the halt rule | <!--g:t-->4 [claim:PB-0007]<!--/g--> |", ()),
        ("The halt rule holds.\n\n<!-- gen:begin t -->\n4 [claim:PB-0007]\n<!-- gen:end t -->",
         [test_hit("QUO-11")]),
        ("An owner-signed limit <!--g:t-->4 [claim:PB-0007]<!--/g--> applies.", ()),
        ("An owner-signed limit <!--g:t-->4<!--/g--> applies.", [test_hit("QUO-12")]),
    ):
        fixtures.case(prose=text, registry=registry, expected=expected, vector=66)
    yield 66

    registry = finding_registry()
    authority = test_hit("QUO-09", "FND:2", message="finding is not a permitted authority for FND:2 in this context")
    for text, expected in (
        (quoted("A b.", "DOC:4"), test_hit("QUO-05", "DOC:4")),
        (quoted("X y.", "DOC:4"), test_hit("QUO-05", "DOC:4")),
        (quoted("C d.", "FND:9"), test_hit("QUO-05", "FND:9")),
        (quoted("C d.", "FND:2"), authority),
    ):
        fixtures.case(prose=text, registry=registry, expected=[expected], vector=67)
    fixtures.case(prose=quoted("C d.", "FND:2"), registry=json.dumps(registry)[:-1], expected=[
        test_hit("QUO-03", path="excerpts.json", message="invalid excerpt registry JSON"),
        test_hit("QUO-05", "FND:2"),
    ], vector=67)
    yield 67

    registry = fixture_registry([("FND:2", "C d.")], authority="finding")
    registry["documents"][0]["id"] = "FND"
    for text, expected in (
        ("See [signed:FND:2] for the count.", ()),
        ("See [signed:FND:9] for the count.", [test_hit("QUO-05", "FND:9")]),
        (quoted("C d.", "FND:2"), [authority]),
    ):
        fixtures.case(prose=text, registry=registry, expected=expected, vector=68)
    yield 68

    registry = fixture_registry()
    doc, = registry["documents"]
    lines = [
        "{", '  "schema": 1,', '  "documents": [', "    " + json.dumps(doc), "  ],",
        '  "excerpts": [],', '  "terms": [', "    {", "", "", "", "", "",
        '      "term": "halt rule",', '      "excerpts": ["DOC:8"]', "    }", "  ]", "}",
    ]
    fixtures.case(registry="\n".join(lines) + "\n", expected=[
        test_hit("QUO-03", "halt rule", 14, path="excerpts.json", message="term refers to an unregistered excerpt"),
    ], vector=69)
    registry["terms"] = [{"excerpts": []}]
    fixtures.case(registry=registry, expected=[
        test_hit("QUO-03", path="excerpts.json", message="invalid term entry"),
    ], vector=69)
    yield 69

    source = "A b.\nX y.\n"
    good = fixture_registry([("DOC:1", "A b."), ("DOC:2", "C d.")], source=source)
    first, second = good["excerpts"]
    bad = dict(good, excerpts=[first, dict(second, text_sha256="0" * 64)])
    for data, expected in (
        (bad, test_hit("QUO-03", "DOC:2", 21, path="excerpts.json", message="excerpt text digest differs")),
        (good, test_hit("QUO-33", "DOC:2", 21, path="excerpts.json")),
        ("[", test_hit("QUO-03", path="excerpts.json", message="invalid excerpt registry JSON")),
    ):
        fixtures.case(mode="verify-excerpts", sources={"DOC": source}, registry=data, expected=[expected], vector=70)
    yield 70


def fixture_lock(top, nested=""):
    return json.dumps({"assessment": top, "last_full_qualification": {"assessment": nested}},
                      indent=2, sort_keys=True) + "\n"


class Fixtures:
    def __init__(self, folder):
        self.folder = folder
        self.count = 0
        self.runs = []

    def case(self, *, mode="check", prose="", role="narrative", registry=None, extra_registries=(), claims=None,
             manifest=None, sources=None, redact=None, override=None, config_text=None, tail=(), expected=(),
             status=None, use_source_map=False, name=None, vector=None, related=()):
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
        return self.cli(name or f"fixture-{self.count}", argv + list(tail), expected, status,
                        vector=vector, related=related)

    def cli(self, name, argv, expected=(), status=None, *, vector=None, related=(), stderr_contains=()):
        target = int(bool(expected)) if status is None else status
        rules = tuple(record[0] for record in expected)
        self.runs.append((name, vector, target, rules))
        regression = dict(REGRESSIONS).get(name)
        context = [f"VEC-{vector}"] if vector is not None else list(dict.fromkeys(related or rules))
        if regression:
            context.append(regression)
        label = " ".join([name, *context])
        try:
            out, err = io.StringIO(), io.StringIO()
            code = run(argv, out, err)
            ensure(code == target, f"expected status {target}, got {code}")
            want = expected_stdout(fixture_finding(record) for record in expected)
            actual = out.getvalue().encode("utf-8")
            ensure(stdout_matches(actual, want), f"stdout differs from expected {want!r}")
            if code == 2:
                ensure(not actual and err.getvalue().startswith("[evidence-quotes] error: "), "input-error streams")
            else:
                summary = f"{len(expected)} finding(s)" if expected else "clean"
                ensure(err.getvalue().endswith(f"[evidence-quotes] {summary}\n"), "missing summary")
            for fragment in stderr_contains:
                ensure(fragment in err.getvalue(), f"stderr lacks {fragment!r}")
        except Exception as exc:
            raise AssertionError(f"{label}: {exc}") from None

    def rule_pair(self, stem, expected, bad, good):
        rules = tuple(record[0] for record in expected)
        ensure(rules, f"{stem}: failing fixture has no expected rule")
        for suffix, findings, params in (("bad", expected, bad), ("ok", (), good)):
            name = f"{stem}.{suffix}"
            try:
                self.case(expected=findings, name=name, related=rules, **params)
            except OSError as exc:
                raise AssertionError(f"{name} {'/'.join(dict.fromkeys(rules))}: fixture setup failed") from exc


def expected_stdout(findings):
    return "".join(json.dumps(finding, sort_keys=True) + "\n" for finding in findings).encode("ascii")


def stdout_matches(actual, expected):
    return actual == expected


def test_hit(rule, ident=None, line=1, end=None, path="prose.md", message=None):
    fields = (rule, path, line, line if end is None else end, ident)
    return fields if message is None else fields + (message,)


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


def vector_serialization(folder):
    finding = {"class": "support", "end_line": 1, "id": None, "line": 1, "message": "m",
               "path": "a.md", "rule": "X", "tool": "evidence-quotes", "unit": None}
    literal = (b'{"class": "support", "end_line": 1, "id": null, "line": 1, "message": "m", "path": "a.md", '
               b'"rule": "X", "tool": "evidence-quotes", "unit": null}\n')
    for message, wanted in (
        ("m", literal),
        ("caf\u00e9", literal.replace(b'"message": "m"', b'"message": "caf\\u00e9"')),
    ):
        sample = dict(finding, message=message)
        reporter = Reporter(folder)
        reporter.findings.append(sample)
        out, err = io.StringIO(), io.StringIO()
        expect = expected_stdout([dict(finding, message=message)])
        ensure(expect == wanted and reporter.emit("json", out, err) == 1 and
               stdout_matches(out.getvalue().encode("utf-8"), expect), "VEC-48 canonical JSON bytes")
    mismatches = (
        (json.dumps(dict(reversed(list(finding.items())))) + "\n").encode("ascii"),
        literal.replace(b'"rule": "X"', b'"rule": "X", "rule": "X"'),
        literal.replace(b'"line": 1', b'"line": true'),
    )
    ensure(all(not stdout_matches(value, literal) for value in mismatches), "VEC-48 rejects all three variants")


def vector_paths(fixtures, folder):
    p = "formal/parallel_backend"
    e = "formal/evidence/parallel_backend"

    def expand(path):
        return "/".join({"P": p, "E": e}.get(component, component) for component in path.split("/"))

    def appendix():
        cfg = test_config("narrative")
        cfg["package"] = p
        cfg["gated"] = [{"path": p + "/" + name, "role": role} for name, role in (
            ("README.md", "narrative"), ("REQUALIFICATION.md", "procedure"), ("KIND-TABLE.md", "record"),
            ("FORM-RECORDS.md", "record"), ("RANKING-START-RETRY.md", "record"),
            ("FIDELITY-I1A-L.md", "record"), ("source.lock", "lock"),
        )]
        cfg["exempt"] = [p + "/variants/README.md", p + "/variants/OUTCOMES.md"]
        cfg["records"] = {"lock": p + "/source.lock", "results": p + "/expected/results.tsv",
                          "sensitivity": p + "/sensitivity.txt"}
        cfg["evidence"] = {"claims": e + "/claims.json", "excerpts": [e + "/excerpts.json"],
                           "templates": e + "/templates.json", "extract": e + "/run-extract.json"}
        cfg["index"].update(path="formal/README.md", lock="formal/{model}/source.lock")
        cfg["budget"]["file_max"] = {p + "/README.md": 3000}
        cfg["pointers"]["repo_targets"] = [
            p + "/expected/*.tsv", p + "/sensitivity.txt", p + "/variants/manifest.json",
            p + "/variants/OUTCOMES.md", p + "/*.py", "formal/*/source.lock",
            "src/*", "test/*", "backport/*", "include/*", "scripts/*",
        ]
        return cfg

    root = folder / "path-cases"

    def put(path, text):
        path = root / expand(path)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text if isinstance(text, str) else json.dumps(text) + "\n", encoding="utf-8")
        return str(path)

    base = appendix()
    for entry in base["gated"]:
        put(entry["path"], fixture_lock("") if entry["role"] == "lock" else "")
    for name in ("a.md", "A.md", "b.md", "a:b.md", "a\\b.md"):
        put("P/" + name, "Read the signed note.")
    put("P/v.md", "")
    put("E/claims.json", {"schema": 1, "prefix": "PB", "claims": []})
    put("E/templates.json", {"schema": 1, "templates": []})
    put("E/run-extract.json", {"schema": 1, "records": []})
    for name in ("excerpts.json", "x.json"):
        put("E/" + name, fixture_registry())
    config_file = put("config.json", base)
    check_argv = ["check", "--root", str(root), "--config", config_file, "--format", "json"]
    def gates(*entries):
        return [v if isinstance(v, tuple) else (v, "record") for v in entries]

    cases = (
        (gates(("P/a.md", "narrative"), "./P/a.md"), [], {}, None, None),
        (gates("P/a.md", "./P/a.md"), [], {}, None, None),
        (gates("P/a.md", "P/a.md"), [], {}, None, None),
        (gates("P//a.md", "P/./a.md"), [], {}, None, None),
        (gates("P/x/../a.md", "P/a.md/"), [], {}, None, None),
        (gates("P/a.md"), ["P/v.md", "./P/v.md"], {}, None, None),
        (gates("P/a.md"), [], {"P/a.md": 10, "./P/a.md": 20}, None, None),
        (gates("P/a.md"), [], {"P/a.md": 10, "./P/a.md": 10}, None, None),
        (gates("P/a.md"), ["./P/a.md"], {}, None, None),
        (None, None, None, ["E/x.json", "./E/x.json"], None),
        (gates("../P/a.md"), [], {}, None, None),
        (gates("/P/a.md"), [], {}, None, None),
        (gates("P/a.md"), ["P/../.."], {}, None, None),
        (gates("P/a.md"), [""], {}, None, None),
        (gates(("./P/a.md", "narrative")), [], {"P/a.md": 10}, None, ("P/a.md",)),
        (gates(("P/x/../a.md", "narrative")), [".//P/v.md"], {}, None, ("P/a.md",)),
        (gates("P/a.md", "P/A.md"), [], {}, None, ("P/A.md", "P/a.md")),
        (gates("P/a:b.md", "P/a\\b.md"), [], {"P/a:b.md": 10}, None, ("P/a:b.md", "P/a\\b.md")),
        (gates("P/a.md", "P/b.md"), ["P/v.md"], {"P/a.md": 10, "P/b.md": 10}, None, ("P/a.md", "P/b.md")),
        (None, None, None, None, ()),
    )
    ensure(sum(expected is None for _, _, _, _, expected in cases) == 14 and len(cases) == 20,
           "VEC-47 has fourteen invalid and six valid configs")
    for n, (gated, exempt, ceilings, excerpts, expected) in enumerate(cases, 1):
        cfg = appendix()
        if gated is not None:
            cfg["gated"] = [{"path": expand(path), "role": role} for path, role in gated]
        if exempt is not None:
            cfg["exempt"] = list(map(expand, exempt))
        if ceilings is not None:
            cfg["budget"]["file_max"] = {expand(path): value for path, value in ceilings.items()}
        if excerpts is not None:
            cfg["evidence"]["excerpts"] = list(map(expand, excerpts))
        put("config.json", cfg)
        outputs = [test_hit("QUO-12", path=expand(path)) for path in (expected or ())]
        for strict in ([], ["--strict"]):
            fixtures.cli(f"VEC-47 config {n}{' strict' if strict else ''}", check_argv + strict,
                         outputs, status=2 if expected is None else None, vector=47)

    put("config.json", base)
    example = os.path.relpath(root / e / "x.json")
    prompt = put("prompt.md", quoted("Paddles turn."))
    manifest = put("manifest.json", fixture_manifest())
    source = put("source.md", "Paddles turn.\n")
    for argv in (
        check_argv,
        ["check-prompt", "--root", str(root), "--config", config_file, "--format", "json",
         prompt, "--manifest", manifest],
        ["verify-excerpts", "--root", str(root), "--format", "json", "--source", "DOC=" + source],
    ):
        once = argv + ["--excerpts", example]
        fixtures.cli(f"VEC-47 {argv[0]} single option", once, vector=47)
        for option in (example, "./" + example):
            fixtures.cli(f"VEC-47 {argv[0]} repeated option", once + ["--excerpts", option], status=2, vector=47)

    # The two spellings are files even when one reads through a link to the other.
    (root / p / "link.md").symlink_to("a.md")
    base["gated"] = [{"path": p + "/" + name, "role": "record"} for name in ("link.md", "a.md")]
    put("config.json", base)
    fixtures.cli("gated-link-and-target", check_argv,
                 [test_hit("QUO-12", path=p + "/" + name) for name in ("a.md", "link.md")])
    base["gated"].pop()
    put("config.json", base)
    fixtures.cli("gated-link", check_argv, [test_hit("QUO-12", path=p + "/link.md")])
    link = root / "alias.json"
    link.symlink_to(e + "/x.json")
    source_off = Path(source).parent / "not-a-directory" / ".." / "source.md"
    fixtures.cli("source-through-missing-component",
                 ["verify-excerpts", "--root", str(root), "--format", "json", "--excerpts", str(link),
                  "--source", "DOC=" + str(source_off)], status=2)
    fixtures.cli("excerpt-link-location",
                 ["verify-excerpts", "--root", str(root), "--format", "json", "--excerpts", str(link),
                  "--source-map", put("map.json", {})], [test_hit("QUO-31", "DOC", 1, path="alias.json")])
    base = appendix()
    path_with_backslash = "notes\\back-page.md"
    put(path_with_backslash, "")
    base["exempt"] = [path_with_backslash]
    put("config.json", base)
    fixtures.cli("backslash-exempt-name", check_argv)
    base["exempt"].append("./" + path_with_backslash)
    put("config.json", base)
    fixtures.cli("backslash-exempt-repeat", check_argv, status=2)
    vector_path_errata(fixtures, root, put, appendix, check_argv, prompt, manifest)


def vector_path_errata(fixtures, root, put, appendix, check_argv, prompt, manifest):
    p = "formal/parallel_backend"
    e = "formal/evidence/parallel_backend"
    index = "formal/README.md"
    put(index, "Read the signed note.")
    prompt_argv = ["check-prompt", *check_argv[1:], prompt, "--manifest", manifest]

    def gate(config, path, role="record"):
        config["gated"].append({"path": path, "role": role})

    def config_runs(vector, name, config, status=0, expected=()):
        put("config.json", config)
        for argv in (check_argv, prompt_argv):
            outputs = expected if argv[0] == "check" else ()
            for strict in (False, True):
                if strict and config["evidence"]["claims"] is None and status == 0:
                    # ER-02, not (f), rejects the null entry in strict mode.
                    wanted = 2
                else:
                    wanted = status if not outputs else 1
                fixtures.cli(f"{name}-{argv[0]}-{'strict' if strict else 'ordinary'}",
                             argv + (["--strict"] if strict else []),
                             outputs if wanted == 1 else (), status=wanted, vector=vector)

    count = Counter()
    for n in range(7):
        cfg = appendix()
        if n < 3:
            gate(cfg, (e + "/claims.json", "./" + e + "/templates.json", e + "/run-extract.json")[n])
        elif n == 3:
            cfg["exempt"].append(e + "/excerpts.json")
        elif n == 4:
            cfg["index"]["path"] = e + "/templates.json"
        elif n == 5:
            gate(cfg, e + "/claims.json")
            cfg["evidence"]["claims"] = None
        else:
            gate(cfg, index, "narrative")
        status = 2 if n < 5 else 0
        count[status] += 1
        expect = [test_hit("QUO-12", path=index)] if n == 6 else []
        config_runs(52, f"config-{n + 1}", cfg, status, expect)
    ensure(count == {2: 5, 0: 2}, "VEC-52 config outcomes")

    put("config.json", appendix())
    put(p + "/README.md", {"schema": 1, "prefix": "PB", "claims": []})
    put(p + "/variants/README.md", "")
    previous = os.getcwd()
    try:
        os.chdir(root)
        fixtures.cli("gated-claims-option", check_argv + ["--claims", p + "/README.md"], status=2, vector=52)
    finally:
        os.chdir(previous)
    for name, path in (
        ("claims", f"{p}/unused/../README.md"),
        ("excerpts", "./formal/README.md"),
        ("templates", p + "/variants/./README.md"),
        ("extract", p + "/REQUALIFICATION.md"),
    ):
        for argv in (check_argv, prompt_argv):
            fixtures.cli(f"text-option-{name}-{argv[0]}", argv + ["--" + name, str(root / path)], status=2)

    put("leaf", "")
    (root / "d.md").symlink_to("gone.md")
    (root / "dir.md").mkdir()
    for name, status in (("nodir/a.md", 0), ("leaf/a.md", 0), ("d.md", 0), ("dir.md", 2)):
        cfg = appendix()
        gate(cfg, name)
        # check-prompt does not open gated inputs.
        put("config.json", cfg)
        fixtures.cli(f"gated-{name}", check_argv, status=status, vector=53)
    cfg = appendix()
    cfg["index"]["path"] = "leaf/README.md"
    config_runs(53, "absent-index", cfg)
    cfg = appendix()
    claims = root / cfg["evidence"]["claims"]
    saved = claims.read_bytes()
    claims.unlink()
    claims.mkdir()
    try:
        config_runs(53, "directory-as-evidence", cfg, status=2)
    finally:
        claims.rmdir()
        claims.write_bytes(saved)

    for lock in (
        "formal/{model}/rec{x}.lock",
        "formal/{model}/rec{.lock",
        "formal/{{model}}.lock",
        "formal/{model}/{model}.lock",
        "formal/parallel_backend/source.lock",
    ):
        cfg = appendix()
        cfg["index"]["lock"] = lock
        config_runs(54, lock, cfg)
    vector_evidence_roles(fixtures, root, put, appendix, config_runs, check_argv, prompt_argv)


def vector_evidence_roles(fixtures, root, put, appendix, config_runs, check_argv, prompt_argv):
    # VEC-79's option cases need four valid data files, not just four paths.
    base = appendix()
    paths = base["evidence"]
    bindings = {key: hashlib.sha256(key.encode("ascii")).hexdigest()
                for key in ("checker_digest", "expected_digest", "source_digest")}
    lfq = dict(bindings, assessment="", configuration_count=1, outcome_summary={"fail": 0, "pass": 1},
               date="2031-01-02", tier="full")
    put(base["records"]["lock"], json.dumps(dict(lfq, last_full_qualification=lfq), sort_keys=True, indent=2) + "\n")
    name = "base.panel.sc"
    row = [name, 7, 9, 2, "pass", hashlib.sha256(b"record").hexdigest()]
    put(base["records"]["results"],
        "name\tstates\ttransitions\tterminal_states\toutcome\tsemantic_sha256\n" + "\t".join(map(str, row)) + "\n")
    put(base["records"]["sensitivity"], "")
    put(paths["claims"], {"schema": 1, "prefix": "PB", "claims": []})
    put(paths["templates"], {"schema": 1, "templates": []})
    put(paths["excerpts"][0], fixture_registry())
    data = {
        "binding": dict(bindings, configuration_count=1, journal_sha256=hashlib.sha256(b"journal").hexdigest()),
        "constants": dict(anchors=0, controls=0, controls_declared_fail=0, max_states=100, mutants=0, pins_count=0,
                          pins_line=0, scenarios=1, steps_i1a=0, steps_i1b=0),
        "run": dict(jobs=None, max_worker_rss_kib=None, summary_sha256=None, wall_seconds=None),
        "fields": ("name kind who scenario mode outcome states transitions drain assert_coverage acyclic "
                   "livelock_checked first witnesses").split(),
    }
    record = [name, "base", "base", "panel", "sc", "pass", 7, 9, False, False, None, False, "", []]
    lines = ["{", '  "schema": 1,']
    lines.extend(f'  "{key}": {json.dumps(item, sort_keys=True)},' for key, item in data.items())
    lines.extend(['  "records": [', "    " + json.dumps(record, sort_keys=True), "  ]", "}"])
    put(paths["extract"], "\n".join(lines) + "\n")
    alternate = "alternate.json"
    put(alternate, {"schema": 1, "prefix": "PB", "claims": []})

    cases = (
        ("templates-claims", {"templates": paths["claims"]}, 2),
        ("extract-claims", {"extract": "./" + paths["claims"]}, 2),
        ("excerpts-templates", {"excerpts": [*paths["excerpts"], paths["templates"]]}, 2),
        ("templates-with-null-claims", {"templates": paths["claims"], "claims": None}, 0),
    )
    ensure(Counter(status for _, _, status in cases) == {2: 3, 0: 1}, "VEC-79 config outcomes")
    for label, roles, status in cases:
        cfg = appendix()
        cfg["evidence"].update(roles)
        config_runs(79, label, cfg, status=status)
    invalid = appendix()
    invalid["evidence"]["templates"] = paths["claims"]
    put("config.json", invalid)
    for argv in (check_argv, prompt_argv):
        fixtures.cli(f"{argv[0]}-config-role-conflict-hidden-by-option",
                     argv + ["--templates", str(root / paths["templates"])], status=2,
                     stderr_contains=("evidence (repeated path)",))
    put("config.json", base)
    previous = os.getcwd()
    try:
        os.chdir(root)
        for argv in (check_argv, prompt_argv):
            strict = argv + ["--strict"]
            fixtures.cli(f"{argv[0]}-option-control", strict, vector=79)
            fixtures.cli(f"{argv[0]}-config-option-conflict",
                         strict + ["--templates", paths["claims"]], status=2, vector=79,
                         stderr_contains=("effective evidence entries name one file more than once",))
            fixtures.cli(f"{argv[0]}-both-options-conflict",
                         strict + ["--claims", alternate, "--templates", "./" + alternate], status=2, vector=79,
                         stderr_contains=("effective evidence entries name one file more than once",))
    finally:
        os.chdir(previous)


def vector_sources(fixtures, folder):
    root = folder / "source-paths"
    extra = root / "extra"
    (extra / "sub").mkdir(parents=True)
    (root / "doc.md").write_text("A different passage.\n", encoding="utf-8")
    source = "The selected passage.\n"
    (extra / "doc.md").write_text(source, encoding="utf-8")
    registry = fixture_registry(source=source)
    registry["excerpts"] = []
    (root / "excerpts.json").write_text(json.dumps(registry, indent=2) + "\n", encoding="utf-8")
    (root / "link").symlink_to("extra/sub", target_is_directory=True)
    argv = ["verify-excerpts", "--root", str(root), "--format", "json", "--excerpts", "excerpts.json"]
    mapped = argv + ["--source-map", "extra/map.json"]
    bad_digest = [test_hit("QUO-32", "DOC", 5, path="excerpts.json")]

    def set_map(value):
        (extra / "map.json").write_text(json.dumps({"DOC": value}), encoding="utf-8")

    previous = os.getcwd()
    try:
        os.chdir(root)
        for value, expected in (("extra/doc.md", ()), ("doc.md", bad_digest), ("link/../doc.md", ())):
            set_map(value)
            fixtures.cli(f"source-map-{value}", mapped, expected, vector=55)
            fixtures.cli(f"source-option-{value}", argv + ["--source", "DOC=" + value], expected, vector=55)
        set_map("nofile.md")
        fixtures.cli("source-map-absent", mapped, status=2, vector=55)
        set_map("extra/doc.md/")
        fixtures.cli("source-map-trailing-slash", mapped, status=2)
    finally:
        os.chdir(previous)


def vector_source_bindings(fixtures, folder):
    root = folder / "all-source-bindings"
    (root / "sub").mkdir(parents=True)
    (root / "adir").mkdir()
    text = "A short passage.\n"
    (root / "doc.md").write_text(text, encoding="utf-8")
    (root / "sub" / "doc.md").write_text("A different passage.\n", encoding="utf-8")
    (root / "invalid-utf8.md").write_bytes(b"\xff\n")
    private = root / "no-read.md"
    private.write_text(text, encoding="utf-8")
    private.chmod(0)

    registry = fixture_registry(authority="record", source=text)
    registry["excerpts"] = []
    doc, = registry["documents"]
    wrong_sha = dict(registry, documents=[dict(doc, sha256="0" * 64)])
    bad_document = dict(registry, documents=[dict(doc, authority="bogus")])
    failure = test_hit("QUO-03", path="excerpts.json", message="invalid excerpt registry JSON")
    bad_entry = test_hit("QUO-03", "DOC", 5, path="excerpts.json", message="invalid document entry")
    missing = test_hit("QUO-31", "DOC", 5, path="excerpts.json")
    bound = {"DOC": "doc.md"}
    base_args = ["verify-excerpts", "--format", "json", "--excerpts", "excerpts.json"]

    def registry_text(value):
        (root / "excerpts.json").write_text(
            value if isinstance(value, str) else json.dumps(value, indent=2) + "\n", encoding="utf-8")

    def bindings_run(label, bindings, expected, status, vector=None, subroot=".", note=()):
        for form in ("direct", "map"):
            if form == "map":
                (root / "map.json").write_text(json.dumps(bindings), encoding="utf-8")
                options = ["--source-map", "map.json"]
            else:
                options = ["--source"] + [f"{ident}={path}" for ident, path in bindings.items()]
            fixtures.cli(f"{label}-{form}", base_args + ["--root", subroot, *options],
                         expected, status=status, vector=vector, stderr_contains=note)

    previous = os.getcwd()
    try:
        os.chdir(root)
        for label, bindings, entries, expected, status, subroot in (
            ("only-doc", bound, registry, (), 0, "."),
            ("appendix-readable", dict(bound, APPENDIX="doc.md"), registry, (), 0, "."),
            ("appendix-missing", dict(bound, APPENDIX="missing.md"), registry, (), 2, "."),
            ("appendix-directory", dict(bound, APPENDIX="adir"), registry, (), 2, "."),
            ("appendix-through-file", dict(bound, APPENDIX="doc.md/x"), registry, (), 2, "."),
            ("only-appendix-readable", {"APPENDIX": "doc.md"}, registry, [missing], 1, "."),
            ("only-appendix-missing", {"APPENDIX": "missing.md"}, registry, (), 2, "."),
            ("bad-digest-and-missing-appendix", dict(bound, APPENDIX="missing.md"), wrong_sha, (), 2, "."),
            ("broken-registry-readable-source", bound, "[", [failure], 1, "."),
            ("broken-registry-missing-source", {"DOC": "missing.md"}, "[", (), 2, "."),
            ("invalid-doc-readable-source", bound, bad_document, [bad_entry], 1, "."),
            ("invalid-doc-missing-source", {"DOC": "missing.md"}, bad_document, (), 2, "."),
            ("source-relative-to-cwd", bound, registry, (), 0, "sub"),
        ):
            registry_text(entries)
            bindings_run(label, bindings, expected, status, vector=77, subroot=subroot)

        registry_text(registry)
        for label, path in (("extra-source-trailing-slash", "doc.md/"), ("extra-source-invalid-utf8", "invalid-utf8.md")):
            bindings_run(label, dict(bound, APPENDIX=path), (), 2, note=("source for APPENDIX",))
        # Privileged accounts may be able to read mode-000 files. The
        # platform open, rather than the mode bits alone, decides the result.
        readable = os.access(private, os.R_OK)
        bindings_run("extra-source-no-read", dict(bound, APPENDIX="no-read.md"), (), 0 if readable else 2,
                     note=() if readable else ("source for APPENDIX",))

        argv = base_args + ["--root", ".", "--source", "DOC=doc.md"]
        fixtures.cli("verify-distinct-explicit-roles", argv + ["--templates", "map.json"])
        fixtures.cli("verify-shared-explicit-roles", argv + ["--templates", "./excerpts.json"], status=2,
                     stderr_contains=("effective evidence entries name one file more than once",))
    finally:
        os.chdir(previous)
        private.chmod(0o600)


# The clauses below are the alternatives in the rule statements, not in
# the implementation. Separator rows need no QUO-13 fixture under ER-48.
INVENTORY = [
    ("QUO-03", "or it does not parse", "registry-parse.bad", "registry-parse.ok"),
    ("QUO-03", "or schema is not 1", "registry-schema.bad", "registry-schema.ok"),
    ("QUO-03", "or a key set differs from 6.1", "registry-keys.bad", "registry-keys.ok"),
    ("QUO-03", "or an id breaks its grammar", "registry-id-grammar.bad", "registry-id-grammar.ok"),
    ("QUO-03", "or an id repeats", "registry-repeat.bad", "registry-repeat.ok"),
    ("QUO-03", "or an excerpt's document is not registered", "registry-document.bad", "registry-document.ok"),
    ("QUO-03", "or an authority is not one of the listed values", "registry-authority.bad", "registry-authority.ok"),
    ("QUO-03", "or a statement is not one of the listed values", "registry-statement.bad", "registry-statement.ok"),
    ("QUO-03", "or text_sha256 is wrong", "registry-digest.bad", "registry-digest.ok"),
    ("QUO-03", "or a term's excerpt does not exist", "registry-term.bad", "registry-term.ok"),
    ("QUO-03", "or placeholders are not exactly the names in redactions", "registry-redaction.bad",
     "registry-redaction.ok"),
    ("QUO-03", "ER-73 excess key on a well-shaped document", "live-document-key.bad", "live-document-key.ok"),
    ("QUO-03", "ER-73 excess key on a well-shaped excerpt", "live-excerpt-key.bad", "live-excerpt-key.ok"),
    ("QUO-03", "ER-73 excess key on a well-shaped term", "live-term-key.bad", "live-term-key.ok"),
    ("QUO-03", "ER-73 placeholder defect on a manifest-bound excerpt", "live-redactions.bad", "live-redactions.ok"),
    ("QUO-04", "or U+201C with no U+201D after it in its block", "unclosed.bad", "unclosed.ok"),
    ("QUO-04", "or U+201C inside an open quotation", "nested.bad", "nested.ok"),
    ("QUO-04", "or closing U+201D not followed by a token", "unbound-close.bad", "unbound-close.ok"),
    ("QUO-04", "or U+201D with no open quotation", "stray-close.bad", "stray-close.ok"),
    ("QUO-04", "or a quotation span shares at least one character with an inline region",
     "cross-region.bad", "cross-region.ok"),
    ("QUO-04", "or the span crosses the region", "cross-region.bad", "cross-region.ok"),
    ("QUO-04", "or the span contains the region", "contain-region.bad", "contain-region.ok"),
    ("QUO-04", "or the span lies inside the region", "inside-region.bad", "inside-region.ok"),
    ("QUO-04", "or [signed: does not start a token matching the regex", "malformed-token.bad", "malformed-token.ok"),
    ("QUO-05", "or quotation names an unknown id", "unknown-quote.bad", "unknown-quote.ok"),
    ("QUO-05", "or pointer names an unknown id", "unknown-pointer.bad", "unknown-pointer.ok"),
    ("QUO-06", "whole differs and equals no other registered excerpt", "misquote.bad", "misquote.ok"),
    ("QUO-07", "or matches LEX-10", "generated-scope.bad", "generated-scope.ok"),
    ("QUO-07", "or matches LEX-11", "generated-count.bad", "generated-count.ok"),
    ("QUO-07", "or matches LEX-12", "generated-figure.bad", "generated-figure.ok"),
    ("QUO-07", "exempt normative under an allowed authority in procedure", "normative-procedure.bad",
     "normative-procedure.ok"),
    ("QUO-07", "exempt normative under an allowed authority in assertion", "normative-assertion.bad",
     "normative-assertion.ok"),
    ("QUO-07", "exempt not applied to prompts", "generation-prompt.bad", "generation-prompt.ok"),
    ("QUO-07", "ER-73 a bad statement is not normative", "live-statement.bad", "live-statement.ok"),
    ("QUO-07", "ER-73 a missing document cannot exempt", "live-no-document.bad", "live-no-document.ok"),
    ("QUO-07", "ER-73 a bad authority cannot exempt", "live-authority.bad", "live-authority.ok"),
    ("QUO-08", "whole differs but equals another registered excerpt", "misattributed.bad", "misattributed.ok"),
    ("QUO-09", "or not in quotation.quotable.gated", "authority-gated.bad", "authority-gated.ok"),
    ("QUO-09", "place gated files", "authority-gated.bad", "authority-gated.ok"),
    ("QUO-09", "place assertions", "authority-assertion.bad", "authority-assertion.ok"),
    ("QUO-09", "or not in quotation.quotable.prompt", "authority-prompt.bad", "authority-prompt.ok"),
    ("QUO-09", "place prompts", "authority-prompt.bad", "authority-prompt.ok"),
    ("QUO-09", "ER-73 a well-shaped document's bad authority", "live-authority.bad", "live-authority.ok"),
    ("QUO-11", "value optional s on the last token", "term-s.bad", "term-s.ok"),
    ("QUO-11", "value optional es on the last token", "term-es.bad", "term-es.ok"),
    ("QUO-12", "or token signed", "attribution-signed.bad", "attribution-signed.ok"),
    ("QUO-12", "or a document alias", "attribution-alias.bad", "attribution-alias.ok"),
    ("QUO-13", "place paragraph block", "residual-paragraph.bad", "residual-paragraph.ok"),
    ("QUO-13", "place list-item block", "residual-list.bad", "residual-list.ok"),
    ("QUO-13", "place cell of a table body row", "residual-cell.bad", "residual-cell.ok"),
    ("QUO-13", "exempt quoted", "residual-quoted.bad", "residual-quoted.ok"),
    ("QUO-13", "exempt citation", "residual-citation.bad", "residual-citation.ok"),
    ("QUO-13", "exempt generated", "residual-generated.bad", "residual-generated.ok"),
    ("QUO-13", "exempt marker", "residual-marker.bad", "residual-marker.ok"),
    ("QUO-13", "exempt markup", "residual-markup.bad", "residual-markup.ok"),
    ("QUO-13", "exempt headings", "residual-heading.bad", "residual-heading.ok"),
    ("QUO-13", "exempt header rows", "residual-header.bad", "residual-header.ok"),
    ("QUO-13", "exempt fences", "residual-fence.bad", "residual-fence.ok"),
    ("QUO-22", "or a finding has no quote", "prompt-unbound.bad", "prompt-unbound.ok"),
    ("QUO-22", "or its quote excerpt is not quoted", "prompt-pointer.bad", "prompt-pointer.ok"),
    ("QUO-22", "value empty string included", "prompt-empty.bad", "prompt-empty.ok"),
    ("QUO-22", "or beside QUO-05", "prompt-unknown.bad", "prompt-unknown.ok"),
    ("QUO-22", "or beside QUO-06", "prompt-misquote.bad", "prompt-misquote.ok"),
    ("QUO-22", "or beside QUO-08", "prompt-misattributed.bad", "prompt-misattributed.ok"),
    ("QUO-23", "or listed excerpt is not quoted verbatim", "prompt-rule.bad", "prompt-rule.ok"),
    ("QUO-23", "or id names no registered excerpt; beside QUO-05", "prompt-unknown.bad", "prompt-unknown.ok"),
    ("QUO-23", "or a quotation that is a QUO-06 finding; beside QUO-06", "prompt-misquote.bad", "prompt-misquote.ok"),
    ("QUO-23", "or a quotation that is a QUO-08 finding; beside QUO-08", "prompt-misattributed.bad",
     "prompt-misattributed.ok"),
    ("QUO-31", "whole no source given", "verification-source.bad", "verification-source.ok"),
    ("QUO-32", "whole file SHA-256 differs", "verification-digest.bad", "verification-digest.ok"),
    ("QUO-33", "whole N(text) is not a substring of N(L)", "verification-cited.bad", "verification-cited.ok"),
    ("QUO-34", "whole text found elsewhere in a mutable document", "verification-moved.bad", "verification-moved.ok"),
    ("QUO-35", "whole excerpt lists a redaction name the file lacks", "verification-redaction.bad",
     "verification-redaction.ok"),
]

OWNED_RULES = (
    "QUO-03", "QUO-04", "QUO-05", "QUO-06", "QUO-07", "QUO-08", "QUO-09", "QUO-11", "QUO-12", "QUO-13",
    "QUO-22", "QUO-23", "QUO-31", "QUO-32", "QUO-33", "QUO-34", "QUO-35",
)


REGRESSIONS = [
    ("gated-link-and-target", "ER-47 separate lexical gates even when they share a target"),
    ("gated-link", "ER-47 read a gated link under its own path"),
    ("source-through-missing-component", "ER-57 source paths do not reduce a missing directory and .."),
    ("excerpt-link-location", "ER-47, CLI-11 report QUO-31 under the excerpt option's lexical path"),
    ("backslash-exempt-name", "ER-47 a backslash in a config path is ordinary"),
    ("backslash-exempt-repeat", "ER-47 (b) repeats of exempt names with backslashes"),
    ("table-spaced-tail", "ER-51 trailing pipe kept apart from a citation"),
    ("table-spaced-middle", "ER-51 interior pipe kept apart from a citation"),
    ("text-option-claims-check", "ER-54 a claims option cannot name gated text"),
    ("text-option-claims-check-prompt", "ER-54 check-prompt rejects a claims option naming gated text"),
    ("text-option-excerpts-check", "ER-54 an excerpts option cannot name index text"),
    ("text-option-excerpts-check-prompt", "ER-54 check-prompt rejects an excerpts option naming index text"),
    ("text-option-templates-check", "ER-54 a templates option cannot name exempt text"),
    ("text-option-templates-check-prompt", "ER-54 check-prompt rejects a templates option naming exempt text"),
    ("text-option-extract-check", "ER-54 an extract option cannot name gated text"),
    ("text-option-extract-check-prompt", "ER-54 check-prompt rejects an extract option naming gated text"),
    ("source-map-trailing-slash", "ER-57 keep the trailing slash on a source path"),
    ("inline-region-quote", "ER-24 an overlap alone does not make QUO-06"),
    ("separate-quote-syntax-errors", "ER-24 QUO-04 recovers at block boundaries"),
    ("fence-opaque", "CLI-08 fence content is neither quotation syntax nor markers"),
    ("block-region-opaque", "ER-24 block-region content is not scanned"),
    ("escaped-pipe-quotation", "LEX-09 and CLI-07 escaped pipe inside a table quotation"),
    ("signed-extension-not-keyword", "QUO-12 .md stripping applies to aliases, not the keyword"),
    ("prompt-shared-misattribution", "ER-15 one misquotation triggers QUO-08, QUO-22 and QUO-23"),
    ("prompt-null-rules", "QUO-23 rules is not a list of strings"),
    ("prompt-empty-findings", "QUO-20 the manifest must name a finding"),
    ("prompt-numerical-finding", "QUO-20 prompt quotations may carry figures and finding authority"),
    ("prompt-minimal-finding", "ER-27 minimal manifest finding is read without correction fields"),
    ("prompt-minimal-unbound", "P2-12 preserve QUO-22 when quote and other unused keys are absent"),
    ("prompt-minimal-empty", "P2-12 preserve QUO-22 for an empty quote and absent unused keys"),
    ("non-null-absent-template", "ER-02 check fails on a named absent templates file"),
    ("strict-null-evidence", "ER-02 strict rejects a null effective entry"),
    ("missing-evidence-key", "ER-02 all evidence keys must be present"),
    ("invalid-utf8", "LEX-01 undecodable input is an error"),
    ("non-json-registry", "ER-42 owning tool reports malformed JSON at line 1"),
    ("active-and-retired-assertions", "QUO-15 check active but not retired assertions"),
    ("two-lock-assessments", "LEX-08 and CLI-11 test both decoded assessments at their key lines"),
    ("invalid-lock-format", "LEX-08 a lock must use runner formatting"),
    ("marker-pair-across-fence", "ER-20 match the next marker outside a fence even with a different prefix"),
    ("mismatched-marker-id", "ER-20 an unpaired marker must not hide a pointer"),
    ("marker-in-list-item", "ER-20 a marker after a list marker is ordinary text"),
    ("assertion-markers-do-not-overlap", "ER-20 a marker in an assertion does not create an overlap"),
    ("assertion-markers-do-not-mask", "ER-20 a marker in an assertion does not mask an attribution"),
    ("assessment-marker-overlap", "ER-20 and ER-24 recognize inline overlaps in assessments"),
    ("defective-marker-is-not-hand", "ER-20 and BUD-02 standalone defective inline marker is marker text, not hand"),
    ("inline-marker-across-lines", "ER-20 inline markers cannot pair across lines"),
    ("inline-marker-across-cells", "ER-20 inline markers cannot pair across cells"),
    ("quotation-entirely-inline", "ER-24 report an overlap inside a generated region without losing the span"),
    ("pointer-inside-inline", "ER-24 the quote scan can find a pointer inside an inline region"),
    ("one-quote-two-inline-regions", "ER-24 one overlap finding per quotation span"),
    ("inside-quote-not-pointer", "ER-24 a token inside a quotation is not a pointer"),
    ("failed-quote-keeps-pointer", "ER-24 an unclosed quotation does not consume a pointer"),
    ("prefixes-outside-procedure-quote", "ER-24 and ER-04 a blockquote prefix is not part of the quotation"),
    ("normalized-excerpt-prefix", "ER-25 the normalized excerpt drops later prefixes before QUO-07"),
    ("excerpt-syntax-not-masked", "ER-25 excerpt syntax is ordinary text for QUO-07"),
    ("terms-do-not-cross-cells", "ER-26 no term or alias crosses a table cell boundary"),
    ("row-exempt-by-syntax", "ER-26 a misquotation can exempt QUO-11 and QUO-12"),
    ("row-multiple-unexempt-terms", "ER-26 unexempt terms produce one finding even if another is exempt"),
    ("row-pointer-not-exemption", "ER-26 a pointer exempts neither QUO-11 nor QUO-12"),
    ("row-claim-exempts", "ER-26 a syntactic claim citation exempts the entire row"),
    ("row-claim-in-region-exempts", "ER-26 a claim regex match exempts the row even in an inline region"),
    ("header-term-and-alias", "ER-26 a header row is checked for QUO-11/12 and not QUO-13"),
    ("row-residual-count-one-finding", "ER-26 two high-count cells produce one QUO-13"),
    ("prompt-unread-fields", "ER-27 manifest keys outside prompt scope are not validated"),
    ("prompt-no-finding-id", "ER-27 missing finding id is an input error"),
    ("prompt-empty-finding-id", "ER-27 empty finding id is an input error"),
    ("prompt-number-finding-id", "ER-27 non-string finding id is an input error"),
    ("prompt-non-string-quote", "ER-27 non-string quote is an input error"),
    ("empty-and-unknown-quotes", "ER-27 distinct unquoted findings each produce QUO-22"),
    ("missing-source-before-redactions", "ER-28 absent source binding suppresses redaction checks"),
    ("multiple-missing-redactions", "ER-28 report QUO-35 once and skip text comparison"),
    ("alternate-registry-format", "ER-29 formatting does not affect valid JSON"),
    ("compact-id-line-fallback", "ER-29 missing literal ID text puts finding at line 1"),
    ("decoded-lock-attributions", "ER-39 decode prefixes without moving the lock finding"),
    ("decoded-assertion-attributions", "ER-39 decode prefixes without moving the assertion finding"),
    ("decoded-nested-assessment-location", "ER-39 a quotation crossing decoded lines keeps its key location"),
    ("decoded-assessment-not-markdown", "ER-39 do not treat decoded lines as Markdown blocks"),
    ("decoded-inline-marker-across-lines", "ER-39 a marker cannot span decoded lines"),
    ("owned-json-literal-repeat-bad", "ER-42 repeated JSON member with the same value is invalid"),
    ("owned-json-literal-repeat-clean", "ER-42 clean control without the repeated member"),
    ("owned-json-escaped-repeat-bad", "ER-42 repeated escaped JSON member is invalid"),
    ("owned-json-escaped-repeat-clean", "ER-42 clean control without the escaped repeat"),
    ("owned-json-nan-bad", "ER-42 NaN does not parse"),
    ("owned-json-nan-clean", "ER-42 clean control without NaN"),
    ("owned-json-infinity-bad", "ER-42 Infinity does not parse"),
    ("owned-json-infinity-clean", "ER-42 clean control without Infinity"),
    ("owned-json-negative-infinity-bad", "ER-42 -Infinity does not parse"),
    ("owned-json-negative-infinity-clean", "ER-42 clean control without -Infinity"),
    ("non-owned-json-repeat", "ER-42 repeated member of a non-owned input is exit 2"),
    ("non-owned-json-unread", "ER-42 a unique extra field is still unread by the quotes tool"),
    ("config-json-repeat", "ER-42 duplicate config key is exit 2"),
    ("compact-config-json", "ER-42 compact JSON without duplicates is accepted"),
    ("config-4301-digits", "ER-42 a valid limit beyond the interpreter default"),
    ("config-4300-digits", "ER-42 adjacent control for the large valid limit"),
    ("repeat-after-invalid-document", "QUO-03 a bad earlier document does not hide a repeated id"),
    ("repeat-after-invalid-excerpt", "QUO-03 a bad earlier excerpt does not hide a repeated id"),
    ("repeat-with-invalid-excerpt", "QUO-03 a repeated id does not hide an invalid statement"),
    ("ungated-claim-two-pointers", "ER-54 separate QUO-05 occurrences still count on one assertion line"),
    ("gated-claim-two-pointers", "ER-54 reject dual scans of a claims file"),
    ("gated-claim-malformed-pointer", "ER-54 reject dual scans before QUO-04 syntax checks"),
    ("claim-status-boolean", "ER-60 (b) a boolean status does not activate QUO-15"),
    ("claim-status-withdrawn", "ER-60 (b) an unrecognized status does not activate QUO-15"),
    ("claim-status-absent", "ER-60 (b) a missing status does not activate QUO-15"),
    ("claim-status-active-control", "ER-60 (b) QUO-15 still checks a literal active status"),
    ("registry-schema-fraction", "ER-61 (a) a fraction is not a valid integer schema"),
    ("registry-schema-exponent", "ER-61 (a) an exponent is not a valid integer schema"),
    ("registry-schema-boolean", "ER-61 (a) a boolean is not a valid integer schema"),
    ("registry-schema-string", "ER-61 (a) a string is not a valid integer schema"),
    ("config-fraction-limit", "ER-61 (a) a fractional spelling fails an integer config field"),
    ("config-exponent-schema", "ER-61 (a) an exponent does not meet the config schema value"),
    ("claim-token-inside-quotation", "ER-63 (a) a claim match inside a different quotation excuses the term"),
    ("terms-and-aliases-inside-region", "ER-63 (a) only claim exemptions see inside inline regions"),
    ("finding-pointer-in-assertion", "ER-63 (c) known pointer is not checked for assertion authority"),
    ("finding-pointer-in-prompt", "ER-63 (c) known pointer is not checked for prompt authority"),
    ("verify-invalid-registry-shape", "ER-63 (b) and (e) a file-level QUO-03 registers nothing"),
    ("verify-duplicate-after-invalid-doc", "ER-63 (e) skip an invalid later duplicate and its dependent excerpt"),
    ("verify-first-document-stays-valid", "ER-63 (e) a later duplicate does not invalidate the first document"),
    ("verify-duplicate-after-invalid-excerpt", "ER-63 (e) skip a duplicate even if no earlier entry was usable"),
    ("verify-valid-sibling-of-invalid-excerpt", "ER-63 (e) continue verification of unaffected excerpt entries"),
    ("extra-source-trailing-slash-direct", "ER-57 and ER-69 read a direct binding without stripping its trailing slash"),
    ("extra-source-trailing-slash-map", "ER-57 and ER-69 read a map binding without stripping its trailing slash"),
    ("extra-source-invalid-utf8-direct", "ER-69 an unregistered direct binding must decode"),
    ("extra-source-invalid-utf8-map", "ER-69 an unregistered map binding must decode"),
    ("extra-source-no-read-direct", "ER-69 an unregistered direct binding is subject to platform permissions"),
    ("extra-source-no-read-map", "ER-69 an unregistered map binding is subject to platform permissions"),
    ("verify-distinct-explicit-roles", "ER-71 distinct explicit option paths do not violate one role per evidence file"),
    ("verify-shared-explicit-roles", "ER-71 duplicate explicit option paths are rejected without a config"),
    ("check-config-role-conflict-hidden-by-option", "ER-71 an override cannot cure an invalid check config"),
    ("check-prompt-config-role-conflict-hidden-by-option", "ER-71 an override cannot cure an invalid prompt config"),
    ("live-term-key-used", "ER-73 an excess key does not remove a well-shaped term from matching"),
    ("live-term-missing-excerpt", "ER-73 an unresolved reference does not remove a well-shaped term"),
    ("live-term-syntax-exemption", "ER-73 a term's quotation exemption does not need a registered excerpt"),
    ("live-document-alias", "ER-73 QUO-12 reads the aliases of a well-shaped document with its own finding"),
    ("live-malformed-excerpt-id", "ER-73 a malformed excerpt id can still name the QUO-08 alternative"),
    ("live-prompt-no-document", "ER-73 an excerpt without a document can satisfy both manifest entries"),
    ("live-verify-bad-document", "ER-63 (e) skip source tests for a bad document and its dependent excerpt"),
    ("live-ignore-defective-file", "ER-73 a file-level defect contributes no entries when counting ids"),
    ("legacy-mixed-aliases", "ER-66 (c) preserve validation of an aliases list with a non-string element"),
    ("legacy-mixed-term-excerpts", "ER-66 (c) preserve validation of a term's list with a non-string element"),
]


def check_inventory(runs, vectors):
    named_rules, referenced, alternatives = set(), set(), set()
    for rule, alternative, bad, twin in INVENTORY:
        ensure((rule, alternative) not in alternatives, f"{rule} {alternative}: repeated inventory alternative")
        alternatives.add((rule, alternative))
        named_rules.add(rule)
        referenced.update((bad, twin))
    regressions = {name for name, _ in REGRESSIONS}
    ensure(len(regressions) == len(REGRESSIONS), "duplicate REGRESSIONS name")
    ensure(referenced.isdisjoint(regressions),
           f"names in both fixture lists: {sorted(referenced & regressions)}")
    named = referenced | regressions
    cases = {}
    for name, vector, status, rules in runs:
        if vector is not None:
            ensure(vector in vectors and name not in named, f"{name}: invalid vector fixture declaration")
            continue
        ensure(name not in cases, f"{name}: fixture ran twice")
        ensure(name in named, f"{name} {'/'.join(rules)}: fixture is not in INVENTORY or REGRESSIONS")
        cases[name] = (status, rules)
    for rule, alternative, bad, twin in INVENTORY:
        ensure(bad != twin and bad in cases and twin in cases,
               f"{rule} {alternative}: missing distinct fixtures {bad} and {twin}")
        status, findings = cases[bad]
        ensure(status == 1 and rule in findings, f"{rule} {bad}: failing fixture lacks the rule")
        ensure(cases[twin] == (0, ()), f"{rule} {twin}: twin is not a clean run")
    ensure(named_rules == set(OWNED_RULES), f"inventory has wrong rule set: {sorted(named_rules ^ set(OWNED_RULES))}")
    ensure(named == cases.keys(), f"listed regression fixtures not run: {sorted(named - cases.keys())}")


def registry_rule_checks(fixtures):
    base = fixture_registry()
    doc, = base["documents"]
    excerpt, = base["excerpts"]

    def pair(name, bad, good, message, line=1, ident=None):
        fixtures.rule_pair("registry-" + name, [test_hit("QUO-03", ident, line, path="excerpts.json", message=message)],
                           {"registry": bad}, {"registry": good})

    empty = '{"schema":1,"documents":[],"excerpts":[],"terms":[]}'
    pair("parse", empty[:-1], empty, "invalid excerpt registry JSON")
    pair("schema", dict(base, schema=2), base, "invalid excerpt registry structure or schema")
    pair("keys", dict(base, surplus=7), base, "invalid excerpt registry structure or schema")
    # Q03: this malformed excerpt takes the first textual rank, even though
    # its valid, same-spelled document is validated before it.
    reordered = {"schema": 1, "excerpts": [excerpt], "documents": [doc], "terms": []}
    pair("id-grammar", dict(reordered, excerpts=[dict(excerpt, id="DOC")]), reordered,
         "invalid excerpt entry", 5, "DOC")
    pair("repeat", dict(base, excerpts=[excerpt, dict(excerpt)]),
         dict(base, excerpts=[excerpt, dict(excerpt, id="DOC:2")]), "duplicate excerpt id", 21, "DOC:1")
    pair("document", dict(base, excerpts=[dict(excerpt, id="ARCH:1")]), base,
         "excerpt document is not registered", 15, "ARCH:1")
    doc_only = dict(base, excerpts=[])
    pair("authority", dict(doc_only, documents=[dict(doc, authority="unapproved")]), doc_only,
         "invalid document entry", 5, "DOC")
    pair("statement", dict(base, excerpts=[dict(excerpt, statement="opinion")]), base,
         "invalid excerpt entry", 15, "DOC:1")
    pair("digest", dict(base, excerpts=[dict(excerpt, text_sha256="0" * 64)]), base,
         "excerpt text digest differs", 15, "DOC:1")
    term = {"term": "safety latch", "excerpts": ["DOC:1"]}
    pair("term", dict(base, terms=[dict(term, excerpts=["DOC:9"])]), dict(base, terms=[term]),
         "term refers to an unregistered excerpt", 23, "safety latch")
    pair("redaction", dict(base, excerpts=[dict(excerpt, redactions=["paint"])]), base,
         "redaction names do not match the placeholders", 15, "DOC:1")


def live_registry_rule_checks(fixtures):
    def pair(stem, good, bad_registry, *findings):
        fixtures.rule_pair("live-" + stem, findings, dict(good, registry=bad_registry), good)

    text = "Two blue states persist."
    registry = fixture_registry([("DOC:1", text)], terms=[{"term": "halt rule", "excerpts": ["DOC:1"]}])
    doc, = registry["documents"]
    excerpt, = registry["excerpts"]
    good = {"prose": quoted(text), "role": "procedure", "registry": registry}
    invalid_statement = test_hit("QUO-03", "DOC:1", 15, path="excerpts.json", message="invalid excerpt entry")
    invalid_doc = test_hit("QUO-03", "DOC", 5, path="excerpts.json", message="invalid document entry")
    generated = test_hit("QUO-07", "DOC:1")
    pair("statement", good, dict(registry, excerpts=[dict(excerpt, statement="opinion")]),
         invalid_statement, generated)
    pair("authority", good, dict(registry, documents=[dict(doc, authority="unapproved")]), invalid_doc, generated,
         test_hit("QUO-09", "DOC:1", message="unapproved is not a permitted authority for DOC:1 in this context"))
    bad = dict(registry, excerpts=[dict(excerpt, id="NOD:1")], terms=[])
    valid_docs = [doc, dict(doc, id="NOD")]
    pair("no-document", dict(good, prose=quoted(text, "NOD:1"), registry=dict(bad, documents=valid_docs)), bad,
         test_hit("QUO-03", "NOD:1", 15, path="excerpts.json", message="excerpt document is not registered"),
         test_hit("QUO-07", "NOD:1"))
    pair("document-key", good, dict(registry, documents=[dict(doc, note="extra")]), invalid_doc)
    pair("excerpt-key", good, dict(registry, excerpts=[dict(excerpt, note="extra")]), invalid_statement)
    term, = registry["terms"]
    pair("term-key", dict(good, prose="Halt rule. " + quoted(text)), dict(registry, terms=[dict(term, note="extra")]),
         test_hit("QUO-03", "halt rule", 23, path="excerpts.json", message="invalid term entry"))

    text = "Painted [redacted:paint]."
    registry = fixture_registry([("DOC:1", text)])
    excerpt = registry["excerpts"][0]
    excerpt["redactions"] = ["paint"]
    prompt = {"mode": "check-prompt", "prose": quoted(text), "registry": registry,
              "manifest": fixture_manifest(rules=["DOC:1"])}
    pair("redactions", prompt, dict(registry, excerpts=[dict(excerpt, redactions=["shade"])]),
         test_hit("QUO-03", "DOC:1", 15, path="excerpts.json",
                  message="redaction names do not match the placeholders"))


def rule_checks(fixtures):
    registry_rule_checks(fixtures)
    live_registry_rule_checks(fixtures)
    exact = quoted("Paddles turn.")

    def prose(stem, rule, bad, good, ident=None, message=None, end=None, **kwargs):
        fixtures.rule_pair(stem, [test_hit(rule, ident, end=end, message=message)],
                           dict(kwargs, prose=bad), dict(kwargs, prose=good))

    for stem, text, twin, message in (
        ("unclosed", exact.replace("\u201d", ""), exact, "opening mark without a closing mark"),
        ("unbound-close", "| id | \u201cPaddles turn.\u201d |", "| id | " + exact + " |",
         "closing mark without a signed token"),
        ("stray-close", exact.replace("\u201c", ""), exact, "closing mark without an opening mark"),
        ("malformed-token", "[signed:doc:1]", "[signed:DOC:1]", "malformed signed token"),
    ):
        prose(stem, "QUO-04", text, twin, message=message)
    prose("nested", "QUO-04", quoted("Paddles \u201cturn."), quoted('Paddles "turn.'),
          message="opening mark inside a quotation", registry=fixture_registry([("DOC:1", 'Paddles "turn.')]))
    end_mark = "<!--/g-->"
    overlap = "quotation overlaps a generated region"
    prose("inside-region", "QUO-04", "<!--g:r-->" + exact + " " + end_mark,
          "<!--g:r-->" + exact + "\n" + end_mark, message=overlap)
    contained = "Paddles <!--g:r-->turn. " + end_mark
    prose("contain-region", "QUO-04", quoted(contained),
          quoted(contained.replace(" " + end_mark, "\n" + end_mark)), message=overlap,
          registry=fixture_registry([("DOC:1", contained)]))
    crossing = "Paddles <!--g:r-->turn."
    prose("cross-region", "QUO-04", quoted(crossing) + " " + end_mark, quoted(crossing) + "\n" + end_mark,
          message=overlap, registry=fixture_registry([("DOC:1", crossing)]))

    prose("unknown-quote", "QUO-05", "> \u201cPaddles\r\n> turn.\u201d [signed:DOC:9]",
          "> \u201cPaddles\r\n> turn.\u201d [signed:DOC:1]", "DOC:9", end=2)
    prose("unknown-pointer", "QUO-05", "[signed:DOC:9]", "[signed:DOC:1]", "DOC:9")
    prose("misquote", "QUO-06", quoted("Paddles shift."), exact, "DOC:1")
    for name, text, twin in (
        ("scope", "Every blue record passed.", "Every blue sail passed."),
        ("count", "Two blue states persist.", "Two blue boats persist."),
        ("figure", "Elapsed 12 seconds.", "Elapsed 12 rounds."),
    ):
        fixtures.rule_pair("generated-" + name, [test_hit("QUO-07", "DOC:1")],
                           {"prose": quoted(text), "registry": fixture_registry([("DOC:1", text)])},
                           {"prose": quoted(twin), "registry": fixture_registry([("DOC:1", twin)])})
    numeric_text = "Two blue states persist."
    numeric = fixture_registry([("DOC:1", numeric_text)])
    numeric_quote = quoted(numeric_text)
    descriptive = fixture_registry([("DOC:1", numeric_text)])
    descriptive["excerpts"][0]["statement"] = "descriptive"
    fixtures.rule_pair("normative-procedure", [test_hit("QUO-07", "DOC:1")],
                       {"prose": numeric_quote, "registry": descriptive, "role": "procedure"},
                       {"prose": numeric_quote, "registry": numeric, "role": "procedure"})
    claim = {"id": "PB-0001", "status": "active", "assertion": numeric_quote,
             "pointers": [{"kind": "excerpt", "excerpt": "DOC:1"}]}
    fixtures.rule_pair("normative-assertion", [test_hit("QUO-07", "DOC:1", 6, path="claims.json")],
                       {"claims": [claim],
                        "registry": fixture_registry([("DOC:1", numeric_text)], authority="owner-accepted")},
                       {"claims": [claim], "registry": numeric})
    fixtures.rule_pair("generation-prompt", [test_hit("QUO-07", "DOC:1")],
                       {"prose": numeric_quote, "registry": numeric},
                       {"prose": numeric_quote, "registry": numeric, "mode": "check-prompt"})

    two = fixture_registry([("DOC:1", "Paddles turn."), ("DOC:2", "Sails rise.")])
    wrong_attribution = "quotation matches DOC:1, not DOC:2"
    prose("misattributed", "QUO-08", quoted("Paddles turn.", "DOC:2"), quoted("Sails rise.", "DOC:2"), "DOC:2",
          message=wrong_attribution, registry=two)

    review = fixture_registry(authority="finding")
    permission = "finding is not a permitted authority for DOC:1 in this context"
    fixtures.rule_pair("authority-gated", [test_hit("QUO-09", "DOC:1", message=permission)],
                       {"prose": exact, "registry": review}, {"prose": exact})
    quote_claim = dict(claim, assertion=exact)
    fixtures.rule_pair("authority-assertion", [test_hit("QUO-09", "DOC:1", 6, path="claims.json", message=permission)],
                       {"claims": [quote_claim], "registry": review}, {"claims": [quote_claim]})
    prompt = {"mode": "check-prompt", "prose": exact, "registry": review}
    fixtures.rule_pair("authority-prompt", [test_hit("QUO-09", "DOC:1", message=permission)],
                       dict(prompt, override=lambda cfg: cfg["quotation"]["quotable"]["prompt"].remove("finding")),
                       prompt)

    seam = fixture_registry(terms=[{"term": "panel seam", "excerpts": ["DOC:1"]}])
    prose("term-s", "QUO-11", "Check the panel seams.", "Check the panel seams. [claim:PB-0001]", registry=seam)
    latch = fixture_registry(terms=[{"term": "safety latch", "excerpts": ["DOC:1"]}])
    prose("term-es", "QUO-11", "Move the safety-latches\nand stop.", "Move the safety-latches\nand stop. " + exact,
          end=2, registry=latch)
    prose("attribution-signed", "QUO-12", "Read the owner-signed note.", "Read the owner-signed note. " + exact)
    prose("attribution-alias", "QUO-12", "See MAP-X.md before departure.",
          "See MAP-X.md before departure. [claim:PB-0001]", registry=fixture_registry(aliases=["MAP-X"]))

    five, four = "Turn this little red wheel.", "Turn this red wheel."
    residual = "5 hand-written words exceed the procedure limit of 4"
    for name, bad, good in (
        ("paragraph", five, four),
        ("list", "1. " + five, "1. " + four),
        ("cell", "|[claim:PB-0001] a b c d |", "| [claim:PB-0001] a b c d |"),
        ("quoted", four + ' "Paddles." [signed:DOC:1]', four + " " + quoted("Paddles.")),
        ("citation", four + " *[claim:PB-0001]", four + " [claim:PB-0001]"),
        ("generated", "Turn this red <!--g:t--> 7\n<!--/g--> wheel.",
         "Turn this red <!--g:t--> 7 <!--/g--> wheel."),
        ("marker", four + " <!--/G-->", four + " <!--/g-->"),
        ("markup", "x. " + four, "1. " + four),
        ("heading", five, "# " + five),
        ("header", f"| {five} |", f"| {five} |\n|---|"),
        ("fence", five, "~~~\n" + five + "\n~~~"),
    ):
        prose("residual-" + name, "QUO-13", bad, good, role="procedure", message=residual,
              end=2 if name == "generated" else None,
              registry=fixture_registry([("DOC:1", "Paddles.")]) if name == "quoted" else None)

    prose("prompt-pointer", "QUO-22", "[signed:DOC:1]", exact, "FIX-1", mode="check-prompt")
    good_manifest = fixture_manifest()
    good_item, = good_manifest["findings"]
    missing_quote = dict(good_item)
    del missing_quote["quote"]
    for name, entry in (("unbound", missing_quote), ("empty", dict(good_item, quote=""))):
        fixtures.rule_pair("prompt-" + name, [test_hit("QUO-22", "FIX-1")],
                           {"mode": "check-prompt", "prose": exact, "manifest": dict(good_manifest, findings=[entry])},
                           {"mode": "check-prompt", "prose": exact, "manifest": good_manifest})
    rules = fixture_manifest(rules=["DOC:2", "DOC:2"])
    prose("prompt-rule", "QUO-23", exact, exact + " " + quoted("Sails rise.", "DOC:2"), "DOC:2",
          mode="check-prompt", manifest=rules, registry=two)
    prompt = {"mode": "check-prompt", "manifest": fixture_manifest(
        findings=[{"id": "FIX-1", "quote": "DOC:2"}], rules=["DOC:2"],
    )}
    exact_two = quoted("Sails rise.", "DOC:2")
    for name, rule, text, reg, message in (
        ("unknown", "QUO-05", exact_two, fixture_registry(), None),
        ("misquote", "QUO-06", quoted("Sails sink.", "DOC:2"), two, None),
        ("misattributed", "QUO-08", quoted("Paddles turn.", "DOC:2"), two, wrong_attribution),
    ):
        fixtures.rule_pair("prompt-" + name,
                           [test_hit(rule, "DOC:2", message=message), test_hit("QUO-22", "FIX-1"),
                            test_hit("QUO-23", "DOC:2")],
                           dict(prompt, prose=text, registry=reg), dict(prompt, prose=exact_two, registry=two))

    def verify_pair(name, rule, ident, line, bad, good, message=None):
        fixtures.rule_pair("verification-" + name,
                           [test_hit(rule, ident, line, path="excerpts.json", message=message)],
                           dict(bad, mode="verify-excerpts"), dict(good, mode="verify-excerpts"))
    source = {"DOC": "Paddles turn.\n"}
    verify_pair("source", "QUO-31", "DOC", 5, {"sources": {}, "use_source_map": True},
                {"sources": source, "use_source_map": True})
    verify_pair("digest", "QUO-32", "DOC", 5, {"sources": {"DOC": "Paddles turn.\r\n"}}, {"sources": source})
    source = {"DOC": "Paddles stop.\nPaddles turn.\n"}
    verify_pair("cited", "QUO-33", "DOC:1", 15,
                {"sources": source, "registry": fixture_registry(source=source["DOC"])},
                {"sources": source, "registry": fixture_registry([("DOC:2", "Paddles turn.")], source=source["DOC"])})
    moved = {"DOC": "Clouds pass.\n> Paddles\n> turn.\n"}
    verify_pair("moved", "QUO-34", "DOC:1", 15,
                {"sources": moved, "registry": fixture_registry(mutable=True)},
                {"sources": moved, "registry": fixture_registry([("DOC:2-3", "Paddles turn.")], mutable=True)},
                "excerpt text moved to source lines 2-3")
    source = {"DOC": "Painted riverblue.\n"}
    redacted = fixture_registry([("DOC:1", "Painted [redacted:colour].")], source=source["DOC"])
    redacted["excerpts"][0]["redactions"] = ["colour"]
    verify_pair("redaction", "QUO-35", "DOC:1", 15,
                {"sources": source, "registry": redacted, "redact": {}},
                {"sources": source, "registry": redacted, "redact": {"colour": ["river", "riverblue"]}},
                "redaction definitions missing for colour")


def interface_checks(fixtures):
    exact = quoted("Paddles turn.")
    registry = fixture_registry([("DOC:1", "Paddles turn."), ("DOC:2", "Sails rise.")])

    def hit(rule, ident=None, line=1, end=None, path="prose.md", message=None):
        fields = (rule, path, line, line if end is None else end, ident)
        return fields if message is None else fields + (message,)

    text = "Paddles <!--g:x-->turn<!--/g-->."
    fixtures.case(name="inline-region-quote", prose=quoted(text), registry=fixture_registry([("DOC:1", text)]),
                  expected=[hit("QUO-04", message="quotation overlaps a generated region")])
    fixtures.case(name="separate-quote-syntax-errors", prose="\u201cUnclosed\n\n\u201d [signed:DOC:1]\n[signed:bad]",
                  expected=[hit("QUO-04", line=i, message=m) for i, m in (
                      (1, "opening mark without a closing mark"), (3, "closing mark without an opening mark"),
                      (4, "malformed signed token"),
                  )])
    fixtures.case(name="fence-opaque", prose="~~~\n\u201d [signed:MISSING:1]\n<!-- gen:begin x -->\n")
    fixtures.case(name="block-region-opaque",
                  prose="> <!-- gen:begin x -->\n> [signed:BAD:9] \u201d\n> <!-- gen:end x -->\n" + exact)
    fixtures.case(name="escaped-pipe-quotation", prose="| " + quoted("A \\| B.") + " | other |",
                  registry=fixture_registry([("DOC:1", "A | B.")]))
    fixtures.case(name="signed-extension-not-keyword", prose="Consult signed.md for the draft.")
    redactor = Redactor(["colour", "shade"], {"colour": ["ab"], "shade": ["bcd"]})
    ensure(redactor("abcd") == "a[redacted:shade]", "a longer redaction takes precedence across offsets")
    text = "\u201cSails rise.\u201d [signed:DOC:1]"
    fixtures.case(name="prompt-shared-misattribution", mode="check-prompt", prose=text, registry=registry,
                  manifest=fixture_manifest(rules=["DOC:1"]),
                  expected=[hit("QUO-08", "DOC:1", message="quotation matches DOC:2, not DOC:1"),
                            hit("QUO-22", "FIX-1"), hit("QUO-23", "DOC:1")])
    fixtures.case(name="prompt-null-rules", mode="check-prompt", prose=exact,
                  manifest=fixture_manifest(rules=None), status=2)
    fixtures.case(name="prompt-empty-findings", mode="check-prompt", prose=exact,
                  manifest=fixture_manifest(findings=[]), status=2)
    fixtures.case(name="prompt-numerical-finding", mode="check-prompt", prose=quoted("Two bright scenarios."),
                  registry=fixture_registry([("DOC:1", "Two bright scenarios.")], authority="finding"))
    fixtures.case(name="prompt-minimal-finding", mode="check-prompt", prose=exact,
                  manifest=fixture_manifest(findings=[{"id": "FIX-2"}]),
                  expected=[hit("QUO-22", "FIX-2")])
    for name, entry in (("minimal-unbound", {"id": "FIX-1"}), ("minimal-empty", {"id": "FIX-1", "quote": ""})):
        fixtures.case(name=f"prompt-{name}", mode="check-prompt", prose=exact,
                      manifest=fixture_manifest(findings=[entry]), expected=[hit("QUO-22", "FIX-1")])
    fixtures.case(name="non-null-absent-template", prose="[signed:ABSENT:1]",
                  override=lambda c: c["evidence"].update(templates="absent.json"), status=2)
    fixtures.case(name="strict-null-evidence", prose="[signed:ABSENT:1]", tail=("--strict",), status=2)
    fixtures.case(name="missing-evidence-key", prose="[signed:ABSENT:1]",
                  override=lambda c: c["evidence"].pop("extract"), status=2)
    fixtures.case(name="invalid-utf8", prose=b"\xff", status=2)
    fixtures.case(name="non-json-registry", registry=b"not JSON",
                  expected=[hit("QUO-03", path="excerpts.json", message="invalid excerpt registry JSON")])
    fixtures.case(
        name="active-and-retired-assertions",
        claims=[{"id": "PB-0001", "status": "active", "assertion": quoted("Paddles halt."), "pointers": []},
                {"id": "PB-0002", "status": "retired", "assertion": "\u201d", "pointers": []}],
        expected=[hit("QUO-06", "DOC:1", 6, path="claims.json")],
    )
    fixtures.case(name="two-lock-assessments", prose=json.dumps({"assessment": "[signed:MISSING:1]",
                                   "last_full_qualification": {"assessment": "\u201d"}},
                                  indent=2, sort_keys=True) + "\n", role="lock",
                  expected=[hit("QUO-05", "MISSING:1", 2),
                            hit("QUO-04", line=4, message="closing mark without an opening mark")])
    fixtures.case(name="invalid-lock-format", prose='{"assessment":"[signed:MISSING:1]"}\n', role="lock", status=2)


def round_three_checks(fixtures):
    def hit(rule, ident=None, line=1, end=None, path="prose.md", message=None):
        fields = (rule, path, line, line if end is None else end, ident)
        return fields if message is None else fields + (message,)

    exact = quoted("Paddles turn.")
    marked = '<!--g:t-->' + exact + '<!--/g-->'
    claim = {"id": "PB-0001", "status": "active", "pointers": []}

    # ER-20: mismatched prefixes and intervening fences do not affect pairing.
    fixtures.case(name="marker-pair-across-fence",
                  prose="> <!-- gen:begin x -->\t \n\u201d\n~~~\n<!-- gen:end x -->\n~~~\n"
                        "[signed:MISSING:1]\n<!-- gen:end x -->\v\n" + exact)
    fixtures.case(name="mismatched-marker-id", prose="<!-- gen:begin x -->\n[signed:MISSING:1]\n<!-- gen:end y -->",
                  expected=[hit("QUO-05", "MISSING:1", 2)])
    fixtures.case(name="marker-in-list-item", prose="- <!-- gen:begin x -->\n[signed:MISSING:1]\n<!-- gen:end x -->",
                  expected=[hit("QUO-05", "MISSING:1", 2)])
    fixtures.case(name="assertion-markers-do-not-overlap", claims=[dict(claim, assertion=marked)])
    fixtures.case(name="assertion-markers-do-not-mask", claims=[dict(claim, assertion="<!--g:t--> owner-signed <!--/g-->")],
                  expected=[hit("QUO-12", line=6, path="claims.json")])
    fixtures.case(name="assessment-marker-overlap", prose=json.dumps(
                       {"assessment": marked, "last_full_qualification": {"assessment": ""}},
                                  indent=2, sort_keys=True) + "\n", role="lock",
                  expected=[hit("QUO-04", line=2, message="quotation overlaps a generated region")])
    fixtures.case(name="defective-marker-is-not-hand", prose="Read <!----> <!--/g--> and stop.\n", role="procedure")
    for name, text in (("inline-marker-across-lines", "<!--g:t-->\nowner-signed\n<!--/g-->"),
                       ("inline-marker-across-cells", "| <!--g:t--> owner-signed | <!--/g--> |")):
        fixtures.case(name=name, prose=text, expected=[hit("QUO-12", end=3 if "\n" in text else 1)])

    # ER-24: overlaps preserve both spans, while prefixes stay outside them.
    overlap = hit("QUO-04", message="quotation overlaps a generated region")
    fixtures.case(name="quotation-entirely-inline", prose=marked, expected=[overlap])
    fixtures.case(name="pointer-inside-inline", prose="<!--g:t-->[signed:MISSING:1]<!--/g-->",
                  expected=[hit("QUO-05", "MISSING:1")])
    text = "Before <!--g:a-->A<!--/g--> and <!--g:b-->B<!--/g-->."
    fixtures.case(name="one-quote-two-inline-regions", prose=quoted(text),
                  registry=fixture_registry([("DOC:1", text)]), expected=[overlap])
    text = "Before. [signed:MISSING:1] After."
    fixtures.case(name="inside-quote-not-pointer", prose=quoted(text), registry=fixture_registry([("DOC:1", text)]))
    fixtures.case(name="failed-quote-keeps-pointer", prose="\u201cBefore. [signed:MISSING:1] After.",
                  expected=[hit("QUO-04", message="opening mark without a closing mark"), hit("QUO-05", "MISSING:1")])
    block, = markdown_blocks(["> a \u201cPaddles", "> turn.\u201d [signed:DOC:1] b"])
    scope, = block.scopes()
    scan = scan_scope(scope)
    ensure(scan.quotes[0].inner == "Paddles\nturn." and
           Counter(scope_word_classes(scope, scan)) == {"markup": 2, "quoted": 3, "hand": 2},
           "quote preserves line breaks but does not cover later prefixes")
    fixtures.case(name="prefixes-outside-procedure-quote",
                  prose="> a b \u201cPaddles\n> turn.\u201d\n> [signed:DOC:1] c d", role="procedure")

    # ER-25: use N(text) as one paragraph, without recognizing exempt spans.
    for name, text in (("normalized-excerpt-prefix", 'Every\n> blue and green checked record persists.'),
                       ("excerpt-syntax-not-masked", '\u201c12 blue states persist.\u201d [signed:MISSING:1]')):
        fixtures.case(name=name, prose=quoted(normalize(text)), registry=fixture_registry([("DOC:1", text)]),
                      expected=[hit("QUO-07", "DOC:1")])

    # ER-26: token matching is cell-local, exemptions and counts are row-wide.
    terms = [{"term": "safety latch", "excerpts": ["DOC:1"]},
             {"term": "spare wheel", "excerpts": ["DOC:2"]},
             {"term": "repair pin", "excerpts": ["DOC:2"]}]
    registry = fixture_registry([("DOC:1", "Paddles turn."), ("DOC:2", "Sails rise.")],
                                aliases=["MAP-X"], terms=terms)
    fixtures.case(name="terms-do-not-cross-cells", prose="| safety | latch | MAP | X |", registry=registry)
    fixtures.case(name="row-exempt-by-syntax", prose=f"| safety latch signed MAP-X | {quoted('Paddles stall.')} |",
                  registry=registry,
                  expected=[hit("QUO-06", "DOC:1")])
    fixtures.case(name="row-multiple-unexempt-terms", prose=f"| safety latch, spare wheel | repair pin | {exact} |",
                  registry=registry,
                  expected=[hit("QUO-11")])
    fixtures.case(name="row-pointer-not-exemption", prose="| safety latch signed MAP-X | [signed:DOC:1] |",
                  registry=registry,
                  expected=[hit("QUO-11"), hit("QUO-12")])
    fixtures.case(name="row-claim-exempts", prose="| safety latch signed MAP-X | [claim:QQ-9876] |", registry=registry)
    fixtures.case(name="row-claim-in-region-exempts",
                  prose="| safety latch signed MAP-X | <!--g:t-->[claim:QQ-9876]<!--/g--> |", registry=registry)
    fixtures.case(name="header-term-and-alias", prose="| Safety latch MAP-X is named here. | Right. |\n|---|---|",
                  registry=registry,
                  role="procedure", expected=[hit("QUO-11"), hit("QUO-12")])
    fixtures.case(name="row-residual-count-one-finding", prose="| A blue sail hangs low. | A red boat sails east. |",
                  role="procedure",
                  expected=[hit("QUO-13", message="5 hand-written words exceed the procedure limit of 4")])

    # ER-27: malformed consumed fields are errors; unused fields are ignored.
    fixtures.case(name="prompt-unread-fields", mode="check-prompt", prose=exact, manifest=fixture_manifest(
        findings=[{"id": "PAINT", "quote": "DOC:1", "tier": 7, "locations": False}],
        scope=None, extra_key=["ignored"],
    ))
    for name, findings in (
        ("no-finding-id", [{}]), ("empty-finding-id", [{"id": ""}]), ("number-finding-id", [{"id": 7}]),
        ("non-string-quote", [{"id": "PAINT", "quote": None}]),
    ):
        fixtures.case(name=f"prompt-{name}", mode="check-prompt", prose=exact,
                      manifest=fixture_manifest(findings=findings), status=2)
    fixtures.case(name="empty-and-unknown-quotes", mode="check-prompt", prose=exact, manifest=fixture_manifest(
        findings=[{"id": "EMPTY", "quote": ""}, {"id": "UNKNOWN", "quote": "MISSING:1"}],
    ), expected=[hit("QUO-22", "EMPTY"), hit("QUO-22", "UNKNOWN")])

    # ER-28: source availability comes first, and missing names yield one finding.
    source = {"DOC": "Painted riverblue and sandgold.\n"}
    redacted = fixture_registry([("DOC:1", "Painted [redacted:sea] and [redacted:land].")], source=source["DOC"])
    redacted["excerpts"][0]["redactions"] = ["sea", "land"]
    fixtures.case(name="missing-source-before-redactions", mode="verify-excerpts", registry=redacted,
                  expected=[hit("QUO-31", "DOC", 5, path="excerpts.json")])
    fixtures.case(name="multiple-missing-redactions", mode="verify-excerpts", sources=source, registry=redacted,
                  expected=[hit("QUO-35", "DOC:1", 15, path="excerpts.json",
                                message="redaction definitions missing for land, sea")])
    redact = Redactor(["shade"], {"shade": ["amber", "amber.\nclay"]})
    ensure(relocated_span(["x", "A amber.", "clay"], "A [redacted:shade].", redact) is None,
           "a prefix-only match erased by longer redaction does not relocate")

    # ER-29: serialization is not a defect, but id locations remain textual.
    fixtures.case(name="alternate-registry-format", prose=exact,
                  registry=json.dumps(registry, sort_keys=True, indent=4).replace("\n", "\r\n"))
    registry["excerpts"][0]["text_sha256"] = "0" * 64
    compact = json.dumps(registry, sort_keys=True, indent=3, separators=(",", ":"))
    fixtures.case(name="compact-id-line-fallback", registry=compact,
                  expected=[hit("QUO-03", "DOC:1", path="excerpts.json", message="excerpt text digest differs")])


def round_four_checks(fixtures):
    registry = fixture_registry(aliases=["MAP-X"], terms=[{"term": "safety latch", "excerpts": ["DOC:1"]}])
    text = ">safety\r\n >>\r\n>latch\r\n>MAP-X.md\r\n"
    fixtures.case(name="decoded-lock-attributions", prose=fixture_lock(text), role="lock", registry=registry,
                  expected=[("QUO-11", "prose.md", 2, 2, None), ("QUO-12", "prose.md", 2, 2, None)])
    fixtures.case(name="decoded-assertion-attributions",
                  claims=[{"id": "PB-0001", "status": "active", "assertion": text, "pointers": []}],
                  registry=registry,
                  expected=[("QUO-11", "claims.json", 6, 6, None), ("QUO-12", "claims.json", 6, 6, None)])

    text = '>>\u201cPaddles\r\n>\r\n> turn.\u201d\r\n>[signed:MISSING:1]\r\n'
    fixtures.case(name="decoded-nested-assessment-location", prose=fixture_lock("", text), role="lock",
                  expected=[("QUO-05", "prose.md", 4, 4, "MISSING:1")])

    text = "># Heading\r\n> - item\r\n> | cell |\r\n> ~~~\r\n> <!-- gen:begin t -->\r\n> >\r\n"
    scope = Scope.json_paragraph(text, 2)
    ensure(len(scope.starts) == 6 and scope.text == "# Heading\n- item\n| cell |\n~~~\n<!-- gen:begin t -->\n",
           "decoded lines keep their marks and drop one trailing CR")
    fixtures.case(name="decoded-assessment-not-markdown",
                  prose=fixture_lock(text + ">[signed:MISSING:1]\r\n> <!-- gen:end t -->"), role="lock",
                  expected=[("QUO-05", "prose.md", 2, 2, "MISSING:1")])
    text = "> <!--g:t-->\r\n>" + quoted("Paddles turn.") + "\r\n> <!--/g-->\r\n"
    fixtures.case(name="decoded-inline-marker-across-lines", prose=fixture_lock(text), role="lock")


def tools_review_checks(fixtures, folder):
    # ER-42: owned JSON syntax defects are findings; non-owned inputs fail
    # before emitting anything. Neither path treats an equal repeat as valid.
    clean = '{"schema":1,"documents":[],"excerpts":[],"terms":[]}'
    parse_finding = ("QUO-03", "excerpts.json", 1, 1, None, "invalid excerpt registry JSON")
    for name, bad in (
        ("literal-repeat", clean.replace('"schema":1', '"schema":1,"schema":1')),
        ("escaped-repeat", clean.replace('"schema":1', '"schema":1,"\\u0073chema":1')),
        *((name, clean.replace('"schema":1', '"schema":' + constant)) for name, constant in
          (("nan", "NaN"), ("infinity", "Infinity"), ("negative-infinity", "-Infinity"))),
    ):
        fixtures.case(name=f"owned-json-{name}-bad", registry=bad, expected=[parse_finding])
        fixtures.case(name=f"owned-json-{name}-clean", registry=clean)
    claims = '{"schema":1,"claims":[],"unread":1}'
    fixtures.case(name="non-owned-json-repeat", claims=claims[:-1] + ',"unread":1}', status=2)
    fixtures.case(name="non-owned-json-unread", claims=claims)
    fixtures.case(name="config-json-repeat",
                  config_text=lambda cfg: json.dumps(cfg).replace('"schema": 1', '"schema": 1,"schema": 1'),
                  status=2)
    fixtures.case(name="compact-config-json", config_text=json.dumps)
    fixtures.case(name="config-4301-digits", override=lambda cfg: cfg["budget"].update(package_max=(10**4301 - 1) // 9))
    fixtures.case(name="config-4300-digits", override=lambda cfg: cfg["budget"].update(package_max=(10**4300 - 1) // 9))

    # Q02 integration controls: validation must remember malformed earlier
    # entries and still validate the shape of an invalid later repeat.
    base = fixture_registry()
    doc, = base["documents"]
    excerpt, = base["excerpts"]
    fixtures.case(name="repeat-after-invalid-document",
                  registry=dict(base, documents=[dict(doc, authority="unapproved"), doc]), expected=[
        test_hit("QUO-03", "DOC", 5, path="excerpts.json", message="invalid document entry"),
        test_hit("QUO-03", "DOC", 13, path="excerpts.json", message="duplicate document id"),
    ])
    fixtures.case(name="repeat-after-invalid-excerpt",
                  registry=dict(base, excerpts=[dict(excerpt, statement="opinion"), excerpt]), expected=[
        test_hit("QUO-03", "DOC:1", 15, path="excerpts.json", message="invalid excerpt entry"),
        test_hit("QUO-03", "DOC:1", 21, path="excerpts.json", message="duplicate excerpt id"),
    ])
    fixtures.case(name="repeat-with-invalid-excerpt",
                  registry=dict(base, excerpts=[excerpt, dict(excerpt, statement="opinion")]), expected=[
        test_hit("QUO-03", "DOC:1", 21, path="excerpts.json", message="duplicate excerpt id"),
        test_hit("QUO-03", "DOC:1", 21, path="excerpts.json", message="invalid excerpt entry"),
    ])

    # ER-43: escape the message too, without escaping other characters or
    # changing the order determined by the raw values.
    reporter = Reporter(folder)
    reporter.add("X", "a!b.md", 1, "ordinary")
    reporter.add("X", "a\nb.md", 1, "left\r\nright\\tail")
    out, err = io.StringIO(), io.StringIO()
    ensure(reporter.emit("text", out, err) == 1 and out.getvalue() ==
           r"a\nb.md:1: X left\r\nright\tail" + "\n" + "a!b.md:1: X ordinary\n",
           "text escapes CR and LF after sorting by the raw value")


def evidence_roles_checks(fixtures):
    claim = {"id": "PB-0001", "status": "active", "assertion": "Read [signed:DOC:9] and [signed:DOC:9].",
             "pointers": []}
    unknown = test_hit("QUO-05", "DOC:9", 6, path="claims.json")
    fixtures.case(name="ungated-claim-two-pointers", claims=[claim], expected=[unknown, unknown])

    def gate_claims(cfg):
        cfg["gated"].append({"path": "./claims.json", "role": "record"})

    fixtures.case(name="gated-claim-two-pointers", claims=[claim], override=gate_claims, status=2)
    raw = '{"schema":1,"claims":[{"id":"PB-0001","status":"active","assertion":"Read [signed:bad."}]}'
    fixtures.case(name="gated-claim-malformed-pointer", claims=raw, override=gate_claims, status=2)


def round_8b_checks(fixtures):
    claim = {"id": "PB-0002", "assertion": "Read the \u201cnotice.", "pointers": []}
    for tag, entry in (("boolean", dict(claim, status=True)), ("withdrawn", dict(claim, status="withdrawn")),
                       ("absent", claim)):
        fixtures.case(name=f"claim-status-{tag}", claims=[entry])
    fixtures.case(name="claim-status-active-control", claims=[dict(claim, status="active")], expected=[
        test_hit("QUO-04", line=6, path="claims.json", message="opening mark without a closing mark"),
    ])

    value = parse_json('[10, 10.0, 1e1, true]')
    ensure(value == [10, 10, 10, True] and [type(item) for item in value] == [int, float, float, bool],
           "ER-61 JSON types follow the syntax, not the numeric value")
    serialized = json.dumps(fixture_registry())
    for name, wrong in (("fraction", "1.0"), ("exponent", "1e0"), ("boolean", "true"), ("string", '"1"')):
        fixtures.case(name=f"registry-schema-{name}", registry=serialized.replace('"schema": 1', '"schema": ' + wrong),
                      expected=[test_hit("QUO-03", path="excerpts.json",
                                         message="invalid excerpt registry structure or schema")])
    fixtures.case(name="config-fraction-limit", override=lambda cfg: cfg["budget"].update(package_max=9000.0), status=2)
    fixtures.case(name="config-exponent-schema",
                  config_text=lambda cfg: json.dumps(cfg).replace('"schema": 1', '"schema": 1e0'), status=2)

    other = "Copper holds [claim:PB-0007]."
    registry = fixture_registry([("DOC:6", "A b."), ("DOC:7", other)], aliases=["MAP-X"],
                                terms=[{"term": "halt rule", "excerpts": ["DOC:6"]}])
    fixtures.case(name="claim-token-inside-quotation", registry=registry,
                  prose="The halt rule holds. " + quoted(other, "DOC:7"))
    fixtures.case(name="terms-and-aliases-inside-region", registry=registry,
                  prose="Read <!--g:t-->halt rule MAP-X.md<!--/g--> here.")
    pointer = "See [signed:FND:2] for the note."
    fixtures.case(name="finding-pointer-in-assertion", registry=finding_registry(),
                  claims=[dict(claim, status="active", assertion=pointer)])
    fixtures.case(name="finding-pointer-in-prompt", registry=finding_registry(), mode="check-prompt",
                  prose=quoted("A b.", "DOC:3") + " " + pointer,
                  manifest=fixture_manifest(findings=[{"id": "FIX-1", "quote": "DOC:3"}]),
                  override=lambda cfg: cfg["quotation"]["quotable"]["prompt"].remove("finding"))

    base = fixture_registry()
    doc, = base["documents"]
    excerpt, = base["excerpts"]
    fixtures.case(name="verify-invalid-registry-shape", mode="verify-excerpts", registry=dict(base, schema=2), expected=[
        test_hit("QUO-03", path="excerpts.json", message="invalid excerpt registry structure or schema"),
    ])
    duplicate = test_hit("QUO-03", "DOC", 13, path="excerpts.json", message="duplicate document id")
    fixtures.case(name="verify-duplicate-after-invalid-doc", mode="verify-excerpts",
                  registry=dict(base, documents=[dict(doc, authority="unapproved"), doc]), expected=[
                      test_hit("QUO-03", "DOC", 5, path="excerpts.json", message="invalid document entry"), duplicate,
                  ])
    fixtures.case(name="verify-first-document-stays-valid", mode="verify-excerpts",
                  registry=dict(base, documents=[doc, dict(doc)]),
                  expected=[test_hit("QUO-31", "DOC", 5, path="excerpts.json"), duplicate])
    source = "Paddles stop.\nSails fall.\n"
    base = fixture_registry([("DOC:1", "Paddles turn."), ("DOC:2", "Sails rise.")], source=source)
    first, second = base["excerpts"]
    fixtures.case(name="verify-duplicate-after-invalid-excerpt", mode="verify-excerpts", sources={"DOC": source},
                  registry=dict(base, excerpts=[dict(first, statement="opinion"), first]), expected=[
                      test_hit("QUO-03", "DOC:1", 15, path="excerpts.json", message="invalid excerpt entry"),
                      test_hit("QUO-03", "DOC:1", 21, path="excerpts.json", message="duplicate excerpt id"),
                  ])
    fixtures.case(name="verify-valid-sibling-of-invalid-excerpt", mode="verify-excerpts", sources={"DOC": source},
                  registry=dict(base, excerpts=[first, dict(second, text_sha256="0" * 64)]), expected=[
                      test_hit("QUO-33", "DOC:1", 15, path="excerpts.json"),
                      test_hit("QUO-03", "DOC:2", 21, path="excerpts.json", message="excerpt text digest differs"),
                  ])


def live_registry_regressions(fixtures):
    base = fixture_registry(terms=[{"term": "halt rule", "excerpts": ["DOC:9"]}])
    term, = base["terms"]
    bad_reference = test_hit("QUO-03", "halt rule", 23, path="excerpts.json",
                             message="term refers to an unregistered excerpt")
    fixtures.case(name="live-term-missing-excerpt", prose="The halt rule holds.", registry=base,
                  expected=[bad_reference, test_hit("QUO-11")])
    fixtures.case(name="live-term-syntax-exemption", prose="The halt rule holds. " + quoted("Paddles turn.", "DOC:9"),
                  registry=base, expected=[bad_reference, test_hit("QUO-05", "DOC:9")])
    term_registry = dict(base, terms=[dict(term, excerpts=["DOC:1"], note="extra")])
    fixtures.case(name="live-term-key-used", prose="The halt rule holds.", registry=term_registry,
                  expected=[test_hit("QUO-03", "halt rule", 23, path="excerpts.json", message="invalid term entry"),
                            test_hit("QUO-11")])

    base = fixture_registry(authority="unapproved", aliases=["MAP-X"])
    bad_doc = test_hit("QUO-03", "DOC", 5, path="excerpts.json", message="invalid document entry")
    fixtures.case(name="live-document-alias", prose="Consult MAP-X.md.", registry=base,
                  expected=[bad_doc, test_hit("QUO-12")])
    fixtures.case(name="live-verify-bad-document", mode="verify-excerpts", registry=base,
                  sources={"DOC": "Not the same text.\n"}, expected=[bad_doc])

    base = fixture_registry([("DOC", "Paddles turn."), ("DOC:2", "Sails rise.")])
    fixtures.case(name="live-malformed-excerpt-id", prose=quoted("Paddles turn.", "DOC:2"), registry=base, expected=[
        test_hit("QUO-03", "DOC", 15, path="excerpts.json", message="invalid excerpt entry"),
        test_hit("QUO-08", "DOC:2", message="quotation matches DOC, not DOC:2"),
    ])

    base = fixture_registry([("NOD:1", "Paddles turn.")])
    fixtures.case(name="live-prompt-no-document", mode="check-prompt", prose=quoted("Paddles turn.", "NOD:1"),
                  registry=base, manifest=fixture_manifest(findings=[{"id": "FIX-1", "quote": "NOD:1"}],
                                                           rules=["NOD:1"]), expected=[
                      test_hit("QUO-03", "NOD:1", 15, path="excerpts.json",
                               message="excerpt document is not registered"),
                  ])

    base = fixture_registry()
    doc, = base["documents"]
    excerpt, = base["excerpts"]
    fixtures.case(name="live-ignore-defective-file", prose=quoted("Paddles turn."),
                  registry=dict(base, excerpts=[dict(excerpt, statement="opinion")]),
                  extra_registries=[dict(base, schema=2)], expected=[
                      test_hit("QUO-03", "DOC:1", 15, path="excerpts.json", message="invalid excerpt entry"),
                      test_hit("QUO-03", path="more-0.json", message="invalid excerpt registry structure or schema"),
                  ])
    fixtures.case(name="legacy-mixed-aliases",
                  registry=dict(base, documents=[dict(doc, aliases=["MAP-X", 5])], excerpts=[]), expected=[
                      test_hit("QUO-03", "DOC", 5, path="excerpts.json", message="invalid document entry"),
                  ])
    fixtures.case(name="legacy-mixed-term-excerpts",
                  registry=dict(base, terms=[{"term": "halt rule", "excerpts": ["DOC:1", 5]}]), expected=[
                      test_hit("QUO-03", "halt rule", 23, path="excerpts.json", message="invalid term entry"),
                  ])


def self_test(out, err):
    try:
        with tempfile.TemporaryDirectory() as folder:
            fixtures = Fixtures(Path(folder))
            vectors = list(vector_checks(folder, fixtures))
            rule_checks(fixtures)
            interface_checks(fixtures)
            round_three_checks(fixtures)
            round_four_checks(fixtures)
            tools_review_checks(fixtures, folder)
            evidence_roles_checks(fixtures)
            round_8b_checks(fixtures)
            live_registry_regressions(fixtures)
            check_inventory(fixtures.runs, vectors)
            for number in vectors:
                print(f"self-test VEC-{number}: PASS", file=out)
            for rule in OWNED_RULES:
                print(f"self-test {rule}: positive PASS, negative PASS", file=out)
    except Exception as exc:
        print(f"[{TOOL}] self-test failed: {exc}", file=err)
        return 1
    return 0


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8", newline="\n")
    sys.stderr.reconfigure(encoding="utf-8", newline="\n")
    sys.exit(run(sys.argv[1:], sys.stdout, sys.stderr))
