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

#include "application.h"
#include "sprites.h"
#include "editor.h"
#include "common_windows.h"
#include "palette_window.h"
#include "preferences.h"
#include "result_window.h"
#include "minimap_window.h"
#include "about_window.h"
#include "main_menubar.h"
#include "map_commands.h"
#include "updater.h"
#include "artprovider.h"

#include "materials.h"
#include "map.h"
#include "iomap_otbm.h"
#include "complexitem.h"
#include "creature_directories.h"
#include "client_assets.h"
#include "monster.h"
#include "npc.h"
#include "lua/lua_held_tiles.h"
#include "lua/lua_script_manager.h"
#include "autosave.h"

#include "../brushes/icon/rme_icon.xpm"

#include <wx/sysopt.h>
#include <wx/tokenzr.h>

BEGIN_EVENT_TABLE(MainFrame, wxFrame)
EVT_CLOSE(MainFrame::OnExit)

// Update check complete
#ifdef _USE_UPDATER_
EVT_ON_UPDATE_CHECK_FINISHED(wxID_ANY, MainFrame::OnUpdateReceived)
#endif
EVT_ON_UPDATE_MENUS(wxID_ANY, MainFrame::OnUpdateMenus)
EVT_ON_UPDATE_ACTIONS(wxID_ANY, MainFrame::OnUpdateActions)

// Idle event handler
EVT_IDLE(MainFrame::OnIdle)
END_EVENT_TABLE()

BEGIN_EVENT_TABLE(MapWindow, wxPanel)
EVT_SIZE(MapWindow::OnSize)

EVT_COMMAND_SCROLL_TOP(MAP_WINDOW_HSCROLL, MapWindow::OnScroll)
EVT_COMMAND_SCROLL_BOTTOM(MAP_WINDOW_HSCROLL, MapWindow::OnScroll)
EVT_COMMAND_SCROLL_THUMBTRACK(MAP_WINDOW_HSCROLL, MapWindow::OnScroll)
EVT_COMMAND_SCROLL_LINEUP(MAP_WINDOW_HSCROLL, MapWindow::OnScrollLineUp)
EVT_COMMAND_SCROLL_LINEDOWN(MAP_WINDOW_HSCROLL, MapWindow::OnScrollLineDown)
EVT_COMMAND_SCROLL_PAGEUP(MAP_WINDOW_HSCROLL, MapWindow::OnScrollPageUp)
EVT_COMMAND_SCROLL_PAGEDOWN(MAP_WINDOW_HSCROLL, MapWindow::OnScrollPageDown)

EVT_COMMAND_SCROLL_TOP(MAP_WINDOW_VSCROLL, MapWindow::OnScroll)
EVT_COMMAND_SCROLL_BOTTOM(MAP_WINDOW_VSCROLL, MapWindow::OnScroll)
EVT_COMMAND_SCROLL_THUMBTRACK(MAP_WINDOW_VSCROLL, MapWindow::OnScroll)
EVT_COMMAND_SCROLL_LINEUP(MAP_WINDOW_VSCROLL, MapWindow::OnScrollLineUp)
EVT_COMMAND_SCROLL_LINEDOWN(MAP_WINDOW_VSCROLL, MapWindow::OnScrollLineDown)
EVT_COMMAND_SCROLL_PAGEUP(MAP_WINDOW_VSCROLL, MapWindow::OnScrollPageUp)
EVT_COMMAND_SCROLL_PAGEDOWN(MAP_WINDOW_VSCROLL, MapWindow::OnScrollPageDown)

EVT_BUTTON(MAP_WINDOW_GEM, MapWindow::OnGem)
END_EVENT_TABLE()

BEGIN_EVENT_TABLE(MapScrollBar, wxScrollBar)
EVT_KEY_DOWN(MapScrollBar::OnKey)
EVT_KEY_UP(MapScrollBar::OnKey)
EVT_CHAR(MapScrollBar::OnKey)
EVT_SET_FOCUS(MapScrollBar::OnFocus)
EVT_MOUSEWHEEL(MapScrollBar::OnWheel)
END_EVENT_TABLE()

#ifdef RME_CMAKE_BUILD
wxIMPLEMENT_APP_NO_MAIN(Application);
#else
wxIMPLEMENT_APP(Application);
#endif

Application::~Application() {
	// Destroy
}

bool Application::OnInit() {
#if defined __DEBUG_MODE__ && defined __WINDOWS__
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

	spdlog::info("This is free software: you are free to change and redistribute it");
	spdlog::info("There is NO WARRANTY, to the extent permitted by law");
	spdlog::info("Review COPYING in RME distribution for details");
	spdlog::info("Visit our website for updates, support, and resources: https://docs.opentibiabr.com/");
	spdlog::info("Application started sucessfull!\n");

	mt_seed(time(nullptr));
	srand(time(nullptr));

#if defined(wxHAS_EGL) && defined(wxHAS_GLX)
	// Under X11, wx defaults to EGL, which fails to create a window surface
	// with some drivers (NVIDIA). GLX is the established X11 path. Wayland
	// always uses EGL. Setting wx_opengl_egl in the environment overrides this.
	if (!wxSystemOptions::HasOption("opengl.egl")) {
		wxGLCanvas::PreferGLX();
	}
#endif

	// Discover data directory
	g_gui.discoverDataDirectory("clients.xml");

	// Tell that we are the real thing
	wxAppConsole::SetInstance(this);
	wxArtProvider::Push(new ArtProvider());

	// A headless export runs in its own process: no IPC hand-off, no welcome dialog
	if (!ParseCommandLineExport()) {
		return false;
	}
	// Importing a map may ask to grow the main one, and the Cyclopedia needs every tile
	g_gui.SetHeadless(m_cli_export, m_cli_export_cyclopedia ? wxID_YES : wxID_NO);

	// Load some internal stuff
	g_settings.load();
	g_gui.LoadHotkeys();
	ClientAssets::load();
	if (!m_cli_export_assets.empty()) {
		ClientAssets::setPath(m_cli_export_assets);
	}

#ifdef _USE_PROCESS_COM
	// A headless export must not look like the running editor to other instances
	if (!m_cli_export) {
		m_single_instance_checker = newd wxSingleInstanceChecker; // Instance checker has to stay alive throughout the applications lifetime
	}
	if (!m_cli_export && g_settings.getInteger(Config::ONLY_ONE_INSTANCE) && m_single_instance_checker->IsAnotherRunning()) {
		RMEProcessClient client;
		wxConnectionBase* connection = client.MakeConnection("localhost", "rme_host", "rme_talk");
		if (connection) {
			wxString fileName;
			if (ParseCommandLineMap(fileName)) {
				wxLogNull nolog; // We might get a timeout message if the file fails to open on the running instance. Let's not show that message.
				connection->Execute(fileName);
			}
			connection->Disconnect();
			wxDELETE(connection);
		}
		wxDELETE(m_single_instance_checker);
		return false; // Since we return false - OnExit is never called
	}
	// We act as server then
	if (!m_cli_export) {
		m_proc_server = newd RMEProcessServer();
		if (!m_proc_server->Create("rme_host")) {
			wxLogWarning("Could not register IPC service!");
		}
	}
#endif

	// Image handlers
	// wxImage::AddHandler(newd wxBMPHandler);
	wxImage::AddHandler(newd wxPNGHandler);
	wxImage::AddHandler(newd wxJPEGHandler);
	wxImage::AddHandler(newd wxTGAHandler);

	g_gui.gfx.loadEditorSprites();

#ifndef __DEBUG_MODE__
	// wxHandleFatalExceptions(true);
#endif

	if (!m_cli_export) {
		m_file_to_open = wxEmptyString;
		ParseCommandLineMap(m_file_to_open);
	}

	g_gui.root = newd MainFrame(__W_RME_APPLICATION_NAME__, wxDefaultPosition, wxSize(700, 500));
	SetTopWindow(g_gui.root);
	g_gui.SetTitle("");

	g_gui.root->LoadRecentFiles();

	// Load palette
	g_gui.LoadPerspective();

	// Initialize Lua scripting system
	if (!g_luaScripts.initialize()) {
		spdlog::error("Failed to initialize Lua scripting: {}", g_luaScripts.getLastError());
	} else if (g_gui.root && g_gui.root->menu_bar) {
		g_gui.root->menu_bar->LoadScriptsMenu();
	}

	wxIcon icon(rme_icon);
	g_gui.root->SetIcon(icon);

	if (m_cli_export) {
		// The export closes the editor when it finishes; keep the main window hidden
	} else if (g_settings.getInteger(Config::WELCOME_DIALOG) == 1 && m_file_to_open == wxEmptyString) {
		g_gui.ShowWelcomeDialog(icon);
	} else {
		g_gui.root->Show();
	}

	// Set idle event handling mode
	wxIdleEvent::SetMode(wxIDLE_PROCESS_SPECIFIED);

	// Periodic recovery copies of maps with unsaved changes
	if (!m_cli_export) {
		g_autosave.Start();
	}

	// Goto RME website?
	if (!m_cli_export && g_settings.getInteger(Config::GOTO_WEBSITE_ON_BOOT) == 1) {
		::wxLaunchDefaultBrowser("http://www.remeresmapeditor.com/", wxBROWSER_NEW_WINDOW);
		g_settings.setInteger(Config::GOTO_WEBSITE_ON_BOOT, 0);
	}

	// Check for updates
#ifdef _USE_UPDATER_
	if (!m_cli_export && g_settings.getInteger(Config::USE_UPDATER) == -1) {
		int ret = g_gui.PopupDialog(
			"Notice",
			"Do you want the editor to automatically check for updates?\n"
			"It will connect to the internet if you choose yes.\n"
			"You can change this setting in the preferences later.",
			wxYES | wxNO
		);
		if (ret == wxID_YES) {
			g_settings.setInteger(Config::USE_UPDATER, 1);
		} else {
			g_settings.setInteger(Config::USE_UPDATER, 0);
		}
	}
	if (!m_cli_export && g_settings.getInteger(Config::USE_UPDATER) == 1) {
		UpdateChecker updater;
		updater.connect(g_gui.root);
	}
#endif

	// A headless export must not consume the crash-recovery marker of an editor that is saving
	FileName save_failed_file = GUI::GetLocalDataDirectory();
	save_failed_file.SetName(".saving.txt");
	if (!m_cli_export && save_failed_file.FileExists()) {
		std::ifstream f(nstr(save_failed_file.GetFullPath()).c_str(), std::ios::in);

		std::string backup_otbm, backup_house, backup_spawn, backup_spawn_npc;

		getline(f, backup_otbm);
		getline(f, backup_house);
		getline(f, backup_spawn);
		getline(f, backup_spawn_npc);

		// Remove the file
		f.close();
		std::remove(nstr(save_failed_file.GetFullPath()).c_str());

		// Query file retrieval if possible
		if (!backup_otbm.empty()) {
			long ret = g_gui.PopupDialog(
				"Editor Crashed",
				wxString(
					"IMPORTANT! THE EDITOR CRASHED WHILE SAVING!\n\n"
					"Do you want to recover the lost map? (it will be opened immediately):\n"
				) << wxstr(backup_otbm)
				  << "\n"
				  << wxstr(backup_house) << "\n"
				  << wxstr(backup_spawn) << "\n"
				  << wxstr(backup_spawn_npc) << "\n",
				wxYES | wxNO
			);

			if (ret == wxID_YES) {
				// Recover if the user so wishes
				std::remove(backup_otbm.substr(0, backup_otbm.size() - 1).c_str());
				std::rename(backup_otbm.c_str(), backup_otbm.substr(0, backup_otbm.size() - 1).c_str());

				if (!backup_house.empty()) {
					std::remove(backup_house.substr(0, backup_house.size() - 1).c_str());
					std::rename(backup_house.c_str(), backup_house.substr(0, backup_house.size() - 1).c_str());
				}
				if (!backup_spawn.empty()) {
					std::remove(backup_spawn.substr(0, backup_spawn.size() - 1).c_str());
					std::rename(backup_spawn.c_str(), backup_spawn.substr(0, backup_spawn.size() - 1).c_str());
				}
				if (!backup_spawn_npc.empty()) {
					std::remove(backup_spawn_npc.substr(0, backup_spawn_npc.size() - 1).c_str());
					std::rename(backup_spawn_npc.c_str(), backup_spawn_npc.substr(0, backup_spawn_npc.size() - 1).c_str());
				}

				// Load the map
				g_gui.LoadMap(wxstr(backup_otbm.substr(0, backup_otbm.size() - 1)));
				return true;
			}
		}
	}
	// Keep track of first event loop entry
	m_startup = true;
	return true;
}

void Application::OnEventLoopEnter(wxEventLoopBase* loop) {

	// First startup?
	if (!m_startup) {
		return;
	}
	m_startup = false;

	if (m_cli_export) {
		RunCommandLineExport();
		return;
	}

	// Offer the autosave copies of maps that were not closed last time
	bool file_opened = false;
	for (const wxString &recovered : g_autosave.OfferRecovery()) {
		if (!recovered.empty() && m_file_to_open != wxEmptyString && FileName(recovered) == FileName(m_file_to_open)) {
			file_opened = true;
		}
	}

	// Open a map.
	if (m_file_to_open != wxEmptyString) {
		if (!file_opened) {
			g_gui.LoadMap(FileName(m_file_to_open));
		}
	} else if (g_gui.IsEditorOpen()) {
		// A recovered map is open already
	} else if (!g_gui.IsWelcomeDialogShown() && g_gui.NewMap()) { // Open a new empty map
		// You generally don't want to save this map...
		g_gui.GetCurrentEditor()->clearChanges();
	}
}

void Application::MacOpenFiles(const wxArrayString &fileNames) {
	if (!fileNames.IsEmpty()) {
		g_gui.LoadMap(FileName(fileNames.Item(0)));
	}
}

void Application::Unload() {
	g_gui.CloseAllEditors();
	g_gui.SaveHotkeys();
	g_gui.SavePerspective();
	g_gui.root->SaveRecentFiles();
	ClientAssets::save();
	g_settings.save(true);
	g_gui.root = nullptr;
}

int Application::OnExit() {
	g_luaScripts.shutdown();
#ifdef _USE_PROCESS_COM
	wxDELETE(m_proc_server);
	wxDELETE(m_single_instance_checker);
#endif
	return 1;
}

void Application::ShutdownServices() {
	g_luaScripts.shutdown();
#ifdef _USE_PROCESS_COM
	wxDELETE(m_proc_server);
	wxDELETE(m_single_instance_checker);
#endif
}

void Application::OnFatalException() {
	////
}

int Application::OnRun() {
	const int result = wxApp::OnRun();
	return m_cli_export ? m_cli_exit_code : result;
}

bool Application::ParseCommandLineExport() {
	const auto usage = [] {
		spdlog::error("Usage: --export-static-houses <output dir> [--houses \"Name A,Name B\"] <map.otbm>");
		spdlog::error("       --export-cyclopedia <assets dir> [--assets <client dir>] [--import <map.otbm>]... <map.otbm>");
		return false;
	};

	bool staticHouses = false;
	bool housesGiven = false;
	bool cyclopediaOptionGiven = false;
	bool missingValue = false;
	wxString unknownOption;
	wxString map;
	int maps = 0;
	for (int i = 1; i < argc; ++i) {
		const wxString arg = argv[i];
		if (!arg.StartsWith("--")) {
			map = arg;
			++maps;
			continue;
		}
		if (arg != "--export-static-houses" && arg != "--houses" && arg != "--export-cyclopedia" && arg != "--assets" && arg != "--import") {
			unknownOption = arg;
			continue;
		}

		staticHouses |= arg == "--export-static-houses";
		m_cli_export_cyclopedia |= arg == "--export-cyclopedia";
		housesGiven |= arg == "--houses";
		cyclopediaOptionGiven |= arg == "--assets" || arg == "--import";
		if (i + 1 >= argc || wxString(argv[i + 1]).StartsWith("--")) {
			missingValue = true;
			continue;
		}

		const wxString value = argv[++i];
		if (arg == "--assets") {
			m_cli_export_assets = value;
		} else if (arg == "--import") {
			m_cli_export_imports.Add(value);
		} else if (arg == "--houses") {
			wxStringTokenizer tokenizer(value, ",;", wxTOKEN_STRTOK);
			while (tokenizer.HasMoreTokens()) {
				wxString name = tokenizer.GetNextToken();
				name.Trim(true);
				name.Trim(false);
				if (!name.empty()) {
					m_cli_export_houses.emplace_back(nstr(name));
				}
			}
		} else {
			m_cli_export_dir = value;
		}
	}

	if (!staticHouses && !m_cli_export_cyclopedia && !housesGiven && !cyclopediaOptionGiven) {
		return true;
	}

	if (!unknownOption.empty()) {
		spdlog::error("Unknown option: {}", nstr(unknownOption));
		return usage();
	}
	// One export per run, with its own options only
	if (staticHouses == m_cli_export_cyclopedia || (housesGiven && !staticHouses) || (cyclopediaOptionGiven && !m_cli_export_cyclopedia)) {
		return usage();
	}
	if (missingValue || maps != 1 || map.empty() || m_cli_export_dir.empty()) {
		return usage();
	}
	// An empty --houses would otherwise export every house
	if (housesGiven && m_cli_export_houses.empty()) {
		spdlog::error("--houses has no house name");
		return usage();
	}

	m_cli_export = true;
	m_file_to_open = map;
	return true;
}

// Exit codes: 0 exported, 2 client assets, 3 main map, 4 import, 5 export.
int Application::RunCyclopediaExport() {
	wxString error;
	wxArrayString warnings;
	try {
		if (!g_gui.loadMapWindow(error, warnings)) {
			spdlog::error("[batch] could not load the client assets: {}", std::string(error.ToUTF8()));
			return 2;
		}
	} catch (const std::exception &exception) {
		spdlog::error("[batch] could not load the client assets: {}", exception.what());
		return 2;
	}

	if (!MapCommands::beforeOpen(FileName(m_file_to_open))) {
		return 3;
	}

	std::unique_ptr<Editor> editor;
	try {
		editor.reset(newd Editor(g_gui.copybuffer, FileName(m_file_to_open)));
	} catch (const std::runtime_error &exception) {
		spdlog::error("[batch] {}", exception.what());
		return 3;
	}
	Map &map = editor->getMap();
	if (map.getTileCount() == 0) {
		spdlog::error("[batch] the main map has no tiles: {}", std::string(map.getError().ToUTF8()));
		return 3;
	}
	g_gui.ListDialog("Map loader warnings", map.getWarnings());
	spdlog::info("[batch] loaded {} with {} tiles", std::string(m_file_to_open.ToUTF8()), map.getTileCount());

	// Later imports replace earlier tiles, like the server loading its custom maps.
	for (const auto &import : m_cli_export_imports) {
		if (!editor->importMap(FileName(import), 0, 0, 0, IMPORT_DONT, IMPORT_DONT, IMPORT_DONT)) {
			spdlog::error("[batch] could not import {}", std::string(import.ToUTF8()));
			return 4;
		}
		spdlog::info("[batch] imported {}, now {} tiles", std::string(import.ToUTF8()), map.getTileCount());
	}

	IOMapOTBM saver(map.getVersion());
	int32_t lastDone = -1;
	const bool exported = saver.saveCyclopediaMapData(
		map, FileName::DirName(m_cli_export_dir),
		[&lastDone](const int32_t done, const std::string &message) {
			if (done != lastDone) {
				lastDone = done;
				spdlog::info("[batch] export {}% {}", done, message);
				spdlog::default_logger()->flush();
			}
			return true;
		},
		2
	);
	for (const auto &warning : saver.getWarnings()) {
		spdlog::warn("[batch] {}", std::string(warning.ToUTF8()));
	}
	editor.release(); // the process exits next; destroying millions of tiles only costs time
	spdlog::info("[batch] cyclopedia export {}", exported ? "completed" : "failed");
	return exported ? 0 : 5;
}

void Application::RunCommandLineExport() {
	if (m_cli_export_cyclopedia) {
		const int exitCode = RunCyclopediaExport();
		spdlog::default_logger()->flush();
		// Leave without freeing the map tile by tile, which only costs time on a large world
		std::quick_exit(exitCode);
	}

	m_cli_exit_code = 1;
	if (!g_gui.LoadMap(FileName(m_file_to_open)) || !g_gui.IsEditorOpen() || !g_gui.GetCurrentEditor()->isMapOpened()) {
		spdlog::error("Static house export: could not open {}", nstr(m_file_to_open));
	} else {
		FileName directory;
		directory.AssignDir(m_cli_export_dir);

		IOMapOTBM mapsaver(g_gui.GetCurrentMap().getVersion());
		const bool exportOk = mapsaver.saveStaticData(g_gui.GetCurrentMap(), directory, m_cli_export_houses);
		const IOMapOTBM::StaticHouseExportReport &report = mapsaver.getLastStaticHouseExportReport();

		spdlog::info("Static house export {}: {} houses on map, staticdata {} final, staticmapdata {}/{} generated", exportOk ? "completed" : "failed", report.mapHousesTotal, report.staticDataFinalHouses, report.staticMapGeneratedHouses, report.staticMapAttemptedHouses);
		if (!report.staticDataFileName.empty()) {
			spdlog::info("staticdata file: {}", report.staticDataFileName);
		}
		if (!report.staticMapDataFileName.empty()) {
			spdlog::info("staticmapdata file: {}", report.staticMapDataFileName);
		}
		for (const auto &house : report.failedStaticMapHouses) {
			spdlog::warn("staticmapdata build failed: {}", house);
		}
		for (const auto &error : report.errors) {
			spdlog::error("{}", error);
		}

		if (exportOk) {
			m_cli_exit_code = report.errors.empty() && report.failedStaticMapHouses.empty() ? 0 : 3;
		}
	}

	g_gui.CloseAllEditors();
	g_gui.root->Destroy();
}

bool Application::ParseCommandLineMap(wxString &fileName) {
	if (argc == 2) {
		fileName = wxString(argv[1]);
		return true;
	}
	return false;
}

MainFrame::MainFrame(const wxString &title, const wxPoint &pos, const wxSize &size) :
	wxFrame((wxFrame*)nullptr, -1, title, pos, size, wxDEFAULT_FRAME_STYLE) {
	// Receive idle events
	SetExtraStyle(wxWS_EX_PROCESS_IDLE);

#if wxCHECK_VERSION(3, 1, 0) // 3.1.0 or higher
	// Make sure ShowFullScreen() uses the full screen API on macOS
	EnableFullScreenView(true);
#endif

	// Creates the file-dropdown menu
	menu_bar = newd MainMenuBar(this);
	wxArrayString warnings;
	wxString error;

	wxFileName filename;
	filename.Assign(g_gui.getFoundDataDirectory() + "menubar.xml");
	if (!filename.FileExists()) {
		filename = FileName(GUI::GetDataDirectory() + "menubar.xml");
	}

	if (!menu_bar->Load(filename, warnings, error)) {
		wxLogError(wxString() + "Could not load menubar.xml, editor will NOT be able to show its menu.\n");
	}

	wxStatusBar* statusbar = CreateStatusBar();
	statusbar->SetFieldsCount(4);
	SetStatusText(wxString("Welcome to ") << __W_RME_APPLICATION_NAME__ << " " << __W_RME_VERSION__);

	// Le sizer
	g_gui.aui_manager = newd wxAuiManager(this);
	g_gui.tabbook = newd MapTabbook(this, wxID_ANY);

	tool_bar = newd MainToolBar(this, g_gui.aui_manager);

	g_gui.aui_manager->AddPane(g_gui.tabbook, wxAuiPaneInfo().CenterPane().Floatable(false).CloseButton(false).PaneBorder(false));
	g_gui.aui_manager->Update();

	UpdateMenubar();
}

MainFrame::~MainFrame() = default;

void MainFrame::OnIdle(wxIdleEvent &event) {
	LuaAPI::freeUnusedTiles();
}

#ifdef _USE_UPDATER_
void MainFrame::OnUpdateReceived(wxCommandEvent &event) {
	std::string data = *(std::string*)event.GetClientData();
	delete (std::string*)event.GetClientData();
	size_t first_colon = data.find(':');
	size_t second_colon = data.find(':', first_colon + 1);

	if (first_colon == std::string::npos || second_colon == std::string::npos) {
		return;
	}

	std::string update = data.substr(0, first_colon);
	std::string verstr = data.substr(first_colon + 1, second_colon - first_colon - 1);
	std::string url = (second_colon == data.size() ? "" : data.substr(second_colon + 1));

	if (update == "yes") {
		int ret = g_gui.PopupDialog(
			"Update Notice",
			wxString("There is a newd update available (") << wxstr(verstr) << "). Do you want to go to the website and download it?",
			wxYES | wxNO,
			"I don't want any update notices",
			Config::AUTOCHECK_FOR_UPDATES
		);
		if (ret == wxID_YES) {
			::wxLaunchDefaultBrowser(wxstr(url), wxBROWSER_NEW_WINDOW);
		}
	}
}
#endif

void MainFrame::OnUpdateMenus(wxCommandEvent &) {
	UpdateMenubar();
	g_gui.UpdateMinimap(true);
	g_gui.UpdateTitle();
}

void MainFrame::OnUpdateActions(wxCommandEvent &) {
	tool_bar->UpdateButtons();
	g_gui.RefreshActions();
}

#ifdef __WINDOWS__
bool MainFrame::MSWTranslateMessage(WXMSG* msg) {
	if (g_gui.AreHotkeysEnabled()) {
		if (wxFrame::MSWTranslateMessage(msg)) {
			return true;
		}
	} else {
		if (wxWindow::MSWTranslateMessage(msg)) {
			return true;
		}
	}
	return false;
}
#endif

void MainFrame::UpdateMenubar() {
	menu_bar->Update();
	tool_bar->UpdateButtons();
}

bool MainFrame::DoQueryClose() {
	Editor* editor = g_gui.GetCurrentEditor();
	if (editor) {
		if (editor->IsLive()) {
			long ret = g_gui.PopupDialog(
				"Must Close Server",
				wxString("You are currently connected to a live server, to close this map the connection must be severed."),
				wxOK | wxCANCEL
			);
			if (ret == wxID_OK) {
				editor->CloseLiveServer();
			} else {
				return false;
			}
		}
	}
	return true;
}

bool MainFrame::DoQuerySaveTileset(bool doclose) {
	if (!g_materials.needSave()) {
		// skip dialog when there is nothing to save
		return true;
	}

	long ret = g_gui.PopupDialog(
		"Export tileset",
		"Do you want to export your tileset changes before exiting?",
		wxYES | wxNO | wxCANCEL
	);

	if (ret == wxID_NO) {
		// "no" - exit without saving
		return true;
	} else if (ret == wxID_CANCEL) {
		// "cancel" - just close the dialog
		return false;
	}

	// "yes" button was pressed, open tileset exporting dialog
	if (g_gui.GetCurrentEditor()) {
		ExportTilesetsWindow dlg(this, *g_gui.GetCurrentEditor());
		dlg.ShowModal();
	}

	return !g_materials.needSave();
}

bool MainFrame::DoQuerySave(bool doclose, bool checkTileset) {
	if (!g_gui.IsEditorOpen()) {
		return true;
	}

	if (checkTileset && !DoQuerySaveTileset()) {
		return false;
	}

	Editor &editor = *g_gui.GetCurrentEditor();
	if (editor.IsLiveClient()) {
		long ret = g_gui.PopupDialog(
			"Disconnect",
			"Do you want to disconnect?",
			wxYES | wxNO
		);

		if (ret != wxID_YES) {
			return false;
		}

		editor.CloseLiveServer();
		return DoQuerySave(doclose);
	} else if (editor.IsLiveServer()) {
		long ret = g_gui.PopupDialog(
			"Shutdown",
			"Do you want to shut down the server? (any clients will be disconnected)",
			wxYES | wxNO
		);

		if (ret != wxID_YES) {
			return false;
		}

		editor.CloseLiveServer();
		return DoQuerySave(doclose);
	} else if (g_gui.ShouldSave()) {
		long ret = g_gui.PopupDialog(
			"Save changes",
			"Do you want to save your changes to \"" + wxstr(g_gui.GetCurrentMap().getName()) + "\"?",
			wxYES | wxNO | wxCANCEL
		);

		if (ret == wxID_YES) {
			// Keep the map open when the save failed, so its unsaved edits are not lost
			if (g_gui.GetCurrentMap().hasFile()) {
				if (!g_gui.SaveCurrentMap(true)) {
					return false;
				}
			} else {
				wxFileDialog file(this, "Save...", "", "", "*.otbm", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
				int32_t result = file.ShowModal();
				if (result == wxID_OK) {
					if (!g_gui.SaveCurrentMap(file.GetPath(), true)) {
						return false;
					}
				} else {
					return false;
				}
			}
		} else if (ret == wxID_CANCEL) {
			return false;
		}
	}

	if (doclose) {
		UnnamedRenderingLock();
		g_gui.CloseCurrentEditor();
	}

	return true;
}

void MainFrame::ShowMissingMonsters() {
	wxArrayString missingMonsters = g_monsters.getMissingMonsterNames();

	if (!missingMonsters.IsEmpty()) {
		wxString missingMonstersStr = "Missing Monsters:\n" + wxJoin(missingMonsters, '\n');
		g_gui.ShowTextBox(this, "Missing Monsters", missingMonstersStr);
	}
}

void MainFrame::ShowMissingNpcs() {
	wxArrayString missingNpcs = g_npcs.getMissingNpcNames();

	if (!missingNpcs.IsEmpty()) {
		wxString missingNpcsStr = "Missing NPCs:\n" + wxJoin(missingNpcs, '\n');
		g_gui.ShowTextBox(this, "Missing NPCs", missingNpcsStr);
	}
}

namespace {
	template <typename Database>
	void loadMissingCreatures(Database &database, const wxString &directory) {
		if (!database.hasMissing() || directory.empty() || !wxDir::Exists(directory)) {
			return;
		}

		wxString error;
		wxArrayString warnings;
		if (!database.loadFromDirectory(directory, error, warnings)) {
			wxLogWarning("%s", error);
		}
		for (const auto &warning : warnings) {
			wxLogWarning("%s", warning);
		}
	}
}

bool MainFrame::DoQueryImportCreatures(const FileName &mapFile) {
	if (!g_monsters.hasMissing() && !g_npcs.hasMissing()) {
		g_gui.RefreshPalettes();
		return true;
	}

	const CreatureDirectories found = findCreatureDirectories(mapFile);
	adoptCreatureDirectories(found);

	{
		ScopedLoadingBar loadingBar("Searching for monsters and NPCs...");

		const wxString monstersLuaDir = wxstr(g_settings.getString(Config::MONSTERS_LUA_DIRECTORY));
		const wxString npcsLuaDir = wxstr(g_settings.getString(Config::NPCS_LUA_DIRECTORY));
		loadMissingCreatures(g_monsters, monstersLuaDir);
		loadMissingCreatures(g_npcs, npcsLuaDir);

		// The configured folders can belong to another datapack than this map
		if (found.monsters != monstersLuaDir) {
			loadMissingCreatures(g_monsters, found.monsters);
		}
		if (found.npcs != npcsLuaDir) {
			loadMissingCreatures(g_npcs, found.npcs);
		}
	}

	if (g_monsters.hasMissing() || g_npcs.hasMissing()) {
		long ret = g_gui.PopupDialog("Missing creatures", "The monsters and NPCs of this map were not found automatically. Would you like to search for their Lua directories?", wxYES | wxNO);
		if (ret == wxID_YES) {
			PreferencesWindow dialog(g_gui.root);
			dialog.getBookCtrl().SetSelection(4);
			dialog.ShowModal();
		}
	}

	ShowMissingMonsters();
	ShowMissingNpcs();

	g_gui.RefreshPalettes();
	return true;
}

void MainFrame::UpdateFloorMenu() {
	menu_bar->UpdateFloorMenu();
}

void MainFrame::UpdateIndicatorsMenu() {
	menu_bar->UpdateIndicatorsMenu();
}

bool MainFrame::LoadMap(FileName name) {
	return g_gui.LoadMap(name);
}

void MainFrame::OnExit(wxCloseEvent &event) {
	if (!DoQuerySaveTileset()) {
		if (event.CanVeto()) {
			event.Veto();
			return;
		}
	}

	std::set<Map*> prompted;
	bool all_answered = true;
	for (int i = 0; i < g_gui.tabbook->GetTabCount(); ++i) {
		auto* mapTab = dynamic_cast<MapTab*>(g_gui.tabbook->GetTab(i));
		if (!mapTab || !mapTab->GetMap() || !mapTab->GetMap()->hasChanged()
			|| prompted.contains(mapTab->GetMap())) {
			continue;
		}
		prompted.insert(mapTab->GetMap());
		g_gui.tabbook->SetFocusedTab(i);
		if (!DoQuerySave(false, false)) {
			if (event.CanVeto()) {
				event.Veto();
				return;
			}
			all_answered = false;
			break;
		}
	}

	// Keep the recovery copies when the system closes the editor before the
	// user answered for every map
	g_autosave.Shutdown(all_answered);

	g_gui.SaveHotkeys();
	g_gui.SavePerspective();
	g_gui.root->SaveRecentFiles();
	ClientAssets::save();
	g_settings.save(true);
	wxGetApp().ShutdownServices();
	exit(0);
}

void MainFrame::AddRecentFile(const FileName &file) {
	menu_bar->AddRecentFile(file);
}

void MainFrame::LoadRecentFiles() {
	menu_bar->LoadRecentFiles();
}

void MainFrame::SaveRecentFiles() {
	menu_bar->SaveRecentFiles();
}

std::vector<wxString> MainFrame::GetRecentFiles() {
	return menu_bar->GetRecentFiles();
}

void MainFrame::PrepareDC(wxDC &dc) {
	dc.SetLogicalOrigin(0, 0);
	dc.SetAxisOrientation(1, 0);
	dc.SetUserScale(1.0, 1.0);
	dc.SetMapMode(wxMM_TEXT);
}

#ifdef RME_CMAKE_BUILD
// CMake builds use the console subsystem, so provide main without letting
// wxIMPLEMENT_APP generate a second wx entrypoint.
	#ifdef _MSC_VER
// wmain gets the command line as wide text. A narrow argv holds it in the ANSI code page,
// which loses characters such as "ł" or "Д" from the path of the map to open.
int wmain(int argc, wchar_t** argv) {
	return wxEntry(argc, argv);
}
	#else
int main(int argc, char** argv) {
	return wxEntry(argc, argv);
}
	#endif
#endif
