#include "Log.h"

#include <iostream>

void e999::Log::Info(const char* message)
{
    // Flushed per line: a crash must not lose the lines before it (low volume: start-up and state changes).
    std::cout << message << std::endl;
}