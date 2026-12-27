🇫🇷 **Français** · 🇬🇧 [English](README.en.md)

# Une passerelle Zigbee pour ampoules, sur ESP32-C6

Une petite carte **ESP32-C6** qui crée son propre réseau Zigbee, y accueille des ampoules de couleur et les commande depuis un téléphone : allumage, luminosité, blancs, couleurs. Ni passerelle du commerce, ni application à installer, ni cloud.

<p align="center"><img src="images/apercu.jpg" width="480" alt="Deux ampoules commandées depuis la page web de la carte (image tirée de la vidéo)"></p>

La passerelle en 45 secondes (les pages web sont celles de la carte ; les ampoules, la carte et le téléphone sont dessinés) :

<div align="center">

https://github.com/user-attachments/assets/8598af23-1968-4038-ab45-58c47c429d95

</div>

Le programme est écrit en C++ avec ESP-IDF, et entièrement commenté en français.

## Ce que fait la carte

- **Accueillir une ampoule** : on ouvre le réseau trois minutes depuis la page, avec un compte à rebours et un bouton pour le refermer.
- **Commander chaque ampoule** : allumer, éteindre, luminosité, blanc de 2000 à 6500 K, couleur.
- **Montrer son état réel** : la carte interroge chaque ampoule toutes les trente secondes et après chaque ordre. Une ampoule coupée à l'interrupteur est signalée.
- **Donner un nom** à une ampoule, ou la retirer.
- **Vérifier que l'ordre est exécuté** : l'ampoule doit y répondre. Sans réponse en une demi-seconde, l'ordre est renvoyé, puis abandonné au bout de 80 secondes au plus.

Le réseau Zigbee, les ampoules et leurs noms sont gardés après une coupure de courant.

<table>
<tr>
<td align="center"><img src="images/page-ampoule.png" width="260" alt="La commande d'une ampoule"><br>Une ampoule</td>
<td align="center"><img src="images/page-appairage.png" width="260" alt="Le réseau ouvert, avec son compte à rebours"><br>L'ajout d'une ampoule</td>
<td align="center"><img src="images/page-carte.png" width="260" alt="L'état de la carte"><br>L'état de la carte</td>
</tr>
</table>

Ces pages sont celles du programme, photographiées sur un PC avec des valeurs d'exemple.

## Matériel

**La carte** : Waveshare **ESP32-C6-DEV-KIT-N8**, avec le module **ESP32-C6-WROOM-1-N8** ([Amazon](https://www.amazon.fr/dp/B0CN66P5XY)).

| | |
|---|---|
| Processeur | ESP32-C6, RISC-V à 160 MHz |
| Mémoire | 8 Mo de flash |
| Radio | 2,4 GHz : Wi-Fi 6 et 802.15.4 (Zigbee), sur une seule antenne partagée |
| Branchement | un câble USB-C, rien à souder |

**Les ampoules** : **NOUS P3Z** (E27, blancs et couleurs, Zigbee 3.0, [Amazon](https://www.amazon.fr/dp/B0C5GJNN2L)), qui s'annoncent comme des Tuya `TS0505B`. Les ordres envoyés sont ceux du standard Zigbee ; d'autres ampoules de couleur devraient donc convenir, mais seule la P3Z a été essayée.

## Compiler et flasher

1. Installer [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c6/get-started/) (projet développé avec la version 6.1.1).
2. Brancher la carte en USB-C et relever son port (`COM11`, `/dev/ttyACM0`…).
3. Depuis la racine du dépôt :

```
idf.py build
idf.py -p <PORT> flash monitor
```

Les composants externes sont téléchargés à la première compilation, qui prend quelques minutes. `Ctrl+]` quitte le moniteur.

Après une modification de `sdkconfig.defaults`, supprimer `sdkconfig` avant de recompiler.

**Ne pas lancer `idf.py erase-flash` sur une carte en service** : il efface aussi le réseau Zigbee, et toutes les ampoules seraient à appairer de nouveau.

**Version du programme** : `PROJECT_VER` dans le `CMakeLists.txt` du projet. Elle s'affiche au démarrage et en bas de la page.

## Premier démarrage

1. Sans réseau connu, la carte crée son propre Wi-Fi, `lumi-xxxx`. **Son mot de passe s'affiche dans le moniteur** (`idf.py -p <PORT> monitor`), à la ligne « Portail ouvert ».
2. Le téléphone qui rejoint ce Wi-Fi voit s'ouvrir une page : on y choisit le réseau de la maison et on tape son mot de passe. Si elle ne s'ouvre pas, aller à `http://192.168.4.1/`.
3. La page donne la nouvelle adresse de la carte, `http://lumi-xxxx.local/`. À la première visite, on choisit le mot de passe qui protégera la page.

<table>
<tr>
<td align="center"><img src="images/page-wifi.png" width="240" alt="Le choix du Wi-Fi"><br>Le choix du Wi-Fi</td>
<td align="center"><img src="images/page-mot-de-passe.png" width="240" alt="Le choix du mot de passe de la page"><br>Le mot de passe de la page</td>
</tr>
</table>

### Ajouter une ampoule

1. Sur la page, toucher « Ouvrir le réseau pendant 3 minutes ».
2. Éteindre et rallumer l'ampoule **trois fois de suite** à l'interrupteur : elle clignote, puis rejoint la carte.
3. Elle apparaît sur la page en quelques secondes. « Renommer » lui donne un nom.

### Le bouton BOOT

Maintenu trois secondes, il fait oublier le Wi-Fi et le mot de passe de la page, puis la carte recrée son propre Wi-Fi. Le réseau Zigbee et les ampoules sont conservés.

## Pourquoi `esp-zigbee-lib` 2.1.1

La version de la pile Zigbee d'Espressif est imposée dans `components/zigbee/idf_component.yml`, et ce n'est pas un hasard.

Avec la 1.6.9, un message reçu restait parfois en attente dans la pile jusqu'à l'arrivée du suivant : l'ampoule répondait en 13 ms, mais le programme ne l'apprenait que plusieurs secondes après. Le défaut allait et venait, même dans un programme minimal, sans Wi-Fi. Les mesures sont dans le ticket [esp-zigbee-sdk#961](https://github.com/espressif/esp-zigbee-sdk/issues/961#issuecomment-8129872340).

| | 1.6.9, en mauvaise période | 2.1.1 |
|---|---|---|
| Réponse à une lecture, sans Wi-Fi | 3,5 à 7 s | **23 ms** (médiane), 235 ms au pire |
| Ordre confirmé par l'ampoule, avec Wi-Fi | 1,3 à 9 s, plus avec les renvois | **40 ms** (médiane), 0,6 s au pire |

La deuxième ligne vient, pour la 2.1.1, de 228 ordres de luminosité envoyés en douze minutes, tous exécutés. Avant de changer de version, refaire ce genre de mesure.

## Kiwibi, facultatif

La carte peut aussi être reliée à [Kiwibi](https://github.com/Stan92/kiwibi), un service pour suivre et commander ses appareils à distance, grâce au composant [kiwibi-esp-idf](https://github.com/Stan92/kiwibi-esp-idf). Il faut coller un code de connexion dans la page. Sans ce code, la carte ne contacte pas ce service et tout le reste fonctionne : elle demande seulement l'heure à un serveur public (`pool.ntp.org`).

Si la carte n'arrive pas à joindre Kiwibi, sa page dit pourquoi (mot de passe Wi-Fi refusé, clé refusée…).

## Organisation du dépôt

| Dossier | Contenu |
|---|---|
| `main` | le programme principal : démarrage, Wi-Fi, bouton |
| `components/lights` | ce qu'est une ampoule, et l'interface `ILightService` : le reste du programme ne connaît qu'elle |
| `components/zigbee` | le réseau Zigbee, l'état des ampoules, le renvoi des ordres |
| `components/web` | le serveur et les pages web |
| `components/wifi`, `components/portal` | la connexion, et le réseau que la carte crée au premier démarrage |
| `components/access` | le mot de passe de la page |
| `components/remote` | la liaison facultative avec Kiwibi |
| `components/board` | le câblage et le bouton |

## Tests

Les calculs qui ne touchent pas au matériel sont essayés sur PC, sans la carte : conversions de couleurs, état des ampoules, renvoi des ordres, noms, textes des pages, règles du portail Wi-Fi. Il faut seulement `g++` (Linux, macOS, ou WSL sous Windows) :

```
bash host_test/run.sh
```

Chaque composant concerné a un dossier `host_test`, qui n'entre pas dans le programme de la carte. La radio et le Wi-Fi s'essaient sur la carte.

## Limites

- Essayé avec deux ampoules. Dix au plus se relient directement à la carte ; au-delà, il faudrait que des ampoules relaient les autres, ce qui n'a pas été essayé.
- Le Wi-Fi fonctionne en 2,4 GHz seulement, et partage la radio avec le Zigbee.
- Le Zigbee ne démarre qu'une fois la carte connectée au Wi-Fi : la puce ne sait pas tenir en même temps son propre réseau Wi-Fi et un réseau Zigbee.
- La page est en HTTP, sans chiffrement : son mot de passe protège l'accès sur le réseau de la maison. Ne pas l'ouvrir sur Internet.
- Pas encore de commande groupée ni d'effets lumineux.
- Les textes de la page sont en français.

## Licence

Le code de ce dépôt est sous licence MIT (fichier `LICENSE`). Les composants téléchargés à la compilation gardent leur propre licence.

## Remerciements

- [ESP-IDF](https://github.com/espressif/esp-idf) et [esp-zigbee-sdk](https://github.com/espressif/esp-zigbee-sdk), d'Espressif.
- [Zigbee2MQTT](https://www.zigbee2mqtt.io/devices/P3Z.html), pour sa description de l'ampoule P3Z.

## 🍹 Offrez-moi une Caipi

Ce projet est libre et gratuit, mais les Caipirinhas ne le sont pas !

Si vous appréciez mon travail ou si ce projet vous est utile, n'hésitez pas à m'offrir une Caipi pour soutenir son développement.

[![Offrez-moi une Caipi](https://img.shields.io/badge/🍹_Offrez--moi_une_Caipi-A3E635?style=for-the-badge)](https://ko-fi.com/stan92200)

Merci pour votre soutien et à votre santé ! 💚
