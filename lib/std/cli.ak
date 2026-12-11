/// AKSUM Standard Library: cli
/// Declarative CLI parser supporting flags, options, subcommands, positional args, and help text.

import "std/core";
import "std/str";
import "std/collections";

/// CliApp layout (64 bytes):
/// [0]=name_ptr, [8]=version_ptr, [16]=desc_ptr,
/// [24]=flags_smap, [32]=opts_smap, [40]=cmds_smap, [48]=pos_vec, [56]=subcmd_ptr
func cli_app_new(name: str, version: str, desc: str): int {
    var app = __ak_alloc(64);
    __ak_mem_write64(app, 0, __ak_str_ptr(name));
    __ak_mem_write64(app, 8, __ak_str_ptr(version));
    __ak_mem_write64(app, 16, __ak_str_ptr(desc));
    __ak_mem_write64(app, 24, smap_new());
    __ak_mem_write64(app, 32, smap_new());
    __ak_mem_write64(app, 40, smap_new());
    __ak_mem_write64(app, 48, vec_new());
    __ak_mem_write64(app, 56, __ak_str_ptr(""));
    return app;
}

func cli_add_flag(app: int, name: str, help_text: str): void {
    var f_map = __ak_mem_read64(app, 24);
    smap_set(f_map, name, 0);
    smap_set_str(f_map, "help:" + name, help_text);
}

func cli_add_option(app: int, name: str, default_val: str, help_text: str): void {
    var o_map = __ak_mem_read64(app, 32);
    smap_set_str(o_map, name, default_val);
    smap_set_str(o_map, "help:" + name, help_text);
}

func cli_add_cmd(app: int, cmd_name: str, help_text: str): void {
    var c_map = __ak_mem_read64(app, 40);
    smap_set_str(c_map, cmd_name, help_text);
}

/// Parse arguments from a string vector (e.g. for unit tests or custom arg lists).
func cli_parse_args(app: int, args_svec: int): void {
    var f_map = __ak_mem_read64(app, 24);
    var o_map = __ak_mem_read64(app, 32);
    var c_map = __ak_mem_read64(app, 40);
    var p_vec = __ak_mem_read64(app, 48);
    var n = vec_len(args_svec);
    var i = 0;
    while (i < n) {
        var tok = svec_get(args_svec, i);
        if (str_starts_with(tok, "--")) {
            var eq = str_find(tok, "=");
            if (eq > 2) {
                var k = str_slice_bytes(tok, 2, eq);
                var v = str_slice_bytes(tok, eq + 1, str_byte_len(tok));
                smap_set_str(o_map, k, v);
            } else {
                var k = str_slice_bytes(tok, 2, str_byte_len(tok));
                if (smap_has(o_map, k) && i + 1 < n) {
                    i += 1;
                    smap_set_str(o_map, k, svec_get(args_svec, i));
                } else {
                    smap_set(f_map, k, 1);
                }
            }
        } else if (str_starts_with(tok, "-") && str_byte_len(tok) > 1) {
            var k = str_slice_bytes(tok, 1, str_byte_len(tok));
            if (smap_has(o_map, k) && i + 1 < n) {
                i += 1;
                smap_set_str(o_map, k, svec_get(args_svec, i));
            } else {
                smap_set(f_map, k, 1);
            }
        } else if (str_byte_len(__ak_ptr_to_str(__ak_mem_read64(app, 56))) == 0 && smap_has(c_map, tok)) {
            __ak_mem_write64(app, 56, __ak_str_ptr(tok));
        } else {
            svec_push(p_vec, tok);
        }
        i += 1;
    }
}

/// Parse process argv[1..argc-1].
func cli_parse(app: int): void {
    var v = vec_new();
    var n = argc();
    var i = 1;
    while (i < n) {
        svec_push(v, argv(i));
        i += 1;
    }
    cli_parse_args(app, v);
    vec_free(v);
}

func cli_has_flag(app: int, name: str): bool {
    var f_map = __ak_mem_read64(app, 24);
    return smap_get(f_map, name, 0) != 0;
}

func cli_get_opt(app: int, name: str, fallback: str): str {
    var o_map = __ak_mem_read64(app, 32);
    return smap_get_str(o_map, name, fallback);
}

func cli_subcommand(app: int): str {
    return __ak_ptr_to_str(__ak_mem_read64(app, 56));
}

func cli_pos_count(app: int): int {
    return vec_len(__ak_mem_read64(app, 48));
}

func cli_pos_get(app: int, idx: int): str {
    return svec_get(__ak_mem_read64(app, 48), idx);
}

func cli_help_text(app: int): str {
    var name = __ak_ptr_to_str(__ak_mem_read64(app, 0));
    var ver = __ak_ptr_to_str(__ak_mem_read64(app, 8));
    var desc = __ak_ptr_to_str(__ak_mem_read64(app, 16));
    return name + " v" + ver + " — " + desc + "\nUsage: " + name + " [command] [options] [args...]";
}

func cli_app_free(app: int): void {
    if (app == 0) { return; }
    smap_free(__ak_mem_read64(app, 24));
    smap_free(__ak_mem_read64(app, 32));
    smap_free(__ak_mem_read64(app, 40));
    vec_free(__ak_mem_read64(app, 48));
    __ak_free(app);
}
