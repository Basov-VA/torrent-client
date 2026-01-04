#include "thread_safe_io.h"
#include <iostream>
#include <mutex>
#include <sstream>

std::mutex& ThreadSafeIO::GetMutex() {
    static std::mutex mutex;
    return mutex;
}

LogLevel& ThreadSafeIO::GetLogLevel() {
    static LogLevel log_level = LogLevel::DEBUG;
    return log_level;
}

void ThreadSafeIO::SetLogLevel(LogLevel level) {
    std::lock_guard<std::mutex> lock(GetMutex());
    GetLogLevel() = level;
}

void ThreadSafeIO::Print(const std::string& message) {
    if (static_cast<int>(GetLogLevel()) >= static_cast<int>(LogLevel::INFO)) {
        std::lock_guard<std::mutex> lock(GetMutex());
        std::cout << "[INFO] " << message << std::endl;
    }
}

void ThreadSafeIO::Print_Main_Info(const std::string& message) {
    if (static_cast<int>(GetLogLevel()) >= static_cast<int>(LogLevel::MAIN_INFO)) {
        std::lock_guard<std::mutex> lock(GetMutex());
        std::cout << "[MAIN INFO] " << message << std::endl;
    }
}

void ThreadSafeIO::PrintError(const std::string& message) {
    if (static_cast<int>(GetLogLevel()) >= static_cast<int>(LogLevel::ERROR)) {
        std::lock_guard<std::mutex> lock(GetMutex());
        std::cout << "[ERROR] " << message << std::endl;
    }
}

void ThreadSafeIO::Debug(const std::string& component, const std::string& message) {
    if (static_cast<int>(GetLogLevel()) >= static_cast<int>(LogLevel::DEBUG)) {
        std::lock_guard<std::mutex> lock(GetMutex());
        std::cout << "[DEBUG][" << component << "] " << message << std::endl;
    }
}