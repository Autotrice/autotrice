#ifndef TRANSFORM_LINES_H
#define TRANSFORM_LINES_H

#include "../effect_handler.h"

#include <QList>
#include <QString>
#include <memory>

namespace rules
{
struct CardFace;
}

namespace effecthandlers
{

/// #4783: whether @p face says something happens "as this transforms into" it (`R:Event$ Transform`, CR 614.1c).
bool hasTransformLines(const rules::CardFace &face);

/// #4783: the one planner of what happens as @p card turns to @p toFace: every way a permanent transforms goes through
/// it. A SetState resolve plans it with the turn, so both are one undo unit. Every other transform (day and night, a
/// player turning the card over by hand) reaches it through Server_Game::noteTransformed and the EnterPromptQueue.
///
/// Appends the bodies of the face's lines to @p out. A line the server doesn't automate appends a notice that names the
/// card and the text to follow by hand, never nothing. Returns a reason (with @p out unchanged) when an automated body
/// can't be worked out on this board. As with any plan, an unanswered `ctx.ask` stops it.
QString planTransformLines(const EffectPlanContext &ctx,
                           Server_Card *card,
                           Server_Player *controller,
                           const rules::CardFace &toFace,
                           QList<std::shared_ptr<PlannedEffect>> &out);

} // namespace effecthandlers

#endif
