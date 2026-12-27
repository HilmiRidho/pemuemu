/* proot.h - built-in "proot" for pemu.  SPDX-License-Identifier: Apache-2.0
 *
 * proot needs ptrace to catch the guest's syscalls. pemu already *is* the thing that executes
 * every guest syscall, so no ptrace is needed: the path arguments are translated right where
 * the syscall is forwarded to the host. What is provided:
 *
 *   - a guest root file system ("chroot"): every guest path is resolved component by
 *     component inside the rootfs. Symlinks (absolute ones too) and ".." stay inside it.
 *   - bind mounts (-b host[:guest]); /dev /proc /sys are bound by default and are "raw"
 *     (the kernel resolves them itself, so /proc/self/fd/N and friends keep working).
 *   - the guest working directory (chdir/fchdir/getcwd), kept as a guest path.
 *   - #! scripts are expanded here (the host kernel would look the interpreter up on the host).
 *   - /proc/self/exe, cwd and fd links are shown as guest paths.
 *   - fake root (--root-id): uid/gid 0, chown/setuid succeed, files owned by the host user
 *     appear as owned by root.
 *   - AF_UNIX socket paths of bind()/connect() are translated.
 *   - the rootfs is an image (pemu install NAME ... makes NAME.img, pemu login NAME uses it): the guest's "/" is the ext2 file system of one file, driven in
 *     userspace (extfs.inc.h, image_*.inc.h), see image_rootfs.inc.h.
 *   - sub-commands:  pemu login NAME|FILE.img [opts] [cmd...]   pemu install NAME [tarball]   pemu resize NAME SIZE   pemu list   pemu remove NAME
 *
 * Not a security boundary: a guest can still reach the host through raw binds, races on
 * symlinks and syscalls that are not translated (listed in README). Include after hs(). */
#ifndef PEMU_ROOT_H
#define PEMU_ROOT_H
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <sched.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <stdarg.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <sys/xattr.h>
#include "../../host/host.h"      /* host_*(): every call that leaves for the host kernel */

/* The implementation is split by topic; the parts depend on each other in this order. */
#include "state.inc.h"
#include "../lib/extfs.inc.h"        /* the image file system and its guest-facing operations (--img): independent of the rest */
#include "../lib/tar.inc.h"
#define PV_CRED(u, g) pv_cred(u, g)
static long fcap_ximg(const char *name, int op, const void *val, size_t vl);
#define PV_XCAP(name, op, val, vl) fcap_ximg(name, op, val, vl)        /* fake_cap.inc.h */
#define PV_INGRP(g) pv_ingrp(g)
/* inotify on the image: the operations of image_vfs.inc.h report what they change (image_notify.inc.h, which needs the image glue and comes after it) */
static void pn_event(uint32_t mask, uint32_t dir, const char *nm, size_t nl, uint32_t ino, uint32_t cookie);
static void pn_fd_event(uint32_t mask, long fd, uint32_t ino);
static int pn_on(void);
static uint32_t pn_cookie(void);
#define PV_NOTIFY(mask, dir, nm, nl, ino, cookie) pn_event(mask, dir, nm, nl, ino, cookie)
#define PV_NOTIFY_FD(mask, fd, ino) pn_fd_event(mask, fd, ino)
#define PV_NOTIFY_ON() pn_on()
#define PV_COOKIE() pn_cookie()
/* a writable MAP_SHARED of an image file: while the file has a map file, reads come from it and changes of the content go into it (image_wmap.inc.h) */
#define PV_WM_NO (-100000L)
static long wm_read(uint32_t ino, uint64_t off, void *buf, size_t n);
static void wm_wrote(uint32_t ino, uint64_t off, const void *buf, size_t n);
static void wm_resize(uint32_t ino, uint64_t size);
static void wm_stat(uint32_t ino);
#define PV_WM_READ(ino, off, buf, n) wm_read(ino, off, buf, n)
#define PV_WM_WROTE(ino, off, buf, n) wm_wrote(ino, off, buf, n)
#define PV_WM_RESIZE(ino, size) wm_resize(ino, size)
#define PV_WM_STAT(ino) wm_stat(ino)
static long vfs_fifo_open(uint32_t ino, long flags);            /* image_fifo.inc.h */
static void vfs_fifo_drop(uint32_t ino);
#define PV_FIFO_OPEN(ino, flags) vfs_fifo_open(ino, flags)
#define PV_FIFO_DROP(ino) vfs_fifo_drop(ino)
#include "image_vfs.inc.h"
#include "log.inc.h"
#include "fake_owner.inc.h"
#include "bind.inc.h"
#include "fuse.inc.h"         /* FUSE, kernel side: /dev/fuse, mount("fuse"), lazily filled cache directories (AppImage) */
#include "image_fifo.inc.h"   /* a FIFO of the image as a host FIFO (image_vfs.inc.h calls it through PV_FIFO_OPEN) */
#include "image_rootfs.inc.h"       /* image rootfs: path walk through the image, session lock, mount points */
#include "image_notify.inc.h"       /* inotify for the image rootfs: watch table, instances (sockets), events (needs image_vfs and image_rootfs) */
#include "image_wmap.inc.h"         /* writable MAP_SHARED of an image file: a shared map file, written back to the image (needs image_vfs and image_rootfs) */
#include "image_lock.inc.h"        /* flock and fcntl record locks on image files, taken by the host on one lock file per inode (needs image_vfs and image_rootfs) */
#include "link2symlink.inc.h"
#include "path.inc.h"
#include "secure_walk.inc.h"
#include "syscall_helpers.inc.h"
#include "deny.inc.h"
#include "pidfence.inc.h"
#include "seccomp.inc.h"
#include "rtemu.inc.h"         /* virtual real-time scheduling, mlockall, /proc/pressure/memory (rtkit, low-memory-monitor) */
#include "fake_proc.inc.h"
#include "open.inc.h"
#include "audio.inc.h"         /* --audio: dummy ALSA /dev/snd (controlC0, pcmC0D0p) */
#include "idtab.inc.h"           /* fake ids of every session process, for SO_PEERCRED / SCM_CREDENTIALS */
#include "socket.inc.h"
#include "shm.inc.h"            /* a private /dev/shm and System V shared memory (shmget / shmat / shmdt / shmctl) that do not depend on the host */
#include "sysv_ipc.inc.h"       /* System V semaphores and message queues in the same session table */
#include "exec.inc.h"
#include "../lib/squashfs.inc.h"      /* SquashFS 4.0 reader: unpacks a snap into a host directory (needs decompress.inc.h and the image glue) */
#include "loopdev.inc.h"
#include "cgroupfs.inc.h"        /* snapd's kernel side: /dev/loop*, mount squashfs / tmpfs, /proc/filesystems (needs fuse.inc.h, squashfs.inc.h) */
#include "mount.inc.h"
#include "fake_cap.inc.h"          /* virtual capabilities of a fake identity */
#include "fake_id.inc.h"
#include "kernel_release.inc.h"
#include "bios.inc.h"            /* firmware view in /sys: EFI, SMBIOS, DMI (--bios) */
#include "exit.inc.h"
#include "setup.inc.h"
#include "console.inc.h"       /* /dev/console of an init: a pty of its own, relayed to the user's terminal */
#include "cmdline.inc.h"
#include "../lib/fetch.inc.h"          /* pemu's own small curl: DNS, HTTP, HTTPS (TLS 1.3), used by `pemu install` when the system has no curl or wget */
#include "subcmd.inc.h"
#endif /* PEMU_ROOT_H */
