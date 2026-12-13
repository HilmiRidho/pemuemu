.globl _start
_start:
    pushfl
    pushl $0x33                # 64-bit code selector: must fault, not run
    pushl $1f
    iret
1:  movl $0, %ebx; movl $1, %eax; int $0x80
