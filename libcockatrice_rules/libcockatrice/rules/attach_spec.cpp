// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "attach_spec.h"

#include "craft_spec.h"
#include "script_support.h"

namespace rules
{

namespace
{
int intParam(const ScriptAbility &a, const char *key, int fallback)
{
    bool ok = false;
    const int v = a.param(QString::fromLatin1(key)).trimmed().toInt(&ok);
    return ok ? v : fallback;
}
} // namespace

bool AttachSpec::parseEnchant(const QString &keyword, Enchant &out)
{
    const QStringList f = keyword.split(QLatin1Char(':'));
    if (f.size() < 2 || f.first() != QLatin1String("Enchant") || f.at(1).trimmed().isEmpty()) {
        return false;
    }
    out = Enchant();
    out.valid = f.at(1).trimmed();
    out.description = f.size() > 2 ? f.mid(2).join(QLatin1Char(':')).trimmed() : QString();
    const ValidSelector::PlayerWord word = ValidSelector::parsePlayerWord(out.valid);
    if (word != ValidSelector::PlayerWord::None) {
        out.playerTarget = true;
        out.playerWord = word;
        out.opponentOnly = word == ValidSelector::PlayerWord::Opponent;
    } else {
        out.selector = ValidSelector::parse(out.valid);
    }
    return true;
}

rules::Match AttachSpec::Enchant::matchesCard(const CardFacts &facts) const
{
    if (playerTarget) {
        return rules::Match::No; // a permanent is not a player
    }
    return selector.matches(facts);
}

bool AttachSpec::Enchant::allowsPlayer(int playerId, int controllerId) const
{
    if (!playerTarget) {
        return false;
    }
    if (playerWord == ValidSelector::PlayerWord::Opponent) {
        return playerId != controllerId;
    }
    return playerId >= 0; // Player/You: any live player at the table
}

bool AttachSpec::parseEquip(const QString &keyword, Equip &out)
{
    const QStringList f = keyword.split(QLatin1Char(':'));
    // KW-FORTIFY (CR 702.67): `Fortify:<cost>` is the Equip shape aimed at a land you control.
    const bool fortify = !f.isEmpty() && f.first() == QLatin1String("Fortify");
    if (f.size() < 2 || (f.first() != QLatin1String("Equip") && !fortify) || f.at(1).trimmed().isEmpty()) {
        return false;
    }
    out = Equip();
    out.fortify = fortify;
    out.costText = f.at(1).trimmed();
    out.cost = Cost::parse(out.costText);
    out.valid = f.value(2).trimmed();
    out.description = f.value(3).trimmed();
    // `Equip:<cost>:Flavor <name>` (the equipment's named form) has no restriction field: that third field is flavour
    // text, so it is neither a selector nor a description.
    QStringList flavor;
    if (out.valid.startsWith(QLatin1String("Flavor "))) {
        flavor.append(out.valid);
        out.valid.clear();
        out.description.clear();
    }
    if (!out.valid.isEmpty()) {
        out.selector = ValidSelector::parse(out.valid);
    }
    // `Equip:<cost>:<valid>:<desc>:<extras>[:reminder[:flavour]]`; extras is `Key$ Value | Key$ Value`.
    out.extras = f.value(4).trimmed();
    out.trailing = f.mid(qMin<qsizetype>(5, f.size()));
    if (!flavor.isEmpty()) {
        out.trailing = flavor + out.trailing;
    }
    for (QString &t : out.trailing) {
        t = t.trimmed();
    }
    for (const QString &pair : out.extras.split(QStringLiteral(" | "), Qt::SkipEmptyParts)) {
        const qsizetype dollar = pair.indexOf(QLatin1Char('$'));
        if (dollar < 0) {
            continue;
        }
        const QString key = pair.left(dollar).trimmed();
        const QString value = pair.mid(dollar + 1).trimmed();
        if (key == QLatin1String("ActivationLimit")) {
            out.activationLimit = value.toInt();
        } else if (key == QLatin1String("ReduceCost") || key == QLatin1String("RaiseCost")) {
            out.hasReduceCost = true;
        } else if (key == QLatin1String("Alternate")) {
            out.alternate = true;
        }
    }
    return true;
}

bool AttachSpec::parseReconfigure(const QString &keyword, QString &cost)
{
    const QStringList f = keyword.split(QLatin1Char(':'));
    if (f.size() != 2 || f.first().trimmed() != QLatin1String("Reconfigure")) {
        return false;
    }
    const QString text = f.at(1).trimmed();
    if (text.isEmpty() || text.contains(QLatin1Char('|')) || text.contains(QLatin1Char('$'))) {
        return false;
    }
    cost = text;
    return true;
}

void AttachSpec::synthesizeReconfigure(CardFace &face)
{
    bool any = false;
    for (const QString &keyword : std::as_const(face.keywords)) {
        QString cost;
        if (!parseReconfigure(keyword, cost)) {
            continue;
        }
        face.abilities.append(ScriptAbility::parse(
            QStringLiteral("AB$ Attach | Cost$ %1 | ValidTgts$ Creature.YouCtrl+Other | SorcerySpeed$ True | "
                           "IsPresent$ Card.Self+!Attached | SpellDescription$ Reconfigure")
                .arg(cost)));
        face.abilities.append(
            ScriptAbility::parse(QStringLiteral("AB$ Unattach | Cost$ %1 | Defined$ Self | SorcerySpeed$ True | "
                                                "IsPresent$ Card.Self+Attached | SpellDescription$ Reconfigure")
                                     .arg(cost)));
        any = true;
    }
    if (any) {
        face.statics.append(ScriptAbility::parse(
            QStringLiteral("Mode$ Continuous | Affected$ Card.Self | RemoveType$ Creature | "
                           "IsPresent$ Card.Self+Attached | Description$ Reconfigure: not a creature while attached")));
    }
}

void AttachSpec::synthesizeAlternateCosts(CardFace &face)
{
    const QString key = QStringLiteral("AlternateCost");
    const qsizetype lines = face.abilities.size();
    for (qsizetype i = 0; i < lines; ++i) {
        if (face.abilities[i].kind != QLatin1String("AB") || !face.abilities[i].has(key)) {
            continue;
        }
        const QString cost = face.abilities[i].param(key).trimmed();
        face.abilities[i].params.removeIf([&key](const auto &param) { return param.first == key; });
        ScriptAbility other = face.abilities[i];
        for (auto &param : other.params) {
            if (param.first == QLatin1String("Cost")) {
                param.second = cost;
            } else if (param.first == QLatin1String("SpellDescription")) {
                param.second += QStringLiteral(" (alternate cost)");
            }
        }
        face.abilities.append(other);
    }
    const qsizetype keywords = face.keywords.size();
    for (qsizetype i = 0; i < keywords; ++i) {
        Equip equip;
        if (!parseEquip(face.keywords[i], equip)) {
            continue;
        }
        QString cost;
        QStringList kept;
        const QStringList pairs = equip.extras.split(QStringLiteral(" | "), Qt::SkipEmptyParts);
        for (const QString &pair : pairs) {
            if (pair.section(QLatin1Char('$'), 0, 0).trimmed() == key) {
                cost = pair.section(QLatin1Char('$'), 1).trimmed();
            } else {
                kept.append(pair);
            }
        }
        if (cost.isEmpty()) {
            continue;
        }
        QStringList fields = face.keywords[i].split(QLatin1Char(':'));
        fields[1] = cost;
        kept.append(QStringLiteral("Alternate$ True"));
        fields[4] = kept.join(QStringLiteral(" | "));
        face.keywords.append(fields.join(QLatin1Char(':')));
    }
}

bool AttachSpec::parseCrew(const QString &keyword, int &power, int &activationLimit)
{
    const QStringList f = keyword.split(QLatin1Char(':'));
    if (f.size() < 2 || f.first().trimmed() != QLatin1String("Crew")) {
        return false;
    }
    bool numeric = false;
    const int n = f.at(1).trimmed().toInt(&numeric);
    if (!numeric || n < 0) {
        return false;
    }
    power = n;
    activationLimit = 0;
    for (const QString &pair : f.value(2).split(QStringLiteral(" | "), Qt::SkipEmptyParts)) {
        const qsizetype dollar = pair.indexOf(QLatin1Char('$'));
        if (dollar > 0 && pair.left(dollar).trimmed() == QLatin1String("ActivationLimit")) {
            activationLimit = pair.mid(dollar + 1).trimmed().toInt();
        }
    }
    return true;
}

bool AttachSpec::parseSaddle(const QString &keyword, int &power)
{
    const QStringList f = keyword.split(QLatin1Char(':'));
    if (f.size() != 2 || f.first().trimmed() != QLatin1String("Saddle")) {
        return false;
    }
    bool numeric = false;
    const int n = f.at(1).trimmed().toInt(&numeric);
    if (!numeric || n < 0) {
        return false;
    }
    power = n;
    return true;
}

ScriptAbility AttachSpec::saddleAsAbility(int power)
{
    return ScriptAbility::parse(
        QStringLiteral("AB$ Saddle | Cost$ 0 | SorcerySpeed$ True | CrewPower$ %1 | SpellDescription$ Saddle %1")
            .arg(power));
}

bool AttachSpec::isStation(const QString &keyword)
{
    return keyword.trimmed() == QLatin1String("Station");
}

ScriptAbility AttachSpec::stationAsAbility()
{
    return ScriptAbility::parse(
        QStringLiteral("AB$ Station | Cost$ 0 | SorcerySpeed$ True | SpellDescription$ Station"));
}

ScriptAbility AttachSpec::crewAsAbility(int power, int activationLimit)
{
    QString line = QStringLiteral("AB$ Crew | Cost$ 0 | CrewPower$ %1 | SpellDescription$ Crew %1").arg(power);
    if (activationLimit > 0) {
        line += QStringLiteral(" | ActivationLimit$ %1").arg(activationLimit);
    }
    return ScriptAbility::parse(line);
}

bool AttachSpec::parseAbility(const CardFace *face, const ScriptAbility &line, Ability &out)
{
    if (!line.isValid() || line.api != QLatin1String("Attach")) {
        return false;
    }
    out = Ability();
    out.kind = line.kind;
    if (line.kind == QLatin1String("AB")) {
        out.cost = Cost::parse(line.param(QStringLiteral("Cost")));
    } else if (line.kind == QLatin1String("SP") && face) {
        out.cost = Cost::forSpell(*face, line);
    }
    out.validTgts = line.param(QStringLiteral("ValidTgts")).trimmed();
    // CURSE-ATTACH: a bare `Player`/`Opponent` ValidTgts (a Curse's synthetic ability) names a player, not a card
    // type; ValidSelector::parse would call it unsupported (as parseEnchant already knows for `K:Enchant:Player`).
    if (!out.validTgts.isEmpty() && ValidSelector::parsePlayerWord(out.validTgts) == ValidSelector::PlayerWord::None) {
        out.tgts = ValidSelector::parse(out.validTgts);
    }
    out.targetMin = intParam(line, "TargetMin", -1);
    out.targetMax = intParam(line, "TargetMax", -1);
    out.object = line.param(QStringLiteral("Object")).trimmed();
    out.defined = line.param(QStringLiteral("Defined")).trimmed();
    out.choices = line.param(QStringLiteral("Choices")).trimmed();
    out.playerChoices = line.param(QStringLiteral("PlayerChoices")).trimmed();
    out.move = isTrue(line, "Move");
    out.optional = isTrue(line, "Optional");
    out.sorcerySpeed = isTrue(line, "SorcerySpeed");
    out.activationLimit = intParam(line, "ActivationLimit", 0);
    out.isCurse = isTrue(line, "IsCurse");
    return true;
}

QString AttachSpec::equipAbilityLine(const Equip &equip)
{
    QString line = QStringLiteral("AB$ Attach | Cost$ %1 | ValidTgts$ %2 | SorcerySpeed$ True")
                       .arg(equip.costText, equip.valid.isEmpty()
                                                ? QStringLiteral("%1.YouCtrl").arg(equip.fortify ? "Land" : "Creature")
                                                : equip.valid);
    if (equip.activationLimit > 0) {
        line += QStringLiteral(" | ActivationLimit$ %1").arg(equip.activationLimit);
    }
    return line;
}

ScriptAbility AttachSpec::equipAsAbility(const Equip &equip)
{
    return ScriptAbility::parse(equipAbilityLine(equip));
}

bool AttachSpec::activatedAbility(const CardFace &face, int index, ScriptAbility &out, Equip *equip)
{
    if (index < 0) {
        return false;
    }
    if (index < face.abilities.size()) {
        out = face.abilities[index];
        return true;
    }
    int n = index - int(face.abilities.size());
    for (const QString &keyword : face.keywords) {
        Equip e;
        if (!parseEquip(keyword, e)) {
            continue;
        }
        if (n-- == 0) {
            out = equipAsAbility(e);
            if (equip) {
                *equip = e;
            }
            return true;
        }
    }
    // KW-CREW: the Crew keywords follow the Equip ones.
    for (const QString &keyword : face.keywords) {
        int power = 0;
        int limit = 0;
        if (parseCrew(keyword, power, limit) && n-- == 0) {
            out = crewAsAbility(power, limit);
            return true;
        }
    }
    // KW-STATION: the Station keywords follow the Crew ones.
    for (const QString &keyword : face.keywords) {
        if (isStation(keyword) && n-- == 0) {
            out = stationAsAbility();
            return true;
        }
    }
    // KW-SADDLE: the Saddle keywords follow the Station ones.
    for (const QString &keyword : face.keywords) {
        int power = 0;
        if (parseSaddle(keyword, power) && n-- == 0) {
            out = saddleAsAbility(power);
            return true;
        }
    }
    // KW-CRAFT: the Craft keywords follow the Saddle ones.
    for (const QString &keyword : face.keywords) {
        const CraftSpec craft = CraftSpec::parse(keyword);
        if (craft.present && n-- == 0) {
            out = craft.asAbility();
            return true;
        }
    }
    return false;
}

int AttachSpec::activatedAbilityCount(const CardFace &face)
{
    int count = int(face.abilities.size());
    for (const QString &keyword : face.keywords) {
        Equip e;
        count += parseEquip(keyword, e) ? 1 : 0;
    }
    for (const QString &keyword : face.keywords) {
        int power = 0;
        int limit = 0;
        count += parseCrew(keyword, power, limit) ? 1 : 0;
    }
    for (const QString &keyword : face.keywords) {
        count += isStation(keyword) ? 1 : 0;
    }
    for (const QString &keyword : face.keywords) {
        int power = 0;
        count += parseSaddle(keyword, power) ? 1 : 0;
    }
    for (const QString &keyword : face.keywords) {
        count += CraftSpec::parse(keyword).present ? 1 : 0;
    }
    return count;
}

AttachSpec AttachSpec::parse(const CardFace &face)
{
    AttachSpec spec;
    for (const QString &keyword : face.keywords) {
        Enchant enchant;
        Equip equip;
        if (parseEnchant(keyword, enchant)) {
            spec.enchants.append(enchant);
        } else if (parseEquip(keyword, equip)) {
            spec.equips.append(equip);
        }
    }
    for (const ScriptAbility &line : face.abilities) {
        Ability ability;
        if (parseAbility(&face, line, ability)) {
            spec.abilities.append(ability);
        }
    }
    return spec;
}

bool AttachSpec::isSupported() const
{
    for (const Enchant &e : enchants) {
        if (!e.isSupported()) {
            return false;
        }
    }
    for (const Equip &e : equips) {
        if (!e.isSupported()) {
            return false;
        }
    }
    for (const Ability &a : abilities) {
        if (!a.isSimple()) {
            return false;
        }
    }
    return true;
}

QList<SharesTypeWithHostChoice> parseSharesTypeWithHostChoices(const QString &choices)
{
    static const QString marker = QStringLiteral(".sharesCardTypeWith AttachedBy Targeted.");
    QList<SharesTypeWithHostChoice> out;
    for (const QString &alt : choices.split(QLatin1Char(','))) {
        const int at = alt.indexOf(marker);
        if (at <= 0) {
            return {};
        }
        SharesTypeWithHostChoice one;
        one.selector = alt.left(at).trimmed();
        one.hostType = alt.mid(at + marker.size()).trimmed();
        if (one.selector.isEmpty() || one.hostType.isEmpty() || one.hostType.contains(QLatin1Char('.')) ||
            one.hostType.contains(QLatin1Char(' '))) {
            return {};
        }
        out.append(one);
    }
    return out;
}

} // namespace rules
