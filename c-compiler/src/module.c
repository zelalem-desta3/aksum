#define _XOPEN_SOURCE 700
#include "module.h"
#include "lexer.h"
#include "mem.h"
#include "parser.h"
#include "source.h"
#include "ak_platform.h"
#if !defined(_WIN32)
#include <libgen.h>
#include <unistd.h>
#endif
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static bool file_exists_regular(const char *path) {
    struct stat st;
    if (!path || stat(path, &st) != 0) return false;
    return S_ISREG(st.st_mode);
}

static void canonicalize_path(const char *path, char *out, size_t out_sz) {
    char *rp = realpath(path, NULL);
    if (rp) {
        snprintf(out, out_sz, "%s", rp);
        free(rp);
    } else {
        snprintf(out, out_sz, "%s", path);
    }
}

static bool try_candidate(const char *cand, char *out, size_t out_sz) {
    if (file_exists_regular(cand)) {
        canonicalize_path(cand, out, out_sz);
        return true;
    }
    return false;
}

static bool try_with_exts(const char *dir, const char *spec, char *out, size_t out_sz) {
    if (!dir || !spec || dir[0] == '\0' || spec[0] == '\0') return false;
    char cand[4096];

    snprintf(cand, sizeof(cand), "%s/%s", dir, spec);
    if (try_candidate(cand, out, out_sz)) return true;

    snprintf(cand, sizeof(cand), "%s/%s.ኣክ", dir, spec);
    if (try_candidate(cand, out, out_sz)) return true;

    snprintf(cand, sizeof(cand), "%s/%s.ak", dir, spec);
    if (try_candidate(cand, out, out_sz)) return true;

    snprintf(cand, sizeof(cand), "%s/%s.aks", dir, spec);
    if (try_candidate(cand, out, out_sz)) return true;

    snprintf(cand, sizeof(cand), "%s/%s.aksum", dir, spec);
    if (try_candidate(cand, out, out_sz)) return true;

    snprintf(cand, sizeof(cand), "%s/%s.አክ", dir, spec);
    if (try_candidate(cand, out, out_sz)) return true;

    snprintf(cand, sizeof(cand), "%s/%s/mod.ኣክ", dir, spec);
    if (try_candidate(cand, out, out_sz)) return true;

    snprintf(cand, sizeof(cand), "%s/%s/lib.ኣክ", dir, spec);
    if (try_candidate(cand, out, out_sz)) return true;

    snprintf(cand, sizeof(cand), "%s/%s/mod.ak", dir, spec);
    if (try_candidate(cand, out, out_sz)) return true;

    snprintf(cand, sizeof(cand), "%s/%s/lib.ak", dir, spec);
    if (try_candidate(cand, out, out_sz)) return true;

    return false;
}

bool module_find_std_dir(const ModuleSearchConfig *cfg, char *out, size_t out_sz) {
    if (cfg && cfg->std_dir && cfg->std_dir[0] != '\0') {
        struct stat st;
        if (stat(cfg->std_dir, &st) == 0 && S_ISDIR(st.st_mode)) {
            snprintf(out, out_sz, "%s", cfg->std_dir);
            return true;
        }
    }
    const char *env_std = getenv("AKSUM_STD_DIR");
    if (env_std && env_std[0] != '\0') {
        struct stat st;
        if (stat(env_std, &st) == 0 && S_ISDIR(st.st_mode)) {
            snprintf(out, out_sz, "%s", env_std);
            return true;
        }
    }
    const char *env_home = getenv("AKSUM_HOME");
    if (env_home && env_home[0] != '\0') {
        const char *hrels[] = {"std", "lib/std"};
        for (size_t i = 0; i < 2; i++) {
            char cand[4200];
            snprintf(cand, sizeof(cand), "%s/%s", env_home, hrels[i]);
            struct stat st;
            if (stat(cand, &st) == 0 && S_ISDIR(st.st_mode)) {
                canonicalize_path(cand, out, out_sz);
                return true;
            }
        }
    }
    char exe_buf[4096];
    ssize_t rl = readlink("/proc/self/exe", exe_buf, sizeof(exe_buf) - 1);
    if (rl > 0) {
        exe_buf[rl] = '\0';
        char *dcopy = ak_strdup(exe_buf);
        char *dir = dirname(dcopy);
        const char *rels[] = {"../std", "../lib/std", "../lib/aksum/std", "../../lib/std", "lib/std", "std"};
        for (size_t i = 0; i < sizeof(rels) / sizeof(rels[0]); i++) {
            char cand[4200];
            snprintf(cand, sizeof(cand), "%s/%s", dir, rels[i]);
            struct stat st;
            if (stat(cand, &st) == 0 && S_ISDIR(st.st_mode)) {
                canonicalize_path(cand, out, out_sz);
                free(dcopy);
                return true;
            }
        }
        free(dcopy);
    }
    const char *fallbacks[] = {
        "lib/std",
        "./lib/std",
        "../lib/std",
        "/usr/lib/aksum/std",
        "/usr/local/lib/aksum/std",
        "/usr/local/lib/std",
        "/opt/aksum/std"
    };
    for (size_t i = 0; i < sizeof(fallbacks) / sizeof(fallbacks[0]); i++) {
        struct stat st;
        if (stat(fallbacks[i], &st) == 0 && S_ISDIR(st.st_mode)) {
            canonicalize_path(fallbacks[i], out, out_sz);
            return true;
        }
    }
    return false;
}

static bool path_within_root(const char *canon, const char *root_real) {
    if (!root_real || root_real[0] == '\0') return true;
    if (!canon || canon[0] == '\0') return false;
    size_t rlen = strlen(root_real);
    if (strcmp(canon, root_real) == 0) return true;
    if (strncmp(canon, root_real, rlen) == 0) {
        return root_real[rlen - 1] == '/' || canon[rlen] == '/';
    }
    return false;
}

static bool import_allowed_by_workspace(const char *from_canon,
                                        const char *cand_canon,
                                        const char *ws_real,
                                        const char *std_real) {
    if (!ws_real || ws_real[0] == '\0') return true;
    if (path_within_root(cand_canon, ws_real)) return true;
    if (std_real && std_real[0] != '\0' &&
        from_canon && path_within_root(from_canon, std_real) &&
        path_within_root(cand_canon, std_real)) {
        return true;
    }
    return false;
}

bool module_resolve_import(const char *from_file,
                           const char *spec,
                           const ModuleSearchConfig *cfg,
                           char *out,
                           size_t out_sz) {
    if (!spec || spec[0] == '\0') return false;

    char ws_real[4096] = "";
    const char *ws_cfg = (cfg && cfg->workspace_root && cfg->workspace_root[0])
                             ? cfg->workspace_root
                             : getenv("AKSUM_WORKSPACE_ROOT");
    if (ws_cfg && ws_cfg[0]) {
        canonicalize_path(ws_cfg, ws_real, sizeof(ws_real));
    }

    char std_dir[4096] = "";
    char std_real[4096] = "";
    bool has_std = (!cfg || !cfg->no_stdlib) && module_find_std_dir(cfg, std_dir, sizeof(std_dir));
    if (has_std) {
        canonicalize_path(std_dir, std_real, sizeof(std_real));
    }

    char from_canon[4096] = "";
    if (from_file && from_file[0]) {
        canonicalize_path(from_file, from_canon, sizeof(from_canon));
    }

    /* 1. Relative to current file's directory */
    char *fcopy = ak_strdup(from_file);
    char *fdir = dirname(fcopy);
    if (try_with_exts(fdir, spec, out, out_sz)) {
        free(fcopy);
        if (import_allowed_by_workspace(from_canon, out, ws_real, std_real)) return true;
        out[0] = '\0';
        return false;
    }
    free(fcopy);

    /* 1b. Relative to entry file's directory (nested sub/a.ak importing models/user) */
    if (cfg && cfg->entry_dir && cfg->entry_dir[0]) {
        if (try_with_exts(cfg->entry_dir, spec, out, out_sz)) {
            if (import_allowed_by_workspace(from_canon, out, ws_real, std_real)) return true;
            out[0] = '\0';
            return false;
        }
    }

    /* 2. Extra -I directories */
    if (cfg) {
        for (size_t i = 0; i < cfg->extra_dir_count; i++) {
            if (try_with_exts(cfg->extra_dirs[i], spec, out, out_sz)) return true;
        }
    }

    /* 3. Standard library (skipped under --no-stdlib) */
    if (has_std) {
        const char *sub = spec;
        if (strncmp(spec, "std/", 4) == 0) sub = spec + 4;
        if (try_with_exts(std_dir, sub, out, out_sz)) return true;
    }

    /* 4. Project root directly, project src/, and .aksum/pkgs/ */
    const char *proj = (cfg && cfg->project_root) ? cfg->project_root : ".";
    if (try_with_exts(proj, spec, out, out_sz)) {
        if (import_allowed_by_workspace(from_canon, out, ws_real, std_real)) return true;
        out[0] = '\0';
        return false;
    }

    char src_dir[4096];
    snprintf(src_dir, sizeof(src_dir), "%s/src", proj);
    if (try_with_exts(src_dir, spec, out, out_sz)) {
        if (import_allowed_by_workspace(from_canon, out, ws_real, std_real)) return true;
        out[0] = '\0';
        return false;
    }

    char pkg_root[4096];
    snprintf(pkg_root, sizeof(pkg_root), "%s/.aksum/pkgs/%s", proj, spec);
    if (try_with_exts(pkg_root, "src/lib", out, out_sz)) {
        if (import_allowed_by_workspace(from_canon, out, ws_real, std_real)) return true;
        out[0] = '\0';
        return false;
    }
    if (try_with_exts(pkg_root, "lib", out, out_sz)) {
        if (import_allowed_by_workspace(from_canon, out, ws_real, std_real)) return true;
        out[0] = '\0';
        return false;
    }
    if (try_with_exts(pkg_root, spec, out, out_sz)) {
        if (import_allowed_by_workspace(from_canon, out, ws_real, std_real)) return true;
        out[0] = '\0';
        return false;
    }

    const char *sl = strchr(spec, '/');
    if (sl && sl > spec && sl[1] != '\0') {
        size_t plen = (size_t)(sl - spec);
        if (plen < 512) {
            char pkg_name[512];
            memcpy(pkg_name, spec, plen);
            pkg_name[plen] = '\0';
            const char *sub_spec = sl + 1;
            snprintf(pkg_root, sizeof(pkg_root), "%s/.aksum/pkgs/%s/src", proj, pkg_name);
            if (try_with_exts(pkg_root, sub_spec, out, out_sz)) {
                if (import_allowed_by_workspace(from_canon, out, ws_real, std_real)) return true;
                out[0] = '\0';
                return false;
            }
            snprintf(pkg_root, sizeof(pkg_root), "%s/.aksum/pkgs/%s", proj, pkg_name);
            if (try_with_exts(pkg_root, sub_spec, out, out_sz)) {
                if (import_allowed_by_workspace(from_canon, out, ws_real, std_real)) return true;
                out[0] = '\0';
                return false;
            }
        }
    }

    /* 5. Workspace root and workspace_root/src fallback (for multi-folder workspaces without aksum.toml) */
    if (ws_real[0] != '\0') {
        if (try_with_exts(ws_real, spec, out, out_sz)) {
            if (import_allowed_by_workspace(from_canon, out, ws_real, std_real)) return true;
            out[0] = '\0';
            return false;
        }
        char ws_src[4160];
        snprintf(ws_src, sizeof(ws_src), "%s/src", ws_real);
        if (try_with_exts(ws_src, spec, out, out_sz)) {
            if (import_allowed_by_workspace(from_canon, out, ws_real, std_real)) return true;
            out[0] = '\0';
            return false;
        }
    }

    return false;
}

typedef struct {
    const ModuleSearchConfig *cfg;
    DiagList *diags;
    char **loaded;
    size_t loaded_count;
    size_t loaded_cap;
    char **active;
    size_t active_count;
    size_t active_cap;
    ASTNode *merged;
} ModLoader;

static bool list_contains(char *const *arr, size_t n, const char *s) {
    for (size_t i = 0; i < n; i++) {
        if (strcmp(arr[i], s) == 0) return true;
    }
    return false;
}

static void list_push_str(char ***arr, size_t *n, size_t *cap, const char *s) {
    if (*n == *cap) {
        *cap = *cap == 0 ? 16 : (*cap) * 2;
        *arr = (char **)ak_realloc(*arr, (*cap) * sizeof(char *));
    }
    (*arr)[(*n)++] = ak_strdup(s);
}

static void tag_ast_module_rec(ASTNode *n, int mod_id, bool *saw_vis) {
    if (!n) return;
    n->source_module_id = mod_id;
    if (n->is_pub || n->is_private) {
        if (saw_vis) *saw_vis = true;
    }
    switch (n->kind) {
        case AST_FUNCTION:
            for (size_t i = 0; i < n->as.func.param_count; i++) {
                tag_ast_module_rec(n->as.func.params[i].default_val, mod_id, saw_vis);
            }
            tag_ast_module_rec(n->as.func.body, mod_id, saw_vis);
            break;
        case AST_STRUCT_DECL:
            for (size_t i = 0; i < n->as.struct_decl.field_count; i++) {
                if (n->as.struct_decl.fields[i].is_pub || n->as.struct_decl.fields[i].is_private) {
                    if (saw_vis) *saw_vis = true;
                }
            }
            break;
        case AST_TRAIT_DECL:
            for (size_t i = 0; i < n->as.trait_decl.method_count; i++) {
                tag_ast_module_rec(n->as.trait_decl.methods[i], mod_id, saw_vis);
            }
            break;
        case AST_IMPL_BLOCK:
            for (size_t i = 0; i < n->as.impl_block.method_count; i++) {
                tag_ast_module_rec(n->as.impl_block.methods[i], mod_id, saw_vis);
            }
            break;
        case AST_EXTERN_BLOCK:
            for (size_t i = 0; i < n->as.extern_block.function_count; i++) {
                tag_ast_module_rec(n->as.extern_block.functions[i], mod_id, saw_vis);
            }
            break;
        case AST_BLOCK:
        case AST_UNSAFE_BLOCK:
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                tag_ast_module_rec(n->as.block.statements[i], mod_id, saw_vis);
            }
            break;
        case AST_VAR_DECL:
            tag_ast_module_rec(n->as.var_decl.init, mod_id, saw_vis);
            break;
        case AST_ASSIGN:
            tag_ast_module_rec(n->as.assign.target_obj, mod_id, saw_vis);
            tag_ast_module_rec(n->as.assign.target_index, mod_id, saw_vis);
            tag_ast_module_rec(n->as.assign.expr, mod_id, saw_vis);
            break;
        case AST_RETURN:
            tag_ast_module_rec(n->as.ret.expr, mod_id, saw_vis);
            break;
        case AST_DEFER:
            tag_ast_module_rec(n->as.defer.statement, mod_id, saw_vis);
            break;
        case AST_IF:
            tag_ast_module_rec(n->as.if_stmt.condition, mod_id, saw_vis);
            tag_ast_module_rec(n->as.if_stmt.then_branch, mod_id, saw_vis);
            tag_ast_module_rec(n->as.if_stmt.else_branch, mod_id, saw_vis);
            break;
        case AST_WHILE:
            tag_ast_module_rec(n->as.while_stmt.condition, mod_id, saw_vis);
            tag_ast_module_rec(n->as.while_stmt.body, mod_id, saw_vis);
            break;
        case AST_FOR:
            tag_ast_module_rec(n->as.for_stmt.init, mod_id, saw_vis);
            tag_ast_module_rec(n->as.for_stmt.condition, mod_id, saw_vis);
            tag_ast_module_rec(n->as.for_stmt.update, mod_id, saw_vis);
            tag_ast_module_rec(n->as.for_stmt.body, mod_id, saw_vis);
            break;
        case AST_FOR_IN:
            tag_ast_module_rec(n->as.for_in.iterable, mod_id, saw_vis);
            tag_ast_module_rec(n->as.for_in.range_end, mod_id, saw_vis);
            tag_ast_module_rec(n->as.for_in.body, mod_id, saw_vis);
            break;
        case AST_SWITCH:
            tag_ast_module_rec(n->as.switch_stmt.discriminant, mod_id, saw_vis);
            for (size_t i = 0; i < n->as.switch_stmt.case_count; i++) {
                tag_ast_module_rec(n->as.switch_stmt.cases[i].value, mod_id, saw_vis);
                for (size_t j = 0; j < n->as.switch_stmt.cases[i].stmt_count; j++) {
                    tag_ast_module_rec(n->as.switch_stmt.cases[i].statements[j], mod_id, saw_vis);
                }
            }
            break;
        case AST_MATCH:
            tag_ast_module_rec(n->as.match_stmt.discriminant, mod_id, saw_vis);
            for (size_t i = 0; i < n->as.match_stmt.arm_count; i++) {
                tag_ast_module_rec(n->as.match_stmt.arms[i].guard, mod_id, saw_vis);
                tag_ast_module_rec(n->as.match_stmt.arms[i].body, mod_id, saw_vis);
            }
            break;
        case AST_STATIC_ASSERT:
            tag_ast_module_rec(n->as.static_assert.cond, mod_id, saw_vis);
            break;
        case AST_CALL:
            tag_ast_module_rec(n->as.call.callee_expr, mod_id, saw_vis);
            for (size_t i = 0; i < n->as.call.arg_count; i++) {
                tag_ast_module_rec(n->as.call.args[i], mod_id, saw_vis);
            }
            break;
        case AST_CLOSURE:
            tag_ast_module_rec(n->as.closure.body, mod_id, saw_vis);
            break;
        case AST_ARRAY_LIT:
            for (size_t i = 0; i < n->as.array_lit.element_count; i++) {
                tag_ast_module_rec(n->as.array_lit.elements[i], mod_id, saw_vis);
            }
            break;
        case AST_ARRAY_REPEAT:
            tag_ast_module_rec(n->as.array_repeat.value, mod_id, saw_vis);
            tag_ast_module_rec(n->as.array_repeat.count_expr, mod_id, saw_vis);
            break;
        case AST_TUPLE_LIT:
            for (size_t i = 0; i < n->as.tuple_lit.element_count; i++) {
                tag_ast_module_rec(n->as.tuple_lit.elements[i], mod_id, saw_vis);
            }
            break;
        case AST_INDEX_EXPR:
            tag_ast_module_rec(n->as.index_expr.object, mod_id, saw_vis);
            tag_ast_module_rec(n->as.index_expr.index, mod_id, saw_vis);
            break;
        case AST_STRUCT_LIT:
            for (size_t i = 0; i < n->as.struct_lit.field_count; i++) {
                tag_ast_module_rec(n->as.struct_lit.fields[i].value, mod_id, saw_vis);
            }
            break;
        case AST_MEMBER_EXPR:
            tag_ast_module_rec(n->as.member_expr.object, mod_id, saw_vis);
            break;
        case AST_CAST:
            tag_ast_module_rec(n->as.cast_expr.expr, mod_id, saw_vis);
            break;
        case AST_BINARY_OP:
            tag_ast_module_rec(n->as.binary.left, mod_id, saw_vis);
            tag_ast_module_rec(n->as.binary.right, mod_id, saw_vis);
            break;
        case AST_UNARY_OP:
            tag_ast_module_rec(n->as.unary.operand, mod_id, saw_vis);
            break;
        default:
            break;
    }
}

static void module_merge_ast_ex(ASTNode *m, ASTNode *sub, const char *canon_path, bool is_root) {
    if (!m || !sub || m->kind != AST_PROGRAM || sub->kind != AST_PROGRAM) return;
    int mod_id = (int)m->as.program.module_count;
    bool has_vis = false;

    if (sub->as.program.struct_count > 0) {
        m->as.program.structs = (ASTNode **)ak_realloc(
            m->as.program.structs,
            (m->as.program.struct_count + sub->as.program.struct_count) * sizeof(ASTNode *));
        for (size_t i = 0; i < sub->as.program.struct_count; i++) {
            tag_ast_module_rec(sub->as.program.structs[i], mod_id, &has_vis);
            m->as.program.structs[m->as.program.struct_count++] = sub->as.program.structs[i];
        }
    }
    free(sub->as.program.structs);
    sub->as.program.structs = NULL;
    sub->as.program.struct_count = 0;

    if (sub->as.program.enum_count > 0) {
        m->as.program.enums = (ASTNode **)ak_realloc(
            m->as.program.enums,
            (m->as.program.enum_count + sub->as.program.enum_count) * sizeof(ASTNode *));
        for (size_t i = 0; i < sub->as.program.enum_count; i++) {
            tag_ast_module_rec(sub->as.program.enums[i], mod_id, &has_vis);
            m->as.program.enums[m->as.program.enum_count++] = sub->as.program.enums[i];
        }
    }
    free(sub->as.program.enums);
    sub->as.program.enums = NULL;
    sub->as.program.enum_count = 0;

    if (sub->as.program.trait_count > 0) {
        m->as.program.traits = (ASTNode **)ak_realloc(
            m->as.program.traits,
            (m->as.program.trait_count + sub->as.program.trait_count) * sizeof(ASTNode *));
        for (size_t i = 0; i < sub->as.program.trait_count; i++) {
            tag_ast_module_rec(sub->as.program.traits[i], mod_id, &has_vis);
            m->as.program.traits[m->as.program.trait_count++] = sub->as.program.traits[i];
        }
    }
    free(sub->as.program.traits);
    sub->as.program.traits = NULL;
    sub->as.program.trait_count = 0;

    if (sub->as.program.impl_count > 0) {
        m->as.program.impls = (ASTNode **)ak_realloc(
            m->as.program.impls,
            (m->as.program.impl_count + sub->as.program.impl_count) * sizeof(ASTNode *));
        for (size_t i = 0; i < sub->as.program.impl_count; i++) {
            tag_ast_module_rec(sub->as.program.impls[i], mod_id, &has_vis);
            m->as.program.impls[m->as.program.impl_count++] = sub->as.program.impls[i];
        }
    }
    free(sub->as.program.impls);
    sub->as.program.impls = NULL;
    sub->as.program.impl_count = 0;

    if (sub->as.program.function_count > 0) {
        m->as.program.functions = (ASTNode **)ak_realloc(
            m->as.program.functions,
            (m->as.program.function_count + sub->as.program.function_count) * sizeof(ASTNode *));
        for (size_t i = 0; i < sub->as.program.function_count; i++) {
            ASTNode *fn = sub->as.program.functions[i];
            if (!is_root && (strcmp(fn->as.func.name, "main") == 0 || strcmp(fn->as.func.name, "ዋና") == 0)) {
                ast_free(fn);
                continue;
            }
            tag_ast_module_rec(fn, mod_id, &has_vis);
            m->as.program.functions[m->as.program.function_count++] = fn;
        }
    }
    free(sub->as.program.functions);
    sub->as.program.functions = NULL;
    sub->as.program.function_count = 0;

    if (sub->as.program.extern_fn_count > 0) {
        m->as.program.extern_fns = (ASTNode **)ak_realloc(
            m->as.program.extern_fns,
            (m->as.program.extern_fn_count + sub->as.program.extern_fn_count) * sizeof(ASTNode *));
        for (size_t i = 0; i < sub->as.program.extern_fn_count; i++) {
            ASTNode *xfn = sub->as.program.extern_fns[i];
            bool dup_x = false;
            for (size_t k = 0; k < m->as.program.extern_fn_count; k++) {
                if (strcmp(m->as.program.extern_fns[k]->as.func.name, xfn->as.func.name) == 0) {
                    dup_x = true;
                    break;
                }
            }
            if (dup_x) {
                ast_free(xfn);
                continue;
            }
            tag_ast_module_rec(xfn, mod_id, &has_vis);
            m->as.program.extern_fns[m->as.program.extern_fn_count++] = xfn;
        }
    }
    free(sub->as.program.extern_fns);
    sub->as.program.extern_fns = NULL;
    sub->as.program.extern_fn_count = 0;

    if (sub->as.program.stmt_count > 0) {
        m->as.program.statements = (ASTNode **)ak_realloc(
            m->as.program.statements,
            (m->as.program.stmt_count + sub->as.program.stmt_count) * sizeof(ASTNode *));
        for (size_t i = 0; i < sub->as.program.stmt_count; i++) {
            ASTNode *st = sub->as.program.statements[i];
            if (!is_root && (!st || (st->kind != AST_VAR_DECL && st->kind != AST_STATIC_ASSERT))) {
                ast_free(st);
                continue;
            }
            tag_ast_module_rec(st, mod_id, &has_vis);
            m->as.program.statements[m->as.program.stmt_count++] = st;
        }
    }
    free(sub->as.program.statements);
    sub->as.program.statements = NULL;
    sub->as.program.stmt_count = 0;

    size_t mc = m->as.program.module_count;
    m->as.program.module_paths = (char **)ak_realloc(m->as.program.module_paths, (mc + 1) * sizeof(char *));
    m->as.program.module_has_vis = (bool *)ak_realloc(m->as.program.module_has_vis, (mc + 1) * sizeof(bool));
    m->as.program.module_paths[mc] = ak_strdup(canon_path ? canon_path : "");
    m->as.program.module_has_vis[mc] = has_vis;
    m->as.program.module_count = mc + 1;

    ast_free(sub);
}

void module_merge_ast(ASTNode *m, ASTNode *sub, bool is_root) {
    module_merge_ast_ex(m, sub, NULL, is_root);
}

static bool load_recursive(ModLoader *ml, const char *file_path, bool is_root) {
    char canon[4096];
    canonicalize_path(file_path, canon, sizeof(canon));
    const char *prev_diag_file = ml->diags ? ml->diags->default_file : NULL;
    if (ml->diags) {
        ml->diags->default_file = is_root ? file_path : canon;
    }

    if (list_contains(ml->active, ml->active_count, canon)) {
        diag_add(ml->diags, DIAG_ERROR, STAGE_PARSER, 1, 1,
                 "Circular import detected involving '%s'", file_path);
        if (ml->diags) ml->diags->default_file = prev_diag_file;
        return false;
    }
    if (list_contains(ml->loaded, ml->loaded_count, canon)) {
        if (ml->diags) ml->diags->default_file = prev_diag_file;
        return true;
    }

    list_push_str(&ml->active, &ml->active_count, &ml->active_cap, canon);

    AksumSource src = {0};
    if (!source_load_file(canon, &src, ml->diags)) {
        ml->active_count--;
        free(ml->active[ml->active_count]);
        if (ml->diags) ml->diags->default_file = prev_diag_file;
        return false;
    }

    TokenList tokens = {0};
    char *norm_buf = NULL;
    if (!lexer_tokenize(src.data, src.length, &tokens, ml->diags, &norm_buf) ||
        diag_has_errors(ml->diags)) {
        token_list_free(&tokens);
        free(norm_buf);
        source_free(&src);
        ml->active_count--;
        free(ml->active[ml->active_count]);
        if (ml->diags) ml->diags->default_file = prev_diag_file;
        return false;
    }

    ASTNode *sub = parser_parse(&tokens, ml->diags);
    token_list_free(&tokens);
    free(norm_buf);
    source_free(&src);

    if (!sub || diag_has_errors(ml->diags)) {
        ast_free(sub);
        ml->active_count--;
        free(ml->active[ml->active_count]);
        if (ml->diags) ml->diags->default_file = prev_diag_file;
        return false;
    }

    for (size_t i = 0; i < sub->as.program.import_count; i++) {
        const char *imp = sub->as.program.imports[i];
        char resolved[4096];
        if (!module_resolve_import(canon, imp, ml->cfg, resolved, sizeof(resolved))) {
            bool rejected_std = false;
            if (ml->cfg && ml->cfg->no_stdlib) {
                if (strncmp(imp, "std/", 4) == 0) {
                    rejected_std = true;
                } else {
                    char std_dir[4096], dummy[4096];
                    if (module_find_std_dir(ml->cfg, std_dir, sizeof(std_dir)) &&
                        try_with_exts(std_dir, imp, dummy, sizeof(dummy))) {
                        rejected_std = true;
                    }
                }
            }
            if (rejected_std) {
                diag_add(ml->diags, DIAG_ERROR, STAGE_PARSER, 1, 1,
                         "Import '%s' rejected: standard library is disabled (--no-stdlib)", imp);
            } else {
                diag_add(ml->diags, DIAG_ERROR, STAGE_PARSER, 1, 1,
                         "Cannot resolve import '%s' from '%s'", imp, file_path);
            }
            ast_free(sub);
            ml->active_count--;
            free(ml->active[ml->active_count]);
            if (ml->diags) ml->diags->default_file = prev_diag_file;
            return false;
        }
        if (!load_recursive(ml, resolved, false)) {
            ast_free(sub);
            ml->active_count--;
            free(ml->active[ml->active_count]);
            if (ml->diags) ml->diags->default_file = prev_diag_file;
            return false;
        }
    }

    ml->active_count--;
    free(ml->active[ml->active_count]);
    list_push_str(&ml->loaded, &ml->loaded_count, &ml->loaded_cap, canon);

    module_merge_ast_ex(ml->merged, sub, canon, is_root);
    if (ml->diags) ml->diags->default_file = prev_diag_file;
    return true;
}

ASTNode *module_load_program(const char *entry_path,
                             const ModuleSearchConfig *cfg,
                             DiagList *diags) {
    ModLoader ml = {0};
    ml.cfg = cfg;
    ml.diags = diags;
    ml.merged = ast_new(AST_PROGRAM, 1, 1);

    bool ok = load_recursive(&ml, entry_path, true);

    for (size_t i = 0; i < ml.loaded_count; i++) free(ml.loaded[i]);
    free(ml.loaded);
    for (size_t i = 0; i < ml.active_count; i++) free(ml.active[i]);
    free(ml.active);

    if (!ok) {
        ast_free(ml.merged);
        return NULL;
    }
    return ml.merged;
}
