# Système de Synchronisation pour midilooper

Ce document décrit le système de synchronisation du midilooper MIDI pour Pure Data. La synchronisation permet à plusieurs instances de midilooper de jouer ensemble en rythme, ainsi qu'avec d'autres sources MIDI ou audio.

## Architecture de Synchronisation

La synchronisation du midilooper fonctionne selon une architecture "globale" où :

1. Une horloge de tempo centrale envoie des signaux de synchronisation
2. Tous les loopers peuvent soit suivre cette horloge, soit la définir
3. La synchronisation est optionnelle mais activée par défaut

## Principes fondamentaux

### État de transport global

- Une variable d'état `transport_active` indique si le transport global est actif
- Cette variable est mise à jour via des messages de synchronisation
- Quand `transport_active=0`, les actions sont exécutées immédiatement
- Quand `transport_active=1`, les actions sont mises en attente et exécutées sur un temps musical

### Actions en attente

Le système utilise un mécanisme d'"actions en attente" (pending actions) :

1. Une action (play, record, etc.) est mise dans un état "en attente"
2. L'action sera exécutée au prochain signal de synchronisation approprié
3. Si le transport est désactivé, l'action est exécutée immédiatement

```
[Action demandée] → [transport actif ?] → Non → [Exécution immédiate]
                                         → Oui → [Mise en attente] → [Attente signal] → [Exécution]
```

### Messages de synchronisation

Les messages suivants sont utilisés pour la synchronisation :

- `transport 1/0` : Active ou désactive le transport global
- `beat <position>` : Signal de battement avec position (0-4 par défaut pour 4/4)
- `bar <numéro>` : Signal de début de mesure
- `tempo <BPM>` : Définit le tempo en BPM

## Interface de synchronisation

La synchronisation se fait via un inlet dédié qui reçoit les messages suivants :

```
[midilooper]
   |
   | ← "transport 1" (active le transport global)
   | ← "transport 0" (désactive le transport global)
   | ← "beat 1" (premier temps de la mesure)
   | ← "beat 2" (deuxième temps de la mesure)
   | ...
   | ← "bar 1" (début de la première mesure)
   | ...
   | ← "tempo 120" (définit le tempo à 120 BPM)
```

## Comportement de synchronisation

### Mode Play normal

En mode `play` avec synchronisation active :
1. L'action play est mise en attente
2. La lecture commence au prochain signal de début de mesure
3. La boucle continue de jouer, en synchronisation avec l'horloge globale
4. Si la boucle et le tempo ne correspondent pas parfaitement, le looper reste aligné sur les temps

### Mode Play Once

En mode `play_once` avec synchronisation active :
1. L'action play_once est mise en attente
2. La lecture commence au prochain signal de début de mesure
3. Le looper compte les battements reçus pendant la lecture
4. Une fois le nombre de battements correspondant à la longueur de la boucle atteint, la lecture s'arrête

L'avantage de cette approche est que le `play_once` s'arrête précisément à la fin d'un cycle musical, et non après un temps fixe en millisecondes.

### Mode Record

En mode `record` avec synchronisation active :
1. L'action record est mise en attente
2. L'enregistrement commence au prochain signal de début de mesure
3. L'enregistrement continue jusqu'à ce que l'utilisateur arrête ou change de mode
4. La longueur de la boucle sera quantifiée au nombre de battements complets

### Mode Overdub

En mode `overdub` avec synchronisation active :
1. L'action overdub est mise en attente
2. L'overdub commence au prochain signal de début de mesure
3. Les nouveaux événements sont enregistrés en synchronisation avec la lecture

## Activation/Désactivation de la synchronisation

### Sync activée par défaut

Par défaut, la synchronisation est activée (`sync_enabled=1`).

Si aucun signal de synchronisation n'est reçu, le système se comporte comme si la synchronisation était désactivée :
- Les actions sont exécutées immédiatement
- Pas d'attente de signaux de battement

### Forcer le mode asynchrone

Il est possible de désactiver explicitement la synchronisation :
```
[midilooper]
   |
   | ← "sync 0" (désactive la synchronisation)
   | ← "sync 1" (active la synchronisation)
```

## Calcul du nombre de battements par boucle

Le système calcule automatiquement le nombre de battements pour une boucle complète :

1. Si la boucle est enregistrée avec la synchronisation active :
   - Le nombre de battements est compté pendant l'enregistrement
   
2. Si la boucle est enregistrée sans synchronisation :
   - Le nombre de battements est estimé basé sur le tempo et la durée de la boucle
   - Une quantification peut être appliquée pour arrondir au nombre entier de battements le plus proche

## Avantages de cette approche

1. **Simplicité conceptuelle** : Par défaut, tout est synchronisé si un transport est présent
2. **Adaptabilité** : Le système s'adapte automatiquement à la présence ou absence de signaux de synchronisation
3. **Précision musicale** : Les actions sont alignées sur des temps musicaux, pas sur des millisecondes
4. **Comportement prévisible** : En mode play_once, la boucle s'arrête après exactement un cycle musical
5. **Flexibilité** : Possibilité de forcer le mode asynchrone si nécessaire

## Implémentation technique

Au niveau de l'implémentation, le système utilise :

1. Un drapeau `transport_active` qui indique si le transport global est actif
2. Un drapeau `sync_enabled` qui indique si la synchronisation est activée
3. Une variable `pending_action` qui stocke l'action en attente
4. Un compteur `beat_count` qui compte les battements pendant la lecture/enregistrement
5. Une variable `beats_per_loop` qui stocke le nombre de battements pour une boucle complète

Ces variables permettent au looper de s'adapter dynamiquement au contexte de synchronisation et de maintenir un comportement musical cohérent.