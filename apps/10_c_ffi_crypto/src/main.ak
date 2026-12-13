import "std/io";
import "std/crypto";
import "std/bytes";
import "std/str";

trait Digestable {
    func label(self) -> str
}

@repr(C)
struct VaultEntry {
    tag: u32,
    size: u32,
    checksum: u64,
}

impl Digestable for VaultEntry {
    func label(self) -> str {
        return "entry#" + int_to_str(self.tag as i64)
    }
}

enum VaultStatus {
    Ready(i64),
    Empty,
}

async func compute_digest_len(msg: str) -> i64 {
    var h = sha256_hex(msg);
    return __ak_str_byte_len(h);
}

func summarize<T: Digestable>(item: T) -> str {
    return item.label();
}

func main(): int {
    var msg = "AKSUM-2.0-Vault";
    var digest = sha256_hex(msg);
    var dlen_fut = compute_digest_len(msg);
    var dlen = await dlen_fut;

    var buf = bytes_new(16);
    bytes_write_u32_le(buf, 7);
    bytes_write_u32_le(buf, dlen);

    var ent = VaultEntry {
        tag: bytes_read_u32_le(buf, 0) as u32,
        size: bytes_read_u32_le(buf, 4) as u32,
        checksum: 0xAA55,
    };

    var st = VaultStatus::Ready(dlen);
    var code = match st {
        VaultStatus::Ready(n) => n,
        VaultStatus::Empty => 0,
    };

    io_println(summarize<VaultEntry>(ent) + " sha256=" + digest + " len=" + int_to_str(code));
    bytes_free(buf);
    if (code != 64) { return 1; }
    return 0;
}
