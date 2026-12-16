import "std/core";
import "std/str";

pub func frame_encode(tag: str, payload: str): str {
    var n = __ak_str_byte_len(payload);
    return tag + ":" + int_to_str(n) + ":" + payload + "\n";
}

pub func frame_extract_payload(frame: str): str {
    var trimmed = str_trim(frame);
    var c1 = str_find(trimmed, ":");
    if (c1 < 0) { return ""; }
    var c2 = str_find_from(trimmed, ":", c1 + 1);
    if (c2 < 0) { return ""; }
    var len_str = str_slice_bytes(trimmed, c1 + 1, c2);
    var expected = str_parse_int(len_str);
    var body = str_slice_bytes(trimmed, c2 + 1, __ak_str_byte_len(trimmed));
    if (__ak_str_byte_len(body) != expected) { return ""; }
    return body;
}
