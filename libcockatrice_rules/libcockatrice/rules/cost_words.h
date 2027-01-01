// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COST_WORDS_H
#define COCKATRICE_RULES_COST_WORDS_H

#include "cost.h"

#include <QString>

/// English words for a script's `Cost$` (`2 G T Sac<1/CARDNAME>` → `{2}{G}, {T}, Sacrifice Rootbound Crag`), for prose
/// the server writes. For display only: code that decides how a cost is paid reads the raw string. A port of the web
/// client's costWords.ts with its en_US strings; tests/rules/cost_words_test.cpp holds the same cases.
namespace rules
{

/// A whole cost as a card would print it. An empty @p cardName reads as "this card".
QString costInWords(const QString &costText, const QString &cardName);

/// One part of a parsed cost.
QString costPartInWords(const CostPart &part, const QString &cardName);

/// A selector or description sent on its own (`Creature.Other` → "another creature"), keeping a lead such as
/// "card to discard: ".
QString costSelectorInWords(const QString &text, const QString &cardName);

/// Replaces the raw cost parts inside a line the server wrote ("Cycling PayLife<2>"), leaving everything else alone.
QString proseCostInWords(const QString &text, const QString &cardName);

} // namespace rules

#endif // COCKATRICE_RULES_COST_WORDS_H
