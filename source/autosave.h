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

#ifndef RME_AUTOSAVE_H
#define RME_AUTOSAVE_H

#include <memory>
#include <string>
#include <utility>
#include <vector>

class Editor;
class Map;
class wxTimer;

namespace AutosaveFolder {
	struct RecoveryInfo;
	struct SideFile;
}

// Autosave bookkeeping kept by every editor
struct AutosaveState {
	// Folder holding this map's recovery copy, empty until the first copy
	wxString folder;
	// Map change revision stored in the latest copy
	uint64_t copiedRevision = 0;
	// Steady clock milliseconds of the latest copy, 0 if none since the last save
	int64_t lastCopyTime = 0;
	// Steady clock milliseconds when unsaved changes were first noticed
	int64_t pendingSince = 0;
	// Size and modification time of the map file when it was last loaded or saved
	bool hasOriginalStat = false;
	wxULongLong originalSize = 0;
	int64_t originalModified = 0;
	// Only the first failure in a row is logged
	bool failureReported = false;
	// The latest normal save failed, so closing the map keeps the copy
	bool saveFailed = false;
};

// Writes periodic recovery copies of maps with unsaved changes and offers
// them again after the editor stopped without closing the map.
//
// A copy lives in <local data directory>/autosave/<map name>-<hash>/ and holds
// the map with its side files under their base names plus recovery.ini, which
// lists every file with its size (see autosave_folder.h).
// It is written next to the folder first and swapped in afterwards, so a crash
// while writing keeps the previous copy.
class AutosaveManager {
public:
	AutosaveManager();
	~AutosaveManager();

	AutosaveManager(const AutosaveManager &) = delete;
	AutosaveManager &operator=(const AutosaveManager &) = delete;

	// Starts the periodic check, call once the main window exists
	void Start();
	// Stops all autosaving. Deletes the copies of the open maps when the user
	// saved or declined to save them.
	void Shutdown(bool deleteCopies);

	// Called after a map file was opened by the editor
	void OnMapOpened(Editor &editor);
	// Called after a successful normal save
	void OnMapSaved(Editor &editor);
	// Called when the last view of a map is closed
	void OnEditorClosed(Editor &editor);

	// Offers the recovery copies left by editors that did not close their maps.
	// Returns the map files (recovered or opened) so the caller can skip them.
	std::vector<wxString> OfferRecovery();

	void OnTimer();

private:
	// Deletes the copies of maps that have no unsaved changes any more, such as after undoing back to the save
	void DropCopiesOfSavedMaps();
	bool CanAutosaveNow() const;
	bool ShouldAutosave(Editor &editor, int64_t now);
	bool WriteCopy(Editor &editor, wxString &error);
	// The map's side file names by kind, in the order recovery.ini lists them
	static std::vector<std::pair<wxString, std::string*>> SideFileNames(Map &map);
	// Lists the side files a copy of the map holds; fails when a name cannot be copied safely
	static bool ListSideFiles(Map &map, const wxString &mapFile, std::vector<AutosaveFolder::SideFile> &files, wxString &error);
	// Gives a recovered map its own side file names back and keeps the files it could not read
	static void RestoreSideFiles(Map &map, const AutosaveFolder::RecoveryInfo &info);
	wxString ChooseFolder(Editor &editor) const;

	std::unique_ptr<wxTimer> timer;
	bool shuttingDown = false;
	bool writing = false;
	wxString sessionKey;
};

extern AutosaveManager g_autosave;

#endif
