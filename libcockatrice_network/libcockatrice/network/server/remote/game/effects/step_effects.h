#ifndef SERVER_STEP_EFFECTS_H
#define SERVER_STEP_EFFECTS_H

// What executing a planned step needs: the StepOp interface and the state of the resolve that is running its steps.

#include "../effect_support_card_snapshot.h"
#include "../resolve_pause.h"
#include "resolve_step.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <functional>
#include <memory>

class Event_GameLogNotice;
class Server_Game;
struct ResolveRecord;

namespace rules
{
class CardScriptLibrary;
}

namespace resolvearms
{

/// The resolve the steps run in. Every member outlives the step loop.
struct StepRun
{
    const QSet<const Server_Card *> &killed;
    Server_Game *const &game;
    GameEventStorage &ges;
    ResolveRecord &record;
    Server_Player *const &caster;
    Server_Card *const &card;
    const rules::CardScriptLibrary &library;
    const QList<Server_Player *> &players;
    Server_Card *const &sourcePermanent;
    const bool &pausing;
    const QList<Server_Card *> &damageOrder;
    QMap<const Server_Card *, int> &dealt;
    QList<Event_GameLogNotice> &notices;
    QHash<const Server_Card *, resolvepause::SavedCardRef> &stepRemaps;
    QHash<int, QList<Server_Card *>> &tokenGroupCards;
    std::function<void(const Step &, Server_Player *, Server_Card *, int)> noteDamage;
    const std::shared_ptr<std::function<void(const Step &)>> &leaveRunner;
};

class StepOp
{
public:
    /// Does the step's work, adding its undo steps to the resolve's record.
    virtual void execute(Step &step, StepRun &run) const = 0;
    /// A hit: a skipped one leaves its creature undealt.
    virtual bool isDamage() const
    {
        return false;
    }
    /// A leave step: creatures that were not dealt their damage after all stay out of it.
    virtual bool dropsSurvivors() const
    {
        return false;
    }
    /// A save for a dying creature, dropped when the creature survives anyway.
    virtual bool isShield() const
    {
        return false;
    }

protected:
    ~StepOp() = default;
};

} // namespace resolvearms

#endif
