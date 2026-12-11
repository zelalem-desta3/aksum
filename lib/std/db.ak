/// AKSUM Standard Library: db
/// Persistent file-backed key-value & relational table database with atomic commits,
/// transactions (begin/commit/rollback), query filtering, and connection pooling.

import "std/fs";
import "std/json";
import "std/str";
import "std/collections";
import "std/sync";

/// Database handle layout (40 bytes):
/// [0]=path_ptr, [8]=root_json_doc, [16]=in_tx (0/1), [24]=tx_snapshot_str_ptr, [32]=mtx
func db_init_empty_doc(): int {
    var doc = json_object();
    json_obj_set(doc, "kv", json_object());
    json_obj_set(doc, "tables", json_object());
    json_obj_set(doc, "seqs", json_object());
    return doc;
}

func db_persist_doc(db: int): bool {
    var path = __ak_ptr_to_str(__ak_mem_read64(db, 0));
    var doc = __ak_mem_read64(db, 8);
    var payload = json_stringify(doc);
    var tmp_path = path + ".tmp";
    if (!fs_write_text(tmp_path, payload)) { return false; }
    return fs_rename(tmp_path, path);
}

func db_open(path: str): int {
    var db = __ak_alloc(40);
    __ak_mem_write64(db, 0, __ak_str_ptr(path));
    __ak_mem_write64(db, 16, 0);
    __ak_mem_write64(db, 24, __ak_str_ptr(""));
    __ak_mem_write64(db, 32, mutex_new());

    var doc = 0;
    if (fs_exists(path)) {
        var raw = fs_read_text(path);
        if (str_byte_len(str_trim(raw)) > 0) {
            var p = json_parse(raw);
            if (p != 0 && json_kind(p) == 6) {
                doc = p;
            }
        }
    }
    if (doc == 0) {
        doc = db_init_empty_doc();
        __ak_mem_write64(db, 8, doc);
        db_persist_doc(db);
    } else {
        __ak_mem_write64(db, 8, doc);
    }
    return db;
}

func db_close(db: int): void {
    if (db == 0) { return; }
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    db_persist_doc(db);
    json_free(__ak_mem_read64(db, 8));
    mutex_unlock(mtx);
    mutex_free(mtx);
    __ak_free(db);
}

func db_begin(db: int): bool {
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    if (__ak_mem_read64(db, 16) != 0) {
        mutex_unlock(mtx);
        return false;
    }
    var snap = json_stringify(__ak_mem_read64(db, 8));
    __ak_mem_write64(db, 24, __ak_str_ptr(snap));
    __ak_mem_write64(db, 16, 1);
    mutex_unlock(mtx);
    return true;
}

func db_commit(db: int): bool {
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    var ok = db_persist_doc(db);
    __ak_mem_write64(db, 16, 0);
    __ak_mem_write64(db, 24, __ak_str_ptr(""));
    mutex_unlock(mtx);
    return ok;
}

func db_rollback(db: int): bool {
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    if (__ak_mem_read64(db, 16) == 0) {
        mutex_unlock(mtx);
        return false;
    }
    var snap = __ak_ptr_to_str(__ak_mem_read64(db, 24));
    var restored = json_parse(snap);
    if (restored != 0) {
        json_free(__ak_mem_read64(db, 8));
        __ak_mem_write64(db, 8, restored);
    }
    __ak_mem_write64(db, 16, 0);
    __ak_mem_write64(db, 24, __ak_str_ptr(""));
    mutex_unlock(mtx);
    return true;
}

/// Key-Value Operations
func db_put(db: int, key: str, val: str): bool {
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    var doc = __ak_mem_read64(db, 8);
    var kv = json_obj_get(doc, "kv");
    json_obj_set(kv, key, json_str(val));
    var ok = true;
    if (__ak_mem_read64(db, 16) == 0) { ok = db_persist_doc(db); }
    mutex_unlock(mtx);
    return ok;
}

func db_get(db: int, key: str, fallback: str): str {
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    var doc = __ak_mem_read64(db, 8);
    var kv = json_obj_get(doc, "kv");
    var node = json_obj_get(kv, key);
    var res = fallback;
    if (node != 0 && json_kind(node) == 4) {
        res = json_as_str(node);
    }
    mutex_unlock(mtx);
    return res;
}

func db_has(db: int, key: str): bool {
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    var doc = __ak_mem_read64(db, 8);
    var kv = json_obj_get(doc, "kv");
    var ok = json_obj_get(kv, key) != 0;
    mutex_unlock(mtx);
    return ok;
}

/// Relational Table Operations
func db_create_table(db: int, table: str): bool {
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    var doc = __ak_mem_read64(db, 8);
    var tables = json_obj_get(doc, "tables");
    var seqs = json_obj_get(doc, "seqs");
    if (json_obj_get(tables, table) == 0) {
        json_obj_set(tables, table, json_array());
        json_obj_set(seqs, table, json_int(1));
        if (__ak_mem_read64(db, 16) == 0) { db_persist_doc(db); }
    }
    mutex_unlock(mtx);
    return true;
}

/// Insert a JSON object row into `table`, assigning an auto-increment `id` if missing. Returns assigned id.
func db_insert_row(db: int, table: str, row_json_str: str): int {
    var row = json_parse(row_json_str);
    if (row == 0 || json_kind(row) != 6) { return -1; }
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    var doc = __ak_mem_read64(db, 8);
    var tables = json_obj_get(doc, "tables");
    var seqs = json_obj_get(doc, "seqs");
    var tbl = json_obj_get(tables, table);
    if (tbl == 0) {
        tbl = json_array();
        json_obj_set(tables, table, tbl);
        json_obj_set(seqs, table, json_int(1));
    }
    var seq_node = json_obj_get(seqs, table);
    var next_id = 1;
    if (seq_node != 0) { next_id = json_as_int(seq_node); }
    if (json_obj_get(row, "id") == 0) {
        json_obj_set(row, "id", json_int(next_id));
    } else {
        next_id = json_as_int(json_obj_get(row, "id"));
    }
    json_obj_set(seqs, table, json_int(next_id + 1));
    json_arr_push(tbl, row);
    if (__ak_mem_read64(db, 16) == 0) { db_persist_doc(db); }
    mutex_unlock(mtx);
    return next_id;
}

func db_count(db: int, table: str): int {
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    var doc = __ak_mem_read64(db, 8);
    var tables = json_obj_get(doc, "tables");
    var tbl = json_obj_get(tables, table);
    var n = 0;
    if (tbl != 0) { n = json_arr_len(tbl); }
    mutex_unlock(mtx);
    return n;
}

/// Return JSON array string of all rows (or rows matching `col == val` if `col != ""`).
func db_select_where(db: int, table: str, col: str, val: str): str {
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    var doc = __ak_mem_read64(db, 8);
    var tables = json_obj_get(doc, "tables");
    var tbl = json_obj_get(tables, table);
    var out = json_array();
    if (tbl != 0) {
        var n = json_arr_len(tbl);
        var i = 0;
        while (i < n) {
            var row = json_arr_get(tbl, i);
            var matched = false;
            if (str_byte_len(col) == 0) {
                matched = true;
            } else {
                var cv = json_obj_get(row, col);
                if (cv != 0) {
                    if (json_kind(cv) == 4 && json_as_str(cv) == val) { matched = true; }
                    else if (json_kind(cv) == 3 && int_to_str(json_as_int(cv)) == val) { matched = true; }
                }
            }
            if (matched) {
                var clone = json_parse(json_stringify(row));
                if (clone != 0) { json_arr_push(out, clone); }
            }
            i += 1;
        }
    }
    var s = json_stringify(out);
    json_free(out);
    mutex_unlock(mtx);
    return s;
}

/// Delete rows matching `col == val`. Returns number of deleted rows.
func db_delete_where(db: int, table: str, col: str, val: str): int {
    var mtx = __ak_mem_read64(db, 32);
    mutex_lock(mtx);
    var doc = __ak_mem_read64(db, 8);
    var tables = json_obj_get(doc, "tables");
    var tbl = json_obj_get(tables, table);
    var deleted = 0;
    if (tbl != 0) {
        var kept = json_array();
        var n = json_arr_len(tbl);
        var i = 0;
        while (i < n) {
            var row = json_arr_get(tbl, i);
            var matched = false;
            var cv = json_obj_get(row, col);
            if (cv != 0) {
                if (json_kind(cv) == 4 && json_as_str(cv) == val) { matched = true; }
                else if (json_kind(cv) == 3 && int_to_str(json_as_int(cv)) == val) { matched = true; }
            }
            if (matched) {
                deleted += 1;
            } else {
                var clone = json_parse(json_stringify(row));
                if (clone != 0) { json_arr_push(kept, clone); }
            }
            i += 1;
        }
        json_obj_set(tables, table, kept);
        if (deleted > 0 && __ak_mem_read64(db, 16) == 0) { db_persist_doc(db); }
    }
    mutex_unlock(mtx);
    return deleted;
}

/// Connection Pool (16 bytes): [0]=db_handle, [8]=mtx
func db_pool_new(path: str): int {
    var p = __ak_alloc(16);
    __ak_mem_write64(p, 0, db_open(path));
    __ak_mem_write64(p, 8, mutex_new());
    return p;
}

func db_pool_acquire(p: int): int {
    mutex_lock(__ak_mem_read64(p, 8));
    return __ak_mem_read64(p, 0);
}

func db_pool_release(p: int): void {
    mutex_unlock(__ak_mem_read64(p, 8));
}

func db_pool_free(p: int): void {
    if (p == 0) { return; }
    db_close(__ak_mem_read64(p, 0));
    mutex_free(__ak_mem_read64(p, 8));
    __ak_free(p);
}
