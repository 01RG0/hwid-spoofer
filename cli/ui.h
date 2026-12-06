#pragma once
#include <windows.h>

enum class Color { Default, Red, Green, Yellow, Cyan, White, Gray, Magenta };

void SetColor(Color fg, Color bg = Color::Default);
void ResetColor();
void PrintBanner();
void PrintHeader();
void PrintSeparator();
void PrintStatus(const wchar_t* label, const wchar_t* value, bool ok);
void PrintOk(const wchar_t* msg);
void PrintFail(const wchar_t* msg);
void PrintWarn(const wchar_t* msg);
void PrintInfo(const wchar_t* msg);
void PrintProgress(const wchar_t* label, int current, int total);
void ClearProgress();
