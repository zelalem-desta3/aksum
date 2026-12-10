import "std/test";
import "std/net";

func main(): int {
    test_suite_begin("netdiag_unit");
    var sa = net_make_sockaddr_in("127.0.0.1", 8080);
    test_check("valid ipv4", sa != 0);
    if (sa != 0) { __ak_free(sa); }
    var bad = net_make_sockaddr_in("999.1.1.1", 80);
    test_check("invalid ipv4 rejected", bad == 0);
    return 0;
}
