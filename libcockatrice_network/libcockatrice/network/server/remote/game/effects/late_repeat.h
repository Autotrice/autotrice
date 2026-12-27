#ifndef SERVER_LATE_REPEAT_H
#define SERVER_LATE_REPEAT_H

// The Repeat marker of a resolve plan (RP1 / t8-818a): once the first pass is planned, the marker measures the planned
// state and splices another pass (a late pass is expanded like the first) and the marker again, or drops itself.
// Moved out of the free function runResolveSegment (server_card_effects.cpp) as is; the planner's locals come in by
// reference. Header-only because a new .cpp in this target trips the CMake workaround for #3311.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "link_expand.h"
#include "resolve_arms.h"
#include "segment_context.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <functional>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/paused_pick.h>
#include <libcockatrice/rules/repeat_each.h>
#include <memory>
#include <optional>

class GameEventStorage;
class Server_Card;
class Server_Game;
class Server_Player;

namespace laterepeat
{

struct Context
{
    resolvesegment::SegmentContext &seg;
    Server_Game *game;
    Server_Card *card;
    Server_Player *caster;
    EffectPlanContext &handlerContext;
    QList<resolvearms::Step> &steps;
    RememberedCards &remembered;
    PromptCursor &prompts;
    GameEventStorage &ges;
    bool allowPause;
    bool &choiceResolvedToNoOp;
    bool &optionalRepeatSeen;
    bool &repeatLimitHit;
    int &pausedAtLink;
    QString &pauseApiName;
    // Copied into the std::function; equivalent, as the caller's lambda captures by reference and still updates
    // seg.answersUsed.
    std::function<bool(const PromptSpec &, QStringList &)> ask;
    /// SpliceAt of the planner, with every argument given. The caller's 4-argument call relies on keepAt defaulting to
    /// 0.
    std::function<void(int marker, const QList<rules::ScriptAbility> &spliced, const QList<int> *passOf, int group)>
        spliceAt;
    /// Appends the planned step that pays an unless cost.
    std::function<void(Server_Player *payer, rules::ManaPool spend)> addPayment;
};

/// Plans the Repeat marker at @p linkIndex. A value is the refusal to return from the resolve; none: the marker was
/// spliced (the caller steps back to the first spliced link), or, with @p paused set, the plan stops at the marker.
inline std::optional<QString> planMarker(Context &ctx, int linkIndex, bool *paused)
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
    const int passes = markerLink.param(QStringLiteral("__RepeatPass")).toInt();
    const int links = markerLink.param(QStringLiteral("__RepeatLinks")).toInt();
    QString why;
    effectsupport::RepeatVerdict verdict = effectsupport::RepeatVerdict::Refuse;
    const bool optional = rules::isOptionalRepeat(markerLink);
    // a fixed-count Repeat whose pass asks an optional discard: paused at the marker like an optional one,
    // but nobody is asked whether to go on
    const bool silent = !optional && rules::passAsks(markerLink, face.svars);
    optionalRepeatSeen = optionalRepeatSeen || optional || silent;
    if (markerLink.has(QStringLiteral("__RepeatAsk"))) {
        verdict = effectsupport::RepeatVerdict::Again; // measured before the pause; the answer is due now
    } else if (passes > 0) {
        // t8-988: a resumed segment that opens on the marker plans on the live board: the pass has run, so
        // the stop is measured on the board it left. Anywhere else the pass is only planned.
        const bool liveMarker = seg.isResume && steps.isEmpty();
        verdict = effectsupport::repeatVerdict(markerLink, handlerContext, passes, &why, liveMarker);
        // The pass pauses before an imprinted card's optional move (Tainted Pact's shape), so it is run pass
        // by pass. Primal Surge's remembered move keeps its own planned stop.
        bool pausedPass = false;
        for (QString key = markerLink.param(QStringLiteral("RepeatSubAbility")).trimmed();
             !key.isEmpty() && !pausedPass;) {
            const rules::ScriptAbility inPass = rules::ScriptAbility::parse(face.svars.value(key));
            pausedPass = rules::asksImprintedExileMove(inPass);
            key = inPass.isValid() ? inPass.param(QStringLiteral("SubAbility")).trimmed() : QString();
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
            gaplog::recordGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, QStringLiteral("Repeat"),
                              QStringLiteral("repeat:optional-no-pause"), QStringLiteral("resolve"));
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
        PromptSpec spec;
        spec.kind = PromptSpec::Confirm;
        const QString text = markerLink.param(QStringLiteral("RepeatOptionalMessage")).trimmed();
        spec.text = text.isEmpty() ? QStringLiteral("Repeat this effect?") : text;
        spec.options = {{QStringLiteral("yes"), QStringLiteral("Yes")}, {QStringLiteral("no"), QStringLiteral("No")}};
        spec.responderId = caster->getPlayerId();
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
    if (verdict == effectsupport::RepeatVerdict::Again && markerLink.has(QStringLiteral("__RepeatLate"))) {
        // t8-818a: the next pass holds a coin, die or choice: it is expanded now, like the first, with the
        // roll and question counters where the expansion left them and the SVars the plan has stored so far.
        if (passes >= effectsupport::kMaxOptionalPasses || links > 64) {
            gaplog::recordGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, QStringLiteral("Repeat"),
                              QStringLiteral("repeat:late-pass:limit"), QStringLiteral("resolve"));
            return QStringLiteral("this repeats too many times to plan; resolve it by hand");
        }
        linkexpand::ExpansionState lateState = linkexpand::resumeExpansion(seg, prompts, ges);
        lateState.rollsPlanned = seg.rollsPlanned;
        lateState.offersPlanned = seg.offersPlanned;
        lateState.randomCharmsPlanned = seg.randomCharmsPlanned;
        lateState.unlessPoolLeft = seg.unlessPoolLeft;
        lateState.unlessGraveTaken = seg.unlessGraveTaken;
        lateState.unlessQuestions = seg.unlessQuestions;
        lateState.expansionRemembered = remembered;
        QMap<QString, QString> planned = face.svars;
        if (handlerContext.svars) {
            for (auto it = handlerContext.svars->cbegin(); it != handlerContext.svars->cend(); ++it) {
                planned.insert(it.key(), it.value());
            }
        }
        lateState.expandedSvars = planned;
        lateState.producedSvars = planned;
        const rules::ScriptAbility head = rules::ScriptAbility::parse(
            face.svars.value(markerLink.param(QStringLiteral("RepeatSubAbility")).trimmed()));
        linkexpand::expandLink(lateState, head, 0);
        seg.answersUsed += lateState.answersTaken; // review-G6-L2: the pass's questions are answers this segment used
        if (lateState.halted) {
            return prompts.refusal; // a question is open (needed is set), or the pass can't be worked out
        }
        // t8-818b: a nested RepeatEach's tables are carried over below; a branch or an unless range in a
        // late pass is still not modelled (payments are: t8-818c).
        if (!lateState.branchTags.isEmpty() || !lateState.unlessSubRanges.isEmpty()) {
            gaplog::recordGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, QStringLiteral("Repeat"),
                              QStringLiteral("repeat:late-pass:tables"), QStringLiteral("resolve"));
            return QStringLiteral("this repeated effect can't be planned; resolve it by hand");
        }
        seg.rollsPlanned = lateState.rollsPlanned;
        seg.offersPlanned = lateState.offersPlanned;
        seg.randomCharmsPlanned = lateState.randomCharmsPlanned;
        seg.unlessPoolLeft = lateState.unlessPoolLeft;
        seg.unlessGraveTaken = lateState.unlessGraveTaken;
        seg.unlessQuestions = lateState.unlessQuestions;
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
        for (QString key = markerLink.param(QStringLiteral("RepeatSubAbility")).trimmed(); !key.isEmpty();) {
            const rules::ScriptAbility one = rules::ScriptAbility::parse(face.svars.value(key));
            spliced.append(one);
            key = one.param(QStringLiteral("SubAbility")).trimmed();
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
        gaplog::recordGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, QStringLiteral("Repeat"), why,
                          QStringLiteral("resolve"));
        return why == QLatin1String("repeat:Repeat.too-many")
                   ? QStringLiteral("this repeats too many effects to plan; resolve it by hand")
                   : QStringLiteral("when this effect stops repeating can't be worked out before it runs; "
                                    "resolve it by hand");
    }
    spliceAt(linkIndex, spliced, nullptr, 0);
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

} // namespace laterepeat

#endif
