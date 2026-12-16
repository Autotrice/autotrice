// C1-3: plans the `ReplaceWith$ <DB$ ...>` body of a replacement effect (a rules::ReplacementSpec::runChain) as an
// ordinary handler chain. There is no caller yet: later C1 slices add the APIs to the allow-list and call this from the
// draw gate.

#ifndef REPLACEMENT_BODY_H
#define REPLACEMENT_BODY_H

#include "../effect_handler.h"

#include <QList>
#include <QString>
#include <memory>

namespace rules
{
struct CardFace;
struct ReplacementSpec;
} // namespace rules

namespace effecthandlers
{

/// The longest body chain the planner accepts.
constexpr int kMaxReplacementBodyLinks = 8;

struct ReplacementBodyRequest
{
    const EffectPlanContext &outer; ///< ask, tokensPlanned, isLeaving..., plannedDrawn of the resolve being planned
    Server_Card *source = nullptr;  ///< the replacing permanent
    Server_Player *controller = nullptr;     ///< "You" for the body
    Server_Player *replacedPlayer = nullptr; ///< whose event it was
    const rules::CardFace &face;             ///< SVars of the replacing permanent
    const rules::ReplacementSpec &spec;
    /// Production code leaves this true: only APIs ReplacementSpec::bodySupported allows run. Tests that exercise the
    /// planner before any API is enabled switch it off.
    bool enforceAllowList = true;
    /// C1-6: an earlier link of this resolve already draws from or mills this library, or replaced another draw with
    /// a body that reads it. A Dig body would then look at the wrong top cards, so it is refused.
    bool libraryChangedBefore = false;
    /// C1-6: a later link of the outer chain reads, draws from or changes a library. A Dig body is refused then.
    bool libraryTouchedLater = false;
};

/// Plans every link of the body (`spec.runChain`, followed through `SubAbility$`) with a context built fresh from
/// @p request, changing nothing. Returns why the body is refused, or an empty string with @p out filled. A refusal
/// leaves @p out empty. When a handler's question has not been answered yet it returns an empty string with the
/// effects planned so far, like a handler's plan(), and the resolver reports the question.
/// Every returned effect clears the active evaluation cache around its run.
QString planReplacementBody(const ReplacementBodyRequest &request, QList<std::shared_ptr<PlannedEffect>> &out);

} // namespace effecthandlers

#endif
