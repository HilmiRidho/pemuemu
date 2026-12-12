/* src/os/linux/elf32.inc.h - read ELF32 headers into the ELF64 structs, so the loader (elfload.inc.h) has one path. SPDX-License-Identifier: Apache-2.0 */
static u64 low32_reserve(u64 len, u64 hint);               /* the guest's: a free range below 4 GiB */
/* eh holds the first bytes of a 32-bit file; widened in place. Returns 1 (the m32 flag). e_phentsize is set to the 64-bit size for elf_check(). */
static int elf32_header(Elf64_Ehdr *eh) {
    Elf32_Ehdr h; memcpy(&h, eh, sizeof h);
    eh->e_type = h.e_type; eh->e_machine = h.e_machine; eh->e_entry = h.e_entry; eh->e_phoff = h.e_phoff; eh->e_phnum = h.e_phnum;
    eh->e_phentsize = h.e_phentsize == sizeof(Elf32_Phdr) ? sizeof(Elf64_Phdr) : 0;
    return 1;
}
static int elf32_phdrs(int fd, const Elf64_Ehdr *eh, Elf64_Phdr *ph) {
    for (int k = 0; k < eh->e_phnum; k++) {
        Elf32_Phdr p;
        if (img_pread_any(fd, &p, sizeof p, (off_t) (eh->e_phoff + (u64) k * sizeof p)) != (ssize_t) sizeof p) return -1;
        ph[k].p_type = p.p_type; ph[k].p_flags = p.p_flags; ph[k].p_offset = p.p_offset; ph[k].p_vaddr = p.p_vaddr;
        ph[k].p_paddr = p.p_paddr; ph[k].p_filesz = p.p_filesz; ph[k].p_memsz = p.p_memsz; ph[k].p_align = p.p_align;
    }
    return 0;
}
