.text
.globl start
start:
#ifdef __x86_64__
xor %rbp,%rbp
mov (%rsp),%edi
lea 8(%rsp),%rsi
lea 8(%rsi,%rdi,8),%rdx
and $-16,%rsp
call _main
mov %eax,%edi
call _exit
#else
xor %ebp,%ebp
mov (%esp),%eax
lea 4(%esp),%ecx
lea 4(%ecx,%eax,4),%edx
and $-16,%esp
sub $4,%esp
push %edx
push %ecx
push %eax
call _main
mov %eax,(%esp)
call _exit
#endif
ud2
