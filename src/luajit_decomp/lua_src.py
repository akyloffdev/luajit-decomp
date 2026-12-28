import argparse
import sys
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

KEYWORDS = frozenset(
    {
        "and",
        "break",
        "do",
        "else",
        "elseif",
        "end",
        "false",
        "for",
        "function",
        "goto",
        "if",
        "in",
        "local",
        "nil",
        "not",
        "or",
        "repeat",
        "return",
        "then",
        "true",
        "until",
        "while",
    }
)

MULTI_OPS = ("...", "..", "==", "~=", "<=", ">=", "::", "<<", ">>", "//")
MAX_INPUT_BYTES = 16 * 1024 * 1024

INTERESTING_MARKERS = (
    "bit32",
    "bit",
    "bxor",
    "band",
    "bor",
    "rshift",
    "lshift",
    "loadstring",
    "load",
    "getfenv",
    "setfenv",
    "string.char",
    "string.byte",
    "string.gsub",
    "string.sub",
    "string.rep",
    "getmetatable",
    "setmetatable",
    "rawget",
    "rawset",
    "pcall",
    "xpcall",
    "coroutine",
    "debug",
    "table.concat",
    "ffi",
    "io.open",
)


@dataclass(frozen=True)
class Token:
    kind: str
    value: str
    offset: int


def escape_ascii(text: str, max_len: int = 80) -> str:
    slice_text = text[:max_len]
    out: list[str] = []
    for ch in slice_text:
        code = ord(ch)
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        elif 0x20 <= code <= 0x7E:
            out.append(ch)
        elif code <= 0xFF:
            out.append(f"\\x{code:02X}")
        elif code <= 0xFFFF:
            out.append(f"\\u{code:04X}")
        else:
            out.append(f"\\U{code:08X}")
    suffix = f" (+{len(text) - max_len} chars)" if len(text) > max_len else ""
    return f'"{"".join(out)}"{suffix}'


def match_long_bracket(text: str, pos: int) -> tuple[int, int] | None:
    length = len(text)
    if pos >= length or text[pos] != "[":
        return None
    idx = pos + 1
    while idx < length and text[idx] == "=":
        idx += 1
    if idx < length and text[idx] == "[":
        return idx - pos - 1, idx + 1
    return None


def find_long_close(text: str, start: int, eq_count: int) -> int:
    closer = "]" + ("=" * eq_count) + "]"
    found = text.find(closer, start)
    return len(text) if found == -1 else found + len(closer)


def scan_quoted_string(text: str, pos: int) -> int:
    quote = text[pos]
    idx = pos + 1
    length = len(text)
    while idx < length:
        ch = text[idx]
        if ch == "\\":
            idx += 2
            continue
        if ch == quote:
            return idx + 1
        idx += 1
    return length


def scan_number(text: str, pos: int) -> int:
    length = len(text)
    idx = pos
    if text[idx : idx + 2].lower() == "0x":
        idx += 2
        while idx < length and (text[idx].isalnum() or text[idx] in "._"):
            if text[idx] == "." and idx + 1 < length and text[idx + 1] == ".":
                break
            if text[idx] in "pP" and idx + 1 < length and text[idx + 1] in "+-":
                idx += 2
                continue
            idx += 1
        return idx
    while idx < length and (text[idx].isdigit() or text[idx] in "._"):
        if text[idx] == "." and idx + 1 < length and text[idx + 1] == ".":
            break
        idx += 1
    if idx < length and text[idx] in "eE":
        idx += 1
        if idx < length and text[idx] in "+-":
            idx += 1
        while idx < length and text[idx].isdigit():
            idx += 1
    return idx


def tokenize_lua(text: str) -> list[Token]:
    tokens: list[Token] = []
    pos = 0
    length = len(text)

    while pos < length:
        ch = text[pos]
        if ch.isspace():
            pos += 1
            continue
        if ch == "-" and pos + 1 < length and text[pos + 1] == "-":
            lb = match_long_bracket(text, pos + 2)
            if lb is not None:
                end = find_long_close(text, lb[1], lb[0])
                tokens.append(Token("COMMENT", text[pos:end], pos))
                pos = end
            else:
                nl = text.find("\n", pos + 2)
                end = length if nl == -1 else nl
                tokens.append(Token("COMMENT", text[pos:end], pos))
                pos = end
            continue
        if ch == "[":
            lb = match_long_bracket(text, pos)
            if lb is not None:
                end = find_long_close(text, lb[1], lb[0])
                tokens.append(Token("LSTRING", text[pos:end], pos))
                pos = end
                continue
        if ch in ('"', "'"):
            end = scan_quoted_string(text, pos)
            tokens.append(Token("STRING", text[pos:end], pos))
            pos = end
            continue
        if ch.isdigit() or (ch == "." and pos + 1 < length and text[pos + 1].isdigit()):
            end = scan_number(text, pos)
            tokens.append(Token("NUMBER", text[pos:end], pos))
            pos = end
            continue
        if ch.isalpha() or ch == "_":
            idx = pos + 1
            while idx < length and (text[idx].isalnum() or text[idx] == "_"):
                idx += 1
            word = text[pos:idx]
            tokens.append(Token("KEYWORD" if word in KEYWORDS else "IDENT", word, pos))
            pos = idx
            continue
        matched_op = next((op for op in MULTI_OPS if text.startswith(op, pos)), None)
        if matched_op is not None:
            tokens.append(Token("OP", matched_op, pos))
            pos += len(matched_op)
            continue
        tokens.append(Token("OP", ch, pos))
        pos += 1

    return tokens


def needs_space(prev: Token, curr: Token) -> bool:
    if prev.value in ("(", "[", "{", ".", ":", "#") or curr.value in (")", "]", "}", ",", ";", ".", ":"):
        return False
    if prev.value == "," or curr.value in ("(", "["):
        return prev.kind == "KEYWORD"
    if prev.kind in ("KEYWORD", "IDENT", "NUMBER") and curr.kind in ("KEYWORD", "IDENT", "NUMBER"):
        return True
    if prev.value == ")" and curr.kind in ("KEYWORD", "IDENT", "NUMBER"):
        return True
    if prev.value in ("=", "==", "~=", "<", ">", "<=", ">=", "+", "-", "*", "/", "%", "^", "..", "and", "or"):
        return True
    return curr.value in ("=", "==", "~=", "<", ">", "<=", ">=", "+", "-", "*", "/", "%", "^", "..")


def pretty_print_lua(tokens: list[Token]) -> str:
    lines: list[str] = []
    cur: list[str] = []
    indent = 0
    header_stack: list[str] = []
    prev: Token | None = None
    no_space_stmt_starts = {
        "local",
        "return",
        "function",
        "if",
        "elseif",
        "else",
        "for",
        "while",
        "repeat",
        "do",
        "until",
        "end",
        "goto",
    }

    def flush() -> None:
        if cur:
            lines.append(("    " * indent) + "".join(cur))
            cur.clear()

    for tok in tokens:
        if tok.kind == "COMMENT":
            flush()
            lines.append(("    " * indent) + tok.value)
            prev = None
            continue

        val = tok.value
        if tok.kind == "KEYWORD":
            if val in ("end", "until"):
                flush()
                indent = max(0, indent - 1)
                cur.append(val)
                if val == "end":
                    flush()
                    prev = None
                    continue
                prev = tok
                continue
            if val == "else":
                flush()
                indent = max(0, indent - 1)
                cur.append("else")
                flush()
                indent += 1
                prev = None
                continue
            if val == "elseif":
                flush()
                indent = max(0, indent - 1)
                cur.append("elseif")
                header_stack.append("if")
                prev = tok
                continue
            if val in ("if", "for", "while"):
                if prev is not None and prev.value not in ("=", "(", "{", ",", "return", "and", "or", "not"):
                    flush()
                header_stack.append(val)
                cur.append(val)
                prev = tok
                continue
            if val == "then":
                cur.append(" then")
                flush()
                if header_stack and header_stack[-1] == "if":
                    header_stack.pop()
                indent += 1
                prev = None
                continue
            if val == "do":
                cur.append(" do" if cur else "do")
                flush()
                if header_stack and header_stack[-1] in ("for", "while"):
                    header_stack.pop()
                indent += 1
                prev = None
                continue
            if val == "repeat":
                flush()
                cur.append("repeat")
                flush()
                indent += 1
                prev = None
                continue
            if val == "function":
                if cur and prev is not None and prev.value in (")", "end", "]", "}"):
                    flush()
                elif prev is not None and needs_space(prev, tok):
                    cur.append(" ")
                cur.append("function")
                indent += 1
                prev = tok
                continue
            if val in ("local", "return", "break", "goto"):
                if cur and prev is not None and prev.value != ";":
                    flush()
                cur.append(val)
                prev = tok
                continue

        if val == ";":
            cur.append(";")
            flush()
            prev = None
            continue

        if prev is not None and needs_space(prev, tok):
            cur.append(" ")
        elif (
            prev is not None
            and prev.value in no_space_stmt_starts
            and tok.kind in ("IDENT", "STRING", "LSTRING", "NUMBER", "KEYWORD")
            and (prev.value != "function" or tok.value != "(")
        ):
            cur.append(" ")
        cur.append(val)
        prev = tok

    flush()
    return "\n".join(lines) + "\n"


def detect_markers(tokens: list[Token]) -> dict[str, int]:
    joined: list[str] = []
    for idx, tok in enumerate(tokens):
        if tok.kind in ("IDENT", "KEYWORD"):
            joined.append(tok.value)
        if idx + 2 < len(tokens) and tokens[idx + 1].value == ".":
            joined.append(f"{tok.value}.{tokens[idx + 2].value}")
    freq = Counter(joined)
    return {marker: freq[marker] for marker in INTERESTING_MARKERS if freq[marker] > 0}


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="lua-src-tool", description="Pretty-print and inspect Lua source files.")
    parser.add_argument("input", type=Path, help="Input .lua source file")
    parser.add_argument("-o", "--output", type=Path, default=None, help="Output .pretty.lua path")
    parser.add_argument("-q", "--quiet", action="store_true", help="Suppress stdout report")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    if not args.input.is_file():
        print(f"Error: file not found: {args.input}", file=sys.stderr)
        return 1

    file_size = args.input.stat().st_size
    if file_size > MAX_INPUT_BYTES:
        print(f"Error: input file exceeds max size ({file_size} > {MAX_INPUT_BYTES} bytes)", file=sys.stderr)
        return 1
    raw = args.input.read_bytes()
    has_bom = raw.startswith(b"\xef\xbb\xbf")
    if has_bom:
        raw = raw[3:]
    text = raw.decode("utf-8", errors="replace")

    raw_lines = text.splitlines()
    max_line_len = max((len(line) for line in raw_lines), default=0)
    tokens = tokenize_lua(text)
    pretty = pretty_print_lua(tokens)
    out_path = args.output if args.output is not None else args.input.with_suffix(".pretty.lua")
    out_path.write_text(pretty, encoding="utf-8", newline="\n")

    if args.quiet:
        return 0

    str_tokens = sorted(
        (t for t in tokens if t.kind in ("STRING", "LSTRING")), key=lambda t: len(t.value), reverse=True
    )
    ident_freq = Counter(t.value for t in tokens if t.kind == "IDENT")
    markers = detect_markers(tokens)
    pretty_lines = pretty.splitlines()

    print("=== LUA SOURCE STATIC ANALYSIS REPORT ===")
    print(f"Input file        : {args.input} ({len(raw)} bytes, bom={'yes' if has_bom else 'no'})")
    print(f"Original lines    : {len(raw_lines)} (max_line_len={max_line_len})")
    print(f"Pretty output     : {out_path} ({len(pretty_lines)} lines)")
    print(f"Total tokens      : {len(tokens)} (strings={len(str_tokens)}, idents={len(ident_freq)})")

    print("\n[Obfuscation / API Markers]")
    if markers:
        for name, cnt in sorted(markers.items(), key=lambda kv: kv[1], reverse=True):
            print(f"  {name:<18}: {cnt}")
    else:
        print("  (none detected)")

    print("\n[Top 10 Longest String Literals]")
    for tok in str_tokens[:10]:
        print(f"  offset=0x{tok.offset:06X} len={len(tok.value):<7} {tok.kind:<7} {escape_ascii(tok.value, 72)}")

    print("\n[Top 15 Identifiers]")
    for name, cnt in ident_freq.most_common(15):
        print(f"  {name:<20}: {cnt}")

    print("\n[Pretty Output Head (first 40 lines)]")
    for idx, line in enumerate(pretty_lines[:40], 1):
        print(f"  {idx:4d} | {escape_ascii(line, 115)[1:-1]}")

    return 0


def entrypoint() -> None:
    raise SystemExit(main())


if __name__ == "__main__":
    entrypoint()
