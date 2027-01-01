# No Man's Sky Live Inventory Editor (native macOS)

English | [简体中文](README.md)

Type Chinese (or any language your Mac's input methods support) into the game's chat and its naming fields (starships, frigates, discoveries, companions, bases, storage containers and more). Also edit the items in your Exosuit, starships, multi-tools, exocraft, freighter and freighter storage containers, plus your currencies, while the game is running. Changes show up in the game immediately and are saved with your save file. The panel is a local web page in your browser. Its interface is in Simplified Chinese; items can also be searched by English name or ID.

> Unofficial tool, not affiliated with Hello Games. Editing saves is at your own risk. Saves are backed up automatically at each launch, but keep your own backup too. Not recommended while playing online multiplayer.

## Screenshots

Taken while connected to the real game. The panel itself is in Chinese. Click an image to enlarge it.

[![Interceptor search](docs/images/wreck.webp)](docs/images/wreck.webp)

**Interceptor search**<br>Crashed Sentinel interceptors listed from near to far. Pick a look from the pictures; the right side shows a rotatable 3D model and the portal glyphs.

| [![Items and technology](docs/images/bag.webp)](docs/images/bag.webp) | [![Filter by part](docs/images/parts.webp)](docs/images/parts.webp) |
| --- | --- |
| **Items and technology**<br>Change amounts, lock, remove or replace items. Changes show up in the game immediately. | **Filter by part**<br>All 268 interceptor parts, one drop-down menu per position with small pictures; every pick is drawn immediately. |
| [![Planet search](docs/images/seek.webp)](docs/images/seek.webp) | [![Hotspot search](docs/images/hot.webp)](docs/images/hot.webp) |
| **Planet search**<br>Search by rings, water, storms, colours and more, with portal glyphs for each result. | **Hotspot search**<br>Filter by type, class and nearby power hotspots, with live directions. |

## Requirements

- The native macOS version of No Man's Sky on Steam, on Apple silicon (M-series)
- Xcode Command Line Tools (for `clang` and `make`): `xcode-select --install`
- Python 3, only for the maintenance tools and offline tests

## Install and use

1. Download and build:
   ```bash
   git clone https://github.com/anormlylee/nms-live-editor.git
   cd nms-live-editor
   make
   ```
2. In Steam, open the game's Properties → General → Launch Options and enter (use your real full path):
   `"/path/to/nms-live-editor/launch" %command%`
3. Launch the game from Steam, load a save, and open <http://127.0.0.1:17777> in a browser.

To turn it off, clear the launch option. Game files are never modified. The panel only accepts connections from this computer.

## Which inventories are shown

The sidebar is a collapsible tree: "Items & Technology" contains the Exosuit, starships, multi-tools, exocraft and freighter; starships and multi-tools list each one you own, and the freighter splits into the ship itself and its storage containers. Currencies, base building, Nautilon dive and ascent speed, the planet search, the interceptor search and the hotspot finder are separate entries.

The panel follows the game's own inventory screen, using the game's own checks:

- Exosuit, every starship and every multi-tool are always shown; the ones in use are marked as current.
- Exocraft: only the selected one, and only while it is summoned.
- Freighter: once you own one.
- Storage containers: on their own page under the freighter, only those built aboard. When you are too far from the freighter the game hides them, and so does the panel.

## Features

- Search: whether an item fits a slot is decided by the game itself. Uninstalled upgrade modules and slot-expansion items count as items. If you pick something for the wrong inventory, the panel tells you where it belongs.
- Supercharged slots: set or clear per slot, or for a whole technology inventory.
- Expand inventories: add slots one at a time or up to the game's limit for the current class. Slots cannot be removed. Exocraft and storage containers cannot be expanded in the game, so they cannot be here either.
- Install technology: select a technology slot to list everything that can be installed there. Upgrade modules can be installed directly: pick a module, then pick which of its stats should be at its maximum; the other stats are made as many and as high as possible too. If a game update changes the algorithm, the choice is withdrawn and the module is rolled at random, with a note in the log.
- Repair: damaged technology, damaged slots and slots blocked by broken parts, one at a time or the whole inventory, at no material cost.
- Currencies: Units, Nanites and Quicksilver, each from 0 to 4,294,967,295. Changes do not count towards "total earned" statistics.
- Unrestricted base building: the "基地建造" page has these common switches: place parts anywhere (planet bases, freighters, corvette interiors, space stations, above or below water, floating; parts hidden from the freighter build menu are listed there too), free scaling and rotation, recolouring and material changes for every part, no per-part count limits, keep attached decorations when deleting a part, and longer freighter power and connection range. Optional switches: relaxed placement checks (too close to a ship, player in the way, collisions, invalid position, must be on terrain or snapped, and so on; missing materials, count limits, planet base range and other players' bases are still enforced, and corvette assembly is unaffected), no count limits at all, exocraft geobays and base storage containers on freighters, crops in any biome, scalable prefab rooms and extractors, metal parts outside bases, oxygen and atmosphere harvesters anywhere, electromagnetic generators without hotspots, floors that do not flatten terrain, and placement on station exteriors. Two numbers can also be set: the part limit for a single corvette (normally 100) and a production and storage multiplier (bases built with more than 1 may not upload for multiplayer). Switches take effect at once and turning them off restores the original values. Only the running game is changed, never the game files, and everything resets when the game restarts. Parts you have already placed stay in your save, and some may look or behave oddly where the game would not normally allow them.
- Nautilon dive and ascent speed: the "潜艇升降" page sets how fast the Nautilon moves while you hold the dive key or the ascend key (about 85 and 62 ku/h normally, any value from 1 to 100000). Changes take effect at once and can be reset at any time. Only the running game is changed: forward speed on its own and other exocraft are unaffected, and everything resets when the game restarts. At high speeds you may damage the submarine, fall through the sea floor or shoot out of the water.
- Planet search: starting from your current system or from any 12-glyph portal address, finds matching planets from near to far. Filters: star colour, biome, biome subtype, the in-game type name of ruin planets (e.g. "The Reliquary"), size, terrain, rings, storms, water, glowing shoreline foam, sentinels, rainbows, screen filter, and the colours of sky, water, grass, leaves and sand. Several choices within one filter mean "any of these"; different filters must all match. Choose to stop after 1, 10, 100 or 1000 planets; results appear as they are found, and you can stop and resume at any time. Combinations the game can never produce (such as purple stars plus rings) are pointed out up front, and for demanding searches the panel estimates how rare a match is, how long the next one may take, and which filter is the strictest. Pick only purple ("紫") as the star colour to search purple systems only (by the game's own rules, planets there never have rings). Every planet is generated by the game's own functions; this is read-only and never touches your save. It uses at most about 6 ms per frame, so you can keep playing, and pauses in the galaxy map, menus and loading screens, or about 90 seconds after the panel is closed. Distances are estimates based on regions of about 400 light years. Each search first compares a few planets with the game's full result and stops if they differ. Biome subtypes are named after what is actually placed on the planet (ancient ruins, mushroom forest, ice pillars and so on), and only those that occur in the chosen biomes are listed; ancient ruins cover 12 ruin pieces, including statues, arches, domes and steles. Results can be opened directly in the hotspot finder.
- Interceptor search: starting from your current system or any 12-glyph portal address, lists crashed Sentinel ships from near to far as a wall of thumbnails. Click one for a rotatable 3D model and the portal glyphs of the planets it crashed on. Only corrupted planets that actually have crash sites are listed: uninhabited systems and dead, exotic, water and gas giant planets never have any. It works in two steps: put a look together first, and the side panel draws every pick immediately, filling in whatever you left open (ask for another if you like). A matching appearance seed can be computed separately: anything that takes under a minute is computed automatically, rarer looks show an estimate first, and the GPU-accelerated option is faster still. Both work backwards: the game's random numbers can be inverted, so only seeds that already have the right colours and main parts are generated, and the remaining parts are checked. With both colours chosen, one such seed is worth thousands to tens of thousands of random tries; a look that occurs once in tens of trillions takes about a minute on the CPU and about a second on an M4 Max GPU. Such a seed only describes the look; it does not mean that ship exists in the universe. Then search. Main and secondary colours are picked from swatch drop-downs with all 60 colours the game uses for interceptors plus its two fixed paint jobs; all 268 part options are sorted into one drop-down menu per position, with pictures and the game's own part codes. Options that exclude each other replace each other; use "也算上" ("count this too") to accept any of several. Menus for sub-parts appear once their parent is picked and are cleared when it changes, and a search box finds parts by Chinese name or code. The panel estimates how rare the look is, and when parts and colours can never occur together (cockpit 2 with the back cover never has two colours, for example) it names the ones responsible and stops you before searching; colours that no ship could have together with your other picks are greyed out in the menus (the black paint job always shows a second colour, for example). There are three ways to search. The quick search works out each system's look from its address by formula and only asks the game to confirm likely matches; it misses nothing and gains the most on rare looks. The one-by-one search has the game evaluate every system and keeps everything it finds, so a changed look filters those results instantly. Both reach up to 50,000 light years from the starting point. The GPU-accelerated search ("坐标搜索（GPU 加速）") sweeps whole galaxies regardless of distance and suits looks that occur once in hundreds of millions of ships. It covers purple systems first (under 20 seconds per galaxy at half speed on an M4 Max) and can move on through all 256 galaxies; systems of other colours need over two thousand tries each, tens of hours per galaxy, and come after the purple ones. It uses about half of the GPU by default; full speed is optional and may make the game stutter. There is no cap on results: stop after a chosen number or keep going until you stop it. Progress is remembered, so a search can continue after restarting the game. Every interceptor that crashes in a system looks the same, so each system is listed once; class and slots differ per crash site and are only known on arrival. Before searching, the algorithm is checked against your current system and disabled (with a log entry) if it does not match.
- Galaxy choice: when the hotspot, planet or interceptor search starts from glyphs, you can pick which of the 256 galaxies they belong to (names come from the game); it defaults to the one you are in.
  - Ships are worked out and drawn on the spot from their appearance seed: parts, paint, colours and the take-off animation are read straight from the game files installed on your Mac, read-only. The repository contains no game assets and no other tool is needed. If a game update makes them unreadable, the page says why and the search still lists locations, but without pictures or filtering by looks. Lighting differs from the game, so brightness will not match exactly.
- Hotspot finder: lists the mineral, gas and electromagnetic hotspots around you on the current planet. Pick several kinds and classes at once, and optionally require other hotspots within a given distance, e.g. "S-class Activated Indium with a power hotspot within 1000 u". Click a result for live distance, direction and coordinates (the same coordinates the Analysis Visor shows). Hotspots come from the game's own functions; this is read-only and never touches your save. Search radius is up to 60,000 u.
- Look up other planets by portal glyphs: on the hotspot page, switch to "用符文指定星球" and click the 12 portal glyphs, or paste the 12-digit code (0–9, A–F), to see that planet's resources and hotspots without travelling there. It uses the galaxy you are in unless you pick another. You can also give centre coordinates; without them the search covers 60,000 u around 0, 0, not the whole planet. The planet name shown is the one the game generates, not a player's rename. Once you arrive, live guidance to the selected hotspot starts by itself.
- Lock amount: lock an item and its stack is filled to the maximum and topped up again whenever it goes down, even if it is used up, sold, discarded or moved away (the original slot is refilled). Empty slots and technology cannot be locked. A lock is released automatically if the slot gets a different item, if the item is gone from its slot after loading or dying, or when you return to the save selection screen. Locks are not kept across game restarts.
- Packaged technology: technology dismantled from your gear into an item shows its original name, marked as removed ("已拆下"), and can be locked, removed or replaced.
- Charge: only technology the game treats as chargeable shows a percentage and a "fill" button.
- Text input: opening any naming field in the game brings up a small native input window with the current name filled in. Type with any macOS input method, press Return to confirm or Esc to cancel. The game's own keyboard input ignores input methods and strips everything outside basic Latin; this uses the input path the game keeps for Steam Big Picture mode, so the text is saved as typed. Opening chat brings up the same window; after you confirm, the text appears in the chat box and you press Return to send. To type another passage, close chat and open it again. Entering a friend code does not bring up the window; the game's own field is used.

## Save backups

Before every launch, your saves are copied to `backups/YYYYMMDD-HHMMSS/`; the latest 20 are kept.
To restore: quit the game and copy the `st_…` folder from a backup back into `~/Library/Application Support/HelloGames/NMS/`.

## How it works

- `launch`: backs up saves, then starts the game with the module loaded. If the module is missing or the backup fails, it starts the game normally without it.
- `build/nmslive.dylib`: runs on the game's main thread once per frame, edits inventories by calling the game's own functions, and serves the local panel. It checks itself against the game at start-up and disables all editing if anything does not match. It also takes over Steam's gamepad text input and shows a native window instead; for chat, it puts the typed characters straight into the game's pending character queue. These parts have their own check, and if that fails only text input is disabled and naming and chat work as the game normally does.
- `build/nmsgpu`: GPU acceleration. The module starts it only for the GPU options of seed computing and location search; it turns the chosen look into a GPU program and hands likely systems back for the game to confirm. As a separate program it uses none of the game's memory, cannot take the game down with it, and exits when the game does.
- `web/`: the panel, the item database and the interceptor renderer (`nms.js` reads game files and works out the look, `ship.js` draws it, `wreck.js` filters and works out seeds in the background). `src/looks.h` holds the appearance maths used by the quick and GPU searches. Models and textures come from the installed game's archives through the module.

Log: `~/Library/Logs/nms-live-editor.log`.

## Maintenance

- `make test`: offline tests against a mock game. Does not touch real saves. If the game and node are installed, it also reads the real game archives, read-only, to check how ship looks are worked out.
- `python3 -I tools/check_game.py`: run after a game update to check compatibility without launching the game.
- `python3 -I tools/build_items.py`: rebuild the item database.

## Credits and acknowledgements

- [NMSE](https://github.com/vectorcmdr/NMSE) by vectorcmdr (AGPL-3.0): `web/items.json` is generated from its item data and Chinese translations (see `tools/build_items.py`). This is also why this project is licensed under AGPL-3.0.
- 无人深空助手 (No Man's Sky Assistant) by [ingk23薇古斯](https://space.bilibili.com/96122177) on Bilibili: the planet and interceptor searches, their filters and colour categories are modelled on it, and its search results served as the reference answers for checking ours. The code here is written independently and includes none of its code or assets.
- Beyond Base Building mod by Babscoole and others (<https://www.nexusmods.com/nomanssky/mods/1096>): informed which building restrictions to lift and which parts to leave alone. The rules here are written independently and include none of its data files.
- NMS Glyphs Mono font by Stephan van der Feest (Ghuyajil), obtained through NMSE and released into the public domain: the outlines of the 16 portal glyphs in the panel come from it.
- [project-astro](https://github.com/dantnad/project-astro) by dantnad (MIT): its way of loading a module at game launch served as a reference. No code was copied.
- [NMS.py](https://github.com/monkeyman192/NMS.py) by monkeyman192 (MIT): its documented game data structures served as a reference, each re-checked against the macOS build. No code was copied.

Thanks to the authors of these projects and to the whole No Man's Sky modding community.

No Man's Sky and the in-game item names, text and portal glyph designs are the property of Hello Games.

## License

Released under the [GNU Affero General Public License v3.0 (AGPL-3.0)](LICENSE).
