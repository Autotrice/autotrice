// AlterAttribute: the support side. The resolve side is game/effects/alter_attribute_handler.cpp in the network
// library.
//
// "Suspect target creature" (CR 701.60): the permanent becomes suspected, which gives it menace and stops it blocking
// until it leaves the battlefield. `Attributes$ Suspected` on the source itself, an enchanted permanent, a remembered
// or targeted permanent. Un-suspecting (`Activate$ False`) and the other attributes (Saddled, Harnessed, Plotted,
// Solved, Commander) stay manual: each needs state or a rule of its own.
//
// PREPARED-1 (CR 723): `Attributes$ Prepared` gives a permanent that has a prepare spell the prepared designation,
// `Activate$ False` takes it away. Casting the copy of the prepare spell stays manual (see CardFace::prepareSpell).

#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

QStringList checkAlterAttribute(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Attributes"};
    const QString attributes = ability.param(QStringLiteral("Attributes")).trimmed();
    // PREPARED-1: only the designation can be taken away (`Activate$ False` = unprepare, CR 723.3b).
    const bool prepared = attributes == QLatin1String("Prepared");
    ScriptAbility rest = ability;
    if (prepared && ability.param(QStringLiteral("Activate")).trimmed() == QLatin1String("False")) {
        rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Activate"); });
    }
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    if (attributes != QLatin1String("Suspected") && !prepared) {
        reasons.append(QStringLiteral("attribute:") + (attributes.isEmpty() ? QStringLiteral("none") : attributes));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        if (!defined.isEmpty() && defined != QLatin1String("Targeted")) {
            reasons.append(QStringLiteral("targets:AlterAttribute.defined"));
        } else if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (ability.has(QStringLiteral("Defined"))) {
        const DefinedSpec spec = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
        if (spec.kind != DefinedSpec::Self && spec.kind != DefinedSpec::Targeted &&
            spec.kind != DefinedSpec::Enchanted && spec.kind != DefinedSpec::Equipped &&
            spec.kind != DefinedSpec::Remembered && !(spec.kind == DefinedSpec::ValidCards && spec.isSupported())) {
            reasons.append(QStringLiteral("defined:AlterAttribute"));
        }
    }
    return reasons;
}

} // namespace

void registerAlterAttributeChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkAlterAttribute;
    check.changesBoard = true;
    registry.add(QStringLiteral("AlterAttribute"), check);
}

} // namespace rules
