#pragma once

#include <SFML/System/Vector2.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

#include "../Common/ThreadPool.h"

using namespace std;

/*
* ============================================================
* T4 - LA GRILLE CONSTRUITE EN PARALLÈLE (Tristan)
* ============================================================
*
* Même grille que UniformGrid (mêmes fonctions de lecture : CellBegin, CellEnd, ItemAt...),
* et EXACTEMENT le même contenu, case par case. Seule la construction change.
*
* Le problème du tri d'origine (tri par comptage) : deux lignes écrivent dans des compteurs partagés.
*     ++cellStart[cell + 1];                       // compter
*     sortedItems[cellFill[cell]++] = index;       // ranger
* Deux particules de la même cellule dans deux lots différents : deux threads font ++ sur le même compteur,
* une addition se perd, ou deux particules prennent la même place.
*
* La solution : trier comme un facteur, d'abord par rue (la ligne de la grille), puis par numéro (la colonne).
*   1. Compter (parallèle)  : chaque lot compte ses particules par ligne, dans SES compteurs.
*   2. Réserver (séquentiel, minuscule) : pour chaque ligne, puis pour chaque lot, on additionne :
*      chaque lot sait où commencent SES places dans chaque ligne.
*   3. Ranger par ligne (parallèle) : chaque lot remplit ses places réservées.
*   4. Ranger par colonne (parallèle) : chaque ligne est triée à part, sans toucher aux autres.
* À aucun moment deux threads n'écrivent au même endroit.
*
* Même résultat que le tri d'origine : dans une ligne, les éléments arrivent par lot puis par numéro, donc dans l'ordre
* croissant ; le tri par colonne garde cet ordre. Dans chaque cellule, les numéros restent croissants.
*
* Le prix : chaque élément est rangé deux fois. En mono, c'est plus lent que le tri d'origine ;
* à partir de quelques threads, c'est plus rapide. On accepte plus de travail au total pour pouvoir le partager.
*/
class ParallelGrid
{
public:
	void Configure(const float _width, const float _height, const float _cellSize)
	{
		cellSize = _cellSize;
		cellsX = static_cast<int>(ceil(_width / cellSize));
		cellsY = static_cast<int>(ceil(_height / cellSize));
		cellStart.assign(static_cast<size_t>(cellsX) * cellsY + 1, 0);
		cellFill.assign(static_cast<size_t>(cellsX) * cellsY, 0);
		rowStart.assign(static_cast<size_t>(cellsY) + 1, 0);
	}

	int CellIndex(const sf::Vector2f _position) const
	{
		const int _x = clamp(static_cast<int>(_position.x / cellSize), 0, cellsX - 1);
		const int _y = clamp(static_cast<int>(_position.y / cellSize), 0, cellsY - 1);
		return _y * cellsX + _x;
	}

	/*
	* Range _count éléments. _batchSize : taille d'un lot, qui ne doit PAS dépendre du nombre de threads
	* (un jeu de compteurs par LOT, pas par thread : sinon le découpage changerait avec le nombre de threads).
	*/
	template <class PositionOf>
	void Build(ThreadPool& _pool, const int _count, const int _batchSize, PositionOf _positionOf)
	{
		cellOfItem.resize(_count);
		rowSorted.resize(_count);
		sortedItems.resize(_count);
		const int _batchCount = (_count + _batchSize - 1) / _batchSize;
		batchRowCount.assign(static_cast<size_t>(_batchCount) * cellsY, 0); // Une ligne de compteurs par lot

		/* 1. Compter : chaque lot écrit seulement dans SES compteurs et dans SES cases de cellOfItem */
		_pool.ParallelFor(_count, _batchSize, [&](const int _batch, const int _begin, const int _end)
			{
				int* _rowCount = &batchRowCount[static_cast<size_t>(_batch) * cellsY];
				for (int _index = _begin; _index < _end; ++_index)
				{
					const int _cell = CellIndex(_positionOf(_index));
					cellOfItem[_index] = _cell;
					++_rowCount[_cell / cellsX];
				}
			});

		/*
		* 2. Réserver (séquentiel : cellsY x nombre de lots additions, minuscule).
		* L'ordre compte : pour chaque ligne, PUIS pour chaque lot. Dans l'autre sens, les places seraient fausses.
		* Après cette boucle, batchRowCount[lot][ligne] = la première place réservée à ce lot dans cette ligne.
		*/
		int _offset = 0;
		for (int _row = 0; _row < cellsY; ++_row)
		{
			rowStart[_row] = _offset;
			for (int _batch = 0; _batch < _batchCount; ++_batch)
			{
				int& _slot = batchRowCount[static_cast<size_t>(_batch) * cellsY + _row];
				const int _rowItems = _slot;
				_slot = _offset;
				_offset += _rowItems;
			}
		}
		rowStart[cellsY] = _offset;

		/* 3. Ranger par ligne : chaque lot remplit ses places réservées, dans l'ordre de ses numéros */
		_pool.ParallelFor(_count, _batchSize, [&](const int _batch, const int _begin, const int _end)
			{
				int* _nextPlace = &batchRowCount[static_cast<size_t>(_batch) * cellsY];
				for (int _index = _begin; _index < _end; ++_index)
				{
					rowSorted[_nextPlace[cellOfItem[_index] / cellsX]++] = _index;
				}
			});

		/*
		* 4. Ranger par colonne : un tri par comptage par ligne. Une ligne n'écrit que dans SES cellules
		* (cellStart et cellFill de la ligne) et dans SES places de sortedItems : les lignes sont indépendantes.
		*/
		_pool.ParallelFor(cellsY, rowBatchSize, [&](int, const int _firstRow, const int _endRow)
			{
				for (int _row = _firstRow; _row < _endRow; ++_row)
				{
					SortRow(_row);
				}
			});
		cellStart[static_cast<size_t>(cellsX) * cellsY] = _count;
	}

	int CellOf(const int _item) const
	{
		return cellOfItem[_item];
	}

	int CellX(const int _cell) const
	{
		return _cell % cellsX;
	}

	int CellY(const int _cell) const
	{
		return _cell / cellsX;
	}

	int CellAt(const int _x, const int _y) const
	{
		return _y * cellsX + _x;
	}

	int GetColumnCount() const
	{
		return cellsX;
	}

	int GetRowCount() const
	{
		return cellsY;
	}

	float GetCellSize() const
	{
		return cellSize;
	}

	int CellBegin(const int _cell) const
	{
		return cellStart[_cell];
	}

	int CellEnd(const int _cell) const
	{
		return cellStart[_cell + 1];
	}

	int ItemAt(const int _slot) const
	{
		return sortedItems[_slot];
	}

private:
	static constexpr int rowBatchSize = 8; // Lignes par lot à l'étape 4 : fixe, ne dépend pas du nombre de threads

	void SortRow(const int _row)
	{
		const int _firstCell = _row * cellsX;
		const int _rowBegin = rowStart[_row];
		const int _rowEnd = rowStart[_row + 1];

		/* Compter les éléments de chaque cellule de la ligne */
		for (int _column = 0; _column < cellsX; ++_column)
		{
			cellStart[_firstCell + _column] = 0;
		}
		for (int _slot = _rowBegin; _slot < _rowEnd; ++_slot)
		{
			++cellStart[cellOfItem[rowSorted[_slot]]];
		}

		/* Somme cumulée : début de chaque cellule, à partir du début de la ligne */
		int _place = _rowBegin;
		for (int _column = 0; _column < cellsX; ++_column)
		{
			const int _cellItems = cellStart[_firstCell + _column];
			cellStart[_firstCell + _column] = _place;
			cellFill[_firstCell + _column] = _place;
			_place += _cellItems;
		}

		/* Ranger, dans l'ordre de la ligne : les numéros restent croissants dans chaque cellule */
		for (int _slot = _rowBegin; _slot < _rowEnd; ++_slot)
		{
			const int _item = rowSorted[_slot];
			sortedItems[cellFill[cellOfItem[_item]]++] = _item;
		}
	}

	float cellSize = 1.0f;
	int cellsX = 0;
	int cellsY = 0;
	vector<int> cellOfItem;    // La cellule de chaque élément
	vector<int> cellStart;     // Début de chaque cellule dans sortedItems (+ une case finale = nombre d'éléments)
	vector<int> cellFill;      // Prochaine place libre de chaque cellule, pendant le rangement par colonne
	vector<int> rowStart;      // Début de chaque ligne dans rowSorted et sortedItems
	vector<int> batchRowCount; // [lot][ligne] : d'abord un compte, puis la prochaine place réservée
	vector<int> rowSorted;     // Les éléments rangés par ligne (étape 3)
	vector<int> sortedItems;   // Les éléments rangés par cellule : le résultat
};
