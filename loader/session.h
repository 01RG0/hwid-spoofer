#pragma once
#include <windows.h>

// HKLM\SOFTWARE\HwidSpoofer\SessionActive (REG_DWORD: 1=active, 0=inactive)
bool WriteSessionState(bool active);
bool ReadSessionState();

// HKLM\SOFTWARE\HwidSpoofer\SessionStart (REG_QWORD: FILETIME of session start)
// Returns zero FILETIME if no session start has been recorded.
FILETIME GetSessionStart();
