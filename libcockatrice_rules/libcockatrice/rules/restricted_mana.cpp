// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "restricted_mana.h"

#include "cost.h"
#include "gap_report.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <optional>

namespace rules
{

namespace
{

/// Type words ValidSelector has no property for.
const QSet<QString> &extraTypeWords()
{
    static const QSet<QString> words = {"Ally",  "Alien",   "Hero", "Mount",  "Myr",   "Ninja",
                                        "Pilot", "Villain", "Omen", "Lesson", "Shrine"};
    return words;
}

const QSet<QString> &cardTypeWords()
{
    static const QSet<QString> words = {"Artifact", "Battle", "Creature",     "Enchantment",
                                        "Instant",  "Land",   "Planeswalker", "Sorcery"};
    return words;
}

Match probe(const QString &prop, const QStringList &types)
{
    const ValidSelector selector = ValidSelector::parse(QStringLiteral("Card.") + prop);
    if (!selector.isSupported()) {
        return Match::Unknown;
    }
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = types;
    return selector.matches(facts);
}

/// A prop whose answer depends only on the card's types: it says Yes for a card with the word and No for one
/// without. Anything that reads other facts (YouCtrl, Other, Self, ...) fails one of the two probes.
bool isTypeOnly(const QString &prop, bool negated, const QString &word)
{
    if (negated) {
        return probe(prop, {word}) == Match::No && probe(prop, {}) == Match::Yes;
    }
    return probe(prop, {word}) == Match::Yes && probe(prop, {}) == Match::No;
}

Match extraTypeMatch(const CardFacts &facts, const QString &word)
{
    if (facts.typesMutable || facts.changeling) {
        return Match::Unknown;
    }
    if (facts.types.contains(word)) {
        return Match::Yes;
    }
    return facts.typesKnown ? Match::No : Match::Unknown;
}

bool hasKeyword(const QStringList &keywords, const QString &word)
{
    for (const QString &line : keywords) {
        if (line.trimmed() == word || line.trimmed().startsWith(word + QLatin1Char(':'))) {
            return true;
        }
    }
    return false;
}

/// Where the spell was cast from is a fact about the cast, so Unknown unless the server saw it.
Match castFrom(const CardFacts &facts, const char *zone)
{
    if (!facts.castFromKnown) {
        return Match::Unknown;
    }
    return facts.coldData().castFromZone == QLatin1String(zone) ? Match::Yes : Match::No;
}

/// A spell fact. No only when sure: a keyword the card was granted, a cost nobody parsed, an origin the
/// server never saw are all Unknown.
Match factMatch(const ManaRestriction::Prop &prop, const SpendPurpose &purpose)
{
    const CardFacts &facts = purpose.facts;
    Match m = Match::Unknown;
    switch (prop.fact) {
        case ManaRestriction::Prop::Kicked:
            m = !facts.kickedKnown ? Match::Unknown : facts.kicked ? Match::Yes : Match::No;
            break;
        case ManaRestriction::Prop::HasXCost: {
            const ManaCost cost = ManaCost::parse(facts.manaCost);
            m = !facts.manaCostKnown || !cost.valid ? Match::Unknown : cost.xCount() > 0 ? Match::Yes : Match::No;
            break;
        }
        case ManaRestriction::Prop::Colorless:
            m = !facts.colorsKnown ? Match::Unknown : facts.colors.isEmpty() ? Match::Yes : Match::No;
            break;
        case ManaRestriction::Prop::CastFromGraveyard:
            m = castFrom(facts, "grave");
            break;
        case ManaRestriction::Prop::CastFromExile:
            m = castFrom(facts, "rfg");
            break;
        case ManaRestriction::Prop::CastFromHand:
            m = castFrom(facts, "hand");
            break;
        case ManaRestriction::Prop::Flashback:
            // Flashback is cast from a graveyard; with the keyword printed it is that cast, else it may be granted.
            m = castFrom(facts, "grave");
            if (m == Match::Yes) {
                m = facts.keywordsKnown && hasKeyword(facts.keywords, QStringLiteral("Flashback")) ? Match::Yes
                                                                                                   : Match::Unknown;
            }
            break;
        case ManaRestriction::Prop::ThreeColors:
            m = !facts.colorsKnown ? Match::Unknown : facts.colors.size() == 3 ? Match::Yes : Match::No;
            break;
        case ManaRestriction::Prop::Devoid:
            m = !facts.keywordsKnown                                   ? Match::Unknown
                : hasKeyword(facts.keywords, QStringLiteral("Devoid")) ? Match::Yes
                                                                       : Match::No;
            break;
    }
    return prop.negated ? detail::negateMatch(m) : m;
}

Match propMatch(const ManaRestriction::Prop &prop, const SpendPurpose &purpose)
{
    const CardFacts &facts = purpose.facts;
    switch (prop.kind) {
        case ManaRestriction::Prop::Battlefield:
            return purpose.onBattlefield ? Match::Yes : Match::No;
        case ManaRestriction::Prop::ExtraType: {
            const Match m = extraTypeMatch(facts, prop.name);
            if (!prop.negated || m == Match::Unknown) {
                return m;
            }
            return m == Match::Yes ? Match::No : Match::Yes;
        }
        case ManaRestriction::Prop::ChosenType:
            if (!facts.sourceChosenKnown || facts.coldData().sourceChosenType.isEmpty()) {
                return Match::Unknown;
            }
            break;
        case ManaRestriction::Prop::ChosenColor:
            if (!facts.sourceChosenKnown || facts.coldData().sourceChosenColor.isEmpty()) {
                return Match::Unknown;
            }
            break;
        case ManaRestriction::Prop::Fact:
            return factMatch(prop, purpose);
        case ManaRestriction::Prop::Selector:
            break;
    }
    return prop.selector.matches(facts);
}

/// A purpose the server says what it is: a spell, an ability or a special action. Other is not said.
bool purposeKnown(const SpendPurpose &purpose)
{
    return purpose.kind != SpendPurpose::Other;
}

Match bareMatch(ManaRestriction::Bare bare, const SpendPurpose &purpose)
{
    const bool isSpell = purpose.kind == SpendPurpose::Spell;
    if (!purposeKnown(purpose)) {
        return Match::Unknown; // a payment that does not say what it is is not judged
    }
    const CardFacts &facts = purpose.facts;
    switch (bare) {
        case ManaRestriction::NonSpell:
            return isSpell ? Match::No : Match::Yes;
        case ManaRestriction::CostContainsX:
            return !purpose.costKnown ? Match::Unknown : purpose.costHasX ? Match::Yes : Match::No;
        case ManaRestriction::CostContainsC:
            return !purpose.costColorlessKnown ? Match::Unknown : purpose.costHasColorless ? Match::Yes : Match::No;
        case ManaRestriction::CantCastSpellFromHand:
            return isSpell ? detail::negateMatch(castFrom(facts, "hand")) : Match::Yes;
        case ManaRestriction::CantCastNonArtifactSpells:
            // Everything but a nonartifact spell: an artifact spell and any ability are fine.
            return isSpell ? ValidSelector::parse(QStringLiteral("Card.Artifact")).matches(facts) : Match::Yes;
        case ManaRestriction::NoBare:
            break;
    }
    return Match::Unknown;
}

Match termMatch(const ManaRestriction::Term &term, const SpendPurpose &purpose)
{
    if (!term.readable) {
        return Match::Unknown;
    }
    if (term.bare != ManaRestriction::NoBare) {
        return bareMatch(term.bare, purpose);
    }
    if (term.staticKind != ManaRestriction::NoStatic) {
        if (!purposeKnown(purpose)) {
            return Match::Unknown;
        }
        Match result = Match::No;
        switch (term.staticKind) {
            case ManaRestriction::IsTurnFaceUp:
                result = purpose.kind == SpendPurpose::TurnFaceUp ? Match::Yes : Match::No;
                break;
            case ManaRestriction::MorphUp:
                // Morph only: a disguise (or a keyword the server does not say) is not claimed either way.
                result = purpose.kind != SpendPurpose::TurnFaceUp          ? Match::No
                         : purpose.turnUpKeyword == QLatin1String("Morph") ? Match::Yes
                                                                           : Match::Unknown;
                break;
            case ManaRestriction::Foretelling:
                result = purpose.kind == SpendPurpose::Foretell ? Match::Yes : Match::No;
                break;
            case ManaRestriction::NoStatic:
                break;
        }
        if (result == Match::No) {
            return result;
        }
        for (const ManaRestriction::Prop &prop : term.props) {
            result = both(result, propMatch(prop, purpose));
        }
        return result;
    }
    const bool fits = term.isSpell ? purpose.kind == SpendPurpose::Spell : purpose.kind == SpendPurpose::Ability;
    if (!fits) {
        // A spell and an ability are told apart, and a special action (turn face up, foretell) is neither (CR 116).
        return purposeKnown(purpose) ? Match::No : Match::Unknown;
    }
    Match result = Match::Yes;
    for (const ManaRestriction::Prop &prop : term.props) {
        result = both(result, propMatch(prop, purpose));
    }
    return result;
}

/// A spell fact named by a `Spell.` property: `Kicked`, `hasXCost`, `!hasXCost`, `nonColorless`, ... Sets @p negated.
std::optional<ManaRestriction::Prop::FactId> factOf(const QString &name, bool &negated)
{
    using P = ManaRestriction::Prop;
    static const QHash<QString, P::FactId> facts = {
        {"Kicked", P::Kicked},
        {"hasXCost", P::HasXCost},
        {"Colorless", P::Colorless},
        {"wasCastFromYourGraveyard", P::CastFromGraveyard},
        {"wasCastFromGraveyard", P::CastFromGraveyard},
        {"wasCastFromExile", P::CastFromExile},
        {"wasCastFromYourHand", P::CastFromHand},
        {"withFlashback", P::Flashback},
        {"numColorsEQ3", P::ThreeColors},
        {"withDevoid", P::Devoid},
    };
    negated = false;
    QString key = name;
    if (key.startsWith(QLatin1Char('!'))) {
        negated = true;
        key = key.mid(1);
    } else if (key == QLatin1String("nonColorless")) {
        negated = true;
        key = QStringLiteral("Colorless");
    }
    const auto it = facts.constFind(key);
    if (it == facts.constEnd()) {
        negated = false;
        return std::nullopt;
    }
    return it.value();
}

/// The words for one term, or an empty string when it is not a plain type / not-type / cmcGE / spell-fact term.
QString describeTerm(const ManaRestriction::Term &term)
{
    if (!term.readable) {
        return {};
    }
    switch (term.bare) {
        case ManaRestriction::CostContainsX:
            return QStringLiteral("a cost that contains {X}");
        case ManaRestriction::CostContainsC:
            return QStringLiteral("a cost that contains {C}");
        case ManaRestriction::CantCastSpellFromHand:
            return QStringLiteral("anything except a spell cast from hand");
        case ManaRestriction::CantCastNonArtifactSpells:
            return QStringLiteral("anything except a nonartifact spell");
        case ManaRestriction::NonSpell:
            return QStringLiteral("anything but a spell");
        case ManaRestriction::NoBare:
            break;
    }
    if (term.staticKind != ManaRestriction::NoStatic) {
        bool creature = false;
        for (const ManaRestriction::Prop &prop : term.props) {
            if (prop.kind != ManaRestriction::Prop::Selector || prop.negated ||
                prop.name != QLatin1String("Creature")) {
                return {};
            }
            creature = true;
        }
        switch (term.staticKind) {
            case ManaRestriction::IsTurnFaceUp:
                return creature ? QStringLiteral("turning a creature face up")
                                : QStringLiteral("turning a permanent face up");
            case ManaRestriction::MorphUp:
                return creature ? QString() : QStringLiteral("turning a morph face up");
            case ManaRestriction::Foretelling:
                return creature ? QString() : QStringLiteral("foretelling a card");
            case ManaRestriction::NoStatic:
                break;
        }
        return {};
    }
    if (!term.isSpell) {
        return {};
    }
    QStringList adjectives, nots, types, endings;
    static const QRegularExpression cmcGE(QStringLiteral("^cmcGE([0-9]+)$"));
    for (const ManaRestriction::Prop &prop : term.props) {
        if (prop.kind == ManaRestriction::Prop::Fact) {
            using P = ManaRestriction::Prop;
            switch (prop.fact) {
                case P::Kicked:
                    if (prop.negated) {
                        return {};
                    }
                    adjectives << QStringLiteral("kicked");
                    break;
                case P::HasXCost:
                    endings << (prop.negated ? QStringLiteral("without X in their cost")
                                             : QStringLiteral("with X in their cost"));
                    break;
                case P::Colorless:
                    adjectives << (prop.negated ? QStringLiteral("colored") : QStringLiteral("colorless"));
                    break;
                case P::CastFromGraveyard:
                    endings << (prop.negated ? QStringLiteral("not cast from your graveyard")
                                             : QStringLiteral("cast from your graveyard"));
                    break;
                case P::CastFromExile:
                    endings << (prop.negated ? QStringLiteral("not cast from exile")
                                             : QStringLiteral("cast from exile"));
                    break;
                case P::CastFromHand:
                    endings << (prop.negated ? QStringLiteral("not cast from your hand")
                                             : QStringLiteral("cast from your hand"));
                    break;
                case P::Flashback:
                    if (prop.negated) {
                        return {};
                    }
                    endings << QStringLiteral("cast with flashback");
                    break;
                case P::ThreeColors:
                    endings << (prop.negated ? QStringLiteral("that are not exactly three colors")
                                             : QStringLiteral("that are exactly three colors"));
                    break;
                case P::Devoid:
                    adjectives << (prop.negated ? QStringLiteral("non-devoid") : QStringLiteral("devoid"));
                    break;
            }
        } else if (prop.kind == ManaRestriction::Prop::Selector || prop.kind == ManaRestriction::Prop::ExtraType) {
            const QRegularExpressionMatch m = cmcGE.match(prop.name);
            if (m.hasMatch()) {
                if (!endings.filter(QStringLiteral("mana value")).isEmpty()) {
                    return {};
                }
                endings << QStringLiteral("with mana value %1 or more").arg(m.captured(1));
                continue;
            }
            const QString word = prop.negated ? prop.name.mid(3) : prop.name;
            if (word.isEmpty() || !word.at(0).isUpper() || prop.name.contains(QLatin1Char(' '))) {
                return {};
            }
            const QString shown = cardTypeWords().contains(word) ? word.toLower() : word;
            (prop.negated ? nots : types) << shown;
        } else {
            return {};
        }
    }
    QStringList words = adjectives;
    for (const QString &n : nots) {
        words << QStringLiteral("non") + n;
    }
    words << types;
    QString out = words.isEmpty() ? QStringLiteral("spells") : words.join(QLatin1Char(' ')) + QStringLiteral(" spells");
    if (!endings.isEmpty()) {
        out += QLatin1Char(' ') + endings.join(QStringLiteral(" and "));
    }
    return out;
}

} // namespace

static ManaRestriction::Bare bareOf(const QString &word)
{
    static const QHash<QString, ManaRestriction::Bare> words = {
        {"CostContainsX", ManaRestriction::CostContainsX},
        {"CostContainsC", ManaRestriction::CostContainsC},
        {"CantCastSpellFromHand", ManaRestriction::CantCastSpellFromHand},
        {"CantCastNonArtifactSpells", ManaRestriction::CantCastNonArtifactSpells},
        {"nonSpell", ManaRestriction::NonSpell},
    };
    return words.value(word, ManaRestriction::NoBare);
}

ManaRestriction ManaRestriction::parse(const QString &text)
{
    ManaRestriction out;
    out.raw = text.trimmed();
    out.readable = !out.raw.isEmpty();
    for (const QString &piece : out.raw.split(QLatin1Char(','))) {
        Term term;
        term.raw = piece.trimmed();
        if (const Bare bare = bareOf(term.raw); bare != NoBare) {
            term.bare = bare;
            term.readable = true;
            out.terms.append(term);
            continue;
        }
        const int dot = term.raw.indexOf(QLatin1Char('.'));
        const QString head = dot < 0 ? term.raw : term.raw.left(dot);
        term.isSpell = head == QLatin1String("Spell");
        bool ok = term.isSpell || head == QLatin1String("Activated");
        QStringList names = dot < 0 ? QStringList() : term.raw.mid(dot + 1).split(QLatin1Char('+'));
        if (head == QLatin1String("Static")) {
            // A special action. The first word says which; the rest are properties of the card as usual.
            // Other `Static.` words (ManifestUp, Equip, ...) stay unreadable: the server does not say which ability.
            static const QHash<QString, ManaRestriction::StaticKind> kinds = {
                {"isTurnFaceUp", ManaRestriction::IsTurnFaceUp},
                {"MorphUp", ManaRestriction::MorphUp},
                {"Foretelling", ManaRestriction::Foretelling},
            };
            const QString first = names.isEmpty() ? QString() : names.takeFirst();
            term.staticKind = kinds.value(first, ManaRestriction::NoStatic);
            ok = term.staticKind != ManaRestriction::NoStatic;
        }
        static const QRegularExpression cmcShape(QStringLiteral("^cmc(GE|LE|EQ|LT|GT)[0-9]+$"));
        for (const QString &name : names) {
            Prop prop;
            prop.name = name;
            bool negatedFact = false;
            const std::optional<Prop::FactId> fact = factOf(name, negatedFact);
            if (fact && term.isSpell) {
                prop.kind = Prop::Fact;
                prop.fact = *fact;
                prop.negated = negatedFact;
            } else if (name == QLatin1String("inZoneBattlefield")) {
                prop.kind = Prop::Battlefield;
                ok = ok && !term.isSpell; // a spell is never on the battlefield: not understood
            } else if (name == QLatin1String("ChosenType")) {
                prop.kind = Prop::ChosenType;
            } else if (name == QLatin1String("ChosenColor")) {
                prop.kind = Prop::ChosenColor;
            } else {
                prop.negated = name.startsWith(QLatin1String("non")) && name.size() > 3;
                const QString word = prop.negated ? name.mid(3) : name;
                if (extraTypeWords().contains(word)) {
                    prop.kind = Prop::ExtraType;
                } else if (cmcShape.match(name).hasMatch()) {
                    prop.negated = false;
                } else if (word != QLatin1String("Outlaw") && !isTypeOnly(name, prop.negated, word)) {
                    ok = false;
                }
            }
            if (prop.kind != Prop::Battlefield && prop.kind != Prop::ExtraType && prop.kind != Prop::Fact) {
                prop.selector = ValidSelector::parse(QStringLiteral("Card.") + name);
                ok = ok && prop.selector.isSupported();
            }
            term.props.append(prop);
        }
        term.readable = ok;
        out.readable = out.readable && ok;
        out.terms.append(term);
    }
    return out;
}

Match ManaRestriction::allows(const SpendPurpose &purpose) const
{
    Match result = terms.isEmpty() ? Match::Unknown : Match::No;
    for (const Term &term : terms) {
        const Match m = termMatch(term, purpose);
        if (m == Match::Yes) {
            return Match::Yes;
        }
        if (m == Match::Unknown) {
            result = Match::Unknown;
        }
    }
    if (result == Match::Unknown) {
        reportGap(QStringLiteral("mana-restriction:unknown"), raw);
    }
    return result;
}

QString ManaRestriction::describe() const
{
    QStringList parts;
    for (const Term &term : terms) {
        const QString words = describeTerm(term);
        if (words.isEmpty()) {
            return QStringLiteral("\"%1\"").arg(raw);
        }
        parts << words;
    }
    return parts.isEmpty() ? QStringLiteral("\"%1\"").arg(raw) : parts.join(QStringLiteral(" or "));
}

bool ManaLot::sameKind(const ManaLot &other) const
{
    return type == other.type && restriction.text() == other.restriction.text() && sourceName == other.sourceName &&
           chosenType == other.chosenType && chosenColor == other.chosenColor;
}

Match RestrictedMana::lotAllows(const ManaLot &lot, const SpendPurpose &purpose)
{
    SpendPurpose p = purpose;
    p.facts.sourceChosenKnown = true;
    if (!lot.chosenType.isEmpty()) {
        p.facts.mutableCold().sourceChosenType = lot.chosenType;
    }
    if (!lot.chosenColor.isEmpty()) {
        p.facts.mutableCold().sourceChosenColor = lot.chosenColor;
    }
    return lot.restriction.allows(p);
}

int RestrictedMana::total(int type) const
{
    int sum = 0;
    for (const ManaLot &lot : held) {
        if (lot.type == type) {
            sum += lot.count;
        }
    }
    return sum;
}

void RestrictedMana::add(const ManaLot &lot)
{
    if (lot.count <= 0) {
        return;
    }
    for (ManaLot &have : held) {
        if (have.sameKind(lot)) {
            have.count += lot.count;
            return;
        }
    }
    held.append(lot);
}

void RestrictedMana::clamp(int type, int counterValue)
{
    int originExcess = 0;
    for (const ProvenanceLot &lot : origins) {
        originExcess += lot.type == type ? lot.count : 0;
    }
    originExcess -= qMax(0, counterValue);
    for (int i = origins.size() - 1; i >= 0 && originExcess > 0; --i) {
        if (origins[i].type != type) {
            continue;
        }
        const int cut = qMin(originExcess, origins[i].count);
        origins[i].count -= cut;
        originExcess -= cut;
        if (origins[i].count == 0) {
            origins.removeAt(i);
        }
    }
    int excess = total(type) - qMax(0, counterValue);
    for (int i = held.size() - 1; i >= 0 && excess > 0; --i) {
        if (held[i].type != type) {
            continue;
        }
        const int cut = qMin(excess, held[i].count);
        held[i].count -= cut;
        excess -= cut;
        if (held[i].count == 0) {
            held.removeAt(i);
        }
    }
}

ManaPool RestrictedMana::usable(const ManaPool &counters, const SpendPurpose &purpose, bool includeUnknown) const
{
    ManaPool out;
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        const int lotted = total(i);
        out.at(i) = qMax(0, counters.at(i) - lotted);
        for (const ManaLot &lot : held) {
            if (lot.type != i) {
                continue;
            }
            const Match m = lotAllows(lot, purpose);
            if (m == Match::Yes || (m == Match::Unknown && includeUnknown)) {
                // A lot never exceeds the counter.
                out.at(i) += qMin(lot.count, qMax(0, counters.at(i)));
            }
        }
        out.at(i) = qMin(out.at(i), qMax(0, counters.at(i)));
    }
    return out;
}

QList<ManaLot> RestrictedMana::take(const ManaPool &spend, const ManaPool &counters, const SpendPurpose &purpose)
{
    QList<ManaLot> taken;
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        int need = spend.at(i);
        if (need <= 0) {
            continue;
        }
        int freeMana = qMax(0, counters.at(i) - total(i));
        // Passes: matching lots, free mana, unknown lots, non-matching lots.
        for (int pass = 0; pass < 4 && need > 0; ++pass) {
            if (pass == 1) {
                need -= qMin(need, freeMana);
                continue;
            }
            const Match want = pass == 0 ? Match::Yes : pass == 2 ? Match::Unknown : Match::No;
            for (int j = 0; j < held.size() && need > 0; ++j) {
                if (held[j].type != i || lotAllows(held[j], purpose) != want) {
                    continue;
                }
                const int cut = qMin(need, held[j].count);
                ManaLot part = held[j];
                part.count = cut;
                taken.append(part);
                held[j].count -= cut;
                need -= cut;
            }
            for (int j = held.size() - 1; j >= 0; --j) {
                if (held[j].count == 0) {
                    held.removeAt(j);
                }
            }
        }
    }
    return taken;
}

bool RestrictedMana::remove(const QList<ManaLot> &lots)
{
    QList<ManaLot> copy = held;
    for (const ManaLot &lot : lots) {
        int need = lot.count;
        for (ManaLot &have : copy) {
            if (need > 0 && have.sameKind(lot)) {
                const int cut = qMin(need, have.count);
                have.count -= cut;
                need -= cut;
            }
        }
        if (need > 0) {
            return false;
        }
    }
    held.clear();
    for (const ManaLot &lot : copy) {
        if (lot.count > 0) {
            held.append(lot);
        }
    }
    return true;
}

void RestrictedMana::clear()
{
    held.clear();
    origins.clear();
}

void RestrictedMana::addProvenance(const ProvenanceLot &lot)
{
    if (lot.count <= 0) {
        return;
    }
    for (ProvenanceLot &have : origins) {
        if (have.sameKind(lot)) {
            have.count += lot.count;
            return;
        }
    }
    origins.append(lot);
}

void RestrictedMana::removeProvenance(const QList<ProvenanceLot> &lots)
{
    for (const ProvenanceLot &lot : lots) {
        int need = lot.count;
        for (ProvenanceLot &have : origins) {
            if (need > 0 && have.sameKind(lot)) {
                const int cut = qMin(need, have.count);
                have.count -= cut;
                need -= cut;
            }
        }
    }
    for (int i = origins.size() - 1; i >= 0; --i) {
        if (origins[i].count <= 0) {
            origins.removeAt(i);
        }
    }
}

namespace
{
void widen(SpentProvenance &out, const QList<ProvenanceLot> &lots, int used, int pool, int unknown, int type)
{
    // `used` of the pool's `pool` mana of one type are spent, none of them from the exact part. `unknown` of them are
    // of an unknown origin and `lots` hold the rest (some of it may be spent).
    int snowWith = 0;
    for (const ProvenanceLot &lot : lots) {
        snowWith += (lot.facts & ManaOrigin::bitOf(ManaOrigin::SnowIndex)) ? lot.count : 0;
    }
    out.snowLow[type] += qMax(0, used - (pool - snowWith));
    out.snowHigh[type] += qMin(used, snowWith + unknown);
    for (int f = 0; f < ManaOrigin::FactCount; ++f) {
        int with = 0;
        for (const ProvenanceLot &lot : lots) {
            with += (lot.facts & ManaOrigin::bitOf(f)) ? lot.count : 0;
        }
        out.low[f] += qMax(0, used - (pool - with));
        out.high[f] += qMin(used, with + unknown);
    }
    for (const ProvenanceLot &lot : lots) {
        SpentProvenance::Source *entry = nullptr;
        for (SpentProvenance::Source &have : out.sources) {
            if (have.id == lot.sourceId && have.zoneChanges == lot.sourceZoneChanges &&
                have.spentSvar == lot.spentSvar) {
                entry = &have;
            }
        }
        if (!entry) {
            out.sources.append({lot.sourceId, lot.sourceZoneChanges, 0, 0, lot.spentSvar});
            entry = &out.sources.last();
        }
        entry->low += qMax(0, used - (pool - lot.count));
        entry->high += qMin(used, lot.count);
    }
    out.unknownHigh += qMin(used, unknown);
}
} // namespace

QList<ProvenanceLot> RestrictedMana::takeProvenance(const ManaPool &spend,
                                                    const ManaPool &counters,
                                                    const QList<ProvenanceLot> &tapped,
                                                    SpentProvenance &out,
                                                    const std::function<bool(const ProvenanceLot &)> &allowed)
{
    out = SpentProvenance();
    out.known = true;
    QList<ProvenanceLot> taken;
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        int need = spend.at(i);
        if (need <= 0) {
            continue;
        }
        // Mana tapped for this payment is spent first: exact.
        for (const ProvenanceLot &t : tapped) {
            if (t.type != i || need <= 0) {
                continue;
            }
            int cut = 0;
            for (ProvenanceLot &have : origins) {
                if (have.sameKind(t)) {
                    cut = qMin(need, qMin(t.count, have.count));
                    have.count -= cut;
                    break;
                }
            }
            if (cut <= 0) {
                continue;
            }
            ProvenanceLot part = t;
            part.count = cut;
            taken.append(part);
            need -= cut;
            for (int f = 0; f < ManaOrigin::FactCount; ++f) {
                if (t.facts & ManaOrigin::bitOf(f)) {
                    out.low[f] += cut;
                    out.high[f] += cut;
                }
            }
            if (t.facts & ManaOrigin::bitOf(ManaOrigin::SnowIndex)) {
                out.snowLow[i] += cut;
                out.snowHigh[i] += cut;
            }
            SpentProvenance::Source *entry = nullptr;
            for (SpentProvenance::Source &have : out.sources) {
                if (have.id == t.sourceId && have.zoneChanges == t.sourceZoneChanges && have.spentSvar == t.spentSvar) {
                    entry = &have;
                }
            }
            if (!entry) {
                out.sources.append({t.sourceId, t.sourceZoneChanges, 0, 0, t.spentSvar});
                entry = &out.sources.last();
            }
            entry->low += cut;
            entry->high += cut;
        }
        for (int j = origins.size() - 1; j >= 0; --j) {
            if (origins[j].count <= 0) {
                origins.removeAt(j);
            }
        }
        if (need <= 0) {
            continue;
        }
        int exactSpent = spend.at(i) - need;
        int listed = 0;
        for (const ProvenanceLot &lot : origins) {
            listed += lot.type == i && (!allowed || allowed(lot)) ? lot.count : 0;
        }
        // With a source filter only the allowed lots may pay: the mana was validated against them, so it is theirs.
        const int pool = allowed ? listed : qMax(0, counters.at(i) - exactSpent);
        const int unknown = allowed ? 0 : qMax(0, pool - listed);
        QList<ProvenanceLot> before;
        for (const ProvenanceLot &lot : origins) {
            if (lot.type == i && (!allowed || allowed(lot))) {
                before.append(lot);
            }
        }
        widen(out, before, need, qMax(pool, listed), unknown, i);
        // The ledger shrinks in a fixed order: unknown-origin mana first, then the oldest lots (allowed ones only
        // under a source filter).
        int fromLots = qMax(0, need - unknown);
        for (int j = 0; j < origins.size() && fromLots > 0; ++j) {
            if (origins[j].type != i || (allowed && !allowed(origins[j]))) {
                continue;
            }
            const int cut = qMin(fromLots, origins[j].count);
            ProvenanceLot part = origins[j];
            part.count = cut;
            taken.append(part);
            origins[j].count -= cut;
            fromLots -= cut;
        }
        for (int j = origins.size() - 1; j >= 0; --j) {
            if (origins[j].count <= 0) {
                origins.removeAt(j);
            }
        }
    }
    return taken;
}

Match SpentProvenance::atLeastFrom(int fact, int atLeast) const
{
    if (!known || fact < 0 || fact >= ManaOrigin::FactCount) {
        return Match::Unknown;
    }
    if (low[fact] >= atLeast) {
        return Match::Yes;
    }
    return high[fact] < atLeast ? Match::No : Match::Unknown;
}

Match SpentProvenance::atLeastSnowOf(int type, int atLeast) const
{
    if (!known || type < 0 || type >= 6) {
        return Match::Unknown;
    }
    if (snowLow[type] >= atLeast) {
        return Match::Yes;
    }
    return snowHigh[type] < atLeast ? Match::No : Match::Unknown;
}

Match SpentProvenance::atLeastFromSource(int id, int zoneChanges, int atLeast) const
{
    if (!known) {
        return Match::Unknown;
    }
    int lo = 0, hi = 0;
    for (const Source &s : sources) {
        if (s.id == id && s.zoneChanges == zoneChanges) {
            // One host can have an entry per spent-trigger SVar: add them up instead of keeping only the last.
            lo += s.low;
            hi += s.high;
        }
    }
    // Unknown-origin mana (not tapped through the server) could still be this permanent's.
    if (lo >= atLeast) {
        return Match::Yes;
    }
    return hi + unknownHigh < atLeast ? Match::No : Match::Unknown;
}

} // namespace rules

namespace rules
{

SpendSourceRule SpendSourceRule::parse(const QString &validSource, bool invert, const QString &effectZone)
{
    SpendSourceRule rule;
    rule.present = true;
    rule.invert = invert;
    if (effectZone.trimmed() != QLatin1String("All")) {
        // Only a spell's own rule (it works from the hand and the stack) is read: another host's would have to be
        // matched against the spell.
        rule.reasons.append(QStringLiteral("zone:") + effectZone.trimmed());
    }
    if (validSource.trimmed().isEmpty()) {
        rule.reasons.append(QStringLiteral("valid:empty"));
        return rule;
    }
    rule.source = ValidSelector::parse(validSource.trimmed());
    for (const QString &why : rule.source.unsupported) {
        rule.reasons.append(QStringLiteral("valid:") + why);
    }
    return rule;
}

Match SpendSourceRule::allows(const CardFacts &sourceFacts) const
{
    const Match m = source.matches(sourceFacts);
    if (m == Match::Unknown || !invert) {
        return m;
    }
    return m == Match::Yes ? Match::No : Match::Yes;
}

} // namespace rules
