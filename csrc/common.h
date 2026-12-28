#ifndef LUAC_COMMON_H
#define LUAC_COMMON_H

#if defined(__MINGW32__) || defined(__MINGW64__)
#ifndef __USE_MINGW_ANSI_STDIO
#define __USE_MINGW_ANSI_STDIO 1
#endif
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum ReaderStatus {
    READER_OK = 0,
    READER_ERR_EOF = 1,
    READER_ERR_OVERFLOW = 2,
    READER_ERR_WIDTH = 3,
    READER_ERR_FORMAT = 4,
    READER_ERR_STACK = 5,
    READER_ERR_NOMEM = 6
};

enum LuacEndianKind {
    LUAC_ENDIAN_UNKNOWN = 0,
    LUAC_ENDIAN_LITTLE = 1,
    LUAC_ENDIAN_BIG = 2
};

enum CommonConst {
    LUAC_IO_CHUNK_SIZE = 65536,
    LUAC_MAX_FILE_SIZE = 268435456,
    LUAC_UVAR_MAX_BYTES = 8,
    LUAC_HEX_DUMP_MAX = 64,
    LUAC_HEX_ROW_WIDTH = 16,
    LUAC_STR_ESCAPE_LIMIT = 120,
    LUAC_NAME_MAX = 48,
    DECOMP_MAX_REGS = 256,
    DECOMP_REGSET_WORDS = 4,
    DECOMP_MAX_PROTO_DEPTH = 128
};

#define DECOMP_NONE_ID ((uint32_t)0xFFFFFFFFu)

typedef struct RegSet {
    uint64_t w[DECOMP_REGSET_WORDS];
} RegSet;

typedef struct Reader {
    const uint8_t *buf;
    size_t len;
    size_t pos;
    int err;
} Reader;

typedef struct FileBuffer {
    uint8_t *data;
    size_t size;
} FileBuffer;

typedef struct StrBuf {
    char *data;
    size_t len;
    size_t cap;
    int err;
} StrBuf;

typedef struct Utf8Argv {
    char **argv;
    int argc;
} Utf8Argv;

void regset_clear(RegSet *s);
void regset_set(RegSet *s, uint32_t r);
int regset_has(const RegSet *s, uint32_t r);
int regset_is_empty(const RegSet *s);
void regset_or(RegSet *dst, const RegSet *src);
int regset_or_changed(RegSet *dst, const RegSet *src);
void regset_or_andnot(RegSet *dst, const RegSet *a, const RegSet *b);

void reader_init(Reader *r, const uint8_t *buf, size_t len);
size_t reader_remaining(const Reader *r);
uint8_t r_u8(Reader *r);
const uint8_t *r_bytes(Reader *r, size_t count);
uint64_t r_uvar(Reader *r, size_t width, enum LuacEndianKind endian);
uint32_t r_uleb128(Reader *r);
uint32_t r_uleb128_33(Reader *r, int *out_is_double);
const char *reader_err_name(int err);

int16_t u16_to_i16(uint16_t raw);
int32_t u32_to_i32(uint32_t raw);
double u64_to_double(uint64_t raw);

int utf8_argv_init(int *argc, char ***argv, Utf8Argv *out_state);
void utf8_argv_free(Utf8Argv *state);

int file_read_all(const char *path, FileBuffer *out_fb);
void file_free(FileBuffer *fb);
int write_text_file(const char *path, const char *data, size_t len);

void sb_init(StrBuf *sb);
void sb_free(StrBuf *sb);
void sb_append_n(StrBuf *sb, const char *s, size_t n);
void sb_append_str(StrBuf *sb, const char *s);
void sb_append_char(StrBuf *sb, char ch);
void sb_append_indent(StrBuf *sb, uint32_t indent);
void sb_append_u32(StrBuf *sb, uint32_t val);
void sb_append_i64(StrBuf *sb, int64_t val);
void sb_append_hex_u64(StrBuf *sb, uint64_t val);
void sb_append_dbl(StrBuf *sb, double val);
void sb_append_lua_str_ex(StrBuf *sb, const uint8_t *data, size_t len, int decode_cp1251);

void copy_name(char *dst, size_t dst_cap, const char *src);
int is_lua_keyword(const char *s, size_t n);
int is_valid_lua_ident(const uint8_t *s, size_t n);

void print_escaped_ascii(const uint8_t *data, size_t len, size_t max_chars);
void print_hex_dump(const uint8_t *data, size_t total_len, size_t start_offset, size_t max_bytes);

#endif
