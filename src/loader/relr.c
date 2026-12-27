/*
 * 驻留模块 ET_DYN ELF 装载、DT_RELR/DT_RELA 重定位与导出符号解析实现
 */
#include "relr.h"
#include <stdlib.h>
#include <string.h>

#define EI_NIDENT  16
#define PT_LOAD    1U
#define PT_DYNAMIC 2U
#define SHT_DYNSYM 11U
#define DT_NULL    0
#define DT_RELA    7
#define DT_RELASZ  8
#define DT_RELRSZ  35
#define DT_RELR    36
#define R_X86_64_RELATIVE 8U

typedef struct Elf64_Ehdr_Mini {
    uint8_t  e_ident[EI_NIDENT];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr_Mini;

typedef struct Elf64_Phdr_Mini {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr_Mini;

typedef struct Elf64_Shdr_Mini {
    uint32_t sh_name;
    uint32_t sh_type;
    uint64_t sh_flags;
    uint64_t sh_addr;
    uint64_t sh_offset;
    uint64_t sh_size;
    uint32_t sh_link;
    uint32_t sh_info;
    uint64_t sh_addralign;
    uint64_t sh_entsize;
} Elf64_Shdr_Mini;

typedef struct Elf64_Sym_Mini {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
} Elf64_Sym_Mini;

typedef struct Elf64_Dyn_Mini {
    int64_t  d_tag;
    uint64_t d_val;
} Elf64_Dyn_Mini;

typedef struct Elf64_Rela_Mini {
    uint64_t r_offset;
    uint64_t r_info;
    int64_t  r_addend;
} Elf64_Rela_Mini;

/* 只处理本项目链接脚本生成的自包含 ELF64。所有文件、段、节和重定位
 * 的边界先比较剩余长度，不在检查前做 off + len 或不对齐指针解引用。 */
#define IMAGE_LIMIT 0x00200000U
#define LOAD_LIMIT  16U
#define SHT_PROGBITS 1U
#define SHT_STRTAB   3U
#define SHT_RELA     4U
#define SHT_NOBITS   8U
#define SHT_RELR     19U
#define SHF_WRITE    1U
#define SHF_ALLOC    2U
#define SHF_EXEC     4U
#define PF_X         1U
#define PF_W         2U
#define DT_RELAENT   9
#define DT_RELRENT   37

typedef struct ElfView {
    const uint8_t *file;
    size_t size;
    Elf64_Ehdr_Mini eh;
    Elf64_Phdr_Mini loads[LOAD_LIMIT], dyn;
    unsigned nloads;
    Elf64_Shdr_Mini syms, strings, relr, rela;
    uint32_t image_size;
    /* 每 8 字节一个位。只允许本镜像的可重定位数据字，使用后清位。 */
    uint8_t *available;
} ElfView;

static int fits(uint64_t off, uint64_t len, uint64_t size) {
    return off <= size && len <= size - off;
}

static int contains(uint64_t start, uint64_t size, uint64_t off, uint64_t len) {
    return start <= off && fits(off - start, len, size);
}

static const Elf64_Phdr_Mini *load_for(const ElfView *v, uint64_t va, uint64_t len) {
    for (unsigned i = 0; i < v->nloads; ++i) {
        const Elf64_Phdr_Mini *p = &v->loads[i];
        if (contains(p->p_vaddr, p->p_memsz, va, len)) return p;
    }
    return NULL;
}

static int file_mapping(const ElfView *v, uint64_t va, uint64_t size, uint64_t offset) {
    const Elf64_Phdr_Mini *p = load_for(v, va, size);
    return p && fits(va - p->p_vaddr, size, p->p_filesz) &&
           p->p_offset + (va - p->p_vaddr) == offset;
}

static int read_headers(ElfView *v) {
    Elf64_Ehdr_Mini *eh = &v->eh;
    if (!v->file || v->size < sizeof(*eh)) return 0;
    memcpy(eh, v->file, sizeof(*eh));
    static const uint8_t magic[] = {0x7f, 'E', 'L', 'F', 2, 1, 1};
    if (memcmp(eh->e_ident, magic, sizeof(magic)) || eh->e_type != 3 ||
        eh->e_machine != 62 || eh->e_version != 1 || eh->e_ehsize != sizeof(*eh) ||
        !eh->e_phnum || eh->e_phentsize != sizeof(Elf64_Phdr_Mini) ||
        !eh->e_shnum || eh->e_shentsize != sizeof(Elf64_Shdr_Mini) ||
        eh->e_phoff < sizeof(*eh) || eh->e_shoff < sizeof(*eh) ||
        !fits(eh->e_phoff, (uint64_t)eh->e_phnum * eh->e_phentsize, v->size) ||
        !fits(eh->e_shoff, (uint64_t)eh->e_shnum * eh->e_shentsize, v->size)) return 0;

    uint64_t end = 0;
    for (unsigned i = 0; i < eh->e_phnum; ++i) {
        Elf64_Phdr_Mini p;
        memcpy(&p, v->file + eh->e_phoff + i * sizeof(p), sizeof(p));
        if (!fits(p.p_offset, p.p_filesz, v->size)) return 0;
        if (p.p_type != PT_LOAD && p.p_type != PT_DYNAMIC) continue;
        if (p.p_filesz > p.p_memsz || !fits(p.p_vaddr, p.p_memsz, IMAGE_LIMIT)) return 0;
        if (p.p_align > 1 && ((p.p_align & (p.p_align - 1)) ||
            ((p.p_offset ^ p.p_vaddr) & (p.p_align - 1)))) return 0;
        if (p.p_type == PT_LOAD) {
            if (!p.p_memsz || p.p_vaddr < end || v->nloads >= LOAD_LIMIT) return 0;
            v->loads[v->nloads++] = p;
            end = p.p_vaddr + p.p_memsz;
        } else {
            if (v->dyn.p_type || !p.p_filesz || p.p_memsz != p.p_filesz ||
                p.p_filesz % sizeof(Elf64_Dyn_Mini)) return 0;
            v->dyn = p;
        }
    }
    if (!end || !v->dyn.p_type ||
        !file_mapping(v, v->dyn.p_vaddr, v->dyn.p_filesz, v->dyn.p_offset)) return 0;
    v->image_size = (uint32_t)((end + 0x3fffU) & ~0x3fffULL);
    return 1;
}

static Elf64_Shdr_Mini section(const ElfView *v, unsigned index) {
    Elf64_Shdr_Mini sh;
    memcpy(&sh, v->file + v->eh.e_shoff + index * sizeof(sh), sizeof(sh));
    return sh;
}

/* .data.rel.ro 所在的 PT_LOAD 是只读的。按照节的写入属性识别数据，
 * 不允许把代码、动态表、节间空洞或页对齐填充用作重定位目的地。 */
static int read_sections(ElfView *v) {
    uint64_t end = 0;
    for (unsigned i = 0; i < v->eh.e_shnum; ++i) {
        Elf64_Shdr_Mini sh = section(v, i);
        if (sh.sh_type != SHT_NOBITS && !fits(sh.sh_offset, sh.sh_size, v->size)) return 0;
        if (!sh.sh_size) continue;
        if (sh.sh_flags & SHF_ALLOC) {
            if (sh.sh_addr < end || !load_for(v, sh.sh_addr, sh.sh_size)) return 0;
            if (sh.sh_type != SHT_NOBITS &&
                !file_mapping(v, sh.sh_addr, sh.sh_size, sh.sh_offset)) return 0;
            end = sh.sh_addr + sh.sh_size;
            if ((sh.sh_flags & (SHF_WRITE | SHF_EXEC)) == SHF_WRITE &&
                (sh.sh_type == SHT_PROGBITS || sh.sh_type == SHT_NOBITS)) {
                for (uint64_t a = (sh.sh_addr + 7) & ~7ULL; a + 8 <= end; a += 8)
                    v->available[a >> 6] |= (uint8_t)(1U << ((a >> 3) & 7U));
            }
        }
        if (sh.sh_type == SHT_DYNSYM) {
            if (v->syms.sh_size || !(sh.sh_flags & SHF_ALLOC) || sh.sh_link >= v->eh.e_shnum ||
                sh.sh_entsize != sizeof(Elf64_Sym_Mini) || sh.sh_size % sh.sh_entsize) return 0;
            v->syms = sh;
            v->strings = section(v, sh.sh_link);
        } else if (sh.sh_type == SHT_RELR || sh.sh_type == SHT_RELA) {
            Elf64_Shdr_Mini *r = sh.sh_type == SHT_RELR ? &v->relr : &v->rela;
            size_t width = sh.sh_type == SHT_RELR ? sizeof(uint64_t) : sizeof(Elf64_Rela_Mini);
            if (r->sh_size || !(sh.sh_flags & SHF_ALLOC) ||
                sh.sh_entsize != width || sh.sh_size % width) return 0;
            *r = sh;
        }
    }
    const Elf64_Shdr_Mini *str = &v->strings;
    return v->syms.sh_size && str->sh_type == SHT_STRTAB && (str->sh_flags & SHF_ALLOC) &&
           str->sh_size && !v->file[str->sh_offset] && !v->file[str->sh_offset + str->sh_size - 1];
}

static int read_symbols(ElfView *v, uint64_t base, PeoLoadedImage *out) {
    struct Export {
        const char *name;
        uint64_t *result;
        int seen;
    } exports[] = {
        {"peo_on_script_tick", &out->entry_va, 0},
        {"peo_ctrl_page_va", &out->ctrl_va_off, 0},
        {"peo_on_gfx_acquire", &out->gfx_va, 0},
        {"peo_on_pad_read_state", &out->pad_va, 0},
        {"peo_on_raise_threat_state", &out->inc_threat_va, 0},
        {"peo_on_c4a_raise_threat", &out->c4a_threat_va, 0}
    };
    const char *strings = (const char *)v->file + v->strings.sh_offset;
    for (uint64_t i = 0; i < v->syms.sh_size; i += sizeof(Elf64_Sym_Mini)) {
        Elf64_Sym_Mini sym;
        memcpy(&sym, v->file + v->syms.sh_offset + i, sizeof(sym));
        if (sym.st_name >= v->strings.sh_size) return 0;
        /* 已检查字符串表最后一字节为 NUL，任何合法索引都在表内终止。 */
        for (unsigned j = 0; j < sizeof(exports) / sizeof(*exports); ++j) {
            if (strcmp(strings + sym.st_name, exports[j].name)) continue;
            if (exports[j].seen || !sym.st_shndx || sym.st_shndx >= v->eh.e_shnum ||
                !sym.st_size || (sym.st_info >> 4) != 1) return 0;
            Elf64_Shdr_Mini sh = section(v, sym.st_shndx);
            const Elf64_Phdr_Mini *p = load_for(v, sym.st_value, sym.st_size);
            if (!p || !(sh.sh_flags & SHF_ALLOC) ||
                !contains(sh.sh_addr, sh.sh_size, sym.st_value, sym.st_size)) return 0;
            if (exports[j].result == &out->ctrl_va_off) {
                if (!(p->p_flags & PF_W) || !(sh.sh_flags & SHF_WRITE) ||
                    (sh.sh_flags & SHF_EXEC) || (sym.st_info & 15U) != 1 ||
                    (sh.sh_type != SHT_PROGBITS && sh.sh_type != SHT_NOBITS) ||
                    !sym.st_value || sym.st_size != 8 || (sym.st_value & 7U)) return 0;
                *exports[j].result = sym.st_value;
            } else {
                if (!(p->p_flags & PF_X) || !(sh.sh_flags & SHF_EXEC) ||
                    sh.sh_type != SHT_PROGBITS || (sym.st_info & 15U) != 2) return 0;
                *exports[j].result = base + sym.st_value;
            }
            exports[j].seen = 1;
            break;
        }
    }
    return exports[0].seen && exports[1].seen && v->eh.e_entry < v->image_size &&
           out->entry_va == base + v->eh.e_entry;
}

/* 动态标签与文件中独立校验过的节必须相符。禁止外部依赖、REL、PLT
 * 或仅给出表地址/大小之一的残缺声明，未知重定位不能静默跳过。 */
static int check_dynamic(const ElfView *v) {
    enum { DT_NEEDED = 1, DT_PLTRELSZ = 2, DT_STRTAB = 5, DT_SYMTAB = 6,
           DT_STRSZ = 10, DT_SYMENT = 11, DT_REL = 17, DT_RELSZ = 18,
           DT_RELENT = 19, DT_PLTREL = 20, DT_JMPREL = 23 };
    struct Tag {
        int64_t id;
        uint64_t expect;
        int present;
    } tags[] = {
        {DT_RELR, v->relr.sh_addr, 0}, {DT_RELRSZ, v->relr.sh_size, 0},
        {DT_RELRENT, sizeof(uint64_t), 0}, {DT_RELA, v->rela.sh_addr, 0},
        {DT_RELASZ, v->rela.sh_size, 0}, {DT_RELAENT, sizeof(Elf64_Rela_Mini), 0},
        {DT_STRTAB, v->strings.sh_addr, 0}, {DT_SYMTAB, v->syms.sh_addr, 0},
        {DT_STRSZ, v->strings.sh_size, 0}, {DT_SYMENT, sizeof(Elf64_Sym_Mini), 0}
    };
    for (uint64_t i = 0; i < v->dyn.p_filesz; i += sizeof(Elf64_Dyn_Mini)) {
        Elf64_Dyn_Mini d;
        memcpy(&d, v->file + v->dyn.p_offset + i, sizeof(d));
        if (d.d_tag == DT_NULL) {
            for (unsigned k = 0; k < 3; ++k) {
                if (tags[k].present != !!v->relr.sh_size ||
                    tags[k + 3].present != !!v->rela.sh_size) return 0;
            }
            return 1;
        }
        switch (d.d_tag) {
            case DT_NEEDED: case DT_PLTRELSZ: case DT_REL: case DT_RELSZ:
            case DT_RELENT: case DT_PLTREL: case DT_JMPREL: return 0;
            default: break;
        }
        for (unsigned k = 0; k < sizeof(tags) / sizeof(*tags); ++k) {
            if (d.d_tag != tags[k].id) continue;
            if (tags[k].present || d.d_val != tags[k].expect) return 0;
            tags[k].present = 1;
            break;
        }
    }
    return 0;
}

static int relocate_word(ElfView *v, PeoLoadedImage *img, uint64_t base,
                         uint64_t offset, const Elf64_Rela_Mini *rela) {
    if (!fits(offset, 8, v->image_size) || (offset & 7U) || offset == img->ctrl_va_off) return 0;
    uint8_t mask = (uint8_t)(1U << ((offset >> 3) & 7U));
    if (!(v->available[offset >> 6] & mask)) return 0;
    v->available[offset >> 6] &= (uint8_t)~mask;

    uint64_t value = 0;
    if (rela) {
        if (rela->r_info != R_X86_64_RELATIVE || rela->r_addend < 0) return 0;
        value = (uint64_t)rela->r_addend;
    } else {
        const Elf64_Phdr_Mini *p = load_for(v, offset, sizeof(value));
        if (!p || !fits(offset - p->p_vaddr, sizeof(value), p->p_filesz)) return 0;
        memcpy(&value, v->file + p->p_offset + (offset - p->p_vaddr), sizeof(value));
    }
    if (!load_for(v, value, 1)) return 0;
    if (img->image) {
        value += base;
        memcpy(img->image + offset, &value, sizeof(value));
    }
    return 1;
}

/* 两类记录都从不可变输入读取，不能被前一条写入修改。 */
static int relocate(ElfView *v, PeoLoadedImage *img, uint64_t base) {
    uint64_t where = 0;
    for (uint64_t i = 0; i < v->relr.sh_size; i += sizeof(uint64_t)) {
        uint64_t entry;
        memcpy(&entry, v->file + v->relr.sh_offset + i, sizeof(entry));
        if (!(entry & 1U)) {
            if (entry < where || !relocate_word(v, img, base, entry, NULL)) return 0;
            where = entry + 8;
        } else {
            if (!where || where >= v->image_size) return 0;
            for (unsigned bit = 1; bit < 64; ++bit) {
                if ((entry & (1ULL << bit)) &&
                    !relocate_word(v, img, base, where + (bit - 1U) * 8U, NULL)) return 0;
            }
            where += 63U * 8U;
        }
    }
    for (uint64_t i = 0; i < v->rela.sh_size; i += sizeof(Elf64_Rela_Mini)) {
        Elf64_Rela_Mini r;
        memcpy(&r, v->file + v->rela.sh_offset + i, sizeof(r));
        if (!relocate_word(v, img, base, r.r_offset, &r)) return 0;
    }
    return 1;
}

/* 预检和加载共用同一路径。预检不创建平铺镜像，也不写重定位结果。 */
static uint32_t parse_image(const uint8_t *data, size_t size, uint64_t base, PeoLoadedImage *out) {
    ElfView v = {0};
    PeoLoadedImage img = {0};
    v.file = data;
    v.size = size;
    if (!read_headers(&v) || base > UINT64_MAX - (v.image_size - 1U)) return 0;
    v.available = (uint8_t *)calloc(v.image_size / 64U, 1);
    if (!v.available) return 0;
    if (!read_sections(&v) || !check_dynamic(&v) || !read_symbols(&v, base, &img)) goto fail;

    if (out) {
        img.image = (uint8_t *)calloc(1, v.image_size);
        if (!img.image) goto fail;
        for (unsigned i = 0; i < v.nloads; ++i) {
            const Elf64_Phdr_Mini *p = &v.loads[i];
            memcpy(img.image + p->p_vaddr, data + p->p_offset, (size_t)p->p_filesz);
        }
    }
    if (!relocate(&v, &img, base)) goto fail;
    free(v.available);
    img.image_size = v.image_size;
    if (out) *out = img;
    return v.image_size;

fail:
    free(img.image);
    free(v.available);
    return 0;
}

uint32_t peo_relr_calc_image_size(const uint8_t *data, size_t size) {
    return parse_image(data, size, 0, NULL);
}

int peo_relr_load_elf(const uint8_t *data, size_t size, uint64_t base, PeoLoadedImage *out) {
    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    return parse_image(data, size, base, out) ? 0 : -1;
}
