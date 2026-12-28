#ifndef LJ_CFG_H
#define LJ_CFG_H

#include "lj_types.h"

enum LoopKind {
    LOOP_NONE = 0,
    LOOP_FOR_NUM = 1,
    LOOP_FOR_GEN = 2,
    LOOP_WHILE = 3,
    LOOP_REPEAT = 4
};

typedef struct LoopInfo {
    enum LoopKind kind;
    uint32_t head_pc;
    uint32_t body_start_pc;
    uint32_t tail_pc;
    uint32_t exit_pc;
    uint32_t cond_start_pc;
    uint8_t base_reg;
    uint8_t iter_nvars;
} LoopInfo;

typedef struct CfgBlock {
    uint32_t start_pc;
    uint32_t end_pc;
    uint32_t succ0;
    uint32_t succ1;
    int reachable;
    RegSet use;
    RegSet def;
    RegSet live_in;
    RegSet live_out;
} CfgBlock;

typedef struct ProtoCfg {
    uint8_t *is_jump_target;
    uint8_t *is_branch_target;
    uint32_t *ins_block_id;
    uint8_t *def_is_var;
    CfgBlock *blocks;
    uint32_t block_count;
    uint32_t dead_block_count;
    LoopInfo *loops;
    uint32_t loop_count;
    uint32_t loop_cap;
} ProtoCfg;

int proto_cfg_build(const LjProgram *prog, const LjProto *pt, ProtoCfg *cfg);
void proto_cfg_free(ProtoCfg *cfg);
const LoopInfo *cfg_find_loop_at(const ProtoCfg *cfg, uint32_t pc, uint32_t limit);
int cfg_pc_is_reachable(const ProtoCfg *cfg, uint32_t pc);

#endif
