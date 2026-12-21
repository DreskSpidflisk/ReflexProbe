#pragma once
#include <windows.h>

namespace ReflexProbeController {
bool CreateDiagnosticPane(HWND window);
bool HandleDiagnosticNotification(LPARAM notification);
void RefreshFgInputPane();
void ResizeFgInputColumns(int width);
}
