#ifndef EFFECT_LIMITS_H
#define EFFECT_LIMITS_H

namespace rules
{

/// The most cards one library look may cover (design approach, principle 8); a larger N stays manual.
/// The parser (rules) and the resolver (server handler) both read this one cap.
constexpr int kMaxLook = 20;

/// The most cards one peek / reveal may cover; a larger N stays manual.
constexpr int kMaxPeek = 20;

/// The most cards one top-of-library rearrangement may cover; a larger N stays manual.
constexpr int kMaxRearrange = 20;

/// The most options a single choice prompt lists before the effect stays manual.
constexpr int kMaxChoices = 40;

/// The most candidates a pick prompt lists before the effect stays manual ("too many ... to list").
constexpr int kMaxListedCandidates = 100;

/// The most SubAbility links followed when walking a chain by name; guards against a cyclic script.
constexpr int kMaxSubAbilityHops = 16;

} // namespace rules

#endif // EFFECT_LIMITS_H
