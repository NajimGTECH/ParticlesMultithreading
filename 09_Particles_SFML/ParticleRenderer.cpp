#include "ParticleRenderer.h"

#include <algorithm>
#include <cmath>

void ParticleRenderer::BuildVertices(
    const ParticleSimulation& _simulation,
    ThreadPool& _pool,
    sf::VertexArray& _vertices,
    FrameProfile& _profile) const
{
    ScopedZone _totalZone("BuildVertices");
    StageScope _scope(_profile, "Sommets");

    const vector<Particle>& _particles = _simulation.GetParticles();
    const float _radius = _simulation.GetSettings().radius;
    const float _subDeltaTime = _simulation.GetLastSubDeltaTime();

    constexpr int BATCH_SIZE = 1024;

    const int _count = static_cast<int>(_particles.size());

    // Prepare the vertex array before starting the workers.
    _vertices.setPrimitiveType(sf::PrimitiveType::Triangles);
    _vertices.resize(_particles.size() * 6);

    // Each batch writes to a separate section of the vertex array.
    _pool.ParallelFor(
        _count,
        BATCH_SIZE,
        [this, &_particles, &_vertices, _radius, _subDeltaTime]
        (int, const int _begin, const int _end)
        {
            ScopedZone _batchZone("BuildVerticesBatch");

            for (int _index = _begin; _index < _end; ++_index)
            {
                const Particle& _particle = _particles[_index];

                const sf::Vector2f _velocity =
                    (_particle.position - _particle.previousPosition) / _subDeltaTime;

                const float _speed = sqrt(
                    _velocity.x * _velocity.x +
                    _velocity.y * _velocity.y);

                const sf::Color _color = SpeedColor(_speed, _particle.material);

                // Calculate the particle rectangle.
                const float _left = _particle.position.x - _radius;
                const float _right = _particle.position.x + _radius;
                const float _top = _particle.position.y - _radius;
                const float _bottom = _particle.position.y + _radius;

                // Calculate the vertex offset.
                const size_t _offset = static_cast<size_t>(_index) * 6;

                // First triangle.
                _vertices[_offset + 0] = sf::Vertex{ { _left, _top }, _color };
                _vertices[_offset + 1] = sf::Vertex{ { _right, _top }, _color };
                _vertices[_offset + 2] = sf::Vertex{ { _right, _bottom }, _color };

                // Second triangle.
                _vertices[_offset + 3] = sf::Vertex{ { _left, _top }, _color };
                _vertices[_offset + 4] = sf::Vertex{ { _right, _bottom }, _color };
                _vertices[_offset + 5] = sf::Vertex{ { _left, _bottom }, _color };
            }
        });
}

sf::Color ParticleRenderer::SpeedColor(
    const float _speed,
    const Material _material) const
{
    const float _t = min(_speed / 500.0f, 1.0f);

    return _material == Material::Goo
        ? sf::Color(
            static_cast<uint8_t>(80 + 175 * _t),
            static_cast<uint8_t>(200 - 70 * _t),
            static_cast<uint8_t>(110 - 50 * _t))
        : sf::Color(
            static_cast<uint8_t>(60 + 195 * _t),
            static_cast<uint8_t>(150 - 20 * _t),
            static_cast<uint8_t>(255 - 195 * _t));
}