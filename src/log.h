#pragma once

bool LogInit();
void LogClose();
void LogLine(const wchar_t* format, ...);
bool LogEnabled();
