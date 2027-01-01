#include "../effect_handler.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_damage.h"
#include "../effect_support_move_verdict.h"
#include "../effect_support_offer_lifecycle.h"
#include "../server_annotation.h"
#include "../server_exiled_with.h"
#include "resolve_internal.h"

#include <libcockatrice/rules/effect_limits.h>
#include <libcockatrice/rules/link_specs/resolve_segment_support_link_spec.h>
#include <libcockatrice/rules/rules_primitives.h>

using namespace resolveinternal;

namespace
{

/// KW-PARADIGM (CR 702.192a): makes the rest-of-game effect that offers @p controller a free copy of a spell named
/// like @p name at each of their first main phases, unless they already have one for that name. It belongs to the
/// player and the name, not to a card: it outlives the exiled card, and a second copy does not add another. Returns
/// the id of the new effect, or -1 when there was nothing to make.
int armParadigm(Server_Game *game,
                const Server_Player *controller,
                const QString &name,
                const QString &providerId,
                const QString &activeFace)
{
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.detachedSource && entry.controllerId == controller->getPlayerId() && entry.sourceName == name &&
            entry.triggers == QStringList{rules::keywordSVar(u"ParadigmTrigger")}) {
            return -1;
        }
    }
    EffectStatic entry;
    entry.controllerId = controller->getPlayerId();
    entry.sourcePlayerId = controller->getPlayerId();
    entry.sourceCardId = -1;
    entry.triggers = {rules::keywordSVar(u"ParadigmTrigger")};
    entry.detachedSource = true;
    entry.sourceName = name;
    entry.sourceProviderId = providerId;
    entry.sourceActiveFace = activeFace;
    entry.duration = serverrules::Duration::permanent();
    entry.armed = true;
    return game->addEffectStatic(entry);
}

/// T8-816: @p selector with the controller terms (`RememberedPlayerCtrl`, `YouCtrl` ...) left out, so it reads as a
/// superset that no controller can narrow: the lands a basic-land move takes are judged on every board.
QString selectorWithoutControllers(const QString &selector)
{
    QStringList alts;
    for (const QString &alt : rules::splitTrimmed(selector, QLatin1Char(','), Qt::KeepEmptyParts)) {
        const int dot = alt.indexOf(QLatin1Char('.'));
        if (dot < 0) {
            alts.append(alt);
            continue;
        }
        QStringList props;
        for (const QString &prop : alt.mid(dot + 1).split(QLatin1Char('+'))) {
            if (!prop.endsWith(QLatin1String("Ctrl")) && !prop.endsWith(QLatin1String("Own"))) {
                props.append(prop);
            }
        }
        alts.append(alt.left(dot).trimmed() + (props.isEmpty() ? QString() : QLatin1Char('.') + props.join('+')));
    }
    return alts.join(QLatin1Char(','));
}

} // namespace

namespace resolveinternal
{

/// T8-816: whether the basic lands a ChangeZoneAll @p move takes off the battlefield
/// (rules::linkfacts::basicLandsMoved) include a card @p selector (a Sacrifice's SacValid$ or a count's selector)
/// matches or might match. The parser let the link by because the selector asks for a colour or another land type; a
/// land that is that colour, or has both types, is read here from the board as it stands, and a selector the server
/// can't judge counts as matching.
bool basicLandMoveTouches(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Player *caster,
                          const rules::ScriptAbility &move,
                          const QString &selector)
{
    const rules::ValidSelector moved =
        rules::ValidSelector::parse(rules::ResolveSegmentSupportLinkSpec(move).changeType());
    const rules::ValidSelector read = rules::ValidSelector::parse(selectorWithoutControllers(selector));
    if (!moved.isSupported() || !read.isSupported()) {
        return true;
    }
    for (Server_Player *player : livePlayers(game)) {
        for (const Server_Card *card : serverrules::permanentsOf(player)) {
            const rules::CardFacts facts = serverrules::factsOf(library, card, player == caster);
            if (moved.matches(facts) != rules::Match::No && read.matches(facts) != rules::Match::No) {
                return true;
            }
        }
    }
    return false;
}

/// C1-6/C1-10: whether a link reads, draws from or changes a library (a Dig body then can't trust the real top cards).
bool linkTouchesLibrary(const rules::ScriptAbility &other)
{
    static const QSet<QString> libraryApis = {"Draw",          "Mill",          "Dig",
                                              "DigUntil",      "DigMultiple",   "Scry",
                                              "Surveil",       "Shuffle",       "RearrangeTopOfLibrary",
                                              "ChangeZoneAll", "PeekAndReveal", "RevealHand"};
    return libraryApis.contains(other.api) ||
           rules::ResolveSegmentSupportLinkSpec(other).origin().contains(QLatin1String("Library")) ||
           rules::ResolveSegmentSupportLinkSpec(other).destination().contains(QLatin1String("Library"));
}

/// Whether another card, named by this resolve's memory, deals @p link's damage.
bool readsCardDamageSource(const rules::ScriptAbility &link)
{
    const rules::ResolveSegmentSupportLinkSpec linkSpec{link};
    const QString source = linkSpec.damageSource().trimmed();
    return (link.api == QLatin1String("DealDamage") || link.api == QLatin1String("DamageAll")) &&
           (source == QLatin1String("Remembered") || source == QLatin1String("ChosenCard") ||
            source == QLatin1String("Imprinted"));
}

/// #2790: whether @p link only moves the resolving spell off the stack (`Origin$ Stack | Defined$ Parent`). Such a link
/// may put the spell into a library, but it reads no card there.
bool linkMovesOwnSpell(const rules::ScriptAbility &link)
{
    const rules::ResolveSegmentSupportLinkSpec linkSpec{link};
    const QString defined = linkSpec.defined().trimmed();
    return link.api == QLatin1String("ChangeZone") && !linkSpec.hasValidTgts() && !linkSpec.hasChangeType() &&
           linkSpec.origin().trimmed() == QLatin1String("Stack") &&
           (defined.isEmpty() || defined == QLatin1String("Parent"));
}

/// #2790: whether @p link moves whole graveyards, picked by what is in them when it runs. A selector that reads the
/// remembered cards is left out: the handler already adds a milled card it names.
bool linkSweepsGraveyard(const rules::ScriptAbility &link)
{
    const rules::ResolveSegmentSupportLinkSpec linkSpec{link};
    return link.api == QLatin1String("ChangeZoneAll") && linkSpec.origin().contains(QLatin1String("Graveyard")) &&
           !linkSpec.changeType().contains(QLatin1String("IsRemembered"));
}

/// Whether @p link sweeps whole hands, picked by what is in them when it runs.
bool linkSweepsHand(const rules::ScriptAbility &link)
{
    const rules::ResolveSegmentSupportLinkSpec linkSpec{link};
    return link.api == QLatin1String("ChangeZoneAll") && linkSpec.origin().contains(QLatin1String("Hand"));
}

/// Whether @p link puts cards into a hand when it runs (a bounce).
bool linkFillsHand(const rules::ScriptAbility &link)
{
    const rules::ResolveSegmentSupportLinkSpec linkSpec{link};
    return (link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("ChangeZoneAll")) &&
           linkSpec.destination().trimmed() == QLatin1String("Hand");
}

/// T8-480: whether @p link shuffles a library when it runs: an explicit Shuffle, a move into or out of a library
/// that shuffles, or a plain library search (it shuffles unless it says not to).
bool linkShufflesLibrary(const rules::ScriptAbility &link)
{
    const rules::ResolveSegmentSupportLinkSpec linkSpec{link};
    if (link.api == QLatin1String("Shuffle")) {
        return true;
    }
    const QString origin = linkSpec.origin().trimmed();
    const QString destination = linkSpec.destination().trimmed();
    if (link.api == QLatin1String("ChangeZone") && origin == QLatin1String("Library") && !linkSpec.hasDefined() &&
        !linkSpec.hasReorder() && linkSpec.shuffle().trimmed() != QLatin1String("False") &&
        linkSpec.noShuffle().trimmed() != QLatin1String("True")) {
        return true;
    }
    return (link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("ChangeZoneAll")) &&
           linkSpec.shuffle().trimmed() == QLatin1String("True") &&
           (destination == QLatin1String("Library") || origin == QLatin1String("Library"));
}

/// PER-API routing (target_spec.cpp): the zones a link's target may be in. The shared routing list wins when the
/// link writes a `TgtZone$` it supports, so the support check and this pick agree; otherwise the effect family's own
/// answer stands (the battlefield by default).
QStringList targetZonesOf(const rules::ScriptAbility &link)
{
    QStringList zones;
    for (const QString &zone : rules::targetZoneNames(link)) {
        zones.append(rules::forgeZoneToServerZoneIn(zone, {"Battlefield", "Graveyard", "Exile", "Stack"}));
    }
    zones.removeAll(QString());
    if (!zones.isEmpty()) {
        return zones;
    }
    if (const EffectHandler *handler = EffectHandlerRegistry::instance().find(link.api)) {
        return handler->targetZonesFor(link);
    }
    return {};
}

} // namespace resolveinternal

namespace
{

/// The links of @p links from @p at that are passes of @p loop, a RepeatEach spliced in ahead of the resolve: whole
/// copies of its RepeatSubAbility$ chain of CopyPermanent links whose tokens a link after the loop reads (Mirror
/// Match). Returns how many links they take, 0 when there are none; such passes ask nothing.
int tokenCopyPassLinks(const rules::CardFace &face,
                       const rules::ScriptAbility &loop,
                       const QList<rules::ScriptAbility> &links,
                       int at)
{
    int length = 0;
    for (QString key = rules::ResolveSegmentSupportLinkSpec(loop).repeatSubAbility().trimmed(); !key.isEmpty();
         ++length) {
        const rules::ScriptAbility inPass = rules::ScriptAbility::parse(face.svars.value(key));
        if (!inPass.isValid() || inPass.api != QLatin1String("CopyPermanent") || length >= links.size()) {
            return 0;
        }
        key = rules::ResolveSegmentSupportLinkSpec(inPass).subAbility().trimmed();
    }
    int taken = 0;
    while (length > 0 && at + taken + length <= links.size()) {
        for (int i = 0; i < length; ++i) {
            const rules::ScriptAbility &link = links.at(at + taken + i);
            if (link.api != QLatin1String("CopyPermanent") || !rules::ResolveSegmentSupportLinkSpec(link).hasNamed(
                                                                  QString::fromLatin1(rules::kTokensReadAfterLoop))) {
                return taken;
            }
        }
        taken += length;
    }
    return taken;
}

/// The links of @p face's @p loop, a RepeatEach over players, that one pass runs: its RepeatSubAbility$ chain when
/// every link runs straight through (plainBeforePause) and asks nothing at resolve time. Empty when the loop isn't over
/// players or a pass could pause itself (a resolve can't stop between two passes, because the resumed part doesn't know
/// them as passes any more, and every player chooses before anything is sacrificed or discarded, CR 101.4).
QStringList playerPassBody(const rules::CardFace &face, const rules::ScriptAbility &loop)
{
    QStringList body;
    if (!rules::ResolveSegmentSupportLinkSpec(loop).hasRepeatPlayers()) {
        return body;
    }
    static const QSet<QString> mayPause = {"Discard", "Sacrifice", "Scry", "Surveil"};
    for (QString key = rules::ResolveSegmentSupportLinkSpec(loop).repeatSubAbility().trimmed(); !key.isEmpty();) {
        const rules::ScriptAbility inPass = rules::ScriptAbility::parse(face.svars.value(key));
        if (!inPass.isValid() || !rules::plainBeforePause(inPass.api) || mayPause.contains(inPass.api) ||
            rules::asksExiledCardMove(inPass)) {
            return {};
        }
        body.append(inPass.api);
        key = rules::ResolveSegmentSupportLinkSpec(inPass).subAbility().trimmed();
    }
    return body;
}

/// The links of @p links from @p at that are passes of @p loop, a RepeatEach over players expanded ahead of the
/// resolve: whole copies of its playerPassBody(). Returns how many links they take, 0 when there are none or a pass
/// could pause itself. #4412: the passes count wherever they stand, not only ahead of a later RepeatCards$ marker, so a
/// late vote after the loop pauses.
int playerPassLinks(const rules::CardFace &face,
                    const rules::ScriptAbility &loop,
                    const QList<rules::ScriptAbility> &links,
                    int at)
{
    const QStringList body = playerPassBody(face, loop);
    const int length = int(body.size());
    if (length == 0) {
        return 0;
    }
    int taken = 0;
    while (at + taken + length <= links.size()) {
        for (int i = 0; i < length; ++i) {
            if (links.at(at + taken + i).api != body.at(i)) {
                return taken;
            }
        }
        taken += length;
    }
    return taken;
}

/// t8-1007: whether the Branch @p branch, met after the first @p at of @p links, is one the plan pauses before.
bool branchPausableAt(const rules::CardFace &face,
                      const rules::ScriptAbility &branch,
                      const QList<rules::ScriptAbility> &links,
                      int at)
{
    QList<rules::ScriptAbility> after;
    QString next = rules::ResolveSegmentSupportLinkSpec(branch).subAbility().trimmed();
    for (int hops = 0; hops < rules::kMaxSubAbilityHops && !next.isEmpty(); ++hops) {
        const rules::ScriptAbility later = rules::ScriptAbility::parse(face.svars.value(next));
        if (!later.isValid()) {
            break;
        }
        after.append(later);
        next = rules::ResolveSegmentSupportLinkSpec(later).subAbility().trimmed();
    }
    return rules::branchPausable(branch, links.mid(0, at), face.svars, after);
}

/// REPEAT-TYPES: the marker of a `RepeatTypesFrom$` loop over this resolve's imprinted cards.
bool isTypesMarker(const rules::ScriptAbility &link)
{
    const rules::ResolveSegmentSupportLinkSpec linkSpec{link};
    return link.api == QLatin1String("RepeatEach") && linkSpec.hasRepeatTypesFrom();
}

} // namespace

namespace resolveinternal
{

/// F1-6: whether @p links are the chain from @p first read straight down, every link before the last one that runs
/// through (nothing spliced in by a choice, a vote or a Branch). @p lateLinks: which of @p allLinks the plan expands
/// late.
bool pausableChain(const rules::CardFace &face,
                   const rules::ScriptAbility &first,
                   const QList<rules::ScriptAbility> &allLinks,
                   const QList<resolvesegment::LateLink> &lateLinks,
                   const QHash<int, std::pair<int, int>> &repeatPass)
{
    // CY3: a handler's continuation links (a connive's draw and discard stages) are inserted after the script's own
    // chain by the resolver, so they are not part of it.
    QList<rules::ScriptAbility> links;
    QList<bool> voteLate; // t8-995b: per link of links, a vote that waits for an earlier question
    for (int at = 0; at < allLinks.size(); ++at) {
        if (!rules::ResolveSegmentSupportLinkSpec(allLinks.at(at)).hasConniveStage()) {
            links.append(allLinks.at(at));
            voteLate.append(
                resolvesegment::lateLinkIs(lateLinks, at, resolvesegment::LateLink::Why::VoteAfterQuestion));
        }
    }
    // t8-707-s1b: a Token link that remembers the cards its own cost exiled (`TokenRemembered$ ExiledCards`) comes
    // after that payment's ChangeZone link, which runs straight through ahead of it, so it is not part of the chain
    // read here.
    if (first.api == QLatin1String("Token") &&
        rules::ResolveSegmentSupportLinkSpec(first).tokenRemembered().trimmed() == QLatin1String("ExiledCards") &&
        links.size() > 1 && links.first().api == QLatin1String("ChangeZone")) {
        links.removeFirst();
        voteLate.removeFirst();
    }
    // T8-678: a Charm that opens the chain stands for the modes the caster chose, spliced in its place; the chain is
    // those links read straight down, every one but the last running through (the parser's headCharm flow).
    if (first.api == QLatin1String("Charm")) {
        for (int i = 0; i + 1 < links.size(); ++i) {
            // the Charm's own marker links (CharmMemory) stay in the list ahead of its modes' links
            if (links.at(i).api != QLatin1String("Charm") && links.at(i).api != QLatin1String("CharmMemory") &&
                !rules::plainBeforePause(links.at(i).api)) {
                return false;
            }
        }
        return !links.isEmpty();
    }
    // #4403: a clash that waits for a hand move ends the planned chain; the links behind it are expanded, with it, in
    // the resumed segment.
    const bool endsInLateClash = resolvesegment::lateLinkIs(lateLinks, int(allLinks.size()) - 1,
                                                            resolvesegment::LateLink::Why::ClashAfterHandMove);
    const auto playerLoopPasses = [&](const rules::ScriptAbility &loop, int at) {
        const int matched = playerPassLinks(face, loop, links, at);
        if (matched <= 0 || at >= links.size() || links.at(at).api == QLatin1String("RepeatEach")) {
            return matched;
        }
        const auto tag = repeatPass.constFind(at);
        if (tag == repeatPass.constEnd()) {
            return matched;
        }
        const int group = tag->first;
        int tagged = 0;
        while (at + tagged < links.size() && repeatPass.value(at + tagged, {-1, -1}).first == group) {
            ++tagged;
        }
        return tagged > 0 && tagged <= matched ? tagged : matched;
    };
    rules::ScriptAbility step = first;
    for (int i = 0; i < links.size(); ++i) {
        if (endsInLateClash && i + 1 == links.size() && step.api == QLatin1String("Clash")) {
            return true;
        }
        if (step.isValid() && step.api == QLatin1String("GenericChoice") &&
            links.at(i).api != QLatin1String("GenericChoice")) {
            // t8-1034: the caster's choice was asked while the chain was planned and the branch picked is spliced in
            // its place; an optional Repeat heading it runs as if it stood in the chain, so the walk goes on there.
            for (const QString &choice :
                 rules::splitTrimmed(rules::ResolveSegmentSupportLinkSpec(step).choices(), ',')) {
                const rules::ScriptAbility branch = rules::ScriptAbility::parse(face.svars.value(choice));
                const rules::ScriptAbility pass = rules::ScriptAbility::parse(
                    face.svars.value(rules::ResolveSegmentSupportLinkSpec(branch).repeatSubAbility().trimmed()));
                if (rules::isOptionalRepeat(branch) && pass.isValid() && pass.api == links.at(i).api) {
                    step = branch;
                    break;
                }
            }
        }
        bool asksInPass = false; // a stop-checked Repeat whose pass asks: planned and run like an optional one
        if (step.api == QLatin1String("Repeat")) {
            for (QString key = rules::ResolveSegmentSupportLinkSpec(step).repeatSubAbility().trimmed();
                 !key.isEmpty();) {
                const rules::ScriptAbility inPass = rules::ScriptAbility::parse(face.svars.value(key));
                asksInPass = asksInPass || rules::asksExiledCardMove(inPass);
                key = rules::ResolveSegmentSupportLinkSpec(inPass).subAbility().trimmed();
            }
            asksInPass = asksInPass || rules::passAsks(step, face.svars);
        }
        if (rules::isOptionalRepeat(step) || asksInPass) {
            // #2900: its own targets, one pass as written, then the marker that asks for the next pass
            if (rules::ResolveSegmentSupportLinkSpec(step).hasValidTgts() &&
                links.at(i++).api != QLatin1String("TargetOnly")) {
                return false;
            }
            // t8-818d: a pass with a coin, die or choice was rewritten by its expansion; what it made must all run
            // straight through, up to the marker.
            bool lateExpanded = false;
            for (QString key = rules::ResolveSegmentSupportLinkSpec(step).repeatSubAbility().trimmed();
                 !key.isEmpty();) {
                const rules::ScriptAbility inPass = rules::ScriptAbility::parse(face.svars.value(key));
                lateExpanded = lateExpanded || (inPass.isValid() && (inPass.api == QLatin1String("RollDice") ||
                                                                     inPass.api == QLatin1String("FlipCoin") ||
                                                                     inPass.api == QLatin1String("GenericChoice")));
                key = rules::ResolveSegmentSupportLinkSpec(inPass).subAbility().trimmed();
            }
            if (lateExpanded) {
                for (; i < links.size() && links.at(i).api != QLatin1String("Repeat"); ++i) {
                    const QString &made = links.at(i).api;
                    if (!rules::plainInOptionalPass(made) && made != QLatin1String("RollDice") &&
                        made != QLatin1String("StoreSVar") && made != QLatin1String("FlipCoin") &&
                        made != QLatin1String("GenericChoice")) {
                        return false;
                    }
                }
            }
            for (QString key = lateExpanded ? QString()
                                            : rules::ResolveSegmentSupportLinkSpec(step).repeatSubAbility().trimmed();
                 !key.isEmpty(); ++i) {
                const rules::ScriptAbility inPass = rules::ScriptAbility::parse(face.svars.value(key));
                if (!inPass.isValid() || i >= links.size() || inPass.api != links.at(i).api ||
                    (!rules::plainInOptionalPass(inPass.api) && !rules::asksExiledCardMove(inPass) &&
                     // t8-1039b: Tainted Pact's pass remembers the imprinted card (Bookkeeping) and stores the
                     // library check (StoreSVar); both run straight through, so the pass still pauses at its move
                     !(asksInPass &&
                       (inPass.api == QLatin1String("Bookkeeping") || inPass.api == QLatin1String("StoreSVar"))))) {
                    return false;
                }
                key = rules::ResolveSegmentSupportLinkSpec(inPass).subAbility().trimmed();
            }
            if (i >= links.size() || links.at(i).api != QLatin1String("Repeat")) {
                return false;
            }
        } else if (const int passes =
                       step.isValid() && step.api == QLatin1String("RepeatEach")
                           ? (tokenCopyPassLinks(face, step, links, i) > 0 ? tokenCopyPassLinks(face, step, links, i)
                                                                           : playerLoopPasses(step, i))
                           : 0;
                   passes > 0) {
            i += passes - 1; // the loop's passes stand where its own link was
        } else if (step.isValid() && step.api == QLatin1String("RepeatEach") &&
                   links.at(i).api == QLatin1String("RepeatEach") &&
                   rules::ResolveSegmentSupportLinkSpec(links.at(i)).hasRepeatPlayers() &&
                   !playerPassBody(face, step).isEmpty()) {
            // A deferred loop over players is spliced by the planning loop; its plain passes count as pausable.
        } else if (step.isValid() && step.api == QLatin1String("Branch") && i > 0 &&
                   branchPausableAt(face, step, links, i)) {
            // t8-1007: a Branch the plan pauses before (branchPausable) stands as its expanded arm links, read in turn.
            const QList<rules::ScriptAbility> arms = rules::BranchPlan::parse(step, face.svars).links;
            if (i + arms.size() > links.size()) {
                return false;
            }
            for (int k = 0; k < arms.size(); ++k) {
                if (links.at(i + k).api != arms.at(k).api ||
                    (!rules::plainBeforePause(arms.at(k).api) &&
                     std::any_of(links.cbegin() + i + k + 1, links.cend(), [](const rules::ScriptAbility &after) {
                         return after.api != QLatin1String("Cleanup");
                     }))) {
                    return false;
                }
            }
            i += arms.size() - 1;
        } else if (!step.isValid() || step.api != links.at(i).api ||
                   (!rules::plainBeforePause(step.api) &&
                    // t8-1034: a Shuffle that opens the chain runs in the first part, before the question, like any
                    // plain link (the choice that follows is asked as the chain is planned).
                    !(i == 0 && step.api == QLatin1String("Shuffle") &&
                      rules::opensOptionalRepeatChoice(step, face.svars)) &&
                    // REVEAL-THEN-CHOICE: a GenericChoice left in the chain is asked after the reveal before it ran,
                    // and that reveal is the pause point's lead-in.
                    !(step.api == QLatin1String("GenericChoice") ||
                      // #4412: a vote that waits for an earlier question is a pause point wherever it stands; the
                      // links after it run in the resumed segment.
                      voteLate.at(i) ||
                      // t8-995b: the spacer a vote that waits (its late link record) follows asks nothing and has no
                      // effect.
                      (step.api == QLatin1String("BlankLine") && i + 1 < links.size() && voteLate.at(i + 1)) ||
                      (step.api == QLatin1String("PeekAndReveal") && i + 1 < links.size() &&
                       links.at(i + 1).api == QLatin1String("GenericChoice")) ||
                      // REPEAT-TYPES: the reveal that imprints the pool, then the types marker the plan pauses at (the
                      // marker's own passes and what follows them are planned in the resumed segment).
                      (step.api == QLatin1String("PeekAndReveal") && i + 1 < links.size() &&
                       isTypesMarker(links.at(i + 1))) ||
                      isTypesMarker(step)) &&
                    std::any_of(links.cbegin() + i + 1, links.cend(), [](const rules::ScriptAbility &after) {
                        return after.api != QLatin1String("Cleanup");
                    }))) {
            return false;
        }
        const QString sub = rules::ResolveSegmentSupportLinkSpec(step).subAbility().trimmed();
        step = sub.isEmpty() ? rules::ScriptAbility() : rules::ScriptAbility::parse(face.svars.value(sub));
    }
    return !step.isValid();
}

} // namespace resolveinternal

void resolvearms::followDyingPermanents(Step &step)
{
    for (const RememberedObject &planned : std::as_const(step.dying)) {
        Server_Player *holder = battlefieldHolder(planned);
        Server_Card *creature = holder ? sameObject(planned) : nullptr;
        if (!creature) {
            continue; // runLeaveStep reports it
        }
        for (const auto &key : step.cards.keys()) {
            if (key.first != holder && step.cards[key].removeOne(creature)) {
                step.cards[{holder, key.second}].append(creature);
                if (step.cards[key].isEmpty()) {
                    step.cards.remove(key);
                }
                break;
            }
        }
    }
}

// The LeaveBattlefield step of a resolve, also run by the last pick of a paused one (F1-6).
void resolvearms::runLeaveStep(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const Step &step,
                               const QString &cardName,
                               const std::function<int(Server_Card *)> &dealtTo,
                               GameEventStorage &ges,
                               QList<ResolveUndoStep> &undoSteps,
                               QList<Event_GameLogNotice> &notices,
                               const std::function<bool(int controllerId, int cardId)> &forget)
{
    // moveCard moves nothing at all when one card of its list is missing, so a card an earlier step already took off
    // the battlefield is left out (with a notice) instead of keeping the others there.
    const auto notMoved = [&](const QString &reason) {
        // The notice names a player; the gap log never does.
        gaplog::noteResolveGap(game, QStringLiteral("partial:step-skipped"), cardName, {}, {},
                               QStringLiteral("a permanent this moves could not leave the battlefield"),
                               QStringLiteral("resolve"));
        Event_GameLogNotice notice;
        notice.set_card_name(cardName.toStdString());
        notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        notice.set_reason(reason.toStdString());
        notices.append(notice);
    };
    auto leavingCards = step.cards;
    for (auto it = leavingCards.begin(); it != leavingCards.end();) {
        const Server_CardZone *table = it.key().first->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> present = table ? table->getCards() : QList<Server_Card *>();
        const QSet<Server_Card *> onTable(present.cbegin(), present.cend());
        const qsizetype missing = it.value().removeIf([&](Server_Card *c) { return !onTable.contains(c); });
        if (missing > 0) {
            // Not named: a token that left is deleted, so the pointer can't be read.
            notMoved(QStringLiteral("%1 permanent(s) of %2 were no longer on that battlefield; check them by hand")
                         .arg(missing)
                         .arg(it.key().first->getPlayerName()));
        }
        it = it.value().isEmpty() ? leavingCards.erase(it) : std::next(it);
    }
    QSet<QPair<int, int>> leavingSet;
    for (auto it = leavingCards.cbegin(); it != leavingCards.cend(); ++it) {
        const int controllerId = it.key().first->getPlayerId();
        for (const Server_Card *permanent : it.value()) {
            leavingSet.insert({controllerId, permanent->getId()});
        }
    }
    ResolveUndoStep undoStep;
    undoStep.kind = ResolveUndoStep::LeaveBattlefield;
    if (step.sacrificed) {
        for (auto it = leavingCards.cbegin(); it != leavingCards.cend(); ++it) {
            for (Server_Card *permanent : it.value()) {
                serverrules::noteSacrificeEvent(game, it.key().first, permanent);
                if (step.exploiter) {
                    noteExploited(game, library, permanent, it.key().first->getPlayerId(), step.exploiter);
                }
            }
        }
    }
    for (auto it = leavingCards.cbegin(); it != leavingCards.cend(); ++it) {
        Server_Player *battlefield = it.key().first;
        Server_Player *owner = it.key().second;
        const int batchStart = int(undoStep.leftBattlefield.size());
        QList<QPair<int, Server_Card *>> snapped; // where each card's snapshot is
        for (Server_Card *permanent : it.value()) {
            if (step.sacrificed) {
                serverrules::noteSacrificeHistory(game, library, battlefield, owner, permanent);
            }
            if (forget && forget(battlefield->getPlayerId(), permanent->getId())) {
                continue;
            }
            snapped.append({int(undoStep.leftBattlefield.size()), permanent});
            undoStep.leftBattlefield.append(
                snapshotCard(permanent, battlefield->getPlayerId(), owner->getPlayerId(), step.destination, step.x));
            // Damage this resolve marked is undone with the move; what was there before comes back.
            undoStep.leftBattlefield.last().damage = qMax(0, permanent->getDamage() - dealtTo(permanent));
            for (Server_Card *attached : permanent->getAttachedCards()) {
                if (attached->getZone() && attached->getZone()->getPlayer()) {
                    const int attOwner = attached->getZone()->getPlayer()->getPlayerId();
                    if (!leavingSet.contains({attOwner, attached->getId()})) {
                        undoStep.detachedAttachments.append({attOwner, attached->getId(), battlefield->getPlayerId(),
                                                             permanent->getId(),
                                                             attached->castAs().mode == CastMode::Bestow});
                    }
                }
            }
        }
        {
            const Server_Game::DestroyScope destroying(game, step.destroyed, step.causerId);
            if (effectsupport::leaveBattlefield(ges, battlefield, owner, it.value(), step.destination, step.x) !=
                Response::RespOk) {
                notMoved(QStringLiteral("some cards of %1 could not leave the battlefield; move them by hand")
                             .arg(owner->getPlayerName()));
                // Undo must not bring back what is still here.
                const QList<Server_Card *> here = owner->getZones().value(ZoneNames::TABLE)->getCards() +
                                                  battlefield->getZones().value(ZoneNames::TABLE)->getCards();
                QList<QPair<int, Server_Card *>> moved;
                QList<ResolveSnapshotCard> kept = undoStep.leftBattlefield.mid(0, batchStart);
                for (const auto &entry : snapped) {
                    if (!here.contains(entry.second)) {
                        moved.append({int(kept.size()), entry.second});
                        kept.append(undoStep.leftBattlefield.at(entry.first));
                    }
                }
                undoStep.leftBattlefield = kept;
                snapped = moved;
            }
        }
        // Record each surviving card's post-move id on its owner's destination zone.
        for (const auto &entry : snapped) {
            ResolveSnapshotCard &snap = undoStep.leftBattlefield[entry.first];
            if (!snap.wasToken) {
                snap.movedCardId = entry.second->getId();
            }
        }
    }
    if (!undoStep.leftBattlefield.isEmpty()) {
        undoSteps.append(undoStep);
        if (step.redirector) {
            notices.append(redirectNotice(step.redirector, step.destination, undoStep.leftBattlefield));
        }
        // Shuffled into a library: the Shuffle handler keeps the order from before the shuffle, so undo can restore it
        // and then pull the cards back out.
        if (step.shuffle && step.destination == QLatin1String(ZoneNames::DECK)) {
            QList<Server_Player *> shuffled;
            for (auto it = step.cards.cbegin(); it != step.cards.cend(); ++it) {
                if (it.key().second && !shuffled.contains(it.key().second)) {
                    shuffled.append(it.key().second);
                }
            }
            for (Server_Player *owner : shuffled) {
                Server_CardZone *ownerDeck = owner->getZones().value(ZoneNames::DECK);
                QVariantList order;
                for (const Server_Card *card : ownerDeck ? ownerDeck->getCards() : QList<Server_Card *>()) {
                    order.append(card->getId());
                }
                Command_Shuffle shuffle;
                shuffle.set_zone_name(ZoneNames::DECK);
                ResponseContainer rc(0);
                owner->cmdShuffle(shuffle, rc, ges);
                ResolveUndoStep shuffleStep =
                    effecthandlers::handlerStep(QStringLiteral("Shuffle"), owner->getPlayerId(), -1);
                shuffleStep.data.insert(QStringLiteral("order"), order);
                undoSteps.append(shuffleStep);
            }
        }
        // S2a1: the links after the move (they undo before the move, which is the step before them in the record).
        for (const auto &followUp : step.followUps) {
            followUp->execute(ges, undoSteps);
            followUp->finish();
        }
    }
}

namespace
{

Server_Card *findCardByRef(Server_Game *game, const resolvepause::SavedCardRef &ref)
{
    if (ref.playerId < 0 || ref.cardId < 0 || ref.zone.isEmpty()) {
        return nullptr;
    }
    Server_Player *owner = qobject_cast<Server_Player *>(game->getPlayers().value(ref.playerId, nullptr));
    Server_CardZone *zone = owner && !owner->getConceded() ? owner->getZones().value(ref.zone, nullptr) : nullptr;
    if (!zone) {
        return nullptr;
    }
    // By id in every zone: Server_CardZone::getCard reads the number as a position in a library.
    const QList<Server_Card *> &cards = zone->getCards();
    const auto found = std::find_if(cards.cbegin(), cards.cend(),
                                    [&ref](const Server_Card *each) { return each->getId() == ref.cardId; });
    return found == cards.cend() ? nullptr : *found;
}

} // namespace

namespace resolveinternal
{

resolvepause::SavedCardRef cardRefOf(const Server_Card *card)
{
    if (!card || !card->getZone() || !card->getZone()->getPlayer()) {
        return {};
    }
    return {card->getZone()->getPlayer()->getPlayerId(), card->getZone()->getName(), card->getId()};
}

PreCardSnap snapPreCard(Server_Game *game, const Server_Card *card)
{
    PreCardSnap s;
    s.ptr = card;
    if (card && card->getZone() && card->getZone()->getPlayer()) {
        s.playerId = card->getZone()->getPlayer()->getPlayerId();
        s.zone = card->getZone()->getName();
        s.cardId = card->getId();
        Server_Player *owner = nullptr;
        auto *ctrl = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        if (ctrl && effectsupport::findOwner(game, card, ctrl, owner).isEmpty() && owner) {
            s.ownerId = owner->getPlayerId();
        }
    }
    return s;
}

resolvepause::SavedCardRef resolveMovedSnap(Server_Game *game,
                                            const PreCardSnap &pre,
                                            const QList<ResolveUndoStep> &newSteps,
                                            const QHash<const Server_Card *, resolvepause::SavedCardRef> &stepRemaps)
{
    // The object itself, wherever the steps left it (drawn and then discarded, say). Only one that is gone is looked
    // for by the moves the steps recorded.
    for (Server_Player *player : pre.ptr ? serverrules::livePlayers(game) : QList<Server_Player *>()) {
        for (const Server_CardZone *zone : player->getZones()) {
            for (const Server_Card *card : zone->getCards()) {
                if (card == pre.ptr) {
                    return cardRefOf(card);
                }
            }
        }
    }
    resolvepause::SavedCardRef cur{pre.playerId, pre.zone, pre.cardId};
    bool moved = false;
    if (const auto it = stepRemaps.constFind(pre.ptr); it != stepRemaps.constEnd()) {
        cur = *it;
        moved = true;
    }
    for (const ResolveUndoStep &undoStep : newSteps) {
        if (undoStep.kind == ResolveUndoStep::LeaveBattlefield) {
            for (const ResolveSnapshotCard &snap : undoStep.leftBattlefield) {
                if (snap.playerId == cur.playerId && snap.cardId == cur.cardId && cur.zone == ZoneNames::TABLE) {
                    cur = {snap.ownerId, snap.destinationZone, snap.movedCardId};
                    moved = true;
                    break;
                }
            }
        } else if (undoStep.kind == ResolveUndoStep::Draw) {
            // S4c2: a remembered drawn card, noted in the library when the draw was planned, is in the hand now.
            if (undoStep.playerId == cur.playerId && cur.zone == ZoneNames::DECK &&
                undoStep.drawnCardIds.contains(cur.cardId)) {
                cur.zone = ZoneNames::HAND;
                moved = true;
            }
        } else if (undoStep.kind == ResolveUndoStep::Handler) {
            const QString destZone = undoStep.data.value(QStringLiteral("zone")).toString();
            if (destZone.isEmpty()) {
                continue;
            }
            if (undoStep.data.contains(QStringLiteral("fromId"))) {
                const int originPlayer = undoStep.data.value(QStringLiteral("originPlayer"), undoStep.playerId).toInt();
                const QString originZone = undoStep.data.value(QStringLiteral("origin")).toString();
                const int fromId = undoStep.data.value(QStringLiteral("fromId")).toInt();
                if (originPlayer == cur.playerId && originZone == cur.zone && fromId == cur.cardId) {
                    cur = {undoStep.data.value(QStringLiteral("holder"), undoStep.playerId).toInt(), destZone,
                           undoStep.cardId};
                    moved = true;
                }
            } else if (undoStep.handler == QLatin1String("ChangeZone") && undoStep.playerId == cur.playerId &&
                       undoStep.cardId == cur.cardId && cur.zone == ZoneNames::GRAVE) {
                cur = {undoStep.data.value(QStringLiteral("holder"), undoStep.playerId).toInt(), destZone,
                       undoStep.cardId};
                moved = true;
            } else if (undoStep.handler == QLatin1String("ChangeZoneAll") &&
                       undoStep.data.value(QStringLiteral("mode")).toString() == QLatin1String("cards") &&
                       undoStep.data.value(QStringLiteral("from")).toString() == cur.zone) {
                const QVariantList cards = undoStep.data.value(QStringLiteral("cards")).toList();
                const bool gainControl = undoStep.data.value(QStringLiteral("gainControl")).toBool();
                for (int i = 0; i + 2 < cards.size(); i += 3) {
                    if (cards.at(i).toInt() == cur.playerId && cards.at(i + 1).toInt() == cur.cardId) {
                        cur = {gainControl ? undoStep.playerId : cur.playerId, destZone, cards.at(i + 1).toInt()};
                        moved = true;
                        break;
                    }
                }
            }
        }
    }
    if (moved) {
        return cur;
    }
    if (Server_Card *still = findCardByRef(game, cur)) {
        return cardRefOf(still);
    }
    return {};
}

} // namespace resolveinternal

namespace
{

Target restoreSavedTarget(Server_Game *game, const resolvepause::SavedTarget &saved)
{
    Target out;
    if (saved.cardId < 0) {
        if (saved.playerId >= 0) {
            out.player = effecthandlers::findLivePlayer(game, saved.playerId);
        }
        return out;
    }
    Server_Player *ctrl = effecthandlers::findLivePlayer(game, saved.controllerId);
    Server_CardZone *zone = ctrl && !saved.zone.isEmpty() ? ctrl->getZones().value(saved.zone, nullptr) : nullptr;
    if (Server_Card *c = zone ? zone->getCard(saved.cardId) : nullptr) {
        out.card = c;
        out.controller = ctrl;
        out.zone = saved.zone;
    }
    return out;
}

} // namespace

namespace resolveinternal
{

resolvepause::SavedTarget saveTargetValue(Server_Game *game, const Target &t)
{
    resolvepause::SavedTarget out;
    if (t.card && t.controller) {
        out.controllerId = t.controller->getPlayerId();
        out.zone = t.zone.isEmpty() && t.card->getZone() ? t.card->getZone()->getName() : t.zone;
        out.cardId = t.card->getId();
        Server_Player *owner = nullptr;
        if (effectsupport::findOwner(game, t.card, t.controller, owner).isEmpty() && owner) {
            out.ownerId = owner->getPlayerId();
        }
    } else if (t.player) {
        out.playerId = t.player->getPlayerId();
    }
    return out;
}

/// An Omen that resolved goes into its owner's library; the caller shuffles it as the move's follow-up.
void omenIntoLibrary(effectsupport::MoveVerdict &verdict)
{
    verdict = effectsupport::MoveVerdict();
    verdict.zone = ZoneNames::DECK;
    verdict.shuffle = true;
}

void moveSpellOffStack(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       Server_Card *card,
                       Server_CardZone *stack,
                       Server_Player *caster,
                       Server_Player *spellOwner,
                       const QString &resolvedDungeonScript,
                       bool flashbackExile,
                       bool adventureExile,
                       bool buybackToHand,
                       bool spellToExile,
                       const rules::ZoneMoveSpec &exileCounters,
                       const effectsupport::MoveVerdict &spellVerdict,
                       ResolveRecord &record,
                       GameEventStorage &ges,
                       const QList<std::shared_ptr<PlannedEffect>> &followUps,
                       bool paradigmArm,
                       bool spellResolved)
{
    Server_Player *moveActor = caster;
    if (card->isOfferedTrigger() && stack && stack->getPlayer()) {
        if (auto *holder = qobject_cast<Server_Player *>(stack->getPlayer())) {
            moveActor = holder;
        }
    }
    Server_Player *moveOwner = card->isOfferedTrigger() ? moveActor : spellOwner;
    const Server_AbstractPlayer::CrossOwnerMoves cross(moveActor);
    // KW-PARADIGM: what the effect names, read before the move (a copy is gone once it leaves the stack).
    const QString armedName = !card->getCopyOf().isEmpty() ? card->getCopyOf() : card->getName();
    const QString armedProviderId = card->getProviderId();
    const QString armedFace = card->getActiveFace();
    // G1a: a grouped trigger offer resolved one member: the token stays for the next one, where it already is in the
    // stack order.
    if (card->isOfferedTrigger() && !card->isOfferedAbility() && !card->getOfferedQueue().isEmpty()) {
        record.groupMember = card->currentOfferedMember();
        record.spellGroupAdvanced = true;
        card->advanceOfferedMember();
        effectsupport::refreshOfferGroupText(moveActor, card, ges);
        return;
    }
    if (!card->isOfferedTrigger()) {
        // The ZoneChanged event this move notes reads this to tell a resolved spell from a countered or fizzled one.
        card->setSpellResolved(spellResolved);
    }
    if (flashbackExile) {
        const QString name = nameOf(card);
        // The notice names the stored cast option's leave reason (Flashback, Harmonize, Jump-start, Aftermath, Beam me
        // up, or the permission). Read before the move: the exile is a new object and clears it.
        QString reason = card->getCastOptionLeaveReason();
        if (reason.isEmpty()) {
            reason = QStringLiteral("flashback");
        }
        moveCards(ges, caster, stack, {card}, spellOwner->getZones().value(ZoneNames::EXILE), 0);
        const int spellId = card->getId();
        record.spellMovedCardId = spellId;
        record.spellZone = ZoneNames::EXILE;
        Event_GameLogNotice exiled;
        exiled.set_notice_type(Event_GameLogNotice::ALT_CAST_EXILED);
        exiled.set_card_id(spellId);
        exiled.set_card_name(name.toStdString());
        exiled.set_zone_name(ZoneNames::EXILE);
        exiled.set_reason(reason.toStdString());
        ges.enqueueGameEvent(exiled, caster->getPlayerId());
    } else if (adventureExile) {
        const QString name = nameOf(card);
        Server_CardZone *exile = spellOwner->getZones().value(ZoneNames::EXILE);
        const QList<Server_Card *> exiledBefore = exile->getCards();
        moveCards(ges, caster, stack, {card}, exile, 0);
        Server_Card *exiled = nullptr;
        for (Server_Card *candidate : exile->getCards()) {
            if (!exiledBefore.contains(candidate)) {
                exiled = candidate;
            }
        }
        const int spellId = exiled ? exiled->getId() : -1;
        record.spellMovedCardId = spellId;
        record.spellZone = ZoneNames::EXILE;
        if (exiled) {
            exiled->setAnnotation(QStringLiteral("On an adventure"));
            Event_SetCardAttr annotated;
            annotated.set_zone_name(ZoneNames::EXILE);
            annotated.set_card_id(spellId);
            annotated.set_attribute(AttrAnnotation);
            annotated.set_attr_value("On an adventure");
            setAnnotationFields(annotated, caster->getGame(), *exiled, QStringLiteral("On an adventure"));
            ges.enqueueGameEvent(annotated, caster->getPlayerId());
        }
        Event_GameLogNotice exiledNotice;
        exiledNotice.set_notice_type(Event_GameLogNotice::ALT_CAST_EXILED);
        exiledNotice.set_card_id(spellId);
        exiledNotice.set_card_name(name.toStdString());
        exiledNotice.set_zone_name(ZoneNames::EXILE);
        exiledNotice.set_reason("adventure");
        ges.enqueueGameEvent(exiledNotice, caster->getPlayerId());
    } else if (!spellVerdict.redirector && spellVerdict.shuffle &&
               spellVerdict.zone == QLatin1String(ZoneNames::DECK)) {
        // An Omen: the shuffle is a follow-up. Undo takes the card out of the library first, then puts the order of the
        // other cards back.
        moveCards(ges, caster, stack, {card}, spellOwner->getZones().value(ZoneNames::DECK), 0);
        record.spellMovedCardId = card->getId();
        record.spellZone = ZoneNames::DECK;
    } else if (buybackToHand) {
        moveCards(ges, caster, stack, {card}, spellOwner->getZones().value(ZoneNames::HAND), 0);
        record.spellMovedCardId = card->getId();
        record.spellZone = ZoneNames::HAND;
    } else if (spellToExile) {
        moveCards(ges, caster, stack, {card}, spellOwner->getZones().value(ZoneNames::EXILE), 0);
        record.spellMovedCardId = card->getId();
        record.spellZone = ZoneNames::EXILE;
        if (exileCounters.withCountersAmount > 0) {
            Server_CardZone *exile = spellOwner->getZones().value(ZoneNames::EXILE);
            (void)mutators::setCardCounterByType(ges, spellOwner->getPlayerId(), exile, card,
                                                 exileCounters.withCountersType, exileCounters.withCountersAmount);
        }
    } else if (spellVerdict.redirector) {
        const QString name = nameOf(card);
        Server_CardZone *landing = spellOwner->getZones().value(spellVerdict.zone);
        const QList<Server_Card *> landedBefore = landing->getCards();
        moveCards(ges, caster, stack, {card}, landing,
                  spellVerdict.zone == QLatin1String(ZoneNames::DECK) ? spellVerdict.libraryPosition : 0);
        record.spellMovedCardId = card->getId();
        record.spellZone = spellVerdict.zone;
        // `ExiledWithEffectSource$ True`: the exiled spell is recorded as exiled with the Effect's source (Rod of
        // Absorption, River Song's Diary read it back as `ExiledWith`). Undo drops the record before the move.
        if (spellVerdict.exiledWithEffect && spellVerdict.zone == QLatin1String(ZoneNames::EXILE)) {
            Server_Card *exiled = nullptr;
            for (Server_Card *candidate : landing->getCards()) {
                if (!landedBefore.contains(candidate)) {
                    exiled = candidate;
                }
            }
            const Server_Card *host = spellVerdict.redirector;
            if (exiled && host) {
                EffectStatic entry;
                entry.controllerId = caster->getPlayerId();
                entry.sourcePlayerId = host->getZone() && host->getZone()->getPlayer()
                                           ? host->getZone()->getPlayer()->getPlayerId()
                                           : caster->getPlayerId();
                entry.sourceCardId = host->getId();
                entry.sourceCard = host;
                entry.sourceSerial = host->getSerial();
                entry.exiledWith = true;
                // The host as the Effect found it, not as it is now: a host that left and came back while the spell was
                // on the stack is a new object that exiled nothing (CR 400.7, 607.2a).
                entry.sourceZoneChanges = host->getZoneChanges();
                entry.exiledByCard = serverrules::linkedCardOf(library, host).value_or(QString());
                for (const EffectStatic &held : game->getEffectStatics()) {
                    if (held.id == spellVerdict.effectId) {
                        entry.sourceZoneChanges = held.sourceZoneChanges;
                        // The card whose ability made the Effect.
                        if (const QString card =
                                serverrules::linkedCardOf(library, serverrules::entryFaceOf(library, host, held));
                            !card.isEmpty()) {
                            entry.exiledByCard = card;
                        }
                        break;
                    }
                }
                entry.duration = serverrules::Duration::permanent();
                entry.remembered.append({exiled, exiled->getId(), ZoneNames::EXILE});
                ResolveUndoStep linkStep =
                    effecthandlers::handlerStep(QStringLiteral("ChangeZone"), caster->getPlayerId(), -1);
                linkStep.data.insert(QStringLiteral("exileLinkId"), game->addEffectStatic(entry));
                record.steps.append(linkStep);
            }
        }
        // A once-only Effect line (`RetiresEffect`, the self-exile tail) is used up by the one spell it replaced.
        if (spellVerdict.retiresEffect && spellVerdict.effectId >= 0) {
            ResolveUndoStep retireStep;
            if (effectsupport::retireEffectStatic(game, spellVerdict.effectId, retireStep)) {
                record.steps.append(retireStep);
            }
        }
        QList<ResolveSnapshotCard> named{record.spellSnapshot};
        named.first().name = name;
        ges.enqueueGameEvent(redirectNotice(spellVerdict.redirector, spellVerdict.zone, named), caster->getPlayerId());
    } else {
        CardToMove spellMove;
        spellMove.set_card_id(card->getId());
        mutators::moveCard(moveActor, ges, stack, {&spellMove}, moveOwner->getZones().value(ZoneNames::GRAVE), 0, 0);
        if (moveOwner != moveActor) {
            record.spellMovedCardId = card->getId();
        }
    }
    // KW-PARADIGM: the caster's trigger for this name, armed once however the spell (or its copy) left the stack.
    if (paradigmArm) {
        const int effectId = armParadigm(game, caster, armedName, armedProviderId, armedFace);
        if (effectId >= 0) {
            ResolveUndoStep undoStep = effecthandlers::handlerStep(
                QStringLiteral("DelayedTrigger"), caster->getPlayerId(), -1); // its undo removes the effect by id
            undoStep.data.insert(QStringLiteral("effectId"), effectId);
            record.steps.append(undoStep);
        }
    }
    // S2a1: the links after the move (their undo steps follow the move's, so undo takes them back first).
    for (const auto &followUp : followUps) {
        followUp->execute(ges, record.steps);
        followUp->finish();
    }
    if (!resolvedDungeonScript.isEmpty()) {
        effecthandlers::completeDungeonIfDone(game, library, caster, resolvedDungeonScript, ges, record.steps);
    }
}

} // namespace resolveinternal

namespace
{

/// F3-4: the first link of the chain an offered token @p card stands for, or an invalid link. Reads the face the
/// resolver reads: the grantor's face for a granted ability, the source's face for every other offer.
rules::ScriptAbility offeredRoot(Server_Game *game,
                                 const rules::CardScriptLibrary &library,
                                 const Server_Card *card,
                                 const QString &faceName,
                                 const rules::CardFace *&faceOut)
{
    rules::ScriptAbility root;
    faceOut = nullptr;
    if (card->isOfferedAbility() && card->getOfferedAbility() == rules::kGrantedAbilityOffer) {
        const GrantedAbilityLine granted = grantedAbilityLineOf(library, card);
        if (granted.face) {
            faceOut = granted.face;
            root = granted.line;
        }
        return root;
    }
    const FaceChoice choice = chooseFace(library, card, faceName);
    if (!choice) {
        return root;
    }
    const rules::CardFace &face = choice.script->faces[choice.face];
    faceOut = &face;
    if (card->isOfferedAbility()) { // first: isOfferedTrigger() is true for an activated ability too
        const int index = card->getOfferedAbility();
        if (index >= 0 && index < face.abilities.size()) {
            root = face.abilities[index];
        }
        return root;
    }
    const int index = card->getOfferedTrigger();
    const auto chainOf = [&face](const rules::ScriptAbility &triggerLine) {
        const QString execute = rules::ResolveSegmentSupportLinkSpec(triggerLine).execute().trimmed();
        return face.svars.contains(execute) ? rules::ScriptAbility::parse(face.svars.value(execute))
                                            : rules::ScriptAbility();
    };
    if (index == rules::kImmediateTriggerOffer) {
        const QString execute = card->getOfferedTriggerSvar().trimmed();
        if (face.svars.contains(execute)) {
            root = rules::ScriptAbility::parse(face.svars.value(execute));
        }
    } else if (index == rules::kGrantedTriggerOffer) {
        // The SVar of an AddTrigger$ grant, or `#T<n>` for a gained printed trigger (GainsTriggerAbsOf).
        const rules::ScriptAbility triggerLine = grantedTriggerLineOf(face, card->getOfferedTriggerSvar().trimmed());
        if (triggerLine.isValid()) {
            root = chainOf(triggerLine);
        }
    } else if (rules::isEffectTriggerOffer(index)) {
        for (const EffectStatic &candidate : game->getEffectStatics()) {
            if (candidate.id != rules::effectIdOfOffer(index)) {
                continue;
            }
            const QString svar = candidate.triggers.value(rules::effectOrdinalOfOffer(index));
            if (face.svars.contains(svar)) {
                const rules::ScriptAbility triggerLine =
                    candidate.extraTurnDelayed
                        ? rules::extraTurnDelayedTriggerLine(face.svars.value(svar), candidate.delayedExecute)
                        : rules::effectTriggerLine(face.svars.value(svar), true);
                root = chainOf(triggerLine);
            }
        }
    } else if (rules::isSagaOffer(index)) {
        rules::sagaOfferLink(face, index, &root);
    } else if (index >= 0 && index < face.triggers.size()) {
        root = face.triggers[index];
    }
    return root;
}

} // namespace

namespace resolveinternal
{

/// F3-4: the offered trigger or ability @p card was refused. When it is a chain that remembers on a permanent that
/// keeps its memory for another ability, a player resolves it by hand and the server cannot know what was remembered:
/// the permanent's memory is unknown from now on. Changes no visible state.
void noteRefusedRemember(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         Server_Card *card,
                         const QString &faceName)
{
    const QList<QPointer<Server_Card>> keepers = serverrules::memoryKeepersOf(game, library, card, faceName);
    if (!keepers.isEmpty() && keepers.first()) {
        keepers.first()->markRememberedMissed();
    }
}

} // namespace resolveinternal

QList<QPointer<Server_Card>> serverrules::memoryKeepersOf(Server_Game *game,
                                                          const rules::CardScriptLibrary &library,
                                                          const Server_Card *card,
                                                          const QString &faceName,
                                                          bool takenOff)
{
    if (!card->isOfferedTrigger() && !card->isOfferedAbility()) {
        return {};
    }
    const rules::CardFace *face = nullptr;
    const rules::ScriptAbility root = offeredRoot(game, library, card, faceName, face);
    if (!face || !root.isValid() || !rules::chainRemembers(*face, root) ||
        !rules::memoryUseOf(*face).persistsRemembered) {
        return {};
    }
    const bool granted = !card->isOfferedAbility() && card->getOfferedTrigger() == rules::kGrantedTriggerOffer;
    const rules::ScriptAbility line =
        granted ? grantedTriggerLineOf(*face, card->getOfferedTriggerSvar().trimmed()) : root;
    if (takenOff && rules::ResolveSegmentSupportLinkSpec(line).hasOptionalDecider()) {
        return {};
    }
    QList<QPointer<Server_Card>> keepers{card->getOfferedTriggerSource()};
    for (const OfferedMember &member : card->getOfferedQueue()) {
        keepers.append(qobject_cast<Server_Card *>(member.source.data()));
    }
    for (QPointer<Server_Card> &keeper : keepers) {
        if (keeper && (!keeper->getZone() || keeper->getZone()->getName() != QLatin1String(ZoneNames::TABLE))) {
            keeper.clear(); // it left the battlefield: a new object keeps nothing
        }
    }
    return keepers;
}

int serverrules::opponentWhoMayResolve(Server_Game *game,
                                       const rules::CardScriptLibrary &library,
                                       const Server_Player *controller,
                                       Server_Card *offer)
{
    if (!offer->isOfferedTrigger() || offer->isOfferedAbility() || offer->getFaceDown()) {
        return -1;
    }
    const QList<StackRef> &order = game->stack().getStackOrder(); // bottom to top; a grouped offer is one entry
    if (order.isEmpty() || !(order.last() == StackRef{controller->getPlayerId(), offer->getId()})) {
        return -1; // what is above it resolves first (CR 608.1)
    }
    const rules::CardFace *face = nullptr;
    rules::ScriptAbility trigger = offeredRoot(game, library, offer, {}, face);
    const int index = offer->getOfferedTrigger();
    if (face && index == rules::kGrantedTriggerOffer) {
        trigger = grantedTriggerLineOf(*face, offer->getOfferedTriggerSvar().trimmed());
    } else if (!face || index < 0 || index >= face->triggers.size()) {
        return -1;
    }
    const auto linkAt = [face](const rules::ScriptAbility &from, const QString &key) {
        const QString svar = from.param(key).trimmed();
        return face->svars.contains(svar) ? rules::ScriptAbility::parse(face->svars.value(svar))
                                          : rules::ScriptAbility();
    };
    const rules::ScriptAbility first = linkAt(trigger, QStringLiteral("Execute"));
    if (!first.isValid()) {
        return -1;
    }
    constexpr int maxLinks = 32; // a script whose links form a loop
    rules::ScriptAbility link = first;
    for (int i = 0; link.isValid(); ++i) {
        if (i == maxLinks || rules::ResolveSegmentSupportLinkSpec(link).hasValidTgts()) {
            return -1;
        }
        link = linkAt(link, QStringLiteral("SubAbility"));
    }

    QStringList words;
    const auto addWord = [&words](const rules::ScriptAbility &line, const QString &key) {
        if (line.has(key)) {
            words.append(line.param(key).trimmed());
        }
    };
    addWord(trigger, QStringLiteral("OptionalDecider"));
    if (rules::ResolveSegmentSupportLinkSpec(first).hasUnlessCost()) {
        words.append(
            rules::ResolveSegmentSupportLinkSpec(first).unlessPayer().trimmed()); // none written: nobody we can name
    }
    addWord(first, QStringLiteral("Chooser"));
    if (words.isEmpty()) {
        addWord(first, rules::ResolveSegmentSupportLinkSpec(first).hasDefinedPlayer() ? QStringLiteral("DefinedPlayer")
                                                                                      : QStringLiteral("Defined"));
    }
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.library = &library;
    ctx.caster = const_cast<Server_Player *>(controller);
    ctx.spell = offer;
    ctx.players = livePlayers(game);
    int found = -1;
    for (const QString &word : words) {
        const rules::PlayerSpec spec = rules::PlayerSpec::parse(word);
        QList<Server_Player *> named;
        if (!spec.usesTriggered() || !definedresolver::resolvePlayers(spec, ctx, named).isEmpty() ||
            named.size() != 1 || named.first() == controller ||
            (found != -1 && named.first()->getPlayerId() != found)) {
            return -1;
        }
        found = named.first()->getPlayerId();
    }
    // A grouped offer may hold events about different players: every member's players must be the current one's.
    const TriggerEventRecord &now = offer->getOfferedEvent();
    const auto samePlayers = [&now](const OfferedMember &member) {
        const TriggerEventRecord &other = member.event;
        return other.player == now.player && other.activator == now.activator && other.owner == now.owner &&
               other.cardController == now.cardController && other.abilityController == now.abilityController &&
               other.defendingPlayer == now.defendingPlayer && other.attackerController == now.attackerController &&
               other.damagedPlayer == now.damagedPlayer && other.damagedCard == now.damagedCard &&
               other.damageSourceController == now.damageSourceController &&
               other.blockerController == now.blockerController && other.causeController == now.causeController &&
               other.eventTargetPlayers == now.eventTargetPlayers && other.attacker == now.attacker &&
               other.votedSame == now.votedSame && other.votedDiff == now.votedDiff;
    };
    const QList<OfferedMember> &queue = offer->getOfferedQueue();
    return std::all_of(queue.cbegin(), queue.cend(), samePlayers) ? found : -1;
}

Server_Player *serverrules::offerAbilityController(Server_Game *game, const Server_Card *offer, Server_Player *fallback)
{
    if (!game || !offer || !offer->isOfferedTrigger() || offer->isOfferedAbility()) {
        return fallback;
    }
    const int id = offer->getOfferedEvent().abilityController;
    if (id < 0) {
        return fallback;
    }
    if (auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(id, nullptr));
        player && !player->getConceded()) {
        return player;
    }
    return fallback;
}

namespace resolveinternal
{

/// Whether a `SetPower$` / `SetToughness$` static on a battlefield might be setting @p subject's base P/T (layer 7b),
/// which only the recompute works out. A `Card.Self` one speaks of its own holder, and a characteristic-defining one
/// (layer 7a) likewise.
bool staticMaySetBasePt(const QList<Server_Player *> &players,
                        const rules::CardScriptLibrary &library,
                        const Server_Card *subject)
{
    for (const Server_Player *player : players) {
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
            if (permanent->getFaceDown() || permanent->getPhasedOut()) {
                continue;
            }
            const rules::CardFace *held = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &line : held ? held->statics : QList<rules::ScriptAbility>()) {
                const bool ownOnly =
                    rules::ResolveSegmentSupportLinkSpec(line).affected().trimmed() == QLatin1String("Card.Self") ||
                    rules::ResolveSegmentSupportLinkSpec(line).characteristicDefining().trimmed() ==
                        QLatin1String("True");
                if ((rules::ResolveSegmentSupportLinkSpec(line).hasSetPower() ||
                     rules::ResolveSegmentSupportLinkSpec(line).hasSetToughness()) &&
                    (permanent == subject || !ownOnly)) {
                    return true;
                }
            }
        }
    }
    return false;
}

} // namespace resolveinternal

namespace resolvepause
{

QString resumeSegment(Server_Game *game,
                      const PendingResolve &pending,
                      PausedResolve &paused,
                      const QList<QStringList> &answers,
                      PromptCursor &cursor,
                      GameEventStorage &ges,
                      bool planOnly,
                      bool &stillPaused)
{
    stillPaused = false;
    if (!paused.resume) {
        return QStringLiteral("missing pause continuation state");
    }
    const rules::CardScriptLibrary *libraryPtr = game && game->getRoom() && game->getRoom()->getServer()
                                                     ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                     : nullptr;
    Server_Player *stackOwner = findLivePlayer(game, pending.casterId);
    if (!libraryPtr || !stackOwner) {
        return QStringLiteral("the caster has left the game");
    }
    Server_CardZone *stack = stackOwner->getZones().value(ZoneNames::STACK, nullptr);
    Server_Card *card = stack ? stack->getCard(pending.cardId) : nullptr;
    if (!card) {
        return QStringLiteral("the spell is no longer on the stack");
    }
    Server_Player *caster = serverrules::offerAbilityController(game, card, stackOwner);
    const PauseResumeState &st = *paused.resume;
    const QList<Server_Player *> players = livePlayers(game);
    Server_Card *sourcePermanent =
        st.sourceCardId >= 0 ? findCardByRef(game, {st.sourcePlayerId, st.sourceZone, st.sourceCardId}) : nullptr;

    const auto restoreTargetList = [&](const QList<SavedTarget> &saved) {
        QList<Target> out;
        for (const SavedTarget &each : saved) {
            if (const Target restored = restoreSavedTarget(game, each); restored.card || restored.player) {
                out.append(restored);
            }
        }
        return out;
    };
    QHash<int, QList<Target>> restoredTargets;
    for (auto it = st.linkTargets.cbegin(); it != st.linkTargets.cend(); ++it) {
        restoredTargets.insert(it.key(), restoreTargetList(it.value()));
    }
    QList<Target> restoredLatest = restoreTargetList(st.latestTargets);
    QList<Target> restoredParent = restoreTargetList(st.parentTargets);
    QList<Target> restoredChain = restoreTargetList(st.chainTargets);

    SegmentContext seg{game,
                       caster,
                       *libraryPtr,
                       card,
                       stack,
                       st.faceName,
                       st.face,
                       st.choiceFaceIndex,
                       st.choiceAlternateMode,
                       false,
                       sourcePermanent,
                       st.links.isEmpty() ? rules::ScriptAbility() : st.links.first(),
                       players,
                       rules::FaceSupport{},
                       QStringList{},
                       st.wardOffer,
                       findCardByRef(game, st.wardedSpell),
                       st.auraSpell,
                       st.charmModeChosen,
                       false,
                       st.spellAscends,
                       st.readAheadChapter,
                       st.resolvedLimitPlayerId,
                       st.resolvedLimitZone,
                       st.resolvedLimitCardId,
                       st.resolvedLimitKey,
                       st.links,
                       st.gates,
                       restoredTargets,
                       QList<bool>(st.links.size(), false),
                       QStringList{},
                       QHash<int, BranchTag>{},
                       QHash<int, std::pair<int, int>>{},
                       QHash<int, QList<Server_Card *>>{},
                       QSet<int>{},
                       QSet<int>{},
                       QHash<int, QList<Server_Player *>>{},
                       QHash<int, rules::ScriptAbility>{},
                       QList<std::shared_ptr<guardedeffect::BranchGate>>{},
                       QList<std::pair<Server_Player *, rules::ManaPool>>{},
                       QStringList{}};
    seg.startLinkIndex = st.nextLinkIndex;
    seg.latestTargets = std::move(restoredLatest);
    seg.parentTargets = std::move(restoredParent);
    seg.chainTargets = std::move(restoredChain);
    seg.targetedController = findLivePlayer(game, st.targetedControllerId);
    seg.targetedOwner = findLivePlayer(game, st.targetedOwnerId);
    seg.chosenPlayer = findLivePlayer(game, st.chosenPlayerId);
    seg.playerWasChosen = st.playerWasChosen;
    seg.choiceResolvedToNoOp = st.choiceResolvedToNoOp;
    seg.fizzled = st.fizzled;
    seg.conditionLapsed = st.conditionLapsed;
    seg.supportedEffects = st.supportedEffects;
    seg.handChangedByOther = st.handChangedByOther;
    seg.handChangedBy = st.handChangedBy;
    seg.boardChangedBy = st.boardChangedBy;
    seg.nonDrawStepPlanned = st.nonDrawStepPlanned;
    seg.nextTokenGroup = st.nextTokenGroup;
    seg.spellSelfExile = st.spellSelfExile;
    seg.exileCounters = st.exileCounters;
    seg.chapterResolvedNoted = st.chapterResolvedNoted;
    seg.resolutionNumber = st.resolutionNumber;
    seg.priorDealt = paused.dealt;
    seg.priorDeathtouch = paused.deathtouchDealt;
    seg.hasCursor = true;
    seg.isResume = true;
    seg.planOnly = planOnly;
    seg.paused = std::shared_ptr<PausedResolve>(&paused, [](PausedResolve *) {});
    if (!planOnly) {
        seg.existingRecord = &paused.record;
    }

    seg.remembered.amount = st.remembered.amount;
    seg.remembered.produced = st.remembered.produced;
    seg.remembered.highestDiscarded = st.remembered.highestDiscarded;
    seg.remembered.cleared = st.remembered.cleared;
    seg.remembered.revealed = st.remembered.revealed;
    seg.remembered.chosenProduced = st.remembered.chosenProduced;
    seg.remembered.imprintedProduced = st.remembered.imprintedProduced;
    seg.remembered.pendingTokenGroups = st.remembered.pendingTokenGroups;
    seg.remembered.pendingImprintGroups = st.remembered.pendingImprintGroups;
    seg.remembered.chosenRight = st.remembered.chosenRight;
    seg.remembered.chosenEvenOdd = st.remembered.chosenEvenOdd;
    seg.remembered.chosenNumber = st.remembered.chosenNumber;
    seg.remembered.svars = st.remembered.svars;
    seg.remembered.playersProduced = st.remembered.playersProduced;
    for (const int id : st.remembered.playerIds) {
        if (Server_Player *each = findLivePlayer(game, id)) {
            seg.remembered.players.append(each);
        }
    }
    seg.splicedSvars = st.splicedSvars;
    seg.rollsPlanned = st.rollsPlanned;
    seg.offersPlanned = st.offersPlanned;
    seg.randomCharmsPlanned = st.randomCharmsPlanned;
    seg.lateLinks = st.lateLinks;
    for (const SavedCardRef &ref : st.remembered.cards) {
        if (Server_Card *c = findCardByRef(game, ref)) {
            seg.remembered.cards.append(c);
        }
    }
    for (const SavedCardRef &ref : st.remembered.chosen) {
        if (Server_Card *c = findCardByRef(game, ref)) {
            seg.remembered.chosen.append(c);
        }
    }
    for (const SavedCardRef &ref : st.remembered.imprinted) {
        if (Server_Card *c = findCardByRef(game, ref)) {
            seg.remembered.imprinted.append(c);
        }
    }
    for (const SavedCardRef &ref : st.remembered.movedFromLibrary) {
        if (Server_Card *c = findCardByRef(game, ref)) {
            seg.remembered.movedFromLibrary.insert(c);
        }
    }
    for (auto it = st.remembered.tokenGroups.cbegin(); it != st.remembered.tokenGroups.cend(); ++it) {
        QList<Server_Card *> toks;
        for (const SavedCardRef &ref : it.value()) {
            if (Server_Card *c = findCardByRef(game, ref)) {
                toks.append(c);
            }
        }
        seg.tokenGroupCards.insert(it.key(), toks);
    }
    if (!seg.remembered.pendingTokenGroups.isEmpty()) {
        // TOKEN-MEMORY: the pause was made so a later link could read the tokens an earlier Token link made. They are
        // on the battlefield now, so the resumed segment reads them as the ordinary remembered cards.
        for (int group : seg.remembered.pendingTokenGroups) {
            for (Server_Card *token : seg.tokenGroupCards.value(group)) {
                if (!seg.remembered.cards.contains(token)) {
                    seg.remembered.cards.append(token);
                }
            }
        }
        seg.remembered.pendingTokenGroups.clear();
        seg.remembered.produced = true;
    }
    if (!seg.remembered.pendingImprintGroups.isEmpty()) {
        // IMPRINT-TOKENS: the tokens an earlier Token/CopyPermanent link of this resolve imprinted exist now. A later
        // link of this resolve reads them as this resolve's imprinted cards, not every card the source kept from
        // earlier resolves.
        for (int group : seg.remembered.pendingImprintGroups) {
            for (Server_Card *token : seg.tokenGroupCards.value(group)) {
                if (!seg.remembered.imprinted.contains(token)) {
                    seg.remembered.imprinted.append(token);
                }
            }
        }
        seg.remembered.pendingImprintGroups.clear();
        seg.remembered.imprintedProduced = true;
    }

    cursor = PromptCursor(answers);
    cursor.canPause = true;

    QString error;
    if (planOnly) {
        gaplog::QuietProbe probe;
        GameEventStorage scratchGes;
        error = runResolveSegment(seg, scratchGes, nullptr, nullptr, cursor);
        if (error.isEmpty() && seg.answersUsed != answers.size()) {
            error = QStringLiteral("that choice is no longer on the table");
        }
    } else {
        error = runResolveSegment(seg, ges, nullptr, nullptr, cursor);
    }
    stillPaused = seg.pausedOut;
    return error;
}

void finishSpellOffStack(Server_Game *game, const PendingResolve &pending, GameEventStorage &ges)
{
    Server_Player *caster = findLivePlayer(game, pending.casterId);
    Server_CardZone *stack = caster ? caster->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
    Server_Card *spell = stack ? stack->getCard(pending.cardId) : nullptr;
    if (!spell) {
        return;
    }
    // #2790: a link that was to move the spell did nothing (its condition failed when it ran), so it is moved here.
    pending.paused->record.spellPlaced = false;
    const rules::CardScriptLibrary *libraryPtr = game && game->getRoom() && game->getRoom()->getServer()
                                                     ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                     : nullptr;
    if (!libraryPtr) {
        return;
    }
    Server_Player *spellOwner = caster;
    if (!spell->isOfferedTrigger() && !spell->getDestroyOnZoneChange()) {
        if (const QString ownerReason = findOwner(game, spell, caster, spellOwner);
            !ownerReason.isEmpty() || !spellOwner) {
            pending.paused->record.noSpell = true;
            return;
        }
    }
    pending.paused->record.spellOwnerPlayerId = spellOwner != caster ? spellOwner->getPlayerId() : -1;
    const PauseResumeState *st = pending.paused && pending.paused->resume ? pending.paused->resume.get() : nullptr;
    const QList<Server_Player *> players = livePlayers(game);
    effectsupport::MoveVerdict spellVerdict;
    bool flashbackExile = false;
    bool omenToLibrary = false;
    bool adventureExile = false;
    bool buybackToHand = false;
    bool spellToExile = false;
    bool paradigmArm = false; // KW-PARADIGM: the resolved spell arms its caster's rest-of-game trigger
    rules::ZoneMoveSpec exileCounters = st ? st->exileCounters : rules::ZoneMoveSpec();
    const bool fizzled = st ? st->fizzled : false;
    QList<std::shared_ptr<PlannedEffect>> spellFollowUp;
    if (!spell->isOfferedTrigger()) {
        const effectsupport::MoveFollowUpPlanner planSpellFollowUp = [&](const effectsupport::MoveFollowUp &body) {
            return effecthandlers::planMoveBodyFollowUp(game, *libraryPtr, players, {}, body, caster, spellOwner,
                                                        spellFollowUp);
        };
        effectsupport::AutomatedMoveOptions moveOptions;
        moveOptions.cause = fizzled ? effectsupport::DiscardCause::Countered : effectsupport::DiscardCause::Unknown;
        moveOptions.planFollowUp = planSpellFollowUp;
        moveOptions.chooserId = caster ? caster->getPlayerId() : -1; // CR 616.1: the spell's controller chooses
        // This finish path cannot ask the player: the shared step refuses (never drops a blocker) instead.
        const effectsupport::AutomatedMoveResult spellMove =
            effectsupport::automatedMove(*libraryPtr, players, spell, caster, spellOwner, QStringLiteral("Stack"),
                                         QStringLiteral("Graveyard"), moveOptions);
        spellVerdict = spellMove.verdict;
        if (!spellMove.refusal.isEmpty() || spellVerdict.blocker) {
            pending.paused->record.noSpell = true; // the spell stays on the stack for the players to finish by hand
            return;
        }
        // CAST-OPTION: the spell's stored cast option (or a Play's ReplaceGraveyard$ Exile mark) decides whether it
        // exiles instead of going to the graveyard; the card's keywords are not read here.
        if ((spell->getCastOptionExilesOnLeave() || spell->getExileInsteadOfGrave()) &&
            !(spellVerdict.redirector && spellVerdict.zone == QLatin1String(ZoneNames::EXILE))) {
            spellVerdict.redirector = nullptr;
            spellVerdict.zone = ZoneNames::EXILE;
            spellFollowUp.clear();
            flashbackExile = true;
        }
        if (st && !fizzled && !flashbackExile && !spell->getDestroyOnZoneChange() && !spell->getFaceDown() &&
            st->choiceAlternateMode == QLatin1String("Adventure") && st->choiceFaceIndex == 1 &&
            !spellVerdict.redirector) {
            spellVerdict.zone = ZoneNames::EXILE;
            spellFollowUp.clear();
            adventureExile = true;
        }
        if (st && !fizzled && !flashbackExile && !spell->getDestroyOnZoneChange() && !spell->getFaceDown() &&
            st->choiceAlternateMode == QLatin1String("Omen") && st->choiceFaceIndex == 1 && !spellVerdict.redirector) {
            omenIntoLibrary(spellVerdict);
            spellFollowUp = {effecthandlers::makeShuffleEffect(spellOwner)};
            omenToLibrary = true;
        }
        if (!flashbackExile && !adventureExile && !omenToLibrary && !fizzled && spell->isBuybackPaid() &&
            !spell->getDestroyOnZoneChange() && !spellVerdict.redirector) {
            buybackToHand = true;
            spellVerdict.zone = ZoneNames::HAND;
        }
        if (st && st->spellSelfExile && !flashbackExile && !adventureExile && !omenToLibrary && !buybackToHand &&
            !fizzled && !spell->getDestroyOnZoneChange()) {
            const effectsupport::AutomatedMoveResult selfExileMove = effectsupport::automatedMove(
                *libraryPtr, players, spell, caster, spellOwner, QStringLiteral("Stack"), QStringLiteral("Exile"));
            if (!selfExileMove.verdict.blocker && !selfExileMove.verdict.redirector) {
                spellToExile = true;
                spellVerdict = selfExileMove.verdict;
                spellVerdict.zone = ZoneNames::EXILE;
            }
        }
        // KW-REBOUND on a resume: same exile as the first-pass branch; anything it cannot place goes to the graveyard.
        paradigmArm = st && !fizzled && !adventureExile && !omenToLibrary && !spell->getFaceDown() &&
                      st->face.keywords.contains(QStringLiteral("Paradigm"));
        if (st && !fizzled && !flashbackExile && !adventureExile && !omenToLibrary && !buybackToHand && !spellToExile &&
            !spell->getDestroyOnZoneChange() && !spell->getFaceDown() &&
            ((spell->getCastFromZone() == QLatin1String(ZoneNames::HAND) &&
              st->face.keywords.contains(QStringLiteral("Rebound"))) ||
             paradigmArm)) {
            const effectsupport::AutomatedMoveResult reboundMove = effectsupport::automatedMove(
                *libraryPtr, players, spell, caster, spellOwner, QStringLiteral("Stack"), QStringLiteral("Exile"));
            if (!reboundMove.verdict.blocker && !reboundMove.verdict.redirector) {
                spellToExile = true;
                spellVerdict = reboundMove.verdict;
                spellVerdict.zone = ZoneNames::EXILE;
                if (!paradigmArm) {
                    exileCounters.withCountersType = QStringLiteral("REBOUND");
                    exileCounters.withCountersAmount = 1;
                }
            }
        }
        if (spellVerdict.zone == QLatin1String(ZoneNames::DECK) && spellVerdict.shuffle && !omenToLibrary) {
            spellVerdict.redirector = nullptr;
            spellVerdict.zone = ZoneNames::GRAVE;
            spellFollowUp.clear();
        }
    }
    const QString resolvedDungeonScript =
        (spell->isOfferedTrigger() && spell->getOfferedTrigger() == rules::kImmediateTriggerOffer)
            ? spell->getTokenScript()
            : QString();
    moveSpellOffStack(game, *libraryPtr, spell, stack, caster, spellOwner, resolvedDungeonScript, flashbackExile,
                      adventureExile, buybackToHand, spellToExile, exileCounters, spellVerdict, pending.paused->record,
                      ges, spellFollowUp, paradigmArm, !fizzled);
}

} // namespace resolvepause
