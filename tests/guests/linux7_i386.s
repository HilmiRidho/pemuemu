# linux7_i386.s - the i386 numbers of mseal and *xattrat (as --32; ld -m elf_i386).  Exit status 0, else the number of the failed step.
    .text
    .globl _start
    .macro sys nr, a=$0, b=$0, c=$0, d=$0, e=$0, f=$0
    movl \b, %ecx
    movl \c, %edx
    movl \d, %esi
    movl \e, %edi
    movl \f, %ebp
    movl \a, %ebx
    movl \nr, %eax
    int $0x80
    .endm
    .macro expect val, step
    cmpl $\val, %eax
    movl $\step, %ebx
    jne fail
    .endm
_start:
    sys $192, $0, $8192, $3, $0x22, $-1          # mmap2
    movl %eax, page
    sys $462, page, $4096                         # mseal
    cmpl $-38, %eax                               # ENOSYS: the host has no mseal (old kernel, container seccomp): skip the sealing steps
    je xattr
    expect 0, 1
    sys $125, page, $4096, $1                     # mprotect
    expect -1, 2
    sys $91, page, $4096                          # munmap
    expect -1, 3
xattr:
    sys $5, $path, $0101, $0644                   # open O_CREAT|O_WRONLY
    sys $463, $-100, $path, $0, $name, $args, $16 # setxattrat
    expect 0, 4
    movl $buf, args
    movl $8, args+8
    sys $464, $-100, $path, $0, $name, $args, $16 # getxattrat
    expect 2, 5
    sys $465, $-100, $path, $0, $buf, $64         # listxattrat
    expect 7, 6
    sys $466, $-100, $path, $0, $name             # removexattrat
    expect 0, 7
    sys $454, $buf, $0xffffffff, $1, $0x82       # futex_wake (u32, private): nobody waits
    expect 0, 8
    sys $455, $buf, $5, $0xffffffff, $0x82        # futex_wait: the word is not 5
    expect -11, 9
    sys $451, $999, $buf, $buf, $0                # cachestat of a descriptor that does not exist
    expect -9, 10
    # the upper half of tv_nsec is padding for a 32-bit caller (get_timespec64): a past timeout is ETIMEDOUT, not EINVAL
    sys $455, $word, $0, $0xffffffff, $0x82, $padts, $1   # futex_wait
    expect -110, 11
    sys $449, $wv, $1, $0, $padts, $1             # futex_waitv
    expect -110, 12
    sys $422, $word, $0x89, $0, $padts, $0, $0xffffffff   # futex_time64, WAIT_BITSET
    expect -110, 13
    xorl %ebx, %ebx
fail:
    movl $1, %eax
    int $0x80
    .data
path:  .asciz "x32"
name:  .asciz "user.a"
value: .ascii "v1"
    .align 8
args:  .long value, 0, 2, 0
    .align 8
padts: .long 0, 0, 0, 0xdeadbeef
wv:    .long 0, 0, word, 0, 0x82, 0
word:  .long 0
    .bss
page:  .long 0
buf:   .skip 64
