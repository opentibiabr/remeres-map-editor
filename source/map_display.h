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

#ifndef RME_DISPLAY_WINDOW_H_
#define RME_DISPLAY_WINDOW_H_

#include "action.h"
#include "tile.h"
#include "monster.h"
#include "npc.h"

class Item;
class Monster;
class Npc;
class MapWindow;
class MapPopupMenu;
class AnimationTimer;
class MapDrawer;
class BaseMap;
struct DrawingOptions;

class MapCanvas : public wxGLCanvas {
public:
	MapCanvas(wxWindow* parent, Editor &editor, int* attriblist);
	virtual ~MapCanvas();
	void Reset();

#ifdef __LINUX__
	bool DispatchMenuShortcut(wxKeyEvent &event);
#endif

	// All events
	void OnPaint(wxPaintEvent &event);
	void OnEraseBackground(wxEraseEvent &event) { }

	void OnMouseMove(wxMouseEvent &event);
	void OnMouseLeftRelease(wxMouseEvent &event);
	void OnMouseLeftClick(wxMouseEvent &event);
	void OnMouseLeftDoubleClick(wxMouseEvent &event);
	void OnMouseCenterClick(wxMouseEvent &event);
	void OnMouseCenterRelease(wxMouseEvent &event);
	void OnMouseRightClick(wxMouseEvent &event);
	void OnMouseRightRelease(wxMouseEvent &event);

	void OnKeyDown(wxKeyEvent &event);
	void OnKeyUp(wxKeyEvent &event);
	void OnWheel(wxMouseEvent &event);
	void OnGainMouse(wxMouseEvent &event);
	void OnLoseMouse(wxMouseEvent &event);

	// Mouse events handlers (called by the above)
	void OnMouseActionRelease(wxMouseEvent &event);
	void OnMouseActionClick(wxMouseEvent &event);
	void OnMouseCameraClick(wxMouseEvent &event);
	void OnMouseCameraRelease(wxMouseEvent &event);
	void OnMousePropertiesClick(wxMouseEvent &event);
	void OnMousePropertiesRelease(wxMouseEvent &event);

	//
	void OnCut(wxCommandEvent &event);
	void OnCopy(wxCommandEvent &event);
	void OnCopyPosition(wxCommandEvent &event);
	void OnCopyItemId(wxCommandEvent &event);
	void OnCopyName(wxCommandEvent &event);
	void OnBrowseTile(wxCommandEvent &event);
	void OnPaste(wxCommandEvent &event);
	void OnDelete(wxCommandEvent &event);
	// ----
	void OnGotoDestination(wxCommandEvent &event);
	void OnCopyDestination(wxCommandEvent &event);
	void OnRotateItem(wxCommandEvent &event);
	void OnSwitchDoor(wxCommandEvent &event);
	// ----
	void OnSelectRAWBrush(wxCommandEvent &event);
	void OnSelectGroundBrush(wxCommandEvent &event);
	void OnSelectDoodadBrush(wxCommandEvent &event);
	void OnSelectDoorBrush(wxCommandEvent &event);
	void OnSelectWallBrush(wxCommandEvent &event);
	void OnReplaceBuildingWalls(wxCommandEvent &event);
	void OnSelectCarpetBrush(wxCommandEvent &event);
	void OnSelectTableBrush(wxCommandEvent &event);
	void OnSelectMonsterBrush(wxCommandEvent &event);
	void OnSelectSpawnBrush(wxCommandEvent &event);
	void OnSelectNpcBrush(wxCommandEvent &event);
	void OnSelectSpawnNpcBrush(wxCommandEvent &event);
	void OnSelectHouseBrush(wxCommandEvent &event);
	void OnSelectMoveTo(wxCommandEvent &event);
	// ---
	void OnProperties(wxCommandEvent &event);

	virtual void Refresh();

	virtual void ScreenToMap(int screen_x, int screen_y, int* map_x, int* map_y);
	void MouseToMap(int* map_x, int* map_y) {
		ScreenToMap(cursor_x, cursor_y, map_x, map_y);
	}
	virtual void GetScreenCenter(int* map_x, int* map_y);

	void StartPasting();
	void EndPasting();
	void EnterSelectionMode();
	void EnterDrawingMode();

	virtual void UpdatePositionStatus(int x = -1, int y = -1);
	virtual void UpdateZoomStatus();

	void ChangeFloor(int new_floor);
	int GetFloor() const noexcept {
		return floor;
	}
	double GetZoom() const noexcept {
		return zoom;
	}
	// True while a brush stroke, drag or selection box is in progress
	bool IsInteracting() const noexcept {
		return drawing || dragging || dragging_draw || boundbox_selection || screendragging || replace_dragging;
	}
	virtual void SetZoom(double value);
	virtual void GetViewBox(int* view_scroll_x, int* view_scroll_y, int* screensize_x, int* screensize_y) const;
	// Tiles of this map are drawn in place of the tiles at the same position of the editor map
	void SetPreviewMap(BaseMap* map);
	Tile* GetPreviewTile(const Position &position) const;
	// Tiles outside this set are drawn darker, nullptr lights everything
	void SetPreviewFocus(const std::set<Position>* tiles);
	bool IsPreviewDimmed(const Position &position) const;

	MapWindow* GetMapWindow() const;
	Position GetCursorPosition() const;

	void ShowPositionIndicator(const Position &position);
	void TakeScreenshot(wxFileName path, wxString format);

protected:
	void getTilesToDraw(int mouse_map_x, int mouse_map_y, int floor, PositionVector* tilestodraw, PositionVector* tilestoborder, bool fill = false);
	bool floodFill(Map* map, const Position &center, int x, int y, GroundBrush* brush, PositionVector* positions);
	virtual void ConfigureDrawingOptions(DrawingOptions &options);
	virtual void CenterViewOnPosition(const Position &position);
	virtual void OnFloorChanged();
	void RotateSelectedItems();
	void RotateCurrentRawBrush();

private:
	void QueueRefresh(bool mark_scene_dirty);

	enum {
		BLOCK_SIZE = 64
	};

	inline int getFillIndex(int x, int y) const noexcept {
		return ((y % BLOCK_SIZE) * BLOCK_SIZE) + (x % BLOCK_SIZE);
	}

	static bool processed[BLOCK_SIZE * BLOCK_SIZE];

	Tile* lastTile;
	Editor &editor;
	MapDrawer* drawer;
	int keyCode;

	// View related
	int floor;
	double zoom;
	int cursor_x;
	int cursor_y;

	bool dragging;
	bool boundbox_selection;
	bool screendragging;
	bool isPasting() const;
	bool drawing;
	bool dragging_draw;
	bool replace_dragging;

	uint8_t* screenshot_buffer;

	int drag_start_x;
	int drag_start_y;
	int drag_start_z;

	int last_cursor_map_x;
	int last_cursor_map_y;
	int last_cursor_map_z;

	int last_click_map_x;
	int last_click_map_y;
	int last_click_map_z;
	int last_click_abs_x;
	int last_click_abs_y;
	int last_click_x;
	int last_click_y;

	int last_mmb_click_x;
	int last_mmb_click_y;

	int view_scroll_x;
	int view_scroll_y;

	uint32_t current_house_id;

	wxStopWatch refresh_watch;
	MapPopupMenu* popup_menu;
	AnimationTimer* animation_timer;
	BaseMap* preview_map = nullptr;
	const std::set<Position>* preview_focus = nullptr;

	friend class MapDrawer;
	friend class AnimationTimer;

	DECLARE_EVENT_TABLE()
};

// Right-click popup menu
class MapPopupMenu : public wxMenu {
public:
	MapPopupMenu(Editor &editor);
	virtual ~MapPopupMenu();

	void Update();

protected:
	Editor &editor;
};

class AnimationTimer : public wxTimer {
public:
	AnimationTimer(MapCanvas* canvas);

	void Notify();
	void StartRefresh(int interval, bool mark_scene_dirty);
	void Stop();

private:
	MapCanvas* map_canvas;
	bool started = false;
	bool mark_scene_dirty = false;
	int interval = 0;
};

#endif
