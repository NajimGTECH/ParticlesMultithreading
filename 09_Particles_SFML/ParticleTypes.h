#pragma once

#include <SFML/Graphics/Color.hpp>
#include <SFML/System/Vector2.hpp>

#include <cstdint>

/*
* ============================================================
* SUJET 1 - PARTICULES : LES DONNÉES
* ============================================================
*/

enum class Material : uint32_t // 32 bits : pas d'octets de remplissage dans Particle (l'empreinte lit tous les octets)
{
	Sand = 0,
	Goo = 1,

	// Nouveau matériau : l'ajouter ICI, puis augmenter materialCount et compléter la table "materials" plus bas
};

constexpr int materialCount = 2; // Nombre de valeurs dans Material (Sand, Goo)

/* Réglages propres à un matériau. strength = 0 : pas de cohésion pour ce matériau */
struct MaterialSettings
{
	float cohesionReach = 0.0f;    // Portée de la cohésion, en diamètres
	float cohesionStrength = 0.0f; // Part de l'écart corrigée à chaque sous-pas
	sf::Color restColor;           // Couleur au repos
	sf::Color movingColor;         // Couleur à pleine vitesse (voir SimulationSettings::colorSpeed)
};

struct Particle
{
	sf::Vector2f position;
	sf::Vector2f previousPosition; // Verlet : la vitesse est (position - previousPosition) / dt
	Material material = Material::Sand;
};

struct MouseInput
{
	sf::Vector2f position;
	int direction = 0; // 1 : attire, -1 : repousse, 0 : rien
};

struct SimulationSettings
{
	float worldWidth = 1600.0f;
	float worldHeight = 900.0f;
	float radius = 2.0f;
	float gravity = 900.0f;      // Pixels / s²
	int substeps = 8;            // Plus de sous-pas = des piles plus stables, mais 8 fois le travail
	float damping = 0.999f;      // Frottement de l'air
	float turbulence = 60.0f;    // Agitation aléatoire (pixels / s²), pour que les tas ne soient pas trop réguliers
	float gooFraction = 0.25f;   // Le premier quart des particules créées est de la glu

	/* Une ligne par matériau, dans l'ordre de l'enum Material. Les grains d'un même matériau s'attirent entre eux */
	MaterialSettings materials[materialCount] =
	{
		{ 0.0f, 0.0f, sf::Color(60, 150, 255), sf::Color(255, 130, 60) },   // Sand : pas de cohésion, bleu
		{ 1.6f, 0.015f, sf::Color(80, 200, 110), sf::Color(255, 130, 60) }, // Goo : vert
	};
	float mouseForce = 6000.0f;  // Clic gauche : attire, clic droit : repousse
	float mouseRadius = 180.0f;
	float colorSpeed = 500.0f;   // Vitesse (pixels / s, mesurée sur la frame affichée) à partir de laquelle une particule a sa couleur de mouvement

	/*
	* Découpage du travail en lots. Aucune de ces valeurs ne dépend du nombre de threads :
	* le mono et le multi coupent au même endroit, donc donnent le même résultat.
	*/
	int integrateBatch = 2048;   // Particules par lot pour l'intégration
	int particleBatch = 1024;    // Particules par lot pour les collisions, la cohésion et les sommets
	int gridBatch = 2048;        // T4 : particules par lot pour le tri de la grille. Un jeu de compteurs par lot : pas trop de lots
	/*
	* Taille d'une tuile de collisions, en cellules (agrandie si la portée l'exige).
	* Un grain qui passe d'une tuile à l'autre change de place dans l'ordre des corrections : le long des frontières,
	* le sable s'agite 2 à 3 fois plus. 32 x 32 plutôt que 32 x 8 : 2 fois moins de frontières, le tas au repos
	* scintille autant que dans le code d'origine (162 grains contre 155 ; 264 avec 32 x 8), pour environ 7 % de temps
	* en plus à 8 et 16 threads. Plus grand (64 x 32), les threads manquent de tuiles quand le tas est en bas : +48 %.
	*/
	int tileColumns = 32;
	int tileRows = 32;
	int cohesionTileColumns = 16; // T3 : tuiles de cohésion, plus petites : la glu, groupée en haut, est coupée en beaucoup de morceaux
	int cohesionTileRows = 8;
};
