#include "unless_spec.h"

#include "valid_selector.h"

#include <QRegularExpression>

namespace rules
{

namespace
{
bool isUnlessKey(const QString &key)
{
    return key == QLatin1String("UnlessCost") || key == QLatin1String("UnlessPayer") ||
           key == QLatin1String("UnlessSwitched") || key == QLatin1String("UnlessPerCounter");
}

/// UNLESS-COSTS: a non-mana part the resolver can pay through an effect link: a literal amount of at least one, and
/// for Discard and Sac a card type the server can read (Discard also takes `Hand` and `Random`).
bool payablePart(const CostPart &part)
{
    if (part.amountIsX || part.amount < 1 || part.amountText != QString::number(part.amount)) {
        return false;
    }
    if (part.kind == QLatin1String("PayLife") || part.kind == QLatin1String("DamageYou")) {
        return part.selector.isEmpty();
    }
    if (part.kind == QLatin1String("Discard") &&
        (part.selector == QLatin1String("Hand") || part.selector == QLatin1String("Random"))) {
        return true;
    }
    if (part.kind != QLatin1String("Discard") && part.kind != QLatin1String("Sac")) {
        return false;
    }
    return !part.selector.isEmpty() && !part.targetsSelf() && ValidSelector::parse(part.selector).isSupported();
}
} // namespace

UnlessSpec UnlessSpec::parse(const ScriptAbility &link, const QMap<QString, QString> *svars)
{
    UnlessSpec spec;
    if (!link.isValid() || !link.has(QStringLiteral("UnlessCost"))) {
        return spec;
    }
    spec.present = true;
    const QString costText = link.param(QStringLiteral("UnlessCost")).trimmed();
    static const QRegularExpression nameRegex{QStringLiteral("^[A-Za-z][A-Za-z0-9_]*$")};
    if (svars && nameRegex.match(costText).hasMatch() && svars->contains(costText)) {
        // UNLESS-VARIABLE-MANA: the amount is a count of generic mana, worked out when the unless is planned.
        const CountExpr expr = CountExpr::parseAmount(costText, *svars);
        if (expr.isSupported()) {
            spec.variable = true;
            spec.amountText = costText;
        } else {
            spec.unsupported.append(QStringLiteral("unless:cost:") + costText + QLatin1Char(':') +
                                    (expr.unsupported.isEmpty() ? QStringLiteral("count") : expr.unsupported.first()));
        }
    } else {
        spec.cost = Cost::parse(costText);
    }
    // UNLESS-COSTS: or one non-mana part and nothing else, paid through paymentLink().
    if (!spec.variable && spec.unsupported.isEmpty() && !spec.cost.empty && spec.cost.mana.isEmpty() &&
        !spec.cost.tap && !spec.cost.untap && spec.cost.parts.size() == 1 && spec.cost.unknownTokens.isEmpty() &&
        payablePart(spec.cost.parts.first())) {
        spec.hasPart = true;
        spec.part = spec.cost.parts.first();
    }
    // Mana only: no tap, no life, sacrifice or discard parts, no X.
    if (!spec.hasPart && !spec.variable && spec.unsupported.isEmpty() && (spec.cost.empty || spec.cost.mana.isEmpty() || spec.cost.mana.noCost || spec.cost.tap || spec.cost.untap ||
        !spec.cost.parts.isEmpty() || !spec.cost.unknownTokens.isEmpty() || !spec.cost.isSupported())) {
        spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
    }
    // "Counter target spell unless its controller pays": Forge's Counter defaults the payer to the target's controller.
    const QString fallback =
        link.api == QLatin1String("Counter") ? QStringLiteral("TargetedController") : QStringLiteral("You");
    const QString payer = link.param(QStringLiteral("UnlessPayer"), fallback).trimmed();
    spec.payerText = payer;
    if (payer == QLatin1String("You")) {
        spec.payer = Payer::You;
    } else if (payer == QLatin1String("TargetedController") || payer == QLatin1String("Targeted")) {
        // `Targeted` is the link's targeted player (or a targeted card's controller): the same reading.
        spec.payer = Payer::Targeted; // read from the link's own target once targets are known (needs ValidTgts$)
        if (spec.hasPart) {
            // UNLESS-COSTS: the targeted payer is asked after the links are planned; only mana is paid there.
            spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
        }
    } else if (payer == QLatin1String("TriggeredCardController") || payer == QLatin1String("TriggeredPlayer")) {
        spec.payer = Payer::Triggering;
    } else if (payer == QLatin1String("TriggeredActivator")) {
        spec.payer = Payer::Triggering; // the SpellCast event's player is the caster; checkAbilityLink gates the scope
        spec.activator = true;
    } else if (payer == QLatin1String("Player")) {
        spec.payer = Payer::Any;
        if (spec.hasPart || spec.variable) {
            // Only a literal mana cost is asked of every player in turn.
            spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
        }
    } else {
        spec.unsupported.append(QStringLiteral("unless:payer:") + payer);
    }
    if (link.has(QStringLiteral("UnlessSwitched"))) {
        const QString switched = link.param(QStringLiteral("UnlessSwitched")).trimmed();
        if (switched == QLatin1String("True")) {
            spec.switched = true;
        } else if (switched != QLatin1String("False")) {
            spec.unsupported.append(QStringLiteral("unless:switched:") + switched);
        }
    }
    if (link.has(QStringLiteral("UnlessPerCounter"))) {
        spec.perCounter = link.param(QStringLiteral("UnlessPerCounter")).trimmed();
        if (spec.perCounter.isEmpty() || spec.variable || spec.hasPart || spec.payer != Payer::You || spec.switched) {
            spec.unsupported.append(QStringLiteral("unless:per-counter"));
        }
    }
    return spec;
}

ScriptAbility UnlessSpec::paymentLink() const
{
    if (!hasPart) {
        return {};
    }
    const QString who = payerText.isEmpty() ? QStringLiteral("You") : payerText;
    const QString amount = QString::number(part.amount);
    QString text;
    if (part.kind == QLatin1String("PayLife")) {
        // Paying life is losing it (rule 119.4): the LoseLife link, so life-loss triggers see it.
        text = QStringLiteral("DB$ LoseLife | Defined$ %1 | LifeAmount$ %2").arg(who, amount);
    } else if (part.kind == QLatin1String("DamageYou")) {
        text = QStringLiteral("DB$ DealDamage | Defined$ %1 | NumDmg$ %2").arg(who, amount);
    } else if (part.kind == QLatin1String("Sac")) {
        text = QStringLiteral("DB$ Sacrifice | Defined$ %1 | Amount$ %2 | SacValid$ %3").arg(who, amount, part.selector);
    } else if (part.selector == QLatin1String("Hand")) {
        text = QStringLiteral("DB$ Discard | Defined$ %1 | Mode$ Hand").arg(who);
    } else if (part.selector == QLatin1String("Random")) {
        text = QStringLiteral("DB$ Discard | Defined$ %1 | NumCards$ %2 | Mode$ Random").arg(who, amount);
    } else {
        text = QStringLiteral("DB$ Discard | Defined$ %1 | NumCards$ %2 | Mode$ TgtChoose | DiscardValid$ %3")
                   .arg(who, amount, part.selector);
    }
    return ScriptAbility::parse(text);
}

QString UnlessSpec::partText() const
{
    const QString what = part.description.isEmpty() ? part.selector : part.description;
    if (part.kind == QLatin1String("PayLife")) {
        return QStringLiteral("%1 life").arg(part.amount);
    }
    if (part.kind == QLatin1String("DamageYou")) {
        return QStringLiteral("take %1 damage").arg(part.amount);
    }
    if (part.kind == QLatin1String("Sac")) {
        return QStringLiteral("sacrifice %1 %2").arg(part.amount).arg(what);
    }
    if (part.selector == QLatin1String("Hand")) {
        return QStringLiteral("discard your hand");
    }
    return QStringLiteral("discard %1 %2").arg(part.amount).arg(
        part.selector == QLatin1String("Random") ? QStringLiteral("card(s) at random") : what);
}

ScriptAbility UnlessSpec::stripped(const ScriptAbility &link)
{
    ScriptAbility result = link;
    result.params.clear();
    for (const auto &pair : link.params) {
        if (!isUnlessKey(pair.first)) {
            result.params.append(pair);
        }
    }
    return result;
}

} // namespace rules
