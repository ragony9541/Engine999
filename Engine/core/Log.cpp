#include "Log.h"

#include <iostream>

void e999::Log::Info(const char* message)
{
    std::cout << message << '\n';
}