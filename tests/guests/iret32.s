.globl _start
_start:
    movl %esp, %ebp            # esp before the frame
    pushfl
    pushl $0x23                # flat user CS
    pushl $1f
    iret
    movl $11, %ebx; movl $1, %eax; int $0x80      # not reached
1:  cmpl %esp, %ebp            # exactly 3 slots must be popped
    jne bad
    # iretw-free second check: flags come back (set CF via frame)
    movl %esp, %ebp
    pushl $0x203               # eflags with CF
    pushl $0x23
    pushl $2f
    iret
    movl $12, %ebx; movl $1, %eax; int $0x80
2:  jnc bad                    # CF must be set
    cmpl %esp, %ebp
    jne bad
    movl $0, %ebx; movl $1, %eax; int $0x80       # exit(0) = pass
bad: movl $13, %ebx; movl $1, %eax; int $0x80
