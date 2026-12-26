// The part of libdispatch the host uses: queues on plain threads, semaphores, timers, one-time calls (apple_compat.c). Blocks need the small runtime there.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef struct compat_dispatch *dispatch_queue_t, *dispatch_semaphore_t, *dispatch_source_t, *dispatch_group_t, *dispatch_object_t; typedef uint64_t dispatch_time_t; typedef void (*dispatch_function_t)(void *); typedef long dispatch_once_t;
typedef const struct compat_source_type *dispatch_source_type_t; typedef void *dispatch_queue_attr_t;
#define DISPATCH_TIME_NOW 0ull
#define DISPATCH_TIME_FOREVER (~0ull)
#define DISPATCH_QUEUE_SERIAL ((dispatch_queue_attr_t)0)
#define DISPATCH_QUEUE_PRIORITY_HIGH 2
#define DISPATCH_QUEUE_PRIORITY_DEFAULT 0
#define DISPATCH_QUEUE_PRIORITY_LOW (-2)
#define DISPATCH_QUEUE_PRIORITY_BACKGROUND (-32768)
extern const struct compat_source_type compat_source_timer, compat_source_signal;
#define DISPATCH_SOURCE_TYPE_TIMER (&compat_source_timer)
#define DISPATCH_SOURCE_TYPE_SIGNAL (&compat_source_signal)
dispatch_queue_t dispatch_get_global_queue(long id, unsigned long flags); dispatch_queue_t dispatch_queue_create(const char *label, dispatch_queue_attr_t attr); dispatch_queue_t dispatch_get_main_queue(void);
static inline dispatch_queue_attr_t dispatch_queue_attr_make_with_qos_class(dispatch_queue_attr_t a, unsigned q, int r) { (void)q; (void)r; return a; }
void dispatch_async_f(dispatch_queue_t q, void *ctx, dispatch_function_t f); void dispatch_sync_f(dispatch_queue_t q, void *ctx, dispatch_function_t f); void dispatch_after_f(dispatch_time_t when, dispatch_queue_t q, void *ctx, dispatch_function_t f);
dispatch_time_t dispatch_time(dispatch_time_t base, int64_t ns); void dispatch_release(void *o); void dispatch_retain(void *o); void dispatch_resume(void *o);
dispatch_semaphore_t dispatch_semaphore_create(intptr_t v); intptr_t dispatch_semaphore_signal(dispatch_semaphore_t s); intptr_t dispatch_semaphore_wait(dispatch_semaphore_t s, dispatch_time_t until);
void dispatch_once_f(dispatch_once_t *p, void *ctx, dispatch_function_t f); void dispatch_apply_f(size_t n, dispatch_queue_t q, void *ctx, void (*f)(void *, size_t));
dispatch_source_t dispatch_source_create(dispatch_source_type_t t, uintptr_t handle, uintptr_t mask, dispatch_queue_t q); void dispatch_source_set_timer(dispatch_source_t s, dispatch_time_t start, uint64_t interval, uint64_t leeway);
void dispatch_source_set_event_handler_f(dispatch_source_t s, dispatch_function_t f); void dispatch_set_context(void *o, void *ctx); void dispatch_source_cancel(dispatch_source_t s);
#if __BLOCKS__
typedef void (^dispatch_block_t)(void);
void dispatch_async(dispatch_queue_t q, dispatch_block_t b); void dispatch_sync(dispatch_queue_t q, dispatch_block_t b); void dispatch_after(dispatch_time_t when, dispatch_queue_t q, dispatch_block_t b); void dispatch_once(dispatch_once_t *p, dispatch_block_t b);
void dispatch_apply(size_t n, dispatch_queue_t q, void (^b)(size_t)); void dispatch_source_set_event_handler(dispatch_source_t s, dispatch_block_t b);
#endif
#ifdef __cplusplus
}
#endif
