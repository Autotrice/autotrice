// PutSticker (STICKERSHEET p2): the resolve side. The support side is libcockatrice/rules/effects/put_sticker.cpp.
//
// The caster picks one unused sticker from a sticker sheet card in their sideboard (the sheet cards of the game are
// kept there), pays its ticket cost from their ticket counter, and the sticker is put on the source permanent
// (Server_Card::addSticker). The sheet card records the stickers already used by their SVar names, so each sticker is
// put on once. A sticker that costs more tickets than the caster has is not offered. `Optional$ True` lets the caster
// decline. Undo takes the sticker off again and gives the tickets back.

#include "../../server_response_containers.h"
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_counter.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_prompt.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effects/put_sticker_spec.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

const QString kFamily = QStringLiteral("PutSticker");
/// Plan-time SVar listing the stickers (`sheetId:svar`) earlier PutSticker links of this resolve already chose.
const QString kPlannedSvar = QStringLiteral("__PutStickerPlanned");

int ticketCounterId(const Server_Player *player)
{
    for (const Server_Counter *counter : player->getCounters()) {
        if (rules::playerCounterKey(counter->getName()) == rules::playerCounterKey(QStringLiteral("ticket"))) {
            return counter->getId();
        }
    }
    return -1;
}

int ticketsOf(const Server_Player *player)
{
    const int id = ticketCounterId(player);
    return id < 0 ? 0 : player->getCounters().value(id)->getCount();
}

class PutStickerEffect : public PlannedEffect
{
public:
    PutStickerEffect(Server_Player *_payer, Server_Card *_target, Server_Card *_sheet, rules::StickerSpec _sticker)
        : payer(_payer), target(_target), sheet(_sheet), sticker(std::move(_sticker))
    {
    }

    int plannedPlayerCounter(const Server_Player *player, const QString &kind) const override
    {
        return player == payer && kind == QLatin1String("ticket") ? -sticker.tickets : 0;
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        int paid = 0;
        const int id = ticketCounterId(payer);
        if (sticker.tickets > 0 && id >= 0) {
            const int before = payer->getCounters().value(id)->getCount();
            payer->changeCounter(id, -sticker.tickets, ges);
            paid = before - payer->getCounters().value(id)->getCount();
        }
        target->addSticker(sticker.label());
        sheet->addSticker(sticker.svar);
        ResolveUndoStep step = effecthandlers::handlerStep(kFamily, -1, -1);
        step.data.insert(QStringLiteral("payer"), payer->getPlayerId());
        // The permanent sits in its controller's battlefield, which is not its owner's zone list when it was stolen.
        const Server_AbstractPlayer *holder = target->getZone() ? target->getZone()->getPlayer() : nullptr;
        step.data.insert(QStringLiteral("owner"), holder ? holder->getPlayerId() : target->getOwnerPlayerId());
        step.data.insert(QStringLiteral("target"), target->getId());
        step.data.insert(QStringLiteral("sheet"), sheet->getId());
        step.data.insert(QStringLiteral("label"), sticker.label());
        step.data.insert(QStringLiteral("svar"), sticker.svar);
        step.data.insert(QStringLiteral("paid"), paid);
        undoSteps.append(step);
    }

private:
    Server_Player *payer;
    Server_Card *target;
    Server_Card *sheet;
    rules::StickerSpec sticker;
};

class PutStickerHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("PutSticker")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.game || !ctx.caster || !ctx.library) {
            return QStringLiteral("nobody is resolving this; put the sticker on by hand");
        }
        Server_Card *target = ctx.sourcePermanent;
        // CR 400.7 / 701.51a: a permanent that left the battlefield is a new object; the sticker is not put on it.
        if (!target || !target->getZone() || target->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
            return QStringLiteral("the permanent to put the sticker on has left the battlefield");
        }
        // CR 123.3a / 701.51a: a player puts a sticker only on an object they own.
        if (target->getOwnerPlayerId() != ctx.caster->getPlayerId()) {
            return QStringLiteral("you don't own the permanent to put the sticker on; put it on by hand");
        }
        const std::shared_ptr<const rules::PutStickerSpec> stickerSpec = rules::PutStickerSpec::cached(link);
        const QLatin1String kind = rules::PutStickerSpec::kindName(stickerSpec->kind);
        const bool optional = stickerSpec->isOptional();
        // Earlier PutSticker links of this resolve have not run yet: count their tickets and chosen stickers.
        const int tickets =
            ticketsOf(ctx.caster) +
            (ctx.plannedPlayerCounters ? ctx.plannedPlayerCounters(ctx.caster, QStringLiteral("ticket")) : 0);
        const QStringList alreadyChosen =
            ctx.svars ? ctx.svars->value(kPlannedSvar).split(QLatin1Char(','), Qt::SkipEmptyParts) : QStringList();

        struct Offer
        {
            Server_Card *sheet;
            rules::StickerSpec sticker;
        };
        QHash<QString, Offer> offers;
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickMode;
        prompt.responderId = ctx.caster->getPlayerId();
        prompt.min = optional ? 0 : 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Put a sticker on %1").arg(effecthandlers::nameOf(target));
        if (const Server_CardZone *sideboard =
                ctx.caster->getZones().value(QString::fromLatin1(ZoneNames::SIDEBOARD))) {
            for (Server_Card *sheet : sideboard->getCards()) {
                const rules::CardScriptLibrary::Lookup found = ctx.library->find(sheet->getName());
                if (!found || found.script->faces.isEmpty()) {
                    continue;
                }
                const rules::CardFace &face =
                    found.script->faces[found.face >= 0 && found.face < found.script->faces.size() ? found.face : 0];
                for (const QString &line : face.keywords) {
                    for (const rules::StickerSpec &sticker : rules::parseStickerSheet(line, face.svars)) {
                        if ((!kind.isEmpty() && sticker.kind != kind) || sticker.tickets > tickets ||
                            sheet->getStickers().contains(sticker.svar) ||
                            alreadyChosen.contains(QStringLiteral("%1:%2").arg(sheet->getId()).arg(sticker.svar))) {
                            continue;
                        }
                        PromptOption option;
                        option.key = QStringLiteral("%1:%2").arg(sheet->getId()).arg(sticker.svar);
                        option.label =
                            sticker.label() +
                            (sticker.tickets > 0 ? QStringLiteral(" (%1 tickets)").arg(sticker.tickets) : QString());
                        prompt.options.append(option);
                        offers.insert(option.key, {sheet, sticker});
                    }
                }
            }
        }
        if (offers.isEmpty()) {
            return {}; // no unused sticker the caster can pay for: nothing is put on
        }
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            return {};
        }
        if (keys.isEmpty()) {
            return {}; // declined
        }
        const auto chosen = offers.constFind(keys.value(0));
        if (chosen == offers.constEnd()) {
            return QStringLiteral("the chosen sticker is no longer available");
        }
        out.effects.append(std::make_shared<PutStickerEffect>(ctx.caster, target, chosen->sheet, chosen->sticker));
        if (ctx.setSVar) {
            ctx.setSVar(kPlannedSvar, (alreadyChosen + QStringList{keys.value(0)}).join(QLatin1Char(',')));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        const Server_Card *target = serverrules::findCardInAnyZone(
            game, step.data.value(QStringLiteral("owner")).toInt(), step.data.value(QStringLiteral("target")).toInt());
        if (!target || target->getStickers().isEmpty() ||
            target->getStickers().last() != step.data.value(QStringLiteral("label")).toString()) {
            return QStringLiteral("the sticker is no longer the last one on its permanent");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (Server_Card *target = serverrules::findCardInAnyZone(game, step.data.value(QStringLiteral("owner")).toInt(),
                                                                 step.data.value(QStringLiteral("target")).toInt())) {
            target->removeLastSticker();
        }
        if (Server_Card *sheet = serverrules::findCardInAnyZone(game, step.data.value(QStringLiteral("payer")).toInt(),
                                                                step.data.value(QStringLiteral("sheet")).toInt())) {
            sheet->removeSticker(step.data.value(QStringLiteral("svar")).toString());
        }
        const int paid = step.data.value(QStringLiteral("paid")).toInt();
        if (auto *payer = qobject_cast<Server_Player *>(
                game->getPlayers().value(step.data.value(QStringLiteral("payer")).toInt()))) {
            const int id = ticketCounterId(payer);
            if (paid > 0 && id >= 0) {
                payer->changeCounter(id, paid, ges);
            }
        }
    }
};

} // namespace

namespace effecthandlers
{
std::shared_ptr<const EffectHandler> makePutStickerHandler(); // declared in effect_handler.cpp, not the header
}

std::shared_ptr<const EffectHandler> effecthandlers::makePutStickerHandler()
{
    return std::make_shared<PutStickerHandler>();
}
