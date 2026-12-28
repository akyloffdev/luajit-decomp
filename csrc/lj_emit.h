#ifndef LJ_EMIT_H
#define LJ_EMIT_H

#include "lj_ir.h"

#define LUAC_DECOMP_VERSION "0.1.0"
#define LUAC_DECOMP_AUTHOR "akyloffdev"
#define LUAC_DECOMP_REPO_URL "https://github.com/akyloffdev/luajit-decomp"
#define LUAC_DECOMP_TG_URL "https://t.me/akyloff_lab"
#define LUAC_DECOMP_CONTACT "@akyloffdev"

void emit_proto_lua(const LjProgram *prog, const LjProto *pt, const DecompOptions *opts, StrBuf *sb,
                    uint32_t indent, int as_anonymous, DecompStats *dstats, const DecompCtx *parent_ctx);
void print_safe_line_slice(const char *text, size_t len, uint32_t start_line, uint32_t max_lines);
uint32_t count_text_lines(const char *text, size_t len);
void emit_lua_header(StrBuf *sb, const char *in_path, const LjProgram *prog, size_t dead_blocks, int add_watermarks);
void emit_lua_footer(StrBuf *sb, const LjProgram *prog, const DecompStats *ds);

#endif
