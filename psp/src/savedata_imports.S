/* Weak imports allow the PSP loader to bind the save-hashing service after
   chnnlsv.prx loads. Keep these flags explicit across PSPSDK versions. */
#include <pspstub.s>
/* Nothing refers to an import record. A link that drops unreferenced sections
   therefore drops this one, without an error, and leaves the three functions
   below as stubs that return without hashing: no save gets its PARAM.SFO.
   The Makefile names this label as required, which keeps the record. */
	.section .lib.stub, "a", @progbits
	.global jgr_savedata_imports
jgr_savedata_imports:
STUB_START "sceChnnlsv",0x40090000,0x00030005
STUB_FUNC 0xE7833020,sceSdSetIndex
STUB_FUNC 0xF21A1FCA,sceSdRemoveValue
STUB_FUNC 0xC4C494F8,sceSdGetLastIndex
STUB_END
