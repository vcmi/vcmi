/*
 * WindowsTouchKeyboard.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "WindowsTouchKeyboard.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <filesystem>

namespace WindowsTouchKeyboard
{
static bool openedByApplication = false;

static bool launchFrom(REFKNOWNFOLDERID folderId, bool & executableFound)
{
	wchar_t * commonProgramFiles = nullptr;
	if(FAILED(SHGetKnownFolderPath(folderId, KF_FLAG_DEFAULT, nullptr, &commonProgramFiles)))
		return false;

	std::filesystem::path executable(commonProgramFiles);
	CoTaskMemFree(commonProgramFiles);
	executable /= L"microsoft shared";
	executable /= L"ink";
	executable /= L"TabTip.exe";

	if(GetFileAttributesW(executable.c_str()) == INVALID_FILE_ATTRIBUTES)
		return false;

	executableFound = true;
	return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", executable.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

void show()
{
	if(openedByApplication || GetSystemMetrics(SM_MAXIMUMTOUCHES) == 0)
		return;
	if(const HWND window = FindWindowW(L"IPTip_Main_Window", nullptr); window && IsWindowVisible(window))
		return;

	// A 32-bit process on 64-bit Windows sees the x86 common files directory by default,
	// while the tablet input panel is installed in its native counterpart.
	bool executableFound = false;
	openedByApplication = launchFrom(FOLDERID_ProgramFilesCommonX64, executableFound) || launchFrom(FOLDERID_ProgramFilesCommon, executableFound);
	if(!openedByApplication)
	{
		if(executableFound)
			logGlobal->warn("Failed to start Windows touch keyboard");
		else
			logGlobal->warn("Windows touch keyboard executable TabTip.exe was not found");
	}
}

void hide()
{
	if(!openedByApplication)
		return;

	if(const HWND window = FindWindowW(L"IPTip_Main_Window", nullptr))
		PostMessageW(window, WM_SYSCOMMAND, SC_CLOSE, 0);
	openedByApplication = false;
}
}
