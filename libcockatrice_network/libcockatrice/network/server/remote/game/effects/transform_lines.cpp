// "As this permanent transforms into X, ..." (`R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ <body>`): the
// resolve side. Which bodies run is ReplacementSpec::bodySupported; planReplacementBody plans them.

#include "transform_lines.h"

#include "../server_card.h"
#include "../server_player.h"
#include "replacement_body.h"

#include <algorithm>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_specs/transform_lines_link_spec.h>
#include <libcockatrice/rules/replacement_spec.h>

namespace
{

/// Tells the players which "as this transforms" text is theirs to follow.
class TransformLineNoticeEffect : public PlannedEffect
{
public:
    TransformLineNoticeEffect(Server_Player *_controller, Server_Card *_card, QString _reason)
        : controller(_controller), card(_card), reason(std::move(_reason))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> & /*undoSteps*/) override
    {
        effecthandlers::emitManualEnterNotice(ges, controller->getPlayerId(), card, reason);
    }

private:
    Server_Player *controller;
    Server_Card *card;
    QString reason;
};

bool isTransformLine(const rules::ScriptAbility &line)
{
    return line.api == QLatin1String("Transform");
}

} // namespace

bool effecthandlers::hasTransformLines(const rules::CardFace &face)
{
    return std::any_of(face.replacements.cbegin(), face.replacements.cend(), isTransformLine);
}

void effecthandlers::planTransformLines(const EffectPlanContext &ctx,
                                        Server_Card *card,
                                        Server_Player *controller,
                                        const rules::CardFace &toFace,
                                        QList<std::shared_ptr<PlannedEffect>> &out)
{
    // A copy of a permanent spell is marked as a copy of its own card, which has the text.
    if (!card->getCopyOf().isEmpty() && card->getCopyOf() != card->getName()) {
        return;
    }
    for (const rules::ScriptAbility &line : toFace.replacements) {
        if (!isTransformLine(line)) {
            continue;
        }
        QString text = rules::TransformLinesLinkSpec(line).description().trimmed();
        text.replace(QLatin1String("CARDNAME"), toFace.name);
        const auto leaveToPlayers = [&](const QString &why) {
            out.append(std::make_shared<TransformLineNoticeEffect>(
                controller, card, text.isEmpty() ? why : QStringLiteral("%1: %2").arg(why, text)));
        };
        const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(toFace, line);
        if (!(spec.events & rules::ReplacementSpec::TransformEvent) || !spec.runChain() ||
            !spec.bodySupported(toFace)) {
            leaveToPlayers(text.isEmpty()
                               ? QStringLiteral("what happens as it transforms into %1 is not automated; do it by hand")
                                     .arg(toFace.name)
                               : QStringLiteral("what happens as it transforms is not automated; do it by hand"));
            continue;
        }
        ReplacementBodyRequest request{ctx, card, controller, controller, toFace, spec};
        request.enforceAllowList = false; // bodySupported was checked just above
        QList<std::shared_ptr<PlannedEffect>> body;
        if (const QString reason = planReplacementBody(request, body); !reason.isEmpty()) {
            leaveToPlayers(reason);
            continue;
        }
        out.append(body);
    }
}
