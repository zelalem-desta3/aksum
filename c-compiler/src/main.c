#define _POSIX_C_SOURCE 200809L
#include "ast.h"
#include "codegen_elf64.h"
#include "codegen_x86_64.h"
#include "diag.h"
#include "ir.h"
#include "lexer.h"
#include "mem.h"
#include "module.h"
#include "parser.h"
#include "pkg.h"
#include "project.h"
#include "semantic.h"
#include "source.h"
#include "toolchain.h"
#include "tools.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define AKSUM_VERSION_STR "aksum 2.1.0 (AKSUM Native 1.0 C11 standalone compiler, target x86_64-linux ELF64)"

static void print_usage(void) {
    printf("AKSUM Ge'ez Native Compiler & Development Environment\n");
    printf("Usage:\n");
    printf("  aksum new <name>                 Create a new AKSUM project\n");
    printf("  aksum init                       Initialize aksum.toml in current directory\n");
    printf("  aksum build [file.ak] [options]  Compile file or aksum.toml project\n");
    printf("  aksum run [file.ak] [-- args]    Build and execute file or project\n");
    printf("  aksum test [path] [options]      Discover and run AKSUM tests\n");
    printf("  aksum clean                      Remove target/ and build caches\n");
    printf("  aksum check <file.ak>            Typecheck and verify without emitting\n");
    printf("  aksum fmt <file.ak> [-w]         Format AKSUM source code\n");
    printf("  aksum pkg <subcmd> ...           Offline package manager (.akpkg)\n");
    printf("  aksum doc [path] [-o dir]        Generate Markdown + HTML API docs\n");
    printf("  aksum debug <exe> [-- args]      Interactive ptrace native debugger\n");
    printf("  aksum lsp                        Start JSON-RPC 2.0 Language Server\n");
    printf("  aksum doctor                     Verify standalone toolchain health\n");
    printf("  aksum version                    Show compiler version\n");
    printf("\nBuild Options:\n");
    printf("  -o <output>                      Output binary path\n");
    printf("  -O0|-O1|-O2|-O3|-Os              Optimization level (default -O2)\n");
    printf("  --debug | --release              Debug (-O0) or Release (-O2) profile\n");
    printf("  -f, --force                      Bypass incremental build cache\n");
    printf("  --offline                        Enforce offline build/package resolution\n");
    printf("  -j <n>, --jobs <n>               Parallel worker hint\n");
    printf("  -I <dir> | --std-dir <dir>       Extra module / stdlib search paths\n");
    printf("  --emit-ir | --emit-asm           Dump IR or x86-64 assembly\n");
    printf("  --dump-tokens | --dump-ast       Dump lexer tokens or parsed AST\n");
}

static bool file_exists_here(const char *path) {
    struct stat st;
    return path && stat(path, &st) == 0;
}

static void default_output_name(const char *input_path, char *out_buf, size_t out_sz) {
    const char *slash = strrchr(input_path, '/');
    const char *base = slash ? slash + 1 : input_path;
    size_t len = strlen(base);
    if (len > 3 && strcmp(base + len - 3, ".ak") == 0) {
        len -= 3;
    } else if (len > 6 && strcmp(base + len - 6, ".aksum") == 0) {
        len -= 6;
    } else if (len > 7 && strcmp(base + len - 7, ".አክ") == 0) {
        len -= 7;
    }
    if (len == 0) {
        snprintf(out_buf, out_sz, "a.out");
        return;
    }
    if (len >= out_sz) len = out_sz - 1;
    memcpy(out_buf, base, len);
    out_buf[len] = '\0';
}

typedef struct {
    bool dump_tokens;
    bool dump_ast;
    bool emit_ir;
    bool emit_asm;
    int opt_level;
    bool opt_explicit;
    bool opt_size;
    bool force_rebuild;
    bool offline;
    int jobs;
    const char *std_dir;
    const char *extra_dirs[32];
    size_t extra_dir_count;
} CompileFlags;

static void infer_project_root(const char *input_path, char *out_root, size_t out_sz) {
    snprintf(out_root, out_sz, ".");
    if (!input_path) return;
    char probe[4096];
    snprintf(probe, sizeof(probe), "%s", input_path);
    for (int up = 0; up < 3; up++) {
        char *sl = strrchr(probe, '/');
        if (!sl) break;
        *sl = '\0';
        char toml[4160];
        snprintf(toml, sizeof(toml), "%s/aksum.toml", probe[0] ? probe : "/");
        if (file_exists_here(toml)) {
            snprintf(out_root, out_sz, "%s", probe[0] ? probe : "/");
            return;
        }
    }
}

static bool compile_frontend_to_ir(const char *input_path,
                                     const char *project_root_override,
                                     const CompileFlags *flags,
                                     DiagList *diags,
                                     IRModule **out_ir) {
    if (flags && flags->dump_tokens) {
        AksumSource src = {0};
        if (!source_load_file(input_path, &src, diags)) return false;
        TokenList tokens = {0};
        char *norm_buf = NULL;
        if (!lexer_tokenize(src.data, src.length, &tokens, diags, &norm_buf) || diag_has_errors(diags)) {
            token_list_free(&tokens);
            free(norm_buf);
            source_free(&src);
            return false;
        }
        for (size_t i = 0; i < tokens.count; i++) {
            const Token *t = &tokens.items[i];
            printf("[%zu:%zu] %-14s '%s'\n", t->line, t->column,
                   token_type_name(t->type), t->lexeme ? t->lexeme : "");
        }
        token_list_free(&tokens);
        free(norm_buf);
        source_free(&src);
    }

    char inferred_root[4096];
    if (project_root_override && project_root_override[0]) {
        snprintf(inferred_root, sizeof(inferred_root), "%s", project_root_override);
    } else {
        infer_project_root(input_path, inferred_root, sizeof(inferred_root));
    }

    ModuleSearchConfig mcfg = {0};
    mcfg.project_root = inferred_root;
    if (flags) {
        mcfg.std_dir = flags->std_dir;
        mcfg.extra_dirs = flags->extra_dirs;
        mcfg.extra_dir_count = flags->extra_dir_count;
    }

    ASTNode *program = module_load_program(input_path, &mcfg, diags);
    if (!program || diag_has_errors(diags)) {
        ast_free(program);
        return false;
    }

    if (flags && flags->dump_ast) {
        ast_dump(program, 0);
    }

    SemanticContext sctx = {0};
    if (!semantic_analyze(program, &sctx, diags) || diag_has_errors(diags)) {
        semantic_context_free(&sctx);
        ast_free(program);
        return false;
    }

    if (!out_ir) {
        semantic_context_free(&sctx);
        ast_free(program);
        return true;
    }

    IRModule *mod = ir_lower(program, &sctx, diags);
    if (!mod || diag_has_errors(diags)) {
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(program);
        return false;
    }

    int opt_lvl = flags ? flags->opt_level : 2;
    bool opt_sz = flags ? flags->opt_size : false;
    if (opt_lvl > 0) {
        ir_optimize_level(mod, opt_lvl, opt_sz);
    }

    if (!ir_verify(mod, diags)) {
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(program);
        return false;
    }

    if (flags && flags->emit_ir) {
        ir_module_dump(mod);
    }

    *out_ir = mod;
    semantic_context_free(&sctx);
    ast_free(program);
    return true;
}

static int cmd_check(const char *input_path, const CompileFlags *flags) {
    DiagList diags;
    diag_list_init(&diags);
    IRModule *mod = NULL;
    bool ok = compile_frontend_to_ir(input_path, NULL, flags, &diags, &mod);
    ir_module_free(mod);
    if (!ok || diag_has_errors(&diags)) {
        diag_print_all(&diags, input_path);
        diag_list_free(&diags);
        return 1;
    }
    if (diags.count > 0) {
        diag_print_all(&diags, input_path);
    }
    diag_list_free(&diags);
    printf("%s: OK\n", input_path);
    return 0;
}

static int cmd_fmt(const char *input_path, bool write_in_place) {
    DiagList diags;
    diag_list_init(&diags);
    AksumSource src = {0};
    if (!source_load_file(input_path, &src, &diags)) {
        diag_print_all(&diags, input_path);
        diag_list_free(&diags);
        return 1;
    }
    TokenList tokens = {0};
    char *norm_buf = NULL;
    if (!lexer_tokenize(src.data, src.length, &tokens, &diags, &norm_buf) || diag_has_errors(&diags)) {
        diag_print_all(&diags, input_path);
        token_list_free(&tokens);
        free(norm_buf);
        source_free(&src);
        diag_list_free(&diags);
        return 1;
    }
    ASTNode *program = parser_parse(&tokens, &diags);
    if (!program || diag_has_errors(&diags)) {
        diag_print_all(&diags, input_path);
        ast_free(program);
        token_list_free(&tokens);
        free(norm_buf);
        source_free(&src);
        diag_list_free(&diags);
        return 1;
    }
    char *formatted = aksum_format_ast(program);
    if (write_in_place) {
        FILE *f = fopen(input_path, "wb");
        if (!f) {
            fprintf(stderr, "aksum fmt error: cannot open '%s' for writing\n", input_path);
            free(formatted);
            ast_free(program);
            token_list_free(&tokens);
            free(norm_buf);
            source_free(&src);
            diag_list_free(&diags);
            return 1;
        }
        fwrite(formatted, 1, strlen(formatted), f);
        fclose(f);
    } else {
        fputs(formatted, stdout);
    }
    free(formatted);
    ast_free(program);
    token_list_free(&tokens);
    free(norm_buf);
    source_free(&src);
    diag_list_free(&diags);
    return 0;
}

static int cmd_build_or_run(const char *argv0,
                            const char *input_path,
                            const char *output_path,
                            const CompileFlags *flags,
                            bool run_after_build,
                            int prog_argc,
                            char *const prog_argv[]) {
    (void)argv0;
    DiagList diags;
    diag_list_init(&diags);

    IRModule *mod = NULL;
    if (!compile_frontend_to_ir(input_path, NULL, flags, &diags, &mod)) {
        diag_print_all(&diags, input_path);
        diag_list_free(&diags);
        return 1;
    }

    char tmp_dir[256] = {0};
    char exe_path[4096];
    char asm_copy_path[4104];

    if (run_after_build) {
        if (!toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags)) {
            diag_print_all(&diags, input_path);
            ir_module_free(mod);
            diag_list_free(&diags);
            return 1;
        }
        snprintf(exe_path, sizeof(exe_path), "%s/prog", tmp_dir);
    } else if (output_path) {
        snprintf(exe_path, sizeof(exe_path), "%s", output_path);
    } else {
        default_output_name(input_path, exe_path, sizeof(exe_path));
    }

    if (flags->emit_asm && !run_after_build) {
        snprintf(asm_copy_path, sizeof(asm_copy_path), "%s.s", exe_path);
        codegen_x86_64_emit(mod, asm_copy_path, &diags);
    }

    bool built = codegen_elf64_build_executable(mod, exe_path, &diags);
    ir_module_free(mod);

    if (!built) {
        if (run_after_build) {
            const char *cleanup[] = {exe_path};
            toolchain_cleanup_temp_dir(tmp_dir, cleanup, 1);
        }
        diag_print_all(&diags, input_path);
        diag_list_free(&diags);
        return 1;
    }

    if (run_after_build) {
        int exit_code = 0;
        bool ran = toolchain_run_binary_args(exe_path, prog_argc, prog_argv, &exit_code, &diags);
        const char *cleanup[] = {exe_path};
        toolchain_cleanup_temp_dir(tmp_dir, cleanup, 1);
        if (!ran && diag_has_errors(&diags)) {
            diag_print_all(&diags, input_path);
            diag_list_free(&diags);
            return 1;
        }
        diag_list_free(&diags);
        return exit_code;
    }

    diag_list_free(&diags);
    return 0;
}

static int cmd_project_build_or_run(const char *output_path,
                                    CompileFlags *flags,
                                    bool run_after_build,
                                    int prog_argc,
                                    char *const prog_argv[]) {
    DiagList diags;
    diag_list_init(&diags);
    AksumManifest m;
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }

    if (!flags->opt_explicit) {
        flags->opt_level = m.opt_level;
        flags->opt_size = m.opt_size;
    }

    const char *entry = (m.entry && m.entry[0]) ? m.entry : "src/main.ak";
    const char *profile = (flags->opt_level == 0) ? "debug" : "release";
    char exe_path[4096];
    if (output_path && output_path[0]) {
        snprintf(exe_path, sizeof(exe_path), "%s", output_path);
        char parent[4096];
        snprintf(parent, sizeof(parent), "%s", exe_path);
        char *sl = strrchr(parent, '/');
        if (sl) { *sl = '\0'; project_mkdir_p(parent); }
    } else {
        char out_dir[256];
        snprintf(out_dir, sizeof(out_dir), "target/%s", profile);
        project_mkdir_p(out_dir);
        snprintf(exe_path, sizeof(exe_path), "%s/%s", out_dir, (m.name && m.name[0]) ? m.name : "app");
    }

    bool need_diag_emit = flags->emit_ir || flags->emit_asm || flags->dump_tokens || flags->dump_ast;
    bool fresh = !flags->force_rebuild && !need_diag_emit &&
                 project_cache_is_fresh(".", entry, exe_path, flags->opt_level, flags->opt_size);

    if (fresh) {
        if (!run_after_build) {
            printf("Up-to-date: %s (%s)\n", exe_path, profile);
        }
    } else {
        IRModule *mod = NULL;
        if (!compile_frontend_to_ir(entry, ".", flags, &diags, &mod)) {
            diag_print_all(&diags, entry);
            manifest_free(&m);
            diag_list_free(&diags);
            return 1;
        }
        if (flags->emit_asm) {
            char asm_copy[4104];
            snprintf(asm_copy, sizeof(asm_copy), "%s.s", exe_path);
            codegen_x86_64_emit(mod, asm_copy, &diags);
        }
        bool built = codegen_elf64_build_executable(mod, exe_path, &diags);
        ir_module_free(mod);
        if (!built) {
            diag_print_all(&diags, entry);
            manifest_free(&m);
            diag_list_free(&diags);
            return 1;
        }
        project_cache_record(".", entry, exe_path, flags->opt_level, flags->opt_size);
        if (!run_after_build) {
            printf("Built %s (%s, -O%s)\n", exe_path, profile, flags->opt_size ? "s" : (flags->opt_level == 0 ? "0" : (flags->opt_level == 1 ? "1" : (flags->opt_level == 3 ? "3" : "2"))));
        }
    }

    manifest_free(&m);

    if (run_after_build) {
        int exit_code = 0;
        bool ran = toolchain_run_binary_args(exe_path, prog_argc, prog_argv, &exit_code, &diags);
        if (!ran && diag_has_errors(&diags)) {
            diag_print_all(&diags, entry);
            diag_list_free(&diags);
            return 1;
        }
        diag_list_free(&diags);
        return exit_code;
    }

    diag_list_free(&diags);
    return 0;
}

static bool parse_common_flag(int argc, char **argv, int *i_ptr, CompileFlags *flags) {
    int i = *i_ptr;
    const char *a = argv[i];
    if (strcmp(a, "--emit-ir") == 0) { flags->emit_ir = true; return true; }
    if (strcmp(a, "--emit-asm") == 0) { flags->emit_asm = true; return true; }
    if (strcmp(a, "--dump-tokens") == 0) { flags->dump_tokens = true; return true; }
    if (strcmp(a, "--dump-ast") == 0) { flags->dump_ast = true; return true; }
    if (strcmp(a, "-f") == 0 || strcmp(a, "--force") == 0) { flags->force_rebuild = true; return true; }
    if (strcmp(a, "--offline") == 0) { flags->offline = true; return true; }
    if (strcmp(a, "--no-opt") == 0 || strcmp(a, "-O0") == 0 || strcmp(a, "--debug") == 0) {
        flags->opt_level = 0; flags->opt_size = false; flags->opt_explicit = true; return true;
    }
    if (strcmp(a, "-O1") == 0) { flags->opt_level = 1; flags->opt_size = false; flags->opt_explicit = true; return true; }
    if (strcmp(a, "-O2") == 0 || strcmp(a, "--release") == 0) {
        flags->opt_level = 2; flags->opt_size = false; flags->opt_explicit = true; return true;
    }
    if (strcmp(a, "-O3") == 0) { flags->opt_level = 3; flags->opt_size = false; flags->opt_explicit = true; return true; }
    if (strcmp(a, "-Os") == 0) { flags->opt_level = 2; flags->opt_size = true; flags->opt_explicit = true; return true; }
    if ((strcmp(a, "-j") == 0 || strcmp(a, "--jobs") == 0) && i + 1 < argc) {
        flags->jobs = atoi(argv[++i]);
        *i_ptr = i;
        return true;
    }
    if (strncmp(a, "-j", 2) == 0 && a[2] >= '0' && a[2] <= '9') {
        flags->jobs = atoi(a + 2);
        return true;
    }
    if (strcmp(a, "-I") == 0 && i + 1 < argc) {
        if (flags->extra_dir_count < 32) {
            flags->extra_dirs[flags->extra_dir_count++] = argv[++i];
        } else {
            i++;
        }
        *i_ptr = i;
        return true;
    }
    if (strcmp(a, "--std-dir") == 0 && i + 1 < argc) {
        flags->std_dir = argv[++i];
        *i_ptr = i;
        return true;
    }
    return false;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage();
        return 1;
    }

    const char *cmd = argv[1];
    if (strcmp(cmd, "version") == 0 || strcmp(cmd, "--version") == 0 || strcmp(cmd, "-v") == 0) {
        printf("%s\n", AKSUM_VERSION_STR);
        return 0;
    }
    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0) {
        print_usage();
        return 0;
    }
    if (strcmp(cmd, "doctor") == 0) {
        return toolchain_doctor(argv[0]);
    }
    if (strcmp(cmd, "new") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: aksum new <project_name>\n");
            return 1;
        }
        return project_cmd_new(argv[2]);
    }
    if (strcmp(cmd, "init") == 0) {
        return project_cmd_init(argc >= 3 ? argv[2] : ".");
    }
    if (strcmp(cmd, "clean") == 0) {
        return project_cmd_clean(argc >= 3 ? argv[2] : ".");
    }
    if (strcmp(cmd, "pkg") == 0) {
        return pkg_cmd_dispatch(argc, argv);
    }
    if (strcmp(cmd, "doc") == 0) {
        return docgen_cmd(argc, argv);
    }
    if (strcmp(cmd, "debug") == 0) {
        return debug_cmd(argc, argv);
    }
    if (strcmp(cmd, "lsp") == 0) {
        return lsp_cmd();
    }

    if (strcmp(cmd, "test") == 0) {
        CompileFlags flags = {.opt_level = 2};
        const char *target = NULL;
        for (int i = 2; i < argc; i++) {
            if (parse_common_flag(argc, argv, &i, &flags)) continue;
            if (argv[i][0] == '-') {
                fprintf(stderr, "Unknown option: %s\n", argv[i]);
                return 1;
            }
            if (!target) target = argv[i];
        }
        return project_cmd_test(target, flags.std_dir, flags.extra_dirs, flags.extra_dir_count, flags.opt_level);
    }

    if (strcmp(cmd, "check") == 0) {
        CompileFlags flags = {.opt_level = 2};
        const char *file = NULL;
        for (int i = 2; i < argc; i++) {
            if (parse_common_flag(argc, argv, &i, &flags)) continue;
            if (argv[i][0] == '-') {
                fprintf(stderr, "Unknown option: %s\n", argv[i]);
                return 1;
            }
            if (!file) file = argv[i];
        }
        if (!file && file_exists_here("aksum.toml")) {
            AksumManifest m;
            if (manifest_load("aksum.toml", &m, NULL)) {
                int rc = cmd_check(m.entry ? m.entry : "src/main.ak", &flags);
                manifest_free(&m);
                return rc;
            }
        }
        if (!file) {
            fprintf(stderr, "Usage: aksum check <file.ak>\n");
            return 1;
        }
        return cmd_check(file, &flags);
    }

    if (strcmp(cmd, "fmt") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: aksum fmt <file.ak> [-w]\n");
            return 1;
        }
        const char *file = NULL;
        bool write_in_place = false;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "-w") == 0) write_in_place = true;
            else if (!file) file = argv[i];
        }
        if (!file) {
            fprintf(stderr, "Usage: aksum fmt <file.ak> [-w]\n");
            return 1;
        }
        return cmd_fmt(file, write_in_place);
    }

    if (strcmp(cmd, "build") == 0 || strcmp(cmd, "run") == 0) {
        bool is_run = (strcmp(cmd, "run") == 0);
        const char *input_path = NULL;
        const char *output_path = NULL;
        CompileFlags flags = {.opt_level = 2};
        int prog_argc = 0;
        char *const *prog_argv = NULL;

        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--") == 0) {
                prog_argc = argc - (i + 1);
                prog_argv = &argv[i + 1];
                break;
            }
            if (strcmp(argv[i], "-o") == 0) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "Error: '-o' requires an output file path\n");
                    return 1;
                }
                output_path = argv[++i];
            } else if (parse_common_flag(argc, argv, &i, &flags)) {
                continue;
            } else if (argv[i][0] == '-') {
                fprintf(stderr, "Unknown option: %s\n", argv[i]);
                return 1;
            } else if (!input_path) {
                input_path = argv[i];
            } else if (is_run) {
                prog_argc = argc - i;
                prog_argv = &argv[i];
                break;
            } else {
                fprintf(stderr, "Unexpected extra argument: %s\n", argv[i]);
                return 1;
            }
        }

        if (!input_path) {
            if (file_exists_here("aksum.toml")) {
                return cmd_project_build_or_run(output_path, &flags, is_run, prog_argc, prog_argv);
            }
            fprintf(stderr, "Usage: aksum %s [file.ak] (or run inside a directory with aksum.toml)\n", cmd);
            return 1;
        }

        return cmd_build_or_run(argv[0], input_path, output_path, &flags, is_run, prog_argc, prog_argv);
    }

    fprintf(stderr, "Unknown command '%s'. Run 'aksum help' for usage.\n", cmd);
    return 1;
}
