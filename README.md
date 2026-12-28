[![Release](https://img.shields.io/github/v/release/akyloffdev/luajit-decomp)](https://github.com/akyloffdev/luajit-decomp/releases/latest)
[![CI](https://img.shields.io/github/actions/workflow/status/akyloffdev/luajit-decomp/ci.yml?branch=main&label=CI)](https://github.com/akyloffdev/luajit-decomp/actions/workflows/ci.yml)
[![C11](https://img.shields.io/badge/C-11-555555.svg?logo=c&logoColor=white)](CMakeLists.txt)
[![Python](https://img.shields.io/badge/Python-3.11%2B-3776AB.svg?logo=python&logoColor=white)](pyproject.toml)
[![Platforms](https://img.shields.io/badge/platform-Windows%20%7C%20Linux-lightgrey.svg)](https://github.com/akyloffdev/luajit-decomp/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Decompiler for LuaJIT 2.0 and 2.1 bytecode (`\x1BLJ`), written in C11 with an optional Python CLI wrapper and a Lua source formatter (`lua-src-tool`).

Handles little- and big-endian streams, stripped and unstripped chunks, LuaJIT 2.0 opcode remapping, unreachable anti-decompiler blocks, CP1251/UTF-8 strings, and Unicode paths on Windows.

## Quick start (Windows `.exe`)

Python and a compiler are **not** required to use the prebuilt binaries.

1. Download `luajit-decomp-windows-x64.zip` from the [latest release](https://github.com/akyloffdev/luajit-decomp/releases/latest) and unpack it (`luac_decomp.exe` and `luac_diag.exe`).
2. **Drag and drop** any `.luac` file onto `luac_decomp.exe`. It writes `<file>.luac.decompiled.lua` right next to the original file.
3. Or run it from PowerShell / `cmd` in the unpacked folder:

```powershell
# Decompile to <input>.decompiled.lua
.\luac_decomp.exe script.luac

# Choose output path and extra options
.\luac_decomp.exe script.luac -o output.lua --dump-unvisited --no-banner

# Keep raw \xHH escapes (skip CP1251/UTF-8 string decoding)
.\luac_decomp.exe script.luac -o output.lua --raw

# Inspect header, flags, prototype count, and CFG without decompiling
.\luac_diag.exe script.luac
```

If Windows SmartScreen warns about an unsigned executable, click **More info → Run anyway**.

## Quick start (Linux binary)

```bash
tar -xzf luajit-decomp-linux-x64.tar.gz
chmod +x luac_decomp luac_diag
./luac_decomp script.luac -o output.lua
./luac_diag script.luac
```

## Example output

Running `luac_decomp.exe` on a stripped `1.56 MB` MoonLoader LuaJIT 2.1 script (`arztools.luac`):

```text
=== LUAC MODULAR DECOMPILER REPORT ===
Input file        : E:\arz\bin\arizona\moonloader\arztools.luac
Output Lua file   : .\out\arztools.lua (2428234 bytes, 58938 lines)
Format            : LuaJIT 2.1 (unknown_ops=0, trailing=0)
String mode       : UTF-8 (CP1251 decoded + long strings)
Unique protos     : 1239 / 1239 (emit calls=1240, failed=0)
Statements        : 44319 (hoisted=761, bool_folds=285, dead_blocks_skipped=232)
Control flow      : if=6277 while=102 repeat=0 for_num=130 for_gen=517
Syntax sugar      : methods=1762 tables=4667
Fallback goto/lbl : 965 / 739 (removed_dead_lbl=0)
```

No `decompile error`, `_KSTR_ERR`, or `_REG_ERR` markers appeared in the output.

Sample reconstructed Lua (`examples/03_closures_lj20_be.luac` / top-level style):

```lua
local v0, v1 = pcall(getMoonloaderVersion)
if not v0 or v1 < 26 then
    print("...")
    return
elseif not isSampLoaded() then
    return
end
local memory = require("memory")
local windows_message = require("windows.message")
```

## Python CLI (optional)

Requires Python 3.11+. The wrapper picks up binaries from `build/` (or `PATH`), or compiles them with `gcc`/`clang` if the C sources are newer.

```bash
pip install -e ".[dev]"
luajit-decomp input.luac -o output.lua
luajit-decomp input.luac --diag
lua-src-tool obfuscated.lua -o clean.lua
```

## Flags

| `luac_decomp` | `luajit-decomp` | Description |
| --- | --- | --- |
| `-o`, `--output <path>` | `-o`, `--output <path>` | Output `.lua` path (defaults to `<input>.decompiled.lua`) |
| `--raw` | `--raw-strings` | Escape non-ASCII bytes as `\xHH` instead of decoding CP1251/UTF-8 |
| `--dump-unvisited` | `--dump-unvisited` | Append prototypes not reachable from the root chunk |
| `--no-banner` | `--no-banner` | Omit the header, footer, and inline comment lines |
| `-q`, `--quiet` | `-q`, `--quiet` | Suppress stdout summary report |
| — | `--diag` | Run `luac_diag` instead of decompiling |
| `--version` | `--version` | Print tool version and exit |

## Build from source

Requires a C11 compiler (`gcc`, `clang`, or MSVC) and CMake 3.16+.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

With AddressSanitizer and UndefinedBehaviorSanitizer (GCC/Clang):

```bash
cmake -B build-asan -DENABLE_SANITIZERS=ON -DBUILD_TESTING=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

A `Makefile` with `all`, `test`, `asan`, and `clean` targets is also included for POSIX and MinGW.

## Format support

| Format | Support |
| --- | --- |
| LuaJIT 2.0 / 2.1 (`\x1BLJ`) | Decompilation (LE/BE, stripped/unstripped) |
| Lua 5.1 (`\x1BLua\x51`) | Header inspection only |
| Lua 5.x non-5.1 / plain Lua / unknown | Format detection and 64-byte hex dump (`luac_decomp` exits non-zero on unknown/unsupported formats) |

## Notes on internals

- Each prototype is parsed through its own `sizept`-bounded reader and rejected if trailing bytes remain or a child prototype is referenced more than once.
- `ULEB128` and `ULEB128_33` decoders check shift bounds explicitly before shifting, and section counts are checked against remaining bytes before allocation.
- Register liveness uses a stack-allocated 256-bit bitset (`uint64_t[4]`); if iteration hits the cap on a pathological CFG, remaining defs are conservatively materialized as locals.
- If a jump targets inside a conditional block, that block is left as a flat conditional `goto` + outer label instead of wrapping the label in a nested `if` scope.
- `double` literals are checked for `%.15g` roundtrip equality via `strtod` before widening to `%.17g`; `NaN` and infinities emit `(0/0)` and `±math.huge`.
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

## License

[MIT](LICENSE) © 2026 akyloffdev
