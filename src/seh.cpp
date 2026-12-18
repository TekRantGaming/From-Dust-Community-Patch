// SehGuarded: calls fn(ctx) and catches any structured exception it raises (access violations in
// the game's data, mostly). MSVC has __try; clang targeting MinGW has no SEH for 32-bit x86, so a
// frame is registered on fs:[0] by hand and its handler resumes after the call.
#include "common.h"

#ifdef _MSC_VER
extern "C" DWORD __cdecl SehGuarded(void(__cdecl* fn)(void*), void* ctx) {
    __try {
        fn(ctx);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
}
#else
// Frame on the stack, from fs:[0]: next, handler, saved ebp.
// The handler (cdecl: record, frame, context, dispatcher) ignores unwinds; otherwise it sets the
// context to the resume point with eax = the exception code, esp = the frame, ebp restored, and
// returns ExceptionContinueExecution. Frames registered by the code that raised are dropped with it.
// CONTEXT (x86): Eax b0, Ebp b4, Eip b8, Esp c4.
__asm__(
    ".text\n"
    ".globl _SehGuarded\n"
    ".def _SehGuarded; .scl 2; .type 32; .endef\n"
    "_SehGuarded:\n"
    "    pushl %ebp\n"
    "    movl %esp, %ebp\n"
    "    pushl %ebx\n"
    "    pushl %esi\n"
    "    pushl %edi\n"
    "    pushl %ebp\n"
    "    pushl $_SehHandler\n"
    "    pushl %fs:0\n"
    "    movl %esp, %fs:0\n"
    "    pushl 12(%ebp)\n"
    "    call *8(%ebp)\n"
    "    addl $4, %esp\n"
    "    xorl %eax, %eax\n"
    "_SehResume:\n"
    "    popl %ecx\n"
    "    movl %ecx, %fs:0\n"
    "    addl $8, %esp\n"
    "    popl %edi\n"
    "    popl %esi\n"
    "    popl %ebx\n"
    "    popl %ebp\n"
    "    ret\n"
    ".def _SehHandler; .scl 3; .type 32; .endef\n"
    "_SehHandler:\n"
    "    movl 4(%esp), %eax\n"
    "    testl $6, 4(%eax)\n"
    "    jnz 1f\n"
    "    movl 8(%esp), %edx\n"
    "    movl 12(%esp), %ecx\n"
    "    movl (%eax), %eax\n"
    "    movl %eax, 0xb0(%ecx)\n"
    "    movl %edx, 0xc4(%ecx)\n"
    "    movl 8(%edx), %eax\n"
    "    movl %eax, 0xb4(%ecx)\n"
    "    movl $_SehResume, 0xb8(%ecx)\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    "1:\n"
    "    movl $1, %eax\n"
    "    ret\n"
    ".safeseh _SehHandler\n");
#endif
