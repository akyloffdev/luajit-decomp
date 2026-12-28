# luajit-decomp

Modular LuaJIT 2.0 / 2.1 bytecode decompiler written in C11 with a Python CLI and Lua source pretty-printer.

## Features

- **LuaJIT 2.0 & 2.1 parser:** little- and big-endian streams, stripped and unstripped chunks, LuaJIT 2.0-to-2.1 opcode normalization, bounded per-prototype `sizept` reader.
- **Control-flow & liveness analysis:** basic-block CFG construction, BFS reachability (skips dead anti-decompiler blocks), iterative register liveness, loop detection (`for` numeric, `for` generic, `repeat`, `while`), and fallback `goto`/`::L_pc::` emission.
- **IR & Lua emission:** expression recovery, boolean assignment folding, block local hoisting, `require(...)` variable naming, method-call sugar (`obj:method()`), CP1251/UTF-8 string decoding, and Unicode path support on Windows.
- **Python tooling:** cross-platform `luajit-decomp` CLI (auto-builds with `gcc`/`clang` if needed, or uses `CMake`-built binaries) and `lua-src-tool` static pretty-printer/marker inspector.

## Layout

```text
csrc/                  C11 core (parser, CFG, IR, emitter, main, diag_main)
src/luajit_decomp/     Python CLI wrappers (cli.py, lua_src.py)
tests/                 C unit tests (test_c_unit.c) and Python E2E tests (test_cli.py)
CMakeLists.txt         Cross-platform C11 build + CTest
Makefile               POSIX/MinGW build, test, and ASan/UBSan targets
pyproject.toml         Python packaging and dev tooling config
```

## Build & Usage

### CMake (Linux, macOS, Windows)

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

With ASan + UBSan on GCC/Clang:

```bash
cmake -B build-asan -DENABLE_SANITIZERS=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

### Python CLI

```bash
pip install -e ".[dev]"
luajit-decomp input.luac -o output.lua
luajit-decomp input.luac --diag
lua-src-tool script.lua -o script.pretty.lua
```

## Supported Formats

| Format | Support |
| --- | --- |
| LuaJIT 2.0 / 2.1 (`\x1BLJ`) | Full decompilation (LE/BE, stripped/unstripped) |
| Standard Lua 5.1 (`\x1BLua\x51`) | Header diagnostic only |
| Lua 5.x non-5.1 / encrypted | Format detection + hex dump |

## Limitations

- `while` loops currently lower as `while true do` with a guarded `break` rather than hoisting the condition into the loop header.
- Unstripped debug info (`sizedbg`) is skipped during parsing; parameters and locals are named `a0..aN` / `v0..vN` (plus `require(...)` aliases).
- LuaJIT `FR2` (GC64) frame layout differences are not specially modeled beyond standard opcode decoding.

## Testing

```bash
pytest -q
ruff check .
```
