// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef SERVER_LEAVE_PLANNER_H
#define SERVER_LEAVE_PLANNER_H

// RESOLVER-SPLIT B5: the leave-the-battlefield planning of CardEffectResolver::resolve(): which cards already leave,
// where each goes, the cards a regeneration shield saves (claimSave), saveByUmbra, the steps a graveyard redirect
// splits off, and leave(), the one place a permanent is planned to leave. It is the resolver's own code moved out as
// is, its captured locals now members. The resolver keeps references to the state it reads afterwards.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_prompt.h"
#include "resolve_arms.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QPair>
#include <QSet>
#include <QString>
#include <functional>
#include <libcockatrice/rules/card_script_library.h>
#include <utility>

class Server_Card;
class Server_Game;
class Server_Player;

namespace leaveplanner
{

using resolvearms::Step;

class LeavePlanner
{
public:
    /// Everything is borrowed from the resolver and must outlive the planner. @p ask is the resolver's prompt hook.
    LeavePlanner(Server_Game *game,
                 const rules::CardScriptLibrary &library,
                 const QList<Server_Player *> &players,
                 QList<Step> &steps,
                 std::function<bool(const PromptSpec &, QStringList &)> ask);

    /// The damage the plan has marked (a damaged permanent can't also leave before the lethal pass). Set once the
    /// damage planner exists; null until then.
    void bindPlannedDamage(const QMap<Server_Card *, int> *damage)
    {
        plannedDamage = damage;
    }

    // Planner state. The resolver reads and writes it through references.
    QSet<const Server_Card *> leaving;                   ///< a card can only leave the battlefield once
    QHash<const Server_Card *, QString> leavingTo;       ///< and where the first planned move sends it
    QSet<const Server_Card *> regenerating;              ///< cards a shield saves in this resolve (once each)
    QMap<std::pair<QString, int>, Step> redirectedSteps; ///< leaving cards a graveyard redirect sends elsewhere
    bool lethalPhase = false; ///< the lethal-damage pass is running: damaged permanents may now leave

    /// F2-5: plans @p permanent leaving @p battlefield into @p step. With @p mayAsk, a move that two replacement lines
    /// change in different ways asks the permanent's controller which applies (before anything changes); not when an
    /// earlier step of this resolve has already changed the board. Returns the refusal, "asking" while a question is
    /// pending, or empty when the card now leaves.
    QString leave(Server_Card *permanent, Server_Player *battlefield, Step &step, bool mayAsk = false);

    /// What saveByUmbra needs from the resolver: the umbra step builder, the indestructible and "could itself be saved"
    /// checks, whether a conditional (guarded) link is pending, and whether a question has halted the plan.
    struct UmbraHooks
    {
        std::function<Step(Server_Card *, Server_Player *, Server_Card *, bool)> umbraStep;
        std::function<bool(const Server_Card *)> indestructible;
        std::function<bool(Server_Player *, Server_Card *)> couldBeSaved;
        std::function<bool()> guardActive;
        std::function<bool()> halted;
    };
    void bindUmbra(UmbraHooks _hooks)
    {
        hooks = std::move(_hooks);
    }

    /// Umbra armor (CR 702.89a) in a Destroy link: @p aura joins @p step, so it is destroyed at the same time as the
    /// rest and only once when the link destroys it too; @p card only loses its damage, by a step in @p saves (kept
    /// apart so a replacement choice can still be asked while nothing changed). @p leavingBefore: what the earlier
    /// links already move (an Aura in it is gone by now, so that stays manual). Check `halted` after it.
    QString saveByUmbra(Server_Card *card,
                        Server_Player *controller,
                        Server_Card *aura,
                        Step &step,
                        QList<Step> &saves,
                        const QSet<const Server_Card *> &leavingBefore,
                        bool sacrifice);

    /// Claims the one save (regeneration, shield or umbra) a card gets in this resolve. Returns the refusal when it
    /// was already claimed, or, with @p checkDamage, when the plan has marked damage on it; empty when claimed.
    QString claimSave(const Server_Card *card, bool checkDamage, bool regenerate = false);

private:
    Server_Game *game;
    const rules::CardScriptLibrary &library;
    const QList<Server_Player *> &players;
    QList<Step> &steps;
    std::function<bool(const PromptSpec &, QStringList &)> ask;
    const QMap<Server_Card *, int> *plannedDamage = nullptr;
    UmbraHooks hooks;
};

} // namespace leaveplanner

#endif
