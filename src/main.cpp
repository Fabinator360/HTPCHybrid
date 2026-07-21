#include "HtpcController.hpp"
#include <iostream>
#include <Windows.h>

int WINAPI wWinMain(
    HINSTANCE instance,
    HINSTANCE previousInstance,
    PWSTR commandLine,
    int showCommand
)
{
    HtpcController controller;
    controller.run();

    return 0;
}