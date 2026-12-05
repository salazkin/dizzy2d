#include "internal.h"

// A handful of worker threads and one call: parallel(count, job, context) runs job over
// 0..count on all cores and returns when it is done. The renderer uses it.

#define MAX_WORKERS 15
#define MIN_ITEMS 1024      // below this, waking threads costs more than it saves

// the few things windows and posix threads name differently
#ifdef _WIN32
#include <windows.h>
#define THREAD              static DWORD WINAPI
#define thread_start(run)   CreateThread(NULL, 0, run, NULL, 0, NULL)
#define thread_join(thread) (WaitForSingleObject(thread, INFINITE), CloseHandle(thread))
#define lock()              AcquireSRWLockExclusive(&mutex)
#define unlock()            ReleaseSRWLockExclusive(&mutex)
#define wait_for(signal)    SleepConditionVariableSRW(&signal, &mutex, INFINITE, 0)
#define wake_all(signal)    WakeAllConditionVariable(&signal)
#define core_count()        (int)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)
static HANDLE workers[MAX_WORKERS];
static SRWLOCK mutex = SRWLOCK_INIT;
static CONDITION_VARIABLE work = CONDITION_VARIABLE_INIT, done = CONDITION_VARIABLE_INIT;
#else
#include <pthread.h>
#include <unistd.h>
#define THREAD              static void *
#define thread_join(thread) pthread_join(thread, NULL)
#define lock()              pthread_mutex_lock(&mutex)
#define unlock()            pthread_mutex_unlock(&mutex)
#define wait_for(signal)    pthread_cond_wait(&signal, &mutex)
#define wake_all(signal)    pthread_cond_broadcast(&signal)
#define core_count()        (int)sysconf(_SC_NPROCESSORS_ONLN)
static pthread_t workers[MAX_WORKERS];
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t work = PTHREAD_COND_INITIALIZER, done = PTHREAD_COND_INITIALIZER;
static pthread_t thread_start(void *(*run)(void *)) {
    pthread_t thread;
    pthread_create(&thread, NULL, run, NULL);
    return thread;
}
#endif

static int worker_count;
static bool quit;

// the job in progress, cut into slices that threads take one at a time
static void (*job)(int from, int to, void *context);
static void *job_context;
static int item_count, slice_count, slices_taken, slices_done;

// call with the lock held; false when there is nothing left to take
static bool take_slice(void) {
    if (slices_taken == slice_count) return false;
    int from = item_count * slices_taken / slice_count;
    int to = item_count * (slices_taken + 1) / slice_count;
    slices_taken++;

    unlock();
    job(from, to, job_context);
    lock();

    if (++slices_done == slice_count) wake_all(done);
    return true;
}

THREAD worker(void *unused) {
    lock();
    while (!quit)
        if (!take_slice()) wait_for(work);
    unlock();
    return 0;
}

void parallel(int count, void (*run)(int from, int to, void *context), void *context) {
    if (count < MIN_ITEMS || !worker_count) {
        run(0, count, context);
        return;
    }
    lock();
    job = run;
    job_context = context;
    item_count = count;
    slice_count = worker_count + 1;
    slices_taken = slices_done = 0;

    wake_all(work);
    while (take_slice()) {}                             // the calling thread works too
    while (slices_done < slice_count) wait_for(done);
    unlock();
}

void parallel_start(void) {
    worker_count = core_count() - 1;
    if (worker_count < 0) worker_count = 0;
    if (worker_count > MAX_WORKERS) worker_count = MAX_WORKERS;
    for (int i = 0; i < worker_count; i++) workers[i] = thread_start(worker);
}

void parallel_stop(void) {
    lock();
    quit = true;
    wake_all(work);
    unlock();

    for (int i = 0; i < worker_count; i++) thread_join(workers[i]);
    worker_count = 0;
    quit = false;
}
