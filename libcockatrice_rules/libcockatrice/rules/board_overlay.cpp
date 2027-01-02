// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "board_overlay.h"

namespace rules
{

struct BoardOverlay::Overrides
{
    std::optional<std::optional<bool>> yourTurn;
    std::optional<std::optional<int>> yourLife;
    std::optional<std::optional<int>> startingLife;
    std::optional<std::optional<bool>> startingPlayer;
    std::optional<std::optional<int>> yourTurns;
    std::optional<std::optional<bool>> inOwnMainPhase;
    std::optional<std::optional<bool>> isNight;
    std::optional<std::optional<bool>> enduringStoryLatched;
    std::optional<std::optional<int>> xPaid;
    std::optional<std::optional<int>> chosenNumber;
    std::optional<QList<int>> announcedCounts;
    std::optional<std::optional<int>> timesKicked;
    std::optional<std::optional<int>> timesCostRepeated;
    std::optional<std::optional<bool>> bargained;
    std::optional<std::optional<bool>> foretold;
    std::optional<QString> chosenColor;
    std::optional<std::optional<QList<int>>> manaSpent;
    std::optional<std::optional<int>> commanderCasts;
    std::optional<std::optional<int>> spellsCastThisGame;
    std::optional<std::optional<int>> triggeredSpellManaSpent;
    std::optional<std::optional<int>> triggerOpponentsAttackedCount;
    std::optional<std::optional<CardFacts>> triggeredCard;
    std::optional<std::optional<QList<CardFacts>>> remembered;
    std::optional<std::optional<int>> rememberedPlayerCount;
    std::optional<std::optional<QList<CardFacts>>> paidExiled;
    std::optional<std::optional<QMap<QString, int>>> sourceCounters;
    std::optional<std::optional<QList<int>>> sourceStoredRolls;
    std::optional<std::optional<CardFacts>> sourceCard;
    std::optional<std::optional<int>> sourcePower;
    std::optional<std::optional<int>> sourceToughness;
    std::optional<std::optional<QPair<quintptr, int>>> sourceKey;
    std::optional<std::optional<quintptr>> sourceIdentity;
    std::optional<std::optional<int>> playerCount;
    std::optional<std::optional<int>> opponentCount;
    std::optional<QList<PlayerStats>> playerStats;
    std::optional<int> chosenPlayerId;
    std::optional<bool> chosenPlayerLeft;
    std::optional<bool> chosenPlayerMarksGraveyards;
    std::optional<std::optional<QList<int>>> attackedPlayerIds;
    std::optional<std::optional<int>> triggeredAttackerControllerId;
    std::optional<std::optional<int>> triggeredPlayerId;
    std::optional<std::optional<int>> triggeredPlayerHand;
    std::optional<std::optional<int>> triggeredPlayerLife;
    std::optional<std::shared_ptr<const TurnHistory>> turnHistory;
    std::optional<int> viewerId;
    std::optional<QList<int>> opponentIds;
    std::optional<std::optional<QList<CardFacts>>> yourHand;
    std::optional<std::optional<QList<CardFacts>>> yourLibrary;
    std::optional<std::optional<int>> defenderPlayerId;
};

BoardOverlay::BoardOverlay(std::shared_ptr<const BoardView> base) : base_(std::move(base))
{
}

BoardOverlay::BoardOverlay(const BoardOverlay &other)
    : base_(other.base_), overrides_(other.overrides_ ? std::make_unique<Overrides>(*other.overrides_) : nullptr)
{
}

BoardOverlay &BoardOverlay::operator=(const BoardOverlay &other)
{
    if (this != &other) {
        base_ = other.base_;
        overrides_ = other.overrides_ ? std::make_unique<Overrides>(*other.overrides_) : nullptr;
    }
    return *this;
}

BoardOverlay::BoardOverlay(BoardOverlay &&) noexcept = default;
BoardOverlay &BoardOverlay::operator=(BoardOverlay &&) noexcept = default;
BoardOverlay::~BoardOverlay() = default;

BoardOverlay::Overrides &BoardOverlay::ensureOverrides()
{
    if (!overrides_) {
        overrides_ = std::make_unique<Overrides>();
    }
    return *overrides_;
}

BoardView BoardOverlay::materialize() const
{
    BoardView out = base_ ? *base_ : BoardView{};
    if (!overrides_) {
        return out;
    }
    const Overrides &ov = *overrides_;
    auto apply = [](const auto &opt, auto &dst) {
        if (opt) {
            dst = *opt;
        }
    };
    apply(ov.yourTurn, out.yourTurn);
    apply(ov.yourLife, out.yourLife);
    apply(ov.startingLife, out.startingLife);
    apply(ov.startingPlayer, out.startingPlayer);
    apply(ov.yourTurns, out.yourTurns);
    apply(ov.inOwnMainPhase, out.inOwnMainPhase);
    apply(ov.isNight, out.isNight);
    apply(ov.enduringStoryLatched, out.enduringStoryLatched);
    apply(ov.xPaid, out.xPaid);
    apply(ov.chosenNumber, out.chosenNumber);
    apply(ov.announcedCounts, out.announcedCounts);
    apply(ov.timesKicked, out.timesKicked);
    apply(ov.timesCostRepeated, out.timesCostRepeated);
    apply(ov.bargained, out.bargained);
    apply(ov.foretold, out.foretold);
    apply(ov.chosenColor, out.chosenColor);
    apply(ov.manaSpent, out.manaSpent);
    apply(ov.commanderCasts, out.commanderCasts);
    apply(ov.spellsCastThisGame, out.spellsCastThisGame);
    apply(ov.triggeredSpellManaSpent, out.triggeredSpellManaSpent);
    apply(ov.triggerOpponentsAttackedCount, out.triggerOpponentsAttackedCount);
    apply(ov.triggeredCard, out.triggeredCard);
    apply(ov.remembered, out.remembered);
    apply(ov.rememberedPlayerCount, out.rememberedPlayerCount);
    apply(ov.paidExiled, out.paidExiled);
    apply(ov.sourceCounters, out.sourceCounters);
    apply(ov.sourceStoredRolls, out.sourceStoredRolls);
    apply(ov.sourceCard, out.sourceCard);
    apply(ov.sourcePower, out.sourcePower);
    apply(ov.sourceToughness, out.sourceToughness);
    apply(ov.sourceKey, out.sourceKey);
    apply(ov.sourceIdentity, out.sourceIdentity);
    apply(ov.playerCount, out.playerCount);
    apply(ov.opponentCount, out.opponentCount);
    apply(ov.playerStats, out.playerStats);
    apply(ov.chosenPlayerId, out.chosenPlayerId);
    apply(ov.chosenPlayerLeft, out.chosenPlayerLeft);
    apply(ov.chosenPlayerMarksGraveyards, out.chosenPlayerMarksGraveyards);
    apply(ov.attackedPlayerIds, out.attackedPlayerIds);
    apply(ov.triggeredAttackerControllerId, out.triggeredAttackerControllerId);
    apply(ov.triggeredPlayerId, out.triggeredPlayerId);
    apply(ov.triggeredPlayerHand, out.triggeredPlayerHand);
    apply(ov.triggeredPlayerLife, out.triggeredPlayerLife);
    apply(ov.turnHistory, out.turnHistory);
    apply(ov.viewerId, out.viewerId);
    apply(ov.opponentIds, out.opponentIds);
    apply(ov.yourHand, out.yourHand);
    apply(ov.yourLibrary, out.yourLibrary);
    apply(ov.defenderPlayerId, out.defenderPlayerId);
    return out;
}

std::optional<int> BoardOverlay::chosenNumber() const
{
    if (overrides_ && overrides_->chosenNumber) {
        return *overrides_->chosenNumber;
    }
    return base_ ? base_->chosenNumber : std::nullopt;
}

std::optional<int> BoardOverlay::spellsCastThisGame() const
{
    if (overrides_ && overrides_->spellsCastThisGame) {
        return *overrides_->spellsCastThisGame;
    }
    return base_ ? base_->spellsCastThisGame : std::nullopt;
}

std::shared_ptr<const TurnHistory> BoardOverlay::turnHistory() const
{
    if (overrides_ && overrides_->turnHistory) {
        return *overrides_->turnHistory;
    }
    return base_ ? base_->turnHistory : nullptr;
}

BoardOverlay &BoardOverlay::setYourTurn(std::optional<bool> value)
{
    ensureOverrides().yourTurn = value;
    return *this;
}

BoardOverlay &BoardOverlay::setYourLife(std::optional<int> value)
{
    ensureOverrides().yourLife = value;
    return *this;
}

BoardOverlay &BoardOverlay::setStartingLife(std::optional<int> value)
{
    ensureOverrides().startingLife = value;
    return *this;
}

BoardOverlay &BoardOverlay::setStartingPlayer(std::optional<bool> value)
{
    ensureOverrides().startingPlayer = value;
    return *this;
}

BoardOverlay &BoardOverlay::setYourTurns(std::optional<int> value)
{
    ensureOverrides().yourTurns = value;
    return *this;
}

BoardOverlay &BoardOverlay::setInOwnMainPhase(std::optional<bool> value)
{
    ensureOverrides().inOwnMainPhase = value;
    return *this;
}

BoardOverlay &BoardOverlay::setIsNight(std::optional<bool> value)
{
    ensureOverrides().isNight = value;
    return *this;
}

BoardOverlay &BoardOverlay::setEnduringStoryLatched(std::optional<bool> value)
{
    ensureOverrides().enduringStoryLatched = value;
    return *this;
}

BoardOverlay &BoardOverlay::setXPaid(std::optional<int> value)
{
    ensureOverrides().xPaid = value;
    return *this;
}

BoardOverlay &BoardOverlay::setChosenNumber(std::optional<int> value)
{
    ensureOverrides().chosenNumber = value;
    return *this;
}

BoardOverlay &BoardOverlay::setAnnouncedCounts(QList<int> value)
{
    ensureOverrides().announcedCounts = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setTimesKicked(std::optional<int> value)
{
    ensureOverrides().timesKicked = value;
    return *this;
}

BoardOverlay &BoardOverlay::setTimesCostRepeated(std::optional<int> value)
{
    ensureOverrides().timesCostRepeated = value;
    return *this;
}

BoardOverlay &BoardOverlay::setBargained(std::optional<bool> value)
{
    ensureOverrides().bargained = value;
    return *this;
}

BoardOverlay &BoardOverlay::setForetold(std::optional<bool> value)
{
    ensureOverrides().foretold = value;
    return *this;
}

BoardOverlay &BoardOverlay::setChosenColor(QString value)
{
    ensureOverrides().chosenColor = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setManaSpent(std::optional<QList<int>> value)
{
    ensureOverrides().manaSpent = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setCommanderCasts(std::optional<int> value)
{
    ensureOverrides().commanderCasts = value;
    return *this;
}

BoardOverlay &BoardOverlay::setSpellsCastThisGame(std::optional<int> value)
{
    ensureOverrides().spellsCastThisGame = value;
    return *this;
}

BoardOverlay &BoardOverlay::setTriggeredSpellManaSpent(std::optional<int> value)
{
    ensureOverrides().triggeredSpellManaSpent = value;
    return *this;
}

BoardOverlay &BoardOverlay::setTriggerOpponentsAttackedCount(std::optional<int> value)
{
    ensureOverrides().triggerOpponentsAttackedCount = value;
    return *this;
}

BoardOverlay &BoardOverlay::setTriggeredCard(std::optional<CardFacts> value)
{
    ensureOverrides().triggeredCard = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setRemembered(std::optional<QList<CardFacts>> value)
{
    ensureOverrides().remembered = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setRememberedPlayerCount(std::optional<int> value)
{
    ensureOverrides().rememberedPlayerCount = value;
    return *this;
}

BoardOverlay &BoardOverlay::setPaidExiled(std::optional<QList<CardFacts>> value)
{
    ensureOverrides().paidExiled = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setSourceCounters(std::optional<QMap<QString, int>> value)
{
    ensureOverrides().sourceCounters = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setSourceStoredRolls(std::optional<QList<int>> value)
{
    ensureOverrides().sourceStoredRolls = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setSourceCard(std::optional<CardFacts> value)
{
    ensureOverrides().sourceCard = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setSourcePower(std::optional<int> value)
{
    ensureOverrides().sourcePower = value;
    return *this;
}

BoardOverlay &BoardOverlay::setSourceToughness(std::optional<int> value)
{
    ensureOverrides().sourceToughness = value;
    return *this;
}

BoardOverlay &BoardOverlay::setSourceKey(std::optional<QPair<quintptr, int>> value)
{
    ensureOverrides().sourceKey = value;
    return *this;
}

BoardOverlay &BoardOverlay::setSourceIdentity(std::optional<quintptr> value)
{
    ensureOverrides().sourceIdentity = value;
    return *this;
}

BoardOverlay &BoardOverlay::setPlayerCount(std::optional<int> value)
{
    ensureOverrides().playerCount = value;
    return *this;
}

BoardOverlay &BoardOverlay::setOpponentCount(std::optional<int> value)
{
    ensureOverrides().opponentCount = value;
    return *this;
}

BoardOverlay &BoardOverlay::setPlayerStats(QList<PlayerStats> value)
{
    ensureOverrides().playerStats = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setChosenPlayer(int playerId, bool playerLeft, bool markGraveyards)
{
    Overrides &ov = ensureOverrides();
    ov.chosenPlayerId = playerId;
    ov.chosenPlayerLeft = playerLeft;
    ov.chosenPlayerMarksGraveyards = markGraveyards;
    return *this;
}

BoardOverlay &BoardOverlay::setAttackedPlayerIds(std::optional<QList<int>> value)
{
    ensureOverrides().attackedPlayerIds = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setTriggeredAttackerControllerId(std::optional<int> value)
{
    ensureOverrides().triggeredAttackerControllerId = value;
    return *this;
}

BoardOverlay &BoardOverlay::setTriggeredPlayer(std::optional<int> id, std::optional<int> hand, std::optional<int> life)
{
    Overrides &ov = ensureOverrides();
    ov.triggeredPlayerId = id;
    ov.triggeredPlayerHand = hand;
    ov.triggeredPlayerLife = life;
    return *this;
}

BoardOverlay &BoardOverlay::setTurnHistory(std::shared_ptr<const TurnHistory> value)
{
    ensureOverrides().turnHistory = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setViewerId(int value)
{
    ensureOverrides().viewerId = value;
    return *this;
}

BoardOverlay &BoardOverlay::setOpponentIds(QList<int> value)
{
    ensureOverrides().opponentIds = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setYourHand(std::optional<QList<CardFacts>> value)
{
    ensureOverrides().yourHand = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setYourLibrary(std::optional<QList<CardFacts>> value)
{
    ensureOverrides().yourLibrary = std::move(value);
    return *this;
}

BoardOverlay &BoardOverlay::setDefenderPlayerId(std::optional<int> value)
{
    ensureOverrides().defenderPlayerId = value;
    return *this;
}

} // namespace rules
