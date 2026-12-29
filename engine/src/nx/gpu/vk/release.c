/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* Releases the game can observe: a semaphore or report written for the CPU to poll, a syncpoint incremented. The
   console's GPU makes everything before a release visible in memory first, so storage results recorded before it
   land before it happens. Landing them with a vk_finish at each release left the GPU thread waiting for most of
   one game's frame. A release now waits in a queue instead, gated on the submit that holds the work before it, and the
   GPU thread goes on recording. The release thread waits for that submit on the GPU, lands its results and performs
   the releases it gates, in order. Whoever needs a queued release sooner (a stream that reads the semaphore, or writes
   over it) performs it itself.
   The compute queue's results are waited for the same way (its batches, put aside, land in order), and so are
   fragment programs' storage images (their copies recorded at the release, vk_gfx_image_put_aside).
   A release also tells the CPU that the GPU got there, and the CPU may then write what the commands after it read: on
   the console those run at once, ahead of the CPU. One game rewrites its characters' bone matrices and the bone slots
   in their vertices once a release in the middle of its frame shows. Performed as soon as the GPU thread met it, the
   draws after it read the next frame's slots there, and vertices flew to other characters. So the stream holds its
   releases until it stops, at its end or at a wait (vk_release_submit), when the commands after them have read guest
   memory, and the ones no GPU work holds are performed then. */
#include "nx/gpu/vk/perf_small.h"
#include <stdlib.h>
#include <string.h>
#include "common/utilities/common.h"
#include "common/utilities/endian.h"
#include "nx/gpu/gpu.h"
#include "nx/gpu/vk/vk.h"
#include "nx/gpu/vk/pending_pages.h"
#include "nx/gpu/vk/pipe_overlap.h"
#include "nx/gpu/vk/release_page_mask.h"
#include "nx/hle/services/nvdrv.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/plat.h"
#include "nx/runtime/platform/tracy.h" /* tests/vulkan_release.c stubs vk.h */
#include "nx/gpu/vk/xfb_order.h"
#include "nx/gpu/perf_times.h"
#include "nx/gpu/perf_sample.h"
#include "nx/memory/own.h"

typedef struct {
    u64 gate;  /* the graphics submit whose completion it waits for */
    u64 cgate; /* and the compute batch, 0 for none */
    u64 gva;   /* the payload's address, or 0 for a syncpoint increment */
    u32 id, len;
    u8 data[16];
    u8 superseded; /* payload and page references removed, FIFO slot still owns any predicate */
    /* samples: a samples-passed report of query.c's counter qch, whose value is the count of its segments [qfirst,
       qend), known once the gate is done. data holds the timestamp after it. Its gate is the submit being recorded when
       it came, which whoever needs the release submits (submit_through), and the end of the GPFIFO submission */
    int samples;
    u32 qch;
    u64 qfirst, qend;
    /* a samples report's render enable predicate (query.c): 0 none made, slot + 1 while it holds one, or what the count
       is known to be without the GPU, PRED_ZERO or PRED_NONZERO, or PRED_NONE when no predicate can be had */
    int pred;
    u8 cpu_valid; /* a single GPU page, including a cached translation miss */
    u8 pm_state; /* owns one reference in g_rpage_mask */
    u64 cpu;      /* its backing address at enqueue, zero if unmapped */
} Release;
enum { PRED_NONE = -3, PRED_ZERO = -2, PRED_NONZERO = -1 };
#define RQ_N   1024 /* queued releases at most: a full queue performs its oldest at once */
#define SYNC_N 128  /* nvdrv's syncpoint ids */

_Static_assert(RQ_N == REL_PM_RQ_N && RQ_N == REL_PM_SLOTS, "one release bucket per possible queue slot");
static Release g_rq[RQ_N];
SNX_CACHELINE_ALIGN static u64 g_rhead; /* releases queued */
SNX_CACHELINE_ALIGN static u64 g_rheld; /* first release still held by the stream */
int g_perf_release_mask;
static RelPageMask g_rpage_mask; /* under g_rlock */
SNX_CACHELINE_ALIGN static u64 g_rtail; /* releases performed */
SNX_CACHELINE_ALIGN static u32 g_rperforming; /* dequeued payloads still writing guest memory, under g_rlock */
static u32 g_ractive_payloads; /* excludes syncpoint increments, under g_rlock */
static u32 g_rincr[SYNC_N];  /* increments queued per syncpoint */
SNX_CACHELINE_ALIGN static PMutex g_rlock = PMUTEX_INIT;
static PCond g_rcv;
static int g_rthread;
/* the guest pages queued payloads cover, so a read or write that meets none (almost all) skips the queue: added when a
   payload is queued, removed when it is written, both under vk_lock, and a mapping change drains the queue before any
   translation changes (vkr_mapping_begin), so a payload loses the pages it gained */
static PendPages g_rpages = {.also = &g_pend_any};
u64 g_vk_release_forwards;

/* The queued payloads by the guest words they write: for each 4-byte word, the latest release queued over it and how
   many are, so the render enable finds the release that decides a count without looking through the queue
   (count_queued), where one game keeps hundreds of reports a frame. A payload that isn't whole words of
   one mapped page is counted in g_rodd instead, and while there is one the queue is looked through. Under g_rlock */
#define RIX_N 8192 /* twice four words for each release the queue holds: half full at most */
static struct {
    u64 word; /* its guest address, 0 for an empty entry */
    u64 seq;  /* the latest release queued over it, by its queue number */
    u32 n;    /* the releases queued over it */
} g_rix[RIX_N];
static u64 g_rodd;
static u32 rix_home(u64 word) { return (u32)((word >> 2) * 0x9E3779B97F4A7C15ull >> 51) & (RIX_N - 1); }
static u32 rix_find(u64 word) {
    u32 i = rix_home(word);
    while (g_rix[i].word && g_rix[i].word != word) i = (i + 1) & (RIX_N - 1);
    return i;
}
/* the word of the release queued as seq: its latest */
static void rix_add(u64 word, u64 seq) {
    u32 i = rix_find(word);
    g_rix[i].word = word;
    g_rix[i].seq = seq;
    g_rix[i].n++;
}
/* the oldest release over word is performed: an entry left with none goes, the ones after it in its run moving back
   (linear probing's deletion, without tombstones) */
static void rix_remove(u64 word) {
    u32 i = rix_find(word), j, k;
    if (!g_rix[i].word || --g_rix[i].n) return;
    g_rix[i].word = 0;
    for (j = (i + 1) & (RIX_N - 1); g_rix[j].word; j = (j + 1) & (RIX_N - 1)) {
        k = rix_home(g_rix[j].word);
        /* it stays when its home is cyclically within (i, j] */
        if (i <= j ? i < k && k <= j : i < k || k <= j) continue;
        g_rix[i] = g_rix[j];
        /* emptied whole: rix_add counts up from the slot's n, and a count left here made the next word there never
           go, until the full table left rix_find probing forever (the GPU thread hung in release) */
        g_rix[j].word = 0;
        g_rix[j].n = 0;
        i = j;
    }
}
/* a payload release is queued as seq or performed (delta -1) */
static void rix_track(Release* r, u64 seq, int delta) {
    if (delta > 0) {
        r->cpu_valid = (r->gva & 4095) + r->len <= 4096;
        r->cpu = r->cpu_valid ? gmmu_translate(r->gva) : 0;
        r->pm_state = g_perf_release_mask
                          ? rel_pm_add_slot(&g_rpage_mask, (uint16_t)(seq % RQ_N), seq, r->cpu_valid, r->cpu, r->len)
                          : 0;
    } else if (r->pm_state) {
        rel_pm_remove_slot(&g_rpage_mask, (uint16_t)(seq % RQ_N), r->pm_state, r->cpu, r->len);
        r->pm_state = 0;
    }
    g_ractive_payloads += delta;
    if (!r->cpu || (r->cpu & 3) || (r->len & 3) || (r->cpu & 4095) + r->len > 4096) {
        g_rodd += delta;
        return;
    }
    for (u32 o = 0; o < r->len; o += 4) {
        if (delta > 0)
            rix_add(r->cpu + o, seq);
        else
            rix_remove(r->cpu + o);
    }
}

/* gmem_write's three steps, each timed (PERF-32's split, research 04:3x): the same calls in the same order */
static void write_timed(u64 gva, const void* src, u64 size) {
    if (!size) return;
    const u64 t0 = plat_ns();
    gmem_before_write(gva, size);
    const u64 t1 = plat_ns();
    gmem_write_raw(gva, src, size);
    const u64 t2 = plat_ns();
    gpu_mem_written_by(gva, size, GPU_WRITER_RELEASE);
    const u64 t3 = plat_ns();
    perf_wait_note(PW_HOOKS, NULL, t1 - t0);
    perf_wait_note(PW_COPY, NULL, t2 - t1);
    perf_wait_note(PW_WRITTEN, NULL, t3 - t2);
}
/* One batch per outermost hold under vk_lock. Keep the first payload in g_rperforming through
   publication so readers cannot observe an idle release queue while the stamps are missing. */
#define NOTICE_N 4096u
static u64 g_notice_gva[NOTICE_N], g_notice_size[NOTICE_N];
static u32 g_notice_n, g_notice_depth;
static int g_notice_open;
static void write_deferred(u64 gva, const void* src, u64 size) {
    if (!g_notice_open) {
        gpu_mem_notice_begin();
        g_notice_open = 1;
        pm_lock(&g_rlock);
        g_rperforming++;
        pm_unlock(&g_rlock);
    }
    const u64 t0 = g_perf_probes ? plat_ns() : 0;
    gmem_before_write(gva, size);
    const u64 t1 = g_perf_probes ? plat_ns() : 0;
    gmem_write_raw(gva, src, size);
    if (g_perf_probes) {
        const u64 t2 = plat_ns();
        perf_wait_note(PW_HOOKS, NULL, t1 - t0);
        perf_wait_note(PW_COPY, NULL, t2 - t1);
    }
    if (g_notice_n < NOTICE_N) {
        g_notice_gva[g_notice_n] = gva;
        g_notice_size[g_notice_n++] = size;
    } else
        gpu_mem_written_by(gva, size, GPU_WRITER_RELEASE);
}
static void notice_close(void) {
    const u64 t0 = g_perf_probes ? plat_ns() : 0;
    gpu_mem_written_many(g_notice_gva, g_notice_size, g_notice_n);
    if (g_perf_probes) perf_wait_note(PW_WRITTEN, NULL, plat_ns() - t0);
    g_notice_n = g_notice_open = 0;
    gpu_mem_notice_end();
    pm_lock(&g_rlock);
    g_rperforming--;
    if (g_rtail == g_rhead && !g_rperforming) __atomic_store_n(&g_gpu_releases, 0, __ATOMIC_RELEASE);
    pm_unlock(&g_rlock);
}
static void perform(Release* r) {
    if (r->samples) { /* the count, as the report's structure size says: one word, or the value and the timestamp */
        const int timed = g_perf_probes;
        const u64 q0 = timed ? plat_ns() : 0;
        u64 v = vk_query_value(r->qch, r->qfirst, r->qend);
        if (timed) perf_wait_note(PW_QUERY, NULL, plat_ns() - q0);
        if (r->len == 4)
            snx_st_le32(r->data, (u32)v);
        else
            snx_st_le64(r->data, v);
    }
    vk_result_begin();
    /* PERF-33: a release with gate 0 (nothing pending) was never registered, release() registers gated ones only */
    if (r->gva && r->gate && g_perf_probes) perf_sub_landed(&g_perf, r->gate, plat_ns());
    if (r->gva && g_notice_depth)
        write_deferred(r->gva, r->data, r->len);
    else if (r->gva && g_perf_probes)
        write_timed(r->gva, r->data, r->len);
    else if (r->gva)
        gmem_write_by(r->gva, r->data, r->len, GPU_WRITER_RELEASE);
    else
        syncpt_add_quiet(r->id, 1); /* under vk_lock: the events it reaches are signaled as it is let go */
    vk_result_end();
}
void vk_release_events(void) { syncpt_events(); }
/* lands the results of every submit up to gate and compute batch up to cgate (they have finished) and performs the
   releases they gate, in order */
static _Thread_local int t_release_thread; /* SNX_ARCEUS_PERF_TIMES times this thread's holds only */
/* PERF-36G: the hold's phase for a GPU-thread wait that begins in it, with the probes only. Returns the one before */
static int hold_phase(int phase) {
    const int was = __atomic_load_n(&g_vk_hold_phase, __ATOMIC_RELAXED);
    __atomic_store_n(&g_vk_hold_phase, phase, __ATOMIC_RELAXED);
    return was;
}
static void release_through(u64 gate, u64 cgate) {
    const u64 lock0 = g_perf_times && t_release_thread ? plat_ns() : 0; /* and its wait for vk_lock (PERF-14) */
    vk_lock();
    const int phase0 = g_perf_probes ? hold_phase(VKH_COMPUTE) : 0;
    if (g_perf_probes) { /* PERF-36G: would PERF-36's pick find ownership active (its fallback) */
        __atomic_fetch_add(&g_perf_vkx.holds, 1, __ATOMIC_RELAXED);
        if (__atomic_load_n(&g_own_any, __ATOMIC_ACQUIRE))
            __atomic_fetch_add(&g_perf_vkx.holds_owned, 1, __ATOMIC_RELAXED);
    }
    const u64 held = lock0 ? plat_ns() : 0;
    const u64 outputs0 = held ? __atomic_load_n(&g_perf.wb_total, __ATOMIC_RELAXED) : 0;
    vk_result_begin();
    vk_compute_land_through(cgate);
    const u64 compute = held ? plat_ns() : 0; /* PERF-27: the hold by part */
    if (g_perf_probes) hold_phase(VKH_GRAPHICS);
    vk_land_through_release(gate);
    const u64 graphics = held ? plat_ns() : 0;
    vk_result_end();
    if (g_perf_probes) hold_phase(VKH_RELEASES);
    /* Preserve per-write order diagnostics and detailed stamp accounting. */
    const int batch = (g_perf_small & PSM_NOTICE) && g_perf_times <= 1 &&
                      __atomic_load_n(&g_xfb_order_on, __ATOMIC_RELAXED) <= 0;
    if (batch) g_notice_depth++;
    for (;;) {
        Release r;
        u64 r0 = held && g_perf_probes ? plat_ns() : 0, own = 0; /* PERF-29: a release's queue work and its own */
        pm_lock(&g_rlock);
        if (g_rtail == g_rheld || g_rq[g_rtail % RQ_N].gate > gate || g_rq[g_rtail % RQ_N].cgate > cgate) {
            pm_unlock(&g_rlock);
            break;
        }
        r = g_rq[g_rtail % RQ_N];
        if (r.gva && !r.superseded) rix_track(&r, g_rtail, -1);
        g_rtail++;
        if (r.pred > 0) vk_query_pred_drop((u32)r.pred - 1); /* the draws recorded with it may still hold it */
        if (r.gva && !r.superseded) {
            /* Publish the in-flight write before dropping its pending-page entry. */
            __atomic_store_n(&g_rperforming, g_rperforming + 1, __ATOMIC_RELEASE);
            pend_add(&g_rpages, r.gva, r.len, -1);
        }
        if (!r.gva) {
            /* release_value sees the transfer from queued to completed atomically. */
            const u64 p0 = r0 ? plat_ns() : 0;
            perform(&r);
            if (r0) own = plat_ns() - p0;
            if (r.id < SYNC_N) g_rincr[r.id]--;
            if (g_perf_times) perf_tail_performed(&g_perf, g_rtail - 1, plat_ns());
        }
        if (g_rtail == g_rhead && !g_rperforming) __atomic_store_n(&g_gpu_releases, 0, __ATOMIC_RELEASE);
        pm_unlock(&g_rlock);
        if (r.superseded) continue;
        const u64 r1 = r0 ? plat_ns() : 0;
        if (r.gva) {
            /* Write hooks can reenter. Keep readers taking vk_lock until the stamp is visible. */
            perform(&r);
            pm_lock(&g_rlock);
            __atomic_store_n(&g_rperforming, g_rperforming - 1, __ATOMIC_RELEASE);
            if (g_rtail == g_rhead && !g_rperforming) __atomic_store_n(&g_gpu_releases, 0, __ATOMIC_RELEASE);
            pm_unlock(&g_rlock);
        }
        if (r0) {
            if (r.gva) own = plat_ns() - r1;
            perf_release_add(&g_perf_p29, !r.gva ? PRL_SYNC : r.samples ? PRL_SAMPLES : PRL_PAYLOAD, own,
                             r1 - r0 - (r.gva ? 0 : own));
        }
    }
    if (batch && !--g_notice_depth && g_notice_open) notice_close();
    if (held) {
        const u64 end = plat_ns(), outputs = __atomic_load_n(&g_perf.wb_total, __ATOMIC_RELAXED) - outputs0;
        perf_caps_hold(&g_perf_caps, compute - held, graphics - compute, end - graphics);
        perf_time_add(&g_perf, PT_RELEASE_HOLD, end - held);
        perf_time_add(&g_perf, PT_REL_LOCK_ALL, held - lock0);
        perf_rel_interval(&g_perf, REL_LOCK, lock0, held, 0);
        perf_rel_interval(&g_perf, REL_HOLD, held, end, outputs); /* the outputs landed under this hold */
    }
    if (g_perf_probes) hold_phase(phase0); /* a nested hold gives back its caller's */
    vk_unlock();
    if (g_perf_times) perf_tail_freed(&g_perf, plat_ns());
}
u64 vk_release_gain_gen(void) { return __atomic_load_n(&g_rpages.gain_gen, __ATOMIC_ACQUIRE); }
int vk_release_pages_hit(u64 gva, u64 len) { return len && pend_hit(&g_rpages, gva, len); } /* PERF-37 */
static void release_thread(void* p) {
    plat_thread_role(PLAT_ROLE_RELEASE);
    (void)p;
    SNX_THREAD_NAME("Vulkan release");
    t_release_thread = 1;
    if (g_perf_times) g_perf_release_thread = 1; /* PERF-27: buffer.c's landings, told apart by thread */
    for (;;) {
        u64 gate, cgate;
        pm_lock(&g_rlock);
        while (g_rtail == g_rheld) {
            pc_wait(&g_rcv, &g_rlock, -1);
            if (g_perf_probes) /* woken with something let go, or for nothing (research 12:38) */
                __atomic_fetch_add(g_rtail != g_rheld ? &g_perf_handoff.rwait_work : &g_perf_handoff.rwait_idle, 1,
                                   __ATOMIC_RELAXED);
        }
        gate = g_rq[g_rtail % RQ_N].gate;
        cgate = g_rq[g_rtail % RQ_N].cgate;
        pm_unlock(&g_rlock);
        SNX_ZONE(z_release, "vk release");
        perf_thread_sample(PTH_RELEASE); /* PERF-31, with SNX_ARCEUS_PERF_PROBES */
        const u64 wait0 = g_perf_times ? plat_ns() : 0;
        vk_wait_submit(gate);
        if (g_perf_times) {
            const u64 now = plat_ns();
            perf_rel_interval(&g_perf, REL_GPU, wait0, now, 0); /* before tail_done, which reads it */
            perf_tail_done(&g_perf, gate, now);
        }
        const u64 cwait0 = g_perf_times ? plat_ns() : 0;
        vk_compute_wait(cgate);
        if (g_perf_times) perf_rel_interval(&g_perf, REL_GPU, cwait0, plat_ns(), 0);
        {
            SNX_ZONE(z, "land and release");
            release_through(gate, cgate);
            SNX_ZONE_END(z);
        }
    }
}

/* the submit gate names, recorded still: submitted now, so waiting for it ends (vk_lock) */
static void submit_through(u64 gate) {
    if (gate > vk_last_submit()) {
        perf_submit_why(SW_RELEASE);
        vk_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
    }
}
/* r once everything recorded before it has landed and the stream has stopped (g_rheld) */
/* PERF-33 (research 05:16): the one place a result is queued for the release thread, sub the submission it is
   recorded in. Every producer calls it where it queues one, under vk_lock, testing the switch first. The count
   reads it, and a later gate of the increment will, not a list of kinds. A landing never registered is counted */
void vk_release_result(u64 sub, int kind) {
    perf_sub_carry(&g_perf, sub, kind);
    perf_handoff_result(&g_perf_handoff, kind, g_vk_drawn); /* its place among the frame's draws (research 08:52) */
}
static void release(Release* r) {
    SNX_ZONE_V(z, "vk release queue", r->samples);
    vk_lock();
    vk_rt_publish_linear();
    vk_gfx_image_put_aside();
    r->cgate = vk_compute_put_aside();
    /* the work before it: none when nothing is pending (a samples-passed report always waits for the GPU, its count
       is the draws'). Else results of earlier submits are older, and the submit being recorded holds the rest (and a
       samples-passed report's counts). The release waits for that submit without submitting it now: whoever needs the
       release submits it (submit_through), and so do the end of the GPFIFO submission and a wait in it (stream_end).
       Submitting at each release made Pokemon Legends Z-A submit about 150 times a frame, with storage results
       pending through most of its releases */
    u64 recording = vk_submit_number();
    if (!r->samples && !vk_buf_pending_landing() && !vk_gfx_image_in_flight(0) && !r->cgate)
        r->gate = 0;
    else
        r->gate =
            r->samples || vk_buf_pending_unsubmitted() || vk_gfx_image_in_flight(1) ? recording : vk_last_submit();
    int full_unheld = 0;
    pm_lock(&g_rlock);
    if (g_rhead - g_rtail == RQ_N) { /* full: the oldest goes now, held or not */
        full_unheld = !(g_perf_small & PSM_WAKE) || g_rheld != g_rhead;
        g_rheld = g_rhead;
        u64 oldest = g_rq[g_rtail % RQ_N].gate, coldest = g_rq[g_rtail % RQ_N].cgate;
        pm_unlock(&g_rlock);
        submit_through(oldest);
        vk_wait_submit(oldest);
        vk_compute_wait(coldest);
        release_through(oldest, coldest);
        pm_lock(&g_rlock);
    }
    /* Gates cover the entire queued prefix even if ordinary reads already landed
       the batches belonging to earlier releases. */
    if (g_rhead != g_rtail) {
        const Release* prev = &g_rq[(g_rhead - 1) % RQ_N];
        if (r->gate < prev->gate) r->gate = prev->gate;
        if (r->cgate < prev->cgate) r->cgate = prev->cgate;
    }
    if (g_perf_probes && r->gva && r->gate) vk_release_result(r->gate, r->samples ? PCY_SAMPLES : PCY_PAYLOAD);
    if (r->gva) rix_track(r, g_rhead, 1);
    /* SNX_ARCEUS_PERF_TIMES: a present's increment starts its tail, under g_rlock so its perform comes after */
    if (!r->gva && g_perf_times && gpu_on_gpu_thread() && perf_tail_take(&g_perf)) {
        u64 submitted, done;
        vk_submit_progress(&submitted, &done);
        perf_count(&g_perf, PC_REL_DEPTH, g_rhead - g_rtail); /* queued and not yet performed */
        perf_tail_queued(&g_perf, g_rhead, r->gate, submitted, done, plat_ns());
    }
    g_rq[g_rhead % RQ_N] = *r;
    __atomic_store_n(&g_rhead, g_rhead + 1, __ATOMIC_RELEASE);
    if (r->gva) pend_add(&g_rpages, r->gva, r->len, 1);
    if (!r->gva && r->id < SYNC_N) g_rincr[r->id]++;
    __atomic_store_n(&g_gpu_releases, 1, __ATOMIC_RELEASE);
    if (!g_rthread) {
        pc_init(&g_rcv);
        g_rthread = 1;
        if (plat_thread(release_thread, NULL, (size_t)1 << 20)) {
            char why[256];
            fatal("could not start the GPU release thread: %s", snx_os_error(why, sizeof why));
        }
    }
    if (full_unheld && g_rtail != g_rheld) pc_broadcast(&g_rcv);
    pm_unlock(&g_rlock);
    vk_unlock();
}

void vk_release_write(u64 gva, const void* data, u32 len) {
    Release r;
    memset(&r, 0, sizeof r);
    r.gva = gva;
    r.len = len < sizeof r.data ? len : (u32)sizeof r.data;
    memcpy(r.data, data, r.len);
    release(&r);
}
/* the GPFIFO submission ended or waits: the stream's releases go, those no GPU work holds at once, and a release still
   gated on the submit being recorded goes to the GPU, as the guest may look at it now */
void vk_release_submit(void) {
    SNX_ZONE(z, "vk release submit");
    vk_lock();
    pm_lock(&g_rlock);
    g_rheld = g_rhead; /* the commands after the releases have read guest memory */
    u64 gate = g_rhead != g_rtail ? g_rq[(g_rhead - 1) % RQ_N].gate : 0; /* the gates only grow */
    if (g_rthread) pc_broadcast(&g_rcv);
    pm_unlock(&g_rlock);
    release_through(0, 0); /* those no GPU work holds */
    submit_through(gate);
    vk_unlock();
}
/* The stage cache checks for new enqueues and for payloads between dequeue and publication. */
u64 vk_release_head(void) { return __atomic_load_n(&g_rhead, __ATOMIC_ACQUIRE); }
int vk_release_writing(void) { return __atomic_load_n(&g_rperforming, __ATOMIC_ACQUIRE) != 0; }

/* A graphics submit completed recording through submitted: let already-submitted
   GPU-gated releases drain on release_thread while keeping ungated ones held.
   Caller holds vk_lock and does not hold g_rlock. */
void vk_release_unhold_submitted(u64 submitted) {
    if (!__atomic_load_n(&g_gpu_releases, __ATOMIC_ACQUIRE)) return;
    pm_lock(&g_rlock);
    u64 next = g_rheld;
    while (next < g_rhead) {
        const Release* r = &g_rq[next % RQ_N];
        if (!r->gate && !r->cgate) break;
        if (r->gate > submitted) break;
        next++;
    }
    if (next > g_rheld) {
        const int wake = g_rtail == g_rheld;
        g_rheld = next;
        if (wake && g_rthread) pc_broadcast(&g_rcv);
    }
    pm_unlock(&g_rlock);
}
void vk_release_samples(u64 gva, u32 len, u32 counter, u64 first, u64 end, u64 ticks) {
    Release r;
    memset(&r, 0, sizeof r);
    r.gva = gva;
    r.len = len == 4 ? 4 : 16;
    r.samples = 1;
    r.qch = counter;
    r.qfirst = first;
    r.qend = end;
    snx_st_le64(r.data + 8, ticks); /* guest bytes, as release_write's payloads are */
    release(&r);
}
/* the releases queued, and the submissions the oldest waits for: read unlocked, for the stall report */
void vk_release_queued(u64* n, u64* gate, u64* cgate) {
    u64 tail = __atomic_load_n(&g_rtail, __ATOMIC_RELAXED);
    const Release* r = &g_rq[tail % RQ_N];
    *n = __atomic_load_n(&g_rhead, __ATOMIC_RELAXED) - tail;
    *gate = *n ? __atomic_load_n(&r->gate, __ATOMIC_RELAXED) : 0;
    *cgate = *n ? __atomic_load_n(&r->cgate, __ATOMIC_RELAXED) : 0;
}
int g_perf_pipe_overlap;
/* Protected by g_rlock. A new stream needs one normally queued present before
   it can signal directly. The saved gate only identifies a primed stream. */
static u64 g_overlap_prev_gate;
static u32 g_overlap_id = SYNC_N;
static int g_overlap_priming;

static void overlap_reset(u32 id) {
    if (!(g_perf_pipe_overlap & 1)) return;
    pm_lock(&g_rlock);
    /* Only the fallback paired with the first present keeps its saved gate. */
    if (!g_overlap_priming || id >= SYNC_N || id != g_overlap_id) g_overlap_prev_gate = 0;
    g_overlap_priming = 0;
    pm_unlock(&g_rlock);
}

int vk_release_incr_overlap(u32 id) {
    vk_release_submit();
    vk_lock();
    vk_rt_publish_linear();
    vk_gfx_image_put_aside();
    const u64 cur_cgate = vk_compute_put_aside();
    /* Even an empty release queue can have a recorded frame tail. */
    submit_through(vk_submit_number());
    const u64 cur_gate = vk_last_submit();
    pm_lock(&g_rlock);
    const u32 queued = id < SYNC_N ? g_rincr[id] : 1;
    const u64 prev = id == g_overlap_id ? g_overlap_prev_gate : 0;
    const int idle = g_rtail == g_rhead && !g_rperforming;
    const int fire = vk_pipe_overlap_can_fire(g_perf_pipe_overlap, 1, id, SYNC_N, queued, prev, idle);
    g_overlap_prev_gate = !queued && (g_perf_pipe_overlap & 1) ? cur_gate : 0;
    g_overlap_id = id;
    g_overlap_priming = !fire && g_overlap_prev_gate;
    pm_unlock(&g_rlock);
    vk_unlock();
    if (!fire) return 0;

    /* QueueFinish can return as soon as this increment becomes visible. */
    if (g_perf_times) (void)perf_tail_take(&g_perf); /* no FIFO entry to consume the armed tail */
    vk_wait_submit(cur_gate);
    vk_compute_wait(cur_cgate);
    vk_lock();
    vk_result_begin();
    vk_compute_land_through(cur_cgate);
    vk_land_through_release(cur_gate);
    vk_result_end();
    vk_unlock();
    syncpt_incr(id);
    return 1;
}

void vk_release_incr(u32 id) {
    overlap_reset(id);
    Release r;
    memset(&r, 0, sizeof r);
    r.id = id;
    release(&r);
}
/* Mapping changes hold vk_lock and drain the queue before changing translations.
   Thus these translations name the backing that was present at enqueue time. */
static int release_overlaps(const Release* r, u64 gva, u64 len) {
    if (r->superseded || !r->gva || !r->len || !len) return 0;
    if (gva >= r->gva ? gva - r->gva < r->len : r->gva - gva < len) return 1;
    if (r->cpu_valid && !r->cpu) return 0;
    for (u32 at = 0; at < r->len;) {
        u64 a = r->gva + at, cpu = r->cpu_valid ? r->cpu : gmmu_translate(a);
        u32 n = 4096 - (u32)(a & 4095);
        if (n > r->len - at) n = r->len - at;
        for (u64 off = 0; cpu && off < len;) {
            u64 b = gva + off, other = gmmu_translate(b), span = 4096 - (b & 4095);
            if (span > len - off) span = len - off;
            if (other && (other >= cpu ? other - cpu < n : cpu - other < span)) return 1;
            off += span;
        }
        at += n;
    }
    return 0;
}
/* SNX_ARCEUS_PERF_STORAGE, on by default (=0 off): the queue walks below translate the range they look for once,
   not once for each queued release, and release_match stops at the latest match. They find the same releases */
static int g_perf_storage_walk = -1;
static int perf_storage_walk(void) {
    if (g_perf_storage_walk < 0) {
        const char* v = getenv("SNX_ARCEUS_PERF_STORAGE");
        g_perf_storage_walk = perf_level(v, 1, 1);
        if (g_perf_storage_walk) LOG("vulkan: SNX_ARCEUS_PERF_STORAGE: release queue walks translate their range once\n");
    }
    return g_perf_storage_walk;
}
/* [gva, gva + len)'s guest memory, page by page as release_overlaps translates it, its contiguous pages merged: more
   runs than it holds leaves all set, and the walk then takes release_overlaps itself */
#define QUERY_RUNS 16
typedef struct {
    u64 gva, len;
    u32 n;
    int all;
    u64 cpu[QUERY_RUNS], span[QUERY_RUNS];
} QueryRuns;
static void query_runs(u64 gva, u64 len, QueryRuns* q) {
    q->gva = gva;
    q->len = len;
    q->n = 0;
    q->all = 0;
    for (u64 off = 0; off < len;) {
        u64 b = gva + off, other = gmmu_translate(b), span = 4096 - (b & 4095);
        if (span > len - off) span = len - off;
        if (other) {
            if (q->n && q->cpu[q->n - 1] + q->span[q->n - 1] == other)
                q->span[q->n - 1] += span;
            else if (q->n == QUERY_RUNS) {
                q->all = 1;
                return;
            } else {
                q->cpu[q->n] = other;
                q->span[q->n] = span;
                q->n++;
            }
        }
        off += span;
    }
}
/* release_overlaps(r, q->gva, q->len), with the range's pages translated already */
static int release_overlaps_runs(const Release* r, const QueryRuns* q) {
    u64 gva = q->gva, len = q->len;
    if (q->all) return release_overlaps(r, gva, len);
    if (r->superseded || !r->gva || !r->len || !len) return 0;
    if (gva >= r->gva ? gva - r->gva < r->len : r->gva - gva < len) return 1;
    if (r->cpu_valid && !r->cpu) return 0;
    for (u32 at = 0; at < r->len;) {
        u64 a = r->gva + at, cpu = r->cpu_valid ? r->cpu : gmmu_translate(a);
        u32 n = 4096 - (u32)(a & 4095);
        if (n > r->len - at) n = r->len - at;
        for (u32 k = 0; cpu && k < q->n; k++) {
            u64 other = q->cpu[k], span = q->span[k];
            if (other >= cpu ? other - cpu < n : cpu - other < span) return 1;
        }
        at += n;
    }
    return 0;
}
typedef struct {
    uint16_t best; /* ring slot or REL_PM_NONE, so sequence zero is a valid match */
    int any;
} ReleaseSearch;

/* The mask selected a candidate range. Check bytes within this page, newest first.
   Compare full sequence numbers because the queue can wrap between two matches. */
static int release_search_page(void* ctx, const RelPmEntry* e, u32 off, u32 end) {
    ReleaseSearch* search = ctx;
    const RelPageMask* m = &g_rpage_mask;
    for (uint16_t s = e->head; s != REL_PM_NONE; s = m->slot_next[s]) {
        if (search->best != REL_PM_NONE && m->slot_seq[s] <= m->slot_seq[search->best]) break;
        const Release* r = &g_rq[s];
        const u32 r_off = (u32)(r->cpu & 4095u);
        if (r_off < end && off < r_off + r->len) {
            search->best = s;
            return search->any;
        }
    }
    return 0;
}

static int release_index_ready(const QueryRuns* q) {
    return g_perf_release_mask && !q->all && g_rpage_mask.total == g_ractive_payloads;
}

/* Unmapped and cross-page payloads still need the virtual and alias checks.
   Only reads can stop at any match. A wait needs the newest match across all lists. */
static const Release* release_index_find(const QueryRuns* q, int any) {
    RelPageMask* m = &g_rpage_mask;
    ReleaseSearch search = {REL_PM_NONE, any};
    if (m->untracked_count) {
        for (uint16_t s = m->untracked_head; s != REL_PM_NONE; s = m->slot_next[s]) {
            if (release_overlaps_runs(&g_rq[s], q)) {
                search.best = s;
                break;
            }
        }
    }
    if (!any || search.best == REL_PM_NONE)
        rel_pm_visit_runs(m, q->cpu, q->span, q->n, release_search_page, &search);
    if (search.best == REL_PM_NONE) {
        m->stat_miss++;
        return NULL;
    }
    m->stat_hit++;
    return &g_rq[search.best];
}

void vk_release_mask_line(u32 frames) {
    if (!g_perf_times || !g_perf_release_mask) return;
    RelPageMask* m = &g_rpage_mask;
    pm_lock(&g_rlock);
    const u64 miss = m->stat_miss, hit = m->stat_hit;
    const u32 pages = m->pages_max, untracked = m->untracked_max;
    m->stat_miss = m->stat_hit = 0;
    m->pages_max = m->used;
    m->untracked_max = m->untracked_count;
    pm_unlock(&g_rlock);
    LOG("perf-release-mask: miss=%.1f hit=%.1f pages_max=%u untracked_max=%u per frame\n",
        (double)miss / frames, (double)hit / frames, pages, untracked);
}

/* the latest queued release over [gva, gva + len), or of syncpoint id when len is 0, or the latest at all: its gate and
   cgate, 0 when none. With g_rlock held */
static int release_find(u64 gva, u64 len, u32 id, int all, u64* gate, u64* cgate) {
    int found = 0;
    for (u64 i = g_rtail; i < g_rhead; i++) {
        const Release* r = &g_rq[i % RQ_N];
        if (r->superseded) continue;
        if (all || (len ? release_overlaps(r, gva, len) : !r->gva && r->id == id)) {
            *gate = r->gate;
            *cgate = r->cgate;
            found = 1;
        }
    }
    return found;
}
static int release_find_runs(u64 gva, u64 len, u32 id, int all, u64* gate, u64* cgate) {
    QueryRuns q;
    if (len && !all) {
        if (!g_ractive_payloads) return 0;
        query_runs(gva, len, &q);
        if (release_index_ready(&q)) {
            const Release* r = release_index_find(&q, 0);
            if (!r) return 0;
            *gate = r->gate;
            *cgate = r->cgate;
            return 1;
        }
    }
    for (u64 i = g_rhead; i-- > g_rtail;) {
        const Release* r = &g_rq[i % RQ_N];
        if (r->superseded) continue;
        if (all || (len ? release_overlaps_runs(r, &q) : !r->gva && r->id == id)) {
            *gate = r->gate;
            *cgate = r->cgate;
            return 1;
        }
    }
    return 0;
}
/* Drain through the latest matching release. Gates are monotonic prefix maxima. */
static void release_match(u64 gva, u64 len, u32 id, int all) {
    u64 gate = 0, cgate = 0;
    int found = 0;
    if (vk_result_landing()) return;
    vk_lock();
    if (len && !all && !pend_hit(&g_rpages, gva, len)) { /* no queued payload there */
        vk_unlock();
        return;
    }
    pm_lock(&g_rlock);
    found = perf_storage_walk() ? release_find_runs(gva, len, id, all, &gate, &cgate)
                                : release_find(gva, len, id, all, &gate, &cgate);
    /* A physical drain must retire even discarded tail slots and their predicates. */
    if (all && g_rtail != g_rhead) {
        const Release* tail = &g_rq[(g_rhead - 1) % RQ_N];
        gate = tail->gate;
        cgate = tail->cgate;
        found = 1;
    }
    /* An unrelated read on a report's page must not release the stream's hold. */
    if (found || all) {
        g_rheld = g_rhead;
        if (g_rthread) pc_broadcast(&g_rcv);
    }
    pm_unlock(&g_rlock);
    if (found) {
        submit_through(gate);
        vk_wait_submit(gate);
        vk_compute_wait(cgate);
        release_through(gate, cgate);
    }
    vk_unlock();
}
/* whether the queued releases over [gva, gva + len) can be read past: 1, 0 when none is there, -1 when one can't. With
   g_rlock held */
static int release_read_state(u64 gva, u64 len) {
    int r = 0;
    for (u64 i = g_rtail; i < g_rhead && r >= 0; i++) {
        const Release* q = &g_rq[i % RQ_N];
        if (!release_overlaps(q, gva, len)) continue;
        /* a count the GPU hasn't given yet, or the same memory through another address: not known here */
        r = !q->samples && gva < q->gva + q->len && q->gva < gva + len && len <= 0x10000 ? 1 : -1;
    }
    return r;
}
static int release_read_runs(u64 gva, u64 len) {
    QueryRuns runs;
    int r = 0;
    if (!g_ractive_payloads) return 0;
    query_runs(gva, len, &runs);
    if (release_index_ready(&runs) && !release_index_find(&runs, 1)) return 0;
    for (u64 i = g_rtail; i < g_rhead && r >= 0; i++) {
        const Release* q = &g_rq[i % RQ_N];
        if (!release_overlaps_runs(q, &runs)) continue;
        r = !q->samples && gva < q->gva + q->len && q->gva < gva + len && len <= 0x10000 ? 1 : -1;
    }
    return r;
}
/* [gva, gva + len) as the stream sees it: memory, then the payloads of the releases queued over it in their order (1),
   or 0 when none is queued there, or -1 when one there can't be read past now. Under vk_lock, which release_through
   holds while it takes releases from the queue and writes them, so a release is either still queued or in memory.
   Storage results still pending there may be newer than the releases (a release lands storage images and puts the
   compute batch aside before it is queued), so they are waited for instead. The queue is looked at first: almost no
   read meets a release, and those go on at once */
int vk_release_read(u64 gva, void* dst, u64 len) {
    int r = 0;
    if (!len || vk_result_landing()) return len ? -1 : 0;
    vk_lock();
    if (!pend_hit(&g_rpages, gva, len)) {
        vk_unlock();
        return 0;
    }
    pm_lock(&g_rlock);
    r = perf_storage_walk() ? release_read_runs(gva, len) : release_read_state(gva, len);
    pm_unlock(&g_rlock);
    if (r > 0 && (vk_compute_pending(gva, len) || vk_buf_pending(gva, len) || vk_gfx_image_pending(gva, len))) r = -1;
    if (r > 0) {
        pm_lock(&g_rlock);
        gmem_read_raw(gva, dst, len);
        for (u64 i = g_rtail; i < g_rhead; i++) {
            const Release* q = &g_rq[i % RQ_N];
            u64 lo, hi;
            if (q->superseded || !q->gva || gva >= q->gva + q->len || q->gva >= gva + len) continue;
            lo = q->gva > gva ? q->gva : gva;
            hi = q->gva + q->len < gva + len ? q->gva + q->len : gva + len;
            memcpy((u8*)dst + (lo - gva), q->data + (lo - q->gva), (size_t)(hi - lo));
        }
        pm_unlock(&g_rlock);
        __atomic_add_fetch(&g_vk_release_forwards, 1, __ATOMIC_RELAXED);
    }
    vk_unlock();
    return r;
}

/* Non-blocking stream view of [gva, gva + len): queued releases overlaid on guest RAM,
   or guest RAM directly when no release is in flight or queued and no GPU result is pending. */
int vk_report_read(u64 gva, void* dst, u32 len) {
    if (!len || gva + len < gva) return 0;
    vk_lock(); /* nested in vk_release_read, so nothing is queued or landed between the checks */
    if (vk_release_writing()) {
        vk_unlock();
        return 0;
    }
    int r = vk_release_read(gva, dst, len);
    if (!r) {
        r = vk_compute_pending(gva, len) || vk_buf_pending(gva, len) || vk_gfx_image_pending(gva, len) ? -1 : 1;
        if (vk_release_writing()) r = -1;
        if (r > 0) gmem_read_raw(gva, dst, len);
    }
    vk_unlock();
    return r > 0;
}
int vk_report_word(u64 gva, u32* w) {
    u8 b[4] = {0};
    if (!vk_report_read(gva, b, 4)) return 0;
    *w = snx_ld_le32(b);
    return 1;
}

void vk_release_need(u64 gva, u64 len) {
    if (len && __atomic_load_n(&g_gpu_releases, __ATOMIC_ACQUIRE)) release_match(gva, len, 0, 0);
}
/* Called only for a contiguous overwrite. Check the whole queue first: rix_remove
   can drop the oldest reference to a word, but not its latest while an older
   partial or aliased payload still names it. In that case land the lot in order. */
void vk_release_before_write(u64 gva, u64 len) {
    if (!len || !__atomic_load_n(&g_gpu_releases, __ATOMIC_ACQUIRE) || vk_result_landing()) return;
    vk_lock();
    if (!pend_hit(&g_rpages, gva, len)) {
        vk_unlock();
        return;
    }
    pm_lock(&g_rlock);
    int ordered = 0, overlap = 0;
    for (u64 i = g_rtail; i < g_rhead; i++) {
        const Release* q = &g_rq[i % RQ_N];
        if (!release_overlaps(q, gva, len)) {
            /* A reader can poll a later payload or wait on a syncpoint before the overwrite lands. */
            if (overlap && (q->gva ? !q->superseded : q->id < SYNCPT_IDS)) {
                ordered = 1;
                break;
            }
            continue;
        }
        overlap = 1;
        if (q->gva < gva || q->len > len || q->gva - gva > len - q->len) {
            ordered = 1;
            break;
        }
    }
    if (!ordered) {
        for (u64 i = g_rtail; i < g_rhead; i++) {
            Release* q = &g_rq[i % RQ_N];
            if (!q->gva || !q->len || q->superseded || q->gva < gva || q->len > len || q->gva - gva > len - q->len)
                continue;
            rix_track(q, i, -1);
            pend_add(&g_rpages, q->gva, q->len, -1);
            q->superseded = 1;
        }
    }
    pm_unlock(&g_rlock);
    vk_unlock();
    if (ordered) vk_release_need(gva, len);
}
void vk_release_drain(void) {
    overlap_reset(SYNC_N);
    release_match(0, 0, 0, 1);
}
void vk_release_retire(u32 id) {
    overlap_reset(SYNC_N);
    release_match(0, 0, id, 0);
}
/* The render enable's comparison of a count with zero (renderer.h render_predicate), when the count is a samples report
   still queued: made on the GPU (query.c's predicates), or known without it. The report must be the last release
   queued over the count's 8 bytes, and the other side of the comparison zero, read without waiting for anything */
/* the queued release that is the last over [gva, gva + 8): its queue number, -1 when none is, -2 when the last isn't
   a whole samples count there. With g_rlock held */
static i64 count_queued(u64 gva) {
    i64 last = -1;
    u64 c = gmmu_translate(gva);
    if (!g_rodd && c && !(c & 3) && (c & 4095) <= 4096 - 8) /* by the words' index */
        for (u32 o = 0; o < 8; o += 4) {
            u32 i = rix_find(c + o);
            if (g_rix[i].word && (i64)g_rix[i].seq > last) last = (i64)g_rix[i].seq;
        }
    else
        for (u64 i = g_rtail; i < g_rhead; i++)
            if (release_overlaps(&g_rq[i % RQ_N], gva, 8)) last = (i64)i;
    if (last >= 0) {
        const Release* r = &g_rq[last % RQ_N];
        if (!r->samples || r->gva != gva || r->len != 16) return -2;
    }
    return last;
}
/* the 8 bytes at gva are zero now, as the stream sees them, nothing pending over them. With vk_lock held */
static int reads_zero(u64 gva) {
    u64 v = 0;
    if (vk_compute_pending(gva, 8) || vk_buf_pending(gva, 8) || vk_gfx_image_pending(gva, 8)) return 0;
    gmem_read_raw(gva, &v, 8);
    return v == 0;
}
int vk_render_predicate(u64 a, int equal, u32* pred) {
    i64 ia, ib, at;
    u32 slot = 0;
    int got = -1, k;
    if (!__atomic_load_n(&g_gpu_releases, __ATOMIC_ACQUIRE)) return -1;
    vk_lock();
    if (!vk_query_pred_ok()) { /* outside g_rlock, which the game's threads take: it may make the shader */
        vk_unlock();
        return -1;
    }
    pm_lock(&g_rlock);
    ia = count_queued(a);
    ib = count_queued(a + 16);
    pm_unlock(&g_rlock);
    /* one side a count still queued, the other zero */
    if (ia >= 0 && ib == -1 && reads_zero(a + 16))
        at = ia;
    else if (ib >= 0 && ia == -1 && reads_zero(a))
        at = ib;
    else {
        vk_unlock();
        return -1;
    }
    pm_lock(&g_rlock);
    if (!g_rq[at % RQ_N].pred) {
        /* every samples report queued without a predicate gets one now, in one batch: a frame's occlusion tests
           come before the draws they decide */
        u64 batch[RQ_N];
        i64 last[VK_QUERY_COUNTERS]; /* each counter's report before, in the queue */
        u32 nb = 0, j;
        for (j = 0; j < VK_QUERY_COUNTERS; j++) last[j] = -1;
        for (u64 i = g_rtail; i < g_rhead; i++) {
            Release* r = &g_rq[i % RQ_N];
            const Release* p;
            int prev = VK_PRED_PREV_NONE;
            if (r->superseded || !r->samples || r->qch >= VK_QUERY_COUNTERS) continue;
            p = last[r->qch] >= 0 ? &g_rq[last[r->qch] % RQ_N] : NULL;
            last[r->qch] = (i64)i;
            if (r->pred) continue;
            if (p && p->qfirst == r->qfirst)
                prev = p->pred > 0             ? VK_PRED_PREV_SLOT
                       : p->pred == PRED_ZERO    ? VK_PRED_PREV_ZERO
                       : p->pred == PRED_NONZERO ? VK_PRED_PREV_NONZERO
                                                 : VK_PRED_PREV_NONE;
            u32 pslot = p && p->pred > 0 ? (u32)p->pred - 1 : 0;
            k = vk_query_pred_job(r->qch, r->qfirst, r->qend, p ? p->qend : 0, prev, pslot, &slot);
            r->pred = k == 2 ? (int)slot + 1 : k == 1 ? PRED_NONZERO : k == 0 ? PRED_ZERO : PRED_NONE;
            if (k == 2) batch[nb++] = i;
        }
        pm_unlock(&g_rlock);
        if (!vk_query_pred_flush()) { /* no predicates: the counts are waited for */
            pm_lock(&g_rlock);
            for (j = 0; j < nb; j++) g_rq[batch[j] % RQ_N].pred = PRED_NONE;
            pm_unlock(&g_rlock);
        }
        pm_lock(&g_rlock);
    }
    k = g_rq[at % RQ_N].pred;
    pm_unlock(&g_rlock);
    if (k > 0) {
        vk_query_pred_hold((u32)k - 1);
        *pred = (u32)k | (equal ? VK_PRED_EQUAL : 0);
        got = 2;
    } else if (k == PRED_ZERO || k == PRED_NONZERO)
        got = (k == PRED_ZERO) == !!equal;
    vk_unlock();
    return got;
}
void vk_render_predicate_drop(u32 pred) {
    vk_lock();
    vk_query_pred_drop((pred & ~VK_PRED_EQUAL) - 1);
    vk_unlock();
}
u32 vk_release_value(u32 id) {
    pm_lock(&g_rlock);
    u32 n = syncpt_read(id) + (id < SYNC_N ? g_rincr[id] : 0);
    pm_unlock(&g_rlock);
    return n;
}
