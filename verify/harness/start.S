	.text
	.globl _start
_start:
	xor %ebp,%ebp
	mov (%esp),%eax
	lea 4(%esp),%ecx
	and $-16,%esp
	sub $8,%esp
	push %ecx
	push %eax
	call main
	push %eax
	call rt_exit
