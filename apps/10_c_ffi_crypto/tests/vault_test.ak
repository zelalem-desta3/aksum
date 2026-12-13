import "std/test";
import "std/crypto";
import "std/bytes";

@repr(C)
struct Rec {
    a: u32,
    b: u32,
}

func main(): int {
    test_suite_begin("cryptovault_unit");
    test_eq_s("sha256_abc", sha256_hex("abc"),
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    test_eq_i("repr_c_size", sizeof<Rec>(), 8);
    var b = bytes_new(8);
    bytes_write_u32_le(b, 0xCAFEBABE);
    test_eq_s("bytes_hex", bytes_to_hex(b), "bebafeca");
    bytes_free(b);
    return 0;
}
