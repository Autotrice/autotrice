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
           key == QLatin1String("UnlessSwitched") || key == QLatin1String("UnlessPerCounter") ||
           key == QLatin1String("UnlessTriggerCost");
}

/// UNLESS-W24-6: a counter type name as the Forge cost words it (`OIL`, `P1P1`, `Stun`); `LOYALTY` is a planeswalker
/// cost, not an unless cost.
bool plainCounterType(const QString &type)
{
    static const QRegularExpression name{QStringLiteral("^[A-Za-z][A-Za-z0-9]*$")};
    return name.match(type).hasMatch() && type != QLatin1String("LOYALTY");
}

/// G9b: `CARDNAME` / `NICKNAME`, the source of the ability.
bool isSourceSelector(const QString &selector)
{
    return selector == QLatin1String("CARDNAME") || selector == QLatin1String("NICKNAME");
}

/// UNLESS-COSTS: a non-mana part the resolver can pay through an effect link: a literal amount of at least one, and
/// for Discard and Sac a card type the server can read (Discard also takes `Hand` and `Random`). UNLESS-W24-6 adds
/// SubCounter and AddCounter on the source, and Return and ExileFromGrave of that many own cards of a type.
bool payablePart(const CostPart &part)
{
    if (part.amountIsX || part.amount < 1 || part.amountText != QString::number(part.amount)) {
        return false;
    }
    if (part.kind == QLatin1String("PayLife") || part.kind == QLatin1String("DamageYou") ||
        part.kind == QLatin1String("PayEnergy")) {
        return part.selector.isEmpty();
    }
    if (part.kind == QLatin1String("Draw")) {
        // G9b: `Draw<N/You>` (or `Draw<N>`): the payer draws N cards.
        return (part.selector.isEmpty() || part.selector == QLatin1String("You")) && part.description.isEmpty();
    }
    if (part.kind == QLatin1String("Sac") && isSourceSelector(part.selector)) {
        return true; // G9b: sacrifice the source itself; the payer must be its controller (see parse)
    }
    if (part.kind == QLatin1String("SubCounter")) {
        return plainCounterType(part.selector) && part.description.isEmpty();
    }
    if (part.kind == QLatin1String("AddCounter")) {
        // Only `AddCounter<N/TYPE/CARDNAME>`: the counters go on the source. Another permanent is chosen or targeted.
        return plainCounterType(part.selector) && part.description == QLatin1String("CARDNAME");
    }
    if (part.kind == QLatin1String("Discard") &&
        (part.selector == QLatin1String("Hand") || part.selector == QLatin1String("Random"))) {
        return true;
    }
    if (part.kind != QLatin1String("Discard") && part.kind != QLatin1String("Sac") &&
        part.kind != QLatin1String("Return") && part.kind != QLatin1String("ExileFromGrave")) {
        return false;
    }
    if (part.selector.isEmpty() || part.targetsSelf()) {
        return false;
    }
    if (part.kind == QLatin1String("Return") || part.kind == QLatin1String("ExileFromGrave")) {
        // The cost words alternatives with `;`, a ChangeType$ with `,`; every alternative must be one the server reads.
        for (const QString &each : part.selector.split(QLatin1Char(';'))) {
            if (each.isEmpty() || !ValidSelector::parse(each).isSupported()) {
                return false;
            }
        }
        return true;
    }
    return ValidSelector::parse(part.selector).isSupported();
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
    // UNLESS-COSTS: or one non-mana part and nothing else, paid through paymentLink(). G9b: a trigger's own
    // `Mandatory <part>` is the same part, paid without a question when the payer can.
    Cost partCost = spec.cost;
    const bool mandatoryWord = partCost.unknownTokens.contains(QStringLiteral("Mandatory"));
    if (mandatoryWord && link.has(QStringLiteral("UnlessTriggerCost"))) {
        partCost.unknownTokens.removeAll(QStringLiteral("Mandatory"));
        partCost.parts.removeIf([](const CostPart &each) { return each.raw == QLatin1String("Mandatory"); });
    }
    if (!spec.variable && spec.unsupported.isEmpty() && !partCost.empty && partCost.mana.isEmpty() && !partCost.tap &&
        !partCost.untap && partCost.parts.size() == 1 && partCost.unknownTokens.isEmpty() &&
        payablePart(partCost.parts.first())) {
        spec.hasPart = true;
        spec.part = partCost.parts.first();
        spec.mandatory = mandatoryWord;
    }
    // Mana only: no tap, no life, sacrifice or discard parts, no X.
    if (!spec.hasPart && !spec.variable && spec.unsupported.isEmpty() &&
        (spec.cost.empty || spec.cost.mana.isEmpty() || spec.cost.mana.noCost || spec.cost.tap || spec.cost.untap ||
         !spec.cost.parts.isEmpty() || !spec.cost.unknownTokens.isEmpty() || !spec.cost.isSupported())) {
        spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
    }
    // "Counter target spell unless its controller pays": Forge's Counter defaults the payer to the target's controller.
    const QString fallback =
        link.api == QLatin1String("Counter") ? QStringLiteral("TargetedController") : QStringLiteral("You");
    const QString payer = link.param(QStringLiteral("UnlessPayer"), fallback).trimmed();
    spec.payerText = payer;
    if (spec.hasPart && spec.part.kind == QLatin1String("Sac") && isSourceSelector(spec.part.selector) &&
        payer != QLatin1String("You")) {
        spec.unsupported.append(QStringLiteral("unless:cost:") +
                                costText); // only the source's controller sacrifices it
    }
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
    spec.stopsChain = link.has(QStringLiteral("UnlessTriggerCost"));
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
    } else if (part.kind == QLatin1String("PayEnergy")) {
        // G9b: the PutCounter handler's player form, Subtract$ True taking the counters off.
        text = QStringLiteral("DB$ PutCounter | Defined$ %1 | CounterType$ ENERGY | CounterNum$ %2 | Subtract$ True")
                   .arg(who, amount);
    } else if (part.kind == QLatin1String("Draw")) {
        text = QStringLiteral("DB$ Draw | Defined$ %1 | NumCards$ %2").arg(who, amount);
    } else if (part.kind == QLatin1String("Sac") && isSourceSelector(part.selector)) {
        text = QStringLiteral("DB$ Sacrifice | Defined$ Self");
    } else if (part.kind == QLatin1String("Sac")) {
        text =
            QStringLiteral("DB$ Sacrifice | Defined$ %1 | Amount$ %2 | SacValid$ %3").arg(who, amount, part.selector);
    } else if (part.kind == QLatin1String("SubCounter")) {
        text = QStringLiteral("DB$ RemoveCounter | Defined$ Self | CounterType$ %1 | CounterNum$ %2")
                   .arg(part.selector, amount);
    } else if (part.kind == QLatin1String("AddCounter")) {
        text = QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ %1 | CounterNum$ %2")
                   .arg(part.selector, amount);
    } else if (part.kind == QLatin1String("Return") || part.kind == QLatin1String("ExileFromGrave")) {
        // The payer picks exactly N of their own cards (Mandatory$ keeps the pick from being short).
        const bool back = part.kind == QLatin1String("Return");
        QString type = part.selector;
        type.replace(QLatin1Char(';'), QLatin1Char(','));
        text = QStringLiteral("DB$ ChangeZone | Origin$ %1 | Destination$ %2 | Hidden$ True | Mandatory$ True | "
                              "ChangeType$ %3 | ChangeNum$ %4 | DefinedPlayer$ %5")
                   .arg(back ? QStringLiteral("Battlefield") : QStringLiteral("Graveyard"),
                        back ? QStringLiteral("Hand") : QStringLiteral("Exile"), type, amount, who);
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
    if (part.kind == QLatin1String("PayEnergy")) {
        return QStringLiteral("pay %1 energy").arg(part.amount);
    }
    if (part.kind == QLatin1String("Draw")) {
        return QStringLiteral("draw %1 card(s)").arg(part.amount);
    }
    if (part.kind == QLatin1String("Sac") && isSourceSelector(part.selector)) {
        return QStringLiteral("sacrifice this permanent");
    }
    if (part.kind == QLatin1String("Sac")) {
        return QStringLiteral("sacrifice %1 %2").arg(part.amount).arg(what);
    }
    if (part.kind == QLatin1String("SubCounter")) {
        return QStringLiteral("remove %1 %2 counter(s) from this permanent").arg(part.amount).arg(part.selector);
    }
    if (part.kind == QLatin1String("AddCounter")) {
        return QStringLiteral("put %1 %2 counter(s) on this permanent").arg(part.amount).arg(part.selector);
    }
    if (part.kind == QLatin1String("Return")) {
        return QStringLiteral("return %1 %2 you control to your hand").arg(part.amount).arg(what);
    }
    if (part.kind == QLatin1String("ExileFromGrave")) {
        return QStringLiteral("exile %1 %2 from your graveyard").arg(part.amount).arg(what);
    }
    if (part.selector == QLatin1String("Hand")) {
        return QStringLiteral("discard your hand");
    }
    return QStringLiteral("discard %1 %2")
        .arg(part.amount)
        .arg(part.selector == QLatin1String("Random") ? QStringLiteral("card(s) at random") : what);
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

ScriptAbility UnlessSpec::fromTriggerCost(const ScriptAbility &link)
{
    if (!link.isValid() || link.kind != QLatin1String("AB") || !link.has(QStringLiteral("Cost"))) {
        return link;
    }
    const QString cost = link.param(QStringLiteral("Cost")).trimmed();
    ScriptAbility result = link;
    result.params.clear();
    for (const auto &pair : link.params) {
        if (pair.first != QLatin1String("Cost")) {
            result.params.append(pair);
        }
    }
    if (cost.isEmpty() || cost == QLatin1String("0")) {
        return result; // nothing to pay
    }
    // A link that already has an UnlessCost$ can't carry two: the doubled text parses as no supported cost, so the
    // link is refused with `trigger-cost:` rather than run free.
    const bool taken = link.has(QStringLiteral("UnlessCost"));
    result.params.append({QStringLiteral("UnlessTriggerCost"), cost});
    if (taken) {
        return result;
    }
    result.params.append({QStringLiteral("UnlessCost"), cost});
    result.params.append({QStringLiteral("UnlessPayer"), QStringLiteral("You")});
    result.params.append({QStringLiteral("UnlessSwitched"), QStringLiteral("True")});
    return result;
}

} // namespace rules
