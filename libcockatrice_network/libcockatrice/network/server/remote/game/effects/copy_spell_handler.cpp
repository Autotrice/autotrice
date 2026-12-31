// CopySpellAbility (COPY-SPELL): the resolve side. The support side is libcockatrice/rules/effects/copy_spell.cpp.
//
// Copies one spell or ability on a stack: the one a SpellCast trigger is about (Defined$ TriggeredSpellAbility) or the
// one targeted (an arrow from the resolving card to a card on any stack; TargetType$ says which kinds - a spell of a
// named card type, an activated or a triggered ability, one with a single target - and YouCtrl whose). Each copy is a
// token on the caster's stack named after the copied card,
// carrying the same ability or trigger mark and the trigger's event details, so it resolves like the original. The
// original's arrows are drawn again from each copy (same targets); "you may choose new targets" is the existing target
// path: the player redraws the copy's arrows before resolving it. Copies are made, not cast, so nothing that watches
// for casting sees them. Undo takes the copies off the stack.
//
// Generic: no card name is looked at. A face-down original stays manual.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_utils.h"
#include "../server_arrow.h"
#include "../server_cant_actions.h"
#include "../server_cant_target.h"
#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_keyword_statics.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QSet>
#include <QVariantList>
#include <libcockatrice/protocol/pb/event_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_arrow.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::stackKindOf;
using serverrules::isPermanentFace;

namespace
{

const QString kFamily = QStringLiteral("CopySpell");
const QString kCopyIds = QStringLiteral("copyIds");
constexpr int kMaxCopies = 20;

/// Whether @p card on @p controller's stack is admitted by @p type (empty: a spell), with @p targetCount arrows
/// drawn from it. Card words are judged on a spell's facts.
bool targetTypeAllows(const rules::StackTargetKinds &type,
                      const Server_Card *card,
                      const Server_Player *controller,
                      const Server_Player *caster,
                      const rules::CardScriptLibrary *library,
                      int targetCount)
{
    rules::StackTargetFacts facts;
    facts.kind = stackKindOf(card);
    facts.youControl = controller == caster;
    facts.targetCount = targetCount;
    if (facts.kind == QLatin1String("Spell") && library) {
        facts.card = serverrules::factsOf(*library, card, facts.youControl);
    }
    return rules::targetTypeMatches(type, facts);
}

/// The players who make the copies (`Controller$`), through the shared player reader. A link with no target of its
/// own reads the latest targeted link's target (`Defined$ Parent`): the copy of a targeted spell is usually such a
/// link. Returns why the server can't tell, or an empty string.
QString resolveCopyControllers(const rules::CopySpec &spec, const EffectPlanContext &ctx, QList<Server_Player *> &out)
{
    out = {ctx.caster};
    if (spec.controller.isEmpty()) {
        return {};
    }
    const rules::PlayerSpec who = rules::PlayerSpec::parse(spec.controller);
    if (who.kind == rules::PlayerSpec::Kind::You) {
        return {};
    }
    EffectPlanContext read = ctx;
    if (!ctx.targeted && ctx.parentTargets.size() == 1) {
        // The earlier link's single target is the target a Targeted* controller form names.
        const EffectTarget &parent = ctx.parentTargets.first();
        read.targeted = true;
        read.targets = ctx.parentTargets;
        read.targetPlayer = parent.player;
        read.targetCard = parent.card;
        read.targetController = parent.controller;
        read.targetedController = parent.controller;
    }
    out.clear();
    if (const QString reason = definedresolver::resolvePlayers(who, read, out); !reason.isEmpty()) {
        return reason;
    }
    if (out.isEmpty()) {
        return QStringLiteral("this copy's controller is not known (%1); copy by hand").arg(spec.controller);
    }
    return {};
}

CardRulesState::CopyMods exceptionsOf(const rules::CopySpec &spec)
{
    CardRulesState::CopyMods mods;
    mods.addTypes = spec.addTypes;
    mods.setsPower = spec.setsPower;
    mods.power = spec.setPower;
    mods.setsToughness = spec.setsToughness;
    mods.toughness = spec.setToughness;
    mods.setsColor = spec.setsColor;
    mods.colors = spec.setColors;
    return mods;
}

class CopySpellEffect : public PlannedEffect
{
public:
    CopySpellEffect(Server_Game *_game,
                    Server_Player *_caster,
                    Server_Card *_original,
                    const rules::CardScriptLibrary *_library,
                    int _amount,
                    bool _nonLegendary,
                    CardRulesState::CopyMods _exceptions = {},
                    Server_Card *_fixedTarget = nullptr)
        : game(_game), caster(_caster), original(_original), library(_library), amount(_amount),
          exceptions(std::move(_exceptions)), nonLegendary(_nonLegendary), fixedTarget(_fixedTarget)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
        if (!stack) {
            return;
        }
        // The original's arrows from the original spell's controller only (other players' arrows are just pointers).
        Server_Player *originalController =
            original->getZone() ? qobject_cast<Server_Player *>(original->getZone()->getPlayer()) : caster;
        if (!originalController) {
            originalController = caster;
        }
        QList<Server_Arrow *> originalArrows;
        for (Server_Arrow *arrow : originalController->getArrows()) {
            if (arrow->getStartCard() == original) {
                originalArrows.append(arrow);
            }
        }
        QVariantList ids;
        for (int i = 0; i < amount; ++i) {
            AbilityTokenMark mark;
            if (original->isOfferedAbility()) { // first: isOfferedTrigger() is true for an activated ability too
                mark = AbilityTokenMark{
                    original->getOfferedTriggerSource(),     original->getOfferedAbility(),     -1, nullptr,
                    original->getOfferedSourceZoneChanges(), original->getOfferedSourceSerial()};
            } else if (original->isOfferedTrigger()) {
                mark = AbilityTokenMark{original->getOfferedTriggerSource(),     -1,
                                        original->getOfferedTrigger(),           nullptr,
                                        original->getOfferedSourceZoneChanges(), original->getOfferedSourceSerial()};
            }
            Server_Card *copy = caster->createTokenCard(
                stack, {original->getName(), original->getProviderId()}, int(stack->getCards().size()), 0,
                original->getAnnotation(), true, ges, false, original->getColor(), original->getPT(), mark);
            // The copy is the same spell or ability, so it shows the same face: the name alone finds the front face of
            // a double-faced card, and an offer or spell of the back face would resolve the front face's line.
            if (!original->getActiveFace().isEmpty()) {
                copy->setActiveFace(original->getActiveFace());
            }
            if (original->isOfferedTrigger() || original->isOfferedAbility()) {
                copy->setOfferedChosenPlayerId(original->getOfferedChosenPlayerId()); // the original's LKI
                copy->setOfferedChosenNumber(original->getOfferedChosenNumber());
                copy->setOfferedSourceOnBattlefield(original->isOfferedSourceOnBattlefield());
                if (original->getOfferedSourceFacts()) {
                    copy->setOfferedSourceFacts(*original->getOfferedSourceFacts());
                }
            }
            if (original->isOfferedTrigger()) {
                copy->setOfferedTriggerSvar(original->getOfferedTriggerSvar());
                // The whole record, every Triggered* field; the copy is controlled by the player who copied it,
                // not by the original trigger's controller.
                TriggerEventRecord event = original->getOfferedEvent();
                event.abilityController = caster->getPlayerId();
                copy->setOfferedEvent(event);
                if (original->hasSpawnerEvent()) {
                    copy->setSpawnerEvent(original->getSpawnerEvent()); // and what its `Spawner>` subjects read
                }
            }
            if (original->isOfferedAbility()) {
                copy->setOfferedTriggerSvar(original->getOfferedTriggerSvar()); // a granted ability's line
            }
            // A copy copies the choices made for the original: X, kicker, blitz cost, gift and the foretell state, and
            // the chosen modes (707.10).
            // The players the original's cast line remembered ride the copy too: its targets are those of the
            // original, judged as of the cast (601.2c, 707.10). The copy token is removed whole on undo.
            if (original->isRememberedKnown() && !original->isOfferedTrigger() && !original->isOfferedAbility()) {
                copy->setRemembered({}, original->getRememberedPlayers(), true);
            }
            copy->setXPaid(original->getXPaid());
            copy->setKickerPaid(original->getTimesKicked(), false);
            copy->setTimesCostRepeated(original->getTimesCostRepeated());
            copy->setAnnouncedNumber(original->getAnnouncedNumber()); // CR 707.10: choices made on cast are copied
            copy->setAnnouncedCounts(original->getAnnouncedCounts());
            copy->setAltCostPaid(original->getAltCostPaid());
            copy->setCleaveCast(original->isCleaveCast());
            copy->setAltCostKind(original->getAltCostKind());
            copy->setBlitzed(original->isBlitzed());
            copy->setDashed(original->isDashed());
            copy->setImpended(original->isImpended());
            copy->setPrototyped(original->isPrototyped());
            copy->setWarped(original->isWarped());
            copy->setGiftPromisedTo(original->getGiftPromisedTo());
            copy->setForetoldEpoch(original->getForetoldEpoch());
            copy->setOverloaded(original->isOverloaded());
            copy->setEvoked(original->isEvoked());
            copy->setSurged(original->isSurged());
            if (original->getCastModesChosen()) {
                copy->setCastModes(original->getCastModes());
            }
            if (!original->getChosenMode().isEmpty()) {
                copy->setChosenMode(original->getChosenMode());
            }
            if (!original->getChosenType().isEmpty()) {
                copy->setChosenType(original->getChosenType());
            }
            if (!original->getChosenColor().isEmpty()) {
                copy->setChosenColor(original->getChosenColor());
            }
            if (!original->getChosenName().isEmpty()) {
                copy->setChosenName(original->getChosenName());
            }
            if (original->getChosenNumber()) {
                copy->setChosenNumber(original->getChosenNumber(), original->getChosenNumberSecret());
            }
            if (!original->getChosenNames().isEmpty()) {
                copy->setChosenNames(original->getChosenNames());
            }
            // A copy of a permanent spell enters as a token permanent: it keeps the copiable values (the copy's
            // exceptions included) of what it copies, read from this snapshot when the original is gone (LKI).
            // An ability token is not a permanent spell, whatever the face of the card that made it says.
            const rules::CardFace *face = library ? serverrules::faceOf(*library, original) : nullptr;
            if (face && isPermanentFace(*face) && !original->isOfferedTrigger() && !original->isOfferedAbility()) {
                copy->setCopyOf(original->getCopyOf().isEmpty() ? original->getName() : original->getCopyOf());
                CardRulesState::CopyMods mods = original->getCopyMods();
                if (nonLegendary) {
                    // NonLegendary$ True: the copy isn't legendary, so the legend rule skips it (CR 707.9b).
                    mods.nonLegendary = true;
                }
                // "except the copy is a 1/1 Spirit in addition to its other types" (CR 707.9b): SetPower$,
                // SetToughness$, AddTypes$ and SetColor$ ride the copy token's mods like CopyPermanent's.
                for (const QString &type : exceptions.addTypes) {
                    if (!mods.addTypes.contains(type)) {
                        mods.addTypes.append(type);
                    }
                }
                if (exceptions.setsPower) {
                    mods.setsPower = true;
                    mods.power = exceptions.power;
                }
                if (exceptions.setsToughness) {
                    mods.setsToughness = true;
                    mods.toughness = exceptions.toughness;
                }
                if (exceptions.setsColor) {
                    mods.setsColor = true;
                    mods.colors = exceptions.colors;
                }
                copy->setCopyMods(mods);
            } else if (exceptions.setsColor && !original->isOfferedTrigger() && !original->isOfferedAbility()) {
                // A non-permanent spell copy (an instant) has no token mods to read; its colour is the exception.
                CardRulesState::CopyMods mods = original->getCopyMods();
                mods.setsColor = true;
                mods.colors = exceptions.colors;
                copy->setCopyMods(mods);
            }
            // COPY-FOR-EACH: a copy made for one object is aimed at that object alone, in the original's arrow colour.
            // The target is the one the copy was planned for, so the arrow is drawn even when the original's own
            // arrows are gone (its target left the battlefield before this resolved).
            QList<const Server_Arrow *> arrowsToDraw;
            for (const Server_Arrow *arrow : std::as_const(originalArrows)) {
                arrowsToDraw.append(arrow);
            }
            color defaultColor;
            defaultColor.set_r(255);
            defaultColor.set_g(0);
            defaultColor.set_b(0);
            if (fixedTarget) {
                arrowsToDraw.clear();
                arrowsToDraw.append(nullptr);
            }
            for (const Server_Arrow *arrow : std::as_const(arrowsToDraw)) {
                const color &arrowColor = !originalArrows.isEmpty() ? originalArrows.first()->getColor() : defaultColor;
                const color &drawColor = arrow ? arrow->getColor() : arrowColor;
                Server_ArrowTarget *target =
                    fixedTarget ? static_cast<Server_ArrowTarget *>(fixedTarget) : arrow->getTargetItem();
                auto *targetCard = qobject_cast<Server_Card *>(target);
                if (targetCard == original || (targetCard && !targetCard->getZone())) {
                    continue;
                }
                auto *made = new Server_Arrow(game->generateArrowId(), copy, target, drawColor, game->getActivePhase(),
                                              game->getActivePhase());
                if (fixedTarget) {
                    // COPY-FOR-EACH: this copy gets a new target chosen now, so judge it as of now.
                    quint64 legalLinks = 0;
                    made->setDrawnLegality(arrowLegalityAtDraw(game, caster, copy, target, &legalLinks));
                    made->setDrawnLegalLinks(legalLinks);
                } else {
                    // CR 707.10: a copy inherits the original's targets as chosen when the original was cast/drawn.
                    made->setDrawnLegality(arrow->getDrawnLegality());
                    made->setDrawnLegalLinks(arrow->getDrawnLegalLinks());
                }
                caster->addArrow(made);
                Event_CreateArrow event;
                ServerInfo_Arrow *info = event.mutable_arrow_info();
                info->set_id(made->getId());
                info->set_start_player_id(caster->getPlayerId());
                info->set_start_zone(ZoneNames::STACK);
                info->set_start_card_id(copy->getId());
                if (targetCard) {
                    info->set_target_player_id(targetCard->getZone()->getPlayer()->getPlayerId());
                    info->set_target_zone(targetCard->getZone()->getName().toStdString());
                    info->set_target_card_id(targetCard->getId());
                } else if (const auto *targetPlayer = qobject_cast<const Server_AbstractPlayer *>(target)) {
                    info->set_target_player_id(targetPlayer->getPlayerId());
                }
                info->mutable_arrow_color()->CopyFrom(drawColor);
                ges.enqueueGameEvent(event, caster->getPlayerId());
            }
            ids.append(copy->getId());
            copies.append(copy);
            // P5d: Mode$ SpellCopy triggers see the copied spell (a copy is made, not cast). A copied ability is
            // not a spell, so only a spell original is noted.
            if (!original->isOfferedTrigger() && !original->isOfferedAbility()) {
                TriggerEvent event;
                event.kind = rules::TriggerSpec::Event::SpellCopy;
                event.subject = original;
                event.subjectZoneChanges = original->getZoneChanges();
                serverrules::applyPublicIdentity(event, original);
                event.controllerId = caster->getPlayerId(); // who copied
                // IsSingleTarget$: the copied spell has exactly one target (its arrows), so a reselect has one to
                // change.
                event.spellOnlyTarget = originalArrows.size() == 1;
                if (library) {
                    event.spell = serverrules::spellFactsOf(*library, original, true);
                    event.facts = event.spell.card;
                }
                game->noteTriggerEvent(event);
            }
        }
        ResolveUndoStep step = effecthandlers::handlerStep(kFamily, caster->getPlayerId(), -1);
        step.data.insert(kCopyIds, ids);
        undoSteps.append(step);
    }

    /// `RememberNewCard$` / `RememberCopies$`: the copies are filed under the link's token group, so the later links
    /// of this resolve name them as remembered cards (the resolver pauses before the first reader).
    [[nodiscard]] QList<Server_Card *> madeTokens() const override
    {
        return copies;
    }

private:
    Server_Game *game;
    Server_Player *caster;
    Server_Card *original;
    const rules::CardScriptLibrary *library; ///< to read the original's face (a permanent spell or not)
    int amount;
    CardRulesState::CopyMods exceptions; ///< SetPower$ / SetToughness$ / AddTypes$ / SetColor$ of the link
    bool nonLegendary;           ///< `NonLegendary$ True`: the copy of a legendary permanent spell isn't legendary
    Server_Card *fixedTarget;    ///< COPY-FOR-EACH: the one object this copy is aimed at, or null for the original's
    QList<Server_Card *> copies; ///< the copies execute() made
};

/// COPY-FOR-EACH: the battlefield objects @p spec's `CopyForEachCanTarget$` selector names that the one spell in
/// @p originals could target, apart from what it targets now. Returns why the server can't tell (a selector, a target
/// restriction or a protection it can't read), or an empty string.
QString forEachTargets(const rules::CopySpec &spec,
                       const EffectPlanContext &ctx,
                       const QList<Server_Card *> &originals,
                       QList<Server_Card *> &out,
                       Server_Card *only = nullptr)
{
    if (originals.size() != 1 || !originals.first() || !ctx.library) {
        return QStringLiteral("this copy per target needs one spell; copy by hand");
    }
    Server_Card *spell = originals.first();
    if (spell->isOfferedTrigger() || spell->isOfferedAbility()) {
        return QStringLiteral("a copy per target of an ability is made by hand");
    }
    const rules::CardFace *face = serverrules::faceOf(*ctx.library, spell);
    // The spell's own `SP$` line, then its SubAbility$ chain: the first link that names ValidTgts$.
    rules::ScriptAbility targetingStore;
    const rules::ScriptAbility *targeting = nullptr;
    for (const rules::ScriptAbility &ability : face ? face->abilities : QList<rules::ScriptAbility>()) {
        if (ability.kind != QLatin1String("SP")) {
            continue;
        }
        rules::ScriptAbility step = ability;
        QSet<QString> seen;
        while (true) {
            if (step.has(QStringLiteral("ValidTgts"))) {
                targetingStore = step;
                targeting = &targetingStore;
                break;
            }
            const QString next = step.param(QStringLiteral("SubAbility")).trimmed();
            if (next.isEmpty() || seen.contains(next) || !face->svars.contains(next)) {
                break;
            }
            seen.insert(next);
            step = rules::ScriptAbility::parse(face->svars.value(next));
        }
        if (targeting) {
            break;
        }
    }
    if (!targeting) {
        return QStringLiteral("can't tell what %1 could target; copy by hand").arg(nameOf(spell));
    }
    const rules::TargetSpec restriction =
        rules::TargetSpec::parseWithSVars(targeting->param(QStringLiteral("ValidTgts")).trimmed(), &face->svars, true);
    if (!restriction.isSupported() || !restriction.hasCards || restriction.cards.usesX()) {
        return QStringLiteral("can't tell what %1 could target; copy by hand").arg(nameOf(spell));
    }
    Server_Player *holder =
        spell->getZone() ? qobject_cast<Server_Player *>(spell->getZone()->getPlayer()) : ctx.caster;
    if (!holder) {
        holder = ctx.caster;
    }
    // CR 707.10, 115.1: the copy's new targets are chosen for the spell's controller once earlier links ran.
    Server_Player *spellController = ctx.spellControllerAfterPlan(spell, holder);
    QList<const Server_Card *> already;
    for (const Server_Arrow *arrow : holder->getArrows()) {
        if (arrow->getStartCard() == spell) {
            already.append(qobject_cast<const Server_Card *>(arrow->getTargetItem()));
        }
    }
    for (Server_Player *owner : ctx.players) {
        // permanentsOf leaves out a phased-out permanent, which can't be targeted (CR 702.26b). A face-down
        // creature stays: factsOf reads it as the 2/2 colorless creature it is (CR 708.2).
        for (Server_Card *card : serverrules::permanentsOf(owner)) {
            // `DefinedTarget$ Self`: the one object is named, so only the spell's own targeting rules judge it.
            if (only && card != only) {
                continue;
            }
            if (!only && already.contains(card)) {
                continue;
            }
            const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, owner == ctx.caster);
            const rules::Match chosen = only ? rules::Match::Yes : spec.copyForEachSelector.matches(facts);
            if (chosen == rules::Match::No) {
                continue;
            }
            const rules::CardFacts spellFacts = serverrules::factsOf(*ctx.library, card, owner == spellController);
            const rules::Match legal = restriction.cards.matches(spellFacts);
            if (legal == rules::Match::No) {
                continue;
            }
            if (chosen == rules::Match::Unknown || legal == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 is a target to copy for; copy by hand").arg(nameOf(card));
            }
            QString why;
            const TargetKeywordVerdict verdict =
                targetKeywordVerdict(*ctx.library, card, owner, spellController, spell, why);
            if (verdict == TargetKeywordVerdict::Blocked) {
                continue;
            }
            if (!serverrules::cantTargetCardRefusal(ctx.game, *ctx.library, spellController, spell, card).isEmpty()) {
                continue; // a Mode$ CantTarget static forbids it (CR 115.1)
            }
            const rules::Match prot = protectedFrom(*ctx.library, card, spell);
            if (verdict == TargetKeywordVerdict::Unknown || prot == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 can be targeted by %2; copy by hand")
                    .arg(nameOf(card), nameOf(spell));
            }
            if (prot == rules::Match::Yes) {
                continue;
            }
            out.append(card);
        }
    }
    return {};
}

class CopySpellHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("CopySpellAbility")};
    }

    QStringList targetZones() const override
    {
        return {ZoneNames::STACK};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::CardFace *spellFace =
            ctx.spell && ctx.library ? serverrules::faceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        static const QMap<QString, QString> none;
        rules::CopySpec spec;
        if (!rules::CopySpec::parse(link, svars ? *svars : none, spec) ||
            spec.api != rules::CopySpec::Api::CopySpellAbility) {
            return QStringLiteral("this copy is made by hand");
        }
        // PLAYER-SUBJECTS: the copy's controller goes through the shared player reader (the caster for `You`, the
        // parent link's target for the targeted forms, the trigger's players, the seat to your left). A record the
        // trigger doesn't carry names nobody there, and the plan refuses instead of copying for the wrong player.
        QList<Server_Player *> controllers;
        if (const QString reason = resolveCopyControllers(spec, ctx, controllers); !reason.isEmpty()) {
            return reason;
        }
        // CopySpec refuses every Controller$ on this API; the reader above is what reads it.
        spec.unsupported.removeAll(QStringLiteral("param:CopySpellAbility.Controller"));
        // SPAWNER-REF: the spell that spawned a reflex trigger, read from the spawning trigger's record.
        const rules::DefinedSpec definedSubject = rules::DefinedSpec::parse(spec.defined);
        const bool spawnerSubject = definedSubject.spawner && definedSubject.kind == rules::DefinedSpec::StackObject &&
                                    definedSubject.stackRef == rules::DefinedSpec::StackRef::TriggeredSpellAbility;
        if (!spec.isSupported()) {
            return QStringLiteral("this copy is made by hand");
        }
        QList<Server_Card *> originals;
        bool copiesParent = false;
        if (!spec.validTgts.isEmpty()) {
            if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != QLatin1String(ZoneNames::STACK)) {
                return QStringLiteral(
                    "draw an arrow from this to the spell or ability on the stack to copy, then resolve");
            }
            int targetCount = 0;
            Server_Player *targetOwner = ctx.targetController ? ctx.targetController : ctx.caster;
            for (const Server_Arrow *arrow : targetOwner->getArrows()) {
                if (arrow->getStartCard() == ctx.targetCard) {
                    ++targetCount;
                }
            }
            if (!targetTypeAllows(spec.targetTypeSpec, ctx.targetCard,
                                  ctx.spellControllerAfterPlan(ctx.targetCard, targetOwner), ctx.caster, ctx.library,
                                  targetCount)) {
                return QStringLiteral("%1 is not a legal target (%2)")
                    .arg(nameOf(ctx.targetCard), spec.targetType.isEmpty() ? QStringLiteral("Spell") : spec.targetType);
            }
            originals.append(ctx.targetCard);
        } else if (spec.defined == QLatin1String("TriggeredSpellAbility") ||
                   spec.defined == QLatin1String("TriggeredSourceSA") || spawnerSubject) {
            // STACK-OBJECTS: the spell or ability the trigger's event is about. A Spawner> form reads the record of
            // the trigger that spawned this reflex link instead of the reflex's own.
            Server_Card *original = nullptr;
            if (spawnerSubject) {
                original =
                    ctx.spell && ctx.spell->hasSpawnerEvent() ? ctx.spell->getSpawnerEvent().spellPtr() : nullptr;
            } else {
                original =
                    spec.defined == QLatin1String("TriggeredSourceSA") ? ctx.triggeredSourceSa : ctx.triggeredSpell;
            }
            if (!original || !original->getZone() ||
                original->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
                return QStringLiteral("the spell to copy is no longer on the stack; move this away");
            }
            originals.append(original);
        } else if (spec.defined == QLatin1String("Parent")) {
            // STACK-OBJECTS: the ability that spawned this link is the spell or copy now resolving.
            originals.append(ctx.spell);
            copiesParent = true;
        } else if (spec.defined == QLatin1String("Targeted")) {
            // COPY-PARENT-TARGET: what the latest targeted link of the chain targeted (Odds, Wild Ricochet).
            for (const EffectTarget &parent : ctx.parentTargets) {
                if (!parent.card || !parent.card->getZone() || parent.card->getZone()->getName() != ZoneNames::STACK) {
                    return QStringLiteral("the spell or ability an earlier part targeted is no longer on the stack; "
                                          "copy by hand");
                }
                originals.append(parent.card);
            }
            if (originals.isEmpty()) {
                return QStringLiteral("this copy needs a spell or ability as its target");
            }
        } else if (spec.defined == QLatin1String("Remembered")) {
            // STACK-OBJECTS: the cards an earlier link or the source's stored memory remembered. A remembered card
            // that left the stack (a countered spell, an imprinted one) is still copied, but only a stack object or
            // a card that can only have been a spell (an instant or sorcery) is: a remembered permanent would put a
            // copy of a permanent on the stack.
            if (ctx.remembered && ctx.remembered->produced) {
                originals = ctx.remembered->cards;
            } else if (ctx.sourcePermanent) {
                originals = ctx.sourcePermanent->getRememberedCards();
            }
            if (originals.isEmpty()) {
                return QStringLiteral("nothing is remembered to copy; copy by hand");
            }
            for (const Server_Card *rememberedCard : std::as_const(originals)) {
                if (!rememberedCard) {
                    continue; // the null check below reports it
                }
                const Server_CardZone *zone = rememberedCard->getZone();
                if (zone && zone->getName() == QLatin1String(ZoneNames::STACK)) {
                    continue;
                }
                const rules::CardFace *face = ctx.library ? serverrules::faceOf(*ctx.library, rememberedCard) : nullptr;
                const QStringList types =
                    face ? face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts) : QStringList();
                if (!types.contains(QLatin1String("Instant")) && !types.contains(QLatin1String("Sorcery"))) {
                    return QStringLiteral("%1 is remembered but is not a spell; copy by hand")
                        .arg(nameOf(rememberedCard));
                }
            }
        } else if (const rules::DefinedSpec defined = rules::DefinedSpec::parse(spec.defined);
                   defined.kind == rules::DefinedSpec::StackObject &&
                   defined.stackRef == rules::DefinedSpec::StackRef::ValidStack) {
            // STACK-OBJECTS: every stack object the selector names.
            std::optional<QList<Server_Card *>> rememberedForSelector;
            if (defined.form.contains(QLatin1String("IsRemembered"))) {
                if (ctx.remembered && ctx.remembered->produced) {
                    rememberedForSelector = ctx.remembered->cards;
                } else if (ctx.sourcePermanent) {
                    rememberedForSelector = ctx.sourcePermanent->getRememberedCards();
                }
            }
            for (Server_Player *stackOwner : ctx.players) {
                Server_CardZone *stack = stackOwner->getZones().value(ZoneNames::STACK);
                for (Server_Card *object : stack ? stack->getCards() : QList<Server_Card *>()) {
                    rules::CardFacts facts =
                        serverrules::factsOf(*ctx.library, object, ctx.spellControllerAfterPlan(object, stackOwner) == ctx.caster,
                                             object == ctx.spell);
                    if (defined.form.contains(QLatin1String("IsRemembered"))) {
                        facts.rememberedKnown = rememberedForSelector.has_value();
                        facts.isRemembered = rememberedForSelector && rememberedForSelector->contains(object);
                    }
                    const rules::Match m = defined.selector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 matches %2; copy by hand")
                            .arg(nameOf(object), spec.defined);
                    }
                    if (m == rules::Match::Yes) {
                        originals.append(object);
                    }
                }
            }
            if (originals.isEmpty()) {
                return QStringLiteral("no stack object matches %1; copy by hand").arg(spec.defined);
            }
        } else {
            return QStringLiteral("this copy is made by hand");
        }
        int amount = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount, QStringLiteral("1"))) {
            return QStringLiteral("can't work out how many copies to make; copy by hand");
        }
        // COPY-FOR-EACH: the objects the spell could target besides the ones it targets now.
        QList<Server_Card *> eachTargets;
        const bool forEach = !spec.copyForEachCanTarget.isEmpty() || spec.definedTargetSelf;
        if (spec.definedTargetSelf) {
            // DefinedTarget$ Self: the copy is aimed at the trigger's source if it can still be a target.
            if (!ctx.sourcePermanent || ctx.sourcePermanent->getFaceDown()) {
                return QStringLiteral("the source to aim the copy at has left play; copy by hand");
            }
            if (const QString reason = forEachTargets(spec, ctx, originals, eachTargets, ctx.sourcePermanent);
                !reason.isEmpty()) {
                return reason;
            }
            if (eachTargets.isEmpty()) {
                return QStringLiteral("%1 can't be the target of that spell; copy by hand")
                    .arg(nameOf(ctx.sourcePermanent));
            }
        } else if (forEach) {
            if (const QString reason = forEachTargets(spec, ctx, originals, eachTargets); !reason.isEmpty()) {
                return reason;
            }
        }
        // "If you would copy a spell one or more times, instead copy it that many times plus N": the lines of whoever
        // makes the copies. Abilities are not spells.
        QHash<const Server_Player *, int> extraCopies;
        int extraTotal = 0;
        const int spellCount = int(std::count_if(originals.cbegin(), originals.cend(), [](const Server_Card *c) {
            return c && !c->isOfferedTrigger() && !c->isOfferedAbility();
        }));
        if (amount > 0 && spellCount > 0 && ctx.library) {
            for (const Server_Player *owner : std::as_const(controllers)) {
                const Server_Card *unknown = nullptr;
                const int extra = effectsupport::replacedEventBonus(
                    *ctx.library, ctx.players, owner, rules::ReplacementSpec::CopySpellEvent,
                    rules::ReplacementSpec::CopySpellAmountLine, &unknown);
                // With a copy for each of several targets, the extra copy's target is its controller's choice, which
                // isn't asked.
                if (unknown || (extra > 0 && forEach)) {
                    const QString reason = QStringLiteral("%1 adds or changes copies; copy by hand")
                                               .arg(unknown ? nameOf(unknown) : QStringLiteral("a permanent"));
                    gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                           reason, QStringLiteral("resolve"));
                    return reason;
                }
                extraCopies.insert(owner, extra);
                extraTotal += extra * spellCount;
            }
        }
        if (amount > kMaxCopies ||
            amount * (forEach ? eachTargets.size() : originals.size()) * controllers.size() + extraTotal > kMaxCopies) {
            return QStringLiteral("this would make more than %1 copies; copy by hand").arg(kMaxCopies);
        }
        // CANT-ACTION: "this spell can't be copied" (Mode$ CantBeCopied on the spell itself): it is left out.
        originals.removeIf([](const Server_Card *c) { return c && !serverrules::canBeCopied(c); });
        for (Server_Card *original : originals) {
            if (!original) {
                return QStringLiteral("the spell to copy can't be found; move this away");
            }
            if (!copiesParent && original == ctx.spell) {
                return QStringLiteral("%1 can't copy itself").arg(nameOf(original));
            }
            if (original->getFaceDown()) {
                return QStringLiteral("a face-down spell is copied by hand");
            }
        }
        // One copy per controller: `Controller$ NonTriggeredCardController` ("each other player may copy") plans one
        // for each player the reader named.
        if (amount > 0 && forEach) {
            for (Server_Player *owner : std::as_const(controllers)) {
                for (Server_Card *each : std::as_const(eachTargets)) {
                    out.effects.append(std::make_shared<CopySpellEffect>(ctx.game, owner, originals.first(),
                                                                         ctx.library, amount, spec.nonLegendary,
                                                                         exceptionsOf(spec), each));
                }
            }
        } else if (amount > 0) {
            for (Server_Player *owner : std::as_const(controllers)) {
                for (Server_Card *original : originals) {
                    const bool spell = original && !original->isOfferedTrigger() && !original->isOfferedAbility();
                    out.effects.append(std::make_shared<CopySpellEffect>(
                        ctx.game, owner, original, ctx.library, amount + (spell ? extraCopies.value(owner) : 0),
                        spec.nonLegendary, exceptionsOf(spec)));
                }
            }
        }
        if (spec.rememberNewCard || spec.rememberCopies) {
            // The copies exist only once the plan runs: they join one token group, which the resolver turns into
            // remembered cards when it resumes before the first link that reads them (TOKEN-MEMORY).
            if (!ctx.remembered || !ctx.nextTokenGroup) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       QStringLiteral("the copy's new card has nowhere to be remembered"),
                                       QStringLiteral("resolve"));
                return QStringLiteral("this copy's new card can't be remembered here; copy by hand");
            }
            const int group = (*ctx.nextTokenGroup)++;
            for (const auto &effect : out.effects) {
                effect->tokenGroup = group;
            }
            ctx.remembered->pendingTokenGroups.append(group);
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *stack = p ? p->getZones().value(ZoneNames::STACK) : nullptr;
        for (const QVariant &id : step.data.value(kCopyIds).toList()) {
            if (!stack || !stack->getCard(id.toInt())) {
                return QStringLiteral("a copy this made has left the stack");
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *stack = p->getZones().value(ZoneNames::STACK);
        QList<Server_Card *> copies;
        for (const QVariant &id : step.data.value(kCopyIds).toList()) {
            if (Server_Card *copy = stack->getCard(id.toInt())) {
                copies.append(copy);
            }
        }
        // A copy is a token: it is destroyed as it leaves the stack.
        effectsupport::moveCards(ges, p, stack, copies, p->getZones().value(ZoneNames::GRAVE), 0);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeCopySpellHandler()
{
    return std::make_shared<CopySpellHandler>();
}
