#pragma once

// In crash_probe_windows.cpp and crash_probe_posix.cpp: makes a crash end the process without waiting on
// anyone, such as Windows Error Reporting's dialog, so that a crash handler bug fails its test instead.
void disableCrashDialogs();
