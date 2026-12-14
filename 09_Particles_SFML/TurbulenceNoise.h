#pragma once

#include <SFML/System/Vector2.hpp>

#include <cmath>
#include <cstdint>

/*
* ============================================================
* T1 - LE BRUIT DE TURBULENCE, SANS ÉTAT PARTAGÉ (Tristan)
* ============================================================
*
* Avant : un seul mt19937 pour toute la simulation. Chaque tirage MODIFIE son état :
*   - en multi, plusieurs threads écrivent dans cet état en même temps : data race ;
*   - même avec un mutex, le nombre reçu par une particule dépend de l'ordre des tirages,
*     donc du thread le plus rapide : mono != multi.
*
* Maintenant : le bruit est une FONCTION, pas une machine à état.
*   bruit = f(graine de la scène, numéro du sous-pas, numéro de la particule)
* Mêmes entrées, même sortie, quel que soit le thread et quel que soit l'ordre.
* L'objet ne contient que des const : on peut le lire depuis tous les threads sans verrou.
*/
class TurbulenceNoise
{
public:
	TurbulenceNoise(const unsigned int _seed, const uint64_t _substep)
		: key(Mix(Mix(_seed) ^ _substep)) // Une clé différente pour chaque scène ET chaque sous-pas
	{
	}

	/* Deux valeurs de loi normale (moyenne 0, écart-type 1), une pour x et une pour y */
	sf::Vector2f Sample(const int _index) const
	{
		/* Deux nombres de 64 bits propres à cette particule, à ce sous-pas */
		const uint64_t _first = Mix(key + static_cast<uint64_t>(_index));
		const uint64_t _second = Mix(_first);

		/* On garde 24 bits (la précision d'un float) pour obtenir deux nombres uniformes */
		const float _scale = 1.0f / 16777216.0f;                                 // 1 / 2^24
		const float _uniform1 = static_cast<float>((_first >> 40) + 1) * _scale; // ]0, 1] : jamais 0, car on prend son log
		const float _uniform2 = static_cast<float>(_second >> 40) * _scale;      // [0, 1[

		/* Box-Muller : deux uniformes donnent deux valeurs normales indépendantes */
		const float _radius = std::sqrt(-2.0f * std::log(_uniform1));
		const float _angle = 6.28318530718f * _uniform2;
		return { _radius * std::cos(_angle), _radius * std::sin(_angle) };
	}

private:
	/*
	* SplitMix64 : mélange les bits d'un entier.
	* Deux entrées voisines (particules 41 et 42) donnent deux sorties sans aucun rapport.
	*/
	static uint64_t Mix(uint64_t _value)
	{
		_value += 0x9E3779B97F4A7C15ull;
		_value = (_value ^ (_value >> 30)) * 0xBF58476D1CE4E5B9ull;
		_value = (_value ^ (_value >> 27)) * 0x94D049BB133111EBull;
		return _value ^ (_value >> 31);
	}

	const uint64_t key;
};
