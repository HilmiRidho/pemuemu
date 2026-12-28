/* Segments that a pemu guest made with shmget(), seen from the X server. */
#ifndef PEMU_SHM_HOST_H
#define PEMU_SHM_HOST_H
#include <stddef.h>
#include <sys/types.h>

/* Set the host pid of the X client whose request is being served (0: none). */
void pemu_shm_set_client(pid_t pid);
/* Like shmat(); (void *) -1 when the id is not a segment that this client has attached. */
void *pemu_shm_attach(int shmid, int readonly);
/* 0 and *size / *mode filled, or -1. */
int pemu_shm_stat(int shmid, size_t *size, unsigned *mode);
/* 1 when addr was one of ours and is now unmapped, else 0. */
int pemu_shm_detach(const void *addr);

#endif
