// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// CopyPermanent and Clone: the support side. The resolve side is game/effects/copy_permanent_handler.cpp in the
// network library. The parsing is rules::CopySpec.
//
// Supported: `CopyPermanent` of the ability's own permanent (`Defined$ Self`), of each targeted permanent, of a
// trigger's event card (`TriggeredCard[LKICopy]`; script_support.cpp checks the trigger supplies it), or of each card
// in a `Mode$ ChangesZoneAll` trigger's own batch (`Defined$ TriggeredCards`: one token copy per matching card,
// controlled by the caster; `Controller$` is not supported with it), making a
// `Defined$ Remembered` (one token copy of each card an earlier link of the chain remembered, from the battlefield, a
// graveyard or exile; `Controller$` only `You`; the chain must have a remembering link), making a
// `DefinedName$ <card name>` (a token copy of that card, with no exceptions), a plain integer number of token copies
// (optionally tapped), or populating (`Populate$ True`: a copy of a creature token the caster controls); `Clone` that
// makes the ability's own permanent a copy of one permanent, targeted or picked from `Choices$`. A Clone with
// exceptions (`AddTypes$`, `AddKeywords$`, `SetPower$`/`SetToughness$`, CR 707.9) is applied as copy mods.
// `TokenAttacking$ True` makes the tokens enter attacking; `TokenAttacking$ Remembered` (Myriad) makes them attack the
// player the RepeatEach pass is on. A CopyPermanent's exceptions (`NonLegendary$`, `AddTypes$`,
// `AddKeywords$`, `SetPower$`, `SetToughness$`) are copy mods on the tokens. `AtEOT$ Exile|Sacrifice|Destroy` acts
// on the tokens at the next end step. `Controller$` (see CopySpec::controller) says who creates the tokens.
// `NumCopies$` may be an SVar the server computes at resolve (CopySpec::numCopiesComputable). `NewName$` on a Clone
// (and on an enters-as-a-copy line) is a copy exception the copy keeps (CR 707.9b); `GainThisAbility$ True` on an
// activated Clone is kept as the copy's own ability (CopyMods::grantedAbility); the triggered `DB$` form (`AddSVars$`
// naming its own SVar) keeps the host's trigger and the listed SVars, the handler refuses at resolve when the host
// has no such trigger; `AddSVars$` without it and a Clone `Duration$` other than `UntilEndOfTurn` /
// `UntilYourNextTurn` stay manual
// (an end-of-turn Clone reverts at cleanup, an until-your-next-turn one at the controller's next turn start).
// `RememberTokens$ True` is read only when no later link of the chain names the remembered tokens, apart from a
// `ConditionDefined$ Remembered | ConditionPresent$ Card.<Type>` gate on a targeted copy (read from the
// target's types; see CopySpec::tokensGatedLater) (they do not exist
// while the chain is planned); see CopySpec::rememberTokens. `PumpKeywords$` with `AtEOT$` is applied as keywords on
// the tokens; without it, other durations) and CopySpellAbility stay manual. A Clone's `CloneTarget$ Targeted` (its own
// target becomes a copy of a `Choices$` pick), `Self`, `ParentTarget` and `Valid <selector>` (every permanent the
// selector names becomes a copy of the card `Defined$ Targeted` names: this link's target or the earlier link's,
// asking first when the line is optional) are read; other `CloneTarget$` values stay manual. The handler snapshots a
// source's copiable values (a token's token script, a copy's base face and exceptions, the shown face of another-face
// permanent, or a target leaving the battlefield); face-down, prototyped and script-less sources stay manual.
//
// A copy subject (`Defined$` on both APIs, `CloneTarget$` on Clone) written as `Enchanted`,
// `Exiled` / `ExiledWith`, `Valid <selector>` or `Triggered*LKICopy` is read by CopySpec::isSubjectForm, the shared
// DefinedSpec vocabulary. Clone accepts every such subject; CopyPermanent accepts only the ones its handler plans
// (copyPermanentHandlesSubject), so the rest stay manual with a defined:CopyPermanent.<form> reason. The
// handler still decides per resolve whether it can name the cards (a token, a copy or a card that already left stays
// manual there).

#include "../chain_reads.h"
#include "../check_context.h"
#include "../copy_spec.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

/// The `Defined$` subjects the CopyPermanent handler actually plans (copy_permanent_handler.cpp's plan): the
/// ability's own permanent (`Self`), the trigger's card or batch (`TriggeredCard*`), the cards an earlier link
/// remembered (`Remembered`, and its `RememberedLKI` / filtered spellings: the same set), the cards a cost
/// sacrificed or an earlier link remembered as sacrificed (`Sacrificed`), a card an earlier link imprinted
/// (`Imprinted`: a RepeatEach pass imprints its subject), the host of the source's attachment (`Enchanted`,
/// `Equipped`), the cards a cost exiled (`Exiled` / `ExiledWith`), or the cards a selector names in their zone
/// (`Valid <selector>`, `ValidGraveyard <selector>`, `ValidExile` / `ValidHand` / `ValidLibrary <selector>`). The
/// shared reader (CopySpec::isSubjectForm) also knows ChosenCard and the other zone-scoped Valid forms;
/// CopyPermanent can't copy those yet, so they stay manual with a defined:CopyPermanent.<form> reason instead of
/// being reported as supported. Keep in step with the handler.
bool copyPermanentHandlesSubject(const QString &value)
{
    const DefinedSpec kind = DefinedSpec::parse(value);
    return value == QLatin1String("Self") || value.startsWith(QLatin1String("Remembered")) ||
           value == QLatin1String("Imprinted") || value == QLatin1String("Imprinted.ExiledWithSource") ||
           value.startsWith(QLatin1String("TriggeredCard")) ||
           (kind.kind == DefinedSpec::TriggeredAttacker && kind.lkiCopy && !kind.plural) ||
           kind.kind == DefinedSpec::ValidCards || kind.kind == DefinedSpec::ValidGraveyard ||
           kind.kind == DefinedSpec::ValidZone || kind.kind == DefinedSpec::Enchanted ||
           kind.kind == DefinedSpec::Equipped || kind.kind == DefinedSpec::ExiledWith ||
           kind.kind == DefinedSpec::Sacrificed;
}

QStringList
checkCopy(const ScriptAbility &ability, bool, const QMap<QString, QString> *svars, bool inheritsParentTarget = false)
{
    const QMap<QString, QString> none;
    CopySpec spec;
    if (!CopySpec::parse(ability, svars ? *svars : none, spec) || spec.api == CopySpec::Api::CopySpellAbility) {
        return {QStringLiteral("unparsed")};
    }
    QStringList reasons = spec.unsupported;
    const bool targeted = !spec.validTgts.isEmpty();
    // TGTZONE: `TgtZone$` picks the copied target in another zone (a card in a graveyard or exile). The shared reader
    // knows the zones; the server reads the same list (CopyHandler::targetZonesFor) and copies a plain card there.
    // A stack target is a spell, not a permanent to copy, and a `Choices$`/`CloneTarget$` pick keeps its own zone.
    const TargetZones zones = TargetZones::parse(ability);
    if (zones.written) {
        const bool plainSubject = spec.defined.isEmpty() || spec.defined == QLatin1String("Targeted");
        const bool cloneKeepsItsZone = spec.api == CopySpec::Api::Clone &&
                                       (!spec.cloneTarget.isEmpty() || !spec.choiceZone.isEmpty() || !plainSubject);
        if (!zones.unsupported.isEmpty() || zones.zones.isEmpty() || zones.has(QStringLiteral("Stack")) ||
            spec.targetsController() || cloneKeepsItsZone ||
            (spec.api == CopySpec::Api::CopyPermanent && !plainSubject)) {
            reasons.append(QStringLiteral("param:%1.TgtZone").arg(ability.api));
        }
    }
    // `PumpKeywords$` on tokens that leave at the next end step is applied as keywords on the token (a token made
    // this turn only outlives the pump by an end step it doesn't survive); a pump with no `PumpDuration$` is a
    // permanent keyword on the token, the same exception `AddKeywords$` is. Otherwise it stays manual. A populate
    // copies with no exceptions (copy_permanent_handler.cpp modsOf), so its pump is never applied as keywords and
    // the end-of-turn haste allowance never applies to it (pumpIsHasteUntilEot is false for a populate); a populate
    // whose only pump is Haste and which has an end-step duty is exempted below (populatePumpsHasteAtEot) and the
    // handler arms the Haste as a buff instead.
    const bool pumpAsKeywords = spec.api == CopySpec::Api::CopyPermanent && !spec.pumpKeywords.isEmpty() &&
                                (spec.atEot != TokenEffect::EndStep::None || spec.pumpIsHasteUntilEot() ||
                                 spec.pumpIsHasteUntilNextTurn() || spec.duration == CopySpec::Duration::Permanent) &&
                                !spec.populate;
    // A Clone that lasts until end of turn is undone at cleanup (Server_Card::setTempCopy).
    // A Clone that lasts while its source stays attached / on the battlefield is ended by the same sweep.
    const bool tempClone =
        spec.api == CopySpec::Api::Clone &&
        (spec.duration == CopySpec::Duration::EndOfTurn || spec.duration == CopySpec::Duration::UntilYourNextTurn ||
         spec.duration == CopySpec::Duration::UntilUnattached ||
         spec.duration == CopySpec::Duration::UntilHostLeavesPlay);
    if (spec.duration != CopySpec::Duration::Permanent && !tempClone &&
        !(pumpAsKeywords &&
          (spec.duration == CopySpec::Duration::EndOfTurn || spec.duration == CopySpec::Duration::UntilYourNextTurn))) {
        reasons.append(QStringLiteral("duration:%1").arg(ability.api));
    }
    if (targeted && !spec.targetsController() && !spec.targetsPlayerOfDefined() &&
        spec.defined != QLatin1String("Targeted") && !spec.defined.isEmpty()) {
        // A Clone whose own target is the permanent that becomes the copy (`CloneTarget$ ThisTargetedCard`) reads
        // `Defined$` as the card being copied: the two name different permanents, so it is not ambiguous. Keep this
        // in step with cloneTargetIsSupported in copy_permanent_handler.cpp.
        const bool cloneReadsDefined = spec.api == CopySpec::Api::Clone &&
                                       spec.cloneTarget == QLatin1String("ThisTargetedCard") &&
                                       spec.choices.isEmpty() && spec.targetMin != 0 && !spec.optional &&
                                       DefinedSpec::parse(spec.defined).isSupported();
        if (!cloneReadsDefined) {
            reasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, spec.defined));
        }
    }
    if (spec.api == CopySpec::Api::CopyPermanent) {
        if (spec.populate && (targeted || !spec.defined.isEmpty())) {
            reasons.append(QStringLiteral("param:CopyPermanent.Populate"));
        } else if (!inheritsParentTarget && (!targeted || spec.targetsController()) &&
                   spec.defined != QLatin1String("Self") && !spec.populate && spec.definedName.isEmpty() &&
                   spec.choices.isEmpty() && spec.validSupportedCopy.isEmpty() &&
                   !copyPermanentHandlesSubject(spec.defined)) {
            reasons.append(QStringLiteral("defined:CopyPermanent.%1").arg(spec.defined));
        }
        // Choices$: the caster picks one matching battlefield permanent to copy. The selector must be read, and the
        // form has no target, no Defined$ and no other controller (the tokens go to the caster). `TokenAttacking$`
        // joins the combat in the handler's copy step, the same one the single-source copy uses.
        // `Defined$ TriggeredSpellAbilityTargets` narrows the pick to the triggering spell's targets (Vesuvan
        // Duplimancy); the handler reads that set and filters it by the selector. Other `Defined$` sets stay manual.
        const bool choicesAmongSpellTargets =
            DefinedSpec::parse(spec.defined).kind == DefinedSpec::TriggeredSpellAbilityTargets;
        if (!spec.choices.isEmpty() && (!spec.choicesSelector.isSupported() || targeted ||
                                        (!spec.defined.isEmpty() && !choicesAmongSpellTargets) ||
                                        (!spec.controller.isEmpty() && spec.controller != QLatin1String("You")))) {
            reasons.append(QStringLiteral("valid:CopyPermanent.Choices"));
        }
        if (!targeted && DefinedSpec::parse(spec.defined).kind == DefinedSpec::ValidCards) {
            reasons.append(DefinedSpec::parse(spec.defined).reasons(ability.api, true)); // Selector parts
        }
        if (spec.numCopiesIsExpr ? !spec.numCopiesComputable() : spec.numCopies > 20) {
            reasons.append(QStringLiteral("expr:CopyPermanent.NumCopies"));
        }
        // `TokenAttacking$ True` joins the combat for a copy the caster makes from a single source, a remembered or
        // selector-named card, a trigger's batch or a populate; the named-card, inherited-target and player-targeted
        // forms stay manual (the handler has no defender for them).
        if (spec.attacking &&
            ((spec.defined == QLatin1String("Targeted") && !targeted) || !spec.definedName.isEmpty() ||
             spec.targetsController() || (!spec.controller.isEmpty() && spec.controller != QLatin1String("You")))) {
            reasons.append(QStringLiteral("param:CopyPermanent.TokenAttacking"));
        }
        // `TokenBlocking$ <card>`: the tokens enter blocking that card. The handler reads the pass's imprinted card
        // (Mirror Match) and adds the tokens to its attack's blockers, so only the form where the blocked card is
        // the copied imprinted set is planned; every other reference stays manual.
        if (spec.blocking && (spec.blockingDefined != QLatin1String("Imprinted") ||
                              spec.defined != QLatin1String("Imprinted") || spec.populate)) {
            reasons.append(QStringLiteral("param:CopyPermanent.TokenBlocking"));
        }
        // PumpKeywords$ without AtEOT$ is not a copy exception; a populate with exceptions (pumped keywords
        // included) is left manual too.
        const bool exceptions = spec.nonLegendary || !spec.addTypes.isEmpty() || !spec.addKeywords.isEmpty() ||
                                spec.setsPower || spec.setsToughness || spec.setsColor || spec.setsNoManaCost ||
                                spec.setsCreatureTypes || spec.removeCardTypes || spec.removeSubTypes ||
                                !spec.newName.isEmpty() || !spec.withoutSelfSvar.isEmpty() || spec.setsLoyalty;
        // A targeted token is copied with the link's exceptions applied on top of its copiable face (a token script,
        // a card, or a copy's own exceptions); the handler refuses a face-down or script-less token at resolve.
        if ((!spec.pumpKeywords.isEmpty() && !pumpAsKeywords && !spec.populatePumpsHasteAtEot()) ||
            (spec.populate && exceptions) ||
            (!spec.definedName.isEmpty() && (exceptions || !spec.pumpKeywords.isEmpty()))) {
            reasons.append(QStringLiteral("copy:exceptions"));
        }
    } else {
        // `CloneTarget$ Targeted`: the link's own target becomes a copy of a permanent picked from `Choices$`.
        // The forms where a target is what is copied: `Self` (the source becomes the copy),
        // `ParentTarget` (the earlier link's target does) and `Valid <selector>` (every permanent it names does);
        // each needs a chosen target, not a `Choices$` pick or an optional "up to" target.
        const bool copiesTarget = targeted && spec.choices.isEmpty() && !spec.optional;
        // `CloneTarget$ Valid <selector>` copies the card `Defined$ Targeted` names - this
        // link's own target or the one an earlier link of the chain chose (the resolver hands it over) - onto
        // every permanent the selector names. The optional "you may" form is planned too (the handler asks the
        // caster first); an "up to one" target is not, since an unchosen one leaves the copied card unnamed.
        const bool validCloneTarget = spec.cloneTargetIsValid && spec.choices.isEmpty() &&
                                      spec.defined == QLatin1String("Targeted") && spec.targetMin != 0 &&
                                      spec.cloneTargetSelector.isSupported();
        const bool cloneForm =
            (spec.cloneTarget == QLatin1String("Targeted") && targeted && !spec.choices.isEmpty() &&
             spec.defined.isEmpty()) ||
            (copiesTarget && spec.defined.isEmpty() &&
             ((spec.cloneTarget == QLatin1String("Self") && spec.targetMin != 0) ||
              spec.cloneTarget == QLatin1String("ParentTarget"))) ||
            validCloneTarget || spec.clonesChosenOntoAll() ||
            // A subject form names the permanent that becomes the copy (Enchanted, Exiled, a
            // Triggered*LKICopy object); the copied card comes from `Defined$`, `Choices$` or this link's target.
            (CopySpec::isSubjectForm(spec.cloneTarget) && !spec.cloneTargetIsValid &&
             (!spec.defined.isEmpty() || !spec.choices.isEmpty() || targeted)) ||
            // `Defined$ <card>` names the card to copy and `CloneTarget$ Self` repeats "this card becomes it".
            (spec.cloneTarget == QLatin1String("Self") && spec.clonesDefinedCard());
        if (!spec.cloneTarget.isEmpty() && !cloneForm) {
            reasons.append(QStringLiteral("param:Clone.CloneTarget"));
        }
        // `CloneZone$` is run only for the named-becomer form (planCloneOntoNamed in copy_permanent_handler.cpp).
        if (spec.cloneZoneBattlefield && !spec.clonesOntoNamedCard()) {
            reasons.append(QStringLiteral("param:Clone.CloneZone"));
        }
        if (spec.intoPlayTapped) {
            reasons.append(QStringLiteral("param:Clone.IntoPlayTapped"));
        }
        // `ChoiceZone$ Exile` is run for the source's own pick from `Choices$` (the permanent becomes a copy of a card
        // in exile, CR 707.2); every other zone and form stays manual.
        if (!spec.choiceZone.isEmpty() && !spec.picksCopiedCardFromExile()) {
            reasons.append(QStringLiteral("param:Clone.ChoiceZone"));
        }
        // `Defined$ Targeted` with no target of its own copies what an earlier link targeted (the handler's
        // inheritsTarget).
        const bool inheritsTarget =
            spec.defined == QLatin1String("Targeted") && spec.cloneTarget.isEmpty() && !targeted;
        if (!targeted && spec.choices.isEmpty() && !spec.clonesDefinedCard() && !inheritsTarget &&
            !CopySpec::isSubjectForm(spec.cloneTarget)) {
            reasons.append(QStringLiteral("source:Clone"));
        }
        if (!spec.choices.isEmpty() && !spec.choicesSelector.isSupported()) {
            reasons.append(QStringLiteral("valid:Clone.Choices"));
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

namespace
{
/// The Defined$ forms CopyPermanent reads from the trigger's event or an earlier target.
void checkCopyInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    const QString what = ability.param(QStringLiteral("Defined")).trimmed();
    // `CopyPermanent | Defined$ Targeted` with no ValidTgts$ copies the permanent an earlier
    // targeted link chose (the handler refuses a player or a card that has left, per resolve).
    const bool inheritsParentTarget = context.scope && ability.api == QLatin1String("CopyPermanent") &&
                                      context.hasTarget && !ability.has(QStringLiteral("ValidTgts")) &&
                                      what == QLatin1String("Targeted");
    out.refuse(checkCopy(ability, context.playerChosen, context.svars, inheritsParentTarget));
    if (!context.scope || ability.api != QLatin1String("CopyPermanent")) {
        return;
    }
    const TriggerScope triggerScope = context.trigger();
    // The copy family can't see the trigger. Only these events supply the card and its last-known facts.
    if (what == QLatin1String("TriggeredCards")) {
        // Defined$ TriggeredCards: only a ChangesZoneAll batch (one copy per matching card) supplies this.
        if (!triggerScope.hasTriggeredCards) {
            out.raise(QStringLiteral("defined:CopyPermanent.%1").arg(what));
        }
    } else if (what.startsWith(QLatin1String("TriggeredCard")) &&
               !(triggerScope.hasTriggeredNewCard && triggerScope.hasTriggeredCardFacts)) {
        out.raise(QStringLiteral("defined:CopyPermanent.%1").arg(what));
    }
}
} // namespace

void registerCopyPermanentChecks(EffectRegistry &registry)
{
    for (const char *api : {"CopyPermanent", "Clone"}) {
        EffectCheck check;
        check.check = checkCopyInContext;
        check.changesBoard = true;
        registry.add(QString::fromLatin1(api), check);
    }
}

} // namespace rules
