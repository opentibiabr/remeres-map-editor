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

#ifndef RME_SPAWN_MONSTER_BRUSH_H
#define RME_SPAWN_MONSTER_BRUSH_H

#include "brush.h"

#include <functional>

//=============================================================================
// SpawnMonsterBrush, place monster spawn

class SpawnMonsterBrush : public Brush {
public:
	SpawnMonsterBrush(); // Create a RAWBrush of the specified type
	virtual ~SpawnMonsterBrush();

	bool isSpawnMonster() const {
		return true;
	}
	SpawnMonsterBrush* asSpawnMonster() {
		return static_cast<SpawnMonsterBrush*>(this);
	}

	virtual bool canDraw(BaseMap* map, const Position &position) const;
	virtual void draw(BaseMap* map, Tile* tile, void* parameter); // parameter is brush size
	// Places the spawn on tile and scatters the chosen monsters over its area. getTile returns the
	// tile to put a monster on for a position in that area, so the caller can hand out copies that
	// go through the undo queue instead of the live map tiles.
	void drawSpawn(BaseMap* map, Tile* tile, int size, const std::function<Tile*(const Position &)> &getTile);
	virtual void undraw(BaseMap* map, Tile* tile);

	virtual int getLookID() const; // We don't have a look, sorry!
	virtual std::string getName() const;
	virtual bool canDrag() const {
		return true;
	}
	virtual bool canSmear() const {
		return false;
	}
	virtual bool oneSizeFitsAll() const {
		return true;
	}

	void setMonsters(std::vector<MonsterBrush*> &monsters) {
		this->monsters = monsters;
	}

private:
	std::vector<MonsterBrush*> monsters;
};

#endif
