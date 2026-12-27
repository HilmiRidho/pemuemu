/* src/guest/x86_64/linux/uring.inc.h - io_uring emulated in userspace: io_uring_setup / io_uring_enter / io_uring_register.  SPDX-License-Identifier: Apache-2.0
 *
 * Why.  io_uring used to be passed to the host kernel (no rootfs) or declined with ENOSYS (rootfs): the kernel resolves the paths of OPENAT / STATX /
 * UNLINKAT ... from the submission ring, so inside a rootfs they would have acted on the HOST file system, and an Android host blocks io_uring altogether.
 * Now the ring is a piece of pemu: the host kernel is never asked for an io_uring, so it works inside a rootfs and on hosts that forbid it.
 *
 * How.
 *   - The ring is a memfd (close-on-exec, sealed against resizing) laid out like the kernel's: the SQ / CQ rings and the SQE array.  pemu maps it itself (MAP_SHARED) and
 *     the guest maps the same pages: mmap(ring_fd, IORING_OFF_SQ_RING | IORING_OFF_CQ_RING | IORING_OFF_SQES) is redirected to the right part of the memfd
 *     (ur_mmap).  The fd is found again by the identity of its inode, so dup(), fork(), SCM_RIGHTS and IORING_REGISTER_RING_FDS all work.
 *   - io_uring_enter takes SQEs from the ring (index array or NO_SQARRAY), copies each one (IORING_FEAT_SUBMIT_STABLE) and runs it by building the equivalent GUEST
 *     system call and calling gsys_body() with it.  Every translation pemu has - rootfs paths, binds, fake root, image rootfs fds, sockets, seccomp-free policy table -
 *     therefore applies to a ring operation exactly as to the plain system call.  (The guest's own seccomp filter is not consulted: the kernel does not either.)
 *   - Operations that could block (pipes, sockets, ttys: anything that is not a regular file) are first tested with poll(); when not ready they wait as a request of
 *     the ring (poll, timer or retry state) and run when io_uring_enter next looks (on every call and in a wait loop: ppoll over all waiting fds, next timer,
 *     the caller's timeout, a signal -> EINTR) - or when the service thread sees them ready; an operation that has to block in a system call gets a worker
 *     thread (both in uring_async.inc.h).
 *   - Links (IO_LINK / IO_HARDLINK), IO_DRAIN, CQE_SKIP_SUCCESS, LINK_TIMEOUT, multishot accept / recv / read / poll / timeout, ASYNC_CANCEL, timeouts with a completion
 *     count, provided buffers (legacy and ring), registered files and buffers, direct descriptors (file_index), eventfd, personalities, restrictions, probe,
 *     registered ring fds, NAPI registration (the settings and the static ids are kept and answered; no busy polling happens), EXT_ARG waits, SQE128 / CQE32, SQE_MIXED (NOP128 and URING_CMD128 take two entries), CQE_MIXED (a 32-byte CQE takes two slots, a filler CQE before the wrap), SQ_REWIND, RECVSEND_BUNDLE (several provided buffers in one send / recv, the append-retry of recv, a CQE per send bundle; SEND with IOSQE_BUFFER_SELECT), MEM_REGION (registered wait arguments, IORING_ENTER_EXT_ARG_REG), RW_ATTR (the PI attribute is validated; no file here has integrity metadata, so it answers EINVAL like a plain file), NO_MMAP, REGISTERED_FD_ONLY (with NO_MMAP: setup returns a registered ring index, no fd), R_DISABLED, CQ overflow list (IORING_FEAT_NODROP) are implemented, as are SQPOLL, URING_CMD
 *     on sockets, WAITID, FUTEX_WAIT / WAKE / WAITV, BPF filters (per ring and task-wide, with the CONNECT data) and ring resizing (the last four in uring_ext.inc.h).
 *
 * Not implemented (answered like a kernel without the feature, and left out of IORING_REGISTER_PROBE so a program falls back):
 *   - zero-copy receive (RECV_ZC, zcrx: it takes a hardware receive queue of a network card), URING_CMD on files other than sockets (NVMe passthrough),
 *     SOCKET_URING_OP_TX_TIMESTAMP on a socket with IP_RECVERR or SO_ZEROCOPY.
 *   - Polling the ring fd with poll / epoll (a memfd is always readable).  After fork() the child keeps the ring but not the requests in flight; registered
 *     resources are per process.  A process that only received the ring fd (SCM_RIGHTS) can map the rings, not enter them.
 *
 * Switches: --no-uring answers ENOSYS (programs fall back to plain system calls). */
#ifndef PEMU_URING_H
#define PEMU_URING_H

/* ---- ABI (uapi/linux/io_uring.h): src/ includes no system header */
#define UR_OFF_SQ_RING 0ULL
#define UR_OFF_CQ_RING 0x8000000ULL
#define UR_OFF_SQES 0x10000000ULL
#define UR_OFF_PBUF_RING 0x80000000ULL
#define UR_OFF_PBUF_SHIFT 16
#define UR_OFF_MMAP_MASK 0xf8000000ULL
#define UR_MAP_OFF_PARAM_REGION 0x20000000ULL        /* IORING_MAP_OFF_PARAM_REGION: the region of IORING_REGISTER_MEM_REGION */
#define UR_MAX_ENTRIES 32768u
#define UR_MAX_CQ_ENTRIES 65536u

#define UR_SETUP_IOPOLL (1u << 0)
#define UR_SETUP_SQPOLL (1u << 1)
#define UR_SETUP_SQ_AFF (1u << 2)
#define UR_SETUP_CQSIZE (1u << 3)
#define UR_SETUP_CLAMP (1u << 4)
#define UR_SETUP_ATTACH_WQ (1u << 5)
#define UR_SETUP_R_DISABLED (1u << 6)
#define UR_SETUP_SUBMIT_ALL (1u << 7)
#define UR_SETUP_COOP_TASKRUN (1u << 8)
#define UR_SETUP_TASKRUN_FLAG (1u << 9)
#define UR_SETUP_SQE128 (1u << 10)
#define UR_SETUP_CQE32 (1u << 11)
#define UR_SETUP_SINGLE_ISSUER (1u << 12)
#define UR_SETUP_DEFER_TASKRUN (1u << 13)
#define UR_SETUP_NO_MMAP (1u << 14)
#define UR_SETUP_REGISTERED_FD_ONLY (1u << 15)
#define UR_SETUP_NO_SQARRAY (1u << 16)
#define UR_SETUP_HYBRID_IOPOLL (1u << 17)
#define UR_SETUP_CQE_MIXED (1u << 18)
#define UR_SETUP_SQE_MIXED (1u << 19)
#define UR_SETUP_SQ_REWIND (1u << 20)
#define UR_SETUP_ALL ((1u << 21) - 1)
#define UR_SETUP_UNSUPPORTED 0u

#define UR_FEAT_SINGLE_MMAP (1u << 0)
#define UR_FEAT_NODROP (1u << 1)
#define UR_FEAT_SUBMIT_STABLE (1u << 2)
#define UR_FEAT_RW_CUR_POS (1u << 3)
#define UR_FEAT_CUR_PERSONALITY (1u << 4)
#define UR_FEAT_FAST_POLL (1u << 5)
#define UR_FEAT_POLL_32BITS (1u << 6)
#define UR_FEAT_SQPOLL_NONFIXED (1u << 7)
#define UR_FEAT_EXT_ARG (1u << 8)
#define UR_FEAT_NATIVE_WORKERS (1u << 9)
#define UR_FEAT_RSRC_TAGS (1u << 10)
#define UR_FEAT_CQE_SKIP (1u << 11)
#define UR_FEAT_LINKED_FILE (1u << 12)
#define UR_FEAT_REG_REG_RING (1u << 13)
#define UR_FEAT_MIN_TIMEOUT (1u << 15)
#define UR_FEAT_RECVSEND_BUNDLE (1u << 14)
#define UR_FEAT_RW_ATTR (1u << 16)
#define UR_FEAT_NO_IOWAIT (1u << 17)
/* IORING_FEAT_* this emulation reports: setup, and IORING_REGISTER_QUERY */
#define UR_FEATURES (UR_FEAT_SINGLE_MMAP | UR_FEAT_NODROP | UR_FEAT_SUBMIT_STABLE | UR_FEAT_RW_CUR_POS | UR_FEAT_CUR_PERSONALITY | UR_FEAT_FAST_POLL | UR_FEAT_POLL_32BITS \
             | UR_FEAT_SQPOLL_NONFIXED | UR_FEAT_EXT_ARG | UR_FEAT_NATIVE_WORKERS | UR_FEAT_RSRC_TAGS | UR_FEAT_CQE_SKIP | UR_FEAT_LINKED_FILE | UR_FEAT_REG_REG_RING \
             | UR_FEAT_MIN_TIMEOUT | UR_FEAT_RECVSEND_BUNDLE | UR_FEAT_RW_ATTR | UR_FEAT_NO_IOWAIT)

#define UR_ENTER_GETEVENTS (1u << 0)
#define UR_ENTER_SQ_WAKEUP (1u << 1)
#define UR_ENTER_SQ_WAIT (1u << 2)
#define UR_ENTER_EXT_ARG (1u << 3)
#define UR_ENTER_REGISTERED_RING (1u << 4)
#define UR_ENTER_ABS_TIMER (1u << 5)
#define UR_ENTER_EXT_ARG_REG (1u << 6)
#define UR_ENTER_NO_IOWAIT (1u << 7)
#define UR_ENTER_ALL 0xffu

#define UR_SQE_FIXED_FILE (1u << 0)
#define UR_SQE_IO_DRAIN (1u << 1)
#define UR_SQE_IO_LINK (1u << 2)
#define UR_SQE_IO_HARDLINK (1u << 3)
#define UR_SQE_ASYNC (1u << 4)
#define UR_SQE_BUFFER_SELECT (1u << 5)
#define UR_SQE_CQE_SKIP_SUCCESS (1u << 6)
#define UR_SQE_ALL 0x7fu

#define UR_CQE_F_BUFFER (1u << 0)
#define UR_CQE_F_BUF_MORE (1u << 4)                   /* IOU_PBUF_RING_INC: the buffer still has room */
#define UR_CQE_F_MORE (1u << 1)
#define UR_CQE_F_SOCK_NONEMPTY (1u << 2)
#define UR_CQE_F_NOTIF (1u << 3)
#define UR_CQE_F_SKIP (1u << 5)                       /* the program ignores this CQE (the filler before a 32-byte CQE that would wrap) */
#define UR_CQE_F_32 (1u << 15)                        /* CQE_MIXED: a 32-byte CQE, it takes two slots */
#define UR_CQE_BUFFER_SHIFT 16

#define UR_SQ_NEED_WAKEUP (1u << 0)
#define UR_SQ_CQ_OVERFLOW (1u << 1)
#define UR_SQ_TASKRUN (1u << 2)
#define UR_CQ_EVENTFD_DISABLED (1u << 0)

#define UR_RING_HEAD_SQ 0u            /* struct io_rings: sq.head, sq.tail, cq.head, cq.tail each in its own cache line */
#define UR_RING_TAIL_SQ 64u
#define UR_RING_HEAD_CQ 128u
#define UR_RING_TAIL_CQ 192u
#define UR_RING_SQ_MASK 256u
#define UR_RING_CQ_MASK 260u
#define UR_RING_SQ_ENTRIES 264u
#define UR_RING_CQ_ENTRIES 268u
#define UR_RING_SQ_DROPPED 272u
#define UR_RING_SQ_FLAGS 276u
#define UR_RING_CQ_FLAGS 280u
#define UR_RING_CQ_OVERFLOW 284u
#define UR_RING_CQES 320u

#define UR_OP_NOP 0
#define UR_OP_READV 1
#define UR_OP_WRITEV 2
#define UR_OP_FSYNC 3
#define UR_OP_READ_FIXED 4
#define UR_OP_WRITE_FIXED 5
#define UR_OP_POLL_ADD 6
#define UR_OP_POLL_REMOVE 7
#define UR_OP_SYNC_FILE_RANGE 8
#define UR_OP_SENDMSG 9
#define UR_OP_RECVMSG 10
#define UR_OP_TIMEOUT 11
#define UR_OP_TIMEOUT_REMOVE 12
#define UR_OP_ACCEPT 13
#define UR_OP_ASYNC_CANCEL 14
#define UR_OP_LINK_TIMEOUT 15
#define UR_OP_CONNECT 16
#define UR_OP_FALLOCATE 17
#define UR_OP_OPENAT 18
#define UR_OP_CLOSE 19
#define UR_OP_FILES_UPDATE 20
#define UR_OP_STATX 21
#define UR_OP_READ 22
#define UR_OP_WRITE 23
#define UR_OP_FADVISE 24
#define UR_OP_MADVISE 25
#define UR_OP_SEND 26
#define UR_OP_RECV 27
#define UR_OP_OPENAT2 28
#define UR_OP_EPOLL_CTL 29
#define UR_OP_SPLICE 30
#define UR_OP_PROVIDE_BUFFERS 31
#define UR_OP_REMOVE_BUFFERS 32
#define UR_OP_TEE 33
#define UR_OP_SHUTDOWN 34
#define UR_OP_RENAMEAT 35
#define UR_OP_UNLINKAT 36
#define UR_OP_MKDIRAT 37
#define UR_OP_SYMLINKAT 38
#define UR_OP_LINKAT 39
#define UR_OP_MSG_RING 40
#define UR_OP_FSETXATTR 41
#define UR_OP_SETXATTR 42
#define UR_OP_FGETXATTR 43
#define UR_OP_GETXATTR 44
#define UR_OP_SOCKET 45
#define UR_OP_URING_CMD 46
#define UR_OP_SEND_ZC 47
#define UR_OP_SENDMSG_ZC 48
#define UR_OP_READ_MULTISHOT 49
#define UR_OP_WAITID 50
#define UR_OP_FUTEX_WAIT 51
#define UR_OP_FUTEX_WAKE 52
#define UR_OP_FUTEX_WAITV 53
#define UR_OP_FIXED_FD_INSTALL 54
#define UR_OP_FTRUNCATE 55
#define UR_OP_BIND 56
#define UR_OP_LISTEN 57
#define UR_OP_RECV_ZC 58
#define UR_OP_EPOLL_WAIT 59
#define UR_OP_READV_FIXED 60
#define UR_OP_WRITEV_FIXED 61
#define UR_OP_PIPE 62
#define UR_OP_NOP128 63
#define UR_OP_URING_CMD128 64
#define UR_OP_LAST 65
#define UR_RECV_MULTISHOT (1u << 1)                   /* IORING_RECV_MULTISHOT / IORING_RECVSEND_BUNDLE (sqe->ioprio of the send / recv ops) */
#define UR_RECVSEND_BUNDLE (1u << 4)
#define UR_ACCEPT_MULTISHOT (1u << 0)                 /* IORING_ACCEPT_* (sqe->ioprio) */
#define UR_ACCEPT_DONTWAIT (1u << 1)
#define UR_ACCEPT_POLL_FIRST (1u << 2)
#define UR_NOP_INJECT_RESULT (1u << 0)                /* IORING_NOP_* (sqe->nop_flags) */
#define UR_NOP_FILE (1u << 1)
#define UR_NOP_FIXED_FILE (1u << 2)
#define UR_NOP_FIXED_BUFFER (1u << 3)
#define UR_NOP_TW (1u << 4)
#define UR_NOP_CQE32 (1u << 5)
#define UR_NOP_ALL (UR_NOP_INJECT_RESULT | UR_NOP_FILE | UR_NOP_FIXED_FILE | UR_NOP_FIXED_BUFFER | UR_NOP_TW | UR_NOP_CQE32)

#define UR_REG_BUFFERS 0
#define UR_UNREG_BUFFERS 1
#define UR_REG_FILES 2
#define UR_UNREG_FILES 3
#define UR_REG_FILES_UPDATE 6
#define UR_REG_EVENTFD 4
#define UR_UNREG_EVENTFD 5
#define UR_REG_EVENTFD_ASYNC 7
#define UR_REG_PROBE 8
#define UR_REG_PERSONALITY 9
#define UR_UNREG_PERSONALITY 10
#define UR_REG_RESTRICTIONS 11
#define UR_REG_ENABLE_RINGS 12
#define UR_REG_FILES2 13
#define UR_REG_FILES_UPDATE2 14
#define UR_REG_BUFFERS2 15
#define UR_REG_BUFFERS_UPDATE 16
#define UR_REG_IOWQ_AFF 17
#define UR_UNREG_IOWQ_AFF 18
#define UR_REG_IOWQ_MAX_WORKERS 19
#define UR_REG_RING_FDS 20
#define UR_UNREG_RING_FDS 21
#define UR_REG_PBUF_RING 22
#define UR_UNREG_PBUF_RING 23
#define UR_REG_SYNC_CANCEL 24
#define UR_REG_FILE_ALLOC_RANGE 25
#define UR_REG_PBUF_STATUS 26
#define UR_REG_NAPI 27
#define UR_UNREG_NAPI 28
#define UR_NAPI_DYNAMIC 0                           /* tracking modes of IORING_REGISTER_NAPI (op_param) */
#define UR_NAPI_STATIC 1
#define UR_NAPI_INACTIVE 255
#define UR_NAPI_BUSY_MAX 10000                      /* busy_poll_to is kept at 10 ms at most, like the kernel's */
#define UR_REG_CLOCK 29
#define UR_REG_CLONE_BUFFERS 30
#define UR_REG_SEND_MSG_RING 31
#define UR_REG_ZCRX_IFQ 32
#define UR_REG_RESIZE_RINGS 33
#define UR_REG_MEM_REGION 34
#define UR_REG_QUERY 35
#define UR_REG_ZCRX_CTRL 36
#define UR_REG_BPF_FILTER 37
#define UR_REG_LAST 38                                /* IORING_REGISTER_LAST of Linux 7.3: a higher opcode is EINVAL */
#define UR_REG_USE_REGISTERED_RING (1u << 31)

#define UR_TIMEOUT_ABS (1u << 0)
#define UR_TIMEOUT_UPDATE (1u << 1)
#define UR_TIMEOUT_BOOTTIME (1u << 2)
#define UR_TIMEOUT_REALTIME (1u << 3)
#define UR_LINK_TIMEOUT_UPDATE (1u << 4)
#define UR_TIMEOUT_ETIME_SUCCESS (1u << 5)
#define UR_TIMEOUT_MULTISHOT (1u << 6)
#define UR_TIMEOUT_IMMEDIATE_ARG (1u << 7)            /* the time is the argument itself (nanoseconds), not a pointer to a timespec */
#define UR_ASYNC_CANCEL_ALL (1u << 0)
#define UR_ASYNC_CANCEL_FD (1u << 1)
#define UR_ASYNC_CANCEL_ANY (1u << 2)
#define UR_ASYNC_CANCEL_FD_FIXED (1u << 3)
#define UR_ASYNC_CANCEL_USERDATA (1u << 4)
#define UR_ASYNC_CANCEL_OP (1u << 5)
#define UR_POLL_ADD_MULTI (1u << 0)
#define UR_POLL_UPDATE_EVENTS (1u << 1)
#define UR_POLL_UPDATE_USER_DATA (1u << 2)
#define UR_POLL_ADD_LEVEL (1u << 3)
#define UR_FILE_INDEX_ALLOC (~0u)
#define UR_RSRC_REGISTER_SPARSE (1u << 0)

#define UR_MAXRINGS 64
#define UR_MAXFILES (1u << 16)
#define UR_MAXBUFS (1u << 14)
#define UR_MAXREGRING 16
#define UR_RETRY_NS 2000000LL                        /* a request that cannot be armed on a descriptor is tried again at this pace */

enum { URS_POLL = 1, URS_TIMER, URS_RETRY, URS_HOLD, URS_DEAD, URS_WORK };   /* state of a request that has not completed: waits for fd events / a deadline / tries again / waits for its chain or a drain / is with a worker thread */

/* a request: one SQE in flight.  sqe holds the snapshot of the 64 / 128 bytes the program wrote. */
struct ur_req {
    struct ur_req *next;                              /* in the ring's waiting list */
    struct ur_req *link;                              /* the next request of the chain: starts when this one succeeded */
    struct ur_req *lto;                               /* LINK_TIMEOUT watching this request */
    struct ur_req *owner;                             /* for a LINK_TIMEOUT: the request it watches */
    u64 id, user_data;
    s64 deadline;                                     /* URS_TIMER / URS_RETRY / LINK_TIMEOUT: CLOCK_MONOTONIC ns */
    s64 period;                                       /* multishot timeout */
    u32 posted0, count;                               /* TIMEOUT with a completion count: CQEs posted at submission, count asked */
    u32 seq, cfl;                                     /* submission number (IO_DRAIN) / flags of the CQE the operation wants (buffer id, MORE) */
    s32 fd;                                           /* resolved descriptor of the operation (-1 = none) */
    s32 pre;                                          /* nonzero: the SQE was refused at submission (its error), or -ECANCELED for the head of a chain it breaks: completes with this when its turn comes */
    s32 pfd; u32 pev;                                 /* URS_POLL: descriptor and poll events */
    long done, want;                                  /* WAITALL: bytes transferred so far / bytes asked, to judge a short transfer */
    u8 op, state, sflags, armed, multi, drain_run, lto_armed, connecting;
    u8 fs;                                            /* the request ended short: breaks its chain like an error (read / write / splice / WAITALL) */
    u8 wake;                                          /* why it runs again (UR_WAKE_*) */
    u16 rev;                                          /* URS_POLL: the events that woke it */
    u32 svc;                                          /* POLL_ADD multishot: the io_uring_enter generation that last posted for it */
    struct ur_job *job;                               /* URS_WORK: the worker (uring_async.inc.h) */
    u64 sa[16];                                       /* CONNECT under a BPF filter: the address the filter saw, and the one connected to */
    u64 how[8];                                       /* OPENAT2: struct open_how as it was at submission (ur_prep_how) */
    u64 blim; u32 bdone; u8 bpol;                     /* RECVSEND_BUNDLE send: bytes wanted by the next bundle, bytes of the current one already sent, it had to wait (then it ends after this bundle) */
    u8 big;                                           /* its CQE is a 32-byte one (NOP with CQE32): IORING_CQE_F_32 on a CQE_MIXED ring */
    u64 cx1, cx2;                                     /* NOP with IORING_NOP_CQE32: the two extra words of the 32-byte CQE */
    u8 sqe[128];
};

struct ur_buf { u64 base, len; };
struct ur_pb { u64 addr; u32 len; u16 bid; };         /* one legacy provided buffer */
struct ur_bg {                                        /* a buffer group: legacy list or a ring shared with the program */
    u16 bgid; u8 used, ring, inc;                     /* inc: IOU_PBUF_RING_INC, a buffer is consumed piece by piece */
    struct ur_pb *pb; u32 n, cap;                     /* legacy: LIFO-free FIFO of buffers */
    u8 *ring_mem; u32 ring_entries; u16 head;         /* ring: io_uring_buf_ring in guest memory (tail at +14), head kept here */
};
struct ur_ovf { struct ur_ovf *next; u64 ud; s32 res; u32 fl; u64 x1, x2; };
struct ur_pbm { struct ur_pbm *next; u16 bgid; int fd; u8 *mem; size_t len; };   /* IORING_REGISTER_PBUF_RING with IOU_PBUF_RING_MMAP: the memfd the program maps (ur_mmap) */

/* a pipe that wakes a thread sleeping in ppoll */
struct ur_wake { int fd[2]; u64 dev, ino; };

struct ur {
    struct pcap_cred cr;                              /* capability sets of the submitter (the creator, for SQPOLL): the service thread runs the requests with them (fake_cap.inc.h) */
    int used; u64 dev, ino;                           /* identity of the ring fd (a memfd inode) */
    int fd;                                           /* the fd of the memfd as the program got it (informational) */
    volatile int lk; u32 regrefs;
    u32 flags, sq_entries, cq_entries, sq_mask, cq_mask, sqe_size, cqe_size;
    u8 *rings, *sqes;                                 /* where pemu sees the rings (host mapping of the memfd, or the program's memory with NO_MMAP) */
    size_t rings_len, sqes_len; u64 sqes_off; u8 own_map;
    u32 *sq_array;
    u32 sq_head;                                      /* the head we have consumed to (the ring word is written at the end of a submit) */
    u32 nposted;                                      /* CQEs posted over the life of the ring (completion-count timeouts) */
    u8 enabled, evpend, no_sqarray, resv1;
    struct ur_req *pend, *pend_tail;                  /* requests that wait (poll / timer / retry) */
    struct ur_req *dead;                              /* finished requests: freed when no list is being walked (ur_reap_dead) */
    struct ur_req *hold, *hold_tail;                  /* IO_DRAIN: submitted behind a drain request, started when everything before it completed */
    u32 nsub, ncompl;                                 /* requests submitted / completed over the life of the ring: IO_DRAIN starts when ncompl reaches its number */
    u64 next_id; int draining;                        /* a drain request is running: nothing newer starts */
    struct ur_ovf *ovf, *ovf_tail;
    u64 px1, px2;                                     /* extra CQE32 words for the next ur_put (then cleared) */
    struct ur_buf *bufs; u32 nbufs;                   /* registered buffers */
    int *files; u32 nfiles; u32 alloc_lo, alloc_hi;   /* registered files: hidden descriptors, -1 = empty */
    struct ur_bg *bg; u32 nbg;
    int evfd; u8 evfd_async;                          /* IORING_REGISTER_EVENTFD: a hidden dup */
    u32 pers_bits[8];                                 /* registered personalities (id 1..255) */
    struct ur_res res; u8 res_inherited;
    u32 napi_to, napi_n, napi_cap, *napi_ids; u8 napi_pref, napi_mode;   /* IORING_REGISTER_NAPI: busy-poll time (us), prefer flag, tracking mode, the static ids (sorted) */
    int clock;                                        /* IORING_REGISTER_CLOCK: CLOCK_MONOTONIC (1) or CLOCK_BOOTTIME (7) */
    CPU *cx;                                          /* scratch CPU the operations run on (only its registers are used) */
    u32 wake;                                         /* bumped by whoever posts a CQE */
    volatile int waiters;                             /* threads blocked in io_uring_enter (ppoll on wk) */
    struct ur_wake wk;                                /* wakes those waiters when something changes (a CQE, a new waiting request) */
    u32 gen;                                          /* io_uring_enter calls so far: multishot POLL_ADD posts once per call */
    u8 insubmit, in_rel;
    u32 iowq[2];                                      /* IORING_REGISTER_IOWQ_MAX_WORKERS: bounded / unbounded (remembered only: a worker is made per blocking operation, UR_MAXJOBS) */
    struct ur_pbm *pbm;                               /* rings of provided buffers that pemu allocated for the program */
    u8 *rg_mem; u64 rg_size; int rg_fd, rg_set, rg_own;  /* IORING_REGISTER_MEM_REGION: the region (the program's memory, or a memfd pemu made: rg_own); registered wait arguments when rg_wait */
    int rg_wait;
    u64 map_base;                                     /* where the current rings start in the memfd (IORING_REGISTER_RESIZE_RINGS appends new ones) */
    s64 sq_idle, sq_idle_dl;                          /* SQPOLL: sq_thread_idle in ns, when the ring counts as idle */
    u8 foreign;                                       /* SQPOLL ring inherited by fork(): the parent's thread consumes its SQ */
    const struct ur_bpf *tbpf;                        /* the task's filters as they were at setup */
    struct ur_bpf *bpf;                               /* IORING_REGISTER_BPF_FILTER (uring_ext.inc.h) */
};

static struct ur ur_t[UR_MAXRINGS];
static int ur_any;                                    /* a ring was made in this process: mmap of a file has to look whether it is one */
static u16 ur_regring_n; static struct ur *ur_regring[UR_MAXREGRING];
static volatile int ur_glk;                           /* the ring table */

static void ur_glock(void) { while (__sync_lock_test_and_set(&ur_glk, 1)) sched_yield(); }
static void ur_gunlock(void) { __sync_lock_release(&ur_glk); }
static void ur_lock(struct ur *r) { while (__sync_lock_test_and_set(&r->lk, 1)) sched_yield(); }
static void ur_unlock(struct ur *r) { __sync_lock_release(&r->lk); }

/* ---- ring words.  The program and pemu share these pages: acquire / release like the kernel's smp_load_acquire / smp_store_release. */
static inline u32 *ur_w(struct ur *r, u32 off) { return (u32*) (r->rings + off); }
static inline u32 ur_ld(struct ur *r, u32 off) { return __atomic_load_n(ur_w(r, off), __ATOMIC_ACQUIRE); }
static inline void ur_st(struct ur *r, u32 off, u32 v) { __atomic_store_n(ur_w(r, off), v, __ATOMIC_RELEASE); }

static s64 ur_now(int clk) {                           /* ns of a clock */
    struct { s64 s, n; } ts;
    if (hs(HOP_clock_gettime, clk, (long) &ts, 0, 0, 0, 0) < 0) return 0;
    return ts.s * 1000000000LL + ts.n;
}
static inline s64 ur_mono(void) { return ur_now(1); }

/* run a GUEST system call the way the dispatcher would for the guest: the registers of the scratch CPU carry the arguments */
static long gsys_body(CPU *c, int *noset);
static long ur_sys(struct ur *r, u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) {
    CPU *c = r->cx; int noset = 0;
    c->r[RAX] = n; c->r[RDI] = a0; c->r[RSI] = a1; c->r[RDX] = a2; c->r[10] = a3; c->r[8] = a4; c->r[9] = a5;
    return gsys_body(c, &noset);
}

/* The program can close any descriptor (a daemon closes them all) and get the number back for a file of its own, so before pemu touches a wake-up pipe it
 * makes sure the descriptor is still that pipe.  (A pipe, not an eventfd, because every pipe has an inode of its own.) */
static int ur_hfd(int fd);
static int ur_wake_ours(const struct ur_wake *w, int end) {
    struct stat st;
    return w->fd[end] >= 0 && hs(HOP_fstat, w->fd[end], (long) &st, 0, 0, 0, 0) >= 0 && (u64) st.st_ino == w->ino && (u64) st.st_dev == w->dev;
}
static int ur_wake_ok(const struct ur_wake *w) { return ur_wake_ours(w, 0) && ur_wake_ours(w, 1); }
static void ur_wake_close(struct ur_wake *w) {              /* closing the write end also wakes a thread still polling the pipe */
    for (int i = 1; i >= 0; i--) { if (ur_wake_ours(w, i)) hs(HOP_close, w->fd[i], 0, 0, 0, 0, 0); w->fd[i] = -1; }
}
static long ur_wake_make(struct ur_wake *w) {               /* 0: w is usable (made anew if need be) */
    int p[2]; struct stat st; long e;
    if (ur_wake_ok(w)) return 0;
    ur_wake_close(w);
    if ((e = hs(HOP_pipe2, (long) p, O_NONBLOCK | O_CLOEXEC, 0, 0, 0, 0)) < 0) return e;
    p[0] = ur_hfd(p[0]); p[1] = ur_hfd(p[1]);
    if ((e = hs(HOP_fstat, p[0], (long) &st, 0, 0, 0, 0)) < 0) { hs(HOP_close, p[0], 0, 0, 0, 0, 0); hs(HOP_close, p[1], 0, 0, 0, 0, 0); return e; }
    w->dev = (u64) st.st_dev; w->ino = (u64) st.st_ino; w->fd[0] = p[0]; w->fd[1] = p[1];
    return 0;
}
static void ur_wake_signal(const struct ur_wake *w) { if (ur_wake_ok(w)) { u8 one = 1; hs(HOP_write, w->fd[1], (long) &one, 1, 0, 0, 0); } }
static void ur_wake_drain(const struct ur_wake *w) { if (ur_wake_ours(w, 0)) { u8 b[64]; hs(HOP_read, w->fd[0], (long) b, sizeof b, 0, 0, 0); } }

/* ---- completion queue */
static void ur_cqe_write(struct ur *r, u32 tail, u64 ud, s32 res, u32 fl, u64 x1, u64 x2) {
    u8 *e = r->rings + UR_RING_CQES + (size_t) (tail & r->cq_mask) * r->cqe_size;
    *(u64*) e = ud; *(s32*) (e + 8) = res; *(u32*) (e + 12) = fl;
    if (r->cqe_size > 16) { memset(e + 16, 0, r->cqe_size - 16); *(u64*) (e + 16) = x1; *(u64*) (e + 24) = x2; }
}
/* One CQE into the CQ if there is room (io_get_cqe / io_cqe_cache_refill).  CQE_MIXED: a 32-byte CQE (F_32) takes two contiguous slots; where only the last
 * slot of the ring is left, a filler CQE (F_SKIP) goes there first and the big one starts at slot 0. */
static int ur_try_post(struct ur *r, u64 ud, s32 res, u32 fl, u64 x1, u64 x2) {
    u32 head = ur_ld(r, UR_RING_HEAD_CQ), tail = *ur_w(r, UR_RING_TAIL_CQ);
    if (!(r->flags & UR_SETUP_CQE_MIXED) || !(fl & UR_CQE_F_32)) {
        if (tail - head >= r->cq_entries) return 0;
        ur_cqe_write(r, tail, ud, res, fl, x1, x2); ur_st(r, UR_RING_TAIL_CQ, tail + 1);
        return 1;
    }
    if ((tail & r->cq_mask) + 1 == r->cq_entries) {
        if (tail - head >= r->cq_entries) return 0;
        ur_cqe_write(r, tail, 0, 0, UR_CQE_F_SKIP, 0, 0); tail++; ur_st(r, UR_RING_TAIL_CQ, tail);
    }
    if (r->cq_entries - (tail - head) < 2) return 0;
    ur_cqe_write(r, tail, ud, res, fl, x1, x2);
    u8 *e = r->rings + UR_RING_CQES + (size_t) ((tail + 1) & r->cq_mask) * 16;
    *(u64*) e = x1; *(u64*) (e + 8) = x2;
    ur_st(r, UR_RING_TAIL_CQ, tail + 2);
    return 1;
}
static void ur_flush_ovf(struct ur *r) {                  /* what did not fit goes in as the program makes room, in order */
    if (!r->ovf) return;
    while (r->ovf) {
        struct ur_ovf *o = r->ovf;
        if (!ur_try_post(r, o->ud, o->res, o->fl, o->x1, o->x2)) break;
        r->ovf = o->next; if (!r->ovf) r->ovf_tail = NULL; free(o);
    }
    if (!r->ovf) __atomic_and_fetch(ur_w(r, UR_RING_SQ_FLAGS), ~UR_SQ_CQ_OVERFLOW, __ATOMIC_RELEASE);
}
/* wake whoever sleeps in io_uring_enter on this ring (another guest thread): something changed that its poll set or its CQ count does not know yet */
static void ur_poke(struct ur *r) {
    if (__atomic_load_n(&r->waiters, __ATOMIC_SEQ_CST)) ur_wake_signal(&r->wk);
}
static void ur_put(struct ur *r, u64 ud, s32 res, u32 fl) {
    u64 x1 = r->px1, x2 = r->px2; r->px1 = r->px2 = 0;
    ur_flush_ovf(r);
    if (!r->ovf && ur_try_post(r, ud, res, fl, x1, x2)) { }
    else {                                                  /* IORING_FEAT_NODROP: keep it, tell the program to enter the ring */
        struct ur_ovf *o = malloc(sizeof *o);
        if (!o) { __atomic_add_fetch(ur_w(r, UR_RING_CQ_OVERFLOW), 1, __ATOMIC_RELAXED); return; }
        o->next = NULL; o->ud = ud; o->res = res; o->fl = fl; o->x1 = x1; o->x2 = x2;
        if (r->ovf_tail) r->ovf_tail->next = o; else r->ovf = o;
        r->ovf_tail = o;
        __atomic_or_fetch(ur_w(r, UR_RING_SQ_FLAGS), UR_SQ_CQ_OVERFLOW, __ATOMIC_RELEASE);
    }
    r->evpend = 1;
    __atomic_add_fetch(&r->wake, 1, __ATOMIC_SEQ_CST);
    ur_poke(r);
}
static u32 ur_cq_ready(struct ur *r) { return *ur_w(r, UR_RING_TAIL_CQ) - ur_ld(r, UR_RING_HEAD_CQ); }
static void ur_evsignal(struct ur *r) {                    /* IORING_REGISTER_EVENTFD: one write per batch of completions */
    if (!r->evpend) return;
    r->evpend = 0;
    if (r->evfd < 0 || (ur_ld(r, UR_RING_CQ_FLAGS) & UR_CQ_EVENTFD_DISABLED)) return;
    u64 one = 1; ur_sys(r, 1, (u64) r->evfd, (u64) &one, 8, 0, 0, 0);
}

/* ---- descriptors the ring keeps (registered files, direct descriptors, the eventfd): a duplicate high up, so the program's own numbering stays as it was; made
 * with the guest's fcntl so every layer that tracks descriptors (image rootfs, sockets, FUSE ...) sees the copy */
static long ur_hide(struct ur *r, long fd) {
    long h = ur_sys(r, 72, (u64) fd, 1030 /* F_DUPFD_CLOEXEC */, 900, 0, 0, 0);
    if (h < 0) h = ur_sys(r, 72, (u64) fd, 1030, 3, 0, 0, 0);
    return h;
}
static void ur_close_fd(struct ur *r, long fd) { if (fd >= 0) ur_sys(r, 3, (u64) fd, 0, 0, 0, 0, 0); }

/* ---- registered files */
static long ur_files_alloc(struct ur *r, u32 n) {
    if (n > UR_MAXFILES) return -EMFILE;
    int *f = malloc(sizeof(int) * (n ? n : 1)); if (!f) return -ENOMEM;
    for (u32 i = 0; i < n; i++) f[i] = -1;
    r->files = f; r->nfiles = n; r->alloc_lo = 0; r->alloc_hi = n;
    return 0;
}
static void ur_files_free(struct ur *r) {
    for (u32 i = 0; i < r->nfiles; i++) ur_close_fd(r, r->files[i]);
    free(r->files); r->files = NULL; r->nfiles = 0;
}
static long ur_slot_set(struct ur *r, u32 idx, long fd) {   /* fd is a guest descriptor (it is duplicated); -1 empties the slot */
    if (idx >= r->nfiles) return -EINVAL;
    long h = -1;
    if (fd >= 0) { h = ur_hide(r, fd); if (h < 0) return h; }
    ur_close_fd(r, r->files[idx]); r->files[idx] = (int) h;
    return 0;
}
static long ur_slot_dup(struct ur *r, u32 file_index, long fd) {   /* a COPY of the hidden descriptor fd goes into the table (MSG_RING SEND_FD: the source keeps its own): 0, or the index for ALLOC */
    if (!r->files) return -ENXIO;
    u32 idx;
    if (file_index == UR_FILE_INDEX_ALLOC) {
        for (idx = r->alloc_lo; idx < r->alloc_hi && idx < r->nfiles; idx++) if (r->files[idx] < 0) break;
        if (idx >= r->alloc_hi || idx >= r->nfiles) return -ENFILE;
    } else { if (!file_index) return -EINVAL; idx = file_index - 1; if (idx >= r->nfiles) return -EINVAL; }
    long e = ur_slot_set(r, idx, fd); if (e < 0) return e;
    return file_index == UR_FILE_INDEX_ALLOC ? (long) idx : 0;
}
static long ur_slot_install(struct ur *r, u32 file_index, long fd) {   /* the descriptor MOVES into the table (direct descriptor): returns 0, or the index for ALLOC */
    if (!r->files) { ur_close_fd(r, fd); return -ENXIO; }
    u32 idx;
    if (file_index == UR_FILE_INDEX_ALLOC) {
        for (idx = r->alloc_lo; idx < r->alloc_hi && idx < r->nfiles; idx++) if (r->files[idx] < 0) break;
        if (idx >= r->alloc_hi || idx >= r->nfiles) { ur_close_fd(r, fd); return -ENFILE; }
    } else { idx = file_index - 1; if (idx >= r->nfiles) { ur_close_fd(r, fd); return -EINVAL; } }
    long h = ur_hide(r, fd); ur_close_fd(r, fd);
    if (h < 0) return h;
    ur_close_fd(r, r->files[idx]); r->files[idx] = (int) h;
    return file_index == UR_FILE_INDEX_ALLOC ? (long) idx : 0;
}

/* ---- buffer groups: PROVIDE_BUFFERS lists and registered rings */
static struct ur_bg *ur_bg_find(struct ur *r, u16 bgid, int create) {
    for (u32 i = 0; i < r->nbg; i++) if (r->bg[i].used && r->bg[i].bgid == bgid) return &r->bg[i];
    if (!create) return NULL;
    for (u32 i = 0; i < r->nbg; i++) if (!r->bg[i].used) { memset(&r->bg[i], 0, sizeof r->bg[i]); r->bg[i].used = 1; r->bg[i].bgid = bgid; return &r->bg[i]; }
    struct ur_bg *nb = realloc(r->bg, sizeof *nb * (r->nbg + 8)); if (!nb) return NULL;
    memset(nb + r->nbg, 0, sizeof *nb * 8); r->bg = nb;
    struct ur_bg *g = &r->bg[r->nbg]; r->nbg += 8; g->used = 1; g->bgid = bgid; return g;
}
static void ur_bg_drop(struct ur_bg *g) { free(g->pb); memset(g, 0, sizeof *g); }
/* take a buffer for a request with IOSQE_BUFFER_SELECT: *len is what the request asked for (0 = the whole buffer) and becomes what it may use; 0 when the group is empty */
static u64 ur_buf_take(struct ur *r, u16 bgid, u32 *len, u16 *bid) {
    struct ur_bg *g = ur_bg_find(r, bgid, 0); if (!g) return 0;
    if (g->ring) {
        u16 tail = *(volatile u16*) (g->ring_mem + 14); __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (g->head == tail) return 0;
        u8 *e = g->ring_mem + (size_t) (g->head & (g->ring_entries - 1)) * 16;
        u64 a = *(u64*) e; u32 l = *(u32*) (e + 8); *bid = *(u16*) (e + 12);
        if (g->inc) {                                     /* the entry stays at the head until ur_buf_used has taken what the request transferred */
            while (!l && g->head != tail) { g->head++; if (g->head == tail) return 0; e = g->ring_mem + (size_t) (g->head & (g->ring_entries - 1)) * 16; a = *(u64*) e; l = *(u32*) (e + 8); *bid = *(u16*) (e + 12); }
            if (!l) return 0;
        } else g->head++;
        if (*len == 0 || *len > l) *len = l;
        return a;
    }
    if (!g->n) return 0;
    struct ur_pb b = g->pb[0]; memmove(g->pb, g->pb + 1, sizeof *g->pb * (g->n - 1)); g->n--;
    *bid = b.bid; if (*len == 0 || *len > b.len) *len = b.len;
    return b.addr;
}
static void ur_buf_giveback(struct ur *r, u16 bgid, u64 addr, u32 len, u16 bid) {   /* the request did not use it (EAGAIN) */
    struct ur_bg *g = ur_bg_find(r, bgid, 0); if (!g) return;
    if (g->ring) { if (!g->inc) g->head--; return; }
    if (g->n == g->cap) { u32 nc = g->cap ? g->cap * 2 : 16; struct ur_pb *p = realloc(g->pb, sizeof *p * nc); if (!p) return; g->pb = p; g->cap = nc; }
    memmove(g->pb + 1, g->pb, sizeof *g->pb * g->n); g->pb[0].addr = addr; g->pb[0].len = len; g->pb[0].bid = bid; g->n++;
}
/* IOU_PBUF_RING_INC: n bytes went into the buffer at the head of the ring.  The entry in the program's ring shrinks (addr += n, len -= n), as in the kernel;
 * it leaves the ring only when it is used up.  *fl gets BUF_MORE while the buffer still has room. */
static void ur_buf_used(struct ur *r, u16 bgid, long n, u32 *fl) {
    struct ur_bg *g = ur_bg_find(r, bgid, 0); if (!g || !g->ring || !g->inc || n <= 0) return;
    u8 *e = g->ring_mem + (size_t) (g->head & (g->ring_entries - 1)) * 16;
    u32 l = *(u32*) (e + 8), t = (u64) n < l ? (u32) n : l; l -= t;
    if (l || !t) { *(u64*) e += t; *(u32*) (e + 8) = l; *fl |= UR_CQE_F_BUF_MORE; }
    else { *(u32*) (e + 8) = 0; g->head++; }
}
/* IORING_RECVSEND_BUNDLE: several buffers of a ring (or the first of a PROVIDE_BUFFERS list) for one send / recv, as an iovec (io_ring_buffers_peek: at most
 * what max_len needs, never more than 256, a buffer that would only be partly used ends it unless it is the first).  Nothing is taken: ur_buf_commit takes what
 * the transfer used.  max_len 0 asks for one buffer.  ->empty: the ring has nothing left behind these (REQ_F_BL_EMPTY). */
struct ur_iov { u64 base, len; };
#define UR_PEEK_MAX 256
struct ur_pk { struct ur_iov iov[UR_PEEK_MAX]; u32 n; u64 out; u16 bid; int empty; };
static int ur_buf_peek(struct ur *r, u16 bgid, u64 max_len, struct ur_pk *pk) {
    struct ur_bg *g = ur_bg_find(r, bgid, 0);
    pk->n = 0; pk->out = 0; pk->empty = 0; pk->bid = 0;
    if (!g) return -ENOBUFS;
    if (max_len > 0x7ffff000ULL) max_len = 0x7ffff000ULL;                        /* MAX_RW_COUNT */
    if (!g->ring) {                                                              /* a PROVIDE_BUFFERS list gives one buffer */
        if (!g->n) return -ENOBUFS;
        u64 l = g->pb[0].len; if (max_len && max_len < l) l = max_len;
        pk->iov[0].base = g->pb[0].addr; pk->iov[0].len = l; pk->n = 1; pk->out = l; pk->bid = g->pb[0].bid; pk->empty = g->n == 1;
        return 1;
    }
    u16 tail = *(volatile u16*) (g->ring_mem + 14); __atomic_thread_fence(__ATOMIC_ACQUIRE);
    u16 head = g->head; u32 avail = (u16) (tail - head), nio = 1, mask = g->ring_entries - 1;
    if (!avail) return -ENOBUFS;
    if (avail > 1024) avail = 1024;                                              /* UIO_MAXIOV */
    const u8 *e = g->ring_mem + (size_t) (head & mask) * 16;
    if (max_len) {
        u32 l = *(const u32*) (e + 8);
        if (!l) return -ENOBUFS;
        u64 needed = (max_len + l - 1) / l;
        if (!needed || needed > UR_PEEK_MAX) needed = UR_PEEK_MAX;
        if (avail > needed) avail = (u32) needed;
        nio = avail;                                                             /* KBUF_MODE_EXPAND: as many as are needed */
    }
    u64 ml = max_len ? max_len : 0x7ffff000ULL;
    pk->bid = *(const u16*) (e + 12);
    u32 k = 0;
    do {
        u64 l = *(const u32*) (e + 8);
        if (l > ml) { l = ml; if (!g->inc && k) break; }                         /* a last piece of a buffer that cannot be shared is left out */
        pk->iov[k].base = *(const u64*) e; pk->iov[k].len = l; k++;
        pk->out += l; ml -= l;
        if (!ml) break;
        e = g->ring_mem + (size_t) ((u16) (head + k) & mask) * 16;
    } while (--nio);
    pk->n = k; pk->empty = (u16) (head + k) == tail;
    return (int) k;
}
/* the buffers a transfer of `bytes` used: how many of the iovec (io_bundle_nbufs) */
static u32 ur_bundle_nbufs(const struct ur_pk *pk, long bytes) {
    if (bytes <= 0) return 0;
    if ((u64) bytes >= pk->out) return pk->n;
    u32 n = 0;
    do { u64 t = pk->iov[n].len < (u64) bytes ? pk->iov[n].len : (u64) bytes; n++; bytes -= (long) t; } while (bytes);
    return n;
}
/* the transfer is done: take nbufs buffers out of the group (an INC ring: `bytes` bytes, piece by piece; BUF_MORE while the last one has room) */
static void ur_buf_commit(struct ur *r, u16 bgid, u32 nbufs, long bytes, u32 *fl) {
    struct ur_bg *g = ur_bg_find(r, bgid, 0);
    if (!g || !nbufs) return;
    if (!g->ring) { if (g->n) { memmove(g->pb, g->pb + 1, sizeof *g->pb * (g->n - 1)); g->n--; } return; }
    if (!g->inc) { g->head = (u16) (g->head + nbufs); return; }
    while (bytes > 0) {
        u8 *e = g->ring_mem + (size_t) (g->head & (g->ring_entries - 1)) * 16;
        u32 l = *(u32*) (e + 8), t = (u64) bytes < l ? (u32) bytes : l;
        *(u64*) e += t; *(u32*) (e + 8) = l - t; bytes -= t;
        if (l - t) { *fl |= UR_CQE_F_BUF_MORE; break; }
        g->head++;
    }
}
static void ur_bgs_free(struct ur *r) { for (u32 i = 0; i < r->nbg; i++) free(r->bg[i].pb); free(r->bg); r->bg = NULL; r->nbg = 0; }


/* ---- fields of the SQE snapshot (struct io_uring_sqe) */
#define QOP(q)    ((q)->sqe[0])
#define QFL(q)    ((q)->sqe[1])
#define QPRIO(q)  (*(u16*) ((q)->sqe + 2))
#define QFD(q)    (*(s32*) ((q)->sqe + 4))
#define QOFF(q)   (*(u64*) ((q)->sqe + 8))
#define QADDR(q)  (*(u64*) ((q)->sqe + 16))
#define QLEN(q)   (*(u32*) ((q)->sqe + 24))
#define QXF(q)    (*(u32*) ((q)->sqe + 28))           /* the per-operation flags word */
#define QUD(q)    (*(u64*) ((q)->sqe + 32))
#define QBUF(q)   (*(u16*) ((q)->sqe + 40))           /* buf_index / buf_group */
#define QPERS(q)  (*(u16*) ((q)->sqe + 42))
#define QFIDX(q)  (*(u32*) ((q)->sqe + 44))           /* file_index / splice_fd_in */
#define QALEN(q)  (*(u16*) ((q)->sqe + 44))           /* addr_len */
#define QADDR3(q) (*(u64*) ((q)->sqe + 48))
#define UR_PAGE 4096u
#define UR_O_NONBLOCK 04000
#define UR_MSG_DONTWAIT 0x40
#define UR_MSG_WAITALL 0x100
#define UR_MSG_NOSIGNAL 0x4000

static inline size_t ur_pg(size_t n) { return (n + UR_PAGE - 1) & ~(size_t) (UR_PAGE - 1); }
static u32 ur_pow2(u32 v) { u32 p = 1; while (p < v) p <<= 1; return p; }

/* ---- the ring table: found again by the identity of the ring fd's inode (a memfd) */
static struct ur *ur_find(long fd, int registered) {
    if (registered) { u32 i = (u32) fd; struct ur *r = i < UR_MAXREGRING ? ur_regring[i] : NULL; return r && r->used ? r : NULL; }
    if (fd < 0) return NULL;
    struct stat st;
    if (hs(HOP_fstat, fd, (long) &st, 0, 0, 0, 0) < 0) return NULL;
    struct ur *f = NULL;
    ur_glock();
    for (int i = 0; i < UR_MAXRINGS; i++) if (ur_t[i].used && ur_t[i].ino == (u64) st.st_ino && ur_t[i].dev == (u64) st.st_dev) { f = &ur_t[i]; break; }
    ur_gunlock();
    return f;
}
static int ur_trylock(struct ur *r) { return !__sync_lock_test_and_set(&r->lk, 1); }

/* ---- dead requests are kept until no list is being walked */
static void ur_reap_dead(struct ur *r) {
    while (r->dead) { struct ur_req *q = r->dead; r->dead = q->next; free(q); }
}
static void ur_svc_poke(void);
static void ur_pend_add(struct ur *r, struct ur_req *q) {
    q->next = NULL;
    if (r->pend_tail) r->pend_tail->next = q; else r->pend = q;
    r->pend_tail = q;
    ur_poke(r);
    ur_svc_poke();
}
static void ur_pend_del(struct ur *r, struct ur_req *q) {
    struct ur_req *p = NULL, *x = r->pend;
    while (x && x != q) { p = x; x = x->next; }
    if (!x) return;
    if (p) p->next = q->next; else r->pend = q->next;
    if (r->pend_tail == q) r->pend_tail = p;
    q->next = NULL;
}

/* ---- release everything a ring owns */
static void ur_free_reqs(struct ur_req *q) { while (q) { struct ur_req *n = q->next; free(q); q = n; } }
static void ur_job_orphan(struct ur_req *q);
static void ur_bpf_free(struct ur *r);
static void ur_destroy(struct ur *r) {
    if (!r->used) return;
    ur_lock(r);
    for (struct ur_req *q = r->pend; q; q = q->next) if (q->job) ur_job_orphan(q);
    ur_bpf_free(r);
    ur_free_reqs(r->pend); ur_free_reqs(r->hold); ur_free_reqs(r->dead);
    r->pend = r->pend_tail = r->hold = r->hold_tail = r->dead = NULL;
    while (r->ovf) { struct ur_ovf *o = r->ovf; r->ovf = o->next; free(o); }
    ur_files_free(r);
    free(r->bufs); r->bufs = NULL; r->nbufs = 0;
    ur_bgs_free(r);
    if (r->rg_own) { hs(HOP_munmap, (long) r->rg_mem, (long) r->rg_size, 0, 0, 0, 0); hs(HOP_close, r->rg_fd, 0, 0, 0, 0, 0); }
    while (r->pbm) { struct ur_pbm *m = r->pbm; r->pbm = m->next; if (m->mem) hs(HOP_munmap, (long) m->mem, (long) m->len, 0, 0, 0, 0); hs(HOP_close, m->fd, 0, 0, 0, 0, 0); free(m); }
    if (r->evfd >= 0) { ur_close_fd(r, r->evfd); r->evfd = -1; }
    ur_wake_close(&r->wk);
    if (r->own_map && r->rings) hs(HOP_munmap, (long) r->rings, (long) (r->sqes_off + r->sqes_len), 0, 0, 0, 0);
    free(r->napi_ids); r->napi_ids = NULL; r->napi_n = r->napi_cap = 0;
    free(r->cx);
    r->cx = NULL;
    for (int i = 0; i < UR_MAXREGRING; i++) if (ur_regring[i] == r) ur_regring[i] = NULL;
    r->rings = r->sqes = NULL; r->used = 0;
    ur_unlock(r);
}

/* the ring table is full: a ring whose fd every process of the guest has closed is garbage.  Look at /proc/self/fd (or, failing that, descriptors 0..4095). */
static void ur_reap_rings(void) {
    u8 alive[UR_MAXRINGS]; memset(alive, 0, sizeof alive);
    struct { u64 dev, ino; } id[UR_MAXRINGS];
    for (int i = 0; i < UR_MAXRINGS; i++) { id[i].dev = ur_t[i].dev; id[i].ino = ur_t[i].ino; }
    int any = 0;
    for (int i = 0; i < UR_MAXRINGS; i++) if (ur_t[i].used) any = 1;
    if (!any) return;
    int dfd = (int) hs(HOP_openat, AT_FDCWD, (long) "/proc/self/fd", O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0, 0, 0);
    int fds[4096], nf = 0;
    if (dfd >= 0) {
        char buf[4096]; long n;
        while ((n = hs(HOP_getdents64, dfd, (long) buf, sizeof buf, 0, 0, 0)) > 0) {
            for (long o = 0; o < n; ) {
                u16 rl = *(u16*) (buf + o + 16); const char *nm = buf + o + 19; long v = 0; int ok = *nm != 0;
                for (const char *c = nm; *c; c++) { if (*c < '0' || *c > '9') { ok = 0; break; } v = v * 10 + (*c - '0'); }
                if (ok && v != dfd && nf < 4096) fds[nf++] = (int) v;
                o += rl;
            }
        }
        hs(HOP_close, dfd, 0, 0, 0, 0, 0);
    } else for (int f = 0; f < 4096; f++) fds[nf++] = f;
    for (int k = 0; k < nf; k++) {
        struct stat st;
        if (hs(HOP_fstat, fds[k], (long) &st, 0, 0, 0, 0) < 0) continue;
        for (int i = 0; i < UR_MAXRINGS; i++) if (ur_t[i].used && id[i].ino == (u64) st.st_ino && id[i].dev == (u64) st.st_dev) alive[i] = 1;
    }
    for (int i = 0; i < UR_MAXRINGS; i++) {
        if (!ur_t[i].used || alive[i] || ur_t[i].waiters || ur_t[i].lk) continue;
        int reg = 0; for (int j = 0; j < UR_MAXREGRING; j++) if (ur_regring[j] == &ur_t[i]) reg = 1;
        if (reg) continue;                                   /* still reachable through a registered ring fd */
        ur_destroy(&ur_t[i]);
    }
}

/* a hidden descriptor of pemu's own (no guest layer involved), high up so that the guest's numbering stays as it was */
static int ur_hfd(int fd) {
    long h = hs(HOP_fcntl, fd, F_DUPFD_CLOEXEC, 900, 0, 0, 0);
    if (h < 0) return fd;
    hs(HOP_close, fd, 0, 0, 0, 0, 0);
    return (int) h;
}

/* ---- the layout of the rings, and the offsets io_uring_params reports for it */
struct ur_layout { size_t arr_off, rings_len, sqes_len; u32 sqe_sz, cqe_sz; };
static struct ur_layout ur_layout(u32 flags, u32 sqn, u32 cqn) {
    struct ur_layout l;
    l.sqe_sz = (flags & UR_SETUP_SQE128) ? 128 : 64; l.cqe_sz = (flags & UR_SETUP_CQE32) ? 32 : 16;
    l.arr_off = (UR_RING_CQES + (size_t) cqn * l.cqe_sz + 63) & ~(size_t) 63;
    l.rings_len = ur_pg((flags & UR_SETUP_NO_SQARRAY) ? l.arr_off : l.arr_off + (size_t) sqn * 4);
    l.sqes_len = ur_pg((size_t) sqn * l.sqe_sz);
    return l;
}
static void ur_offsets(u8 *pp, u32 flags, size_t arr_off) {          /* io_sqring_offsets at 40, io_cqring_offsets at 80 */
    u32 *so = (u32*) (pp + 40), *co = (u32*) (pp + 80);
    so[0] = UR_RING_HEAD_SQ; so[1] = UR_RING_TAIL_SQ; so[2] = UR_RING_SQ_MASK; so[3] = UR_RING_SQ_ENTRIES; so[4] = UR_RING_SQ_FLAGS; so[5] = UR_RING_SQ_DROPPED;
    so[6] = (flags & UR_SETUP_NO_SQARRAY) ? 0 : (u32) arr_off; so[7] = 0;
    co[0] = UR_RING_HEAD_CQ; co[1] = UR_RING_TAIL_CQ; co[2] = UR_RING_CQ_MASK; co[3] = UR_RING_CQ_ENTRIES; co[4] = UR_RING_CQ_OVERFLOW; co[5] = UR_RING_CQES; co[6] = UR_RING_CQ_FLAGS; co[7] = 0;
}
/* a note in the memfd (a free part of the first ring page) with which a process that has no state of this ring can still map it (ur_mmap_foreign) */
#define UR_NOTE_OFF 288
#define UR_NOTE_MAGIC 0x31676e7272756d70ULL           /* "pmurrng1" */
static void ur_note(long fd, u64 base, u64 rings_len, u64 sqes_len) {
    u64 n[4] = { UR_NOTE_MAGIC, base, rings_len, sqes_len };
    hs(HOP_pwrite64, fd, (long) n, sizeof n, UR_NOTE_OFF, 0, 0);
}

/* ---- io_uring_setup */
static void ur_svc_kick(void);
static long ur_setup(u32 entries, u8 *pp) {
    if (!pp) return -EFAULT;
    u8 pr[120]; memcpy(pr, pp, sizeof pr);
    u32 flags = *(u32*) (pr + 8);
    if (flags & ~UR_SETUP_ALL) return -EINVAL;
    if ((flags & UR_SETUP_SQ_AFF) && !(flags & UR_SETUP_SQPOLL)) return -EINVAL;
    if ((flags & UR_SETUP_SQPOLL) && (flags & (UR_SETUP_COOP_TASKRUN | UR_SETUP_TASKRUN_FLAG | UR_SETUP_DEFER_TASKRUN))) return -EINVAL;
    if (flags & UR_SETUP_UNSUPPORTED) return -EINVAL;
    if ((flags & UR_SETUP_SQ_REWIND) && ((flags & UR_SETUP_SQPOLL) || !(flags & UR_SETUP_NO_SQARRAY))) return -EINVAL;   /* SQ_REWIND: no SQ array, no SQPOLL (io_uring_sanitise_params) */
    if ((flags & UR_SETUP_CQE32) && (flags & UR_SETUP_CQE_MIXED)) return -EINVAL;      /* 16-byte CQEs cannot be posted on a CQE32 ring */
    if ((flags & UR_SETUP_SQE128) && (flags & UR_SETUP_SQE_MIXED)) return -EINVAL;      /* 64-byte SQEs on a 128-byte ring make no sense (io_uring_validate_setup_flags) */
    if ((flags & UR_SETUP_REGISTERED_FD_ONLY) && !(flags & UR_SETUP_NO_MMAP)) return -EINVAL;      /* no fd to mmap: the program brings the memory */
    if ((flags & UR_SETUP_DEFER_TASKRUN) && !(flags & UR_SETUP_SINGLE_ISSUER)) return -EINVAL;
    if (*(u32*) (pr + 28) || *(u32*) (pr + 32) || *(u32*) (pr + 36)) return -EINVAL;      /* resv */
    if (!entries) return -EINVAL;
    if (entries > UR_MAX_ENTRIES) { if (!(flags & UR_SETUP_CLAMP)) return -EINVAL; entries = UR_MAX_ENTRIES; }
    u32 sqn = ur_pow2(entries), cqn;
    if ((flags & UR_SETUP_SQE_MIXED) && sqn < 2) return -EOVERFLOW;                  /* a 128-byte SQE takes two entries (rings_size) */
    if (flags & UR_SETUP_CQSIZE) {
        cqn = *(u32*) (pr + 4);
        if (!cqn) return -EINVAL;
        if (cqn > UR_MAX_CQ_ENTRIES) { if (!(flags & UR_SETUP_CLAMP)) return -EINVAL; cqn = UR_MAX_CQ_ENTRIES; }
        cqn = ur_pow2(cqn);
        if (cqn < sqn) return -EINVAL;
    } else cqn = sqn * 2;
    if ((flags & UR_SETUP_CQE_MIXED) && cqn < 2) return -EOVERFLOW;                  /* a 32-byte CQE takes two entries (rings_size) */
    struct ur_layout l = ur_layout(flags, sqn, cqn);
    u32 sqe_sz = l.sqe_sz, cqe_sz = l.cqe_sz;
    size_t arr_off = l.arr_off, rings_len = l.rings_len, sqes_len = l.sqes_len, total = rings_len + sqes_len;
    u64 nm_rings = *(u64*) (pr + 80 + 32), nm_sqes = *(u64*) (pr + 40 + 32);       /* cq_off.user_addr, sq_off.user_addr (NO_MMAP) */
    if ((flags & UR_SETUP_NO_MMAP) && (!nm_rings || !nm_sqes || (nm_rings | nm_sqes) & (UR_PAGE - 1))) return -EFAULT;

    ur_glock();
    struct ur *r = NULL;
    for (int pass = 0; pass < 2 && !r; pass++) {
        for (int i = 0; i < UR_MAXRINGS; i++) if (!ur_t[i].used) { r = &ur_t[i]; break; }
        if (!r && !pass) ur_reap_rings();
    }
    if (!r) { ur_gunlock(); return -EMFILE; }
    memset(r, 0, sizeof *r);
    r->used = 2;                                                     /* reserved while it is built */
    ur_gunlock();

    long mfd = hs(HOP_memfd_create, (long) "io_uring", 3 /* MFD_CLOEXEC | MFD_ALLOW_SEALING */, 0, 0, 0, 0), e = 0;
    if (mfd < 0) { r->used = 0; return mfd; }
    size_t msz = (flags & UR_SETUP_NO_MMAP) ? UR_PAGE : total;
    if ((e = hs(HOP_ftruncate, mfd, (long) msz, 0, 0, 0, 0)) < 0) goto fail;
    hs(HOP_fcntl, mfd, 1033 /* F_ADD_SEALS */, 2 | 1 /* SHRINK | SEAL: growing is how a resize adds rings */, 0, 0, 0);
    struct stat st;
    if ((e = hs(HOP_fstat, mfd, (long) &st, 0, 0, 0, 0)) < 0) goto fail;
    r->cx = calloc(1, sizeof(CPU));
    r->wk.fd[0] = r->wk.fd[1] = -1;
    e = r->cx ? ur_wake_make(&r->wk) : -ENOMEM;
    if (e < 0) goto fail;
    r->evfd = -1; r->fd = (int) mfd;
    if (flags & UR_SETUP_NO_MMAP) { r->rings = (u8*) nm_rings; r->sqes = (u8*) nm_sqes; r->own_map = 0; }
    else {
        long m = hs(HOP_mmap, 0, (long) total, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, 0);
        if (m < 0 && m > -4096) { e = m; goto fail; }
        r->rings = (u8*) m; r->sqes = r->rings + rings_len; r->own_map = 1;
    }
    r->rings_len = rings_len; r->sqes_len = sqes_len; r->sqes_off = rings_len;
    r->flags = flags; r->sq_entries = sqn; r->cq_entries = cqn; r->sq_mask = sqn - 1; r->cq_mask = cqn - 1; r->sqe_size = sqe_sz; r->cqe_size = cqe_sz;
    r->no_sqarray = !!(flags & UR_SETUP_NO_SQARRAY);
    r->sq_array = r->no_sqarray ? NULL : (u32*) (r->rings + arr_off);
    r->enabled = !(flags & UR_SETUP_R_DISABLED); r->clock = 1; r->gen = 1;
    r->res = core_sct.ur; r->res_inherited = core_sct.ur.reg_on; r->tbpf = core_sct.ubpf;
    if (flags & UR_SETUP_SQPOLL) {
        u32 idle = *(u32*) (pr + 16);
        r->sq_idle = (idle ? idle : 1000) * 1000000LL; r->sq_idle_dl = ur_mono() + r->sq_idle;
    }
    if (!(flags & UR_SETUP_NO_MMAP)) ur_note(mfd, 0, rings_len, sqes_len);
    *ur_w(r, UR_RING_SQ_MASK) = sqn - 1; *ur_w(r, UR_RING_CQ_MASK) = cqn - 1;
    *ur_w(r, UR_RING_SQ_ENTRIES) = sqn; *ur_w(r, UR_RING_CQ_ENTRIES) = cqn;
    r->dev = (u64) st.st_dev; r->ino = (u64) st.st_ino;
    r->next_id = 1;
    r->napi_mode = UR_NAPI_INACTIVE;

    u32 feat = UR_FEATURES;
    memset(pp, 0, 120);
    *(u32*) (pp + 0) = sqn; *(u32*) (pp + 4) = cqn; *(u32*) (pp + 8) = flags; *(u32*) (pp + 20) = feat;
    ur_offsets(pp, flags, arr_off);
    *(u64*) (pp + 40 + 32) = nm_sqes; *(u64*) (pp + 80 + 32) = nm_rings;
    int regonly = !!(flags & UR_SETUP_REGISTERED_FD_ONLY); u32 roff = 0;
    if (regonly) {                                                   /* no descriptor at all: the program gets the index of a registered ring fd */
        ur_glock();
        for (roff = 0; roff < UR_MAXREGRING; roff++) if (!ur_regring[roff]) break;
        if (roff == UR_MAXREGRING) { ur_gunlock(); e = -ENFILE; goto fail; }
        ur_regring[roff] = r;                                        /* the entry is taken before the lock is given back */
        ur_gunlock();
        r->dev = r->ino = ~0ULL;                                     /* the memfd goes away below: nothing may match it by identity (ur_find) */
    }
    pcap_save(&r->cr);
    r->used = 1;
    ur_any = 1;                                                      /* from now on mmap(file) has to look whether the file is a ring (syscall.inc.h) */
    mt_barriers();                                                   /* the program and pemu now share memory: x86 ordering from here on */
    if ((flags & UR_SETUP_SQPOLL) && r->enabled) ur_svc_kick();
    if (regonly) { hs(HOP_close, mfd, 0, 0, 0, 0, 0); r->fd = -1; return (long) roff; }
    return mfd;
fail:
    if (r->cx) free(r->cx);
    ur_wake_close(&r->wk);
    if (r->own_map && r->rings) hs(HOP_munmap, (long) r->rings, (long) total, 0, 0, 0, 0);
    hs(HOP_close, mfd, 0, 0, 0, 0, 0);
    memset(r, 0, sizeof *r);
    return e < 0 ? e : -ENOMEM;
}

/* ---- mmap(ring_fd, ...): the program asks for IORING_OFF_SQ_RING / CQ_RING / SQES / PBUF_RING; they are parts of the memfd.  1 = answered (*res). */
/* a ring this process has no state of (its descriptor came over SCM_RIGHTS): the note in the memfd says where the parts are.  Only mapping works. */
static int ur_mmap_foreign(u64 a0, u64 a1, u64 a2, u64 a3, long fd, u64 o, long *res) {
    if (o != UR_OFF_SQ_RING && o != UR_OFF_CQ_RING && o != UR_OFF_SQES) return 0;
    if (fd < 0 || hs(HOP_fcntl, fd, 1034 /* F_GET_SEALS: memfd / shmem only */, 0, 0, 0, 0) < 0) return 0;
    u64 n[4]; struct stat st;
    if (hs(HOP_pread64, fd, (long) n, sizeof n, UR_NOTE_OFF, 0, 0) != sizeof n || n[0] != UR_NOTE_MAGIC) return 0;
    if (hs(HOP_fstat, fd, (long) &st, 0, 0, 0, 0) < 0) return 0;
    u64 size = (u64) st.st_size, off = n[1] + (o == UR_OFF_SQES ? n[2] : 0), lim = o == UR_OFF_SQES ? n[3] : n[2];
    if (n[1] > size || n[2] > size || n[3] > size || off > size || lim > size - off) return 0;
    if (!(a3 & 1 /* MAP_SHARED */) || !a1 || ur_pg((size_t) a1) > lim) { *res = -EINVAL; return 1; }
    mt_barriers();
    *res = hs(HOP_mmap, (long) a0, (long) a1, (long) a2, (long) (a3 & ~0x40UL), fd, (long) off);
    return 1;
}
static int ur_mmap(u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, long *res) {
    struct ur *r = ur_any ? ur_find((long) (int) a4, 0) : NULL;
    if (!r) return ur_mmap_foreign(a0, a1, a2, a3, (long) (int) a4, a5, res);
    if (!(a3 & 1 /* MAP_SHARED */)) { *res = -EINVAL; return 1; }
    long fd = (long) (int) a4; u64 off = 0, lim = 0;
    u64 o = a5;
    if (o == UR_OFF_SQ_RING || o == UR_OFF_CQ_RING) { off = 0; lim = r->rings_len; }
    else if (o == UR_OFF_SQES) { off = r->sqes_off; lim = r->sqes_len; }
    else if (o == UR_MAP_OFF_PARAM_REGION && r->rg_own) { fd = r->rg_fd; off = 0; lim = r->rg_size; }
    else if ((o & UR_OFF_MMAP_MASK) == UR_OFF_PBUF_RING) {
        u16 bgid = (u16) ((o & ~UR_OFF_MMAP_MASK) >> UR_OFF_PBUF_SHIFT);
        struct ur_pbm *m = r->pbm; while (m && m->bgid != bgid) m = m->next;
        if (!m) { *res = -EINVAL; return 1; }
        fd = m->fd; off = 0; lim = m->len;
    } else { *res = -EINVAL; return 1; }
    if (!a1 || ur_pg((size_t) a1) > lim) { *res = -EINVAL; return 1; }
    if (r->flags & UR_SETUP_NO_MMAP) { *res = -EINVAL; return 1; }        /* the program owns that memory */
    if ((o & UR_OFF_MMAP_MASK) != UR_OFF_PBUF_RING && o != UR_MAP_OFF_PARAM_REGION) off += r->map_base;
    *res = hs(HOP_mmap, (long) a0, (long) a1, (long) a2, (long) (a3 & ~0x40UL), fd, (long) off);
    return 1;
}

/* ---- clocks */
static s64 ur_tmo_ns(u64 arg, u32 flags);
static s64 ur_ts_ns(u64 p) {                                    /* struct __kernel_timespec at p, -1 when it is not valid */
    s64 s = *(s64*) p, n = *(s64*) (p + 8);
    if (s < 0 || n < 0 || n >= 1000000000LL) return -1;
    if (s > 9000000000LL) s = 9000000000LL;
    return s * 1000000000LL + n;
}

static s64 ur_tmo_ns(u64 arg, u32 flags) {                      /* Linux 7.3 io_parse_user_time: IMMEDIATE_ARG = nanoseconds, a negative value is invalid */
    if (flags & UR_TIMEOUT_IMMEDIATE_ARG) { if ((s64) arg < 0) return -1; return (s64) arg > 9000000000000000000LL ? 9000000000000000000LL : (s64) arg; }
    return ur_ts_ns(arg);
}

#include "uring_async.inc.h"

/* ================================================================ requests ================================================================ */
#define SYS(n, a, b, c, d, e, f) ur_sys(r, (n), (u64) (long) (a), (u64) (long) (b), (u64) (long) (c), (u64) (long) (d), (u64) (long) (e), (u64) (long) (f))
#define UR_WAKE_POLL 1                              /* q->wake: the descriptor reported events (q->rev) */
#define UR_WAKE_TIMER 2                             /* the deadline passed */
#define UR_WAKE_COUNT 3                             /* the completion count of a TIMEOUT was reached */
#define UR_WAKE_RETRY 4                             /* a retry deadline passed */

static int ur_exec(struct ur *r, struct ur_req *q, s32 *res, u32 *fl);
static void ur_step(struct ur *r, struct ur_req *q);
static void ur_release(struct ur *r);
static long ur_job_result(struct ur_req *q, struct ur_job *j, long res);
static void ur_svc_kick(void);

static void ur_hold_del(struct ur *r, struct ur_req *q) {
    struct ur_req *p = NULL, *x = r->hold;
    while (x && x != q) { p = x; x = x->next; }
    if (!x) return;
    if (p) p->next = q->next; else r->hold = q->next;
    if (r->hold_tail == q) r->hold_tail = p;
    q->next = NULL;
}
static void ur_bury(struct ur *r, struct ur_req *q) { q->state = URS_DEAD; q->armed = 0; q->next = r->dead; r->dead = q; }

/* CLOCK_MONOTONIC deadline of a timeout: relative (ns), or absolute on the clock the flags name */
static s64 ur_deadline(struct ur *r, s64 ns, u32 flags) {
    s64 now = ur_mono();
    if (!(flags & UR_TIMEOUT_ABS)) return now + ns;
    int clk = (flags & UR_TIMEOUT_REALTIME) ? 0 : (flags & UR_TIMEOUT_BOOTTIME) ? 7 : r->clock;
    s64 cur = ur_now(clk), rel = ns - cur;
    return now + (rel > 0 ? rel : 0);
}

/* the request was started: the timer of its LINK_TIMEOUT starts too */
static void ur_arm_lto(struct ur *r, struct ur_req *q) {
    struct ur_req *l = q->lto;
    q->lto_armed = 1;
    l->deadline = ur_deadline(r, l->period, l->sflags);
    l->state = URS_TIMER; l->armed = 1;
    ur_pend_add(r, l);
}
static struct ur_req *ur_complete(struct ur *r, struct ur_req *q, s32 res, u32 fl);

/* cancel a request.  Waiting ones (poll, timer, retry, hold) complete with res and their chain follows the usual rules; a futex wait is taken off the
 * kernel's queue; another worker is only interrupted (-EALREADY: it completes when its system call returns).  Returns what the kernel's cancel reports:
 * 0, 1 for futex and waitid (the number removed), -EALREADY, or -ENOENT (the futex was woken first). */
static int ur_cancel_q(struct ur *r, struct ur_req *q, s32 res) {
    u8 op = QOP(q);
    int ret = (op == UR_OP_WAITID || op == UR_OP_FUTEX_WAIT || op == UR_OP_FUTEX_WAITV) ? 1 : 0;
    if (q->state == URS_WORK) {
        struct ur_job *j = q->job;
        if (!j->sync) { ur_job_abort(j); ur_svc_kick(); return -EALREADY; }
        long x = ur_job_stop(j);
        j->q = NULL; q->job = NULL;
        if (x != -ECANCELED) { res = (s32) ur_job_result(q, j, x); ret = -ENOENT; }
    }
    if (q->state == URS_HOLD) ur_hold_del(r, q); else if (q->armed) ur_pend_del(r, q);
    q->armed = 0;
    struct ur_req *nx = ur_complete(r, q, res, 0);
    if (nx) ur_step(r, nx);
    return ret;
}

/* a worker has finished (with the ring locked) */
static void ur_job_finish(struct ur *r, struct ur_job *j, long res) {
    struct ur_req *q = j->q;
    res = j->abort && res < 0 ? -ECANCELED : ur_job_result(q, j, res);
    if (j->open && res >= 0 && QFIDX(q)) res = ur_slot_install(r, QFIDX(q), res);
    j->q = NULL; q->job = NULL;
    if (q->armed) { ur_pend_del(r, q); q->armed = 0; }
    q->state = 0;
    struct ur_req *nx = ur_complete(r, q, (s32) res, 0);
    if (nx) ur_step(r, nx);
    ur_reap_dead(r);
    ur_evsignal(r);
}

/* chain members that will never run: -ECANCELED each (a failed request breaks its chain unless it was linked with IO_HARDLINK) */
static void ur_fail_chain(struct ur *r, struct ur_req *x) {
    while (x) {
        struct ur_req *nx = x->link; x->link = NULL;
        struct ur_req *l = x->lto; x->lto = NULL;
        ur_put(r, QUD(x), x->pre ? x->pre : -ECANCELED, 0); r->ncompl++;           /* a member refused at submission keeps its own error (the kernel's req_fail_link_node) */
        if (l) { ur_put(r, QUD(l), -ECANCELED, 0); r->ncompl++; ur_bury(r, l); }
        ur_bury(r, x);
        x = nx;
    }
}

/* the final completion of q: its CQE, its link timeout, drain bookkeeping.  Returns the request of the chain that starts next (or NULL).  q is freed later. */
static struct ur_req *ur_complete(struct ur *r, struct ur_req *q, s32 res, u32 fl) {
    int fail = res < 0 || q->fs;
    struct ur_req *l = q->lto; q->lto = NULL;
    r->px1 = q->cx1; r->px2 = q->cx2;
    if (!(QFL(q) & UR_SQE_CQE_SKIP_SUCCESS) || fail) ur_put(r, QUD(q), res, fl | ((q->big && (r->flags & UR_SETUP_CQE_MIXED)) ? UR_CQE_F_32 : 0));
    r->px1 = r->px2 = 0;
    r->ncompl++;
    if (l) {                                                   /* it did not fire: cancelled, and the program is told */
        if (l->armed) { ur_pend_del(r, l); l->armed = 0; }
        ur_put(r, QUD(l), -ECANCELED, 0); r->ncompl++; ur_bury(r, l);
    }
    if (q->drain_run) { r->draining = 0; q->drain_run = 0; }
    struct ur_req *nx = q->link; q->link = NULL;
    ur_bury(r, q);
    if (nx && fail && !(QFL(q) & UR_SQE_IO_HARDLINK)) { ur_fail_chain(r, nx); nx = NULL; }
    return nx;
}

/* the link timeout fired for o (still waiting): o is cancelled, the timeout reports -ETIME (what the cancel said when that is not plain success) */
static void ur_lto_expire(struct ur *r, struct ur_req *l) {
    struct ur_req *o = l->owner;
    ur_pend_del(r, l); l->armed = 0;
    int live = o && o->lto == l && o->state != URS_DEAD && (o->armed || o->state == URS_HOLD);
    if (o) o->lto = NULL;
    u64 ud = QUD(l);
    int x = live ? ur_cancel_q(r, o, -ECANCELED) : 0;
    ur_put(r, ud, x ? x : -ETIME, 0); r->ncompl++; ur_bury(r, l);
}

/* run q and, as each one succeeds, the rest of its chain, until a request has to wait */
static void ur_step_(struct ur *r, struct ur_req *q) {
    while (q) {
        s32 res = 0; u32 fl = 0;
        if (q->lto && !q->lto_armed) ur_arm_lto(r, q);
        int st = ur_exec(r, q, &res, &fl);
        if (st) {                                             /* 1: waits; 2: multishot, one CQE now and it goes on waiting */
            if (!q->armed) { q->armed = 1; ur_pend_add(r, q); }
            if (st == 2) ur_put(r, QUD(q), res, fl | UR_CQE_F_MORE);
            return;
        }
        if (q->armed) { ur_pend_del(r, q); q->armed = 0; }
        q->wake = 0;
        q = ur_complete(r, q, res, fl);
    }
}

static void ur_step(struct ur *r, struct ur_req *q) { ur_step_(r, q); if (r->hold) ur_release(r); }

/* IO_DRAIN: requests that wait for everything before them, and the ones behind them */
static void ur_release(struct ur *r) {
    if (r->in_rel) return;
    r->in_rel = 1;
    while (r->hold && !r->draining) {
        struct ur_req *h = r->hold;
        if ((QFL(h) & UR_SQE_IO_DRAIN) && r->ncompl < h->seq) break;
        r->hold = h->next; if (!r->hold) r->hold_tail = NULL; h->next = NULL; h->state = 0;
        if (QFL(h) & UR_SQE_IO_DRAIN) { r->draining = 1; h->drain_run = 1; }
        ur_step(r, h);
    }
    r->in_rel = 0;
}
/* a request (the head of a chain) is submitted */
static void ur_enqueue(struct ur *r, struct ur_req *q) {
    int drain = !!(QFL(q) & UR_SQE_IO_DRAIN);
    if (r->hold || r->draining || (drain && r->ncompl < q->seq)) {
        q->state = URS_HOLD; q->next = NULL;
        if (r->hold_tail) r->hold_tail->next = q; else r->hold = q;
        r->hold_tail = q;
        return;
    }
    if (drain) { r->draining = 1; q->drain_run = 1; }
    ur_step(r, q);
}

/* ---- things the operations ask about a descriptor */
static int ur_isreg(struct ur *r, long fd) {                     /* a regular file, directory or block device: reads and writes do not wait for a peer */
    u8 st[160];
    if (SYS(5, fd, st, 0, 0, 0, 0) < 0) return 0;
    u32 m = *(u32*) (st + 24) & 0170000;
    return m == 0100000 || m == 0040000 || m == 0060000;
}
static int ur_nb(struct ur *r, long fd) { long f = SYS(72, fd, 3 /* F_GETFL */, 0, 0, 0, 0); return f >= 0 && (f & UR_O_NONBLOCK); }
static int ur_poll1(long fd, u32 ev) {                           /* the revents of one descriptor right now (the host kernel's own poll) */
    struct pollfd pf = { (int) fd, (short) ev, 0 };
    struct { s64 s, n; } z = { 0, 0 };
    if (hs(HOP_ppoll, (long) &pf, 1, (long) &z, 0, 8, 0) <= 0) return 0;
    return (u16) pf.revents;
}
#define UR_POLLERR 8
#define UR_POLLHUP 16
#define UR_POLLNVAL 32
static int ur_ready(long fd, u32 ev) { return ur_poll1(fd, ev) & (ev | UR_POLLERR | UR_POLLHUP | UR_POLLNVAL); }
static int ur_wait_poll(struct ur_req *q, long fd, u32 ev) { q->pfd = (s32) fd; q->pev = ev; q->state = URS_POLL; q->rev = 0; return 1; }

/* ---- IORING_RECVSEND_BUNDLE (Linux 7.3 io_uring/net.c: io_send / io_recv with io_send_select_buffer / io_recv_buf_select, io_send_finish / io_recv_finish) */
static int ur_sock_stream(struct ur *r, long fd) {
    int ty = 0; socklen_t tl = sizeof ty;
    return ur_sys(r, 55, (u64) fd, 1 /* SOL_SOCKET */, 3 /* SO_TYPE */, (u64) (uintptr_t) &ty, (u64) (uintptr_t) &tl, 0) == 0 && (ty == 1 || ty == 5);   /* SOCK_STREAM, SOCK_SEQPACKET */
}
static long ur_sock_inq(struct ur *r, long fd) {                          /* what is left to read, -1 when unknown (msg_inq) */
    int n = 0;
    if (!ur_sock_stream(r, fd)) return -1;
    return ur_sys(r, 16, (u64) fd, 0x541B /* FIONREAD */, (u64) (uintptr_t) &n, 0, 0, 0) == 0 ? n : -1;
}
/* one pass of a bundle send or recv through the iovec; the msghdr is the guest's own layout */
static long ur_bundle_io(struct ur *r, int isr, long fd, const struct ur_iov *iov, u32 n, u32 flags) {
    u64 mh[7] = { 0, 0, (u64) (uintptr_t) iov, n, 0, 0, 0 };
    return ur_sys(r, isr ? 47 : 46, (u64) fd, (u64) (uintptr_t) mh, flags, 0, 0, 0);
}
/* returns what ur_exec returns: 0 finished (*res, *fl), 1 waits, 2 multishot result */
static int ur_bundle(struct ur *r, struct ur_req *q, long fd, s32 *res, u32 *fl) {
    int isr = QOP(q) == UR_OP_RECV, multi = isr && (QPRIO(q) & UR_RECV_MULTISHOT);
    u16 bgid = QBUF(q); u32 mf = QXF(q) & ~(u32) UR_MSG_WAITALL; mf |= UR_MSG_DONTWAIT;
    struct ur_pk *pk = malloc(sizeof *pk); if (!pk) { *res = -ENOMEM; return 0; }
    long tot = 0, inq = -1; u32 cfl = 0; int first = 1, rc = 0; u16 bid0 = 0;
    if (isr) {
        u64 want = QLEN(q);
        for (;;) {
            u64 maxl = want ? want : (inq > 1 ? (u64) inq : 0);
            long k = ur_buf_peek(r, bgid, maxl, pk);
            if (k < 0) { if (tot > 0) break; *res = (s32) k; free(pk); return 0; }
            long x = ur_bundle_io(r, 1, fd, pk->iov, pk->n, mf);
            if (x == -EAGAIN && !ur_nb(r, fd)) { if (tot > 0) break; free(pk); return ur_wait_poll(q, fd, 1); }
            if (x < 0) { if (tot > 0) break; *res = (s32) x; free(pk); return 0; }
            if (x == 0) break;                                                      /* nothing came: no buffer was used */
            if (first) { bid0 = pk->bid; first = 0; }
            ur_buf_commit(r, bgid, ur_bundle_nbufs(pk, x), x, &cfl);
            tot += x;
            inq = ur_sock_inq(r, fd);
            if (pk->empty) break;                                                   /* bundle with no more immediate buffers, we're done */
            if (inq > 1 && (u64) x == pk->out) { want = (u64) inq; continue; }       /* more is there and it was a full transfer: go on and append to this one */
            break;
        }
        if (tot > 0) cfl |= UR_CQE_F_BUFFER | ((u32) bid0 << UR_CQE_BUFFER_SHIFT);
        if (inq > 0) cfl |= UR_CQE_F_SOCK_NONEMPTY;
        *fl = cfl; free(pk);
        if (multi && tot > 0) { *res = (s32) tot; ur_wait_poll(q, fd, 1); return 2; }
        *res = (s32) tot; return 0;
    }
    /* send: whole bundles; MSG_WAITALL is implied (a stream socket goes on after a short send).  Each bundle that leaves with buffers behind it posts its own
     * CQE (F_MORE) and the next one starts; the last one is the result.  A bundle that had to wait is the last (REQ_F_POLLED). */
    u64 lim = q->blim ? q->blim : (QLEN(q) ? QLEN(q) : 0x7fffffffULL);
    int stream = ur_sock_stream(r, fd);
    for (;;) {
        long k = ur_buf_peek(r, bgid, lim, pk);
        if (k < 0) { *res = (s32) (rc ? rc : k); free(pk); return 0; }
        struct ur_iov v[UR_PEEK_MAX]; u32 nv = 0; u64 skip = q->bdone;              /* bytes of this bundle that went before the last wait */
        for (u32 i = 0; i < pk->n; i++) {
            if (skip >= pk->iov[i].len) { skip -= pk->iov[i].len; continue; }
            v[nv].base = pk->iov[i].base + skip; v[nv].len = pk->iov[i].len - skip; nv++; skip = 0;
        }
        long x = nv ? ur_bundle_io(r, 0, fd, v, nv, mf) : 0;
        if (x == -EAGAIN && !ur_nb(r, fd)) { q->bpol = 1; q->blim = lim; free(pk); return ur_wait_poll(q, fd, 4); }
        long sent = (long) q->bdone + (x > 0 ? x : 0);
        if (x > 0 && stream && (u64) sent < pk->out) { q->bdone = (u32) sent; continue; }   /* a short send on a stream: the rest of it first */
        if (x < 0 && sent == 0) { *res = (s32) x; free(pk); return 0; }
        if (x < 0) {}                                                               /* an error after a part went: what went counts */
        q->bdone = 0;
        u32 cf = 0; ur_buf_commit(r, bgid, ur_bundle_nbufs(pk, sent), sent, &cf);
        if (sent > 0) cf |= UR_CQE_F_BUFFER | ((u32) pk->bid << UR_CQE_BUFFER_SHIFT);
        if (sent <= 0 || x < 0 || pk->empty || q->bpol) { *fl = cf; *res = (s32) sent; free(pk); return 0; }
        ur_put(r, QUD(q), (s32) sent, cf | UR_CQE_F_MORE);                          /* this bundle's own CQE; the buffers left make the next one */
        lim = pk->out; q->blim = lim;
    }
}
static int ur_wait_retry(struct ur_req *q) { q->state = URS_RETRY; q->deadline = ur_mono() + UR_RETRY_NS; return 1; }

/* ---- SOCKET_URING_OP_TX_TIMESTAMP (Linux 7.3.6 io_uring/cmd_net.c io_uring_cmd_timestamp): multishot, one 32-byte CQE per TX timestamp of the socket error queue.
 * The kernel picks the timestamps out of the queue; recvmsg() can only take its head, so nothing is read that could be lost: without SOF_TIMESTAMPING_OPT_TSONLY
 * the timestamps carry payload (the kernel skips those too), and with IP(V6)_RECVERR or SO_ZEROCOPY, which queue other things, it is EOPNOTSUPP. */
static int ur_cq_room32(struct ur *r) {
    u32 tail = *ur_w(r, UR_RING_TAIL_CQ), used = tail - ur_ld(r, UR_RING_HEAD_CQ), need = 1;
    if (r->flags & UR_SETUP_CQE_MIXED) need = (tail & r->cq_mask) + 1 == r->cq_entries ? 3 : 2;
    return !r->ovf && used <= r->cq_entries && r->cq_entries - used >= need;
}
static int ur_opt_int(struct ur *r, long fd, int level, int name) { int v = 0; u32 l = 4; return SYS(55, fd, level, name, &v, &l, 0) < 0 ? 0 : v; }
static int ur_tx_timestamp(struct ur *r, struct ur_req *q, long fd, s32 *res) {
    if (!(r->flags & (UR_SETUP_CQE32 | UR_SETUP_CQE_MIXED))) { *res = -EINVAL; return 0; }
    if (!q->armed) return ur_wait_poll(q, fd, 8 /* POLLERR */);              /* as io_cmd_poll_multishot: arm first */
    if (!(ur_opt_int(r, fd, 1, 37 /* SO_TIMESTAMPING */) & (1 << 11) /* OPT_TSONLY */)) return ur_wait_retry(q);
    if (ur_opt_int(r, fd, 0, 11 /* IP_RECVERR */) || ur_opt_int(r, fd, 41, 25 /* IPV6_RECVERR */) || ur_opt_int(r, fd, 1, 60 /* SO_ZEROCOPY */)) { *res = -EOPNOTSUPP; return 0; }
    ur_flush_ovf(r);
    int taken = 0;
    for (;;) {
        u64 ctl[32];
        struct { void *name; u32 namelen, pad; void *iov; u64 iovlen; void *control; u64 controllen; u32 flags, pad2; } m;
        memset(&m, 0, sizeof m); m.control = ctl; m.controllen = sizeof ctl;
        if (!ur_cq_room32(r)) { *res = -ENOBUFS; return 0; }                /* checked first: a timestamp that was read cannot be put back */
        if (SYS(47, fd, &m, 0x2000 | 0x40 /* MSG_ERRQUEUE | MSG_DONTWAIT */, 0, 0, 0) < 0) break;
        taken = 1;
        const s64 *ts = NULL; const u32 *ee = NULL;
        for (u64 off = 0; off + 16 <= m.controllen; ) {                     /* cmsghdr: u64 len, int level, int type */
            const u8 *c = (const u8*) ctl + off; u64 n = *(const u64*) c; int lv = *(const int*) (c + 8), ty = *(const int*) (c + 12);
            if (n < 16 || n > m.controllen - off) break;
            if (lv == 1 && (ty == 37 || ty == 65) && n >= 16 + 48) ts = (const s64*) (c + 16);      /* SCM_TIMESTAMPING: three timespecs */
            if (((lv == 0 && ty == 11) || (lv == 41 && ty == 25)) && n >= 16 + 16) ee = (const u32*) (c + 16); /* struct sock_extended_err */
            off += (n + 7) & ~7ULL;
        }
        if (!ts || !ee || ((const u8*) ee)[4] != 4 /* SO_EE_ORIGIN_TIMESTAMPING */) continue;
        int hw = ts[4] || ts[5];
        if (!hw && !ts[0] && !ts[1]) continue;
        u32 fl = UR_CQE_F_MORE | (ee[2] /* ee_info: type */ << 17) | (hw ? 1u << 16 : 0) | ((r->flags & UR_SETUP_CQE_MIXED) ? UR_CQE_F_32 : 0);
        ur_try_post(r, QUD(q), (s32) ee[3] /* ee_data: key */, fl, (u64) ts[hw ? 4 : 0], (u64) ts[hw ? 5 : 1]);
    }
    /* nothing to take but the descriptor still reports an event (a socket error, a hangup): POLLERR cannot be masked, so look again later */
    struct { int fd; short ev, rev; } p = { (int) fd, 0, 0 };
    if (!taken && SYS(7, &p, 1, 0, 0, 0, 0) > 0) return ur_wait_retry(q);
    return ur_wait_poll(q, fd, 8);
}

static long ur_resolve(struct ur *r, struct ur_req *q) {         /* the descriptor of the SQE: a registered file or a plain one */
    s32 fd = QFD(q);
    if (QFL(q) & UR_SQE_FIXED_FILE) { if ((u32) fd >= r->nfiles || r->files[fd] < 0) return -EBADF; return r->files[fd]; }
    return fd;
}
static int ur_needs_file(u8 op) {
    switch (op) {
    case UR_OP_READV: case UR_OP_WRITEV: case UR_OP_FSYNC: case UR_OP_READ_FIXED: case UR_OP_WRITE_FIXED: case UR_OP_POLL_ADD: case UR_OP_SYNC_FILE_RANGE:
    case UR_OP_SENDMSG: case UR_OP_RECVMSG: case UR_OP_ACCEPT: case UR_OP_CONNECT: case UR_OP_FALLOCATE: case UR_OP_READ: case UR_OP_WRITE: case UR_OP_FADVISE:
    case UR_OP_SEND: case UR_OP_RECV: case UR_OP_EPOLL_CTL: case UR_OP_SPLICE: case UR_OP_TEE: case UR_OP_SHUTDOWN: case UR_OP_MSG_RING: case UR_OP_FSETXATTR:
    case UR_OP_FGETXATTR: case UR_OP_SEND_ZC: case UR_OP_SENDMSG_ZC: case UR_OP_READ_MULTISHOT: case UR_OP_URING_CMD: case UR_OP_URING_CMD128: case UR_OP_FIXED_FD_INSTALL: case UR_OP_FTRUNCATE: case UR_OP_BIND: case UR_OP_LISTEN:
    case UR_OP_EPOLL_WAIT: case UR_OP_READV_FIXED: case UR_OP_WRITEV_FIXED:
        return 1;
    }
    return 0;
}

/* ---- cancellation: who matches a request of ASYNC_CANCEL / POLL_REMOVE / TIMEOUT_REMOVE */
static struct ur_req *ur_find_ud(struct ur *r, u64 ud, int op, struct ur_req *from) {
    (void) from;
    for (int pass = 0; pass < 2; pass++)
        for (struct ur_req *q = pass ? r->hold : r->pend; q; q = q->next)
            if (q->state != URS_DEAD && QUD(q) == ud && (op < 0 || QOP(q) == op) && QOP(q) != UR_OP_LINK_TIMEOUT) return q;
    return NULL;
}
static int ur_cancel_match(struct ur *r, struct ur_req *q, u32 cf, u64 ud, long cfd, int copcode) {
    if (QOP(q) == UR_OP_LINK_TIMEOUT) return 0;
    if (cf & UR_ASYNC_CANCEL_ANY) return 1;
    if (cf & UR_ASYNC_CANCEL_FD) { if (q->fd != (s32) cfd || q->fd < 0) return 0; if (!(cf & (UR_ASYNC_CANCEL_USERDATA | UR_ASYNC_CANCEL_OP))) return 1; }
    if (cf & UR_ASYNC_CANCEL_OP) { if (QOP(q) != copcode) return 0; if (!(cf & UR_ASYNC_CANCEL_USERDATA)) return 1; }
    return QUD(q) == ud;
}
/* the result of an ASYNC_CANCEL: with ALL / ANY how many requests it found, else what cancelling the first one said; -ENOENT when there is none */
static long ur_cancel_all(struct ur *r, u32 cf, u64 ud, long cfd, int copcode, struct ur_req *self) {
    long n = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (;;) {
            struct ur_req *q = pass ? r->hold : r->pend, *hit = NULL;
            for (; q; q = q->next) if (q != self && q->state != URS_DEAD && !(q->job && q->job->abort) && ur_cancel_match(r, q, cf, ud, cfd, copcode)) { hit = q; break; }
            if (!hit) break;
            int x = ur_cancel_q(r, hit, -ECANCELED);
            if (!(cf & (UR_ASYNC_CANCEL_ALL | UR_ASYNC_CANCEL_ANY))) return x;
            n++;
        }
    }
    return n ? n : -ENOENT;
}


/* ================================================================ the operations ================================================================
 * ur_exec runs (or runs again) one request by building the guest system call.  Returns 0: finished (*res, *fl); 1: waits (q->state says for what);
 * 2: a multishot request has a result for now and goes on waiting. */
#include "uring_ext.inc.h"
#define RET(v) do { *res = (s32) (v); return 0; } while (0)

static int ur_exec(struct ur *r, struct ur_req *q, s32 *res, u32 *fl) {
    u8 op = QOP(q); long fd = -1, x; u64 addr = QADDR(q), off = QOFF(q); u32 len = QLEN(q), xf = QXF(q);
    u8 wk = q->wake;
    *fl = 0; q->state = 0; q->fs = 0; q->wake = 0;
    if (q->pre) RET(q->pre);
    if (ur_needs_file(op)) { fd = ur_resolve(r, q); if (fd < 0) RET(-EBADF); }                  /* poll() ignores a negative descriptor: it would wait for ever */
    q->fd = (s32) fd;
    switch (op) {
    case UR_OP_NOP: case UR_OP_NOP128: {                             /* Linux 7.3 io_uring/nop.c: INJECT_RESULT, FILE, FIXED_FILE, FIXED_BUFFER, TW, CQE32 */
        s32 nr = (xf & UR_NOP_INJECT_RESULT) ? (s32) len : 0;
        if (xf & UR_NOP_CQE32) { q->cx1 = off; q->cx2 = addr; q->big = 1; }
        if (xf & UR_NOP_FILE) {
            s32 nfd = QFD(q);
            if (xf & UR_NOP_FIXED_FILE) { if ((u32) nfd >= r->nfiles || r->files[nfd] < 0) RET(-EBADF); }
            else if (SYS(72, nfd, 1 /* F_GETFD */, 0, 0, 0, 0) < 0) RET(-EBADF);
        }
        if ((xf & UR_NOP_FIXED_BUFFER) && QBUF(q) >= r->nbufs) nr = -EFAULT;   /* no registered buffer under buf_index */
        RET(nr);                                                     /* TW only chooses how the kernel completes: here the same */
    }

    /* ---- reads and writes */
    case UR_OP_READV: case UR_OP_WRITEV: case UR_OP_READ: case UR_OP_WRITE: case UR_OP_READ_FIXED: case UR_OP_WRITE_FIXED: case UR_OP_READ_MULTISHOT:
    case UR_OP_READV_FIXED: case UR_OP_WRITEV_FIXED: {
        if (*(u64*) (q->sqe + 56)) RET(-EINVAL);                /* a PI attribute needs FMODE_HAS_METADATA (a block device with integrity data): no file here has it */
        int isw = op == UR_OP_WRITEV || op == UR_OP_WRITE || op == UR_OP_WRITE_FIXED || op == UR_OP_WRITEV_FIXED;
        int vec = op == UR_OP_READV || op == UR_OP_WRITEV || op == UR_OP_READV_FIXED || op == UR_OP_WRITEV_FIXED, multi = op == UR_OP_READ_MULTISHOT;
        int sel = !isw && (QFL(q) & UR_SQE_BUFFER_SELECT);
        if (op == UR_OP_READ_FIXED || op == UR_OP_WRITE_FIXED) {
            u16 bi = QBUF(q);
            if (bi >= r->nbufs) RET(-EFAULT);
            struct ur_buf *b = &r->bufs[bi];
            if (addr < b->base || addr + len < addr || addr + len > b->base + b->len) RET(-EFAULT);
        } else if (op == UR_OP_READV_FIXED || op == UR_OP_WRITEV_FIXED) {   /* like the kernel: addr = iovec array, len = its length, every segment inside registered buffer buf_index */
            u16 bi = QBUF(q);
            if (sel || len > 1024 /* UIO_MAXIOV */) RET(-EINVAL);
            if (bi >= r->nbufs) RET(-EFAULT);
            struct ur_buf *b = &r->bufs[bi];
            struct ur_iov *v = (struct ur_iov*) addr;
            for (u32 i = 0; i < len; i++) {
                u64 a = (u64) v[i].base, n = (u64) v[i].len;
                if (a < b->base || a + n < a || a + n > b->base + b->len) RET(-EFAULT);
            }
        }
        int stream = !ur_isreg(r, fd), nb = 0;
        u32 ev = isw ? 4 /* POLLOUT */ : 1 /* POLLIN */;
        if (stream) {
            nb = ur_nb(r, fd);
            if (!nb && !ur_ready(fd, ev)) return ur_wait_poll(q, fd, ev);
        }
        u64 buf = addr; u32 l = len; long expect = len;
        if (vec) { struct ur_iov *v = (struct ur_iov*) addr; expect = 0; for (u32 i = 0; i < len; i++) expect += (long) v[i].len; }
        u16 bid = 0;
        if (sel) {
            u32 ln = len; u64 a = ur_buf_take(r, QBUF(q), &ln, &bid);
            if (!a) RET(-ENOBUFS);
            buf = a; l = ln; expect = ln;
        } else if (multi) RET(-EINVAL);
        u64 pos = off; int haspos = off != (u64) -1 && !stream;
        x = -EOPNOTSUPP;
        if (isw && stream && !nb) {                                   /* poll() said writable, but not for how much: write what fits (RWF_NOWAIT), as the kernel does */
            struct ur_iov one = { buf, l };
            x = SYS(328, fd, vec ? (long) buf : (long) &one, vec ? l : 1, -1, 0, xf | 8 /* RWF_NOWAIT */);
            if ((x == -EOPNOTSUPP || x == -ENOSYS) && expect > (long) UR_PAGE && !vec) {   /* this file cannot do it: a worker takes the write */
                struct ur_job *j = ur_job_new(r, q, 0);
                if (!j) RET(-EAGAIN);
                j->nr = 1; j->a[0] = (u64) fd; j->a[1] = buf; j->a[2] = l;
                long e = ur_job_go(q, j);
                if (e < 0) RET(e);
                return 1;
            }
        }
        if (x != -EOPNOTSUPP && x != -ENOSYS) { }
        else if (vec) {
            if (xf) x = SYS(isw ? 328 : 327, fd, buf, l, haspos ? pos : (u64) -1, 0, xf);
            else if (haspos) x = SYS(isw ? 296 : 295, fd, buf, l, pos, 0, 0);
            else x = SYS(isw ? 20 : 19, fd, buf, l, 0, 0, 0);
        } else if (xf) {
            struct ur_iov v = { buf, l };
            x = SYS(isw ? 328 : 327, fd, &v, 1, haspos ? pos : (u64) -1, 0, xf);
        } else if (haspos) x = SYS(isw ? 18 : 17, fd, buf, l, pos, 0, 0);
        else x = SYS(isw ? 1 : 0, fd, buf, l, 0, 0, 0);
        if (sel) {
            if (x > 0) { *fl = UR_CQE_F_BUFFER | ((u32) bid << UR_CQE_BUFFER_SHIFT); ur_buf_used(r, QBUF(q), x, fl); }
            else ur_buf_giveback(r, QBUF(q), buf, l, bid);
        }
        if (x == -EAGAIN && stream && !nb) return ur_wait_poll(q, fd, ev);
        if (x == -EAGAIN && multi) return ur_wait_poll(q, fd, ev);
        if (multi && x > 0) { *res = (s32) x; ur_wait_poll(q, fd, ev); return 2; }
        if (!multi && x >= 0 && x != expect) q->fs = 1;               /* a short transfer breaks a chain */
        RET(x);
    }
    case UR_OP_EPOLL_WAIT:                                          /* addr = events, len = maxevents; nothing ready: wait for the epoll fd to become readable, then retry */
        if (off || xf || QBUF(q) || QFIDX(q)) RET(-EINVAL);
        x = SYS(281 /* epoll_pwait */, fd, addr, len, 0, 0, 8);
        if (x == 0) return ur_wait_poll(q, fd, 1 /* POLLIN */);
        RET(x);
    case UR_OP_FSYNC: RET(SYS((xf & 1) ? 75 : 74, fd, 0, 0, 0, 0, 0));
    case UR_OP_SYNC_FILE_RANGE: RET(SYS(277, fd, off, len, xf, 0, 0));
    case UR_OP_FALLOCATE: RET(SYS(285, fd, len, off, addr, 0, 0));
    case UR_OP_FADVISE: RET(SYS(221, fd, off, len, xf, 0, 0));
    case UR_OP_MADVISE: RET(SYS(28, addr, len, xf, 0, 0, 0));
    case UR_OP_FTRUNCATE: RET(SYS(77, fd, off, 0, 0, 0, 0));
    case UR_OP_EPOLL_CTL: RET(SYS(233, fd, len, off, addr, 0, 0));
    case UR_OP_SPLICE: case UR_OP_TEE: {
        long fin = (long) (s32) QFIDX(q);
        if (op == UR_OP_SPLICE && (xf & 0x80000000u)) { if ((u32) fin >= r->nfiles || r->files[fin] < 0) RET(-EBADF); fin = r->files[fin]; }
        if (op == UR_OP_TEE) x = SYS(276, fin, fd, len, (xf & ~0x80000000u) | 2, 0, 0);
        else {
            s64 oi = (s64) addr, oo = (s64) off; u64 vi = (u64) oi, vo = (u64) oo;
            x = SYS(275, fin, oi == -1 ? 0 : (long) &vi, fd, oo == -1 ? 0 : (long) &vo, len, (xf & ~0x80000000u) | 2);   /* SPLICE_F_NONBLOCK */
        }
        if (x == -EAGAIN) return ur_wait_retry(q);
        if (x >= 0 && x != (long) len) q->fs = 1;
        RET(x);
    }

    /* ---- files and directories */
    case UR_OP_OPENAT: case UR_OP_OPENAT2:
        return ur_open(r, q, res);
    case UR_OP_CLOSE:
        if (QFIDX(q)) {
            u32 i = QFIDX(q) - 1;
            if (QFD(q) || i >= r->nfiles || r->files[i] < 0) RET(-EBADF);
            RET(ur_slot_set(r, i, -1));
        }
        RET(SYS(3, QFD(q), 0, 0, 0, 0, 0));
    case UR_OP_FILES_UPDATE: {
        const s32 *fa = (const s32*) addr; u32 o = (u32) off, i;
        if (!r->files) RET(-ENXIO);
        for (i = 0; i < len; i++) {
            s32 f = fa[i];
            if (o + i >= r->nfiles) { if (i) break; RET(-EINVAL); }
            if (f == -2) continue;
            long e = ur_slot_set(r, o + i, f);
            if (e < 0) { if (i) break; RET(e); }
        }
        RET(i);
    }
    case UR_OP_STATX: RET(SYS(332, QFD(q), addr, xf, len, off, 0));
    case UR_OP_RENAMEAT: RET(SYS(316, QFD(q), addr, len, off, xf, 0));
    case UR_OP_UNLINKAT: RET(SYS(263, QFD(q), addr, xf, 0, 0, 0));
    case UR_OP_MKDIRAT: RET(SYS(258, QFD(q), addr, len, 0, 0, 0));
    case UR_OP_SYMLINKAT: RET(SYS(266, addr, QFD(q), off, 0, 0, 0));
    case UR_OP_LINKAT: RET(SYS(265, QFD(q), addr, len, off, xf, 0));
    case UR_OP_SETXATTR: RET(SYS(188, QADDR3(q), addr, off, len, xf, 0));
    case UR_OP_FSETXATTR: RET(SYS(190, fd, addr, off, len, xf, 0));
    case UR_OP_GETXATTR: RET(SYS(191, QADDR3(q), addr, off, len, 0, 0));
    case UR_OP_FGETXATTR: RET(SYS(193, fd, addr, off, len, 0, 0));
    case UR_OP_PIPE: RET(SYS(293, addr, xf, 0, 0, 0, 0));
    case UR_OP_FIXED_FD_INSTALL:
        if (!(QFL(q) & UR_SQE_FIXED_FILE)) RET(-EBADF);
        RET(SYS(72, fd, (xf & 1) ? 0 /* F_DUPFD */ : 1030 /* F_DUPFD_CLOEXEC */, 0, 0, 0, 0));

    /* ---- sockets */
    case UR_OP_SOCKET:
        x = SYS(41, QFD(q), off, len, 0, 0, 0);
        if (x >= 0 && QFIDX(q)) x = ur_slot_install(r, QFIDX(q), x);
        RET(x);
    case UR_OP_BIND: RET(SYS(49, fd, addr, off, 0, 0, 0));
    case UR_OP_LISTEN: RET(SYS(50, fd, len, 0, 0, 0, 0));
    case UR_OP_SHUTDOWN: RET(SYS(48, fd, len, 0, 0, 0, 0));
    case UR_OP_ACCEPT: {
        int multi = QPRIO(q) & 1 /* IORING_ACCEPT_MULTISHOT */;
        int nb = ur_nb(r, fd);
        int dw = !!(QPRIO(q) & UR_ACCEPT_DONTWAIT);                  /* DONTWAIT: no connection waiting is EAGAIN, not a wait for POLLIN */
        if (!nb && !ur_ready(fd, 1)) { if (dw) RET(-EAGAIN); return ur_wait_poll(q, fd, 1); }   /* (POLL_FIRST: waiting for readiness first is what this does anyway) */
        x = SYS(288, fd, addr, off, xf, 0, 0);
        if (x == -EAGAIN && !nb) { if (dw) RET(-EAGAIN); return ur_wait_poll(q, fd, 1); }
        if (x >= 0 && QFIDX(q)) x = ur_slot_install(r, QFIDX(q), x);
        if (multi && x >= 0) { *res = (s32) x; ur_wait_poll(q, fd, 1); return 2; }
        RET(x);
    }
    case UR_OP_CONNECT: {
        if (q->connecting) {                                         /* the socket became writable: how did the connect end? */
            int err = 0; u32 el = 4;
            q->connecting = 0;
            x = SYS(55, fd, 1 /* SOL_SOCKET */, 4 /* SO_ERROR */, &err, &el, 0);
            RET(x < 0 ? x : -err);
        }
        long f = SYS(72, fd, 3, 0, 0, 0, 0);
        if (f < 0) RET(f);
        int nb = !!(f & UR_O_NONBLOCK);
        if (!nb) SYS(72, fd, 4 /* F_SETFL */, f | UR_O_NONBLOCK, 0, 0, 0);
        x = SYS(42, fd, addr, off, 0, 0, 0);
        if (!nb) SYS(72, fd, 4, f, 0, 0, 0);
        if (x == -EINPROGRESS && !nb) { q->connecting = 1; return ur_wait_poll(q, fd, 4 /* POLLOUT */); }
        if (x == -EAGAIN && !nb) { x = ur_connect_job(r, q, fd); if (!x) return 1; }
        RET(x);
    }
    case UR_OP_SEND: case UR_OP_RECV: case UR_OP_SEND_ZC: case UR_OP_SENDMSG: case UR_OP_RECVMSG: case UR_OP_SENDMSG_ZC: {
        int isr = op == UR_OP_RECV || op == UR_OP_RECVMSG, msg = op == UR_OP_SENDMSG || op == UR_OP_RECVMSG || op == UR_OP_SENDMSG_ZC;
        int zc = op == UR_OP_SEND_ZC || op == UR_OP_SENDMSG_ZC, multi = op == UR_OP_RECV && (QPRIO(q) & 2 /* IORING_RECV_MULTISHOT */);
        int sel = (QFL(q) & UR_SQE_BUFFER_SELECT) && (op == UR_OP_RECV || op == UR_OP_SEND);
        if (sel && (QPRIO(q) & UR_RECVSEND_BUNDLE) && (op == UR_OP_RECV || op == UR_OP_SEND)) return ur_bundle(r, q, fd, res, fl);
        u32 ev = isr ? 1 : 4;
        u64 buf = addr; u32 l = len; u16 bid = 0;
        if (sel) { u32 ln = len; u64 a = ur_buf_take(r, QBUF(q), &ln, &bid); if (!a) RET(-ENOBUFS); buf = a; l = ln; }
        else if (multi) RET(-EINVAL);
        u32 mf = xf | UR_MSG_DONTWAIT;
        if (msg) x = SYS(isr ? 47 : 46, fd, addr, mf, 0, 0, 0);
        else if (isr) x = SYS(45, fd, buf, l, mf, 0, 0);
        else x = SYS(44, fd, buf, l, mf, off, QALEN(q));
        if (sel) { if (x > 0) { *fl = UR_CQE_F_BUFFER | ((u32) bid << UR_CQE_BUFFER_SHIFT); ur_buf_used(r, QBUF(q), x, fl); } else ur_buf_giveback(r, QBUF(q), buf, l, bid); }
        if (x == -EAGAIN && !ur_nb(r, fd)) return ur_wait_poll(q, fd, ev);
        if (x < 0) RET(x);
        if (multi && x > 0) { *res = (s32) x; ur_wait_poll(q, fd, ev); return 2; }
        if (!msg && !multi && (xf & UR_MSG_WAITALL)) {              /* MSG_WAITALL: go on until everything has gone / come, as the kernel does */
            if (!q->want) q->want = (long) len;
            q->done += x;
            if (x > 0 && q->done < q->want) { QADDR(q) += (u64) x; QLEN(q) -= (u32) x; return ur_wait_poll(q, fd, ev); }
            x = q->done;
            if (x < q->want) q->fs = 1;
        }
        if (zc && x >= 0) { ur_put(r, QUD(q), (s32) x, UR_CQE_F_MORE); *fl = UR_CQE_F_NOTIF; RET(0); }   /* the data went at once: the notification follows immediately */
        RET(x);
    }

    /* ---- waiting for things */
    case UR_OP_POLL_ADD: {
        u32 pf = len, mask = xf;
        int multi = pf & UR_POLL_ADD_MULTI;
        int rv = ur_poll1(fd, mask);
        if (rv & UR_POLLNVAL) RET(-EBADF);
        rv &= mask | UR_POLLERR | UR_POLLHUP;
        q->multi = (u8) !!multi;
        if (!rv) return ur_wait_poll(q, fd, mask);
        if (multi) {
            if (q->svc == r->gen && r->gen) return ur_wait_poll(q, fd, mask);          /* one CQE per io_uring_enter: level triggered, not a flood */
            q->svc = r->gen; *res = rv; ur_wait_poll(q, fd, mask); return 2;
        }
        RET(rv);
    }
    case UR_OP_POLL_REMOVE: {
        u32 pf = len;
        struct ur_req *t = ur_find_ud(r, addr, UR_OP_POLL_ADD, NULL);
        if (!t) RET(-ENOENT);
        if (pf & (UR_POLL_UPDATE_EVENTS | UR_POLL_UPDATE_USER_DATA)) {
            if (pf & UR_POLL_UPDATE_EVENTS) { *(u32*) (t->sqe + 28) = xf; t->pev = xf; }
            if (pf & UR_POLL_UPDATE_USER_DATA) QUD(t) = off;
            RET(0);
        }
        ur_cancel_q(r, t, -ECANCELED); RET(0);
    }
    case UR_OP_TIMEOUT: {
        u32 tf = xf;
        if (wk == UR_WAKE_TIMER) {
            if (tf & UR_TIMEOUT_MULTISHOT) {
                *res = -ETIME;
                if (QOFF(q) && --q->count == 0) { *res = -ETIME; q->multi = 0; return 0; }
                q->deadline = ur_mono() + q->period; q->state = URS_TIMER; return 2;
            }
            RET((tf & UR_TIMEOUT_ETIME_SUCCESS) ? 0 : -ETIME);
        }
        if (wk == UR_WAKE_COUNT) RET(0);
        s64 ns = ur_tmo_ns(addr, tf);
        if (ns < 0) RET(-EINVAL);
        q->deadline = ur_deadline(r, ns, tf); q->period = ns;
        if (tf & UR_TIMEOUT_MULTISHOT) { q->count = (u32) off; q->multi = 1; }
        else if (off) { q->count = (u32) off; q->posted0 = r->nposted; }
        q->state = URS_TIMER; return 1;
    }
    case UR_OP_TIMEOUT_REMOVE: {
        u32 tf = xf;
        struct ur_req *t = ur_find_ud(r, addr, UR_OP_TIMEOUT, NULL);
        if (tf & UR_LINK_TIMEOUT_UPDATE) { if (!t) { for (struct ur_req *p = r->pend; p; p = p->next) if (QOP(p) == UR_OP_LINK_TIMEOUT && QUD(p) == addr) { t = p; break; } } }
        if (!t) RET(-ENOENT);
        if (tf & (UR_TIMEOUT_UPDATE | UR_LINK_TIMEOUT_UPDATE)) {
            s64 ns = ur_tmo_ns(off, tf);
            if (ns < 0) RET(-EINVAL);
            t->deadline = ur_deadline(r, ns, tf); t->period = ns;
            RET(0);
        }
        ur_cancel_q(r, t, -ECANCELED); RET(0);
    }
    case UR_OP_ASYNC_CANCEL: {
        u32 cf = xf; long cfd = -1;
        if (cf & UR_ASYNC_CANCEL_FD) {
            cfd = QFD(q);
            if (cf & UR_ASYNC_CANCEL_FD_FIXED) { if ((u32) cfd >= r->nfiles || r->files[cfd] < 0) RET(-EBADF); cfd = r->files[cfd]; }
        }
        RET(ur_cancel_all(r, cf, addr, cfd, (int) len, q));
    }
    case UR_OP_MSG_RING: {
        if (addr > 1) RET(-EINVAL);                                   /* IORING_MSG_DATA (0) or IORING_MSG_SEND_FD (1) */
        struct ur *t = ur_find(fd, 0);
        if (!t) RET(-EBADFD);
        u32 mfl = xf;
        if (mfl & ~3u) RET(-EINVAL);
        if (addr == 1) {                                              /* SEND_FD: a registered file of this ring (addr3) goes into a slot of the target's table (file_index) */
            u64 sidx = QADDR3(q);
            if (!r->files || sidx >= r->nfiles || r->files[sidx] < 0) RET(-EBADF);
            if (t != r && !ur_trylock(t)) RET(-EAGAIN);
            long e = ur_slot_dup(t, QFIDX(q), r->files[sidx]);
            if (e >= 0 && !(mfl & 1 /* IORING_MSG_RING_CQE_SKIP */)) ur_put(t, off, (s32) e, 0);
            if (t != r) { ur_evsignal(t); ur_unlock(t); }
            RET(e);
        }
        /* IORING_MSG_DATA, as Linux 7.3 checks it: no source fd, no CQE_SKIP, a file_index only as the CQE flags (FLAGS_PASS) */
        if ((u32) QADDR3(q) || (mfl & ~2u) || (!(mfl & 2) && QFIDX(q))) RET(-EINVAL);
        u32 cfl = (mfl & 2 /* IORING_MSG_RING_FLAGS_PASS */) ? QFIDX(q) : 0;
        if (t == r) { ur_put(r, off, (s32) len, cfl); RET(0); }
        if (!ur_trylock(t)) RET(-EAGAIN);
        if ((t->flags & UR_SETUP_R_DISABLED) && !t->enabled) { ur_unlock(t); RET(-EBADFD); }     /* the target ring is not enabled yet */
        ur_put(t, off, (s32) len, cfl);
        ur_evsignal(t); ur_unlock(t);
        RET(0);
    }

    case UR_OP_WAITID: return ur_waitid(r, q, res);
    case UR_OP_FUTEX_WAIT: case UR_OP_FUTEX_WAKE: case UR_OP_FUTEX_WAITV: return ur_futex(r, q, res);
    case UR_OP_URING_CMD: case UR_OP_URING_CMD128:
        if ((u32) QOFF(q) == 4 /* SOCKET_URING_OP_TX_TIMESTAMP */ && !QXF(q)) {
            int dom = 0; u32 dl = 4;
            if (SYS(55, fd, 1 /* SOL_SOCKET */, 39 /* SO_DOMAIN */, &dom, &dl, 0) >= 0) return ur_tx_timestamp(r, q, fd, res);
        }
        RET(ur_sock_cmd(r, q, fd));

    /* ---- buffers */
    case UR_OP_PROVIDE_BUFFERS: {
        u16 bgid = QBUF(q); u32 n = (u32) QFD(q); u64 bid0 = off;
        if (!n || !len || (bid0 + n) > 65536) RET(-EINVAL);
        struct ur_bg *g = ur_bg_find(r, bgid, 1);
        if (!g) RET(-ENOMEM);
        if (g->ring) RET(-EINVAL);
        for (u32 i = 0; i < n; i++) {
            if (g->n == g->cap) { u32 nc = g->cap ? g->cap * 2 : 16; struct ur_pb *p = realloc(g->pb, sizeof *p * nc); if (!p) RET(i ? 0 : -ENOMEM); g->pb = p; g->cap = nc; }
            g->pb[g->n].addr = addr + (u64) i * len; g->pb[g->n].len = len; g->pb[g->n].bid = (u16) (bid0 + i); g->n++;
        }
        RET(0);
    }
    case UR_OP_REMOVE_BUFFERS: {
        u16 bgid = QBUF(q); u32 n = (u32) QFD(q);
        struct ur_bg *g = ur_bg_find(r, bgid, 0);
        if (!g || g->ring) RET(-ENOENT);
        u32 k = n < g->n ? n : g->n;
        memmove(g->pb, g->pb + k, sizeof *g->pb * (g->n - k)); g->n -= k;
        RET(k ? (long) k : -ENOENT);
    }
    }
    RET(-EOPNOTSUPP);
}
#undef RET

/* which operations exist, for IORING_REGISTER_PROBE and for the check at submission */
static int ur_op_ok(u32 op) {
    switch (op) {
    case UR_OP_RECV_ZC: return 0;
    }
    return op < UR_OP_LAST;
}


/* ================================================================ submission, waiting, io_uring_enter ================================================================ */
static long ur_prep_how(struct ur_req *q);
static long ur_gin(void *dst, u64 src, size_t n);
static long ur_prep(struct ur *r, struct ur_req *q) {
    u8 op = QOP(q), fl = QFL(q);
    if (op >= UR_OP_LAST) return -EINVAL;
    if (fl & ~UR_SQE_ALL) return -EINVAL;
    if (r->res.op_on) {
        if (!(r->res.op[op >> 5] >> (op & 31) & 1)) return -EACCES;
        if ((fl & r->res.req) != r->res.req || (fl & ~(r->res.allow | r->res.req))) return -EACCES;
    }
    if (!ur_op_ok(op)) return -EOPNOTSUPP;
    u16 pers = QPERS(q);
    if (pers && (pers > 255 || !(r->pers_bits[pers >> 5] >> (pers & 31) & 1))) return -EINVAL;
    if (op == UR_OP_READV || op == UR_OP_WRITEV || op == UR_OP_READ || op == UR_OP_WRITE || op == UR_OP_READ_FIXED || op == UR_OP_WRITE_FIXED ||
        op == UR_OP_READ_MULTISHOT || op == UR_OP_READV_FIXED || op == UR_OP_WRITEV_FIXED) {                 /* __io_prep_rw: sqe->attr_type_mask / attr_ptr */
        u64 am = *(u64*) (q->sqe + 56);
        if (am) {
            struct { u16 flags, app_tag; u32 len; u64 addr, seed, rsvd; } pi;
            if (am != 1 /* IORING_RW_ATTR_FLAG_PI: the only attribute */) return -EINVAL;
            long pe = ur_gin(&pi, QADDR3(q), sizeof pi);
            if (pe) return pe;
            if (pi.rsvd) return -EINVAL;
            if (pi.len && pi.addr + pi.len < pi.addr) return -EFAULT;
        }
    }
    if ((fl & UR_SQE_BUFFER_SELECT) && op != UR_OP_READ && op != UR_OP_RECV && op != UR_OP_SEND && op != UR_OP_READ_MULTISHOT) return -EOPNOTSUPP;
    if ((QPRIO(q) & UR_RECVSEND_BUNDLE) && (op == UR_OP_SENDMSG || op == UR_OP_SEND_ZC || op == UR_OP_SENDMSG_ZC)) return -EINVAL;      /* io_sendmsg_prep / io_send_zc_prep */
    if (op == UR_OP_READ_MULTISHOT && !(fl & UR_SQE_BUFFER_SELECT)) return -EINVAL;
    switch (op) {
    case UR_OP_ACCEPT: {                                         /* Linux 7.3 io_accept_prep */
        u32 af = QPRIO(q), sf = QXF(q), slot = QFIDX(q);
        if (QLEN(q) || QBUF(q)) return -EINVAL;
        if (af & ~(UR_ACCEPT_MULTISHOT | UR_ACCEPT_DONTWAIT | UR_ACCEPT_POLL_FIRST)) return -EINVAL;
        if (slot) {
            if (sf & 02000000 /* SOCK_CLOEXEC */) return -EINVAL;
            if ((af & UR_ACCEPT_MULTISHOT) && slot != ~0u) return -EINVAL;
        }
        if (sf & ~(02000000u | 04000u)) return -EINVAL;
        break; }
    case UR_OP_NOP: case UR_OP_NOP128:                           /* unknown flag bits: EINVAL; CQE32 needs a ring with 32-byte CQEs */
        if (QXF(q) & ~UR_NOP_ALL) return -EINVAL;
        if ((QXF(q) & UR_NOP_CQE32) && !(r->flags & (UR_SETUP_CQE32 | UR_SETUP_CQE_MIXED))) return -EINVAL;
        break;
    case UR_OP_TIMEOUT:
        if (QLEN(q) != 1 || (QXF(q) & ~(UR_TIMEOUT_ABS | UR_TIMEOUT_BOOTTIME | UR_TIMEOUT_REALTIME | UR_TIMEOUT_ETIME_SUCCESS | UR_TIMEOUT_MULTISHOT | UR_TIMEOUT_IMMEDIATE_ARG))) return -EINVAL;
        if ((QXF(q) & UR_TIMEOUT_BOOTTIME) && (QXF(q) & UR_TIMEOUT_REALTIME)) return -EINVAL;
        break;
    case UR_OP_LINK_TIMEOUT: {
        if (QLEN(q) != 1 || (QXF(q) & ~(UR_TIMEOUT_ABS | UR_TIMEOUT_BOOTTIME | UR_TIMEOUT_REALTIME | UR_TIMEOUT_IMMEDIATE_ARG))) return -EINVAL;
        s64 ns = ur_tmo_ns(QADDR(q), QXF(q));
        if (ns < 0) return -EINVAL;
        q->period = ns; q->sflags = (u8) QXF(q);
        break; }
    case UR_OP_POLL_ADD:
        if (QLEN(q) & ~(UR_POLL_ADD_MULTI | UR_POLL_ADD_LEVEL)) return -EINVAL;
        break;
    case UR_OP_PROVIDE_BUFFERS: case UR_OP_REMOVE_BUFFERS:
        if (QXF(q) || QFD(q) <= 0) return -EINVAL;
        break;
    }
    if (op == UR_OP_OPENAT2) { long e = ur_prep_how(q); if (e < 0) return e; }
    return (r->bpf || r->tbpf) ? ur_bpf_run(r, q) : 0;
}

static long ur_submit(struct ur *r, u32 nr) {
    int rew = !!(r->flags & UR_SETUP_SQ_REWIND);                 /* SQ_REWIND: head and tail are ignored, the SQEs are read from index 0 on every call */
    u32 head = rew ? 0 : r->sq_head, tail = ur_ld(r, UR_RING_TAIL_SQ), entries = rew ? r->sq_entries : tail - head;
    if (entries > r->sq_entries) entries = r->sq_entries;
    if (nr < entries) entries = nr;
    if (!entries) return 0;
    long ret = entries; u32 left = entries;
    struct ur_req *chead = NULL, *ctail = NULL; int open = 0;
    r->insubmit = 1;
    do {
        u32 idx = head & r->sq_mask;
        if (r->sq_array) {
            idx = __atomic_load_n(&r->sq_array[idx], __ATOMIC_ACQUIRE);
            if (idx >= r->sq_entries) { head++; __atomic_add_fetch(ur_w(r, UR_RING_SQ_DROPPED), 1, __ATOMIC_RELAXED); break; }
        }
        struct ur_req *q = calloc(1, sizeof *q);
        if (!q) break;
        memcpy(q->sqe, r->sqes + (size_t) idx * r->sqe_size, r->sqe_size);   /* the program may reuse the slot at once (IORING_FEAT_SUBMIT_STABLE) */
        head++;
        int bad128 = 0;
        if (!(r->flags & UR_SETUP_SQE128) && (q->sqe[0] == UR_OP_NOP128 || q->sqe[0] == UR_OP_URING_CMD128)) {   /* io_init_req: a 128-byte SQE on a 64-byte ring */
            if (!(r->flags & UR_SETUP_SQE_MIXED) || idx >= r->sq_entries - 1) bad128 = 1;     /* needs SQE_MIXED and two entries that do not wrap */
            else {
                memcpy(q->sqe + 64, r->sqes + (size_t) (idx + 1) * 64, 64);                  /* the second half is the next slot of the SQE array */
                if (left >= 2) { left--; head++; }                                           /* it uses two entries of the batch */
                else if ((r->flags & UR_SETUP_SQPOLL) && (u32) (tail - head) > 0) head++;    /* SQPOLL caps the batch: takes the next entry anyway */
                else bad128 = 1;
            }
        }
        q->id = r->next_id++; q->seq = r->nsub++; q->fd = -1; q->pfd = -1;
        long e = bad128 ? -EINVAL : ur_prep(r, q);
        int fail = 0;
        if (!e && QOP(q) == UR_OP_LINK_TIMEOUT) {
            if (!ctail || !open || ctail->lto) e = -EINVAL;
            else {
                ctail->lto = q; q->owner = ctail;
                open = !!(QFL(q) & (UR_SQE_IO_LINK | UR_SQE_IO_HARDLINK));
                if (!open) { ur_enqueue(r, chead); chead = ctail = NULL; }
                continue_loop:;
                if (--left) continue; else break;
            }
        }
        if (e) {                                              /* as the kernel's io_submit_fail_init: the request fails with its own error, the head of the chain before it is cancelled; */
            q->pre = (s32) e;                                 /* a request that is itself linked goes on assembling the chain (its rest is cancelled when the chain runs) */
            if (chead && !chead->pre) chead->pre = -ECANCELED;
            if (QFL(q) & (UR_SQE_IO_LINK | UR_SQE_IO_HARDLINK)) {
                if (ctail) ctail->link = q; else chead = q;
                ctail = q; open = 1;
            } else {
                fail = 1;
                if (chead) { ctail->link = q; ur_enqueue(r, chead); }
                else { ur_put(r, QUD(q), (s32) e, 0); r->ncompl++; ur_bury(r, q); }
                chead = ctail = NULL; open = 0;
            }
        } else {
            if (ctail) ctail->link = q; else chead = q;
            ctail = q;
            open = !!(QFL(q) & (UR_SQE_IO_LINK | UR_SQE_IO_HARDLINK));
            if (!open) { ur_enqueue(r, chead); chead = ctail = NULL; }
        }
        if (fail && !(r->flags & UR_SETUP_SUBMIT_ALL)) { left--; break; }
        (void) &&continue_loop;
    } while (--left);
    if (chead) ur_enqueue(r, chead);                          /* a chain that the batch ends in the middle of runs as it is */
    if (left) ret -= left;
    if (rew) r->sq_head = 0;                                     /* (the ring's head word stays 0) */
    else { r->sq_head = head; ur_st(r, UR_RING_HEAD_SQ, head); }
    r->insubmit = 0;
    if (r->hold) ur_release(r);
    ur_reap_dead(r);
    return ret;
}

/* ---- one look at everything that waits: completes what is ready.  Returns how many requests it woke. */
static int ur_pass(struct ur *r) {
    int did = 0;
    ur_flush_ovf(r);
    u32 n = 0;
    for (struct ur_req *q = r->pend; q; q = q->next) n++;
    if (n) {
        struct ur_req **qs = malloc(sizeof *qs * n); struct pollfd *pf = malloc(sizeof *pf * n); int *pi = malloc(sizeof *pi * n);
        if (qs && pf && pi) {
            u32 i = 0, np = 0;
            for (struct ur_req *q = r->pend; q && i < n; q = q->next, i++) {
                qs[i] = q; pi[i] = -1;
                if (q->state == URS_POLL && !(q->multi && QOP(q) == UR_OP_POLL_ADD && q->svc == r->gen)) { pf[np].fd = q->pfd; pf[np].events = (short) q->pev; pf[np].revents = 0; pi[i] = (int) np++; }
            }
            if (np) { struct { s64 s, n; } z = { 0, 0 }; hs(HOP_ppoll, (long) pf, np, (long) &z, 0, 8, 0); }
            s64 now = ur_mono();
            for (u32 k = 0; k < i; k++) {
                struct ur_req *q = qs[k];
                if (q->state == URS_DEAD || !q->armed) continue;
                int wake = 0;
                switch (q->state) {
                case URS_POLL: if (pi[k] >= 0 && pf[pi[k]].revents) { q->rev = (u16) pf[pi[k]].revents; wake = UR_WAKE_POLL; } break;
                case URS_TIMER:
                    if (QOP(q) == UR_OP_TIMEOUT && q->count && !q->multi && r->nposted - q->posted0 >= q->count) wake = UR_WAKE_COUNT;
                    else if (now >= q->deadline) wake = UR_WAKE_TIMER;
                    break;
                case URS_RETRY: if (now >= q->deadline) wake = UR_WAKE_RETRY; break;
                }
                if (!wake) continue;
                did++;
                if (QOP(q) == UR_OP_LINK_TIMEOUT) { ur_lto_expire(r, q); continue; }
                q->wake = (u8) wake;
                ur_step(r, q);
            }
        }
        free(qs); free(pf); free(pi);
    }
    ur_reap_dead(r);
    return did;
}
static void ur_pump(struct ur *r) { for (int k = 0; k < 64 && ur_pass(r); k++) ; }

/* ---- wait until `min` CQEs are there (GETEVENTS) */
static long ur_wait(struct ur *r, u32 min, u32 flags, u64 argp, u64 argsz) {
    u64 sigp = 0; s64 user_dl = -1;
    if ((flags & UR_ENTER_EXT_ARG_REG) && (flags & UR_ENTER_EXT_ARG)) {                  /* registered wait arguments (io_get_ext_arg_reg): argp is an offset into the region */
        if (argsz != 64) return -EINVAL;                                                 /* sizeof(struct io_uring_reg_wait) */
        if (argp % sizeof(long) || argp + 64 < argp || argp + 64 > (r->rg_wait ? r->rg_size : 0)) return -EFAULT;
        u8 *w = r->rg_mem + argp;
        if (*(u32*) (w + 20) & ~1u) return -EINVAL;                                      /* flags: only IORING_REG_WAIT_TS */
        u64 sm = *(u64*) (w + 24); u32 sz = *(u32*) (w + 32);
        if (sm) { if (sz != 8) return -EINVAL; sigp = sm; }
        if (*(u32*) (w + 20) & 1) { s64 ns = ur_ts_ns((u64) w); if (ns < 0) return -EINVAL; user_dl = ur_deadline(r, ns, (flags & UR_ENTER_ABS_TIMER) ? UR_TIMEOUT_ABS : 0); }
    } else if (flags & UR_ENTER_EXT_ARG) {
        if (argsz != 24) return -EINVAL;
        if (!argp) return -EFAULT;
        u64 sm = *(u64*) argp; u32 sz = *(u32*) (argp + 8); u64 ts = *(u64*) (argp + 16);
        if (sm) { if (sz != 8) return -EINVAL; sigp = sm; }
        if (ts) { s64 ns = ur_ts_ns(ts); if (ns < 0) return -EINVAL; user_dl = ur_deadline(r, ns, (flags & UR_ENTER_ABS_TIMER) ? UR_TIMEOUT_ABS : 0); }
    } else if (argp) { if (argsz != 8) return -EINVAL; sigp = argp; }
    else if (argsz && argsz != 8 && argsz != 0) return -EINVAL;
    u64 sigm = 0; if (sigp) sigm = *(u64*) sigp & ~(1ULL << 30);           /* the guest cannot block SIGSYS: pemu answers seccomp with it */
    if (min > r->cq_entries) min = r->cq_entries;
    for (;;) {
        ur_pump(r); ur_evsignal(r);
        if (ur_cq_ready(r) >= min) return 0;
        s64 now = ur_mono();
        if (user_dl >= 0 && now >= user_dl) return -ETIME;
        u32 n = 1; for (struct ur_req *q = r->pend; q; q = q->next) n++;
        struct pollfd *pf = malloc(sizeof *pf * n);
        if (!pf) return -ENOMEM;
        u32 np = 0; s64 dl = user_dl;
        for (struct ur_req *q = r->pend; q; q = q->next) {
            if (q->state == URS_POLL) { if (q->multi && QOP(q) == UR_OP_POLL_ADD && q->svc == r->gen) continue; pf[np].fd = q->pfd; pf[np].events = (short) q->pev; pf[np].revents = 0; np++; }
            else if ((q->state == URS_TIMER || q->state == URS_RETRY) && (dl < 0 || q->deadline < dl)) dl = q->deadline;
        }
        ur_wake_make(&r->wk);
        pf[np].fd = r->wk.fd[0]; pf[np].events = 1; pf[np].revents = 0;
        struct { s64 s, n; } ts, *tp = NULL;
        if (dl >= 0) { s64 d = dl - now; if (d < 0) d = 0; ts.s = d / 1000000000LL; ts.n = d % 1000000000LL; tp = &ts; }
        __atomic_add_fetch(&r->waiters, 1, __ATOMIC_SEQ_CST);
        ur_unlock(r);
        long rc = hs(HOP_ppoll, (long) pf, np + 1, (long) tp, sigp ? (long) &sigm : 0, 8, 0);
        int woke = pf[np].revents;
        free(pf);
        ur_lock(r);
        __atomic_sub_fetch(&r->waiters, 1, __ATOMIC_SEQ_CST);
        if (woke) ur_wake_drain(&r->wk);
        if (rc == -EINTR) return -EINTR;
        if (rc < 0 && rc != -EINTR) return rc;
    }
}

static long ur_enter(u64 fd, u64 to_submit, u64 min_complete, u64 flags, u64 argp, u64 argsz) {
    if (flags & ~(u64) UR_ENTER_ALL) return -EINVAL;
    struct ur *r = ur_find((long) (int) fd, !!(flags & UR_ENTER_REGISTERED_RING));
    if (!r) return -EBADF;
    ur_lock(r);
    if (!r->enabled) { ur_unlock(r); return -EBADFD; }
    if (!(r->flags & UR_SETUP_SQPOLL)) pcap_save(&r->cr);      /* the requests run with the sets of the thread that submits them */
    r->gen++;
    long ret = 0;
    if (r->flags & UR_SETUP_SQPOLL) {                          /* the service thread submits; enter only wakes it and waits */
        if (!r->foreign) {
            if (flags & UR_ENTER_SQ_WAKEUP) { r->sq_idle_dl = ur_mono() + r->sq_idle; __atomic_and_fetch(ur_w(r, UR_RING_SQ_FLAGS), ~UR_SQ_NEED_WAKEUP, __ATOMIC_SEQ_CST); }
            ur_svc_kick();
            if (!ur_svc_on) ur_submit(r, ~0u);                  /* no thread could be made */
        }
        while ((flags & UR_ENTER_SQ_WAIT) && !r->foreign && ur_svc_on && ur_ld(r, UR_RING_TAIL_SQ) - r->sq_head >= r->sq_entries) { ur_unlock(r); sched_yield(); ur_lock(r); }
        ret = (long) (u32) to_submit;
    } else if (to_submit) {
        ret = ur_submit(r, (u32) to_submit);
        if (ret != (long) (u32) to_submit) goto out;
    }
    ur_pump(r);
    if (flags & UR_ENTER_GETEVENTS) {
        long w = ur_wait(r, (u32) min_complete, (u32) flags, argp, argsz);
        if (!ret) ret = w;
    }
out:
    ur_evsignal(r);
    if (r->pend && !(r->flags & UR_SETUP_DEFER_TASKRUN)) ur_svc_kick();   /* what still waits completes without another enter */
    ur_unlock(r);
    return ret;
}

/* after fork() in the child: the requests are the parent's (the CQ ring is shared, running them here would complete them twice) */
static void ur_fork_child(struct ur *r) {
    ur_free_reqs(r->pend); ur_free_reqs(r->hold); ur_free_reqs(r->dead);
    r->pend = r->pend_tail = r->hold = r->hold_tail = r->dead = NULL;
    while (r->ovf) { struct ur_ovf *o = r->ovf; r->ovf = o->next; free(o); }
    r->ncompl = r->nsub; r->draining = 0; r->waiters = 0;
    r->foreign = !!(r->flags & UR_SETUP_SQPOLL);
    ur_wake_close(&r->wk); ur_wake_make(&r->wk);                  /* its own: the wake-ups of parent and child must not mix */
}

/* ================================================================ io_uring_register ================================================================
 * Layouts are those of uapi/linux/io_uring.h.  Guest memory is read and written through guest_copy: a bad pointer is EFAULT, not a crash of pemu.
 * Resource tags (REGISTER_*2 with a tags array) are accepted and ignored: no CQE is posted when a tagged resource is released. */
struct ur_iov_ { u64 base, len; };
static long ur_gin(void *dst, u64 src, size_t n) { return (!src || guest_copy(0, (void*) src, dst, n) < 0) ? -EFAULT : 0; }
static long ur_gout(u64 dst, const void *src, size_t n) { return (!dst || guest_copy(1, (void*) dst, (void*) src, n) < 0) ? -EFAULT : 0; }

/* registered files: s32 descriptors (-1 = empty slot) */
static long ur_reg_files(struct ur *r, u64 arg, u32 n, int sparse) {
    if (r->files) return -EBUSY;
    if (!n) return -EINVAL;
    long e = ur_files_alloc(r, n);
    if (e < 0) return e;
    if (sparse) return 0;
    for (u32 i = 0; i < n; i++) {
        s32 f;
        if ((e = ur_gin(&f, arg + 4ull * i, 4)) < 0) goto bad;
        if (f == -1) continue;
        if (f < 0) { e = -EBADF; goto bad; }
        if ((e = ur_slot_set(r, i, f)) < 0) goto bad;
    }
    return 0;
bad:
    ur_files_free(r);
    return e;
}
static long ur_reg_files_update(struct ur *r, u32 off, u64 arg, u32 n) {
    if (!r->files) return -ENXIO;
    if (!n) return -EINVAL;
    u32 i;
    for (i = 0; i < n; i++) {
        s32 f; long e = ur_gin(&f, arg + 4ull * i, 4);
        if (e < 0) return i ? (long) i : e;
        if ((u64) off + i >= r->nfiles) return i ? (long) i : -EINVAL;
        if (f == -2) continue;                                  /* IORING_REGISTER_FILES_SKIP */
        if (f < -1) return i ? (long) i : -EBADF;
        e = ur_slot_set(r, off + i, f);
        if (e < 0) return i ? (long) i : e;
    }
    return (long) i;
}

/* registered buffers: an array of struct iovec; an entry with base 0 and length 0 is an empty slot */
static long ur_buf_check(struct ur_iov_ *v) {
    if (!v->base && !v->len) return 0;
    if (!v->len || v->len > (1ull << 30) || v->base + v->len < v->base) return -EFAULT;
    return 0;
}
static long ur_reg_bufs(struct ur *r, u64 arg, u32 n, int sparse) {
    if (r->bufs) return -EBUSY;
    if (!n || n > UR_MAXBUFS) return -EINVAL;
    struct ur_buf *b = calloc(n, sizeof *b);
    if (!b) return -ENOMEM;
    if (!sparse) for (u32 i = 0; i < n; i++) {
        struct ur_iov_ v; long e = ur_gin(&v, arg + 16ull * i, 16);
        if (e < 0 || (e = ur_buf_check(&v)) < 0) { free(b); return e; }
        b[i].base = v.base; b[i].len = v.len;
    }
    r->bufs = b; r->nbufs = n;
    return 0;
}
static long ur_reg_bufs_update(struct ur *r, u32 off, u64 arg, u32 n) {
    if (!r->bufs) return -ENXIO;
    if (!n) return -EINVAL;
    u32 i;
    for (i = 0; i < n; i++) {
        struct ur_iov_ v; long e = ur_gin(&v, arg + 16ull * i, 16);
        if (e < 0 || (e = ur_buf_check(&v)) < 0) return i ? (long) i : e;
        if ((u64) off + i >= r->nbufs) return i ? (long) i : -EINVAL;
        r->bufs[off + i].base = v.base; r->bufs[off + i].len = v.len;
    }
    return (long) i;
}

/* the ring of provided buffers (IORING_REGISTER_PBUF_RING) */
static void ur_pbm_drop(struct ur *r, u16 bgid) {
    struct ur_pbm **pp = &r->pbm;
    while (*pp && (*pp)->bgid != bgid) pp = &(*pp)->next;
    struct ur_pbm *m = *pp; if (!m) return;
    *pp = m->next;
    if (m->mem) hs(HOP_munmap, (long) m->mem, (long) m->len, 0, 0, 0, 0);
    hs(HOP_close, m->fd, 0, 0, 0, 0, 0); free(m);
}
static long ur_reg_pbuf(struct ur *r, u64 arg, u32 nr) {
    u8 g[40];
    if (nr != 1) return -EINVAL;
    long e = ur_gin(g, arg, sizeof g); if (e < 0) return e;
    u64 addr = *(u64*) g; u32 ents = *(u32*) (g + 8); u16 bgid = *(u16*) (g + 12), fl = *(u16*) (g + 14);
    for (int i = 16; i < 40; i++) if (g[i]) return -EINVAL;
    if (fl & ~3u /* IOU_PBUF_RING_MMAP | IOU_PBUF_RING_INC */) return -EINVAL;
    if (!ents || (ents & (ents - 1)) || ents >= 65536) return -EINVAL;
    struct ur_bg *old = ur_bg_find(r, bgid, 0);
    if (old && (old->ring || old->n)) return -EEXIST;
    size_t len = ur_pg((size_t) ents * 16);
    struct ur_pbm *m = NULL; u8 *mem;
    if (fl & 1) {
        if (addr) return -EINVAL;
        m = calloc(1, sizeof *m); if (!m) return -ENOMEM;
        long mfd = hs(HOP_memfd_create, (long) "io_uring_pbuf", 1 /* MFD_CLOEXEC */, 0, 0, 0, 0);
        if (mfd < 0) { free(m); return mfd; }
        if ((e = hs(HOP_ftruncate, mfd, (long) len, 0, 0, 0, 0)) < 0) { hs(HOP_close, mfd, 0, 0, 0, 0, 0); free(m); return e; }
        long mm = hs(HOP_mmap, 0, (long) len, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, 0);
        if (mm < 0 && mm > -4096) { hs(HOP_close, mfd, 0, 0, 0, 0, 0); free(m); return mm; }
        m->fd = ur_hfd((int) mfd); m->mem = (u8*) mm; m->len = len; m->bgid = bgid;
        m->next = r->pbm; r->pbm = m;
        mem = m->mem;
    } else {
        if (!addr) return -EFAULT;
        if (addr & (UR_PAGE - 1)) return -EINVAL;
        mem = (u8*) addr;
    }
    struct ur_bg *bg = old ? old : ur_bg_find(r, bgid, 1);            /* an empty legacy group is replaced */
    if (!bg) { if (m) ur_pbm_drop(r, bgid); return -ENOMEM; }
    free(bg->pb); memset(bg, 0, sizeof *bg);
    bg->used = 1; bg->bgid = bgid; bg->ring = 1; bg->inc = (fl & 2) != 0; bg->ring_mem = mem; bg->ring_entries = ents; bg->head = 0;
    return 0;
}
static long ur_unreg_pbuf(struct ur *r, u64 arg, u32 nr) {
    u8 g[40];
    if (nr != 1) return -EINVAL;
    long e = ur_gin(g, arg, sizeof g); if (e < 0) return e;
    for (int i = 16; i < 40; i++) if (g[i]) return -EINVAL;
    if (*(u16*) (g + 14)) return -EINVAL;
    u16 bgid = *(u16*) (g + 12);
    struct ur_bg *bg = ur_bg_find(r, bgid, 0);
    if (!bg || !bg->ring) return -ENOENT;
    ur_bg_drop(bg); ur_pbm_drop(r, bgid);
    return 0;
}
static long ur_pbuf_status(struct ur *r, u64 arg) {
    u32 s[10];
    long e = ur_gin(s, arg, sizeof s); if (e < 0) return e;
    for (int i = 2; i < 10; i++) if (s[i]) return -EINVAL;
    struct ur_bg *bg = ur_bg_find(r, (u16) s[0], 0);
    if (!bg) return -ENOENT;
    if (!bg->ring) return -EINVAL;
    s[1] = bg->head;
    return ur_gout(arg, s, sizeof s);
}

static long ur_reg_probe(u64 arg, u32 nr) {
    if (!arg || nr > 256) return -EINVAL;
    u8 hd[16]; long e = ur_gin(hd, arg, 16); if (e < 0) return e;
    for (int i = 0; i < 16; i++) if (hd[i]) return -EINVAL;
    u32 n = nr < UR_OP_LAST ? nr : UR_OP_LAST;
    u8 *o = calloc(1, 16 + (size_t) UR_OP_LAST * 8); if (!o) return -ENOMEM;
    o[0] = UR_OP_LAST - 1;                                            /* last_op */
    for (u32 i = 0; i < n; i++) { o[16 + i * 8] = (u8) i; if (ur_op_ok(i)) *(u16*) (o + 16 + i * 8 + 2) = 1 /* IO_URING_OP_SUPPORTED */; }
    o[1] = (u8) n;                                                    /* ops_len */
    e = ur_gout(arg, o, 16 + (size_t) n * 8);
    free(o);
    return e;
}

/* io_parse_restrictions(): no entry at all denies everything */
static long ur_parse_res(u64 arg, u32 nr, struct ur_res *out) {
    struct ur_res t; memset(&t, 0, sizeof t);
    if (!arg || nr > 256) return -EINVAL;
    for (u32 i = 0; i < nr; i++) {
        u8 e16[16]; long e = ur_gin(e16, arg + 16ull * i, 16); if (e < 0) return e;
        u16 opc = *(u16*) e16; u8 v = e16[2];
        switch (opc) {
        case 0: if (v >= UR_REG_LAST) return -EINVAL; t.reg[v >> 5] |= 1u << (v & 31); t.reg_on = 1; break;   /* REGISTER_OP */
        case 1: if (v >= UR_OP_LAST) return -EINVAL; t.op[v >> 5] |= 1u << (v & 31); t.op_on = 1; break;      /* SQE_OP */
        case 2: t.allow = v; t.op_on = 1; break;                                                              /* SQE_FLAGS_ALLOWED */
        case 3: t.req = v; t.op_on = 1; break;                                                                /* SQE_FLAGS_REQUIRED */
        default: return -EINVAL;
        }
    }
    if (!nr) t.op_on = t.reg_on = 1;
    *out = t;
    return 0;
}

static long ur_reg_restrictions(struct ur *r, u64 arg, u32 nr) {
    if (!(r->flags & UR_SETUP_R_DISABLED)) return -EBADFD;
    if (r->res.op_on || r->res.reg_on) return -EBUSY;
    return ur_parse_res(arg, nr, &r->res);
}

/* fd == -1: restrictions of the task (io_register_restrictions_task), copied into every ring it sets up from now on */
static long ur_reg_task_restrictions(u64 arg, u32 nr) {
    if (core_sct.ur.op_on || core_sct.ur.reg_on || core_sct.ubpf) return -EPERM;   /* task BPF filters count as registered restrictions */
    if (!sc_nnp() && !PEMU_CAPABLE(PCAP_SYS_ADMIN)) return -EACCES;
    if (nr != 1) return -EINVAL;
    u8 h[16]; long e = ur_gin(h, arg, sizeof h); if (e < 0) return e;       /* struct io_uring_task_restriction: flags, nr_res, resv[3] */
    if (*(u16*) h || *(u32*) (h + 4) || *(u32*) (h + 8) || *(u32*) (h + 12)) return -EINVAL;
    return ur_parse_res(arg + 16, *(u16*) (h + 2), &core_sct.ur);
}

static long ur_reg_ringfds(u64 arg, u32 nr, int unreg) {
    if (!arg || !nr || nr > UR_MAXREGRING) return -EINVAL;
    u32 i;
    for (i = 0; i < nr; i++) {
        u8 u[16]; long e = ur_gin(u, arg + 16ull * i, 16);
        if (e < 0) return i ? (long) i : e;
        u32 off = *(u32*) u, resv = *(u32*) (u + 4); u64 data = *(u64*) (u + 8);
        if (resv) return i ? (long) i : -EINVAL;
        if (unreg) {
            if (data || off >= UR_MAXREGRING) return i ? (long) i : -EINVAL;
            ur_regring[off] = NULL;
            continue;
        }
        struct ur *t = ur_find((long) (s32) data, 0);
        if (!t) return i ? (long) i : (data > 0x7fffffffu ? -EBADF : -EOPNOTSUPP);
        if (off == ~0u) { for (off = 0; off < UR_MAXREGRING; off++) if (!ur_regring[off]) break; if (off == UR_MAXREGRING) return i ? (long) i : -ENFILE; }
        else if (off >= UR_MAXREGRING) return i ? (long) i : -EINVAL;
        else if (ur_regring[off]) return i ? (long) i : -EBUSY;
        ur_regring[off] = t;
        *(u32*) u = off;
        ur_gout(arg + 16ull * i, u, 4);
    }
    return (long) i;
}

/* IORING_REGISTER_RESIZE_RINGS (DEFER_TASKRUN rings): new rings appended to the memfd, the entries in flight copied over; the program maps them again */
static long ur_resize(struct ur *r, u64 arg, u32 nr) {
    u8 p[120];
    if (nr != 1) return -EINVAL;
    if (!(r->flags & UR_SETUP_DEFER_TASKRUN)) return -EINVAL;
    long e = ur_gin(p, arg, sizeof p); if (e < 0) return e;
    u32 pfl = *(u32*) (p + 8);
    if (pfl & ~(UR_SETUP_CQSIZE | UR_SETUP_CLAMP)) return -EINVAL;
    u32 flags = pfl | (r->flags & (UR_SETUP_SQE128 | UR_SETUP_SQE_MIXED | UR_SETUP_CQE32 | UR_SETUP_CQE_MIXED | UR_SETUP_NO_SQARRAY));
    u32 sqn = *(u32*) p, cqn = *(u32*) (p + 4);
    if (!sqn) return -EINVAL;
    if (sqn > UR_MAX_ENTRIES) { if (!(flags & UR_SETUP_CLAMP)) return -EINVAL; sqn = UR_MAX_ENTRIES; }
    sqn = ur_pow2(sqn);
    if (flags & UR_SETUP_CQSIZE) {
        if (!cqn) return -EINVAL;
        if (cqn > UR_MAX_CQ_ENTRIES) { if (!(flags & UR_SETUP_CLAMP)) return -EINVAL; cqn = UR_MAX_CQ_ENTRIES; }
        cqn = ur_pow2(cqn);
        if (cqn < sqn) return -EINVAL;
    } else cqn = 2 * sqn;
    struct ur_layout l = ur_layout(flags, sqn, cqn);
    int fd = ur_ring_fd(r); if (fd < 0) return -EBADF;
    struct stat st;
    if ((e = hs(HOP_fstat, fd, (long) &st, 0, 0, 0, 0)) < 0) return e;
    u64 base = ur_pg((size_t) st.st_size), total = l.rings_len + l.sqes_len;
    if (base + total > (1ULL << 30)) return -ENOMEM;
    if ((e = hs(HOP_ftruncate, fd, (long) (base + total), 0, 0, 0, 0)) < 0) return e;
    long m = hs(HOP_mmap, 0, (long) total, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (long) base);
    if (m < 0 && m > -4096) return m;
    u8 *nrings = (u8*) m, *nsqes = nrings + l.rings_len;
#define UR_NW(o) (*(u32*) (nrings + (o)))
    u32 sqh = r->sq_head, sqt = ur_ld(r, UR_RING_TAIL_SQ), cqh = ur_ld(r, UR_RING_HEAD_CQ), cqt = *ur_w(r, UR_RING_TAIL_CQ);
    u32 *narr = (flags & UR_SETUP_NO_SQARRAY) ? NULL : (u32*) (nrings + l.arr_off);
    if (sqt - sqh > sqn || cqt - cqh > cqn) { hs(HOP_munmap, m, (long) total, 0, 0, 0, 0); return -EOVERFLOW; }
    int tail128 = 0;                                              /* SQE_MIXED: the entry being copied is the second half of a 128-byte SQE */
    for (u32 i = sqh; i != sqt; i++) {
        u32 dst = i & (sqn - 1), src = i & r->sq_mask;
        if (narr) {
            src = r->sq_array[src];
            if (src >= r->sq_entries) { narr[dst] = ~0u; continue; }
            narr[dst] = dst;
        }
        if (tail128) { tail128 = 0; continue; }                      /* its content went with the first half */
        if ((flags & UR_SETUP_SQE_MIXED) && i + 1 != sqt && src < r->sq_entries - 1 &&
            (r->sqes[(size_t) src * 64] == UR_OP_NOP128 || r->sqes[(size_t) src * 64] == UR_OP_URING_CMD128)) {
            if (dst == sqn - 1) { hs(HOP_munmap, m, (long) total, 0, 0, 0, 0); return -EOVERFLOW; }   /* it would wrap in the smaller ring */
            memcpy(nsqes + (size_t) (dst + 1) * 64, r->sqes + (size_t) (src + 1) * 64, 64); tail128 = 1;
        }
        memcpy(nsqes + (size_t) dst * l.sqe_sz, r->sqes + (size_t) src * r->sqe_size, r->sqe_size);
    }
    int big_tail = 0;                                             /* CQE_MIXED: the slot being copied is the second half of a 32-byte CQE */
    for (u32 i = cqh; i != cqt; i++) {
        if (flags & UR_SETUP_CQE_MIXED) {
            if (big_tail) big_tail = 0;
            else if (*(u32*) (r->rings + UR_RING_CQES + (size_t) (i & r->cq_mask) * 16 + 12) & UR_CQE_F_32) {
                if ((i & (cqn - 1)) == cqn - 1) { hs(HOP_munmap, m, (long) total, 0, 0, 0, 0); return -EOVERFLOW; }   /* it would wrap in the smaller ring */
                big_tail = 1;
            }
        }
        memcpy(nrings + UR_RING_CQES + (size_t) (i & (cqn - 1)) * l.cqe_sz, r->rings + UR_RING_CQES + (size_t) (i & r->cq_mask) * r->cqe_size, r->cqe_size);
    }
    UR_NW(UR_RING_HEAD_SQ) = sqh; UR_NW(UR_RING_TAIL_SQ) = sqt; UR_NW(UR_RING_HEAD_CQ) = cqh; UR_NW(UR_RING_TAIL_CQ) = cqt;
    UR_NW(UR_RING_SQ_MASK) = sqn - 1; UR_NW(UR_RING_CQ_MASK) = cqn - 1; UR_NW(UR_RING_SQ_ENTRIES) = sqn; UR_NW(UR_RING_CQ_ENTRIES) = cqn;
    UR_NW(UR_RING_SQ_DROPPED) = ur_ld(r, UR_RING_SQ_DROPPED); UR_NW(UR_RING_CQ_FLAGS) = ur_ld(r, UR_RING_CQ_FLAGS); UR_NW(UR_RING_CQ_OVERFLOW) = ur_ld(r, UR_RING_CQ_OVERFLOW);
    UR_NW(UR_RING_SQ_FLAGS) = ur_ld(r, UR_RING_SQ_FLAGS) | UR_SQ_TASKRUN | UR_SQ_NEED_WAKEUP;
#undef UR_NW
    u8 out[120]; memcpy(out, p, sizeof out);
    *(u32*) out = sqn; *(u32*) (out + 4) = cqn; *(u32*) (out + 8) = flags;
    ur_offsets(out, flags, l.arr_off);
    *(u64*) (out + 40 + 32) = 0; *(u64*) (out + 80 + 32) = 0;
    if ((e = ur_gout(arg, out, sizeof out)) < 0) { hs(HOP_munmap, m, (long) total, 0, 0, 0, 0); return e; }
    if (r->own_map) hs(HOP_munmap, (long) r->rings, (long) (r->sqes_off + r->sqes_len), 0, 0, 0, 0);
    r->rings = nrings; r->sqes = nsqes; r->own_map = 1; r->map_base = base;
    r->rings_len = l.rings_len; r->sqes_len = l.sqes_len; r->sqes_off = l.rings_len;
    r->flags = (r->flags & ~UR_SETUP_NO_MMAP) | (flags & (UR_SETUP_CQSIZE | UR_SETUP_CLAMP));
    r->sq_entries = sqn; r->cq_entries = cqn; r->sq_mask = sqn - 1; r->cq_mask = cqn - 1; r->sq_array = narr;
    ur_note(fd, base, l.rings_len, l.sqes_len);
    ur_flush_ovf(r);
    return 0;
}

/* ---- IORING_REGISTER_NAPI / UNREGISTER_NAPI.  Busy polling of a network card queue has nothing to do in an emulation, but the settings are a contract: the
 * program reads back what it set, and the static napi ids are checked, kept, refused when already there.  Nothing here changes how requests run.  The answers
 * are the kernel's (6.18, measured): the old settings are written back to the program BEFORE the opcode is looked at. */
static u32 ur_napi_min(void) {                      /* MIN_NAPI_ID = NR_CPUS + 1 of the host kernel; sysfs says NR_CPUS - 1; 257 (the smallest there is) when it does not */
    static u32 min;
    if (min) return min;
    u32 v = 257; long fd = hs(HOP_openat, AT_FDCWD, (long) "/sys/devices/system/cpu/kernel_max", O_RDONLY | O_CLOEXEC, 0, 0, 0);
    if (fd >= 0) {
        char b[24]; long n = hs(HOP_read, fd, (long) b, sizeof b - 1, 0, 0, 0); hs(HOP_close, fd, 0, 0, 0, 0, 0);
        u64 k = 0; int ok = n > 0;
        for (long i = 0; i < n && b[i] >= '0' && b[i] <= '9'; i++) k = k * 10 + (u64) (b[i] - '0');
        if (ok && b[0] >= '0' && b[0] <= '9' && k >= 1 && k < 0x100000) v = (u32) k + 2;
    }
    return min = v;
}
static void ur_napi_clear(struct ur *r) { r->napi_n = 0; }
static long ur_napi_register(struct ur *r, u64 arg, u32 nr) {
    if (!arg || nr != 1) return -EINVAL;
    u8 u[16]; long e = ur_gin(u, arg, sizeof u); if (e < 0) return e;
    u32 to = *(u32*) u, param = *(u32*) (u + 8);
    if (u[6] || u[7] || *(u32*) (u + 12)) return -EINVAL;
    u8 old[16]; memset(old, 0, sizeof old);
    *(u32*) old = r->napi_to; old[4] = r->napi_pref; *(u32*) (old + 8) = r->napi_mode;
    if ((e = ur_gout(arg, old, sizeof old)) < 0) return e;
    switch (u[5]) {
    case 0:                                          /* IO_URING_NAPI_REGISTER_OP: new settings, the static ids start again */
        if (param != UR_NAPI_DYNAMIC && param != UR_NAPI_STATIC) return -EINVAL;
        ur_napi_clear(r); r->napi_mode = (u8) param; r->napi_to = to > UR_NAPI_BUSY_MAX ? UR_NAPI_BUSY_MAX : to; r->napi_pref = !!u[4];
        return 0;
    case 1: case 2: {                                /* STATIC_ADD_ID / STATIC_DEL_ID */
        if (r->napi_mode != UR_NAPI_STATIC || param < ur_napi_min()) return -EINVAL;
        u32 lo = 0, hi = r->napi_n;
        while (lo < hi) { u32 m = lo + (hi - lo) / 2; if (r->napi_ids[m] < param) lo = m + 1; else hi = m; }
        int have = lo < r->napi_n && r->napi_ids[lo] == param;
        if (u[5] == 2) {
            if (!have) return -ENOENT;
            memmove(r->napi_ids + lo, r->napi_ids + lo + 1, (size_t) (r->napi_n - lo - 1) * sizeof *r->napi_ids); r->napi_n--;
            return 0;
        }
        if (have) return -EEXIST;
        if (r->napi_n == r->napi_cap) {
            if (r->napi_cap >= (1u << 20)) return -ENOMEM;
            u32 cap = r->napi_cap ? r->napi_cap * 2 : 16; u32 *t = realloc(r->napi_ids, (size_t) cap * sizeof *t);
            if (!t) return -ENOMEM;
            r->napi_ids = t; r->napi_cap = cap;
        }
        memmove(r->napi_ids + lo + 1, r->napi_ids + lo, (size_t) (r->napi_n - lo) * sizeof *r->napi_ids); r->napi_ids[lo] = param; r->napi_n++;
        return 0; }
    }
    return -EINVAL;
}
static long ur_napi_unregister(struct ur *r, u64 arg, u32 nr) {
    if (nr != 1) return -EINVAL;
    if (arg) { u8 old[16]; memset(old, 0, sizeof old); *(u32*) old = r->napi_to; old[4] = r->napi_pref; long e = ur_gout(arg, old, sizeof old); if (e < 0) return e; }
    ur_napi_clear(r); r->napi_to = 0; r->napi_pref = 0; r->napi_mode = UR_NAPI_INACTIVE;
    return 0;
}

/* ---- IORING_REGISTER_QUERY (uapi/linux/io_uring/query.h) and the "blind" opcodes ----
 * With fd == -1 the kernel takes no ring: SEND_MSG_RING, QUERY, and the task-wide RESTRICTIONS / BPF_FILTER.
 * QUERY is a chain of struct io_uring_query_hdr { next_entry, query_data, query_op, size, result, resv[3] } (40 bytes); each entry is answered in place:
 * `result` gets the error of that entry, `size` the bytes written, the rest of the guest's buffer (up to its own `size`) is zeroed. */
#define UR_QUERY_OPCODES 0
#define UR_QUERY_ZCRX 1
#define UR_QUERY_SCQ 2
#define UR_QUERY_ZCRX_EVENT 3
#define UR_QUERY_MAX 4                                /* __IO_URING_QUERY_MAX */
#define UR_QHDR 40u
#define UR_QDATA 48u                                  /* sizeof(union io_query_data) */
#define UR_QENTRIES 1000
static long ur_query(u64 arg, u32 nr) {
    u8 dat[UR_QDATA]; long e; int cnt = 0;
    if (nr) return -EINVAL;
    memset(dat, 0, sizeof dat);
    for (u64 uhdr = arg; uhdr; ) {
        u8 h[UR_QHDR];
        if ((e = ur_gin(h, uhdr, sizeof h)) < 0) return e;
        u64 next = *(u64*) h, udata = *(u64*) (h + 8); u32 qop = *(u32*) (h + 16), usize = *(u32*) (h + 20);
        if (usize > UR_PAGE) return -E2BIG;
        u32 hsz = usize < UR_QDATA ? usize : UR_QDATA; long ret = -EINVAL; u32 rsz = 0;
        if (qop >= UR_QUERY_MAX) ret = -EOPNOTSUPP;
        else if (*(s32*) (h + 24) || *(u32*) (h + 28) || *(u32*) (h + 32) || *(u32*) (h + 36) || !hsz) ret = -EINVAL;
        else {
            if ((e = ur_gin(dat, udata, hsz)) < 0) return e;
            switch (qop) {
            case UR_QUERY_OPCODES:                                       /* struct io_uring_query_opcode */
                *(u32*) (dat + 0) = UR_OP_LAST; *(u32*) (dat + 4) = UR_REG_LAST;
                *(u64*) (dat + 8) = UR_FEATURES; *(u64*) (dat + 16) = UR_SETUP_ALL & ~UR_SETUP_UNSUPPORTED;
                *(u64*) (dat + 24) = UR_ENTER_ALL; *(u64*) (dat + 32) = UR_SQE_ALL;
                *(u32*) (dat + 40) = UR_QUERY_MAX; *(u32*) (dat + 44) = 0;
                rsz = 48; ret = 0; break;
            case UR_QUERY_SCQ:                                           /* struct io_uring_query_scq */
                *(u64*) (dat + 0) = UR_RING_CQES; *(u64*) (dat + 8) = 64;
                rsz = 16; ret = 0; break;
            default: ret = -EOPNOTSUPP; break;                           /* ZCRX, ZCRX_EVENT: no receive queue of a network card here */
            }
        }
        u32 osz = usize < rsz ? usize : rsz;
        *(s32*) (h + 24) = (s32) ret; *(u32*) (h + 20) = osz;
        if (usize) {
            u8 *ob = calloc(1, usize); if (!ob) return -ENOMEM;
            memcpy(ob, dat, osz); e = ur_gout(udata, ob, usize); free(ob);
            if (e < 0) return e;
        }
        if ((e = ur_gout(uhdr, h, sizeof h)) < 0) return e;
        uhdr = next;
        if (++cnt >= UR_QENTRIES) return -ERANGE;                        /* a cycle in the chain */
    }
    return 0;
}

/* IORING_REGISTER_SEND_MSG_RING: one IORING_OP_MSG_RING SQE (64 bytes, no SQE flags) sent to the ring in sqe->fd without a ring of one's own.
 * Only IORING_MSG_DATA makes sense (SEND_FD needs a source ring), and the data command takes no src_fd and no CQE_SKIP. */
static long ur_send_msg_ring(u64 arg, u32 nr) {
    u8 s[64]; long e;
    if (!arg || nr != 1) return -EINVAL;
    if ((e = ur_gin(s, arg, sizeof s)) < 0) return e;
    if (s[1] || s[0] != UR_OP_MSG_RING) return -EINVAL;
    if (*(u16*) (s + 40) || *(u16*) (s + 42)) return -EINVAL;           /* buf_index, personality */
    s32 fd = *(s32*) (s + 4); u64 ud = *(u64*) (s + 8); u32 len = *(u32*) (s + 24), fl = *(u32*) (s + 28);
    u32 cmd = (u32) *(u64*) (s + 16), srcfd = (u32) *(u64*) (s + 48), dst = *(u32*) (s + 44);
    if (fl & ~3u) return -EINVAL;
    if (cmd != 0) return -EINVAL;
    struct ur *t = ur_find(fd, 0);
    if (!t) { struct stat st; return (fd >= 0 && hs(HOP_fstat, fd, (long) &st, 0, 0, 0, 0) == 0) ? -EBADFD : -EBADF; }   /* a descriptor, but not a ring */
    if (srcfd || (fl & ~2u)) return -EINVAL;
    if (!(fl & 2u) && dst) return -EINVAL;                              /* a file_index is the CQE flags only with FLAGS_PASS */
    ur_lock(t);
    if ((t->flags & UR_SETUP_R_DISABLED) && !t->enabled) { ur_unlock(t); return -EBADFD; }
    ur_put(t, ud, (s32) len, (fl & 2u) ? dst : 0);
    ur_evsignal(t); ur_unlock(t);
    return 0;
}
static long ur_register_blind(u32 op, u64 arg, u32 nr) {
    if (core_sct.ur.reg_on && !(core_sct.ur.reg[op >> 5] >> (op & 31) & 1)) return -EACCES;
    switch (op) {
    case UR_REG_RESTRICTIONS: return ur_reg_task_restrictions(arg, nr);
    case UR_REG_SEND_MSG_RING: return ur_send_msg_ring(arg, nr);
    case UR_REG_QUERY: return ur_query(arg, nr);
    case UR_REG_BPF_FILTER: return ur_reg_task_bpf(arg, nr);
    }
    return -EINVAL;
}

static long ur_register_op(struct ur *r, u32 op, u64 arg, u32 nr) {
    long e;
    /* a disabled ring is exempt from its own register restrictions, not from inherited ones */
    if (r->res.reg_on && (r->enabled || r->res_inherited) && !(r->res.reg[op >> 5] >> (op & 31) & 1)) return -EACCES;
    switch (op) {
    case UR_REG_BUFFERS: return ur_reg_bufs(r, arg, nr, 0);
    case UR_UNREG_BUFFERS:
        if (arg || nr) return -EINVAL;
        if (!r->bufs) return -ENXIO;
        free(r->bufs); r->bufs = NULL; r->nbufs = 0; return 0;
    case UR_REG_FILES: return ur_reg_files(r, arg, nr, 0);
    case UR_UNREG_FILES:
        if (arg || nr) return -EINVAL;
        if (!r->files) return -ENXIO;
        ur_files_free(r); return 0;
    case UR_REG_FILES_UPDATE: {
        u8 u[16]; if ((e = ur_gin(u, arg, 16)) < 0) return e;
        if (*(u32*) (u + 4)) return -EINVAL;
        return ur_reg_files_update(r, *(u32*) u, *(u64*) (u + 8), nr); }
    case UR_REG_FILES2: case UR_REG_BUFFERS2: {
        u8 u[32]; if (nr != sizeof u) return -EINVAL;
        if ((e = ur_gin(u, arg, sizeof u)) < 0) return e;
        u32 n = *(u32*) u, fl = *(u32*) (u + 4); u64 data = *(u64*) (u + 16);
        if (*(u64*) (u + 8) || (fl & ~UR_RSRC_REGISTER_SPARSE)) return -EINVAL;
        if (!n) return -EINVAL;
        if ((fl & UR_RSRC_REGISTER_SPARSE) ? data != 0 : !data) return -EINVAL;
        return op == UR_REG_FILES2 ? ur_reg_files(r, data, n, fl & 1) : ur_reg_bufs(r, data, n, fl & 1); }
    case UR_REG_FILES_UPDATE2: case UR_REG_BUFFERS_UPDATE: {
        u8 u[32]; if (nr != sizeof u) return -EINVAL;
        if ((e = ur_gin(u, arg, sizeof u)) < 0) return e;
        if (*(u32*) (u + 4) || *(u32*) (u + 28)) return -EINVAL;
        u32 off = *(u32*) u, n = *(u32*) (u + 24); u64 data = *(u64*) (u + 8);
        return op == UR_REG_FILES_UPDATE2 ? ur_reg_files_update(r, off, data, n) : ur_reg_bufs_update(r, off, data, n); }
    case UR_REG_EVENTFD: case UR_REG_EVENTFD_ASYNC: {
        s32 f; if (nr != 1) return -EINVAL;
        if ((e = ur_gin(&f, arg, 4)) < 0) return e;
        if (r->evfd >= 0) return -EBUSY;
        if (f < 0) return -EBADF;
        long h = ur_hide(r, f); if (h < 0) return h;
        r->evfd = (int) h; r->evfd_async = op == UR_REG_EVENTFD_ASYNC; return 0; }
    case UR_UNREG_EVENTFD:
        if (arg || nr) return -EINVAL;
        if (r->evfd < 0) return -ENXIO;
        ur_close_fd(r, r->evfd); r->evfd = -1; return 0;
    case UR_REG_PROBE: return ur_reg_probe(arg, nr);
    case UR_REG_PERSONALITY: {
        if (arg || nr) return -EINVAL;
        for (u32 id = 1; id < 256; id++) if (!(r->pers_bits[id >> 5] >> (id & 31) & 1)) { r->pers_bits[id >> 5] |= 1u << (id & 31); return (long) id; }
        return -ENOMEM; }
    case UR_UNREG_PERSONALITY:
        if (arg) return -EINVAL;
        if (!nr || nr > 255 || !(r->pers_bits[nr >> 5] >> (nr & 31) & 1)) return -EINVAL;
        r->pers_bits[nr >> 5] &= ~(1u << (nr & 31)); return 0;
    case UR_REG_RESTRICTIONS: return ur_reg_restrictions(r, arg, nr);
    case UR_REG_ENABLE_RINGS:
        if (arg) return -EINVAL;
        if (!(r->flags & UR_SETUP_R_DISABLED) || r->enabled) return -EBADFD;
        r->enabled = 1;
        if (r->flags & UR_SETUP_SQPOLL) { r->sq_idle_dl = ur_mono() + r->sq_idle; ur_svc_kick(); }
        return 0;
    case UR_REG_RESIZE_RINGS: return ur_resize(r, arg, nr);
    case UR_REG_BPF_FILTER: return ur_reg_bpf(r, arg, nr);
    case UR_REG_QUERY: return ur_query(arg, nr);
    case UR_REG_ZCRX_IFQ: return (!arg || nr != 1) ? -EINVAL : -EOPNOTSUPP;    /* zero-copy receive needs a hardware receive queue: as a kernel built without it */
    case UR_REG_ZCRX_CTRL: return nr ? -EINVAL : -EOPNOTSUPP;
    case UR_REG_IOWQ_AFF: return (!arg || !nr) ? -EINVAL : 0;           /* workers are short-lived: nothing to pin */
    case UR_UNREG_IOWQ_AFF: return (arg || nr) ? -EINVAL : 0;
    case UR_REG_IOWQ_MAX_WORKERS: {
        u32 w[2]; if (!arg || nr != 2) return -EINVAL;
        if ((e = ur_gin(w, arg, sizeof w)) < 0) return e;
        u32 old[2] = { r->iowq[0], r->iowq[1] };
        if (w[0]) r->iowq[0] = w[0];
        if (w[1]) r->iowq[1] = w[1];
        return ur_gout(arg, old, sizeof old); }
    case UR_REG_RING_FDS: return ur_reg_ringfds(arg, nr, 0);
    case UR_UNREG_RING_FDS: return ur_reg_ringfds(arg, nr, 1);
    case UR_REG_PBUF_RING: return ur_reg_pbuf(r, arg, nr);
    case UR_UNREG_PBUF_RING: return ur_unreg_pbuf(r, arg, nr);
    case UR_REG_PBUF_STATUS: if (nr != 1) return -EINVAL; return ur_pbuf_status(r, arg);
    case UR_REG_NAPI: return ur_napi_register(r, arg, nr);
    case UR_UNREG_NAPI: return ur_napi_unregister(r, arg, nr);
    case UR_REG_SYNC_CANCEL: {
        u8 u[64]; if (nr != 1) return -EINVAL;
        if ((e = ur_gin(u, arg, sizeof u)) < 0) return e;
        u64 ud = *(u64*) u; s32 sfd = *(s32*) (u + 8); u32 cf = *(u32*) (u + 12); u8 opc = u[32];
        for (int i = 33; i < 64; i++) if (u[i]) return -EINVAL;
        if (cf & ~(UR_ASYNC_CANCEL_ALL | UR_ASYNC_CANCEL_FD | UR_ASYNC_CANCEL_ANY | UR_ASYNC_CANCEL_FD_FIXED | UR_ASYNC_CANCEL_USERDATA | UR_ASYNC_CANCEL_OP)) return -EINVAL;
        long cfd = sfd;
        if (cf & UR_ASYNC_CANCEL_FD) {
            if (cf & UR_ASYNC_CANCEL_FD_FIXED) { if (!r->files || (u32) sfd >= r->nfiles || r->files[sfd] < 0) return -EBADF; cfd = r->files[sfd]; }
        }
        long n = ur_cancel_all(r, cf, ud, cfd, opc, NULL);
        if (cf & (UR_ASYNC_CANCEL_ALL | UR_ASYNC_CANCEL_ANY)) return n;
        return (n > 0 || n == -EALREADY) ? 0 : n; }
    case UR_REG_FILE_ALLOC_RANGE: {
        u8 u[16]; if (nr) return -EINVAL;
        if ((e = ur_gin(u, arg, sizeof u)) < 0) return e;
        u32 off = *(u32*) u, len = *(u32*) (u + 4), end = off + len;
        if (end < off) return -EOVERFLOW;
        if (*(u64*) (u + 8) || end > r->nfiles) return -EINVAL;
        r->alloc_lo = off; r->alloc_hi = end; return 0; }
    case UR_REG_CLOCK: {
        u32 c[4]; if (nr) return -EINVAL;
        if ((e = ur_gin(c, arg, sizeof c)) < 0) return e;
        if (c[1] || c[2] || c[3]) return -EINVAL;
        if (c[0] != 1 && c[0] != 7) return -EINVAL;                   /* CLOCK_MONOTONIC, CLOCK_BOOTTIME */
        r->clock = (int) c[0]; return 0; }
    case UR_REG_MEM_REGION: {                                         /* io_register_mem_region + io_create_region */
        u64 reg[4], rd[8]; if (!arg || nr != 1) return -EINVAL;
        if (r->rg_set) return -EBUSY;
        if ((e = ur_gin(reg, arg, sizeof reg)) < 0) return e;
        if ((e = ur_gin(rd, reg[0], sizeof rd)) < 0) return e;
        if (reg[2] || reg[3] || (reg[1] & ~1ULL)) return -EINVAL;
        if ((reg[1] & 1) && (!(r->flags & UR_SETUP_R_DISABLED) || r->enabled)) return -EINVAL;   /* wait arguments only while the ring is disabled */
        u64 uaddr = rd[0], size = rd[1]; u32 rfl = (u32) rd[2], rid = (u32) (rd[2] >> 32);
        if (rd[4] || rd[5] || rd[6] || rd[7]) return -EINVAL;
        if (rfl & ~1u) return -EINVAL;
        if ((rfl & 1) != !!uaddr) return -EFAULT;                      /* user_addr IFF it is a user memory region */
        if (!size || rd[3] || rid) return -EINVAL;                    /* mmap_offset, id */
        if ((size >> 12) > 0x7fffffffULL) return -E2BIG;
        if ((uaddr | size) & (UR_PAGE - 1)) return -EINVAL;
        if (uaddr + size < uaddr) return -EOVERFLOW;
        u8 *mem; int own = 0, mfd = -1;
        if (rfl & 1) {                                                 /* the program's pages: they must be mapped */
            u8 b; if (ur_gin(&b, uaddr, 1) < 0 || ur_gin(&b, uaddr + size - 1, 1) < 0) return -EFAULT;
            mem = (u8*) uaddr;
        } else {
            long m0 = hs(HOP_memfd_create, (long) "io_uring_region", 1 /* MFD_CLOEXEC */, 0, 0, 0, 0);
            if (m0 < 0) return m0;
            if ((e = hs(HOP_ftruncate, m0, (long) size, 0, 0, 0, 0)) < 0) { hs(HOP_close, m0, 0, 0, 0, 0, 0); return e; }
            long mm = hs(HOP_mmap, 0, (long) size, PROT_READ | PROT_WRITE, MAP_SHARED, m0, 0);
            if (mm < 0 && mm > -4096) { hs(HOP_close, m0, 0, 0, 0, 0, 0); return mm; }
            mem = (u8*) mm; mfd = ur_hfd((int) m0); own = 1;
            rd[3] = UR_MAP_OFF_PARAM_REGION;                           /* what the program passes to mmap() */
        }
        if ((e = ur_gout(reg[0], rd, sizeof rd)) < 0) { if (own) { hs(HOP_munmap, (long) mem, (long) size, 0, 0, 0, 0); hs(HOP_close, mfd, 0, 0, 0, 0, 0); } return e; }
        r->rg_mem = mem; r->rg_size = size; r->rg_fd = mfd; r->rg_own = own; r->rg_set = 1; r->rg_wait = (int) (reg[1] & 1);
        return 0; }
    }
    return -EINVAL;                                                   /* CLONE_BUFFERS and SEND_MSG_RING (blind only): not available on a ring here */
}

static long ur_register(u64 fd, u64 opcode, u64 arg, u64 nr) {
    int viareg = !!(opcode & UR_REG_USE_REGISTERED_RING);
    u32 op = (u32) opcode & ~UR_REG_USE_REGISTERED_RING;
    if (opcode >> 32) return -EINVAL;
    if (op >= UR_REG_LAST) return -EINVAL;
    if ((u32) fd == ~0u) return ur_register_blind(op, arg, (u32) nr);       /* fd == -1: no ring (Linux 7.1+) */
    struct ur *r = ur_find((long) (int) fd, viareg);
    if (!r) return -EBADF;
    ur_lock(r);
    long ret = ur_register_op(r, op, arg, (u32) nr);
    ur_unlock(r);
    return ret;
}

#endif /* PEMU_URING_H */
