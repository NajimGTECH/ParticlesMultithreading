#include "ParticleTest.h"

#include <cstdlib>
#include <iostream>
#include <memory>
#include <set>
#include <vector>

#include "../Common/HardwareInfo.h"
#include "../Common/Profiler.h"
#include "../Common/SfmlHud.h"

ParticleTest::ParticleTest(const ParticleAppSettings& _settings)
	: settings(_settings)
{
}

int ParticleTest::Run() const
{
	/* Les nombres de threads à tester, sans doublon (set), plus celui de la machine */
	set<int> _threadCounts(settings.testThreadCounts.begin(), settings.testThreadCounts.end());
	_threadCounts.insert(HardwareInfo::DefaultThreadCount());

	ParticleSimulation _mono(settings.simulation, settings.seed);
	_mono.SetThreading(false, 1);
	_mono.Reset(settings.testCount);

	/* Une simulation par nombre de threads. unique_ptr : une simulation possède un pool, elle ne se copie pas */
	vector<unique_ptr<ParticleSimulation>> _multis;
	for (const int _threadCount : _threadCounts)
	{
		_multis.push_back(make_unique<ParticleSimulation>(settings.simulation, settings.seed));
		_multis.back()->SetThreading(true, _threadCount);
		_multis.back()->Reset(settings.testCount);
	}

	FrameProfile _profile;
	for (int _frame = 0; _frame < settings.testFrames; ++_frame)
	{
		PlayFrame(_mono, _frame, _profile);
		for (const unique_ptr<ParticleSimulation>& _multi : _multis)
		{
			PlayFrame(*_multi, _frame, _profile);

			/* Les positions, mais aussi les statistiques : un compteur mal protégé ne change pas les positions */
			if (_mono.GetChecksum() != _multi->GetChecksum() || _mono.GetStatsLine() != _multi->GetStatsLine())
			{
				cout << "TEST ECHOUE : " << _multi->GetModeLabel() << " diverge du mono a la frame " << _frame << endl;
				return EXIT_FAILURE;
			}
		}
		_profile.EndFrame(0.0);
		Profiler::Clear();
	}

	cout << "TEST OK : multi (";
	for (const int _threadCount : _threadCounts)
	{
		cout << _threadCount << " ";
	}
	cout << "threads) == mono sur " << settings.testFrames << " frames, " << _mono.GetCount() << " particules, empreinte "
		<< hex << _mono.GetChecksum() << dec << endl;
	return EXIT_SUCCESS;
}

void ParticleTest::PlayFrame(ParticleSimulation& _simulation, const int _frame, FrameProfile& _profile) const
{
	if (_frame == settings.testAddFrame)
	{
		_simulation.AddParticles(settings.testAddCount);
	}

	MouseInput _mouse;
	if (_frame >= settings.testMouseBegin && _frame < settings.testMouseEnd)
	{
		_mouse.position = { settings.simulation.worldWidth * 0.5f, settings.simulation.worldHeight * 0.5f };
		_mouse.direction = 1;
	}
	_simulation.Step(settings.deltaTime, _mouse, _profile);
}
