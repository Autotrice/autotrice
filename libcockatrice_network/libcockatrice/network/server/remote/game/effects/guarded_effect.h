#ifndef COCKATRICE_SERVER_GUARDED_EFFECT_H
#define COCKATRICE_SERVER_GUARDED_EFFECT_H

#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_rules_support.h"
#include "link_condition_gate.h"
#include "resolve_step.h"

#include <QList>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/branch_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/link_facts.h>
#include <libcockatrice/rules/link_specs/guarded_effect_link_spec.h>
#include <libcockatrice/rules/memory_spec.h>
#include <libcockatrice/rules/paused_pick.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <optional>

/**
 * F1-3: a step's condition is measured when that step runs, not when the chain is planned.
 *
 * A link whose `ConditionCheckSVar$` or `ConditionPresent$` family reads something an earlier link of the same resolve
 * changes is planned in full, and its effects are wrapped in a GuardedEffect. The guard reads the board at that moment
 * with a fresh context (the planning one carries predicted tokens and counters, which would count twice), then runs the
 * real effects or does nothing. A skipped guard adds no undo entry, and the effects it runs add theirs to the same
 * record, so the whole chain still undoes as one unit.
 */
namespace linkgate
{

/// The refusal check() gives when a gate reads what an earlier link writes. The resolver turns exactly this into a
/// guard where it can; every other refusal stays.
const QString &dependsOnEarlier();

/// Measures the gate of @p links[@p index] the way check() does but as if no earlier link had run: for a guard that
/// reads the live board when the step runs (or, at planning, to find out whether the gate can be read at all). Returns
/// an empty string (the link runs), skip() (the gate fails), or the refusal reason (the gate can't be read).
QString measureNow(const QList<rules::ScriptAbility> &links, int index, const EffectPlanContext &ctx);

} // namespace linkgate

namespace guardedeffect
{

/// What the guard found when its step ran.
enum class Verdict
{
    Run,        ///< the condition holds
    Skip,       ///< the condition fails: the step does nothing
    Unreadable, ///< the condition could not be read now: the step is left to the players
};

/// APIs the server resolves through a handler but the parser's guard check does not offer guarded (script_support.cpp
/// builtInGuardable and its effect registry lack them), so no guard may wrap them here either: the one place that says
/// so.
inline bool guardNotOffered(const QString &api)
{
    return api == QLatin1String("PutCounterAll");
}

/// True when a registered handler family resolves @p link and a guard may wrap it: only those plan effects a guard can
/// wrap.
inline bool hasHandler(const rules::ScriptAbility &link)
{
    if (guardNotOffered(link.api)) {
        return false;
    }
    if (effecthandlers::plainCounterForm(link)) {
        return false; // the counter plan's NamedCounter steps: a built-in guard wraps them (canGuardBuiltIn)
    }
    const EffectHandler *handler = EffectHandlerRegistry::instance().find(link.api);
    return handler && handler->handles(link);
}

/// F1-5: true for the plain built-in forms a guard can wrap (docs/forge-rules.md, "Guarded effects": the subject is
/// fixed or an existing target, nothing is asked, now or when the step runs, and no earlier answer is read). The
/// parser's builtInGuardable (script_support.cpp) must say the same.
/// @p remembering: a "sacrifice this" may remember what it sacrificed (`RememberSacrificed$ True`). Only the resolver's
/// guarded-gate path passes it, and laterLinksAgree then holds every later reader of that memory to the guard (a bound
/// reflexive trigger, see reflexiveRememberedGate).
/// @p branchArm: a Branch arm carries its own `ConditionCheckSVar$` gate (moved under hidden keys by BranchPlan); only
/// that caller may ignore the gate keys here, since an ordinary gated Sacrifice is planned with its gate read once.
inline bool canGuardBuiltIn(const rules::ScriptAbility &link,
                            const QMap<QString, QString> *svars = nullptr,
                            bool rememberedGate = false,
                            bool remembering = false,
                            bool memoryReadable = false,
                            bool branchArm = false)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    static const QSet<QString> apis = {"Draw",      "GainLife", "LoseLife",   "Mill",     "PutCounter", "RemoveCounter",
                                       "Token",     "Pump",     "PumpAll",    "Destroy",  "DestroyAll", "ChangeZone",
                                       "Sacrifice", "Counter",  "DealDamage", "DamageAll"};
    static const QSet<QString> asking = {"Optional",      "OptionalDecider", "UnlessCost",      "Choices", "Remember",
                                         "RememberDrawn", "RememberTokens",  "RememberChanged", "Upto"};
    if (!apis.contains(link.api)) {
        return false;
    }
    const bool remembersSacrificed = remembering && linkSpec.rememberSacrificed().trimmed() == QLatin1String("True");
    const bool recordsMemory = std::any_of(link.params.cbegin(), link.params.cend(), [](const auto &pair) {
        return pair.first.startsWith(QLatin1String("Remember")) || pair.first.startsWith(QLatin1String("Imprint"));
    });
    for (const auto &pair : link.params) {
        // H6: `ConditionDefined$ Remembered` after a move onto the battlefield is read where the move left the cards
        if (rememberedGate && pair.first == QLatin1String("ConditionDefined") &&
            pair.second.trimmed() == QLatin1String("Remembered")) {
            continue;
        }
        // A SubAbility$ is the next link, judged on its own, so a Cleanup that clears the remembered cards does not
        // make this link read them. A link that records memory itself keeps the text check, except: REFLEX-BOUND: the
        // link after a remembering sacrifice reads its memory; laterLinksAgree holds that link to the guard
        // (rememberedReadersBound), so its text is not something this step reads. This relies on every caller that
        // passes remembering=true also requiring laterLinksAgree for the link.
        if (pair.first == QLatin1String("SubAbility") && (remembersSacrificed || !recordsMemory)) {
            continue;
        }
        // the text of an SVar the value names counts too: an amount may read what an earlier answer remembered
        const QString value =
            pair.second.trimmed() + QLatin1Char(' ') + (svars ? svars->value(pair.second.trimmed()) : QString());
        if (asking.contains(pair.first) || (value.contains(QLatin1String("Remembered")) && !memoryReadable) ||
            value.contains(QLatin1String("Imprinted")) || value.contains(QLatin1String("ChosenCard"))) {
            return false;
        }
    }
    if (link.api == QLatin1String("ChangeZone")) {
        // only a permanent that is on the battlefield, which an earlier effect leaves where it is (no search)
        return linkSpec.origin().trimmed() == QLatin1String("Battlefield") && !linkSpec.hasHidden();
    }
    if (link.api == QLatin1String("PutCounter") || link.api == QLatin1String("RemoveCounter")) {
        const QString kind = linkSpec.counterType().trimmed();
        return !kind.isEmpty() && kind != QLatin1String("Any");
    }
    if (link.api == QLatin1String("Sacrifice")) {
        // P6a: "sacrifice this" asks nobody (the parser's unpromptedPick says the same), so the guard can re-read its
        // gate when the step is reached.
        for (const auto &pair : rules::LinkGate::without(link).params) {
            const QString value = pair.second.trimmed();
            if (pair.first == QLatin1String("SubAbility") ||
                (branchArm && pair.first.startsWith(QLatin1String("Condition"))) ||
                pair.first.endsWith(QLatin1String("Description")) || pair.first == QLatin1String("AILogic")) {
                continue;
            }
            if ((pair.first == QLatin1String("SacValid") &&
                 (value == QLatin1String("Self") || value == QLatin1String("Card.Self"))) ||
                (pair.first == QLatin1String("Amount") && value == QLatin1String("1")) ||
                (remembering && pair.first == QLatin1String("RememberSacrificed") && value == QLatin1String("True"))) {
                continue;
            }
            return false;
        }
        return true;
    }
    return true;
}

/// P1c: true for the few plain forms a Branch arm may hold beyond canGuardBuiltIn: they act on the source itself or
/// on a player, and what they do is worked out when the step runs (all counters of one kind, a literal damage amount).
/// Mirrors armGuardable in script_support.cpp.
inline bool canGuardArmForm(const rules::ScriptAbility &link)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    if (linkSpec.hasValidTgts() || linkSpec.hasOptional() || linkSpec.hasUnlessCost()) {
        return false;
    }
    const QString defined = linkSpec.defined().trimmed();
    const bool onSelf = defined.isEmpty() || defined == QLatin1String("Self");
    if (link.api == QLatin1String("SetState")) {
        return onSelf && linkSpec.mode().trimmed() == QLatin1String("Transform");
    }
    if (link.api == QLatin1String("Untap")) {
        for (const auto &pair : link.params) {
            if (!pair.first.startsWith(QLatin1String("Condition")) && pair.first != QLatin1String("Defined") &&
                pair.first != rules::BranchPlan::sideKey() && pair.first != QLatin1String("StackDescription") &&
                !pair.first.endsWith(QLatin1String("Description"))) {
                return false;
            }
        }
        return onSelf;
    }
    if (link.api == QLatin1String("DealDamage")) {
        bool literal = false;
        linkSpec.numDmg().trimmed().toInt(&literal);
        return literal && (defined == QLatin1String("Opponent") || defined == QLatin1String("You"));
    }
    if (link.api == QLatin1String("RemoveCounter") && linkSpec.counterNum().trimmed() == QLatin1String("All")) {
        const QString kind = linkSpec.counterType().trimmed();
        return onSelf && !kind.isEmpty() && kind != QLatin1String("Any") && kind != QLatin1String("All") &&
               !linkSpec.hasRememberRemoved();
    }
    return false;
}

/// T8-384: what a registered family's Branch arm must satisfy besides having no target and no Optional: nothing asked
/// or remembered, no Imprinted or ChosenCard read, a Remembered read only when the plan hands it over, a player choice
/// (`Mode$ TgtChoose`) refused, and a move only from the battlefield without a search. Mirrors handlerArmPlain in
/// script_support.cpp.
inline bool
canGuardHandlerArm(const rules::ScriptAbility &link, const QMap<QString, QString> *svars, bool memoryReadable)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    static const QSet<QString> asking = {"Choices", "Upto", "OptionalDecider", "Chooser", "ChangeNum"};
    for (const auto &pair : link.params) {
        if (pair.first == QLatin1String("SubAbility")) {
            continue;
        }
        const QString value =
            pair.second.trimmed() + QLatin1Char(' ') + (svars ? svars->value(pair.second.trimmed()) : QString());
        if (asking.contains(pair.first) ||
            ((pair.first.startsWith(QLatin1String("Remember")) || pair.first.startsWith(QLatin1String("Imprint")) ||
              pair.first.startsWith(QLatin1String("Forget"))) &&
             pair.second.trimmed() != QLatin1String("False")) ||
            (value.contains(QLatin1String("Remembered")) && !memoryReadable) ||
            value.contains(QLatin1String("Imprinted")) || value.contains(QLatin1String("ChosenCard")) ||
            (pair.first == QLatin1String("Mode") && rules::discardModeIs(pair.second, "TgtChoose"))) {
            return false;
        }
    }
    if (memoryReadable && rules::linkfacts::Writes::isRememberedFromLibrary(link)) {
        return true; // T8-816: the remembered found card, taken from the library
    }
    if (link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("ChangeZoneAll")) {
        // a ChangeZoneAll may also start in the library: it takes every matching card there, asking nobody, so a
        // Branch arm can send the remembered cards to hand or the library bottom
        if (link.api == QLatin1String("ChangeZoneAll") && linkSpec.origin().trimmed() == QLatin1String("Library")) {
            // Ordered library placement asks the owner to order the cards while planning: only a random or shuffled
            // one asks nobody.
            const bool libraryDest = linkSpec.destination().trimmed() == QLatin1String("Library");
            const bool unordered = linkSpec.randomOrder().trimmed() == QLatin1String("True") ||
                                   linkSpec.shuffle().trimmed() == QLatin1String("True");
            return (!libraryDest || unordered) && !linkSpec.hasHidden() && !linkSpec.hasDefined();
        }
        return linkSpec.origin().trimmed() == QLatin1String("Battlefield") && !linkSpec.hasHidden() &&
               linkSpec.destination().trimmed() != QLatin1String("Library") &&
               (link.api == QLatin1String("ChangeZoneAll") || !linkSpec.hasChangeType());
    }
    return true;
}

/// True when a Branch arm may hold @p link: a plain built-in form, or one of the arm forms above.
/// T8-384: a Cleanup plans nothing, and a registered family's link is wrapped by the guard like the built-in forms
/// unless it asks or takes a target of its own. @p memoryReadable: the plan hands the guard the cards an earlier link
/// remembered, so an arm may read them. Mirrors branchGuardable in script_support.cpp.
inline bool canGuardArm(const rules::ScriptAbility &link,
                        const QMap<QString, QString> *svars = nullptr,
                        bool memoryReadable = false)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    // A second gate on the arm can't be measured again when the step runs (no half-measured AND).
    if (rules::BranchPlan::hasArmGate(link)) {
        return false;
    }
    if (link.api == QLatin1String("Cleanup")) {
        // ClearImprinted$ emits a step, which the arm's deferred clear would run whatever the gate says.
        return linkSpec.clearImprinted().trimmed() != QLatin1String("True");
    }
    // a move that picks cards asks while the arm is planned, ahead of the gate
    if (link.api == QLatin1String("ChangeZone") && (linkSpec.hasChooser() || linkSpec.hasChangeNum())) {
        return false;
    }
    // Plain counter forms now run on the counter handlers, but the branch-arm guard still admits them only through
    // canGuardBuiltIn (the parser's armGuardable excludes both APIs), so own-effect and pick forms stay out.
    const bool plainFormOutsideHandler = link.api == QLatin1String("Token") || link.api == QLatin1String("Draw") ||
                                         link.api == QLatin1String("PutCounter") ||
                                         link.api == QLatin1String("RemoveCounter");
    return canGuardBuiltIn(link, svars, false, false, memoryReadable, true) || canGuardArmForm(link) ||
           (hasHandler(link) && !plainFormOutsideHandler && !linkSpec.hasValidTgts() && !linkSpec.hasOptional() &&
            !linkSpec.hasUnlessCost() && !rules::branchArmAsks(link, svars) &&
            canGuardHandlerArm(link, svars, memoryReadable));
}

/// True when a guard can wrap the effects of @p link: a registered handler family, or a plain built-in form.
inline bool canGuard(const rules::ScriptAbility &link,
                     const QMap<QString, QString> *svars = nullptr,
                     bool rememberedGate = false,
                     bool remembering = false)
{
    return hasHandler(link) ||
           canGuardBuiltIn(rules::linkfacts::withoutAnsweredMay(link), svars, rememberedGate, remembering);
}

/// True when @p link writes the resolve's remembered set (`RememberSacrificed$ True`, `RememberDestroyed$ True`, ...).
/// A guarded step that does so remembers only if it runs, so what reads that memory later must follow the guard.
inline bool remembersCards(const rules::ScriptAbility &link)
{
    for (const auto &pair : link.params) {
        if (pair.first.startsWith(QLatin1String("Remember")) && pair.first != QLatin1String("RememberObjects") &&
            pair.second.trimmed() == QLatin1String("True")) {
            return true;
        }
    }
    return false;
}

/// True when @p link is gated on the size of the resolve's remembered set (`ConditionCheckSVar$ X` with
/// `X:Count$RememberedSize`, compared by `ConditionSVarCompare$`) and reads that memory in no other way. When the only
/// writer is a guarded remembering step, a skipped step leaves the set empty, so this gate reads 0 at its step.
inline bool rememberedSizeGate(const rules::ScriptAbility &link, const QMap<QString, QString> *svars = nullptr)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    if (!svars || !linkSpec.hasConditionCheckSVar()) {
        return false;
    }
    const QString body = svars->value(linkSpec.conditionCheckSVar().trimmed()).trimmed();
    if (body != QLatin1String("Count$RememberedSize") && body != QLatin1String("Remembered$Amount")) {
        return false;
    }
    for (const auto &pair : link.params) {
        if (pair.first == QLatin1String("ConditionCheckSVar") || pair.first == QLatin1String("ConditionSVarCompare") ||
            pair.first == QLatin1String("OrOtherConditionSVarCompare") || pair.first == QLatin1String("SubAbility") ||
            pair.first.endsWith(QLatin1String("Description"))) {
            continue;
        }
        const QString value = pair.second.trimmed() + QLatin1Char(' ') + svars->value(pair.second.trimmed());
        if (pair.first.startsWith(QLatin1String("Condition")) ||
            pair.first.startsWith(QLatin1String("OrOtherCondition")) ||
            pair.first.startsWith(QLatin1String("Remember")) || pair.first.startsWith(QLatin1String("Imprint")) ||
            pair.first.startsWith(QLatin1String("Forget")) || value.contains(QLatin1String("Remembered")) ||
            value.contains(QLatin1String("Imprinted")) || value.contains(QLatin1String("ChosenCard"))) {
            return false;
        }
    }
    return true;
}
/// REFLEX-BOUND: a reflexive "when you do" trigger gated only on there being a card in what the resolve remembered
/// (`ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card`, compare absent or GE1), carrying at
/// most that memory and reading no remembered number. When the only writer of the memory is a guarded step before it,
/// the condition holds exactly when that step ran and remembered something: the resolver plans the trigger as if the
/// step ran and binds it to the step's verdict, so it is put on the stack only if the step really happened, and skipped
/// with it. Every other spelling (a filter, a zone, EQ0, RememberEach, TriggerAmount$, ...) is not bound and stays
/// refused after a guarded remembering step, as is a trigger whose Execute$ chain (@p svars) reads the memory in any
/// way, e.g. `NumDmg$ X` with `SVar:X:Remembered$Amount`: that number was planned from the memory, not measured.
/// The shared rules check reads the gate and the chain; only this narrow context binds.
inline bool reflexiveRememberedGate(const rules::ScriptAbility &link, const QMap<QString, QString> *svars = nullptr)
{
    if (link.api != QLatin1String("ImmediateTrigger")) {
        return false;
    }
    return rules::checkImmediateTriggerInContext(link, false, svars, rules::immediateTriggerGuardedContext())
        .reasons.isEmpty();
}

/// REFLEX-BOUND: a name or copy step gated only on there being a card in what the resolve remembered, bound to the
/// guarded step like reflexiveRememberedGate's trigger. It is planned as if the step ran, so only forms that ask nobody
/// are bound: a `NameCard` from a one name list, and a mandatory `Play` of a copy of the chosen name.
inline bool boundRememberedStep(const rules::ScriptAbility &link)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    if (linkSpec.conditionDefined().trimmed() != QLatin1String("Remembered") ||
        linkSpec.conditionPresent().trimmed() != QLatin1String("Card")) {
        return false;
    }
    if (link.api == QLatin1String("NameCard")) {
        const QString list = linkSpec.chooseFromList().trimmed();
        if (list.isEmpty() || list.contains(QLatin1Char(','))) {
            return false;
        }
    } else if (link.api != QLatin1String("Play") || linkSpec.copyFromChosenName().trimmed() != QLatin1String("True") ||
               linkSpec.mandatory().trimmed() != QLatin1String("True")) {
        return false;
    }
    for (const auto &pair : link.params) {
        if (pair.first == QLatin1String("ConditionDefined") || pair.first == QLatin1String("ConditionPresent") ||
            pair.first == QLatin1String("SubAbility") || pair.first.endsWith(QLatin1String("Description"))) {
            continue;
        }
        if (pair.first.startsWith(QLatin1String("Condition")) || pair.first.startsWith(QLatin1String("Remember")) ||
            pair.first.startsWith(QLatin1String("Imprint")) || pair.second.contains(QLatin1String("Remembered"))) {
            return false;
        }
    }
    return true;
}

/// T8-667: true when the link at @p tail only moves what the link at @p guarded remembered, and no other link before it
/// remembers cards too. The resolver runs such a tail under the guard's own verdict (server_card_effects.cpp).
inline bool rememberedTailOf(const QList<rules::ScriptAbility> &links,
                             int guarded,
                             int tail,
                             const QMap<QString, QString> *svars = nullptr)
{
    // Damage dealt by this resolve is tallied only after its steps, so a guard would read a stale count.
    const QString count =
        svars ? svars->value(rules::GuardedEffectLinkSpec(links.at(guarded)).conditionCheckSVar().trimmed())
              : QString();
    // (The guard adds the damage this resolve has dealt to a plain `Count$TotalDamageDoneByThisTurn`: ownDamageTally.)
    if (count.contains(QLatin1String("DamageDone"))) {
        const bool ownCount = rules::linkfacts::ownDamageCount(count);
        for (int i = 0; i < guarded; ++i) {
            const QString api = links.at(i).api;
            if (api == QLatin1String("DamageAll") || api == QLatin1String("EachDamage") ||
                api == QLatin1String("Fight") ||
                (api == QLatin1String("DealDamage") &&
                 !(ownCount && !rules::linkfacts::dealsUntalliedDamage(links.at(i))))) {
                return false;
            }
        }
    }
    bool elsewhere = false;
    for (int i = 0; i < tail; ++i) {
        elsewhere = elsewhere || (i != guarded && rules::linkfacts::Writes::remembersCards(links.at(i)));
    }
    return rules::linkfacts::Writes::rememberedTail(links.at(guarded), links.at(tail), elsewhere);
}

/// REFLEX-BOUND: true when the remembering guarded step @p links[@p index] may be followed by what comes after it.
/// Every later link is neutral, takes nothing from the chain (independentTail), or is a reflexive trigger bound to the
/// step (reflexiveRememberedGate) before any Cleanup$ empties the memory. A bound trigger also needs the step to be the
/// only writer of the memory, so that a skipped step leaves it empty.
inline bool rememberedReadersBound(const QList<rules::ScriptAbility> &links,
                                   int index,
                                   const QMap<QString, QString> *svars = nullptr)
{
    bool cleared = false;
    bool bound = false;
    bool sizeGated = false;
    for (int later = index + 1; later < links.size(); ++later) {
        const rules::ScriptAbility &next = links.at(later);
        if (next.api == QLatin1String("Cleanup")) {
            cleared =
                cleared || rules::GuardedEffectLinkSpec(next).clearRemembered().trimmed() == QLatin1String("True");
            continue;
        }
        if (remembersCards(next)) {
            return false; // a second writer: a skipped step would not leave the memory empty
        }
        if (rememberedTailOf(links, index, later, svars)) {
            continue; // T8-667: run under the step's own verdict
        }
        if (rules::linkfacts::Writes::tailNeutral(next) ||
            rules::linkfacts::Writes::independentTail(links.at(index), next)) {
            continue;
        }
        if (!cleared && hasHandler(next) && rememberedSizeGate(next, svars)) {
            sizeGated = true; // reads only the size: empty (0) when the step was skipped
            continue;
        }
        if (cleared || (!reflexiveRememberedGate(next, svars) && !boundRememberedStep(next))) {
            return false; // a later link reads or writes the memory without the guard
        }
        bound = true;
    }
    for (int earlier = 0; (bound || sizeGated) && earlier < index; ++earlier) {
        if (remembersCards(links.at(earlier))) {
            return false;
        }
    }
    return true;
}

/// The amount parameter of a built-in link a guarded step may have to read late, with its sign (the step's `amount` is
/// the signed change); empty when the api has none.
inline QString lateAmountKey(const QString &api, int &sign)
{
    sign = api == QLatin1String("LoseLife") || api == QLatin1String("RemoveCounter") ? -1 : 1;
    if (api == QLatin1String("Draw") || api == QLatin1String("Mill")) {
        return QStringLiteral("NumCards");
    }
    if (api == QLatin1String("GainLife") || api == QLatin1String("LoseLife")) {
        return QStringLiteral("LifeAmount");
    }
    if (api == QLatin1String("PutCounter") || api == QLatin1String("RemoveCounter")) {
        return QStringLiteral("CounterNum");
    }
    return {};
}

/// The condition parameters of @p link as one comparable text; empty when it has none.
inline QString conditionOf(const rules::ScriptAbility &link)
{
    QStringList parts;
    for (const auto &pair : link.params) {
        if (pair.first.startsWith(QLatin1String("Condition"))) {
            parts.append(pair.first + QLatin1Char('=') + pair.second.trimmed());
        }
    }
    parts.sort();
    return parts.join(QLatin1Char('|'));
}

/// H8: true when @p link has a gate of its own and every amount it names is a literal, so it stands on its own whether
/// or not an earlier link ran: its gate is measured fresh and nothing it adds up was planned from the skipped step.
inline bool standsAlone(const rules::ScriptAbility &link)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    if (conditionOf(link).isEmpty()) {
        return false;
    }
    static const QStringList amounts = {"NumCards", "LifeAmount", "NumDmg", "CounterNum", "NumAtt",
                                        "NumDef",   "ScryNum",    "Amount", "TokenAmount"};
    for (const QString &key : amounts) {
        bool ok = false;
        if (linkSpec.hasNamed(key) && (linkSpec.named(key).trimmed().toInt(&ok), !ok)) {
            return false;
        }
    }
    return true;
}

/// True when every link after @p index is either one that changes nothing a condition can read, a guarded link with
/// the very same condition, or a guarded link with a gate and literal amounts of its own (H8), so that skipping this
/// step cannot leave a later step working from a result that never happened (rule 4 of the design).
inline bool laterLinksAgree(const QList<rules::ScriptAbility> &links,
                            int index,
                            const QMap<QString, QString> *svars = nullptr,
                            bool rememberedGate = false)
{
    // A `ConditionCheckSVar$` step keeps the plain loop below unless such a trigger follows: for it a "no" here means
    // the condition is read before the earlier links ran (Claim Jumper), not a refusal.
    if (remembersCards(links.at(index)) &&
        (!rules::GuardedEffectLinkSpec(links.at(index)).hasConditionCheckSVar() ||
         std::any_of(links.cbegin() + index + 1, links.cend(), [svars](const rules::ScriptAbility &next) {
             return reflexiveRememberedGate(next, svars) || boundRememberedStep(next);
         }))) {
        // REFLEX-BOUND: a skipped step remembers nothing, so a later reader planned from its memory would work from a
        // result that never happened; only bound reflexive triggers may read it.
        return rememberedReadersBound(links, index, svars);
    }
    const QString condition = conditionOf(links.at(index));
    for (int later = index + 1; later < links.size(); ++later) {
        const rules::ScriptAbility &next = links.at(later);
        if (rules::linkfacts::Writes::tailNeutral(next) ||
            rules::linkfacts::Writes::independentTail(links.at(index), next) ||
            rememberedTailOf(links, index, later, svars)) {
            continue;
        }
        if (condition.isEmpty() || !canGuard(next, svars, rememberedGate) ||
            (conditionOf(next) != condition && !standsAlone(next))) {
            return false;
        }
    }
    return true;
}

/// True when some link before @p index may have changed the board (anything not on the neutral list; an effect missing
/// from the write table counts as writing everything). The links of the other side of the same Branch don't count: when
/// this side runs, that one did not.
inline bool earlierLinkWrites(const QList<rules::ScriptAbility> &links, int index)
{
    const QString side = links.at(index).param(rules::BranchPlan::sideKey());
    const QString count = side.section(QLatin1Char(' '), 1);
    bool inOtherSide = false; // walking back: this side's links first, then the other side's, right before them
    bool pastBranch = side.isEmpty();
    for (int i = index - 1; i >= 0; --i) {
        const QString earlier = links.at(i).param(rules::BranchPlan::sideKey());
        if (earlier.isEmpty() || earlier.section(QLatin1Char(' '), 1) != count || (inOtherSide && earlier == side)) {
            pastBranch = true;
        }
        inOtherSide = !pastBranch && earlier != side;
        if (!inOtherSide && !rules::linkfacts::Writes::isNeutral(links.at(i).api)) {
            return true;
        }
    }
    return false;
}

/// REFLEX-BOUND: what a guarded step found when it was reached; empty until then.
using VerdictCell = std::shared_ptr<std::optional<Verdict>>;

/// @p reader, also noting into @p cell any verdict that stops the step (Run is noted by RanMarker, once every guard
/// around the step let it through).
inline Reader noting(Reader reader, VerdictCell cell)
{
    return [reader = std::move(reader), cell = std::move(cell)](GameEventStorage &ges) {
        const Verdict verdict = reader(ges);
        if (verdict != Verdict::Run && !*cell) {
            *cell = verdict;
        }
        return verdict;
    };
}

/// Notes Run into its cell when it executes: the last effect inside a guarded step's guards.
class RanMarker : public PlannedEffect
{
public:
    explicit RanMarker(VerdictCell _cell) : cell(std::move(_cell))
    {
    }
    void execute(GameEventStorage &, QList<ResolveUndoStep> &) override
    {
        *cell = Verdict::Run;
    }

private:
    VerdictCell cell;
};

/// REFLEX-BOUND: the guard of a reflexive trigger bound to an earlier guarded step: it runs when the step ran, is
/// skipped when the step was, and is reported (do it by hand) when the step could not be checked or was never reached.
inline Reader boundReader(VerdictCell cell)
{
    return [cell = std::move(cell)](GameEventStorage &) {
        if (!*cell) {
            return Verdict::Unreadable;
        }
        return **cell;
    };
}

/// F1-5: one Branch's condition, read once when the first step of either arm is reached and shared by every step the
/// two arms make. The true arm runs on Run, the false arm on Skip, and neither on Unreadable, so an arm that changes
/// the board can never flip the answer for the other (CR 608.2c reads the condition once).
struct BranchGate
{
    QString check;               ///< BranchConditionSVar$
    QString compare;             ///< BranchConditionSVarCompare$ as written (the true arm's)
    bool memoryReadable = false; ///< the plan hands the guard the cards an earlier link remembered
    bool precomputed = false;    ///< no earlier link disturbs the count: read the verdict once at planning
    Reader reader;               ///< set when the first linked step is planned
    std::optional<Verdict> cached;
    bool partialReported = false;

    Verdict measure(GameEventStorage &ges)
    {
        if (!cached) {
            cached = reader ? reader(ges) : Verdict::Unreadable;
        }
        return *cached;
    }
};

/// What one arm of a gated Branch does with the gate's one reading. An unreadable condition is reported by the first
/// step only; the others stay silent.
inline Reader armReader(const std::shared_ptr<BranchGate> &gate, bool trueArm)
{
    return [gate, trueArm](GameEventStorage &ges) {
        const Verdict verdict = gate->measure(ges);
        if (verdict == Verdict::Unreadable) {
            if (gate->partialReported) {
                return Verdict::Skip;
            }
            gate->partialReported = true;
            return Verdict::Unreadable;
        }
        return (verdict == Verdict::Run) == trueArm ? Verdict::Run : Verdict::Skip;
    };
}

/// The context a guard measures with when its step runs: everything the planning context knew about who is resolving
/// what, and nothing it predicted (no planned tokens, counters, damage or departures).
inline EffectPlanContext freshContext(const EffectPlanContext &planning)
{
    EffectPlanContext fresh;
    fresh.game = planning.game;
    fresh.caster = planning.caster;
    fresh.library = planning.library;
    fresh.spell = planning.spell;
    fresh.svars = planning.svars;
    fresh.sourcePermanent = planning.sourcePermanent;
    fresh.triggeredCard = planning.triggeredCard;
    fresh.triggeredSpell = planning.triggeredSpell;
    fresh.triggeredSourceSa = planning.triggeredSourceSa;
    fresh.excludeFromBoard = planning.excludeFromBoard;
    fresh.definedPlayers = planning.definedPlayers;
    fresh.chosenPlayer = planning.chosenPlayer;
    fresh.targetedOwner = planning.targetedOwner;
    fresh.targetedController = planning.targetedController;
    fresh.targeted = planning.targeted;
    fresh.targetPlayer = planning.targetPlayer;
    fresh.targetCard = planning.targetCard;
    fresh.targetController = planning.targetController;
    fresh.targets = planning.targets;
    fresh.targetsKnown = planning.targetsKnown;
    fresh.chainTargets = planning.chainTargets;
    fresh.targetZone = planning.targetZone;
    fresh.parentTargetCard = planning.parentTargetCard;
    fresh.parentTargetController = planning.parentTargetController;
    fresh.parentTargets = planning.parentTargets;
    fresh.remembered = planning.remembered;
    fresh.isLeaving = [](const Server_Card *) { return false; };
    fresh.leavingDestination = [](const Server_Card *) { return QString(); };
    fresh.markLeaving = [](const Server_Card *, const QString &) {};
    fresh.isDamaged = [](const Server_Card *) { return false; };
    fresh.markDamaged = [](Server_Card *, int) {};
    fresh.ask = [](const PromptSpec &, QStringList &) { return false; };
    fresh.askRevealingDraw = fresh.ask;
    return fresh;
}

/// The facts the link's target has while the link is planned, for a guarded step that reads them after an earlier link
/// moved the target away (CR 608.2h: what it last was on the battlefield, pumps and counters included).
inline std::optional<rules::CardFacts> lastKnownTarget(const EffectPlanContext &planning)
{
    const Server_Card *card = planning.targetCard;
    if (!card || !planning.library || card->getFaceDown() || !card->getZone() ||
        card->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
        return std::nullopt;
    }
    return serverrules::factsOf(*planning.library, card, planning.targetController == planning.caster,
                                planning.sourcePermanent && card == planning.sourcePermanent,
                                planning.sourcePermanent && planning.sourcePermanent->getParentCard() == card);
}

/// What the spell the link targets (or, failing that, the parent link's) targets while it is still on the stack, for
/// a guarded step that reads `TargetedByTarget$` after an earlier link (Counter) moved the spell away.
inline std::optional<QList<rules::CardFacts>> lastKnownSpellTargets(const EffectPlanContext &planning)
{
    const Server_Card *card =
        planning.targeted ? nullptr : (planning.targetCard ? planning.targetCard : planning.parentTargetCard);
    if (!card || !planning.library) {
        return std::nullopt;
    }
    return effectsupport::spellTargetFacts(*planning.library, card, planning.caster);
}

/// True when @p text reads power or toughness, which static abilities may tie to the board: the guard then brings the
/// derived values up to date before it reads them.
inline bool readsPowerOrToughness(const QString &text, const QMap<QString, QString> &svars)
{
    QString all = text;
    for (const QString &name : text.split(QRegularExpression(QStringLiteral("[^A-Za-z0-9_]+")), Qt::SkipEmptyParts)) {
        all += QLatin1Char(' ') + svars.value(name);
    }
    return all.contains(QLatin1String("Power"), Qt::CaseInsensitive) ||
           all.contains(QLatin1String("Toughness"), Qt::CaseInsensitive);
}

/// The count a `ConditionCheckSVar$` gate names. Cost-paid facts the BoardView does not carry are read from the
/// resolving spell's record: a `Count$AltCost.A.B` condition is answered from `altCostPaid` (CS3).
inline bool conditionAmount(const rules::ScriptAbility &link, const EffectPlanContext &ctx, int *out)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    const QString name = linkSpec.conditionCheckSVar().trimmed();
    const QString body = ctx.svars ? ctx.svars->value(name).trimmed() : QString();
    if (ctx.spell && ctx.spell->getAltCostPaid() >= 0) {
        if (const std::optional<QString> chosen =
                rules::CountExpr::altCostResult(body, ctx.spell->getAltCostPaid() > 0)) {
            return effectsupport::evalAmount(*chosen, ctx, out);
        }
    }
    return effectsupport::amountOf(link, QStringLiteral("ConditionCheckSVar"), ctx, out);
}

/// One `ConditionCheckSVar$` gate: ConditionSVarCompare$ (Forge's default GE 1) or, when that fails,
/// OrOtherConditionSVarCompare$. Both comparisons test the same checked SVar and may name their own operand SVar.
/// nullopt when a comparison can't be parsed or its operand can't be counted.
inline std::optional<bool> svarGateResult(const rules::ScriptAbility &link, int left, const EffectPlanContext &ctx)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    const auto holds = [&](const char *key) -> std::optional<bool> {
        rules::ConditionCompare cmp; // Forge default: GE 1
        if (rules::GuardedEffectLinkSpec(link).hasNamed(QLatin1String(key)) &&
            !rules::ConditionCompare::parse(rules::GuardedEffectLinkSpec(link).named(QLatin1String(key)), cmp)) {
            return std::nullopt;
        }
        int right = cmp.value;
        if (!cmp.operandSVar.isEmpty() && !effectsupport::evalAmount(cmp.operandSVar, ctx, &right)) {
            return std::nullopt;
        }
        return cmp.test(left, right);
    };
    const std::optional<bool> first = holds("ConditionSVarCompare");
    if (!first || *first || !linkSpec.hasOrOtherConditionSVarCompare()) {
        return first;
    }
    return holds("OrOtherConditionSVarCompare");
}

/// True when nothing in @p earlier (the links in front of it) can change what the count @p text reads.
inline bool countSettled(const QString &text, const QList<rules::ScriptAbility> &earlier, const EffectPlanContext &ctx)
{
    rules::linkfacts::Writes writes;
    bool monarchMayChange = false;
    bool costPaid = false;
    for (const rules::ScriptAbility &link : earlier) {
        writes.add(link);
        // what an `UnlessCost$` makes the player pay (life, a sacrifice) isn't among the link's own writes
        costPaid = costPaid || rules::GuardedEffectLinkSpec(link).hasUnlessCost();
        // the links that name a new monarch, or hold chains of their own that may
        monarchMayChange = monarchMayChange || link.api == QLatin1String("BecomeMonarch") ||
                           link.api == QLatin1String("RepeatEach") || link.api == QLatin1String("Repeat") ||
                           link.api == QLatin1String("GenericChoice") || link.api == QLatin1String("Branch");
    }
    const QString body = text.trimmed();
    bool literal = false;
    body.toInt(&literal);
    if (!writes.any || literal || body == QLatin1String("Count$ResolvedThisTurn") ||
        rules::linkfacts::eventFixedCount(body)) {
        return true;
    }
    if (costPaid) {
        return false;
    }
    if (body.startsWith(QLatin1String("Count$Monarch."))) {
        return !monarchMayChange;
    }
    // A player property other than the land ones (lost life this turn, ...) reads more than the battlefield.
    static const QRegularExpression playerProperty(
        QStringLiteral("^PlayerCount(Registered)?Opponents\\$HasProperty(.+)$"));
    if (const QRegularExpressionMatch property = playerProperty.match(body);
        property.hasMatch() && !property.captured(2).contains(QLatin1String("Land"))) {
        return false;
    }
    // `Number$` may be the placeholder of a value an earlier link stores when it runs.
    rules::linkfacts::Reads reads;
    return !body.startsWith(QLatin1String("Number$")) && rules::linkfacts::svarReads(body, reads) &&
           !rules::linkfacts::conflicts(reads, writes) &&
           !(reads.facts.types && serverrules::anyTypeChangingStatic(ctx.players, *ctx.library));
}

/// #2744: true when the condition of @p link is known to fail before anything of the resolve has happened, so its "you
/// may" need not be asked. @p earlier are the chain's links in front of it. False when the condition holds, can't be
/// read yet (targets and remembered or chosen cards aren't known while the chain is expanded), or may be changed by an
/// earlier link.
inline bool
knownToFail(const rules::ScriptAbility &link, const QList<rules::ScriptAbility> &earlier, const EffectPlanContext &ctx)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    static const QRegularExpression word(QStringLiteral("[^A-Za-z0-9_]+"));
    static const QRegularExpression chainState(
        QStringLiteral("[Rr]emembered|[Ii]mprinted|[Cc]hosen|[Tt]argeted|[Pp]arent"));
    const QMap<QString, QString> svars = ctx.svars ? *ctx.svars : QMap<QString, QString>();
    const auto bodyOf = [&](const QString &name) { return svars.value(name, name).trimmed(); };

    // Everything the condition's text names, through the SVars it goes by.
    QStringList open;
    for (const auto &pair : link.params) {
        if (pair.first.startsWith(QLatin1String("Condition")) ||
            pair.first.startsWith(QLatin1String("OrOtherCondition"))) {
            open.append(pair.second);
        }
    }
    if (open.isEmpty() || !ctx.library) {
        return false;
    }
    QSet<QString> seen;
    while (!open.isEmpty()) {
        const QString text = open.takeLast();
        if (chainState.match(text).hasMatch()) {
            return false;
        }
        for (const QString &name : text.split(word, Qt::SkipEmptyParts)) {
            // a comparison (`GEX`) names its operand behind two letters
            for (const QString &key : {name, name.mid(2)}) {
                if (svars.contains(key) && !seen.contains(key)) {
                    seen.insert(key);
                    open.append(svars.value(key));
                }
            }
        }
    }

    // A condition that can't be read here is read, and reported, when the link is planned.
    const gaplog::QuietProbe quiet;
    if (linkSpec.hasConditionCheckSVar()) {
        bool settled = countSettled(bodyOf(linkSpec.conditionCheckSVar().trimmed()), earlier, ctx);
        for (const char *key : {"ConditionSVarCompare", "OrOtherConditionSVarCompare"}) {
            rules::ConditionCompare compare;
            if (linkSpec.hasNamed(QLatin1String(key)) &&
                rules::ConditionCompare::parse(linkSpec.named(QLatin1String(key)), compare) &&
                !compare.operandSVar.isEmpty()) {
                settled = settled && countSettled(bodyOf(compare.operandSVar), earlier, ctx);
            }
        }
        int left = 0;
        if (settled && conditionAmount(link, ctx, &left) && !svarGateResult(link, left, ctx).value_or(true)) {
            return true;
        }
    }
    // The city's blessing may come from the tokens an earlier link makes, which aren't planned yet.
    if (rules::LinkGate::parse(link).blessing && !earlier.isEmpty()) {
        return false;
    }
    QList<rules::ScriptAbility> links = earlier;
    links.append(link);
    return linkgate::check(links, int(links.size()) - 1, ctx) == linkgate::skip();
}

/// @p link with a condition that never holds, in place of the one that already failed (knownToFail): its "you may" was
/// not asked, so it must not happen even if an earlier part turns out to do something else (a replacement effect).
inline rules::ScriptAbility neverHappening(const rules::ScriptAbility &link)
{
    static const QSet<QString> replaced = {"ConditionCheckSVar", "ConditionSVarCompare", "OrOtherConditionSVarCompare"};
    const rules::ScriptAbility base = rules::BranchPlan::withoutArmGate(link);
    rules::ScriptAbility out = base;
    out.params.clear();
    for (const auto &pair : base.params) {
        if (!replaced.contains(pair.first)) {
            out.params.append(pair);
        }
    }
    out.params.append({QStringLiteral("ConditionCheckSVar"), QStringLiteral("Number$0")});
    out.params.append({QStringLiteral("ConditionSVarCompare"), QStringLiteral("GE1")});
    return out;
}

/// The damage the resolve now running has dealt so far (the resolver's own tally, set for its step loop by
/// OwnDamageScope), or null outside one. The turn's damage tally is only written after the resolve, so a later link's
/// `Count$TotalDamageDoneByThisTurn` gate adds this to it.
inline const int *&ownDamageTally()
{
    static thread_local const int *tally = nullptr;
    return tally;
}

/// Points ownDamageTally() at @p tally while a resolve's steps run; the previous value comes back afterwards.
class OwnDamageScope
{
public:
    explicit OwnDamageScope(const int *tally) : previous(ownDamageTally())
    {
        ownDamageTally() = tally;
    }
    ~OwnDamageScope()
    {
        ownDamageTally() = previous;
    }
    OwnDamageScope(const OwnDamageScope &) = delete;
    OwnDamageScope &operator=(const OwnDamageScope &) = delete;

private:
    const int *previous;
};

/// A reader for `ConditionCheckSVar$` / `ConditionSVarCompare$` of @p link (the same two reads the resolver makes at
/// planning, against the live board).
inline Reader checkSvarReader(const rules::ScriptAbility &link,
                              const EffectPlanContext &planning,
                              const VerdictCell &guardedStep = nullptr)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    auto svars = std::make_shared<QMap<QString, QString>>(planning.svars ? *planning.svars : QMap<QString, QString>());
    // The remembered set as planned: the planning record is gone when the step runs, and later links of the chain
    // (a Cleanup) may have cleared it, so a Remembered count is measured from this snapshot.
    auto remembered = planning.remembered ? std::make_shared<RememberedCards>(*planning.remembered)
                                          : std::shared_ptr<RememberedCards>();
    const bool statics = readsPowerOrToughness(linkSpec.conditionCheckSVar(), *svars) ||
                         readsPowerOrToughness(linkSpec.conditionSVarCompare(), *svars) ||
                         readsPowerOrToughness(linkSpec.orOtherConditionSVarCompare(), *svars);
    const auto lastKnown = lastKnownTarget(planning);
    const auto spellTargets = lastKnownSpellTargets(planning);
    return [link, svars, remembered, statics, planning, lastKnown, spellTargets, guardedStep](GameEventStorage &ges) {
        if (statics && planning.game) {
            planning.game->recomputeStatics(ges);
        }
        RememberedCards emptyMemory;
        RememberedCards *memory = remembered.get();
        if (guardedStep) {
            if (!*guardedStep || **guardedStep == Verdict::Unreadable) {
                return Verdict::Unreadable;
            }
            if (**guardedStep == Verdict::Skip) {
                // The guarded remembering step was skipped, so the set it would have filled is empty.
                emptyMemory.produced = true;
                emptyMemory.amount = 0;
                memory = &emptyMemory;
            }
        }
        EffectPlanContext fresh = freshContext(planning);
        fresh.remembered = memory;
        fresh.targetLastKnown = lastKnown;
        fresh.targetedByTargetLastKnown = spellTargets;
        fresh.svars = svars.get();
        fresh.players = serverrules::livePlayers(planning.game);
        int left = 0;
        if (!conditionAmount(link, fresh, &left)) {
            return Verdict::Unreadable;
        }
        // The turn's damage tally is written after the resolve: the damage this resolve has dealt is added here.
        if (const int *own = ownDamageTally();
            own && svars->value(rules::GuardedEffectLinkSpec(link).conditionCheckSVar().trimmed()).trimmed() ==
                       QLatin1String("Count$TotalDamageDoneByThisTurn")) {
            left += *own;
        }
        const std::optional<bool> holds = svarGateResult(link, left, fresh);
        if (!holds) {
            return Verdict::Unreadable;
        }
        return *holds ? Verdict::Run : Verdict::Skip;
    };
}

/// A reader for the `ConditionPresent$` family of @p links[@p index] (linkgate::measureNow).
inline Reader gateReader(const QList<rules::ScriptAbility> &links, int index, const EffectPlanContext &planning)
{
    auto copy = std::make_shared<QList<rules::ScriptAbility>>(links);
    auto svars = std::make_shared<QMap<QString, QString>>(planning.svars ? *planning.svars : QMap<QString, QString>());
    // H6: the cards an earlier link remembered, as planned. The planning record is gone when the step runs; the cards
    // are read where the move left them.
    auto remembered = planning.remembered ? std::make_shared<RememberedCards>(*planning.remembered)
                                          : std::shared_ptr<RememberedCards>();
    // CR 608.2h: a gate on the chain's one target reads what it last was on the battlefield once an earlier link has
    // moved it. The link has no target of its own, so the chain's single target stands in for it.
    EffectPlanContext named = planning;
    if (!named.targetCard && named.targets.size() == 1 && named.targets.first().card) {
        named.targetCard = named.targets.first().card;
        named.targetController = named.targets.first().controller;
    }
    const auto lastKnown = lastKnownTarget(named);
    const auto spellTargets = lastKnownSpellTargets(named);
    return [copy, index, svars, remembered, planning, lastKnown, spellTargets](GameEventStorage &ges) {
        if (planning.game) {
            planning.game->recomputeStatics(ges);
        }
        EffectPlanContext fresh = freshContext(planning);
        fresh.targetLastKnown = lastKnown;
        fresh.targetedByTargetLastKnown = spellTargets;
        fresh.remembered = remembered.get();
        fresh.svars = svars.get();
        fresh.players = serverrules::livePlayers(planning.game);
        const QString verdict = linkgate::measureNow(*copy, index, fresh);
        if (verdict.isEmpty()) {
            return Verdict::Run;
        }
        return verdict == linkgate::skip() ? Verdict::Skip : Verdict::Unreadable;
    };
}

/// F1-5: a reader for the amount parameter @p key of @p link (default @p fallback), worked out against the live board
/// when the step runs and multiplied by @p sign (an amount below zero counts as zero).
inline AmountReader amountReader(const rules::ScriptAbility &link,
                                 const QString &key,
                                 const QString &fallback,
                                 int sign,
                                 const EffectPlanContext &planning)
{
    const rules::GuardedEffectLinkSpec linkSpec{link};
    auto svars = std::make_shared<QMap<QString, QString>>(planning.svars ? *planning.svars : QMap<QString, QString>());
    const bool statics = readsPowerOrToughness(linkSpec.named(key), *svars);
    const auto lastKnown = lastKnownTarget(planning);
    const auto spellTargets = lastKnownSpellTargets(planning);
    // The remembered set as planned: a Cleanup later in the chain clears the live set while planning, before this
    // step runs, so an amount that reads Remembered is measured from this snapshot (as checkSvarReader does).
    auto remembered = planning.remembered ? std::make_shared<RememberedCards>(*planning.remembered)
                                          : std::shared_ptr<RememberedCards>();
    return [link, key, fallback, sign, svars, statics, planning, lastKnown, remembered,
            spellTargets](GameEventStorage &ges, int &out) {
        if (statics && planning.game) {
            planning.game->recomputeStatics(ges);
        }
        EffectPlanContext fresh = freshContext(planning);
        fresh.remembered = remembered.get();
        fresh.targetLastKnown = lastKnown;
        fresh.targetedByTargetLastKnown = spellTargets;
        fresh.svars = svars.get();
        fresh.players = serverrules::livePlayers(planning.game);
        int value = 0;
        if (!effectsupport::amountOf(link, key, fresh, &value, fallback)) {
            return false;
        }
        out = sign * qMax(0, value);
        return true;
    };
}

} // namespace guardedeffect

/// Runs the effects of one link only if its condition holds when this step is reached. A skipped step changes nothing
/// and adds no undo entry; a step whose condition can't be read now is skipped too, and reported as a partial resolve
/// (what already happened stays, and the whole resolve still undoes as one unit).
class GuardedEffect : public PlannedEffect
{
public:
    GuardedEffect(guardedeffect::Reader _reader,
                  QList<std::shared_ptr<PlannedEffect>> _inner,
                  int _playerId,
                  QString _cardName,
                  QString _what,
                  const Server_Game *_game = nullptr)
        : reader(std::move(_reader)), inner(std::move(_inner)), playerId(_playerId), cardName(std::move(_cardName)),
          what(std::move(_what)), game(_game)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        switch (reader(ges)) {
            case guardedeffect::Verdict::Skip:
                return;
            case guardedeffect::Verdict::Unreadable: {
                gaplog::noteResolveGap(game, QStringLiteral("partial:step-skipped"), cardName, {}, {}, what,
                                       QStringLiteral("resolve"));
                Event_GameLogNotice notice;
                notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                notice.set_card_name(cardName.toStdString());
                notice.set_value(0);
                notice.set_reason(QStringLiteral("%1 could not be checked when it was reached; do it by hand")
                                      .arg(what)
                                      .toStdString());
                ges.enqueueGameEvent(notice, playerId);
                return;
            }
            case guardedeffect::Verdict::Run:
                break;
        }
        for (const std::shared_ptr<PlannedEffect> &effect : inner) {
            effect->execute(ges, undoSteps);
        }
    }

private:
    guardedeffect::Reader reader;
    QList<std::shared_ptr<PlannedEffect>> inner;
    int playerId;
    QString cardName;
    QString what;
    const Server_Game *game;
};

#endif
