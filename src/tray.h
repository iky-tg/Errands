// Fork addition: icon in the system tray (panel), using the StatusNotifierItem D-Bus protocol.
// Left click shows the window, right click opens a menu with "Open" and "Quit".
// SPDX-License-Identifier: Zlib

#pragma once

// Publish the tray icon. Call once, after the main window was created.
void errands_tray_init(void);
