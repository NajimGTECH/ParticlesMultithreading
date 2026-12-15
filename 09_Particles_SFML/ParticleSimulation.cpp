#include "ParticleSimulation.h"

#include <algorithm>
#include <cmath>

ParticleSimulation::ParticleSimulation(const SimulationSettings& _settings, const unsigned int _seed)
	: settings(_settings), seed(_seed), random(_seed), stats(_settings.radius)
{
	grid.Configure(settings.worldWidth, settings.worldHeight, settings.radius * 2.0f);
}

void ParticleSimulation::Reset(const int _count)
{
	random.seed(seed); // Même graine = même scène : indispensable pour comparer mono et multi
	turbulenceNoise.reset();
	particles.clear();
	AddParticles(_count);
}

void ParticleSimulation::AddParticles(const int _count)
{
	/*
	* Les nouvelles particules apparaissent en haut, rangées en lignes SANS se chevaucher :
	* deux particules créées l'une sur l'autre se repousseraient violemment et tout exploserait.
	* Les premières lignes créées sont de la glu, le reste du sable.
	*/
	const float _spacing = settings.radius * 2.0f + 0.5f;
	const int _columns = static_cast<int>((settings.worldWidth - settings.radius * 2.0f) / _spacing);
	const int _rows = static_cast<int>(settings.worldHeight / _spacing);
	const int _gooCount = static_cast<int>(_count * settings.gooFraction);
	uniform_real_distribution<float> _jitter(-0.2f, 0.2f);
	uniform_real_distribution<float> _speed(-0.5f, 0.5f);

	for (int _index = 0; _index < _count; ++_index)
	{
		const int _column = _index % _columns;
		const int _row = (_index / _columns) % _rows;
		Particle _particle;
		_particle.position = { settings.radius + 0.5f + _column * _spacing + _jitter(random), settings.radius + 0.5f + _row * _spacing + _jitter(random) };
		_particle.previousPosition = _particle.position - sf::Vector2f(_speed(random), _speed(random));
		_particle.material = _index < _gooCount ? Material::Goo : Material::Sand;
		particles.push_back(_particle);
	}
}

void ParticleSimulation::SetThreading(const bool _multithreaded, const int _threadCount)
{
	if (_multithreaded == multithreaded && _threadCount == threadCount)
	{
		return; // Rien ne change : on garde les workers existants
	}
	multithreaded = _multithreaded;
	threadCount = _threadCount;
	pool.reset(); // Joint les anciens workers AVANT d'en créer de nouveaux
	pool = make_unique<ThreadPool>(multithreaded ? threadCount : 0);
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
	stats.Reset();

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

	for (Particle& _particle : particles)
	{
		sf::Vector2f _acceleration(0.0f, settings.gravity);

		/* Turbulence : un petit coup aléatoire, différent pour chaque particule et chaque sous-pas */
		_acceleration.x += turbulenceNoise(random) * settings.turbulence;
		_acceleration.y += turbulenceNoise(random) * settings.turbulence;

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
}

void ParticleSimulation::BuildGrid()
{
	/*
	* Exemple de parallélisation sûre : chaque lot n'écrit que dans SES cases cellOfItem[begin..end[,
	* et ne lit que particles[begin..end[. Pas de mutex, pas de dépendance entre lots.
	* Le tri (Sort) reste séquentiel : il dépend de l'ordre de tous les éléments.
	*/
	const int _count = static_cast<int>(particles.size());
	grid.Resize(_count);
	pool->ParallelFor(_count, batchSize, [this](int, const int _begin, const int _end)
		{
			for (int _index = _begin; _index < _end; ++_index)
			{
				grid.SetCell(_index, grid.CellIndex(particles[_index].position));
			}
		});
	grid.Sort();
}

void ParticleSimulation::SolveCollisions()
{
	/*
	* 1. Copie des positions dans l'ordre de la grille : les particules d'une même cellule, et des cellules
	*    d'une même ligne, se retrouvent côte à côte en mémoire. Les voisines sont lues d'un bloc.
	*/
	const int _count = GetCount();
	slotPositions.resize(_count);
	pool->ParallelFor(_count, batchSize, [this](int, const int _begin, const int _end)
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
	*/
	TileColoring::ForEachTile(*pool, grid, 1, settings.tileColumns, settings.tileRows, [this](const TileArea& _tile)
		{
			ContactBatch _contacts = stats.MakeBatch();
			for (int _y = _tile.firstRow; _y <= _tile.lastRow; ++_y)
			{
				/* Les cellules d'une ligne se suivent dans la grille : une seule boucle par ligne de la tuile */
				const int _slotEnd = grid.CellEnd(grid.CellAt(_tile.lastColumn, _y));
				for (int _slot = grid.CellBegin(grid.CellAt(_tile.firstColumn, _y)); _slot < _slotEnd; ++_slot)
				{
					CollideWithNeighbours(_slot, _contacts);
				}
			}
			stats.Merge(_contacts); // Un verrou par tuile, plus un par contact
		});

	/* 3. Recopie dans les particules, et on les garde dans la boîte. Chaque particule ne dépend que d'elle-même */
	pool->ParallelFor(_count, batchSize, [this](int, const int _begin, const int _end)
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

void ParticleSimulation::ApplyCohesion() // Créer un ApplyCohesionGoo (il faut rendre le code plus modulaire)
{
	/*
	* La glu : deux grains de glu proches (mais pas en contact) s'attirent un peu.
	* La portée dépasse une cellule : on regarde 2 cellules de chaque côté (5 x 5 cellules).
	*/
	const float _minDistance = settings.radius * 2.0f;
	const float _reach = _minDistance * settings.gooReach;
	const float _reachSquared = _reach * _reach;
	const int _cellReach = static_cast<int>(ceil(_reach / grid.GetCellSize()));

	for (int _index = 0; _index < static_cast<int>(particles.size()); ++_index)
	{
		if (particles[_index].material != Material::Goo)
		{
			continue;
		}
		const int _cellX = grid.CellX(grid.CellOf(_index));
		const int _cellY = grid.CellY(grid.CellOf(_index));

		for (int _y = max(_cellY - _cellReach, 0); _y <= min(_cellY + _cellReach, grid.GetRowCount() - 1); ++_y)
		{
			for (int _x = max(_cellX - _cellReach, 0); _x <= min(_cellX + _cellReach, grid.GetColumnCount() - 1); ++_x)
			{
				const int _cell = grid.CellAt(_x, _y);
				for (int _slot = grid.CellBegin(_cell); _slot < grid.CellEnd(_cell); ++_slot)
				{
					const int _other = grid.ItemAt(_slot);
					if (_other <= _index || particles[_other].material != Material::Goo)
					{
						continue;
					}

					const sf::Vector2f _delta = particles[_other].position - particles[_index].position;
					const float _distanceSquared = _delta.x * _delta.x + _delta.y * _delta.y;
					if (_distanceSquared < _reachSquared && _distanceSquared > _minDistance * _minDistance)
					{
						const float _distance = sqrt(_distanceSquared);
						const sf::Vector2f _pull = _delta / _distance * (settings.gooStrength * (_distance - _minDistance));
						particles[_index].position += _pull;
						particles[_other].position -= _pull;
					}
				}
			}
		}
	}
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