// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "cost_payment.h"

#include <QMap>
#include <QSet>
#include <algorithm>
#include <climits>

namespace rules
{

namespace
{

const char kTypeLetters[] = "WUBRGC";

/// One way to read a cost's mana shards once every choice (hybrid side, twobrid, Phyrexian life) is made.
struct Alt
{
    ManaPool fixed;  ///< mana of an exact type
    int generic = 0; ///< mana of any type
    int life = 0;    ///< life paid for Phyrexian shards read as life

    [[nodiscard]] int manaCount() const
    {
        return fixed.total() + generic;
    }
    bool operator==(const Alt &o) const
    {
        return fixed == o.fixed && generic == o.generic && life == o.life;
    }
};

/// The mana a cost asks for: every distinct reading of its shards.
struct ManaNeeds
{
    QList<Alt> alts{Alt()};
    bool valid = true; ///< false when a shard names a type outside `WUBRGC`
    /// The `{S}` symbols: any mana pays one here (the pool does not know its source), so each reading counts them in
    /// its generic mana, but they are not generic: Delve and Improvise can't pay them (CR 107.4h).
    int snow = 0;

    /// Folds one shard's options in: every reading so far crossed with every option.
    void apply(const QList<Alt> &options)
    {
        QList<Alt> next;
        for (const Alt &base : std::as_const(alts)) {
            for (const Alt &opt : options) {
                Alt a = base;
                for (int i = 0; i < ManaPool::TypeCount; ++i) {
                    a.fixed.at(i) += opt.fixed.at(i);
                }
                a.generic += opt.generic;
                a.life += opt.life;
                if (!next.contains(a)) {
                    next.append(a);
                }
            }
        }
        alts = next;
    }
};

QList<Alt> colorOptions(const QString &colors, bool &valid)
{
    QList<Alt> options;
    for (const QChar c : colors) {
        const int i = ManaPool::indexOf(c);
        if (i < 0) {
            valid = false;
            continue;
        }
        Alt a;
        a.fixed.at(i) = 1;
        options.append(a);
    }
    return options;
}

ManaNeeds needsOf(const ManaCost &mana, int minimumMana = 0, int genericPaid = 0)
{
    ManaNeeds needs;
    for (const ManaShard &s : mana.shards) {
        switch (s.kind) {
            case ManaShard::Generic: {
                Alt a;
                a.generic = s.generic;
                needs.apply({a});
                break;
            }
            case ManaShard::Colored:
            case ManaShard::Colorless: {
                const QList<Alt> options = colorOptions(s.colors.left(1), needs.valid);
                if (options.isEmpty()) {
                    needs.valid = false;
                } else {
                    needs.apply(options);
                }
                break;
            }
            case ManaShard::Hybrid: {
                // `WU`, `CW`: one mana of either type (a shard of more than two types is not a printed one)
                QList<Alt> options = colorOptions(s.colors, needs.valid);
                if (s.colors.size() != 2 || options.isEmpty()) {
                    needs.valid = false;
                } else {
                    needs.apply(options);
                }
                break;
            }
            case ManaShard::TwoBrid: {
                // `2W`: two mana of any type, or one of the colour
                QList<Alt> options = colorOptions(s.colors, needs.valid);
                Alt two;
                two.generic = s.generic;
                options.append(two);
                needs.apply(options);
                break;
            }
            case ManaShard::Phyrexian: {
                // `WP`, `WUP`: one mana of the colour (either colour), or 2 life
                QList<Alt> options = colorOptions(s.colors, needs.valid);
                Alt life;
                life.life = 2;
                options.append(life);
                needs.apply(options);
                break;
            }
            case ManaShard::Snow: {
                Alt a;
                a.generic = 1;
                ++needs.snow;
                needs.apply({a});
                break;
            }
            default:
                needs.valid = false; // X: Unsupported before we get here
                break;
        }
    }
    if (minimumMana > 0) {
        // A SetCost floor applies after the payer picked how to read each shard (CR 601.2f), so a reading that pays
        // life for Phyrexian shards still has to pay the floor in mana.
        QList<Alt> raised;
        for (Alt a : std::as_const(needs.alts)) {
            a.generic += qMax(0, minimumMana - a.manaCount());
            if (!raised.contains(a)) {
                raised.append(a);
            }
        }
        needs.alts = raised;
    }
    if (genericPaid > 0) {
        QList<Alt> left;
        for (Alt a : std::as_const(needs.alts)) {
            a.generic -= genericPaid;
            if (a.generic >= needs.snow && !left.contains(a)) {
                left.append(a);
            }
        }
        needs.alts = left;
    }
    return needs;
}

/// Why v1 can't pay @p cost: `Cost::unsupportedReasons()`, plus `cost:no-cost` and `cost:unknown` for
/// `no cost` and mana that did not parse.
QStringList unsupportedOf(const Cost &cost, bool allowRollDice)
{
    if (cost.mana.noCost) {
        return {QStringLiteral("cost:no-cost")};
    }
    // One die at most: CostPayer rolls a single `RollDice<1/SIDES/NAME>` part, and only for an activated ability.
    const qsizetype dice =
        std::count_if(cost.parts.begin(), cost.parts.end(), [](const CostPart &p) { return p.isRollDice(); });
    QStringList reasons = cost.unsupportedReasons(allowRollDice && dice <= 1);
    // needsOf() is only trusted once the shard kinds are all v1 ones (X already has a reason).
    if (reasons.isEmpty() && (!cost.mana.valid || !needsOf(cost.mana).valid)) {
        reasons.append(QStringLiteral("cost:unknown"));
    }
    return reasons;
}

int lifeOf(const Cost &cost)
{
    int life = 0;
    for (const CostPart &p : cost.parts) {
        if (p.kind == QLatin1String("PayLife") && !p.amountIsX) {
            life += p.amount;
        }
    }
    return life;
}

/// How many of @p units literal (convoked) units of @p type may pay a fixed pip of that type. The one place for the
/// {C} rule: a {C} pip is paid only with colourless mana (CR 107.4c), and a convoked creature is tapped instead of
/// paying mana (CR 702.51a), so a colourless creature's {C} unit pays generic only. Any other unit pays its own colour.
int literalPaysFixed(int type, int units)
{
    return type == ManaPool::indexOf(QLatin1Char('C')) ? 0 : units;
}

/// The part of @p spend that can pay a fixed @p type pip when no conversion is in play: the mana itself, plus the
/// literal units that literalPaysFixed lets pay it. @p pool is what @p spend was taken from: a spend of fewer units
/// than the pool holds takes the real units first, so only the literal units it cannot avoid count as literal. The
/// planner (spend = whole pool) and checkPayment (spend = the payment) both read it here, so they agree.
int fixedSupply(int type, const ManaPool &spend, const ManaPool &pool, const ManaConversion &conversion)
{
    const int own = spend.at(type);
    const int literalInPool = qBound(0, conversion.literal.at(type), qMax(0, pool.at(type)));
    const int real = qMax(0, pool.at(type)) - literalInPool;
    const int literal = qBound(0, own - real, literalInPool);
    return own - literal + literalPaysFixed(type, literal);
}

/// What @p alt still asks for once the literal part of @p spend (convoked creatures) has paid its own colour (as far as
/// literalPaysFixed allows) first and generic mana after; @p spend is left with the mana. A literal unit with nothing
/// to pay stays out of both. @p spend was taken from @p pool; as in fixedSupply a spend of fewer units than the pool
/// holds takes the real units first, so only the literal units it cannot avoid count as literal here.
Alt takeLiteral(Alt alt, ManaPool &spend, const ManaPool &literal, const ManaPool &pool, ManaPool &used)
{
    ManaPool here;
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        const int literalInPool = qBound(0, literal.at(i), qMax(0, pool.at(i)));
        const int real = qMax(0, pool.at(i)) - literalInPool;
        here.at(i) = qBound(0, spend.at(i) - real, literalInPool);
        const int own = qMin(literalPaysFixed(i, here.at(i)), alt.fixed.at(i));
        alt.fixed.at(i) -= own;
        spend.at(i) -= here.at(i);
        used.at(i) = own;
    }
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        const int more = qMin(here.at(i) - used.at(i), alt.generic);
        if (more > 0) {
            used.at(i) += more;
            alt.generic -= more;
        }
    }
    return alt;
}

constexpr int kTypeSets = 1 << ManaPool::TypeCount;

/// How much of @p pool may pay some type in the set @p types.
int supplyFor(const ManaPool &pool, int types, const ManaConversion &conversion)
{
    int supply = 0;
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        supply += (conversion.payableTypes(i) & types) != 0 ? pool.at(i) : 0;
    }
    return supply;
}

int needOf(const ManaPool &fixed, int types)
{
    int need = 0;
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        need += (types & (1 << i)) != 0 ? fixed.at(i) : 0;
    }
    return need;
}

/// The mana @p pool can't come up with for @p alt: 0 when it pays it (Hall's condition over every set of types).
/// @p missing names the types short, or generic.
int shortBy(const Alt &alt, const ManaPool &pool, const ManaConversion &conversion, QStringList *missing = nullptr)
{
    int worst = 0;
    int worstTypes = 0;
    for (int types = 1; types < kTypeSets; ++types) {
        const int gap = needOf(alt.fixed, types) - supplyFor(pool, types, conversion);
        if (gap > worst) {
            worst = gap;
            worstTypes = types;
        }
    }
    const int total = alt.manaCount() - pool.total();
    if (missing) {
        for (int i = 0; i < ManaPool::TypeCount; ++i) {
            if ((worstTypes & (1 << i)) != 0 && alt.fixed.at(i) > 0) {
                missing->append(QStringLiteral("short:") + ManaPool::letter(i));
            }
        }
        if (total > worst) {
            missing->append(QStringLiteral("short:generic"));
        }
    }
    return qMax(worst, total);
}

/// Every way to pay @p alt in full from @p pool is one way: that one. Nothing when there are more (or none).
std::optional<ManaPool> onlySpend(const Alt &alt, const ManaPool &pool, const ManaConversion &conversion)
{
    // Drop what isn't needed, type by type, as long as the rest still pays; what is left is one minimal payment.
    ManaPool spend = pool;
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        int slack = qMin(spend.at(i), spend.total() - alt.manaCount());
        for (int types = 1; types < kTypeSets; ++types) {
            if ((conversion.payableTypes(i) & types) != 0) {
                slack = qMin(slack, supplyFor(spend, types, conversion) - needOf(alt.fixed, types));
            }
        }
        spend.at(i) -= qMax(0, slack);
    }
    // Any other payment can be reached by trading one mana at a time, so it is the only one when no trade works.
    for (int out = 0; out < ManaPool::TypeCount; ++out) {
        for (int in = 0; in < ManaPool::TypeCount; ++in) {
            if (out == in || spend.at(out) == 0 || spend.at(in) >= pool.at(in)) {
                continue;
            }
            ManaPool other = spend;
            other.at(out) -= 1;
            other.at(in) += 1;
            if (shortBy(alt, other, conversion) == 0) {
                return std::nullopt;
            }
        }
    }
    return spend;
}

/// The type a `ManaConversion$` word names, or -1.
int typeNamed(const QString &word)
{
    static const QStringList names = {QStringLiteral("White"), QStringLiteral("Blue"),  QStringLiteral("Black"),
                                      QStringLiteral("Red"),   QStringLiteral("Green"), QStringLiteral("C")};
    return word == QLatin1String("Colorless") ? ManaPool::TypeCount - 1 : static_cast<int>(names.indexOf(word));
}

ManaPool nonNegative(const ManaPool &pool)
{
    ManaPool p = pool;
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        p.at(i) = qMax(0, p.at(i));
    }
    return p;
}

} // namespace

QChar ManaPool::letter(int index)
{
    return index >= 0 && index < TypeCount ? QLatin1Char(kTypeLetters[index]) : QChar();
}

int ManaPool::indexOf(QChar letter)
{
    for (int i = 0; i < TypeCount; ++i) {
        if (letter == QLatin1Char(kTypeLetters[i])) {
            return i;
        }
    }
    return -1;
}

int ManaPool::at(int index) const
{
    switch (index) {
        case 0:
            return w;
        case 1:
            return u;
        case 2:
            return b;
        case 3:
            return r;
        case 4:
            return g;
        default:
            return c;
    }
}

int &ManaPool::at(int index)
{
    switch (index) {
        case 0:
            return w;
        case 1:
            return u;
        case 2:
            return b;
        case 3:
            return r;
        case 4:
            return g;
        default:
            return c;
    }
}

void ManaConversion::allowAnyColor()
{
    for (int &types : also) {
        types |= (1 << (ManaPool::TypeCount - 1)) - 1;
    }
}

void ManaConversion::allowAnyType()
{
    for (int &types : also) {
        types |= kTypeSets - 1;
    }
}

void ManaConversion::merge(const ManaConversion &other)
{
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        also[i] |= other.also[i];
        if (other.only[i] != 0) {
            restrictTo(i, other.only[i]);
        }
        literal.at(i) += other.literal.at(i);
    }
}

bool ManaConversion::isIdentity() const
{
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        if ((also[i] & ~(1 << i)) != 0 || only[i] != 0) {
            return false;
        }
    }
    return true;
}

std::optional<ManaConversion> ManaConversion::parse(const QString &text)
{
    ManaConversion result;
    const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const auto typesNamed = [](const QString &word) -> QList<int> {
        // `AnyType` is every type; `nonWhite` is every type but White; else the one named type.
        if (word == QLatin1String("AnyType")) {
            QList<int> all;
            for (int i = 0; i < ManaPool::TypeCount; ++i) {
                all.append(i);
            }
            return all;
        }
        if (word.startsWith(QLatin1String("non")) && typeNamed(word.mid(3)) >= 0) {
            const int except = typeNamed(word.mid(3));
            QList<int> rest;
            for (int i = 0; i < ManaPool::TypeCount; ++i) {
                if (i != except) {
                    rest.append(i);
                }
            }
            return rest;
        }
        const int one = typeNamed(word);
        return one >= 0 ? QList<int>{one} : QList<int>{};
    };
    for (const QString &word : words) {
        const bool takesAway = word.contains(QLatin1String("<-"));
        const QStringList sides = word.split(takesAway ? QStringLiteral("<-") : QStringLiteral("->"));
        if (sides.size() != 2) {
            return std::nullopt;
        }
        const QList<int> fromTypes = typesNamed(sides[0]);
        if (fromTypes.isEmpty()) {
            return std::nullopt;
        }
        int toMask = 0;
        if (sides[1] == QLatin1String("AnyColor")) {
            toMask = (1 << (ManaPool::TypeCount - 1)) - 1;
        } else if (sides[1] == QLatin1String("AnyType")) {
            toMask = (1 << ManaPool::TypeCount) - 1;
        } else if (const int to = typeNamed(sides[1]); to >= 0) {
            toMask = 1 << to;
        } else {
            return std::nullopt;
        }
        for (const int i : fromTypes) {
            if (takesAway) {
                result.restrictTo(i, toMask); // "only as though it were X"
            } else if (toMask == 1) {
                result.allow(i, typeNamed(sides[1]));
            } else {
                for (int j = 0; j < ManaPool::TypeCount; ++j) {
                    if ((toMask & (1 << j)) != 0) {
                        result.allow(i, j);
                    }
                }
            }
        }
    }
    if (words.isEmpty()) {
        return std::nullopt;
    }
    return result;
}

QString ManaPool::toString() const
{
    QStringList parts;
    for (int i = 0; i < TypeCount; ++i) {
        if (at(i) != 0) {
            parts.append(QString::number(at(i)) + letter(i));
        }
    }
    return parts.isEmpty() ? QStringLiteral("0") : parts.join(QLatin1Char(' '));
}

bool ManaPool::operator==(const ManaPool &other) const
{
    return w == other.w && u == other.u && b == other.b && r == other.r && g == other.g && c == other.c;
}

int mostGenericOwed(const Cost &effectiveCost)
{
    int most = 0;
    const ManaNeeds needs = needsOf(effectiveCost.mana, effectiveCost.minimumMana, effectiveCost.genericPaid);
    for (const Alt &alt : needs.alts) {
        most = qMax(most, alt.generic - needs.snow);
    }
    return most;
}

PaymentPlan planPayment(const Cost &cost,
                        const ManaPool &pool,
                        int commanderTax,
                        const QList<CostModifier> &modifiers,
                        const ManaConversion &conversion,
                        bool allowRollDice)
{
    PaymentPlan plan;
    Cost effective = cost;
    if (commanderTax > 0 && !effective.mana.noCost) {
        ManaShard tax;
        tax.kind = ManaShard::Generic;
        tax.generic = commanderTax;
        tax.text = QString::number(commanderTax);
        effective.mana.shards.append(tax);
        effective.empty = false;
    }
    if (!modifiers.isEmpty()) {
        effective = applyCostModifiers(effective, modifiers);
    }
    plan.effectiveCost = effective;
    plan.needsTap = effective.tap;

    plan.reasons = unsupportedOf(effective, allowRollDice);
    if (!plan.reasons.isEmpty()) {
        plan.status = PaymentPlan::Unsupported;
        return plan;
    }
    plan.payment.life = lifeOf(effective);

    const ManaNeeds needs = needsOf(effective.mana, effective.minimumMana, effective.genericPaid);
    if (needs.snow > 0) {
        plan.notes.append(QStringLiteral("{S} must be paid with mana from a snow source; the server does not track "
                                         "where mana came from, so pay it from one"));
    }
    const int baseLife = plan.payment.life;
    const ManaPool available = nonNegative(pool);
    QList<PaymentChoice> spends;
    bool ambiguous = false;
    int bestShortfall = INT_MAX;
    QStringList bestReasons;
    const bool converts = !conversion.isIdentity();
    for (const Alt &printed : needs.alts) {
        if (!converts) {
            break;
        }
        // Pay with mana that counts as other types: the same question, asked of what each type may pay.
        ManaPool mana = available;
        ManaPool literal;
        const Alt alt = takeLiteral(printed, mana, conversion.literal, available, literal);
        QStringList missing;
        const int shortfall = shortBy(alt, mana, conversion, &missing);
        if (shortfall > 0) {
            if (shortfall < bestShortfall) {
                bestShortfall = shortfall;
                bestReasons = missing;
            }
            continue;
        }
        const std::optional<ManaPool> only = onlySpend(alt, mana, conversion);
        if (!only) {
            ambiguous = true;
            continue;
        }
        PaymentChoice choice;
        choice.spend = *only;
        choice.life = baseLife + alt.life;
        for (int i = 0; i < ManaPool::TypeCount; ++i) {
            choice.spend.at(i) += literal.at(i);
        }
        const bool known = std::any_of(spends.cbegin(), spends.cend(), [&choice](const PaymentChoice &c) {
            return c.spend == choice.spend && c.life == choice.life;
        });
        if (!known) {
            spends.append(choice);
        }
    }
    for (const Alt &alt : needs.alts) {
        if (converts) {
            break;
        }
        const ManaPool &fixed = alt.fixed;
        ManaPool rest;
        int shortfall = 0;
        QStringList missing;
        for (int i = 0; i < ManaPool::TypeCount; ++i) {
            const int deficit = fixed.at(i) - fixedSupply(i, available, available, conversion);
            if (deficit > 0) {
                shortfall += deficit;
                missing.append(QStringLiteral("short:") + ManaPool::letter(i));
            }
            rest.at(i) = qMax(0, available.at(i) - fixed.at(i));
        }
        if (alt.generic > rest.total()) {
            shortfall += alt.generic - rest.total();
            missing.append(QStringLiteral("short:generic"));
        }
        if (shortfall > 0) {
            if (shortfall < bestShortfall) {
                bestShortfall = shortfall;
                bestReasons = missing;
            }
            continue;
        }
        PaymentChoice choice;
        choice.spend = fixed;
        choice.life = baseLife + alt.life;
        if (alt.generic > 0) {
            int typesLeft = 0;
            int onlyType = -1;
            for (int i = 0; i < ManaPool::TypeCount; ++i) {
                if (rest.at(i) > 0) {
                    ++typesLeft;
                    onlyType = i;
                }
            }
            if (rest.total() == alt.generic) {
                for (int i = 0; i < ManaPool::TypeCount; ++i) {
                    choice.spend.at(i) += rest.at(i);
                }
            } else if (typesLeft == 1) {
                choice.spend.at(onlyType) += alt.generic;
            } else {
                ambiguous = true;
                continue;
            }
        }
        bool known = false;
        for (const PaymentChoice &c : std::as_const(spends)) {
            known = known || (c.spend == choice.spend && c.life == choice.life);
        }
        if (!known) {
            spends.append(choice);
        }
    }

    if (spends.isEmpty() && !ambiguous) {
        plan.status = PaymentPlan::Insufficient;
        plan.shortfall = bestShortfall;
        plan.reasons = bestReasons;
    } else if (!ambiguous && spends.size() == 1 && spends.first().life == baseLife) {
        // Paying life for a Phyrexian shard is never done for the caster: even the only payable way is theirs to pick.
        plan.status = PaymentPlan::Forced;
        plan.payment = spends.first();
    } else {
        plan.status = PaymentPlan::NeedsChoice;
    }
    return plan;
}

QString checkPayment(const Cost &effectiveCost,
                     const ManaPool &pool,
                     const PaymentChoice &chosen,
                     const ManaConversion &conversion,
                     bool allowRollDice)
{
    const QStringList unsupported = unsupportedOf(effectiveCost, allowRollDice);
    if (!unsupported.isEmpty()) {
        return QStringLiteral("cost is not payable automatically (%1)").arg(unsupported.join(QStringLiteral(", ")));
    }
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        if (chosen.spend.at(i) < 0) {
            return QStringLiteral("negative %1 mana").arg(ManaPool::letter(i));
        }
        if (chosen.spend.at(i) > qMax(0, pool.at(i))) {
            return QStringLiteral("not in pool: pays %1 %2, pool has %3")
                .arg(chosen.spend.at(i))
                .arg(ManaPool::letter(i))
                .arg(qMax(0, pool.at(i)));
        }
    }
    if (chosen.life < 0) {
        return QStringLiteral("negative life payment");
    }

    const ManaNeeds needs = needsOf(effectiveCost.mana, effectiveCost.minimumMana, effectiveCost.genericPaid);
    const int paid = chosen.spend.total();
    // The readings that take exactly the mana paid; if none does, report against the nearest.
    QList<Alt> sameCount;
    int nearest = -1;
    for (const Alt &alt : needs.alts) {
        if (alt.manaCount() == paid) {
            sameCount.append(alt);
        } else if (nearest < 0 || qAbs(alt.manaCount() - paid) < qAbs(nearest - paid)) {
            nearest = alt.manaCount();
        }
    }
    if (sameCount.isEmpty()) {
        if (paid > nearest) {
            return QStringLiteral("overpaid: pays %1 mana, cost is %2").arg(paid).arg(nearest);
        }
        return QStringLiteral("underpaid: pays %1 mana, cost is %2").arg(paid).arg(nearest);
    }

    // The total matches, so the colours fit when some reading has every fixed type covered; the rest then pays
    // the generic part exactly.
    int bestMissing = INT_MAX;
    QStringList bestTypes;
    QList<Alt> fitting;
    for (const Alt &alt : sameCount) {
        int missing = 0;
        QStringList types;
        if (!conversion.isIdentity()) {
            ManaPool mana = chosen.spend;
            ManaPool literal;
            const Alt left = takeLiteral(alt, mana, conversion.literal, pool, literal);
            missing = shortBy(left, mana, conversion, &types);
            for (QString &type : types) {
                type.remove(QStringLiteral("short:"));
            }
        }
        for (int i = 0; i < ManaPool::TypeCount && conversion.isIdentity(); ++i) {
            const int deficit = alt.fixed.at(i) - fixedSupply(i, chosen.spend, pool, conversion);
            if (deficit > 0) {
                missing += deficit;
                types.append(QString::number(deficit) + ManaPool::letter(i));
            }
        }
        if (missing == 0) {
            fitting.append(alt);
        } else if (missing < bestMissing) {
            bestMissing = missing;
            bestTypes = types;
        }
    }
    if (fitting.isEmpty()) {
        return QStringLiteral("wrong colour: needs %1 more").arg(bestTypes.join(QLatin1Char(' ')));
    }

    const int life = lifeOf(effectiveCost);
    for (const Alt &alt : fitting) {
        if (chosen.life == life + alt.life) {
            return {};
        }
    }
    return QStringLiteral("wrong life: pays %1 life, cost is %2").arg(chosen.life).arg(life + fitting.first().life);
}

std::optional<BeholdExileCost> takeBeholdExile(QList<CostModifier> &modifiers)
{
    std::optional<BeholdExileCost> found;
    int modifierIndex = -1;
    int partIndex = -1;
    for (int i = 0; i < modifiers.size(); ++i) {
        for (int j = 0; j < modifiers[i].extraParts.size(); ++j) {
            const CostPart &part = modifiers[i].extraParts[j];
            if (part.kind != QLatin1String("BeholdExile")) {
                continue;
            }
            const QString selector = part.selector.trimmed();
            if (found || part.amountIsX || part.amount < 1 || selector.isEmpty()) {
                return std::nullopt;
            }
            BeholdExileCost behold;
            behold.count = part.amount;
            behold.selector = ValidSelector::parse(selector);
            behold.raw = part.raw;
            if (!behold.selector.isSupported()) {
                return std::nullopt;
            }
            found = behold;
            modifierIndex = i;
            partIndex = j;
        }
    }
    if (found) {
        modifiers[modifierIndex].extraParts.removeAt(partIndex);
    }
    return found;
}

/// The token @p raw with its first argument replaced by @p amount (`Discard<1/Card>` -> `Discard<2/Card>`).
QString partWithAmount(const QString &raw, int amount)
{
    const int open = raw.indexOf(QLatin1Char('<'));
    if (open < 0) {
        return raw;
    }
    const int close = raw.indexOf(QLatin1Char('>'), open);
    const int slash = raw.indexOf(QLatin1Char('/'), open);
    const int end = slash > open && (close < 0 || slash < close) ? slash : close;
    if (end < 0) {
        return raw;
    }
    QString out = raw;
    out.replace(open + 1, end - open - 1, QString::number(amount));
    return out;
}

Cost addExtraUseCost(const Cost &baseCost, const Cost &extra, int times)
{
    Cost out = baseCost.plus(extra, times);
    if (times <= 1) {
        return out;
    }
    // A part paid once per use is one pick in all: the payer chooses the whole count for a single part.
    QList<CostPart> folded;
    for (const CostPart &part : std::as_const(out.parts)) {
        bool merged = false;
        if (!part.amountIsX) {
            for (CostPart &into : folded) {
                if (!into.amountIsX && into.kind == part.kind && into.selector == part.selector &&
                    into.description == part.description) {
                    into.amount += part.amount;
                    into.amountText = QString::number(into.amount);
                    into.raw = partWithAmount(part.raw, into.amount);
                    merged = true;
                    break;
                }
            }
        }
        if (!merged) {
            folded.append(part);
        }
    }
    out.parts = folded;
    out.empty = out.mana.isEmpty() && out.parts.isEmpty() && !out.tap && !out.untap;
    return out;
}

ModeCostSpec ModeCostSpec::parse(const ScriptAbility &modeLink)
{
    ModeCostSpec spec;
    if (!modeLink.isValid() || !modeLink.has(QStringLiteral("ModeCost"))) {
        return spec;
    }
    spec.present = true;
    spec.raw = modeLink.param(QStringLiteral("ModeCost")).trimmed();
    if (spec.raw.isEmpty()) {
        spec.valid = false;
        spec.reasons.append(QStringLiteral("param:%1.ModeCost").arg(modeLink.api));
        return spec;
    }
    spec.cost = Cost::parse(spec.raw);
    const QStringList unsupported = spec.cost.unsupportedReasons();
    const bool badShape = spec.cost.empty || !spec.cost.mana.valid || spec.cost.mana.noCost || spec.cost.tap ||
                          spec.cost.untap || !spec.cost.unknownTokens.isEmpty() ||
                          spec.cost.loyaltyDelta().has_value() || spec.cost.hasLoyaltyX();
    if (badShape || !unsupported.isEmpty()) {
        spec.valid = false;
        for (const QString &r : unsupported) {
            if (!spec.reasons.contains(r)) {
                spec.reasons.append(r);
            }
        }
        if (spec.cost.mana.noCost) {
            spec.reasons.append(QStringLiteral("cost:no-cost"));
        }
        if (spec.cost.tap) {
            spec.reasons.append(QStringLiteral("cost:T"));
        }
        if (spec.cost.loyaltyDelta().has_value() || spec.cost.hasLoyaltyX()) {
            spec.reasons.append(QStringLiteral("cost:loyalty"));
        }
        if (spec.reasons.isEmpty()) {
            spec.reasons.append(QStringLiteral("param:%1.ModeCost").arg(modeLink.api));
        }
    }
    return spec;
}

ScriptAbility stripModeCost(const ScriptAbility &ability)
{
    ScriptAbility stripped = ability;
    // A Charm mode's Pawprint$ weight is read by the mode pick, not by the effect.
    stripped.params.removeIf([](const QPair<QString, QString> &p) {
        return p.first == QLatin1String("ModeCost") || p.first == QLatin1String("Pawprint");
    });
    return stripped;
}

bool charmHasModeCosts(const CardFace &face, const ScriptAbility &charm)
{
    if (!charm.isValid() || charm.api != QLatin1String("Charm")) {
        return false;
    }
    const QStringList modes = charm.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString &rawMode : modes) {
        const QString name = rawMode.trimmed();
        if (!face.svars.contains(name)) {
            continue;
        }
        const ScriptAbility modeLink = ScriptAbility::parse(face.svars.value(name));
        if (modeLink.isValid() && modeLink.has(QStringLiteral("ModeCost"))) {
            return true;
        }
    }
    return false;
}

Cost addModeCosts(const Cost &baseCost,
                  const CardFace &face,
                  const ScriptAbility &charm,
                  const QStringList &chosenModes,
                  QStringList *reasons)
{
    Cost out = baseCost;
    if (!charm.isValid() || charm.api != QLatin1String("Charm")) {
        if (reasons) {
            reasons->append(QStringLiteral("cost:modes"));
        }
        return out;
    }
    QStringList validModes;
    for (const QString &m : charm.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        validModes.append(m.trimmed());
    }
    const bool repeatable =
        charm.param(QStringLiteral("CanRepeatModes")).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) ==
        0;
    QSet<QString> seen;
    for (const QString &rawKey : chosenModes) {
        const QString key = rawKey.trimmed();
        if (!validModes.contains(key) || !face.svars.contains(key) || (!repeatable && seen.contains(key))) {
            if (reasons) {
                reasons->append(QStringLiteral("cost:modes"));
            }
            return out;
        }
        seen.insert(key);
        const ScriptAbility modeLink = ScriptAbility::parse(face.svars.value(key));
        const ModeCostSpec spec = ModeCostSpec::parse(modeLink);
        if (!spec.valid) {
            if (reasons) {
                reasons->append(spec.reasons);
            }
            return out;
        }
        if (!spec.present) {
            continue;
        }
        for (const ManaShard &shard : spec.cost.mana.shards) {
            if (shard.kind == ManaShard::Generic) {
                if (shard.generic == 0) {
                    continue;
                }
                bool merged = false;
                for (ManaShard &existing : out.mana.shards) {
                    if (existing.kind == ManaShard::Generic) {
                        existing.generic += shard.generic;
                        existing.text = QString::number(existing.generic);
                        merged = true;
                        break;
                    }
                }
                if (!merged) {
                    out.mana.shards.prepend(shard);
                }
            } else {
                out.mana.shards.append(shard);
            }
        }
        out.parts.append(spec.cost.parts);
        out.empty = out.mana.isEmpty() && out.parts.isEmpty() && !out.tap && !out.untap;
    }
    return out;
}

} // namespace rules
