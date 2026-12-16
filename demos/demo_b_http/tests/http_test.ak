import "std/test";
import "std/str";
import "../src/lib.ak";

func main(): int {
    test_suite_begin("demo_b_http");
    var h = http_dispatch_raw("GET /health HTTP/1.1\r\nHost: localhost\r\n\r\n");
    test_check("health_200", str_starts_with(h, "HTTP/1.1 200 OK"));
    test_check("health_json", str_contains(h, "\"version\":\"3.0.1\""));

    var e = http_dispatch_raw("POST /echo HTTP/1.1\r\nHost: localhost\r\n\r\n{\"msg\":\"hi\"}");
    test_check("echo_200", str_starts_with(e, "HTTP/1.1 200 OK"));
    test_check("echo_flag", str_contains(e, "\"echoed\":true"));

    var bad = http_dispatch_raw("GET /bad\x07path HTTP/1.1\r\n\r\n");
    test_check("ctl_rejected_400", str_starts_with(bad, "HTTP/1.1 400 "));

    var nf = http_dispatch_raw("GET /missing HTTP/1.1\r\n\r\n");
    test_check("not_found_404", str_starts_with(nf, "HTTP/1.1 404 "));
    return 0;
}
