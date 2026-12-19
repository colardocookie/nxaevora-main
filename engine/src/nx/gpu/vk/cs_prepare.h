/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Compute pipeline jobs prepared after ProgramSetShaders: a fixed table of jobs with its own lock and condition
   variable, no Vulkan call and no guest call. The game thread queues a copy of the code; a pipeline worker makes it. */
#ifndef SNX_GPU_VK_CS_PREPARE_H
#define SNX_GPU_VK_CS_PREPARE_H
#include <stdint.h>

#define CS_PREPARE_MAX 1024u /* jobs in the fixed table */

typedef enum {
    CS_PREPARE_FREE = 0,
    CS_PREPARE_QUEUED,
    CS_PREPARE_MAKING,
    CS_PREPARE_READY,
    CS_PREPARE_FAILED,
    CS_PREPARE_TAKEN
} CsPrepareState;

typedef enum {
    CS_PREPARE_ADD_REFUSED = 0, /* full table, or no code */
    CS_PREPARE_ADD_QUEUED = 1,  /* a new job, now QUEUED */
    CS_PREPARE_ADD_SAME = 2     /* the key is known, no new job */
} CsPrepareAdd;

typedef enum {
    CS_PREPARE_TAKE_NONE = 0,      /* no job, or a job already TAKEN */
    CS_PREPARE_TAKE_READY = 1,     /* result moved out, the job is TAKEN */
    CS_PREPARE_TAKE_QUEUED = 2,    /* the job is TAKEN, the caller makes the pipeline */
    CS_PREPARE_TAKE_FAILED = 3,    /* the job failed, the caller makes the pipeline */
    CS_PREPARE_TAKE_OTHER_KEY = 4, /* READY with another key, the caller makes the pipeline */
    CS_PREPARE_TAKE_MAKING = 5     /* the job is MAKING; waiting names it for cs_prepare_wait */
} CsPrepareTake;

typedef struct CsPrepareJob CsPrepareJob;
/* The code, content and times of a job a worker took (QUEUED to MAKING). code stays valid until the worker ends the job. */
typedef struct {
    uint64_t content;
    uint32_t lx, ly, lz, shared, len;
    const uint8_t* code;
    uint64_t request_ns, take_ns;
} CsPrepareWork;

/* the shared size the QMD stores: rounded up to 256 bytes, 10 bits */
uint32_t cs_prepare_shared(uint32_t shared_bytes);
/* Queue a job by content, block and rounded shared size. code is a malloc'd host buffer of len bytes: the job keeps
   it on QUEUED, and this call frees it on SAME or REFUSED. A key in any state but FREE gives SAME. */
CsPrepareAdd cs_prepare_request(uint64_t content, uint32_t lx, uint32_t ly, uint32_t lz, uint32_t shared, uint8_t* code,
                                uint32_t len);
/* The oldest QUEUED job, set to MAKING. 0 when none is queued. */
int cs_prepare_take_queued(CsPrepareWork* work, CsPrepareJob** job);
int cs_prepare_ready(CsPrepareJob* job, uint64_t key, void* result); /* MAKING to READY, frees the code copy */
int cs_prepare_failed(CsPrepareJob* job);                             /* MAKING to FAILED, frees the code copy */
/* The dispatch lookup: READY with the key takes the result (TAKEN), QUEUED becomes TAKEN for the caller to make,
   MAKING names the job in *waiting. */
CsPrepareTake cs_prepare_take(uint64_t content, uint32_t lx, uint32_t ly, uint32_t lz, uint32_t shared, uint64_t key,
                              void** result, CsPrepareJob** waiting);
/* Wait while the job is MAKING, then its state (READY or FAILED). */
CsPrepareState cs_prepare_wait(CsPrepareJob* job);
CsPrepareState cs_prepare_query(uint64_t content, uint32_t lx, uint32_t ly, uint32_t lz, uint32_t shared);
/* The pipeline worker share: how many workers may have a compute job now, and whether another may take one. */
int cs_prepare_worker_share(int threads);
int cs_prepare_compute_first(int threads, int active);
/* The pipeline workers' wake, called with no cs_prepare lock held after a job becomes QUEUED. */
void cs_prepare_set_wake(void (*wake)(void));
/* Free the jobs; release runs for each READY result with no cs_prepare lock held. */
void cs_prepare_clear(void (*release)(void*));
/* compute.c, game thread: copy the program code into a job and queue it. No Vulkan call. */
void vk_compute_prepare(uint64_t code_pa, uint32_t lx, uint32_t ly, uint32_t lz, uint32_t shared_bytes);
#endif
