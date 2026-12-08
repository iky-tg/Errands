// Fork addition: icon in the system tray (panel), using the StatusNotifierItem D-Bus protocol.
// Left click shows the window, right click opens a menu with "Open" and "Quit".
// SPDX-License-Identifier: Zlib

#pragma once

#include <glib.h>

// Publish the tray icon. Call once, after the main window was created.
void errands_tray_init(void);

// Start automatically, hidden in the tray, when the user logs in.
// Works with a file in ~/.config/autostart (the Flatpak needs "--filesystem=xdg-config/autostart:create").
gboolean errands_tray_get_autostart(void);
void errands_tray_set_autostart(gboolean enabled);
