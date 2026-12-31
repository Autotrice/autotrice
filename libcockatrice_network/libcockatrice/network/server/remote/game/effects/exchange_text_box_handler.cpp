// ExchangeTextBox (EXCHANGE-TEXT-BOX): the resolve side. The support side is
// libcockatrice/rules/effects/exchange_text_box.cpp.
//
// "Choose two target creatures. For as long as this enchantment remains on the battlefield, exchange the text boxes of
// those creatures." The exchange is a TextBoxSwap record on the game (server_text_box_swap.h); serverrules::faceOf
// gives each creature the other's printed text box (keywords, abilities, triggers, statics, replacements) and keeps
// its own name, types, cost, colour and printed power/toughness. Abilities other effects granted stay with the
// creature they were granted to. Fewer than two legal targets: nothing is exchanged. Undo removes the record.

#include "../effect_handler.h"
#include "../effect_support_utils.h"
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
#include <libcockatrice/rules/link_specs/exchange_text_box_link_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("ExchangeTextBox");
const QString kSwapId = QStringLiteral("swapId");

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
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        };
        if (!ctx.library || !ctx.game) {
            return refuse(QStringLiteral("no card scripts are loaded; exchange the text boxes by hand"));
        }
        QList<Server_Card *> legal;
        QList<EffectTarget> liveTargets;
        effectsupport::liveSubjects(ctx, ctx.targets, effectsupport::LeavingPolicy::Skip, QString(), liveTargets);
        for (const EffectTarget &target : liveTargets) {
            Server_Card *card = target.card;
            if (!card || !serverrules::onBattlefield(card) || legal.contains(card)) {
                continue;
            }
            legal.append(card);
        }
        if (legal.size() != 2) {
            return {}; // with fewer than two creatures there is nothing to exchange
        }
        const bool lastsWithSource =
            rules::ExchangeTextBoxLinkSpec(link).duration().trimmed() == QLatin1String("AsLongAsInPlay");
        Server_Card *source = ctx.sourcePermanent;
        if (lastsWithSource && (!serverrules::onBattlefield(source) || (ctx.isLeaving && ctx.isLeaving(source)))) {
            return {}; // the source left already: "for as long as" it remains is over
        }
        if (legal[0]->getFaceDown() || legal[1]->getFaceDown()) {
            return refuse(QStringLiteral("a chosen creature is face down; exchange the text boxes by hand"));
        }
        // Layer 3: each creature gives the text box it has now (an earlier exchange applied), not the Layer 6 result.
        // Stored is the text box a creature reads (its swapped one, else its printed one), never the merged face of
        // textBoxFaceOf: that keeps the creature's own name and lives in a thread-local cache.
        const auto boxOf = [&](Server_Card *card) {
            const rules::CardFace *swapped = serverrules::swappedTextBoxFaceOf(ctx.game, card);
            return swapped ? swapped : serverrules::printedFaceOf(*ctx.library, card);
        };
        const rules::CardFace *faceA = boxOf(legal[0]);
        const rules::CardFace *faceB = boxOf(legal[1]);
        if (!faceA || !faceB) {
            return refuse(QStringLiteral("a chosen creature has no script; exchange the text boxes by hand"));
        }
        TextBoxSwap swap;
        swap.serialA = legal[0]->getSerial();
        swap.zoneChangesA = legal[0]->getZoneChanges();
        swap.serialB = legal[1]->getSerial();
        swap.zoneChangesB = legal[1]->getZoneChanges();
        swap.endsWithEither = !lastsWithSource;
        if (lastsWithSource) {
            swap.sourceSerial = source->getSerial();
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
