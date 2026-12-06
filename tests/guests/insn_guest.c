#include <stdio.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/mman.h>
#include <errno.h>
int main(void){
 unsigned long n=0, c=5; __asm__ volatile("1: inc %0\n loop 1b":"+r"(n),"+c"(c)); printf("loop n=%lu c=%lu\n",n,c);
 unsigned char tab[256]; for(int i=0;i<256;i++)tab[i]=255-i; unsigned long a=10; void*b=tab;
 __asm__ volatile("xlatb":"+a"(a):"b"(b):"memory"); printf("xlat %lu\n",a&0xff);
 unsigned long sp0,sp1,bp; __asm__ volatile("mov %%rsp,%0\n push %%rbp\n enter $32,$0\n mov %%rbp,%1\n mov %%rsp,%2\n leave\n pop %%rbp":"=r"(sp0),"=r"(bp),"=r"(sp1)::"memory");
 printf("enter %ld %ld\n",(long)(sp0-bp),(long)(bp-sp1));
 printf("pkey_alloc %ld %d\n",syscall(330,0,0),errno);
 void*m=mmap(0,4096,3,0x22,-1,0); printf("pkey_mprotect %ld\n",syscall(329,m,4096,1,-1));
 return 0;}
