/// AKSUM 2.1 Self-Hosting Compiler Unit Tests (Lexer, Ethiopic Numerals, AST, Parser, x86-64 Encoder)

import "std/core";
import "std/test";
import "std/collections";
import "../src/common";
import "../src/lexer";
import "../src/ast";
import "../src/parser";
import "../src/x64_rt";

func main(): int {
    test_suite_begin("selfhost_compiler_v21");

    var eb = sh_err_new();
    var toks = lex_tokenize(eb, "unit.ak", "ተግባር foo(): ኢ64 { ለውጥ ሀ = ፪፻፴፬; ተመለስ ሀ; }");
    test_eq_i("lex_no_errors", sh_err_count(eb), 0);
    test_eq_i("lex_tok_kw_func", tok_kind(vec_get(toks, 0)), SH_TOK_KW_FUNC);
    test_eq_i("lex_tok_geez_num", tok_ival(vec_get(toks, 10)), 234);

    var bb = bb_new();
    bb_push_u32_le(bb, 0x12345678);
    test_eq_i("bytebuf_len_4", bb_len(bb), 4);
    test_eq_i("bytebuf_u8_lo", __ak_mem_read8(bb_data(bb), 0), 0x78);
    bb_free(bb);

    var xa = x64_new();
    var l0 = x64_new_label(xa);
    x64_bind(xa, l0);
    x64_mov_imm64(xa, REG_RAX, 42);
    x64_ret(xa);
    test_check("x64_encoder_emits_bytes", x64_pos(xa) >= 6);

    __ak_free(eb);
    return 0;
}
