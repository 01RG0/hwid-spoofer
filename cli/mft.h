#pragma once
#include <windows.h>
#include <string>
bool PatchNtfsMetadata(const std::wstring& volumePath, bool dryRun);
bool NormalizeSuspiciousFileTimes(bool dryRun);
