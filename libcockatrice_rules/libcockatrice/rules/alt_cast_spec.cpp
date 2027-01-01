// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "alt_cast_spec.h"

#include "gap_report.h"
#include "player_spec.h"
#include "rules_primitives.h"

#include <algorithm>

namespace rules
{

namespace
{

/// Parses one cost field and records why it can't be used. False when the cost is unusable.
bool takeCost(const QString &text, Cost &out, QStringList &reasons)
{
    out = Cost::parse(text.trimmed());
    bool ok = true;
    if (out.empty) {
        reasons.append(QStringLiteral("cost:empty"));
        ok = false;
    }
    if (!out.mana.valid) {
        reasons.append(QStringLiteral("cost:mana"));
        ok = false;
    }
    for (const QString &token : out.unknownTokens) {
        reasons.append(QStringLiteral("cost:unknown:") + token);
        ok = false;
    }
    return ok;
}

/// 17b: why one `AlternateAdditionalCost` option can't be paid by the server: empty when it can. One pick part (the
/// payer chooses cards for it) and plain life are fine; anything else (Blight, two picks, X) is not.
QStringList extraCostOptionProblems(const Cost &cost)
{
    QStringList problems;
    if (cost.empty) {
        problems.append(QStringLiteral("cost:empty"));
    }
    if (!cost.mana.valid) {
        problems.append(QStringLiteral("cost:mana"));
    }
    for (const ManaShard &shard : cost.mana.shards) {
        if (shard.kind == ManaShard::X) {
            problems.append(QStringLiteral("cost:X")); // no X is announced for an additional cost
        }
    }
    int picks = 0;
    for (const CostPart &part : cost.parts) {
        if (cost.unknownTokens.contains(part.raw)) {
            problems.append(QStringLiteral("cost:unknown"));
            continue;
        }
        if (part.kind == QLatin1String("PayLife") && !part.amountIsX && part.amountText.toInt() > 0) {
            continue; // paid from life like any PayLife
        }
        AltCostPick pick;
        QStringList why;
        if (AltCostPick::fromAbilityCostPart(part, pick, why)) {
            ++picks;
            continue;
        }
        problems.append(QStringLiteral("cost:") + part.kind);
    }
    if (picks > 1) {
        // Only one pick part can be taken out of the cost before it is planned.
        problems.append(QStringLiteral("cost:two-picks"));
    }
    return problems;
}

} // namespace

AltCastSpec AltCastSpec::parse(const QString &keyword)
{
    AltCastSpec spec;
    const QStringList fields = keyword.split(QLatin1Char(':'));
    const QString &name = fields.first();
    int firstCost = 1;
    int maxFields = 2;
    if (name == QLatin1String("Cycling")) {
        spec.kind = Cycling;
    } else if (name == QLatin1String("TypeCycling")) {
        spec.kind = TypeCycling;
        firstCost = 2;
        maxFields = 4;
    } else if (name == QLatin1String("Flashback")) {
        spec.kind = Flashback;
    } else if (name == QLatin1String("Beam me up")) {
        spec.kind = BeamMeUp;
    } else if (name == QLatin1String("Unearth")) {
        spec.kind = Unearth;
    } else if (name == QLatin1String("Escape")) {
        spec.kind = Escape;
    } else if (name == QLatin1String("Kicker")) {
        spec.kind = Kicker;
        maxFields = 3;
    } else if (name == QLatin1String("Multikicker")) {
        spec.kind = Multikicker;
    } else if (name == QLatin1String("RepeatedCost")) {
        spec.kind = RepeatedCost; // PSEUDO-KICKER: not a kick
    } else if (name == QLatin1String("AnnouncedCost")) {
        spec.kind = AnnouncedCost;
    } else if (name == QLatin1String("Squad")) {
        spec.kind =
            Multikicker; // SQUAD (CR 702.157): Multikicker's count; the ETB trigger copies the creature that often
    } else if (name == QLatin1String("Offspring")) {
        spec.kind =
            Kicker; // OFFSPRING (CR 702.175): Kicker's single optional payment; the ETB trigger makes a 1/1 copy
    } else if (name == QLatin1String("Replicate")) {
        spec.kind = Replicate; // REPLICATE: Multikicker's count, kept apart from the kick count
    } else if (name == QLatin1String("Buyback")) {
        spec.kind = Buyback;
    } else if (name == QLatin1String("Morph")) {
        spec.kind = Morph;
    } else if (name == QLatin1String("Megamorph")) {
        spec.kind = Morph; // CR 702.37b: Morph, plus a +1/+1 counter when turned face up
        spec.megamorph = true;
    } else if (name == QLatin1String("Disguise")) {
        spec.kind = Disguise;
    } else if (name == QLatin1String("Madness")) {
        spec.kind = Madness;
    } else if (name == QLatin1String("Foretell")) {
        spec.kind = Foretell; // KW-FORETELL
    } else if (name == QLatin1String("Miracle")) {
        spec.kind = Miracle; // KW-MIRACLE
    } else if (name == QLatin1String("Prowl")) {
        spec.kind = Prowl; // KW-PROWL
    } else if (name == QLatin1String("Surge")) {
        spec.kind = Surge; // KW-SURGE
    } else if (name == QLatin1String("Mayhem")) {
        spec.kind = Mayhem; // KW-MAYHEM
    } else if (name == QLatin1String("Harmonize")) {
        spec.kind = Harmonize; // KW-HARMONIZE
    } else if (name == QLatin1String("Sneak")) {
        spec.kind = Sneak; // KW-SNEAK
    } else if (name == QLatin1String("Retrace")) {
        spec.kind = Retrace; // KW-RETRACE
    } else if (name == QLatin1String("Jump-start")) {
        spec.kind = JumpStart; // KW-JUMPSTART
    } else if (name == QLatin1String("Aftermath")) {
        spec.kind = Aftermath; // KW-AFTERMATH
    } else if (name == QLatin1String("Fuse")) {
        spec.kind = Fuse; // KW-FUSE
    } else if (name == QLatin1String("Plot")) {
        spec.kind = Plot; // KW-PLOT
    } else if (name == QLatin1String("Disturb")) {
        spec.kind = Disturb; // CR 702.146
    } else if (name == QLatin1String("More Than Meets the Eye")) {
        spec.kind = MoreThanMeetsTheEye; // CR 702.162
    } else if (name == QLatin1String("Splice")) {
        spec.kind = Splice; // SPLICE: an additional cost of the spell it is spliced onto
    } else {
        return spec;
    }

    if (spec.kind == Retrace || spec.kind == JumpStart || spec.kind == Aftermath || spec.kind == Fuse) {
        // KW-RETRACE / KW-JUMPSTART: bare keywords. The cost is the card's own (read from the face by the server)
        // plus one discard, so there is no cost field to read here.
        if (fields.size() > 1) {
            spec.reasons.append(QStringLiteral("field:extra"));
        }
        return spec;
    }

    if (spec.kind == Splice) {
        // SPLICE: `Splice:<types>:<cost>`, e.g. `Splice:Arcane:1 R` or `Splice:Instant,Sorcery:2 U`.
        firstCost = 2;
        maxFields = 3;
    }

    if (spec.kind == TypeCycling || spec.kind == Splice) {
        spec.cardType = fields.value(1).trimmed();
        if (spec.cardType.isEmpty()) {
            spec.reasons.append(QStringLiteral("field:type"));
        }
    }
    if (fields.size() <= firstCost) {
        spec.reasons.append(QStringLiteral("field:cost"));
        return spec;
    }
    takeCost(fields.at(firstCost), spec.cost, spec.reasons);

    if (spec.kind == TypeCycling && fields.size() == 4) {
        spec.description = fields.at(3);
    } else if (spec.kind == Kicker && fields.size() == 3) {
        spec.hasSecondCost = true;
        takeCost(fields.at(2), spec.secondCost, spec.reasons);
    } else if (fields.size() > maxFields) {
        spec.reasons.append(QStringLiteral("field:extra"));
    }

    // KW-MORPH: the turn-face-up cost is paid from the pool and life (PayLife); other parts (Reveal, Discard...) stay
    // manual.
    if (spec.kind == Morph || spec.kind == Disguise) {
        for (const CostPart &part : spec.cost.parts) {
            if (part.kind != QLatin1String("PayLife")) {
                spec.reasons.append(QStringLiteral("morph:cost:") + part.kind);
                break;
            }
        }
    }

    // SQUAD / OFFSPRING: only a mana cost is charged; a non-mana Squad cost (ExileFromGrave, Discard) needs counted
    // picks and stays manual.
    if ((name == QLatin1String("Squad") || name == QLatin1String("Offspring")) && !spec.cost.parts.isEmpty()) {
        spec.reasons.append(QStringLiteral("squad:cost:") + spec.cost.parts.first().kind);
    }

    // REPLICATE: only a mana cost is charged n times; another part (PayEnergy, a tap or discard pick) stays manual.
    if (spec.kind == Replicate && !spec.cost.parts.isEmpty()) {
        spec.reasons.append(QStringLiteral("replicate:cost:") + spec.cost.parts.first().kind);
    }

    // PSEUDO-KICKER: as Replicate, only a mana cost is charged n times.
    if (spec.kind == RepeatedCost && !spec.cost.parts.isEmpty()) {
        spec.reasons.append(QStringLiteral("repeatedcost:cost:") + spec.cost.parts.first().kind);
    }

    if (spec.kind == AnnouncedCost && !spec.cost.parts.isEmpty()) {
        spec.reasons.append(QStringLiteral("announcedcost:cost:") + spec.cost.parts.first().kind);
    }

    // KW-PROWL: only a mana cost; the condition is read from the turn's combat damage.
    if (spec.kind == Prowl && !spec.cost.parts.isEmpty()) {
        spec.reasons.append(QStringLiteral("prowl:cost:") + spec.cost.parts.first().kind);
    }

    // KW-SURGE: only a mana cost; the condition (a spell cast this turn) is read from the turn's history.
    if (spec.kind == Surge && !spec.cost.parts.isEmpty()) {
        spec.reasons.append(QStringLiteral("surge:cost:") + spec.cost.parts.first().kind);
    }

    // KW-MAYHEM: only a mana cost; the condition (discarded this turn) is read from the turn's history.
    if (spec.kind == Mayhem && !spec.cost.parts.isEmpty()) {
        spec.reasons.append(QStringLiteral("mayhem:cost:") + spec.cost.parts.first().kind);
    }

    // KW-HARMONIZE: only a mana cost; the tap-a-creature reduction is handled by the server when it pays.
    if (spec.kind == Harmonize && !spec.cost.parts.isEmpty()) {
        spec.reasons.append(QStringLiteral("harmonize:cost:") + spec.cost.parts.first().kind);
    }

    // KW-SNEAK: only a mana cost; returning an unblocked attacker is the server's additional cost.
    if (spec.kind == Sneak && !spec.cost.parts.isEmpty()) {
        spec.reasons.append(QStringLiteral("sneak:cost:") + spec.cost.parts.first().kind);
    }

    // KW-PLOT: only a mana cost; the plot special action charges it from the pool.
    if (spec.kind == Plot && !spec.cost.parts.isEmpty()) {
        spec.reasons.append(QStringLiteral("plot:cost:") + spec.cost.parts.first().kind);
    }

    // SPLICE: this slice charges a mana cost; a non-mana splice cost (pay life, discard, ...) stays manual until the
    // shared non-mana cost pick handles it.
    if (spec.kind == Splice && !spec.cost.parts.isEmpty()) {
        spec.reasons.append(QStringLiteral("splice:cost:") + spec.cost.parts.first().kind);
    }

    if (spec.kind == Escape) {
        bool found = false;
        QList<CostPart> rest;
        for (const CostPart &part : spec.cost.parts) {
            if (part.kind == QLatin1String("ExileFromGrave") && !found) {
                found = true;
                spec.exileCount = part.amount;
                spec.exileSelector = part.selector;
                if (part.amountIsX || part.amount <= 0) {
                    spec.reasons.append(QStringLiteral("escape:exileAmount"));
                }
            } else {
                rest.append(part);
            }
        }
        if (!found) {
            spec.reasons.append(QStringLiteral("escape:noexile"));
        }
        spec.cost.parts = rest;
    }
    return spec;
}

AltCastSpec AltCastSpec::firstSupported(const CardFace &face, Kind wanted)
{
    for (const QString &line : face.keywords) {
        const AltCastSpec spec = parse(line);
        if (spec.kind == wanted && spec.isSupported()) {
            return spec;
        }
    }
    return AltCastSpec();
}

bool AltCastSpec::spliceMatches(const QStringList &spellTypes) const
{
    if (kind != Splice) {
        return false;
    }
    for (const QString &word : cardType.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString type = word.trimmed();
        for (const QString &spellType : spellTypes) {
            if (spellType.compare(type, Qt::CaseInsensitive) == 0) {
                return true;
            }
        }
    }
    return false;
}

AltCastSpec AltCastSpec::firstSpliceFor(const CardFace &face, const QStringList &spellTypes)
{
    for (const QString &line : face.keywords) {
        const AltCastSpec spec = parse(line);
        if (spec.kind == Splice && spec.isSupported() && spec.spliceMatches(spellTypes)) {
            return spec;
        }
    }
    return AltCastSpec();
}

ModeOrTargetCost ModeOrTargetCost::parse(const QString &keyword)
{
    ModeOrTargetCost spec;
    const QStringList fields = keyword.split(QLatin1Char(':'));
    const QString &name = fields.first().trimmed();
    if (name == QLatin1String("Entwine")) {
        spec.kind = Entwine;
    } else if (name == QLatin1String("Escalate")) {
        spec.kind = Escalate;
    } else if (name == QLatin1String("Strive")) {
        spec.kind = Strive;
    } else {
        return spec;
    }
    if (fields.size() < 2) {
        spec.reasons.append(QStringLiteral("field:cost"));
        return spec;
    }
    takeCost(fields.at(1), spec.cost, spec.reasons);
    if (fields.size() > 2) {
        spec.reasons.append(QStringLiteral("field:extra"));
    }
    return spec;
}

ModeOrTargetCost ModeOrTargetCost::firstSupported(const CardFace &face, Kind wanted)
{
    for (const QString &line : face.keywords) {
        const ModeOrTargetCost spec = parse(line);
        if (spec.kind == wanted && spec.isSupported()) {
            return spec;
        }
    }
    return ModeOrTargetCost();
}

namespace
{
/// The button text of one option of an additional-cost choice: "Sacrifice a creature", "Pay {3}{B}". A cost it has no
/// words for keeps its script text.
QString extraCostLabel(const Cost &cost, const QString &text)
{
    if (cost.parts.isEmpty()) {
        QString mana;
        for (const QString &symbol : text.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            mana += QLatin1Char('{') + symbol + QLatin1Char('}');
        }
        return QStringLiteral("Pay ") + mana;
    }
    if (cost.parts.size() != 1 || !cost.mana.shards.isEmpty() || cost.tap || cost.untap) {
        return text;
    }
    const CostPart &part = cost.parts.first();
    if (part.kind == QLatin1String("Forage")) {
        return part.kind;
    }
    if (part.kind == QLatin1String("Blight")) {
        return QStringLiteral("Blight %1").arg(part.amountText);
    }
    if (part.kind == QLatin1String("PayLife")) {
        return QStringLiteral("Pay %1 life").arg(part.amountText);
    }
    QString what = part.description.trimmed();
    if (what.isEmpty()) {
        what = part.selector.trimmed();
        if (what.contains(QLatin1Char('.')) || what.contains(QLatin1Char(';'))) {
            return text;
        }
        static const QSet<QString> plain = {"Card",        "Permanent", "Creature",     "Artifact",
                                            "Enchantment", "Land",      "Planeswalker", "Instant"};
        if (plain.contains(what)) {
            what = what.toLower();
        }
    }
    if (what.isEmpty() || part.amount < 1) {
        return text;
    }
    if (part.amount == 1) {
        const bool vowel = QStringLiteral("aeiou").contains(what.at(0).toLower());
        what = (vowel ? QStringLiteral("an ") : QStringLiteral("a ")) + what;
    } else {
        what = QStringLiteral("%1 %2s").arg(part.amount).arg(what);
    }
    if (part.kind == QLatin1String("Sac")) {
        return QStringLiteral("Sacrifice ") + what;
    }
    if (part.kind == QLatin1String("Discard")) {
        return QStringLiteral("Discard ") + what;
    }
    if (part.kind == QLatin1String("Reveal")) {
        return QStringLiteral("Reveal %1 from your hand").arg(what);
    }
    if (part.kind == QLatin1String("Behold")) {
        return QStringLiteral("Behold ") + what;
    }
    if (part.kind == QLatin1String("tapXType")) {
        return QStringLiteral("Tap %1 you control").arg(what);
    }
    if (part.kind == QLatin1String("ExileFromGrave")) {
        return QStringLiteral("Exile %1 from your graveyard").arg(what);
    }
    return text;
}
} // namespace

ExtraCostChoice ExtraCostChoice::forFace(const CardFace &face)
{
    ExtraCostChoice out;
    // KW-BARGAIN (CR 702.166): "as you cast this spell, you may sacrifice an artifact, enchantment, or token". An
    // optional additional cost: the sacrifice, or "Don't pay" (an empty cost). The answer records the bargained state.
    if (face.keywords.contains(QStringLiteral("Bargain")) &&
        !std::any_of(face.keywords.begin(), face.keywords.end(),
                     [](const QString &line) { return line.startsWith(QLatin1String("AlternateAdditionalCost")); })) {
        const QString text = QStringLiteral("Sac<1/Artifact;Enchantment;Card.token/artifact, enchantment, or token>");
        const Cost cost = Cost::parse(text);
        out.has = true;
        out.optional = true;
        out.options.append(cost);
        out.texts.append(extraCostLabel(cost, text));
        out.reasons.append(extraCostOptionProblems(cost));
        out.options.append(Cost());
        out.texts.append(QStringLiteral("Don't pay"));
        return out;
    }
    // CR 702.153 Casualty N: "as you cast this spell, you may sacrifice a creature with power N or greater". An
    // optional additional cost: the sacrifice, or "Don't pay"; the answer is recorded (as the bargained state) for the
    // copy trigger CardScript::parse writes.
    for (const QString &line : face.keywords) {
        const QStringList fields = line.split(QLatin1Char(':'));
        if (fields.first().trimmed() != QLatin1String("Casualty") || out.has) {
            continue;
        }
        out.has = true;
        out.optional = true;
        bool numeric = false;
        const int power = fields.size() == 2 ? fields.at(1).trimmed().toInt(&numeric) : 0;
        if (!numeric || power < 1 || power > 100) {
            out.reasons.append(QStringLiteral("keyword:Casualty.shape"));
            continue;
        }
        const QString text = QStringLiteral("Sac<1/Creature.powerGE%1/creature with power %1 or greater>").arg(power);
        const Cost cost = Cost::parse(text);
        out.options.append(cost);
        out.texts.append(extraCostLabel(cost, text));
        out.reasons.append(extraCostOptionProblems(cost));
        out.options.append(Cost());
        out.texts.append(QStringLiteral("Don't pay"));
    }
    // CR 702.78 Conspire: "as you cast this spell, you may tap two untapped creatures you control that share a color
    // with it. When you do, copy it". An optional additional cost: the two-creature tap, or "Don't pay". The copy needs
    // the payment itself, so CostPayer records it once the tap is made, as it does for every optional cost.
    for (const QString &line : face.keywords) {
        const QStringList fields = line.split(QLatin1Char(':'));
        if (fields.first().trimmed() != QLatin1String("Conspire") || out.has) {
            continue;
        }
        out.has = true;
        out.optional = true;
        if (fields.size() != 1) {
            out.reasons.append(QStringLiteral("keyword:Conspire.shape"));
            continue;
        }
        const QString text = QStringLiteral(
            "tapXType<2/Creature.SharesColorWith Self/untapped creatures you control that share a color with it>");
        const Cost cost = Cost::parse(text);
        out.options.append(cost);
        out.texts.append(QStringLiteral("Tap two untapped creatures you control that share a color with this spell"));
        out.reasons.append(extraCostOptionProblems(cost));
        out.options.append(Cost());
        out.texts.append(QStringLiteral("Don't pay"));
    }
    if (out.has) {
        return out;
    }
    // CR 702.194 Teamwork N: "as an additional cost to cast this spell, you may tap any number of untapped creatures
    // you control with total power N or more". Optional: the tap, or "Don't pay"; the answer records the teamwork
    // state.
    for (const QString &line : face.keywords) {
        const QStringList fields = line.split(QLatin1Char(':'));
        if (fields.first().trimmed() != QLatin1String("Teamwork")) {
            continue;
        }
        if (out.has) {
            continue; // one choice per face
        }
        out.has = true;
        out.optional = true;
        bool numeric = false;
        const int power = fields.size() == 2 ? fields.at(1).trimmed().toInt(&numeric) : 0;
        if (!numeric || power < 1 || power > 100) {
            out.reasons.append(QStringLiteral("keyword:Teamwork.shape"));
            continue;
        }
        out.teamworkPower = power;
        const Cost tap = Cost::parse(QStringLiteral("tapXType<1/Creature/creatures you control>"));
        out.options.append(tap);
        out.texts.append(
            QStringLiteral("Tap any number of creatures you control with total power %1 or more").arg(power));
        out.reasons.append(extraCostOptionProblems(tap));
        out.options.append(Cost());
        out.texts.append(QStringLiteral("Don't pay"));
    }
    if (out.has) {
        return out;
    }
    for (const QString &line : face.keywords) {
        const QStringList fields = line.split(QLatin1Char(':'));
        if (fields.first().trimmed() != QLatin1String("AlternateAdditionalCost")) {
            continue;
        }
        if (out.has) {
            continue; // the first line is the choice; a second one is not read
        }
        out.has = true;
        if (fields.size() < 3) {
            out.reasons.append(QStringLiteral("field:cost"));
            continue;
        }
        for (qsizetype i = 1; i < fields.size(); ++i) {
            const QString text = fields.at(i).trimmed();
            const Cost cost = Cost::parse(text);
            out.options.append(cost);
            out.texts.append(extraCostLabel(cost, text));
            out.reasons.append(extraCostOptionProblems(cost));
        }
    }
    return out;
}

ScriptAbility AltCastSpec::typeCyclingLink() const
{
    const QString type = cardType == QLatin1String("Basic") ? QStringLiteral("Land.Basic") : cardType;
    return ScriptAbility::parse(
        QStringLiteral("DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ %1 | "
                       "ChangeNum$ 1 | Reveal$ True")
            .arg(type));
}

std::optional<bool> teamworkPaid(const QStringList &keywords, int recorded)
{
    if (recorded >= 0) {
        return recorded > 0;
    }
    for (const QString &keyword : keywords) {
        if (keyword.startsWith(QLatin1String("Teamwork"))) {
            return std::nullopt;
        }
    }
    return false;
}

bool hasKickedCondition(const ScriptAbility &link)
{
    return link.isValid() && link.param(QStringLiteral("Condition")).trimmed() == QLatin1String("Kicked");
}

bool hasEvokedCondition(const ScriptAbility &link)
{
    return link.isValid() && link.param(QStringLiteral("Condition")).trimmed() == QLatin1String("Evoked");
}

bool hasSurgedCondition(const ScriptAbility &link)
{
    return link.isValid() && link.param(QStringLiteral("Condition")).trimmed() == QLatin1String("Surge");
}

bool hasBlitzedCondition(const ScriptAbility &link)
{
    return link.isValid() && link.param(QStringLiteral("Condition")).trimmed() == QLatin1String("Blitzed");
}

/// `ConditionDefined$ CastSA>Collected` (the spell a permanent was cast as) or `Collected` (the spell itself) with
/// `ConditionPresent$ Card`: "if evidence was collected"; `ConditionCompare$ EQ0` is "if it wasn't" (Analyze the
/// Pollen). Any other compare or zone reads more than the caster's answer.
static bool isCollectedGate(const ScriptAbility &link)
{
    if (!link.isValid() || link.param(QStringLiteral("ConditionPresent")).trimmed() != QLatin1String("Card") ||
        link.has(QStringLiteral("ConditionZone")) || link.has(QStringLiteral("Condition"))) {
        return false;
    }
    const QString defined = link.param(QStringLiteral("ConditionDefined")).trimmed();
    return (defined == QLatin1String("CastSA>Collected") || defined == QLatin1String("Collected")) &&
           (!link.has(QStringLiteral("ConditionCompare")) ||
            link.param(QStringLiteral("ConditionCompare")).trimmed() == QLatin1String("EQ0"));
}

OptionalPaidGate optionalPaidGateOf(const ScriptAbility &link)
{
    if (isCollectedGate(link)) {
        return link.has(QStringLiteral("ConditionCompare")) ? OptionalPaidGate::IfNotPaid : OptionalPaidGate::IfPaid;
    }
    if (!link.isValid() || link.param(QStringLiteral("Condition")).trimmed() != QLatin1String("OptionalCost")) {
        return OptionalPaidGate::None;
    }
    const QString paid = link.param(QStringLiteral("ConditionOptionalPaid")).trimmed();
    if (paid == QLatin1String("True")) {
        return OptionalPaidGate::IfPaid;
    }
    return paid == QLatin1String("False") ? OptionalPaidGate::IfNotPaid : OptionalPaidGate::Unreadable;
}

ScriptAbility withoutOptionalPaidGate(const ScriptAbility &link)
{
    ScriptAbility result = link;
    result.params.clear();
    for (const auto &pair : link.params) {
        const bool collected = isCollectedGate(link) && (pair.first == QLatin1String("ConditionDefined") ||
                                                         pair.first == QLatin1String("ConditionPresent") ||
                                                         pair.first == QLatin1String("ConditionCompare"));
        if (!collected && pair.first != QLatin1String("Condition") &&
            pair.first != QLatin1String("ConditionOptionalPaid")) {
            result.params.append(pair);
        }
    }
    return result;
}

bool hasOwnCollectEvidenceCost(const CardFace &face)
{
    for (const ScriptAbility &s : face.statics) {
        if (s.api == QLatin1String("OptionalCost") &&
            s.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self") &&
            s.param(QStringLiteral("Cost")).trimmed().startsWith(QLatin1String("CollectEvidence<"))) {
            return true;
        }
    }
    return false;
}

bool readsOptionalCostPaid(const CardFace &face)
{
    bool ownCost = false;
    for (const ScriptAbility &s : face.statics) {
        ownCost = ownCost || (s.api == QLatin1String("OptionalCost") &&
                              s.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self"));
    }
    if (!ownCost) {
        return false;
    }
    const auto reads = [&face](const QString &text) {
        return text.contains(QLatin1String("Condition$ OptionalCost")) ||
               text.contains(QLatin1String("OptionalGenericCostPaid")) ||
               (hasOwnCollectEvidenceCost(face) && (text.contains(QLatin1String("CastSA>Collected")) ||
                                                    text.contains(QLatin1String("ConditionDefined$ Collected"))));
    };
    for (const ScriptAbility &a : face.abilities) {
        for (const auto &pair : a.params) {
            if (reads(pair.first + QLatin1String("$ ") + pair.second)) {
                return true;
            }
        }
    }
    const bool evidence = hasOwnCollectEvidenceCost(face);
    for (const QString &svar : face.svars) {
        if (reads(svar) || (evidence && svar.trimmed() == QLatin1String("Collected$Amount"))) {
            return true;
        }
    }
    return false;
}

bool readsBargainedState(const CardFace &face)
{
    // K:Bargain's sacrifice cost is paid by hand, so only the keyword plus a read of its outcome needs an answer.
    if (!face.keywords.contains(QStringLiteral("Bargain"))) {
        return false;
    }
    const auto reads = [](const QString &text) {
        return text.contains(QLatin1String("Condition$ Bargain")) || text.contains(QLatin1String("Bargained")) ||
               text.contains(QLatin1String("Count$Bargain.")) || text.contains(QLatin1String("+bargained"));
    };
    for (const ScriptAbility &a : face.abilities) {
        for (const auto &pair : a.params) {
            if (reads(pair.first + QLatin1String("$ ") + pair.second)) {
                return true;
            }
        }
    }
    for (const QString &svar : face.svars) {
        if (reads(svar)) {
            return true;
        }
    }
    return false;
}

bool hasGiftKeyword(const CardFace &face)
{
    return face.keywords.contains(QStringLiteral("Gift")) && face.svars.contains(QStringLiteral("GiftAbility"));
}

GiftGate giftGateOf(const ScriptAbility &link)
{
    if (!link.isValid() || !link.has(QStringLiteral("ConditionPresent"))) {
        return GiftGate::None;
    }
    const QString present = link.param(QStringLiteral("ConditionPresent")).trimmed();
    if (present != QLatin1String("Card.Self+PromisedGift") && present != QLatin1String("Card.PromisedGift")) {
        return GiftGate::None;
    }
    const QString zone = link.param(QStringLiteral("ConditionZone"), QStringLiteral("Stack")).trimmed();
    const QString defined = link.param(QStringLiteral("ConditionDefined"), QStringLiteral("Self")).trimmed();
    const QString compare = link.param(QStringLiteral("ConditionCompare")).trimmed();
    if (zone != QLatin1String("Stack") || defined != QLatin1String("Self")) {
        return GiftGate::Unreadable;
    }
    if (compare == QLatin1String("EQ1")) {
        return GiftGate::IfPromised;
    }
    return compare == QLatin1String("EQ0") ? GiftGate::IfNotPromised : GiftGate::Unreadable;
}

ScriptAbility withoutGiftGate(const ScriptAbility &link)
{
    ScriptAbility result = link;
    result.params.clear();
    for (const auto &pair : link.params) {
        if (pair.first != QLatin1String("ConditionPresent") && pair.first != QLatin1String("ConditionCompare") &&
            pair.first != QLatin1String("ConditionZone") && pair.first != QLatin1String("ConditionDefined")) {
            result.params.append(pair);
        }
    }
    return result;
}

ScriptAbility withoutKickedCondition(const ScriptAbility &link)
{
    ScriptAbility result = link;
    result.params.clear();
    for (const auto &pair : link.params) {
        if (pair.first != QLatin1String("Condition")) {
            result.params.append(pair);
        }
    }
    return result;
}

namespace
{
/// Grandeur and similar cost scripts write a card name with its comma unescaped (`Discard<1/Card.namedOriss, Samite
/// Guardian>`). The comma belongs to the name: escape it the way the selector reader expects (`\,`), so its comma-
/// separated alternatives are not split inside the `named` property (up to the next `+` or `;`).
QString protectNamedCommas(QString text)
{
    for (int at = text.indexOf(QLatin1String("named")); at >= 0; at = text.indexOf(QLatin1String("named"), at + 1)) {
        const bool propertyStart = at == 0 || text.at(at - 1) == QLatin1Char('.') ||
                                   text.at(at - 1) == QLatin1Char('+') || text.at(at - 1) == QLatin1Char(';') ||
                                   text.at(at - 1) == QLatin1Char(',');
        if (!propertyStart) {
            continue;
        }
        int end = at + 5;
        while (end < text.size() && text.at(end) != QLatin1Char('+') && text.at(end) != QLatin1Char(';')) {
            ++end;
        }
        for (int i = end - 1; i > at + 5; --i) {
            if (text.at(i) == QLatin1Char(',') && text.at(i - 1) != QLatin1Char('\\')) {
                text.insert(i, QLatin1Char('\\'));
            }
        }
    }
    return text;
}

bool hasUnescapedComma(const QString &text)
{
    for (int i = 0; i < text.size(); ++i) {
        if (text.at(i) == QLatin1Char(',') && (i == 0 || text.at(i - 1) != QLatin1Char('\\'))) {
            return true;
        }
    }
    return false;
}

/// Reads one pick part into @p pick (its kind is set). False, with the reasons appended, when the server can't use it.
bool readPickBody(const CostPart &part, AltCostPick &pick, QStringList &reasons, bool allowSelf)
{
    pick.raw = part.raw;
    const QString tag = QStringLiteral("cost:") + part.kind;
    bool numeric = false;
    const int amount = part.amountText.toInt(&numeric);
    if (!numeric || amount < 1 || amount > 100) {
        reasons.append(tag + QStringLiteral(":amount"));
        return false;
    }
    pick.count = amount;
    const QString selector = protectNamedCommas(part.selector.trimmed());
    if (pick.kind == AltCostPick::OpponentGainsLife) {
        // `Player.Other`: each other player gains the life (Reverent Silence, Skyshroud Cutter), not one chosen one.
        if (selector == QLatin1String("Player.Other")) {
            pick.eachOther = true;
            return true;
        }
        if (PlayerSpec::parse(selector).isOpponentsOnly()) {
            return true;
        }
        reasons.append(tag + QStringLiteral(":") + selector);
        return false;
    }
    // `Sac<1/CARDNAME>` and, for an ability activated from the hand, `Discard<1/CARDNAME>` ("Discard this card": the
    // channel cards, Gideon's Memorial): the source pays for itself.
    // `ExileFromGrave<1/CARDNAME>` (Scavenge, Embalm, Eternalize): the card exiles itself from the graveyard it is
    // activated from.
    if (allowSelf &&
        (pick.kind == AltCostPick::Sacrifice || pick.kind == AltCostPick::Discard ||
         pick.kind == AltCostPick::ExileFromGrave ||
         (pick.kind == AltCostPick::ReturnToHand && pick.exileDestination)) &&
        selector == QLatin1String("CARDNAME")) {
        pick.self = true;
        return true;
    }
    // R6a: `Sac<1/OriginalHost/...>`: the card that granted the ability pays, not the permanent that received it.
    if (allowSelf && pick.kind == AltCostPick::Sacrifice && selector.startsWith(QLatin1String("OriginalHost"))) {
        pick.originalHost = true;
        return true;
    }
    if (selector.isEmpty() || selector == QLatin1String("CARDNAME") || hasUnescapedComma(selector)) {
        reasons.append(tag + QStringLiteral(":") + (selector.isEmpty() ? QStringLiteral("selector") : selector));
        return false;
    }
    // `A;B;Card.token` (Bargain's "artifact, enchantment, or token"): Forge's ';' is the selector's OR, handed to it
    // whole.
    if (selector.contains(QLatin1Char(';'))) {
        QString joined = selector;
        joined.replace(QLatin1Char(';'), QLatin1Char(','));
        pick.selector = ValidSelector::parse(joined);
        for (const QString &bad : pick.selector.unsupported) {
            reasons.append(QStringLiteral("valid:") + bad);
        }
        return pick.selector.isSupported();
    }
    // Colour words are answered here (the selector code has no colours): "Card.Blue+Other".
    QString base = selector;
    QStringList props;
    const int dot = selector.indexOf(QLatin1Char('.'));
    if (dot >= 0) {
        base = selector.left(dot);
        for (const QString &prop : selector.mid(dot + 1).split(QLatin1Char('+'))) {
            if (isWubrgName(prop)) {
                pick.colors.append(prop);
            } else if (prop == QLatin1String("cmcEQX")) {
                // The announced X is this card's mana value: every card matching the rest may pay, and the payer's
                // choice sets X (read at payment time).
                pick.cmcEqualsX = true;
            } else {
                props.append(prop);
            }
        }
    }
    pick.selector =
        ValidSelector::parse(props.isEmpty() ? base : base + QLatin1Char('.') + props.join(QLatin1Char('+')));
    for (const QString &bad : pick.selector.unsupported) {
        reasons.append(QStringLiteral("valid:") + bad);
    }
    return pick.selector.isSupported();
}

/// Moves the pick parts of @p out.cost into @p out.picks; what it can't read goes to the reasons.
void readPicks(AlternativeCostStatic &out)
{
    QList<CostPart> rest;
    for (const CostPart &part : out.cost.parts) {
        AltCostPick pick;
        if (part.kind == QLatin1String("ExileFromHand")) {
            pick.kind = AltCostPick::ExileFromHand;
        } else if (part.kind == QLatin1String("Sac")) {
            pick.kind = AltCostPick::Sacrifice;
        } else if (part.kind == QLatin1String("Return")) {
            pick.kind = AltCostPick::ReturnToHand;
        } else if (part.kind == QLatin1String("Exile")) {
            pick.kind = AltCostPick::ReturnToHand;
            pick.exileDestination = true;
        } else if (part.kind == QLatin1String("GainLife")) {
            pick.kind = AltCostPick::OpponentGainsLife;
        } else if (part.kind == QLatin1String("Discard")) {
            pick.kind = AltCostPick::Discard;
            // Not cards the payer picks: the whole hand, or cards chosen at random.
            const QString what = part.selector.trimmed();
            if (what == QLatin1String("Hand") || what == QLatin1String("Random")) {
                out.reasons.append(QStringLiteral("cost:Discard:") + what);
                continue;
            }
        } else if (part.kind == QLatin1String("ExileFromGrave")) {
            pick.kind = AltCostPick::ExileFromGrave;
        } else if (part.kind == QLatin1String("tapXType")) {
            pick.kind = AltCostPick::Tap;
        } else if (part.kind == QLatin1String("Reveal") && part.selector.trimmed() == QLatin1String("Hand")) {
            // `Reveal<1/Hand>`: the whole hand is shown and nothing moves, so there is nothing to pick or pay
            // (Land Grant). A typed Reveal still needs a choice and stays manual below.
            continue;
        } else {
            rest.append(part);
            continue;
        }
        if (!readPickBody(part, pick, out.reasons, false)) {
            continue;
        }
        if (!out.picks.isEmpty()) {
            out.reasons.append(QStringLiteral("cost:several-picks"));
            continue;
        }
        out.picks.append(pick);
    }
    out.cost.parts = rest;
}
} // namespace

bool escapeExilePick(const AltCastSpec &spec, AltCostPick &out)
{
    if (spec.kind != AltCastSpec::Escape || spec.exileCount < 1) {
        return false;
    }
    CostPart part;
    part.kind = QStringLiteral("ExileFromGrave");
    part.amountText = QString::number(spec.exileCount);
    part.amount = spec.exileCount;
    part.selector = spec.exileSelector;
    part.raw = QStringLiteral("ExileFromGrave<%1/%2>").arg(part.amountText, spec.exileSelector);
    out = AltCostPick();
    out.kind = AltCostPick::ExileFromGrave;
    QStringList reasons;
    return readPickBody(part, out, reasons, false);
}

bool graveyardKeywordPick(const AltCastSpec &spec, AltCostPick &out)
{
    if (spec.kind == AltCastSpec::BeamMeUp) {
        CostPart ret;
        ret.kind = QStringLiteral("Return");
        ret.amountText = QStringLiteral("1");
        ret.amount = 1;
        ret.selector = QStringLiteral("Creature.YouCtrl");
        ret.raw = QStringLiteral("Return<1/Creature.YouCtrl>");
        out = AltCostPick();
        out.kind = AltCostPick::ReturnToHand;
        QStringList retReasons;
        return readPickBody(ret, out, retReasons, false);
    }
    if (spec.kind != AltCastSpec::Retrace && spec.kind != AltCastSpec::JumpStart) {
        return false;
    }
    CostPart part;
    part.kind = QStringLiteral("Discard");
    part.amountText = QStringLiteral("1");
    part.amount = 1;
    part.selector = spec.kind == AltCastSpec::Retrace ? QStringLiteral("Land") : QStringLiteral("Card");
    part.raw = QStringLiteral("Discard<1/%1>").arg(part.selector);
    out = AltCostPick();
    out.kind = AltCostPick::Discard;
    QStringList reasons;
    return readPickBody(part, out, reasons, false);
}

AlternativeCostStatic AlternativeCostStatic::parse(const ScriptAbility &line, const QMap<QString, QString> &svars)
{
    AlternativeCostStatic out;
    if (!line.isValid() || line.kind != QLatin1String("Mode") || line.api != QLatin1String("AlternativeCost")) {
        return out;
    }
    out.valid = true;
    out.evoke = line.param(QStringLiteral("Evoke")).trimmed() == QLatin1String("True");
    out.emerge = line.param(QStringLiteral("Emerge")).trimmed() == QLatin1String("True");
    out.blitz = line.param(QStringLiteral("Blitz")).trimmed() == QLatin1String("True");
    out.dash = line.param(QStringLiteral("Dash")).trimmed() == QLatin1String("True");
    out.impending = line.param(QStringLiteral("Impending")).trimmed() == QLatin1String("True");
    out.bestow = line.param(QStringLiteral("Bestow")).trimmed() == QLatin1String("True");
    out.warp = line.param(QStringLiteral("Warp")).trimmed() == QLatin1String("True");
    out.prototype = line.param(QStringLiteral("Prototype")).trimmed() == QLatin1String("True");
    out.overload = line.param(QStringLiteral("Overload")).trimmed() == QLatin1String("True");
    out.mutate = line.param(QStringLiteral("Mutate")).trimmed() == QLatin1String("True");
    out.awaken = line.param(QStringLiteral("Awaken")).trimmed() == QLatin1String("True");
    if (line.has(QStringLiteral("CastFace"))) {
        // Only the back face is a face a cast can be made as (CR 712.11 / 702.146a).
        if (line.param(QStringLiteral("CastFace")).trimmed() == QLatin1String("Back")) {
            out.castBack = true;
        } else {
            out.reasons.append(QStringLiteral("param:CastFace"));
        }
    }
    out.castMode = line.param(QStringLiteral("CastMode")).trimmed();
    static const QStringList known = {"Mode",
                                      "ValidSA",
                                      "ValidCard",
                                      "ValidPlayer",
                                      "Cost",
                                      "EffectZone",
                                      "Description",
                                      "IsPresent",
                                      "PresentCompare",
                                      "PresentZone",
                                      "Condition",
                                      "CheckSVar",
                                      "SVarCompare",
                                      "CheckSecondSVar",
                                      "SecondSVarCompare",
                                      "Evoke",
                                      "Emerge",
                                      "Blitz",
                                      "Overload",
                                      "Awaken",
                                      "StackDescription",
                                      "Dash",
                                      "Impending",
                                      "Mutate",
                                      "Bestow",
                                      "Prototype",
                                      "Warp",
                                      "CastMode",
                                      "CastFace",
                                      "ManaRestriction"};
    for (const auto &pair : line.params) {
        if (pair.first == QLatin1String("Announce")) {
            continue; // read below: a hint for X, which the cost itself must fill
        }
        if (!known.contains(pair.first)) {
            out.reasons.append(QStringLiteral("param:") + pair.first);
        }
    }
    const QString validSA = line.param(QStringLiteral("ValidSA")).trimmed();
    if (validSA == QLatin1String("Activated.Equip")) {
        // The first-equip-each-turn form, and only that: every other part must be the one shape the server prices.
        static const QStringList equipKnown = {"Mode",      "ValidSA",     "ValidPlayer", "Cost",
                                               "CheckSVar", "SVarCompare", "Condition",   "Description"};
        for (const auto &pair : line.params) {
            if (!equipKnown.contains(pair.first)) {
                out.reasons.append(QStringLiteral("param:") + pair.first);
            }
        }
        const QString condition = line.param(QStringLiteral("Condition")).trimmed();
        if (line.has(QStringLiteral("Condition")) && condition != QLatin1String("PlayerTurn")) {
            out.reasons.append(QStringLiteral("param:Condition"));
        }
        const QString checkName = line.param(QStringLiteral("CheckSVar")).trimmed();
        const bool firstOnly =
            line.param(QStringLiteral("SVarCompare")).trimmed() == QLatin1String("LT1") &&
            svars.value(checkName).trimmed() == QLatin1String("Count$ThisTurnActivated_Activated.Equip+YouCtrl");
        if (!firstOnly || line.param(QStringLiteral("Cost")).trimmed() != QLatin1String("0") ||
            line.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You")) {
            out.reasons.append(QStringLiteral("validSA:") + validSA);
        } else if (out.reasons.isEmpty()) {
            out.firstEquipFree = true;
            out.firstEquipYourTurnOnly = condition == QLatin1String("PlayerTurn");
        }
        out.free = true;
        out.forOtherSpells = false;
        return out;
    }
    if (validSA != QLatin1String("Spell") && validSA != QLatin1String("Spell.Self")) {
        // The shared spell selector judges a `Spell.<prop>` form against the spell being cast (Spell.Samurai is a
        // card property). A form it does not read, or one for an ability, keeps the reason.
        out.saSelector = SpellAbilitySelector::parse(validSA);
        if (!out.saSelector.isSupported() || !out.saSelector.namesSpell() || out.saSelector.namesActivated()) {
            out.saSelector = SpellAbilitySelector();
            out.reasons.append(QStringLiteral("validSA:") + validSA);
        }
    }
    out.castMode = line.param(QStringLiteral("CastMode")).trimmed();
    if (line.has(QStringLiteral("ManaRestriction"))) {
        // The spell's mana may come only from the named sources; the payer taps just those (never floating mana).
        out.manaRestriction =
            SpendSourceRule::parse(line.param(QStringLiteral("ManaRestriction")), false, QStringLiteral("All"));
        for (const QString &why : out.manaRestriction.reasons) {
            out.reasons.append(QStringLiteral("param:ManaRestriction:") + why);
        }
    }
    out.forOtherSpells = validSA != QLatin1String("Spell.Self") &&
                         line.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self");
    if (line.has(QStringLiteral("ValidCard")) &&
        line.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self")) {
        out.validCardSelector = ValidSelector::parse(line.param(QStringLiteral("ValidCard")).trimmed());
        if (!out.validCardSelector.isSupported()) {
            out.validCardSelector = ValidSelector();
            out.reasons.append(QStringLiteral("validCard:") + line.param(QStringLiteral("ValidCard")).trimmed());
        }
    }
    if (line.has(QStringLiteral("ValidPlayer")) &&
        line.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You")) {
        out.reasons.append(QStringLiteral("validPlayer:") + line.param(QStringLiteral("ValidPlayer")).trimmed());
    }
    if (line.has(QStringLiteral("EffectZone"))) {
        out.effectZone = line.param(QStringLiteral("EffectZone")).trimmed();
    }
    const QString costText = line.param(QStringLiteral("Cost")).trimmed();
    if (costText.isEmpty()) {
        out.reasons.append(QStringLiteral("cost:empty"));
    } else if (costText == QLatin1String("0")) {
        out.free = true;
    } else {
        out.cost = Cost::parse(costText);
        readPicks(out);
        if (out.forOtherSpells) {
            const auto isManaValueLife = [](const CostPart &part) {
                return part.kind == QLatin1String("PayLife") &&
                       part.amountText.trimmed() == QLatin1String("ConvertedManaCost");
            };
            out.lifeEqualsManaValue = std::any_of(out.cost.parts.cbegin(), out.cost.parts.cend(), isManaValueLife);
            out.cost.parts.removeIf(isManaValueLife);
        }
        if (!out.cost.mana.valid) {
            out.reasons.append(QStringLiteral("cost:mana"));
        }
        // X-PAID: an X in the cost is chosen by the payer and charged as that much generic mana (server_mana fills
        // every X shard from the announced X), so it is not a reason by itself.
        for (const QString &reason : out.cost.unsupportedReasons()) {
            if (reason != QLatin1String("cost:X")) {
                out.reasons.append(reason);
            }
        }
    }
    const QString announce = line.param(QStringLiteral("Announce")).trimmed();
    if (!announce.isEmpty()) {
        bool pickFillsX = false;
        for (const AltCostPick &pick : out.picks) {
            pickFillsX = pickFillsX || pick.cmcEqualsX;
        }
        if (announce == QLatin1String("X") && (pickFillsX || out.cost.mana.xCount() > 0)) {
            out.announcesX = true;
        } else {
            out.reasons.append(QStringLiteral("param:Announce"));
        }
    }
    out.condition = StaticCondition::parseParams(line);
    out.reasons.append(out.condition.reasons);
    out.reasons.append(out.condition.unmeasurable(svars));
    out.reasons.removeDuplicates();
    return out;
}

bool AlternativeCostStatic::isCastMode(const QString &mode) const
{
    if (mode == QLatin1String("Blitz")) {
        return blitz;
    }
    if (mode == QLatin1String("Dash")) {
        return dash;
    }
    if (mode == QLatin1String("Bestow")) {
        return bestow;
    }
    if (mode == QLatin1String("Warp")) {
        return warp;
    }
    if (mode == QLatin1String("Prototype")) {
        return prototype;
    }
    if (mode == QLatin1String("Surge")) {
        return surge;
    }
    if (mode == QLatin1String("Mutate")) {
        return mutate;
    }
    return !castMode.isEmpty() && castMode == mode;
}

QList<AlternativeCostStatic> AlternativeCostStatic::forSpell(const CardFace &face)
{
    QList<AlternativeCostStatic> result;
    for (const ScriptAbility &line : face.statics) {
        const AlternativeCostStatic parsed = parse(line, face.svars);
        if (parsed.valid && !parsed.forOtherSpells &&
            !line.param(QStringLiteral("ValidSA")).trimmed().startsWith(QLatin1String("Activated"))) {
            result.append(parsed);
        }
    }
    // KW-PROWL / KW-MAYHEM: `K:Prowl:<cost>` is an alternative cost from hand, gated by prowlHolds() on the server;
    // `K:Mayhem:<cost>` one from a graveyard, gated on the card having been discarded this turn.
    for (const QString &keyword : face.keywords) {
        const AltCastSpec spec = AltCastSpec::parse(keyword);
        AlternativeCostStatic alt;
        if (spec.kind == AltCastSpec::Prowl) {
            alt.prowl = true;
            alt.effectZone = QStringLiteral("Hand");
        } else if (spec.kind == AltCastSpec::Surge) {
            alt.surge = true;
            alt.effectZone = QStringLiteral("Hand");
        } else if (spec.kind == AltCastSpec::Mayhem) {
            alt.mayhem = true;
            alt.effectZone = QStringLiteral("Graveyard");
        } else if (spec.kind == AltCastSpec::Harmonize) {
            alt.harmonize = true;
            alt.effectZone = QStringLiteral("Graveyard");
        } else if (spec.kind == AltCastSpec::Disturb || spec.kind == AltCastSpec::MoreThanMeetsTheEye) {
            // Cast as the back face for the cost: Disturb from a graveyard, More Than Meets the Eye from hand.
            alt.castBack = true;
            alt.castMode =
                spec.kind == AltCastSpec::Disturb ? QStringLiteral("Disturb") : QStringLiteral("MoreThanMeetsTheEye");
            alt.effectZone =
                spec.kind == AltCastSpec::Disturb ? QStringLiteral("Graveyard") : QStringLiteral("Hand,Command");
        } else if (spec.kind == AltCastSpec::Sneak) {
            // KW-SNEAK: an alternative cost from any zone (like any alternative cost), usable during declare blockers
            // (checked by the server with the attacker it returns).
            alt.sneak = true;
        } else if (keyword.startsWith(QLatin1String("Freerunning:"))) {
            // KW-FREERUNNING (CR 702.173): the cost (mana, or one pick part such as a returned creature), from hand,
            // gated by freerunningHolds() on the server. An X cost is left manual.
            alt.freerunning = true;
            alt.castMode = QStringLiteral("Freerunning");
            alt.effectZone = QStringLiteral("Hand");
            alt.valid = true;
            alt.cost = Cost::parse(keyword.mid(12).trimmed());
            readPicks(alt);
            for (const ManaShard &shard : alt.cost.mana.shards) {
                if (shard.kind == ManaShard::X) {
                    alt.reasons.append(QStringLiteral("freerunning:X"));
                }
            }
            if (!alt.cost.mana.valid) {
                alt.reasons.append(QStringLiteral("cost:mana"));
            }
            for (const QString &reason : alt.cost.unsupportedReasons()) {
                if (reason != QLatin1String("cost:X")) {
                    alt.reasons.append(reason);
                }
            }
            result.append(alt);
            continue;
        } else if (keyword.startsWith(QLatin1String("Web-slinging:"))) {
            // KW-WEBSLINGING: the cost plus returning a tapped creature you control (the one pick), from hand.
            const Cost parsedCost = Cost::parse(keyword.mid(13).trimmed());
            alt.castMode = QStringLiteral("Web-slinging");
            alt.effectZone = QStringLiteral("Hand");
            alt.valid = true;
            alt.cost = parsedCost;
            CostPart part;
            part.kind = QStringLiteral("Return");
            part.amount = 1;
            part.amountText = QStringLiteral("1");
            part.selector = QStringLiteral("Creature.tapped+YouCtrl");
            part.description = QStringLiteral("tapped creature you control");
            part.raw = QStringLiteral("Return<1/Creature.tapped+YouCtrl/tapped creature you control>");
            alt.cost.parts.append(part);
            readPicks(alt);
            if (!alt.cost.mana.valid) {
                alt.reasons.append(QStringLiteral("cost:mana"));
            }
            for (const QString &reason : alt.cost.unsupportedReasons()) {
                if (reason != QLatin1String("cost:X")) {
                    alt.reasons.append(reason);
                }
            }
            result.append(alt);
            continue;
        } else {
            continue;
        }
        alt.valid = true;
        alt.cost = spec.cost;
        alt.reasons = spec.reasons;
        if (alt.sneak) {
            // The additional cost: return an unblocked attacker you control. Written as a cost part so readPicks
            // takes it out of the mana the pool pays and into the one pick the payer is asked for; `unblocked` comes
            // from the combat state.
            CostPart part;
            part.kind = QStringLiteral("Return");
            part.amount = 1;
            part.amountText = QStringLiteral("1");
            part.selector = QStringLiteral("Creature.attacking+unblocked");
            part.description = QStringLiteral("an unblocked attacker you control");
            part.raw = QStringLiteral("Return<1/Creature.attacking+unblocked/an unblocked attacker you control>");
            alt.cost.parts.append(part);
            readPicks(alt);
        }
        result.append(alt);
    }
    return result;
}

QSet<QString> creatureTypeWords(const CardFacts &facts)
{
    static const QSet<QString> notSubtypes = {"Legendary", "Basic",        "Snow",   "World",       "Ongoing",
                                              "Creature",  "Artifact",     "Land",   "Enchantment", "Instant",
                                              "Sorcery",   "Planeswalker", "Battle", "Kindred",     "Tribal"};
    QSet<QString> out;
    for (const QString &word : facts.types) {
        if (!notSubtypes.contains(word)) {
            out.insert(word);
        }
    }
    return out;
}

Match prowlHolds(const TurnHistory &history, const CardFacts &spell, int you)
{
    if (!spell.typesKnown) {
        reportGap(QStringLiteral("prowl:unknown"), QStringLiteral("the spell's types are not known"));
        return Match::Unknown;
    }
    const QSet<QString> mine = creatureTypeWords(spell);
    bool unknown = false;
    for (const TurnCombatHit &hit : history.combatDamageSources) {
        if (hit.controllerId != you) {
            continue;
        }
        const QSet<QString> &types = hit.types;
        if (types.contains(kProwlUnknownType)) {
            unknown = true;
        }
        if (types.contains(kProwlAnyType) && (spell.changeling || !mine.isEmpty())) {
            return Match::Yes;
        }
        if (spell.changeling && (types.size() > (types.contains(kProwlUnknownType) ? 1 : 0))) {
            return Match::Yes;
        }
        for (const QString &word : mine) {
            if (types.contains(word)) {
                return Match::Yes;
            }
        }
    }
    if (unknown) {
        reportGap(QStringLiteral("prowl:unknown"),
                  QStringLiteral("a combat damage source's creature types are unknown"));
        return Match::Unknown;
    }
    return Match::No;
}

Match freerunningHolds(const TurnHistory &history, int you)
{
    bool unknown = false;
    for (const TurnCombatHit &hit : history.combatDamageSources) {
        if (hit.controllerId != you) {
            continue;
        }
        // A commander counts for its controller at damage time; a Changeling is an Assassin.
        if (hit.isCommander || hit.types.contains(QStringLiteral("Assassin")) || hit.types.contains(kProwlAnyType)) {
            return Match::Yes;
        }
        if (!hit.commanderKnown || hit.types.contains(kProwlUnknownType)) {
            unknown = true;
        }
    }
    if (unknown) {
        reportGap(QStringLiteral("freerunning:unknown"),
                  QStringLiteral("a combat damage source's creature types or commander status are unknown"));
        return Match::Unknown;
    }
    return Match::No;
}

Match surgeHolds(const TurnHistory &history, int casterId, quintptr selfCard, int selfZoneChanges)
{
    for (const TurnCast &cast : history.casts) {
        if (cast.casterId != casterId) {
            continue;
        }
        if (selfCard != 0 && cast.card == selfCard && cast.cardZoneChanges == selfZoneChanges) {
            continue; // the spell being cast, already on the stack
        }
        return Match::Yes;
    }
    if (history.castsTruncated) {
        reportGap(QStringLiteral("surge:unknown"), QStringLiteral("this turn's cast history was truncated"));
        return Match::Unknown;
    }
    return Match::No;
}

} // namespace rules

namespace rules
{
bool AltCostPick::fromAbilityCostPart(const CostPart &part, AltCostPick &out, QStringList &reasons)
{
    if (part.kind == QLatin1String("Sac")) {
        out.kind = Sacrifice;
    } else if (part.kind == QLatin1String("Discard")) {
        out.kind = Discard;
    } else if (part.kind == QLatin1String("Return")) {
        out.kind = ReturnToHand; // KW-NINJUTSU: `Return<1/Creature.attacking+unblocked>`
    } else if (part.kind == QLatin1String("Exile")) {
        out.kind = ReturnToHand; // a battlefield permanent the payer picks is exiled (`Exile<N/valid>`)
        out.exileDestination = true;
    } else if (part.kind == QLatin1String("ExileFromGrave")) {
        out.kind = ExileFromGrave; // P2b: `ExileFromGrave<1/Creature>`: the exiled card feeds `Exiled$Card*`
    } else if (part.kind == QLatin1String("ExileFromHand")) {
        out.kind = ExileFromHand;
    } else if (part.kind == QLatin1String("tapXType")) {
        out.kind = Tap; // `tapXType<N/Valid>`: tap N untapped permanents the payer controls
    } else if (part.kind == QLatin1String("Reveal")) {
        out.kind = Reveal; // `Reveal<N/Valid>`: show N matching cards from the payer's hand; they stay there
        const QString selector = part.selector.trimmed();
        if (selector == QLatin1String("Hand") || selector == QLatin1String("SameColor")) {
            // "Reveal your hand" / "two cards that share a color": not a card filter; the player reveals them.
            reasons.append(QStringLiteral("cost:Reveal:") + selector);
            return false;
        }
    } else if (part.kind == QLatin1String("Behold")) {
        out.kind = Behold; // `Behold<N/Valid>`: a matching hand card or a matching permanent the payer controls
    } else if (part.kind == QLatin1String("Unattach") &&
               !part.amountText.trimmed().startsWith(QLatin1String("OriginalHost"))) {
        // UNATTACH-PICK: `Unattach<Equipment.Attached+cmcEQX/text>`: the first field is the selector (the `Attached`
        // word means attached to the ability's own permanent); the payer picks one such permanent to take off.
        out.kind = Unattach;
        out.attachedToSource = true;
        out.raw = part.raw;
        out.count = 1;
        QString selector = part.amountText.trimmed();
        if (selector.isEmpty() || selector.contains(QLatin1Char(',')) || selector.contains(QLatin1Char(';'))) {
            reasons.append(QStringLiteral("cost:Unattach:selector"));
            return false;
        }
        QString base = selector;
        QStringList props;
        const int dot = selector.indexOf(QLatin1Char('.'));
        if (dot >= 0) {
            base = selector.left(dot);
            for (const QString &prop : selector.mid(dot + 1).split(QLatin1Char('+'))) {
                if (prop == QLatin1String("Attached")) {
                    continue;
                }
                if (prop == QLatin1String("cmcEQX")) {
                    out.cmcEqualsX = true;
                } else {
                    props.append(prop);
                }
            }
        }
        out.selector =
            ValidSelector::parse(props.isEmpty() ? base : base + QLatin1Char('.') + props.join(QLatin1Char('+')));
        for (const QString &bad : out.selector.unsupported) {
            reasons.append(QStringLiteral("valid:") + bad);
        }
        return out.selector.isSupported();
    } else {
        return false;
    }
    return readPickBody(part, out, reasons, true);
}
namespace
{
QString fuseAbilityText(const ScriptAbility &ability, const QString &kind)
{
    QString text = kind + QStringLiteral("$ ") + ability.api;
    for (const auto &pair : ability.params) {
        text += QStringLiteral(" | ") + pair.first + QStringLiteral("$ ") + pair.second;
    }
    return text;
}
} // namespace

std::optional<CardFace> fusedFaceOf(const CardScript &script, QString *reason)
{
    const auto fail = [reason](const QString &why) -> std::optional<CardFace> {
        if (reason) {
            *reason = why;
        }
        return std::nullopt;
    };
    if (!script.isSplit()) {
        return fail(QStringLiteral("not a split card"));
    }
    const CardFace &left = script.faces[0];
    const CardFace &right = script.faces[1];
    if (AltCastSpec::firstSupported(left, AltCastSpec::Fuse).kind == AltCastSpec::None &&
        AltCastSpec::firstSupported(right, AltCastSpec::Fuse).kind == AltCastSpec::None) {
        return fail(QStringLiteral("no Fuse"));
    }
    const auto spellLine = [](const CardFace &face) {
        for (const ScriptAbility &ability : face.abilities) {
            if (ability.kind == QLatin1String("SP")) {
                return ability;
            }
        }
        return ScriptAbility{};
    };
    ScriptAbility first = spellLine(left);
    const ScriptAbility second = spellLine(right);
    if (!first.isValid() || !second.isValid()) {
        return fail(QStringLiteral("a half has no spell ability"));
    }
    CardFace face = left;
    face.name = script.cockatriceName();
    face.copyFaceFrom.clear();
    face.specCache.parsed.reset();
    face.specCache.support.reset();
    // Right half's SVars join the left's; one name used for two different values is ambiguous.
    for (auto it = right.svars.cbegin(); it != right.svars.cend(); ++it) {
        if (face.svars.contains(it.key()) && face.svars.value(it.key()) != it.value()) {
            return fail(QStringLiteral("the halves use the SVar %1 for different values").arg(it.key()));
        }
        face.svars.insert(it.key(), it.value());
    }
    const QString rightName = keywordSVar(u"FuseRightHalf");
    if (face.svars.contains(rightName)) {
        return fail(QStringLiteral("SVar name taken"));
    }
    face.svars.insert(rightName, fuseAbilityText(second, QStringLiteral("DB")));
    // The end of the left half's chain (its SubAbility$ links) takes the right half as its next link.
    const QString sub = QStringLiteral("SubAbility");
    QSet<QString> seen;
    ScriptAbility tail = first;
    QString tailName;
    while (tail.has(sub)) {
        const QString next = tail.param(sub).trimmed();
        if (!face.svars.contains(next) || seen.contains(next)) {
            return fail(QStringLiteral("the left half's chain can't be followed"));
        }
        seen.insert(next);
        tailName = next;
        tail = ScriptAbility::parse(face.svars.value(next));
    }
    if (tailName.isEmpty()) {
        first.params.append({sub, rightName});
    } else {
        face.svars.insert(tailName, fuseAbilityText(tail, tail.kind) + QStringLiteral(" | SubAbility$ ") + rightName);
    }
    for (ScriptAbility &ability : face.abilities) {
        if (ability.kind == QLatin1String("SP")) {
            ability = first;
            break;
        }
    }
    // Combined characteristics (CR 702.102c): both costs, both sets of types (a sorcery half makes the whole one).
    face.manaCost = (left.manaCost + QLatin1Char(' ') + right.manaCost).trimmed();
    QStringList types = left.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &type : right.types.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (!types.contains(type)) {
            types.append(type);
        }
    }
    if (types.contains(QLatin1String("Sorcery"))) {
        types.removeAll(QStringLiteral("Instant"));
    }
    face.types = types.join(QLatin1Char(' '));
    for (const QString &keyword : right.keywords) {
        if (!face.keywords.contains(keyword)) {
            face.keywords.append(keyword);
        }
    }
    return face;
}
} // namespace rules
