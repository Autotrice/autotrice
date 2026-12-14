// ProtectionAll: the support side. The resolve side is game/effects/protection_all_handler.cpp in the network library.
//
// "Creatures you control gain protection from the colour of your choice until end of turn": every permanent matching
// ValidCards$ gets the keyword until end of turn. Gains$ is a fixed colour list, `Choice` with `Choices$ AnyColor`, or
// `ChosenColor` (the colour the ability's permanent chose), or `TargetedCardColor` (each colour of the target, which
// this link or an earlier one chose). `ValidPlayers$ You` gives the same protection to the controller.

#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

QStringList checkProtectionAll(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidCards", "ValidPlayers", "ValidTgts", "Gains", "Choices"};
    static const QSet<QString> colors = {"white", "blue", "black", "red", "green"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const QString gains = ability.param(QStringLiteral("Gains")).trimmed();
    const bool colorsOfTarget = gains == QLatin1String("TargetedCardColor");
    if (ability.has(QStringLiteral("ValidTgts")) &&
        (!colorsOfTarget ||
         TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None)) {
        reasons.append(QStringLiteral("targets:ProtectionAll"));
    }
    if (ability.has(QStringLiteral("ValidPlayers")) &&
        ability.param(QStringLiteral("ValidPlayers")).trimmed() != QLatin1String("You")) {
        reasons.append(QStringLiteral("param:ProtectionAll.ValidPlayers"));
    }
    if (!ability.has(QStringLiteral("ValidCards")) && !ability.has(QStringLiteral("ValidPlayers"))) {
        reasons.append(QStringLiteral("valid:ProtectionAll.nothing-valid"));
    }
    if (gains == QLatin1String("Choice")) {
        if (ability.param(QStringLiteral("Choices")).trimmed() != QLatin1String("AnyColor")) {
            reasons.append(QStringLiteral("param:ProtectionAll.Choices"));
        }
    } else if (gains != QLatin1String("ChosenColor") && !colorsOfTarget) {
        bool ok = !gains.isEmpty();
        for (const QString &part : gains.split(QLatin1Char(','))) {
            ok = ok && colors.contains(part.trimmed());
        }
        if (!ok) {
            reasons.append(QStringLiteral("param:ProtectionAll.Gains"));
        }
    }
    return reasons;
}

} // namespace

void registerProtectionAllChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkProtectionAll;
    check.changesBoard = true;
    registry.add(QStringLiteral("ProtectionAll"), check);
}

} // namespace rules
