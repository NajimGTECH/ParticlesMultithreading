#include "ParticleSimulation.h"

#include <algorithm>
#include <cmath>
#include <limits>

ParticleSimulation::ParticleSimulation(const SimulationSettings& _settings, const unsigned int _seed)
	: settings(_settings), seed(_seed), random(_seed), stats(_settings.radius)
{
	if (settings.materials.empty())
	{
		settings.materials.push_back(MaterialSettings()); // Liste vide : un matériau par défaut plutôt qu'un plantage
	}
	grid.Configure(settings.worldWidth, settings.worldHeight, settings.radius * 2.0f);
	cohesionGroups.resize(settings.materials.size());
	for (CohesionGroup& _group : cohesionGroups)
	{
		_group.grid.Configure(settings.worldWidth, settings.worldHeight, settings.radius * 2.0f);
	}
}

void ParticleSimulation::Reset(const int _count)
{
	random.seed(seed); // Même graine = même scène : indispensable pour comparer mono et multi
	substepCounter = 0; // Sinon deux simulations « identiques » n'auraient plus le même bruit
	particles.clear();
	frameStartPositions.clear();
	for (CohesionGroup& _group : cohesionGroups)
	{
		_group.indices.clear();
	}
	AddParticles(_count);
}

void ParticleSimulation::AddParticles(const int _count)
{
	/*
	* Les nouvelles particules apparaissent en haut, rangées en lignes SANS se chevaucher :
	* deux particules créées l'une sur l'autre se repousseraient violemment et tout exploserait.
	* Les matériaux sont créés dans l'ordre INVERSE de la liste : les premières lignes (en haut) sont du dernier
	* matériau, qui finit donc sur le dessus du tas. Chacun reçoit sa part (share) des _count particules.
	*/
	const float _spacing = settings.radius * 2.0f + settings.spawnGap;
	const int _columns = static_cast<int>((settings.worldWidth - settings.radius * 2.0f) / _spacing);
	const int _rows = static_cast<int>(settings.worldHeight / _spacing);
	uniform_real_distribution<float> _jitter(-settings.spawnJitter, settings.spawnJitter);
	uniform_real_distribution<float> _speed(-settings.spawnSpeed, settings.spawnSpeed);

	/* Parts relatives : on divise par leur somme (en double, pour que les arrondis ne dépendent pas de l'ordre de la liste) */
	double _totalShare = 0.0;
	for (const MaterialSettings& _line : settings.materials)
	{
		_totalShare += max(_line.share, 0.0f);
	}
	_totalShare = max(_totalShare, numeric_limits<double>::min()); // Toutes les parts à 0 : tout va au premier matériau

	/* _materialEnd : numéro (dans cet appel) de la première particule qui n'est plus du matériau _material */
	int _material = MaterialCount() - 1;
	double _sharesSoFar = 0.0;
	const auto _nextMaterialEnd = [&]()
		{
			_sharesSoFar += max(settings.materials[_material].share, 0.0f);
			return _material == 0 ? _count : static_cast<int>(_count * (_sharesSoFar / _totalShare)); // Le premier prend le reste
		};
	int _materialEnd = _nextMaterialEnd();

	for (int _index = 0; _index < _count; ++_index)
	{
		while (_index >= _materialEnd)
		{
			--_material;
			_materialEnd = _nextMaterialEnd();
		}
		const int _column = _index % _columns;
		const int _row = (_index / _columns) % _rows;
		Particle _particle;
		_particle.position = { settings.radius + settings.spawnGap + _column * _spacing + _jitter(random), settings.radius + settings.spawnGap + _row * _spacing + _jitter(random) };
		_particle.previousPosition = _particle.position - sf::Vector2f(_speed(random), _speed(random));
		_particle.material = static_cast<uint32_t>(_material);
		/* Le matériau ne change jamais : on range le grain dans le groupe de son matériau, une fois pour toutes */
		cohesionGroups[_material].indices.push_back(static_cast<int>(particles.size()));
		particles.push_back(_particle);
		frameStartPositions.push_back(_particle.position); // Pas encore bougé : au repos à l'écran jusqu'à la prochaine frame
	}
}

void ParticleSimulation::SetThreading(const bool _multithreaded, const int _threadCount)
{
	/*
	* T2 : le thread principal travaille aussi. Pour _threadCount threads de calcul : _threadCount - 1 workers.
	* Avec _threadCount workers, on aurait un thread de trop, et les mesures « à 8 threads » seraient faussées.
	* Mono : aucun worker.
	*/
	const int _workerCount = _multithreaded ? max(_threadCount - 1, 0) : 0;
	if (_workerCount != pool->GetThreadCount())
	{
		pool.reset();                               // D'abord arrêter et joindre les anciens workers
		pool = make_unique<ThreadPool>(_workerCount);
	}
	multithreaded = _multithreaded;
	threadCount = _threadCount;
}

string ParticleSimulation::GetModeLabel() const
{
	if (!multithreaded)
	{
		return "Mono";
	}
	return "Multi, " + to_string(threadCount) + " threads";
}

void ParticleSimulation::Step(const float _deltaTime, const MouseInput& _mouse, FrameProfile& _profile)
{
	/*
	* TODO : quand multithreaded est vrai, répartir le travail sur threadCount threads.
	* Le mode mono doit rester disponible : le test compare les deux.
	*/
	const float _subDeltaTime = _deltaTime / settings.substeps;
	lastSubDeltaTime = _subDeltaTime;
	lastDeltaTime = _deltaTime;
	stats.Reset();

	/*
	* Les positions au début de la frame, pour la couleur (voir ParticleRenderer). Chaque particule n'écrit que SA case.
	* Ne sert qu'à l'affichage : la physique ne les lit jamais, l'empreinte ne les compte pas.
	*/
	frameStartPositions.resize(particles.size());
	pool->ParallelFor(GetCount(), settings.particleBatch, [this](int, const int _begin, const int _end)
		{
			for (int _index = _begin; _index < _end; ++_index)
			{
				frameStartPositions[_index] = particles[_index].position;
			}
		});

	for (int _substep = 0; _substep < settings.substeps; ++_substep)
	{
		{
			StageScope _scope(_profile, "Integration");
			Integrate(_subDeltaTime, _mouse);
		}
		{
			StageScope _scope(_profile, "Grille");
			BuildGrid();
		}
		{
			StageScope _scope(_profile, "Collisions");
			SolveCollisions();
		}
		{
			StageScope _scope(_profile, "Cohesion");
			ApplyCohesion();
		}
	}
}

void ParticleSimulation::Integrate(const float _subDeltaTime, const MouseInput& _mouse)
{
	const float _mouseRadiusSquared = settings.mouseRadius * settings.mouseRadius;

	/*
	* T1 : le bruit de ce sous-pas. Il ne garde aucun état : chaque thread peut le lire en même temps.
	* Le compteur est augmenté ICI, sur le thread principal, avant de lancer les lots.
	*/
	const TurbulenceNoise _noise(seed, substepCounter);
	++substepCounter;

	/*
	* Chaque particule ne lit et n'écrit QUE elle-même : on peut découper la boucle en lots indépendants.
	* Les lots font toujours settings.integrateBatch particules, quel que soit le nombre de threads.
	*/
	pool->ParallelFor(static_cast<int>(particles.size()), settings.integrateBatch, [&](const int, const int _begin, const int _end)
	{
		for (int _index = _begin; _index < _end; ++_index)
		{
			Particle& _particle = particles[_index];
			sf::Vector2f _acceleration(0.0f, settings.gravity * settings.materials[_particle.material].gravityScale);

			/* Turbulence : ne dépend que de la graine, du sous-pas et du NUMÉRO de la particule, jamais de l'ordre de calcul */
			const sf::Vector2f _kick = _noise.Sample(_index);
			_acceleration.x += _kick.x * settings.turbulence;
			_acceleration.y += _kick.y * settings.turbulence;

			if (_mouse.direction != 0)
			{
				const sf::Vector2f _toMouse = _mouse.position - _particle.position;
				const float _distanceSquared = _toMouse.x * _toMouse.x + _toMouse.y * _toMouse.y;
				if (_distanceSquared < _mouseRadiusSquared && _distanceSquared > 1.0f)
				{
					_acceleration += _toMouse / sqrt(_distanceSquared) * settings.mouseForce * static_cast<float>(_mouse.direction);
				}
			}

			/* Verlet : nouvelle position = position + vitesse + accélération * dt² */
			sf::Vector2f _velocity = (_particle.position - _particle.previousPosition) * settings.damping;

			/* Vitesse plafonnée à un rayon par sous-pas : une particule ne traverse jamais sa voisine */
			const float _stepSquared = _velocity.x * _velocity.x + _velocity.y * _velocity.y;
			if (_stepSquared > settings.radius * settings.radius)
			{
				_velocity *= settings.radius / sqrt(_stepSquared);
			}
			_particle.previousPosition = _particle.position;
			_particle.position += _velocity + _acceleration * (_subDeltaTime * _subDeltaTime);
		}
	});
}

void ParticleSimulation::BuildGrid()
{
	/*
	* T4 : la grille principale est triée en parallèle (voir ParallelGrid.h), en deux temps : par ligne, puis par colonne.
	* Chaque lot a ses compteurs et ses places réservées : deux threads n'écrivent jamais au même endroit.
	* Le résultat est exactement celui du tri d'origine, quel que soit le nombre de threads.
	*/
	grid.Build(*pool, GetCount(), settings.gridBatch, [this](const int _index) { return particles[_index].position; });

	/* Une grille par matériau collant : MÊME cellule que la grille principale (calculée ici, avant les collisions) */
	for (int _material = 0; _material < MaterialCount(); ++_material)
	{
		if (!HasCohesion(_material))
		{
			continue; // Pas de cohésion (le sable par exemple) : inutile de construire sa grille
		}
		CohesionGroup& _group = cohesionGroups[_material];
		const int _groupCount = static_cast<int>(_group.indices.size());
		_group.grid.Resize(_groupCount);
		for (int _rank = 0; _rank < _groupCount; ++_rank)
		{
			_group.grid.SetCell(_rank, grid.CellOf(_group.indices[_rank]));
		}
		_group.grid.Sort();
	}
}

void ParticleSimulation::SolveCollisions()
{
	/*
	* 1. Copie des positions dans l'ordre de la grille : les particules d'une même cellule, et des cellules
	*    d'une même ligne, se retrouvent côte à côte en mémoire. Les voisines sont lues d'un bloc.
	*/
	const int _count = GetCount();
	slotPositions.resize(_count);
	pool->ParallelFor(_count, settings.particleBatch, [this](int, const int _begin, const int _end)
		{
			for (int _slot = _begin; _slot < _end; ++_slot)
			{
				slotPositions[_slot] = particles[grid.ItemAt(_slot)].position;
			}
		});

	/*
	* 2. Les paires, tuile par tuile. Une particule ne touche que les cellules voisines (portée 1 cellule) :
	*    des tuiles de même couleur peuvent être traitées en même temps (voir TileColoring.h).
	*    Chaque tuile compte ses contacts dans SON lot, sans verrou, puis le fusionne une seule fois.
	*
	*    L'ORDRE compte pour la physique : on corrige les contacts une seule fois par sous-pas, chaque correction
	*    utilisant les positions déjà corrigées (et avec Verlet, une correction de position devient une vitesse).
	*    Parcourues dans l'ordre de la grille (ligne par ligne, cellule par cellule), les corrections se propagent
	*    toujours dans le même sens à travers le tas : il ne se pose jamais, les grains repartent en « petites explosions ».
	*    Dans chaque tuile, on traite donc les grains par NUMÉRO croissant, comme le code d'origine.
	*    L'ordre ne dépend toujours que des numéros et des tuiles, jamais des threads : mono == multi.
	*/
	TileColoring::ForEachTile(*pool, grid, 1, settings.tileColumns, settings.tileRows, [this](const TileArea& _tile)
		{
			/*
			* Les grains de la tuile, rangés par numéro. Une clé = numéro (32 bits du haut) + case (32 bits du bas) :
			* trier les clés range par numéro, sans relire la grille à chaque comparaison.
			* Un tableau par thread, réutilisé d'une tuile à l'autre : pas d'allocation.
			*/
			thread_local vector<uint64_t> _tileKeys;
			_tileKeys.clear();
			for (int _y = _tile.firstRow; _y <= _tile.lastRow; ++_y)
			{
				/* Les cellules d'une ligne se suivent dans la grille : une seule boucle par ligne de la tuile */
				const int _slotEnd = grid.CellEnd(grid.CellAt(_tile.lastColumn, _y));
				for (int _slot = grid.CellBegin(grid.CellAt(_tile.firstColumn, _y)); _slot < _slotEnd; ++_slot)
				{
					_tileKeys.push_back(static_cast<uint64_t>(grid.ItemAt(_slot)) << 32 | static_cast<uint32_t>(_slot));
				}
			}
			sort(_tileKeys.begin(), _tileKeys.end());

			ContactBatch _contacts = stats.MakeBatch();
			for (const uint64_t _key : _tileKeys)
			{
				CollideWithNeighbours(static_cast<int>(_key & 0xFFFFFFFFu), _contacts);
			}
			stats.Merge(_contacts); // Un verrou par tuile, et non plus un par contact
		});

	/* 3. Recopie dans les particules, et on les garde dans la boîte. Chaque particule ne dépend que d'elle-même */
	pool->ParallelFor(_count, settings.particleBatch, [this](int, const int _begin, const int _end)
		{
			for (int _slot = _begin; _slot < _end; ++_slot)
			{
				Particle& _particle = particles[grid.ItemAt(_slot)];
				_particle.position = slotPositions[_slot];
				KeepInWorld(_particle);
			}
		});
}

void ParticleSimulation::CollideWithNeighbours(const int _slot, ContactBatch& _contacts)
{
	const float _minDistance = settings.radius * 2.0f;
	const float _minDistanceSquared = _minDistance * _minDistance;

	const int _index = grid.ItemAt(_slot);
	const int _ownCell = grid.CellOf(_index);
	const int _cellX = grid.CellX(_ownCell);
	const int _cellY = grid.CellY(_ownCell);
	const int _xBegin = max(_cellX - 1, 0);
	const int _xEnd = min(_cellX + 1, grid.GetColumnCount() - 1);
	const int _yBegin = max(_cellY - 1, 0);
	const int _yEnd = min(_cellY + 1, grid.GetRowCount() - 1);

	/* Copie locale : elle reste en registre au lieu d'être relue et réécrite en mémoire à chaque voisine */
	sf::Vector2f _position = slotPositions[_slot];

	/* La cellule de la particule et ses 8 voisines : 3 lignes, chacune d'un seul bloc */
	for (int _y = _yBegin; _y <= _yEnd; ++_y)
	{
		const int _otherEnd = grid.CellEnd(grid.CellAt(_xEnd, _y));
		for (int _otherSlot = grid.CellBegin(grid.CellAt(_xBegin, _y)); _otherSlot < _otherEnd; ++_otherSlot)
		{
			if (grid.ItemAt(_otherSlot) <= _index)
			{
				continue; // Chaque paire une seule fois, quel que soit l'ordre de parcours
			}

			const sf::Vector2f _delta = _position - slotPositions[_otherSlot];
			const float _distanceSquared = _delta.x * _delta.x + _delta.y * _delta.y;
			if (_distanceSquared < _minDistanceSquared && _distanceSquared > 1e-6f)
			{
				/* Chacune recule de la moitié du chevauchement */
				const float _distance = sqrt(_distanceSquared);
				const float _overlap = _minDistance - _distance;
				const sf::Vector2f _push = _delta / _distance * (0.5f * _overlap);
				_position += _push;
				slotPositions[_otherSlot] -= _push; // L'autre particule est dans la tuile ou dans sa marge
				_contacts.Record(_overlap);
			}
		}
	}
	slotPositions[_slot] = _position; // Une seule écriture en mémoire
}

void ParticleSimulation::ApplyCohesion()
{
	/* Chaque matériau collant attire les grains du MÊME matériau. Les matériaux sont traités l'un après l'autre */
	for (int _material = 0; _material < MaterialCount(); ++_material)
	{
		if (HasCohesion(_material))
		{
			ApplyMaterialCohesion(cohesionGroups[_material], settings.materials[_material]);
		}
	}
}

void ParticleSimulation::ApplyMaterialCohesion(CohesionGroup& _group, const MaterialSettings& _material)
{
	/*
	* Deux grains proches (mais pas en contact) s'attirent un peu.
	* La portée peut dépasser une cellule : on regarde _cellReach cellules de chaque côté.
	* La grille du groupe ne contient que ce matériau : on ne teste plus le sable pour rien.
	*
	* T3 (Tristan) : la répartition des matériaux.
	*   - Un grain de glu coûte cher, un grain de sable presque rien, et toute la glu est au début de la liste.
	*     Découper par numéro donnerait toute la glu à 2 threads sur 8 : les 6 autres attendraient.
	*   - Des bandes horizontales ne suffisent pas non plus : la glu reste groupée dans 2 ou 3 bandes.
	*   - Solution : de petites tuiles, prises à la demande par les threads (une tuile = un lot du pool).
	*     Une zone chargée est coupée en plusieurs tuiles, donc partagée entre plusieurs threads.
	*   - Une paire modifie DEUX grains : on utilise les tuiles en 4 couleurs de N1 (TileColoring.h),
	*     avec la portée de la cohésion. Deux tuiles traitées en même temps n'ont aucun grain en commun.
	*/
	const float _minDistance = settings.radius * 2.0f;
	const float _minDistanceSquared = _minDistance * _minDistance;
	const float _reach = _minDistance * _material.cohesionReach;
	const float _reachSquared = _reach * _reach;
	const float _strength = _material.cohesionStrength;
	const int _cellReach = static_cast<int>(ceil(_reach / _group.grid.GetCellSize()));
	const int _lastRow = _group.grid.GetRowCount() - 1;
	const int _lastColumn = _group.grid.GetColumnCount() - 1;
	const int _count = static_cast<int>(_group.indices.size());

	/* 1. Copie compacte des positions. Chaque rang n'écrit que SA case : parallèle sans risque */
	_group.positions.resize(_count);
	pool->ParallelFor(_count, settings.particleBatch, [&](int, const int _begin, const int _end)
		{
			for (int _rank = _begin; _rank < _end; ++_rank)
			{
				_group.positions[_rank] = particles[_group.indices[_rank]].position;
			}
		});

	/*
	* 2. Les paires, tuile par tuile, couleur par couleur. Attention aux deux numérotations :
	* _rank est un rang dans la liste de la glu, PAS un numéro de particule (la table indices fait la traduction).
	* Dans une tuile, l'ordre est toujours le même (ligne par ligne, rang par rang) : même résultat en mono et en multi.
	*/
	TileColoring::ForEachTile(*pool, _group.grid, _cellReach, settings.cohesionTileColumns, settings.cohesionTileRows, [&](const TileArea& _tile)
		{
			for (int _tileRow = _tile.firstRow; _tileRow <= _tile.lastRow; ++_tileRow)
			{
				/* Les cellules d'une ligne se suivent dans la grille : une seule boucle par ligne de la tuile */
				const int _tileSlotEnd = _group.grid.CellEnd(_group.grid.CellAt(_tile.lastColumn, _tileRow));
				for (int _tileSlot = _group.grid.CellBegin(_group.grid.CellAt(_tile.firstColumn, _tileRow)); _tileSlot < _tileSlotEnd; ++_tileSlot)
				{
					const int _rank = _group.grid.ItemAt(_tileSlot);
					sf::Vector2f& _position = _group.positions[_rank];
					const int _cellX = _group.grid.CellX(_group.grid.CellOf(_rank));
					const int _cellY = _group.grid.CellY(_group.grid.CellOf(_rank));
					const int _firstX = max(_cellX - _cellReach, 0);
					const int _lastX = min(_cellX + _cellReach, _lastColumn);

					for (int _y = max(_cellY - _cellReach, 0); _y <= min(_cellY + _cellReach, _lastRow); ++_y)
					{
						const int _slotBegin = _group.grid.CellBegin(_group.grid.CellAt(_firstX, _y));
						const int _slotEnd = _group.grid.CellEnd(_group.grid.CellAt(_lastX, _y));
						for (int _slot = _slotBegin; _slot < _slotEnd; ++_slot)
						{
							const int _otherRank = _group.grid.ItemAt(_slot);
							if (_otherRank <= _rank)
							{
								continue; // Chaque paire une seule fois
							}
							sf::Vector2f& _otherPosition = _group.positions[_otherRank];

							const sf::Vector2f _delta = _otherPosition - _position;
							const float _distanceSquared = _delta.x * _delta.x + _delta.y * _delta.y;
							if (_distanceSquared < _reachSquared && _distanceSquared > _minDistanceSquared)
							{
								const float _distance = sqrt(_distanceSquared);
								const sf::Vector2f _pull = _delta / _distance * (_strength * (_distance - _minDistance));
								_position += _pull;
								_otherPosition -= _pull; // L'autre grain est dans la tuile ou dans sa marge : aucun autre thread n'y touche
							}
						}
					}
				}
			}
		});

	/* 3. Recopie dans les particules : chaque rang n'écrit que SA particule */
	pool->ParallelFor(_count, settings.particleBatch, [&](int, const int _begin, const int _end)
		{
			for (int _rank = _begin; _rank < _end; ++_rank)
			{
				particles[_group.indices[_rank]].position = _group.positions[_rank];
			}
		});
}

void ParticleSimulation::KeepInWorld(Particle& _particle) const
{
	const float _radius = settings.radius;
	_particle.position.x = clamp(_particle.position.x, _radius, settings.worldWidth - _radius);
	_particle.position.y = clamp(_particle.position.y, _radius, settings.worldHeight - _radius);
}

uint64_t ParticleSimulation::GetChecksum() const
{
	/* FNV-1a sur les octets des particules : le moindre bit différent change l'empreinte */
	uint64_t _hash = 1469598103934665603ull;
	const unsigned char* _bytes = reinterpret_cast<const unsigned char*>(particles.data());
	for (size_t _index = 0; _index < particles.size() * sizeof(Particle); ++_index)
	{
		_hash = (_hash ^ _bytes[_index]) * 1099511628211ull;
	}
	return _hash;
}