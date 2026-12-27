/* 驻留模块链接脚本：生成独立位置无关 ET_DYN，仅使用 .relr.dyn 重定位（与 Leonida 同范式） */
ENTRY(peo_on_script_tick)

PHDRS {
    text    PT_LOAD    FLAGS(7); /* R|W|X */
    rodata  PT_LOAD    FLAGS(4); /* R */
    data    PT_LOAD    FLAGS(6); /* R|W */
    dynamic PT_DYNAMIC FLAGS(4);
}

SECTIONS {
    . = 0x0000;
    .text : ALIGN(16) {
        *(.text.entry)
        *(.text .text.*)
    } :text

    . = ALIGN(0x1000);
    .rodata : {
        *(.rodata .rodata.*)
    } :rodata
    .data.rel.ro : {
        *(.data.rel.ro .data.rel.ro.*)
        *(.got .got.*)
    } :rodata
    .dynamic : {
        *(.dynamic)
    } :rodata :dynamic
    .relr.dyn : {
        *(.relr.dyn)
    } :rodata
    .rela.dyn : {
        *(.rela.dyn)
    } :rodata
    .dynsym : { *(.dynsym) } :rodata
    .dynstr : { *(.dynstr) } :rodata
    .gnu.hash : { *(.gnu.hash) } :rodata

    . = ALIGN(0x1000);
    .data : {
        *(.data .data.*)
    } :data
    .bss : {
        *(.bss .bss.* COMMON)
    } :data

    /DISCARD/ : {
        *(.eh_frame*)
        *(.comment)
        *(.note.*)
    }
}
