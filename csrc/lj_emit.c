#include "lj_emit.h"

static void collect_used_labels_block(DecompCtx *ctx, const StmtBlock *blk)
{
    uint32_t i;
    for (i = 0u; i < blk->count; i += 1u) {
        const Stmt *st;
        if (blk->stmt_ids[i] >= ctx->stmt_count) {
            continue;
        }
        st = &ctx->stmts[blk->stmt_ids[i]];
        if (st->kind == STMT_GOTO && st->jump_pc < ctx->pt->sizebc) {
            ctx->label_used[st->jump_pc] = 1u;
        } else if (st->kind == STMT_IF) {
            collect_used_labels_block(ctx, &st->block_a);
            collect_used_labels_block(ctx, &st->block_b);
        } else if (st->kind == STMT_WHILE || st->kind == STMT_REPEAT ||
                   st->kind == STMT_FOR_NUM || st->kind == STMT_FOR_GEN) {
            collect_used_labels_block(ctx, &st->block_a);
        }
    }
}

static void collect_expr_reads(const DecompCtx *ctx, uint32_t eid, RegSet *out, uint32_t depth)
{
    const Expr *e;
    uint32_t i;
    if (eid == DECOMP_NONE_ID || eid >= ctx->expr_count || depth > 128u) {
        return;
    }
    e = &ctx->exprs[eid];
    if (e->kind == EXPR_IDENT && e->is_slot_var != 0) {
        regset_set(out, e->slot_id);
        return;
    }
    if (e->kind == EXPR_UNARY) {
        collect_expr_reads(ctx, e->left, out, depth + 1u);
    } else if (e->kind == EXPR_BINARY || e->kind == EXPR_INDEX) {
        collect_expr_reads(ctx, e->left, out, depth + 1u);
        collect_expr_reads(ctx, e->right, out, depth + 1u);
    } else if (e->kind == EXPR_CALL) {
        collect_expr_reads(ctx, e->left, out, depth + 1u);
        for (i = 0u; i < e->list_len; i += 1u) {
            collect_expr_reads(ctx, e->list[i], out, depth + 1u);
        }
    } else if (e->kind == EXPR_TABLE) {
        for (i = 0u; i < e->tentry_len; i += 1u) {
            if (e->tentries[i].has_key != 0) {
                collect_expr_reads(ctx, e->tentries[i].key_expr, out, depth + 1u);
            }
            collect_expr_reads(ctx, e->tentries[i].val_expr, out, depth + 1u);
        }
    }
}

static void collect_stmt_reads(const DecompCtx *ctx, const Stmt *st, RegSet *out, uint32_t depth);

static void collect_block_reads(const DecompCtx *ctx, const StmtBlock *blk, RegSet *out, uint32_t depth)
{
    uint32_t i;
    if (depth > (uint32_t)DECOMP_MAX_RECURSE) {
        return;
    }
    for (i = 0u; i < blk->count; i += 1u) {
        if (blk->stmt_ids[i] < ctx->stmt_count) {
            collect_stmt_reads(ctx, &ctx->stmts[blk->stmt_ids[i]], out, depth);
        }
    }
}

static void collect_stmt_reads(const DecompCtx *ctx, const Stmt *st, RegSet *out, uint32_t depth)
{
    uint32_t k;
    if (st->kind == STMT_ASSIGN) {
        for (k = 0u; k < st->lhs_len; k += 1u) {
            uint32_t le = st->lhs[k];
            if (le < ctx->expr_count && ctx->exprs[le].kind != EXPR_IDENT) {
                collect_expr_reads(ctx, le, out, 0u);
            }
        }
        for (k = 0u; k < st->rhs_len; k += 1u) {
            collect_expr_reads(ctx, st->rhs[k], out, 0u);
        }
    } else if (st->kind == STMT_CALL) {
        collect_expr_reads(ctx, st->expr, out, 0u);
    } else if (st->kind == STMT_RETURN) {
        for (k = 0u; k < st->rhs_len; k += 1u) {
            collect_expr_reads(ctx, st->rhs[k], out, 0u);
        }
    } else if (st->kind == STMT_IF) {
        collect_expr_reads(ctx, st->expr, out, 0u);
        collect_block_reads(ctx, &st->block_a, out, depth + 1u);
        collect_block_reads(ctx, &st->block_b, out, depth + 1u);
    } else if (st->kind == STMT_WHILE || st->kind == STMT_REPEAT) {
        collect_expr_reads(ctx, st->expr, out, 0u);
        collect_block_reads(ctx, &st->block_a, out, depth + 1u);
    } else if (st->kind == STMT_FOR_NUM || st->kind == STMT_FOR_GEN) {
        for (k = 0u; k < st->rhs_len; k += 1u) {
            collect_expr_reads(ctx, st->rhs[k], out, 0u);
        }
        collect_block_reads(ctx, &st->block_a, out, depth + 1u);
    }
}

static void collect_block_defs(const DecompCtx *ctx, const StmtBlock *blk, RegSet *out, uint32_t depth)
{
    uint32_t i;
    uint32_t k;
    if (depth > (uint32_t)DECOMP_MAX_RECURSE) {
        return;
    }
    for (i = 0u; i < blk->count; i += 1u) {
        const Stmt *st;
        if (blk->stmt_ids[i] >= ctx->stmt_count) {
            continue;
        }
        st = &ctx->stmts[blk->stmt_ids[i]];
        if (st->kind == STMT_ASSIGN) {
            for (k = 0u; k < st->lhs_len; k += 1u) {
                uint32_t le = st->lhs[k];
                if (le < ctx->expr_count && ctx->exprs[le].kind == EXPR_IDENT && ctx->exprs[le].is_slot_var != 0) {
                    regset_set(out, ctx->exprs[le].slot_id);
                }
            }
        } else if (st->kind == STMT_IF) {
            collect_block_defs(ctx, &st->block_a, out, depth + 1u);
            collect_block_defs(ctx, &st->block_b, out, depth + 1u);
        } else if (st->kind == STMT_WHILE || st->kind == STMT_REPEAT ||
                   st->kind == STMT_FOR_NUM || st->kind == STMT_FOR_GEN) {
            collect_block_defs(ctx, &st->block_a, out, depth + 1u);
        }
    }
}

static uint32_t make_hoist_stmt(DecompCtx *ctx, const RegSet *slots)
{
    uint32_t count = 0u;
    uint32_t out_i = 0u;
    uint32_t r;
    uint32_t *lhs;
    uint32_t sid;
    for (r = 0u; r < (uint32_t)DECOMP_MAX_REGS; r += 1u) {
        if (regset_has(slots, r) != 0) {
            count += 1u;
        }
    }
    if (count == 0u) {
        return DECOMP_NONE_ID;
    }
    lhs = (uint32_t *)calloc((size_t)count, sizeof(uint32_t));
    if (lhs == NULL) {
        ctx->err = 1;
        return DECOMP_NONE_ID;
    }
    for (r = 0u; r < (uint32_t)DECOMP_MAX_REGS; r += 1u) {
        if (regset_has(slots, r) != 0) {
            lhs[out_i] = make_var_expr(ctx, r);
            out_i += 1u;
        }
    }
    sid = alloc_stmt(ctx, STMT_ASSIGN);
    if (sid != DECOMP_NONE_ID) {
        ctx->stmts[sid].is_local = 1;
        ctx->stmts[sid].lhs = lhs;
        ctx->stmts[sid].lhs_len = count;
    } else {
        free(lhs);
    }
    return sid;
}

static void fix_block_scoping(DecompCtx *ctx, StmtBlock *blk, const RegSet *outer_decl, const RegSet *extra_after_reads,
                              uint32_t depth, DecompStats *dstats)
{
    RegSet decl = *outer_decl;
    StmtBlock rebuilt = { NULL, 0u, 0u };
    uint32_t i;
    uint32_t k;

    if (ctx->err != 0 || depth > (uint32_t)DECOMP_MAX_RECURSE) {
        return;
    }

    for (i = 0u; i < blk->count; i += 1u) {
        uint32_t sid = blk->stmt_ids[i];
        if (sid >= ctx->stmt_count) {
            continue;
        }
        if (ctx->stmts[sid].kind == STMT_ASSIGN) {
            int all_slot = ctx->stmts[sid].lhs_len > 0u ? 1 : 0;
            int all_new = 1;
            int any_new = 0;
            RegSet news;
            regset_clear(&news);
            for (k = 0u; k < ctx->stmts[sid].lhs_len; k += 1u) {
                uint32_t le = ctx->stmts[sid].lhs[k];
                if (le >= ctx->expr_count || ctx->exprs[le].kind != EXPR_IDENT || ctx->exprs[le].is_slot_var == 0) {
                    all_slot = 0;
                } else if (regset_has(&decl, ctx->exprs[le].slot_id) != 0) {
                    all_new = 0;
                } else {
                    any_new = 1;
                    regset_set(&news, ctx->exprs[le].slot_id);
                }
            }
            if (all_slot != 0 && all_new != 0) {
                ctx->stmts[sid].is_local = 1;
                regset_or(&decl, &news);
            } else if (all_slot != 0 && any_new != 0) {
                uint32_t hsid = make_hoist_stmt(ctx, &news);
                if (hsid != DECOMP_NONE_ID) {
                    stmt_block_push(ctx, &rebuilt, hsid);
                    if (dstats != NULL) {
                        dstats->total_hoisted_locals += 1u;
                    }
                }
                regset_or(&decl, &news);
                ctx->stmts[sid].is_local = 0;
            } else {
                ctx->stmts[sid].is_local = 0;
            }
            stmt_block_push(ctx, &rebuilt, sid);
            continue;
        }

        if (ctx->stmts[sid].kind == STMT_IF || ctx->stmts[sid].kind == STMT_WHILE ||
            ctx->stmts[sid].kind == STMT_REPEAT || ctx->stmts[sid].kind == STMT_FOR_NUM ||
            ctx->stmts[sid].kind == STMT_FOR_GEN) {
            RegSet inner_defs;
            RegSet after_reads;
            RegSet hoist;
            uint32_t j;
            uint32_t w;
            regset_clear(&inner_defs);
            if (extra_after_reads != NULL) {
                after_reads = *extra_after_reads;
            } else {
                regset_clear(&after_reads);
            }
            regset_clear(&hoist);

            for (j = i + 1u; j < blk->count; j += 1u) {
                if (blk->stmt_ids[j] < ctx->stmt_count) {
                    collect_stmt_reads(ctx, &ctx->stmts[blk->stmt_ids[j]], &after_reads, depth + 1u);
                }
            }
            if (ctx->stmts[sid].kind == STMT_IF) {
                RegSet ad;
                RegSet bd;
                RegSet ar;
                RegSet br;
                regset_clear(&ad);
                regset_clear(&bd);
                regset_clear(&ar);
                regset_clear(&br);
                collect_block_defs(ctx, &ctx->stmts[sid].block_a, &ad, depth + 1u);
                collect_block_defs(ctx, &ctx->stmts[sid].block_b, &bd, depth + 1u);
                collect_block_reads(ctx, &ctx->stmts[sid].block_a, &ar, depth + 1u);
                collect_block_reads(ctx, &ctx->stmts[sid].block_b, &br, depth + 1u);
                for (w = 0u; w < (uint32_t)DECOMP_REGSET_WORDS; w += 1u) {
                    inner_defs.w[w] = ad.w[w] | bd.w[w];
                    hoist.w[w] |= ((ad.w[w] & br.w[w]) | (bd.w[w] & ar.w[w])) & ~decl.w[w];
                }
            } else {
                collect_block_defs(ctx, &ctx->stmts[sid].block_a, &inner_defs, depth + 1u);
            }
            for (w = 0u; w < (uint32_t)DECOMP_REGSET_WORDS; w += 1u) {
                hoist.w[w] |= (inner_defs.w[w] & after_reads.w[w]) & ~decl.w[w];
            }
            if (regset_is_empty(&hoist) == 0) {
                uint32_t hsid = make_hoist_stmt(ctx, &hoist);
                if (hsid != DECOMP_NONE_ID) {
                    stmt_block_push(ctx, &rebuilt, hsid);
                    if (dstats != NULL) {
                        dstats->total_hoisted_locals += 1u;
                    }
                }
                regset_or(&decl, &hoist);
            }
            {
                RegSet inner_decl = decl;
                StmtBlock ba = ctx->stmts[sid].block_a;
                StmtBlock bb = ctx->stmts[sid].block_b;
                memset(&ctx->stmts[sid].block_a, 0, sizeof(StmtBlock));
                memset(&ctx->stmts[sid].block_b, 0, sizeof(StmtBlock));
                if (ctx->stmts[sid].kind == STMT_FOR_NUM) {
                    regset_set(&inner_decl, ctx->stmts[sid].loop_var_slot);
                } else if (ctx->stmts[sid].kind == STMT_FOR_GEN) {
                    for (k = 0u; k < ctx->stmts[sid].var_count; k += 1u) {
                        regset_set(&inner_decl, ctx->stmts[sid].var_names_idx[k]);
                    }
                }
                if (ctx->stmts[sid].kind == STMT_REPEAT) {
                    RegSet repeat_reads;
                    regset_clear(&repeat_reads);
                    collect_expr_reads(ctx, ctx->stmts[sid].expr, &repeat_reads, 0u);
                    fix_block_scoping(ctx, &ba, &inner_decl, &repeat_reads, depth + 1u, dstats);
                } else {
                    fix_block_scoping(ctx, &ba, &inner_decl, NULL, depth + 1u, dstats);
                }
                if (ctx->stmts[sid].kind == STMT_IF) {
                    fix_block_scoping(ctx, &bb, &inner_decl, NULL, depth + 1u, dstats);
                }
                ctx->stmts[sid].block_a = ba;
                ctx->stmts[sid].block_b = bb;
            }
        }
        stmt_block_push(ctx, &rebuilt, sid);
    }

    stmt_block_free(blk);
    *blk = rebuilt;
}

static int is_global_used(const LjProto *pt, const char *name)
{
    size_t n = strlen(name);
    uint32_t pc;
    for (pc = 0u; pc < pt->sizebc; pc += 1u) {
        LjDecodedIns ins;
        decode_ins_basic(pt, pc, &ins);
        if (ins.op == (uint8_t)LJ_OP_GGET || ins.op == (uint8_t)LJ_OP_GSET) {
            const LjKgc *k = proto_get_kgc(pt, (uint32_t)ins.d);
            if (k != NULL && k->kind == LJ_KGC_STR && k->str_len == n && memcmp(k->str_ptr, name, n) == 0) {
                return 1;
            }
        }
    }
    return 0;
}

static int is_name_taken(const DecompCtx *ctx, const char *name, uint32_t skip_slot)
{
    uint32_t r;
    for (r = 0u; r < (uint32_t)DECOMP_MAX_REGS; r += 1u) {
        if (r != skip_slot && ctx->slot_names[r][0] != '\0' && strcmp(ctx->slot_names[r], name) == 0) {
            return 1;
        }
        if (ctx->uv_names[r][0] != '\0' && strcmp(ctx->uv_names[r], name) == 0) {
            return 1;
        }
    }
    return 0;
}

static void init_names(DecompCtx *ctx, const DecompCtx *parent_ctx)
{
    uint32_t r;
    uint16_t u;
    for (r = 0u; r < (uint32_t)DECOMP_MAX_REGS; r += 1u) {
        if (r < (uint32_t)ctx->pt->numparams) {
            snprintf(ctx->slot_names[r], sizeof(ctx->slot_names[r]), "a%u", (unsigned)r);
        } else {
            snprintf(ctx->slot_names[r], sizeof(ctx->slot_names[r]), "v%u", (unsigned)r);
        }
        ctx->uv_names[r][0] = '\0';
    }
    for (u = 0u; u < (uint16_t)ctx->pt->sizeuv && u < (uint16_t)DECOMP_MAX_REGS; u += 1u) {
        uint16_t desc = ctx->pt->uv[u];
        const char *inh = NULL;
        if (parent_ctx != NULL) {
            if ((desc & (uint16_t)LJ_PROTO_UV_LOCAL) != 0u) {
                uint32_t ps = (uint32_t)(desc & 0xFFu);
                if (ps < (uint32_t)DECOMP_MAX_REGS && parent_ctx->slot_names[ps][0] != '\0') {
                    inh = parent_ctx->slot_names[ps];
                }
            } else {
                uint32_t puv = (uint32_t)(desc & 0x3FFFu);
                if (puv < (uint32_t)DECOMP_MAX_REGS && parent_ctx->uv_names[puv][0] != '\0') {
                    inh = parent_ctx->uv_names[puv];
                }
            }
        }
        if (inh != NULL && is_name_taken(ctx, inh, DECOMP_NONE_ID) == 0 && is_global_used(ctx->pt, inh) == 0) {
            copy_name(ctx->uv_names[u], sizeof(ctx->uv_names[u]), inh);
        } else {
            snprintf(ctx->uv_names[u], sizeof(ctx->uv_names[u]), "uv%u", (unsigned)u);
        }
    }
}

static void assign_require_names(DecompCtx *ctx, const StmtBlock *root_blk)
{
    uint32_t counts[DECOMP_MAX_REGS];
    uint32_t i;
    uint32_t k;
    memset(counts, 0, sizeof(counts));

    for (i = 0u; i < ctx->stmt_count; i += 1u) {
        if (ctx->stmts[i].kind == STMT_ASSIGN) {
            for (k = 0u; k < ctx->stmts[i].lhs_len; k += 1u) {
                uint32_t le = ctx->stmts[i].lhs[k];
                if (le < ctx->expr_count && ctx->exprs[le].kind == EXPR_IDENT && ctx->exprs[le].is_slot_var != 0) {
                    if (ctx->exprs[le].slot_id < (uint32_t)DECOMP_MAX_REGS) {
                        counts[ctx->exprs[le].slot_id] += 1u;
                    }
                }
            }
        }
    }
    for (i = 0u; i < root_blk->count; i += 1u) {
        const Stmt *st;
        const Expr *le;
        const Expr *re;
        const Expr *ce;
        const Expr *ae;
        char cand[LUAC_NAME_MAX];
        size_t j;
        if (root_blk->stmt_ids[i] >= ctx->stmt_count) {
            continue;
        }
        st = &ctx->stmts[root_blk->stmt_ids[i]];
        if (st->kind != STMT_ASSIGN || st->is_local == 0 || st->lhs_len != 1u || st->rhs_len != 1u) {
            continue;
        }
        if (st->lhs[0] >= ctx->expr_count || st->rhs[0] >= ctx->expr_count) {
            continue;
        }
        le = &ctx->exprs[st->lhs[0]];
        re = &ctx->exprs[st->rhs[0]];
        if (le->kind != EXPR_IDENT || le->is_slot_var == 0 || re->kind != EXPR_CALL || re->list_len != 1u) {
            continue;
        }
        if (le->slot_id >= (uint32_t)DECOMP_MAX_REGS || counts[le->slot_id] != 1u) {
            continue;
        }
        if (re->left >= ctx->expr_count || re->list[0] >= ctx->expr_count) {
            continue;
        }
        ce = &ctx->exprs[re->left];
        ae = &ctx->exprs[re->list[0]];
        if (ce->kind != EXPR_STR || ce->is_literal_ident == 0 || ce->str_len != 7u || memcmp(ce->str_ptr, "require", 7u) != 0) {
            continue;
        }
        if (ae->kind != EXPR_STR || ae->str_len == 0u || ae->str_len >= sizeof(cand)) {
            continue;
        }
        for (j = 0u; j < ae->str_len; j += 1u) {
            uint8_t c = ae->str_ptr[j];
            cand[j] = (c == (uint8_t)'.' || c == (uint8_t)'-') ? '_' : (char)c;
        }
        cand[ae->str_len] = '\0';
        if (is_valid_lua_ident((const uint8_t *)cand, ae->str_len) != 0 &&
            is_global_used(ctx->pt, cand) == 0 && is_name_taken(ctx, cand, le->slot_id) == 0) {
            copy_name(ctx->slot_names[le->slot_id], sizeof(ctx->slot_names[le->slot_id]), cand);
        }
    }
    for (i = 0u; i < ctx->expr_count; i += 1u) {
        if (ctx->exprs[i].kind == EXPR_IDENT && ctx->exprs[i].is_slot_var != 0) {
            uint32_t slot = ctx->exprs[i].slot_id;
            if (slot < (uint32_t)DECOMP_MAX_REGS) {
                copy_name(ctx->exprs[i].ident, sizeof(ctx->exprs[i].ident), ctx->slot_names[slot]);
            }
        }
    }
}

static int expr_prec(const Expr *e)
{
    if (e->kind == EXPR_BINARY) {
        if (e->binop == BINOP_OR) {
            return 1;
        }
        if (e->binop == BINOP_AND) {
            return 2;
        }
        if (e->binop >= BINOP_LT && e->binop <= BINOP_NE) {
            return 3;
        }
        if (e->binop == BINOP_CAT) {
            return 4;
        }
        if (e->binop == BINOP_ADD || e->binop == BINOP_SUB) {
            return 5;
        }
        if (e->binop >= BINOP_MUL && e->binop <= BINOP_MOD) {
            return 6;
        }
        return 8;
    }
    return e->kind == EXPR_UNARY ? 7 : 9;
}

static const char *binop_str(enum BinaryOpKind op)
{
    static const char *const ops[15] = {
        " or ", " and ", " < ", " <= ", " > ", " >= ", " == ", " ~= ",
        " .. ", " + ", " - ", " * ", " / ", " % ", " ^ "
    };
    return ((unsigned)op < 15u) ? ops[(unsigned)op] : " ? ";
}

static int is_simple_pure(const DecompCtx *ctx, uint32_t eid, uint32_t depth)
{
    const Expr *e;
    if (eid >= ctx->expr_count || depth > 16u) {
        return 0;
    }
    e = &ctx->exprs[eid];
    if (e->kind == EXPR_IDENT) {
        return 1;
    }
    if (e->kind == EXPR_STR && e->is_literal_ident != 0 && is_valid_lua_ident(e->str_ptr, e->str_len) != 0) {
        return 1;
    }
    if (e->kind == EXPR_INDEX && e->right < ctx->expr_count && ctx->exprs[e->right].kind == EXPR_STR &&
        is_valid_lua_ident(ctx->exprs[e->right].str_ptr, ctx->exprs[e->right].str_len) != 0) {
        return is_simple_pure(ctx, e->left, depth + 1u);
    }
    return 0;
}

static int exprs_eq(const DecompCtx *ctx, uint32_t aid, uint32_t bid, uint32_t depth)
{
    const Expr *a;
    const Expr *b;
    if (aid >= ctx->expr_count || bid >= ctx->expr_count || depth > 16u) {
        return 0;
    }
    a = &ctx->exprs[aid];
    b = &ctx->exprs[bid];
    if (a->kind != b->kind) {
        return 0;
    }
    if (a->kind == EXPR_IDENT) {
        return strcmp(a->ident, b->ident) == 0 ? 1 : 0;
    }
    if (a->kind == EXPR_STR) {
        return (a->is_literal_ident == b->is_literal_ident && a->str_len == b->str_len &&
                memcmp(a->str_ptr, b->str_ptr, a->str_len) == 0) ? 1 : 0;
    }
    if (a->kind == EXPR_INDEX) {
        return (exprs_eq(ctx, a->left, b->left, depth + 1u) != 0 && exprs_eq(ctx, a->right, b->right, depth + 1u) != 0) ? 1 : 0;
    }
    return 0;
}

static int is_dotted_name(const DecompCtx *ctx, uint32_t eid, int is_local)
{
    const Expr *e;
    if (eid >= ctx->expr_count) {
        return 0;
    }
    e = &ctx->exprs[eid];
    if (e->kind == EXPR_IDENT) {
        return is_valid_lua_ident((const uint8_t *)e->ident, strlen(e->ident));
    }
    if (is_local != 0) {
        return 0;
    }
    if (e->kind == EXPR_STR && e->is_literal_ident != 0 && is_valid_lua_ident(e->str_ptr, e->str_len) != 0) {
        return 1;
    }
    return e->kind == EXPR_INDEX ? is_simple_pure(ctx, eid, 0u) : 0;
}

static int table_is_multiline(const DecompCtx *ctx, const Expr *e)
{
    uint32_t i;
    size_t rough = 2u;
    if (e->tentry_len > (uint32_t)DECOMP_TABLE_MULTILINE_LEN) {
        return 1;
    }
    for (i = 0u; i < e->tentry_len; i += 1u) {
        uint32_t ve = e->tentries[i].val_expr;
        if (ve < ctx->expr_count) {
            enum ExprKind k = ctx->exprs[ve].kind;
            if (k == EXPR_TABLE || k == EXPR_FUNC) {
                return 1;
            }
            rough += (k == EXPR_STR) ? (ctx->exprs[ve].str_len + 4u) : 10u;
        }
        if (e->tentries[i].has_key != 0) {
            rough += 12u;
        }
        if (rough > 90u) {
            return 1;
        }
    }
    return 0;
}

static void emit_func_sig(const LjProto *pt, StrBuf *sb)
{
    uint32_t p;
    sb_append_char(sb, '(');
    for (p = 0u; p < (uint32_t)pt->numparams; p += 1u) {
        if (p > 0u) {
            sb_append_str(sb, ", ");
        }
        sb_append_char(sb, 'a');
        sb_append_u32(sb, p);
    }
    if ((pt->flags & (uint8_t)LJ_PROTO_VARARG) != 0u) {
        if (pt->numparams > 0u) {
            sb_append_str(sb, ", ");
        }
        sb_append_str(sb, "...");
    }
    sb_append_str(sb, ")\n");
}

static void emit_expr(const DecompCtx *ctx, uint32_t eid, int min_prec, StrBuf *sb, uint32_t indent, DecompStats *dstats);

static int is_lua_prefix_expr(const Expr *e)
{
    if (e->kind == EXPR_IDENT || e->kind == EXPR_INDEX || e->kind == EXPR_CALL) {
        return 1;
    }
    return (e->kind == EXPR_STR && e->is_literal_ident != 0 && is_valid_lua_ident(e->str_ptr, e->str_len) != 0) ? 1 : 0;
}

static void emit_prefix_expr(const DecompCtx *ctx, uint32_t eid, StrBuf *sb, uint32_t indent, DecompStats *dstats)
{
    if (eid < ctx->expr_count && is_lua_prefix_expr(&ctx->exprs[eid]) == 0) {
        sb_append_char(sb, '(');
        emit_expr(ctx, eid, 0, sb, indent, dstats);
        sb_append_char(sb, ')');
        return;
    }
    emit_expr(ctx, eid, 9, sb, indent, dstats);
}

static void emit_expr(const DecompCtx *ctx, uint32_t eid, int min_prec, StrBuf *sb, uint32_t indent, DecompStats *dstats)
{
    const Expr *e;
    int prec;
    uint32_t i;
    int dec = ctx->opts != NULL ? ctx->opts->decode_cp1251 : 1;

    if (eid >= ctx->expr_count) {
        sb_append_str(sb, "nil");
        return;
    }
    e = &ctx->exprs[eid];
    prec = expr_prec(e);
    if (prec < min_prec) {
        sb_append_char(sb, '(');
    }

    switch (e->kind) {
        case EXPR_NIL:
            sb_append_str(sb, "nil");
            break;
        case EXPR_BOOL:
            sb_append_str(sb, e->bool_val != 0 ? "true" : "false");
            break;
        case EXPR_INT:
            sb_append_i64(sb, e->int_val);
            break;
        case EXPR_DBL:
            sb_append_dbl(sb, e->dbl_val);
            break;
        case EXPR_CDATA:
            sb_append_hex_u64(sb, e->u64_val);
            sb_append_str(sb, "LL");
            break;
        case EXPR_STR:
            if (e->is_literal_ident != 0 && is_valid_lua_ident(e->str_ptr, e->str_len) != 0) {
                sb_append_n(sb, (const char *)e->str_ptr, e->str_len);
            } else if (e->is_literal_ident != 0) {
                sb_append_str(sb, "_G[");
                sb_append_lua_str_ex(sb, e->str_ptr, e->str_len, dec);
                sb_append_char(sb, ']');
            } else {
                sb_append_lua_str_ex(sb, e->str_ptr, e->str_len, dec);
            }
            break;
        case EXPR_IDENT:
            sb_append_str(sb, e->ident);
            break;
        case EXPR_VARG:
            sb_append_str(sb, "...");
            break;
        case EXPR_UNARY:
            sb_append_str(sb, e->unop == UNOP_NOT ? "not " : (e->unop == UNOP_NEG ? "-" : "#"));
            emit_expr(ctx, e->left, 7, sb, indent, dstats);
            break;
        case EXPR_BINARY: {
            int ra = (e->binop == BINOP_CAT || e->binop == BINOP_POW) ? 1 : 0;
            emit_expr(ctx, e->left, ra != 0 ? (prec + 1) : prec, sb, indent, dstats);
            sb_append_str(sb, binop_str(e->binop));
            emit_expr(ctx, e->right, ra != 0 ? prec : (prec + 1), sb, indent, dstats);
            break;
        }
        case EXPR_INDEX:
            emit_prefix_expr(ctx, e->left, sb, indent, dstats);
            if (e->right < ctx->expr_count && ctx->exprs[e->right].kind == EXPR_STR &&
                is_valid_lua_ident(ctx->exprs[e->right].str_ptr, ctx->exprs[e->right].str_len) != 0) {
                sb_append_char(sb, '.');
                sb_append_n(sb, (const char *)ctx->exprs[e->right].str_ptr, ctx->exprs[e->right].str_len);
            } else {
                sb_append_char(sb, '[');
                emit_expr(ctx, e->right, 0, sb, indent, dstats);
                sb_append_char(sb, ']');
            }
            break;
        case EXPR_TABLE: {
            int ml = table_is_multiline(ctx, e);
            if (dstats != NULL) {
                dstats->total_tables += 1u;
            }
            if (e->tentry_len == 0u) {
                sb_append_str(sb, "{}");
                break;
            }
            sb_append_char(sb, '{');
            if (ml != 0) {
                sb_append_char(sb, '\n');
            }
            for (i = 0u; i < e->tentry_len; i += 1u) {
                uint32_t ei = ml != 0 ? (indent + 1u) : indent;
                if (ml != 0) {
                    sb_append_indent(sb, ei);
                } else if (i > 0u) {
                    sb_append_str(sb, ", ");
                }
                if (e->tentries[i].has_key != 0) {
                    uint32_t ke = e->tentries[i].key_expr;
                    if (ke < ctx->expr_count && ctx->exprs[ke].kind == EXPR_STR &&
                        is_valid_lua_ident(ctx->exprs[ke].str_ptr, ctx->exprs[ke].str_len) != 0) {
                        sb_append_n(sb, (const char *)ctx->exprs[ke].str_ptr, ctx->exprs[ke].str_len);
                        sb_append_str(sb, " = ");
                    } else {
                        sb_append_char(sb, '[');
                        emit_expr(ctx, ke, 0, sb, ei, dstats);
                        sb_append_str(sb, "] = ");
                    }
                }
                emit_expr(ctx, e->tentries[i].val_expr, 0, sb, ei, dstats);
                if (ml != 0) {
                    sb_append_str(sb, ",\n");
                }
            }
            if (ml != 0) {
                sb_append_indent(sb, indent);
            }
            sb_append_char(sb, '}');
            break;
        }
        case EXPR_CALL: {
            uint32_t astart = 0u;
            int is_m = 0;
            if (e->left < ctx->expr_count && ctx->exprs[e->left].kind == EXPR_INDEX && e->list_len >= 1u) {
                const Expr *ie = &ctx->exprs[e->left];
                if (ie->right < ctx->expr_count && ctx->exprs[ie->right].kind == EXPR_STR &&
                    is_valid_lua_ident(ctx->exprs[ie->right].str_ptr, ctx->exprs[ie->right].str_len) != 0 &&
                    is_simple_pure(ctx, ie->left, 0u) != 0 && exprs_eq(ctx, ie->left, e->list[0], 0u) != 0) {
                    is_m = 1;
                    astart = 1u;
                    emit_prefix_expr(ctx, ie->left, sb, indent, dstats);
                    sb_append_char(sb, ':');
                    sb_append_n(sb, (const char *)ctx->exprs[ie->right].str_ptr, ctx->exprs[ie->right].str_len);
                    if (dstats != NULL) {
                        dstats->total_method_calls += 1u;
                    }
                }
            }
            if (is_m == 0) {
                emit_prefix_expr(ctx, e->left, sb, indent, dstats);
            }
            sb_append_char(sb, '(');
            for (i = astart; i < e->list_len; i += 1u) {
                if (i > astart) {
                    sb_append_str(sb, ", ");
                }
                emit_expr(ctx, e->list[i], 0, sb, indent, dstats);
            }
            sb_append_char(sb, ')');
            break;
        }
        case EXPR_FUNC:
            if (e->proto_id < (uint32_t)ctx->prog->proto_count) {
                emit_proto_lua(ctx->prog, &ctx->prog->protos[e->proto_id], ctx->opts, sb, indent, 1, dstats, ctx);
            } else {
                sb_append_str(sb, "function() end");
            }
            break;
    }

    if (prec < min_prec) {
        sb_append_char(sb, ')');
    }
}

static uint32_t wm_xorshift32(uint32_t *state)
{
    uint32_t x = *state;
    if (x == 0u) {
        x = 0x9E3779B9u;
    }
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    *state = x;
    return x;
}

static const char *path_basename(const char *path)
{
    const char *base = path;
    const char *p = path;
    while (*p != '\0') {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
        p += 1;
    }
    return base;
}

static void emit_inline_watermark(StrBuf *sb, uint32_t *rng)
{
    static const char *const lines[] = {
        "-- [luajit-decomp] " LUAC_DECOMP_REPO_URL "\n",
        "-- [luajit-decomp] Telegram: " LUAC_DECOMP_TG_URL "\n",
        "-- [luajit-decomp] Reconstructed by " LUAC_DECOMP_AUTHOR " | " LUAC_DECOMP_TG_URL "\n",
        "-- [luajit-decomp] More tools & updates: " LUAC_DECOMP_TG_URL "\n",
        "-- [luajit-decomp] Source: " LUAC_DECOMP_REPO_URL "\n",
        "-- [luajit-decomp] Contact: " LUAC_DECOMP_CONTACT " | " LUAC_DECOMP_REPO_URL "\n"
    };
    uint32_t idx = wm_xorshift32(rng) % (uint32_t)(sizeof(lines) / sizeof(lines[0]));
    sb_append_str(sb, lines[idx]);
}

void emit_lua_header(StrBuf *sb, const char *in_path, const LjProgram *prog, size_t dead_blocks, int add_watermarks)
{
    uint32_t minor = prog->header.luajit.version == 1u ? 0u : 1u;
    if (add_watermarks != 0) {
        sb_append_str(sb, "-- ============================================================================\n");
        sb_append_str(sb, "-- Decompiled with luajit-decomp v" LUAC_DECOMP_VERSION "\n");
        sb_append_str(sb, "-- Author   : " LUAC_DECOMP_AUTHOR "\n");
        sb_append_str(sb, "-- GitHub   : " LUAC_DECOMP_REPO_URL "\n");
        sb_append_str(sb, "-- Telegram : " LUAC_DECOMP_TG_URL "\n");
        sb_append_str(sb, "-- Contact  : " LUAC_DECOMP_CONTACT "\n");
        sb_append_str(sb, "-- Format   : LuaJIT 2.");
        sb_append_u32(sb, minor);
        sb_append_str(sb, " (protos=");
        sb_append_u32(sb, (uint32_t)prog->proto_count);
        sb_append_str(sb, ", flags=");
        sb_append_hex_u64(sb, (uint64_t)prog->header.luajit.flags);
        sb_append_str(sb, ", dead_blocks=");
        sb_append_u32(sb, (uint32_t)dead_blocks);
        sb_append_str(sb, ")\n");
        sb_append_str(sb, "-- Source   : ");
        sb_append_str(sb, path_basename(in_path));
        sb_append_str(sb, " (");
        sb_append_u32(sb, (uint32_t)prog->header.file_size);
        sb_append_str(sb, " bytes)\n");
        sb_append_str(sb, "-- Note     : Reconstructed bytecode; local names and comments are inferred.\n");
        sb_append_str(sb, "-- ============================================================================\n");
    }
    sb_append_str(sb, "-- Decompiled from LuaJIT 2.");
    sb_append_u32(sb, minor);
    sb_append_str(sb, " bytecode\n");
}

void emit_lua_footer(StrBuf *sb, const LjProgram *prog, const DecompStats *ds)
{
    sb_append_str(sb, "\n-- ============================================================================\n");
    sb_append_str(sb, "-- End of decompiled output\n");
    sb_append_str(sb, "-- Tool     : luajit-decomp v" LUAC_DECOMP_VERSION " by " LUAC_DECOMP_AUTHOR "\n");
    sb_append_str(sb, "-- GitHub   : " LUAC_DECOMP_REPO_URL "\n");
    sb_append_str(sb, "-- Telegram : " LUAC_DECOMP_TG_URL "\n");
    sb_append_str(sb, "-- Contact  : " LUAC_DECOMP_CONTACT "\n");
    sb_append_str(sb, "-- Stats    : protos=");
    sb_append_u32(sb, ds->protos_unique);
    sb_append_char(sb, '/');
    sb_append_u32(sb, (uint32_t)prog->proto_count);
    sb_append_str(sb, ", stmts=");
    sb_append_i64(sb, (int64_t)ds->total_stmts);
    sb_append_str(sb, ", dead_blocks_skipped=");
    sb_append_i64(sb, (int64_t)ds->total_dead_blocks);
    sb_append_str(sb, ", failed=");
    sb_append_u32(sb, ds->protos_failed);
    sb_append_str(sb, "\n");
    sb_append_str(sb, "-- ============================================================================\n");
}

static void emit_block(const DecompCtx *ctx, const StmtBlock *blk, StrBuf *sb, uint32_t indent, DecompStats *dstats)
{
    uint32_t i;
    int prev_func = 0;
    int wm_active = (indent == 0u && ctx->proto_depth == 0u && ctx->opts != NULL && ctx->opts->add_watermarks != 0) ? 1 : 0;
    uint32_t wm_rng = (ctx->pt->sizebc ^ ((uint32_t)ctx->prog->proto_count * 2654435761u)) | 1u;
    uint32_t wm_seen = 0u;
    uint32_t wm_next = wm_active != 0 ? (6u + (wm_xorshift32(&wm_rng) % 10u)) : 0u;

    for (i = 0u; i < blk->count; i += 1u) {
        int wm_skip_stmt = 0;
        const Stmt *st;
        uint32_t k;
        if (blk->stmt_ids[i] >= ctx->stmt_count) {
            continue;
        }
        st = &ctx->stmts[blk->stmt_ids[i]];
        if (st->kind == STMT_LABEL && st->label_pc < ctx->pt->sizebc && ctx->label_used[st->label_pc] == 0u) {
            if (dstats != NULL) {
                dstats->total_removed_labels += 1u;
            }
            continue;
        }
        if (dstats != NULL) {
            dstats->total_stmts += 1u;
        }

        switch (st->kind) {
            case STMT_ASSIGN: {
                int named_fn = (st->lhs_len == 1u && st->rhs_len == 1u && st->rhs[0] < ctx->expr_count &&
                                ctx->exprs[st->rhs[0]].kind == EXPR_FUNC && is_dotted_name(ctx, st->lhs[0], st->is_local) != 0) ? 1 : 0;
                if (named_fn != 0) {
                    uint32_t fid = ctx->exprs[st->rhs[0]].proto_id;
                    if (indent == 0u && i > 0u && prev_func == 0) {
                        sb_append_char(sb, '\n');
                    }
                    sb_append_indent(sb, indent);
                    if (st->is_local != 0) {
                        sb_append_str(sb, "local ");
                    }
                    sb_append_str(sb, "function ");
                    emit_expr(ctx, st->lhs[0], 0, sb, indent, dstats);
                    if (fid < (uint32_t)ctx->prog->proto_count) {
                        emit_func_sig(&ctx->prog->protos[fid], sb);
                        emit_proto_lua(ctx->prog, &ctx->prog->protos[fid], ctx->opts, sb, indent + 1u, 0, dstats, ctx);
                        sb_append_indent(sb, indent);
                        sb_append_str(sb, "end\n");
                    } else {
                        sb_append_str(sb, "() end\n");
                    }
                    if (indent == 0u) {
                        sb_append_char(sb, '\n');
                    }
                    prev_func = 1;
                    wm_skip_stmt = 1;
                    break;
                }
                prev_func = 0;
                sb_append_indent(sb, indent);
                if (st->is_local != 0) {
                    sb_append_str(sb, "local ");
                }
                for (k = 0u; k < st->lhs_len; k += 1u) {
                    if (k > 0u) {
                        sb_append_str(sb, ", ");
                    }
                    emit_expr(ctx, st->lhs[k], 0, sb, indent, dstats);
                }
                if (st->rhs_len > 0u) {
                    sb_append_str(sb, " = ");
                    for (k = 0u; k < st->rhs_len; k += 1u) {
                        if (k > 0u) {
                            sb_append_str(sb, ", ");
                        }
                        emit_expr(ctx, st->rhs[k], 0, sb, indent, dstats);
                    }
                }
                sb_append_char(sb, '\n');
                break;
            }
            case STMT_CALL:
                prev_func = 0;
                sb_append_indent(sb, indent);
                emit_expr(ctx, st->expr, 0, sb, indent, dstats);
                sb_append_char(sb, '\n');
                break;
            case STMT_RETURN:
                prev_func = 0;
                sb_append_indent(sb, indent);
                sb_append_str(sb, "return");
                if (st->rhs_len > 0u) {
                    sb_append_char(sb, ' ');
                    for (k = 0u; k < st->rhs_len; k += 1u) {
                        if (k > 0u) {
                            sb_append_str(sb, ", ");
                        }
                        emit_expr(ctx, st->rhs[k], 0, sb, indent, dstats);
                    }
                }
                sb_append_char(sb, '\n');
                break;
            case STMT_BREAK:
                prev_func = 0;
                sb_append_indent(sb, indent);
                sb_append_str(sb, "break\n");
                break;
            case STMT_GOTO:
                prev_func = 0;
                if (dstats != NULL) {
                    dstats->total_gotos += 1u;
                }
                sb_append_indent(sb, indent);
                sb_append_str(sb, "goto L_");
                sb_append_u32(sb, st->jump_pc);
                sb_append_char(sb, '\n');
                wm_skip_stmt = 1;
                break;
            case STMT_LABEL:
                prev_func = 0;
                if (dstats != NULL) {
                    dstats->total_labels += 1u;
                }
                sb_append_indent(sb, indent);
                sb_append_str(sb, "::L_");
                sb_append_u32(sb, st->label_pc);
                sb_append_str(sb, "::\n");
                wm_skip_stmt = 1;
                break;
            case STMT_IF: {
                const Stmt *cur = st;
                prev_func = 0;
                if (dstats != NULL) {
                    dstats->total_ifs += 1u;
                }
                sb_append_indent(sb, indent);
                sb_append_str(sb, "if ");
                emit_expr(ctx, cur->expr, 0, sb, indent, dstats);
                sb_append_str(sb, " then\n");
                emit_block(ctx, &cur->block_a, sb, indent + 1u, dstats);
                while (cur->block_b.count == 1u && cur->block_b.stmt_ids[0] < ctx->stmt_count &&
                       ctx->stmts[cur->block_b.stmt_ids[0]].kind == STMT_IF) {
                    cur = &ctx->stmts[cur->block_b.stmt_ids[0]];
                    sb_append_indent(sb, indent);
                    sb_append_str(sb, "elseif ");
                    emit_expr(ctx, cur->expr, 0, sb, indent, dstats);
                    sb_append_str(sb, " then\n");
                    emit_block(ctx, &cur->block_a, sb, indent + 1u, dstats);
                }
                if (cur->block_b.count > 0u) {
                    sb_append_indent(sb, indent);
                    sb_append_str(sb, "else\n");
                    emit_block(ctx, &cur->block_b, sb, indent + 1u, dstats);
                }
                sb_append_indent(sb, indent);
                sb_append_str(sb, "end\n");
                break;
            }
            case STMT_WHILE:
                prev_func = 0;
                if (dstats != NULL) {
                    dstats->total_whiles += 1u;
                }
                sb_append_indent(sb, indent);
                sb_append_str(sb, "while ");
                emit_expr(ctx, st->expr, 0, sb, indent, dstats);
                sb_append_str(sb, " do\n");
                emit_block(ctx, &st->block_a, sb, indent + 1u, dstats);
                sb_append_indent(sb, indent);
                sb_append_str(sb, "end\n");
                break;
            case STMT_REPEAT:
                prev_func = 0;
                if (dstats != NULL) {
                    dstats->total_repeats += 1u;
                }
                sb_append_indent(sb, indent);
                sb_append_str(sb, "repeat\n");
                emit_block(ctx, &st->block_a, sb, indent + 1u, dstats);
                sb_append_indent(sb, indent);
                sb_append_str(sb, "until ");
                emit_expr(ctx, st->expr, 0, sb, indent, dstats);
                sb_append_char(sb, '\n');
                break;
            case STMT_FOR_NUM: {
                int omit_step;
                if (st->rhs_len < 2u) {
                    break;
                }
                omit_step = (st->rhs_len >= 3u && st->rhs[2] < ctx->expr_count &&
                                 ctx->exprs[st->rhs[2]].kind == EXPR_INT && ctx->exprs[st->rhs[2]].int_val == 1) ? 1 : 0;
                prev_func = 0;
                if (dstats != NULL) {
                    dstats->total_for_nums += 1u;
                }
                sb_append_indent(sb, indent);
                sb_append_str(sb, "for ");
                if (st->loop_var_slot < (uint32_t)DECOMP_MAX_REGS) {
                    sb_append_str(sb, ctx->slot_names[st->loop_var_slot]);
                } else {
                    sb_append_str(sb, "v_loop");
                }
                sb_append_str(sb, " = ");
                emit_expr(ctx, st->rhs[0], 0, sb, indent, dstats);
                sb_append_str(sb, ", ");
                emit_expr(ctx, st->rhs[1], 0, sb, indent, dstats);
                if (omit_step == 0 && st->rhs_len >= 3u) {
                    sb_append_str(sb, ", ");
                    emit_expr(ctx, st->rhs[2], 0, sb, indent, dstats);
                }
                sb_append_str(sb, " do\n");
                emit_block(ctx, &st->block_a, sb, indent + 1u, dstats);
                sb_append_indent(sb, indent);
                sb_append_str(sb, "end\n");
                break;
            }
            case STMT_FOR_GEN:
                prev_func = 0;
                if (dstats != NULL) {
                    dstats->total_for_gens += 1u;
                }
                sb_append_indent(sb, indent);
                sb_append_str(sb, "for ");
                for (k = 0u; k < st->var_count; k += 1u) {
                    uint32_t vs = st->var_names_idx[k];
                    if (k > 0u) {
                        sb_append_str(sb, ", ");
                    }
                    if (vs < (uint32_t)DECOMP_MAX_REGS) {
                        sb_append_str(sb, ctx->slot_names[vs]);
                    } else {
                        sb_append_str(sb, "v_it");
                    }
                }
                sb_append_str(sb, " in ");
                for (k = 0u; k < st->rhs_len; k += 1u) {
                    if (k > 0u) {
                        sb_append_str(sb, ", ");
                    }
                    emit_expr(ctx, st->rhs[k], 0, sb, indent, dstats);
                }
                sb_append_str(sb, " do\n");
                emit_block(ctx, &st->block_a, sb, indent + 1u, dstats);
                sb_append_indent(sb, indent);
                sb_append_str(sb, "end\n");
                break;
        }

        if (wm_active != 0 && wm_skip_stmt == 0 && st->kind != STMT_RETURN && i + 1u < blk->count) {
            wm_seen += 1u;
            if (wm_seen >= wm_next) {
                emit_inline_watermark(sb, &wm_rng);
                wm_next = wm_seen + 6u + (wm_xorshift32(&wm_rng) % 10u);
            }
        }
    }
}

void emit_proto_lua(const LjProgram *prog, const LjProto *pt, const DecompOptions *opts, StrBuf *sb,
                    uint32_t indent, int as_anonymous, DecompStats *dstats, const DecompCtx *parent_ctx)
{
    DecompCtx ctx;
    StmtBlock root_blk;
    RegSet outer_decl;
    uint8_t *prev_need_label = NULL;
    size_t bc_alloc = pt->sizebc > 0u ? (size_t)pt->sizebc : 1u;
    uint32_t j;

    memset(&ctx, 0, sizeof(ctx));
    memset(&root_blk, 0, sizeof(root_blk));
    regset_clear(&outer_decl);
    ctx.prog = prog;
    ctx.pt = pt;
    ctx.opts = opts;
    ctx.proto_depth = parent_ctx != NULL ? (parent_ctx->proto_depth + 1u) : 0u;
    if (ctx.proto_depth > (uint32_t)DECOMP_MAX_PROTO_DEPTH) {
        ctx.err = 1;
        goto cleanup;
    }
    ctx.need_label = (uint8_t *)calloc(bc_alloc, sizeof(uint8_t));
    ctx.label_used = (uint8_t *)calloc(bc_alloc, sizeof(uint8_t));
    prev_need_label = (uint8_t *)calloc(bc_alloc, sizeof(uint8_t));
    if (ctx.need_label == NULL || ctx.label_used == NULL || prev_need_label == NULL || proto_cfg_build(prog, pt, &ctx.cfg) != 0) {
        ctx.err = 1;
        goto cleanup;
    }

    init_names(&ctx, parent_ctx);
    init_reg_state(&ctx);
    decompile_region(&ctx, 0u, pt->sizebc, DECOMP_NONE_ID, &root_blk);

    if (ctx.err == 0) {
        for (uint32_t pass = 0u; pass < 4u; pass += 1u) {
            int added = 0;
            for (j = 0u; j < pt->sizebc; j += 1u) {
                if (ctx.need_label[j] != prev_need_label[j]) { added = 1; prev_need_label[j] = ctx.need_label[j]; }
            }
            if (added == 0) break;
            stmt_block_free(&root_blk);
            decomp_ctx_reset_ir(&ctx);
            init_reg_state(&ctx);
            decompile_region(&ctx, 0u, pt->sizebc, DECOMP_NONE_ID, &root_blk);
            if (ctx.err != 0) break;
        }
    }

    if (ctx.err != 0) {
        if (dstats != NULL) {
            dstats->protos_failed += 1u;
        }
        sb_append_str(sb, as_anonymous != 0 ? "function() --[[ decompile error ]] end" : "--[[ decompile error ]]\n");
        goto cleanup;
    }

    if (dstats != NULL) {
        dstats->protos_emit_calls += 1u;
        if (dstats->proto_visited != NULL && (size_t)pt->id < dstats->proto_visited_len && dstats->proto_visited[pt->id] == 0u) {
            dstats->proto_visited[pt->id] = 1u;
            dstats->protos_unique += 1u;
            dstats->total_dead_blocks += (uint64_t)ctx.cfg.dead_block_count;
        }
    }

    if (root_blk.count > 0u) {
        uint32_t last_sid = root_blk.stmt_ids[root_blk.count - 1u];
        if (last_sid < ctx.stmt_count && ctx.stmts[last_sid].kind == STMT_RETURN && ctx.stmts[last_sid].rhs_len == 0u) {
            root_blk.count -= 1u;
        }
    }

    simplify_bool_assigns(&ctx, &root_blk, dstats);
    for (j = 0u; j < (uint32_t)pt->numparams && j < (uint32_t)DECOMP_MAX_REGS; j += 1u) {
        regset_set(&outer_decl, j);
    }
    fix_block_scoping(&ctx, &root_blk, &outer_decl, NULL, 0u, dstats);
    assign_require_names(&ctx, &root_blk);
    collect_used_labels_block(&ctx, &root_blk);

    if (as_anonymous != 0) {
        sb_append_str(sb, "function");
        emit_func_sig(pt, sb);
        emit_block(&ctx, &root_blk, sb, indent + 1u, dstats);
        sb_append_indent(sb, indent);
        sb_append_str(sb, "end");
    } else {
        emit_block(&ctx, &root_blk, sb, indent, dstats);
    }

cleanup:
    free(prev_need_label);
    stmt_block_free(&root_blk);
    decomp_ctx_free(&ctx);
}

void print_safe_line_slice(const char *text, size_t len, uint32_t start_line, uint32_t max_lines)
{
    size_t pos = 0u;
    uint32_t line_no = 1u;
    uint32_t printed = 0u;
    while (pos < len && printed < max_lines) {
        size_t end = pos;
        while (end < len && text[end] != '\n') {
            end += 1u;
        }
        if (line_no >= start_line) {
            size_t show = (end - pos) > (size_t)LUAC_STR_ESCAPE_LIMIT ? (size_t)LUAC_STR_ESCAPE_LIMIT : (end - pos);
            size_t i;
            printf("  %4u | ", (unsigned)line_no);
            for (i = 0u; i < show; i += 1u) {
                uint8_t ch = (uint8_t)text[pos + i];
                if (ch >= 0x20u && ch <= 0x7Eu) {
                    printf("%c", (int)ch);
                } else {
                    printf("\\x%02X", (unsigned)ch);
                }
            }
            if ((end - pos) > show) {
                printf(" ... (+%zu chars)", (end - pos) - show);
            }
            printf("\n");
            printed += 1u;
        }
        pos = end < len ? (end + 1u) : end;
        line_no += 1u;
    }
}

uint32_t count_text_lines(const char *text, size_t len)
{
    size_t i;
    uint32_t lines = 0u;
    for (i = 0u; i < len; i += 1u) {
        if (text[i] == '\n') {
            lines += 1u;
        }
    }
    return lines;
}
