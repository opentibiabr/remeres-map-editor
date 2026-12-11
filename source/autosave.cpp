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

#include "main.h"

#include "autosave.h"

#include "creature_directories.h"
#include "editor.h"
#include "gui.h"
#include "iomap_otbm.h"
#include "map_display.h"
#include "map_tab.h"
#include "settings.h"

#include <wx/evtloop.h>
#include <wx/fileconf.h>
#include <wx/process.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <set>

AutosaveManager g_autosave;

namespace {
	// How often the editor looks for maps that need a copy
	constexpr int CHECK_INTERVAL_MS = 5000;
	// How long the map must be left alone before a copy is written
	constexpr int64_t IDLE_TIME_MS = 8000;
	// Leftover temporary folders without an owner are removed after this time
	constexpr int64_t STALE_TEMP_SECONDS = 60 * 60;

	const wxString INFO_FILE_NAME = "recovery.ini";
	const wxString TEMP_SUFFIX = ".tmp";
	const wxString OLD_SUFFIX = ".old";

	struct RecoveryInfo {
		wxString originalPath;
		wxString mapName;
		wxString mapFile;
		int64_t copyTime = 0;
		long processId = 0;
		bool hasOriginalStat = false;
		wxULongLong originalSize = 0;
		int64_t originalModified = 0;
	};

	int64_t steadyNow() {
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	wxString autosaveRoot() {
		FileName dir(GUI::GetLocalDataDirectory());
		dir.AppendDir("autosave");
		return dir.GetPath(wxPATH_GET_VOLUME | wxPATH_GET_SEPARATOR);
	}

	wxString shortHash(const wxString &text) {
		// FNV-1a, stable between builds and platforms
		uint32_t hash = 2166136261u;
		const wxScopedCharBuffer utf8 = text.utf8_str();
		for (size_t i = 0; i < utf8.length(); ++i) {
			hash ^= static_cast<uint8_t>(utf8.data()[i]);
			hash *= 16777619u;
		}
		return wxString::Format("%08x", hash);
	}

	wxString sanitizeName(const wxString &name) {
		wxString result;
		for (const wxUniChar c : name) {
			if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
				result += c;
			} else {
				result += '_';
			}
			if (result.length() >= 40) {
				break;
			}
		}
		return result.empty() ? wxString("map") : result;
	}

	wxString joinPath(const wxString &folder, const wxString &name) {
		return FileName(folder, name).GetFullPath();
	}

	void removeFolder(const wxString &folder) {
		if (folder.empty() || !wxDirExists(folder)) {
			return;
		}
		wxLogNull nolog;
		if (!wxFileName::Rmdir(folder, wxPATH_RMDIR_RECURSIVE)) {
			spdlog::warn("Autosave: could not delete {}", nstr(folder));
		}
	}

	bool getFileStat(const wxString &path, wxULongLong &size, int64_t &modified) {
		if (path.empty() || !wxFileExists(path)) {
			return false;
		}
		wxLogNull nolog;
		const FileName file(path);
		const wxDateTime time = file.GetModificationTime();
		size = file.GetSize();
		if (size == wxInvalidSize || !time.IsValid()) {
			return false;
		}
		modified = time.GetValue().GetValue() / 1000;
		return true;
	}

	bool readInfo(const wxString &folder, RecoveryInfo &info) {
		const wxString path = joinPath(folder, INFO_FILE_NAME);
		if (!wxFileExists(path)) {
			return false;
		}
		wxLogNull nolog;
		wxFileConfig config(wxEmptyString, wxEmptyString, path, wxEmptyString, wxCONFIG_USE_LOCAL_FILE, wxConvUTF8);
		config.SetPath("/Recovery");
		info.originalPath = config.Read("OriginalPath", wxEmptyString);
		info.mapName = config.Read("MapName", wxEmptyString);
		info.mapFile = config.Read("MapFile", wxEmptyString);

		long long number = 0;
		if (config.Read("CopyTime", wxEmptyString).ToLongLong(&number)) {
			info.copyTime = number;
		}
		if (config.Read("ProcessId", wxEmptyString).ToLongLong(&number)) {
			info.processId = static_cast<long>(number);
		}

		unsigned long long size = 0;
		long long modified = 0;
		if (config.Read("OriginalSize", wxEmptyString).ToULongLong(&size) && config.Read("OriginalModified", wxEmptyString).ToLongLong(&modified)) {
			info.hasOriginalStat = true;
			info.originalSize = size;
			info.originalModified = modified;
		}
		return !info.mapFile.empty();
	}

	bool writeInfo(const wxString &folder, const RecoveryInfo &info) {
		const wxString path = joinPath(folder, INFO_FILE_NAME);
		wxLogNull nolog;
		wxFileConfig config(wxEmptyString, wxEmptyString, path, wxEmptyString, wxCONFIG_USE_LOCAL_FILE, wxConvUTF8);
		config.SetPath("/Recovery");
		bool ok = config.Write("OriginalPath", info.originalPath);
		ok = config.Write("MapName", info.mapName) && ok;
		ok = config.Write("MapFile", info.mapFile) && ok;
		ok = config.Write("CopyTime", wxString::Format("%lld", static_cast<long long>(info.copyTime))) && ok;
		ok = config.Write("ProcessId", wxString::Format("%ld", info.processId)) && ok;
		if (info.hasOriginalStat) {
			ok = config.Write("OriginalSize", info.originalSize.ToString()) && ok;
			ok = config.Write("OriginalModified", wxString::Format("%lld", static_cast<long long>(info.originalModified))) && ok;
		}
		return config.Flush() && ok && wxFileExists(path);
	}

	// True if the process that wrote a copy is another editor that is still running
	bool isOtherEditorRunning(long pid) {
		if (pid <= 0 || pid == static_cast<long>(wxGetProcessId())) {
			return false;
		}
		if (!wxProcess::Exists(static_cast<int>(pid))) {
			return false;
		}
#ifdef __linux__
		// The id can belong to an unrelated program after a restart
		auto readName = [](const std::string &path) {
			std::ifstream file(path);
			std::string name;
			std::getline(file, name);
			return name;
		};
		const std::string own = readName("/proc/self/comm");
		const std::string other = readName("/proc/" + std::to_string(pid) + "/comm");
		if (!own.empty() && !other.empty() && own != other) {
			return false;
		}
#endif
		return true;
	}

	// Finishes or rolls back a swap that was interrupted by a crash
	void repairInterruptedSwaps(const wxString &root) {
		wxArrayString names;
		{
			wxLogNull nolog;
			wxDir dir(root);
			if (!dir.IsOpened()) {
				return;
			}
			wxString name;
			for (bool found = dir.GetFirst(&name, wxEmptyString, wxDIR_DIRS); found; found = dir.GetNext(&name)) {
				names.Add(name);
			}
		}

		// The temporary folder is newer than the old one, so it goes first
		for (const wxString &suffix : { TEMP_SUFFIX, OLD_SUFFIX }) {
			for (const wxString &name : names) {
				if (!name.EndsWith(suffix)) {
					continue;
				}
				const wxString folder = joinPath(root, name);
				const wxString target = joinPath(root, name.Left(name.length() - suffix.length()));

				RecoveryInfo info;
				const bool complete = readInfo(folder, info);
				if (complete && isOtherEditorRunning(info.processId)) {
					continue;
				}
				if (!complete) {
					// A folder that is still being written has no info file yet
					const wxDateTime modified = FileName::DirName(folder).GetModificationTime();
					if (modified.IsValid() && (wxDateTime::Now() - modified).GetSeconds() < STALE_TEMP_SECONDS) {
						continue;
					}
					removeFolder(folder);
					continue;
				}

				if (!wxDirExists(target)) {
					wxLogNull nolog;
					if (wxRename(folder, target) == 0) {
						continue;
					}
				}
				removeFolder(folder);
			}
		}
	}

	enum {
		ID_RECOVERY_RECOVER = wxID_HIGHEST + 1,
		ID_RECOVERY_OPEN_SAVED,
		ID_RECOVERY_DISCARD,
	};

	class RecoveryDialog : public wxDialog {
	public:
		RecoveryDialog(wxWindow* parent, const wxString &message, bool canOpenSaved) :
			wxDialog(parent, wxID_ANY, "Recover unsaved changes", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE) {
			auto* sizer = newd wxBoxSizer(wxVERTICAL);
			auto* text = newd wxStaticText(this, wxID_ANY, message);
			text->Wrap(FromDIP(520));
			sizer->Add(text, 0, wxALL | wxEXPAND, FromDIP(12));

			auto* buttons = newd wxBoxSizer(wxHORIZONTAL);
			auto* recover = newd wxButton(this, ID_RECOVERY_RECOVER, "Recover");
			recover->SetToolTip("Open the recovery copy. Your map file is not changed until you save.");
			auto* openSaved = newd wxButton(this, ID_RECOVERY_OPEN_SAVED, "Open saved map");
			openSaved->SetToolTip("Open the map file as it is on disk and delete the recovery copy.");
			openSaved->Enable(canOpenSaved);
			auto* discard = newd wxButton(this, ID_RECOVERY_DISCARD, "Discard copy");
			discard->SetToolTip("Delete the recovery copy without opening anything.");
			buttons->Add(recover, 0, wxRIGHT, FromDIP(6));
			buttons->Add(openSaved, 0, wxRIGHT, FromDIP(6));
			buttons->Add(discard, 0);
			sizer->Add(buttons, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

			for (const int id : { ID_RECOVERY_RECOVER, ID_RECOVERY_OPEN_SAVED, ID_RECOVERY_DISCARD }) {
				Bind(
					wxEVT_BUTTON, [this, id](wxCommandEvent &) { EndModal(id); }, id
				);
			}

			recover->SetDefault();
			recover->SetFocus();
			SetSizerAndFit(sizer);
			CentreOnScreen();
		}
	};

	class AutosaveTimer : public wxTimer {
	public:
		void Notify() override {
			g_autosave.OnTimer();
		}
	};
}

AutosaveManager::AutosaveManager() = default;

AutosaveManager::~AutosaveManager() = default;

void AutosaveManager::Start() {
	if (!timer) {
		sessionKey = wxString::Format("%lu-%lld", wxGetProcessId(), static_cast<long long>(wxGetUTCTimeMillis().GetValue()));
		timer = std::make_unique<AutosaveTimer>();
	}
	shuttingDown = false;
	timer->Start(CHECK_INTERVAL_MS);
}

void AutosaveManager::Shutdown(bool deleteCopies) {
	shuttingDown = true;
	if (timer) {
		timer->Stop();
	}
	if (!deleteCopies || !g_gui.tabbook) {
		return;
	}
	for (int i = 0; i < g_gui.GetTabCount(); ++i) {
		if (auto* mapTab = dynamic_cast<MapTab*>(g_gui.GetTab(i))) {
			OnEditorClosed(*mapTab->GetEditor());
		}
	}
}

void AutosaveManager::OnMapOpened(Editor &editor) {
	AutosaveState &state = editor.autosave;
	state.hasOriginalStat = getFileStat(wxstr(editor.getMap().getFilename()), state.originalSize, state.originalModified);
}

void AutosaveManager::OnMapSaved(Editor &editor) {
	AutosaveState &state = editor.autosave;
	removeFolder(state.folder);
	state = AutosaveState();
	OnMapOpened(editor);
}

void AutosaveManager::OnEditorClosed(Editor &editor) {
	AutosaveState &state = editor.autosave;
	if (state.saveFailed) {
		spdlog::warn("Autosave: keeping the recovery copy in {} because the map could not be saved", nstr(state.folder));
		return;
	}
	removeFolder(state.folder);
	state.folder.clear();
	state.lastCopyTime = 0;
}

bool AutosaveManager::CanAutosaveNow() const {
	if (shuttingDown || writing || !timer || !g_gui.root || !g_gui.tabbook) {
		return false;
	}
	if (!g_settings.getBoolean(Config::AUTOSAVE_ENABLED)) {
		return false;
	}
	// Saving, loading or another long operation is running
	if (g_gui.IsLoadBarShown() || g_gui.IsAsyncSqliteBootstrapRunning()) {
		return false;
	}
	// A modal dialog runs its own event loop
	if (wxTheApp && wxEventLoopBase::GetActive() != wxTheApp->GetMainLoop()) {
		return false;
	}
	for (const wxWindow* window : wxTopLevelWindows) {
		const auto* dialog = dynamic_cast<const wxDialog*>(window);
		if (dialog && dialog->IsModal()) {
			return false;
		}
	}
	const wxMouseState mouse = wxGetMouseState();
	if (mouse.LeftIsDown() || mouse.MiddleIsDown() || mouse.RightIsDown()) {
		return false;
	}
	return true;
}

bool AutosaveManager::ShouldAutosave(Editor &editor, int64_t now) {
	AutosaveState &state = editor.autosave;
	const Map &map = editor.getMap();

	if (editor.IsLive() || !map.hasChanged()) {
		state.pendingSince = 0;
		return false;
	}
	if (map.getChangeRevision() == state.copiedRevision) {
		return false;
	}

	if (state.pendingSince == 0) {
		state.pendingSince = now;
	}

	const int minutes = std::clamp(g_settings.getInteger(Config::AUTOSAVE_INTERVAL), 1, 60);
	const int64_t since = state.lastCopyTime != 0 ? state.lastCopyTime : state.pendingSince;
	if (now - since < int64_t(minutes) * 60 * 1000) {
		return false;
	}

	// Wait until the user pauses
	if (now - map.getLastChangeTime() < IDLE_TIME_MS) {
		return false;
	}
	for (int i = 0; i < g_gui.GetTabCount(); ++i) {
		auto* mapTab = dynamic_cast<MapTab*>(g_gui.GetTab(i));
		if (mapTab && mapTab->GetCanvas() && mapTab->GetCanvas()->IsInteracting()) {
			return false;
		}
	}
	return true;
}

void AutosaveManager::DropCopiesOfSavedMaps() {
	for (int i = 0; i < g_gui.GetTabCount(); ++i) {
		auto* mapTab = dynamic_cast<MapTab*>(g_gui.GetTab(i));
		if (!mapTab || !mapTab->GetEditor()) {
			continue;
		}

		Editor &editor = *mapTab->GetEditor();
		AutosaveState &state = editor.autosave;
		if (state.folder.empty() || editor.getMap().hasChanged()) {
			continue;
		}

		// Undo went back to the saved state, so the copy would only bring back undone changes
		spdlog::info("Autosave: {} matches its saved file again, deleting the recovery copy", nstr(wxstr(editor.getMap().getName())));
		removeFolder(state.folder);
		state.folder.clear();
		state.lastCopyTime = 0;
		state.pendingSince = 0;
		state.saveFailed = false;
	}
}

void AutosaveManager::OnTimer() {
	if (!shuttingDown && !writing && g_gui.tabbook) {
		DropCopiesOfSavedMaps();
	}

	if (!CanAutosaveNow()) {
		return;
	}

	const int64_t now = steadyNow();
	std::set<Editor*> checked;
	for (int i = 0; i < g_gui.GetTabCount(); ++i) {
		auto* mapTab = dynamic_cast<MapTab*>(g_gui.GetTab(i));
		if (!mapTab || !mapTab->GetEditor() || !checked.insert(mapTab->GetEditor()).second) {
			continue;
		}

		Editor &editor = *mapTab->GetEditor();
		if (!ShouldAutosave(editor, now)) {
			continue;
		}

		const wxString name = wxstr(editor.getMap().getName());
		g_gui.SetStatusText("Autosaving \"" + name + "\"...");
		if (wxStatusBar* statusBar = g_gui.root->GetStatusBar()) {
			statusBar->Update();
		}

		const int64_t started = steadyNow();
		wxString error;
		const bool ok = WriteCopy(editor, error);
		const int64_t elapsed = steadyNow() - started;

		AutosaveState &state = editor.autosave;
		state.lastCopyTime = steadyNow();
		if (ok) {
			state.failureReported = false;
			spdlog::info("Autosave: saved a recovery copy of {} to {} in {} ms", nstr(name), nstr(state.folder), elapsed);
			g_gui.SetStatusText(wxString::Format("Autosaved \"%s\" at %s (%lld ms)", name, wxDateTime::Now().Format("%H:%M"), static_cast<long long>(elapsed)));
		} else {
			if (!state.failureReported) {
				spdlog::error("Autosave: could not save a recovery copy of {}: {}", nstr(name), nstr(error));
				state.failureReported = true;
			}
			g_gui.SetStatusText("Autosave failed for \"" + name + "\": " + error);
		}

		// One copy per check keeps the pauses short when several maps are open
		break;
	}
}

wxString AutosaveManager::ChooseFolder(Editor &editor) const {
	const Map &map = editor.getMap();
	const wxString path = wxstr(map.getFilename());
	const wxString name = FileName(wxstr(map.getName())).GetName();

	wxString key;
	if (path.empty()) {
		key = "unnamed|" + sessionKey + "|" + wxstr(map.getName());
	} else {
		FileName file(path);
		file.Normalize(wxPATH_NORM_DOTS | wxPATH_NORM_ABSOLUTE | wxPATH_NORM_TILDE);
		key = file.GetFullPath();
#ifdef __WINDOWS__
		key.MakeLower();
#endif
	}

	wxString folder = autosaveRoot() + sanitizeName(name) + "-" + shortHash(key);

	// Another running editor already protects the same map
	RecoveryInfo info;
	if (readInfo(folder, info) && isOtherEditorRunning(info.processId)) {
		folder += wxString::Format("-%lu", wxGetProcessId());
	}
	return folder;
}

bool AutosaveManager::WriteCopy(Editor &editor, wxString &error) {
	writing = true;
	struct ResetWriting {
		bool &flag;
		~ResetWriting() {
			flag = false;
		}
	} resetWriting { writing };

	Map &map = editor.getMap();
	AutosaveState &state = editor.autosave;
	const uint64_t revision = map.getChangeRevision();

	if (state.folder.empty()) {
		state.folder = ChooseFolder(editor);
	}

	const wxString folder = state.folder;
	const wxString tempFolder = folder + TEMP_SUFFIX;
	const wxString oldFolder = folder + OLD_SUFFIX;

	wxString mapFile = FileName(wxstr(map.getName())).GetName();
	if (mapFile.empty()) {
		mapFile = "map";
	}
	mapFile += ".otbm";

	{
		wxLogNull nolog;
		removeFolder(tempFolder);
		if (!wxFileName::Mkdir(tempFolder, 0755, wxPATH_MKDIR_FULL)) {
			error = "could not create " + tempFolder;
			return false;
		}
	}

	// The low level saver writes the map and its side files without touching
	// the map file name, the changed flag or the undo history.
	IOMapOTBM saver(map.getVersion());
	if (!saver.saveMap(map, FileName(tempFolder, mapFile))) {
		error = saver.getError().empty() ? wxString("could not write the map") : saver.getError();
		removeFolder(tempFolder);
		return false;
	}
	if (!saver.getWarnings().empty()) {
		error = saver.getWarnings().front();
		removeFolder(tempFolder);
		return false;
	}

	RecoveryInfo info;
	info.originalPath = wxstr(map.getFilename());
	info.mapName = wxstr(map.getName());
	info.mapFile = mapFile;
	info.copyTime = wxDateTime::Now().GetTicks();
	info.processId = static_cast<long>(wxGetProcessId());
	info.hasOriginalStat = state.hasOriginalStat;
	info.originalSize = state.originalSize;
	info.originalModified = state.originalModified;

	// The info file is written last: a folder with it is complete
	if (!writeInfo(tempFolder, info)) {
		error = "could not write " + joinPath(tempFolder, INFO_FILE_NAME);
		removeFolder(tempFolder);
		return false;
	}

	// Keep the previous copy until the new one is in place
	{
		wxLogNull nolog;
		if (wxDirExists(folder)) {
			removeFolder(oldFolder);
			if (wxRename(folder, oldFolder) != 0) {
				error = "could not replace " + folder;
				removeFolder(tempFolder);
				return false;
			}
		}
		if (wxRename(tempFolder, folder) != 0) {
			error = "could not move the copy to " + folder;
			if (wxDirExists(oldFolder)) {
				wxRename(oldFolder, folder);
			}
			return false;
		}
	}
	removeFolder(oldFolder);

	state.copiedRevision = revision;
	return true;
}

std::vector<wxString> AutosaveManager::OfferRecovery() {
	std::vector<wxString> opened;

	const wxString root = autosaveRoot();
	if (!wxDirExists(root)) {
		return opened;
	}

	repairInterruptedSwaps(root);

	wxArrayString folders;
	{
		wxLogNull nolog;
		wxDir dir(root);
		if (!dir.IsOpened()) {
			return opened;
		}
		wxString name;
		for (bool found = dir.GetFirst(&name, wxEmptyString, wxDIR_DIRS); found; found = dir.GetNext(&name)) {
			if (!name.EndsWith(TEMP_SUFFIX) && !name.EndsWith(OLD_SUFFIX)) {
				folders.Add(joinPath(root, name));
			}
		}
	}
	folders.Sort();

	for (const wxString &folder : folders) {
		RecoveryInfo info;
		if (!readInfo(folder, info)) {
			spdlog::warn("Autosave: ignoring {}, it has no readable {}", nstr(folder), nstr(INFO_FILE_NAME));
			continue;
		}
		if (isOtherEditorRunning(info.processId)) {
			continue;
		}

		const wxString copyFile = joinPath(folder, info.mapFile);
		if (!wxFileExists(copyFile)) {
			spdlog::warn("Autosave: ignoring {}, the map copy is missing", nstr(folder));
			continue;
		}

		const wxString mapName = info.mapName.empty() ? info.mapFile : info.mapName;
		const bool hasOriginal = !info.originalPath.empty() && wxFileExists(info.originalPath);

		wxString message;
		message << "The editor did not close normally while \"" << mapName << "\" had unsaved changes.\n\n";
		message << "A recovery copy was saved on " << wxDateTime(static_cast<time_t>(info.copyTime)).Format("%Y-%m-%d at %H:%M") << ".\n";
		if (info.originalPath.empty()) {
			message << "The map had never been saved.\n";
		} else {
			message << "Map file: " << info.originalPath << "\n";
			if (!hasOriginal) {
				message << "\nThe map file no longer exists.\n";
			} else if (info.hasOriginalStat) {
				wxULongLong size = 0;
				int64_t modified = 0;
				if (!getFileStat(info.originalPath, size, modified) || size != info.originalSize || modified != info.originalModified) {
					message << "\nThe map file on disk was changed after the editor opened it, possibly by another program. Recovering and saving will replace those changes.\n";
				}
			}
		}
		if (info.originalPath.empty()) {
			message << "\nRecover: open the copy as a new unsaved map.\n";
		} else {
			message << "\nRecover: open the copy. Your map file is not changed until you save.\n";
			message << "Open saved map: open the map file as it is on disk and delete the copy.\n";
		}
		message << "Discard copy: delete the copy without opening anything.";

		wxWindow* parent = g_gui.root && g_gui.root->IsShown() ? g_gui.root : nullptr;
		RecoveryDialog dialog(parent, message, hasOriginal);
		const int answer = dialog.ShowModal();

		if (answer == ID_RECOVERY_RECOVER) {
			if (!info.originalPath.empty()) {
				adoptCreatureDirectories(findCreatureDirectories(FileName(info.originalPath)));
			}
			if (!g_gui.LoadRecoveredMap(FileName(copyFile), info.originalPath, mapName)) {
				spdlog::error("Autosave: could not open the recovery copy {}, it was kept", nstr(copyFile));
				continue;
			}
			Editor* editor = g_gui.GetCurrentEditor();
			if (editor) {
				AutosaveState &state = editor->autosave;
				state.folder = folder;
				state.copiedRevision = editor->getMap().getChangeRevision();
				state.lastCopyTime = steadyNow();
				state.hasOriginalStat = info.hasOriginalStat;
				state.originalSize = info.originalSize;
				state.originalModified = info.originalModified;
			}
			opened.push_back(info.originalPath);
		} else if (answer == ID_RECOVERY_OPEN_SAVED) {
			if (g_gui.LoadMap(FileName(info.originalPath))) {
				removeFolder(folder);
				opened.push_back(info.originalPath);
			}
		} else if (answer == ID_RECOVERY_DISCARD) {
			removeFolder(folder);
		}
		// Closing the dialog keeps the copy for the next start
	}
	return opened;
}
