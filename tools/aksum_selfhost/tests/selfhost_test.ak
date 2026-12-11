import "std/test";
import "std/collections";
import "std/str";

const SH_TOK_INT = 1;
const SH_TOK_IDENT = 2;
const SH_TOK_KW_FUNC = 3;
const SH_TOK_KW_VAR = 4;
const SH_TOK_KW_RETURN = 5;
const SH_TOK_OP = 6;
const SH_TOK_STR = 7;

func sh_is_digit(b: int): bool { return b >= 48 && b <= 57; }
func sh_is_ident_start(b: int): bool { return (b >= 65 && b <= 90) || (b >= 97 && b <= 122) || b == 95 || b >= 128; }
func sh_is_ident_cont(b: int): bool { return sh_is_ident_start(b) || sh_is_digit(b); }

func sh_lex(src: str): int {
    var out = vec_new();
    var n = __ak_str_byte_len(src);
    var p = __ak_str_ptr(src);
    var i = 0;
    while (i < n) {
        var b = __ak_mem_read8(p, i);
        if (b == 32 || b == 9 || b == 10 || b == 13) { i += 1; continue; }
        if (sh_is_digit(b)) {
            var start = i;
            while (i < n && sh_is_digit(__ak_mem_read8(p, i))) { i += 1; }
            svec_push(out, int_to_str(SH_TOK_INT) + ":" + str_slice_bytes(src, start, i));
            continue;
        }
        if (sh_is_ident_start(b)) {
            var start = i;
            while (i < n && sh_is_ident_cont(__ak_mem_read8(p, i))) { i += 1; }
            var word = str_slice_bytes(src, start, i);
            var kind = SH_TOK_IDENT;
            if (word == "func" || word == "ተግባር") { kind = SH_TOK_KW_FUNC; }
            else if (word == "var" || word == "ለውጥ") { kind = SH_TOK_KW_VAR; }
            else if (word == "return" || word == "ተመለስ") { kind = SH_TOK_KW_RETURN; }
            svec_push(out, int_to_str(kind) + ":" + word);
            continue;
        }
        svec_push(out, int_to_str(SH_TOK_OP) + ":" + str_slice_bytes(src, i, i + 1));
        i += 1;
    }
    return out;
}

func main(): int {
    test_suite_begin("selfhost_stage2_unit");
    var toks = sh_lex("ተግባር foo() { ለውጥ ቁጥር = 21 + 21; ተመለስ ቁጥር; }");
    test_check("tok_count", vec_len(toks) >= 12);
    test_eq_s("tok0_geez_func", svec_get(toks, 0), "3:ተግባር");
    test_eq_s("tok5_geez_var", svec_get(toks, 5), "4:ለውጥ");
    test_eq_s("tok6_geez_ident", svec_get(toks, 6), "2:ቁጥር");
    vec_free(toks);
    return 0;
}
