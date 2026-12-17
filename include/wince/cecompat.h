/*
 * cecompat.h - Windows CE forms of the Win32 API for the mingw-w64 headers.
 *
 * winbase.h includes this file when _WIN32_WCE is defined. It is written
 * from the Windows CE API documentation. coredll.dll does not export the
 * functions below: on Windows CE they are inline functions that use other
 * exports of coredll.dll or the kernel data page. The build script takes the
 * desktop declarations of these functions out of the mingw-w64 headers.
 *
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#ifndef _WINCE_CECOMPAT_H
#define _WINCE_CECOMPAT_H

#ifdef __cplusplus
extern "C" {
#endif

/* The pseudo handles of the current process and thread. */
#define SYS_HANDLE_BASE  64
#define SH_WIN32         0
#define SH_CURTHREAD     1
#define SH_CURPROC       2

/* The kernel data page, and the system handle table in it. */
#ifdef __arm__
#define PUserKData       ((LPBYTE)0xFFFFC800)
#else
#define PUserKData       ((LPBYTE)0x00005800)
#endif
#define SYSHANDLE_OFFSET 0x004

/* The actions of EventModify. */
#define EVENT_PULSE      1
#define EVENT_RESET      2
#define EVENT_SET        3

WINBASEAPI WINBOOL WINAPI EventModify(HANDLE hEvent, DWORD func);

/* The entry function of a program: Windows CE gives it the command line as a
 * wide string, without the program name. */
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nShowCmd);

/* Returns the pseudo handle of the current process. */
static __inline HANDLE GetCurrentProcess(void)
{
  return (HANDLE)(ULONG_PTR)(SH_CURPROC + SYS_HANDLE_BASE);
}

/* Returns the pseudo handle of the current thread. */
static __inline HANDLE GetCurrentThread(void)
{
  return (HANDLE)(ULONG_PTR)(SH_CURTHREAD + SYS_HANDLE_BASE);
}

/* Returns the identifier of the current process, from the kernel data page. */
static __inline DWORD GetCurrentProcessId(void)
{
  return (DWORD)(((volatile HANDLE *)(PUserKData + SYSHANDLE_OFFSET))[SH_CURPROC]);
}

/* Returns the identifier of the current thread, from the kernel data page. */
static __inline DWORD GetCurrentThreadId(void)
{
  return (DWORD)(((volatile HANDLE *)(PUserKData + SYSHANDLE_OFFSET))[SH_CURTHREAD]);
}

/* Sets an event to the signalled state. */
static __inline WINBOOL SetEvent(HANDLE hEvent)
{
  return EventModify(hEvent, EVENT_SET);
}

/* Sets an event to the non-signalled state. */
static __inline WINBOOL ResetEvent(HANDLE hEvent)
{
  return EventModify(hEvent, EVENT_RESET);
}

/* Sets an event, releases the waiting threads and resets the event. */
static __inline WINBOOL PulseEvent(HANDLE hEvent)
{
  return EventModify(hEvent, EVENT_PULSE);
}

/* Ends the current process. */
static __inline DECLSPEC_NORETURN void ExitProcess(UINT uExitCode)
{
  TerminateProcess(GetCurrentProcess(), uExitCode);
  for (;;)
    Sleep(INFINITE);
}

#ifdef __cplusplus
}
#endif

#endif /* _WINCE_CECOMPAT_H */
