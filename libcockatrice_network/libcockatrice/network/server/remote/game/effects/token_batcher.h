#ifndef SERVER_TOKEN_BATCHER_H
#define SERVER_TOKEN_BATCHER_H

// RESOLVER-SPLIT: the enter plans of the tokens a resolve makes. The passes of one RepeatEach that only make tokens
// enter as one batch (CR 616.1: they are one event), so their enter plans wait in the TokenBatcher and commit together
// once the last pass has made its tokens. Any other Token link commits its plan at once.

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_enter_event.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_player.h"
#include "resolve_step.h"

#include <QList>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

namespace resolvearms
{

class CommitTokenEnterEffect : public PlannedEffect
{
public:
    CommitTokenEnterEffect(Server_Game *_game,
                           const rules::CardScriptLibrary *_library,
                           int _createStepCount,
                           QList<EnterPlan> _plans)
        : game(_game), library(_library), createStepCount(_createStepCount), plans(std::move(_plans))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!game || !library || createStepCount <= 0) {
            return;
        }
        QList<int> stepIndices;
        for (int i = undoSteps.size() - 1; i >= 0 && stepIndices.size() < createStepCount; --i) {
            const ResolveUndoStep &st = undoSteps.at(i);
            if (st.kind == ResolveUndoStep::CreateTokens) {
                stepIndices.prepend(i);
            } else if (st.kind != ResolveUndoStep::EotBuff) {
                break;
            }
        }
        QList<Server_Card *> createdCards;
        QList<Server_Player *> controllers;
        for (int idx : stepIndices) {
            const ResolveUndoStep &st = undoSteps.at(idx);
            Server_Player *owner = qobject_cast<Server_Player *>(game->getPlayers().value(st.playerId, nullptr));
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            for (int tokenId : st.createdTokenIds) {
                if (Server_Card *token = table ? table->getCard(tokenId) : nullptr) {
                    createdCards.append(token);
                    controllers.append(owner);
                }
            }
        }
        if (createdCards.isEmpty()) {
            return;
        }
        {
            serverrules::BoardEvalScope evalScope(game, *library);
            for (Server_Card *token : createdCards) {
                if (!game->enteredCards().contains(token)) {
                    game->noteEntered(token);
                }
            }
        }
        while (plans.size() < createdCards.size() && !plans.isEmpty()) {
            plans.append(plans.last());
        }
        EnterBatch::commitPreMove(game, *library, createdCards, controllers, plans, ges, undoSteps);
    }

private:
    Server_Game *game;
    const rules::CardScriptLibrary *library;
    int createStepCount = 0;
    QList<EnterPlan> plans;
};

/// Holds the enter plans of the token passes of one RepeatEach until the last pass has made its tokens.
class TokenBatcher
{
public:
    TokenBatcher(Server_Game *_game, const rules::CardScriptLibrary *_library) : game(_game), library(_library)
    {
    }

    /// The RepeatEach group whose plans wait here, or -1.
    int group() const
    {
        return deferredGroup;
    }

    /// Whether plans of @p repeatGroup may join the batch (none waits, or the waiting ones are the same group's).
    bool accepts(int repeatGroup) const
    {
        return deferredGroup < 0 || deferredGroup == repeatGroup;
    }

    /// Holds @p plans (made by @p createSteps CreateTokens steps) for the group's last pass.
    void defer(int repeatGroup, const QList<EnterPlan> &plans, int createSteps)
    {
        deferredGroup = repeatGroup;
        deferredPlans.append(plans);
        deferredCreateSteps += createSteps;
    }

    /// Appends the commit step for the waiting plans, if any.
    void flush(QList<Step> &steps)
    {
        if (deferredPlans.isEmpty()) {
            return;
        }
        commitNow(steps, std::move(deferredPlans), deferredCreateSteps);
        deferredPlans.clear();
        deferredCreateSteps = 0;
        deferredGroup = -1;
    }

    /// Appends a commit step for @p plans now.
    void commitNow(QList<Step> &steps, QList<EnterPlan> plans, int createSteps)
    {
        Step commitStep{Step::Handler, {}, 0};
        commitStep.effect = std::make_shared<CommitTokenEnterEffect>(game, library, createSteps, std::move(plans));
        steps.append(commitStep);
    }

private:
    Server_Game *game;
    const rules::CardScriptLibrary *library;
    QList<EnterPlan> deferredPlans;
    int deferredCreateSteps = 0;
    int deferredGroup = -1;
};

} // namespace resolvearms

#endif
