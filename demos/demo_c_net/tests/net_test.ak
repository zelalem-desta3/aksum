import "std/test";
import "std/net";
import "../src/lib.ak";

func main(): int {
    test_suite_begin("demo_c_net");
    var f = frame_encode("MSG", "selam-aksum");
    test_eq_s("frame_decode", frame_extract_payload(f), "selam-aksum");
    test_eq_s("bad_len_rejected", frame_extract_payload("MSG:999:abc"), "");

    var ep = net_epoll_create();
    test_check("epoll_create", ep >= 0);
    net_epoll_close(ep);

    var ufd = net_udp6_socket();
    test_check("udp6_socket", ufd >= 0);
    net_close(ufd);
    return 0;
}
