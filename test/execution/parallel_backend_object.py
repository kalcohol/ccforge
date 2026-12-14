#!/usr/bin/env python3
"""Inspect the standalone parallel backend and isolated production paths."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "test/execution/runtime"
POOL = ROOT / "src/std/parallel_scheduler/default_pool.cpp"
VIRTUALS = ("schedule", "schedule_bulk_chunked", "schedule_bulk_unchunked")
PRODUCTION = {"factory", "vtable", *VIRTUALS}
ITANIUM_SCOPE = "NSt9execution24__forge_parallel_default"
ITANIUM_FACTORY = "_Z" + ITANIUM_SCOPE + "10__instanceEv"
ITANIUM_WORKERS = "_Z" + ITANIUM_SCOPE + "14__worker_countEv"
PREFIX = "test_execution_parallel_backend_"
ENTRIES = ("start", "publish", "dequeue", "ordinary")
# Isolate one external entry in the probe TU. These references can only be
# introduced by that entry's reachable engine code, not by another wrapper.
# Match ABI names in the native object, irrespective of whether the compiler
# inlines the engine function. Publish does not take the start path.
WITNESS = {
    "start": r"_M_start_thread|pthread_create|_beginthreadex|_Thrd_start",
    "publish": r"notify_all|pthread_cond_broadcast|_Cnd_broadcast",
    "dequeue": r"pthread_cond_wait|condition_variable4wait|\?wait@condition_variable|_Cnd_wait",
    "ordinary": r"_Znw[my]St11align_val_t|\?\?2@\S*align_val_t",
}
HANDLER = re.compile(
    r"\b_*(?:imp_+)?(?:cxa_(?:thread_)?atexit\w*|cxa_at_quick_exit|(?:crt_)?(?:atexit|at_quick_exit)|onexit)\b"
)
QUICK_HANDLER = re.compile(r"\b_*(?:imp_+)?(?:cxa_|crt_)?at_quick_exit\b")
INITIALIZER = re.compile(r"_GLOBAL__sub_I|\.(?:init_array|ctors)\b|__mod_init_func|__init_offsets|\.CRT\$(?:XC|XI)\w*")


class MissingWitness(ValueError):
    def __init__(self, obj, missing):
        self.missing = missing
        super().__init__(f"{obj.name}: missing engine witnesses: {sorted(missing)}")


def call(*cmd):
    return subprocess.check_output([str(x) for x in cmd], text=True, stderr=subprocess.STDOUT)


def paths(symbols, pe=False):
    # COFF marks functions with () in the type column; a defined External
    # data symbol in the same section is not an entry.
    prefix = (r"^[^\n]*\bSECT\w+\b[^\n]*\(\s*\)[ \t]+External[ \t]+\|[ \t]+" if pe else
              r"^[ \t]*(?:(?:[\da-fA-F]+|-+)[ \t]+)?T[ \t]+")
    return {entry for entry in ENTRIES
            if re.search(prefix + r"_?i1a_emit_" + entry + r"[ \t]*$", symbols, re.MULTILINE)}


def production_paths(symbols, pe=False):
    # Require actual definitions for this specialization. In particular, a
    # relocation, a cold clone or an inherited method cannot witness a slot.
    if pe:
        defined = r"^[^\n]*\bSECT\w+\b[^\n]*?\bnotype[ \t]+"
        function = defined + r"\(\s*\)[ \t]+"
        local = r"(?:Static|External)[ \t]+\|[ \t]+"
        backend = r"\?\$__backend@U__production_policy@\?A\w+@__forge_parallel_default@execution@std@@"
        patterns = {
            "factory": function + r"External[ \t]+\|[ \t]+\?__instance@__forge_parallel_default@execution@std@@",
            "vtable": defined + local + r"\?\?_7" + backend,
            **{name: function + local + r"\?" + name + "@" + backend for name in VIRTUALS},
        }
    else:
        # ELF and Mach-O use the Itanium ABI. Match the anonymous namespace,
        # the production policy and the length-delimited member name.
        defined = r"^[ \t]*(?:(?:[\da-fA-F]+|-+)[ \t]+)?"
        backend = ITANIUM_SCOPE + "12_GLOBAL__N_19__backendINS1_19__production_policyEE"
        patterns = {
            "factory": defined + r"T[ \t]+_?" + ITANIUM_FACTORY + r"[ \t]*$",
            "vtable": defined + r"[drs][ \t]+_?_ZTV" + backend + r"E[ \t]*$",
            **{name: defined + r"t[ \t]+_?_Z" + backend + str(len(name)) + name + r"E\w+[ \t]*$"
               for name in VIRTUALS},
        }
    return {key for key, pattern in patterns.items() if re.search(pattern, symbols, re.MULTILINE)}


def parser_self_test():
    for label, address in (("GNU nm + LLVM plugin", "00000000"), ("llvm-nm", "----------------"),
                           ("address omitted", "")):
        lines = [f"{address} T i1a_emit_{entry}\n" for entry in ENTRIES]
        if paths("".join(lines)) != set(ENTRIES):
            raise ValueError(f"{label}: defined text parser control failed")
        for i, entry in enumerate(ENTRIES):
            for type_code in ("U", "t", "W"):
                missing = lines[:i] + [f"{address} {type_code} i1a_emit_{entry}\n"] + lines[i + 1:]
                if paths("".join(missing)) != set(ENTRIES) - {entry}:
                    raise ValueError(f"{label}: missing-entry parser control failed for {entry}")

    for entry in ENTRIES:
        coff = f"00B 00000000 SECT3  notype ()    External     | i1a_emit_{entry}\n"
        if paths(coff, pe=True) != {entry} or paths(coff.replace("()", "  "), pe=True):
            raise ValueError(f"COFF function/data parser control failed for {entry}")

    scope = "NSt9execution24__forge_parallel_default"
    backend = scope + "12_GLOBAL__N_19__backendINS1_19__production_policyEE"
    coff = "?$__backend@U__production_policy@?A0x123@__forge_parallel_default@execution@std@@"
    for key, code, abi, decorated in (
            ("factory", "T", "_Z" + scope + "10__instanceEv", "?__instance@__forge_parallel_default@execution@std@@"),
            ("vtable", "d", "_ZTV" + backend + "E", "??_7" + coff),
            *((name, "t", f"_Z{backend}{len(name)}{name}Em", f"?{name}@{coff}") for name in VIRTUALS)):
        line = f"00000000 {code} {abi}\n"
        kind, wrong = ("", "()") if key == "vtable" else ("()", "")
        entry = f"00B 00000000 SECT3  notype {kind} External | {decorated}\n"
        if (production_paths(line) != {key} or production_paths(line.replace(f" {code} ", " U "))
                or production_paths(entry, True) != {key} or production_paths(entry.replace("SECT3", "UNDEF"), True)
                or production_paths(entry.replace(f" {kind} External", f" {wrong} External"), True)):
            raise ValueError(f"backend symbol parser control failed for {key}")


def pool_probes(out):
    # The external factory would keep every path live in the I1a emission
    # TU. Only its private include copy loses the factory. The primary I1b
    # object always comes straight from POOL, without any test includes.
    text = POOL.read_text(encoding="utf-8")
    factory = re.compile(r"^std::shared_ptr<parallel_scheduler_replacement::parallel_scheduler_backend>"
                         r"\s+__instance\(\) noexcept \{.*?^\}", re.MULTILINE | re.DOTALL)
    engine, count = factory.subn("", text)
    if count != 1:
        raise ValueError("expected exactly one production factory definition")
    directory = out / "engine-only"
    directory.mkdir(exist_ok=True)
    (directory / POOL.name).write_text(engine, encoding="utf-8")

    # Leave the factory, vtable and all overrides intact when isolating
    # one submission. The shared negative drops that last call as well.
    method = re.compile(r"(void (schedule\w*)\([^{}]*?\) noexcept override \{)[^{}]*\}")
    if sorted(m[2] for m in method.finditer(text)) != sorted(VIRTUALS):
        raise ValueError("expected all three backend overrides")
    probes = {"factory-omission": text.replace("__instance()", "__omitted_instance()")}
    for keep in (*VIRTUALS, "calls-omission"):
        probes[keep] = method.sub(lambda m: m[0] if m[2] == keep else m[1] + "}", text)
    # Remove just one production override, keeping P concrete via an
    # inherited no-op. The other two paths still pull in the full engine.
    base = "parallel_scheduler_replacement::parallel_scheduler_backend"
    declaration = f"template <class _Policy>\nstruct __backend final : {base}"
    if text.count(declaration) != 1:
        raise ValueError("expected the production backend class template")
    for match in method.finditer(text):
        inherited = f"struct __omitted : {base} {{ " + match[1] + "} };\n"
        without = text[:match.start()] + text[match.end():]
        replacement = inherited + declaration.replace(base, "__omitted")
        probes[match[2] + "-omission"] = without.replace(declaration, replacement)
    for name, source in probes.items():
        (out / (name + ".cpp")).write_text(source, encoding="utf-8")


def symbol_set(text):
    return {match[1].split("@")[0] for line in text.splitlines()
            if (match := re.fullmatch(r"(?:\S+\s+)?[A-Za-z?]\s+(\S+)\s*", line.strip()))}


def check():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true", help="only run the symbol parser controls")
    parser.add_argument("--cxx")
    parser.add_argument("--nm", default="nm", help="bitcode-capable nm for ELF LTO")
    parser.add_argument("--runtime", help="ELF shared libstdc++ to compare (defaults to the compiler's library)")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--platform", choices=("elf", "macho", "pe"),
                        default={"darwin": "macho", "win32": "pe"}.get(sys.platform, "elf"))
    parser.add_argument("--mode", choices=("O0", "O2", "LTO"), action="append")
    parser.add_argument("--flag", action="append", default=[], help="additional compile flag; repeat as needed")
    args = parser.parse_args()
    parser_self_test()
    if args.self_test:
        print("GNU plugin, llvm-nm and COFF symbol parser controls passed")
        return
    if not args.cxx or not args.out:
        parser.error("--cxx and --out are required for object inspection")
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    pe = args.platform == "pe"
    elf = args.platform == "elf"
    clang = elf and "clang" in call(args.cxx, "--version").lower()

    msvc_shadow = []
    if pe:
        include = os.environ.get("INCLUDE", "").split(os.pathsep)
        for header in ("execution", "utility"):
            try:
                native = next(Path(path) / header for path in include if path and (Path(path) / header).is_file())
            except StopIteration:
                raise ValueError(f"MSVC native <{header}> not found; use a Developer Command Prompt") from None
            msvc_shadow.append(f'/DFORGE_MSVC_{header.upper()}_HEADER="{native.as_posix()}"')

    def compile_object(part, name, mode, *defines):
        source = part if isinstance(part, Path) else SRC / (PREFIX + part + ".cpp")
        output = args.out / (name + (".obj" if pe else ".o"))
        includes = [ROOT / "backport"]
        if part == "emit":
            includes.append(args.out / "engine-only")
        if pe:
            flags = ["/nologo", "/c", "/EHsc", "/std:c++latest", "/Zc:__cplusplus",
                     "/Od" if mode == "O0" else "/O2", f"/Fo{output}",
                     *["/I" + str(path) for path in includes],
                     *["/D" + define for define in defines], *msvc_shadow]
        else:
            flags = ["-c", "-std=c++23", "-pthread", "-O0" if mode == "O0" else "-O2",
                     "-o", output, *["-I" + str(path) for path in includes],
                     *["-D" + define for define in defines]]
        if mode == "LTO":
            # PE and Mach-O lifetime inspection uses normal plain objects.
            if not elf:
                raise ValueError("ELF LTO requires plugin-aware tools")
            flags += ["-flto"]
        call(args.cxx, *flags, *args.flag, source)
        return output

    def materialize(obj, mode):
        if mode != "LTO":
            return obj
        native = obj.with_suffix(".native.o")
        linker = "-fuse-ld=lld" if clang else "-flinker-output=nolto-rel"
        call(args.cxx, *args.flag, "-O2", "-flto", "-nostdlib", "-r", linker, "-o", native, obj)
        return native

    def listings(obj):
        if pe:
            symbols = call("dumpbin", "/nologo", "/symbols", "/headers", "/relocations", obj)
            sections = ""
        else:
            symbols = call(args.nm, "-a", obj)
            sections = call("readelf", "-WSr", obj) if elf else call("otool", "-l", obj)
        obj.with_suffix(".symbols.txt").write_text(symbols + sections, encoding="utf-8")
        return symbols, sections

    def sdk_links_quick():
        source = SRC.parent / "compile" / (PREFIX + "at_quick_exit.cpp")
        if pe:
            flags = ["/nologo", "/EHsc", "/std:c++latest", f"/Fo{args.out / 'link-quick.obj'}",
                     f"/Fe{args.out / 'link-quick.exe'}"]
        else:
            flags = ["-std=c++23", "-o", args.out / "link-quick"]
        try:
            call(args.cxx, *flags, *args.flag, source)
        except subprocess.CalledProcessError as exc:
            # A diagnostic mentioning only the probe's filename is not
            # evidence that the SDK lacks the registration function.
            if not QUICK_HANDLER.search(exc.output.replace(source.name, "")):
                raise
            print("SDK does not declare and link at_quick_exit; quick control unavailable")
            return False
        return True

    def native_symbols(obj, mode):
        return "".join(listings(materialize(obj, mode)))

    def require_paths(obj, mode, entries):
        if mode == "LTO":
            raw = call(args.nm, "-a", obj)
            obj.with_suffix(".symbols.txt").write_text(raw, encoding="utf-8")
            # GCC's plugin only exposes external names. Check internal
            # definitions in materialized native code on both toolchains.
            external = {*ENTRIES, "factory"}
            if (paths(raw) | production_paths(raw)) & external != entries & external:
                raise ValueError(f"{obj.name}: incorrect bitcode entries")
        native = materialize(obj, mode)
        symbols, sections = listings(native)
        found = paths(symbols, pe) | production_paths(symbols, pe)
        if found != entries:
            raise ValueError(f"{obj.name}: incorrect native entries: {sorted(found ^ entries)}")
        listing = symbols + sections
        expected = ENTRIES if entries & PRODUCTION else entries
        missing = {entry for entry in expected if not re.search(WITNESS[entry], listing)}
        if missing:
            raise MissingWitness(obj, missing)
        return native, listing

    def require_clean(obj, native, listing, mode, allowed=ITANIUM_FACTORY):
        if forbidden := HANDLER.search(listing) or INITIALIZER.search(listing):
            raise ValueError(f"{obj.name}: unrequested lifetime dependency {forbidden[0]}")
        if re.search(r"12basic_stringI|\?\$basic_string@|query_parallel_scheduler_backend", listing):
            raise ValueError(f"{obj.name}: string or public query dependency in pool")
        if not elf:
            return
        definitions = symbol_set(call(args.nm, "-g", "--defined-only", obj))
        if mode == "LTO":
            definitions |= symbol_set(call(args.nm, "-g", "--defined-only", native))
        # Each standalone translation unit owns a single cross-object definition.
        helpers = {s for s in definitions if "__forge_parallel_default" in s and s != allowed}
        if helpers:
            raise ValueError(f"{obj.name}: externally visible private helpers: {sorted(helpers)}")
        overlap = sorted(definitions & runtime)
        if mode != "O0" and overlap:
            raise ValueError(f"{obj.name}: runtime exports shared by engine: {', '.join(overlap)}")
        if mode == "O0" and overlap:
            print(f"{obj.name}: recorded runtime overlap ({len(overlap)}): {', '.join(overlap)}")

    def require_omission(obj, mode, entries, omitted):
        try:
            require_paths(obj, mode, entries)
        except MissingWitness as exc:
            if exc.missing != omitted:
                raise
            return
        raise ValueError(f"{obj.name}: call omission still reaches the engine")

    runtime = set()
    if elf:
        lib = args.runtime or call(args.cxx, "-print-file-name=libstdc++.so").strip()
        # The object scanner may be LLVM-specific, but this library is ELF,
        # not bitcode. GNU nm understands its versioned dynamic symbols.
        runtime = symbol_set(call("nm", "-D", "--defined-only", lib))
        if not runtime:
            raise ValueError("runtime export list was empty")

    pool_probes(args.out)
    quick_available = sdk_links_quick()
    for mode in args.mode or (("O0", "O2", "LTO") if elf else ("O0", "O2")):
        pool = compile_object(POOL, mode + "-pool", mode)
        native, listing = require_paths(pool, mode, PRODUCTION)
        require_clean(pool, native, listing, mode)
        workers = compile_object(POOL.with_name("default_workers.cpp"), mode + "-workers", mode)
        worker_native = materialize(workers, mode)
        symbols, sections = listings(worker_native)
        require_clean(workers, worker_native, symbols + sections, mode, ITANIUM_WORKERS)
        if pe:
            policy = r"External[ \t]+\|[ \t]+\?__worker_count@__forge_parallel_default@execution@std@@"
            reference = r"\bUNDEF\b[^\n]*" + policy
            definition = r"\bSECT\w+\b[^\n]*\(\s*\)[ \t]+" + policy
        else:
            policy = r"[ \t]+_?" + ITANIUM_WORKERS + r"[ \t]*$"
            reference, definition = r"\bU" + policy, r"\bT" + policy
        if not re.search(reference, listing, re.M) or not re.search(definition, symbols, re.M):
            raise ValueError(f"{mode}: expected the pool to import the standalone worker policy")
        for name in VIRTUALS:
            isolated = compile_object(args.out / (name + ".cpp"), mode + "-" + name, mode)
            require_clean(isolated, *require_paths(isolated, mode, PRODUCTION), mode)
        omitted = compile_object(args.out / "calls-omission.cpp", mode + "-calls-omission", mode)
        require_omission(omitted, mode, PRODUCTION, set(ENTRIES))
        for name in ("factory", *VIRTUALS):
            variant = name + "-omission"
            missing = compile_object(args.out / (variant + ".cpp"), mode + "-" + variant, mode)
            require_paths(missing, mode, PRODUCTION - {name})
        print(f"{mode}: standalone factory, vtable and three overrides witnessed; individual omissions detected")

        good = compile_object("emit", mode + "-engine", mode)
        require_clean(good, *require_paths(good, mode, set(ENTRIES)), mode)
        for index, entry in enumerate(ENTRIES, 1):
            only = f"FORGE_I1A_ONLY_PATH={index}"
            isolated = compile_object("emit", f"{mode}-{entry}", mode, only)
            # Isolating the entry prevents one wrapper's reference from
            # vouching for another. Scan these same witnessed objects.
            require_clean(isolated, *require_paths(isolated, mode, {entry}), mode)
            omitted = compile_object("emit", f"{mode}-{entry}-omission", mode, only, "FORGE_I1A_OMIT_CALL")
            require_omission(omitted, mode, {entry}, {entry})
        combined = compile_object("emit", f"{mode}-combined-omission", mode, "FORGE_I1A_OMIT_ORDINARY")
        require_omission(combined, mode, set(ENTRIES), {"ordinary"})
        print(f"{mode}: four witnessed clean objects; isolated and combined call omissions rejected")

        lifetime = compile_object("object_control", mode + "-lifetime", mode)
        life = native_symbols(lifetime, mode)
        if not HANDLER.search(life) or not INITIALIZER.search(life):
            raise ValueError(f"{mode}: destructor/atexit control did not fire")
        constructor = compile_object("object_control", mode + "-initializer", mode, "FORGE_I1A_INITIALIZER_CONTROL")
        init = native_symbols(constructor, mode)
        if not INITIALIZER.search(init) or HANDLER.search(init):
            raise ValueError(f"{mode}: constructor-only control did not isolate a dynamic initializer")
        ordinary = compile_object("object_control", mode + "-ordinary_exit", mode,
                                  "FORGE_I1A_ORDINARY_EXIT_CONTROL")
        ordinary_exit = native_symbols(ordinary, mode)
        if not HANDLER.search(ordinary_exit) or QUICK_HANDLER.search(ordinary_exit):
            raise ValueError(f"{mode}: ordinary registration must not satisfy the quick predicate")
        if quick_available:
            quick = compile_object("object_control", mode + "-quick", mode, "FORGE_I1A_QUICK_EXIT_CONTROL")
            if not QUICK_HANDLER.search(native_symbols(quick, mode)):
                raise ValueError(f"{mode}: at_quick_exit control did not fire")
        print(f"{mode}: clean lifetime; exit-registration and constructor-only controls detected separately")


if __name__ == "__main__":
    try:
        check()
    except (OSError, subprocess.CalledProcessError, ValueError) as error:
        print(getattr(error, "output", error), file=sys.stderr)
        raise SystemExit(1)
