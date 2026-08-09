/**
 * @file    slab.c
 * @brief   多级 size-class slab 分配器实现
 *
 * 页大小由 BM_SLAB_PAGE_SIZE 配置（默认 128 字节）。
 * 每页 4 字节头部（free_count + size_class + bitmap[2]），
 * 对象紧随头部之后排列。
 *
 * 分配路径：
 *   1. size → 向上取整到 8/16/32/64 → 确定 zone_index
 *   2. zone->partial_map 中有空闲页 → 从其取对象
 *   3. 否则从 free_page_map 取空闲页 → 按 zone 切分 → 取对象
 *
 * 释放路径：
 *   ptr → 反推 page_idx → 清除 bitmap 位 → free_count++
 *   整页空闲则归还 page 到 free_page_map
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-06-10     longboazhi   Initial version
 * 2026-08-06     ciscnc       add 4-byte alignment to pool buffers
 */

#include "slab.h"
#include "bm_port.h"
#include <string.h>

/* ---- 内部常量 ---- */

#define PAGE_SIZE       BM_SLAB_PAGE_SIZE       /* 每页字节数 */
#define PAGE_COUNT      BM_SLAB_PAGE_COUNT      /* 总页数 */
#define HDR_FREE        0xFF                    /* page_hdr.size_class == HDR_FREE 表示空闲页 */

/*
 * 每页对象数（4 字节头部后为对象区）：
 *   8B:  (128-4)/8  = 15  需要 2 字节位图
 *   16B: (128-4)/16 = 7   需要 1 字节位图
 *   32B: (128-4)/32 = 3   需要 1 字节位图
 *   64B: (128-4)/64 = 1   需要 1 字节位图
 */
#define OBJS_8      15
#define OBJS_16     7
#define OBJS_32     3
#define OBJS_64     1

/* ---- 页头部（每页起始 4 字节）---- */
/*
 * Layout (offset from page start):
 *   [0] free_count    — 空闲对象数，HDR_FREE 表示整页空闲
 *   [1] size_class    — 0/1/2/3 对应 8/16/32/64，HDR_FREE 表示空闲页
 *   [2] bitmap[0]     — 低位在前
 *   [3] bitmap[1]     — 仅 8B class 使用
 *   对象从 offset 4 开始排列
 */

#define HDR_OFF_FREE_COUNT  0
#define HDR_OFF_SIZE_CLASS  1
#define HDR_OFF_BITMAP0     2
#define HDR_OFF_BITMAP1     3
#define HDR_SIZE            4

/* ---- Zone 描述 ---- */

typedef struct {
    uint8_t   obj_size;          /* 8 / 16 / 32 / 64 */
    uint8_t   objs_per_page;     /* 每页对象数 */
    uint32_t  partial_map;       /* 位图: bit i=1 → page i 有此 zone 的空闲对象 */
} slab_zone_t;

/* ---- 全局状态 ---- */

static char g_slab_pool[BM_SLAB_POOL_SIZE] BM_ALIGNED(4);

static struct {
    slab_zone_t  zones[BM_SLAB_NUM_CLASSES];
    uint32_t     free_page_map;  /* bit i=0 → page i 空闲 */
} g_slab;

/* ---- 辅助：从 size 取 class ---- */

static inline int size_to_class(size_t size)
{
    if (size <= 8)   return BM_SLAB_SIZE_CLASS_8;
    if (size <= 16)  return BM_SLAB_SIZE_CLASS_16;
    if (size <= 32)  return BM_SLAB_SIZE_CLASS_32;
    return BM_SLAB_SIZE_CLASS_64;
}

static inline void *page_base(unsigned int idx)
{
    return &g_slab_pool[idx * PAGE_SIZE];
}

static inline uint8_t *page_off(unsigned int idx, unsigned int off)
{
    return (uint8_t *)page_base(idx) + off;
}

/*
 * 获取页内第 slot 个对象的地址
 *   = page_base + HDR_SIZE + slot * obj_size
 */
static inline void *page_obj(unsigned int idx, unsigned int slot, unsigned int obj_size)
{
    return (uint8_t *)page_base(idx) + HDR_SIZE + slot * obj_size;
}

/*
 * 从对象指针反推 page_idx 和 slot_idx
 */
static inline unsigned int ptr_to_page(const void *ptr)
{
    return (unsigned int)((const uint8_t *)ptr - (const uint8_t *)g_slab_pool) / PAGE_SIZE;
}

static inline unsigned int ptr_to_slot(const void *ptr, unsigned int page_idx,
                                        unsigned int obj_size)
{
    unsigned int rel = (unsigned int)((const uint8_t *)ptr - (const uint8_t *)page_base(page_idx));
    return (rel - HDR_SIZE) / obj_size;
}

/* ---- 初始化 ---- */

void bm_slab_init(void)
{
    unsigned int i;

    memset(g_slab_pool, 0, sizeof(g_slab_pool));

    /* 标记所有页为空闲（PAGE_COUNT <= 32，用位掩码） */
    g_slab.free_page_map = (~(uint32_t)0) >> (32 - PAGE_COUNT);

    g_slab.zones[0].obj_size       = BM_SLAB_OBJ_SIZE_8;
    g_slab.zones[0].objs_per_page  = OBJS_8;
    g_slab.zones[0].partial_map    = 0;

    g_slab.zones[1].obj_size       = BM_SLAB_OBJ_SIZE_16;
    g_slab.zones[1].objs_per_page  = OBJS_16;
    g_slab.zones[1].partial_map    = 0;

    g_slab.zones[2].obj_size       = BM_SLAB_OBJ_SIZE_32;
    g_slab.zones[2].objs_per_page  = OBJS_32;
    g_slab.zones[2].partial_map    = 0;

    g_slab.zones[3].obj_size       = BM_SLAB_OBJ_SIZE_64;
    g_slab.zones[3].objs_per_page  = OBJS_64;
    g_slab.zones[3].partial_map    = 0;

    /* 所有页标记为空闲 */
    for (i = 0; i < PAGE_COUNT; i++) {
        page_off(i, HDR_OFF_SIZE_CLASS)[0] = HDR_FREE;
        page_off(i, HDR_OFF_FREE_COUNT)[0] = HDR_FREE;
    }

    BM_LOG("slab init pool=%dB page=%dB pages=%d classes=8/16/32/64",
           BM_SLAB_POOL_SIZE, PAGE_SIZE, PAGE_COUNT);
}

/* ---- 从 zone 的 partial 列表中找一个有空闲对象的页 ---- */

static int slab_find_partial(slab_zone_t *zone)
{
    uint32_t map = zone->partial_map;

    if (map == 0) {
        return -1;
    }

    /* GCC/Clang 用 __builtin_ctz，其他编译器回退到循环 */
#if defined(__GNUC__) || defined(__clang__)
    return (int)__builtin_ctz(map);
#else
    for (unsigned int i = 0; i < 32; i++) {
        if (map & (1U << i)) return (int)i;
    }
    return -1;
#endif
}

/* ---- 分配 ---- */

void *bm_slab_alloc(size_t size)
{
    int         zi;
    slab_zone_t *zone;
    int         page_idx;
    int         slot;
    unsigned int obj_size;
    unsigned int objs_per_page;
    uint32_t    primask;
    uint8_t    *free_count_p;
    uint8_t     byte_offs;
    uint8_t     bit_mask;

    if (size == 0 || size > 64) {
        BM_LOG("slab alloc invalid size=%d", (int)size);
        return NULL;
    }

    zi = size_to_class(size);
    zone = &g_slab.zones[zi];
    obj_size = zone->obj_size;
    objs_per_page = zone->objs_per_page;

    primask = bm_enter_critical();

    /* 1. 从 zone->partial_map 找有空闲对象的页 */
    page_idx = slab_find_partial(zone);

    /* 2. 无 partial 页，从 free_page_map 取一空闲页初始化 */
    if (page_idx < 0) {
        if (g_slab.free_page_map == 0) {
            bm_exit_critical(primask);
            BM_LOG("slab oom size=%d free_pages=0", obj_size);
            return NULL;
        }

#if defined(__GNUC__) || defined(__clang__)
        page_idx = (int)__builtin_ctz(g_slab.free_page_map);
#else
        for (page_idx = 0; page_idx < (int)PAGE_COUNT; page_idx++) {
            if (g_slab.free_page_map & (1U << page_idx)) break;
        }
#endif
        /* 从空闲池摘除此页 */
        g_slab.free_page_map &= ~(1U << page_idx);

        /* 初始化页头部 */
        free_count_p = page_off(page_idx, HDR_OFF_FREE_COUNT);
        *free_count_p = (uint8_t)objs_per_page;

        page_off(page_idx, HDR_OFF_SIZE_CLASS)[0] = (uint8_t)zi;

        /* 位图清零 */
        page_off(page_idx, HDR_OFF_BITMAP0)[0] = 0;
        page_off(page_idx, HDR_OFF_BITMAP1)[0] = 0;

        /* 将该页标记到此 zone 的 partial map */
        zone->partial_map |= (1U << page_idx);
    }

    /* 3. 从该页分配一个对象 */
    free_count_p = page_off(page_idx, HDR_OFF_FREE_COUNT);

    /* 在位图中找第一个空闲 slot */
    for (slot = 0; slot < (int)objs_per_page; slot++) {
        byte_offs = (uint8_t)(slot >> 3);
        bit_mask  = (uint8_t)(1U << (slot & 7));
        if (!(page_off(page_idx, HDR_OFF_BITMAP0 + byte_offs)[0] & bit_mask)) {
            page_off(page_idx, HDR_OFF_BITMAP0 + byte_offs)[0] |= bit_mask;
            break;
        }
    }
    if (slot >= (int)objs_per_page) {
        /* 位图损坏（free_count>0 但位图全满），不可恢复 */
        bm_exit_critical(primask);
        BM_LOG("slab alloc bitmap corrupt page=%d", page_idx);
        return NULL;
    }

    (*free_count_p)--;

    /* 页面满了，从 partial_map 中摘除 */
    if (*free_count_p == 0) {
        zone->partial_map &= ~(1U << page_idx);
    }

    bm_exit_critical(primask);

    return page_obj(page_idx, slot, obj_size);
}

/* ---- 释放 ---- */

void bm_slab_free(void *ptr)
{
    unsigned int page_idx;
    unsigned int slot;
    unsigned int obj_size;
    unsigned int objs_per_page;
    slab_zone_t *zone;
    uint8_t      *free_count_p;
    uint8_t      *size_class_p;
    uint8_t    *bitmap_bytes;
    uint32_t     primask;
    int          zi;

    if (ptr == NULL) {
        return;
    }

    page_idx = ptr_to_page(ptr);
    if (page_idx >= PAGE_COUNT) {
        BM_LOG("slab free invalid ptr %p", ptr);
        return;
    }

    size_class_p = page_off(page_idx, HDR_OFF_SIZE_CLASS);
    zi = (int)*size_class_p;
    if (zi >= BM_SLAB_NUM_CLASSES) {
        BM_LOG("slab free corrupted page=%d size_class=%d", page_idx, zi);
        return;
    }

    zone = &g_slab.zones[zi];
    obj_size = zone->obj_size;
    objs_per_page = zone->objs_per_page;

    slot = ptr_to_slot(ptr, page_idx, obj_size);
    if (slot >= objs_per_page) {
        BM_LOG("slab free bad slot=%d page=%d objs=%d", slot, page_idx, objs_per_page);
        return;
    }

    primask = bm_enter_critical();

    /* 在位图中清除该 slot，先检查是否已被释放（双重释放检测） */
    bitmap_bytes = page_off(page_idx, HDR_OFF_BITMAP0);
    {
        uint8_t slot_byte = slot >> 3;
        uint8_t slot_bit  = (uint8_t)(1U << (slot & 7));
        BM_ASSERT(bitmap_bytes[slot_byte] & slot_bit);  /* 双重释放：位图位已清零 */
        bitmap_bytes[slot_byte] &= (uint8_t)(~slot_bit);
    }

    free_count_p = page_off(page_idx, HDR_OFF_FREE_COUNT);
    (*free_count_p)++;

    /* 整页空闲 → 归还给 free_page_map */
    if (*free_count_p == (uint8_t)objs_per_page) {
        zone->partial_map &= ~(1U << page_idx);
        *size_class_p = HDR_FREE;
        *free_count_p = HDR_FREE;
        g_slab.free_page_map |= (1U << page_idx);
    } else {
        /* 有空闲对象 → 确保在 partial_map 中 */
        zone->partial_map |= (1U << page_idx);
    }

    bm_exit_critical(primask);
}

/* ---- 查询 ---- */

unsigned int bm_slab_free_pages(void)
{
    unsigned int count = 0;
    uint32_t map = g_slab.free_page_map;
    while (map) {
        count++;
        map &= map - 1;
    }
    return count;
}
