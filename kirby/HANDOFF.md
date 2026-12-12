# Handoff: Kirby Air Riders Recomp (read this first in a new session)

Kept short on purpose (token use). Full history: `HANDOFF_ARCHIV.md`; plan and status per item: `RELEASE_PLAN.md`
(row history in `RELEASE_PLAN_ARCHIV.md`). Read those only for a specific item.

## Repo and commits
- Code: `E:\kirby\dkb-pc-recomp`, branch `kirby`, pushed as `git push kar kirby:main` (github iiVoiX/kar). Never assets.
- Commit as `git -c user.name=iiVoiX -c user.email=iiVoiX@users.noreply.github.com commit`, message ends with the
  Co-Authored-By line. Before: copy RELEASE_PLAN.md + HANDOFF.md into `dkb-pc-recomp/kirby/`, run
  `.venv/Scripts/python tools/check_content.py --staged`.
- After each step: `tools/kar_status_page.py` (run from E:\kirby) → republish artifact
  https://claude.ai/artifact/1bNfNYTDBCw5dnjp5tXvsn

## Build
`.venv/Scripts/python tools/build_game.py --version kar458752 --expected tools/data/expected-kar458752.json --romfs build/extracted/kar458752-packed/romfs`
(from dkb-pc-recomp; ~1 min for runtime changes). FidelityFX SDK: `tools/build_ffx.py` (only when its patches change;
afterwards touch runtime/vk_fg.cpp so kar.exe relinks).

## Testing (test runs need no OK, standing permission 2026-11-14; never while WardogsClient runs)
- Never while `WardogsClient*` runs (`tasklist | grep -i wardogs`); the test script refuses then.
- Race: profile `build/profile-kar-fresh` (delete its save/, save-backup/, cache/ first), script
  `kirby/scripts/fresh_race.txt`, `TOTK_FPS_LIMIT=60`, race from frame ~3600:
  `powershell -NoProfile -ExecutionPolicy Bypass -File tools/kar_race_test.ps1 -Runs 1 -Script kirby/scripts/fresh_race.txt -Profile build/profile-kar-fresh -Out E:/kirby/<dir> -Shots '4400-5200:400' -ShotCount 3 -Env 'TOTK_FPS_LIMIT=60;...'`
- `toRace.txt` (old save) no longer reaches a race. `RAINBOW` im Shot-Check = Median-Helligkeit > 0,62, schlägt bei hellen Strecken fälschlich an. Shots are 480x270 unless `TOTK_SHOTS_FULL=1` (ultrawide looks
  squeezed in small shots).
- Log lines: `TOTK_FT_PERIOD=5` (fps per 5 s), `TOTK_TRACE=present`, `KAR_PRESENT_PROF=1`.

## State (2026-11-13)
- Race ~105 fps at 3440x1440 (bindless + shadow write-back on by default). Limit 60 shows ~20 frames > 25 ms per 5 s
  with and without frame generation (own open finding).
- Frame generation (16.7): `KAR_FG=1` runs (runtime/vk_fg.cpp, FFX optical flow + interpolation, own pacing), but the
  interpolated picture is ~a blend: the game renders no motion vectors (its DLSS class is never built in 1.3.3) and
  optical flow is noise under the game's motion blur. Tools: `KAR_FG_DUMP=<n>` (+`KAR_FG_DUMP_DIR`), `KAR_FG_DEBUG=1`.
- Open bugs: Fahrerwahl im Breitbild 2026-11-18 wie 16:9 (ein Bildpaar); Maschinenwahl nicht verglichen; Streifen oben links im Menü offen; empty speech bubble 2.6 (`KAR_POOL_BL=1` 2026-11-18: kein Unterschied); Top Ride card garbage 1/10; City Trial: schwarzer Kirby in Lava-Höhlen (3.2).

## Next
- 16.7 B2: camera motion vectors from depth + current/previous camera matrices (find the camera in game code; the
  projection hook is kar_wide.c `project_hook`, f_7005384740, aspect at +0x318, fov +0x31c), fed to
  `ffxFrameInterpolationPrepare` in vk_fg.cpp; then B3 HUD-less picture (DLSS stand-in output before the composite).
- Test `KAR_POOL_BL=1` (menu_mail2.txt, bubble at 2300).

## Stand 2026-11-17 (16.3 P3a ✅, P3b Runtime ✅)
- **P3a verifiziert:** Census Frame 1800 zeigt 14 BDA-Einträge bei 121 Import-Pools.
- **⚠ P3b verliert in einem Rennlauf das Gerät (~12 s, siehe Plan 16.3) → hinter `KAR_BDA=1`, Standard aus.**
- **P3b Runtime gebaut:** GPU-Puffer (VMA CPU_TO_GPU) mit uint32-Count-Prefix + sortierte Tabelle,
  Deskriptor-Set 3 (eine SSBO-Bindung), Pipeline-Layouts auf 4 Sets erweitert, Bindung pro CB analog Bindless.
  Testlauf der anderen Session (bis Frame 2400, Menü): kein Crash; im Rennlauf jedoch Geräteverlust (siehe oben).
- **P3b Übersetzer:** Patch 0027 committet (487db41); BDA bleibt Standard aus (`KAR_BDA`).
  Dateien: vk.h, vk_memory.c (GPU-Puffer + Set), vk_pipeline.c (Layout), vk_exec_draw.c (Bindung).
- Rücksprung: `git reset --hard pre-16.3-bda`.

## Stand 2026-11-14 (kurz)
- Testläufe von kar.exe ohne Nachfrage (Dauer-OK), nur nicht wenn WardogsClient läuft.
- Bild-gezählte Skripte (menu_*, mode_*) brauchen `TOTK_FPS_LIMIT=60`; Hinweis-Dialoge aktivieren „OK“ erst nach Scrollen bis zum Ende.
- Neu standardmäßig an: karpace (16.6a), HUD am Rand (17.3b, `hud_position`/`KAR_HUD_EDGES`/`KAR_HUD_CUTS`), Compute-Vorbau nach Treiberwechsel mit Ladebildschirm (13.3, `KAR_CS_COLD`), Codec-Event-Wiederverwendung (7.2).
- Diagnose-Schalter: `KAR_SLEEP_LOG`, `KAR_HUD_COLS`, `KAR_UBO_LOG`/`KAR_UBO_PROG`, `KAR_MUTEX_LOG` (an), `KAR_BOOT_DEMO`/`KAR_BOOT_SHOT`.
- Nächste Schritte (advisor): Dauerlauf inkl. Menü-Leerlauf und Wiederholung (3.4/12.5), Validation-Lauf (12.3, beantwortet 2.6), HUD-Schalter ins Spielmenü (15.x).


## 15.4 PC-Menü Mechanik (2026-11-17)
- Anzeige-Seite hat EINEN Wähler bei Seite+0xb90 (Index +0x260 = Seite+0xdf0); Fokus lädt ihn aus Zeile+0xc (`f_700300c5f4`).
- Weg ohne Wirkung: +0xc zuerst schreiben, dann Setter `f_7002df08c0(Wähler, idx)` (row_show). Weg mit Wirkung (Spieloption live): Setter ohne Vorab-Schreiben, dann `f_7002df110c(Wähler,1)` (row_effect).
- Sonde für Live-Wirkung: Vollbild lokal auf Zeile 0 (Schriftgröße) legen (scratchpad probe0.py), kein Commit.
- Testskripte: Eingaben zählen Ticks, Shots zählen Frames; bei >60 fps laufen Frames schneller. Lauf endet nach letztem Shot.

## Performance messen (2026-11-17)
- Rennlauf: `kar_race_test.ps1 -Script kirby/scripts/fresh_race_ms.txt -Profile <Ordner nur mit account.uid aus build/profile-kar-fresh>` (Limit aus ini, 144), Shot bei Frame 17000 als Rennbeleg; `frametime: period`-Zeilen (Minute 2 = Rennen).
- Listen/Caches liegen neben der exe (`build/kar458752/shader-cache/cs-used.bin`, `pipeline-cache.bin`), nicht im Profil. `cs-used.bin` vor Experimenten sichern und danach zurück.
- Diagnosen: `KAR_REPLAY_PROF=1` (+ `KAR_REPLAY_PROF_MS=25`), `KAR_FT_SLOW_MS=25`; „compute not indexed“ = Shader nicht im Prefetch-Index.

## Stand 2026-11-18 (kurz; Verlauf: HANDOFF_ARCHIV.md)
- **HUD am Rand (17.3c, Standard bei hud_position=edges, Air Ride):** Elementweg statt Bandschnitte, nur wenn das
  Renn-Anker-Programm (57d04d70800e9af4, `KAR_RACE_KEY`) im Bild zeichnet. Seite aus Blockwörtern: exakt 1,0,−1,0 →
  links (Platz), andere schmale → rechts (Tacho/Runde), volle Höhe mit Breite ≠ 1 (Banner) → Mitte; Karte/Liste per
  genauem Block links; alles andere ganz mittig. `KAR_HUD_ELEMENTS=0` = alte Bandschnitte. Andere Modi: kein Anker → mittig.
- **17.17 ✅:** `kar_wide_size` rechnet jede Wunschgröße auf 1440 Zeilen um (1080er Ultrawide war Bild in der Ecke).
- **13.3:** Gebrauchsliste `CSU_MAX` 2000 (Air Ride + City Trial ~1800, ~0,9 MB je vorgebaute Pipeline). Erstbesuch
  City Trial wartet; Kirby hat keinen Installer-Weg für vorbereitete Shader.
- **16.6:** 141 fps vom 17.11. nicht mehr erreichbar, Code ausgeschlossen (alte Runtime/alter Übersetzer 111–124).
- **17.18 (vertagt):** `KAR_UI_FULL=1` (aus) streckt flache Vollbild-Overlays (gelesene Slots per Reflexion);
  Zielblitz voll, weiße Wischblende nur graue Streifen → nicht Standard. Pause-Dimmer = 17.19 (geparkt, siehe Plan).
- **18.1-Fix 4cc67a6** (Use-after-free der anderen KI behoben). Andere KI arbeitet evtl. weiter: vor Commits fetch/status.
- **Test-Rezepte:** Rennen `fresh_race_ms.txt`, mit Pause `fresh_race_pause_ms.txt`, Top Ride `top_ms.txt`, Fahrschule
  `school_ms.txt`, City Trial nur bildgezählt `mode_top.txt` (TOTK_FPS_LIMIT=60, landet nicht immer). Profil: Ordner mit
  nur `account.uid`; `cs-used.bin` vor/nach jedem Lauf aus Sicherung (`E:/kirby/backup/cs-used.bak`) zurückspielen.
  Ein Lauf endet nach dem letzten Shot. Andere Auflösung: `TOTK_OUTPUT_RES`/`KAR_DISPLAY_RES`. Alte Runtime: export +
  `build_game.py --runtime … --out …` + `-Exe` (Junctions mit `cmd /c rmdir` entfernen).
- **Diagnose-Schalter:** `KAR_UI_INV`, `KAR_UI_ANCHOR`, `KAR_UI_DUMP(_AUTO)`, `KAR_UI_SKIP=<f>:k<key>`, `KAR_UI_PROBE`,
  `KAR_UI_FULL_LOG`, `KAR_HUD_COLS`, `KAR_CS_LOG`, `KAR_CS_PF_LOG`, `KAR_CS_USED_MAX`.
- **Validation (1.9, 2026-11-18):** VUID-08600 – Set 2 (Bindless) bei Draws/Dispatches nicht kompatibel gebunden, ab Menü (unabhängig von 4f37ae8). Gegenlauf KAR_BINDLESS=0 brach früh ab → wiederholen, Bind-Stellen lesen.
- **Nächst:** (2026-11-19) 18.9 ✅ (7dae53c, Validation Air Ride + City Trial sauber). 18.10 ✅ (730a2de + Dyn-UBO-Bit; kalter Test: pipeline-used/keys.bin kurz beiseitelegen, sonst kaum GPL-Links). 17.19 ✅ (`KAR_UI_BAND`: Pausen-Verlaufsstreifen über volle Breite); 2.6 geparkt (Stand in der Planzeile; nächster Schritt nativer Ampere-Code). 18.11 ✅ c2-Bank Standard an (`KAR_C2=0` aus). Dienst-Inventur: `tools/kar_service_audit.py build/extracted/kar458752/exefs/main [ns]` (3.11); Amiibo = stiller Stub (3.10). **SPIR-V-Override:** Dumps sind vor `spirv_set` (Set 0); Override-Dateien für fs mit eigenem Set brauchen `DescriptorSet 1`; 17.20 + Seitenstreifen = Nutzerentscheid. Läufe nur ohne WardogsClient. Geparkt: schwarzer Kirby (3.2). Module: `E:/kirby/backup/lack/`.

## Stand 2026-11-20 (Loop: Liste abarbeiten)
- **Loop-Regel (Nutzer):** erst kritisches Gameplay, dann Extras; vor jeder Umsetzung advisor; `get_usage` je Tick, Stopp bei 90 % weekly (ab ~87 % nichts Neues), dann Zusammenfassung + Push. Chat extrem knapp.
- **Neue Host-Stubs (ov_system.c):** nn::ldn (lokal aus, Suche leer), nn::friends (leere Listen), account LoadProfileImage (profile_image.h) + Netzwerkkonto „keins“, nn::album (MovieWriter init ok, Speichern schlägt fehl; Replays laufen), nn::ngc (nichts maskiert), nfp-Aufrufe geloggt.
- **Menü-Test-Rezept:** Profil `build/profile-kar-usercopy3` (für Modus-Einstiege Kopie nehmen), `TOTK_FPS_LIMIT=60`, Skript `500 A,560 A,700 A,950 B`, dann 4× DOWN (1700–1820) = Leiste; Hinweise: DOWN halten bis OK aktiv. Skripte `kirby/scripts/menu_*.txt`; Bildraster `tools/kar_shot_grid.py <run> <png>`; Dienste `tools/kar_service_audit.py`.
- **Weiter mit 17.21** (Nutzer wählte Variante 2: Streifen/Hintergründe in Menüs, nicht Longshot 17.20): Messung und Plan stehen in der Planzeile; Pool-Arrays jetzt bindless (`KAR_POOL_BL`, 2.7 ✅), `KAR_AMIIBO=1` = Leser ohne Figur.

- 2026-11-20: Alle 🔧-Zeilen aufgelöst (✅ belegt, ⬜ Rest offen, ⏸ wartet auf Nutzer: 9.5, 14.13). audout.c loggt Gain-Wechsel.
- 2026-11-20: 3.2 ✅ (Road Trip gespielt). 7.6 Speichern-Einträge im Spiel ausgeblendet, Bedingung offen (Label-Wahl main+0x2ccf5e0).
- 2026-11-20: 7.3 City Trial Ruckler gemessen, Ursache Gast-Sync (siehe Planzeile), nicht Shader/Pipeline.
- 2026-11-20 7.3: Ursache = Gast-Arbeit + Host-Submit; VirtualQuery-Cache + Log-Drossel committed, offen nvn2_lower-Exceptions, disk_load_from im Submit.
- 2026-11-25 7.1: Splitscreen-Eingabe fertig (P2 tritt bei, Rennen läuft), obere Hälfte 3D schwarz → nächster Schritt. Navigation heute: Menü startet auf Fahrschule, Popup schließt B@950, UP→Air Ride; Skriptzeiten = Ticks (~2,4 Frames).
- 2026-11-25 7.1: Splitscreen-Schwarz = Komposit-fs (nvn2 a6791d21435a041b) sampelt nur für y>0,5; Dump E:\kirby\sp20, GLSL sp20\comp_fs.glsl.
- 2026-11-25 7.1: Splitscreen 2P läuft (Lowering-Fix TEX.B-Scratch-Kopien unprädiziert). Offline-Kette: DKB_SHADER_DUMP → build/dkb_lower_test.exe → totk_xlate jobs.json (DMSH_STACK=1 zeigt 'Failed to find handle').
- 2026-11-25: -O2 A/B gemessen (≤10 % Gast, Rauschen) → bleibt -O1; Frame-Zeit = Submit-Wartezeit. EP-Regression nach Lowering-Fix OK.
- 2026-11-25: 7.4 ✅ (Top Ride + Road Trip 1. Etappe, Skripte angepasst).
- 2026-11-25: 18.6 ✅ (Rennuhr = Wandzeit bei 130 fps).
- 2026-11-25: 7.1 ✅ (City Trial 2P, Top Ride 2P getestet); 7.1b Tastatur+Pad als Extra.
- 2026-11-25: 14.5 ✅, 14.10 ✅.
- 2026-11-25: 14.10 nachgeprüft (Vollbild 3440/2560, Top-Ride-HUD mittig → 14.10b); toRace/soak60 an Fahrschul-Menü angepasst.
- 2026-11-25: 13.3 Release-Blocker: frischer Nutzer 4–5 min <3 fps beim ersten City Trial (Compute-Treiberbau 650-KB-Shader, synchron).
- 2026-11-25: 13.3 Seed-Prototyp (KAR_CS_SEED, aus): CS-Übersetzung ~0,8 CPU-s je Shader = Engpass → Übersetzer profilieren.
- 2026-11-25: Patch 0028 (Übersetzer 2–5x schneller bei großen CS, bytegleich) committet; build/xlate nicht neu gebaut.
- 2026-11-25: 13.3 Bind-Seed Standard an: Erstbesuch City Trial 0–78 s <20 fps statt 250–270 s (mit Patch 0028).
- 2026-11-25: 10.2 ✅ (Kill mitten im Commit → Rollback, Spielstand heil).

## Stand 2026-11-25 (Loop: Liste, Weekly ≤ 80 %)
- **Nutzerentscheide:** Einstellungen nur im Port-Overlay (ImGui), keine eigenen Einträge im Kirby-Optionsmenü (`karmenu` aus, `KAR_MENU=1` an); Blöcke 14 (offene Punkte) und 15 gestrichen/zurückgestellt.
- **FSR 3.1** (`upscaler = fsr3`): Jitter per Viewport-Versatz im Replay (vk_exec_draw.c record_fixed → vk_kar_jitter_viewport), Richtung per 40-px-Test bestätigt; Flimmer-Beweis mit stehender Kamera steht aus (B halten). FFX braucht `rec_drain`.
- **DLSS-Zusatz:** `E:/kirby/kar-dlss` (lokales git, MIT), `powershell -File build.ps1 -Sdk E:/kirby/dkb-pc-recomp/refs/dlss -Install <exe-Ordner>`; liegt in build/kar458752 (`upscaler = external`, Overlay „NVIDIA DLSS“). check_content/package_build sperren die DLLs.
- **Bildgenerierung:** Overlay-Schalter (`frame_gen`, Neustart); MV-Abdeckung im Rennen 95 %.
- **DLSS:** SDK v310.9.16 in `refs/dlss` (ignoriert). Lizenz 4e → nie in die GPL-exe. Plan: neutrale Upscaler-Schnittstelle im Repo, DLSS-Zusatz-DLL in eigenem Ordner außerhalb (eigener Code, MIT, Nutzer baut selbst, SDK lädt das Build-Skript). Keine NVIDIA-Dateien/-Namen im Repo; `package_build.py` darf sie nie einpacken.
- **Soak:** `kirby/scripts/soak_loop.txt` (A-Schleife, alle 1800 Ticks DOWN×8/A/B/UP×8).
- **Shader:** Patch 0028 nur in `build/xlate-t`; Umstellen von `build/xlate` = Nutzerfrage (warmer Cache neu).
- **Ausstehende Tests (gebündelt am Ende):** DLSS-Jitter-Richtung (KAR_DLSS_JSX/JSY); Monitor-Platzierung (`monitor = n`); Nachttest `soak_night.txt` + memlog.ps1; Bilder nach Rennende für 7.6 (Speichern-Zeile); 7.1b Tastatur als Spieler 2 mit echtem Pad (Nutzer).
- **Arbeitsliste (Reihenfolge, 2026-11-25):** 2.6 3.9 4.5 4.6 4.7 7.6 7.7 12.5 13.2 16.3 16.4 16.5 16.9 16.12 17.21 17.18 17.6 17.7 17.11 17.14 18.3 · Nutzer: NUTZERTESTS.md · zurückgestellt bleiben ⏸. Validation + Splitscreen erledigt (af00248).
- **Stand 2026-11-25 abends:** 1.12 ✅ (native Geometrie: nvn2_lower.cpp `options.geometry` bei SPH-Typ 4, nur Kirby, LEPC-Adresse fest 0x10000000; Eglantine-Absenkung + SHF.L.U64.HI, FSEL/FMUL/IMAD/I2FP/ISETP/LEA uniform, TEX-Registerzahlen; 62/69, Rest 1.12b ⏸). Diagnose: `nvn2: program … drops stage`, `bind of program … without stage(s)`. Zurückgestellt heute: 2.6, 3.9, 3.10, 4.6, 4.7, 7.6, 7.7, 17.4, 1.12b. Erledigt: 12.3, 12.5 (73 min), 4.5, 7.1b, 17.2/9/10/12/13/15, 11.4.
- **Nächst (Reihenfolge):** 13.2 Installer (Plan in der Zeile), dann 16.3/16.4/16.5/16.9/16.12, 17.21, 17.18, 17.6, 17.7, 17.11, 17.14 (braucht Discord-App-ID), 18.3. Offene Nutzerfragen: Patch 0028 (`build/xlate`), kar-dlss veröffentlichen, Discord-ID.
- **Stand 2026-11-25 22:25:** 1.12b nur noch 4/69 (0x987/0x983 lokaler Store/Load mit Uniform-Adresse). Installer 13.2 ⏸ ans Ende (Nutzerwunsch), WIP-Commit ad9aa13. Statusseite: Abschnittszähler zählt ⏸/❌ als abgeschlossen (tools/kar_status_page.py), metrics.json aktuell. Platte aufgeräumt (149 GB frei). 9.2: KAR_AUDIO_STATS zeigt Warteschlange oft leer, Hörtest = Nutzer; SDL-Get-Callback stört die Ausgabe (nicht verwenden). 11.1-Test: E:/kirby/ab/aw_run.ps1 + winctl.ps1 findet das Fenster noch nicht (FindWindow-Rückgabe leer) → offen. Nächst: 11.1-Skript reparieren oder als Nutzertest lassen, dann 16.3 ff. der Reihe nach; Installer zuletzt.
- 2026-11-26: ultrawide `KAR_UI_FULL` and `KAR_UI_COPY` default on (=0 off); vk_exec.c resolves the draw's program/targets before the UI classifiers (`vk_exec_use_prog`). Pause test script `kirby/scripts/race_pause.txt` (race_end menus, PLUS at frame 4500). Program serials drift ±1 between runs: never carry a serial from one run to the next (`KAR_PROG_WATCH`). Only the weekly limit counts for the loop (stop at 80 %).
- 2026-11-26: `BUTTON_GLYPHS=auto` shows keyboard keycaps in every pad-less test run (fonts/5.ttf + 5.map from tools/make_kar_buttonfont.py, fontTools now in .venv). The log line `vk: surface formats` lists the display's formats/colour spaces (17.7 HDR needs a non-zero colour space).
- 2026-11-26 DLSS-FG (17.6, KAR_DLSSG=1 + FRAME_GEN=dlss, add-on E:\kirby\kar-dlss kar_fg_sl.cpp, Streamline v2.14.16 in kar-dlss\streamline): device crash fixed (enumerate phys devices via proxy), swapchain crash fixed (two-call GetSwapchainImages), interface v3 per-frame inputs. Race runs, status OK, constants/tags OK, but 1.00 pictures per game picture. Ruled out: missing MV inputs (fixed), frame-based tagging flag (fixed), options thread (now on present thread), swapchain recreation, Reflex sleep (added). Next: NGX lines in verbose sl.log, log all SL return codes, count frames without depth/MV, then dev DLLs + sl.dlss_g.json showDebugText and look at the screen. Fault watch in add-on logs driver/SL AVs to kar_dlss.log; symbolize kar.exe with addr2line, SL with symb.py (scratchpad) + streamline/symbols.
- 2026-11-26 later: FSR FG inputs fixed (17.6b: slot up to 3 frames old, camera pair across a skipped key; KAR_FG_MVLOG=1 counts dropouts). Pinned llvm-mingw 20261020 unpacked in dkb-pc-recomp/toolchain/llvm-mingw-20261020 (zip in toolchain/release-dl, sha256 checked) for the installer test without MSYS2. The PC was on the Windows lock screen during the night runs: anything needing the visible output (DLSS-G, bars, HDR formats) waits for the user.
- 2026-11-27: launcher `python -m installer.launcher [--dir <game folder>]` (13.2c, colours ground #ffd7e6 accent #ee5a9b ink #2b2350 star #ffd23f), test with ab/launcher_shot.py on a scratch folder (never the real dkb.ini). Kirby reads dkb.ini (cfg.c), not totk.ini. README is English (docs/img/*.svg own art).
- 2026-11-28 AUDIO STUTTER (9.2) FIXED: game leaves AudioOutBuffer.offset uninitialised; old check offset>=size dropped every 2nd buffer in some runs (random, not fps/FG). audout.c now ignores offset, release thread uses absolute timeline; KAR_AUDIO_STATS shows released/idle/late/skipped. Earlier "FG causes it" note was wrong.
- 2026-11-28 STEAM DECK (16.8): SSH ready: `ssh -i ~/.ssh/kar_deck deck@192.168.1.170` (key added via ab/keyserve.py + s.sh; sshd enabled). Deck: SteamOS, kernel 6.11, RADV Vangogh Mesa 24.3, 14 GB, 111 GB free /home, 8 cores, distrobox+podman present. PC has no WSL. Plan (advisor): 1) ask user OK for downloads (distrobox Arch image + packages from docs/building.md, .NET SDK, uv/Py3.12); 2) meanwhile debug TOTK_SHADOW=1 device lost on Windows (ab/shadow1, rerun pinned, flip KAR_WB_SHADOW/KAR_UI_COPY/KAR_UI_FULL); 3) on Deck: --make-runtime-lib + selftest first, check FFX on Linux, find desktop display (loginctl, /run/user/1000), copy exefs/romfs/generated C by tar over ssh (no full installer), compile with nohup + capped jobs. Stopped: weekly limit 89 %.
- 2026-11-28 DECK progress: distrobox "kar" (Arch, glibc 2.44; host glibc 2.41) has build deps. ~/kar/repo = git archive + generated/ (copied); ~/kar/game = exefs + romfs (packed, 21.3 GB, complete) + totk_xlate (built) = build --out. Full build running (`build_game.py --romfs ~/kar/game/romfs --out ~/kar/game --jobs 6`, log ~/kar/build.log). Desktop = X11 :0, XAUTHORITY=/run/user/1000/xauth_*. Display kept on (xset loop). Next: run kar from container on :0, then Steam (steamos-add-to-steam; distrobox launch or bundled libs, glibc!). User wants Steam integration; Windows shadow bug parked (TOTK_SHADOW=1 alone -> device lost, KAR_WB_SHADOW=0 no help).
- 2026-11-29 DECK RUNS: kar reaches the game on the Deck (distrobox, X11 :0) with TOTK_SHADOW=0. Default shadow mode -> amdgpu ring timeout + GPU reset (same bug as Windows TOTK_SHADOW=1 device lost). Fixed: fiber entry stack alignment (2e647fa). Container needs noto-fonts (installed). Next: Steam entry (launch script via distrobox, TOTK_SHADOW=0 in the script), then the shadow bug.
- 2026-11-29 SHADOW HANG (16.8): repro on Windows: TOTK_MEMORY=import TOTK_SHADOW=1 -> device lost at submission 7; DKB_SKIP_COMPUTE=1 avoids it; every KAR_CS_BISECT range crashes. Not WB_SHADOW/UBO snapshot/UI/tex alias/hash. Pending/written balanced (KAR_SHADOW_DIAG). Candidate (advisor): GPU-pending ranges recorded before the same submit's shadow sync block the CPU input copy. Uncommitted diag edits in vk_memory.c/vk_exec_draw.c. Deck: import mode ~12 fps in race, 19 % sys time; compute pipelines (1 MB SPIR-V, 2-7 s each) rebuilt every run (Mesa cache does not keep them; "cache full" was wrong). Deck changes to revert at the end: KDE powermanagementprofilesrc idle/suspend, xset loop, ping loop, sshd+key, distrobox kar, perf/gdb/noto in container, ~/kar.
- 2026-11-29 DECK SHADOW: with 1b47260 the full race_end script runs on the Deck in default (shadow) mode, race renders correctly (ab/shots7). One earlier run (race6) lost the device at the race load with heaps over budget; budget fallback committed (not proven). Race fps on Deck ~8-19 (mostly 10-12), same as import mode. Next: Deck perf (CPU profile in race, compute pipeline rebuilds 2-7 s each run), gaming-mode test, then revert Deck changes.
- 2026-11-29 DECK PERF (desktop mode, shadow): race 14-16 fps frame-aligned (shots7). Mid-race: GPU busy 57 %, no thread pinned (max 65 %), CPU 66 % idle; perf: guest 83 %, rec_main 7 %, clock_gettime 5 %. Every run rebuilds 158 compute pipelines = 664 s compile on 4 threads (Mesa cache does not hit). Next: why compute pipelines miss the cache (SPIR-V differs per run? KAR_APP_PIPELINE_CACHE=1), then rec_main/clock_gettime spinning.
- 2026-11-29 DECK GAMING MODE: Steam launch works (appid 2577320010, rungameid 11069505154309947392; kirby.sh TEMPORARILY has test env, backup kirby.sh.bak). Steam sets MESA_SHADER_CACHE_DIR per game (5G) -> first start compiles ~1400 distinct compute variants (0.5-1.5 MB SPIR-V, 1-7 s each) for ~25 min, game near-stalled; then ~16 fps. Second start: device lost at race load (frame 3063): heap0 3267/3072, heap1 6003/5940 MiB, kernel "Not enough memory for command submission". Same crash once in desktop (race6), passed once (race7): GPU memory at the edge. Blockers: GPU memory at race load (~9.2 GB), compute variant count/size.
- 2026-11-29 DECK MEMORY: race-load device loss was ASTC scratch per texture held until batch end (~4 GiB). c7e53aa shares one scratch per command buffer; gaming-mode Steam launch then ran the whole race (ab/shots11), race ~12.5 fps (frames 5500-7000). One run only. kirby.sh restored (no test env). Note: Steam ignores a launch while kar runs; never rm last-run.err of a running instance.
- 2026-11-29 06:10 DECK WARM: 3rd gaming-mode start: 6 compute builds, builders 5 % -> compile waits ruled out when warm (Steam 5G cache hits; desktop rebuilds were the 1G default cache). shots12 (every 250 frames, perf trace in last-run.err) still on the Deck, fetch first. "12,5 fps" was a mixed window. Lead: frame = submit wait (HANDOFF 2026-11-25); Deck GPU 57 %, top thread 65 % -> check serialization. Device profile "Steam Deck" exists in cfg (check what it sets; passes still 2560x1440).
- 2026-11-29 06:30 DECK FPS NEXT: Deck profile (cfg.c DECK[]) sets 1280x800 out, fifo, 40 fps, RENDER_SCALE game. Kirby always renders its output at 1440 rows (kar_wide.c kar_wide_size; ov_system GetDefaultDisplayResolution), handheld 1080: internal res not reducible yet. GPU only 57 % busy -> likely CPU/GPU serialization (frame = submit wait, as on PC 2026-11-25). Next when Deck is up: fetch shots12 times + last-run.err (perf trace, warm gaming-mode race) and read the per-frame split (replay / fence wait / pacing); then decide (overlap CPU and GPU vs pixels).
- 2026-11-29 11:00 DECK RACE SPLIT (warm, gaming mode, KAR_FT_SLOW_MS=70, slow1.err): race ~10 fps (shots12 f05750-06750 103 s/1000, shots13 f06000-07000 95 s/1000). Frames 6000-7000: avg 96.6 ms = replay 26.5, fence/present 0, pacing 0, xlate/pipe/tex 0 -> ~70 ms outside the measured parts (guest time or guest-side waits). Top guest thread ~65 % busy.
- 2026-11-29 12:00 DECK RACE CAUSE: frames 6000-6750 warm gaming mode: GPU busy 17 %, main guest thread ~60 % user CPU (6 s/10 s), others ~17 %; 461k page faults/s (uffd write watch, ~0.16 core sys spread over non-main threads). REPLAY_ASYNC=1: 88 s vs 95 s per 1000 race frames (+8 %, shots15 vs shots13). Hot guest functions are plain game code (FP math, no spin). => premature, see next line.
- 2026-11-29 12:40 TIMING: race clock follows wall time at any fps (Deck shots12: 51 s game in 500 frames; PC limit 30: 16.7 s in 500 frames). PC limit 60 vs 30: busiest guest thread 38.2 % at 53.7 fps vs 21.2 % at 29.5 fps = ~7 ms CPU per frame both -> dt scaling, not multi-step. Deck needs ~55 ms per frame on that thread = ~8x PC, more than CPU speed explains. Next on Deck (read only): top tid by utime, MHz + governor, perf stat cycles/instructions/dTLB-load-misses on that tid (TLB: 4 KiB pages under uffd-wp?). Deck was offline at 12:40.
- 2026-11-29 13:30 DECK CAUSE (WITHDRAWN 14:30, see below): KAR_FNCOUNT=6000,6500 (race) PC vs Deck: calls/frame 0.54 M vs 1.42 M; hot sim functions (f_70055ffb00, f_7005622e60: 1.3 vs 9.3/frame; f_700560a5cc 2412 vs 17887) ~7x per frame -> fixed-step simulation catching up wall time: slow frame -> more steps -> slower (spiral). Main thread on Deck: IPC 1.5, few dTLB misses, clock 1.0-2.3 GHz (powersave). Per-step cost on Deck near 16.7 ms is an ESTIMATE (thread only 55-60 % busy, waits unaccounted). Fix space: cheaper step (guest code speed), find the step loop + its cap (slow motion instead of spiral), CPU clock. ab/fncount_*.txt (Deck), E:/kirby/fncount_*.txt (PC). main.c: KAR_FNCOUNT writes to cwd on non-Windows.
- 2026-11-29 13:50 (WITHDRAWN) on PC: KAR_FNCOUNT at limit 30 vs 60: f_70055ffb00 2.6 vs 1.3 per frame, f_700560a5cc 4800 vs 2412 -> fixed-step catch-up. Per second the sim runs ~73-81 Hz on both machines (Deck 7.9 fps under the counter). Next: find the step loop (callers of f_70055ffb00 up to a per-frame-constant caller), its cap and time source; split one Deck step (gdb samples of the top tid: game code vs waits); capping = slow motion, user decides.
- 2026-11-29 14:30 CORRECTION: KAR_SLEEP_LOG shows guest threads 101c (work + sleep 10 ms, ~89/s PC, ~72/s Deck) and 101d (sleep 5 ms) on BOTH machines: wall-clock loops, cost per second independent of fps -> no catch-up spiral. The profiled "top tid" (perf -t, gdb, fncount hot list) was such a loop, not the frame thread (no record_impl in 15 stacks). Open: which thread submits (break vk_sync_submit_record), what it waits on (core_take seen once), virtual core sharing (FREE_CORES/ASYNC_PREEMPT A/B). Facts kept: race ~10 fps, GPU 17 %.
- 2026-11-29 15:30 DECK SCHED (TOTK_TRACE=sched, sched1.err): race window 11.16 s/120 frames: cores busy 1.13 of 6, core wait 5.66 thread-s; 0x101d/0x101c/0x103b all mask m20 (core 5): 0x101d runs 45 % (5 ms sleep loop), 0x103b waits for core 31 %, 0x101c 19 %. Workers 0x1003-0x1006 run 11-15 %, cv ~80 % (PC: ~32 % run). Submitting guest thread only ~10 % busy, mostly blocked (gdb). PC same window: cores busy 1.70, core wait 0.46 thread-s per 2 s. A/B TOTK_FREE_CORES=1 (gate off, diagnostic): 80 s vs 95 s per 1000 race frames (+19 %, shots21), no crash in one run. REPLAY_ASYNC=1 gave +8 %. Frame critical path still unidentified (everyone waits; GPU 17 %).
- 2026-12-07 CORE MASK (16.8): the mask m20 is not an accident. `kern_svc` CreateThread (kernel.c, case 0x08) takes w5 as the core and `thr_new` sets the mask to `1 << core` — a thread created for core 5 is confined to core 5. Kirby creates several race threads on core 5, so they share one virtual core while cores 0-4 idle: that matches "cores busy 1.13 of 6" + "core wait 5.66 thread-s". New switch `TOTK_CORE_BORROW=1` (default off): a thread takes any free core when its own are held (core_take), and a released core goes to the best waiter even when nobody confined to it wants it (core_grant, now via core_pick). Built, **not measured**: no test run was possible. PC Vulkan is broken — no ICD registered (HKLM\SOFTWARE\Khronos\Vulkan\Drivers missing, `nvoglv64.dll` absent from System32) so `vkCreateInstance` fails (-7 with the DLSS add-on, -9 without); the driver store still holds the files, so a driver repair/reinstall is the fix (needs the user). Deck is off. Next when a machine has a GPU: A/B `TOTK_CORE_BORROW=1` on the Deck race (shots per 1000 frames, as FREE_CORES/REPLAY_ASYNC were measured), and `TOTK_CORE_DIAG=1` to see what the submitting thread waits for.
- 2026-12-07 PC SCHED (run3): the masks are the game's, not the port's. Same threads, same masks on the PC as on the Deck: 0x101c/0x101d/0x103b all `m20` (core 5), 0x1004 `m4`, 0x100a `mf`, 0x101f `m1f`, 0x1003 `m2`, 0x1002 `m1`. So the confinement comes from the game's own CreateThread/SetThreadCoreMask. This run is **not** a usable perf measurement: 32 GB RAM plus a 35 GB pagefile on D: reached the commit limit (the app reported 58895 of 60089 MB) and the last period ran 7 frames in 85.7 s (0.1 fps) with Memory Compression at 2.3 GB; it also only reached frame ~3400, before the race. Close Chrome/Discord/strata, or give the pagefile more room, before any A/B. The `TOTK_CORE_BORROW` switch now counts its two paths (`borrowed <take>+<grant>` in the sched line), so a later run says whether borrowing actually fired instead of leaving the A/B to the frame time alone.
- 2026-12-12 DECK PLAN (16.8b): Reihenfolge steht in RELEASE_PLAN.md (Zeile 16.8b): 1) Deck-Basislinie + CORE_DIAG, 2) A/B TOTK_CORE_BORROW (gebaut a30758d1, ungemessen), 3) interne Auflösung für Handheld senken (kar_wide_size, ~1,8× Pixelersparnis), 4) Erststart-Compile (Mesa-Cache mitliefern oder Varianten senken), 5) Bundle/Verpackung + Steam-Eintrag, 6) Deck-Änderungen zurücksetzen. Blocker: keine GPU-Maschine (PC ohne ICD, Deck aus); 3–5 sind Code/Verpackung und sofort machbar.
- 2026-12-12 RAM-ZENSUS (16.9): mem_census2 (Rennen Frame 1800, `KAR_MEM_MAP=1;KAR_CS_COLD=0`): privat 11,1 GiB, WS 6,5; Gast-Heap 4,4 (37 %), andere privat 6,7 (56 %, aufgebläht durch 32 on-demand-Compute-Compiler), Images 1,0; 18×32 MiB committet/0 % resident (576 MiB Decommit-Kandidaten). Log: `E:\kirby\tmp\mem_census2\run1.err`. Erster Lauf (Prebuild an) starb im Compute-Bau (neuer Treiber nach Quickfix: 1179 Shader > 20-Min-Fenster); `driver-warm.bin` noch vom 14.11. → nächster normaler Start baut wieder (langer Fenster). Sauberer Zensus (warm) → dann lazy-commit + Decommit bauen.
- 2026-12-12 PC VULKAN FIX (Quickfix): das Treiberupdate vom 8.12. (NVCleanStall) hat die User-Mode-Dateien nie nach System32/SysWOW64 kopiert (nvoglv64, nvwgf2um(x), nvldumd + nvoglv32) und den Khronos-ICD nie registriert; der 621.47-Installer installiert dieselbe Version nicht neu. Fix via UAC-Script `E:\kirby\tmp\fix_nv_vulkan.ps1`: Dateien aus DriverStore `nv_dispi.inf_amd64_da51e5796702c926` + Registry-Keys (64/32). Danach kar.exe bis Menü + Pipelines (vk_smoke.err). NVIDIA App bleibt „Update 621.47 stuck bei 100%“ (harmlos; grd-Status-Dateien gesichert in `E:\kirby\tmp\nvapp-state-bak`).
