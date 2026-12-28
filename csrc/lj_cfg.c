#include "lj_cfg.h"

enum { CFG_DATAFLOW_MAX_ITERS = 64 };

static int add_loop(ProtoCfg *cfg, const LoopInfo *lp)
{
    if (cfg->loop_count == cfg->loop_cap) {
        uint32_t new_cap = cfg->loop_cap == 0u ? 16u : cfg->loop_cap * 2u;
        LoopInfo *arr = (LoopInfo *)realloc(cfg->loops, (size_t)new_cap * sizeof(LoopInfo));
        if (arr == NULL) {
            return -1;
        }
        cfg->loops = arr;
        cfg->loop_cap = new_cap;
    }
    cfg->loops[cfg->loop_count] = *lp;
    cfg->loop_count += 1u;
    return 0;
}

static int detect_loops(const LjProto *pt, ProtoCfg *cfg)
{
    uint32_t pc;
    for (pc = 0u; pc < pt->sizebc; pc += 1u) {
        LjDecodedIns ins;
        decode_ins_basic(pt, pc, &ins);
        if (ins.op == (uint8_t)LJ_OP_FORI || ins.op == (uint8_t)LJ_OP_JFORI) {
            if (ins.has_jump != 0 && ins.target_pc > (int32_t)(pc + 1u) && (uint32_t)ins.target_pc <= pt->sizebc) {
                uint32_t exit_pc = (uint32_t)ins.target_pc;
                LjDecodedIns forl;
                decode_ins_basic(pt, exit_pc - 1u, &forl);
                if (forl.op == (uint8_t)LJ_OP_FORL || forl.op == (uint8_t)LJ_OP_IFORL) {
                    LoopInfo lp;
                    memset(&lp, 0, sizeof(lp));
                    lp.kind = LOOP_FOR_NUM;
                    lp.head_pc = pc;
                    lp.body_start_pc = pc + 1u;
                    lp.tail_pc = exit_pc - 1u;
                    lp.exit_pc = exit_pc;
                    lp.base_reg = ins.a;
                    if (add_loop(cfg, &lp) != 0) {
                        return -1;
                    }
                }
            }
        } else if (ins.op == (uint8_t)LJ_OP_ISNEXT || ins.op == (uint8_t)LJ_OP_JMP) {
            if (ins.op == (uint8_t)LJ_OP_JMP && pc > 0u) {
                LjDecodedIns prev_ins;
                decode_ins_basic(pt, pc - 1u, &prev_ins);
                if (prev_ins.is_cond != 0) {
                    continue;
                }
            }
            if (ins.has_jump != 0 && ins.target_pc > (int32_t)pc && (uint32_t)(ins.target_pc + 1) < pt->sizebc) {
                uint32_t it_pc = (uint32_t)ins.target_pc;
                LjDecodedIns iterc;
                LjDecodedIns iterl;
                decode_ins_basic(pt, it_pc, &iterc);
                decode_ins_basic(pt, it_pc + 1u, &iterl);
                if ((iterc.op == (uint8_t)LJ_OP_ITERC || iterc.op == (uint8_t)LJ_OP_ITERN) &&
                    (iterl.op == (uint8_t)LJ_OP_ITERL || iterl.op == (uint8_t)LJ_OP_IITERL) &&
                    iterl.target_pc == (int32_t)(pc + 1u)) {
                    LoopInfo lp;
                    memset(&lp, 0, sizeof(lp));
                    lp.kind = LOOP_FOR_GEN;
                    lp.head_pc = pc;
                    lp.body_start_pc = pc + 1u;
                    lp.tail_pc = it_pc;
                    lp.exit_pc = it_pc + 2u;
                    lp.base_reg = iterc.a;
                    lp.iter_nvars = iterc.b > 0u ? (uint8_t)(iterc.b - 1u) : 1u;
                    if (add_loop(cfg, &lp) != 0) {
                        return -1;
                    }
                }
            }
        } else if (ins.op == (uint8_t)LJ_OP_LOOP || ins.op == (uint8_t)LJ_OP_ILOOP) {
            if (ins.has_jump != 0 && ins.target_pc > (int32_t)pc && (uint32_t)ins.target_pc <= pt->sizebc) {
                uint32_t exit_pc = (uint32_t)ins.target_pc;
                if (exit_pc >= 2u) {
                    LjDecodedIns last_ins;
                    decode_ins_basic(pt, exit_pc - 1u, &last_ins);
                    if (last_ins.op == (uint8_t)LJ_OP_JMP && last_ins.j < 0 && last_ins.target_pc >= 0 &&
                        last_ins.target_pc <= (int32_t)(pc + 1u)) {
                        LoopInfo lp;
                        memset(&lp, 0, sizeof(lp));
                        if (exit_pc >= 3u) {
                            LjDecodedIns prev_c;
                            decode_ins_basic(pt, exit_pc - 2u, &prev_c);
                            if (prev_c.is_cond != 0 && last_ins.target_pc == (int32_t)(pc + 1u)) {
                                lp.kind = LOOP_REPEAT;
                                lp.head_pc = pc;
                                lp.body_start_pc = pc + 1u;
                                lp.tail_pc = exit_pc - 2u;
                                lp.cond_start_pc = exit_pc - 2u;
                                lp.exit_pc = exit_pc;
                                if (add_loop(cfg, &lp) != 0) {
                                    return -1;
                                }
                                continue;
                            }
                        }
                        if (last_ins.target_pc <= (int32_t)pc) {
                            lp.kind = LOOP_WHILE;
                            lp.head_pc = (uint32_t)last_ins.target_pc;
                            lp.cond_start_pc = (uint32_t)last_ins.target_pc;
                            lp.body_start_pc = pc + 1u;
                            lp.tail_pc = exit_pc - 1u;
                            lp.exit_pc = exit_pc;
                            if (add_loop(cfg, &lp) != 0) {
                                return -1;
                            }
                        }
                    }
                }
            }
        }
    }
    return 0;
}

static void collect_uses(const LjProgram *prog, const LjProto *pt, uint32_t pc, RegSet *out)
{
    LjDecodedIns ins;
    regset_clear(out);
    decode_ins_basic(pt, pc, &ins);

    switch (ins.op) {
        case LJ_OP_MOV:
        case LJ_OP_NOT:
        case LJ_OP_UNM:
        case LJ_OP_LEN:
            regset_set(out, (uint32_t)ins.d);
            break;
        case LJ_OP_ADDVN: case LJ_OP_SUBVN: case LJ_OP_MULVN: case LJ_OP_DIVVN: case LJ_OP_MODVN:
        case LJ_OP_ADDNV: case LJ_OP_SUBNV: case LJ_OP_MULNV: case LJ_OP_DIVNV: case LJ_OP_MODNV:
        case LJ_OP_TGETS: case LJ_OP_TGETB:
            regset_set(out, (uint32_t)ins.b);
            break;
        case LJ_OP_ADDVV: case LJ_OP_SUBVV: case LJ_OP_MULVV: case LJ_OP_DIVVV: case LJ_OP_MODVV:
        case LJ_OP_POW: case LJ_OP_TGETV: case LJ_OP_TGETR:
            regset_set(out, (uint32_t)ins.b);
            regset_set(out, (uint32_t)ins.c);
            break;
        case LJ_OP_CAT: {
            uint32_t r2;
            for (r2 = (uint32_t)ins.b; r2 <= (uint32_t)ins.c; r2 += 1u) {
                regset_set(out, r2);
            }
            break;
        }
        case LJ_OP_GSET:
        case LJ_OP_RET1:
            regset_set(out, (uint32_t)ins.a);
            break;
        case LJ_OP_USETV:
            regset_set(out, (uint32_t)ins.d);
            break;
        case LJ_OP_TSETV: case LJ_OP_TSETS: case LJ_OP_TSETB: case LJ_OP_TSETR:
            regset_set(out, (uint32_t)ins.a);
            regset_set(out, (uint32_t)ins.b);
            if (ins.op == (uint8_t)LJ_OP_TSETV || ins.op == (uint8_t)LJ_OP_TSETR) {
                regset_set(out, (uint32_t)ins.c);
            }
            break;
        case LJ_OP_TSETM:
            if (ins.a > 0u) {
                regset_set(out, (uint32_t)(ins.a - 1u));
            }
            break;
        case LJ_OP_CALL: case LJ_OP_CALLM: case LJ_OP_CALLT: case LJ_OP_CALLMT: {
            uint32_t nf;
            uint32_t ai;
            if (ins.op == (uint8_t)LJ_OP_CALL) {
                nf = ins.c > 0u ? (uint32_t)(ins.c - 1u) : 0u;
            } else if (ins.op == (uint8_t)LJ_OP_CALLM) {
                nf = (uint32_t)ins.c;
            } else if (ins.op == (uint8_t)LJ_OP_CALLT) {
                nf = ins.d > 0u ? (uint32_t)(ins.d - 1u) : 0u;
            } else {
                nf = (uint32_t)ins.d;
            }
            for (ai = 0u; ai <= nf; ai += 1u) {
                regset_set(out, (uint32_t)ins.a + ai);
            }
            break;
        }
        case LJ_OP_RET: case LJ_OP_RETM: {
            uint32_t nr = (ins.op == (uint8_t)LJ_OP_RETM) ? (uint32_t)ins.d : (ins.d > 0u ? (uint32_t)(ins.d - 1u) : 0u);
            uint32_t ri;
            for (ri = 0u; ri < nr; ri += 1u) {
                regset_set(out, (uint32_t)ins.a + ri);
            }
            break;
        }
        case LJ_OP_FORI: case LJ_OP_JFORI: case LJ_OP_FORL: case LJ_OP_IFORL:
            regset_set(out, (uint32_t)ins.a);
            regset_set(out, (uint32_t)ins.a + 1u);
            regset_set(out, (uint32_t)ins.a + 2u);
            break;
        case LJ_OP_ITERC: case LJ_OP_ITERN:
            if (ins.a >= 3u) {
                regset_set(out, (uint32_t)(ins.a - 3u));
                regset_set(out, (uint32_t)(ins.a - 2u));
                regset_set(out, (uint32_t)(ins.a - 1u));
            }
            break;
        case LJ_OP_FNEW: {
            const LjKgc *k = proto_get_kgc(pt, (uint32_t)ins.d);
            if (k != NULL && k->kind == LJ_KGC_CHILD && k->child_proto_id < (uint32_t)prog->proto_count) {
                const LjProto *child = &prog->protos[k->child_proto_id];
                uint16_t u;
                for (u = 0u; u < child->sizeuv; u += 1u) {
                    if ((child->uv[u] & (uint16_t)LJ_PROTO_UV_LOCAL) != 0u) {
                        regset_set(out, (uint32_t)(child->uv[u] & 0xFFu));
                    }
                }
            }
            break;
        }
        default:
            if (ins.is_cond != 0) {
                if (ins.op <= (uint8_t)LJ_OP_ISNEV) {
                    regset_set(out, (uint32_t)ins.a);
                    regset_set(out, (uint32_t)ins.d);
                } else if (ins.op <= (uint8_t)LJ_OP_ISNEP) {
                    regset_set(out, (uint32_t)ins.a);
                } else if (ins.op <= (uint8_t)LJ_OP_ISF) {
                    regset_set(out, (uint32_t)ins.d);
                }
            } else if (ins.op == (uint8_t)LJ_OP_ISNEXT && ins.a >= 3u) {
                regset_set(out, (uint32_t)(ins.a - 3u));
                regset_set(out, (uint32_t)(ins.a - 2u));
                regset_set(out, (uint32_t)(ins.a - 1u));
            }
            break;
    }
}

static void collect_defs(const LjProto *pt, uint32_t pc, RegSet *out)
{
    LjDecodedIns ins;
    regset_clear(out);
    decode_ins_basic(pt, pc, &ins);

    if (ins.op == (uint8_t)LJ_OP_MOV || ins.op == (uint8_t)LJ_OP_NOT || ins.op == (uint8_t)LJ_OP_UNM ||
        ins.op == (uint8_t)LJ_OP_LEN || ins.op == (uint8_t)LJ_OP_CAT || ins.op == (uint8_t)LJ_OP_KSTR ||
        ins.op == (uint8_t)LJ_OP_KCDATA || ins.op == (uint8_t)LJ_OP_KSHORT || ins.op == (uint8_t)LJ_OP_KNUM ||
        ins.op == (uint8_t)LJ_OP_KPRI || ins.op == (uint8_t)LJ_OP_UGET || ins.op == (uint8_t)LJ_OP_FNEW ||
        ins.op == (uint8_t)LJ_OP_TNEW || ins.op == (uint8_t)LJ_OP_TDUP || ins.op == (uint8_t)LJ_OP_GGET ||
        ins.op == (uint8_t)LJ_OP_TGETV || ins.op == (uint8_t)LJ_OP_TGETS || ins.op == (uint8_t)LJ_OP_TGETB ||
        ins.op == (uint8_t)LJ_OP_TGETR || (ins.op >= (uint8_t)LJ_OP_ADDVN && ins.op <= (uint8_t)LJ_OP_POW) ||
        ins.op == (uint8_t)LJ_OP_ISTC || ins.op == (uint8_t)LJ_OP_ISFC) {
        regset_set(out, (uint32_t)ins.a);
    } else if (ins.op == (uint8_t)LJ_OP_KNIL) {
        uint32_t r;
        uint32_t end_r = ins.d >= ins.a ? (uint32_t)ins.d : (uint32_t)ins.a;
        for (r = (uint32_t)ins.a; r <= end_r; r += 1u) {
            regset_set(out, r);
        }
    } else if (ins.op == (uint8_t)LJ_OP_CALL || ins.op == (uint8_t)LJ_OP_CALLM || ins.op == (uint8_t)LJ_OP_VARG) {
        if (ins.b > 1u) {
            uint32_t ri;
            for (ri = 0u; ri < (uint32_t)(ins.b - 1u); ri += 1u) {
                regset_set(out, (uint32_t)ins.a + ri);
            }
        }
    } else if (ins.op == (uint8_t)LJ_OP_FORI || ins.op == (uint8_t)LJ_OP_JFORI ||
               ins.op == (uint8_t)LJ_OP_FORL || ins.op == (uint8_t)LJ_OP_IFORL) {
        regset_set(out, (uint32_t)ins.a + 3u);
    } else if (ins.op == (uint8_t)LJ_OP_ITERC || ins.op == (uint8_t)LJ_OP_ITERN) {
        uint32_t nvars = ins.b > 0u ? (uint32_t)(ins.b - 1u) : 1u;
        uint32_t vi;
        for (vi = 0u; vi < nvars; vi += 1u) {
            regset_set(out, (uint32_t)ins.a + vi);
        }
    }
}

static int mark_reachable_bfs(ProtoCfg *cfg)
{
    uint32_t *queue;
    size_t head = 0u;
    size_t tail = 0u;
    uint32_t b;
    if (cfg->block_count == 0u) {
        return 0;
    }
    queue = (uint32_t *)malloc((size_t)cfg->block_count * sizeof(uint32_t));
    if (queue == NULL) {
        return -1;
    }
    cfg->blocks[0].reachable = 1;
    queue[tail] = 0u;
    tail += 1u;
    while (head < tail) {
        uint32_t cur = queue[head];
        uint32_t s0 = cfg->blocks[cur].succ0;
        uint32_t s1 = cfg->blocks[cur].succ1;
        head += 1u;
        if (s0 != DECOMP_NONE_ID && s0 < cfg->block_count && cfg->blocks[s0].reachable == 0) {
            cfg->blocks[s0].reachable = 1;
            queue[tail] = s0;
            tail += 1u;
        }
        if (s1 != DECOMP_NONE_ID && s1 < cfg->block_count && cfg->blocks[s1].reachable == 0) {
            cfg->blocks[s1].reachable = 1;
            queue[tail] = s1;
            tail += 1u;
        }
    }
    free(queue);
    cfg->dead_block_count = 0u;
    for (b = 0u; b < cfg->block_count; b += 1u) {
        if (cfg->blocks[b].reachable == 0) {
            cfg->dead_block_count += 1u;
        }
    }
    return 0;
}

int proto_cfg_build(const LjProgram *prog, const LjProto *pt, ProtoCfg *cfg)
{
    size_t bc_alloc = pt->sizebc > 0u ? (size_t)pt->sizebc : 1u;
    uint32_t pc;
    uint32_t b;
    uint32_t iter;
    uint32_t cur_def[DECOMP_MAX_REGS];
    uint8_t cur_reads[DECOMP_MAX_REGS];

    memset(cfg, 0, sizeof(*cfg));
    cfg->is_jump_target = (uint8_t *)calloc(bc_alloc, sizeof(uint8_t));
    cfg->is_branch_target = (uint8_t *)calloc(bc_alloc, sizeof(uint8_t));
    cfg->ins_block_id = (uint32_t *)calloc(bc_alloc, sizeof(uint32_t));
    cfg->def_is_var = (uint8_t *)calloc(bc_alloc, sizeof(uint8_t));
    if (cfg->is_jump_target == NULL || cfg->is_branch_target == NULL ||
        cfg->ins_block_id == NULL || cfg->def_is_var == NULL) {
        proto_cfg_free(cfg);
        return -1;
    }
    if (pt->sizebc == 0u) {
        return 0;
    }
    if (detect_loops(pt, cfg) != 0) {
        proto_cfg_free(cfg);
        return -1;
    }

    cfg->is_jump_target[0] = 1u;
    for (pc = 0u; pc < pt->sizebc; pc += 1u) {
        LjDecodedIns ins;
        decode_ins_basic(pt, pc, &ins);
        if (ins.has_jump != 0 && ins.target_pc >= 0 && (uint32_t)ins.target_pc < pt->sizebc) {
            cfg->is_jump_target[ins.target_pc] = 1u;
            cfg->is_branch_target[ins.target_pc] = 1u;
            if (pc + 1u < pt->sizebc) {
                cfg->is_jump_target[pc + 1u] = 1u;
            }
        } else if (ins.is_ret != 0 && pc + 1u < pt->sizebc) {
            cfg->is_jump_target[pc + 1u] = 1u;
        }
    }

    for (pc = 0u; pc < pt->sizebc; pc += 1u) {
        if (cfg->is_jump_target[pc] != 0u) {
            cfg->block_count += 1u;
        }
        cfg->ins_block_id[pc] = cfg->block_count - 1u;
    }
    cfg->blocks = (CfgBlock *)calloc((size_t)cfg->block_count, sizeof(CfgBlock));
    if (cfg->blocks == NULL) {
        proto_cfg_free(cfg);
        return -1;
    }
    for (b = 0u; b < cfg->block_count; b += 1u) {
        cfg->blocks[b].start_pc = DECOMP_NONE_ID;
        cfg->blocks[b].succ0 = DECOMP_NONE_ID;
        cfg->blocks[b].succ1 = DECOMP_NONE_ID;
    }
    for (pc = 0u; pc < pt->sizebc; pc += 1u) {
        uint32_t bid = cfg->ins_block_id[pc];
        if (cfg->blocks[bid].start_pc == DECOMP_NONE_ID) {
            cfg->blocks[bid].start_pc = pc;
        }
        cfg->blocks[bid].end_pc = pc + 1u;
    }

    for (b = 0u; b < cfg->block_count; b += 1u) {
        uint32_t last_pc = cfg->blocks[b].end_pc - 1u;
        LjDecodedIns last_ins;
        decode_ins_basic(pt, last_pc, &last_ins);
        if (last_ins.is_ret != 0) {
            continue;
        }
        if (last_ins.op == (uint8_t)LJ_OP_JMP || (last_ins.op == (uint8_t)LJ_OP_UCLO && last_ins.has_jump != 0)) {
            int is_cond_br = 0;
            if (last_pc > cfg->blocks[b].start_pc) {
                LjDecodedIns prev_ins;
                decode_ins_basic(pt, last_pc - 1u, &prev_ins);
                if (prev_ins.is_cond != 0) {
                    is_cond_br = 1;
                }
            }
            if (is_cond_br != 0) {
                if (last_pc + 1u < pt->sizebc) {
                    cfg->blocks[b].succ0 = cfg->ins_block_id[last_pc + 1u];
                }
                if (last_ins.target_pc >= 0 && (uint32_t)last_ins.target_pc < pt->sizebc) {
                    cfg->blocks[b].succ1 = cfg->ins_block_id[last_ins.target_pc];
                }
            } else if (last_ins.target_pc >= 0 && (uint32_t)last_ins.target_pc < pt->sizebc) {
                cfg->blocks[b].succ0 = cfg->ins_block_id[last_ins.target_pc];
            }
        } else if (last_ins.has_jump != 0) {
            if (last_pc + 1u < pt->sizebc) {
                cfg->blocks[b].succ0 = cfg->ins_block_id[last_pc + 1u];
            }
            if (last_ins.target_pc >= 0 && (uint32_t)last_ins.target_pc < pt->sizebc) {
                cfg->blocks[b].succ1 = cfg->ins_block_id[last_ins.target_pc];
            }
        } else if (b + 1u < cfg->block_count) {
            cfg->blocks[b].succ0 = b + 1u;
        }
    }

    if (mark_reachable_bfs(cfg) != 0) {
        proto_cfg_free(cfg);
        return -1;
    }

    for (b = 0u; b < cfg->block_count; b += 1u) {
        CfgBlock *cb = &cfg->blocks[b];
        if (cb->reachable == 0) {
            continue;
        }
        for (pc = cb->start_pc; pc < cb->end_pc; pc += 1u) {
            RegSet u;
            RegSet d;
            uint32_t w;
            collect_uses(prog, pt, pc, &u);
            collect_defs(pt, pc, &d);
            for (w = 0u; w < (uint32_t)DECOMP_REGSET_WORDS; w += 1u) {
                cb->use.w[w] |= (u.w[w] & ~cb->def.w[w]);
                cb->def.w[w] |= d.w[w];
            }
        }
    }

    {
        int converged = 0;
        for (iter = 0u; iter < (uint32_t)CFG_DATAFLOW_MAX_ITERS; iter += 1u) {
            int changed = 0;
            uint32_t b_rev;
            for (b_rev = cfg->block_count; b_rev > 0u; b_rev -= 1u) {
                CfgBlock *cb = &cfg->blocks[b_rev - 1u];
                RegSet new_out;
                RegSet new_in;
                if (cb->reachable == 0) {
                    continue;
                }
                regset_clear(&new_out);
                if (cb->succ0 != DECOMP_NONE_ID) {
                    regset_or(&new_out, &cfg->blocks[cb->succ0].live_in);
                }
                if (cb->succ1 != DECOMP_NONE_ID) {
                    regset_or(&new_out, &cfg->blocks[cb->succ1].live_in);
                }
                if (regset_or_changed(&cb->live_out, &new_out) != 0) {
                    changed = 1;
                }
                new_in = cb->use;
                regset_or_andnot(&new_in, &cb->live_out, &cb->def);
                if (regset_or_changed(&cb->live_in, &new_in) != 0) {
                    changed = 1;
                }
            }
            if (changed == 0) {
                converged = 1;
                break;
            }
        }
        if (converged == 0) {
            for (b = 0u; b < cfg->block_count; b += 1u) {
                CfgBlock *cb = &cfg->blocks[b];
                if (cb->reachable == 0) {
                    continue;
                }
                for (iter = 0u; iter < (uint32_t)DECOMP_REGSET_WORDS; iter += 1u) {
                    cb->live_out.w[iter] = UINT64_MAX;
                }
            }
        }
    }

    for (b = 0u; b < cfg->block_count; b += 1u) {
        const CfgBlock *cb = &cfg->blocks[b];
        uint32_t r;
        if (cb->reachable == 0) {
            continue;
        }
        for (r = 0u; r < (uint32_t)DECOMP_MAX_REGS; r += 1u) {
            cur_def[r] = DECOMP_NONE_ID;
            cur_reads[r] = 0u;
        }
        for (pc = cb->start_pc; pc < cb->end_pc; pc += 1u) {
            LjDecodedIns ins;
            RegSet u;
            RegSet d;
            uint32_t ri;
            decode_ins_basic(pt, pc, &ins);
            collect_uses(prog, pt, pc, &u);
            collect_defs(pt, pc, &d);

            if (ins.op == (uint8_t)LJ_OP_TSETV || ins.op == (uint8_t)LJ_OP_TSETS ||
                ins.op == (uint8_t)LJ_OP_TSETB || ins.op == (uint8_t)LJ_OP_TSETR ||
                ins.op == (uint8_t)LJ_OP_TSETM) {
                uint32_t tbl_r = (ins.op == (uint8_t)LJ_OP_TSETM) ? (ins.a > 0u ? (uint32_t)(ins.a - 1u) : 0u) : (uint32_t)ins.b;
                uint32_t tbl_def = tbl_r < (uint32_t)DECOMP_MAX_REGS ? cur_def[tbl_r] : DECOMP_NONE_ID;
                if (tbl_def != DECOMP_NONE_ID) {
                    LjDecodedIns tbl_ins;
                    decode_ins_basic(pt, tbl_def, &tbl_ins);
                    if (tbl_ins.op != (uint8_t)LJ_OP_TNEW) {
                        cfg->def_is_var[tbl_def] = 1u;
                    }
                    cur_reads[tbl_r] += 1u;
                }
                if (ins.op != (uint8_t)LJ_OP_TSETM && cur_def[ins.a] != DECOMP_NONE_ID) {
                    cur_reads[ins.a] += 1u;
                    if (cur_reads[ins.a] > 1u) {
                        cfg->def_is_var[cur_def[ins.a]] = 1u;
                    }
                }
                if ((ins.op == (uint8_t)LJ_OP_TSETV || ins.op == (uint8_t)LJ_OP_TSETR) && cur_def[ins.c] != DECOMP_NONE_ID) {
                    cur_reads[ins.c] += 1u;
                    if (cur_reads[ins.c] > 1u) {
                        cfg->def_is_var[cur_def[ins.c]] = 1u;
                    }
                }
            } else {
                for (ri = 0u; ri < (uint32_t)DECOMP_MAX_REGS; ri += 1u) {
                    if (regset_has(&u, ri) != 0 && cur_def[ri] != DECOMP_NONE_ID) {
                        if (ins.op == (uint8_t)LJ_OP_FNEW) {
                            cfg->def_is_var[cur_def[ri]] = 1u;
                        } else {
                            cur_reads[ri] += 1u;
                            if (cur_reads[ri] > 1u) {
                                cfg->def_is_var[cur_def[ri]] = 1u;
                            }
                        }
                    }
                }
            }

            if ((ins.op == (uint8_t)LJ_OP_CALL || ins.op == (uint8_t)LJ_OP_CALLM) && ins.b > 2u) {
                int is_fg = 0;
                if (ins.b == 4u && pc + 1u < pt->sizebc) {
                    const LoopInfo *lp = cfg_find_loop_at(cfg, pc + 1u, pt->sizebc);
                    if (lp != NULL && lp->kind == LOOP_FOR_GEN && lp->base_reg == (uint8_t)(ins.a + 3u)) {
                        is_fg = 1;
                    }
                }
                if (is_fg == 0) {
                    cfg->def_is_var[pc] = 1u;
                }
            } else if (ins.op == (uint8_t)LJ_OP_ISTC || ins.op == (uint8_t)LJ_OP_ISFC) {
                cfg->def_is_var[pc] = 1u;
            }

            for (ri = 0u; ri < (uint32_t)DECOMP_MAX_REGS; ri += 1u) {
                if (regset_has(&d, ri) != 0) {
                    if (cur_def[ri] != DECOMP_NONE_ID && cur_reads[ri] == 0u && cfg->def_is_var[cur_def[ri]] == 0u) {
                        LjDecodedIns ov;
                        decode_ins_basic(pt, cur_def[ri], &ov);
                        if ((ov.op == (uint8_t)LJ_OP_CALL || ov.op == (uint8_t)LJ_OP_CALLM) && ov.b == 2u) {
                            cfg->def_is_var[cur_def[ri]] = 2u;
                        } else if (ov.op == (uint8_t)LJ_OP_FNEW) {
                            cfg->def_is_var[cur_def[ri]] = 1u;
                        }
                    }
                    cur_def[ri] = pc;
                    cur_reads[ri] = 0u;
                }
            }
        }

        for (r = 0u; r < (uint32_t)DECOMP_MAX_REGS; r += 1u) {
            uint32_t dpc = cur_def[r];
            if (dpc != DECOMP_NONE_ID && regset_has(&cb->live_out, r) != 0) {
                LjDecodedIns dins;
                decode_ins_basic(pt, dpc, &dins);
                if (dins.op == (uint8_t)LJ_OP_CALL && dins.b == 4u && dpc + 1u < pt->sizebc) {
                    const LoopInfo *lp = cfg_find_loop_at(cfg, dpc + 1u, pt->sizebc);
                    if (lp != NULL && lp->kind == LOOP_FOR_GEN && lp->base_reg == (uint8_t)(dins.a + 3u)) {
                        continue;
                    }
                }
                if (dins.op == (uint8_t)LJ_OP_FORI || dins.op == (uint8_t)LJ_OP_JFORI ||
                    dins.op == (uint8_t)LJ_OP_FORL || dins.op == (uint8_t)LJ_OP_IFORL ||
                    dins.op == (uint8_t)LJ_OP_ITERC || dins.op == (uint8_t)LJ_OP_ITERN) {
                    continue;
                }
                cfg->def_is_var[dpc] = 1u;
            } else if (dpc != DECOMP_NONE_ID && cur_reads[r] == 0u && cfg->def_is_var[dpc] == 0u) {
                LjDecodedIns dins_unused;
                decode_ins_basic(pt, dpc, &dins_unused);
                if ((dins_unused.op == (uint8_t)LJ_OP_CALL || dins_unused.op == (uint8_t)LJ_OP_CALLM) && dins_unused.b == 2u) {
                    cfg->def_is_var[dpc] = 2u;
                } else if (dins_unused.op == (uint8_t)LJ_OP_FNEW) {
                    cfg->def_is_var[dpc] = 1u;
                }
            }
        }
    }
    return 0;
}

void proto_cfg_free(ProtoCfg *cfg)
{
    free(cfg->is_jump_target);
    free(cfg->is_branch_target);
    free(cfg->ins_block_id);
    free(cfg->def_is_var);
    free(cfg->blocks);
    free(cfg->loops);
    memset(cfg, 0, sizeof(*cfg));
}

const LoopInfo *cfg_find_loop_at(const ProtoCfg *cfg, uint32_t pc, uint32_t limit)
{
    uint32_t i;
    for (i = 0u; i < cfg->loop_count; i += 1u) {
        if (cfg->loops[i].head_pc == pc && cfg->loops[i].exit_pc <= limit) {
            return &cfg->loops[i];
        }
    }
    return NULL;
}

int cfg_pc_is_reachable(const ProtoCfg *cfg, uint32_t pc)
{
    uint32_t bid;
    if (cfg->blocks == NULL || cfg->ins_block_id == NULL) {
        return 1;
    }
    bid = cfg->ins_block_id[pc];
    if (bid >= cfg->block_count) {
        return 0;
    }
    return cfg->blocks[bid].reachable;
}
