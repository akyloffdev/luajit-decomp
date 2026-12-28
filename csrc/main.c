#include "lj_emit.h"

enum PreviewConst {
    PREVIEW_HEAD_LINES = 55,
    PREVIEW_TAIL_LINES = 25
};


static void print_usage(FILE *stream)
{
    fprintf(stream, "Usage: luac_decomp <input_luac> [output_lua | -o output_lua] [--raw] [--dump-unvisited] [--no-banner] [-q|--quiet] [--version]\n");
}

static void print_report(const char *in_path, const char *out_path, const LjProgram *prog, const DecompOptions *opts,
                         const DecompStats *ds, const StrBuf *lua_out)
{
    uint32_t total_lines = count_text_lines(lua_out->data, lua_out->len);
    size_t i;
    uint32_t shown = 0u;

    printf("=== LUAC MODULAR DECOMPILER REPORT ===\n");
    printf("Input file        : %s\n", in_path);
    printf("Output Lua file   : %s (%zu bytes, %u lines)\n", out_path, lua_out->len, (unsigned)total_lines);
    printf("Format            : LuaJIT 2.%u (unknown_ops=%u, trailing=%zu)\n",
           (unsigned)(prog->header.luajit.version == 1u ? 0u : 1u), (unsigned)prog->unknown_op_count, prog->trailing_bytes);
    printf("String mode       : %s\n", opts->decode_cp1251 != 0 ? "UTF-8 (CP1251 decoded + long strings)" : "raw ASCII (\\xHH)");
    printf("Unique protos     : %u / %zu (emit calls=%u, failed=%u)\n",
           (unsigned)ds->protos_unique, prog->proto_count, (unsigned)ds->protos_emit_calls, (unsigned)ds->protos_failed);
    printf("Statements        : %llu (hoisted=%llu, bool_folds=%llu, dead_blocks_skipped=%llu)\n",
           (unsigned long long)ds->total_stmts, (unsigned long long)ds->total_hoisted_locals,
           (unsigned long long)ds->total_bool_folds, (unsigned long long)ds->total_dead_blocks);
    printf("Control flow      : if=%llu while=%llu repeat=%llu for_num=%llu for_gen=%llu\n",
           (unsigned long long)ds->total_ifs, (unsigned long long)ds->total_whiles,
           (unsigned long long)ds->total_repeats, (unsigned long long)ds->total_for_nums,
           (unsigned long long)ds->total_for_gens);
    printf("Syntax sugar      : methods=%llu tables=%llu\n",
           (unsigned long long)ds->total_method_calls, (unsigned long long)ds->total_tables);
    printf("Fallback goto/lbl : %llu / %llu (removed_dead_lbl=%llu)\n",
           (unsigned long long)ds->total_gotos, (unsigned long long)ds->total_labels, (unsigned long long)ds->total_removed_labels);

    if (ds->proto_visited != NULL && ds->protos_unique < prog->proto_count) {
        printf("\n[Unvisited / Dead Prototypes]\n");
        for (i = 0u; i < prog->proto_count && shown < (uint32_t)DECOMP_UNVISITED_SHOW_MAX; i += 1u) {
            if (ds->proto_visited[i] == 0u) {
                const LjProto *up = &prog->protos[i];
                printf("  proto #%u parent=%u offset=0x%zX bc=%u kgc=%u\n",
                       (unsigned)up->id, (unsigned)up->parent_id, up->offset, (unsigned)up->sizebc, (unsigned)up->sizekgc);
                shown += 1u;
            }
        }
    }

    printf("\n[Output Head (first %u lines)]\n", (unsigned)PREVIEW_HEAD_LINES);
    print_safe_line_slice(lua_out->data, lua_out->len, 1u, (uint32_t)PREVIEW_HEAD_LINES);
    if (total_lines > (uint32_t)PREVIEW_HEAD_LINES) {
        uint32_t tail_start = total_lines > (uint32_t)PREVIEW_TAIL_LINES ? (total_lines - (uint32_t)PREVIEW_TAIL_LINES + 1u) : ((uint32_t)PREVIEW_HEAD_LINES + 1u);
        if (tail_start <= (uint32_t)PREVIEW_HEAD_LINES) {
            tail_start = (uint32_t)PREVIEW_HEAD_LINES + 1u;
        }
        printf("\n[Output Tail (from line %u)]\n", (unsigned)tail_start);
        print_safe_line_slice(lua_out->data, lua_out->len, tail_start, (uint32_t)PREVIEW_TAIL_LINES);
    }
    fflush(stdout);
}

int main(int argc, char **argv)
{
    Utf8Argv uargv;
    FileBuffer fb;
    LuacHeader hdr;
    LjProgram prog;
    DecompOptions opts;
    DecompStats ds;
    StrBuf lua_out;
    const char *in_path = NULL;
    const char *out_path = NULL;
    char *auto_out = NULL;
    int quiet = 0;
    int i;
    int rc = 0;

    if (utf8_argv_init(&argc, &argv, &uargv) != 0) {
        fprintf(stderr, "Error: failed to convert command-line arguments to UTF-8\n");
        return 1;
    }
    opts.decode_cp1251 = 1;
    opts.dump_unvisited = 0;
    opts.add_watermarks = 1;
    for (i = 1; i < argc; i += 1) {
        if (strcmp(argv[i], "--version") == 0) {
            printf("luac_decomp %s\n", LUAC_DECOMP_VERSION);
            utf8_argv_free(&uargv);
            return 0;
        }
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(stdout);
            utf8_argv_free(&uargv);
            return 0;
        }
        if (strcmp(argv[i], "--raw") == 0) {
            opts.decode_cp1251 = 0;
        } else if (strcmp(argv[i], "--dump-unvisited") == 0) {
            opts.dump_unvisited = 1;
        } else if (strcmp(argv[i], "--no-banner") == 0) {
            opts.add_watermarks = 0;
        } else if (strcmp(argv[i], "-q") == 0 || strcmp(argv[i], "--quiet") == 0) {
            quiet = 1;
        } else if (strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--output") == 0) {
            if (i + 1 >= argc || out_path != NULL) {
                print_usage(stderr);
                utf8_argv_free(&uargv);
                return 2;
            }
            out_path = argv[++i];
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "Error: unknown option: %s\n", argv[i]);
            utf8_argv_free(&uargv);
            return 2;
        } else if (in_path == NULL) {
            in_path = argv[i];
        } else if (out_path == NULL) {
            out_path = argv[i];
        } else {
            print_usage(stderr);
            utf8_argv_free(&uargv);
            return 2;
        }
    }
    if (in_path == NULL) {
        print_usage(stderr);
        utf8_argv_free(&uargv);
        return 2;
    }
    if (out_path == NULL) {
        size_t in_len = strlen(in_path);
        const char *suffix = ".decompiled.lua";
        size_t suffix_len = strlen(suffix);
        if (in_len > SIZE_MAX - suffix_len - 1u) {
            fprintf(stderr, "Error: input path too long\n");
            utf8_argv_free(&uargv);
            return 1;
        }
        auto_out = (char *)malloc(in_len + suffix_len + 1u);
        if (auto_out == NULL) {
            fprintf(stderr, "Error: out of memory\n");
            utf8_argv_free(&uargv);
            return 1;
        }
        memcpy(auto_out, in_path, in_len);
        memcpy(auto_out + in_len, suffix, suffix_len + 1u);
        out_path = auto_out;
    }

    if (file_read_all(in_path, &fb) != 0) {
        free(auto_out);
        file_free(&fb);
        utf8_argv_free(&uargv);
        return 1;
    }
    parse_luac_header(&fb, &hdr);
    if (hdr.format_kind != LUAC_FMT_LUAJIT) {
        int fmt_rc = (hdr.format_kind == LUAC_FMT_UNKNOWN || hdr.format_kind == LUAC_FMT_LUA5X_OTHER) ? 1 : 0;
        printf("=== FORMAT REPORT ===\n");
        printf("Input file        : %s (%zu bytes)\n", in_path, fb.size);
        printf("Detected format   : %s\n", format_kind_name(hdr.format_kind));
        if (hdr.format_kind == LUAC_FMT_PLAIN_TEXT) {
            printf("Note              : file is already Lua source text (not bytecode; may be source-obfuscated)\n");
        } else if (hdr.format_kind == LUAC_FMT_LUA51 && hdr.lua51.has_fields != 0) {
            printf("Lua 5.1 header    : endian=%u int=%u size_t=%u instr=%u num=%u\n",
                   (unsigned)hdr.lua51.endian_raw, (unsigned)hdr.lua51.int_size, (unsigned)hdr.lua51.size_t_size,
                   (unsigned)hdr.lua51.instr_size, (unsigned)hdr.lua51.number_size);
            printf("Note              : standard Lua 5.1 bytecode is detected; decompiler currently targets LuaJIT 2.0/2.1\n");
        } else {
            printf("Note              : unsupported or encrypted format\n");
        }
        printf("\n[First 64 Bytes Hex/ASCII Dump]\n");
        print_hex_dump(fb.data, fb.size, 0u, (size_t)LUAC_HEX_DUMP_MAX);
        free(auto_out);
        file_free(&fb);
        utf8_argv_free(&uargv);
        return fmt_rc;
    }

    parse_luajit_program(&fb, &prog);
    if (prog.parse_ok == 0 || prog.has_root == 0) {
        fprintf(stderr, "Error: failed to parse LuaJIT stream (%s at 0x%zX)\n", reader_err_name(prog.parse_err), prog.error_pos);
        free(auto_out);
        lj_program_free(&prog);
        file_free(&fb);
        utf8_argv_free(&uargv);
        return 1;
    }
    if (quiet == 0 && (prog.header.luajit.flags & (uint32_t)LJ_FLAG_FR2) != 0u) {
        fprintf(stderr, "Warning: LuaJIT FR2 (GC64) flag is set (call argument slots may be shifted by 1)\n");
    }

    memset(&ds, 0, sizeof(ds));
    ds.proto_visited = (uint8_t *)calloc(prog.proto_count > 0u ? prog.proto_count : 1u, sizeof(uint8_t));
    ds.proto_visited_len = prog.proto_count;
    sb_init(&lua_out);
    {
        size_t pi;
        size_t dead_total = 0u;
        for (pi = 0u; pi < prog.proto_count; pi += 1u) {
            ProtoCfg tmp_cfg;
            if (proto_cfg_build(&prog, &prog.protos[pi], &tmp_cfg) == 0) {
                dead_total += (size_t)tmp_cfg.dead_block_count;
                proto_cfg_free(&tmp_cfg);
            }
        }
        emit_lua_header(&lua_out, in_path, &prog, dead_total, opts.add_watermarks);
    }

    emit_proto_lua(&prog, &prog.protos[prog.root_proto_id], &opts, &lua_out, 0u, 0, &ds, NULL);

    if (opts.dump_unvisited != 0 && ds.proto_visited != NULL && ds.protos_unique < prog.proto_count) {
        size_t pi;
        sb_append_str(&lua_out, "\n-- === Unvisited / Dead Prototypes ===\n");
        for (pi = 0u; pi < prog.proto_count; pi += 1u) {
            if (ds.proto_visited[pi] == 0u) {
                sb_append_str(&lua_out, "-- proto #");
                sb_append_u32(&lua_out, prog.protos[pi].id);
                sb_append_str(&lua_out, " (parent=");
                sb_append_u32(&lua_out, prog.protos[pi].parent_id);
                sb_append_str(&lua_out, ", bc=");
                sb_append_u32(&lua_out, prog.protos[pi].sizebc);
                sb_append_str(&lua_out, ")\nlocal _unvisited_p");
                sb_append_u32(&lua_out, prog.protos[pi].id);
                sb_append_str(&lua_out, " = ");
                emit_proto_lua(&prog, &prog.protos[pi], &opts, &lua_out, 0u, 1, NULL, NULL);
                sb_append_str(&lua_out, "\n\n");
            }
        }
    }

    if (opts.add_watermarks != 0) {
        emit_lua_footer(&lua_out, &prog, &ds);
    }

    if (lua_out.err != 0) {
        fprintf(stderr, "Error: out of memory building decompiled Lua output\n");
        rc = 1;
    } else if (write_text_file(out_path, lua_out.data, lua_out.len) != 0) {
        rc = 1;
    } else if (quiet == 0) {
        print_report(in_path, out_path, &prog, &opts, &ds, &lua_out);
    }

    free(auto_out);
    free(ds.proto_visited);
    sb_free(&lua_out);
    lj_program_free(&prog);
    file_free(&fb);
    utf8_argv_free(&uargv);
    return rc;
}
