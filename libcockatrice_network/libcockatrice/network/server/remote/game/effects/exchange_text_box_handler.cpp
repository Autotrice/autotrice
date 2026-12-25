// ExchangeTextBox (EXCHANGE-TEXT-BOX): the resolve side. The support side is
// libcockatrice/rules/effects/exchange_text_box.cpp.
//
// "Choose two target creatures. For as long as this enchantment remains on the battlefield, exchange the text boxes of
// those creatures." The exchange is a TextBoxSwap record on the game (server_text_box_swap.h); serverrules::faceOf
// gives each creature the other's printed text box (keywords, abilities, triggers, statics, replacements) and keeps
// its own name, types, cost, colour and printed power/toughness. Abilities other effects granted stay with the
// creature they were granted to. Fewer than two legal targets: nothing is exchanged. Undo removes the record.

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "../server_text_box_swap.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("ExchangeTextBox");
const QString kSwapId = QStringLiteral("swapId");

bool onBattlefield(const Server_Card *card)
{
    return card && card->getZone() && card->getZone()->getName() == ZoneNames::TABLE;
}

class ExchangeTextBoxEffect : public PlannedEffect
{
public:
    ExchangeTextBoxEffect(TextBoxSwap _swap) : swap(std::move(_swap))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = swap.playerA;
        step.cardId = swap.cardA;
        step.data.insert(kSwapId, store(swap));
        undoSteps.append(step);
    }

    Server_Game *gameOf = nullptr;

private:
    int store(TextBoxSwap record) const
    {
        QList<TextBoxSwap> &all = gameOf->textBoxSwaps();
        int id = 0;
        for (const TextBoxSwap &each : all) {
            id = qMax(id, each.id + 1);
        }
        record.id = id;
        all.append(record);
        serverrules::invalidateActiveEvalCache(gameOf);
        return id;
    }

    TextBoxSwap swap;
};

class ExchangeTextBoxHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ExchangeTextBox")};
    }

    QStringList targetZones() const override
    {
        return {ZoneNames::TABLE};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const auto refuse = [&](const QString &reason) {
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                              QStringLiteral("resolve"));
            return reason;
        };
        if (!ctx.library || !ctx.game) {
            return refuse(QStringLiteral("no card scripts are loaded; exchange the text boxes by hand"));
        }
        QList<Server_Card *> legal;
        for (const EffectTarget &target : ctx.targets) {
            Server_Card *card = target.card;
            if (!card || !onBattlefield(card) || (ctx.isLeaving && ctx.isLeaving(card)) || legal.contains(card)) {
                continue;
            }
            legal.append(card);
        }
        if (legal.size() != 2) {
            return {}; // with fewer than two creatures there is nothing to exchange
        }
        const bool lastsWithSource =
            link.param(QStringLiteral("Duration")).trimmed() == QLatin1String("AsLongAsInPlay");
        Server_Card *source = ctx.sourcePermanent;
        if (lastsWithSource && (!onBattlefield(source) || (ctx.isLeaving && ctx.isLeaving(source)))) {
            return {}; // the source left already: "for as long as" it remains is over
        }
        const rules::CardFace *faceA = serverrules::printedFaceOf(*ctx.library, legal[0]);
        const rules::CardFace *faceB = serverrules::printedFaceOf(*ctx.library, legal[1]);
        if (!faceA || !faceB) {
            return refuse(QStringLiteral("a chosen creature has no script; exchange the text boxes by hand"));
        }
        TextBoxSwap swap;
        swap.playerA = legal[0]->getZone()->getPlayer()->getPlayerId();
        swap.cardA = legal[0]->getId();
        swap.zoneChangesA = legal[0]->getZoneChanges();
        swap.playerB = legal[1]->getZone()->getPlayer()->getPlayerId();
        swap.cardB = legal[1]->getId();
        swap.zoneChangesB = legal[1]->getZoneChanges();
        swap.endsWithEither = !lastsWithSource;
        if (lastsWithSource) {
            swap.sourcePlayer = source->getZone()->getPlayer()->getPlayerId();
            swap.sourceCard = source->getId();
            swap.sourceZoneChanges = source->getZoneChanges();
        }
        swap.facesForA = faceB;
        swap.facesForB = faceA;
        auto effect = std::make_shared<ExchangeTextBoxEffect>(swap);
        effect->gameOf = ctx.game;
        out.effects.append(effect);
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        const int id = step.data.value(kSwapId).toInt();
        QList<TextBoxSwap> &all = game->textBoxSwaps();
        for (int i = all.size() - 1; i >= 0; --i) {
            if (all[i].id == id) {
                all.removeAt(i);
            }
        }
        serverrules::invalidateActiveEvalCache(game);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeExchangeTextBoxHandler()
{
    return std::make_shared<ExchangeTextBoxHandler>();
}
