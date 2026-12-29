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

// Only wxBase here: scripts/tests/autosave_recovery_test.py builds this file without the editor
#include "autosave_folder.h"

#include <wx/datetime.h>
#include <wx/dir.h>
#include <wx/fileconf.h>
#include <wx/filefn.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/process.h>
#include <wx/time.h>
#include <wx/utils.h>

#include <algorithm>
#include <fstream>
#include <string>

#ifdef _WIN32
	#include <fcntl.h>
	#include <io.h>
#else
	#include <fcntl.h>
	#include <unistd.h>
#endif

namespace AutosaveFolder {
	namespace {
		bool readNumber(const wxFileConfig &config, const wxString &key, long long &number) {
			return config.Read(key, wxEmptyString).ToLongLong(&number);
		}

		bool readSize(const wxFileConfig &config, const wxString &key, wxULongLong &size) {
			unsigned long long number = 0;
			if (!config.Read(key, wxEmptyString).ToULongLong(&number)) {
				return false;
			}
			size = number;
			return true;
		}

		bool syncPath(const wxString &path, bool directory) {
#ifdef _WIN32
			if (directory) {
				// A directory cannot be opened for flushing with the C runtime; NTFS keeps its entries itself
				return true;
			}
			const int fd = _wopen(path.wc_str(), _O_RDWR | _O_BINARY);
			if (fd < 0) {
				return false;
			}
			const bool ok = _commit(fd) == 0;
			_close(fd);
			return ok;
#else
			const int fd = ::open(path.fn_str(), O_RDONLY | (directory ? O_DIRECTORY : 0));
			if (fd < 0) {
				return false;
			}
			const bool ok = ::fsync(fd) == 0;
			::close(fd);
			return ok;
#endif
		}

		// True when folder has an info file that a running editor wrote
		bool ownedByOtherEditor(const wxString &folder) {
			RecoveryInfo info;
			return readInfo(folder, info) && isOtherEditorRunning(info.processId);
		}

		// The folder is not complete and may still be being written
		bool isFresh(const wxString &folder) {
			const wxDateTime modified = wxFileName::DirName(folder).GetModificationTime();
			return modified.IsValid() && (wxDateTime::Now() - modified).GetSeconds() < STALE_TEMP_SECONDS;
		}
	}

	wxString joinPath(const wxString &folder, const wxString &name) {
		return wxFileName(folder, name).GetFullPath();
	}

	bool getFileSize(const wxString &path, wxULongLong &size) {
		if (path.empty() || !wxFileExists(path)) {
			return false;
		}
		wxLogNull nolog;
		size = wxFileName(path).GetSize();
		return size != wxInvalidSize;
	}

	void removeFolder(const wxString &folder) {
		if (folder.empty() || !wxDirExists(folder)) {
			return;
		}
		wxLogNull nolog;
		wxFileName::Rmdir(folder, wxPATH_RMDIR_RECURSIVE);
	}

	wxString copySideFileName(const wxString &name) {
		// Both separators count, so a Windows name read on Linux is cut the same way
		const size_t separator = name.find_last_of("/\\");
		const wxString base = separator == wxString::npos ? name : name.Mid(separator + 1);
		if (base.empty() || base == "." || base == ".." || base.Contains(":")) {
			return wxEmptyString;
		}
		return base;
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
		info.session = config.Read("Session", wxEmptyString);
		readSize(config, "MapSize", info.mapSize);

		long long number = 0;
		if (readNumber(config, "CopyTime", number)) {
			info.copyTime = number;
		}
		if (readNumber(config, "ProcessId", number)) {
			info.processId = static_cast<long>(number);
		}

		long long modified = 0;
		info.hasOriginalStat = readSize(config, "OriginalSize", info.originalSize) && readNumber(config, "OriginalModified", modified);
		info.originalModified = info.hasOriginalStat ? modified : 0;

		info.sideFiles.clear();
		long long count = 0;
		info.hasSideFileList = readNumber(config, "SideFileCount", count) && count >= 0;
		for (long long i = 0; info.hasSideFileList && i < count; ++i) {
			config.SetPath(wxString::Format("/SideFile%lld", i));
			SideFile file;
			file.kind = config.Read("Kind", wxEmptyString);
			file.name = config.Read("Name", wxEmptyString);
			file.copyName = config.Read("CopyName", wxEmptyString);
			file.kept = config.Read("Kept", "0") == "1";
			if (file.copyName.empty() || !readSize(config, "Size", file.size)) {
				// The list is damaged, so the copy cannot be checked
				info.hasSideFileList = false;
				break;
			}
			info.sideFiles.push_back(file);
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
		ok = config.Write("MapSize", info.mapSize.ToString()) && ok;
		ok = config.Write("CopyTime", wxString::Format("%lld", static_cast<long long>(info.copyTime))) && ok;
		ok = config.Write("ProcessId", wxString::Format("%ld", info.processId)) && ok;
		ok = config.Write("Session", info.session) && ok;
		if (info.hasOriginalStat) {
			ok = config.Write("OriginalSize", info.originalSize.ToString()) && ok;
			ok = config.Write("OriginalModified", wxString::Format("%lld", static_cast<long long>(info.originalModified))) && ok;
		}
		ok = config.Write("SideFileCount", wxString::Format("%zu", info.sideFiles.size())) && ok;
		for (size_t i = 0; i < info.sideFiles.size(); ++i) {
			const SideFile &file = info.sideFiles[i];
			config.SetPath(wxString::Format("/SideFile%zu", i));
			ok = config.Write("Kind", file.kind) && ok;
			ok = config.Write("Name", file.name) && ok;
			ok = config.Write("CopyName", file.copyName) && ok;
			ok = config.Write("Kept", file.kept ? "1" : "0") && ok;
			ok = config.Write("Size", file.size.ToString()) && ok;
		}
		return config.Flush() && ok && wxFileExists(path);
	}

	bool recordFileSizes(const wxString &folder, RecoveryInfo &info, wxString &error) {
		if (!getFileSize(joinPath(folder, info.mapFile), info.mapSize)) {
			error = "the map copy " + info.mapFile + " is missing";
			return false;
		}
		for (SideFile &file : info.sideFiles) {
			if (!getFileSize(joinPath(folder, file.copyName), file.size)) {
				error = "the copy of " + file.name + " is missing";
				return false;
			}
		}
		info.hasSideFileList = true;
		return true;
	}

	bool checkCopy(const wxString &folder, const RecoveryInfo &info, wxString &error) {
		wxULongLong size = 0;
		if (!getFileSize(joinPath(folder, info.mapFile), size)) {
			error = "the map copy " + info.mapFile + " is missing";
			return false;
		}
		if (size != info.mapSize) {
			error = "the map copy " + info.mapFile + " is incomplete";
			return false;
		}
		if (!info.hasSideFileList) {
			error = "it does not list its spawn, house and zone files";
			return false;
		}
		for (const SideFile &file : info.sideFiles) {
			if (!getFileSize(joinPath(folder, file.copyName), size)) {
				error = "the copy of " + file.name + " is missing";
				return false;
			}
			if (size != file.size) {
				error = "the copy of " + file.name + " is incomplete";
				return false;
			}
		}
		return true;
	}

	bool syncFolder(const wxString &folder) {
		wxArrayString files;
		{
			wxLogNull nolog;
			if (wxDir::GetAllFiles(folder, &files, wxEmptyString, wxDIR_FILES) == static_cast<size_t>(-1)) {
				return false;
			}
		}
		bool ok = true;
		for (const wxString &file : files) {
			ok = syncPath(file, false) && ok;
		}
		return syncPath(folder, true) && ok;
	}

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

	wxString chooseCopyFolder(const wxString &base, const wxString &session, long pid) {
		// The session key, not the process id, says the copy is ours: ids are reused after a restart
		const auto isFree = [&session](const wxString &folder) {
			if (!wxDirExists(folder)) {
				return true;
			}
			RecoveryInfo info;
			return readInfo(folder, info) && !info.session.empty() && info.session == session;
		};

		if (isFree(base)) {
			return base;
		}
		const wxString own = base + wxString::Format("-%ld", pid);
		for (int attempt = 1; attempt <= 100; ++attempt) {
			const wxString folder = attempt == 1 ? own : own + wxString::Format("-%d", attempt);
			if (isFree(folder)) {
				return folder;
			}
		}
		// Practically unreachable; a unique name never replaces an old copy
		return own + wxString::Format("-%lld", static_cast<long long>(wxGetUTCTimeMillis().GetValue()));
	}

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
				if (!wxDirExists(folder) || ownedByOtherEditor(folder)) {
					continue;
				}

				RecoveryInfo info;
				wxString error;
				if (!readInfo(folder, info) || !checkCopy(folder, info, error)) {
					// The info file is written last, so a folder without it may still be being written
					if (!isFresh(folder)) {
						removeFolder(folder);
					}
					continue;
				}

				wxLogNull nolog;
				if (!wxDirExists(target)) {
					// The crash came between the two renames, or after the first
					if (wxRename(folder, target) != 0) {
						removeFolder(folder);
					}
					continue;
				}

				if (suffix == TEMP_SUFFIX && !ownedByOtherEditor(target)) {
					// The new copy was complete before the crash, so it replaces the previous one
					const wxString oldFolder = target + OLD_SUFFIX;
					removeFolder(oldFolder);
					if (wxRename(target, oldFolder) == 0) {
						if (wxRename(folder, target) == 0) {
							removeFolder(oldFolder);
							continue;
						}
						wxRename(oldFolder, target);
					}
				}
				removeFolder(folder);
			}
		}
	}

	std::vector<RecoverableCopy> findRecoverableCopies(const wxString &root, std::vector<wxString> &warnings) {
		std::vector<RecoverableCopy> copies;
		if (!wxDirExists(root)) {
			return copies;
		}

		repairInterruptedSwaps(root);

		wxArrayString folders;
		{
			wxLogNull nolog;
			wxDir dir(root);
			if (!dir.IsOpened()) {
				return copies;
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
			RecoverableCopy copy;
			copy.folder = folder;
			if (!readInfo(folder, copy.info)) {
				warnings.push_back("ignoring " + folder + ", it has no readable " + INFO_FILE_NAME);
				continue;
			}
			if (isOtherEditorRunning(copy.info.processId)) {
				continue;
			}
			wxString error;
			if (!checkCopy(folder, copy.info, error)) {
				warnings.push_back("ignoring " + folder + ", " + error);
				continue;
			}
			copies.push_back(copy);
		}
		return copies;
	}
}
