import "std/test";
import "std/net";
import "std/collections";

func main(): int {
    test_suite_begin("httpapi_unit");
    var raw = "POST /items?x=1 HTTP/1.1\r\nHost: localhost\r\n\r\n{\"name\":\"aksum\"}";
    var req = http_parse_request(raw);
    test_check("parsed", req != 0);
    test_eq_s("method", smap_get_str(req, "method", ""), "POST");
    test_eq_s("path", smap_get_str(req, "path", ""), "/items");
    test_eq_s("query", smap_get_str(req, "query", ""), "x=1");
    test_eq_s("body", smap_get_str(req, "body", ""), "{\"name\":\"aksum\"}");
    smap_free(req);
    return 0;
}
