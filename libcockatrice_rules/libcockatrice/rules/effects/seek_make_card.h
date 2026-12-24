// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_SEEK_MAKE_CARD_H
#define COCKATRICE_RULES_EFFECTS_SEEK_MAKE_CARD_H

#include <QString>
#include <QStringList>

namespace rules
{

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

} // namespace rules

#endif
