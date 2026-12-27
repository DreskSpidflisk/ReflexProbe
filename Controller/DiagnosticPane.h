#pragma once
#include <windows.h>

namespace ReflexProbeController {
bool CreateDiagnosticPane(HWND window);
void ReleaseDiagnosticPaneFont();
bool HandleDiagnosticNotification(LPARAM notification, LRESULT& result);
void RefreshFgInputPane();
void UpdateFgInputDetails();
void UpdateDiagnosticLogCaption();
void ResizeFgInputColumns(int width);
}
