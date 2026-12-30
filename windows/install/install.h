#pragma once
#include <windows.h>

// Locate the MSI installation, preferring the running copy when registered.
BOOL findMsiInstallation(WCHAR target[MAX_PATH], BOOL *current);

// Locate the per-user executable and report whether it is the running copy.
BOOL findInstallation(WCHAR target[MAX_PATH], BOOL *current);

// Ask the installed app to exit, restricting MSI requests to the specified path.
BOOL stopInstalled(const WCHAR *msiTarget);

// Compare the embedded versions and build times of the downloaded and installed copies.
BOOL updateAvailable(const WCHAR *target, WCHAR version[32]);

// Launch the installed copy, optionally replacing the confirmed version first.
int launchInstalled(HANDLE singleton, const WCHAR *target, BOOL trayOnly, const WCHAR *previous);

// Read or change the current user's TiCap sign-in command.
BOOL autoStartEnabled(void);
BOOL setAutoStart(BOOL enabled, const WCHAR *executable);

// Return an error message, or the installed executable in target on success.
const WCHAR *installTiCap(BOOL desktop, BOOL startup, WCHAR target[MAX_PATH]);

// Remove the installed executable and its Windows integration for this account.
BOOL uninstallTiCap(const WCHAR *target);
