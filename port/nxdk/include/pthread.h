/* The part of pthreads Lumen's core uses, over nxdk's C11 threads (<threads.h>): threads, mutexes and condition
 * variables, nothing else. */
#ifndef LUMEN_NXDK_PTHREAD_H
#define LUMEN_NXDK_PTHREAD_H

#include <stdlib.h>
#include <threads.h>
#include <time.h>

typedef thrd_t pthread_t;
typedef mtx_t pthread_mutex_t;
typedef cnd_t pthread_cond_t;
typedef struct pthread_attr { int detached; } pthread_attr_t;
typedef int pthread_mutexattr_t;
typedef int pthread_condattr_t;

enum { PTHREAD_CREATE_JOINABLE = 0, PTHREAD_CREATE_DETACHED = 1 };

#define PTHREAD_MUTEX_INITIALIZER { 0 }

static inline int pthread_attr_init(pthread_attr_t *a) { a->detached = 0; return 0; }
static inline int pthread_attr_destroy(pthread_attr_t *a) { (void)a; return 0; }
static inline int pthread_attr_setdetachstate(pthread_attr_t *a, int state) { a->detached = state == PTHREAD_CREATE_DETACHED; return 0; }

typedef struct lm_nxdk_thread_start {
	void *(*function)(void *);
	void *argument;
} lm_nxdk_thread_start;
/* thrd_start_t returns int; a pthread's routine returns a pointer. nxdk's thrd_create runs this on the new thread. */
int lm_nxdk_thread_main(void *start);

static inline int pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*function)(void *), void *argument)
{
	lm_nxdk_thread_start *start = (lm_nxdk_thread_start *)malloc(sizeof *start);
	if (!start)
		return 12;
	start->function = function;
	start->argument = argument;
	if (thrd_create(thread, lm_nxdk_thread_main, start) != thrd_success) {
		free(start);
		return 11;
	}
	if (attr && attr->detached)
		thrd_detach(*thread);
	return 0;
}
static inline int pthread_join(pthread_t thread, void **result)
{
	int code = 0;
	const int r = thrd_join(thread, &code);
	if (result)
		*result = 0;
	return r == thrd_success ? 0 : 22;
}

static inline int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) { (void)a; return mtx_init(m, mtx_plain) == thrd_success ? 0 : 22; }
static inline int pthread_mutex_destroy(pthread_mutex_t *m) { mtx_destroy(m); return 0; }
static inline int pthread_mutex_lock(pthread_mutex_t *m) { return mtx_lock(m) == thrd_success ? 0 : 22; }
static inline int pthread_mutex_unlock(pthread_mutex_t *m) { return mtx_unlock(m) == thrd_success ? 0 : 22; }

static inline int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) { (void)a; return cnd_init(c) == thrd_success ? 0 : 22; }
static inline int pthread_cond_destroy(pthread_cond_t *c) { cnd_destroy(c); return 0; }
static inline int pthread_cond_signal(pthread_cond_t *c) { return cnd_signal(c) == thrd_success ? 0 : 22; }
static inline int pthread_cond_broadcast(pthread_cond_t *c) { return cnd_broadcast(c) == thrd_success ? 0 : 22; }
static inline int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) { return cnd_wait(c, m) == thrd_success ? 0 : 22; }
/* abstime is on CLOCK_REALTIME, which nxdk's TIME_UTC is; 110 is ETIMEDOUT. */
static inline int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *abstime)
{
	const int r = cnd_timedwait(c, m, abstime);
	return r == thrd_success ? 0 : r == thrd_timedout ? 110 : 22;
}

#endif
