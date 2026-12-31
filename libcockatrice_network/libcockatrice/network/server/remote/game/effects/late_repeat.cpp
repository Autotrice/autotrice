#include "late_repeat.h"

#include "../effect_support_board_eval.h"
#include "../effect_support_repeat.h"
#include "../effect_support_utils.h"
#include "resolve_internal.h"

#include <libcockatrice/rules/link_builder.h>
#include <libcockatrice/rules/link_specs/late_repeat_link_spec.h>

using namespace resolveinternal;

namespace laterepeat
{

namespace
{

/// Plans the Repeat marker at @p linkIndex. A value is the refusal to return from the resolve; none: the marker was
/// spliced (the caller steps back to the first spliced link), or, with @p paused set, the plan stops at the marker.
std::optional<QString> planMarker(Context &ctx, int linkIndex, bool *paused)
{
    resolvesegment::SegmentContext &seg = ctx.seg;
    const QList<rules::ScriptAbility> &supportedLinks = seg.supportedLinks;
    const rules::CardFace &face = seg.face;
    Server_Game *game = ctx.game;
    Server_Card *card = ctx.card;
    Server_Player *caster = ctx.caster;
    EffectPlanContext &handlerContext = ctx.handlerContext;
    QList<resolvearms::Step> &steps = ctx.steps;
    RememberedCards &remembered = ctx.remembered;
    PromptCursor &prompts = ctx.prompts;
    GameEventStorage &ges = ctx.ges;
    const bool allowPause = ctx.allowPause;
    bool &choiceResolvedToNoOp = ctx.choiceResolvedToNoOp;
    bool &optionalRepeatSeen = ctx.optionalRepeatSeen;
    bool &repeatLimitHit = ctx.repeatLimitHit;
    int &pausedAtLink = ctx.pausedAtLink;
    QString &pauseApiName = ctx.pauseApiName;
    const auto &ask = ctx.ask;
    const auto &spliceAt = [&ctx](int marker, const QList<rules::ScriptAbility> &spliced, const QList<int> *passOf,
                                  int group) { ctx.spliceAt(marker, spliced, passOf, group); };
    const auto &addPayment = ctx.addPayment;
    *paused = false;
    // RP1: the marker of a Repeat with a stop param. The first pass is planned ahead of it, so the planned
    // state is measured now: another pass (and the marker again) is spliced in, or the marker is dropped.
    const rules::ScriptAbility markerLink = supportedLinks.at(linkIndex);
    const int passes = rules::LateRepeatLinkSpec(markerLink).__RepeatPass().toInt();
    const int links = rules::LateRepeatLinkSpec(markerLink).__RepeatLinks().toInt();
    QString why;
    effectsupport::RepeatVerdict verdict = effectsupport::RepeatVerdict::Refuse;
    const bool optional = rules::isOptionalRepeat(markerLink);
    // a fixed-count Repeat whose pass asks an optional discard: paused at the marker like an optional one,
    // but nobody is asked whether to go on
    const bool silent = !optional && rules::passAsks(markerLink, face.svars);
    optionalRepeatSeen = optionalRepeatSeen || optional || silent;
    if (rules::LateRepeatLinkSpec(markerLink).has__RepeatAsk()) {
        verdict = effectsupport::RepeatVerdict::Again; // measured before the pause; the answer is due now
    } else if (passes > 0) {
        // t8-988: a resumed segment that opens on the marker plans on the live board: the pass has run, so
        // the stop is measured on the board it left. Anywhere else the pass is only planned.
        const bool liveMarker = seg.isResume && steps.isEmpty();
        verdict = effectsupport::repeatVerdict(markerLink, handlerContext, passes, &why, liveMarker);
        // The pass pauses before an imprinted card's optional move (Tainted Pact's shape), so it is run pass
        // by pass. Primal Surge's remembered move keeps its own planned stop.
        bool pausedPass = false;
        for (QString key = rules::LateRepeatLinkSpec(markerLink).repeatSubAbility().trimmed();
             !key.isEmpty() && !pausedPass;) {
            const rules::ScriptAbility inPass = rules::ScriptAbility::parse(face.svars.value(key));
            pausedPass = rules::asksImprintedExileMove(inPass);
            key = inPass.isValid() ? rules::LateRepeatLinkSpec(inPass).subAbility().trimmed() : QString();
        }
        if (verdict == effectsupport::RepeatVerdict::Refuse && pausedPass && allowPause && !steps.isEmpty()) {
            // t8-988: where the planned pass leaves its set can't be read yet (the caster's answer decides
            // it): the pass runs first, and the marker is measured when the resolve carries on here.
            pausedAtLink = linkIndex;
            pauseApiName = QStringLiteral("Repeat");
            *paused = true;
            return std::nullopt;
        }
    } else {
        why = QStringLiteral("repeat:Repeat.unspliced");
    }
    if (optional && verdict == effectsupport::RepeatVerdict::Again && passes >= effectsupport::kMaxOptionalPasses) {
        verdict = effectsupport::RepeatVerdict::Stop; // the passes made stay, and the players are told
        repeatLimitHit = true;
    }
    if ((optional || silent) && verdict == effectsupport::RepeatVerdict::Again && !steps.isEmpty()) {
        // #2900: the pass is only planned here. "You may repeat this process" is decided on what it did, so
        // it runs first and the question is asked when the resolve carries on at this marker.
        if (!allowPause) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {},
                                   QStringLiteral("Repeat"), QStringLiteral("repeat:optional-no-pause"),
                                   QStringLiteral("resolve"));
            return QStringLiteral("whether to repeat this depends on what each pass does, and the server can't "
                                  "stop here to ask; resolve it by hand");
        }
        seg.supportedLinks[linkIndex].params.append({QStringLiteral("__RepeatAsk"), QStringLiteral("1")});
        pausedAtLink = linkIndex;
        pauseApiName = QStringLiteral("Repeat");
        *paused = true;
        return std::nullopt;
    }
    if (optional && verdict == effectsupport::RepeatVerdict::Again) {
        // T8-514: the stop condition, if any, still allows a pass, so the caster decides.
        const QString text = rules::LateRepeatLinkSpec(markerLink).repeatOptionalMessage().trimmed();
        PromptSpec spec =
            confirmPrompt(caster->getPlayerId(), text.isEmpty() ? QStringLiteral("Repeat this effect?") : text);
        QStringList keys;
        if (!ask(spec, keys)) {
            return prompts.refusal; // the question is open: the resolve is planned again with the answer
        }
        if (keys.value(0) != QLatin1String("yes")) {
            verdict = effectsupport::RepeatVerdict::Stop;
        }
    }
    QList<rules::ScriptAbility> spliced;
    std::unique_ptr<linkexpand::ExpansionState> lateExpansion;
    const bool markerLate =
        resolvesegment::lateLinkIs(seg.lateLinks, linkIndex, resolvesegment::LateLink::Why::RepeatPass);
    if (verdict == effectsupport::RepeatVerdict::Again && markerLate) {
        // t8-818a: the next pass holds a coin, die or choice: it is expanded now, like the first, with the
        // roll and question counters where the expansion left them and the SVars the plan has stored so far.
        if (passes >= effectsupport::kMaxOptionalPasses || links > 64) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {},
                                   QStringLiteral("Repeat"), QStringLiteral("repeat:late-pass:limit"),
                                   QStringLiteral("resolve"));
            return QStringLiteral("this repeats too many times to plan; resolve it by hand");
        }
        linkexpand::ExpansionState lateState = linkexpand::resumeLate(
            seg, prompts, ges, remembered, handlerContext.plannedPlayerCounters(caster, QStringLiteral("energy")));
        QMap<QString, QString> planned = face.svars;
        if (handlerContext.svars) {
            for (auto it = handlerContext.svars->cbegin(); it != handlerContext.svars->cend(); ++it) {
                planned.insert(it.key(), it.value());
            }
        }
        lateState.expandedSvars = planned;
        lateState.producedSvars = planned;
        const rules::ScriptAbility head = rules::ScriptAbility::parse(
            face.svars.value(rules::LateRepeatLinkSpec(markerLink).repeatSubAbility().trimmed()));
        linkexpand::expandLink(lateState, head, 0);
        linkexpand::commitLate(seg, lateState); // the pass's questions are answers this segment used
        if (lateState.halted) {
            return prompts.refusal; // a question is open (needed is set), or the pass can't be worked out
        }
        // t8-818b: a nested RepeatEach's tables are carried over below; a branch or an unless range in a
        // late pass is still not modelled (payments are: t8-818c).
        if (!lateState.branchTags.isEmpty() || !lateState.unlessSubRanges.isEmpty()) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {},
                                   QStringLiteral("Repeat"), QStringLiteral("repeat:late-pass:tables"),
                                   QStringLiteral("resolve"));
            return QStringLiteral("this repeated effect can't be planned; resolve it by hand");
        }
        // t8-818c: the payments the pass's unless links made run first, at the marker's place in the plan.
        for (const auto &payment : std::as_const(lateState.unlessPayments)) {
            addPayment(payment.first, payment.second);
        }
        choiceResolvedToNoOp = choiceResolvedToNoOp || lateState.choiceResolvedToNoOp;
        remembered.damageSkipped = remembered.damageSkipped || lateState.unlessRememberDamaged;
        spliced = lateState.chain;
        lateExpansion = std::make_unique<linkexpand::ExpansionState>(std::move(lateState));
        rules::ScriptAbility again = markerLink;
        again.params.removeIf([](const auto &pair) { return pair.first == QLatin1String("__RepeatAsk"); });
        for (auto &pair : again.params) {
            if (pair.first == QLatin1String("__RepeatPass")) {
                pair.second = QString::number(passes + 1);
            } else if (pair.first == QLatin1String("__RepeatLinks")) {
                pair.second = QString::number(links + spliced.size());
            }
        }
        spliced.append(again);
    } else if (verdict == effectsupport::RepeatVerdict::Again) {
        for (QString key = rules::LateRepeatLinkSpec(markerLink).repeatSubAbility().trimmed(); !key.isEmpty();) {
            const rules::ScriptAbility one = rules::ScriptAbility::parse(face.svars.value(key));
            spliced.append(one);
            key = rules::LateRepeatLinkSpec(one).subAbility().trimmed();
        }
        if (!optional && !silent && links + spliced.size() > 64) { // optional passes run one by one
            verdict = effectsupport::RepeatVerdict::Refuse;
            why = QStringLiteral("repeat:Repeat.too-many");
        } else {
            rules::ScriptAbility again = markerLink;
            again.params.removeIf([](const auto &pair) { return pair.first == QLatin1String("__RepeatAsk"); });
            for (auto &pair : again.params) {
                if (pair.first == QLatin1String("__RepeatPass")) {
                    pair.second = QString::number(passes + 1);
                } else if (pair.first == QLatin1String("__RepeatLinks")) {
                    pair.second = QString::number(links + spliced.size());
                }
            }
            spliced.append(again);
        }
    }
    if (verdict == effectsupport::RepeatVerdict::Refuse) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, QStringLiteral("Repeat"),
                               why, QStringLiteral("resolve"));
        return why == QLatin1String("repeat:Repeat.too-many")
                   ? QStringLiteral("this repeats too many effects to plan; resolve it by hand")
                   : QStringLiteral("when this effect stops repeating can't be worked out before it runs; "
                                    "resolve it by hand");
    }
    spliceAt(linkIndex, spliced, nullptr, 0);
    if (lateExpansion) {
        // review-G6-L3: the pass's own late links move up by the marker's index, and the marker again stays late.
        resolvesegment::addLateLinks(seg.lateLinks, lateExpansion->lateLinks, linkIndex);
        resolvesegment::setLateLink(seg.lateLinks, linkIndex + int(spliced.size()) - 1,
                                    resolvesegment::LateLink::Why::RepeatPass);
    }
    if (lateExpansion) {
        // t8-818b: the late pass was expanded from index 0, so each of its RepeatEach tables moves up by the
        // marker's index, and its groups get ids above every group the segment already holds.
        const linkexpand::ExpansionState &late = *lateExpansion;
        int groupBase = 0;
        const auto above = [&groupBase](int group) { groupBase = qMax(groupBase, group + 1); };
        for (const auto &each : std::as_const(seg.repeatPass)) {
            above(each.first);
        }
        for (auto it = seg.repeatPassPlayers.cbegin(); it != seg.repeatPassPlayers.cend(); ++it) {
            above(it.key());
        }
        for (auto it = seg.repeatPassCards.cbegin(); it != seg.repeatPassCards.cend(); ++it) {
            above(it.key());
        }
        for (auto it = seg.repeatLoopGates.cbegin(); it != seg.repeatLoopGates.cend(); ++it) {
            above(it.key());
        }
        for (const int group : std::as_const(seg.repeatPassImprinted)) {
            above(group);
        }
        for (const int group : std::as_const(seg.repeatPassClear)) {
            above(group);
        }
        for (auto it = late.repeatPass.cbegin(); it != late.repeatPass.cend(); ++it) {
            seg.repeatPass.insert(linkIndex + it.key(), {it->first + groupBase, it->second});
        }
        for (auto it = late.repeatPassPlayers.cbegin(); it != late.repeatPassPlayers.cend(); ++it) {
            seg.repeatPassPlayers.insert(it.key() + groupBase, it.value());
        }
        for (auto it = late.repeatPassCards.cbegin(); it != late.repeatPassCards.cend(); ++it) {
            seg.repeatPassCards.insert(it.key() + groupBase, it.value());
        }
        for (auto it = late.repeatLoopGates.cbegin(); it != late.repeatLoopGates.cend(); ++it) {
            seg.repeatLoopGates.insert(it.key() + groupBase, it.value());
        }
        for (const int group : late.repeatPassImprinted) {
            seg.repeatPassImprinted.insert(group + groupBase);
        }
        for (const int group : late.repeatPassClear) {
            seg.repeatPassClear.insert(group + groupBase);
        }
    }
    // linkIndex is a by-value parameter; the caller steps its own index back so the loop's ++ lands on the first
    // spliced link (or on what followed a dropped marker).
    return std::nullopt;
}

std::optional<QString> planEachNoted(Context &ctx, int linkIndex, bool *stop)
{
    resolvesegment::SegmentContext &seg = ctx.seg;
    const QList<rules::ScriptAbility> &supportedLinks = seg.supportedLinks;
    const rules::CardFace &face = seg.face;
    Server_Game *game = ctx.game;
    Server_Card *card = ctx.card;
    Server_Player *caster = ctx.caster;
    EffectPlanContext &handlerContext = ctx.handlerContext;
    QList<resolvearms::Step> &steps = ctx.steps;
    RememberedCards &remembered = ctx.remembered;
    const bool allowPause = ctx.allowPause;
    bool &choiceResolvedToNoOp = ctx.choiceResolvedToNoOp;
    int &pausedAtLink = ctx.pausedAtLink;
    QString &pauseApiName = ctx.pauseApiName;
    const QList<Server_Player *> &players = ctx.players;
    const rules::CardScriptLibrary &library = ctx.library;
    Server_Card *sourcePermanent = ctx.sourcePermanent;
    const bool spellAscends = ctx.spellAscends;
    const auto &spliceAt = ctx.spliceAt;
    // NOTED-LOOP: `RepeatPlayers$ Player.NotedFor<name>` was left as a marker; the Bookkeeping links (and the
    // GenericChoice branches spliced before this point) that noted the players are planned now, so the
    // planned notes are read: one pass per noted player, in turn order. Nobody noted: no pass, and the
    // marker's own SubAbility still runs.
    const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(supportedLinks.at(linkIndex), face.svars);
    QList<Server_Player *> named;
    if (plan.fromImprintedOwners) {
        // `RepeatPlayers$ ImprintedOwner`: one pass per distinct owner of the imprinted cards. A card an
        // earlier planned step moves (a cast) is only where it lands once that step has run, so the resolve
        // pauses at the marker and the resumed segment reads the source's own imprint.
        if (!steps.isEmpty()) {
            if (!allowPause) {
                gaplog::noteResolveGap(
                    game, QStringLiteral("refused:resolve"), card->getName(), {}, QStringLiteral("RepeatEach"),
                    QStringLiteral("repeat:RepeatEach.imprinted-no-pause"), QStringLiteral("resolve"));
                return QStringLiteral("the cards this effect repeats for can't be worked out before the "
                                      "earlier effects run, and the server can't stop here; resolve it by "
                                      "hand");
            }
            pausedAtLink = linkIndex;
            pauseApiName = QStringLiteral("RepeatEach");
            *stop = true;
            return std::nullopt;
        }
        QList<Server_Player *> owners;
        (void)definedresolver::resolveImprintedHolders(true, handlerContext, owners); // none imprinted: no pass
        for (Server_Player *p : players) {
            if (owners.contains(p) && !p->getConceded()) {
                named.append(p);
            }
        }
    } else {
        const rules::PlayerSpec notedSpec = rules::PlayerSpec::parse(plan.playersForm);
        QSet<int> notedIds = remembered.notedPlanned.contains(notedSpec.notedName)
                                 ? remembered.notedPlanned.value(notedSpec.notedName)
                                 : game->notedPlayers(notedSpec.notedName);
        for (Server_Player *p : players) {
            if (notedIds.contains(p->getPlayerId()) && !p->getConceded()) {
                named.append(p);
            }
        }
    }
    if (!plan.startingWith.isEmpty()) {
        named = effectsupport::inTurnOrderFrom(game, named, caster, plan.startingWith == QLatin1String("Opponent"));
    }
    QList<rules::ScriptAbility> spliced;
    QList<int> passOf;
    QList<Server_Player *> passPlayers;
    bool countRefused = false;
    for (Server_Player *p : named) {
        // t8-980: a per-pass count (Imposing Grandeur's commander mana value) is read for the pass player
        // now; the rules side only lets through counts the pass's own links can't change.
        const auto stat = [&](const QString &name) {
            int value = 0;
            if (!name.contains(QLatin1Char('$'))) {
                countRefused = true; // a hand/life stat is read where the pass is planned, not here
                return 0;
            }
            EffectPlanContext countContext;
            countContext.game = game;
            countContext.caster = caster;
            countContext.library = &library;
            countContext.spell = card;
            countContext.svars = !plan.countSvars.isEmpty() ? &plan.countSvars : &face.svars;
            countContext.resolveCardOwners = true;
            countContext.sourcePermanent = sourcePermanent;
            countContext.players = players;
            countContext.plannedAscend = spellAscends;
            countContext.targetPlayer = p;
            countContext.remembered = &remembered;
            rules::ScriptAbility counted;
            counted.params.append({QStringLiteral("Amount"), name});
            if (!effectsupport::amountOf(counted, QStringLiteral("Amount"), countContext, &value)) {
                countRefused = true;
            }
            return qMax(0, value);
        };
        for (const rules::ScriptAbility &eachLink : plan.instantiate(p->getPlayerId(), stat)) {
            spliced.append(eachLink);
            passOf.append(int(passPlayers.size()));
        }
        passPlayers.append(p);
    }
    if (countRefused) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {},
                               QStringLiteral("RepeatEach"), QStringLiteral("repeat:RepeatEach.noted-amount"),
                               QStringLiteral("resolve"));
        return QStringLiteral("this repeats an effect with a per-player count, which the server can't plan "
                              "yet; resolve it by hand");
    }
    if (spliced.size() > effectsupport::kMaxRepeatLinks) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {},
                               QStringLiteral("RepeatEach"), QStringLiteral("repeat:RepeatEach.too-many"),
                               QStringLiteral("resolve"));
        return QStringLiteral("this repeats too many effects to plan; resolve it by hand");
    }
    int group = 0;
    for (auto it = seg.repeatPass.cbegin(); it != seg.repeatPass.cend(); ++it) {
        group = qMax(group, it.value().first + 1);
    }
    for (auto it = seg.repeatPassPlayers.cbegin(); it != seg.repeatPassPlayers.cend(); ++it) {
        group = qMax(group, it.key() + 1);
    }
    for (auto it = seg.repeatPassCards.cbegin(); it != seg.repeatPassCards.cend(); ++it) {
        group = qMax(group, it.key() + 1);
    }
    if (!spliced.isEmpty()) {
        seg.repeatPassPlayers[group] = passPlayers;
        if (plan.fromNoted && plan.clearRememberedBeforeLoop) {
            seg.repeatPassClear.insert(group); // each pass starts and ends with its own players only
        }
    } else {
        choiceResolvedToNoOp = true;
    }
    spliceAt(linkIndex, spliced, &passOf, group);
    return std::nullopt;
}

std::optional<QString> planEachRemembered(Context &ctx, int linkIndex, bool *stop)
{
    resolvesegment::SegmentContext &seg = ctx.seg;
    const QList<rules::ScriptAbility> &supportedLinks = seg.supportedLinks;
    const rules::CardFace &face = seg.face;
    Server_Game *game = ctx.game;
    Server_Card *card = ctx.card;
    Server_Player *caster = ctx.caster;
    EffectPlanContext &handlerContext = ctx.handlerContext;
    QList<resolvearms::Step> &steps = ctx.steps;
    RememberedCards &remembered = ctx.remembered;
    PromptCursor &prompts = ctx.prompts;
    const bool allowPause = ctx.allowPause;
    bool &choiceResolvedToNoOp = ctx.choiceResolvedToNoOp;
    int &pausedAtLink = ctx.pausedAtLink;
    QString &pauseApiName = ctx.pauseApiName;
    const QList<Server_Player *> &players = ctx.players;
    const rules::CardScriptLibrary &library = ctx.library;
    Server_Card *sourcePermanent = ctx.sourcePermanent;
    const bool &shownDraw = ctx.shownDraw;
    const auto &plannedDrawn = ctx.plannedDrawn;
    const auto &spliceAt = ctx.spliceAt;
    // REPEAT-REMEMBERED: a RepeatEach over `DefinedCards$ Remembered | DirectRemembered | ChosenCard` was
    // left as a marker (see the splice before planning). The cards the earlier links remembered or chose are
    // known now, while those links are planned but not yet run: the marker becomes one pass of its chain per
    // card, and the loop carries on at the first spliced link. Every index-keyed table after the marker moves
    // with it.
    const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(supportedLinks.at(linkIndex), face.svars);
    const auto refuseRepeat = [&](const QString &key, const QString &why) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {},
                               QStringLiteral("RepeatEach"), key, QStringLiteral("resolve"));
        return why;
    };
    if (!plan.deferred || !(plan.fromRemembered || plan.fromChosen || plan.fromImprinted)) {
        return refuseRepeat(QStringLiteral("repeat:RepeatEach.unspliced"),
                            QStringLiteral("this repeated effect can't be planned; resolve it by hand"));
    }
    if (plan.fromRemembered && !plan.fromChosen && !plan.fromImprinted && !remembered.pendingTokenGroups.isEmpty()) {
        // A remembered loop after a `Token | RememberTokens$ True` link (Goldwardens' Gambit): the tokens
        // exist only once that link's steps run. Pause before the loop where the plan can stop, then splice
        // its passes in the resumed segment once the real tokens are remembered.
        if (allowPause) {
            pausedAtLink = linkIndex;
            pauseApiName = QStringLiteral("RepeatEach");
            *stop = true;
            return std::nullopt;
        }
        return refuseRepeat(QStringLiteral("repeat:RepeatEach.remembered-tokens"),
                            QStringLiteral("the cards this effect repeats for can't be worked out before the "
                                           "earlier effects run; resolve it by hand"));
    }
    if (plan.fromImprinted && !steps.isEmpty()) {
        // `RepeatCards$ Card.IsImprinted` after a dig: the found cards are only where they landed (and under
        // their live controller) once the earlier steps have run, so the resolve pauses here and the marker
        // is spliced in the resumed segment. Never guess a card's zone or controller.
        if (!allowPause) {
            return refuseRepeat(QStringLiteral("repeat:RepeatEach.imprinted-no-pause"),
                                QStringLiteral("the cards this effect repeats for can't be worked out before "
                                               "the earlier effects run, and the server can't stop here; "
                                               "resolve it by hand"));
        }
        pausedAtLink = linkIndex;
        pauseApiName = QStringLiteral("RepeatEach");
        *stop = true;
        return std::nullopt;
    }
    // CHOSEN-STATE: a `DefinedCards$ ChosenCard` loop is on the cards an earlier ChooseCard of this resolve
    // planned; the remembered set is not involved.
    QList<Server_Card *> subjects = plan.fromChosen      ? remembered.chosen
                                    : plan.fromImprinted ? remembered.imprinted
                                                         : remembered.cards;
    QString blocker;
    if (plan.fromImprinted) {
        // Only this resolve's imprinted cards (remembered.imprinted), never the ones earlier activations left
        // on the source permanent.
        blocker = effectsupport::imprintedRepeatBlocker(supportedLinks, linkIndex, remembered.imprinted,
                                                        plan.over == rules::RepeatEachPlan::Over::Types);
    } else if (plan.fromChosen) {
        blocker = remembered.chosenProduced ? QString() : QStringLiteral("repeat:RepeatEach.chosen-no-producer");
    } else {
        // VOTE-COUNTS: a card vote that kept every voted card was expanded away before this marker, so the
        // links before it hold no producer; its counts say the cards were remembered, and they stay where
        // they were voted for (the vote reads the battlefield or a graveyard, and nothing has run yet).
        const bool votedCards = plan.amountFromVotes && remembered.votedAll;
        blocker = !remembered.pendingTokenGroups.isEmpty() ? QStringLiteral("repeat:RepeatEach.remembered-tokens")
                  : votedCards                             ? QString()
                               : effectsupport::rememberedRepeatBlocker(supportedLinks, linkIndex, remembered.cards);
    }
    if (!blocker.isEmpty()) {
        return refuseRepeat(blocker, QStringLiteral("the cards this effect repeats for can't be worked out "
                                                    "before the earlier effects run; resolve it by hand"));
    }
    if (plan.fromImprinted) {
        // The cards are real now: read each one's zone and controller live, keep those in the loop's zones that
        // the selector matches as imprinted cards.
        const rules::ValidSelector selector = rules::ValidSelector::parse(
            plan.over == rules::RepeatEachPlan::Over::Types ? plan.typesValid : plan.cardsValid);
        QList<Server_Card *> matching;
        for (Server_Card *each : std::as_const(subjects)) {
            if (!plan.zones.contains(each->getZone()->getName())) {
                continue;
            }
            rules::CardFacts facts = factsOf(library, each, each->getZone()->getPlayer() == caster, false);
            facts.imprintedKnown = true;
            facts.isImprinted = true;
            const rules::Match m = selector.matches(facts);
            if (m == rules::Match::Unknown) {
                return refuseRepeat(QStringLiteral("repeat:RepeatEach.cards-unknown"),
                                    QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                                        .arg(nameOf(each), plan.cardsValid));
            }
            if (m == rules::Match::Yes) {
                matching.append(each);
            }
        }
        subjects = matching;
        if (subjects.isEmpty()) {
            choiceResolvedToNoOp = true; // nothing was found: no pass, no prompt
        }
    } else if (plan.over == rules::RepeatEachPlan::Over::Cards) {
        // #2586: `RepeatCards$ Card.greatestRememberedCMC`: the remembered cards the selector matches. Forge
        // looks for them after the earlier links ran, so a card's controller is then its owner. Only a card
        // still in a hand (a planned discard) is sure to give that player here.
        const rules::ValidSelector selector = rules::ValidSelector::parse(plan.cardsValid);
        const serverrules::RefCardsScope memoryRefs(nullptr, false, nullptr, false, &remembered.cards);
        QList<Server_Card *> matching;
        for (Server_Card *each : std::as_const(subjects)) {
            // T8-789: the permanents a TapAll tapped are still on the battlefield, under their controller.
            const bool tappedOnTable = plan.cardStats && each->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
            if (each->getZone()->getName() != QLatin1String(ZoneNames::HAND) && !tappedOnTable) {
                return refuseRepeat(QStringLiteral("repeat:RepeatEach.remembered-controller-unknown"),
                                    QStringLiteral("the cards this effect repeats for can't be worked out "
                                                   "before the earlier effects run; resolve it by hand"));
            }
            rules::CardFacts facts = factsOf(library, each, each->getZone()->getPlayer() == caster, false);
            facts.rememberedKnown = true;
            facts.isRemembered = true;
            const rules::Match m = selector.matches(facts);
            if (m == rules::Match::Unknown) {
                return refuseRepeat(QStringLiteral("repeat:RepeatEach.cards-unknown"),
                                    QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                                        .arg(nameOf(each), plan.cardsValid));
            }
            if (m == rules::Match::Yes) {
                matching.append(each);
            }
        }
        subjects = matching;
    } else if (!plan.definedValid.isEmpty()) {
        // `DefinedCards$ Remembered.<selector>`: only the remembered cards the selector matches get a pass.
        // The earlier links are planned but not run, so a card is read where it was (last-known state).
        const rules::ValidSelector selector = rules::ValidSelector::parse(plan.definedValid);
        QList<Server_Card *> matching;
        for (Server_Card *each : std::as_const(subjects)) {
            rules::CardFacts facts = factsOf(library, each, each->getZone()->getPlayer() == caster, false);
            facts.rememberedKnown = true;
            facts.isRemembered = true;
            const rules::Match m = selector.matches(facts);
            if (m == rules::Match::Unknown) {
                return refuseRepeat(QStringLiteral("repeat:RepeatEach.cards-unknown"),
                                    QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                                        .arg(nameOf(each), plan.definedValid));
            }
            if (m == rules::Match::Yes) {
                matching.append(each);
            }
        }
        subjects = matching;
    }
    if (subjects.isEmpty() && plan.amountFromVotes) {
        // VOTE-COUNTS: nobody had a card to vote for, so no pass runs; that is a resolution that does nothing,
        // not a chain with no producer.
        choiceResolvedToNoOp = true;
    }
    if (plan.chooseOrder && subjects.size() > 1) {
        // ChooseOrder$ True on a remembered loop: the caster orders the cards before the passes are
        // planned, the same question the targeted and RepeatCards splices ask.
        PromptSpec spec;
        spec.kind = PromptSpec::OrderCards;
        spec.min = int(subjects.size());
        spec.max = int(subjects.size());
        spec.text = QStringLiteral("Choose the order to repeat the effect for these cards (first happens first)");
        bool showsDraw = false;
        for (Server_Card *each : std::as_const(subjects)) {
            auto *holder = qobject_cast<Server_Player *>(each->getZone()->getPlayer());
            const int ownerId = holder->getPlayerId();
            PromptOption o;
            o.key = QStringLiteral("c%1_%2").arg(ownerId).arg(each->getId());
            o.label = nameOf(each);
            o.playerId = ownerId;
            o.zoneName = each->getZone()->getName();
            o.cardId = each->getId();
            if (plannedDrawn.value(holder).contains(each)) {
                o.zoneName = ZoneNames::HAND; // it will be in the hand when the prompt is answered
                showsDraw = true;
            } else if (each->getZone()->getType() == ServerInfo_Zone::HiddenZone) {
                // the prompt looks cards up in a hidden library by position
                o.cardId = each->getZone()->getCards().indexOf(each);
            }
            spec.options.append(o);
        }
        QStringList order;
        if (!(showsDraw ? handlerContext.askRevealingDraw : handlerContext.ask)(spec, order)) {
            if (prompts.truncated) {
                *stop = true; // the draw was shown and nobody answered: run the steps planned up to here
                return std::nullopt;
            }
            return QString();
        }
        QList<Server_Card *> ordered;
        for (const QString &key : std::as_const(order)) {
            for (Server_Card *each : std::as_const(subjects)) {
                const int ownerId = each->getZone()->getPlayer()->getPlayerId();
                if (key == QStringLiteral("c%1_%2").arg(ownerId).arg(each->getId())) {
                    ordered.append(each);
                }
            }
        }
        if (ordered.size() != subjects.size()) {
            return refuseRepeat(QStringLiteral("repeat:RepeatEach.order"),
                                QStringLiteral("the order given doesn't cover every card; resolve it by hand"));
        }
        subjects = ordered;
    }
    int group = 0;
    for (auto it = seg.repeatPass.cbegin(); it != seg.repeatPass.cend(); ++it) {
        group = qMax(group, it.value().first + 1);
    }
    if (plan.over == rules::RepeatEachPlan::Over::Types) {
        // REPEAT-TYPES (CR 205.2a, 608.2c): one pass per distinct card type among the pool's cards, in the
        // order they first appear (an arbitrary order: the rules set none); a card of several types counts for
        // each. The type stands in for `ChosenType` in the pass's links (the pass is written out, so nothing
        // reads a chosen type while it runs).
        static const QStringList cardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                              "Kindred",  "Land",   "Planeswalker", "Sorcery",     "Tribal"};
        QStringList types;
        for (Server_Card *each : std::as_const(subjects)) {
            const rules::CardFacts facts = factsOf(library, each, each->getZone()->getPlayer() == caster, false);
            if (!facts.typesKnown) {
                return refuseRepeat(QStringLiteral("repeat:RepeatEach.types-unknown"),
                                    QStringLiteral("can't tell the types of %1; resolve it by hand").arg(nameOf(each)));
            }
            for (const QString &type : facts.types) {
                if (cardTypes.contains(type) && !types.contains(type)) {
                    types.append(type);
                }
            }
        }
        if (types.isEmpty()) {
            choiceResolvedToNoOp = true; // no card in the pool: no pass
        }
        QList<rules::ScriptAbility> typeSpliced;
        QList<int> typePassOf;
        static const QRegularExpression chosenTypeWord(QStringLiteral("\\bChosenType\\b"));
        for (int typePass = 0; typePass < types.size(); ++typePass) {
            for (rules::ScriptAbility eachLink : plan.chain) {
                for (auto &pair : eachLink.params) {
                    const bool framesType = pair.second.contains(chosenTypeWord);
                    pair.second.replace(chosenTypeWord, types.at(typePass));
                    // CR 608.2c: a card an earlier pass picked is not offered for another type.
                    if (framesType && typePass > 0 && pair.first == QLatin1String("Choices")) {
                        pair.second += QStringLiteral("+!IsRemembered");
                    }
                }
                typeSpliced.append(eachLink);
                typePassOf.append(typePass);
            }
        }
        if (typeSpliced.size() > effectsupport::kMaxRepeatLinks) {
            return refuseRepeat(QStringLiteral("repeat:RepeatEach.too-many"),
                                QStringLiteral("this repeats too many effects to plan; resolve it by hand"));
        }
        seg.repeatPassCards[group] = {};
        if (prompts.truncated) {
            *stop = true;
            return std::nullopt;
        }
        spliceAt(linkIndex, typeSpliced, &typePassOf, group);
        return std::nullopt;
    }
    QList<rules::ScriptAbility> spliced;
    QList<int> passOf;              // for each spliced link, its pass
    QList<Server_Card *> passCards; // each pass's own subject, recorded as the pass is built
    int pass = 0;
    if (plan.amountFromVotes) {
        // VOTE-COUNTS: each pass reads its card's votes; a card the vote did not keep a count for stops the
        // plan instead of running with a made-up number.
        for (Server_Card *each : subjects) {
            if (!remembered.voteCounts.contains(each)) {
                return refuseRepeat(QStringLiteral("repeat:RepeatEach.votes-unknown"),
                                    QStringLiteral("the votes this effect repeats for can't be worked out; "
                                                   "resolve it by hand"));
            }
        }
    }
    if (plan.damageFromCard) {
        // The damage is dealt by each pass's card; its keywords are read live by the damage planner. A card
        // whose keywords can't be read stays manual.
        for (Server_Card *each : subjects) {
            const rules::CardFacts facts = factsOf(library, each, each->getZone()->getPlayer() == caster, false);
            if (!facts.keywordsKnown) {
                return refuseRepeat(QStringLiteral("repeat:RepeatEach.damage-source"),
                                    QStringLiteral("can't tell what %1 does when it deals damage; resolve it "
                                                   "by hand")
                                        .arg(nameOf(each)));
            }
        }
    }
    // `ChoosePlayer | Choices$ Opponent.!IsRemembered` inside an imprinted-card loop (Dack Fayden, Helping
    // Hand): the caster is asked once per card, each time without the opponents picked for earlier cards; when
    // every opponent has been picked a new round starts with all of them. The pick is written into that pass's
    // links.
    QList<Server_Player *> pickedOpponents;
    bool pickPending = false; // a question is open or the answers ran out: plan again with them
    for (Server_Card *each : subjects) {
        // T8-789: a per-card amount reads the card's live stats (the permanent is on the battlefield).
        const rules::CardFacts eachFacts = factsOf(library, each, each->getZone()->getPlayer() == caster, false);
        const auto eachStat = [&eachFacts](const QString &stat) {
            return stat == QLatin1String("CardPower")       ? eachFacts.power
                   : stat == QLatin1String("CardToughness") ? eachFacts.toughness
                                                            : eachFacts.cmc;
        };
        for (rules::ScriptAbility eachLink :
             plan.instantiateCard(each->getZone()->getPlayer()->getPlayerId(),
                                  plan.cardStats ? std::function<int(const QString &)>(eachStat)
                                                 : std::function<int(const QString &)>())) {
            if (plan.amountFromVotes) {
                eachLink = voteexpand::withVotes(eachLink, remembered.voteCounts.value(each));
            }
            // Deferred RepeatEach skips expandLink, so an optional Attach choice has not been asked yet.
            if (eachLink.api == QLatin1String("Attach") && rules::LateRepeatLinkSpec(eachLink).hasChoices() &&
                rules::LateRepeatLinkSpec(eachLink).optional().trimmed() == QLatin1String("True")) {
                eachLink.params.append({QStringLiteral("OptionalChoiceUnasked"), QStringLiteral("1")});
            }
            spliced.append(eachLink);
            passOf.append(pass);
        }
        if (plan.fromImprinted) {
            int pickAt = -1;
            for (int at = int(spliced.size()) - 1; at >= 0 && passOf.at(at) == pass; --at) {
                if (rules::isPerPassOpponentPick(spliced.at(at))) {
                    pickAt = at;
                }
            }
            if (pickAt >= 0) {
                const rules::ScriptAbility pickLink = spliced.at(pickAt);
                const auto choosable = [&]() {
                    QList<Server_Player *> out;
                    for (Server_Player *p : players) {
                        if (p != caster && !p->getConceded() && !pickedOpponents.contains(p)) {
                            out.append(p);
                        }
                    }
                    return out;
                };
                QList<Server_Player *> open = choosable();
                if (open.isEmpty()) {
                    pickedOpponents.clear(); // every opponent has been picked: a new round
                    open = choosable();
                }
                if (open.isEmpty()) {
                    return refuseRepeat(QStringLiteral("repeat:RepeatEach.choose-player-none"),
                                        QStringLiteral("there is no player to choose"));
                }
                PromptSpec spec;
                spec.kind = PromptSpec::PickPlayer;
                spec.text = rules::LateRepeatLinkSpec(pickLink).choiceTitle(QStringLiteral("Choose a player"));
                const Server_Player *about = each->getZone()->getPlayer() == caster ? caster : nullptr;
                if (about) {
                    spec.text += QStringLiteral(" (for %1)").arg(nameOf(each));
                }
                for (Server_Player *p : std::as_const(open)) {
                    spec.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                         QString::fromStdString(p->getUserInfo()->name()), p->getPlayerId()});
                }
                QStringList keys;
                if (!handlerContext.ask(spec, keys)) {
                    pickPending = true;
                    break;
                }
                Server_Player *picked = findLivePlayer(game, keys.value(0).mid(1).toInt());
                if (!picked || !open.contains(picked)) {
                    return refuseRepeat(QStringLiteral("repeat:RepeatEach.choose-player-answer"),
                                        QStringLiteral("that isn't a player this can choose; resolve it by "
                                                       "hand"));
                }
                pickedOpponents.append(picked);
                spliced.removeAt(pickAt);
                passOf.removeAt(pickAt);
                for (int at = 0; at < spliced.size(); ++at) {
                    if (passOf.at(at) != pass) {
                        continue;
                    }
                    for (auto &pair : spliced[at].params) {
                        const QString word = pair.second.trimmed();
                        if (word == QLatin1String("ChosenPlayer") || word == QLatin1String("Player.Chosen")) {
                            pair.second = QStringLiteral("%1:%2")
                                              .arg(QLatin1String(rules::kRememberedPlayer))
                                              .arg(picked->getPlayerId());
                        }
                    }
                }
            }
        }
        passCards.append(each);
        ++pass;
    }
    if (pickPending) {
        if (prompts.truncated) {
            *stop = true;
            return std::nullopt;
        }
        // An open question pauses the resolve; a refused ask (a stale choice, no cursor) must surface.
        return prompts.needed.valid ? QString() : prompts.refusal;
    }
    // UnlessCost$ on a pass body: the links were spliced after the expansion's unless step ran, so each pass
    // asks its payer here, the same question and the same payment links, and the link reaches its handler
    // stripped. A cost or payer the reduced form can't ask (mana, a free X, other payers) stays as written.
    // The passes are asked up front, so life an earlier pass paid is taken off before a later pass is asked;
    // a payer asked to pay any other part twice stays manual (what is left of it is not tracked yet).
    QHash<Server_Player *, int> lifePaid;
    QSet<Server_Player *> otherPaid;
    for (int at = 0; at < spliced.size(); ++at) {
        const rules::ScriptAbility withUnless = spliced.at(at);
        rules::UnlessSpec unless = rules::UnlessSpec::parse(withUnless, &face.svars);
        if (!unless.isSupported() || !unless.hasPart || unless.hasMana || unless.variable || !unless.xText.isEmpty() ||
            !unless.perCounter.isEmpty() || unless.mandatory || unless.stopsChain ||
            unless.resolveSubs != rules::UnlessSpec::SubsRun::Always ||
            (unless.payer != rules::UnlessSpec::Payer::You && unless.payer != rules::UnlessSpec::Payer::Triggering)) {
            continue;
        }
        bool amountsLiteral = !rules::UnlessSpec::isVariableAmount(unless.part);
        for (const rules::CostPart &extra : std::as_const(unless.extraParts)) {
            amountsLiteral = amountsLiteral && !rules::UnlessSpec::isVariableAmount(extra);
        }
        Server_Player *payer = caster;
        if (unless.payer == rules::UnlessSpec::Payer::Triggering) {
            payer = card->getOfferedEventPlayer() >= 0
                        ? effecthandlers::findLivePlayer(game, card->getOfferedEventPlayer())
                        : nullptr;
        }
        if (!amountsLiteral) {
            continue;
        }
        // The question comes before the link's own Condition is read, so a conditional pass could ask for a
        // payment that buys nothing: left to the players.
        if (std::any_of(withUnless.params.cbegin(), withUnless.params.cend(),
                        [](const auto &pair) { return pair.first.startsWith(QLatin1String("Condition")); })) {
            return refuseRepeat(QStringLiteral("repeat:RepeatEach.unless-condition"),
                                QStringLiteral("this asks for a payment in a conditional step; resolve it by "
                                               "hand"));
        }
        QList<rules::CostPart> parts{unless.part};
        parts.append(unless.extraParts);
        int lifeCost = 0;
        bool otherCost = false;
        for (const rules::CostPart &part : std::as_const(parts)) {
            if (part.kind == QLatin1String("PayLife")) {
                lifeCost += part.amount;
            } else {
                otherCost = true;
            }
        }
        if (payer && otherCost && otherPaid.contains(payer)) {
            continue;
        }
        bool paid = false;
        if (payer && !payer->getConceded() &&
            (lifeCost == 0 || payer->getLifeTotal() - lifePaid.value(payer) >= lifeCost)) {
            const TriggerEventRecord *offerEvent = card->isOfferedTrigger() ? &card->getOfferedEvent() : nullptr;
            const QString costText = unless.partText();
            if (unlessPartPayable(unless, library, payer, caster, sourcePermanent, offerEvent)) {
                QString promptText =
                    unless.switched
                        ? QStringLiteral("Pay %1 to get the effect of %2?").arg(costText, nameOf(card))
                        : QStringLiteral("Pay %1, or the effect of %2 happens?").arg(costText, nameOf(card));
                // Name the pass's card, but only to the player who holds it: it may be in a hidden zone.
                bool hidesCard = false;
                const Server_Card *about = passCards.value(passOf.at(at), nullptr);
                if (about && about->getZone()->getPlayer() == payer) {
                    promptText += QStringLiteral(" (for %1)").arg(nameOf(about));
                    hidesCard = !effectsupport::isPublicCard(about);
                }
                PromptSpec spec = twoOptionPrompt(PromptSpec::UnlessPay, payer->getPlayerId(), promptText,
                                                  QStringLiteral("pay"), QStringLiteral("decline"),
                                                  QStringLiteral("Pay %1").arg(costText), QStringLiteral("Don't pay"));
                spec.hidesAmounts = hidesCard;
                QStringList keys;
                if (!(shownDraw ? handlerContext.askRevealingDraw : handlerContext.ask)(spec, keys)) {
                    if (prompts.truncated) {
                        break;
                    }
                    return prompts.refusal; // the question is open: the resolve is planned again with it
                }
                paid = keys.value(0) == QLatin1String("pay");
            }
        }
        const int passNo = passOf.at(at);
        QList<rules::ScriptAbility> replacement;
        if (paid) {
            lifePaid[payer] += lifeCost;
            if (otherCost) {
                otherPaid.insert(payer);
            }
            const int named = unless.payer == rules::UnlessSpec::Payer::You ? -1 : payer->getPlayerId();
            // t8-838: a pass pays a Forage with the Food when there is one, else the graveyard cards.
            const rules::UnlessSpec::ForageChoice forage =
                unless.hasForage() && !forageOptionsOf(library, payer, sourcePermanent).food
                    ? rules::UnlessSpec::ForageChoice::ExileThree
                    : rules::UnlessSpec::ForageChoice::SacrificeFood;
            for (const rules::ScriptAbility &payment : unless.paymentLinks(named, forage)) {
                replacement.append(payment);
            }
        }
        const bool runs = unless.switched ? paid : !paid;
        replacement.append(runs ? rules::UnlessSpec::stripped(withUnless) : rules::LinkBuilder::db("Nothing").build());
        spliced.removeAt(at);
        passOf.removeAt(at);
        for (int k = 0; k < replacement.size(); ++k) {
            spliced.insert(at + k, replacement.at(k));
            passOf.insert(at + k, passNo);
        }
        at += int(replacement.size()) - 1;
        if (!runs) {
            choiceResolvedToNoOp = true;
        }
    }
    if (spliced.size() > effectsupport::kMaxRepeatLinks) {
        return refuseRepeat(QStringLiteral("repeat:RepeatEach.too-many"),
                            QStringLiteral("this repeats too many effects to plan; resolve it by hand"));
    }
    seg.repeatPassCards[group] = passCards; // each pass's own subject, as the pass order
    if (plan.useImprinted) {
        seg.repeatPassImprinted.insert(group);
    }
    if (plan.clearRemembered) {
        seg.repeatPassClear.insert(group);
    }
    if (prompts.truncated) {
        *stop = true;
        return std::nullopt;
    }
    spliceAt(linkIndex, spliced, &passOf, group);
    return std::nullopt;
}

} // namespace

std::optional<QString> plan(Context &ctx, int linkIndex, bool *stop)
{
    const rules::ScriptAbility &link = ctx.seg.supportedLinks.at(linkIndex);
    if (link.api == QLatin1String("Repeat")) {
        return planMarker(ctx, linkIndex, stop);
    }
    const rules::RepeatEachPlan each = rules::RepeatEachPlan::parse(link, ctx.seg.face.svars);
    if (each.fromNoted || each.fromImprintedOwners) {
        return planEachNoted(ctx, linkIndex, stop);
    }
    return planEachRemembered(ctx, linkIndex, stop);
}

} // namespace laterepeat
