#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <iostream>
using StartFn = BOOL (WINAPI*)();
using StopFn = void (WINAPI*)();
int wmain() {
    HMODULE dll = LoadLibraryW(L"ZhorikESP.dll");
    if (!dll) { std::wcerr << L"Cannot load DLL. Error " << GetLastError() << L"\n"; return 1; }
    auto start = reinterpret_cast<StartFn>(GetProcAddress(dll, "StartZhorikESP"));
    auto stop = reinterpret_cast<StopFn>(GetProcAddress(dll, "StopZhorikESP"));
    if (!start || !start()) { std::wcerr << L"ESP startup failed.\n"; FreeLibrary(dll); return 2; }
    std::wcout << L"Zhorik ESP running. Right Shift = menu, END = exit.\n";
    while (!(GetAsyncKeyState(VK_END) & 1)) Sleep(50);
    if (stop) stop();
    FreeLibrary(dll);
    return 0;
}
