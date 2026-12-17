#pragma once

#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "../Common/SfmlHud.h"
#include "../Common/ThreadPool.h"
#include "../Common/UniformGrid.h"
#include "ContactStats.h"
#include "ParallelGrid.h"
#include "ParticleTypes.h"
#include "TileColoring.h"
#include "TurbulenceNoise.h"

using namespace std;

/*
* ============================================================
* SUJET 1 - PARTICULES : LA SIMULATION (MONO-THREAD)
* ============================================================
*
* Des dizaines de milliers de particules tombent dans une boîte et se poussent les unes les autres.
* Plusieurs matériaux, décrits dans SimulationSettings::materials (par défaut : du SABLE, et de la GLU dont les grains
* s'attirent à distance). Ajouter un matériau = ajouter une ligne dans cette liste.
* Le code est propre, mais tout tourne sur UN thread : ça rame.
* Votre travail : le rendre multithread (pool de threads, tâches), sans changer le résultat.
*
* Une frame = 8 sous-pas. Chaque sous-pas :
*   1. Integration : la gravité, la turbulence et la souris déplacent chaque particule (intégration de Verlet)
*   2. Grille      : on range les particules dans une grille, pour ne tester que les voisines
*   3. Collisions  : deux particules qui se chevauchent sont écartées, puis on les garde dans la boîte
*   4. Cohesion    : les grains proches d'un même matériau collant (la glu) s'attirent
* Le dessin est fait par ParticleRenderer.
*/
class ParticleSimulation
{
public:
	ParticleSimulation(const SimulationSettings& _settings, const unsigned int _seed);

	void Reset(const int _count);
	void AddParticles(const int _count);

	/* Le mode et le nombre de threads choisis au clavier. À VOUS de vous en servir */
	void SetThreading(const bool _multithreaded, const int _threadCount);
	string GetModeLabel() const;

	void Step(const float _deltaTime, const MouseInput& _mouse, FrameProfile& _profile);

	const vector<Particle>& GetParticles() const
	{
		return particles;
	}

	const SimulationSettings& GetSettings() const
	{
		return settings;
	}

	float GetLastSubDeltaTime() const
	{
		return lastSubDeltaTime;
	}

	/*
	* Pour la couleur : où était chaque particule au début de la dernière frame, et la durée de cette frame.
	* (position - GetFrameStartPositions()[i]) / GetLastDeltaTime() = la vitesse VUE à l'écran.
	* Toujours de la même taille que GetParticles() (Reset et AddParticles la tiennent à jour).
	*/
	const vector<sf::Vector2f>& GetFrameStartPositions() const
	{
		return frameStartPositions;
	}

	float GetLastDeltaTime() const
	{
		return lastDeltaTime;
	}

	string GetStatsLine() const
	{
		return stats.GetLine();
	}

	int GetCount() const
	{
		return static_cast<int>(particles.size());
	}

	ThreadPool& GetThreadPool() noexcept
	{
		return *pool;
	}

	uint64_t GetChecksum() const; // Empreinte des particules : deux simulations identiques ont la même

private:
	void Integrate(const float _subDeltaTime, const MouseInput& _mouse);
	void BuildGrid();
	void SolveCollisions();
	void CollideWithNeighbours(const int _slot, ContactBatch& _contacts);
	void ApplyCohesion();
	void KeepInWorld(Particle& _particle) const;

	SimulationSettings settings;
	unsigned int seed;
	mt19937 random; // Sert UNIQUEMENT à créer les particules (AddParticles, sur un seul thread). Plus jamais dans Integrate
	uint64_t substepCounter = 0; // T1 : numéro du sous-pas depuis Reset, une des entrées du bruit de turbulence
	vector<Particle> particles;
	float lastSubDeltaTime = 1.0f / 480.0f;
	float lastDeltaTime = 1.0f / 60.0f;
	vector<sf::Vector2f> frameStartPositions; // Position de chaque particule au début de la dernière frame (pour la couleur)
	ContactStats stats;
	ParallelGrid grid; // Taille de cellule = diamètre : deux particules en contact sont dans des cellules voisines. T4 : construite en parallèle
	vector<sf::Vector2f> slotPositions; // Les positions dans l'ordre de la grille, le temps des collisions

	/*
	* Cohésion : un groupe par matériau. Pour chaque matériau collant, une grille qui ne contient QUE ses grains.
	* Élément k de group.grid = particles[group.indices[k]]
	*/
	struct CohesionGroup
	{
		vector<int> indices;            // Indices des grains de ce matériau, dans l'ordre croissant
		UniformGrid grid;
		vector<sf::Vector2f> positions; // Copie compacte de leurs positions (contiguës : tient en cache)
	};
	vector<CohesionGroup> cohesionGroups; // Un groupe par ligne de settings.materials (avec la liste par défaut, cohesionGroups[1] = la glu)

	int MaterialCount() const { return static_cast<int>(settings.materials.size()); }
	bool HasCohesion(const int _material) const { return settings.materials[_material].cohesionStrength > 0.0f; }
	void ApplyMaterialCohesion(CohesionGroup& _group, const MaterialSettings& _material);

	bool multithreaded = false;
	int threadCount = 1;

	/*
	* T1 : le pool qui exécute les boucles parallèles. 0 worker en mono : tout s'exécute sur le thread appelant.
	* unique_ptr : un ThreadPool ne se copie pas et ne se déplace pas, on le recrée quand le nombre de threads change.
	* Le pool est créé une seule fois par SetThreading, pas à chaque frame.
	* T2 : il a threadCount - 1 workers, car le thread principal prend aussi des lots.
	*/
	unique_ptr<ThreadPool> pool = make_unique<ThreadPool>(0);
	/* Les tailles des lots sont dans les réglages : settings.integrateBatch, settings.particleBatch et settings.gridBatch */
};
