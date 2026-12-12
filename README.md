# KCD2 Dice Advisor

[Русский](README.ru.md) · [Alpha release](https://github.com/reclacc/KCD2-DiceAdvisor/releases/tag/v0.1.2-alpha) · [Changelog](CHANGELOG.md)

A read-only in-game dice advisor for Kingdom Come: Deliverance II. It recommends dice to select and whether to score and continue or pass. It shows the combination score, projected banked score, and bust risk when applicable. Move the cursor over a die to see **SELECT**, **KEEP SELECTED**, **DESELECT**, or **SKIP**. The player makes every move.

## Install

1. Use **Windows x64**, **KCSE v1**, and the Steam **1.5.6** game build **release_1_5-15693** (timestamp `0x6A350E20`). Install KCSE separately.
2. Close the game and disable AutoDice. Both plugins use the same observation slot.
3. Download the release ZIP and extract its `Mods` folder into the game directory. The DLL and INI belong in `Mods/kcd2_dice_advisor/KCSE/Plugins/`.
4. Start the game and enter a dice match. Advice appears on supported Henry turns when selection is ready.

To uninstall, close the game and move `Mods/kcd2_dice_advisor` out of `Mods`. If upgrading, keep a copy of the previous DLL and INI before replacement.

## Configuration

Edit `kcd2_dice_advisor.ini` beside the DLL and restart the game. The alpha ships with English text, 200% size, search depth 3, and technical details hidden. `Enabled`, `Language`, `SizePercent`, `X`, `Y`, `Depth`, and `Technical` are listed in the [example INI](kcd2_dice_advisor.ini.example).

## Alpha limits

- A no-badge match, cursor prompts, and a partial reroll were verified in game.
- Tin Headstart uses the recorded score. Advice against a Tin Doppelganger opponent is marked approximate because the opponent effect is omitted. This matchup was verified in game. Normal advice after Tin Defence cancels Tin Headstart was verified in game for this exact pairing. Other unverified effects and joker weights still block advice. See the [badge catalogue](docs/BADGE-CATALOG.md).
- The current native font renders Cyrillic as squares. Use `Language=en`.
- Shutdown callbacks were unobserved in the tested exit path.

## Build from source

Use Visual Studio 2022 with MSVC x64 and CMake 3.29 or later.

```powershell
git checkout v0.1.2-alpha
cmake -S . -B build/probe-v16 -A x64 -DDICE_ADVISOR_V16=ON
cmake --build build/probe-v16 --config Release --target kcd2_dice_advisor
```

The DLL is produced in `build/probe-v16/Release/`. The release ZIP includes the corresponding build sources.

Licensed under [GPL-3.0](LICENSE). See the [third-party notices](third_party/kcse/NOTICE.md) for the KCSE ABI header and AutoDice-derived read-only signatures.
