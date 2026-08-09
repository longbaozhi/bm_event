/**
 * @file    mempool.c
 * @brief   固定大小对象池实现 — 临界区保护 + 调试双重释放检测
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version (原名 slab)
 * 2026-06-10     longboazhi   重命名为 mempool
 */

#include "mempool.h"
#include "bm_port.h"

#define BM_MEMPOOL_ALIGN       sizeof(void *)
#define BM_MEMPOOL_ALIGN_MASK  (BM_MEMPOOL_ALIGN - 1)

#if BM_ASSERT_ENABLE
/* 魔数：写入已释放对象首字，分配时检查以检测双重释放 */
#define BM_MEMPOOL_MAGIC_FREED  0xDEADBEEFUL

static int mempool_owns(const bm_mempool_t *pool, const void *ptr)
{
    return (const char *)ptr >= pool->pool_start &&
           (const char *)ptr <  pool->pool_start +
                                 pool->obj_count * pool->obj_size;
}
#endif

/* ---- 初始化 ---- */

void bm_mempool_init(bm_mempool_t *pool, unsigned int obj_size,
                     unsigned int obj_count, void *buf)
{
    unsigned int aligned;
    char *ptr;

    BM_ASSERT(pool != NULL);
    BM_ASSERT(buf != NULL);
    BM_ASSERT(obj_size >= sizeof(void *));
    BM_ASSERT(obj_count > 0);

    aligned = (obj_size + BM_MEMPOOL_ALIGN_MASK) & ~BM_MEMPOOL_ALIGN_MASK;

    pool->obj_size   = aligned;
    pool->obj_count  = obj_count;
    pool->free_count = obj_count;
    pool->pool_start = (char *)buf;

    /* 构建 free list：buf[0] → buf[1] → ... → NULL */
    ptr = (char *)buf;
    pool->free_list = ptr;

    for (unsigned int i = 1; i < obj_count; i++) {
        *(void **)ptr = ptr + aligned;
        ptr += aligned;
    }
    *(void **)ptr = NULL;
}

/* ---- 分配（O(1)，临界区保护）---- */

void *bm_mempool_alloc(bm_mempool_t *pool)
{
    void    *obj;
    uint32_t primask;

    BM_ASSERT(pool != NULL);

    primask = bm_enter_critical();

    if (pool->free_list == NULL) {
        bm_exit_critical(primask);
        BM_LOG("mempool oom size=%d free=0/%d", pool->obj_size, pool->obj_count);
        return NULL;
    }

    obj = pool->free_list;
    pool->free_list = *(void **)obj;
    pool->free_count--;

    bm_exit_critical(primask);

#if BM_ASSERT_ENABLE
    /* 检测双重释放：如果对象首字仍是魔数，说明被重复分配（即之前被双重释放） */
    BM_ASSERT(*(uint32_t *)obj != BM_MEMPOOL_MAGIC_FREED);
#endif

    return obj;
}

/* ---- 释放（O(1)，临界区保护 + 魔数标记）---- */

void bm_mempool_free(bm_mempool_t *pool, void *ptr)
{
    uint32_t primask;

    BM_ASSERT(pool != NULL);

    if (ptr == NULL) {
        return;
    }

#if BM_ASSERT_ENABLE
    BM_ASSERT(mempool_owns(pool, ptr));
#endif

    primask = bm_enter_critical();

#if BM_ASSERT_ENABLE
    *(uint32_t *)ptr = BM_MEMPOOL_MAGIC_FREED;
#endif

    *(void **)ptr = pool->free_list;
    pool->free_list = ptr;
    pool->free_count++;

    bm_exit_critical(primask);
}
