#include <Windows.h>
#include <shellapi.h>

#include <string>

namespace
{
    constexpr wchar_t PipeName[] =
        L"\\\\.\\pipe\\HTPCHybridController";
}

bool sendCommand(const std::string& command)
{
    if (!WaitNamedPipeW(PipeName, 3000))
    {
        return false;
    }

    HANDLE pipe = CreateFileW(
        PipeName,
        GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr
    );

    if (pipe == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    DWORD bytesWritten = 0;

    const BOOL success = WriteFile(
        pipe,
        command.data(),
        static_cast<DWORD>(command.size()),
        &bytesWritten,
        nullptr
    );

    CloseHandle(pipe);

    return success &&
        bytesWritten == command.size();
}

int WINAPI wWinMain(
    HINSTANCE,
    HINSTANCE,
    PWSTR,
    int
)
{
    int argumentCount = 0;

    LPWSTR* arguments = CommandLineToArgvW(
        GetCommandLineW(),
        &argumentCount
    );

    if (arguments == nullptr)
    {
        return 0;
    }

    if (argumentCount < 2)
    {
        LocalFree(arguments);
        return 0;
    }

    const std::wstring wideCommand = arguments[1];

    LocalFree(arguments);

    const std::string command(
        wideCommand.begin(),
        wideCommand.end()
    );

    // Fehler nicht an Sunshine weitergeben.
    sendCommand(command);

    return 0;
}