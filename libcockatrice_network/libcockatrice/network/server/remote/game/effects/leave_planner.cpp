// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "leave_planner.h"

#include "../server_card.h"
#include "../server_game.h"
#include "../server_player.h"
#include "replacement_body.h"

#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;
using effectsupport::findOwner;
using effectsupport::forgeZone;
using effectsupport::moveVerdict;

namespace leaveplanner
{

LeavePlanner::LeavePlanner(Server_Game *_game,
                           const rules::CardScriptLibrary &_library,
                           const QList<Server_Player *> &_players,
                           QList<Step> &_steps,
                           std::function<bool(const PromptSpec &, QStringList &)> _ask)
    : game(_game), library(_library), players(_players), steps(_steps), ask(std::move(_ask))
{
}

QString LeavePlanner::leave(Server_Card *permanent, Server_Player *battlefield, Step &step, bool mayAsk)
{
    if (leaving.contains(permanent)) {
        return QStringLiteral("%1 would leave the battlefield twice; resolve it by hand").arg(nameOf(permanent));
    }
    if (!lethalPhase && plannedDamage && plannedDamage->contains(permanent)) {
        return QStringLiteral("%1 is damaged and would also leave the battlefield; resolve it by hand")
            .arg(nameOf(permanent));
    }
    Server_Player *owner = nullptr;
    const QString reason = findOwner(game, permanent, battlefield, owner);
    QList<std::shared_ptr<PlannedEffect>> followUp;
    const effectsupport::MoveFollowUpPlanner planFollowUp = [&](const effectsupport::MoveFollowUp &body) {
        return effecthandlers::planMoveBodyFollowUp(game, library, players, ask, body, battlefield, owner, followUp);
    };
    effectsupport::MoveVerdict verdict =
        moveVerdict(library, players, permanent, battlefield, owner, QStringLiteral("Battlefield"),
                    forgeZone(step.destination), effectsupport::DiscardCause::Unknown, false, planFollowUp);
    if (verdict.blocker && mayAsk && reason.isEmpty() && steps.isEmpty() && !verdict.choices.isEmpty() &&
        step.destination == QLatin1String(ZoneNames::GRAVE)) {
        if (!effectsupport::askMoveChoice(verdict, permanent, battlefield->getPlayerId(), false, ask)) {
            return QStringLiteral("asking");
        }
        effectsupport::planMoveFollowUp(verdict, planFollowUp);
    }
    if (verdict.blocker) {
        return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(verdict.blocker));
    }
    if (reason.isEmpty()) {
        leaving.insert(permanent);
        leavingTo.insert(permanent, verdict.redirector ? verdict.zone : step.destination);
        if (verdict.redirector) {
            // An automated move to a graveyard that a replacement sends elsewhere: its own step per
            // destination, so the notice and the undo name where the cards actually went.
            const std::pair<QString, int> key{verdict.zone, verdict.libraryPosition};
            auto it = redirectedSteps.find(key);
            if (it == redirectedSteps.end()) {
                Step redirected{Step::LeaveBattlefield, {}, 0};
                redirected.destination = verdict.zone;
                redirected.x = verdict.libraryPosition;
                redirected.shuffle = verdict.shuffle;
                redirected.redirector = verdict.redirector;
                redirected.sacrificed = step.sacrificed;
                redirected.destroyed = step.destroyed;
                redirected.causerId = step.causerId;
                redirected.exploiter = step.exploiter;
                it = redirectedSteps.insert(key, redirected);
            } else {
                it->sacrificed = it->sacrificed || step.sacrificed;
                it->destroyed = it->destroyed || step.destroyed;
            }
            it->cards[{battlefield, owner}].append(permanent);
            it->followUps.append(followUp);
        } else {
            step.cards[{battlefield, owner}].append(permanent);
        }
    }
    return reason;
}

} // namespace leaveplanner
