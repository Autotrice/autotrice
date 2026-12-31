// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Scry, Surveil and Dig: the support side. The resolve side is game/effects/library_look_handler.cpp in the network
// library. Each looks at the top N cards of a library and lets the looking player order or pick among them through the
// prompt protocol. Only the plain shapes are automated: N is a number up to kMaxLook; Dig takes a number of cards
// (those matching `ChangeValid$` when given) to hand or graveyard and puts the rest on the bottom. A Dig that doesn't
// say `NoReveal$ True` shows the cards it takes (the notice names them); with it they stay private.
// `WithMayLook$ True` keeps the face-down exiled cards lookable by the activator, and `ForceRevealToController$` /
// `ForceRevealToChoser$ True` name the looked cards to the activator or the chooser in a private notice.
// `ForceReveal$ <player>` shows them to that player instead of the activator, and `DefinedExiler$ <player>` makes that
// player the one who exiled the cards.
// `RevealedDestination`, `Reveal$` variants, random order and the other destinations stay manual and report
// `param:Dig.<key>` or `dig:<why>`.

#include "../chain_reads.h"
#include "../check_context.h"
#include "../count_expr.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../target_spec.h"
#include "../valid_selector.h"
#include "../zone_move_spec.h"

namespace rules
{

bool dealDamageTargetControllerDecider(const ScriptAbility &ability)
{
    const QString decider = ability.param(QStringLiteral("OptionalDecider")).trimmed();
    return ability.api == QLatin1String("DealDamage") && !ability.has(QStringLiteral("Optional")) &&
           !ability.has(QStringLiteral("ValidTgts")) &&
           ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Targeted") &&
           (decider == QLatin1String("TargetedController") || decider == QLatin1String("ParentTargetedController"));
}

bool digExilesEveryLookedCard(const ScriptAbility &ability)
{
    QString filter = ability.param(QStringLiteral("ChangeValid")).trimmed();
    if (filter.isEmpty()) {
        filter = ability.param(QStringLiteral("ChangeType")).trimmed();
    }
    return ability.api == QLatin1String("Dig") &&
           ability.param(QStringLiteral("ChangeNum")).trimmed() == QLatin1String("All") &&
           (filter.isEmpty() || filter == QLatin1String("Card")) &&
           ability.param(QStringLiteral("DestinationZone")).trimmed() == QLatin1String("Exile") &&
           ability.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True");
}

bool scryAsksEachPlayer(const ScriptAbility &ability)
{
    if ((ability.api != QLatin1String("Scry") && ability.api != QLatin1String("Surveil")) ||
        ability.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True") ||
        ability.has(QStringLiteral("ValidTgts"))) {
        return false;
    }
    const QString who = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    // A Vote trigger's lists ("you and each opponent who voted for a choice you voted for may scry 2", Model of Unity):
    // each of those players answers their own "may".
    return who == QLatin1String("Player") || PlayerSpec::parse(who).isOpponentsOnly() ||
           who.startsWith(QLatin1String("TriggeredOpponentVoted"));
}

namespace
{

/// The most cards one look may cover (design approach, principle 8); a larger N stays manual.
constexpr int kMaxLook = 20;

/// Reports `expr:` for a value that is not a plain number, and `cap:` for one over the look cap.
void checkCount(const ScriptAbility &ability, const QString &key, QStringList &reasons, int minimum = 1)
{
    bool ok = false;
    const int value = ability.param(key).trimmed().toInt(&ok);
    if (!ok || value < minimum) {
        reasons.append(QStringLiteral("expr:%1.%2").arg(ability.api, key));
    } else if (value > kMaxLook) {
        reasons.append(QStringLiteral("cap:%1.%2").arg(ability.api, key));
    }
}

/// The resolver asks an Optional$ link's "may" of the caster alone, so "each opponent may scry 1" (Defined$ not You)
/// stays manual, whatever the amount. Reports `param:<Api>.Optional` once.
void checkOptionalForCaster(const ScriptAbility &ability, QStringList &reasons)
{
    if (ability.has(QStringLiteral("Optional")) && !scryAsksEachPlayer(ability) &&
        ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
        const QString reason = QStringLiteral("param:%1.Optional").arg(ability.api);
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
}

QStringList checkScry(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    // T6-VALIDTGTS: `ValidTgts$ Player` names the player who scries: the handler looks at that player's library and
    // asks them to order it. The arrow is the link's own (one player), and `Defined$` may not name another player.
    QSet<QString> allowed = {"ScryNum", "Defined"};
    if (ability.has(QStringLiteral("ValidTgts"))) {
        allowed.unite({QStringLiteral("ValidTgts"), QStringLiteral("TargetMin"), QStringLiteral("TargetMax"),
                       QStringLiteral("TgtPrompt")});
    }
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    reasons.append(playerOnlyTargetReasons(ability));
    if (ability.has(QStringLiteral("ValidTgts")) && ability.has(QStringLiteral("Defined")) &&
        ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("You")) {
        reasons.append(QStringLiteral("param:Scry.Defined"));
    }
    checkOptionalForCaster(ability, reasons);
    if (!ability.has(QStringLiteral("ScryNum"))) {
        // Without ScryNum$ it is scry 1, as in Forge.
        return reasons;
    }
    // ScryNum may be an amount the server works out when the Scry resolves (`X`, `Count$...`); it is checked against
    // the cap then.
    bool isInteger = false;
    ability.param(QStringLiteral("ScryNum")).trimmed().toInt(&isInteger);
    const CountExpr num =
        (!isInteger && svars) ? CountExpr::parseAmount(ability.param(QStringLiteral("ScryNum")), *svars) : CountExpr();
    if (isInteger || !num.isSupported() || num.usesTarget() || num.usesTriggerLifeAmount() ||
        num.usesTriggerDamageAmount() || num.usesTriggerAmount() || num.usesTriggeredCard()) {
        checkCount(ability, QStringLiteral("ScryNum"), reasons);
    }
    return reasons;
}

QStringList checkSurveil(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Amount", "Defined", "RememberMoved", "RememberKept"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    checkOptionalForCaster(ability, reasons);
    // SURVEIL-REMEMBER: the cards put into the graveyard (`RememberMoved`) or left on top (`RememberKept`).
    for (const char *key : {"RememberMoved", "RememberKept"}) {
        const QString value = ability.param(QLatin1String(key)).trimmed();
        if (ability.has(QLatin1String(key)) && value != QLatin1String("True") && value != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:Surveil.%1").arg(QLatin1String(key)));
        }
    }
    if (ability.param(QStringLiteral("RememberMoved")).trimmed() == QLatin1String("True") &&
        ability.param(QStringLiteral("RememberKept")).trimmed() == QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Surveil.RememberKept")); // one card goes one way
    }
    if (!ability.has(QStringLiteral("Amount"))) {
        // Without Amount$ it is surveil 1, as in Forge (the handler reads the missing amount as 1 too).
        return reasons;
    }
    // Like Scry, Amount may be computed when the Surveil resolves; it is checked against the cap then.
    bool isInteger = false;
    ability.param(QStringLiteral("Amount")).trimmed().toInt(&isInteger);
    const CountExpr num =
        (!isInteger && svars) ? CountExpr::parseAmount(ability.param(QStringLiteral("Amount")), *svars) : CountExpr();
    if (isInteger || !num.isSupported() || num.usesTarget() || num.usesTriggerLifeAmount() ||
        num.usesTriggerDamageAmount() || num.usesTriggerAmount() || num.usesTriggeredCard()) {
        checkCount(ability, QStringLiteral("Amount"), reasons);
    }
    return reasons;
}

QStringList checkDig(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"DigNum",
                                          "ChangeNum",
                                          "NoReveal",
                                          "ChangeValid",
                                          "ChangeType",
                                          "DestinationZone",
                                          "DestinationZone2",
                                          "LibraryPosition",
                                          "LibraryPosition2",
                                          "Reveal",
                                          "RememberChanged",
                                          "ForgetOtherRemembered",
                                          "RestRandomOrder",
                                          "SkipReorder",
                                          "Defined",
                                          "ValidTgts",
                                          "Tapped",
                                          "Attacking",
                                          "ExileFaceDown",
                                          "FaceDown",
                                          "FaceDownPower",
                                          "FaceDownToughness",
                                          "FaceDownSetType",
                                          "GainControl",
                                          "ExileWithCounters",
                                          "DestZone2Optional",
                                          "RandomChange",
                                          "FromBottom",
                                          "WithCounters",
                                          "WithCountersAmount",
                                          "StaticEffect",
                                          "WithMayLook",
                                          "StaticEffect",
                                          "ForceRevealToController",
                                          "ForceRevealToChoser",
                                          "ForceReveal",
                                          "DefinedExiler",
                                          "Imprint",
                                          "ImprintRevealed",
                                          "RememberRevealed",
                                          "RememberMovedToZone",
                                          "NoLooking",
                                          "RevealOptional",
                                          "Choser",
                                          "ForEachColorPair",
                                          "WithDifferentPowers"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // Choser$ names who makes the pick from the looked-at library (Forge's spelling):
    // - Targeted: the targeted player, who picks from their own library (needs a player target);
    // - You: the caster;
    // - Opponent / Player.Opponent: one opponent of the caster (the server asks which when several);
    // - the player Defined$ already names, who picks from their own library;
    // - the player an earlier ChoosePlayer link of the chain picked.
    const bool targetChooses = ability.has(QStringLiteral("ValidTgts")) &&
                               ability.param(QStringLiteral("Choser")).trimmed() == QLatin1String("Targeted");
    if (ability.has(QStringLiteral("Choser"))) {
        const QString choser = ability.param(QStringLiteral("Choser")).trimmed();
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        bool ok = choser == QLatin1String("You") || PlayerSpec::parse(choser).isOpponentsOnly();
        if (choser == QLatin1String("Targeted") || choser == QLatin1String("TargetedPlayer")) {
            const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
            ok = ability.has(QStringLiteral("ValidTgts")) && target.isSupported() &&
                 target.players != TargetSpec::None && !target.hasCards;
        } else if (!ok) {
            ok = (!defined.isEmpty() && choser == defined) ||
                 (PlayerSpec::parse(choser).kind == PlayerSpec::Kind::ChosenPlayer && playerChosen);
        }
        if (!ok) {
            reasons.append(QStringLiteral("param:Dig.Choser"));
        }
    }
    // DIG-PARAMS: a targeted Dig looks at one target player's library (`ValidTgts$ Player` or `Opponent`); the caster
    // still chooses, as in Forge without Choser$. Card targets stay manual.
    const bool targeted = ability.has(QStringLiteral("ValidTgts"));
    if (targeted) {
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        if (spec.players == TargetSpec::None || !spec.cardTerms.isEmpty() || !spec.isSupported()) {
            reasons.append(QStringLiteral("valid:%1").arg(ability.param(QStringLiteral("ValidTgts"))));
        }
    }
    // DigNum may be an amount the server works out when the Dig resolves (`X`, `Count$...`): it is checked against the
    // cap then.
    bool digNumIsInteger = false;
    ability.param(QStringLiteral("DigNum")).trimmed().toInt(&digNumIsInteger);
    const CountExpr digNum = (!digNumIsInteger && svars)
                                 ? CountExpr::parseAmount(ability.param(QStringLiteral("DigNum")), *svars)
                                 : CountExpr();
    if (digNumIsInteger || !digNum.isSupported() || (digNum.usesTarget() && !targeted) ||
        digNum.usesTriggerLifeAmount() || digNum.usesTriggerDamageAmount() || digNum.usesTriggerAmount() ||
        digNum.usesTriggeredCard()) {
        // A RepeatEach pass writes its computed count here as a plain number, 0 included.
        bool isCount = false;
        const int count = ability.param(QStringLiteral("DigNum")).trimmed().toInt(&isCount);
        if (!digExilesEveryLookedCard(ability) || !isCount || count < 0) {
            checkCount(ability, QStringLiteral("DigNum"), reasons);
        }
    }
    // `All` takes every card looked at and `Any` lets the player take any number of them (both bounded by DigNum); a
    // number, or an amount the server computes (X, Count$...), says how many.
    const QString changeNum = ability.param(QStringLiteral("ChangeNum")).trimmed();
    if (ability.has(QStringLiteral("ChangeNum")) && changeNum != QLatin1String("All") &&
        changeNum != QLatin1String("Any")) {
        bool ok = false;
        const int value = changeNum.toInt(&ok);
        if (ok) {
            if (value < 0) {
                reasons.append(QStringLiteral("expr:Dig.ChangeNum"));
            }
        } else {
            const CountExpr expr = svars ? CountExpr::parseAmount(changeNum, *svars) : CountExpr();
            if (!svars || !expr.isSupported() || expr.usesTarget()) {
                reasons.append(QStringLiteral("expr:Dig.ChangeNum"));
            }
        }
    }
    if (ability.has(QStringLiteral("ChangeValid"))) {
        // VALID-SELECTOR-EXT: the resolver reads `cmcLEX`-style tests through the selector's own SVar
        // (library_look_handler), so the whole scope is passed, not only X.
        for (const QString &part :
             ValidSelector::unsupportedWithSVars(ability.param(QStringLiteral("ChangeValid")), svars)) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    if (ability.has(QStringLiteral("ChangeType"))) {
        // ChangeType$ is the older spelling of the same pick filter (Chrome Courier). One filter only: a Dig that
        // names both and disagrees with itself stays manual.
        const QString changeType = ability.param(QStringLiteral("ChangeType")).trimmed();
        if (changeType.isEmpty() || (!ability.param(QStringLiteral("ChangeValid")).trimmed().isEmpty() &&
                                     ability.param(QStringLiteral("ChangeValid")).trimmed() != changeType)) {
            reasons.append(QStringLiteral("param:Dig.ChangeType"));
        } else {
            for (const QString &part : ValidSelector::unsupportedWithSVars(changeType, svars)) {
                reasons.append(QStringLiteral("valid:") + part);
            }
        }
    }
    // Without NoReveal$ the picked cards are shown to everyone: the notice names them (a Dig that says nothing about
    // revealing is public; one with NoReveal$ True stays private to the looker). Reveal$ True shows every card looked
    // at.
    const QString destination = ability.param(QStringLiteral("DestinationZone"), QStringLiteral("Hand")).trimmed();
    static const QSet<QString> pickedTo = {"Hand", "Graveyard", "Exile", "Battlefield", "Library"};
    if (!pickedTo.contains(destination)) {
        reasons.append(QStringLiteral("dig:destination"));
    }
    // DIG-FACEDOWN: `FaceDown$ True` puts the picked cards onto the battlefield face down (a 2/2, or the P/T of
    // `FaceDownPower$` + `FaceDownToughness$` given together as integers); `FaceDownSetType$` adds types and must name
    // Creature. `GainControl$ True` puts them under the caster's control. Both read only a Dig that puts onto the
    // battlefield; Attacking$ and counters on top of a face-down card stay manual.
    {
        const bool hasFaceDown = ability.has(QStringLiteral("FaceDown"));
        const bool hasPower = ability.has(QStringLiteral("FaceDownPower"));
        const bool hasToughness = ability.has(QStringLiteral("FaceDownToughness"));
        const bool hasSetType = ability.has(QStringLiteral("FaceDownSetType"));
        if (hasFaceDown || hasPower || hasToughness || hasSetType) {
            bool powerOk = false;
            bool toughnessOk = false;
            ability.param(QStringLiteral("FaceDownPower")).trimmed().toInt(&powerOk);
            ability.param(QStringLiteral("FaceDownToughness")).trimmed().toInt(&toughnessOk);
            if (!hasFaceDown || ability.param(QStringLiteral("FaceDown")).trimmed() != QLatin1String("True") ||
                destination != QLatin1String("Battlefield") || ability.has(QStringLiteral("Attacking")) ||
                ability.has(QStringLiteral("WithCounters")) || hasPower != hasToughness ||
                (hasPower && (!powerOk || !toughnessOk))) {
                reasons.append(QStringLiteral("param:Dig.FaceDown"));
            }
            if (hasPower && (!powerOk || !toughnessOk)) {
                reasons.append(QStringLiteral("param:Dig.FaceDownPower"));
            }
            if (hasSetType) {
                QStringList types = ability.param(QStringLiteral("FaceDownSetType")).split(QLatin1Char('&'));
                for (QString &type : types) {
                    type = type.trimmed();
                }
                if (!types.contains(QStringLiteral("Creature"))) {
                    reasons.append(QStringLiteral("param:Dig.FaceDownSetType"));
                }
            }
        }
        if (ability.has(QStringLiteral("GainControl")) &&
            (ability.param(QStringLiteral("GainControl")).trimmed() != QLatin1String("True") ||
             destination != QLatin1String("Battlefield"))) {
            reasons.append(QStringLiteral("param:Dig.GainControl"));
        }
    }
    static const QSet<QString> restTo = {"Library", "Graveyard", "Hand", "Exile"};
    if (!restTo.contains(ability.param(QStringLiteral("DestinationZone2"), QStringLiteral("Library")).trimmed())) {
        reasons.append(QStringLiteral("dig:destination2"));
    }
    for (const QString &key : {QStringLiteral("LibraryPosition"), QStringLiteral("LibraryPosition2")}) {
        // The top (0), the bottom (-1) or a fixed place N cards down (1..kMaxLook); anything else stays manual.
        bool positionOk = false;
        const int position = ability.param(key, QStringLiteral("-1")).trimmed().toInt(&positionOk);
        if (!positionOk || position < -1 || position > kMaxLook) {
            const QString reason = QStringLiteral("dig:library-position");
            if (!reasons.contains(reason)) {
                reasons.append(reason); // only the top and the bottom
            }
        }
    }
    for (const QString &key :
         {QStringLiteral("Reveal"), QStringLiteral("RememberChanged"), QStringLiteral("ForgetOtherRemembered"),
          QStringLiteral("RestRandomOrder"), QStringLiteral("SkipReorder")}) {
        const QString value = ability.param(key).trimmed();
        if (ability.has(key) && value != QLatin1String("True") &&
            !(key == QLatin1String("Reveal") && value == QLatin1String("False"))) {
            reasons.append(QStringLiteral("param:Dig.") + key);
        }
    }
    // RememberRevealed$ remembers the cards this Dig shows. The full reveal (Reveal$ True) shows every looked card;
    // with RevealOptional$ the shown cards are the digger's choice, but a DigNum$ of 1 has only one card, so it is
    // remembered exactly when they choose to reveal it.
    const bool revealOptional = ability.param(QStringLiteral("RevealOptional")).trimmed() == QLatin1String("True");
    if (ability.has(QStringLiteral("RememberRevealed")) &&
        (ability.param(QStringLiteral("RememberRevealed")).trimmed() != QLatin1String("True") ||
         (ability.param(QStringLiteral("Reveal")).trimmed() != QLatin1String("True") &&
          !(revealOptional && ability.param(QStringLiteral("DigNum")).trimmed() == QLatin1String("1"))))) {
        reasons.append(QStringLiteral("param:Dig.RememberRevealed"));
    }
    // RememberMovedToZone$ N remembers the cards put in the Nth destination (1: DestinationZone$, 2:
    // DestinationZone2$).
    if (ability.has(QStringLiteral("RememberMovedToZone"))) {
        const QString movedTo = ability.param(QStringLiteral("RememberMovedToZone")).trimmed();
        if (movedTo != QLatin1String("1") && movedTo != QLatin1String("2")) {
            reasons.append(QStringLiteral("param:Dig.RememberMovedToZone"));
        }
    }
    // DIG-PARAMS: Tapped$ puts the picked cards onto the battlefield tapped; ExileFaceDown$ exiles face down (picked or
    // rest, whichever goes to exile). WithMayLook$ is checked below.
    const QString destination2 = ability.param(QStringLiteral("DestinationZone2"), QStringLiteral("Library")).trimmed();
    auto flag = [&](const QString &key, bool valid) {
        if (ability.has(key) && (ability.param(key).trimmed() != QLatin1String("True") || !valid)) {
            reasons.append(QStringLiteral("param:Dig.") + key);
        }
    };
    // CHOSEN-STATE: `Imprint$ True` keeps the picked cards on the source permanent, or in the resolve's memory when
    // the source is a spell (no permanent to keep them on).
    flag(QStringLiteral("Imprint"), true);
    // `ImprintRevealed$ True` keeps the revealed cards the same way; only read when every looked card is the one picked
    // (ChangeNum$ All to exile), so the picked cards ARE the revealed ones.
    flag(QStringLiteral("ImprintRevealed"),
         digExilesEveryLookedCard(ability) &&
             ability.param(QStringLiteral("Reveal")).trimmed() == QLatin1String("True"));
    flag(QStringLiteral("Tapped"), destination == QLatin1String("Battlefield"));
    // DIG-ATTACKING-DEFENDER: `Attacking$ DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer` (Hans
    // Eriksson) enters attacking the player the trigger's event defended; script_support judges the trigger scope.
    if (ability.param(QStringLiteral("Attacking")).trimmed() == attackingDefenderOrPlaneswalkerForm()) {
        if (destination != QLatin1String("Battlefield")) {
            reasons.append(QStringLiteral("param:Dig.Attacking"));
        }
    } else {
        flag(QStringLiteral("Attacking"), destination == QLatin1String("Battlefield"));
    }
    const bool toExile = destination == QLatin1String("Exile") || destination2 == QLatin1String("Exile");
    flag(QStringLiteral("ExileFaceDown"), toExile);
    // RandomChange$ True: the taken cards are drawn at random instead of picked (a Dig of one set of cards only).
    flag(QStringLiteral("RandomChange"),
         ability.api == QLatin1String("Dig") &&
             ability.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True") &&
             ability.param(QStringLiteral("ChangeNum")).trimmed() != QLatin1String("Any"));
    // SET-CONSTRAINT: `ForEachColorPair$` takes one two-colour card for each colour pair among the looked cards, so
    // no count, filter or "may" goes beside it. `WithDifferentPowers$` is read beside "any number" only.
    const bool pickedBySet = ability.api == QLatin1String("Dig") && !ability.has(QStringLiteral("Optional")) &&
                             !ability.has(QStringLiteral("RandomChange"));
    flag(QStringLiteral("ForEachColorPair"),
         pickedBySet && !ability.has(QStringLiteral("ChangeNum")) && !ability.has(QStringLiteral("ChangeValid")) &&
             !ability.has(QStringLiteral("ChangeType")) && !ability.has(QStringLiteral("WithDifferentPowers")));
    flag(QStringLiteral("WithDifferentPowers"),
         pickedBySet && ability.param(QStringLiteral("ChangeNum")).trimmed() == QLatin1String("Any"));
    // DIG-PARAMS: FromBottom$ looks at the bottom cards of the library instead of the top.
    flag(QStringLiteral("FromBottom"), true);
    // DIG-PARAMS: DestZone2Optional$ asks before the rest cards go to DestinationZone2$ (declined, they stay in the
    // library at LibraryPosition2$).
    flag(QStringLiteral("DestZone2Optional"), true);
    // DIG-PARAMS: ExileWithCounters$ <type> marks the exiled cards with a counter of that type.
    if (ability.has(QStringLiteral("ExileWithCounters"))) {
        const QString counterType = ability.param(QStringLiteral("ExileWithCounters")).trimmed();
        if (!toExile || counterType.isEmpty() || counterType.contains(QLatin1Char(','))) {
            reasons.append(QStringLiteral("param:Dig.ExileWithCounters"));
        }
    }
    // WithMayLook$ True lets the digger (the activator, whoever's library it is) look at the cards exiled face down;
    // the server keeps that permission per card and player (Server_Card::addMayLookFaceDown), so a targeted Dig or
    // one of another player's cards works too. Only exiling face down has anything to look at.
    if (ability.has(QStringLiteral("WithMayLook"))) {
        flag(QStringLiteral("WithMayLook"),
             destination == QLatin1String("Exile") &&
                 ability.param(QStringLiteral("ExileFaceDown")).trimmed() == QLatin1String("True"));
    }
    // ForceRevealToController$ / ForceRevealToChoser$ name the looked-at cards to the activator or the chooser in a
    // private notice (Forge's revealTo), even when the pick is not public.
    for (const QString &key : {QStringLiteral("ForceRevealToController"), QStringLiteral("ForceRevealToChoser")}) {
        flag(key, true);
    }
    // ForceReveal$ / DefinedExiler$ name one player: the one shown the looked cards, and the one recorded as having
    // exiled them. Only words the server resolves to one player are read; an exiler needs something to exile.
    static const QSet<QString> onePlayer = {"You", "Targeted", "TargetedPlayer", "TriggeredSourceController",
                                            "TriggeredTarget"};
    for (const auto &[key, valid] :
         {std::pair{QStringLiteral("ForceReveal"), true}, std::pair{QStringLiteral("DefinedExiler"), toExile}}) {
        if (ability.has(key) && (!valid || !onePlayer.contains(ability.param(key).trimmed()))) {
            reasons.append(QStringLiteral("param:Dig.") + key);
        }
    }
    // T5A-REVEAL-VISIBILITY: NoLooking$ True says the digger already knows the cards and is not shown them again;
    // RevealOptional$ True makes the reveal a choice. The Dig prompt is private to the digger either way.
    flag(QStringLiteral("NoLooking"), true);
    flag(QStringLiteral("RevealOptional"), true);
    // T8-467: `StaticEffect$ <SVar>` is a permanent continuous change on the cards put onto the battlefield (Arbiter
    // of the Ideal's added Enchantment type). The server applies it through ChangeZone's planStaticEffectBuff.
    if (ability.has(QStringLiteral("StaticEffect"))) {
        QStringList staticReasons;
        static const QMap<QString, QString> noSvars;
        (void)ZoneMoveSpec::animateOfStaticEffect(ability.param(QStringLiteral("StaticEffect")).trimmed(),
                                                  svars ? *svars : noSvars, staticReasons);
        for (const QString &reason : staticReasons) {
            reasons.append(QString(reason).replace(QLatin1String("ChangeZone."), QLatin1String("Dig.")));
        }
        if (destination != QLatin1String("Battlefield")) {
            reasons.append(QStringLiteral("param:Dig.StaticEffect"));
        }
    }
    if (ability.has(QStringLiteral("WithCounters")) || ability.has(QStringLiteral("WithCountersAmount"))) {
        const QString counterType = ability.param(QStringLiteral("WithCounters")).trimmed();
        bool counterOk = true;
        const int counterAmount = ability.has(QStringLiteral("WithCountersAmount"))
                                      ? ability.param(QStringLiteral("WithCountersAmount")).trimmed().toInt(&counterOk)
                                      : 1;
        if (destination != QLatin1String("Battlefield") || counterType.isEmpty() ||
            counterType.contains(QLatin1Char(',')) || !counterOk || counterAmount < 1 ||
            counterType.compare(QLatin1String("decayed"), Qt::CaseInsensitive) == 0 ||
            counterType.compare(QLatin1String("exalted"), Qt::CaseInsensitive) == 0) {
            reasons.append(QStringLiteral("param:Dig.WithCounters"));
        }
    }
    // DIG-STATIC: `StaticEffect$ <SVar>` is a lasting change the picked cards get as they enter the battlefield
    // (the server's planStaticEffectBuff); on any other destination the cards have nothing to carry it.
    if (ability.has(QStringLiteral("StaticEffect"))) {
        QStringList staticReasons;
        if (svars) { // without the face's SVars the line can't be read yet; the SVar-aware check reads it
            (void)ZoneMoveSpec::animateOfStaticEffect(ability.param(QStringLiteral("StaticEffect")).trimmed(), *svars,
                                                      staticReasons);
        }
        if (destination != QLatin1String("Battlefield") || !staticReasons.isEmpty() ||
            ability.has(QStringLiteral("StaticEffectCheckSVar")) ||
            ability.has(QStringLiteral("StaticEffectSVarCompare"))) {
            reasons.append(QStringLiteral("param:Dig.StaticEffect"));
        }
    }
    // A targeted Dig puts the target's cards only into their own exile, graveyard or library (see the server plan).
    // A Choser$ naming a third player is the script's own intent, so only the caster's own pick is held to it.
    const bool chooserIsCaster = !ability.has(QStringLiteral("Choser")) ||
                                 ability.param(QStringLiteral("Choser")).trimmed() == QLatin1String("You");
    if (targeted && !targetChooses && chooserIsCaster &&
        (destination == QLatin1String("Hand") || destination == QLatin1String("Battlefield") ||
         destination2 == QLatin1String("Hand"))) {
        reasons.append(QStringLiteral("dig:targeted-destination"));
    }
    return reasons;
}

/// W22-13: DigMultiple looks at the top DigNum cards and lets the player take up to one card for EACH kind in the
/// comma-separated `ChangeValid$` ("a creature card and/or a land card"); the rest go to `DestinationZone2$`. It runs
/// through the Dig flow, so every other parameter is checked as a Dig's. `Optional$ True` ("may take none") is the
/// pick's minimum 0, as for Dig: the resolver asks no yes/no first (server_card_effects.cpp lists DigMultiple beside
/// Dig).
QStringList checkDigMultiple(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    ScriptAbility asDig = ability;
    asDig.api = QStringLiteral("Dig");
    asDig.params.clear();
    // T8-778: `ChangeLater$ True` leaves the picked cards where they are for a later link to move, so it needs them
    // remembered; `ImprintRest$ True` keeps the others, also unmoved, for the link that places them.
    const auto isTrue = [&](const char *key) {
        return ability.param(QLatin1String(key)).trimmed() == QLatin1String("True");
    };
    const bool later = isTrue("ChangeLater") && isTrue("RememberChanged") && !ability.has(QStringLiteral("ChosenZone"));
    for (const auto &pair : ability.params) {
        if (later && (pair.first == QLatin1String("ChangeLater") ||
                      (pair.first == QLatin1String("ImprintRest") && isTrue("ImprintRest")))) {
            continue;
        }
        // T8-293: `ChooseAmount$ 1` is how many of the picked cards go to ChosenZone$; the literal 1 is the one-card
        // form, read only with ChosenZone$ (the resolver ignores ChooseAmount$ and takes up to one per kind otherwise).
        const bool oneChosen = pair.first == QLatin1String("ChooseAmount") &&
                               pair.second.trimmed() == QLatin1String("1") && ability.has(QStringLiteral("ChosenZone"));
        if (pair.first != QLatin1String("ChangeValid") && pair.first != QLatin1String("SourceZone") &&
            pair.first != QLatin1String("ChosenZone") && !oneChosen) {
            asDig.params.append(pair);
        }
    }
    QStringList reasons = checkDig(asDig, playerChosen, svars);
    for (QString &reason : reasons) {
        for (const QString &prefix : {QStringLiteral("param:"), QStringLiteral("expr:"), QStringLiteral("cap:")}) {
            if (reason.startsWith(prefix + QStringLiteral("Dig."))) {
                reason.replace(prefix + QStringLiteral("Dig."), prefix + QStringLiteral("DigMultiple."));
            }
        }
    }
    auto refuse = [&](const QString &reason) {
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    };
    if (ability.has(QStringLiteral("SourceZone")) &&
        ability.param(QStringLiteral("SourceZone")).trimmed() != QLatin1String("Library")) {
        refuse(QStringLiteral("param:DigMultiple.SourceZone"));
    }
    // ChosenZone$ names where one of the chosen cards goes (the others go to DestinationZone$); the resolver reads it
    // beside the one-card ChooseAmount$ only, and not with a library destination (no position to place it at).
    if (ability.has(QStringLiteral("ChosenZone"))) {
        const QString zone = ability.param(QStringLiteral("ChosenZone")).trimmed();
        static const QSet<QString> chosenTo = {"Hand", "Graveyard", "Exile", "Battlefield"};
        if (!chosenTo.contains(zone) || !ability.has(QStringLiteral("ChooseAmount"))) {
            refuse(QStringLiteral("param:DigMultiple.ChosenZone"));
        }
    }
    if (ability.has(QStringLiteral("RandomChange"))) {
        refuse(QStringLiteral("param:DigMultiple.RandomChange"));
    }
    for (const QString &key : {QStringLiteral("ChangeNum"), QStringLiteral("LibraryPosition2")}) {
        if (ability.has(key)) {
            refuse(QStringLiteral("param:DigMultiple.") + key);
        }
    }
    if (ability.param(QStringLiteral("DestinationZone")).trimmed() == QLatin1String("Library")) {
        refuse(QStringLiteral("dig:destination"));
    }
    for (const QString &kind : ability.param(QStringLiteral("ChangeValid")).split(QLatin1Char(','))) {
        if (kind.trimmed().isEmpty()) {
            continue;
        }
        for (const QString &part : ValidSelector::unsupportedWithSVars(kind.trimmed(), svars)) {
            refuse(QStringLiteral("valid:") + part);
        }
    }
    return reasons;
}

} // namespace

namespace
{
/// What Dig reads from the trigger's event and the chain's target.
void digInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    // W22-13 DIG-PLAYER: Dig and DigUntil resolve Defined$ player forms through definedresolver::resolvePlayers /
    // definedChoosers when the trigger's event, the link's own player target or an earlier targeted link supplies
    // the named player(s).
    detail::settleLibraryPlayer(context, out);
    // DIG-ATTACKING-DEFENDER: `Attacking$ DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer` on a
    // Dig reads the defending player of the trigger's event, so it stands only in an attack trigger's chain.
    if (ability.param(QStringLiteral("Attacking")).trimmed() == attackingDefenderOrPlaneswalkerForm() &&
        !context.trigger().hasTriggeredDefendingPlayer) {
        out.raise(QStringLiteral("param:Dig.Attacking"));
    }
}
} // namespace

void registerLibraryLookChecks(EffectRegistry &registry)
{
    EffectCheck scry;
    scry.check = listCheck(checkScry);
    scry.definedNamesPlayers = true;
    registry.add(QStringLiteral("Scry"), scry);
    EffectCheck surveil;
    surveil.check = listCheck(checkSurveil);
    surveil.definedNamesPlayers = true;
    registry.add(QStringLiteral("Surveil"), surveil);
    EffectCheck dig;
    dig.check = inContext(listCheck(checkDig), digInContext);
    dig.definedNamesPlayers = true; // #2283: the player whose library is looked at
    dig.changesHand = true;         // the picked cards go to the hand, so a later Discard pick can't be asked up front
    registry.add(QStringLiteral("Dig"), dig);
    EffectCheck digMultiple;
    digMultiple.check = listCheck(checkDigMultiple);
    digMultiple.definedNamesPlayers = true;
    digMultiple.changesHand = true;
    registry.add(QStringLiteral("DigMultiple"), digMultiple);
}

QString attackingDefenderOrPlaneswalkerForm()
{
    return QStringLiteral("DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer");
}

} // namespace rules
