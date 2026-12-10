import "std/core";
import "std/io";
import "std/net";
import "std/json";
import "std/str";
import "std/collections";
import "std/time";

func main(): int {
    var port = 18080;
    var max_reqs = 0;
    var n = argc();
    var i = 1;
    while (i < n) {
        var a = argv(i);
        if (a == "--port" && i + 1 < n) {
            i += 1;
            port = str_parse_int(argv(i));
        } else if (a == "--max-requests" && i + 1 < n) {
            i += 1;
            max_reqs = str_parse_int(argv(i));
        }
        i += 1;
    }

    var sfd = net_tcp_listen("127.0.0.1", port, 16);
    if (sfd < 0) {
        io_eprintln("error: failed to bind 127.0.0.1:" + int_to_str(port));
        return 1;
    }
    io_println("LISTENING 127.0.0.1:" + int_to_str(port));

    var items = json_array();
    var start_ms = time_monotonic_ms();
    var handled = 0;

    while (max_reqs == 0 || handled < max_reqs) {
        var cfd = net_tcp_accept(sfd);
        if (cfd < 0) { break; }
        handled += 1;

        var raw = net_recv(cfd, 8192);
        var req = http_parse_request(raw);
        if (req == 0) {
            net_send(cfd, http_response(400, "Bad Request", "application/json", "{\"error\":\"bad request\"}"));
            net_close(cfd);
            continue;
        }

        var method = smap_get_str(req, "method", "");
        var path = smap_get_str(req, "path", "");
        var body = smap_get_str(req, "body", "");

        if (method == "GET" && path == "/health") {
            var res = json_object();
            json_obj_set(res, "status", json_str("ok"));
            json_obj_set(res, "service", json_str("aksum-http-api"));
            json_obj_set(res, "uptime_ms", json_int(time_monotonic_ms() - start_ms));
            net_send(cfd, http_response(200, "OK", "application/json", json_stringify(res)));
        } else if (method == "GET" && path == "/items") {
            var res = json_object();
            json_obj_set(res, "count", json_int(json_arr_len(items)));
            json_obj_set(res, "items", items);
            net_send(cfd, http_response(200, "OK", "application/json", json_stringify(res)));
        } else if (method == "POST" && path == "/items") {
            var parsed = json_parse(body);
            if (parsed == 0 || json_kind(parsed) != 6) {
                net_send(cfd, http_response(400, "Bad Request", "application/json", "{\"error\":\"expected json object\"}"));
            } else {
                var id = json_arr_len(items) + 1;
                json_obj_set(parsed, "id", json_int(id));
                json_arr_push(items, parsed);
                net_send(cfd, http_response(201, "Created", "application/json", json_stringify(parsed)));
            }
        } else if (method == "GET" && path == "/stats") {
            var res = json_object();
            json_obj_set(res, "requests_handled", json_int(handled));
            json_obj_set(res, "item_count", json_int(json_arr_len(items)));
            net_send(cfd, http_response(200, "OK", "application/json", json_stringify(res)));
        } else {
            net_send(cfd, http_response(404, "Not Found", "application/json", "{\"error\":\"route not found\"}"));
        }

        smap_free(req);
        net_close(cfd);
    }

    net_close(sfd);
    return 0;
}
