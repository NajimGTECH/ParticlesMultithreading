#pragma once

#include "ParticleAppSettings.h"
#include "ParticleSimulation.h"

/*
* Le test : chaque simulation multi doit donner EXACTEMENT le même résultat que la mono, à chaque frame.
* - plusieurs nombres de threads (testThreadCounts + celui de la machine), qui avancent côte à côte ;
* - on compare l'empreinte des particules ET la ligne de statistiques (contacts, pire chevauchement) ;
* - la souris attire au centre pendant un moment, et des particules sont ajoutées en cours de route.
*/
class ParticleTest
{
public:
	explicit ParticleTest(const ParticleAppSettings& _settings);

	int Run() const;

private:
	void PlayFrame(ParticleSimulation& _simulation, const int _frame, FrameProfile& _profile) const;

	const ParticleAppSettings& settings;
};
