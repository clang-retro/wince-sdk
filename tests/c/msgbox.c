/* A Windows CE GUI program: shows a message box with WinMain. */
#include <windows.h>

/* Shows the command line in a message box. */
int WINAPI WinMain(HINSTANCE instance, HINSTANCE prev, LPWSTR cmdline, int show)
{
    (void)instance;
    (void)prev;
    (void)show;
    MessageBoxW(NULL, cmdline[0] ? cmdline : L"no arguments", L"msgbox", MB_OK);
    return 0;
}
