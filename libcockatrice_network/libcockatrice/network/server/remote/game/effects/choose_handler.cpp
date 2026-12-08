// ChooseType and ChooseColor: the resolve side. The support side is libcockatrice/rules/effects/choose.cpp.
//
// The caster picks one value from a closed list (PICK_MODE; a list of one is taken without asking) and it is stored on
// the source permanent: Server_Card::chosenType / chosenColor, shown to clients as ServerInfo_Card.chosen and as a
// "Chosen:" line of the annotation, so it clears with the annotation when the card leaves the battlefield. Statics read
// the type as `ChosenType` (rules::CardFacts::sourceChosenType). Planning changes nothing; a stale answer (a value no
// longer on offer) refuses the resolve. One undo step restores the previous value and annotation.

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Choose");
const QString kBeforeNote = QStringLiteral("beforeNote");
const QString kAfter = QStringLiteral("after");
const QString kType = QStringLiteral("type");
const QString kColor = QStringLiteral("color");
const QString kPrefix = QStringLiteral("Chosen: ");

/// The annotation with its "Chosen:" line replaced by @p summary (removed when empty).
QString annotationWith(const QString &annotation, const QString &summary)
{
    QStringList lines;
    for (const QString &line : annotation.split(QLatin1Char('\n'))) {
        if (!line.startsWith(kPrefix)) {
            lines.append(line);
        }
    }
    QString base = lines.join(QLatin1Char('\n'));
    if (summary.isEmpty()) {
        return base;
    }
    return base.isEmpty() ? kPrefix + summary : base + QLatin1Char('\n') + kPrefix + summary;
}

/// Sets both choices and the matching annotation through the ordinary attribute event.
void store(Server_Player *player, GameEventStorage &ges, Server_Card *card, const QString &type, const QString &color)
{
    card->setChosenType(type);
    card->setChosenColor(color);
    player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrAnnotation,
                              annotationWith(card->getAnnotation(), card->chosenSummary()));
}

class ChooseEffect : public PlannedEffect
{
public:
    ChooseEffect(Server_Card *_card, Server_Player *_controller, bool _isColor, QString _value)
        : card(_card), controller(_controller), isColor(_isColor), value(std::move(_value))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        effecthandlers::applyChoice(card, controller, isColor, value, ges, undoSteps);
    }

private:
    Server_Card *card;
    Server_Player *controller;
    bool isColor;
    QString value;
};

class ChooseHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChooseType"), QStringLiteral("ChooseColor")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QStringList creatureTypes = ctx.library ? ctx.library->creatureTypes() : QStringList();
        const rules::ChooseSpec spec = rules::ChooseSpec::parse(link, &creatureTypes);
        if (!spec.reasons.isEmpty()) {
            return QStringLiteral("%1 can't be done by the server (%2); choose by hand")
                .arg(link.api, spec.reasons.join(QStringLiteral(", ")));
        }
        Server_Card *source = ctx.sourcePermanent;
        if (!source || !source->getZone() || source->getZone()->getName() != ZoneNames::TABLE ||
            !source->getZone()->getPlayer()) {
            return QStringLiteral("the permanent that makes the choice is not on the battlefield; choose by hand");
        }
        auto *controller = qobject_cast<Server_Player *>(source->getZone()->getPlayer());
        if (!controller) {
            return QStringLiteral("the permanent that makes the choice has no controller; choose by hand");
        }
        const bool isColor = spec.kind == rules::ChooseSpec::Color;
        QString value;
        if (spec.options.size() == 1) {
            value = spec.options.first();
        } else {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = isColor ? QStringLiteral("Choose a color for %1").arg(nameOf(source))
                                  : QStringLiteral("Choose a type for %1").arg(nameOf(source));
            for (const QString &option : spec.options) {
                PromptOption o;
                o.key = option;
                o.label = option;
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            value = keys.value(0);
        }
        out.effects.append(std::make_shared<ChooseEffect>(source, controller, isColor, value));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *card = table ? table->getCard(step.cardId) : nullptr;
        if (!card) {
            return QStringLiteral("a permanent that made a choice is no longer on the battlefield");
        }
        if (card->chosenSummary() != step.data.value(kAfter).toString()) {
            return QStringLiteral("the choice made for %1 has been changed since").arg(nameOf(card));
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_Card *card = p->getZones().value(ZoneNames::TABLE)->getCard(step.cardId);
        card->setChosenType(step.data.value(kType).toString());
        card->setChosenColor(step.data.value(kColor).toString());
        p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrAnnotation,
                             step.data.value(kBeforeNote).toString());
    }
};

const QString kStateFamily = QStringLiteral("ChosenState");
const QString kImprint = QStringLiteral("imprint");
const QString kBefore = QStringLiteral("before");

/// "playerId/zone/cardId" for each card, where it is now: how an undo step finds the cards again.
QStringList refsOf(const QList<Server_Card *> &cards)
{
    QStringList refs;
    for (const Server_Card *card : cards) {
        Server_CardZone *zone = card->getZone();
        auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        if (holder) {
            refs.append(QStringLiteral("%1/%2/%3").arg(holder->getPlayerId()).arg(zone->getName()).arg(card->getId()));
        }
    }
    return refs;
}

QList<Server_Card *> cardsOf(Server_Game *game, const QStringList &refs)
{
    QList<Server_Card *> cards;
    for (const QString &ref : refs) {
        const QStringList parts = ref.split(QLatin1Char('/'));
        Server_Player *p = findLivePlayer(game, parts.value(0).toInt());
        Server_CardZone *zone = p ? p->getZones().value(parts.value(1)) : nullptr;
        if (Server_Card *card = zone ? zone->getCard(parts.value(2).toInt()) : nullptr) {
            cards.append(card);
        }
    }
    return cards;
}

/// CHOSEN-STATE: records the chosen (replacing the old ones) or imprinted (added) cards on @p source, a permanent still
/// on the battlefield when the plan runs. Undo puts the previous cards back.
class CardStateEffect : public PlannedEffect
{
public:
    CardStateEffect(Server_Card *_source, bool _imprint, QList<Server_Card *> _cards)
        : source(_source), imprint(_imprint), cards(std::move(_cards))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = source->getZone();
        auto *controller = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        if (!controller || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
            return; // the source left the battlefield: a new object keeps nothing
        }
        const QList<Server_Card *> before = imprint ? source->getImprintedCards() : source->getChosenCards();
        QList<Server_Card *> after = imprint ? before : QList<Server_Card *>();
        for (Server_Card *card : cards) {
            if (!after.contains(card)) {
                after.append(card);
            }
        }
        if (imprint) {
            source->setImprintedCards(after);
        } else {
            source->setChosenCards(after);
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kStateFamily;
        step.playerId = controller->getPlayerId();
        step.cardId = source->getId();
        step.data.insert(kImprint, imprint);
        step.data.insert(kBefore, refsOf(before));
        undoSteps.append(step);
    }

private:
    Server_Card *source;
    bool imprint;
    QList<Server_Card *> cards;
};

/// CHOSEN-STATE: ChooseCard (rules::ChooseCardSpec). The caster picks among the battlefield permanents, or the cards of
/// their own hand (CHOOSECARD-HAND: only they are asked, and no message names a card of the hand), matching `Choices$`
/// (nothing is asked when the choice is forced). Later links of the resolve read the cards as
/// `Defined$ ChosenCard`; they are also kept on the source permanent, as are imprinted ones (`ImprintChosen$`).
class ChooseCardHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kStateFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChooseCard")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::ChooseCardSpec spec = rules::ChooseCardSpec::parse(link);
        const rules::ValidSelector selector = rules::ValidSelector::parse(spec.choices);
        if (!spec.reasons.isEmpty() || !selector.isSupported() || !ctx.library || !ctx.caster || !ctx.remembered) {
            return QStringLiteral("this ChooseCard can't be done by the server; choose by hand");
        }
        Server_Card *source = ctx.sourcePermanent;
        const bool sourceOnTable = source && source->getZone() &&
                                   source->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
        if (spec.imprintChosen && !sourceOnTable) {
            return QStringLiteral("the permanent to imprint on is not on the battlefield; choose by hand");
        }
        if (spec.fromHand && ctx.plannedDrawn && !ctx.plannedDrawn->value(ctx.caster).isEmpty()) {
            return QStringLiteral("the cards drawn first aren't in the hand yet; choose by hand");
        }
        const QString zoneName = spec.fromHand ? ZoneNames::HAND : ZoneNames::TABLE;
        const QString noun = spec.fromHand ? QStringLiteral("card") : QStringLiteral("permanent");
        QList<Server_Card *> candidates;
        for (Server_Player *player : ctx.players) {
            if (spec.fromHand && player != ctx.caster) {
                continue;
            }
            Server_CardZone *zone = player->getZones().value(zoneName);
            for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                if (ctx.isLeaving && ctx.isLeaving(card)) {
                    continue;
                }
                const bool attachedTo = source && source->getParentCard() == card;
                rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, player == ctx.caster,
                                                              card == source, attachedTo, source);
                if (spec.fromHand) {
                    facts.ownerKnown = true; // a hand holds its owner's cards
                    facts.youOwn = true;
                }
                const rules::Match m = selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    if (spec.fromHand) {
                        return QStringLiteral("can't tell which cards in hand are %1; choose by hand").arg(spec.choices);
                    }
                    return QStringLiteral("can't tell whether %1 is %2; choose by hand").arg(nameOf(card), spec.choices);
                }
                if (m == rules::Match::Yes) {
                    candidates.append(card);
                }
            }
        }
        const int most = qMin(spec.amount, int(candidates.size()));
        const int least = qMin(spec.minAmount >= 0 ? spec.minAmount : (spec.mandatory ? spec.amount : 0), most);
        QList<Server_Card *> chosen;
        if (least == most) {
            chosen = candidates.mid(0, most); // forced: every candidate, or none
            if (most > 0 && most < int(candidates.size())) {
                chosen.clear(); // a real choice: ask below
            }
        }
        if (chosen.isEmpty() && most > 0) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = ctx.caster->getPlayerId(); // only the chooser sees a hand's cards
            prompt.min = least;
            prompt.max = most;
            const QString title = link.param(QStringLiteral("ChoiceTitle")).trimmed();
            prompt.text = !title.isEmpty() ? title
                          : most == 1   ? QStringLiteral("Choose a %1 (%2)").arg(noun, spec.choices)
                                        : QStringLiteral("Choose up to %1 %2s (%3)").arg(most).arg(noun, spec.choices);
            for (const Server_Card *card : candidates) {
                auto *holder = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
                PromptOption o;
                o.key = QStringLiteral("%1:%2").arg(holder->getPlayerId()).arg(card->getId());
                o.label = card->getName();
                o.playerId = holder->getPlayerId();
                o.zoneName = zoneName;
                o.cardId = card->getId();
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            for (const QString &key : keys) {
                Server_Card *picked = nullptr;
                for (Server_Card *card : candidates) {
                    auto *holder = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
                    if (key == QStringLiteral("%1:%2").arg(holder->getPlayerId()).arg(card->getId())) {
                        picked = card;
                    }
                }
                if (!picked) {
                    return QStringLiteral("the chosen %1 is no longer there").arg(noun);
                }
                if (!chosen.contains(picked)) {
                    chosen.append(picked);
                }
            }
            if (chosen.size() < least || chosen.size() > most) {
                return QStringLiteral("the wrong number of %1s was chosen").arg(noun);
            }
        }
        ctx.remembered->chosen = chosen;
        ctx.remembered->chosenProduced = true;
        if (spec.rememberChosen) {
            for (Server_Card *card : chosen) {
                if (!ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                }
            }
            ctx.remembered->produced = true;
        }
        if (sourceOnTable) {
            out.effects.append(std::make_shared<CardStateEffect>(source, false, chosen));
        }
        if (spec.imprintChosen) {
            ctx.remembered->imprinted.append(chosen);
            out.effects.append(std::make_shared<CardStateEffect>(source, true, chosen));
        }
        out.counts = false; // a choice alone changes nothing on the board
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!table || !table->getCard(step.cardId)) {
            return QStringLiteral("a permanent that chose or imprinted cards is no longer on the battlefield");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_Card *source = p->getZones().value(ZoneNames::TABLE)->getCard(step.cardId);
        const QList<Server_Card *> before = cardsOf(game, step.data.value(kBefore).toStringList());
        if (step.data.value(kImprint).toBool()) {
            source->setImprintedCards(before);
        } else {
            source->setChosenCards(before);
        }
    }
};

} // namespace

void effecthandlers::applyChoice(Server_Card *card,
                                 Server_Player *controller,
                                 bool isColor,
                                 const QString &value,
                                 GameEventStorage &ges,
                                 QList<ResolveUndoStep> &undoSteps)
{
    const QString oldType = card->getChosenType();
    const QString oldColor = card->getChosenColor();
    const QString oldAnnotation = card->getAnnotation();
    store(controller, ges, card, isColor ? oldType : value, isColor ? value : oldColor);

    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = kFamily;
    step.playerId = controller->getPlayerId();
    step.cardId = card->getId();
    step.data.insert(kType, oldType);
    step.data.insert(kColor, oldColor);
    step.data.insert(kBeforeNote, oldAnnotation);
    step.data.insert(kAfter, card->chosenSummary());
    undoSteps.append(step);
}

std::shared_ptr<const EffectHandler> effecthandlers::makeChooseHandler()
{
    return std::make_shared<ChooseHandler>();
}

std::shared_ptr<const EffectHandler> effecthandlers::makeChooseCardHandler()
{
    return std::make_shared<ChooseCardHandler>();
}

std::shared_ptr<PlannedEffect> effecthandlers::makeImprintEffect(Server_Card *source, const QList<Server_Card *> &cards)
{
    return std::make_shared<CardStateEffect>(source, true, cards);
}
