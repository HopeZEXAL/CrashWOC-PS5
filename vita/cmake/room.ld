/* vita-elf-create puts the module's tables between the end of the code and the data, which starts on a 64 KB page. Code that
 * ended too near one left them no room: it now always ends just past the start of a page. */
SECTIONS
{
  .sce_room ALIGN(0x10000) (READONLY) : { LONG(0) }
}
INSERT AFTER .ARM.exidx;
