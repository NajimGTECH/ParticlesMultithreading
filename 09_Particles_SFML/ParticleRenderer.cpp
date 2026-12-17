#include "ParticleRenderer.h"

#include <algorithm>
#include <cmath>

void ParticleRenderer::BuildVertices(const ParticleSimulation& _simulation, ThreadPool& _pool, sf::VertexArray& _vertices, FrameProfile& _profile) const
{
	ScopedZone _totalZone("BuildVertices");
	StageScope _scope(_profile, "Sommets");

	const vector<Particle>& _particles = _simulation.GetParticles();
	const SimulationSettings& _settings = _simulation.GetSettings();
	const float _radius = _settings.radius;
	const vector<sf::Vector2f>& _frameStart = _simulation.GetFrameStartPositions();
	const float _deltaTime = _simulation.GetLastDeltaTime();

	/* Le redimensionnement peut déplacer le tableau en mémoire : on le fait AVANT de lancer les lots */
	_vertices.setPrimitiveType(sf::PrimitiveType::Triangles);
	_vertices.resize(_particles.size() * verticesPerParticle);
	if (_particles.empty())
	{
		return;
	}

	/*
	* Les dégradés sont remplis ICI, sur un seul thread, avant les lots. Ensuite les lots ne font que les lire.
	* 256 couleurs par matériau : c'est presque gratuit, et on ne calcule plus aucune couleur par particule.
	*/
	vector<ColorRamp> _ramps; // Un dégradé par ligne de la liste des matériaux
	_ramps.reserve(_settings.materials.size());
	for (const MaterialSettings& _material : _settings.materials)
	{
		_ramps.push_back(MakeRamp(_material));
	}
	const float _levelsPerSpeed = (colorLevels - 1) / _settings.colorSpeed;

	/* Accès direct aux sommets : operator[] de SFML est un appel de fonction (dans sa DLL) à chaque sommet */
	sf::Vertex* _output = &_vertices[0];

	/* La particule i écrit dans les sommets 6i à 6i + 5 : chaque lot a sa propre zone, pas de verrou */
	_pool.ParallelFor(static_cast<int>(_particles.size()), _settings.particleBatch, [&](int, const int _begin, const int _end)
		{
			ScopedZone _batchZone("BuildVerticesBatch");
			for (int _index = _begin; _index < _end; ++_index)
			{
				const Particle& _particle = _particles[_index];
				/*
				* La vitesse VUE : le déplacement pendant la frame affichée (8 sous-pas), pas pendant le dernier sous-pas.
				* Un grain coincé entre ses voisines peut faire un aller-retour de 0,6 px à chaque sous-pas (~300 px/s) :
				* après un nombre pair de sous-pas il est revenu à sa place, l'image ne bouge pas. Mesurée sur un seul
				* sous-pas, sa vitesse le colorait en orange : des grains qui « scintillent » dans un tas au repos.
				* Pour un grain qui tombe ou qui roule, les deux mesures donnent la même vitesse.
				*/
				const sf::Vector2f _velocity = (_particle.position - _frameStart[_index]) / _deltaTime;
				const float _speed = sqrt(_velocity.x * _velocity.x + _velocity.y * _velocity.y);
				const int _level = static_cast<int>(min(_speed * _levelsPerSpeed, colorLevels - 1.0f));
				const sf::Color _color = _ramps[_particle.material][_level];

				const float _left = _particle.position.x - _radius;
				const float _right = _particle.position.x + _radius;
				const float _top = _particle.position.y - _radius;
				const float _bottom = _particle.position.y + _radius;

				sf::Vertex* _quad = _output + static_cast<size_t>(_index) * verticesPerParticle;
				_quad[0] = sf::Vertex{ { _left, _top }, _color };
				_quad[1] = sf::Vertex{ { _right, _top }, _color };
				_quad[2] = sf::Vertex{ { _right, _bottom }, _color };
				_quad[3] = sf::Vertex{ { _left, _top }, _color };
				_quad[4] = sf::Vertex{ { _right, _bottom }, _color };
				_quad[5] = sf::Vertex{ { _left, _bottom }, _color };
			}
		});
}

ParticleRenderer::ColorRamp ParticleRenderer::MakeRamp(const MaterialSettings& _material)
{
	const sf::Color& _rest = _material.restColor;
	const sf::Color& _moving = _material.movingColor;
	ColorRamp _ramp;
	for (int _level = 0; _level < colorLevels; ++_level)
	{
		/* _t = 0 : au repos, _t = 1 : à pleine vitesse. Même mélange que l'ancien SpeedColor */
		const float _t = static_cast<float>(_level) / (colorLevels - 1);
		const auto _blend = [_t](const uint8_t _from, const uint8_t _to)
			{
				return static_cast<uint8_t>(_from + (_to - _from) * _t);
			};
		_ramp[_level] = sf::Color(_blend(_rest.r, _moving.r), _blend(_rest.g, _moving.g), _blend(_rest.b, _moving.b));
	}
	return _ramp;
}
