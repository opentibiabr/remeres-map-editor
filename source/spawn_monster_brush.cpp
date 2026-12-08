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

#include "spawn_monster_brush.h"
#include "basemap.h"
#include "spawn_monster.h"
#include "monster_brush.h"

//=============================================================================
// SpawnMonster brush

SpawnMonsterBrush::SpawnMonsterBrush() :
	Brush() {
	////
}

SpawnMonsterBrush::~SpawnMonsterBrush() {
	////
}

int SpawnMonsterBrush::getLookID() const {
	return 0;
}

std::string SpawnMonsterBrush::getName() const {
	return "SpawnMonster Brush";
}

bool SpawnMonsterBrush::canDraw(BaseMap* map, const Position &position) const {
	Tile* tile = map->getTile(position);
	if (tile && tile->ground) {
		if (tile->spawnMonster) {
			return false;
		}
	}
	return true;
}

void SpawnMonsterBrush::undraw(BaseMap* map, Tile* tile) {
	delete tile->spawnMonster;
	tile->spawnMonster = nullptr;
}

void SpawnMonsterBrush::draw(BaseMap* map, Tile* tile, void* parameter) {
	ASSERT(tile);
	ASSERT(parameter); // Should contain an int which is the size of the newd monster spawn

	drawSpawn(map, tile, *(int*)parameter, [map](const Position &position) {
		return map->getTile(position);
	});
}

void SpawnMonsterBrush::drawSpawn(BaseMap* map, Tile* tile, int size, const std::function<Tile*(const Position &)> &getTile) {
	ASSERT(tile);

	if (!tile->ground || tile->spawnMonster) {
		return;
	}

	size = std::max(1, size);
	const auto side = size * 2 + 1;
	uint16_t spawnTime = g_settings.getInteger(Config::DEFAULT_SPAWN_MONSTER_TIME);
	int density = g_settings.getInteger(Config::SPAWN_MONSTER_DENSITY);

	tile->spawnMonster = newd SpawnMonster(size);
	if (monsters.empty()) {
		return;
	}

	const Position &center = tile->getPosition();
	std::vector<Position> positions;
	positions.reserve(side * side);
	for (int i = 0; i < side; i++) {
		for (int j = 0; j < side; j++) {
			positions.emplace_back(center.x - size + i, center.y - size + j, center.z);
		}
	}

	auto toSpawn = (int)std::ceil((side * side) * (density / 100.0));
	for (int i = 0; i < toSpawn && !positions.empty(); ++i) {
		Tile* tileSpawn = nullptr;
		while (!tileSpawn && !positions.empty()) {
			const auto index = static_cast<size_t>(uniform_random(static_cast<int32_t>(positions.size()) - 1));
			const Position position = positions[index];
			positions[index] = positions.back();
			positions.pop_back();

			if (position == center) {
				tileSpawn = tile;
			} else if (const Tile* mapTile = map->getTile(position); mapTile && mapTile->ground) {
				tileSpawn = getTile(position);
			}
		}

		if (tileSpawn) {
			auto monsterBrush = monsters[uniform_random(static_cast<int32_t>(monsters.size()) - 1)];
			monsterBrush->drawMonster(map, tileSpawn, &spawnTime);
		}
	}
}
