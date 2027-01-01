// TapAll and UntapAll: the resolve side. The support side is libcockatrice/rules/effects/tap_untap_all.cpp.

#include "../../server_response_containers.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_untap_face_up.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/link_specs/tap_untap_all_link_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("TapUntapAll");

/// Most permanents one TapAll or UntapAll changes; the rest are left for the players (design approach, principle 8).
constexpr int kMaxCards = 200;

QString flag(bool tapped)
{
    return tapped ? QStringLiteral("1") : QStringLiteral("0");
}

/// Taps or untaps the permanents found at plan time. The undo step lists every permanent actually changed, as
/// flattened (player id, card id) pairs in data["cards"], and data["tapped"] says which way they were changed.
class TapAllEffect : public PlannedEffect
{
public:
    struct Entry
    {
        Server_Player *controller;
        int cardId;
    };

    TapAllEffect(QList<Entry> _entries, bool _tap, int _omitted, Server_Player *_caster, QString _spellName)
        : entries(std::move(_entries)), tap(_tap), omitted(_omitted), caster(_caster), spellName(std::move(_spellName))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        QVariantList changed;
        for (const Entry &entry : entries) {
            Server_CardZone *table = entry.controller->getZones().value(ZoneNames::TABLE);
            Server_Card *card = table ? table->getCard(entry.cardId) : nullptr;
            if (!card || card->getTapped() == tap) {
                continue; // it left, or something earlier in the chain already did this: skip, never refuse
            }
            entry.controller->setCardAttrHelper(ges, entry.controller->getPlayerId(), ZoneNames::TABLE, entry.cardId,
                                                AttrTapped, flag(tap));
            if (card->getTapped() == tap && !card->getFaceDown() && !card->isOfferedTrigger()) {
                entry.controller->getGame()->noteCardEvent(
                    tap ? rules::TriggerSpec::Event::Taps : rules::TriggerSpec::Event::Untaps, card);
            }
            changed << entry.controller->getPlayerId() << entry.cardId;
        }
        if (omitted > 0) {
            rules::reportGap(QStringLiteral("manual:capped"), QString::number(omitted)); // GAP-LOG-2
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
            notice.set_card_name(spellName.toStdString());
            notice.set_value(omitted);
            notice.set_reason(QStringLiteral("%1 stopped at %2 permanents; %3 more left for you to %4 by hand")
                                  .arg(tap ? QStringLiteral("TapAll") : QStringLiteral("UntapAll"))
                                  .arg(kMaxCards)
                                  .arg(omitted)
                                  .arg(tap ? QStringLiteral("tap") : QStringLiteral("untap"))
                                  .toStdString());
            ges.enqueueGameEvent(notice, caster->getPlayerId());
        }
        if (changed.isEmpty()) {
            return;
        }
        ResolveUndoStep step = effecthandlers::handlerStep(kFamily, caster->getPlayerId(), -1);
        step.data.insert(QStringLiteral("cards"), changed);
        step.data.insert(QStringLiteral("tapped"), tap);
        undoSteps.append(step);
    }

private:
    QList<Entry> entries;
    bool tap;
    int omitted;
    Server_Player *caster;
    QString spellName;
};

class TapUntapAllHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("TapAll"), QStringLiteral("UntapAll"), QStringLiteral("TapOrUntapAll"),
                QStringLiteral("TaporUntapAll")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (ctx.targeted && (!ctx.targetPlayer || ctx.targets.size() != 1 || ctx.targetCard)) {
            return QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api);
        }
        bool tap = link.api != QLatin1String("UntapAll");
        if (link.api == QLatin1String("TapOrUntapAll") || link.api == QLatin1String("TaporUntapAll")) {
            // TAP-OR-UNTAP-ALL: the caster picks the direction once, for every permanent; the answer is a prompt.
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.responderId = ctx.caster ? ctx.caster->getPlayerId() : -1;
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = QStringLiteral("Tap or untap the matching permanents?");
            PromptOption tapOption;
            tapOption.key = QStringLiteral("tap");
            tapOption.label = QStringLiteral("Tap them");
            PromptOption untapOption;
            untapOption.key = QStringLiteral("untap");
            untapOption.label = QStringLiteral("Untap them");
            prompt.options = {tapOption, untapOption};
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question
            }
            tap = keys.value(0) == QLatin1String("tap");
        }
        // RememberTapped$ / RememberUntapped$: the permanents this link changes are remembered for the links after it.
        const QString rememberKey = tap ? QStringLiteral("RememberTapped") : QStringLiteral("RememberUntapped");
        const bool remember = rules::TapUntapAllLinkSpec(link).named(rememberKey).trimmed() == QLatin1String("True");
        if (rules::TapUntapAllLinkSpec(link).hasNamed(rememberKey) && (!remember || !ctx.remembered)) {
            return QStringLiteral("%1 %2 is not resolved by the server yet").arg(link.api, rememberKey);
        }
        QList<Server_Card *> toRemember;
        const QString valid = rules::TapUntapAllLinkSpec(link).validCards();
        // SELX: the selector's X, Y or named-value stat test is bound from this resolve's SVars before matching.
        rules::ValidSelector selector = rules::ValidSelector::parseWithSVars(valid, ctx.svars, true);
        if (!selector.isSupported()) {
            return QStringLiteral("this selector can't be read; resolve it by hand");
        }
        if (const QString bad = effectsupport::bindSelectorX(selector, valid, ctx); !bad.isEmpty()) {
            return bad;
        }
        // ACTING-PLAYER: `Defined$` names the player whose permanents are swept (Power Sink: the target spell's
        // controller; Sands of Time: the upkeep's player), read through the shared player resolver. It replaces the
        // arrow restriction: Reins of Power names the target and the caster.
        QList<Server_Player *> acting;
        const QString definedWho = rules::TapUntapAllLinkSpec(link).defined().trimmed();
        if (!definedWho.isEmpty()) {
            if (!ctx.definedPlayers) {
                return QStringLiteral("%1 for %2 is not resolved by the server yet").arg(link.api, definedWho);
            }
            acting = ctx.definedPlayers(definedWho);
            if (acting.isEmpty()) {
                return QStringLiteral("%1 names no player the server can find; resolve it by hand").arg(link.api);
            }
        }
        QList<TapAllEffect::Entry> entries;
        int omitted = 0;
        for (Server_Player *p : ctx.players) {
            if (ctx.targeted && p != ctx.targetPlayer && acting.isEmpty()) {
                continue; // "all permanents target player controls"
            }
            if (!acting.isEmpty() && !acting.contains(p)) {
                continue; // "all permanents that player controls"
            }
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            for (Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
                if (!serverrules::exists(permanent)) {
                    continue; // PHASING: it does not exist
                }
                if (permanent->getFaceDown()) {
                    continue; // a face-down permanent never matches
                }
                rules::CardFacts facts = serverrules::factsOf(
                    *ctx.library, permanent, p == ctx.caster, ctx.sourcePermanent && permanent == ctx.sourcePermanent,
                    ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == permanent);
                effectsupport::applyRememberedPlayers(facts, ctx.remembered, p);
                effectsupport::applySpellChosenType(facts, ctx.remembered); // the type this spell chose
                if (ctx.remembered && ctx.remembered->produced) {
                    // EFFECT-REMEMBERED: `IsRemembered` is judged against the resolve's remembered cards.
                    facts.rememberedKnown = true;
                    facts.isRemembered =
                        std::any_of(ctx.remembered->cards.cbegin(), ctx.remembered->cards.cend(),
                                    [permanent](const Server_Card *held) { return held == permanent; });
                }
                if (selector.readsDamagedBy()) {
                    // DAMAGED-BY: this turn's damage history, with the resolving source (a trigger's permanent, or
                    // the spell itself) as `Self` and the resolve's remembered cards read by `Remembered`.
                    const Server_Card *source = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
                    QList<const Server_Card *> remembered;
                    if (ctx.remembered) {
                        for (const Server_Card *held : ctx.remembered->cards) {
                            remembered.append(held);
                        }
                    }
                    serverrules::fillDamagedByFacts(facts, *ctx.library, ctx.caster ? ctx.caster->getGame() : nullptr,
                                                    permanent, permanent->getZoneChanges(), source, -1,
                                                    ctx.remembered ? &remembered : nullptr);
                }
                if (ctx.caster && ctx.caster->getGame()) {
                    // Q1c: `blockingSource` / `blockedBySource` read the source's combat entry.
                    serverrules::fillCombatRelations(facts, permanent, ctx.sourcePermanent, nullptr,
                                                     ctx.caster->getGame()->getCombat(), ctx.caster,
                                                     ctx.remembered ? &ctx.remembered->cards : nullptr);
                }
                const rules::Match m = selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(permanent), valid);
                }
                if (m != rules::Match::Yes || permanent->getTapped() == tap) {
                    continue;
                }
                if (!tap && effectsupport::untapEffectBlocked(ctx.caster ? ctx.caster->getGame() : nullptr,
                                                              *ctx.library, permanent, p)) {
                    continue; // "can't become untapped": it stays tapped
                }
                if (entries.size() >= kMaxCards) {
                    ++omitted;
                } else {
                    entries.append({p, permanent->getId()});
                    toRemember.append(permanent);
                }
            }
        }
        if (remember) {
            if (omitted > 0) {
                // The cap leaves some out; a remembered set that misses them would make the count after it wrong.
                return QStringLiteral("%1 would change more than %2 permanents and remember them; resolve it by hand")
                    .arg(link.api)
                    .arg(kMaxCards);
            }
            ctx.remembered->produced = true;
            for (Server_Card *card : toRemember) {
                if (!ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                }
            }
        }
        out.effects.append(std::make_shared<TapAllEffect>(entries, tap, omitted, ctx.caster, ctx.sourceLabel()));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        const QVariantList cards = step.data.value(QStringLiteral("cards")).toList();
        const bool tapped = step.data.value(QStringLiteral("tapped")).toBool();
        for (int i = 0; i + 1 < cards.size(); i += 2) {
            Server_Player *p = findLivePlayer(game, cards[i].toInt());
            Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
            const Server_Card *permanent = table ? table->getCard(cards[i + 1].toInt()) : nullptr;
            if (!permanent) {
                return QStringLiteral("a tapped or untapped permanent is no longer on the battlefield");
            }
            if (permanent->getTapped() != tapped) {
                return QStringLiteral("%1 has been tapped or untapped since the resolve").arg(nameOf(permanent));
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        const QVariantList cards = step.data.value(QStringLiteral("cards")).toList();
        const bool tapped = step.data.value(QStringLiteral("tapped")).toBool();
        for (int i = 0; i + 1 < cards.size(); i += 2) {
            Server_Player *p = findLivePlayer(game, cards[i].toInt());
            p->setCardAttrHelper(ges, p->getPlayerId(), ZoneNames::TABLE, cards[i + 1].toInt(), AttrTapped,
                                 flag(!tapped));
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeTapUntapAllHandler()
{
    return std::make_shared<TapUntapAllHandler>();
}
