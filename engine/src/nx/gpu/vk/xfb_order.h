/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* SNX_ARCEUS_XFB_ORDER=1, off by default: a read-only diagnostic of where the skinning draws (draws with transform
   feedback) of a frame sit beside the frame's other passes and GPU writes. It records one frame of every
   XFB_ORDER_PERIOD presents and changes no draw, barrier or order. The pure analysis has no Vulkan and no global
   state. */
#ifndef SNX_GPU_VK_XFB_ORDER_H
#define SNX_GPU_VK_XFB_ORDER_H
#include <stdint.h>

#define XFB_ORDER_PERIOD      120u    /* presents from one recorded frame to the next */
#define XFB_ORDER_MAX_EVENTS  131072u /* twice 65536: the GPU writes of draws and clears need place; more are lost */
#define XFB_ORDER_MAX_DETAILS 8u      /* non-movable draws a frame logs in detail */

/* switch and recording state: 0 off or idle, 1 enabled (the switch) / recording (g_xfb_order_rec) */
extern int g_xfb_order_on;
extern int g_xfb_order_rec;

/* event kinds: a draw read, a stamped GPU write, a capture input or output, another draw */
typedef enum {
    XFB_ORDER_READ = 0,
    XFB_ORDER_GPU_WRITE,
    XFB_ORDER_CAPTURE_IN,
    XFB_ORDER_CAPTURE_OUT,
    XFB_ORDER_OTHER_PASS,
    XFB_ORDER_KINDS
} XfbOrderKind;

/* what an event names: an input, an output or a GPU writer (input sources first, then writers) */
typedef enum {
    XFB_ORDER_SRC_VERTEX = 0,
    XFB_ORDER_SRC_INDEX,
    XFB_ORDER_SRC_UNIFORM,
    XFB_ORDER_SRC_TEXTURE,
    XFB_ORDER_SRC_STORAGE,
    XFB_ORDER_SRC_COPY,
    XFB_ORDER_SRC_DISPATCH,
    XFB_ORDER_SRC_INLINE,
    XFB_ORDER_SRC_CLEAR,
    XFB_ORDER_SRC_RELEASE,
    XFB_ORDER_SRC_DRAW,
    XFB_ORDER_SRC_OTHER,
    XFB_ORDER_SRC_LANDING,
    XFB_ORDER_SOURCES
} XfbOrderSource;

/* why a skinning draw is not movable; the first of these that holds is logged */
typedef enum {
    XFB_ORDER_REASON_NONE = 0,
    XFB_ORDER_REASON_IN_WRITTEN,
    XFB_ORDER_REASON_IN_CAPTURED,
    XFB_ORDER_REASON_OUT_READ,
    XFB_ORDER_REASON_OUT_WRITTEN,
    XFB_ORDER_REASON_UNKNOWN
} XfbOrderReason;

/* one event of a recorded frame, in the order it happened; len 0 is an input or GPU write range not known */
typedef struct {
    uint64_t gva;
    uint64_t len;
    uint64_t target; /* target-set id of the draw; 0 when it has none */
    uint64_t prog;   /* program hash for capture events; 0 otherwise */
    uint32_t draw;   /* draw index in the frame */
    uint8_t kind;    /* XfbOrderKind */
    uint8_t src;     /* XfbOrderSource */
} XfbOrderEvent;

/* one non-movable draw: its program, first reason, range and earlier event */
typedef struct {
    uint64_t prog;
    uint64_t gva;
    uint64_t len;
    uint32_t draw;
    uint32_t earlier_draw; /* UINT32_MAX when no earlier event */
    uint8_t reason;        /* XfbOrderReason */
    uint8_t earlier_kind;  /* XfbOrderKind of the earlier event */
    uint8_t earlier_src;   /* XfbOrderSource of the earlier event */
} XfbOrderDetail;

/* the result of one frame's events; counters count skinning draws except runs (groups), landed and foreign */
typedef struct {
    uint32_t skinned;
    uint32_t before_other;
    uint32_t runs;
    uint32_t in_written;
    uint32_t in_captured;
    uint32_t out_read;
    uint32_t out_written;
    uint32_t unknown;
    uint32_t unknown_writes; /* GPU write events with len 0: counted, no effect on movable */
    uint32_t movable;
    uint32_t movable_front;
    uint32_t with_target;
    uint32_t landed;                               /* landing events (PSK_RESULT and the target flushes) */
    uint64_t landed_bytes;                         /* bytes of the landing events */
    uint32_t in_written_src[XFB_ORDER_SOURCES];    /* written-input draws by input source */
    uint32_t in_written_writer[XFB_ORDER_SOURCES]; /* written-input draws by writer source */
    uint32_t lost;
    uint32_t foreign; /* hooks (writes and draws) from threads other than the owner */
    uint64_t foreign_bytes;
    uint32_t ndetail;
    uint8_t incomplete;
    XfbOrderDetail detail[XFB_ORDER_MAX_DETAILS];
} XfbOrderResult;

/* pure: analyze the events of one frame (lost = events the recorder could not keep); no Vulkan, no global state */
void xfb_order_analyze(const XfbOrderEvent* events, uint32_t n, uint32_t lost, XfbOrderResult* result);

/* recorder, owned by the first thread that draws: present boundary, draw tail and GPU write hooks. Not recorded: the
   video planes of nvdec.c and vic.c, which no draw takes as vertices, and what copies and dispatches read */
void xfb_order_present(uint32_t present);
int xfb_order_draw_begin(int capture, uint64_t prog, uint64_t target); /* 1 when this draw is recorded */
void xfb_order_input(uint8_t src, uint64_t gva, uint64_t len);
void xfb_order_output(uint64_t gva, uint64_t len);
void xfb_order_draw_end(void);
void xfb_order_write(uint64_t gva, uint64_t len, uint8_t src);
/* close the recorded frame: analyze, log, update the averages and reset the recorder */
void xfb_order_finish(XfbOrderResult* out);

#endif
