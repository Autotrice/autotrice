// Connive (CR 701.50): the support side. The resolve side is game/effects/connive_handler.cpp in the network library.
//
// "Draw a card, then discard a card. If you discarded a nonland card, put a +1/+1 counter on this creature." The
// conniving creature is the ability's own permanent, Defined$, or one chosen target (ValidTgts$, up to one when
// TargetMin$ is 0). Connive N (ConniveNum$) stays manual.

#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

QStringList checkConnive(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Defined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts")) &&
        TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    return reasons;
}

// Recruit: its controller draws, discards, and makes a 1/1 white Human Soldier if the discard was a nonland card. No
// parameter is read, so a target, Defined$ (another player recruiting) or any other parameter stays manual.
QStringList checkRecruit(const ScriptAbility &ability, bool playerChosen)
{
    return checkLinkParams(ability, {}, playerChosen);
}

} // namespace

void registerConniveChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkConnive;
    check.changesBoard = true;
    check.changesHand = true;
    registry.add(QStringLiteral("Connive"), check);
    EffectCheck recruit;
    recruit.check = checkRecruit;
    recruit.changesBoard = true;
    recruit.changesHand = true;
    registry.add(QStringLiteral("Recruit"), recruit);
}

} // namespace rules
