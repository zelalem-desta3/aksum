#ifndef AKSUM_PROJECT_H
#define AKSUM_PROJECT_H

#include "diag.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char *name;
    char *version;
    char *path;
    char *sha256;
} AksumDep;

typedef struct {
    char *name;
    char *version;
    char *entry;
    char *lib_entry;
    char *description;
    char *license;
    int opt_level;
    bool opt_size;
    bool freestanding;
    bool no_stdlib;
    char *target;
    char *linker_script;
    char *entry_symbol;
    uint64_t stack_size;
    char **asm_sources;
    size_t asm_source_count;
    char *test_dir;
    AksumDep *deps;
    size_t dep_count;
    char **workspace_members;
    size_t workspace_count;
} AksumManifest;

typedef struct {
    int opt_level;
    bool opt_size;
    bool freestanding;
    bool no_stdlib;
    const char *target;
    const char *linker_script;
    const char *entry_symbol;
    uint64_t stack_size;
    const char *compiler_version;
    const char *std_dir;
    const char *const *extra_dirs;
    size_t extra_dir_count;
} ProjectCacheOpts;

bool manifest_load(const char *toml_path, AksumManifest *out, DiagList *diags);
bool manifest_save(const char *toml_path, const AksumManifest *m, DiagList *diags);
void manifest_free(AksumManifest *m);
void manifest_set_dep(AksumManifest *m, const char *name, const char *version, const char *path, const char *sha256);
bool manifest_remove_dep(AksumManifest *m, const char *name);

bool project_mkdir_p(const char *path);
bool project_rm_rf(const char *path);

int project_cmd_new(const char *name);
int project_cmd_new_ex(const char *name, const char *tmpl);
int project_cmd_new_template(const char *name, const char *tmpl);
int project_cmd_init(const char *dir);
int project_cmd_clean(const char *dir);
bool project_cache_is_fresh(const char *project_root,
                            const char *entry_path,
                            const char *output_path,
                            int opt_level,
                            bool opt_size);
void project_cache_record(const char *project_root,
                          const char *entry_path,
                          const char *output_path,
                          int opt_level,
                          bool opt_size);
bool project_cache_is_fresh_ex(const char *project_root,
                               const char *entry_path,
                               const char *output_path,
                               const ProjectCacheOpts *opts);
void project_cache_record_ex(const char *project_root,
                             const char *entry_path,
                             const char *output_path,
                             const ProjectCacheOpts *opts);

int project_cmd_test(const char *target_path,
                     const char *std_dir,
                     const char *const *extra_dirs,
                     size_t extra_dir_count,
                     int opt_level);

#endif
