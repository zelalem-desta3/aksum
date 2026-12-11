/// AKSUM Standard Library: http
/// HTTP/1.1 router, request/response context, middleware, and graceful server loop.

import "std/net";
import "std/str";
import "std/json";
import "std/collections";
import "std/log";

/// HttpRouter layout (40 bytes):
/// [0]=routes_smap ("METHOD /path" -> handler_fn_addr),
/// [8]=middleware_vec (fn_ptrs), [16]=stop_flag, [24]=req_count, [32]=user_data
struct HttpHandlerBox {
    cb: fn(i64) -> i64,
}

func http_default_noop(ctx: i64): i64 {
    return ctx;
}

func http_router_new(): int {
    var r = __ak_alloc(40);
    __ak_mem_write64(r, 0, smap_new());
    __ak_mem_write64(r, 8, vec_new());
    __ak_mem_write64(r, 16, 0);
    __ak_mem_write64(r, 24, 0);
    __ak_mem_write64(r, 32, 0);
    return r;
}

func http_router_set_data(router: int, data: int): void {
    if (router != 0) { __ak_mem_write64(router, 32, data); }
}

func http_route(router: int, method: str, path: str, handler: fn(i64) -> i64): void {
    var box = HttpHandlerBox { cb: handler };
    var box_addr: i64 = 0;
    unsafe {
        var sp: *i64 = &raw box as *i64;
        box_addr = *sp;
    }
    var rmap = __ak_mem_read64(router, 0);
    smap_set(rmap, method + " " + path, box_addr);
}

func http_use(router: int, mw: fn(i64) -> i64): void {
    var box = HttpHandlerBox { cb: mw };
    var box_addr: i64 = 0;
    unsafe {
        var sp: *i64 = &raw box as *i64;
        box_addr = *sp;
    }
    var mvec = __ak_mem_read64(router, 8);
    vec_push(mvec, box_addr);
}

func http_router_stop(router: int): void {
    if (router != 0) { __ak_atomic_store(router + 16, 1); }
}

func http_router_free(router: int): void {
    if (router == 0) { return; }
    smap_free(__ak_mem_read64(router, 0));
    vec_free(__ak_mem_read64(router, 8));
    __ak_free(router);
}

/// HttpCtx layout (48 bytes):
/// [0]=req_smap, [8]=resp_status, [16]=resp_ctype_ptr, [24]=resp_body_ptr, [32]=handled, [40]=router
func http_ctx_data(ctx: int): int {
    var r = __ak_mem_read64(ctx, 40);
    if (r == 0) { return 0; }
    return __ak_mem_read64(r, 32);
}

func http_ctx_method(ctx: int): str {
    var req = __ak_mem_read64(ctx, 0);
    return smap_get_str(req, "method", "");
}

func http_ctx_path(ctx: int): str {
    var req = __ak_mem_read64(ctx, 0);
    return smap_get_str(req, "path", "");
}

func http_ctx_query(ctx: int): str {
    var req = __ak_mem_read64(ctx, 0);
    return smap_get_str(req, "query", "");
}

func http_ctx_body(ctx: int): str {
    var req = __ak_mem_read64(ctx, 0);
    return smap_get_str(req, "body", "");
}

func http_ctx_send(ctx: int, status: int, content_type: str, body: str): void {
    __ak_mem_write64(ctx, 8, status);
    __ak_mem_write64(ctx, 16, __ak_str_ptr(content_type));
    __ak_mem_write64(ctx, 24, __ak_str_ptr(body));
    __ak_mem_write64(ctx, 32, 1);
}

func http_ctx_json(ctx: int, status: int, json_body: str): void {
    http_ctx_send(ctx, status, "application/json", json_body);
}

func http_ctx_error(ctx: int, status: int, message: str): void {
    var o = json_object();
    json_obj_set(o, "error", json_str(message));
    var s = json_stringify(o);
    json_free(o);
    http_ctx_json(ctx, status, s);
}

func http_status_phrase(status: int): str {
    if (status == 200) { return "OK"; }
    if (status == 201) { return "Created"; }
    if (status == 204) { return "No Content"; }
    if (status == 400) { return "Bad Request"; }
    if (status == 404) { return "Not Found"; }
    if (status == 500) { return "Internal Server Error"; }
    return "OK";
}

/// Dispatch one raw HTTP/1.1 request string through middleware & matched route, returning raw HTTP response.
func http_dispatch_raw(router: int, raw_req: str): str {
    var req = http_parse_request(raw_req);
    if (req == 0) {
        return http_response(400, "Bad Request", "application/json", "{\"error\":\"malformed http request\"}");
    }
    var ctx = __ak_alloc(48);
    __ak_mem_write64(ctx, 0, req);
    __ak_mem_write64(ctx, 8, 404);
    __ak_mem_write64(ctx, 16, __ak_str_ptr("application/json"));
    __ak_mem_write64(ctx, 24, __ak_str_ptr("{\"error\":\"not found\"}"));
    __ak_mem_write64(ctx, 32, 0);
    __ak_mem_write64(ctx, 40, router);

    var mvec = __ak_mem_read64(router, 8);
    var mc = vec_len(mvec);
    var mi = 0;
    while (mi < mc) {
        var mbox_addr = vec_get(mvec, mi);
        var holder = HttpHandlerBox { cb: http_default_noop };
        unsafe {
            var sp: *mut i64 = &raw mut holder as *mut i64;
            *sp = mbox_addr;
        }
        var mf = holder.cb;
        mf(ctx);
        if (__ak_mem_read64(ctx, 32) != 0) { break; }
        mi += 1;
    }

    if (__ak_mem_read64(ctx, 32) == 0) {
        var method = smap_get_str(req, "method", "");
        var path = smap_get_str(req, "path", "");
        var key = method + " " + path;
        var rmap = __ak_mem_read64(router, 0);
        if (smap_has(rmap, key)) {
            var box_addr = smap_get(rmap, key, 0);
            var holder = HttpHandlerBox { cb: http_default_noop };
            unsafe {
                var sp: *mut i64 = &raw mut holder as *mut i64;
                *sp = box_addr;
            }
            var hf = holder.cb;
            hf(ctx);
        }
    }

    var st = __ak_mem_read64(ctx, 8);
    var ct = __ak_ptr_to_str(__ak_mem_read64(ctx, 16));
    var body = __ak_ptr_to_str(__ak_mem_read64(ctx, 24));
    __ak_free(ctx);
    smap_free(req);
    return http_response(st, http_status_phrase(st), ct, body);
}

/// Listen on `ip:port` and serve requests until `max_requests` (0=unlimited) or `http_router_stop`.
func http_serve(router: int, ip: str, port: int, max_requests: int): int {
    var sfd = net_tcp_listen(ip, port, 32);
    if (sfd < 0) { return sfd; }
    var served = 0;
    while (__ak_atomic_load(router + 16) == 0) {
        if (max_requests > 0 && served >= max_requests) { break; }
        if (net_poll_read(sfd, 250) <= 0) { continue; }
        var cfd = net_tcp_accept(sfd);
        if (cfd < 0) { continue; }
        var raw = net_recv(cfd, 16384);
        var resp = http_dispatch_raw(router, raw);
        net_send(cfd, resp);
        net_close(cfd);
        served += 1;
        __ak_atomic_store(router + 24, served);
    }
    net_close(sfd);
    return served;
}
