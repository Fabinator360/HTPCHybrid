#include "ProcessManager.hpp"

#include <TlHelp32.h>
#include <wchar.h>

#include <string>
#include <vector>

namespace
{
    struct CloseEnumContext
    {
        DWORD targetProcessId;
        bool anyWindowFound;
    };

    BOOL CALLBACK CloseWindowEnumProc(HWND hwnd, LPARAM lParam)
    {
        auto* context = reinterpret_cast<CloseEnumContext*>(lParam);

        DWORD windowProcessId = 0;
        GetWindowThreadProcessId(hwnd, &windowProcessId);

        if (windowProcessId == context->targetProcessId && IsWindowVisible(hwnd))
        {
            context->anyWindowFound = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }

        return TRUE; // weiter iterieren - ein Prozess kann mehrere Fenster haben
    }
}


ProcessManager::~ProcessManager()
{
    std::lock_guard<std::mutex> opLock(operationMutex_);
    cleanupProcessHandles();
}

void ProcessManager::cleanupProcessHandles()
{
    HANDLE handleToClose = nullptr;
    HANDLE waitToUnregister = nullptr;

    {
        std::lock_guard<std::mutex> lock(stateMutex_);

        handleToClose = processHandle_;
        waitToUnregister = waitHandle_;

        processHandle_ = nullptr;
        waitHandle_ = nullptr;
        processId_ = 0;
    }

    // Ab hier bewusst OHNE stateMutex_: UnregisterWaitEx mit INVALID_HANDLE_VALUE
    // blockiert, bis ein evtl. gerade laufender ProcessEndedCallback vollstaendig
    // fertig ist. Das garantiert, dass CloseHandle() weiter unten erst passiert,
    // NACHDEM ein evtl. paralleler Callback seine Arbeit mit dem Handle beendet
    // hat - genau das verhindert das Use-after-close-Problem.
    if (waitToUnregister != nullptr)
    {
        if (!UnregisterWaitEx(waitToUnregister, INVALID_HANDLE_VALUE))
        {
            const DWORD error = GetLastError();

            if (error != ERROR_IO_PENDING)
            {
                log_.warning(
                    "Prozessueberwachung konnte nicht sauber entfernt werden. Fehler: "
                    + std::to_string(error)
                );
            }
        }
    }

    if (handleToClose != nullptr)
    {
        CloseHandle(handleToClose);
    }
}

bool ProcessManager::watchProcess()
{
    HANDLE currentHandle = nullptr;

    {
        std::lock_guard<std::mutex> lock(stateMutex_);

        if (processHandle_ == nullptr)
        {
            log_.error("Kein Prozess zum Ueberwachen vorhanden.");
            return false;
        }

        if (waitHandle_ != nullptr)
        {
            log_.warning("Der Prozess wird bereits ueberwacht.");
            return false;
        }

        currentHandle = processHandle_;
    }

    HANDLE newWaitHandle = nullptr;

    const BOOL success = RegisterWaitForSingleObject(
        &newWaitHandle,
        currentHandle,
        &ProcessManager::ProcessEndedCallback,
        this,
        INFINITE,
        WT_EXECUTEONLYONCE
    );

    if (!success)
    {
        log_.error(
            "RegisterWaitForSingleObject fehlgeschlagen. Fehler: "
            + std::to_string(GetLastError())
        );

        return false;
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        waitHandle_ = newWaitHandle;
    }

    log_.info("Prozessueberwachung wurde gestartet.");
    return true;
}

VOID CALLBACK ProcessManager::ProcessEndedCallback(
    PVOID context,
    BOOLEAN timedOut
)
{
    auto* manager = static_cast<ProcessManager*>(context);

    if (manager == nullptr)
    {
        return;
    }

    if (timedOut)
    {
        manager->log_.warning("Prozessueberwachung hat das Zeitlimit erreicht.");
        return;
    }

    DWORD endedProcessId = 0;
    HANDLE endedProcessHandle = nullptr;

    {
        std::lock_guard<std::mutex> lock(manager->stateMutex_);
        endedProcessHandle = manager->processHandle_;
        endedProcessId = manager->processId_;
    }

    // WICHTIG: Handle hier NICHT schliessen und KEIN UnregisterWaitEx auf die
    // eigene Registrierung aufrufen - letzteres wuerde blockieren, bis dieser
    // Callback fertig ist, also auf sich selbst warten -> Deadlock. Der naechste
    // startProcess()/stopProcess()-Aufruf raeumt ueber cleanupProcessHandles()
    // regulaer auf. isRunning() erkennt den Zustand in der Zwischenzeit trotzdem
    // korrekt, da es den Live-Status per WaitForSingleObject abfragt statt sich
    // auf ein Flag zu verlassen.
    if (endedProcessHandle == nullptr)
    {
        return;
    }

    DWORD exitCode = 0;

    if (!GetExitCodeProcess(endedProcessHandle, &exitCode))
    {
        manager->log_.error(
            "Exit-Code konnte nicht gelesen werden. Fehler: "
            + std::to_string(GetLastError())
        );

        return;
    }

    manager->log_.info(
        "Prozess wurde beendet (extern/selbststaendig). Prozess-ID: "
        + std::to_string(endedProcessId)
        + ", Exit-Code: "
        + std::to_string(exitCode)
    );

    
}

DWORD ProcessManager::findProcessId(
    const std::wstring& processName
) const
{
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);

    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return 0;
    }

    PROCESSENTRY32W processEntry{};
    processEntry.dwSize = sizeof(processEntry);

    DWORD foundProcessId = 0;

    if (Process32FirstW(snapshot, &processEntry))
    {
        do
        {
            // _wcsicmp statt ==, da Windows-Prozessnamen case-insensitiv sind
            // (steam.exe == Steam.exe == STEAM.EXE).
            if (_wcsicmp(processName.c_str(), processEntry.szExeFile) == 0)
            {
                foundProcessId = processEntry.th32ProcessID;
                break;
            }
        }
        while (Process32NextW(snapshot, &processEntry));
    }

    CloseHandle(snapshot);
    return foundProcessId;
}

bool ProcessManager::isRunningInternal() const
{
    std::lock_guard<std::mutex> lock(stateMutex_);

    if (processHandle_ == nullptr)
    {
        return false;
    }

    return WaitForSingleObject(processHandle_, 0) == WAIT_TIMEOUT;
}

bool ProcessManager::isRunning() const
{
    return isRunningInternal();
}

bool ProcessManager::attachToProcess(
    const std::wstring& processName
)
{
    if (isRunningInternal())
    {
        log_.warning("Es wird bereits ein Prozess verwaltet.");
        return false;
    }

    cleanupProcessHandles();

    const DWORD foundProcessId = findProcessId(processName);

    if (foundProcessId == 0)
    {
        log_.error("Prozess wurde nicht gefunden.");
        return false;
    }

    const HANDLE foundProcessHandle = OpenProcess(
        SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE,
        FALSE,
        foundProcessId
    );

    if (foundProcessHandle == nullptr)
    {
        log_.error(
            "Prozess konnte nicht geoeffnet werden. Fehler: "
            + std::to_string(GetLastError())
        );

        return false;
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        processHandle_ = foundProcessHandle;
        processId_ = foundProcessId;
    }

    log_.info("Mit Prozess verbunden. Prozess-ID: " + std::to_string(foundProcessId));

    if (!watchProcess())
    {
        cleanupProcessHandles();
        return false;
    }

    return true;
}

bool ProcessManager::waitForStableProcessAndAttach(
    const std::wstring& processName,
    int maxAttempts,
    DWORD pollIntervalMs
)
{
    DWORD lastSeenPid = 0;
    bool sawSamePidTwice = false;

    for (int attempt = 0; attempt < maxAttempts; ++attempt)
    {
        const DWORD currentPid = findProcessId(processName);

        if (currentPid != 0 && currentPid == lastSeenPid)
        {
            sawSamePidTwice = true;
            break;
        }

        lastSeenPid = currentPid;
        Sleep(pollIntervalMs);
    }

    if (!sawSamePidTwice)
    {
        return false;
    }

    return attachToProcess(processName);
}

bool ProcessManager::requestGracefulClose(
    DWORD targetProcessId,
    DWORD timeoutMs
)
{
    CloseEnumContext context{ targetProcessId, false };
    EnumWindows(&CloseWindowEnumProc, reinterpret_cast<LPARAM>(&context));

    if (!context.anyWindowFound)
    {
        // Kein sichtbares Fenster (z. B. reiner Hintergrundprozess) -> WM_CLOSE
        // ergibt keinen Sinn, Aufrufer soll direkt auf TerminateProcess zurueckfallen.
        return false;
    }

    HANDLE handle = nullptr;

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        handle = processHandle_;
    }

    if (handle == nullptr)
    {
        return false;
    }

    return WaitForSingleObject(handle, timeoutMs) == WAIT_OBJECT_0;
}

bool ProcessManager::startProcess(
    const std::wstring& commandLine
)
{
    std::lock_guard<std::mutex> opLock(operationMutex_);

    if (isRunningInternal())
    {
        log_.warning("Es wird bereits ein Prozess verwaltet.");
        return false;
    }

    cleanupProcessHandles();

    STARTUPINFOW startupInfo{};
    startupInfo.cb = sizeof(startupInfo);

    PROCESS_INFORMATION processInfo{};

    std::vector<wchar_t> commandBuffer(commandLine.begin(), commandLine.end());
    commandBuffer.push_back(L'\0');

    const BOOL success = CreateProcessW(
        nullptr,
        commandBuffer.data(),
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        nullptr,
        &startupInfo,
        &processInfo
    );

    if (!success)
    {
        log_.error(
            "Prozess konnte nicht gestartet werden. Fehler: "
            + std::to_string(GetLastError())
        );

        return false;
    }

    CloseHandle(processInfo.hThread);

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        processHandle_ = processInfo.hProcess;
        processId_ = processInfo.dwProcessId;
    }

    log_.info("Prozess wurde gestartet. Prozess-ID: " + std::to_string(processInfo.dwProcessId));

    if (!watchProcess())
    {
        log_.warning("Prozess laeuft, konnte aber nicht ueberwacht werden.");
    }

    return true;
}

bool ProcessManager::stopProcess()
{
    std::lock_guard<std::mutex> opLock(operationMutex_);

    return stopProcessUnlocked();
}

bool ProcessManager::stopProcessUnlocked()
{
    HANDLE currentProcessHandle = nullptr;
    DWORD currentProcessId = 0;

    {
        std::lock_guard<std::mutex> lock(stateMutex_);

        currentProcessHandle = processHandle_;
        currentProcessId = processId_;
    }

    if (currentProcessHandle == nullptr)
    {
        log_.warning(
            "Es wird derzeit kein Prozess verwaltet."
        );

        return true;
    }

    if (WaitForSingleObject(
            currentProcessHandle,
            0
        ) == WAIT_OBJECT_0)
    {
        log_.info(
            "Prozess war bereits beendet. Prozess-ID: "
            + std::to_string(currentProcessId)
        );

        cleanupProcessHandles();
        return true;
    }

    log_.info(
        "Prozess wird beendet. Prozess-ID: "
        + std::to_string(currentProcessId)
    );

    // Zuerst normales Schließen versuchen.
    if (requestGracefulClose(
            currentProcessId,
            3000
        ))
    {
        log_.info(
            "Prozess wurde sauber beendet. Prozess-ID: "
            + std::to_string(currentProcessId)
        );

        cleanupProcessHandles();
        return true;
    }

    log_.warning(
        "Prozess reagiert nicht auf WM_CLOSE. "
        "Beendigung wird erzwungen. Prozess-ID: "
        + std::to_string(currentProcessId)
    );

    if (!TerminateProcess(
            currentProcessHandle,
            0
        ))
    {
        const DWORD error = GetLastError();

        // Eventuell hat er sich zwischenzeitlich beendet.
        if (WaitForSingleObject(
                currentProcessHandle,
                0
            ) == WAIT_OBJECT_0)
        {
            cleanupProcessHandles();
            return true;
        }

        log_.error(
            "Prozess konnte nicht beendet werden. Fehler: "
            + std::to_string(error)
        );

        return false;
    }

    const DWORD waitResult = WaitForSingleObject(
        currentProcessHandle,
        5000
    );

    if (waitResult != WAIT_OBJECT_0)
    {
        log_.error(
            "Timeout beim Warten auf das Prozessende. Ergebnis: "
            + std::to_string(waitResult)
        );

        return false;
    }

    log_.info(
        "Prozess wurde beendet. Prozess-ID: "
        + std::to_string(currentProcessId)
    );

    cleanupProcessHandles();
    return true;
}

bool ProcessManager::startSteamBigPicture()
{
    std::lock_guard<std::mutex> opLock(operationMutex_);

    if (isRunningInternal())
    {
        if (!stopProcessUnlocked())
        {
            log_.error(
                "Der aktuelle Prozess konnte nicht beendet werden. "
                "Steam wird nicht gestartet."
            );

            return false;
        }
    }
    else
    {
        // Eventuell existieren noch Handles eines bereits
        // beendeten Prozesses.
        cleanupProcessHandles();
    }

    STARTUPINFOW startupInfo{};
    startupInfo.cb = sizeof(startupInfo);

    PROCESS_INFORMATION processInfo{};

    wchar_t commandLine[] =
        L"\"C:\\Program Files (x86)\\Steam\\steam.exe\" -bigpicture";

    const BOOL success = CreateProcessW(
        nullptr,
        commandLine,
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        nullptr,
        &startupInfo,
        &processInfo
    );

    if (!success)
    {
        log_.error(
            "Steam konnte nicht gestartet werden. Fehler: "
            + std::to_string(GetLastError())
        );

        return false;
    }

    CloseHandle(processInfo.hThread);
    CloseHandle(processInfo.hProcess);

    log_.info(
        "Steam-Big-Picture-Startbefehl wurde ausgeführt."
    );

    if (!waitForStableProcessAndAttach(
            L"steam.exe",
            40,
            250
        ))
    {
        log_.error(
            "Steam wurde nach dem Start nicht gefunden."
        );

        return false;
    }

    return true;
}

bool ProcessManager::startExplorer()
{
    std::lock_guard<std::mutex> opLock(operationMutex_);

    if (isRunningInternal())
    {
        if (!stopProcessUnlocked())
        {
            log_.error(
                "Der aktuelle Prozess konnte nicht beendet werden. "
                "Explorer wird nicht gestartet."
            );

            return false;
        }
    }
    else
    {
        cleanupProcessHandles();
    }

    STARTUPINFOW startupInfo{};
    startupInfo.cb = sizeof(startupInfo);

    PROCESS_INFORMATION processInfo{};

    wchar_t commandLine[] = L"explorer.exe";

    const BOOL success = CreateProcessW(
        nullptr,
        commandLine,
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        nullptr,
        &startupInfo,
        &processInfo
    );

    if (!success)
    {
        log_.error(
            "Explorer konnte nicht gestartet werden. Fehler: "
            + std::to_string(GetLastError())
        );

        return false;
    }

    CloseHandle(processInfo.hThread);

    {
        std::lock_guard<std::mutex> lock(stateMutex_);

        processHandle_ = processInfo.hProcess;
        processId_ = processInfo.dwProcessId;
    }

    log_.info(
        "Explorer wurde gestartet. Prozess-ID: "
        + std::to_string(processInfo.dwProcessId)
    );

    if (!watchProcess())
    {
        log_.warning(
            "Explorer läuft, konnte aber nicht überwacht werden."
        );
    }

    return true;
}