import "std/core";
import "std/net";
import "std/json";
import "std/collections";
import "std/str";

pub func http_dispatch_raw(raw: str): str {
    var req = http_parse_request(raw);
    if (req == 0) {
        return http_response(400, "Bad Request", "application/json", "{\"error\":\"malformed_request\"}");
    }
    var method = smap_get_str(req, "method", "");
    var path = smap_get_str(req, "path", "");
    var body = smap_get_str(req, "body", "");
    smap_free(req);

    if (method == "GET" && path == "/health") {
        var obj = json_object();
        json_obj_set(obj, "status", json_str("ok"));
        json_obj_set(obj, "version", json_str("3.0.1"));
        var out_json = json_stringify(obj);
        json_free(obj);
        return http_response(200, "OK", "application/json", out_json);
    }
    if (method == "POST" && path == "/echo") {
        var parsed = json_parse(body);
        if (parsed == 0 || json_kind(parsed) != 6) {
            if (parsed != 0) { json_free(parsed); }
            return http_response(400, "Bad Request", "application/json", "{\"error\":\"expected_json_object\"}");
        }
        json_obj_set(parsed, "echoed", json_bool(true));
        var echoed = json_stringify(parsed);
        json_free(parsed);
        return http_response(200, "OK", "application/json", echoed);
    }
    return http_response(404, "Not Found", "application/json", "{\"error\":\"not_found\"}");
}
