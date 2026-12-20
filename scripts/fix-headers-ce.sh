#!/bin/sh
# Change the mingw-w64 Windows API headers in INCLUDE for Windows CE.
#
#   fix-headers-ce.sh INCLUDE
#
# The changes apply only when _WIN32_WCE is defined, which clang does for the
# *-wince* targets:
#  - WinMain gets the command line as a wide string.
#  - GetCurrentProcess, GetCurrentProcessId, GetCurrentThread,
#    GetCurrentThreadId, ExitProcess, SetEvent, ResetEvent and PulseEvent are
#    not exports of coredll.dll. The desktop declarations are removed and
#    include/wince/cecompat.h gives the Windows CE inline functions.
#  - On x86, WINAPI and the other __stdcall conventions of the API are
#    __cdecl on Windows CE.
#  - YieldProcessor and MemoryBarrier do not use DMB, which ARMv4 and ARMv5
#    do not have.
#  - WIN32_FIND_DATAW has the Windows CE layout.
#  - mbstate_t is the type of picolibc.
set -e
inc=${1:?usage: fix-headers-ce.sh INCLUDE}

# Edits a file. Each change is a pair of arguments: the old text and the new
# text. The script stops if the old text is not in the file.
sub() {
  python3 - "$@" <<'EOF'
import sys
p = sys.argv[1]
s = open(p).read()
args = sys.argv[2:]
for old, new in zip(args[::2], args[1::2]):
    if old not in s:
        sys.exit("%s: %r not found" % (p, old))
    s = s.replace(old, new, 1)
open(p, "w").write(s)
EOF
}

# Wraps a line of a file in #ifndef _WIN32_WCE.
not_ce() {
  sub "$1" "$2" "#ifndef _WIN32_WCE
$2
#endif"
}

not_ce "$inc/processthreadsapi.h" \
  '  WINBASEAPI DECLSPEC_NORETURN VOID WINAPI ExitProcess (UINT uExitCode);'
not_ce "$inc/processthreadsapi.h" '  WINBASEAPI HANDLE WINAPI GetCurrentProcess (VOID);
  WINBASEAPI DWORD WINAPI GetCurrentProcessId (VOID);
  WINBASEAPI HANDLE WINAPI GetCurrentThread (VOID);
  WINBASEAPI DWORD WINAPI GetCurrentThreadId (VOID);'
not_ce "$inc/synchapi.h" '  WINBASEAPI WINBOOL WINAPI SetEvent (HANDLE hEvent);
  WINBASEAPI WINBOOL WINAPI ResetEvent (HANDLE hEvent);'
not_ce "$inc/winbase.h" '  WINBASEAPI WINBOOL WINAPI PulseEvent (HANDLE hEvent);'
# On Windows CE, WinMain gets a wide command line (cecompat.h).
not_ce "$inc/winbase.h" '  int WINAPI WinMain (HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nShowCmd);'

# cecompat.h goes at the end of winbase.h, inside its include guard.
python3 - "$inc/winbase.h" <<'EOF'
import sys
p = sys.argv[1]
s = open(p).read().rstrip("\n")
i = s.rfind("#endif")
if i < 0:
    sys.exit("%s: no #endif" % p)
s = s[:i] + "#ifdef _WIN32_WCE\n#include <wince/cecompat.h>\n#endif\n\n" + s[i:] + "\n"
open(p, "w").write(s)
EOF

# x86: the API is __cdecl. clang defines __stdcall and _stdcall as macros
# for MinGW targets, so _mingw.h defines them again.
sub "$inc/_mingw.h" '#ifndef _INC__MINGW_H
#define _INC__MINGW_H' '#ifndef _INC__MINGW_H
#define _INC__MINGW_H

#if defined(_WIN32_WCE) && defined(__i386__)
/* Windows CE on x86: WINAPI, CALLBACK, APIENTRY and the COM methods are
 * __cdecl. */
#undef __stdcall
#undef _stdcall
#define __stdcall __attribute__((__cdecl__))
#define _stdcall __attribute__((__cdecl__))
#endif'

# ARMv4 and ARMv5 have no DMB or YIELD.
sub "$inc/winnt.h" \
  '#define YieldProcessor() __asm__ __volatile__("dmb ishst\n\tyield":::"memory")
#define MemoryBarrier() __asm__ __volatile__("dmb":::"memory")' \
  '#if defined(_WIN32_WCE) && __ARM_ARCH < 7
#define YieldProcessor() __asm__ __volatile__("":::"memory")
#define MemoryBarrier() __sync_synchronize()
#else
#define YieldProcessor() __asm__ __volatile__("dmb ishst\n\tyield":::"memory")
#define MemoryBarrier() __asm__ __volatile__("dmb":::"memory")
#endif'

# The C library is picolibc. mbstate_t is the type of picolibc, as in the
# win32-picolibc sysroot of win32-sdk. stralign.h calls _wcsicmp and
# wcscpy, which picolibc declares in wchar.h. Without these changes, a
# program that includes windows.h and a C library header does not compile.
sub "$inc/corecrt.h" '#if defined(_UCRT) || defined(__LARGE_MBSTATE_T)
  typedef struct _Mbstatet {
    unsigned long _Wchar;
    unsigned short _Byte, _State;
  } _Mbstatet;
  typedef _Mbstatet mbstate_t;
#else
  typedef int mbstate_t;
#endif' '#include <sys/_types.h>
  typedef __mbstate_t mbstate_t;'
sub "$inc/stralign.h" '#define __STRALIGN_H_' '#define __STRALIGN_H_
#include <wchar.h> /* picolibc: _wcsicmp and wcscpy */'

# WIN32_FIND_DATAW of Windows CE has the object identifier (dwOID) of the
# object store after the size, and no short name. FindFirstFileW and
# FindNextFileW of coredll.dll fill this form.
sub "$inc/minwinbase.h" '    DWORD nFileSizeLow;
    DWORD dwReserved0;
    DWORD dwReserved1;
    WCHAR cFileName[MAX_PATH];
    WCHAR cAlternateFileName[14];' '    DWORD nFileSizeLow;
#ifdef _WIN32_WCE
    DWORD dwOID;
    WCHAR cFileName[MAX_PATH];
#else
    DWORD dwReserved0;
    DWORD dwReserved1;
    WCHAR cFileName[MAX_PATH];
    WCHAR cAlternateFileName[14];
#endif'
