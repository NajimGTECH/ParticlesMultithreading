#pragma once

#include "Profiler.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <queue>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

using namespace std;

/*
* ============================================================
* SOCLE COMMUN : pool de threads + file de tâches thread-safe
* ============================================================
*
* - Les workers sont créés une fois, dans le constructeur.
* - Submit() ajoute une tâche dans la file protégée par un mutex.
* - WaitIdle() attend que TOUTES les tâches soumises soient finies.
* - 0 thread = mode mono-thread : la tâche s'exécute tout de suite, sur le thread appelant.
* - Arrêt propre : le destructeur attend la fin des tâches puis joint chaque worker.
*
* T2 (Tristan) : une frame contient environ 150 boucles parallèles, souvent très courtes.
* Tout le temps perdu ENTRE deux boucles est donc perdu 150 fois. Le pool de départ en perdait à trois endroits :
*   1. La file : une tâche par lot, donc 3 prises du mutex par lot (ajouter, retirer, dire « fini »).
*      -> Maintenant : UNE tâche par worker, et les lots sont distribués par un compteur atomique,
*         comme le distributeur de tickets d'une boulangerie : deux threads n'ont jamais le même numéro.
*   2. Le thread principal distribuait le travail puis dormait.
*      -> Maintenant : il prend des lots comme les autres. Pour N threads de calcul : N - 1 workers + le principal.
*   3. Les réveils : un worker endormi met plusieurs microsecondes à se réveiller (il faut passer par l'OS).
*      -> Maintenant : un thread qui n'a plus de travail regarde pendant un très court instant (attente active)
*         s'il en arrive, avant de s'endormir. La boucle suivante arrive souvent juste après.
*
* Le découpage en lots ne change pas : mêmes lots en mono et en multi, donc même résultat.
*/
class ThreadPool
{
public:
	explicit ThreadPool(const int _threadCount)
	{
		for (int _index = 0; _index < _threadCount; ++_index)
		{
			workers.emplace_back(
				[this, _index](stop_token _stopToken)
				{
					Profiler::SetThreadName("Worker " + to_string(_index));
					WorkerLoop(_stopToken);
				});
		}
	}

	~ThreadPool()
	{
		try
		{
			WaitIdle();
		}
		catch (...)
		{
			// Un destructeur ne doit jamais lever d'exception : on l'ignore ici
		}
		workers.clear(); // Chaque ~jthread : request_stop() puis join(). AVANT la destruction de la file et du mutex.
	}

	ThreadPool(const ThreadPool&) = delete;            // Un pool ne se copie pas : les workers pointent sur this
	ThreadPool& operator=(const ThreadPool&) = delete;

	int GetThreadCount() const
	{
		return static_cast<int>(workers.size());
	}

	bool IsMultithreaded() const
	{
		return !workers.empty();
	}

	void Submit(function<void()> _task)
	{
		if (workers.empty())
		{
			_task(); // Mode mono-thread : pas de file, pas de verrou
			return;
		}

		{
			lock_guard<mutex> _guard(tasksMutex);
			tasks.push(std::move(_task));
			++pendingTasks;
			++queuedTasks;
		}
		taskAvailable.notify_one();
	}

	/* Attend que la file soit vide ET que plus aucun worker ne travaille */
	void WaitIdle()
	{
		WaitAllTasks();
		RethrowWorkerException();
	}

	/*
	* Découpe [0, _count[ en lots de _batchSize et exécute _body(numéro du lot, début, fin) pour chaque lot, puis attend.
	* La taille de lot ne dépend PAS du nombre de threads : les lots sont toujours les mêmes,
	* ce qui permet d'obtenir des résultats identiques en mono-thread et en multithread.
	* Seul change le thread qui exécute chaque lot.
	*/
	void ParallelFor(const int _count, const int _batchSize, const function<void(int, int, int)>& _body)
	{
		const int _batchCount = _count > 0 ? (_count + _batchSize - 1) / _batchSize : 0;
		auto _runBatch = [&](const int _batch)
		{
			const int _begin = _batch * _batchSize;
			const int _end = min(_count, _begin + _batchSize);
			_body(_batch, _begin, _end);
		};

		/* Mono, ou un seul lot : on exécute directement, sans file, sans verrou, sans atomique */
		if (workers.empty() || _batchCount <= 1)
		{
			for (int _batch = 0; _batch < _batchCount; ++_batch)
			{
				_runBatch(_batch);
			}
			return;
		}

		/*
		* Le distributeur de tickets : chaque thread prend le numéro du prochain lot, jusqu'à ce qu'il n'y en ait plus.
		* fetch_add est atomique : deux threads ne reçoivent jamais le même numéro, sans aucun mutex.
		* Le travail s'équilibre tout seul : un thread qui tombe sur des lots faciles en prend plus.
		*/
		atomic<int> _nextBatch{ 0 };
		auto _takeBatches = [&]()
		{
			try
			{
				for (int _batch = _nextBatch.fetch_add(1); _batch < _batchCount; _batch = _nextBatch.fetch_add(1))
				{
					_runBatch(_batch);
				}
			}
			catch (...)
			{
				_nextBatch.store(_batchCount); // Une erreur : les autres threads ne prennent plus de nouveaux lots
				throw;
			}
		};

		exception_ptr _mainException;
		try
		{
			/* UNE tâche par worker utile (pas plus que de lots restants pour eux), au lieu d'une tâche par lot */
			const int _helperCount = min(GetThreadCount(), _batchCount - 1);
			for (int _helper = 0; _helper < _helperCount; ++_helper)
			{
				Submit(_takeBatches);
			}

			_takeBatches(); // Le thread principal ne dort plus : il prend des lots, comme les workers
		}
		catch (...)
		{
			_mainException = current_exception();
			_nextBatch.store(_batchCount);
		}

		/*
		* On attend TOUJOURS la fin de toutes les tâches, même après une exception :
		* elles utilisent _nextBatch et _body, des variables locales qui n'existeraient plus si on sortait maintenant.
		*/
		WaitAllTasks();

		if (_mainException)
		{
			ClearWorkerException(); // On garde une seule erreur : celle du thread principal
			rethrow_exception(_mainException);
		}
		RethrowWorkerException();
	}

private:
	/* Attente active très courte : assez pour enchaîner deux boucles, trop court pour gaspiller un cœur */
	static constexpr chrono::microseconds spinDuration{ 50 };

	void WaitAllTasks()
	{
		/* D'abord regarder un court instant : les workers finissent souvent dans les microsecondes qui suivent */
		const auto _spinEnd = chrono::steady_clock::now() + spinDuration;
		while (pendingTasks.load() != 0 && chrono::steady_clock::now() < _spinEnd)
		{
			this_thread::yield();
		}

		/* Puis dormir : pendingTasks est modifié sous le verrou, donc aucun réveil ne peut être perdu */
		unique_lock<mutex> _lock(tasksMutex);
		idle.wait(_lock, [this]() { return pendingTasks.load() == 0; });
	}

	void RethrowWorkerException()
	{
		exception_ptr _exception;
		{
			lock_guard<mutex> _guard(tasksMutex);
			_exception = firstException;
			firstException = nullptr;
		}
		if (_exception)
		{
			rethrow_exception(_exception); // Une tâche a levé une exception : on la relance sur le thread qui attend
		}
	}

	void ClearWorkerException()
	{
		lock_guard<mutex> _guard(tasksMutex);
		firstException = nullptr;
	}

	void WorkerLoop(stop_token _stopToken)
	{
		while (true)
		{
			/* Attente active courte : regarder s'il arrive du travail avant de s'endormir */
			const auto _spinEnd = chrono::steady_clock::now() + spinDuration;
			while (queuedTasks.load() == 0 && !_stopToken.stop_requested() && chrono::steady_clock::now() < _spinEnd)
			{
				this_thread::yield();
			}

			function<void()> _task;
			{
				unique_lock<mutex> _lock(tasksMutex);
				const bool _hasTask = taskAvailable.wait(_lock, _stopToken, [this]() { return !tasks.empty(); });
				if (!_hasTask)
				{
					return; // Arrêt demandé et file vide
				}
				_task = std::move(tasks.front());
				tasks.pop();
				--queuedTasks;
			}

			try
			{
				_task(); // HORS du verrou : les autres workers piochent pendant ce temps
			}
			catch (...)
			{
				lock_guard<mutex> _guard(tasksMutex);
				if (!firstException)
				{
					firstException = current_exception(); // Sans ça, l'exception tuerait le programme (std::terminate)
				}
			}

			{
				lock_guard<mutex> _guard(tasksMutex);
				--pendingTasks;
				if (pendingTasks.load() == 0)
				{
					idle.notify_all();
				}
			}
		}
	}

	queue<function<void()>> tasks;
	mutex tasksMutex;                     // Protège tasks et firstException. pendingTasks et queuedTasks sont modifiés sous ce verrou
	condition_variable_any taskAvailable; // _any : se réveille aussi sur le stop_token
	condition_variable idle;
	atomic<int> pendingTasks{ 0 };        // Tâches soumises et pas encore finies (dans la file OU en cours). Atomique : lu sans verrou pendant l'attente active
	atomic<int> queuedTasks{ 0 };         // Tâches encore dans la file. Atomique : lu sans verrou pendant l'attente active
	exception_ptr firstException;

	/* Déclaré EN DERNIER : détruit en premier, donc les threads s'arrêtent avant la destruction de la file et du mutex */
	vector<jthread> workers;
};
