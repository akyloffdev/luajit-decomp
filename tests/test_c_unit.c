#include "lj_emit.h"
#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); abort(); } } while (0)

static size_t write_uleb(uint8_t *dst, uint32_t v)
{
    size_t n = 0u;
    do {
        uint8_t b = (uint8_t)(v & 0x7Fu);
        v >>= 7u;
        if (v != 0u) {
            b |= 0x80u;
        }
        dst[n++] = b;
    } while (v != 0u);
    return n;
}

static size_t append_proto_raw(uint8_t *dst, uint8_t flags, uint8_t numparams, uint8_t framesize,
                               const uint16_t *uvs, uint8_t sizeuv,
                               const uint32_t *bc, uint32_t sizebc,
                               const char *str_const, int child_count)
{
    uint8_t body[1024];
    size_t p = 0u;
    uint32_t i;
    size_t kgc_cnt = (str_const != NULL ? 1u : 0u) + (size_t)child_count;

    body[p++] = flags;
    body[p++] = numparams;
    body[p++] = framesize;
    body[p++] = sizeuv;
    p += write_uleb(body + p, (uint32_t)kgc_cnt);
    p += write_uleb(body + p, 0u);
    p += write_uleb(body + p, sizebc);

    for (i = 0u; i < sizebc; i += 1u) {
        uint32_t ins = bc[i];
        body[p++] = (uint8_t)(ins & 0xFFu);
        body[p++] = (uint8_t)((ins >> 8u) & 0xFFu);
        body[p++] = (uint8_t)((ins >> 16u) & 0xFFu);
        body[p++] = (uint8_t)((ins >> 24u) & 0xFFu);
    }
    for (i = 0u; i < (uint32_t)sizeuv; i += 1u) {
        body[p++] = (uint8_t)(uvs[i] & 0xFFu);
        body[p++] = (uint8_t)((uvs[i] >> 8u) & 0xFFu);
    }
    for (i = 0u; i < (uint32_t)child_count; i += 1u) {
        body[p++] = 0u;
    }
    if (str_const != NULL) {
        size_t slen = strlen(str_const);
        p += write_uleb(body + p, (uint32_t)(5u + slen));
        memcpy(body + p, str_const, slen);
        p += slen;
    }

    size_t hdr_n = write_uleb(dst, (uint32_t)p);
    memcpy(dst + hdr_n, body, p);
    return hdr_n + p;
}

static uint32_t ins_ad(uint8_t op, uint8_t a, uint16_t d)
{
    return (uint32_t)op | ((uint32_t)a << 8u) | ((uint32_t)d << 16u);
}

static uint32_t ins_aj(uint8_t op, uint8_t a, int32_t j)
{
    return ins_ad(op, a, (uint16_t)(j + (int32_t)LJ_BC_BIAS_J));
}

static uint32_t ins_abc(uint8_t op, uint8_t a, uint8_t b, uint8_t c)
{
    return (uint32_t)op | ((uint32_t)a << 8u) | ((uint32_t)c << 16u) | ((uint32_t)b << 24u);
}

static void test_readers(void)
{
    const uint8_t uleb_buf[] = { 0x00u, 0x7Fu, 0x80u, 0x01u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x0Fu };
    Reader r;
    reader_init(&r, uleb_buf, sizeof(uleb_buf));
    CHECK(r_uleb128(&r) == 0u);
    CHECK(r_uleb128(&r) == 127u);
    CHECK(r_uleb128(&r) == 128u);
    CHECK(r_uleb128(&r) == 0xFFFFFFFFu);
    CHECK(r.err == READER_OK);
    CHECK(r_uleb128(&r) == 0u && r.err == READER_ERR_EOF);

    const uint8_t ovf_buf[] = { 0x80u, 0x80u, 0x80u, 0x80u, 0x10u };
    reader_init(&r, ovf_buf, sizeof(ovf_buf));
    (void)r_uleb128(&r);
    CHECK(r.err == READER_ERR_OVERFLOW);

    const uint8_t u33_buf[] = { 0x04u, 0x81u, 0x01u };
    int is_dbl = 0;
    reader_init(&r, u33_buf, sizeof(u33_buf));
    CHECK(r_uleb128_33(&r, &is_dbl) == 2u && is_dbl == 0);
    CHECK(r_uleb128_33(&r, &is_dbl) == 64u && is_dbl == 1);
    CHECK(r.err == READER_OK);
}

static void test_dbl_and_ident(void)
{
    StrBuf sb;
    sb_init(&sb);
    sb_append_dbl(&sb, 0.0);
    sb_append_char(&sb, ',');
    sb_append_dbl(&sb, u64_to_double(0x7FF8000000000000ULL));
    sb_append_char(&sb, ',');
    sb_append_dbl(&sb, u64_to_double(0x7FF0000000000000ULL));
    sb_append_char(&sb, ',');
    sb_append_dbl(&sb, u64_to_double(0xFFF0000000000000ULL));
    CHECK(strcmp(sb.data, "0,(0/0),math.huge,-math.huge") == 0);
    sb_free(&sb);

    CHECK(is_valid_lua_ident((const uint8_t *)"_ok_1", 5u) == 1);
    CHECK(is_valid_lua_ident((const uint8_t *)"end", 3u) == 0);
    CHECK(is_valid_lua_ident((const uint8_t *)"1abc", 4u) == 0);
    CHECK(is_valid_lua_ident((const uint8_t *)"", 0u) == 0);
}

static void test_cond_max_opcodes(void)
{
    LjProto pt;
    uint32_t bc[3];
    LjDecodedIns ins;
    memset(&pt, 0, sizeof(pt));
    bc[0] = ins_ad((uint8_t)LJ_OP_ISF, 0u, 1u);
    bc[1] = ins_ad((uint8_t)LJ_OP_ISTYPE, 0u, 1u);
    bc[2] = ins_ad((uint8_t)LJ_OP_ISNUM, 0u, 1u);
    pt.bc = bc;
    pt.sizebc = 3u;

    decode_ins_basic(&pt, 0u, &ins);
    CHECK(ins.is_cond == 1);
    decode_ins_basic(&pt, 1u, &ins);
    CHECK(ins.is_cond == 0);
    decode_ins_basic(&pt, 2u, &ins);
    CHECK(ins.is_cond == 0);
}

static void test_sizept_and_malformed(void)
{
    uint8_t stream[256];
    size_t pos = 0u;
    FileBuffer fb;
    LjProgram prog;

    stream[pos++] = 0x1Bu;
    stream[pos++] = 'L';
    stream[pos++] = 'J';
    stream[pos++] = 2u;
    stream[pos++] = (uint8_t)LJ_FLAG_STRIP;

    uint32_t bc[1];
    bc[0] = ins_ad((uint8_t)LJ_OP_RET0, 0u, 1u);
    pos += append_proto_raw(stream + pos, 0u, 0u, 1u, NULL, 0u, bc, 1u, NULL, 0);
    stream[pos++] = 0u;

    fb.data = stream;
    fb.size = pos;
    parse_luajit_program(&fb, &prog);
    CHECK(prog.parse_ok == 1 && prog.has_root == 1 && prog.proto_count == 1u);
    lj_program_free(&prog);

    /* Inflate sizept by 1 extra trailing byte inside proto */
    stream[5] += 1u;
    memmove(stream + pos, stream + pos - 1u, 1u);
    stream[pos - 1u] = 0xAAu;
    fb.size = pos + 1u;
    parse_luajit_program(&fb, &prog);
    CHECK(prog.parse_ok == 0 && prog.parse_err == READER_ERR_FORMAT);
    lj_program_free(&prog);
}

static void test_lj20_norm_and_immutable_uv(void)
{
    uint8_t stream[512];
    size_t pos = 0u;
    FileBuffer fb;
    LjProgram prog;
    DecompOptions opts = { 1, 0, 0 };
    StrBuf lua_out;

    stream[pos++] = 0x1Bu;
    stream[pos++] = 'L';
    stream[pos++] = 'J';
    stream[pos++] = 1u;
    stream[pos++] = (uint8_t)LJ_FLAG_STRIP;

    /* Grandchild: UGET 0, 0; RET1 0, 0; non-local immutable upvalue (0x4000 | 0) */
    uint32_t gc_bc[2];
    uint16_t gc_uv[1] = { (uint16_t)(LJ_PROTO_UV_IMMUTABLE | 0u) };
    gc_bc[0] = ins_ad(43u, 0u, 0u);
    gc_bc[1] = ins_ad(72u, 0u, 2u);
    pos += append_proto_raw(stream + pos, (uint8_t)LJ_PROTO_CHILD, 0u, 2u, gc_uv, 1u, gc_bc, 2u, NULL, 0);

    /* Middle: FNEW 0, 0; RET1 0, 2; local upvalue 1 (reg1 = mod), LJ 2.0 opcodes (FNEW=49, RET1=72 -> norm 51, 76) */
    uint32_t mid_bc[2];
    uint16_t mid_uv[1] = { (uint16_t)(LJ_PROTO_UV_LOCAL | 1u) };
    mid_bc[0] = ins_ad(49u, 0u, 0u);
    mid_bc[1] = ins_ad(72u, 0u, 2u);
    pos += append_proto_raw(stream + pos, (uint8_t)LJ_PROTO_CHILD, 0u, 2u, mid_uv, 1u, mid_bc, 2u, NULL, 1);

    /* Root KGC (reverse indexed): [child, "mod", "require"] -> kidx 0="require", 1="mod", 2=child */
    uint32_t root_bc[6];
    root_bc[0] = ins_ad(37u, 0u, 1u);
    root_bc[1] = ins_ad(52u, 1u, 0u);
    root_bc[2] = ins_ad(16u, 2u, 0u);
    root_bc[3] = ins_abc(62u, 1u, 2u, 2u);
    root_bc[4] = ins_ad(49u, 2u, 2u);
    root_bc[5] = ins_ad(72u, 2u, 2u);
    {
        uint8_t body[256];
        size_t p = 0u;
        uint32_t i;
        body[p++] = (uint8_t)LJ_PROTO_CHILD;
        body[p++] = 0u;
        body[p++] = 4u;
        body[p++] = 0u;
        p += write_uleb(body + p, 3u);
        p += write_uleb(body + p, 0u);
        p += write_uleb(body + p, 6u);
        for (i = 0u; i < 6u; i += 1u) {
            uint32_t ins = root_bc[i];
            body[p++] = (uint8_t)(ins & 0xFFu);
            body[p++] = (uint8_t)((ins >> 8u) & 0xFFu);
            body[p++] = (uint8_t)((ins >> 16u) & 0xFFu);
            body[p++] = (uint8_t)((ins >> 24u) & 0xFFu);
        }
        body[p++] = 0u;
        p += write_uleb(body + p, 5u + 3u);
        memcpy(body + p, "mod", 3u);
        p += 3u;
        p += write_uleb(body + p, 5u + 7u);
        memcpy(body + p, "require", 7u);
        p += 7u;
        pos += write_uleb(stream + pos, (uint32_t)p);
        memcpy(stream + pos, body, p);
        pos += p;
    }
    stream[pos++] = 0u;

    fb.data = stream;
    fb.size = pos;
    parse_luajit_program(&fb, &prog);
    CHECK(prog.parse_ok == 1 && prog.unknown_op_count == 0u);
    CHECK((prog.protos[prog.root_proto_id].bc[2] & 0xFFu) == (uint32_t)LJ_OP_MOV);

    sb_init(&lua_out);
    emit_proto_lua(&prog, &prog.protos[prog.root_proto_id], &opts, &lua_out, 0u, 0, NULL, NULL);
    CHECK(strstr(lua_out.data, "local mod = require(\"mod\")") != NULL);
    CHECK(strstr(lua_out.data, "return mod") != NULL);
    sb_free(&lua_out);
    lj_program_free(&prog);
}

static void test_bad_ir_guards_and_fuzz(void)
{
    uint8_t stream[256];
    size_t pos = 0u;
    FileBuffer fb;
    LjProgram prog;
    DecompOptions opts = { 1, 0, 0 };
    DecompStats ds;
    StrBuf lua_out;
    uint32_t bc[2];
    uint32_t seed = 0x12345678u;
    int iter;

    /* Negative target_pc JMP + TSETM a=0 */
    stream[pos++] = 0x1Bu;
    stream[pos++] = 'L';
    stream[pos++] = 'J';
    stream[pos++] = 2u;
    stream[pos++] = (uint8_t)LJ_FLAG_STRIP;
    bc[0] = ins_aj((uint8_t)LJ_OP_JMP, 0u, -10);
    bc[1] = ins_ad((uint8_t)LJ_OP_RET0, 0u, 1u);
    pos += append_proto_raw(stream + pos, 0u, 0u, 1u, NULL, 0u, bc, 2u, NULL, 0);
    stream[pos++] = 0u;

    fb.data = stream;
    fb.size = pos;
    parse_luajit_program(&fb, &prog);
    CHECK(prog.parse_ok == 1);
    memset(&ds, 0, sizeof(ds));
    sb_init(&lua_out);
    emit_proto_lua(&prog, &prog.protos[prog.root_proto_id], &opts, &lua_out, 0u, 0, &ds, NULL);
    CHECK(ds.protos_failed == 1u);
    sb_free(&lua_out);
    lj_program_free(&prog);

    /* TSETM with a == 0 */
    pos = 5u;
    bc[0] = ins_ad((uint8_t)LJ_OP_TSETM, 0u, 0u);
    bc[1] = ins_ad((uint8_t)LJ_OP_RET0, 0u, 1u);
    pos += append_proto_raw(stream + pos, 0u, 0u, 1u, NULL, 0u, bc, 2u, NULL, 0);
    stream[pos++] = 0u;
    fb.size = pos;
    parse_luajit_program(&fb, &prog);
    CHECK(prog.parse_ok == 1);
    memset(&ds, 0, sizeof(ds));
    sb_init(&lua_out);
    emit_proto_lua(&prog, &prog.protos[prog.root_proto_id], &opts, &lua_out, 0u, 0, &ds, NULL);
    CHECK(ds.protos_failed == 1u);
    sb_free(&lua_out);
    lj_program_free(&prog);

    /* Deterministic fuzzing on mutated and truncated streams */
    for (iter = 0; iter < 400; iter += 1) {
        uint8_t fbuf[256];
        size_t flen = (size_t)((iter % (int)pos) + 1);
        memcpy(fbuf, stream, pos);
        for (int k = 0; k < 3; k += 1) {
            seed = seed * 1664525u + 1013904223u;
            fbuf[seed % flen] ^= (uint8_t)(seed >> 24u);
        }
        fb.data = fbuf;
        fb.size = flen;
        parse_luajit_program(&fb, &prog);
        if (prog.parse_ok != 0 && prog.has_root != 0) {
            sb_init(&lua_out);
            emit_proto_lua(&prog, &prog.protos[prog.root_proto_id], &opts, &lua_out, 0u, 0, NULL, NULL);
            sb_free(&lua_out);
        }
        lj_program_free(&prog);
    }
}

int main(void)
{
    test_readers();
    test_dbl_and_ident();
    test_cond_max_opcodes();
    test_sizept_and_malformed();
    test_lj20_norm_and_immutable_uv();
    test_bad_ir_guards_and_fuzz();
    printf("All C unit tests passed.\n");
    return 0;
}
