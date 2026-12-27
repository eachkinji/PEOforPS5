/* Data-only parser checks. The synthetic ELF contains no instructions. */
#include <assert.h>
#include <stdio.h>
#include "relr.c"

#define NAME1 "\0peo_on_script_tick"
#define NAME2 NAME1 "\0peo_ctrl_page_va"
#define NAMES NAME2 "\0peo_on_gfx_acquire"
typedef struct Fixture {
    Elf64_Ehdr_Mini header;
    Elf64_Phdr_Mini ph[3];
    Elf64_Shdr_Mini sh[8];
    uint8_t code[16];
    Elf64_Dyn_Mini dyn[7];
    uint64_t relr[2];
    Elf64_Rela_Mini rela;
    Elf64_Sym_Mini symbols[4];
    char strings[sizeof(NAMES)];
    uint64_t data[4];
} Fixture;

#define OFF(member) offsetof(Fixture, member)
#define VA(member) (OFF(member) - OFF(code))
#define SIZE(member) sizeof(((Fixture *)0)->member)
#define SECTION(member, type, attrs, width) { .sh_type = (type), .sh_flags = SHF_ALLOC | (attrs), \
        .sh_addr = VA(member), .sh_offset = OFF(member), .sh_size = SIZE(member), .sh_entsize = (width) }

static Fixture fixture(void) {
    Fixture f = {
        .header = {
            .e_ident = {0x7f, 'E', 'L', 'F', 2, 1, 1}, .e_type = 3, .e_machine = 62, .e_version = 1,
            .e_entry = 0, .e_phoff = OFF(ph), .e_shoff = OFF(sh), .e_ehsize = SIZE(header),
            .e_phentsize = SIZE(ph[0]), .e_phnum = 3, .e_shentsize = SIZE(sh[0]), .e_shnum = 8
        },
        .ph = {
            {PT_LOAD, 5, OFF(code), 0, 0, SIZE(code), SIZE(code), 8},
            {PT_LOAD, 6, OFF(dyn), VA(dyn), 0, sizeof(Fixture)-OFF(dyn), sizeof(Fixture)-OFF(dyn)+16, 8},
            {PT_DYNAMIC, 4, OFF(dyn), VA(dyn), 0, SIZE(dyn), SIZE(dyn), 8}
        },
        .sh = {
            {0}, SECTION(code, SHT_PROGBITS, SHF_EXEC, 0), SECTION(dyn, 6, SHF_WRITE, 16),
            SECTION(relr, SHT_RELR, 0, 8), SECTION(rela, SHT_RELA, 0, 24),
            SECTION(symbols, SHT_DYNSYM, 0, 24), SECTION(strings, SHT_STRTAB, 0, 0),
            SECTION(data, SHT_PROGBITS, SHF_WRITE, 0)
        },
        .dyn = {
            {DT_RELR, VA(relr)}, {DT_RELRSZ, SIZE(relr)}, {DT_RELRENT, 8},
            {DT_RELA, VA(rela)}, {DT_RELASZ, SIZE(rela)}, {DT_RELAENT, 24}, {DT_NULL, 0}
        },
        .relr = {VA(data[1]), 3},
        .rela = {VA(data[3]), R_X86_64_RELATIVE, 3},
        .symbols = {
            {0}, {1, 0x12, 0, 1, 0, 8}, {sizeof(NAME1), 0x11, 3, 7, VA(data), 8},
            {sizeof(NAME2), 0x12, 0, 1, 8, 8}
        },
        .strings = NAMES, .data = {0, 1, 2, 0}
    };
    f.sh[5].sh_link = 6;
    return f;
}

static void reject(const void *bytes, size_t size) {
    PeoLoadedImage out;
    memset(&out, 0xaa, sizeof(out));
    assert(!peo_relr_calc_image_size(bytes, size));
    assert(peo_relr_load_elf(bytes, size, 0, &out) == -1);
    assert(!out.image && !out.image_size && !out.entry_va && !out.ctrl_va_off);
}

static void test_fixture(void) {
    Fixture f = fixture();
    const uint8_t *bytes = (const uint8_t *)&f;
    PeoLoadedImage out;
    uint64_t base = 0x100000U;
    assert(peo_relr_calc_image_size(bytes, sizeof(f)) == 16384);
    assert(!peo_relr_load_elf(bytes, sizeof(f), base, &out));
    assert(out.image_size == 16384 && out.ctrl_va_off == VA(data));
    assert(out.entry_va == base && out.gfx_va == base + 8 && !out.pad_va);
    uint64_t words[4];
    memcpy(words, out.image + VA(data), sizeof(words));
    assert(!words[0] && words[1] == base + 1 && words[2] == base + 2 && words[3] == base + 3);
    free(out.image);
    assert(peo_relr_load_elf(bytes, sizeof(f), UINT64_MAX, &out) == -1 && !out.image);
    assert(peo_relr_load_elf(bytes, sizeof(f), 0, NULL) == -1);
    reject(NULL, sizeof(f));
    for (size_t n = 0; n < sizeof(f); ++n) reject(bytes, n);
    uint8_t misaligned[sizeof(f)+1];
    memcpy(misaligned + 1, bytes, sizeof(f));
    assert(peo_relr_calc_image_size(misaligned + 1, sizeof(f)) == 16384);

#define BAD(change) do { f = fixture(); change; reject(bytes, sizeof(f)); } while (0)
    BAD(f.header.e_ident[5] = 2);
    BAD(f.header.e_type = 2);
    BAD(f.header.e_machine = 0);
    BAD(f.header.e_phoff = UINT64_MAX);
    BAD(f.header.e_shoff = UINT64_MAX);
    BAD(f.header.e_entry = VA(data));
    BAD(f.header.e_entry = 1);
    BAD(f.ph[0].p_filesz++);
    BAD(f.ph[1].p_offset = UINT64_MAX);
    BAD(f.ph[1].p_memsz = UINT64_MAX);
    BAD(f.ph[1].p_vaddr = 8);
    BAD(f.ph[2].p_vaddr = UINT64_MAX);
    BAD(f.sh[5].sh_size--);
    BAD(f.sh[5].sh_link = 8);
    BAD(f.sh[6].sh_offset = UINT64_MAX);
    BAD(f.strings[sizeof(f.strings)-1] = 'x');
    BAD(f.symbols[2].st_name = sizeof(f.strings));
    BAD(f.symbols[2].st_value = UINT64_MAX);
    BAD(f.symbols[2].st_size = 1);
    BAD(f.symbols[3].st_value = VA(data));
    BAD(f.symbols[3].st_shndx = 8);
    BAD(f.symbols[3] = f.symbols[1]);
    BAD(f.dyn[0].d_val = UINT64_MAX);
    BAD(f.dyn[1].d_val--);
    BAD(f.dyn[2].d_tag = DT_NULL);
    BAD(f.dyn[3] = f.dyn[0]);
    BAD(f.dyn[6].d_tag = 30);
    BAD(f.relr[0] = 3);
    BAD(f.relr[0] = UINT64_MAX-1);
    BAD(f.relr[0] = VA(data));
    BAD(f.relr[0] = VA(dyn));
    BAD(f.relr[1] = (1ULL << 63) | 1);
    BAD(f.rela.r_info = 99);
    BAD(f.rela.r_info |= 1ULL << 32);
    BAD(f.rela.r_offset = VA(data[1]));
    BAD(f.rela.r_offset = UINT64_MAX);
    BAD(f.rela.r_addend = -1);
    BAD(f.data[1] = UINT64_MAX);
#undef BAD
}

/* If the project has already been built, also check both simulated bases on
 * the actual file. PEO_TEST_ELF can point at an archived regression fixture. */
static void test_built_image(void) {
    const char *path = getenv("PEO_TEST_ELF");
    FILE *fp = fopen(path ? path : "build/peo_resident.elf", "rb");
    if (!fp && !path) return;
    assert(fp && !fseek(fp, 0, SEEK_END));
    long n = ftell(fp);
    assert(n > 0);
    rewind(fp);
    uint8_t *bytes = malloc((size_t)n);
    assert(bytes && fread(bytes, 1, (size_t)n, fp) == (size_t)n);
    fclose(fp);
    uint32_t size = peo_relr_calc_image_size(bytes, (size_t)n);
    PeoLoadedImage a, b;
    uint64_t delta = 0x100000U;
    assert(size && !peo_relr_load_elf(bytes, (size_t)n, 0, &a));
    assert(!peo_relr_load_elf(bytes, (size_t)n, delta, &b));
    assert(a.image_size == size && b.image_size == size && a.ctrl_va_off == b.ctrl_va_off);
    assert(b.entry_va == a.entry_va + delta && b.gfx_va == a.gfx_va + delta);
    assert(b.pad_va == a.pad_va + delta && b.inc_threat_va == a.inc_threat_va + delta);
    assert(b.c4a_threat_va == a.c4a_threat_va + delta);
    unsigned changed = 0;
    for (size_t i = 0; i < size; i += 8) {
        uint64_t x, y;
        memcpy(&x, a.image + i, 8);
        memcpy(&y, b.image + i, 8);
        if (x == y) continue;
        assert(y - x == delta);
        ++changed;
    }
    assert(changed > 0);
    printf("ELF data only: %u mapped bytes, %u relative words checked\n", size, changed);
    free(a.image);
    free(b.image);
    free(bytes);
}

int main(void) {
    test_fixture();
    test_built_image();
    puts("PASS ELF preflight, symbols, boundaries, RELR and RELA");
    return 0;
}
