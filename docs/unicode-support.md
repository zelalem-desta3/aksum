# AKSUM Unicode & Ge'ez Support

## UTF-8 Validation & Security

- `utf8_decode_strict` decodes 1–4 byte sequences and explicitly rejects:
  - Overlong encodings
  - UTF-16 surrogate codepoints (`U+D800`..`U+DFFF`)
  - Codepoints above `U+10FFFF`
  - Truncated multi-byte sequences and unexpected continuation bytes
  - Literal `U+FFFD` replacement characters in source text

## Normalization & Source Locations

- Valid source buffers are normalized to Unicode NFC (`utf8_normalize_nfc`) before tokenization, ensuring canonically equivalent NFD sequences (e.g., `a\u0301` -> `á`) match identically in identifiers and strings.
- Line and column numbers are tracked in Unicode codepoints rather than raw UTF-8 byte offsets, with combining marks (`Mn`/`Mc`/`Me`) preserving column alignment.

## Ethiopic Script & Numerals

- Identifiers accept Ethiopic (`U+1200`..`U+137F`, `U+1380`..`U+139F`, `U+2D80`..`U+2DDF`, `U+AB00`..`U+AB2F`), Latin, and `_`.
- Ethiopic numerals (`፩`..`፼`, `U+1369`..`U+137C`) are parsed in `utf8_parse_ethiopic_numeral` using additive/multiplicative grouping across `፻` (100) and `፼` (10,000).
- Ge'ez punctuation (`፡`, `።`, `፣`, `፤`, `፥`) maps cleanly to separator/statement tokens, and assembly symbols are ASCII-mangled (`aksum_entry` for `ዋና`/`main`, `aksum_u_<hex>` for non-ASCII functions).
