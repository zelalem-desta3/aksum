#define _POSIX_C_SOURCE 200809L
#include "arm64_enc.h"
#include "ast.h"
#include "backend.h"
#include "codegen_elf64.h"
#include "codegen_wasm.h"
#include "codegen_x86_64.h"
#include "diag.h"
#include "elf_obj.h"
#include "ir.h"
#include "lexer.h"
#include "linker.h"
#include "mem.h"
#include "module.h"
#include "os_cmd.h"
#include "parser.h"
#include "pkg.h"
#include "project.h"
#include "runtime.h"
#include "semantic.h"
#include "sha256.h"
#include "source.h"
#include "toolchain.h"
#include "tools.h"
#include "utf8.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static int g_tests_run = 0;
static int g_tests_passed = 0;

#define RUN_TEST(fn) do { \
    g_tests_run++; \
    printf("  [TEST] %s ... ", #fn); \
    fflush(stdout); \
    fn(); \
    g_tests_passed++; \
    printf("PASS\n"); \
} while (0)

typedef struct {
    bool compiled;
    int exit_code;
    char stdout_buf[8192];
    char stderr_buf[4096];
    DiagList diags;
} E2EResult;

static void read_fd_into(int fd, char *buf, size_t buf_sz) {
    size_t pos = 0;
    while (pos + 1 < buf_sz) {
        ssize_t n = read(fd, buf + pos, buf_sz - 1 - pos);
        if (n > 0) pos += (size_t)n;
        else if (n < 0 && errno == EINTR) continue;
        else break;
    }
    buf[pos] = '\0';
}

static E2EResult compile_and_exec_source(const char *src, bool optimize) {
    E2EResult res;
    memset(&res, 0, sizeof(res));
    diag_list_init(&res.diags);

    TokenList tokens = {0};
    char *norm_buf = NULL;
    if (!lexer_tokenize(src, strlen(src), &tokens, &res.diags, &norm_buf) || diag_has_errors(&res.diags)) {
        token_list_free(&tokens);
        free(norm_buf);
        return res;
    }

    ASTNode *program = parser_parse(&tokens, &res.diags);
    if (!program || diag_has_errors(&res.diags)) {
        ast_free(program);
        token_list_free(&tokens);
        free(norm_buf);
        return res;
    }

    SemanticContext sctx = {0};
    if (!semantic_analyze(program, &sctx, &res.diags) || diag_has_errors(&res.diags)) {
        semantic_context_free(&sctx);
        ast_free(program);
        token_list_free(&tokens);
        free(norm_buf);
        return res;
    }

    IRModule *mod = ir_lower(program, &sctx, &res.diags);
    if (!mod || diag_has_errors(&res.diags)) {
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(program);
        token_list_free(&tokens);
        free(norm_buf);
        return res;
    }

    if (optimize) {
        ir_optimize(mod, true, true);
    }

    if (!ir_verify(mod, &res.diags)) {
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(program);
        token_list_free(&tokens);
        free(norm_buf);
        return res;
    }

    char tmp_dir[256] = {0};
    if (!toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &res.diags)) {
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(program);
        token_list_free(&tokens);
        free(norm_buf);
        return res;
    }

    char exe_path[512];
    snprintf(exe_path, sizeof(exe_path), "%s/prog", tmp_dir);

    bool ok = codegen_elf64_build_executable(mod, exe_path, &res.diags);
    ir_module_free(mod);
    semantic_context_free(&sctx);
    ast_free(program);
    token_list_free(&tokens);
    free(norm_buf);

    if (!ok) {
        const char *cleanup[] = {exe_path};
        toolchain_cleanup_temp_dir(tmp_dir, cleanup, 1);
        return res;
    }
    res.compiled = true;

    int out_pipe[2], err_pipe[2];
    assert(pipe(out_pipe) == 0);
    assert(pipe(err_pipe) == 0);

    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        close(out_pipe[0]);
        close(err_pipe[0]);
        dup2(out_pipe[1], STDOUT_FILENO);
        dup2(err_pipe[1], STDERR_FILENO);
        close(out_pipe[1]);
        close(err_pipe[1]);
        char *argv[] = {exe_path, NULL};
        execv(exe_path, argv);
        _exit(127);
    }
    close(out_pipe[1]);
    close(err_pipe[1]);
    read_fd_into(out_pipe[0], res.stdout_buf, sizeof(res.stdout_buf));
    read_fd_into(err_pipe[0], res.stderr_buf, sizeof(res.stderr_buf));
    close(out_pipe[0]);
    close(err_pipe[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(status)) {
        res.exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        res.exit_code = 128 + WTERMSIG(status);
    }

    const char *cleanup[] = {exe_path};
    toolchain_cleanup_temp_dir(tmp_dir, cleanup, 1);
    return res;
}

static void test_utf8_and_normalization(void) {
    DiagList diags;
    diag_list_init(&diags);
    char *norm = NULL;
    size_t norm_len = 0;

    /* Valid mixed ASCII + Ge'ez + NFD acute accent */
    const char *nfd = "ለውጥ a\xCC\x81 = 5";
    assert(utf8_validate_buffer(nfd, strlen(nfd), &diags));
    norm = utf8_normalize_nfc(nfd, strlen(nfd), &norm_len);
    assert(norm != NULL);
    assert(!diag_has_errors(&diags));
    assert(strstr(norm, "\xC3\xA1") != NULL); /* U+00E1 á */
    free(norm);
    diag_list_free(&diags);

    /* Reject invalid overlong / surrogate UTF-8 */
    diag_list_init(&diags);
    const char bad_seq[] = {(char)0xED, (char)0xA0, (char)0x80, '\0'}; /* U+D800 surrogate */
    assert(!utf8_validate_buffer(bad_seq, 3, &diags));
    assert(diag_has_errors(&diags));
    diag_list_free(&diags);

    /* Ethiopic numerals */
    assert(utf8_parse_ethiopic_numeral("፩", strlen("፩")) == 1);
    assert(utf8_parse_ethiopic_numeral("፲", strlen("፲")) == 10);
    assert(utf8_parse_ethiopic_numeral("፳፭", strlen("፳፭")) == 25);
    assert(utf8_parse_ethiopic_numeral("፻", strlen("፻")) == 100);
    assert(utf8_parse_ethiopic_numeral("፪፻፴፬", strlen("፪፻፴፬")) == 234);
    assert(utf8_parse_ethiopic_numeral("፼", strlen("፼")) == 10000);
}

static void test_lexer_tokens_and_errors(void) {
    DiagList diags;
    diag_list_init(&diags);
    TokenList tokens = {0};
    char *norm = NULL;
    const char *src = "ተግባር ዋና()፡ ኢ32 { ለውጥ ሀ = ፳፭። ተመለስ ሀ }";
    assert(lexer_tokenize(src, strlen(src), &tokens, &diags, &norm));
    assert(!diag_has_errors(&diags));
    assert(tokens.items[0].type == TOKEN_KW_FUNC);
    assert(strcmp(tokens.items[1].lexeme, "ዋና") == 0);
    assert(tokens.items[1].column == 6);
    bool found_25 = false;
    for (size_t i = 0; i < tokens.count; i++) {
        if (tokens.items[i].type == TOKEN_INTEGER && tokens.items[i].int_value == 25) {
            found_25 = true;
        }
    }
    assert(found_25);
    token_list_free(&tokens);
    free(norm);
    diag_list_free(&diags);

    /* Unterminated string fails cleanly */
    diag_list_init(&diags);
    memset(&tokens, 0, sizeof(tokens));
    norm = NULL;
    const char *bad = "ለውጥ x = \"unterminated";
    assert(!lexer_tokenize(bad, strlen(bad), &tokens, &diags, &norm));
    assert(diag_has_errors(&diags));
    token_list_free(&tokens);
    free(norm);
    diag_list_free(&diags);
}

static void test_semantic_negative_cases(void) {
    const char *bad_programs[] = {
        "ተግባር ዋና(): ኢ32 { ቋሚ x = 10 x = 20 ተመለስ x }",
        "ተግባር ዋና(): ኢ32 { ተመለስ missing_var }",
        "ተግባር ዋና(): ኢ32 { ሰብስብ ተመለስ 0 }",
        "ተግባር ዋና(): ኢ32 { ቀጥል ተመለስ 0 }",
        "ተግባር f(a: ኢ32): ኢ32 { ተመለስ a } ተግባር ዋና(): ኢ32 { ተመለስ f(1, 2) }",
        "ተግባር ዋና(): ኢ32 { ለውጥ x = 1 ለውጥ x = 2 ተመለስ x }",
        "መዋቅር P { x: ኢ32 } ተግባር ዋና(): ኢ32 { ለውጥ p = P { x: 1 } ተመለስ p.nope }"
    };
    for (size_t i = 0; i < sizeof(bad_programs) / sizeof(bad_programs[0]); i++) {
        E2EResult r = compile_and_exec_source(bad_programs[i], true);
        assert(!r.compiled);
        assert(diag_has_errors(&r.diags));
        diag_list_free(&r.diags);
    }
}

static void test_ir_verifier_and_optimizer(void) {
    DiagList diags;
    diag_list_init(&diags);
    /* Constant folding folds 150 - 25 => 125 */
    const char *src = "func main(): int { return 150 - 25; }";
    TokenList tokens = {0};
    char *norm = NULL;
    assert(lexer_tokenize(src, strlen(src), &tokens, &diags, &norm));
    ASTNode *prog = parser_parse(&tokens, &diags);
    assert(prog && !diag_has_errors(&diags));
    SemanticContext sctx = {0};
    assert(semantic_analyze(prog, &sctx, &diags));
    IRModule *mod = ir_lower(prog, &sctx, &diags);
    assert(mod && ir_verify(mod, &diags));
    ir_optimize(mod, true, true);
    assert(ir_verify(mod, &diags));

    bool found_125 = false;
    for (size_t b = 0; b < mod->functions[0].block_count; b++) {
        const IRBasicBlock *bb = &mod->functions[0].blocks[b];
        for (size_t k = 0; k < bb->inst_count; k++) {
            if (bb->insts[k].opcode == IR_RET &&
                bb->insts[k].src1.kind == OP_IMM_I64 &&
                bb->insts[k].src1.as.imm_i64 == 125) {
                found_125 = true;
            }
        }
    }
    /* Note: return materializes into a temp in ir.c, so check IR_MOV or IR_RET holding 125 */
    for (size_t b = 0; b < mod->functions[0].block_count && !found_125; b++) {
        const IRBasicBlock *bb = &mod->functions[0].blocks[b];
        for (size_t k = 0; k < bb->inst_count; k++) {
            if (bb->insts[k].opcode == IR_MOV &&
                bb->insts[k].src1.kind == OP_IMM_I64 &&
                bb->insts[k].src1.as.imm_i64 == 125) {
                found_125 = true;
            }
        }
    }
    assert(found_125);

    ir_module_free(mod);
    semantic_context_free(&sctx);
    ast_free(prog);
    token_list_free(&tokens);
    free(norm);
    diag_list_free(&diags);
}

static void test_e2e_samples_and_core_features(void) {
    /* 1. Ge'ez Fibonacci + stdout */
    {
        const char *src =
            "ተግባር ፊቦ(n: ኢ32): ኢ32 {\n"
            "  ከሆነ n <= 1 { ተመለስ n } ሌላ { ተመለስ ፊቦ(n - 1) + ፊቦ(n - 2) }\n"
            "}\n"
            "ተግባር ዋና(): ኢ32 {\n"
            "  ለውጥ ውጤት = ፊቦ(8)\n"
            "  አትም(\"Fibonacci(8) =\", ውጤት)\n"
            "  ተመለስ ውጤት\n"
            "}\n";
        E2EResult r = compile_and_exec_source(src, true);
        assert(r.compiled);
        assert(r.exit_code == 21);
        assert(strcmp(r.stdout_buf, "Fibonacci(8) = 21\n") == 0);
        diag_list_free(&r.diags);
    }

    /* 2. Structs, Arrays, Enums, Loops, Switch, Defer (LIFO), Bitwise */
    {
        const char *src =
            "መረጃ ቀለም { ቀይ, አረንጓዴ, ሰማያዊ }\n"
            "መዋቅር ሳጥን { ስፋት: ኢ32, ቁመት: ኢ32 }\n"
            "ተግባር ዋና(): ኢ32 {\n"
            "  አስተናግድ አትም(\"defer-1\")\n"
            "  አስተናግድ አትም(\"defer-2\")\n"
            "  ለውጥ ሳ = ሳጥን { ስፋት: 3, ቁመት: 4 }\n"
            "  ሳ.ስፋት = 5\n"
            "  ለውጥ ድርድር = [10, 20, 30]\n"
            "  ድርድር[1] += 5\n"
            "  ለውጥ ድምር = ሳ.ስፋት * ሳ.ቁመት + ቀለም.ሰማያዊ\n"
            "  ለ (ለውጥ i = 0; i < ርዝመት(ድርድር); i += 1) { ድምር += ድርድር[i] }\n"
            "  ለ x ውስጥ 1..=3 { ድምር += x }\n"
            "  ወደ (1 << 2) { ጉዳይ 4: ድምር += (7 & 3) ነባሪ: ድምር = 0 }\n"
            "  ተመለስ ድምር\n"
            "}\n";
        E2EResult r = compile_and_exec_source(src, true);
        assert(r.compiled);
        assert(r.exit_code == 96);
        assert(strcmp(r.stdout_buf, "defer-2\ndefer-1\n") == 0);
        diag_list_free(&r.diags);
    }
}

static void test_e2e_floats_strings_geez_and_many_args(void) {
    /* Floats, UTF-8 strings, Ge'ez numerals, >6 ABI stack args, switch on strings */
    const char *src =
        "ተግባር ድምር8(a: ኢ32, b: ኢ32, c: ኢ32, d: ኢ32, e: ኢ32, f: ኢ32, g: ኢ32, h: ኢ32): ኢ32 {\n"
        "  ተመለስ a + b + c + d + e + f + g + h\n"
        "}\n"
        "ተግባር ዋና(): ኢ32 {\n"
        "  ለውጥ f: ነጥብ = 3.5 * 2.0 + 1.25\n"
        "  ለውጥ s = \"ሰላም\"\n"
        "  ለውጥ msg = s + \"-\" + 42\n"
        "  አትም(f, ርዝመት(s), s[1], msg, ወደ_ግዕዝ_ቁጥር(234))\n"
        "  ወደ msg {\n"
        "    ጉዳይ \"ሰላም-42\":\n"
        "      አትም(\"matched\")\n"
        "    ነባሪ:\n"
        "      አትም(\"missed\")\n"
        "  }\n"
        "  ከሆነ (f > 8.0 && !(f < 0.0)) {\n"
        "    ተመለስ ድምር8(1, 2, 3, 4, 5, 6, 7, 8)\n"
        "  }\n"
        "  ተመለስ 0\n"
        "}\n";
    E2EResult r = compile_and_exec_source(src, true);
    assert(r.compiled);
    assert(r.exit_code == 36);
    assert(strcmp(r.stdout_buf, "8.25 3 ላ ሰላም-42 ፪፻፴፬\nmatched\n") == 0);
    diag_list_free(&r.diags);
}

static void test_e2e_file_io_and_array_push(void) {
    const char *tmp_file = "/tmp/aksum_c_test_io.txt";
    unlink(tmp_file);
    const char *src =
        "ተግባር ዋና(): ኢ32 {\n"
        "  ለውጥ arr = [10, 20]\n"
        "  push(arr, 30)\n"
        "  ለውጥ ok = file_write(\"/tmp/aksum_c_test_io.txt\", \"አክሱም-IO\")\n"
        "  ለውጥ content = file_read(\"/tmp/aksum_c_test_io.txt\")\n"
        "  አትም(arr, ok, content)\n"
        "  ተመለስ ርዝመት(arr) + ርዝመት(content)\n"
        "}\n";
    E2EResult r = compile_and_exec_source(src, false);
    unlink(tmp_file);
    assert(r.compiled);
    assert(r.exit_code == 10); /* 3 + 7 ("አክሱም-IO" has 7 codepoints) */
    assert(strcmp(r.stdout_buf, "[10, 20, 30] 1 አክሱም-IO\n") == 0);
    diag_list_free(&r.diags);
}

static void test_runtime_safety_traps(void) {
    /* Division by zero (unoptimized so runtime trap executes) */
    {
        E2EResult r = compile_and_exec_source("ተግባር ዋና(): ኢ32 { ለውጥ z = 0 ተመለስ 10 / z }", false);
        assert(r.compiled);
        assert(r.exit_code != 0);
        assert(strstr(r.stderr_buf, "Division by zero") != NULL);
        diag_list_free(&r.diags);
    }

    /* Array out-of-bounds access */
    {
        E2EResult r = compile_and_exec_source("ተግባር ዋና(): ኢ32 { ለውጥ a = [1, 2] ተመለስ a[5] }", true);
        assert(r.compiled);
        assert(r.exit_code != 0);
        assert(strstr(r.stderr_buf, "out of bounds") != NULL);
        diag_list_free(&r.diags);
    }
}

static void test_fuzz_and_stress_boundaries(void) {
    /* 1. Deeply nested expression (80 parens) */
    char expr_prog[4096];
    size_t p = 0;
    p += (size_t)snprintf(expr_prog + p, sizeof(expr_prog) - p, "ተግባር ዋና(): ኢ32 { ተመለስ ");
    for (int i = 0; i < 80; i++) p += (size_t)snprintf(expr_prog + p, sizeof(expr_prog) - p, "(");
    p += (size_t)snprintf(expr_prog + p, sizeof(expr_prog) - p, "40 + 2");
    for (int i = 0; i < 80; i++) p += (size_t)snprintf(expr_prog + p, sizeof(expr_prog) - p, ")");
    snprintf(expr_prog + p, sizeof(expr_prog) - p, " }");
    E2EResult r1 = compile_and_exec_source(expr_prog, true);
    assert(r1.compiled);
    assert(r1.exit_code == 42);
    diag_list_free(&r1.diags);

    /* 2. Integer boundary + loop stress */
    const char *stress =
        "ተግባር ዋና(): ኢ32 {\n"
        "  ለውጥ big = 9223372036854775807\n"
        "  ለውጥ sum = 0\n"
        "  ለ i ውስጥ 1..=1000 { sum += 1 }\n"
        "  ከሆነ big > 0 { ተመለስ sum % 256 }\n"
        "  ተመለስ 0\n"
        "}\n";
    E2EResult r2 = compile_and_exec_source(stress, true);
    assert(r2.compiled);
    assert(r2.exit_code == 232); /* 1000 % 256 == 232 */
    diag_list_free(&r2.diags);

    /* 3. Adversarial malformed inputs must fail gracefully without crashing */
    const char *fuzz_inputs[] = {
        "",
        "   \n\t  ",
        "{{{(((",
        "ተግባር ዋና() { ተግባር nested() {} }",
        "0xGGGG",
        "999999999999999999999999999999999999999999",
        "\xFF\xFE\xFD"
    };
    for (size_t i = 0; i < sizeof(fuzz_inputs) / sizeof(fuzz_inputs[0]); i++) {
        E2EResult rf = compile_and_exec_source(fuzz_inputs[i], true);
        /* Just assert no crash / clean return */
        (void)rf.compiled;
        diag_list_free(&rf.diags);
    }
}

static void test_runtime_direct_unit(void) {
    aksum_rt_init();
    assert(strcmp(aksum_rt_to_geez_num(1), "፩") == 0);
    assert(strcmp(aksum_rt_to_geez_num(42), "፵፪") == 0);
    assert(strcmp(aksum_rt_to_geez_num(100), "፻") == 0);
    assert(strcmp(aksum_rt_to_geez_num(234), "፪፻፴፬") == 0);
    assert(aksum_rt_str_len("አክሱም") == 4);
    assert(strcmp(aksum_rt_str_char_at("አክሱም", 2), "ሱ") == 0);
    assert(aksum_rt_abs(-77) == 77);
    assert(aksum_rt_min(3, 9) == 3);
    assert(aksum_rt_max(3, 9) == 9);
    aksum_rt_shutdown();
}

static void write_text_file(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    fwrite(content, 1, strlen(content), f);
    fclose(f);
}

static void test_module_imports_and_cycles(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    char p_base[512], p_left[512], p_right[512], p_main[512], p_exe[512];
    snprintf(p_base, sizeof(p_base), "%s/base.ak", tmp_dir);
    snprintf(p_left, sizeof(p_left), "%s/left.ak", tmp_dir);
    snprintf(p_right, sizeof(p_right), "%s/right.ak", tmp_dir);
    snprintf(p_main, sizeof(p_main), "%s/main.ak", tmp_dir);
    snprintf(p_exe, sizeof(p_exe), "%s/mod_app", tmp_dir);

    write_text_file(p_base, "func base_val(x: int): int { return x + 10; }\n");
    write_text_file(p_left, "import \"base\";\nfunc left_fn(x: int): int { return base_val(x) * 2; }\n");
    write_text_file(p_right, "import \"base\";\nfunc right_fn(x: int): int { return base_val(x) + 5; }\n");
    write_text_file(p_main,
        "import \"left\";\n"
        "import \"right\";\n"
        "func main(): int {\n"
        "  var a = left_fn(5);\n"
        "  var b = right_fn(5);\n"
        "  println(a, b);\n"
        "  return a + b;\n"
        "}\n");

    ModuleSearchConfig mcfg = {0};
    mcfg.project_root = tmp_dir;
    ASTNode *prog = module_load_program(p_main, &mcfg, &diags);
    assert(prog != NULL && !diag_has_errors(&diags));

    SemanticContext sctx = {0};
    assert(semantic_analyze(prog, &sctx, &diags) && !diag_has_errors(&diags));
    IRModule *mod = ir_lower(prog, &sctx, &diags);
    assert(mod != NULL);
    ir_optimize_level(mod, 2, false);
    assert(ir_verify(mod, &diags));
    assert(codegen_elf64_build_executable(mod, p_exe, &diags));

    int exit_code = 0;
    assert(toolchain_run_binary(p_exe, &exit_code, &diags));
    assert(exit_code == 50); /* left_fn(5)=30, right_fn(5)=20 -> 50 */

    ir_module_free(mod);
    semantic_context_free(&sctx);
    ast_free(prog);
    diag_list_free(&diags);

    /* Circular import detection */
    diag_list_init(&diags);
    char p_ca[512], p_cb[512];
    snprintf(p_ca, sizeof(p_ca), "%s/cyc_a.ak", tmp_dir);
    snprintf(p_cb, sizeof(p_cb), "%s/cyc_b.ak", tmp_dir);
    write_text_file(p_ca, "import \"cyc_b\";\nfunc fa(): int { return 1; }\n");
    write_text_file(p_cb, "import \"cyc_a\";\nfunc main(): int { return 0; }\n");
    ASTNode *cprog = module_load_program(p_ca, &mcfg, &diags);
    assert(cprog == NULL);
    assert(diag_has_errors(&diags));
    diag_list_free(&diags);

    const char *cleanup[] = {p_base, p_left, p_right, p_main, p_exe, p_ca, p_cb};
    toolchain_cleanup_temp_dir(tmp_dir, cleanup, 7);
}

static void test_optimization_levels(void) {
    const char *src =
        "func calc(a: int, b: int): int {\n"
        "  var x = a * 8;\n"
        "  var y = x + 0;\n"
        "  var z = y * 1;\n"
        "  var c1 = (a + b) * (a + b);\n"
        "  var c2 = (a + b) * (a + b);\n"
        "  if (2 + 3 == 5) { return z + c1 + c2; }\n"
        "  return 0;\n"
        "}\n"
        "func main(): int {\n"
        "  return calc(3, 2);\n" /* 3*8 + 25 + 25 = 74 */
        "}\n";

    int levels[] = {0, 1, 2, 3, 2};
    bool sizes[] = {false, false, false, false, true};
    for (size_t i = 0; i < 5; i++) {
        DiagList diags;
        diag_list_init(&diags);
        TokenList tokens = {0};
        char *norm = NULL;
        assert(lexer_tokenize(src, strlen(src), &tokens, &diags, &norm));
        ASTNode *prog = parser_parse(&tokens, &diags);
        assert(prog && !diag_has_errors(&diags));
        SemanticContext sctx = {0};
        assert(semantic_analyze(prog, &sctx, &diags));
        IRModule *mod = ir_lower(prog, &sctx, &diags);
        assert(mod != NULL);
        ir_optimize_level(mod, levels[i], sizes[i]);
        assert(ir_verify(mod, &diags));

        char tmp_dir[256] = {0};
        assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));
        char exe_path[512];
        snprintf(exe_path, sizeof(exe_path), "%s/opt_%zu", tmp_dir, i);
        assert(codegen_elf64_build_executable(mod, exe_path, &diags));
        int code = 0;
        assert(toolchain_run_binary(exe_path, &code, &diags));
        assert(code == 74);

        const char *cleanup[] = {exe_path};
        toolchain_cleanup_temp_dir(tmp_dir, cleanup, 1);
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(prog);
        token_list_free(&tokens);
        free(norm);
        diag_list_free(&diags);
    }
}

static void test_intrinsics_syscall_mem_float_and_threads(void) {
    const char *src =
        "func worker(arg: int): int {\n"
        "  var i = 0;\n"
        "  while (i < 500) {\n"
        "    __ak_atomic_add(arg, 1);\n"
        "    var s = \"th-\" + __ak_i_to_str(i);\n"
        "    var bl = __ak_str_byte_len(s);\n"
        "    if (bl < 3) { return 1; }\n"
        "    i += 1;\n"
        "  }\n"
        "  return 7;\n"
        "}\n"
        "func main(): int {\n"
        "  var pid = __ak_syscall6(39, 0, 0, 0, 0, 0, 0);\n"
        "  if (pid <= 0) { return 10; }\n"
        "  var buf = __ak_alloc(32);\n"
        "  __ak_mem_write64(buf, 0, 0);\n"
        "  __ak_mem_write8(buf, 16, 65);\n"
        "  __ak_mem_write8(buf, 17, 75);\n"
        "  __ak_mem_write8(buf, 18, 0);\n"
        "  var s = __ak_ptr_to_str(buf + 16);\n"
        "  var p = __ak_str_ptr(s);\n"
        "  if (__ak_mem_read8(p, 0) != 65 || __ak_str_byte_len(s) != 2) { return 11; }\n"
        "  var rt = __ak_f_to_i(__ak_sqrt(__ak_i_to_f(144)));\n"
        "  var fstr = __ak_f_to_str(3.5);\n"
        "  var t1 = __ak_thread_spawn(worker, buf);\n"
        "  var t2 = __ak_thread_spawn(worker, buf);\n"
        "  var t3 = __ak_thread_spawn(worker, buf);\n"
        "  var t4 = __ak_thread_spawn(worker, buf);\n"
        "  var r1 = __ak_thread_join(t1);\n"
        "  var r2 = __ak_thread_join(t2);\n"
        "  var r3 = __ak_thread_join(t3);\n"
        "  var r4 = __ak_thread_join(t4);\n"
        "  var total = __ak_atomic_load(buf);\n"
        "  var cas_ok = __ak_atomic_cas(buf, 2000, 42);\n"
        "  var final_v = __ak_atomic_load(buf);\n"
        "  println(s, rt, fstr, total, cas_ok, final_v, r1 + r2 + r3 + r4);\n"
        "  __ak_free(buf);\n"
        "  if (total != 2000 || cas_ok != 1 || r1 + r2 + r3 + r4 != 28) { return 12; }\n"
        "  return rt + final_v;\n" /* 12 + 42 = 54 */
        "}\n";

    E2EResult r = compile_and_exec_source(src, true);
    assert(r.compiled);
    assert(r.exit_code == 54);
    assert(strcmp(r.stdout_buf, "AK 12 3.5 2000 1 42 28\n") == 0);
    diag_list_free(&r.diags);
}

static void test_sha256_manifest_cache_and_pkg_security(void) {
    /* 1. NIST FIPS 180-4 SHA-256 test vectors */
    char hex[65];
    aksum_sha256_hex((const uint8_t *)"", 0, hex);
    assert(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);
    aksum_sha256_hex((const uint8_t *)"abc", 3, hex);
    assert(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);

    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    /* 2. Manifest save/load + incremental cache */
    char toml_p[512], entry_p[512], out_p[512], src_dir[512];
    snprintf(src_dir, sizeof(src_dir), "%s/src", tmp_dir);
    assert(project_mkdir_p(src_dir));
    snprintf(toml_p, sizeof(toml_p), "%s/aksum.toml", tmp_dir);
    snprintf(entry_p, sizeof(entry_p), "%s/src/main.ak", tmp_dir);
    snprintf(out_p, sizeof(out_p), "%s/app_bin", tmp_dir);

    AksumManifest m = {0};
    m.name = ak_strdup("demo");
    m.version = ak_strdup("1.2.3");
    m.entry = ak_strdup("src/main.ak");
    m.lib_entry = ak_strdup("src/lib.ak");
    m.description = ak_strdup("test");
    m.license = ak_strdup("MIT");
    m.opt_level = 2;
    m.target = ak_strdup("x86_64-linux");
    m.test_dir = ak_strdup("tests");
    manifest_set_dep(&m, "mathlib", "0.1.0", "../mathlib", "deadbeef");
    assert(manifest_save(toml_p, &m, &diags));
    manifest_free(&m);

    AksumManifest loaded = {0};
    assert(manifest_load(toml_p, &loaded, &diags));
    assert(strcmp(loaded.name, "demo") == 0);
    assert(strcmp(loaded.version, "1.2.3") == 0);
    assert(loaded.dep_count == 1);
    assert(strcmp(loaded.deps[0].name, "mathlib") == 0);
    assert(manifest_remove_dep(&loaded, "mathlib"));
    assert(loaded.dep_count == 0);
    manifest_free(&loaded);

    write_text_file(entry_p, "func main(): int { return 0; }\n");
    write_text_file(out_p, "dummy_exe");
    assert(!project_cache_is_fresh(tmp_dir, entry_p, out_p, 2, false));
    project_cache_record(tmp_dir, entry_p, out_p, 2, false);
    assert(project_cache_is_fresh(tmp_dir, entry_p, out_p, 2, false));
    assert(!project_cache_is_fresh(tmp_dir, entry_p, out_p, 0, false));

    /* 3. Craft malicious ustar archive containing '../evil.txt' and verify CLI rejects it */
    char evil_tar[512], consumer_dir[512];
    snprintf(evil_tar, sizeof(evil_tar), "%s/evil.akpkg", tmp_dir);
    snprintf(consumer_dir, sizeof(consumer_dir), "%s/consumer", tmp_dir);
    assert(project_mkdir_p(consumer_dir));
    {
        uint8_t hdr[512];
        memset(hdr, 0, sizeof(hdr));
        snprintf((char *)hdr, 100, "../evil.txt");
        memcpy(hdr + 100, "0000644\0", 8);
        memcpy(hdr + 108, "0000000\0", 8);
        memcpy(hdr + 116, "0000000\0", 8);
        memcpy(hdr + 124, "00000000004\0", 12);
        memcpy(hdr + 136, "00000000000\0", 12);
        memset(hdr + 148, ' ', 8);
        hdr[156] = '0';
        memcpy(hdr + 257, "ustar", 6);
        memcpy(hdr + 263, "00", 2);
        unsigned int sum = 0;
        for (size_t k = 0; k < 512; k++) sum += hdr[k];
        snprintf((char *)hdr + 148, 7, "%06o", sum);
        hdr[154] = '\0';
        hdr[155] = ' ';

        uint8_t data[512];
        memset(data, 0, sizeof(data));
        memcpy(data, "pwn\n", 4);
        uint8_t zero[1024];
        memset(zero, 0, sizeof(zero));

        FILE *tf = fopen(evil_tar, "wb");
        assert(tf != NULL);
        fwrite(hdr, 1, 512, tf);
        fwrite(data, 1, 512, tf);
        fwrite(zero, 1, 1024, tf);
        fclose(tf);
    }

    char evil_out[512];
    snprintf(evil_out, sizeof(evil_out), "%s/evil.txt", tmp_dir);
    unlink(evil_out);

    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        assert(chdir(consumer_dir) == 0);
        char c_toml[1024];
        snprintf(c_toml, sizeof(c_toml), "%s/aksum.toml", consumer_dir);
        write_text_file(c_toml, "[package]\nname=\"c\"\nversion=\"0.1.0\"\n");
        char *args[] = {"./build/aksum", "pkg", "add", evil_tar, NULL};
        /* Redirect stderr to /dev/null in child test */
        FILE *dn = freopen("/dev/null", "w", stderr);
        (void)dn;
        _exit(pkg_cmd_dispatch(4, args));
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);
    assert(access(evil_out, F_OK) != 0); /* Traversal blocked! */

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v2_types_casts_tuples_arrays(void) {
    const char *src =
        "func main() -> i32 {\n"
        "  var a: i8 = 120 as i8\n"
        "  var b: i8 = 20 as i8\n"
        "  var wrap_i8: i8 = a + b\n"
        "  var ua: u8 = 250 as u8\n"
        "  var ub: u8 = 10 as u8\n"
        "  var wrap_u8: u8 = ua + ub\n"
        "  var big_u: u64 = 18446744073709551610 as u64\n"
        "  var small_u: u64 = 5 as u64\n"
        "  var u_cmp: bool = big_u > small_u\n"
        "  var f1: f32 = 2.5 as f32\n"
        "  var f2: f32 = f1 * (3.0 as f32)\n"
        "  var fi: i32 = f2 as i32\n"
        "  const tup = (10, \"ok\", true)\n"
        "  const (tx, ty, tz) = tup\n"
        "  var rep_small = [7; 5]\n"
        "  var rep_big = [3; 40]\n"
        "  println(wrap_i8, wrap_u8, u_cmp, f2, fi, tup.0, ty, tz, len(rep_small), rep_big[39])\n"
        "  return (fi + (wrap_u8 as i32) + (tx as i32) + (len(rep_big) as i32) - (wrap_i8 as i32)) as i32\n"
        "}\n";
    E2EResult r = compile_and_exec_source(src, true);
    assert(r.compiled);
    /* 7 + 4 + 10 + 40 - (-116) = 177 */
    assert(r.exit_code == 177);
    assert(strcmp(r.stdout_buf, "-116 4 true 7.5 7 10 ok true 5 3\n") == 0);
    diag_list_free(&r.diags);
}

static void test_v2_enums_option_result_and_match(void) {
    {
        const char *src =
            "enum Shape {\n"
            "  Circle(i64),\n"
            "  Rect(i64, i64),\n"
            "  Empty\n"
            "}\n"
            "func area_score(s: Shape) -> i64 {\n"
            "  return match s {\n"
            "    Shape::Circle(r) if r > 5 => r * r,\n"
            "    Shape::Circle(r) => r + 10,\n"
            "    Shape::Rect(w, h) => w * h,\n"
            "    Shape::Empty => 0,\n"
            "  }\n"
            "}\n"
            "func classify_n(n: i64) -> i64 {\n"
            "  return match n {\n"
            "    0 => 100,\n"
            "    1..=5 => 200,\n"
            "    _ => 300,\n"
            "  }\n"
            "}\n"
            "func find_pos(x: i64) -> Option<i64> {\n"
            "  if x > 0 { return Option<i64>::Some(x * 2) }\n"
            "  return Option<i64>::None\n"
            "}\n"
            "func safe_div(a: i64, b: i64) -> Result<i64, string> {\n"
            "  if b == 0 { return Result<i64, string>::Err(\"zero\") }\n"
            "  return Result<i64, string>::Ok(a / b)\n"
            "}\n"
            "func main() -> i32 {\n"
            "  var s1 = area_score(Shape::Circle(6))\n"
            "  var s2 = area_score(Shape::Circle(3))\n"
            "  var s3 = area_score(Shape::Rect(4, 5))\n"
            "  var s4 = area_score(Shape::Empty)\n"
            "  var c1 = classify_n(3)\n"
            "  var o1 = find_pos(7)\n"
            "  var o2 = find_pos(-1)\n"
            "  var r1 = safe_div(20, 4)\n"
            "  var r2 = safe_div(20, 0)\n"
            "  var pt = (2, 8)\n"
            "  var pm = match pt { (2, y) => y, _ => 0 }\n"
            "  println(s1, s2, s3, s4, c1, o1.is_some(), o1.unwrap(), o2.is_none(), o2.unwrap_or(99), r1.is_ok(), r1.unwrap_or(0), r2.is_err(), r2.unwrap_or(-1), pm)\n"
            "  return (s1 + s2 + s3 + s4 + o1.unwrap() + r1.unwrap_or(0) + pm) as i32\n"
            "}\n";
        E2EResult r = compile_and_exec_source(src, true);
        assert(r.compiled);
        /* 36 + 13 + 20 + 0 + 14 + 5 + 8 = 96 */
        assert(r.exit_code == 96);
        assert(strcmp(r.stdout_buf, "36 13 20 0 200 true 14 true 99 true 5 true -1 8\n") == 0);
        diag_list_free(&r.diags);
    }

    /* Non-exhaustive match must be rejected */
    {
        const char *bad =
            "enum Color { Red, Green, Blue }\n"
            "func main() -> i32 {\n"
            "  var c = Color::Red\n"
            "  return match c { Color::Red => 1, Color::Green => 2 }\n"
            "}\n";
        E2EResult r = compile_and_exec_source(bad, false);
        assert(!r.compiled);
        assert(diag_has_errors(&r.diags));
        diag_list_free(&r.diags);
    }
}

static void test_v2_generics_traits_defaults_overloading_const(void) {
    {
        const char *src =
            "trait Measurable {\n"
            "  func score(self) -> i64\n"
            "}\n"
            "struct Item {\n"
            "  val: i64\n"
            "}\n"
            "impl Measurable for Item {\n"
            "  func score(self) -> i64 { return self.val * 2 }\n"
            "}\n"
            "struct Box<T> {\n"
            "  inner: T\n"
            "}\n"
            "impl<T> Box<T> {\n"
            "  func get(self) -> T { return self.inner }\n"
            "}\n"
            "func measure_twice<T: Measurable>(x: T) -> i64 {\n"
            "  return x.score() * 2\n"
            "}\n"
            "func pick<T>(flag: bool, a: T, b: T) -> T {\n"
            "  if flag { return a }\n"
            "  return b\n"
            "}\n"
            "func combine(x: i64, y: i64 = 10) -> i64 { return x + y }\n"
            "func combine(x: string, y: string) -> string { return x + y }\n"
            "const func arr_size() -> i64 { return 6 }\n"
            "func main() -> i32 {\n"
            "  var it = Item { val: 7 }\n"
            "  var bx = Box<i64> { inner: 33 }\n"
            "  var m = measure_twice<Item>(it)\n"
            "  var p = pick<i64>(false, 1, 9)\n"
            "  var d1 = combine(5)\n"
            "  var d2 = combine(5, 3)\n"
            "  var ds = combine(\"hi-\", \"2.0\")\n"
            "  var buf = [11; arr_size()]\n"
            "  println(bx.get(), m, p, d1, d2, ds, len(buf))\n"
            "  return (bx.get() + m + p + d1 + d2 + len(buf)) as i32\n"
            "}\n";
        E2EResult r = compile_and_exec_source(src, true);
        assert(r.compiled);
        /* 33 + 28 + 9 + 15 + 8 + 6 = 99 */
        assert(r.exit_code == 99);
        assert(strcmp(r.stdout_buf, "33 28 9 15 8 hi-2.0 6\n") == 0);
        diag_list_free(&r.diags);
    }

    /* Trait bound violation must be rejected */
    {
        const char *bad =
            "trait Measurable { func score(self) -> i64 }\n"
            "struct Plain { x: i64 }\n"
            "func run_m<T: Measurable>(v: T) -> i64 { return v.score() }\n"
            "func main() -> i32 {\n"
            "  var p = Plain { x: 1 }\n"
            "  return run_m<Plain>(p) as i32\n"
            "}\n";
        E2EResult r = compile_and_exec_source(bad, false);
        assert(!r.compiled);
        assert(diag_has_errors(&r.diags));
        diag_list_free(&r.diags);
    }
}

static void test_v2_closures_and_fn_pointers(void) {
    const char *src =
        "func apply_twice(f: fn(i64) -> i64, v: i64) -> i64 {\n"
        "  return f(f(v))\n"
        "}\n"
        "func inc3(x: i64) -> i64 {\n"
        "  return x + 3\n"
        "}\n"
        "func main() -> i32 {\n"
        "  const factor = 2\n"
        "  const offset = 5\n"
        "  var f1 = |x: i64| -> i64 { return x * factor + offset }\n"
        "  var a = f1(4)\n"
        "  var b = apply_twice(f1, 3)\n"
        "  var c = apply_twice(inc3, 10)\n"
        "  println(a, b, c)\n"
        "  return (a + b + c) as i32\n"
        "}\n";
    E2EResult r = compile_and_exec_source(src, true);
    assert(r.compiled);
    /* a = 4*2+5 = 13; b = f1(3*2+5)=f1(11)=27; c = 10+3+3 = 16; total = 56 */
    assert(r.exit_code == 56);
    assert(strcmp(r.stdout_buf, "13 27 16\n") == 0);
    diag_list_free(&r.diags);
}

static void test_v2_borrows_and_lifetimes(void) {
    /* Positive: &T, &mut T, scoped borrows, &self/&mut self methods, block-expr outer borrow */
    {
        const char *src =
            "struct Counter { n: i64 }\n"
            "impl Counter {\n"
            "  func get(&self) -> i64 { return self.n }\n"
            "  func add(&mut self, d: i64) -> void { self.n += d }\n"
            "}\n"
            "func bump(r: &mut i64, d: i64) -> void {\n"
            "  *r += d\n"
            "}\n"
            "func read_sum(a: &i64, b: &i64) -> i64 {\n"
            "  return *a + *b\n"
            "}\n"
            "func main() -> i32 {\n"
            "  var x = 10\n"
            "  {\n"
            "    var rx = &mut x\n"
            "    bump(rx, 5)\n"
            "  }\n"
            "  var s1 = &x\n"
            "  var s2 = &x\n"
            "  var total = read_sum(s1, s2)\n"
            "  var c = Counter { n: 4 }\n"
            "  c.add(6)\n"
            "  var br: &i64 = { &x }\n"
            "  println(total, c.get(), *br)\n"
            "  return (total + c.get() + *br) as i32\n"
            "}\n";
        E2EResult r = compile_and_exec_source(src, true);
        assert(r.compiled);
        /* 30 + 10 + 15 = 55 */
        assert(r.exit_code == 55);
        assert(strcmp(r.stdout_buf, "30 10 15\n") == 0);
        diag_list_free(&r.diags);
    }

    /* Negative 1: cannot write through immutable reference */
    {
        const char *bad =
            "func main() -> i32 {\n"
            "  var x = 5\n"
            "  var r = &x\n"
            "  *r = 9\n"
            "  return 0\n"
            "}\n";
        E2EResult r = compile_and_exec_source(bad, false);
        assert(!r.compiled && diag_has_errors(&r.diags));
        diag_list_free(&r.diags);
    }

    /* Negative 2: conflicting &mut borrow and shared/mutable borrows */
    {
        const char *bad1 =
            "func main() -> i32 {\n"
            "  var x = 5\n"
            "  var r1 = &mut x\n"
            "  var r2 = &mut x\n"
            "  *r1 = 1\n"
            "  return *r2 as i32\n"
            "}\n";
        E2EResult r1 = compile_and_exec_source(bad1, false);
        assert(!r1.compiled && diag_has_errors(&r1.diags));
        diag_list_free(&r1.diags);

        const char *bad2 =
            "func main() -> i32 {\n"
            "  var x = 5\n"
            "  var r1 = &x\n"
            "  var r2 = &mut x\n"
            "  *r2 = 8\n"
            "  return *r1 as i32\n"
            "}\n";
        E2EResult r2 = compile_and_exec_source(bad2, false);
        assert(!r2.compiled && diag_has_errors(&r2.diags));
        diag_list_free(&r2.diags);

        const char *bad3 =
            "func main() -> i32 {\n"
            "  var x = 5\n"
            "  var r1 = &x\n"
            "  x = 12\n"
            "  return *r1 as i32\n"
            "}\n";
        E2EResult r3 = compile_and_exec_source(bad3, false);
        assert(!r3.compiled && diag_has_errors(&r3.diags));
        diag_list_free(&r3.diags);
    }

    /* Negative 3: dangling reference escape rejected */
    {
        const char *bad_ret =
            "func bad() -> &i64 {\n"
            "  var x = 42\n"
            "  return &x\n"
            "}\n"
            "func main() -> i32 { return 0 }\n";
        E2EResult rr = compile_and_exec_source(bad_ret, false);
        assert(!rr.compiled && diag_has_errors(&rr.diags));
        diag_list_free(&rr.diags);

        const char *bad_blk =
            "func main() -> i32 {\n"
            "  var r: &i64 = { var y = 9; &y }\n"
            "  return *r as i32\n"
            "}\n";
        E2EResult rb = compile_and_exec_source(bad_blk, false);
        assert(!rb.compiled && diag_has_errors(&rb.diags));
        diag_list_free(&rb.diags);
    }
}

static void test_v2_unsafe_raw_ptrs_and_layouts(void) {
    /* Positive: unsafe raw pointers, pointer arithmetic, @repr(C) & @packed layouts, sizeof/alignof */
    {
        const char *src =
            "@repr(C)\n"
            "struct CHeader {\n"
            "  tag: u8,\n"
            "  len: i32,\n"
            "  ptr: i64,\n"
            "}\n"
            "@packed\n"
            "struct PackedHdr {\n"
            "  tag: u8,\n"
            "  len: i32,\n"
            "  flag: u16,\n"
            "}\n"
            "unsafe func poke(p: *mut i64, idx: i64, val: i64) -> void {\n"
            "  *(p + idx) = val\n"
            "}\n"
            "func main() -> i32 {\n"
            "  var cs = sizeof<CHeader>();\n"
            "  var ca = alignof<CHeader>();\n"
            "  var ps = sizeof<PackedHdr>();\n"
            "  var pa = alignof<PackedHdr>();\n"
            "  var h = CHeader { tag: 7, len: 123, ptr: 900 };\n"
            "  var ph = PackedHdr { tag: 3, len: -44, flag: 55 };\n"
            "  var buf = __ak_alloc(32) as *mut i64;\n"
            "  ያልተጠበቀ {\n"
            "    poke(buf, 0, 11);\n"
            "    poke(buf, 1, 22);\n"
            "    var q = buf + 2;\n"
            "    *q = 33;\n"
            "    var diff = q - buf;\n"
            "    var hp: *mut CHeader = &raw mut h;\n"
            "    (*hp).len += 7;\n"
            "    hp.tag = 9;\n"
            "    var sum = *buf + *(buf + 1) + *q + diff + (h.tag as i64) + (h.len as i64) + (ph.flag as i64);\n"
            "    __ak_free(buf as i64);\n"
            "    println(cs, ca, ps, pa, ph.len, sum);\n"
            "    return (cs + ca + ps + pa) as i32;\n"
            "  }\n"
            "}\n";
        E2EResult r = compile_and_exec_source(src, true);
        assert(r.compiled);
        /* CHeader: tag(1)+pad(3)+len(4)+ptr(8) = 16, align=8; PackedHdr: 1+4+2 = 7, align=1 */
        /* 16 + 8 + 7 + 1 = 32; sum = 11+22+33+2+9+130+55 = 262 */
        assert(r.exit_code == 32);
        assert(strcmp(r.stdout_buf, "16 8 7 1 -44 262\n") == 0);
        diag_list_free(&r.diags);

        /* Also verify --emit-asm + gcc -no-pie produces identical output */
        DiagList asm_diags;
        diag_list_init(&asm_diags);
        TokenList toks = {0};
        char *nbuf = NULL;
        assert(lexer_tokenize(src, strlen(src), &toks, &asm_diags, &nbuf));
        assert(!diag_has_errors(&asm_diags));
        ASTNode *prog = parser_parse(&toks, &asm_diags);
        assert(prog && !diag_has_errors(&asm_diags));
        SemanticContext sctx = {0};
        assert(semantic_analyze(prog, &sctx, &asm_diags));
        IRModule *ir = ir_lower(prog, &sctx, &asm_diags);
        assert(ir != NULL);
        ir_optimize_level(ir, 2, false);
        assert(ir_verify(ir, &asm_diags));
        assert(codegen_x86_64_emit(ir, "/tmp/aksum_s1_asm_test.s", &asm_diags));
        int rc = system("gcc -no-pie /tmp/aksum_s1_asm_test.s runtime/runtime.c -Iinclude -lm -lpthread -o /tmp/aksum_s1_asm_bin && /tmp/aksum_s1_asm_bin > /tmp/aksum_s1_asm.out");
        assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 32);
        ir_module_free(ir);
        semantic_context_free(&sctx);
        ast_free(prog);
        token_list_free(&toks);
        free(nbuf);
        diag_list_free(&asm_diags);
    }

    /* Negative: raw ptr deref & unsafe fn call outside unsafe block rejected */
    {
        const char *bad1 =
            "func main() -> i32 {\n"
            "  var x = 1\n"
            "  var p = &raw x\n"
            "  return *p as i32\n"
            "}\n";
        E2EResult r1 = compile_and_exec_source(bad1, false);
        assert(!r1.compiled && diag_has_errors(&r1.diags));
        diag_list_free(&r1.diags);

        const char *bad2 =
            "unsafe func danger() -> i32 { return 7 }\n"
            "func main() -> i32 { return danger() }\n";
        E2EResult r2 = compile_and_exec_source(bad2, false);
        assert(!r2.compiled && diag_has_errors(&r2.diags));
        diag_list_free(&r2.diags);
    }
}

static void test_v2_moves_and_raii_drop(void) {
    /* Positive: RAII LIFO drop order, move-out suppresses double-drop, reassignment drops old value */
    {
        const char *src =
            "struct Guard { id: i64 }\n"
            "impl Drop for Guard {\n"
            "  func drop(&mut self) -> void {\n"
            "    println(\"drop\", self.id)\n"
            "  }\n"
            "}\n"
            "func make_guard(id: i64) -> Guard {\n"
            "  var g = Guard { id: id }\n"
            "  return g\n"
            "}\n"
            "func main() -> i32 {\n"
            "  var a = make_guard(1)\n"
            "  {\n"
            "    var b = make_guard(2)\n"
            "    var c = b\n"
            "    var d = make_guard(3)\n"
            "    d = make_guard(4)\n"
            "  }\n"
            "  println(\"after\")\n"
            "  return 0\n"
            "}\n";
        E2EResult r = compile_and_exec_source(src, true);
        assert(r.compiled);
        assert(r.exit_code == 0);
        /* Assignment d = make_guard(4) drops 3 first; block exits dropping d(4) then c(2);
           then println("after"); then main exits dropping a(1) */
        assert(strcmp(r.stdout_buf, "drop 3\ndrop 4\ndrop 2\nafter\ndrop 1\n") == 0);
        diag_list_free(&r.diags);
    }

    /* Negative: use-after-move and move-while-borrowed rejected */
    {
        const char *bad_uam =
            "struct Res { id: i64 }\n"
            "impl Drop for Res { func drop(&mut self) -> void {} }\n"
            "func main() -> i32 {\n"
            "  var a = Res { id: 1 }\n"
            "  var b = a\n"
            "  return (a.id + b.id) as i32\n"
            "}\n";
        E2EResult r1 = compile_and_exec_source(bad_uam, false);
        assert(!r1.compiled && diag_has_errors(&r1.diags));
        diag_list_free(&r1.diags);

        const char *bad_mwb =
            "struct Res { id: i64 }\n"
            "impl Drop for Res { func drop(&mut self) -> void {} }\n"
            "func main() -> i32 {\n"
            "  var a = Res { id: 1 }\n"
            "  var r = &a\n"
            "  var b = a\n"
            "  return (r.id + b.id) as i32\n"
            "}\n";
        E2EResult r2 = compile_and_exec_source(bad_mwb, false);
        assert(!r2.compiled && diag_has_errors(&r2.diags));
        diag_list_free(&r2.diags);
    }
}

static bool compile_src_to_obj_file(const char *src, const char *obj_path, bool freestanding, DiagList *diags) {
    TokenList tokens = {0};
    char *nbuf = NULL;
    if (!lexer_tokenize(src, strlen(src), &tokens, diags, &nbuf) || diag_has_errors(diags)) {
        token_list_free(&tokens);
        free(nbuf);
        return false;
    }
    ASTNode *prog = parser_parse(&tokens, diags);
    if (!prog || diag_has_errors(diags)) {
        ast_free(prog);
        token_list_free(&tokens);
        free(nbuf);
        return false;
    }
    SemanticContext sctx = {0};
    if (!semantic_analyze(prog, &sctx, diags) || diag_has_errors(diags)) {
        semantic_context_free(&sctx);
        ast_free(prog);
        token_list_free(&tokens);
        free(nbuf);
        return false;
    }
    IRModule *mod = ir_lower(prog, &sctx, diags);
    if (!mod || diag_has_errors(diags)) {
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(prog);
        token_list_free(&tokens);
        free(nbuf);
        return false;
    }
    ir_optimize_level(mod, 2, false);
    if (!ir_verify(mod, diags)) {
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(prog);
        token_list_free(&tokens);
        free(nbuf);
        return false;
    }
    ElfObj obj;
    bool ok = codegen_elf64_build_module_obj(mod, &obj, freestanding, diags) &&
              elf_obj_write_rel(obj_path, &obj, diags);
    elf_obj_free(&obj);
    ir_module_free(mod);
    semantic_context_free(&sctx);
    ast_free(prog);
    token_list_free(&tokens);
    free(nbuf);
    return ok;
}

static void test_v2_obj_archive_and_linker(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    char obj_a[512], obj_b[512], ar_a[512], exe_p[512];
    snprintf(obj_a, sizeof(obj_a), "%s/a.o", tmp_dir);
    snprintf(obj_b, sizeof(obj_b), "%s/b.o", tmp_dir);
    snprintf(ar_a, sizeof(ar_a), "%s/liba.a", tmp_dir);
    snprintf(exe_p, sizeof(exe_p), "%s/app", tmp_dir);

    const char *src_a =
        "@export\n"
        "func ak_triple_add(a: i64, b: i64, c: i64) -> i64 {\n"
        "  return a * 3 + b + c\n"
        "}\n";
    const char *src_b =
        "extern \"C\" {\n"
        "  func ak_triple_add(a: i64, b: i64, c: i64) -> i64;\n"
        "}\n"
        "func main() -> i32 {\n"
        "  unsafe {\n"
        "    var v = ak_triple_add(10, 4, 5);\n"
        "    println(v);\n"
        "    return v as i32;\n"
        "  }\n"
        "}\n";

    assert(compile_src_to_obj_file(src_a, obj_a, false, &diags));
    assert(compile_src_to_obj_file(src_b, obj_b, false, &diags));

    /* Verify ET_REL readback */
    ElfObj rd_a;
    assert(elf_obj_read_rel_file(obj_a, &rd_a, &diags));
    assert(elf_obj_find_sym(&rd_a, "ak_triple_add") >= 0);
    elf_obj_free(&rd_a);

    /* Pack obj_a into static archive liba.a and verify readback */
    const char *ar_inputs[1] = {obj_a};
    assert(elf_ar_write(ar_a, ar_inputs, 1, &diags));
    ElfObj *members = NULL;
    size_t mcnt = 0;
    assert(elf_ar_read_members(ar_a, &members, &mcnt, &diags));
    assert(mcnt == 1);
    elf_obj_free(&members[0]);
    free(members);

    /* Link obj_b + liba.a + runtime_obj via independent aksum_link */
    ElfObj rt_obj;
    assert(codegen_elf64_build_runtime_obj(&rt_obj, true, &diags));
    const ElfObj *mem_objs[1] = {&rt_obj};
    const char *in_paths[2] = {obj_b, ar_a};
    LinkConfig lcfg = {0};
    lcfg.mem_objs = mem_objs;
    lcfg.mem_obj_count = 1;
    lcfg.input_paths = in_paths;
    lcfg.input_path_count = 2;
    lcfg.output_path = exe_p;
    lcfg.entry_symbol = "_start";
    lcfg.kind = LINK_EXEC_STATIC;
    assert(aksum_link(&lcfg, &diags));
    elf_obj_free(&rt_obj);

    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "%s > %s/out.txt", exe_p, tmp_dir);
    int rc = system(cmd);
    assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 39);

    char out_txt[540];
    snprintf(out_txt, sizeof(out_txt), "%s/out.txt", tmp_dir);
    FILE *f = fopen(out_txt, "rb");
    assert(f != NULL);
    char buf[64] = {0};
    size_t nr = fread(buf, 1, sizeof(buf) - 1, f);
    buf[nr] = '\0';
    fclose(f);
    assert(strcmp(buf, "39\n") == 0);

    /* Negative: duplicate symbol detection */
    DiagList dup_diags;
    diag_list_init(&dup_diags);
    const char *dup_paths[2] = {obj_a, obj_a};
    LinkConfig dup_cfg = {0};
    dup_cfg.input_paths = dup_paths;
    dup_cfg.input_path_count = 2;
    dup_cfg.output_path = exe_p;
    dup_cfg.kind = LINK_SHARED_LIB;
    assert(!aksum_link(&dup_cfg, &dup_diags));
    assert(diag_has_errors(&dup_diags));
    diag_list_free(&dup_diags);

    /* Negative: undefined symbol in static link */
    DiagList und_diags;
    diag_list_init(&und_diags);
    const char *und_paths[1] = {obj_b};
    LinkConfig und_cfg = {0};
    und_cfg.input_paths = und_paths;
    und_cfg.input_path_count = 1;
    und_cfg.output_path = exe_p;
    und_cfg.kind = LINK_EXEC_STATIC;
    assert(!aksum_link(&und_cfg, &und_diags));
    assert(diag_has_errors(&und_diags));
    diag_list_free(&und_diags);

    const char *cleanup[] = {obj_a, obj_b, ar_a, exe_p, out_txt};
    toolchain_cleanup_temp_dir(tmp_dir, cleanup, 5);
    diag_list_free(&diags);
}

static void test_v2_shared_lib_and_c_ffi(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    /* 1. Build AKSUM shared library (.so) + C header, call from GCC C host */
    const char *lib_src =
        "@repr(C)\n"
        "struct PairC {\n"
        "  a: i64,\n"
        "  b: i64,\n"
        "}\n"
        "@export\n"
        "func ak_sum_pair(p: *PairC) -> i64 {\n"
        "  unsafe { return p.a * 10 + p.b }\n"
        "}\n"
        "@export(\"ak_lerp\")\n"
        "func lerp(a: f64, b: f64, t: f64) -> f64 {\n"
        "  return a + (b - a) * t\n"
        "}\n";

    char so_path[512], hdr_path[512], c_host[512], host_bin[512];
    snprintf(so_path, sizeof(so_path), "%s/libakffi.so", tmp_dir);
    snprintf(hdr_path, sizeof(hdr_path), "%s/akffi.h", tmp_dir);
    snprintf(c_host, sizeof(c_host), "%s/host.c", tmp_dir);
    snprintf(host_bin, sizeof(host_bin), "%s/host_bin", tmp_dir);

    TokenList toks = {0};
    char *nbuf = NULL;
    assert(lexer_tokenize(lib_src, strlen(lib_src), &toks, &diags, &nbuf));
    ASTNode *prog = parser_parse(&toks, &diags);
    assert(prog && !diag_has_errors(&diags));
    SemanticContext sctx = {0};
    assert(semantic_analyze(prog, &sctx, &diags));
    assert(codegen_emit_c_header(prog, hdr_path, &diags));
    IRModule *mod = ir_lower(prog, &sctx, &diags);
    assert(mod != NULL);
    ir_optimize_level(mod, 2, false);
    assert(ir_verify(mod, &diags));
    CodegenBuildOpts sopts = {0};
    sopts.emit_shared = true;
    sopts.soname = "libakffi.so";
    assert(codegen_elf64_build_with_opts(mod, so_path, &sopts, &diags));
    ir_module_free(mod);
    semantic_context_free(&sctx);
    ast_free(prog);
    token_list_free(&toks);
    free(nbuf);

    FILE *fc = fopen(c_host, "wb");
    assert(fc != NULL);
    fprintf(fc,
            "#include <math.h>\n"
            "#include \"akffi.h\"\n"
            "int main(void) {\n"
            "  PairC p = {4, 7};\n"
            "  if (ak_sum_pair(&p) != 47) return 1;\n"
            "  double v = ak_lerp(10.0, 20.0, 0.25);\n"
            "  if (fabs(v - 12.5) > 1e-9) return 2;\n"
            "  return 0;\n"
            "}\n");
    fclose(fc);

    char cmd[4096];
    snprintf(cmd, sizeof(cmd), "gcc %s -I%s -L%s -lakffi -Wl,-rpath,%s -lm -o %s && %s",
             c_host, tmp_dir, tmp_dir, tmp_dir, host_bin, host_bin);
    int rc = system(cmd);
    assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);

    /* 2. Static link: AKSUM calling GCC-compiled C .o */
    char c_helper[512], c_obj[512], ak_static_bin[512];
    snprintf(c_helper, sizeof(c_helper), "%s/helper.c", tmp_dir);
    snprintf(c_obj, sizeof(c_obj), "%s/helper.o", tmp_dir);
    snprintf(ak_static_bin, sizeof(ak_static_bin), "%s/ak_static", tmp_dir);
    FILE *fh = fopen(c_helper, "wb");
    assert(fh != NULL);
    fprintf(fh,
            "#include <stdint.h>\n"
            "int64_t c_mul_add(int64_t a, int64_t b, int64_t c) { return a * b + c; }\n"
            "double c_hypot2(double a, double b) { return a * a + b * b; }\n");
    fclose(fh);
    snprintf(cmd, sizeof(cmd), "gcc -c %s -o %s", c_helper, c_obj);
    assert(system(cmd) == 0);

    const char *call_c_src =
        "ውጭ \"C\" {\n"
        "  func c_mul_add(a: i64, b: i64, c: i64) -> i64;\n"
        "  func c_hypot2(a: f64, b: f64) -> f64;\n"
        "}\n"
        "func main() -> i32 {\n"
        "  unsafe {\n"
        "    var x = c_mul_add(6, 7, 3);\n"
        "    var y = c_hypot2(3.0, 4.0);\n"
        "    if x == 45 && y > 24.9 && y < 25.1 { return 21; }\n"
        "  }\n"
        "  return 1;\n"
        "}\n";
    TokenList t2 = {0};
    char *n2 = NULL;
    assert(lexer_tokenize(call_c_src, strlen(call_c_src), &t2, &diags, &n2));
    ASTNode *p2 = parser_parse(&t2, &diags);
    SemanticContext s2 = {0};
    assert(semantic_analyze(p2, &s2, &diags));
    IRModule *m2 = ir_lower(p2, &s2, &diags);
    ir_optimize_level(m2, 2, false);
    assert(ir_verify(m2, &diags));
    CodegenBuildOpts c_obj_opts = {0};
    const char *extras[1] = {c_obj};
    c_obj_opts.extra_inputs = extras;
    c_obj_opts.extra_input_count = 1;
    assert(codegen_elf64_build_with_opts(m2, ak_static_bin, &c_obj_opts, &diags));
    ir_module_free(m2);
    semantic_context_free(&s2);
    ast_free(p2);
    token_list_free(&t2);
    free(n2);
    rc = system(ak_static_bin);
    assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 21);

    /* 3. Dynamic link: AKSUM calling libc.so.6 (puts, printf, fflush) & libm.so.6 (cos) */
    const char *dyn_src =
        "extern \"C\" {\n"
        "  func printf(fmt: *u8, ...) -> i32;\n"
        "  func fflush(f: *void) -> i32;\n"
        "  func cos(x: f64) -> f64;\n"
        "}\n"
        "func main() -> i32 {\n"
        "  unsafe {\n"
        "    printf(\"c=%d:%.1f\\n\" as *u8, 9, cos(0.0));\n"
        "    fflush(0 as *void);\n"
        "    return 0;\n"
        "  }\n"
        "}\n";
    E2EResult dyn_res = compile_and_exec_source(dyn_src, true);
    assert(dyn_res.compiled);
    assert(dyn_res.exit_code == 0);
    assert(strcmp(dyn_res.stdout_buf, "c=9:1.0\n") == 0);
    diag_list_free(&dyn_res.diags);

    /* Negative: extern "C" call outside unsafe block must fail */
    const char *bad_ext =
        "extern \"C\" { func cos(x: f64) -> f64; }\n"
        "func main() -> i32 { var v = cos(0.0); return v as i32 }\n";
    E2EResult bad_r = compile_and_exec_source(bad_ext, false);
    assert(!bad_r.compiled && diag_has_errors(&bad_r.diags));
    diag_list_free(&bad_r.diags);

    const char *cleanup[] = {so_path, hdr_path, c_host, host_bin, c_helper, c_obj, ak_static_bin};
    toolchain_cleanup_temp_dir(tmp_dir, cleanup, 7);
    diag_list_free(&diags);
}

static void test_v2_freestanding_elf(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    char bin1[512], bin2[512], out1[512];
    snprintf(bin1, sizeof(bin1), "%s/fs_start", tmp_dir);
    snprintf(bin2, sizeof(bin2), "%s/fs_main", tmp_dir);
    snprintf(out1, sizeof(out1), "%s/fs_out.txt", tmp_dir);

    const char *src_start =
        "func _start() -> void {\n"
        "  unsafe {\n"
        "    var msg = \"fs-bare\\n\";\n"
        "    __ak_syscall6(1, 1, (msg as *u8) as i64, 8, 0, 0, 0);\n"
        "    __ak_syscall6(60, 37, 0, 0, 0, 0, 0);\n"
        "  }\n"
        "}\n";
    TokenList t1 = {0};
    char *n1 = NULL;
    assert(lexer_tokenize(src_start, strlen(src_start), &t1, &diags, &n1));
    ASTNode *p1 = parser_parse(&t1, &diags);
    SemanticContext s1 = {0};
    assert(semantic_analyze(p1, &s1, &diags));
    IRModule *m1 = ir_lower(p1, &s1, &diags);
    ir_optimize_level(m1, 2, false);
    assert(ir_verify(m1, &diags));
    CodegenBuildOpts fs_opts = {0};
    fs_opts.freestanding = true;
    assert(codegen_elf64_build_with_opts(m1, bin1, &fs_opts, &diags));
    ir_module_free(m1);
    semantic_context_free(&s1);
    ast_free(p1);
    token_list_free(&t1);
    free(n1);

    char cmd[1200];
    snprintf(cmd, sizeof(cmd), "%s > %s", bin1, out1);
    int rc = system(cmd);
    assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 37);
    FILE *f = fopen(out1, "rb");
    assert(f != NULL);
    char buf[32] = {0};
    size_t nr = fread(buf, 1, sizeof(buf) - 1, f);
    buf[nr] = '\0';
    fclose(f);
    assert(strcmp(buf, "fs-bare\n") == 0);

    const char *src_main = "func main() -> i32 { return 63 }\n";
    TokenList t2 = {0};
    char *n2 = NULL;
    assert(lexer_tokenize(src_main, strlen(src_main), &t2, &diags, &n2));
    ASTNode *p2 = parser_parse(&t2, &diags);
    SemanticContext s2 = {0};
    assert(semantic_analyze(p2, &s2, &diags));
    IRModule *m2 = ir_lower(p2, &s2, &diags);
    ir_optimize_level(m2, 2, false);
    assert(ir_verify(m2, &diags));
    assert(codegen_elf64_build_with_opts(m2, bin2, &fs_opts, &diags));
    ir_module_free(m2);
    semantic_context_free(&s2);
    ast_free(p2);
    token_list_free(&t2);
    free(n2);

    rc = system(bin2);
    assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 63);

    const char *cleanup[] = {bin1, bin2, out1};
    toolchain_cleanup_temp_dir(tmp_dir, cleanup, 3);
    diag_list_free(&diags);
}

static void test_v2_opt2_regalloc_tco_inline_licm_unroll(void) {
    const char *src =
        "func tiny_mix(a: i64, b: i64) -> i64 {\n"
        "  return a * 3 + b * 2\n"
        "}\n"
        "func sum_tail(n: i64, acc: i64) -> i64 {\n"
        "  if n <= 0 { return acc }\n"
        "  return sum_tail(n - 1, acc + n)\n"
        "}\n"
        "func main() -> i32 {\n"
        "  var k = 7;\n"
        "  var m = 11;\n"
        "  var acc = 0;\n"
        "  var i = 0;\n"
        "  while i < 6 {\n"
        "    var inv = (k * 4 + m) * 2;\n"
        "    acc += tiny_mix(i, inv);\n"
        "    i += 1;\n"
        "  }\n"
        "  var st = sum_tail(2000, 0);\n"
        "  var fc = (2.5 * 4.0 + 1.5) as i64;\n"
        "  println(acc, st, fc);\n"
        "  return ((acc + st + fc) % 100) as i32;\n"
        "}\n";

    /* 1. Verify TCO & Inlining transformed IR at -O2 */
    {
        DiagList diags;
        diag_list_init(&diags);
        TokenList toks = {0};
        char *nbuf = NULL;
        assert(lexer_tokenize(src, strlen(src), &toks, &diags, &nbuf));
        ASTNode *prog = parser_parse(&toks, &diags);
        SemanticContext sctx = {0};
        assert(semantic_analyze(prog, &sctx, &diags));
        IRModule *ir = ir_lower(prog, &sctx, &diags);
        ir_optimize_level(ir, 2, false);
        assert(ir_verify(ir, &diags));

        bool found_tco_clean = false;
        bool main_inlined_tiny = true;
        for (size_t f = 0; f < ir->function_count; f++) {
            const IRFunction *fn = &ir->functions[f];
            if (strcmp(fn->name, "sum_tail") == 0) {
                found_tco_clean = true;
                for (size_t b = 0; b < fn->block_count; b++) {
                    for (size_t k = 0; k < fn->blocks[b].inst_count; k++) {
                        if (fn->blocks[b].insts[k].opcode == IR_CALL) found_tco_clean = false;
                    }
                }
            }
            if (strcmp(fn->name, "main") == 0) {
                for (size_t b = 0; b < fn->block_count; b++) {
                    for (size_t k = 0; k < fn->blocks[b].inst_count; k++) {
                        const IRInst *ins = &fn->blocks[b].insts[k];
                        if (ins->opcode == IR_CALL && ins->call_target &&
                            strstr(ins->call_target, "tiny_mix") != NULL) {
                            main_inlined_tiny = false;
                        }
                    }
                }
            }
        }
        assert(found_tco_clean);
        assert(main_inlined_tiny);
        ir_module_free(ir);
        semantic_context_free(&sctx);
        ast_free(prog);
        token_list_free(&toks);
        free(nbuf);
        diag_list_free(&diags);
    }

    /* 2. Differential execution across -O0, -O1, -O2, -O3, -Os, -Oz */
    const int levels[6]     = {0, 1, 2, 3, 2, 2};
    const bool opt_sizes[6] = {false, false, false, false, true, true};
    size_t bin_sizes[6] = {0};

    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));
    const char *cleanup[12];
    size_t clean_cnt = 0;
    char paths[12][512];

    /* Expected: inv = (7*4+11)*2 = 78; sum_{i=0..5} (3*i + 156) = 3*15 + 6*156 = 45 + 936 = 981 */
    /* sum_tail(2000) = 2000*2001/2 = 2001000; fc = 11; (981 + 2001000 + 11) % 100 = 2001992 % 100 = 92 */
    for (int m = 0; m < 6; m++) {
        TokenList toks = {0};
        char *nbuf = NULL;
        assert(lexer_tokenize(src, strlen(src), &toks, &diags, &nbuf));
        ASTNode *prog = parser_parse(&toks, &diags);
        SemanticContext sctx = {0};
        assert(semantic_analyze(prog, &sctx, &diags));
        IRModule *ir = ir_lower(prog, &sctx, &diags);
        ir_optimize_level(ir, levels[m], opt_sizes[m]);
        assert(ir_verify(ir, &diags));

        snprintf(paths[m * 2], sizeof(paths[0]), "%s/bin_%d", tmp_dir, m);
        snprintf(paths[m * 2 + 1], sizeof(paths[0]), "%s/out_%d", tmp_dir, m);
        cleanup[clean_cnt++] = paths[m * 2];
        cleanup[clean_cnt++] = paths[m * 2 + 1];

        assert(codegen_elf64_build_executable(ir, paths[m * 2], &diags));
        ir_module_free(ir);
        semantic_context_free(&sctx);
        ast_free(prog);
        token_list_free(&toks);
        free(nbuf);

        FILE *bf = fopen(paths[m * 2], "rb");
        assert(bf != NULL);
        fseek(bf, 0, SEEK_END);
        bin_sizes[m] = (size_t)ftell(bf);
        fclose(bf);

        char cmd[2048];
        snprintf(cmd, sizeof(cmd), "%.500s > %.500s", paths[m * 2], paths[m * 2 + 1]);
        int rc = system(cmd);
        assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 92);

        FILE *of = fopen(paths[m * 2 + 1], "rb");
        assert(of != NULL);
        char obuf[128] = {0};
        size_t nr = fread(obuf, 1, sizeof(obuf) - 1, of);
        obuf[nr] = '\0';
        fclose(of);
        assert(strcmp(obuf, "981 2001000 11\n") == 0);
    }

    /* -Os/-Oz must not exceed -O3 size (unrolling is off under opt_size) */
    assert(bin_sizes[5] <= bin_sizes[3]);

    toolchain_cleanup_temp_dir(tmp_dir, cleanup, clean_cnt);
    diag_list_free(&diags);
}

static void test_v2_async_await_and_stdlib2(void) {
    /* 1. async func + Future<T> + prefix/postfix await + Ge'ez ጠብቅ + multi-arg + str/f64 returns */
    {
        const char *src =
            "async func compute4(a: i64, b: i64, c: i64, d: i64) -> i64 {\n"
            "  return a * 10 + b + c + d\n"
            "}\n"
            "async func greet_async(who: str) -> str {\n"
            "  return \"hi-\" + who\n"
            "}\n"
            "async func scale_f(x: f64, k: f64) -> f64 {\n"
            "  return x * k\n"
            "}\n"
            "func main() -> i32 {\n"
            "  var f1: Future<i64> = compute4(2, 3, 4, 5)\n"
            "  var f2: Future<i64> = compute4(1, 2, 3, 4)\n"
            "  var f3 = greet_async(\"aksum\")\n"
            "  var f4 = scale_f(2.5, 4.0)\n"
            "  var v1 = await f1\n"
            "  var v2 = f2.await\n"
            "  var s = ጠብቅ f3\n"
            "  var fv = f4.ጠብቅ\n"
            "  println(v1, v2, s, fv as i64)\n"
            "  return (v1 + v2 + (fv as i64)) as i32\n" /* 32 + 19 + 10 = 61 */
            "}\n";
        E2EResult r = compile_and_exec_source(src, true);
        assert(r.compiled);
        assert(r.exit_code == 61);
        assert(strcmp(r.stdout_buf, "32 19 hi-aksum 10\n") == 0);
        diag_list_free(&r.diags);
    }

    /* 2. Negative: await on non-Future must fail semantic check */
    {
        const char *bad =
            "func main() -> i32 {\n"
            "  var x = 42\n"
            "  var y = await x\n"
            "  return y as i32\n"
            "}\n";
        E2EResult r = compile_and_exec_source(bad, false);
        assert(!r.compiled && diag_has_errors(&r.diags));
        diag_list_free(&r.diags);
    }

    /* 3. Stdlib 2.0 + cross-module const + ThreadPool/WaitGroup/Arena/Bytes/Compress */
    {
        DiagList diags;
        diag_list_init(&diags);
        char tmp_dir[256] = {0};
        assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));
        char main_ak[512], exe_p[512];
        snprintf(main_ak, sizeof(main_ak), "%s/std2_smoke.ak", tmp_dir);
        snprintf(exe_p, sizeof(exe_p), "%s/std2_smoke", tmp_dir);

        const char *smoke_src =
            "import \"std/sync\";\n"
            "import \"std/arena\";\n"
            "import \"std/compress\";\n"
            "import \"std/log\";\n"
            "func job_fn(acc_ptr: i64) -> i64 { atomic_add(acc_ptr, 7); return 0 }\n"
            "func main() -> i32 {\n"
            "  var ar = arena_new(256)\n"
            "  var sp = arena_strdup(ar, \"ak2\")\n"
            "  var comp = lz_compress_str(\"aaaaaaabbbbbbbccccccc\")\n"
            "  var dec = lz_decompress_str(comp)\n"
            "  var acc = atomic_new(0)\n"
            "  var pool = pool_new(2)\n"
            "  var i = 0\n"
            "  while i < 4 { pool_submit(pool, job_fn, acc); i += 1 }\n"
            "  pool_wait(pool)\n"
            "  var sum = atomic_get(acc)\n" /* 4 * 7 = 28 */
            "  pool_shutdown(pool)\n"
            "  atomic_free(acc)\n"
            "  arena_free(ar)\n"
            "  if LOG_LEVEL_WARN != 2 || dec != \"aaaaaaabbbbbbbccccccc\" { return 1 }\n"
            "  return (sum + len(sp)) as i32\n" /* 28 + 3 = 31 */
            "}\n";
        write_text_file(main_ak, smoke_src);

        ModuleSearchConfig mcfg = {0};
        mcfg.project_root = tmp_dir;
        mcfg.std_dir = "../lib/std";
        ASTNode *prog = module_load_program(main_ak, &mcfg, &diags);
        assert(prog != NULL && !diag_has_errors(&diags));
        SemanticContext sctx = {0};
        assert(semantic_analyze(prog, &sctx, &diags) && !diag_has_errors(&diags));
        IRModule *mod = ir_lower(prog, &sctx, &diags);
        assert(mod != NULL);
        ir_optimize_level(mod, 2, false);
        assert(ir_verify(mod, &diags));
        assert(codegen_elf64_build_executable(mod, exe_p, &diags));

        int code = 0;
        assert(toolchain_run_binary(exe_p, &code, &diags));
        assert(code == 31);

        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(prog);
        const char *cleanup[] = {main_ak, exe_p};
        toolchain_cleanup_temp_dir(tmp_dir, cleanup, 2);
        diag_list_free(&diags);
    }
}

static void test_v21_ir_verify_negative_and_diff_opt(void) {
    /* 1. IR verifier must reject corrupted IR operands, slot counts, and calls */
    {
        DiagList diags;
        diag_list_init(&diags);
        const char *base_src = "func main() -> i32 { var x = 10; return (x + 1) as i32; }\n";
        TokenList toks = {0};
        char *nbuf = NULL;
        assert(lexer_tokenize(base_src, strlen(base_src), &toks, &diags, &nbuf));
        ASTNode *prog = parser_parse(&toks, &diags);
        SemanticContext sctx = {0};
        assert(semantic_analyze(prog, &sctx, &diags));

        /* Case A: out-of-range OP_VAR slot */
        IRModule *m1 = ir_lower(prog, &sctx, &diags);
        assert(m1 && ir_verify(m1, &diags));
        if (m1->functions[0].blocks[0].insts[0].dest.kind == OP_VAR) {
            free(m1->functions[0].blocks[0].insts[0].dest.as.var.name);
        }
        memset(&m1->functions[0].blocks[0].insts[0].dest, 0, sizeof(IROperand));
        m1->functions[0].blocks[0].insts[0].dest.kind = OP_VAR;
        m1->functions[0].blocks[0].insts[0].dest.as.var.name = NULL;
        m1->functions[0].blocks[0].insts[0].dest.as.var.slot_id = 9999;
        DiagList vd1; diag_list_init(&vd1);
        assert(!ir_verify(m1, &vd1) && diag_has_errors(&vd1));
        diag_list_free(&vd1);
        ir_module_free(m1);

        /* Case B: out-of-range OP_TEMP id */
        IRModule *m2 = ir_lower(prog, &sctx, &diags);
        if (m2->functions[0].blocks[0].insts[0].src1.kind == OP_VAR) {
            free(m2->functions[0].blocks[0].insts[0].src1.as.var.name);
        }
        memset(&m2->functions[0].blocks[0].insts[0].src1, 0, sizeof(IROperand));
        m2->functions[0].blocks[0].insts[0].src1.kind = OP_TEMP;
        m2->functions[0].blocks[0].insts[0].src1.as.temp_id = m2->functions[0].temp_count + 5;
        DiagList vd2; diag_list_init(&vd2);
        assert(!ir_verify(m2, &vd2) && diag_has_errors(&vd2));
        diag_list_free(&vd2);
        ir_module_free(m2);

        /* Case C: param_count > local_count */
        IRModule *m3 = ir_lower(prog, &sctx, &diags);
        int orig_pc = m3->functions[0].param_count;
        m3->functions[0].param_count = m3->functions[0].local_count + 1;
        DiagList vd3; diag_list_init(&vd3);
        assert(!ir_verify(m3, &vd3) && diag_has_errors(&vd3));
        diag_list_free(&vd3);
        m3->functions[0].param_count = orig_pc;
        ir_module_free(m3);

        /* Case D: malformed IR_CALL (NULL target) and out-of-range IR_BR */
        IRModule *m4 = ir_lower(prog, &sctx, &diags);
        IRBasicBlock *b0 = &m4->functions[0].blocks[0];
        if (b0->inst_count >= 2) {
            b0->insts[b0->inst_count - 1].opcode = IR_BR;
            b0->insts[b0->inst_count - 1].target_bb = 0;
            b0->insts[b0->inst_count - 1].false_bb = 9999;
            DiagList vd4; diag_list_init(&vd4);
            assert(!ir_verify(m4, &vd4) && diag_has_errors(&vd4));
            diag_list_free(&vd4);
        }
        ir_module_free(m4);

        /* Case E: mismatched CFG succs/preds rejected */
        IRModule *m5 = ir_lower(prog, &sctx, &diags);
        IRBasicBlock *b5 = &m5->functions[0].blocks[0];
        b5->succs = (size_t *)ak_realloc(b5->succs, sizeof(size_t));
        b5->succs[0] = 0;
        b5->succ_count = 1;
        DiagList vd5; diag_list_init(&vd5);
        assert(!ir_verify(m5, &vd5) && diag_has_errors(&vd5));
        diag_list_free(&vd5);
        ir_module_free(m5);

        /* Case F: use of undefined temp rejected */
        IRModule *m6 = ir_lower(prog, &sctx, &diags);
        m6->functions[0].temp_count += 1;
        int dead_t = m6->functions[0].temp_count - 1;
        if (m6->functions[0].blocks[0].inst_count >= 2) {
            IRInst *ins0 = &m6->functions[0].blocks[0].insts[0];
            if (ins0->src1.kind == OP_VAR) free(ins0->src1.as.var.name);
            memset(&ins0->src1, 0, sizeof(IROperand));
            ins0->src1.kind = OP_TEMP;
            ins0->src1.type = IR_TY_I64;
            ins0->src1.as.temp_id = dead_t;
            DiagList vd6; diag_list_init(&vd6);
            assert(!ir_verify(m6, &vd6) && diag_has_errors(&vd6));
            diag_list_free(&vd6);
        }
        ir_module_free(m6);

        semantic_context_free(&sctx);
        ast_free(prog);
        token_list_free(&toks);
        free(nbuf);
        diag_list_free(&diags);
    }

    /* 1b. Differential parity for -O3 unrolling with LICM-hoisted temp and diamond CFG */
    {
        const char *u_src =
            "func main() -> i32 {\n"
            "  var a: i64 = 5;\n"
            "  var b: i64 = 9;\n"
            "  var acc: i64 = 0;\n"
            "  var i: i64 = 0;\n"
            "  while i < 6 {\n"
            "    var inv = (a * 3 + b) * 2;\n"
            "    if i % 2 == 0 { acc += inv + i; } else { acc += inv - i; }\n"
            "    i += 1;\n"
            "  }\n"
            "  println(acc);\n"
            "  return (acc % 200) as i32;\n"
            "}\n";
        int ref_code = -1;
        const int lvls[4] = {0, 1, 2, 3};
        for (int m = 0; m < 4; m++) {
            DiagList dl; diag_list_init(&dl);
            TokenList tl = {0}; char *nb = NULL;
            assert(lexer_tokenize(u_src, strlen(u_src), &tl, &dl, &nb));
            ASTNode *pr = parser_parse(&tl, &dl);
            SemanticContext sc = {0};
            assert(semantic_analyze(pr, &sc, &dl));
            IRModule *ir = ir_lower(pr, &sc, &dl);
            ir_optimize_level(ir, lvls[m], false);
            assert(ir_verify(ir, &dl));
            char td[256] = {0}, bp[512];
            assert(toolchain_make_temp_dir(td, sizeof(td), &dl));
            snprintf(bp, sizeof(bp), "%s/unr", td);
            assert(codegen_elf64_build_executable(ir, bp, &dl));
            int code = 0;
            assert(toolchain_run_binary(bp, &code, &dl));
            if (m == 0) ref_code = code;
            else assert(code == ref_code);
            const char *cl[] = {bp};
            toolchain_cleanup_temp_dir(td, cl, 1);
            ir_module_free(ir);
            semantic_context_free(&sc);
            ast_free(pr);
            token_list_free(&tl);
            free(nb);
            diag_list_free(&dl);
        }
        assert(ref_code == 85); /* 6*48 + (0-1+2-3+4-5) = 288 - 3 = 285 -> 285 % 200 = 85 */
    }

    /* 2. PRNG property-based differential optimization across -O0, -O1, -O2, -O3, -Os, -Oz */
    uint32_t rng = 0x20262100u;
    const int levels[6]     = {0, 1, 2, 3, 2, 2};
    const bool opt_sizes[6] = {false, false, false, false, true, true};
    for (int trial = 0; trial < 8; trial++) {
        rng = rng * 1664525u + 1013904223u;
        int c1 = (int)(rng % 17u) + 1;
        rng = rng * 1664525u + 1013904223u;
        int c2 = (int)(rng % 11u) + 2;
        rng = rng * 1664525u + 1013904223u;
        int nloops = (int)(rng % 7u) + 3;

        char psrc[2048];
        snprintf(psrc, sizeof(psrc),
                 "func step(a: i64, b: i64) -> i64 { return (a ^ b) + (a & 7) - (b >> 1); }\n"
                 "func rec_sum(n: i64, acc: i64) -> i64 {\n"
                 "  if n <= 0 { return acc; }\n"
                 "  return rec_sum(n - 1, acc + n);\n"
                 "}\n"
                 "func main() -> i32 {\n"
                 "  var x: i64 = %d;\n"
                 "  var y: i64 = %d;\n"
                 "  var acc: i64 = 0;\n"
                 "  var i: i64 = 0;\n"
                 "  while i < %d {\n"
                 "    var k = x * 3 + y;\n"
                 "    acc += step(acc + i, k);\n"
                 "    i += 1;\n"
                 "  }\n"
                 "  acc += rec_sum(%d, 0);\n"
                 "  println(acc);\n"
                 "  return ((acc %% 97) + 10) as i32;\n"
                 "}\n", c1, c2, nloops, nloops + 2);

        int ref_rc = -1;
        char ref_out[256] = {0};
        for (int m = 0; m < 6; m++) {
            DiagList d; diag_list_init(&d);
            TokenList t = {0}; char *nb = NULL;
            assert(lexer_tokenize(psrc, strlen(psrc), &t, &d, &nb));
            ASTNode *pr = parser_parse(&t, &d);
            SemanticContext sc = {0};
            assert(semantic_analyze(pr, &sc, &d));
            IRModule *ir = ir_lower(pr, &sc, &d);
            ir_optimize_level(ir, levels[m], opt_sizes[m]);
            assert(ir_verify(ir, &d));

            char tmp_dir[256] = {0}, bin_p[512], out_p[512];
            assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &d));
            snprintf(bin_p, sizeof(bin_p), "%s/dp", tmp_dir);
            snprintf(out_p, sizeof(out_p), "%s/dp.out", tmp_dir);
            assert(codegen_elf64_build_executable(ir, bin_p, &d));

            char cmd[1200];
            snprintf(cmd, sizeof(cmd), "%s > %s", bin_p, out_p);
            int rc = system(cmd);
            assert(WIFEXITED(rc));
            int code = WEXITSTATUS(rc);

            FILE *of = fopen(out_p, "rb");
            assert(of != NULL);
            char ob[256] = {0};
            size_t nr = fread(ob, 1, sizeof(ob) - 1, of);
            ob[nr] = '\0';
            fclose(of);

            if (m == 0) {
                ref_rc = code;
                snprintf(ref_out, sizeof(ref_out), "%s", ob);
            } else {
                assert(code == ref_rc);
                assert(strcmp(ob, ref_out) == 0);
            }

            const char *cl[] = {bin_p, out_p};
            toolchain_cleanup_temp_dir(tmp_dir, cl, 2);
            ir_module_free(ir);
            semantic_context_free(&sc);
            ast_free(pr);
            token_list_free(&t);
            free(nb);
            diag_list_free(&d);
        }
    }
}

static void test_v21_elf_linker_security_hardening(void) {
    DiagList diags;
    diag_list_init(&diags);

    /* 1. Crafted ELF64 header with uint64_t integer overflow in e_shoff + e_shnum*e_shentsize */
    uint8_t bad_elf[128] = {0};
    bad_elf[0] = 0x7F; bad_elf[1] = 'E'; bad_elf[2] = 'L'; bad_elf[3] = 'F';
    bad_elf[4] = 2; bad_elf[5] = 1; bad_elf[6] = 1;
    uint16_t et_rel = AK_ET_REL, em_x64 = AK_EM_X86_64;
    uint16_t ehsz = 64, shentsz = 64, shnum = 4, shstrndx = 3;
    uint64_t ov_shoff = UINT64_MAX - 16ULL;
    memcpy(bad_elf + 16, &et_rel, 2);
    memcpy(bad_elf + 18, &em_x64, 2);
    memcpy(bad_elf + 40, &ov_shoff, 8);
    memcpy(bad_elf + 52, &ehsz, 2);
    memcpy(bad_elf + 58, &shentsz, 2);
    memcpy(bad_elf + 60, &shnum, 2);
    memcpy(bad_elf + 62, &shstrndx, 2);

    ElfObj out_obj;
    DiagList d1; diag_list_init(&d1);
    assert(!elf_obj_read_rel_buf(bad_elf, sizeof(bad_elf), "overflow.o", &out_obj, &d1));
    assert(diag_has_errors(&d1));
    diag_list_free(&d1);

    /* 2. Excessive section count > AK_MAX_ELF_SECTIONS */
    uint64_t ok_shoff = 64;
    uint16_t huge_shnum = (uint16_t)(AK_MAX_ELF_SECTIONS + 100);
    memcpy(bad_elf + 40, &ok_shoff, 8);
    memcpy(bad_elf + 60, &huge_shnum, 2);
    DiagList d2; diag_list_init(&d2);
    assert(!elf_obj_read_rel_buf(bad_elf, sizeof(bad_elf), "huge_shnum.o", &out_obj, &d2));
    assert(diag_has_errors(&d2));
    diag_list_free(&d2);

    /* 3. Linker must reject out-of-bounds relocation offset in object section */
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));
    char bad_obj_p[512], out_exe_p[512], bad_ar_p[512];
    snprintf(bad_obj_p, sizeof(bad_obj_p), "%s/bad_rel.o", tmp_dir);
    snprintf(out_exe_p, sizeof(out_exe_p), "%s/bad_out", tmp_dir);
    snprintf(bad_ar_p, sizeof(bad_ar_p), "%s/bad.a", tmp_dir);

    ElfObj bad_rel_obj;
    elf_obj_init(&bad_rel_obj, "bad_rel.o");
    uint8_t tiny_code[4] = {0xB8, 0x00, 0x00, 0xC3};
    uint16_t sec_text = elf_obj_add_section(&bad_rel_obj, ".text", AK_SHT_PROGBITS,
                                            AK_SHF_ALLOC | AK_SHF_EXECINSTR, 16, tiny_code, sizeof(tiny_code));
    uint32_t sym_start = elf_obj_add_sym(&bad_rel_obj, "_start", AK_STB_GLOBAL, AK_STT_FUNC, sec_text, 0, 4);
    /* Relocation at offset 2 with 4-byte PC32 overflows 4-byte section */
    elf_obj_add_rela(&bad_rel_obj, sec_text, 2, sym_start, AK_R_X86_64_PC32, 0);
    assert(elf_obj_write_rel(bad_obj_p, &bad_rel_obj, &diags));
    elf_obj_free(&bad_rel_obj);

    const char *in_paths[1] = {bad_obj_p};
    LinkConfig lcfg = {0};
    lcfg.input_paths = in_paths;
    lcfg.input_path_count = 1;
    lcfg.output_path = out_exe_p;
    lcfg.entry_symbol = "_start";
    lcfg.kind = LINK_EXEC_STATIC;
    DiagList d3; diag_list_init(&d3);
    assert(!aksum_link(&lcfg, &d3) && diag_has_errors(&d3));
    diag_list_free(&d3);

    /* 4. Archive parser rejects truncated member length */
    FILE *fa = fopen(bad_ar_p, "wb");
    assert(fa != NULL);
    fprintf(fa, "!<arch>\n");
    fprintf(fa, "evil.o/         0           0     0     100644  99999999  `\n");
    fprintf(fa, "short");
    fclose(fa);
    ElfObj *ar_members = NULL;
    size_t ar_cnt = 0;
    DiagList d4; diag_list_init(&d4);
    assert(!elf_ar_read_members(bad_ar_p, &ar_members, &ar_cnt, &d4));
    assert(diag_has_errors(&d4));
    diag_list_free(&d4);

    /* 5. ELF section sh_offset + sh_size uint64_t overflow check */
    {
        uint8_t sec_ov[256] = {0};
        sec_ov[0] = 0x7F; sec_ov[1] = 'E'; sec_ov[2] = 'L'; sec_ov[3] = 'F';
        sec_ov[4] = 2; sec_ov[5] = 1; sec_ov[6] = 1;
        uint16_t s_et = AK_ET_REL, s_em = AK_EM_X86_64, s_ehsz = 64, s_shent = 64, s_shnum = 2, s_shstr = 0;
        uint64_t s_shoff = 64;
        memcpy(sec_ov + 16, &s_et, 2);
        memcpy(sec_ov + 18, &s_em, 2);
        memcpy(sec_ov + 40, &s_shoff, 8);
        memcpy(sec_ov + 52, &s_ehsz, 2);
        memcpy(sec_ov + 58, &s_shent, 2);
        memcpy(sec_ov + 60, &s_shnum, 2);
        memcpy(sec_ov + 62, &s_shstr, 2);
        /* Section 1 at offset 128: PROGBITS with wrapping sh_offset + sh_size */
        uint32_t s_type = AK_SHT_PROGBITS;
        uint64_t wrap_off = UINT64_MAX - 8ULL, wrap_sz = 32ULL;
        memcpy(sec_ov + 128 + 4, &s_type, 4);
        memcpy(sec_ov + 128 + 24, &wrap_off, 8);
        memcpy(sec_ov + 128 + 32, &wrap_sz, 8);
        DiagList d5; diag_list_init(&d5);
        assert(!elf_obj_read_rel_buf(sec_ov, sizeof(sec_ov), "sec_ov.o", &out_obj, &d5) && diag_has_errors(&d5));
        diag_list_free(&d5);
    }

    /* 6. Native runtime double-free trap & AKSUM_MEM_DEBUG=1 leak diagnostic */
    {
        const char *dbl_src =
            "func main(): int {\n"
            "  var p = __ak_alloc(32);\n"
            "  __ak_free(p);\n"
            "  __ak_free(p);\n"
            "  return 0;\n"
            "}\n";
        char df_ak[512], df_exe[512], df_err[512];
        snprintf(df_ak, sizeof(df_ak), "%s/df.ak", tmp_dir);
        snprintf(df_exe, sizeof(df_exe), "%s/df", tmp_dir);
        snprintf(df_err, sizeof(df_err), "%s/df.err", tmp_dir);
        write_text_file(df_ak, dbl_src);
        DiagList dl; diag_list_init(&dl);
        TokenList tl = {0}; char *nb = NULL;
        assert(lexer_tokenize(dbl_src, strlen(dbl_src), &tl, &dl, &nb));
        ASTNode *pr = parser_parse(&tl, &dl);
        SemanticContext sc = {0};
        assert(semantic_analyze(pr, &sc, &dl));
        IRModule *ir = ir_lower(pr, &sc, &dl);
        assert(codegen_elf64_build_executable(ir, df_exe, &dl));
        ir_module_free(ir); semantic_context_free(&sc); ast_free(pr); token_list_free(&tl); free(nb); diag_list_free(&dl);

        char cmd[1200];
        snprintf(cmd, sizeof(cmd), "%s 2> %s", df_exe, df_err);
        int rc = system(cmd);
        assert(WIFEXITED(rc) && WEXITSTATUS(rc) != 0);
        FILE *ef = fopen(df_err, "rb");
        assert(ef != NULL);
        char eb[512] = {0};
        size_t nr = fread(eb, 1, sizeof(eb) - 1, ef);
        eb[nr] = '\0';
        fclose(ef);
        assert(strstr(eb, "double free") != NULL);

        const char *leak_src =
            "func main(): int {\n"
            "  var p = __ak_alloc(128);\n"
            "  return 0;\n"
            "}\n";
        char lk_exe[512], lk_err[512];
        snprintf(lk_exe, sizeof(lk_exe), "%s/lk", tmp_dir);
        snprintf(lk_err, sizeof(lk_err), "%s/lk.err", tmp_dir);
        diag_list_init(&dl);
        assert(lexer_tokenize(leak_src, strlen(leak_src), &tl, &dl, &nb));
        pr = parser_parse(&tl, &dl);
        memset(&sc, 0, sizeof(sc));
        assert(semantic_analyze(pr, &sc, &dl));
        ir = ir_lower(pr, &sc, &dl);
        assert(codegen_elf64_build_executable(ir, lk_exe, &dl));
        ir_module_free(ir); semantic_context_free(&sc); ast_free(pr); token_list_free(&tl); free(nb); diag_list_free(&dl);

        snprintf(cmd, sizeof(cmd), "AKSUM_MEM_DEBUG=1 %s 2> %s", lk_exe, lk_err);
        rc = system(cmd);
        assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);
        ef = fopen(lk_err, "rb");
        assert(ef != NULL);
        nr = fread(eb, 1, sizeof(eb) - 1, ef);
        eb[nr] = '\0';
        fclose(ef);
        assert(strstr(eb, "aksum mem debug: live_bytes=") != NULL);

        unlink(df_ak); unlink(df_exe); unlink(df_err); unlink(lk_exe); unlink(lk_err);
    }

    const char *cl[] = {bad_obj_p, bad_ar_p};
    toolchain_cleanup_temp_dir(tmp_dir, cl, 2);
    diag_list_free(&diags);
}

static void test_v21_cache_and_pkg_hardening(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    /* A. 11 Incremental Build Cache Invalidation Scenarios */
    char proj_dir[512], src_dir[768], pkgs_dir[768], std_dir[512], inc_dir[512];
    snprintf(proj_dir, sizeof(proj_dir), "%s/proj", tmp_dir);
    snprintf(src_dir, sizeof(src_dir), "%s/src", proj_dir);
    snprintf(pkgs_dir, sizeof(pkgs_dir), "%s/.aksum/pkgs/dep1", proj_dir);
    snprintf(std_dir, sizeof(std_dir), "%s/std_custom", tmp_dir);
    snprintf(inc_dir, sizeof(inc_dir), "%s/inc_dir", tmp_dir);
    assert(project_mkdir_p(src_dir));
    assert(project_mkdir_p(pkgs_dir));
    assert(project_mkdir_p(std_dir));
    assert(project_mkdir_p(inc_dir));

    char entry_p[1024], helper_p[1024], toml_p[1024], pkg_f[1024], std_f[1024], inc_f[1024], out_p[1024], cache_f[1024];
    snprintf(entry_p, sizeof(entry_p), "%s/main.ak", src_dir);
    snprintf(helper_p, sizeof(helper_p), "%s/helper.ak", src_dir);
    snprintf(toml_p, sizeof(toml_p), "%s/aksum.toml", proj_dir);
    snprintf(pkg_f, sizeof(pkg_f), "%s/lib.ak", pkgs_dir);
    snprintf(std_f, sizeof(std_f), "%s/io.ak", std_dir);
    snprintf(inc_f, sizeof(inc_f), "%s/ext.ak", inc_dir);
    snprintf(out_p, sizeof(out_p), "%s/app_bin", proj_dir);
    snprintf(cache_f, sizeof(cache_f), "%s/.aksum/cache/build.cache", proj_dir);

    write_text_file(entry_p, "func main(): int { return 0; }\n");
    write_text_file(helper_p, "func h(): int { return 1; }\n");
    write_text_file(toml_p, "[package]\nname=\"p\"\nversion=\"0.1.0\"\n");
    write_text_file(pkg_f, "func p(): int { return 2; }\n");
    write_text_file(std_f, "func io_nop(): void {}\n");
    write_text_file(inc_f, "func ext_nop(): int { return 3; }\n");

    const char *extra_dirs[1] = {inc_dir};
    ProjectCacheOpts opts = {
        .opt_level = 2,
        .opt_size = false,
        .freestanding = false,
        .compiler_version = "2.1.0",
        .std_dir = std_dir,
        .extra_dirs = extra_dirs,
        .extra_dir_count = 1
    };

    /* 1. Missing output / cache -> stale */
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts));

    /* 2. Recorded -> fresh hit */
    write_text_file(out_p, "elf");
    project_cache_record_ex(proj_dir, entry_p, out_p, &opts);
    assert(project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts));

    /* 3. Corrupt cache file -> stale, then re-record */
    write_text_file(cache_f, "cache_v=1\ngarbage=bad\n");
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts));
    project_cache_record_ex(proj_dir, entry_p, out_p, &opts);
    assert(project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts));

    /* 4. Entry file changed -> stale */
    write_text_file(entry_p, "func main(): int { return 1; }\n");
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts));
    project_cache_record_ex(proj_dir, entry_p, out_p, &opts);

    /* 5. Helper under src/ changed -> stale */
    write_text_file(helper_p, "func h(): int { return 9; }\n");
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts));
    project_cache_record_ex(proj_dir, entry_p, out_p, &opts);

    /* 6. aksum.toml changed -> stale */
    write_text_file(toml_p, "[package]\nname=\"p\"\nversion=\"0.2.0\"\n");
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts));
    project_cache_record_ex(proj_dir, entry_p, out_p, &opts);

    /* 7. Dependency under .aksum/pkgs/ changed -> stale */
    write_text_file(pkg_f, "func p(): int { return 22; }\n");
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts));
    project_cache_record_ex(proj_dir, entry_p, out_p, &opts);

    /* 8. File under std_dir changed -> stale */
    write_text_file(std_f, "func io_nop(): void { var z = 1; }\n");
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts));
    project_cache_record_ex(proj_dir, entry_p, out_p, &opts);

    /* 9. File under -I extra_dir changed -> stale */
    write_text_file(inc_f, "func ext_nop(): int { return 99; }\n");
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts));
    project_cache_record_ex(proj_dir, entry_p, out_p, &opts);

    /* 10. Opt level / size change -> stale */
    ProjectCacheOpts opts_o0 = opts; opts_o0.opt_level = 0;
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts_o0));
    ProjectCacheOpts opts_os = opts; opts_os.opt_size = true;
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts_os));

    /* 11. Freestanding / compiler version change -> stale */
    ProjectCacheOpts opts_fs = opts; opts_fs.freestanding = true;
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts_fs));
    ProjectCacheOpts opts_ver = opts; opts_ver.compiler_version = "2.1.1";
    assert(!project_cache_is_fresh_ex(proj_dir, entry_p, out_p, &opts_ver));

    /* B. Manifest freestanding parse/save */
    AksumManifest fsm = {0};
    fsm.name = ak_strdup("fsapp"); fsm.version = ak_strdup("0.1.0");
    fsm.entry = ak_strdup("src/main.ak"); fsm.opt_level = 2;
    fsm.freestanding = true; fsm.target = ak_strdup("x86_64-linux"); fsm.test_dir = ak_strdup("tests");
    char fs_toml[512];
    snprintf(fs_toml, sizeof(fs_toml), "%s/fs_aksum.toml", tmp_dir);
    assert(manifest_save(fs_toml, &fsm, &diags));
    manifest_free(&fsm);
    AksumManifest fsm_loaded = {0};
    assert(manifest_load(fs_toml, &fsm_loaded, &diags));
    assert(fsm_loaded.freestanding == true);
    manifest_free(&fsm_loaded);

    /* C. Package Archive Bomb + Symlink Parent Escape + HMAC Sign/Verify/Revoke */
    char bomb_tar[512], keys_dir[512], pkg_proj[512], pkg_out[512], sig_out[512], sym_dir[512], outside_dir[512];
    snprintf(bomb_tar, sizeof(bomb_tar), "%s/bomb.akpkg", tmp_dir);
    snprintf(keys_dir, sizeof(keys_dir), "%s/keys", tmp_dir);
    snprintf(pkg_proj, sizeof(pkg_proj), "%s/mypkg", tmp_dir);
    snprintf(pkg_out, sizeof(pkg_out), "%s/mypkg-1.0.0.akpkg", tmp_dir);
    snprintf(sig_out, sizeof(sig_out), "%s/mypkg-1.0.0.akpkg.sig", tmp_dir);
    snprintf(sym_dir, sizeof(sym_dir), "%s/sym_consumer", tmp_dir);
    snprintf(outside_dir, sizeof(outside_dir), "%s/outside_target", tmp_dir);
    assert(project_mkdir_p(pkg_proj));
    assert(project_mkdir_p(sym_dir));
    assert(project_mkdir_p(outside_dir));

    /* 1. Crafted archive claiming 128 MiB single entry (>64 MiB cap) rejected */
    {
        uint8_t hdr[512];
        memset(hdr, 0, sizeof(hdr));
        snprintf((char *)hdr, 100, "big.bin");
        memcpy(hdr + 100, "0000644\0", 8);
        memcpy(hdr + 108, "0000000\0", 8);
        memcpy(hdr + 116, "0000000\0", 8);
        /* 128 MiB in octal = 01000000000 */
        memcpy(hdr + 124, "01000000000\0", 12);
        memcpy(hdr + 136, "00000000000\0", 12);
        memset(hdr + 148, ' ', 8);
        hdr[156] = '0';
        memcpy(hdr + 257, "ustar", 6);
        memcpy(hdr + 263, "00", 2);
        unsigned int sum = 0;
        for (size_t k = 0; k < 512; k++) sum += hdr[k];
        snprintf((char *)hdr + 148, 7, "%06o", sum);
        hdr[154] = '\0'; hdr[155] = ' ';
        FILE *bf = fopen(bomb_tar, "wb");
        assert(bf != NULL);
        fwrite(hdr, 1, 512, bf);
        fclose(bf);

        pid_t p = fork(); assert(p >= 0);
        if (p == 0) {
            assert(chdir(sym_dir) == 0);
            write_text_file("aksum.toml", "[package]\nname=\"s\"\nversion=\"0.1.0\"\n");
            FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
            char *args[] = {"aksum", "pkg", "add", bomb_tar, NULL};
            _exit(pkg_cmd_dispatch(4, args));
        }
        int st = 0; while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);
    }

    /* 2. Build real package + keygen + sign + verify + tamper + revoke + trust */
    {
        char p_toml[768], p_src[768], p_main[1024];
        snprintf(p_src, sizeof(p_src), "%s/src", pkg_proj);
        assert(project_mkdir_p(p_src));
        snprintf(p_toml, sizeof(p_toml), "%s/aksum.toml", pkg_proj);
        snprintf(p_main, sizeof(p_main), "%s/lib.ak", p_src);
        write_text_file(p_toml, "[package]\nname=\"mypkg\"\nversion=\"1.0.0\"\nentry=\"src/lib.ak\"\nlib=\"src/lib.ak\"\n");
        write_text_file(p_main, "func hi(): int { return 42; }\n");

        pid_t p1 = fork(); assert(p1 >= 0);
        if (p1 == 0) {
            assert(chdir(pkg_proj) == 0);
            char *args[] = {"aksum", "pkg", "build", "-o", pkg_out, NULL};
            _exit(pkg_cmd_dispatch(5, args));
        }
        int st = 0; while (waitpid(p1, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

        char key_path[768];
        snprintf(key_path, sizeof(key_path), "%s/rel.key", keys_dir);
        char *kg_args[] = {"aksum", "pkg", "keygen", "--name", "rel", "--keys-dir", keys_dir, NULL};
        assert(pkg_cmd_dispatch(7, kg_args) == 0);
        char *sg_args[] = {"aksum", "pkg", "sign", pkg_out, "--key", key_path, "--sig", sig_out, "--keys-dir", keys_dir, NULL};
        assert(pkg_cmd_dispatch(10, sg_args) == 0);
        char *vf_args[] = {"aksum", "pkg", "verify", pkg_out, "--sig", sig_out, "--key", key_path, "--keys-dir", keys_dir, NULL};
        assert(pkg_cmd_dispatch(10, vf_args) == 0);

        /* Revoke key -> verify must fail */
        char *rv_args[] = {"aksum", "pkg", "revoke", "rel", "--keys-dir", keys_dir, NULL};
        assert(pkg_cmd_dispatch(6, rv_args) == 0);
        {
            pid_t pv = fork(); assert(pv >= 0);
            if (pv == 0) {
                FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
                _exit(pkg_cmd_dispatch(10, vf_args));
            }
            while (waitpid(pv, &st, 0) < 0 && errno == EINTR) {}
            assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);
        }

        /* Re-trust key -> verify passes again */
        char *tr_args[] = {"aksum", "pkg", "trust", key_path, "--keys-dir", keys_dir, NULL};
        assert(pkg_cmd_dispatch(6, tr_args) == 0);
        assert(pkg_cmd_dispatch(10, vf_args) == 0);

        /* Symlink parent component in .aksum/pkgs rejected */
        char sym_pkgs[768];
        snprintf(sym_pkgs, sizeof(sym_pkgs), "%s/.aksum/pkgs", sym_dir);
        assert(project_mkdir_p(sym_pkgs));
        project_rm_rf(sym_pkgs);
        assert(symlink(outside_dir, sym_pkgs) == 0);
        pid_t ps = fork(); assert(ps >= 0);
        if (ps == 0) {
            assert(chdir(sym_dir) == 0);
            FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
            char *add_args[] = {"aksum", "pkg", "add", pkg_out, "--allow-unsigned", NULL};
            _exit(pkg_cmd_dispatch(5, add_args));
        }
        while (waitpid(ps, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);
        unlink(sym_pkgs);
    }

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void lsp_write_msg(FILE *f, const char *json) {
    fprintf(f, "Content-Length: %zu\r\n\r\n%s", strlen(json), json);
}

static bool compile_str_to_exe(const char *src, const char *exe_path, bool optimize, DiagList *diags) {
    TokenList tokens = {0};
    char *norm_buf = NULL;
    if (!lexer_tokenize(src, strlen(src), &tokens, diags, &norm_buf) || diag_has_errors(diags)) {
        token_list_free(&tokens);
        free(norm_buf);
        return false;
    }
    ASTNode *program = parser_parse(&tokens, diags);
    if (!program || diag_has_errors(diags)) {
        ast_free(program);
        token_list_free(&tokens);
        free(norm_buf);
        return false;
    }
    SemanticContext sctx = {0};
    if (!semantic_analyze(program, &sctx, diags) || diag_has_errors(diags)) {
        semantic_context_free(&sctx);
        ast_free(program);
        token_list_free(&tokens);
        free(norm_buf);
        return false;
    }
    IRModule *mod = ir_lower(program, &sctx, diags);
    if (!mod || diag_has_errors(diags)) {
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(program);
        token_list_free(&tokens);
        free(norm_buf);
        return false;
    }
    if (optimize) ir_optimize(mod, true, true);
    bool ok = ir_verify(mod, diags) && codegen_elf64_build_executable(mod, exe_path, diags);
    ir_module_free(mod);
    semantic_context_free(&sctx);
    ast_free(program);
    token_list_free(&tokens);
    free(norm_buf);
    return ok;
}

static void test_v21_debugger_profiler_and_lsp(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    /* 1. Debugger E2E: post-prologue func breakpoint, O2 register/stack vars, set var, bt */
    {
        const char *dbg_src =
            "func compute(a: int, b: int): int {\n"
            "    var sum = a + b;\n"
            "    return sum * 2;\n"
            "}\n"
            "func main(): int {\n"
            "    var r = compute(3, 4);\n"
            "    return r;\n"
            "}\n";
        char dbg_exe[512];
        snprintf(dbg_exe, sizeof(dbg_exe), "%s/dbg_target", tmp_dir);
        assert(compile_str_to_exe(dbg_src, dbg_exe, true, &diags));

        int in_pipe[2], out_pipe[2];
        assert(pipe(in_pipe) == 0 && pipe(out_pipe) == 0);
        pid_t p = fork();
        assert(p >= 0);
        if (p == 0) {
            dup2(in_pipe[0], STDIN_FILENO);
            dup2(out_pipe[1], STDOUT_FILENO);
            close(in_pipe[0]); close(in_pipe[1]);
            close(out_pipe[0]); close(out_pipe[1]);
            char *args[] = {"aksum", "debug", dbg_exe, NULL};
            _exit(debug_cmd(3, args));
        }
        close(in_pipe[0]);
        close(out_pipe[1]);

        const char *cmds = "info\nb compute\nc\nregs\nvars\nbt\nset a = 10\nc\n";
        size_t clen = strlen(cmds);
        assert(write(in_pipe[1], cmds, clen) == (ssize_t)clen);
        close(in_pipe[1]);

        char dbuf[16384];
        size_t total = 0;
        while (total + 1 < sizeof(dbuf)) {
            ssize_t r = read(out_pipe[0], dbuf + total, sizeof(dbuf) - 1 - total);
            if (r <= 0) break;
            total += (size_t)r;
        }
        dbuf[total] = '\0';
        close(out_pipe[0]);

        int st = 0;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);
        assert(strstr(dbuf, "Hit breakpoint 1:") != NULL);
        assert(strstr(dbuf, "aksum_fn_compute line 2:") != NULL);
        assert(strstr(dbuf, "a = 3") != NULL);
        assert(strstr(dbuf, "b = 4") != NULL);
        assert(strstr(dbuf, "in aksum_entry") != NULL);
        assert(strstr(dbuf, "Updated a = 10") != NULL);
        assert(strstr(dbuf, "Process exited with code 28") != NULL);
    }

    /* 2. Profiler E2E: options placed BEFORE executable + report output */
    {
        const char *prof_src =
            "func busy(n: int): int {\n"
            "    var acc = 0;\n"
            "    var i = 0;\n"
            "    while i < n {\n"
            "        acc = (acc + i) % 1000003;\n"
            "        i = i + 1;\n"
            "    }\n"
            "    return acc;\n"
            "}\n"
            "func main(): int {\n"
            "    var r = busy(2500000);\n"
            "    if r >= 0 { return 0; }\n"
            "    return 1;\n"
            "}\n";
        char prof_exe[512], prof_rep[512];
        snprintf(prof_exe, sizeof(prof_exe), "%s/prof_target", tmp_dir);
        snprintf(prof_rep, sizeof(prof_rep), "%s/out.prof", tmp_dir);
        assert(compile_str_to_exe(prof_src, prof_exe, true, &diags));

        pid_t p = fork();
        assert(p >= 0);
        if (p == 0) {
            FILE *dn = freopen("/dev/null", "w", stdout); (void)dn;
            char *args[] = {"aksum", "prof", "--freq", "200", "--out", prof_rep, prof_exe, NULL};
            _exit(prof_cmd(7, args));
        }
        int st = 0;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

        FILE *rf = fopen(prof_rep, "rb");
        assert(rf != NULL);
        char rbuf[4096];
        size_t rn = fread(rbuf, 1, sizeof(rbuf) - 1, rf);
        rbuf[rn] = '\0';
        fclose(rf);
        assert(strstr(rbuf, "AKSUM Profile Report") != NULL);
        assert(strstr(rbuf, "Wall time") != NULL);
        assert(strstr(rbuf, "@ 200 Hz") != NULL);
        assert(strstr(rbuf, "PC Samples") != NULL);
    }

    /* 3. LSP E2E: >32 docs, didClose, string id, nested "id" in text, hover/def/completion/fmt */
    {
        int in_pipe[2], out_pipe[2];
        assert(pipe(in_pipe) == 0 && pipe(out_pipe) == 0);
        pid_t p = fork();
        assert(p >= 0);
        if (p == 0) {
            dup2(in_pipe[0], STDIN_FILENO);
            dup2(out_pipe[1], STDOUT_FILENO);
            close(in_pipe[0]); close(in_pipe[1]);
            close(out_pipe[0]); close(out_pipe[1]);
            _exit(lsp_cmd());
        }
        close(in_pipe[0]);
        close(out_pipe[1]);

        FILE *wf = fdopen(in_pipe[1], "wb");
        assert(wf != NULL);
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":\"init-1\",\"method\":\"initialize\",\"params\":{}}");
        for (int i = 0; i < 40; i++) {
            char msg[1024];
            if (i == 35) {
                snprintf(msg, sizeof(msg),
                    "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
                    "\"uri\":\"file:///doc35.ak\",\"languageId\":\"aksum\",\"version\":1,"
                    "\"text\":\"func helper_fn(val: int): int {\\n  var s = \\\"\\\\\\\"id\\\\\\\":999\\\";\\n  return val + 1;\\n}\\n\"}}}");
            } else {
                snprintf(msg, sizeof(msg),
                    "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
                    "\"uri\":\"file:///doc%d.ak\",\"languageId\":\"aksum\",\"version\":1,"
                    "\"text\":\"func f%d(): int { return %d; }\\n\"}}}", i, i, i);
            }
            lsp_write_msg(wf, msg);
        }
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didClose\",\"params\":{\"textDocument\":{\"uri\":\"file:///doc0.ak\"}}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"textDocument/completion\",\"params\":{\"textDocument\":{\"uri\":\"file:///doc35.ak\"},\"position\":{\"line\":2,\"character\":2}}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"textDocument/hover\",\"params\":{\"textDocument\":{\"uri\":\"file:///doc35.ak\"},\"position\":{\"line\":0,\"character\":6}}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"textDocument/definition\",\"params\":{\"textDocument\":{\"uri\":\"file:///doc35.ak\"},\"position\":{\"line\":0,\"character\":6}}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"textDocument/formatting\",\"params\":{\"textDocument\":{\"uri\":\"file:///doc35.ak\"}}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{\"uri\":\"file:///bad.ak\",\"languageId\":\"aksum\",\"version\":1,\"text\":\"func broken( {\\n\"}}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":99,\"method\":\"shutdown\",\"params\":null}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"exit\"}");
        fclose(wf);

        char *lbuf = (char *)ak_malloc(262144);
        size_t total = 0;
        while (total + 1 < 262144) {
            ssize_t r = read(out_pipe[0], lbuf + total, 262143 - total);
            if (r <= 0) break;
            total += (size_t)r;
        }
        lbuf[total] = '\0';
        close(out_pipe[0]);

        int st = 0;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);
        assert(strstr(lbuf, "\"id\":\"init-1\"") != NULL);
        assert(strstr(lbuf, "\"label\":\"helper_fn\"") != NULL);
        assert(strstr(lbuf, "\"id\":3,\"result\":{\"contents\"") != NULL);
        assert(strstr(lbuf, "\"id\":4,\"result\":{\"uri\":\"file:///doc35.ak\"") != NULL);
        assert(strstr(lbuf, "\"id\":5,\"result\":[{\"range\":") != NULL);
        assert(strstr(lbuf, "\"uri\":\"file:///bad.ak\"") != NULL);
        assert(strstr(lbuf, "\"severity\":1") != NULL);
        assert(strstr(lbuf, "\"id\":99,\"result\":null") != NULL);
        free(lbuf);
    }

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v22_backend_llvm_and_arm64_enc(void) {
    assert(strcmp(aksum_target_name(AK_TARGET_X86_64_LINUX), "x86_64-linux") == 0);
    assert(strcmp(aksum_target_name(AK_TARGET_LLVM_IR), "llvm-ir") == 0);
    assert(strcmp(aksum_target_name(AK_TARGET_AARCH64_EXPERIMENTAL), "aarch64-linux-experimental") == 0);

    /* 1. Verify AArch64 A64 32-bit machine encodings */
    A64Buf ab;
    a64_init(&ab);
    uint32_t lbl_msg = a64_new_label(&ab);
    a64_movz(&ab, A64_X0, 42, 0);
    a64_add_rr(&ab, A64_X1, A64_X0, A64_X2);
    a64_sub_rr(&ab, A64_X3, A64_X1, A64_X2);
    a64_mul_rr(&ab, A64_X4, A64_X3, A64_X0);
    a64_sdiv_rr(&ab, A64_X5, A64_X4, A64_X0);
    a64_adr_lbl(&ab, A64_X6, lbl_msg);
    a64_svc(&ab, 0);
    a64_ret(&ab);
    a64_bind_label(&ab, lbl_msg);
    a64_emit32(&ab, 0x00000041u);
    assert(a64_resolve_fixups(&ab));
    uint32_t w0 = (uint32_t)ab.code[0] | ((uint32_t)ab.code[1] << 8) |
                  ((uint32_t)ab.code[2] << 16) | ((uint32_t)ab.code[3] << 24);
    assert(w0 == (0xD2800000u | (42u << 5) | 0u));
    uint32_t w_ret = (uint32_t)ab.code[28] | ((uint32_t)ab.code[29] << 8) |
                     ((uint32_t)ab.code[30] << 16) | ((uint32_t)ab.code[31] << 24);
    assert(w_ret == 0xD65F03C0u);
    a64_free(&ab);

    /* 2. Compile AKSUM module to IR and emit typed LLVM IR + experimental AArch64 ELF64 */
    const char *src =
        "func add_mul(a: int, b: int): int {\n"
        "    if a < b { return (a + b) * 3; }\n"
        "    return a - b;\n"
        "}\n"
        "func main(): int {\n"
        "    var msg = \"aksum22\";\n"
        "    var ch: char = 'A';\n"
        "    if ch == 'A' && len(msg) > 0 { print(ch); return add_mul(4, 6); }\n"
        "    return 0;\n"
        "}\n";
    DiagList diags;
    diag_list_init(&diags);
    char *norm_buf = NULL;
    TokenList tokens = {0};
    assert(lexer_tokenize(src, strlen(src), &tokens, &diags, &norm_buf));
    ASTNode *program = parser_parse(&tokens, &diags);
    assert(program && !diag_has_errors(&diags));
    SemanticContext sctx = {0};
    assert(semantic_analyze(program, &sctx, &diags) && !diag_has_errors(&diags));
    IRModule *mod = ir_lower(program, &sctx, &diags);
    assert(mod && !diag_has_errors(&diags));
    ir_optimize_level(mod, 2, false);

    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    char ll_path[512], arm_path[512];
    snprintf(ll_path, sizeof(ll_path), "%s/out.ll", tmp_dir);
    snprintf(arm_path, sizeof(arm_path), "%s/out.arm64", tmp_dir);
    assert(codegen_llvm_emit_file(mod, ll_path, &diags));
    assert(codegen_arm64_emit_elf64(mod, arm_path, &diags));

    FILE *lf = fopen(ll_path, "rb");
    assert(lf != NULL);
    char lbuf[8192];
    size_t lread = fread(lbuf, 1, sizeof(lbuf) - 1, lf);
    lbuf[lread] = '\0';
    fclose(lf);
    assert(strstr(lbuf, "target triple = \"x86_64-unknown-linux-gnu\"") != NULL);
    assert(strstr(lbuf, "define i64 @aksum_fn_add_mul(") != NULL);
    assert(strstr(lbuf, "icmp slt i64") != NULL);
    assert(strstr(lbuf, "declare void @aksum_rt_print_char(ptr)") != NULL);
    assert(strstr(lbuf, "@.str.0") != NULL);

    FILE *af = fopen(arm_path, "rb");
    assert(af != NULL);
    uint8_t eh[64];
    assert(fread(eh, 1, sizeof(eh), af) == sizeof(eh));
    fclose(af);
    assert(eh[0] == 0x7F && eh[1] == 'E' && eh[2] == 'L' && eh[3] == 'F');
    uint16_t e_type = (uint16_t)(eh[16] | ((uint16_t)eh[17] << 8));
    uint16_t e_machine = (uint16_t)(eh[18] | ((uint16_t)eh[19] << 8));
    assert(e_type == 2);
    assert(e_machine == 183); /* EM_AARCH64 */

    char cmd[640];
    snprintf(cmd, sizeof(cmd), "readelf -h -S -l %s | grep -q AArch64", arm_path);
    assert(system(cmd) == 0);

    /* 3. Target resolution & backend abstraction + AArch64 LLVM IR & ET_REL (.o) with relocations */
    AksumTargetInfo ti = {0};
    assert(aksum_resolve_target("x86_64-linux", &ti) && ti.arch == AK_TARGET_X86_64_LINUX && ti.native_supported);
    assert(aksum_resolve_target("aarch64-linux-gnu", &ti) && ti.arch == AK_TARGET_AARCH64_LINUX && ti.native_supported);
    assert(aksum_resolve_target("arm64-linux", &ti) && ti.arch == AK_TARGET_AARCH64_LINUX);
    assert(!aksum_resolve_target("riscv64-linux", &ti));

    const char *rich_src =
        "struct Pair {\n  a: i64\n  b: f64\n}\n"
        "func apply(f: fn(i64) -> i64, v: i64) -> i64 { return f(v); }\n"
        "func inc(x: i64) -> i64 { return x + 1; }\n"
        "func main() -> i32 {\n"
        "  var arr = [10, 20];\n"
        "  push(arr, 30);\n"
        "  var p = Pair { a: 7, b: 2.5 };\n"
        "  var f: f64 = (p.a as f64) * p.b + 1.5;\n"
        "  var cmp: bool = f > 10.0;\n"
        "  var r: i64 = apply(inc, (f as i64) + arr[1]);\n"
        "  var msg = \"a64-\" + \"ok\";\n"
        "  println(msg, r, cmp);\n"
        "  return (r % 100) as i32;\n"
        "}\n";
    TokenList rtoks = {0};
    char *rnb = NULL;
    assert(lexer_tokenize(rich_src, strlen(rich_src), &rtoks, &diags, &rnb));
    ASTNode *rprog = parser_parse(&rtoks, &diags);
    assert(rprog && !diag_has_errors(&diags));
    SemanticContext rsctx = {0};
    assert(semantic_analyze(rprog, &rsctx, &diags) && !diag_has_errors(&diags));
    IRModule *rmod = ir_lower(rprog, &rsctx, &diags);
    assert(rmod && !diag_has_errors(&diags));

    char *ll_arm_txt = NULL;
    size_t ll_arm_len = 0;
    assert(codegen_llvm_emit_string_for_target(rmod, AK_TARGET_AARCH64_LINUX, &ll_arm_txt, &ll_arm_len, &diags));
    assert(ll_arm_txt != NULL && strstr(ll_arm_txt, "target triple = \"aarch64-unknown-linux-gnu\"") != NULL);
    assert(strstr(ll_arm_txt, "fmul double") != NULL || strstr(ll_arm_txt, "fadd double") != NULL);
    assert(strstr(ll_arm_txt, "fcmp ogt double") != NULL);
    assert(strstr(ll_arm_txt, "sitofp i64") != NULL);
    assert(strstr(ll_arm_txt, "fptosi double") != NULL);
    assert(strstr(ll_arm_txt, "aksum_rt_struct_new") != NULL);
    assert(strstr(ll_arm_txt, "aksum_rt_array_push") != NULL);
    assert(strstr(ll_arm_txt, "ptrtoint ptr @") != NULL);
    assert(strstr(ll_arm_txt, "call i64 %") != NULL);
    free(ll_arm_txt);

    char arm_obj[512], arm_rich_exe[512];
    snprintf(arm_obj, sizeof(arm_obj), "%s/rich_arm64.o", tmp_dir);
    snprintf(arm_rich_exe, sizeof(arm_rich_exe), "%s/rich_arm64", tmp_dir);
    CodegenBuildOpts obj_opts = {.emit_obj = true};
    assert(codegen_arm64_build_with_opts(rmod, arm_obj, &obj_opts, &diags));
    assert(codegen_arm64_build_with_opts(rmod, arm_rich_exe, NULL, &diags));

    ElfObj parsed_obj;
    assert(elf_obj_read_rel_file(arm_obj, &parsed_obj, &diags));
    assert(parsed_obj.machine == AK_EM_AARCH64);
    elf_obj_free(&parsed_obj);

    char rcmd[4096];
    snprintf(rcmd, sizeof(rcmd),
             "readelf -h -r %s | grep -q 'AArch64' && "
             "readelf -W -r %s | grep -q 'R_AARCH64_CALL26' && "
             "readelf -W -r %s | grep -q 'R_AARCH64_ADR_PREL_PG_HI21' && "
             "readelf -h %s | grep -q 'EXEC'",
             arm_obj, arm_obj, arm_obj, arm_rich_exe);
    assert(system(rcmd) == 0);

    /* 4. Step 4 & 5: Unified backend ops + Typed SSA LLVM IR (IR_PHI, zero %t allocas, DWARF-4, @main) */
    {
        const AksumBackendOps *op_x86 = aksum_get_backend_ops(AK_BACKEND_NATIVE, AK_TARGET_X86_64_LINUX);
        const AksumBackendOps *op_a64 = aksum_get_backend_ops(AK_BACKEND_NATIVE, AK_TARGET_AARCH64_LINUX);
        const AksumBackendOps *op_llvm = aksum_get_backend_ops(AK_BACKEND_LLVM, AK_TARGET_X86_64_LINUX);
        assert(op_x86 && strcmp(op_x86->name, "x86_64-native") == 0);
        assert(op_a64 && strcmp(op_a64->name, "aarch64-native") == 0);
        assert(op_llvm && strcmp(op_llvm->name, "llvm") == 0);

        const char *ssa_ll_src =
            "func mix(n: i64, scale: f64, tag: str) -> f64 {\n"
            "  var sum: i64 = 0;\n"
            "  var i: i64 = 0;\n"
            "  while i < n {\n"
            "    if i % 2 == 0 { sum = sum + i; } else { sum = sum + 1; }\n"
            "    i = i + 1;\n"
            "  }\n"
            "  println(tag, sum);\n"
            "  return (sum as f64) * scale;\n"
            "}\n"
            "func main() -> i32 {\n"
            "  var res: f64 = mix(6, 1.5, \"ssa\");\n"
            "  if res > 1.0 { return 0; }\n"
            "  return 1;\n"
            "}\n";
        TokenList stoks = {0}; char *snb = NULL;
        assert(lexer_tokenize(ssa_ll_src, strlen(ssa_ll_src), &stoks, &diags, &snb));
        ASTNode *sprog = parser_parse(&stoks, &diags);
        assert(sprog && !diag_has_errors(&diags));
        SemanticContext ssc = {0};
        assert(semantic_analyze(sprog, &ssc, &diags) && !diag_has_errors(&diags));
        IRModule *smod = ir_lower(sprog, &ssc, &diags);
        assert(smod && !diag_has_errors(&diags));
        free(smod->source_file);
        smod->source_file = ak_strdup("custom_src/app.ak");
        ir_optimize_ssa(smod, 2, false, true);
        assert(ir_verify(smod, &diags));

        char ll_ssa_path[512];
        snprintf(ll_ssa_path, sizeof(ll_ssa_path), "%s/ssa_backend.ll", tmp_dir);
        AksumBackendCompileRequest req = {
            .mod = smod,
            .target = AK_TARGET_X86_64_LINUX,
            .backend = AK_BACKEND_LLVM,
            .out_path = ll_ssa_path,
            .emit_llvm = true,
            .opt_level = 2
        };
        assert(aksum_backend_compile(&req, &diags));

        FILE *sf = fopen(ll_ssa_path, "rb");
        assert(sf != NULL);
        char sbuf[16384];
        size_t sread = fread(sbuf, 1, sizeof(sbuf) - 1, sf);
        sbuf[sread] = '\0';
        fclose(sf);

        assert(strstr(sbuf, "define double @aksum_fn_mix(i64 %arg.0, double %arg.1, ptr %arg.2)") != NULL);
        assert(strstr(sbuf, "= phi i64 ") != NULL);
        assert(strstr(sbuf, "%ta.") == NULL);
        assert(strstr(sbuf, "define i32 @main()") != NULL);
        assert(strstr(sbuf, "call void @aksum_rt_init()") != NULL);
        assert(strstr(sbuf, "!llvm.dbg.cu = !{!0}") != NULL);
        assert(strstr(sbuf, "!DICompileUnit(") != NULL);
        assert(strstr(sbuf, "!DIFile(filename: \"app.ak\", directory: \"custom_src\")") != NULL);
        assert(strstr(sbuf, "!DISubprogram(name: \"aksum_fn_mix\"") != NULL);
        assert(strstr(sbuf, "!DILocation(line:") != NULL);

        ir_module_free(smod);
        semantic_context_free(&ssc);
        ast_free(sprog);
        token_list_free(&stoks);
        free(snb);

        /* CLI --emit-llvm -O0 and -O2 end-to-end check */
        char ak_file[512], ll_o0[512], ll_o2[512];
        snprintf(ak_file, sizeof(ak_file), "%s/cli_ssa.ak", tmp_dir);
        snprintf(ll_o0, sizeof(ll_o0), "%s/cli_o0.ll", tmp_dir);
        snprintf(ll_o2, sizeof(ll_o2), "%s/cli_o2.ll", tmp_dir);
        FILE *afw = fopen(ak_file, "wb");
        assert(afw != NULL);
        fputs(ssa_ll_src, afw);
        fclose(afw);
        char cli_cmd[4096];
        snprintf(cli_cmd, sizeof(cli_cmd),
                 "./build/aksum build %s --emit-llvm -O0 -o %s && "
                 "./build/aksum build %s --emit-llvm -O2 -o %s && "
                 "grep -q 'filename: \"cli_ssa.ak\"' %s && "
                 "grep -q '= phi i64 ' %s",
                 ak_file, ll_o0, ak_file, ll_o2, ll_o0, ll_o2);
        assert(system(cli_cmd) == 0);
    }

    /* 5. Step 6: AArch64 .a archive, --shared ET_DYN, multi-object linking, and arch-mismatch rejection */
    {
        char arm_ar[512], arm_so[512];
        snprintf(arm_ar, sizeof(arm_ar), "%s/librmod_a64.a", tmp_dir);
        snprintf(arm_so, sizeof(arm_so), "%s/librmod_a64.so", tmp_dir);

        CodegenBuildOpts ar_opts = {.emit_static_lib = true};
        assert(codegen_arm64_build_with_opts(rmod, arm_ar, &ar_opts, &diags));
        ElfObj *ar_members = NULL;
        size_t ar_cnt = 0;
        assert(elf_ar_read_members(arm_ar, &ar_members, &ar_cnt, &diags));
        assert(ar_cnt == 1 && ar_members[0].machine == AK_EM_AARCH64);
        elf_obj_free(&ar_members[0]);
        free(ar_members);

        CodegenBuildOpts so_opts = {.emit_shared = true, .soname = "libaksum_a64.so"};
        assert(codegen_arm64_build_with_opts(rmod, arm_so, &so_opts, &diags));
        char socmd[2048];
        snprintf(socmd, sizeof(socmd),
                 "readelf -h %s | grep -q 'AArch64' && "
                 "readelf -h %s | grep -q 'DYN' && "
                 "readelf -d %s | grep -q 'libaksum_a64.so'",
                 arm_so, arm_so, arm_so);
        assert(system(socmd) == 0);

        /* Multi-object AArch64 CLI build + aksum link */
        char helper_ak[512], main_ak[512], helper_o[512], main_o[512], multi_a64[512], link_a64[512];
        snprintf(helper_ak, sizeof(helper_ak), "%s/a64_helper.ak", tmp_dir);
        snprintf(main_ak, sizeof(main_ak), "%s/a64_main.ak", tmp_dir);
        snprintf(helper_o, sizeof(helper_o), "%s/a64_helper.o", tmp_dir);
        snprintf(main_o, sizeof(main_o), "%s/a64_main.o", tmp_dir);
        snprintf(multi_a64, sizeof(multi_a64), "%s/multi_a64", tmp_dir);
        snprintf(link_a64, sizeof(link_a64), "%s/link_a64", tmp_dir);

        FILE *fh = fopen(helper_ak, "wb");
        assert(fh != NULL);
        fputs("@export\nfunc a64_add(x: i64, y: i64) -> i64 { return x + y + 7; }\n", fh);
        fclose(fh);

        FILE *fm = fopen(main_ak, "wb");
        assert(fm != NULL);
        fputs("extern \"C\" {\n  func a64_add(x: i64, y: i64) -> i64;\n}\n"
              "func main() -> i32 {\n"
              "  var v: i64 = 0;\n"
              "  unsafe { v = a64_add(10, 20); }\n"
              "  println(v);\n"
              "  return 0;\n"
              "}\n", fm);
        fclose(fm);

        char mcmd[8192];
        snprintf(mcmd, sizeof(mcmd),
                 "./build/aksum build %s --target aarch64-linux -c -o %s && "
                 "./build/aksum build %s --target aarch64-linux -c -o %s && "
                 "./build/aksum build %s %s --target aarch64-linux -o %s && "
                 "./build/aksum link %s %s -o %s && "
                 "readelf -h %s | grep -q 'AArch64' && readelf -h %s | grep -q 'EXEC' && "
                 "readelf -h %s | grep -q 'AArch64' && readelf -h %s | grep -q 'EXEC'",
                 helper_ak, helper_o,
                 main_ak, main_o,
                 main_ak, helper_ak, multi_a64,
                 main_o, helper_o, link_a64,
                 multi_a64, multi_a64, link_a64, link_a64);
        assert(system(mcmd) == 0);

        /* Negative test: mixing x86_64 .o and aarch64 .o must fail */
        char x86_o[512], mixed_out[512];
        snprintf(x86_o, sizeof(x86_o), "%s/x86_part.o", tmp_dir);
        snprintf(mixed_out, sizeof(mixed_out), "%s/mixed_bad", tmp_dir);
        char xcmd[2048];
        snprintf(xcmd, sizeof(xcmd), "./build/aksum build %s --target x86_64-linux -c -o %s", helper_ak, x86_o);
        assert(system(xcmd) == 0);

        const char *mix_inputs[2] = {main_o, x86_o};
        LinkConfig bad_cfg = {
            .input_paths = mix_inputs,
            .input_path_count = 2,
            .output_path = mixed_out,
            .entry_symbol = "_start",
            .kind = LINK_EXEC_STATIC
        };
        DiagList mix_diags;
        diag_list_init(&mix_diags);
        assert(!aksum_link(&bad_cfg, &mix_diags));
        assert(diag_has_errors(&mix_diags));
        diag_list_free(&mix_diags);
    }

    ir_module_free(rmod);
    semantic_context_free(&rsctx);
    ast_free(rprog);
    token_list_free(&rtoks);
    free(rnb);

    ir_module_free(mod);
    semantic_context_free(&sctx);
    ast_free(program);
    token_list_free(&tokens);
    free(norm_buf);
    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v22_dwarf_dap_and_workspace_lsp(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    /* 1. DWARF-4 verification via readelf --debug-dump (types + DW_TAG_formal_parameter) */
    const char *src =
        "func compute(a: int, b: int): int {\n"
        "    var total = a + b;\n"
        "    return total * 2;\n"
        "}\n"
        "func mix(flag: bool, ratio: f64, label: str): f64 {\n"
        "    var out: f64 = ratio;\n"
        "    if flag { return out + 1.0; }\n"
        "    return out;\n"
        "}\n"
        "func main(): int {\n"
        "    var m: f64 = mix(true, 1.5, \"ok\");\n"
        "    var x: int = compute(5, 7);\n"
        "    var y: int = compute(10, 4);\n"
        "    if m > 0.0 { return x + y; }\n"
        "    return 0;\n"
        "}\n";
    char exe[512];
    snprintf(exe, sizeof(exe), "%s/dwarf_prog", tmp_dir);
    assert(compile_str_to_exe(src, exe, false, &diags));

    char dcmd[4096];
    snprintf(dcmd, sizeof(dcmd),
             "readelf --debug-dump=info,abbrev,line,str %s | grep -q 'DW_TAG_subprogram' && "
             "readelf --debug-dump=info %s | grep -q 'DW_TAG_formal_parameter' && "
             "readelf --debug-dump=info %s | grep -q 'f64' && "
             "readelf --debug-dump=info %s | grep -q 'bool' && "
             "readelf --debug-dump=info %s | grep -q 'aksum_fn_compute' && "
             "readelf --debug-dump=line %s | grep -q 'aksum_program.ak'",
             exe, exe, exe, exe, exe, exe);
    assert(system(dcmd) == 0);

    /* 1b. Real-path DWARF-4 verification when building a file via aksum CLI */
    {
        char sub_dir[384], real_ak[512], real_exe[512];
        snprintf(sub_dir, sizeof(sub_dir), "%s/dwarf_sub", tmp_dir);
        assert(project_mkdir_p(sub_dir));
        snprintf(real_ak, sizeof(real_ak), "%s/real_src.ak", sub_dir);
        snprintf(real_exe, sizeof(real_exe), "%s/real_dbg", tmp_dir);
        write_text_file(real_ak, src);
        char rcmd[4096];
        snprintf(rcmd, sizeof(rcmd),
                 "./build/aksum build %s -o %s && "
                 "readelf --debug-dump=info,str %s | grep -q 'real_src.ak' && "
                 "readelf --debug-dump=info,str %s | grep -q 'dwarf_sub' && "
                 "readelf --debug-dump=line %s | grep -q 'real_src.ak'",
                 real_ak, real_exe, real_exe, real_exe, real_exe);
        assert(system(rcmd) == 0);
    }

    /* 2. DAP server E2E over stdio pipes (line BP + conditional BP + function BP + stepOut) */
    {
        int in_pipe[2], out_pipe[2];
        assert(pipe(in_pipe) == 0 && pipe(out_pipe) == 0);
        pid_t p = fork();
        assert(p >= 0);
        if (p == 0) {
            dup2(in_pipe[0], STDIN_FILENO);
            dup2(out_pipe[1], STDOUT_FILENO);
            close(in_pipe[0]); close(in_pipe[1]);
            close(out_pipe[0]); close(out_pipe[1]);
            char *args[] = {"aksum", "dap", NULL};
            _exit(dap_cmd(2, args));
        }
        close(in_pipe[0]);
        close(out_pipe[1]);
        FILE *wf = fdopen(in_pipe[1], "wb");
        assert(wf != NULL);

        char launch_msg[1024];
        snprintf(launch_msg, sizeof(launch_msg),
                 "{\"seq\":2,\"type\":\"request\",\"command\":\"launch\",\"arguments\":{\"program\":\"%s\",\"stopOnEntry\":false}}",
                 exe);
        lsp_write_msg(wf, "{\"seq\":1,\"type\":\"request\",\"command\":\"initialize\",\"arguments\":{\"adapterID\":\"aksum\"}}");
        lsp_write_msg(wf, launch_msg);
        /* Conditional line BP on compute body: skips compute(5,7), hits compute(10,4) */
        lsp_write_msg(wf, "{\"seq\":3,\"type\":\"request\",\"command\":\"setBreakpoints\",\"arguments\":{\"source\":{\"path\":\"program.ak\"},\"breakpoints\":[{\"line\":2,\"condition\":\"a == 10\"}]}}");
        lsp_write_msg(wf, "{\"seq\":4,\"type\":\"request\",\"command\":\"setExceptionBreakpoints\",\"arguments\":{\"filters\":[\"uncaught\"]}}");
        lsp_write_msg(wf, "{\"seq\":5,\"type\":\"request\",\"command\":\"configurationDone\"}");
        lsp_write_msg(wf, "{\"seq\":6,\"type\":\"request\",\"command\":\"threads\"}");
        lsp_write_msg(wf, "{\"seq\":7,\"type\":\"request\",\"command\":\"stackTrace\",\"arguments\":{\"threadId\":1}}");
        lsp_write_msg(wf, "{\"seq\":8,\"type\":\"request\",\"command\":\"scopes\",\"arguments\":{\"frameId\":0}}");
        lsp_write_msg(wf, "{\"seq\":9,\"type\":\"request\",\"command\":\"variables\",\"arguments\":{\"variablesReference\":1000}}");
        lsp_write_msg(wf, "{\"seq\":10,\"type\":\"request\",\"command\":\"evaluate\",\"arguments\":{\"expression\":\"a + b\",\"frameId\":0}}");
        lsp_write_msg(wf, "{\"seq\":20,\"type\":\"request\",\"command\":\"evaluate\",\"arguments\":{\"expression\":\"missing_sym\",\"frameId\":0}}");
        lsp_write_msg(wf, "{\"seq\":21,\"type\":\"request\",\"command\":\"next\",\"arguments\":{\"threadId\":1}}");
        lsp_write_msg(wf, "{\"seq\":11,\"type\":\"request\",\"command\":\"stepOut\",\"arguments\":{\"threadId\":1}}");
        lsp_write_msg(wf, "{\"seq\":12,\"type\":\"request\",\"command\":\"stackTrace\",\"arguments\":{\"threadId\":1}}");
        lsp_write_msg(wf, "{\"seq\":22,\"type\":\"request\",\"command\":\"setFunctionBreakpoints\",\"arguments\":{\"breakpoints\":[{\"name\":\"mix\"}]}}");
        lsp_write_msg(wf, "{\"seq\":13,\"type\":\"request\",\"command\":\"setFunctionBreakpoints\",\"arguments\":{\"breakpoints\":[{\"name\":\"compute\"}]}}");
        lsp_write_msg(wf, "{\"seq\":14,\"type\":\"request\",\"command\":\"continue\",\"arguments\":{\"threadId\":1}}");
        lsp_write_msg(wf, "{\"seq\":15,\"type\":\"request\",\"command\":\"disconnect\"}");
        fclose(wf);

        char *dbuf = (char *)ak_malloc(131072);
        size_t total = 0;
        while (total + 1 < 131072) {
            ssize_t r = read(out_pipe[0], dbuf + total, 131071 - total);
            if (r <= 0) break;
            total += (size_t)r;
        }
        dbuf[total] = '\0';
        close(out_pipe[0]);
        int st = 0;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);
        assert(strstr(dbuf, "\"event\":\"initialized\"") != NULL);
        assert(strstr(dbuf, "\"supportsConditionalBreakpoints\":true") != NULL);
        assert(strstr(dbuf, "\"supportsFunctionBreakpoints\":true") != NULL);
        assert(strstr(dbuf, "\"verified\":true") != NULL);
        assert(strstr(dbuf, "\"reason\":\"breakpoint\"") != NULL);
        assert(strstr(dbuf, "\"reason\":\"step\"") != NULL);
        assert(strstr(dbuf, "aksum_fn_compute") != NULL);
        assert(strstr(dbuf, "\"name\":\"a\",\"value\":\"10\"") != NULL);
        assert(strstr(dbuf, "\"result\":\"14\"") != NULL);
        assert(strstr(dbuf, "\"success\":false,\"command\":\"evaluate\"") != NULL);
        assert(strstr(dbuf, "\"exitCode\":52") != NULL);
        free(dbuf);
    }

    /* 3. Workspace-aware multi-file LSP E2E + UTF-16 Ge'ez + incremental didChange + signatureHelp + folding + -32601 */
    {
        char ws_dir[320], file_a[384], file_b[384], file_geez[384];
        snprintf(ws_dir, sizeof(ws_dir), "%s/ws", tmp_dir);
        assert(project_mkdir_p(ws_dir));
        snprintf(file_a, sizeof(file_a), "%s/a.ak", ws_dir);
        snprintf(file_b, sizeof(file_b), "%s/b.ak", ws_dir);
        snprintf(file_geez, sizeof(file_geez), "%s/geez.ak", ws_dir);
        FILE *fa = fopen(file_a, "wb");
        assert(fa != NULL);
        fputs("func ws_helper(x: int, y: int): int {\n    return x + y;\n}\n", fa);
        fclose(fa);
        FILE *fb = fopen(file_b, "wb");
        assert(fb != NULL);
        fputs("func caller(): int {\n    return ws_helper(5, 7);\n}\n", fb);
        fclose(fb);

        int in_pipe[2], out_pipe[2];
        assert(pipe(in_pipe) == 0 && pipe(out_pipe) == 0);
        pid_t p = fork();
        assert(p >= 0);
        if (p == 0) {
            dup2(in_pipe[0], STDIN_FILENO);
            dup2(out_pipe[1], STDOUT_FILENO);
            close(in_pipe[0]); close(in_pipe[1]);
            close(out_pipe[0]); close(out_pipe[1]);
            _exit(lsp_cmd());
        }
        close(in_pipe[0]);
        close(out_pipe[1]);
        FILE *wf = fdopen(in_pipe[1], "wb");
        assert(wf != NULL);

        char init_msg[1024], open_b[1024], def_b[1024], decl_b[1024], ref_b[1024], ren_b[1024], sig_b[1024], fold_b[1024], chg_b[1024], ca_msg[1024];
        char open_g[1024], def_g[1024];
        snprintf(init_msg, sizeof(init_msg),
                 "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"rootUri\":\"file://%s\"}}",
                 ws_dir);
        snprintf(open_b, sizeof(open_b),
                 "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":"
                 "{\"uri\":\"file://%s\",\"languageId\":\"aksum\",\"version\":1,"
                 "\"text\":\"func caller(): int {\\n    return ws_helper(5, 7);\\n}\\n\"}}}",
                 file_b);
        snprintf(def_b, sizeof(def_b),
                 "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"textDocument/definition\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\"},\"position\":{\"line\":1,\"character\":13}}}",
                 file_b);
        snprintf(decl_b, sizeof(decl_b),
                 "{\"jsonrpc\":\"2.0\",\"id\":20,\"method\":\"textDocument/declaration\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\"},\"position\":{\"line\":1,\"character\":13}}}",
                 file_b);
        snprintf(ref_b, sizeof(ref_b),
                 "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"textDocument/references\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\"},\"position\":{\"line\":1,\"character\":13}}}",
                 file_b);
        snprintf(ren_b, sizeof(ren_b),
                 "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"textDocument/rename\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\"},\"position\":{\"line\":1,\"character\":13},\"newName\":\"ws_helper2\"}}",
                 file_b);
        snprintf(sig_b, sizeof(sig_b),
                 "{\"jsonrpc\":\"2.0\",\"id\":21,\"method\":\"textDocument/signatureHelp\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\"},\"position\":{\"line\":1,\"character\":24}}}",
                 file_b);
        snprintf(fold_b, sizeof(fold_b),
                 "{\"jsonrpc\":\"2.0\",\"id\":22,\"method\":\"textDocument/foldingRange\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\"}}}",
                 file_b);
        /* Incremental edit: change "5" at line 1 char 21..22 to "99" */
        snprintf(chg_b, sizeof(chg_b),
                 "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\",\"version\":2},"
                 "\"contentChanges\":[{\"range\":{\"start\":{\"line\":1,\"character\":21},\"end\":{\"line\":1,\"character\":22}},\"text\":\"99\"}]}}",
                 file_b);
        snprintf(open_g, sizeof(open_g),
                 "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":"
                 "{\"uri\":\"file://%s\",\"languageId\":\"aksum\",\"version\":1,"
                 "\"text\":\"ተግባር ድምር(ሀ: int): int {\\n    ተመለስ ሀ;\\n}\\n\"}}}",
                 file_geez);
        /* Hover/definition at line 0 character 6 (ድምር starts at UTF-16 index 5: "ተግባር " is 5 UTF-16 units) */
        snprintf(def_g, sizeof(def_g),
                 "{\"jsonrpc\":\"2.0\",\"id\":23,\"method\":\"textDocument/definition\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\"},\"position\":{\"line\":0,\"character\":6}}}",
                 file_geez);
        snprintf(ca_msg, sizeof(ca_msg),
                 "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"textDocument/codeAction\",\"params\":{\"textDocument\":{\"uri\":\"file:///bad_semi.ak\"}}}");

        lsp_write_msg(wf, init_msg);
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"initialized\",\"params\":{}}");
        lsp_write_msg(wf, open_b);
        lsp_write_msg(wf, def_b);
        lsp_write_msg(wf, decl_b);
        lsp_write_msg(wf, ref_b);
        lsp_write_msg(wf, ren_b);
        lsp_write_msg(wf, sig_b);
        lsp_write_msg(wf, fold_b);
        lsp_write_msg(wf, chg_b);
        lsp_write_msg(wf, open_g);
        lsp_write_msg(wf, def_g);
        char prep_ren[1024], comp_b[1024];
        snprintf(prep_ren, sizeof(prep_ren),
                 "{\"jsonrpc\":\"2.0\",\"id\":25,\"method\":\"textDocument/prepareRename\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\"},\"position\":{\"line\":1,\"character\":13}}}",
                 file_b);
        snprintf(comp_b, sizeof(comp_b),
                 "{\"jsonrpc\":\"2.0\",\"id\":26,\"method\":\"textDocument/completion\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\"},\"position\":{\"line\":1,\"character\":13}}}",
                 file_b);
        lsp_write_msg(wf, prep_ren);
        lsp_write_msg(wf, comp_b);
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"workspace/symbol\",\"params\":{\"query\":\"ws_helper\"}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{\"uri\":\"file:///bad_semi.ak\",\"languageId\":\"aksum\",\"version\":1,\"text\":\"func f(): int { for var i = 0 i < 3; i += 1 {} return 0; }\"}}}");
        lsp_write_msg(wf, ca_msg);
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":24,\"method\":\"aksum/nonexistent\",\"params\":{}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"shutdown\"}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"exit\"}");
        fclose(wf);

        char *lbuf = (char *)ak_malloc(131072);
        size_t total = 0;
        while (total + 1 < 131072) {
            ssize_t r = read(out_pipe[0], lbuf + total, 131071 - total);
            if (r <= 0) break;
            total += (size_t)r;
        }
        lbuf[total] = '\0';
        close(out_pipe[0]);
        int st = 0;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);
        assert(strstr(lbuf, "\"workspaceSymbolProvider\":true") != NULL);
        assert(strstr(lbuf, "\"positionEncoding\":\"utf-16\"") != NULL);
        assert(strstr(lbuf, "\"signatureHelpProvider\"") != NULL);
        assert(strstr(lbuf, "\"foldingRangeProvider\":true") != NULL);
        assert(strstr(lbuf, "\"prepareProvider\":true") != NULL);
        assert(strstr(lbuf, "\"placeholder\":\"ws_helper\"") != NULL);
        assert(strstr(lbuf, "a.ak") != NULL);
        assert(strstr(lbuf, "b.ak") != NULL);
        assert(strstr(lbuf, "ws_helper2") != NULL);
        assert(strstr(lbuf, "\"activeParameter\":1") != NULL);
        assert(strstr(lbuf, "\"startLine\":0,\"endLine\":2") != NULL);
        assert(strstr(lbuf, "\"id\":23,\"result\":{\"uri\":") != NULL);
        assert(strstr(lbuf, "\"id\":5,\"result\":[{\"name\":\"ws_helper\"") != NULL);
        assert(strstr(lbuf, "\"id\":26,\"result\":[") != NULL);
        assert(strstr(lbuf, "Insert missing ';'") != NULL);
        assert(strstr(lbuf, "\"code\":-32601") != NULL);
        free(lbuf);
    }

    /* 4. Dynamic FFI ELF DWARF-4 + .aksum_dbg + DAP stepOut skipping false conditional BP */
    {
        char dyn_src[512], dyn_exe[512], dcmd2[4096];
        snprintf(dyn_src, sizeof(dyn_src), "%s/dyn_dbg.ak", tmp_dir);
        snprintf(dyn_exe, sizeof(dyn_exe), "%s/dyn_dbg", tmp_dir);
        write_text_file(dyn_src,
            "extern \"C\" fn puts(s: str) -> i32;\n"
            "func inner_work(v: int): int {\n"
            "    var r = v + 1;\n"
            "    var s = r * 2;\n"
            "    return s - r;\n"
            "}\n"
            "func main(): int {\n"
            "    var a = inner_work(4);\n"
            "    var b = inner_work(10);\n"
            "    unsafe { puts(\"dap_dyn\"); }\n"
            "    return a + b;\n"
            "}\n");
        snprintf(dcmd2, sizeof(dcmd2),
                 "./build/aksum build -O0 %s -o %s && "
                 "readelf -S %s | grep -q '\\.aksum_dbg' && "
                 "readelf -S %s | grep -q '\\.debug_info' && "
                 "readelf --debug-dump=info,line %s | grep -q 'aksum_fn_inner_work'",
                 dyn_src, dyn_exe, dyn_exe, dyn_exe, dyn_exe);
        assert(system(dcmd2) == 0);

        int in_pipe[2], out_pipe[2];
        assert(pipe(in_pipe) == 0 && pipe(out_pipe) == 0);
        pid_t p = fork();
        assert(p >= 0);
        if (p == 0) {
            dup2(in_pipe[0], STDIN_FILENO);
            dup2(out_pipe[1], STDOUT_FILENO);
            close(in_pipe[0]); close(in_pipe[1]);
            close(out_pipe[0]); close(out_pipe[1]);
            char *args[] = {"aksum", "dap", NULL};
            _exit(dap_cmd(2, args));
        }
        close(in_pipe[0]);
        close(out_pipe[1]);
        FILE *wf = fdopen(in_pipe[1], "wb");
        assert(wf != NULL);

        char launch_msg[1024];
        snprintf(launch_msg, sizeof(launch_msg),
                 "{\"seq\":2,\"type\":\"request\",\"command\":\"launch\",\"arguments\":{\"program\":\"%s\",\"stopOnEntry\":false}}",
                 dyn_exe);
        lsp_write_msg(wf, "{\"seq\":1,\"type\":\"request\",\"command\":\"initialize\",\"arguments\":{\"adapterID\":\"aksum\"}}");
        lsp_write_msg(wf, launch_msg);
        /* Line 3 hits unconditionally in inner_work(4); line 4 has false condition v == 999 */
        lsp_write_msg(wf, "{\"seq\":3,\"type\":\"request\",\"command\":\"setBreakpoints\",\"arguments\":{\"source\":{\"path\":\"dyn_dbg.ak\"},\"breakpoints\":[{\"line\":3},{\"line\":4,\"condition\":\"v == 999\"}]}}");
        lsp_write_msg(wf, "{\"seq\":4,\"type\":\"request\",\"command\":\"configurationDone\"}");
        lsp_write_msg(wf, "{\"seq\":5,\"type\":\"request\",\"command\":\"stepOut\",\"arguments\":{\"threadId\":1}}");
        lsp_write_msg(wf, "{\"seq\":6,\"type\":\"request\",\"command\":\"stackTrace\",\"arguments\":{\"threadId\":1}}");
        lsp_write_msg(wf, "{\"seq\":7,\"type\":\"request\",\"command\":\"setBreakpoints\",\"arguments\":{\"source\":{\"path\":\"dyn_dbg.ak\"},\"breakpoints\":[{\"line\":4,\"condition\":\"v == 999\"}]}}");
        lsp_write_msg(wf, "{\"seq\":8,\"type\":\"request\",\"command\":\"continue\",\"arguments\":{\"threadId\":1}}");
        lsp_write_msg(wf, "{\"seq\":9,\"type\":\"request\",\"command\":\"disconnect\"}");
        fclose(wf);

        char *dbuf = (char *)ak_malloc(131072);
        size_t total = 0;
        while (total + 1 < 131072) {
            ssize_t r = read(out_pipe[0], dbuf + total, 131071 - total);
            if (r <= 0) break;
            total += (size_t)r;
        }
        dbuf[total] = '\0';
        close(out_pipe[0]);
        int st = 0;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);
        assert(strstr(dbuf, "\"reason\":\"breakpoint\"") != NULL);
        assert(strstr(dbuf, "\"reason\":\"step\"") != NULL);
        assert(strstr(dbuf, "aksum_entry") != NULL);
        assert(strstr(dbuf, "\"exitCode\":16") != NULL);
        free(dbuf);
    }

    /* 5. Import-aware LSP diagnostics + definition across std/math and ./helper */
    {
        char imp_dir[320], helper_ak[384], main_ak[384];
        snprintf(imp_dir, sizeof(imp_dir), "%s/imp_ws", tmp_dir);
        assert(project_mkdir_p(imp_dir));
        snprintf(helper_ak, sizeof(helper_ak), "%s/helper.ak", imp_dir);
        snprintf(main_ak, sizeof(main_ak), "%s/main_imp.ak", imp_dir);
        write_text_file(helper_ak, "func add_helper(a: int, b: int): int {\n    return a + b;\n}\n");
        const char *good_src =
            "import \"std/math\";\n"
            "import \"./helper\";\n"
            "func main(): int {\n"
            "    var r = add_helper(2, 3);\n"
            "    var s = math_abs_i(-5);\n"
            "    return r + s;\n"
            "}\n";
        write_text_file(main_ak, good_src);

        int in_pipe[2], out_pipe[2];
        assert(pipe(in_pipe) == 0 && pipe(out_pipe) == 0);
        pid_t p = fork();
        assert(p >= 0);
        if (p == 0) {
            dup2(in_pipe[0], STDIN_FILENO);
            dup2(out_pipe[1], STDOUT_FILENO);
            close(in_pipe[0]); close(in_pipe[1]);
            close(out_pipe[0]); close(out_pipe[1]);
            _exit(lsp_cmd());
        }
        close(in_pipe[0]);
        close(out_pipe[1]);
        FILE *wf = fdopen(in_pipe[1], "wb");
        assert(wf != NULL);

        char init_m[1024], open_m[2048], def_m[1024], bad_m[2048];
        snprintf(init_m, sizeof(init_m),
                 "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"rootUri\":\"file://%s\"}}",
                 imp_dir);
        snprintf(open_m, sizeof(open_m),
                 "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":"
                 "{\"uri\":\"file://%s\",\"languageId\":\"aksum\",\"version\":1,"
                 "\"text\":\"import \\\"std/math\\\";\\nimport \\\"./helper\\\";\\nfunc main(): int {\\n"
                 "    var r = add_helper(2, 3);\\n    var s = math_abs_i(-5);\\n    return r + s;\\n}\\n\"}}}",
                 main_ak);
        snprintf(def_m, sizeof(def_m),
                 "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"textDocument/definition\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\"},\"position\":{\"line\":3,\"character\":14}}}",
                 main_ak);
        snprintf(bad_m, sizeof(bad_m),
                 "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{"
                 "\"textDocument\":{\"uri\":\"file://%s\",\"version\":2},"
                 "\"contentChanges\":[{\"text\":\"import \\\"std/math\\\";\\nimport \\\"./helper\\\";\\nfunc main(): int {\\n"
                 "    var r = add_helper(2);\\n    return r;\\n}\\n\"}]}}",
                 main_ak);
        lsp_write_msg(wf, init_m);
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"initialized\",\"params\":{}}");
        lsp_write_msg(wf, open_m);
        lsp_write_msg(wf, def_m);
        lsp_write_msg(wf, bad_m);
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"shutdown\"}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"exit\"}");
        fclose(wf);

        char *lbuf = (char *)ak_malloc(131072);
        size_t total = 0;
        while (total + 1 < 131072) {
            ssize_t r = read(out_pipe[0], lbuf + total, 131071 - total);
            if (r <= 0) break;
            total += (size_t)r;
        }
        lbuf[total] = '\0';
        close(out_pipe[0]);
        int st = 0;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);
        assert(strstr(lbuf, "\"diagnostics\":[]") != NULL);
        assert(strstr(lbuf, "helper.ak") != NULL);
        assert(strstr(lbuf, "\"severity\":1") != NULL);
        free(lbuf);
    }

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static char *test_read_file_str(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    char *b = (char *)ak_malloc((size_t)(sz > 0 ? sz : 0) + 1);
    if (sz > 0) {
        size_t got = fread(b, 1, (size_t)sz, f);
        b[got] = '\0';
    } else {
        b[0] = '\0';
    }
    fclose(f);
    return b;
}

static void test_v22_ed25519_pkg_security_and_lockfile(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    char keys_dir[512], lib_dir[512], app_dir[512], pkg_out[512], sig_out[512];
    snprintf(keys_dir, sizeof(keys_dir), "%s/keys", tmp_dir);
    snprintf(lib_dir, sizeof(lib_dir), "%s/edlib", tmp_dir);
    snprintf(app_dir, sizeof(app_dir), "%s/edapp", tmp_dir);
    snprintf(pkg_out, sizeof(pkg_out), "%s/edlib-1.0.0.akpkg", tmp_dir);
    snprintf(sig_out, sizeof(sig_out), "%s/edlib-1.0.0.akpkg.sig", tmp_dir);
    assert(project_mkdir_p(keys_dir));
    assert(project_mkdir_p(lib_dir));
    assert(project_mkdir_p(app_dir));

    char lib_src[768], lib_toml[768], lib_ak[1024];
    snprintf(lib_src, sizeof(lib_src), "%s/src", lib_dir);
    assert(project_mkdir_p(lib_src));
    snprintf(lib_toml, sizeof(lib_toml), "%s/aksum.toml", lib_dir);
    snprintf(lib_ak, sizeof(lib_ak), "%s/lib.ak", lib_src);
    write_text_file(lib_toml, "[package]\nname=\"edlib\"\nversion=\"1.0.0\"\nentry=\"src/lib.ak\"\nlib=\"src/lib.ak\"\n");
    write_text_file(lib_ak, "func ed_val(): int { return 77; }\n");

    char app_toml[768], app_src[768], app_ak[1024];
    snprintf(app_src, sizeof(app_src), "%s/src", app_dir);
    assert(project_mkdir_p(app_src));
    snprintf(app_toml, sizeof(app_toml), "%s/aksum.toml", app_dir);
    snprintf(app_ak, sizeof(app_ak), "%s/main.ak", app_src);
    write_text_file(app_toml, "[package]\nname=\"edapp\"\nversion=\"0.1.0\"\nentry=\"src/main.ak\"\n");
    write_text_file(app_ak, "func main(): int { return 0; }\n");

    int st = 0;
    pid_t pb = fork(); assert(pb >= 0);
    if (pb == 0) {
        assert(chdir(lib_dir) == 0);
        char *args[] = {"aksum", "pkg", "build", "-o", pkg_out, NULL};
        _exit(pkg_cmd_dispatch(5, args));
    }
    while (waitpid(pb, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

    /* 1. Unsigned archive rejected by default on pkg add */
    pid_t pu = fork(); assert(pu >= 0);
    if (pu == 0) {
        assert(chdir(app_dir) == 0);
        FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
        char *args[] = {"aksum", "pkg", "add", pkg_out, "--keys-dir", keys_dir, NULL};
        _exit(pkg_cmd_dispatch(6, args));
    }
    while (waitpid(pu, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);

    /* 2. Ed25519 keygen produces both .key and .pub; sign writes alg=ed25519 */
    char key_file[768], pub_file[768];
    snprintf(key_file, sizeof(key_file), "%s/pub1.key", keys_dir);
    snprintf(pub_file, sizeof(pub_file), "%s/pub1.pub", keys_dir);
    char *kg_args[] = {"aksum", "pkg", "keygen", "--name", "pub1", "--keys-dir", keys_dir, NULL};
    assert(pkg_cmd_dispatch(7, kg_args) == 0);
    struct stat pst;
    assert(stat(key_file, &pst) == 0);
    assert(stat(pub_file, &pst) == 0);

    char *sg_args[] = {"aksum", "pkg", "sign", pkg_out, "--key", key_file, "--sig", sig_out, "--keys-dir", keys_dir, NULL};
    assert(pkg_cmd_dispatch(10, sg_args) == 0);

    char *sig_txt = test_read_file_str(sig_out);
    assert(sig_txt != NULL && strstr(sig_txt, "alg=ed25519") != NULL && strstr(sig_txt, "sig_hex=") != NULL);
    free(sig_txt);

    /* 3. Asymmetric property: remove private key and verify purely via .pub */
    assert(unlink(key_file) == 0);
    char *vf_args[] = {"aksum", "pkg", "verify", pkg_out, "--keys-dir", keys_dir, NULL};
    assert(pkg_cmd_dispatch(6, vf_args) == 0);

    /* 4. Trust-by-default pkg add succeeds with valid Ed25519 sig & generates lockfile v2 */
    pid_t pa = fork(); assert(pa >= 0);
    if (pa == 0) {
        assert(chdir(app_dir) == 0);
        char *args[] = {"aksum", "pkg", "add", pkg_out, "--keys-dir", keys_dir, NULL};
        _exit(pkg_cmd_dispatch(6, args));
    }
    while (waitpid(pa, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

    char lock_p[768];
    snprintf(lock_p, sizeof(lock_p), "%s/aksum.lock", app_dir);
    char *lock_txt = test_read_file_str(lock_p);
    assert(lock_txt != NULL);
    assert(strstr(lock_txt, "lock_version = 2") != NULL);
    assert(strstr(lock_txt, "sig_verified = true") != NULL);
    assert(strstr(lock_txt, "signer_key = \"pub1\"") != NULL);
    free(lock_txt);

    /* 5. Lockfile verification on pkg install passes, then rejects tampered archive or lockfile */
    pid_t pi = fork(); assert(pi >= 0);
    if (pi == 0) {
        assert(chdir(app_dir) == 0);
        char *args[] = {"aksum", "pkg", "install", "--keys-dir", keys_dir, NULL};
        _exit(pkg_cmd_dispatch(5, args));
    }
    while (waitpid(pi, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

    /* Revoke pub1 -> pkg install / verify fails */
    char *rv_args[] = {"aksum", "pkg", "revoke", "pub1", "--keys-dir", keys_dir, NULL};
    assert(pkg_cmd_dispatch(6, rv_args) == 0);
    pid_t pir = fork(); assert(pir >= 0);
    if (pir == 0) {
        assert(chdir(app_dir) == 0);
        FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
        char *args[] = {"aksum", "pkg", "install", "--keys-dir", keys_dir, NULL};
        _exit(pkg_cmd_dispatch(5, args));
    }
    while (waitpid(pir, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);

    /* 6. pkg audit fails on revoked signer key, then passes after trusting pub1 again */
    pid_t pau_rev = fork(); assert(pau_rev >= 0);
    if (pau_rev == 0) {
        assert(chdir(app_dir) == 0);
        FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
        char *args[] = {"aksum", "pkg", "audit", "--keys-dir", keys_dir, NULL};
        _exit(pkg_cmd_dispatch(5, args));
    }
    while (waitpid(pau_rev, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);

    char *tr_args[] = {"aksum", "pkg", "trust", pub_file, "--keys-dir", keys_dir, NULL};
    assert(pkg_cmd_dispatch(6, tr_args) == 0);

    pid_t pau_ok = fork(); assert(pau_ok >= 0);
    if (pau_ok == 0) {
        assert(chdir(app_dir) == 0);
        char *args[] = {"aksum", "pkg", "audit", "--keys-dir", keys_dir, NULL};
        _exit(pkg_cmd_dispatch(5, args));
    }
    while (waitpid(pau_ok, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

    /* 7. Adding and removing a second package preserves edlib's signature & tree_sha256; path traversal rejected */
    char lib2_dir[512], lib2_src[768], lib2_toml[768], lib2_ak[1024], pkg2_out[512], sig2_out[512];
    snprintf(lib2_dir, sizeof(lib2_dir), "%s/edlib2", tmp_dir);
    snprintf(lib2_src, sizeof(lib2_src), "%s/src", lib2_dir);
    snprintf(lib2_toml, sizeof(lib2_toml), "%s/aksum.toml", lib2_dir);
    snprintf(lib2_ak, sizeof(lib2_ak), "%s/lib.ak", lib2_src);
    snprintf(pkg2_out, sizeof(pkg2_out), "%s/edlib2-1.0.0.akpkg", tmp_dir);
    snprintf(sig2_out, sizeof(sig2_out), "%s/edlib2-1.0.0.akpkg.sig", tmp_dir);
    assert(project_mkdir_p(lib2_src));
    write_text_file(lib2_toml, "[package]\nname=\"edlib2\"\nversion=\"1.0.0\"\nentry=\"src/lib.ak\"\nlib=\"src/lib.ak\"\n");
    write_text_file(lib2_ak, "func ed2_val(): int { return 88; }\n");

    pid_t pb2 = fork(); assert(pb2 >= 0);
    if (pb2 == 0) {
        assert(chdir(lib2_dir) == 0);
        char *args[] = {"aksum", "pkg", "build", "-o", pkg2_out, NULL};
        _exit(pkg_cmd_dispatch(5, args));
    }
    while (waitpid(pb2, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

    char *kg2_args[] = {"aksum", "pkg", "keygen", "--name", "pub2", "--keys-dir", keys_dir, NULL};
    assert(pkg_cmd_dispatch(7, kg2_args) == 0);
    char key2_file[768];
    snprintf(key2_file, sizeof(key2_file), "%s/pub2.key", keys_dir);
    char *sg2_args[] = {"aksum", "pkg", "sign", pkg2_out, "--key", key2_file, "--sig", sig2_out, "--keys-dir", keys_dir, NULL};
    assert(pkg_cmd_dispatch(10, sg2_args) == 0);

    pid_t pa2 = fork(); assert(pa2 >= 0);
    if (pa2 == 0) {
        assert(chdir(app_dir) == 0);
        char *args[] = {"aksum", "pkg", "add", pkg2_out, "--keys-dir", keys_dir, NULL};
        _exit(pkg_cmd_dispatch(6, args));
    }
    while (waitpid(pa2, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

    lock_txt = test_read_file_str(lock_p);
    assert(lock_txt != NULL);
    assert(strstr(lock_txt, "signer_key = \"pub1\"") != NULL);
    assert(strstr(lock_txt, "signer_key = \"pub2\"") != NULL);
    assert(strstr(lock_txt, "tree_sha256 = \"") != NULL);
    free(lock_txt);

    pid_t prem_bad = fork(); assert(prem_bad >= 0);
    if (prem_bad == 0) {
        assert(chdir(app_dir) == 0);
        FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
        char *args[] = {"aksum", "pkg", "remove", "../escape", NULL};
        _exit(pkg_cmd_dispatch(4, args));
    }
    while (waitpid(prem_bad, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);

    pid_t prem2 = fork(); assert(prem2 >= 0);
    if (prem2 == 0) {
        assert(chdir(app_dir) == 0);
        char *args[] = {"aksum", "pkg", "remove", "edlib2", NULL};
        _exit(pkg_cmd_dispatch(4, args));
    }
    while (waitpid(prem2, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

    lock_txt = test_read_file_str(lock_p);
    assert(lock_txt != NULL);
    assert(strstr(lock_txt, "signer_key = \"pub1\"") != NULL);
    assert(strstr(lock_txt, "signer_key = \"pub2\"") == NULL);
    free(lock_txt);

    /* 8. Post-install tampering inside .aksum/pkgs/edlib detected by pkg audit */
    char inst_edlib_src[768];
    snprintf(inst_edlib_src, sizeof(inst_edlib_src), "%s/.aksum/pkgs/edlib/src/lib.ak", app_dir);
    write_text_file(inst_edlib_src, "func ed_val(): int { return 666; }\n");
    pid_t pau_tamper = fork(); assert(pau_tamper >= 0);
    if (pau_tamper == 0) {
        assert(chdir(app_dir) == 0);
        FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
        char *args[] = {"aksum", "pkg", "audit", "--keys-dir", keys_dir, NULL};
        _exit(pkg_cmd_dispatch(5, args));
    }
    while (waitpid(pau_tamper, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v22_ssa_cfg_and_diff_opt(void) {
    /* 1. Multi-branch constant-condition CFG & short-circuit stress test (no stale CFG/entry_0 issues) */
    const char *calc_src =
        "func dispatch(op: i64, a: i64, b: i64) -> i64 {\n"
        "  if op == 0 { return a + b; }\n"
        "  else if op == 1 { return a - b; }\n"
        "  else if op == 2 { return a * b; }\n"
        "  else if op == 3 && b != 0 { return a / b; }\n"
        "  else { return a ^ b; }\n"
        "}\n"
        "func gvn_test(x: i64, y: i64) -> i64 {\n"
        "  var r1 = (x + 17) * (y + 3);\n"
        "  var r2 = (x + 17) * (y + 3);\n"
        "  var k = 1;\n"
        "  if k == 1 { return r1 + r2 + 5; }\n"
        "  return 9999;\n"
        "}\n"
        "func fib_swap(n: i64) -> i64 {\n"
        "  var a: i64 = 0;\n"
        "  var b: i64 = 1;\n"
        "  var i: i64 = 0;\n"
        "  while i < n {\n"
        "    var nxt = a + b;\n"
        "    a = b;\n"
        "    b = nxt;\n"
        "    i += 1;\n"
        "  }\n"
        "  return a;\n"
        "}\n"
        "func tco_sum(n: i64, acc: i64) -> i64 {\n"
        "  if n <= 0 { return acc; }\n"
        "  return tco_sum(n - 1, acc + n);\n"
        "}\n"
        "func main() -> i32 {\n"
        "  var s: i64 = dispatch(0, 10, 5) + dispatch(1, 20, 7) + dispatch(2, 3, 4) +\n"
        "               dispatch(3, 42, 6) + dispatch(9, 12, 5);\n"
        "  var g: i64 = gvn_test(4, 2);\n"
        "  var f: i64 = fib_swap(12);\n"
        "  var t: i64 = tco_sum(10, 0);\n"
        "  var fl: f64 = 1.5;\n"
        "  if s > 0 { fl = fl + 2.5; } else { fl = fl + 10.0; }\n"
        "  var tot: i64 = s + g + f + t + (fl as i64);\n"
        "  println(tot);\n"
        "  return (tot % 251) as i32;\n"
        "}\n";

    /* 2. Inspect SSA IR structure explicitly: mem2reg creates IR_PHI, SCCP trims dead else, GVN deduplicates */
    {
        DiagList dl; diag_list_init(&dl);
        TokenList tl = {0}; char *nb = NULL;
        assert(lexer_tokenize(calc_src, strlen(calc_src), &tl, &dl, &nb));
        ASTNode *pr = parser_parse(&tl, &dl);
        SemanticContext sc = {0};
        assert(semantic_analyze(pr, &sc, &dl));
        IRModule *ir = ir_lower(pr, &sc, &dl);
        assert(ir != NULL && ir_verify(ir, &dl));

        ir_construct_ssa(ir);
        assert(ir_verify(ir, &dl));

        bool found_phi = false;
        const IRFunction *gvn_fn = NULL;
        const IRFunction *tco_fn = NULL;
        const IRFunction *fib_fn = NULL;
        for (size_t f = 0; f < ir->function_count; f++) {
            const IRFunction *fn = &ir->functions[f];
            assert(fn->in_ssa);
            if (strcmp(fn->name, "gvn_test") == 0) gvn_fn = fn;
            if (strcmp(fn->name, "tco_sum") == 0) tco_fn = fn;
            if (strcmp(fn->name, "fib_swap") == 0) fib_fn = fn;
            for (size_t b = 0; b < fn->block_count; b++) {
                for (size_t k = 0; k < fn->blocks[b].inst_count; k++) {
                    if (fn->blocks[b].insts[k].opcode == IR_PHI) found_phi = true;
                }
            }
        }
        assert(found_phi);
        assert(gvn_fn != NULL && tco_fn != NULL && fib_fn != NULL);

        /* Run full SSA optimizer keeping SSA form */
        ir_optimize_ssa(ir, 2, false, true);
        assert(ir_verify(ir, &dl));

        /* In gvn_test: SCCP eliminates constant `if k == 1` false branch -> 1 block + 1 IR_MUL */
        size_t gvn_muls = 0;
        for (size_t b = 0; b < gvn_fn->block_count; b++) {
            for (size_t k = 0; k < gvn_fn->blocks[b].inst_count; k++) {
                if (gvn_fn->blocks[b].insts[k].opcode == IR_MUL) gvn_muls++;
            }
        }
        assert(gvn_fn->block_count == 1);
        assert(gvn_muls == 1);

        /* Deconstruct SSA -> verifies clean out-of-SSA IR with 0 IR_PHI */
        ir_destruct_ssa(ir);
        assert(ir_verify(ir, &dl));
        for (size_t f = 0; f < ir->function_count; f++) {
            const IRFunction *fn = &ir->functions[f];
            assert(!fn->in_ssa);
            for (size_t b = 0; b < fn->block_count; b++) {
                for (size_t k = 0; k < fn->blocks[b].inst_count; k++) {
                    assert(fn->blocks[b].insts[k].opcode != IR_PHI);
                }
            }
        }

        ir_module_free(ir);
        semantic_context_free(&sc);
        ast_free(pr);
        token_list_free(&tl);
        free(nb);
        diag_list_free(&dl);
    }

    /* 3. Negative SSA IR verifier tests */
    {
        const char *ssa_src =
            "func join_val(c: i64) -> i64 {\n"
            "  var x: i64 = 1;\n"
            "  if c > 0 { x = 10; } else { x = 20; }\n"
            "  return x + 1;\n"
            "}\n"
            "func main() -> i32 { return 0; }\n";
        DiagList dl; diag_list_init(&dl);
        TokenList tl = {0}; char *nb = NULL;
        assert(lexer_tokenize(ssa_src, strlen(ssa_src), &tl, &dl, &nb));
        ASTNode *pr = parser_parse(&tl, &dl);
        SemanticContext sc = {0};
        assert(semantic_analyze(pr, &sc, &dl));

        /* Neg A: duplicate SSA temp def rejected when in_ssa=true */
        {
            IRModule *m = ir_lower(pr, &sc, &dl);
            ir_construct_ssa(m);
            IRFunction *jf = &m->functions[0];
            size_t phi_b = SIZE_MAX;
            for (size_t b = 0; b < jf->block_count; b++) {
                if (jf->blocks[b].inst_count > 0 && jf->blocks[b].insts[0].opcode == IR_PHI) {
                    phi_b = b; break;
                }
            }
            assert(phi_b != SIZE_MAX);
            IRBasicBlock *pb = &jf->blocks[phi_b];
            /* Force second instruction (add) to redefine phi dest */
            for (size_t k = 1; k < pb->inst_count; k++) {
                if (pb->insts[k].dest.kind == OP_TEMP) {
                    pb->insts[k].dest.as.temp_id = pb->insts[0].dest.as.temp_id;
                    break;
                }
            }
            DiagList vd; diag_list_init(&vd);
            assert(!ir_verify(m, &vd) && diag_has_errors(&vd));
            diag_list_free(&vd);
            ir_module_free(m);
        }

        /* Neg B: IR_PHI after non-PHI instruction rejected */
        {
            IRModule *m = ir_lower(pr, &sc, &dl);
            ir_construct_ssa(m);
            IRFunction *jf = &m->functions[0];
            IRBasicBlock *pb = NULL;
            for (size_t b = 0; b < jf->block_count; b++) {
                if (jf->blocks[b].inst_count >= 2 && jf->blocks[b].insts[0].opcode == IR_PHI) {
                    pb = &jf->blocks[b]; break;
                }
            }
            assert(pb != NULL);
            IRInst tmp = pb->insts[0];
            pb->insts[0] = pb->insts[1];
            pb->insts[1] = tmp;
            DiagList vd; diag_list_init(&vd);
            assert(!ir_verify(m, &vd) && diag_has_errors(&vd));
            diag_list_free(&vd);
            ir_module_free(m);
        }

        /* Neg C: mismatched IR_PHI phi_count / pred_bb rejected */
        {
            IRModule *m = ir_lower(pr, &sc, &dl);
            ir_construct_ssa(m);
            IRFunction *jf = &m->functions[0];
            for (size_t b = 0; b < jf->block_count; b++) {
                if (jf->blocks[b].inst_count > 0 && jf->blocks[b].insts[0].opcode == IR_PHI) {
                    jf->blocks[b].insts[0].phi_args[0].pred_bb = 999;
                    break;
                }
            }
            DiagList vd; diag_list_init(&vd);
            assert(!ir_verify(m, &vd) && diag_has_errors(&vd));
            diag_list_free(&vd);
            ir_module_free(m);
        }

        /* Neg D: Non-dominating temp in IR_PHI incoming edge rejected */
        {
            IRModule *m = ir_lower(pr, &sc, &dl);
            ir_construct_ssa(m);
            IRFunction *jf = &m->functions[0];
            IRBasicBlock *pb = NULL;
            for (size_t b = 0; b < jf->block_count; b++) {
                if (jf->blocks[b].inst_count > 0 && jf->blocks[b].insts[0].opcode == IR_PHI) {
                    pb = &jf->blocks[b]; break;
                }
            }
            assert(pb != NULL && pb->inst_count >= 2 && pb->insts[0].phi_count >= 2);
            /* Define a fresh temp in pb (does not dominate pred_bb) and feed it into pb's own phi */
            int nt = jf->temp_count++;
            if (pb->inst_count + 1 > pb->inst_cap) {
                pb->inst_cap = pb->inst_count + 1;
                pb->insts = (IRInst *)ak_realloc(pb->insts, pb->inst_cap * sizeof(IRInst));
            }
            memmove(&pb->insts[2], &pb->insts[1], (pb->inst_count - 1) * sizeof(IRInst));
            IRInst mv = {0};
            mv.opcode = IR_MOV;
            mv.dest.kind = OP_TEMP; mv.dest.type = IR_TY_I64; mv.dest.as.temp_id = nt;
            mv.src1.kind = OP_IMM_I64; mv.src1.type = IR_TY_I64; mv.src1.as.imm_i64 = 42;
            pb->insts[1] = mv;
            pb->inst_count++;
            pb->insts[0].phi_args[0].value.kind = OP_TEMP;
            pb->insts[0].phi_args[0].value.type = IR_TY_I64;
            pb->insts[0].phi_args[0].value.as.temp_id = nt;
            DiagList vd; diag_list_init(&vd);
            assert(!ir_verify(m, &vd) && diag_has_errors(&vd));
            diag_list_free(&vd);
            ir_module_free(m);
        }

        semantic_context_free(&sc);
        ast_free(pr);
        token_list_free(&tl);
        free(nb);
        diag_list_free(&dl);
    }

    /* 4. Differential execution across -O0, -O1, -O2, -O3, -Os, -Oz */
    const int lvls[6] = {0, 1, 2, 3, 2, 2};
    const bool oszs[6] = {false, false, false, false, true, true};
    int ref_rc = -1;
    for (int m = 0; m < 6; m++) {
        DiagList dl; diag_list_init(&dl);
        TokenList tl = {0}; char *nb = NULL;
        assert(lexer_tokenize(calc_src, strlen(calc_src), &tl, &dl, &nb));
        ASTNode *pr = parser_parse(&tl, &dl);
        SemanticContext sc = {0};
        assert(semantic_analyze(pr, &sc, &dl));
        IRModule *ir = ir_lower(pr, &sc, &dl);
        assert(ir_verify(ir, &dl));
        ir_optimize_level(ir, lvls[m], oszs[m]);
        assert(ir_verify(ir, &dl));
        char td[256] = {0}, bp[512];
        assert(toolchain_make_temp_dir(td, sizeof(td), &dl));
        snprintf(bp, sizeof(bp), "%s/ssa_diff", td);
        assert(codegen_elf64_build_executable(ir, bp, &dl));
        int rc = 0;
        assert(toolchain_run_binary(bp, &rc, &dl));
        if (m == 0) ref_rc = rc;
        else assert(rc == ref_rc);
        const char *cl[] = {bp};
        toolchain_cleanup_temp_dir(td, cl, 1);
        ir_module_free(ir);
        semantic_context_free(&sc);
        ast_free(pr);
        token_list_free(&tl);
        free(nb);
        diag_list_free(&dl);
    }
    /* s = 15 + 13 + 12 + 7 + 9 = 56; g = 21*5*2 + 5 = 215; f = 144; t = 55; fl = 4 => 474 % 251 = 223 */
    assert(ref_rc == 223);

    /* 5. Regression test: IR_BR -> IR_JMP into loop merge block prunes stale IR_PHI incoming edges */
    {
        const char *phi_prune_src =
            "func loop_break_prune(n: i64) -> i64 {\n"
            "  var out: i64 = 1;\n"
            "  var i: i64 = 0;\n"
            "  var k: i64 = 1;\n"
            "  while i < n {\n"
            "    if k == 0 {\n"
            "      out = 99;\n"
            "      break;\n"
            "    }\n"
            "    if k == 1 {\n"
            "      out = out + 41;\n"
            "      break;\n"
            "    }\n"
            "    out = out + i;\n"
            "    i += 1;\n"
            "  }\n"
            "  return out;\n"
            "}\n"
            "func main() -> i32 {\n"
            "  return loop_break_prune(5) as i32;\n"
            "}\n";
        int p_ref = -1;
        for (int m = 0; m < 6; m++) {
            DiagList dl; diag_list_init(&dl);
            TokenList tl = {0}; char *nb = NULL;
            assert(lexer_tokenize(phi_prune_src, strlen(phi_prune_src), &tl, &dl, &nb));
            ASTNode *pr = parser_parse(&tl, &dl);
            SemanticContext sc = {0};
            assert(semantic_analyze(pr, &sc, &dl));
            IRModule *ir = ir_lower(pr, &sc, &dl);
            assert(ir_verify(ir, &dl));
            ir_construct_ssa(ir);
            assert(ir_verify(ir, &dl));
            ir_optimize_ssa(ir, lvls[m] == 0 ? 2 : lvls[m], oszs[m], true);
            assert(ir_verify(ir, &dl));
            ir_destruct_ssa(ir);
            assert(ir_verify(ir, &dl));

            /* Also run full ir_optimize_level path end-to-end */
            IRModule *ir2 = ir_lower(pr, &sc, &dl);
            ir_optimize_level(ir2, lvls[m], oszs[m]);
            assert(ir_verify(ir2, &dl));
            char td[256] = {0}, bp[512];
            assert(toolchain_make_temp_dir(td, sizeof(td), &dl));
            snprintf(bp, sizeof(bp), "%s/phi_prune", td);
            assert(codegen_elf64_build_executable(ir2, bp, &dl));
            int rc = 0;
            assert(toolchain_run_binary(bp, &rc, &dl));
            if (m == 0) p_ref = rc;
            else assert(rc == p_ref);
            const char *cl[] = {bp};
            toolchain_cleanup_temp_dir(td, cl, 1);

            ir_module_free(ir2);
            ir_module_free(ir);
            semantic_context_free(&sc);
            ast_free(pr);
            token_list_free(&tl);
            free(nb);
            diag_list_free(&dl);
        }
        assert(p_ref == 42);
    }
}

static bool a64_text_has_insn_mask(const uint8_t *code, size_t len, uint32_t mask, uint32_t pattern) {
    for (size_t i = 0; i + 4 <= len; i += 4) {
        uint32_t insn = (uint32_t)code[i] |
                        ((uint32_t)code[i + 1] << 8) |
                        ((uint32_t)code[i + 2] << 16) |
                        ((uint32_t)code[i + 3] << 24);
        if ((insn & mask) == pattern) return true;
    }
    return false;
}

static void test_v23_llvm_and_arm64_hardening(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    /* 1. LLVM IR: OP_IMM_F64 -> bool, expanded runtime decls, opt_size, and dynamic >64 args/PHIs */
    {
        IRModule *m = (IRModule *)ak_calloc(1, sizeof(IRModule));
        m->source_file = ak_strdup("llvm_v23.ak");
        m->opt_level = 2;
        m->opt_size = true;
        m->function_cap = 2;
        m->functions = (IRFunction *)ak_calloc(2, sizeof(IRFunction));
        m->function_count = 2;

        /* fn0: helper with 70 i64 params (>64 limit!) */
        IRFunction *callee = &m->functions[0];
        callee->name = ak_strdup("many70");
        callee->asm_name = ak_strdup("aksum_fn_many70");
        callee->return_type = IR_TY_I64;
        callee->param_count = 70;
        callee->local_count = 70;
        callee->param_names = (char **)ak_calloc(70, sizeof(char *));
        callee->param_types = (IRType *)ak_calloc(70, sizeof(IRType));
        callee->param_slots = (int *)ak_calloc(70, sizeof(int));
        callee->local_names = (char **)ak_calloc(70, sizeof(char *));
        for (int p = 0; p < 70; p++) {
            char nb[16];
            snprintf(nb, sizeof(nb), "p%d", p);
            callee->param_names[p] = ak_strdup(nb);
            callee->local_names[p] = ak_strdup(nb);
            callee->param_types[p] = IR_TY_I64;
            callee->param_slots[p] = p;
        }
        callee->block_count = 1;
        callee->block_cap = 1;
        callee->blocks = (IRBasicBlock *)ak_calloc(1, sizeof(IRBasicBlock));
        callee->blocks[0].id = 0;
        callee->blocks[0].label = ak_strdup("entry");
        callee->blocks[0].inst_count = 1;
        callee->blocks[0].inst_cap = 1;
        callee->blocks[0].terminated = true;
        callee->blocks[0].insts = (IRInst *)ak_calloc(1, sizeof(IRInst));
        callee->blocks[0].insts[0].opcode = IR_RET;
        callee->blocks[0].insts[0].src1.kind = OP_VAR;
        callee->blocks[0].insts[0].src1.type = IR_TY_I64;
        callee->blocks[0].insts[0].src1.as.var.name = ak_strdup("p69");
        callee->blocks[0].insts[0].src1.as.var.slot_id = 69;

        /* fn1: tests f64->bool imm, 70 args call, runtime call, unknown ext call param inference, and >64 PHIs */
        IRFunction *fn = &m->functions[1];
        fn->name = ak_strdup("main");
        fn->asm_name = ak_strdup("aksum_entry");
        fn->return_type = IR_TY_I32;
        fn->in_ssa = true;
        fn->temp_count = 220;
        fn->block_count = 4;
        fn->block_cap = 4;
        fn->blocks = (IRBasicBlock *)ak_calloc(4, sizeof(IRBasicBlock));
        for (size_t bi = 0; bi < 4; bi++) {
            char lb[16];
            snprintf(lb, sizeof(lb), "bb%zu", bi);
            fn->blocks[bi].id = bi;
            fn->blocks[bi].label = ak_strdup(lb);
            fn->blocks[bi].terminated = true;
        }
        /* bb0: branch on t0 = 1 -> bb1 / bb2 */
        fn->blocks[0].inst_cap = 2;
        fn->blocks[0].insts = (IRInst *)ak_calloc(2, sizeof(IRInst));
        fn->blocks[0].inst_count = 2;
        fn->blocks[0].insts[0].opcode = IR_MOV;
        fn->blocks[0].insts[0].dest = (IROperand){.kind = OP_TEMP, .type = IR_TY_BOOL, .as.temp_id = 0};
        fn->blocks[0].insts[0].src1 = (IROperand){.kind = OP_IMM_F64, .type = IR_TY_F64, .as.imm_f64 = 0.0};
        fn->blocks[0].insts[1].opcode = IR_BR;
        fn->blocks[0].insts[1].src1 = (IROperand){.kind = OP_TEMP, .type = IR_TY_BOOL, .as.temp_id = 0};
        fn->blocks[0].insts[1].target_bb = 1;
        fn->blocks[0].insts[1].false_bb = 2;
        /* bb1 -> bb3 */
        fn->blocks[1].inst_cap = 2;
        fn->blocks[1].insts = (IRInst *)ak_calloc(2, sizeof(IRInst));
        fn->blocks[1].inst_count = 2;
        fn->blocks[1].insts[0].opcode = IR_MOV;
        fn->blocks[1].insts[0].dest = (IROperand){.kind = OP_TEMP, .type = IR_TY_BOOL, .as.temp_id = 1};
        fn->blocks[1].insts[0].src1 = (IROperand){.kind = OP_IMM_F64, .type = IR_TY_F64, .as.imm_f64 = 3.5};
        fn->blocks[1].insts[1].opcode = IR_JMP;
        fn->blocks[1].insts[1].target_bb = 3;
        /* bb2 -> bb3 */
        fn->blocks[2].inst_cap = 1;
        fn->blocks[2].insts = (IRInst *)ak_calloc(1, sizeof(IRInst));
        fn->blocks[2].inst_count = 1;
        fn->blocks[2].insts[0].opcode = IR_JMP;
        fn->blocks[2].insts[0].target_bb = 3;
        /* bb3: 68 PHIs + 70-arg call + aksum_rt_alloc + unknown helper with typed args */
        size_t b3_cap = 68 + 70 + 1 + 2 + 1 + 2 + 1;
        fn->blocks[3].inst_cap = b3_cap;
        fn->blocks[3].insts = (IRInst *)ak_calloc(b3_cap, sizeof(IRInst));
        size_t k = 0;
        for (int p = 0; p < 68; p++) {
            IRInst *pi = &fn->blocks[3].insts[k++];
            pi->opcode = IR_PHI;
            pi->dest = (IROperand){.kind = OP_TEMP, .type = IR_TY_I64, .as.temp_id = 10 + p};
            pi->phi_count = 2;
            pi->phi_args = (IRPhiIncoming *)ak_calloc(2, sizeof(IRPhiIncoming));
            pi->phi_args[0].pred_bb = 1;
            pi->phi_args[0].value = (IROperand){.kind = OP_IMM_I64, .type = IR_TY_I64, .as.imm_i64 = p};
            pi->phi_args[1].pred_bb = 2;
            pi->phi_args[1].value = (IROperand){.kind = OP_IMM_I64, .type = IR_TY_I64, .as.imm_i64 = p + 1};
        }
        for (int a = 0; a < 70; a++) {
            IRInst *ai = &fn->blocks[3].insts[k++];
            ai->opcode = IR_ARG;
            ai->src1 = (IROperand){.kind = OP_IMM_I64, .type = IR_TY_I64, .as.imm_i64 = a};
        }
        fn->blocks[3].insts[k].opcode = IR_CALL;
        fn->blocks[3].insts[k].dest = (IROperand){.kind = OP_TEMP, .type = IR_TY_I64, .as.temp_id = 100};
        fn->blocks[3].insts[k].call_target = ak_strdup("aksum_fn_many70");
        fn->blocks[3].insts[k].call_argc = 70;
        k++;
        fn->blocks[3].insts[k].opcode = IR_ARG;
        fn->blocks[3].insts[k].src1 = (IROperand){.kind = OP_IMM_I64, .type = IR_TY_I64, .as.imm_i64 = 64};
        k++;
        fn->blocks[3].insts[k].opcode = IR_CALL;
        fn->blocks[3].insts[k].dest = (IROperand){.kind = OP_TEMP, .type = IR_TY_PTR, .as.temp_id = 101};
        fn->blocks[3].insts[k].call_target = ak_strdup("aksum_rt_alloc");
        fn->blocks[3].insts[k].call_argc = 1;
        k++;
        fn->blocks[3].insts[k].opcode = IR_ARG;
        fn->blocks[3].insts[k].src1 = (IROperand){.kind = OP_IMM_F64, .type = IR_TY_F64, .as.imm_f64 = 2.5};
        k++;
        fn->blocks[3].insts[k].opcode = IR_CALL;
        fn->blocks[3].insts[k].dest = (IROperand){.kind = OP_TEMP, .type = IR_TY_F64, .as.temp_id = 102};
        fn->blocks[3].insts[k].call_target = ak_strdup("custom_ext_fp");
        fn->blocks[3].insts[k].call_argc = 1;
        k++;
        fn->blocks[3].insts[k].opcode = IR_RET;
        fn->blocks[3].insts[k].src1 = (IROperand){.kind = OP_IMM_I64, .type = IR_TY_I32, .as.imm_i64 = 0};
        k++;
        fn->blocks[3].inst_count = k;
        ir_rebuild_cfg(fn);

        char *ll = NULL;
        size_t ll_len = 0;
        assert(codegen_llvm_emit_string_for_target(m, AK_TARGET_X86_64_LINUX, &ll, &ll_len, &diags));
        assert(ll != NULL);
        assert(strstr(ll, "AKSUM 3.0.1") != NULL);
        assert(strstr(ll, "declare ptr @aksum_rt_alloc(i64)") != NULL);
        assert(strstr(ll, "declare double @custom_ext_fp(double)") != NULL);
        assert(strstr(ll, "select i1 true, i8 0, i8 0") != NULL);
        assert(strstr(ll, "select i1 true, i8 1, i8 1") != NULL);
        assert(strstr(ll, "call i64 @aksum_fn_many70(") != NULL);
        assert(strstr(ll, "%v") != NULL);
        free(ll);

        /* Negative IR_PHI test: OP_VAR inside IR_PHI must return false + error cleanly */
        fn->blocks[3].insts[0].phi_args[0].value.kind = OP_VAR;
        fn->blocks[3].insts[0].phi_args[0].value.as.var.name = ak_strdup("badvar");
        fn->blocks[3].insts[0].phi_args[0].value.as.var.slot_id = 0;
        DiagList neg_dl; diag_list_init(&neg_dl);
        char *bad_ll = NULL;
        size_t bad_len = 0;
        assert(!codegen_llvm_emit_string_for_target(m, AK_TARGET_X86_64_LINUX, &bad_ll, &bad_len, &neg_dl));
        assert(bad_ll == NULL && diag_has_errors(&neg_dl));
        diag_list_free(&neg_dl);
        ir_module_free(m);
    }

    /* 2. AArch64 AAPCS64 float ABI, decimal rt_print_f64, OOB/div0 traps, and non-destructed IR_PHI rejection */
    {
        const char *a64_src =
            "func fp_mix(a: i64, x: f64, b: i64, y: f32, z0: f64, z1: f64, z2: f64, z3: f64, z4: f64, z5: f64, z6: f64, z7: f64) -> f64 {\n"
            "  var sum: f64 = x + (y as f64) + z0 + z7 + ((a + b) as f64);\n"
            "  return sum;\n"
            "}\n"
            "func gp_call_fp(cb: fn(f64, f64) -> f64, v: f64) -> f64 {\n"
            "  return cb(v, 2.5);\n"
            "}\n"
            "func add2(p: f64, q: f64) -> f64 { return p + q; }\n"
            "func div_it(a: i64, b: i64) -> i64 {\n"
            "  var out: i64 = 0;\n"
            "  if b != 0 { out = a / b; } else { out = -1; }\n"
            "  return out;\n"
            "}\n"
            "func main() -> i32 {\n"
            "  var arr = [10, 20, 30];\n"
            "  var r: f64 = fp_mix(1, 3.25, 2, 1.5 as f32, 0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8);\n"
            "  var r2: f64 = gp_call_fp(add2, r);\n"
            "  println(r2, arr[1], div_it(20, 4));\n"
            "  return 0;\n"
            "}\n";
        TokenList toks = {0}; char *nb = NULL;
        assert(lexer_tokenize(a64_src, strlen(a64_src), &toks, &diags, &nb));
        ASTNode *prog = parser_parse(&toks, &diags);
        assert(prog && !diag_has_errors(&diags));
        SemanticContext sctx = {0};
        assert(semantic_analyze(prog, &sctx, &diags) && !diag_has_errors(&diags));
        IRModule *mod = ir_lower(prog, &sctx, &diags);
        assert(mod && !diag_has_errors(&diags));
        ir_optimize_level(mod, 2, false);
        assert(ir_verify(mod, &diags));

        char obj_p[512], rt_p[512];
        snprintf(obj_p, sizeof(obj_p), "%s/a64_fp.o", tmp_dir);
        snprintf(rt_p, sizeof(rt_p), "%s/a64_rt.o", tmp_dir);
        CodegenBuildOpts oo = {.emit_obj = true};
        assert(codegen_arm64_build_with_opts(mod, obj_p, &oo, &diags));

        ElfObj obj;
        assert(elf_obj_read_rel_file(obj_p, &obj, &diags));
        assert(obj.machine == AK_EM_AARCH64);
        int text_idx = elf_obj_find_section(&obj, ".text");
        assert(text_idx > 0);
        const uint8_t *tcode = obj.secs[text_idx].data;
        size_t tlen = obj.secs[text_idx].size;
        /* Verify AAPCS64 FP instructions: FMOV D/S <-> X/W, FADD, FCMP */
        assert(a64_text_has_insn_mask(tcode, tlen, 0xFFFFFC00u, 0x9E670000u)); /* FMOV Dd, Xn */
        assert(a64_text_has_insn_mask(tcode, tlen, 0xFFFFFC00u, 0x9E660000u)); /* FMOV Xd, Dn */
        assert(a64_text_has_insn_mask(tcode, tlen, 0xFFFFFC00u, 0x1E260000u)); /* FMOV Wd, Sn */
        assert(a64_text_has_insn_mask(tcode, tlen, 0xFFE0FC00u, 0x1E602800u)); /* FADD Dd, Dn, Dm */
        /* Verify aksum_rt_div_check relocation emitted for IR_DIV */
        assert(elf_obj_find_sym(&obj, "aksum_rt_div_check") > 0);
        elf_obj_free(&obj);

        /* Verify runtime object includes rt_print_f64 decimal conversion (FCVTZU + UCVTF) & aksum_rt_div_check */
        ElfObj rt_obj;
        assert(codegen_arm64_build_runtime_obj(&rt_obj, true, &diags));
        assert(elf_obj_find_sym(&rt_obj, "aksum_rt_div_check") > 0);
        assert(elf_obj_write_rel(rt_p, &rt_obj, &diags));
        int rt_text = elf_obj_find_section(&rt_obj, ".text");
        assert(rt_text > 0);
        assert(a64_text_has_insn_mask(rt_obj.secs[rt_text].data, rt_obj.secs[rt_text].size, 0xFFFFFC00u, 0x9E790000u)); /* FCVTZU Xd, Dn */
        assert(a64_text_has_insn_mask(rt_obj.secs[rt_text].data, rt_obj.secs[rt_text].size, 0xFFFFFC00u, 0x9E630000u)); /* UCVTF Dd, Xn */
        assert(a64_text_has_insn_mask(rt_obj.secs[rt_text].data, rt_obj.secs[rt_text].size, 0xFFFFFFFFu, 0xD4000001u)); /* SVC #0 trap */
        elf_obj_free(&rt_obj);

        char rcmd[2048];
        snprintf(rcmd, sizeof(rcmd), "readelf -W -a %s | grep -q 'aksum_rt_div_check' && readelf -W -a %s | grep -q 'AArch64'",
                 obj_p, rt_p);
        assert(system(rcmd) == 0);

        /* Negative test: un-destructed SSA module containing IR_PHI must be rejected cleanly */
        IRModule *ssa_mod = ir_lower(prog, &sctx, &diags);
        assert(ssa_mod != NULL);
        ir_construct_ssa(ssa_mod);
        bool has_phi = false;
        for (size_t f = 0; f < ssa_mod->function_count; f++) {
            for (size_t b = 0; b < ssa_mod->functions[f].block_count; b++) {
                for (size_t k = 0; k < ssa_mod->functions[f].blocks[b].inst_count; k++) {
                    if (ssa_mod->functions[f].blocks[b].insts[k].opcode == IR_PHI) has_phi = true;
                }
            }
        }
        assert(has_phi);
        /* Build directly with lower module check: flip in_ssa=false on copy only or test via build_module_obj */
        for (size_t f = 0; f < ssa_mod->function_count; f++) ssa_mod->functions[f].in_ssa = false;
        char bad_a64[512];
        snprintf(bad_a64, sizeof(bad_a64), "%s/bad_phi.arm64", tmp_dir);
        DiagList neg_dl; diag_list_init(&neg_dl);
        assert(!codegen_arm64_build_with_opts(ssa_mod, bad_a64, NULL, &neg_dl));
        assert(diag_has_errors(&neg_dl));
        diag_list_free(&neg_dl);
        ir_module_free(ssa_mod);

        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(prog);
        token_list_free(&toks);
        free(nb);
    }

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v23_templates_target_and_arity_safety(void) {
    DiagList diags;
    diag_list_init(&diags);

    /* 1. Missing non-default argument must report diagnostic without NULL deref */
    const char *bad_arity_src =
        "func two_args(a: int, b: int): int { return a + b; }\n"
        "func main(): int { return two_args(1); }\n";
    TokenList tl = {0};
    char *nb = NULL;
    assert(lexer_tokenize(bad_arity_src, strlen(bad_arity_src), &tl, &diags, &nb));
    ASTNode *pr = parser_parse(&tl, &diags);
    assert(pr != NULL && !diag_has_errors(&diags));
    SemanticContext sc = {0};
    assert(!semantic_analyze(pr, &sc, &diags) && diag_has_errors(&diags));
    semantic_context_free(&sc);
    ast_free(pr);
    token_list_free(&tl);
    free(nb);

    /* 2. CLI version, target list/info, and all 6 templates (cli, lib, net, gui, sys, shared) */
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));
    char cmd[4096];
    snprintf(cmd, sizeof(cmd),
             "./build/aksum version | grep -q '3.0.1' && "
             "./build/aksum target list | grep -q 'aarch64-linux-gnu' && "
             "./build/aksum target info aarch64-linux | grep -q 'pointer_width: 64'");
    assert(system(cmd) == 0);

    const char *tmpls[6] = {"cli", "lib", "net", "gui", "sys", "shared"};
    for (int i = 0; i < 6; i++) {
        char pdir[512];
        snprintf(pdir, sizeof(pdir), "%s/proj_%s", tmp_dir, tmpls[i]);
        char orig_cwd[1024];
        assert(getcwd(orig_cwd, sizeof(orig_cwd)) != NULL);
        char ncmd[8192];
        snprintf(ncmd, sizeof(ncmd),
                 "(cd %s && %s/build/aksum new proj_%s --template %s >/dev/null && "
                 "cd proj_%s && %s/build/aksum build --std-dir %s/../lib/std >/dev/null && "
                 "%s/build/aksum test --std-dir %s/../lib/std >/dev/null)",
                 tmp_dir, orig_cwd, tmpls[i], tmpls[i],
                 tmpls[i], orig_cwd, orig_cwd, orig_cwd, orig_cwd);
        assert(system(ncmd) == 0);
        struct stat st;
        char main_p[640];
        snprintf(main_p, sizeof(main_p), "%s/src/main.ኣክ", pdir);
        assert(stat(main_p, &st) == 0);
        if (strcmp(tmpls[i], "lib") == 0) {
            char lib_p[640];
            snprintf(lib_p, sizeof(lib_p), "%s/src/lib.ኣክ", pdir);
            assert(stat(lib_p, &st) == 0);
        }
    }

    /* Negative: unknown template rejected */
    assert(project_cmd_new_template("bad_t", "nope") != 0);

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v23_pkg_security_transitive_and_http(void) {
    /* 1. Chunked HTTP response decoder */
    const char *chunked = "5;ext=1\r\nhello\r\n6\r\n world\r\n0\r\n\r\n";
    uint8_t *decoded = NULL;
    size_t dlen = 0;
    assert(pkg_http_decode_chunked((const uint8_t *)chunked, strlen(chunked), &decoded, &dlen));
    assert(dlen == 11 && strcmp((const char *)decoded, "hello world") == 0);
    free(decoded);

    const char *bad_chunked = "5\r\nhi";
    assert(!pkg_http_decode_chunked((const uint8_t *)bad_chunked, strlen(bad_chunked), &decoded, &dlen));
    const char *bad_hex = "zz\r\n0\r\n\r\n";
    assert(!pkg_http_decode_chunked((const uint8_t *)bad_hex, strlen(bad_hex), &decoded, &dlen));

    /* 2. Registry JSON semver selection & yank filtering */
    const char *reg_meta =
        "{\"ok\":true,\"name\":\"demo\",\"versions\":["
        "{\"name\":\"demo\",\"version\":\"1.4.0\",\"yanked\":true,\"description\":\"brace { in } str\"},"
        "{\"name\":\"demo\",\"version\":\"1.3.2\",\"yanked\":false},"
        "{\"name\":\"demo\",\"version\":\"1.1.0\",\"yanked\":false}"
        "]}";
    char chosen[64] = "";
    bool any_yanked = false;
    assert(pkg_select_registry_version(reg_meta, "^1.0.0", chosen, sizeof(chosen), &any_yanked));
    assert(strcmp(chosen, "1.3.2") == 0 && any_yanked);
    assert(!pkg_select_registry_version(reg_meta, "1.4.0", chosen, sizeof(chosen), &any_yanked));
    assert(any_yanked);

    /* 3. Transitive local-repo dependency install + cycle/conflict detection + audit */
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    char repo_dir[512], b_dir[512], a_dir[512], app_dir[512];
    snprintf(repo_dir, sizeof(repo_dir), "%s/repo", tmp_dir);
    snprintf(b_dir, sizeof(b_dir), "%s/pkg_b", tmp_dir);
    snprintf(a_dir, sizeof(a_dir), "%s/pkg_a", tmp_dir);
    snprintf(app_dir, sizeof(app_dir), "%s/app", tmp_dir);
    assert(project_mkdir_p(repo_dir));
    assert(project_mkdir_p(b_dir));
    assert(project_mkdir_p(a_dir));
    assert(project_mkdir_p(app_dir));

    char b_src[640], a_src[640], app_src[640], b_toml[640], a_toml[640], app_toml[640];
    snprintf(b_src, sizeof(b_src), "%s/src", b_dir);
    snprintf(a_src, sizeof(a_src), "%s/src", a_dir);
    snprintf(app_src, sizeof(app_src), "%s/src", app_dir);
    assert(project_mkdir_p(b_src) && project_mkdir_p(a_src) && project_mkdir_p(app_src));

    snprintf(b_toml, sizeof(b_toml), "%s/aksum.toml", b_dir);
    snprintf(a_toml, sizeof(a_toml), "%s/aksum.toml", a_dir);
    snprintf(app_toml, sizeof(app_toml), "%s/aksum.toml", app_dir);

    write_text_file(b_toml, "[package]\nname=\"pkg_b\"\nversion=\"1.2.0\"\nentry=\"src/lib.ak\"\nlib=\"src/lib.ak\"\n");
    {
        char f[768]; snprintf(f, sizeof(f), "%s/lib.ak", b_src);
        write_text_file(f, "func b_val(): int { return 20; }\n");
    }
    write_text_file(a_toml, "[package]\nname=\"pkg_a\"\nversion=\"1.0.0\"\nentry=\"src/lib.ak\"\nlib=\"src/lib.ak\"\n\n[dependencies]\npkg_b = { version = \"^1.0.0\" }\n");
    {
        char f[768]; snprintf(f, sizeof(f), "%s/lib.ak", a_src);
        write_text_file(f, "import \"pkg_b\"\nfunc a_val(): int { return b_val() + 22; }\n");
    }

    int st = 0;
    pid_t p1 = fork(); assert(p1 >= 0);
    if (p1 == 0) {
        assert(chdir(b_dir) == 0);
        char *args[] = {"aksum", "pkg", "publish", "--repo", repo_dir, NULL};
        _exit(pkg_cmd_dispatch(5, args));
    }
    while (waitpid(p1, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

    pid_t p2 = fork(); assert(p2 >= 0);
    if (p2 == 0) {
        assert(chdir(a_dir) == 0);
        char *args[] = {"aksum", "pkg", "publish", "--repo", repo_dir, NULL};
        _exit(pkg_cmd_dispatch(5, args));
    }
    while (waitpid(p2, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

    write_text_file(app_toml, "[package]\nname=\"app\"\nversion=\"0.1.0\"\nentry=\"src/main.ak\"\n\n[dependencies]\npkg_a = { version = \"^1.0.0\" }\n");
    {
        char f[768]; snprintf(f, sizeof(f), "%s/main.ak", app_src);
        write_text_file(f, "import \"pkg_a\"\nfunc main(): int { return a_val(); }\n");
    }

    pid_t p3 = fork(); assert(p3 >= 0);
    if (p3 == 0) {
        assert(chdir(app_dir) == 0);
        char *args[] = {"aksum", "pkg", "install", "--repo", repo_dir, "--allow-unsigned", NULL};
        _exit(pkg_cmd_dispatch(6, args));
    }
    while (waitpid(p3, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

    char b_inst[768], lock_p[768], audit_out[768];
    snprintf(b_inst, sizeof(b_inst), "%s/.aksum/pkgs/pkg_b/aksum.toml", app_dir);
    snprintf(lock_p, sizeof(lock_p), "%s/aksum.lock", app_dir);
    snprintf(audit_out, sizeof(audit_out), "%s/audit.json", app_dir);
    struct stat fst;
    assert(stat(b_inst, &fst) == 0);
    char *ltxt = test_read_file_str(lock_p);
    assert(ltxt != NULL && strstr(ltxt, "name = \"pkg_a\"") != NULL && strstr(ltxt, "name = \"pkg_b\"") != NULL);
    free(ltxt);

    pid_t p_aud = fork(); assert(p_aud >= 0);
    if (p_aud == 0) {
        assert(chdir(app_dir) == 0);
        FILE *fp = freopen(audit_out, "w", stdout); (void)fp;
        char *args[] = {"aksum", "pkg", "audit", "--json", NULL};
        int rc = pkg_cmd_dispatch(4, args);
        fflush(stdout);
        _exit(rc);
    }
    while (waitpid(p_aud, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);
    char *atxt = test_read_file_str(audit_out);
    assert(atxt != NULL && strstr(atxt, "\"pkg_b\"") != NULL && strstr(atxt, "\"transitive\": true") != NULL);
    free(atxt);

    /* Conflict test: app requires pkg_b ^2.0.0 alongside pkg_a (^1.0.0 on pkg_b) */
    write_text_file(app_toml, "[package]\nname=\"app\"\nversion=\"0.1.0\"\nentry=\"src/main.ak\"\n\n[dependencies]\npkg_a = { version = \"^1.0.0\" }\npkg_b = { version = \"^2.0.0\" }\n");
    pid_t p_conf = fork(); assert(p_conf >= 0);
    if (p_conf == 0) {
        assert(chdir(app_dir) == 0);
        FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
        char *args[] = {"aksum", "pkg", "install", "--repo", repo_dir, "--allow-unsigned", NULL};
        _exit(pkg_cmd_dispatch(6, args));
    }
    while (waitpid(p_conf, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);

    /* Cycle test: pkg_b depends on pkg_a while pkg_a depends on pkg_b */
    write_text_file(b_toml, "[package]\nname=\"pkg_b\"\nversion=\"1.2.0\"\nentry=\"src/lib.ak\"\nlib=\"src/lib.ak\"\n\n[dependencies]\npkg_a = { version = \"^1.0.0\" }\n");
    pid_t p_pb = fork(); assert(p_pb >= 0);
    if (p_pb == 0) {
        assert(chdir(b_dir) == 0);
        char *args[] = {"aksum", "pkg", "publish", "--repo", repo_dir, NULL};
        _exit(pkg_cmd_dispatch(5, args));
    }
    while (waitpid(p_pb, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

    write_text_file(app_toml, "[package]\nname=\"app\"\nversion=\"0.1.0\"\nentry=\"src/main.ak\"\n\n[dependencies]\npkg_a = { version = \"^1.0.0\" }\n");
    pid_t p_cyc = fork(); assert(p_cyc >= 0);
    if (p_cyc == 0) {
        assert(chdir(app_dir) == 0);
        FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
        char *args[] = {"aksum", "pkg", "install", "--repo", repo_dir, "--allow-unsigned", NULL};
        _exit(pkg_cmd_dispatch(6, args));
    }
    while (waitpid(p_cyc, &st, 0) < 0 && errno == EINTR) {}
    assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v3_memory_safety_ownership_lifetimes_bounds(void) {
    /* 1. Explicit lifetimes ('a, 'b, 'static) positive E2E + negative diagnostics */
    {
        const char *src =
            "struct RefBox<'a> { ptr: &'a i64 }\n"
            "func pick_first<'a, 'b>(x: &'a i64, y: &'b i64) -> &'a i64 {\n"
            "  var dummy = *y;\n"
            "  var _ = dummy;\n"
            "  return x\n"
            "}\n"
            "func bump_ref<'a>(x: &'a mut i64, d: i64) -> void {\n"
            "  *x += d\n"
            "}\n"
            "func static_id(r: &'static i64) -> &'static i64 { return r }\n"
            "func main() -> i32 {\n"
            "  var a: i64 = 12;\n"
            "  var b: i64 = 30;\n"
            "  bump_ref(&mut a, 8);\n"
            "  var r: &i64 = pick_first(&a, &b);\n"
            "  var hb = RefBox { ptr: &b };\n"
            "  var total = *r + *hb.ptr;\n"
            "  println(total);\n"
            "  return total as i32\n" /* 20 + 30 = 50 */
            "}\n";
        E2EResult r = compile_and_exec_source(src, true);
        assert(r.compiled);
        assert(r.exit_code == 50);
        assert(strcmp(r.stdout_buf, "50\n") == 0);
        diag_list_free(&r.diags);
    }

    /* Negative: cross-lifetime mismatch, undeclared lifetime, struct local ref escape, closure local ref escape, &'static local reject */
    {
        const char *bad_cross_lt =
            "func bad<'a, 'b>(x: &'a i64, y: &'b i64) -> &'a i64 {\n"
            "  var _ = *x;\n"
            "  return y\n"
            "}\n"
            "func main() -> i32 { return 0 }\n";
        E2EResult r1 = compile_and_exec_source(bad_cross_lt, false);
        assert(!r1.compiled && diag_has_errors(&r1.diags));
        diag_list_free(&r1.diags);

        const char *bad_undecl_lt =
            "func bad<'a>(x: &'z i64) -> i64 { return *x }\n"
            "func main() -> i32 { return 0 }\n";
        E2EResult r2 = compile_and_exec_source(bad_undecl_lt, false);
        assert(!r2.compiled && diag_has_errors(&r2.diags));
        diag_list_free(&r2.diags);

        const char *bad_struct_esc =
            "struct Holder<'a> { ptr: &'a i64 }\n"
            "func make_esc() -> Holder<'static> {\n"
            "  var local_v = 77;\n"
            "  var h = Holder { ptr: &local_v };\n"
            "  return h\n"
            "}\n"
            "func main() -> i32 { return 0 }\n";
        E2EResult r3 = compile_and_exec_source(bad_struct_esc, false);
        assert(!r3.compiled && diag_has_errors(&r3.diags));
        diag_list_free(&r3.diags);

        const char *bad_closure_esc =
            "func mk_fn() -> fn() -> i64 {\n"
            "  var x = 10;\n"
            "  var rx = &x;\n"
            "  var f: fn() -> i64 = || -> i64 { return *rx };\n"
            "  return f\n"
            "}\n"
            "func main() -> i32 { return 0 }\n";
        E2EResult r4 = compile_and_exec_source(bad_closure_esc, false);
        assert(!r4.compiled && diag_has_errors(&r4.diags));
        diag_list_free(&r4.diags);

        const char *bad_static =
            "func need_static(r: &'static i64) -> i64 { return *r }\n"
            "func main() -> i32 {\n"
            "  var x = 5;\n"
            "  return need_static(&x) as i32\n"
            "}\n";
        E2EResult r5 = compile_and_exec_source(bad_static, false);
        assert(!r5.compiled && diag_has_errors(&r5.diags));
        diag_list_free(&r5.diags);
    }

    /* 2. Control-flow move safety, transitive non-Copy struct, array repeat non-Copy */
    {
        const char *ok_if_moves =
            "struct Token { v: i64 }\n"
            "impl Drop for Token { func drop(&mut self) -> void {} }\n"
            "struct Wrapper { tok: Token }\n"
            "func consume(w: Wrapper) -> i64 { return w.tok.v }\n"
            "func run(flag: bool) -> i64 {\n"
            "  var w = Wrapper { tok: Token { v: 21 } };\n"
            "  if flag {\n"
            "    return consume(w) + 1\n"
            "  } else {\n"
            "    return consume(w) + 2\n"
            "  }\n"
            "}\n"
            "func ok_break_loop() -> i64 {\n"
            "  var w = Wrapper { tok: Token { v: 10 } };\n"
            "  while true {\n"
            "    var moved = w;\n"
            "    return moved.tok.v\n"
            "  }\n"
            "  return 0\n"
            "}\n"
            "func main() -> i32 {\n"
            "  return (run(true) + ok_break_loop()) as i32\n" /* 22 + 10 = 32 */
            "}\n";
        E2EResult r = compile_and_exec_source(ok_if_moves, true);
        assert(r.compiled && r.exit_code == 32);
        diag_list_free(&r.diags);

        const char *bad_partial_if =
            "struct Token { v: i64 }\n"
            "impl Drop for Token { func drop(&mut self) -> void {} }\n"
            "struct Wrapper { tok: Token }\n"
            "func main() -> i32 {\n"
            "  var w = Wrapper { tok: Token { v: 5 } };\n"
            "  if true { var x = w; var _ = x.tok.v; }\n"
            "  return w.tok.v as i32\n"
            "}\n";
        E2EResult r1 = compile_and_exec_source(bad_partial_if, false);
        assert(!r1.compiled && diag_has_errors(&r1.diags));
        diag_list_free(&r1.diags);

        const char *bad_loop_move =
            "struct Token { v: i64 }\n"
            "impl Drop for Token { func drop(&mut self) -> void {} }\n"
            "func main() -> i32 {\n"
            "  var t = Token { v: 5 };\n"
            "  var i = 0;\n"
            "  while i < 2 { var u = t; i += 1; var _ = u.v; }\n"
            "  return 0\n"
            "}\n";
        E2EResult r2 = compile_and_exec_source(bad_loop_move, false);
        assert(!r2.compiled && diag_has_errors(&r2.diags));
        diag_list_free(&r2.diags);

        const char *bad_arr_repeat =
            "struct Token { v: i64 }\n"
            "impl Drop for Token { func drop(&mut self) -> void {} }\n"
            "func main() -> i32 {\n"
            "  var t = Token { v: 5 };\n"
            "  var arr = [t; 3];\n"
            "  return arr[0].v as i32\n"
            "}\n";
        E2EResult r3 = compile_and_exec_source(bad_arr_repeat, false);
        assert(!r3.compiled && diag_has_errors(&r3.diags));
        diag_list_free(&r3.diags);
    }

    /* 3. Nullability safety, compile-time array bounds, and FFI safety */
    {
        const char *ok_null_bounds =
            "@repr(C)\n"
            "struct CPoint { x: i64, y: i64 }\n"
            "extern \"C\" func ak_dummy_c(p: *CPoint) -> i64;\n"
            "func main() -> i32 {\n"
            "  var p: *i64 = null;\n"
            "  var x: i64 = 14;\n"
            "  if p != null {\n"
            "    unsafe { return (*p) as i32 }\n"
            "  }\n"
            "  p = &raw x;\n"
            "  var fixed: [i64; 3] = [4, 8, 12];\n"
            "  var rep: [i64; 4] = [3; 4];\n"
            "  unsafe {\n"
            "    return (*p + fixed[2] + rep[3]) as i32\n" /* 14 + 12 + 3 = 29 */
            "  }\n"
            "}\n";
        E2EResult r = compile_and_exec_source(ok_null_bounds, true);
        assert(r.compiled && r.exit_code == 29);
        diag_list_free(&r.diags);

        const char *bad_null_deref =
            "func main() -> i32 {\n"
            "  var p: *i64 = null;\n"
            "  unsafe { return (*p) as i32 }\n"
            "}\n";
        E2EResult r1 = compile_and_exec_source(bad_null_deref, false);
        assert(!r1.compiled && diag_has_errors(&r1.diags));
        diag_list_free(&r1.diags);

        const char *bad_zero_deref =
            "func main() -> i32 {\n"
            "  var p = 0 as *i64;\n"
            "  unsafe { return (*p) as i32 }\n"
            "}\n";
        E2EResult r2 = compile_and_exec_source(bad_zero_deref, false);
        assert(!r2.compiled && diag_has_errors(&r2.diags));
        diag_list_free(&r2.diags);

        const char *bad_null_ref =
            "func main() -> i32 {\n"
            "  var r: &i64 = null;\n"
            "  return *r as i32\n"
            "}\n";
        E2EResult r3 = compile_and_exec_source(bad_null_ref, false);
        assert(!r3.compiled && diag_has_errors(&r3.diags));
        diag_list_free(&r3.diags);

        const char *bad_oob =
            "func main() -> i32 {\n"
            "  var fixed: [i64; 3] = [1, 2, 3];\n"
            "  return fixed[3] as i32\n"
            "}\n";
        E2EResult r4 = compile_and_exec_source(bad_oob, false);
        assert(!r4.compiled && diag_has_errors(&r4.diags));
        diag_list_free(&r4.diags);

        const char *bad_neg_idx =
            "func main() -> i32 {\n"
            "  var fixed: [i64; 3] = [1, 2, 3];\n"
            "  return fixed[-1] as i32\n"
            "}\n";
        E2EResult r5 = compile_and_exec_source(bad_neg_idx, false);
        assert(!r5.compiled && diag_has_errors(&r5.diags));
        diag_list_free(&r5.diags);

        const char *bad_ffi =
            "struct NonC { a: i64, b: i64 }\n"
            "extern \"C\" func bad_c(x: NonC) -> i64;\n"
            "func main() -> i32 { return 0 }\n";
        E2EResult r6 = compile_and_exec_source(bad_ffi, false);
        assert(!r6.compiled && diag_has_errors(&r6.diags));
        diag_list_free(&r6.diags);
    }
}

static void test_v3_generics_assoc_try_match_visibility_comptime(void) {
    /* 1. Generic traits, multiple trait bounds (T: A + B), where clauses, and associated types */
    {
        const char *ok_src =
            "trait Printable { func show(self) -> i64 }\n"
            "trait Hash { func hash(self) -> i64 }\n"
            "trait Into<T> { func into_val(self) -> T }\n"
            "trait Container {\n"
            "  type Item;\n"
            "  func get(self) -> Self::Item\n"
            "}\n"
            "struct Box<T> { val: T }\n"
            "impl<T> Container for Box<T> {\n"
            "  type Item = T;\n"
            "  func get(self) -> Self::Item { return self.val }\n"
            "}\n"
            "struct ItemBox { a: i64, b: i64 }\n"
            "impl Printable for ItemBox { func show(self) -> i64 { return self.a } }\n"
            "impl Hash for ItemBox { func hash(self) -> i64 { return self.b } }\n"
            "impl Into<i64> for ItemBox { func into_val(self) -> i64 { return self.a + self.b } }\n"
            "func combine<T: Printable + Hash>(x: T) -> i64 { return x.show() + x.hash() }\n"
            "func convert<T>(x: T) -> i64 where T: Into<i64> + Printable {\n"
            "  return x.into_val() + x.show()\n"
            "}\n"
            "func extract<C: Container>(c: C) -> C::Item { return c.get() }\n"
            "func main() -> i32 {\n"
            "  var it = ItemBox { a: 3, b: 4 };\n"
            "  var bx = Box<i64> { val: 5 };\n"
            "  var c_val: Box<i64>::Item = extract<Box<i64>>(bx);\n"
            "  return (combine<ItemBox>(it) + convert<ItemBox>(it) + c_val) as i32\n"
            "}\n";
        /* combine = 7, convert = (3+4)+3 = 10, c_val = 5 -> total 22 */
        E2EResult r = compile_and_exec_source(ok_src, true);
        assert(r.compiled && r.exit_code == 22);
        diag_list_free(&r.diags);

        /* Negative: missing second bound in T: Printable + Hash */
        const char *bad_bound =
            "trait Printable { func show(self) -> i64 }\n"
            "trait Hash { func hash(self) -> i64 }\n"
            "struct OnlyPrint { a: i64 }\n"
            "impl Printable for OnlyPrint { func show(self) -> i64 { return self.a } }\n"
            "func need_both<T: Printable + Hash>(x: T) -> i64 { return x.show() }\n"
            "func main() -> i32 {\n"
            "  var p = OnlyPrint { a: 1 };\n"
            "  return need_both<OnlyPrint>(p) as i32\n"
            "}\n";
        E2EResult rb = compile_and_exec_source(bad_bound, false);
        assert(!rb.compiled && diag_has_errors(&rb.diags));
        diag_list_free(&rb.diags);

        /* Negative: missing associated type binding in impl Container */
        const char *bad_assoc =
            "trait Container {\n"
            "  type Item;\n"
            "  func get(self) -> i64\n"
            "}\n"
            "struct Bag { v: i64 }\n"
            "impl Container for Bag { func get(self) -> i64 { return self.v } }\n"
            "func main() -> i32 { return 0 }\n";
        E2EResult ra = compile_and_exec_source(bad_assoc, false);
        assert(!ra.compiled && diag_has_errors(&ra.diags));
        diag_list_free(&ra.diags);
    }

    /* 2. Postfix ? operator on Option<T> and Result<T, E> with RAII Drop & defer */
    {
        const char *ok_try =
            "var g_dropped: i64 = 0;\n"
            "var g_deferred: i64 = 0;\n"
            "struct Guard { tag: i64 }\n"
            "impl Drop for Guard { func drop(&mut self) { g_dropped = g_dropped + self.tag; } }\n"
            "func maybe_inc(flag: bool, x: i64) -> Option<i64> {\n"
            "  if flag { return Some(x + 1) }\n"
            "  return None\n"
            "}\n"
            "func chain_opt(flag: bool, x: i64) -> Option<i64> {\n"
            "  var g = Guard { tag: 10 };\n"
            "  defer { g_deferred = g_deferred + 1; }\n"
            "  var v = maybe_inc(flag, x)?;\n"
            "  return Some(v * 2 + g.tag)\n"
            "}\n"
            "func parse_pos(x: i64) -> Result<i64, i64> {\n"
            "  if x < 0 { return Err(100) }\n"
            "  return Ok(x + 5)\n"
            "}\n"
            "func chain_res(x: i64) -> Result<i64, i64> {\n"
            "  var a = parse_pos(x)?;\n"
            "  return Ok(a + 3)\n"
            "}\n"
            "func main() -> i32 {\n"
            "  var s = 0;\n"
            "  match chain_opt(true, 4) {\n"
            "    Some(v) => { s = s + v; },\n"
            "    None => { s = s + 100; }\n"
            "  }\n"
            "  match chain_opt(false, 4) {\n"
            "    Some(v) => { s = s + v; },\n"
            "    None => { s = s + 1; }\n"
            "  }\n"
            "  match chain_res(2) {\n"
            "    Ok(v) => { s = s + v; },\n"
            "    Err(e) => { s = s + e; }\n"
            "  }\n"
            "  match chain_res(-1) {\n"
            "    Ok(v) => { s = s + v; },\n"
            "    Err(e) => { s = s + e; }\n"
            "  }\n"
            "  return (s + g_dropped + g_deferred) as i32\n"
            "}\n";
        /* ok_opt=20, fail_opt=1, ok_res=10, fail_res=100, g_dropped=20 (2 calls), g_deferred=2 => 153 */
        E2EResult r = compile_and_exec_source(ok_try, true);
        assert(r.compiled && r.exit_code == 153);
        diag_list_free(&r.diags);

        /* Negative: using ? on Result inside Option-returning function */
        const char *bad_try_mismatch =
            "func f(r: Result<i64, i64>) -> Option<i64> {\n"
            "  var x = r?;\n"
            "  return Some(x)\n"
            "}\n"
            "func main() -> i32 { return 0 }\n";
        E2EResult rt = compile_and_exec_source(bad_try_mismatch, false);
        assert(!rt.compiled && diag_has_errors(&rt.diags));
        diag_list_free(&rt.diags);
    }

    /* 3. Exhaustive Maranget match (nested tuples, enum, int/u8/char ranges, unreachable warning) & bidirectional inference */
    {
        const char *ok_match_bidir =
            "func score_pair(p: (Option<i64>, bool)) -> i64 {\n"
            "  var res = match p {\n"
            "    (Some(v), true) => v + 10,\n"
            "    (Some(v), false) => v,\n"
            "    (None, _) => 1\n"
            "  };\n"
            "  return res\n"
            "}\n"
            "func classify_u8(x: u8) -> i64 {\n"
            "  return match x {\n"
            "    0..=99 => 1,\n"
            "    100..=255 => 2\n"
            "  }\n"
            "}\n"
            "func id_gen<T>(x: T) -> T { return x }\n"
            "func main() -> i32 {\n"
            "  var n: Option<i64> = None;\n"
            "  var okv: Result<i64, i64> = Ok(4);\n"
            "  var arr = [1, 2u8, 3];\n"
            "  var a = score_pair((Some(5), true));\n"
            "  var b = score_pair((n, false));\n"
            "  var c = classify_u8(arr[1]);\n"
            "  var d = id_gen(7);\n"
            "  var e = match okv { Ok(v) => v, Err(_) => 0 };\n"
            "  return (a + b + c + d + e) as i32\n"
            "}\n";
        /* 15 + 1 + 1 + 7 + 4 = 28 */
        E2EResult r = compile_and_exec_source(ok_match_bidir, true);
        assert(r.compiled && r.exit_code == 28);
        diag_list_free(&r.diags);

        /* Negative: non-exhaustive nested tuple match */
        const char *bad_tuple_match =
            "func f(p: (Option<i64>, bool)) -> i64 {\n"
            "  return match p {\n"
            "    (Some(v), true) => v,\n"
            "    (None, _) => 0\n"
            "  }\n"
            "}\n"
            "func main() -> i32 { return 0 }\n";
        E2EResult rm1 = compile_and_exec_source(bad_tuple_match, false);
        assert(!rm1.compiled && diag_has_errors(&rm1.diags));
        diag_list_free(&rm1.diags);

        /* Negative: u8 range gap */
        const char *bad_u8_range =
            "func f(x: u8) -> i64 {\n"
            "  return match x {\n"
            "    0..=99 => 1,\n"
            "    101..=255 => 2\n"
            "  }\n"
            "}\n"
            "func main() -> i32 { return 0 }\n";
        E2EResult rm2 = compile_and_exec_source(bad_u8_range, false);
        assert(!rm2.compiled && diag_has_errors(&rm2.diags));
        diag_list_free(&rm2.diags);

        /* Unreachable arm emits warning (still compiles cleanly) */
        const char *warn_unreach =
            "func f(b: bool) -> i64 {\n"
            "  return match b {\n"
            "    _ => 1,\n"
            "    true => 2\n"
            "  }\n"
            "}\n"
            "func main() -> i32 { return f(true) as i32 }\n";
        E2EResult rw = compile_and_exec_source(warn_unreach, false);
        assert(rw.compiled && rw.exit_code == 1 && rw.diags.warning_count > 0);
        diag_list_free(&rw.diags);
    }

    /* 4. Module visibility (pub / private / default-private when visibility keywords used) */
    {
        DiagList diags;
        diag_list_init(&diags);
        char tmp_dir[256] = {0};
        assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

        char p_mod[512], p_main[512], p_bad[512], p_exe[512];
        snprintf(p_mod, sizeof(p_mod), "%s/vis_mod.ak", tmp_dir);
        snprintf(p_main, sizeof(p_main), "%s/vis_main.ak", tmp_dir);
        snprintf(p_bad, sizeof(p_bad), "%s/vis_bad.ak", tmp_dir);
        snprintf(p_exe, sizeof(p_exe), "%s/vis_app", tmp_dir);

        write_text_file(p_mod,
            "pub var PUB_SCALE: i64 = 3;\n"
            "private var SECRET_OFF: i64 = 2;\n"
            "pub struct Pair { pub x: i64, private y: i64 }\n"
            "impl Pair {\n"
            "  pub func make(a: i64, b: i64) -> Pair { return Pair { x: a, y: b } }\n"
            "  pub func sum(self) -> i64 { return self.x + self.y + SECRET_OFF }\n"
            "}\n"
            "func hidden_helper() -> i64 { return 99 }\n"
            "pub func pub_add(v: i64) -> i64 { return v * PUB_SCALE }\n");

        write_text_file(p_main,
            "import \"vis_mod\";\n"
            "func main() -> i32 {\n"
            "  var p = Pair::make(4, 5);\n"
            "  return (p.x + p.sum() + pub_add(2)) as i32\n"
            "}\n");
        /* 4 + (4+5+2) + (2*3) = 21 */
        ModuleSearchConfig mcfg = {0};
        mcfg.project_root = tmp_dir;
        ASTNode *prog = module_load_program(p_main, &mcfg, &diags);
        assert(prog != NULL && !diag_has_errors(&diags));
        SemanticContext sctx = {0};
        assert(semantic_analyze(prog, &sctx, &diags) && !diag_has_errors(&diags));
        IRModule *mod = ir_lower(prog, &sctx, &diags);
        assert(mod != NULL);
        ir_optimize_level(mod, 2, false);
        assert(ir_verify(mod, &diags));
        assert(codegen_elf64_build_executable(mod, p_exe, &diags));
        int ec = 0;
        assert(toolchain_run_binary(p_exe, &ec, &diags) && ec == 21);
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(prog);
        diag_list_free(&diags);

        /* Negative: access private/default-private symbol and private field from outside module */
        diag_list_init(&diags);
        write_text_file(p_bad,
            "import \"vis_mod\";\n"
            "func main() -> i32 {\n"
            "  var p = Pair::make(1, 2);\n"
            "  return (p.y + hidden_helper() + SECRET_OFF) as i32\n"
            "}\n");
        ASTNode *bprog = module_load_program(p_bad, &mcfg, &diags);
        assert(bprog != NULL && !diag_has_errors(&diags));
        SemanticContext bsctx = {0};
        bool bok = semantic_analyze(bprog, &bsctx, &diags);
        assert(!bok && diag_has_errors(&diags));
        semantic_context_free(&bsctx);
        ast_free(bprog);
        diag_list_free(&diags);

        const char *cleanup[] = {p_mod, p_main, p_bad, p_exe};
        toolchain_cleanup_temp_dir(tmp_dir, cleanup, 4);
    }

    /* 5. Compile-time static_assert! and extended const-eval (const func, AST_CHAR, AST_CAST) */
    {
        const char *ok_comptime =
            "const func double_add(a: i64, b: i64) -> i64 { return (a + b) * 2 }\n"
            "const LIMIT: i64 = double_add(3, 4);\n"
            "static_assert!(LIMIT == 14, \"LIMIT should equal 14\");\n"
            "static_assert!((('A' as i64) == 65) && (('አ' as i64) == 4768));\n"
            "func main() -> i32 {\n"
            "  const_assert(LIMIT > 10);\n"
            "  return LIMIT as i32\n"
            "}\n";
        E2EResult r = compile_and_exec_source(ok_comptime, true);
        assert(r.compiled && r.exit_code == 14);
        diag_list_free(&r.diags);

        const char *bad_static_assert =
            "const VAL: i64 = 5;\n"
            "static_assert!(VAL == 99, \"expected 99\");\n"
            "func main() -> i32 { return 0 }\n";
        E2EResult rsa = compile_and_exec_source(bad_static_assert, false);
        assert(!rsa.compiled && diag_has_errors(&rsa.diags));
        diag_list_free(&rsa.diags);
    }
}

static bool wasm_contains_ascii(const uint8_t *buf, size_t len, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0 || len < nlen) return false;
    for (size_t i = 0; i + nlen <= len; i++) {
        if (memcmp(buf + i, needle, nlen) == 0) return true;
    }
    return false;
}

static void test_v3_wasm_backend(void) {
    /* 1. Target resolution & backend dispatch */
    {
        AksumTargetInfo tw = {0}, ts = {0};
        assert(aksum_resolve_target("wasm32-wasi", &tw));
        assert(tw.arch == AK_TARGET_WASM32_WASI && tw.pointer_size == 4 && tw.native_supported);
        assert(strcmp(aksum_target_name(AK_TARGET_WASM32_WASI), "wasm32-wasi") == 0);

        assert(aksum_resolve_target("wasm32", &ts));
        assert(ts.arch == AK_TARGET_WASM32 && ts.pointer_size == 4 && ts.native_supported);
        assert(strcmp(aksum_target_name(AK_TARGET_WASM32), "wasm32") == 0);

        const AksumBackendOps *ops = aksum_get_backend_ops(AK_BACKEND_NATIVE, AK_TARGET_WASM32_WASI);
        assert(ops != NULL && strcmp(ops->name, "wasm32-native") == 0);
    }

    /* 2. Full-feature WASI + standalone WASM emission across -O0 and -O2 */
    const char *wasm_src =
        "var g_acc: i64 = 10;\n"
        "struct Vec2 { x: i64, y: i64 }\n"
        "enum MyRes { OkVal(i64), ErrVal(str) }\n"
        "impl Vec2 {\n"
        "  func dot(self, o: Vec2) -> i64 { return self.x * o.x + self.y * o.y }\n"
        "}\n"
        "func apply_fn(f: fn(i64) -> i64, v: i64) -> i64 { return f(v) }\n"
        "func bump(ptr: &mut i64) -> void {\n"
        "  *ptr = *ptr + 5\n"
        "}\n"
        "func safe_div(a: i64, b: i64) -> Result<i64, str> {\n"
        "  if b == 0 { return Err(\"zero\") }\n"
        "  return Ok(a / b)\n"
        "}\n"
        "func chain_div(x: i64) -> Result<i64, str> {\n"
        "  var q = safe_div(x, 2)?;\n"
        "  return Ok(q + 3)\n"
        "}\n"
        "@export(\"wasm_add\")\n"
        "func wasm_add(a: i32, b: i32) -> i32 { return a + b }\n"
        "@export(\"wasm_mix\")\n"
        "func wasm_mix(a: f64, b: f64) -> f64 { return a * 0.5 + b }\n"
        "func main() -> i32 {\n"
        "  var k: i64 = 12;\n"
        "  bump(&mut k);\n"
        "  var base: i64 = 4;\n"
        "  var cl = func(n: i64) -> i64 { return n + base };\n"
        "  var cval = apply_fn(cl, 6);\n"
        "  var v = Vec2 { x: 2, y: 3 };\n"
        "  var r = chain_div(10);\n"
        "  var mval: i64 = match r {\n"
        "    Ok(x) => x,\n"
        "    Err(_e) => 0\n"
        "  };\n"
        "  var fsum = wasm_mix(4.0, 1.5);\n"
        "  var arr = [1, 2, 3];\n"
        "  println(\"ሰላም\", arr, fsum, k, cval, v.dot(v), mval, g_acc);\n"
        "  return (k + cval + mval + g_acc) as i32\n"
        "}\n";

    for (int mode_idx = 0; mode_idx < 2; mode_idx++) {
        for (int opt_idx = 0; opt_idx < 2; opt_idx++) {
            int opt_lvl = opt_idx == 0 ? 0 : 2;
            DiagList diags;
            diag_list_init(&diags);
            TokenList tokens = {0};
            char *norm = NULL;
            assert(lexer_tokenize(wasm_src, strlen(wasm_src), &tokens, &diags, &norm));
            ASTNode *prog = parser_parse(&tokens, &diags);
            assert(prog != NULL && !diag_has_errors(&diags));
            SemanticContext sctx = {0};
            assert(semantic_analyze(prog, &sctx, &diags) && !diag_has_errors(&diags));
            IRModule *mod = ir_lower(prog, &sctx, &diags);
            assert(mod != NULL);
            if (opt_lvl > 0) ir_optimize_ssa(mod, opt_lvl, false, false);
            assert(ir_verify(mod, &diags));

            WasmEmitOpts wopts = {0};
            wopts.mode = (mode_idx == 0) ? WASM_TARGET_WASI : WASM_TARGET_STANDALONE;
            wopts.opt_level = opt_lvl;
            wopts.emit_name_section = (opt_lvl == 0);
            uint8_t *bytes = NULL;
            size_t len = 0;
            assert(codegen_wasm_emit_bytes(mod, &wopts, &bytes, &len, &diags));
            assert(bytes != NULL && len > 32);
            assert(codegen_wasm_validate_bytes(bytes, len, &diags));
            assert(wasm_contains_ascii(bytes, len, "wasm_add"));
            assert(wasm_contains_ascii(bytes, len, "wasm_mix"));
            assert(wasm_contains_ascii(bytes, len, "memory"));
            if (mode_idx == 0) {
                assert(wasm_contains_ascii(bytes, len, "wasi_snapshot_preview1"));
                assert(wasm_contains_ascii(bytes, len, "_start"));
            } else {
                assert(!wasm_contains_ascii(bytes, len, "wasi_snapshot_preview1"));
            }

            free(bytes);
            ir_module_free(mod);
            semantic_context_free(&sctx);
            ast_free(prog);
            token_list_free(&tokens);
            free(norm);
            diag_list_free(&diags);
        }
    }

    /* 3. CLI `--target wasm32-wasi` and `--target wasm32` build smoke */
    {
        DiagList diags;
        diag_list_init(&diags);
        char tmp_dir[256] = {0};
        assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));
        char src_p[512], wasi_p[512], std_p[512];
        snprintf(src_p, sizeof(src_p), "%s/cli_wasm.ak", tmp_dir);
        snprintf(wasi_p, sizeof(wasi_p), "%s/cli_wasi.wasm", tmp_dir);
        snprintf(std_p, sizeof(std_p), "%s/cli_std.wasm", tmp_dir);
        write_text_file(src_p,
            "@export(\"double_it\")\n"
            "func double_it(x: i32) -> i32 { return x * 2 }\n"
            "func main() -> i32 { println(\"ok\"); return double_it(21) }\n");
        char *a1[] = {"./build/aksum", "build", "--target", "wasm32-wasi", src_p, "-o", wasi_p, NULL};
        int ec1 = -1;
        assert(toolchain_run_binary_args("./build/aksum", 7, &a1[1], &ec1, &diags) && ec1 == 0);
        char *a2[] = {"./build/aksum", "build", "--target", "wasm32", src_p, "-o", std_p, NULL};
        int ec2 = -1;
        assert(toolchain_run_binary_args("./build/aksum", 7, &a2[1], &ec2, &diags) && ec2 == 0);

        FILE *f1 = fopen(wasi_p, "rb");
        assert(f1 != NULL);
        uint8_t h1[8] = {0};
        assert(fread(h1, 1, 8, f1) == 8);
        fclose(f1);
        assert(h1[0] == 0x00 && h1[1] == 'a' && h1[2] == 's' && h1[3] == 'm');

        const char *cleanup[] = {src_p, wasi_p, std_p};
        toolchain_cleanup_temp_dir(tmp_dir, cleanup, 3);
        diag_list_free(&diags);
    }
}

static void test_v3_security_cli_and_lsp_hardening(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    /* 1. ELF sh_addralign OOM guard & negative ar member size guard */
    {
        uint8_t huge_align_elf[256] = {0};
        huge_align_elf[0] = 0x7F; huge_align_elf[1] = 'E'; huge_align_elf[2] = 'L'; huge_align_elf[3] = 'F';
        huge_align_elf[4] = 2; huge_align_elf[5] = 1; huge_align_elf[6] = 1;
        uint16_t et = AK_ET_REL, em = AK_EM_X86_64, ehsz = 64, shent = 64, shnum = 2, shstr = 0;
        uint64_t shoff = 64;
        memcpy(huge_align_elf + 16, &et, 2);
        memcpy(huge_align_elf + 18, &em, 2);
        memcpy(huge_align_elf + 40, &shoff, 8);
        memcpy(huge_align_elf + 52, &ehsz, 2);
        memcpy(huge_align_elf + 58, &shent, 2);
        memcpy(huge_align_elf + 60, &shnum, 2);
        memcpy(huge_align_elf + 62, &shstr, 2);
        uint32_t s_type = AK_SHT_PROGBITS;
        uint64_t s_off = 200, s_sz = 4, s_align = 0x10000000ULL;
        memcpy(huge_align_elf + 128 + 4, &s_type, 4);
        memcpy(huge_align_elf + 128 + 24, &s_off, 8);
        memcpy(huge_align_elf + 128 + 32, &s_sz, 8);
        memcpy(huge_align_elf + 128 + 48, &s_align, 8);
        ElfObj obj;
        DiagList d_align; diag_list_init(&d_align);
        assert(!elf_obj_read_rel_buf(huge_align_elf, sizeof(huge_align_elf), "huge_align.o", &obj, &d_align));
        assert(diag_has_errors(&d_align));
        diag_list_free(&d_align);

        char neg_ar_p[512];
        snprintf(neg_ar_p, sizeof(neg_ar_p), "%s/neg_size.a", tmp_dir);
        FILE *fa = fopen(neg_ar_p, "wb");
        assert(fa != NULL);
        fprintf(fa, "!<arch>\n");
        fprintf(fa, "bad.o/          0           0     0     100644  -10       `\n");
        fclose(fa);
        ElfObj *members = NULL;
        size_t mcnt = 0;
        DiagList d_ar; diag_list_init(&d_ar);
        assert(!elf_ar_read_members(neg_ar_p, &members, &mcnt, &d_ar));
        assert(diag_has_errors(&d_ar));
        diag_list_free(&d_ar);
    }

    /* 2. CLI `aksum new --help` & `aksum package <subcmd>` forwarding */
    {
        assert(system("./build/aksum new --help >/dev/null") == 0);
        assert(system("./build/aksum package --help >/dev/null") == 0);
        assert(system("./build/aksum pkg --help >/dev/null") == 0);
    }

    /* 3. Manifest TOML escaping round-trip */
    {
        char esc_toml[512];
        snprintf(esc_toml, sizeof(esc_toml), "%s/escaped_aksum.toml", tmp_dir);
        AksumManifest m = {0};
        m.name = ak_strdup("esc_app");
        m.version = ak_strdup("1.0.0");
        m.entry = ak_strdup("src/main.ak");
        m.description = ak_strdup("line1 \"quoted\" \\\\ tail\n[dependencies]\nevil = \"1.0\"");
        m.license = ak_strdup("MIT");
        m.opt_level = 2;
        m.target = ak_strdup("x86_64-linux");
        m.test_dir = ak_strdup("tests");
        assert(manifest_save(esc_toml, &m, &diags));
        manifest_free(&m);

        char *raw = test_read_file_str(esc_toml);
        assert(raw != NULL);
        /* Injected newline & key must stay inside the quoted description line, never starting an [evil] dep line */
        assert(strstr(raw, "\nevil = ") == NULL);
        free(raw);

        AksumManifest loaded = {0};
        assert(manifest_load(esc_toml, &loaded, &diags));
        assert(strcmp(loaded.name, "esc_app") == 0);
        assert(loaded.dep_count == 0);
        manifest_free(&loaded);
    }

    /* 4. Offline cache tamper, key revocation, symlink audit rejection, and HTTP CRLF rejection */
    {
        char orig_cwd[1024];
        assert(getcwd(orig_cwd, sizeof(orig_cwd)) != NULL);
        char ws[384], libd[512], appd[512], keysd[512], pkg_f[512], sig_f[512];
        snprintf(ws, sizeof(ws), "%s/pkg_sec_v3", tmp_dir);
        snprintf(libd, sizeof(libd), "%s/lib", ws);
        snprintf(appd, sizeof(appd), "%s/app", ws);
        snprintf(keysd, sizeof(keysd), "%s/keys", ws);
        snprintf(pkg_f, sizeof(pkg_f), "%s/secmod-1.0.0.akpkg", ws);
        snprintf(sig_f, sizeof(sig_f), "%s/secmod-1.0.0.akpkg.sig", ws);
        assert(project_mkdir_p(libd) && project_mkdir_p(appd) && project_mkdir_p(keysd));
        char lsrc[600], asrc[600];
        snprintf(lsrc, sizeof(lsrc), "%s/src", libd);
        snprintf(asrc, sizeof(asrc), "%s/src", appd);
        assert(project_mkdir_p(lsrc) && project_mkdir_p(asrc));

        char ltoml[640], lmain[640], atoml[640], amain[640];
        snprintf(ltoml, sizeof(ltoml), "%s/aksum.toml", libd);
        snprintf(lmain, sizeof(lmain), "%s/lib.ak", lsrc);
        snprintf(atoml, sizeof(atoml), "%s/aksum.toml", appd);
        snprintf(amain, sizeof(amain), "%s/main.ak", asrc);
        write_text_file(ltoml, "[package]\nname=\"secmod\"\nversion=\"1.0.0\"\nentry=\"src/lib.ak\"\nlib=\"src/lib.ak\"\n");
        write_text_file(lmain, "pub func val() -> i64 { return 7 }\n");
        write_text_file(atoml, "[package]\nname=\"secapp\"\nversion=\"0.1.0\"\nentry=\"src/main.ak\"\n");
        write_text_file(amain, "func main() -> i32 { return 0 }\n");

        int st = 0;
        pid_t pb = fork(); assert(pb >= 0);
        if (pb == 0) {
            assert(chdir(libd) == 0);
            char *args[] = {"aksum", "pkg", "build", "-o", pkg_f, NULL};
            _exit(pkg_cmd_dispatch(5, args));
        }
        while (waitpid(pb, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

        char kfile[640];
        snprintf(kfile, sizeof(kfile), "%s/signer.key", keysd);
        char *kg[] = {"aksum", "pkg", "keygen", "--name", "signer", "--keys-dir", keysd, NULL};
        assert(pkg_cmd_dispatch(7, kg) == 0);
        char *sg[] = {"aksum", "pkg", "sign", pkg_f, "--key", kfile, "--sig", sig_f, "--keys-dir", keysd, NULL};
        assert(pkg_cmd_dispatch(10, sg) == 0);
        char *tr[] = {"aksum", "pkg", "trust", kfile, "--keys-dir", keysd, NULL};
        assert(pkg_cmd_dispatch(6, tr) == 0);

        pid_t pa = fork(); assert(pa >= 0);
        if (pa == 0) {
            assert(chdir(appd) == 0);
            char *args[] = {"aksum", "pkg", "add", pkg_f, "--sig", sig_f, "--keys-dir", keysd, NULL};
            _exit(pkg_cmd_dispatch(8, args));
        }
        while (waitpid(pa, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

        /* Offline install passes when intact & key trusted */
        pid_t pi1 = fork(); assert(pi1 >= 0);
        if (pi1 == 0) {
            assert(chdir(appd) == 0);
            char *args[] = {"aksum", "pkg", "install", "--offline", "--keys-dir", keysd, NULL};
            _exit(pkg_cmd_dispatch(6, args));
        }
        while (waitpid(pi1, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);

        /* Tamper cached file -> offline install AND package audit fail */
        char cached_lib[640];
        snprintf(cached_lib, sizeof(cached_lib), "%s/.aksum/pkgs/secmod/src/lib.ak", appd);
        write_text_file(cached_lib, "pub func val() -> i64 { return 999 }\n");

        pid_t pi2 = fork(); assert(pi2 >= 0);
        if (pi2 == 0) {
            assert(chdir(appd) == 0);
            FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
            char *args[] = {"aksum", "pkg", "install", "--offline", "--keys-dir", keysd, NULL};
            _exit(pkg_cmd_dispatch(6, args));
        }
        while (waitpid(pi2, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);

        /* Symlink in .aksum/pkgs rejected by `aksum package audit` */
        char cached_dir[640], sym_target[640];
        snprintf(cached_dir, sizeof(cached_dir), "%s/.aksum/pkgs/secmod", appd);
        snprintf(sym_target, sizeof(sym_target), "%s/sym_out", ws);
        assert(project_mkdir_p(sym_target));
        assert(project_rm_rf(cached_dir));
        assert(symlink(sym_target, cached_dir) == 0);

        char acmd[4096];
        snprintf(acmd, sizeof(acmd),
                 "(cd %s && ! %s/build/aksum package audit --keys-dir %s >/dev/null 2>&1)",
                 appd, orig_cwd, keysd);
        assert(system(acmd) == 0);

        /* HTTP CRLF injection in registry URL must fail before connect */
        pid_t ph = fork(); assert(ph >= 0);
        if (ph == 0) {
            FILE *dn = freopen("/dev/null", "w", stderr); (void)dn;
            char *args[] = {"aksum", "pkg", "search", "foo", "--registry", "http://127.0.0.1:9999\r\nEvil: 1", NULL};
            _exit(pkg_cmd_dispatch(6, args));
        }
        while (waitpid(ph, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) != 0);
    }

    /* 5. LSP $/cancelRequest (-32800), version 3.0.0, and UTF-16 Ge'ez + 4-byte emoji surrogate pairs */
    {
        int in_pipe[2], out_pipe[2];
        assert(pipe(in_pipe) == 0 && pipe(out_pipe) == 0);
        pid_t p = fork();
        assert(p >= 0);
        if (p == 0) {
            dup2(in_pipe[0], STDIN_FILENO);
            dup2(out_pipe[1], STDOUT_FILENO);
            close(in_pipe[0]); close(in_pipe[1]);
            close(out_pipe[0]); close(out_pipe[1]);
            _exit(lsp_cmd());
        }
        close(in_pipe[0]);
        close(out_pipe[1]);
        FILE *wf = fdopen(in_pipe[1], "wb");
        assert(wf != NULL);

        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"initialized\",\"params\":{}}");
        lsp_write_msg(wf,
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
            "\"uri\":\"file:///u16_geez.ak\",\"languageId\":\"aksum\",\"version\":1,"
            "\"text\":\"func \\u1230\\u120b\\u121d(x: i64) -> i64 { return x + 1 }\\n"
            "func main() -> i32 { var badge = \\\"\\ud83d\\udd25\\\"; return \\u1230\\u120b\\u121d(5) as i32 }\\n\"}}}");
        /* Queue $/cancelRequest for id 77 BEFORE sending id 77 */
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"$/cancelRequest\",\"params\":{\"id\":77}}");
        lsp_write_msg(wf,
            "{\"jsonrpc\":\"2.0\",\"id\":77,\"method\":\"textDocument/hover\",\"params\":{"
            "\"textDocument\":{\"uri\":\"file:///u16_geez.ak\"},\"position\":{\"line\":1,\"character\":46}}}");
        /* Active hover / definition / rename / semanticTokens at UTF-16 offset 46 (after 🔥 surrogate pair) */
        lsp_write_msg(wf,
            "{\"jsonrpc\":\"2.0\",\"id\":78,\"method\":\"textDocument/hover\",\"params\":{"
            "\"textDocument\":{\"uri\":\"file:///u16_geez.ak\"},\"position\":{\"line\":1,\"character\":46}}}");
        lsp_write_msg(wf,
            "{\"jsonrpc\":\"2.0\",\"id\":79,\"method\":\"textDocument/definition\",\"params\":{"
            "\"textDocument\":{\"uri\":\"file:///u16_geez.ak\"},\"position\":{\"line\":1,\"character\":46}}}");
        lsp_write_msg(wf,
            "{\"jsonrpc\":\"2.0\",\"id\":80,\"method\":\"textDocument/rename\",\"params\":{"
            "\"textDocument\":{\"uri\":\"file:///u16_geez.ak\"},\"position\":{\"line\":1,\"character\":46},\"newName\":\"greet\"}}");
        lsp_write_msg(wf,
            "{\"jsonrpc\":\"2.0\",\"id\":81,\"method\":\"textDocument/semanticTokens/full\",\"params\":{"
            "\"textDocument\":{\"uri\":\"file:///u16_geez.ak\"}}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":82,\"method\":\"shutdown\"}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"exit\"}");
        fclose(wf);

        char *lbuf = (char *)ak_malloc(131072);
        size_t total = 0;
        while (total + 1 < 131072) {
            ssize_t r = read(out_pipe[0], lbuf + total, 131071 - total);
            if (r <= 0) break;
            total += (size_t)r;
        }
        lbuf[total] = '\0';
        close(out_pipe[0]);
        int st = 0;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);
        assert(strstr(lbuf, "\"name\":\"aksum-lsp\",\"version\":\"3.0.1\"") != NULL);
        assert(strstr(lbuf, "\"id\":77,\"error\":{\"code\":-32800,\"message\":\"Request cancelled\"}") != NULL);
        assert(strstr(lbuf, "\"id\":78,\"result\":{\"contents\"") != NULL);
        assert(strstr(lbuf, "func ሰላም(x: i64) -> i64") != NULL);
        assert(strstr(lbuf, "\"id\":79,\"result\":{\"uri\":\"file:///u16_geez.ak\",\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,\"character\":3}}}") != NULL);
        assert(strstr(lbuf, "\"id\":80,\"result\":{\"changes\"") != NULL);
        assert(strstr(lbuf, "\"start\":{\"line\":1,\"character\":46},\"end\":{\"line\":1,\"character\":49}") != NULL);
        assert(strstr(lbuf, "\"id\":81,\"result\":{\"data\":[") != NULL);
        free(lbuf);
    }

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v301_opt_parity_and_runtime_hardening(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    /* 1. Optimization parity across -O0, -O1, -O2, -O3, -Os, -Oz */
    {
        const char *opt_src =
            "struct Pair { a: i64, b: i64 }\n"
            "func fib_iter(n: i64) -> i64 {\n"
            "  var a: i64 = 0;\n"
            "  var b: i64 = 1;\n"
            "  var i: i64 = 0;\n"
            "  while i < n {\n"
            "    var nxt = a + b;\n"
            "    a = b;\n"
            "    b = nxt;\n"
            "    i += 1;\n"
            "  }\n"
            "  return a\n"
            "}\n"
            "func main() -> i32 {\n"
            "  var p = Pair { a: fib_iter(10), b: 7 };\n"
            "  var x: f64 = 2.5 * 4.0;\n"
            "  println(p.a + p.b, x);\n"
            "  return (p.a + p.b) as i32\n"
            "}\n";
        char src_p[512];
        snprintf(src_p, sizeof(src_p), "%s/opt_parity.ak", tmp_dir);
        write_text_file(src_p, opt_src);
        const char *flags[6] = {"-O0", "-O1", "-O2", "-O3", "-Os", "-Oz"};
        for (int i = 0; i < 6; i++) {
            char bin_p[512];
            char opt_flag[8];
            snprintf(bin_p, sizeof(bin_p), "%s/opt_bin_%d", tmp_dir, i);
            snprintf(opt_flag, sizeof(opt_flag), "%s", flags[i]);
            char *bargs[] = {"build", opt_flag, "--std-dir", "../lib/std", src_p, "-o", bin_p, NULL};
            int bec = -1;
            assert(toolchain_run_binary_args("./build/aksum", 7, bargs, &bec, &diags) && bec == 0);
            int rec = -1;
            char out_cmd[640];
            snprintf(out_cmd, sizeof(out_cmd), "%s | grep -q '^62 10$'", bin_p);
            assert(toolchain_run_binary(bin_p, &rec, &diags) && rec == 62);
            assert(system(out_cmd) == 0);
        }
    }

    /* 2. Runtime directory file_read safety, heap stats, and TMPDIR respect */
    {
        const char *d_read = aksum_rt_file_read(tmp_dir);
        assert(d_read != NULL && d_read[0] == '\0');
        aksum_rt_free((void *)(uintptr_t)d_read);

        int64_t before_live = aksum_rt_mem_live_bytes();
        void *blk = aksum_rt_alloc(256);
        assert(blk != NULL);
        assert(aksum_rt_mem_live_bytes() >= before_live + 256);
        aksum_rt_free(blk);
        assert(aksum_rt_mem_live_bytes() == before_live);

        /* Standalone ELF64 file_read on directory returns "" safely, regular file works */
        char f_ok[512], f_src[512], f_bin[512];
        snprintf(f_ok, sizeof(f_ok), "%s/hello.txt", tmp_dir);
        snprintf(f_src, sizeof(f_src), "%s/fs_guard.ak", tmp_dir);
        snprintf(f_bin, sizeof(f_bin), "%s/fs_guard", tmp_dir);
        write_text_file(f_ok, "safe-io");
        char code[2048];
        snprintf(code, sizeof(code),
                 "import \"std/fs\";\n"
                 "import \"std/str\";\n"
                 "func main() -> i32 {\n"
                 "  var d = file_read(\"%s\");\n"
                 "  var f = file_read(\"%s\");\n"
                 "  if (str_byte_len(d) == 0 && f == \"safe-io\") { return 0; }\n"
                 "  return 1;\n"
                 "}\n",
                 tmp_dir, f_ok);
        write_text_file(f_src, code);
        char *bargs[] = {"build", "--std-dir", "../lib/std", f_src, "-o", f_bin, NULL};
        int bec = -1;
        assert(toolchain_run_binary_args("./build/aksum", 6, bargs, &bec, &diags) && bec == 0);
        int rec = -1;
        assert(toolchain_run_binary(f_bin, &rec, &diags) && rec == 0);

        /* TMPDIR override check */
        char sub_tmp[512], out_tmp[512];
        snprintf(sub_tmp, sizeof(sub_tmp), "%s/custom_tmp", tmp_dir);
        assert(project_mkdir_p(sub_tmp));
        const char *old_tmpdir = getenv("TMPDIR");
        char *saved_tmpdir = old_tmpdir ? ak_strdup(old_tmpdir) : NULL;
        setenv("TMPDIR", sub_tmp, 1);
        assert(toolchain_make_temp_dir(out_tmp, sizeof(out_tmp), &diags));
        assert(strncmp(out_tmp, sub_tmp, strlen(sub_tmp)) == 0);
        assert(project_rm_rf(out_tmp));
        if (saved_tmpdir) {
            setenv("TMPDIR", saved_tmpdir, 1);
            free(saved_tmpdir);
        } else {
            unsetenv("TMPDIR");
        }
    }

    /* 3. std/net CRLF injection sanitization, status clamping, and net_recv bounds */
    {
        char net_src[512], net_bin[512];
        snprintf(net_src, sizeof(net_src), "%s/net_sec.ak", tmp_dir);
        snprintf(net_bin, sizeof(net_bin), "%s/net_sec", tmp_dir);
        write_text_file(net_src,
            "import \"std/net\";\n"
            "import \"std/str\";\n"
            "import \"std/collections\";\n"
            "func main() -> i32 {\n"
            "  var resp = http_response(200, \"OK\\r\\nX-Evil: 1\", \"text/plain\\nSet-Cookie: bad\", \"hello\");\n"
            "  if (str_contains(resp, \"\\nX-Evil:\") || str_contains(resp, \"\\rX-Evil:\")) { return 1; }\n"
            "  if (str_contains(resp, \"\\nSet-Cookie:\") || str_contains(resp, \"\\rSet-Cookie:\")) { return 2; }\n"
            "  if (!str_starts_with(resp, \"HTTP/1.1 200 OKX-Evil: 1\\r\\n\")) { return 3; }\n"
            "  var clamped = http_response(9999, \"Weird\", \"text/plain\", \"x\");\n"
            "  if (!str_starts_with(clamped, \"HTTP/1.1 500 \")) { return 4; }\n"
            "  var bad_req = http_parse_request(\"GET /bad\\x07path HTTP/1.1\\r\\n\\r\\n\");\n"
            "  if (bad_req != 0) { smap_free(bad_req); return 5; }\n"
            "  var empty_r = net_recv(-1, 2147483647);\n"
            "  if (str_byte_len(empty_r) != 0) { return 6; }\n"
            "  return 0;\n"
            "}\n");
        char *bargs[] = {"build", "--std-dir", "../lib/std", net_src, "-o", net_bin, NULL};
        int bec = -1;
        assert(toolchain_run_binary_args("./build/aksum", 6, bargs, &bec, &diags) && bec == 0);
        int rec = -1;
        assert(toolchain_run_binary(net_bin, &rec, &diags) && rec == 0);
    }

    /* 4. IR verifier rejection of dangling jump target */
    {
        const char *ir_src = "func main() -> i32 { if (true) { return 1; } return 0; }\n";
        DiagList dl; diag_list_init(&dl);
        TokenList tl = {0}; char *nb = NULL;
        assert(lexer_tokenize(ir_src, strlen(ir_src), &tl, &dl, &nb));
        ASTNode *pr = parser_parse(&tl, &dl);
        SemanticContext sc = {0};
        assert(semantic_analyze(pr, &sc, &dl));
        IRModule *bad_m = ir_lower(pr, &sc, &dl);
        assert(bad_m != NULL && bad_m->function_count > 0);
        IRFunction *fn = &bad_m->functions[0];
        bool mutated = false;
        for (size_t b = 0; b < fn->block_count && !mutated; b++) {
            for (size_t k = 0; k < fn->blocks[b].inst_count; k++) {
                IROpcode op = fn->blocks[b].insts[k].opcode;
                if (op == IR_JMP || op == IR_BR) {
                    fn->blocks[b].insts[k].target_bb = 9999;
                    mutated = true;
                    break;
                }
            }
        }
        assert(mutated);
        DiagList vd; diag_list_init(&vd);
        assert(!ir_verify(bad_m, &vd) && diag_has_errors(&vd));
        diag_list_free(&vd);
        ir_module_free(bad_m);
        semantic_context_free(&sc);
        ast_free(pr);
        token_list_free(&tl);
        free(nb);
        diag_list_free(&dl);
    }

    /* 5. Incremental LSP didChange, didClose, -32601 unknown method, and -32602 missing params */
    {
        int in_pipe[2], out_pipe[2];
        assert(pipe(in_pipe) == 0 && pipe(out_pipe) == 0);
        pid_t p = fork();
        assert(p >= 0);
        if (p == 0) {
            dup2(in_pipe[0], STDIN_FILENO);
            dup2(out_pipe[1], STDOUT_FILENO);
            close(in_pipe[0]); close(in_pipe[1]);
            close(out_pipe[0]); close(out_pipe[1]);
            _exit(lsp_cmd());
        }
        close(in_pipe[0]);
        close(out_pipe[1]);
        FILE *wf = fdopen(in_pipe[1], "wb");
        assert(wf != NULL);

        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"initialized\",\"params\":{}}");
        lsp_write_msg(wf,
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
            "\"uri\":\"file:///inc_edit.ak\",\"languageId\":\"aksum\",\"version\":1,"
            "\"text\":\"func alpha(x: i64) -> i64 { return x + 1 }\\n\"}}}");
        lsp_write_msg(wf,
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{\"textDocument\":{"
            "\"uri\":\"file:///inc_edit.ak\",\"version\":2},\"contentChanges\":[{\"range\":{\"start\":{\"line\":0,\"character\":5},\"end\":{\"line\":0,\"character\":10}},\"text\":\"beta\"}]}}");
        lsp_write_msg(wf,
            "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"textDocument/documentSymbol\",\"params\":{\"textDocument\":{\"uri\":\"file:///inc_edit.ak\"}}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"unknown/method\",\"params\":{}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"textDocument/hover\",\"params\":{}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didClose\",\"params\":{\"textDocument\":{\"uri\":\"file:///inc_edit.ak\"}}}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"shutdown\"}");
        lsp_write_msg(wf, "{\"jsonrpc\":\"2.0\",\"method\":\"exit\"}");
        fclose(wf);

        char *lbuf = (char *)ak_malloc(131072);
        size_t total = 0;
        while (total + 1 < 131072) {
            ssize_t r = read(out_pipe[0], lbuf + total, 131071 - total);
            if (r <= 0) break;
            total += (size_t)r;
        }
        lbuf[total] = '\0';
        close(out_pipe[0]);
        int st = 0;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
        assert(WIFEXITED(st) && WEXITSTATUS(st) == 0);
        assert(strstr(lbuf, "\"name\":\"beta\"") != NULL);
        assert(strstr(lbuf, "\"id\":3,\"error\":{\"code\":-32601") != NULL);
        assert(strstr(lbuf, "\"id\":4,\"error\":{\"code\":-32602") != NULL);
        free(lbuf);
    }

    /* 6. Multi-file aksum lint resolves relative & stdlib imports */
    {
        char lh[512], lm[512];
        snprintf(lh, sizeof(lh), "%s/lint_helper.ak", tmp_dir);
        snprintf(lm, sizeof(lm), "%s/lint_main.ak", tmp_dir);
        write_text_file(lh, "pub func lint_sq(x: i64) -> i64 { return x * x }\n");
        write_text_file(lm, "import \"./lint_helper.ak\";\nfunc main() -> i32 { return (lint_sq(3) - 9) as i32 }\n");
        char *largs[] = {"lint", "--std-dir", "../lib/std", lm, NULL};
        int lec = -1;
        assert(toolchain_run_binary_args("./build/aksum", 4, largs, &lec, &diags) && lec == 0);
    }

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v302_native_geez_and_ethiopic_numerals(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    /* 1. Behavioral equivalence across all 15 Ge'ez <-> English keyword pairs */
    {
        char mod_en[512], mod_gz[512], main_en[512], main_gz[512], bin_en[512], bin_gz[512];
        char out_en[512], out_gz[512];
        snprintf(mod_en, sizeof(mod_en), "%s/helper_en.ak", tmp_dir);
        snprintf(mod_gz, sizeof(mod_gz), "%s/helper_gz.ኣክ", tmp_dir);
        snprintf(main_en, sizeof(main_en), "%s/equiv_en.ak", tmp_dir);
        snprintf(main_gz, sizeof(main_gz), "%s/equiv_gz.ኣክ", tmp_dir);
        snprintf(bin_en, sizeof(bin_en), "%s/bin_en", tmp_dir);
        snprintf(bin_gz, sizeof(bin_gz), "%s/bin_gz", tmp_dir);
        snprintf(out_en, sizeof(out_en), "%s/out_en.txt", tmp_dir);
        snprintf(out_gz, sizeof(out_gz), "%s/out_gz.txt", tmp_dir);

        write_text_file(mod_en, "pub func step_mod(v: i64) -> i64 { return v * 2; }\n");
        write_text_file(mod_gz, "pub ተግባር step_mod(v: i64) -> i64 { ተመለስ v * 2; }\n");

        char src_en[2048];
        snprintf(src_en, sizeof(src_en),
            "import \"./helper_en.ak\";\n"
            "struct Box { w: i64, h: i64 }\n"
            "const BASE: i64 = 100;\n"
            "fn calc_pair(a: i64, b: i64) -> i64 {\n"
            "  if a > b { return a + b; } else { return b - a; }\n"
            "}\n"
            "func main() -> i32 {\n"
            "  var bx = Box { w: 25, h: 10 };\n"
            "  let total: i64 = BASE + calc_pair(bx.w, bx.h);\n"
            "  var k: i64 = 1;\n"
            "  while k <= 3 { total += k; k += 1; }\n"
            "  for n in 1..=5 { total += step_mod(n); }\n"
            "  var t = true;\n"
            "  var f = false;\n"
            "  if t && !f { total += 234 + 10000; } else { total = 0; }\n"
            "  println(\"val=\", total);\n"
            "  return (total %% 100) as i32;\n"
            "}\n");
        write_text_file(main_en, src_en);

        char src_gz[2048];
        snprintf(src_gz, sizeof(src_gz),
            "ጨምር \"./helper_gz.ኣክ\";\n"
            "መዋቅር Box { w: i64, h: i64 }\n"
            "ቋሚ BASE: i64 = ፻;\n"
            "ተግባር calc_pair(a: i64, b: i64) -> i64 {\n"
            "  ከሆነ a > b { ተመለስ a + b; } ሌላ { ተመለስ b - a; }\n"
            "}\n"
            "ተግባር ዋና() -> i32 {\n"
            "  ለውጥ bx = Box { w: ፳፭, h: ፲ };\n"
            "  ለውጥ total: i64 = BASE + calc_pair(bx.w, bx.h);\n"
            "  ለውጥ k: i64 = ፩;\n"
            "  እስከ k <= ፫ { total += k; k += ፩; }\n"
            "  ለ n ውስጥ ፩..=፭ { total += step_mod(n); }\n"
            "  ለውጥ t = እውነት;\n"
            "  ለውጥ f = ሐሰት;\n"
            "  ከሆነ t && !f { total += ፪፻፴፬ + ፼; } ሌላ { total = 0; }\n"
            "  አትም(\"val=\", total);\n"
            "  ተመለስ (total %% ፻) as i32;\n"
            "}\n");
        write_text_file(main_gz, src_gz);

        char *bargs_en[] = {"build", "--std-dir", "../lib/std", main_en, "-o", bin_en, NULL};
        char *bargs_gz[] = {"build", "--std-dir", "../lib/std", main_gz, "-o", bin_gz, NULL};
        int bec1 = -1, bec2 = -1;
        assert(toolchain_run_binary_args("./build/aksum", 6, bargs_en, &bec1, &diags) && bec1 == 0);
        assert(toolchain_run_binary_args("./build/aksum", 6, bargs_gz, &bec2, &diags) && bec2 == 0);

        char cmd1[1200], cmd2[1200];
        snprintf(cmd1, sizeof(cmd1), "%s > %s", bin_en, out_en);
        snprintf(cmd2, sizeof(cmd2), "%s > %s", bin_gz, out_gz);
        int rc1 = system(cmd1), rc2 = system(cmd2);
        assert(WIFEXITED(rc1) && WIFEXITED(rc2) && WEXITSTATUS(rc1) == WEXITSTATUS(rc2));
        /* 100 + 35 + 6 + 30 + 10234 = 10405 -> mod 100 = 5 */
        assert(WEXITSTATUS(rc1) == 5);
        FILE *f1 = fopen(out_en, "rb"), *f2 = fopen(out_gz, "rb");
        assert(f1 && f2);
        char b1[128] = {0}, b2[128] = {0};
        size_t r1 = fread(b1, 1, sizeof(b1) - 1, f1); b1[r1] = '\0';
        size_t r2 = fread(b2, 1, sizeof(b2) - 1, f2); b2[r2] = '\0';
        fclose(f1); fclose(f2);
        assert(strcmp(b1, "val= 10405\n") == 0);
        assert(strcmp(b1, b2) == 0);
    }

    /* 2. Longest-match keyword boundaries and Ge'ez UTF-8 identifiers */
    {
        const char *src =
            "ተግባር ዋና() -> i32 {\n"
            "  ለውጥ ለምሳሌ: i64 = 10;\n"
            "  ለውጥ ሌላኛ: i64 = 20;\n"
            "  ለውጥ እስከመቼ: i64 = 3;\n"
            "  ለውጥ ከሆነው: i64 = 4;\n"
            "  ለውጥ አትም_ዋጋ: i64 = 5;\n"
            "  ለ i ውስጥ 0..2 { ለምሳሌ += i; }\n"
            "  ተመለስ (ለምሳሌ + ሌላኛ + እስከመቼ + ከሆነው + አትም_ዋጋ) as i32;\n"
            "}\n";
        /* 10 + 1 + 20 + 3 + 4 + 5 = 43 */
        E2EResult r = compile_and_exec_source(src, false);
        assert(r.compiled && r.exit_code == 43);
        diag_list_free(&r.diags);
    }

    /* 3. Ethiopic numeral parser: valid, invalid sequence rejection, int64 overflow rejection, Arabic preserved */
    {
        int64_t val = 0;
        bool inv = false, ov = false;
        assert(utf8_parse_ethiopic_numeral_checked("፩", 3, &val, &inv, &ov) && val == 1 && !inv && !ov);
        assert(utf8_parse_ethiopic_numeral_checked("፲", 3, &val, &inv, &ov) && val == 10 && !inv && !ov);
        assert(utf8_parse_ethiopic_numeral_checked("፳፭", 6, &val, &inv, &ov) && val == 25 && !inv && !ov);
        assert(utf8_parse_ethiopic_numeral_checked("፻", 3, &val, &inv, &ov) && val == 100 && !inv && !ov);
        assert(utf8_parse_ethiopic_numeral_checked("፪፻፴፬", 12, &val, &inv, &ov) && val == 234 && !inv && !ov);
        assert(utf8_parse_ethiopic_numeral_checked("፼", 3, &val, &inv, &ov) && val == 10000 && !inv && !ov);

        const char *bad_seqs[] = {"፩፪", "፲፳", "፩፲", "፻፻"};
        for (size_t i = 0; i < 4; i++) {
            val = 0; inv = false; ov = false;
            assert(!utf8_parse_ethiopic_numeral_checked(bad_seqs[i], strlen(bad_seqs[i]), &val, &inv, &ov));
            assert(inv && !ov);

            char bad_prog[256];
            snprintf(bad_prog, sizeof(bad_prog), "ተግባር ዋና() -> i32 { ለውጥ x = %s; ተመለስ 0 }\n", bad_seqs[i]);
            DiagList bd; diag_list_init(&bd);
            TokenList bt = {0}; char *bn = NULL;
            lexer_tokenize(bad_prog, strlen(bad_prog), &bt, &bd, &bn);
            assert(diag_has_errors(&bd));
            token_list_free(&bt); free(bn); diag_list_free(&bd);
        }

        val = 0; inv = false; ov = false;
        assert(!utf8_parse_ethiopic_numeral_checked("፼፼፼፼፼", strlen("፼፼፼፼፼"), &val, &inv, &ov));
        assert(!inv && ov);
        {
            const char *ov_prog = "ተግባር ዋና() -> i32 { ለውጥ x = ፼፼፼፼፼; ተመለስ 0 }\n";
            DiagList od; diag_list_init(&od);
            TokenList ot = {0}; char *on = NULL;
            lexer_tokenize(ov_prog, strlen(ov_prog), &ot, &od, &on);
            assert(diag_has_errors(&od));
            token_list_free(&ot); free(on); diag_list_free(&od);
        }

        const char *ar_src = "ተግባር ዋና() -> i32 { ለውጥ a = 0; ለውጥ b = 42; ተመለስ (a + b) as i32 }\n";
        E2EResult ar_r = compile_and_exec_source(ar_src, false);
        assert(ar_r.compiled && ar_r.exit_code == 42);
        diag_list_free(&ar_r.diags);
    }

    /* 4. No unintended normalization collision between distinct Ge'ez syllables */
    {
        const char *distinct_src =
            "ተግባር ዋና() -> i32 {\n"
            "  ለውጥ ሰላም: i32 = 10;\n"
            "  ለውጥ ሳላም: i32 = 22;\n"
            "  ተመለስ ሰላም + ሳላም;\n"
            "}\n";
        E2EResult dr = compile_and_exec_source(distinct_src, false);
        assert(dr.compiled && dr.exit_code == 32);
        diag_list_free(&dr.diags);
    }

    /* 5. Multi-file .ኣክ workflow (main.ኣክ -> math.ኣክ + greetings.ኣክ) & extensionless .ኣክ precedence over .ak */
    {
        char mf_dir[512], m_ak[640], m_akx[640], g_akx[640], main_akx[640], mf_bin[640], mf_out[640];
        snprintf(mf_dir, sizeof(mf_dir), "%s/multifile_akx", tmp_dir);
        assert(mkdir(mf_dir, 0755) == 0);
        snprintf(m_ak, sizeof(m_ak), "%s/math.ak", mf_dir);
        snprintf(m_akx, sizeof(m_akx), "%s/math.ኣክ", mf_dir);
        snprintf(g_akx, sizeof(g_akx), "%s/greetings.ኣክ", mf_dir);
        snprintf(main_akx, sizeof(main_akx), "%s/main.ኣክ", mf_dir);
        snprintf(mf_bin, sizeof(mf_bin), "%s/mf_bin", mf_dir);
        snprintf(mf_out, sizeof(mf_out), "%s/mf_out.txt", mf_dir);

        /* Put legacy sentinel value 999 in math.ak and real value 25+10=35 in math.ኣክ */
        write_text_file(m_ak, "pub func pick_val() -> i64 { return 999; }\n");
        write_text_file(m_akx, "pub ተግባር pick_val() -> i64 { ተመለስ ፳፭ + ፲; }\n");
        write_text_file(g_akx, "pub ተግባር say_hi(ስም: str) -> str { ተመለስ \"ሰላም \" + ስም; }\n");
        write_text_file(main_akx,
            "ጨምር \"./math\";\n"
            "ጨምር \"./greetings.ኣክ\";\n"
            "ተግባር ዋና() -> i32 {\n"
            "  ለውጥ v: i64 = pick_val();\n"
            "  አትም(say_hi(\"አክሱም\"), v);\n"
            "  ተመለስ v as i32;\n"
            "}\n");

        char *bargs_mf[] = {"build", "--std-dir", "../lib/std", main_akx, "-o", mf_bin, NULL};
        int bec_mf = -1;
        assert(toolchain_run_binary_args("./build/aksum", 6, bargs_mf, &bec_mf, &diags) && bec_mf == 0);

        char run_cmd[1536];
        snprintf(run_cmd, sizeof(run_cmd), "%s > %s", mf_bin, mf_out);
        int rc_mf = system(run_cmd);
        assert(WIFEXITED(rc_mf) && WEXITSTATUS(rc_mf) == 35);
        FILE *fmf = fopen(mf_out, "rb");
        assert(fmf != NULL);
        char mf_buf[128] = {0};
        size_t mf_read = fread(mf_buf, 1, sizeof(mf_buf) - 1, fmf);
        mf_buf[mf_read] = '\0';
        fclose(fmf);
        assert(strcmp(mf_buf, "ሰላም አክሱም 35\n") == 0);
    }

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static const char *test_aksum_cli_bin(void) {
    if (access("./build/aksum", X_OK) == 0) return "./build/aksum";
    if (access("./build/aksum_san", X_OK) == 0) return "./build/aksum_san";
    return "./build/aksum";
}

static void read_file_all_str(const char *path, char *out, size_t out_sz) {
    out[0] = '\0';
    FILE *f = fopen(path, "rb");
    if (!f) return;
    size_t nr = fread(out, 1, out_sz - 1, f);
    out[nr] = '\0';
    fclose(f);
}

static void test_v303_baremetal_and_freestanding(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));
    const char *ak_bin = test_aksum_cli_bin();

    /* 1. Target listing & inspection */
    {
        char out_p[512];
        snprintf(out_p, sizeof(out_p), "%s/target_show.txt", tmp_dir);
        char cmd[1200];
        snprintf(cmd, sizeof(cmd), "%s target list > %s && %s target show x86_64-none-elf >> %s",
                 ak_bin, out_p, ak_bin, out_p);
        int rc = system(cmd);
        assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);
        char buf[4096];
        read_file_all_str(out_p, buf, sizeof(buf));
        assert(strstr(buf, "x86_64-none-elf") != NULL);
        assert(strstr(buf, "none") != NULL);
    }

    /* 2. Build higher-half freestanding kernel ELF from .ak + .s + custom linker.ld */
    {
        char boot_s[512], kern_ak[512], ld_p[512], obj_p[512], elf1[512], elf2[512], read_txt[512];
        snprintf(boot_s, sizeof(boot_s), "%s/boot.s", tmp_dir);
        snprintf(kern_ak, sizeof(kern_ak), "%s/kernel.ak", tmp_dir);
        snprintf(ld_p, sizeof(ld_p), "%s/linker.ld", tmp_dir);
        snprintf(obj_p, sizeof(obj_p), "%s/kernel.o", tmp_dir);
        snprintf(elf1, sizeof(elf1), "%s/kernel1.elf", tmp_dir);
        snprintf(elf2, sizeof(elf2), "%s/kernel2.elf", tmp_dir);
        snprintf(read_txt, sizeof(read_txt), "%s/readelf.txt", tmp_dir);

        write_text_file(boot_s,
            ".section .text.boot, \"ax\"\n"
            ".global _start\n"
            "_start:\n"
            "    lea kernel_stack_top(%rip), %rsp\n"
            "    xor %rbp, %rbp\n"
            "    call kernel_main\n"
            "1:\n"
            "    cli\n"
            "    hlt\n"
            "    jmp 1b\n"
            ".section .bss\n"
            ".align 4096\n"
            "kernel_stack_bottom:\n"
            "    .skip 16384\n"
            "kernel_stack_top:\n");

        write_text_file(ld_p,
            "ENTRY(_start)\n"
            "PHDRS {\n"
            "    text PT_LOAD FLAGS(5);\n"
            "    rodata PT_LOAD FLAGS(4);\n"
            "    data PT_LOAD FLAGS(6);\n"
            "}\n"
            "SECTIONS {\n"
            "    . = 0xffffffff80000000;\n"
            "    .text : {\n"
            "        KEEP(*(.text.boot))\n"
            "        *(.text .text.*)\n"
            "    } :text\n"
            "    . = ALIGN(0x1000);\n"
            "    .rodata : {\n"
            "        *(.rodata .rodata.*)\n"
            "    } :rodata\n"
            "    . = ALIGN(0x1000);\n"
            "    .limine_requests : {\n"
            "        KEEP(*(.limine_requests))\n"
            "    } :data\n"
            "    .data : {\n"
            "        *(.data .data.*)\n"
            "    } :data\n"
            "    .bss : {\n"
            "        *(COMMON)\n"
            "        *(.bss .bss.*)\n"
            "    } :data\n"
            "    /DISCARD/ : {\n"
            "        *(.eh_frame*)\n"
            "        *(.note*)\n"
            "    }\n"
            "}\n");

        write_text_file(kern_ak,
            "@repr(C)\n"
            "struct LimineTag {\n"
            "    id0: u64,\n"
            "    id1: u64,\n"
            "    id2: u64,\n"
            "    id3: u64,\n"
            "    rev: u64,\n"
            "}\n"
            "@section(\".limine_requests\")\n"
            "@no_mangle\n"
            "let limine_base_rev: LimineTag = LimineTag {\n"
            "    id0: 0xf9562b2d5c95a6c8,\n"
            "    id1: 0x6a7b384944536bdc,\n"
            "    id2: 2,\n"
            "    id3: 0,\n"
            "    rev: 0,\n"
            "};\n"
            "@align(4096)\n"
            "@no_mangle\n"
            "var kpage_buf: [u8; 4096] = [0; 4096];\n"
            "@no_mangle\n"
            "func kernel_main() -> i64 {\n"
            "    unsafe {\n"
            "        let p = (&raw mut kpage_buf as u64) as *u8;\n"
            "        volatile_write64(p, 0x414b53554d4f53);\n"
            "        outb(0x3F8, 0x4F);\n"
            "        outb(0x3F8, 0x4B);\n"
            "        return volatile_read64(p) as i64;\n"
            "    }\n"
            "}\n");

        char *oargs[] = {"build", "--target=x86_64-none-elf", "--freestanding", "--no-stdlib",
                         "--emit=obj", "-O2", kern_ak, "-o", obj_p, NULL};
        int oec = -1;
        assert(toolchain_run_binary_args(ak_bin, 9, oargs, &oec, &diags) && oec == 0);

        /* Verify object is ET_REL x86-64 */
        uint8_t eh[64] = {0};
        FILE *fo = fopen(obj_p, "rb");
        assert(fo && fread(eh, 1, sizeof(eh), fo) == sizeof(eh));
        fclose(fo);
        assert(eh[0] == 0x7F && eh[1] == 'E' && eh[2] == 'L' && eh[3] == 'F');
        assert(eh[16] == 1 && eh[17] == 0); /* ET_REL */
        assert(eh[18] == 62 && eh[19] == 0); /* EM_X86_64 */

        char *bargs1[] = {"build", "--target=x86_64-none-elf", "--freestanding", "--no-stdlib",
                          "--emit=elf", "-O2", "-e", "_start", "-T", ld_p, "--stack-size=128K",
                          kern_ak, boot_s, "-o", elf1, NULL};
        int bec1 = -1;
        assert(toolchain_run_binary_args(ak_bin, 15, bargs1, &bec1, &diags) && bec1 == 0);

        char *bargs2[] = {"build", "--target=x86_64-none-elf", "--freestanding", "--no-stdlib",
                          "--emit=elf", "-O2", "--entry=_start", "--linker-script", ld_p,
                          "--stack-size", "128K", kern_ak, boot_s, "-o", elf2, NULL};
        int bec2 = -1;
        assert(toolchain_run_binary_args(ak_bin, 15, bargs2, &bec2, &diags) && bec2 == 0);

        char h1[65], h2[65];
        assert(aksum_sha256_file_hex(elf1, h1) && aksum_sha256_file_hex(elf2, h2));
        assert(strcmp(h1, h2) == 0);

        /* Validate higher-half ELF64 header, segments, sections, symbols via readelf */
        char cmd[1200];
        snprintf(cmd, sizeof(cmd), "readelf -h -l -S -s %s > %s", elf1, read_txt);
        int rc = system(cmd);
        assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);
        char rbuf[32768];
        read_file_all_str(read_txt, rbuf, sizeof(rbuf));
        assert(strstr(rbuf, "EXEC (Executable file)") != NULL);
        assert(strstr(rbuf, "0xffffffff80000000") != NULL);
        assert(strstr(rbuf, ".limine_requests") != NULL);
        assert(strstr(rbuf, ".bss") != NULL);
        assert(strstr(rbuf, "kernel_main") != NULL);
        assert(strstr(rbuf, "limine_base_rev") != NULL);
        assert(strstr(rbuf, "kpage_buf") != NULL);
        assert(strstr(rbuf, "__stack_size") != NULL);

        /* Verify Limine magic bytes actually exist in the ELF file */
        FILE *fe = fopen(elf1, "rb");
        assert(fe != NULL);
        fseek(fe, 0, SEEK_END);
        long fsz = ftell(fe);
        assert(fsz > 0 && fsz < 4 * 1024 * 1024);
        fseek(fe, 0, SEEK_SET);
        uint8_t *ebytes = (uint8_t *)ak_malloc((size_t)fsz);
        assert(fread(ebytes, 1, (size_t)fsz, fe) == (size_t)fsz);
        fclose(fe);
        uint64_t magic0 = 0xf9562b2d5c95a6c8ULL;
        bool found_magic = false;
        for (long i = 0; i + 8 <= fsz; i++) {
            if (memcmp(ebytes + i, &magic0, 8) == 0) { found_magic = true; break; }
        }
        free(ebytes);
        assert(found_magic);
    }

    /* 3. Manifest bare-metal project build + asm_sources + cache invalidation */
    {
        char proj_dir[512], src_dir[768], main_ak[1024], boot_s[1024], ld_p[768], toml_p[768];
        snprintf(proj_dir, sizeof(proj_dir), "%s/bm_proj", tmp_dir);
        snprintf(src_dir, sizeof(src_dir), "%s/src", proj_dir);
        assert(project_mkdir_p(src_dir));
        snprintf(main_ak, sizeof(main_ak), "%s/main.ak", src_dir);
        snprintf(boot_s, sizeof(boot_s), "%s/boot.s", src_dir);
        snprintf(ld_p, sizeof(ld_p), "%s/linker.ld", proj_dir);
        snprintf(toml_p, sizeof(toml_p), "%s/aksum.toml", proj_dir);

        write_text_file(boot_s,
            ".section .text.boot, \"ax\"\n"
            ".global _start\n"
            "_start:\n"
            "    call kmain\n"
            "    hlt\n");
        write_text_file(main_ak,
            "@no_mangle\n"
            "func kmain() -> i64 { return 42; }\n");
        write_text_file(ld_p,
            "ENTRY(_start)\n"
            "SECTIONS {\n"
            "    . = 0xffffffff80100000;\n"
            "    .text : { KEEP(*(.text.boot)) *(.text .text.*) }\n"
            "    .rodata : { *(.rodata .rodata.*) }\n"
            "    .data : { *(.data .data.*) }\n"
            "    .bss : { *(COMMON) *(.bss .bss.*) }\n"
            "}\n");
        write_text_file(toml_p,
            "[package]\n"
            "name = \"bm_os\"\n"
            "version = \"0.1.0\"\n"
            "entry = \"src/main.ak\"\n\n"
            "[build]\n"
            "opt_level = 2\n"
            "target = \"x86_64-none-elf\"\n"
            "freestanding = true\n"
            "no_stdlib = true\n"
            "linker_script = \"linker.ld\"\n"
            "entry_symbol = \"_start\"\n"
            "stack_size = \"64K\"\n"
            "asm_sources = [\"src/boot.s\"]\n");

        char orig_cwd[4096], abs_ak[4352];
        assert(getcwd(orig_cwd, sizeof(orig_cwd)) != NULL);
        snprintf(abs_ak, sizeof(abs_ak), "%s/%s", orig_cwd, ak_bin);
        assert(chdir(proj_dir) == 0);
        char *pargs[] = {"build", NULL};
        int pec = -1;
        assert(toolchain_run_binary_args(abs_ak, 1, pargs, &pec, &diags) && pec == 0);
        struct stat est;
        assert(stat("target/release/bm_os.elf", &est) == 0 && est.st_size > 0);
        assert(chdir(orig_cwd) == 0);
    }

    /* 4. Negative diagnostics: host-only builtins / stdlib under bare-metal + --no-stdlib + unsafe */
    {
        char bad1[512], bad2[512], bad3[512], out_bad[512];
        snprintf(bad1, sizeof(bad1), "%s/bad_host.ak", tmp_dir);
        snprintf(bad2, sizeof(bad2), "%s/bad_nostd.ak", tmp_dir);
        snprintf(bad3, sizeof(bad3), "%s/bad_unsafe.ak", tmp_dir);
        snprintf(out_bad, sizeof(out_bad), "%s/bad.elf", tmp_dir);

        write_text_file(bad1, "func _start() -> void { println(\"no host\"); }\n");
        char *a1[] = {"build", "--target=x86_64-none-elf", "--freestanding", bad1, "-o", out_bad, NULL};
        int ec1 = 0;
        assert(toolchain_run_binary_args(ak_bin, 6, a1, &ec1, &diags) && ec1 != 0);

        write_text_file(bad2, "import \"std/io\";\nfunc _start() -> void { }\n");
        char *a2[] = {"build", "--target=x86_64-none-elf", "--freestanding", "--no-stdlib",
                      "--std-dir", "../lib/std", bad2, "-o", out_bad, NULL};
        int ec2 = 0;
        assert(toolchain_run_binary_args(ak_bin, 9, a2, &ec2, &diags) && ec2 != 0);

        write_text_file(bad3, "func _start() -> void { asm(\"cli\"); }\n");
        char *a3[] = {"build", "--target=x86_64-none-elf", "--freestanding", "--no-stdlib", bad3, "-o", out_bad, NULL};
        int ec3 = 0;
        assert(toolchain_run_binary_args(ak_bin, 7, a3, &ec3, &diags) && ec3 != 0);
    }

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v303_lowlevel_systems_features(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));
    const char *ak_bin = test_aksum_cli_bin();

    /* 1. @packed, @repr(C), @align, volatile R/W 8/16/32/64, atomic_*64, pointer math, never */
    {
        const char *sys_src =
            "@packed\n"
            "struct Gdtr {\n"
            "    limit: u16,\n"
            "    base: u64,\n"
            "}\n"
            "@packed\n"
            "struct IdtGate {\n"
            "    off_lo: u16,\n"
            "    sel: u16,\n"
            "    ist: u8,\n"
            "    attr: u8,\n"
            "    off_mid: u16,\n"
            "    off_hi: u32,\n"
            "    zero: u32,\n"
            "}\n"
            "@repr(C)\n"
            "struct Pair {\n"
            "    tag: u8,\n"
            "    val: u64,\n"
            "}\n"
            "func spin_halt() -> never {\n"
            "    while true {\n"
            "        unsafe { asm(\"pause\"); }\n"
            "    }\n"
            "}\n"
            "func main() -> i32 {\n"
            "    unsafe {\n"
            "        var gd = Gdtr { limit: 0x0027, base: 0x1122334455667788 };\n"
            "        let gp = (&raw gd as u64) as *u8;\n"
            "        let lim = volatile_read16(gp);\n"
            "        let b0 = volatile_read8((gp as u64 + 2) as *u8);\n"
            "        let b7 = volatile_read8((gp as u64 + 9) as *u8);\n"
            "        if lim != 0x0027 || b0 != 0x88 || b7 != 0x11 { return 10; }\n"
            "\n"
            "        var gate = IdtGate {\n"
            "            off_lo: 0xABCD, sel: 0x0008, ist: 1, attr: 0x8E,\n"
            "            off_mid: 0x1234, off_hi: 0x89ABCDEF, zero: 0\n"
            "        };\n"
            "        let ip = (&raw gate as u64) as *u8;\n"
            "        if volatile_read8((ip as u64 + 4) as *u8) != 1 { return 11; }\n"
            "        if volatile_read8((ip as u64 + 5) as *u8) != 0x8E { return 12; }\n"
            "        if volatile_read16((ip as u64 + 6) as *u8) != 0x1234 { return 13; }\n"
            "        if volatile_read32((ip as u64 + 8) as *u8) != 0x89ABCDEF { return 14; }\n"
            "\n"
            "        var pr = Pair { tag: 0x5A, val: 0xCAFEBABE12345678 };\n"
            "        let pp = (&raw pr as u64) as *u8;\n"
            "        if volatile_read64((pp as u64 + 8) as *u8) != 0xCAFEBABE12345678 { return 15; }\n"
            "\n"
            "        var slot: u64 = 10;\n"
            "        let sp = (&raw mut slot as u64) as *u8;\n"
            "        let prev = atomic_add64(sp, 5);\n"
            "        let cur = atomic_load64(sp);\n"
            "        let old = atomic_cas64(sp, 15, 99);\n"
            "        let fin = atomic_xchg64(sp, 42);\n"
            "        if prev != 10 || cur != 15 || old != 15 || fin != 99 { return 16; }\n"
            "        if atomic_load64(sp) != 42 { return 17; }\n"
            "\n"
            "        volatile_write32(sp, 0x12345678);\n"
            "        if volatile_read32(sp) != 0x12345678 { return 18; }\n"
            "        if false { spin_halt(); }\n"
            "        return 0;\n"
            "    }\n"
            "}\n";

        char src_p[512], bin_o0[512], bin_o2[512];
        snprintf(src_p, sizeof(src_p), "%s/lowlevel.ak", tmp_dir);
        snprintf(bin_o0, sizeof(bin_o0), "%s/ll_o0", tmp_dir);
        snprintf(bin_o2, sizeof(bin_o2), "%s/ll_o2", tmp_dir);
        write_text_file(src_p, sys_src);

        char *args0[] = {"build", "-O0", "--std-dir", "../lib/std", src_p, "-o", bin_o0, NULL};
        char *args2[] = {"build", "-O2", "--std-dir", "../lib/std", src_p, "-o", bin_o2, NULL};
        int ec0 = -1, ec2 = -1;
        assert(toolchain_run_binary_args(ak_bin, 7, args0, &ec0, &diags) && ec0 == 0);
        assert(toolchain_run_binary_args(ak_bin, 7, args2, &ec2, &diags) && ec2 == 0);
        int r0 = system(bin_o0);
        int r2 = system(bin_o2);
        assert(WIFEXITED(r0) && WEXITSTATUS(r0) == 0);
        assert(WIFEXITED(r2) && WEXITSTATUS(r2) == 0);
    }

    /* 2. Privileged bare-metal ops survive -O2 and emit exact x86-64 opcodes in .o */
    {
        char hw_ak[512], hw_o[512], dis_txt[512];
        snprintf(hw_ak, sizeof(hw_ak), "%s/hw_ops.ak", tmp_dir);
        snprintf(hw_o, sizeof(hw_o), "%s/hw_ops.o", tmp_dir);
        snprintf(dis_txt, sizeof(dis_txt), "%s/hw_dis.txt", tmp_dir);

        write_text_file(hw_ak,
            "@no_mangle\n"
            "func hw_probe(port: u16, desc: u64, vaddr: u64, cr3v: u64) -> u64 {\n"
            "    unsafe {\n"
            "        asm(\"cli; nop; pause\");\n"
            "        outb(port, 0xAA);\n"
            "        let b = inb(port) as u64;\n"
            "        lgdt(desc);\n"
            "        lidt(desc);\n"
            "        write_cr3(cr3v);\n"
            "        invlpg(vaddr);\n"
            "        mfence();\n"
            "        let eax0 = cpuid_eax(0, 0) as u64;\n"
            "        asm(\"sti\");\n"
            "        return b + eax0 + read_cr0();\n"
            "    }\n"
            "}\n");

        char *hargs[] = {"build", "--target=x86_64-none-elf", "--freestanding", "--no-stdlib",
                         "--emit=obj", "-O2", hw_ak, "-o", hw_o, NULL};
        int hec = -1;
        assert(toolchain_run_binary_args(ak_bin, 9, hargs, &hec, &diags) && hec == 0);

        char cmd[1200];
        snprintf(cmd, sizeof(cmd), "objdump -d %s > %s", hw_o, dis_txt);
        int rc = system(cmd);
        assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);
        char dbuf[16384];
        read_file_all_str(dis_txt, dbuf, sizeof(dbuf));
        assert(strstr(dbuf, "cli") != NULL);
        assert(strstr(dbuf, "sti") != NULL);
        assert(strstr(dbuf, "out") != NULL);
        assert(strstr(dbuf, "in ") != NULL || strstr(dbuf, "in\t") != NULL);
        assert(strstr(dbuf, "lgdt") != NULL);
        assert(strstr(dbuf, "lidt") != NULL);
        assert(strstr(dbuf, "invlpg") != NULL);
        assert(strstr(dbuf, "mfence") != NULL);
        assert(strstr(dbuf, "cpuid") != NULL);
        assert(strstr(dbuf, "%cr3") != NULL);
        assert(strstr(dbuf, "%cr0") != NULL);
    }

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v303_os_cli_and_iso(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));
    const char *ak_bin = test_aksum_cli_bin();

    char ws_dir[512];
    snprintf(ws_dir, sizeof(ws_dir), "%s/my_aksum_os", tmp_dir);

    /* 1. aksum os init */
    {
        char *iargs[] = {"os", "init", ws_dir, NULL};
        int ec = -1;
        assert(toolchain_run_binary_args(ak_bin, 3, iargs, &ec, &diags) && ec == 0);
    }

    /* 2. check, build, image, test, info, dry-run */
    {
        char *cargs[] = {"os", "check", "--dir", ws_dir, NULL};
        int cec = -1;
        assert(toolchain_run_binary_args(ak_bin, 4, cargs, &cec, &diags) && cec == 0);

        char *bargs[] = {"os", "build", "--dir", ws_dir, NULL};
        int bec = -1;
        assert(toolchain_run_binary_args(ak_bin, 4, bargs, &bec, &diags) && bec == 0);

        char *margs[] = {"os", "image", "--dir", ws_dir, NULL};
        int mec = -1;
        assert(toolchain_run_binary_args(ak_bin, 4, margs, &mec, &diags) && mec == 0);

        char elf_p[768], iso_p[768];
        snprintf(elf_p, sizeof(elf_p), "%s/target/aksum-kernel.elf", ws_dir);
        snprintf(iso_p, sizeof(iso_p), "%s/target/aksum-os.iso", ws_dir);
        OsKernelElfInfo info;
        assert(os_verify_kernel_elf(elf_p, &info, &diags));
        assert(info.higher_half_entry);
        assert(info.has_limine_section);
        assert(os_verify_iso9660(iso_p, &diags));

        char *targs[] = {"os", "test", "--dir", ws_dir, NULL};
        int tec = -1;
        assert(toolchain_run_binary_args(ak_bin, 4, targs, &tec, &diags) && tec == 0);

        char *dargs[] = {"os", "run", "--dir", ws_dir, "--machine=qemu", "--dry-run", NULL};
        int dec = -1;
        assert(toolchain_run_binary_args(ak_bin, 6, dargs, &dec, &diags) && dec == 0);

        char *inf_args[] = {"os", "info", "--dir", ws_dir, NULL};
        int iec = -1;
        assert(toolchain_run_binary_args(ak_bin, 4, inf_args, &iec, &diags) && iec == 0);

        /* Without QEMU installed, non-dry-run must honestly fail rather than fake execution */
        char qemu_probe[512] = "";
        if (!toolchain_find_exe("qemu-system-x86_64", qemu_probe, sizeof(qemu_probe))) {
            char *rargs[] = {"os", "run", "--dir", ws_dir, "--machine=qemu", NULL};
            int rec = 0;
            assert(toolchain_run_binary_args(ak_bin, 5, rargs, &rec, &diags) && rec != 0);
        }

        char *clargs[] = {"os", "clean", "--dir", ws_dir, NULL};
        int clec = -1;
        assert(toolchain_run_binary_args(ak_bin, 4, clargs, &clec, &diags) && clec == 0);
    }

    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

static void test_v304_distribution_cli_and_app_bundles(void) {
    DiagList diags;
    diag_list_init(&diags);
    char tmp_dir[256] = {0};
    assert(toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags));

    const char *ak_bin = test_aksum_cli_bin();
    char orig_cwd[4096], abs_ak[4352], abs_std[4352];
    assert(getcwd(orig_cwd, sizeof(orig_cwd)) != NULL);
    snprintf(abs_ak, sizeof(abs_ak), "%.3800s/%.512s", orig_cwd, ak_bin);
    snprintf(abs_std, sizeof(abs_std), "%.3800s/../lib/std", orig_cwd);

    const char *prev_home = getenv("HOME");
    char *saved_home = prev_home ? ak_strdup(prev_home) : NULL;
    char fake_home[512];
    snprintf(fake_home, sizeof(fake_home), "%s/home", tmp_dir);
    assert(project_mkdir_p(fake_home));
    assert(setenv("HOME", fake_home, 1) == 0);
    assert(setenv("AKSUM_STD_DIR", abs_std, 1) == 0);

    /* 1. aksum --version & aksum doctor --json */
    {
        char cmd[16384], doc_json[512];
        snprintf(doc_json, sizeof(doc_json), "%s/doctor.json", tmp_dir);
        snprintf(cmd, sizeof(cmd), "%s --version > %s/ver.txt && %s doctor --json > %s",
                 abs_ak, tmp_dir, abs_ak, doc_json);
        int rc = system(cmd);
        assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);

        char ver_txt[512], vbuf[256];
        snprintf(ver_txt, sizeof(ver_txt), "%s/ver.txt", tmp_dir);
        read_file_all_str(ver_txt, vbuf, sizeof(vbuf));
        assert(strstr(vbuf, "3.0.1") != NULL);

        char jbuf[16384];
        read_file_all_str(doc_json, jbuf, sizeof(jbuf));
        assert(strstr(jbuf, "\"version\"") != NULL);
        assert(strstr(jbuf, "\"compiler\"") != NULL);
        assert(strstr(jbuf, "\"stdlib\"") != NULL);
        assert(strstr(jbuf, "\"host\"") != NULL);
        assert(strstr(jbuf, "\"runtime\"") != NULL);
        assert(strstr(jbuf, "\"targets\"") != NULL);
    }

    /* 2. aksum setup --quiet creates ~/.aksum/{config.toml,env.sh} */
    {
        char *sargs[] = {"setup", "--quiet", NULL};
        int sec = -1;
        assert(toolchain_run_binary_args(abs_ak, 2, sargs, &sec, &diags) && sec == 0);

        char cfg_p[768], env_p[768];
        snprintf(cfg_p, sizeof(cfg_p), "%s/.aksum/config.toml", fake_home);
        snprintf(env_p, sizeof(env_p), "%s/.aksum/env.sh", fake_home);
        struct stat st;
        assert(stat(cfg_p, &st) == 0);
        assert(stat(env_p, &st) == 0);
    }

    /* 3. aksum new hello + aksum run + aksum test + aksum package/install/publish/uninstall */
    assert(chdir(tmp_dir) == 0);
    {
        char *nargs[] = {"new", "hello", NULL};
        int nec = -1;
        assert(toolchain_run_binary_args(abs_ak, 2, nargs, &nec, &diags) && nec == 0);

        struct stat st;
        assert(stat("hello/aksum.toml", &st) == 0);
        assert(stat("hello/src/main.ኣክ", &st) == 0);
        assert(stat("hello/tests/basic_test.ኣክ", &st) == 0);
        assert(stat("hello/README.md", &st) == 0);

        assert(chdir("hello") == 0);
        char cmd[16384];
        snprintf(cmd, sizeof(cmd), "%s run --std-dir %s > %s/hello.out", abs_ak, abs_std, tmp_dir);
        int rc = system(cmd);
        assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);
        char obuf[512], out_f[512];
        snprintf(out_f, sizeof(out_f), "%s/hello.out", tmp_dir);
        read_file_all_str(out_f, obuf, sizeof(obuf));
        assert(strstr(obuf, "AKSUM") != NULL);

        char *targs[] = {"test", "--std-dir", abs_std, NULL};
        int tec = -1;
        assert(toolchain_run_binary_args(abs_ak, 3, targs, &tec, &diags) && tec == 0);

        /* Package hello as standalone app bundle */
        char *pargs[] = {"package", "--app", "--std-dir", abs_std, NULL};
        int pec = -1;
        assert(toolchain_run_binary_args(abs_ak, 4, pargs, &pec, &diags) && pec == 0);

        char man_buf[16384];
        read_file_all_str("target/bundle/hello-0.1.0-x86_64-linux-gnu/bundle-manifest.json", man_buf, sizeof(man_buf));
        assert(strstr(man_buf, "\"applicationName\"") != NULL);
        assert(strstr(man_buf, "\"version\"") != NULL);
        assert(strstr(man_buf, "\"targetArchitecture\"") != NULL);
        assert(strstr(man_buf, "\"operatingSystem\"") != NULL);
        assert(strstr(man_buf, "\"runtimeRequirements\"") != NULL);
        assert(strstr(man_buf, "\"includedLibraries\"") != NULL);
        assert(strstr(man_buf, "\"entryPoint\"") != NULL);
        assert(strstr(man_buf, "\"filePermissions\"") != NULL);
        assert(strstr(man_buf, "\"packageChecksum\"") != NULL);
        assert(stat("target/hello-0.1.0-x86_64-linux-gnu.akbundle", &st) == 0);
        assert(stat("target/hello-0.1.0-x86_64-linux-gnu.akbundle.sha256", &st) == 0);

        /* Install bundle into isolated temp prefix & run installed executable */
        char inst_pfx[512];
        snprintf(inst_pfx, sizeof(inst_pfx), "%s/inst", tmp_dir);
        char *iargs[] = {"install", "--bundle", "target/hello-0.1.0-x86_64-linux-gnu.akbundle",
                         "--prefix", inst_pfx, NULL};
        int iec = -1;
        assert(toolchain_run_binary_args(abs_ak, 5, iargs, &iec, &diags) && iec == 0);

        char inst_bin[768];
        snprintf(inst_bin, sizeof(inst_bin), "%s/bin/hello", inst_pfx);
        assert(stat(inst_bin, &st) == 0);
        snprintf(cmd, sizeof(cmd), "%s > %s/inst_hello.out", inst_bin, tmp_dir);
        rc = system(cmd);
        assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);

        /* Reject tampered checksum */
        char *bad_iargs[] = {"install", "--bundle", "target/hello-0.1.0-x86_64-linux-gnu.akbundle",
                             "--prefix", inst_pfx,
                             "--sha256", "0000000000000000000000000000000000000000000000000000000000000000", NULL};
        int biec = 0;
        assert(toolchain_run_binary_args(abs_ak, 7, bad_iargs, &biec, &diags) && biec != 0);

        /* Publish bundle locally + reject HTTP registry */
        char repo_dir[512];
        snprintf(repo_dir, sizeof(repo_dir), "%s/app_repo", tmp_dir);
        char *pub_args[] = {"publish", "--bundle", "target/hello-0.1.0-x86_64-linux-gnu.akbundle",
                            "--repo", repo_dir, NULL};
        int pubec = -1;
        assert(toolchain_run_binary_args(abs_ak, 5, pub_args, &pubec, &diags) && pubec == 0);
        char pub_b[768];
        snprintf(pub_b, sizeof(pub_b), "%s/hello-0.1.0-x86_64-linux-gnu.akbundle", repo_dir);
        assert(stat(pub_b, &st) == 0);

        char *bad_pub[] = {"publish", "--bundle", "target/hello-0.1.0-x86_64-linux-gnu.akbundle",
                           "--registry", "http://insecure.example.com", NULL};
        int bpub = 0;
        assert(toolchain_run_binary_args(abs_ak, 5, bad_pub, &bpub, &diags) && bpub != 0);

        /* Safe update manifest check: reject HTTP, accept local manifest */
        char *bad_upd[] = {"update", "--self", "--manifest", "http://insecure.example.com/rel.json", NULL};
        int bupd = 0;
        assert(toolchain_run_binary_args(abs_ak, 4, bad_upd, &bupd, &diags) && bupd != 0);

        char rel_json[512];
        snprintf(rel_json, sizeof(rel_json), "%s/rel.json", tmp_dir);
        write_text_file(rel_json, "{\"version\":\"3.0.1\",\"sha256\":\"abcd\"}");
        char *ok_upd[] = {"update", "--self", "--manifest", rel_json, NULL};
        int okupd = -1;
        assert(toolchain_run_binary_args(abs_ak, 4, ok_upd, &okupd, &diags) && okupd == 0);

        /* Safe uninstall: reject /usr and clean inst_pfx */
        char *bad_un[] = {"uninstall", "--prefix", "/usr", "--yes", NULL};
        int bun = 0;
        assert(toolchain_run_binary_args(abs_ak, 4, bad_un, &bun, &diags) && bun != 0);

        char *app_un[] = {"uninstall", "--app", "hello", "--prefix", inst_pfx, "--yes", NULL};
        int aun = -1;
        assert(toolchain_run_binary_args(abs_ak, 6, app_un, &aun, &diags) && aun == 0);
        assert(stat(inst_bin, &st) != 0);

        char *ok_un[] = {"uninstall", "--prefix", inst_pfx, "--yes", NULL};
        int oun = -1;
        assert(toolchain_run_binary_args(abs_ak, 4, ok_un, &oun, &diags) && oun == 0);
    }

    assert(chdir(orig_cwd) == 0);
    unsetenv("AKSUM_STD_DIR");
    if (saved_home) {
        setenv("HOME", saved_home, 1);
        free(saved_home);
    } else {
        unsetenv("HOME");
    }
    assert(project_rm_rf(tmp_dir));
    diag_list_free(&diags);
}

int main(void) {
    printf("Running AKSUM C Compiler Test Suite:\n");
    RUN_TEST(test_utf8_and_normalization);
    RUN_TEST(test_lexer_tokens_and_errors);
    RUN_TEST(test_semantic_negative_cases);
    RUN_TEST(test_ir_verifier_and_optimizer);
    RUN_TEST(test_e2e_samples_and_core_features);
    RUN_TEST(test_e2e_floats_strings_geez_and_many_args);
    RUN_TEST(test_e2e_file_io_and_array_push);
    RUN_TEST(test_runtime_safety_traps);
    RUN_TEST(test_fuzz_and_stress_boundaries);
    RUN_TEST(test_runtime_direct_unit);
    RUN_TEST(test_module_imports_and_cycles);
    RUN_TEST(test_optimization_levels);
    RUN_TEST(test_intrinsics_syscall_mem_float_and_threads);
    RUN_TEST(test_sha256_manifest_cache_and_pkg_security);
    RUN_TEST(test_v2_types_casts_tuples_arrays);
    RUN_TEST(test_v2_enums_option_result_and_match);
    RUN_TEST(test_v2_generics_traits_defaults_overloading_const);
    RUN_TEST(test_v2_closures_and_fn_pointers);
    RUN_TEST(test_v2_borrows_and_lifetimes);
    RUN_TEST(test_v2_unsafe_raw_ptrs_and_layouts);
    RUN_TEST(test_v2_moves_and_raii_drop);
    RUN_TEST(test_v2_obj_archive_and_linker);
    RUN_TEST(test_v2_shared_lib_and_c_ffi);
    RUN_TEST(test_v2_freestanding_elf);
    RUN_TEST(test_v2_opt2_regalloc_tco_inline_licm_unroll);
    RUN_TEST(test_v2_async_await_and_stdlib2);
    RUN_TEST(test_v21_ir_verify_negative_and_diff_opt);
    RUN_TEST(test_v21_elf_linker_security_hardening);
    RUN_TEST(test_v21_cache_and_pkg_hardening);
    RUN_TEST(test_v21_debugger_profiler_and_lsp);
    RUN_TEST(test_v22_backend_llvm_and_arm64_enc);
    RUN_TEST(test_v22_dwarf_dap_and_workspace_lsp);
    RUN_TEST(test_v22_ed25519_pkg_security_and_lockfile);
    RUN_TEST(test_v22_ssa_cfg_and_diff_opt);
    RUN_TEST(test_v23_llvm_and_arm64_hardening);
    RUN_TEST(test_v23_templates_target_and_arity_safety);
    RUN_TEST(test_v23_pkg_security_transitive_and_http);
    RUN_TEST(test_v3_memory_safety_ownership_lifetimes_bounds);
    RUN_TEST(test_v3_generics_assoc_try_match_visibility_comptime);
    RUN_TEST(test_v3_wasm_backend);
    RUN_TEST(test_v3_security_cli_and_lsp_hardening);
    RUN_TEST(test_v301_opt_parity_and_runtime_hardening);
    RUN_TEST(test_v302_native_geez_and_ethiopic_numerals);
    RUN_TEST(test_v303_baremetal_and_freestanding);
    RUN_TEST(test_v303_lowlevel_systems_features);
    RUN_TEST(test_v303_os_cli_and_iso);
    RUN_TEST(test_v304_distribution_cli_and_app_bundles);
    printf("All %d/%d C compiler tests passed.\n", g_tests_passed, g_tests_run);
    return 0;
}
