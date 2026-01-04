#pragma once
#include <string>
#include <mutex>
#include <sstream>

enum class LogLevel {
    MAIN_INFO = 0,
    ERROR = 1,
    INFO = 2,
    DEBUG = 3
};

class ThreadSafeIO {
public:
    static void SetLogLevel(LogLevel level);
    static void Print(const std::string& message);
    static void Print_Main_Info(const std::string& message);
    static void PrintError(const std::string& message);
    static void Debug(const std::string& component, const std::string& message);

private:
    static std::mutex& GetMutex();
    static LogLevel& GetLogLevel();
};