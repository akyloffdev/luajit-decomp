#ifndef LJ_IR_H
#define LJ_IR_H

#include "lj_cfg.h"

enum DecompLimits {
    DECOMP_MAX_RECURSE = 512,
    DECOMP_COND_CHAIN_MAX = 64,
    DECOMP_TABLE_MULTILINE_LEN = 5,
    DECOMP_UNVISITED_SHOW_MAX = 10
};

enum ExprKind {
    EXPR_NIL = 0,
    EXPR_BOOL = 1,
    EXPR_INT = 2,
    EXPR_DBL = 3,
    EXPR_STR = 4,
    EXPR_CDATA = 5,
    EXPR_IDENT = 6,
    EXPR_UNARY = 7,
    EXPR_BINARY = 8,
    EXPR_INDEX = 9,
    EXPR_TABLE = 10,
    EXPR_CALL = 11,
    EXPR_VARG = 12,
    EXPR_FUNC = 13
};

enum UnaryOpKind {
    UNOP_NOT = 0,
    UNOP_NEG = 1,
    UNOP_LEN = 2
};

enum BinaryOpKind {
    BINOP_OR = 0,
    BINOP_AND = 1,
    BINOP_LT = 2,
    BINOP_LE = 3,
    BINOP_GT = 4,
    BINOP_GE = 5,
    BINOP_EQ = 6,
    BINOP_NE = 7,
    BINOP_CAT = 8,
    BINOP_ADD = 9,
    BINOP_SUB = 10,
    BINOP_MUL = 11,
    BINOP_DIV = 12,
    BINOP_MOD = 13,
    BINOP_POW = 14
};

enum StmtKind {
    STMT_ASSIGN = 0,
    STMT_CALL = 1,
    STMT_RETURN = 2,
    STMT_BREAK = 3,
    STMT_GOTO = 4,
    STMT_LABEL = 5,
    STMT_IF = 6,
    STMT_WHILE = 7,
    STMT_REPEAT = 8,
    STMT_FOR_NUM = 9,
    STMT_FOR_GEN = 10
};

typedef struct TableEntry {
    uint32_t key_expr;
    uint32_t val_expr;
    int has_key;
} TableEntry;

typedef struct Expr {
    enum ExprKind kind;
    int bool_val;
    int64_t int_val;
    double dbl_val;
    uint64_t u64_val;
    const uint8_t *str_ptr;
    size_t str_len;
    uint32_t slot_id;
    char ident[LUAC_NAME_MAX];
    enum UnaryOpKind unop;
    enum BinaryOpKind binop;
    uint32_t left;
    uint32_t right;
    uint32_t *list;
    uint32_t list_len;
    TableEntry *tentries;
    uint32_t tentry_len;
    uint32_t tentry_cap;
    uint32_t proto_id;
    int is_literal_ident;
    int is_slot_var;
} Expr;

typedef struct StmtBlock {
    uint32_t *stmt_ids;
    uint32_t count;
    uint32_t cap;
} StmtBlock;

typedef struct Stmt {
    enum StmtKind kind;
    int is_local;
    uint32_t *lhs;
    uint32_t lhs_len;
    uint32_t *rhs;
    uint32_t rhs_len;
    uint32_t expr;
    uint32_t jump_pc;
    uint32_t label_pc;
    StmtBlock block_a;
    StmtBlock block_b;
    uint32_t loop_var_slot;
    uint32_t *var_names_idx;
    uint32_t var_count;
} Stmt;

typedef struct RegState {
    uint32_t expr_id;
    uint32_t def_pc;
    int is_var;
    int is_fresh_tnew;
} RegState;

typedef struct DecompOptions {
    int decode_cp1251;
    int dump_unvisited;
    int add_watermarks;
} DecompOptions;

typedef struct DecompStats {
    uint32_t protos_emit_calls;
    uint32_t protos_unique;
    uint32_t protos_failed;
    uint64_t total_stmts;
    uint64_t total_gotos;
    uint64_t total_labels;
    uint64_t total_ifs;
    uint64_t total_whiles;
    uint64_t total_repeats;
    uint64_t total_for_nums;
    uint64_t total_for_gens;
    uint64_t total_tables;
    uint64_t total_method_calls;
    uint64_t total_hoisted_locals;
    uint64_t total_removed_labels;
    uint64_t total_dead_blocks;
    uint64_t total_bool_folds;
    uint8_t *proto_visited;
    size_t proto_visited_len;
} DecompStats;

typedef struct DecompCtx {
    const LjProgram *prog;
    const LjProto *pt;
    const DecompOptions *opts;
    ProtoCfg cfg;
    Expr *exprs;
    uint32_t expr_count;
    uint32_t expr_cap;
    Stmt *stmts;
    uint32_t stmt_count;
    uint32_t stmt_cap;
    uint8_t *need_label;
    uint8_t *label_used;
    RegState regs[DECOMP_MAX_REGS];
    char slot_names[DECOMP_MAX_REGS][LUAC_NAME_MAX];
    char uv_names[DECOMP_MAX_REGS][LUAC_NAME_MAX];
    uint32_t multires_start;
    uint32_t multires_expr;
    int has_multires;
    int err;
    uint32_t depth;
    uint32_t proto_depth;
} DecompCtx;

void stmt_block_free(StmtBlock *blk);
void stmt_block_push(DecompCtx *ctx, StmtBlock *blk, uint32_t sid);
void decomp_ctx_reset_ir(DecompCtx *ctx);
void decomp_ctx_free(DecompCtx *ctx);

uint32_t alloc_expr(DecompCtx *ctx, enum ExprKind kind);
uint32_t alloc_stmt(DecompCtx *ctx, enum StmtKind kind);
uint32_t make_var_expr(DecompCtx *ctx, uint32_t slot);
uint32_t make_unary_expr(DecompCtx *ctx, enum UnaryOpKind op, uint32_t operand);

void init_reg_state(DecompCtx *ctx);
void decompile_region(DecompCtx *ctx, uint32_t start_pc, uint32_t end_pc, uint32_t break_pc, StmtBlock *out_blk);
void simplify_bool_assigns(DecompCtx *ctx, StmtBlock *blk, DecompStats *dstats);

#endif
