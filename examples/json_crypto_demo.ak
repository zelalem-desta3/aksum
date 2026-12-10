import "std/io";
import "std/json";
import "std/csv";
import "std/crypto";

func main(): int {
    var obj = json_object();
    json_obj_set(obj, "language", json_str("AKSUM"));
    json_obj_set(obj, "version", json_str("1.0.0"));
    json_obj_set(obj, "standalone", json_bool(true));
    io_println("JSON: " + json_stringify(obj));
    io_println("SHA256('aksum'): " + sha256_hex("aksum"));
    json_free(obj);
    return 0;
}
