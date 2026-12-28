#include "lj_cfg.h"

int main(int argc, char **argv)
{
    Utf8Argv uargv;
    FileBuffer fb;
    LuacHeader hdr;
    LjProgram prog;

    if (utf8_argv_init(&argc, &argv, &uargv) != 0) {
        fprintf(stderr, "Error: failed to convert command-line arguments to UTF-8\n");
        return 1;
    }
    if (argc != 2) {
        fprintf(stderr, "Usage: luac_diag <input_file>\n");
        utf8_argv_free(&uargv);
        return 2;
    }
    if (file_read_all(argv[1], &fb) != 0) {
        file_free(&fb);
        utf8_argv_free(&uargv);
        return 1;
    }

    parse_luac_header(&fb, &hdr);
    printf("=== PART 1 MODULAR DIAGNOSTIC ===\n");
    printf("Input file        : %s\n", argv[1]);
    printf("File size         : %zu bytes\n", fb.size);
    printf("Detected format   : %s\n", format_kind_name(hdr.format_kind));
    printf("Header status     : %s\n", reader_err_name(hdr.parse_err));

    if (hdr.format_kind == LUAC_FMT_LUA51 && hdr.lua51.has_fields != 0) {
        printf("Lua 5.1 fields    : fmt=%u endian=%u int=%u size_t=%u instr=%u num=%u integral=%u\n",
               (unsigned)hdr.lua51.format_ver, (unsigned)hdr.lua51.endian_raw, (unsigned)hdr.lua51.int_size,
               (unsigned)hdr.lua51.size_t_size, (unsigned)hdr.lua51.instr_size, (unsigned)hdr.lua51.number_size,
               (unsigned)hdr.lua51.integral_flag);
    } else if (hdr.format_kind == LUAC_FMT_LUA5X_OTHER) {
        printf("Lua 5.x version   : 0x%02X\n", (unsigned)hdr.lua51.version);
    } else if (hdr.format_kind == LUAC_FMT_LUAJIT) {
        parse_luajit_program(&fb, &prog);
        printf("LuaJIT version    : %u (flags=0x%X, BE=%u STRIP=%u FFI=%u FR2=%u BITOP=%u)\n",
               (unsigned)prog.header.luajit.version, (unsigned)prog.header.luajit.flags,
               (unsigned)((prog.header.luajit.flags & (uint32_t)LJ_FLAG_BE) != 0u),
               (unsigned)((prog.header.luajit.flags & (uint32_t)LJ_FLAG_STRIP) != 0u),
               (unsigned)((prog.header.luajit.flags & (uint32_t)LJ_FLAG_FFI) != 0u),
               (unsigned)((prog.header.luajit.flags & (uint32_t)LJ_FLAG_FR2) != 0u),
               (unsigned)((prog.header.luajit.flags & (uint32_t)LJ_FLAG_BITOP) != 0u));
        printf("Stream status     : %s (protos=%zu, unknown_ops=%u, trailing=%zu)\n",
               reader_err_name(prog.parse_err), prog.proto_count, (unsigned)prog.unknown_op_count, prog.trailing_bytes);
        if (prog.parse_ok != 0 && prog.has_root != 0) {
            size_t i;
            uint32_t total_dead = 0u;
            for (i = 0u; i < prog.proto_count; i += 1u) {
                ProtoCfg cfg;
                if (proto_cfg_build(&prog, &prog.protos[i], &cfg) == 0) {
                    total_dead += cfg.dead_block_count;
                    if (prog.protos[i].id == prog.root_proto_id) {
                        printf("Root #%u CFG      : blocks=%u, dead_blocks=%u, loops=%u\n",
                               (unsigned)prog.root_proto_id, (unsigned)cfg.block_count,
                               (unsigned)cfg.dead_block_count, (unsigned)cfg.loop_count);
                    }
                    proto_cfg_free(&cfg);
                }
            }
            printf("Total dead blocks : %u (anti-decompiler / unreachable)\n", (unsigned)total_dead);
        }
        lj_program_free(&prog);
    }

    printf("\n[First 64 Bytes Hex/ASCII Dump]\n");
    print_hex_dump(fb.data, fb.size, 0u, (size_t)LUAC_HEX_DUMP_MAX);
    file_free(&fb);
    utf8_argv_free(&uargv);
    return 0;
}
