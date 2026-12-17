#pragma once

#include <SFML/Graphics.hpp>

#include <array>

#include "../Common/SfmlHud.h"
#include "../Common/ThreadPool.h"

#include "ParticleSimulation.h"

using namespace std;

/*
* Fabrique les sommets à dessiner : deux triangles colorés par particule.
* La couleur dépend de la vitesse : couleur de repos du matériau (bleu, vert), orange en mouvement.
* La vitesse est celle qu'on VOIT : le déplacement depuis le début de la frame, divisé par la durée de la frame.
* (Au départ : le déplacement pendant le dernier sous-pas. Les grains qui vibrent sur place, sans bouger d'une image
* à l'autre, apparaissaient orange : le tas au repos « scintillait ».)
* Le rendu lui-même (window.draw) reste sur le thread principal : SFML l'exige.
*
* Cette classe n'a AUCUNE donnée membre : plusieurs threads peuvent l'utiliser en même temps sans risque.
* (Au départ : un cache de couleurs "mutable", rempli au fil de l'eau dans une méthode const.
* Deux threads qui ajoutent en même temps dans la même unordered_map peuvent la casser.
* Maintenant : une table remplie AVANT les lots, puis seulement lue. Lire à plusieurs est sans danger.)
*/
class ParticleRenderer
{
public:
	void BuildVertices(const ParticleSimulation& _simulation, ThreadPool& _pool, sf::VertexArray& _vertices, FrameProfile& _profile) const;

private:
	static constexpr size_t verticesPerParticle = 6; // Un carré = deux triangles
	static constexpr int colorLevels = 256;          // 256 niveaux par canal de couleur : plus fin ne se verrait pas

	/* Le dégradé repos -> mouvement d'un matériau, en colorLevels couleurs */
	using ColorRamp = array<sf::Color, colorLevels>;
	static ColorRamp MakeRamp(const MaterialSettings& _material);
};
