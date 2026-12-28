// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "mana_ability.h"

#include "ability_facts.h"
#include "animate_spec.h"
#include "cost.h"
#include "count_expr.h"
#include "effect_registry.h"
#include "keyword_grant.h"
#include "pt_static.h"
#include "script_support.h"
#include "triggers/event_params.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{
namespace
{
const QString kColors = QStringLiteral("WUBRG");
const QString kSymbols = QStringLiteral("WUBRGC");

/// True when every comma alternative of @p valid carries the plain `YouCtrl` property (not `!YouCtrl`, not absent).
bool everyAlternativeYouCtrl(const QString &valid)
{
    const QStringList alternatives = valid.trimmed().split(QLatin1Char(','));
    for (const QString &alternative : alternatives) {
        bool found = false;
        for (const QString &part : alternative.split(QRegularExpression(QStringLiteral("[.+]")))) {
            found = found || part.trimmed() == QLatin1String("YouCtrl");
        }
        if (!found) {
            return false;
        }
    }
    return !valid.trimmed().isEmpty();
}

bool allSymbols(const QStringList &tokens)
{
    if (tokens.isEmpty()) {
        return false;
    }
    for (const QString &t : tokens) {
        if (t.size() != 1 || !kSymbols.contains(t)) {
            return false;
        }
    }
    return true;
}

void parseProduced(const ScriptAbility &ability, const QMap<QString, QString> &svars, ManaAbility &out)
{
    const QString produced = ability.param(QStringLiteral("Produced")).trimmed();
    const QStringList tokens = produced.split(QLatin1Char(' '), Qt::SkipEmptyParts);

    bool amountOk = true;
    QString amountText = ability.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
    if (ability.has(QStringLiteral("Each"))) {
        // MANA-EACH: `Produced$ Combo G W | Each$ X` is "X {G} or X {W}": X mana of the one colour picked, so Each$ is
        // the amount. No other shape of it is read (`Each$` beside an `Amount$`, or on anything but a colour combo).
        const bool plainCombo = tokens.size() > 1 && tokens.first() == QLatin1String("Combo") &&
                                allSymbols(tokens.mid(1)) && !ability.has(QStringLiteral("Amount"));
        if (plainCombo) {
            amountText = ability.param(QStringLiteral("Each")).trimmed();
            out.singleColor = true;
        } else {
            out.unsupported << QStringLiteral("param:Mana.Each");
        }
    }
    int amount = amountText.toInt(&amountOk);
    if (out.tapAmountIsX || out.sacAmountIsX) {
        // MANA-X-TAP / MANA-X-SAC: X is how many permanents the cost taps or sacrifices, so the amount must be that
        // same X.
        const bool paidX = amountText == QLatin1String("Count$xPaid") ||
                           svars.value(amountText).trimmed() == QLatin1String("Count$xPaid");
        if (!paidX) {
            out.unsupported << QStringLiteral("mana-cost:") + (out.sacAmountIsX ? out.sacRaw : out.tapRaw);
            return;
        }
    }
    bool xPlus = false;
    if (!out.xCounter.isEmpty() && !out.xAddsBase) {
        // MANA-X-PLUS: `Amount$ Y` with `SVar:Y:SVar$X/Plus.N` and `SVar:X:Count$xPaid` is X + N: the storage path
        // of the battery's base amount plus X (Kyren Toy).
        const QString yText = svars.value(amountText).trimmed();
        const int slash = yText.indexOf(QLatin1String("/Plus."));
        if (yText.startsWith(QLatin1String("SVar$")) && slash > 5 && tokens.size() == 1 && allSymbols(tokens)) {
            bool plusOk = false;
            const int plus = yText.mid(slash + 6).toInt(&plusOk);
            if (plusOk && plus >= 1 && plus <= 10 &&
                svars.value(yText.mid(5, slash - 5)).trimmed() == QLatin1String("Count$xPaid")) {
                out.xAddsBase = true;
                amount = plus;
                xPlus = true;
            }
        }
    }
    if (xPlus) {
        // handled above
    } else if (!out.xCounter.isEmpty() && !out.xAddsBase) {
        // STORAGE-MANA: the amount is the X paid, so only an `Amount$` SVar that is `Count$xPaid`, of one fixed letter,
        // a choice of colours, or `Any`.
        const bool paidX = svars.value(amountText).trimmed() == QLatin1String("Count$xPaid");
        const bool oneLetter = tokens.size() == 1 && allSymbols(tokens);
        const bool anyOne = tokens == QStringList{QStringLiteral("Any")};
        const bool combo = tokens.size() > 1 && tokens.first() == QLatin1String("Combo") &&
                           (allSymbols(tokens.mid(1)) || tokens.mid(1) == QStringList{QStringLiteral("Any")});
        if (!paidX || (!oneLetter && !combo && !anyOne)) {
            out.unsupported << QStringLiteral("mana-x:%1 %2").arg(amountText, produced);
            return;
        }
        amount = 1;
    } else if (!amountOk) {
        const CountExpr expr = CountExpr::parseAmount(amountText, svars);
        if (!expr.isSupported() || expr.usesLibraryCards()) {
            out.unsupported << QStringLiteral("amount:%1").arg(amountText);
            return;
        }
        out.counted = true;
        out.count = expr;
        amount = 1;
    } else if (amount < 1) {
        out.unsupported << QStringLiteral("amount:%1").arg(amountText);
        return;
    }
    out.amount = amount;

    if (tokens.isEmpty()) {
        out.unsupported << QStringLiteral("produced:none");
    } else if (tokens.first() == QLatin1String("Combo")) {
        const QStringList rest = tokens.mid(1);
        if (rest == QStringList{QStringLiteral("Any")}) {
            out.choose = true;
            out.options = kColors;
        } else if (rest == QStringList{QStringLiteral("AnyDifferent")}) {
            if (out.counted || amount < 2 || amount > kColors.size()) {
                out.unsupported << QStringLiteral("produced:%1").arg(produced);
            } else {
                out.choose = true;
                out.options = kColors;
                out.anyDifferent = true;
            }
        } else if (rest == QStringList{QStringLiteral("ColorIdentity")} ||
                   rest == QStringList{QStringLiteral("ColorID")}) {
            out.choose = true;
            out.commanderIdentity = true;
        } else if (rest == QStringList{QStringLiteral("Chosen")}) {
            out.choose = true; // `Combo Chosen`: one mana of the colour the permanent chose
            out.chosenColor = true;
        } else if (allSymbols(rest)) {
            out.choose = true;
            out.options = rest.join(QString());
        } else if (rest.size() == 2 && rest.last() == QLatin1String("Chosen") && allSymbols({rest.first()})) {
            out.choose = true; // `Combo W Chosen`: {W} or one mana of the chosen colour
            out.options = rest.first();
            out.chosenColor = true;
        } else {
            out.unsupported << QStringLiteral("produced:%1").arg(produced);
        }
    } else if (tokens == QStringList{QStringLiteral("Any")}) {
        out.choose = true;
        out.options = kColors;
    } else if (tokens == QStringList{QStringLiteral("Chosen")}) {
        // CHARM-CHOICE-TAIL: one mana of the colour the permanent's ChooseColor recorded, read at tap time.
        out.choose = true;
        out.chosenColor = true;
    } else if (tokens == QStringList{QStringLiteral("Special"), QStringLiteral("LastNotedType")}) {
        if (out.counted || amount != 1 || !out.xCounter.isEmpty()) {
            out.unsupported << QStringLiteral("produced:%1").arg(produced);
        } else {
            out.choose = true; // one option at tap time: no prompt
            out.notedType = true;
        }
    } else if (tokens == QStringList{QStringLiteral("Special"), QStringLiteral("DoubleManaInPool")}) {
        if (out.counted || amount != 1 || !out.xCounter.isEmpty()) {
            out.unsupported << QStringLiteral("produced:%1").arg(produced);
        } else {
            out.doublePool = true;
            out.amount = 0;
        }
    } else if (tokens.size() >= 3 && tokens.first() == QLatin1String("Special") &&
               tokens.at(1) == QLatin1String("EachColorAmong_Valid")) {
        out.eachColor = true;
        out.eachColorValid = ValidSelector::parse(tokens.mid(2).join(QLatin1Char(' ')));
        for (const QString &part : out.eachColorValid.unsupported) {
            out.unsupported << QStringLiteral("valid:") + part;
        }
        if (out.counted || amount != 1) {
            out.unsupported << QStringLiteral("produced:%1 x%2").arg(produced).arg(amount);
        }
    } else if (allSymbols(tokens)) {
        if (out.counted && tokens.size() > 1) {
            out.unsupported << QStringLiteral("produced:%1 counted").arg(produced);
        } else if (tokens.size() > 1 && amount != 1) {
            out.unsupported << QStringLiteral("produced:%1 x%2").arg(produced).arg(amount);
        } else {
            for (int i = 0; i < amount; ++i) {
                out.fixed += tokens.join(QString());
            }
            if (tokens.size() > 1) {
                out.amount = tokens.size();
            }
        }
    } else {
        out.unsupported << QStringLiteral("produced:%1").arg(produced);
    }
}

void parseReflected(const ScriptAbility &ability, ManaAbility &out)
{
    out.reflected = true;
    out.choose = true;
    out.amount = 1;
    const QString property = ability.param(QStringLiteral("ReflectProperty")).trimmed();
    const QString colorOrType = ability.param(QStringLiteral("ColorOrType")).trimmed();
    // MANA-QW: `Is` reads the matching permanents' own colours; colourless is not a colour, so `Type` stays manual.
    out.reflectIs = property == QLatin1String("Is") && colorOrType == QLatin1String("Color");
    if (property != QLatin1String("Produce") && !out.reflectIs) {
        out.unsupported << QStringLiteral("reflect:%1").arg(property);
    }
    if (colorOrType == QLatin1String("Type")) {
        out.reflectType = true;
    } else if (colorOrType != QLatin1String("Color")) {
        out.unsupported << QStringLiteral("reflect-kind:%1").arg(colorOrType);
    }
    const QString valid = ability.param(QStringLiteral("Valid")).trimmed();
    if (valid == QLatin1String("Defined.Imprinted") && out.reflectIs) {
        // MANA-REFLECT-IMPRINT: the card imprinted on this permanent (Chrome Mox), read by the server at tap time.
        out.reflectImprinted = true;
    } else if (valid.startsWith(QLatin1String("Defined.ValidGraveyard ")) && out.reflectIs) {
        // MANA-REFLECT-GRAVEYARD: a colour among the matching cards in the activator's graveyard (Corrupted Grafstone,
        // The Grey Havens), read by the server at tap time.
        out.reflectGraveyard = true;
        out.reflectValid = ValidSelector::parse(valid.mid(int(QStringLiteral("Defined.ValidGraveyard ").size())));
        for (const QString &part : out.reflectValid.unsupported) {
            out.unsupported << QStringLiteral("valid:") + part;
        }
    } else if (valid == QLatin1String("Defined.Self") && out.reflectIs) {
        // MANA-REFLECT-SELF: the permanent's own colours (Katilda, Dawnhart Prime). The server scans the board for
        // the selector, and `Card.Self` matches only the source, so that is the same set.
        out.reflectValid = ValidSelector::parse(QStringLiteral("Card.Self"));
    } else if (valid == QLatin1String("Defined.ExiledWith") && out.reflectIs) {
        // MANA-REFLECT-EXILED-WITH: the colours of the cards the source's own ability exiled with it (Pit of
        // Offerings), read by the server from the exiled-with records at tap time.
        out.reflectExiledWith = true;
    } else if (valid == QLatin1String("Defined.Sacrificed")) {
        // MANA-REFLECT-PICK: the colours of the permanent the cost sacrifices (Squandered Resources). The server reads
        // the pick; before it is made, the colours of every candidate are offered. parseManaLine requires the cost to
        // have that pick.
        out.reflectSacrificed = true;
    } else if (valid == QLatin1String("Defined.Untapped")) {
        // MANA-REFLECT-PICK: the colours of the permanent the cost untaps (Benthic Explorers), read like the above.
        out.reflectUntapped = true;
    } else if (valid.startsWith(QLatin1String("Defined")) || valid.isEmpty()) {
        out.unsupported << QStringLiteral("reflect-valid:%1").arg(valid);
        return;
    } else {
        out.reflectValid = ValidSelector::parse(valid);
        for (const QString &part : out.reflectValid.unsupported) {
            out.unsupported << QStringLiteral("valid:") + part;
        }
    }
    // RestrictValid is not refused here: parseManaLine reads it (ManaRestriction::parse) and the server's CostPayer
    // enforces it when the mana is spent, for a reflected line as for any other.
    if (ability.has(QStringLiteral("SubAbility"))) {
        out.unsupported << QStringLiteral("param:%1.SubAbility").arg(ability.api);
    }
}

/// What a mana ability's cost asks of the server (MANA-S9).
struct CostShape
{
    bool tap = false;
    /// `Q` (the untap symbol): the permanent must be tapped and becomes untapped, opposite to `T`.
    bool untap = false;
    int life = 0;
    QString selfExileFrom; ///< `ExileFromHand<1/CARDNAME>` / `ExileFromGrave<1/CARDNAME>`: the zone
    bool sacSelf = false;
    /// `Exile<1/CARDNAME>` (`Exile`) or `Return<1/CARDNAME>` (`Hand`): the same self-leaving cost as sacSelf (which is
    /// also set), but the permanent goes there instead of the graveyard and is not sacrificed. Empty: a sacrifice.
    QString selfDestination;
    bool exert = false; ///< MANA-EXERT: `Exert<1/CARDNAME>` with `T`: the permanent skips its controller's next untap
    /// MANA-SAC: `Sac<1/Valid>` of another permanent the player picks (Ashnod's Altar, Phyrexian Tower).
    QString sacValid;
    QString sacDescription;
    /// MANA-X-SAC: `Sac<X/Valid>`: the player picks at least one matching permanent and X is how many they sacrificed.
    bool sacAmountIsX = false;
    QString sacRaw;
    /// `Exile<1/Valid>` of another permanent the player picks: the same pick as sacValid, sent to exile (Food Chain).
    bool sacToExile = false;
    /// MANA-TAPX: `tapXType<N/Valid>`, another untapped permanent the player picks (Springleaf Drum, Urza). With `X`
    /// for N the picks are also the amount (MANA-X-TAP).
    QString tapValid;
    int tapAmount = 1;
    bool tapAmountIsX = false;
    bool tapUntaps = false; ///< `untapYType<N/Valid>`: the picks must be tapped and become untapped (tapValid holds it)
    QString tapDescription;
    QString tapRaw;
    /// MANA-COST-PICK: a `Discard<N/Valid>`, `ExileFromGrave<N/Valid>` or `ExileFromHand<N/Valid>` part: cards the
    /// player picks from their hand or graveyard. `CollectEvidence<N>` is read as an `ExileFromGrave` pick whose
    /// `N` is the least summed mana value of the picks (pickTotalManaValue), not their count.
    QString pickKind;
    QString pickValid;
    int pickAmount = 0;
    bool pickTotalManaValue = false;
    QString pickDescription;
    QString pickRaw;
    QString xCounter;    ///< STORAGE-MANA: `SubCounter<X/TYPE>` from the permanent itself
    QString counterType; ///< fixed `SubCounter<N/TYPE>`
    int counterAmount = 0;
    /// `AddCounter<N/LOYALTY>`, `Mill<N>`, `PayEnergy<N>` (fixed N >= 1): the server reads them back from the cost.
    bool loyaltyGain = false;
    /// `AddCounter<0/LOYALTY>` / `SubCounter<0/LOYALTY>`: a loyalty ability that changes nothing, but is still a cost
    /// (and still the turn's one loyalty activation).
    bool loyaltyNoop = false;
    bool mill = false;
    bool energy = false;
    bool hasMana = false;
    Cost mana;       ///< the mana part alone
    QString blocker; ///< the first part the mana path does not pay, as the reason names it; empty when runnable
};

/// A cost part separates its alternatives with `;` (`Artifact;Creature`), a selector with `,`.
QString costSelector(const QString &selector)
{
    return QString(selector).replace(QLatin1Char(';'), QLatin1Char(','));
}

/// A cost part whose amount is a plain integer >= 1 (`Mill<2>`), not X.
bool isFixedAmount(const CostPart &part)
{
    return !part.amountIsX && part.amount >= 1 && part.amountText.trimmed() == QString::number(part.amount);
}

/// `X1+`: Forge's X with a minimum of one (Rasputin, Jetfire), the same announced X as `X`. The server reads it like
/// `X`; only the least amount differs, and the X path already asks for at least one.
bool isXAmount(const CostPart &part)
{
    return part.amountIsX || part.amountText.trimmed() == QLatin1String("X1+");
}

/// A part's third argument that only names the source (`NICKNAME`, `CARDNAME`), not another card to pick.
bool namesSource(const QString &description)
{
    return description.isEmpty() || description == QLatin1String("NICKNAME") ||
           description == QLatin1String("CARDNAME");
}

/// A mana ability the server runs costs a mix of `T`, a plain mana part, `PayLife<N>` for a fixed N, counters, and one
/// permanent to sacrifice or tap. Anything else (tapping several permanents, discarding, exiling from a graveyard...)
/// names its part.
CostShape costShape(const ScriptAbility &ability)
{
    CostShape shape;
    const Cost cost = Cost::parse(ability.param(QStringLiteral("Cost")));
    shape.tap = cost.tap;
    shape.untap = cost.untap && !cost.tap;
    if (cost.untap && cost.tap) {
        shape.blocker = QStringLiteral("Q");
        return shape;
    }
    for (const QString &token : cost.unknownTokens) {
        shape.blocker = token;
        return shape;
    }
    for (const CostPart &part : cost.parts) {
        if (part.kind == QLatin1String("PayLife") && !part.amountIsX && part.amount >= 1 && part.selector.isEmpty()) {
            shape.life += part.amount;
        } else if (part.kind == QLatin1String("SubCounter") && isXAmount(part) && shape.xCounter.isEmpty() &&
                   !part.selector.isEmpty() && part.selector != QLatin1String("LOYALTY") &&
                   namesSource(part.description) && ability.api == QLatin1String("Mana")) {
            shape.xCounter = part.selector;
        } else if (part.kind == QLatin1String("SubCounter") && !part.amountIsX && part.amount >= 1 &&
                   shape.counterType.isEmpty() && !part.selector.isEmpty() &&
                   part.selector != QLatin1String("LOYALTY") && ability.api == QLatin1String("Mana") &&
                   part.amountText.trimmed() == QString::number(part.amount) && namesSource(part.description)) {
            shape.counterType = part.selector;
            shape.counterAmount = part.amount;
        } else if (part.kind == QLatin1String("AddCounter") && !part.amountIsX && part.amount >= 1 &&
                   shape.counterType.isEmpty() && !part.selector.isEmpty() &&
                   part.selector != QLatin1String("LOYALTY") && ability.api == QLatin1String("Mana") &&
                   part.amountText.trimmed() == QString::number(part.amount)) {
            // MANA-BATTERY: a charge counter put on the permanent is a cost too; a negative amount adds it.
            shape.counterType = part.selector;
            shape.counterAmount = -part.amount;
        } else if ((part.kind == QLatin1String("AddCounter") || part.kind == QLatin1String("SubCounter")) &&
                   !shape.loyaltyGain && !part.amountIsX && part.selector == QLatin1String("LOYALTY") &&
                   part.amount == 0 && part.amountText.trimmed() == QLatin1String("0") &&
                   ability.api == QLatin1String("Mana")) {
            // `+0` / `-0`: a loyalty cost that changes nothing (Ugin, Eye of the Storms).
            shape.loyaltyNoop = true;
        } else if ((part.kind == QLatin1String("AddCounter") || part.kind == QLatin1String("SubCounter")) &&
                   !shape.loyaltyGain && !part.amountIsX && part.selector == QLatin1String("LOYALTY") &&
                   part.loyaltyDelta().value_or(0) != 0 && isFixedAmount(part) &&
                   ability.api == QLatin1String("Mana")) {
            // `SubCounter<N/LOYALTY>` (a minus loyalty ability that makes mana) is paid the same way, downwards
            shape.loyaltyGain = true;
        } else if (part.kind == QLatin1String("Mill") && !shape.mill && isFixedAmount(part) &&
                   part.selector.isEmpty() && ability.api == QLatin1String("Mana")) {
            shape.mill = true;
        } else if (part.kind == QLatin1String("PayEnergy") && !shape.energy && isFixedAmount(part) &&
                   part.selector.isEmpty() && ability.api == QLatin1String("Mana")) {
            shape.energy = true;
        } else if (part.kind == QLatin1String("Exert") && !shape.exert && !part.amountIsX && part.amount == 1 &&
                   part.targetsSelf() && cost.tap) {
            shape.exert = true;
        } else if (part.kind == QLatin1String("Sac") && !shape.sacSelf && !part.amountIsX && part.amount == 1 &&
                   part.targetsSelf()) {
            shape.sacSelf = true;
        } else if ((part.kind == QLatin1String("ExileFromHand") || part.kind == QLatin1String("ExileFromGrave")) &&
                   shape.selfExileFrom.isEmpty() && !part.amountIsX && part.amount == 1 && part.targetsSelf() &&
                   ability.api == QLatin1String("Mana")) {
            shape.selfExileFrom =
                part.kind == QLatin1String("ExileFromHand") ? QStringLiteral("Hand") : QStringLiteral("Graveyard");
        } else if ((part.kind == QLatin1String("Exile") || part.kind == QLatin1String("Return")) && !shape.sacSelf &&
                   !part.amountIsX && part.amount == 1 && part.amountText.trimmed() == QLatin1String("1") &&
                   part.targetsSelf()) {
            shape.sacSelf = true;
            shape.selfDestination =
                part.kind == QLatin1String("Exile") ? QStringLiteral("Exile") : QStringLiteral("Hand");
        } else if (part.kind == QLatin1String("Sac") && !shape.sacSelf && shape.sacValid.isEmpty() &&
                   (isXAmount(part) || part.amount == 1) && !part.selector.isEmpty() &&
                   ValidSelector::parse(costSelector(part.selector)).isSupported()) {
            shape.sacValid = costSelector(part.selector);
            shape.sacDescription = part.description;
            shape.sacAmountIsX = isXAmount(part);
            shape.sacRaw = part.raw;
        } else if (part.kind == QLatin1String("Exile") && !shape.sacSelf && shape.sacValid.isEmpty() &&
                   !part.amountIsX && part.amount == 1 && part.amountText.trimmed() == QLatin1String("1") &&
                   !part.selector.isEmpty() && !part.targetsSelf() &&
                   ValidSelector::parse(costSelector(part.selector)).isSupported()) {
            // Exile one permanent the player picks from the battlefield (Food Chain): a sacrifice pick that goes to
            // exile.
            shape.sacValid = costSelector(part.selector);
            shape.sacDescription = part.description;
            shape.sacToExile = true;
            shape.sacRaw = part.raw;
        } else if (part.kind == QLatin1String("tapXType") && shape.tapValid.isEmpty() &&
                   (isXAmount(part) || part.amount >= 1) && !part.selector.isEmpty() && !part.targetsSelf() &&
                   ValidSelector::parse(costSelector(part.selector)).isSupported()) {
            shape.tapValid = costSelector(part.selector);
            shape.tapAmountIsX = isXAmount(part);
            shape.tapAmount = shape.tapAmountIsX ? 1 : part.amount;
            shape.tapDescription = part.description;
            shape.tapRaw = part.raw;
        } else if (part.kind == QLatin1String("untapYType") && shape.tapValid.isEmpty() &&
                   (isXAmount(part) || part.amount >= 1) && !part.selector.isEmpty() && !part.targetsSelf() &&
                   ValidSelector::parse(costSelector(part.selector)).isSupported()) {
            // MANA-UNTAP-PICK: `untapYType<N/Valid>` is the untap twin of `tapXType`: the picks are tapped already and
            // become untapped (Benthic Explorers).
            shape.tapValid = costSelector(part.selector);
            shape.tapUntaps = true;
            shape.tapAmountIsX = isXAmount(part);
            shape.tapAmount = shape.tapAmountIsX ? 1 : part.amount;
            shape.tapDescription = part.description;
            shape.tapRaw = part.raw;
        } else if (part.kind == QLatin1String("CollectEvidence") && shape.pickKind.isEmpty() && !part.amountIsX &&
                   part.amount >= 1 && part.selector.isEmpty()) {
            // MANA-COST-PICK: collect evidence N: exile any number of graveyard cards whose mana values total N.
            shape.pickKind = QStringLiteral("ExileFromGrave");
            shape.pickValid = QStringLiteral("Card");
            shape.pickAmount = part.amount;
            shape.pickTotalManaValue = true;
            shape.pickDescription = part.description;
            shape.pickRaw = part.raw;
        } else if (part.kind == QLatin1String("Discard") && part.selector == QLatin1String("Hand") &&
                   part.amountText.trimmed() == QLatin1String("0") && shape.pickKind.isEmpty()) {
            // `Discard<0/Hand>`: discard your whole hand (Lion's Eye Diamond); nothing is picked.
            shape.pickKind = part.kind;
            shape.pickValid = part.selector;
            shape.pickAmount = 0;
            shape.pickDescription = part.description;
            shape.pickRaw = part.raw;
        } else if ((part.kind == QLatin1String("Discard") || part.kind == QLatin1String("ExileFromGrave") ||
                    part.kind == QLatin1String("ExileFromHand")) &&
                   shape.pickKind.isEmpty() && !part.amountIsX && part.amount >= 1 && !part.selector.isEmpty() &&
                   ValidSelector::parse(costSelector(part.selector)).isSupported()) {
            shape.pickKind = part.kind;
            shape.pickValid = costSelector(part.selector);
            shape.pickAmount = part.amount;
            shape.pickDescription = part.description;
            shape.pickRaw = part.raw;
        } else {
            shape.blocker = part.raw;
            return shape;
        }
    }
    if (!cost.mana.isEmpty()) {
        Cost manaOnly;
        manaOnly.mana = cost.mana;
        manaOnly.empty = false;
        const QStringList reasons = manaOnly.unsupportedReasons();
        if (!cost.mana.valid || !reasons.isEmpty()) {
            shape.blocker =
                reasons.isEmpty() ? QStringLiteral("mana") : reasons.first().mid(QStringLiteral("cost:").size());
            return shape;
        }
        shape.hasMana = true;
        shape.mana = manaOnly;
    }
    if (shape.sacAmountIsX && shape.sacSelf) {
        shape.blocker = shape.sacRaw; // one sacrifice shape at a time
        return shape;
    }
    if (!shape.xCounter.isEmpty() && (shape.sacSelf || !shape.sacValid.isEmpty())) {
        shape.blocker = QStringLiteral("SubCounter<X/%1>").arg(shape.xCounter);
    }
    if (!shape.counterType.isEmpty() && (shape.sacSelf || !shape.sacValid.isEmpty() || !shape.xCounter.isEmpty())) {
        shape.blocker = QStringLiteral("SubCounter<%1/%2>").arg(shape.counterAmount).arg(shape.counterType);
    }
    const bool otherCost = shape.sacSelf || !shape.sacValid.isEmpty() || !shape.tapValid.isEmpty() ||
                           !shape.xCounter.isEmpty() || !shape.counterType.isEmpty() || shape.exert ||
                           !shape.pickKind.isEmpty();
    if ((shape.loyaltyGain || shape.mill || shape.energy) && otherCost) {
        // one cost shape at a time: no printed card combines them
        shape.blocker = shape.loyaltyGain ? QStringLiteral("AddCounter<LOYALTY>")
                        : shape.mill      ? QStringLiteral("Mill")
                                          : QStringLiteral("PayEnergy");
        return shape;
    }
    if (!shape.tapValid.isEmpty() && (shape.sacSelf || !shape.sacValid.isEmpty() || !shape.xCounter.isEmpty() ||
                                      !shape.counterType.isEmpty() || !shape.pickKind.isEmpty())) {
        shape.blocker = shape.tapRaw; // one pick per activation, and no printed card combines them
    }
    if (!shape.pickKind.isEmpty() &&
        (!shape.sacValid.isEmpty() || !shape.xCounter.isEmpty() || !shape.counterType.isEmpty())) {
        // One card pick per activation; sacrificing the source itself can go with it (Lion's Eye Diamond).
        shape.blocker = shape.pickRaw;
    }
    if (shape.exert && (shape.sacSelf || !shape.sacValid.isEmpty() || !shape.tapValid.isEmpty() ||
                        !shape.xCounter.isEmpty() || !shape.counterType.isEmpty() || !shape.pickKind.isEmpty())) {
        shape.blocker = QStringLiteral("Exert<1/CARDNAME>"); // no printed card combines them; one cost shape at a time
    }
    if (!shape.tap && !shape.sacSelf && shape.sacValid.isEmpty() && shape.tapValid.isEmpty() && !shape.hasMana &&
        shape.life == 0 && shape.xCounter.isEmpty() && shape.counterType.isEmpty() && !shape.loyaltyGain &&
        !shape.loyaltyNoop && !shape.mill && !shape.energy && shape.pickKind.isEmpty() &&
        shape.selfExileFrom.isEmpty()) {
        shape.blocker = QStringLiteral("none");
    }
    return shape;
}

/// True when `SubAbility$` is a plain self-damage link (`DB$ DealDamage | NumDmg$ N | Defined$ You`), as on
/// painlands and Talismans. Anything else (Draw, PutCounter, Sacrifice, Effect, chained SubAbility$) returns false.
bool parseSelfDamageSubAbility(const ScriptAbility &ability, const QMap<QString, QString> &svars, int &damageOut)
{
    const QString name = ability.param(QStringLiteral("SubAbility")).trimmed();
    if (name.isEmpty() || !svars.contains(name)) {
        return false;
    }
    const ScriptAbility sub = ScriptAbility::parse(svars.value(name));
    if (!sub.isValid() || sub.kind != QLatin1String("DB") || sub.api != QLatin1String("DealDamage")) {
        return false;
    }
    for (const auto &param : sub.params) {
        if (isIgnoredParam(param.first)) {
            continue;
        }
        if (param.first != QLatin1String("NumDmg") && param.first != QLatin1String("Defined")) {
            return false;
        }
    }
    if (sub.param(QStringLiteral("Defined")).trimmed() != QLatin1String("You")) {
        return false;
    }
    bool ok = false;
    const int dmg = sub.param(QStringLiteral("NumDmg")).trimmed().toInt(&ok);
    if (!ok || dmg < 1) {
        return false;
    }
    damageOut = dmg;
    return true;
}

/// MANA-SUB: true when the `SubAbility$` chain starting at SVar @p name is one the generic resolver runs at once with
/// no questions asked: only effects with nothing to choose or target (they would have to be answered after the mana is
/// already added), judged by the same checks as any ability chain.
bool riderChainHas(const CardFace &face, const QString &name, const QString &text)
{
    QString next = name;
    for (int depth = 0; depth <= 8 && face.svars.contains(next); ++depth) {
        const QString link = face.svars.value(next);
        if (link.contains(text)) {
            return true;
        }
        next = ScriptAbility::parse(link).param(QStringLiteral("SubAbility")).trimmed();
    }
    return false;
}

/// T8-445: true when every link of the rider chain at SVar @p name names its player or card by a `Triggered...` word
/// (or `Self`): a bonus any player's tap can fire runs for the player who tapped, so a link that leaves `Defined$` out
/// or says `You`/`Opponent` (the trigger's controller, not the tapper) is not read.
bool riderTapperScoped(const CardFace &face, const QString &name)
{
    static const QRegularExpression holderWord(QStringLiteral("\\b(You|Opponent|YouCtrl|OppCtrl)\\b"));
    QString next = name;
    for (int depth = 0; !next.isEmpty() && depth <= 8; ++depth) {
        const ScriptAbility link = ScriptAbility::parse(face.svars.value(next));
        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
        if (defined.isEmpty() || holderWord.match(defined).hasMatch()) {
            return false;
        }
        next = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    return next.isEmpty();
}

/// T8-445: with @p bonusContext a TapsForMana bonus's rider is judged in the trigger's own scope (`TriggeredCard` the
/// tapped permanent, `TriggeredActivator` the player who tapped it), so the final probe is a `T:Mode$ TapsForMana`
/// trigger instead of a reflexive `SP$ ImmediateTrigger`.
bool riderRunnable(const CardFace &face, const QString &name, bool sacrificesSelf, bool bonusContext = false)
{
    // RollDice only announces the roll: the triggers it makes are kept with the mana action, so undoing the mana
    // withdraws them too.
    static const QSet<QString> apis = {"GainLife",         "LoseLife", "Draw",        "DealDamage", "PutCounter",
                                       "RemoveCounter",    "Mill",     "Poison",      "Effect",     "DelayedTrigger",
                                       "ImmediateTrigger", "RollDice", "ChooseColor", "Scry",       "EndOfTurn"};
    static const QStringList questions = {"ValidTgts", "Optional", "OptionalDecider", "UnlessCost", "TargetMin",
                                          "TargetMax", "Choices",  "ChooseCounter",   "TgtPrompt",  "UpTo"};
    QString next = name;
    for (int depth = 0; !next.isEmpty(); ++depth) {
        if (depth > 8 || !face.svars.contains(next)) {
            return false;
        }
        const QString text = face.svars.value(next);
        const ScriptAbility link = ScriptAbility::parse(text);
        if (!link.isValid() || link.kind != QLatin1String("DB") || !apis.contains(link.api)) {
            return false;
        }
        for (const QString &key : questions) {
            if (link.has(key)) {
                return false;
            }
        }
        // A colour choice asks nobody only when the game rolls it (`Random$ True`, Gem Bazaar's re-roll) for the
        // permanent's controller; any other pick would need an answer after the mana is already added.
        if (link.api == QLatin1String("ChooseColor") &&
            (link.param(QStringLiteral("Random")).trimmed() != QLatin1String("True") ||
             link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You"))) {
            return false;
        }
        if (link.api == QLatin1String("RemoveCounter") &&
            (link.param(QStringLiteral("CounterType")).trimmed() == QLatin1String("Any") ||
             link.param(QStringLiteral("CounterNum")).trimmed() == QLatin1String("Any"))) {
            return false;
        }
        // An untap hold on the producing permanent is read by isDontUntapEffect alone; any other shape stays manual.
        for (const QString &line : link.param(QStringLiteral("ReplacementEffects")).split(QLatin1Char(','))) {
            if (ScriptAbility::parse(face.svars.value(line.trimmed())).api == QLatin1String("Untap")) {
                return false;
            }
        }
        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
        if (defined.contains(QLatin1String("Targeted")) || (sacrificesSelf && text.contains(QLatin1String("Self")))) {
            return false; // a sacrificed permanent is gone when the rider's undo would look for it
        }
        next = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    // The chain's own checks, as the resolver judges a reflexive trigger's Execute$ chain.
    CardFace probe = face;
    probe.abilities.clear();
    probe.statics.clear();
    probe.replacements.clear();
    probe.triggers.clear();
    if (bonusContext) {
        // T8-445: a TapsForMana trigger (no Static$ True), so checkTrigger walks the rider chain in the trigger's
        // scope: `TriggeredCard` is the tapped permanent, `TriggeredActivator` the player who tapped it.
        probe.triggers.append(
            ScriptAbility::parse(QStringLiteral("Mode$ TapsForMana | ValidCard$ Card | Execute$ %1").arg(name)));
    } else {
        probe.abilities.append(ScriptAbility::parse(QStringLiteral("SP$ ImmediateTrigger | Execute$ %1").arg(name)));
    }
    const FaceSupport support = checkSupport(probe);
    return support.abilities.size() == 1 && support.abilities.first().reasons.isEmpty();
}

/// Whether @p ability is a `Mana` / `ManaReflected` line that is no mana ability (a loyalty ability, or some part of it
/// targets): it is activated on the stack like any other ability, and left out of manaAbilities().
bool usesStackPath(const CardFace &face, const ScriptAbility &ability)
{
    return ability.kind == QLatin1String("AB") &&
           (ability.api == QLatin1String("Mana") || ability.api == QLatin1String("ManaReflected")) &&
           !isManaAbility(face, ability);
}

/// The reasons the stack path would give @p ability: the line judged as the spell-like chain the stack resolves (the
/// loyalty cost and `Planeswalker$` are paid and checked elsewhere).
QStringList stackPathReasons(const CardFace &face, const ScriptAbility &ability)
{
    ScriptAbility line = ability;
    line.kind = QStringLiteral("SP");
    for (int i = line.params.size() - 1; i >= 0; --i) {
        if (line.params[i].first == QLatin1String("Cost") || line.params[i].first == QLatin1String("Planeswalker")) {
            line.params.removeAt(i);
        }
    }
    CardFace probe = face;
    probe.abilities = {line};
    probe.statics.clear();
    probe.replacements.clear();
    probe.triggers.clear();
    const FaceSupport support = checkSupport(probe);
    return support.abilities.size() == 1 ? support.abilities.first().reasons : QStringList{};
}

/// True when @p sub has no params but @p allowed (and the ignored descriptive ones).
bool onlyParams(const ScriptAbility &sub, const QStringList &allowed)
{
    for (const auto &param : sub.params) {
        if (!isIgnoredParam(param.first) && !allowed.contains(param.first)) {
            return false;
        }
    }
    return true;
}

/// `SubAbility$` sacrificing the source once the cost's @p counterType has run out (depletion lands).
bool isSacrificeWhenEmpty(const ScriptAbility &ability, const QMap<QString, QString> &svars, const QString &counterType)
{
    if (counterType.isEmpty()) {
        return false;
    }
    const ScriptAbility sub = ScriptAbility::parse(svars.value(ability.param(QStringLiteral("SubAbility")).trimmed()));
    return sub.isValid() && sub.kind == QLatin1String("DB") && sub.api == QLatin1String("Sacrifice") &&
           onlyParams(sub, {QStringLiteral("SacValid"), QStringLiteral("ConditionPresent")}) &&
           sub.param(QStringLiteral("SacValid")).trimmed() == QLatin1String("Self") &&
           sub.param(QStringLiteral("ConditionPresent")).trimmed() ==
               QStringLiteral("Card.Self+counters_EQ0_%1").arg(counterType);
}

/// `SubAbility$` `DB$ Effect | ReplacementEffects$ DontUntap | RememberObjects$ Self | Duration$
/// UntilTheEndOfYourNextUntap` (Cinder Marsh cycle): the permanent skips its controller's next untap step.
bool isDontUntapEffect(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    const ScriptAbility sub = ScriptAbility::parse(svars.value(ability.param(QStringLiteral("SubAbility")).trimmed()));
    if (!sub.isValid() || sub.kind != QLatin1String("DB") || sub.api != QLatin1String("Effect") ||
        !onlyParams(sub, {QStringLiteral("ReplacementEffects"), QStringLiteral("RememberObjects"),
                          QStringLiteral("ExileOnMoved"), QStringLiteral("Duration")}) ||
        sub.param(QStringLiteral("RememberObjects")).trimmed() != QLatin1String("Self") ||
        (sub.has(QStringLiteral("ExileOnMoved")) &&
         sub.param(QStringLiteral("ExileOnMoved")).trimmed() != QLatin1String("Battlefield")) ||
        sub.param(QStringLiteral("Duration")).trimmed() != QLatin1String("UntilTheEndOfYourNextUntap")) {
        return false;
    }
    const QString replName = sub.param(QStringLiteral("ReplacementEffects")).trimmed();
    if (replName.isEmpty() || replName.contains(QLatin1Char(',')) || !svars.contains(replName)) {
        return false;
    }
    const ScriptAbility repl = ScriptAbility::parse(svars.value(replName));
    const QString turnCtrl = repl.param(QStringLiteral("ValidStepTurnToController")).trimmed();
    return repl.isValid() && repl.kind == QLatin1String("Event") && repl.api == QLatin1String("Untap") &&
           onlyParams(repl, {QStringLiteral("ValidCard"), QStringLiteral("ValidStepTurnToController"),
                             QStringLiteral("Layer")}) &&
           repl.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.IsRemembered") &&
           (turnCtrl == QLatin1String("Player.Activator") || turnCtrl == QLatin1String("You")) &&
           repl.param(QStringLiteral("Layer")).trimmed() == QLatin1String("CantHappen");
}

/// `SubAbility$` `DB$ Pump | Defined$ Self | KW$ HIDDEN During your next untap step, as you untap your permanents,
/// return <name> to its owner's hand.` (Undiscovered Paradise): the permanent returns to hand at its controller's
/// next untap step.
bool isReturnAtUntapPump(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    const ScriptAbility sub = ScriptAbility::parse(svars.value(ability.param(QStringLiteral("SubAbility")).trimmed()));
    if (!sub.isValid() || sub.kind != QLatin1String("DB") || sub.api != QLatin1String("Pump") ||
        !onlyParams(sub, {QStringLiteral("Defined"), QStringLiteral("KW"), QStringLiteral("Duration")}) ||
        sub.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self")) {
        return false;
    }
    // The real script spells `Duration$ Permanent` (the mark lasts until the untap step); no other value.
    if (sub.has(QStringLiteral("Duration")) &&
        sub.param(QStringLiteral("Duration")).trimmed() != QLatin1String("Permanent")) {
        return false;
    }
    const QString kw = sub.param(QStringLiteral("KW")).trimmed();
    return kw.startsWith(QLatin1String("HIDDEN During your next untap step, as you untap your permanents, return ")) &&
           kw.endsWith(QLatin1String(" to its owner's hand."));
}

/// MANA-BATTERY: `SubAbility$` `DB$ Mana | Produced$ <same> | Amount$ X` (`X:Count$xPaid`) beside `SubCounter<X/...>`.
bool parseBatterySubAbility(const ScriptAbility &ability, const QMap<QString, QString> &svars, const QString &xCounter)
{
    if (xCounter.isEmpty()) {
        return false;
    }
    const ScriptAbility sub = ScriptAbility::parse(svars.value(ability.param(QStringLiteral("SubAbility")).trimmed()));
    if (!sub.isValid() || sub.kind != QLatin1String("DB") || sub.api != QLatin1String("Mana") ||
        !onlyParams(sub, {QStringLiteral("Produced"), QStringLiteral("Amount")})) {
        return false;
    }
    if (sub.param(QStringLiteral("Amount")).trimmed() != QLatin1String("X") ||
        svars.value(QStringLiteral("X")).trimmed() != QLatin1String("Count$xPaid")) {
        return false;
    }
    const QString mainProd = ability.param(QStringLiteral("Produced")).trimmed();
    const QString subProd = sub.param(QStringLiteral("Produced")).trimmed();
    bool baseOk = false;
    const int baseAmt = ability.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed().toInt(&baseOk);
    return mainProd.size() == 1 && kSymbols.contains(mainProd) && subProd == mainProd && baseOk && baseAmt >= 1;
}

/// The `ConditionCheckSVar$` / `ConditionSVarCompare$` gate of one half, as the condition reader takes it.
StaticCondition halfGate(const ScriptAbility &half)
{
    return StaticCondition::parseParams(
        ScriptAbility::parse(QStringLiteral("DB$ Mana | CheckSVar$ %1 | SVarCompare$ %2")
                                 .arg(half.param(QStringLiteral("ConditionCheckSVar")).trimmed(),
                                      half.param(QStringLiteral("ConditionSVarCompare")).trimmed())));
}

/// Two exclusive halves: `AB$ Mana` gated `EQ0` chaining into a `DB$ Mana` gated `GE1` on the same SVar. Fills
/// @p mana with the first half's production and `upgraded` with the second's. False for any other shape.
bool parseExclusiveHalves(const ScriptAbility &ability, const QMap<QString, QString> &svars, ManaAbility &mana)
{
    const ScriptAbility sub = ScriptAbility::parse(svars.value(ability.param(QStringLiteral("SubAbility")).trimmed()));
    const QString check = QStringLiteral("ConditionCheckSVar");
    const QString compare = QStringLiteral("ConditionSVarCompare");
    if (!sub.isValid() || sub.kind != QLatin1String("DB") || sub.api != QLatin1String("Mana") ||
        !onlyParams(sub, {QStringLiteral("Produced"), check, compare}) || !ability.has(check) ||
        ability.param(check).trimmed() != sub.param(check).trimmed() ||
        ability.param(compare).trimmed() != QLatin1String("EQ0") ||
        sub.param(compare).trimmed() != QLatin1String("GE1")) {
        return false;
    }
    const StaticCondition gate = halfGate(sub);
    if (!gate.isSupported() || !gate.unmeasurable(svars).isEmpty()) {
        return false;
    }
    ScriptAbility first = ability;
    first.params.erase(std::remove_if(first.params.begin(), first.params.end(),
                                      [&](const auto &param) {
                                          return param.first == check || param.first == compare ||
                                                 param.first == QLatin1String("SubAbility");
                                      }),
                       first.params.end());
    ManaAbility second = mana;
    mana.condition = StaticCondition::parseParams(first);
    if (!mana.condition.isSupported()) {
        mana.unsupported += mana.condition.reasons;
    } else if (mana.condition.conditional) {
        mana.unsupported += mana.condition.unmeasurable(svars);
    }
    parseProduced(first, svars, mana);
    parseProduced(sub, svars, second);
    mana.unsupported += second.unsupported;
    mana.upgradeWhen = gate;
    mana.upgraded = std::make_shared<const ManaAbility>(second);
    return true;
}

void addLetters(const QString &text, QString &letters)
{
    for (const QChar c : text) {
        if (kColors.contains(c) && !letters.contains(c)) {
            letters.append(c);
        }
    }
}

/// The reasons a Mana line that is no mana ability, resolved on the stack, can't be run: a printed or a granted one.
QStringList stackManaReasons(const CardFace &face, const ScriptAbility &ability)
{
    // MANA-TARGET: a line with its own ValidTgts$ is not judged as a chain; only the cost parts the activation path
    // cannot pay are named, with the reasons the mana path gave before the routing.
    const CostShape shape = costShape(ability);
    if (!shape.blocker.isEmpty()) {
        return {QStringLiteral("mana-cost:") + shape.blocker};
    }
    // t8-1042: a Mill<N> cost is paid by CostPayer when the line is activated on the stack.
    if (shape.sacAmountIsX || shape.sacToExile) {
        return {QStringLiteral("mana-cost:") + shape.sacRaw}; // the stack path does not pay Sac<X>
    }
    // T8-110: a loyalty Mana line, or one whose rider chain targets, is judged as that chain.
    return ability.has(QStringLiteral("ValidTgts")) ? QStringList() : stackPathReasons(face, ability);
}
} // namespace

QStringList manaAbilityReasons(const CardFace &face, int abilityIndex)
{
    if (abilityIndex < 0 || abilityIndex >= face.abilities.size()) {
        return {};
    }
    const ScriptAbility &ability = face.abilities[abilityIndex];
    if (ability.kind != QLatin1String("AB") ||
        (ability.api != QLatin1String("Mana") && ability.api != QLatin1String("ManaReflected"))) {
        return {};
    }
    if (usesStackPath(face, ability) || ability.has(QStringLiteral("ValidTgts"))) {
        return stackManaReasons(face, ability);
    }
    const CostShape shape = costShape(ability);
    if (!shape.blocker.isEmpty()) {
        // The cost has a part the mana path does not pay (tap another permanent, discard, exile from a graveyard, ...).
        return {QStringLiteral("mana-cost:") + shape.blocker};
    }
    const QString source = QStringLiteral("A:%1").arg(abilityIndex);
    for (const ManaAbility &mana : manaAbilities(face)) {
        if (mana.source == source) {
            return mana.unsupported;
        }
    }
    return {};
}

namespace
{
/// MANA-SPENT-TRIGGER: whether the `TriggersWhenSpent$` SVar @p svar of @p face is a line the server runs when the
/// mana is spent on a spell: `Mode$ SpellCast` with a `ValidCard$` selector that parses and `ValidActivatingPlayer$
/// You` (or none) - or `Mode$ SpellAbilityCast` with `ValidSA$ Spell,Activated` - and an `Execute$` body that is a
/// single Draw, GainLife or Scry link with a literal amount (or a copy of the spell or ability).
bool spentTriggerRunnable(const CardFace &face, const QString &svar)
{
    if (svar.isEmpty() || !face.svars.contains(svar)) {
        return false;
    }
    const ScriptAbility line = ScriptAbility::parse(face.svars.value(svar));
    // `Mode$ SpellAbilityCast | ValidSA$ Spell,Activated` (Sunken Palace): the mana was spent on a spell or on an
    // activated ability's cost (never a mana ability, CR 605.3b). Only that exact pair is read; any narrower
    // ValidSA$ would need the ability's facts judged, which the server does not do for this mana.
    const bool abilityCast = line.api == QLatin1String("SpellAbilityCast");
    if (!line.isValid() || line.kind != QLatin1String("Mode") ||
        (line.api != QLatin1String("SpellCast") && !abilityCast)) {
        return false;
    }
    static const QSet<QString> known = {"ValidCard", "ValidActivatingPlayer", "Execute", "TriggerDescription"};
    for (const auto &pair : line.params) {
        if (!known.contains(pair.first) && !(abilityCast && pair.first == QLatin1String("ValidSA"))) {
            return false;
        }
    }
    if (abilityCast) {
        QStringList kinds = line.param(QStringLiteral("ValidSA")).split(QLatin1Char(','));
        for (QString &kind : kinds) {
            kind = kind.trimmed();
        }
        kinds.sort();
        if (kinds != QStringList{QStringLiteral("Activated"), QStringLiteral("Spell")} ||
            line.has(QStringLiteral("ValidCard"))) {
            return false;
        }
    }
    // An absent ValidActivatingPlayer is accepted as "You": offers only come from a host on the caster's own
    // TABLE (server_trigger_offers.cpp), so an opponent's cast can never reach this line.
    const QString player = line.param(QStringLiteral("ValidActivatingPlayer")).trimmed();
    if (!player.isEmpty() && player != QLatin1String("You")) {
        return false;
    }
    const QString valid = line.param(QStringLiteral("ValidCard")).trimmed();
    if (!valid.isEmpty() && !ValidSelector::parse(valid).isSupported()) {
        return false;
    }
    const QString execute = line.param(QStringLiteral("Execute")).trimmed();
    if (!face.svars.contains(execute)) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(execute));
    if (!body.isValid() || body.has(QStringLiteral("SubAbility")) || body.has(QStringLiteral("ValidTgts")) ||
        body.has(QStringLiteral("Optional"))) {
        return false;
    }
    // `DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True` (Pyromancer's Goggles, Primal
    // Wellspring): copies the spell the mana was spent on; the copy handler reads the spell from the offer's event.
    if (body.api == QLatin1String("CopySpellAbility")) {
        static const QSet<QString> copyKeys = {"Defined", "MayChooseTarget", "SpellDescription"};
        for (const auto &pair : body.params) {
            if (!copyKeys.contains(pair.first)) {
                return false;
            }
        }
        const QString mayChoose = body.param(QStringLiteral("MayChooseTarget")).trimmed();
        return body.param(QStringLiteral("Defined")).trimmed() == QLatin1String("TriggeredSpellAbility") &&
               (mayChoose.isEmpty() || mayChoose == QLatin1String("True"));
    }
    // `DB$ Animate | Defined$ TriggeredCard | Duration$ Permanent | Power$ P | Toughness$ T` (Andrios): the spell the
    // mana was spent on becomes a permanent with that base P/T; the animate handler keeps the buff on the stack spell.
    if (body.api == QLatin1String("Animate")) {
        static const QSet<QString> animateKeys = {"Defined", "Duration", "Power", "Toughness", "SpellDescription"};
        for (const auto &pair : body.params) {
            if (!animateKeys.contains(pair.first)) {
                return false;
            }
        }
        bool powerOk = false;
        bool toughnessOk = false;
        body.param(QStringLiteral("Power")).trimmed().toInt(&powerOk);
        body.param(QStringLiteral("Toughness")).trimmed().toInt(&toughnessOk);
        return body.param(QStringLiteral("Defined")).trimmed() == QLatin1String("TriggeredCard") &&
               body.param(QStringLiteral("Duration")).trimmed() == QLatin1String("Permanent") && powerOk && toughnessOk;
    }
    // `DB$ Token | TokenScript$ <script> | TokenOwner$ You` (The Unluckiest Planeswalker): a token for the caster.
    if (body.api == QLatin1String("Token")) {
        static const QSet<QString> tokenKeys = {"TokenScript", "TokenOwner", "TokenAmount", "SpellDescription"};
        for (const auto &pair : body.params) {
            if (!tokenKeys.contains(pair.first)) {
                return false;
            }
        }
        const QString owner = body.param(QStringLiteral("TokenOwner")).trimmed();
        bool amountOk = true;
        if (body.has(QStringLiteral("TokenAmount"))) {
            body.param(QStringLiteral("TokenAmount")).trimmed().toInt(&amountOk);
        }
        return !body.param(QStringLiteral("TokenScript")).trimmed().isEmpty() &&
               (owner.isEmpty() || owner == QLatin1String("You")) && amountOk;
    }
    static const QHash<QString, QString> amountKey = {
        {"Draw", "NumCards"}, {"GainLife", "LifeAmount"}, {"Scry", "ScryNum"}};
    if (!amountKey.contains(body.api)) {
        return false;
    }
    const QString amountParam = amountKey.value(body.api);
    for (const auto &pair : body.params) {
        if (pair.first != amountParam &&
            (pair.first != QLatin1String("Defined") || pair.second.trimmed() != QLatin1String("You")) &&
            pair.first != QLatin1String("SpellDescription")) {
            return false;
        }
    }
    bool ok = true;
    if (body.has(amountParam)) {
        const QString amount = body.param(amountParam).trimmed();
        amount.toInt(&ok);
        if (!ok && body.api == QLatin1String("Scry")) {
            // A Scry may count the commander's casts (Study Hall's `X`): an SVar that reads
            // `TriggeredCard$CommanderCastFromCommandZone`, nothing computed from any other count.
            ok = face.svars.contains(amount) &&
                 face.svars.value(amount).trimmed() == QLatin1String("TriggeredCard$CommanderCastFromCommandZone") &&
                 CountExpr::parseAmount(amount, face.svars).isSupported();
        }
    }
    return ok;
}

/// One `AB$ Mana` / `ManaReflected` line as a ManaAbility; false when its cost has a part the mana path does not read.
/// @p face supplies the SVars the line names (the grantor's, for a granted line).
bool parseManaLine(const CardFace &face, const ScriptAbility &ability, const QString &source, ManaAbility &mana)
{
    // MANA-TARGET: a mana ability that targets is not a mana ability (CR 605.1a): it uses the stack, where the
    // target is chosen and the activation cost is paid like any activated ability's. Reading it here would run it
    // at tap speed with no target. The Mana effect's stack path resolves it (mana_handler.cpp).
    if (!isManaAbility(face, ability)) {
        return false;
    }
    // MANA-ACTIVATION-GATES: the mana path does not read `Activator$` (who may tap), so a line carrying it stays
    // manual rather than run with the limit ignored. `ActivationZone$` is read only when the cost exiles the card
    // itself from that zone (below). PlayerTurn$ and Activation$ are not listed: both are read into
    // mana.condition below, which the server checks on activation. SorcerySpeed$ and ActivationPhases$ are not
    // listed either: they are read below (MANA-ACTIVATION-GATES) and the server enforces them at the tap.
    // InstantSpeed$ only widens timing, and the server has no priority model to enforce it against.
    // TriggersWhenSpent$: the "when this mana is spent" trigger (CR 106.6) is run only for a SpellCast line that
    // spentTriggerRunnable() accepts (read below); any other would add the mana without it, so it is refused as
    // `param:Mana.TriggersWhenSpent`.
    QStringList vetoed = {QStringLiteral("Activator")};
    if (ability.has(QStringLiteral("TriggersWhenSpent"))) {
        const QString svar = ability.param(QStringLiteral("TriggersWhenSpent")).trimmed();
        if (spentTriggerRunnable(face, svar)) {
            mana.spentTriggerSvar = svar;
        } else {
            vetoed << QStringLiteral("TriggersWhenSpent");
        }
    }
    const CostShape shape = costShape(ability);
    if (!shape.blocker.isEmpty()) {
        return false; // only the cost parts costShape() reads make a mana ability the server runs
    }
    if ((shape.loyaltyGain || shape.mill || shape.energy) && !source.startsWith(QLatin1String("A:"))) {
        return false; // the server reads these from the printed line's cost; a granted line has none to read
    }
    mana.source = source;
    mana.lifeCost = shape.life;
    mana.taps = shape.tap;
    mana.untaps = shape.untap;
    mana.sacrificesSelf = shape.sacSelf;
    mana.selfDestination = shape.selfDestination;
    mana.exerts = shape.exert;
    if (!ability.has(QStringLiteral("AddsKeywords")) &&
        (ability.has(QStringLiteral("AddsKeywordsValid")) || ability.has(QStringLiteral("AddsKeywordsUntil")))) {
        mana.unsupported << QStringLiteral("param:Mana.AddsKeywords");
    }
    if (ability.has(QStringLiteral("AddsKeywords"))) {
        // MANA-ADDKEYWORDS: the keyword rider on the spell the mana pays for travels with the mana (ProvenanceLot).
        const QString until = ability.param(QStringLiteral("AddsKeywordsUntil")).trimmed();
        if (!until.isEmpty() && until != QLatin1String("UntilEOT")) {
            mana.unsupported << QStringLiteral("param:Mana.AddsKeywordsUntil");
        } else {
            mana.addsKeywordsPermanent = until.isEmpty();
            for (const QString &word :
                 ability.param(QStringLiteral("AddsKeywords")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                if (!word.trimmed().isEmpty()) {
                    mana.addsKeywords.append(word.trimmed());
                }
            }
            if (mana.addsKeywords.isEmpty()) {
                mana.unsupported << QStringLiteral("param:Mana.AddsKeywords");
            }
            const QString valid = ability.param(QStringLiteral("AddsKeywordsValid")).trimmed();
            if (!valid.isEmpty()) {
                // Judged against a spell on the stack, so the `Spell` base is read.
                const ValidSelector selector = ValidSelector::parse(valid, false, false, false, false, true);
                for (const QString &part : selector.unsupported) {
                    mana.unsupported << QStringLiteral("valid:") + part;
                }
                mana.addsKeywordsValidText = valid;
            }
        }
    }
    if (!shape.sacValid.isEmpty()) {
        mana.sacValid = shape.sacValid;
        mana.sacSelector = ValidSelector::parse(shape.sacValid);
        mana.sacDescription = shape.sacDescription;
        mana.sacAmountIsX = shape.sacAmountIsX;
        mana.sacToExile = shape.sacToExile;
        mana.sacRaw = shape.sacRaw;
        if (shape.sacAmountIsX && ability.api != QLatin1String("Mana")) {
            mana.unsupported << QStringLiteral("mana-cost:") + shape.sacRaw;
        }
    }
    if (!shape.tapValid.isEmpty()) {
        mana.tapValid = shape.tapValid;
        mana.tapSelector = ValidSelector::parse(shape.tapValid);
        mana.tapAmount = shape.tapAmount;
        mana.tapAmountIsX = shape.tapAmountIsX;
        mana.tapUntaps = shape.tapUntaps;
        mana.tapDescription = shape.tapDescription;
        mana.tapRaw = shape.tapRaw;
    }
    if (!shape.pickKind.isEmpty()) {
        mana.cardPick.kind = shape.pickKind;
        mana.cardPick.valid = shape.pickValid;
        mana.cardPick.amount = shape.pickAmount;
        mana.cardPick.totalManaValue = shape.pickTotalManaValue;
        mana.cardPick.wholeHand = shape.pickValid == QLatin1String("Hand") && shape.pickAmount == 0;
        if (!mana.cardPick.wholeHand) {
            mana.cardPick.selector = ValidSelector::parse(shape.pickValid);
        }
        mana.cardPick.description = shape.pickDescription;
    }
    mana.xCounter = shape.xCounter;
    mana.counterCostType = shape.counterType;
    mana.counterCostAmount = shape.counterAmount;
    mana.hasManaCost = shape.hasMana;
    mana.manaCost = shape.mana;
    mana.restricted = ability.has(QStringLiteral("RestrictValid"));
    if (mana.restricted) {
        mana.restriction = ManaRestriction::parse(ability.param(QStringLiteral("RestrictValid")).trimmed());
    }
    for (const QString &key : vetoed) {
        if (ability.has(key)) {
            mana.unsupported << QStringLiteral("param:%1.%2").arg(ability.api, key);
        }
    }
    // The zone and the self-exile cost must agree: either one alone would run from the wrong place.
    if (ability.param(QStringLiteral("ActivationZone")).trimmed() == shape.selfExileFrom) {
        mana.activationZone = shape.selfExileFrom;
    } else {
        mana.unsupported << QStringLiteral("param:%1.ActivationZone").arg(ability.api);
    }
    // MANA-ACTIVATION-GATES: the timing limits the mana path reads; the server enforces them at the tap
    // (server_mana.cpp). A `SorcerySpeed$` other than True/False and an unreadable `ActivationPhases$` stay manual.
    if (ability.has(QStringLiteral("SorcerySpeed"))) {
        const QString speed = ability.param(QStringLiteral("SorcerySpeed")).trimmed();
        if (speed.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
            mana.sorcerySpeed = true;
        } else if (speed.compare(QLatin1String("False"), Qt::CaseInsensitive) != 0) {
            mana.unsupported << QStringLiteral("param:%1.SorcerySpeed").arg(ability.api);
        }
    }
    mana.activationPhases = activationPhaseNumbers(ability.param(QStringLiteral("ActivationPhases")));
    if (ability.has(QStringLiteral("ActivationPhases")) && mana.activationPhases.isEmpty()) {
        mana.unsupported << QStringLiteral("param:%1.ActivationPhases").arg(ability.api);
    }
    if (ability.param(QStringLiteral("Activation")).trimmed() == QLatin1String("Blessing")) {
        // ACTIVATION-WORD: Blessing is not a condition StaticCondition reads (the stack path's
        // ActivationRestriction judges it), so the mana path would run the line ungated.
        mana.unsupported << attributedParamReason(ability.api, QStringLiteral("param:Activation"));
    }
    if (ability.has(QStringLiteral("UnlessCost"))) {
        // A sacrifice-or-nothing rider ("you may pay ... if you do, add ...") is a payment the mana path does not run.
        mana.unsupported << attributedParamReason(ability.api, QStringLiteral("param:UnlessCost"));
    }
    if (ability.has(QStringLiteral("ActivationLimit"))) {
        // MANA-ACTIVATION-LIMIT: an integer count of activations a turn; anything else stays manual.
        bool ok = false;
        const int limit = ability.param(QStringLiteral("ActivationLimit")).trimmed().toInt(&ok);
        if (ok && limit >= 1) {
            mana.activationLimit = limit;
        } else {
            mana.unsupported << attributedParamReason(ability.api, QStringLiteral("param:ActivationLimit"));
        }
        // MANA-ACTIVATION-GATES: `PlayerTurn$` is no longer a refusal with a limit — it is read into
        // mana.condition below (Vivi Ornitier's form), which the server checks at the tap beside the limit.
    }
    if (ability.has(QStringLiteral("Exhaust"))) {
        mana.exhaust =
            ability.param(QStringLiteral("Exhaust")).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
        if (!mana.exhaust) {
            mana.unsupported << attributedParamReason(ability.api, QStringLiteral("param:Exhaust"));
        }
    }
    if (ability.api == QLatin1String("Mana") && ability.has(QStringLiteral("SubAbility"))) {
        if (parseExclusiveHalves(ability, face.svars, mana)) {
            mana.unsupported.removeDuplicates();
            return true;
        }
        if (parseBatterySubAbility(ability, face.svars, shape.xCounter)) {
            mana.xAddsBase = true;
        } else if (shape.tap && !shape.sacSelf && isDontUntapEffect(ability, face.svars)) {
            mana.doesntUntap = true;
        } else if (shape.tap && !shape.sacSelf && isReturnAtUntapPump(ability, face.svars)) {
            mana.returnsAtUntap = true;
        } else if (isSacrificeWhenEmpty(ability, face.svars, shape.counterType)) {
            mana.sacrificesWhenEmpty = true;
        } else if (!parseSelfDamageSubAbility(ability, face.svars, mana.selfDamage)) {
            const QString name = ability.param(QStringLiteral("SubAbility")).trimmed();
            if (riderRunnable(face, name, shape.sacSelf)) {
                mana.riderSvar = name;
                mana.riderAsks = riderChainHas(face, name, QStringLiteral("DB$ Scry"));
                mana.riderCountsActivations = riderChainHas(face, name, QStringLiteral("ConditionActivationLimit$"));
            } else {
                mana.unsupported << attributedParamReason(ability.api, QStringLiteral("param:SubAbility"));
            }
        }
    }
    mana.condition = StaticCondition::parseParams(ability);
    if (!mana.condition.isSupported()) {
        mana.unsupported += mana.condition.reasons;
    } else if (mana.condition.conditional) {
        mana.unsupported += mana.condition.unmeasurable(face.svars);
    }
    if (ability.api == QLatin1String("ManaReflected")) {
        parseReflected(ability, mana);
        // MANA-REFLECT-PICK: the reflection reads the card the cost picks, so the cost must have that pick.
        if (mana.reflectSacrificed && shape.sacValid.isEmpty()) {
            mana.unsupported << QStringLiteral("reflect-valid:Defined.Sacrificed");
        }
        if (mana.reflectUntapped && (shape.tapValid.isEmpty() || !shape.tapUntaps)) {
            mana.unsupported << QStringLiteral("reflect-valid:Defined.Untapped");
        }
    } else {
        parseProduced(ability, face.svars, mana);
    }
    mana.unsupported.removeDuplicates();
    return true;
}
} // namespace

QStringList checkGrantedChain(const CardFace &grantor, const ScriptAbility &line, bool remembers)
{
    if (!usesStackPath(grantor, line)) {
        return checkAbilityChain(grantor, line, remembers);
    }
    if (line.api == QLatin1String("ManaReflected")) {
        return {QStringLiteral("grant:ManaReflected.stack")}; // the stack path resolves `Mana` only
    }
    QStringList reasons = stackManaReasons(grantor, line);
    if (reasons.isEmpty() && line.has(QStringLiteral("ValidTgts"))) {
        // A granted line is offered only when its resolve can run it, so its own target is judged here too.
        reasons = stackPathReasons(grantor, line);
    }
    return reasons;
}

ManaAbility parseGrantedMana(const CardFace &grantor, const ScriptAbility &line, const QString &key)
{
    ManaAbility mana;
    if (line.kind != QLatin1String("AB") ||
        (line.api != QLatin1String("Mana") && line.api != QLatin1String("ManaReflected"))) {
        mana.unsupported << QStringLiteral("grant:Mana.api");
        return mana;
    }
    if (!parseManaLine(grantor, line, key, mana)) {
        mana.source = key;
        mana.unsupported << QStringLiteral("grant:Mana.cost");
        return mana;
    }
    // A rider's chain is on the grantor's face, so the server resolves it there. A `SubAbility$` that is no runnable
    // rider stays refused, and so does one that reads the granting card (`OriginalHost`), which a rider isn't given,
    // or that leaves an `Effect` behind, whose statics would be looked up on the receiver's face.
    if (!mana.riderSvar.isEmpty() && !riderChainHas(grantor, mana.riderSvar, QStringLiteral("OriginalHost")) &&
        !riderChainHas(grantor, mana.riderSvar, QStringLiteral("DB$ Effect"))) {
        mana.riderFace = grantor.name;
    } else if (line.has(QStringLiteral("SubAbility"))) {
        mana.unsupported << QStringLiteral("grant:Mana.rider");
    }
    // A granted mana line is one tap with no targeting step: a line that targets cannot be answered.
    if (line.has(QStringLiteral("ValidTgts")) ||
        line.param(QStringLiteral("Defined")).trimmed().contains(QLatin1String("Targeted"))) {
        mana.unsupported << QStringLiteral("grant:Mana.target");
    }
    if (mana.condition.conditional) {
        mana.unsupported << QStringLiteral("grant:Mana.condition");
    }
    if (mana.activationLimit > 0) { // the count would belong to the grantor's line index, not to the receiver
        mana.unsupported << QStringLiteral("grant:Mana.limit");
    }
    if (mana.riderCountsActivations) { // likewise: the count is the grantor's line index's
        mana.unsupported << QStringLiteral("grant:Mana.limit");
    }
    if (mana.chosenColor) { // the chosen colour is the permanent's own, not the grantor's
        mana.unsupported << QStringLiteral("grant:Mana.chosen");
    }
    mana.unsupported.removeDuplicates();
    return mana;
}

QList<ManaAbility>
manaAbilities(const CardFace &face, const QStringList &extraTypes, const QList<GrantedManaLine> &granted)
{
    QList<ManaAbility> result = manaAbilities(face, extraTypes);
    for (const GrantedManaLine &line : granted) {
        if (line.grantor) {
            result.append(parseGrantedMana(*line.grantor, line.line, line.key));
        }
    }
    return result;
}

QList<ManaAbility> manaAbilities(const CardFace &face, const QStringList &extraTypes)
{
    QList<ManaAbility> result;
    for (int i = 0; i < face.abilities.size(); ++i) {
        const ScriptAbility &ability = face.abilities[i];
        if (ability.kind != QLatin1String("AB") ||
            (ability.api != QLatin1String("Mana") && ability.api != QLatin1String("ManaReflected"))) {
            continue;
        }
        ManaAbility mana;
        if (parseManaLine(face, ability, QStringLiteral("A:%1").arg(i), mana)) {
            result.append(mana);
        }
    }

    static const QList<QPair<QString, QChar>> basics = {{QStringLiteral("Plains"), QLatin1Char('W')},
                                                        {QStringLiteral("Island"), QLatin1Char('U')},
                                                        {QStringLiteral("Swamp"), QLatin1Char('B')},
                                                        {QStringLiteral("Mountain"), QLatin1Char('R')},
                                                        {QStringLiteral("Forest"), QLatin1Char('G')}};
    QStringList types = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    types += extraTypes;
    if (types.contains(QLatin1String("Land"))) {
        for (const auto &[name, letter] : basics) {
            if (types.contains(name)) {
                ManaAbility mana;
                mana.source = QStringLiteral("basic:%1").arg(name);
                mana.fixed = QString(letter);
                result.append(mana);
            }
        }
    }
    return result;
}

bool TypeGrant::removesLandTypesOf(const ScriptAbility &ability)
{
    // A granted ability (Alpine Moon's "{T}: Add one mana of any color") is applied by its own reader after the type
    // change, so it no longer keeps the land-type removal manual. Additive P/T still does: that combination is not
    // applied end-to-end.
    return ability.has(QStringLiteral("RemoveLandTypes")) &&
           ability.param(QStringLiteral("RemoveLandTypes")).trimmed() == QLatin1String("True") &&
           !ability.has(QStringLiteral("AddPower")) && !ability.has(QStringLiteral("AddToughness"));
}

bool TypeRemoval::isKey(const QString &key)
{
    static const QSet<QString> keys = {"RemoveType", "RemoveCardTypes", "RemoveCreatureTypes", "RemoveArtifactTypes"};
    return keys.contains(key);
}

bool TypeRemoval::isOn(const ScriptAbility &ability)
{
    for (const auto &param : ability.params) {
        if (isKey(param.first)) {
            return true;
        }
    }
    return false;
}

bool TypeGrant::isOn(const ScriptAbility &ability)
{
    return ability.has(QStringLiteral("AddType")) || ability.has(QStringLiteral("AddAllCreatureTypes")) ||
           TypeRemoval::isOn(ability) || ability.has(QStringLiteral("RemoveLandTypes"));
}

void TypeRemoval::apply(QStringList &types, const QStringList &add, const QStringList &planeswalkerTypes) const
{
    static const QSet<QString> supertypes = {"Legendary", "Snow", "Basic", "World"};
    const auto ownerOf = [&planeswalkerTypes](const QString &subtype) {
        return planeswalkerTypes.contains(subtype) ? QStringLiteral("Planeswalker") : subtypeOwner(subtype);
    };
    QStringList kept;
    QStringList removed;
    for (const QString &type : types) {
        if (isCardTypeWord(type)) {
            const bool drop = words.contains(type) || (cardTypes && !supertypes.contains(type));
            (drop ? removed : kept).append(type);
            continue;
        }
        const QString owner = ownerOf(type);
        if (!(creatureTypes && owner == QLatin1String("Creature")) &&
            !(artifactTypes && owner == QLatin1String("Artifact"))) {
            kept.append(type);
        }
    }
    for (const QString &type : add) {
        if (!kept.contains(type)) {
            kept.append(type);
        }
    }
    // CR 205.1a: the subtypes of a card type that was removed go too, unless another card type it has shares them
    // (creature types are also Kindred's).
    const auto lost = [&kept, &removed](const QString &owner) {
        if (owner != QLatin1String("Creature")) {
            return removed.contains(owner) && !kept.contains(owner);
        }
        bool had = false;
        for (const char *word : {"Creature", "Kindred", "Tribal"}) {
            if (kept.contains(QLatin1String(word))) {
                return false;
            }
            had = had || removed.contains(QLatin1String(word));
        }
        return had;
    };
    types.clear();
    for (const QString &type : kept) {
        if (isCardTypeWord(type) || add.contains(type) || !lost(ownerOf(type))) {
            types.append(type);
        }
    }
}

namespace
{
/// True when no term of the selector reads a type, so a type change on the same line can't alter what it affects.
bool selectorTestsNoType(const QString &selector, bool keepsCreature = false)
{
    // A line that never takes the Creature card type away leaves a bare `Creature` test true in every layer.
    const QSet<QString> bases =
        keepsCreature ? QSet<QString>{"Card", "Permanent", "Creature"} : QSet<QString>{"Card", "Permanent"};
    // IsRemembered reads the effect's remembered set, never a type: a type change on the same line can't change
    // which cards it names.
    static const QSet<QString> props = {"Self", "Other", "Enchanted", "EnchantedBy", "EquippedBy", "YouCtrl", "OppCtrl",
                                        "tapped", "untapped", "attacking", "token", "YouDontOwn", "YouOwn",
                                        "IsRemembered", "impended",
                                        // Supertypes and the controller/owner references are not card types: a
                                        // layer-4 change leaves them as they were.
                                        "nonLegendary", "EnchantedPlayerCtrl", "EnchantedOwnerCtrl"};
    for (const QString &term : selector.split(QLatin1Char(','))) {
        const QString base = term.section(QLatin1Char('.'), 0, 0).trimmed();
        // The attached-to words name the card an Aura/Equipment is on; a type change of that card does not change
        // whether it is enchanted or equipped.
        const bool attachedTo = base == QLatin1String("Enchanted") || base == QLatin1String("Equipped");
        if (!attachedTo && !bases.contains(base)) {
            return false;
        }
        for (const QString &prop : term.section(QLatin1Char('.'), 1).split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
            if (!props.contains(prop.trimmed()) && !prop.trimmed().startsWith(QLatin1String("counters_"))) {
                return false;
            }
        }
    }
    return true;
}

/// REMOVE-TYPES: reads the Remove keys of @p ability into @p grant. The line runs as a whole or not at all, so what
/// else it does has to be readable too.
void parseTypeRemoval(const ScriptAbility &ability,
                      const QMap<QString, QString> &svars,
                      const QString &selector,
                      TypeGrant &grant)
{
    if (ability.has(QStringLiteral("RemoveLandTypes"))) {
        // Its own reason: callers that read RemoveLandTypes$ with AddType$ take the `param:` one back.
        grant.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:RemoveLandTypes")));
    }
    ScriptAbility rest = ability; // the line without its removals, for the readers of its other parts
    rest.params.clear();
    for (const auto &param : ability.params) {
        const QString &key = param.first;
        const QString value = param.second.trimmed();
        if (!TypeRemoval::isKey(key)) {
            rest.params.append(param);
        } else if (key == QLatin1String("RemoveType")) {
            for (const QString &raw : value.split(QLatin1Char('&'))) {
                const QString word = raw.trimmed();
                if (isCardTypeWord(word)) {
                    grant.removal.words.append(word);
                } else {
                    grant.unsupported.append(QStringLiteral("type:") + word);
                }
            }
        } else if (value != QLatin1String("True")) {
            grant.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        } else if (key == QLatin1String("RemoveCardTypes")) {
            grant.removal.cardTypes = true;
        } else if (key == QLatin1String("RemoveCreatureTypes")) {
            grant.removal.creatureTypes = true;
        } else {
            grant.removal.artifactTypes = true;
        }
    }
    // CONT-BECOMES: an ability, trigger or SVar grant is another layer read by its own server path, so it does not
    // block the type change. A granted static is kept out: it may itself change types, and the two would have to be
    // applied in one layer order.
    for (const char *key : {"AddStaticAbility"}) {
        if (ability.has(QLatin1String(key))) {
            grant.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:") + QLatin1String(key)));
        }
    }
    // The keyword half lands on a battlefield permanent (its own static line), so a cost-bearing keyword
    // (`Crew:5`) is read here as it is by the keyword walk.
    const KeywordGrant keywords = KeywordGrant::parse(rest, svars, true);
    const PtStatic pt = PtStatic::parse(rest, svars);
    // GRANTED-KW-MANUAL: a keyword whose rules are left to the player (Crew:5) is reported on its own line; it does
    // not refuse the type change, only a keyword the type reader cannot parse does.
    if (keywords.present && !keywords.supported() &&
        std::any_of(keywords.unsupported.cbegin(), keywords.unsupported.cend(),
                    [](const QString &why) { return !why.startsWith(QLatin1String("granted-kw-manual:")); })) {
        grant.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:AddKeyword")));
    }
    if (pt.kind == PtStatic::Unsupported) {
        grant.unsupported.append(QStringLiteral("removal:power-toughness"));
    }
    // CR 613.6: the line keeps affecting the cards it started with in the later layers (keywords, P/T), but those are
    // matched again on the changed types.
    // The Creature type survives unless a removal takes it and the line does not add it back.
    QStringList added;
    for (const QString &raw : ability.param(QStringLiteral("AddType")).split(QLatin1Char('&'))) {
        added.append(raw.trimmed());
    }
    const bool keepsCreature = !(grant.removal.words.contains(QStringLiteral("Creature")) || grant.removal.cardTypes) ||
                               added.contains(QStringLiteral("Creature"));
    if ((keywords.present || pt.kind != PtStatic::None) && !selectorTestsNoType(selector, keepsCreature)) {
        grant.unsupported.append(QStringLiteral("removal:selector-tests-types"));
    }
}
} // namespace

bool TypeGrant::decidedInLayerOrder(const ScriptAbility &ability) const
{
    if (!supported() || condition.conditional || chosenType) {
        return false;
    }
    const bool keepsCreature = !(removal.words.contains(QStringLiteral("Creature")) || removal.cardTypes) ||
                               types.contains(QStringLiteral("Creature"));
    const QString selector = ability.param(QStringLiteral("Affected")).trimmed();
    return selector.isEmpty() || selectorTestsNoType(selector, keepsCreature);
}

bool TypeGrant::decidedByDevotion(const ScriptAbility &ability, const QMap<QString, QString> &svars) const
{
    if (!supported() || chosenType || station > 0 || !condition.hasSVarCheck || condition.hasSecondSVarCheck ||
        condition.hasThirdSVarCheck || condition.hasPresence || condition.secondPresence ||
        !condition.named.isEmpty() || !condition.phases.isEmpty() || !condition.svarCompare.operandSVar.isEmpty()) {
        return false;
    }
    if (!types.isEmpty() || allCreatureTypes || allNonBasicLandTypes || removal.cardTypes || removal.creatureTypes ||
        removal.artifactTypes || removal.words != QStringList{QStringLiteral("Creature")}) {
        return false;
    }
    const bool selfOnly = ability.has(QStringLiteral("AffectedDefined"))
                              ? ability.param(QStringLiteral("AffectedDefined")).trimmed() == QLatin1String("Self") &&
                                    !ability.has(QStringLiteral("Affected"))
                              : ability.param(QStringLiteral("Affected")).trimmed() == QLatin1String("Card.Self");
    static const QRegularExpression devotion(
        QStringLiteral("^Count\\$Devotion(Dual\\.(White|Blue|Black|Red|Green))?\\.(White|Blue|Black|Red|Green)$"));
    const QString count = svars.value(condition.svarName.trimmed(), condition.svarName).trimmed();
    return selfOnly && devotion.match(count).hasMatch();
}

TypeGrant TypeGrant::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars, bool anyZone)
{
    TypeGrant result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !isOn(ability)) {
        return result;
    }
    result.zones = AffectedZones::parse(ability);
    // A static on cards in another zone changes nothing on the battlefield unless the list names it. `anyZone` is
    // the server's cross-zone reader, which matches the card's own zone and keeps the grant for it.
    if (!anyZone && !result.zones.names(QStringLiteral("Battlefield"))) {
        return result;
    }
    if (!result.zones.isSupported()) {
        result.unsupported.append(QStringLiteral("zone:Continuous.AffectedZone.") + result.zones.text());
    }
    result.present = true;
    // All but Station: other readers (KeywordGrant, PtStatic). SetColor$ is ColorStatic's, RemoveAllAbilities$
    // LoseAbilities', AddAllCreatureTypes$ read here.
    static const QSet<QString> allowed = {
        "Secondary", "Affected", "AffectedDefined", "AddType", "AffectedZone", "EffectZone", "AddKeyword", "AddPower",
        "AddToughness", "SetPower", "SetToughness", "Station", "AddAbility", "AddTrigger", "AddSVar", "SetColor",
        "AddAllCreatureTypes", "RemoveAllAbilities",
        // The colour layer reads AddColor$ beside the type change ("is a black Zombie").
        "AddColor",
        // Goad$ is GoadStatic's; it judges the line's gate and affected set, so the type change still applies.
        "Goad",
        // CDA-TYPE: the flag is a marker (AffectedZones reads a CDA as every zone); the type grant is the same.
        "CharacteristicDefining",
        // CDA-EXCLUDE-ZONE: AffectedZones reads it into the zones the type grant works in.
        "ExcludeZone"};
    for (const auto &param : ability.params) {
        // STATION-ADDSTATIC: a Station line's AddStaticAbility$ is AbilityGrant's to judge.
        const bool stationGrant =
            param.first == QLatin1String("AddStaticAbility") && ability.has(QStringLiteral("Station"));
        if (!isIgnoredParam(param.first) && !allowed.contains(param.first) &&
            !StaticCondition::isGateKey(param.first, ability) && !stationGrant && !TypeRemoval::isKey(param.first) &&
            !(param.first == QLatin1String("SetName") && NameStatic::parse(ability).supported)) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:") + param.first));
        }
    }
    result.condition = StaticCondition::parseParams(ability);
    if (result.condition.conditional) {
        result.unsupported.append(result.condition.reasons);
        if (result.condition.isSupported()) {
            result.unsupported.append(result.condition.unmeasurable(svars));
        }
    }
    // EffectZone$ Battlefield is the default; Command is where a vanguard, plane or commander static is hosted
    // (recomputePtStatics and the server's type-grant walk read those too). Any other zone is not evaluated.
    if (ability.has(QStringLiteral("EffectZone")) &&
        ability.param(QStringLiteral("EffectZone")).trimmed() != QLatin1String("Battlefield") &&
        ability.param(QStringLiteral("EffectZone")).trimmed() != QLatin1String("Command")) {
        result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:EffectZone")));
    }
    if (ability.has(QStringLiteral("Station"))) {
        bool ok = false;
        result.station = ability.param(QStringLiteral("Station")).trimmed().toInt(&ok);
        if (!ok || result.station < 1) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:Station")));
        }
    }
    const bool hasAffected = ability.has(QStringLiteral("Affected"));
    QString selector;
    if (ability.has(QStringLiteral("AffectedDefined"))) {
        // Self / Enchanted / Equipped / AttachedBy Self, shared with the P/T and keyword readers.
        selector = continuousAffectedSelector(ability, result.unsupported);
    } else if (hasAffected) {
        selector = ability.param(QStringLiteral("Affected")).trimmed();
    } else {
        result.unsupported.append(QStringLiteral("affected:missing"));
    }
    if (!selector.isEmpty()) {
        result.affected = ValidSelector::parse(selector);
        for (const QString &part : result.affected.unsupported) {
            result.unsupported.append(QStringLiteral("valid:") + part);
        }
    }
    if (TypeRemoval::isOn(ability)) {
        parseTypeRemoval(ability, svars, selector, result);
    }
    static const QStringList basics = {QStringLiteral("Plains"), QStringLiteral("Island"), QStringLiteral("Swamp"),
                                       QStringLiteral("Mountain"), QStringLiteral("Forest")};
    if (ability.has(QStringLiteral("AddAllCreatureTypes"))) {
        // CONT-GRANTS-4: every creature type, i.e. changeling: only `True` is a grant the server can run.
        if (ability.param(QStringLiteral("AddAllCreatureTypes")).trimmed() == QLatin1String("True")) {
            result.allCreatureTypes = true;
        } else {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:AddAllCreatureTypes")));
        }
    }
    for (const QString &raw : ability.param(QStringLiteral("AddType")).split(QLatin1Char('&'))) {
        const QString type = raw.trimmed();
        if (type.isEmpty()) {
            continue;
        }
        if (type == QLatin1String("AllBasicLandType")) {
            result.types += basics;
        } else if (type == QLatin1String("AllNonBasicLandType")) {
            result.allNonBasicLandTypes = true; // expanded by the server, which has the library's land types
        } else if (type == QLatin1String("ChosenType")) {
            result.chosenType = true;
        } else if (type.contains(QLatin1Char(' ')) || type.startsWith(QLatin1String("Chosen")) ||
                   type.startsWith(QLatin1String("All"))) {
            result.unsupported.append(QStringLiteral("type:") + type);
        } else {
            result.types.append(type);
        }
    }
    result.unsupported.removeDuplicates();
    return result;
}

std::optional<ManaBonus> manaBonusOf(const CardFace &face, const ScriptAbility &trigger)
{
    const bool manaAdded = trigger.api == QLatin1String("ManaAdded");
    if (trigger.kind != QLatin1String("Mode") || (trigger.api != QLatin1String("TapsForMana") && !manaAdded)) {
        return std::nullopt;
    }
    ScriptAbility effect = ScriptAbility::parse(face.svars.value(trigger.param(QStringLiteral("Execute")).trimmed()));
    // `DB$ RepeatEach | RepeatCards$ X | RepeatSubAbility$ <ManaReflected>`: the reflected mana once per card of X.
    ScriptAbility repeat;
    if (effect.isValid() && effect.api == QLatin1String("RepeatEach") && effect.kind != QLatin1String("Mode")) {
        const ScriptAbility inner =
            ScriptAbility::parse(face.svars.value(effect.param(QStringLiteral("RepeatSubAbility")).trimmed()));
        if (!inner.isValid() || inner.api != QLatin1String("ManaReflected") ||
            inner.has(QStringLiteral("SubAbility")) || !effect.has(QStringLiteral("RepeatCards"))) {
            return std::nullopt;
        }
        repeat = effect;
        effect = inner;
    }
    const bool reflected = effect.api == QLatin1String("ManaReflected");
    if (!effect.isValid() || (effect.api != QLatin1String("Mana") && !reflected) ||
        effect.kind == QLatin1String("Mode")) {
        return std::nullopt; // an effect that is not mana (damage, counters) is not a bonus
    }
    // Only a static ManaAdded line is read as a bonus. A non-static `ValidSA$ SpellAbility.!ManaAbility` one (Caged
    // Sun's second trigger) never fires for a mana ability, so it adds nothing here and must not veto the tap.
    const bool staticLine = trigger.param(QStringLiteral("Static")).trimmed() == QLatin1String("True");
    if (manaAdded && !staticLine &&
        trigger.param(QStringLiteral("ValidSA")).trimmed().contains(QLatin1String("!ManaAbility"))) {
        return std::nullopt;
    }
    ManaBonus bonus;
    bonus.manaAdded = manaAdded;
    if (manaAdded && !staticLine) {
        bonus.unsupported << attributedParamReason(trigger.api, QStringLiteral("not-static"));
    }
    static const QSet<QString> allowed = {"ValidCard", "Activator", "Execute", "TriggerZones", "Static", "Produced"};
    // Mode$ ManaAdded is the same event with Forge's other names: ValidSource$ is the permanent (ValidCard$), Player$
    // who got the mana (Activator$), and ValidSA$ must name a mana ability, which is the only thing the tap path adds
    // mana through. A `SpellAbility.!ManaAbility` twin (a non-mana ability adding mana) has no path here.
    static const QSet<QString> addedAllowed = {"ValidSource", "Player"};
    const QString validText = trigger.param(manaAdded ? QStringLiteral("ValidSource") : QStringLiteral("ValidCard"));
    if (manaAdded && trigger.has(QStringLiteral("ValidCard"))) {
        bonus.unsupported << attributedParamReason(trigger.api, QStringLiteral("param:ValidCard"));
    }
    if (manaAdded && trigger.has(QStringLiteral("Activator"))) {
        bonus.unsupported << attributedParamReason(trigger.api, QStringLiteral("param:Activator"));
    }
    // No ValidSA$ means Forge fires it for non-mana abilities too, which has no path here.
    if (manaAdded && trigger.param(QStringLiteral("ValidSA")).trimmed() != QLatin1String("SpellAbility.ManaAbility")) {
        bonus.unsupported << QStringLiteral("valid-sa:") + trigger.param(QStringLiteral("ValidSA")).trimmed();
    }
    for (const auto &param : trigger.params) {
        if (manaAdded && (addedAllowed.contains(param.first) || param.first == QLatin1String("ValidSA"))) {
            continue;
        }
        if (!isIgnoredParam(param.first) && !allowed.contains(param.first) &&
            !StaticCondition::isGateKey(param.first) && param.first != QLatin1String("CheckDefinedPlayer")) {
            bonus.unsupported << attributedParamReason(trigger.api, QStringLiteral("param:") + param.first);
        }
    }
    const QString triggerProduced = trigger.param(QStringLiteral("Produced")).trimmed();
    if (triggerProduced == QLatin1String("Chosen") || triggerProduced == QLatin1String("ChosenColor")) {
        bonus.producedChosen = true; // only when the tap added the source's chosen colour
    } else if (!triggerProduced.isEmpty()) {
        bool letters = true;
        for (const QChar c : triggerProduced) {
            letters = letters && kSymbols.contains(c);
        }
        if (letters) {
            bonus.producedMatch = triggerProduced;
        } else {
            bonus.unsupported << QStringLiteral("produced:") + triggerProduced;
        }
    }
    const QString activatorKey = manaAdded ? QStringLiteral("Player") : QStringLiteral("Activator");
    const QString activator = trigger.param(activatorKey).trimmed();
    if (trigger.has(activatorKey) && activator != QLatin1String("You")) {
        bonus.unsupported << QStringLiteral("activator:") + activator;
    }
    bonus.activatorYou = activator == QLatin1String("You");
    if (trigger.has(QStringLiteral("TriggerZones"))) {
        const QString zones = trigger.param(QStringLiteral("TriggerZones")).trimmed();
        if (zones == QLatin1String("Command")) {
            bonus.commandZone = true; // a vanguard or plane's trigger, applied only while it sits there
        } else if (zones != QLatin1String("Battlefield")) {
            bonus.unsupported << attributedParamReason(trigger.api, QStringLiteral("param:TriggerZones"));
        }
    }
    // The intervening-if gate (IsPresent$, PresentDefined$, CheckSVar$, ...) is re-read here: the bonus applies
    // only while it holds, and the server judges it on the board at tap time.
    bonus.gate = StaticCondition::parseParams(trigger);
    if (!bonus.gate.isSupported()) {
        bonus.unsupported += bonus.gate.reasons;
    } else if (bonus.gate.conditional) {
        bonus.unsupported += bonus.gate.unmeasurable(face.svars);
    }
    if (trigger.has(QStringLiteral("CheckDefinedPlayer"))) {
        const QString text = trigger.param(QStringLiteral("CheckDefinedPlayer")).trimmed();
        TriggerSpec::DesignationCondition designation = TriggerSpec::DesignationCondition::None;
        if (eventparams::designationCondition(text, designation)) {
            bonus.checkDefinedPlayer = text;
        } else {
            bonus.unsupported << attributedParamReason(trigger.api, QStringLiteral("param:CheckDefinedPlayer"));
        }
    }
    bonus.valid = ValidSelector::parse(validText);
    for (const QString &part : bonus.valid.unsupported) {
        bonus.unsupported << QStringLiteral("valid:") + part;
    }
    if (reflected) {
        // MANA-QW: "add one mana of any type that permanent produced", into the tapping player's pool. `Defined$
        // You` is that player only when the trigger is limited to its controller's taps.
        static const QSet<QString> effectAllowed = {"ColorOrType", "ReflectProperty", "Defined", "SubAbility"};
        for (const auto &param : effect.params) {
            if (!isIgnoredParam(param.first) && !effectAllowed.contains(param.first)) {
                bonus.unsupported << attributedParamReason(effect.api, QStringLiteral("param:") + param.first);
            }
        }
        if (effect.param(QStringLiteral("ReflectProperty")).trimmed() != QLatin1String("Produced")) {
            bonus.unsupported << QStringLiteral("reflect:") + effect.param(QStringLiteral("ReflectProperty")).trimmed();
        }
        const QString kind = effect.param(QStringLiteral("ColorOrType")).trimmed();
        if (kind != QLatin1String("Type") && kind != QLatin1String("Color")) {
            bonus.unsupported << QStringLiteral("reflect-kind:") + kind;
        }
        const QString defined = effect.param(QStringLiteral("Defined"), QStringLiteral("TriggeredActivator")).trimmed();
        // A mana ability is activated by the permanent's controller, so the card's controller is the activator.
        if (defined != QLatin1String("TriggeredActivator") && defined != QLatin1String("TriggeredCardController") &&
            !(defined == QLatin1String("You") && (bonus.activatorYou || everyAlternativeYouCtrl(validText)))) {
            bonus.unsupported << QStringLiteral("defined:") + defined;
        }
        bonus.reflectProduced = true;
        bonus.reflectType = kind == QLatin1String("Type");
        if (effect.has(QStringLiteral("SubAbility"))) {
            // MANA-SUB: the reflected bonus's `SubAbility$` rider chain (Barbflare Gremlin's damage) runs with the
            // mana, judged by the same checks as an activated mana ability's rider.
            const QString name = effect.param(QStringLiteral("SubAbility")).trimmed();
            if (riderRunnable(face, name, false, true) && (bonus.activatorYou || riderTapperScoped(face, name))) {
                bonus.riderSvar = name;
            } else {
                bonus.unsupported << attributedParamReason(effect.api, QStringLiteral("param:SubAbility"));
            }
        }
        if (repeat.isValid()) {
            static const QSet<QString> repeatAllowed = {"RepeatCards", "RepeatSubAbility"};
            for (const auto &param : repeat.params) {
                if (!isIgnoredParam(param.first) && !repeatAllowed.contains(param.first)) {
                    bonus.unsupported << attributedParamReason(repeat.api, QStringLiteral("param:") + param.first);
                }
            }
            QString cards = repeat.param(QStringLiteral("RepeatCards")).trimmed();
            const QString exclusion = QStringLiteral("+!TriggeredCard");
            // Only a single selector's `+!TriggeredCard` property is read; the exclusion is one flag for the whole
            // selector, and the server has no triggered-card scope for any other spelling of the negation.
            if (!cards.contains(QLatin1Char(','))) {
                const int at = cards.indexOf(exclusion);
                if (at > 0) {
                    cards.remove(at, exclusion.size());
                    bonus.repeatExcludesTapped = true;
                }
            }
            if (cards.contains(QLatin1String("!TriggeredCard"))) {
                bonus.unsupported << QStringLiteral("valid:") + cards;
            }
            bonus.repeatEach = true;
            bonus.repeatSelector = ValidSelector::parse(cards);
            for (const QString &part : bonus.repeatSelector.unsupported) {
                bonus.unsupported << QStringLiteral("valid:") + part;
            }
        }
        return bonus;
    }
    ManaAbility parsed;
    parseProduced(effect, face.svars, parsed);
    bonus.unsupported += parsed.unsupported;
    if (parsed.chosenColor && parsed.unsupported.isEmpty()) {
        // `DB$ Mana | Produced$ Chosen` (Utopia Sprawl): one mana of the trigger source's chosen colour.
        bonus.chosenColor = true;
    } else if (parsed.unsupported.isEmpty()) {
        // `Produced$ Any` / `Combo Any`: mana of colours the player picks at tap time (BONUS-PICK).
        const bool anyColors = parsed.choose && parsed.options == kColors && !parsed.chosenColor &&
                               !parsed.commanderIdentity && !parsed.anyDifferent && !parsed.counted &&
                               !parsed.doublePool && parsed.amount >= 1 && parsed.fixed.isEmpty();
        if (anyColors) {
            bonus.anyColor = true;
            bonus.anyColorAmount = parsed.amount;
        } else if (parsed.counted && !parsed.choose && !parsed.fixed.isEmpty()) {
            // `Produced$ G | Amount$ X`: the server repeats the fixed letters X times, counted at tap time.
            bonus.counted = true;
            bonus.count = parsed.count;
        } else if (parsed.choose || parsed.counted || parsed.fixed.isEmpty()) {
            bonus.unsupported << QStringLiteral("produced:%1").arg(effect.param(QStringLiteral("Produced")));
        }
    }
    for (const QString &key : {QStringLiteral("RestrictValid")}) {
        if (effect.has(key)) {
            bonus.unsupported << attributedParamReason(effect.api, QStringLiteral("param:") + key);
        }
    }
    if (effect.has(QStringLiteral("SubAbility"))) {
        // MANA-SUB: the bonus's `SubAbility$` rider chain runs with the mana, judged by the same checks as an
        // activated mana ability's rider, but in the trigger's own scope.
        const QString name = effect.param(QStringLiteral("SubAbility")).trimmed();
        if (riderRunnable(face, name, false, true) && (bonus.activatorYou || riderTapperScoped(face, name))) {
            bonus.riderSvar = name;
        } else {
            bonus.unsupported << attributedParamReason(effect.api, QStringLiteral("param:SubAbility"));
        }
    }
    bonus.fixed = parsed.fixed;
    return bonus;
}

QList<ManaBonus> manaBonuses(const CardFace &face)
{
    QList<ManaBonus> result;
    for (int triggerIndex = 0; triggerIndex < face.triggers.size(); ++triggerIndex) {
        if (std::optional<ManaBonus> bonus = manaBonusOf(face, face.triggers[triggerIndex])) {
            bonus->triggerIndex = triggerIndex;
            result.append(*bonus);
        }
    }
    return result;
}

std::optional<ManaBonus> effectManaBonusOf(const CardFace &face, const ScriptAbility &trigger)
{
    if (trigger.api != QLatin1String("TapsForMana")) {
        return std::nullopt; // the Effect path runs TapsForMana lines only
    }
    std::optional<ManaBonus> bonus = manaBonusOf(face, trigger);
    if (!bonus) {
        return bonus;
    }
    // Only fixed letters or any-colour mana, judged from the tapped permanent alone: the Effect's memory, chosen
    // colour, gates and board counts are not read for a line an Effect holds.
    if (bonus->reflectProduced || bonus->chosenColor || bonus->counted || bonus->producedChosen ||
        bonus->gate.conditional || !bonus->checkDefinedPlayer.isEmpty() || bonus->commandZone) {
        bonus->unsupported << QStringLiteral("effect-hosted:form");
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard"));
    for (const char *word : {"Remembered", "Imprinted", "Chosen", "Self", "EnchantedBy", "EquippedBy", "AttachedBy"}) {
        if (valid.contains(QLatin1String(word))) {
            bonus->unsupported << QStringLiteral("effect-hosted:valid:") + valid;
            break;
        }
    }
    // The mana path gives the mana to the player who tapped, so the script must name that player.
    const ScriptAbility effect =
        ScriptAbility::parse(face.svars.value(trigger.param(QStringLiteral("Execute")).trimmed()));
    static const QSet<QString> effectAllowed = {"Produced", "Amount", "Defined"};
    for (const auto &param : effect.params) {
        if (!isIgnoredParam(param.first) && !effectAllowed.contains(param.first)) {
            bonus->unsupported << attributedParamReason(effect.api, QStringLiteral("param:") + param.first);
        }
    }
    const QString defined = effect.param(QStringLiteral("Defined")).trimmed();
    const bool tapper = defined == QLatin1String("TriggeredActivator") ||
                        defined == QLatin1String("TriggeredCardController") ||
                        (bonus->activatorYou && (defined.isEmpty() || defined == QLatin1String("You")));
    if (!tapper) {
        bonus->unsupported << QStringLiteral("defined:") + (defined.isEmpty() ? QStringLiteral("You") : defined);
    }
    return bonus;
}

QString colorIdentity(const CardScript &script)
{
    static const QRegularExpression symbol(QStringLiteral("\\{([^}]+)\\}"));
    QString letters;
    for (const CardFace &face : script.faces) {
        addLetters(face.manaCost, letters);
        const QString colors = face.colors.toLower();
        const QList<QPair<QString, QChar>> names = {{QStringLiteral("white"), QLatin1Char('W')},
                                                    {QStringLiteral("blue"), QLatin1Char('U')},
                                                    {QStringLiteral("black"), QLatin1Char('B')},
                                                    {QStringLiteral("red"), QLatin1Char('R')},
                                                    {QStringLiteral("green"), QLatin1Char('G')}};
        for (const auto &[name, letter] : names) {
            if (colors.contains(name) && !letters.contains(letter)) {
                letters.append(letter);
            }
        }
        auto it = symbol.globalMatch(face.oracle);
        while (it.hasNext()) {
            addLetters(it.next().captured(1), letters);
        }
    }
    QString ordered;
    for (const QChar c : kColors) {
        if (letters.contains(c)) {
            ordered.append(c);
        }
    }
    return ordered;
}

} // namespace rules
