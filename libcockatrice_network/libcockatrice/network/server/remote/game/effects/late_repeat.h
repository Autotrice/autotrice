#ifndef SERVER_LATE_REPEAT_H
#define SERVER_LATE_REPEAT_H

// The late Repeat and RepeatEach markers of a resolve plan (RP1 / t8-818a): once the links before a marker are
// planned, the marker reads the planned state and splices its passes in (a Repeat also splices the marker again).
// They plan, execute and undo nothing: they rewrite the segment's links, and may pause the plan.

#include "../effect_handler.h"
#include "resolve_arms.h"
#include "segment_context.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <optional>

class GameEventStorage;
class Server_Card;
class Server_Game;
class Server_Player;

namespace laterepeat
{

struct Context
{
    resolvesegment::SegmentContext &seg;
    Server_Game *game;
    Server_Card *card;
    Server_Player *caster;
    EffectPlanContext &handlerContext;
    QList<resolvearms::Step> &steps;
    RememberedCards &remembered;
    PromptCursor &prompts;
    GameEventStorage &ges;
    bool allowPause;
    bool &choiceResolvedToNoOp;
    bool &optionalRepeatSeen;
    bool &repeatLimitHit;
    int &pausedAtLink;
    QString &pauseApiName;
    // Copied into the std::function; equivalent, as the caller's lambda captures by reference and still updates
    // seg.answersUsed.
    std::function<bool(const PromptSpec &, QStringList &)> ask;
    /// SpliceAt of the planner, with every argument given. The caller's 4-argument call relies on keepAt defaulting to
    /// 0.
    std::function<void(int marker, const QList<rules::ScriptAbility> &spliced, const QList<int> *passOf, int group)>
        spliceAt;
    /// Appends the planned step that pays an unless cost.
    std::function<void(Server_Player *payer, rules::ManaPool spend)> addPayment;
    const QList<Server_Player *> &players;
    const rules::CardScriptLibrary &library;
    Server_Card *sourcePermanent;
    bool spellAscends;
    const bool &shownDraw;
    const QHash<const Server_Player *, QList<Server_Card *>> &plannedDrawn;
};

/// Plans the Repeat or RepeatEach marker at @p linkIndex. A value is the refusal to return from the resolve; none:
/// the marker was spliced (the caller steps back to the first spliced link), or, with @p stop set, planning ends here.
std::optional<QString> plan(Context &ctx, int linkIndex, bool *stop);

} // namespace laterepeat

#endif
