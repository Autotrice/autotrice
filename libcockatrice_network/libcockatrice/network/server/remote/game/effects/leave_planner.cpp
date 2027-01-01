// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "leave_planner.h"

#include "../effect_support_card_snapshot.h"
#include "../effect_support_move_verdict.h"
#include "../server_card.h"
#include "../server_game.h"
#include "../server_player.h"
#include "replacement_body.h"

#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;
using effectsupport::findOwner;
using effectsupport::forgeZone;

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
    effectsupport::AutomatedMoveOptions options;
    options.planFollowUp = planFollowUp;
    options.sacrifice = step.sacrificed;
    options.ask = ask;
    options.chooserId = battlefield->getPlayerId();
    options.mayAskChoice = [&](const effectsupport::MoveVerdict &verdict) {
        return mayAsk && reason.isEmpty() && steps.isEmpty() && !verdict.choices.isEmpty() &&
               step.destination == QLatin1String(ZoneNames::GRAVE);
    };
    effectsupport::AutomatedMoveResult result =
        effectsupport::automatedMove(library, players, permanent, battlefield, owner, QStringLiteral("Battlefield"),
                                     forgeZone(step.destination), options);
    effectsupport::MoveVerdict &verdict = result.verdict;
    if (result.pending) {
        return QStringLiteral("asking");
    }
    if (verdict.blocker) {
        return result.refusal.isEmpty()
                   ? QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(verdict.blocker))
                   : result.refusal;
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
                Step redirected{stepkind::LeaveBattlefield, {}, 0};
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

QString LeavePlanner::claimSave(const Server_Card *card, bool checkDamage, bool regenerate)
{
    if (regenerating.contains(card) ||
        (checkDamage && plannedDamage && plannedDamage->contains(const_cast<Server_Card *>(card)))) {
        return (regenerate ? QStringLiteral("%1 would regenerate twice; resolve it by hand")
                           : QStringLiteral("%1 would be saved twice; resolve it by hand"))
            .arg(nameOf(card));
    }
    regenerating.insert(card);
    return {};
}

QString LeavePlanner::saveByUmbra(Server_Card *card,
                                  Server_Player *controller,
                                  Server_Card *aura,
                                  Step &step,
                                  QList<Step> &saves,
                                  const QSet<const Server_Card *> &leavingBefore,
                                  bool sacrifice)
{
    if (sacrifice) {
        // The Aura is sacrificed by its own step (umbraSave), apart from this destroy: it is not destroyed.
        if (leaving.contains(aura)) {
            return QStringLiteral("%1 also leaves in this effect; resolve it by hand").arg(nameOf(aura));
        }
        // Planned as leaving: a later target, sweep match or link that would move the Aura too is refused as
        // leaving twice instead of destroying it a second time.
        leaving.insert(aura);
        saves.append(hooks.umbraStep(card, controller, aura, true));
        return {};
    }
    if (!hooks.indestructible(aura)) {
        auto *auraController = qobject_cast<Server_Player *>(aura->getZone()->getPlayer());
        if (!auraController) {
            return QStringLiteral("%1 has no controller to move it; resolve it by hand").arg(nameOf(aura));
        }
        if (hooks.couldBeSaved(auraController, aura)) {
            return QStringLiteral("%1 could itself be saved from destruction; resolve it by hand").arg(nameOf(aura));
        }
        if (!leaving.contains(aura) || leavingBefore.contains(aura)) {
            if (const QString reason = leave(aura, auraController, step, true); hooks.halted() || !reason.isEmpty()) {
                return reason;
            }
        }
        if (hooks.guardActive() && leavingTo.value(aura) != step.destination) {
            // Left to the players: a conditional destroy whose Aura leaves apart from the rest.
            return QStringLiteral("%1 would go to another zone and the effect has a condition; resolve it by hand")
                .arg(nameOf(aura));
        }
    }
    saves.append(hooks.umbraStep(card, controller, nullptr, false));
    return {};
}

} // namespace leaveplanner
