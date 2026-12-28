// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_SEEK_MAKE_CARD_H
#define COCKATRICE_RULES_EFFECTS_SEEK_MAKE_CARD_H

#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

struct ScriptAbility;

class EffectRegistry;

/// Seek and MakeCard: the support side. The resolve sides are game/effects/seek_handler.cpp and make_card_handler.cpp.
void registerSeekChecks(EffectRegistry &registry);
void registerMakeCardChecks(EffectRegistry &registry);

/// A Draft `Spellbook$` list: the distinct card names, comma-separated in the script.
QStringList draftSpellbook(const QString &spellbook);

/// The selectors of a Seek `Types$` list: one per comma-separated entry, each seeked separately.
QStringList seekTypesList(const QString &types);

/// The zones (ZoneNames values) a MakeCard `Zone$` value may name in the automated shape, by Forge name; empty
/// otherwise. `Library` is "deck": the conjured cards go into the caster's library (random places, or the top with
/// `LibraryPosition$ 0`).
QString makeCardZone(const QString &forgeZone);

/// MADE-CARD-ATTACKING: whether @p make is a `MakeCard | RememberMade$ True` onto the battlefield (one card) whose
/// next link is `ChangeCombatants | Defined$ Remembered | Attacking$ True` (its own gate being the made card under the
/// caster's control, true by construction) and after which the chain only clears the memory. That is the one chain the
/// server runs: the made card enters combat attacking the player its controller picks (CR 508.4).
bool makeCardEntersAttacking(const ScriptAbility &make, const QMap<QString, QString> &svars);

/// DOUBLE-TEAM: whether @p make is `MakeCard | DefinedName$ Self | Zone$ Hand | Conjure$ True | RememberMade$ True`
/// followed by `Bookkeeping | RememberObjects$ Self`, an `Animate | Duration$ Perpetual | Defined$ Remembered |
/// RemoveKeywords$ ...` and a `Cleanup | ClearRemembered$ True`: a duplicate of the source goes to the hand and both
/// cards perpetually lose the keywords. The only chain in which the server reads the made card.
bool makeCardDuplicatesSelf(const ScriptAbility &make, const QMap<QString, QString> &svars);

/// Whether @p ability is the ChangeCombatants link of a chain @p makeCardEntersAttacking accepts.
bool changeCombatantsAfterMadeCard(const ScriptAbility &ability, const QMap<QString, QString> &svars);

} // namespace rules

#endif
