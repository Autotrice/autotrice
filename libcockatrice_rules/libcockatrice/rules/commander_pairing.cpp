// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "commander_pairing.h"

namespace rules
{

namespace
{

struct Abilities
{
    bool plainPartner = false;
    QStringList variants;      ///< `K:Partner:<variant>` values
    QStringList partnerWith;   ///< `K:Partner with:<name>[:<short>]` full names
    bool chooseBackground = false;
    bool doctorsCompanion = false;
    bool isBackground = false;
    bool isTimeLordDoctor = false;
};

Abilities abilitiesOf(const CardFace &f)
{
    Abilities r;
    for (const QString &k : f.keywords) {
        const QString line = k.trimmed();
        if (line == QLatin1String("Partner")) {
            r.plainPartner = true;
        } else if (line.startsWith(QLatin1String("Partner with:"))) {
            r.partnerWith << line.mid(13).split(QLatin1Char(':')).value(0).trimmed();
        } else if (line.startsWith(QLatin1String("Partner:"))) {
            r.variants << line.mid(8).trimmed();
        } else if (line == QLatin1String("Choose a Background")) {
            r.chooseBackground = true;
        } else if (line == QLatin1String("Doctor's companion")) {
            r.doctorsCompanion = true;
        }
    }
    const QStringList types = f.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    r.isBackground = types.contains(QLatin1String("Legendary")) && types.contains(QLatin1String("Enchantment")) &&
                     types.contains(QLatin1String("Background"));
    r.isTimeLordDoctor = types.contains(QLatin1String("Legendary")) && types.contains(QLatin1String("Creature")) &&
                         types.contains(QLatin1String("Time")) && types.contains(QLatin1String("Lord")) &&
                         types.contains(QLatin1String("Doctor"));
    return r;
}

bool hasAny(const Abilities &x)
{
    return x.plainPartner || !x.variants.isEmpty() || !x.partnerWith.isEmpty() || x.chooseBackground ||
           x.doctorsCompanion;
}

} // namespace

CommanderPairResult checkCommanderPair(const CardFace &a, const CardFace &b)
{
    const Abilities x = abilitiesOf(a);
    const Abilities y = abilitiesOf(b);
    auto ok = [](const QString &rule) {
        CommanderPairResult r;
        r.ok = true;
        r.rule = rule;
        return r;
    };
    auto no = [](const QString &why) {
        CommanderPairResult r;
        r.reason = why;
        return r;
    };

    if (x.plainPartner && y.plainPartner) {
        return ok(QStringLiteral("Partner"));
    }
    for (const QString &v : x.variants) {
        if (y.variants.contains(v, Qt::CaseInsensitive)) {
            return ok(v);
        }
    }
    if (x.partnerWith.contains(b.name) && y.partnerWith.contains(a.name)) {
        return ok(QStringLiteral("Partner with"));
    }
    if ((x.chooseBackground && y.isBackground) || (y.chooseBackground && x.isBackground)) {
        return ok(QStringLiteral("Background"));
    }
    if ((x.doctorsCompanion && y.isTimeLordDoctor) || (y.doctorsCompanion && x.isTimeLordDoctor)) {
        return ok(QStringLiteral("Doctor's companion"));
    }

    // Not a legal pair: give the most specific reason.
    for (int pass = 0; pass < 2; ++pass) {
        const CardFace &p = pass == 0 ? a : b;
        const CardFace &q = pass == 0 ? b : a;
        const Abilities &px = pass == 0 ? x : y;
        const Abilities &qx = pass == 0 ? y : x;
        if (!px.partnerWith.isEmpty() && !px.partnerWith.contains(q.name)) {
            return no(QStringLiteral("%1 can only partner with %2.").arg(p.name, px.partnerWith.join(QLatin1String(" or "))));
        }
        if (px.chooseBackground && !qx.isBackground) {
            return no(QStringLiteral("%1 can only be paired with a Background enchantment; %2 is not one.").arg(p.name, q.name));
        }
        if (px.doctorsCompanion && !qx.isTimeLordDoctor) {
            return no(QStringLiteral("%1 can only be paired with a Time Lord Doctor creature; %2 is not one.").arg(p.name, q.name));
        }
        if (!px.variants.isEmpty() && !qx.plainPartner && qx.variants.isEmpty()) {
            return no(QStringLiteral("%1 has %2 and %3 has no matching partner ability.").arg(p.name, px.variants.first(), q.name));
        }
    }
    if (x.plainPartner != y.plainPartner || (!x.variants.isEmpty() && !y.variants.isEmpty())) {
        return no(QStringLiteral("%1 and %2 do not have the same partner ability.").arg(a.name, b.name));
    }
    if (!hasAny(x) && !hasAny(y)) {
        return no(QStringLiteral("Neither %1 nor %2 has Partner or a similar ability.").arg(a.name, b.name));
    }
    return no(QStringLiteral("%1 and %2 are not a legal commander pair.").arg(a.name, b.name));
}

} // namespace rules
