// Play: the resolve side. The support side is libcockatrice/rules/effects/play.cpp.
// Casts (or copies and casts) cards remembered earlier in the same resolve without paying their mana costs by
// placing them (or token copies) on the controller's stack for normal resolution.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_offer_lifecycle.h"
#include "../effect_support_token_planner.h"
#include "../effect_support_utils.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QPointer>
#include <QRegularExpression>
#include <QVariantMap>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <utility>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::findOwner;
using effectsupport::moveCards;
using rules::namesTerm;

namespace
{

const QString kFamily = QStringLiteral("Play");

/// PLAY-POOL-OWNER: whether @p text names whose cards the pool holds (`ControlledBy` / `OwnedBy` / a
/// `Targeted...` term, the source itself). Mirrors the rule in effects/play.cpp: an unqualified pool is the
/// caster's own zones.
bool namesPoolPlayer(const QString &text)
{
    return namesTerm(text, QStringLiteral("Self")) || namesTerm(text, QStringLiteral("TargetedPlayerCtrl")) ||
           namesTerm(text, QStringLiteral("TargetedPlayerOwn")) || text.contains(QLatin1String("ControlledBy ")) ||
           text.contains(QLatin1String("OwnedBy ")) || text.contains(QLatin1String("Targeted."));
}

QStringList parseValidZones(const QString &raw)
{
    QStringList zones;
    for (const QString &part : raw.trimmed().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString name = part.trimmed();
        if (name == QLatin1String("Exile")) {
            zones.append(QString::fromLatin1(ZoneNames::EXILE));
        } else if (name == QLatin1String("Graveyard")) {
            zones.append(QString::fromLatin1(ZoneNames::GRAVE));
        } else if (name == QLatin1String("Hand")) {
            zones.append(QString::fromLatin1(ZoneNames::HAND));
        } else if (name == QLatin1String("Library")) {
            zones.append(QString::fromLatin1(ZoneNames::DECK));
        } else if (name == QLatin1String("Command")) {
            zones.append(QString::fromLatin1(ZoneNames::COMMAND));
        }
    }
    return zones;
}

/// The zones a card can be cast from by a Play effect (never the battlefield or the stack).
QStringList castableZones()
{
    return {QString::fromLatin1(ZoneNames::HAND), QString::fromLatin1(ZoneNames::GRAVE),
            QString::fromLatin1(ZoneNames::EXILE), QString::fromLatin1(ZoneNames::DECK),
            QString::fromLatin1(ZoneNames::COMMAND)};
}

bool matchesValidSA(const QStringList &allowedSAs,
                    const rules::CardFacts &baseFacts,
                    const EffectPlanContext &ctx,
                    bool &unknown)
{
    unknown = false;
    if (allowedSAs.isEmpty()) {
        return true;
    }
    if (!baseFacts.typesKnown) {
        unknown = true;
        return false;
    }
    for (const QString &sa : allowedSAs) {
        if (sa.contains(QLatin1Char('.'))) {
            // REMEMBERED-PLAY: `Spell.cmcLE4`, `Instant.cmcLEX`, `Spell.nonCreature+YouOwn` read as card selectors.
            // Each alternative evaluates its own numeric test (X, Y, Z, ...) from the face's SVars.
            const QString selector = rules::playSASelector(sa);
            const rules::ValidSelector sel =
                selector.isEmpty()
                    ? rules::ValidSelector{}
                    : rules::ValidSelector::parse(selector, {.allowX = true, .allowY = true, .allowNamedVar = true});
            rules::CardFacts facts = baseFacts;
            if (sel.isSupported() && sel.usesX()) {
                int x = 0;
                if (!effectsupport::evalAmount(sel.xVar, ctx, &x)) {
                    unknown = true;
                    return false;
                }
                facts.xValue = x;
            }
            const rules::Match m = sel.isSupported() ? sel.matches(facts) : rules::Match::Unknown;
            if (m == rules::Match::Yes) {
                return true;
            }
            if (m == rules::Match::Unknown) {
                unknown = true;
                return false;
            }
            continue;
        }
        if (sa == QLatin1String("Spell")) {
            if (!baseFacts.types.contains(QStringLiteral("Land"))) {
                return true;
            }
        } else if (baseFacts.types.contains(sa)) {
            return true;
        }
    }
    return false;
}

class PlayCopyEffect : public PlannedEffect
{
public:
    PlayCopyEffect(Server_Player *_caster, Server_Card *_card, QStringList _allowedZones)
        : caster(_caster), card(_card), allowedZones(std::move(_allowedZones))
    {
    }

    /// NOTED-PLAY: a copy of a noted name; there is no card to look at.
    PlayCopyEffect(Server_Player *_caster, QString _name, QString _providerId)
        : caster(_caster), notedName(std::move(_name)), notedProviderId(std::move(_providerId))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        const bool noted = !notedName.isEmpty();
        if (!caster || (!noted && !card)) {
            return;
        }
        if (!noted) {
            Server_CardZone *zone = card->getZone();
            if (!zone || (!allowedZones.isEmpty() && !allowedZones.contains(zone->getName()))) {
                return;
            }
        }
        Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
        if (!stack) {
            return;
        }
        const QString name = noted ? notedName : card->getName();
        const QString annotation = QStringLiteral("Copy of %1 (cast without paying its mana cost)").arg(name);
        Server_Card *copy = caster->createTokenCard(stack, {name, noted ? notedProviderId : card->getProviderId()},
                                                    stack->getCards().size(), 0, annotation, true, ges);
        copy->setCastOption(QStringLiteral("play:copy"));
        copy->setCopyOf(name);
        if (!noted && !card->getActiveFace().isEmpty()) {
            copy->setActiveFace(card->getActiveFace());
        }
        // PLAY-REMEMBER: only a copy that reached the stack was cast, so only that one is remembered.
        madeCopy = copy;

        ResolveUndoStep undoStep = effecthandlers::handlerStep(kFamily, caster->getPlayerId(), copy->getId());
        undoStep.data.insert(QStringLiteral("copy"), true);
        undoStep.data.insert(QStringLiteral("name"), name);
        undoSteps.append(undoStep);
    }

    /// TOKEN-MEMORY: the cast copy, filed under tokenGroup so a later link of this resolve reads it as remembered.
    [[nodiscard]] QList<Server_Card *> madeTokens() const override
    {
        return madeCopy ? QList<Server_Card *>{madeCopy.data()} : QList<Server_Card *>{};
    }

private:
    Server_Player *caster;
    QPointer<Server_Card> card;
    QStringList allowedZones;
    QString notedName;
    QString notedProviderId;
    QPointer<Server_Card> madeCopy; ///< the copy execute() put on the stack, if any
};

class PlayCardEffect : public PlannedEffect
{
public:
    PlayCardEffect(Server_Player *_caster,
                   Server_Card *_card,
                   QStringList _allowedZones,
                   bool _suspendCast = false,
                   bool _replaceGraveyard = false,
                   bool _allowOpponentGraveyard = false,
                   bool _free = false,
                   bool _allowOpponentHand = false,
                   bool _allowOpponentLibrary = false,
                   RememberedCards *_remembered = nullptr,
                   bool _imprintPlayed = false,
                   bool _forgetRemembered = false,
                   Server_Card *_imprintOn = nullptr,
                   QList<Server_Card *> _forgotten = {})
        : caster(_caster), card(_card), allowedZones(std::move(_allowedZones)), suspendCast(_suspendCast),
          replaceGraveyard(_replaceGraveyard), allowOpponentGraveyard(_allowOpponentGraveyard), free(_free),
          allowOpponentHand(_allowOpponentHand), allowOpponentLibrary(_allowOpponentLibrary), remembered(_remembered),
          imprintPlayed(_imprintPlayed), forgetRemembered(_forgetRemembered), imprintOn(_imprintOn),
          forgottenSoFar(std::move(_forgotten))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!caster || !card) {
            return;
        }
        Server_CardZone *from = card->getZone();
        Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
        if (!from || !stack || from == stack) {
            return;
        }
        // CAST-OTHERS: another player's card can be cast out of their exile (or their graveyard when targeted by
        // Play, their hand when the Play pools it: Mindclaw Shaman, or their library when an earlier link
        // remembered it there in place: Knowledge Exploitation).
        auto *holder = qobject_cast<Server_Player *>(from->getPlayer());
        const bool crossOwnerOk = from->getName() == QLatin1String(ZoneNames::EXILE) ||
                                  (allowOpponentGraveyard && from->getName() == QLatin1String(ZoneNames::GRAVE)) ||
                                  (allowOpponentHand && from->getName() == QLatin1String(ZoneNames::HAND)) ||
                                  (allowOpponentLibrary && from->getName() == QLatin1String(ZoneNames::DECK));
        if (!holder || (holder != caster && !crossOwnerOk)) {
            return;
        }
        if (!allowedZones.isEmpty() && !allowedZones.contains(from->getName())) {
            return;
        }
        const QString origin = from->getName();
        const int slot = int(from->getCards().indexOf(card));
        const int fromId = card->getId();
        const QString name = card->getName();

        // EXILED-WITH: leaving exile makes pruneEffectStatics drop the record, so keep it to restore on undo.
        QVariantMap exiledRecord;
        if (Server_Game *game = caster->getGame()) {
            for (const EffectStatic &entry : game->getEffectStatics()) {
                if (entry.exiledWith && !entry.remembered.isEmpty() &&
                    serverrules::isRememberedCard(entry.remembered.first(), card)) {
                    exiledRecord.insert(QStringLiteral("controllerId"), entry.controllerId);
                    exiledRecord.insert(QStringLiteral("sourcePlayerId"), entry.sourcePlayerId);
                    exiledRecord.insert(QStringLiteral("sourceCardId"), entry.sourceCardId);
                    exiledRecord.insert(QStringLiteral("sourceCard"), qulonglong(entry.sourceSerial));
                    exiledRecord.insert(QStringLiteral("duration"), serverrules::toVariant(entry.duration));
                    exiledRecord.insert(QStringLiteral("sourceZoneChanges"), entry.sourceZoneChanges);
                    exiledRecord.insert(QStringLiteral("exiledByCard"), entry.exiledByCard);
                    break;
                }
            }
        }

        // #4130: the undo puts this back, so the card is again the object other permanents remember (Living Lore).
        const CardRulesState rulesBefore = card->snapshotRules();

        // A library is addressed by position, not by card id.
        CardToMove move;
        move.set_card_id(origin == QLatin1String(ZoneNames::DECK) ? slot : fromId);
        Response::ResponseCode moved = Response::RespContextError;
        {
            const Server_AbstractPlayer::CrossOwnerMoves cross(caster);
            moved = mutators::moveCard(caster, ges, from, {&move}, stack, stack->getCards().size(), 0);
        }
        // CAST-OUTCOME: the cast can still be skipped here (an Aura with no legal target, a targeted spell with no
        // target): the card never reaches the stack. ImprintPlayed$ only takes effect when it did; ForgetRemembered$
        // cleared the list while the link was planned (later links planned against it), so a skipped cast puts the
        // cards it dropped back.
        const bool casted = moved == Response::RespOk && card && card->getZone() == stack;
        if (casted && origin == QLatin1String(ZoneNames::COMMAND) && card && card->isCommander()) {
            // A Play effect that casts a commander from the command zone is a real cast: raise its tax now.
            caster->noteCommanderCast(card, from, ges);
        }
        if (!casted && remembered && forgetRemembered) {
            for (Server_Card *dropped : forgottenSoFar) {
                // A card another Play of this link did cast is on the stack: it stays forgotten.
                if (dropped && dropped->getZone() && dropped->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
                    continue;
                }
                if (!remembered->cards.contains(dropped)) {
                    remembered->cards.append(dropped);
                }
            }
        }
        if (casted && card && card->getZone() == stack && !card->isOfferedAbility() && !card->isOfferedTrigger()) {
            // CAST-OPTION: a Play effect stores its own cast option (free or paid by hand); its ReplaceGraveyard$ Exile
            // mark below stays the separate stack-leave record.
            card->setCastOption(free ? QStringLiteral("play:free") : QStringLiteral("play:cast"), false, QString());
        }
        if (casted && remembered && imprintPlayed) {
            if (!remembered->imprinted.contains(card)) {
                remembered->imprinted.append(card);
            }
            if (imprintOn && imprintOn->getZone() &&
                imprintOn->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                effecthandlers::makeImprintEffect(imprintOn, {card})->execute(ges, undoSteps);
            }
        }
        if (suspendCast && card && card->getZone() == stack) {
            // KW-SUSPEND (CR 702.62e): a creature cast this way has haste while its caster controls it. Set after the
            // move (a zone change clears it); the Play undo moves the card back, which clears it again.
            card->setSuspendCastBy(caster->getPlayerId());
        }

        if (free && card && card->getZone() == stack) {
            // CS3: a free cast pays nothing, so the paid event fires now with zero mana spent (`Spell.ManaSpent EQ0`).
            // It is raised inside this resolve, so undoing the resolve withdraws the offer with the cast.
            card->setManaSpent(QList<int>(6, 0));
            card->setConvoked(0); // nothing to pay, so nothing convoked
            if (Server_Game *game = caster->getGame()) {
                game->noteSpellCostPaid(card, &ges);
            }
        }

        if (replaceGraveyard && card && card->getZone() == stack) {
            // PLAY-REPLACE-GRAVEYARD: set after the move (a zone change clears it); the resolve exiles the spell
            // instead of graveyarding it, and the Play undo's move back clears it again.
            card->setExileInsteadOfGrave(true);
        }

        ResolveUndoStep undoStep = effecthandlers::handlerStep(kFamily, caster->getPlayerId(), card->getId());
        undoStep.countered.rules = rulesBefore; // the only part of `countered` this step fills
        undoStep.data.insert(QStringLiteral("copy"), false);
        undoStep.data.insert(QStringLiteral("origin"), origin);
        undoStep.data.insert(QStringLiteral("fromId"), fromId);
        undoStep.data.insert(QStringLiteral("originPlayer"), holder->getPlayerId());
        undoStep.data.insert(QStringLiteral("zone"), QString::fromLatin1(ZoneNames::STACK));
        undoStep.data.insert(QStringLiteral("slot"), slot);
        undoStep.data.insert(QStringLiteral("name"), name);
        if (!exiledRecord.isEmpty()) {
            undoStep.data.insert(QStringLiteral("exiledRecord"), exiledRecord);
        }
        undoSteps.append(undoStep);
    }

private:
    Server_Player *caster;
    QPointer<Server_Card> card;
    QStringList allowedZones;
    bool suspendCast = false;
    bool replaceGraveyard = false;
    bool allowOpponentGraveyard = false;
    bool free = false;
    bool allowOpponentHand = false;
    bool allowOpponentLibrary = false;
    RememberedCards *remembered = nullptr; ///< this resolve's memory, for ForgetRemembered$ / ImprintPlayed$
    bool imprintPlayed = false;
    bool forgetRemembered = false;
    Server_Card *imprintOn = nullptr;    ///< the source permanent ImprintPlayed$ keeps the cast card on
    QList<Server_Card *> forgottenSoFar; ///< cards ForgetRemembered$ dropped while planning, put back on a skipped cast
};

class PlayHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Play")};
    }

    /// PLAY-TARGETED: `ValidTgts$` + `TgtZone$ Graveyard|Exile` arrows a card in that zone (any player's) instead
    /// of a permanent.
    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        const QString zone = link.param(QStringLiteral("TgtZone")).trimmed();
        if (zone == QLatin1String("Graveyard")) {
            return {QString::fromLatin1(ZoneNames::GRAVE)};
        }
        if (zone == QLatin1String("Exile")) {
            return {QString::fromLatin1(ZoneNames::EXILE)};
        }
        return targetZones();
    }

    /// TGT-COUNT-BOUNDS: plan() casts every entry of EffectPlanContext::targets it could source, so a link may
    /// arrow one card per player or per graveyard (`TargetMax$ OneEach`).
    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        // PLAY-REMEMBER: the link remembers what it casts, even when that is nothing (a later "if you didn't" link).
        if (ctx.remembered && link.param(QStringLiteral("RememberPlayed")).trimmed() == QLatin1String("True")) {
            ctx.remembered->produced = true;
        }
        // PLAY-TARGETED: the card is the link's target, read from the caster's arrow.
        const bool targetedPlay = link.has(QStringLiteral("ValidTgts")) && link.has(QStringLiteral("TgtZone"));
        if (targetedPlay) {
            const QString tgtZone = link.param(QStringLiteral("TgtZone")).trimmed();
            if (tgtZone != QLatin1String("Graveyard") && tgtZone != QLatin1String("Exile")) {
                return QStringLiteral("this Play targets a zone that stays resolved by hand");
            }
            if (!ctx.targeted || ctx.targets.isEmpty()) {
                return QStringLiteral("this Play needs a target card; resolve it by hand");
            }
        }
        // PLAY-SELF: `Defined$ Self` casts the source card itself (an exile ability or trigger), wherever it sits.
        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
        const bool playSelf = defined == QLatin1String("Self");
        // REMEMBERED-PLAY: a Valid$ without IsRemembered picks from the caster's own ValidZone$ (Baral's Expertise:
        // "cast a spell with mana value 4 or less from your hand"); it reads no remembering.
        // PLAY-IMPRINTED: `Valid$ ...IsImprinted` with no Defined$ picks from the cards imprinted on the source or by
        // an earlier link of this resolve, like `Defined$ Imprinted` does, then keeps the ones the selector accepts.
        const bool imprintedPool = !playSelf && !link.has(QStringLiteral("Defined")) &&
                                   link.has(QStringLiteral("Valid")) &&
                                   namesTerm(link.param(QStringLiteral("Valid")), QStringLiteral("IsImprinted"));
        const bool zonePool = !playSelf && !imprintedPool && link.has(QStringLiteral("Valid")) &&
                              link.has(QStringLiteral("ValidZone")) &&
                              (!namesTerm(link.param(QStringLiteral("Valid")), QStringLiteral("IsRemembered")) ||
                               (namesTerm(link.param(QStringLiteral("Valid")), QStringLiteral("ExiledWithSource")) &&
                                link.param(QStringLiteral("ValidZone")).trimmed() == QLatin1String(ZoneNames::EXILE)));
        // COPY-FROM-NAME: the card to copy is the one with the name chosen earlier (NameCard); it is not remembered.
        const bool copyFromChosenName =
            link.param(QStringLiteral("CopyFromChosenName")).trimmed() == QLatin1String("True");
        // PLAY-EXILE: `Defined$ ChosenCard` / `Imprinted` / `ExiledWith` name cards kept by an earlier link or resolve.
        const bool chosenCard = defined == QLatin1String("ChosenCard");
        // PLAY-REMEMBERED-EXILED-WITH: the remembered cards still exiled with the source (Spell Queller). With
        // nothing remembered the source's exiled-with records are read instead.
        const bool rememberedExiledWith = defined == QLatin1String("Remembered.ExiledWithSource");
        const bool stored = chosenCard || imprintedPool || defined == QLatin1String("Imprinted") ||
                            defined == QLatin1String("ExiledWith");
        // PLAY-LINKS: forms the shared Defined resolver reads from the context or the board, not from a remembering.
        const bool contextDefined = defined == QLatin1String("TopOfLibrary") ||
                                    defined == QLatin1String("TriggeredCard") ||
                                    defined == QLatin1String("Enchanted") || defined == QLatin1String("Equipped") ||
                                    defined == QLatin1String("Targeted");
        // PLAY-VALIDEXILE: a pool of the cards in exile a selector accepts (Spellweaver Helix).
        const bool validExileDefined = defined.startsWith(QLatin1String("ValidExile "));
        // PLAY-NAMED-RANDOM: `AnySupportedCard$ Names:A,B,C | RandomCopied$ True`: the server picks one name at random
        // and casts a free copy of it (the support check allows only this shape).
        if (link.param(QStringLiteral("AnySupportedCard")).trimmed().startsWith(QLatin1String("Names:"))) {
            return planNamedRandom(link, ctx, out);
        }
        // NOTED-PLAY: no remembering in this resolve, so `RememberedLKI` is the card noted on the source permanent.
        if (defined == QLatin1String("RememberedLKI") && (!ctx.remembered || !ctx.remembered->produced)) {
            return planNoted(link, ctx, out);
        }
        // PLAY-STORED-MEMORY: no link of this resolve remembered anything, but the source permanent kept what an
        // earlier resolve remembered (a card exiled as it entered): `Remembered` reads that stored set.
        const bool storedMemory =
            (defined == QLatin1String("Remembered") || defined.startsWith(QLatin1String("Remembered."))) &&
            !rememberedExiledWith && (!ctx.remembered || !ctx.remembered->produced) && ctx.sourcePermanent &&
            ctx.sourcePermanent->isRememberedKnown();
        if (!playSelf && !zonePool && !stored && !targetedPlay && !copyFromChosenName && !contextDefined &&
            !validExileDefined && !rememberedExiledWith && !storedMemory &&
            (!ctx.remembered || !ctx.remembered->produced)) {
            return QStringLiteral("this Play effect reads a remembered card from another resolve; resolve it by hand");
        }
        // REMEMBERED-FILTER: `Defined$ Remembered.<selector>` (`Remembered.!ChosenCard`) casts only the remembered
        // cards the selector matches, read by the same spec as the shared Defined resolver. Each card is judged
        // below, from the same facts as a Valid$.
        rules::ValidSelector rememberedSel;
        if (!rememberedExiledWith && defined.startsWith(QLatin1String("Remembered."))) {
            const rules::DefinedSpec spec = rules::DefinedSpec::parse(defined);
            if (spec.kind != rules::DefinedSpec::Remembered || !spec.isSupported()) {
                return QStringLiteral("this Play card filter (%1) is not automated; resolve it by hand").arg(defined);
            }
            rememberedSel = spec.selector;
        }
        const bool copyCard = link.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True");
        // PLAY-PAY: without WithoutManaCost$ True the caster pays the cost (mana or `PlayCost$`) by hand.
        const bool payCost = link.param(QStringLiteral("WithoutManaCost")).trimmed() != QLatin1String("True");
        // PLAY-CONTROLLER: `Controller$` names the player who casts it (and decides whether to): one player, found
        // from the chain's chosen player, the offered trigger, the remembered cards' owner/controller, or an earlier
        // target. The pool, copy and targeted forms are cast by that player too.
        Server_Player *player = ctx.caster;
        const QString controllerParam = link.param(QStringLiteral("Controller")).trimmed();
        if (!controllerParam.isEmpty() && controllerParam != QLatin1String("You")) {
            QList<Server_Player *> who;
            if (const QString reason =
                    definedresolver::resolvePlayers(rules::PlayerSpec::parse(controllerParam), ctx, who);
                !reason.isEmpty()) {
                return reason;
            }
            if (who.size() != 1 || !who.first()) {
                return QStringLiteral("can't tell who casts this Play; resolve it by hand");
            }
            player = who.first();
        }
        const bool otherController = player != ctx.caster;
        const bool hasValid = link.has(QStringLiteral("Valid"));
        const rules::ValidSelector validSel =
            hasValid ? rules::ValidSelector::parse(link.param(QStringLiteral("Valid")),
                                                   {.allowX = true, .allowY = true, .allowNamedVar = true})
                     : rules::ValidSelector{};
        if (hasValid && !validSel.isSupported()) {
            return QStringLiteral("this Play selector is not automated; resolve it by hand");
        }
        // PLAY-REPLACE-GRAVEYARD: "if the spell would go to a graveyard, exile it instead". ReplaceGraveyardValid$
        // narrows it to the cast cards the selector matches (judged below, per candidate, from its facts).
        const bool replaceGraveyard =
            link.param(QStringLiteral("ReplaceGraveyard")).trimmed() == QLatin1String("Exile");
        const bool hasReplaceGraveyardValid = link.has(QStringLiteral("ReplaceGraveyardValid"));
        rules::ValidSelector replaceGraveyardSel;
        if (hasReplaceGraveyardValid) {
            replaceGraveyardSel =
                rules::ValidSelector::parse(link.param(QStringLiteral("ReplaceGraveyardValid")).trimmed());
            if (!replaceGraveyardSel.isSupported()) {
                return QStringLiteral("this Play exile-instead selector is not automated; resolve it by hand");
            }
        }
        QStringList allowedSAs;
        if (link.has(QStringLiteral("ValidSA"))) {
            for (const QString &part :
                 link.param(QStringLiteral("ValidSA")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                allowedSAs.append(part.trimmed());
            }
        }
        QStringList allowedZones = link.has(QStringLiteral("ValidZone"))
                                       ? parseValidZones(link.param(QStringLiteral("ValidZone")))
                                       : QStringList{};
        if (copyFromChosenName) {
            return planChosenName(ctx, out, player, allowedSAs);
        }

        struct Candidate
        {
            Server_Card *card = nullptr;
            Server_Player *owner = nullptr;
            bool isLand = false;
            bool replaceGraveyard = false;
        };
        QList<Candidate> candidates;
        QList<Server_Card *> sources;
        bool exiledWithPool = false;
        // PLAY-SELF without a Defined$: nothing else names a card, so the source casts itself (Thunderblade Charge,
        // Syrix) unless an earlier link of this chain remembered something.
        const bool bareSelf = defined.isEmpty() && !link.has(QStringLiteral("Valid")) &&
                              !link.has(QStringLiteral("ValidZone")) && !link.has(QStringLiteral("ValidTgts")) &&
                              !link.has(QStringLiteral("TgtZone")) && !link.has(QStringLiteral("CopyCard")) &&
                              !copyFromChosenName && !(ctx.remembered && ctx.remembered->produced);
        if (playSelf || bareSelf) {
            // The source may sit in a graveyard, exile or the command zone (a trigger's card is not a permanent).
            Server_Card *self = ctx.sourcePermanent;
            if (!self && ctx.spell && ctx.spell->isOfferedTrigger()) {
                self = ctx.spell->getOfferedTriggerSource();
            }
            if (!self && playSelf && copyCard && !payCost && ctx.spell && ctx.spell->isOfferedTrigger() &&
                ctx.library && ctx.library->find(ctx.spell->getName())) {
                // KW-PARADIGM: the trigger belongs to the player and the name, not to a card (CR 702.192a), so it
                // offers a free copy of the named spell with no card to cast it from.
                if (ctx.tokensPlanned) {
                    if (*ctx.tokensPlanned >= effectsupport::MAX_TOKENS_PER_RESOLVE) {
                        return QStringLiteral("this action would create more than %1 copies, which exceeds the "
                                              "%1-token cap and must be resolved manually")
                            .arg(effectsupport::MAX_TOKENS_PER_RESOLVE);
                    }
                    ++*ctx.tokensPlanned;
                }
                out.effects.append(
                    std::make_shared<PlayCopyEffect>(player, ctx.spell->getName(), ctx.spell->getProviderId()));
                return {};
            }
            if (!self) {
                return QStringLiteral("the card to cast is no longer there; resolve it by hand");
            }
            sources.append(self);
            if (allowedZones.isEmpty()) {
                allowedZones = castableZones();
            }
        } else if (stored) {
            QList<EffectTarget> named;
            const bool thisResolve = chosenCard && ctx.remembered && ctx.remembered->chosenProduced;
            if (thisResolve) {
                sources = ctx.remembered->chosen;
            } else if (defined == QLatin1String("ExiledWith")) {
                const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx,
                                                                     QString::fromLatin1(ZoneNames::EXILE), named);
                if (!reason.isEmpty()) {
                    return reason;
                }
                for (const EffectTarget &each : named) {
                    sources.append(each.card);
                }
            } else if (chosenCard) {
                if (!ctx.sourcePermanent) {
                    return QStringLiteral("the permanent that kept the card to cast has left; resolve it by hand");
                }
                sources = ctx.sourcePermanent->getChosenCards();
            } else if (const auto imprinted = definedresolver::imprintedSet(ctx)) {
                sources = *imprinted;
            } else {
                return QStringLiteral("the permanent that kept the card to cast has left; resolve it by hand");
            }
            // A battlefield card is never cast. A card kept from an earlier resolve counts only while it is in exile;
            // one named in this resolve may still be where an earlier link is about to exile it from.
            if (allowedZones.isEmpty()) {
                allowedZones = {QString::fromLatin1(ZoneNames::EXILE)};
                if (thisResolve || (ctx.remembered && !ctx.remembered->imprinted.isEmpty())) {
                    allowedZones << QString::fromLatin1(ZoneNames::DECK) << QString::fromLatin1(ZoneNames::GRAVE)
                                 << QString::fromLatin1(ZoneNames::HAND);
                }
            }
        } else if (rememberedExiledWith) {
            QList<EffectTarget> named;
            if (const QString reason =
                    definedresolver::resolveCards(rules::DefinedSpec::parse(QStringLiteral("ExiledWith")), ctx,
                                                  QString::fromLatin1(ZoneNames::EXILE), named);
                !reason.isEmpty()) {
                return reason;
            }
            QList<Server_Card *> exiledWith;
            for (const EffectTarget &each : named) {
                if (each.card && !exiledWith.contains(each.card)) {
                    exiledWith.append(each.card);
                }
            }
            // With nothing remembered this resolve, the source's exiled-with records stand in: the memory an
            // earlier resolve stored on the permanent is the same set.
            for (Server_Card *card : exiledWith) {
                if (ctx.remembered && ctx.remembered->produced && !ctx.remembered->cards.contains(card)) {
                    continue;
                }
                if (card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::EXILE)) {
                    sources.append(card);
                }
            }
            if (allowedZones.isEmpty()) {
                allowedZones = {QString::fromLatin1(ZoneNames::EXILE)};
            }
        } else if (contextDefined) {
            // PLAY-LINKS: the shared Defined resolver reads the trigger's card, the source's attachments, an earlier
            // target or the top of the caster's library. The cards it names are cast from wherever they are.
            QList<EffectTarget> named;
            const QString reason =
                defined == QLatin1String("TopOfLibrary")
                    ? definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx,
                                                    QString::fromLatin1(ZoneNames::DECK), named)
                    : definedresolver::resolveCardsAnywhere(rules::DefinedSpec::parse(defined), ctx, named);
            if (!reason.isEmpty()) {
                return reason;
            }
            for (const EffectTarget &each : named) {
                if (each.card) {
                    sources.append(each.card);
                }
            }
            if (allowedZones.isEmpty()) {
                allowedZones = castableZones();
            }
        } else if (validExileDefined) {
            // PLAY-VALIDEXILE: the cards in exile the selector accepts. The shared Defined resolver judges them
            // with the same facts (imprint, triggered card) as any other exile scan.
            QList<EffectTarget> named;
            const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx,
                                                                 QString::fromLatin1(ZoneNames::EXILE), named);
            if (!reason.isEmpty()) {
                return reason;
            }
            for (const EffectTarget &each : named) {
                if (each.card) {
                    sources.append(each.card);
                }
            }
            if (allowedZones.isEmpty()) {
                allowedZones = {QString::fromLatin1(ZoneNames::EXILE)};
            }
        } else if (targetedPlay) {
            allowedZones = targetZonesFor(link);
            for (const EffectTarget &each : ctx.targets) {
                if (each.card && each.card->getZone() && allowedZones.contains(each.card->getZone()->getName())) {
                    sources.append(each.card);
                }
            }
        } else if (zonePool && link.param(QStringLiteral("Valid")).contains(QLatin1String("ExiledWithSource")) &&
                   !namesTerm(link.param(QStringLiteral("Valid")), QStringLiteral("ExiledWithSource"))) {
            return QStringLiteral("this Play pool is not automated; resolve it by hand");
        } else if (zonePool && namesTerm(link.param(QStringLiteral("Valid")), QStringLiteral("ExiledWithSource"))) {
            // PLAY-EXILED-WITH: the cards the source's exiled-with records name, while they are still in exile.
            if (allowedZones != QStringList{QString::fromLatin1(ZoneNames::EXILE)}) {
                return QStringLiteral("this Play pool is not automated; resolve it by hand");
            }
            QList<EffectTarget> named;
            if (const QString reason =
                    definedresolver::resolveCards(rules::DefinedSpec::parse(QStringLiteral("ExiledWith")), ctx,
                                                  QString::fromLatin1(ZoneNames::EXILE), named);
                !reason.isEmpty()) {
                return reason;
            }
            for (const EffectTarget &each : named) {
                if (each.card && each.card->getZone() &&
                    each.card->getZone()->getName() == QLatin1String(ZoneNames::EXILE)) {
                    sources.append(each.card);
                }
            }
            exiledWithPool = true;
        } else if (zonePool) {
            if (allowedZones.isEmpty()) {
                return QStringLiteral("this Play pool names no zone; resolve it by hand");
            }
            // Every player's named zones: the selector says whose cards it wants (`Card.YouOwn`,
            // `Card.ControlledBy TriggeredTarget`, `Card.TargetedPlayerCtrl`) and the facts below answer it from the
            // plan context. A face-down card in another player's zone is not shown.
            // PLAY-POOL-OWNER: a selector that names nobody is the caster's own pool ("cast a spell with suspend
            // from your hand"), so only the caster's zones are searched. Exile is public and its cards may be cast
            // by anyone, so it stays shared.
            const bool poolNamesPlayer = namesPoolPlayer(link.param(QStringLiteral("Valid"))) ||
                                         namesPoolPlayer(link.param(QStringLiteral("ValidSA")));
            for (Server_Player *holder : ctx.players) {
                for (const QString &zoneName : allowedZones) {
                    if (!poolNamesPlayer && holder != player && zoneName != QString::fromLatin1(ZoneNames::EXILE)) {
                        continue;
                    }
                    Server_CardZone *zone = holder ? holder->getZones().value(zoneName) : nullptr;
                    if (!zone) {
                        continue;
                    }
                    for (Server_Card *card : zone->getCards()) {
                        if (card && !card->getFaceDown()) {
                            sources.append(card);
                        }
                    }
                }
            }
        } else if (storedMemory) {
            sources = ctx.sourcePermanent->getRememberedCards();
            allowedZones = castableZones();
        } else {
            sources = ctx.remembered->cards;
            allowedZones = castableZones();
        }
        // E3: `sharesCardTypeWith Targeted` in a pool reads the card an earlier link targeted.
        const Server_Card *refTargeted = ctx.targetCard ? ctx.targetCard : ctx.parentTargetCard;
        const serverrules::RefCardsScope refCards(refTargeted, refTargeted != nullptr, ctx.triggeredCard,
                                                  ctx.triggeredCard != nullptr);
        // `sharesNameWith ThisTurnCast` (Twinning Glass): the names of the spells cast this turn, from the turn
        // history. A cast whose name cannot be read leaves the reference unknown rather than skipping it.
        rules::CardFacts::NameRef thisTurnCastNames;
        if (ctx.game && ctx.game->getTurnHistory() && !ctx.game->getTurnHistory()->castsTruncated) {
            thisTurnCastNames.known = true;
            for (const rules::TurnCast &cast : ctx.game->getTurnHistory()->casts) {
                if (!cast.spell.card.nameKnown) {
                    thisTurnCastNames.known = false;
                    continue;
                }
                thisTurnCastNames.names.append(cast.spell.card.name);
            }
        }
        // The player-relative selector terms (`ControlledBy TriggeredTarget`, `TargetedPlayerCtrl`, ...) read whose
        // zone the card is in, answered from what this plan already knows.
        const auto fillPlayerFacts = [&](rules::CardFacts &facts, Server_Player *holder) {
            const int holderId = holder ? holder->getPlayerId() : -1;
            if (ctx.targetPlayer) {
                facts.targetPlayerKnown = true;
                facts.controlledByTarget = holder == ctx.targetPlayer;
                facts.ownedByTargetKnown = true;
                facts.ownedByTarget = holder == ctx.targetPlayer;
                facts.ownedBy.targeted = ctx.targetPlayer->getPlayerId();
            }
            // E1 (#1694): `ControlledBy TargetedController` with one targeted player counts that player's cards, as in
            // boardFor; only Defined$ TargetedController is limited to a targeted card's controller (#2449).
            const Server_Player *controlledByTargeted = ctx.targetedController;
            if (!controlledByTargeted && ctx.targetPlayer && !ctx.targetCard && ctx.targets.size() == 1) {
                controlledByTargeted = ctx.targetPlayer;
            }
            if (controlledByTargeted) {
                facts.targetedControllerKnown = true;
                facts.controlledByTargetedController = holder == controlledByTargeted;
            }
            if (ctx.chosenPlayer) {
                facts.chosenPlayerKnown = true;
                facts.controlledByChosenPlayer = holder == ctx.chosenPlayer;
                facts.ownedBy.chosen = ctx.chosenPlayer->getPlayerId();
            }
            if (ctx.parentTargetController) {
                facts.ownedBy.parentTarget = ctx.parentTargetController->getPlayerId();
            }
            if (ctx.spell && ctx.spell->isOfferedTrigger()) {
                const auto &event = ctx.spell->getOfferedEvent();
                if (event.player >= 0) {
                    facts.triggeredPlayerKnown = true;
                    facts.controlledByTriggeredPlayer = holderId == event.player;
                    facts.ownedBy.triggered = event.player;
                }
                if (event.damagedPlayer >= 0) {
                    facts.triggeredTargetKnown = true;
                    facts.controlledByTriggeredTarget = holderId == event.damagedPlayer;
                    facts.ownedBy.triggeredTarget = event.damagedPlayer;
                }
                if (event.defendingPlayer >= 0) {
                    facts.triggeredDefenderKnown = true;
                    facts.controlledByTriggeredDefender = holderId == event.defendingPlayer;
                    facts.ownedBy.triggeredDefender = event.defendingPlayer;
                }
                // `OwnedBy Spawner>TriggeredTarget` and the other spawner / attacker forms of a reflexive trigger.
                effectsupport::applyTriggeredTargetFacts(facts, ctx.spell, holderId);
            }
        };
        for (Server_Card *card : sources) {
            if (!card) {
                continue;
            }
            if (card->getFaceDown()) {
                return QStringLiteral("a face-down card can't be cast automatically; resolve it by hand");
            }
            Server_CardZone *zone = card->getZone();
            if ((stored || storedMemory) && (!zone || !allowedZones.contains(zone->getName()))) {
                continue;
            }
            auto *zoneOwner = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            Server_Player *owner = zoneOwner;
            if (zone && zone->getName() == QLatin1String(ZoneNames::TABLE) && zoneOwner) {
                if (const QString reason = findOwner(ctx.game, card, zoneOwner, owner); !reason.isEmpty()) {
                    return reason;
                }
            }
            const bool mine = owner == player;
            rules::CardFacts facts =
                serverrules::factsOf(*ctx.library, card, mine, card == ctx.sourcePermanent, false, ctx.sourcePermanent);
            facts.ownerKnown = owner != nullptr;
            facts.ownerId = owner ? owner->getPlayerId() : -1;
            facts.youOwn = mine;
            facts.rememberedKnown = true;
            facts.isRemembered = targetedPlay ? true : (ctx.remembered && ctx.remembered->cards.contains(card));
            if (!facts.isRemembered && storedMemory) {
                facts.isRemembered = ctx.sourcePermanent->getRememberedCards().contains(card);
            }
            if (!facts.isRemembered && exiledWithPool && ctx.sourcePermanent) {
                // A pool over the source's exiled-with records: when this resolve wrote no memory, the source's
                // stored set is what `IsRemembered` reads.
                facts.isRemembered = ctx.sourcePermanent->getRememberedCards().contains(card);
            }
            if (validSel.usesX()) {
                int x = 0;
                if (!effectsupport::evalAmount(validSel.xVar, ctx, &x)) {
                    return QStringLiteral("can't work out %1 for this Play effect; resolve it by hand")
                        .arg(validSel.xVar);
                }
                facts.xValue = x;
            }
            fillPlayerFacts(facts, owner);
            facts.thisTurnCastNames = thisTurnCastNames;
            // A ChooseCard link of this resolve keeps its picks on the plan until the resolve runs, so `ChosenCard`
            // is read from there, not from the source.
            if (ctx.remembered && ctx.remembered->chosenProduced) {
                facts.chosenCardKnown = true;
                facts.isChosenCard = ctx.remembered->chosen.contains(card);
            }
            if (imprintedPool) {
                facts.imprintedKnown = true;
                facts.isImprinted = true; // every source is one the source (or an earlier link) imprinted
                if (namesTerm(link.param(QStringLiteral("Valid")), QStringLiteral("ExiledWithSource"))) {
                    // PLAY-IMPRINTED: an imprinted card is one exiled with the source, so the term holds for them.
                    facts.exiledWithSourceKnown = true;
                    facts.exiledWithSource = true;
                }
            }
            // `Permanent` must not match an instant or sorcery sitting in exile, hand or a graveyard.
            facts.offBattlefield = zone && zone->getName() != QLatin1String(ZoneNames::TABLE) &&
                                   zone->getName() != QLatin1String(ZoneNames::STACK);
            if (exiledWithPool) {
                facts.exiledWithSourceKnown = true;
                facts.exiledWithSource = true;
            }
            if (!rememberedSel.source.isEmpty()) {
                const rules::Match m = rememberedSel.matches(facts);
                if (m == rules::Match::No) {
                    continue;
                }
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 can be cast; resolve it by hand").arg(nameOf(card));
                }
            }
            if (hasValid) {
                const rules::Match m = validSel.matches(facts);
                if (m == rules::Match::No) {
                    continue;
                }
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 can be cast; resolve it by hand").arg(nameOf(card));
                }
            }
            bool saUnknown = false;
            if (!matchesValidSA(allowedSAs, facts, ctx, saUnknown)) {
                if (saUnknown) {
                    return QStringLiteral("can't tell whether %1 can be cast; resolve it by hand").arg(nameOf(card));
                }
                continue;
            }
            const bool isLand = facts.typesKnown && facts.types.contains(QStringLiteral("Land"));
            if (zonePool && isLand) {
                continue; // a pool offers only what can be cast
            }
            bool replaceThis = replaceGraveyard;
            if (replaceGraveyard && hasReplaceGraveyardValid) {
                const rules::Match m = replaceGraveyardSel.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is exiled instead of graveyarded; resolve it by hand")
                        .arg(nameOf(card));
                }
                replaceThis = m == rules::Match::Yes;
            }
            candidates.append({card, owner, isLand, replaceThis});
        }

        if (candidates.isEmpty()) {
            return {};
        }

        const QString amountParam = link.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
        const bool castAll = amountParam == QLatin1String("All");
        // PLAY-REPEATS: the same card may be cast again (each cast is a copy; the support check requires CopyCard$).
        const bool repeats = link.param(QStringLiteral("AllowRepeats")).trimmed() == QLatin1String("True");
        int amount = int(candidates.size());
        bool computedAmount = false;
        if (!castAll) {
            // `Amount$ X`: the count an SVar works out (a roll's result, ...).
            const auto read = effectsupport::readAmount(link, QStringLiteral("Amount"), ctx, QStringLiteral("1"));
            const bool ok = read.has_value();
            if (ok) {
                amount = read->value;
                computedAmount = read->computed;
            }
            if (!ok || amount < 0 || (amount == 0 && !repeats && !computedAmount)) {
                return QStringLiteral("this Play amount (%1) is not automated; resolve it by hand").arg(amountParam);
            }
            if (amount == 0) {
                return {};
            }
        }

        // PLAY-ANY: "you may cast any number of them" picks which ones (a lone card is the Optional$ confirm's yes/no).
        const bool optional = link.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True");
        // "You may cast up to X of them": an optional Play of several cards takes any number up to the amount.
        const bool anyNumber = optional && candidates.size() > 1 && (castAll || amount > 1);
        // WITH-TOTAL-CMC: the cast cards' mana values may add up to this at most, so the player always picks which.
        bool hasCmcLimit = false;
        int cmcLimit = 0;
        if (!effectsupport::totalCmcLimit(link, ctx, &hasCmcLimit, &cmcLimit)) {
            return QStringLiteral("this Play's WithTotalCMC$ can't be worked out; resolve it by hand");
        }
        QList<Candidate> chosen;
        bool pickedWithMinZero = false;
        if (!anyNumber && !hasCmcLimit && (castAll || candidates.size() <= amount)) {
            chosen = candidates;
        } else {
            PromptSpec spec;
            spec.kind = PromptSpec::PickCards;
            spec.responderId = otherController ? player->getPlayerId() : -1;
            const int shownMax = qMin(amount, int(candidates.size()));
            const QString free = payCost ? QString() : QStringLiteral(" without paying");
            spec.text = anyNumber && !castAll
                            ? QStringLiteral("Choose up to %1 cards to cast%2").arg(shownMax).arg(free)
                        : anyNumber   ? QStringLiteral("Choose any number of cards to cast%1").arg(free)
                        : amount == 1 ? QStringLiteral("Choose a card to cast%1").arg(free)
                        : optional    ? QStringLiteral("Choose up to %1 cards to cast%2").arg(shownMax).arg(free)
                                      : QStringLiteral("Choose %1 cards to cast%2").arg(amount).arg(free);
            // CR 608.2d style "up to": an optional Play takes any number of the cards, not exactly the amount.
            spec.min = anyNumber || optional || hasCmcLimit ? 0 : amount;
            spec.max =
                hasCmcLimit ? qMin(amount, int(candidates.size())) : (castAll ? int(candidates.size()) : shownMax);
            pickedWithMinZero = spec.min == 0;
            for (int i = 0; i < candidates.size(); ++i) {
                Server_Card *c = candidates[i].card;
                Server_CardZone *z = c->getZone();
                const int pid = z && z->getPlayer() ? z->getPlayer()->getPlayerId() : -1;
                const QString zname = z ? z->getName() : QString();
                // A library is addressed by position: a card id there would preview some other card.
                const int ref = zname == QLatin1String(ZoneNames::DECK) ? int(z->getCards().indexOf(c)) : c->getId();
                spec.options.append({effectsupport::cardOptionKey(c), c->getName(), pid, zname, ref});
            }
            if (hasCmcLimit) {
                spec.text += QStringLiteral(" (total mana value %1 or less)").arg(cmcLimit);
                QList<Server_Card *> cards;
                for (const Candidate &cand : std::as_const(candidates)) {
                    cards.append(cand.card);
                }
                if (!effectsupport::budgetPromptByManaValue(spec, cmcLimit, ctx, cards)) {
                    return QStringLiteral("a card's mana value can't be read, so the WithTotalCMC$ limit can't be "
                                          "checked; resolve it by hand");
                }
            }
            QStringList keys;
            if (!ctx.ask || !ctx.ask(spec, keys)) {
                return {}; // resolver checks halted / prompt cursor
            }
            for (const Candidate &cand : candidates) {
                if (keys.contains(effectsupport::cardOptionKey(cand.card))) {
                    chosen.append(cand);
                }
            }
        }

        // KW-SUSPEND / FORGET-PLAYED: an Optional$ Play behind a condition or with ForgetPlayed$ is asked here, once
        // there is a card to cast (the generic Optional$ confirm skips it). "No" casts and forgets nothing.
        if (link.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True") &&
            (link.has(QStringLiteral("ConditionCheckSVar")) ||
             link.has(QStringLiteral("OrOtherConditionSVarCompare")) || link.has(QStringLiteral("ForgetPlayed")) ||
             link.has(QStringLiteral("RememberPlayed")) ||
             link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("TopOfLibrary") || otherController ||
             // `Controller$` names who may cast it (a RepeatEach pass's player can be the caster): the resolver left
             // the "may" to this handler for any Controller$ but You, so it is asked here for the caster's own too.
             (!controllerParam.isEmpty() && controllerParam != QLatin1String("You")) ||
             (computedAmount && !pickedWithMinZero)) &&
            !anyNumber && !chosen.isEmpty()) {
            QStringList names;
            bool hidesAmounts = false;
            for (const Candidate &cand : chosen) {
                names.append(cand.card->getName());
                // #3761: a card only this player has seen (the top of their library) is named to nobody else.
                hidesAmounts = hidesAmounts || !effectsupport::isPublicCard(cand.card);
            }
            PromptSpec spec =
                confirmPrompt(otherController ? player->getPlayerId() : -1,
                              QStringLiteral("Cast %1%2?")
                                  .arg(names.join(QStringLiteral(", ")),
                                       payCost ? QString() : QStringLiteral(" without paying its mana cost")));
            spec.hidesAmounts = hidesAmounts;
            QStringList keys;
            if (!ctx.ask || !ctx.ask(spec, keys)) {
                return {}; // resolver checks halted / prompt cursor
            }
            if (keys.value(0) != QLatin1String("yes")) {
                return {};
            }
        }
        // PLAY-REPEATS: the same card can be cast again, so repeat the picks until the amount is reached (Chandra,
        // Pyromaster copies the one chosen card three times). Each repeat is another copy, made by the loop below.
        if (repeats && copyCard && !castAll && amount > chosen.size() && !chosen.isEmpty()) {
            const QList<Candidate> picked = chosen;
            for (int i = 0; int(chosen.size()) < amount; ++i) {
                chosen.append(picked.at(i % picked.size()));
            }
        }
        const bool suspendCast = link.param(QStringLiteral("SuspendCast")).trimmed() == QLatin1String("True");

        if (copyCard && ctx.tokensPlanned) {
            if (*ctx.tokensPlanned + chosen.size() > effectsupport::MAX_TOKENS_PER_RESOLVE) {
                return QStringLiteral(
                           "this action would create more than %1 copies, which exceeds the %1-token cap and must be "
                           "resolved manually")
                    .arg(effectsupport::MAX_TOKENS_PER_RESOLVE);
            }
            *ctx.tokensPlanned += int(chosen.size());
        }

        // A pool that names another player's hand may cast from it (Mindclaw Shaman: "you may cast an instant or
        // sorcery spell from that player's hand"): the Play link itself is the permission.
        const bool poolNamesAnother =
            zonePool && (namesTerm(link.param(QStringLiteral("Valid")), QStringLiteral("TargetedPlayerCtrl")) ||
                         namesTerm(link.param(QStringLiteral("Valid")), QStringLiteral("TargetedPlayerOwn")) ||
                         link.param(QStringLiteral("Valid")).contains(QLatin1String("ControlledBy ")) ||
                         link.param(QStringLiteral("Valid")).contains(QLatin1String("OwnedBy ")));
        const bool imprintPlayed = link.param(QStringLiteral("ImprintPlayed")).trimmed() == QLatin1String("True");
        const bool forgetRemembered = link.param(QStringLiteral("ForgetRemembered")).trimmed() == QLatin1String("True");
        // FORGET-REMEMBERED: the whole remembered list leaves before the later links are planned, as Forge clears it
        // after the cast (not only the cast card). execute() puts it back when the cast turns out to be skipped.
        QList<Server_Card *> forgottenSoFar;
        if (ctx.remembered && forgetRemembered) {
            forgottenSoFar = ctx.remembered->cards;
            ctx.remembered->cards.clear();
        }
        for (const Candidate &cand : chosen) {
            if (cand.isLand) {
                return QStringLiteral("playing a land (%1) through Play is resolved by hand").arg(nameOf(cand.card));
            }
            // CAST-OTHERS: another player's card is cast out of their exile (or their graveyard when targeted by Play,
            // their hand when the Play pools it, or their library when an earlier link remembered it there in
            // place: Knowledge Exploitation); one still in their library on its way elsewhere through an earlier
            // link is no longer there when execute() runs, and skips it there.
            const QString at = cand.card->getZone() ? cand.card->getZone()->getName() : QString();
            const bool allowOpponentHand = poolNamesAnother && at == QLatin1String(ZoneNames::HAND);
            const bool allowOpponentLibrary =
                at == QLatin1String(ZoneNames::DECK) && ctx.remembered &&
                (ctx.remembered->cards.contains(cand.card) || forgottenSoFar.contains(cand.card));
            const bool crossOwnerOk = at == QLatin1String(ZoneNames::EXILE) || at == QLatin1String(ZoneNames::DECK) ||
                                      (targetedPlay && at == QLatin1String(ZoneNames::GRAVE)) || allowOpponentHand;
            if (!copyCard && cand.owner != player && !crossOwnerOk) {
                return QStringLiteral("casting another player's card (%1) from there is resolved by hand")
                    .arg(nameOf(cand.card));
            }
            if (copyCard) {
                out.effects.append(std::make_shared<PlayCopyEffect>(player, cand.card, allowedZones));
            } else {
                // PLAY-IMPRINTED / FORGET-REMEMBERED: both follow the cast, which execute() decides: a card whose cast
                // is skipped leaves the memory alone (and is not imprinted).
                out.effects.append(std::make_shared<PlayCardEffect>(
                    player, cand.card, allowedZones, suspendCast, cand.replaceGraveyard, targetedPlay, !payCost,
                    allowOpponentHand, allowOpponentLibrary, ctx.remembered, imprintPlayed, forgetRemembered,
                    ctx.sourcePermanent, forgottenSoFar));
            }
            // PLAY-REMEMBER: a cast card (never a copy: the token does not exist yet) stays remembered.
            if (ctx.remembered && !copyCard &&
                link.param(QStringLiteral("RememberPlayed")).trimmed() == QLatin1String("True") &&
                !ctx.remembered->cards.contains(cand.card)) {
                ctx.remembered->cards.append(cand.card);
            }
            // FORGET-PLAYED: later links are planned after this one, so they no longer read the cast card as
            // remembered. A declined or uncastable card is never chosen and stays.
            if (ctx.remembered && link.param(QStringLiteral("ForgetPlayed")).trimmed() == QLatin1String("True")) {
                ctx.remembered->cards.removeAll(cand.card);
            }
        }
        // PLAY-REMEMBER: a cast copy exists only once the plan runs. All the copies this link makes join one token
        // group, which the resolver turns into remembered cards when it resumes before the first link that reads
        // them (TOKEN-MEMORY).
        if (ctx.remembered && copyCard &&
            link.param(QStringLiteral("RememberPlayed")).trimmed() == QLatin1String("True")) {
            if (!ctx.nextTokenGroup) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       QStringLiteral("the copy's new card has nowhere to be remembered"),
                                       QStringLiteral("resolve"));
                return QStringLiteral("this copy's new card can't be remembered here; copy by hand");
            }
            const int group = (*ctx.nextTokenGroup)++;
            for (const std::shared_ptr<PlannedEffect> &effect : out.effects) {
                if (auto *copyEffect = dynamic_cast<PlayCopyEffect *>(effect.get())) {
                    copyEffect->tokenGroup = group;
                }
            }
            ctx.remembered->pendingTokenGroups.append(group);
        }
        return {};
    }

    static QString planNamedRandom(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        QStringList names;
        for (const QString &part : link.param(QStringLiteral("AnySupportedCard"))
                                       .trimmed()
                                       .mid(6)
                                       .split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            names.append(part.trimmed());
        }
        if (names.isEmpty() || !ctx.caster || !ctx.library ||
            link.param(QStringLiteral("RandomCopied")).trimmed() != QLatin1String("True") ||
            link.param(QStringLiteral("CopyCard")).trimmed() != QLatin1String("True") ||
            link.param(QStringLiteral("WithoutManaCost")).trimmed() != QLatin1String("True")) {
            return QStringLiteral("this random cast isn't automated; resolve it by hand");
        }
        const QString name = names.at(randompick::index(int(names.size())));
        if (!ctx.library->find(name)) {
            return QStringLiteral("can't tell whether %1 can be cast; resolve it by hand").arg(name);
        }
        if (ctx.tokensPlanned) {
            if (*ctx.tokensPlanned >= effectsupport::MAX_TOKENS_PER_RESOLVE) {
                return QStringLiteral("this action would create more than %1 copies, which exceeds the %1-token cap "
                                      "and must be resolved manually")
                    .arg(effectsupport::MAX_TOKENS_PER_RESOLVE);
            }
            ++*ctx.tokensPlanned;
        }
        out.effects.append(std::make_shared<PlayCopyEffect>(ctx.caster, name, QString()));
        return {};
    }

    static QString planNoted(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        const QStringList noted = ctx.sourcePermanent ? ctx.sourcePermanent->getNotedCards() : QStringList();
        const QString validSA = link.param(QStringLiteral("ValidSA"), QStringLiteral("Spell")).trimmed();
        if (noted.size() != 2 || !ctx.caster || !ctx.library ||
            link.param(QStringLiteral("CopyCard")).trimmed() != QLatin1String("True") ||
            validSA != QLatin1String("Spell")) {
            return QStringLiteral("the server doesn't know the one noted card; resolve it by hand");
        }
        const auto found = ctx.library->find(noted.first());
        if (!found || found.script->faces[found.face].types.contains(QStringLiteral("Land"))) {
            return QStringLiteral("can't tell whether %1 can be cast; resolve it by hand").arg(noted.first());
        }
        if (ctx.tokensPlanned) {
            if (*ctx.tokensPlanned >= effectsupport::MAX_TOKENS_PER_RESOLVE) {
                return QStringLiteral(
                           "this action would create more than %1 copies, which exceeds the %1-token cap and must be "
                           "resolved manually")
                    .arg(effectsupport::MAX_TOKENS_PER_RESOLVE);
            }
            ++*ctx.tokensPlanned;
        }
        out.effects.append(std::make_shared<PlayCopyEffect>(ctx.caster, noted.first(), noted.last()));
        return {};
    }

    /// COPY-FROM-NAME: makes a copy of the card with the name chosen earlier in this resolve (or stored on the
    /// source permanent) on @p caster's stack. The caster pays for it by hand unless the script makes it free.
    static QString
    planChosenName(const EffectPlanContext &ctx, EffectPlan &out, Server_Player *caster, const QStringList &allowedSAs)
    {
        QString name;
        if (ctx.remembered && ctx.remembered->plannedChosenName) {
            name = *ctx.remembered->plannedChosenName;
            if (name.isEmpty()) {
                return {}; // every name is already chosen: there is nothing to copy (#2806)
            }
        } else if (ctx.sourcePermanent) {
            name = ctx.sourcePermanent->getChosenName();
        }
        if (name.isEmpty() || !ctx.library) {
            return QStringLiteral("no card name was chosen; resolve it by hand");
        }
        const rules::CardScriptLibrary::Lookup found = ctx.library->find(name);
        if (!found) {
            return {}; // no card by that name in this pool: nothing to copy
        }
        const int faceIndex = found.face >= 0 && found.face < found.script->faces.size() ? found.face : 0;
        rules::CardFacts facts;
        facts.typesKnown = true;
        facts.types = rules::parseTypeLine(found.script->faces[faceIndex].types);
        facts.ownerKnown = true;
        facts.youOwn = true;
        facts.onStackZone = true;
        facts.offBattlefield = true;
        facts.sourceChosenKnown = true;
        facts.sourceChosenName = name;
        bool unknown = false;
        if (!matchesValidSA(allowedSAs, facts, ctx, unknown)) {
            if (unknown) {
                return QStringLiteral("can't tell whether %1 can be cast; resolve it by hand").arg(name);
            }
            return {};
        }
        if (ctx.tokensPlanned) {
            if (*ctx.tokensPlanned >= effectsupport::MAX_TOKENS_PER_RESOLVE) {
                return QStringLiteral("this action would create more than %1 copies, which exceeds the %1-token cap "
                                      "and must be resolved manually")
                    .arg(effectsupport::MAX_TOKENS_PER_RESOLVE);
            }
            ++*ctx.tokensPlanned;
        }
        out.effects.append(std::make_shared<PlayCopyEffect>(caster, name, QString()));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *stack = p ? p->getZones().value(ZoneNames::STACK) : nullptr;
        if (!p || !stack) {
            return QStringLiteral("a player's zones are unavailable");
        }
        const QString name = step.data.value(QStringLiteral("name")).toString();
        if (!stack->getCard(step.cardId)) {
            return QStringLiteral("%1 is no longer on %2's stack").arg(name, p->getPlayerName());
        }
        if (!step.data.value(QStringLiteral("copy")).toBool()) {
            const QString origin = step.data.value(QStringLiteral("origin")).toString();
            Server_Player *holder =
                findLivePlayer(game, step.data.value(QStringLiteral("originPlayer"), step.playerId).toInt());
            if (!holder || !holder->getZones().value(origin)) {
                return QStringLiteral("a player's zones are unavailable");
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *stack = p ? p->getZones().value(ZoneNames::STACK) : nullptr;
        Server_Card *card = stack ? stack->getCard(step.cardId) : nullptr;
        if (!p || !stack || !card) {
            return;
        }
        if (step.data.value(QStringLiteral("copy")).toBool()) {
            // Token copy: moving to graveyard destroys it cleanly.
            moveCards(ges, p, stack, {card}, p->getZones().value(ZoneNames::GRAVE), 0);
            return;
        }
        const QString origin = step.data.value(QStringLiteral("origin")).toString();
        Server_Player *holder =
            findLivePlayer(game, step.data.value(QStringLiteral("originPlayer"), step.playerId).toInt());
        Server_CardZone *origZone = holder ? holder->getZones().value(origin) : nullptr;
        if (!origZone) {
            return;
        }
        const int slot = qMin(step.data.value(QStringLiteral("slot")).toInt(), int(origZone->getCards().size()));
        const Server_AbstractPlayer::CrossOwnerMoves cross(p);
        moveCards(ges, p, stack, {card}, origZone, slot);
        if (origZone->getCards().contains(card)) {
            if (step.data.contains(QStringLiteral("fromId"))) {
                effectsupport::restoreMovedCardId(game, card, origZone,
                                                  step.data.value(QStringLiteral("fromId")).toInt());
            }
            card->restoreRules(step.countered.rules);
        }
        const QVariantMap record = step.data.value(QStringLiteral("exiledRecord")).toMap();
        if (!record.isEmpty() && origin == QLatin1String(ZoneNames::EXILE) && origZone->getCards().contains(card)) {
            // Put back the exiled-with record the cast made pruneEffectStatics drop (unless it survived).
            for (const EffectStatic &entry : game->getEffectStatics()) {
                if (entry.exiledWith && !entry.remembered.isEmpty() &&
                    serverrules::isRememberedCard(entry.remembered.first(), card)) {
                    return;
                }
            }
            EffectStatic entry;
            entry.controllerId = record.value(QStringLiteral("controllerId")).toInt();
            entry.sourcePlayerId = record.value(QStringLiteral("sourcePlayerId")).toInt();
            entry.sourceCardId = record.value(QStringLiteral("sourceCardId")).toInt();
            // The serial is kept even when the source is gone: addEffectStatic could not read it off a missing card.
            entry.sourceSerial = quintptr(record.value(QStringLiteral("sourceCard")).toULongLong());
            entry.sourceCard = serverrules::findCardBySerial(game, entry.sourceSerial);
            entry.exiledWith = true;
            entry.sourceZoneChanges = record.value(QStringLiteral("sourceZoneChanges"), -1).toInt();
            entry.exiledByCard = record.value(QStringLiteral("exiledByCard")).toString();
            // A record written before durations were recorded has only the flag.
            entry.duration = record.contains(QStringLiteral("duration"))
                                 ? serverrules::durationFrom(record.value(QStringLiteral("duration")))
                             : record.value(QStringLiteral("permanent")).toBool() ? serverrules::Duration::permanent()
                                                                                  : serverrules::Duration();
            entry.remembered.append({card, card->getId(), ZoneNames::EXILE});
            game->addEffectStatic(entry);
        }
    }
};

} // namespace

namespace effecthandlers
{

std::shared_ptr<const EffectHandler> makePlayHandler()
{
    return std::make_shared<PlayHandler>();
}

} // namespace effecthandlers
