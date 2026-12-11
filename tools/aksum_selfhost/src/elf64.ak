/// AKSUM 2.1 Self-Hosting Compiler — Static x86-64 ELF64 Executable Emitter (W^X Compliant)

import "std/core";
import "std/str";
import "std/collections";
import "common";
import "x64_rt";

const ELF_VA_BASE  = 0x400000;
const ELF_TEXT_OFF = 0x1000;

/// Emits an ET_EXEC EM_X86_64 static ELF64 binary with strict W^X segments:
///   PT_LOAD[0] (R | E): Ehdr + Phdrs + .text + .rodata
///   PT_LOAD[1] (R | W): .bss (p_filesz=0, p_memsz=SH_BSS_TOTAL_SIZE)
/// Plus .symtab, .strtab, .shstrtab sections for ELF inspection tools.
func elf64_emit_exe(xa: int, out_path: str, entry_lbl: int, fn_names: int, fn_lbls: int): bool {
    var code_bb = x64_code(xa);
    var ro_bb = x64_ro(xa);
    var text_size = bb_len(code_bb);
    var ro_size = bb_len(ro_bb);

    var text_vaddr = ELF_VA_BASE + ELF_TEXT_OFF;
    var ro_file_off = sh_align_up(ELF_TEXT_OFF + text_size, 16);
    var ro_vaddr = ELF_VA_BASE + ro_file_off;
    var rx_end_off = ro_file_off + ro_size;

    var bss_vaddr = ELF_VA_BASE + sh_align_up(rx_end_off, 4096);
    x64_resolve_fixups(xa, text_vaddr, ro_vaddr, bss_vaddr);

    var lv = x64_labels(xa);
    var entry_off = vec_get(lv, entry_lbl);
    if (entry_off < 0) { entry_off = 0; }
    var entry_vaddr = text_vaddr + entry_off;

    /* Build .strtab and .symtab */
    var strtab = bb_new_cap(1024);
    bb_push_u8(strtab, 0);
    var symtab = bb_new_cap(1024);
    bb_push_zero(symtab, 24); /* STN_UNDEF */

    var sym_name_start = bb_push_cstr(strtab, "_start");
    bb_push_u32_le(symtab, sym_name_start);
    bb_push_u8(symtab, 0x12); /* STB_GLOBAL | STT_FUNC */
    bb_push_u8(symtab, 0);
    bb_push_u16_le(symtab, 1);
    bb_push_u64_le(symtab, entry_vaddr);
    bb_push_u64_le(symtab, 0);

    if (fn_names != 0 && fn_lbls != 0) {
        var i = 0;
        var n = vec_len(fn_names);
        while (i < n) {
            var sname = svec_get(fn_names, i);
            var slbl = vec_get(fn_lbls, i);
            var loff = vec_get(lv, slbl);
            if (loff >= 0) {
                var noff = bb_push_cstr(strtab, sname);
                bb_push_u32_le(symtab, noff);
                bb_push_u8(symtab, 0x12);
                bb_push_u8(symtab, 0);
                bb_push_u16_le(symtab, 1);
                bb_push_u64_le(symtab, text_vaddr + loff);
                bb_push_u64_le(symtab, 0);
            }
            i += 1;
        }
    }

    var shstrtab = bb_new_cap(128);
    bb_push_u8(shstrtab, 0);
    var sh_text_nm   = bb_push_cstr(shstrtab, ".text");
    var sh_rodata_nm = bb_push_cstr(shstrtab, ".rodata");
    var sh_bss_nm    = bb_push_cstr(shstrtab, ".bss");
    var sh_symtab_nm = bb_push_cstr(shstrtab, ".symtab");
    var sh_strtab_nm = bb_push_cstr(shstrtab, ".strtab");
    var sh_shstr_nm  = bb_push_cstr(shstrtab, ".shstrtab");

    var symtab_off = sh_align_up(rx_end_off, 8);
    var strtab_off = symtab_off + bb_len(symtab);
    var shstr_off  = strtab_off + bb_len(strtab);
    var shdr_off   = sh_align_up(shstr_off + bb_len(shstrtab), 8);

    var out = bb_new_cap(shdr_off + 7 * 64 + 64);

    /* Elf64_Ehdr (64 bytes) */
    bb_push_u8(out, 0x7F); bb_push_u8(out, 69); bb_push_u8(out, 76); bb_push_u8(out, 70);
    bb_push_u8(out, 2); /* ELFCLASS64 */
    bb_push_u8(out, 1); /* ELFDATA2LSB */
    bb_push_u8(out, 1); /* EV_CURRENT */
    bb_push_u8(out, 0); /* ELFOSABI_NONE */
    bb_push_zero(out, 8);
    bb_push_u16_le(out, 2);      /* ET_EXEC */
    bb_push_u16_le(out, 62);     /* EM_X86_64 */
    bb_push_u32_le(out, 1);
    bb_push_u64_le(out, entry_vaddr);
    bb_push_u64_le(out, 64);     /* e_phoff */
    bb_push_u64_le(out, shdr_off);
    bb_push_u32_le(out, 0);
    bb_push_u16_le(out, 64);     /* e_ehsize */
    bb_push_u16_le(out, 56);     /* e_phentsize */
    bb_push_u16_le(out, 2);      /* e_phnum */
    bb_push_u16_le(out, 64);     /* e_shentsize */
    bb_push_u16_le(out, 7);      /* e_shnum */
    bb_push_u16_le(out, 6);      /* e_shstrndx */

    /* PHDR 0: PT_LOAD R|E covering file [0 .. rx_end_off) */
    bb_push_u32_le(out, 1);          /* PT_LOAD */
    bb_push_u32_le(out, 5);          /* PF_R | PF_X */
    bb_push_u64_le(out, 0);
    bb_push_u64_le(out, ELF_VA_BASE);
    bb_push_u64_le(out, ELF_VA_BASE);
    bb_push_u64_le(out, rx_end_off);
    bb_push_u64_le(out, rx_end_off);
    bb_push_u64_le(out, 4096);

    /* PHDR 1: PT_LOAD R|W for .bss */
    bb_push_u32_le(out, 1);          /* PT_LOAD */
    bb_push_u32_le(out, 6);          /* PF_R | PF_W */
    bb_push_u64_le(out, 0);
    bb_push_u64_le(out, bss_vaddr);
    bb_push_u64_le(out, bss_vaddr);
    bb_push_u64_le(out, 0);
    bb_push_u64_le(out, x64_bss_size(xa));
    bb_push_u64_le(out, 4096);

    /* .text at ELF_TEXT_OFF */
    bb_push_zero(out, ELF_TEXT_OFF - bb_len(out));
    bb_push_bytes(out, bb_data(code_bb), text_size);

    /* .rodata */
    bb_push_zero(out, ro_file_off - bb_len(out));
    bb_push_bytes(out, bb_data(ro_bb), ro_size);

    /* Non-allocated debug/symbol sections */
    bb_push_zero(out, symtab_off - bb_len(out));
    bb_push_bytes(out, bb_data(symtab), bb_len(symtab));
    bb_push_bytes(out, bb_data(strtab), bb_len(strtab));
    bb_push_bytes(out, bb_data(shstrtab), bb_len(shstrtab));

    bb_push_zero(out, shdr_off - bb_len(out));

    /* SHDR 0: SHT_NULL */
    bb_push_zero(out, 64);

    /* SHDR 1: .text */
    bb_push_u32_le(out, sh_text_nm);
    bb_push_u32_le(out, 1); /* SHT_PROGBITS */
    bb_push_u64_le(out, 6); /* SHF_ALLOC | SHF_EXECINSTR */
    bb_push_u64_le(out, text_vaddr);
    bb_push_u64_le(out, ELF_TEXT_OFF);
    bb_push_u64_le(out, text_size);
    bb_push_u32_le(out, 0);
    bb_push_u32_le(out, 0);
    bb_push_u64_le(out, 16);
    bb_push_u64_le(out, 0);

    /* SHDR 2: .rodata */
    bb_push_u32_le(out, sh_rodata_nm);
    bb_push_u32_le(out, 1);
    bb_push_u64_le(out, 2); /* SHF_ALLOC */
    bb_push_u64_le(out, ro_vaddr);
    bb_push_u64_le(out, ro_file_off);
    bb_push_u64_le(out, ro_size);
    bb_push_u32_le(out, 0);
    bb_push_u32_le(out, 0);
    bb_push_u64_le(out, 16);
    bb_push_u64_le(out, 0);

    /* SHDR 3: .bss */
    bb_push_u32_le(out, sh_bss_nm);
    bb_push_u32_le(out, 8); /* SHT_NOBITS */
    bb_push_u64_le(out, 3); /* SHF_WRITE | SHF_ALLOC */
    bb_push_u64_le(out, bss_vaddr);
    bb_push_u64_le(out, rx_end_off);
    bb_push_u64_le(out, x64_bss_size(xa));
    bb_push_u32_le(out, 0);
    bb_push_u32_le(out, 0);
    bb_push_u64_le(out, 16);
    bb_push_u64_le(out, 0);

    /* SHDR 4: .symtab */
    bb_push_u32_le(out, sh_symtab_nm);
    bb_push_u32_le(out, 2); /* SHT_SYMTAB */
    bb_push_u64_le(out, 0);
    bb_push_u64_le(out, 0);
    bb_push_u64_le(out, symtab_off);
    bb_push_u64_le(out, bb_len(symtab));
    bb_push_u32_le(out, 5); /* sh_link -> .strtab */
    bb_push_u32_le(out, 1); /* sh_info -> first global */
    bb_push_u64_le(out, 8);
    bb_push_u64_le(out, 24);

    /* SHDR 5: .strtab */
    bb_push_u32_le(out, sh_strtab_nm);
    bb_push_u32_le(out, 3); /* SHT_STRTAB */
    bb_push_u64_le(out, 0);
    bb_push_u64_le(out, 0);
    bb_push_u64_le(out, strtab_off);
    bb_push_u64_le(out, bb_len(strtab));
    bb_push_u32_le(out, 0);
    bb_push_u32_le(out, 0);
    bb_push_u64_le(out, 1);
    bb_push_u64_le(out, 0);

    /* SHDR 6: .shstrtab */
    bb_push_u32_le(out, sh_shstr_nm);
    bb_push_u32_le(out, 3); /* SHT_STRTAB */
    bb_push_u64_le(out, 0);
    bb_push_u64_le(out, 0);
    bb_push_u64_le(out, shstr_off);
    bb_push_u64_le(out, bb_len(shstrtab));
    bb_push_u32_le(out, 0);
    bb_push_u32_le(out, 0);
    bb_push_u64_le(out, 1);
    bb_push_u64_le(out, 0);

    var ok = bb_write_file(out, out_path, 493);
    bb_free(strtab);
    bb_free(symtab);
    bb_free(shstrtab);
    bb_free(out);
    return ok;
}
