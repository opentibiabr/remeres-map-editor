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
#include "autosave_folder.h"

#include "creature_directories.h"
#include "editor.h"
#include "gui.h"
#include "iomap_otbm.h"
#include "map_display.h"
#include "map_tab.h"
#include "settings.h"

#include <wx/evtloop.h>

#include <algorithm>
#include <chrono>
#include <set>

AutosaveManager g_autosave;

namespace {
	// How often the editor looks for maps that need a copy
	constexpr int CHECK_INTERVAL_MS = 5000;
	// How long the map must be left alone before a copy is written
	constexpr int64_t IDLE_TIME_MS = 8000;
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

	void removeFolder(const wxString &folder) {
		AutosaveFolder::removeFolder(folder);
		if (wxDirExists(folder)) {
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

	// These ids are only used as plain ints (buttons, EndModal)
	constexpr int ID_RECOVERY_RECOVER = wxID_HIGHEST + 1;
	constexpr int ID_RECOVERY_OPEN_SAVED = ID_RECOVERY_RECOVER + 1;
	constexpr int ID_RECOVERY_DISCARD = ID_RECOVERY_OPEN_SAVED + 1;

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

	const wxString base = autosaveRoot() + sanitizeName(name) + "-" + shortHash(key);
	const wxString folder = AutosaveFolder::chooseCopyFolder(base, sessionKey, static_cast<long>(wxGetProcessId()));
	if (folder != base) {
		spdlog::info("Autosave: {} holds a copy from another editor, writing this session's copy to {}", nstr(base), nstr(folder));
	}
	return folder;
}

std::vector<std::pair<wxString, std::string*>> AutosaveManager::SideFileNames(Map &map) {
	return {
		{ "Monster", &map.spawnmonsterfile },
		{ "Npc", &map.spawnnpcfile },
		{ "House", &map.housefile },
		{ "Zone", &map.zonefile },
	};
}

bool AutosaveManager::ListSideFiles(Map &map, const wxString &mapFile, std::vector<AutosaveFolder::SideFile> &files, wxString &error) {
	// A side file the map could not read when it was opened is written empty to the copy,
	// so the recovered map must keep the real file as it is when it is saved
	wxString mapFolder;
	if (!map.getFilename().empty()) {
		mapFolder = FileName(wxstr(map.getFilename())).GetPath(wxPATH_GET_VOLUME | wxPATH_GET_SEPARATOR);
	}

	std::vector<wxString> used = { mapFile.Lower(), AutosaveFolder::INFO_FILE_NAME.Lower() };
	for (const auto &[kind, name] : SideFileNames(map)) {
		AutosaveFolder::SideFile file;
		file.kind = kind;
		file.name = wxstr(*name);
		file.copyName = AutosaveFolder::copySideFileName(file.name);
		if (file.copyName.empty()) {
			error = wxString::Format("the %s file name \"%s\" has no file name to copy", kind.Lower(), file.name);
			return false;
		}
		if (std::ranges::find(used, file.copyName.Lower()) != used.end()) {
			error = wxString::Format("the %s file name \"%s\" is used twice in the copy", kind.Lower(), file.copyName);
			return false;
		}
		used.push_back(file.copyName.Lower());

		if (!mapFolder.empty()) {
			const FileName original(mapFolder + file.name);
			file.kept = std::ranges::any_of(map.unloadedFiles, [&original](const FileName &unloaded) { return unloaded.SameAs(original); });
		}
		files.push_back(file);
	}
	return true;
}

void AutosaveManager::RestoreSideFiles(Map &map, const AutosaveFolder::RecoveryInfo &info) {
	wxString mapFolder;
	if (!info.originalPath.empty()) {
		mapFolder = FileName(info.originalPath).GetPath(wxPATH_GET_VOLUME | wxPATH_GET_SEPARATOR);
	}
	for (const auto &[kind, name] : SideFileNames(map)) {
		const auto file = std::ranges::find(info.sideFiles, kind, &AutosaveFolder::SideFile::kind);
		if (file == info.sideFiles.end()) {
			continue;
		}
		// The copy names its side files by their base names only
		*name = nstr(file->name);
		if (file->kept && !mapFolder.empty()) {
			map.unloadedFiles.emplace_back(mapFolder + file->name);
		}
	}
}

bool AutosaveManager::WriteCopy(Editor &editor, wxString &error) {
	writing = true;
	struct ResetWriting {
		explicit ResetWriting(bool &target) :
			flag(target) { }
		ResetWriting(const ResetWriting &) = delete;
		ResetWriting &operator=(const ResetWriting &) = delete;
		~ResetWriting() {
			flag = false;
		}
		bool &flag;
	};
	const ResetWriting resetWriting(writing);

	Map &map = editor.getMap();
	AutosaveState &state = editor.autosave;
	const uint64_t revision = map.getChangeRevision();

	if (state.folder.empty()) {
		state.folder = ChooseFolder(editor);
	}

	const wxString folder = state.folder;
	const wxString tempFolder = folder + AutosaveFolder::TEMP_SUFFIX;
	const wxString oldFolder = folder + AutosaveFolder::OLD_SUFFIX;

	wxString mapFile = FileName(wxstr(map.getName())).GetName();
	if (mapFile.empty()) {
		mapFile = "map";
	}
	mapFile += ".otbm";

	AutosaveFolder::RecoveryInfo info;
	info.mapFile = mapFile;
	if (!ListSideFiles(map, mapFile, info.sideFiles, error)) {
		return false;
	}

	{
		wxLogNull nolog;
		removeFolder(tempFolder);
		if (!wxFileName::Mkdir(tempFolder, 0755, wxPATH_MKDIR_FULL)) {
			error = "could not create " + tempFolder;
			return false;
		}
	}

	{
		// The side file names come from the map header and are joined to the copy folder,
		// so the copy uses their base names; the map gets its own names back afterwards
		struct RestoreNames {
			explicit RestoreNames(Map &target) :
				names(SideFileNames(target)) {
				for (const auto &[kind, name] : names) {
					saved.push_back(*name);
				}
			}
			RestoreNames(const RestoreNames &) = delete;
			RestoreNames &operator=(const RestoreNames &) = delete;
			~RestoreNames() {
				for (size_t i = 0; i < names.size(); ++i) {
					*names[i].second = saved[i];
				}
			}
			std::vector<std::pair<wxString, std::string*>> names;
			std::vector<std::string> saved;
		};
		const RestoreNames restoreNames(map);
		for (size_t i = 0; i < info.sideFiles.size(); ++i) {
			*restoreNames.names[i].second = nstr(info.sideFiles[i].copyName);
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
	}

	info.originalPath = wxstr(map.getFilename());
	info.mapName = wxstr(map.getName());
	info.copyTime = wxDateTime::Now().GetTicks();
	info.processId = static_cast<long>(wxGetProcessId());
	info.session = sessionKey;
	info.hasOriginalStat = state.hasOriginalStat;
	info.originalSize = state.originalSize;
	info.originalModified = state.originalModified;

	// The info file is written last and lists every file with its size: a folder with it is complete
	if (!AutosaveFolder::recordFileSizes(tempFolder, info, error)) {
		removeFolder(tempFolder);
		return false;
	}
	if (!AutosaveFolder::writeInfo(tempFolder, info)) {
		error = "could not write " + AutosaveFolder::joinPath(tempFolder, AutosaveFolder::INFO_FILE_NAME);
		removeFolder(tempFolder);
		return false;
	}
	// The files must be on disk before the swap, or a power cut could leave a renamed but empty copy
	if (!AutosaveFolder::syncFolder(tempFolder)) {
		error = "could not write " + tempFolder + " to disk";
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
	AutosaveFolder::syncFolder(autosaveRoot());

	state.copiedRevision = revision;
	return true;
}

std::vector<wxString> AutosaveManager::OfferRecovery() {
	std::vector<wxString> opened;

	std::vector<wxString> warnings;
	const std::vector<AutosaveFolder::RecoverableCopy> copies = AutosaveFolder::findRecoverableCopies(autosaveRoot(), warnings);
	for (const wxString &warning : warnings) {
		spdlog::warn("Autosave: {}", nstr(warning));
	}

	for (const auto &[folder, info] : copies) {
		const wxString copyFile = AutosaveFolder::joinPath(folder, info.mapFile);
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
				RestoreSideFiles(editor->getMap(), info);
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
