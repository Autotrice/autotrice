// Manifest, ManifestDread and Incubate: the support side. The resolve side is game/effects/manifest_handler.cpp in
// the network library.

#include "../effect_registry.h"

namespace rules
{

namespace
{

/// The caster's own effect with a plain integer `Amount$` (or none). What is
/// manifested (`Defined$`, `Choices$`), remembering it (`RememberManifested$`) and repeats (`Times$`) stay manual.
QStringList checkAmountOnly(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Amount", "DefinedPlayer"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // MANIFEST-PLAYER: `DefinedPlayer$` is the caster (You) or the controller of an earlier link's single target
    // (TargetedController; the chain check in script_support.cpp insists that target exists). Others stay manual.
    if (ability.has(QStringLiteral("DefinedPlayer"))) {
        const QString who = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
        if (ability.api == QLatin1String("Incubate") || who != QLatin1String("You")) {
            reasons.append(QStringLiteral("param:%1.DefinedPlayer").arg(ability.api));
        }
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:%1").arg(ability.api));
    }
    if (ability.has(QStringLiteral("Amount"))) {
        bool ok = false;
        const int amount = ability.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
        const QString reason = QStringLiteral("expr:%1.Amount").arg(ability.api);
        if ((!ok || amount < 1) && !reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    return reasons;
}

} // namespace

void registerManifestChecks(EffectRegistry &registry)
{
    for (const QString &api :
         {QStringLiteral("Manifest"), QStringLiteral("ManifestDread"), QStringLiteral("Incubate")}) {
        EffectCheck check;
        check.check = checkAmountOnly;
        check.changesBoard = true;
        registry.add(api, check);
    }
}

} // namespace rules
