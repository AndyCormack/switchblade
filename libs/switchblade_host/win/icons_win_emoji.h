// Background emoji drawing for rows about to scroll into view. Direct2D needs several milliseconds
// for each color emoji, too slow to do on the UI thread while an arrow key is held.
#pragma once

#include <windows.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define SBW_EMOJI_WORKERS   3u
#define SBW_EMOJI_JOB_CAP   96u
#define SBW_EMOJI_READY_CAP 96u
#define SBW_EMOJI_SPEC_CAP  64u

typedef bool (*SbwEmojiDraw)(const uint8_t *spec, uint32_t len, uint32_t w, uint32_t h, uint8_t *dst);

typedef struct {
    uint64_t key;
    uint64_t src_hash;
    uint32_t w, h;
    uint32_t len;
    uint8_t  spec[SBW_EMOJI_SPEC_CAP];
} SbwEmojiJob;

typedef struct {
    uint64_t key;
    uint64_t src_hash;
    uint32_t w, h;
    uint8_t *rgba;
} SbwEmojiReady;

typedef struct {
    SRWLOCK            lock;
    CONDITION_VARIABLE wake;
    SbwEmojiDraw       draw;
    HANDLE             threads[SBW_EMOJI_WORKERS];
    uint32_t           thread_count;
    uint32_t           claimed;
    bool               shutdown;
    SbwEmojiJob        jobs[SBW_EMOJI_JOB_CAP]; // Nearest row first; rebuilt every frame.
    uint32_t           job_next, job_end;
    uint64_t           active[SBW_EMOJI_WORKERS];
    uint32_t           active_count;
    SbwEmojiReady      ready[SBW_EMOJI_READY_CAP];
    uint32_t           ready_count;
} SbwEmojiPool;

static DWORD WINAPI sbw_emoji_worker(LPVOID param) {
    SbwEmojiPool *p = (SbwEmojiPool *)param;
    // Threads sharing one Direct2D factory take turns, so each worker needs its own.
    sbw_dw_thread_factory_open();
    AcquireSRWLockExclusive(&p->lock);
    uint32_t me = p->claimed++;
    for (;;) {
        while (!p->shutdown && (p->job_next == p->job_end ||
                                p->ready_count + p->active_count >= SBW_EMOJI_READY_CAP)) {
            (void)SleepConditionVariableSRW(&p->wake, &p->lock, INFINITE, 0u);
        }
        if (p->shutdown) break;
        SbwEmojiJob job = p->jobs[p->job_next++];
        p->active[me] = job.key;
        p->active_count++;
        ReleaseSRWLockExclusive(&p->lock);

        uint8_t *rgba = (uint8_t *)calloc((size_t)job.w * job.h, 4u);
        if (rgba && !p->draw(job.spec, job.len, job.w, job.h, rgba)) {
            free(rgba);
            rgba = NULL;
        }

        AcquireSRWLockExclusive(&p->lock);
        p->active[me] = 0u;
        p->active_count--;
        if (rgba) p->ready[p->ready_count++] = (SbwEmojiReady){ job.key, job.src_hash, job.w, job.h, rgba };
    }
    ReleaseSRWLockExclusive(&p->lock);
    sbw_dw_thread_factory_close();
    return 0u;
}

static SbwEmojiPool *sbw_emoji_pool_create(SbwEmojiDraw draw) {
    SbwEmojiPool *p = (SbwEmojiPool *)calloc(1u, sizeof(SbwEmojiPool));
    if (!p) return NULL;
    InitializeSRWLock(&p->lock);
    InitializeConditionVariable(&p->wake);
    p->draw = draw;
    for (uint32_t i = 0u; i < SBW_EMOJI_WORKERS; i++) {
        HANDLE th = CreateThread(NULL, 0u, sbw_emoji_worker, p, 0u, NULL);
        if (!th) break;
        p->threads[p->thread_count++] = th;
    }
    if (p->thread_count == 0u) {
        free(p);
        return NULL;
    }
    return p;
}

static void sbw_emoji_pool_destroy(SbwEmojiPool *p) {
    if (!p) return;
    AcquireSRWLockExclusive(&p->lock);
    p->shutdown = true;
    ReleaseSRWLockExclusive(&p->lock);
    WakeAllConditionVariable(&p->wake);
    // Leak the pool rather than free it under a worker that is still drawing.
    DWORD done = WaitForMultipleObjects(p->thread_count, p->threads, TRUE, 2000u);
    for (uint32_t i = 0u; i < p->thread_count; i++) CloseHandle(p->threads[i]);
    if (done == WAIT_TIMEOUT || done == WAIT_FAILED) return;
    for (uint32_t i = 0u; i < p->ready_count; i++) free(p->ready[i].rgba);
    free(p);
}

// Takes the finished drawings and forgets last frame's queue. Returns how many `out` now holds.
static uint32_t sbw_emoji_pool_begin_frame(SbwEmojiPool *p, SbwEmojiReady out[SBW_EMOJI_READY_CAP]) {
    AcquireSRWLockExclusive(&p->lock);
    uint32_t n = p->ready_count;
    if (n > 0u) memcpy(out, p->ready, (size_t)n * sizeof(*out));
    p->ready_count = 0u;
    p->job_next = p->job_end = 0u;
    ReleaseSRWLockExclusive(&p->lock);
    return n;
}

static void sbw_emoji_pool_push(SbwEmojiPool *p, uint64_t key, uint64_t src_hash,
                                const uint8_t *spec, uint32_t len, uint32_t w, uint32_t h) {
    if (!p || !spec || len == 0u || len > SBW_EMOJI_SPEC_CAP) return;
    AcquireSRWLockExclusive(&p->lock);
    bool known = p->job_end >= SBW_EMOJI_JOB_CAP;
    for (uint32_t i = 0u; !known && i < SBW_EMOJI_WORKERS; i++) known = p->active[i] == key;
    for (uint32_t i = 0u; !known && i < p->ready_count; i++) known = p->ready[i].key == key;
    for (uint32_t i = 0u; !known && i < p->job_end; i++) known = p->jobs[i].key == key;
    if (!known) {
        SbwEmojiJob *j = &p->jobs[p->job_end++];
        *j = (SbwEmojiJob){ .key = key, .src_hash = src_hash, .w = w, .h = h, .len = len };
        memcpy(j->spec, spec, len);
    }
    ReleaseSRWLockExclusive(&p->lock);
    if (!known) WakeConditionVariable(&p->wake);
}
