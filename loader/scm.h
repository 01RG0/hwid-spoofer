#pragma once
#include <string>

bool LoadDriver(const std::wstring& driverPath);
bool UnloadDriver();
bool IsDriverRunning();
