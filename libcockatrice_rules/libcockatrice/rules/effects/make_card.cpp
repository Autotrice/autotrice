// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// MakeCard: the support side. The resolve side is game/effects/make_card_handler.cpp in the network library.
// The caster conjures Amount (default 1) copies of the card `Name$` names into their hand, graveyard, exile or
// battlefield. The name is a literal (the server needs its script to know the card exists). `DefinedName$` (a chosen or
// triggering card), `Spellbook$` and `Booster$` stay manual. `Name$ ChosenName` conjures the name a NameCard link of
// the same resolve chose (Q3c; ChooseSpec::parse accepts it as the only reader of that name). `Zone$ Battlefield` puts
// the card onto the caster's battlefield; `Zone$ Library` puts it into their library at a random place
// (`LibraryPosition$ 0`: on top). `Tapped$ True` makes those battlefield cards enter tapped.

#include "../effect_registry.h"
#include "../zone_move_spec.h"
#include "seek_make_card.h"

namespace rules
{

QString makeCardZone(const QString &forgeZone)
{
    // The zones a conjured card can be made in, named by the shared zone-word reader (ZoneMoveSpec): the server's
    // make_card_handler knows these five and nothing else.
    static const QStringList conjurable = {QStringLiteral("hand"), QStringLiteral("grave"), QStringLiteral("rfg"),
                                           QStringLiteral("table"), QStringLiteral("deck")};
    const QString zone = ZoneMoveSpec::serverZoneName(forgeZone);
    return conjurable.contains(zone) ? zone : QString();
}

QStringList seekTypesList(const QString &types)
{
    QStringList out;
    for (const QString &part : types.split(QLatin1Char(','))) {
        out.append(part.trimmed());
    }
    return out;
}

QStringList draftSpellbook(const QString &spellbook);

namespace
{

QStringList
checkMakeCard(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars = nullptr)
{
    static const QSet<QString> allowed = {"Name",    "Amount",          "Zone",  "Conjure", "RememberMade",
                                          "Defined", "LibraryPosition", "Tapped"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:MakeCard"));
    }
    if (ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
        reasons.append(QStringLiteral("makecard:player"));
    }
    const QString name = ability.param(QStringLiteral("Name")).trimmed();
    // Q3c: `Name$ ChosenName` conjures the name a NameCard link of the same face chose (ChooseSpec stops the name
    // being read in any other way); the server refuses at resolve when no such link ran first.
    bool namedByLink = false;
    if (name == QLatin1String("ChosenName") && svars) {
        for (const QString &text : *svars) {
            const ScriptAbility link = ScriptAbility::parse(text);
            namedByLink = namedByLink || (link.isValid() && link.api == QLatin1String("NameCard"));
        }
    }
    if (name.isEmpty() || (name == QLatin1String("ChosenName") && !namedByLink)) {
        reasons.append(QStringLiteral("makecard:name"));
    }
    if (ability.param(QStringLiteral("Conjure")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("makecard:not-conjure"));
    }
    if (makeCardZone(ability.param(QStringLiteral("Zone")).trimmed()).isEmpty()) {
        reasons.append(
            QStringLiteral("zone:MakeCard.%1").arg(ability.param(QStringLiteral("Zone"), QStringLiteral("none"))));
    }
    if (ability.has(QStringLiteral("LibraryPosition")) &&
        (ability.param(QStringLiteral("Zone")).trimmed() != QLatin1String("Library") ||
         ability.param(QStringLiteral("LibraryPosition")).trimmed() != QLatin1String("0"))) {
        reasons.append(QStringLiteral("param:MakeCard.LibraryPosition"));
    }
    // TAPPED: a conjured permanent enters the battlefield tapped. Off the battlefield a tap flag changes nothing,
    // so only the battlefield form is read; the handler taps the cards it makes there.
    const QString tapped = ability.param(QStringLiteral("Tapped")).trimmed();
    if (tapped == QLatin1String("True")) {
        if (makeCardZone(ability.param(QStringLiteral("Zone")).trimmed()) != QLatin1String("table")) {
            reasons.append(QStringLiteral("param:MakeCard.Tapped"));
        }
    } else if (!tapped.isEmpty() && tapped != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:MakeCard.Tapped"));
    }
    if (ability.has(QStringLiteral("Amount"))) {
        bool ok = false;
        const int n = ability.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
        if (!ok || n < 1 || n > 20) {
            reasons.append(QStringLiteral("expr:MakeCard.Amount"));
        }
    }
    return reasons;
}

// Draft (Alchemy): the caster is offered up to three cards drawn at random from `Spellbook$` and conjures the one they
// pick into their hand. Only that plain form is read: `RememberDrafted$` (the drafted card does not exist while the
// chain is planned) and every other parameter stay manual.
QStringList checkDraft(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> * = nullptr)
{
    static const QSet<QString> allowed = {"Spellbook"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:Draft"));
    }
    if (draftSpellbook(ability.param(QStringLiteral("Spellbook"))).isEmpty()) {
        reasons.append(QStringLiteral("param:Draft.Spellbook"));
    }
    return reasons;
}

} // namespace

QStringList draftSpellbook(const QString &spellbook)
{
    QStringList names;
    for (const QString &part : spellbook.split(QLatin1Char(','))) {
        // Forge writes a comma inside a card name as ';' (the list itself is comma-separated).
        const QString name = QString(part).replace(QLatin1Char(';'), QLatin1Char(',')).trimmed();
        if (!name.isEmpty() && !names.contains(name)) {
            names.append(name);
        }
    }
    return names;
}

void registerMakeCardChecks(EffectRegistry &registry)
{
    EffectCheck makeCard;
    makeCard.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkMakeCard(ability, playerChosen);
    };
    makeCard.checkWithSvars = checkMakeCard;
    makeCard.changesHand = true;
    makeCard.changesBoard = true;
    registry.add(QStringLiteral("MakeCard"), makeCard);

    EffectCheck draft;
    draft.check = [](const ScriptAbility &ability, bool playerChosen) { return checkDraft(ability, playerChosen); };
    draft.checkWithSvars = checkDraft;
    draft.changesHand = true;
    registry.add(QStringLiteral("Draft"), draft);
}

} // namespace rules
