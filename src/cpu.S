.text
.globl kernel_enter
kernel_enter:
 cli
 cld
 leaq kernel_stack_end(%rip),%rsp
 andq $-16,%rsp
 subq $16,%rsp
 movw $23,(%rsp)
 leaq kernel_gdt(%rip),%rax
 movq %rax,2(%rsp)
 lgdt (%rsp)
 addq $16,%rsp
 pushq $8
 leaq 1f(%rip),%rax
 pushq %rax
 lretq
1:
 movw $16,%ax
 movw %ax,%ds
 movw %ax,%es
 movw %ax,%ss
 xorw %ax,%ax
 movw %ax,%fs
 movw %ax,%gs
 subq $32,%rsp
 callq kernel_main
2: cli
 hlt
 jmp 2b
.section .rdata,"dr"
.p2align 3
kernel_gdt:
 .quad 0
 .quad 0x00af9b000000ffff
 .quad 0x00cf93000000ffff
.bss
.p2align 12
.globl kernel_stack
kernel_stack:
 .zero 65536
.globl kernel_stack_end
kernel_stack_end:
