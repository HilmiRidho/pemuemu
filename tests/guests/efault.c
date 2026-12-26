#define _GNU_SOURCE
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <sys/mman.h>
/* bad guest pointers must give EFAULT (not kill the program), good ones must still work; output is compared with the native run (tests/integration/efault.sh) */
#define T(nm,...) do{errno=0; long r=syscall(__VA_ARGS__); printf("%s %s\n",nm,r<0?strerror(errno):"ok");}while(0)
int main(){
  char *ro=mmap(0,4096,PROT_READ,MAP_PRIVATE|MAP_ANONYMOUS,-1,0); void*bad=(void*)0x1234000;
  T("stat-bad",SYS_stat,"/etc",bad); T("stat-ro",SYS_stat,"/etc",ro); T("fstat-bad",SYS_fstat,1,bad);
  T("statx-ro",SYS_statx,AT_FDCWD,"/etc",0,0x7ff,ro); T("readlink-ro",SYS_readlink,"/proc/self/cwd",ro,100);
  T("clock-ro",SYS_clock_gettime,0,ro); T("time-ro",SYS_time,ro); T("uname-ro",SYS_uname,ro);
  T("open-ro-path",SYS_openat,AT_FDCWD,ro,0);
  char *heap=malloc(1<<20); T("clock-heap",SYS_clock_gettime,0,heap+5000); T("stat-heap",SYS_stat,"/etc",heap+4000);
  char *two=mmap(0,8192,3,MAP_PRIVATE|MAP_ANONYMOUS,-1,0); munmap(two+4096,4096); memcpy(two+4091,"/etc",5);
  T("path-at-page-end",SYS_access,two+4091,0); two[4095]='x'; T("path-unterminated",SYS_access,two+4091,0);
  T("stat-straddle",SYS_stat,"/etc",two+4000);
  char *av[]={(char*)bad,0};
  T("fstat-null",SYS_fstat,1,0); T("uname-null",SYS_uname,0); T("execve-null",SYS_execve,0,0,0);
  T("execve-argv",SYS_execve,"/bin/true",bad,0); T("execve-arg",SYS_execve,"/bin/true",av,0);
  T("open-low",SYS_openat,AT_FDCWD,1,0); T("mkdir-bad",SYS_mkdir,bad,0700); T("sigaction-bad",SYS_rt_sigaction,10,bad,0,8);
}
