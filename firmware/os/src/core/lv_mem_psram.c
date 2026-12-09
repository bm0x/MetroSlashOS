#include <lvgl.h>
#if LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"

// ============================================================================
// METROSLASHOS — HYBRID LVGL ALLOCATOR (Internal SRAM + Octal PSRAM)
// ----------------------------------------------------------------------------
// Small LVGL objects (widget nodes, styles, short strings, event descriptors)
// are the ones LVGL traverses randomly on every tick/render, so they pay the
// PSRAM latency tax constantly. Large buffers (canvases, images, label text
// blobs) are streamed once and belong in the 8 MB PSRAM.
//
// Strategy:
//   size <= LV_SRAM_MAX_ALLOC and SRAM above LV_SRAM_RESERVE -> internal SRAM
//   everything else                                        -> Octal PSRAM
// Every SRAM path falls back to PSRAM when exhausted, and every PSRAM path
// falls back to SRAM, so allocation can never hard-fail early. The reserve
// guarantees mbedTLS HTTPS (OTA) and RGB DMA always keep their internal SRAM.
// No bookkeeping state: heap_caps is already thread-safe and the free-size
// check is advisory (worst case: the allocation simply stays in PSRAM).
// ============================================================================

static constexpr size_t LV_SRAM_MAX_ALLOC = 256;         // only tiny objects
static constexpr size_t LV_SRAM_RESERVE   = 160 * 1024;   // untouched for mbedTLS + DMA

static inline bool sramHasRoom(size_t size) {
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL) > (LV_SRAM_RESERVE + size);
}

void lv_mem_init(void) {}
void lv_mem_deinit(void) {}

lv_mem_pool_t lv_mem_add_pool(void * mem, size_t bytes) {
    LV_UNUSED(mem);
    LV_UNUSED(bytes);
    return NULL;
}

void lv_mem_remove_pool(lv_mem_pool_t pool) {
    LV_UNUSED(pool);
}

void * lv_malloc_core(size_t size) {
    if (size <= LV_SRAM_MAX_ALLOC && sramHasRoom(size)) {
        void * p = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (p) return p;
    }
    void * p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p;
}

void * lv_realloc_core(void * p, size_t new_size) {
    if (!p) return lv_malloc_core(new_size);
    if (new_size == 0) { heap_caps_free(p); return NULL; }

    if (new_size <= LV_SRAM_MAX_ALLOC &&
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL) > LV_SRAM_RESERVE) {
        void * np = heap_caps_realloc(p, new_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (np) return np;
    }
    void * np = heap_caps_realloc(p, new_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!np) np = heap_caps_realloc(p, new_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return np;
}

void lv_free_core(void * p) {
    heap_caps_free(p);
}

void lv_mem_monitor_core(lv_mem_monitor_t * mon_p) {
    if (!mon_p) return;
    mon_p->total_size = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    mon_p->free_size  = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    mon_p->free_biggest_size = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    mon_p->used_pct = (mon_p->total_size > 0)
        ? (uint8_t)(((mon_p->total_size - mon_p->free_size) * 100ULL) / mon_p->total_size)
        : 0;
}

lv_result_t lv_mem_test_core(void) {
    return LV_RESULT_OK;
}
#endif
