#include "restricted_mana.h"

#include "gap_report.h"

#include <QRegularExpression>
#include <QSet>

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

Match both(Match a, Match b)
{
    if (a == Match::No || b == Match::No) {
        return Match::No;
    }
    return (a == Match::Unknown || b == Match::Unknown) ? Match::Unknown : Match::Yes;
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
            if (!facts.sourceChosenKnown || facts.sourceChosenType.isEmpty()) {
                return Match::Unknown;
            }
            break;
        case ManaRestriction::Prop::ChosenColor:
            if (!facts.sourceChosenKnown || facts.sourceChosenColor.isEmpty()) {
                return Match::Unknown;
            }
            break;
        case ManaRestriction::Prop::Selector:
            break;
    }
    return prop.selector.matches(facts);
}

Match termMatch(const ManaRestriction::Term &term, const SpendPurpose &purpose)
{
    if (!term.readable) {
        return Match::Unknown;
    }
    const bool fits = term.isSpell ? purpose.kind == SpendPurpose::Spell : purpose.kind == SpendPurpose::Ability;
    if (!fits) {
        // Only a spell and an ability are told apart; anything else (or no purpose) is not for this slice to judge.
        const bool known = purpose.kind == SpendPurpose::Spell || purpose.kind == SpendPurpose::Ability;
        return known ? Match::No : Match::Unknown;
    }
    Match result = Match::Yes;
    for (const ManaRestriction::Prop &prop : term.props) {
        result = both(result, propMatch(prop, purpose));
    }
    return result;
}

/// The words for one term, or an empty string when it is not a plain type / not-type / cmcGE term.
QString describeTerm(const ManaRestriction::Term &term)
{
    if (!term.readable || !term.isSpell) {
        return {};
    }
    QStringList nots, types;
    QString cmc;
    static const QRegularExpression cmcGE(QStringLiteral("^cmcGE([0-9]+)$"));
    for (const ManaRestriction::Prop &prop : term.props) {
        if (prop.kind == ManaRestriction::Prop::Selector || prop.kind == ManaRestriction::Prop::ExtraType) {
            const QRegularExpressionMatch m = cmcGE.match(prop.name);
            if (m.hasMatch() && cmc.isEmpty()) {
                cmc = m.captured(1);
                continue;
            }
            if (m.hasMatch()) {
                return {};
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
    QStringList words;
    for (const QString &n : nots) {
        words << QStringLiteral("non") + n;
    }
    words << types;
    QString out = words.isEmpty() ? QStringLiteral("spells") : words.join(QLatin1Char(' ')) + QStringLiteral(" spells");
    if (!cmc.isEmpty()) {
        out += QStringLiteral(" with mana value %1 or more").arg(cmc);
        if (words.isEmpty()) {
            out = QStringLiteral("spells with mana value %1 or more").arg(cmc);
        }
    }
    return out;
}

} // namespace

ManaRestriction ManaRestriction::parse(const QString &text)
{
    ManaRestriction out;
    out.raw = text.trimmed();
    out.readable = !out.raw.isEmpty();
    for (const QString &piece : out.raw.split(QLatin1Char(','))) {
        Term term;
        term.raw = piece.trimmed();
        const int dot = term.raw.indexOf(QLatin1Char('.'));
        const QString head = dot < 0 ? term.raw : term.raw.left(dot);
        term.isSpell = head == QLatin1String("Spell");
        bool ok = term.isSpell || head == QLatin1String("Activated");
        const QStringList names = dot < 0 ? QStringList() : term.raw.mid(dot + 1).split(QLatin1Char('+'));
        static const QRegularExpression cmcShape(QStringLiteral("^cmc(GE|LE|EQ|LT|GT)[0-9]+$"));
        for (const QString &name : names) {
            Prop prop;
            prop.name = name;
            if (name == QLatin1String("inZoneBattlefield")) {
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
                } else if (!isTypeOnly(name, prop.negated, word)) {
                    ok = false;
                }
            }
            if (prop.kind != Prop::Battlefield && prop.kind != Prop::ExtraType) {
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
    p.facts.sourceChosenType = lot.chosenType;
    p.facts.sourceChosenColor = lot.chosenColor;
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
}

} // namespace rules
