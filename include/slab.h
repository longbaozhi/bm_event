/**
 * @file    slab.h
 * @brief   多级 size-class slab 分配器
 *
 * 从统一内存池分配 8/16/32/64 四种规格的小对象。
 * 页内使用位图追踪对象分配状态，非侵入式，零 per-object 开销。
 *
 * 设计参考 RT-Thread 内核 slab 分配器，简化后适配裸机 MCU。
 *
 * 分配：向上取整到最近 size class → 从对应 zone 的 partial 页取对象
 *       → 设置 bitmap 位 → free_count--
 *       → 无 partial 页则从 free 页池取新页 → 切割对象
 *
 * 释放：从 ptr 反推页 → 清除 bitmap 位 → free_count++
 *       → 整页空闲则归还页面池
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-06-10     longboazhi   Initial version
 */

#ifndef BM_SLAB_H__
#define BM_SLAB_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>
#include "bm_cfg.h"

/* ---- 常量 ---- */

#define BM_SLAB_SIZE_CLASS_8    0
#define BM_SLAB_SIZE_CLASS_16   1
#define BM_SLAB_SIZE_CLASS_32   2
#define BM_SLAB_SIZE_CLASS_64   3
#define BM_SLAB_NUM_CLASSES     4

#define BM_SLAB_OBJ_SIZE_8      8
#define BM_SLAB_OBJ_SIZE_16     16
#define BM_SLAB_OBJ_SIZE_32     32
#define BM_SLAB_OBJ_SIZE_64     64

/* ---- API ---- */

/**
 * @brief 初始化 slab 分配器
 */
void bm_slab_init(void);

/**
 * @brief 分配内存
 * @param size 请求字节数（1~64，向上取整到最近 size class）
 * @return 对象指针，失败返回 NULL
 */
void *bm_slab_alloc(size_t size);

/**
 * @brief 释放内存
 * @param ptr 由 bm_slab_alloc() 返回的有效指针
 */
void bm_slab_free(void *ptr);

/**
 * @brief 查询当前总空闲页数
 * @return 空闲页面数
 */
unsigned int bm_slab_free_pages(void);

#ifdef __cplusplus
}
#endif

#endif /* BM_SLAB_H__ */
