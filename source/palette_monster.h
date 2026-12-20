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

#ifndef RME_TILESET_MONSTER_H_
#define RME_TILESET_MONSTER_H_

#include "palette_common.h"

class MonsterBrush;

// Lists monster brushes; each row shows a tick box, the monster's picture and its name.
// The list does not own the ticks: it shows the ones in the vector it is given and sends
// wxEVT_CHECKLISTBOX with the row index when the user clicks a tick box or presses Space.
class MonsterListBox : public wxVListBox {
public:
	MonsterListBox(wxWindow* parent, wxWindowID id, const std::vector<MonsterBrush*> &ticked, int bestRows);
	~MonsterListBox() final = default;

	void SetMonsters(std::vector<MonsterBrush*> newMonsters);
	MonsterBrush* GetMonster(size_t index) const;
	int FindMonster(const MonsterBrush* brush) const;
	int FindMonster(const wxString &name) const;
	size_t GetMonsterCount() const {
		return monsters.size();
	}

	void OnDrawItem(wxDC &dc, const wxRect &rect, size_t index) const override;
	void OnDrawBackground(wxDC &dc, const wxRect &rect, size_t index) const override;
	wxCoord OnMeasureItem(size_t index) const override;

protected:
	wxSize DoGetBestClientSize() const override;

	void OnMouseClick(wxMouseEvent &event);
	void OnKeyDown(wxKeyEvent &event);

	bool IsTicked(const MonsterBrush* brush) const;
	wxRect GetCheckBoxRect(const wxRect &rowRect) const;
	void SendTickEvent(size_t index);
	static void DrawMonsterSprite(wxDC &dc, const MonsterBrush* brush, int x, int y);

	std::vector<MonsterBrush*> monsters;
	const std::vector<MonsterBrush*> &ticked;
	const MonsterBrush* last_clicked = nullptr;
	int bestRows;
};

class MonsterPalettePanel : public PalettePanel {
public:
	MonsterPalettePanel(wxWindow* parent, wxWindowID id = wxID_ANY);
	virtual ~MonsterPalettePanel();

	PaletteType GetType() const;

	// Select the first brush
	void SelectFirstBrush();
	// Returns the currently selected brush (first brush if panel is not loaded)
	Brush* GetSelectedBrush() const;
	// Returns the currently selected brush size
	int GetSelectedBrushSize() const;
	// Select the brush in the parameter, this only changes the look of the panel
	bool SelectBrush(const Brush* whatbrush);

	// Updates the palette window to use the current brush size
	void OnUpdateBrushSize(BrushShape shape, int size);
	// Called when this page is displayed
	void OnSwitchIn();
	// Called sometimes?
	void OnUpdate();

protected:
	void SelectTileset(size_t index);
	void SelectMonster(size_t index);
	void SelectMonster(std::string name);
	// Fills the monster list from the selected tileset, keeping names that match the search
	void FillMonsterList(const std::string &search);
	// Adds the monster to the ticked monsters, or removes it if it is already there
	void ToggleTicked(MonsterBrush* brush);
	void UpdateTicked();

public:
	// Event handling
	void OnChangeSpawnMonsterTime(wxSpinEvent &event);
	void OnChangeSpawnMonsterSize(wxSpinEvent &event);
	void OnChangeDefaultMonsterWeight(wxSpinEvent &event);

	void OnTilesetChange(wxCommandEvent &event);
	void OnListBoxChange(wxCommandEvent &event);
	void OnListBoxCheck(wxCommandEvent &event);
	void OnTickedListCheck(wxCommandEvent &event);
	void OnClickUntickAll(wxCommandEvent &event);
	void OnClickMonsterBrushButton(wxCommandEvent &event);
	void OnClickSpawnMonsterBrushButton(wxCommandEvent &event);
	void OnSize(wxSizeEvent &event);
	void OnSetFocus(wxFocusEvent &event);
	void OnKillFocus(wxFocusEvent &event);
	void OnChangeMonsterNameSearch(wxCommandEvent &event);

protected:
	void SelectMonsterBrush();
	void SelectSpawnBrush();

	wxChoice* tileset_choice;
	wxTextCtrl* monster_name_text;
	wxButton* monster_search_button;
	MonsterListBox* monster_list;
	wxStaticBoxSizer* ticked_sizer;
	MonsterListBox* ticked_list;
	wxButton* untick_all_button;
	wxToggleButton* monster_brush_button;
	wxToggleButton* spawn_monster_brush_button;
	wxGridSizer* brush_button_sizer;
	wxFlexGridSizer* field_grid;
	wxSpinCtrl* monster_spawntime_spin;
	wxSpinCtrl* spawn_monster_size_spin;
	wxSpinCtrl* monster_spawndensity_spin;
	wxSpinCtrl* monsterDefaultWeight = nullptr;

	// Monsters used by the spawn brush, in the order they were ticked
	std::vector<MonsterBrush*> ticked_monsters;

	bool handling_event;

	DECLARE_EVENT_TABLE();
};

#endif
