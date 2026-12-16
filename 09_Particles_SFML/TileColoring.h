#pragma once

#include <algorithm>
#include <functional>

#include "../Common/ThreadPool.h"
#include "../Common/UniformGrid.h"

using namespace std;

/*
* ============================================================
* TUILES COLORIÉES : TRAITER LA GRILLE EN PARALLÈLE SANS VERROU
* ============================================================
*
* Le problème : quand on traite une paire de particules, on modifie LES DEUX.
* Si deux threads traitent en même temps deux paires qui partagent une particule, c'est une data race :
* le résultat change d'un lancement à l'autre, et n'est plus celui du mono.
*
* La solution : on découpe la grille en tuiles, et on colorie les tuiles avec 4 couleurs.
*
*       0 1 0 1 0      Deux tuiles de la même couleur sont toujours séparées par une tuile d'une autre couleur.
*       2 3 2 3 2      Une tuile modifie ses particules, et celles d'une marge autour d'elle (la portée, en cellules).
*       0 1 0 1 0      Si une tuile fait au moins 2 x la portée, les marges de deux tuiles de même couleur
*       2 3 2 3 2      ne se touchent pas : on peut les traiter en même temps.
*
* Pourquoi pas 2 couleurs (damier) ? Deux tuiles en diagonale auraient la même couleur et se toucheraient par un coin.
*
* Pour chaque couleur : toutes ses tuiles en parallèle, puis on attend la fin (barrière), puis la couleur suivante.
* Le résultat ne dépend pas du nombre de threads : l'ordre des couleurs est fixe, l'ordre dans une tuile aussi,
* et deux tuiles traitées en même temps n'ont aucune particule en commun.
*/
struct TileArea
{
	int firstColumn = 0; // Cellules de la tuile, bornes comprises
	int lastColumn = 0;
	int firstRow = 0;
	int lastRow = 0;
};

class TileColoring
{
public:
	/*
	* Appelle _body(tuile) pour chaque tuile de la grille, couleur par couleur.
	* _cellReach : jusqu'où (en cellules) le traitement d'une cellule va lire et écrire.
	* _tileColumns, _tileRows : taille voulue d'une tuile, agrandie si la portée l'exige.
	*/
	template <class Grid> // UniformGrid (grille de la glu) ou ParallelGrid (grille principale, T4) : mêmes fonctions de lecture
	static void ForEachTile(ThreadPool& _pool, const Grid& _grid, const int _cellReach,
		const int _tileColumns, const int _tileRows, const function<void(const TileArea&)>& _body)
	{
		/* La taille minimale est calculée ici : un mauvais réglage ne peut pas créer de data race */
		const int _columns = max({ _tileColumns, 2 * _cellReach, 1 });
		const int _rows = max({ _tileRows, 2 * _cellReach, 1 });
		const int _tilesX = (_grid.GetColumnCount() + _columns - 1) / _columns;
		const int _tilesY = (_grid.GetRowCount() + _rows - 1) / _rows;

		for (int _color = 0; _color < colorCount; ++_color)
		{
			/* Couleur 0 : tuiles (paire, paire), 1 : (impaire, paire), 2 : (paire, impaire), 3 : (impaire, impaire) */
			const int _offsetX = _color % 2;
			const int _offsetY = _color / 2;
			const int _countX = (_tilesX + 1 - _offsetX) / 2; // Nombre de tuiles de cette couleur, en largeur
			const int _countY = (_tilesY + 1 - _offsetY) / 2;

			/*
			* Un lot = une tuile : un worker qui a fini prend la tuile suivante.
			* Les tuiles pleines de particules et les tuiles vides s'équilibrent toutes seules.
			*/
			_pool.ParallelFor(_countX * _countY, 1, [&](const int _tile, int, int)
				{
					TileArea _area;
					_area.firstColumn = (_tile % _countX * 2 + _offsetX) * _columns;
					_area.lastColumn = min(_area.firstColumn + _columns, _grid.GetColumnCount()) - 1;
					_area.firstRow = (_tile / _countX * 2 + _offsetY) * _rows;
					_area.lastRow = min(_area.firstRow + _rows, _grid.GetRowCount()) - 1;
					_body(_area);
				}); // ParallelFor attend la fin de toutes les tuiles : c'est la barrière entre deux couleurs
		}
	}

private:
	static constexpr int colorCount = 4;
};
