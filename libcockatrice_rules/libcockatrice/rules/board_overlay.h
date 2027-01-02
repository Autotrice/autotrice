// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_BOARD_OVERLAY_H
#define COCKATRICE_RULES_BOARD_OVERLAY_H

#include "count_expr.h"
#include "static_condition.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/**
 * Immutable-base read-only overlay over a shared @ref BoardView.
 *
 * Callers that only need to override per-query scalars (life, X paid, chosen number, source counters, turn history,
 * etc.), player stats, or uniform controller-id flags (`defenderPlayerId`, `triggeredAttackerControllerId`,
 * `chosenPlayerId` on graveyards) wrap a `std::shared_ptr<const BoardView>` instead of copying or detaching the base
 * board's card lists. The base pointer is strictly `const`, so cached boards can never be mutated through an overlay.
 */
class BoardOverlay
{
public:
    explicit BoardOverlay(std::shared_ptr<const BoardView> base);
    BoardOverlay(const BoardOverlay &other);
    BoardOverlay &operator=(const BoardOverlay &other);
    BoardOverlay(BoardOverlay &&) noexcept;
    BoardOverlay &operator=(BoardOverlay &&) noexcept;
    ~BoardOverlay();

    [[nodiscard]] const std::shared_ptr<const BoardView> &base() const
    {
        return base_;
    }
    [[nodiscard]] bool hasOverrides() const
    {
        return static_cast<bool>(overrides_);
    }

    /// Materializes a view with overrides applied while keeping all base card-list buffers implicitly shared
    /// (zero card-list detach). Callers with no overrides should fast-path directly to `*base()`.
    [[nodiscard]] BoardView materialize() const;

    // Convenience accessors for the handful of fields callers inspect while building an overlay.
    [[nodiscard]] std::optional<int> chosenNumber() const;
    [[nodiscard]] std::optional<int> spellsCastThisGame() const;
    [[nodiscard]] std::shared_ptr<const TurnHistory> turnHistory() const;

    BoardOverlay &setYourTurn(std::optional<bool> value);
    BoardOverlay &setYourLife(std::optional<int> value);
    BoardOverlay &setStartingLife(std::optional<int> value);
    BoardOverlay &setStartingPlayer(std::optional<bool> value);
    BoardOverlay &setYourTurns(std::optional<int> value);
    BoardOverlay &setInOwnMainPhase(std::optional<bool> value);
    BoardOverlay &setIsNight(std::optional<bool> value);
    BoardOverlay &setEnduringStoryLatched(std::optional<bool> value);
    BoardOverlay &setXPaid(std::optional<int> value);
    BoardOverlay &setChosenNumber(std::optional<int> value);
    BoardOverlay &setAnnouncedCounts(QList<int> value);
    BoardOverlay &setTimesKicked(std::optional<int> value);
    BoardOverlay &setTimesCostRepeated(std::optional<int> value);
    BoardOverlay &setBargained(std::optional<bool> value);
    BoardOverlay &setForetold(std::optional<bool> value);
    BoardOverlay &setChosenColor(QString value);
    BoardOverlay &setManaSpent(std::optional<QList<int>> value);
    BoardOverlay &setCommanderCasts(std::optional<int> value);
    BoardOverlay &setSpellsCastThisGame(std::optional<int> value);
    BoardOverlay &setTriggeredSpellManaSpent(std::optional<int> value);
    BoardOverlay &setTriggerOpponentsAttackedCount(std::optional<int> value);
    BoardOverlay &setTriggeredCard(std::optional<CardFacts> value);
    BoardOverlay &setRemembered(std::optional<QList<CardFacts>> value);
    BoardOverlay &setRememberedPlayerCount(std::optional<int> value);
    BoardOverlay &setPaidExiled(std::optional<QList<CardFacts>> value);
    BoardOverlay &setSourceCounters(std::optional<QMap<QString, int>> value);
    BoardOverlay &setSourceStoredRolls(std::optional<QList<int>> value);
    BoardOverlay &setSourceCard(std::optional<CardFacts> value);
    BoardOverlay &setSourcePower(std::optional<int> value);
    BoardOverlay &setSourceToughness(std::optional<int> value);
    BoardOverlay &setSourceKey(std::optional<QPair<quintptr, int>> value);
    BoardOverlay &setSourceIdentity(std::optional<quintptr> value);
    BoardOverlay &setPlayerCount(std::optional<int> value);
    BoardOverlay &setOpponentCount(std::optional<int> value);
    BoardOverlay &setPlayerStats(QList<PlayerStats> value);
    BoardOverlay &setChosenPlayer(int playerId, bool playerLeft, bool markGraveyards = false);
    BoardOverlay &setAttackedPlayerIds(std::optional<QList<int>> value);
    BoardOverlay &setTriggeredAttackerControllerId(std::optional<int> value);
    BoardOverlay &setTriggeredPlayer(std::optional<int> id, std::optional<int> hand, std::optional<int> life);
    BoardOverlay &setTurnHistory(std::shared_ptr<const TurnHistory> value);
    BoardOverlay &setViewerId(int value);
    BoardOverlay &setOpponentIds(QList<int> value);
    BoardOverlay &setYourHand(std::optional<QList<CardFacts>> value);
    BoardOverlay &setYourLibrary(std::optional<QList<CardFacts>> value);
    BoardOverlay &setDefenderPlayerId(std::optional<int> value);

private:
    struct Overrides;
    Overrides &ensureOverrides();

    std::shared_ptr<const BoardView> base_;
    std::unique_ptr<Overrides> overrides_;
};

} // namespace rules

#endif
