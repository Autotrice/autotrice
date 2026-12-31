// CopyPermanent and Clone: the resolve side. The support side is libcockatrice/rules/effects/copy_permanent.cpp.
//
// CopyPermanent makes token copies of one permanent (the ability's own, or the one targeted) for the caster: a token
// named after the copied card with Server_Card::copyOf set, so faceOf reads the copied card's script (the copy has the
// copied characteristics, and factsOf reports it as a token). Clone makes the ability's own permanent a copy of one
// permanent picked from `Choices$` (PICK_CARDS) or targeted: it sets copyOf on the card and shows a "Copy of:" line in
// its annotation. Undo of tokens is the ordinary CreateTokens step; undo of a clone restores copyOf and the annotation.
//
// Generic: no card name is looked at. Only the shapes the support side lists are run. A source is snapshotted into its
// copiable values (CR 707.2): a card's shown face, a token script, or a copy's base face and exceptions; a target that
// leaves the battlefield is snapshotted from its last known values as it left. A face-down, prototyped or script-less
// source stays manual, as do shapes the support side leaves out.

#include "../../server.h"
#include "../../server_room.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_token_planner.h"
#include "../effect_support_utils.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_enter_event.h"
#include "../server_etb_counters.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "exiled_with.h"
#include "resolve_arms.h"
#include "token_replace.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Copy");
const QString kBeforeCopy = QStringLiteral("beforeCopy");
const QString kBeforeNote = QStringLiteral("beforeNote");
const QString kAfterCopy = QStringLiteral("afterCopy");
const QString kTempCopy = QStringLiteral("tempCopy");
const QString kKeptTempCopy = QStringLiteral("keptTempCopy");       ///< an earlier temporary copy was still running
const QString kRestoreTempCopy = QStringLiteral("restoreTempCopy"); ///< a temporary copy that ended during a resolve
const QString kTempDuration = QStringLiteral("tempDuration");
const QString kTempBeforeCopy = QStringLiteral("tempBeforeCopy");
const QString kTempBeforeNote = QStringLiteral("tempBeforeNote");
const QString kTempBeforeMods = QStringLiteral("tempBeforeMods");
const QString kNotePrefix = QStringLiteral("Copy of: ");
const QString kBeforeAddTypes = QStringLiteral("beforeAddTypes");
const QString kBeforeAddKeywords = QStringLiteral("beforeAddKeywords");
const QString kBeforePower = QStringLiteral("beforePower");
const QString kBeforeToughness = QStringLiteral("beforeToughness");
const QString kBeforeNonLegendary = QStringLiteral("beforeNonLegendary");
const QString kBeforeSetsColor = QStringLiteral("beforeSetsColor");
const QString kBeforeNoManaCost = QStringLiteral("beforeNoManaCost");
const QString kBeforeColors = QStringLiteral("beforeColors");
const QString kBeforeAddColors = QStringLiteral("beforeAddColors");
const QString kBeforeRemoveCardTypes = QStringLiteral("beforeRemoveCardTypes");
const QString kBeforeRemoveSubTypes = QStringLiteral("beforeRemoveSubTypes");
const QString kBeforeSetsCreatureTypes = QStringLiteral("beforeSetsCreatureTypes");
const QString kBeforeCreatureTypes = QStringLiteral("beforeCreatureTypes");
const QString kBeforeNewName = QStringLiteral("beforeNewName");
const QString kBeforeGrantedAbility = QStringLiteral("beforeGrantedAbility");
const QString kBeforeCopyTokenScript = QStringLiteral("beforeCopyTokenScript");
const QString kBeforeCopyFace = QStringLiteral("beforeCopyFace");

/// "Name (also Artifact; has Haste; 7/7)": what the copy exceptions say, for the note clients see.
QString copyNoteText(const QString &name, const CardRulesState::CopyMods &mods)
{
    QStringList extras;
    if (!mods.newName.isEmpty()) {
        extras.append(QStringLiteral("named ") + mods.newName);
    }
    if (mods.nonLegendary) {
        extras.append(QStringLiteral("not legendary"));
    }
    // `Without:` / `Loyalty:` lines are face edits (DoesntHaveThisAbility$, SetLoyalty$), not a granted ability;
    // `From:` only names the card the granted triggers come from.
    bool grantsLine = false;
    for (const QString &item : mods.grantedAbility.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        grantsLine =
            grantsLine || (!item.startsWith(QLatin1String("Without:")) && !item.startsWith(QLatin1String("Loyalty:")) &&
                           !item.startsWith(QLatin1String("From:")));
    }
    if (grantsLine) {
        extras.append(QStringLiteral("has this ability"));
    }
    if (!mods.addTypes.isEmpty()) {
        extras.append(QStringLiteral("also ") + mods.addTypes.join(QStringLiteral(" ")));
    }
    if (!mods.addKeywords.isEmpty()) {
        extras.append(QStringLiteral("has ") + mods.addKeywords.join(QStringLiteral(", ")));
    }
    if (mods.removeCardTypes) {
        extras.append(QStringLiteral("no card types"));
    }
    if (mods.removeSubTypes) {
        extras.append(QStringLiteral("no subtypes"));
    }
    if (mods.setsCreatureTypes) {
        extras.append(mods.creatureTypes.join(QStringLiteral(" ")));
    }
    if (mods.setsColor) {
        extras.append(mods.colors.isEmpty() ? QStringLiteral("colorless") : mods.colors.join(QStringLiteral(" and ")));
    }
    if (!mods.addColors.isEmpty()) {
        extras.append(QStringLiteral("also ") + mods.addColors.join(QStringLiteral(" and ")));
    }
    if (mods.setsPower || mods.setsToughness) {
        extras.append((mods.setsPower ? QString::number(mods.power) : QStringLiteral("*")) + QLatin1Char('/') +
                      (mods.setsToughness ? QString::number(mods.toughness) : QStringLiteral("*")));
    }
    return extras.isEmpty() ? name : QStringLiteral("%1 (%2)").arg(name, extras.join(QStringLiteral("; ")));
}

/// Stores @p mods as the undo step's "before" values.
void saveMods(ResolveUndoStep &step, const CardRulesState::CopyMods &mods)
{
    step.data.insert(kBeforeAddTypes, mods.addTypes);
    step.data.insert(kBeforeAddKeywords, mods.addKeywords);
    step.data.insert(kBeforePower, mods.setsPower ? QVariant(mods.power) : QVariant());
    step.data.insert(kBeforeToughness, mods.setsToughness ? QVariant(mods.toughness) : QVariant());
    step.data.insert(kBeforeNonLegendary, mods.nonLegendary);
    step.data.insert(kBeforeSetsColor, mods.setsColor);
    step.data.insert(kBeforeColors, mods.colors);
    step.data.insert(kBeforeNoManaCost, mods.noManaCost);
    step.data.insert(kBeforeAddColors, mods.addColors);
    step.data.insert(kBeforeRemoveCardTypes, mods.removeCardTypes);
    step.data.insert(kBeforeRemoveSubTypes, mods.removeSubTypes);
    step.data.insert(kBeforeSetsCreatureTypes, mods.setsCreatureTypes);
    step.data.insert(kBeforeCreatureTypes, mods.creatureTypes);
    step.data.insert(kBeforeNewName, mods.newName);
    step.data.insert(kBeforeGrantedAbility, mods.grantedAbility);
    step.data.insert(kBeforeCopyTokenScript, mods.copyTokenScript);
    step.data.insert(kBeforeCopyFace, mods.copyFace);
}

CardRulesState::CopyMods loadMods(const ResolveUndoStep &step)
{
    CardRulesState::CopyMods mods;
    mods.addTypes = step.data.value(kBeforeAddTypes).toStringList();
    mods.addKeywords = step.data.value(kBeforeAddKeywords).toStringList();
    mods.nonLegendary = step.data.value(kBeforeNonLegendary).toBool();
    mods.setsColor = step.data.value(kBeforeSetsColor).toBool();
    mods.colors = step.data.value(kBeforeColors).toStringList();
    mods.noManaCost = step.data.value(kBeforeNoManaCost).toBool();
    mods.addColors = step.data.value(kBeforeAddColors).toStringList();
    mods.removeCardTypes = step.data.value(kBeforeRemoveCardTypes).toBool();
    mods.removeSubTypes = step.data.value(kBeforeRemoveSubTypes).toBool();
    mods.setsCreatureTypes = step.data.value(kBeforeSetsCreatureTypes).toBool();
    mods.creatureTypes = step.data.value(kBeforeCreatureTypes).toStringList();
    mods.newName = step.data.value(kBeforeNewName).toString();
    mods.grantedAbility = step.data.value(kBeforeGrantedAbility).toString();
    mods.copyTokenScript = step.data.value(kBeforeCopyTokenScript).toString();
    mods.copyFace = step.data.value(kBeforeCopyFace).toString();
    const QVariant power = step.data.value(kBeforePower);
    const QVariant toughness = step.data.value(kBeforeToughness);
    mods.setsPower = power.isValid() && !power.isNull();
    mods.setsToughness = toughness.isValid() && !toughness.isNull();
    mods.power = mods.setsPower ? power.toInt() : 0;
    mods.toughness = mods.setsToughness ? toughness.toInt() : 0;
    return mods;
}

/// COPY-PARENT-TARGET: `Defined$ Targeted` with no `ValidTgts$` of its own copies what an earlier link targeted.
bool inheritsTarget(const rules::CopySpec &spec)
{
    return (spec.api == rules::CopySpec::Api::CopyPermanent || spec.api == rules::CopySpec::Api::Clone) &&
           spec.defined == QLatin1String("Targeted") && spec.validTgts.isEmpty();
}

/// `PumpKeywords$` on tokens that leave at the next end step: applied as keywords on the tokens. A pump with no
/// `PumpDuration$` is a permanent keyword (the same exception `AddKeywords$` is).
bool pumpIsKeywords(const rules::CopySpec &spec)
{
    return spec.api == rules::CopySpec::Api::CopyPermanent && !spec.pumpKeywords.isEmpty() &&
           (spec.atEot != rules::TokenEffect::EndStep::None || spec.pumpIsHasteUntilEot() ||
            spec.pumpIsHasteUntilNextTurn() || spec.duration == rules::CopySpec::Duration::Permanent);
}

/// @p card's facts for a copy link, with the type, colour or name an earlier ChooseType / ChooseColor / NameCard link
/// of this spell chose applied, so `ChosenType` / `ChosenColor` / `NamedCard` selectors in `Choices$` or `CloneTarget$`
/// read it (CHOOSE-TYPE-SPELLS).
rules::CardFacts copyFactsOf(const EffectPlanContext &ctx, Server_Card *card, bool youControl, Server_Card *source)
{
    rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, youControl, card == source);
    effectsupport::applySpellChosenType(facts, ctx.remembered);
    // `SaddledThisTurn` on a creature read from a Mount's ability means "tapped to saddle that Mount this turn".
    const Server_Game *game = ctx.caster ? ctx.caster->getGame() : nullptr;
    // A Mount source keeps this reading after it left the battlefield or was unsaddled: nobody then saddled it.
    if (game && source &&
        serverrules::factsOf(*ctx.library, source, true, true).types.contains(QStringLiteral("Mount"))) {
        facts.saddledThisTurnKnown = true;
        facts.saddledThisTurn = card->hasSaddledMount(game->getTurnEpoch(), source->getId());
    }
    return facts;
}

/// Who creates the token(s): the `Controller$` player(s), or the caster. `ParentTarget` is the controller of the
/// earlier link's target. Returns why the server can't tell, or an empty string.
QString resolveCopyControllers(const rules::CopySpec &spec, const EffectPlanContext &ctx, QList<Server_Player *> &out)
{
    out = {ctx.caster};
    if (spec.targetsController()) {
        if (!ctx.targeted || !ctx.targetPlayer) {
            return QStringLiteral("this effect needs a player as its target");
        }
        out = {ctx.targetPlayer};
        return {};
    }
    if (spec.controller.isEmpty() || spec.controller == QLatin1String("You")) {
        return {};
    }
    out.clear();
    if (spec.controller == QLatin1String("ParentTarget")) {
        for (const EffectTarget &parent : ctx.parentTargets) {
            if (parent.controller && !out.contains(parent.controller)) {
                out.append(parent.controller);
            }
        }
        if (out.isEmpty()) {
            return QStringLiteral("this effect needs a player whose permanent an earlier part targeted");
        }
        return {};
    }
    return definedresolver::resolvePlayers(rules::PlayerSpec::parse(spec.controller), ctx, out);
}

/// The copy exceptions @p spec asks for.
CardRulesState::CopyMods modsOf(const rules::CopySpec &spec)
{
    CardRulesState::CopyMods mods;
    mods.addTypes = spec.addTypes;
    mods.addKeywords = spec.addKeywords;
    // Haste until end of turn is a real end-of-turn buff on the tokens (CopyTokensEffect), not a copy exception.
    // A populate whose only pump is Haste and which has an end-step duty keeps it out of the mods too: the token is
    // armed with the Haste buff in appendTokens, and a mod would close the populate gate in planLink.
    if (pumpIsKeywords(spec) && !spec.pumpIsHasteUntilEot() && !spec.pumpIsHasteUntilNextTurn() &&
        !spec.populatePumpsHasteAtEot()) {
        for (const QString &keyword : spec.pumpKeywords) {
            if (!mods.addKeywords.contains(keyword)) {
                mods.addKeywords.append(keyword);
            }
        }
    }
    mods.newName = spec.newName;
    mods.grantedAbility = spec.grantedAbility;
    mods.nonLegendary = spec.nonLegendary;
    mods.setsColor = spec.setsColor;
    mods.colors = spec.setColors;
    mods.noManaCost = spec.setsNoManaCost;
    mods.addColors = spec.addColors;
    mods.removeCardTypes = spec.removeCardTypes;
    mods.removeSubTypes = spec.removeSubTypes;
    mods.setsCreatureTypes = spec.setsCreatureTypes;
    mods.creatureTypes = spec.setCreatureTypes;
    mods.setsPower = spec.setsPower;
    mods.setsToughness = spec.setsToughness;
    mods.power = spec.setPower;
    mods.toughness = spec.setToughness;
    return mods;
}

/// @p facts of the copied card as the copy has them, for token replacements and the battlefield row.
void applyMods(rules::CardFacts &facts, const CardRulesState::CopyMods &mods)
{
    mods.applyToTypes(facts.types);
    for (const QString &keyword : mods.addKeywords) {
        if (!facts.keywords.contains(keyword)) {
            facts.keywords.append(keyword);
        }
    }
    if (mods.setsColor) {
        facts.colorsKnown = true;
        facts.colors = mods.colors;
    }
    if (mods.noManaCost) {
        facts.cmcKnown = true;
        facts.cmc = 0;
        facts.manaCostKnown = true;
        facts.manaCost.clear();
    }
    // AddColors$ is "in addition to its other colors": the copied colours stay.
    for (const QString &color : mods.addColors) {
        facts.colorsKnown = true;
        if (!facts.colors.contains(color)) {
            facts.colors.append(color);
        }
    }
    // SetPower$ and SetToughness$ are separate exceptions: one side alone replaces that side only. When both sides are
    // set the copy's base P/T is those values even when the copied face had no printed P/T (CR 707.9: a noncreature
    // permanent becoming a creature). One side alone needs a printed other side.
    if (mods.setsPower || mods.setsToughness) {
        if (facts.powerKnown) {
            if (mods.setsPower) {
                facts.power = mods.power;
            }
            if (mods.setsToughness) {
                facts.toughness = mods.toughness;
            }
        } else if (mods.setsPower && mods.setsToughness) {
            facts.powerKnown = true;
            facts.power = mods.power;
            facts.toughness = mods.toughness;
        }
    }
}

/// Why @p card can't be copied by the server, or an empty string: it is not a plain printed card on a battlefield.
QString plainCopyBlock(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
        return QStringLiteral("the card to copy is not on the battlefield; copy it by hand");
    }
    if (card->getFaceDown()) {
        return QStringLiteral("a face-down permanent is not copied by the server; copy it by hand");
    }
    if (!card->getTokenScript().isEmpty() || !card->getCopyOf().isEmpty() || !card->getActiveFace().isEmpty()) {
        return QStringLiteral("%1 is a token, a copy or in another face; copy it by hand").arg(nameOf(card));
    }
    if (card->isPrototyped()) {
        // CR 718.3b: a copy of a prototyped permanent has the prototype's values; the copy path doesn't carry them.
        return QStringLiteral("%1 was cast prototyped; copy it by hand").arg(nameOf(card));
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    if (!face || !face->copyFaceFrom.isEmpty()) {
        return QStringLiteral("the server has no script for %1; copy it by hand").arg(nameOf(card));
    }
    return {};
}

/// CR 614.12: a token copy would be on the caster's battlefield before the opponent could be chosen, so every copy
/// route refuses before any token exists. This is the one call of the check, for every kind and zone of source.
QString chosenControlBlock(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (EnterBatch::entersUnderChosenControl(library, card)) {
        return QStringLiteral("%1 enters under an opponent's control of your choice, which a copy can't honour; copy "
                              "it by hand")
            .arg(nameOf(card));
    }
    return {};
}

/// Why @p card can't be copied by the server, or an empty string. @p sourceIsCopy: the caller copies a token or a copy
/// on purpose and has checked zone, face and prototype itself, so only the check every source shares is made.
QString copyBlock(const rules::CardScriptLibrary &library, const Server_Card *card, bool sourceIsCopy = false)
{
    if (!sourceIsCopy) {
        if (const QString why = plainCopyBlock(library, card); !why.isEmpty()) {
            return why;
        }
    }
    return chosenControlBlock(library, card);
}

/// The copiable values of a permanent the server is copying, snapshotted at plan time: CR 707.2 copies the face the
/// permanent shows as modified by the copy effects already on it (and a token's token script face), not only a plain
/// printed card. @ref copyOf is what the copy's Server_Card::copyOf holds (its card or token face name); @ref mods
/// carries the copied copy exceptions and, for a token-script base, copyTokenScript/copyFace.
struct CopyOrigin
{
    QString name; ///< base face name, for the annotation note
    QString copyOf;
    CardRulesState::CopyMods mods;
};

/// True when @p card is a token made from a token script (not a token copy of a card).
bool isScriptTokenSource(const Server_Card *card)
{
    return card && !card->getTokenScript().isEmpty() && card->getCopyOf().isEmpty();
}

/// Why the copiable values of the battlefield permanent @p card can't be read, or an empty string. Unlike
/// plainCopyBlock this accepts a token script, a copy (its base face and exceptions) and a permanent showing another
/// face, while face-down, prototyped and script-less permanents stay manual.
QString copyOriginBlock(const rules::CardScriptLibrary &library, const Server_Card *card, CopyOrigin &out)
{
    if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
        return QStringLiteral("the card to copy is not on the battlefield; copy it by hand");
    }
    if (card->getFaceDown()) {
        return QStringLiteral("a face-down permanent is not copied by the server; copy it by hand");
    }
    if (card->isPrototyped()) {
        // CR 718.3b: a copy of a prototyped permanent has the prototype's values; the copy path doesn't carry them.
        return QStringLiteral("%1 was cast prototyped; copy it by hand").arg(nameOf(card));
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    if (!face || !face->copyFaceFrom.isEmpty()) {
        return QStringLiteral("the server has no script for %1; copy it by hand").arg(nameOf(card));
    }
    CardRulesState::CopyMods mods = card->getCopyMods();
    QString copyOf;
    if (isScriptTokenSource(card)) {
        // A token made from a token script: its copiable face is that token script's face (CR 707.2).
        mods.copyTokenScript = card->getTokenScript();
        mods.copyFace = card->getActiveFace();
        copyOf = face->name.isEmpty() ? card->getName() : face->name;
        out.name = copyOf;
    } else if (!card->getCopyOf().isEmpty()) {
        // A copy (or token copy): keep its base face and the copy exceptions it already has.
        copyOf = card->getCopyOf();
        out.name = copyOf;
    } else if (!card->getActiveFace().isEmpty()) {
        // A permanent showing another face (a transformed card): reference that face by its own name, when the script
        // library indexes it; otherwise stay manual rather than silently copy the front face.
        const auto lookup = library.find(face->name);
        if (face->name.isEmpty() || !lookup || lookup.face < 0 ||
            lookup.script->faces[lookup.face].name != face->name) {
            return QStringLiteral("%1 is showing another face the server can't name; copy it by hand")
                .arg(nameOf(card));
        }
        copyOf = face->name;
        out.name = face->name;
    } else {
        copyOf = card->getName();
        out.name = face->name.isEmpty() ? serverrules::publicIdentityOf(card).name : face->name;
    }
    if (const QString why = chosenControlBlock(library, card); !why.isEmpty()) {
        return why;
    }
    out.copyOf = copyOf;
    out.mods = mods;
    return {};
}

/// Whether @p card, a battlefield permanent, can be copied by copyOriginBlock.
bool canCopyOrigin(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    CopyOrigin origin;
    return copyOriginBlock(library, card, origin).isEmpty();
}

/// The same for a card in a public zone (a graveyard, exile or library): only a plain printed card's script, whose
/// copiable values are the card's own face (CR 707.2).
QString publicZoneCopyOrigin(const rules::CardScriptLibrary &library, const Server_Card *card, CopyOrigin &out)
{
    if (!card) {
        return QStringLiteral("the card to copy is not on the battlefield; copy it by hand");
    }
    const QString zone = card->getZone() ? card->getZone()->getName() : QString();
    if (zone != ZoneNames::GRAVE && zone != ZoneNames::EXILE && zone != ZoneNames::DECK) {
        return QStringLiteral("%1 is not on the battlefield, in a graveyard, exile or a library; copy it by hand")
            .arg(nameOf(card));
    }
    if (card->getFaceDown() || !card->getTokenScript().isEmpty() || !card->getCopyOf().isEmpty() ||
        !card->getActiveFace().isEmpty()) {
        return QStringLiteral("%1 is a token, a copy or face down; copy it by hand").arg(nameOf(card));
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    if (!face || !face->copyFaceFrom.isEmpty()) {
        return QStringLiteral("the server has no script for %1; copy it by hand").arg(nameOf(card));
    }
    if (const QString why = chosenControlBlock(library, card); !why.isEmpty()) {
        return why;
    }
    out.name = face->name.isEmpty() ? serverrules::publicIdentityOf(card).name : face->name;
    out.copyOf = card->getName();
    out.mods = card->getCopyMods();
    return {};
}

/// The merged copy exceptions of a copy of a copy: @p base are the copied permanent's copiable exceptions and @p extra
/// the new link's exceptions (CR 707.2, 707.9). The copied token-script reference rides on @p base.
CardRulesState::CopyMods mergeCopyMods(const CardRulesState::CopyMods &base, const CardRulesState::CopyMods &extra)
{
    CardRulesState::CopyMods out = base;
    for (const QString &type : extra.addTypes) {
        if (!out.addTypes.contains(type)) {
            out.addTypes.append(type);
        }
    }
    for (const QString &keyword : extra.addKeywords) {
        if (!out.addKeywords.contains(keyword)) {
            out.addKeywords.append(keyword);
        }
    }
    if (extra.setsColor) {
        out.setsColor = true;
        out.colors = extra.colors;
    }
    for (const QString &color : extra.addColors) {
        if (!out.addColors.contains(color)) {
            out.addColors.append(color);
        }
    }
    if (extra.noManaCost) {
        out.noManaCost = true;
    }
    if (extra.removeCardTypes) {
        out.removeCardTypes = true;
    }
    if (extra.removeSubTypes) {
        out.removeSubTypes = true;
    }
    if (extra.setsCreatureTypes) {
        out.setsCreatureTypes = true;
        out.creatureTypes = extra.creatureTypes;
    }
    if (extra.setsPower) {
        out.setsPower = true;
        out.power = extra.power;
    }
    if (extra.setsToughness) {
        out.setsToughness = true;
        out.toughness = extra.toughness;
    }
    if (extra.nonLegendary) {
        out.nonLegendary = true;
    }
    if (!extra.newName.isEmpty()) {
        out.newName = extra.newName;
    }
    if (!extra.grantedAbility.isEmpty()) {
        QStringList lines = out.grantedAbility.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &line : extra.grantedAbility.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (!lines.contains(line)) {
                lines.append(line);
            }
        }
        out.grantedAbility = lines.join(QLatin1Char('\n'));
    }
    return out;
}

/// The new token's P/T from the copied face and its merged exceptions: SetPower$/SetToughness$ replace their side.
/// Empty when the face has no printed P/T and the exceptions don't set the missing side.
QString copyPt(const rules::CardFace *face, const CardRulesState::CopyMods &mods)
{
    if (!face) {
        return {};
    }
    int p = 0;
    int t = 0;
    const bool printedPt = rules::parsePT(face->pt, p, t);
    if (mods.setsPower || mods.setsToughness) {
        if (!printedPt && !(mods.setsPower && mods.setsToughness)) {
            return {};
        }
        return QStringLiteral("%1/%2")
            .arg(mods.setsPower ? mods.power : p)
            .arg(mods.setsToughness ? mods.toughness : t);
    }
    return printedPt ? face->pt : QString();
}

/// True when @p mods sets P/T that the copied face has no printed number for: one side alone leaves the other unknown,
/// while setting both sides needs no printed base (Applied Geometry, Rebuild the City, Astral Dragon).
bool ptNeedsPrintedBase(const rules::CardFace *face, const CardRulesState::CopyMods &mods)
{
    if (!mods.setsPower && !mods.setsToughness) {
        return false;
    }
    if (mods.setsPower && mods.setsToughness) {
        return false;
    }
    int p = 0;
    int t = 0;
    return !face || !rules::parsePT(face->pt, p, t);
}

/// True when @p card is a token the server can name a copy of: a token made from a token script or a token copy.
bool isTokenPermanent(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!card->getTokenScript().isEmpty()) {
        return true;
    }
    const rules::CardFacts facts = serverrules::factsOf(library, card, true);
    return facts.tokenKnown && facts.isToken && !card->getCopyOf().isEmpty();
}

/// COPY-LKI (CR 608.2h): the event card once it is no longer the permanent that set the trigger off. Its copiable
/// values are the card's own script, provided the last-known facts show it then was that plain card: not a token, not a
/// copy or face down (no name), and with the printed types and mana value (not another face).
QString lkiSource(const rules::CardScriptLibrary &library, const EffectPlanContext &ctx, Server_Card *&out)
{
    const QString manual =
        QStringLiteral("the card to copy is gone and was not last seen as a plain card; copy it by hand");
    if (!ctx.spell || !ctx.spell->isOfferedTrigger()) {
        return manual;
    }
    const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
    auto *card = qobject_cast<Server_Card *>((event.card ? event.card : event.newCard).data());
    if (!card || !event.cardLki || !event.cardLki->nameKnown ||
        event.cardLki->name != library.realName(card->getName()) ||
        (event.cardLki->tokenKnown && event.cardLki->isToken)) {
        return manual;
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    if (!face || !face->copyFaceFrom.isEmpty() ||
        face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts) != event.cardLki->types ||
        rules::ManaCost::parse(face->manaCost).manaValue() != event.cardLki->cmc) {
        return manual;
    }
    out = card;
    return {};
}

QString annotationWithCopy(const QString &annotation, const QString &name)
{
    QStringList lines;
    for (const QString &line : annotation.split(QLatin1Char('\n'))) {
        if (!line.startsWith(kNotePrefix)) {
            lines.append(line);
        }
    }
    const QString base = lines.join(QLatin1Char('\n'));
    if (name.isEmpty()) {
        return base;
    }
    return base.isEmpty() ? kNotePrefix + name : base + QLatin1Char('\n') + kNotePrefix + name;
}

class CopyTokensEffect : public PlannedEffect
{
public:
    CopyTokensEffect(Server_Player *_caster,
                     QString _name,
                     QString _providerId,
                     QString _color,
                     QString _pt,
                     int _amount,
                     bool _tapped,
                     int _row,
                     QString _tokenScript = QString(),
                     QString _copyOf = QString(),
                     QString _annotation = QString(),
                     CardRulesState::CopyMods _mods = {})
        : caster(_caster), name(std::move(_name)), providerId(std::move(_providerId)), color(std::move(_color)),
          pt(std::move(_pt)), amount(_amount), tapped(_tapped), row(_row), tokenScript(std::move(_tokenScript)),
          copyOf(std::move(_copyOf)), annotation(std::move(_annotation)), mods(std::move(_mods))
    {
        if (tokenScript.isEmpty() && copyOf.isEmpty()) {
            copyOf = name; // a copy of a card: faceOf reads the card's own script
        }
    }

    /// ATEOT: the next end step's action on the new tokens. The CreateTokens undo step takes the duties back.
    void armEndStep(Server_Game *_game,
                    rules::TokenEffect::EndStep _action,
                    const QString &_source,
                    rules::TokenEffect::EndStepCondition _condition = rules::TokenEffect::EndStepCondition::None,
                    const Server_Card *_conditionSource = nullptr)
    {
        game = _game;
        endStep = _action;
        endStepSource = _source;
        endStepCondition = _condition;
        if (_conditionSource && _conditionSource->getZone() &&
            _conditionSource->getZone()->getName() == ZoneNames::TABLE) {
            conditionSourcePlayerId = _conditionSource->getZone()->getPlayer()->getPlayerId();
            conditionSourceCardId = _conditionSource->getId();
            conditionSourceZoneChanges = _conditionSource->getZoneChanges();
        }
    }

    /// `PumpKeywords$ Haste` + `PumpDuration$ EOT|UntilYourNextTurn`: each new token gets a non-permanent Haste
    /// buff that ends with the turn, or as the caster's next turn begins.
    void armHaste(Server_Game *_game, const QString &_source, bool _untilNextTurn = false)
    {
        game = _game;
        hasteSource = _source;
        hasteUntilNextTurn = _untilNextTurn;
    }

    /// `RemoveKeywords$`: each new token loses these keywords for as long as it stays on the battlefield (a
    /// permanent-duration buff, so undo takes it back with the tokens).
    void armKeywordRemoval(Server_Game *_game, const QStringList &_keywords)
    {
        game = _game;
        removeKeywords = _keywords;
    }

    /// `TokenAttacking$ True`: the new tokens join the combat attacking this defender (rule 508.4).
    void armAttack(Server_Game *_game, int _defenderPlayerId, int _defenderCardId)
    {
        game = _game;
        attackPlayerId = _defenderPlayerId;
        attackCardId = _defenderCardId;
    }

    /// `MustAttackPlayer$`: each new token attacks this player this turn if able (an end-of-turn buff the combat
    /// check reads; undone with the tokens).
    void armMustAttack(Server_Game *_game, int _playerId)
    {
        game = _game;
        mustAttackPlayerId = _playerId;
    }

    /// `TokenBlocking$ <card>`: the new tokens enter blocking this attacker. They were not declared as blockers,
    /// so their own "whenever this blocks" never fires; the attacker's "becomes blocked" abilities do (CR 509.3c).
    void armBlock(Server_Game *_game, int _attackerPlayerId, int _attackerCardId)
    {
        game = _game;
        blockAttackerPlayerId = _attackerPlayerId;
        blockAttackerCardId = _attackerCardId;
    }

    /// `WithCountersType$` / `WithCountersAmount$`: the new tokens enter with these counters. The board's counter
    /// lines are applied as they enter (COUNTER-WRITERS), so the effect keeps what they need to work them out.
    void armCounters(Server_Game *_game,
                     const rules::CardScriptLibrary *_library,
                     const QList<Server_Player *> &_players,
                     const QString &_type,
                     int _amount)
    {
        game = _game;
        library = _library;
        players = _players;
        countersType = _type;
        countersAmount = _amount;
    }

    [[nodiscard]] QList<Server_Card *> madeTokens() const override
    {
        return made;
    }

    /// `ImprintTokens$ True`: the new tokens join @p source's imprinted set (it must be on the battlefield).
    void armImprint(Server_Card *source)
    {
        imprintSource = source;
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::CreateTokens;
        undoStep.playerId = caster->getPlayerId();
        // `TokenBlocking$`: adding a blocker changes the combat, and the ordinary CreateTokens undo only moves
        // the tokens away (CombatState::removeCard drops their blocker entries but keeps the attacker flagged as
        // blocked). Snapshot the combat first so undoing the resolve puts it back as it was.
        const bool willBlock = game && blockAttackerPlayerId >= 0 &&
                               game->getCombat().findAttack(blockAttackerPlayerId, blockAttackerCardId);
        if (willBlock) {
            undoStep.combatBefore = std::make_shared<CombatState>(game->getCombat());
        }
        QList<combat::BlockChange> blockChanges;
        for (int i = 0; i < amount; ++i) {
            // POPULATE: a copy of a script token is that token again; a copy of a copied card copies the same card.
            // Set copyOf/copyMods in beforeInsert so autoGridColumn sees the copy identity before choosing a column.
            Server_Card *token =
                caster->createTokenCard(table, {name, providerId, tokenScript}, -1, row, annotation, true, ges, false,
                                        color, pt, AbilityTokenMark(), false, [&](Server_Card *c) {
                                            if (tokenScript.isEmpty()) {
                                                c->setCopyOf(copyOf);
                                                c->setCopyMods(mods);
                                            }
                                        });
            if (!token) {
                break;
            }
            if (tapped) {
                mutators::setCardTapped(caster, ges, token->getId(), true, false);
            }
            if (game && library && !countersType.isEmpty() && countersAmount > 0) {
                const int counters = effectsupport::replacedCounterCount(
                    *library, players, token, caster, countersType, countersAmount, caster, enteringWith(game, token));
                if (counters > 0) {
                    (void)mutators::setCardCounterByType(ges, caster->getPlayerId(), table, token, countersType,
                                                         counters);
                }
            }
            undoStep.createdTokenIds.append(token->getId());
            made.append(token);
            if (game && !removeKeywords.isEmpty()) {
                EndOfTurnBuff buff;
                buff.targetPlayerId = caster->getPlayerId();
                buff.targetCardId = token->getId();
                buff.removeKeywords = removeKeywords;
                buff.duration = serverrules::Duration::permanent(); // kept until the token leaves the battlefield
                game->addEotBuffs({buff});
                undoStep.addedBuffs.append(buff);
            }
            if (game && mustAttackPlayerId >= 0) {
                EndOfTurnBuff buff;
                buff.targetPlayerId = caster->getPlayerId();
                buff.targetCardId = token->getId();
                buff.mustAttackPlayerId = mustAttackPlayerId;
                game->addEotBuffs({buff});
                undoStep.addedBuffs.append(buff);
            }
            if (game && attackPlayerId >= 0) {
                combat::enterAttacking(game, ges, caster, token, attackPlayerId, attackCardId);
            }
            if (willBlock) {
                CombatState &state = game->getCombat();
                QList<combat::BlockChange> added;
                if (state.setBlocker(blockAttackerPlayerId, blockAttackerCardId, caster->getPlayerId(), token->getId(),
                                     true, &added)) {
                    for (const combat::BlockChange &change : added) {
                        state.notePutBlocking({change.attackerPlayerId, change.attackerCardId},
                                              {caster->getPlayerId(), token->getId()});
                    }
                    blockChanges.append(added);
                }
            }
            if (game && endStep != rules::TokenEffect::EndStep::None) {
                EndStepDuty duty;
                duty.playerId = caster->getPlayerId();
                duty.cardId = token->getId();
                duty.setCard(token);
                duty.action = static_cast<int>(endStep);
                duty.source = endStepSource;
                duty.condition = static_cast<int>(endStepCondition);
                duty.conditionSourcePlayerId = conditionSourcePlayerId;
                duty.conditionSourceCardId = conditionSourceCardId;
                duty.conditionSourceZoneChanges = conditionSourceZoneChanges;
                game->addEndStepDuty(duty);
            }
        }
        if (!blockChanges.isEmpty()) {
            combat::sendChanged(game, ges); // the tokens' block entries
            const rules::CardScriptLibrary *library =
                game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
            if (library) {
                combat::offerBlockTriggers(game, *library, ges, blockChanges, &undoStep.blockOffers);
            }
        }
        imprintMade(undoStep);
        undoSteps.append(undoStep);
        if (game && !hasteSource.isNull() && !undoStep.createdTokenIds.isEmpty()) {
            resolvearms::Step grant{resolvearms::Step::Pump, {}, 0};
            for (int tokenId : undoStep.createdTokenIds) {
                EndOfTurnBuff buff;
                buff.addKeywords = {QStringLiteral("Haste")};
                buff.sourceName = hasteSource;
                buff.targetPlayerId = caster->getPlayerId();
                buff.targetCardId = tokenId;
                if (hasteUntilNextTurn) {
                    buff.duration = serverrules::Duration::untilTurnOf(caster->getPlayerId());
                }
                grant.buffs.append(buff);
            }
            resolvearms::executePumpStep(game, grant, undoSteps, ges);
        }
    }

private:
    /// IMPRINT-TOKENS: the tokens this execute() made join the source's imprinted set
    /// (effectsupport::imprintMadeTokens, the policy the Token link shares). A RepeatEach pass adds to the set, so
    /// every pass's tokens are imprinted.
    void imprintMade(ResolveUndoStep &undoStep) const
    {
        QList<Server_Card *> tokens;
        for (Server_Card *token : made) {
            if (undoStep.createdTokenIds.contains(token->getId())) {
                tokens.append(token);
            }
        }
        effectsupport::imprintMadeTokens(imprintSource, tokens, undoStep);
    }

    Server_Player *caster;
    QString name;
    QString providerId;
    QString color;
    QString pt;
    int amount;
    bool tapped;
    int row;             ///< battlefield grid row of the copied card's types
    QString tokenScript; ///< set when a script token is copied (POPULATE)
    QString copyOf;      ///< the card the new tokens are copies of, when no tokenScript
    QString annotation;
    CardRulesState::CopyMods mods;        ///< copy exceptions (CR 707.9) of the new tokens
    Server_Card *imprintSource = nullptr; ///< armImprint: the permanent the new tokens are imprinted on
    QList<Server_Card *> made; ///< the tokens execute() made, for a later link that reads them (RememberTokens$)
    Server_Game *game = nullptr;
    int attackPlayerId = -1;
    int attackCardId = -1;
    int mustAttackPlayerId = -1;    ///< armMustAttack: the player each new token must attack this turn
    int blockAttackerPlayerId = -1; ///< armBlock: the attacker the new tokens block
    int blockAttackerCardId = -1;
    rules::TokenEffect::EndStep endStep = rules::TokenEffect::EndStep::None;
    QString endStepSource;
    rules::TokenEffect::EndStepCondition endStepCondition = rules::TokenEffect::EndStepCondition::None;
    int conditionSourcePlayerId = -1;
    int conditionSourceCardId = -1;
    int conditionSourceZoneChanges = 0;
    QString hasteSource;             ///< non-null: grant the new tokens Haste until end of turn
    bool hasteUntilNextTurn = false; ///< that Haste lasts until the caster's next turn, not just this turn
    const rules::CardScriptLibrary *library = nullptr; ///< armCounters: to work out the counters after replacements
    QList<Server_Player *> players;                    ///< armCounters: every player, as the replacement scan wants
    QString countersType;                              ///< armCounters: `WithCountersType$`, normalized
    int countersAmount = 0;                            ///< armCounters: `WithCountersAmount$` (1 when absent)
    QStringList removeKeywords;                        ///< armKeywordRemoval: `RemoveKeywords$`
};

/// Applies a copy (CR 707.2) to @p card: @p copyOf is stored as its copyOf, @p noteName is the base face name shown in
/// the "Copy of:" annotation (with @p mods' exceptions), and @p mods is the copy's full copiable state (base token
/// script reference and exceptions). The undo step restores the previous copyOf, mods and annotation.
void applyCopyToCard(Server_Card *card,
                     Server_Player *controller,
                     const QString &copyOf,
                     const QString &noteName,
                     const CardRulesState::CopyMods &mods,
                     GameEventStorage &ges,
                     QList<ResolveUndoStep> &undoSteps)
{
    const QString beforeNote = card->getAnnotation();
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = kFamily;
    step.playerId = controller->getPlayerId();
    step.cardId = card->getId();
    step.data.insert(kBeforeCopy, card->getCopyOf());
    step.data.insert(kBeforeNote, beforeNote);
    saveMods(step, card->getCopyMods());
    card->setCopyOf(copyOf);
    card->setCopyMods(mods);
    serverrules::invalidateActiveEvalCache(controller->getGame());
    controller->setCardAttrHelper(ges, controller->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrAnnotation,
                                  annotationWithCopy(beforeNote, copyNoteText(noteName, mods)));
    step.data.insert(kAfterCopy, copyOf);
    undoSteps.append(step);
}

class CloneEffect : public PlannedEffect
{
public:
    CloneEffect(Server_Card *_card,
                Server_Player *_controller,
                CopyOrigin _origin,
                rules::CopySpec _spec,
                Server_Player *_abilityController)
        : card(_card), controller(_controller),
          abilityController(_abilityController ? _abilityController : _controller), origin(std::move(_origin)),
          spec(std::move(_spec))
    {
    }
    void tieTo(Server_Card *_source)
    {
        source = _source;
    }
    /// T8-506: `Duration$ UntilUnattached` / `UntilHostLeavesPlay`: the copy lasts while the ability's source stays.
    bool lastsWhileSource() const
    {
        return spec.duration == rules::CopySpec::Duration::UntilUnattached ||
               spec.duration == rules::CopySpec::Duration::UntilHostLeavesPlay;
    }
    bool untilUnattached() const
    {
        return spec.duration == rules::CopySpec::Duration::UntilUnattached;
    }
    Server_Card *becomer() const
    {
        return card;
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        const QString beforeCopy = card->getCopyOf();
        const CardRulesState::CopyMods beforeMods = card->getCopyMods();
        const QString beforeNote = card->getAnnotation();
        const CardRulesState::CopyMods mods = mergeCopyMods(origin.mods, modsOf(spec));
        applyCopyToCard(card, controller, origin.copyOf, origin.name, mods, ges, undoSteps);
        const bool untilNextTurn = spec.duration == rules::CopySpec::Duration::UntilYourNextTurn;
        const bool whileSource = spec.duration == rules::CopySpec::Duration::UntilUnattached ||
                                 spec.duration == rules::CopySpec::Duration::UntilHostLeavesPlay;
        std::optional<serverrules::Duration> tempDuration;
        if (spec.duration == rules::CopySpec::Duration::EndOfTurn) {
            tempDuration = serverrules::Duration{};
        } else if (untilNextTurn) {
            tempDuration = serverrules::Duration::untilTurnOf(abilityController->getPlayerId());
        } else if (whileSource && source) {
            // T8-506: lasts while the source stays (attached to this card, or on the battlefield); the sweep in
            // sweeps it with the same expiredAt() check as the other temporary effects.
            serverrules::Duration duration = serverrules::Duration::whileSource(-1, false);
            duration.sourceKey = source->getSerial();
            duration.sourceZoneChanges = source->getZoneChanges();
            duration.sourceAttached = spec.duration == rules::CopySpec::Duration::UntilUnattached;
            tempDuration = duration;
        }
        if (tempDuration && !undoSteps.isEmpty()) {
            if (!whileSource && card->isTempCopy() && card->getTempCopyDuration() == *tempDuration) {
                // Already a copy that ends at the same time: what it was before that one is what it goes back to.
                undoSteps.last().data.insert(kKeptTempCopy, true);
            } else {
                card->setTempCopy(beforeCopy, beforeMods, beforeNote, *tempDuration);
            }
            undoSteps.last().data.insert(kTempCopy, true);
        }
    }

private:
    Server_Card *card;
    Server_Player *controller;
    Server_Player *abilityController; ///< whose ability made the copy: "until your next turn" is that player's
    CopyOrigin origin;                ///< the copied copiable values snapshotted at plan time
    Server_Card *source = nullptr;    ///< the ability's source, for the durations that last while it stays
    rules::CopySpec spec; ///< its addTypes, addKeywords and SetPower/SetToughness are the copy exceptions (CR 707.9)
};

/// Appends a CloneEffect making @p becomer a copy of @p copied. @p lastKnown is a plain card read from the trigger's
/// last-known record; otherwise the source's copiable values are snapshotted (a token script, a copy, another face;
/// a card in a graveyard, exile or library by its own script).
QString makeCloneEffect(const rules::CardScriptLibrary &library,
                        Server_Card *becomer,
                        const Server_Card *copied,
                        bool lastKnown,
                        const rules::CopySpec &spec,
                        Server_Player *abilityController,
                        EffectPlan &out)
{
    if (!becomer || !becomer->getZone() || becomer->getZone()->getName() != ZoneNames::TABLE ||
        !becomer->getZone()->getPlayer()) {
        return QStringLiteral("the permanent that becomes a copy is not on the battlefield; copy it by hand");
    }
    auto *controller = qobject_cast<Server_Player *>(becomer->getZone()->getPlayer());
    if (!controller) {
        return QStringLiteral("the permanent that becomes a copy has no controller; copy by hand");
    }
    CopyOrigin origin;
    if (lastKnown) {
        if (!copied) {
            return QStringLiteral("the card to copy is not on the battlefield; copy it by hand");
        }
        const rules::CardFace *face = serverrules::printedFaceOf(library, copied);
        if (!face || !face->copyFaceFrom.isEmpty()) {
            return QStringLiteral("the server has no script for %1; copy it by hand").arg(nameOf(copied));
        }
        origin.name = serverrules::publicIdentityOf(copied).name;
        origin.copyOf = copied->getName();
    } else {
        const bool onTable = copied && copied->getZone() && copied->getZone()->getName() == ZoneNames::TABLE;
        if (const QString reason =
                onTable ? copyOriginBlock(library, copied, origin) : publicZoneCopyOrigin(library, copied, origin);
            !reason.isEmpty()) {
            return reason;
        }
    }
    out.effects.append(std::make_shared<CloneEffect>(becomer, controller, std::move(origin), spec, abilityController));
    return {};
}

QString rememberedBlock(const rules::CardScriptLibrary &library, const Server_Card *card, CopyOrigin *origin = nullptr);

/// Q5a: the card a Clone with `Defined$ <card>` (no target, no `Choices$`) copies: `Self`, the trigger's card (its
/// last-known copiable values once it has left), or the one card an earlier link remembered, imprinted or chose.
/// @p copied stays null when nothing is named (nothing happens) or when an `Optional$` "you may" was declined or is
/// waiting on the answer. @p checked: the card is already known to be copyable, no copyBlock is wanted.
/// @p askMay false leaves an `Optional$` "you may" to the caller (the resolver's generic prompt asks the caster once).
QString planCloneDefinedSource(const rules::CopySpec &spec,
                               const EffectPlanContext &ctx,
                               Server_Card *source,
                               Server_Card *&copied,
                               bool &lastKnown,
                               bool &checked,
                               bool askMay = true)
{
    const auto refuse = [&](const QString &why) {
        gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), source ? nameOf(source) : QString(), {},
                               QStringLiteral("Clone"), why, QStringLiteral("resolve"));
        return why;
    };
    if (spec.defined == QLatin1String("Self")) {
        copied = source;
    } else if (spec.defined.startsWith(QLatin1String("TriggeredCard"))) {
        copied = ctx.triggeredCard;
        if (!copied || !copied->getZone() || copied->getZone()->getName() != ZoneNames::TABLE ||
            (ctx.isLeaving && ctx.isLeaving(copied))) {
            if (const QString reason = lkiSource(*ctx.library, ctx, copied); !reason.isEmpty()) {
                return refuse(reason);
            }
            lastKnown = true;
            checked = true;
        }
    } else {
        // Remembered / RememberedLKI / Imprinted / ChosenCard: an earlier link's card, wherever it is now.
        if (spec.defined.startsWith(QLatin1String("Remembered")) &&
            (!ctx.remembered || !ctx.remembered->produced || !ctx.remembered->pendingTokenGroups.isEmpty())) {
            return refuse(QStringLiteral("the server doesn't know which card was remembered; copy it by hand"));
        }
        const QString defined =
            spec.defined.startsWith(QLatin1String("Remembered")) ? QStringLiteral("Remembered") : spec.defined;
        QList<EffectTarget> found;
        // A library too: a card an earlier link revealed and remembered stays there (Deceiver of Form).
        for (const QString &zone : {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::DECK}) {
            QList<EffectTarget> here;
            if (!definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx, zone, here).isEmpty()) {
                continue; // not in this zone (a card elsewhere is found by another pass)
            }
            found.append(here);
        }
        if (found.isEmpty()) {
            return {};
        }
        if (found.size() > 1) {
            return refuse(QStringLiteral("this Clone names more than one card to copy; copy it by hand"));
        }
        copied = found.first().card;
        if (const QString reason = rememberedBlock(*ctx.library, copied); !reason.isEmpty()) {
            return refuse(reason);
        }
        checked = true;
    }
    if (!copied) {
        return refuse(QStringLiteral("the card to copy is not on the battlefield; copy it by hand"));
    }
    if (!lastKnown && !checked) {
        CopyOrigin origin;
        if (const QString reason = copyOriginBlock(*ctx.library, copied, origin); !reason.isEmpty()) {
            return refuse(reason);
        }
        checked = true;
    }
    if (spec.optional && askMay) {
        const Server_Player *owner =
            source && source->getZone() ? qobject_cast<Server_Player *>(source->getZone()->getPlayer()) : nullptr;
        PromptSpec may;
        may.kind = PromptSpec::Confirm;
        may.responderId = owner ? owner->getPlayerId() : -1;
        may.text = QStringLiteral("Do you want %1 to become a copy of %2?")
                       .arg(source ? nameOf(source) : QString(), nameOf(copied));
        may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")}, {QStringLiteral("no"), QStringLiteral("No")}};
        QStringList keys;
        if (!ctx.ask(may, keys) || keys.value(0) != QLatin1String("yes")) {
            copied = nullptr; // asked (the resolver plans again with the answer) or declined
        }
    }
    return {};
}

/// `CloneTarget$ Remembered` / `Imprinted` beside a `Defined$` card (Clone, no target, no `Choices$`): the one
/// remembered (or imprinted) card becomes a copy of the `Defined$` card. Inside a RepeatEach pass the resolver frames
/// the iteration card as that remembered (or, with UseImprinted$, imprinted) card, so one pass copies onto one card.
bool namesFramedBecomer(const rules::CopySpec &spec)
{
    return spec.api == rules::CopySpec::Api::Clone &&
           (spec.cloneTarget == QLatin1String("Remembered") || spec.cloneTarget == QLatin1String("Imprinted")) &&
           !spec.cloneTargetIsValid && !spec.defined.isEmpty() && spec.validTgts.isEmpty() && spec.choices.isEmpty();
}

/// T8-506: `CloneTarget$ Triggered*` beside this link's own target: the trigger's event card (an Attached trigger's
/// host: Blade of Shared Souls) becomes a copy of the link's target.
bool namesTriggeredBecomer(const rules::CopySpec &spec)
{
    if (spec.api != rules::CopySpec::Api::Clone || spec.cloneTargetIsValid || spec.cloneTarget.isEmpty() ||
        spec.validTgts.isEmpty() || !spec.defined.isEmpty() || !spec.choices.isEmpty()) {
        return false;
    }
    switch (rules::DefinedSpec::parse(spec.cloneTarget).kind) {
        case rules::DefinedSpec::Triggered:
        case rules::DefinedSpec::TriggeredNew:
        case rules::DefinedSpec::TriggeredAttacker:
        case rules::DefinedSpec::TriggeredBlocker:
        case rules::DefinedSpec::TriggeredTarget:
        case rules::DefinedSpec::TriggeredSource:
            return true;
        default:
            return false;
    }
}

/// `CloneTarget$` the server acts on (Clone only): `Targeted` (this link's target becomes a copy of a `Choices$` pick),
/// and the forms where a target is what is copied: `Self` (the source becomes the copy), `ParentTarget` (the earlier
/// link's target does) and `Valid <selector>` (every permanent it names does, copying this link's target or the one
/// `Defined$ Targeted` inherits from the earlier link).
/// Keep in step with copy_permanent.cpp's checkCopy.
bool cloneTargetIsSupported(const rules::CopySpec &spec)
{
    if (spec.cloneTarget.isEmpty()) {
        return true;
    }
    if (spec.api == rules::CopySpec::Api::Clone && spec.clonesDefinedCard()) {
        return true; // Q5a: `CloneTarget$ Self` beside a `Defined$` card
    }
    if (spec.api != rules::CopySpec::Api::Clone) {
        return false;
    }
    if (spec.clonesOntoNamedCard()) {
        return true;
    }
    if (spec.cloneZoneBattlefield) {
        return false; // no other form reads the becomer's zone
    }
    if (spec.clonesChosenOntoAll()) {
        return true; // planChosenCloneOntoAll
    }
    if (spec.cloneTargetIsValid) {
        // VALID-CLONE-TARGET: the copied card is named by `Defined$ Targeted` (an inherited target is handed over
        // by planLink); the selector names the permanents that become copies.
        return spec.defined == QLatin1String("Targeted") && spec.choices.isEmpty() && spec.targetMin != 0 &&
               spec.cloneTargetSelector.isSupported();
    }
    if (namesFramedBecomer(spec)) {
        return rules::DefinedSpec::parse(spec.defined).isSupported();
    }
    if (namesTriggeredBecomer(spec)) {
        return spec.targetMin != 0 && rules::DefinedSpec::parse(spec.cloneTarget).isSupported();
    }
    if (spec.validTgts.isEmpty()) {
        return false;
    }
    if (spec.cloneTarget == QLatin1String("Targeted")) {
        return spec.defined.isEmpty() && !spec.choices.isEmpty();
    }
    const bool copiesTarget = spec.choices.isEmpty() && !spec.optional;
    if (spec.cloneTarget == QLatin1String("Self")) {
        return copiesTarget && spec.targetMin != 0 && spec.defined.isEmpty();
    }
    if (spec.cloneTarget == QLatin1String("ParentTarget")) {
        // "Up to one target" (`TargetMin$ 0`) is legal here: with no target chosen the link is skipped as a no-op.
        return copiesTarget && spec.defined.isEmpty();
    }
    if (spec.cloneTarget == QLatin1String("ThisTargetedCard")) {
        // The link's own target becomes the copy and `Defined$` names the card being copied: planCloneTarget reads
        // the two separately. Keep this in step with the checkCopy allowance in effects/copy_permanent.cpp.
        return copiesTarget && spec.targetMin != 0 && !spec.defined.isEmpty() &&
               rules::DefinedSpec::parse(spec.defined).isSupported();
    }
    return false;
}

/// The duration of a copy that ends at a set time (end of turn, your next turn) and can run beside another that ends
/// at the same time; none for a permanent copy or one that lasts while a source stays.
std::optional<serverrules::Duration>
sameTimeDuration(const rules::CopySpec &spec, const Server_Card *card, const Server_Player *abilityController)
{
    if (spec.duration == rules::CopySpec::Duration::EndOfTurn) {
        return serverrules::Duration{};
    }
    // CR 611.2, 500.1: "until your next turn" is the turn of the player whose ability made the copy, not of the
    // permanent's controller.
    const auto *controller =
        abilityController
            ? abilityController
            : (card && card->getZone() ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr);
    if (spec.duration == rules::CopySpec::Duration::UntilYourNextTurn && controller) {
        return serverrules::Duration::untilTurnOf(controller->getPlayerId());
    }
    return std::nullopt;
}

/// Why @p card can't become a copy by the server, empty when it can.
QString becomeCopyBlock(const Server_Card *card, const rules::CopySpec &spec, const Server_Player *abilityController)
{
    if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE || !card->getZone()->getPlayer() ||
        !qobject_cast<Server_Player *>(card->getZone()->getPlayer())) {
        return QStringLiteral("the permanent that becomes a copy is not on the battlefield; copy it by hand");
    }
    // A copy may become a copy again: the later copy effect applies over the earlier one (CR 707.2, 613.2a), and
    // applyCopyToCard replaces copyOf, the copy mods and the "Copy of:" note, with undo restoring all three.
    // A token (a For Mirrodin! Rebel) may become a copy: its copyOf then wins over its token script.
    if (card->getFaceDown()) {
        return QStringLiteral("%1 can't become a copy by the server; copy by hand").arg(nameOf(card));
    }
    // A copy that ends later (until end of turn, while a source stays) is a timestamp layer of its own: a later copy
    // over it would have to survive the earlier one's expiry (CR 613.2a), and the one saved "before" state can't hold
    // both, so a different ending time stays by hand.
    // The same ending time is the one case that is safe: what it was before the first copy is what it goes back to.
    const std::optional<serverrules::Duration> same = sameTimeDuration(spec, card, abilityController);
    if (card->isTempCopy() && !(same && card->getTempCopyDuration() == *same)) {
        return QStringLiteral("%1 is already a temporary copy; copy by hand").arg(nameOf(card));
    }
    return {};
}

} // namespace

QString effecthandlers::copyBlockReason(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    return copyBlock(library, card);
}

std::shared_ptr<PlannedEffect> effecthandlers::makeCopyTokensOfPermanent(const rules::CardScriptLibrary &library,
                                                                         Server_Player *controller,
                                                                         Server_Card *copied,
                                                                         int amount,
                                                                         QString *reason)
{
    auto refuse = [&](const QString &why) -> std::shared_ptr<PlannedEffect> {
        if (reason) {
            *reason = why;
        }
        return nullptr;
    };
    if (!controller || !copied) {
        return refuse(QStringLiteral("the permanent to copy is not on the battlefield; create the tokens by hand"));
    }
    CopyOrigin origin;
    if (const QString why = copyOriginBlock(library, copied, origin); !why.isEmpty()) {
        return refuse(why);
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, copied);
    const rules::CardFacts copyFacts = serverrules::factsOf(library, copied, true);
    if (isScriptTokenSource(copied) && origin.mods.isEmpty() && copied->getActiveFace().isEmpty()) {
        const rules::TokenAppearance look = rules::tokenAppearance(*face);
        return std::make_shared<CopyTokensEffect>(controller, origin.name, QString(), copied->getColor(), look.pt,
                                                  amount, false, look.row, copied->getTokenScript(), QString(),
                                                  look.annotation);
    }
    const CardRulesState::CopyMods mods = origin.mods;
    const QString note = mods.isEmpty() ? QString() : annotationWithCopy(QString(), copyNoteText(origin.name, mods));
    return std::make_shared<CopyTokensEffect>(controller, origin.name, copied->getProviderId(), copied->getColor(),
                                              copyPt(face, mods), amount, false, rules::tableGridRow(copyFacts.types),
                                              QString(), origin.copyOf, note, mods);
}

void effecthandlers::applyCloneCopy(Server_Card *card,
                                    Server_Player *controller,
                                    const QString &copiedName,
                                    GameEventStorage &ges,
                                    QList<ResolveUndoStep> &undoSteps,
                                    const rules::CopySpec *exceptions)
{
    CardRulesState::CopyMods mods;
    if (exceptions) {
        mods = modsOf(*exceptions);
    }
    applyCopyToCard(card, controller, copiedName, copiedName, mods, ges, undoSteps);
}

ResolveUndoStep effecthandlers::makeTempCopyEndedStep(const Server_Card *card, int playerId)
{
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = kFamily;
    step.playerId = playerId;
    step.cardId = card->getId();
    step.data.insert(kRestoreTempCopy, true);
    step.data.insert(kBeforeCopy, card->getCopyOf());
    step.data.insert(kBeforeNote, card->getAnnotation());
    saveMods(step, card->getCopyMods());
    step.data.insert(kAfterCopy, card->getTempBeforeCopyOf());
    step.data.insert(kTempBeforeCopy, card->getTempBeforeCopyOf());
    step.data.insert(kTempBeforeNote, card->getTempBeforeNote());
    step.data.insert(kTempBeforeMods, QVariant::fromValue(card->getTempBeforeMods()));
    step.data.insert(kTempDuration, serverrules::toVariant(card->getTempCopyDuration()));
    return step;
}

namespace
{

/// `TokenAttacking$ True` (rule 508.4): who the new tokens attack, chosen at plan time. What the source attacks, else
/// the only opponent, else asked. `TokenAttacking$ TriggeredAttackedTarget`: the player the trigger saw attacked.
/// `TokenAttacking$ Remembered`: the player the RepeatEach pass is on, which instantiate() wrote into the link.
/// Outside combat the tokens just enter. Sets @p pending when the question is open.
QString chooseTokenDefender(const EffectPlanContext &ctx,
                            Server_Player *controller,
                            const rules::CopySpec &spec,
                            int &playerId,
                            int &cardId,
                            bool &pending)
{
    playerId = -1;
    cardId = -1;
    pending = false;
    // As Token: only the active player's tokens made in the combat phases join it (508.4); anyone else's just enter.
    if (ctx.game->getActivePlayer() != controller->getPlayerId() || ctx.game->getActivePhase() < combat::FIRST_PHASE ||
        ctx.game->getActivePhase() > combat::LAST_PHASE || !ctx.game->getCombat().isActive()) {
        return {};
    }
    if (spec.attackingRememberedPlayerId >= 0) {
        // `TokenAttacking$ Remembered`: the Myriad tokens attack the player this RepeatEach pass is on.
        if (!findLivePlayer(ctx.game, spec.attackingRememberedPlayerId)) {
            return QStringLiteral("the player the tokens should attack has left the game; make them attack by hand");
        }
        playerId = spec.attackingRememberedPlayerId;
        return {};
    }
    if (spec.attackingTriggeredTarget) {
        // `TokenAttacking$ TriggeredAttackedTarget`: the player the trigger saw attacked (the event record's
        // defending player; the controller of an attacked planeswalker for the AttackedTarget$ form).
        if (ctx.spell && ctx.spell->isOfferedTrigger() && ctx.spell->getOfferedEvent().defendingPlayer >= 0) {
            playerId = ctx.spell->getOfferedEvent().defendingPlayer;
            return {};
        }
        return QStringLiteral("the attacked player of this trigger is not known; make the token attack by hand");
    }
    if (const Server_Card *src = ctx.sourcePermanent; src && src->getZone()) {
        if (const auto *srcCtl = qobject_cast<Server_Player *>(src->getZone()->getPlayer())) {
            if (const CombatAttack *attack = ctx.game->getCombat().findAttack(srcCtl->getPlayerId(), src->getId())) {
                playerId = attack->defenderPlayerId;
                cardId = attack->defenderCardId;
                return {};
            }
        }
    }
    QList<Server_Player *> opponents;
    for (Server_Player *p : ctx.players) {
        if (p != controller) {
            opponents.append(p);
        }
    }
    if (opponents.size() == 1) {
        playerId = opponents.first()->getPlayerId();
    } else if (opponents.size() > 1) {
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickPlayer;
        prompt.text = QStringLiteral("Choose the player the tokens attack");
        for (Server_Player *p : opponents) {
            prompt.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                   QString::fromStdString(p->getUserInfo()->name()), p->getPlayerId()});
        }
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            pending = true;
            return {};
        }
        if (!keys.isEmpty()) {
            playerId = keys.first().mid(1).toInt();
        }
    }
    return {};
}

/// Adds @p effect to the plan with the spell's AtEOT$ armed.
void appendTokens(const rules::CopySpec &spec,
                  const EffectPlanContext &ctx,
                  EffectPlan &out,
                  const std::shared_ptr<CopyTokensEffect> &effect)
{
    const QString source = ctx.sourceLabel();
    if (!spec.withCountersType.isEmpty() && spec.withCountersAmount > 0) {
        effect->armCounters(ctx.game, ctx.library, ctx.players, spec.withCountersType, spec.withCountersAmount);
    }
    effect->armEndStep(ctx.game, spec.atEot, source, spec.atEotCondition, ctx.sourcePermanent);
    if (spec.imprintTokens) {
        effect->armImprint(ctx.sourcePermanent);
    }
    if (spec.mustAttackPlayerId >= 0) {
        effect->armMustAttack(ctx.game, spec.mustAttackPlayerId);
    }
    if (!spec.removeKeywords.isEmpty()) {
        effect->armKeywordRemoval(ctx.game, spec.removeKeywords);
    }
    if (spec.pumpIsHasteUntilEot() || spec.pumpIsHasteUntilNextTurn() || spec.populatePumpsHasteAtEot()) {
        // A populate's Haste is a real keyword ("gains haste"), armed as the same end-of-turn buff: the token is
        // sacrificed at the next end step anyway, so the shorter duration only shows if that sacrifice is stopped.
        effect->armHaste(ctx.game, source.isNull() ? QStringLiteral("") : source, spec.pumpIsHasteUntilNextTurn());
    }
    out.effects.append(effect);
}

/// POPULATE (701.36): the caster chooses a creature token they control and creates a token that's a copy of it. No
/// such token: nothing happens. A creature token the server can't copy (face down, prototyped, no script) makes the
/// whole populate manual, so the player's choice is never narrowed.
QString planPopulate(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    const Server_CardZone *table = ctx.caster ? ctx.caster->getZones().value(ZoneNames::TABLE) : nullptr;
    QList<Server_Card *> candidates;
    for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
        if (!serverrules::exists(card)) {
            continue;
        }
        const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true);
        const bool token = !card->getTokenScript().isEmpty() || (facts.tokenKnown && facts.isToken);
        if (!token || (ctx.isLeaving && ctx.isLeaving(card))) {
            continue;
        }
        if (!facts.types.isEmpty() && !facts.types.contains(QStringLiteral("Creature"))) {
            continue; // a known noncreature token
        }
        CopyOrigin origin;
        if (const QString reason = copyOriginBlock(*ctx.library, card, origin); !reason.isEmpty()) {
            // The choice must never be narrowed silently: any creature token the server can't copy keeps populate
            // manual as a whole.
            return reason;
        }
        candidates.append(card);
    }
    if (candidates.isEmpty()) {
        return {}; // no creature token: populate does nothing
    }
    // A single candidate is a forced choice, so no prompt; two or more always ask.
    Server_Card *copied = candidates.first();
    if (candidates.size() > 1) {
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.min = 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Populate: choose a creature token you control to copy");
        for (const Server_Card *card : candidates) {
            PromptOption o;
            o.key = effectsupport::cardOptionKey(card);
            o.label = card->getName();
            o.playerId = ctx.caster->getPlayerId();
            o.zoneName = ZoneNames::TABLE;
            o.cardId = card->getId();
            prompt.options.append(o);
        }
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            return {};
        }
        copied = nullptr;
        for (Server_Card *card : candidates) {
            if (!keys.isEmpty() && keys.first() == effectsupport::cardOptionKey(card)) {
                copied = card;
            }
        }
        if (!copied) {
            return QStringLiteral("the chosen token can no longer be copied; populate by hand");
        }
    }
    CopyOrigin origin;
    if (const QString reason = copyOriginBlock(*ctx.library, copied, origin); !reason.isEmpty()) {
        return reason;
    }
    rules::CardFacts copyFacts = serverrules::factsOf(*ctx.library, copied, true);
    applyMods(copyFacts, modsOf(spec));
    copyFacts.tapped = spec.tapped;
    const CardRulesState::CopyMods mods = mergeCopyMods(origin.mods, modsOf(spec));
    int numCopies = spec.numCopies;
    QString why;
    if (!effectsupport::replacedTokenCount(*ctx.library, ctx.players, ctx.caster, copyFacts, spec.numCopies, &numCopies,
                                           &why)) {
        return why;
    }
    const int already = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
    if (already + numCopies > effectsupport::MAX_TOKENS_PER_RESOLVE) {
        return QStringLiteral(
                   "this action would create more than %1 tokens, which exceeds the %1-token cap and must be resolved "
                   "manually")
            .arg(effectsupport::MAX_TOKENS_PER_RESOLVE);
    }
    if (ctx.tokensPlanned) {
        *ctx.tokensPlanned = already + numCopies;
    }
    const rules::CardFace *face = serverrules::printedFaceOf(*ctx.library, copied);
    int attackPlayer = -1;
    int attackCard = -1;
    if (spec.attacking) {
        // `TokenAttacking$ True` on a populate (Ghired): the token enters tapped and attacking, the same choice the
        // other copy forms make.
        bool pending = false;
        if (const QString reason = chooseTokenDefender(ctx, ctx.caster, spec, attackPlayer, attackCard, pending);
            !reason.isEmpty()) {
            return reason;
        }
        if (pending) {
            return {}; // the resolver reports the question
        }
    }
    std::shared_ptr<CopyTokensEffect> effect;
    if (isScriptTokenSource(copied) && mods.isEmpty() && copied->getActiveFace().isEmpty()) {
        const rules::TokenAppearance look = rules::tokenAppearance(*face);
        effect = std::make_shared<CopyTokensEffect>(ctx.caster, origin.name, QString(), copied->getColor(), look.pt,
                                                    numCopies, spec.tapped, look.row, copied->getTokenScript(),
                                                    QString(), look.annotation);
    } else {
        const QString note =
            mods.isEmpty() ? QString() : annotationWithCopy(QString(), copyNoteText(origin.name, mods));
        effect = std::make_shared<CopyTokensEffect>(
            ctx.caster, origin.name, copied->getProviderId(), copied->getColor(), copyPt(face, mods), numCopies,
            spec.tapped, rules::tableGridRow(copyFacts.types), QString(), origin.copyOf, note, mods);
    }
    if (attackPlayer >= 0) {
        effect->armAttack(ctx.game, attackPlayer, attackCard);
    }
    appendTokens(spec, ctx, out, effect);
    return {};
}

/// TGTZONE: the zones (ZoneNames) a copy link's target may be in, from its `TgtZone$` (rules::TargetZones, the same
/// reader the support side uses). A link that doesn't write one targets the battlefield only.
QStringList copyTargetZones(const rules::ScriptAbility &link)
{
    const rules::TargetZones read = rules::TargetZones::parse(link);
    if (!read.written || !read.unsupported.isEmpty() || read.zones.isEmpty()) {
        return {QString::fromLatin1(ZoneNames::TABLE)};
    }
    QStringList zones;
    for (const QString &zone : read.zones) {
        zones.append(QString::fromLatin1(zone == QLatin1String("Graveyard") ? ZoneNames::GRAVE
                                         : zone == QLatin1String("Exile")   ? ZoneNames::EXILE
                                         : zone == QLatin1String("Stack")   ? ZoneNames::STACK
                                                                            : ZoneNames::TABLE));
    }
    return zones;
}

/// Defined$ TriggeredCards: a Mode$ ChangesZoneAll trigger's own ValidCards$ batch, one token copy of each, all
/// controlled by the caster (Controller$ is refused by CopySpec::controller for this form). All-or-nothing: if any
/// matched card is no longer the same live, copyable permanent, the whole effect stays manual so none are skipped.
QString rememberedBlock(const rules::CardScriptLibrary &library, const Server_Card *card, CopyOrigin *origin)
{
    CopyOrigin local;
    CopyOrigin &out = origin ? *origin : local;
    const QString zone = card->getZone() ? card->getZone()->getName() : QString();
    if (zone == ZoneNames::TABLE) {
        return copyOriginBlock(library, card, out);
    }
    // A card an earlier link moved (or is moving) to a public zone: its copiable values are its own script's.
    return publicZoneCopyOrigin(library, card, out);
}

/// Defined$ Remembered: one copy of each card an earlier link of this resolve remembered; see planCopiesOfCards.
QString planCopiesOfCards(const rules::CopySpec &spec,
                          const EffectPlanContext &ctx,
                          EffectPlan &out,
                          const QList<Server_Card *> &cards,
                          bool remembered);

QString planTriggeredCardsCopy(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    if (!ctx.spell || !ctx.spell->isOfferedTrigger()) {
        return QStringLiteral("this CopyPermanent has no triggered cards to copy; copy it by hand");
    }
    const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
    const QList<Server_Card *> cards = event.batchPtrs();
    if (cards.isEmpty() && !event.batch.isEmpty()) {
        return QStringLiteral("one of the triggered cards has since left or changed; copy them by hand");
    }
    return planCopiesOfCards(spec, ctx, out, cards, false);
}

/// P4b: `Defined$ Valid <selector>` (battlefield), `ValidGraveyard <selector>` and the other zone-scoped
/// `Valid<Zone>` forms: one token copy of every card the selector names in its zone when the link resolves (none
/// matching is no copies, not a refusal). A card outside the battlefield is copied as a remembered public-zone card.
QString planValidCopy(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    const rules::DefinedSpec defined = rules::DefinedSpec::parse(spec.defined);
    QString zone = QString::fromLatin1(ZoneNames::TABLE);
    if (defined.kind == rules::DefinedSpec::ValidGraveyard) {
        zone = QString::fromLatin1(ZoneNames::GRAVE);
    } else if (defined.kind == rules::DefinedSpec::ValidZone) {
        zone = defined.zone == QLatin1String("Exile")     ? QString::fromLatin1(ZoneNames::EXILE)
               : defined.zone == QLatin1String("Hand")    ? QString::fromLatin1(ZoneNames::HAND)
               : defined.zone == QLatin1String("Library") ? QString::fromLatin1(ZoneNames::DECK)
                                                          : QString();
        if (zone.isEmpty()) {
            return QStringLiteral("this %1 is not read; copy it by hand").arg(spec.defined);
        }
    }
    QList<Server_Card *> cards;
    if (zone == QLatin1String(ZoneNames::TABLE) &&
        (spec.defined.contains(QLatin1String("Chosen")) || spec.defined.contains(QLatin1String("NamedCard")))) {
        // CHOOSE-TYPE-SPELLS: the type, colour or name an earlier ChooseType / ChooseColor / NameCard link of this
        // spell chose. The shared defined-card resolver builds its facts without it, so match here instead.
        const rules::ValidSelector selector = rules::ValidSelector::parse(spec.defined.mid(6).trimmed());
        if (!selector.isSupported()) {
            return QStringLiteral("this %1 selector is not read; copy it by hand").arg(spec.defined);
        }
        for (Server_Player *player : ctx.players) {
            for (Server_Card *card : serverrules::permanentsOf(player)) {
                const rules::CardFacts facts = copyFactsOf(ctx, card, player == ctx.caster, ctx.sourcePermanent);
                if (selector.matches(facts) == rules::Match::Yes && !cards.contains(card)) {
                    cards.append(card);
                }
            }
        }
        return planCopiesOfCards(spec, ctx, out, cards, false);
    }
    QList<EffectTarget> named;
    if (const QString reason = definedresolver::resolveCards(defined, ctx, zone, named); !reason.isEmpty()) {
        return reason;
    }
    for (const EffectTarget &each : named) {
        if (each.card && !cards.contains(each.card)) {
            cards.append(each.card);
        }
    }
    return planCopiesOfCards(spec, ctx, out, cards, zone != QLatin1String(ZoneNames::TABLE));
}

/// A `Defined$` subject the shared card resolver names for the copy: the host of the source's attachment
/// (`Enchanted`, a battlefield permanent) or the cards a cost exiled (`Exiled` / `ExiledWith`, in exile).
QString planDefinedSubjectCopy(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    const rules::DefinedSpec defined = rules::DefinedSpec::parse(spec.defined);
    const QString zone = defined.kind == rules::DefinedSpec::ExiledWith ? QString::fromLatin1(ZoneNames::EXILE)
                                                                        : QString::fromLatin1(ZoneNames::TABLE);
    QList<EffectTarget> named;
    // A sacrificed card left the battlefield for a public zone (a graveyard, usually), so it is read wherever it is.
    const QString reason = defined.kind == rules::DefinedSpec::Sacrificed
                               ? definedresolver::resolveCardsAnywhere(defined, ctx, named)
                               : definedresolver::resolveCards(defined, ctx, zone, named);
    if (!reason.isEmpty()) {
        return reason;
    }
    QList<Server_Card *> cards;
    for (const EffectTarget &each : named) {
        if (each.card && !cards.contains(each.card)) {
            cards.append(each.card);
        }
    }
    // A cost-exiled or sacrificed card is in a public zone (exile, graveyard), which planCopiesOfCards reads as a
    // remembered card; the attachment host is on the battlefield.
    return planCopiesOfCards(spec, ctx, out, cards,
                             defined.kind == rules::DefinedSpec::ExiledWith ||
                                 defined.kind == rules::DefinedSpec::Sacrificed);
}

QString planRememberedCopy(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    if (!ctx.remembered || !ctx.remembered->produced || !ctx.remembered->pendingTokenGroups.isEmpty()) {
        return QStringLiteral("the server doesn't know which cards were remembered; copy them by hand");
    }
    return planCopiesOfCards(spec, ctx, out, ctx.remembered->cards, true);
}

/// Defined$ Imprinted: one copy of each card an earlier link of this resolve imprinted (a RepeatEach pass
/// imprints its subject), wherever the card is now.
QString planImprintedCopy(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    QList<EffectTarget> named;
    if (const QString reason =
            definedresolver::resolveCardsAnywhere(rules::DefinedSpec::parse(spec.defined), ctx, named);
        !reason.isEmpty()) {
        return reason;
    }
    QList<Server_Card *> cards;
    for (const EffectTarget &each : named) {
        if (each.card && !cards.contains(each.card)) {
            cards.append(each.card);
        }
    }
    return planCopiesOfCards(spec, ctx, out, cards, true);
}

QString planCopiesOfCards(const rules::CopySpec &spec,
                          const EffectPlanContext &ctx,
                          EffectPlan &out,
                          const QList<Server_Card *> &cards,
                          bool remembered)
{
    if (cards.isEmpty()) {
        return {}; // nothing matched / remembered: no copies
    }
    // The copies' creator (`Controller$`): the caster unless the link names one player (the target's controller,
    // a remembered card's controller, ...).
    QList<Server_Player *> controllers;
    if (const QString reason = resolveCopyControllers(spec, ctx, controllers); !reason.isEmpty()) {
        return reason;
    }
    if (controllers.size() != 1) {
        // Several creators ("each player other than its controller creates a token that's a copy of it", Fractured
        // Identity): plan each player's own token set, so each reads their own replacements and owns their tokens.
        for (Server_Player *controller : std::as_const(controllers)) {
            rules::CopySpec one = spec;
            one.controller = QStringLiteral("You");
            EffectPlanContext playerCtx = ctx;
            playerCtx.caster = controller;
            if (const QString reason = planCopiesOfCards(one, playerCtx, out, cards, remembered); !reason.isEmpty()) {
                return reason;
            }
        }
        return {};
    }
    Server_Player *const controller = controllers.first();
    // `TokenAttacking$ True`: every token enters attacking the same defender, chosen once.
    int attackPlayer = -1;
    int attackCard = -1;
    if (spec.attacking) {
        bool pending = false;
        if (const QString reason = chooseTokenDefender(ctx, controller, spec, attackPlayer, attackCard, pending);
            !reason.isEmpty()) {
            return reason;
        }
        if (pending) {
            return {}; // the resolver reports the question
        }
    }
    struct Planned
    {
        QString name;
        QString providerId;
        QString color;
        QString pt;
        int numCopies;
        int row;
        QString note;
        CardRulesState::CopyMods mods;
        /// `TokenBlocking$`: the attacker this card's tokens block, or -1.
        int blockPlayerId = -1;
        int blockCardId = -1;
        QString tokenScript; ///< the copied permanent is a token made from this token script
        QString copyOf;      ///< ... or a token copy of this card
    };
    QList<Planned> planned;
    int total = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
    const CardRulesState::CopyMods newMods = modsOf(spec);
    for (Server_Card *card : cards) {
        // A card that is leaving the battlefield is copied from the copiable values it had as it last existed there
        // (CR 608.2h): it is still on the battlefield while planning, so snapshot it now rather than skip it.
        CopyOrigin origin;
        const QString zone = card->getZone() ? card->getZone()->getName() : QString();
        const bool onTable = zone == QLatin1String(ZoneNames::TABLE);
        const QString reason =
            onTable ? copyOriginBlock(*ctx.library, card, origin) : publicZoneCopyOrigin(*ctx.library, card, origin);
        if (!reason.isEmpty()) {
            return reason;
        }
        const CardRulesState::CopyMods mods = mergeCopyMods(origin.mods, newMods);
        rules::CardFacts copyFacts = serverrules::factsOf(*ctx.library, card, true);
        applyMods(copyFacts, newMods);
        copyFacts.youControl = true;
        copyFacts.tokenKnown = true;
        copyFacts.isToken = true;
        copyFacts.tapped = spec.tapped;
        const rules::CardFace *face = serverrules::printedFaceOf(*ctx.library, card);
        if (ptNeedsPrintedBase(face, mods)) {
            return QStringLiteral("%1 has no printed power and toughness to replace; copy it by hand")
                .arg(nameOf(card));
        }
        const QString pt = copyPt(face, mods);
        const QString note =
            mods.isEmpty() ? QString() : annotationWithCopy(QString(), copyNoteText(origin.name, mods));
        int numCopies = spec.numCopies;
        QString why;
        if (!effectsupport::replacedTokenCount(*ctx.library, ctx.players, controller, copyFacts, spec.numCopies,
                                               &numCopies, &why)) {
            return why;
        }
        total += numCopies;
        if (total > effectsupport::MAX_TOKENS_PER_RESOLVE) {
            return QStringLiteral(
                       "this action would create more than %1 tokens, which exceeds the %1-token cap and must be "
                       "resolved manually")
                .arg(effectsupport::MAX_TOKENS_PER_RESOLVE);
        }
        int blockPlayerId = -1;
        int blockCardId = -1;
        if (spec.blocking) {
            // `TokenBlocking$ Imprinted` (Mirror Match): the blocked card is the imprinted one, the card this copy
            // is of. Read its attack now; a card that is no longer attacking can't be blocked by the token.
            Server_Player *cardController =
                card->getZone() ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
            const CombatAttack *attack =
                cardController && ctx.game
                    ? ctx.game->getCombat().findAttack(cardController->getPlayerId(), card->getId())
                    : nullptr;
            if (!attack) {
                return QStringLiteral("%1 is no longer attacking; the token can't block it").arg(nameOf(card));
            }
            blockPlayerId = attack->attackerPlayerId;
            blockCardId = attack->attackerCardId;
        }
        if (onTable && isScriptTokenSource(card) && mods.isEmpty() && card->getActiveFace().isEmpty()) {
            const rules::TokenAppearance look = rules::tokenAppearance(*face);
            planned.append({origin.name, QString(), card->getColor(), look.pt, numCopies, look.row, look.annotation,
                            CardRulesState::CopyMods(), blockPlayerId, blockCardId, card->getTokenScript(), QString()});
        } else {
            planned.append({origin.name, card->getProviderId(), card->getColor(), pt, numCopies,
                            rules::tableGridRow(copyFacts.types), note, mods, blockPlayerId, blockCardId, QString(),
                            origin.copyOf});
        }
    }
    for (const Planned &p : planned) {
        auto effect = std::make_shared<CopyTokensEffect>(controller, p.name, p.providerId, p.color, p.pt, p.numCopies,
                                                         spec.tapped, p.row, p.tokenScript, p.copyOf, p.note, p.mods);
        if (attackPlayer >= 0) {
            effect->armAttack(ctx.game, attackPlayer, attackCard);
        }
        if (p.blockPlayerId >= 0) {
            effect->armBlock(ctx.game, p.blockPlayerId, p.blockCardId);
        }
        appendTokens(spec, ctx, out, effect);
    }
    if (ctx.tokensPlanned) {
        *ctx.tokensPlanned = total;
    }
    return {};
}

/// `Choices$ <selector>` (CopyPermanent): the caster picks one matching battlefield permanent and one token copy of it
/// is made for the caster. Nothing matching is a refusal (the effect has nothing to copy).
QString planChoicesCopy(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    QList<Server_Card *> candidates;
    for (Server_Player *player : ctx.players) {
        for (Server_Card *card : serverrules::permanentsOf(player)) {
            const rules::CardFacts facts = copyFactsOf(ctx, card, player == ctx.caster, ctx.sourcePermanent);
            const rules::Match match = spec.choicesSelector.matches(facts);
            if (match == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 matches; copy it by hand").arg(nameOf(card));
            }
            if (match == rules::Match::Yes && canCopyOrigin(*ctx.library, card)) {
                candidates.append(card);
            }
        }
    }
    if (candidates.isEmpty()) {
        return QStringLiteral("there is nothing the server can copy; copy it by hand");
    }
    PromptSpec prompt;
    prompt.kind = PromptSpec::PickCards;
    prompt.min = spec.optional ? 0 : 1;
    prompt.max = 1;
    prompt.text = QStringLiteral("Choose a permanent to copy");
    for (const Server_Card *card : candidates) {
        PromptOption o;
        o.key = effectsupport::cardOptionKey(card);
        o.label = card->getName();
        o.playerId = card->getZone()->getPlayer()->getPlayerId();
        o.zoneName = ZoneNames::TABLE;
        o.cardId = card->getId();
        prompt.options.append(o);
    }
    QStringList keys;
    if (!ctx.ask(prompt, keys)) {
        return {};
    }
    if (keys.isEmpty()) {
        return {}; // "you may": declined
    }
    Server_Card *copied = nullptr;
    for (Server_Card *card : candidates) {
        if (keys.first() == effectsupport::cardOptionKey(card)) {
            copied = card;
        }
    }
    if (!copied) {
        return QStringLiteral("the chosen permanent can no longer be copied; copy it by hand");
    }
    return planCopiesOfCards(spec, ctx, out, {copied}, false);
}

/// `Defined$ TriggeredSpellAbilityTargets | Choices$ <selector>` (CopyPermanent): the caster picks one of the
/// triggering spell's targets that the selector matches (and the server can copy); one token copy of it is made.
/// A single match is taken without asking unless the pick is optional.
QString planChoicesAmongDefinedCopy(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    QList<EffectTarget> named;
    if (const QString reason =
            definedresolver::resolveCards(rules::DefinedSpec::parse(spec.defined), ctx, ZoneNames::TABLE, named);
        !reason.isEmpty()) {
        return reason;
    }
    const auto refuse = [&](const QString &why) {
        gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), ctx.spell ? nameOf(ctx.spell) : QString(),
                               {}, QStringLiteral("CopyPermanent"), why, QStringLiteral("resolve"));
        return why;
    };
    QList<Server_Card *> candidates;
    for (const EffectTarget &each : named) {
        Server_Card *card = each.card;
        if (!card) {
            return refuse(QStringLiteral("a target of the triggering spell can't be found; copy it by hand"));
        }
        if (candidates.contains(card)) {
            continue;
        }
        if (!card->getZone() || !card->getZone()->getPlayer()) {
            CopyOrigin origin;
            return refuse(copyOriginBlock(*ctx.library, card, origin)); // not on a battlefield: no facts
        }
        const bool mine = card->getZone()->getPlayer() == ctx.caster;
        const rules::CardFacts facts = copyFactsOf(ctx, card, mine, ctx.sourcePermanent);
        const rules::Match match = spec.choicesSelector.matches(facts);
        if (match == rules::Match::Unknown) {
            return refuse(QStringLiteral("can't tell whether %1 matches; copy it by hand").arg(nameOf(card)));
        }
        if (match != rules::Match::Yes) {
            continue; // the selector rejects it, so whether it could be copied does not matter
        }
        // A matching target that left the battlefield (or is face-down, prototyped, script-less...) is not copied from
        // here: refuse instead of silently narrowing the choice.
        CopyOrigin origin;
        if (const QString block = copyOriginBlock(*ctx.library, card, origin); !block.isEmpty()) {
            return refuse(block);
        }
        candidates.append(card);
    }
    if (candidates.isEmpty()) {
        return {}; // nothing to choose from: no copy
    }
    Server_Card *copied = candidates.first();
    if (candidates.size() > 1 || spec.optional) {
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.min = spec.optional ? 0 : 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Choose a permanent to copy");
        for (const Server_Card *card : candidates) {
            PromptOption o;
            o.key = QStringLiteral("c%1").arg(card->getId());
            o.label = card->getName();
            o.playerId = card->getZone()->getPlayer()->getPlayerId();
            o.zoneName = ZoneNames::TABLE;
            o.cardId = card->getId();
            prompt.options.append(o);
        }
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            return {};
        }
        if (keys.isEmpty()) {
            if (spec.optional) {
                return {}; // "you may": declined
            }
            return refuse(QStringLiteral("no permanent was chosen to copy; copy it by hand"));
        }
        copied = nullptr;
        for (Server_Card *card : candidates) {
            if (keys.first() == QStringLiteral("c%1").arg(card->getId())) {
                copied = card;
            }
        }
        if (!copied) {
            return QStringLiteral("the chosen permanent can no longer be copied; copy it by hand");
        }
    }
    return planCopiesOfCards(spec, ctx, out, {copied}, false);
}

/// `CloneTarget$ Remembered` / `Imprinted`: see namesFramedBecomer. Both cards are checked before anything changes.
QString planFramedBecomer(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    const QString subject = spec.cloneTarget;
    if (subject == QLatin1String("Remembered") &&
        (!ctx.remembered || !ctx.remembered->produced || !ctx.remembered->pendingTokenGroups.isEmpty())) {
        return QStringLiteral("the server doesn't know which card was remembered; copy it by hand");
    }
    QList<EffectTarget> found;
    for (const QString &zone : {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE}) {
        QList<EffectTarget> here;
        if (!definedresolver::resolveCards(rules::DefinedSpec::parse(subject), ctx, zone, here).isEmpty()) {
            continue;
        }
        found.append(here);
    }
    if (found.isEmpty()) {
        return {}; // nothing named: nothing becomes a copy
    }
    if (found.size() > 1) {
        return QStringLiteral("this Clone names more than one card to change; copy it by hand");
    }
    Server_Card *const becomer = found.first().card;
    if (const QString reason = becomeCopyBlock(becomer, spec, ctx.caster); !reason.isEmpty()) {
        return reason;
    }
    Server_Card *copied = nullptr;
    bool lastKnown = false;
    bool checked = false;
    // The "you may" of an `Optional$` link is the caster's, asked once by the resolver before the link is planned; the
    // source permanent (often none, for a spell) is not the card that becomes the copy, so no second prompt here.
    if (const QString reason =
            planCloneDefinedSource(spec, ctx, ctx.sourcePermanent, copied, lastKnown, checked, false);
        !reason.isEmpty()) {
        return reason;
    }
    if (!copied) {
        return {};
    }
    if (ctx.isLeaving && ctx.isLeaving(becomer)) {
        return QStringLiteral("%1 is leaving the battlefield; copy by hand").arg(nameOf(becomer));
    }
    return makeCloneEffect(*ctx.library, becomer, copied, lastKnown, spec, ctx.caster, out);
}

/// `Choices$` (Clone) with nothing the server can copy for @p becomer. "You may have it become a copy": with no legal
/// choice the copy doesn't happen and the rest of the chain goes on. @p blocked: a permanent matches (or may), but the
/// server can't copy it; then the player is asked, and only a yes is refused. Without `Optional$` it is refused.
QString
planNothingToCopy(const rules::CopySpec &spec, const EffectPlanContext &ctx, const Server_Card *becomer, bool blocked)
{
    if (spec.optional) {
        if (!blocked) {
            return {};
        }
        PromptSpec may;
        may.kind = PromptSpec::Confirm;
        may.responderId = ctx.caster ? ctx.caster->getPlayerId() : -1;
        may.text =
            QStringLiteral("Do you want %1 to become a copy of %2?")
                .arg(nameOf(becomer), spec.choiceZone == QLatin1String("Exile") ? QStringLiteral("a card in exile")
                                                                                : QStringLiteral("another permanent"));
        may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")}, {QStringLiteral("no"), QStringLiteral("No")}};
        QStringList keys;
        if (!ctx.ask(may, keys) || keys.value(0) != QLatin1String("yes")) {
            return {}; // asked (the resolver plans again with the answer) or declined
        }
    }
    return QStringLiteral("there is nothing the server can copy for %1; copy by hand").arg(nameOf(becomer));
}

/// `ChoiceZone$ Exile` (Clone): the cards in exile that `Choices$` names and the server can copy, for the source's own
/// pick. `ExiledWithSource` reads the source's exiled-with records (the shared reader), so a source that exiles by a
/// route the server doesn't record is refused rather than guessed. @p blocked: a card the selector could not judge.
QString exileCloneCandidates(const rules::CopySpec &spec,
                             const EffectPlanContext &ctx,
                             Server_Card *source,
                             QList<Server_Card *> &candidates,
                             bool &blocked)
{
    const bool readsExiledWithSource = spec.choices.contains(QLatin1String("ExiledWithSource"));
    QSet<const Server_Card *> exiledWithSource;
    if (readsExiledWithSource) {
        if (const QString reason = effecthandlers::exiledWithSourceCards(ctx, exiledWithSource, true);
            !reason.isEmpty()) {
            return reason;
        }
    }
    for (Server_Player *player : ctx.players) {
        Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE);
        for (Server_Card *card : exile ? exile->getCards() : QList<Server_Card *>()) {
            if (!serverrules::exists(card)) {
                continue;
            }
            rules::CardFacts facts = copyFactsOf(ctx, card, player == ctx.caster, source);
            facts.offBattlefield = true; // `Permanent` must not match an exiled card
            facts.ownerKnown = true;     // an exile zone holds its owner's cards
            facts.exiledWithSourceKnown = readsExiledWithSource;
            facts.exiledWithSource = exiledWithSource.contains(card);
            const rules::Match match = spec.choicesSelector.matches(facts);
            CopyOrigin origin;
            if (match == rules::Match::Yes && publicZoneCopyOrigin(*ctx.library, card, origin).isEmpty()) {
                candidates.append(card);
            } else if (match != rules::Match::No) {
                blocked = true;
            }
        }
    }
    return {};
}

/// `CloneTarget$ Targeted` (Clone): who becomes a copy of what, on top of the `Duration$` forms the
/// CloneEffect already applies. Every permanent is checked before any changes, so a refusal changes nothing.
QString planCloneTarget(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
        return QStringLiteral("this effect needs a permanent as its target");
    }
    Server_Card *const becomer = ctx.targetCard; // the permanent that becomes the copy
    Server_Card *copied = nullptr;
    if (const QString reason = becomeCopyBlock(becomer, spec, ctx.caster); !reason.isEmpty()) {
        return reason;
    }
    if (spec.choices.isEmpty() && !spec.defined.isEmpty()) {
        // `Defined$` names the card being copied while this link's own target is the permanent that becomes it
        // (`CloneTarget$ ThisTargetedCard`): the same reader the untargeted Clone uses resolves it.
        bool lastKnown = false;
        bool checked = false;
        if (const QString reason = planCloneDefinedSource(spec, ctx, ctx.sourcePermanent, copied, lastKnown, checked);
            !reason.isEmpty()) {
            return reason;
        }
        if (!copied) {
            return {}; // nothing named, or an optional "you may" declined: nothing is copied
        }
        if (ctx.isLeaving && ctx.isLeaving(becomer)) {
            return QStringLiteral("%1 is leaving the battlefield; copy by hand").arg(nameOf(becomer));
        }
        return makeCloneEffect(*ctx.library, becomer, copied, lastKnown, spec, ctx.caster, out);
    }
    // The copied permanent is picked from `Choices$` (Forge offers every matching permanent, including the target
    // itself: choosing it changes nothing).
    QList<Server_Card *> candidates;
    bool blocked = false;
    for (Server_Player *player : ctx.players) {
        for (Server_Card *card : serverrules::permanentsOf(player)) {
            const rules::CardFacts facts = copyFactsOf(ctx, card, player == ctx.caster, ctx.sourcePermanent);
            const rules::Match match = spec.choicesSelector.matches(facts);
            if (match == rules::Match::Yes && canCopyOrigin(*ctx.library, card)) {
                candidates.append(card);
            } else if (match != rules::Match::No) {
                blocked = true;
            }
        }
    }
    if (candidates.isEmpty()) {
        return planNothingToCopy(spec, ctx, becomer, blocked);
    }
    if (candidates.size() == 1 && !spec.optional) {
        copied = candidates.first(); // only one legal pick: no question needed
    } else {
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.min = spec.optional ? 0 : 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Choose a permanent for %1 to copy").arg(nameOf(becomer));
        for (const Server_Card *card : candidates) {
            PromptOption o;
            o.key = effectsupport::cardOptionKey(card);
            o.label = card->getName();
            o.playerId = card->getZone()->getPlayer()->getPlayerId();
            o.zoneName = ZoneNames::TABLE;
            o.cardId = card->getId();
            prompt.options.append(o);
        }
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            // ask() false means the prompt is open and the answer comes later (the plan is replanned then), as at the
            // other PickCards sites in this file. It is neither a refusal nor a decline, so nothing is recorded or
            // planned.
            return {};
        }
        if (keys.isEmpty()) {
            if (spec.optional) {
                return {}; // "you may": declined
            }
            return QStringLiteral("no permanent was chosen for %1 to copy; copy by hand").arg(nameOf(becomer));
        }
        for (Server_Card *card : candidates) {
            if (keys.first() == effectsupport::cardOptionKey(card)) {
                copied = card;
            }
        }
        if (!copied) {
            return QStringLiteral("the chosen permanent can no longer be copied; copy by hand");
        }
    }
    if (ctx.isLeaving && ctx.isLeaving(becomer)) {
        return QStringLiteral("%1 is leaving the battlefield; copy by hand").arg(nameOf(becomer));
    }
    if (copied == becomer) {
        return {}; // a permanent that becomes a copy of itself changes nothing
    }
    return makeCloneEffect(*ctx.library, becomer, copied, false, spec, ctx.caster, out);
}

/// `CloneTarget$ ParentTarget` and `CloneTarget$ Valid <selector>` (Clone): this link's own target is what is copied;
/// the permanents that become the copy are the earlier link's targets, or every permanent the selector names (the
/// target itself, which has nothing to become, is left out). Every permanent is checked before any changes, so a
/// refusal changes nothing.
QString planCloneOfTarget(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
        return QStringLiteral("this effect needs a permanent as its target");
    }
    Server_Card *const copied = ctx.targetCard;
    CopyOrigin copiedOrigin;
    if (const QString reason = copyOriginBlock(*ctx.library, copied, copiedOrigin); !reason.isEmpty()) {
        return reason;
    }
    QList<Server_Card *> becomers;
    if (spec.cloneTarget == QLatin1String("ParentTarget")) {
        if (ctx.parentTargets.isEmpty()) {
            return QStringLiteral("this effect needs a permanent as its target");
        }
        for (const EffectTarget &parent : ctx.parentTargets) {
            if (!parent.card || !parent.card->getZone() || parent.card->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the permanent that becomes a copy is not on the battlefield; copy it by hand");
            }
            if (parent.card == copied) {
                if (spec.targetUnique) {
                    return QStringLiteral("%1 is both targets; it needs two different permanents").arg(nameOf(copied));
                }
                continue; // a permanent that becomes a copy of itself changes nothing
            }
            becomers.append(parent.card);
        }
    } else if (namesTriggeredBecomer(spec)) {
        // The trigger's event object (the host an Aura or Equipment attached to) becomes the copy.
        QList<EffectTarget> named;
        if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(spec.cloneTarget), ctx,
                                                                 ZoneNames::TABLE, named);
            !reason.isEmpty()) {
            // CR 611.2b: a copy that lasts while the source stays does nothing when the event's permanent already left.
            const bool whileSource = spec.duration == rules::CopySpec::Duration::UntilUnattached ||
                                     spec.duration == rules::CopySpec::Duration::UntilHostLeavesPlay;
            return whileSource ? QString() : reason;
        }
        for (const EffectTarget &one : named) {
            if (one.card == copied) {
                continue; // a permanent that becomes a copy of itself changes nothing
            }
            if (one.card) {
                becomers.append(one.card);
            }
        }
    } else {
        for (Server_Player *player : ctx.players) {
            for (Server_Card *card : serverrules::permanentsOf(player)) {
                if (card == copied) {
                    continue;
                }
                const rules::CardFacts facts = copyFactsOf(ctx, card, player == ctx.caster, ctx.sourcePermanent);
                const rules::Match match = spec.cloneTargetSelector.matches(facts);
                if (match == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 becomes a copy; copy by hand").arg(nameOf(card));
                }
                if (match == rules::Match::Yes) {
                    becomers.append(card);
                }
            }
        }
    }
    for (Server_Card *becomer : becomers) {
        if (const QString reason = becomeCopyBlock(becomer, spec, ctx.caster); !reason.isEmpty()) {
            return reason;
        }
        if (ctx.isLeaving && ctx.isLeaving(becomer)) {
            return QStringLiteral("%1 is leaving the battlefield; copy by hand").arg(nameOf(becomer));
        }
    }
    if (spec.optional && !becomers.isEmpty()) {
        // "You may have them become copies": one yes/no for the whole set, like the single-permanent forms.
        PromptSpec may;
        may.kind = PromptSpec::Confirm;
        may.responderId = ctx.caster ? ctx.caster->getPlayerId() : -1;
        may.text = QStringLiteral("Do you want %1 to become a copy of %2?")
                       .arg(becomers.size() == 1 ? nameOf(becomers.first())
                                                 : QStringLiteral("each of %1 permanents").arg(becomers.size()),
                            nameOf(copied));
        may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")}, {QStringLiteral("no"), QStringLiteral("No")}};
        QStringList keys;
        if (!ctx.ask(may, keys) || keys.value(0) != QLatin1String("yes")) {
            return {}; // asked (the resolver plans again with the answer) or declined
        }
    }
    for (Server_Card *becomer : becomers) {
        if (const QString reason = makeCloneEffect(*ctx.library, becomer, copied, false, spec, ctx.caster, out);
            !reason.isEmpty()) {
            return reason;
        }
    }
    return {};
}

/// `Choices$` + `CloneTarget$ Valid <selector>` (Clone, no target): the caster picks a permanent (`ChoiceOptional$`
/// lets them decline) and every permanent the selector names, but the pick (CR 707.2), becomes a copy of it. Every
/// permanent is checked before any changes, so a refusal changes nothing.
QString planChosenCloneOntoAll(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    QList<Server_Card *> candidates;
    for (Server_Player *player : ctx.players) {
        for (Server_Card *card : serverrules::permanentsOf(player)) {
            const rules::CardFacts facts = copyFactsOf(ctx, card, player == ctx.caster, ctx.sourcePermanent);
            if (spec.choicesSelector.matches(facts) == rules::Match::Yes && canCopyOrigin(*ctx.library, card)) {
                candidates.append(card);
            }
        }
    }
    if (candidates.isEmpty()) {
        if (spec.choiceOptional || spec.optional) {
            return {};
        }
        return QStringLiteral("there is nothing the server can copy; copy by hand");
    }
    PromptSpec prompt;
    prompt.kind = PromptSpec::PickCards;
    prompt.min = (spec.choiceOptional || spec.optional) ? 0 : 1;
    prompt.max = 1;
    prompt.text = QStringLiteral("Choose a permanent for the others to copy");
    for (const Server_Card *card : candidates) {
        PromptOption o;
        o.key = effectsupport::cardOptionKey(card);
        o.label = card->getName();
        o.playerId = card->getZone()->getPlayer()->getPlayerId();
        o.zoneName = ZoneNames::TABLE;
        o.cardId = card->getId();
        prompt.options.append(o);
    }
    QStringList keys;
    if (!ctx.ask(prompt, keys)) {
        return {}; // the prompt is open; the plan is made again with the answer
    }
    if (keys.isEmpty()) {
        if (spec.choiceOptional || spec.optional) {
            return {}; // declined: nothing changes
        }
        return QStringLiteral("no permanent was chosen to copy; copy by hand");
    }
    Server_Card *copied = nullptr;
    for (Server_Card *card : candidates) {
        if (keys.first() == effectsupport::cardOptionKey(card)) {
            copied = card;
        }
    }
    if (!copied) {
        return QStringLiteral("the chosen permanent can no longer be copied; copy by hand");
    }
    QList<Server_Card *> becomers;
    for (Server_Player *player : ctx.players) {
        for (Server_Card *card : serverrules::permanentsOf(player)) {
            if (card == copied) {
                continue; // a permanent that becomes a copy of itself changes nothing
            }
            const rules::CardFacts facts = copyFactsOf(ctx, card, player == ctx.caster, ctx.sourcePermanent);
            const rules::Match match = spec.cloneTargetSelector.matches(facts);
            if (match == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 becomes a copy; copy by hand").arg(nameOf(card));
            }
            if (match == rules::Match::Yes) {
                becomers.append(card);
            }
        }
    }
    for (Server_Card *becomer : becomers) {
        if (const QString reason = becomeCopyBlock(becomer, spec, ctx.caster); !reason.isEmpty()) {
            return reason;
        }
        if (ctx.isLeaving && ctx.isLeaving(becomer)) {
            return QStringLiteral("%1 is leaving the battlefield; copy by hand").arg(nameOf(becomer));
        }
    }
    for (Server_Card *becomer : becomers) {
        if (const QString reason = makeCloneEffect(*ctx.library, becomer, copied, false, spec, ctx.caster, out);
            !reason.isEmpty()) {
            return reason;
        }
    }
    return {};
}

/// `CloneZone$ Battlefield` beside `Defined$ Self`: the permanents `CloneTarget$` names (the earlier link's targets,
/// or the permanent the trigger's damage went to) become copies of the source. One that has left the battlefield, or
/// is a new object since the damage (CR 400.7), is skipped: CloneZone$ says nothing happens to it.
QString planCloneOntoNamed(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    Server_Card *const source = ctx.sourcePermanent;
    const auto refuse = [&](const QString &reason) {
        gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), source ? nameOf(source) : QString(), {},
                               QStringLiteral("Clone"), reason, QStringLiteral("resolve"));
        return reason;
    };
    QList<Server_Card *> named;
    if (spec.cloneTarget == QLatin1String("ParentTarget")) {
        if (ctx.parentTargets.isEmpty()) {
            return refuse(QStringLiteral("this effect needs a permanent as its target"));
        }
        for (const EffectTarget &parent : ctx.parentTargets) {
            named.append(parent.card);
        }
    } else if (ctx.spell && ctx.spell->isOfferedTrigger()) {
        named.append(ctx.spell->getOfferedEvent().damagedCardPtr()); // null once it has moved
    } else {
        return refuse(QStringLiteral("there is no damaged permanent here; copy it by hand"));
    }
    QList<Server_Card *> becomers;
    for (Server_Card *card : std::as_const(named)) {
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        // A permanent that becomes a copy of itself changes nothing.
        if (zone && zone->getName() == ZoneNames::TABLE && card != source && !becomers.contains(card)) {
            becomers.append(card);
        }
    }
    if (becomers.isEmpty()) {
        return {};
    }
    Server_Card *copied = nullptr;
    bool lastKnown = false;
    bool checked = false;
    if (const QString reason = planCloneDefinedSource(spec, ctx, source, copied, lastKnown, checked);
        !reason.isEmpty()) {
        return reason;
    }
    if (!copied) {
        return {};
    }
    // Every permanent is checked before any changes, so a refusal changes nothing.
    for (Server_Card *becomer : std::as_const(becomers)) {
        if (const QString reason = becomeCopyBlock(becomer, spec, ctx.caster); !reason.isEmpty()) {
            return refuse(reason);
        }
        if (ctx.isLeaving && ctx.isLeaving(becomer)) {
            return refuse(QStringLiteral("%1 is leaving the battlefield; copy by hand").arg(nameOf(becomer)));
        }
    }
    for (Server_Card *becomer : std::as_const(becomers)) {
        if (const QString reason = makeCloneEffect(*ctx.library, becomer, copied, lastKnown, spec, ctx.caster, out);
            !reason.isEmpty()) {
            return refuse(reason);
        }
    }
    return {};
}

/// `DefinedName$ <card name>`: tokens that are copies of the named card (CR 111.2), from its own script. Nothing is
/// copied from a permanent, so no copy exceptions and no attacking tokens; the card must be in the script library.
QString planNamedCopy(const rules::CopySpec &spec, const EffectPlanContext &ctx, EffectPlan &out)
{
    rules::CardScriptLibrary::Lookup found;
    if (ctx.library) {
        found = ctx.library->find(spec.definedName);
    }
    const rules::CardFace *face = (found.script && found.face >= 0 && found.face < found.script->faces.size())
                                      ? &found.script->faces.at(found.face)
                                      : nullptr;
    if (!face || face->name.isEmpty() || !face->copyFaceFrom.isEmpty() || face->types.isEmpty()) {
        return QStringLiteral("the server has no script for %1; create the token by hand").arg(spec.definedName);
    }
    QList<Server_Player *> controllers;
    if (const QString reason = resolveCopyControllers(spec, ctx, controllers); !reason.isEmpty()) {
        return reason;
    }
    rules::CardFacts facts;
    facts.typesKnown = true;
    facts.types = face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    facts.colorsKnown = rules::faceColors(face->colors, face->manaCost, facts.colors);
    if (rules::keywordsHaveDevoid(face->keywords)) {
        facts.colorsKnown = true;
        facts.colors.clear();
    }
    facts.keywordsKnown = true;
    facts.keywords = face->keywords;
    facts.youControl = true;
    facts.tokenKnown = true;
    facts.isToken = true;
    facts.tapped = spec.tapped;
    int p = 0;
    int t = 0;
    const QString pt = rules::parsePT(face->pt, p, t) ? face->pt : QString();
    if (!pt.isEmpty()) {
        facts.powerKnown = true;
        facts.power = p;
        facts.toughness = t;
    }
    for (Server_Player *controller : controllers) {
        int numCopies = spec.numCopies;
        QString why;
        if (!effectsupport::replacedTokenCount(*ctx.library, ctx.players, controller, facts, spec.numCopies, &numCopies,
                                               &why)) {
            return why;
        }
        const int already = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
        if (already + numCopies > effectsupport::MAX_TOKENS_PER_RESOLVE) {
            return QStringLiteral(
                       "this action would create more than %1 tokens, which exceeds the %1-token cap and must be "
                       "resolved manually")
                .arg(effectsupport::MAX_TOKENS_PER_RESOLVE);
        }
        if (ctx.tokensPlanned) {
            *ctx.tokensPlanned = already + numCopies;
        }
        appendTokens(spec, ctx, out,
                     std::make_shared<CopyTokensEffect>(controller, face->name, QString(), QString(), pt, numCopies,
                                                        spec.tapped, rules::tableGridRow(facts.types)));
    }
    return {};
}

class CopyHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("CopyPermanent"), QStringLiteral("Clone")};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    /// TGTZONE: `TgtZone$ Graveyard|Exile[|Battlefield]` picks the copied target in those zones instead of only on a
    /// battlefield (a Clone's target card in a graveyard, a CopyPermanent's token copy of one).
    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        return copyTargetZones(link);
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const qsizetype before = out.effects.size();
        QString reason = planLink(link, ctx, out);
        if (reason.isEmpty()) {
            reason = tieSourceCopies(ctx, out, before);
        }
        const bool rememberTokens = link.param(QStringLiteral("RememberTokens")).trimmed() == QLatin1String("True");
        const bool imprintTokens = link.param(QStringLiteral("ImprintTokens")).trimmed() == QLatin1String("True");
        if (!reason.isEmpty() || (!rememberTokens && !imprintTokens) || !ctx.remembered || !ctx.nextTokenGroup) {
            return reason;
        }
        // Q5b: a later link puts counters on the tokens (CopySpec::tokensReadLater): file them under a token group the
        // later links find, as a Token link's tokens are. With no such link nothing reads them. An ImprintTokens$ link
        // files its group too, so a later Imprinted reader waits for the tokens and sees only this resolve's ones.
        const rules::CardFace *spellFace =
            ctx.spell && ctx.library ? serverrules::printedFaceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        static const QMap<QString, QString> none;
        rules::CopySpec spec;
        if (!rules::CopySpec::parse(link, svars ? *svars : none, spec) ||
            !((rememberTokens && (spec.tokensReadLater || spec.tokensGatedLater)) ||
              (imprintTokens && spec.imprintTokens))) {
            return reason;
        }
        QList<Server_Card *> sources;
        if (spec.tokensGatedLater) {
            // t8-927: the tokens copy the target's types; a later gate on them reads the target.
            for (const EffectTarget &target : ctx.targets) {
                sources.append(target.card);
            }
            if (sources.isEmpty() && ctx.targetCard) {
                sources.append(ctx.targetCard);
            }
        }
        for (qsizetype i = before; i < out.effects.size(); ++i) {
            if (dynamic_cast<CopyTokensEffect *>(out.effects[i].get()) && out.effects[i]->tokenGroup < 0) {
                out.effects[i]->tokenGroup = (*ctx.nextTokenGroup)++;
                if (spec.imprintTokens) {
                    ctx.remembered->pendingImprintGroups.append(out.effects[i]->tokenGroup);
                }
                if (spec.tokensReadLater || spec.tokensGatedLater) {
                    ctx.remembered->pendingTokenGroups.append(out.effects[i]->tokenGroup);
                }
                if (spec.tokensGatedLater) {
                    ctx.remembered->predictedTokenSources[out.effects[i]->tokenGroup] = sources;
                }
            }
        }
        return reason;
    }

    /// T8-506: a Clone that lasts while its source stays is tied to the ability's source permanent. One saved state
    /// is all a card keeps, so a card that is already a temporary copy stays manual; so does a source that is not on
    /// the battlefield (nothing to stay).
    static QString tieSourceCopies(const EffectPlanContext &ctx, EffectPlan &out, qsizetype from)
    {
        for (qsizetype i = from; i < out.effects.size();) {
            auto *clone = dynamic_cast<CloneEffect *>(out.effects[i].get());
            if (!clone || !clone->lastsWhileSource()) {
                ++i;
                continue;
            }
            const Server_Card *source = ctx.sourcePermanent;
            if (!source) {
                out.effects.resize(from);
                return QStringLiteral("the source of this copy is not known; copy by hand");
            }
            const bool onTable = source->getZone() && source->getZone()->getName() == ZoneNames::TABLE;
            // CR 611.2b: a duration that is already over when the effect resolves makes it do nothing: the source has
            // left the battlefield, or (UntilUnattached) is no longer attached to the permanent that would copy.
            if (!onTable || (clone->untilUnattached() && source->getParentCard() != clone->becomer())) {
                out.effects.erase(out.effects.begin() + i);
                continue;
            }
            if (clone->becomer()->isTempCopy()) {
                out.effects.resize(from);
                return QStringLiteral("%1 is already a temporary copy; copy by hand").arg(nameOf(clone->becomer()));
            }
            clone->tieTo(ctx.sourcePermanent);
            ++i;
        }
        return {};
    }

    QString planLink(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        const rules::CardFace *spellFace =
            ctx.spell && ctx.library ? serverrules::printedFaceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        static const QMap<QString, QString> none;
        rules::CopySpec spec;
        if (!rules::CopySpec::parse(link, svars ? *svars : none, spec) || !spec.isSupported() ||
            spec.api == rules::CopySpec::Api::CopySpellAbility ||
            (spec.duration != rules::CopySpec::Duration::Permanent &&
             !(pumpIsKeywords(spec) && (spec.duration == rules::CopySpec::Duration::EndOfTurn ||
                                        spec.duration == rules::CopySpec::Duration::UntilYourNextTurn)) &&
             !(spec.api == rules::CopySpec::Api::Clone &&
               (spec.duration == rules::CopySpec::Duration::EndOfTurn ||
                spec.duration == rules::CopySpec::Duration::UntilYourNextTurn ||
                spec.duration == rules::CopySpec::Duration::UntilUnattached ||
                spec.duration == rules::CopySpec::Duration::UntilHostLeavesPlay))) ||
            (spec.numCopiesIsExpr && !spec.numCopiesComputable()) || !cloneTargetIsSupported(spec) ||
            (spec.api == rules::CopySpec::Api::Clone &&
             (spec.intoPlayTapped || (!spec.choiceZone.isEmpty() && !spec.picksCopiedCardFromExile()))) ||
            (!spec.pumpKeywords.isEmpty() && !pumpIsKeywords(spec)) ||
            (spec.mustAttackPlayer &&
             (spec.api != rules::CopySpec::Api::CopyPermanent || spec.populate ||
              (spec.mustAttackPlayerId >= 0 && !findLivePlayer(ctx.game, spec.mustAttackPlayerId)))) ||
            ((!spec.definedName.isEmpty() || !spec.validSupportedCopy.isEmpty()) &&
             (spec.attacking || !modsOf(spec).isEmpty() || !spec.pumpKeywords.isEmpty())) ||
            (spec.attacking &&
             (spec.api != rules::CopySpec::Api::CopyPermanent || inheritsTarget(spec) || spec.targetsController() ||
              (!spec.controller.isEmpty() && spec.controller != QLatin1String("You")))) ||
            (spec.api == rules::CopySpec::Api::CopyPermanent && (spec.populate && !modsOf(spec).isEmpty()))) {
            return QStringLiteral("this %1 is done by hand").arg(link.api);
        }
        if (spec.api == rules::CopySpec::Api::Clone &&
            (spec.duration == rules::CopySpec::Duration::UntilUnattached ||
             spec.duration == rules::CopySpec::Duration::UntilHostLeavesPlay) &&
            !ctx.sourcePermanent) {
            return QStringLiteral("the source of this copy is not known; copy by hand");
        }
        if (!spec.withCountersType.isEmpty() && spec.withCountersAmount > 0 && ctx.library) {
            // WithCountersType$: the token copies are not on the board yet, so any counter line the server can't
            // read could apply to them (replacedCounterCount only applies the lines it reads).
            if (const Server_Card *replacer =
                    effectsupport::counterBlocker(*ctx.library, ctx.players,
                                                  effectsupport::CounterPlacement::onNewPermanent(
                                                      nullptr, spec.withCountersType, nullptr, ctx.spell))) {
                return QStringLiteral("%1 changes how counters are put on permanents; copy by hand")
                    .arg(nameOf(replacer));
            }
        }
        if (!spec.grantedSelfSvar.isEmpty()) {
            // GainThisAbility$ on a triggered line: the copy keeps the host's trigger(s) that run this line.
            const rules::CardFace *host = ctx.sourcePermanent && ctx.library
                                              ? serverrules::printedFaceOf(*ctx.library, ctx.sourcePermanent)
                                              : nullptr;
            QStringList triggers;
            if (host) {
                const auto textOf = [](const rules::ScriptAbility &line) {
                    QString text;
                    for (const auto &[key, value] : line.params) {
                        text += QStringLiteral(" | ") + key + QStringLiteral("$ ") + value.trimmed();
                    }
                    return line.kind + QStringLiteral("$ ") + line.api + text;
                };
                for (const rules::ScriptAbility &trigger : host->triggers) {
                    if (trigger.param(QStringLiteral("Execute")).trimmed() == spec.grantedSelfSvar) {
                        triggers.append(QStringLiteral("T:") + textOf(trigger));
                    }
                }
                // Q5a: the line is the sub-ability of one of the host's activated abilities (Dimir Doppelganger).
                for (const rules::ScriptAbility &ability : host->abilities) {
                    if (ability.param(QStringLiteral("SubAbility")).trimmed() == spec.grantedSelfSvar) {
                        triggers.append(textOf(ability));
                    }
                }
            }
            if (triggers.isEmpty()) {
                const QString why =
                    QStringLiteral("the trigger that runs this %1 is not on the source; copy by hand").arg(link.api);
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"),
                                       ctx.sourcePermanent ? nameOf(ctx.sourcePermanent) : QString(), {}, link.api, why,
                                       QStringLiteral("resolve"));
                return why;
            }
            spec.grantedAbility = triggers.join(QLatin1Char('\n')) + QLatin1Char('\n') + spec.grantedAbility;
        }
        // DoesntHaveThisAbility$ / SetLoyalty$: copy-face edits kept with the other granted lines (server_rules_support
        // withGrantedAbility), so the one Copy undo step restores them with the rest of the mods.
        if (!spec.withoutSelfSvar.isEmpty() || spec.setsLoyalty) {
            QStringList edits;
            if (!spec.grantedAbility.isEmpty()) {
                edits.append(spec.grantedAbility);
            }
            if (!spec.withoutSelfSvar.isEmpty()) {
                edits.append(QStringLiteral("Without:") + spec.withoutSelfSvar);
            }
            if (spec.setsLoyalty) {
                edits.append(QStringLiteral("Loyalty:") + QString::number(spec.setLoyalty));
            }
            spec.grantedAbility = edits.join(QLatin1Char('\n'));
        }
        // COPY-ADDED-TRIGGER: the copied card's script has neither an added trigger nor what it runs, so the copy
        // remembers the card that gave it (grantedTriggersOf offers it in that card's name).
        if (spellFace && !spellFace->name.isEmpty() &&
            (spec.grantedAbility.startsWith(QLatin1String("T:")) ||
             spec.grantedAbility.contains(QLatin1String("\nT:")))) {
            spec.grantedAbility += QStringLiteral("\nFrom:") + spellFace->name;
        }
        if (inheritsTarget(spec) && !ctx.targeted) {
            // The earlier link's targets, each copied in turn as if it were this link's only target.
            if (ctx.parentTargets.isEmpty()) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            for (const EffectTarget &parent : ctx.parentTargets) {
                if (!parent.card || !parent.card->getZone() || parent.card->getZone()->getName() != ZoneNames::TABLE) {
                    return QStringLiteral("this effect needs a permanent as its target");
                }
                EffectPlanContext one = ctx;
                one.targeted = true;
                one.targets = {parent};
                one.targetPlayer = nullptr;
                one.targetCard = parent.card;
                one.targetController = parent.controller;
                one.targetedController = parent.controller;
                one.targetedOwner = nullptr;
                one.targetZone = ZoneNames::TABLE;
                if (const QString reason = plan(link, one, out); !reason.isEmpty()) {
                    return reason;
                }
            }
            return {};
        }
        if (ctx.targets.size() > 1 && !spec.validTgts.isEmpty()) {
            if (spec.api != rules::CopySpec::Api::CopyPermanent || spec.targetsController() || spec.attacking) {
                return QStringLiteral("this %1 is done by hand").arg(link.api);
            }
            // The tokens of each target in turn, as if it were the only one: its own number of copies and its own
            // replacements. The cap on tokens counts them together (ctx.tokensPlanned).
            for (const EffectTarget &target : ctx.targets) {
                EffectPlanContext one = ctx;
                one.targets = {target};
                one.targetPlayer = target.player;
                one.targetCard = target.card;
                one.targetController = target.controller;
                one.targetedController = target.controller;
                one.targetedOwner = nullptr; // no form of Controller$ reads it
                if (const QString reason = plan(link, one, out); !reason.isEmpty()) {
                    return reason;
                }
            }
            return {};
        }
        if (spec.numCopiesIsExpr) {
            // COPY-COUNT: worked out once here; every form below reads spec.numCopies.
            int computed = 0;
            if (!effectsupport::amountOf(link, QStringLiteral("NumCopies"), ctx, &computed)) {
                return QStringLiteral("can't work out how many copies to make; copy by hand");
            }
            if (computed > effectsupport::MAX_TOKENS_PER_RESOLVE) {
                return QStringLiteral(
                           "this action would create more than %1 tokens, which exceeds the %1-token cap and must be "
                           "resolved manually")
                    .arg(effectsupport::MAX_TOKENS_PER_RESOLVE);
            }
            if (computed <= 0) {
                return {}; // no copies: nothing happens
            }
            spec.numCopies = computed;
        }
        if (spec.api == rules::CopySpec::Api::CopyPermanent && !spec.validSupportedCopy.isEmpty()) {
            // POOL-COPY: a random card of the scripts whose front face passes the selector; the copy is then the named
            // card's token. The draw is kept on the spell, so a replan or an undo plans the same card again.
            const auto refuse = [&](const QString &reason) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            };
            if (!ctx.spell || !rng || !ctx.library) {
                return refuse(QStringLiteral("the server can't draw a random card here; copy by hand"));
            }
            QHash<QString, int> variables;
            for (const QString &variable : rules::nameFilterVariables(spec.validSupportedCopy)) {
                int amount = 0;
                if (!effectsupport::evalAmount(variable, ctx, &amount)) {
                    return refuse(QStringLiteral("can't work out %1 for the card to copy; copy by hand").arg(variable));
                }
                variables.insert(variable, amount);
            }
            const QStringList pool = rules::randomNameCandidates(*ctx.library, spec.validSupportedCopy, variables);
            if (pool.isEmpty()) {
                return refuse(QStringLiteral("no card matches %1; copy by hand").arg(spec.validSupportedCopy));
            }
            const QString shape = QStringLiteral("pool|") + spec.validSupportedCopy + QLatin1Char('#') +
                                  QString::number(ctx.plannedLinkIndex);
            const int key = -(9000000 + int(qHash(shape) % 900000)); // negative: dice rolls count from 0
            spec.definedName = pool.at(effectsupport::keptRandomPick(ctx.spell, key, int(pool.size())));
            return planNamedCopy(spec, ctx, out);
        }
        if (spec.api == rules::CopySpec::Api::CopyPermanent && !spec.definedName.isEmpty()) {
            return planNamedCopy(spec, ctx, out);
        }
        if (spec.populate) {
            return planPopulate(spec, ctx, out);
        }
        if (spec.api == rules::CopySpec::Api::CopyPermanent && !spec.choices.isEmpty() && spec.validTgts.isEmpty() &&
            spec.defined.isEmpty()) {
            return planChoicesCopy(spec, ctx, out);
        }
        if (spec.api == rules::CopySpec::Api::CopyPermanent && !spec.choices.isEmpty() && spec.validTgts.isEmpty() &&
            rules::DefinedSpec::parse(spec.defined).kind == rules::DefinedSpec::TriggeredSpellAbilityTargets) {
            return planChoicesAmongDefinedCopy(spec, ctx, out);
        }
        if (spec.api == rules::CopySpec::Api::CopyPermanent && spec.defined == QLatin1String("TriggeredCards")) {
            return planTriggeredCardsCopy(spec, ctx, out);
        }
        if (spec.api == rules::CopySpec::Api::CopyPermanent &&
            (spec.defined == QLatin1String("Remembered") || spec.defined == QLatin1String("RememberedLKI"))) {
            // RememberedLKI names the same remembered set: the LKI spelling keeps a card readable after it left.
            return planRememberedCopy(spec, ctx, out);
        }
        if (spec.api == rules::CopySpec::Api::CopyPermanent &&
            (spec.defined == QLatin1String("Imprinted") ||
             spec.defined == QLatin1String("Imprinted.ExiledWithSource"))) {
            return planImprintedCopy(spec, ctx, out);
        }
        if (spec.api == rules::CopySpec::Api::CopyPermanent) {
            // The host of the source's attachment, the cards a cost exiled or sacrificed, or a selector's cards in
            // their zone, read by the shared card resolver.
            const rules::DefinedSpec subject = rules::DefinedSpec::parse(spec.defined);
            if (subject.kind == rules::DefinedSpec::Enchanted || subject.kind == rules::DefinedSpec::Equipped ||
                subject.kind == rules::DefinedSpec::ExiledWith || subject.kind == rules::DefinedSpec::Sacrificed) {
                return planDefinedSubjectCopy(spec, ctx, out);
            }
            if (subject.kind == rules::DefinedSpec::ValidCards || subject.kind == rules::DefinedSpec::ValidGraveyard ||
                subject.kind == rules::DefinedSpec::ValidZone) {
                return planValidCopy(spec, ctx, out);
            }
        }
        if (spec.clonesOntoNamedCard()) {
            return planCloneOntoNamed(spec, ctx, out);
        }
        if (namesFramedBecomer(spec)) {
            return planFramedBecomer(spec, ctx, out);
        }
        if (spec.clonesChosenOntoAll()) {
            return planChosenCloneOntoAll(spec, ctx, out);
        }
        if (spec.cloneTarget == QLatin1String("ParentTarget") || spec.cloneTargetIsValid ||
            namesTriggeredBecomer(spec)) {
            return planCloneOfTarget(spec, ctx, out);
        }
        if (!spec.cloneTarget.isEmpty() && spec.cloneTarget != QLatin1String("Self")) {
            return planCloneTarget(spec, ctx, out); // `Self` is the plain form below: the source becomes the copy
        }
        // a targeted permanent (this link's own, or the one an earlier link chose)
        const bool targeted = (!spec.validTgts.isEmpty() && !spec.targetsController()) || inheritsTarget(spec);
        const QStringList targetZones = copyTargetZones(link);
        Server_Card *source = ctx.sourcePermanent;
        Server_Card *copied = nullptr;
        bool lastKnown = false;      // COPY-LKI: copied is read from the event's record, wherever the card is now
        bool definedChecked = false; // Q5a: planCloneDefinedSource already checked the copied card
        if (targeted) {
            if (!ctx.targeted || !ctx.targetCard || !targetZones.contains(ctx.targetZone)) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            copied = ctx.targetCard;
        } else if (spec.api == rules::CopySpec::Api::CopyPermanent &&
                   spec.defined.startsWith(QLatin1String("TriggeredCard"))) {
            // Still the same permanent: its current copiable values (CR 707.2). Otherwise last-known information.
            copied = ctx.triggeredCard;
            if (!copied || !copied->getZone() || copied->getZone()->getName() != ZoneNames::TABLE ||
                (ctx.isLeaving && ctx.isLeaving(copied))) {
                if (const QString reason = lkiSource(*ctx.library, ctx, copied); !reason.isEmpty()) {
                    return reason;
                }
                lastKnown = true;
            }
        } else if (spec.api == rules::CopySpec::Api::CopyPermanent &&
                   rules::DefinedSpec::parse(spec.defined).kind == rules::DefinedSpec::TriggeredAttacker) {
            // `Defined$ TriggeredAttackerLKICopy`: the creature whose attack set the trigger off, read from the
            // offer's event record. Still on the battlefield, it is copied as it is now (CR 707.2); once it has gone
            // its last-known copiable values are not kept for an attacker, so the copy stays manual.
            copied = ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().attackerPtr() : nullptr;
            if (!copied || !copied->getZone() || copied->getZone()->getName() != ZoneNames::TABLE ||
                (ctx.isLeaving && ctx.isLeaving(copied))) {
                return QStringLiteral("the attacker to copy has left the battlefield; copy it by hand");
            }
        } else if (spec.clonesDefinedCard()) {
            // Q5a: the permanent the ability names becomes what the source copies.
            if (spec.optional && !source) {
                return QStringLiteral("the permanent that becomes a copy is not on the battlefield; copy it by hand");
            }
            if (const QString reason = planCloneDefinedSource(spec, ctx, source, copied, lastKnown, definedChecked);
                !reason.isEmpty()) {
                return reason;
            }
            if (!copied) {
                return {}; // nothing remembered / chosen: nothing is copied
            }
        } else if (spec.api == rules::CopySpec::Api::CopyPermanent) {
            if (spec.defined != QLatin1String("Self")) {
                return QStringLiteral("this CopyPermanent copies %1; do it by hand").arg(spec.defined);
            }
            copied = source;
        }
        if (spec.api == rules::CopySpec::Api::CopyPermanent) {
            if (!copied) {
                return QStringLiteral("the permanent to copy is not on the battlefield; copy it by hand");
            }
            const bool onTable = copied->getZone() && copied->getZone()->getName() == ZoneNames::TABLE;
            CopyOrigin origin;
            if (lastKnown) {
                // LKI of the trigger's event card: lkiSource checked it was last seen as this plain printed card.
                origin.name = ctx.spell && ctx.spell->getOfferedEvent().cardLki
                                  ? ctx.spell->getOfferedEvent().cardLki->name
                                  : serverrules::publicIdentityOf(copied).name;
                origin.copyOf = copied->getName();
            } else if (onTable) {
                if (const QString reason = copyOriginBlock(*ctx.library, copied, origin); !reason.isEmpty()) {
                    return reason;
                }
            } else {
                if (const QString reason = publicZoneCopyOrigin(*ctx.library, copied, origin); !reason.isEmpty()) {
                    return reason;
                }
            }
            // COPY-CONTROLLER: who creates the tokens, so who owns and controls them (CR 111.2).
            QList<Server_Player *> controllers;
            if (const QString reason = resolveCopyControllers(spec, ctx, controllers); !reason.isEmpty()) {
                return reason;
            }
            rules::CardFacts copiedFacts =
                lastKnown ? *ctx.spell->getOfferedEvent().cardLki : serverrules::factsOf(*ctx.library, copied, true);
            const CardRulesState::CopyMods newMods = modsOf(spec);
            const CardRulesState::CopyMods mods = mergeCopyMods(origin.mods, newMods);
            applyMods(copiedFacts, newMods);
            const rules::CardFace *face = serverrules::printedFaceOf(*ctx.library, copied);
            // CR 707.9d: a set P/T also drops a defining ability; without a printed number to replace, copy by hand.
            if (ptNeedsPrintedBase(face, mods)) {
                return QStringLiteral("%1 has no printed power and toughness to replace; copy it by hand")
                    .arg(nameOf(copied));
            }
            const QString pt = copyPt(face, mods);
            const QString note =
                mods.isEmpty() ? QString() : annotationWithCopy(QString(), copyNoteText(origin.name, mods));
            // CR 303.4f/303.4g: a token copy of an Aura enters enchanting something it chooses; the server doesn't
            // pick that host (or fail to make the token when there is none), so an Aura copy is done by hand.
            if (spec.tokensGatedLater && face && face->types.contains(QLatin1String("Aura"))) {
                const QString why =
                    QStringLiteral("a token copy of %1 must choose what it enchants; copy by hand").arg(nameOf(copied));
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"),
                                       ctx.sourcePermanent ? nameOf(ctx.sourcePermanent) : QString(), {}, link.api, why,
                                       QStringLiteral("resolve"));
                return why;
            }
            int attackPlayer = -1;
            int attackCard = -1;
            if (spec.attacking) {
                bool pending = false;
                if (const QString reason =
                        chooseTokenDefender(ctx, controllers.first(), spec, attackPlayer, attackCard, pending);
                    !reason.isEmpty()) {
                    return reason;
                }
                if (pending) {
                    return {}; // the resolver reports the question
                }
            }
            // DOUBLE-TOKEN: each controller's own replacements change how many they create.
            for (Server_Player *controller : controllers) {
                int numCopies = spec.numCopies;
                rules::CardFacts copyFacts = copiedFacts;
                copyFacts.youControl = true;
                copyFacts.tokenKnown = true;
                copyFacts.isToken = true;
                copyFacts.tapped = spec.tapped;
                QString why;
                if (!effectsupport::replacedTokenCount(*ctx.library, ctx.players, controller, copyFacts, spec.numCopies,
                                                       &numCopies, &why)) {
                    return why;
                }
                const int already = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
                if (already + numCopies > effectsupport::MAX_TOKENS_PER_RESOLVE) {
                    return QStringLiteral(
                               "this action would create more than %1 tokens, which exceeds the %1-token cap and must "
                               "be resolved manually")
                        .arg(effectsupport::MAX_TOKENS_PER_RESOLVE);
                }
                if (ctx.tokensPlanned) {
                    *ctx.tokensPlanned = already + numCopies;
                }
                std::shared_ptr<CopyTokensEffect> effect;
                if (!lastKnown && onTable && isScriptTokenSource(copied) && mods.isEmpty() &&
                    copied->getActiveFace().isEmpty()) {
                    const rules::TokenAppearance look = rules::tokenAppearance(*face);
                    effect = std::make_shared<CopyTokensEffect>(controller, origin.name, QString(), copied->getColor(),
                                                                look.pt, numCopies, spec.tapped, look.row,
                                                                copied->getTokenScript(), QString(), look.annotation);
                } else {
                    effect = std::make_shared<CopyTokensEffect>(
                        controller, origin.name, copied->getProviderId(), copied->getColor(), pt, numCopies,
                        spec.tapped, rules::tableGridRow(copiedFacts.types), QString(), origin.copyOf, note, mods);
                }
                if (attackPlayer >= 0) {
                    effect->armAttack(ctx.game, attackPlayer, attackCard);
                }
                appendTokens(spec, ctx, out, effect);
            }
            return {};
        }

        // Clone: the ability's own permanent becomes a copy.
        if (const QString reason = becomeCopyBlock(source, spec, ctx.caster); !reason.isEmpty()) {
            return reason;
        }
        auto *controller = qobject_cast<Server_Player *>(source->getZone()->getPlayer());
        if (!controller) {
            return QStringLiteral("the permanent that becomes a copy has no controller; copy by hand");
        }
        const bool picked = !copied; // from Choices$: that pick can take none, so it is the "may" as well
        if (picked) {
            QList<Server_Card *> candidates;
            bool blocked = false;
            const bool fromExile = spec.choiceZone == QLatin1String("Exile");
            if (fromExile) {
                if (const QString reason = exileCloneCandidates(spec, ctx, source, candidates, blocked);
                    !reason.isEmpty()) {
                    return reason;
                }
            } else {
                for (Server_Player *player : ctx.players) {
                    for (Server_Card *card : serverrules::permanentsOf(player)) {
                        const rules::CardFacts facts = copyFactsOf(ctx, card, player == ctx.caster, source);
                        const rules::Match match = spec.choicesSelector.matches(facts);
                        if (match == rules::Match::Yes && canCopyOrigin(*ctx.library, card)) {
                            candidates.append(card);
                        } else if (match != rules::Match::No) {
                            blocked = true;
                        }
                    }
                }
            }
            if (candidates.isEmpty()) {
                return planNothingToCopy(spec, ctx, source, blocked);
            }
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.min = spec.optional ? 0 : 1;
            prompt.max = 1;
            prompt.text = fromExile ? QStringLiteral("Choose a card in exile for %1 to copy").arg(nameOf(source))
                                    : QStringLiteral("Choose a permanent for %1 to copy").arg(nameOf(source));
            for (const Server_Card *card : candidates) {
                PromptOption o;
                o.key = effectsupport::cardOptionKey(card);
                o.label = card->getName();
                o.playerId = card->getZone()->getPlayer()->getPlayerId();
                o.zoneName = fromExile ? QString(ZoneNames::EXILE) : QString(ZoneNames::TABLE);
                o.cardId = card->getId();
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            if (keys.isEmpty()) {
                return {}; // "you may": declined
            }
            for (Server_Card *card : candidates) {
                if (keys.first() == effectsupport::cardOptionKey(card)) {
                    copied = card;
                }
            }
            if (!copied) {
                return QStringLiteral("the chosen permanent can no longer be copied; copy by hand");
            }
        } else if (!definedChecked && !lastKnown) {
            CopyOrigin origin;
            const bool onTable = copied->getZone() && copied->getZone()->getName() == ZoneNames::TABLE;
            if (const QString reason = onTable ? copyOriginBlock(*ctx.library, copied, origin)
                                               : publicZoneCopyOrigin(*ctx.library, copied, origin);
                !reason.isEmpty()) {
                return reason;
            }
        }
        if (spec.optional && !picked && !spec.clonesDefinedCard()) {
            // "You may have it become a copy": ask before changing the permanent. A defined-card clone asked already,
            // and so did the Choices$ pick.
            PromptSpec may;
            may.kind = PromptSpec::Confirm;
            may.responderId = controller->getPlayerId();
            may.text = QStringLiteral("Do you want %1 to become a copy of %2?").arg(nameOf(source), nameOf(copied));
            may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                           {QStringLiteral("no"), QStringLiteral("No")}};
            QStringList keys;
            if (!ctx.ask(may, keys) || keys.value(0) != QLatin1String("yes")) {
                return {};
            }
        }
        return makeCloneEffect(*ctx.library, source, copied, lastKnown, spec, ctx.caster, out);
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *card = table ? table->getCard(step.cardId) : nullptr;
        if (!card) {
            return QStringLiteral("a permanent that became a copy is no longer on the battlefield");
        }
        if (card->getCopyOf() != step.data.value(kAfterCopy).toString()) {
            return QStringLiteral("%1 has become something else since").arg(nameOf(card));
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_Card *card = p->getZones().value(ZoneNames::TABLE)->getCard(step.cardId);
        if (step.data.value(kRestoreTempCopy).toBool()) {
            card->setCopyOf(step.data.value(kBeforeCopy).toString());
            card->setCopyMods(loadMods(step));
            card->setTempCopy(step.data.value(kTempBeforeCopy).toString(),
                              step.data.value(kTempBeforeMods).value<CardRulesState::CopyMods>(),
                              step.data.value(kTempBeforeNote).toString(),
                              serverrules::durationFrom(step.data.value(kTempDuration)));
            p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrAnnotation,
                                 step.data.value(kBeforeNote).toString());
            return;
        }
        card->setCopyOf(step.data.value(kBeforeCopy).toString());
        card->setCopyMods(loadMods(step));
        if (!step.data.value(kKeptTempCopy).toBool()) {
            card->clearTempCopy();
        }
        card->setEtbReplacementApplied(false); // an enters-as-a-copy taken back is a by-hand case again
        p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrAnnotation,
                             step.data.value(kBeforeNote).toString());
        if (step.data.contains(QStringLiteral("beforePt"))) { // a form that wrote the permanent's P/T
            p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrPT,
                                 step.data.value(QStringLiteral("beforePt")).toString());
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeCopyHandler()
{
    return std::make_shared<CopyHandler>();
}
