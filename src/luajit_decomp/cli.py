import argparse
import shutil
import subprocess
import sys
from pathlib import Path

from . import __version__

EXE_SUFFIX = ".exe" if sys.platform == "win32" else ""
CORE_SOURCES = ("common.c", "lj_parser.c", "lj_cfg.c", "lj_ir.c", "lj_emit.c")


def find_c_compiler() -> Path | None:
    for name in ("gcc", "clang", "cc"):
        found = shutil.which(name)
        if found is not None:
            return Path(found)
    return None


def _project_root() -> Path:
    return Path(__file__).resolve().parents[2]


def _find_binary(name: str, root: Path) -> Path | None:
    exe_name = f"{name}{EXE_SUFFIX}"
    for candidate in (root / "build" / exe_name, root / "build" / "Release" / exe_name):
        if candidate.is_file():
            return candidate
    on_path = shutil.which(exe_name)
    return Path(on_path) if on_path is not None else None


def compile_if_needed(csrc_dir: Path, exe_path: Path, entry_src: str) -> int:
    sources = [csrc_dir / name for name in (*CORE_SOURCES, entry_src)]
    headers = list(csrc_dir.glob("*.h"))
    if exe_path.is_file():
        exe_mtime = exe_path.stat().st_mtime
        newest = max(path.stat().st_mtime for path in (*sources, *headers))
        if exe_mtime >= newest:
            return 0
    compiler = find_c_compiler()
    if compiler is None:
        print("Error: no C compiler (gcc, clang, cc) was found in PATH", file=sys.stderr)
        return 1
    exe_path.parent.mkdir(parents=True, exist_ok=True)
    cmd = [str(compiler), "-std=c11", "-O2", "-Wall", "-Wextra", "-Wshadow", "-Wformat=2", "-Werror"]
    cmd.extend(str(path) for path in sources)
    cmd.extend(["-o", str(exe_path)])
    if sys.platform == "win32":
        cmd.append("-lshell32")
    else:
        cmd.append("-lm")
    proc = subprocess.run(cmd, shell=False, capture_output=True, text=True, errors="replace")
    if proc.stderr:
        print(proc.stderr, file=sys.stderr, end="")
    if proc.returncode != 0:
        if proc.stdout:
            print(proc.stdout, file=sys.stderr, end="")
        print(f"Error: compilation failed with code {proc.returncode}", file=sys.stderr)
    return proc.returncode


def _is_fresh_binary(exe_path: Path, csrc_dir: Path, entry_src: str) -> bool:
    if not exe_path.is_file():
        return False
    sources = (*[csrc_dir / name for name in (*CORE_SOURCES, entry_src)], *csrc_dir.glob("*.h"))
    newest = max(path.stat().st_mtime for path in sources)
    return exe_path.stat().st_mtime >= newest


def resolve_binary(name: str, entry_src: str) -> tuple[Path | None, int]:
    root = _project_root()
    csrc_dir = root / "csrc"
    prebuilt = _find_binary(name, root)
    if prebuilt is not None and (not csrc_dir.is_dir() or _is_fresh_binary(prebuilt, csrc_dir, entry_src)):
        return prebuilt, 0
    if csrc_dir.is_dir():
        exe_path = root / "build" / f"{name}{EXE_SUFFIX}"
        rc = compile_if_needed(csrc_dir, exe_path, entry_src)
        return (exe_path if rc == 0 else None), rc
    found = prebuilt
    if found is None:
        print(f"Error: {name} binary not found in build/ or PATH", file=sys.stderr)
        return None, 1
    return found, 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="luajit-decomp", description="Decompile LuaJIT 2.0/2.1 bytecode.")
    parser.add_argument("input", type=Path, help="Input .luac file")
    parser.add_argument("-o", "--output", type=Path, default=None, help="Output .lua path")
    parser.add_argument("--raw-strings", action="store_true", help=r"Emit \xHH escapes without CP1251/UTF-8 decoding")
    parser.add_argument("--dump-unvisited", action="store_true", help="Append unvisited prototypes to output")
    parser.add_argument("--no-banner", action="store_true", help="Disable header/footer/inline watermarks")
    parser.add_argument("-q", "--quiet", action="store_true", help="Suppress stdout summary report")
    parser.add_argument("--diag", action="store_true", help="Run format/CFG diagnostics instead of decompiling")
    parser.add_argument("--version", action="version", version=f"%(prog)s {__version__}")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    if not args.input.is_file():
        print(f"Error: file not found: {args.input}", file=sys.stderr)
        return 1

    if args.diag:
        diag_exe, rc = resolve_binary("luac_diag", "diag_main.c")
        if diag_exe is None:
            return rc
        run = subprocess.run([str(diag_exe), str(args.input)], shell=False)
        return run.returncode

    exe_path, rc = resolve_binary("luac_decomp", "main.c")
    if exe_path is None:
        return rc

    out_path = args.output if args.output is not None else args.input.with_name(f"{args.input.name}.decompiled.lua")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    cmd = [str(exe_path), str(args.input), str(out_path)]
    if args.raw_strings:
        cmd.append("--raw")
    if args.dump_unvisited:
        cmd.append("--dump-unvisited")
    if args.no_banner:
        cmd.append("--no-banner")
    if args.quiet:
        cmd.append("--quiet")

    run = subprocess.run(cmd, shell=False)
    if run.returncode != 0:
        print(
            f"Error: decompiler exited with code {run.returncode} (0x{run.returncode & 0xFFFFFFFF:08X})",
            file=sys.stderr,
        )
    return run.returncode


def entrypoint() -> None:
    raise SystemExit(main())


if __name__ == "__main__":
    entrypoint()
