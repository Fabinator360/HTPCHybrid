#include "Logger.hpp"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>

Logger::Logger(const std::string& filename)
{
    logFile.open(filename, std::ios::app);

    if (!logFile.is_open())
    {
        std::cerr
            << "Logdatei konnte nicht geöffnet werden: "
            << filename
            << '\n';
    }
}

Logger::~Logger()
{
    if (logFile.is_open())
    {
        logFile.close();
    }
}

void Logger::info(const std::string& message)
{
    log(LogLevel::Info, message);
}

void Logger::warning(const std::string& message)
{
    log(LogLevel::Warning, message);
}

void Logger::error(const std::string& message)
{
    log(LogLevel::Error, message);
}

void Logger::log(
    LogLevel level,
    const std::string& message
)
{
    std::lock_guard<std::mutex> lock(logMutex);

    const std::string formattedMessage =
        "[" + getCurrentTime() + "] "
        "[" + levelToString(level) + "] "
        + message;

    std::cout << formattedMessage << '\n';

    if (logFile.is_open())
    {
        logFile << formattedMessage << '\n';
        logFile.flush();
    }
}

std::string Logger::getCurrentTime() const
{
    const auto now = std::chrono::system_clock::now();
    const std::time_t currentTime =
        std::chrono::system_clock::to_time_t(now);

    std::tm localTime{};

#ifdef _WIN32
    localtime_s(&localTime, &currentTime);
#else
    localtime_r(&currentTime, &localTime);
#endif

    std::ostringstream stream;

    stream << std::put_time(
        &localTime,
        "%Y-%m-%d %H:%M:%S"
    );

    return stream.str();
}

std::string Logger::levelToString(LogLevel level) const
{
    switch (level)
    {
        case LogLevel::Info:
            return "INFO";

        case LogLevel::Warning:
            return "WARNING";

        case LogLevel::Error:
            return "ERROR";
    }

    return "UNKNOWN";
}