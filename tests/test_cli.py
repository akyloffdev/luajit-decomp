import struct
import subprocess
from pathlib import Path

from luajit_decomp import cli, lua_src


def _uleb128(value: int) -> bytes:
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        if value:
            byte |= 0x80
        out.append(byte)
        if not value:
            return bytes(out)


def _ins_ad(op: int, a: int, d: int) -> int:
    return op | (a << 8) | (d << 16)


def _ins_abc(op: int, a: int, b: int, c: int) -> int:
    return op | (a << 8) | (c << 16) | (b << 24)


def _ins_aj(op: int, a: int, offset: int) -> int:
    return _ins_ad(op, a, offset + 0x8000)


def _pack_proto(
    bc: list[int],
    *,
    flags: int = 0,
    numparams: int = 0,
    framesize: int = 4,
    uvs: tuple[int, ...] = (),
    kgc_strings: tuple[str | bytes, ...] = (),
    child_count: int = 0,
    knums: tuple[int | float, ...] = (),
    big_endian: bool = False,
    stripped: bool = True,
) -> bytes:
    endian = ">I" if big_endian else "<I"
    u16 = ">H" if big_endian else "<H"
    body = bytearray()
    body.extend((flags, numparams, framesize, len(uvs)))
    body.extend(_uleb128(child_count + len(kgc_strings)))
    body.extend(_uleb128(len(knums)))
    body.extend(_uleb128(len(bc)))
    if not stripped:
        body.append(0)
    for ins in bc:
        body.extend(struct.pack(endian, ins))
    for uv in uvs:
        body.extend(struct.pack(u16, uv))
    for _ in range(child_count):
        body.append(0)
    for item in kgc_strings:
        raw = item.encode("utf-8") if isinstance(item, str) else item
        body.extend(_uleb128(5 + len(raw)))
        body.extend(raw)
    for num in knums:
        if isinstance(num, int):
            val = (num & 0xFFFFFFFF) << 1
            body.extend(_uleb128(val))
        else:
            bits = struct.unpack("<Q", struct.pack("<d", num))[0]
            lo = ((bits & 0xFFFFFFFF) << 1) | 1
            hi = bits >> 32
            body.extend(_uleb128(lo))
            body.extend(_uleb128(hi))
    return _uleb128(len(body)) + bytes(body)


def _build_luajit(protos: list[bytes], *, version: int = 2, big_endian: bool = False, stripped: bool = True) -> bytes:
    flags = (0x01 if big_endian else 0) | (0x02 if stripped else 0)
    out = bytearray(b"\x1bLJ")
    out.append(version)
    out.extend(_uleb128(flags))
    if not stripped:
        name = b"@test.lua"
        out.extend(_uleb128(len(name)))
        out.extend(name)
    for proto in protos:
        out.extend(proto)
    out.append(0)
    return bytes(out)


def test_cli_decompiles_luajit21_with_unicode_path(tmp_path: Path) -> None:
    hello = "\u041f\u0440\u0438\u0432\u0435\u0442"
    cp1251_hello = hello.encode("cp1251")
    bc = [
        _ins_ad(54, 0, 1),
        _ins_ad(39, 1, 0),
        _ins_ad(42, 2, 0),
        _ins_ad(42, 3, 1),
        _ins_ad(42, 4, 2),
        _ins_abc(66, 0, 1, 5),
        _ins_ad(75, 0, 1),
    ]
    payload = _build_luajit(
        [_pack_proto(bc, framesize=5, kgc_strings=("print", cp1251_hello), knums=(3.5, float("inf"), float("nan")))]
    )
    in_path = tmp_path / "\u0442\u0435\u0441\u0442_\u0441\u043a\u0440\u0438\u043f\u0442.luac"
    out_path = tmp_path / "\u0432\u044b\u0432\u043e\u0434_\u0441\u043a\u0440\u0438\u043f\u0442.lua"
    in_path.write_bytes(payload)

    rc = cli.main([str(in_path), "-o", str(out_path), "-q"])
    assert rc == 0
    text = out_path.read_text(encoding="utf-8")
    assert f'print("{hello}", 3.5, math.huge, (0/0))' in text

    raw_out = tmp_path / "raw.lua"
    assert cli.main([str(in_path), "-o", str(raw_out), "--raw-strings", "-q"]) == 0
    assert r"\xCF\xF0\xE8\xE2\xE5\xF2" in raw_out.read_text(encoding="utf-8")


def test_cli_handles_big_endian_and_unvisited_proto(tmp_path: Path) -> None:
    child_bc = [_ins_ad(75, 0, 1)]
    child_proto = _pack_proto(child_bc, big_endian=True, stripped=False)
    root_bc = [_ins_aj(88, 0, 1), _ins_ad(51, 0, 0), _ins_ad(75, 0, 1)]
    root_proto = _pack_proto(root_bc, flags=1, child_count=1, big_endian=True, stripped=False)
    payload = _build_luajit([child_proto, root_proto], big_endian=True, stripped=False)
    in_path = tmp_path / "be.luac"
    out_path = tmp_path / "be.lua"
    in_path.write_bytes(payload)

    rc = cli.main([str(in_path), "-o", str(out_path), "--dump-unvisited", "-q"])
    assert rc == 0
    text = out_path.read_text(encoding="utf-8")
    assert "-- Decompiled from LuaJIT 2.1 bytecode" in text
    assert "local _unvisited_p0 = function()" in text


def test_cli_diag_and_lua51_and_version(tmp_path: Path, capfd) -> None:
    bc = [_ins_ad(75, 0, 1)]
    lj_path = tmp_path / "ok.luac"
    lj_path.write_bytes(_build_luajit([_pack_proto(bc)]))
    assert cli.main([str(lj_path), "--diag"]) == 0
    assert "Stream status     : OK" in capfd.readouterr().out

    lua51_path = tmp_path / "lua51.luac"
    lua51_path.write_bytes(b"\x1bLua\x51\x00\x01\x04\x04\x04\x08\x00")
    assert cli.main([str(lua51_path), "--diag"]) == 0
    assert "Standard Lua 5.1" in capfd.readouterr().out

    exe_path, rc = cli.resolve_binary("luac_decomp", "main.c")
    assert rc == 0 and exe_path is not None
    ver = subprocess.run([str(exe_path), "--version"], capture_output=True, text=True)
    assert ver.returncode == 0 and "luac_decomp 0.1.0" in ver.stdout


def test_cli_rejects_corrupted_luac_cleanly(tmp_path: Path) -> None:
    bad = tmp_path / "bad.luac"
    bad.write_bytes(b"\x1bLJ\x02\x02\x10\x01\x02")
    assert cli.main([str(bad), "-q"]) == 1
    assert cli.main([str(tmp_path / "missing.luac")]) == 1


def test_lua_src_pretty_printer_and_unicode_escape(tmp_path: Path, capsys) -> None:
    assert lua_src.escape_ascii("\u041f\U0001f680") == r'"\u041F\U0001F680"'
    src = tmp_path / "obf.lua"
    out = tmp_path / "clean.lua"
    src.write_bytes(b"\xef\xbb\xbf" + b'local x=1;if x==1 then loadstring("hi") end')

    rc = lua_src.main([str(src), "-o", str(out)])
    assert rc == 0
    report = capsys.readouterr().out
    assert "loadstring" in report
    pretty = out.read_text(encoding="utf-8")
    assert pretty == 'local x = 1;\nif x == 1 then\n    loadstring("hi")\nend\n'


def test_examples_showcase_all_complexity_levels(tmp_path: Path) -> None:
    examples_dir = Path(__file__).resolve().parents[1] / "examples"
    cases = [
        (
            "01_basic_control.luac",
            False,
            ["if a0 > 0 and a0 < 10 then", "elseif a0 == 0 then", "for v5 = v2, v3, v4 do", "print(v1, v5)"],
        ),
        ("02_loops_and_tables.luac", False, ["a0:send(", "for v5, v6 in pairs(", "repeat", "until "]),
        (
            "03_closures_lj20_be.luac",
            False,
            [
                "-- Decompiled from LuaJIT 2.0 bytecode",
                'local net_client = require("net.client")',
                "0xDEADBEEFCAFEBABELL",
                "-math.huge",
                "(0/0)",
                "return net_client",
            ],
        ),
        (
            "04_obfuscated_anti_decomp.luac",
            True,
            ["local v1 = a0 == 1", "local v2", "[=[", "goto L_16", "::L_16::", "local _unvisited_p0 = function()"],
        ),
    ]
    for filename, dump_unvisited, expected_snippets in cases:
        in_path = examples_dir / filename
        out_path = tmp_path / f"{filename}.lua"
        args = [str(in_path), "-o", str(out_path), "-q"]
        if dump_unvisited:
            args.append("--dump-unvisited")
        assert cli.main(args) == 0
        out_text = out_path.read_text(encoding="utf-8")
        for snippet in expected_snippets:
            assert snippet in out_text, f"{filename} missing {snippet!r}\n{out_text}"
