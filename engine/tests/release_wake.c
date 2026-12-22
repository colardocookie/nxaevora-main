/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* Model release.c with real threads. Enqueue is quiet unless overflow leaves work.
   Slices wake an idle waiter only when a submitted prefix becomes available.
   Leave the final slot held until the waiter sleeps to expose a lost slice wake. */
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define PRODUCERS 3
#define EACH 200000u

static pthread_mutex_t g_rlock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_rcv = PTHREAD_COND_INITIALIZER;
static unsigned long g_rtail, g_rheld, g_rhead;
static unsigned long broadcasts, waits, synchronous;

static void release_wake(void) { /* release.c's pc_broadcast(&g_rcv), counted */
    broadcasts++;
    pthread_cond_broadcast(&g_rcv);
}
static void unhold(unsigned long next) {
    if (next > g_rheld) {
        const int wake = g_rtail == g_rheld;
        g_rheld = next;
        if (wake) release_wake();
    }
}
static void* producer(void* arg) {
    (void)arg;
    for (unsigned i = 0; i < EACH; i++) {
        pthread_mutex_lock(&g_rlock);
        const int full_unheld = !(i % 97) && g_rhead > g_rtail;
        if (full_unheld) {
            g_rheld = g_rhead;
            g_rtail++;
            synchronous++;
        }
        g_rhead++;
        if (full_unheld && g_rtail != g_rheld) release_wake();
        pthread_mutex_unlock(&g_rlock);
        if (i % 5 == 4) {
            pthread_mutex_lock(&g_rlock);
            if (i % 20 == 4) { /* stream end or matching read */
                g_rheld = g_rhead;
                release_wake();
            } else {
                unhold(g_rhead - 1);
            }
            pthread_mutex_unlock(&g_rlock);
        }
        if (!(i % 64)) sched_yield();
    }
    return NULL;
}
static void* finisher(void* arg) {
    (void)arg;
    pthread_mutex_lock(&g_rlock);
    unhold(g_rhead);
    pthread_mutex_unlock(&g_rlock);
    return NULL;
}
static void on_alarm(int sig) {
    (void)sig;
    static const char msg[] = "release_wake: FAILED, the waiter slept through a release (lost wake)\n";
    if (write(2, msg, sizeof msg - 1) < 0) _exit(1);
    _exit(1);
}

int main(void) {
    signal(SIGALRM, on_alarm);
    alarm(60);
    pthread_t p[PRODUCERS], f;
    for (int k = 0; k < PRODUCERS; k++) pthread_create(&p[k], NULL, producer, NULL);
    const unsigned long total = (unsigned long)PRODUCERS * EACH;
    int finished = 0;
    unsigned long done = 0;
    while (done < total) {
        pthread_mutex_lock(&g_rlock);
        while (g_rtail == g_rheld) {
            if (!finished && g_rtail == total - 1) {
                pthread_create(&f, NULL, finisher, NULL);
                finished = 1;
            }
            waits++;
            pthread_cond_wait(&g_rcv, &g_rlock);
        }
        done = g_rtail = g_rheld;
        pthread_mutex_unlock(&g_rlock);
    }
    for (int k = 0; k < PRODUCERS; k++) pthread_join(p[k], NULL);
    if (finished) pthread_join(f, NULL);
    if (!finished || done != total || g_rhead != total) {
        printf("release_wake: FAILED, %lu of %lu performed\n", done, total);
        return 1;
    }
    printf("release_wake: ok, %lu releases (%lu synchronous), %lu waits, %lu broadcasts\n",
           done, synchronous, waits, broadcasts);
    return 0;
}
