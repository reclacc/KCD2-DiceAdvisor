# Changelog

## v0.1.2-alpha

- Restore normal recommendations after the confirmed Tin Headstart versus Tin Defence cancellation, using the recorded score.
- Verified in game: 60 non-approximate recommendations, no solver refusals, final score 4000:1050.
- Other Defence interactions remain gated. The previous Tin Doppelganger approximation is still available. In-game shutdown remains unconfirmed.

## v0.1.1-alpha

- Enable approximate advice against Tin Doppelganger with a compatible player badge. Show the omitted opponent effect in the overlay and JSONL.
- Keep the Tin Headstart bonus in the recorded score and invalidate advice and cache context when badge observations change.
- Verified in game: 45 approximate recommendations with matching dice IDs and faces. Defence rejection was verified offline. In-game shutdown remains unconfirmed.

## v0.1.0-alpha

- First gameplay-tested, read-only in-game release for Steam 1.5.6 build release_1_5-15693 and KCSE v1.
- Native recommendation panel with die IDs, predicted score, bank or continue guidance, and bust risk.
- Cursor guidance for selecting, retaining, deselecting, or skipping a die.
- INI options for language, position, size, calculation depth, and technical details.
- In-game checks covered no-badge recommendations, cursor prompts, and a partial reroll.
- English is the default because the native font displays Cyrillic as squares. Tin Headstart awaits a live v14 test. Joker weights and other badge effects are gated when unverified. Shutdown was unobserved in the tested exit path.
