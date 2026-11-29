#ifndef MBAACC_PACING_WIN32_API_HPP
#define MBAACC_PACING_WIN32_API_HPP

// The installed VC8 Express has kernel32.lib but no Platform SDK. This narrow
// x86 ABI declaration set lets the prototype build locally without an SDK.
// Normal integration uses the SDK's windows.h. No reconstructed C++ method has
// C linkage; these are only operating-system imports.
#if defined(MBAACC_PACING_WITHOUT_SDK)
typedef void* HANDLE;
typedef void* HMODULE;
typedef int BOOL;
typedef unsigned long DWORD;
typedef unsigned int UINT;
typedef unsigned long ULONG;
typedef unsigned long ACCESS_MASK;
typedef const wchar_t* LPCWSTR;
typedef void* LPSECURITY_ATTRIBUTES;
typedef union {
    __int64 QuadPart;
} LARGE_INTEGER;
typedef void(__stdcall* PTIMERAPCROUTINE)(void*, DWORD, DWORD);
typedef int(__stdcall* FARPROC)();
#define WINAPI __stdcall
#define INFINITE 0xffffffffUL
#define WAIT_OBJECT_0 0
extern "C" {
__declspec(dllimport) BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER*);
__declspec(dllimport) BOOL WINAPI QueryPerformanceFrequency(LARGE_INTEGER*);
__declspec(dllimport) HMODULE WINAPI GetModuleHandleW(LPCWSTR);
__declspec(dllimport) HMODULE WINAPI LoadLibraryW(LPCWSTR);
__declspec(dllimport) BOOL WINAPI FreeLibrary(HMODULE);
__declspec(dllimport) FARPROC WINAPI GetProcAddress(HMODULE, const char*);
__declspec(dllimport) BOOL WINAPI CloseHandle(HANDLE);
__declspec(dllimport) BOOL WINAPI
SetWaitableTimer(HANDLE, const LARGE_INTEGER*, long, PTIMERAPCROUTINE, void*, BOOL);
__declspec(dllimport) DWORD WINAPI WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) void WINAPI Sleep(DWORD);
}
#else
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#endif
