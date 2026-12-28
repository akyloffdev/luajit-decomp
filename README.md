Decompiler for LuaJIT 2.0 and 2.1 bytecode (`\x1BLJ`), written in C11 with a small Python CLI wrapper and a Lua source formatter (`lua-src-tool`).

Handles little- and big-endian streams, stripped and unstripped chunks, LuaJIT 2.0 opcode remapping, unreachable anti-decompiler blocks, CP1251/UTF-8 strings, and Unicode paths on Windows.

Licensed under [MIT](LICENSE).

## Build

Requires a C11 compiler (`gcc`, `clang`, or MSVC) and CMake 3.16+.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

With AddressSanitizer and UndefinedBehaviorSanitizer (GCC/Clang):

```bash
cmake -B build-asan -DENABLE_SANITIZERS=ON -DBUILD_TESTING=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

There is also a `Makefile` with `all`, `test`, `asan`, and `clean` targets if you prefer `make` on POSIX or MinGW.

## Usage

You can run the C binaries directly:

```bash
luac_decomp input.luac -o output.lua
luac_decomp input.luac -o output.lua --raw --dump-unvisited --no-banner
luac_diag input.luac
```

Or install the Python wrappers (Python 3.11+):

```bash
pip install -e ".[dev]"
luajit-decomp input.luac -o output.lua
luajit-decomp input.luac --diag
lua-src-tool obfuscated.lua -o clean.lua
```

`luajit-decomp` uses binaries from `build/` (or `PATH`) and compiles them on the fly with `gcc`/`clang` if the sources are newer.

Flags:
- `-o`, `--output` — output file path (defaults to `<input>.decompiled.lua`)
- `--raw` (`--raw-strings` in `luajit-decomp`) — escape non-ASCII bytes as `\xHH` instead of decoding CP1251/UTF-8
- `--dump-unvisited` — append prototypes not reachable from the root chunk
- `--no-banner` — omit the header, footer, and inline comment lines from output
- `-q`, `--quiet` — suppress the stdout summary
- `--diag` (`luajit-decomp` only) — run `luac_diag` instead of decompiling

## Format support

- **LuaJIT 2.0 / 2.1 (`\x1BLJ`)** — decompilation (LE/BE, stripped/unstripped)
- **Lua 5.1 (`\x1BLua\x51`)** — header inspection only
- **Lua 5.x non-5.1 / plain Lua / unknown** — format detection and 64-byte hex dump (`luac_decomp` exits non-zero on unknown/unsupported formats)

## Quick test on a real script

Run against a stripped MoonLoader LuaJIT 2.1 script (`1.56 MB`):

| Metric | Value |
| --- | --- |
| Prototypes | 1239 / 1239 (0 failed, 0 unknown ops) |
| Output | 58,938 lines (44,319 statements) |
| Dead blocks skipped | 232 |
| `if` / `while` / `for` num / `for` gen | 6,277 / 102 / 130 / 517 |
| Method calls / tables | 1,762 / 4,667 |
| Fallback `goto` / labels | 965 / 739 |

No `decompile error`, `_KSTR_ERR`, or `_REG_ERR` markers appeared in the output.

## Notes on internals

- Each prototype is parsed through its own `sizept`-bounded reader and rejected if trailing bytes remain or a child prototype is referenced more than once.
- `ULEB128` and `ULEB128_33` decoders check shift bounds explicitly before shifting, and section counts are checked against remaining bytes before allocation.
- Register liveness uses a stack-allocated 256-bit bitset (`uint64_t[4]`); if iteration hits the cap on a pathological CFG, remaining defs are conservatively materialized as locals.
- If a jump targets inside a conditional block, that block is left as a flat conditional `goto` + outer label instead of wrapping the label in a nested `if` scope.
- `double` literals are checked for `%.15g` roundtrip equality via `strtod` before widening to `%.17g`. `NaN` and infinities emit `(0/0)` and `±math.huge`.
- On Windows, `main()` reads raw UTF-16 arguments via `GetCommandLineW`/`CommandLineToArgvW` and passes UTF-8 to `_wfopen`, so non-ASCII paths work regardless of the active ANSI codepage.

## Limitations

- `while` loops emit `while true do` with a guarded `break` instead of lifting the condition into the loop header.
- Unstripped debug info (`sizedbg`) is skipped. Parameters and locals are named `a0..aN` / `v0..vN` (top-level `local x = require("...")` bindings get renamed from the module name).
- `FR2` (GC64) frame layout is not modeled beyond opcode decoding; a warning is printed to `stderr` when the flag is set.
- Folding `not (a < b)` into `a >= b` does not preserve IEEE-754 `NaN` comparison semantics.

## Layout

```text
csrc/                C11 source (common, lj_parser, lj_cfg, lj_ir, lj_emit, main, diag_main)
src/luajit_decomp/   Python CLI (cli.py, lua_src.py)
examples/            Sample .luac fixtures used in tests
tests/               C unit/fuzz tests (test_c_unit.c) and pytest tests (test_cli.py)
```

## Tests

```bash
ctest --test-dir build --output-on-failure
ruff check .
ruff format --check .
pytest -q
```
