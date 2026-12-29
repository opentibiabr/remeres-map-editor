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

#include "settings.h"
#include "brush.h"
#include "gui.h"
#include "palette_monster.h"
#include "monster_brush.h"
#include "spawn_monster_brush.h"
#include "materials.h"
#include "monsters.h"
#include "items.h"

#include <wx/renderer.h>

#include <algorithm>

// ============================================================================
// Monster list box

MonsterListBox::MonsterListBox(wxWindow* parent, wxWindowID id, const std::vector<MonsterBrush*> &ticked, int bestRows) :
	wxVListBox(parent, id, wxDefaultPosition, wxDefaultSize, wxLB_SINGLE | wxBORDER_THEME),
	ticked(ticked),
	bestRows(bestRows) {
	SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOX));
	Bind(wxEVT_LEFT_DOWN, &MonsterListBox::OnMouseClick, this);
	Bind(wxEVT_LEFT_DCLICK, &MonsterListBox::OnMouseClick, this);
	Bind(wxEVT_KEY_DOWN, &MonsterListBox::OnKeyDown, this);
}

void MonsterListBox::SetMonsters(std::vector<MonsterBrush*> newMonsters) {
	monsters = std::move(newMonsters);
	SetItemCount(monsters.size());
	SetSelection(wxNOT_FOUND);
	Refresh();
}

MonsterBrush* MonsterListBox::GetMonster(size_t index) const {
	return index < monsters.size() ? monsters[index] : nullptr;
}

int MonsterListBox::FindMonster(const MonsterBrush* brush) const {
	const auto it = std::ranges::find(monsters, brush);
	return it != monsters.end() ? static_cast<int>(std::distance(monsters.begin(), it)) : wxNOT_FOUND;
}

int MonsterListBox::FindMonster(const wxString &name) const {
	const auto it = std::ranges::find_if(monsters, [&name](const MonsterBrush* brush) {
		return wxstr(brush->getName()) == name;
	});
	return it != monsters.end() ? static_cast<int>(std::distance(monsters.begin(), it)) : wxNOT_FOUND;
}

bool MonsterListBox::IsTicked(const MonsterBrush* brush) const {
	return std::ranges::find(ticked, brush) != ticked.end();
}

wxRect MonsterListBox::GetCheckBoxRect(const wxRect &rowRect) const {
	const wxSize size = wxRendererNative::Get().GetCheckBoxSize(const_cast<MonsterListBox*>(this));
	return wxRect(rowRect.GetX() + FromDIP(4), rowRect.GetY() + (rowRect.GetHeight() - size.GetHeight()) / 2, size.GetWidth(), size.GetHeight());
}

void MonsterListBox::DrawMonsterSprite(wxDC &dc, const MonsterBrush* brush, int x, int y) {
	const MonsterType* type = brush->getType();
	if (!type) {
		return;
	}

	GameSprite* sprite = nullptr;
	if (type->outfit.lookItem != 0) {
		sprite = g_items.getItemType(type->outfit.lookItem).sprite;
	} else {
		auto lookType = type->outfit.lookType;
		if (lookType == 0) {
			lookType = 197; // This looktype is a tribute to our beloved Carl-bot from OpenTibiaBR Discord.
		}
		sprite = g_gui.gfx.getCreatureSprite(lookType);
	}

	if (sprite) {
		sprite->DrawTo(&dc, SPRITE_SIZE_32x32, x, y, 32, 32);
	}
}

void MonsterListBox::OnDrawItem(wxDC &dc, const wxRect &rect, size_t index) const {
	const MonsterBrush* brush = GetMonster(index);
	if (!brush) {
		return;
	}

	const wxRect checkBoxRect = GetCheckBoxRect(rect);
	wxRendererNative::Get().DrawCheckBox(const_cast<MonsterListBox*>(this), dc, checkBoxRect, IsTicked(brush) ? wxCONTROL_CHECKED : wxCONTROL_NONE);

	const int spriteX = checkBoxRect.GetRight() + 1 + FromDIP(4);
	DrawMonsterSprite(dc, brush, spriteX, rect.GetY() + (rect.GetHeight() - 32) / 2);

	dc.SetFont(GetFont());
	dc.SetTextForeground(wxSystemSettings::GetColour(IsSelected(index) ? wxSYS_COLOUR_LISTBOXHIGHLIGHTTEXT : wxSYS_COLOUR_LISTBOXTEXT));
	dc.DrawText(wxstr(brush->getName()), spriteX + 32 + FromDIP(4), rect.GetY() + (rect.GetHeight() - dc.GetCharHeight()) / 2);
}

void MonsterListBox::OnDrawBackground(wxDC &dc, const wxRect &rect, size_t index) const {
	// Keep the selection highlight off the tick box, so the box stays readable on a selected row
	wxRect highlightRect = rect;
	const int checkBoxRight = GetCheckBoxRect(rect).GetRight() + 1 + FromDIP(2);
	highlightRect.SetLeft(checkBoxRight);
	wxVListBox::OnDrawBackground(dc, highlightRect, index);
}

wxCoord MonsterListBox::OnMeasureItem(size_t index) const {
	return std::max(32, GetCharHeight()) + 2;
}

wxSize MonsterListBox::DoGetBestClientSize() const {
	// Keep the list from asking for the width of its longest name, the palette can be narrow
	return wxSize(FromDIP(100), bestRows * OnMeasureItem(0));
}

void MonsterListBox::OnMouseClick(wxMouseEvent &event) {
	const int index = VirtualHitTest(event.GetY());
	if (index != wxNOT_FOUND && event.GetX() <= GetCheckBoxRect(GetItemRect(index)).GetRight() + FromDIP(4)) {
		// A click on the tick box only changes the tick, it does not select the row.
		// A double click counts as a second click, unless the first one removed the row under the mouse.
		const MonsterBrush* brush = GetMonster(index);
		if (event.GetEventType() == wxEVT_LEFT_DOWN || brush == last_clicked) {
			SetFocus();
			SendTickEvent(index);
		}
		last_clicked = brush;
		return;
	}
	last_clicked = nullptr;
	event.Skip();
}

void MonsterListBox::OnKeyDown(wxKeyEvent &event) {
	const int selection = GetSelection();
	switch (event.GetKeyCode()) {
		case WXK_SPACE:
			if (selection != wxNOT_FOUND) {
				SendTickEvent(selection);
				return;
			}
			break;
		case WXK_DELETE:
		case WXK_BACK:
			if (selection != wxNOT_FOUND && IsTicked(GetMonster(selection))) {
				SendTickEvent(selection);
				return;
			}
			break;
		default:
			break;
	}
	event.Skip();
}

void MonsterListBox::SendTickEvent(size_t index) {
	if (index >= monsters.size()) {
		return;
	}

	wxCommandEvent event(wxEVT_CHECKLISTBOX, GetId());
	event.SetEventObject(this);
	event.SetInt(static_cast<int>(index));
	ProcessWindowEvent(event);
}

// ============================================================================
// Monster palette

BEGIN_EVENT_TABLE(MonsterPalettePanel, PalettePanel)
EVT_CHOICE(PALETTE_MONSTER_TILESET_CHOICE, MonsterPalettePanel::OnTilesetChange)

EVT_LISTBOX(PALETTE_MONSTER_LISTBOX, MonsterPalettePanel::OnListBoxChange)
EVT_CHECKLISTBOX(PALETTE_MONSTER_LISTBOX, MonsterPalettePanel::OnListBoxCheck)
EVT_CHECKLISTBOX(PALETTE_MONSTER_TICKED_LISTBOX, MonsterPalettePanel::OnTickedListCheck)
EVT_LISTBOX_DCLICK(PALETTE_MONSTER_TICKED_LISTBOX, MonsterPalettePanel::OnTickedListCheck)
EVT_BUTTON(PALETTE_MONSTER_UNTICK_ALL, MonsterPalettePanel::OnClickUntickAll)

EVT_TOGGLEBUTTON(PALETTE_MONSTER_BRUSH_BUTTON, MonsterPalettePanel::OnClickMonsterBrushButton)
EVT_TOGGLEBUTTON(PALETTE_SPAWN_MONSTER_BRUSH_BUTTON, MonsterPalettePanel::OnClickSpawnMonsterBrushButton)

EVT_SPINCTRL(PALETTE_MONSTER_SPAWN_TIME, MonsterPalettePanel::OnChangeSpawnMonsterTime)
EVT_SPINCTRL(PALETTE_MONSTER_SPAWN_SIZE, MonsterPalettePanel::OnChangeSpawnMonsterSize)
EVT_SPINCTRL(PALETTE_MONSTER_DEFAULT_WEIGHT, MonsterPalettePanel::OnChangeDefaultMonsterWeight)
END_EVENT_TABLE()

MonsterPalettePanel::MonsterPalettePanel(wxWindow* parent, wxWindowID id) :
	PalettePanel(parent, id),
	handling_event(false) {

	wxSizer* topsizer = newd wxBoxSizer(wxVERTICAL);

	wxSizer* sidesizer = newd wxStaticBoxSizer(wxVERTICAL, this, "Monsters");
	tileset_choice = newd wxChoice(this, PALETTE_MONSTER_TILESET_CHOICE, wxDefaultPosition, wxDefaultSize, (int)0, (const wxString*)nullptr);
	tileset_choice->SetToolTip("Group of monsters to show in the list.");
	sidesizer->Add(tileset_choice, 0, wxEXPAND);

	wxSizer* monsterNameSizer = newd wxBoxSizer(wxHORIZONTAL);
	monster_name_text = newd wxTextCtrl(this, PALETTE_MONSTER_SEARCH, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
	monster_name_text->SetHint("Search name");
	monster_name_text->SetToolTip("Type part of a monster name and press Enter to filter the list.\nClear it and press Enter to show the whole group again.");
	monster_name_text->Bind(wxEVT_SET_FOCUS, &MonsterPalettePanel::OnSetFocus, this);
	monster_name_text->Bind(wxEVT_KILL_FOCUS, &MonsterPalettePanel::OnKillFocus, this);
	monster_name_text->Bind(wxEVT_TEXT_ENTER, &MonsterPalettePanel::OnChangeMonsterNameSearch, this);

	monster_search_button = newd wxButton(this, wxID_ANY, "Search", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	monster_search_button->SetToolTip("Filter the list by the name typed on the left.");
	monster_search_button->Bind(wxEVT_BUTTON, &MonsterPalettePanel::OnChangeMonsterNameSearch, this);

	monsterNameSizer->Add(monster_name_text, 1, wxEXPAND);
	monsterNameSizer->Add(monster_search_button, 0, wxEXPAND | wxLEFT, FromDIP(4));
	sidesizer->Add(monsterNameSizer, 0, wxEXPAND | wxTOP, FromDIP(4));

	monster_list = newd MonsterListBox(this, PALETTE_MONSTER_LISTBOX, ticked_monsters, 4);
	monster_list->SetToolTip("Click a monster to place it with Place Monster.\nTick its box (or select it and press Space) to add it to the monsters Place Spawn uses.");
	sidesizer->Add(monster_list, 1, wxEXPAND | wxTOP, FromDIP(4));
	topsizer->Add(sidesizer, 1, wxEXPAND);

	// Monsters ticked for the spawn brush
	ticked_sizer = newd wxStaticBoxSizer(wxVERTICAL, this, "Ticked (0)");
	ticked_list = newd MonsterListBox(this, PALETTE_MONSTER_TICKED_LISTBOX, ticked_monsters, 3);
	ticked_list->SetToolTip("Monsters Place Spawn picks from, in the order you ticked them.\nUntick one, double-click it or press Delete to remove it.");
	ticked_sizer->Add(ticked_list, 0, wxEXPAND);
	untick_all_button = newd wxButton(this, PALETTE_MONSTER_UNTICK_ALL, "Untick all");
	untick_all_button->SetToolTip("Untick every monster.");
	untick_all_button->Enable(false);
	ticked_sizer->Add(untick_all_button, 0, wxALIGN_RIGHT | wxTOP, FromDIP(4));
	topsizer->Add(ticked_sizer, 0, wxEXPAND);

	// Brush selection
	sidesizer = newd wxStaticBoxSizer(wxVERTICAL, this, "Brushes");

	// Spin controls on GTK hide their +/- buttons when they are narrower than they need to be
	const auto setSpinMinSize = [](wxSpinCtrl* spin) {
		spin->SetMinSize(spin->GetBestSize());
	};
	const auto addField = [this](wxFlexGridSizer* grid, const wxString &label, wxWindow* control, const wxString &tooltip) {
		wxStaticText* text = newd wxStaticText(this, wxID_ANY, label);
		text->SetToolTip(tooltip);
		control->SetToolTip(tooltip);
		grid->Add(text, 0, wxALIGN_CENTER_VERTICAL);
		grid->Add(control, 1, wxEXPAND);
	};

	// Label and field side by side; OnSize puts each label above its field when the palette is too narrow
	wxFlexGridSizer* grid = field_grid = newd wxFlexGridSizer(2, FromDIP(4), FromDIP(8));
	grid->AddGrowableCol(1);

	monster_spawntime_spin = newd wxSpinCtrl(this, PALETTE_MONSTER_SPAWN_TIME, i2ws(g_settings.getInteger(Config::DEFAULT_SPAWN_MONSTER_TIME)), wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 86400, g_settings.getInteger(Config::DEFAULT_SPAWN_MONSTER_TIME));
	setSpinMinSize(monster_spawntime_spin);
	addField(grid, "Spawn time", monster_spawntime_spin, "Seconds before a killed monster respawns.\nAlso used for monsters placed with Place Monster.");

	spawn_monster_size_spin = newd wxSpinCtrl(this, PALETTE_MONSTER_SPAWN_SIZE, i2ws(1), wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, g_settings.getInteger(Config::MAX_SPAWN_MONSTER_RADIUS), g_settings.getInteger(Config::CURRENT_SPAWN_MONSTER_RADIUS));
	setSpinMinSize(spawn_monster_size_spin);
	addField(grid, "Spawn size", spawn_monster_size_spin, "Spawn radius in tiles: 1 covers 3x3 tiles, 2 covers 5x5, and so on.");

	monster_spawndensity_spin = newd wxSpinCtrl(this, PALETTE_MONSTER_SPAWN_DENSITY, i2ws(g_settings.getInteger(Config::SPAWN_MONSTER_DENSITY)), wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 100, g_settings.getInteger(Config::SPAWN_MONSTER_DENSITY));
	setSpinMinSize(monster_spawndensity_spin);
	addField(grid, "Spawn density %", monster_spawndensity_spin, "Share of the tiles in the spawn's square that get a monster when you place a spawn with Place Spawn.\nEach of those tiles gets one random monster from the ticked ones; tiles without ground are skipped.\nWith nothing ticked, Place Spawn places an empty spawn.");

	monsterDefaultWeight = newd wxSpinCtrl(this, PALETTE_MONSTER_DEFAULT_WEIGHT, i2ws(g_settings.getInteger(Config::MONSTER_DEFAULT_WEIGHT)), wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 100, g_settings.getInteger(Config::MONSTER_DEFAULT_WEIGHT));
	setSpinMinSize(monsterDefaultWeight);
	addField(grid, "Default weight %", monsterDefaultWeight, "Weight given to monsters you place, and to monsters loaded without a weight.\nIt only matters when several monsters stand on the same tile of a spawn: at each respawn the server picks one of them, each with a chance of its weight divided by the sum of their weights.");

	sidesizer->Add(grid, 0, wxEXPAND);

	monster_brush_button = newd wxToggleButton(this, PALETTE_MONSTER_BRUSH_BUTTON, "Place Monster");
	monster_brush_button->SetToolTip("Place the selected monster on the map.\nIf the tile is not inside a spawn, a spawn of size 1 is added around it.");
	spawn_monster_brush_button = newd wxToggleButton(this, PALETTE_SPAWN_MONSTER_BRUSH_BUTTON, "Place Spawn");
	spawn_monster_brush_button->SetToolTip("Place a spawn of the chosen size, filled with ticked monsters by Spawn density.");

	// Both buttons get the same width; OnSize puts them on two rows when the palette is too narrow for one
	brush_button_sizer = newd wxGridSizer(0, 2, FromDIP(4), FromDIP(4));
	brush_button_sizer->Add(monster_brush_button, 0, wxEXPAND);
	brush_button_sizer->Add(spawn_monster_brush_button, 0, wxEXPAND);
	sidesizer->Add(brush_button_sizer, 0, wxEXPAND | wxTOP, FromDIP(6));

	topsizer->Add(sidesizer, 0, wxEXPAND);
	SetSizerAndFit(topsizer);
	Bind(wxEVT_SIZE, &MonsterPalettePanel::OnSize, this);

	OnUpdate();
}

MonsterPalettePanel::~MonsterPalettePanel() {
	monster_name_text->Unbind(wxEVT_SET_FOCUS, &MonsterPalettePanel::OnSetFocus, this);
	monster_name_text->Unbind(wxEVT_KILL_FOCUS, &MonsterPalettePanel::OnKillFocus, this);
	monster_name_text->Unbind(wxEVT_TEXT_ENTER, &MonsterPalettePanel::OnChangeMonsterNameSearch, this);
}

PaletteType MonsterPalettePanel::GetType() const {
	return TILESET_MONSTER;
}

void MonsterPalettePanel::SelectFirstBrush() {
	SelectMonsterBrush();
}

Brush* MonsterPalettePanel::GetSelectedBrush() const {
	if (monster_brush_button->GetValue()) {
		if (monster_list->GetMonsterCount() == 0) {
			return nullptr;
		}
		const int selection = monster_list->GetSelection();
		MonsterBrush* brush = monster_list->GetMonster(selection != wxNOT_FOUND ? selection : 0);
		if (brush) {
			g_gui.SetSpawnMonsterTime(monster_spawntime_spin->GetValue());
			return brush;
		}
	} else if (spawn_monster_brush_button->GetValue()) {
		g_settings.setInteger(Config::CURRENT_SPAWN_MONSTER_RADIUS, spawn_monster_size_spin->GetValue());
		g_settings.setInteger(Config::DEFAULT_SPAWN_MONSTER_TIME, monster_spawntime_spin->GetValue());
		g_settings.setInteger(Config::SPAWN_MONSTER_DENSITY, monster_spawndensity_spin->GetValue());
		std::vector<MonsterBrush*> monsters = ticked_monsters;
		g_gui.spawn_brush->setMonsters(monsters);
		return g_gui.spawn_brush;
	}
	return nullptr;
}

bool MonsterPalettePanel::SelectBrush(const Brush* whatbrush) {
	if (!whatbrush) {
		return false;
	}

	if (whatbrush->isMonster()) {
		int current_index = tileset_choice->GetSelection();
		if (current_index != wxNOT_FOUND) {
			const TilesetCategory* tsc = reinterpret_cast<const TilesetCategory*>(tileset_choice->GetClientData(current_index));
			// Select first house
			for (BrushVector::const_iterator iter = tsc->brushlist.begin(); iter != tsc->brushlist.end(); ++iter) {
				if (*iter == whatbrush) {
					if (monster_list->FindMonster(static_cast<const MonsterBrush*>(whatbrush)) == wxNOT_FOUND) {
						// Hidden by the name search, show the whole tileset again
						SelectTileset(current_index);
					}
					SelectMonster(whatbrush->getName());
					return true;
				}
			}
		}
		// Not in the current display, search the hidden one's
		for (size_t i = 0; i < tileset_choice->GetCount(); ++i) {
			if (current_index != (int)i) {
				const TilesetCategory* tsc = reinterpret_cast<const TilesetCategory*>(tileset_choice->GetClientData(i));
				for (BrushVector::const_iterator iter = tsc->brushlist.begin();
					 iter != tsc->brushlist.end();
					 ++iter) {
					if (*iter == whatbrush) {
						SelectTileset(i);
						SelectMonster(whatbrush->getName());
						return true;
					}
				}
			}
		}
	} else if (whatbrush->isSpawnMonster()) {
		SelectSpawnBrush();
		return true;
	}
	return false;
}

int MonsterPalettePanel::GetSelectedBrushSize() const {
	return spawn_monster_size_spin->GetValue();
}

void MonsterPalettePanel::OnUpdate() {
	tileset_choice->Clear();
	g_materials.createOtherTileset();

	// Collect entries with TILESET_MONSTER
	std::vector<std::pair<wxString, TilesetCategory*>> entries;
	TilesetCategory* allCategory = nullptr;

	for (auto iter = g_materials.tilesets.begin(); iter != g_materials.tilesets.end(); ++iter) {
		auto tsc = iter->second->getCategory(TILESET_MONSTER);
		if (iter->second->name == "Others") {
			if (!tsc) {
				auto ts = iter->second;
				tsc = ts->getCategory(TILESET_MONSTER);
			}
			allCategory = tsc;
		} else if (tsc && tsc->size() > 0) {
			entries.push_back({ wxstr(iter->second->name), tsc });
		}
	}

	// Sort alphabetically
	std::ranges::sort(entries, [](const auto &a, const auto &b) {
		return a.first.CmpNoCase(b.first) < 0;
	});

	// "All" first
	if (allCategory) {
		tileset_choice->Append("All", allCategory);
	}

	// Then the rest alphabetically
	for (auto &entry : entries) {
		tileset_choice->Append(entry.first, entry.second);
	}

	// Forget ticked monsters that are no longer listed anywhere
	std::erase_if(ticked_monsters, [&](const MonsterBrush* ticked) {
		for (size_t i = 0; i < tileset_choice->GetCount(); ++i) {
			const auto tsc = reinterpret_cast<const TilesetCategory*>(tileset_choice->GetClientData(i));
			if (tsc && std::ranges::find(tsc->brushlist, ticked) != tsc->brushlist.end()) {
				return false;
			}
		}
		return true;
	});
	UpdateTicked();

	SelectTileset(0);
}

void MonsterPalettePanel::OnUpdateBrushSize(BrushShape shape, int size) {
	return spawn_monster_size_spin->SetValue(size);
}

void MonsterPalettePanel::OnSwitchIn() {
	g_gui.ActivatePalette(GetParentPalette());
	g_gui.SetBrushSize(spawn_monster_size_spin->GetValue());
}

void MonsterPalettePanel::SelectTileset(size_t index) {
	ASSERT(tileset_choice->GetCount() >= index);

	if (tileset_choice->GetCount() == 0) {
		// No tilesets :(
		monster_list->SetMonsters({});
		monster_brush_button->Enable(false);
	} else {
		tileset_choice->SetSelection(index);
		FillMonsterList(std::string());
		SelectMonster(0);
	}
}

void MonsterPalettePanel::FillMonsterList(const std::string &search) {
	std::vector<MonsterBrush*> monsters;

	const int index = tileset_choice->GetSelection();
	if (index != wxNOT_FOUND) {
		std::regex pattern;
		bool useRegex = !search.empty();
		if (useRegex) {
			try {
				pattern = std::regex(search);
			} catch (const std::regex_error &) {
				// Not a valid pattern, match it as plain text
				useRegex = false;
			}
		}

		const auto tsc = reinterpret_cast<const TilesetCategory*>(tileset_choice->GetClientData(index));
		for (Brush* brush : tsc->brushlist) {
			if (!brush || !brush->isMonster()) {
				continue;
			}
			if (!search.empty()) {
				const std::string name = as_lower_str(brush->getName());
				if (useRegex ? !std::regex_search(name, pattern) : name.find(search) == std::string::npos) {
					continue;
				}
			}
			monsters.push_back(brush->asMonster());
		}
	}

	std::ranges::stable_sort(monsters, [](const MonsterBrush* a, const MonsterBrush* b) {
		return wxstr(a->getName()).CmpNoCase(wxstr(b->getName())) < 0;
	});
	monster_list->SetMonsters(std::move(monsters));
}

void MonsterPalettePanel::SelectMonster(size_t index) {
	// Save the old g_settings
	ASSERT(monster_list->GetMonsterCount() >= index);

	if (monster_list->GetMonsterCount() > 0) {
		monster_list->SetSelection(index);
	}

	SelectMonsterBrush();
}

void MonsterPalettePanel::SelectMonster(std::string name) {
	if (monster_list->GetMonsterCount() > 0) {
		const int index = monster_list->FindMonster(wxstr(name));
		monster_list->SetSelection(index != wxNOT_FOUND ? index : 0);
	}

	SelectMonsterBrush();
}

void MonsterPalettePanel::ToggleTicked(MonsterBrush* brush) {
	if (!brush) {
		return;
	}

	const auto it = std::ranges::find(ticked_monsters, brush);
	const bool added = it == ticked_monsters.end();
	if (added) {
		ticked_monsters.push_back(brush);
	} else {
		ticked_monsters.erase(it);
	}

	UpdateTicked();
	if (added) {
		ticked_list->ScrollToRow(ticked_monsters.size() - 1);
	}
}

void MonsterPalettePanel::UpdateTicked() {
	ticked_list->SetMonsters(ticked_monsters);
	monster_list->Refresh();
	ticked_sizer->GetStaticBox()->SetLabel(wxString::Format("Ticked (%zu)", ticked_monsters.size()));
	untick_all_button->Enable(!ticked_monsters.empty());

	// Keep the spawn brush in step with the ticks while it is the current brush
	if (g_gui.spawn_brush && g_gui.GetCurrentBrush() == g_gui.spawn_brush) {
		std::vector<MonsterBrush*> monsters = ticked_monsters;
		g_gui.spawn_brush->setMonsters(monsters);
	}
}

void MonsterPalettePanel::SelectMonsterBrush() {
	if (monster_list->GetMonsterCount() > 0) {
		monster_brush_button->Enable(true);
		monster_brush_button->SetValue(true);
		spawn_monster_brush_button->SetValue(false);
	} else {
		monster_brush_button->Enable(false);
		SelectSpawnBrush();
	}
}

void MonsterPalettePanel::SelectSpawnBrush() {
	// g_gui.house_exit_brush->setHouse(house);
	monster_brush_button->SetValue(false);
	spawn_monster_brush_button->SetValue(true);
}

void MonsterPalettePanel::OnTilesetChange(wxCommandEvent &event) {
	SelectTileset(event.GetSelection());
	g_gui.ActivatePalette(GetParentPalette());
	g_gui.SelectBrush();
}

void MonsterPalettePanel::OnListBoxChange(wxCommandEvent &event) {
	SelectMonster(event.GetSelection());
	g_gui.ActivatePalette(GetParentPalette());
	g_gui.SelectBrush();
}

void MonsterPalettePanel::OnListBoxCheck(wxCommandEvent &event) {
	ToggleTicked(monster_list->GetMonster(event.GetInt()));
}

void MonsterPalettePanel::OnTickedListCheck(wxCommandEvent &event) {
	ToggleTicked(ticked_list->GetMonster(event.GetInt()));
}

void MonsterPalettePanel::OnClickUntickAll(wxCommandEvent &event) {
	ticked_monsters.clear();
	UpdateTicked();
}

void MonsterPalettePanel::OnClickMonsterBrushButton(wxCommandEvent &event) {
	SelectMonsterBrush();
	g_gui.ActivatePalette(GetParentPalette());
	g_gui.SelectBrush();
}

void MonsterPalettePanel::OnClickSpawnMonsterBrushButton(wxCommandEvent &event) {
	SelectSpawnBrush();
	g_gui.ActivatePalette(GetParentPalette());
	g_gui.SelectBrush();
}

void MonsterPalettePanel::OnChangeSpawnMonsterTime(wxSpinEvent &event) {
	g_gui.ActivatePalette(GetParentPalette());
	g_gui.SetSpawnMonsterTime(event.GetPosition());
}

void MonsterPalettePanel::OnChangeSpawnMonsterSize(wxSpinEvent &event) {
	if (!handling_event) {
		handling_event = true;
		g_gui.ActivatePalette(GetParentPalette());
		g_gui.SetBrushSize(event.GetPosition());
		handling_event = false;
	}
}

void MonsterPalettePanel::OnChangeDefaultMonsterWeight(wxSpinEvent &event) {
	g_settings.setInteger(Config::MONSTER_DEFAULT_WEIGHT, event.GetPosition());
}

void MonsterPalettePanel::OnSize(wxSizeEvent &event) {
	Layout();

	// The grid holds label, field, label, field...
	int labelWidth = 0;
	int fieldWidth = 0;
	size_t itemIndex = 0;
	for (const wxSizerItem* item : field_grid->GetChildren()) {
		int &width = itemIndex++ % 2 == 0 ? labelWidth : fieldWidth;
		width = std::max(width, item->GetMinSize().GetWidth());
	}
	const int fieldColumns = field_grid->GetSize().GetWidth() >= labelWidth + field_grid->GetHGap() + fieldWidth ? 2 : 1;
	if (field_grid->GetCols() != fieldColumns) {
		if (fieldColumns == 2) {
			field_grid->RemoveGrowableCol(0);
			field_grid->SetCols(2);
			field_grid->AddGrowableCol(1);
		} else {
			field_grid->RemoveGrowableCol(1);
			field_grid->SetCols(1);
			field_grid->AddGrowableCol(0);
		}
		Layout();
	}

	wxSize buttonSize = monster_brush_button->GetBestSize();
	buttonSize.IncTo(spawn_monster_brush_button->GetBestSize());
	const int columns = brush_button_sizer->GetSize().GetWidth() >= buttonSize.GetWidth() * 2 + brush_button_sizer->GetHGap() ? 2 : 1;
	if (brush_button_sizer->GetCols() != columns) {
		brush_button_sizer->SetCols(columns);
		Layout();
	}
}

void MonsterPalettePanel::OnSetFocus(wxFocusEvent &event) {
	g_gui.DisableHotkeys();
	event.Skip();
}

void MonsterPalettePanel::OnKillFocus(wxFocusEvent &event) {
	g_gui.EnableHotkeys();
	event.Skip();
}

void MonsterPalettePanel::OnChangeMonsterNameSearch(wxCommandEvent &event) {
	const auto monsterNameSearch = as_lower_str(monster_name_text->GetValue().ToStdString());

	const int index = tileset_choice->GetSelection();
	if (index == wxNOT_FOUND) {
		return;
	}

	if (monsterNameSearch.empty()) {
		SelectTileset(index);
		return;
	}

	// Keep the selected monster selected if it is still listed
	const int selection = monster_list->GetSelection();
	const MonsterBrush* selected = selection != wxNOT_FOUND ? monster_list->GetMonster(selection) : nullptr;

	FillMonsterList(monsterNameSearch);
	if (selected) {
		monster_list->SetSelection(monster_list->FindMonster(selected));
	}
	Update();
}
