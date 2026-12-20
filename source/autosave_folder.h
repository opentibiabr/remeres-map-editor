//////////////////////////////////////////////////////////////////////
// This file is part of Remere's Map Editor
//////////////////////////////////////////////////////////////////////
// Remere's Map Editor is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Remere's Map Editor is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program. If not, see <http://www.gnu.org/licenses/>.
//////////////////////////////////////////////////////////////////////

#ifndef RME_AUTOSAVE_FOLDER_H
#define RME_AUTOSAVE_FOLDER_H

#include <wx/longlong.h>
#include <wx/string.h>

#include <cstdint>
#include <vector>

// The files of one autosave recovery copy: a folder with the map, its side files and
// recovery.ini. A copy is written to <folder>.tmp and swapped in through <folder>.old.
// Nothing here knows about maps or editors, so scripts/tests/autosave_recovery_test.py
// can build and run these functions on their own.
namespace AutosaveFolder {
	inline const wxString INFO_FILE_NAME = "recovery.ini";
	inline const wxString TEMP_SUFFIX = ".tmp";
	inline const wxString OLD_SUFFIX = ".old";
	// Leftover temporary folders without an info file are removed after this time
	constexpr int64_t STALE_TEMP_SECONDS = 60 * 60;

	// A monster spawn, npc spawn, house or zone file of the copy
	struct SideFile {
		// "Monster", "Npc", "House" or "Zone"
		wxString kind;
		// The name the map gives the file, as stored in its header
		wxString name;
		// The file's name in the copy folder: the base name of name
		wxString copyName;
		// The map could not read the file when it was opened, so a save of the
		// recovered map keeps the file on disk as it is
		bool kept = false;
		// Size of the file in the copy folder
		wxULongLong size = 0;
	};

	struct RecoveryInfo {
		wxString originalPath;
		wxString mapName;
		wxString mapFile;
		wxULongLong mapSize = 0;
		int64_t copyTime = 0;
		long processId = 0;
		// Identifies the editor session that wrote the copy
		wxString session;
		bool hasOriginalStat = false;
		wxULongLong originalSize = 0;
		int64_t originalModified = 0;
		// Every side file the copy holds; a copy without the list is incomplete
		bool hasSideFileList = false;
		std::vector<SideFile> sideFiles;
	};

	// A copy that can be offered after a crash
	struct RecoverableCopy {
		wxString folder;
		RecoveryInfo info;
	};

	wxString joinPath(const wxString &folder, const wxString &name);
	bool getFileSize(const wxString &path, wxULongLong &size);
	void removeFolder(const wxString &folder);

	// The name a side file gets in the copy folder: its base name, so a name from the map
	// header with folders or ".." in it can never write outside the copy. Empty when the
	// name has no usable base name.
	wxString copySideFileName(const wxString &name);

	bool readInfo(const wxString &folder, RecoveryInfo &info);
	bool writeInfo(const wxString &folder, const RecoveryInfo &info);

	// Fills in the sizes of the map and side files now in folder.
	// Fails with an error when one of them is missing.
	bool recordFileSizes(const wxString &folder, RecoveryInfo &info, wxString &error);

	// Checks that the map and every recorded side file are in folder with the recorded sizes
	bool checkCopy(const wxString &folder, const RecoveryInfo &info, wxString &error);

	// Writes the files of folder and the folder itself to disk before it is renamed
	bool syncFolder(const wxString &folder);

	// True if the process that wrote a copy is another editor that is still running
	bool isOtherEditorRunning(long pid);

	// The folder this session writes its copy of a map to. base is used unless it holds a
	// copy from another session: an editor that is still running, or one that stopped and
	// whose copy was not recovered (the recovery window was closed without a choice). That
	// copy is never replaced; this session writes to base-<pid>, or base-<pid>-2 and on.
	wxString chooseCopyFolder(const wxString &base, const wxString &session, long pid);

	// Finishes or rolls back the swaps that a crash interrupted
	void repairInterruptedSwaps(const wxString &root);

	// Repairs interrupted swaps and returns the complete copies under root that no other
	// running editor owns, sorted by folder. Copies that are skipped add a line to warnings.
	std::vector<RecoverableCopy> findRecoverableCopies(const wxString &root, std::vector<wxString> &warnings);
}

#endif
