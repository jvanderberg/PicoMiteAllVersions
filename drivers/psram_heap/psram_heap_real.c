/*
 * drivers/psram_heap/psram_heap_real.c — bitmap-backed PSRAM heap.
 *
 * Linked on any port that exposes a contiguous PSRAM region to
 * MMBasic. Provides:
 *
 *   - psmap[] — page-bitmap for the usable PSRAM heap region (used by
 *     Commands.c's SaveContext / RestoreContext fast-path too).
 *   - SBitsGet / SBitsSet — per-page used / used+last-of-run flag
 *     helpers, identical to Memory.c's MBitsGet / MBitsSet pattern
 *     but indexed against PSRAMbase instead of MMHeap.
 *   - GetPSMemory — top-down page allocator, bitmap-backed.
 *
 * Symbols are declared in Memory.h (psmap / GetPSMemory) and
 * referenced from Memory.c (FreeMemory / GetMemory / TryGetMemory /
 * MemSize / UsedHeap / FreeHeap / FreeMemorySafe) and Commands.c
 * (SaveContext / RestoreContext). All callers runtime-guard with
 * `if(PSRAMsize)` or an address-range check, so ports that link this
 * TU but leave PSRAMsize at 0 (e.g. rp2350 WEB, where CYW43 consumes
 * the QSPI pins) compile but never execute the body.
 */

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"

// HDMI reserves its map before late PSRAM detection. Allow a 16 MiB
// chip minus the 2 MiB context reservation. Static maps retain their budget.
#ifdef HAL_PORT_PSRAM_MAP_IN_HEAP
#define PSMAP_WORDS (14 * 1024 * 1024 / PAGESIZE / PAGESPERWORD)
unsigned int * psmap; /* reserved at boot only when a CS pin is configured */
#else
#define PSMAP_WORDS (6 * 1024 * 1024 / PAGESIZE / PAGESPERWORD)
unsigned int psmap[PSMAP_WORDS];
#endif
const unsigned int psmap_size_bytes = PSMAP_WORDS * sizeof(unsigned int);

unsigned int __not_in_flash_func(SBitsGet)(unsigned char * addr) {
    unsigned int i, *p;
    addr -= (unsigned int)PSRAMbase;
    p = &psmap[((unsigned int)addr / PAGESIZE) / PAGESPERWORD];
    i = ((((unsigned int)addr / PAGESIZE)) & (PAGESPERWORD - 1)) * PAGEBITS;
    return (*p >> i) & ((1 << PAGEBITS) - 1);
}

void __not_in_flash_func(SBitsSet)(unsigned char * addr, int bits) {
    unsigned int i, *p;
    addr -= (unsigned int)PSRAMbase;
    p = &psmap[((unsigned int)addr / PAGESIZE) / PAGESPERWORD];
    i = ((((unsigned int)addr / PAGESIZE)) & (PAGESPERWORD - 1)) * PAGEBITS;
    *p = (bits << i) | (*p & (~(((1 << PAGEBITS) - 1) << i)));
}

/* Search hint for GetPSMemory, kept by the rules of the heap's (Memory.c):
   every page above ps_top_hint is in use, FreeMemory widens it through
   PSHeapFreed, the search narrows it, HeapHintsReset clears it.  Once a
   program has filled the heap every temporary comes from PSRAM, and without
   the hint each one walked the page map down past everything allocated here. */
static unsigned char * volatile ps_top_hint = NULL;

void PSHeapHintReset(void) {
    ps_top_hint = NULL;
}

void __not_in_flash_func(PSHeapFreed)(unsigned char * last) {
    unsigned char * const bottom = (unsigned char *)PSRAMbase;
    if (ps_top_hint != NULL && last > ps_top_hint)
        ps_top_hint = bottom + ((uintptr_t)(last - bottom) & ~(uintptr_t)(PAGESIZE - 1));
}

void __not_in_flash_func (*GetPSMemory)(int size) {
    /* The search starts at ps_top_hint and finds exactly the block a scan
       from the top would; a search that fails from the hint scans again from
       the top before giving up. */
    unsigned int j, n, k, frees0 = heap_frees;
    unsigned char * addr;
    unsigned char * const bottom = (unsigned char *)PSRAMbase;
    unsigned char * const top = (unsigned char *)(PSRAMbase + PSRAMsize - PAGESIZE);
    unsigned char *start = ps_top_hint, *first_free;
    k = (size + PAGESIZE - 1) / PAGESIZE;
    if (start == NULL || start > top || start < bottom) start = top;
    for (;;) {
        j = n = k;
        first_free = NULL;
        for (addr = start; addr >= bottom; addr -= PAGESIZE) {
            if (!(SBitsGet(addr) & PUSED)) {
                if (first_free == NULL) first_free = addr;
                if (--n == 0) {
                    // every page above first_free is used; so is this block once taken
                    HEAP_SET_HINT(ps_top_hint, (addr + (k - 1) * PAGESIZE == first_free) ? addr - PAGESIZE : first_free, frees0);
                    j--;
                    SBitsSet(addr + (j * PAGESIZE), PUSED | PLAST);
                    while (j--) SBitsSet(addr + (j * PAGESIZE), PUSED);
                    memset(addr, 0, size);
                    return (void *)addr;
                }
            } else {
                n = j;
            }
        }
        if (start == top) break;
        start = top; // failed from the hint: from the top
    }
    ps_top_hint = NULL;
    TempStringClearStart = 0;
    ClearTempMemory();
    error("Not enough PSRAM memory");
    return NULL;
}
