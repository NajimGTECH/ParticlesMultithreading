# Devlog – semaine 2 (lundi 14 → jeudi 17 décembre)

La semaine dernière, on avait surtout pris le temps de découvrir le code et de faire quelques essais pour essayer d'améliorer les performances : connecter le pool de threads au rendu, paralléliser la cohésion ou encore compter les contacts sans utiliser de verrou. Malgré ces tentatives, le programme n'était finalement pas plus rapide. Cette semaine, on a donc repris le travail plus méthodiquement.

## Lundi 14 : on s'organise

- Le matin, j'ai recloné le projet pour repartir sur une base propre. On a pris le temps de regarder le code dans son ensemble afin d'identifier les problèmes qui pouvaient limiter les performances en multithreading : le générateur aléatoire partagé, les collisions entre particules, les verrous utilisés à chaque contact, le cache de couleurs `mutable`, la grille encore entièrement séquentielle ou encore la répartition des matériaux.
- On a commencé par faire un premier benchmark pour avoir une référence : **81 ms par frame**, avec quasiment les mêmes résultats en utilisant 8 threads. Ce n'était pas étonnant puisque le programme fonctionnait encore principalement sur un seul thread.
- Vers 9 h 30, on avait réparti le travail : 4 tâches pour Tristan (T1 à T4) et 4 pour moi (N1 à N4). Pour chaque tâche, on avait défini ce qu'il fallait modifier, ce qu'on devait mesurer et les résultats attendus. On a aussi conservé une version complète du projet pour pouvoir comparer nos changements. Chacun s'occupait ensuite de coder ses propres tâches.
- En fin de matinée, on avait préparé des fiches PDF pour chaque tâche, ainsi qu'une fiche regroupant les problèmes du code d'origine. J'ai également fait le lien avec les exercices du cours MultithreadingDemo. Par exemple, le problème de répartition des matériaux correspondait directement à l'exercice `ImbalancedDemo` de la partie 03.
- À midi, Tristan a terminé **T1** : le bruit de turbulence n'utilisait plus un `mt19937` partagé, mais une fonction basée sur une graine, un sous-pas et le numéro de chaque particule. Cela permettait désormais de paralléliser l'intégration.

## Mardi 15 : N1, les collisions

- J'ai commencé par fusionner la branche du pool de threads sur laquelle on avait travaillé la semaine précédente. Il n'y a pas eu de conflit.
- Je me suis ensuite occupé des tuiles en 4 couleurs. Le principe est de traiter toutes les tuiles d'une même couleur en parallèle, puis de passer à la couleur suivante. Comme deux tuiles de même couleur ne peuvent pas modifier le même grain, on peut se passer de verrous.
- Pour vérifier que cette organisation fonctionnait correctement, j'ai également essayé de lancer toutes les tuiles en même temps, sans utiliser les couleurs. Le programme plantait dès la première frame. Avec le système des 4 couleurs, tous les tests passaient avec 2, 3, 5, 8 et 16 threads.
- L'optimisation des performances m'a demandé plusieurs essais. Parcourir les tuiles cellule par cellule rendait même l'exécution mono-thread plus lente (39 → 44,8 ms). Le tri par numéro de particule était encore moins performant (48,4 ms). La solution qui a fonctionné consistait à copier les positions dans le même ordre que celui de la grille, afin que les particules voisines soient également proches en mémoire. On est ainsi passé à **34,6 ms en mono et 9,5 ms avec 8 threads**.
- J'ai terminé cette tâche avec un commit vers 17 h 20.

## Mercredi 16 : fusion et N2

- À 8 h, on a fusionné T1 et N1 dans `main`. Les gains des deux optimisations se cumulaient bien.
- Je me suis ensuite attaqué à **N2**, qui consistait à mesurer le coût des verrous utilisés à chaque contact. Les résultats étaient assez parlants : plus on ajoutait de threads, plus le programme ralentissait, passant de 48 à 83 ms entre 1 et 8 threads.
- Pour résoudre ce problème, j'ai remplacé les mises à jour individuelles par un petit système de statistiques stockées par tuile, puis fusionnées en une seule fois. Avec cette approche, on descendait à **9,8 ms avec 8 threads**.
- J'ai également noté une piste d'optimisation pour plus tard : l'utilisation d'un quadtree. On n'a cependant pas eu le temps de l'implémenter.

## Nuit de mercredi à jeudi : dernières tâches et intégration

- On a terminé de fusionner les dernières tâches restantes :
  - **N3** : suppression du cache `mutable` dans le rendu. Une table contenant 256 couleurs par matériau est maintenant remplie avant le traitement des lots. Le rendu n'a ensuite plus qu'à lire les valeurs dont il a besoin. Le temps de traitement des sommets est passé de 1,2 à **0,29 ms en mono-thread**.
  - **N4** : amélioration du système de tests. Il compare désormais le résultat mono-thread avec plusieurs configurations (2, 3, 8 threads et le nombre de threads disponibles sur la machine), à chaque frame, en vérifiant à la fois les positions et les statistiques. Les tests prennent également en compte l'ajout de grains pendant l'exécution. Pour vérifier leur fiabilité, j'ai volontairement retiré un verrou : l'ancien système de tests ne détectait pas le problème, contrairement au nouveau.
  - **T2, T3 et T4** : améliorations du pool de threads, de la cohésion et de la grille. Le pool distribue maintenant les lots à l'aide d'un compteur atomique, tout en permettant au thread principal de participer au travail. La cohésion est découpée en petites tuiles distribuées à la demande, et le tri de la grille est parallélisé par lignes puis par colonnes.
- On a également retiré les dernières tailles de lots qui étaient encore définies directement dans le code.

## Jeudi 17 : derniers ajustements et rendu

- Vers 10 h 40, on a rassemblé toutes les modifications dans une seule branche pour pouvoir tester le résultat final.
- En lançant le programme avec la fenêtre graphique, on a remarqué deux comportements étranges : le sable ne se déposait plus correctement et semblait produire de petites explosions en continu, tandis que certains grains orange scintillaient dans les tas au repos.
- Pour corriger le premier problème, on a rétabli un traitement des grains par numéro à l'intérieur de chaque tuile, comme dans le code d'origine, tout en augmentant leur taille à 32 × 32. Pour le second, on a modifié le calcul des couleurs afin qu'il se fasse sur l'ensemble de la frame plutôt que sur le dernier sous-pas.
- À 11 h 12, on a également terminé la modularisation des matériaux : chaque matériau est maintenant défini sur une ligne. On en a profité pour réduire la proportion de glu de 25 % à 10 %.
- À 11 h 18, tout était intégré dans `main`, et le programme tournait autour de **60 FPS dans la fenêtre graphique**.
- Tristan a ensuite repris le README vers midi. Je l'ai relu et corrigé dans l'après-midi, car certaines informations faisaient encore référence à des réglages que nous avions supprimés.
- Sur ma machine, avec 60 000 grains et 8 threads, on obtient finalement **12,7 ms par frame contre 81 ms au départ**, soit une amélioration d'environ **6,4 fois**, en comparant avec une quantité de glu équivalente.
- Tous les tests passent aussi bien en Debug qu'en Release.