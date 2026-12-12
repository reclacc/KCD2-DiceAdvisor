// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Flubbermunchkin. Read-only signatures from AutoDice.
// See third_party/kcse/NOTICE.md for revision and provenance.
static const char* SIG_UPDATE   = "F3 0F 10 89 60 05 00 00 E9 ?? ?? ?? ??";
static const char* SIG_GATE     = "83 B9 98 04 00 00 05 0F 94 C0 C3";
static const char* SIG_GETMODEL = "40 53 48 83 EC 20 48 83 B9 A0 04 00 00 00 48 8B D9 75 ?? E8 ?? ?? ?? ?? 48 8B 83 A0 04 00 00 48 83 C4 20 5B C3";
static const char* SIG_CURPM    = "40 53 48 83 EC 20 48 8B 81 A0 04 00 00 48 8B D9 48 8B 88 08 01 00 00 48 8B 01 FF 50 20 48 63 40 58";
static const char* SIG_COLLECT  = "48 89 5C 24 18 55 56 57 48 83 EC 20 48 8B 02 41 8A E8 48 8B F2 48 3B 42 08 74 ?? 48 89 42 08 48 8B 99 D8 00 00 00 48 8B B9 E0 00 00 00 48 3B DF 74 ?? 48 8B 03 40 38 68 40 75 ?? 83 B8 A0 00 00 00 06 8B 48 58 75 ??";
static const char* SIG_TURNPTS  = "4C 8B DC 49 89 4B 08 53 48 81 EC 80 00 00 00 41 8B 58 18";
static const char* SIG_TOTAL    = "48 83 EC 28 44 8B 41 30 4C 8B CA 48 8B D1";
static const char* SIG_PLAYERS  = "48 89 5C 24 08 44 89 4C 24 20 44 89 44 24 18 57 48 83 EC 20 48 8B DA E8 ?? ?? ?? ?? 83 7C 24 40 00 48 8B F8 7C ?? 48 8B C8 E8 ?? ?? ?? ?? 48 8D 54 24 40 48 8B 48 20 E8 ?? ?? ?? ?? 83 7C 24 48 00 7C ?? 48 8B CF E8 ?? ?? ?? ?? 48 8D 54 24 48 48 8B 48 30";
static const char* SIG_TARGET   = "B8 A0 86 01 00 3B C8 0F 4C C1 48 8D B3 08 01 00 00 89 83 00 01 00 00";
static const char* SIG_WEIGHTS  = "45 88 48 40 49 89 48 48 49 8D 88 88 00 00 00 66 45 89 50 50 66 45 89 50 52 45 89 48 58";
