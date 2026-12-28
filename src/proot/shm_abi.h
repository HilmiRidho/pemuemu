/* src/proot/shm_abi.h - the part of pemu's System V shared memory table that the pemuemu X server reads too
 * (x11/lorie/src/main/cpp/lorie/shm/pemu_shm.c).  SPDX-License-Identifier: Apache-2.0 */
#ifndef PEMU_SHM_ABI_H
#define PEMU_SHM_ABI_H
#include <stdint.h>
#define SV_NSEG     4096u                               /* SHMMNI */
#define SV_NATT     8192u                               /* attachments of the whole session (all processes) */
#define SV_IPCMNI   32768u                              /* the kernel's SEQ_MULTIPLIER: id = index + seq * IPCMNI */
#define SV_MAGIC    0x50455349u
struct sysv_seg {
    uint32_t used, seq;                                 /* seq: generation of the slot (in the id); bumped when the slot is freed */
    int32_t key; uint32_t mode, uid, gid, cuid, cgid;   /* uid / gid: the owner (IPC_SET), cuid / cgid: the creator */
    uint32_t dest, pad;                                 /* dest: IPC_RMID done, key released */
    uint64_t size; int64_t atime, dtime, ctime; int32_t cpid, lpid;
};
struct sysv_att { uint32_t pid, id; uint64_t addr, len, base; };  /* pid 0 = free slot; base: where shmat put it (a piece left by munmap keeps it, shmdt names it) */
/* the start of struct sysv_tab (shm.inc.h checks that the offsets agree); pid is the HOST pid */
struct sysv_tab_head { uint32_t magic, nused, owner_gone, evt, nsleep, pad0; struct sysv_seg seg[SV_NSEG]; struct sysv_att att[SV_NATT]; };
#endif
