// Runs the autosave recovery folder logic (source/autosave_folder.cpp) against every state a
// crash can leave behind. Built and run by autosave_recovery_test.py; the only argument is an
// empty folder to work in.

#include "../../source/autosave_folder.h"

#include <wx/datetime.h>
#include <wx/ffile.h>
#include <wx/filefn.h>
#include <wx/filename.h>
#include <wx/init.h>
#include <wx/textfile.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {
	int failures = 0;

	void check(bool condition, const std::string &what) {
		if (condition) {
			std::printf("ok   %s\n", what.c_str());
		} else {
			std::printf("FAIL %s\n", what.c_str());
			++failures;
		}
	}

	// The side files of the test map. The house file name carries a folder, as a map header
	// may, and the zone file is one the map could not read when it was opened.
	struct TestSideFile {
		const char* kind;
		const char* name;
		bool kept;
	};
	const TestSideFile SIDE_FILES[] = {
		{ "Monster", "map-monster.xml", false },
		{ "Npc", "map-npc.xml", false },
		{ "House", "../houses/map-house.xml", false },
		{ "Zone", "map-zones.xml", true },
	};
	const char* MAP_FILE = "map.otbm";

	std::string contentOf(const std::string &kind, const std::string &tag) {
		if (kind == "Map") {
			return "OTBM test map, version " + tag;
		}
		return "<?xml version=\"1.0\"?>\n<" + kind + " version=\"" + tag + "\">\n\t<entry x=\"100\" y=\"200\" z=\"7\"/>\n</" + kind + ">\n";
	}

	bool writeFile(const wxString &path, const std::string &data) {
		wxFFile file(path, "wb");
		return file.IsOpened() && file.Write(data.data(), data.size()) == data.size() && file.Close();
	}

	std::string readFile(const wxString &path) {
		wxFFile file(path, "rb");
		std::string data;
		if (!file.IsOpened()) {
			return data;
		}
		char buffer[4096];
		size_t count = 0;
		while ((count = file.Read(buffer, sizeof(buffer))) > 0) {
			data.append(buffer, count);
		}
		return data;
	}

	// Writes the files of a copy like AutosaveManager::WriteCopy: map and side files first,
	// then recovery.ini listing them with their sizes
	void writeCopy(const wxString &folder, const std::string &tag, bool withInfo = true, const wxString &session = "crashed-session") {
		wxFileName::Mkdir(folder, 0755, wxPATH_MKDIR_FULL);
		AutosaveFolder::RecoveryInfo info;
		info.originalPath = "/maps/map.otbm";
		info.mapName = MAP_FILE;
		info.mapFile = MAP_FILE;
		info.copyTime = wxDateTime::Now().GetTicks();
		info.processId = 0;
		info.session = session;
		info.hasOriginalStat = true;
		info.originalSize = 123456;
		info.originalModified = 1700000000;
		writeFile(AutosaveFolder::joinPath(folder, MAP_FILE), contentOf("Map", tag));
		for (const TestSideFile &side : SIDE_FILES) {
			AutosaveFolder::SideFile file;
			file.kind = side.kind;
			file.name = side.name;
			file.copyName = AutosaveFolder::copySideFileName(side.name);
			file.kept = side.kept;
			writeFile(AutosaveFolder::joinPath(folder, file.copyName), contentOf(side.kind, tag));
			info.sideFiles.push_back(file);
		}
		if (!withInfo) {
			return;
		}
		wxString error;
		if (!AutosaveFolder::recordFileSizes(folder, info, error) || !AutosaveFolder::writeInfo(folder, info)) {
			std::printf("FAIL could not write the copy %s: %s\n", folder.utf8_str().data(), error.utf8_str().data());
			++failures;
		}
	}

	void makeOld(const wxString &folder) {
		const wxDateTime old = wxDateTime::Now() - wxTimeSpan::Hours(2);
		wxFileName::DirName(folder).SetTimes(&old, &old, nullptr);
	}

	wxString makeRoot(const wxString &base, const std::string &name) {
		const wxString root = AutosaveFolder::joinPath(base, name);
		wxFileName::Mkdir(root, 0755, wxPATH_MKDIR_FULL);
		return root;
	}

	// Checks that recovery offers exactly the copy root/map with the files of version tag,
	// reads back every file and leaves no .tmp or .old folder behind
	void expectRecovered(const wxString &root, const std::string &tag, const std::string &label, bool tempLeft = false) {
		std::vector<wxString> warnings;
		const auto copies = AutosaveFolder::findRecoverableCopies(root, warnings);
		const wxString folder = AutosaveFolder::joinPath(root, "map");
		check(copies.size() == 1 && copies[0].folder == folder, label + ": one copy is offered");
		if (copies.size() != 1) {
			return;
		}
		const AutosaveFolder::RecoveryInfo &info = copies[0].info;
		check(readFile(AutosaveFolder::joinPath(folder, info.mapFile)) == contentOf("Map", tag), label + ": the map is version " + tag);
		bool sidesMatch = info.sideFiles.size() == std::size(SIDE_FILES);
		for (size_t i = 0; sidesMatch && i < info.sideFiles.size(); ++i) {
			const AutosaveFolder::SideFile &file = info.sideFiles[i];
			sidesMatch = file.kind == SIDE_FILES[i].kind && file.name == SIDE_FILES[i].name && file.kept == SIDE_FILES[i].kept && readFile(AutosaveFolder::joinPath(folder, file.copyName)) == contentOf(SIDE_FILES[i].kind, tag);
		}
		check(sidesMatch, label + ": the spawn, npc, house and zone files are version " + tag + " with their names and kept flags");
		check(!wxDirExists(folder + AutosaveFolder::OLD_SUFFIX), label + ": no .old folder is left");
		check(wxDirExists(folder + AutosaveFolder::TEMP_SUFFIX) == tempLeft, label + (tempLeft ? ": the .tmp folder is left alone" : ": no .tmp folder is left"));
	}

	void expectNothingOffered(const wxString &root, const std::string &problem, const std::string &label) {
		std::vector<wxString> warnings;
		const auto copies = AutosaveFolder::findRecoverableCopies(root, warnings);
		check(copies.empty(), label + ": the copy is not offered");
		check(warnings.size() == 1 && warnings[0].Contains(problem), label + ": the log says " + problem);
		check(wxDirExists(AutosaveFolder::joinPath(root, "map")), label + ": the copy is kept on disk");
	}
}

int main(int argc, char** argv) {
	if (argc != 2) {
		std::printf("usage: %s <empty folder>\n", argv[0]);
		return 2;
	}
	wxInitializer initializer;
	if (!initializer.IsOk()) {
		std::printf("FAIL wxWidgets did not start\n");
		return 1;
	}
	const wxString base = wxString::FromUTF8(argv[1]);

	{
		const wxString root = makeRoot(base, "complete");
		writeCopy(AutosaveFolder::joinPath(root, "map"), "A");
		expectRecovered(root, "A", "complete copy");
	}
	{
		// WriteCopy renamed map to map.old, then crashed before renaming map.tmp to map
		const wxString root = makeRoot(base, "between-renames");
		writeCopy(AutosaveFolder::joinPath(root, "map.old"), "A");
		writeCopy(AutosaveFolder::joinPath(root, "map.tmp"), "B");
		expectRecovered(root, "B", "crash between the two renames");
	}
	{
		// The new copy was complete, but the crash came before the swap began
		const wxString root = makeRoot(base, "before-swap");
		writeCopy(AutosaveFolder::joinPath(root, "map"), "A");
		writeCopy(AutosaveFolder::joinPath(root, "map.tmp"), "B");
		expectRecovered(root, "B", "crash after writing, before the swap");
	}
	{
		// The crash came while the new copy was written: no recovery.ini yet, and long ago
		const wxString root = makeRoot(base, "while-writing");
		writeCopy(AutosaveFolder::joinPath(root, "map"), "A");
		writeCopy(AutosaveFolder::joinPath(root, "map.tmp"), "B", false);
		makeOld(AutosaveFolder::joinPath(root, "map.tmp"));
		expectRecovered(root, "A", "crash while writing");
	}
	{
		// Same, after the first rename: only map.old holds a complete copy
		const wxString root = makeRoot(base, "while-writing-after-rename");
		writeCopy(AutosaveFolder::joinPath(root, "map.old"), "A");
		writeCopy(AutosaveFolder::joinPath(root, "map.tmp"), "B", false);
		makeOld(AutosaveFolder::joinPath(root, "map.tmp"));
		expectRecovered(root, "A", "crash while writing, after the first rename");
	}
	{
		// A recent half-written folder may belong to an editor that is still writing it
		const wxString root = makeRoot(base, "still-writing");
		writeCopy(AutosaveFolder::joinPath(root, "map"), "A");
		writeCopy(AutosaveFolder::joinPath(root, "map.tmp"), "B", false);
		expectRecovered(root, "A", "half-written copy from the last hour", true);
	}
	{
		const wxString root = makeRoot(base, "missing-side-file");
		const wxString folder = AutosaveFolder::joinPath(root, "map");
		writeCopy(folder, "A");
		wxRemoveFile(AutosaveFolder::joinPath(folder, "map-house.xml"));
		expectNothingOffered(root, "../houses/map-house.xml is missing", "side file missing");
	}
	{
		const wxString root = makeRoot(base, "short-side-file");
		const wxString folder = AutosaveFolder::joinPath(root, "map");
		writeCopy(folder, "A");
		writeFile(AutosaveFolder::joinPath(folder, "map-monster.xml"), "<?xml");
		expectNothingOffered(root, "map-monster.xml is incomplete", "side file cut short");
	}
	{
		const wxString root = makeRoot(base, "short-map");
		const wxString folder = AutosaveFolder::joinPath(root, "map");
		writeCopy(folder, "A");
		writeFile(AutosaveFolder::joinPath(folder, MAP_FILE), "OTBM");
		expectNothingOffered(root, "map.otbm is incomplete", "map file cut short");
	}
	{
		// recovery.ini without the side file list, as an older build wrote it
		const wxString root = makeRoot(base, "no-side-file-list");
		const wxString folder = AutosaveFolder::joinPath(root, "map");
		writeCopy(folder, "A");
		wxTextFile ini(AutosaveFolder::joinPath(folder, AutosaveFolder::INFO_FILE_NAME));
		ini.Open();
		for (size_t i = ini.GetLineCount(); i-- > 0;) {
			if (ini.GetLine(i).StartsWith("SideFileCount=")) {
				ini.RemoveLine(i);
			}
		}
		ini.Write();
		expectNothingOffered(root, "does not list its spawn, house and zone files", "no side file list");
	}

	{
		// A copy from an editor that stopped and was not recovered (the recovery window was
		// closed without a choice) must survive this session's autosaves of the same map
		const wxString root = makeRoot(base, "choose-folder");
		const wxString folder = AutosaveFolder::joinPath(root, "map");
		const wxString session = "this-session";
		check(AutosaveFolder::chooseCopyFolder(folder, session, 4242) == folder, "a map without a copy uses its own folder");
		writeCopy(folder, "A", true, "crashed-session");
		check(AutosaveFolder::chooseCopyFolder(folder, session, 4242) == folder + "-4242", "an unrecovered copy from a stopped editor is not replaced");
		writeCopy(folder + "-4242", "B", true, "older-session-same-pid");
		check(AutosaveFolder::chooseCopyFolder(folder, session, 4242) == folder + "-4242-2", "a reused process id does not make another session's copy ours");
		writeCopy(folder + "-4242-2", "C", true, session);
		check(AutosaveFolder::chooseCopyFolder(folder, session, 4242) == folder + "-4242-2", "this session keeps writing to its own copy");
		std::vector<wxString> warnings;
		check(AutosaveFolder::findRecoverableCopies(root, warnings).size() == 3 && warnings.empty(), "the next start offers all three copies");

		const wxString oldRoot = makeRoot(base, "choose-folder-no-session");
		const wxString oldFolder = AutosaveFolder::joinPath(oldRoot, "map");
		writeCopy(oldFolder, "A", true, "");
		check(AutosaveFolder::chooseCopyFolder(oldFolder, session, 4242) == oldFolder + "-4242", "a copy without a session key is not replaced");
	}

	check(AutosaveFolder::copySideFileName("map-house.xml") == "map-house.xml", "a plain side file name is kept");
	check(AutosaveFolder::copySideFileName("../../etc/map-house.xml") == "map-house.xml", "folders and .. are cut from a side file name");
	check(AutosaveFolder::copySideFileName("spawns\\map-monster.xml") == "map-monster.xml", "Windows folders are cut too");
	check(AutosaveFolder::copySideFileName("..").empty() && AutosaveFolder::copySideFileName("houses/").empty() && AutosaveFolder::copySideFileName("").empty(), "names without a file name are refused");
	check(AutosaveFolder::copySideFileName("C:map.xml").empty(), "drive names are refused");

	std::printf("%s\n", failures == 0 ? "all checks passed" : "some checks failed");
	return failures == 0 ? 0 : 1;
}
