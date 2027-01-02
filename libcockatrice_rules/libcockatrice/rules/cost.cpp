// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "cost.h"

#include "rules_primitives.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{

const QString kColors = rules::wubrgColorlessLetters();

QStringList tokenize(const QString &text)
{
    // Split on whitespace outside <...>; Sac<1/Creature.Other/another creature> keeps its spaces.
    QStringList tokens;
    QString current;
    int depth = 0;
    for (const QChar c : text) {
        if (c == QLatin1Char('<')) {
            ++depth;
        } else if (c == QLatin1Char('>') && depth > 0) {
            --depth;
        }
        if (c.isSpace() && depth == 0) {
            if (!current.isEmpty()) {
                tokens.append(current);
                current.clear();
            }
        } else {
            current.append(c);
        }
    }
    if (!current.isEmpty()) {
        tokens.append(current);
    }
    return tokens;
}

} // namespace

int ManaShard::manaValue() const
{
    switch (kind) {
        case Generic:
            return generic;
        case X:
            return 0;
        case TwoBrid:
            return 2;
        default:
            return 1;
    }
}

bool ManaShard::parse(const QString &text, ManaShard &out)
{
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        return false;
    }
    out = ManaShard();
    out.text = t;
    bool isNumber = false;
    const int number = t.toInt(&isNumber);
    if (isNumber && number >= 0 && !t.startsWith(QLatin1Char('-')) && !t.startsWith(QLatin1Char('+'))) {
        out.kind = ManaShard::Generic;
        out.generic = number;
        return true;
    }
    if (t == QLatin1String("X")) {
        out.kind = ManaShard::X;
        return true;
    }
    if (t == QLatin1String("S")) {
        out.kind = ManaShard::Snow;
        return true;
    }
    // Colour symbols, optionally `2` first (twobrid) and `P` anywhere (Phyrexian); `/` is allowed (`W/U`, `2/R`).
    QString body = t;
    body.remove(QLatin1Char('/'));
    bool twobrid = false;
    bool phyrexian = false;
    QString colors;
    for (int i = 0; i < body.size(); ++i) {
        const QChar c = body[i];
        if (c == QLatin1Char('2') && i == 0 && body.size() > 1) {
            twobrid = true;
        } else if (c == QLatin1Char('P')) {
            phyrexian = true;
        } else if (kColors.contains(c)) {
            colors.append(c);
        } else {
            return false;
        }
    }
    if (colors.isEmpty()) {
        return false;
    }
    out.colors = colors;
    if (phyrexian) {
        out.kind = ManaShard::Phyrexian;
    } else if (twobrid) {
        out.kind = ManaShard::TwoBrid;
        out.generic = 2;
    } else if (colors.size() > 1) {
        out.kind = ManaShard::Hybrid;
    } else if (colors == QLatin1String("C")) {
        out.kind = ManaShard::Colorless;
    } else {
        out.kind = ManaShard::Colored;
    }
    return true;
}

ManaCost ManaCost::parse(const QString &text)
{
    ManaCost cost;
    const QString trimmed = text.trimmed();
    if (trimmed.compare(QLatin1String("no cost"), Qt::CaseInsensitive) == 0) {
        cost.noCost = true;
        return cost;
    }
    for (const QString &token : trimmed.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        ManaShard shard;
        if (ManaShard::parse(token, shard)) {
            cost.shards.append(shard);
        } else {
            cost.valid = false;
            cost.invalidTokens.append(token);
        }
    }
    return cost;
}

int ManaCost::manaValue() const
{
    int total = 0;
    for (const ManaShard &s : shards) {
        total += s.manaValue();
    }
    return total;
}

int ManaCost::genericAmount() const
{
    int total = 0;
    for (const ManaShard &s : shards) {
        if (s.kind == ManaShard::Generic) {
            total += s.generic;
        }
    }
    return total;
}

void ManaCost::addGeneric(int n)
{
    if (n <= 0) {
        return;
    }
    for (ManaShard &shard : shards) {
        if (shard.kind == ManaShard::Generic) {
            shard.generic += n;
            shard.text = QString::number(shard.generic);
            return;
        }
    }
    ManaShard shard;
    if (ManaShard::parse(QString::number(n), shard)) {
        shards.prepend(shard);
    }
}

void ManaCost::foldGeneric()
{
    int generic = 0;
    for (int i = shards.size() - 1; i >= 0; --i) {
        if (shards[i].kind == ManaShard::Generic) {
            generic += shards[i].generic;
            shards.removeAt(i);
        }
    }
    addGeneric(generic);
}

int ManaCost::count(ManaShard::Kind kind) const
{
    int n = 0;
    for (const ManaShard &s : shards) {
        n += s.kind == kind ? 1 : 0;
    }
    return n;
}

int ManaCost::xCount() const
{
    return count(ManaShard::X);
}

int ManaCost::coloredCount(QChar color) const
{
    int n = 0;
    for (const ManaShard &s : shards) {
        n += (s.kind == ManaShard::Colored && s.colors.at(0) == color) ? 1 : 0;
    }
    return n;
}

QList<int> ManaCost::xColorSplit(const QList<int> &spent, int xPaid) const
{
    const QString order = rules::wubrgColorlessLetters();
    if (!valid || noCost || xCount() <= 0 || xPaid < 0 || spent.size() != order.size()) {
        return {};
    }
    int fixed = genericAmount();
    for (const ManaShard &shard : shards) {
        if (shard.kind != ManaShard::X && shard.kind != ManaShard::Generic && shard.kind != ManaShard::Colored) {
            return {};
        }
        fixed += shard.kind == ManaShard::Colored ? 1 : 0;
    }
    const int xTotal = xCount() * xPaid;
    int total = 0;
    for (int n : spent) {
        total += n;
    }
    if (total != fixed + xTotal) {
        return {};
    }
    QList<int> split;
    int sum = 0;
    for (int i = 0; i < order.size(); ++i) {
        const int extra = spent.at(i) - coloredCount(order.at(i));
        const int lower = std::max(0, extra - genericAmount());
        const int upper = std::min(xTotal, extra);
        if (extra < 0 || lower != upper) {
            return {};
        }
        split.append(lower);
        sum += lower;
    }
    return sum <= xTotal ? split : QList<int>();
}

Cost Cost::parse(const QString &text)
{
    Cost cost;
    const QStringList tokens = tokenize(text);
    cost.empty = tokens.isEmpty();
    QStringList manaTokens;
    for (const QString &token : tokens) {
        const int open = token.indexOf(QLatin1Char('<'));
        if (open > 0 && token.endsWith(QLatin1Char('>'))) {
            CostPart part;
            part.raw = token;
            part.kind = token.left(open);
            const QStringList args = token.mid(open + 1, token.size() - open - 2).split(QLatin1Char('/'));
            part.amountText = args.value(0);
            part.selector = args.value(1);
            part.description = args.mid(2).join(QLatin1Char('/'));
            bool ok = false;
            const int amount = part.amountText.toInt(&ok);
            if (ok) {
                part.amount = amount;
            }
            part.amountIsX = part.amountText == QLatin1String("X");
            cost.parts.append(part);
        } else if (token == QLatin1String("T")) {
            cost.tap = true;
        } else if (token == QLatin1String("Q")) {
            cost.untap = true;
        } else {
            ManaShard shard;
            if (ManaShard::parse(token, shard)) {
                manaTokens.append(token);
            } else {
                CostPart part;
                part.raw = token;
                part.kind = token;
                cost.parts.append(part);
                cost.unknownTokens.append(token);
                // `XMin<N>` stays an unknown token (a spell or keyword cost that ignores the bound is refused); the
                // readers that enforce or may ignore it (activated SetState) read xMin and drop the token.
                bool minOk = false;
                const int minimum = token.startsWith(QLatin1String("XMin")) ? token.mid(4).toInt(&minOk) : 0;
                if (minOk && minimum >= 0) {
                    cost.xMin = qMax(cost.xMin, minimum);
                }
            }
        }
    }
    cost.mana = ManaCost::parse(manaTokens.join(QLatin1Char(' ')));
    return cost;
}

Cost Cost::withXMinRead() const
{
    Cost out = *this;
    if (xMin <= 0 || mana.xCount() <= 0) {
        return out;
    }
    const QString token = QStringLiteral("XMin%1").arg(xMin);
    if (out.unknownTokens.removeAll(token) > 0) {
        out.parts.removeIf([&](const CostPart &part) { return part.raw == token; });
    }
    return out;
}

Cost Cost::forSpell(const CardFace &face, const ScriptAbility &ability)
{
    if (ability.has(QStringLiteral("Cost"))) {
        return parse(ability.param(QStringLiteral("Cost")));
    }
    Cost cost;
    cost.mana = ManaCost::parse(face.manaCost);
    cost.empty = face.manaCost.trimmed().isEmpty();
    if (!cost.mana.valid) {
        for (const QString &token : cost.mana.invalidTokens) {
            CostPart part;
            part.raw = part.kind = token;
            cost.parts.append(part);
            cost.unknownTokens.append(token);
        }
    }
    return cost;
}

std::optional<int> CostPart::loyaltyDelta() const
{
    if (selector != QLatin1String("LOYALTY") || amountIsX || amount < 0 || amountText.trimmed().isEmpty()) {
        return std::nullopt;
    }
    bool ok = false;
    amountText.trimmed().toInt(&ok);
    if (!ok) {
        return std::nullopt;
    }
    if (kind == QLatin1String("AddCounter")) {
        return amount;
    }
    if (kind == QLatin1String("SubCounter")) {
        return -amount;
    }
    return std::nullopt;
}

bool CostPart::isLoyaltyX() const
{
    return kind == QLatin1String("SubCounter") && selector == QLatin1String("LOYALTY") && amountIsX;
}

bool CostPart::isCountersAll() const
{
    const bool own =
        description.isEmpty() || description == QLatin1String("CARDNAME") || description == QLatin1String("NICKNAME");
    return kind == QLatin1String("SubCounter") && amountText.trimmed() == QLatin1String("All") && own &&
           !selector.trimmed().isEmpty() && selector != QLatin1String("LOYALTY");
}

bool CostPart::isOwnCounters() const
{
    const bool own =
        description.isEmpty() || description == QLatin1String("CARDNAME") || description == QLatin1String("NICKNAME");
    return kind == QLatin1String("SubCounter") && !amountIsX && amount > 0 && own && !selector.trimmed().isEmpty() &&
           selector != QLatin1String("LOYALTY");
}

int CostPart::rollSides() const
{
    bool ok = false;
    const int sides = selector.trimmed().toInt(&ok);
    return ok ? sides : 0;
}

bool CostPart::isRollDice() const
{
    static const QRegularExpression name(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    const int sides = rollSides();
    return kind == QLatin1String("RollDice") && amountText.trimmed() == QLatin1String("1") && sides >= 2 &&
           sides <= 1000 && name.match(description.trimmed()).hasMatch();
}

Cost Cost::withoutGrantPaid() const
{
    Cost out = *this;
    out.untap = false;
    const auto isOwn = [](const CostPart &p) { return p.isOwnCounters(); };
    if (std::count_if(out.parts.cbegin(), out.parts.cend(), isOwn) == 1) {
        out.parts.removeIf(isOwn);
    }
    return out;
}

bool Cost::hasGrantPaidPart() const
{
    return untap || std::any_of(parts.cbegin(), parts.cend(), [](const CostPart &p) { return p.isOwnCounters(); });
}

bool Cost::hasLoyaltyCost() const
{
    for (const CostPart &p : parts) {
        // A third argument naming another permanent would not be the source's own loyalty.
        const bool own = p.description.isEmpty() || p.description == QLatin1String("CARDNAME") ||
                         p.description == QLatin1String("NICKNAME");
        if (own && p.selector == QLatin1String("LOYALTY") &&
            (p.kind == QLatin1String("AddCounter") || p.kind == QLatin1String("SubCounter"))) {
            return true;
        }
    }
    return false;
}

bool isNinjutsuAbility(const ScriptAbility &line)
{
    return line.api == QLatin1String("ChangeZone") &&
           line.param(QStringLiteral("Attacking")) == QLatin1String("True") &&
           line.param(QStringLiteral("SpellDescription")) == QLatin1String("Ninjutsu");
}

bool isLoyaltyAbility(const ScriptAbility &line)
{
    return line.param(QStringLiteral("Planeswalker")).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) ==
               0 ||
           Cost::parse(line.param(QStringLiteral("Cost"))).hasLoyaltyCost();
}

bool Cost::hasLoyaltyX() const
{
    int loyaltyParts = 0;
    bool x = false;
    for (const CostPart &p : parts) {
        if (p.selector == QLatin1String("LOYALTY") &&
            (p.kind == QLatin1String("SubCounter") || p.kind == QLatin1String("AddCounter"))) {
            ++loyaltyParts;
            x = p.isLoyaltyX();
        }
    }
    return loyaltyParts == 1 && x;
}

std::optional<int> Cost::loyaltyDelta() const
{
    std::optional<int> delta;
    for (const CostPart &p : parts) {
        if (const std::optional<int> d = p.loyaltyDelta()) {
            if (delta) {
                return std::nullopt; // two loyalty parts: not a printed shape
            }
            delta = d;
        }
    }
    return delta;
}

const CostPart *Cost::part(const QString &kind) const
{
    for (const CostPart &p : parts) {
        if (p.kind == kind) {
            return &p;
        }
    }
    return nullptr;
}

int Cost::lifeXCount() const
{
    int n = 0;
    for (const CostPart &p : parts) {
        if (p.kind == QLatin1String("PayLife") && p.amountIsX) {
            ++n;
        }
    }
    return n;
}

Cost Cost::withX(int x) const
{
    Cost out = *this;
    const int amount = qMax(0, x);
    const QString text = QString::number(amount);
    for (CostPart &p : out.parts) {
        if (!p.amountIsX) {
            continue;
        }
        p.amountIsX = false;
        p.amount = amount;
        p.amountText = text;
        const int open = p.raw.indexOf(QLatin1Char('<'));
        const int close = p.raw.lastIndexOf(QLatin1Char('>'));
        if (open >= 0 && close > open) {
            QString inside = p.raw.mid(open + 1, close - open - 1);
            const int slash = inside.indexOf(QLatin1Char('/'));
            inside = slash >= 0 ? text + inside.mid(slash) : text;
            p.raw = p.raw.left(open + 1) + inside + p.raw.mid(close);
        }
    }
    QList<ManaShard> shards;
    for (ManaShard s : out.mana.shards) {
        if (s.kind != ManaShard::X) {
            shards.append(s);
        } else if (xColors.isEmpty()) {
            s.kind = ManaShard::Generic;
            s.generic = amount;
            s.text = text;
            shards.append(s);
        } else {
            s.kind = xColors.size() == 1 ? ManaShard::Colored : ManaShard::Hybrid;
            s.generic = 0;
            s.colors = xColors;
            s.text = xColors;
            s.fromRestrictedX = true;
            for (int i = 0; i < amount; ++i) {
                shards.append(s);
            }
        }
    }
    out.mana.shards = shards;
    return out;
}

QString xColorLetters(const QString &value)
{
    QString found;
    for (const QString &raw : value.split(QLatin1Char(','))) {
        const int index = wubrgIndexCi(raw.trimmed());
        if (index < 0) {
            return {};
        }
        found.append(wubrgLetters().at(index));
    }
    QString ordered;
    for (const QChar letter : wubrgLetters()) {
        if (found.contains(letter)) {
            ordered.append(letter);
        }
    }
    return ordered.size() <= 2 ? ordered : QString();
}

Cost Cost::plus(const Cost &extra, int times) const
{
    Cost out = *this;
    if (times <= 0) {
        return out;
    }
    for (int i = 0; i < times; ++i) {
        out.mana.shards.append(extra.mana.shards);
        out.mana.valid = out.mana.valid && extra.mana.valid;
        out.mana.invalidTokens.append(extra.mana.invalidTokens);
        out.tap = out.tap || extra.tap;
        out.untap = out.untap || extra.untap;
        out.parts.append(extra.parts);
        out.unknownTokens.append(extra.unknownTokens);
        out.xMin = qMax(out.xMin, extra.xMin);
    }
    out.empty = out.empty && extra.empty;
    return out;
}

bool isPickCostKind(CostPartKind kind)
{
    using K = CostPartKind;
    return kind == K::Sacrifice || kind == K::Discard || kind == K::ReturnToHand || kind == K::Exile ||
           kind == K::ExileFromGrave || kind == K::ExileFromHand || kind == K::TapType || kind == K::Reveal ||
           kind == K::Behold || kind == K::Unattach || kind == K::GainLife;
}

bool isSourceName(const QString &name)
{
    return name == QLatin1String("CARDNAME") || name == QLatin1String("NICKNAME");
}

bool CostPart::targetsSelf() const
{
    return isSourceName(selector);
}

ClassifiedCostPart classifyCostPart(const CostPart &part)
{
    using K = CostPartKind;
    static const QHash<QString, K> kinds = {
        {QStringLiteral("PayLife"), K::PayLife},
        {QStringLiteral("PayEnergy"), K::PayEnergy},
        {QStringLiteral("GainLife"), K::GainLife},
        {QStringLiteral("Sac"), K::Sacrifice},
        {QStringLiteral("Discard"), K::Discard},
        {QStringLiteral("Return"), K::ReturnToHand},
        {QStringLiteral("Exile"), K::Exile},
        {QStringLiteral("ExileFromGrave"), K::ExileFromGrave},
        {QStringLiteral("ExileFromHand"), K::ExileFromHand},
        {QStringLiteral("tapXType"), K::TapType},
        {QStringLiteral("untapYType"), K::UntapType},
        {QStringLiteral("Reveal"), K::Reveal},
        {QStringLiteral("Behold"), K::Behold},
        {QStringLiteral("Unattach"), K::Unattach},
        {QStringLiteral("AddCounter"), K::AddCounter},
        {QStringLiteral("SubCounter"), K::SubCounter},
        {QStringLiteral("Mill"), K::Mill},
        {QStringLiteral("Exert"), K::Exert},
    };
    ClassifiedCostPart out;
    out.kind = kinds.value(part.kind, K::Other);
    const QString amountText = part.amountText.trimmed();
    out.amountLiteral = false;
    out.amount = amountText.toInt(&out.amountLiteral);
    out.amountIsX = part.amountIsX;
    out.selector = part.selector.trimmed();
    if (out.kind == K::Unattach) {
        out.originalHost = amountText.startsWith(QLatin1String("OriginalHost"));
        out.selector = amountText;
        out.amountLiteral = false;
        out.amount = 0;
    }
    out.refersToSource = isSourceName(out.selector);
    out.wholeHand = out.selector == QLatin1String("Hand");
    out.random = out.selector == QLatin1String("Random");
    if (out.kind == K::Reveal && out.wholeHand) {
        out.kind = K::RevealHand;
    }
    return out;
}

QStringList Cost::unsupportedReasons(bool allowRollDice, bool allowX) const
{
    QStringList reasons;
    auto add = [&reasons](const QString &r) {
        if (!reasons.contains(r)) {
            reasons.append(r);
        }
    };
    for (const ManaShard &s : mana.shards) {
        switch (s.kind) {
            case ManaShard::X:
                if (!allowX) {
                    add(QStringLiteral("cost:X"));
                }
                break;
            case ManaShard::Hybrid:
                if (s.colors.size() != 2) {
                    add(QStringLiteral("cost:Hybrid")); // more than two colours: not a printed shard
                }
                break;
            default:
                break;
        }
    }
    if (untap) {
        add(QStringLiteral("cost:Q"));
    }
    for (const CostPart &p : parts) {
        if (unknownTokens.contains(p.raw)) {
            add(QStringLiteral("cost:unknown"));
        } else if (const ClassifiedCostPart cls = classifyCostPart(p);
                   cls.kind == CostPartKind::PayLife && !cls.amountIsX && cls.amountLiteral && cls.amount > 0) {
            continue; // v1
        } else if (cls.kind == CostPartKind::RevealHand) {
            add(QStringLiteral("cost:Reveal")); // nothing shows the hand to the opponents yet (CR 701.20a): manual
        } else if (p.loyaltyDelta().has_value() || p.isLoyaltyX()) {
            continue; // Loyalty (and loyalty X): CostPayer moves the loyalty counters itself
        } else if (p.isCountersAll()) {
            continue; // CostPayer removes every counter of the type from the source and records how many
        } else if (allowRollDice && p.isRollDice()) {
            continue; // CostPayer rolls the die and records the result as the named SVar
        } else {
            add(QStringLiteral("cost:") + p.kind);
        }
    }
    return reasons;
}

} // namespace rules
