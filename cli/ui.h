#pragma once
#include <windows.h>

void PrintBanner();
void PrintHeader();
void PrintSeparator();
void PrintOk(const wchar_t* msg);
void PrintFail(const wchar_t* msg);
void PrintWarn(const wchar_t* msg);
void PrintProgress(const wchar_t* msg, int step, int total);
void ClearProgress();
