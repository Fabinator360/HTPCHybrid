#ifndef PROCESS_MANAGER_HPP
#define PROCESS_MANAGER_HPP

#include "Logger.hpp"

#include <Windows.h>
#include <mutex>
#include <string>

using Callback = void (*)();

class ProcessManager
{
private:
    // Schuetzt NUR den schnellen Zugriff auf die Handle-Member (processHandle_,
    // waitHandle_, processId_). Wird AUCH vom RegisterWaitForSingleObject-Callback
    // verwendet, der auf einem Threadpool-Thread laeuft - deshalb duerfen unter
    // diesem Lock NIEMALS blockierende WinAPI-Aufrufe stehen.
    mutable std::mutex stateMutex_;

    // Serialisiert alle zustandsaendernden Operationen (start/stop/attach). Ohne
    // diesen Lock koennten z. B. ein startProcess() aus einem Thread und ein
    // stopProcess() aus einem anderen Thread gleichzeitig auf denselben Handles
    // arbeiten -> Handle wird geschlossen, waehrend ein anderer Thread noch damit
    // arbeitet (klassische Use-after-close-Race). Wird auch fuer laengere
    // Operationen gehalten (z. B. Steam-Start-Polling); das ist hier unkritisch,
    // da Moduswechsel selten sind und nicht performancekritisch.
    mutable std::mutex operationMutex_;

    HANDLE processHandle_ = nullptr;
    HANDLE waitHandle_ = nullptr;
    DWORD processId_ = 0;

    Logger log_{"htpc-controller.log"};

    static VOID CALLBACK ProcessEndedCallback(
        PVOID context,
        BOOLEAN timedOut
    );

    // Interne Statusabfrage ohne Annahmen ueber gehaltene Locks des Aufrufers.
    bool isRunningInternal() const;

    // Entfernt die Prozessueberwachung und schliesst das Handle (falls vorhanden).
    // Zwei-Phasen-Vorgehen: Handles werden kurz unter stateMutex_ "ausgetauscht"
    // (auf nullptr gesetzt), das eigentliche Aufraeumen (UnregisterWaitEx,
    // CloseHandle) passiert danach OHNE gehaltenen Lock. Das ist notwendig, weil
    // UnregisterWaitEx(..., INVALID_HANDLE_VALUE) blockiert, bis ein evtl. gerade
    // laufender Callback fertig ist - wuerde man das unter stateMutex_ aufrufen,
    // waere ein Deadlock moeglich (Callback braucht stateMutex_, um sich selbst zu
    // beenden).
    void cleanupProcessHandles();

    // Registriert die Ueberwachung fuer processHandle_.
    bool watchProcess();

    // Reine Snapshot-Abfrage, benoetigt keinen Lock. Vergleich case-insensitive,
    // da Windows-Prozessnamen nicht case-sensitive sind.
    DWORD findProcessId(const std::wstring& processName) const;

    // Uebernimmt einen bereits laufenden, extern gestarteten Prozess in die
    // Ueberwachung. Erwartet: operationMutex_ ist bereits vom Aufrufer gehalten.
    bool attachToProcess(const std::wstring& processName);

    // Wartet nach dem Start eines Prozesses, bis dessen Name im Snapshot auftaucht
    // UND ueber zwei aufeinanderfolgende Polls dieselbe PID behaelt, bevor
    // angehaengt wird. Wichtig bei Steam: der Bootstrapper-Prozess beendet sich
    // selbst und startet den echten Client neu - ohne diese Stabilisierung koennte
    // man an den falschen (kurzlebigen) Prozess andocken.
    // Erwartet: operationMutex_ ist bereits vom Aufrufer gehalten.
    bool waitForStableProcessAndAttach(
        const std::wstring& processName,
        int maxAttempts,
        DWORD pollIntervalMs
    );

    // Versucht, alle sichtbaren Top-Level-Fenster des Zielprozesses per WM_CLOSE
    // zu schliessen und wartet bis timeoutMs auf das Prozessende. Gibt false
    // zurueck, wenn kein Fenster gefunden wurde oder der Timeout ablief (dann
    // sollte der Aufrufer auf TerminateProcess zurueckfallen).
    bool requestGracefulClose(DWORD targetProcessId, DWORD timeoutMs);

public:
    ProcessManager() = default;

    ProcessManager(const ProcessManager&) = delete;
    ProcessManager& operator=(const ProcessManager&) = delete;

    ~ProcessManager();

    // Startet einen Prozess per Kommandozeile und uebernimmt ihne sofort in die
    // Ueberwachung (z. B. fuer explorer.exe, das kein Bootstrapper-Problem hat).
    bool startProcess(const std::wstring& commandLine);

    // Beendet den aktuell ueberwachten Prozess: erst per WM_CLOSE (sauber), erst
    // wenn das scheitert TerminateProcess als Fallback. Raeumt den Zustand in
    // jedem Fall konsistent auf - bei einem echten Fehlschlag bleibt der Prozess
    // bewusst als "verwaltet" markiert, statt stillschweigend den Zustand zu
    // verlieren.
    bool stopProcess();

    bool isRunning() const;

    // Startet Steam im Big-Picture-Modus und wartet auf den stabilen Client-Prozess.
    bool startSteamBigPicture();

    // Startet den Windows Explorer und uebernimmt ihn in die Ueberwachung, damit
    // er beim naechsten Moduswechsel wieder sauber beendet werden kann.
    bool startExplorer();

    bool stopProcessUnlocked();

};

#endif