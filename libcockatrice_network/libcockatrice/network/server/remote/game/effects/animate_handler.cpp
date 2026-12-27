// Animate: the resolve side. The support side is libcockatrice/rules/effects/animate.cpp.
//
// An Animate until end of turn (or, with Duration$ Permanent, until the permanent leaves the battlefield) is an
// EndOfTurnBuff on one permanent; AnimateAll adds one such buff to every matching permanent on every battlefield,
// planned from the live board at resolve and undone as one unit (set power and toughness, added types, granted
// keywords). Server_Game keeps it with the other buffs, so the turn-ended hook clears it, a card leaving the
// battlefield drops it, and undoing the resolve removes it. The P/T compute reads the set P/T as the base (layer 7b),
// factsOf adds the types, and combat reads the keywords. Generic over every card: the numbers and types come from the
// link and no card name is looked at. Colours (layer 5) and removed types (layer 4) ride the same buff;
// RemoveAllAbilities$ True rides the same buff (abilityLossOf reads it). UntilHostLeavesPlay and granted abilities stay
// manual (rules::AnimateSpec lists them in `unsupported`).

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/utility/zone_names.h>

namespace effecthandlers
{
std::shared_ptr<const EffectHandler> makePermanentCreatureHandler();
} // namespace effecthandlers

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Animate");

/// Points @p one at @p card, held by @p holder (the zone's player: the controller on a battlefield, the owner in
/// exile). A card kept outside the battlefield holds the buff until it next changes zones (t8-507), recorded as the
/// zone-change count it has now; a face-down card there has no abilities, so it gets nothing.
bool aimAtCard(EndOfTurnBuff &one, Server_Card *card, Server_AbstractPlayer *holder)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!card || !holder || !zone) {
        return false;
    }
    // A spell on the stack (Chaoslace) takes the buff the way a permanent does.
    const bool onTable = zone->getName() == QLatin1String(ZoneNames::TABLE);
    const bool onStack = zone->getName() == QLatin1String(ZoneNames::STACK);
    if (!onTable && !onStack &&
        (zone->getName() != QLatin1String(ZoneNames::EXILE) || card->getFaceDown() || !serverrules::exists(card))) {
        return false; // off the battlefield, only a spell or a card kept in exile holds a buff
    }
    one.targetPlayerId = holder->getPlayerId();
    one.targetCardId = card->getId();
    if (!onTable) {
        // Spells on the stack and cards kept outside the battlefield hold the buff by object identity across zones.
        // A stack spell also carries keptFromStack so it follows a permanent spell one zone change onto the
        // battlefield (CR 400.7a), while exile buffs end as soon as they next change zones (CR 400.7).
        one.targetCard = card;
        one.keptOnZoneChanges = card->getZoneChanges();
        one.keptFromStack = onStack;
    }
    return true;
}

/// "playerId/zone/cardId" for each card, where it is now: how an undo step finds the cards again.
QStringList imprintRefsOf(const QList<Server_Card *> &cards)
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

QList<Server_Card *> imprintCardsOf(Server_Game *game, const QStringList &refs)
{
    QList<Server_Card *> cards;
    for (const QString &ref : refs) {
        const QStringList parts = ref.split(QLatin1Char('/'));
        Server_Player *p = effecthandlers::findLivePlayer(game, parts.value(0).toInt());
        Server_CardZone *zone = p ? p->getZones().value(parts.value(1)) : nullptr;
        Server_Card *card = nullptr;
        if (zone && zone->getType() == ServerInfo_Zone::HiddenZone) {
            for (Server_Card *candidate : zone->getCards()) {
                if (candidate->getId() == parts.value(2).toInt()) {
                    card = candidate;
                    break;
                }
            }
        } else if (zone) {
            card = zone->getCard(parts.value(2).toInt());
        }
        if (card) {
            cards.append(card);
        }
    }
    return cards;
}

/// `ImprintCards$ Remembered` on an Animate: each animated permanent adds the cards this resolve remembered to its
/// imprinted set. Undone as one unit with the animation: each permanent gets its previous set back.
class AnimateImprintEffect : public PlannedEffect
{
public:
    AnimateImprintEffect(Server_Game *_game, QList<Server_Card *> _animated, QList<Server_Card *> _cards)
        : game(_game), animated(std::move(_animated)), cards(std::move(_cards))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        QVariantList undo;
        for (Server_Card *permanent : animated) {
            Server_CardZone *zone = permanent->getZone();
            auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            if (!holder || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                continue;
            }
            QList<Server_Card *> after = permanent->getImprintedCards();
            undo.append(QVariantMap{{QStringLiteral("player"), holder->getPlayerId()},
                                    {QStringLiteral("card"), permanent->getId()},
                                    {QStringLiteral("before"), imprintRefsOf(after)}});
            for (Server_Card *card : cards) {
                if (!after.contains(card)) {
                    after.append(card);
                }
            }
            permanent->setImprintedCards(after);
        }
        if (undo.isEmpty()) {
            return;
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.data.insert(QStringLiteral("imprints"), undo);
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    QList<Server_Card *> animated;
    QList<Server_Card *> cards;
};

class AnimateEffect : public PlannedEffect
{
public:
    AnimateEffect(Server_Game *_game,
                  const QList<EndOfTurnBuff> &_buffs,
                  Server_Card *_chooser = nullptr,
                  rules::TokenEffect::EndStep _atEot = rules::TokenEffect::EndStep::None,
                  bool _chosenColor = false,
                  QList<Server_Player *> _players = {},
                  QList<QPair<Server_Card *, int>> _subjects = {})
        : game(_game), buffs(_buffs), chooser(_chooser), atEot(_atEot), chosenColor(_chosenColor),
          players(std::move(_players)), subjects(std::move(_subjects))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        if (buffs.isEmpty()) {
            return; // every card it was meant for is in a zone where it can't be animated
        }
        // `Types$ ChosenType`: the Choose link before this one has stored the type by now (links execute in order).
        // No stored type: nothing to become, so the animation does nothing at all.
        if (buffs.first().chosenType) {
            const QString type = chooser ? chooser->getChosenType() : QString();
            if (type.isEmpty()) {
                return;
            }
            for (EndOfTurnBuff &buff : buffs) {
                buff.addTypes.append(type);
                buff.chosenType = false;
            }
        }
        // `Colors$ ChosenColor`: read as the effect runs, spelled like the buff's colours ("Green"), then frozen in the
        // buff. No stored colour means no change (never colourless).
        if (chosenColor) {
            const QString stored = chooser ? chooser->getChosenColor().trimmed() : QString();
            // One to five colours, comma separated (ChooseColor with OrColors$ True); an empty part or a name that is
            // not a colour makes the stored value unreadable, so nothing is applied.
            QStringList colors;
            for (const QString &part : stored.split(QLatin1Char(','))) {
                const QString name = part.trimmed();
                const QString color = name.left(1).toUpper() + name.mid(1).toLower();
                if (!QStringList{"White", "Blue", "Black", "Red", "Green"}.contains(color)) {
                    return;
                }
                if (!colors.contains(color)) {
                    colors.append(color);
                }
            }
            for (EndOfTurnBuff &buff : buffs) {
                for (const QString &color : colors) {
                    if (!buff.colors.contains(color)) {
                        buff.colors.append(color);
                    }
                }
            }
        }
        followControlChanges();
        game->addEotBuffs(buffs);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = buffs.first().targetPlayerId;
        undoStep.cardId = buffs.first().targetCardId;
        undoStep.addedBuffs = buffs;
        if (atEot != rules::TokenEffect::EndStep::None) {
            // ANIMATE-ATEOT: one duty per animated permanent. A permanent that already has one (a second animation, a
            // pump) keeps it, and undo leaves it alone: only the duties added here are recorded.
            QVariantList added;
            for (const EndOfTurnBuff &buff : buffs) {
                Server_Player *owner = effecthandlers::findLivePlayer(game, buff.targetPlayerId);
                Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
                Server_Card *subject = table ? table->getCard(buff.targetCardId) : nullptr;
                bool already = false;
                for (const EndStepDuty &have : game->getEndStepDuties()) {
                    already = already || (have.playerId == buff.targetPlayerId && have.cardId == buff.targetCardId);
                }
                if (!subject || already) {
                    continue;
                }
                EndStepDuty duty;
                duty.playerId = buff.targetPlayerId;
                duty.cardId = buff.targetCardId;
                duty.card = subject;
                duty.action = static_cast<int>(atEot);
                duty.source = buff.sourceName;
                game->addEndStepDuty(duty);
                added.append(QVariantMap{{QStringLiteral("player"), buff.targetPlayerId},
                                         {QStringLiteral("card"), buff.targetCardId}});
            }
            if (!added.isEmpty()) {
                undoStep.data.insert(QStringLiteral("endStepDuties"), added);
            }
        }
        undoSteps.append(undoStep);
    }

private:
    /// An earlier link may have moved a permanent to another controller (a GainControl), which gives it a new id:
    /// the buff follows the same object. The pointer is only compared until found on a battlefield, and one that
    /// changed zones is a new object (CR 400.7).
    void followControlChanges()
    {
        for (int i = 0; i < buffs.size() && i < subjects.size(); ++i) {
            const auto &[card, zoneChanges] = subjects.at(i);
            for (Server_Player *player : players) {
                const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
                if (card && table && table->getCards().contains(card) && card->getZoneChanges() == zoneChanges) {
                    buffs[i].targetPlayerId = player->getPlayerId();
                    buffs[i].targetCardId = card->getId();
                }
            }
        }
    }

    Server_Game *game;
    QList<EndOfTurnBuff> buffs;
    Server_Card *chooser;
    rules::TokenEffect::EndStep atEot;
    bool chosenColor;
    QList<Server_Player *> players;
    QList<QPair<Server_Card *, int>> subjects; // per buff: the permanent it was planned for, or nullptr
};

/// `Defined$ Remembered`: the earlier link that remembered the cards may not have moved them yet while the chain is
/// planned (a search or a return to the battlefield), so which of them are permanents is read as the effect runs. One
/// that is not on a battlefield then is left alone. The cards are only compared as pointers until found on a table.
class AnimateRememberedEffect : public PlannedEffect
{
public:
    AnimateRememberedEffect(Server_Game *_game,
                            QList<Server_Player *> _players,
                            QList<Server_Card *> _cards,
                            EndOfTurnBuff _buff,
                            Server_Card *_chooser,
                            bool _note = false,
                            rules::TokenEffect::EndStep _atEot = rules::TokenEffect::EndStep::None,
                            bool _chosenColor = false,
                            bool _keptInExile = false,
                            bool _perpetual = false,
                            PlannedEffect *_made = nullptr)
        : game(_game), players(std::move(_players)), cards(std::move(_cards)), buff(std::move(_buff)),
          chooser(_chooser), note(_note), atEot(_atEot), chosenColor(_chosenColor), keptInExile(_keptInExile),
          perpetual(_perpetual), made(_made)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        QList<EndOfTurnBuff> buffs;
        if (perpetual) {
            // PERPETUAL-KEYWORD-LOSS: each remembered card (and the cards a conjure just made) holds the buff
            // through every zone, so none needs to be on a battlefield.
            QList<Server_Card *> every = cards;
            for (Server_Card *card : made ? made->madeTokens() : QList<Server_Card *>()) {
                if (!every.contains(card)) {
                    every.append(card);
                }
            }
            for (Server_Card *card : every) {
                Server_CardZone *zone = card ? card->getZone() : nullptr;
                auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                if (!holder) {
                    continue;
                }
                EndOfTurnBuff one = buff;
                one.duration = serverrules::Duration::perpetualOn(card);
                one.targetPlayerId = holder->getPlayerId();
                one.targetCardId =
                    zone->getName() == QLatin1String(ZoneNames::TABLE) ? card->getId() : EndOfTurnBuff::kOffBattlefield;
                buffs.append(one);
            }
            if (!buffs.isEmpty()) {
                AnimateEffect(game, buffs, chooser, atEot, chosenColor).execute(ges, undoSteps);
            }
            return;
        }
        QStringList noted; // NOTED-CARD: {name, providerId, ...}
        for (Server_Card *card : cards) {
            if (note && card && !noted.contains(card->getName())) {
                noted << card->getName() << card->getProviderId();
            }
        }
        QVariantList undoNotes;
        for (Server_Card *card : cards) {
            Server_Player *holder = nullptr;
            for (Server_Player *p : players) {
                Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
                if (table && table->getCards().contains(card)) {
                    holder = p;
                    break;
                }
            }
            // KEPT-IN-EXILE (t8-507): a remembered card that stays in exile keeps the buff until it next changes
            // zones. A card arriving on the battlefield is handled above; any other zone is not animated.
            const Server_CardZone *zone = card ? card->getZone() : nullptr;
            if (!holder && keptInExile && zone && zone->getName() == QLatin1String(ZoneNames::EXILE)) {
                holder = qobject_cast<Server_Player *>(zone->getPlayer());
            }
            if (!holder) {
                continue;
            }
            EndOfTurnBuff one = buff;
            if (!aimAtCard(one, card, holder)) {
                continue; // a face-down exiled card has no abilities to grant
            }
            // UntilAnimatedFaceup: read as the effect runs (a cloaked card is only face down by now); one that is
            // face up has nothing left to last.
            if (one.whileFaceDown && !card->getFaceDown()) {
                continue;
            }
            buffs.append(one);
            if (note) {
                undoNotes.append(QVariantMap{{QStringLiteral("player"), holder->getPlayerId()},
                                             {QStringLiteral("card"), card->getId()},
                                             {QStringLiteral("before"), card->getNotedCards()}});
                card->setNotedCards(noted);
            }
        }
        if (!buffs.isEmpty()) {
            const qsizetype before = undoSteps.size();
            AnimateEffect(game, buffs, chooser, atEot, chosenColor).execute(ges, undoSteps);
            if (!undoNotes.isEmpty() && undoSteps.size() > before) {
                undoSteps.last().data.insert(QStringLiteral("notes"), undoNotes);
            }
        }
    }

private:
    Server_Game *game;
    QList<Server_Player *> players;
    QList<Server_Card *> cards;
    EndOfTurnBuff buff;
    Server_Card *chooser;
    bool note;
    rules::TokenEffect::EndStep atEot;
    bool chosenColor;
    bool keptInExile;
    bool perpetual;
    PlannedEffect *made; ///< a conjure earlier in the plan whose cards join the remembered ones
};

constexpr int kMaxAnimated = 200;

class AnimateHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Animate"), QStringLiteral("AnimateAll")};
    }

    /// Every target gets the same animation.
    bool multipleTargets() const override
    {
        return true;
    }

    /// L6c: a link with `TgtZone$ Stack` may pick a spell on the stack ("target spell or permanent becomes red");
    /// every other Animate link targets permanents only.
    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        QStringList zones = targetZones();
        const rules::TargetZones read = rules::TargetZones::parse(link);
        if (read.written && read.unsupported.isEmpty() && read.has(QStringLiteral("Stack"))) {
            zones.append(ZoneNames::STACK);
        }
        return zones;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::CardFace *spellFace =
            ctx.spell && ctx.library ? serverrules::faceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        static const QMap<QString, QString> none;
        const rules::AnimateSpec spec = rules::AnimateSpec::parse(link, svars ? *svars : none);
        // The chain's earlier target is the latest target here (an untargeted link keeps it), so a power or
        // toughness expression may count it.
        if (!spec.isSupported() || spec.targetPtUnavailable(ctx.targetCard != nullptr)) {
            return QStringLiteral("this Animate is applied by hand");
        }
        if (spec.perpetual && !spec.all && !spec.defineRemembered) {
            return QStringLiteral("this perpetual Animate is applied by hand"); // only remembered cards are read
        }
        // The permanents to animate: (controller, card).
        QList<QPair<Server_AbstractPlayer *, Server_Card *>> chosen;
        // "Put target creature card onto the battlefield. It gains haste": the target is still in a graveyard or exile
        // while the chain is planned, so like a remembered card it is looked for as the effect runs.
        QList<Server_Card *> arriving;
        if (!spec.all && !spec.defineRemembered && !spec.hasTargets && spec.defineTargeted && ctx.targetCard &&
            (ctx.targetZone == ZoneNames::GRAVE || ctx.targetZone == ZoneNames::EXILE)) {
            for (const EffectTarget &target : ctx.targets) {
                if (target.card) {
                    arriving.append(target.card);
                }
            }
            if (arriving.isEmpty()) {
                arriving.append(ctx.targetCard);
            }
        }
        if (spec.all) {
            if (!ctx.library) {
                return QStringLiteral("this AnimateAll is applied by hand");
            }
            // ANIMATE-ALL-PLAYER: `ValidTgts$ Player|Opponent` scopes the matching permanents to that player's
            // battlefield (Mass Diminish, Polymorphist's Jest), and the ValidCards$ may read it as
            // `TargetedPlayerCtrl` (Quick Draw). One arrow, to a player, is read; anything else stays manual.
            Server_Player *targetPlayer = nullptr;
            if (spec.hasTargets) {
                if (!ctx.targeted || !ctx.targetPlayer || ctx.targetCard || ctx.targets.size() > 1) {
                    return QStringLiteral("this AnimateAll needs one targeted player; animate by hand");
                }
                targetPlayer = ctx.targetPlayer;
            } else if (ctx.targeted) {
                return QStringLiteral("this AnimateAll is applied by hand");
            }
            for (Server_Player *p : ctx.players) {
                if (targetPlayer && p != targetPlayer) {
                    continue;
                }
                // ANIMATE-HAND-PERPETUAL: `Zone$ Hand` looks through each hand instead of the battlefield.
                Server_CardZone *table = p->getZones().value(spec.zoneHand ? ZoneNames::HAND : ZoneNames::TABLE);
                for (Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
                    if (permanent->getFaceDown() || !serverrules::exists(permanent) ||
                        (ctx.isLeaving && ctx.isLeaving(permanent))) {
                        continue;
                    }
                    rules::CardFacts facts =
                        serverrules::factsOf(*ctx.library, permanent, p == ctx.caster,
                                             ctx.sourcePermanent && permanent == ctx.sourcePermanent,
                                             ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == permanent);
                    if (spec.zoneHand) {
                        facts.ownerKnown = true; // a hand belongs to its owner
                        facts.youOwn = p == ctx.caster;
                    }
                    if (targetPlayer) {
                        facts.targetPlayerKnown = true;
                        facts.controlledByTarget = p == targetPlayer;
                    }
                    // `ControlledBy RememberedController+!IsRemembered` (Craterous Stomp) reads the chain's memory.
                    if (ctx.remembered && ctx.remembered->produced) {
                        facts.rememberedKnown = true;
                        facts.isRemembered = ctx.remembered->cards.contains(permanent);
                    }
                    effectsupport::applyRememberedPlayers(facts, ctx.remembered, p);
                    const rules::Match m = spec.validCards.matches(facts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 matches; animate by hand").arg(nameOf(permanent));
                    }
                    if (m == rules::Match::Yes) {
                        chosen.append({p, permanent});
                    }
                }
            }
            if (chosen.isEmpty() && spec.zoneHand) {
                out.counts = true;
                return {}; // no card in hand matches: a normal no-op, not a refusal
            }
            if (chosen.isEmpty()) {
                return QStringLiteral("no permanent matches; nothing to animate");
            }
            if (chosen.size() > kMaxAnimated) {
                return QStringLiteral("more than %1 permanents match; animate them by hand").arg(kMaxAnimated);
            }
        } else if (!arriving.isEmpty()) {
            // nothing to choose now
        } else if (spec.defineRemembered) {
            // Tokens made earlier in this resolve have no card yet, and a remembering from another resolve isn't kept.
            if (!ctx.remembered || !ctx.remembered->produced || !ctx.remembered->pendingTokenGroups.isEmpty()) {
                return QStringLiteral("the server doesn't know which cards were remembered; animate by hand");
            }
            if (ctx.remembered->cards.size() > kMaxAnimated) {
                return QStringLiteral("more than %1 cards are remembered; animate them by hand").arg(kMaxAnimated);
            }
        } else {
            QList<EffectTarget> subjects;
            if (spec.hasTargets) {
                // A `TgtZone$ Stack` target is a spell; its buff is keyed by card, like a permanent's.
                if (!ctx.targeted || !ctx.targetCard ||
                    (ctx.targetZone != ZoneNames::TABLE && ctx.targetZone != ZoneNames::STACK)) {
                    return QStringLiteral("this effect needs a permanent or spell as its target");
                }
                subjects = ctx.targets;
                if (subjects.isEmpty()) {
                    subjects.append({nullptr, ctx.targetCard, ctx.targetController});
                }
            } else if (spec.defineMemory) {
                // MEMORY-DEFINED: the card the shared Defined reader names (Enchanted's host, or a card kept by an
                // earlier link / the source permanent). A buff names the card wherever it is, so no zone is required.
                if (const QString reason = definedresolver::resolveCardsAnywhere(
                        rules::DefinedSpec::parse(spec.defineMemoryForm), ctx, subjects);
                    !reason.isEmpty()) {
                    return reason;
                }
                if (subjects.isEmpty()) {
                    return {}; // a filtered form (`Self.nonCreature`) matched nothing: nothing to animate
                }
            } else if (spec.defineTriggered) {
                // DR2d: the permanent whose entering or tap for mana set the trigger off, from the offer's record.
                const QString form =
                    spec.defineTriggeredForm.isEmpty() ? QStringLiteral("TriggeredCard") : spec.defineTriggeredForm;
                // A spell-cast trigger's card is the spell on the stack: the buff is kept on it and follows it onto
                // the battlefield (aimAtCard), so it is looked for there when the battlefield has no such card.
                const rules::DefinedSpec named = rules::DefinedSpec::parse(form);
                const QString reason = definedresolver::resolveCards(named, ctx, ZoneNames::TABLE, subjects);
                if (!reason.isEmpty()) {
                    subjects.clear();
                    if (!definedresolver::resolveCards(named, ctx, ZoneNames::STACK, subjects).isEmpty()) {
                        subjects.clear();
                        return reason;
                    }
                }
                if (subjects.isEmpty()) {
                    return QStringLiteral("this Animate needs a permanent; animate it by hand");
                }
            } else if (spec.defineTargeted) {
                // The permanents an earlier link of the chain targeted (a Pump's, say); `ParentTarget` names the
                // latest targeted link's own targets, however many it took.
                const QString form =
                    spec.defineTargetedForm.isEmpty() ? QStringLiteral("Targeted") : spec.defineTargetedForm;
                if (const QString reason =
                        definedresolver::resolveCards(rules::DefinedSpec::parse(form), ctx, ZoneNames::TABLE, subjects);
                    !reason.isEmpty()) {
                    return reason;
                }
                if (subjects.isEmpty()) {
                    return QStringLiteral("this Animate needs a permanent; animate it by hand");
                }
            } else {
                Server_Card *card = ctx.sourcePermanent;
                if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
                    return QStringLiteral("the permanent to animate is not on the battlefield; do it by hand");
                }
                chosen.append({card->getZone()->getPlayer(), card});
            }
            for (const EffectTarget &subject : subjects) {
                chosen.append({subject.controller, subject.card});
            }
            for (const auto &[controller, card] : chosen) {
                if (!card || !controller || (ctx.isLeaving && ctx.isLeaving(card))) {
                    return QStringLiteral("%1 is leaving the battlefield; animate it by hand")
                        .arg(card ? nameOf(card) : QString());
                }
            }
        }
        if (spec.remembersAffected) {
            // MEMORY-PRODUCERS: `RememberAnimated$` / `RememberTargets$` hand the cards this link animates to the
            // later links of the resolve as `Defined$ Remembered` (Rise and Shine's counters, Flourishing Grapple's
            // damage). The cards exist already (a battlefield permanent, or a card about to enter), so they are
            // remembered by pointer like a RememberChanged move's.
            if (!ctx.remembered) {
                return QStringLiteral("the server can't keep the animated cards remembered; animate by hand");
            }
            for (Server_Card *card : arriving) {
                if (card && !ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                }
            }
            for (const auto &entry : chosen) {
                if (entry.second && !ctx.remembered->cards.contains(entry.second)) {
                    ctx.remembered->cards.append(entry.second);
                }
            }
            ctx.remembered->produced = true;
            ctx.remembered->producedExplicitly = true;
        }
        EndOfTurnBuff buff;
        buff.sourceName = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        buff.addKeywords = spec.keywords;
        buff.controllerTurnKeywords = spec.controllerTurnKeywords;
        buff.enchantKeywords = spec.enchantKeywords;
        buff.removeEnchantKeywords = spec.removeEnchantKeywords;
        buff.removeKeywords = spec.removeKeywords;
        buff.cantHaveKeywords = spec.cantHaveKeywords;
        buff.removeAllAbilities = spec.removeAllAbilities;
        buff.revertCost = spec.revertCost;
        // "If it would leave the battlefield, exile it instead" (a Whip-style reanimation), or the dies-only form
        // ("if it would die, exile it instead": a bounce still moves it normally).
        buff.exileIfLeaves = spec.exileIfLeaves;
        buff.exileIfDies = spec.exileIfDies;
        buff.untapHeldCounter = spec.untapHeldCounter;
        buff.cantLoseShield = spec.grantsCantLoseShield;
        buff.addTypes = spec.types + spec.subTypes;
        buff.newName = spec.newName;
        if (spec.duration == rules::AnimateSpec::Permanent ||
            spec.duration == rules::AnimateSpec::UntilAnimatedFaceup) {
            buff.duration = serverrules::Duration::permanent();
        }
        buff.removeCardTypes = spec.removeCardTypes;
        buff.removeSubTypes = spec.removeSubTypes;
        // M5c: RemoveEnchantmentTypes$ drops the enchantment subtypes; the animation's added ones come after it.
        buff.removeSubTypes = buff.removeSubTypes || spec.removeEnchantmentTypes;
        buff.removeCreatureTypes = spec.removeCreatureTypes;
        buff.removeLandTypes = spec.removeLandTypes;
        buff.removeTypes = spec.removeTypes;
        buff.allCreatureTypes = spec.addAllCreatureTypes;
        // Q3a: an instant or sorcery keeps its choice for the resolve (RememberedCards), so the type and colour are
        // known while planned and go straight into the buff; a permanent's choice is read as the effect runs.
        const bool spellType =
            spec.chosenType && !ctx.sourcePermanent && ctx.remembered && ctx.remembered->spellChosenType;
        const bool spellColor =
            spec.chosenColor && !ctx.sourcePermanent && ctx.remembered && ctx.remembered->spellChosenColor;
        if (spec.chosenType) {
            if (spellType) {
                buff.addTypes.append(*ctx.remembered->spellChosenType);
            } else if (!ctx.sourcePermanent) {
                return QStringLiteral("no permanent holds the chosen type; animate by hand");
            } else {
                buff.chosenType = true;
            }
        }
        if (spec.chosenColor) {
            if (spellColor) {
                for (const QString &part : ctx.remembered->spellChosenColor->split(QLatin1Char(','))) {
                    const QString name = part.trimmed();
                    const QString color = name.left(1).toUpper() + name.mid(1).toLower();
                    if (!QStringList{"White", "Blue", "Black", "Red", "Green"}.contains(color)) {
                        return QStringLiteral("the chosen color is not one the server can read; animate by hand");
                    }
                    if (!buff.colors.contains(color)) {
                        buff.colors.append(color);
                    }
                }
            } else if (!ctx.sourcePermanent) {
                return QStringLiteral("no permanent holds the chosen color; animate by hand");
            }
        }
        const bool readsPermanent = (spec.chosenType && !spellType) || (spec.chosenColor && !spellColor);
        buff.changesColors = !spec.colors.isEmpty() || spec.overwriteColors || spec.chosenColor;
        buff.overwriteColors = spec.overwriteColors;
        for (const QString &color : spec.colors) {
            if (color != QLatin1String("Colorless") && !buff.colors.contains(color)) {
                buff.colors.append(color);
            }
        }
        if (spec.duration == rules::AnimateSpec::UntilYourNextTurn) {
            if (!ctx.caster) {
                return QStringLiteral("nobody controls this animation; apply it by hand");
            }
            buff.duration = serverrules::Duration::untilTurnOf(ctx.caster->getPlayerId());
        }
        if (spec.duration == rules::AnimateSpec::UntilEndOfYourNextTurn ||
            spec.duration == rules::AnimateSpec::UntilYourNextUpkeep ||
            spec.duration == rules::AnimateSpec::UntilEndOfYourNextUpkeep) {
            if (!ctx.caster) {
                return QStringLiteral("nobody controls this animation; apply it by hand");
            }
            // "Your" is the owner of the card whose ability this is, not whoever controls the ability.
            Server_Card *host = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
            Server_Player *own = effectsupport::cardOwner(ctx.game, host, ctx.caster);
            const int yourId = own ? own->getPlayerId() : ctx.caster->getPlayerId();
            if (spec.duration == rules::AnimateSpec::UntilEndOfYourNextUpkeep) {
                // "Your" is whoever controls the ability that makes this (t8-836), not the card's owner.
                buff.duration =
                    serverrules::Duration::untilUpkeepEndOf(ctx.caster->getPlayerId(), ctx.game->getTurnNumber());
            } else if (spec.duration == rules::AnimateSpec::UntilEndOfYourNextTurn) {
                buff.duration = serverrules::Duration::untilEndOfTurnOf(yourId, ctx.game->getTurnNumber());
            } else {
                buff.duration = serverrules::Duration::untilUpkeepOf(yourId, ctx.game->getTurnNumber());
            }
        }
        if (spec.duration == rules::AnimateSpec::UntilEndOfCombat) {
            buff.duration = serverrules::Duration::endOfCombat();
        }
        if (spec.tiedToSource()) {
            // Like Pump: kept past the turn's end while the source stays (tapped / under this controller). CR 611.2b:
            // already over when the source isn't holding as the effect resolves, so nothing is animated.
            if (!ctx.sourcePermanent || !ctx.caster) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                  QStringLiteral("source-tied-duration:no-source"), QStringLiteral("resolve"));
                return QStringLiteral("this animation lasts only while its source does; apply it by hand");
            }
            buff.duration = serverrules::Duration::permanent();
            buff.duration.sourceKey = reinterpret_cast<quintptr>(ctx.sourcePermanent);
            buff.duration.sourceZoneChanges = ctx.sourcePermanent->getZoneChanges();
            buff.duration.sourceTapped = spec.duration == rules::AnimateSpec::UntilUntaps;
            if (spec.duration == rules::AnimateSpec::AsLongAsControl) {
                buff.duration.sourceController = ctx.caster->getPlayerId();
            }
            if (!ctx.game->buffSourceHolds(buff)) {
                return {}; // already over: nothing is animated
            }
        }
        if (spec.removeThisAbility) {
            // M5c: the activated ability that made this animation stops being usable while it stands. Only an
            // activated ability has an index to hide; a trigger has none.
            const int index = ctx.spell ? ctx.spell->getOfferedAbility() : -1;
            if (!ctx.sourcePermanent || !ctx.spell || index < 0) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                  QStringLiteral("remove-this-ability:no-index"), QStringLiteral("resolve"));
                return QStringLiteral("the ability that made this animation can't be named; apply it by hand");
            }
            buff.removedAbilityIndex = index;
        }
        if (!spec.triggers.isEmpty() || !spec.abilities.isEmpty() || !spec.statics.isEmpty() ||
            !spec.damageDrawReplacements.isEmpty()) {
            // The triggers and abilities are SVars of the face that granted them; the offer is a token of that card.
            if (!ctx.spell || ctx.spell->getFaceDown() || !ctx.spell->getActiveFace().isEmpty()) {
                return QStringLiteral(
                    "this Animate grants abilities from a card the server can't name; apply it by hand");
            }
            buff.addTriggers = spec.triggers;
            buff.addAbilities = spec.abilities; // CONT-GRANTS-5: grantedAbilitiesOf derives them from the buff
            buff.addStatics = spec.statics;     // AG2: StaticGrants::of reads the combat lines from the buff
            buff.addDamageLines = spec.damageDrawReplacements; // t8-960: effectsupport::damageBody reads them
            buff.grantProviderId = ctx.spell->getProviderId();
        }
        if (spec.hasPower || spec.hasToughness) {
            // Worked out once, as the effect resolves (CR 608.2h), from the board and the link's target.
            int power = spec.power;
            int toughness = spec.toughness;
            if (chosen.size() + arriving.size() > 1 && ((spec.powerIsExpr && spec.powerExpr.usesTarget()) ||
                                                        (spec.toughnessIsExpr && spec.toughnessExpr.usesTarget()))) {
                return QStringLiteral("each target gets its own power and toughness here; animate them by hand");
            }
            if (spec.hasPower != spec.hasToughness) {
                // Only one stat is set: the buff sets just that side (layer 7b), so the other stays whatever the
                // printed number, a copy, a face-down 2/2, a static or another animation makes it. Refuse a permanent
                // with no plain base to leave it to.
                if (chosen.isEmpty() || !arriving.isEmpty() || spec.defineRemembered || spec.all || !ctx.library) {
                    return QStringLiteral("this Animate sets only one of power and toughness; apply it by hand");
                }
                for (const auto &[controller, card] : chosen) {
                    int basePower = 0;
                    int baseToughness = 0;
                    bool bothSides = false;
                    const bool eotBase = ctx.game->eotSetPtOf(controller->getPlayerId(), card->getId(), basePower,
                                                              baseToughness, &bothSides) &&
                                         bothSides;
                    if (!card->getFaceDown() && !eotBase &&
                        !serverrules::basePtOf(*ctx.library, card, basePower, baseToughness)) {
                        return QStringLiteral("%1 has no plain printed power and toughness; animate it by hand")
                            .arg(nameOf(card));
                    }
                }
            }
            // A static's count (A6) is kept as the expression and read on every recompute; only the Animate line's
            // own `Power$ X` is worked out here, once.
            if ((spec.powerIsExpr && !spec.livePower &&
                 !effectsupport::evalAmount(link.param(QStringLiteral("Power")), ctx, &power)) ||
                (spec.toughnessIsExpr && !spec.liveToughness &&
                 !effectsupport::evalAmount(link.param(QStringLiteral("Toughness")), ctx, &toughness))) {
                return QStringLiteral("this animation's power or toughness can't be worked out; apply it by hand");
            }
            if (spec.livePower) {
                buff.livePower = true;
                buff.livePowerExpr = std::make_shared<const rules::CountExpr>(spec.powerExpr);
            }
            if (spec.liveToughness) {
                buff.liveToughness = true;
                buff.liveToughnessExpr = std::make_shared<const rules::CountExpr>(spec.toughnessExpr);
            }
            buff.liveCda = spec.livePtCda;
            buff.setsPT = true;
            buff.setsPower = spec.hasPower;
            buff.setsToughness = spec.hasToughness;
            buff.setPower = power;
            buff.setToughness = toughness;
            buff.addPower = spec.addPower;
            buff.addToughness = spec.addToughness;
            if (spec.liveAddPower) {
                buff.liveAddPowerExpr = std::make_shared<const rules::CountExpr>(spec.addPowerExpr);
            }
            if (spec.liveAddToughness) {
                buff.liveAddToughnessExpr = std::make_shared<const rules::CountExpr>(spec.addToughnessExpr);
            }
        }
        if (spec.defineRemembered || !arriving.isEmpty()) {
            buff.whileFaceDown = spec.duration == rules::AnimateSpec::UntilAnimatedFaceup;
            if (spec.perpetual && spec.defineRemembered) {
                PlannedEffect *made = ctx.remembered->pendingConjure;
                ctx.remembered->pendingConjure = nullptr;
                out.effects.append(
                    std::make_shared<AnimateRememberedEffect>(ctx.game, ctx.players, ctx.remembered->cards, buff,
                                                              nullptr, false, spec.atEot, false, false, true, made));
                return {};
            }
            out.effects.append(std::make_shared<AnimateRememberedEffect>(
                ctx.game, ctx.players, spec.defineRemembered ? ctx.remembered->cards : arriving, buff,
                readsPermanent ? ctx.sourcePermanent : nullptr, spec.noteRemembered, spec.atEot,
                spec.chosenColor && !spellColor, spec.defineRemembered));
            return {};
        }
        QList<EndOfTurnBuff> buffs;
        if (ctx.remembered && ctx.library) {
            // M5c: a later link of this chain (the Licid's Attach) judges the animated card before the buff exists.
            for (const auto &entry : chosen) {
                QStringList types = serverrules::factsOf(*ctx.library, entry.second, entry.first == ctx.caster).types;
                rules::applyTypeChange(types, buff.removeCardTypes, buff.removeSubTypes, buff.removeCreatureTypes,
                                       buff.addTypes, buff.removeLandTypes, buff.removeTypes);
                ctx.remembered->plannedTypes.insert(entry.second, types);
                if (!buff.enchantKeywords.isEmpty() || !buff.removeEnchantKeywords.isEmpty()) {
                    // A removal rides along with a "-" prefix (see serverrules::effectiveEnchantKeywords).
                    QStringList planned = buff.enchantKeywords;
                    for (const QString &removed : buff.removeEnchantKeywords) {
                        planned.append(QLatin1Char('-') + removed);
                    }
                    ctx.remembered->plannedEnchant.insert(entry.second, planned);
                }
            }
        }
        QList<Server_Card *> exiled;
        QList<QPair<Server_Card *, int>> aimed; // per buff, for AnimateEffect
        for (const auto &entry : chosen) {
            EndOfTurnBuff one = buff;
            if (!spec.zoneHand && entry.second && entry.second->getZone() &&
                entry.second->getZone()->getName() == QLatin1String(ZoneNames::EXILE)) {
                // An earlier step of this resolve may put it onto the battlefield (Anzrag's Rampage): it is found when
                // the step runs, so the buff is tied to the object it is then.
                exiled.append(entry.second);
                continue;
            }
            if (spec.zoneHand) {
                // The buff holds the card object through every zone (like a perpetual pump), so the id is not its key.
                if (!entry.second || !entry.first) {
                    continue;
                }
                one.duration = serverrules::Duration::perpetualOn(entry.second);
                one.targetPlayerId = entry.first->getPlayerId();
                one.targetCardId = EndOfTurnBuff::kOffBattlefield;
                buffs.append(one);
                aimed.append({nullptr, 0});
                continue;
            }
            if (!aimAtCard(one, entry.second, entry.first)) {
                continue; // a card that isn't a permanent, a spell or kept in exile is not animated
            }
            if (spec.duration == rules::AnimateSpec::UntilAnimatedFaceup) {
                // t8-836: it lasts only while the permanent stays face down (turning it up ends it, as for
                // `FaceDownSetType$`); one that is already face up has nothing left to last.
                if (!entry.second || !entry.second->getFaceDown() || !entry.second->getZone() ||
                    entry.second->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
                    continue;
                }
                one.whileFaceDown = true;
            }
            buffs.append(one);
            const bool permanent = entry.second->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
            aimed.append({permanent ? entry.second : nullptr, permanent ? entry.second->getZoneChanges() : 0});
        }
        if (spec.imprintRemembered) {
            if (!exiled.isEmpty()) {
                return QStringLiteral("this animation imprints cards on a card in exile; apply it by hand");
            }
            if (!ctx.remembered || !ctx.remembered->produced) {
                return QStringLiteral(
                    "this effect imprints cards remembered by another effect, which the server doesn't keep; "
                    "apply it by hand");
            }
            QList<Server_Card *> permanents;
            for (const auto &entry : aimed) {
                if (entry.first) {
                    permanents.append(entry.first);
                }
            }
            out.effects.append(std::make_shared<AnimateImprintEffect>(ctx.game, permanents, ctx.remembered->cards));
        }
        if (!exiled.isEmpty()) {
            out.effects.append(std::make_shared<AnimateRememberedEffect>(
                ctx.game, ctx.players, exiled, buff, readsPermanent ? ctx.sourcePermanent : nullptr, false, spec.atEot,
                spec.chosenColor && !spellColor, true));
            if (buffs.isEmpty()) {
                return {};
            }
        }
        out.effects.append(std::make_shared<AnimateEffect>(ctx.game, buffs,
                                                           readsPermanent ? ctx.sourcePermanent : nullptr, spec.atEot,
                                                           spec.chosenColor && !spellColor, ctx.players, aimed));
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // an animation that already ended with the turn leaves nothing to take back
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
        for (const QVariant &entry : step.data.value(QStringLiteral("endStepDuties")).toList()) {
            const QVariantMap duty = entry.toMap();
            game->removeEndStepDuty(duty.value(QStringLiteral("player")).toInt(),
                                    duty.value(QStringLiteral("card")).toInt());
        }
        for (const QVariant &entry : step.data.value(QStringLiteral("imprints")).toList()) {
            const QVariantMap one = entry.toMap();
            Server_Player *p = effecthandlers::findLivePlayer(game, one.value(QStringLiteral("player")).toInt());
            Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
            if (Server_Card *card = table ? table->getCard(one.value(QStringLiteral("card")).toInt()) : nullptr) {
                card->setImprintedCards(imprintCardsOf(game, one.value(QStringLiteral("before")).toStringList()));
            }
        }
        for (const QVariant &entry : step.data.value(QStringLiteral("notes")).toList()) {
            const QVariantMap note = entry.toMap();
            Server_Player *p = effecthandlers::findLivePlayer(game, note.value(QStringLiteral("player")).toInt());
            Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
            if (Server_Card *card = table ? table->getCard(note.value(QStringLiteral("card")).toInt()) : nullptr) {
                card->setNotedCards(note.value(QStringLiteral("before")).toStringList());
            }
        }
    }
};

class PermanentCreatureEffect : public PlannedEffect
{
public:
    PermanentCreatureEffect(Server_Game *_game, Server_Player *_caster, Server_Card *_spell)
        : game(_game), caster(_caster), spell(_spell)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        effecthandlers::enterPermanentSpell(game, caster, spell, ges, undoSteps); // undone by PermanentEnters
    }

private:
    Server_Game *game;
    Server_Player *caster;
    Server_Card *spell;
};

/// `SP$ PermanentCreature` / `SP$ PermanentNoncreature`: Resolve puts the permanent spell onto the battlefield (its
/// costs were paid on casting).
class PermanentCreatureHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("PermanentCreature");
    }

    QStringList apis() const override
    {
        return {QStringLiteral("PermanentCreature"), QStringLiteral("PermanentNoncreature")};
    }

    QString plan(const rules::ScriptAbility &, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.caster || !ctx.spell || ctx.spell->getDestroyOnZoneChange()) {
            return QStringLiteral("a copy of a permanent spell is put onto the battlefield by hand");
        }
        out.effects.append(std::make_shared<PermanentCreatureEffect>(ctx.game, ctx.caster, ctx.spell));
        out.placesSpell = true;
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makePermanentCreatureHandler()
{
    return std::make_shared<PermanentCreatureHandler>();
}

std::shared_ptr<const EffectHandler> effecthandlers::makeAnimateHandler()
{
    return std::make_shared<AnimateHandler>();
}
