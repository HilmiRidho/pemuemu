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
#include "extfs.inc.h"        /* the image file system and its guest-facing operations (--img): independent of the rest */
#include "tar.inc.h"
#define PV_CRED(u, g) pv_cred(u, g)
#define PV_INGRP(g) pv_ingrp(g)
#include "image_vfs.inc.h"
#include "log.inc.h"
#include "fake_owner.inc.h"
#include "bind.inc.h"
#include "fuse.inc.h"          /* FUSE, kernel side: /dev/fuse, mount("fuse"), lazily filled cache directories (AppImage) */
#include "image_rootfs.inc.h"       /* image rootfs: path walk through the image, session lock, mount points */
#include "link2symlink.inc.h"
#include "path.inc.h"
#include "secure_walk.inc.h"
#include "syscall_helpers.inc.h"
#include "deny.inc.h"
#include "pidfence.inc.h"
#include "seccomp.inc.h"
#include "fake_proc.inc.h"
#include "open.inc.h"
#include "audio.inc.h"         /* --audio IP[:PORT]: OSS /dev/dsp played on a remote sound server */
#include "idtab.inc.h"           /* fake ids of every session process, for SO_PEERCRED / SCM_CREDENTIALS */
#include "socket.inc.h"
#include "shm.inc.h"            /* a private /dev/shm and System V shared memory (shmget / shmat / shmdt / shmctl) that do not depend on the host */
#include "sysv_ipc.inc.h"       /* System V semaphores and message queues in the same session table */
#include "exec.inc.h"
#include "mount.inc.h"
#include "fake_id.inc.h"
#include "kernel_release.inc.h"
#include "exit.inc.h"
#include "setup.inc.h"
#include "cmdline.inc.h"
#include "subcmd.inc.h"
#endif /* PEMU_ROOT_H */
