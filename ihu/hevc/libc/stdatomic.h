/* stdatomic.h for FFmpeg's HEVC decoder on the unit: one thread, so plain memory */
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef int atomic_int; typedef unsigned atomic_uint; typedef intptr_t atomic_intptr_t; typedef uintptr_t atomic_uintptr_t; typedef int atomic_flag;
typedef size_t atomic_size_t; typedef long long atomic_llong; typedef int atomic_bool;
typedef enum { memory_order_relaxed, memory_order_consume, memory_order_acquire, memory_order_release, memory_order_acq_rel, memory_order_seq_cst } memory_order;
#define ATOMIC_VAR_INIT(v) (v)
#define atomic_init(p, v) (*(p) = (v))
#define atomic_load(p) (*(p))
#define atomic_load_explicit(p, o) (*(p))
#define atomic_store(p, v) (*(p) = (v))
#define atomic_store_explicit(p, v, o) (*(p) = (v))
#define atomic_fetch_add(p, v) ((*(p) += (v)) - (v))
#define atomic_fetch_add_explicit(p, v, o) ((*(p) += (v)) - (v))
#define atomic_fetch_sub(p, v) ((*(p) -= (v)) + (v))
#define atomic_fetch_sub_explicit(p, v, o) ((*(p) -= (v)) + (v))
#define atomic_fetch_or_explicit(p, v, o) ((*(p) |= (v)) & ~0 ? *(p) : *(p))
#define atomic_exchange_explicit(p, v, o) __atomic_exchange_n(p, v, __ATOMIC_RELAXED)
#define atomic_compare_exchange_strong_explicit(p, e, v, s, f) __atomic_compare_exchange_n(p, e, v, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)
#define atomic_compare_exchange_strong(p, e, v) __atomic_compare_exchange_n(p, e, v, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)
#define atomic_thread_fence(o) ((void)0)
