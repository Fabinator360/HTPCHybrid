#include "HtpcController.hpp"

#include <Windows.h>

#include <algorithm>
#include <cctype>
#include <iostream>
#include <string>

namespace
{
    constexpr wchar_t PipeName[] =
        L"\\\\.\\pipe\\HTPCHybridController";

    std::string normalizeCommand(std::string command)
    {
        // Zeilenumbrüche, Leerzeichen und Nullbytes am Ende entfernen.
        while (!command.empty())
        {
            const unsigned char lastCharacter =
                static_cast<unsigned char>(command.back());

            if (command.back() == '\0' ||
                std::isspace(lastCharacter))
            {
                command.pop_back();
            }
            else
            {
                break;
            }
        }

        // Leerzeichen am Anfang entfernen.
        while (!command.empty())
        {
            const unsigned char firstCharacter =
                static_cast<unsigned char>(command.front());

            if (std::isspace(firstCharacter))
            {
                command.erase(command.begin());
            }
            else
            {
                break;
            }
        }

        // Alles in Kleinbuchstaben umwandeln.
        std::transform(
            command.begin(),
            command.end(),
            command.begin(),
            [](unsigned char character)
            {
                return static_cast<char>(
                    std::tolower(character)
                );
            }
        );

        return command;
    }
}

void HtpcController::run()
{
    switchToGaming();
    HANDLE pipe = CreateNamedPipeW(
        PipeName,

        // Der Controller liest nur aus der Pipe.
        PIPE_ACCESS_INBOUND,

        // Jede WriteFile-Nachricht bleibt eine eigene Nachricht.
        PIPE_TYPE_MESSAGE |
            PIPE_READMODE_MESSAGE |
            PIPE_WAIT,

        // Es wird immer nur ein Trigger gleichzeitig verarbeitet.
        1,

        // Ausgabe- und Eingabepuffer.
        256,
        256,

        // Standard-Timeout.
        0,

        nullptr
    );

    if (pipe == INVALID_HANDLE_VALUE)
    {
        log_.error("CreatedNamedPipeW exited with Error: Error:" + GetLastError());
        return;
    }

    log_.info("HTPC-Controller running.");

    bool running = true;

    while (running)
    {
        
        log_.info("Waiting for triggers ...");

        const BOOL connectResult =
            ConnectNamedPipe(pipe, nullptr);

        if (!connectResult)
        {
            const DWORD error = GetLastError();
            if (error != ERROR_PIPE_CONNECTED)
            {
                log_.error("ConnectNamedPipe exited with Error: Error: " + error);
                break;
            }
        }

        char buffer[256]{};
        DWORD bytesRead = 0;

        const BOOL readResult = ReadFile(
            pipe,
            buffer,
            sizeof(buffer),
            &bytesRead,
            nullptr
        );

        if (readResult && bytesRead > 0)
        {
            std::string command(
                buffer,
                static_cast<std::size_t>(bytesRead)
            );

            command = normalizeCommand(command);

            log_.info("Received Trigger: " + command);

            running = handleCommand(command);
        }
        else
        {
            const DWORD error = GetLastError();

            if (error != ERROR_BROKEN_PIPE)
            {
                log_.error("ReadFile exited with Error. Error: " + error);
            }
        }

        // Verbindung zum kurzlebigen Trigger beenden.
        DisconnectNamedPipe(pipe);
    }

    CloseHandle(pipe);

    log_.info("HTPC-Controller exited");
}

bool HtpcController::handleCommand(
    const std::string& command
)
{
    if (command == "gaming" ||
        command == "rdp_disconnected")
    {
        switchToGaming();
        return true;
    }

    if (command == "desktop" ||
        command == "rdp_connected")
    {
        switchToDesktop();
        return true;
    }

    log_.warning("Unknown Trigger: " + command);

    return true;
}

void HtpcController::switchToGaming()
{
    if (currentState == HtpcState::Gaming)
    {
        log_.warning("State Gaming is already active");

        return;
    }

    if (currentState == HtpcState::Transitioning)
    {
        log_.warning("Already Transitioning between states");

        return;
    }

    currentState = HtpcState::Transitioning;

    log_.info("Switching to State: Gaming");

    processManager.startSteamBigPicture();

    currentState = HtpcState::Gaming;
}

void HtpcController::switchToDesktop()
{
    if (currentState == HtpcState::Desktop)
    {
        log_.warning("Already in State Desktop");

        return;
    }

    if (currentState == HtpcState::Transitioning)
    {
        log_.warning("Already Transitioning between states");

        return;
    }

    currentState = HtpcState::Transitioning;

    log_.info("Switching to State: Desktop");

    processManager.startExplorer();

    currentState = HtpcState::Desktop;
}