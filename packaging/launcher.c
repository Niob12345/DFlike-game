/* HexGuard.exe — нативный лаунчер: запускает встроенный Python-рантайм
 * (runtime\pythonw.exe run_game.py) из каталога, где лежит exe.
 * Пользователю Python не нужен. */
#include <windows.h>

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, PWSTR cmd, int show) {
    wchar_t exe_path[MAX_PATH];
    GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    /* каталог exe */
    wchar_t *slash = wcsrchr(exe_path, L'\\');
    if (slash) *slash = 0;
    SetCurrentDirectoryW(exe_path);

    wchar_t python[MAX_PATH + 32];
    wsprintfW(python, L"%s\\runtime\\pythonw.exe", exe_path);

    DWORD attrs = GetFileAttributesW(python);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(NULL,
            L"Не найден runtime\\pythonw.exe.\n"
            L"Распакуйте архив целиком.",
            L"HexGuard", MB_ICONERROR);
        return 1;
    }

    wchar_t cmdline[MAX_PATH * 2];
    wsprintfW(cmdline, L"\"%s\" run_game.py", python);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));
    if (!CreateProcessW(python, cmdline, NULL, NULL, FALSE, 0, NULL,
                        exe_path, &si, &pi)) {
        MessageBoxW(NULL,
            L"Не удалось запустить игру.",
            L"HexGuard", MB_ICONERROR);
        return 1;
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return 0;
}
