#include "common.h"
#include <math.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

static const uint16_t CP1251_HIGH_TABLE[64] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021,
    0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
    0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x0000, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
    0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7,
    0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
    0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7,
    0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457
};

void regset_clear(RegSet *s)
{
    memset(s, 0, sizeof(*s));
}

void regset_set(RegSet *s, uint32_t r)
{
    if (r >= (uint32_t)DECOMP_MAX_REGS) {
        return;
    }
    s->w[r >> 6u] |= ((uint64_t)1u) << (r & 63u);
}

int regset_has(const RegSet *s, uint32_t r)
{
    if (r >= (uint32_t)DECOMP_MAX_REGS) {
        return 0;
    }
    return ((s->w[r >> 6u] >> (r & 63u)) & 1u) != 0u ? 1 : 0;
}

int regset_is_empty(const RegSet *s)
{
    uint32_t i;
    for (i = 0u; i < (uint32_t)DECOMP_REGSET_WORDS; i += 1u) {
        if (s->w[i] != 0u) {
            return 0;
        }
    }
    return 1;
}

void regset_or(RegSet *dst, const RegSet *src)
{
    uint32_t i;
    for (i = 0u; i < (uint32_t)DECOMP_REGSET_WORDS; i += 1u) {
        dst->w[i] |= src->w[i];
    }
}

int regset_or_changed(RegSet *dst, const RegSet *src)
{
    uint32_t i;
    int changed = 0;
    for (i = 0u; i < (uint32_t)DECOMP_REGSET_WORDS; i += 1u) {
        uint64_t next = dst->w[i] | src->w[i];
        if (next != dst->w[i]) {
            dst->w[i] = next;
            changed = 1;
        }
    }
    return changed;
}

void regset_or_andnot(RegSet *dst, const RegSet *a, const RegSet *b)
{
    uint32_t i;
    for (i = 0u; i < (uint32_t)DECOMP_REGSET_WORDS; i += 1u) {
        dst->w[i] |= (a->w[i] & ~b->w[i]);
    }
}

void reader_init(Reader *r, const uint8_t *buf, size_t len)
{
    r->buf = buf;
    r->len = len;
    r->pos = 0u;
    r->err = READER_OK;
}

size_t reader_remaining(const Reader *r)
{
    if (r->pos >= r->len) {
        return 0u;
    }
    return r->len - r->pos;
}

uint8_t r_u8(Reader *r)
{
    uint8_t value;
    if (r->err != READER_OK) {
        return 0u;
    }
    if (reader_remaining(r) < 1u) {
        r->err = READER_ERR_EOF;
        return 0u;
    }
    value = r->buf[r->pos];
    r->pos += 1u;
    return value;
}

const uint8_t *r_bytes(Reader *r, size_t count)
{
    const uint8_t *ptr;
    if (r->err != READER_OK) {
        return NULL;
    }
    if (reader_remaining(r) < count) {
        r->err = READER_ERR_EOF;
        return NULL;
    }
    if (count == 0u) {
        return r->buf;
    }
    ptr = r->buf + r->pos;
    r->pos += count;
    return ptr;
}

uint64_t r_uvar(Reader *r, size_t width, enum LuacEndianKind endian)
{
    uint64_t value = 0u;
    size_t idx;
    if (r->err != READER_OK) {
        return 0u;
    }
    if (width == 0u || width > (size_t)LUAC_UVAR_MAX_BYTES) {
        r->err = READER_ERR_WIDTH;
        return 0u;
    }
    if (endian != LUAC_ENDIAN_LITTLE && endian != LUAC_ENDIAN_BIG) {
        r->err = READER_ERR_WIDTH;
        return 0u;
    }
    if (reader_remaining(r) < width) {
        r->err = READER_ERR_EOF;
        return 0u;
    }
    for (idx = 0u; idx < width; idx += 1u) {
        uint8_t byte_val = r_u8(r);
        if (r->err != READER_OK) {
            return 0u;
        }
        if (endian == LUAC_ENDIAN_BIG) {
            value = (value << 8u) | (uint64_t)byte_val;
        } else {
            value |= ((uint64_t)byte_val) << (idx * 8u);
        }
    }
    return value;
}

uint32_t r_uleb128(Reader *r)
{
    uint32_t value = 0u;
    unsigned shift = 0u;
    if (r->err != READER_OK) {
        return 0u;
    }
    for (;;) {
        uint8_t byte_val = r_u8(r);
        uint32_t payload;
        if (r->err != READER_OK) {
            return 0u;
        }
        if (shift >= 32u || (shift == 28u && byte_val > 0x0Fu)) {
            r->err = READER_ERR_OVERFLOW;
            return 0u;
        }
        payload = (uint32_t)(byte_val & 0x7Fu);
        value |= (payload << shift);
        if ((byte_val & 0x80u) == 0u) {
            break;
        }
        shift += 7u;
    }
    return value;
}

uint32_t r_uleb128_33(Reader *r, int *out_is_double)
{
    uint8_t b0;
    uint32_t value;
    unsigned shift;

    *out_is_double = 0;
    if (r->err != READER_OK) {
        return 0u;
    }
    b0 = r_u8(r);
    if (r->err != READER_OK) {
        return 0u;
    }
    *out_is_double = (b0 & 0x01u) != 0u ? 1 : 0;
    value = (uint32_t)((b0 >> 1u) & 0x3Fu);
    if ((b0 & 0x80u) == 0u) {
        return value;
    }
    shift = 6u;
    for (;;) {
        uint8_t byte_val = r_u8(r);
        uint32_t payload;
        if (r->err != READER_OK) {
            return 0u;
        }
        if (shift >= 32u || (shift == 27u && byte_val > 0x1Fu)) {
            r->err = READER_ERR_OVERFLOW;
            return 0u;
        }
        payload = (uint32_t)(byte_val & 0x7Fu);
        value |= (payload << shift);
        if ((byte_val & 0x80u) == 0u) {
            break;
        }
        shift += 7u;
    }
    return value;
}

const char *reader_err_name(int err)
{
    switch (err) {
        case READER_OK:
            return "OK";
        case READER_ERR_EOF:
            return "ERR_EOF";
        case READER_ERR_OVERFLOW:
            return "ERR_OVERFLOW";
        case READER_ERR_WIDTH:
            return "ERR_WIDTH";
        case READER_ERR_FORMAT:
            return "ERR_FORMAT";
        case READER_ERR_STACK:
            return "ERR_STACK";
        case READER_ERR_NOMEM:
            return "ERR_NOMEM";
        default:
            return "ERR_UNKNOWN";
    }
}

int16_t u16_to_i16(uint16_t raw)
{
    int16_t val = 0;
    memcpy(&val, &raw, sizeof(val));
    return val;
}

int32_t u32_to_i32(uint32_t raw)
{
    int32_t val = 0;
    memcpy(&val, &raw, sizeof(val));
    return val;
}

double u64_to_double(uint64_t raw)
{
    double val = 0.0;
    memcpy(&val, &raw, sizeof(val));
    return val;
}

void file_free(FileBuffer *fb)
{
    if (fb->data != NULL) {
        free(fb->data);
        fb->data = NULL;
    }
    fb->size = 0u;
}

static FILE *open_utf8_file(const char *path, const char *mode)
{
#ifdef _WIN32
    int wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    int mlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, mode, -1, NULL, 0);
    if (wlen > 0 && mlen > 0 && mlen <= 16) {
        wchar_t *wpath = (wchar_t *)malloc((size_t)wlen * sizeof(wchar_t));
        wchar_t wmode[16];
        if (wpath != NULL) {
            if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wpath, wlen) > 0 &&
                MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, mode, -1, wmode, mlen) > 0) {
                FILE *wfp = _wfopen(wpath, wmode);
                free(wpath);
                return wfp;
            }
            free(wpath);
        }
    }
#endif
    return fopen(path, mode);
}

int utf8_argv_init(int *argc, char ***argv, Utf8Argv *out_state)
{
    memset(out_state, 0, sizeof(*out_state));
#ifdef _WIN32
    int wargc = 0;
    LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    char **uargv;
    int i;
    if (wargv == NULL || wargc <= 0) {
        if (wargv != NULL) {
            LocalFree(wargv);
        }
        return 0;
    }
    uargv = (char **)calloc((size_t)wargc + 1u, sizeof(char *));
    if (uargv == NULL) {
        LocalFree(wargv);
        return -1;
    }
    for (i = 0; i < wargc; i += 1) {
        int needed = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, NULL, 0, NULL, NULL);
        if (needed <= 0) {
            out_state->argv = uargv;
            out_state->argc = i;
            utf8_argv_free(out_state);
            LocalFree(wargv);
            return -1;
        }
        uargv[i] = (char *)malloc((size_t)needed);
        if (uargv[i] == NULL || WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, uargv[i], needed, NULL, NULL) <= 0) {
            out_state->argv = uargv;
            out_state->argc = i + 1;
            utf8_argv_free(out_state);
            LocalFree(wargv);
            return -1;
        }
    }
    LocalFree(wargv);
    out_state->argv = uargv;
    out_state->argc = wargc;
    *argc = wargc;
    *argv = uargv;
#else
    (void)argc;
    (void)argv;
#endif
    return 0;
}

void utf8_argv_free(Utf8Argv *state)
{
    int i;
    if (state->argv != NULL) {
        for (i = 0; i < state->argc; i += 1) {
            free(state->argv[i]);
        }
        free(state->argv);
        state->argv = NULL;
    }
    state->argc = 0;
}

int file_read_all(const char *path, FileBuffer *out_fb)
{
    FILE *fp = NULL;
    uint8_t *buf = NULL;
    size_t cap = 0u;
    size_t total = 0u;
    int status = -1;

    out_fb->data = NULL;
    out_fb->size = 0u;
    fp = open_utf8_file(path, "rb");
    if (fp == NULL) {
        perror("Error: cannot open input file");
        goto cleanup;
    }
    cap = (size_t)LUAC_IO_CHUNK_SIZE;
    buf = (uint8_t *)malloc(cap);
    if (buf == NULL) {
        fprintf(stderr, "Error: out of memory allocating read buffer\n");
        goto cleanup;
    }
    for (;;) {
        size_t space = cap - total;
        size_t nread;
        if (space == 0u) {
            size_t new_cap;
            uint8_t *new_buf;
            if (cap >= (size_t)LUAC_MAX_FILE_SIZE) {
                uint8_t probe = 0u;
                if (fread(&probe, 1u, 1u, fp) == 0u && ferror(fp) == 0) {
                    break;
                }
                fprintf(stderr, "Error: input file exceeds max supported size\n");
                goto cleanup;
            }
            new_cap = (cap > (size_t)LUAC_MAX_FILE_SIZE / 2u) ? (size_t)LUAC_MAX_FILE_SIZE : (cap * 2u);
            new_buf = (uint8_t *)realloc(buf, new_cap);
            if (new_buf == NULL) {
                fprintf(stderr, "Error: out of memory growing read buffer\n");
                goto cleanup;
            }
            buf = new_buf;
            cap = new_cap;
            space = cap - total;
        }
        nread = fread(buf + total, 1u, space, fp);
        total += nread;
        if (nread < space) {
            if (ferror(fp) != 0) {
                fprintf(stderr, "Error: failed while reading input file\n");
                goto cleanup;
            }
            break;
        }
    }
    out_fb->data = buf;
    out_fb->size = total;
    buf = NULL;
    status = 0;

cleanup:
    if (buf != NULL) {
        free(buf);
    }
    if (fp != NULL) {
        fclose(fp);
    }
    return status;
}

int write_text_file(const char *path, const char *data, size_t len)
{
    FILE *fp = open_utf8_file(path, "wb");
    size_t written;
    if (fp == NULL) {
        perror("Error: cannot write output file");
        return -1;
    }
    written = fwrite(data, 1u, len, fp);
    if (fclose(fp) != 0 || written != len) {
        fprintf(stderr, "Error: failed while writing output file\n");
        return -1;
    }
    return 0;
}

void sb_init(StrBuf *sb)
{
    sb->cap = 4096u;
    sb->len = 0u;
    sb->err = 0;
    sb->data = (char *)malloc(sb->cap);
    if (sb->data == NULL) {
        sb->cap = 0u;
        sb->err = 1;
        return;
    }
    sb->data[0] = '\0';
}

void sb_free(StrBuf *sb)
{
    if (sb->data != NULL) {
        free(sb->data);
        sb->data = NULL;
    }
    sb->len = 0u;
    sb->cap = 0u;
}

static int sb_reserve(StrBuf *sb, size_t extra)
{
    size_t needed;
    size_t new_cap;
    char *new_data;
    if (sb->err != 0) {
        return 0;
    }
    if (extra > SIZE_MAX - sb->len - 1u) {
        sb->err = 1;
        return 0;
    }
    needed = sb->len + extra + 1u;
    if (needed <= sb->cap) {
        return 1;
    }
    new_cap = sb->cap == 0u ? 4096u : sb->cap;
    while (new_cap < needed) {
        if (new_cap > SIZE_MAX / 2u) {
            sb->err = 1;
            return 0;
        }
        new_cap *= 2u;
    }
    new_data = (char *)realloc(sb->data, new_cap);
    if (new_data == NULL) {
        sb->err = 1;
        return 0;
    }
    sb->data = new_data;
    sb->cap = new_cap;
    return 1;
}

void sb_append_n(StrBuf *sb, const char *s, size_t n)
{
    if (n == 0u || sb_reserve(sb, n) == 0) {
        return;
    }
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

void sb_append_str(StrBuf *sb, const char *s)
{
    sb_append_n(sb, s, strlen(s));
}

void sb_append_char(StrBuf *sb, char ch)
{
    if (sb_reserve(sb, 1u) == 0) {
        return;
    }
    sb->data[sb->len] = ch;
    sb->len += 1u;
    sb->data[sb->len] = '\0';
}

void sb_append_indent(StrBuf *sb, uint32_t indent)
{
    uint32_t i;
    for (i = 0u; i < indent; i += 1u) {
        sb_append_str(sb, "    ");
    }
}

void sb_append_u32(StrBuf *sb, uint32_t val)
{
    char tmp[32];
    int n = snprintf(tmp, sizeof(tmp), "%u", (unsigned)val);
    if (n > 0) {
        sb_append_n(sb, tmp, (size_t)n);
    }
}

void sb_append_i64(StrBuf *sb, int64_t val)
{
    char tmp[40];
    int n = snprintf(tmp, sizeof(tmp), "%lld", (long long)val);
    if (n > 0) {
        sb_append_n(sb, tmp, (size_t)n);
    }
}

void sb_append_hex_u64(StrBuf *sb, uint64_t val)
{
    char tmp[32];
    int n = snprintf(tmp, sizeof(tmp), "0x%llX", (unsigned long long)val);
    if (n > 0) {
        sb_append_n(sb, tmp, (size_t)n);
    }
}

void sb_append_dbl(StrBuf *sb, double val)
{
    char tmp[64];
    char *endp = NULL;
    int n;
    if (isnan(val)) {
        sb_append_str(sb, "(0/0)");
        return;
    }
    if (isinf(val)) {
        sb_append_str(sb, val < 0.0 ? "-math.huge" : "math.huge");
        return;
    }
    n = snprintf(tmp, sizeof(tmp), "%.15g", val);
    if (n > 0 && n < (int)sizeof(tmp)) {
        double roundtrip = strtod(tmp, &endp);
        if (endp == tmp + n && roundtrip == val) {
            sb_append_n(sb, tmp, (size_t)n);
            return;
        }
    }
    n = snprintf(tmp, sizeof(tmp), "%.17g", val);
    if (n > 0 && n < (int)sizeof(tmp)) {
        sb_append_n(sb, tmp, (size_t)n);
    }
}

static uint32_t cp1251_to_unicode(uint8_t ch)
{
    if (ch < 0x80u) {
        return (uint32_t)ch;
    }
    if (ch < 0xC0u) {
        return (uint32_t)CP1251_HIGH_TABLE[ch - 0x80u];
    }
    return 0x0410u + (uint32_t)(ch - 0xC0u);
}

static void sb_append_utf8_cp(StrBuf *sb, uint32_t cp)
{
    char tmp[4];
    if (cp <= 0x7Fu) {
        sb_append_char(sb, (char)cp);
    } else if (cp <= 0x7FFu) {
        tmp[0] = (char)(0xC0u | (cp >> 6u));
        tmp[1] = (char)(0x80u | (cp & 0x3Fu));
        sb_append_n(sb, tmp, 2u);
    } else if (cp <= 0xFFFFu) {
        tmp[0] = (char)(0xE0u | (cp >> 12u));
        tmp[1] = (char)(0x80u | ((cp >> 6u) & 0x3Fu));
        tmp[2] = (char)(0x80u | (cp & 0x3Fu));
        sb_append_n(sb, tmp, 3u);
    }
}

static int is_text_byte(uint8_t ch)
{
    if (ch >= 0x20u && ch != 0x7Fu) {
        return 1;
    }
    if (ch == (uint8_t)'\n' || ch == (uint8_t)'\r' || ch == (uint8_t)'\t') {
        return 1;
    }
    return 0;
}

static int check_valid_utf8(const uint8_t *data, size_t len, int *out_mb)
{
    size_t i = 0u;
    *out_mb = 0;
    while (i < len) {
        uint8_t c = data[i];
        if (c < 0x80u) {
            if (is_text_byte(c) == 0) {
                return 0;
            }
            i += 1u;
        } else if ((c & 0xE0u) == 0xC0u && c >= 0xC2u && i + 1u < len && (data[i + 1u] & 0xC0u) == 0x80u) {
            *out_mb = 1;
            i += 2u;
        } else if ((c & 0xF0u) == 0xE0u && i + 2u < len && (data[i + 1u] & 0xC0u) == 0x80u && (data[i + 2u] & 0xC0u) == 0x80u) {
            if ((c == 0xE0u && data[i + 1u] < 0xA0u) || (c == 0xEDu && data[i + 1u] >= 0xA0u)) {
                return 0;
            }
            *out_mb = 1;
            i += 3u;
        } else if ((c & 0xF8u) == 0xF0u && c <= 0xF4u && i + 3u < len && (data[i + 1u] & 0xC0u) == 0x80u &&
                   (data[i + 2u] & 0xC0u) == 0x80u && (data[i + 3u] & 0xC0u) == 0x80u) {
            if ((c == 0xF0u && data[i + 1u] < 0x90u) || (c == 0xF4u && data[i + 1u] >= 0x90u)) {
                return 0;
            }
            *out_mb = 1;
            i += 4u;
        } else {
            return 0;
        }
    }
    return 1;
}

static int check_valid_cp1251(const uint8_t *data, size_t len)
{
    size_t i;
    for (i = 0u; i < len; i += 1u) {
        uint8_t c = data[i];
        if (is_text_byte(c) == 0 || (c >= 0x80u && cp1251_to_unicode(c) == 0u)) {
            return 0;
        }
    }
    return 1;
}

static int contains_long_close(const uint8_t *data, size_t len, uint32_t eq_count)
{
    size_t needed = (size_t)eq_count + 2u;
    size_t i;
    if (len < needed) {
        return 0;
    }
    for (i = 0u; i <= len - needed; i += 1u) {
        if (data[i] == (uint8_t)']' && data[i + 1u + eq_count] == (uint8_t)']') {
            uint32_t k;
            int all_eq = 1;
            for (k = 0u; k < eq_count; k += 1u) {
                if (data[i + 1u + k] != (uint8_t)'=') {
                    all_eq = 0;
                    break;
                }
            }
            if (all_eq != 0) {
                return 1;
            }
        }
    }
    return 0;
}

void sb_append_lua_str_ex(StrBuf *sb, const uint8_t *data, size_t len, int decode_cp1251)
{
    size_t i;
    int has_nl = 0;
    int has_cr = 0;
    int has_ctrl = 0;
    int has_high = 0;
    int has_mb = 0;
    int is_utf8 = 0;
    int is_cp1251 = 0;

    for (i = 0u; i < len; i += 1u) {
        uint8_t c = data[i];
        if (c == (uint8_t)'\n') {
            has_nl = 1;
        } else if (c == (uint8_t)'\r') {
            has_cr = 1;
        } else if (c == 0u || c == 0x7Fu || (c < 0x20u && c != (uint8_t)'\t')) {
            has_ctrl = 1;
        } else if (c >= 0x80u) {
            has_high = 1;
        }
    }
    if (decode_cp1251 != 0 && has_high != 0) {
        if (check_valid_utf8(data, len, &has_mb) != 0 && has_mb != 0) {
            is_utf8 = 1;
        } else if (check_valid_cp1251(data, len) != 0) {
            is_cp1251 = 1;
        }
    }
    if (len >= 100u && has_nl != 0 && has_cr == 0 && has_ctrl == 0 &&
        (has_high == 0 || is_utf8 != 0 || is_cp1251 != 0)) {
        uint32_t eq_n = 1u;
        uint32_t k;
        while (contains_long_close(data, len, eq_n) != 0 && eq_n < 16u) {
            eq_n += 1u;
        }
        if (eq_n < 16u) {
            sb_append_char(sb, '[');
            for (k = 0u; k < eq_n; k += 1u) {
                sb_append_char(sb, '=');
            }
            sb_append_str(sb, "[\n");
            if (is_cp1251 != 0) {
                for (i = 0u; i < len; i += 1u) {
                    sb_append_utf8_cp(sb, cp1251_to_unicode(data[i]));
                }
            } else {
                sb_append_n(sb, (const char *)data, len);
            }
            sb_append_char(sb, ']');
            for (k = 0u; k < eq_n; k += 1u) {
                sb_append_char(sb, '=');
            }
            sb_append_char(sb, ']');
            return;
        }
    }

    sb_append_char(sb, '"');
    for (i = 0u; i < len; i += 1u) {
        uint8_t ch = data[i];
        if (ch == (uint8_t)'\\') {
            sb_append_str(sb, "\\\\");
        } else if (ch == (uint8_t)'"') {
            sb_append_str(sb, "\\\"");
        } else if (ch == (uint8_t)'\n') {
            sb_append_str(sb, "\\n");
        } else if (ch == (uint8_t)'\r') {
            sb_append_str(sb, "\\r");
        } else if (ch == (uint8_t)'\t') {
            sb_append_str(sb, "\\t");
        } else if (ch >= 0x20u && ch <= 0x7Eu) {
            sb_append_char(sb, (char)ch);
        } else if (is_utf8 != 0 && ch >= 0x80u) {
            sb_append_char(sb, (char)ch);
        } else if (is_cp1251 != 0 && ch >= 0x80u) {
            sb_append_utf8_cp(sb, cp1251_to_unicode(ch));
        } else {
            char hexbuf[8];
            int n = snprintf(hexbuf, sizeof(hexbuf), "\\x%02X", (unsigned)ch);
            if (n > 0) {
                sb_append_n(sb, hexbuf, (size_t)n);
            }
        }
    }
    sb_append_char(sb, '"');
}

void copy_name(char *dst, size_t dst_cap, const char *src)
{
    size_t n;
    if (dst_cap == 0u) {
        return;
    }
    n = strlen(src);
    if (n >= dst_cap) {
        n = dst_cap - 1u;
    }
    if (n > 0u) {
        memcpy(dst, src, n);
    }
    dst[n] = '\0';
}

int is_lua_keyword(const char *s, size_t n)
{
    static const char *const kws[22] = {
        "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if",
        "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"
    };
    size_t i;
    for (i = 0u; i < 22u; i += 1u) {
        if (strlen(kws[i]) == n && memcmp(kws[i], s, n) == 0) {
            return 1;
        }
    }
    return 0;
}

int is_valid_lua_ident(const uint8_t *s, size_t n)
{
    size_t i;
    if (n == 0u || n > 63u) {
        return 0;
    }
    if (!((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z') || s[0] == '_')) {
        return 0;
    }
    for (i = 1u; i < n; i += 1u) {
        uint8_t c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) {
            return 0;
        }
    }
    return is_lua_keyword((const char *)s, n) == 0 ? 1 : 0;
}

void print_escaped_ascii(const uint8_t *data, size_t len, size_t max_chars)
{
    size_t show = len < max_chars ? len : max_chars;
    size_t i;
    printf("\"");
    for (i = 0u; i < show; i += 1u) {
        uint8_t ch = data[i];
        if (ch >= 0x20u && ch <= 0x7Eu) {
            printf("%c", (int)ch);
        } else {
            printf("\\x%02X", (unsigned)ch);
        }
    }
    printf("\"");
    if (len > show) {
        printf(" (+%zu bytes)", len - show);
    }
}

void print_hex_dump(const uint8_t *data, size_t total_len, size_t start_offset, size_t max_bytes)
{
    size_t avail = start_offset < total_len ? (total_len - start_offset) : 0u;
    size_t dump_len = avail < max_bytes ? avail : max_bytes;
    size_t row;
    if (dump_len == 0u) {
        printf("(no bytes)\n");
        return;
    }
    for (row = 0u; row < dump_len; row += (size_t)LUAC_HEX_ROW_WIDTH) {
        size_t col;
        printf("%08zX: ", start_offset + row);
        for (col = 0u; col < (size_t)LUAC_HEX_ROW_WIDTH; col += 1u) {
            if (row + col < dump_len) {
                printf("%02X ", (unsigned)data[start_offset + row + col]);
            } else {
                printf("   ");
            }
            if (col == (size_t)(LUAC_HEX_ROW_WIDTH / 2 - 1)) {
                printf(" ");
            }
        }
        printf(" | ");
        for (col = 0u; col < (size_t)LUAC_HEX_ROW_WIDTH; col += 1u) {
            if (row + col < dump_len) {
                uint8_t ch = data[start_offset + row + col];
                printf("%c", (ch >= 0x20u && ch <= 0x7Eu) ? (int)ch : '.');
            } else {
                printf(" ");
            }
        }
        printf(" |\n");
    }
}
