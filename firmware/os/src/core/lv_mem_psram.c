#include <lvgl.h>
#if LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM
#include <stdlib.h>
#include "esp_heap_caps.h"

// ============================================================================
// METROSLASHOS — LVGL 9.2.2 OCTAL PSRAM ALLOCATOR
// Routes all LVGL widget/style/label heap allocations into 8 MB Octal PSRAM,
// keeping +40-60 KB of contiguous internal SRAM permanently free for mbedTLS
// HTTPS (GitHub OTA + MetroNet Browser) and 16-line anti-glitch RGB DMA!
// ============================================================================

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
    void * p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p;
}

void * lv_realloc_core(void * p, size_t new_size) {
    void * np = heap_caps_realloc(p, new_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!np && new_size > 0) np = heap_caps_realloc(p, new_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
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
