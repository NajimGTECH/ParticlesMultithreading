#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <mutex>
#include <string>

using namespace std;

/*
* Les statistiques d'un lot de contacts, SANS verrou : un seul thread les remplit.
* On compte localement pendant la boucle de collisions, puis on fusionne UNE fois avec ContactStats::Merge.
* (Avant : un lock / unlock de mutex à chaque contact, des centaines de milliers de fois par frame.)
*/
class ContactBatch
{
public:
	explicit ContactBatch(const float _radius)
		: radius(_radius)
	{
	}

	void Record(const float _overlap)
	{
		++contacts;
		worstOverlap = max(worstOverlap, _overlap);
		const int _bucket = min(static_cast<int>(_overlap / radius * 8.0f), static_cast<int>(histogram.size()) - 1);
		++histogram[_bucket];
	}

private:
	friend class ContactStats;

	float radius = 1.0f;
	int64_t contacts = 0;
	float worstOverlap = 0.0f;
	array<int64_t, 8> histogram{}; // Chevauchement en huitièmes de rayon
};

/*
* Statistiques de contact affichées dans le HUD : nombre de contacts, pire chevauchement, histogramme.
* Thread-safe : Merge prend le verrou, une seule fois par lot.
*/
class ContactStats
{
public:
	explicit ContactStats(const float _radius);

	ContactBatch MakeBatch() const
	{
		return ContactBatch(radius);
	}

	void Merge(const ContactBatch& _batch);
	void Reset();
	string GetLine() const;

private:
	mutable mutex statsMutex;
	float radius = 1.0f;
	int64_t contacts = 0;
	float worstOverlap = 0.0f;
	array<int64_t, 8> histogram{}; // Chevauchement en huitièmes de rayon
};
