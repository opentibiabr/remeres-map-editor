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

#include "map_commands.h"

#include "gui.h"
#include "result_window.h"
#include "settings.h"

#include <wx/busyinfo.h>

namespace {
	constexpr size_t MAX_LINES_IN_DIALOG = 15;
	constexpr size_t MAX_LINES_IN_WINDOW = 2000;

	bool isChosenMap(const wxFileName &map) {
		wxString pattern = wxstr(g_settings.getString(Config::MAP_COMMANDS_PATTERN));
		wxString path = map.GetFullPath();
		if (!wxFileName::IsCaseSensitive()) {
			pattern.MakeLower();
			path.MakeLower();
		}
		pattern.Replace("\\", "/");
		path.Replace("\\", "/");
		return pattern.empty() || path.Matches(pattern);
	}

	// The program gets the path as one argument, whatever characters it has. No shell is involved.
	wxString asArgument(wxString path) {
#ifndef __WXMSW__
		path.Replace("\\", "\\\\");
		path.Replace("\"", "\\\"");
#endif
		return "\"" + path + "\"";
	}

	// Waits for the program and returns its exit code: 0 also when there is nothing to run, -1 when it did not start.
	long runCommand(uint32_t setting, const wxFileName &fileName, const wxString &message, wxArrayString &output) {
		wxString command = wxstr(g_settings.getString(setting));
		command.Trim().Trim(false);

		wxFileName map(fileName);
		map.MakeAbsolute();
		if (command.empty() || !isChosenMap(map)) {
			return 0;
		}
		command.Replace("{map}", asArgument(map.GetFullPath()));

		if (!map.DirExists()) {
			output.Add("The folder of the map does not exist: " + map.GetPath());
			return -1;
		}

		wxExecuteEnv environment;
		environment.cwd = map.GetPath();

		wxArrayString errors;
		std::unique_ptr<wxBusyInfo> busy;
		if (!g_gui.IsHeadless()) {
			busy = std::make_unique<wxBusyInfo>(message, g_gui.root);
		}
		const wxLogNull noSystemDialog; // the caller tells the user
		const long code = wxExecute(command, output, errors, wxEXEC_SYNC, &environment);
		for (const wxString &line : errors) {
			output.Add(line);
		}
		if (code == -1) {
			output.Add("Could not start: " + command);
		}
		return code;
	}

	wxString lastLines(const wxArrayString &output) {
		wxString text;
		const size_t count = output.GetCount();
		for (size_t i = count > MAX_LINES_IN_DIALOG ? count - MAX_LINES_IN_DIALOG : 0; i < count; ++i) {
			text << "\n"
				 << output[i];
		}
		return text;
	}
}

bool MapCommands::beforeOpen(const wxFileName &map) {
	wxArrayString output;
	const long code = runCommand(Config::COMMAND_BEFORE_OPEN, map, "Running the command that prepares the map...", output);
	if (code == 0) {
		return true;
	}

	wxString text;
	text << "The command that runs before a map is opened failed (code " << code << ").\n"
		 << lastLines(output);
	if (g_gui.IsHeadless()) {
		// Nobody can decide here, and an export of a map that was not prepared would look like a good one
		g_gui.PopupDialog("Command failed", text, wxOK | wxICON_WARNING);
		return false;
	}

	text << "\n\nOpen the map as it is?";
	return g_gui.PopupDialog("Command failed", text, wxYES_NO | wxNO_DEFAULT | wxICON_WARNING) == wxID_YES;
}

void MapCommands::afterSave(const wxFileName &map) {
	wxArrayString output;
	const long code = runCommand(Config::COMMAND_AFTER_SAVE, map, "Running the command that follows a save...", output);

	// A run without output still clears what an earlier run printed
	if (output.IsEmpty()) {
		g_gui.ClearCommandOutputWindow();
	} else {
		SearchResultWindow* window = g_gui.ShowCommandOutputWindow();
		window->Clear();
		const size_t shown = std::min<size_t>(output.GetCount(), MAX_LINES_IN_WINDOW);
		for (size_t i = 0; i < shown; ++i) {
			window->AddLine(output[i]);
		}
		if (shown < output.GetCount()) {
			window->AddLine(wxString() << "... and " << output.GetCount() - shown << " more lines");
		}
	}

	if (code != 0) {
		wxString text;
		text << "The map was saved, but the command that runs after a save failed (code " << code << ").\n"
			 << lastLines(output);
		g_gui.PopupDialog("Command failed", text, wxOK | wxICON_WARNING);
	}
}
