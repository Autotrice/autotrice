// Animate: the support side. The resolve side is game/effects/animate_handler.cpp in the network library.

#include "../animate_spec.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

/// `Animate` on the ability's own permanent or on each targeted permanent, or `AnimateAll` on every matching
/// permanent, until end of turn or permanently, giving a power and toughness, added types and keywords.
/// Colours (set or added) and removed card types or subtypes are read (layers 4 and 5, EndOfTurnBuff).
/// RemoveAllAbilities$ True is read too. UntilHostLeavesPlay, granted abilities and everything else AnimateSpec lists
/// in `unsupported` stay manual.
QStringList checkAnimate(const ScriptAbility &ability, bool, const QMap<QString, QString> *svars)
{
    const QMap<QString, QString> none;
    const AnimateSpec spec = AnimateSpec::parse(ability, svars ? *svars : none);
    QStringList reasons = spec.unsupported;
    if (spec.duration == AnimateSpec::UntilHostLeavesPlay) {
        reasons.append(QStringLiteral("duration:host-leaves-play"));
    }
    if (spec.targetPtUnavailable()) {
        reasons.append(QStringLiteral("animate:target-count"));
    }
    // One stat alone leaves the other as it is, read per card as the effect resolves: that needs named
    // permanents (not AnimateAll, not remembered cards).
    if (spec.hasPower != spec.hasToughness && (spec.all || spec.defineRemembered)) {
        reasons.append(QStringLiteral("animate:half-pt"));
    }
    reasons.removeDuplicates();
    return reasons;
}

/// `SP$ PermanentCreature`: a creature spell written out so it can carry additional costs in `Cost$`. The spell has
/// no effect of its own; resolving it puts it onto the battlefield. The cost is judged where it is paid.
QStringList checkPermanentCreature(const ScriptAbility &ability, bool)
{
    static const QStringList known = {QStringLiteral("Cost"), QStringLiteral("AILogic"),
                                      QStringLiteral("AdditionalDesc"), QStringLiteral("PrecostDesc"),
                                      QStringLiteral("SpellDescription")};
    QStringList reasons;
    for (const auto &pair : ability.params) {
        if (!known.contains(pair.first)) {
            reasons.append(QStringLiteral("param:PermanentCreature.") + pair.first);
        }
    }
    return reasons;
}

} // namespace

void registerAnimateChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkAnimate(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkAnimate;
    check.changesBoard = true;
    registry.add(QStringLiteral("Animate"), check);
    registry.add(QStringLiteral("AnimateAll"), check);

    EffectCheck permanent;
    permanent.check = checkPermanentCreature;
    permanent.changesBoard = true;
    registry.add(QStringLiteral("PermanentCreature"), permanent);
}

} // namespace rules
