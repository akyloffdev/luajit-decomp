#ifndef LJ_TYPES_H
#define LJ_TYPES_H

#include "common.h"

enum LuacFormatKind {
    LUAC_FMT_UNKNOWN = 0,
    LUAC_FMT_PLAIN_TEXT = 1,
    LUAC_FMT_LUA51 = 2,
    LUAC_FMT_LUA5X_OTHER = 3,
    LUAC_FMT_LUAJIT = 4
};

enum LuaJitFlagBits {
    LJ_FLAG_BE = 0x01,
    LJ_FLAG_STRIP = 0x02,
    LJ_FLAG_FFI = 0x04,
    LJ_FLAG_FR2 = 0x08,
    LJ_FLAG_BITOP = 0x10
};

enum LuaJitProtoFlagBits {
    LJ_PROTO_CHILD = 0x01,
    LJ_PROTO_VARARG = 0x02,
    LJ_PROTO_UV_LOCAL = 0x8000,
    LJ_PROTO_UV_IMMUTABLE = 0x4000
};

enum LjKgcKind {
    LJ_KGC_CHILD = 0,
    LJ_KGC_TAB = 1,
    LJ_KGC_I64 = 2,
    LJ_KGC_U64 = 3,
    LJ_KGC_COMPLEX = 4,
    LJ_KGC_STR = 5
};

enum LjTabKind {
    LJ_TAB_NIL = 0,
    LJ_TAB_FALSE = 1,
    LJ_TAB_TRUE = 2,
    LJ_TAB_INT = 3,
    LJ_TAB_NUM = 4,
    LJ_TAB_STR = 5
};

enum LjOpcodeConst {
    LJ_OP_ISLT = 0, LJ_OP_ISGE = 1, LJ_OP_ISLE = 2, LJ_OP_ISGT = 3,
    LJ_OP_ISEQV = 4, LJ_OP_ISNEV = 5, LJ_OP_ISEQS = 6, LJ_OP_ISNES = 7,
    LJ_OP_ISEQN = 8, LJ_OP_ISNEN = 9, LJ_OP_ISEQP = 10, LJ_OP_ISNEP = 11,
    LJ_OP_ISTC = 12, LJ_OP_ISFC = 13, LJ_OP_IST = 14, LJ_OP_ISF = 15,
    LJ_OP_ISTYPE = 16, LJ_OP_ISNUM = 17,
    LJ_OP_MOV = 18, LJ_OP_NOT = 19, LJ_OP_UNM = 20, LJ_OP_LEN = 21,
    LJ_OP_ADDVN = 22, LJ_OP_SUBVN = 23, LJ_OP_MULVN = 24, LJ_OP_DIVVN = 25, LJ_OP_MODVN = 26,
    LJ_OP_ADDNV = 27, LJ_OP_SUBNV = 28, LJ_OP_MULNV = 29, LJ_OP_DIVNV = 30, LJ_OP_MODNV = 31,
    LJ_OP_ADDVV = 32, LJ_OP_SUBVV = 33, LJ_OP_MULVV = 34, LJ_OP_DIVVV = 35, LJ_OP_MODVV = 36,
    LJ_OP_POW = 37, LJ_OP_CAT = 38,
    LJ_OP_KSTR = 39, LJ_OP_KCDATA = 40, LJ_OP_KSHORT = 41, LJ_OP_KNUM = 42, LJ_OP_KPRI = 43, LJ_OP_KNIL = 44,
    LJ_OP_UGET = 45, LJ_OP_USETV = 46, LJ_OP_USETS = 47, LJ_OP_USETN = 48, LJ_OP_USETP = 49,
    LJ_OP_UCLO = 50, LJ_OP_FNEW = 51,
    LJ_OP_TNEW = 52, LJ_OP_TDUP = 53, LJ_OP_GGET = 54, LJ_OP_GSET = 55,
    LJ_OP_TGETV = 56, LJ_OP_TGETS = 57, LJ_OP_TGETB = 58, LJ_OP_TGETR = 59,
    LJ_OP_TSETV = 60, LJ_OP_TSETS = 61, LJ_OP_TSETB = 62, LJ_OP_TSETM = 63, LJ_OP_TSETR = 64,
    LJ_OP_CALLM = 65, LJ_OP_CALL = 66, LJ_OP_CALLMT = 67, LJ_OP_CALLT = 68,
    LJ_OP_ITERC = 69, LJ_OP_ITERN = 70, LJ_OP_VARG = 71, LJ_OP_ISNEXT = 72,
    LJ_OP_RETM = 73, LJ_OP_RET = 74, LJ_OP_RET0 = 75, LJ_OP_RET1 = 76,
    LJ_OP_FORI = 77, LJ_OP_JFORI = 78, LJ_OP_FORL = 79, LJ_OP_IFORL = 80, LJ_OP_JFORL = 81,
    LJ_OP_ITERL = 82, LJ_OP_IITERL = 83, LJ_OP_JITERL = 84,
    LJ_OP_LOOP = 85, LJ_OP_ILOOP = 86, LJ_OP_JLOOP = 87, LJ_OP_JMP = 88,
    LJ_OP_COUNT_20 = 93,
    LJ_OP_COUNT_21 = 97,
    LJ_OP_COND_MAX = 15,
    LJ_BC_BIAS_J = 0x8000
};

typedef struct Lua51HeaderInfo {
    int has_fields;
    uint8_t version;
    uint8_t format_ver;
    uint8_t endian_raw;
    uint8_t int_size;
    uint8_t size_t_size;
    uint8_t instr_size;
    uint8_t number_size;
    uint8_t integral_flag;
} Lua51HeaderInfo;

typedef struct LuaJitHeaderInfo {
    uint8_t version;
    uint32_t flags;
    int has_chunkname;
    uint32_t chunkname_len;
    const uint8_t *chunkname_ptr;
} LuaJitHeaderInfo;

typedef struct LuacHeader {
    enum LuacFormatKind format_kind;
    enum LuacEndianKind endianness;
    int parse_err;
    size_t file_size;
    size_t header_end_pos;
    Lua51HeaderInfo lua51;
    LuaJitHeaderInfo luajit;
} LuacHeader;

typedef struct LjTabItem {
    enum LjTabKind kind;
    int32_t int_val;
    double dbl_val;
    uint64_t raw_bits;
    const uint8_t *str_ptr;
    size_t str_len;
} LjTabItem;

typedef struct LjTable {
    uint32_t narray;
    uint32_t nhash;
    LjTabItem *array_items;
    LjTabItem *hash_keys;
    LjTabItem *hash_vals;
} LjTable;

typedef struct LjKgc {
    enum LjKgcKind kind;
    uint32_t child_proto_id;
    LjTable table;
    uint64_t u64_val;
    uint64_t u64_imag;
    const uint8_t *str_ptr;
    size_t str_len;
} LjKgc;

typedef struct LjKnum {
    int is_double;
    int32_t int_val;
    double dbl_val;
    uint64_t raw_bits;
} LjKnum;

typedef struct LjProto {
    uint32_t id;
    uint32_t parent_id;
    size_t offset;
    uint32_t sizept;
    uint8_t flags;
    uint8_t numparams;
    uint8_t framesize;
    uint8_t sizeuv;
    uint32_t sizekgc;
    uint32_t sizekn;
    uint32_t sizebc;
    uint32_t sizedbg;
    uint32_t firstline;
    uint32_t numline;
    uint32_t *bc;
    uint16_t *uv;
    LjKgc *kgc;
    LjKnum *knum;
    const uint8_t *dbg_ptr;
    uint32_t child_count;
} LjProto;

typedef struct LjDecodedIns {
    uint32_t pc;
    uint32_t raw;
    uint8_t op;
    uint8_t a;
    uint8_t b;
    uint8_t c;
    uint16_t d;
    int32_t j;
    int32_t target_pc;
    int has_jump;
    int is_cond;
    int is_ret;
} LjDecodedIns;

typedef struct LjProgram {
    LuacHeader header;
    LjProto *protos;
    size_t proto_count;
    size_t proto_cap;
    int has_root;
    uint32_t root_proto_id;
    size_t stream_end_pos;
    size_t trailing_bytes;
    uint32_t unknown_op_count;
    int parse_ok;
    int parse_err;
    size_t error_pos;
} LjProgram;

void parse_luac_header(const FileBuffer *fb, LuacHeader *hdr);
void parse_luajit_program(const FileBuffer *fb, LjProgram *prog);
void lj_program_free(LjProgram *prog);
const LjKgc *proto_get_kgc(const LjProto *pt, uint32_t kidx);
void decode_ins_basic(const LjProto *pt, uint32_t pc, LjDecodedIns *out_ins);
const char *format_kind_name(enum LuacFormatKind kind);

#endif
