// Debuff: the support side. The resolve side is game/effects/debuff_handler.cpp in the network library.
//
// "Target creature loses flying until end of turn." A permanent (the ability's own when `Defined$` is Self or absent,
// one target, an earlier link's target, or the attacker of a trigger) loses combat keywords until end of turn or until
// the controller's next turn. Only keywords the server reads through its combat
// keyword list are supported; keywords it reads from the printed face alone (Indestructible, Hexproof) stay manual.

#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

QStringList debuffKeywords(const QString &text)
{
    QStringList keywords;
    for (const QString &part : text.split(QStringLiteral(" & "), Qt::SkipEmptyParts)) {
        keywords.append(part.trimmed());
    }
    return keywords;
}

const QSet<QString> &supportedKeywords()
{
    static const QSet<QString> keywords = {"Flying",    "Reach",  "Defender",   "First Strike", "Double Strike",
                                           "Trample",   "Shadow", "Deathtouch", "Lifelink",     "Menace",
                                           "Vigilance", "Haste",  "Infect"};
    return keywords;
}

QStringList checkDebuff(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Keywords", "Duration"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        if (ability.has(QStringLiteral("Defined"))) {
            reasons.append(QStringLiteral("targets:Debuff.defined"));
        } else if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (ability.has(QStringLiteral("Defined"))) {
        // The server resolves every card-valued memory form for Debuff (Remembered, Enchanted, ChosenCard,
        // Sacrificed, Imprinted, Triggered*...): only a form it can't read, or one naming players, stays manual.
        const DefinedSpec spec = DefinedSpec::parse(ability.param(QStringLiteral("Defined")).trimmed());
        if (!spec.isSupported() || spec.hasPlayerPart() || !spec.reasons(QStringLiteral("Debuff"), false).isEmpty()) {
            reasons.append(QStringLiteral("defined:Debuff"));
        }
    }
    const QStringList keywords = debuffKeywords(ability.param(QStringLiteral("Keywords")));
    if (keywords.isEmpty()) {
        reasons.append(QStringLiteral("param:Debuff.Keywords"));
    }
    for (const QString &keyword : keywords) {
        if (!supportedKeywords().contains(keyword)) {
            reasons.append(QStringLiteral("keyword:Debuff.%1").arg(keyword));
        }
    }
    const QString duration = ability.param(QStringLiteral("Duration")).trimmed();
    if (!duration.isEmpty() && duration != QLatin1String("UntilEndOfTurn") &&
        duration != QLatin1String("UntilYourNextTurn")) {
        reasons.append(QStringLiteral("duration:Debuff.%1").arg(duration));
    }
    return reasons;
}

} // namespace

void registerDebuffChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkDebuff;
    check.changesBoard = true;
    registry.add(QStringLiteral("Debuff"), check);
}

} // namespace rules
