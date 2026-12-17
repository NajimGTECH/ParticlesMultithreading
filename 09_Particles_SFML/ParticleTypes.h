#pragma once

#include <SFML/Graphics/Color.hpp>
#include <SFML/System/Vector2.hpp>

#include <cstdint>
#include <vector>

/*
* ============================================================
* SUJET 1 - PARTICULES : LES DONNÉES
* ============================================================
*/

/*
* Tout ce qui décrit UN matériau. Un nouveau matériau = une ligne de plus dans SimulationSettings::materials,
* rien d'autre à toucher. Les valeurs par défaut ci-dessous donnent un grain « normal », sans cohésion :
* une ligne n'a besoin de préciser que ce qui change.
*/
struct MaterialSettings
{
	const char* name = "";         // Pour s'y retrouver dans la liste (le calcul ne s'en sert pas)
	float share = 1.0f;            // Part des particules créées. Relative : des parts 9 et 1 donnent 90 % et 10 %

	sf::Color restColor = sf::Color(200, 200, 200); // Couleur au repos
	sf::Color movingColor = sf::Color(255, 130, 60); // Couleur à pleine vitesse (voir SimulationSettings::colorSpeed)

	float gravityScale = 1.0f;     // Poids : la gravité de ce matériau = SimulationSettings::gravity * gravityScale
	float cohesionReach = 0.0f;    // Portée de la cohésion, en diamètres. Les grains d'un même matériau s'attirent entre eux
	float cohesionStrength = 0.0f; // Part de l'écart corrigée à chaque sous-pas. 0 : pas de cohésion (et rien n'est calculé)
};

struct Particle
{
	sf::Vector2f position;
	sf::Vector2f previousPosition; // Verlet : la vitesse est (position - previousPosition) / dt
	uint32_t material = 0;         // Numéro de la ligne dans SimulationSettings::materials. 32 bits : pas d'octets de remplissage (l'empreinte lit tous les octets)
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

	/*
	* LES MATÉRIAUX : une ligne par matériau (voir MaterialSettings pour chaque champ).
	* La liste se lit du FOND du tas vers le DESSUS : les particules sont créées en haut de la boîte, en lignes,
	* en commençant par le DERNIER matériau de la liste. Il tombe en dernier et finit sur le dessus.
	* Le premier matériau reçoit aussi les particules qui restent après les arrondis.
	* Pour ajouter un matériau : ajouter une ligne, par exemple
	*     { .name = "Gravier", .share = 0.2f, .restColor = sf::Color(150, 140, 130), .gravityScale = 1.5f },
	* (avec les { .champ = valeur }, l'ordre des champs doit suivre celui de MaterialSettings ; les autres gardent leur valeur par défaut)
	*/
	std::vector<MaterialSettings> materials =
	{
		{ .name = "Sable", .share = 0.9f, .restColor = sf::Color(60, 150, 255) },
		{ .name = "Glu", .share = 0.1f, .restColor = sf::Color(80, 200, 110), .cohesionReach = 1.6f, .cohesionStrength = 0.015f },
	};

	/* Apparition des particules (AddParticles) */
	float spawnGap = 0.5f;       // Espace entre deux particules créées côte à côte (et avec le mur), en pixels
	float spawnJitter = 0.2f;    // Décalage aléatoire de la position de départ, en pixels (+/-)
	float spawnSpeed = 0.5f;     // Vitesse de départ aléatoire, en pixels par sous-pas (+/-)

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
