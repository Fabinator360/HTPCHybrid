#ifndef HTPC_CONTROLLER_HPP
#define HTPC_CONTROLLER_HPP

#include "ProcessManager.hpp"

#include <string>

enum class HtpcState
{
    Gaming,
    Desktop,
    Transitioning
};

class HtpcController
{
public:
    void run();

private:
    bool handleCommand(const std::string& command);

    void switchToGaming();
    void switchToDesktop();

    ProcessManager processManager;
    HtpcState currentState;
    Logger log_{"htpc-controller.log"};
};

#endif