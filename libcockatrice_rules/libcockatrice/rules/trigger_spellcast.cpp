// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "trigger_spellcast.h"

#include "count_expr.h"
#include "gap_report.h"
#include "script_support.h"
#include "trigger_spec.h"
#include "triggers/event_params.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{

bool isColorWord(const QString &word)
{
    static const QSet<QString> words = {"White", "Blue", "Black", "Red", "Green"};
    return words.contains(word);
}

/// `ManaSpent <op><N>` (a literal) or `ManaSpent <op><SVar>` (`LTX`, `GTX`, ...) and `Kicked`: props of a cast
/// spell the server knows once its cost is paid.
bool isCostProp(const QString &prop)
{
    static const QRegularExpression spent(
        QStringLiteral("^ManaSpent (GE|GT|LE|LT|EQ|NE)(\\d+|[A-Za-z][A-Za-z0-9_]*)$"));
    return prop == QLatin1String("Kicked") || spent.match(prop).hasMatch();
}

/// Parses `ManaSpent <op><rhs>`: @p out gets the operator and, for a literal, the number; @p xVar is the SVar name
/// for a variable compare (`LTX` -> "X"), empty for a literal. False for any other prop.
bool parseCostProp(const QString &prop, ConditionCompare &out, QString &xVar)
{
    xVar.clear();
    static const QRegularExpression spent(
        QStringLiteral("^ManaSpent (GE|GT|LE|LT|EQ|NE)(\\d+|[A-Za-z][A-Za-z0-9_]*)$"));
    const QRegularExpressionMatch match = spent.match(prop);
    if (!match.hasMatch()) {
        return false;
    }
    const QString op = match.captured(1);
    if (op == QLatin1String("GE")) {
        out.op = ConditionCompare::GE;
    } else if (op == QLatin1String("GT")) {
        out.op = ConditionCompare::GT;
    } else if (op == QLatin1String("LE")) {
        out.op = ConditionCompare::LE;
    } else if (op == QLatin1String("LT")) {
        out.op = ConditionCompare::LT;
    } else if (op == QLatin1String("EQ")) {
        out.op = ConditionCompare::EQ;
    } else {
        out.op = ConditionCompare::NE;
    }
    const QString rhs = match.captured(2);
    bool ok = false;
    const int number = rhs.toInt(&ok);
    if (ok) {
        out.value = number;
    } else {
        out.value = 0;
        xVar = rhs;
    }
    out.operandSVar.clear();
    return true;
}

/// The SVar a `ManaSpent <op><SVar>` prop compares with, empty when the prop is absent or a literal compare.
QString costPropVar(const QString &prop)
{
    ConditionCompare compare;
    QString xVar;
    return parseCostProp(prop, compare, xVar) ? xVar : QString();
}

/// CS8 mana provenance: `ManaFromTreasure|Artifact|Creature[_N]` (at least N mana, default 1, from a permanent of that
/// kind), `ManaFromCard.StrictlySelf` (from the watcher's own permanent). `CastSa Spell.<prop>` is the same on a
/// ValidCard$. Returns the fact index (ManaOrigin), -2 for StrictlySelf, -1 when not one.
int provenanceProp(const QString &raw, int &atLeast)
{
    QString prop = raw;
    atLeast = 1;
    if (prop.startsWith(QLatin1String("CastSa Spell."))) {
        prop = prop.mid(13);
    }
    if (prop == QLatin1String("ManaFromCard.StrictlySelf")) {
        return -2;
    }
    static const QRegularExpression form(QStringLiteral("^ManaFrom(Treasure|Artifact|Creature)(?:_(\\d+))?$"));
    const QRegularExpressionMatch m = form.match(prop);
    if (!m.hasMatch()) {
        return -1;
    }
    if (!m.captured(2).isEmpty()) {
        atLeast = m.captured(2).toInt();
    }
    const QString word = m.captured(1);
    return word == QLatin1String("Treasure") ? 0 : word == QLatin1String("Artifact") ? 1 : 2;
}

bool isProvenanceProp(const QString &prop)
{
    int n = 0;
    return provenanceProp(prop, n) != -1 && !prop.endsWith(QLatin1String("_0"));
}

bool isColorProp(const QString &prop)
{
    return isCostProp(prop) || isProvenanceProp(prop) || isColorWord(prop) ||
           (prop.startsWith(QLatin1String("non")) && isColorWord(prop.mid(3))) || prop == QLatin1String("Colorless") ||
           prop == QLatin1String("MultiColor") || prop == QLatin1String("singleTarget");
}

bool parseLiteralCompare(const QString &text, ConditionCompare &out);

/// The spell was cast through this permanent's own play permission: `CastSa Spell.MayPlaySource` on a ValidCard$,
/// `MayPlaySource` once a ValidSA$ `Spell.` base has become a card.
bool isSourceProp(const QString &prop)
{
    return prop == QLatin1String("CastSa Spell.MayPlaySource") || prop == QLatin1String("MayPlaySource");
}

Match colorMatch(const SpellFacts &spell, const QString &prop)
{
    if (prop == QLatin1String("singleTarget")) {
        if (!spell.singleKnown) {
            reportGap(QStringLiteral("trigger:spell-single-target-unknown"), prop);
            return Match::Unknown;
        }
        return spell.takesOneTarget ? Match::Yes : Match::No;
    }
    int atLeast = 1;
    if (const int origin = provenanceProp(prop, atLeast); origin != -1) {
        if (!spell.paidKnown || !spell.spentFrom.known) {
            reportGap(QStringLiteral("trigger:spell-provenance-unknown"), prop);
            return Match::Unknown;
        }
        if (origin == -2) {
            if (!spell.hostKnown) {
                reportGap(QStringLiteral("trigger:spell-provenance-unknown"), prop);
                return Match::Unknown;
            }
            return spell.spentFrom.atLeastFromSource(spell.hostId, spell.hostZoneChanges, 1);
        }
        // Treasure = bit 0, Artifact = 1, Creature = 2 in ManaOrigin.
        return spell.spentFrom.atLeastFrom(origin, atLeast);
    }
    if (isCostProp(prop)) {
        if (!spell.paidKnown) {
            reportGap(QStringLiteral("trigger:spell-cost-unknown"), prop);
            return Match::Unknown;
        }
        if (prop == QLatin1String("Kicked")) {
            return spell.timesKicked > 0 ? Match::Yes : Match::No;
        }
        ConditionCompare compare;
        QString xVar;
        if (!parseCostProp(prop, compare, xVar)) {
            reportGap("trigger:spell-cost-unknown", prop);
            return Match::Unknown;
        }
        if (!xVar.isEmpty()) {
            if (!spell.card.xValue) {
                reportGap("trigger:spell-cost-unknown", prop);
                return Match::Unknown;
            }
            compare.value = *spell.card.xValue;
        }
        return compare.test(spell.manaSpent, compare.value) ? Match::Yes : Match::No;
    }
    if (!spell.colorsKnown) {
        reportGap(QStringLiteral("trigger:spell-colors-unknown"), prop); // GAP-LOG-2
        return Match::Unknown;
    }
    if (prop == QLatin1String("Colorless")) {
        return spell.colors.isEmpty() ? Match::Yes : Match::No;
    }
    if (prop == QLatin1String("MultiColor")) {
        return spell.colors.size() > 1 ? Match::Yes : Match::No;
    }
    if (prop.startsWith(QLatin1String("non"))) {
        return spell.colors.contains(prop.mid(3)) ? Match::No : Match::Yes;
    }
    return spell.colors.contains(prop) ? Match::Yes : Match::No;
}

/// `SnowSpentForCardsColor$ True`: snow mana of one of the spell's colours was spent on it. The ledger knows snow
/// per mana type (a colour), so each of the spell's colours is asked; an unsure one keeps the answer Unknown, which
/// never offers the trigger.
Match snowOfSpellColors(const SpellFacts &spell)
{
    if (!spell.colorsKnown) {
        reportGap(QStringLiteral("trigger:spell-colors-unknown"), QStringLiteral("SnowSpentForCardsColor"));
        return Match::Unknown;
    }
    static const QHash<QString, int> types = {{QStringLiteral("White"), 0},
                                              {QStringLiteral("Blue"), 1},
                                              {QStringLiteral("Black"), 2},
                                              {QStringLiteral("Red"), 3},
                                              {QStringLiteral("Green"), 4}};
    Match result = Match::No;
    for (const QString &color : spell.colors) {
        const auto type = types.constFind(color);
        if (type == types.constEnd()) {
            continue;
        }
        const Match m = spell.spentFrom.atLeastSnowOf(*type, 1);
        if (m == Match::Yes) {
            return Match::Yes;
        }
        if (m == Match::Unknown) {
            result = Match::Unknown;
        }
    }
    return result;
}

bool parseLiteralCompare(const QString &text, ConditionCompare &out)
{
    static const QRegularExpression form(QStringLiteral("^(GE|GT|LE|LT|EQ|NE)(\\d+)$"));
    const QRegularExpressionMatch match = form.match(text.trimmed());
    if (!match.hasMatch()) {
        return false;
    }
    const QString op = match.captured(1);
    if (op == QLatin1String("GE")) {
        out.op = ConditionCompare::GE;
    } else if (op == QLatin1String("GT")) {
        out.op = ConditionCompare::GT;
    } else if (op == QLatin1String("LE")) {
        out.op = ConditionCompare::LE;
    } else if (op == QLatin1String("LT")) {
        out.op = ConditionCompare::LT;
    } else if (op == QLatin1String("EQ")) {
        out.op = ConditionCompare::EQ;
    } else {
        out.op = ConditionCompare::NE;
    }
    bool ok = false;
    out.value = match.captured(2).toInt(&ok);
    out.operandSVar.clear();
    return ok;
}

/// An alternative-cost kind of the cast (`Spell.Warp` on a ValidSA$, `CastSa Spell.Mayhem`, `prowled`, ...). The
/// cast path records no such kind yet (CardFacts::altCostKind is never filled), so the selector would answer Unknown
/// for every cast and the trigger would never be offered: the prop stays unsupported until it is recorded (#2447).
bool readsUnrecordedAltCostKind(const QString &raw)
{
    static const QSet<QString> words = {"Mayhem",  "Warp",    "Prowl",   "Sneak",    "Spectacle",
                                        "Madness", "prowled", "sneaked", "spectacle"};
    QString prop = raw.trimmed();
    if (prop.startsWith(QLatin1Char('!'))) {
        prop = prop.mid(1);
    }
    if (prop.startsWith(QLatin1String("CastSa Spell."))) {
        prop = prop.mid(13);
    }
    return words.contains(prop);
}

} // namespace

Match manaFromPropMatches(const QString &prop,
                          const SpentProvenance &spent,
                          bool hostKnown,
                          int hostId,
                          int hostZoneChanges)
{
    int atLeast = 1;
    const int origin = provenanceProp(prop, atLeast);
    if (origin == -1) {
        reportGap(QStringLiteral("trigger:spell-provenance-unknown"), prop);
        return Match::Unknown;
    }
    if (origin == -2) {
        return hostKnown ? spent.atLeastFromSource(hostId, hostZoneChanges, atLeast) : Match::Unknown;
    }
    // Treasure = bit 0, Artifact = 1, Creature = 2 in ManaOrigin.
    return spent.atLeastFrom(origin, atLeast);
}

SpellFilter SpellFilter::parse(const QString &text, bool allowX)
{
    SpellFilter filter;
    for (const QString &alternative : text.trimmed().split(QLatin1Char(','))) {
        const QString part = alternative.trimmed();
        Alternative alt;
        const int dot = part.indexOf(QLatin1Char('.'));
        QStringList rest;
        if (dot >= 0) {
            for (const QString &prop : part.mid(dot + 1).split(QLatin1Char('+'))) {
                if (readsUnrecordedAltCostKind(prop)) {
                    filter.unsupported.append(prop);
                }
                if (prop.startsWith(QLatin1String("IsTargeting "))) {
                    alt.targeting = true;
                    rest.append(prop);
                } else if (isSourceProp(prop)) {
                    alt.throughSource = true;
                } else {
                    (isColorProp(prop) ? alt.colorProps : rest).append(prop);
                }
            }
        }
        const QString base = dot < 0 ? part : part.left(dot);
        // X and Y stat tests keep their SVar name in the selector (xVar); the caller binds the value.
        alt.selector = ValidSelector::parse(
            rest.isEmpty() ? base : base + QLatin1Char('.') + rest.join(QLatin1Char('+')), allowX, allowX);
        filter.unsupported.append(alt.selector.unsupported);
        filter.alternatives.append(alt);
    }
    return filter;
}

Match SpellFilter::matchAlternative(const Alternative &alt, const SpellFacts &spell)
{
    Match m = alt.selector.matches(spell.card);
    if (alt.throughSource) {
        if (!spell.sourceKnown) {
            reportGap(QStringLiteral("trigger:spell-source-unknown"), QStringLiteral("MayPlaySource"));
            m = m == Match::No ? Match::No : Match::Unknown;
        } else if (!spell.throughSource) {
            m = Match::No;
        }
    }
    for (const QString &prop : alt.colorProps) {
        const Match c = colorMatch(spell, prop);
        if (m == Match::No || c == Match::No) {
            m = Match::No;
        } else if (m == Match::Unknown || c == Match::Unknown) {
            m = Match::Unknown;
        }
    }
    return m;
}

Match SpellFilter::matches(const SpellFacts &spell) const
{
    Match result = Match::No;
    for (const Match m : matchesEach(spell)) {
        if (m == Match::Yes) {
            return Match::Yes;
        }
        if (m == Match::Unknown) {
            result = Match::Unknown;
        }
    }
    return result;
}

QList<Match> SpellFilter::matchesEach(const SpellFacts &spell) const
{
    QList<Match> out;
    for (const Alternative &alt : alternatives) {
        out.append(matchAlternative(alt, spell));
    }
    return out;
}

bool SpellFilter::usesTargeting() const
{
    for (const Alternative &alt : alternatives) {
        if (alt.targeting) {
            return true;
        }
    }
    return false;
}

Match SpellFilter::matchesNonTargeting(const SpellFacts &spell) const
{
    Match result = Match::No;
    for (const Alternative &alt : alternatives) {
        if (alt.targeting) {
            continue;
        }
        const Match m = matchAlternative(alt, spell);
        if (m == Match::Yes) {
            return Match::Yes;
        }
        if (m == Match::Unknown) {
            result = Match::Unknown;
        }
    }
    return result;
}

Match SpellFilter::matchesTargeting(const SpellFacts &spell) const
{
    Match result = Match::No;
    for (const Alternative &alt : alternatives) {
        if (!alt.targeting) {
            continue;
        }
        const Match m = matchAlternative(alt, spell);
        if (m == Match::Yes) {
            return Match::Yes;
        }
        if (m == Match::Unknown) {
            result = Match::Unknown;
        }
    }
    return result;
}

bool SpellFilter::usesSource() const
{
    for (const Alternative &alt : alternatives) {
        if (alt.throughSource) {
            return true;
        }
    }
    return false;
}

bool SpellFilter::usesX() const
{
    for (const Alternative &alt : alternatives) {
        if (alt.selector.usesX()) {
            return true;
        }
        for (const QString &prop : alt.colorProps) {
            if (!costPropVar(prop).isEmpty()) {
                return true;
            }
        }
    }
    return false;
}

QList<ValidSelector> SpellFilter::selectors() const
{
    QList<ValidSelector> out;
    for (const Alternative &alt : alternatives) {
        out.append(alt.selector);
    }
    return out;
}

QString SpellFilter::xVar() const
{
    QString name;
    const auto take = [&name](const QString &var) {
        if (var.isEmpty()) {
            return true;
        }
        if (name.isEmpty()) {
            name = var;
            return true;
        }
        return name == var;
    };
    for (const Alternative &alt : alternatives) {
        if (alt.selector.usesX() && !take(alt.selector.xVar)) {
            return {}; // one value can be bound per spell; two names cannot share it
        }
        for (const QString &prop : alt.colorProps) {
            if (!take(costPropVar(prop))) {
                return {};
            }
        }
    }
    return name;
}

QStringList SpellFilter::unreadableX(const QMap<QString, QString> &svars) const
{
    QStringList out;
    if (usesX() && xVar().isEmpty()) {
        out.append(QStringLiteral("x:multiple"));
        return out;
    }
    for (const Alternative &alt : alternatives) {
        if (alt.selector.usesX() && !CountExpr::parseAmount(alt.selector.xVar, svars).isSupported()) {
            out.append(QStringLiteral("x:") + alt.selector.xVar);
        }
        for (const QString &prop : alt.colorProps) {
            const QString var = costPropVar(prop);
            if (!var.isEmpty() && !CountExpr::parseAmount(var, svars).isSupported()) {
                out.append(QStringLiteral("x:") + var);
            }
        }
    }
    out.removeDuplicates();
    return out;
}

TargetsFilter TargetsFilter::parse(const QString &text)
{
    TargetsFilter filter;
    QStringList cardParts;
    for (QString part : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        part = part.trimmed();
        switch (ValidSelector::parsePlayerWord(part)) {
            case ValidSelector::PlayerWord::You:
                filter.you = true;
                continue;
            case ValidSelector::PlayerWord::Opponent:
                filter.opponent = true;
                continue;
            case ValidSelector::PlayerWord::Player:
                filter.anyPlayer = true;
                continue;
            case ValidSelector::PlayerWord::None:
                break;
        }
        part.replace(QStringLiteral(".inZoneBattlefield+"), QStringLiteral("."));
        part.remove(QStringLiteral("+inZoneBattlefield"));
        part.remove(QStringLiteral(".inZoneBattlefield"));
        cardParts.append(part);
    }
    if (!cardParts.isEmpty()) {
        filter.hasCards = true;
        filter.cards = ValidSelector::parse(cardParts.join(QLatin1Char(',')));
        filter.unsupported = filter.cards.unsupported;
    }
    if (!filter.hasCards && !filter.you && !filter.opponent && !filter.anyPlayer) {
        filter.unsupported.append(QStringLiteral("(empty)"));
    }
    return filter;
}

Match TargetsFilter::matches(const SpellTargetFacts &target) const
{
    if (target.isPlayer) {
        return (anyPlayer || (you && target.playerIsYou) || (opponent && !target.playerIsYou)) ? Match::Yes : Match::No;
    }
    return hasCards ? cards.matches(target.card) : Match::No;
}

bool parseActivatedAbilityTerm(const QString &term, TriggerSpec &spec, int &controller)
{
    static const QStringList kinds = {"Loyalty", "Boast", "PowerUp", "Ninjutsu"};
    static const QStringList alsoKinds = {"Exhaust", "SacrificedToPay", "CountersRemovedToPayGE2"};
    const int dot = term.indexOf(QLatin1Char('.'));
    const QString base = dot < 0 ? term : term.left(dot);
    if (base != QLatin1String("Activated") && base != QLatin1String("SpellAbility")) {
        return false;
    }
    QString kind;
    bool notMana = false;
    int tapCost = 0;
    QStringList also;
    bool valid = true;
    for (const QString &prop : dot < 0 ? QStringList() : term.mid(dot + 1).split(QLatin1Char('+'))) {
        if (kinds.contains(prop) && base == QLatin1String("Activated") && kind.isEmpty()) {
            kind = prop;
        } else if (alsoKinds.contains(prop) && !also.contains(prop)) {
            also.append(prop);
        } else if (prop == QLatin1String("!ManaAbility")) {
            notMana = true;
        } else if (prop == QLatin1String("hasTapCost") || prop == QLatin1String("!hasTapCost")) {
            valid = valid && tapCost == 0;
            tapCost = prop == QLatin1String("hasTapCost") ? 1 : -1;
        } else if (prop == QLatin1String("YouCtrl") || prop == QLatin1String("OppCtrl")) {
            controller = prop == QLatin1String("YouCtrl") ? 1 : -1;
        } else if (isProvenanceProp(prop)) {
            if (!spec.activationManaFrom.contains(prop)) {
                spec.activationManaFrom.append(prop);
            }
        } else {
            valid = false;
        }
    }
    if (valid && !kind.isEmpty()) {
        spec.activationKind = kind;
        spec.activationTapCost = tapCost;
        spec.activationAlsoKinds = also;
    } else if (valid && notMana) {
        spec.activationTapCost = tapCost;
        spec.activationAlsoKinds = also;
    } else if (valid && base == QLatin1String("SpellAbility")) {
        // Bare `SpellAbility[.YouCtrl|.OppCtrl]`: a spell ability is never a mana ability.
        spec.activationTapCost = tapCost;
        spec.activationAlsoKinds = also;
    } else if (valid && base == QLatin1String("Activated")) {
        // Bare `Activated[.YouCtrl|.OppCtrl]`: any activated ability, mana abilities included (as with no ValidSA$).
        spec.activationTapCost = tapCost;
        spec.activationAlsoKinds = also;
        spec.activationIncludesMana = true;
    } else if (valid && tapCost != 0 && also.isEmpty()) {
        // `Activated.hasTapCost`: a mana ability is an activated ability too.
        spec.activationTapCost = tapCost;
        spec.activationIncludesMana = true;
    } else {
        return false;
    }
    return true;
}

void parseSpellCast(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::SpellCast;
    if (trigger.api == QLatin1String("SpellCastOrCopy")) {
        // A copy is made, not cast (CR 707.10), but this mode listens for both: the SpellCopy event carries the
        // copied spell's facts the same way a cast does.
        spec.alsoEvent = TriggerSpec::Event::SpellCopy;
    }
    static const QSet<QString> known = {"ValidCard",
                                        "ValidActivatingPlayer",
                                        "TriggerZones",
                                        "OptionalDecider",
                                        "Execute",
                                        "PlayerTurn",
                                        "OpponentTurn",
                                        "ActivatorThisTurnCast",
                                        "ActivatorThisTurnCastEach",
                                        "TargetsValid",
                                        "IsSingleTarget",
                                        "OrderDuplicates",
                                        "ValidSA",
                                        "ValidSAonCard",
                                        "Phase",
                                        "HasXManaCost",
                                        "NoColoredMana",
                                        "SnowSpentForCardsColor"};
    for (const auto &param : trigger.params) {
        const QString &key = param.first;
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || known.contains(key)) {
            continue;
        }
        spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.") + key);
    }
    // Phase$: only in those steps (Dovin's Acuity: "during your main phase"). The offer loop compares it with the
    // phase the cast happened in.
    if (trigger.has(QStringLiteral("Phase")) &&
        !eventparams::parsePhaseSteps(trigger.param(QStringLiteral("Phase")), false, spec.eventPhases)) {
        spec.eventPhases.clear();
        spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.Phase"));
    }
    // HasXManaCost$ True: the spell's mana cost has {X} (judged from the printed cost at the cast).
    if (trigger.has(QStringLiteral("HasXManaCost"))) {
        if (trigger.param(QStringLiteral("HasXManaCost")).trimmed() == QLatin1String("True")) {
            spec.requiresXCost = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.HasXManaCost"));
        }
    }
    // NoColoredMana$ / SnowSpentForCardsColor$: read from the mana paid, so the trigger waits for the paid event.
    if (trigger.has(QStringLiteral("NoColoredMana"))) {
        if (trigger.param(QStringLiteral("NoColoredMana")).trimmed() == QLatin1String("True")) {
            spec.noColoredMana = true;
            spec.needsCostFacts = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.NoColoredMana"));
        }
    }
    if (trigger.has(QStringLiteral("SnowSpentForCardsColor"))) {
        if (trigger.param(QStringLiteral("SnowSpentForCardsColor")).trimmed() == QLatin1String("True")) {
            spec.snowSpentForCardsColor = true;
            spec.needsCostFacts = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.SnowSpentForCardsColor"));
        }
    }
    // Omitted ValidCard$ matches any spell in Forge (Kraum, Mangara, Monologue Tax, Lotho, ...).
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    // An X test (`Card.cmcEQX`) keeps its SVar name; the offer binds the watcher's value before matching.
    spec.spellFilter = SpellFilter::parse(valid.isEmpty() ? QStringLiteral("Card") : valid, true);
    // The spell is not a permanent: attachment props mean nothing. Cast-from zones (`wasCastFromExile`) are judged
    // from where the server saw the spell cast.
    static const QRegularExpression attachment(QStringLiteral("EquippedBy|EnchantedBy|AttachedBy"));
    if (!spec.spellFilter.isSupported() || (!valid.isEmpty() && attachment.match(valid).hasMatch())) {
        spec.unsupported.append(QStringLiteral("trigger-valid:") + valid);
    }
    // ValidSA$ Spell / Spell.<props>: every cast is a spell, so the bare word filters nothing; the props are judged
    // against the spell as ValidCard$ is. `Instant` / `Sorcery` bases work the same way. Anything else (Activated,
    // SpellAbility, ...) stays manual.
    // `ValidSAonCard$` (CS3) is read the same way: the spell the host card is judged against is the one just cast.
    const QString saKey =
        trigger.has(QStringLiteral("ValidSA")) ? QStringLiteral("ValidSA") : QStringLiteral("ValidSAonCard");
    if (trigger.has(QStringLiteral("ValidSA")) && trigger.has(QStringLiteral("ValidSAonCard"))) {
        spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.ValidSAonCard"));
    }
    if (trigger.has(saKey)) {
        QStringList cardParts;
        bool ok = true;
        for (const QString &raw : trigger.param(saKey).split(QLatin1Char(','))) {
            const QString part = raw.trimmed();
            // A cast is always a spell, so a card type reads as the spell's own type (`Instant.singleTarget`).
            const QString base =
                part.left(part.indexOf(QLatin1Char('.')) < 0 ? part.size() : part.indexOf(QLatin1Char('.')));
            if (part == QLatin1String("Spell")) {
                cardParts.append(QStringLiteral("Card"));
            } else if (part.startsWith(QLatin1String("Spell.")) && part.size() > 6) {
                cardParts.append(QStringLiteral("Card") + part.mid(5));
            } else if (base == QLatin1String("Instant") || base == QLatin1String("Sorcery")) {
                cardParts.append(part);
            } else {
                ok = false;
            }
        }
        if (ok) {
            spec.spellAbilityFilter = SpellFilter::parse(cardParts.join(QLatin1Char(',')));
            spec.hasSpellAbilityFilter = true;
            // `ManaSpent` / `Kicked` / `ManaFrom*` are known once the cost is paid: judged on that event instead.
            static const QRegularExpression costProp(QStringLiteral("[.+](Kicked|ManaSpent |ManaFrom)"));
            spec.needsCostFacts = costProp.match(cardParts.join(QLatin1Char(','))).hasMatch();
            // The paid event carries no target, and a TargetsValid$ trigger waits for one: the two cannot meet. A
            // compare that 0 satisfies is a free cast: Play / cascade / discover raise the paid event with zero spent.
            if (spec.needsCostFacts && trigger.has(QStringLiteral("TargetsValid"))) {
                spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.ValidSA"));
            }
        }
        if (!ok || !spec.spellAbilityFilter.isSupported() || attachment.match(trigger.param(saKey)).hasMatch()) {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.ValidSA"));
        }
    }
    // CS8: `ValidCard$ Card.CastSa Spell.ManaFromArtifact` reads the mana spent too, so it waits for the paid event.
    if (valid.contains(QLatin1String("ManaFrom"))) {
        spec.needsCostFacts = true;
        if (trigger.has(QStringLiteral("TargetsValid"))) {
            spec.unsupported.append(QStringLiteral("trigger-valid:") + valid);
        }
    }
    // TargetsValid$: judged when a target is chosen (an arrow from the spell), not when the spell is put on the stack.
    if (trigger.has(QStringLiteral("TargetsValid"))) {
        spec.targetsValid = TargetsFilter::parse(trigger.param(QStringLiteral("TargetsValid")).trimmed());
        spec.hasTargetsValid = true;
        if (!spec.targetsValid.isSupported() || trigger.has(QStringLiteral("ActivatorThisTurnCast")) ||
            trigger.has(QStringLiteral("ActivatorThisTurnCastEach")) || spec.noColoredMana ||
            spec.snowSpentForCardsColor) {
            // A target event and a paid event are separate: a trigger waiting for both is never offered.
            spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.TargetsValid"));
        }
    }
    if (trigger.has(QStringLiteral("IsSingleTarget"))) {
        // `True`: the spell has one target and can have no other. The target event says so (spellOnlyTarget), so
        // the trigger waits for it like a TargetsValid$ one; anything else stays manual.
        if (trigger.param(QStringLiteral("IsSingleTarget")).trimmed() == QLatin1String("True")) {
            spec.singleTarget = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.IsSingleTarget"));
        }
    }
    // #2307: the X of a spell is known once its cost is paid, and only the spell's own trigger reads it there.
    if (trigger.param(QStringLiteral("CheckSVar")).trimmed() == QLatin1String("CastSA>Count$xPaid")) {
        if (spec.selfOnly && !spec.hasTargetsValid) {
            spec.needsCostFacts = true;
            spec.paidXGate = true;
        } else {
            // The gate reader drops a trigger-param: reason for CheckSVar$ once it parses, so name the count.
            spec.unsupported.append(QStringLiteral("count:CastSA>xPaid"));
        }
    }
    // OrderDuplicates$ True: identical triggers from several copies go on the stack in stack order; nothing to judge.
    if (trigger.has(QStringLiteral("OrderDuplicates")) &&
        trigger.param(QStringLiteral("OrderDuplicates")).trimmed() != QLatin1String("True")) {
        spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.OrderDuplicates"));
    }
    const QString who = trigger.param(QStringLiteral("ValidActivatingPlayer")).trimmed();
    if (who.isEmpty()) {
        spec.activator = TriggerSpec::PlayerFilter::Any;
    } else {
        int active = 0;
        bool notRemembered = false;
        if (!eventparams::playerFilter(who, spec.activator, &active, nullptr, eventparams::PlayerWords::Event,
                                       &notRemembered)) {
            spec.activator = TriggerSpec::PlayerFilter::Any;
            spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.ValidActivatingPlayer"));
        } else {
            // `Player.Active` / `.!Active`: read against the turn player when the offer is made.
            spec.activatorActive = active > 0;
            spec.activatorNotActive = active < 0;
            spec.activatorNotRemembered = notRemembered;
            // The watcher is an Aura: the caster is the player it enchants.
            spec.activatorEnchantedBy = spec.activator == TriggerSpec::PlayerFilter::EnchantedPlayer;
        }
    }
    if (trigger.has(QStringLiteral("ActivatorThisTurnCastEach"))) {
        // Each ValidCard$ alternative is counted on its own (Alania: first instant, first sorcery or first Otter);
        // naming both forms would leave it open which count the compare is for.
        if (!trigger.has(QStringLiteral("ActivatorThisTurnCast")) &&
            parseLiteralCompare(trigger.param(QStringLiteral("ActivatorThisTurnCastEach")), spec.castCountCompare)) {
            spec.hasCastCount = true;
            spec.castCountEach = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.ActivatorThisTurnCastEach"));
        }
    } else if (trigger.has(QStringLiteral("ActivatorThisTurnCast"))) {
        if (parseLiteralCompare(trigger.param(QStringLiteral("ActivatorThisTurnCast")), spec.castCountCompare)) {
            spec.hasCastCount = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.ActivatorThisTurnCast"));
        }
    }
    // Watchers sit on the battlefield, in a graveyard or in the command zone (TriggerSpec::watchZones).
    const QString zones = trigger.param(QStringLiteral("TriggerZones")).trimmed();
    if (!eventparams::watchZonesSupported(zones)) {
        spec.unsupported.append(QStringLiteral("trigger-zone:TriggerZones.") + zones);
    }
    // OptionalDecider$: the shared reader takes the players a cast's event names (the caster, the spell's
    // controller ...); any other word keeps its reason.
    if (!eventparams::readOptionalDecider(trigger, spec)) {
        spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.OptionalDecider"));
    }
    const bool yourTurn = trigger.param(QStringLiteral("PlayerTurn")).trimmed() == QLatin1String("True");
    const bool theirTurn = trigger.param(QStringLiteral("OpponentTurn")).trimmed() == QLatin1String("True");
    if ((trigger.has(QStringLiteral("PlayerTurn")) && !yourTurn) ||
        (trigger.has(QStringLiteral("OpponentTurn")) && !theirTurn) || (yourTurn && theirTurn)) {
        spec.unsupported.append(QStringLiteral("trigger-param:SpellCast.Turn"));
    } else if (yourTurn) {
        spec.turn = TriggerSpec::TurnFilter::YourTurn;
    } else if (theirTurn) {
        spec.turn = TriggerSpec::TurnFilter::OpponentTurn;
    }
    spec.execute = trigger.param(QStringLiteral("Execute")).trimmed();
}

void parseSpellAbilityCast(const ScriptAbility &trigger, TriggerSpec &spec)
{
    static const QSet<QString> known = {"ValidActivatingPlayer", "ValidSA",         "Execute",   "TriggerZones",
                                        "HasXManaCost",          "OptionalDecider", "ValidCard", "TargetsValid",
                                        "IsSingleTarget"};
    ScriptAbility asSpellCast;
    asSpellCast.kind = trigger.kind;
    asSpellCast.api = QStringLiteral("SpellCast");
    for (const auto &param : trigger.params) {
        const QString &key = param.first;
        if (isIgnoredParam(key)) {
            continue;
        }
        if (!known.contains(key)) {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellAbilityCast.") + key);
        } else if (key != QLatin1String("ValidSA") && key != QLatin1String("HasXManaCost")) {
            asSpellCast.params.append(param);
        }
    }
    parseSpellCast(asSpellCast, spec);
    spec.alsoEvent = TriggerSpec::Event::AbilityActivated;
    spec.player = spec.activator; // an activation is judged against the activating player
    // ValidCard$ narrows the ability's source too; the spell half is the SpellCast filter parseSpellCast read.
    const QString validCard = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.validCard = ValidSelector::parse(validCard.isEmpty() ? QStringLiteral("Card") : validCard);
    if (!validCard.isEmpty() && !spec.validCard.isSupported()) {
        spec.unsupported.append(QStringLiteral("trigger-param:SpellAbilityCast.ValidCard"));
    }
    // ValidSA$: each comma alternative is a spell form (`Spell[.<props>]`, `Instant`, `Sorcery`), an activated-ability
    // form (`Activated[.<props>]`, `SpellAbility[.<props>]`) or both (`SpellAbility` is any spell or ability). The
    // spell forms become the SpellCast filter, the ability forms the activation facts; a side nothing named never
    // matches its event.
    const QString validSa = trigger.param(QStringLiteral("ValidSA")).trimmed();
    QStringList spellParts;
    bool anySpell = validSa.isEmpty();
    bool anyAbility = validSa.isEmpty();
    int control = 0;
    for (const QString &raw : validSa.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString part = raw.trimmed();
        const int dot = part.indexOf(QLatin1Char('.'));
        const QString base = dot < 0 ? part : part.left(dot);
        if (base == QLatin1String("Spell") || base == QLatin1String("Instant") || base == QLatin1String("Sorcery")) {
            anySpell = true;
            if (part == QLatin1String("Spell")) {
                spellParts.append(QStringLiteral("Card"));
            } else if (part.startsWith(QLatin1String("Spell.")) && part.size() > 6) {
                spellParts.append(QStringLiteral("Card") + part.mid(5));
            } else {
                spellParts.append(part);
            }
        } else if (base == QLatin1String("SpellAbility") || base == QLatin1String("Activated")) {
            anyAbility = true;
            if (!parseActivatedAbilityTerm(part, spec, control)) {
                spec.unsupported.append(QStringLiteral("trigger-param:SpellAbilityCast.ValidSA"));
            }
            if (base == QLatin1String("SpellAbility")) {
                // The spell half: any spell, plus a prop that reads on a spell too (mana provenance).
                anySpell = true;
                QString spellTerm = QStringLiteral("Spell");
                for (const QString &prop : dot < 0 ? QStringList() : part.mid(dot + 1).split(QLatin1Char('+'))) {
                    if (isProvenanceProp(prop)) {
                        spellTerm += QLatin1Char('.') + prop;
                    }
                }
                spellParts.append(spellTerm == QLatin1String("Spell") ? QStringLiteral("Card")
                                                                      : QStringLiteral("Card") + spellTerm.mid(5));
            }
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellAbilityCast.ValidSA"));
        }
    }
    if (anySpell && !spellParts.isEmpty()) {
        spec.spellAbilityFilter = SpellFilter::parse(spellParts.join(QLatin1Char(',')));
        spec.hasSpellAbilityFilter = true;
        // Mana provenance / cost props are known only once the spell's cost is paid.
        static const QRegularExpression costProp(QStringLiteral("[.+](Kicked|ManaSpent |ManaFrom)"));
        if (costProp.match(spellParts.join(QLatin1Char(','))).hasMatch()) {
            spec.needsCostFacts = true;
        }
        if (!spec.spellAbilityFilter.isSupported()) {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellAbilityCast.ValidSA"));
        }
    }
    spec.saNamesSpell = anySpell;
    spec.saNamesAbility = anyAbility;
    // Only the spell half judges whose turn it is, enchanted players and remembered players; an activation is matched
    // on You / Opponent alone (activationMatches), so a trigger that hears abilities can't take those caster words.
    const bool plainActivator = spec.activator == TriggerSpec::PlayerFilter::Any ||
                                spec.activator == TriggerSpec::PlayerFilter::You ||
                                spec.activator == TriggerSpec::PlayerFilter::Opponent;
    if (anyAbility && (!plainActivator || spec.activatorActive || spec.activatorNotActive ||
                       spec.activatorNotRemembered || spec.activatorEnchantedBy)) {
        spec.unsupported.append(QStringLiteral("trigger-param:SpellAbilityCast.ValidActivatingPlayer"));
    }
    if (control != 0) {
        const TriggerSpec::PlayerFilter controller =
            control > 0 ? TriggerSpec::PlayerFilter::You : TriggerSpec::PlayerFilter::Opponent;
        if (spec.player == TriggerSpec::PlayerFilter::Any || spec.player == controller) {
            spec.player = controller;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellAbilityCast.ValidSA"));
        }
    }
    // HasXManaCost$ True: {X} in the spell's mana cost or the ability's activation cost (both events judge it).
    const QString xCost = trigger.param(QStringLiteral("HasXManaCost")).trimmed();
    if (!xCost.isEmpty()) {
        if (xCost == QLatin1String("True")) {
            spec.requiresXCost = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:SpellAbilityCast.HasXManaCost"));
        }
    }
    spec.unsupported.removeDuplicates();
}

TriggerSpec parseSpellCastTrigger(const CardFace &face, const ScriptAbility &trigger)
{
    TriggerSpec spec = TriggerSpec::parse(trigger);
    if (spec.event != TriggerSpec::Event::SpellCast) {
        return spec;
    }
    if (spec.execute.isEmpty() || !face.svars.contains(spec.execute)) {
        spec.unsupported.append(QStringLiteral("svar-missing:") + spec.execute);
    } else {
        spec.executeAbility = ScriptAbility::parse(face.svars.value(spec.execute));
    }
    return spec;
}

} // namespace rules
