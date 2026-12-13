// Protection (gain protection from a colour until end of turn): the support side. The resolve side is
// game/effects/protection_handler.cpp in the network library.

#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

/// One option of `Gains$ Choice`: the key the prompt returns, its label and the keyword the grant stores.
struct ProtectionChoice
{
    QString key;
    QString label;
    QString keyword;
};

bool parseProtectionChoices(const QString &list, QList<ProtectionChoice> &out);

namespace
{

const QStringList kColors = {"white", "blue", "black", "red", "green"};
// Forge's CardType choice: every card type a card can have.
const QStringList kCardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                "Kindred",  "Land",   "Planeswalker", "Sorcery"};

/// `Gains$ Choice` with `Choices$ AnyColor`, or fixed colours (`Gains$ red`, `Gains$ black,red`), on the ability's own
/// permanent or one targeted permanent, until end of turn. Other choices, Duration$ and Defined$ stay manual.
QStringList checkProtection(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Gains", "Choices", "Defined"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        if (ability.has(QStringLiteral("Defined"))) {
            reasons.append(QStringLiteral("targets:Protection.defined"));
        } else if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (ability.has(QStringLiteral("Defined")) &&
               ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self")) {
        reasons.append(QStringLiteral("defined:Protection"));
    }
    const QString gains = ability.param(QStringLiteral("Gains")).trimmed();
    if (gains == QLatin1String("Choice")) {
        QList<ProtectionChoice> options;
        if (!parseProtectionChoices(ability.param(QStringLiteral("Choices")), options)) {
            reasons.append(QStringLiteral("param:Protection.Choices"));
        }
    } else {
        bool ok = !gains.isEmpty();
        for (const QString &part : gains.split(QLatin1Char(','))) {
            ok = ok && kColors.contains(part.trimmed());
        }
        if (!ok) {
            reasons.append(QStringLiteral("param:Protection.Gains"));
        }
    }
    return reasons;
}

} // namespace

/// Reads `Choices$` of `Gains$ Choice`: `AnyColor`, `colorless`, `CardType` (every card type) or one card type, in any
/// order and case. The keyword for each option is what the grant stores. An unknown word, or an empty list, gives
/// false: the support check and the handler both read the list through here, so they refuse the same shapes. (The
/// handler declares this function itself: it lives in the rules library with the support check.)
bool parseProtectionChoices(const QString &list, QList<ProtectionChoice> &out)
{
    out.clear();
    auto add = [&out](const QString &key, const QString &label, const QString &keyword) {
        for (const ProtectionChoice &have : out) {
            if (have.key == key) {
                return;
            }
        }
        out.append({key, label, keyword});
    };
    auto addType = [&add](const QString &type) { add(type, type, QStringLiteral("Protection:%1").arg(type)); };
    for (const QString &raw : list.split(QLatin1Char(','))) {
        const QString word = raw.trimmed();
        if (word.compare(QLatin1String("AnyColor"), Qt::CaseInsensitive) == 0) {
            for (const QString &color : kColors) {
                const QString name = color.at(0).toUpper() + color.mid(1);
                add(color, name, QStringLiteral("Protection:Card.%1").arg(name));
            }
        } else if (word.compare(QLatin1String("colorless"), Qt::CaseInsensitive) == 0) {
            add(QStringLiteral("colorless"), QStringLiteral("Colorless"), QStringLiteral("Protection:Card.Colorless"));
        } else if (word.compare(QLatin1String("CardType"), Qt::CaseInsensitive) == 0) {
            for (const QString &type : kCardTypes) {
                addType(type);
            }
        } else {
            bool found = false;
            for (const QString &type : kCardTypes) {
                if (word.compare(type, Qt::CaseInsensitive) == 0) {
                    addType(type);
                    found = true;
                    break;
                }
            }
            if (!found) {
                out.clear();
                return false;
            }
        }
    }
    return !out.isEmpty();
}

void registerProtectionChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkProtection;
    check.changesBoard = true;
    registry.add(QStringLiteral("Protection"), check);
}

} // namespace rules
