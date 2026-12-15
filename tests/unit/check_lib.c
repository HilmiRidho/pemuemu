/* tests/unit/check_lib.c - src/lib/ (ext2, tar, decompress, SquashFS, downloader) must compile without the Linux layer and without src/proot/.  SPDX-License-Identifier: Apache-2.0
 * build.sh runs: cc -fsyntax-only -Werror=implicit-function-declaration -nostdinc -Ihost/abi/include -I. tests/unit/check_lib.c
 * What they need from the kernel goes through host/host.h (HOP_* operations); what they need from the rootfs layer goes through the PV_* hooks. */
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "host/host.h"
static long hs(long nr, long a, long b, long c, long d, long e, long f) { (void) nr; (void) a; (void) b; (void) c; (void) d; (void) e; (void) f; return -38; }   /* the one thing src/lib/ asks of the layer above: a host operation by HOP_ name (os/linux/host_syscall.inc.h) */
#include "src/lib/extfs.inc.h"
#include "src/lib/tar.inc.h"
#include "src/lib/squashfs.inc.h"
#include "src/lib/fetch.inc.h"
