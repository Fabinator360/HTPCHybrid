#ifndef LOGGER_HPP
#define LOGGER_HPP

#include <fstream>
#include <mutex>
#include <string>

enum class LogLevel
{
    Info,
    Warning,
    Error
};

class Logger
{
public:
    explicit Logger(
        const std::string& filename = "htpc-controller.log"
    );

    ~Logger();

    void info(const std::string& message);
    void warning(const std::string& message);
    void error(const std::string& message);

    void log(
        LogLevel level,
        const std::string& message
    );

private:
    std::ofstream logFile;
    std::mutex logMutex;

    std::string getCurrentTime() const;
    std::string levelToString(LogLevel level) const;
};

#endif