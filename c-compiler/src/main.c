#define _XOPEN_SOURCE 700
#include "ast.h"
#include "backend.h"
#include "codegen_elf64.h"
#include "codegen_x86_64.h"
#include "diag.h"
#include "dist_pkg.h"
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
#include "semantic.h"
#include "source.h"
#include "toolchain.h"
#include "tools.h"
#include "ak_platform.h"
#if !defined(_WIN32)
#include <dirent.h>
#include <unistd.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define AKSUM_VERSION_STR "aksum 3.0.1 (AKSUM 3.0.1 C11 standalone compiler, targets x86_64-linux / x86_64-pc-windows-gnu / x86_64-none-elf / aarch64-linux / wasm32-wasi / wasm32)"

static void print_usage(void) {
    printf("AKSUM Ge'ez Native Compiler & Development Environment\n");
    printf("Usage:\n");
    printf("  aksum new <name> [--template T]  Create a new AKSUM project (cli|lib|net|gui|sys|shared)\n");
    printf("  aksum init                       Initialize aksum.toml in current directory\n");
    printf("  aksum build [files...] [options] Compile file(s), .s/.o/.a/.so, or aksum.toml project\n");
    printf("  aksum run [file.ኣክ] [-- args]   Build and execute file or project\n");
    printf("  aksum link <objs...> -o <out>    Independent native ELF64/archive linker\n");
    printf("  aksum ar <out.a> <objs...>       Create static archive (.a)\n");
    printf("  aksum os <subcmd> [options]      OS kernel workspace builder, ISO image, & QEMU runner\n");
    printf("  aksum test [path] [options]      Discover and run AKSUM tests\n");
    printf("  aksum clean                      Remove target/ and build caches\n");
    printf("  aksum check <file.ኣክ>           Typecheck and verify without emitting\n");
    printf("  aksum lint [path] [--strict]     Lint diagnostics & formatting checks\n");
    printf("  aksum fmt <file.ኣክ> [-w]        Format AKSUM source code\n");
    printf("  aksum target <list|show|info> [triple] Inspect supported native & LLVM targets\n");
    printf("  aksum pkg <subcmd> ...           Package manager (.akpkg); aliases: install, update, package, publish, add, remove\n");
    printf("  aksum package [--app]            Build .akpkg library OR self-contained app bundle (--app)\n");
    printf("  aksum install [--bundle f]       Install project dependencies OR verified app bundle\n");
    printf("  aksum publish [--bundle f]       Publish package OR signed app bundle release\n");
    printf("  aksum doc [path] [-o dir]        Generate Markdown + HTML API docs\n");
    printf("  aksum debug <exe> [-- args]      Interactive ptrace native debugger\n");
    printf("  aksum dap                        Start Debug Adapter Protocol (DAP) server\n");
    printf("  aksum prof <exe|file.ኣክ>        Statistical PC + rusage native profiler\n");
    printf("  aksum lsp                        Start JSON-RPC 2.0 Language Server\n");
    printf("  aksum doctor [--json]            Inspect compiler, runtime, stdlib, PATH, permissions, & deps\n");
    printf("  aksum setup [--add-path]         Initialize user AKSUM config & shell environment\n");
    printf("  aksum update [--self|--check]    Update dependencies or verify AKSUM installation upgrades\n");
    printf("  aksum uninstall [--yes]          Cleanly remove installed AKSUM files\n");
    printf("  aksum version                    Show compiler version\n");
    printf("\nBuild & Link Options:\n");
    printf("  -o <output>                      Output binary/object/library path\n");
    printf("  -c | --emit-obj | --emit=obj     Emit relocatable ELF64 object (.o)\n");
    printf("  --emit=<obj|elf|asm|llvm|ir|shared|lib> Select output artifact format\n");
    printf("  --shared                         Emit shared library (.so, ET_DYN)\n");
    printf("  --lib                            Emit static archive library (.a)\n");
    printf("  --freestanding                   No AKSUM runtime startup or libc linkage\n");
    printf("  --no-stdlib                      Disable standard library auto-resolution\n");
    printf("  --target <triple>                Target (x86_64-linux, x86_64-pc-windows-gnu, x86_64-none-elf, x86_64-aksum-os, aarch64-linux, wasm32-wasi, wasm32)\n");
    printf("  --entry <sym> | -e <sym>         Override ELF entry point symbol\n");
    printf("  -T <file> | --linker-script <f>  Use custom GNU LD linker script\n");
    printf("  --stack-size <bytes>             Set __stack_size / stack allocation (supports K/M suffix)\n");
    printf("  --backend <native|llvm>          Select codegen backend (default: native)\n");
    printf("  --soname <name>                  Set DT_SONAME for shared library\n");
    printf("  --emit-header <file.h>           Emit C header for @export / @repr(C) decls\n");
    printf("  -l<lib>                          Link shared library (e.g. -lc, -lm, -ldl)\n");
    printf("  -L<dir>                          Add shared library search directory\n");
    printf("  -O0|-O1|-O2|-O3|-Os|-Oz          Optimization level (default -O2)\n");
    printf("  --profile <debug|release>        Select debug (-O0) or release (-O2) profile\n");
    printf("  --debug | --release              Debug (-O0) or Release (-O2) profile\n");
    printf("  -f, --force                      Bypass incremental build cache\n");
    printf("  --offline                        Enforce offline build/package resolution\n");
    printf("  -j <n>, --jobs <n>               Parallel worker hint\n");
    printf("  -I <dir> | --std-dir <dir>       Extra module / stdlib search paths\n");
    printf("  --emit-ir | --emit-asm           Dump IR or assembly\n");
    printf("  --emit-llvm                      Emit typed LLVM IR (.ll) via backend interface\n");
    printf("  --emit-arm64-elf-experimental    Emit AArch64 ELF64 binary\n");
    printf("  --dump-tokens | --dump-ast       Dump lexer tokens or parsed AST\n");
}

static bool file_exists_here(const char *path) {
    struct stat st;
    return path && stat(path, &st) == 0;
}

static bool has_ext(const char *s, const char *ext) {
    if (!s || !ext) return false;
    size_t ls = strlen(s), le = strlen(ext);
    return ls >= le && strcmp(s + ls - le, ext) == 0;
}

static bool is_ak_source(const char *path) {
    return has_ext(path, ".ኣክ") || has_ext(path, ".ak") || has_ext(path, ".aks") || has_ext(path, ".aksum") || has_ext(path, ".አክ");
}

static bool is_asm_source(const char *path) {
    return has_ext(path, ".s") || has_ext(path, ".S");
}

static uint64_t parse_size_arg(const char *s) {
    if (!s || !s[0]) return 0;
    char *endp = NULL;
    unsigned long long v = strtoull(s, &endp, 0);
    if (endp && (*endp == 'k' || *endp == 'K')) v *= 1024ULL;
    else if (endp && (*endp == 'm' || *endp == 'M')) v *= 1024ULL * 1024ULL;
    else if (endp && (*endp == 'g' || *endp == 'G')) v *= 1024ULL * 1024ULL * 1024ULL;
    return (uint64_t)v;
}

static const char *resolve_manifest_entry_or_default(const AksumManifest *m) {
    if (m && m->entry && m->entry[0]) return m->entry;
    if (file_exists_here("src/main.ኣክ")) return "src/main.ኣክ";
    if (file_exists_here("src/main.ak")) return "src/main.ak";
    return "src/main.ኣክ";
}

static void default_output_name(const char *input_path, const char *suffix, char *out_buf, size_t out_sz) {
    const char *slash = ak_last_path_sep(input_path);
    const char *base = slash ? slash + 1 : input_path;
    size_t len = strlen(base);
    if (len > 7 && strcmp(base + len - 7, ".ኣክ") == 0) {
        len -= 7;
    } else if (len > 3 && strcmp(base + len - 3, ".ak") == 0) {
        len -= 3;
    } else if (len > 4 && strcmp(base + len - 4, ".aks") == 0) {
        len -= 4;
    } else if (len > 6 && strcmp(base + len - 6, ".aksum") == 0) {
        len -= 6;
    } else if (len > 7 && strcmp(base + len - 7, ".አክ") == 0) {
        len -= 7;
    }
    if (len == 0) {
        snprintf(out_buf, out_sz, "%s", (suffix && suffix[0]) ? "out" : "a.out");
        return;
    }
    if (len >= out_sz) len = out_sz - 1;
    char stem[512];
    size_t slen = len < sizeof(stem) - 1 ? len : sizeof(stem) - 1;
    memcpy(stem, base, slen);
    stem[slen] = '\0';
    if (suffix && strcmp(suffix, ".so") == 0) {
        snprintf(out_buf, out_sz, "lib%s.so", stem);
    } else if (suffix && strcmp(suffix, ".a") == 0) {
        snprintf(out_buf, out_sz, "lib%s.a", stem);
    } else if (suffix && suffix[0]) {
        snprintf(out_buf, out_sz, "%s%s", stem, suffix);
    } else {
        snprintf(out_buf, out_sz, "%s", stem);
    }
}

typedef struct {
    bool dump_tokens;
    bool dump_ast;
    bool emit_ir;
    bool emit_asm;
    bool emit_llvm;
    bool emit_arm64_experimental;
    bool emit_obj;
    bool emit_elf;
    bool emit_shared;
    bool emit_static_lib;
    bool freestanding;
    bool no_runtime;
    bool no_stdlib;
    int opt_level;
    bool opt_explicit;
    bool opt_size;
    bool force_rebuild;
    bool offline;
    int jobs;
    const char *std_dir;
    const char *target;
    const char *entry_symbol;
    const char *linker_script;
    uint64_t stack_size;
    AksumBackendKind backend;
    const char *soname;
    const char *emit_header_path;
    const char *extra_dirs[32];
    size_t extra_dir_count;
    const char *shared_libs[32];
    size_t shared_lib_count;
    const char *lib_dirs[32];
    size_t lib_dir_count;
    const char *extra_inputs[64];
    size_t extra_input_count;
} CompileFlags;

static bool validate_supported_target(const char *t) {
    if (!t || !t[0]) return true;
    AksumTargetInfo info = {0};
    if (aksum_resolve_target(t, &info) && info.native_supported) {
        return true;
    }
    fprintf(stderr,
            "error [target]: Unsupported target '%s'. "
            "Supported native targets: x86_64-linux-gnu, x86_64-pc-windows-gnu, x86_64-none-elf, x86_64-aksum-os, aarch64-linux-gnu, wasm32-wasi, wasm32.\n",
            t);
    return false;
}

static AksumTargetArch resolve_effective_target_arch(const char *t, bool arm64_exp) {
    if (arm64_exp) return AK_TARGET_AARCH64_LINUX;
    if (t && t[0]) {
        AksumTargetInfo info = {0};
        if (aksum_resolve_target(t, &info)) return info.arch;
    }
#if defined(_WIN32)
    return AK_TARGET_X86_64_WINDOWS;
#else
    return AK_TARGET_X86_64_LINUX;
#endif
}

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

    char entry_dir[4096] = "";
    if (input_path && input_path[0]) {
        char *rp = realpath(input_path, NULL);
        const char *src_p = rp ? rp : input_path;
        snprintf(entry_dir, sizeof(entry_dir), "%s", src_p);
        char *sl = strrchr(entry_dir, '/');
        if (sl) {
            if (sl == entry_dir) entry_dir[1] = '\0';
            else *sl = '\0';
        } else {
            snprintf(entry_dir, sizeof(entry_dir), ".");
        }
        free(rp);
    }

    AksumTargetArch eff_arch = resolve_effective_target_arch(flags ? flags->target : NULL,
                                                             flags && flags->emit_arm64_experimental);
    bool is_bare_metal = (eff_arch == AK_TARGET_X86_64_NONE_ELF);
    bool is_os_user = (eff_arch == AK_TARGET_X86_64_AKSUM_OS);

    ModuleSearchConfig mcfg = {0};
    mcfg.project_root = inferred_root;
    mcfg.entry_dir = entry_dir[0] ? entry_dir : NULL;
    mcfg.workspace_root = getenv("AKSUM_WORKSPACE_ROOT");
    mcfg.bare_metal = is_bare_metal || is_os_user;
    if (flags) {
        mcfg.std_dir = flags->std_dir;
        mcfg.extra_dirs = flags->extra_dirs;
        mcfg.extra_dir_count = flags->extra_dir_count;
        mcfg.no_stdlib = flags->no_stdlib || is_os_user;
    } else if (is_os_user) {
        mcfg.no_stdlib = true;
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
    SemanticOpts sopts = {0};
    sopts.freestanding = (flags && flags->freestanding) || is_bare_metal || is_os_user;
    sopts.no_stdlib = (flags && flags->no_stdlib) || is_os_user;
    sopts.is_bare_metal = is_bare_metal;
    if (!semantic_analyze_with_opts(program, &sctx, &sopts, diags) || diag_has_errors(diags)) {
        semantic_context_free(&sctx);
        ast_free(program);
        return false;
    }

    if (flags && flags->emit_header_path && flags->emit_header_path[0]) {
        if (!codegen_emit_c_header(program, flags->emit_header_path, diags)) {
            semantic_context_free(&sctx);
            ast_free(program);
            return false;
        }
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

    if (input_path && input_path[0]) {
        free(mod->source_file);
        mod->source_file = ak_strdup(input_path);
    }

    int opt_lvl = flags ? flags->opt_level : 2;
    bool opt_sz = flags ? flags->opt_size : false;
    bool keep_ssa = flags && (flags->emit_llvm || flags->backend == AK_BACKEND_LLVM);
    if (opt_lvl > 0 || keep_ssa) {
        ir_optimize_ssa(mod, opt_lvl, opt_sz, keep_ssa);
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

static void lint_one_file(const char *path, const char *std_dir, bool strict, int *files_checked, int *warn_cnt, int *err_cnt) {
    (*files_checked)++;
    DiagList diags;
    diag_list_init(&diags);
    AksumSource src = {0};
    if (!source_load_file(path, &src, &diags)) {
        diag_print_all(&diags, path);
        (*err_cnt)++;
        diag_list_free(&diags);
        return;
    }
    TokenList tokens = {0};
    char *norm_buf = NULL;
    if (!lexer_tokenize(src.data, src.length, &tokens, &diags, &norm_buf) || diag_has_errors(&diags)) {
        diag_print_all(&diags, path);
        (*err_cnt)++;
        token_list_free(&tokens);
        free(norm_buf);
        source_free(&src);
        diag_list_free(&diags);
        return;
    }
    ASTNode *program = parser_parse(&tokens, &diags);
    bool formatted_differs = false;
    if (program && !diag_has_errors(&diags)) {
        char *formatted = aksum_format_ast(program);
        if (formatted && strcmp(src.data, formatted) != 0) {
            formatted_differs = true;
        }
        free(formatted);
    }
    ast_free(program);
    token_list_free(&tokens);
    free(norm_buf);
    source_free(&src);

    if (!diag_has_errors(&diags)) {
        CompileFlags lflags = {0};
        lflags.std_dir = std_dir;
        compile_frontend_to_ir(path, NULL, &lflags, &diags, NULL);
    }
    for (size_t i = 0; i < diags.count; i++) {
        if (diags.items[i].severity == DIAG_ERROR) (*err_cnt)++;
        else (*warn_cnt)++;
    }
    if (diags.count > 0) diag_print_all(&diags, path);

    if (formatted_differs) {
        fprintf(stderr, "%s: warning [lint/fmt]: file differs from canonical 'aksum fmt' style\n", path);
        (*warn_cnt)++;
        if (strict) (*err_cnt)++;
    }

    diag_list_free(&diags);
}

static void lint_walk_path(const char *path, const char *std_dir, bool strict, int *files_checked, int *warn_cnt, int *err_cnt, int depth) {
    struct stat st;
    if (!path || stat(path, &st) != 0 || depth > 8) return;
    if (S_ISREG(st.st_mode)) {
        if (is_ak_source(path)) lint_one_file(path, std_dir, strict, files_checked, warn_cnt, err_cnt);
        return;
    }
    if (!S_ISDIR(st.st_mode)) return;
    DIR *dp = opendir(path);
    if (!dp) return;
    struct dirent *ent;
    while ((ent = readdir(dp)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (strcmp(ent->d_name, ".git") == 0 || strcmp(ent->d_name, "target") == 0 ||
            strcmp(ent->d_name, "node_modules") == 0 || strcmp(ent->d_name, "build") == 0 ||
            strcmp(ent->d_name, "dist") == 0 || strcmp(ent->d_name, ".aksum") == 0) continue;
        char full[4096];
        snprintf(full, sizeof(full), "%s/%s", path, ent->d_name);
        lint_walk_path(full, std_dir, strict, files_checked, warn_cnt, err_cnt, depth + 1);
    }
    closedir(dp);
}

static int cmd_lint(int argc, char **argv) {
    bool strict = false;
    const char *std_dir = NULL;
    const char *paths[32];
    size_t path_cnt = 0;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--strict") == 0) strict = true;
        else if (strcmp(argv[i], "--std-dir") == 0 && i + 1 < argc) std_dir = argv[++i];
        else if (strncmp(argv[i], "--std-dir=", 10) == 0) std_dir = argv[i] + 10;
        else if (argv[i][0] == '-') {
            fprintf(stderr, "Usage: aksum lint [path...] [--strict] [--std-dir <dir>]\n");
            return 1;
        } else if (path_cnt < 32) {
            paths[path_cnt++] = argv[i];
        }
    }
    int checked = 0, warnings = 0, errors = 0;
    if (path_cnt == 0) {
        if (file_exists_here("src")) lint_walk_path("src", std_dir, strict, &checked, &warnings, &errors, 0);
        else lint_walk_path(".", std_dir, strict, &checked, &warnings, &errors, 0);
    } else {
        for (size_t i = 0; i < path_cnt; i++) {
            lint_walk_path(paths[i], std_dir, strict, &checked, &warnings, &errors, 0);
        }
    }
    printf("aksum lint: checked %d file(s), %d warning(s), %d error(s)\n", checked, warnings, errors);
    return errors > 0 ? 1 : 0;
}

static int cmd_target(int argc, char **argv) {
    const char *sub = argc >= 3 ? argv[2] : "list";
    if (strcmp(sub, "list") == 0) {
        printf("Supported AKSUM targets:\n");
#if defined(_WIN32)
        printf("  x86_64-pc-windows-gnu (default on Windows, native PE32+ x64 + IAT + .reloc)\n");
        printf("  x86_64-linux-gnu      (native ELF64 + DWARF-4, LLVM IR backend)\n");
#else
        printf("  x86_64-linux-gnu      (default on Linux, native ELF64 + DWARF-4, LLVM IR backend)\n");
        printf("  x86_64-pc-windows-gnu (native PE32+ x64 executable + IAT + .reloc)\n");
#endif
        printf("  x86_64-none-elf       (bare-metal x86-64 ELF64 kernel/OS target, freestanding, custom linker script)\n");
        printf("  x86_64-aksum-os       (AKSUM OS Ring-3 ELF64 userspace target, static, no host Linux runtime)\n");
        printf("  aarch64-linux-gnu     (native AArch64 ELF64 ET_REL/ET_EXEC, LLVM IR backend)\n");
        printf("  wasm32-wasi           (native WebAssembly 1.0 + WASI preview1 binary)\n");
        printf("  wasm32                (native standalone WebAssembly 1.0 library/browser module)\n");
        printf("Supported backends:\n");
        printf("  native  (default standalone machine code / PE32+ / WASM generator & ELF64 linker)\n");
        printf("  llvm    (typed LLVM IR lowering + llc/clang compilation)\n");
        return 0;
    }
    if (strcmp(sub, "show") == 0 || strcmp(sub, "info") == 0) {
#if defined(_WIN32)
        const char *spec = argc >= 4 ? argv[3] : "x86_64-pc-windows-gnu";
#else
        const char *spec = argc >= 4 ? argv[3] : "x86_64-linux-gnu";
#endif
        AksumTargetInfo info = {0};
        if (!aksum_resolve_target(spec, &info) || !info.native_supported) {
            fprintf(stderr, "Unsupported target '%s'. Run 'aksum target list'.\n", spec);
            return 1;
        }
        bool is_wasm = (info.arch == AK_TARGET_WASM32_WASI || info.arch == AK_TARGET_WASM32);
        bool is_bm = (info.arch == AK_TARGET_X86_64_NONE_ELF || info.arch == AK_TARGET_X86_64_AKSUM_OS);
        bool is_win = (info.arch == AK_TARGET_X86_64_WINDOWS);
        printf("target: %s\n", info.canonical_triple);
        printf("llvm_triple: %s\n", info.llvm_triple);
        printf("llvm_datalayout: %s\n", info.llvm_datalayout ? info.llvm_datalayout : "");
        printf("pointer_width: %d\n", info.pointer_size * 8);
        printf("endianness: little\n");
        printf("object_format: %s\n", is_wasm ? "WASM" : (is_win ? "PE32+" : "ELF64"));
        printf("dwarf_version: %s\n",
               (info.arch == AK_TARGET_X86_64_LINUX || is_bm) ? "DWARF-4" :
               (is_wasm ? "WASM-name" : "none"));
        printf("freestanding: %s\n", is_bm ? "default" : "optional");
        printf("backends: native, llvm\n");
        printf("native_backend: supported\n");
        return 0;
    }
    fprintf(stderr, "Usage: aksum target <list|show|info> [triple]\n");
    return 1;
}

static CodegenBuildOpts build_opts_from_flags(const CompileFlags *flags,
                                              bool is_bare_metal,
                                              const char *const *extra_inputs,
                                              size_t extra_input_count) {
    CodegenBuildOpts opts = {0};
    opts.bare_metal = is_bare_metal;
    if (flags) {
        opts.freestanding = flags->freestanding || is_bare_metal;
        opts.emit_obj = flags->emit_obj;
        opts.emit_shared = flags->emit_shared;
        opts.emit_static_lib = flags->emit_static_lib;
        opts.shared_libs = flags->shared_libs;
        opts.shared_lib_count = flags->shared_lib_count;
        opts.lib_dirs = flags->lib_dirs;
        opts.lib_dir_count = flags->lib_dir_count;
        opts.soname = flags->soname;
        opts.entry_symbol = flags->entry_symbol;
        opts.linker_script = flags->linker_script;
        opts.stack_size = flags->stack_size;
    }
    opts.extra_inputs = extra_inputs;
    opts.extra_input_count = extra_input_count;
    return opts;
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

    AksumTargetArch target_arch = resolve_effective_target_arch(flags ? flags->target : NULL,
                                                              flags && flags->emit_arm64_experimental);
    bool is_arm64 = (target_arch == AK_TARGET_AARCH64_LINUX || target_arch == AK_TARGET_AARCH64_EXPERIMENTAL);
    bool is_wasm = (target_arch == AK_TARGET_WASM32_WASI || target_arch == AK_TARGET_WASM32);
    bool is_bare_metal = (target_arch == AK_TARGET_X86_64_NONE_ELF || target_arch == AK_TARGET_X86_64_AKSUM_OS);
    bool eff_freestanding = (flags && flags->freestanding) || is_bare_metal;

    /* Separate extra .ak sources, .s/.S assembly files, and .o/.a inputs */
    const char *ak_extras[32];
    size_t ak_extra_cnt = 0;
    const char *asm_extras[32];
    size_t asm_extra_cnt = 0;
    const char *bin_extras[64];
    size_t bin_extra_cnt = 0;
    if (flags) {
        for (size_t i = 0; i < flags->extra_input_count; i++) {
            const char *p = flags->extra_inputs[i];
            if (is_ak_source(p)) {
                if (ak_extra_cnt < 32) ak_extras[ak_extra_cnt++] = p;
            } else if (is_asm_source(p)) {
                if (asm_extra_cnt < 32) asm_extras[asm_extra_cnt++] = p;
            } else {
                if (bin_extra_cnt < 64) bin_extras[bin_extra_cnt++] = p;
            }
        }
    }

    bool is_win = (target_arch == AK_TARGET_X86_64_WINDOWS);
    char exe_path[4096];
    char tmp_dir[256] = {0};
    const char *out_suffix = flags->emit_llvm ? ".ll" :
                             flags->emit_arm64_experimental ? ".arm64" :
                             is_wasm ? ".wasm" :
                             flags->emit_obj ? ".o" :
                             flags->emit_shared ? ".so" :
                             flags->emit_static_lib ? ".a" :
                             (flags->emit_elf || is_bare_metal) ? ".elf" :
                             is_win ? ".exe" : NULL;

    if (run_after_build) {
        if (!toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags)) {
            diag_print_all(&diags, input_path);
            diag_list_free(&diags);
            return 1;
        }
        snprintf(exe_path, sizeof(exe_path), "%s/prog%s", tmp_dir, is_win ? ".exe" : "");
    } else if (output_path) {
        snprintf(exe_path, sizeof(exe_path), "%s", output_path);
    } else {
        default_output_name(input_path, out_suffix, exe_path, sizeof(exe_path));
    }

    /* Compile extra .ak source files and .s assembly files to temp .o files */
    char extra_obj_dir[256] = {0};
    char extra_obj_paths[64][320];
    size_t extra_obj_total = 0;
    if (ak_extra_cnt > 0 || asm_extra_cnt > 0) {
        if (!toolchain_make_temp_dir(extra_obj_dir, sizeof(extra_obj_dir), &diags)) {
            diag_print_all(&diags, input_path);
            diag_list_free(&diags);
            return 1;
        }
        for (size_t i = 0; i < ak_extra_cnt; i++) {
            IRModule *em = NULL;
            if (!compile_frontend_to_ir(ak_extras[i], NULL, flags, &diags, &em)) {
                diag_print_all(&diags, ak_extras[i]);
                diag_list_free(&diags);
                return 1;
            }
            snprintf(extra_obj_paths[extra_obj_total], sizeof(extra_obj_paths[0]), "%s/extra_%zu.o", extra_obj_dir, extra_obj_total);
            ElfObj obj;
            bool ok_obj = (is_arm64
                           ? codegen_arm64_build_module_obj(em, &obj, eff_freestanding, &diags)
                           : codegen_elf64_build_module_obj_with_opts(em, &obj, eff_freestanding, is_bare_metal, &diags)) &&
                          elf_obj_write_rel(extra_obj_paths[extra_obj_total], &obj, &diags);
            elf_obj_free(&obj);
            ir_module_free(em);
            if (!ok_obj) {
                const char *ptrs[64];
                for (size_t k = 0; k < extra_obj_total; k++) ptrs[k] = extra_obj_paths[k];
                toolchain_cleanup_temp_dir(extra_obj_dir, ptrs, extra_obj_total);
                diag_print_all(&diags, ak_extras[i]);
                diag_list_free(&diags);
                return 1;
            }
            if (bin_extra_cnt < 64) bin_extras[bin_extra_cnt++] = extra_obj_paths[extra_obj_total];
            extra_obj_total++;
        }
        for (size_t i = 0; i < asm_extra_cnt; i++) {
            snprintf(extra_obj_paths[extra_obj_total], sizeof(extra_obj_paths[0]), "%s/asm_%zu.o", extra_obj_dir, i);
            if (!toolchain_assemble_s(asm_extras[i], extra_obj_paths[extra_obj_total], &diags)) {
                const char *ptrs[64];
                for (size_t k = 0; k < extra_obj_total; k++) ptrs[k] = extra_obj_paths[k];
                toolchain_cleanup_temp_dir(extra_obj_dir, ptrs, extra_obj_total);
                diag_print_all(&diags, asm_extras[i]);
                diag_list_free(&diags);
                return 1;
            }
            if (bin_extra_cnt < 64) bin_extras[bin_extra_cnt++] = extra_obj_paths[extra_obj_total];
            extra_obj_total++;
        }
    }

    IRModule *mod = NULL;
    if (!compile_frontend_to_ir(input_path, NULL, flags, &diags, &mod)) {
        if (extra_obj_dir[0]) {
            const char *ptrs[64];
            for (size_t i = 0; i < extra_obj_total; i++) ptrs[i] = extra_obj_paths[i];
            toolchain_cleanup_temp_dir(extra_obj_dir, ptrs, extra_obj_total);
        }
        diag_print_all(&diags, input_path);
        diag_list_free(&diags);
        return 1;
    }
    CodegenBuildOpts opts = build_opts_from_flags(flags, is_bare_metal, bin_extras, bin_extra_cnt);
    AksumBackendCompileRequest req = {
        .mod = mod,
        .target = target_arch,
        .backend = flags ? flags->backend : AK_BACKEND_NATIVE,
        .out_path = exe_path,
        .emit_llvm = flags && flags->emit_llvm,
        .emit_asm = flags && flags->emit_asm,
        .run_after_build = run_after_build,
        .opt_level = flags ? flags->opt_level : 2,
        .build_opts = &opts
    };
    bool built = aksum_backend_compile(&req, &diags);
    ir_module_free(mod);

    if (extra_obj_dir[0]) {
        const char *ptrs[64];
        for (size_t i = 0; i < extra_obj_total; i++) ptrs[i] = extra_obj_paths[i];
        toolchain_cleanup_temp_dir(extra_obj_dir, ptrs, extra_obj_total);
    }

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

    if (m.workspace_count > 0 && !run_after_build) {
        char orig_cwd[4096];
        if (!getcwd(orig_cwd, sizeof(orig_cwd))) {
            manifest_free(&m);
            diag_list_free(&diags);
            return 1;
        }
        int overall = 0;
        for (size_t wi = 0; wi < m.workspace_count; wi++) {
            const char *mem = m.workspace_members[wi];
            printf("==> Workspace member: %s\n", mem);
            if (chdir(mem) != 0) {
                fprintf(stderr, "Error: cannot enter workspace member '%s'\n", mem);
                overall = 1;
                break;
            }
            CompileFlags member_flags = *flags;
            int rc = cmd_project_build_or_run(NULL, &member_flags, false, 0, NULL);
            if (chdir(orig_cwd) != 0 || rc != 0) {
                overall = 1;
                break;
            }
        }
        manifest_free(&m);
        diag_list_free(&diags);
        return overall;
    }

    CompileFlags eff_flags = *flags;
    flags = &eff_flags;
    if (!flags->opt_explicit) {
        flags->opt_level = m.opt_level;
        flags->opt_size = m.opt_size;
    }
    const char *eff_target = (flags->target && flags->target[0]) ? flags->target : m.target;
    if (!validate_supported_target(eff_target)) {
        manifest_free(&m);
        diag_list_free(&diags);
        return 1;
    }
    if (m.freestanding) {
        flags->freestanding = true;
    }
    if (m.no_stdlib) {
        flags->no_stdlib = true;
    }
    if ((!flags->target || !flags->target[0]) && eff_target && eff_target[0]) {
        flags->target = eff_target;
    }
    if ((!flags->linker_script || !flags->linker_script[0]) && m.linker_script && m.linker_script[0]) {
        flags->linker_script = m.linker_script;
    }
    if ((!flags->entry_symbol || !flags->entry_symbol[0]) && m.entry_symbol && m.entry_symbol[0]) {
        flags->entry_symbol = m.entry_symbol;
    }
    if (flags->stack_size == 0 && m.stack_size > 0) {
        flags->stack_size = m.stack_size;
    }

    AksumTargetArch target_arch = resolve_effective_target_arch(eff_target, flags->emit_arm64_experimental);
    bool is_arm64 = (target_arch == AK_TARGET_AARCH64_LINUX || target_arch == AK_TARGET_AARCH64_EXPERIMENTAL);
    bool is_wasm = (target_arch == AK_TARGET_WASM32_WASI || target_arch == AK_TARGET_WASM32);
    bool is_bare_metal = (target_arch == AK_TARGET_X86_64_NONE_ELF || target_arch == AK_TARGET_X86_64_AKSUM_OS);
    if (is_bare_metal) flags->freestanding = true;

    const char *entry = resolve_manifest_entry_or_default(&m);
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

    bool is_win = (target_arch == AK_TARGET_X86_64_WINDOWS);
    if (is_wasm && (!output_path || !output_path[0])) {
        size_t elen = strlen(exe_path);
        if (elen + 6 < sizeof(exe_path)) {
            memcpy(exe_path + elen, ".wasm", 6);
        }
    } else if ((flags->emit_elf || is_bare_metal) && !flags->emit_obj && !flags->emit_shared &&
               !flags->emit_static_lib && !flags->emit_llvm && (!output_path || !output_path[0])) {
        size_t elen = strlen(exe_path);
        if (elen + 5 < sizeof(exe_path)) {
            memcpy(exe_path + elen, ".elf", 5);
        }
    } else if (is_win && !flags->emit_obj && !flags->emit_shared &&
               !flags->emit_static_lib && !flags->emit_llvm && (!output_path || !output_path[0])) {
        size_t elen = strlen(exe_path);
        if (elen + 5 < sizeof(exe_path)) {
            memcpy(exe_path + elen, ".exe", 5);
        }
    }

    ProjectCacheOpts copts = {0};
    copts.opt_level = flags->opt_level;
    copts.opt_size = flags->opt_size;
    copts.freestanding = flags->freestanding;
    copts.no_stdlib = flags->no_stdlib;
    copts.target = eff_target;
    copts.linker_script = flags->linker_script;
    copts.entry_symbol = flags->entry_symbol;
    copts.stack_size = flags->stack_size;
    copts.compiler_version = AKSUM_VERSION_STR;
    copts.std_dir = flags->std_dir;
    copts.extra_dirs = flags->extra_dirs;
    copts.extra_dir_count = flags->extra_dir_count;

    bool custom_output_kind = flags->emit_obj || flags->emit_shared || flags->emit_static_lib ||
                              flags->emit_llvm || flags->emit_arm64_experimental ||
                              flags->backend != AK_BACKEND_NATIVE || is_arm64 || is_wasm || is_win ||
                              flags->extra_input_count > 0 ||
                              flags->shared_lib_count > 0 || flags->emit_header_path != NULL;
    bool need_diag_emit = flags->emit_ir || flags->emit_asm || flags->dump_tokens || flags->dump_ast;
    bool fresh = !flags->force_rebuild && !need_diag_emit && !custom_output_kind &&
                 project_cache_is_fresh_ex(".", entry, exe_path, &copts);

    if (fresh) {
        if (!run_after_build) {
            printf("Up-to-date: %s (%s)\n", exe_path, profile);
        }
    } else {
        /* Assemble any .s/.S extra inputs passed via CLI or listed in aksum.toml [build].asm_sources */
        const char *proj_extras[64];
        size_t proj_extra_cnt = 0;
        char asm_obj_dir[256] = {0};
        char asm_obj_paths[32][320];
        size_t asm_obj_cnt = 0;
        const char *combined_extras[64];
        size_t combined_cnt = 0;
        for (size_t i = 0; i < flags->extra_input_count && combined_cnt < 64; i++) {
            combined_extras[combined_cnt++] = flags->extra_inputs[i];
        }
        for (size_t i = 0; i < m.asm_source_count && combined_cnt < 64; i++) {
            bool dup = false;
            for (size_t j = 0; j < combined_cnt; j++) {
                if (strcmp(combined_extras[j], m.asm_sources[i]) == 0) { dup = true; break; }
            }
            if (!dup) combined_extras[combined_cnt++] = m.asm_sources[i];
        }
        for (size_t i = 0; i < combined_cnt; i++) {
            const char *p = combined_extras[i];
            if (is_asm_source(p)) {
                if (!asm_obj_dir[0]) {
                    if (!toolchain_make_temp_dir(asm_obj_dir, sizeof(asm_obj_dir), &diags)) {
                        diag_print_all(&diags, entry);
                        manifest_free(&m);
                        diag_list_free(&diags);
                        return 1;
                    }
                }
                if (asm_obj_cnt < 32) {
                    snprintf(asm_obj_paths[asm_obj_cnt], sizeof(asm_obj_paths[0]), "%s/asm_%zu.o", asm_obj_dir, asm_obj_cnt);
                    if (!toolchain_assemble_s(p, asm_obj_paths[asm_obj_cnt], &diags)) {
                        const char *ptrs[32];
                        for (size_t k = 0; k < asm_obj_cnt; k++) ptrs[k] = asm_obj_paths[k];
                        toolchain_cleanup_temp_dir(asm_obj_dir, ptrs, asm_obj_cnt);
                        diag_print_all(&diags, p);
                        manifest_free(&m);
                        diag_list_free(&diags);
                        return 1;
                    }
                    if (proj_extra_cnt < 64) proj_extras[proj_extra_cnt++] = asm_obj_paths[asm_obj_cnt];
                    asm_obj_cnt++;
                }
            } else {
                if (proj_extra_cnt < 64) proj_extras[proj_extra_cnt++] = p;
            }
        }

        IRModule *mod = NULL;
        if (!compile_frontend_to_ir(entry, ".", flags, &diags, &mod)) {
            if (asm_obj_dir[0]) {
                const char *ptrs[32];
                for (size_t k = 0; k < asm_obj_cnt; k++) ptrs[k] = asm_obj_paths[k];
                toolchain_cleanup_temp_dir(asm_obj_dir, ptrs, asm_obj_cnt);
            }
            diag_print_all(&diags, entry);
            manifest_free(&m);
            diag_list_free(&diags);
            return 1;
        }
        CodegenBuildOpts opts = build_opts_from_flags(flags, is_bare_metal, proj_extras, proj_extra_cnt);
        AksumBackendCompileRequest req = {
            .mod = mod,
            .target = target_arch,
            .backend = flags->backend,
            .out_path = exe_path,
            .emit_llvm = flags->emit_llvm,
            .emit_asm = flags->emit_asm,
            .run_after_build = run_after_build,
            .opt_level = flags->opt_level,
            .build_opts = &opts
        };
        bool built = aksum_backend_compile(&req, &diags);
        ir_module_free(mod);
        if (asm_obj_dir[0]) {
            const char *ptrs[32];
            for (size_t k = 0; k < asm_obj_cnt; k++) ptrs[k] = asm_obj_paths[k];
            toolchain_cleanup_temp_dir(asm_obj_dir, ptrs, asm_obj_cnt);
        }
        if (!built) {
            diag_print_all(&diags, entry);
            manifest_free(&m);
            diag_list_free(&diags);
            return 1;
        }
        if (!custom_output_kind) {
            project_cache_record_ex(".", entry, exe_path, &copts);
        }
        if (!run_after_build) {
            printf("Built %s (%s, -O%s)\n", exe_path, profile,
                   flags->opt_size ? "s" : (flags->opt_level == 0 ? "0" : (flags->opt_level == 1 ? "1" : (flags->opt_level == 3 ? "3" : "2"))));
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

static bool is_ar_archive_path(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char hdr[8] = {0};
    size_t got = fread(hdr, 1, 8, f);
    fclose(f);
    return got == 8 && memcmp(hdr, "!<arch>\n", 8) == 0;
}

static void inspect_inputs_for_runtime(const char *const *paths, size_t count,
                                       bool *out_has_start, bool *out_needs_aksum_rt,
                                       uint16_t *out_machine) {
    *out_has_start = false;
    *out_needs_aksum_rt = false;
    if (out_machine) *out_machine = 0;
    DiagList tmp_diags;
    diag_list_init(&tmp_diags);
    for (size_t i = 0; i < count; i++) {
        if (is_ar_archive_path(paths[i])) {
            ElfObj *members = NULL;
            size_t mcnt = 0;
            if (elf_ar_read_members(paths[i], &members, &mcnt, &tmp_diags)) {
                for (size_t m = 0; m < mcnt; m++) {
                    if (out_machine && *out_machine == 0 && members[m].machine != 0) {
                        *out_machine = members[m].machine;
                    }
                    for (size_t s = 1; s < members[m].sym_count; s++) {
                        const ElfObjSym *sym = &members[m].syms[s];
                        if (sym->sec_index != AK_SHN_UNDEF && strcmp(sym->name, "_start") == 0) *out_has_start = true;
                        if (sym->sec_index == AK_SHN_UNDEF && strncmp(sym->name, "aksum_rt_", 9) == 0) *out_needs_aksum_rt = true;
                        if (sym->sec_index != AK_SHN_UNDEF &&
                            (strcmp(sym->name, "_ak_main") == 0 || strcmp(sym->name, "aksum_entry") == 0)) *out_needs_aksum_rt = true;
                    }
                    elf_obj_free(&members[m]);
                }
                free(members);
            }
        } else {
            ElfObj obj;
            if (elf_obj_read_rel_file(paths[i], &obj, &tmp_diags)) {
                if (out_machine && *out_machine == 0 && obj.machine != 0) {
                    *out_machine = obj.machine;
                }
                for (size_t s = 1; s < obj.sym_count; s++) {
                    const ElfObjSym *sym = &obj.syms[s];
                    if (sym->sec_index != AK_SHN_UNDEF && strcmp(sym->name, "_start") == 0) *out_has_start = true;
                    if (sym->sec_index == AK_SHN_UNDEF && strncmp(sym->name, "aksum_rt_", 9) == 0) *out_needs_aksum_rt = true;
                    if (sym->sec_index != AK_SHN_UNDEF &&
                        (strcmp(sym->name, "_ak_main") == 0 || strcmp(sym->name, "aksum_entry") == 0)) *out_needs_aksum_rt = true;
                }
                elf_obj_free(&obj);
            }
        }
    }
    diag_list_free(&tmp_diags);
}

static int cmd_link(int argc, char **argv) {
    const char *inputs[128];
    size_t input_cnt = 0;
    const char *shared_libs[32];
    size_t shared_lib_cnt = 0;
    const char *lib_dirs[32];
    size_t lib_dir_cnt = 0;
    const char *out_path = "a.out";
    const char *soname = NULL;
    const char *entry = "_start";
    const char *linker_script = NULL;
    uint64_t stack_size = 0;
    bool shared = false;
    bool freestanding = false;
    bool no_runtime = false;

    for (int i = 2; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(a, "--shared") == 0 || strcmp(a, "-shared") == 0) {
            shared = true;
        } else if (strcmp(a, "--freestanding") == 0) {
            freestanding = true;
        } else if (strcmp(a, "--no-runtime") == 0) {
            no_runtime = true;
        } else if (strcmp(a, "--soname") == 0 && i + 1 < argc) {
            soname = argv[++i];
        } else if ((strcmp(a, "-e") == 0 || strcmp(a, "--entry") == 0) && i + 1 < argc) {
            entry = argv[++i];
        } else if (strncmp(a, "--entry=", 8) == 0 && a[8]) {
            entry = a + 8;
        } else if ((strcmp(a, "-T") == 0 || strcmp(a, "--linker-script") == 0) && i + 1 < argc) {
            linker_script = argv[++i];
        } else if (strncmp(a, "--linker-script=", 16) == 0 && a[16]) {
            linker_script = a + 16;
        } else if (strncmp(a, "-T", 2) == 0 && a[2]) {
            linker_script = a + 2;
        } else if (strcmp(a, "--stack-size") == 0 && i + 1 < argc) {
            stack_size = parse_size_arg(argv[++i]);
        } else if (strncmp(a, "--stack-size=", 13) == 0 && a[13]) {
            stack_size = parse_size_arg(a + 13);
        } else if (strcmp(a, "-l") == 0 && i + 1 < argc) {
            if (shared_lib_cnt < 32) shared_libs[shared_lib_cnt++] = argv[++i];
            else i++;
        } else if (strncmp(a, "-l", 2) == 0 && a[2]) {
            if (shared_lib_cnt < 32) shared_libs[shared_lib_cnt++] = a + 2;
        } else if (strcmp(a, "-L") == 0 && i + 1 < argc) {
            if (lib_dir_cnt < 32) lib_dirs[lib_dir_cnt++] = argv[++i];
            else i++;
        } else if (strncmp(a, "-L", 2) == 0 && a[2]) {
            if (lib_dir_cnt < 32) lib_dirs[lib_dir_cnt++] = a + 2;
        } else if (a[0] == '-') {
            fprintf(stderr, "Unknown link option: %s\n", a);
            return 1;
        } else if (has_ext(a, ".so") || strstr(a, ".so.") != NULL) {
            if (shared_lib_cnt < 32) shared_libs[shared_lib_cnt++] = a;
        } else {
            if (input_cnt < 128) inputs[input_cnt++] = a;
        }
    }

    if (input_cnt == 0) {
        fprintf(stderr, "Usage: aksum link <obj1.o> [obj2.o ...] -o <output> [--shared] [--freestanding] [-T <script>] [-e <entry>] [-l<lib>] [-L<dir>]\n");
        return 1;
    }

    DiagList diags;
    diag_list_init(&diags);

    /* Assemble any .s/.S inputs before inspection & linking */
    char asm_tmp_dir[256] = {0};
    char asm_tmp_objs[32][320];
    size_t asm_tmp_cnt = 0;
    const char *resolved_inputs[128];
    for (size_t i = 0; i < input_cnt; i++) {
        if (is_asm_source(inputs[i])) {
            if (!asm_tmp_dir[0]) {
                if (!toolchain_make_temp_dir(asm_tmp_dir, sizeof(asm_tmp_dir), &diags)) {
                    diag_print_all(&diags, inputs[i]);
                    diag_list_free(&diags);
                    return 1;
                }
            }
            if (asm_tmp_cnt >= 32) {
                diag_add(&diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0, "Too many .s inputs in aksum link");
                break;
            }
            snprintf(asm_tmp_objs[asm_tmp_cnt], sizeof(asm_tmp_objs[0]), "%s/link_asm_%zu.o", asm_tmp_dir, asm_tmp_cnt);
            if (!toolchain_assemble_s(inputs[i], asm_tmp_objs[asm_tmp_cnt], &diags)) {
                const char *ptrs[32];
                for (size_t k = 0; k < asm_tmp_cnt; k++) ptrs[k] = asm_tmp_objs[k];
                toolchain_cleanup_temp_dir(asm_tmp_dir, ptrs, asm_tmp_cnt);
                diag_print_all(&diags, inputs[i]);
                diag_list_free(&diags);
                return 1;
            }
            resolved_inputs[i] = asm_tmp_objs[asm_tmp_cnt++];
        } else {
            resolved_inputs[i] = inputs[i];
        }
    }

    bool has_start = false, needs_rt = false;
    uint16_t detected_machine = 0;
    inspect_inputs_for_runtime(resolved_inputs, input_cnt, &has_start, &needs_rt, &detected_machine);

    ElfObj rt_obj;
    bool include_rt = (!freestanding && !no_runtime && (needs_rt || (!shared && !has_start)));
    const ElfObj *mem_objs[1];
    size_t mem_cnt = 0;
    if (include_rt) {
        bool emit_start = (!shared && !has_start);
        bool ok_rt = (detected_machine == AK_EM_AARCH64)
                     ? codegen_arm64_build_runtime_obj(&rt_obj, emit_start, &diags)
                     : codegen_elf64_build_runtime_obj(&rt_obj, emit_start, &diags);
        if (!ok_rt) {
            if (asm_tmp_dir[0]) {
                const char *ptrs[32];
                for (size_t k = 0; k < asm_tmp_cnt; k++) ptrs[k] = asm_tmp_objs[k];
                toolchain_cleanup_temp_dir(asm_tmp_dir, ptrs, asm_tmp_cnt);
            }
            diag_print_all(&diags, "aksum link");
            diag_list_free(&diags);
            return 1;
        }
        mem_objs[0] = &rt_obj;
        mem_cnt = 1;
    }

    LinkConfig cfg = {0};
    cfg.mem_objs = mem_objs;
    cfg.mem_obj_count = mem_cnt;
    cfg.input_paths = resolved_inputs;
    cfg.input_path_count = input_cnt;
    cfg.shared_libs = shared_libs;
    cfg.shared_lib_count = shared_lib_cnt;
    cfg.lib_dirs = lib_dirs;
    cfg.lib_dir_count = lib_dir_cnt;
    cfg.output_path = out_path;
    cfg.entry_symbol = entry;
    cfg.linker_script = linker_script;
    cfg.stack_size = stack_size;
    cfg.soname = soname;
    cfg.machine = detected_machine;
    cfg.kind = shared ? LINK_SHARED_LIB : (shared_lib_cnt > 0 ? LINK_EXEC_DYNAMIC : LINK_EXEC_STATIC);

    bool ok = aksum_link(&cfg, &diags);
    if (include_rt) elf_obj_free(&rt_obj);
    if (asm_tmp_dir[0]) {
        const char *ptrs[32];
        for (size_t k = 0; k < asm_tmp_cnt; k++) ptrs[k] = asm_tmp_objs[k];
        toolchain_cleanup_temp_dir(asm_tmp_dir, ptrs, asm_tmp_cnt);
    }
    if (!ok) {
        diag_print_all(&diags, out_path);
        diag_list_free(&diags);
        return 1;
    }
    diag_list_free(&diags);
    return 0;
}

static int cmd_ar(int argc, char **argv) {
    int idx = 2;
    if (idx < argc && (strcmp(argv[idx], "rcs") == 0 || strcmp(argv[idx], "-rcs") == 0 || strcmp(argv[idx], "cr") == 0)) {
        idx++;
    }
    if (idx + 1 >= argc) {
        fprintf(stderr, "Usage: aksum ar [rcs] <out.a> <obj1.o> [obj2.o ...]\n");
        return 1;
    }
    const char *out_ar = argv[idx++];
    const char **objs = (const char **)&argv[idx];
    size_t count = (size_t)(argc - idx);
    DiagList diags;
    diag_list_init(&diags);
    bool ok = elf_ar_write(out_ar, objs, count, &diags);
    if (!ok) {
        diag_print_all(&diags, out_ar);
        diag_list_free(&diags);
        return 1;
    }
    diag_list_free(&diags);
    return 0;
}

static bool apply_emit_kind(const char *kind, CompileFlags *flags) {
    if (!kind || !kind[0]) return false;
    if (strcmp(kind, "obj") == 0) { flags->emit_obj = true; return true; }
    if (strcmp(kind, "elf") == 0) { flags->emit_elf = true; return true; }
    if (strcmp(kind, "asm") == 0) { flags->emit_asm = true; return true; }
    if (strcmp(kind, "llvm") == 0) { flags->emit_llvm = true; return true; }
    if (strcmp(kind, "ir") == 0) { flags->emit_ir = true; return true; }
    if (strcmp(kind, "shared") == 0) { flags->emit_shared = true; return true; }
    if (strcmp(kind, "lib") == 0) { flags->emit_static_lib = true; return true; }
    return false;
}

static bool parse_common_flag(int argc, char **argv, int *i_ptr, CompileFlags *flags) {
    int i = *i_ptr;
    const char *a = argv[i];
    if (strcmp(a, "--emit-ir") == 0) { flags->emit_ir = true; return true; }
    if (strcmp(a, "--emit-asm") == 0) { flags->emit_asm = true; return true; }
    if (strcmp(a, "--emit-llvm") == 0) { flags->emit_llvm = true; return true; }
    if (strcmp(a, "--emit-arm64-elf-experimental") == 0) { flags->emit_arm64_experimental = true; return true; }
    if (strcmp(a, "--dump-tokens") == 0) { flags->dump_tokens = true; return true; }
    if (strcmp(a, "--dump-ast") == 0) { flags->dump_ast = true; return true; }
    if (strcmp(a, "-c") == 0 || strcmp(a, "--emit-obj") == 0) { flags->emit_obj = true; return true; }
    if (strncmp(a, "--emit=", 7) == 0 && a[7]) { return apply_emit_kind(a + 7, flags); }
    if (strcmp(a, "--emit") == 0 && i + 1 < argc) {
        const char *k = argv[++i];
        *i_ptr = i;
        return apply_emit_kind(k, flags);
    }
    if (strcmp(a, "--shared") == 0 || strcmp(a, "-shared") == 0) { flags->emit_shared = true; return true; }
    if (strcmp(a, "--lib") == 0) { flags->emit_static_lib = true; return true; }
    if (strcmp(a, "--freestanding") == 0) { flags->freestanding = true; return true; }
    if (strcmp(a, "--no-runtime") == 0) { flags->no_runtime = true; return true; }
    if (strcmp(a, "--no-stdlib") == 0) { flags->no_stdlib = true; return true; }
    if ((strcmp(a, "-e") == 0 || strcmp(a, "--entry") == 0) && i + 1 < argc) {
        flags->entry_symbol = argv[++i];
        *i_ptr = i;
        return true;
    }
    if (strncmp(a, "--entry=", 8) == 0 && a[8]) {
        flags->entry_symbol = a + 8;
        return true;
    }
    if ((strcmp(a, "-T") == 0 || strcmp(a, "--linker-script") == 0) && i + 1 < argc) {
        flags->linker_script = argv[++i];
        *i_ptr = i;
        return true;
    }
    if (strncmp(a, "--linker-script=", 16) == 0 && a[16]) {
        flags->linker_script = a + 16;
        return true;
    }
    if (strncmp(a, "-T", 2) == 0 && a[2]) {
        flags->linker_script = a + 2;
        return true;
    }
    if (strcmp(a, "--stack-size") == 0 && i + 1 < argc) {
        flags->stack_size = parse_size_arg(argv[++i]);
        *i_ptr = i;
        return true;
    }
    if (strncmp(a, "--stack-size=", 13) == 0 && a[13]) {
        flags->stack_size = parse_size_arg(a + 13);
        return true;
    }
    if (strcmp(a, "--soname") == 0 && i + 1 < argc) {
        flags->soname = argv[++i];
        *i_ptr = i;
        return true;
    }
    if (strcmp(a, "--emit-header") == 0 && i + 1 < argc) {
        flags->emit_header_path = argv[++i];
        *i_ptr = i;
        return true;
    }
    if (strcmp(a, "-l") == 0 && i + 1 < argc) {
        if (flags->shared_lib_count < 32) flags->shared_libs[flags->shared_lib_count++] = argv[++i];
        else i++;
        *i_ptr = i;
        return true;
    }
    if (strncmp(a, "-l", 2) == 0 && a[2]) {
        if (flags->shared_lib_count < 32) flags->shared_libs[flags->shared_lib_count++] = a + 2;
        return true;
    }
    if (strcmp(a, "-L") == 0 && i + 1 < argc) {
        if (flags->lib_dir_count < 32) flags->lib_dirs[flags->lib_dir_count++] = argv[++i];
        else i++;
        *i_ptr = i;
        return true;
    }
    if (strncmp(a, "-L", 2) == 0 && a[2]) {
        if (flags->lib_dir_count < 32) flags->lib_dirs[flags->lib_dir_count++] = a + 2;
        return true;
    }
    if (strcmp(a, "-f") == 0 || strcmp(a, "--force") == 0) { flags->force_rebuild = true; return true; }
    if (strcmp(a, "--offline") == 0) { flags->offline = true; return true; }
    if (strcmp(a, "--profile") == 0 && i + 1 < argc) {
        const char *prof = argv[++i];
        *i_ptr = i;
        if (strcmp(prof, "debug") == 0) {
            flags->opt_level = 0; flags->opt_size = false; flags->opt_explicit = true; return true;
        } else if (strcmp(prof, "release") == 0) {
            flags->opt_level = 2; flags->opt_size = false; flags->opt_explicit = true; return true;
        }
        return false;
    }
    if (strncmp(a, "--profile=", 10) == 0) {
        const char *prof = a + 10;
        if (strcmp(prof, "debug") == 0) {
            flags->opt_level = 0; flags->opt_size = false; flags->opt_explicit = true; return true;
        } else if (strcmp(prof, "release") == 0) {
            flags->opt_level = 2; flags->opt_size = false; flags->opt_explicit = true; return true;
        }
        return false;
    }
    if (strcmp(a, "--no-opt") == 0 || strcmp(a, "-O0") == 0 || strcmp(a, "--debug") == 0) {
        flags->opt_level = 0; flags->opt_size = false; flags->opt_explicit = true; return true;
    }
    if (strcmp(a, "-O1") == 0) { flags->opt_level = 1; flags->opt_size = false; flags->opt_explicit = true; return true; }
    if (strcmp(a, "-O2") == 0 || strcmp(a, "--release") == 0) {
        flags->opt_level = 2; flags->opt_size = false; flags->opt_explicit = true; return true;
    }
    if (strcmp(a, "-O3") == 0) { flags->opt_level = 3; flags->opt_size = false; flags->opt_explicit = true; return true; }
    if (strcmp(a, "-Os") == 0 || strcmp(a, "-Oz") == 0) {
        flags->opt_level = 2; flags->opt_size = true; flags->opt_explicit = true; return true;
    }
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
    if (strcmp(a, "--target") == 0 && i + 1 < argc) {
        flags->target = argv[++i];
        *i_ptr = i;
        return true;
    }
    if (strncmp(a, "--target=", 9) == 0 && a[9]) {
        flags->target = a + 9;
        return true;
    }
    if (strcmp(a, "--backend") == 0 && i + 1 < argc) {
        const char *bk = argv[++i];
        *i_ptr = i;
        if (strcmp(bk, "native") == 0) { flags->backend = AK_BACKEND_NATIVE; return true; }
        if (strcmp(bk, "llvm") == 0) { flags->backend = AK_BACKEND_LLVM; return true; }
        return false;
    }
    if (strncmp(a, "--backend=", 10) == 0 && a[10]) {
        const char *bk = a + 10;
        if (strcmp(bk, "native") == 0) { flags->backend = AK_BACKEND_NATIVE; return true; }
        if (strcmp(bk, "llvm") == 0) { flags->backend = AK_BACKEND_LLVM; return true; }
        return false;
    }
    return false;
}

int main(int argc, char **argv) {
    ak_win32_init_console_utf8();
    ak_win32_get_argv_utf8(&argc, &argv);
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
        return dist_cmd_doctor(argv[0], argc, argv);
    }
    if (strcmp(cmd, "setup") == 0) {
        return dist_cmd_setup(argv[0], argc, argv);
    }
    if (strcmp(cmd, "uninstall") == 0) {
        return dist_cmd_uninstall(argv[0], argc, argv);
    }
    if (strcmp(cmd, "new") == 0) {
        const char *proj_name = NULL;
        const char *tmpl = "cli";
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
                printf("Usage: aksum new <project_name> [--template <cli|lib|net|gui|sys|shared>]\n");
                return 0;
            } else if ((strcmp(argv[i], "--template") == 0 || strcmp(argv[i], "-t") == 0) && i + 1 < argc) {
                tmpl = argv[++i];
            } else if (strncmp(argv[i], "--template=", 11) == 0) {
                tmpl = argv[i] + 11;
            } else if (argv[i][0] == '-') {
                fprintf(stderr, "Usage: aksum new <project_name> [--template <cli|lib|net|gui|sys|shared>]\n");
                return 1;
            } else if (!proj_name) {
                proj_name = argv[i];
            }
        }
        if (!proj_name) {
            fprintf(stderr, "Usage: aksum new <project_name> [--template <cli|lib|net|gui|sys|shared>]\n");
            return 1;
        }
        return project_cmd_new_template(proj_name, tmpl);
    }
    if (strcmp(cmd, "init") == 0) {
        return project_cmd_init(argc >= 3 ? argv[2] : ".");
    }
    if (strcmp(cmd, "clean") == 0) {
        if (argc < 3 && file_exists_here("aksum.toml")) {
            AksumManifest m;
            if (manifest_load("aksum.toml", &m, NULL) && m.workspace_count > 0) {
                char orig_cwd[4096];
                if (getcwd(orig_cwd, sizeof(orig_cwd))) {
                    for (size_t wi = 0; wi < m.workspace_count; wi++) {
                        project_cmd_clean(m.workspace_members[wi]);
                    }
                    manifest_free(&m);
                    return 0;
                }
            }
            manifest_free(&m);
        }
        return project_cmd_clean(argc >= 3 ? argv[2] : ".");
    }
    if (strcmp(cmd, "pkg") == 0) {
        return pkg_cmd_dispatch(argc, argv);
    }
    if (strcmp(cmd, "package") == 0 || strcmp(cmd, "bundle") == 0) {
        bool app_bundle = (strcmp(cmd, "bundle") == 0);
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--app") == 0 || strcmp(argv[i], "--bundle") == 0 ||
                strcmp(argv[i], "app") == 0 || strcmp(argv[i], "bundle") == 0) {
                app_bundle = true;
                break;
            }
        }
        if (app_bundle) {
            return dist_cmd_package_app(argv[0], argc, argv);
        }
        if (argc >= 3) {
            const char *sub = argv[2];
            if (strcmp(sub, "init") == 0 || strcmp(sub, "build") == 0 || strcmp(sub, "pack") == 0 ||
                strcmp(sub, "publish") == 0 || strcmp(sub, "search") == 0 || strcmp(sub, "keygen") == 0 ||
                strcmp(sub, "sign") == 0 || strcmp(sub, "verify") == 0 || strcmp(sub, "trust") == 0 ||
                strcmp(sub, "revoke") == 0 || strcmp(sub, "audit") == 0 || strcmp(sub, "graph") == 0 ||
                strcmp(sub, "add") == 0 || strcmp(sub, "remove") == 0 || strcmp(sub, "install") == 0 ||
                strcmp(sub, "update") == 0 || strcmp(sub, "list") == 0 || strcmp(sub, "info") == 0 ||
                strcmp(sub, "--help") == 0 || strcmp(sub, "-h") == 0 || strcmp(sub, "help") == 0) {
                char **pargv = (char **)ak_malloc((size_t)(argc + 1) * sizeof(char *));
                pargv[0] = argv[0];
                pargv[1] = "pkg";
                for (int i = 2; i < argc; i++) pargv[i] = argv[i];
                pargv[argc] = NULL;
                int rc = pkg_cmd_dispatch(argc, pargv);
                free(pargv);
                return rc;
            }
        }
        char **pargv = (char **)ak_malloc((size_t)(argc + 2) * sizeof(char *));
        pargv[0] = argv[0];
        pargv[1] = "pkg";
        pargv[2] = "build";
        for (int i = 2; i < argc; i++) pargv[i + 1] = argv[i];
        pargv[argc + 1] = NULL;
        int rc = pkg_cmd_dispatch(argc + 1, pargv);
        free(pargv);
        return rc;
    }
    if (strcmp(cmd, "update") == 0) {
        return dist_cmd_update(argv[0], argc, argv);
    }
    if (strcmp(cmd, "install") == 0) {
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--app") == 0 || strcmp(argv[i], "--bundle") == 0 ||
                has_ext(argv[i], ".akbundle")) {
                return dist_cmd_install_app(argv[0], argc, argv);
            }
        }
        char **pargv = (char **)ak_malloc((size_t)(argc + 2) * sizeof(char *));
        pargv[0] = argv[0];
        pargv[1] = "pkg";
        pargv[2] = "install";
        for (int i = 2; i < argc; i++) pargv[i + 1] = argv[i];
        pargv[argc + 1] = NULL;
        int rc = pkg_cmd_dispatch(argc + 1, pargv);
        free(pargv);
        return rc;
    }
    if (strcmp(cmd, "publish") == 0) {
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--app") == 0 || strcmp(argv[i], "--bundle") == 0 ||
                has_ext(argv[i], ".akbundle")) {
                return dist_cmd_publish_app(argv[0], argc, argv);
            }
        }
        char **pargv = (char **)ak_malloc((size_t)(argc + 2) * sizeof(char *));
        pargv[0] = argv[0];
        pargv[1] = "pkg";
        pargv[2] = "publish";
        for (int i = 2; i < argc; i++) pargv[i + 1] = argv[i];
        pargv[argc + 1] = NULL;
        int rc = pkg_cmd_dispatch(argc + 1, pargv);
        free(pargv);
        return rc;
    }
    if (strcmp(cmd, "add") == 0 || strcmp(cmd, "remove") == 0) {
        char **pargv = (char **)ak_malloc((size_t)(argc + 2) * sizeof(char *));
        pargv[0] = argv[0];
        pargv[1] = "pkg";
        pargv[2] = (char *)cmd;
        for (int i = 2; i < argc; i++) pargv[i + 1] = argv[i];
        pargv[argc + 1] = NULL;
        int rc = pkg_cmd_dispatch(argc + 1, pargv);
        free(pargv);
        return rc;
    }
    if (strcmp(cmd, "lint") == 0) {
        return cmd_lint(argc, argv);
    }
    if (strcmp(cmd, "target") == 0) {
        return cmd_target(argc, argv);
    }
    if (strcmp(cmd, "os") == 0) {
        return os_cmd_dispatch(argc, argv);
    }
    if (strcmp(cmd, "doc") == 0) {
        return docgen_cmd(argc, argv);
    }
    if (strcmp(cmd, "debug") == 0) {
        return debug_cmd(argc, argv);
    }
    if (strcmp(cmd, "dap") == 0) {
        return dap_cmd(argc, argv);
    }
    if (strcmp(cmd, "prof") == 0) {
        int src_idx = -1;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--") == 0) break;
            if (strcmp(argv[i], "--freq") == 0 || strcmp(argv[i], "--out") == 0 || strcmp(argv[i], "-o") == 0) {
                i++;
                continue;
            }
            if (argv[i][0] != '-') {
                src_idx = i;
                break;
            }
        }
        if (src_idx >= 2 && is_ak_source(argv[src_idx])) {
            CompileFlags pflags = {.opt_level = 2};
            DiagList pdiags;
            diag_list_init(&pdiags);
            char tmp_dir[256] = {0};
            if (!toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &pdiags)) {
                diag_print_all(&pdiags, argv[src_idx]);
                diag_list_free(&pdiags);
                return 1;
            }
            char tmp_exe[512];
            snprintf(tmp_exe, sizeof(tmp_exe), "%s/prof_bin", tmp_dir);
            int brc = cmd_build_or_run(argv[0], argv[src_idx], tmp_exe, &pflags, false, 0, NULL);
            if (brc != 0) {
                const char *cl[] = {tmp_exe};
                toolchain_cleanup_temp_dir(tmp_dir, cl, 1);
                diag_list_free(&pdiags);
                return brc;
            }
            char **pargv = (char **)ak_malloc((size_t)(argc + 1) * sizeof(char *));
            for (int k = 0; k < argc; k++) pargv[k] = argv[k];
            pargv[src_idx] = tmp_exe;
            pargv[argc] = NULL;
            int prc = prof_cmd(argc, pargv);
            free(pargv);
            const char *cl[] = {tmp_exe};
            toolchain_cleanup_temp_dir(tmp_dir, cl, 1);
            diag_list_free(&pdiags);
            return prc;
        }
        return prof_cmd(argc, argv);
    }
    if (strcmp(cmd, "lsp") == 0) {
        return lsp_cmd();
    }
    if (strcmp(cmd, "link") == 0) {
        return cmd_link(argc, argv);
    }
    if (strcmp(cmd, "ar") == 0) {
        return cmd_ar(argc, argv);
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
        if (!validate_supported_target(flags.target)) return 1;
        if (!target && file_exists_here("aksum.toml")) {
            AksumManifest m;
            if (manifest_load("aksum.toml", &m, NULL) && m.workspace_count > 0) {
                char orig_cwd[4096];
                if (getcwd(orig_cwd, sizeof(orig_cwd))) {
                    int overall = 0;
                    for (size_t wi = 0; wi < m.workspace_count; wi++) {
                        printf("==> Workspace test: %s\n", m.workspace_members[wi]);
                        if (chdir(m.workspace_members[wi]) != 0 ||
                            project_cmd_test(NULL, flags.std_dir, flags.extra_dirs, flags.extra_dir_count, flags.opt_level) != 0) {
                            overall = 1;
                        }
                        if (chdir(orig_cwd) != 0) { overall = 1; break; }
                    }
                    manifest_free(&m);
                    return overall;
                }
            }
            manifest_free(&m);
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
        if (!validate_supported_target(flags.target)) return 1;
        if (!file && file_exists_here("aksum.toml")) {
            AksumManifest m;
            if (manifest_load("aksum.toml", &m, NULL)) {
                if (m.workspace_count > 0) {
                    char orig_cwd[4096];
                    int overall = 0;
                    if (getcwd(orig_cwd, sizeof(orig_cwd))) {
                        for (size_t wi = 0; wi < m.workspace_count; wi++) {
                            if (chdir(m.workspace_members[wi]) == 0) {
                                AksumManifest wm;
                                if (manifest_load("aksum.toml", &wm, NULL)) {
                                    if (cmd_check(resolve_manifest_entry_or_default(&wm), &flags) != 0) overall = 1;
                                    manifest_free(&wm);
                                }
                                if (chdir(orig_cwd) != 0) { overall = 1; break; }
                            } else {
                                overall = 1;
                            }
                        }
                    }
                    manifest_free(&m);
                    return overall;
                }
                int rc = cmd_check(resolve_manifest_entry_or_default(&m), &flags);
                manifest_free(&m);
                return rc;
            }
        }
        if (!file) {
            fprintf(stderr, "Usage: aksum check <file.ኣክ>\n");
            return 1;
        }
        return cmd_check(file, &flags);
    }

    if (strcmp(cmd, "fmt") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: aksum fmt <file.ኣክ> [-w]\n");
            return 1;
        }
        const char *file = NULL;
        bool write_in_place = false;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "-w") == 0) write_in_place = true;
            else if (!file) file = argv[i];
        }
        if (!file) {
            fprintf(stderr, "Usage: aksum fmt <file.ኣክ> [-w]\n");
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
            } else if (!is_run && strcmp(argv[i], "--link-obj") == 0) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "Error: '--link-obj' requires an object file path\n");
                    return 1;
                }
                if (flags.extra_input_count < 64) flags.extra_inputs[flags.extra_input_count++] = argv[++i];
            } else if (parse_common_flag(argc, argv, &i, &flags)) {
                continue;
            } else if (argv[i][0] == '-') {
                fprintf(stderr, "Unknown option: %s\n", argv[i]);
                return 1;
            } else if (has_ext(argv[i], ".so") || strstr(argv[i], ".so.") != NULL) {
                if (flags.shared_lib_count < 32) flags.shared_libs[flags.shared_lib_count++] = argv[i];
            } else if (!input_path && is_ak_source(argv[i])) {
                input_path = argv[i];
            } else if (!input_path && !is_run) {
                input_path = argv[i];
            } else if (!is_run) {
                if (flags.extra_input_count < 64) flags.extra_inputs[flags.extra_input_count++] = argv[i];
            } else if (is_run) {
                prog_argc = argc - i;
                prog_argv = &argv[i];
                break;
            }
        }
        if (!validate_supported_target(flags.target)) return 1;

        if (!input_path) {
            if (file_exists_here("aksum.toml")) {
                return cmd_project_build_or_run(output_path, &flags, is_run, prog_argc, prog_argv);
            }
            fprintf(stderr, "Usage: aksum %s [file.ኣክ] (or run inside a directory with aksum.toml)\n", cmd);
            return 1;
        }

        if (!is_ak_source(input_path) && !is_run) {
            /* User passed .s/.o/.a files to `aksum build` -> assemble .s if needed & route to linker */
            const char *raw_inputs[65];
            size_t cnt = 0;
            raw_inputs[cnt++] = input_path;
            for (size_t k = 0; k < flags.extra_input_count && cnt < 65; k++) {
                raw_inputs[cnt++] = flags.extra_inputs[k];
            }
            DiagList diags;
            diag_list_init(&diags);
            char asm_tmp_dir[256] = {0};
            char asm_tmp_objs[32][320];
            size_t asm_tmp_cnt = 0;
            const char *link_inputs[65];
            for (size_t i = 0; i < cnt; i++) {
                if (is_asm_source(raw_inputs[i])) {
                    if (!asm_tmp_dir[0]) {
                        if (!toolchain_make_temp_dir(asm_tmp_dir, sizeof(asm_tmp_dir), &diags)) {
                            diag_print_all(&diags, raw_inputs[i]);
                            diag_list_free(&diags);
                            return 1;
                        }
                    }
                    if (asm_tmp_cnt >= 32) break;
                    snprintf(asm_tmp_objs[asm_tmp_cnt], sizeof(asm_tmp_objs[0]), "%s/bld_asm_%zu.o", asm_tmp_dir, asm_tmp_cnt);
                    if (!toolchain_assemble_s(raw_inputs[i], asm_tmp_objs[asm_tmp_cnt], &diags)) {
                        const char *ptrs[32];
                        for (size_t k = 0; k < asm_tmp_cnt; k++) ptrs[k] = asm_tmp_objs[k];
                        toolchain_cleanup_temp_dir(asm_tmp_dir, ptrs, asm_tmp_cnt);
                        diag_print_all(&diags, raw_inputs[i]);
                        diag_list_free(&diags);
                        return 1;
                    }
                    link_inputs[i] = asm_tmp_objs[asm_tmp_cnt++];
                } else {
                    link_inputs[i] = raw_inputs[i];
                }
            }
            bool has_start = false, needs_rt = false;
            uint16_t detected_machine = 0;
            inspect_inputs_for_runtime(link_inputs, cnt, &has_start, &needs_rt, &detected_machine);
            AksumTargetArch ta = resolve_effective_target_arch(flags.target, flags.emit_arm64_experimental);
            bool is_bm = (ta == AK_TARGET_X86_64_NONE_ELF || ta == AK_TARGET_X86_64_AKSUM_OS);
            if (detected_machine == 0 && flags.target) {
                if (ta == AK_TARGET_AARCH64_LINUX || ta == AK_TARGET_AARCH64_EXPERIMENTAL) detected_machine = AK_EM_AARCH64;
            }
            ElfObj rt_obj;
            bool inc_rt = (!flags.freestanding && !is_bm && !flags.no_runtime && (needs_rt || (!flags.emit_shared && !has_start)));
            const ElfObj *mems[1];
            size_t mem_cnt = 0;
            if (inc_rt) {
                bool emit_start = (!flags.emit_shared && !has_start);
                bool ok_rt = (detected_machine == AK_EM_AARCH64)
                             ? codegen_arm64_build_runtime_obj(&rt_obj, emit_start, &diags)
                             : codegen_elf64_build_runtime_obj(&rt_obj, emit_start, &diags);
                if (!ok_rt) {
                    if (asm_tmp_dir[0]) {
                        const char *ptrs[32];
                        for (size_t k = 0; k < asm_tmp_cnt; k++) ptrs[k] = asm_tmp_objs[k];
                        toolchain_cleanup_temp_dir(asm_tmp_dir, ptrs, asm_tmp_cnt);
                    }
                    diag_print_all(&diags, input_path);
                    diag_list_free(&diags);
                    return 1;
                }
                mems[0] = &rt_obj;
                mem_cnt = 1;
            }
            LinkConfig cfg = {0};
            cfg.mem_objs = mems;
            cfg.mem_obj_count = mem_cnt;
            cfg.input_paths = link_inputs;
            cfg.input_path_count = cnt;
            cfg.shared_libs = flags.shared_libs;
            cfg.shared_lib_count = flags.shared_lib_count;
            cfg.lib_dirs = flags.lib_dirs;
            cfg.lib_dir_count = flags.lib_dir_count;
            cfg.output_path = output_path ? output_path : (flags.emit_shared ? "libout.so" : (is_bm ? "out.elf" : "a.out"));
            cfg.entry_symbol = (flags.entry_symbol && flags.entry_symbol[0]) ? flags.entry_symbol : "_start";
            cfg.linker_script = flags.linker_script;
            cfg.stack_size = flags.stack_size;
            cfg.soname = flags.soname;
            cfg.machine = detected_machine;
            cfg.kind = flags.emit_shared ? LINK_SHARED_LIB : (flags.shared_lib_count > 0 ? LINK_EXEC_DYNAMIC : LINK_EXEC_STATIC);
            bool ok = aksum_link(&cfg, &diags);
            if (inc_rt) elf_obj_free(&rt_obj);
            if (asm_tmp_dir[0]) {
                const char *ptrs[32];
                for (size_t k = 0; k < asm_tmp_cnt; k++) ptrs[k] = asm_tmp_objs[k];
                toolchain_cleanup_temp_dir(asm_tmp_dir, ptrs, asm_tmp_cnt);
            }
            if (!ok) {
                diag_print_all(&diags, cfg.output_path);
                diag_list_free(&diags);
                return 1;
            }
            diag_list_free(&diags);
            return 0;
        }

        return cmd_build_or_run(argv[0], input_path, output_path, &flags, is_run, prog_argc, prog_argv);
    }

    fprintf(stderr, "Unknown command '%s'. Run 'aksum help' for usage.\n", cmd);
    return 1;
}
