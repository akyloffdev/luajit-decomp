#include "lj_ir.h"

static int ir_next_cap(uint32_t cur_cap, uint32_t init_cap, size_t elem_size, uint32_t *out_cap)
{
    size_t max_elems;
    uint32_t max_cap;
    uint32_t next_cap;
    if (elem_size == 0u || cur_cap > UINT32_MAX / 2u) {
        return 0;
    }
    max_elems = SIZE_MAX / elem_size;
    max_cap = max_elems > (size_t)UINT32_MAX ? UINT32_MAX : (uint32_t)max_elems;
    next_cap = cur_cap == 0u ? init_cap : (cur_cap * 2u);
    if (next_cap > max_cap) {
        return 0;
    }
    *out_cap = next_cap;
    return 1;
}

void stmt_block_free(StmtBlock *blk)
{
    free(blk->stmt_ids);
    blk->stmt_ids = NULL;
    blk->count = 0u;
    blk->cap = 0u;
}

void stmt_block_push(DecompCtx *ctx, StmtBlock *blk, uint32_t sid)
{
    if (ctx->err != 0 || sid == DECOMP_NONE_ID) {
        return;
    }
    if (blk->count == blk->cap) {
        uint32_t new_cap = 0u;
        if (ir_next_cap(blk->cap, 8u, sizeof(uint32_t), &new_cap) == 0) {
            ctx->err = 1;
            return;
        }
        uint32_t *arr = (uint32_t *)realloc(blk->stmt_ids, (size_t)new_cap * sizeof(uint32_t));
        if (arr == NULL) {
            ctx->err = 1;
            return;
        }
        blk->stmt_ids = arr;
        blk->cap = new_cap;
    }
    blk->stmt_ids[blk->count] = sid;
    blk->count += 1u;
}

void decomp_ctx_reset_ir(DecompCtx *ctx)
{
    uint32_t i;
    for (i = 0u; i < ctx->expr_count; i += 1u) {
        free(ctx->exprs[i].list);
        ctx->exprs[i].list = NULL;
        free(ctx->exprs[i].tentries);
        ctx->exprs[i].tentries = NULL;
    }
    for (i = 0u; i < ctx->stmt_count; i += 1u) {
        free(ctx->stmts[i].lhs);
        ctx->stmts[i].lhs = NULL;
        free(ctx->stmts[i].rhs);
        ctx->stmts[i].rhs = NULL;
        free(ctx->stmts[i].var_names_idx);
        ctx->stmts[i].var_names_idx = NULL;
        stmt_block_free(&ctx->stmts[i].block_a);
        stmt_block_free(&ctx->stmts[i].block_b);
    }
    ctx->expr_count = 0u;
    ctx->stmt_count = 0u;
}

void decomp_ctx_free(DecompCtx *ctx)
{
    decomp_ctx_reset_ir(ctx);
    free(ctx->exprs);
    free(ctx->stmts);
    free(ctx->need_label);
    free(ctx->label_used);
    proto_cfg_free(&ctx->cfg);
    memset(ctx, 0, sizeof(*ctx));
}

uint32_t alloc_expr(DecompCtx *ctx, enum ExprKind kind)
{
    uint32_t id;
    if (ctx->err != 0) {
        return DECOMP_NONE_ID;
    }
    if (ctx->expr_count == ctx->expr_cap) {
        uint32_t new_cap = 0u;
        if (ir_next_cap(ctx->expr_cap, 128u, sizeof(Expr), &new_cap) == 0) {
            ctx->err = 1;
            return DECOMP_NONE_ID;
        }
        Expr *arr = (Expr *)realloc(ctx->exprs, (size_t)new_cap * sizeof(Expr));
        if (arr == NULL) {
            ctx->err = 1;
            return DECOMP_NONE_ID;
        }
        ctx->exprs = arr;
        ctx->expr_cap = new_cap;
    }
    id = ctx->expr_count;
    memset(&ctx->exprs[id], 0, sizeof(Expr));
    ctx->exprs[id].kind = kind;
    ctx->exprs[id].left = DECOMP_NONE_ID;
    ctx->exprs[id].right = DECOMP_NONE_ID;
    ctx->expr_count += 1u;
    return id;
}

uint32_t alloc_stmt(DecompCtx *ctx, enum StmtKind kind)
{
    uint32_t id;
    if (ctx->err != 0) {
        return DECOMP_NONE_ID;
    }
    if (ctx->stmt_count == ctx->stmt_cap) {
        uint32_t new_cap = 0u;
        if (ir_next_cap(ctx->stmt_cap, 64u, sizeof(Stmt), &new_cap) == 0) {
            ctx->err = 1;
            return DECOMP_NONE_ID;
        }
        Stmt *arr = (Stmt *)realloc(ctx->stmts, (size_t)new_cap * sizeof(Stmt));
        if (arr == NULL) {
            ctx->err = 1;
            return DECOMP_NONE_ID;
        }
        ctx->stmts = arr;
        ctx->stmt_cap = new_cap;
    }
    id = ctx->stmt_count;
    memset(&ctx->stmts[id], 0, sizeof(Stmt));
    ctx->stmts[id].kind = kind;
    ctx->stmts[id].expr = DECOMP_NONE_ID;
    ctx->stmts[id].loop_var_slot = DECOMP_NONE_ID;
    ctx->stmt_count += 1u;
    return id;
}

static uint32_t make_ident_expr(DecompCtx *ctx, const char *name)
{
    uint32_t eid = alloc_expr(ctx, EXPR_IDENT);
    if (eid != DECOMP_NONE_ID) {
        copy_name(ctx->exprs[eid].ident, sizeof(ctx->exprs[eid].ident), name);
    }
    return eid;
}

uint32_t make_var_expr(DecompCtx *ctx, uint32_t slot)
{
    uint32_t eid = alloc_expr(ctx, EXPR_IDENT);
    if (eid != DECOMP_NONE_ID) {
        ctx->exprs[eid].is_slot_var = 1;
        ctx->exprs[eid].slot_id = slot;
        if (slot < (uint32_t)DECOMP_MAX_REGS && ctx->slot_names[slot][0] != '\0') {
            copy_name(ctx->exprs[eid].ident, sizeof(ctx->exprs[eid].ident), ctx->slot_names[slot]);
        } else if (slot < (uint32_t)ctx->pt->numparams) {
            snprintf(ctx->exprs[eid].ident, sizeof(ctx->exprs[eid].ident), "a%u", (unsigned)slot);
        } else {
            snprintf(ctx->exprs[eid].ident, sizeof(ctx->exprs[eid].ident), "v%u", (unsigned)slot);
        }
    }
    return eid;
}

static uint32_t make_uv_expr(DecompCtx *ctx, uint32_t uv_idx)
{
    char buf[32];
    if (uv_idx < (uint32_t)DECOMP_MAX_REGS && ctx->uv_names[uv_idx][0] != '\0') {
        return make_ident_expr(ctx, ctx->uv_names[uv_idx]);
    }
    snprintf(buf, sizeof(buf), "uv%u", (unsigned)uv_idx);
    return make_ident_expr(ctx, buf);
}

static uint32_t make_str_expr(DecompCtx *ctx, const uint8_t *s, size_t n, int as_ident)
{
    uint32_t eid = alloc_expr(ctx, EXPR_STR);
    if (eid != DECOMP_NONE_ID) {
        ctx->exprs[eid].str_ptr = s;
        ctx->exprs[eid].str_len = n;
        ctx->exprs[eid].is_literal_ident = as_ident;
    }
    return eid;
}

static uint32_t make_kgc_str_expr(DecompCtx *ctx, uint32_t kidx, int as_ident)
{
    const LjKgc *k = proto_get_kgc(ctx->pt, kidx);
    if (k == NULL || k->kind != LJ_KGC_STR) {
        return make_ident_expr(ctx, "_KSTR_ERR");
    }
    return make_str_expr(ctx, k->str_ptr, k->str_len, as_ident);
}

static uint32_t make_knum_expr(DecompCtx *ctx, uint32_t nidx)
{
    const LjKnum *kn;
    uint32_t eid;
    if (nidx >= ctx->pt->sizekn) {
        return make_ident_expr(ctx, "0");
    }
    kn = &ctx->pt->knum[nidx];
    if (kn->is_double != 0) {
        eid = alloc_expr(ctx, EXPR_DBL);
        if (eid != DECOMP_NONE_ID) {
            ctx->exprs[eid].dbl_val = kn->dbl_val;
        }
    } else {
        eid = alloc_expr(ctx, EXPR_INT);
        if (eid != DECOMP_NONE_ID) {
            ctx->exprs[eid].int_val = (int64_t)kn->int_val;
        }
    }
    return eid;
}

static uint32_t make_pri_expr(DecompCtx *ctx, uint32_t pri)
{
    uint32_t eid;
    if (pri == 0u) {
        return alloc_expr(ctx, EXPR_NIL);
    }
    eid = alloc_expr(ctx, EXPR_BOOL);
    if (eid != DECOMP_NONE_ID) {
        ctx->exprs[eid].bool_val = (pri == 2u) ? 1 : 0;
    }
    return eid;
}

uint32_t make_unary_expr(DecompCtx *ctx, enum UnaryOpKind op, uint32_t operand)
{
    if (op == UNOP_NOT && operand != DECOMP_NONE_ID && operand < ctx->expr_count) {
        const Expr *oe = &ctx->exprs[operand];
        if (oe->kind == EXPR_UNARY && oe->unop == UNOP_NOT) {
            return oe->left;
        }
        if (oe->kind == EXPR_BINARY && oe->binop >= BINOP_LT && oe->binop <= BINOP_NE) {
            static const enum BinaryOpKind inv_map[6] = {
                BINOP_GE, BINOP_GT, BINOP_LE, BINOP_LT, BINOP_NE, BINOP_EQ
            };
            enum BinaryOpKind inv = inv_map[oe->binop - BINOP_LT];
            uint32_t l_copy = oe->left;
            uint32_t r_copy = oe->right;
            uint32_t eid_inv = alloc_expr(ctx, EXPR_BINARY);
            if (eid_inv != DECOMP_NONE_ID) {
                ctx->exprs[eid_inv].binop = inv;
                ctx->exprs[eid_inv].left = l_copy;
                ctx->exprs[eid_inv].right = r_copy;
            }
            return eid_inv;
        }
    }
    {
        uint32_t eid = alloc_expr(ctx, EXPR_UNARY);
        if (eid != DECOMP_NONE_ID) {
            ctx->exprs[eid].unop = op;
            ctx->exprs[eid].left = operand;
        }
        return eid;
    }
}

static uint32_t make_binary_expr(DecompCtx *ctx, enum BinaryOpKind op, uint32_t lhs, uint32_t rhs)
{
    uint32_t eid = alloc_expr(ctx, EXPR_BINARY);
    if (eid != DECOMP_NONE_ID) {
        ctx->exprs[eid].binop = op;
        ctx->exprs[eid].left = lhs;
        ctx->exprs[eid].right = rhs;
    }
    return eid;
}

static uint32_t make_index_expr(DecompCtx *ctx, uint32_t tbl, uint32_t key)
{
    uint32_t eid = alloc_expr(ctx, EXPR_INDEX);
    if (eid != DECOMP_NONE_ID) {
        ctx->exprs[eid].left = tbl;
        ctx->exprs[eid].right = key;
    }
    return eid;
}

static void table_expr_append(DecompCtx *ctx, uint32_t tbl_eid, int has_key, uint32_t key_e, uint32_t val_e)
{
    Expr *te;
    if (ctx->err != 0 || tbl_eid >= ctx->expr_count) {
        return;
    }
    te = &ctx->exprs[tbl_eid];
    if (te->kind != EXPR_TABLE) {
        return;
    }
    if (te->tentry_len == te->tentry_cap) {
        uint32_t new_cap = 0u;
        if (ir_next_cap(te->tentry_cap, 4u, sizeof(TableEntry), &new_cap) == 0) {
            ctx->err = 1;
            return;
        }
        TableEntry *arr = (TableEntry *)realloc(te->tentries, (size_t)new_cap * sizeof(TableEntry));
        if (arr == NULL) {
            ctx->err = 1;
            return;
        }
        te->tentries = arr;
        te->tentry_cap = new_cap;
    }
    te->tentries[te->tentry_len].has_key = has_key;
    te->tentries[te->tentry_len].key_expr = key_e;
    te->tentries[te->tentry_len].val_expr = val_e;
    te->tentry_len += 1u;
}

static uint32_t make_tab_item_expr(DecompCtx *ctx, const LjTabItem *it)
{
    uint32_t eid;
    if (it->kind == LJ_TAB_NIL) {
        return alloc_expr(ctx, EXPR_NIL);
    }
    if (it->kind == LJ_TAB_FALSE || it->kind == LJ_TAB_TRUE) {
        eid = alloc_expr(ctx, EXPR_BOOL);
        if (eid != DECOMP_NONE_ID) {
            ctx->exprs[eid].bool_val = (it->kind == LJ_TAB_TRUE) ? 1 : 0;
        }
        return eid;
    }
    if (it->kind == LJ_TAB_INT) {
        eid = alloc_expr(ctx, EXPR_INT);
        if (eid != DECOMP_NONE_ID) {
            ctx->exprs[eid].int_val = (int64_t)it->int_val;
        }
        return eid;
    }
    if (it->kind == LJ_TAB_NUM) {
        eid = alloc_expr(ctx, EXPR_DBL);
        if (eid != DECOMP_NONE_ID) {
            ctx->exprs[eid].dbl_val = it->dbl_val;
        }
        return eid;
    }
    return make_str_expr(ctx, it->str_ptr, it->str_len, 0);
}

static uint32_t make_tdup_expr(DecompCtx *ctx, uint32_t kidx)
{
    const LjKgc *k = proto_get_kgc(ctx->pt, kidx);
    uint32_t eid = alloc_expr(ctx, EXPR_TABLE);
    uint32_t i;
    if (eid == DECOMP_NONE_ID || k == NULL || k->kind != LJ_KGC_TAB) {
        return eid;
    }
    for (i = 0u; i < k->table.narray; i += 1u) {
        uint32_t ve;
        if (i == 0u && k->table.array_items[0].kind == LJ_TAB_NIL) {
            continue;
        }
        ve = make_tab_item_expr(ctx, &k->table.array_items[i]);
        table_expr_append(ctx, eid, 0, DECOMP_NONE_ID, ve);
    }
    for (i = 0u; i < k->table.nhash; i += 1u) {
        uint32_t ke = make_tab_item_expr(ctx, &k->table.hash_keys[i]);
        uint32_t ve = make_tab_item_expr(ctx, &k->table.hash_vals[i]);
        table_expr_append(ctx, eid, 1, ke, ve);
    }
    return eid;
}

static uint32_t get_reg_expr(DecompCtx *ctx, uint32_t reg)
{
    if (reg >= (uint32_t)DECOMP_MAX_REGS) {
        return make_ident_expr(ctx, "_REG_ERR");
    }
    ctx->regs[reg].is_fresh_tnew = 0;
    if (ctx->regs[reg].expr_id != DECOMP_NONE_ID) {
        return ctx->regs[reg].expr_id;
    }
    return make_var_expr(ctx, reg);
}

void init_reg_state(DecompCtx *ctx)
{
    uint32_t r;
    for (r = 0u; r < (uint32_t)DECOMP_MAX_REGS; r += 1u) {
        ctx->regs[r].expr_id = DECOMP_NONE_ID;
        ctx->regs[r].def_pc = DECOMP_NONE_ID;
        ctx->regs[r].is_var = 0;
        ctx->regs[r].is_fresh_tnew = 0;
        if (r < (uint32_t)ctx->pt->numparams) {
            ctx->regs[r].is_var = 1;
            ctx->regs[r].expr_id = make_var_expr(ctx, r);
        }
    }
    ctx->has_multires = 0;
    ctx->multires_start = 0u;
    ctx->multires_expr = DECOMP_NONE_ID;
}

static void reset_block_temps(DecompCtx *ctx)
{
    uint32_t r;
    for (r = 0u; r < (uint32_t)DECOMP_MAX_REGS; r += 1u) {
        ctx->regs[r].is_fresh_tnew = 0;
        if (r < (uint32_t)ctx->pt->numparams || ctx->regs[r].is_var != 0) {
            ctx->regs[r].expr_id = make_var_expr(ctx, r);
            ctx->regs[r].is_var = 1;
        } else {
            ctx->regs[r].expr_id = DECOMP_NONE_ID;
        }
    }
    ctx->has_multires = 0;
}

static void emit_assign_pair(DecompCtx *ctx, uint32_t lhs_e, uint32_t rhs_e, StmtBlock *out_blk)
{
    uint32_t *lhs_arr = (uint32_t *)malloc(sizeof(uint32_t));
    uint32_t *rhs_arr = (uint32_t *)malloc(sizeof(uint32_t));
    uint32_t sid;
    if (lhs_arr == NULL || rhs_arr == NULL) {
        free(lhs_arr);
        free(rhs_arr);
        ctx->err = 1;
        return;
    }
    lhs_arr[0] = lhs_e;
    rhs_arr[0] = rhs_e;
    sid = alloc_stmt(ctx, STMT_ASSIGN);
    if (sid != DECOMP_NONE_ID) {
        ctx->stmts[sid].lhs = lhs_arr;
        ctx->stmts[sid].lhs_len = 1u;
        ctx->stmts[sid].rhs = rhs_arr;
        ctx->stmts[sid].rhs_len = 1u;
        stmt_block_push(ctx, out_blk, sid);
    } else {
        free(lhs_arr);
        free(rhs_arr);
    }
}

static void assign_reg(DecompCtx *ctx, uint32_t pc, uint32_t reg, uint32_t expr_id, int is_fresh_tnew, StmtBlock *out_blk)
{
    if (reg >= (uint32_t)DECOMP_MAX_REGS) {
        return;
    }
    if (ctx->cfg.def_is_var[pc] == 2u && expr_id < ctx->expr_count && ctx->exprs[expr_id].kind == EXPR_CALL) {
        uint32_t csid = alloc_stmt(ctx, STMT_CALL);
        if (csid != DECOMP_NONE_ID) {
            ctx->stmts[csid].expr = expr_id;
            stmt_block_push(ctx, out_blk, csid);
        }
        ctx->regs[reg].expr_id = DECOMP_NONE_ID;
        ctx->regs[reg].def_pc = pc;
        ctx->regs[reg].is_var = 0;
        ctx->regs[reg].is_fresh_tnew = 0;
        return;
    }
    if (ctx->cfg.def_is_var[pc] != 0u) {
        uint32_t lhs_e = make_var_expr(ctx, reg);
        emit_assign_pair(ctx, lhs_e, expr_id, out_blk);
        ctx->regs[reg].expr_id = make_var_expr(ctx, reg);
        ctx->regs[reg].def_pc = pc;
        ctx->regs[reg].is_var = 1;
        ctx->regs[reg].is_fresh_tnew = 0;
    } else {
        ctx->regs[reg].expr_id = expr_id;
        ctx->regs[reg].def_pc = pc;
        ctx->regs[reg].is_var = 0;
        ctx->regs[reg].is_fresh_tnew = is_fresh_tnew;
    }
}

static uint32_t make_cond_cmp_expr(DecompCtx *ctx, const LjDecodedIns *ins, int negate)
{
    uint32_t lhs = get_reg_expr(ctx, (uint32_t)ins->a);
    switch (ins->op) {
        case LJ_OP_ISLT:
            return make_binary_expr(ctx, negate != 0 ? BINOP_GE : BINOP_LT, lhs, get_reg_expr(ctx, (uint32_t)ins->d));
        case LJ_OP_ISGE:
            return make_binary_expr(ctx, negate != 0 ? BINOP_LT : BINOP_GE, lhs, get_reg_expr(ctx, (uint32_t)ins->d));
        case LJ_OP_ISLE:
            return make_binary_expr(ctx, negate != 0 ? BINOP_GT : BINOP_LE, lhs, get_reg_expr(ctx, (uint32_t)ins->d));
        case LJ_OP_ISGT:
            return make_binary_expr(ctx, negate != 0 ? BINOP_LE : BINOP_GT, lhs, get_reg_expr(ctx, (uint32_t)ins->d));
        case LJ_OP_ISEQV:
            return make_binary_expr(ctx, negate != 0 ? BINOP_NE : BINOP_EQ, lhs, get_reg_expr(ctx, (uint32_t)ins->d));
        case LJ_OP_ISNEV:
            return make_binary_expr(ctx, negate != 0 ? BINOP_EQ : BINOP_NE, lhs, get_reg_expr(ctx, (uint32_t)ins->d));
        case LJ_OP_ISEQS:
            return make_binary_expr(ctx, negate != 0 ? BINOP_NE : BINOP_EQ, lhs, make_kgc_str_expr(ctx, (uint32_t)ins->d, 0));
        case LJ_OP_ISNES:
            return make_binary_expr(ctx, negate != 0 ? BINOP_EQ : BINOP_NE, lhs, make_kgc_str_expr(ctx, (uint32_t)ins->d, 0));
        case LJ_OP_ISEQN:
            return make_binary_expr(ctx, negate != 0 ? BINOP_NE : BINOP_EQ, lhs, make_knum_expr(ctx, (uint32_t)ins->d));
        case LJ_OP_ISNEN:
            return make_binary_expr(ctx, negate != 0 ? BINOP_EQ : BINOP_NE, lhs, make_knum_expr(ctx, (uint32_t)ins->d));
        case LJ_OP_ISEQP:
            return make_binary_expr(ctx, negate != 0 ? BINOP_NE : BINOP_EQ, lhs, make_pri_expr(ctx, (uint32_t)ins->d));
        case LJ_OP_ISNEP:
            return make_binary_expr(ctx, negate != 0 ? BINOP_EQ : BINOP_NE, lhs, make_pri_expr(ctx, (uint32_t)ins->d));
        case LJ_OP_IST:
        case LJ_OP_ISTC: {
            uint32_t r = get_reg_expr(ctx, (uint32_t)ins->d);
            return negate != 0 ? make_unary_expr(ctx, UNOP_NOT, r) : r;
        }
        case LJ_OP_ISF:
        case LJ_OP_ISFC: {
            uint32_t r = get_reg_expr(ctx, (uint32_t)ins->d);
            return negate != 0 ? r : make_unary_expr(ctx, UNOP_NOT, r);
        }
        default:
            return make_ident_expr(ctx, "true");
    }
}

static void eval_simple_ins(DecompCtx *ctx, uint32_t pc, StmtBlock *out_blk)
{
    LjDecodedIns ins;
    decode_ins_basic(ctx->pt, pc, &ins);

    switch (ins.op) {
        case LJ_OP_MOV: {
            uint32_t e = get_reg_expr(ctx, (uint32_t)ins.d);
            assign_reg(ctx, pc, (uint32_t)ins.a, e, 0, out_blk);
            break;
        }
        case LJ_OP_NOT:
        case LJ_OP_UNM:
        case LJ_OP_LEN: {
            enum UnaryOpKind uo = (enum UnaryOpKind)(ins.op - LJ_OP_NOT);
            uint32_t opnd = get_reg_expr(ctx, (uint32_t)ins.d);
            uint32_t e = make_unary_expr(ctx, uo, opnd);
            assign_reg(ctx, pc, (uint32_t)ins.a, e, 0, out_blk);
            break;
        }
        case LJ_OP_ADDVN: case LJ_OP_SUBVN: case LJ_OP_MULVN: case LJ_OP_DIVVN: case LJ_OP_MODVN: {
            enum BinaryOpKind bop = (enum BinaryOpKind)(BINOP_ADD + (ins.op - LJ_OP_ADDVN));
            uint32_t lhs = get_reg_expr(ctx, (uint32_t)ins.b);
            uint32_t rhs = make_knum_expr(ctx, (uint32_t)ins.c);
            uint32_t e = make_binary_expr(ctx, bop, lhs, rhs);
            assign_reg(ctx, pc, (uint32_t)ins.a, e, 0, out_blk);
            break;
        }
        case LJ_OP_ADDNV: case LJ_OP_SUBNV: case LJ_OP_MULNV: case LJ_OP_DIVNV: case LJ_OP_MODNV: {
            enum BinaryOpKind bop = (enum BinaryOpKind)(BINOP_ADD + (ins.op - LJ_OP_ADDNV));
            uint32_t lhs = make_knum_expr(ctx, (uint32_t)ins.c);
            uint32_t rhs = get_reg_expr(ctx, (uint32_t)ins.b);
            uint32_t e = make_binary_expr(ctx, bop, lhs, rhs);
            assign_reg(ctx, pc, (uint32_t)ins.a, e, 0, out_blk);
            break;
        }
        case LJ_OP_ADDVV: case LJ_OP_SUBVV: case LJ_OP_MULVV: case LJ_OP_DIVVV: case LJ_OP_MODVV: case LJ_OP_POW: {
            enum BinaryOpKind bop = (enum BinaryOpKind)(BINOP_ADD + (ins.op - LJ_OP_ADDVV));
            uint32_t lhs = get_reg_expr(ctx, (uint32_t)ins.b);
            uint32_t rhs = get_reg_expr(ctx, (uint32_t)ins.c);
            uint32_t e = make_binary_expr(ctx, bop, lhs, rhs);
            assign_reg(ctx, pc, (uint32_t)ins.a, e, 0, out_blk);
            break;
        }
        case LJ_OP_CAT: {
            uint32_t cur = get_reg_expr(ctx, (uint32_t)ins.c);
            uint32_t r = (uint32_t)ins.c;
            while (r > (uint32_t)ins.b) {
                uint32_t prev;
                r -= 1u;
                prev = get_reg_expr(ctx, r);
                cur = make_binary_expr(ctx, BINOP_CAT, prev, cur);
            }
            assign_reg(ctx, pc, (uint32_t)ins.a, cur, 0, out_blk);
            break;
        }
        case LJ_OP_KSTR:
            assign_reg(ctx, pc, (uint32_t)ins.a, make_kgc_str_expr(ctx, (uint32_t)ins.d, 0), 0, out_blk);
            break;
        case LJ_OP_KCDATA: {
            const LjKgc *k = proto_get_kgc(ctx->pt, (uint32_t)ins.d);
            uint32_t eid = alloc_expr(ctx, EXPR_CDATA);
            if (eid != DECOMP_NONE_ID && k != NULL) {
                ctx->exprs[eid].u64_val = k->u64_val;
            }
            assign_reg(ctx, pc, (uint32_t)ins.a, eid, 0, out_blk);
            break;
        }
        case LJ_OP_KSHORT: {
            uint32_t eid = alloc_expr(ctx, EXPR_INT);
            if (eid != DECOMP_NONE_ID) {
                ctx->exprs[eid].int_val = (int64_t)u16_to_i16(ins.d);
            }
            assign_reg(ctx, pc, (uint32_t)ins.a, eid, 0, out_blk);
            break;
        }
        case LJ_OP_KNUM:
            assign_reg(ctx, pc, (uint32_t)ins.a, make_knum_expr(ctx, (uint32_t)ins.d), 0, out_blk);
            break;
        case LJ_OP_KPRI:
            assign_reg(ctx, pc, (uint32_t)ins.a, make_pri_expr(ctx, (uint32_t)ins.d), 0, out_blk);
            break;
        case LJ_OP_KNIL: {
            uint32_t cnt = ins.d >= ins.a ? ((uint32_t)ins.d - (uint32_t)ins.a + 1u) : 1u;
            uint32_t nil_e = alloc_expr(ctx, EXPR_NIL);
            uint32_t *lhs_arr = (uint32_t *)calloc((size_t)cnt, sizeof(uint32_t));
            uint32_t *rhs_arr = (uint32_t *)calloc(1u, sizeof(uint32_t));
            uint32_t r;
            uint32_t sid;
            if (lhs_arr == NULL || rhs_arr == NULL) {
                free(lhs_arr);
                free(rhs_arr);
                ctx->err = 1;
                return;
            }
            for (r = 0u; r < cnt; r += 1u) {
                uint32_t rr = (uint32_t)ins.a + r;
                uint32_t ve = make_var_expr(ctx, rr);
                if (rr < (uint32_t)DECOMP_MAX_REGS) {
                    ctx->regs[rr].expr_id = ve;
                    ctx->regs[rr].is_var = 1;
                    ctx->regs[rr].is_fresh_tnew = 0;
                }
                lhs_arr[r] = ve;
            }
            rhs_arr[0] = nil_e;
            sid = alloc_stmt(ctx, STMT_ASSIGN);
            if (sid != DECOMP_NONE_ID) {
                ctx->stmts[sid].lhs = lhs_arr;
                ctx->stmts[sid].lhs_len = cnt;
                ctx->stmts[sid].rhs = rhs_arr;
                ctx->stmts[sid].rhs_len = 1u;
                stmt_block_push(ctx, out_blk, sid);
            } else {
                free(lhs_arr);
                free(rhs_arr);
            }
            break;
        }
        case LJ_OP_UGET:
            assign_reg(ctx, pc, (uint32_t)ins.a, make_uv_expr(ctx, (uint32_t)ins.d), 0, out_blk);
            break;
        case LJ_OP_USETV: case LJ_OP_USETS: case LJ_OP_USETN: case LJ_OP_USETP: {
            uint32_t lhs_e = make_uv_expr(ctx, (uint32_t)ins.a);
            uint32_t rhs_e;
            if (ins.op == (uint8_t)LJ_OP_USETV) {
                rhs_e = get_reg_expr(ctx, (uint32_t)ins.d);
            } else if (ins.op == (uint8_t)LJ_OP_USETS) {
                rhs_e = make_kgc_str_expr(ctx, (uint32_t)ins.d, 0);
            } else if (ins.op == (uint8_t)LJ_OP_USETN) {
                rhs_e = make_knum_expr(ctx, (uint32_t)ins.d);
            } else {
                rhs_e = make_pri_expr(ctx, (uint32_t)ins.d);
            }
            emit_assign_pair(ctx, lhs_e, rhs_e, out_blk);
            break;
        }
        case LJ_OP_FNEW: {
            const LjKgc *k = proto_get_kgc(ctx->pt, (uint32_t)ins.d);
            uint32_t eid = alloc_expr(ctx, EXPR_FUNC);
            if (eid != DECOMP_NONE_ID && k != NULL && k->kind == LJ_KGC_CHILD) {
                ctx->exprs[eid].proto_id = k->child_proto_id;
            }
            assign_reg(ctx, pc, (uint32_t)ins.a, eid, 0, out_blk);
            break;
        }
        case LJ_OP_TNEW:
            assign_reg(ctx, pc, (uint32_t)ins.a, alloc_expr(ctx, EXPR_TABLE), ctx->cfg.def_is_var[pc] == 0u ? 1 : 0, out_blk);
            break;
        case LJ_OP_TDUP:
            assign_reg(ctx, pc, (uint32_t)ins.a, make_tdup_expr(ctx, (uint32_t)ins.d), 0, out_blk);
            break;
        case LJ_OP_GGET:
            assign_reg(ctx, pc, (uint32_t)ins.a, make_kgc_str_expr(ctx, (uint32_t)ins.d, 1), 0, out_blk);
            break;
        case LJ_OP_GSET: {
            uint32_t lhs_e = make_kgc_str_expr(ctx, (uint32_t)ins.d, 1);
            uint32_t rhs_e = get_reg_expr(ctx, (uint32_t)ins.a);
            emit_assign_pair(ctx, lhs_e, rhs_e, out_blk);
            break;
        }
        case LJ_OP_TGETV: case LJ_OP_TGETR: {
            uint32_t tbl_e = get_reg_expr(ctx, (uint32_t)ins.b);
            uint32_t key_e = get_reg_expr(ctx, (uint32_t)ins.c);
            assign_reg(ctx, pc, (uint32_t)ins.a, make_index_expr(ctx, tbl_e, key_e), 0, out_blk);
            break;
        }
        case LJ_OP_TGETS: {
            uint32_t tbl_e = get_reg_expr(ctx, (uint32_t)ins.b);
            uint32_t key_e = make_kgc_str_expr(ctx, (uint32_t)ins.c, 0);
            assign_reg(ctx, pc, (uint32_t)ins.a, make_index_expr(ctx, tbl_e, key_e), 0, out_blk);
            break;
        }
        case LJ_OP_TGETB: {
            uint32_t tbl_e = get_reg_expr(ctx, (uint32_t)ins.b);
            uint32_t key_e = alloc_expr(ctx, EXPR_INT);
            if (key_e != DECOMP_NONE_ID) {
                ctx->exprs[key_e].int_val = (int64_t)ins.c;
            }
            assign_reg(ctx, pc, (uint32_t)ins.a, make_index_expr(ctx, tbl_e, key_e), 0, out_blk);
            break;
        }
        case LJ_OP_TSETV: case LJ_OP_TSETS: case LJ_OP_TSETB: case LJ_OP_TSETR: {
            uint32_t val_e = get_reg_expr(ctx, (uint32_t)ins.a);
            uint32_t key_e;
            uint32_t tbl_e;
            if (ins.op == (uint8_t)LJ_OP_TSETS) {
                key_e = make_kgc_str_expr(ctx, (uint32_t)ins.c, 0);
            } else if (ins.op == (uint8_t)LJ_OP_TSETB) {
                key_e = alloc_expr(ctx, EXPR_INT);
                if (key_e != DECOMP_NONE_ID) {
                    ctx->exprs[key_e].int_val = (int64_t)ins.c;
                }
            } else {
                key_e = get_reg_expr(ctx, (uint32_t)ins.c);
            }
            if (ctx->regs[ins.b].is_fresh_tnew != 0 && ctx->regs[ins.b].expr_id != DECOMP_NONE_ID) {
                uint32_t tid = ctx->regs[ins.b].expr_id;
                if (ins.op == (uint8_t)LJ_OP_TSETB && ins.c == (uint8_t)(ctx->exprs[tid].tentry_len + 1u)) {
                    table_expr_append(ctx, tid, 0, DECOMP_NONE_ID, val_e);
                } else {
                    table_expr_append(ctx, tid, 1, key_e, val_e);
                }
                break;
            }
            tbl_e = get_reg_expr(ctx, (uint32_t)ins.b);
            emit_assign_pair(ctx, make_index_expr(ctx, tbl_e, key_e), val_e, out_blk);
            break;
        }
        case LJ_OP_TSETM: {
            uint32_t tbl_reg;
            if (ins.a == 0u) {
                ctx->err = 1;
                break;
            }
            tbl_reg = (uint32_t)(ins.a - 1u);
            uint32_t m_expr = ctx->has_multires != 0 ? ctx->multires_expr : get_reg_expr(ctx, (uint32_t)ins.a);
            if (ctx->regs[tbl_reg].is_fresh_tnew != 0 && ctx->regs[tbl_reg].expr_id != DECOMP_NONE_ID) {
                table_expr_append(ctx, ctx->regs[tbl_reg].expr_id, 0, DECOMP_NONE_ID, m_expr);
                ctx->has_multires = 0;
                break;
            }
            {
                uint32_t start_k = (uint32_t)ins.d < ctx->pt->sizekn ? (uint32_t)(ctx->pt->knum[ins.d].raw_bits & 0xFFFFFFFFu) : 1u;
                uint32_t fn_e = make_ident_expr(ctx, "_tsetm");
                uint32_t tbl_e = get_reg_expr(ctx, tbl_reg);
                uint32_t k_expr = alloc_expr(ctx, EXPR_INT);
                uint32_t *args = (uint32_t *)calloc(3u, sizeof(uint32_t));
                uint32_t ce;
                uint32_t sid;
                if (args == NULL) {
                    ctx->err = 1;
                    return;
                }
                if (k_expr != DECOMP_NONE_ID) {
                    ctx->exprs[k_expr].int_val = (int64_t)start_k;
                }
                args[0] = tbl_e;
                args[1] = k_expr;
                args[2] = m_expr;
                ce = alloc_expr(ctx, EXPR_CALL);
                if (ce != DECOMP_NONE_ID) {
                    ctx->exprs[ce].left = fn_e;
                    ctx->exprs[ce].list = args;
                    ctx->exprs[ce].list_len = 3u;
                } else {
                    free(args);
                }
                sid = alloc_stmt(ctx, STMT_CALL);
                if (sid != DECOMP_NONE_ID) {
                    ctx->stmts[sid].expr = ce;
                    stmt_block_push(ctx, out_blk, sid);
                }
            }
            ctx->has_multires = 0;
            break;
        }
        case LJ_OP_VARG: {
            uint32_t ve = alloc_expr(ctx, EXPR_VARG);
            if (ins.b == 0u) {
                ctx->has_multires = 1;
                ctx->multires_start = (uint32_t)ins.a;
                ctx->multires_expr = ve;
            } else {
                uint32_t i;
                for (i = 0u; i < (uint32_t)(ins.b - 1u); i += 1u) {
                    assign_reg(ctx, pc, (uint32_t)ins.a + i, ve, 0, out_blk);
                }
            }
            break;
        }
        case LJ_OP_CALL: case LJ_OP_CALLM: case LJ_OP_CALLT: case LJ_OP_CALLMT: {
            int is_multi = (ins.op == (uint8_t)LJ_OP_CALLM || ins.op == (uint8_t)LJ_OP_CALLMT) ? 1 : 0;
            int is_tail = (ins.op == (uint8_t)LJ_OP_CALLT || ins.op == (uint8_t)LJ_OP_CALLMT) ? 1 : 0;
            uint32_t nfixed = is_tail != 0
                ? (is_multi != 0 ? (uint32_t)ins.d : (ins.d > 0u ? (uint32_t)(ins.d - 1u) : 0u))
                : (is_multi != 0 ? (uint32_t)ins.c : (ins.c > 0u ? (uint32_t)(ins.c - 1u) : 0u));
            uint32_t nres_raw = is_tail != 0 ? 0u : (uint32_t)ins.b;
            uint32_t callee_e = get_reg_expr(ctx, (uint32_t)ins.a);
            uint32_t total_args = nfixed + (is_multi != 0 ? 1u : 0u);
            uint32_t *args_arr = NULL;
            uint32_t ce;
            uint32_t i;

            if (total_args > 0u) {
                args_arr = (uint32_t *)calloc((size_t)total_args, sizeof(uint32_t));
                if (args_arr == NULL) {
                    ctx->err = 1;
                    return;
                }
                for (i = 0u; i < nfixed; i += 1u) {
                    args_arr[i] = get_reg_expr(ctx, (uint32_t)ins.a + 1u + i);
                }
                if (is_multi != 0) {
                    args_arr[nfixed] = ctx->has_multires != 0 ? ctx->multires_expr : get_reg_expr(ctx, (uint32_t)ins.a + 1u + nfixed);
                }
            }
            ce = alloc_expr(ctx, EXPR_CALL);
            if (ce != DECOMP_NONE_ID) {
                ctx->exprs[ce].left = callee_e;
                ctx->exprs[ce].list = args_arr;
                ctx->exprs[ce].list_len = total_args;
            } else {
                free(args_arr);
            }
            ctx->has_multires = 0;

            if (is_tail != 0) {
                uint32_t *rhs = (uint32_t *)malloc(sizeof(uint32_t));
                uint32_t rsid;
                if (rhs == NULL) {
                    ctx->err = 1;
                    return;
                }
                rhs[0] = ce;
                rsid = alloc_stmt(ctx, STMT_RETURN);
                if (rsid != DECOMP_NONE_ID) {
                    ctx->stmts[rsid].rhs = rhs;
                    ctx->stmts[rsid].rhs_len = 1u;
                    stmt_block_push(ctx, out_blk, rsid);
                } else {
                    free(rhs);
                }
            } else if (nres_raw == 0u) {
                ctx->has_multires = 1;
                ctx->multires_start = (uint32_t)ins.a;
                ctx->multires_expr = ce;
            } else if (nres_raw == 1u) {
                uint32_t csid = alloc_stmt(ctx, STMT_CALL);
                if (csid != DECOMP_NONE_ID) {
                    ctx->stmts[csid].expr = ce;
                    stmt_block_push(ctx, out_blk, csid);
                }
            } else if (nres_raw == 2u) {
                assign_reg(ctx, pc, (uint32_t)ins.a, ce, 0, out_blk);
            } else {
                if (pc + 1u < ctx->pt->sizebc && nres_raw == 4u) {
                    const LoopInfo *lp = cfg_find_loop_at(&ctx->cfg, pc + 1u, ctx->pt->sizebc);
                    if (lp != NULL && lp->kind == LOOP_FOR_GEN && lp->base_reg == (uint8_t)(ins.a + 3u)) {
                        ctx->has_multires = 1;
                        ctx->multires_start = (uint32_t)ins.a;
                        ctx->multires_expr = ce;
                        break;
                    }
                }
                {
                    uint32_t nres = nres_raw - 1u;
                    uint32_t *lhs = (uint32_t *)calloc((size_t)nres, sizeof(uint32_t));
                    uint32_t *rhs = (uint32_t *)calloc(1u, sizeof(uint32_t));
                    uint32_t asid;
                    if (lhs == NULL || rhs == NULL) {
                        free(lhs);
                        free(rhs);
                        ctx->err = 1;
                        return;
                    }
                    for (i = 0u; i < nres; i += 1u) {
                        uint32_t rr = (uint32_t)ins.a + i;
                        uint32_t ve = make_var_expr(ctx, rr);
                        if (rr < (uint32_t)DECOMP_MAX_REGS) {
                            ctx->regs[rr].expr_id = ve;
                            ctx->regs[rr].is_var = 1;
                            ctx->regs[rr].is_fresh_tnew = 0;
                        }
                        lhs[i] = ve;
                    }
                    rhs[0] = ce;
                    asid = alloc_stmt(ctx, STMT_ASSIGN);
                    if (asid != DECOMP_NONE_ID) {
                        ctx->stmts[asid].lhs = lhs;
                        ctx->stmts[asid].lhs_len = nres;
                        ctx->stmts[asid].rhs = rhs;
                        ctx->stmts[asid].rhs_len = 1u;
                        stmt_block_push(ctx, out_blk, asid);
                    } else {
                        free(lhs);
                        free(rhs);
                    }
                }
            }
            break;
        }
        case LJ_OP_RET0: case LJ_OP_RET1: case LJ_OP_RET: case LJ_OP_RETM: {
            uint32_t *rhs = NULL;
            uint32_t rhs_n = 0u;
            uint32_t rsid;
            if (ins.op == (uint8_t)LJ_OP_RET1) {
                rhs_n = 1u;
                rhs = (uint32_t *)malloc(sizeof(uint32_t));
                if (rhs == NULL) {
                    ctx->err = 1;
                    return;
                }
                rhs[0] = get_reg_expr(ctx, (uint32_t)ins.a);
            } else if (ins.op == (uint8_t)LJ_OP_RET) {
                uint32_t nret = ins.d > 0u ? (uint32_t)(ins.d - 1u) : 0u;
                uint32_t i;
                if (ins.d == 0u && ctx->has_multires != 0) {
                    rhs_n = 1u;
                    rhs = (uint32_t *)malloc(sizeof(uint32_t));
                    if (rhs == NULL) {
                        ctx->err = 1;
                        return;
                    }
                    rhs[0] = ctx->multires_expr;
                } else if (nret > 0u) {
                    rhs_n = nret;
                    rhs = (uint32_t *)calloc((size_t)nret, sizeof(uint32_t));
                    if (rhs == NULL) {
                        ctx->err = 1;
                        return;
                    }
                    for (i = 0u; i < nret; i += 1u) {
                        rhs[i] = get_reg_expr(ctx, (uint32_t)ins.a + i);
                    }
                }
            } else if (ins.op == (uint8_t)LJ_OP_RETM) {
                uint32_t total = (uint32_t)ins.d + 1u;
                uint32_t i;
                rhs_n = total;
                rhs = (uint32_t *)calloc((size_t)total, sizeof(uint32_t));
                if (rhs == NULL) {
                    ctx->err = 1;
                    return;
                }
                for (i = 0u; i < (uint32_t)ins.d; i += 1u) {
                    rhs[i] = get_reg_expr(ctx, (uint32_t)ins.a + i);
                }
                rhs[ins.d] = ctx->has_multires != 0 ? ctx->multires_expr : get_reg_expr(ctx, (uint32_t)ins.a + (uint32_t)ins.d);
            }
            rsid = alloc_stmt(ctx, STMT_RETURN);
            if (rsid != DECOMP_NONE_ID) {
                ctx->stmts[rsid].rhs = rhs;
                ctx->stmts[rsid].rhs_len = rhs_n;
                stmt_block_push(ctx, out_blk, rsid);
            } else {
                free(rhs);
            }
            ctx->has_multires = 0;
            break;
        }
        default:
            break;
    }
}

static uint32_t next_reachable_pc(const ProtoCfg *cfg, uint32_t pc, uint32_t limit)
{
    while (pc < limit) {
        if (cfg_pc_is_reachable(cfg, pc) != 0) {
            return pc;
        }
        pc += 1u;
    }
    return limit;
}

static int is_pure_cond_prep_op(uint8_t op)
{
    if (op == (uint8_t)LJ_OP_KSHORT || op == (uint8_t)LJ_OP_KNUM || op == (uint8_t)LJ_OP_KSTR ||
        op == (uint8_t)LJ_OP_KPRI || op == (uint8_t)LJ_OP_GGET || op == (uint8_t)LJ_OP_UGET ||
        op == (uint8_t)LJ_OP_MOV || op == (uint8_t)LJ_OP_TGETS || op == (uint8_t)LJ_OP_TGETB ||
        op == (uint8_t)LJ_OP_TGETV || op == (uint8_t)LJ_OP_NOT || op == (uint8_t)LJ_OP_UNM ||
        op == (uint8_t)LJ_OP_LEN) {
        return 1;
    }
    return 0;
}

static uint32_t find_next_cond_in_block(const LjProto *pt, const ProtoCfg *cfg, uint32_t scan, uint32_t limit)
{
    while (scan + 1u < limit) {
        LjDecodedIns sc;
        if (cfg->is_branch_target != NULL && cfg->is_branch_target[scan] != 0u) {
            return DECOMP_NONE_ID;
        }
        decode_ins_basic(pt, scan, &sc);
        if (sc.is_cond != 0) {
            LjDecodedIns sj;
            decode_ins_basic(pt, scan + 1u, &sj);
            return sj.op == (uint8_t)LJ_OP_JMP ? scan : DECOMP_NONE_ID;
        }
        if (sc.has_jump != 0 || sc.is_ret != 0 || is_pure_cond_prep_op(sc.op) == 0) {
            return DECOMP_NONE_ID;
        }
        scan += 1u;
    }
    return DECOMP_NONE_ID;
}

static uint32_t eval_cond_chain(DecompCtx *ctx, uint32_t start_pc, uint32_t limit, uint32_t *out_then_pc, uint32_t *out_else_pc, StmtBlock *pre_blk)
{
    LjDecodedIns c_ins;
    LjDecodedIns j_ins;
    uint32_t target;
    uint32_t scan = start_pc;
    uint32_t cur_expr = DECOMP_NONE_ID;
    uint32_t common_else;
    uint32_t common_then = DECOMP_NONE_ID;
    int is_or_chain = 0;
    uint32_t step;

    decode_ins_basic(ctx->pt, start_pc, &c_ins);
    decode_ins_basic(ctx->pt, start_pc + 1u, &j_ins);
    if (j_ins.target_pc < 0) {
        ctx->err = 1;
        *out_then_pc = start_pc + 2u;
        *out_else_pc = start_pc + 2u;
        return make_cond_cmp_expr(ctx, &c_ins, 1);
    }
    target = (uint32_t)j_ins.target_pc;
    common_else = target;

    for (step = 0u; step < (uint32_t)DECOMP_COND_CHAIN_MAX && scan + 1u < limit; step += 1u) {
        uint32_t cond_pc;
        LjDecodedIns sc;
        LjDecodedIns sj;
        uint32_t s_target;
        uint32_t next_scan;
        uint32_t p;

        if (step == 0u) {
            cond_pc = scan;
        } else {
            cond_pc = find_next_cond_in_block(ctx->pt, &ctx->cfg, scan, limit);
            if (cond_pc == DECOMP_NONE_ID) {
                break;
            }
            decode_ins_basic(ctx->pt, cond_pc + 1u, &sj);
            if (sj.target_pc < 0) {
                break;
            }
            s_target = (uint32_t)sj.target_pc;
            next_scan = cond_pc + 2u;
            if ((is_or_chain != 0 && s_target != common_then && next_scan != common_then) ||
                (is_or_chain == 0 && s_target != common_else)) {
                break;
            }
            for (p = scan; p < cond_pc; p += 1u) {
                eval_simple_ins(ctx, p, pre_blk);
            }
        }

        decode_ins_basic(ctx->pt, cond_pc, &sc);
        decode_ins_basic(ctx->pt, cond_pc + 1u, &sj);
        s_target = (uint32_t)sj.target_pc;
        next_scan = cond_pc + 2u;

        if (step == 0u) {
            if (s_target < limit && s_target > next_scan) {
                uint32_t probe_cond = find_next_cond_in_block(ctx->pt, &ctx->cfg, next_scan, s_target);
                if (probe_cond != DECOMP_NONE_ID) {
                    LjDecodedIns probe_j;
                    decode_ins_basic(ctx->pt, probe_cond + 1u, &probe_j);
                    if (probe_j.target_pc >= 0 && (uint32_t)probe_j.target_pc > s_target) {
                        is_or_chain = 1;
                        common_then = s_target;
                    }
                }
            }
            if (is_or_chain == 0) {
                common_else = s_target;
                cur_expr = make_cond_cmp_expr(ctx, &sc, 1);
            } else {
                cur_expr = make_cond_cmp_expr(ctx, &sc, 0);
            }
            scan = next_scan;
            continue;
        }

        if (is_or_chain != 0) {
            if (s_target == common_then) {
                cur_expr = make_binary_expr(ctx, BINOP_OR, cur_expr, make_cond_cmp_expr(ctx, &sc, 0));
                scan = next_scan;
                continue;
            }
            if (next_scan == common_then) {
                cur_expr = make_binary_expr(ctx, BINOP_OR, cur_expr, make_cond_cmp_expr(ctx, &sc, 1));
                *out_then_pc = common_then;
                *out_else_pc = s_target;
                return cur_expr;
            }
            break;
        }
        cur_expr = make_binary_expr(ctx, BINOP_AND, cur_expr, make_cond_cmp_expr(ctx, &sc, 1));
        scan = next_scan;
    }

    if (is_or_chain == 0 && cur_expr != DECOMP_NONE_ID) {
        *out_then_pc = scan;
        *out_else_pc = common_else;
        return cur_expr;
    }
    *out_then_pc = start_pc + 2u;
    *out_else_pc = target;
    return make_cond_cmp_expr(ctx, &c_ins, 1);
}

static int range_has_need_label(const DecompCtx *ctx, uint32_t a, uint32_t b)
{
    for (uint32_t p = a; p < b && p < ctx->pt->sizebc; p += 1u)
        if (ctx->need_label[p] != 0u) return 1;
    return 0;
}

static int is_pure_ret0_stub(const DecompCtx *ctx, uint32_t target_pc)
{
    LjDecodedIns ins;
    if (target_pc >= ctx->pt->sizebc) {
        return 0;
    }
    decode_ins_basic(ctx->pt, target_pc, &ins);
    return ins.op == (uint8_t)LJ_OP_RET0 ? 1 : 0;
}

void decompile_region(DecompCtx *ctx, uint32_t start_pc, uint32_t end_pc, uint32_t break_pc, StmtBlock *out_blk)
{
    uint32_t pc = start_pc;
    int prev_terminated = 0;

    if (ctx->err != 0 || ctx->depth > (uint32_t)DECOMP_MAX_RECURSE) {
        return;
    }
    ctx->depth += 1u;

    while (pc < end_pc && ctx->err == 0) {
        const LoopInfo *lp;
        LjDecodedIns ins;

        if (cfg_pc_is_reachable(&ctx->cfg, pc) == 0) {
            pc += 1u;
            continue;
        }

        if (ctx->cfg.is_jump_target[pc] != 0u && pc > start_pc) {
            reset_block_temps(ctx);
        }
        if (ctx->need_label[pc] != 0u) {
            uint32_t lsid = alloc_stmt(ctx, STMT_LABEL);
            if (lsid != DECOMP_NONE_ID) {
                ctx->stmts[lsid].label_pc = pc;
                stmt_block_push(ctx, out_blk, lsid);
            }
            prev_terminated = 0;
        }

        lp = cfg_find_loop_at(&ctx->cfg, pc, end_pc);
        if (lp != NULL) {
            prev_terminated = 0;
            if (lp->kind == LOOP_FOR_NUM) {
                uint32_t e0 = get_reg_expr(ctx, (uint32_t)lp->base_reg);
                uint32_t e1 = get_reg_expr(ctx, (uint32_t)lp->base_reg + 1u);
                uint32_t e2 = get_reg_expr(ctx, (uint32_t)lp->base_reg + 2u);
                uint32_t *rhs = (uint32_t *)calloc(3u, sizeof(uint32_t));
                StmtBlock body = { NULL, 0u, 0u };
                uint32_t sid;
                if (rhs == NULL) {
                    ctx->err = 1;
                    break;
                }
                rhs[0] = e0;
                rhs[1] = e1;
                rhs[2] = e2;
                decompile_region(ctx, lp->body_start_pc, lp->tail_pc, lp->exit_pc, &body);
                sid = alloc_stmt(ctx, STMT_FOR_NUM);
                if (sid != DECOMP_NONE_ID) {
                    ctx->stmts[sid].loop_var_slot = (uint32_t)lp->base_reg + 3u;
                    ctx->stmts[sid].rhs = rhs;
                    ctx->stmts[sid].rhs_len = 3u;
                    ctx->stmts[sid].block_a = body;
                    stmt_block_push(ctx, out_blk, sid);
                } else {
                    free(rhs);
                    stmt_block_free(&body);
                }
                pc = lp->exit_pc;
                reset_block_temps(ctx);
                continue;
            }
            if (lp->kind == LOOP_FOR_GEN) {
                uint32_t iter_base = lp->base_reg >= 3u ? (uint32_t)(lp->base_reg - 3u) : 0u;
                uint32_t *vars = (uint32_t *)calloc((size_t)lp->iter_nvars, sizeof(uint32_t));
                uint32_t *rhs = NULL;
                uint32_t rhs_n;
                uint32_t vi;
                StmtBlock body = { NULL, 0u, 0u };
                uint32_t sid;
                if (vars == NULL) {
                    ctx->err = 1;
                    break;
                }
                for (vi = 0u; vi < (uint32_t)lp->iter_nvars; vi += 1u) {
                    vars[vi] = (uint32_t)lp->base_reg + vi;
                }
                if (ctx->has_multires != 0 && ctx->multires_start == iter_base) {
                    rhs_n = 1u;
                    rhs = (uint32_t *)calloc(1u, sizeof(uint32_t));
                    if (rhs == NULL) {
                        free(vars);
                        ctx->err = 1;
                        break;
                    }
                    rhs[0] = ctx->multires_expr;
                } else {
                    rhs_n = 3u;
                    rhs = (uint32_t *)calloc(3u, sizeof(uint32_t));
                    if (rhs == NULL) {
                        free(vars);
                        ctx->err = 1;
                        break;
                    }
                    rhs[0] = get_reg_expr(ctx, iter_base);
                    rhs[1] = get_reg_expr(ctx, iter_base + 1u);
                    rhs[2] = get_reg_expr(ctx, iter_base + 2u);
                }
                ctx->has_multires = 0;
                decompile_region(ctx, lp->body_start_pc, lp->tail_pc, lp->exit_pc, &body);
                sid = alloc_stmt(ctx, STMT_FOR_GEN);
                if (sid != DECOMP_NONE_ID) {
                    ctx->stmts[sid].var_count = (uint32_t)lp->iter_nvars;
                    ctx->stmts[sid].var_names_idx = vars;
                    ctx->stmts[sid].rhs = rhs;
                    ctx->stmts[sid].rhs_len = rhs_n;
                    ctx->stmts[sid].block_a = body;
                    stmt_block_push(ctx, out_blk, sid);
                } else {
                    free(vars);
                    free(rhs);
                    stmt_block_free(&body);
                }
                pc = lp->exit_pc;
                reset_block_temps(ctx);
                continue;
            }
            if (lp->kind == LOOP_REPEAT) {
                StmtBlock body = { NULL, 0u, 0u };
                LjDecodedIns cond_ins;
                uint32_t cond_e;
                uint32_t sid;
                decompile_region(ctx, lp->body_start_pc, lp->cond_start_pc, lp->exit_pc, &body);
                decode_ins_basic(ctx->pt, lp->cond_start_pc, &cond_ins);
                cond_e = make_cond_cmp_expr(ctx, &cond_ins, 1);
                sid = alloc_stmt(ctx, STMT_REPEAT);
                if (sid != DECOMP_NONE_ID) {
                    ctx->stmts[sid].expr = cond_e;
                    ctx->stmts[sid].block_a = body;
                    stmt_block_push(ctx, out_blk, sid);
                } else {
                    stmt_block_free(&body);
                }
                pc = lp->exit_pc;
                reset_block_temps(ctx);
                continue;
            }
            if (lp->kind == LOOP_WHILE) {
                StmtBlock body = { NULL, 0u, 0u };
                uint32_t true_e = make_ident_expr(ctx, "true");
                uint32_t sid;
                decompile_region(ctx, lp->cond_start_pc, lp->tail_pc, lp->exit_pc, &body);
                sid = alloc_stmt(ctx, STMT_WHILE);
                if (sid != DECOMP_NONE_ID) {
                    ctx->stmts[sid].expr = true_e;
                    ctx->stmts[sid].block_a = body;
                    stmt_block_push(ctx, out_blk, sid);
                } else {
                    stmt_block_free(&body);
                }
                pc = lp->exit_pc;
                reset_block_temps(ctx);
                continue;
            }
        }

        decode_ins_basic(ctx->pt, pc, &ins);

        if (prev_terminated != 0 && ctx->need_label[pc] == 0u &&
            (ins.op == (uint8_t)LJ_OP_RET0 || ins.op == (uint8_t)LJ_OP_JMP || ins.op == (uint8_t)LJ_OP_UCLO)) {
            pc += 1u;
            continue;
        }

        if (ins.is_cond != 0 && pc + 1u < end_pc) {
            LjDecodedIns jins;
            decode_ins_basic(ctx->pt, pc + 1u, &jins);
            if (jins.op == (uint8_t)LJ_OP_JMP) {
                if (jins.target_pc < 0) {
                    ctx->err = 1;
                    break;
                }
                uint32_t then_pc = pc + 2u;
                uint32_t else_pc = (uint32_t)jins.target_pc;
                uint32_t cond_e = eval_cond_chain(ctx, pc, end_pc, &then_pc, &else_pc, out_blk);
                prev_terminated = 0;

                if (else_pc > then_pc && else_pc <= end_pc) {
                    uint32_t join_pc = else_pc;
                    int has_else = 0;
                    StmtBlock ba = { NULL, 0u, 0u };
                    StmtBlock bb = { NULL, 0u, 0u };
                    uint32_t then_end;
                    uint32_t if_sid;

                    if (else_pc >= 2u && (else_pc - 1u) > then_pc) {
                        LjDecodedIns pbt;
                        LjDecodedIns tj;
                        decode_ins_basic(ctx->pt, else_pc - 2u, &pbt);
                        decode_ins_basic(ctx->pt, else_pc - 1u, &tj);
                        if (pbt.is_cond == 0 && (tj.op == (uint8_t)LJ_OP_JMP || (tj.op == (uint8_t)LJ_OP_UCLO && tj.has_jump != 0)) &&
                            tj.j > 0 && (uint32_t)tj.target_pc <= end_pc) {
                            join_pc = (uint32_t)tj.target_pc;
                            has_else = 1;
                        }
                    }

                    if (range_has_need_label(ctx, then_pc, has_else != 0 ? join_pc : else_pc) != 0)
                        goto emit_unstructured_if;
                    then_end = has_else != 0 ? (else_pc - 1u) : else_pc;
                    decompile_region(ctx, then_pc, then_end, break_pc, &ba);
                    if (has_else != 0 && join_pc > else_pc) {
                        decompile_region(ctx, else_pc, join_pc, break_pc, &bb);
                    }
                    if (ba.count == 0u && bb.count == 0u) {
                        stmt_block_free(&ba);
                        stmt_block_free(&bb);
                        pc = has_else != 0 ? join_pc : else_pc;
                        continue;
                    }
                    if (ba.count == 0u && bb.count > 0u) {
                        StmtBlock tmp_b = ba;
                        cond_e = make_unary_expr(ctx, UNOP_NOT, cond_e);
                        ba = bb;
                        bb = tmp_b;
                    }
                    if_sid = alloc_stmt(ctx, STMT_IF);
                    if (if_sid != DECOMP_NONE_ID) {
                        ctx->stmts[if_sid].expr = cond_e;
                        ctx->stmts[if_sid].block_a = ba;
                        ctx->stmts[if_sid].block_b = bb;
                        stmt_block_push(ctx, out_blk, if_sid);
                    } else {
                        stmt_block_free(&ba);
                        stmt_block_free(&bb);
                    }
                    pc = has_else != 0 ? join_pc : else_pc;
                    reset_block_temps(ctx);
                    continue;
                }

emit_unstructured_if:
                {
                    uint32_t neg_e = make_unary_expr(ctx, UNOP_NOT, cond_e);
                    StmtBlock ba = { NULL, 0u, 0u };
                    uint32_t if_sid;
                    if (else_pc == break_pc && break_pc != DECOMP_NONE_ID) {
                        stmt_block_push(ctx, &ba, alloc_stmt(ctx, STMT_BREAK));
                    } else if (is_pure_ret0_stub(ctx, else_pc) != 0) {
                        stmt_block_push(ctx, &ba, alloc_stmt(ctx, STMT_RETURN));
                    } else {
                        uint32_t gsid = alloc_stmt(ctx, STMT_GOTO);
                        if (gsid != DECOMP_NONE_ID) {
                            ctx->stmts[gsid].jump_pc = else_pc;
                            if (else_pc < ctx->pt->sizebc) {
                                ctx->need_label[else_pc] = 1u;
                            }
                            stmt_block_push(ctx, &ba, gsid);
                        }
                    }
                    if_sid = alloc_stmt(ctx, STMT_IF);
                    if (if_sid != DECOMP_NONE_ID) {
                        ctx->stmts[if_sid].expr = neg_e;
                        ctx->stmts[if_sid].block_a = ba;
                        stmt_block_push(ctx, out_blk, if_sid);
                    } else {
                        stmt_block_free(&ba);
                    }
                    pc = then_pc;
                    continue;
                }
            }
        }

        if (ins.op == (uint8_t)LJ_OP_JMP || (ins.op == (uint8_t)LJ_OP_UCLO && ins.has_jump != 0)) {
            uint32_t target;
            if (ins.target_pc < 0 || (uint32_t)ins.target_pc > ctx->pt->sizebc) {
                ctx->err = 1;
                break;
            }
            target = (uint32_t)ins.target_pc;
            uint32_t next_live = next_reachable_pc(&ctx->cfg, pc + 1u, end_pc);
            if (target == next_live && target <= end_pc) {
                pc = target;
                continue;
            }
            if (break_pc != DECOMP_NONE_ID && target == break_pc) {
                stmt_block_push(ctx, out_blk, alloc_stmt(ctx, STMT_BREAK));
            } else if (is_pure_ret0_stub(ctx, target) != 0) {
                stmt_block_push(ctx, out_blk, alloc_stmt(ctx, STMT_RETURN));
            } else if (target != end_pc) {
                uint32_t gsid = alloc_stmt(ctx, STMT_GOTO);
                if (gsid != DECOMP_NONE_ID) {
                    ctx->stmts[gsid].jump_pc = target;
                    if (target < ctx->pt->sizebc) {
                        ctx->need_label[target] = 1u;
                    }
                    stmt_block_push(ctx, out_blk, gsid);
                }
            }
            prev_terminated = 1;
            pc += 1u;
            continue;
        }

        if (ins.op == (uint8_t)LJ_OP_UCLO || ins.op == (uint8_t)LJ_OP_LOOP || ins.op == (uint8_t)LJ_OP_ILOOP) {
            pc += 1u;
            continue;
        }

        eval_simple_ins(ctx, pc, out_blk);
        prev_terminated = ins.is_ret != 0 ? 1 : 0;
        pc += 1u;
    }

    ctx->depth -= 1u;
}

static int extract_single_bool_assign(const DecompCtx *ctx, const StmtBlock *blk, uint32_t *out_slot, int *out_bool)
{
    const Stmt *st;
    const Expr *le;
    const Expr *re;
    if (blk->count != 1u || blk->stmt_ids[0] >= ctx->stmt_count) {
        return 0;
    }
    st = &ctx->stmts[blk->stmt_ids[0]];
    if (st->kind != STMT_ASSIGN || st->lhs_len != 1u || st->rhs_len != 1u) {
        return 0;
    }
    if (st->lhs[0] >= ctx->expr_count || st->rhs[0] >= ctx->expr_count) {
        return 0;
    }
    le = &ctx->exprs[st->lhs[0]];
    re = &ctx->exprs[st->rhs[0]];
    if (le->kind != EXPR_IDENT || le->is_slot_var == 0 || re->kind != EXPR_BOOL) {
        return 0;
    }
    *out_slot = le->slot_id;
    *out_bool = re->bool_val;
    return 1;
}

void simplify_bool_assigns(DecompCtx *ctx, StmtBlock *blk, DecompStats *dstats)
{
    uint32_t i;
    for (i = 0u; i < blk->count; i += 1u) {
        uint32_t sid = blk->stmt_ids[i];
        uint32_t sa = 0u;
        uint32_t sb = 0u;
        int ba = 0;
        int bb = 0;
        if (sid >= ctx->stmt_count) {
            continue;
        }
        if (ctx->stmts[sid].kind == STMT_IF) {
            StmtBlock blk_a = ctx->stmts[sid].block_a;
            StmtBlock blk_b = ctx->stmts[sid].block_b;
            memset(&ctx->stmts[sid].block_a, 0, sizeof(StmtBlock));
            memset(&ctx->stmts[sid].block_b, 0, sizeof(StmtBlock));
            simplify_bool_assigns(ctx, &blk_a, dstats);
            simplify_bool_assigns(ctx, &blk_b, dstats);
            ctx->stmts[sid].block_a = blk_a;
            ctx->stmts[sid].block_b = blk_b;

            if (extract_single_bool_assign(ctx, &ctx->stmts[sid].block_a, &sa, &ba) != 0 &&
                extract_single_bool_assign(ctx, &ctx->stmts[sid].block_b, &sb, &bb) != 0 &&
                sa == sb && ba != bb) {
                uint32_t rhs = ba != 0 ? ctx->stmts[sid].expr : make_unary_expr(ctx, UNOP_NOT, ctx->stmts[sid].expr);
                uint32_t lhs = make_var_expr(ctx, sa);
                uint32_t *lhs_arr = (uint32_t *)malloc(sizeof(uint32_t));
                uint32_t *rhs_arr = (uint32_t *)malloc(sizeof(uint32_t));
                if (lhs_arr != NULL && rhs_arr != NULL) {
                    lhs_arr[0] = lhs;
                    rhs_arr[0] = rhs;
                    stmt_block_free(&ctx->stmts[sid].block_a);
                    stmt_block_free(&ctx->stmts[sid].block_b);
                    ctx->stmts[sid].kind = STMT_ASSIGN;
                    ctx->stmts[sid].lhs = lhs_arr;
                    ctx->stmts[sid].lhs_len = 1u;
                    ctx->stmts[sid].rhs = rhs_arr;
                    ctx->stmts[sid].rhs_len = 1u;
                    if (dstats != NULL) {
                        dstats->total_bool_folds += 1u;
                    }
                } else {
                    free(lhs_arr);
                    free(rhs_arr);
                }
            }
        } else if (ctx->stmts[sid].kind == STMT_WHILE || ctx->stmts[sid].kind == STMT_REPEAT ||
                   ctx->stmts[sid].kind == STMT_FOR_NUM || ctx->stmts[sid].kind == STMT_FOR_GEN) {
            StmtBlock blk_a = ctx->stmts[sid].block_a;
            memset(&ctx->stmts[sid].block_a, 0, sizeof(StmtBlock));
            simplify_bool_assigns(ctx, &blk_a, dstats);
            ctx->stmts[sid].block_a = blk_a;
        }
    }
}
