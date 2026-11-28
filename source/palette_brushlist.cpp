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

#include "palette_brushlist.h"
#include "gui.h"
#include "brush.h"
#include "add_tileset_window.h"
#include "add_item_window.h"
#include "materials.h"
#include "monsters.h"
#include "npcs.h"

#include "sprites.h"

#include <wx/dcbuffer.h>

// ============================================================================
// Brush Palette Panel
// A common class for terrain/doodad/item/raw palette

BEGIN_EVENT_TABLE(BrushPalettePanel, PalettePanel)
EVT_BUTTON(wxID_ADD, BrushPalettePanel::OnClickAddItemToTileset)
EVT_BUTTON(wxID_NEW, BrushPalettePanel::OnClickAddTileset)
EVT_CHOICEBOOK_PAGE_CHANGING(wxID_ANY, BrushPalettePanel::OnSwitchingPage)
EVT_CHOICEBOOK_PAGE_CHANGED(wxID_ANY, BrushPalettePanel::OnPageChanged)
END_EVENT_TABLE()

BrushPalettePanel::BrushPalettePanel(wxWindow* parent, const TilesetContainer &tilesets, TilesetCategoryType category, wxWindowID id) :
	PalettePanel(parent, id),
	paletteType(category) {

	// Create the tileset panel
	const auto tsSizer = newd wxStaticBoxSizer(wxVERTICAL, this, "Tileset");
	choicebook = newd wxChoicebook(this, wxID_ANY, wxDefaultPosition, wxSize(180, 250));
	tsSizer->Add(choicebook, 1, wxEXPAND);
	sizer->Add(tsSizer, 1, wxEXPAND);

	if (g_settings.getBoolean(Config::SHOW_TILESET_EDITOR)) {
		AddTilesetEditor();
	}

	for (auto it = tilesets.begin(); it != tilesets.end(); ++it) {
		const auto tilesetCategory = it->second->getCategory(category);
		if (tilesetCategory && !tilesetCategory->brushlist.empty()) {
			const auto panel = newd BrushPanel(choicebook, tilesetCategory);
			choicebook->AddPage(panel, wxstr(it->second->name));
		}
	}

	SetSizerAndFit(sizer);
}

void BrushPalettePanel::AddTilesetEditor() {
	const auto tmpsizer = newd wxBoxSizer(wxHORIZONTAL);
	const auto buttonAddTileset = newd wxButton(this, wxID_NEW, "Add new Tileset");
	tmpsizer->Add(buttonAddTileset, wxSizerFlags(0).Center());

	const auto buttonAddItemToTileset = newd wxButton(this, wxID_ADD, "Add new Item");
	tmpsizer->Add(buttonAddItemToTileset, wxSizerFlags(0).Center());

	sizer->Add(tmpsizer, 0, wxCENTER, 10);
}

void BrushPalettePanel::InvalidateContents() {
	for (auto pageIndex = 0; pageIndex < choicebook->GetPageCount(); ++pageIndex) {
		const auto panel = dynamic_cast<BrushPanel*>(choicebook->GetPage(pageIndex));
		panel->InvalidateContents();
	}
	PalettePanel::InvalidateContents();
}

void BrushPalettePanel::LoadCurrentContents() {
	const auto page = choicebook->GetCurrentPage();
	const auto panel = dynamic_cast<BrushPanel*>(page);
	if (panel) {
		panel->OnSwitchIn();
	}
	PalettePanel::LoadCurrentContents();
}

void BrushPalettePanel::LoadAllContents() {
	for (auto pageIndex = 0; pageIndex < choicebook->GetPageCount(); ++pageIndex) {
		const auto panel = dynamic_cast<BrushPanel*>(choicebook->GetPage(pageIndex));
		panel->LoadContents();
	}
	PalettePanel::LoadAllContents();
}

PaletteType BrushPalettePanel::GetType() const {
	return paletteType;
}

BrushListType BrushPalettePanel::GetListType() const {
	if (!choicebook) {
		return BRUSHLIST_LISTBOX;
	}

	const auto panel = dynamic_cast<BrushPanel*>(choicebook->GetPage(0));
	return panel->GetListType();
}

void BrushPalettePanel::SetListType(BrushListType newListType) {
	if (!choicebook) {
		return;
	}

	for (auto pageIndex = 0; pageIndex < choicebook->GetPageCount(); ++pageIndex) {
		const auto panel = dynamic_cast<BrushPanel*>(choicebook->GetPage(pageIndex));
		panel->SetListType(newListType);
	}
}

void BrushPalettePanel::SetListType(const wxString &newListType) {
	if (!choicebook) {
		return;
	}

	const auto it = listTypeMap.find(newListType);
	if (it == listTypeMap.end()) {
		return;
	}

	const auto newListTypeEnum = (*it).second;

	SetListType(newListTypeEnum);
}

Brush* BrushPalettePanel::GetSelectedBrush() const {
	if (!choicebook) {
		return nullptr;
	}
	const auto page = choicebook->GetCurrentPage();
	const auto panel = dynamic_cast<BrushPanel*>(page);
	Brush* brush = nullptr;
	if (panel) {
		for (const auto &palettePanel : tool_bars) {
			brush = palettePanel->GetSelectedBrush();
			if (brush) {
				return brush;
			}
		}
		brush = panel->GetSelectedBrush();
	}
	return brush;
}

void BrushPalettePanel::SelectFirstBrush() {
	if (!choicebook) {
		return;
	}
	const auto page = choicebook->GetCurrentPage();
	const auto panel = dynamic_cast<BrushPanel*>(page);
	panel->SelectFirstBrush();
}

bool BrushPalettePanel::SelectBrush(const Brush* whatBrush) {
	if (!choicebook) {
		return false;
	}

	auto panel = dynamic_cast<BrushPanel*>(choicebook->GetCurrentPage());
	if (!panel) {
		return false;
	}

	if (panel->SelectBrush(whatBrush)) {
		for (const auto palettePanel : tool_bars) {
			palettePanel->SelectBrush(nullptr);
		}
		return true;
	}

	for (const auto palettePanel : tool_bars) {
		if (palettePanel->SelectBrush(whatBrush)) {
			panel->SelectBrush(nullptr);
			return true;
		}
	}

	for (auto pageIndex = 0; pageIndex < choicebook->GetPageCount(); ++pageIndex) {
		if (pageIndex == choicebook->GetSelection()) {
			continue;
		}

		panel = dynamic_cast<BrushPanel*>(choicebook->GetPage(pageIndex));
		if (panel && panel->SelectBrush(whatBrush)) {
			choicebook->ChangeSelection(pageIndex);
			for (const auto palettePanel : tool_bars) {
				palettePanel->SelectBrush(nullptr);
			}
			return true;
		}
	}
	return false;
}

void BrushPalettePanel::OnSwitchingPage(wxChoicebookEvent &event) {
	event.Skip();
	if (!choicebook) {
		return;
	}
	if (const auto oldPanel = dynamic_cast<BrushPanel*>(choicebook->GetCurrentPage()); oldPanel) {
		oldPanel->OnSwitchOut();
		for (const auto palettePanel : tool_bars) {
			const auto brush = palettePanel->GetSelectedBrush();
			if (brush) {
				rememberedBrushes[oldPanel] = brush;
			}
		}
	}

	const auto page = choicebook->GetPage(event.GetSelection());
	const auto panel = dynamic_cast<BrushPanel*>(page);
	if (panel) {
		panel->OnSwitchIn();
		for (const auto palettePanel : tool_bars) {
			palettePanel->SelectBrush(rememberedBrushes[panel]);
		}
	}
}

void BrushPalettePanel::OnPageChanged(wxChoicebookEvent &event) {
	if (!choicebook) {
		return;
	}
	g_gui.ActivatePalette(GetParentPalette());
	g_gui.SelectBrush();
}

void BrushPalettePanel::OnSwitchIn() {
	LoadCurrentContents();
	g_gui.ActivatePalette(GetParentPalette());
	g_gui.SetBrushSizeInternal(last_brush_size);
	OnUpdateBrushSize(g_gui.GetBrushShape(), last_brush_size);
}

void BrushPalettePanel::OnClickAddTileset(wxCommandEvent &WXUNUSED(event)) {
	if (!choicebook) {
		return;
	}

	const auto window = newd AddTilesetWindow(g_gui.root, paletteType);
	const auto result = window->ShowModal();
	window->Destroy();

	if (result != 0) {
		g_gui.DestroyPalettes();
		g_gui.NewPalette();
	}
}

void BrushPalettePanel::OnClickAddItemToTileset(wxCommandEvent &WXUNUSED(event)) {
	if (!choicebook) {
		return;
	}
	const auto &tilesetName = choicebook->GetPageText(choicebook->GetSelection()).ToStdString();

	const auto it = g_materials.tilesets.find(tilesetName);

	if (it != g_materials.tilesets.end()) {
		const auto window = newd AddItemWindow(g_gui.root, paletteType, it->second);
		const auto result = window->ShowModal();
		window->Destroy();

		if (result != 0) {
			g_gui.RebuildPalettes();
		}
	}
}

// ============================================================================
// Brush Panel
// A container of brush buttons

BEGIN_EVENT_TABLE(BrushPanel, wxPanel)
// Listbox style
EVT_LISTBOX(wxID_ANY, BrushPanel::OnClickListBoxRow)
END_EVENT_TABLE()

BrushPanel::BrushPanel(wxWindow* parent, const TilesetCategory* tileset) :
	wxPanel(parent, wxID_ANY), tileset(tileset) {
	SetSizerAndFit(sizer);
}

void BrushPanel::AssignTileset(const TilesetCategory* newTileset) {
	if (newTileset != tileset) {
		InvalidateContents();
		tileset = newTileset;
	}
}

BrushListType BrushPanel::GetListType() const {
	return listType;
}

void BrushPanel::SetListType(BrushListType newListType) {
	if (listType != newListType) {
		InvalidateContents();
		listType = newListType;
	}
}

void BrushPanel::SetListType(const wxString &newListType) {
	const auto it = listTypeMap.find(newListType);
	if (it != listTypeMap.end()) {
		SetListType(it->second);
	}
}

void BrushPanel::InvalidateContents() {
	sizer->Clear(true);
	loaded = false;
	brushbox = nullptr;
}

void BrushPanel::LoadContents() {
	if (loaded) {
		return;
	}
	loaded = true;
	ASSERT(tileset != nullptr);
	switch (listType) {
		case BRUSHLIST_LARGE_ICONS:
			brushbox = newd BrushIconBox(this, tileset, RENDER_SIZE_32x32);
			break;
		case BRUSHLIST_SMALL_ICONS:
			brushbox = newd BrushIconBox(this, tileset, RENDER_SIZE_16x16);
			break;
		case BRUSHLIST_LISTBOX:
			brushbox = newd BrushListBox(this, tileset);
			break;
		default:
			break;
	}
	ASSERT(brushbox != nullptr);
	sizer->Add(brushbox->GetSelfWindow(), 1, wxEXPAND);
	Fit();
	brushbox->SelectFirstBrush();
}

void BrushPanel::SelectFirstBrush() {
	if (loaded) {
		ASSERT(brushbox != nullptr);
		brushbox->SelectFirstBrush();
	}
}

Brush* BrushPanel::GetSelectedBrush() const {
	if (loaded) {
		ASSERT(brushbox != nullptr);
		return brushbox->GetSelectedBrush();
	}

	if (tileset && tileset->size() > 0) {
		return tileset->brushlist[0];
	}
	return nullptr;
}

bool BrushPanel::SelectBrush(const Brush* whatBrush) {
	if (loaded) {
		// std::cout << loaded << std::endl;
		// std::cout << brushbox << std::endl;
		ASSERT(brushbox != nullptr);
		return brushbox->SelectBrush(whatBrush);
	}

	for (const auto brush : tileset->brushlist) {
		if (brush == whatBrush) {
			LoadContents();
			return brushbox->SelectBrush(whatBrush);
		}
	}
	return false;
}

void BrushPanel::OnSwitchIn() {
	LoadContents();
}

void BrushPanel::OnSwitchOut() {
	////
}

void BrushPanel::OnClickListBoxRow(wxCommandEvent &event) {
	ASSERT(tileset->getType() >= TILESET_UNKNOWN && tileset->getType() <= TILESET_HOUSE);
	// We just notify the GUI of the action, it will take care of everything else
	ASSERT(brushbox);
	const auto index = event.GetSelection();

	if (const auto paletteWindow = g_gui.GetParentWindowByType<PaletteWindow*>(this); paletteWindow != nullptr) {
		g_gui.ActivatePalette(paletteWindow);
	}

	g_gui.SelectBrush(tileset->brushlist[index], tileset->getType());
}

BrushBoxInterface* BrushPanel::GetBrushBox() const {
	return brushbox;
}

// ============================================================================
// BrushIconBox

BEGIN_EVENT_TABLE(BrushIconBox, wxVScrolledWindow)
EVT_PAINT(BrushIconBox::OnPaint)
EVT_SIZE(BrushIconBox::OnSize)
EVT_LEFT_DOWN(BrushIconBox::OnLeftDown)
EVT_MOTION(BrushIconBox::OnMotion)
EVT_LEAVE_WINDOW(BrushIconBox::OnLeaveWindow)
EVT_KEY_DOWN(BrushIconBox::OnKey)
END_EVENT_TABLE()

BrushIconBox::BrushIconBox(wxWindow* parent, const TilesetCategory* tileset, RenderSize rsz) :
	wxVScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxWANTS_CHARS),
	BrushBoxInterface(tileset),
	iconSize(rsz),
	cellSize(rsz == RENDER_SIZE_32x32 ? 36 : 20) {
	ASSERT(tileset->getType() >= TILESET_UNKNOWN && tileset->getType() <= TILESET_HOUSE);
	SetBackgroundStyle(wxBG_STYLE_PAINT);
	SetMinClientSize(wxSize(cellSize, cellSize));
	UpdateLayout();
}

wxCoord BrushIconBox::OnGetRowHeight(size_t WXUNUSED(row)) const {
	return cellSize;
}

wxSize BrushIconBox::DoGetBestClientSize() const {
	// Five columns, as the paged palette had, and a few rows; the palette
	// window stretches the grid to whatever space it has.
	return wxSize(cellSize * 5, cellSize * 4);
}

bool BrushIconBox::UpdateLayout() {
	const auto newColumns = std::max(1, GetClientSize().GetWidth() / cellSize);
	const auto changed = newColumns != columns;
	columns = newColumns;
	const auto count = static_cast<int>(tileset->size());
	SetRowCount((count + columns - 1) / columns);
	return changed;
}

void BrushIconBox::OnSize(wxSizeEvent &event) {
	// Keep the brush at the top left in view when the column count changes
	const auto firstIndex = static_cast<int>(GetVisibleRowsBegin()) * columns;
	if (UpdateLayout() && !scrollToSelectionPending) {
		ScrollToRow(firstIndex / columns);
	}
	Refresh();
	event.Skip();
}

int BrushIconBox::HitTest(const wxPoint &point) const {
	if (point.x < 0 || point.y < 0) {
		return -1;
	}
	const auto column = point.x / cellSize;
	if (column >= columns) {
		return -1;
	}
	const auto row = VirtualHitTest(point.y);
	if (row == wxNOT_FOUND) {
		return -1;
	}
	const auto index = row * columns + column;
	return index < static_cast<int>(tileset->size()) ? index : -1;
}

void BrushIconBox::DrawCell(wxDC &dc, int index, int x, int y) const {
	// Same look as the old toggle buttons (DCButton): black square with a
	// raised bevel, sunken when selected.
	static const wxPen highlightPen(wxColor(0xFF, 0xFF, 0xFF), 1, wxPENSTYLE_SOLID);
	static const wxPen darkHighlightPen(wxColor(0xD4, 0xD0, 0xC8), 1, wxPENSTYLE_SOLID);
	static const wxPen lightShadowPen(wxColor(0x80, 0x80, 0x80), 1, wxPENSTYLE_SOLID);
	static const wxPen shadowPen(wxColor(0x40, 0x40, 0x40), 1, wxPENSTYLE_SOLID);

	const auto size = cellSize;
	const auto selected = index == selectedIndex;

	dc.SetBrush(*wxBLACK_BRUSH);
	dc.SetPen(*wxBLACK_PEN);
	dc.DrawRectangle(x, y, size, size);

	const auto &outerTopLeft = selected ? shadowPen : highlightPen;
	const auto &innerTopLeft = selected ? lightShadowPen : darkHighlightPen;
	const auto &innerBottomRight = selected ? darkHighlightPen : lightShadowPen;
	const auto &outerBottomRight = selected ? highlightPen : shadowPen;

	dc.SetPen(outerTopLeft);
	dc.DrawLine(x, y, x + size - 1, y);
	dc.DrawLine(x, y + 1, x, y + size - 1);
	dc.SetPen(innerTopLeft);
	dc.DrawLine(x + 1, y + 1, x + size - 2, y + 1);
	dc.DrawLine(x + 1, y + 2, x + 1, y + size - 2);
	dc.SetPen(innerBottomRight);
	dc.DrawLine(x + size - 2, y + 1, x + size - 2, y + size - 2);
	dc.DrawLine(x + 1, y + size - 2, x + size - 1, y + size - 2);
	dc.SetPen(outerBottomRight);
	dc.DrawLine(x + size - 1, y, x + size - 1, y + size - 1);
	dc.DrawLine(x, y + size - 1, x + size, y + size - 1);

	const auto spriteSize = iconSize == RENDER_SIZE_32x32 ? SPRITE_SIZE_32x32 : SPRITE_SIZE_16x16;
	if (const auto sprite = g_gui.gfx.getSprite(tileset->brushlist[index]->getLookID()); sprite) {
		sprite->DrawTo(&dc, spriteSize, x + 2, y + 2);
	}
	if (selected && g_settings.getInteger(Config::USE_GUI_SELECTION_SHADOW)) {
		if (const auto marker = g_gui.gfx.getSprite(EDITOR_SPRITE_SELECTION_MARKER); marker) {
			marker->DrawTo(&dc, spriteSize, x + 2, y + 2);
		}
	}
}

void BrushIconBox::OnPaint(wxPaintEvent &WXUNUSED(event)) {
	wxAutoBufferedPaintDC dc(this);
	if (scrollToSelectionPending) {
		// First paint on screen: the grid has its real size now
		scrollToSelectionPending = false;
		if (selectedIndex >= 0) {
			ScrollToRow(selectedIndex / columns);
			Refresh();
		}
	}
	dc.SetBackground(wxBrush(GetBackgroundColour()));
	dc.Clear();

	const auto count = static_cast<int>(tileset->size());
	const auto firstRow = static_cast<int>(GetVisibleRowsBegin());
	const auto endRow = static_cast<int>(GetVisibleRowsEnd());
	for (auto row = firstRow; row < endRow; ++row) {
		const auto y = (row - firstRow) * cellSize;
		for (auto column = 0; column < columns; ++column) {
			const auto index = row * columns + column;
			if (index >= count) {
				break;
			}
			DrawCell(dc, index, column * cellSize, y);
		}
	}
}

void BrushIconBox::OnLeftDown(wxMouseEvent &event) {
	SetFocus();
	const auto index = HitTest(event.GetPosition());
	if (index < 0) {
		return;
	}
	if (const auto paletteWindow = g_gui.GetParentWindowByType<PaletteWindow*>(this); paletteWindow) {
		g_gui.ActivatePalette(paletteWindow);
	}
	// The GUI calls back into SelectBrush, which marks the cell
	g_gui.SelectBrush(tileset->brushlist[index], tileset->getType());
}

void BrushIconBox::OnMotion(wxMouseEvent &event) {
	const auto index = HitTest(event.GetPosition());
	if (index == tooltipIndex) {
		return;
	}
	tooltipIndex = index;
	if (index < 0) {
		UnsetToolTip();
	} else {
		SetToolTip(wxstr(tileset->brushlist[index]->getName()));
	}
}

void BrushIconBox::OnLeaveWindow(wxMouseEvent &event) {
	tooltipIndex = -1;
	UnsetToolTip();
	event.Skip();
}

void BrushIconBox::OnKey(wxKeyEvent &event) {
	// Like the old buttons: keys go to the map
	g_gui.AddPendingCanvasEvent(event);
}

void BrushIconBox::ScrollIntoView(int index) {
	// A grid that is not on screen yet (the brush is in a tileset not shown
	// yet) has no real size, so scroll when it is first drawn.
	if (!IsShownOnScreen() || GetClientSize().GetHeight() < cellSize) {
		scrollToSelectionPending = true;
		return;
	}
	const auto row = static_cast<size_t>(index / columns);
	if (!IsRowVisible(row)) {
		ScrollToRow(row);
	}
}

void BrushIconBox::SelectFirstBrush() {
	if (tileset && tileset->size() > 0) {
		selectedIndex = 0;
		ScrollToRow(0);
		Refresh();
	}
}

Brush* BrushIconBox::GetSelectedBrush() const {
	if (!tileset || selectedIndex < 0) {
		return nullptr;
	}
	return tileset->brushlist[selectedIndex];
}

bool BrushIconBox::SelectBrush(const Brush* whatBrush) {
	const auto oldIndex = selectedIndex;
	selectedIndex = -1;

	if (whatBrush) {
		const auto it = std::ranges::find(tileset->brushlist, whatBrush);
		if (it != tileset->brushlist.end()) {
			selectedIndex = static_cast<int>(std::distance(tileset->brushlist.begin(), it));
			ScrollIntoView(selectedIndex);
		}
	}

	if (selectedIndex != oldIndex) {
		Refresh();
	}
	return selectedIndex >= 0;
}

// ============================================================================
// BrushListBox

BEGIN_EVENT_TABLE(BrushListBox, wxVListBox)
EVT_KEY_DOWN(BrushListBox::OnKey)
END_EVENT_TABLE()

BrushListBox::BrushListBox(wxWindow* parent, const TilesetCategory* tileset) :
	wxVListBox(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLB_SINGLE),
	BrushBoxInterface(tileset) {
	SetItemCount(tileset->size());
}

void BrushListBox::SelectFirstBrush() {
	SetSelection(0);
	wxWindow::ScrollLines(-1);
}

Brush* BrushListBox::GetSelectedBrush() const {
	if (!tileset) {
		return nullptr;
	}

	if (const auto index = GetSelection(); index != wxNOT_FOUND) {
		return tileset->brushlist[index];
	} else if (tileset->size() > 0) {
		return tileset->brushlist[0];
	}
	return nullptr;
}

bool BrushListBox::SelectBrush(const Brush* whatBrush) {
	for (auto index = 0; index < tileset->brushlist.size(); ++index) {
		if (tileset->brushlist[index] == whatBrush) {
			SetSelection(index);
			return true;
		}
	}
	return false;
}

void BrushListBox::OnDrawItem(wxDC &dc, const wxRect &rect, size_t index) const {
	ASSERT(index < tileset->size());
	if (const auto sprite = g_gui.gfx.getSprite(tileset->brushlist[index]->getLookID()); sprite) {
		sprite->DrawTo(&dc, SPRITE_SIZE_32x32, rect.GetX(), rect.GetY(), rect.GetWidth(), rect.GetHeight());
	} else {
		auto monsterType = g_monsters[tileset->brushlist[index]->getName()];
		NpcType* npcType = nullptr;
		if (!monsterType) {
			npcType = g_npcs[tileset->brushlist[index]->getName()];
		}
		int lookType = 0;
		if (monsterType) {
			lookType = monsterType->outfit.lookType;
		} else if (npcType) {
			lookType = npcType->outfit.lookType;
		}
		if (lookType == 0) {
			lookType = 197; // This looktype is a tribute to our beloved Carl-bot from OpenTibiaBR Discord.
		}
		auto creatureSprite = g_gui.gfx.getCreatureSprite(lookType);
		if (creatureSprite) {
			creatureSprite->DrawTo(&dc, SPRITE_SIZE_32x32, rect.GetX(), rect.GetY(), rect.GetWidth(), rect.GetHeight());
		}
	}
	if (IsSelected(index)) {
		if (HasFocus()) {
			dc.SetTextForeground(wxColor(0xFF, 0xFF, 0xFF));
		} else {
			dc.SetTextForeground(wxColor(0x00, 0x00, 0xFF));
		}
	} else {
		dc.SetTextForeground(wxColor(0x00, 0x00, 0x00));
	}
	dc.DrawText(wxstr(tileset->brushlist[index]->getName()), rect.GetX() + 40, rect.GetY() + 6);
}

wxCoord BrushListBox::OnMeasureItem(size_t index) const {
	return 32;
}

void BrushListBox::OnKey(wxKeyEvent &event) {
	switch (event.GetKeyCode()) {
		case WXK_UP:
		case WXK_DOWN:
		case WXK_LEFT:
		case WXK_RIGHT:
			if (g_settings.getInteger(Config::LISTBOX_EATS_ALL_EVENTS)) {
				case WXK_PAGEUP:
				case WXK_PAGEDOWN:
				case WXK_HOME:
				case WXK_END:
					event.Skip(true);
			} else {
				[[fallthrough]];
				default:
					if (g_gui.GetCurrentTab() != nullptr) {
						g_gui.GetCurrentMapTab()->GetEventHandler()->AddPendingEvent(event);
					}
			}
	}
}
