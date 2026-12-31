/* Memory layout that both ETISS and Mach-V can simulate: 1 MiB for the code,
   1 MiB for the data, and tohost, where a test writes its result, outside of
   both (1: passed, otherwise the number of the failed case * 2 + 1). */

ENTRY(_start)

MEMORY
{
  ROM (rx) : ORIGIN = 0x00000000, LENGTH = 1M
  RAM (rw) : ORIGIN = 0x00100000, LENGTH = 1M
}

SECTIONS
{
  .text : { *(.text.init) *(.text .text.*) } > ROM
  .rodata : { *(.rodata .rodata.*) } > ROM
  .data : { *(.data .data.* .sdata .sdata.*) } > RAM
  .bss : { *(.bss .bss.* .sbss .sbss.*) } > RAM

  /* Instead of those that riscv_test.h defines */
  /DISCARD/ : { *(.tohost) }
  tohost = 0x80000000;
  fromhost = 0x80000040;
}
