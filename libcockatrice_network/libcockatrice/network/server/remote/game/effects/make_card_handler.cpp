// MakeCard: the resolve side. The support side is libcockatrice/rules/effects/make_card.cpp.
// A conjured card is a real card (not a token) that the card database knows: the server takes the name from the card
// script library, as the Token handler reads its token scripts, and refuses a name it has no script for. It is made in
// the caster's hand (the others see a card they can't read, like one drawn), graveyard, exile or battlefield. The undo
// step deletes the cards.

#include "../../server_response_containers.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_utils.h"
#include "../game_state_snapshot.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_enter_event.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QVariant>
#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effects/seek_make_card.h>
#include <libcockatrice/rules/link_specs/make_card_link_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/utility/zone_names.h>
#include <random>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("MakeCard");

/// Draft offers this many cards from the spellbook.
constexpr int kDraftOffered = 3;

class MakeCardEffect : public PlannedEffect
{
public:
    MakeCardEffect(Server_Player *_player,
                   QString _name,
                   QString _zone,
                   int _amount,
                   int _gridRow,
                   bool _onTop,
                   bool _tapped)
        : player(_player), name(std::move(_name)), zoneName(std::move(_zone)), amount(_amount), gridRow(_gridRow),
          onTop(_onTop), tapped(_tapped)
    {
    }

    bool foldConjureMove(const QString &zone, bool _tapped) override
    {
        if (!player->getZones().value(zone)) {
            return false;
        }
        zoneName = zone;
        tapped = _tapped;
        return true;
    }

    [[nodiscard]] QList<Server_Card *> madeTokens() const override
    {
        return madeCards;
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = player->getZones().value(zoneName);
        if (!zone) {
            return;
        }
        const bool library = zoneName == QLatin1String(ZoneNames::DECK);
        const bool hidden = zoneName == QLatin1String(ZoneNames::HAND) || library;
        QVariantList created;
        for (int i = 0; i < amount; ++i) {
            // A card made in the hand is created face down so only its owner is told the name, then turned up again.
            const bool onTable = zoneName == QLatin1String(ZoneNames::TABLE);
            // A library position is an index: the top is 0, else a random one (the cards are shuffled in).
            const int size = int(zone->getCards().size());
            const int x = onTable ? -1 : (library ? (onTop ? 0 : int(rng->rand(0, size))) : size);
            Server_Card *card = player->createTokenCard(zone, {name, QString()}, x, onTable ? gridRow : 0, QString(),
                                                        false, ges, hidden);
            if (!card) {
                break;
            }
            if (onTable && tapped) {
                // TAPPED: a conjured permanent that enters tapped. The undo step deletes it, so the tap needs no
                // undo of its own.
                player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrTapped,
                                          QStringLiteral("1"));
            }
            if (library) {
                card->setFaceDown(false); // nobody sees a library card, so there is no flip to announce
            } else if (hidden) {
                card->setFaceDown(false);
                Event_SetCardAttr event;
                event.set_zone_name(zone->getName().toStdString());
                event.set_card_id(card->getId());
                event.set_attribute(AttrFaceDown);
                event.set_attr_value("0");
                ges.enqueueGameEvent(event, player->getPlayerId());
            }
            created.append(card->getId());
            madeCards.append(card);
        }
        if (created.isEmpty()) {
            return;
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = player->getPlayerId();
        step.data.insert(QStringLiteral("ids"), created);
        step.data.insert(QStringLiteral("zone"), zoneName);
        undoSteps.append(step);
    }

private:
    Server_Player *player;
    QString name;
    QString zoneName;
    int amount;
    int gridRow; ///< Battlefield grid row (0 creatures, 1 other nonland, 2 lands); unused off the table.
    bool onTop;  ///< Library only: `LibraryPosition$ 0` puts the cards on top instead of at random places.
    bool tapped; ///< Battlefield only: the conjured permanents enter tapped.
    QList<Server_Card *> madeCards; ///< the cards execute() made, for a later link that reads them
};

class MakeCardHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("MakeCard"), QStringLiteral("Draft")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("Draft")) {
            return planDraft(link, ctx, out);
        }
        const QString manual = QStringLiteral("this MakeCard is not resolved by the server yet");
        if (ctx.targeted || !ctx.caster ||
            rules::MakeCardLinkSpec(link).defined(QStringLiteral("You")).trimmed() != QLatin1String("You")) {
            return manual;
        }
        const QString zoneName = rules::makeCardZone(rules::MakeCardLinkSpec(link).zone().trimmed());
        QString name = rules::MakeCardLinkSpec(link).name().trimmed();
        bool noNameLeft = false;
        if (name == QLatin1String("ChosenName")) {
            // Q3c: the name a NameCard link earlier in this resolve chose (kept for the resolve, not read from the
            // source permanent, which may hold an older choice).
            if (!ctx.remembered || !ctx.remembered->plannedChosenName) {
                const QString reason = QStringLiteral("no card name was chosen for this MakeCard; make it by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            name = *ctx.remembered->plannedChosenName;
            noNameLeft = name.isEmpty();
        }
        if (rules::MakeCardLinkSpec(link).definedName().trimmed() == QLatin1String("TriggeredCard")) {
            // A duplicate of the card whose event set this trigger off: its name, read while it is still that card.
            // An entry hands over the card itself; a zone change or death names it in the zone it moved to.
            const Server_Card *event = nullptr;
            if (ctx.spell) {
                const auto &offered = ctx.spell->getOfferedEvent();
                event = offered.cardPtr()      ? offered.cardPtr()
                        : offered.newCardPtr() ? offered.newCardPtr()
                                               : offered.spellPtr();
            }
            if (!event) {
                const QString reason = QStringLiteral("the triggering card is gone; make the duplicate by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            name = event->getName();
        }
        if (rules::MakeCardLinkSpec(link).definedName().trimmed() == QLatin1String("Self")) {
            // A duplicate of the permanent running this effect (Double team): its name.
            if (!ctx.sourcePermanent) {
                const QString reason = QStringLiteral("the source card is gone; make the duplicate by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            // A copy of another card is that card (CR 707.2), so its copiable name wins over its own.
            name = ctx.sourcePermanent->getCopyOf().isEmpty() ? ctx.sourcePermanent->getName()
                                                              : ctx.sourcePermanent->getCopyOf();
        }
        QStringList chosenNames;
        bool rememberedNames = false;
        if (rules::MakeCardLinkSpec(link).definedName().trimmed() == QLatin1String("ChosenCard")) {
            // A duplicate of each card a ChooseCard link of this resolve picked (its name, read where it sits now).
            QList<EffectTarget> picked;
            const QString why = definedresolver::resolveCardsAnywhere(
                rules::DefinedSpec::parse(QStringLiteral("ChosenCard")), ctx, picked);
            for (const EffectTarget &target : picked) {
                if (target.card) {
                    chosenNames.append(target.card->getName());
                }
            }
            if (why.isEmpty() && chosenNames.isEmpty() && ctx.remembered && ctx.remembered->chosenProduced) {
                return {}; // the ChooseCard of this resolve picked nothing (CR 609.3): there is nothing to conjure
            }
            if (!why.isEmpty() || chosenNames.isEmpty()) {
                const QString reason = why.isEmpty() ? QStringLiteral("no card was chosen for this MakeCard; make the "
                                                                      "duplicate by hand")
                                                     : why;
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            name = chosenNames.first();
        }
        if (rules::MakeCardLinkSpec(link).definedName().trimmed() == QLatin1String("Remembered")) {
            // A duplicate of each card an earlier link of this resolve remembered (read where it sits now).
            // Only the names are read, so a card an earlier link sacrifices or moves (marked leaving) still counts.
            EffectPlanContext nameCtx = ctx;
            nameCtx.isLeaving = {};
            QList<EffectTarget> picked;
            const QString why = definedresolver::resolveCardsAnywhere(
                rules::DefinedSpec::parse(QStringLiteral("Remembered")), nameCtx, picked);
            for (const EffectTarget &target : picked) {
                if (target.card) {
                    chosenNames.append(target.card->getName());
                }
            }
            if (!why.isEmpty()) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       why, QStringLiteral("resolve"));
                return why;
            }
            if (chosenNames.isEmpty()) {
                return {}; // nothing was remembered (CR 609.3): there is nothing to conjure
            }
            name = chosenNames.first();
            rememberedNames = true;
        }
        if (zoneName.isEmpty() || (name.isEmpty() && !noNameLeft) ||
            rules::MakeCardLinkSpec(link).conjure().trimmed() != QLatin1String("True")) {
            return manual;
        }
        const auto read = effectsupport::readCount(link, QStringLiteral("Amount"), ctx, QStringLiteral("1"));
        if (!read || *read > 20) {
            return manual;
        }
        const int amount = *read;
        if (noNameLeft || amount == 0) {
            return {}; // every name is already chosen (#2806), or no copies: there is nothing to conjure
        }
        if (chosenNames.size() > 1 && !rememberedNames) {
            return manual; // one effect per name is not planned yet
        }
        const bool onTop = rules::MakeCardLinkSpec(link).libraryPosition().trimmed() == QLatin1String("0");
        if (rules::MakeCardLinkSpec(link).hasLibraryPosition() &&
            !(onTop && zoneName == QLatin1String(ZoneNames::DECK))) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                   QStringLiteral("param:MakeCard.LibraryPosition"), QStringLiteral("resolve"));
            return manual;
        }
        // MADE-CARD-ATTACKING: the made card does not exist while the chain is planned, so only the chain that
        // reads it as a whole is run: the ChangeCombatants right after sends the card into combat (it finds this
        // effect in pendingConjure and acts on the card once it exists). Any other reader of the card stays manual.
        const bool remembersMade = rules::MakeCardLinkSpec(link).rememberMade().trimmed() == QLatin1String("True");
        if (remembersMade) {
            const rules::CardFace *spellFace =
                ctx.spell && ctx.library ? serverrules::faceOf(*ctx.library, ctx.spell) : nullptr;
            const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
            if (!svars || !ctx.remembered ||
                !(rules::makeCardEntersAttacking(link, *svars) || rules::makeCardDuplicatesSelf(link, *svars))) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       QStringLiteral("param:MakeCard.RememberMade"), QStringLiteral("resolve"));
                return manual; // the made cards don't exist while the chain is planned
            }
        }
        if (!ctx.caster->getZones().value(zoneName)) {
            return QStringLiteral("the zone is unavailable");
        }
        const QStringList names = rememberedNames ? chosenNames : QStringList{name};
        for (const QString &each : names) {
            const rules::CardScriptLibrary::Lookup found = ctx.library->find(each);
            if (!found) {
                return QStringLiteral("the card database has no card named %1; make it by hand").arg(each);
            }
            const int faceIndex = found.face >= 0 && found.face < found.script->faces.size() ? found.face : 0;
            if (zoneName == ZoneNames::TABLE && !found.script->faces.isEmpty() &&
                EnterBatch::faceEntersUnderChosenControl(found.script->faces[faceIndex])) {
                const QString reason = QStringLiteral("%1 enters under an opponent's control of its caster's choice; "
                                                      "make it by hand")
                                           .arg(each);
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            const int gridRow = found.script->faces.isEmpty()
                                    ? 0
                                    : rules::tableGridRow(rules::parseTypeLine(found.script->faces[faceIndex].types));
            auto made = std::make_shared<MakeCardEffect>(ctx.caster, each, zoneName, amount, gridRow, onTop,
                                                         rules::MakeCardLinkSpec(link).tapped().trimmed() ==
                                                             QLatin1String("True"));
            if (remembersMade) {
                ctx.remembered->pendingConjure = made.get();
            }
            out.effects.append(made);
        }
        return {};
    }

    /// Draft: the caster picks one of up to three spellbook cards and conjures it into their hand. Planning asks the
    /// same question again on every pass, so the three cards come from a generator seeded by the game's state at this
    /// resolve (not from the shared rng, which would offer different cards each pass and turn the answer stale).
    QString planDraft(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        const rules::MakeCardLinkSpec linkSpec{link};
        const QString manual = QStringLiteral("this Draft is not resolved by the server yet");
        if (ctx.targeted || !ctx.caster || !ctx.library ||
            linkSpec.defined(QStringLiteral("You")).trimmed() != QLatin1String("You")) {
            return manual;
        }
        Server_CardZone *hand = ctx.caster->getZones().value(ZoneNames::HAND);
        if (!hand) {
            return QStringLiteral("the zone is unavailable");
        }
        QStringList pool;
        for (const QString &name : rules::draftSpellbook(linkSpec.spellbook())) {
            if (ctx.library->find(name)) {
                pool.append(name);
            }
        }
        if (pool.isEmpty()) {
            const QString reason = QStringLiteral("the card database has none of the spellbook's cards; draft by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        quint64 seed = ctx.game ? ctx.game->getDraftSecret() : 0;
        for (const int part :
             {ctx.game ? ctx.game->getGameId() : 0, ctx.game ? ctx.game->getTurnNumber() : 0,
              ctx.spell ? ctx.spell->getId() : 0, ctx.caster->getPlayerId(), int(hand->getCards().size()),
              int(ctx.caster->getZones().value(ZoneNames::GRAVE)
                      ? ctx.caster->getZones().value(ZoneNames::GRAVE)->getCards().size()
                      : 0)}) {
            seed = seed * 31ull + static_cast<quint64>(part);
        }
        std::mt19937_64 gen(static_cast<std::uint64_t>(seed));
        effectsupport::shuffleInPlace(pool, gen);
        pool = pool.mid(0, kDraftOffered);
        PromptSpec spec;
        spec.kind = PromptSpec::PickMode;
        spec.responderId = ctx.caster->getPlayerId();
        spec.min = 1;
        spec.max = 1;
        spec.text = QStringLiteral("Draft a card from %1's spellbook").arg(nameOf(ctx.spell));
        for (const QString &name : pool) {
            PromptOption option;
            option.key = name;
            option.label = name;
            spec.options.append(option);
        }
        QStringList keys;
        if (!ctx.ask(spec, keys)) {
            return {}; // the resolver reports the question, or why the stored answer no longer fits
        }
        const QString name = keys.value(0);
        const rules::CardScriptLibrary::Lookup found = ctx.library->find(name);
        if (!found) {
            return QStringLiteral("the card database has no card named %1; draft by hand").arg(name);
        }
        const int faceIndex = found.face >= 0 && found.face < found.script->faces.size() ? found.face : 0;
        const int gridRow = found.script->faces.isEmpty()
                                ? 0
                                : rules::tableGridRow(rules::parseTypeLine(found.script->faces[faceIndex].types));
        auto effect =
            std::make_shared<MakeCardEffect>(ctx.caster, name, QString(ZoneNames::HAND), 1, gridRow, false, false);
        if (linkSpec.rememberDrafted().trimmed() == QLatin1String("True")) {
            if (!ctx.remembered) {
                return QStringLiteral("Draft can't remember its card here yet");
            }
            ctx.remembered->pendingConjure = effect.get();
        }
        out.effects.append(effect);
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *zone = p ? p->getZones().value(step.data.value(QStringLiteral("zone")).toString()) : nullptr;
        if (!zone) {
            return QStringLiteral("the player who conjured is no longer in the game");
        }
        for (const QVariant &id : step.data.value(QStringLiteral("ids")).toList()) {
            if (!effectsupport::cardInZone(zone, id.toInt())) {
                return QStringLiteral("a conjured card has left %1").arg(zone->getName());
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *zone = p->getZones().value(step.data.value(QStringLiteral("zone")).toString());
        const QVariantList ids = step.data.value(QStringLiteral("ids")).toList();
        for (int i = int(ids.size()) - 1; i >= 0; --i) {
            Server_Card *card = effectsupport::cardInZone(zone, ids[i].toInt());
            if (!card) {
                continue;
            }
            zone->removeCard(card);
            Event_DestroyCard event;
            event.set_zone_name(zone->getName().toStdString());
            event.set_card_id(static_cast<google::protobuf::uint32>(card->getId()));
            ges.enqueueGameEvent(event, p->getPlayerId());
            SnapshotRegistry::retire(game, card);
        }
    }
};

} // namespace

namespace effecthandlers
{
std::shared_ptr<const EffectHandler> makeMakeCardHandler(); // declared in effect_handler.cpp, not the header
}

std::shared_ptr<const EffectHandler> effecthandlers::makeMakeCardHandler()
{
    return std::make_shared<MakeCardHandler>();
}
