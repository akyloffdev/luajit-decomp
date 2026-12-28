#include "lj_types.h"

static uint32_t normalize_lj20_op(uint32_t raw_ins, uint32_t *unknown_cnt)
{
    uint32_t op = raw_ins & 0xFFu;
    uint32_t canon;
    if (op <= 15u) {
        canon = op;
    } else if (op <= 56u) {
        canon = op + 2u;
    } else if (op <= 60u) {
        canon = op + 3u;
    } else if (op <= 92u) {
        canon = op + 4u;
    } else {
        *unknown_cnt += 1u;
        return raw_ins;
    }
    return (raw_ins & ~0xFFu) | canon;
}

static int matches_prefix(const FileBuffer *fb, const uint8_t *magic, size_t magic_len)
{
    if (fb->size < magic_len) {
        return 0;
    }
    return memcmp(fb->data, magic, magic_len) == 0 ? 1 : 0;
}

static int looks_like_plain_text(const FileBuffer *fb)
{
    size_t sample = fb->size < 64u ? fb->size : 64u;
    size_t printable = 0u;
    size_t i;
    if (sample == 0u) {
        return 0;
    }
    for (i = 0u; i < sample; i += 1u) {
        uint8_t c = fb->data[i];
        if ((c >= 0x20u && c <= 0x7Eu) || c == (uint8_t)'\n' || c == (uint8_t)'\r' || c == (uint8_t)'\t' || c >= 0xC0u) {
            printable += 1u;
        }
    }
    return (printable * 100u / sample) >= 85u ? 1 : 0;
}

void parse_luac_header(const FileBuffer *fb, LuacHeader *hdr)
{
    static const uint8_t lua_magic[4] = { 0x1Bu, (uint8_t)'L', (uint8_t)'u', (uint8_t)'a' };
    static const uint8_t lj_magic[3] = { 0x1Bu, (uint8_t)'L', (uint8_t)'J' };
    Reader r;

    memset(hdr, 0, sizeof(*hdr));
    hdr->format_kind = LUAC_FMT_UNKNOWN;
    hdr->endianness = LUAC_ENDIAN_UNKNOWN;
    hdr->file_size = fb->size;
    reader_init(&r, fb->data, fb->size);
    if (fb->size == 0u) {
        hdr->parse_err = READER_ERR_EOF;
        return;
    }

    if (matches_prefix(fb, lj_magic, 3u) != 0) {
        hdr->format_kind = LUAC_FMT_LUAJIT;
        (void)r_bytes(&r, 3u);
        hdr->luajit.version = r_u8(&r);
        hdr->luajit.flags = r_uleb128(&r);
        hdr->header_end_pos = r.pos;
        if (r.err != READER_OK) {
            hdr->parse_err = r.err;
            return;
        }
        hdr->endianness = ((hdr->luajit.flags & (uint32_t)LJ_FLAG_BE) != 0u) ? LUAC_ENDIAN_BIG : LUAC_ENDIAN_LITTLE;
        if ((hdr->luajit.flags & (uint32_t)LJ_FLAG_STRIP) == 0u) {
            hdr->luajit.chunkname_len = r_uleb128(&r);
            hdr->luajit.chunkname_ptr = r_bytes(&r, (size_t)hdr->luajit.chunkname_len);
            hdr->header_end_pos = r.pos;
            if (r.err != READER_OK) {
                hdr->parse_err = r.err;
                return;
            }
            hdr->luajit.has_chunkname = 1;
        }
        return;
    }

    if (matches_prefix(fb, lua_magic, 4u) != 0) {
        uint8_t ver;
        (void)r_bytes(&r, 4u);
        ver = r_u8(&r);
        hdr->lua51.version = ver;
        if (r.err != READER_OK) {
            hdr->format_kind = LUAC_FMT_LUA5X_OTHER;
            hdr->parse_err = r.err;
            return;
        }
        if (ver != 0x51u) {
            hdr->format_kind = LUAC_FMT_LUA5X_OTHER;
            hdr->header_end_pos = r.pos;
            return;
        }
        hdr->format_kind = LUAC_FMT_LUA51;
        hdr->lua51.format_ver = r_u8(&r);
        hdr->lua51.endian_raw = r_u8(&r);
        hdr->lua51.int_size = r_u8(&r);
        hdr->lua51.size_t_size = r_u8(&r);
        hdr->lua51.instr_size = r_u8(&r);
        hdr->lua51.number_size = r_u8(&r);
        hdr->lua51.integral_flag = r_u8(&r);
        hdr->header_end_pos = r.pos;
        if (r.err != READER_OK) {
            hdr->parse_err = r.err;
            return;
        }
        hdr->lua51.has_fields = 1;
        if (hdr->lua51.endian_raw == 1u) {
            hdr->endianness = LUAC_ENDIAN_LITTLE;
        } else if (hdr->lua51.endian_raw == 0u) {
            hdr->endianness = LUAC_ENDIAN_BIG;
        }
        return;
    }

    if (looks_like_plain_text(fb) != 0) {
        hdr->format_kind = LUAC_FMT_PLAIN_TEXT;
    }
}

static void lj_table_free(LjTable *tab)
{
    free(tab->array_items);
    free(tab->hash_keys);
    free(tab->hash_vals);
    memset(tab, 0, sizeof(*tab));
}

static void lj_proto_free(LjProto *pt)
{
    uint32_t i;
    free(pt->bc);
    free(pt->uv);
    if (pt->kgc != NULL) {
        for (i = 0u; i < pt->sizekgc; i += 1u) {
            if (pt->kgc[i].kind == LJ_KGC_TAB) {
                lj_table_free(&pt->kgc[i].table);
            }
        }
        free(pt->kgc);
    }
    free(pt->knum);
    memset(pt, 0, sizeof(*pt));
}

void lj_program_free(LjProgram *prog)
{
    size_t i;
    if (prog->protos != NULL) {
        for (i = 0u; i < prog->proto_count; i += 1u) {
            lj_proto_free(&prog->protos[i]);
        }
        free(prog->protos);
    }
    memset(prog, 0, sizeof(*prog));
}

static int append_proto(LjProgram *prog, const LjProto *pt, uint32_t *out_id)
{
    if (prog->proto_count == prog->proto_cap) {
        size_t new_cap = prog->proto_cap == 0u ? 64u : prog->proto_cap * 2u;
        LjProto *new_arr;
        if (new_cap < prog->proto_cap) {
            return READER_ERR_NOMEM;
        }
        new_arr = (LjProto *)realloc(prog->protos, new_cap * sizeof(LjProto));
        if (new_arr == NULL) {
            return READER_ERR_NOMEM;
        }
        prog->protos = new_arr;
        prog->proto_cap = new_cap;
    }
    *out_id = (uint32_t)prog->proto_count;
    prog->protos[prog->proto_count] = *pt;
    prog->protos[prog->proto_count].id = *out_id;
    prog->proto_count += 1u;
    return READER_OK;
}

static int parse_tab_item(Reader *r, LjTabItem *out_item)
{
    uint32_t tp = r_uleb128(r);
    memset(out_item, 0, sizeof(*out_item));
    if (r->err != READER_OK) {
        return r->err;
    }
    if (tp >= (uint32_t)LJ_TAB_STR) {
        uint32_t slen = tp - (uint32_t)LJ_TAB_STR;
        const uint8_t *sptr = r_bytes(r, (size_t)slen);
        if (r->err != READER_OK) {
            return r->err;
        }
        out_item->kind = LJ_TAB_STR;
        out_item->str_ptr = sptr;
        out_item->str_len = (size_t)slen;
        return READER_OK;
    }
    if (tp == (uint32_t)LJ_TAB_INT) {
        uint32_t raw_i = r_uleb128(r);
        if (r->err != READER_OK) {
            return r->err;
        }
        out_item->kind = LJ_TAB_INT;
        out_item->int_val = u32_to_i32(raw_i);
        out_item->raw_bits = (uint64_t)raw_i;
        return READER_OK;
    }
    if (tp == (uint32_t)LJ_TAB_NUM) {
        uint32_t lo = r_uleb128(r);
        uint32_t hi = r_uleb128(r);
        if (r->err != READER_OK) {
            return r->err;
        }
        out_item->kind = LJ_TAB_NUM;
        out_item->raw_bits = ((uint64_t)hi << 32u) | (uint64_t)lo;
        out_item->dbl_val = u64_to_double(out_item->raw_bits);
        return READER_OK;
    }
    out_item->kind = (enum LjTabKind)tp;
    return READER_OK;
}

static int parse_table(Reader *r, LjTable *out_tab)
{
    uint32_t idx;
    memset(out_tab, 0, sizeof(*out_tab));
    out_tab->narray = r_uleb128(r);
    out_tab->nhash = r_uleb128(r);
    if (r->err != READER_OK) {
        return r->err;
    }
    if ((size_t)out_tab->narray > reader_remaining(r) || (uint64_t)out_tab->nhash * 2u > (uint64_t)reader_remaining(r)) {
        r->err = READER_ERR_EOF;
        return r->err;
    }
    if (out_tab->narray > 0u) {
        out_tab->array_items = (LjTabItem *)calloc((size_t)out_tab->narray, sizeof(LjTabItem));
        if (out_tab->array_items == NULL) {
            return READER_ERR_NOMEM;
        }
        for (idx = 0u; idx < out_tab->narray; idx += 1u) {
            int rc = parse_tab_item(r, &out_tab->array_items[idx]);
            if (rc != READER_OK) {
                lj_table_free(out_tab);
                return rc;
            }
        }
    }
    if (out_tab->nhash > 0u) {
        out_tab->hash_keys = (LjTabItem *)calloc((size_t)out_tab->nhash, sizeof(LjTabItem));
        out_tab->hash_vals = (LjTabItem *)calloc((size_t)out_tab->nhash, sizeof(LjTabItem));
        if (out_tab->hash_keys == NULL || out_tab->hash_vals == NULL) {
            lj_table_free(out_tab);
            return READER_ERR_NOMEM;
        }
        for (idx = 0u; idx < out_tab->nhash; idx += 1u) {
            int rc = parse_tab_item(r, &out_tab->hash_keys[idx]);
            if (rc != READER_OK) {
                lj_table_free(out_tab);
                return rc;
            }
            rc = parse_tab_item(r, &out_tab->hash_vals[idx]);
            if (rc != READER_OK) {
                lj_table_free(out_tab);
                return rc;
            }
        }
    }
    return READER_OK;
}

static int parse_single_proto(Reader *r, LjProgram *prog, uint32_t *stack, size_t *sp, size_t stack_cap, size_t start_off, uint32_t sizept)
{
    LjProto pt;
    Reader pr;
    enum LuacEndianKind endian = prog->header.endianness;
    int is_stripped = (prog->header.luajit.flags & (uint32_t)LJ_FLAG_STRIP) != 0u;
    int is_lj20 = (prog->header.luajit.version == 1u) ? 1 : 0;
    uint32_t idx;
    int rc = READER_OK;

    memset(&pt, 0, sizeof(pt));
    pt.parent_id = DECOMP_NONE_ID;
    pt.offset = start_off;
    pt.sizept = sizept;
    if ((size_t)sizept > reader_remaining(r)) {
        return READER_ERR_EOF;
    }
    reader_init(&pr, r->buf + r->pos, (size_t)sizept);

    pt.flags = r_u8(&pr);
    pt.numparams = r_u8(&pr);
    pt.framesize = r_u8(&pr);
    pt.sizeuv = r_u8(&pr);
    pt.sizekgc = r_uleb128(&pr);
    pt.sizekn = r_uleb128(&pr);
    pt.sizebc = r_uleb128(&pr);
    if (is_stripped == 0) {
        pt.sizedbg = r_uleb128(&pr);
        if (pt.sizedbg != 0u) {
            pt.firstline = r_uleb128(&pr);
            pt.numline = r_uleb128(&pr);
        }
    }
    if (pr.err != READER_OK) {
        return pr.err;
    }
    if ((uint64_t)pt.sizebc * 4u > (uint64_t)reader_remaining(&pr) ||
        (uint64_t)pt.sizeuv * 2u > (uint64_t)reader_remaining(&pr) ||
        (size_t)pt.sizekgc > reader_remaining(&pr) || (size_t)pt.sizekn > reader_remaining(&pr)) {
        return READER_ERR_EOF;
    }

    if (pt.sizebc > 0u) {
        pt.bc = (uint32_t *)calloc((size_t)pt.sizebc, sizeof(uint32_t));
        if (pt.bc == NULL) {
            rc = READER_ERR_NOMEM;
            goto cleanup_err;
        }
        for (idx = 0u; idx < pt.sizebc; idx += 1u) {
            uint32_t ins = (uint32_t)r_uvar(&pr, 4u, endian);
            if (pr.err != READER_OK) {
                rc = pr.err;
                goto cleanup_err;
            }
            if (is_lj20 != 0) {
                ins = normalize_lj20_op(ins, &prog->unknown_op_count);
            } else if ((ins & 0xFFu) >= (uint32_t)LJ_OP_COUNT_21) {
                prog->unknown_op_count += 1u;
            }
            pt.bc[idx] = ins;
        }
    }

    if (pt.sizeuv > 0u) {
        pt.uv = (uint16_t *)calloc((size_t)pt.sizeuv, sizeof(uint16_t));
        if (pt.uv == NULL) {
            rc = READER_ERR_NOMEM;
            goto cleanup_err;
        }
        for (idx = 0u; idx < (uint32_t)pt.sizeuv; idx += 1u) {
            pt.uv[idx] = (uint16_t)r_uvar(&pr, 2u, endian);
            if (pr.err != READER_OK) {
                rc = pr.err;
                goto cleanup_err;
            }
        }
    }

    if (pt.sizekgc > 0u) {
        pt.kgc = (LjKgc *)calloc((size_t)pt.sizekgc, sizeof(LjKgc));
        if (pt.kgc == NULL) {
            rc = READER_ERR_NOMEM;
            goto cleanup_err;
        }
        for (idx = 0u; idx < pt.sizekgc; idx += 1u) {
            uint32_t tp = r_uleb128(&pr);
            if (pr.err != READER_OK) {
                rc = pr.err;
                goto cleanup_err;
            }
            if (tp >= (uint32_t)LJ_KGC_STR) {
                uint32_t slen = tp - (uint32_t)LJ_KGC_STR;
                pt.kgc[idx].kind = LJ_KGC_STR;
                pt.kgc[idx].str_ptr = r_bytes(&pr, (size_t)slen);
                pt.kgc[idx].str_len = (size_t)slen;
            } else if (tp == (uint32_t)LJ_KGC_TAB) {
                rc = parse_table(&pr, &pt.kgc[idx].table);
                if (rc != READER_OK) {
                    goto cleanup_err;
                }
                pt.kgc[idx].kind = LJ_KGC_TAB;
            } else if (tp == (uint32_t)LJ_KGC_I64 || tp == (uint32_t)LJ_KGC_U64 || tp == (uint32_t)LJ_KGC_COMPLEX) {
                uint32_t lo = r_uleb128(&pr);
                uint32_t hi = r_uleb128(&pr);
                pt.kgc[idx].kind = (enum LjKgcKind)tp;
                pt.kgc[idx].u64_val = ((uint64_t)hi << 32u) | (uint64_t)lo;
                if (tp == (uint32_t)LJ_KGC_COMPLEX) {
                    uint32_t lo2 = r_uleb128(&pr);
                    uint32_t hi2 = r_uleb128(&pr);
                    pt.kgc[idx].u64_imag = ((uint64_t)hi2 << 32u) | (uint64_t)lo2;
                }
            } else if (tp == (uint32_t)LJ_KGC_CHILD) {
                uint32_t cid;
                if (*sp == 0u) {
                    rc = READER_ERR_STACK;
                    goto cleanup_err;
                }
                *sp -= 1u;
                cid = stack[*sp];
                if ((size_t)cid >= prog->proto_count || prog->protos[cid].parent_id != DECOMP_NONE_ID) {
                    rc = READER_ERR_FORMAT;
                    goto cleanup_err;
                }
                pt.kgc[idx].kind = LJ_KGC_CHILD;
                pt.kgc[idx].child_proto_id = cid;
                pt.child_count += 1u;
            }
            if (pr.err != READER_OK) {
                rc = pr.err;
                goto cleanup_err;
            }
        }
    }

    if (pt.sizekn > 0u) {
        pt.knum = (LjKnum *)calloc((size_t)pt.sizekn, sizeof(LjKnum));
        if (pt.knum == NULL) {
            rc = READER_ERR_NOMEM;
            goto cleanup_err;
        }
        for (idx = 0u; idx < pt.sizekn; idx += 1u) {
            int is_dbl = 0;
            uint32_t lo = r_uleb128_33(&pr, &is_dbl);
            if (is_dbl != 0) {
                uint32_t hi = r_uleb128(&pr);
                pt.knum[idx].is_double = 1;
                pt.knum[idx].raw_bits = ((uint64_t)hi << 32u) | (uint64_t)lo;
                pt.knum[idx].dbl_val = u64_to_double(pt.knum[idx].raw_bits);
            } else {
                pt.knum[idx].int_val = u32_to_i32(lo);
                pt.knum[idx].raw_bits = (uint64_t)lo;
            }
            if (pr.err != READER_OK) {
                rc = pr.err;
                goto cleanup_err;
            }
        }
    }

    if (pt.sizedbg > 0u) {
        pt.dbg_ptr = r_bytes(&pr, (size_t)pt.sizedbg);
        if (pr.err != READER_OK) {
            rc = pr.err;
            goto cleanup_err;
        }
    }

    if (pr.pos != pr.len) {
        rc = READER_ERR_FORMAT;
        goto cleanup_err;
    }
    r->pos += (size_t)sizept;

    {
        uint32_t new_id = 0u;
        rc = append_proto(prog, &pt, &new_id);
        if (rc != READER_OK) {
            goto cleanup_err;
        }
        for (idx = 0u; idx < pt.sizekgc; idx += 1u) {
            if (pt.kgc[idx].kind == LJ_KGC_CHILD) {
                prog->protos[pt.kgc[idx].child_proto_id].parent_id = new_id;
            }
        }
        if (*sp == stack_cap) {
            return READER_ERR_STACK;
        }
        stack[*sp] = new_id;
        *sp += 1u;
    }
    return READER_OK;

cleanup_err:
    lj_proto_free(&pt);
    return rc;
}

void parse_luajit_program(const FileBuffer *fb, LjProgram *prog)
{
    Reader r;
    uint32_t *stack = NULL;
    size_t sp = 0u;
    size_t stack_cap = 256u;

    memset(prog, 0, sizeof(*prog));
    parse_luac_header(fb, &prog->header);
    if (prog->header.format_kind != LUAC_FMT_LUAJIT || prog->header.parse_err != READER_OK) {
        prog->parse_err = (prog->header.parse_err != READER_OK) ? prog->header.parse_err : READER_ERR_FORMAT;
        prog->error_pos = prog->header.header_end_pos;
        return;
    }
    if (prog->header.luajit.version != 1u && prog->header.luajit.version != 2u) {
        prog->parse_err = READER_ERR_FORMAT;
        prog->error_pos = 3u;
        return;
    }
    stack = (uint32_t *)calloc(stack_cap, sizeof(uint32_t));
    if (stack == NULL) {
        prog->parse_err = READER_ERR_NOMEM;
        return;
    }
    reader_init(&r, fb->data, fb->size);
    r.pos = prog->header.header_end_pos;

    for (;;) {
        size_t start_off = r.pos;
        uint32_t sizept = r_uleb128(&r);
        int rc;
        if (r.err != READER_OK) {
            prog->parse_err = r.err;
            prog->error_pos = r.pos;
            goto cleanup;
        }
        if (sizept == 0u) {
            break;
        }
        if (sp == stack_cap) {
            size_t new_cap = stack_cap * 2u;
            uint32_t *new_stack = (uint32_t *)realloc(stack, new_cap * sizeof(uint32_t));
            if (new_stack == NULL) {
                prog->parse_err = READER_ERR_NOMEM;
                prog->error_pos = r.pos;
                goto cleanup;
            }
            stack = new_stack;
            stack_cap = new_cap;
        }
        rc = parse_single_proto(&r, prog, stack, &sp, stack_cap, start_off, sizept);
        if (rc != READER_OK) {
            prog->parse_err = rc;
            prog->error_pos = r.pos;
            goto cleanup;
        }
    }
    prog->stream_end_pos = r.pos;
    prog->trailing_bytes = reader_remaining(&r);
    if (sp != 1u) {
        prog->parse_err = READER_ERR_FORMAT;
        prog->error_pos = r.pos;
        goto cleanup;
    }
    prog->has_root = 1;
    prog->root_proto_id = stack[0];
    prog->parse_ok = 1;
    prog->parse_err = READER_OK;

cleanup:
    free(stack);
}

const LjKgc *proto_get_kgc(const LjProto *pt, uint32_t kidx)
{
    if (kidx >= pt->sizekgc) {
        return NULL;
    }
    return &pt->kgc[(pt->sizekgc - 1u) - kidx];
}

void decode_ins_basic(const LjProto *pt, uint32_t pc, LjDecodedIns *out_ins)
{
    uint32_t raw = pt->bc[pc];
    memset(out_ins, 0, sizeof(*out_ins));
    out_ins->pc = pc;
    out_ins->raw = raw;
    out_ins->op = (uint8_t)(raw & 0xFFu);
    out_ins->a = (uint8_t)((raw >> 8u) & 0xFFu);
    out_ins->c = (uint8_t)((raw >> 16u) & 0xFFu);
    out_ins->b = (uint8_t)(raw >> 24u);
    out_ins->d = (uint16_t)(raw >> 16u);
    out_ins->j = (int32_t)out_ins->d - (int32_t)LJ_BC_BIAS_J;
    out_ins->is_cond = (out_ins->op <= (uint8_t)LJ_OP_COND_MAX) ? 1 : 0;
    if (out_ins->op == (uint8_t)LJ_OP_RETM || out_ins->op == (uint8_t)LJ_OP_RET || out_ins->op == (uint8_t)LJ_OP_RET0 ||
        out_ins->op == (uint8_t)LJ_OP_RET1 || out_ins->op == (uint8_t)LJ_OP_CALLMT || out_ins->op == (uint8_t)LJ_OP_CALLT) {
        out_ins->is_ret = 1;
    }
    if (out_ins->op == (uint8_t)LJ_OP_JMP || out_ins->op == (uint8_t)LJ_OP_FORI || out_ins->op == (uint8_t)LJ_OP_JFORI ||
        out_ins->op == (uint8_t)LJ_OP_FORL || out_ins->op == (uint8_t)LJ_OP_IFORL || out_ins->op == (uint8_t)LJ_OP_ITERL ||
        out_ins->op == (uint8_t)LJ_OP_IITERL || out_ins->op == (uint8_t)LJ_OP_ISNEXT || out_ins->op == (uint8_t)LJ_OP_LOOP ||
        out_ins->op == (uint8_t)LJ_OP_ILOOP || (out_ins->op == (uint8_t)LJ_OP_UCLO && out_ins->j != 0)) {
        out_ins->has_jump = 1;
        out_ins->target_pc = (int32_t)pc + 1 + out_ins->j;
    }
}

const char *format_kind_name(enum LuacFormatKind kind)
{
    switch (kind) {
        case LUAC_FMT_PLAIN_TEXT:
            return "Plain text / Lua source";
        case LUAC_FMT_LUA51:
            return "Standard Lua 5.1 (\\x1BLua\\x51)";
        case LUAC_FMT_LUA5X_OTHER:
            return "Lua 5.x non-5.1 (\\x1BLua)";
        case LUAC_FMT_LUAJIT:
            return "LuaJIT (\\x1BLJ)";
        default:
            return "UNKNOWN / Encrypted";
    }
}
