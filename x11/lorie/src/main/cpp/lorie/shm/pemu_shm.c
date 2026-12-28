/* Open pemu's System V shared memory (src/proot/shm.inc.h) from the X server, so that MIT-SHM works for guests.
 * The guest's segment is a file in <tmp>/.pemu-ipc-<uid>-<pid>/ ; mapping it MAP_SHARED gives the same pages.
 * A shmid is only unique inside one session, so the segment is taken from the session in which the CLIENT'S pid has it attached. */
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "pemu_shm.h"
#include "../../../../../../../src/proot/shm_abi.h"

#define NMAP 256

static pid_t client;
static struct { void *addr; size_t len; } maps[NMAP];

void pemu_shm_set_client(pid_t pid) { client = pid; }

static int find_in(const char *dir, int shmid, struct sysv_seg *out) {
    char path[PATH_MAX];
    struct stat st;
    int found = 0;
    unsigned i = (unsigned) shmid % SV_IPCMNI, seq = (unsigned) shmid / SV_IPCMNI;
    if (i >= SV_NSEG || snprintf(path, sizeof path, "%s/tab", dir) >= (int) sizeof path) return 0;
    int fd = open(path, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return 0;
    if (fstat(fd, &st) == 0 && st.st_uid == getuid() && (size_t) st.st_size >= sizeof(struct sysv_tab_head) && flock(fd, LOCK_EX) == 0) {
        const struct sysv_tab_head *t = mmap(NULL, sizeof *t, PROT_READ, MAP_SHARED, fd, 0);
        if (t != MAP_FAILED) {
            const struct sysv_seg *s = &t->seg[i];
            if (t->magic == SV_MAGIC && s->used && (s->seq & 0xffffu) == seq) {
                for (unsigned a = 0; a < SV_NATT && !found; a++)
                    if (t->att[a].pid == (uint32_t) client && t->att[a].id == (uint32_t) shmid) { *out = *s; found = 1; }
            }
            munmap((void *) t, sizeof *t);
        }
        flock(fd, LOCK_UN);
    }
    close(fd);
    return found;
}

/* the segment and the path of its file */
static int find(int shmid, struct sysv_seg *seg, char *file, size_t n) {
    const char *tmp = getenv("PEMU_TMPDIR");
    char prefix[32], dir[PATH_MAX];
    int found = 0;
    if (client <= 0 || shmid < 0 || !tmp) return 0;
    DIR *d = opendir(tmp);
    if (!d) return 0;
    snprintf(prefix, sizeof prefix, ".pemu-ipc-%u-", (unsigned) getuid());
    for (struct dirent *e; !found && (e = readdir(d));) {
        if (strncmp(e->d_name, prefix, strlen(prefix))) continue;
        if (snprintf(dir, sizeof dir, "%s/%s", tmp, e->d_name) >= (int) sizeof dir) continue;
        if (!find_in(dir, shmid, seg)) continue;
        found = snprintf(file, n, "%s/seg-%u-%u", dir, (unsigned) shmid % SV_IPCMNI, (unsigned) seg->seq) < (int) n;
    }
    closedir(d);
    return found;
}

void *pemu_shm_attach(int shmid, int readonly) {
    struct sysv_seg seg;
    struct stat st;
    char file[PATH_MAX];
    int slot = 0;
    if (!find(shmid, &seg, file, sizeof file)) return (void *) -1;
    while (slot < NMAP && maps[slot].addr) slot++;
    if (slot == NMAP) return (void *) -1;
    int fd = open(file, (readonly ? O_RDONLY : O_RDWR) | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return (void *) -1;
    void *p = MAP_FAILED;
    /* a file shorter than the segment would end in SIGBUS */
    if (fstat(fd, &st) == 0 && seg.size && (uint64_t) st.st_size >= seg.size)
        p = mmap(NULL, seg.size, readonly ? PROT_READ : PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return (void *) -1;
    maps[slot].addr = p;
    maps[slot].len = seg.size;
    return p;
}

int pemu_shm_stat(int shmid, size_t *size, unsigned *mode) {
    struct sysv_seg seg;
    char file[PATH_MAX];
    if (!find(shmid, &seg, file, sizeof file)) return -1;
    *size = seg.size;
    *mode = seg.mode & 0777;
    return 0;
}

int pemu_shm_detach(const void *addr) {
    for (int i = 0; i < NMAP; i++) {
        if (addr && maps[i].addr == addr) {
            munmap(maps[i].addr, maps[i].len);
            maps[i].addr = NULL;
            return 1;
        }
    }
    return 0;
}
