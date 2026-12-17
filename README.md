# ParticlesMultithreading

Une simulation de particules (sable et glu) en C++ / SFML 3, passée d'un seul thread à un programme multithread,
**sans changer le résultat** : le mode mono et le mode multi calculent exactement les mêmes positions, au bit près,
quel que soit le nombre de threads. Le sujet de départ est dans [Sujet_1_Particules.md](Sujet_1_Particules.md).

| Frame (60 000 particules, `--bench`, Release) | 1 thread | 8 threads |
|---|---|---|
| Code de départ | 108,7 ms | 111,4 ms (aucun gain avec les threads) |
| Version actuelle | 87,6 ms | **16,5 ms** (x5,3 par rapport à 1 thread, x6,8 par rapport au départ) |

Mesuré sur un AMD Ryzen 7 5700G (8 cœurs / 16 threads).
Sur un Ryzen 7 9800X3D (8 cœurs / 16 threads), même bench : 81,0 ms au départ, **12,7 ms** à 8 threads (avec 25 % de glu comme au départ).

![Graphe du bench](09_Particles_SFML/Resultats/graphe_bench.png)

**Record au défi (touche C) : 77 551 particules à 60 FPS** (Ryzen 7 9800X3D, Release, mode multi, 16 threads).
Le code de départ tenait 11 576 particules sur la même machine.

- Rapport (mesure avant, solution, mesure après pour chaque problème) : [Rapport/Rapport_Particules.pdf](Rapport/Rapport_Particules.pdf)
- Trace Perfetto : [trace_particules.json](09_Particles_SFML/Resultats/trace_particules.json),
  captures [perfetto_frame.png](09_Particles_SFML/Resultats/perfetto_frame.png) et [perfetto_sommets.png](09_Particles_SFML/Resultats/perfetto_sommets.png)


## Compiler et lancer

Ouvrir `Projet09_Sujet1_Particules.sln` (Visual Studio, x64), compiler en **Release** pour mesurer, puis F5.
Un menu s'affiche dans la console ; les mêmes modes existent en argument :

| Argument | Ce qu'il fait |
|---|---|
| (aucun) | menu dans la console |
| `--test` | compare le mono à 2, 3 et 8 threads et au nombre de threads de la machine, à chaque frame, pendant 300 frames (2 000 grains ajoutés en route) : doit afficher `TEST OK` |
| `--bench` | 60 000 particules à 1, 2, 4 et 8 threads, résultats dans `Resultats/bench_particules.csv` |
| `--capture` | capture d'écran au bout de 120 frames, puis ferme |

Dans la fenêtre :

| Touche | Action |
|---|---|
| Clic gauche / droit | attire / repousse les grains autour du curseur |
| M | bascule mono / multi |
| Haut / Bas | nombre de threads |
| C | défi : ajoute des particules tant que le programme tient 60 FPS |
| T | enregistre une seconde de trace (`trace_particules.json`, à ouvrir sur ui.perfetto.dev) |
| R, Espace, F12 | reset, pause, capture |


## Comment marche la simulation

Une frame = 8 sous-pas. Chaque sous-pas :

1. **Intégration** (Verlet) : gravité, turbulence, souris.
2. **Grille** : les particules sont rangées dans une grille (cellule = un diamètre), pour ne tester que les voisines.
3. **Collisions** : deux grains qui se chevauchent sont écartés ; puis on les garde dans la boîte.
4. **Cohésion** : les grains d'un matériau collant (la glu) s'attirent.

Une fois par frame, on construit les sommets (un carré coloré par grain : couleur de repos, orange quand il bouge) et on dessine.


## Ce qu'on a fait

Le travail est découpé en tâches : T pour Tristan, N pour Najim. Chacune a été mesurée avant et après.

| Tâche | Problème du code de départ | Solution |
|---|---|---|
| **T1** Bruit et intégration | un seul générateur aléatoire partagé : son état change à chaque tirage, donc l'ordre des threads change le résultat | bruit **sans état** (SplitMix64 + Box-Muller) qui ne dépend que de la graine, du sous-pas et du numéro de la particule ; l'intégration devient une boucle parallèle |
| **T2** Pool de threads | créer des threads ou passer par une file coûte cher, et la frame enchaîne beaucoup de petites boucles | pool persistant, lots distribués par un compteur atomique, le thread principal travaille aussi, attente active courte |
| **T3** Cohésion | toute la glu est au début de la liste : découpée par numéro, 2 threads sur 8 faisaient tout le travail | grille de la glu seule + **petites tuiles prises à la demande** par les threads |
| **T4** Grille | le tri de la grille (comptage) était séquentiel | tri parallèle en deux temps (par ligne puis par colonne), un jeu de compteurs par lot |
| **N1** Collisions | une paire modifie deux grains : deux threads peuvent écrire le même grain | **tuiles en 4 couleurs** : deux tuiles de même couleur ne se touchent jamais, elles sont traitées en même temps sans verrou |
| **N2** Statistiques | un verrou par contact pour compter les contacts du HUD | chaque tuile compte dans son lot, puis fusionne une seule fois |
| **N3** Sommets | un cache de couleurs `mutable` rempli pendant le rendu : deux threads pouvaient casser la table | table de 256 couleurs par matériau, remplie avant les lots, puis seulement lue |
| **N4** Test et réglages | le test ne comparait qu'un nombre de threads ; des tailles de lots codées en dur | test sur plusieurs nombres de threads (2, 3, 8, 16…), tous les réglages rassemblés dans `ParticleTypes.h` |

Aucune solution ne repose sur un verrou qui rendrait le calcul séquentiel. Les tailles de lots ne dépendent pas du nombre
de threads : le mono et le multi découpent le travail au même endroit, dans le même ordre, d'où le même résultat.

### Corrections de la physique, après la fusion

- **Le sable ne se posait jamais** (« petites explosions ») : les collisions corrigent les chevauchements en une seule
  passe, dont le résultat dépend de l'ordre. Dans l'ordre de la grille, l'ordre changeait à chaque sous-pas. Dans
  chaque tuile, les grains sont maintenant traités par **numéro croissant**, comme dans le code d'origine. Les tuiles de collision font 32 × 32 cellules,
  pour limiter les frontières (un grain qui change de tuile change de place dans l'ordre).
- **Des grains orange dans le tas au repos** : la couleur se calculait sur le dernier sous-pas, et des grains coincés
  font des allers-retours invisibles à l'écran. Elle se calcule maintenant sur la frame affichée (changement de rendu
  seulement).


## Ajouter ou modifier un matériau

Tout se règle dans `09_Particles_SFML/ParticleTypes.h`, dans la liste `SimulationSettings::materials`.
**Un matériau = une ligne.** Rien d'autre à toucher dans le code :

```cpp
std::vector<MaterialSettings> materials =
{
    { .name = "Sable",   .share = 0.9f, .restColor = sf::Color(60, 150, 255) },
    { .name = "Glu",     .share = 0.1f, .restColor = sf::Color(80, 200, 110), .cohesionReach = 1.6f, .cohesionStrength = 0.015f },
    { .name = "Gravier", .share = 0.2f, .restColor = sf::Color(150, 140, 130), .gravityScale = 1.5f }, // <- nouveau
};
```

| Champ | Par défaut | Rôle |
|---|---|---|
| `name` | `""` | pour s'y retrouver (le calcul ne s'en sert pas) |
| `share` | `1` | part des particules créées, relative : 9 et 1 donnent 90 % et 10 % |
| `restColor` | gris | couleur au repos |
| `movingColor` | orange | couleur à pleine vitesse (`colorSpeed`) |
| `gravityScale` | `1` | poids : gravité × ce facteur |
| `cohesionReach` | `0` | portée de l'attraction entre grains du même matériau, en diamètres |
| `cohesionStrength` | `0` | force de cette attraction ; 0 = pas de cohésion (rien n'est calculé) |

Les champs se donnent dans cet ordre ; ceux qu'on omet gardent leur valeur par défaut.
La liste se lit **du fond du tas vers le dessus** : le dernier matériau est créé en haut et finit sur le dessus.

Les autres réglages sont dans la même structure : gravité, sous-pas, turbulence, frottement de l'air (`damping`),
souris (`mouseForce`, `mouseRadius`), vitesse de la couleur (`colorSpeed`), apparition des grains (`spawnGap`,
`spawnJitter`, `spawnSpeed`), tailles des lots (`integrateBatch`, `particleBatch`, `gridBatch`) et des tuiles
(`tileColumns`, `tileRows`, `cohesionTileColumns`, `cohesionTileRows`).
Ceux du programme (nombre de particules, test, bench, capture) sont dans `ParticleAppSettings.h`.

Après toute modification : relancer `--test` (le mono et le multi doivent rester identiques) et `--bench`.


## Organisation du code

| Fichier | Rôle |
|---|---|
| `09_Particles_SFML/ParticleSimulation.*` | la simulation : intégration, grille, collisions, cohésion |
| `09_Particles_SFML/ParticleTypes.h` | les données et **tous les réglages** (matériaux compris) |
| `09_Particles_SFML/TileColoring.h` | découpage en tuiles de 4 couleurs (collisions et cohésion) |
| `09_Particles_SFML/ParallelGrid.h` | grille construite en parallèle (T4) |
| `09_Particles_SFML/TurbulenceNoise.h` | bruit de turbulence sans état (T1) |
| `09_Particles_SFML/ContactStats.*` | statistiques de contact du HUD (N2) |
| `09_Particles_SFML/ParticleRenderer.*` | construction des sommets (N3) |
| `09_Particles_SFML/ParticleWindow.*`, `ParticleTest.*`, `ParticleBench.*` | fenêtre, test mono/multi, bench |
| `Common/ThreadPool.h` | le pool de threads (T2) |
| `Common/` (autres) | grille, profileur, trace Perfetto, HUD, menu, captures |
