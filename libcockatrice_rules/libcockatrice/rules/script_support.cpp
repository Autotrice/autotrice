// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "script_support.h"

#include "alt_cast_spec.h"
#include "animate_spec.h"
#include "attach_spec.h"
#include "begin_phase_skip.h"
#include "branch_spec.h"
#include "cant_action_static.h"
#include "cant_regenerate.h"
#include "cast_number.h"
#include "choose_spec.h"
#include "class_spec.h"
#include "combat_restriction.h"
#include "copy_spec.h"
#include "cost.h"
#include "cost_modifier.h"
#include "cost_payment.h"
#include "count_expr.h"
#include "craft_spec.h"
#include "defined_spec.h"
#include "dice_spec.h"
#include "effect_registry.h"
#include "effects/alter_attribute.h"
#include "effects/effect_static.h"
#include "effects/fixed_tokens.h"
#include "effects/seek_make_card.h"
#include "etb_counter.h"
#include "hand_size_static.h"
#include "keyword_grant.h"
#include "link_condition.h"
#include "link_facts.h"
#include "mana_ability.h"
#include "memory_spec.h"
#include "optional_attack_cost.h"
#include "panharmonicon_static.h"
#include "paused_pick.h"
#include "play_permission_static.h"
#include "player_spec.h"
#include "protection_spec.h"
#include "pt_static.h"
#include "repeat_each.h"
#include "replacement_spec.h"
#include "roll_adjust_static.h"
#include "static_condition.h"
#include "statics/static_checks.h"
#include "target_spec.h"
#include "token_effect.h"
#include "trigger_mode.h"
#include "trigger_spec.h"
#include "unless_spec.h"
#include "untap_other_static.h"
#include "valid_selector.h"

#include <QHash>
#include <QReadLocker>
#include <QReadWriteLock>
#include <QRegularExpression>
#include <QSet>
#include <QWriteLocker>
#include <algorithm>

namespace rules
{

bool tokenCountsTargetedPlayers(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    if (ability.api != QLatin1String("Token") || !ability.has(QStringLiteral("ValidTgts")) ||
        ability.has(QStringLiteral("SubAbility")) ||
        ability.param(QStringLiteral("TokenOwner"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
        return false;
    }
    const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    if (!spec.isSupported() || spec.players == TargetSpec::None || spec.hasCards) {
        return false;
    }
    static const QRegularExpression counted(QStringLiteral("^Count\\$Valid [A-Za-z]+\\.TargetedPlayerCtrl$"));
    return counted.match(svars.value(ability.param(QStringLiteral("TokenAmount")).trimmed()).trimmed()).hasMatch();
}

/// CT-TARGET-FORMS: the chain-aware form of checkAbilityLink: @p loneParentTarget says the latest targeted link
/// before this one took one target (ParentTarget names it). The public checkAbilityLink passes true, since a caller
/// outside a chain walk knows no parent and a target of any count has always stood.
static QStringList checkAbilityLinkInChain(const ScriptAbility &withUnless,
                                           bool playerChosen,
                                           const QMap<QString, QString> *faceSvars,
                                           const TriggerScope &triggerScope,
                                           bool hasTarget,
                                           bool loneParentTarget,
                                           const QString &numberChooser = {},
                                           bool lateStore = false,
                                           bool earlierMemory = false);

namespace
{

/// Effect APIs the first slices implement, with the parameters each understands. Kept to the
/// build order in docs/forge-rules.md. New API families register an EffectCheck instead
/// (effect_registry.h), which checkAbilityLink() consults before this table.
const QHash<QString, QSet<QString>> &supportedApis()
{
    static const QHash<QString, QSet<QString>> apis = {
        {"Draw",
         {"NumCards", "Defined", "ValidTgts", "TargetMin", "TargetMax", "RememberDrawn", "Upto", "Reveal",
          // ManaRestriction$ ChosenColor: an activated draw paid only with mana of the source's chosen colour.
          "ManaRestriction"}},
        {"GainLife", {"LifeAmount", "Defined", "ValidTgts", "TargetMin", "TargetMax"}},
        // RememberTargets: the targeted players stay on the source (a leaves trigger reads them back);
        // ForgetOtherTargets drops what an earlier link remembered, beside RememberTargets$ (as Destroy reads it).
        {"LoseLife",
         {"LifeAmount", "Defined", "ValidTgts", "TargetMin", "TargetMax", "RememberTargets", "ForgetOtherTargets",
          // NumCards$ is a stray Draw-style key on a LoseLife link (Baba Lysaga): Forge reads only LifeAmount$ here.
          "NumCards"}},
        // NoRegen ("can't be regenerated") is honoured by the resolver: such a creature is destroyed through a shield.
        // RememberAllObjects: every object the sweep destroys is kept for the later links (Angrath's total power).
        {"DestroyAll",
         {"ValidCards", "ValidTgts", "NoRegen", "NoRegenValid", "RememberDestroyed", "RememberAllObjects", "Zone",
          "Hidden"}},
        // RememberLKI: the destroyed cards stay remembered like RememberDestroyed (a later link reads their last
        // known values). ForgetOtherTargets: drops what earlier links remembered, beside RememberTargets$.
        {"Destroy",
         {"ValidTgts", "Defined", "NoRegen", "TargetMin", "TargetMax", "RememberDestroyed", "RememberLKI",
          "ForgetOtherTargets", "MaxTotalTargetCMC"}},
        {"ChangeZone",
         {"ValidTgts", "Origin", "Destination", "LibraryPosition", "TargetMin", "TargetMax", "TargetValidTargeting",
          "AttachAfter", "Unimprint"}},
        // KW-CRAFT: the synthetic `AB$ Craft` of a `K:Craft` keyword. Craft$ carries the keyword's
        // cost/materials text, judged by CraftSpec (craft_spec.h).
        {"Craft", {"Craft"}},
        // Damage prevention is not modelled, so "can't be prevented" changes nothing.
        // DividedAsYouChoose: the caster divides the damage among the targets through a DIVIDE prompt.
        // EXCESS-DAMAGE: ExcessSVar$ stores the damage beyond lethal in an SVar later links read,
        // ExcessSVarCondition$ gates that store, ExcessDamage$ sends the excess to a player instead, and
        // RememberRedirectedExcess$ remembers it as a number.
        // XAnnounceTitle$ is the prompt title for the X the cost announces (like ImmediateTrigger's): display text,
        // read by the UI that asks for X, so the server ignores it.
        // CounterNum$ is a vestigial Forge AI hint here (DealDamage puts no counters): ignored.
        {"DealDamage",
         {"ValidTgts",
          "Defined",
          "NumDmg",
          "NoPrevention",
          "TargetMin",
          "TargetMax",
          "DividedAsYouChoose",
          "DividerOnResolution",
          "DivideEvenly",
          "RelativeTarget",
          "DamageSource",
          "DamageMap",
          "ReplaceDyingDefined",
          "RememberDamaged",
          "ExcessSVar",
          "ExcessSVarCondition",
          "ExcessDamage",
          "ExcessDamageCondition",
          "RememberRedirectedExcess",
          "XAnnounceTitle",
          "CounterNum",
          "ReplaceDyingCondition",
          "RememberAmount"}},
        {"DamageAll",
         {"ValidCards", "ValidPlayers", "ValidTgts", "NumDmg", "NoPrevention", "DamageSource", "DamageMap",
          "ReplaceDyingDefined", "RememberDamaged"}},
        // DAMAGE-MAP: DamageMap$ True batches the chain's damage until a DamageResolve link. The server deals each
        // link's damage in order inside one resolve, and state-based actions and triggers wait for the resolve to end,
        // so the batch is unobservable and DamageResolve is a no-op (like Cleanup).
        {"DamageResolve", {}},
        // Fixed-size mill of the library's top cards into the graveyard (Destination$ other than the
        // graveyard is refused as an unknown param).
        // RememberMilled: the cards stay remembered for the later links of the same resolve (FLOW-R1).
        // Imprint: the milled cards are kept on the source permanent (CHOSEN-STATE).
        // UnlessAI$ is an AI hint for the unless cost: the server asks the human payer, so any value is read.
        {"Mill",
         {"NumCards", "Defined", "ValidTgts", "TargetMin", "TargetMax", "RememberMilled", "Imprint", "UnlessAI",
          "Mode"}},
        // Designations the server already tracks for Commander games (monarch, the initiative).
        {"BecomeMonarch", {"Defined", "ValidTgts"}},
        {"TakeInitiative", {"Defined", "ValidTgts", "TargetMin", "TargetMax"}},
        // Counters a spell, activated ability or triggered ability on the stack (TargetType$ words Spell, Activated,
        // Triggered); remembered counters and so on are refused. RememberSplicedOntoCounteredSpell$ True: the
        // cards spliced onto the spell (Minamo's Meddling). UnlessCost$ (COUNTER-UNLESS) is read by UnlessSpec, not
        // here.
        {"Counter",
         {"ValidTgts", "TargetType", "Destination", "LibraryPosition", "TargetMin", "TargetMax", "TargetValidTargeting",
          "RememberCountered", "RememberCounteredSA", "RememberForCounter", "RememberCounteredCMC", "RememberTargets",
          "Defined", "RememberSplicedOntoCounteredSpell"}},
        // Named counters on cards (Server_Card::counterIdForType); the player counters (poison, energy) are not.
        // ValidCards$ is not a subject Forge's PutCounter reads (CountersPutEffect), so the ValidCards group below
        // only takes it when it repeats the link's default subject.
        // Choices$ with Chooser$: the named player picks the permanent the counters go on (Choices$ alone: the caster).
        {"PutCounter",
         {"CounterType", "CounterNum", "Defined", "ValidCards", "ValidTgts", "TargetMin", "TargetMax",
          "DividedAsYouChoose", "DividedUpTo", "Subtract", "Choices", "Chooser",
          // RemovePhase$ End of Turn: judged in checkParams (an end-step duty takes the counters off again).
          "RemovePhase",
          // TriggeredCounterMap$ True: the kind and number of counters a CounterAddedOnce event saw (counter_defined).
          "TriggeredCounterMap"}},
        {"RemoveCounter", {"CounterType", "CounterNum", "Defined", "ValidTgts", "TargetMin", "TargetMax"}},
        // The second set (CounterType2, ValidCards2, CounterNum2) puts another kind on another (or the same) set.
        {"PutCounterAll",
         {"CounterType", "CounterType2", "CounterNum", "CounterNum2", "ValidCards", "ValidCards2", "ValidTgts",
          "RememberAmount", "RememberPut", "ValidZone"}},
        // Until-end-of-turn buffs with fixed amounts and plain keywords; the server keeps them in EndOfTurnBuff.
        {"Pump",
         {"ValidTgts", "ValidCard", "Defined", "NumAtt", "NumDef", "KW", "TargetMin", "TargetMax", "Duration",
          "KWChoice", "AtEOT", "PumpZone", "ReplaceDyingDefined", "LeaveBattlefield", "RememberPumped",
          "ThisDefinedAndTgts",
          // CounterNum$ is a vestigial Forge AI hint here (Pump puts no counters; a PutCounter sub-link does): ignored.
          "CounterNum",
          // COMBAT-REQS: "can block any number of creatures this turn" (blockCapacity reads the buff).
          "CanBlockAny", "CanBlockAmount"}},
        {"PumpAll",
         {"ValidCards", "ValidTgts", "NumAtt", "NumDef", "KW", "Duration", "AtEOT", "PumpZone", "KWChoice",
          "RememberPumped"}},
        // Clears Forge's remembered/imprinted bookkeeping, which the server does not keep.
        {"Cleanup", {}},
        // The memory links a static chain runs: remember the trigger's own objects, a selector over a zone
        // (RememberAll$ with RememberZone$), the cards an earlier link made (ImprintCards$) or drop named objects
        // (ForgetObjects$). NoteCards$ Self | NoteCardsFor$ <name> notes the Defined$ players under a name, read back
        // as Player.NotedFor<name>, and ClearNotedCardsFor$ drops the names. NoteNumber$ stays manual.
        {"Bookkeeping",
         {"Defined", "RememberObjects", "RememberAll", "RememberZone", "ImprintCards", "ForgetObjects", "SubAbility",
          "NoteCards", "NoteCardsFor", "ClearNotedCardsFor",
          // Set by the resolver when a choice splices the branch: the chooser leaves the other branches' notes.
          "__DropNotedFor"}},
        // Nothing: Forge's explicit no-op link (a choice branch that does nothing); the server skips it.
        {"Nothing", {}},
        // Prompts (docs/forge-rules.md, step 4): the caster picks modes or a player.
        {"Charm",
         {"Choices", "CharmNum", "MinCharmNum", "ChoiceRestriction", "CanRepeatModes", "Pawprint", "Random",
          "RandomCompareSVar", "RandomCompare"}},
        // GENERIC-CHOICE: the chooser picks one Choices$ SVar; Defined$ names the chooser (You, Opponent, Player).
        // RANDOM-PICKS: AtRandom$ True makes that pick with the server's RNG.
        // T6u: TargetMin$ / TargetMax$ are the link's own arrow range (up to one target artifact), read by the shared
        // target prompt (server_card_effects targetRange) like on every other link with ValidTgts$.
        {"GenericChoice",
         {"Choices", "Defined", "ShowChoice", "ChoicePrompt", "SetChosenMode", "ValidTgts", "TempRemember",
          "FallbackAbility", "Secretly", "AtRandom", "TargetMin", "TargetMax", "Guess", "NumRandomChoices",
          "DamageMap"}},
        // RememberChosen$: the chosen player joins the resolve's remembered players (a later Choices$
        // Player.!IsRemembered or Player.IsRemembered reads it); the server writes it, see server_card_effects.
        // ChooseSubAbility$ / CantChooseSubAbility$: the branch spliced in right after the pick, or when nobody can be
        // picked (the server expands it, see server_card_effects), before the link's own SubAbility$.
        {"ChoosePlayer",
         {"Defined", "Choices", "ChoiceTitle", "Secretly", "Random", "RememberChosen", "ChooseSubAbility",
          "CantChooseSubAbility"}},
        // MINIGAMES: each player votes for one Choices$ SVar, starting with the caster; the most-voted one runs (ties
        // run VoteTiedAbility$, or each tied one). StoreVoteNum$ True lets each Choices$ branch read its own vote
        // count as `VoteNum`. Defined$ names who votes (Player, Opponent, You). Secretly$ True hides the votes so far.
        // VoteMessage$ is the prompt's text. EachVote$ True runs a choice once per vote for it, the voter remembered.
        // VoteSubAbility$ is spliced in after the vote's branches. A vote may name the spell it votes on
        // (`ValidTgts$ Instant,Sorcery | TgtZone$ Stack | TargetType$ Spell`): its arrow is read like any other
        // link's, in the zones the shared TgtZone$ reader routes for Vote.
        // CARD-VOTE: VoteCard$ is a ValidSelector pool instead of Choices$: each player votes for one card of it,
        // judged as the effect's controller sees it ("you" is the controller, CR 701.38), and the cards with the most
        // votes are remembered for VoteSubAbility$. Zone$ is where that pool is read: the battlefield (the default)
        // or a graveyard.
        // VOTE-PLAYER: VotePlayer$ (Player: any player, Other: any player but the voter) is a vote over players
        // instead of Choices$: the per-player vote counts are kept for a RepeatEach over players with AmountFromVotes$.
        {"Vote",
         {"Defined", "Choices", "VoteTiedAbility", "StoreVoteNum", "Secretly", "VoteMessage", "EachVote",
          "VoteSubAbility", "ValidTgts", "TargetType", "VoteCard", "Zone", "RememberVotedObjects", "VotePlayer"}},
        // ASSIGN-GROUP: the caster puts every player in one of the two Choices$ groups (friend / foe), then each
        // choice runs once per player of its group, that player remembered (DefinedPlayer$ Remembered).
        {"AssignGroup", {"Defined", "Choices"}},
        // MINIGAMES-2: Clash with one opponent (the winner's WinSubAbility$ or OtherwiseSubAbility$ runs); Defined$
        // names that opponent directly (e.g. `Defined$ TriggeredDefendingPlayer`) instead of the default ask; TwoPiles
        // separates the cards an earlier link remembered (`DefinedCards$ Remembered`) and runs ChosenPile$ /
        // UnchosenPile$ on each pile.
        // T5A-VALIDTGTS-CARRIED: a Clash may also take an arrow the win/lose branches read ("that creature"), so
        // ValidTgts$ is judged by the shared target reader and handed to the branches as `Targeted` (checkChain).
        // EFFECT-REMEMBERS-WHAT-IT-MOVED: RememberClasher$ True keeps the opposing clasher for the later links
        // (`Defined$ Remembered` / `NewController$ Remembered`, Captivating Glance).
        {"Clash",
         {"Defined", "WinSubAbility", "OtherwiseSubAbility", "ClashMoves", "ClashLog", "ClashResults", "ValidTgts",
          "TgtPrompt", "RememberClasher"}},
        {"TwoPiles",
         {"Defined", "DefinedCards", "FaceDown", "Separator", "Chooser", "ChosenPile", "UnchosenPile", "AILogic",
          "StackDescription", "PileStep", "Zone", "RememberChosen", "ValidCards", "DefinedPiles", "KeepRemembered",
          "ValidTgts", "TgtPrompt"}},
        // Prompts, slice S2: the affected player picks the cards to discard from their hand (Mode$ TgtChoose
        // only) or the permanents to sacrifice. Sacrifice needs an explicit SacValid$ (Forge's default is Self).
        // DISCARD-DEFINED: Mode$ Defined discards exactly the cards Defined / DefinedCards names, nobody picks.
        {"Discard",
         {"Mode", "NumCards", "Defined", "DefinedCards", "ValidTgts", "TargetMin", "TargetMax", "DiscardValid",
          "RememberDiscarded", "RememberDiscardingPlayers", "RevealNumber", "PayerIsYou"}},
        // PayerIsYou$ True (on Discard and Sacrifice): an unless-cost payment link, where "you" in the card filter is
        // the affected player paying it (CR 118.3), not the link's controller. RememberSacrificed (LKI-PAID): the
        // sacrificed cards stay remembered for the later links of the resolve. T6u: ValidCard$ is Forge's other name
        // for the sacrificed card set (read as SacValid$ when that is absent), ChangeNum$ is its generic amount (read
        // as Amount$ when that is absent), and Mode$ TgtChoose is the default pick the arm already asks (the affected
        // player chooses).
        // ShowSacrificedCards$ True is a display hint: the sacrificed permanents leave a public zone and land in a
        // public one, so the server already shows them to everyone (the resolve arm ignores it).
        {"Sacrifice",
         {"SacValid", "ValidCard", "Amount", "ChangeNum", "Mode", "Defined", "ValidTgts", "TargetMin", "TargetMax",
          "RememberSacrificed", "Exploit", "Random", "PayerIsYou", "ShowSacrificedCards", "Destroy", "SacEachValid",
          // StrictAmount$ True: exactly Amount$ permanents or none (the arm reads it with SacValid$).
          "StrictAmount",
          // KW-CUMULATIVE-UPKEEP: marks the expanded upkeep link, so the server raises PayCumulativeUpkeep for it and
          // not for every UnlessCost$ that happens to scale with counters.
          "CumulativeUpkeep"}},
        // BID-LIFE: the bidding is expanded while the chain is planned (effects/bid_life_expand.h); the winner is the
        // remembered player and the winning bid is `Count$ChosenNumber` for BidSubAbility$. Parameters are judged by
        // checkLifeManaSmallParam (StartBidding$, BidSubAbility$) and the OtherBidder$ reader; AILogic$ and
        // AIBidMax$ are AI hints. LIFE-MANA-SMALL (#2059): ChangeX and
        // DrainMana have handlers now: ChangeX is judged at the link and by checkLifeManaSmallParam (only the spell a
        // trigger is about), DrainMana by checkLifeManaSmallParam (the pool-emptying Defined$ forms; gaining or
        // remembering the drained mana stays manual). Balance is judged by its own family (effects/balance.cpp);
        // ExchangeLifeVariant, ExchangePower and ChooseEvenOdd are registered EffectCheck families now that their
        // handlers exist (effect_registry.cpp).
        {"BidLife",
         {"StartBidding", "BidSubAbility", "OtherBidder", "ValidTgts", "TargetType", "TargetMin", "TargetMax",
          "AILogic", "AIBidMax", "BidResult"}},
        {"ChangeX", {}},
        {"DrainMana", {"ValidTgts", "TargetMin", "TargetMax"}},
        // ACTIVATE-MANA-ABILITIES: the named player taps each land they control for mana (`Type$ Land | ManaAbility$
        // True`, Drain Power); judged by checkLifeManaSmallParam. Any other activation stays manual.
        {"ActivateAbility", {"ValidTgts", "TargetMin", "TargetMax"}},
        // Parameters are judged by TokenEffect::parse; the generic reader judges the shared target keys.
        {"Token", {"ValidTgts", "TargetMin", "TargetMax"}},
    };
    return apis;
}

/// Parameters any ability may carry: chaining and costs. Costs are not paid or checked yet.
const QSet<QString> &commonParams()
{
    static const QSet<QString> params = {"Cost", "SubAbility", "Optional", "OptionalDecider", "ConditionCheckSVar",
                                         // T8-514: the comparator of a ConditionCheckSVar$ guard (Forge pairs the
                                         // two; a ConditionCompare$ with no presence count is the gate's own).
                                         "ConditionCompare", "ConditionSVarCompare", "OrOtherConditionSVarCompare",
                                         "ActivationZone"};
    return params;
}

/// Parameters whose value must be a plain integer until expressions (X, Count$...) exist.
const QSet<QString> &numericParams()
{
    static const QSet<QString> params = {"NumCards",           "LifeAmount", "NumDmg",      "AddPower",
                                         "AddToughness",       "CharmNum",   "MinCharmNum", "CounterNum",
                                         "CounterNum2",        "NumAtt",     "NumDef",      "Amount",
                                         "DividedAsYouChoose", "Bolster",    "RevealNumber"};
    return params;
}

bool isInteger(const QString &value)
{
    bool ok = false;
    value.toInt(&ok);
    return ok;
}

bool sharedTargetKeySupported(const ScriptAbility &ability,
                              const QString &key,
                              const TriggerScope &triggerScope,
                              bool hasTarget,
                              bool loneParentTarget,
                              const QMap<QString, QString> *svars,
                              bool &shared);

/// RELATIVE-SOURCES: `DamageSource$ Valid <sel> | RelativeTarget$ True`: every matching permanent deals the damage to
/// its own `Defined$` (its controller, or what it is attached to).
bool isRelativeSourceDamage(const ScriptAbility &ability)
{
    const QString source = ability.param(QStringLiteral("DamageSource")).trimmed();
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    if (ability.api != QLatin1String("DealDamage") ||
        ability.param(QStringLiteral("RelativeTarget")).trimmed() != QLatin1String("True") ||
        !source.startsWith(QLatin1String("Valid ")) || !ValidSelector::parse(source.mid(6)).isSupported() ||
        !isInteger(ability.param(QStringLiteral("NumDmg")))) {
        return false;
    }
    // "Enchanted" needs a selector that only matches cards attached to a permanent: a player host is not read.
    if (defined != QLatin1String("CardController") &&
        !(defined == QLatin1String("Enchanted") && source.endsWith(QLatin1String(".AttachedTo Creature")))) {
        return false;
    }
    for (const char *other : {"ValidTgts", "DividedAsYouChoose", "DamageMap", "ReplaceDyingDefined", "RememberDamaged",
                              "RememberAmount", "ExcessSVar", "ExcessDamage"}) {
        if (ability.has(QLatin1String(other))) {
            return false;
        }
    }
    return true;
}

/// The effects that act on each of several targets, one arrow per target (TargetMin$ / TargetMax$ above 1).
bool takesSeveralTargets(const QString &api)
{
    return api == QLatin1String("DealDamage") || api == QLatin1String("Destroy") ||
           api == QLatin1String("ChangeZone") || api == QLatin1String("Fight") || api == QLatin1String("TargetOnly") ||
           api == QLatin1String("Pump") || api == QLatin1String("Tap") || api == QLatin1String("Untap") ||
           api == QLatin1String("PutCounter") || api == QLatin1String("MultiplyCounter") ||
           api == QLatin1String("RemoveCounter") || api == QLatin1String("MoveCounter") ||
           api == QLatin1String("Phases") || api == QLatin1String("Detain") || api == QLatin1String("ExchangeLife") ||
           api == QLatin1String("Goad") || api == QLatin1String("Protection") ||
           api == QLatin1String("ChangeZoneAll") || api == QLatin1String("Manifest") ||
           api == QLatin1String("Airbend") || api == QLatin1String("Counter") || // S1b: counters every arrowed spell
           api == QLatin1String("ChooseCard") || // Q3b2: `DefinedCards$ Targeted` over several targeted cards
           // TGT-COUNT-BOUNDS: their handlers plan one action per arrow (multipleTargets).
           api == QLatin1String("Effect") || api == QLatin1String("GainControl") ||
           // EXCHANGE-TEXT-BOX: exactly two arrows, one per creature (exchange_text_box_handler).
           api == QLatin1String("ExchangeTextBox") ||
           // t8-023: the same declaration on the handlers for these families (each_damage_handler,
           // animate_handler, copy_permanent_handler, tap_untap_handler, counter_pick_handler, zone_all_handler).
           api == QLatin1String("EachDamage") || api == QLatin1String("Animate") ||
           api == QLatin1String("AnimateAll") || api == QLatin1String("CopyPermanent") ||
           api == QLatin1String("TapOrUntap") || api == QLatin1String("AddOrRemoveCounter") ||
           // t8-023: play_handler plans one play per arrowed card (TargetMax$ OneEach over several graveyards).
           api == QLatin1String("Play") ||
           // t5b-api-combat-small: each arrow is one attacker that becomes blocked, or one of the two blockers.
           api == QLatin1String("BecomesBlocked") || api == QLatin1String("SwitchBlock") ||
           // t8-518: ChangeCombatants reselects each arrowed attacker's defender, one question per target.
           api == QLatin1String("ChangeCombatants") ||
           // t8-474: SetState turns each arrowed permanent over ("turn any number of target creatures face down"),
           // and PeekAndReveal reveals the top card of each arrowed player's library.
           api == QLatin1String("SetState") || api == QLatin1String("PeekAndReveal");
}

/// A4: the player effects that act on each of several target players, one arrow per player ("two target players each
/// draw a card"). Only a link whose `ValidTgts$` names players alone: one that may name a card stays one-target.
bool eachTargetPlayer(const ScriptAbility &ability)
{
    if (ability.api != QLatin1String("Draw") && ability.api != QLatin1String("GainLife") &&
        ability.api != QLatin1String("LoseLife") && ability.api != QLatin1String("Mill") &&
        ability.api != QLatin1String("Discard")) {
        return false;
    }
    if (!ability.has(QStringLiteral("ValidTgts"))) {
        return false;
    }
    const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    return spec.isSupported() && spec.players != TargetSpec::None && !spec.hasCards;
}

/// A4: a Charm's `Pawprint$` budget or a mode's weight: a plain positive integer, else 0.
int pawprintWeight(const ScriptAbility &ability)
{
    bool ok = false;
    const int weight = ability.param(QStringLiteral("Pawprint")).trimmed().toInt(&ok);
    return ok && weight > 0 ? weight : 0;
}

/// The effects whose `Defined$` names cards (DefinedSpec) rather than players.
bool takesDefinedCards(const QString &api)
{
    return api == QLatin1String("Pump") || api == QLatin1String("Destroy") || api == QLatin1String("ChangeZone") ||
           api == QLatin1String("Animate") || api == QLatin1String("Fight") || api == QLatin1String("GainControl") ||
           api == QLatin1String("SetState") || api == QLatin1String("Tap") || api == QLatin1String("Untap") ||
           api == QLatin1String("PutCounter") || api == QLatin1String("SacrificeAll") ||
           api == QLatin1String("MultiplyCounter") || api == QLatin1String("RemoveCounter") ||
           api == QLatin1String("AddOrRemoveCounter") || api == QLatin1String("MoveCounter") ||
           api == QLatin1String("Phases") || api == QLatin1String("Detain") || api == QLatin1String("Explore") ||
           api == QLatin1String("Airbend") || api == QLatin1String("Manifest") || api == QLatin1String("Effect") ||
           api == QLatin1String("ChangeText") || api == QLatin1String("TapOrUntap") ||
           api == QLatin1String("Bookkeeping");
}

/// `Defined$` forms that name exactly this link's own targets: `Targeted` / `ThisTargetedCard` / `TargetedCard` with
/// no filter and no `ParentTarget`, alone or as the only target-naming part of a Combined value
/// (`Self & Targeted`). A handler that reads a link's own arrows as its subject reads these the same, so they may
/// sit next to `ValidTgts$`; a filtered or parent form would name another set.
/// A Combined value counts only for an @p ability whose handler acts on its other parts too (Phases, and PutCounter of
/// one plain counter kind): another handler's target path would leave them out.
bool namesOwnTargetsExactly(const DefinedSpec &defined, const ScriptAbility &ability)
{
    if (defined.kind == DefinedSpec::Combined) {
        const QString counter = ability.param(QStringLiteral("CounterType")).trimmed();
        const bool plainCounters =
            ability.api == QLatin1String("PutCounter") && !counter.isEmpty() && counter != QLatin1String("Any") &&
            !counter.contains(QLatin1Char(',')) && !ability.has(QStringLiteral("CounterTypes")) &&
            !ability.has(QStringLiteral("RememberAmount")) && !ability.has(QStringLiteral("DividedAsYouChoose")) &&
            !ability.has(QStringLiteral("UpTo")) && !ability.has(QStringLiteral("MaxFromEffect")) &&
            !ability.has(QStringLiteral("RememberPut"));
        if (!plainCounters && ability.api != QLatin1String("Phases")) {
            return false;
        }
        bool namesTargets = false;
        for (const DefinedSpec &part : defined.parts) {
            if (part.kind == DefinedSpec::Targeted) {
                if (!namesOwnTargetsExactly(part, ability)) {
                    return false;
                }
                namesTargets = true;
            } else if (part.needsTarget()) {
                return false; // a ParentTarget part names the link before this one
            }
        }
        return namesTargets;
    }
    return defined.kind == DefinedSpec::Targeted && !defined.usesParentTarget() && defined.selector.source.isEmpty();
}

/// APIs whose handler acts on `Defined$` even when the link also names a player with `ValidTgts$`: the player is an
/// actor the effect reads (an X count, an unless-cost payer, a chooser), not a card subject.
bool handlerActsOnDefinedBesidePlayerTarget(const QString &api)
{
    return api == QLatin1String("ChangeZone") || api == QLatin1String("PutCounter");
}

/// `Valid <selector>` forms of Defined$ for the effects that act on any number of permanents.
bool definedAllowsValid(const QString &api)
{
    return api == QLatin1String("Pump") || api == QLatin1String("Destroy") || api == QLatin1String("Phases") ||
           api == QLatin1String("Detain") || api == QLatin1String("Explore") ||
           api == QLatin1String("MultiplyCounter") || api == QLatin1String("PutCounter") ||
           api == QLatin1String("Airbend") || api == QLatin1String("ChangeZone") || api == QLatin1String("LookAt") ||
           api == QLatin1String("CopyPermanent"); // effects/copy_permanent.cpp plans the copies
}

/// GRAVEYARD-KEYWORDS: a Pump that grants Escape or Unearth to a graveyard card. The resolve handler
/// (FlashbackGrantHandler in game/effects/effect_static_handler.cpp) keeps the keyword where
/// grantedGraveyardKeywordsOf reads it, so the card may be cast (Escape) or unearthed (Unearth) from the graveyard.
/// Only the exact form the handler runs is read: PumpZone$ Graveyard alone, a targeted link aimed at a graveyard card,
/// an until-end-of-turn duration (the default) and a supported Escape/Unearth/Harmonize/Jump-start cost.
bool graveyardKeywordPump(const ScriptAbility &ability)
{
    if ((ability.api != QLatin1String("Pump") && ability.api != QLatin1String("PumpAll")) ||
        ability.param(QStringLiteral("PumpZone")).trimmed() != QLatin1String("Graveyard")) {
        return false;
    }
    if (ability.has(QStringLiteral("ValidTgts")) &&
        ability.param(QStringLiteral("TgtZone")).trimmed() != QLatin1String("Graveyard")) {
        return false; // the keyword is granted to the targeted graveyard card
    }
    const QString duration = ability.param(QStringLiteral("Duration")).trimmed();
    if (!duration.isEmpty() && duration != QLatin1String("EOT") && duration != QLatin1String("EndOfTurn") &&
        duration != QLatin1String("UntilEndOfTurn")) {
        return false; // the handler records an until-end-of-turn grant
    }
    QString text = ability.param(QStringLiteral("KW")).trimmed();
    text.replace(QLatin1String("CardManaCost"), QLatin1String("1")); // the card's own cost, read at resolve
    if (text == QLatin1String("Harmonize")) {
        text = QStringLiteral("Harmonize:1"); // a bare Harmonize is priced with the card's own cost
    }
    if (const int colon = text.indexOf(QLatin1Char(':'));
        colon > 0 && !graveyardKeywordAbility(text.left(colon), text.mid(colon + 1).trimmed()).isEmpty()) {
        return true; // Embalm / Encore: offered as the ability they stand for (grantedGraveyardKeywordAbilities)
    }
    const AltCastSpec spec = AltCastSpec::parse(text);
    if (spec.kind == AltCastSpec::Flashback) {
        // Flashback stays the plain-mana form PlayPermissionStatic reads (bare or a plain mana cost, no X).
        if (text.trimmed() == QLatin1String("Flashback")) {
            return true;
        }
        return spec.isSupported() && spec.cost.parts.isEmpty() && spec.cost.mana.xCount() == 0;
    }
    return (spec.kind == AltCastSpec::Escape || spec.kind == AltCastSpec::Unearth ||
            spec.kind == AltCastSpec::Harmonize || spec.kind == AltCastSpec::JumpStart) &&
           spec.isSupported();
}

/// Players a non-targeted effect may name with Defined$.
const QSet<QString> &supportedDefinedPlayers()
{
    static const QSet<QString> defined = {"You", "Player", "Player.Opponent", "Opponent"};
    return defined;
}

/// Whether @p term appears as a positive property of @p text (`Card.IsRemembered`, but not `Card.!IsRemembered`).
bool namesPositiveTerm(const QString &text, const QString &term)
{
    const QRegularExpression re(QStringLiteral("(^|[.+,])") + QRegularExpression::escape(term) +
                                QStringLiteral("(?![A-Za-z0-9_])"));
    return re.match(text).hasMatch();
}

bool definedPlayerSupported(const QString &who, const TriggerScope &scope)
{
    if (supportedDefinedPlayers().contains(who) || isRememberedPlayer(who)) {
        return true; // RepeatEachPlayer: the player a RepeatEach iteration is on (repeat_each.h)
    }
    // PLAYER-SUBJECTS S2: each Triggered* form is available only where the trigger mode fills its own record field.
    if (who == QLatin1String("ReplacedPlayer") || who == QLatin1String("ReplacedTarget")) {
        return scope.replacementBody; // C1-5: only inside a replacement body; ReplacedTarget is the damaged player
    }
    const PlayerSpec parsed = PlayerSpec::parse(who);
    if (parsed.hasPlayerCompare()) {
        // A count comparison is enforced by the target picker; the plain player resolver would drop it.
        return false;
    }
    switch (parsed.kind) {
        case PlayerSpec::Kind::Promised:
            return scope.hasGift;
        case PlayerSpec::Kind::TriggeredPlayer:
            return scope.hasTriggeredPlayer;
        case PlayerSpec::Kind::TriggeredActivator:
            return scope.hasTriggeredActivator;
        case PlayerSpec::Kind::TriggeredCardController:
            return scope.hasTriggeredCardController ||
                   (scope.hasTriggeredSpell && scope.hasTriggeredActivator); // a spell's controller cast it
        case PlayerSpec::Kind::TriggeredCardOwner:
            return scope.hasTriggeredCardOwner;
        case PlayerSpec::Kind::TriggeredCardOpponent:
        case PlayerSpec::Kind::NonTriggeredCardController:
            // The card's controller is recorded; a spell's controller is also its caster.
            return scope.hasTriggeredCardController || (scope.hasTriggeredSpell && scope.hasTriggeredActivator);
        case PlayerSpec::Kind::NonTriggeredCardOwner:
            return scope.hasTriggeredCardOwner;
        case PlayerSpec::Kind::TriggeredTargetController:
            // The trigger aimed at a player (damagedPlayer) or at a card (damagedCard, also the host of Attached).
            return scope.hasTriggeredTarget || scope.hasTriggeredTargetCard;
        case PlayerSpec::Kind::TriggeredCauseController:
            return scope.hasTriggeredCauseController;
        case PlayerSpec::Kind::TriggeredAttackerOwner:
            return scope.hasTriggeredAttacker;
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
            return scope.hasTriggeredDefendingPlayer;
        case PlayerSpec::Kind::TriggeredAttackerController:
            return scope.hasTriggeredAttackerController;
        case PlayerSpec::Kind::TriggeredBlockerController:
            return scope.hasTriggeredBlocker;
        case PlayerSpec::Kind::TriggeredTarget:
        case PlayerSpec::Kind::OppNonTriggeredTarget:
            return scope.hasTriggeredTarget;
        case PlayerSpec::Kind::TriggeredTargets:
            return scope.hasTriggeredTargets;
        case PlayerSpec::Kind::TriggeredOpponentVotedSame:
        case PlayerSpec::Kind::TriggeredOpponentVotedDiff:
            return scope.hasVoteLists;
        case PlayerSpec::Kind::TriggeredSourceController:
            return scope.hasTriggeredSourceController;
        case PlayerSpec::Kind::NotedFor:
            return true; // the game keeps the noted players; an unnoted name is the empty set
        // `A & B`: every part must be one the trigger supplies.
        case PlayerSpec::Kind::Combined: {
            const PlayerSpec combined = PlayerSpec::parse(who);
            for (const PlayerSpec &part : combined.parts) {
                if (!definedPlayerSupported(part.form, scope)) {
                    return false;
                }
            }
            return true;
        }
        // ENCHANTED-PLAYER: like DefinedSpec's Enchanted/Equipped (card form), these don't depend on the trigger
        // scope; the resolver names nobody when the source isn't actually attached (definedresolver::resolvePlayers).
        case PlayerSpec::Kind::EnchantedPlayer:
        case PlayerSpec::Kind::EnchantedController:
        case PlayerSpec::Kind::EnchantedOwner:
        case PlayerSpec::Kind::EquippedController:
        case PlayerSpec::Kind::EquippedOwner:
        // The grantor of a granted ability is on the token, so its controller is known like the source's.
        case PlayerSpec::Kind::OriginalHostController:
        // `NonTargeted` reads this link's own target, which the resolver has when the link runs.
        case PlayerSpec::Kind::NotTargetedPlayer:
        // The remembered set (PLAYER-SUBJECTS): players or the owner/controller of cards an earlier link
        // remembered. checkChain keeps them to chains with such a producer (or stored memory).
        case PlayerSpec::Kind::RememberedPlayers:
        case PlayerSpec::Kind::IsRemembered:
        case PlayerSpec::Kind::RememberedOwner:
        case PlayerSpec::Kind::RememberedController:
        // The imprinted cards: what an earlier link of this resolve imprinted, or what the permanent kept.
        // checkChain keeps them to chains with an imprint producer (or stored memory).
        case PlayerSpec::Kind::ImprintedController:
        case PlayerSpec::Kind::ImprintedOwner:
        // The chosen card of an earlier ChooseCard link: checkChain wants that producer (or stored memory).
        case PlayerSpec::Kind::ChosenCardController:
        // `Player.Other`, the one spelling of the opponents not already in supportedDefinedPlayers().
        case PlayerSpec::Kind::Opponents:
            return true;
        // The opponents of the player the inner form names: supported when that form is.
        case PlayerSpec::Kind::OpponentOf:
            return definedPlayerSupported(PlayerSpec::parse(who).innerForm, scope);
        // The resolver reads who lost life, or whom the source attacked, from the turn history.
        case PlayerSpec::Kind::LostLifeThisTurn:
        case PlayerSpec::Kind::CardsInHandAtTurnStart:
        case PlayerSpec::Kind::TappedLandForManaThisTurn:
        case PlayerSpec::Kind::AttackedBySourceThisTurn:
            return true;
        // `Player.lifeEQX` is "life equals X", which the resolver only reads as the highest life total (WinsGame's
        // X). `Player.withMostLife` always means the highest.
        case PlayerSpec::Kind::HighestLife:
            return who == QLatin1String("Player.withMostLife") || who == QLatin1String("withMostLife");
        // Context-only forms: the source, its owner and the turn/seat order are always known to the resolver.
        case PlayerSpec::Kind::SourceController:
        case PlayerSpec::Kind::CardOwner:
        case PlayerSpec::Kind::ActivePlayer:
        case PlayerSpec::Kind::NextPlayerToYourRight:
        // Only the caster's own choice is modelled (the resolver reads the caster).
        case PlayerSpec::Kind::ChoosingPlayer:
            return true;
        // The resolver scans the board for these; a player it can't judge refuses instead of guessing.
        case PlayerSpec::Kind::IsCorrupted:
        case PlayerSpec::Kind::AtMaxSpeed:
        case PlayerSpec::Kind::NotAtMaxSpeed:
        case PlayerSpec::Kind::ControlsCreature:
        case PlayerSpec::Kind::ControlsPermanent:
        // The most of a type, or of a hand size: the same board scan, counting instead of matching.
        case PlayerSpec::Kind::MostOfType:
            // `controlsCreature_EQX` is "the fewest" only where X is known to be that count (a token's owner).
            return !PlayerSpec::parse(who).fewest;
        case PlayerSpec::Kind::MostCardsInHand:
        // A counted hand (`HasCardsInHand_Card_EQ0`): the hand is scanned like the board.
        case PlayerSpec::Kind::HandCount:
            return true;
        // A life total is on the player itself.
        case PlayerSpec::Kind::LifeEquals:
            return true;
        default:
            return false;
    }
}

/// CHOICES-PLAYER: whether a `ChoosePlayer | Choices$ <player>` can be offered. The prompt is asked while the
/// chain expands, before any link runs, so it reads only the players the context already names: never a target or
/// a remembered set a later link would produce. The forms the shared player reader resolves from that context are
/// kept; the rest stay manual with the reason.
bool choosePlayerChoicesSupported(const QString &who, const TriggerScope &scope)
{
    const PlayerSpec spec = PlayerSpec::parse(who);
    if (spec.hasPlayerCompare()) {
        return false; // the target picker enforces the comparison; a Choices$ list would drop it
    }
    switch (spec.kind) {
        case PlayerSpec::Kind::You:
        case PlayerSpec::Kind::Each:
        case PlayerSpec::Kind::Opponents:
        case PlayerSpec::Kind::ChosenPlayer:
        case PlayerSpec::Kind::MoreLandsThanYou:
        case PlayerSpec::Kind::HighestLife:
        case PlayerSpec::Kind::ActivePlayer:
        case PlayerSpec::Kind::NextPlayerToYourRight:
        case PlayerSpec::Kind::SourceController:
        case PlayerSpec::Kind::CardOwner:
        case PlayerSpec::Kind::ChoosingPlayer:
        case PlayerSpec::Kind::IsCorrupted:
        case PlayerSpec::Kind::AtMaxSpeed:
        case PlayerSpec::Kind::NotAtMaxSpeed:
        case PlayerSpec::Kind::ControlsCreature:
        case PlayerSpec::Kind::ControlsPermanent:
        case PlayerSpec::Kind::MostOfType:
        case PlayerSpec::Kind::MostCardsInHand:
        case PlayerSpec::Kind::LifeEquals:
        case PlayerSpec::Kind::LostLifeThisTurn:
        case PlayerSpec::Kind::EnchantedPlayer:
        case PlayerSpec::Kind::IsRemembered:
            // `Player.Opponent+!EnchantedBy`: the source Aura's enchanted player is known when the prompt is asked.
            // `Player.Opponent+!IsRemembered`: the source permanent's stored memory names the remembered players.
            return true;
        case PlayerSpec::Kind::OpponentOf:
            // `Player.OpponentOf Remembered`: the opponents of the player a RepeatEach pass is on.
            if (scope.hasRememberedPlayer &&
                (spec.innerForm.trimmed() == QLatin1String("Remembered") || isRememberedPlayer(spec.innerForm))) {
                return true;
            }
            return choosePlayerChoicesSupported(spec.innerForm, scope);
        // The trigger's own players are known when the prompt is asked inside a trigger.
        case PlayerSpec::Kind::TriggeredPlayer:
        case PlayerSpec::Kind::TriggeredActivator:
        case PlayerSpec::Kind::TriggeredCardController:
        case PlayerSpec::Kind::TriggeredCardOwner:
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
        case PlayerSpec::Kind::TriggeredAttackerController:
        case PlayerSpec::Kind::TriggeredBlockerController:
        case PlayerSpec::Kind::TriggeredTarget:
        case PlayerSpec::Kind::TriggeredSourceController:
            return definedPlayerSupported(who, scope);
        default:
            return false;
    }
}

/// ACTOR-PARAMS: parameters that name who performs an action rather than what is acted on (the placer of a counter,
/// the tapper, the flipper, the sacrificer, the decider, the player a delayed trigger is defined for, the player who
/// rearranges a library).
const QSet<QString> &actorParams()
{
    static const QSet<QString> params = {
        "Placer", "Tapper", "Flipper", "Sacrificer", "Decider", "DelayedTriggerDefinedPlayer", "RearrangePlayer"};
    return params;
}

/// ACTOR-PARAMS: the actor params whose action is attributed to the named player. The server attributes a counter
/// placement to the one player `Placer$` names, and a sacrifice, a decision and a delayed trigger to the link's
/// controller, so only the controller word is read for those three.
static bool actorIsAttributed(const QString &key)
{
    return key == QLatin1String("Placer") || key == QLatin1String("Sacrificer") || key == QLatin1String("Decider") ||
           key == QLatin1String("DelayedTriggerDefinedPlayer");
}

bool chainTargetPlayerSupported(const ScriptAbility &ability, const QString &who, bool hasTarget);

/// ACTOR-PARAMS: whether a parameter naming the acting player is read. The server performs the action itself, as
/// the link's controller, so `You` (and Forge's `Controller` word) is the default. A tap or a coin flip carries no
/// actor to attribute, so one other player the context already names (a trigger's player, an earlier target, a
/// chosen player) is the same action; a counter's placer is attributed: the server notes the placement as that one
/// player's (PLACER), so it reads the same single-player words, while a sacrifice, a decision and a delayed trigger
/// take only the controller.
static bool actorParamSupported(const ScriptAbility &ability,
                                const QString &key,
                                const QString &value,
                                bool playerChosen,
                                const TriggerScope &triggerScope,
                                bool hasTarget)
{
    const QString who = value.trimmed();
    if (who.isEmpty() || who == QLatin1String("You") || who == QLatin1String("Controller")) {
        return true;
    }
    if (actorIsAttributed(key) && key != QLatin1String("Placer")) {
        return false;
    }
    const PlayerSpec spec = PlayerSpec::parse(who);
    if (key == QLatin1String("Placer") && (spec.kind == PlayerSpec::Kind::IsRemembered || isRememberedPlayer(who)) &&
        !spec.negated) {
        // PLACER-REMEMBERED: inside a RepeatEach over players, `Placer$ Player.IsRemembered` (or the pass's own
        // player) is the one player the pass frames; the server resolves it from the pass's remembered player and
        // refuses at resolve when that is not exactly one.
        return true;
    }
    // Several players (each player taps/flips their own) or a remembered set (the chain must have produced it) is
    // not the one actor the server acts as.
    if (spec.kind == PlayerSpec::Kind::Each || spec.kind == PlayerSpec::Kind::Opponents ||
        spec.kind == PlayerSpec::Kind::RememberedPlayers || isRememberedPlayer(who)) {
        return false;
    }
    // PLACER: the placement is attributed to one player, so a form that can name several players (or none), a set a
    // chain produced, or the caster plus another player stays manual here instead of being refused when the card is
    // played.
    if (key == QLatin1String("Placer")) {
        switch (spec.kind) {
            case PlayerSpec::Kind::TargetedAndYou:
            case PlayerSpec::Kind::ChosenAndYou:
            case PlayerSpec::Kind::NotTargetedPlayer:
            case PlayerSpec::Kind::NonTargetedController:
            case PlayerSpec::Kind::OpponentOf:
            case PlayerSpec::Kind::Combined:
            case PlayerSpec::Kind::TriggeredTargets:
            case PlayerSpec::Kind::TriggeredOpponentVotedSame:
            case PlayerSpec::Kind::TriggeredOpponentVotedDiff:
            case PlayerSpec::Kind::TriggeredCardOpponent:
            case PlayerSpec::Kind::NonTriggeredCardController:
            case PlayerSpec::Kind::NonTriggeredCardOwner:
            case PlayerSpec::Kind::OppNonTriggeredTarget:
            case PlayerSpec::Kind::IsRemembered:
            case PlayerSpec::Kind::RememberedOwner:
            case PlayerSpec::Kind::RememberedController:
            case PlayerSpec::Kind::ImprintedController:
            case PlayerSpec::Kind::ImprintedOwner:
            case PlayerSpec::Kind::ChosenCardController:
            case PlayerSpec::Kind::HighestLife:
            case PlayerSpec::Kind::LostLifeThisTurn:
            case PlayerSpec::Kind::TappedLandForManaThisTurn:
            case PlayerSpec::Kind::AttackedBySourceThisTurn:
            case PlayerSpec::Kind::LifeEquals:
            case PlayerSpec::Kind::MoreLandsThanYou:
            case PlayerSpec::Kind::MoreLifeThanYou:
            case PlayerSpec::Kind::IsCorrupted:
            case PlayerSpec::Kind::AtMaxSpeed:
            case PlayerSpec::Kind::NotAtMaxSpeed:
            case PlayerSpec::Kind::ControlsCreature:
            case PlayerSpec::Kind::ControlsPermanent:
            case PlayerSpec::Kind::MostOfType:
            case PlayerSpec::Kind::MostCardsInHand:
            case PlayerSpec::Kind::HandCount:
                return false;
            default:
                break;
        }
    }
    if (definedPlayerSupported(who, triggerScope)) {
        return true;
    }
    if (spec.kind == PlayerSpec::Kind::ChosenPlayer) {
        return playerChosen;
    }
    const bool targeted = spec.kind == PlayerSpec::Kind::TargetedPlayer ||
                          spec.kind == PlayerSpec::Kind::TargetedController ||
                          spec.kind == PlayerSpec::Kind::TargetedOwner;
    if (targeted && key == QLatin1String("Placer")) {
        // The server resolves the placer, so the link's own target has to be able to be one: a creature is no
        // `TargetedPlayer`. An earlier link's target is taken as it comes: a card there is refused when it resolves.
        return chainTargetPlayerSupported(ability, who, hasTarget);
    }
    return targeted && (hasTarget || ability.has(QStringLiteral("ValidTgts")));
}

/// CT-TARGET-FORMS: the player-valued `Defined$` forms definedresolver::resolvePlayers reads from a target - this
/// link's own or an earlier link's, which the resolve context keeps as the latest target: the player itself
/// (`Targeted`, `TargetedPlayer`, `ThisTargetedPlayer`), its controller, the owner of its card, `TargetedAndYou` (the
/// player and the caster) and `TargetedOrController`. A link's own ValidTgts$ supplies it too when it may name what
/// the word reads (a player for the player words, a card for the owner); an earlier target is taken as it comes,
/// since the resolver refuses a card where a player is named rather than acting on nobody.
bool chainTargetPlayerSupported(const ScriptAbility &ability, const QString &who, bool hasTarget)
{
    const PlayerSpec::Kind kind = PlayerSpec::parse(who).kind;
    if (kind != PlayerSpec::Kind::TargetedController && kind != PlayerSpec::Kind::TargetedOwner &&
        kind != PlayerSpec::Kind::TargetedPlayer && kind != PlayerSpec::Kind::TargetedAndYou &&
        kind != PlayerSpec::Kind::TargetedOrController) {
        return false;
    }
    const bool ownTarget = ability.has(QStringLiteral("ValidTgts"));
    if (hasTarget && !ownTarget) {
        return true;
    }
    if (!ownTarget) {
        return false;
    }
    const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    switch (kind) {
        case PlayerSpec::Kind::TargetedController:
        case PlayerSpec::Kind::TargetedOrController:
            return true; // whose zone the target is in: the player itself or a card's controller
        case PlayerSpec::Kind::TargetedPlayer:
        case PlayerSpec::Kind::TargetedAndYou:
            return target.players != TargetSpec::None;
        case PlayerSpec::Kind::TargetedOwner:
            return target.hasCards;
        default:
            return false;
    }
}

/// `ParentTarget`: the target of the latest targeted link before this one, read as a player. It is certain only
/// when that link took one target, and never beside this link's own ValidTgts$ (that target is then the latest).
/// `ParentTargetedController` names that parent target's controller explicitly, so it is read beside an own
/// ValidTgts$ too, as long as the parent took one target.
/// @p loneParentTarget defaults to true for callers outside a chain walk: they know no parent, and ParentTarget
/// has always stood for them when the chain carried a target at all.
bool parentTargetPlayerSupported(const QString &who, bool hasTarget, bool ownTarget, bool loneParentTarget)
{
    if (who == QLatin1String("ParentTargetedController")) {
        return hasTarget && loneParentTarget;
    }
    return who == QLatin1String("ParentTarget") && hasTarget && !ownTarget && loneParentTarget;
}

/// T5-TARGET-KEYS: the target keys the shared target reader judges for every API, so no effect's own parameter
/// list decides them: TargetingPlayer$ / TargetingPlayerControls$ (the picker), TargetsWithDefinedController$,
/// TargetsWithSameController$ / TargetsWithDifferentControllers$ / TargetsForEachPlayer$ (read from the targets'
/// controllers), TargetType$ (a stack pick of spells), TargetsAtRandom$ (the server picks) and TargetUnique$
/// ("another target"). @p shared is false when @p key is not one of them, or when the API's own family judges it
/// (ChangeZone checks its TargetsWithDefinedController in zone.cpp).
bool sharedTargetKeySupported(const ScriptAbility &ability,
                              const QString &key,
                              const TriggerScope &triggerScope,
                              bool hasTarget,
                              bool loneParentTarget,
                              const QMap<QString, QString> *svars,
                              bool &shared)
{
    shared = true;
    const bool trueFlag = ability.param(key).trimmed() == QLatin1String("True");
    if (key == QLatin1String("ValidAfterStack")) {
        // AFTER-STACK: a target restriction applied once the ability is on the stack. Only the
        // `Ability.IsTargeting <player selector>` form on a link that targets a player is read; the `Spell.<props>`
        // spelling belongs to a MayPlay Continuous static (play_permission_static), another mechanism.
        if (!ability.has(QStringLiteral("ValidTgts")) ||
            TargetSpec::parseWithSVars(ability.param(QStringLiteral("ValidTgts")), svars).players == TargetSpec::None) {
            return false;
        }
        return AfterStackTargets::parse(ability.param(key), svars).isSupported();
    }
    if (key == QLatin1String("TargetingPlayer")) {
        // S1a2: another player picks the target. The server asks that player through the pick prompt, whatever
        // the effect, so the chooser only has to be a player form the resolver reads.
        const QString who = ability.param(key).trimmed();
        return ability.has(QStringLiteral("ValidTgts")) && !who.isEmpty() &&
               (definedPlayerSupported(who, triggerScope) || chainTargetPlayerSupported(ability, who, hasTarget) ||
                parentTargetPlayerSupported(who, hasTarget, ability.has(QStringLiteral("ValidTgts")),
                                            loneParentTarget));
    }
    if (key == QLatin1String("TargetingPlayerControls")) {
        // The picker's "only what you control": only a True flag on a link that names its picker is read. The
        // picker's own form is attributed to TargetingPlayer, not here.
        return trueFlag && ability.has(QStringLiteral("TargetingPlayer"));
    }
    if (key == QLatin1String("TargetsWithDefinedController")) {
        if (ability.api == QLatin1String("ChangeZone") || !ability.has(QStringLiteral("ValidTgts"))) {
            shared = false;
            return false;
        }
        const QString who = ability.param(key).trimmed();
        return definedPlayerSupported(who, triggerScope) || chainTargetPlayerSupported(ability, who, hasTarget) ||
               parentTargetPlayerSupported(who, hasTarget, ability.has(QStringLiteral("ValidTgts")), loneParentTarget);
    }
    if (key == QLatin1String("TargetsWithControllerProperty")) {
        // T5-TARGET-KEYS: the target's controller must have a property the server can judge (Drown in the Loch:
        // the target's mana value is at most the cards in its controller's graveyard). The property is read once
        // by the shared reader; the server checks it on every arrow and offered target.
        if (!ability.has(QStringLiteral("ValidTgts"))) {
            shared = false;
            return false;
        }
        return parseControllerProperty(ability.param(key)) != ControllerProperty::None;
    }
    if (key == QLatin1String("TargetsWithoutSameCreatureType")) {
        // T5-TARGET-KEYS: no two arrows of a several-target link may name creatures that share a creature type
        // (Rivals' Duel). The server checks the drawn targets against each other (server_card_effects).
        if (!ability.has(QStringLiteral("ValidTgts")) || !takesSeveralTargets(ability.api)) {
            shared = false;
            return false;
        }
        return trueFlag;
    }
    if (key == QLatin1String("TargetsWithSameCreatureType")) {
        // T5-TARGET-KEYS: every arrow of a several-target link names a creature sharing a creature type with the
        // others (Secret Tunnel). The server checks the drawn targets against each other; ChangeZone reads its own
        // copy in zone_move_spec.
        if (ability.api == QLatin1String("ChangeZone") || !ability.has(QStringLiteral("ValidTgts")) ||
            !takesSeveralTargets(ability.api)) {
            shared = false;
            return false;
        }
        return trueFlag;
    }
    if (key == QLatin1String("TargetsWithEqualToughness")) {
        // T5-TARGET-KEYS: every arrow of a several-target link names a creature of one toughness (V.A.T.S.). The
        // server checks the drawn targets against each other.
        if (!ability.has(QStringLiteral("ValidTgts")) || !takesSeveralTargets(ability.api)) {
            shared = false;
            return false;
        }
        return trueFlag;
    }
    if (key == QLatin1String("TargetsForEachPlayer") || key == QLatin1String("TargetsWithSameController") ||
        key == QLatin1String("TargetsWithDifferentControllers")) {
        // These constrain the arrows this link draws, so a link with no ValidTgts$ has none to constrain.
        if (!ability.has(QStringLiteral("ValidTgts")) && !takesSeveralTargets(ability.api)) {
            shared = false;
            return false;
        }
        return trueFlag;
    }
    if (key == QLatin1String("TargetType")) {
        // T5-TARGET-KEYS: a stack pick. For every API but Counter / ChangeZone / ChangeTargets /
        // CopySpellAbility (which read TargetType in their own readers) the server offers spells only,
        // never an ability token, so a bare `Spell` is exactly that restriction. A dotted form
        // (`Spell.singleTarget`, `Spell.OppCtrl`, ...) names more than the server enforces.
        if (ability.api == QLatin1String("Counter") || ability.api == QLatin1String("ChangeZone") ||
            ability.api == QLatin1String("ChangeTargets") || ability.api == QLatin1String("CopySpellAbility") ||
            !ability.has(QStringLiteral("ValidTgts"))) {
            shared = false;
            return false;
        }
        bool onStack = false;
        for (const QString &zone :
             ability.param(QStringLiteral("TgtZone")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            onStack = onStack || zone.trimmed() == QLatin1String("Stack");
        }
        if (onStack && ability.api == QLatin1String("TargetOnly")) {
            // `SpellAbility.numTargets GE1` (Wyll's Reversal): any spell or ability on the stack that has a target.
            // The server picks such a link's target among stack objects whose controller has drawn an arrow from
            // them, so only this shape (every alternative `SpellAbility` with the target-count word) is read.
            StackTargetKinds::Options options;
            options.spellAbilityBase = true;
            options.minTargets = true;
            const StackTargetKinds kinds = StackTargetKinds::parse(ability.param(key).trimmed(), options);
            bool plain = kinds.isSupported() && !kinds.terms.isEmpty();
            for (const StackTargetKinds::Term &term : kinds.terms) {
                plain = plain && term.kind == StackTargetKinds::Kind::Any && term.ctrl == StackTargetKinds::Ctrl::Any &&
                        !term.hasSelector && !term.singleTarget && term.minTargets == 1 &&
                        term.targeting == StackTargetKinds::Targeting::None;
            }
            if (plain) {
                return true;
            }
        }
        return onStack && ability.param(key).trimmed() == QLatin1String("Spell");
    }
    if (key == QLatin1String("TargetsAtRandom")) {
        // The server picks the targets itself from the legal ones, so the link needs targets and a
        // fixed count it can read (a bound that is an amount stays manual). The stack-object links
        // (Counter, CopySpellAbility, ChangeTargets) read their targets in their own readers.
        return trueFlag && ability.has(QStringLiteral("ValidTgts")) && ability.api != QLatin1String("Counter") &&
               ability.api != QLatin1String("CopySpellAbility") && ability.api != QLatin1String("ChangeTargets") &&
               targetCountBounds(ability).amounts.isEmpty();
    }
    if (key == QLatin1String("Radiance")) {
        // T8-RADIANCE: the target and every other permanent of the valid type sharing a colour with it. The server
        // spreads the chosen targets once, before any effect runs, so every API reads the same set. A link with no
        // target of its own repeats its parent's spread (checkChain insists the parent carries Radiance too).
        if (!trueFlag) {
            return false;
        }
        if (ability.has(QStringLiteral("ValidTgts"))) {
            const TargetSpec spec = TargetSpec::parseWithSVars(ability.param(QStringLiteral("ValidTgts")), svars);
            return spec.isSupported() && spec.hasCards && spec.players == TargetSpec::None &&
                   !ability.has(QStringLiteral("TgtZone"));
        }
        return hasTarget && ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ParentTarget");
    }
    if (key == QLatin1String("TargetUnique")) {
        if (!ability.has(QStringLiteral("ValidTgts"))) {
            shared = false;
            return false;
        }
        return trueFlag;
    }
    if (key == QLatin1String("WithTotalCMC")) {
        // WITH-TOTAL-CMC: the summed mana value of the picked cards may not exceed this amount. The server reads
        // the same amount through amountOf at resolve and enforces it on the set the player picks: ChangeZone's
        // untargeted pick (graveyard, library or hand) and library search, Dig and Play. A random pick and a
        // targeted or Defined$ move have no set picker to constrain, so they stay manual.
        if (ability.param(QStringLiteral("AtRandom")).trimmed() == QLatin1String("True")) {
            return false;
        }
        if (ability.api == QLatin1String("ChangeZone")) {
            const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
            if (ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("Defined")) ||
                (origin != QLatin1String("Graveyard") && origin != QLatin1String("Library") &&
                 origin != QLatin1String("Hand"))) {
                return false;
            }
        } else if (ability.api != QLatin1String("Dig") && ability.api != QLatin1String("DigMultiple") &&
                   ability.api != QLatin1String("Play")) {
            return false;
        }
        const QString value = ability.param(key).trimmed();
        if (isInteger(value)) {
            return value.toInt() >= 0;
        }
        if (!svars) {
            return false;
        }
        const CountExpr amount = CountExpr::parseAmount(value, *svars);
        return amount.isSupported() && !amount.usesTarget() && !amount.usesTriggerLifeAmount() &&
               !amount.usesTriggerDamageAmount() && !amount.usesTriggerAmount() && !amount.usesTriggeredCard();
    }
    shared = false;
    return false;
}

/// Whether the trigger's event carries the object a `Triggered<Object>$` / `TriggerObjects<...>$` count reads.
static bool triggerScopeHasObject(const TriggerScope &scope, const QString &object)
{
    if (object == QLatin1String("TriggeredBlocker")) {
        return scope.hasTriggeredBlocker;
    }
    if (object == QLatin1String("TriggeredSource")) {
        return scope.hasTriggeredSource;
    }
    if (object == QLatin1String("TriggeredActivator")) {
        return scope.hasTriggeredActivator;
    }
    if (object == QLatin1String("TriggeredCardController")) {
        return scope.hasTriggeredCardController ||
               (scope.hasTriggeredSpell && scope.hasTriggeredActivator); // a spell's controller cast it
    }
    if (object == QLatin1String("TriggerObjectsCards")) {
        return scope.hasTriggeredCards;
    }
    if (object == QLatin1String("TriggeredObject")) {
        return scope.hasTriggeredCard || scope.hasTriggeredCardFacts; // the event card it reads
    }
    // The stack is always listed, so a count of the spells on it needs nothing from the event.
    return object == QLatin1String("TriggerObjectsCurrentCastSpells");
}

/// TRIG-CTX-b: every trigger value the expression reads is one the trigger's event fills.
static bool triggerValuesAvailable(const CountExpr &expr, const TriggerScope &scope)
{
    // A final chapter trigger names no card or spell, only the Saga its ability came from.
    const bool abilityCost = scope.hasTriggeredAbilityCard && expr.readsOnlyTriggeredAbilityCost();
    bool playerCounts = true;
    for (const QString &value : expr.usesTriggeredPlayerCounts()) {
        playerCounts = playerCounts &&
                       ((value == QLatin1String("TriggeredDefendingPlayer") && scope.hasTriggeredDefendingPlayer) ||
                        // The declaration's attacked players are what the offer context carries, and only the
                        // attack-declaration events (which count the opponents attacked) supply them.
                        (value == QLatin1String("TriggeredAttackedTargetAndYou") && scope.hasOpponentsAttackedCount) ||
                        (value == QLatin1String("TriggeredCardOwner") && scope.hasTriggeredCardOwner) ||
                        (value == QLatin1String("TriggeredSourceController") && scope.hasTriggeredSourceController) ||
                        (value == QLatin1String("DefinedNonTriggeredTarget") && scope.hasTriggeredTarget));
    }
    for (const QString &object : expr.usesTriggeredObjects()) {
        if (!triggerScopeHasObject(scope, object)) {
            return false;
        }
    }
    return playerCounts && (!expr.usesTriggerLifeAmount() || scope.hasLifeAmount) &&
           (!expr.usesTriggerDamageAmount() || scope.hasDamageAmount) &&
           (!expr.usesTriggerStormCount() || scope.hasStormCount) &&
           (!expr.usesPlainTriggerAmount() || scope.hasTriggerAmount) &&
           (!expr.usesTriggerRollResult() || scope.hasRollResult) && (!expr.usesTriggerScryNum() || scope.hasScryNum) &&
           (!expr.usesTriggerScryBottom() || scope.hasScryBottom) &&
           (!expr.usesTriggerRollHighest() || scope.hasRollHighest) &&
           (!expr.usesTriggerAttackerCount() || scope.hasAttackerCount) &&
           (!expr.usesTriggerOpponentsAttackedCount() || scope.hasOpponentsAttackedCount) &&
           (!expr.usesTriggerVotedDiffCount() || scope.hasVoteLists) &&
           (!expr.usesTriggerTargetPlayersCount() || scope.hasTriggeredTargets) &&
           (!expr.usesTriggeredCard() || abilityCost || scope.hasTriggeredCard || scope.hasTriggeredCardFacts) &&
           (!expr.usesTriggeredAttacker() || scope.hasTriggeredAttacker) &&
           (!expr.usesTriggeredSpell() || abilityCost || scope.hasTriggeredSpell) &&
           (!expr.usesTriggeredDefendingPlayer() || scope.hasTriggeredDefendingPlayer) &&
           (!expr.usesTriggeredPlayerNamed() || scope.hasTriggeredPlayer) &&
           (!expr.usesTriggeredSpellAbilityTargets() || scope.hasTriggeredSpellAbilityTargets) &&
           (!expr.usesTriggeredTargetPlayer() || scope.hasTriggeredTarget);
}

TriggerScope triggerScopeForEvent(TriggerSpec::Event event)
{
    TriggerScope scope;
    switch (event) {
        case TriggerSpec::Event::Entered:
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCard = true;
            scope.hasTriggeredCardController = true;
            scope.hasTriggeredCardOwner = true;
            break;
        case TriggerSpec::Event::Drawn:
            scope.hasTriggeredPlayer = true;
            scope.hasTriggeredCardController = true; // the player who drew (the event's controllerId)
            scope.hasTriggeredCardOwner = true;      // a card drawn comes from the drawer's own library
            break;
        case TriggerSpec::Event::SpellCast:
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredSpell = true;
            scope.hasTriggeredSourceSA = true;
            scope.hasTriggeredActivator = true;
            scope.hasTriggeredCardController = true;      // a spell's controller is the player who cast it
            scope.hasTriggeredCardOwner = true;           // the spell card's owner (the offer derives it)
            scope.hasTriggeredSpellAbilityTargets = true; // the spell's arrows are on the stack
            scope.hasStormCount = true;
            break;
        case TriggerSpec::Event::ChapterResolved:
        case TriggerSpec::Event::ChapterTriggered:
            scope.hasTriggeredAbilityCard = true;
            break;
        case TriggerSpec::Event::LifeGained:
        case TriggerSpec::Event::LifeLost:
            scope.hasTriggeredPlayer = true;
            scope.hasLifeAmount = true;
            break;
        case TriggerSpec::Event::PayLife:
            scope.hasTriggeredPlayer = true;
            scope.hasLifeAmount = true; // TriggerCount$LifeAmount
            break;
        case TriggerSpec::Event::Foretell:
        case TriggerSpec::Event::CollectEvidence:
            scope.hasTriggeredPlayer = true;
            break;
        case TriggerSpec::Event::RingTemptsPlayer:
            scope.hasTriggeredPlayer = true;
            break;
        case TriggerSpec::Event::Discarded:
        case TriggerSpec::Event::Cycled:
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredPlayer = true;
            scope.hasTriggeredCardOwner = true;
            scope.hasTriggeredCardController = true;  // the player who discarded/cycled (the event's controllerId)
            scope.hasTriggeredCauseController = true; // the spell or ability that made them discard (ValidCause$)
            break;
        case TriggerSpec::Event::Attacks:
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCard = true; // the subject is the attacker: TriggeredObject(LKICopy) reads it too
            scope.hasTriggeredDefendingPlayer = true;
            scope.hasTriggeredAttackerController = true;
            scope.hasTriggeredCardController = true;
            // TriggeredPlayersDefenders$Amount (Melee): the offer carries the whole declaration, as it does for
            // the AttackersDeclared events.
            scope.hasOpponentsAttackedCount = true;
            break;
        case TriggerSpec::Event::AttackerBlocked:
        case TriggerSpec::Event::AttackerBlockedByCreature:
        case TriggerSpec::Event::AttackerUnblocked:
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCard = true; // the subject is the attacker: TriggeredObject(LKICopy) reads it too
            scope.hasTriggeredDefendingPlayer = true;
            scope.hasTriggeredAttackerController = true;
            scope.hasTriggeredCardController = true;
            // Defined$ TriggeredBlockers: the blocked attacker's blockers are all in the offer's record.
            scope.hasTriggeredBlockers =
                event == TriggerSpec::Event::AttackerBlocked || event == TriggerSpec::Event::AttackerBlockedByCreature;
            // Defined$ TriggeredAttackers: the blocked attacker itself (a BlockersDeclared offer merges every
            // blocked attacker). An unblocked event's attacker is read only by the singular forms.
            scope.hasTriggeredAttackers = scope.hasTriggeredBlockers;
            break;
        case TriggerSpec::Event::AttackersDeclared:
            scope.hasAttackerCount = true;
            scope.hasOpponentsAttackedCount = true;
            // The event is about one attacker, so its controller is the player who attacked.
            scope.hasTriggeredAttackerController = true;
            // Defined$ TriggeredAttackers: the declaration's matched attackers, all in the offer's record.
            scope.hasTriggeredAttackers = true;
            // Defined$ TriggeredAttackedTarget (PlayerSpec's TriggeredDefendingPlayer): the players the
            // declaration attacked, which the offer records as the players the event was aimed at.
            scope.hasTriggeredDefendingPlayer = true;
            break;
        case TriggerSpec::Event::AttackersDeclaredOneTarget:
            scope.hasAttackerCount = true;
            scope.hasOpponentsAttackedCount = true;
            // One offer per attacked target: it names the target and the attacking player, but no single attacker.
            scope.hasTriggeredDefendingPlayer = true;
            scope.hasTriggeredAttackerController = true;
            scope.hasTriggeredAttackers = true;
            break;
        case TriggerSpec::Event::Blocks:
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredAttackerController = true;
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::TapsForMana:
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCard = true;      // DR2d: the permanent tapped for mana (the offer's record.card)
            scope.hasTriggeredActivator = true; // the player who tapped it
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::Taps:
        case TriggerSpec::Event::Untaps:
        case TriggerSpec::Event::TurnFaceUp:
        case TriggerSpec::Event::DoorUnlocked:
        case TriggerSpec::Event::Transformed:
        case TriggerSpec::Event::Mutates:
            scope.hasTriggeredCard =
                true; // the subject is the permanent itself (noteCardEvent), still checked as the same object
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::Scry:
        case TriggerSpec::Event::Surveil:
        case TriggerSpec::Event::Clashed:
        case TriggerSpec::Event::RolledDie:
        case TriggerSpec::Event::RolledDieOnce:
        case TriggerSpec::Event::FlippedCoin:
        case TriggerSpec::Event::ManaExpend:
        case TriggerSpec::Event::Phase: // the turn player whose phase began (controllerId of the phase event)
            scope.hasTriggeredPlayer = true;
            break;
        case TriggerSpec::Event::TokenCreated:
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCard = true;
            scope.hasTriggeredCardController = true;
            scope.hasTriggeredCardOwner = true;
            scope.hasTriggeredPlayer = true;
            break;
        case TriggerSpec::Event::TokenCreatedOnce:
            scope.hasTriggeredCardController = true;
            scope.hasTriggeredCardOwner = true;
            scope.hasTriggeredPlayer = true;
            break;
        case TriggerSpec::Event::LandPlayed:
            scope.hasTriggeredCardFacts = true;
            // The subject is the land played: TriggeredObject(LKICopy) and the counter APIs read it from the
            // offer's record.
            scope.hasTriggeredCard = true;
            scope.hasTriggeredCardController = true;
            scope.hasTriggeredCardOwner = true;
            break;
        case TriggerSpec::Event::CounterAddedOnce:
        case TriggerSpec::Event::CounterAdded:
        case TriggerSpec::Event::CounterRemovedOnce:
        case TriggerSpec::Event::CounterRemoved:
        case TriggerSpec::Event::BecomeMonstrous:
        case TriggerSpec::Event::RingTempts:
            scope.hasTriggeredCardFacts = true;
            // The subject is the permanent the event happened to (the land played, the card the counters went on):
            // TriggeredObject(LKICopy) and the counter APIs read it from the offer's record.
            scope.hasTriggeredCard = true;
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::BecomesTarget:
            scope.hasTriggeredCardController = true;
            scope.hasTriggeredSourceController = true; // who controls the targeting spell or ability
            scope.hasTriggeredTargetCard = true;       // the targeted permanent (a player target names no card)
            scope.hasTriggeredSourceSA = true;         // the targeting spell or ability
            break;
        case TriggerSpec::Event::DamagePrevented:
            scope.hasDamageAmount = true; // the amount prevented
            break;
        case TriggerSpec::Event::DamageDone:
            scope.hasDamageAmount = true;
            scope.hasTriggeredCardController = true;
            scope.hasTriggeredTarget = true;
            scope.hasTriggeredTargetCard = true;
            scope.hasTriggeredSourceController = true;
            // The damaged player, or the controller of the damaged planeswalker: the offer records it as the
            // event's defending player, so `TriggeredDefendingPlayer` reads it (Storm the Citadel).
            scope.hasTriggeredDefendingPlayer = true;
            // LKI-TRIGGERED: the offer's record keeps every source and every damaged thing of a merged batch.
            scope.hasTriggeredSources = true;
            scope.hasTriggeredTargets = true;
            break;
        case TriggerSpec::Event::Attached:
            // The attachment is the subject (Defined$ TriggeredCard); the host is the trigger's target (Defined$
            // TriggeredTarget names its controller, TriggeredTargetLKICopy the host card).
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCard = true;
            scope.hasTriggeredCardController = true;
            scope.hasTriggeredTarget = true;
            scope.hasTriggeredTargetCard = true;
            break;
        case TriggerSpec::Event::Unattached:
            // The attachment is the subject: it may have stayed on a battlefield (a re-attach) or left it (a moved
            // host or attachment). TriggeredObject(LKICopy) reads the offer's record card, which keeps the zone
            // count, so the resolver refuses a card that moved since instead of acting on a new object.
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCard = true;
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::Dies:
        case TriggerSpec::Event::Sacrificed:
        case TriggerSpec::Event::Exploited:
        case TriggerSpec::Event::Devoured: // the devoured creature's facts ride on the event (noted with them)
        case TriggerSpec::Event::ZoneChanged:
            scope.hasTriggeredCardFacts = true; // a hidden move carries none, and then the amount stays manual
            scope.hasTriggeredCardController = true;
            scope.hasTriggeredCardOwner = true;
            break;
        case TriggerSpec::Event::ChangesZoneAll:
            scope.hasTriggeredCards = true; // Defined$ TriggeredCards: the batch's own ValidCards$ matches
            break;
        case TriggerSpec::Event::Crewed:
        case TriggerSpec::Event::BecomesCrewed:
        case TriggerSpec::Event::Saddled:
        case TriggerSpec::Event::BecomesSaddled:
            // The Vehicle or Mount is the subject and so the triggered card; ValidCrew$ judges the crewing or
            // saddling creature.
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCard = true;
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::Exerted:
        case TriggerSpec::Event::BecomesPlotted:
        case TriggerSpec::Event::Adapt:
        case TriggerSpec::Event::BecomeRenowned:
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::PayCumulativeUpkeep:
            // The paid/declined upkeep is about the source permanent: its last-known facts carry the AGE counters
            // even after a declined upkeep sacrificed it, and its controller paid.
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::Explores:
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCard = true;
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::SpellCopy:
            scope.hasTriggeredSpell = true;
            scope.hasTriggeredSourceSA = true;
            scope.hasTriggeredActivator = true;
            scope.hasTriggeredCardFacts = true;
            break;
        case TriggerSpec::Event::AbilityTriggered:
            scope.hasTriggeredSpell = true; // Defined$ TriggeredSpellAbility: the trigger token on the stack
            scope.hasTriggeredSourceSA = true;
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::AbilityActivated:
            scope.hasTriggeredSourceSA = true;    // the activated ability on the stack
            scope.hasTriggeredTappedCards = true; // its tapXType cost's cards, read off the token
            // The activator is the event's controller, and only a permanent's controller may activate
            // its ability, so the source card's controller is that player too.
            scope.hasTriggeredActivator = true;
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::ExhaustActivated:
            scope.hasTriggeredActivator = true; // the player who activated the exhaust ability
            break;
        case TriggerSpec::Event::Proliferate:
        case TriggerSpec::Event::BecomeMonarch:
        case TriggerSpec::Event::LosesGame:
        case TriggerSpec::Event::FacesDilemma:
        case TriggerSpec::Event::TurnBegin:
        case TriggerSpec::Event::Shuffled:
        case TriggerSpec::Event::SearchedLibrary: // the player who searched (library_search_handler.cpp)
            scope.hasTriggeredPlayer = true;
            break;
        case TriggerSpec::Event::ChangesController:
            scope.hasTriggeredCardFacts = true;
            scope.hasTriggeredCardController = true;
            break;
        case TriggerSpec::Event::Vote:
            scope.hasVoteLists = true; // TriggeredOpponentVotedSame / Diff and the Diff count, read from the offer
            break;
        default:
            break;
    }
    scope.hasRollResult =
        event == TriggerSpec::Event::RolledDie ||
        event == TriggerSpec::Event::RolledDieOnce; // the event's number is the die, or the total of the roll
    scope.hasRollHighest = event == TriggerSpec::Event::RolledDieOnce;
    scope.hasScryNum = event == TriggerSpec::Event::Scry;
    scope.hasScryBottom = event == TriggerSpec::Event::Scry;
    scope.hasTriggerAmount =
        event == TriggerSpec::Event::CounterAddedOnce || event == TriggerSpec::Event::CounterRemovedOnce ||
        event == TriggerSpec::Event::BecomeMonstrous || event == TriggerSpec::Event::Adapt ||
        event == TriggerSpec::Event::ChangesZoneAll ||
        event == TriggerSpec::Event::DiscardedAll || // the discarded cards that matched, as a batch counts them
        event == TriggerSpec::Event::Discover;       // the value discovered for (discover_handler records it)
    // Defined$ TriggeredCards reads a batch: the discarded cards are one too (a DelayedTrigger can read them).
    scope.hasTriggeredCards = scope.hasTriggeredCards || event == TriggerSpec::Event::DiscardedAll;
    // LKI-TRIGGERED: a Fight event is noted once per fighting creature, with it as the subject, so the event card
    // is the fighter (`TriggeredFighterLKICopy` of a delayed trigger read it).
    scope.hasTriggeredCard =
        scope.hasTriggeredCard || event == TriggerSpec::Event::Fight || event == TriggerSpec::Event::FightOnce;
    // LKI-TRIGGERED: the card in its new zone. For an entering permanent that is the permanent itself; for a card
    // leaving the battlefield (or another zone) it is the object it became where it went, one zone change later.
    // A discarded or sacrificed card is in its owner's graveyard by the time the trigger is offered (DR2a).
    scope.hasTriggeredNewCard = scope.hasTriggeredCard || event == TriggerSpec::Event::Dies ||
                                event == TriggerSpec::Event::ZoneChanged || event == TriggerSpec::Event::Discarded ||
                                event == TriggerSpec::Event::Sacrificed;
    scope.triggeredCardDied = event == TriggerSpec::Event::Dies || event == TriggerSpec::Event::Sacrificed;
    // LKI-TRIGGERED: the attacking creature (for Blocks, the one the blocker blocks).
    scope.hasTriggeredAttacker = event == TriggerSpec::Event::Attacks || event == TriggerSpec::Event::AttackerBlocked ||
                                 event == TriggerSpec::Event::AttackerBlockedByCreature ||
                                 event == TriggerSpec::Event::AttackerUnblocked || event == TriggerSpec::Event::Blocks;
    // TRIGGERED-BLOCKER: AttackerBlockedByCreature names the one blocker; a Blocks event's subject is the blocker.
    scope.hasTriggeredBlocker =
        event == TriggerSpec::Event::AttackerBlockedByCreature || event == TriggerSpec::Event::Blocks;
    return scope;
}

TriggerScope triggerScopeForSpec(const TriggerSpec &spec)
{
    TriggerScope scope = triggerScopeForEvent(spec.event);
    if ((spec.event == TriggerSpec::Event::AttackersDeclared ||
         spec.event == TriggerSpec::Event::AttackersDeclaredOneTarget) &&
        spec.attacks.declaredBatch && spec.attacks.unsupported.isEmpty()) {
        scope.attackedLifeProps = spec.attacks.attacked.lifeProps();
    }
    // UNTAP-ALL-AMOUNT: an UntapAll offer is a batch of untapped permanents, the number TriggerCount$Amount reads.
    if (spec.event == TriggerSpec::Event::Untaps && spec.batchScope == TriggerSpec::BatchScope::Watcher) {
        scope.hasTriggerAmount = true;
    }
    // TRIGGERED-COUNTER-MAP: only a CounterAddedOnce event records the kind of counter put on, and only a counter on a
    // permanent: a player counter event (energy, poison) names the player, and the resolver refuses it.
    scope.hasCounterMap = spec.event == TriggerSpec::Event::CounterAddedOnce &&
                          spec.player == TriggerSpec::PlayerFilter::Any &&
                          playerCounterName(spec.counterType).isEmpty();
    scope.newCardInGraveyard = spec.event == TriggerSpec::Event::Dies || spec.event == TriggerSpec::Event::Discarded ||
                               spec.event == TriggerSpec::Event::Sacrificed ||
                               (spec.event == TriggerSpec::Event::ZoneChanged &&
                                spec.destinationZones == QStringList{QStringLiteral("grave")});
    // TriggeredTarget names a player only (the record is -1 for a permanent), so it is supported only when ValidTarget$
    // accepts nothing but players; DamageDealtOnce folds every thing one source hit into one offer.
    if (spec.event == TriggerSpec::Event::DamageDone) {
        const DamageParty &target = spec.damageDone.target;
        scope.hasTriggeredSource = !spec.damageDone.once; // DamageDoneOnce folds several sources into one offer
        scope.hasTriggeredSourceController = !spec.damageDone.once;
        if (target.any || target.cards || spec.damageDone.dealtOnce) {
            scope.hasTriggeredTarget = false;
        }
        // TRIGGERED-TARGET-2: the card-valued form names the permanent hit; a player hit refuses it at resolve.
        if (!(target.any || target.cards) || spec.damageDone.dealtOnce) {
            scope.hasTriggeredTargetCard = false;
        }
        // Combat damage is dealt in the attacking player's combat: the server records the turn player as the
        // attacker's controller for combat damage events, whichever side (attacker or blocker) was the source.
        if (spec.damageDone.combat == DamageDoneSpec::Combat::Only) {
            scope.hasTriggeredAttackerController = true;
        }
    }
    return scope;
}

bool isCounterApi(const QString &api)
{
    return api == QLatin1String("PutCounter") || api == QLatin1String("RemoveCounter") ||
           api == QLatin1String("PutCounterAll") || api == QLatin1String("MoveCounter");
}

/// REG-COND-SVAR: a link that carries the resolver's generic ConditionCheckSVar$ gate (with ConditionSVarCompare$ or
/// OrOtherConditionSVarCompare$). Every registered family runs the gate, so the family itself doesn't decide it.
static bool hasConditionGate(const ScriptAbility &ability)
{
    return ability.has(QStringLiteral("ConditionCheckSVar")) || ability.has(QStringLiteral("ConditionSVarCompare")) ||
           ability.has(QStringLiteral("OrOtherConditionSVarCompare"));
}

/// REG-COND-SVAR: a link of a registered family that carries the resolver's generic ConditionCheckSVar$ gate. A Mana
/// ability (`AB$ Mana`) is resolved by server_mana, so only a link (`DB$`/`SP$`) counts for it. Every other family,
/// including an activated ChangeZone, is resolved by the link resolver, which measures the gate before the link runs
/// (server_card_effects).
static bool hasRegisteredCondition(const ScriptAbility &ability)
{
    return EffectRegistry::instance().find(ability.api) != nullptr && hasConditionGate(ability) &&
           !(ability.api == QLatin1String("Mana") && ability.kind == QLatin1String("AB"));
}

/// The `Condition*` parameters of @p ability as one comparable text; empty when it has none.
static QString conditionTextOf(const ScriptAbility &ability)
{
    QStringList parts;
    for (const auto &pair : ability.params) {
        if (pair.first.startsWith(QLatin1String("Condition"))) {
            parts.append(pair.first + QLatin1Char('=') + pair.second.trimmed());
        }
    }
    parts.sort();
    return parts.join(QLatin1Char('|'));
}

/// F1-5: the plain built-in forms the resolver wraps in a guard (docs/forge-rules.md, "Guarded effects": a fixed or
/// existing subject, nothing asked now or when the step runs, no earlier answer read). Mirrors
/// guardedeffect::canGuardBuiltIn on the server; keep them in step.
static bool builtInGuardable(const ScriptAbility &ability,
                             const QMap<QString, QString> &svars,
                             bool targetStays = false,
                             bool rememberedGate = false,
                             bool imprintedGate = false,
                             bool memoryReadable = false)
{
    static const QSet<QString> apis = {"Draw",      "GainLife", "LoseLife",   "Mill",     "PutCounter", "RemoveCounter",
                                       "Token",     "Pump",     "PumpAll",    "Destroy",  "DestroyAll", "ChangeZone",
                                       "Sacrifice", "Counter",  "DealDamage", "DamageAll"};
    static const QSet<QString> asking = {"Optional",      "OptionalDecider", "UnlessCost",      "Choices", "Remember",
                                         "RememberDrawn", "RememberTokens",  "RememberChanged", "Upto"};
    if (!apis.contains(ability.api)) {
        return false;
    }
    for (const auto &pair : ability.params) {
        // A condition on the spell's target (Targeted, TargetedController, ParentTarget, ThisTargetedCard ...) reads a
        // card an earlier link may have moved. The guard would read it in its new zone (a destroyed tapped creature is
        // untapped in the graveyard) instead of as it was when it left (CR 608.2h), so it stays manual.
        // @p targetStays: every earlier link only pumps or adds counters, so the target is still where it was and the
        // step-time guard reads it after those applied.
        if (pair.first.startsWith(QLatin1String("ConditionDefined")) &&
            pair.second.contains(QLatin1String("Target"), Qt::CaseInsensitive) &&
            !(targetStays && pair.second.trimmed() == QLatin1String("Targeted"))) {
            return false;
        }
        const QString value = pair.second.trimmed() + QLatin1Char(' ') + svars.value(pair.second.trimmed());
        // H6: `ConditionDefined$ Remembered` after a move that remembered what it put onto the battlefield: the guard
        // reads those cards where the move left them (@p rememberedGate).
        if (rememberedGate && pair.first == QLatin1String("ConditionDefined") &&
            pair.second.trimmed() == QLatin1String("Remembered")) {
            continue;
        }
        // A SubAbility$ is the next link, judged on its own by guardedWhenReached: its text is no amount this link
        // reads, so a Remembered card inside it does not make this one unguardable.
        if (pair.first == QLatin1String("SubAbility")) {
            continue;
        }
        // A Remembered amount or property is readable when the set it reads is planned (memoryReadable): the
        // resolver hands the guard those cards when the step is reached.
        if (asking.contains(pair.first) || (value.contains(QLatin1String("Remembered")) && !memoryReadable) ||
            (value.contains(QLatin1String("Imprinted")) && !imprintedGate) ||
            value.contains(QLatin1String("ChosenCard"))) {
            return false;
        }
    }
    if (ability.api == QLatin1String("ChangeZone")) {
        return ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Battlefield") &&
               !ability.has(QStringLiteral("Hidden"));
    }
    if (ability.api == QLatin1String("PutCounter") || ability.api == QLatin1String("RemoveCounter")) {
        const QString kind = ability.param(QStringLiteral("CounterType")).trimmed();
        return !kind.isEmpty() && kind != QLatin1String("Any");
    }
    if (ability.api == QLatin1String("Sacrifice")) {
        // P6a: "sacrifice this" asks nobody, so the guard can re-read its gate when the step is reached.
        return unpromptedPick(LinkGate::without(ability));
    }
    return true;
}

/// T8-384: what a registered family's Branch arm must still satisfy, like the built-in forms (the server's
/// guardedeffect::canGuardHandlerArm): nothing asked or remembered, no Imprinted or ChosenCard read, a Remembered read
/// only when the plan hands it over, a player choice (`Mode$ TgtChoose`) refused, and a move only from the battlefield
/// without a search.
static bool handlerArmPlain(const ScriptAbility &link, const QMap<QString, QString> &svars, bool memoryReadable)
{
    static const QSet<QString> asking = {"Choices", "Upto", "OptionalDecider", "Chooser", "ChangeNum"};
    for (const auto &pair : link.params) {
        if (pair.first == QLatin1String("SubAbility")) {
            continue;
        }
        const QString value = pair.second.trimmed() + QLatin1Char(' ') + svars.value(pair.second.trimmed());
        if (asking.contains(pair.first) ||
            ((pair.first.startsWith(QLatin1String("Remember")) || pair.first.startsWith(QLatin1String("Imprint")) ||
              pair.first.startsWith(QLatin1String("Forget"))) &&
             pair.second.trimmed() != QLatin1String("False")) ||
            (value.contains(QLatin1String("Remembered")) && !memoryReadable) ||
            value.contains(QLatin1String("Imprinted")) || value.contains(QLatin1String("ChosenCard")) ||
            (pair.first == QLatin1String("Mode") && discardModeIs(pair.second, "TgtChoose"))) {
            return false;
        }
    }
    if (memoryReadable && linkfacts::Writes::isRememberedFromLibrary(link)) {
        return true; // T8-816: the remembered found card, taken from the library
    }
    if (link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("ChangeZoneAll")) {
        // a ChangeZoneAll may also start in the library: it takes every matching card there, asking nobody, so a
        // Branch arm can send the remembered cards to hand or the library bottom
        if (link.api == QLatin1String("ChangeZoneAll") &&
            link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library")) {
            // Ordered library placement asks the owner to order the cards while planning: only a random or shuffled
            // one asks nobody.
            const bool libraryDest = link.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Library");
            const bool unordered = link.param(QStringLiteral("RandomOrder")).trimmed() == QLatin1String("True") ||
                                   link.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True");
            return (!libraryDest || unordered) && !link.has(QStringLiteral("Hidden")) &&
                   !link.has(QStringLiteral("Defined"));
        }
        return link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Battlefield") &&
               !link.has(QStringLiteral("Hidden")) &&
               link.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Library") &&
               (link.api == QLatin1String("ChangeZoneAll") || !link.has(QStringLiteral("ChangeType")));
    }
    return true;
}

/// P1c: the forms a Branch arm may hold beyond builtInGuardable. Mirrors guardedeffect::canGuardArmForm on the server.
static bool armGuardableForm(const ScriptAbility &link)
{
    if (link.has(QStringLiteral("ValidTgts")) || link.has(QStringLiteral("Optional")) ||
        link.has(QStringLiteral("UnlessCost"))) {
        return false;
    }
    const QString defined = link.param(QStringLiteral("Defined")).trimmed();
    const bool onSelf = defined.isEmpty() || defined == QLatin1String("Self");
    if (link.api == QLatin1String("SetState")) {
        return onSelf && link.param(QStringLiteral("Mode")).trimmed() == QLatin1String("Transform");
    }
    if (link.api == QLatin1String("Untap")) {
        for (const auto &pair : link.params) {
            if (!pair.first.startsWith(QLatin1String("Condition")) && pair.first != QLatin1String("Defined") &&
                pair.first != BranchPlan::sideKey() && !pair.first.endsWith(QLatin1String("Description"))) {
                return false;
            }
        }
        return onSelf;
    }
    if (link.api == QLatin1String("DealDamage")) {
        bool literal = false;
        link.param(QStringLiteral("NumDmg")).trimmed().toInt(&literal);
        return literal && (defined == QLatin1String("Opponent") || defined == QLatin1String("You"));
    }
    if (link.api == QLatin1String("RemoveCounter") &&
        link.param(QStringLiteral("CounterNum")).trimmed() == QLatin1String("All")) {
        const QString kind = link.param(QStringLiteral("CounterType")).trimmed();
        return onSelf && !kind.isEmpty() && kind != QLatin1String("Any") && kind != QLatin1String("All") &&
               !link.has(QStringLiteral("RememberRemoved"));
    }
    return false;
}

/// t8-1007: the links after a Branch along its SubAbility$ (the parser's side of the resolver's pausableChain walk).
static QList<ScriptAbility> branchLinksAfter(const CardFace &face, const ScriptAbility &branch)
{
    QList<ScriptAbility> out;
    QString next = branch.param(QStringLiteral("SubAbility")).trimmed();
    for (int hops = 0; hops < 16 && !next.isEmpty(); ++hops) {
        const ScriptAbility later = ScriptAbility::parse(face.svars.value(next));
        if (!later.isValid()) {
            break;
        }
        out.append(later);
        next = later.param(QStringLiteral("SubAbility")).trimmed();
    }
    return out;
}

/// F1-5: true when the resolver can measure the condition of a `DB$ Branch` when its first step is reached, although an
/// earlier link may have changed what it counts: the count is one the planner can re-read (no remembered, chosen or
/// targeted cards, which an earlier link may have moved), every link of both arms is a guardable built-in form, and
/// nothing after the Branch (along its SubAbility$) changes anything. Mirrors the server's guardedBranch.
static bool branchGuardable(const CardFace &face,
                            const ScriptAbility &branch,
                            const QMap<QString, QString> &svars,
                            bool memoryReadable = false)
{
    const QString name = branch.param(QStringLiteral("BranchConditionSVar")).trimmed();
    // T8-384: a Remembered read is handed the planned cards when the first step is reached (memoryReadable), so only
    // the other chain state keeps the Branch manual; SVars the condition names are followed too.
    if (svarReadsChainState(svars.value(name, name), svars, memoryReadable)) {
        return false;
    }
    const BranchPlan plan = BranchPlan::parse(branch, svars);
    if (!plan.reasons.isEmpty() || plan.links.isEmpty()) {
        return false;
    }
    for (const ScriptAbility &link : plan.links) {
        // A second gate on the arm can't be measured again when the step runs (no half-measured AND).
        if (BranchPlan::hasArmGate(link)) {
            return false;
        }
        // T8-384: a neutral link (Cleanup) plans nothing; a registered family's link is wrapped by the guard like the
        // built-in forms (the server's canGuardArm), unless it asks or takes a target of its own.
        const bool handlerArm = EffectRegistry::instance().find(link.api) && !link.has(QStringLiteral("ValidTgts")) &&
                                !link.has(QStringLiteral("Optional")) && !link.has(QStringLiteral("UnlessCost")) &&
                                link.api != QLatin1String("PutCounter") && link.api != QLatin1String("RemoveCounter") &&
                                link.api != QLatin1String("Token") && link.api != QLatin1String("Draw") &&
                                !branchArmAsks(link, &svars) && handlerArmPlain(link, svars, memoryReadable);
        // a move that picks cards asks while the arm is planned, ahead of the gate
        if (link.api == QLatin1String("ChangeZone") &&
            (link.has(QStringLiteral("Chooser")) || link.has(QStringLiteral("ChangeNum")))) {
            return false;
        }
        // ClearImprinted$ emits a step the gate can't skip.
        const bool cleanupArm = link.api == QLatin1String("Cleanup") &&
                                link.param(QStringLiteral("ClearImprinted")).trimmed() != QLatin1String("True");
        if (!builtInGuardable(link, svars, false, false, false, memoryReadable) && !armGuardableForm(link) &&
            !handlerArm && !cleanupArm) {
            return false;
        }
    }
    QString next = branch.param(QStringLiteral("SubAbility")).trimmed();
    for (int hops = 0; hops < 16 && !next.isEmpty(); ++hops) {
        const ScriptAbility later = ScriptAbility::parse(face.svars.value(next));
        if (!later.isValid() ||
            (!linkfacts::Writes::isNeutral(later.api) && !linkfacts::Writes::isImprintedRest(later))) {
            return false;
        }
        next = later.param(QStringLiteral("SubAbility")).trimmed();
    }
    return next.isEmpty();
}

/// True when @p ability is gated on the size of the resolve's remembered set (`ConditionCheckSVar$ X` with
/// `X:Count$RememberedSize`, compared by `ConditionSVarCompare$`) and reads that memory in no other way. Mirrors
/// guardedeffect::rememberedSizeGate on the server.
static bool rememberedSizeGate(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    if (!ability.has(QStringLiteral("ConditionCheckSVar"))) {
        return false;
    }
    const QString body = svars.value(ability.param(QStringLiteral("ConditionCheckSVar")).trimmed()).trimmed();
    if (body != QLatin1String("Count$RememberedSize") && body != QLatin1String("Remembered$Amount")) {
        return false;
    }
    for (const auto &pair : ability.params) {
        if (pair.first == QLatin1String("ConditionCheckSVar") || pair.first == QLatin1String("ConditionSVarCompare") ||
            pair.first == QLatin1String("OrOtherConditionSVarCompare") || pair.first == QLatin1String("SubAbility") ||
            pair.first.endsWith(QLatin1String("Description"))) {
            continue;
        }
        const QString value = pair.second.trimmed() + QLatin1Char(' ') + svars.value(pair.second.trimmed());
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

/// F1-3: true when the resolver wraps @p ability in a guard that reads its condition when the step runs: a registered
/// family, whose later links (along SubAbility$) change nothing a condition can read or are guarded by the very same
/// condition. Mirrors guardedeffect::laterLinksAgree on the server. The caller still refuses what the guard can't
/// re-read (Remembered cards, a computed amount the handler works out when planning, Optional$).
static bool guardedWhenReached(const CardFace &face,
                               const ScriptAbility &ability,
                               bool targetStays = false,
                               bool rememberedGate = false,
                               bool imprintedGate = false,
                               bool memoryReadable = false,
                               bool rememberedBefore = false)
{
    // The server resolves the plain forms of these outside their registered handlers (which take only special forms),
    // so no guard exists for them.
    const auto plainFormOutsideHandler = [](const QString &api) {
        return api == QLatin1String("PutCounter") || api == QLatin1String("RemoveCounter") ||
               api == QLatin1String("Token") || api == QLatin1String("Draw");
    };
    // F1-5: the plain built-in forms of those APIs are guarded too (Step::guard in the resolver).
    const auto guardable = [&](const ScriptAbility &link, bool stays = false, bool imprinted = false) {
        return builtInGuardable(linkfacts::withoutAnsweredMay(link), face.svars, stays, rememberedGate, imprinted,
                                memoryReadable) ||
               (EffectRegistry::instance().find(link.api) && !plainFormOutsideHandler(link.api));
    };
    if (!guardable(ability, targetStays, imprintedGate)) {
        return false;
    }
    const QString condition = conditionTextOf(ability);
    ScriptAbility current = ability;
    bool rememberedElsewhere = rememberedBefore; // another link remembers cards too
    bool sizeGateSeen = false;
    const bool remembersStep = [&ability] {
        for (const auto &pair : ability.params) {
            if (pair.first.startsWith(QLatin1String("Remember")) && pair.first != QLatin1String("RememberObjects") &&
                pair.second.trimmed() == QLatin1String("True")) {
                return true;
            }
        }
        return false;
    }();
    // Damage dealt by this resolve is tallied only after its steps (mirrors guardedeffect::rememberedTailOf).
    // (A plain `Count$TotalDamageDoneByThisTurn` is read with the resolve's own damage added:
    // guardedeffect::ownDamageTally.)
    const QString damageBody = face.svars.value(ability.param(QStringLiteral("ConditionCheckSVar")).trimmed());
    const bool damageCount = damageBody.contains(QLatin1String("DamageDone")) && !linkfacts::ownDamageCount(damageBody);
    for (int depth = 0; depth < 16; ++depth) {
        const QString sub = current.param(QStringLiteral("SubAbility")).trimmed();
        if (sub.isEmpty()) {
            return true;
        }
        current = ScriptAbility::parse(face.svars.value(sub));
        if (!current.isValid()) {
            return false;
        }
        const bool tailRemembers = linkfacts::Writes::remembersCards(current);
        if (sizeGateSeen && tailRemembers) {
            return false; // a second writer: a skipped step would not leave the memory empty
        }
        if (linkfacts::Writes::tailNeutral(current) || linkfacts::Writes::independentTail(ability, current) ||
            (!damageCount && linkfacts::Writes::rememberedTail(ability, current, rememberedElsewhere))) {
            rememberedElsewhere = rememberedElsewhere || tailRemembers;
            continue;
        }
        rememberedElsewhere = rememberedElsewhere || tailRemembers;
        // REFLEX-BOUND (mirrors guardedeffect::rememberedReadersBound): a guarded step that remembers cards records
        // them only if it runs, so a later link may follow it only as a step bound to it: a reflexive trigger, or a
        // name or copy step that asks nobody (guardedeffect::boundRememberedStep).
        const bool boundCopy = current.param(QStringLiteral("CopyFromChosenName")).trimmed() == QLatin1String("True") &&
                               current.param(QStringLiteral("Mandatory")).trimmed() == QLatin1String("True");
        const QString nameList = current.param(QStringLiteral("ChooseFromList")).trimmed();
        const bool boundKind =
            current.api == QLatin1String("ImmediateTrigger") || (current.api == QLatin1String("Play") && boundCopy) ||
            (current.api == QLatin1String("NameCard") && !nameList.isEmpty() && !nameList.contains(QLatin1Char(',')));
        const bool sizeGate = remembersStep && !rememberedElsewhere &&
                              EffectRegistry::instance().find(current.api) != nullptr &&
                              !plainFormOutsideHandler(current.api) && rememberedSizeGate(current, face.svars);
        if (remembersStep && !ability.has(QStringLiteral("ConditionCheckSVar")) &&
            !(boundKind && current.param(QStringLiteral("ConditionDefined")).trimmed() == QLatin1String("Remembered") &&
              current.param(QStringLiteral("ConditionPresent")).trimmed() == QLatin1String("Card")) &&
            !sizeGate) {
            return false;
        }
        if (sizeGate) {
            sizeGateSeen = true;
        }
        // H8: a later link may carry a gate of its own when its amounts are literals (mirrors standsAlone).
        bool standsAlone = !conditionTextOf(current).isEmpty();
        for (const char *key : {"NumCards", "LifeAmount", "NumDmg", "CounterNum", "NumAtt", "NumDef", "ScryNum",
                                "Amount", "TokenAmount"}) {
            bool ok = false;
            if (current.has(QString::fromLatin1(key)) &&
                (current.param(QString::fromLatin1(key)).trimmed().toInt(&ok), !ok)) {
                standsAlone = false;
            }
        }
        if (condition.isEmpty() || !guardable(current) || (conditionTextOf(current) != condition && !standsAlone)) {
            return false;
        }
    }
    return false;
}

/// Amount parameters the server can compute from the board when the effect resolves (X SVars, `Count$...`,
/// `Targeted$CardPower`), not only read as an integer.
const QSet<QString> &computedAmountParams()
{
    static const QSet<QString> params = {"NumCards",    "LifeAmount", "NumDmg",       "CounterNum",
                                         "CounterNum2", "NumAtt",     "NumDef",       "CharmNum",
                                         "MinCharmNum", "Bolster",    "RevealNumber", "DividedAsYouChoose"};
    return params;
}

/// Amount parameters registered effect families read through the same amount reader as the built-in ones, so an
/// `expr:<api>.<key>` they raise without the face's SVars can be re-judged. A Cost or a gate name is not here: the
/// resolver does not read those as amounts.
const QSet<QString> &registeredAmountParams()
{
    static const QSet<QString> params = {"Amount",     "MaxRepeat", "Num",        "NumCopies",    "NumTurns",
                                         "PeekAmount", "ScryNum",   "SetPower",   "SetToughness", "LibraryPosition",
                                         "ChangeNum",  "NumPhases", "Multiplier", "ConniveNum"};
    return params;
}

/// BLOCKER-ATTRIBUTION: names what really blocks a value (`count:<head>`, `count-math:<op>`, `valid:<part>`) when the
/// reader knows it, so the audit groups by missing reader and not by API; else @p fallback. `svar-missing:` is no root
/// cause: a keyword amount (`Double`) reads as one.
static void appendRootCauses(QStringList &reasons, const QStringList &causes, const QString &fallback)
{
    bool named = false;
    for (const QString &cause : causes) {
        if (cause.startsWith(QLatin1String("svar-missing:"))) {
            continue;
        }
        named = true;
        if (!reasons.contains(cause)) {
            reasons.append(cause);
        }
    }
    if (!named) {
        reasons.append(fallback);
    }
}

/// True when @p key of @p ability is an amount the server reads through an expression at all.
static bool readsComputedAmount(const ScriptAbility &ability, const QString &key)
{
    // EXPR-AMOUNTS-3: a Sacrifice's Amount is read through the same amountOf as the other computed amounts.
    const bool sacrificeAmount = ability.api == QLatin1String("Sacrifice") && key == QLatin1String("Amount");
    // W11-UNTAP-PARAMS: "untap up to X lands" reads its Amount the same way.
    const bool untapAmount = ability.api == QLatin1String("Untap") && key == QLatin1String("Amount");
    // TOKEN-AMOUNT-EXPR: a fixed-token API's amount (`Investigate | Num$X`) is planned through the same Token
    // planner as `Token | TokenAmount$`, so it reads a computed amount the same way.
    const FixedTokenMaker *fixedMaker = fixedTokenMaker(ability.api);
    const bool fixedTokenAmount = fixedMaker && key == QLatin1String(fixedMaker->amountParam);
    // SCALAR-AMOUNT: Surveil, Manifest, ManifestDread and Incubate read `Amount$` through amountOf; their own checks
    // (effects/library_look.cpp, effects/manifest.cpp) still refuse what reads a target or a trigger.
    const bool scalarAmount = key == QLatin1String("Amount") &&
                              (ability.api == QLatin1String("Surveil") || ability.api == QLatin1String("Manifest") ||
                               ability.api == QLatin1String("ManifestDread") ||
                               ability.api == QLatin1String("Incubate") || ability.api == QLatin1String("ChooseCard"));
    // REG-AMOUNTS: registered families whose handler evaluates this parameter with effectsupport::amountOf, so
    // the expression the support check parses is the one the server works out at resolve.
    static const QSet<QString> registeredAmounts = {"AddPhase.NumPhases",
                                                    "AddTurn.NumTurns",
                                                    "Amass.Num",
                                                    "Connive.ConniveNum",
                                                    "ChangeZone.ChangeNum",
                                                    "CopyPermanent.NumCopies",
                                                    "CopySpellAbility.Amount",
                                                    "Dig.DigNum",
                                                    "DigMultiple.DigNum",
                                                    "Discover.Num",
                                                    "Endure.Num",
                                                    "MakeCard.Amount",
                                                    "Mana.Amount",
                                                    "PeekAndReveal.PeekAmount",
                                                    "Poison.Num",
                                                    "Repeat.MaxRepeat",
                                                    "Scry.ScryNum",
                                                    "SkipTurn.NumTurns"};
    const bool registeredAmount = registeredAmounts.contains(ability.api + QLatin1Char('.') + key);
    // TOKEN-AMOUNT-EXPR: the token planner reads `Token | TokenAmount$` through amountOf as well (planTokens), so its
    // expression is judged like the other computed amounts even though the token reader owns the parameter.
    const bool tokenAmount = ability.api == QLatin1String("Token") && key == QLatin1String("TokenAmount");
    // Animate's `Power$ X` / `Toughness$ X` are worked out when the effect resolves, from the board and the link's
    // target (game/effects/animate_handler.cpp); the chain check re-judges the expression with the chain's target.
    const bool animatePt = (ability.api == QLatin1String("Animate") || ability.api == QLatin1String("AnimateAll")) &&
                           (key == QLatin1String("Power") || key == QLatin1String("Toughness"));
    return computedAmountParams().contains(key) || sacrificeAmount || untapAmount || fixedTokenAmount || scalarAmount ||
           registeredAmount || tokenAmount || animatePt;
}

/// True when the non-integer amount @p value of @p key is one the server computes at resolve time. @p keyIsAmount
/// says the caller already knows @p key is an amount (it re-judges a registered family's `expr:` reason), so the
/// built-in key list is not consulted.
bool amountIsComputable(const ScriptAbility &ability,
                        const QString &key,
                        const QString &value,
                        const QMap<QString, QString> *svars,
                        const TriggerScope &triggerScope,
                        bool hasTarget,
                        bool keyIsAmount = false)
{
    if (!svars) {
        return false;
    }
    // t6b: a DamageDone replacement body binds `ReplaceCount$DamageAmount` to the damage it replaces when the body is
    // planned, so any amount that names it (directly or through SVars) is worked out there.
    if (triggerScope.replacementBody) {
        QString text = value.trimmed();
        for (int depth = 0; depth < 4 && !text.startsWith(QLatin1String("ReplaceCount$")) && svars->contains(text);
             ++depth) {
            text = svars->value(text).trimmed();
        }
        if (text.startsWith(QLatin1String("ReplaceCount$DamageAmount"))) {
            return true;
        }
    }
    if (!keyIsAmount && !readsComputedAmount(ability, key)) {
        return false;
    }
    // T8-991: a RepeatEach pass's damage that reads the pass player's own `CardsDrawn` (the plan keeps the stat as text
    // for the resolver, which adds the draws planned earlier in the pass).
    if (ability.api == QLatin1String("DealDamage") && key == QLatin1String("NumDmg") &&
        value.trimmed() == QLatin1String("TargetedPlayer$CardsDrawn")) {
        return true;
    }
    const CountExpr expr = CountExpr::parseAmount(value, *svars);
    if (!expr.isSupported()) {
        return false;
    }
    if (!triggerValuesAvailable(expr, triggerScope)) {
        return false;
    }
    // A count of the target needs an arrow to a card, either on this link or an earlier link in the chain.
    // PUTCOUNTER-NUM / TARGET-DAMAGE-SOURCE: a parent's target needs an earlier targeted link, not this link's own
    // arrows.
    if (expr.usesParentTarget() && !hasTarget) {
        return false;
    }
    return !expr.usesTarget() || hasTarget || ability.has(QStringLiteral("ValidTgts"));
}

/// BLOCKER-ATTRIBUTION: appends the reason for a non-integer amount the link can't work out. When the amount is one
/// the server reads through an expression, the reason is the count or selector the expression really reads
/// (`count:<head>`, `count-math:<op>`, `valid:<part>`), so the audit groups by missing reader; else it is @p fallback.
static void appendAmountReasons(QStringList &reasons,
                                const ScriptAbility &ability,
                                const QString &key,
                                const QString &value,
                                const QMap<QString, QString> *svars,
                                const QString &fallback)
{
    const QStringList causes =
        svars && readsComputedAmount(ability, key) ? CountExpr::parseAmount(value, *svars).unsupported : QStringList();
    appendRootCauses(reasons, causes, fallback);
}

/// A `TargetMax$` or `TargetMin$` that is not an integer: an amount expression the server evaluates at resolve (`X`,
/// `Count$...`).
bool targetBoundIsComputable(const ScriptAbility &ability, const QString &value, const QMap<QString, QString> *svars)
{
    if (!svars || !ability.has(QStringLiteral("ValidTgts"))) {
        return false;
    }
    const CountExpr expr = CountExpr::parseAmount(value, *svars);
    return expr.isSupported() && !expr.usesTarget();
}

/// COST-ANNOUNCE: the X a cost asks for is read from the payment (`Count$xPaid`), so a bound on it changes nothing
/// the effect does when the server can count it.
bool xBoundIsReadable(const QString &value,
                      const QMap<QString, QString> *svars,
                      const TriggerScope &triggerScope,
                      bool hasTarget)
{
    if (isInteger(value)) {
        return true;
    }
    const CountExpr bound = svars ? CountExpr::parseAmount(value, *svars) : CountExpr();
    return bound.isSupported() && triggerValuesAvailable(bound, triggerScope) && (!bound.usesTarget() || hasTarget);
}

/// ANNOUNCE-PICK-X: the cost's only picked-card part is a sacrifice or exile of one card whose selector says
/// `cmcEQX` (`Sac<1/Creature.cmcEQX>`): the server sets X to the mana value of the card the payer picks
/// (server_mana.cpp ANNOUNCE-PICK-X). Any other shape of pick (two picks, a variable count) is not recorded.
bool costPickFillsX(const Cost &cost)
{
    int picks = 0;
    bool fillsX = false;
    for (const CostPart &part : cost.parts) {
        const QString &kind = part.kind;
        if (kind == QLatin1String("Sac") || kind == QLatin1String("Discard") || kind == QLatin1String("Return") ||
            kind == QLatin1String("ExileFromGrave") || kind == QLatin1String("ExileFromHand") ||
            kind == QLatin1String("tapXType") || kind == QLatin1String("Reveal") || kind == QLatin1String("Behold") ||
            kind == QLatin1String("Unattach")) {
            ++picks;
            fillsX = (kind == QLatin1String("Sac") || kind == QLatin1String("Discard") ||
                      kind == QLatin1String("ExileFromGrave") || kind == QLatin1String("ExileFromHand")) &&
                     part.amountText.trimmed() == QLatin1String("1") && part.selector.contains(QLatin1String("cmcEQX"));
            if (kind == QLatin1String("Unattach") && part.amountText.contains(QLatin1String("cmcEQX"))) {
                fillsX = true; // UNATTACH-PICK: the picked attachment's mana value is X
            }
        }
    }
    return picks == 1 && fillsX;
}

/// COST-ANNOUNCE: the X a non-mana cost part takes is recorded at payment for these kinds (server_mana.cpp).
/// An unsupported kind (Blight<X>, PayEnergy<X>, Mill<X>) is not recorded, so an `Announce$ X` reading it stays manual.
static bool costPartRecordsX(const CostPart &part)
{
    static const QStringList kinds = {"Sac",      "Discard",    "Return", "Exile",  "ExileFromGrave", "ExileFromHand",
                                      "tapXType", "untapYType", "Reveal", "Behold", "SubCounter",     "PayLife"};
    return part.amountIsX && kinds.contains(part.kind);
}

/// COST-ANNOUNCE: `Announce$ <names>` names the values the player announces while paying a cost. The effect reads
/// them through their SVars, which the server resolves: a name is readable when it is the paid `X` or an SVar
/// holding a real count (not a `Number$0` placeholder only the announce itself fills). The paid X exists when the
/// cost has any X: X mana, X life, or an `<X/...>` cost part the server records (server_mana).
bool announceIsReadable(const ScriptAbility &ability,
                        const QMap<QString, QString> *svars,
                        const TriggerScope &triggerScope,
                        bool hasTarget)
{
    if (!svars) {
        return false;
    }
    const QStringList names =
        ability.param(QStringLiteral("Announce")).split(QRegularExpression(QStringLiteral("[,;]")), Qt::SkipEmptyParts);
    if (names.isEmpty()) {
        return false;
    }
    for (const QString &raw : names) {
        const QString name = raw.trimmed();
        if (name.isEmpty()) {
            return false;
        }
        const CountExpr announced = CountExpr::parseAmount(name, *svars);
        if (!announced.isSupported() || !triggerValuesAvailable(announced, triggerScope) ||
            (announced.usesTarget() && !hasTarget)) {
            return false;
        }
        if (name.compare(QLatin1String("X"), Qt::CaseInsensitive) == 0) {
            if (ability.has(QStringLiteral("Cost"))) {
                const Cost cost = Cost::parse(ability.param(QStringLiteral("Cost")));
                const bool partX = std::any_of(cost.parts.cbegin(), cost.parts.cend(), costPartRecordsX);
                if (cost.mana.xCount() == 0 && cost.lifeXCount() == 0 && !partX && !costPickFillsX(cost)) {
                    return false;
                }
            }
        } else if (announced.usesCastTimeValue()) {
            return false; // the placeholder is filled by the announce, which the server does not ask for
        }
    }
    return true;
}

/// COST-ANNOUNCE: `AnnounceType$` says what the announced value is. A type or colour announced for the effect is
/// read as `ChosenType` / `ChosenColor`, a choice the server cannot ask for while casting; a number is the X the
/// cost charged when the cost has one; any other hint changes nothing the effect does.
bool announceTypeIsReadable(const ScriptAbility &ability)
{
    const QString type = ability.param(QStringLiteral("AnnounceType")).trimmed();
    if (type.isEmpty()) {
        return false;
    }
    if (!type.contains(QLatin1String("Type")) && !type.contains(QLatin1String("Color"))) {
        return type != QLatin1String("ChooseNumber") ||
               Cost::parse(ability.param(QStringLiteral("Cost"))).mana.xCount() > 0;
    }
    for (const auto &pair : ability.params) {
        if (pair.second.contains(QLatin1String("ChosenType")) || pair.second.contains(QLatin1String("ChosenColor"))) {
            return false;
        }
    }
    return true;
}

/// DISCARD-DEFINED: the card set a `Discard | Mode$ Defined` link names, as the server's discard arm reads it.
/// `DelayTriggerRemembered` is the delayed trigger's carried cards, which the parser rewrites to `Remembered` for
/// `Defined$` (card_script.cpp DELAY-S1); `DefinedCards$` is normalized here the same way.
QString discardDefinedSet(const QString &value)
{
    const QString v = value.trimmed();
    if (v == QLatin1String("DelayTriggerRemembered") || v == QLatin1String("DelayTriggerRememberedLKI")) {
        return QStringLiteral("Remembered");
    }
    return v;
}

/// DISCARD-DEFINED: the reasons a `Discard | Mode$ Defined` link's `Defined / DefinedCards` can't be read: a
/// `ValidHand$ <selector>` filter needs a player `Defined$` names and a selector the server understands; any other
/// set is a card-valued `Defined$` form resolved anywhere (effects/discard_sacrifice_arm.cpp).
QStringList discardDefinedReasons(const ScriptAbility &ability)
{
    QStringList reasons;
    const QString cards = ability.param(QStringLiteral("DefinedCards")).trimmed();
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    if (cards.isEmpty() && defined.isEmpty()) {
        return {QStringLiteral("param:Discard.DefinedCards")};
    }
    if (cards.isEmpty()) {
        return reasons; // Defined$ alone names the set (or the hand's player): the resolver judges it
    }
    if (cards.startsWith(QLatin1String("ValidHand "))) {
        if (defined.isEmpty()) {
            reasons.append(QStringLiteral("param:Discard.DefinedCards")); // whose hand?
        }
        const QString filter = cards.mid(QStringLiteral("ValidHand ").size()).trimmed();
        if (filter.isEmpty()) {
            reasons.append(QStringLiteral("param:Discard.DefinedCards"));
        } else {
            for (const QString &part : ValidSelector::parse(filter).unsupported) {
                reasons.append(QStringLiteral("valid:") + part);
            }
        }
        return reasons;
    }
    const DefinedSpec set = DefinedSpec::parse(discardDefinedSet(cards));
    if (set.kind == DefinedSpec::Self) {
        // The ability token on the stack is the source, not the card in hand, so the discard can't take it.
        reasons.append(QStringLiteral("defined:Discard.Self"));
    } else {
        reasons.append(set.reasons(ability.api, false));
    }
    return reasons;
}

/// ChangeX: the X it changes is the X of the spell ability a trigger is about (`Defined$ TriggeredSpellAbility`),
/// which only a trigger whose event carries a spell has. The server handler reads the same form.
bool changeXTriggerForm(const ScriptAbility &ability, const TriggerScope &triggerScope)
{
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    const DefinedSpec spec = DefinedSpec::parse(defined);
    return spec.kind == DefinedSpec::StackObject && spec.stackRef == DefinedSpec::StackRef::TriggeredSpellAbility &&
           triggerScope.hasTriggeredSpell;
}

/// The one `Value$` expression of ChangeX that is more than an integer: twice the X paid for the triggering spell.
const QString kChangeXTwice = QStringLiteral("TriggeredSpellAbility>Count$xPaid/Twice");

/// LIFE-MANA-SMALL: the parameters of the long-tail APIs BidLife, ChangeX, DrainMana,
/// ExchangeLifeVariant and ExchangePower. Unused until those APIs have handlers and rejoin the allowed set (#2286).
/// Returns true when it judged @p key, adding a reason when the value is not one the effect reads.
bool checkLifeManaSmallParam(const ScriptAbility &ability,
                             const QString &key,
                             const QString &value,
                             QStringList &reasons,
                             const QMap<QString, QString> *svars,
                             const TriggerScope &triggerScope)
{
    const QString api = ability.api;
    if (api == QLatin1String("BidLife")) {
        if (key == QLatin1String("StartBidding")) {
            bool ok = false;
            value.trimmed().toInt(&ok);
            if (!ok && value.trimmed().compare(QLatin1String("Any"), Qt::CaseInsensitive) != 0) {
                reasons.append(QStringLiteral("param:BidLife.StartBidding"));
            }
        } else if (key == QLatin1String("BidSubAbility")) {
            if (!svars || !svars->contains(value.trimmed())) {
                reasons.append(QStringLiteral("param:BidLife.BidSubAbility"));
            }
        } else {
            return false; // ValidTgts / OtherBidder / AIBidMax are read by the shared readers
        }
        return true;
    }
    if (api == QLatin1String("ChangeX")) {
        // The Defined$ form (the spell a trigger is about) is judged for the whole link, so a link without one is
        // refused too; only Value$ is left here.
        if (key == QLatin1String("Defined")) {
            return true;
        }
        if (key == QLatin1String("Value")) {
            bool ok = false;
            value.trimmed().toInt(&ok);
            if (!ok && value.trimmed() != kChangeXTwice) {
                reasons.append(QStringLiteral("expr:ChangeX.Value")); // an expression over X is not read yet
            }
            return true;
        }
        return false;
    }
    if (api == QLatin1String("DrainMana")) {
        if (key == QLatin1String("Defined")) {
            // Only the forms the handler can name a player with (definedresolver::resolvePlayers): the pool is
            // emptied for those players.
            static const QSet<QString> allowed = {"Targeted", "TargetedController", "Player", "You", "Opponent"};
            if (!allowed.contains(value.trimmed())) {
                reasons.append(QStringLiteral("defined:DrainMana.") + value.trimmed());
            }
            return true;
        }
        if (key == QLatin1String("DrainMana")) {
            // `DrainMana$ True`: the caster gains the mana the players lost (Drain Power). Anything else stays manual.
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:DrainMana.") + key);
            }
            return true;
        }
        if (key == QLatin1String("RememberDrainedMana")) {
            // The amount lost is read later by a trigger or a delayed trigger: not kept yet.
            reasons.append(QStringLiteral("param:DrainMana.") + key);
            return true;
        }
        return false;
    }
    if (api == QLatin1String("ActivateAbility")) {
        if (key == QLatin1String("Type")) {
            if (value.trimmed() != QLatin1String("Land")) {
                reasons.append(QStringLiteral("param:ActivateAbility.Type"));
            }
            return true;
        }
        if (key == QLatin1String("ManaAbility")) {
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:ActivateAbility.ManaAbility"));
            }
            return true;
        }
        if (key == QLatin1String("Defined")) {
            static const QSet<QString> allowed = {"Targeted", "Player", "You", "Opponent"};
            if (!allowed.contains(value.trimmed())) {
                reasons.append(QStringLiteral("defined:ActivateAbility.") + value.trimmed());
            }
            return true;
        }
        return false;
    }
    if (api == QLatin1String("ExchangeLifeVariant")) {
        if (key != QLatin1String("Mode")) {
            return false;
        }
        const QString mode = value.trimmed();
        if (mode != QLatin1String("Power") && mode != QLatin1String("Toughness")) {
            reasons.append(QStringLiteral("param:ExchangeLifeVariant.Mode"));
        }
        return true;
    }
    if (api == QLatin1String("ExchangePower")) {
        // The handler runs one form: Defined$ Self, one target, UntilEndOfCombat, no BasePower$.
        if (key == QLatin1String("Duration")) {
            if (value.trimmed() != QLatin1String("UntilEndOfCombat")) {
                reasons.append(QStringLiteral("param:ExchangePower.Duration"));
            }
        } else if (key == QLatin1String("BasePower")) {
            reasons.append(QStringLiteral("param:ExchangePower.BasePower"));
        } else if (key == QLatin1String("TargetMin") || key == QLatin1String("TargetMax")) {
            if (ability.has(QStringLiteral("ValidTgts")) && value.trimmed() != QLatin1String("1")) {
                reasons.append(QStringLiteral("param:ExchangePower.") + key);
            }
        } else if (key == QLatin1String("Defined")) {
            if (DefinedSpec::parse(value).kind != DefinedSpec::Self) {
                reasons.append(QStringLiteral("param:ExchangePower.Defined"));
            }
        } else {
            return false;
        }
        return true;
    }
    return false;
}

/// `RememberZone$` names a zone a Bookkeeping `RememberAll$` scans; the server maps the word to its zone.
bool rememberZoneReadable(const QString &zone)
{
    static const QSet<QString> zones = {"Battlefield", "Graveyard", "Exile", "Hand", "Library"};
    return zones.contains(zone);
}

/// CHOICE-ZONE: `ChangeZone | Origin$ <zone> | ChoiceZone$ <zone>` names the pool twice. The move already picks
/// its cards from Origin$, so a ChoiceZone$ that is exactly that one zone changes nothing the server does; any
/// other value could narrow the pool and stays manual.
bool changeZoneChoiceIsOrigin(const ScriptAbility &ability)
{
    if (ability.api != QLatin1String("ChangeZone")) {
        return false;
    }
    const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
    const QString choice = ability.param(QStringLiteral("ChoiceZone")).trimmed();
    return !origin.isEmpty() && !choice.isEmpty() && !origin.contains(QLatin1Char(',')) &&
           !choice.contains(QLatin1Char(',')) && origin.compare(choice, Qt::CaseInsensitive) == 0;
}

/// AMOUNT-ALIAS: some effects write their count as `Amount$ N` beside the key they read (`ChangeNum$` for a zone
/// move, `NumCards$` for a draw). The alias is read only when it names the same number the effect will use, so the
/// server never runs a different count than the script says.
bool amountAliasOfCount(const ScriptAbility &ability, const QString &key, const QString &value)
{
    if (key != QLatin1String("Amount")) {
        return false;
    }
    static const QHash<QString, QString> countKeys = {
        {QStringLiteral("ChangeZone"), QStringLiteral("ChangeNum")},
        {QStringLiteral("Draw"), QStringLiteral("NumCards")},
    };
    const QString countKey = countKeys.value(ability.api);
    if (countKey.isEmpty()) {
        return false;
    }
    bool amountOk = false;
    const int amount = value.trimmed().toInt(&amountOk);
    bool countOk = false;
    const int count = ability.param(countKey, QStringLiteral("1")).trimmed().toInt(&countOk);
    return amountOk && countOk && amount == count;
}

static bool costRecordsSacrifice(const ScriptAbility &ability);

/// DIVIDER-ON-RESOLUTION: `DealDamage | Defined$ Remembered | DividerOnResolution$ ParentTargetedController` with the
/// same player as OptionalDecider$ (Master of the Wild Hunt). The damage is divided by the controller of the one
/// target an earlier link took, so a chain without such a target stays manual. The "may" and the division are both
/// asked as the link resolves.
static bool dividerOnResolutionForm(const ScriptAbility &ability, bool hasTarget, bool loneParentTarget)
{
    const QString who = QStringLiteral("ParentTargetedController");
    return ability.api == QLatin1String("DealDamage") && hasTarget && loneParentTarget &&
           !ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("Optional")) &&
           !ability.has(QStringLiteral("DividedAsYouChoose")) && !ability.has(QStringLiteral("DamageMap")) &&
           ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
           ability.param(QStringLiteral("DividerOnResolution")).trimmed() == who &&
           ability.param(QStringLiteral("OptionalDecider")).trimmed() == who;
}

void checkParams(const ScriptAbility &ability,
                 const QSet<QString> &allowed,
                 QStringList &reasons,
                 bool playerChosen,
                 const QMap<QString, QString> *svars = nullptr,
                 const TriggerScope &triggerScope = {},
                 bool hasTarget = false,
                 bool loneParentTarget = false)
{
    if (ability.api == QLatin1String("PutCounter") && ability.has(QStringLiteral("RemovePhase"))) {
        // RemovePhase$ End of Turn: the counters this put gives come off at the next end step (an end-step duty on
        // each target). Only a targeted put of +1/+1 or -1/-1 counters is run that way; Cleanup (after the end step,
        // so a spell cast in the end step would be run wrongly) and every other shape stay manual.
        const QString kind = ability.param(QStringLiteral("CounterType")).trimmed();
        for (const char *other : {"Defined", "Choices", "Subtract", "UpTo", "Placer", "CounterNumPerDefined",
                                  "CounterTypes", "CounterTypePerDefined", "ValidCards"}) {
            if (ability.has(QString::fromLatin1(other))) {
                reasons.append(QStringLiteral("param:PutCounter.RemovePhase"));
                break;
            }
        }
        if (ability.param(QStringLiteral("RemovePhase")).trimmed() != QLatin1String("End of Turn") ||
            !ability.has(QStringLiteral("ValidTgts")) ||
            (kind != QLatin1String("P1P1") && kind != QLatin1String("M1M1"))) {
            reasons.append(QStringLiteral("param:PutCounter.RemovePhase"));
        }
    }
    if (ability.api == QLatin1String("Token")) {
        const TokenEffect token = TokenEffect::parse(ability, svars);
        reasons.append(token.unsupported);
        if (token.owner.kind == PlayerSpec::Kind::TargetedPlayer ||
            token.owner.kind == PlayerSpec::Kind::TargetedAndYou) {
            // An earlier link's target also serves (`Targeted` / `ParentTarget` with no ValidTgts of its own).
            if (!ability.has(QStringLiteral("ValidTgts")) &&
                (!hasTarget || token.owner.kind == PlayerSpec::Kind::TargetedAndYou)) {
                reasons.append(QStringLiteral("token-owner:") + token.owner.form);
            }
        } else if (token.owner.kind == PlayerSpec::Kind::ChosenAndYou) {
            if (!playerChosen) {
                reasons.append(QStringLiteral("token-owner:ChosenPlayer"));
            }
        } else if (token.owner.kind == PlayerSpec::Kind::TargetedController) {
            if (!hasTarget) {
                reasons.append(QStringLiteral("token-owner:TargetedController"));
            }
        } else if (token.owner.kind == PlayerSpec::Kind::TargetedOrController) {
            // The targeted player, or the targeted card's controller: either needs a target.
            if (!hasTarget) {
                reasons.append(QStringLiteral("token-owner:TargetedOrController"));
            }
        } else if (token.owner.kind == PlayerSpec::Kind::ChosenPlayer) {
            if (!playerChosen) {
                reasons.append(QStringLiteral("token-owner:ChosenPlayer"));
            }
        } else if (token.owner.kind == PlayerSpec::Kind::NotTargetedPlayer) {
            // `NonTargeted`: every player but this link's target, so the link must take a player target itself.
            const TargetSpec tgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
            if (!ability.has(QStringLiteral("ValidTgts")) || tgts.players == TargetSpec::None || tgts.hasCards) {
                reasons.append(QStringLiteral("token-owner:") + token.owner.form);
            }
        } else if (token.owner.kind == PlayerSpec::Kind::MostOfType && token.owner.fewest) {
            // `Player.controlsCreature_EQX`: the players with the fewest creatures. X is the minimum, which only
            // `PlayerCountPlayers$LowestValid` names; any other X would make the form mean something else.
            if (!svars || svars->value(QStringLiteral("X")).trimmed() !=
                              QLatin1String("PlayerCountPlayers$LowestValid Creature.YouCtrl")) {
                reasons.append(QStringLiteral("token-owner:") + token.owner.form);
            }
        } else if (token.owner.kind != PlayerSpec::Kind::Unsupported &&
                   !definedPlayerSupported(token.owner.form, triggerScope)) {
            reasons.append(QStringLiteral("token-owner:") + token.owner.form);
        }
        if (!token.attachedTo.isEmpty()) {
            // TOKEN-ATTACHED: the host must exist when the token is made.
            const DefinedSpec host = DefinedSpec::parse(token.attachedTo);
            if (token.attachedToPlayer) {
                if (!definedPlayerSupported(token.attachedTo, triggerScope)) {
                    reasons.append(attributedParamReason(ability.api, QStringLiteral("token-param:AttachedTo")));
                }
            } else if ((host.kind == DefinedSpec::Targeted && !ability.has(QStringLiteral("ValidTgts")) &&
                        !hasTarget) ||
                       (host.usesTriggered() && !triggerScope.hasTriggeredCard)) {
                reasons.append(attributedParamReason(ability.api, QStringLiteral("token-param:AttachedTo")));
            }
        }
        if (!token.amountExpr.isEmpty() && svars) {
            const CountExpr amount = CountExpr::parseAmount(token.amountExpr, *svars);
            // W11-TOKEN-EXPR: "that creature's mana value" reads the target an earlier link of the chain took.
            const bool noTarget = amount.usesTarget() && (!hasTarget || ability.has(QStringLiteral("ValidTgts")));
            if (noTarget || !triggerValuesAvailable(amount, triggerScope)) {
                reasons.append(QStringLiteral("expr:Token.TokenAmount"));
            }
        }
        // BLOCKER-ATTRIBUTION: an amount the token reader refused is attributed to the count it reads (the same
        // root cause the shared amount readers name), so a missing Count$ reader is not blamed on Token.
        const QString amountValue = ability.param(QStringLiteral("TokenAmount")).trimmed();
        if (!amountValue.isEmpty() && !isInteger(amountValue) &&
            reasons.contains(QStringLiteral("expr:Token.TokenAmount"))) {
            reasons.removeAll(QStringLiteral("expr:Token.TokenAmount"));
            appendAmountReasons(reasons, ability, QStringLiteral("TokenAmount"), amountValue, svars,
                                QStringLiteral("expr:Token.TokenAmount"));
        }
        for (const auto &[expr, reason] : {std::pair{token.powerExpr, "token-param:TokenPower"},
                                           std::pair{token.toughnessExpr, "token-param:TokenToughness"}}) {
            if (expr.isEmpty() || isInteger(expr) || !svars) {
                continue;
            }
            const CountExpr size = CountExpr::parseAmount(expr, *svars);
            // "its power is equal to that creature's power" reads the target an earlier link of the chain took.
            // The link's own ValidTgts$ is that target too (Inscription of Insight: "target player creates an X/X
            // token, where X is the cards in their hand"); tokenOwnerReadsTarget lets the server take it first.
            const bool noTarget = size.usesTarget() && !hasTarget && !ability.has(QStringLiteral("ValidTgts"));
            if (noTarget || !triggerValuesAvailable(size, triggerScope)) {
                reasons.append(attributedParamReason(ability.api, QString::fromLatin1(reason)));
            }
        }
        // TOKEN-BLOCKING: `TokenBlocking$ TriggeredAttacker` reads the attacker the trigger's event names.
        if (token.blockingTriggeredAttacker && !triggerScope.hasTriggeredAttacker) {
            reasons.append(QStringLiteral("token-param:Token.TokenBlocking"));
        }
        // TOKEN-GENERIC-GATES: the token-specific keys are judged above; the shared gate, activation, target and
        // X-bound keys are judged below for every API (TokenEffect::parse leaves them to this reader).
    }
    const bool targetAvailable = hasTarget || ability.has(QStringLiteral("ValidTgts"));
    auto playerSupported = [&](const QString &who) {
        // The chosen player an earlier ChoosePlayer link picked: the shared resolver names it (and the chosen
        // player with the caster, `.Chosen,You`), so every effect that reads its Defined$ as a player reads these.
        const PlayerSpec::Kind whoKind = PlayerSpec::parse(who).kind;
        if (playerChosen && (whoKind == PlayerSpec::Kind::ChosenPlayer || whoKind == PlayerSpec::Kind::ChosenAndYou)) {
            return true;
        }
        return definedPlayerSupported(who, triggerScope) || chainTargetPlayerSupported(ability, who, hasTarget) ||
               parentTargetPlayerSupported(who, hasTarget, ability.has(QStringLiteral("ValidTgts")),
                                           loneParentTarget) ||

               // DealDamage also takes the damaged permanent (deal_damage_handler.cpp), not only a damaged player.
               (who == QLatin1String("TriggeredTarget") && ability.api == QLatin1String("DealDamage") &&
                triggerScope.hasTriggeredTargetCard) ||
               // DRAW-TARGETED-AND-YOU: "you and target opponent each draw"; the targeted player and the caster.
               // W23-6: the players an earlier Discard | RememberDiscardingPlayers$ True saw discard (checkChain wants
               // that producer).
               (who == QLatin1String("Remembered") && ability.api == QLatin1String("Draw") &&
                !ability.has(QStringLiteral("ValidTgts"))) ||
               // S4c2: each player who owns one of the cards an earlier remembered Draw drew gains life (checkChain
               // wants that producer).
               (who == QLatin1String("RememberedController") && ability.api == QLatin1String("GainLife") &&
                !ability.has(QStringLiteral("ValidTgts"))) ||
               // D4: "the player with the highest life total" (`Player.lifeEQX`, X = the highest life total).
               (who == QLatin1String("Player.lifeEQX") && ability.api == QLatin1String("WinsGame") && svars &&
                svars->value(QStringLiteral("X")).trimmed() == QLatin1String("PlayerCountPlayers$HighestLifeTotal"));
    };
    const bool playerProtection = isPlayerProtectionPump(ability) || isPlayerKeywordPump(ability);
    for (const auto &[key, value] : ability.params) {
        if (ability.api == QLatin1String("Token") && !tokenSharesParam(key)) {
            continue; // TokenEffect::parse judged it (the token-specific parameters)
        }
        if (playerProtection && (key == QLatin1String("Defined") || key == QLatin1String("KW"))) {
            continue; // PLAYER-PROTECTION: read by isPlayerProtectionPump
        }
        if (key == QLatin1String("Defined") && !allowed.contains(key)) {
            // ACTING-PLAYER: a group effect that sweeps one player's permanents reads `Defined$` as that player
            // (TapAll / UntapAll: Power Sink's target spell controller, Sands of Time's upkeep player; the
            // server's sweep loop is restricted to them). PumpAll reads only the target-player word, which the pump
            // arm resolves to the chain's target. The graveyard keyword pumps have their own handler, which reads no
            // player, so a PumpZone$ stays manual.
            const QString who = value.trimmed();
            const bool group = ability.api == QLatin1String("TapAll") || ability.api == QLatin1String("UntapAll");
            if (group && PlayerSpec::parse(who).namesOnePlayer()) {
                // The one player's permanents are swept; the trigger scope decides at resolve which player a
                // Triggered* word names (definedresolver), and a word it can't name refuses rather than guesses.
                continue;
            }
            if (ability.api == QLatin1String("PumpAll") && !ability.has(QStringLiteral("PumpZone")) &&
                (who == QLatin1String("Targeted") || who == QLatin1String("TargetedPlayer") ||
                 who == QLatin1String("TargetedOrController")) &&
                chainTargetPlayerSupported(ability, who, hasTarget)) {
                continue;
            }
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) &&
            (ability.api == QLatin1String("Manifest") || ability.api == QLatin1String("Cloak")) &&
            !PlayerSpec::topOfLibraryPlayer(value).isEmpty()) {
            // ACTING-PLAYER: the top card of one player's library (`ValidLibrary Card.TopLibrary+ControlledBy P`) is
            // read by the manifest handler alone; the card selector itself is not a DefinedSpec form.
            continue;
        }
        if (ability.kind != QLatin1String("AB") &&
            (key == QLatin1String("ActivationLimit") || key == QLatin1String("SorcerySpeed") ||
             key == QLatin1String("Exhaust") || key == QLatin1String("Activation"))) {
            // ACTIVATION-LIMIT: enforced only where an activated ability is activated
            reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            continue;
        }
        const bool svarGateKey = key == QLatin1String("CheckSVar") || key == QLatin1String("SVarCompare");
        const bool presenceGateKey = key == QLatin1String("IsPresent") || key == QLatin1String("PresentCompare") ||
                                     key == QLatin1String("PresentZone") || key == QLatin1String("PresentDefined");
        // KW-CLASS: an activation condition the server measures and enforces when the ability is activated.
        const bool activationGate =
            ability.kind == QLatin1String("AB") &&
            (presenceGateKey || key == QLatin1String("PlayerTurn") || key == QLatin1String("OpponentTurn") ||
             key == QLatin1String("Condition") || (svars && svarGateKey));
        // CAST-SVAR: a spell's cast condition (CheckSVar$ / SVarCompare$, IsPresent$ / PresentCompare$ ...) is
        // measured when the spell is cast (castTimingRefusal), like an activated ability's activation gate.
        const bool castGate = ability.kind == QLatin1String("SP") && ((svars && svarGateKey) || presenceGateKey);
        if (activationGate || castGate) {
            ScriptAbility gateOnly = ability;
            if (castGate) {
                // Only the cast gate's keys; the line's resolve-time condition keys (ConditionPresent$, Condition$,
                // ...) are judged by the resolver.
                gateOnly.params.clear();
                static const QSet<QString> castGateKeys = {
                    QStringLiteral("CheckSVar"),       QStringLiteral("SVarCompare"),
                    QStringLiteral("CheckSecondSVar"), QStringLiteral("SecondSVarCompare"),
                    QStringLiteral("CheckThirdSVar"),  QStringLiteral("ThirdSVarCompare"),
                    QStringLiteral("IsPresent"),       QStringLiteral("PresentCompare"),
                    QStringLiteral("PresentZone"),     QStringLiteral("PresentPlayer"),
                    QStringLiteral("PresentDefined"),  QStringLiteral("IsPresent2"),
                    QStringLiteral("PresentCompare2"), QStringLiteral("PresentZone2"),
                    QStringLiteral("PresentPlayer2")};
                for (const auto &pair : ability.params) {
                    if (castGateKeys.contains(pair.first)) {
                        gateOnly.params.append(pair);
                    }
                }
            }
            const StaticCondition gate = StaticCondition::parseParams(gateOnly);
            if (gate.conditional && gate.isSupported() && (!svars || gate.unmeasurable(*svars).isEmpty())) {
                continue;
            }
        }
        if (key == QLatin1String("ActivationZone") && ability.kind == QLatin1String("AB")) {
            // ACTIVATION-ZONE: where the ability may be activated is read by the activation command (server_abilities),
            // not by the effect.
            continue;
        }
        if (key == QLatin1String("AdditionalActivationZone") && ability.kind == QLatin1String("AB") &&
            ability.api == QLatin1String("ChangeZone")) {
            // t8-779: a second zone the ability may also be activated from (a comma list of zone names the
            // activation command knows); the activation command reads it beside ActivationZone$.
            static const QStringList zones = {QStringLiteral("Battlefield"), QStringLiteral("Hand"),
                                              QStringLiteral("Graveyard"),   QStringLiteral("Exile"),
                                              QStringLiteral("Command"),     QStringLiteral("Stack")};
            const QStringList parts = ability.param(key).split(QLatin1Char(','), Qt::SkipEmptyParts);
            bool known = !parts.isEmpty();
            for (const QString &part : parts) {
                known = known && zones.contains(part.trimmed(), Qt::CaseInsensitive);
            }
            if (known) {
                continue;
            }
        }
        if (key == QLatin1String("Activator") && ability.kind == QLatin1String("AB") &&
            ability.api != QLatin1String("Mana") && ability.api != QLatin1String("ManaReflected")) {
            // I6: who may activate a printed activated ability is judged by ActivationRestriction (a form it can't
            // read, or a granted line, is a reason there) and enforced by activateAbility.
            continue;
        }
        if (key == QLatin1String("ActivationGameTypes") && ability.kind == QLatin1String("AB")) {
            // FORMAT-ACTIVATION: the ability is legal only in the named game types (War Room). Commander is the
            // format the server models (its commander rules); others are not, so a line is read only when it lists
            // Commander, and activation is gated on the game being a Commander one.
            bool commander = false;
            for (const QString &format : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                commander = commander || format.trimmed() == QLatin1String("Commander");
            }
            if (!commander) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (isIgnoredParam(key)) {
            continue;
        }
        // LIFE-MANA-SMALL: the long-tail APIs' own parameter values.
        if (checkLifeManaSmallParam(ability, key, value, reasons, svars, triggerScope)) {
            continue;
        }
        if (key == QLatin1String("OtherBidder") && ability.api == QLatin1String("BidLife")) {
            // BID-LIFE: the bidding is asked while the chain is expanded, before any target is chosen, so a bidder
            // named by the target (TargetedController) can't be read yet: it stays manual. No OtherBidder$ means
            // everyone bids.
            reasons.append(QStringLiteral("param:BidLife.OtherBidder"));
            continue;
        }
        // H4a: the resolver measures a GenericChoice's own ConditionCheckSVar$ before it asks (the splicer gate in
        // server_card_effects), so only Optional$ stays refused here.
        if (ability.api == QLatin1String("GenericChoice") &&
            (key == QLatin1String("Optional") || key == QLatin1String("OptionalDecider"))) {
            reasons.append(QStringLiteral("param:GenericChoice.") + key);
            continue;
        }
        if (ability.api == QLatin1String("GenericChoice") && key == QLatin1String("TempRemember")) {
            // DR2h: only the chooser is remembered (for the picked branch's `Defined$ Remembered`).
            if (value.trimmed() != QLatin1String("Chooser")) {
                reasons.append(QStringLiteral("param:GenericChoice.TempRemember"));
            }
            continue;
        }
        if ((ability.api == QLatin1String("GenericChoice") || ability.api == QLatin1String("ChooseNumber")) &&
            key == QLatin1String("Secretly")) {
            // CHOOSER-PLAYER-PARAMS-A: the choice is hidden from the other players. The server's prompt is private
            // to the chooser, so it changes nothing when the caster alone chooses; several players choosing
            // secretly do not reveal together (their Defined$ form is refused above or by its own spec).
            const QString chooser = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
            // SECRET-NUMBERS: a group ChooseNumber is asked one private prompt each and revealed together.
            const bool group = ability.api == QLatin1String("ChooseNumber") && ChooseNumberSpec::parse(ability).group;
            if (value.trimmed() != QLatin1String("True") || (chooser != QLatin1String("You") && !group)) {
                reasons.append(QStringLiteral("param:%1.Secretly").arg(ability.api));
            }
            continue;
        }
        if (ability.api == QLatin1String("GenericChoice") && key == QLatin1String("FallbackAbility")) {
            // DR2h: the fallback runs when no choice can be done; it is checked as a chain where the choices are
            // (checkChain). With TempRemember$ Chooser its branch also reads the chooser as `Remembered`; without it
            // the branch is simply run unbound (the chain check refuses a `Remembered` it has no producer for).
            continue;
        }
        if (ability.api == QLatin1String("GenericChoice") &&
            (key == QLatin1String("Guess") || key == QLatin1String("DamageMap"))) {
            // GUESS: the chooser is guessing (the branches' own conditions decide the outcome); DAMAGE-MAP: the
            // branches' damage is batched, which the sequential resolver cannot observe (see DamageResolve). Both
            // are flags, so only True is read.
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:GenericChoice.") + key);
            }
            continue;
        }
        if (ability.api == QLatin1String("GenericChoice") && key == QLatin1String("NumRandomChoices")) {
            // RANDOM-PICKS: N of the Choices$ are picked with the server's RNG and offered to the chooser.
            bool ok = false;
            const int n = value.trimmed().toInt(&ok);
            const int choices =
                ability.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts).size();
            if (!ok || n < 1 || n > choices) {
                reasons.append(QStringLiteral("param:GenericChoice.NumRandomChoices"));
            }
            continue;
        }
        if (ability.api == QLatin1String("DamageResolve")) {
            continue;
        }
        if (ability.api == QLatin1String("Cleanup")) {
            continue; // every Cleanup parameter clears state the server does not keep
        }
        if (ability.api == QLatin1String("Nothing") && key == QLatin1String("Defined")) {
            continue; // an explicit no-op link: the card it names is never acted on
        }
        if (key == QLatin1String("XMin") || key == QLatin1String("XMax")) {
            // X-BOUNDS: a bound on the X a cost asks the player to announce. X is read from the payment
            // (Count$xPaid), so a bound the server can count changes nothing the effect does; one it can't read
            // keeps the link manual.
            if (!xBoundIsReadable(value, svars, triggerScope, hasTarget)) {
                const CountExpr bound = svars ? CountExpr::parseAmount(value, *svars) : CountExpr();
                appendRootCauses(reasons, bound.unsupported, QStringLiteral("expr:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if ((key == QLatin1String("TargetMax") && value.trimmed() != QLatin1String("1")) ||
            (key == QLatin1String("TargetMin") && value.trimmed() != QLatin1String("0") &&
             value.trimmed() != QLatin1String("1"))) {
            // Several arrows are read for the effects that act on each target. Either bound may also be an amount
            // the server works out when the spell resolves (`X`, `Count$...`): a bound it can't count is an
            // expression the audit names; anything else stays manual (targets:many).
            // PreventDamage takes several targets only when it divides its shield among them.
            const bool dividedShield = ability.api == QLatin1String("PreventDamage") &&
                                       ability.has(QStringLiteral("DividedAsYouChoose")) &&
                                       ability.has(QStringLiteral("ValidTgts"));
            if (!takesSeveralTargets(ability.api) && !dividedShield && !eachTargetPlayer(ability) &&
                !(svars && tokenCountsTargetedPlayers(ability, *svars))) {
                reasons.append(QStringLiteral("targets:many"));
                continue;
            }
            if (!isInteger(value)) {
                if (!targetBoundIsComputable(ability, value, svars)) {
                    const QStringList causes = svars && ability.has(QStringLiteral("ValidTgts"))
                                                   ? CountExpr::parseAmount(value, *svars).unsupported
                                                   : QStringList();
                    appendRootCauses(reasons, causes, QStringLiteral("expr:%1.%2").arg(ability.api, key));
                }
                continue;
            }
            bool countOk = value.trimmed().toInt() >= (key == QLatin1String("TargetMax") ? 1 : 0);
            const QString maxText = ability.has(QStringLiteral("TargetMax"))
                                        ? ability.param(QStringLiteral("TargetMax")).trimmed()
                                        : QStringLiteral("1");
            if (countOk && isInteger(maxText) &&
                ability.param(QStringLiteral("TargetMin")).trimmed().toInt() > maxText.toInt()) {
                countOk = false;
            }
            if (!countOk) {
                reasons.append(QStringLiteral("targets:many"));
            }
            continue;
        }
        bool sharedTargetKey = false;
        const bool sharedTargetKeyOk =
            sharedTargetKeySupported(ability, key, triggerScope, hasTarget, loneParentTarget, svars, sharedTargetKey);
        if (sharedTargetKey) {
            // T5-TARGET-KEYS: judged once for every API by the shared target reader (see the helper).
            if (!sharedTargetKeyOk) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("RememberTargets") && !allowed.contains(key)) {
            // MEMORY-TARGETS: `RememberTargets$ True` keeps this link's targets in the resolve's Remembered set.
            // The target list is known generically (every targeted link's arrows are read before it is planned),
            // so any API may carry it: only the True flag on a link with its own ValidTgts$ is read. Another value,
            // or a link with no target of its own, stays manual. A family that already lists the key keeps its own
            // judgment (ChangeZone's move refuses anything but True, TargetOnly checks its own remembrances).
            if (value.trimmed() != QLatin1String("True") || !ability.has(QStringLiteral("ValidTgts"))) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if ((key == QLatin1String("RememberSacrificed") || key == QLatin1String("RememberDiscarded") ||
             key == QLatin1String("RememberDestroyed") || key == QLatin1String("RememberDiscardingPlayers")) &&
            allowed.contains(key) && value.trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            continue;
        }
        if (key == QLatin1String("StrictAmount") && allowed.contains(key) &&
            (value.trimmed() != QLatin1String("True") || ability.api != QLatin1String("Sacrifice") ||
             !ability.has(QStringLiteral("SacValid")))) {
            reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            continue;
        }
        // A flag that only turns the remembering on: True remembers, False (or absent) does not.
        if ((key == QLatin1String("RememberPumped") || key == QLatin1String("RememberAmount") ||
             key == QLatin1String("RememberPut") || key == QLatin1String("RememberAffected") ||
             key == QLatin1String("RememberValids") || key == QLatin1String("RememberAltered") ||
             key == QLatin1String("RememberClasher")) &&
            allowed.contains(key) && value.trimmed() != QLatin1String("True") &&
            value.trimmed() != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            continue;
        }
        if (key == QLatin1String("Optional") && value.trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:%1.Optional").arg(ability.api));
            continue;
        }
        // MANDATORY: `Mandatory$ True` is the default (no "may" question; only Optional$ asks one). It can't sit
        // beside Optional$, where Forge would drop the question the resolver still asks. False would ask and is
        // not read, except by a ChangeZone search of a library: its handler forces the pick only on True, so
        // False is the ordinary "up to ChangeNum$" pick (#2287, library_search_handler.cpp mustTake). A move of
        // remembered cards is not that search: it moves every remembered card and ignores Mandatory$.
        if (key == QLatin1String("Mandatory")) {
            const bool librarySearchMayFail =
                ability.api == QLatin1String("ChangeZone") && value.trimmed() == QLatin1String("False") &&
                ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library") &&
                ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Remembered");
            if ((value.trimmed() != QLatin1String("True") && !librarySearchMayFail) ||
                ability.has(QStringLiteral("Optional"))) {
                reasons.append(QStringLiteral("param:%1.Mandatory").arg(ability.api));
            }
            continue;
        }
        // S4c2: a Draw that names True (each drawer) or Opponent (the drawing opponent) asks each drawer its own
        // "may draw"; the resolver refuses an Opponent draw that would draw for the caster. A decider that names the
        // same player as Defined$ is the drawer too.
        const bool drawDecider =
            ability.api == QLatin1String("Draw") &&
            (value.trimmed() == QLatin1String("True") || value.trimmed() == QLatin1String("Opponent") ||
             (!ability.param(QStringLiteral("Defined")).trimmed().isEmpty() &&
              value.trimmed() == ability.param(QStringLiteral("Defined")).trimmed()));
        if (key == QLatin1String("OptionalDecider") && value.trimmed() != QLatin1String("You") && !drawDecider &&
            !dealDamageTargetControllerDecider(ability) &&
            !(ability.api == QLatin1String("DealDamage") &&
              dividerOnResolutionForm(ability, hasTarget, loneParentTarget))) {
            reasons.append(QStringLiteral("param:%1.OptionalDecider").arg(ability.api));
            continue;
        }
        if (key == QLatin1String("ConditionCheckSVar")) {
            const CountExpr expr = svars ? CountExpr::parseAmount(value, *svars) : CountExpr();
            const bool ok = expr.isSupported() && triggerValuesAvailable(expr, triggerScope) &&
                            (!expr.usesTarget() || targetAvailable);
            if (!ok) {
                appendRootCauses(reasons, expr.unsupported,
                                 QStringLiteral("param:%1.ConditionCheckSVar").arg(ability.api));
            }
            continue;
        }
        if (key == QLatin1String("ConditionSVarCompare") || key == QLatin1String("OrOtherConditionSVarCompare")) {
            ConditionCompare cmp;
            bool ok = ability.has(QStringLiteral("ConditionCheckSVar")) && ConditionCompare::parse(value, cmp);
            QStringList causes;
            if (ok && !cmp.operandSVar.isEmpty()) {
                const CountExpr rhs = svars ? CountExpr::parseAmount(cmp.operandSVar, *svars) : CountExpr();
                ok = rhs.isSupported() && triggerValuesAvailable(rhs, triggerScope) &&
                     (!rhs.usesTarget() || targetAvailable);
                causes = rhs.unsupported;
            }
            if (!ok) {
                appendRootCauses(reasons, causes, QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("Choices") && ability.api == QLatin1String("ChoosePlayer")) {
            if (!choosePlayerChoicesSupported(value, triggerScope)) {
                reasons.append(QStringLiteral("valid:ChoosePlayer.Choices.") + value.trimmed());
            }
            continue;
        }
        if (key == QLatin1String("Defined") && ability.api == QLatin1String("ChoosePlayer")) {
            // The chooser may be the player a RepeatEach pass is on: the prompt goes to that player.
            if (value.trimmed() != QLatin1String("You") &&
                !(triggerScope.hasRememberedPlayer && isRememberedPlayer(value.trimmed()))) {
                reasons.append(QStringLiteral("defined:ChoosePlayer.") + value.trimmed());
            }
            continue;
        }
        if (key == QLatin1String("Secretly") && ability.api == QLatin1String("ChoosePlayer")) {
            // CHOOSER-PLAYER-PARAMS-A: the pick is hidden from the other players. The server's prompt is private
            // to the chooser (Defined$ You), so it changes nothing.
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:ChoosePlayer.Secretly"));
            }
            continue;
        }
        if (key == QLatin1String("Random") && ability.api == QLatin1String("ChoosePlayer")) {
            // RANDOM-PICKS: True picks one of the choosable players with the server's RNG instead of asking.
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:ChoosePlayer.Random"));
            }
            continue;
        }
        if (key == QLatin1String("RememberChosen") && ability.api == QLatin1String("ChoosePlayer")) {
            // CHOICES-PLAYER: the flag that keeps the chosen player; only True (remember) and False (don't) mean
            // anything to the server.
            if (value.trimmed() != QLatin1String("True") && value.trimmed() != QLatin1String("False")) {
                reasons.append(QStringLiteral("param:ChoosePlayer.RememberChosen"));
            }
            continue;
        }
        // The permanent whose entering set a trigger off is read by the counter branch below, not by DefinedSpec.
        const bool triggeredCounterForm = isCounterApi(ability.api) && ability.api == QLatin1String("PutCounter") &&
                                          triggerScope.readsTriggeredCard() &&
                                          (value.trimmed() == QLatin1String("TriggeredCard") ||
                                           value.trimmed() == QLatin1String("TriggeredCardLKICopy"));
        // H10b: Destroy reads the same damage source through definedresolver (Kind::TriggeredSource).
        const bool triggeredSourceForm =
            (ability.api == QLatin1String("PutCounter") || ability.api == QLatin1String("Destroy")) &&
            triggerScope.hasTriggeredSource && DefinedSpec::parse(value).kind == DefinedSpec::TriggeredSource;
        // PLAYER-COUNTERS: counters of a player kind (energy, experience, poison, ticket) go on the players Defined$
        // names.
        if (key == QLatin1String("Defined") && allowed.contains(key) && ability.api == QLatin1String("PutCounter") &&
            !playerCounterName(ability.param(QStringLiteral("CounterType"))).isEmpty() &&
            !DefinedSpec::parse(value).isSupported()) {
            if (!playerSupported(value.trimmed())) {
                reasons.append(QStringLiteral("defined:PutCounter.%1").arg(value.trimmed()));
            }
            continue;
        }
        if (key == QLatin1String("Defined") && ability.api == QLatin1String("Counter")) {
            // STACK-OBJECTS: the subject is a spell or ability on a stack. TriggeredSpellAbility / TriggeredSourceSA
            // need a trigger whose event put one there; Targeted needs an arrow (this link's or an earlier one's);
            // ValidStack <selector> scans the stacks for the objects the selector names.
            const QString form = value.trimmed();
            const DefinedSpec defined = DefinedSpec::parse(form);
            bool ok = false;
            if (form == QLatin1String("TriggeredSpellAbility")) {
                // SpellCast / SpellCopy / AbilityActivated: the offer's record.spell is the spell's card or the
                // activated ability's token. BecomesTarget fills only the source SA, not the spell field.
                ok = triggerScope.hasTriggeredSpell ||
                     (triggerScope.hasTriggeredSourceSA && triggerScope.hasTriggeredActivator);
            } else if (form == QLatin1String("TriggeredSourceSA")) {
                ok = triggerScope.hasTriggeredSourceSA;
            } else if (form == QLatin1String("Targeted")) {
                ok = targetAvailable;
            } else if (defined.kind == DefinedSpec::StackObject &&
                       defined.stackRef == DefinedSpec::StackRef::ValidStack) {
                ok = defined.selectorErrors.isEmpty() && !ability.has(QStringLiteral("ValidTgts"));
            }
            if (!ok) {
                reasons.append(QStringLiteral("defined:Counter.") + form);
            }
            continue;
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) && triggeredSourceForm &&
            ability.api == QLatin1String("Destroy")) {
            // H10b: the damage source the offer recorded (definedresolver Kind::TriggeredSource); an arrow would also
            // name one.
            if (ability.has(QStringLiteral("ValidTgts"))) {
                reasons.append(QStringLiteral("defined:Destroy.with-ValidTgts"));
            }
            continue;
        }
        // t5b-cost-trigger: a trigger's own cost may sacrifice or return the event's source object(s). The handler
        // resolves the record through definedresolver, so only a trigger whose event fills it names them.
        if (key == QLatin1String("Defined") && allowed.contains(key) && ability.api == QLatin1String("Sacrifice") &&
            DefinedSpec::parse(value).kind == DefinedSpec::TriggeredSource &&
            (DefinedSpec::parse(value).plural
                 // t8-763: only with an Amount$ (a trigger cost's payment link): the payer picks among the sources.
                 ? triggerScope.hasTriggeredSources && ability.has(QStringLiteral("Amount"))
                 : triggerScope.hasTriggeredSource)) {
            continue;
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) && ability.api == QLatin1String("ChangeZone") &&
            ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Battlefield") &&
            ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Hand") &&
            DefinedSpec::parse(value).kind == DefinedSpec::TriggeredSource &&
            (DefinedSpec::parse(value).plural ? triggerScope.hasTriggeredSources : triggerScope.hasTriggeredSource)) {
            continue;
        }
        // DR2d: the permanent whose entering (or tapping for mana) set the trigger off. The four effects read it from
        // the offer's record through definedresolver, so only a trigger whose event fills that record names it.
        const DefinedSpec triggerSubject = DefinedSpec::parse(value);
        const bool triggerObjectForm = triggerSubject.kind == DefinedSpec::Triggered ||
                                       triggerSubject.kind == DefinedSpec::TriggeredAttacker ||
                                       triggerSubject.kind == DefinedSpec::TriggeredBlocker;
        // Connive reads every creature that convoked the spell and connives each in turn (connive_handler.cpp, one
        // draw and discard per creature); the handler refuses when what convoked is not known.
        if (key == QLatin1String("Defined") && allowed.contains(key) && ability.api == QLatin1String("Connive") &&
            triggerSubject.kind == DefinedSpec::Convoked) {
            if (ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("ConniveNum"))) {
                reasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, value.trimmed()));
            }
            continue;
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) && triggerObjectForm &&
            (ability.api == QLatin1String("Animate") || ability.api == QLatin1String("GainControl") ||
             ability.api == QLatin1String("Connive") || ability.api == QLatin1String("Endure"))) {
            const bool filled = triggerSubject.kind == DefinedSpec::Triggered ? triggerScope.readsTriggeredCard()
                                : triggerSubject.kind == DefinedSpec::TriggeredAttacker
                                    ? triggerScope.hasTriggeredAttacker
                                    : triggerScope.hasTriggeredBlocker;
            if (!filled) {
                reasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, value.trimmed()));
            } else if (ability.has(QStringLiteral("ValidTgts"))) {
                reasons.append(QStringLiteral("defined:%1.with-ValidTgts").arg(ability.api));
            }
            continue;
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) && ability.api == QLatin1String("Discover")) {
            // Discover's Defined$ names the one player who discovers. The server reads it through definedresolver
            // (discover_handler.cpp), and effects/discover.cpp accepts the single-player forms and keeps
            // `discover:player` for the rest. A player word the chain's context supplies is judged here, like the
            // other actors; the card reader below refuses every player part but Pump's.
            const QString who = value.trimmed();
            const PlayerSpec::Kind kind = PlayerSpec::parse(who).kind;
            const bool chosen = kind == PlayerSpec::Kind::ChosenPlayer || kind == PlayerSpec::Kind::ChosenAndYou;
            if ((chosen && playerChosen) || definedPlayerSupported(who, triggerScope) ||
                chainTargetPlayerSupported(ability, who, hasTarget) ||
                parentTargetPlayerSupported(who, hasTarget, ability.has(QStringLiteral("ValidTgts")),
                                            loneParentTarget)) {
                continue;
            }
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) && ability.api == QLatin1String("Bookkeeping") &&
            definedPlayerSupported(value.trimmed(), triggerScope)) {
            // #2460: the Bookkeeping handler never reads Defined$ (it acts on RememberObjects$, resolving a Triggered*
            // player word as players). A player form the trigger's record fills (`Defined$ TriggeredCardController`)
            // names no card, so the card reader below must not refuse it.
            continue;
        }
        // COUNTERS-CHOICES: with Choices$ the PutCounter subject is the picked permanent, so a chosen-player
        // Defined$ only names who places the counters (Gluntch); counter_defined.cpp reads the pick and the handler
        // never reads Defined$ there. The chosen player must be one an earlier link chose.
        const bool chosenPlayerPick = ability.api == QLatin1String("PutCounter") &&
                                      ability.has(QStringLiteral("Choices")) && playerChosen &&
                                      PlayerSpec::parse(value.trimmed()).kind == PlayerSpec::Kind::ChosenPlayer;
        if (key == QLatin1String("Defined") && allowed.contains(key) && chosenPlayerPick) {
            continue;
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) && takesDefinedCards(ability.api) &&
            !triggeredCounterForm && !triggeredSourceForm && !removesPlayerCounters(ability)) {
            // DEFINED-S1: the subject is a card the server finds from the form (defined_spec.h).
            const DefinedSpec defined = DefinedSpec::parse(value);
            reasons.append(defined.reasons(ability.api, definedAllowsValid(ability.api)));
            // A zone-scoped `Valid<Zone>` form is read by a pump only where its `PumpZone$` reaches: the same zone
            // list bounds both readers (the default is the battlefield).
            if (ability.api == QLatin1String("Pump")) {
                QStringList pumped;
                if (ability.has(QStringLiteral("PumpZone"))) {
                    for (const QString &zone :
                         ability.param(QStringLiteral("PumpZone")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                        pumped.append(zone.trimmed());
                    }
                } else {
                    pumped.append(QStringLiteral("Battlefield"));
                }
                const auto zoneReached = [&](const DefinedSpec &part) {
                    const QString zone = part.kind != DefinedSpec::ValidZone     ? QString()
                                         : part.zone == QLatin1String("Library") ? QStringLiteral("Library")
                                                                                 : part.zone; // Hand, Exile
                    return zone.isEmpty() || pumped.contains(QLatin1String("All")) || pumped.contains(zone);
                };
                bool everyZone = zoneReached(defined);
                for (const DefinedSpec &part : defined.parts) {
                    everyZone = everyZone && zoneReached(part);
                }
                if (!everyZone) {
                    reasons.append(QStringLiteral("param:Pump.PumpZone"));
                }
            }
            // A target-naming form (`Targeted`, `ParentTarget`, ...) and `ValidTgts$` describe the same arrows, so
            // they combine; a form that names anything else would name two subjects. Only the exact own-target form
            // is read the same by a handler that acts on the link's target.
            const bool ownTargetIsCard =
                !ability.has(QStringLiteral("ValidTgts")) ||
                TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players == TargetSpec::None;
            // AUX-PLAYER-TARGET: a player-only ValidTgts$ beside a Defined$ the handler acts on is read as an actor,
            // not a second subject. THIS-DEFINED: Pump's ThisDefinedAndTgts$ Self covers a Defined$ Self beside its
            // targets (the handler appends the source). KW-HAUNT: a Haunting ChangeZone's Defined$ is the card that
            // is exiled while ValidTgts$ names the creatures it haunts.
            const bool sourceCoveredByThisDefined =
                ability.api == QLatin1String("Pump") && defined.kind == DefinedSpec::Self &&
                ability.param(QStringLiteral("ThisDefinedAndTgts")).trimmed() == QLatin1String("Self");
            const bool hauntingDefined = ability.api == QLatin1String("ChangeZone") &&
                                         ability.param(QStringLiteral("Haunting")).trimmed() == QLatin1String("True") &&
                                         defined.kind == DefinedSpec::TriggeredNew;
            if (ability.has(QStringLiteral("ValidTgts")) && ability.api != QLatin1String("Fight") &&
                !(ability.api == QLatin1String("MoveCounter") && value.trimmed() == QLatin1String("Self")) &&
                !definedBesidePlayerTarget(ability) && !sourceCoveredByThisDefined && !hauntingDefined &&
                !removesAllFromPermanentOrOpponent(ability) &&
                (!namesOwnTargetsExactly(defined, ability) || !ownTargetIsCard)) {
                reasons.append(QStringLiteral("defined:%1.with-ValidTgts").arg(ability.api));
            }
            continue;
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) &&
            PlayerSpec::parse(value.trimmed()).kind == PlayerSpec::Kind::ChosenPlayer) {
            // Every spelling of the chosen player (ChosenPlayer, Player.Chosen, .Chosen) needs an earlier ChoosePlayer
            // in this chain: the server keeps no chosen player on the source.
            if (!playerChosen) {
                reasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, value.trimmed()));
            }
            continue;
        }
        if (ability.api == QLatin1String("DestroyAll") && key == QLatin1String("Zone")) {
            // J8: `Zone$ Battlefield` is what the mass destroy scans anyway; any other zone stays manual.
            if (value.trimmed() != QLatin1String("Battlefield")) {
                reasons.append(QStringLiteral("param:DestroyAll.Zone"));
            }
            continue;
        }
        if (ability.api == QLatin1String("GenericChoice") && key == QLatin1String("AtRandom")) {
            // RANDOM-PICKS: True picks one Choices$ SVar per chooser with the server's RNG; a named logic
            // (`AtRandom$ Urza`) is not read.
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:GenericChoice.AtRandom"));
            }
            continue;
        }
        if (ability.api == QLatin1String("GenericChoice") && key == QLatin1String("Defined")) {
            // DR2e: the chooser may also be the player the trigger names (TriggeredPlayer, TriggeredTarget, ...), read
            // by the resolver from the offer's record, or the target this link or an earlier one took (the choice is
            // planned with that target in hand).
            if (!definedPlayerSupported(value.trimmed(), triggerScope) &&
                !chainTargetPlayerSupported(ability, value.trimmed(), hasTarget) &&
                !parentTargetPlayerSupported(value.trimmed(), hasTarget, ability.has(QStringLiteral("ValidTgts")),
                                             loneParentTarget)) {
                reasons.append(QStringLiteral("defined:GenericChoice.") + value.trimmed());
            }
            continue;
        }
        if (ability.api == QLatin1String("TwoPiles") && allowed.contains(key)) {
            // MINIGAMES-2: the player words are You, Opponent, the RepeatEach iteration player (a pass frames its
            // player as the remembered one) and any word the trigger's record fills (TriggeredPlayer,
            // TriggeredDefendingPlayer, ...): the handler resolves a word that names exactly one player through the
            // chain's player lookup. The sub-ability SVars are checked as chains.
            const QString v = value.trimmed();
            // `Chooser$ ChosenPlayer`: the player an earlier ChoosePlayer link of the chain picked. Not inside a
            // RepeatEach pass: the server keeps one chosen player for the whole resolve, so each pass's pick would be
            // overwritten by the next before the piles are chosen (and the separations must all happen first, CR
            // 101.4). A pass's TwoPiles stays manual.
            const bool iterationPlayer = isRememberedPlayer(v) || (playerChosen && !triggerScope.hasRememberedPlayer &&
                                                                   v == QLatin1String("ChosenPlayer"));
            const bool triggerPlayer = definedPlayerSupported(v, triggerScope);
            // ACTOR-FROM-TARGET: the link's own player target (the handler reads the one targeted player).
            const bool ownTarget = ability.has(QStringLiteral("ValidTgts")) &&
                                   (v == QLatin1String("Targeted") || v == QLatin1String("TargetedPlayer"));
            if (key == QLatin1String("Defined") && v != QLatin1String("You") && !iterationPlayer && !triggerPlayer &&
                !ownTarget) {
                reasons.append(QStringLiteral("defined:TwoPiles.") + v);
            } else if ((key == QLatin1String("Separator") || key == QLatin1String("Chooser")) &&
                       v != QLatin1String("You") && v != QLatin1String("Opponent") && !iterationPlayer &&
                       !triggerPlayer && !ownTarget &&
                       // The player an earlier link of the chain targeted (Phyrexian Portal): the handler reads the
                       // parent's targeted players and refuses by hand when there is not exactly one.
                       !((v == QLatin1String("Targeted") || v == QLatin1String("TargetedPlayer")) &&
                         chainTargetPlayerSupported(ability, v, hasTarget))) {
                reasons.append(QStringLiteral("defined:TwoPiles.") + v);
            } else if (key == QLatin1String("DefinedCards")) {
                // TWOPILES-ZONES: the cards an earlier link remembered, or the battlefield / graveyard cards an earlier
                // targeted link chose (`Zone$` names where they are).
                const bool targeted =
                    v == QLatin1String("Targeted") && hasTarget &&
                    (ability.param(QStringLiteral("Zone")).trimmed() == QLatin1String("Battlefield") ||
                     ability.param(QStringLiteral("Zone")).trimmed() == QLatin1String("Graveyard"));
                if (v != QLatin1String("Remembered") && !targeted) {
                    reasons.append(QStringLiteral("param:TwoPiles.DefinedCards"));
                }
            } else if (key == QLatin1String("Zone")) {
                // TWOPILES-ZONES: the battlefield / graveyard cards an earlier targeted link chose, or where the
                // remembered cards are (the split prompt shows each card where it is, so the usual zones are read).
                const QString zoneWord = value.trimmed();
                const QString cards = ability.param(QStringLiteral("DefinedCards")).trimmed();
                const bool rememberedZone =
                    (cards.isEmpty() || cards == QLatin1String("Remembered")) &&
                    (zoneWord == QLatin1String("Battlefield") || zoneWord == QLatin1String("Graveyard") ||
                     zoneWord == QLatin1String("Hand") || zoneWord == QLatin1String("Library") ||
                     zoneWord == QLatin1String("Exile"));
                const bool targetedZone =
                    cards == QLatin1String("Targeted") &&
                    (zoneWord == QLatin1String("Battlefield") || zoneWord == QLatin1String("Graveyard"));
                if (!rememberedZone && !targetedZone) {
                    reasons.append(QStringLiteral("param:TwoPiles.Zone"));
                }
            } else if (key == QLatin1String("DefinedPiles")) {
                // t8-762: the two piles an earlier pair of links made: the first Dig's remembered cards and the
                // second's imprinted ones. Any other list stays manual (checkChain also needs both producers).
                if (v != QLatin1String("Remembered,Imprinted") ||
                    !ability.param(QStringLiteral("DefinedCards")).isEmpty() ||
                    ability.has(QStringLiteral("ValidCards"))) {
                    reasons.append(QStringLiteral("param:TwoPiles.DefinedPiles"));
                }
            } else if (key == QLatin1String("RememberChosen") && v != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:TwoPiles.RememberChosen"));
            } else if (key == QLatin1String("KeepRemembered") && v != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:TwoPiles.KeepRemembered"));
            } else if (key == QLatin1String("FaceDown")) {
                // t8-476: One hides pile 1, True hides both; the handler shows a hidden pile by its size only.
                // False (or an empty value) hides nothing. Any other word is not read, so keep the card manual.
                if (!v.isEmpty() && v != QLatin1String("One") && v != QLatin1String("True") &&
                    v != QLatin1String("False")) {
                    reasons.append(QStringLiteral("param:TwoPiles.FaceDown"));
                }
            }
            // ValidCards$ is the card set the piles show: it falls through to the shared selector check below.
            if (key != QLatin1String("ValidCards")) {
                continue;
            }
        }
        if (ability.api == QLatin1String("Vote") && key == QLatin1String("Defined")) {
            const PlayerSpec::Kind voters = PlayerSpec::parse(value.trimmed()).kind;
            if (voters != PlayerSpec::Kind::Each && voters != PlayerSpec::Kind::Opponents &&
                voters != PlayerSpec::Kind::You) {
                reasons.append(QStringLiteral("defined:Vote.") + value.trimmed()); // who votes: every player, the
                                                                                   // opponents or you
            }
            continue;
        }
        if (ability.api == QLatin1String("Vote") && key == QLatin1String("Secretly")) {
            // Secret votes: later voters aren't told the earlier votes (voteexpand::splice); the counts still decide.
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:Vote.Secretly"));
            }
            continue;
        }
        if (ability.api == QLatin1String("Vote") && key == QLatin1String("StoreVoteNum")) {
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:Vote.StoreVoteNum"));
            }
            continue;
        }
        if (ability.api == QLatin1String("Vote") && key == QLatin1String("VoteMessage")) {
            if (value.trimmed().isEmpty()) {
                reasons.append(QStringLiteral("param:Vote.VoteMessage"));
            }
            continue;
        }
        if (ability.api == QLatin1String("Vote") && key == QLatin1String("EachVote")) {
            // EachVote$: each vote runs its choice once, with the voter remembered (checked as a RepeatEach below).
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:Vote.EachVote"));
            }
            continue;
        }
        if (ability.api == QLatin1String("Vote") && key == QLatin1String("VoteSubAbility")) {
            continue; // the sub-ability Svar is checked as a chain
        }
        if ((key == QLatin1String("Choices") || key == QLatin1String("VoteTiedAbility")) &&
            ability.api == QLatin1String("Vote")) {
            continue; // the choice SVars are checked as chains
        }
        if (ability.api == QLatin1String("Vote") && key == QLatin1String("VoteCard")) {
            // CARD-VOTE: the cards to vote for, one ValidSelector (comma alternatives), judged like ValidTgts$.
            for (const QString &part : ValidSelector::unsupportedWithSVars(value, svars)) {
                reasons.append(QStringLiteral("valid:") + part);
            }
            continue;
        }
        if (ability.api == QLatin1String("Vote") && key == QLatin1String("VotePlayer")) {
            // VOTE-PLAYER: each voter picks one player (Player: any, Other: any but themselves). The counts are the
            // vote's whole result, so it takes no Choices$ / VoteCard$ / EachVote$ / tie branch beside it.
            const QString who = value.trimmed();
            if ((who != QLatin1String("Player") && who != QLatin1String("Other")) ||
                ability.has(QStringLiteral("Choices")) || ability.has(QStringLiteral("VoteCard")) ||
                ability.has(QStringLiteral("VoteTiedAbility")) || ability.has(QStringLiteral("EachVote")) ||
                ability.has(QStringLiteral("RememberVotedObjects"))) {
                reasons.append(QStringLiteral("param:Vote.VotePlayer"));
            }
            continue;
        }
        if (ability.api == QLatin1String("Vote") && key == QLatin1String("RememberVotedObjects")) {
            // VOTE-COUNTS: a card vote keeps every card that got a vote, with its count, for a RepeatEach with
            // AmountFromVotes$ (cardVote); only that vote (VoteCard$ with StoreVoteNum$) has the counts.
            if (value.trimmed() != QLatin1String("True") || !ability.has(QStringLiteral("VoteCard")) ||
                ability.param(QStringLiteral("StoreVoteNum")).trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:Vote.RememberVotedObjects"));
            }
            continue;
        }
        if (ability.api == QLatin1String("Vote") && key == QLatin1String("Zone")) {
            // CARD-VOTE: where the card vote reads its pool. Only a card vote reads it, and the server reads the
            // battlefield (the default) and a graveyard.
            const QString zone = value.trimmed();
            if (!ability.has(QStringLiteral("VoteCard")) ||
                (zone != QLatin1String("Battlefield") && zone != QLatin1String("Graveyard"))) {
                reasons.append(QStringLiteral("param:Vote.Zone"));
            }
            continue;
        }
        if (ability.api == QLatin1String("AssignGroup") && key == QLatin1String("Defined")) {
            // The caster groups every player of the game: other Defined$ forms are not read.
            if (PlayerSpec::parse(value.trimmed()).kind != PlayerSpec::Kind::Each) {
                reasons.append(QStringLiteral("defined:AssignGroup.") + value.trimmed());
            }
            continue;
        }
        if (ability.api == QLatin1String("AssignGroup") && key == QLatin1String("Choices")) {
            continue; // the choice SVars are checked as chains
        }
        if (key == QLatin1String("Choices") && ability.api == QLatin1String("GenericChoice")) {
            continue; // the choice SVars are checked as chains
        }
        if (key == QLatin1String("Choices") && ability.api == QLatin1String("Charm")) {
            continue; // the mode SVars are checked as chains
        }
        if (ability.api == QLatin1String("Charm") &&
            (key == QLatin1String("Random") || key == QLatin1String("RandomCompareSVar") ||
             key == QLatin1String("RandomCompare"))) {
            // RANDOM-PICKS: Random$ True picks the modes with the server's RNG; Random$ Compare does so only when
            // RandomCompareSVar$ compares true to RandomCompare$ (LT1, EQ0, ...), and asks otherwise.
            const QString random = ability.param(QStringLiteral("Random")).trimmed();
            bool ok = random == QLatin1String("True") || random == QLatin1String("Compare");
            if (key != QLatin1String("Random")) {
                ok = ok && random == QLatin1String("Compare");
            }
            if (ok && random == QLatin1String("Compare")) {
                ConditionCompare cmp;
                const QString compareSVar = ability.param(QStringLiteral("RandomCompareSVar")).trimmed();
                const CountExpr measured =
                    svars && !compareSVar.isEmpty() ? CountExpr::parseAmount(compareSVar, *svars) : CountExpr();
                ok = !compareSVar.isEmpty() &&
                     ConditionCompare::parse(ability.param(QStringLiteral("RandomCompare")), cmp) &&
                     (cmp.operandSVar.isEmpty() || (measured.isSupported() && !measured.usesTarget()));
            }
            if (!ok) {
                reasons.append(QStringLiteral("param:Charm.Random"));
            }
            continue;
        }
        if (key == QLatin1String("ChoiceRestriction") && ability.api == QLatin1String("Charm")) {
            // CHARM-CHOICE-TAIL: "choose one that hasn't been chosen" remembered on the source
            // (effects/charm_memory_handler.cpp).
            const QString v = value.trimmed();
            // YourLastCombat: the source records which combat each pick was made in (turn epoch and combat ordinal),
            // so the last combat before this one can be told apart.
            if (v != QLatin1String("ThisGame") && v != QLatin1String("ThisTurn") &&
                v != QLatin1String("YourLastCombat")) {
                reasons.append(QStringLiteral("param:Charm.ChoiceRestriction"));
            }
            continue;
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) && isCounterApi(ability.api)) {
            // Counters go on cards, so only the effect's own permanent can be named without a target.
            const QString who = value.trimmed();
            const DefinedSpec defined = DefinedSpec::parse(who);
            const DefinedSpec::Kind named = defined.kind;
            // LKI-TRIGGERED: each triggered subject is read from the offer's record; the event must supply it.
            const bool triggeredForm =
                (named == DefinedSpec::Triggered && triggerScope.readsTriggeredCard()) ||
                (named == DefinedSpec::TriggeredAttacker &&
                 (defined.plural ? triggerScope.hasTriggeredAttackers : triggerScope.hasTriggeredAttacker)) ||
                (named == DefinedSpec::TriggeredBlocker &&
                 (defined.plural ? triggerScope.hasTriggeredBlockers : triggerScope.hasTriggeredBlocker)) ||
                (named == DefinedSpec::TriggeredTarget &&
                 (defined.plural ? triggerScope.hasTriggeredTargets : triggerScope.hasTriggeredTargetCard)) ||
                (named == DefinedSpec::TriggeredSource &&
                 (defined.plural ? triggerScope.hasTriggeredSources : triggerScope.hasTriggeredSource));
            // A1: PutCounter/RemoveCounter also read the untargeted card forms the Defined resolver answers exactly:
            // an earlier link's target (`Targeted`) and the permanents an earlier link remembered (`Remembered`);
            // checkChain wants the earlier link that supplies them.
            const bool resolverForm =
                (ability.api == QLatin1String("PutCounter") || ability.api == QLatin1String("RemoveCounter")) &&
                (named == DefinedSpec::Targeted || named == DefinedSpec::Remembered ||
                 (named == DefinedSpec::Convoked && ability.api == QLatin1String("PutCounter")));
            // CHOICES-PICK: ChosenCard is the set a Choices$ pick chose, not a separate subject.
            const bool pickedForm = ability.api == QLatin1String("PutCounter") && who == QLatin1String("ChosenCard") &&
                                    ability.has(QStringLiteral("Choices"));
            // COUNTERS-CHOICES: with Choices$ the link's subject is the picked permanent, so Defined$ only names who
            // chooses; the chosen player an earlier ChoosePlayer link picked is read by the shared resolver.
            const bool chosenForm = playerChosen && ability.has(QStringLiteral("Choices")) &&
                                    (PlayerSpec::parse(who).kind == PlayerSpec::Kind::ChosenPlayer ||
                                     PlayerSpec::parse(who).kind == PlayerSpec::Kind::ChosenAndYou);
            // Final Act: `RemoveCounter | Defined$ Opponent` takes player counters off each opponent.
            const bool playerCountersForm = removesPlayerCounters(ability);
            if (DefinedSpec::parse(who).kind != DefinedSpec::Self && !triggeredForm && !triggeredSourceForm &&
                !playerCountersForm && !resolverForm && !pickedForm && !chosenForm) {
                reasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, value.trimmed()));
            }
            continue;
        }
        if (key == QLatin1String("Defined") && ability.api == QLatin1String("Sacrifice") &&
            DefinedSpec::parse(value.trimmed()).kind == DefinedSpec::Self) {
            continue; // the source itself: with no SacValid$ it is what is sacrificed; with one it is the card picked
        }
        if (key == QLatin1String("Defined") && ability.api == QLatin1String("Draw") &&
            value.trimmed() == QLatin1String("OppNonRememberedOwner")) {
            continue; // the opponents owning no remembered card; checkChain wants an earlier link that remembers
        }
        if (key == QLatin1String("Reveal") && ability.api == QLatin1String("Draw")) {
            // DRAW-REVEAL: the drawn cards are shown to everyone. Forge writes True or All for the same reveal; the
            // resolver's draw sends the reveal notice, so any other value stays manual.
            const QString reveal = value.trimmed();
            if (reveal != QLatin1String("True") && reveal != QLatin1String("All")) {
                reasons.append(QStringLiteral("param:Draw.Reveal"));
            }
            continue;
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) && ability.api == QLatin1String("DealDamage")) {
            // DAMAGE-DEFINED: besides the player forms playerSupported reads, DealDamage also damages one
            // card-valued Defined$ subject (deal_damage_arm.cpp / definedresolver::resolveCards); ValidTgts is
            // the targeted path instead, so the two never combine.
            const DefinedSpec defined = DefinedSpec::parse(value.trimmed());
            const bool cardForm =
                defined.kind == DefinedSpec::Self || defined.kind == DefinedSpec::Enchanted ||
                defined.kind == DefinedSpec::Equipped || defined.kind == DefinedSpec::Remembered ||
                defined.kind == DefinedSpec::ChosenCard || defined.usesParentTarget() ||
                (defined.kind == DefinedSpec::ValidCards && defined.isSupported()) ||
                (defined.kind == DefinedSpec::Triggered && triggerScope.readsTriggeredCard()) ||
                (defined.kind == DefinedSpec::TriggeredNew && triggerScope.hasTriggeredNewCard) ||
                (defined.kind == DefinedSpec::TriggeredAttacker &&
                 (defined.plural ? triggerScope.hasTriggeredAttackers : triggerScope.hasTriggeredAttacker)) ||
                (defined.kind == DefinedSpec::TriggeredBlocker &&
                 (defined.plural ? triggerScope.hasTriggeredBlockers : triggerScope.hasTriggeredBlocker)) ||
                (defined.kind == DefinedSpec::TriggeredTarget &&
                 (defined.plural ? triggerScope.hasTriggeredTargets : triggerScope.hasTriggeredTargetCard)) ||
                (defined.kind == DefinedSpec::TriggeredSource &&
                 (defined.plural ? triggerScope.hasTriggeredSources : triggerScope.hasTriggeredSource)) ||
                (defined.kind == DefinedSpec::TriggeredSpellAbilityTargets &&
                 triggerScope.hasTriggeredSpellAbilityTargets);
            if (DefinedSpec::isAttackedDefenderForm(value)) {
                // The attacked player, or the planeswalker instead (the attack record's defender); a battle stays
                // manual at resolve. Needs an attack trigger's record and no targets of its own.
                if (!triggerScope.hasTriggeredDefendingPlayer || ability.has(QStringLiteral("ValidTgts"))) {
                    reasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, value.trimmed()));
                }
            } else if (cardForm && ability.has(QStringLiteral("ValidTgts"))) {
                reasons.append(QStringLiteral("defined:DealDamage.with-ValidTgts"));
            } else if (!cardForm && !playerSupported(value.trimmed())) {
                reasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, value.trimmed()));
            }
            continue;
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) && ability.api == QLatin1String("Sacrifice") &&
            DefinedSpec::parse(value.trimmed()).kind == DefinedSpec::Kind::TriggeredBlocker) {
            // RING-TEMPTS: the exact creature that blocked, from the trigger's record (discard_sacrifice_arm).
            if (!triggerScope.hasTriggeredBlocker) {
                reasons.append(QStringLiteral("defined:Sacrifice.TriggeredBlocker-without-trigger"));
            }
            continue;
        }
        if (key == QLatin1String("Defined") && allowed.contains(key) && !playerSupported(value.trimmed())) {
            // DISCARD-DEFINED: with Mode$ Defined, Defined$ may name a card set instead of a player (the set is
            // resolved anywhere; ValidHand uses the player form).
            const bool cardSet = ability.api == QLatin1String("Discard") && discardModeIs(ability, "Defined") &&
                                 DefinedSpec::parse(discardDefinedSet(value)).isSupported();
            // CLOAK-TOP: Cloak names the top of the library, a card, not a player (its handler takes it there).
            const bool cloakTop =
                ability.api == QLatin1String("Cloak") && value.trimmed() == QLatin1String("TopOfLibrary");
            if (!cardSet && !cloakTop) {
                reasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, value.trimmed()));
            }
            continue;
        }
        if (key == QLatin1String("ValidPlayers") && allowed.contains(key)) {
            if (!playerSupported(value.trimmed())) {
                reasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, value.trimmed()));
            }
            continue;
        }
        if (key == QLatin1String("MaxTotalTargetCMC") && ability.api == QLatin1String("Destroy")) {
            // The Destroy arm enforces the cap when it plans the targets, so the limit it can work out is read.
            reasons.append(targetLimitReasons(ability, svars, key));
            continue;
        }
        if (key == QLatin1String("Mode") && ability.api == QLatin1String("Discard")) {
            // The shared Mode$ table (paused_pick.h) lists every mode the server's discard arm reads, with who picks
            // and whether the hand is shown. Defined is the exact card set Defined / DefinedCards names.
            const DiscardModeRule *rule = discardModeRule(value);
            if (!rule) {
                reasons.append(QStringLiteral("param:Discard.Mode"));
            } else if (rule->defined && !ability.has(QStringLiteral("DefinedCards")) &&
                       !ability.has(QStringLiteral("Defined"))) {
                reasons.append(QStringLiteral("param:Discard.DefinedCards")); // nothing names what to discard
            }
            continue;
        }
        if (key == QLatin1String("DefinedCards") && ability.api == QLatin1String("Discard")) {
            // DISCARD-DEFINED: only Mode$ Defined reads a card set; anything else would silently ignore it.
            if (discardModeIs(ability, "Defined")) {
                reasons.append(discardDefinedReasons(ability));
            } else {
                reasons.append(QStringLiteral("param:Discard.DefinedCards"));
            }
            continue;
        }
        if (key == QLatin1String("ChangeNum") && ability.api == QLatin1String("Sacrifice")) {
            // T6u: ChangeNum$ is Forge's generic amount modifier; discard_sacrifice_arm reads it as the
            // amount when Amount$ is absent. Only a non-negative integer is read for now.
            bool ok = false;
            const int n = value.trimmed().toInt(&ok);
            if (ability.has(QStringLiteral("Amount")) || !ok || n < 0) {
                reasons.append(QStringLiteral("param:Sacrifice.ChangeNum"));
            }
            continue;
        }
        if (key == QLatin1String("SacEachValid") && ability.api == QLatin1String("Sacrifice") &&
            allowed.contains(key)) {
            // SAC-EACH-VALID: one card of each `&` part of the sacrificed set is picked (discard_sacrifice_arm).
            // Only a plain boolean is read.
            const QString v = value.trimmed();
            if (v != QLatin1String("True") && v != QLatin1String("False")) {
                reasons.append(QStringLiteral("param:Sacrifice.SacEachValid"));
            }
            continue;
        }
        if (key == QLatin1String("Destroy") && ability.api == QLatin1String("Sacrifice") && allowed.contains(key)) {
            // DESTROY-SAC: the picked permanents are destroyed instead of sacrificed (the arm notes them for
            // Mode$ Destroyed and skips an indestructible pick). Only a plain boolean is read.
            const QString v = value.trimmed();
            if (v != QLatin1String("True") && v != QLatin1String("False")) {
                reasons.append(QStringLiteral("param:Sacrifice.Destroy"));
            }
            continue;
        }
        if (key == QLatin1String("Mode") && ability.api == QLatin1String("Sacrifice")) {
            // T6u: TgtChoose is the pick the arm already asks (each affected player chooses). Other modes
            // (SacEachValid aside) change who picks or how, so they stay manual.
            if (value.trimmed() != QLatin1String("TgtChoose")) {
                reasons.append(QStringLiteral("param:Sacrifice.Mode"));
            }
            continue;
        }
        if (key == QLatin1String("ValidCards") && ability.api == QLatin1String("PutCounter")) {
            // COUNTERS-PUT-VALID: Forge's PutCounter never reads ValidCards$ (CountersPutEffect), so its subject is the
            // target, the Defined$ set, a Choices$ pick or the source itself. `Self` is exactly the source, which is
            // the subject when the link names none of the others (parse() fills the implicit Defined$ Self): the line
            // asks for nothing new. Any other set would be dropped silently, so it stays manual.
            const QString subject = ability.param(QStringLiteral("Defined")).trimmed();
            if (value.trimmed() != QLatin1String("Self") || (!subject.isEmpty() && subject != QLatin1String("Self")) ||
                ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("Choices"))) {
                reasons.append(QStringLiteral("param:PutCounter.ValidCards"));
            }
            continue;
        }
        if ((key == QLatin1String("ValidCards") || key == QLatin1String("ValidCards2") ||
             key == QLatin1String("DiscardValid") || key == QLatin1String("SacValid") ||
             (key == QLatin1String("ValidCard") && ability.api == QLatin1String("Sacrifice"))) &&
            allowed.contains(key)) {
            if (key == QLatin1String("ValidCard") && ability.has(QStringLiteral("SacValid"))) {
                // T6u: two sacrificed card sets: the arm reads SacValid$ and would ignore this one.
                reasons.append(QStringLiteral("param:Sacrifice.ValidCard"));
                continue;
            }
            // VALID-TAIL: these group parameters may read SVar X for `cmcEQX` style tests, but only when the resolve
            // binds X: DestroyAll (server_card_effects), Discard and Sacrifice (discard_sacrifice_arm) do; the other
            // group handlers (PumpAll, TapAll, UntapAll, DamageAll, PutCounterAll, ProtectionAll, ...) parse the
            // selector without X and never bind it, so their stat tests stay manual until they do.
            // D4: a named SVar (`cmcLEFoo`) works the same when the count parser reads it.
            // J5c: DestroyAll fills `blockingSource` / `blockedBySource` for every permanent it scans.
            // Q3c: a NameCard filter names cards, not permanents; ChooseSpec judges it (nameFilterSupported*).
            const bool nameFilter = ability.api == QLatin1String("NameCard");
            // SELX: the group parameters whose resolve binds the selector's X (or Y/named) SVar before matching.
            // DestroyAll, Discard and Sacrifice bind through their arms; the combat group APIs bind through
            // effectsupport::bindSelectorX in their handlers (pump_arm, tap_untap_all_handler, server_card_effects).
            static const QHash<QString, QSet<QString>> boundKeys = {
                {QStringLiteral("DestroyAll"), {QStringLiteral("ValidCards")}},
                {QStringLiteral("Discard"), {QStringLiteral("DiscardValid")}},
                // T6u: ValidCard$ is the other name of a Sacrifice's card set, read by the arm when SacValid$ is
                // absent.
                {QStringLiteral("Sacrifice"), {QStringLiteral("SacValid"), QStringLiteral("ValidCard")}},
                {QStringLiteral("PumpAll"), {QStringLiteral("ValidCards")}},
                {QStringLiteral("TapAll"), {QStringLiteral("ValidCards")}},
                {QStringLiteral("UntapAll"), {QStringLiteral("ValidCards")}},
                {QStringLiteral("TapOrUntapAll"), {QStringLiteral("ValidCards")}},
                {QStringLiteral("TaporUntapAll"), {QStringLiteral("ValidCards")}},
                {QStringLiteral("DamageAll"), {QStringLiteral("ValidCards")}},
                {QStringLiteral("PutCounterAll"), {QStringLiteral("ValidCards"), QStringLiteral("ValidCards2")}},
            };
            const bool bindsX = boundKeys.value(ability.api).contains(key);
            // Q1c: these group APIs fill the combat relations for every permanent they scan (the server resolve calls
            // fillCombatRelations and refuses an Unknown answer). A cost that sacrifices the source leaves no combat
            // entry to read at resolve, so that keeps the refusal. TapOrUntapAll / TaporUntapAll share
            // tap_untap_all_handler with TapAll / UntapAll, so they read the same relations.
            static const QSet<QString> combatGroups = {"PumpAll",  "DamageAll",     "PutCounterAll", "TapAll",
                                                       "UntapAll", "TapOrUntapAll", "TaporUntapAll"};
            const QString allCost = ability.param(QStringLiteral("Cost"));
            const bool allSacSource =
                allCost.contains(QStringLiteral("Sac<")) && allCost.contains(QStringLiteral("CARDNAME"));
            const bool groupCombat = combatGroups.contains(ability.api) && !allSacSource;
            // t8-194: a Sacrifice's card set is judged against the battlefield pool at resolve, where the arm
            // fills the combat relations (with the trigger's attacker). A cost that sacrifices the source leaves
            // no entry to read, and a Discard judges a hand, so both keep the refusal.
            const bool sacValidCombat =
                ability.api == QLatin1String("Sacrifice") && key == QLatin1String("SacValid") && !allSacSource;
            const bool combatRefs = groupCombat || ability.api == QLatin1String("DestroyAll") || sacValidCombat;
            // SAC-EACH-VALID: with SacEachValid$ the set is several `&` parts and one card of each is picked, so
            // each part is judged on its own (the `&` is not a selector operator).
            QStringList sets = {value};
            if (ability.api == QLatin1String("Sacrifice") &&
                ability.param(QStringLiteral("SacEachValid")).trimmed() == QLatin1String("True") &&
                (key == QLatin1String("SacValid") || key == QLatin1String("ValidCard")) &&
                value.contains(QLatin1Char('&'))) {
                sets = value.split(QLatin1Char('&'), Qt::SkipEmptyParts);
            }
            for (const QString &raw : sets) {
                const QString set = raw.trimmed();
                if (set.isEmpty()) {
                    continue;
                }
                const QStringList badParts = nameFilter ? QStringList()
                                             : bindsX   ? ValidSelector::unsupportedWithSVars(set, svars, combatRefs)
                                                      : ValidSelector::parse(set, false, false, combatRefs).unsupported;
                for (const QString &part : badParts) {
                    reasons.append(QStringLiteral("valid:") + part);
                }
                // The server records the sacrificed card only for an activated ability's cost, so a spell's
                // `SharesColorWith Sacrificed` would be Unknown at resolve.
                if (badParts.isEmpty() && set.contains(QLatin1String("SharesColorWith Sacrificed")) &&
                    (ability.kind != QLatin1String("AB") || !costRecordsSacrifice(ability))) {
                    reasons.append(QStringLiteral("valid:SharesColorWith Sacrificed"));
                }
            }
            continue;
        }
        if (key == QLatin1String("ValidTgts") && allowed.contains(key)) {
            // J5c: a single-card target is judged with the source's combat entry (cardTargetLegality fills the
            // relations for a battlefield card), so every API may read the combat-reference forms. An ability whose
            // cost sacrifices its source keeps the old refusal, except for the attacking forms, which read the
            // target's attack and the resolving player (TGT-SAC-SOURCE).
            // COMBAT-SAC-SOURCE: an activated ability's token carries the source's block relations, copied before the
            // cost is paid (serverrules::snapshotCombatRelations), so the source-relative forms are readable too.
            const QString cost = ability.param(QStringLiteral("Cost"));
            const bool sacSource = cost.contains(QStringLiteral("Sac<")) && cost.contains(QStringLiteral("CARDNAME"));
            const bool snapshotCombat = sacSource && ability.kind == QLatin1String("AB");
            const bool combatRefs = !sacSource || snapshotCombat;
            // SELX: X, Y and named-value stat tests are read like the Valid group's: the server binds the variable
            // the selector names (valid_selector's shared reader) when it works out the legal targets.
            for (const QString &part : TargetSpec::parseWithSVars(value, svars, combatRefs, sacSource).unsupported) {
                reasons.append(QStringLiteral("valid:") + part);
            }
            continue;
        }
        if (key == QLatin1String("Duration") && allowed.contains(key) &&
            (ability.api == QLatin1String("Pump") || ability.api == QLatin1String("PumpAll"))) {
            // DURATIONS-PUMP: Permanent and UntilYourNextTurn run, as do UntilEndOfCombat and the "for as long as the
            // source" forms (PUMP-DURATIONS), and Perpetual (PUMP-PERPETUAL); every other duration stays manual.
            // PUMP-PARAMS: EOT, EndOfTurn and UntilEndOfTurn spell out the default (until end of turn).
            static const QSet<QString> runs = {"Permanent",   "UntilYourNextTurn",        "EOT",
                                               "EndOfTurn",   "UntilEndOfTurn",           "UntilEndOfCombat",
                                               "UntilUntaps", "AsLongAsControl",          "AsLongAsInPlay",
                                               "Perpetual",   "UntilHostLeavesPlayOrEOT", "UntilYourNextUpkeep"};
            if (!runs.contains(value.trimmed())) {
                reasons.append(QStringLiteral("param:%1.Duration").arg(ability.api));
            }
            continue;
        }
        if (key == QLatin1String("CanBlockAny") && allowed.contains(key)) {
            // COMBAT-REQS: `CanBlockAny$ True` lifts the one-blocker limit for the turn; the server reads the buff
            // when blockers are declared. Any other value is not a form it reads.
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:%1.CanBlockAny").arg(ability.api));
            }
            continue;
        }
        if (key == QLatin1String("CanBlockAmount") && allowed.contains(key)) {
            // "can block an additional creature this turn": a fixed count of extra blockers, kept on the buff
            // (blockCapacity adds it). A count of the board is only read on the static form.
            bool ok = false;
            const int extra = value.trimmed().toInt(&ok);
            if (!ok || extra <= 0) {
                reasons.append(QStringLiteral("param:%1.CanBlockAmount").arg(ability.api));
            }
            continue;
        }
        if (key == QLatin1String("PumpZone") && allowed.contains(key) &&
            (ability.api == QLatin1String("Pump") || ability.api == QLatin1String("PumpAll"))) {
            // W12-EXPR-PUMP-AND-TAP: `PumpZone$ Battlefield` spells out the default. PUMP-PERPETUAL: a perpetual pump
            // also reaches cards in hands, graveyards and exile (not through targets); other pumps there stay manual.
            // PUMP-ZONE-FORMS: a Hand, Graveyard, Library or Exile pump without targets is accepted for every duration
            // (only a Perpetual one follows the card; any other ends as the card changes zone, CR 400.7, so the
            // server records nothing for it). M5c: Stack is read too (a spell there is followed until the turn ends),
            // and All means every zone.
            const bool offBattlefield = !ability.has(QStringLiteral("ValidTgts"));
            // GRAVEYARD-KEYWORDS: a Pump aimed at a graveyard card that grants it Escape or Unearth is read there.
            const bool graveyardKeyword = graveyardKeywordPump(ability);
            for (const QString &zone : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const QString name = zone.trimmed();
                if (name != QLatin1String("Battlefield") &&
                    !(offBattlefield && (name == QLatin1String("Hand") || name == QLatin1String("Graveyard") ||
                                         name == QLatin1String("Exile") || name == QLatin1String("Library") ||
                                         name == QLatin1String("Stack") || name == QLatin1String("All"))) &&
                    !(graveyardKeyword && name == QLatin1String("Graveyard"))) {
                    reasons.append(QStringLiteral("param:%1.PumpZone").arg(ability.api));
                    break;
                }
            }
            continue;
        }
        if (key == QLatin1String("ThisDefinedAndTgts") && allowed.contains(key)) {
            // THIS-DEFINED: the effect acts on its source as well as on its targets. `Self` is read beside a
            // ValidTgts$ the source can join (the handler appends the source permanent); ChangeZone also reads
            // `ParentTarget`, which moves the parent link's target instead (Don & Leo).
            const QString form = value.trimmed();
            const bool parentForm = ability.api == QLatin1String("ChangeZone") && form == QLatin1String("ParentTarget");
            if ((form != QLatin1String("Self") && !parentForm) || !ability.has(QStringLiteral("ValidTgts"))) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("AtEOT") && allowed.contains(key)) {
            // The end-step duty a link leaves on a permanent (Server_Game's EndStepDuty): an action the duty runner
            // knows. Hand, Library, ... stay manual. Pump read this first; ChangeZoneAll reads it too.
            if (TokenEffect::endStepFromName(value) == TokenEffect::EndStep::None) {
                reasons.append(QStringLiteral("param:%1.AtEOT").arg(ability.api));
            }
            continue;
        }
        if (key == QLatin1String("LeaveBattlefield") && allowed.contains(key)) {
            // "If it would leave the battlefield, exile it instead": the only form the server replaces.
            if (value.trimmed() != QLatin1String("Exile")) {
                reasons.append(QStringLiteral("param:%1.LeaveBattlefield").arg(ability.api));
            }
            continue;
        }
        if (key == QLatin1String("DefinedKW")) {
            // PUMP-PARAMS: `DefinedKW$` is Forge's name for the parameter inside `KW$` (`KW$ Hexproof:ChosenColor`
            // with `DefinedKW$ ChosenColor`). The server reads the parameterized keyword text itself, so a hint the
            // text already spells changes nothing. A player-valued hint (`DefinedKW$ TargetedPlayer` beside
            // `KW$ Protection:Player.PlayerUID_ChosenPlayerUID`) names who the parameter is, and the shared player
            // reader resolves that from the trigger, a target or the chain; the text never spells it. Any other hint
            // may mean another keyword was intended, which stays manual.
            const QString hint = value.trimmed();
            const QString keywordText = ability.param(QStringLiteral("KW")).trimmed();
            if (hint.isEmpty() || keywordText.isEmpty() || (!keywordText.contains(hint) && !playerSupported(hint))) {
                reasons.append(QStringLiteral("param:%1.DefinedKW").arg(ability.api));
            }
            continue;
        }
        if ((key == QLatin1String("SharedKeywordsZone") || key == QLatin1String("SharedRestrictions")) &&
            (ability.api == QLatin1String("Pump") || ability.api == QLatin1String("PumpAll"))) {
            // SHARED-KEYWORDS: "creatures you control gain flying if a creature you control has flying". The pump arm
            // keeps only the KW$ names some card in the zones matching the restriction has (shared helper
            // sharedKeywordAmong). Judged once, on the zone key.
            if (key == QLatin1String("SharedKeywordsZone") || !ability.has(QStringLiteral("SharedKeywordsZone"))) {
                reasons.append(SharedKeywordSpec::parse(ability).unsupported);
            }
            continue;
        }
        if (key == QLatin1String("KW") && allowed.contains(key) && ability.has(QStringLiteral("SharedKeywordsZone")) &&
            (ability.api == QLatin1String("Pump") || ability.api == QLatin1String("PumpAll"))) {
            // Each name is looked up among the shared cards. A parameterised family (Protection, Landwalk) names
            // which keyword is shared only at resolve time; the pump arm refuses to guess there.
            // Over the library the look has already shown the cards by then, so it is refused up front.
            const bool readsLibrary = SharedKeywordSpec::parse(ability).zones.contains(QStringLiteral("Library"));
            for (const QString &part : value.split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
                const QString name = part.trimmed();
                QStringList unsupported;
                if (readsLibrary && (name == QLatin1String("Protection") || name == QLatin1String("Landwalk"))) {
                    reasons.append(QStringLiteral("pump-param:KW.") + name);
                    continue;
                }
                if (name != QLatin1String("Protection") && name != QLatin1String("Landwalk") &&
                    pumpKeywords(name, &unsupported).isEmpty()) {
                    reasons.append(QStringLiteral("pump-param:KW.") + name);
                }
            }
            continue;
        }
        if (key == QLatin1String("KW") && allowed.contains(key)) {
            QStringList unsupported;
            pumpKeywords(value, &unsupported);
            for (const QString &keyword : unsupported) {
                reasons.append(QStringLiteral("pump-param:KW.") + keyword);
            }
            continue;
        }
        if (key == QLatin1String("KWChoice") && allowed.contains(key)) {
            // PUMP-PARAMS: `KWChoice$ Flying,Deathtouch`: the controller picks one keyword as the pump resolves.
            QStringList unsupported;
            const QString replaced = QString(value).replace(QLatin1Char(','), QLatin1Char('&'));
            const QStringList granted = pumpKeywords(replaced, &unsupported);
            // One choice can't stand for two keywords: the can't-attack-or-block text stays manual here.
            if (value.contains(QLatin1String("can't attack or block")) || granted.isEmpty()) {
                reasons.append(QStringLiteral("param:%1.KWChoice").arg(ability.api));
            }
            for (const QString &keyword : unsupported) {
                reasons.append(QStringLiteral("pump-param:KW.") + keyword);
            }
            continue;
        }
        if (key == QLatin1String("LibraryPosition") && allowed.contains(key) && value.trimmed() != QLatin1String("0") &&
            value.trimmed() != QLatin1String("-1") &&
            !(value.trimmed() == QLatin1String("1") && ability.api == QLatin1String("ChangeZone") &&
              ability.has(QStringLiteral("AlternativeDecider"))) &&
            !(ability.api == QLatin1String("ChangeZone") && isInteger(value.trimmed()) &&
              value.trimmed().toInt() >= 1) &&
            // CHANGEZONE-V8: an amount the server can work out when the move resolves (`LibraryPosition$ X` with
            // `SVar:X:Count$xPaid`, or a board count). A value reading a target or a trigger stays manual.
            !(ability.api == QLatin1String("ChangeZone") && !isInteger(value.trimmed()) && svars &&
              [&] {
                  const CountExpr expr = CountExpr::parseAmount(value.trimmed(), *svars);
                  return expr.isSupported() && !expr.usesTarget() && triggerValuesAvailable(expr, triggerScope);
              }()) &&
            // Dig places a card N down itself; library_look.cpp checks the number against its cap.
            !((ability.api == QLatin1String("Dig") || ability.api == QLatin1String("DigMultiple")) &&
              isInteger(value.trimmed()) &&
              value.trimmed().toInt() >= 1)) { // CHANGEZONE-V3: zone.cpp checks the rest; a fixed N from the top
            reasons.append(QStringLiteral("expr:%1.%2").arg(ability.api, key));
            continue;
        }
        if (key == QLatin1String("RememberDamaged") && allowed.contains(key)) {
            // DR2g: the damage arm appends each damaged permanent to the chain's Remembered list, so a later link
            // reads it (Defined$ Remembered, ConditionDefined$ Remembered, ReplaceDyingDefined$ Remembered).
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("ReplaceDyingDefined") && allowed.contains(key)) {
            // DAMAGE-PARAMS: "if that creature would die this turn, exile it instead". The cards are the link's targets
            // (Targeted, ThisTargetedCard) or the creatures this link damaged (Remembered with RememberDamaged$ True).
            // A `.Creature` suffix names the creatures among them; the server marks creatures only anyway.
            const QString who = value.trimmed();
            const QString cardSet = who.section(QLatin1Char('.'), 0, 0);
            const QString only = who.section(QLatin1Char('.'), 1);
            const bool suffixOk = only.isEmpty() || only == QLatin1String("Creature");
            const bool targets =
                (cardSet == QLatin1String("Targeted") || cardSet == QLatin1String("ThisTargetedCard")) && suffixOk &&
                ability.has(QStringLiteral("ValidTgts"));
            const bool damaged = (who == QLatin1String("Remembered") || who == QLatin1String("Remembered.Creature")) &&
                                 ability.param(QStringLiteral("RememberDamaged")).trimmed() == QLatin1String("True");
            if (!targets && !damaged) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("ReplaceDyingCondition") && allowed.contains(key)) {
            // Only the Kicked gate is read (Scorching Lava); the rider needs ReplaceDyingDefined$ to mean anything.
            if (value.trimmed() != QLatin1String("Kicked") || !ability.has(QStringLiteral("ReplaceDyingDefined"))) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("NoRegenValid") && allowed.contains(key)) {
            // Creatures matching the selector can't be regenerated by this sweep (Catastrophe's land arm).
            if (ability.api != QLatin1String("DestroyAll") || !ValidSelector::parse(value.trimmed()).isSupported()) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        // DIVIDE-EVENLY: the total split equally among the targets still legal as it resolves, rounded down.
        if (key == QLatin1String("DivideEvenly") && allowed.contains(key)) {
            if (value.trimmed() != QLatin1String("RoundedDown") || !ability.has(QStringLiteral("ValidTgts")) ||
                ability.has(QStringLiteral("Defined")) || ability.has(QStringLiteral("DividedAsYouChoose"))) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        // DIVIDER-ON-RESOLUTION: the parent target's controller divides the damage among the remembered cards.
        if (key == QLatin1String("DividerOnResolution") && allowed.contains(key)) {
            if (!dividerOnResolutionForm(ability, hasTarget, loneParentTarget)) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("RelativeTarget") && allowed.contains(key)) {
            if (!isRelativeSourceDamage(ability)) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("DamageSource") && allowed.contains(key) && isRelativeSourceDamage(ability)) {
            continue;
        }
        if (key == QLatin1String("DamageSource") && allowed.contains(key)) {
            // DAMAGE-SOURCE: which object deals the damage. The effect's own source needs no reading; the permanent
            // it is attached to is read live; the others come from the trigger's event, the chain's targets, or the
            // card an earlier link remembered, chose or imprinted. Any other form stays manual.
            // ThisTargetedCard is Forge's word for the link's own Targeted card; it reads as Targeted.
            const QString who =
                value.trimmed() == QLatin1String("ThisTargetedCard") ? QStringLiteral("Targeted") : value.trimmed();
            const bool own = who == QLatin1String("Self") || who == QLatin1String("EffectSource") ||
                             who == QLatin1String("OriginalHost");
            const bool triggered =
                ((who == QLatin1String("TriggeredCard") || who == QLatin1String("TriggeredCardLKICopy")) &&
                 triggerScope.hasTriggeredCard) ||
                // T8-914: the creature that died deals the damage as it last was (its departed facts ride on the
                // offer); only the LKI form names it, plain TriggeredCard is the new graveyard object.
                (who == QLatin1String("TriggeredCardLKICopy") && triggerScope.triggeredCardDied &&
                 triggerScope.hasTriggeredCardFacts);
            const bool attached = who == QLatin1String("Enchanted") || who == QLatin1String("Equipped");
            const bool damaged =
                (who == QLatin1String("TriggeredTarget") || who == QLatin1String("TriggeredTargetLKICopy")) &&
                triggerScope.hasTriggeredTargetCard;
            const bool attacker =
                (who == QLatin1String("TriggeredAttacker") || who == QLatin1String("TriggeredAttackerLKICopy")) &&
                triggerScope.hasTriggeredAttacker;
            // TARGET-DAMAGE-SOURCE: a card an earlier targeted link of the chain chose (a bite: "target creature you
            // control deals damage equal to its power to ..."). ParentTarget never names the link's own arrows.
            const bool chosen =
                hasTarget && (who == QLatin1String("ParentTarget") ||
                              (who == QLatin1String("Targeted") && !ability.has(QStringLiteral("ValidTgts"))));
            // "Target creature deals damage to itself": the link's own target, when no earlier link has one.
            const bool itself = !hasTarget && who == QLatin1String("Targeted") &&
                                ability.api == QLatin1String("DealDamage") && ability.has(QStringLiteral("ValidTgts"));
            // REMEMBERED-DAMAGE-SOURCE: the one card an earlier link of the chain remembered (an Effect's
            // RememberObjects, a DigUntil's RememberFound). The server reads the live remembered list and leaves the
            // damage to the players unless it holds exactly one permanent on a battlefield.
            const bool remembered = who == QLatin1String("Remembered");
            // CARD-REF-DAMAGE-SOURCE: the chosen or imprinted card (a producer is judged by the chain walk below) and
            // the source of the trigger's DamageDone event. Exact forms only: a filtered or LKI form stays manual.
            const bool memory = who == QLatin1String("ChosenCard") || who == QLatin1String("Imprinted");
            const bool eventSource = who == QLatin1String("TriggeredSource") && triggerScope.hasTriggeredSource;
            if (!own && !triggered && !attached && !damaged && !attacker && !chosen && !itself && !remembered &&
                !memory && !eventSource) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("ExcessSVar") && allowed.contains(key)) {
            // EXCESS-DAMAGE: the name the excess damage is stored under for the links after this one.
            if (value.trimmed().isEmpty()) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if ((key == QLatin1String("ExcessSVarCondition") || key == QLatin1String("ExcessDamageCondition")) &&
            allowed.contains(key)) {
            // A Valid$ selector on the damaged permanent (or, for the redirect, on the damage source).
            if (!ValidSelector::parse(value).isSupported()) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("ExcessDamage") && allowed.contains(key)) {
            // Where the excess goes instead: the damaged permanent's controller.
            const QString who = value.trimmed();
            if (who != QLatin1String("TargetedController") && who != QLatin1String("ThisTargetedController")) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("RememberRedirectedExcess") && allowed.contains(key)) {
            // The redirected excess is remembered as a number (`Count$RememberedNumber`).
            if (value.trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        if (key == QLatin1String("TgtZone") && targetZonesSupported(ability)) {
            continue; // L6c: the shared TgtZone$ reader (target_spec.cpp); the server reads the same zones
        }
        if (actorParams().contains(key)) {
            // ACTOR-PARAMS: who performs the action, judged like a player-valued Defined$ (see actorParamSupported).
            if (!actorParamSupported(ability, key, value, playerChosen, triggerScope, hasTarget)) {
                reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
            }
            continue;
        }
        // CHOICE-ZONE: a ChangeZone whose ChoiceZone$ is exactly its Origin$ reads one pool twice.
        if (key == QLatin1String("ChoiceZone") && changeZoneChoiceIsOrigin(ability)) {
            continue;
        }
        // Divided among the targets, or among the cards a PutCounter's Choices$ picked (the counter pick plans
        // the split over them).
        const bool pickedCounterSplit =
            ability.api == QLatin1String("PutCounter") && ability.has(QStringLiteral("Choices"));
        // DividedUpTo$ True: "distribute up to that many"; read only on a targeted divided put of one counter kind
        // (the caster answers one amount per target, none to all of the total).
        if (key == QLatin1String("DividedUpTo") && ability.api == QLatin1String("PutCounter") &&
            (value.trimmed() != QLatin1String("True") || !ability.has(QStringLiteral("DividedAsYouChoose")) ||
             !ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("Choices")) ||
             ability.param(QStringLiteral("CounterType")).contains(QLatin1Char(',')))) {
            reasons.append(QStringLiteral("param:PutCounter.DividedUpTo"));
            continue;
        }
        if (key == QLatin1String("DividedAsYouChoose") && allowed.contains(key) &&
            !ability.has(QStringLiteral("ValidTgts")) && !pickedCounterSplit) {
            reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key)); // only divided among targets
        } else if (!allowed.contains(key) && !commonParams().contains(key) &&
                   !amountAliasOfCount(ability, key, value)) {
            reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
        } else if (numericParams().contains(key) && !isInteger(value) &&
                   !((ability.api == QLatin1String("Pump") || ability.api == QLatin1String("PumpAll")) &&
                     (key == QLatin1String("NumAtt") || key == QLatin1String("NumDef")) &&
                     (value.trimmed() == QLatin1String("Double") ||
                      value.trimmed() ==
                          QLatin1String("Triple"))) && // EXPR-COUNT-2: each subject's own power (toughness)
                   !amountIsComputable(ability, key, value, svars, triggerScope, hasTarget)) {
            appendAmountReasons(reasons, ability, key, value, svars,
                                QStringLiteral("expr:%1.%2").arg(ability.api, key));
        }
    }
    if (ability.api == QLatin1String("ExchangeLifeVariant") && !ability.has(QStringLiteral("Mode"))) {
        // EXCHANGE-LIFE-VARIANT: what of the source is exchanged with the life total.
        reasons.append(QStringLiteral("param:ExchangeLifeVariant.Mode"));
    }
    if (ability.api == QLatin1String("PutCounter")) {
        // ACTING-PLAYER: `Choices$` names the permanents to pick from and `Chooser$` who answers the pick (the caster
        // when it is left out). One player must be able to answer, and there must be something to pick.
        if (ability.has(QStringLiteral("Chooser")) &&
            (!chooserNamesOnePlayer(ability.param(QStringLiteral("Chooser"))) ||
             !ability.has(QStringLiteral("Choices")))) {
            reasons.append(QStringLiteral("param:PutCounter.Chooser"));
        }
        if (ability.has(QStringLiteral("Choices")) &&
            !ValidSelector::unsupportedWithSVars(ability.param(QStringLiteral("Choices")).trimmed(), svars).isEmpty()) {
            reasons.append(QStringLiteral("param:PutCounter.Choices"));
        }
    }
    if (ability.api == QLatin1String("Bookkeeping")) {
        // MEMORY-BOOKKEEPING: the extra memory links read a named set. ImprintCards$ names what to keep as
        // imprinted through the same Defined forms as RememberObjects$; RememberAll$ is a card selector over
        // RememberZone$ (the battlefield when the zone is not given).
        for (const QString &key : {QStringLiteral("ForgetObjects"), QStringLiteral("ImprintCards")}) {
            if (ability.has(key)) {
                // The resolve reads both through the shared Defined reader over the whole game (ValidAll) or a
                // named zone (ValidHand...), so a Valid selector is a form this API reads.
                reasons.append(DefinedSpec::parse(ability.param(key)).reasons(ability.api, true));
            }
        }
        // The noted-player family: `NoteCards$ Self | NoteCardsFor$ <name>` notes the Defined$ players (the cards
        // they note are themselves); `ClearNotedCardsFor$ <names>` drops those names. Only the Self form is read.
        const QString noteCards = ability.param(QStringLiteral("NoteCards")).trimmed();
        const QString noteFor = ability.param(QStringLiteral("NoteCardsFor")).trimmed();
        if (ability.has(QStringLiteral("NoteCards")) || ability.has(QStringLiteral("NoteCardsFor"))) {
            if (noteCards != QLatin1String("Self") || noteFor.isEmpty() || noteFor.contains(QLatin1Char(','))) {
                reasons.append(QStringLiteral("param:Bookkeeping.NoteCards"));
            }
            if (!ability.has(QStringLiteral("Defined"))) {
                reasons.append(QStringLiteral("param:Bookkeeping.NoteCardsFor"));
            }
        }
        if (ability.has(QStringLiteral("ClearNotedCardsFor")) &&
            ability.param(QStringLiteral("ClearNotedCardsFor")).trimmed().isEmpty()) {
            reasons.append(QStringLiteral("param:Bookkeeping.ClearNotedCardsFor"));
        }
        const QString rememberAll = ability.param(QStringLiteral("RememberAll")).trimmed();
        if (!rememberAll.isEmpty()) {
            for (const QString &part : ValidSelector::unsupportedWithSVars(rememberAll, svars)) {
                reasons.append(QStringLiteral("valid:RememberAll.") + part);
            }
        }
        const QString zone = ability.param(QStringLiteral("RememberZone")).trimmed();
        if (!zone.isEmpty() && !rememberZoneReadable(zone)) {
            reasons.append(QStringLiteral("param:Bookkeeping.RememberZone"));
        }
    }
}

/// The reasons a registered family raised with less context than the chain has: a family checks one link
/// without the face's SVars (its plain `check`), the offered trigger or an earlier link's target, so a reason
/// that only needed that context is re-judged here. One pass for every family, so none needs a per-API patch.
static void settleRegisteredReasons(const ScriptAbility &ability,
                                    const EffectCheck &family,
                                    QStringList &reasons,
                                    bool playerChosen,
                                    const QMap<QString, QString> *svars,
                                    const TriggerScope &triggerScope,
                                    bool hasTarget,
                                    bool loneParentTarget)
{
    const QString prefix = ability.api + QLatin1Char('.');
    const bool ownTarget = ability.has(QStringLiteral("ValidTgts"));
    for (int i = reasons.size() - 1; i >= 0; --i) {
        const QString reason = reasons.at(i);
        const qsizetype colon = reason.indexOf(QLatin1Char(':'));
        if (colon <= 0) {
            continue;
        }
        const QString kind = reason.left(colon);
        const QString detail = reason.mid(colon + 1);
        if (!detail.startsWith(prefix)) {
            continue;
        }
        const QString what = detail.mid(prefix.size());
        bool settled = false;
        if (kind == QLatin1String("expr")) {
            if (svars && ability.has(what)) {
                const QString value = ability.param(what).trimmed();
                const CountExpr expr = CountExpr::parseAmount(value, *svars);
                if (what == QLatin1String("TargetMin") || what == QLatin1String("TargetMax")) {
                    // targetCountReasons: the link's own target, a bound the server can count.
                    settled =
                        targetBoundIsComputable(ability, value, svars) && triggerValuesAvailable(expr, triggerScope);
                } else if (what == QLatin1String("LibraryPosition") && ability.api == QLatin1String("ChangeZone")) {
                    // CHANGEZONE-V8: the position is worked out when the move is planned (zone_handler).
                    settled = expr.isSupported() && !expr.usesTarget() && triggerValuesAvailable(expr, triggerScope);
                } else {
                    // An amount the handler evaluates at resolve: Cost$ and the activation gate's SVar pair are
                    // not amounts (their own readers judge them).
                    settled = what != QLatin1String("Cost") && what != QLatin1String("CheckSVar") &&
                              what != QLatin1String("SVarCompare") &&
                              amountIsComputable(ability, what, value, svars, triggerScope, hasTarget);
                }
            }
        } else if (kind == QLatin1String("defined")) {
            // CT-TARGET-FORMS: the player forms the trigger's record or the chain's target supplies, read the same
            // way for every family (definedresolver::resolvePlayers). A form the card-defined APIs read as a card
            // (TriggeredTarget: the damaged permanent, not the damaged player) is left to their own judgment.
            const DefinedSpec named = DefinedSpec::parse(what);
            // LKI-TRIGGERED: the family checked the link without the trigger; the offer's record supplies the
            // object the form names (the LKICopy spelling reads it like the plain one). A family whose Defined$
            // names players has no use for a card (#2283).
            const bool supplied =
                !family.definedNamesPlayers &&
                ((named.kind == DefinedSpec::Triggered && triggerScope.readsTriggeredCard()) ||
                 (named.kind == DefinedSpec::TriggeredNew && triggerScope.hasTriggeredNewCard) ||
                 (named.kind == DefinedSpec::TriggeredAttacker && triggerScope.hasTriggeredAttacker) ||
                 (named.kind == DefinedSpec::TriggeredBlocker && triggerScope.hasTriggeredBlocker) ||
                 (named.kind == DefinedSpec::TriggeredTarget && triggerScope.hasTriggeredTargetCard) ||
                 (named.kind == DefinedSpec::TriggeredSource && triggerScope.hasTriggeredSource));
            // A form the trigger's record supplies is settled whatever the API: the family judged the link with
            // no trigger. Otherwise a card-defined API keeps its own judgment of the form.
            const bool cardForm = named.isSupported() && takesDefinedCards(ability.api) && !supplied;
            // #2283: only a form the family's handler reads; one it refuses at resolve keeps its reason.
            const bool read = !family.readsDefined || family.readsDefined(ability, what);
            // ControlPlayer reads `Player.Chosen` only after a ChoosePlayer link of the chain.
            const bool chosenPlayer = ability.api == QLatin1String("ControlPlayer") &&
                                      PlayerSpec::parse(what).kind == PlayerSpec::Kind::ChosenPlayer && playerChosen;
            if (!cardForm && read) {
                settled = supplied || chosenPlayer || definedPlayerSupported(what, triggerScope) ||
                          chainTargetPlayerSupported(ability, what, hasTarget) ||
                          parentTargetPlayerSupported(what, hasTarget, ownTarget, loneParentTarget);
            }
        } else if (kind == QLatin1String("param") &&
                   (what == QLatin1String("TargetMin") || what == QLatin1String("TargetMax")) &&
                   takesSeveralTargets(ability.api)) {
            // TGT-COUNT-BOUNDS: a family refused a bound it can't count without the face's SVars (GainControl's
            // `OneEach`, `MaxTgt`, `X`). The resolve reads the bound as an amount when the effect acts on every arrow.
            if (svars && ability.has(what)) {
                settled = targetBoundIsComputable(ability, ability.param(what).trimmed(), svars);
            }
        } else if (kind == QLatin1String("param") &&
                   (what == QLatin1String("ConditionCheckSVar") || what == QLatin1String("ConditionSVarCompare") ||
                    what == QLatin1String("CheckSVar") || what == QLatin1String("SVarCompare") ||
                    (what == QLatin1String("TargetsWithDefinedController") &&
                     ability.api != QLatin1String("ChangeZone")))) {
            if (ability.api == QLatin1String("Mana") && ability.kind == QLatin1String("AB")) {
                continue; // server_mana reads the gate, not the link resolver (hasRegisteredCondition)
            }
            // A generic gate: judge the parameter alone, with the whole context checkParams reads it in.
            // ChangeZone keeps its family's own judgment (zone.cpp's targetsControllerReasons): checkParams
            // deliberately leaves that key to it, so re-running it here would settle nothing and drop the reason.
            ScriptAbility gateOnly;
            gateOnly.api = ability.api;
            gateOnly.kind = ability.kind;
            QSet<QString> allowed;
            const bool svarPair = what == QLatin1String("CheckSVar") || what == QLatin1String("SVarCompare");
            if (svarPair) {
                // The SVar pair is read by checkParams's activation/cast gate, never by the allow set.
                for (const auto &pair : ability.params) {
                    if (pair.first == QLatin1String("CheckSVar") || pair.first == QLatin1String("SVarCompare")) {
                        gateOnly.params.append(pair);
                    }
                }
            } else {
                allowed.insert(what);
                for (const auto &pair : ability.params) {
                    if (pair.first == what || (what == QLatin1String("TargetsWithDefinedController") &&
                                               pair.first == QLatin1String("ValidTgts"))) {
                        gateOnly.params.append(pair);
                        allowed.insert(pair.first);
                    }
                }
            }
            QStringList gateReasons;
            // The link's own ValidTgts$ makes its target available to its own gate, exactly as the main
            // checkParams call reads it: gateOnly carries no target parameters, so hasTarget alone would
            // refuse a gate counting the target the link itself takes.
            checkParams(gateOnly, allowed, gateReasons, playerChosen, svars, triggerScope,
                        hasTarget || ability.has(QStringLiteral("ValidTgts")));
            settled = gateReasons.isEmpty();
        } else if (kind == QLatin1String("param") && actorParams().contains(what)) {
            // ACTOR-PARAMS: a family that reads its own parameter loop (dice, delayed triggers) leaves the acting
            // player to the shared reader, which judges it with the chain's context (see actorParamSupported).
            settled = actorParamSupported(ability, what, ability.param(what), playerChosen, triggerScope, hasTarget);
        }
        if (!settled) {
            // T5-TARGET-KEYS: a family's parameter list no longer decides a key the shared target reader judges
            // (TargetingPlayer$, TargetsForEachPlayer$, ...): its "unknown parameter" reason goes when the shared
            // judgment reads this form. Keys the shared reader can't read yet keep the family's reason.
            bool shared = false;
            settled =
                sharedTargetKeySupported(ability, what, triggerScope, hasTarget, loneParentTarget, svars, shared) &&
                shared;
        }
        if (settled) {
            reasons.removeAt(i);
        }
    }
}

/// COST-ANNOUNCE: drops the reasons about the parameters that shape how a cost's value is announced or paid. The
/// server records the paid X and asks nothing else, so these change nothing an effect does when their value is one
/// it reads. Reason names end in the key (`param:<api>.Key`, `token-param:Key`, `expr:<api>.Key`).
void dropCostAnnounceReasons(const ScriptAbility &ability,
                             QStringList &reasons,
                             const QMap<QString, QString> *svars,
                             const TriggerScope &triggerScope,
                             bool hasTarget)
{
    const auto namesKey = [](const QString &reason, const QString &key) {
        const qsizetype cut = qMax(reason.lastIndexOf(QLatin1Char('.')), reason.lastIndexOf(QLatin1Char(':')));
        return reason.mid(cut + 1) == key;
    };
    const auto drop = [&](const QString &key) {
        for (qsizetype i = reasons.size() - 1; i >= 0; --i) {
            if (namesKey(reasons.at(i), key)) {
                reasons.removeAt(i);
            }
        }
    };
    if (ability.has(QStringLiteral("XColor"))) {
        drop(QStringLiteral("XColor")); // only how the X is paid; the effect reads the number
    }
    if (ability.param(QStringLiteral("LockInText")).trimmed() == QLatin1String("True")) {
        drop(QStringLiteral("LockInText")); // the line's text is printed elsewhere
    }
    for (const char *key : {"XMin", "XMax"}) {
        if (ability.has(QLatin1String(key)) &&
            xBoundIsReadable(ability.param(QLatin1String(key)), svars, triggerScope, hasTarget)) {
            drop(QLatin1String(key));
        }
    }
    if (ability.has(QStringLiteral("Announce")) && announceIsReadable(ability, svars, triggerScope, hasTarget)) {
        drop(QStringLiteral("Announce"));
    }
    if (ability.has(QStringLiteral("AnnounceType")) && announceTypeIsReadable(ability)) {
        drop(QStringLiteral("AnnounceType"));
    }
    if (castNumberRange(ability)) {
        // ANNOUNCED-NUMBER: the server asks for the number as the spell is cast (server_player openCastChoice).
        drop(QStringLiteral("AnnounceType"));
        drop(QStringLiteral("Min"));
        drop(QStringLiteral("Max"));
    }
}

/// What a single-target effect can target and where it moves things. Targets come from arrows,
/// which give one target per spell (docs/forge-rules.md, build order step 5).
/// One `TargetValidTargeting$` alternative with a trailing `inRealZoneBattlefield` stripped (@p battlefield says it was
/// there); `*` reads as any card.
static QString normalizeTargeting(const QString &part, bool &battlefield)
{
    QString text = part.trimmed();
    static const QString zoneProp = QStringLiteral("inRealZoneBattlefield");
    battlefield = false;
    for (const QString &sep : {QStringLiteral("+"), QStringLiteral(".")}) {
        if (text.endsWith(sep + zoneProp)) {
            text.chop(zoneProp.size() + 1);
            battlefield = true;
        }
    }
    if (text.isEmpty() || text == QLatin1String("*")) {
        text = QStringLiteral("Card");
    }
    return text;
}

void checkTargets(const ScriptAbility &ability, QStringList &reasons)
{
    const QString &api = ability.api;
    const bool moves =
        api == QLatin1String("Destroy") || api == QLatin1String("ChangeZone") || api == QLatin1String("Pump");
    const bool damages = api == QLatin1String("DealDamage");
    // W20: "<all> target player controls": ValidTgts$ names a player, and ValidCards$ is limited to that player's
    // permanents. A card target (Creature.attacking...) keeps the link manual.
    // L6a: DamageAll takes the same player target ("each creature target player controls").
    if ((api == QLatin1String("PumpAll") || api == QLatin1String("PutCounterAll") ||
         api == QLatin1String("DamageAll")) &&
        ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        // t8-023: activeOnly (`Player.Opponent+Active`) and moreLandsThanYou are enforced by the shared picker
        // (server_card_effects playerTargetLegality), so they don't keep the mass effect manual.
        if (spec.players == TargetSpec::None || !spec.cardTerms.isEmpty() || !spec.isSupported()) {
            reasons.append(QStringLiteral("targets:%1").arg(api));
        }
    }
    if (api == QLatin1String("DestroyAll") && ability.has(QStringLiteral("ValidTgts"))) {
        // L6a/t8-471: one player target limits the sweep to that player's permanents; one card target is what
        // `AttachedTo Targeted` (Strip Bare, Street Sweeper) and `Targeted$CardPower` (Fell the Mighty) read.
        // A list naming both kinds is not one target.
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        const bool playerForm = spec.players != TargetSpec::None && spec.cardTerms.isEmpty();
        const bool cardForm = spec.players == TargetSpec::None && !spec.cardTerms.isEmpty();
        if ((!playerForm && !cardForm) || !spec.isSupported()) {
            reasons.append(QStringLiteral("targets:%1").arg(api));
        }
    }
    if (api == QLatin1String("GenericChoice") && ability.has(QStringLiteral("ValidTgts"))) {
        // L6a: "target opponent chooses" (no Defined$: the targeted player picks) or "target creature ..." (Defined$
        // names the chooser, the picked choice reads Defined$ Targeted). Mixed or unreadable targets stay manual.
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        const bool playerForm = spec.players != TargetSpec::None;
        if (!spec.isSupported() ||
            (playerForm && (spec.hasCards || spec.activeOnly || ability.has(QStringLiteral("Defined")))) ||
            (!playerForm && !spec.hasCards)) {
            reasons.append(QStringLiteral("targets:GenericChoice"));
        }
    }
    if (isCounterApi(api)) {
        const QString type = ability.param(QStringLiteral("CounterType")).trimmed();
        if (type.isEmpty() || type == QLatin1String("Any") || type == QLatin1String("All")) {
            reasons.append(QStringLiteral("counter:%1.type").arg(api));
        }
        // HONE-COUNTER: a hone counter's rules meaning (each one grants +1/+0 to the equipped creature) is not
        // modelled, so a card that puts one on would read as automated while the bonus never applies.
        for (const QString &kind : type.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            if (kind.trimmed().compare(QLatin1String("HONE"), Qt::CaseInsensitive) == 0) {
                reasons.append(QStringLiteral("counter:%1.hone").arg(api));
            }
        }
        if (api == QLatin1String("PutCounterAll")) {
            if (!ability.has(QStringLiteral("ValidCards"))) {
                reasons.append(QStringLiteral("valid:PutCounterAll.nothing-valid"));
            }
            // ZONE-FILTER: the server scans the battlefield, or exile for `ValidZone$ Exile` (suspended cards).
            if (ability.has(QStringLiteral("ValidZone")) &&
                ability.param(QStringLiteral("ValidZone")).trimmed() != QLatin1String("Exile")) {
                reasons.append(QStringLiteral("param:PutCounterAll.ValidZone"));
            }
            // The second set needs its own kind; without one, its selector and amount would be ignored.
            if ((ability.has(QStringLiteral("ValidCards2")) || ability.has(QStringLiteral("CounterNum2"))) &&
                !ability.has(QStringLiteral("CounterType2"))) {
                reasons.append(QStringLiteral("param:PutCounterAll.CounterType2"));
            }
            if (ability.has(QStringLiteral("CounterType2"))) {
                const QString second = ability.param(QStringLiteral("CounterType2")).trimmed();
                if (second.isEmpty() || second == QLatin1String("Any") || second == QLatin1String("All")) {
                    reasons.append(QStringLiteral("counter:PutCounterAll.type"));
                }
            }
            return;
        }
        if (!ability.has(QStringLiteral("ValidTgts"))) {
            // A1: with neither, PutCounter/RemoveCounter act on the effect's own permanent (Defined$ Self, as the
            // server's counter arm reads it); MoveCounter has no such default.
            const bool selfDefault = api == QLatin1String("PutCounter") || api == QLatin1String("RemoveCounter");
            if (!ability.has(QStringLiteral("Defined")) && !selfDefault) {
                reasons.append(QStringLiteral("targets:none"));
            }
        } else if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None &&
                   // AUX-PLAYER-TARGET: a player the link reads for a count or a cost (Defined$ names the cards) is
                   // not the counter subject.
                   !definedBesidePlayerTarget(ability)) {
            reasons.append(QStringLiteral("valid:Player"));
        }
        return;
    }
    if (api == QLatin1String("DamageAll")) {
        if (!ability.has(QStringLiteral("NumDmg"))) {
            reasons.append(QStringLiteral("expr:DamageAll.NumDmg"));
        }
        if (!ability.has(QStringLiteral("ValidCards")) && !ability.has(QStringLiteral("ValidPlayers"))) {
            reasons.append(QStringLiteral("damage:DamageAll.nothing-valid"));
        }
        return;
    }
    if (!ability.has(QStringLiteral("ValidTgts"))) {
        // A1: Destroy and DealDamage with neither read Defined$ Self (the server's default); ChangeZone and Pump keep
        // the reason (a ChangeZone with no subject is a pick, not Self).
        // A Pump with no ValidTgts$, Defined$ or ValidCard$ pumps its own source, Forge's default (Keldon Battlewagon).
        const bool pumpsSelf = api == QLatin1String("Pump") && !ability.has(QStringLiteral("Defined")) &&
                               !ability.has(QStringLiteral("ValidCard"));
        if (moves && api != QLatin1String("Destroy") && !pumpsSelf &&
            !(takesDefinedCards(api) && ability.has(QStringLiteral("Defined")))) {
            reasons.append(QStringLiteral("targets:none"));
        }
        if (damages && !ability.has(QStringLiteral("NumDmg"))) {
            reasons.append(QStringLiteral("expr:DealDamage.NumDmg"));
        }
    } else {
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        // A player target of ChangeZone is the player whose zone is searched or picked: zone.cpp judges the
        // chooser / defined player and refuses the shapes the server can't resolve, so the blanket reason would
        // hide its precise ones. Destroy and Pump have no player-target reader and keep the refusal.
        const bool changeZoneReadsPlayer = api == QLatin1String("ChangeZone") && spec.players != TargetSpec::None &&
                                           !spec.hasCards && spec.isSupported();
        if (moves && spec.players != TargetSpec::None && !changeZoneReadsPlayer) {
            reasons.append(QStringLiteral("valid:Player"));
        }
        if (api == QLatin1String("BecomeMonarch") && spec.players == TargetSpec::None) {
            reasons.append(QStringLiteral("valid:") + ability.param(QStringLiteral("ValidTgts")).trimmed());
        }
        if (damages && !ability.has(QStringLiteral("NumDmg"))) {
            reasons.append(QStringLiteral("expr:DealDamage.NumDmg"));
        }
        if (api == QLatin1String("GainLife") || api == QLatin1String("LoseLife") || api == QLatin1String("Mill") ||
            api == QLatin1String("Draw") || api == QLatin1String("Discard") || api == QLatin1String("Sacrifice") ||
            api == QLatin1String("TakeInitiative") || api == QLatin1String("BecomeMonarch")) {
            for (const QString &term : spec.cardTerms) {
                reasons.append(QStringLiteral("valid:") + term);
            }
        }
    }
    // No SacValid$ sacrifices the Defined card, which only Self (the default, also spelled Card.Self) is read as:
    // the source itself.
    if (api == QLatin1String("Sacrifice") && !ability.has(QStringLiteral("SacValid")) &&
        (ability.has(QStringLiteral("ValidTgts")) ||
         (ability.has(QStringLiteral("Defined")) &&
          DefinedSpec::parse(ability.param(QStringLiteral("Defined"))).kind != DefinedSpec::Self))) {
        reasons.append(QStringLiteral("param:Sacrifice.SacValid-missing"));
    }
    if (api == QLatin1String("Sacrifice") && ability.has(QStringLiteral("Random")) &&
        ability.param(QStringLiteral("Random")).trimmed() != QLatin1String("True")) {
        // RANDOM-PICKS: the sacrificed permanents are picked with the server's RNG instead of by the player.
        reasons.append(QStringLiteral("param:Sacrifice.Random"));
    }
    if (api == QLatin1String("Discard") && !ability.has(QStringLiteral("Mode"))) {
        reasons.append(QStringLiteral("param:Discard.Mode"));
    }
    // An Optional$ Discard of another player's hand is asked of that player only for the Mode$ TgtChoose shape the
    // Discard arm reads (optionalDiscardPick); any other mode would send the "may" to the caster, so it stays manual.
    if (api == QLatin1String("Discard") &&
        ability.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True") &&
        !ability.has(QStringLiteral("AnyNumber")) && !optionalDiscardPick(ability) &&
        !optionalHandDiscardEach(ability)) {
        const QString who = ability.param(QStringLiteral("Defined")).trimmed();
        if (!who.isEmpty() && who != QLatin1String("You") && !ability.has(QStringLiteral("ValidTgts")) &&
            !discardModeIs(ability, "TgtChoose")) {
            reasons.append(QStringLiteral("param:Discard.Optional"));
        }
    }
    // RevealNumber$ is only read by RevealYouChoose.
    if (api == QLatin1String("Discard") && ability.has(QStringLiteral("RevealNumber")) &&
        !discardModeIs(ability, "RevealYouChoose")) {
        reasons.append(QStringLiteral("param:Discard.RevealNumber"));
    }
    if (api == QLatin1String("Mill") && !ability.has(QStringLiteral("NumCards"))) {
        reasons.append(QStringLiteral("expr:Mill.NumCards"));
    }
    // Forge's Mill reads no Mode: Mode$ TgtChoose (Vicious Rumors) is a no-op, the top cards are milled. Any other
    // mode would claim a choice the server does not make.
    if (api == QLatin1String("Mill") && ability.has(QStringLiteral("Mode")) && !discardModeIs(ability, "TgtChoose")) {
        reasons.append(QStringLiteral("param:Mill.Mode"));
    }
    if (api == QLatin1String("Counter")) {
        // RememberCounteredCMC$ True: the countered spell's mana value is kept for `Count$RememberedNumber` in the
        // later links (and a DelayedTrigger | RememberNumber$ True). Any other value stays manual.
        if (ability.has(QStringLiteral("RememberCounteredCMC")) &&
            ability.param(QStringLiteral("RememberCounteredCMC")).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:Counter.RememberCounteredCMC"));
        }
        // RememberCountered$ / RememberCounteredSA$ / RememberForCounter$ True: the countered stack object(s) stay
        // remembered for the later links (`Defined$ Remembered`, `Count$RememberedSize`). Any other value is manual.
        for (const char *key : {"RememberCountered", "RememberCounteredSA", "RememberForCounter"}) {
            const QString name = QLatin1String(key);
            if (ability.has(name) && ability.param(name).trimmed() != QLatin1String("True")) {
                reasons.append(QStringLiteral("param:Counter.") + name);
            }
        }
        const bool definedSpell = ability.has(QStringLiteral("Defined"));
        // STACK-OBJECTS: Defined$ Targeted names the same arrows a ValidTgts$ would, so the two can be written
        // together.
        const bool definedTargeted =
            definedSpell && ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Targeted");
        if (definedSpell) {
            // A2: the subject is named, not targeted. Targeting words stay manual (an UnlessCost$ is judged apart:
            // its default payer, the target's controller, needs a ValidTgts$, so only an explicit payer reads).
            if (ability.has(QStringLiteral("ValidTgts")) && !definedTargeted) {
                reasons.append(QStringLiteral("defined:Counter.with-ValidTgts"));
            }
            if ((ability.has(QStringLiteral("TargetType")) || ability.has(QStringLiteral("TargetValidTargeting"))) &&
                !definedTargeted) {
                reasons.append(QStringLiteral("targets:Counter.Defined.TargetType"));
            }
        } else if (!ability.has(QStringLiteral("ValidTgts"))) {
            reasons.append(QStringLiteral("targets:none"));
        } else if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
        // TargetValidTargeting$: "that targets you or a permanent you control". Player words and card selectors (a
        // trailing `inRealZoneBattlefield` read as the battlefield) are read; anything else stays manual.
        if (ability.has(QStringLiteral("TargetValidTargeting"))) {
            reasons.append(targetValidTargetingReasons(ability.param(QStringLiteral("TargetValidTargeting")),
                                                       QStringLiteral("value:Counter.TargetValidTargeting")));
        }
        // Spells and (an ability token on the stack) activated or triggered abilities; the dotted forms stay manual.
        // With Defined$ Targeted an absent TargetType is any target, like the arrow path's default.
        const QString targetType = ability.param(QStringLiteral("TargetType")).trimmed();
        const bool targetTypeWritten = ability.has(QStringLiteral("TargetType"));
        if ((!definedSpell || definedTargeted) && (!definedTargeted || targetTypeWritten) &&
            !CounterKinds::parse(targetType).isSupported()) {
            reasons.append(QStringLiteral("targets:Counter.TargetType.") + targetType);
        }
        // TopOfLibrary / BottomOfLibrary are the library's top and bottom (the server places them there).
        // Destination$ Battlefield needs the countered card to enter as a permanent, so it stays manual.
        static const QSet<QString> counterDestinations = {"Graveyard", "Exile",        "Hand",
                                                          "Library",   "TopOfLibrary", "BottomOfLibrary"};
        if (ability.has(QStringLiteral("Destination")) &&
            !counterDestinations.contains(ability.param(QStringLiteral("Destination")).trimmed())) {
            reasons.append(QStringLiteral("zone:Counter.Destination.") +
                           ability.param(QStringLiteral("Destination")).trimmed());
        }
    }
    if (api == QLatin1String("Destroy")) {
        // RememberLKI$ True keeps the destroyed cards for the later links, like RememberDestroyed$; its value is a
        // plain flag.
        if (ability.has(QStringLiteral("RememberLKI")) &&
            ability.param(QStringLiteral("RememberLKI")).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:Destroy.RememberLKI"));
        }
        // ForgetOtherTargets$ True drops what an earlier link remembered; RememberTargets$ supplies the cards that
        // stay (as ChangeZone reads the pair).
        if (ability.has(QStringLiteral("ForgetOtherTargets")) &&
            (ability.param(QStringLiteral("ForgetOtherTargets")).trimmed() != QLatin1String("True") ||
             ability.param(QStringLiteral("RememberTargets")).trimmed() != QLatin1String("True"))) {
            reasons.append(QStringLiteral("param:Destroy.ForgetOtherTargets"));
        }
    }
    if (api == QLatin1String("LoseLife")) {
        // RememberTargets$ keeps the targeted players on the source permanent (a leaves trigger reads them back as
        // `Defined$ Remembered`); ForgetOtherTargets$ drops what an earlier link remembered, so it is read only
        // beside it, like Destroy's pair.
        if (ability.has(QStringLiteral("ForgetOtherTargets")) &&
            (ability.param(QStringLiteral("ForgetOtherTargets")).trimmed() != QLatin1String("True") ||
             ability.param(QStringLiteral("RememberTargets")).trimmed() != QLatin1String("True"))) {
            reasons.append(QStringLiteral("param:LoseLife.ForgetOtherTargets"));
        }
    }
    if (api == QLatin1String("DestroyAll") && ability.has(QStringLiteral("RememberAllObjects")) &&
        ability.param(QStringLiteral("RememberAllObjects")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:DestroyAll.RememberAllObjects"));
    }
    if (api == QLatin1String("ChangeZone")) {
        // The zones any ChangeZone shape may name; the per-shape checks in zone.cpp judge the combination.
        static const QSet<QString> destinations = {"Graveyard", "Exile", "Hand", "Library", "Command"};
        const QString origin = ability.param(QStringLiteral("Origin"), QStringLiteral("(none)")).trimmed();
        const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
        if (origin != QLatin1String("Battlefield")) {
            reasons.append(QStringLiteral("zone:ChangeZone.Origin.") + origin);
        }
        if (!destinations.contains(destination)) {
            reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
        }
    }
}

/// What earlier links of a chain have changed, so a later choice (Discard from hand, Sacrifice from the
/// battlefield) that depends on it is known to be unaskable up front. Holds the first API to change each.
struct ChainFlow
{
    /// TEMP-CHOOSER: set inside a picked GenericChoice / VillainousChoice branch: the chooser stays the remembered
    /// player through the branch's SubAbility$ links (a bare `Remembered` only with TempRemember$ Chooser).
    bool tempChooser = false;
    bool tempChooserBare = false;
    QString hand;
    QString board;
    /// T8-964: an earlier link other than a Sacrifice changed the board (a `Random$ True` Sacrifice, drawn when the
    /// chain is planned, is only in step after Sacrifices that were planned the same way).
    bool boardOther = false;
    /// T8-816: earlier ChangeZoneAll links that return only basic lands (link_facts.h basicLandsMoved). They leave
    /// `board` alone: a later Sacrifice is stale after one only when its SacValid$ can name those lands.
    QList<ScriptAbility> landMoves;
    /// #2451: the first earlier link that changes hands or the board for all players as the resolver counts it: not a
    /// Discard or Sacrifice, whose players it knows, and not a link with a condition, which may do nothing. A later
    /// player loop never pauses, so its own pick can't be asked after one. Kept within one chain: what a branch (a
    /// vote, a mode) changes is not carried to the links after it, and no card needs that.
    QString loopHand;
    QString loopBoard;
    /// The latest targeted link may target a player, so ParentTarget may name no card.
    bool parentMayTargetPlayer = false;
    bool parentTargets = false;    ///< an earlier link of the chain has its own ValidTgts$ (ParentTarget names it)
    bool parentLoneTarget = false; ///< ... and that latest targeted link took one target
    bool parentRadiant = false;    ///< ... and that link carries `Radiance$ True` (its targets are already spread)
    /// t8-796a: who picked the number of an earlier single-chooser ChooseNumber link of this chain (`You` when the
    /// script names no one); empty when none did. An UnlessCost$ that reads `Count$ChosenNumber` is asked when the plan
    /// reaches its link, and only that chooser, paying, is read.
    QString numberChooser;
    bool untalliedDamage = false; ///< an earlier link deals damage the resolver's own damage tally leaves out
    bool remembers = false;       ///< an earlier link of the chain remembers cards (`Remember...$`)
    /// ... and one of them remembers something besides players alone (a RememberDiscardingPlayers Discard sets
    /// `remembers` too, but its set holds players only).
    bool remembersCards = false;
    bool votedObjects = false; ///< an earlier card vote remembered every voted card with its count
    bool votedPlayers = false; ///< an earlier vote over players kept each player's vote count
    /// an earlier link of the chain imprints cards (`Imprint$ True`, `ImprintChosen$`, ...), which
    /// `ImprintedController` / `ImprintedOwner` read.
    bool imprints = false;
    bool remembersPlayers =
        false; ///< an earlier Discard remembers the players who discarded (RememberDiscardingPlayers$)
    /// t8-989: an earlier RepeatEach over players ran passes that end in `Cleanup | ClearRemembered`, so the links
    /// after the loop find no remembered player: one that reads only the remembered players does nothing (CR 121).
    bool loopClearedPlayers = false;
    /// an earlier `RememberDamaged$ True` DealDamage / DamageAll link can hurt players: the arm records them in the
    /// remembered-player set (deal_damage_arm.cpp rememberDamaged), which `Player.IsRemembered` reads.
    bool rememberedDamagedPlayers = false;
    bool choseCard = false;    ///< an earlier ChooseCard chose a card (`ChosenCard` names it)
    bool choseOneCard = false; ///< ... and it is the only ChooseCard so far, a plain one-pick (`Amount$ 1`, the caster)
    bool choseColor = false;   ///< an earlier ChooseColor picked a colour (`ChosenColor` names it)
    bool lostLifePlanned = false;   ///< an earlier LoseLife link records the life it took (`Count$AFLifeLost`)
    bool insideSpellCast = false;   ///< the chain is the Execute$ of a Mode$ SpellCast trigger
    bool insideDies = false;        ///< the chain is the Execute$ of a Mode$ ChangesZone dies trigger
    bool triggerLifeAmount = false; ///< the host trigger carries TriggerCount$LifeAmount (LifeGained/LifeLost/PayLife)
    bool sacRecorded = false;       ///< an activated ability whose cost records the card it sacrifices (Sacrificed)
    bool returnRecorded = false;    ///< ... and the card it returns to hand (Returned)
    bool rememberedSacrificed = false; ///< an earlier link remembers the cards it sacrificed (RememberSacrificed)
    bool unlessSacrificed = false;     ///< an earlier link's switched `UnlessCost$ Sac<...>` records the card it paid
    bool lkiRecorded = false;          ///< an earlier Destroy records the facts of the cards it remembers (RememberLKI)
    bool tapRecorded = false;          ///< an activated ability whose cost taps cards it records (Tapped)
    bool discardRecorded = false;      ///< an activated ability whose cost records the card it discards (Discarded)
    bool hasRememberedCards = false;   ///< an ImmediateTrigger carried the remembered cards into this chain
    bool hasRememberedCmc = false; ///< an ImmediateTrigger carried TriggeredCardLKICopy's mana value into this chain
    QString
        earlier; ///< the first earlier link that may change the board, a hand or a count (Branch reads counts up front)
    /// as `!earlier.isEmpty()`, passing over `RememberDrawn$` draws (a remembered draw may follow those)
    bool changedBesidesRememberedDraws = false;
    bool linkSeen = false;   ///< a link of this chain has been read already (of any api)
    bool headLink = false;   ///< the link being read is the first of the chain (of any api)
    QString earlierNotToken; ///< as `earlier`, passing over Token links (board counts see the planned tokens)
    QString earlierNotMove;  ///< as `earlier`, passing over ChangeZone links (player counters survive moves)
    /// Every earlier link is neutral or puts a literal number of +1/+1 / -1/-1 counters on the source itself. The
    /// server plans those counters ahead of the amounts, so `Count$CardPower` / `Count$CardToughness` read the result.
    bool onlySelfPowerCounters = true;
    /// an earlier ExchangeControl link swaps controllers; a later ChooseCard would be planned against the old ones
    /// (CR 608.2c) and the resolve does not pause for it, so it stays manual.
    QString exchanged;
    bool paused = false; ///< an earlier link already pauses the resolve (Scry/Surveil/pick)
    /// t8-1039: an earlier link is a move the resolver pauses before (asksExiledCardMove), so the links from it on are
    /// planned once the links ahead of it have run; writesSinceAskedMove is what that move and the links after it
    /// write.
    bool afterAskedMove = false;
    linkfacts::Writes writesSinceAskedMove;
    bool plain = true; ///< every earlier link runs straight through (plainBeforePause), so a pick may pause
    /// T6: the only earlier link is the choice (Charm mode, vote, generic choice) this chain is spliced from, which
    /// changes nothing by itself. A draw at the head of such a branch is planned from the library as it stands.
    bool branchRoot = false;
    linkfacts::Writes writes;   ///< what the earlier links write; a condition that reads none of it stands
    QList<ScriptAbility> links; ///< the earlier links themselves (t8-1007: branchPausable reads them)
    /// T8-643: what the earlier links write apart from a Destroy of the chain's own target, and how many such
    /// Destroys ran. A gate on the target is planned before the Destroy runs, so it reads the target as it was.
    linkfacts::Writes writesBesideDestroy;
    /// What the earlier links write except the recorded moves of the chosen card (isRecordedChosenMove).
    linkfacts::Writes writesBesideChosenMove;
    bool chosenMoved = false; ///< an earlier link is such a recorded move
    int targetDestroys = 0;
    /// The first earlier link that may move cards the planning board doesn't follow (linkfacts::movesCardsOffBoard).
    QString movedOffBoard;
    bool handRevealed = false; ///< an earlier link revealed a whole hand (RevealHand), so a count may look inside it
    bool targetMoved = false;  ///< an earlier link does more than pump or add counters, so the target may have left
    /// The resolve pauses after a link that may have moved the target. The links after the pause are planned in a new
    /// segment, where the target has already left, so its last-known facts are not recorded there.
    bool pausedAfterMove = false;
    /// H6/T5b: an earlier rememberer plans the cards themselves (the resolver's RememberedCards), so a later
    /// `ConditionDefined$ Remembered` gate reads the same set when its step is reached.
    bool rememberedPlanned = false;
    /// T5b: an earlier rememberer's set may not be there when the gate runs: Token remembers the token groups it
    /// makes, which do not exist while the chain is planned.
    bool rememberedPending = false;
    /// T8-384: an earlier link moves the targets it remembers (a flicker), which the server refuses to read back.
    bool rememberedTargetsMoved = false;
    /// An earlier ungated DealDamage remembers its redirected excess (`Count$RememberedNumber`), a number the server
    /// works out while the chain is planned, so a later gate on it reads it like a remembered list's size.
    bool rememberedNumberPlanned = false;
    /// IMPRINT-GATE: an earlier link imprints the card it moves (`Imprint$ True` / `ImprintCards$`), so a later
    /// `ConditionDefined$ Imprinted` gate reads the imprinted set when its step is reached.
    bool imprintedPlanned = false;
    /// t8-707-s1b: an earlier Token link imprints tokens that remember the cards its cost exiled
    /// (`TokenRemembered$ ExiledCards` + `ImprintTokens$ True`), the list a trigger granted to them reads.
    bool tokensRememberImprinted = false;
    /// DR2g: an earlier `RememberDamaged$ True` link can damage a player. The Remembered list holds permanents only,
    /// so its size (`Remembered$Amount`) would miss them.
    bool rememberedMayMissPlayers = false;
    /// EXCESS-DAMAGE: SVars an earlier link computes and stores (ExcessSVar$), so later links may read them as
    /// amounts. The value is a placeholder; only its presence matters at check time.
    QMap<QString, QString> producedSvars;
};

/// T5b: whether the cards @p ability remembers are planned as the cards themselves, so a later guard can read them
/// wherever they are (RememberedCards in game/effect_handler.h). Only the remember forms whose handler plans the
/// card list are listed, mirroring the server: a move, dig, mill, reveal, destroy, sacrifice, discard, draw, choose or
/// counter of cards, a PutCounter's RememberPut, a Goad's RememberGoaded, an AddOrRemoveCounter's
/// RememberRemovedCards, a Surveil's RememberMoved/RememberKept, a Phases' RememberAffected/RememberValids and an
/// AlterAttribute's RememberAltered. Everything else stays manual: Token remembers
/// the token groups it makes (they only exist once the plan runs), RememberRemoved/RememberAmount remember a number,
/// MakeCard's RememberMade has no card yet, and RememberObjects on an Effect belongs to that effect's own static,
/// not to this chain.
static bool plansRememberedCards(const ScriptAbility &ability)
{
    static const QSet<QString> planned = {QStringLiteral("RememberAffected"),
                                          QStringLiteral("RememberAllObjects"),
                                          QStringLiteral("RememberAltered"),
                                          QStringLiteral("RememberChanged"),
                                          QStringLiteral("RememberChosen"),
                                          QStringLiteral("RememberControlled"),
                                          QStringLiteral("RememberCountered"),
                                          QStringLiteral("RememberCounteredSA"),
                                          QStringLiteral("RememberDestroyed"),
                                          QStringLiteral("RememberDiscarded"),
                                          QStringLiteral("RememberDrawn"),
                                          QStringLiteral("RememberExchanged"),
                                          QStringLiteral("RememberForCounter"),
                                          QStringLiteral("RememberFound"),
                                          QStringLiteral("RememberGoaded"),
                                          QStringLiteral("RememberKept"),
                                          QStringLiteral("RememberLKI"),
                                          QStringLiteral("RememberMilled"),
                                          QStringLiteral("RememberMoved"),
                                          QStringLiteral("RememberMovedToZone"),
                                          QStringLiteral("RememberPeeked"),
                                          QStringLiteral("RememberPumped"),
                                          QStringLiteral("RememberPut"),
                                          QStringLiteral("RememberRemovedCards"),
                                          QStringLiteral("RememberRemovedFromCombat"),
                                          QStringLiteral("RememberRevealed"),
                                          QStringLiteral("RememberSplicedOntoCounteredSpell"),
                                          QStringLiteral("RememberSacrificed"),
                                          QStringLiteral("RememberTargets"),
                                          QStringLiteral("RememberValids")};
    bool remembers = false;
    for (const auto &[key, value] : ability.params) {
        if (!key.startsWith(QLatin1String("Remember")) || value.trimmed() == QLatin1String("False")) {
            continue;
        }
        remembers = true;
        if (!planned.contains(key)) {
            return false;
        }
        // ChooseNumber remembers a number and ChoosePlayer a player: not the cards `Defined$ Remembered` reads.
        if (key == QLatin1String("RememberChosen") &&
            (ability.api == QLatin1String("ChooseNumber") || ability.api == QLatin1String("ChoosePlayer"))) {
            return false;
        }
    }
    return remembers;
}

/// IMPRINT-GATE: whether @p ability imprints the cards it handles (`Imprint$ True` / `ImprintCards$`), so a later
/// `ConditionDefined$ Imprinted` gate reads a set the plan keeps. Read here and in the chain walk, one place.
static bool plansImprintedCards(const ScriptAbility &ability)
{
    for (const auto &[key, value] : ability.params) {
        if (key.startsWith(QLatin1String("Imprint")) && !value.trimmed().isEmpty() &&
            value.trimmed() != QLatin1String("False")) {
            return true;
        }
    }
    return false;
}

/// DR2g: whether a DealDamage / DamageAll link can damage a player (its list of damaged permanents then omits them).
static bool damageMayHitPlayers(const ScriptAbility &ability)
{
    if (ability.api == QLatin1String("DamageAll")) {
        return ability.has(QStringLiteral("ValidPlayers"));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        for (const QString &word : ability.param(QStringLiteral("ValidTgts")).split(QLatin1Char(','))) {
            const QString w = word.trimmed();
            if (!(w.startsWith(QLatin1String("Creature")) || w.startsWith(QLatin1String("Planeswalker")) ||
                  w.startsWith(QLatin1String("Battle")) || w.startsWith(QLatin1String("Permanent")) ||
                  w.startsWith(QLatin1String("Card")))) {
                return true;
            }
        }
        return false;
    }
    using Kind = DefinedSpec::Kind;
    const Kind kind = DefinedSpec::parse(ability.param(QStringLiteral("Defined"))).kind;
    return kind != Kind::Self && kind != Kind::Enchanted && kind != Kind::Equipped && kind != Kind::Remembered &&
           kind != Kind::Triggered && kind != Kind::TriggeredAttacker && kind != Kind::TriggeredBlocker &&
           kind != Kind::TriggeredTarget;
}

/// An "as it enters, choose a player" line keeps the player on the permanent, so the card's later abilities read
/// `Defined$ ChosenPlayer` without an earlier ChoosePlayer link of their own chain.
static bool entersChoosingPlayer(const CardFace &face)
{
    const EtbChooseSpec spec = EtbChooseSpec::parse(face);
    return spec.present && spec.playerChoice && spec.unsupported.isEmpty();
}

/// The face's permanent names a number as it enters and nothing else on it picks another, so `Count$ChosenNumber`
/// (and `cmcEQChosen`) on it means the number the permanent kept.
static bool entersChoosingNumber(const CardFace &face)
{
    const EtbChooseSpec spec = EtbChooseSpec::parse(face); // refuses a second ChooseNumber on the face
    return spec.isReadable() && spec.numberChoice;
}

/// COST-PAID-LKI: the server records the facts of the cards a spell or activated ability's cost sacrifices or
/// discards when the cost has exactly one Sac/Discard/Return part of @p kind and the pick reader accepts it
/// (server_mana.cpp, abilityPicked). An `<X/...>` amount is read like a one-card pick for the selector check: the
/// payment fixes or counts X itself.
static bool costRecordsPick(const ScriptAbility &ability, const QString &kind)
{
    if ((ability.kind != QLatin1String("AB") && ability.kind != QLatin1String("SP")) ||
        !ability.has(QStringLiteral("Cost"))) {
        return false;
    }
    int picks = 0;
    const CostPart *named = nullptr;
    const Cost cost = Cost::parse(ability.param(QStringLiteral("Cost")).trimmed());
    for (const CostPart &part : cost.parts) {
        if (part.kind == QLatin1String("Sac") || part.kind == QLatin1String("Discard") ||
            part.kind == QLatin1String("Return")) {
            ++picks;
            named = part.kind == kind ? &part : nullptr;
        }
    }
    if (picks != 1 || !named) {
        return false;
    }
    CostPart readable = *named;
    if (readable.amountIsX) {
        readable.amountText = QStringLiteral("1");
    }
    // A `;` in a pick selector is Forge's "or" (Hellish Sideswipe's `Sac<1/Artifact;Creature>`): every kind must be
    // readable, as the server's pick loop requires.
    const QStringList alternatives = readable.selector.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    if (alternatives.size() > 1) {
        for (const QString &alternative : alternatives) {
            CostPart one = readable;
            one.selector = alternative.trimmed();
            AltCostPick pick;
            QStringList why;
            if (!AltCostPick::fromAbilityCostPart(one, pick, why) || !why.isEmpty()) {
                return false;
            }
        }
        return true;
    }
    AltCostPick pick;
    QStringList why;
    return AltCostPick::fromAbilityCostPart(readable, pick, why);
}

static bool costRecordsSacrifice(const ScriptAbility &ability)
{
    return costRecordsPick(ability, QStringLiteral("Sac"));
}

/// SAC-X-SELF: an activated ability whose cost is `Sac<1/CARDNAME>` and one `Sac<X/Valid>` (any number of matching
/// permanents) with `SVar:X:Count$xPaid`, and nothing else the server pick path would count: it sacrifices the source
/// with the picked permanents and records them all (server_mana.cpp, sacSelfToo).
static bool costRecordsSacrificeWithSelf(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    if (ability.kind != QLatin1String("AB") || !ability.has(QStringLiteral("Cost")) ||
        svars.value(QStringLiteral("X")).trimmed() != QLatin1String("Count$xPaid")) {
        return false;
    }
    const Cost cost = Cost::parse(ability.param(QStringLiteral("Cost")).trimmed());
    if (cost.mana.xCount() != 0) {
        return false;
    }
    bool self = false;
    const CostPart *xPart = nullptr;
    for (const CostPart &part : cost.parts) {
        if (part.kind == QLatin1String("Discard") || part.kind == QLatin1String("Return") ||
            part.kind == QLatin1String("ExileFromGrave") || part.kind == QLatin1String("ExileFromHand") ||
            part.kind == QLatin1String("tapXType") || part.kind == QLatin1String("Unattach") ||
            part.kind == QLatin1String("Reveal") || part.kind == QLatin1String("Behold")) {
            return false;
        }
        if (part.kind != QLatin1String("Sac")) {
            continue;
        }
        if (part.amountText.trimmed() == QLatin1String("1") && part.selector.trimmed() == QLatin1String("CARDNAME")) {
            if (self) {
                return false;
            }
            self = true;
        } else if (part.amountText.trimmed() == QLatin1String("X")) {
            if (xPart) {
                return false;
            }
            xPart = &part;
        } else {
            return false;
        }
    }
    if (!self || !xPart || xPart->selector.contains(QLatin1Char(';'))) {
        return false;
    }
    CostPart one = *xPart;
    one.amountText = QStringLiteral("1");
    AltCostPick pick;
    QStringList why;
    return AltCostPick::fromAbilityCostPart(one, pick, why) && why.isEmpty() && !pick.self && !pick.originalHost;
}

static bool costRecordsReturn(const ScriptAbility &ability)
{
    return costRecordsPick(ability, QStringLiteral("Return"));
}

static bool costRecordsDiscard(const ScriptAbility &ability)
{
    return costRecordsPick(ability, QStringLiteral("Discard"));
}

/// COST-PAID-LKI: the cost has exactly one `tapXType` part and no other pick, and the pick reader accepts it, so the
/// server records the facts of the permanents it tapped (`ConditionDefined$ Tapped`).
static bool costRecordsTap(const ScriptAbility &ability)
{
    if ((ability.kind != QLatin1String("AB") && ability.kind != QLatin1String("SP")) ||
        !ability.has(QStringLiteral("Cost"))) {
        return false;
    }
    const CostPart *named = nullptr;
    int taps = 0;
    const Cost cost = Cost::parse(ability.param(QStringLiteral("Cost")).trimmed());
    for (const CostPart &part : cost.parts) {
        if (part.kind == QLatin1String("Sac") || part.kind == QLatin1String("Discard") ||
            part.kind == QLatin1String("Return")) {
            return false;
        }
        if (part.kind == QLatin1String("tapXType")) {
            ++taps;
            named = &part;
        }
    }
    if (taps != 1 || !named) {
        return false;
    }
    CostPart readable = *named;
    if (readable.amountIsX) {
        readable.amountText = QStringLiteral("1");
    }
    AltCostPick pick;
    QStringList why;
    return AltCostPick::fromAbilityCostPart(readable, pick, why) && why.isEmpty() && pick.kind == AltCostPick::Tap;
}

/// Whether @p body reads the cards a RememberDrawn draw planned: the count reader takes these forms from the
/// remembered list itself (`Remembered$<property>`: the amount, a mana value, a power, a filtered count;
/// `Count$RememberedSize`; a player count over remembered cards and their controllers). A form that mixes the list
/// with another zone (`Count$ValidHand Card.OwnedBy Player.IsRemembered`) is not one of them and stays refused.
static bool readsPlannedRemembered(const QString &body)
{
    const QString text = body.trimmed();
    return text.startsWith(QLatin1String("Remembered$")) || text.startsWith(QLatin1String("Count$RememberedSize")) ||
           text == QLatin1String("PlayerCountOpponents$HasPropertyIsRememberedOrController");
}

/// DRAW-REMEMBER: the drawn cards are still in the library while the rest of the chain is planned, and the later
/// library predictions don't see this draw. So only links that read the drawn cards through the remembered list may
/// follow, or a hand ChangeZone gated on nothing being drawn (the hand is then as the planner saw it).
static bool drawRememberChainSupported(const CardFace &face, const ScriptAbility &draw)
{
    const QString how = draw.param(QStringLiteral("RememberDrawn")).trimmed();
    if (how != QLatin1String("True") && how != QLatin1String("AllReplaced")) {
        return false;
    }
    // ImmediateTrigger runs after the chain and carries the remembered cards; RepeatEach walks the remembered
    // cards themselves (its repeat subchain is vetted by its own check).
    static const QSet<QString> followers = {
        "Cleanup",    "Nothing", "PutCounter", "PutCounterAll", "RemoveCounter",    "GainLife",  "LoseLife",
        "DealDamage", "Pump",    "Draw",       "Discard",       "ImmediateTrigger", "RepeatEach"};
    // The draw targets a player (Laquatus's Creativity): the discarder `Defined$ Targeted` is that same player,
    // and the server reads the target when the step runs.
    const TargetSpec drawTarget = draw.has(QStringLiteral("ValidTgts"))
                                      ? TargetSpec::parse(draw.param(QStringLiteral("ValidTgts")))
                                      : TargetSpec();
    const bool drawsToTarget = draw.has(QStringLiteral("ValidTgts")) && drawTarget.isSupported() &&
                               drawTarget.players != TargetSpec::None && !drawTarget.hasCards;
    QString next = draw.param(QStringLiteral("SubAbility")).trimmed();
    for (int hops = 0; hops < 16 && !next.isEmpty(); ++hops) {
        const ScriptAbility link = ScriptAbility::parse(face.svars.value(next));
        const bool ifNoneDrawn =
            link.api == QLatin1String("ChangeZone") &&
            link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Hand") &&
            link.param(QStringLiteral("ConditionDefined")).trimmed() == QLatin1String("Remembered") &&
            link.param(QStringLiteral("ConditionCompare")).trimmed() == QLatin1String("EQ0");
        // A later draw may remember too: the server takes its cards from under the ones already planned, and its own
        // chain is checked by this function again. Which draws get replaced is board state: the server leaves a draw
        // by hand only when a replacement body may have changed that player's library earlier.
        if (!link.isValid() || !(followers.contains(link.api) || ifNoneDrawn) ||
            (link.has(QStringLiteral("RememberDrawn")) && link.api != QLatin1String("Draw"))) {
            return false;
        }
        // S4c2: the drawer discards (of the drawn cards, or as many as were drawn). The server asks the pick against
        // the hand as the draw leaves it; a `Mode$ Defined` discard of exactly the drawn cards (`DefinedCards$
        // Remembered`) discards them with nobody asked. A `Mode$ TgtChoose` discard is of the drawer: `Defined$ You`
        // when nothing was targeted, `Defined$ Targeted` when the draw itself targeted the player who draws.
        // Every other Discard mode or discarder stays manual.
        const bool discardsDrawn =
            link.api == QLatin1String("Discard") && discardModeIs(link, "Defined") &&
            link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("You") &&
            link.param(QStringLiteral("DefinedCards")).trimmed() == QLatin1String("Remembered") &&
            !link.has(QStringLiteral("NumCards"));
        const QString discarder = link.param(QStringLiteral("Defined")).trimmed();
        if (link.api == QLatin1String("Discard") && !discardsDrawn &&
            (!discardModeIs(link, "TgtChoose") ||
             (discarder != QLatin1String("You") && !(drawsToTarget && discarder == QLatin1String("Targeted"))))) {
            return false;
        }
        for (const auto &[key, value] : link.params) {
            const QString text = value.trimmed();
            if (key == QLatin1String("ClearRemembered") || key == QLatin1String("SubAbility") ||
                key == QLatin1String("RememberDrawn") || key.endsWith(QLatin1String("Description"))) {
                continue;
            }
            if (link.api == QLatin1String("Discard") && key == QLatin1String("DiscardValid") &&
                text == QLatin1String("Card.IsRemembered")) {
                continue;
            }
            if (link.api == QLatin1String("Discard") && key == QLatin1String("DefinedCards") &&
                text == QLatin1String("Remembered")) {
                continue; // the drawn cards themselves (discardsDrawn)
            }
            if (link.api == QLatin1String("RepeatEach") && key == QLatin1String("RepeatCards") &&
                text == QLatin1String("Card.IsRemembered")) {
                continue;
            }
            // A pass over players (Truce: each player gains life for the cards they did not draw) frames its player as
            // the remembered one beside the drawn cards; the pass and its repeated subchain are vetted by RepeatEach's
            // own check, which reads the drawn cards through the remembered list.
            if (link.api == QLatin1String("RepeatEach") && link.has(QStringLiteral("RepeatPlayers")) &&
                (key == QLatin1String("RepeatPlayers") || key == QLatin1String("RepeatSubAbility"))) {
                continue;
            }
            // A gate on the drawn cards: the guard is read when the step runs, while the cards are in the hand, so
            // any card filter it names is known then.
            if (key == QLatin1String("ConditionDefined") && text == QLatin1String("Remembered") &&
                link.param(QStringLiteral("ConditionPresent")).trimmed().startsWith(QLatin1String("Card"))) {
                continue;
            }
            if (link.api == QLatin1String("GainLife") && key == QLatin1String("Defined") &&
                text == QLatin1String("RememberedController")) {
                continue;
            }
            const QString body = face.svars.value(text, text).trimmed();
            if (body.contains(QLatin1String("Remember")) && !readsPlannedRemembered(body)) {
                return false;
            }
        }
        next = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    return true;
}

/// Whether the `ValidTgts$` of @p ability lets a player be chosen (`Player`, `Opponent`, `Any`, `Creature,Player`).
bool mayTargetPlayer(const ScriptAbility &ability)
{
    return TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")), true).players != TargetSpec::None;
}

/// t8-796a: notes who picked the number of a single-chooser ChooseNumber link, for a later late unless.
void noteNumberChooser(ChainFlow &flow, const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    if (ability.api != QLatin1String("ChooseNumber")) {
        return;
    }
    const ChooseNumberSpec number = ChooseNumberSpec::parse(ability, svars);
    // A bound that reads the game (Plunge into Darkness: Max$ the life total) may depend on an earlier link of the
    // chain (Entwine's life gain) that a late-unless chain, which is never paused at, has not applied when the
    // number is asked (CR 608.2c), so only literal bounds are run late. Two computed bounds are safe: the energy
    // count (the plan overlays the energy an earlier link gave, t8-796b) and the amount of the trigger event, which
    // is fixed before any link runs. Any other SVar stays refused.
    static const QRegularExpression literal(QStringLiteral("^-?\\d+$"));
    for (const QString &key : {QStringLiteral("Min"), QStringLiteral("Max")}) {
        if (!ability.has(key)) {
            continue;
        }
        const QString text = ability.param(key).trimmed();
        if (literal.match(text).hasMatch()) {
            continue;
        }
        const QString body = svars && svars->contains(text) ? svars->value(text).trimmed() : text;
        const bool energy = body == QLatin1String("Count$YourCountersEnergy");
        const bool lifeAmount = body == QLatin1String("TriggerCount$LifeAmount") && flow.triggerLifeAmount;
        if (!energy && !lifeAmount) {
            return;
        }
    }
    if (number.reasons.isEmpty() && !number.group && !number.random && !number.chooserRemembered &&
        number.chooserId < 0) {
        flow.numberChooser = number.chooserDefined.isEmpty() ? QStringLiteral("You") : number.chooserDefined;
    }
}

/// The flow a branch spliced in after @p ability sees: it runs once the link, and the target it took, have been
/// planned, so `ParentTarget` inside it names that target like the link's own SubAbility$ does.
ChainFlow flowAfterLink(ChainFlow base, const ScriptAbility &ability)
{
    if (ability.has(QStringLiteral("ValidTgts"))) {
        base.parentTargets = true;
        base.parentLoneTarget = !mayTakeSeveralTargets(ability);
        base.parentMayTargetPlayer = mayTargetPlayer(ability);
        base.parentRadiant = ability.param(QStringLiteral("Radiance")).trimmed() == QLatin1String("True");
    }
    // MEMORY-PRODUCERS: a link whose spliced branch runs on the objects it produced. TwoPiles hands each pile to
    // its ChosenPile$ / UnchosenPile$ branch as the branch's Remembered set (the server writes it the same way), and
    // a Vote over cards (VoteCard$) remembers the cards with the most votes for VoteSubAbility$.
    if (ability.api == QLatin1String("TwoPiles") ||
        (ability.api == QLatin1String("Vote") && ability.has(QStringLiteral("VoteCard")))) {
        base.remembers = true;
        base.votedObjects = ability.param(QStringLiteral("RememberVotedObjects")).trimmed() == QLatin1String("True");
    }
    // EFFECT-REMEMBERS-WHAT-IT-MOVED: a Clash with RememberClasher$ hands the opposing clasher to its branch as a
    // remembered player (minigame_expand.h).
    if (ability.api == QLatin1String("Clash") &&
        ability.param(QStringLiteral("RememberClasher")).trimmed() == QLatin1String("True")) {
        base.remembersPlayers = true;
    }
    // FOREACH-OPPONENT: a FlipCoin with ForEachPlayer$ Opponent leaves the opponents who lost their flip remembered for
    // its Lose branch (dice_handler / server_card_effects).
    if (ability.api == QLatin1String("FlipCoin") && ability.has(QStringLiteral("ForEachPlayer"))) {
        base.remembersPlayers = true;
    }
    // BID-LIFE: the high bidder is the remembered player of the BidSubAbility$ chain (bid_life_expand.h).
    if (ability.api == QLatin1String("BidLife")) {
        base.remembersPlayers = true;
    }
    // SECRET-NUMBERS: RememberHighest$ leaves the highest choosers remembered (secret_number_expand.h).
    if (ability.api == QLatin1String("ChooseNumber") && ChooseNumberSpec::parse(ability).group &&
        ability.param(QStringLiteral("RememberHighest")).trimmed() == QLatin1String("True")) {
        base.remembersPlayers = true;
    }
    return base;
}

/// True when @p ability and every link after it run straight through, so the resolver may pause before @p ability
/// (pausableChain in server_card_effects.cpp, which reads the whole chain).
static bool runsStraight(const CardFace &face, const ScriptAbility &ability)
{
    ScriptAbility link = ability;
    for (int depth = 0; depth < 16; ++depth) {
        if (!link.isValid()) {
            return false;
        }
        const QString sub = link.param(QStringLiteral("SubAbility")).trimmed();
        // T8-817: the resolver's pausableChain lets a link that isn't plain stand when only Cleanup links follow it (a
        // Dig's Effect that stamps the count of the cards it exiled, then the Cleanup).
        if (!plainBeforePause(link.api)) {
            int cleanups = 0;
            for (QString key = sub; !key.isEmpty();) {
                if (++cleanups > 16) {
                    return false; // a Cleanup chain that loops back on itself
                }
                const ScriptAbility after = ScriptAbility::parse(face.svars.value(key));
                if (!after.isValid() || after.api != QLatin1String("Cleanup")) {
                    return false;
                }
                key = after.param(QStringLiteral("SubAbility")).trimmed();
            }
            return true;
        }
        if (sub.isEmpty()) {
            return true;
        }
        link = ScriptAbility::parse(face.svars.value(sub));
    }
    return false;
}

/// #2900: whether every link after @p ability but the last runs straight through, as pausableChain wants.
static bool tailRunsStraight(const CardFace &face, const ScriptAbility &ability)
{
    QString key = ability.param(QStringLiteral("SubAbility")).trimmed();
    for (int depth = 0; depth < 16 && !key.isEmpty(); ++depth) {
        const ScriptAbility link = ScriptAbility::parse(face.svars.value(key));
        key = link.param(QStringLiteral("SubAbility")).trimmed();
        if (!key.isEmpty() && !plainBeforePause(link.api) && !isOptionalRepeat(link)) {
            return false;
        }
    }
    return true;
}

/// t8-777: whether the `ReturnAbility$` chain at SVar @p name runs as the trigger a returned card raises: it reads that
/// card (TriggeredCard and kin) and picks no target. A missing SVar is refused by the parameter check.
bool returnAbilityRuns(const CardFace &face, const QString &name)
{
    if (!face.svars.contains(name)) {
        return true;
    }
    QSet<QString> seen;
    for (QString link = name; !link.isEmpty() && !seen.contains(link);) {
        seen.insert(link);
        const ScriptAbility ability = ScriptAbility::parse(face.svars.value(link));
        if (!ability.isValid() || ability.has(QStringLiteral("ValidTgts"))) {
            return false;
        }
        link = ability.param(QStringLiteral("SubAbility")).trimmed();
    }
    TriggerScope scope;
    scope.hasTriggeredCard = true;
    scope.hasTriggeredNewCard = true;
    return checkAbilityChain(face, ScriptAbility::parse(face.svars.value(name)), scope).isEmpty();
}

namespace
{
/// Support-only manual reasons for one link: a granted keyword whose trigger, permission or cost the server does not
/// run from the granted copy. Kept out of checkAbilityLink so the link still resolves and grants its other keywords.
void appendLinkManualReasons(const ScriptAbility &ability, const QMap<QString, QString> &svars, QStringList &out)
{
    if (!ability.isValid()) {
        return;
    }
    const auto add = [&out](const QString &why) {
        if (!why.isEmpty() && !out.contains(why)) {
            out.append(why);
        }
    };
    if (ability.api == QLatin1String("Pump") || ability.api == QLatin1String("PumpAll")) {
        if (ability.has(QStringLiteral("KW"))) {
            QStringList unsupported;
            for (const QString &keyword : pumpKeywords(ability.param(QStringLiteral("KW")), &unsupported)) {
                add(pumpKeywordManualReason(ability, keyword));
            }
        }
        if (ability.has(QStringLiteral("KWChoice"))) {
            QStringList unsupported;
            const QString replaced =
                QString(ability.param(QStringLiteral("KWChoice"))).replace(QLatin1Char(','), QLatin1Char('&'));
            for (const QString &keyword : pumpKeywords(replaced, &unsupported)) {
                add(pumpKeywordManualReason(ability, keyword));
            }
        }
    } else if (ability.api == QLatin1String("Animate") || ability.api == QLatin1String("AnimateAll")) {
        const AnimateSpec spec = AnimateSpec::parse(ability, svars);
        for (const QString &why : spec.manualReasons) {
            add(why);
        }
    } else if (ability.api == QLatin1String("Effect")) {
        const EffectStaticSpec spec = EffectStaticSpec::parse(ability, svars);
        for (const QString &why : spec.manualReasons) {
            add(why);
        }
    }
}
} // namespace

/// Checks one ability and everything it chains into through SubAbility$. @p targeted counts the
/// links with targets; arrows can only supply one.
void checkChain(const CardFace &face,
                const ScriptAbility &ability,
                QStringList &reasons,
                int &targeted,
                bool &playerChosen,
                ChainFlow &flow,
                int depth = 0,
                const TriggerScope &triggerScope = {},
                QStringList *manualReasons = nullptr)
{
    if (depth > 16) {
        reasons.append(QStringLiteral("chain:too-deep"));
        return;
    }
    // What the earlier links remembered, before this link's own Remember* keys are read below.
    const bool earlierRemembersCards = flow.remembersCards || (flow.remembers && !flow.remembersPlayers);
    const bool earlierRemembersPlayers = flow.remembersPlayers;
    if (!ability.isValid()) {
        reasons.append(QStringLiteral("unparsed"));
        return;
    }
    // EXCESS-DAMAGE: the SVars earlier links of this chain store (ExcessSVar$) are readable by this one.
    QMap<QString, QString> chainSvars = face.svars;
    for (auto it = flow.producedSvars.cbegin(); it != flow.producedSvars.cend(); ++it) {
        chainSvars.insert(it.key(), it.value());
    }
    if (manualReasons) {
        appendLinkManualReasons(ability, chainSvars, *manualReasons);
    }
    const UnlessSpec memoryUnless = UnlessSpec::parse(ability, &chainSvars);
    QStringList linkReasons =
        checkAbilityLinkInChain(ability, playerChosen, &chainSvars, triggerScope, targeted > 0,
                                flow.parentTargets && flow.parentLoneTarget, flow.numberChooser, false,
                                flow.remembers || flow.imprints || flow.choseCard ||
                                    (memoryUnless.readsEarlierMemory && readsStoredMemory(face)));
    if (ability.api == QLatin1String("Clone") && flow.targetMoved) {
        const QString copied = ability.param(QStringLiteral("Defined")).trimmed();
        if (copied == QLatin1String("Targeted") || copied == QLatin1String("ParentTarget")) {
            // Absorb Identity: the copy step can't read a target an earlier link takes off the battlefield.
            linkReasons.append(QStringLiteral("defined:Clone.%1-moved").arg(copied));
        }
    }
    // T8-RADIANCE: a link with no target of its own reads the parent's already-spread set, so it is only read under a
    // parent that carries Radiance$ True too (spreading again from the spread set would reach too far).
    if (!ability.has(QStringLiteral("ValidTgts")) && ability.has(QStringLiteral("Radiance")) && !flow.parentRadiant &&
        !linkReasons.contains(QStringLiteral("param:%1.Radiance").arg(ability.api))) {
        linkReasons.append(QStringLiteral("param:%1.Radiance").arg(ability.api));
    }
    // CHOSEN-COLOR: an earlier ChooseColor link hands its colour to the links after it, so a Protection reading
    // `Gains$ ChosenColor` is automated there (the handler reads the colour the choice stored on the spell).
    if (flow.choseColor && ability.api == QLatin1String("Protection") &&
        ability.param(QStringLiteral("Gains")).trimmed() == QLatin1String("ChosenColor")) {
        linkReasons.removeAll(QStringLiteral("param:Protection.Gains"));
    }
    // EFFECT-REMEMBERS-WHAT-IT-MOVED: `NewController$ Remembered` names the player an earlier link of this chain
    // remembered (a Clash's RememberClasher$); the defined resolver reads that set at resolve.
    // `NewController$ RememberedController` names the controller of the cards an earlier link remembered; without
    // such a producer (or the source permanent's stored memory) there is nobody to name, and the resolve would refuse.
    if (ability.api == QLatin1String("GainControl") || ability.api == QLatin1String("GainControlVariant")) {
        const QString newController = ability.param(QStringLiteral("NewController")).trimmed();
        if (newController == QLatin1String("Remembered")) {
            // A remembered player must come from an earlier link of this chain (control_spec reads the word).
            linkReasons.removeAll(QStringLiteral("newController:Remembered"));
            if (!flow.remembersPlayers) {
                linkReasons.append(QStringLiteral("newController:Remembered"));
            }
        } else if (PlayerSpec::parse(newController).kind == PlayerSpec::Kind::RememberedController && !flow.remembers &&
                   !readsStoredMemory(face)) {
            linkReasons.append(QStringLiteral("newController:RememberedController"));
        }
    }
    // CHOOSER-HAND: `Count$ValidHand Card.OwnedBy Player.IsRemembered` in a chain counts the remembered player's hand,
    // but no chooser is exposed as remembered when the amount is read (Sycorax Commander's damage option), so the
    // server would have to guess a hand. It stays manual.
    for (const auto &param : ability.params) {
        const QString body = chainSvars.value(param.second.trimmed());
        if (body.contains(QLatin1String("Count$ValidHand Card.OwnedBy Player.IsRemembered"))) {
            linkReasons.append(QStringLiteral("count:ValidHand.Player.IsRemembered"));
            break;
        }
    }
    // AFLIFELOST: only a GainLife `LifeAmount$` after a LoseLife link of the chain reads the life that link took (the
    // GainLife handler fills it in); any other reader has nothing recorded and stays manual.
    {
        bool readsLifeLost = false;
        for (const auto &param : ability.params) {
            const QString text = param.second.trimmed();
            const QString body = chainSvars.contains(text) ? chainSvars.value(text) : text;
            readsLifeLost = readsLifeLost || (body.contains(QLatin1String("AFLifeLost")) &&
                                              CountExpr::parseAmount(body, chainSvars).usesLifeLost());
        }
        const bool gainReads =
            ability.api == QLatin1String("GainLife") && flow.lostLifePlanned &&
            CountExpr::parseAmount(ability.param(QStringLiteral("LifeAmount")).trimmed(), chainSvars).usesLifeLost();
        if (readsLifeLost && !gainReads) {
            linkReasons.append(QStringLiteral("count:AFLifeLost"));
        }
    }
    if ((isOptionalRepeat(ability) || passAsks(ability, face.svars)) &&
        (!flow.plain || !tailRunsStraight(face, ability))) {
        // #2900: "you may repeat this process" is decided on what the last pass did, and the resolver only pauses to
        // ask in a chain that runs straight through (Dance with Calamity's loop is inside a choice).
        linkReasons.append(QStringLiteral("repeat:optional-no-pause"));
    }
    reasons.append(linkReasons);
    if (ability.api == QLatin1String("Draw") && ability.has(QStringLiteral("RememberDrawn")) &&
        ((flow.changedBesidesRememberedDraws && !flow.branchRoot) || !drawRememberChainSupported(face, ability))) {
        reasons.append(QStringLiteral("param:Draw.RememberDrawn"));
    }
    // DRAW-UPTO: `Upto$ True` lets each drawer pick 0..NumCards (the resolver asks them; the RememberDrawn planner asks
    // the same question and remembers what was drawn). An abstainer draw is planned by another handler that draws the
    // full amount.
    if (ability.api == QLatin1String("Draw") && ability.has(QStringLiteral("Upto")) &&
        (ability.param(QStringLiteral("Upto")).trimmed() != QLatin1String("True") ||
         ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("OppNonRememberedOwner"))) {
        reasons.append(QStringLiteral("param:Draw.Upto"));
    }
    // DRAW-MANA-RESTRICTION: `ManaRestriction$ ChosenColor` limits the mana that pays the activation to the colour the
    // source chose (the payer reads it). Only an activated ability has a payment to restrict.
    if (ability.api == QLatin1String("Draw") && ability.has(QStringLiteral("ManaRestriction")) &&
        (ability.kind != QLatin1String("AB") ||
         ability.param(QStringLiteral("ManaRestriction")).trimmed() != QLatin1String("ChosenColor"))) {
        reasons.append(QStringLiteral("param:Draw.ManaRestriction"));
    }
    // Whether this link's gate can only be read after the earlier links ran (it reads what one of them may
    // change): the resolver then needs a guard, which refuses an asking link, so an Optional$ one stays manual.
    bool gateNeedsGuard = false;
    {
        // CONDITION-GATE: the gate is measured when the link is planned, before the earlier links have run.
        // MADE-CARD-ATTACKING: "the made card is still yours" gate of the ChangeCombatants after a MakeCard holds by
        // construction (the card is conjured under the caster's control); the server does not read it.
        const ScriptAbility ungifted = changeCombatantsAfterMadeCard(ability, face.svars) ? LinkGate::without(ability)
                                       : giftGateOf(ability) != GiftGate::None            ? withoutGiftGate(ability)
                                                                                          : ability;
        const LinkGate gate = LinkGate::parse(ungifted);
        if (gate.present) {
            // F1-2: the gate stands when no earlier link writes a fact it reads (link_facts.h, shared with the
            // resolver).
            // T8-643: a gate on the chain's target behind the Destroy of that target is measured when the link is
            // planned, before the Destroy runs: the target is read as it was (CR 608.2h). That stands when the
            // Destroy is the only link that chooses targets and nothing else written disturbs the gate. The server
            // refuses a target that holds a regeneration shield (it would stay, changed).
            const bool destroyedTargetGate =
                !gate.onBattlefield && gate.defined.kind == DefinedSpec::Targeted && !flow.paused &&
                !gate.parentTarget && !ability.has(QStringLiteral("ValidTgts")) && flow.targetDestroys == 1 &&
                flow.writes.targetLinks == 1 && !linkfacts::conflicts(gate.reads, flow.writesBesideDestroy);
            // A gate on the chosen card reads the moves of it that an earlier link recorded as it was planned.
            const bool readsRecordedMoves = flow.chosenMoved && readsChosenMoves(ungifted);
            // A gate on the cards an earlier link remembered is not disturbed by a look (PeekAndReveal, ChooseCard):
            // the looked-at card stays in the library (CR 701.20), so it reads the same when the link is planned.
            const bool readsLookedMemory = !gate.onBattlefield && gate.defined.kind == DefinedSpec::Remembered &&
                                           !gate.parentTarget && !flow.chosenMoved;
            // t8-1039: the links after a move the resolver pauses before are planned once the links ahead of it have
            // run, so their gates read the board that move and the links after it leave (flow.writesSinceAskedMove).
            const linkfacts::Writes &gateWrites = flow.afterAskedMove ? flow.writesSinceAskedMove : flow.writes;
            const bool disturbed =
                !destroyedTargetGate &&
                linkfacts::conflicts(gate.reads, (readsRecordedMoves || readsLookedMemory) ? flow.writesBesideChosenMove
                                                                                           : gateWrites);
            const bool afterBoard = disturbed && !flow.board.isEmpty() &&
                                    (gate.reads.facts.bits & (linkfacts::Members | linkfacts::Control)) != 0;
            const bool xMayChange = gate.selector.usesX() && !flow.earlier.isEmpty() &&
                                    !LinkGate::xStableAfter(face.svars.value(gate.selector.xVar),
                                                            flow.earlierNotMove.isEmpty(), gateWrites);
            gateNeedsGuard = disturbed || xMayChange;
            const bool remembered = !gate.onBattlefield && gate.defined.needsRemembered();
            // H6/T5b: a gate on the cards an earlier link remembered: the guard reads the planned set when the step
            // is reached (RememberedCards in game/effect_handler.h), so any producer that plans its cards works;
            // only a set that may still be pending (Token's groups) keeps the gate manual.
            const bool rememberedGate = remembered && gate.defined.kind == DefinedSpec::Remembered &&
                                        !gate.parentTarget && flow.rememberedPlanned && !flow.rememberedPending;
            // IMPRINT-GATE: the same for a gate on the cards an earlier link imprinted: the guard reads the
            // imprinted set (the source's plus the plan's) when the step is reached.
            const bool imprinted = !gate.onBattlefield && gate.defined.kind == DefinedSpec::Imprinted;
            const bool imprintedGate = imprinted && flow.imprintedPlanned;
            // A targeted gate reads the card where the earlier links left it. That is only wrong when it may have
            // left the battlefield (CR 608.2h): a selector that reads what a card keeps in every zone (types,
            // colours, name, mana value) gives the same answer after a move, so the guard may re-read it.
            // A gate on the link's own target is read live: the target is chosen when this link runs, so no
            // earlier link can have moved it (a ParentTarget gate is the earlier chain's target, not this one's).
            const bool ownTargetLink = ability.has(QStringLiteral("ValidTgts")) && !gate.parentTarget;
            const bool targetMoveStable =
                !gate.onBattlefield && gate.defined.kind == DefinedSpec::Targeted &&
                linkfacts::selectorSurvivesMove(ability.param(QStringLiteral("ConditionPresent")));
            // CR 608.2h: the chain's one target has its facts recorded while the chain is planned, and the guard reads
            // that record once an earlier link has moved it (a regenerated target still stands, so it is read live).
            // Several targeting links keep the refusal.
            const bool isPausingLink = pausedPick(ungifted, &face.svars) || ability.api == QLatin1String("Scry") ||
                                       ability.api == QLatin1String("Surveil");
            // A pausing link is resumed in a later segment that carries no record, so it keeps the refusal.
            // So does any link after a pause that follows the move: its segment has no record either.
            // A link that changes the target before another moves it would leave the planned record stale: refused.
            const bool targetRecorded = !gate.parentTarget && flow.writes.targetLinks <= 1 && !isPausingLink &&
                                        !flow.pausedAfterMove && !flow.writes.alteredBeforeRemoval;
            const bool targetMovedGate = !gate.onBattlefield && gate.defined.kind == DefinedSpec::Targeted &&
                                         !targetMoveStable && !ownTargetLink && !targetRecorded &&
                                         (flow.targetMoved || flow.writes.targetLinks > 1);
            const bool pausesConditionHere = flow.plain && !flow.paused && !ability.has(QStringLiteral("Optional")) &&
                                             !remembered && !targetMovedGate && isPausingLink;
            // P1a: a pausing link's gate on the chain's target is measured when the pause is planned, before the
            // earlier links have run (the target is then as it was before it moved, CR 608.2h), and the saved link
            // carries no gate. Only the first pause of a chain does that (flow.plain); a later one stays manual. What
            // the earlier links write still refuses through `disturbed` above.
            // A link that plans its own remembered or imprinted cards hands them to the guard of the links after it
            // along SubAbility$, which run once it has: the guard then reads the set the server will have.
            const bool plansOwnRemembered = plansRememberedCards(ability);
            const bool plansOwnImprinted = plansImprintedCards(ability);
            const bool guardOk = guardedWhenReached(
                face, ability,
                ownTargetLink || ((!flow.targetMoved || targetMoveStable || targetRecorded) &&
                                  flow.writes.targetLinks <= 1 && !ability.has(QStringLiteral("ValidTgts"))),
                rememberedGate || plansOwnRemembered, imprintedGate || plansOwnImprinted,
                (flow.rememberedPlanned || plansOwnRemembered) && !flow.rememberedPending, flow.remembers);
            if ((disturbed || xMayChange) &&
                !((guardOk && (!remembered || rememberedGate) && (!imprinted || imprintedGate) && !targetMovedGate) ||
                  pausesConditionHere ||
                  // t8-1039: the resolver pauses before this move, so its gate is read on the board the earlier links
                  // left (a remembered read still needs a producer: condition:Remembered-without-producer below)
                  (asksExiledCardMove(ability) && (!remembered || flow.remembers)))) {
                // The label names the first earlier link whose own writes conflict. For a gate on the source alone,
                // a non-Token link is named only if its writes conflict with the gate; otherwise the Token is it.
                QString notTheToken;
                if (gate.reads.selfOnly) {
                    for (const ScriptAbility &earlierLink : flow.links) {
                        if (linkfacts::disturbsBesidesTokens(gate.reads, earlierLink)) {
                            notTheToken = earlierLink.api.toLower();
                            break;
                        }
                    }
                }
                reasons.append(QStringLiteral("condition:after-") + (!notTheToken.isEmpty() ? notTheToken
                                                                     : afterBoard           ? flow.board
                                                                                            : flow.earlier));
            } else if (targetMovedGate && flow.targetMoved && flow.paused && isPausingLink) {
                // A second or later pause is a resume-segment link: the server measures no gate there, so it would
                // read the moved target where it now is (CR 608.2h). It stays manual.
                reasons.append(QStringLiteral("condition:after-") + flow.earlier);
            }
            if (gate.lkiNeedsFacts && !flow.lkiRecorded) {
                reasons.append(QStringLiteral("defined:RememberedLKI"));
            }
            if (gate.sacrificed && !flow.sacRecorded && !flow.unlessSacrificed) {
                reasons.append(QStringLiteral("defined:Sacrificed"));
            }
            if (gate.returned && !flow.returnRecorded) {
                reasons.append(QStringLiteral("defined:Returned"));
            }
            if (gate.discarded && !flow.discardRecorded) {
                reasons.append(QStringLiteral("defined:Discarded"));
            }
            if (gate.tapped && !flow.tapRecorded) {
                reasons.append(QStringLiteral("defined:Tapped"));
            }
            if (!gate.onBattlefield && gate.defined.needsRemembered() && !flow.remembers && !readsStoredMemory(face)) {
                reasons.append(QStringLiteral("condition:Remembered-without-producer"));
            }
            const bool ownTarget = ability.has(QStringLiteral("ValidTgts")) && !gate.parentTarget;
            if (!gate.onBattlefield && (gate.defined.needsTarget() || gate.parentTarget) && targeted == 0 &&
                !ownTarget) {
                reasons.append(QStringLiteral("condition:Targeted-without-target"));
            }
        }
    }
    // SetState's ConditionCheckSVar$ is read when the link is planned, before the earlier links have run. It stands
    // after them only if they can't change it: a board count after tokens alone (which it sees as planned).
    if (ability.api == QLatin1String("SetState") && ability.has(QStringLiteral("ConditionCheckSVar")) &&
        !flow.earlier.isEmpty()) {
        const QString name = ability.param(QStringLiteral("ConditionCheckSVar")).trimmed();
        const QString count = chainSvars.value(name).trimmed();
        // F1-3: the resolver reads it again when the step runs, except a Remembered count (the guard is handed the
        // cards as planned).
        const bool reread = guardedWhenReached(face, ability, false, false, false, false, flow.remembers) &&
                            !count.contains(QLatin1String("Remembered"));
        // F1: a remembered list's size is fixed once its producer planned it, and no later link changes a list's
        // size (the same rule the registered gate below reads).
        const bool rememberedSizeReadable =
            (count == QLatin1String("Remembered$Amount") || count == QLatin1String("Count$RememberedSize")) &&
            flow.remembers && !flow.rememberedMayMissPlayers;
        const bool rememberedNumberReadable =
            flow.rememberedNumberPlanned && count == QLatin1String("Count$RememberedNumber");
        if (!reread && !rememberedSizeReadable && !rememberedNumberReadable &&
            !linkfacts::svarStableAfter(count, flow.writes) &&
            (!count.startsWith(QLatin1String("Count$Valid ")) || !flow.earlierNotToken.isEmpty())) {
            reasons.append(QStringLiteral("condition:after-") + flow.earlier);
        }
    }
    // REG-COND-SVAR: a registered family's ConditionCheckSVar$ is read when the link is planned, before the earlier
    // links have run. After one it stands only for counts that link can't change; Remembered counts, a computed
    // amount read after an earlier link, and Optional$ (asked before the condition is known) stay manual.
    if (hasRegisteredCondition(ability)) {
        const auto textOf = [&](const QString &name) { return chainSvars.value(name, name).trimmed(); };
        const QString count = textOf(ability.param(QStringLiteral("ConditionCheckSVar")).trimmed());
        // Both compares test the same checked SVar; each may name its own operand.
        QStringList operands;
        for (const char *key : {"ConditionSVarCompare", "OrOtherConditionSVarCompare"}) {
            ConditionCompare cmp;
            if (ability.has(QLatin1String(key)) && ConditionCompare::parse(ability.param(QLatin1String(key)), cmp) &&
                !cmp.operandSVar.isEmpty()) {
                operands.append(textOf(cmp.operandSVar));
            }
        }
        const auto readsRememberedText = [](const QString &text) { return text.contains(QLatin1String("Remembered")); };
        // F1: within one resolve the size of what an earlier link remembered is measured when the link is planned,
        // after the producer planned it, and later links cannot change a list's size. Any other Remembered read
        // (a card's power, a computed count) stays manual, as does a Remembered count with no producer.
        const auto rememberedSize = [&flow](const QString &text) {
            return text == QLatin1String("Remembered$Amount") || text == QLatin1String("Count$RememberedSize") ||
                   (flow.rememberedNumberPlanned && text == QLatin1String("Count$RememberedNumber"));
        };
        // T5b: `Card.IsRemembered` needs the resolve's reference scope, which the guard does not carry, so that read
        // stays manual whatever produced the list.
        const auto readsResolveScope = [](const QString &text) { return text.contains(QLatin1String("IsRemembered")); };
        bool readsRemembered = readsRememberedText(count);
        bool rememberedOnlyBySize = !readsRememberedText(count) || rememberedSize(count);
        bool anyRememberedSize = rememberedSize(count);
        bool scopeRemembered = readsResolveScope(count);
        for (const QString &operand : operands) {
            readsRemembered = readsRemembered || readsRememberedText(operand);
            rememberedOnlyBySize = rememberedOnlyBySize && (!readsRememberedText(operand) || rememberedSize(operand));
            anyRememberedSize = anyRememberedSize || rememberedSize(operand);
            scopeRemembered = scopeRemembered || readsResolveScope(operand);
        }
        // F3-5: when no earlier link of this chain remembered, another ability of the face may have stored the
        // cards on the source permanent; the resolver reads that stored set at step time like a planned one.
        const bool storedMemory = readsStoredMemory(face);
        // F1-3 / F1-7: the guard re-reads the condition; Level 3 pause evaluates Scry/Surveil/pausedPick live.
        // A Remembered read is handed the planned (or stored) cards, so it is readable by the guard too.
        const bool reread =
            guardedWhenReached(face, ability, false, false, false,
                               (flow.rememberedPlanned && !flow.rememberedPending) || storedMemory, flow.remembers) &&
            !(flow.untalliedDamage && linkfacts::ownDamageCount(count));
        // T5b: a planned remembered list is handed to the guard, so any property of its cards (their power, the cards
        // matching a selector, how many different mana values they have) is read when the step runs, not guessed at
        // planning. A pending set (Token's groups), a selector on the resolve's references, or a guard that is not
        // re-read stays manual, as does a size after damage that may have hit players (the list holds permanents only).
        // The "may" is asked before the guard reads the gate, except where the handler asks it after the gate: the
        // forms the resolver itself asks (server_card_effects' Optional branch) - a Play's own gate or remembered
        // card, a Sacrifice's SacValid pick, a Dig's ChangeNum pick, each-of-a-graveyard, a gated remembered-library
        // move.
        const bool optionalAskedByHandler =
            (ability.api == QLatin1String("Play") &&
             (ability.has(QStringLiteral("ConditionCheckSVar")) || ability.has(QStringLiteral("ForgetPlayed")) ||
              ability.has(QStringLiteral("RememberPlayed")) ||
              (ability.has(QStringLiteral("Controller")) &&
               ability.param(QStringLiteral("Controller")).trimmed() != QLatin1String("You")))) ||
            movesRememberedFromLibraryIf(ability) || asksRememberedExileMove(ability) ||
            (ability.api == QLatin1String("Sacrifice") && ability.has(QStringLiteral("SacValid"))) ||
            ((ability.api == QLatin1String("Dig") || ability.api == QLatin1String("DigMultiple")) &&
             ability.param(QStringLiteral("ChangeNum")) != QLatin1String("All")) ||
            picksOneOfEachFromGraveyard(ability);
        // Nothing but looks (PeekAndReveal, ChooseCard) ran before this link: the remembered cards and the SVars read
        // are the same when the link is planned as when its step runs, so no guard has to re-read them.
        // An Optional link the handler does not ask after the gate would prompt before the look ran, so it is not one.
        const bool onlyLooksEarlier = !flow.writesBesideChosenMove.any && !flow.chosenMoved &&
                                      (!ability.has(QStringLiteral("Optional")) || optionalAskedByHandler);
        // t8-1039: the resolver pauses before a move it asks about once the card is shown (asksExiledCardMove), or
        // refuses where it can't pause; the earlier links of the chain (the pass's Bookkeeping, Cleanup and Dig) have
        // run when its gate is read, so the gate reads what they left (CR 608.2c). A Remembered read still needs a
        // producer in the chain.
        const bool pausedBefore = asksExiledCardMove(ability);
        const bool rememberedReadable =
            (flow.remembers || storedMemory) &&
            (pausedBefore ||
             (rememberedOnlyBySize
                  ? !(flow.rememberedMayMissPlayers && anyRememberedSize)
                  : !scopeRemembered && (storedMemory || (flow.rememberedPlanned && !flow.rememberedPending)) &&
                        (reread || onlyLooksEarlier)));
        if (readsRemembered && !rememberedReadable) {
            reasons.append(QStringLiteral("condition:Remembered"));
        }
        // H4a: a RepeatEach / GenericChoice measures its gate while the chain is expanded, where no trigger event,
        // target or remembered card is in hand yet; it reads the board alone.
        if (ability.api == QLatin1String("RepeatEach") || ability.api == QLatin1String("GenericChoice")) {
            for (const QString &text : QStringList{count} + operands) {
                if (text.contains(QLatin1String("Trigger")) || text.contains(QLatin1String("Targeted")) ||
                    text.contains(QLatin1String("Remembered")) || text.contains(QLatin1String("Parent"))) {
                    reasons.append(QStringLiteral("condition:splice-reads-event"));
                    break;
                }
            }
        }
        if (!flow.earlier.isEmpty()) {
            // `PlayerCountDefinedTriggeredAttackedTarget$HasPropertylife<op>X` (Breena): the attacked player is fixed
            // by the trigger event, but the answer is re-read live at resolution (intervening-if), so it is only
            // stable when no earlier link writes life; a change made in response is covered by that live re-read.
            const auto attackedLifeStable = [&flow, &triggerScope](const QString &text) {
                static const QLatin1String prefix("PlayerCountDefinedTriggeredAttackedTarget$HasProperty");
                linkfacts::Reads lifeRead;
                lifeRead.facts.bits = linkfacts::Life;
                // The condition must restate one of this trigger's own AttackedTarget$ life comparisons (each one
                // already passed AttackTargets::isLifeProp, so the life form is not read again here).
                const QString read = text.trimmed();
                return read.startsWith(prefix) && triggerScope.attackedLifeProps.contains(read.mid(prefix.size())) &&
                       !linkfacts::conflicts(lifeRead, flow.writes);
            };
            const auto stable = [&](const QString &text) {
                return onlyLooksEarlier || pausedBefore || text.isEmpty() || isInteger(text) ||
                       (flow.afterAskedMove && linkfacts::svarStableAfter(text, flow.writesSinceAskedMove)) ||
                       text.startsWith(QLatin1String("Number$")) ||
                       (flow.remembers && !flow.rememberedMayMissPlayers && rememberedSize(text)) ||
                       text.startsWith(QLatin1String("Count$ResolvedThisTurn")) ||
                       text.startsWith(QLatin1String("Count$Monarch")) ||
                       text.startsWith(QLatin1String("Count$PromisedGift")) || linkfacts::eventFixedCount(text) ||
                       linkfacts::svarStableAfter(text, flow.writes) || attackedLifeStable(text) ||
                       text.startsWith(QLatin1String("TriggeredCard$CastTotalManaSpent"));
            };
            const QString amountKey = ability.api == QLatin1String("Mana")          ? QStringLiteral("Amount")
                                      : ability.api == QLatin1String("Investigate") ? QStringLiteral("Num")
                                                                                    : QString();
            const QString amount = amountKey.isEmpty() ? QString() : ability.param(amountKey).trimmed();
            const ScriptAbility ungifted = giftGateOf(ability) != GiftGate::None ? withoutGiftGate(ability) : ability;
            bool anyRememberedText = readsRememberedText(count);
            bool allStable = stable(count);
            for (const QString &operand : operands) {
                anyRememberedText = anyRememberedText || readsRememberedText(operand);
                allStable = allStable && stable(operand);
            }
            const bool pausesSvarHere = flow.plain && !ability.has(QStringLiteral("Optional")) && !anyRememberedText &&
                                        (pausedPick(ungifted, &face.svars) || ability.api == QLatin1String("Scry") ||
                                         ability.api == QLatin1String("Surveil"));
            // The handlers work a non-literal amount out when the link is planned, before the earlier links have run,
            // so it stands only when none of them can change what it counts.
            const bool amountReadable =
                amount.isEmpty() || isInteger(amount) ||
                ((stable(textOf(amount)) ||
                  (flow.onlySelfPowerCounters && (textOf(amount) == QLatin1String("Count$CardPower") ||
                                                  textOf(amount) == QLatin1String("Count$CardToughness")))) &&
                 amountIsComputable(ability, amountKey, amount, &chainSvars, triggerScope, targeted > 0));
            if (!pausesSvarHere && ((!reread && !allStable) || !amountReadable)) {
                reasons.append(QStringLiteral("condition:after-") + flow.earlier);
            }
            // Whatever the guard could re-read, an asking link can't be guarded: a count that is not stable
            // when the link is planned keeps the Optional manual too.
            if (!flow.earlier.isEmpty() && (!allStable || !amountReadable)) {
                gateNeedsGuard = true;
            }
        }
        // The "may" is asked when the chain is expanded, before the gate is measured. That stands when the gate
        // can be re-read by a guard (the link is not asking, or its family plans the ask itself); the guard refuses
        // an asking link, so a gate that is only readable after the earlier links ran keeps the Optional manual.
        if (ability.has(QStringLiteral("Optional")) && !optionalAskedByHandler && gateNeedsGuard && !reread) {
            reasons.append(QStringLiteral("condition:Optional"));
        }
    }
    // A count of remembered cards in a zone, behind a link that moves them: the resolver pauses and reads it once the
    // cards are where they go. A chain it can't pause would count them where they were, so that stays manual.
    if (!flow.movedOffBoard.isEmpty() && linkfacts::countsRememberedInZone(ability, chainSvars)) {
        if (flow.plain && !ability.has(QStringLiteral("Optional")) && runsStraight(face, ability)) {
            flow.paused = true;
            flow.pausedAfterMove = flow.pausedAfterMove || flow.targetMoved;
        } else {
            reasons.append(QStringLiteral("amount:after-") + flow.movedOffBoard);
        }
    }
    if (!flow.handRevealed &&
        linkfacts::anyAmount(ability, chainSvars, [](const CountExpr &expr) { return expr.usesRevealedHand(); })) {
        reasons.append(QStringLiteral("count:ValidHand")); // the cards of a hand nobody revealed are hidden
    }
    if (flow.movedOffBoard.isEmpty() && linkfacts::movesCardsOffBoard(ability)) {
        flow.movedOffBoard = ability.api.toLower();
    }
    flow.handRevealed = flow.handRevealed || ability.api == QLatin1String("RevealHand");
    if (ability.api == QLatin1String("ChoosePlayer")) {
        playerChosen = true;
    }
    if (ability.api == QLatin1String("ChooseCard")) {
        const QString pickAmount = ability.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
        const QString chooser = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
        flow.choseOneCard = !flow.choseCard && pickAmount == QLatin1String("1") && chooser == QLatin1String("You") &&
                            !ability.has(QStringLiteral("ChooseEach"));
        flow.choseCard = true;
    }
    if (ability.api == QLatin1String("ChooseColor")) {
        flow.choseColor = true;
    }
    if (ability.api == QLatin1String("LoseLife")) {
        flow.lostLifePlanned = true;
    }
    // BRANCH-SUB: the resolver works the condition out before any link runs, so a Branch after an effect that may
    // change what it counts stays manual.
    // F1-5: unless both arms can be guarded and the condition measured when the first of them is reached.
    if (ability.api == QLatin1String("Branch") && !flow.earlier.isEmpty() &&
        linkfacts::conflicts(linkfacts::branchReads(ability, chainSvars), flow.writes) &&
        !branchGuardable(face, ability, chainSvars,
                         flow.rememberedPlanned && !flow.rememberedPending && !flow.rememberedTargetsMoved) &&
        // t8-1007: or the resolver pauses before the first arm link and plans each arm's own gate afterwards
        !(flow.plain && branchPausable(ability, flow.links, chainSvars, branchLinksAfter(face, ability)))) {
        reasons.append(QStringLiteral("branch:after-") + flow.earlier);
    }
    flow.untalliedDamage = flow.untalliedDamage || linkfacts::dealsUntalliedDamage(ability);
    flow.headLink = !flow.linkSeen;
    flow.linkSeen = true;
    if (flow.earlier.isEmpty() && ability.api != QLatin1String("TargetOnly") &&
        ability.api != QLatin1String("ChoosePlayer") && ability.api != QLatin1String("Cleanup") &&
        ability.api != QLatin1String("DamageResolve") && ability.api != QLatin1String("Nothing")) {
        flow.earlier = ability.api.toLower();
    }
    if (ability.api != QLatin1String("TargetOnly") && ability.api != QLatin1String("Cleanup") &&
        !(ability.api == QLatin1String("Draw") && ability.has(QStringLiteral("RememberDrawn")))) {
        flow.changedBesidesRememberedDraws = true;
    }
    if (flow.onlySelfPowerCounters && !linkfacts::Writes::isNeutral(ability.api)) {
        bool literal = false;
        ability.param(QStringLiteral("CounterNum"), QStringLiteral("1")).trimmed().toInt(&literal);
        const QString counter = ability.param(QStringLiteral("CounterType")).trimmed().toUpper();
        flow.onlySelfPowerCounters =
            ability.api == QLatin1String("PutCounter") && literal &&
            ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Self") &&
            (counter == QLatin1String("P1P1") || counter == QLatin1String("M1M1")) &&
            !ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("Optional")) &&
            conditionTextOf(ability).isEmpty() &&
            // Only the plain shape: anything else may route to CounterDefinedHandler (a Step::Handler, not a
            // NamedCounter), which plans no power delta.
            std::all_of(ability.params.cbegin(), ability.params.cend(), [](const QPair<QString, QString> &pair) {
                static const QSet<QString> plain{
                    QStringLiteral("Defined"),          QStringLiteral("CounterType"),
                    QStringLiteral("CounterNum"),       QStringLiteral("SubAbility"),
                    QStringLiteral("SpellDescription"), QStringLiteral("StackDescription")};
                return plain.contains(pair.first);
            });
    }
    flow.writes.add(ability);
    flow.links.append(ability);
    if (asksExiledCardMove(ability)) {
        flow.afterAskedMove = true;
        flow.writesSinceAskedMove = linkfacts::Writes{};
    }
    if (flow.afterAskedMove) {
        const QString askedTo = ability.param(QStringLiteral("Destination")).trimmed();
        if (asksExiledCardMove(ability) &&
            (askedTo == QLatin1String("Hand") || askedTo == QLatin1String("Graveyard"))) {
            // The asked move takes a card out of exile into the hand or graveyard: the library and the battlefield are
            // left as they were (the generic ChangeZone write is wider than this).
            flow.writesSinceAskedMove.general.bits |= linkfacts::Hand | linkfacts::Other;
            flow.writesSinceAskedMove.any = true;
        } else {
            flow.writesSinceAskedMove.add(ability);
        }
    }
    if (isRecordedChosenMove(ability)) {
        flow.chosenMoved = true;
    }
    if (!leavesChosenCardZone(ability)) {
        flow.writesBesideChosenMove.add(ability);
    }
    if (ability.api == QLatin1String("Destroy") && ability.has(QStringLiteral("ValidTgts"))) {
        ++flow.targetDestroys;
    } else {
        flow.writesBesideDestroy.add(ability);
    }
    // EXCESS-DAMAGE: the links after this one can read the SVar it stores the excess damage under.
    if (ability.has(QStringLiteral("ExcessSVar"))) {
        flow.producedSvars.insert(ability.param(QStringLiteral("ExcessSVar")).trimmed(), QStringLiteral("Number$0"));
    }
    // STORE-SVAR: a later link reads the SVar this link stores; the handler writes it into the plan's SVars.
    if (ability.api == QLatin1String("StoreSVar") && !ability.param(QStringLiteral("SVar")).trimmed().isEmpty()) {
        flow.producedSvars.insert(ability.param(QStringLiteral("SVar")).trimmed(), QStringLiteral("Number$0"));
    }
    // The chain's target is read as it was when it left (CR 608.2h) only if an earlier link may really take it off
    // the battlefield: damage, counters, a pump, a tap or a move between other zones leave it where it is.
    const bool movedBefore = flow.targetMoved; // by the links before this one
    bool plainBeforeLink = flow.plain;         // the chain ran straight up to this link
    if (flow.writes.mayRemoveFromBattlefield()) {
        flow.targetMoved = true;
    }
    if (flow.earlierNotToken.isEmpty() && ability.api != QLatin1String("TargetOnly") &&
        ability.api != QLatin1String("ChoosePlayer") && ability.api != QLatin1String("Cleanup") &&
        ability.api != QLatin1String("DamageResolve") && ability.api != QLatin1String("Nothing") &&
        ability.api != QLatin1String("Token")) {
        flow.earlierNotToken = ability.api.toLower();
    }
    if (flow.earlierNotMove.isEmpty() && ability.api != QLatin1String("TargetOnly") &&
        ability.api != QLatin1String("ChoosePlayer") && ability.api != QLatin1String("Cleanup") &&
        ability.api != QLatin1String("DamageResolve") && ability.api != QLatin1String("Nothing") &&
        ability.api != QLatin1String("ChangeZone")) {
        flow.earlierNotMove = ability.api.toLower();
    }
    {
        // The planner reads hands and battlefields before any link runs, so a pick that depends on an
        // earlier link's outcome (Draw then Discard) can't be asked and stays manual.
        const QString &api = ability.api;
        const QString name = api.toLower();
        const EffectCheck *registered = EffectRegistry::instance().find(api);
        // `RememberObjects$ TriggeredCard` on an Effect remembers the spell a SpellCast trigger is about, or the card
        // a dies trigger is about (as the object it became, once an earlier link moved it); any other chain has no
        // such card for the server to remember.
        if (api == QLatin1String("Effect") &&
            ability.param(QStringLiteral("RememberObjects")).trimmed() == QLatin1String("TriggeredCard") &&
            !flow.insideSpellCast &&
            // The dying card is judged in the zone it ends in when the effect applies, by the zone `ForgetOnMoved$`
            // watches: a dies trigger whose effect does not watch exile has nothing to keep it to.
            !(flow.insideDies && ability.param(QStringLiteral("ForgetOnMoved")).trimmed() == QLatin1String("Exile"))) {
            reasons.append(QStringLiteral("param:Effect.RememberObjects.TriggeredCard"));
        }
        // F1-6 / F1-7: chosen picks (and Scry/Surveil) may pause after plain earlier effects and resume later links.
        // P1b: a `Condition$ Kicked` is decided when the chain is expanded (the link is dropped or kept), so the pick
        // is judged without it; a Remembered gate is read when the link is reached, so an unprompted pick is too.
        ScriptAbility pickAbility = giftGateOf(ability) != GiftGate::None ? withoutGiftGate(ability) : ability;
        if (hasKickedCondition(pickAbility)) {
            pickAbility = withoutKickedCondition(pickAbility);
        }
        const bool asksLate =
            flow.plain && !ability.has(QStringLiteral("Optional")) && pausedPick(pickAbility, &face.svars);
        if (api == QLatin1String("Discard") && !flow.hand.isEmpty() &&
            !unpromptedPick(LinkGate::without(pickAbility)) && !asksLate) {
            reasons.append(QStringLiteral("prompt:after-") + flow.hand);
        }
        // T8-964: a `Random$ True` Sacrifice is drawn by the server's RNG when the chain is planned, leaving out what
        // an earlier Sacrifice sends away, so only an earlier link that changes the board otherwise makes it stale.
        const bool randomInStep = randomSacrificeAsksNobody(LinkGate::without(pickAbility)) && !flow.boardOther &&
                                  flow.landMoves.isEmpty() &&
                                  (flow.board.isEmpty() || flow.board == QLatin1String("sacrifice"));
        if (api == QLatin1String("Sacrifice") && !unpromptedPick(LinkGate::without(pickAbility)) && !asksLate &&
            !randomInStep) {
            if (!flow.board.isEmpty()) {
                reasons.append(QStringLiteral("prompt:after-") + flow.board);
            } else {
                for (const ScriptAbility &moved : std::as_const(flow.landMoves)) {
                    if (!linkfacts::selectorSkipsBasicLands(pickAbility.param(QStringLiteral("SacValid")),
                                                            linkfacts::basicLandsMoved(moved))) {
                        reasons.append(QStringLiteral("prompt:after-") + moved.api.toLower());
                        break;
                    }
                }
            }
        }
        if (api == QLatin1String("ChooseCard") && !flow.exchanged.isEmpty()) {
            reasons.append(QStringLiteral("prompt:after-") + flow.exchanged);
        }
        if (api == QLatin1String("ExchangeControl") && flow.exchanged.isEmpty()) {
            flow.exchanged = name;
        }
        const bool gated = ability.has(QStringLiteral("ConditionCheckSVar")) || LinkGate::parse(ability).present;
        if (api == QLatin1String("RepeatEach") && ability.has(QStringLiteral("AmountFromVotes")) &&
            !(RepeatEachPlan::parse(ability, face.svars).over == RepeatEachPlan::Over::Players ? flow.votedPlayers
                                                                                               : flow.votedObjects)) {
            // VOTE-COUNTS: no earlier card vote kept the counts this loop reads.
            reasons.append(QStringLiteral("param:RepeatEach.AmountFromVotes"));
        }
        if (api == QLatin1String("RepeatEach") && !gated && !flow.landMoves.isEmpty() && flow.loopBoard.isEmpty()) {
            // T8-816: a loop's pick of a card the returned basic lands can't be is not stale after the return.
            const RepeatEachPlan loop = RepeatEachPlan::parse(ability, face.svars);
            for (const ScriptAbility &moved : std::as_const(flow.landMoves)) {
                const QStringList lands = linkfacts::basicLandsMoved(moved);
                const bool stale = std::any_of(loop.chain.cbegin(), loop.chain.cend(), [&](const ScriptAbility &link) {
                    return link.api == QLatin1String("Sacrifice") && !unpromptedPick(LinkGate::without(link)) &&
                           !linkfacts::selectorSkipsBasicLands(link.param(QStringLiteral("SacValid")), lands);
                });
                if (stale) {
                    reasons.append(QStringLiteral("prompt:after-") + moved.api.toLower());
                    break;
                }
            }
        }
        if (api == QLatin1String("RepeatEach") && !gated && !(flow.loopHand.isEmpty() && flow.loopBoard.isEmpty())) {
            const RepeatEachPlan loop = RepeatEachPlan::parse(ability, face.svars);
            if (!flow.loopHand.isEmpty() && loop.asksForPick(QStringLiteral("Discard"))) {
                reasons.append(QStringLiteral("prompt:after-") + flow.loopHand);
            }
            if (!flow.loopBoard.isEmpty() && loop.asksForPick(QStringLiteral("Sacrifice"))) {
                reasons.append(QStringLiteral("prompt:after-") + flow.loopBoard);
            }
        }
        if (!gated && api != QLatin1String("Discard") && api != QLatin1String("Sacrifice")) {
            if (flow.loopHand.isEmpty() &&
                (api == QLatin1String("ChangeZone") || (registered && registered->changesHand))) {
                flow.loopHand = name;
            }
            if (depth == 0 && !linkfacts::basicLandsMoved(ability).isEmpty() &&
                !ability.has(QStringLiteral("Condition"))) {
                // T8-816: kept apart from loopBoard (see ChainFlow::landMoves); the loop check above reads it.
            } else if (flow.loopBoard.isEmpty() &&
                       (api == QLatin1String("ChangeZone") || api == QLatin1String("Destroy") ||
                        api == QLatin1String("DestroyAll") || api == QLatin1String("Token") ||
                        api == QLatin1String("DealDamage") || api == QLatin1String("DamageAll") ||
                        (registered && registered->changesBoard))) {
                flow.loopBoard = name;
            }
        }
        if (api == QLatin1String("Scry") || api == QLatin1String("Surveil") || pausedPick(pickAbility, &face.svars)) {
            flow.paused = true;
            flow.pausedAfterMove = flow.pausedAfterMove || movedBefore;
        }
        // T8-678: a Charm that opens the chain is spliced out for the modes the caster chose, so the chain the resolver
        // pauses in is those modes' links read straight down (pausableChain). The Charm itself changes nothing.
        const bool headCharm = api == QLatin1String("Charm") && flow.earlier == QLatin1String("charm");
        // t8-1034: a Shuffle that opens the chain keeps it plain, like pausableChain's head-Shuffle exemption.
        const bool headShuffle =
            api == QLatin1String("Shuffle") && flow.headLink && opensOptionalRepeatChoice(ability, face.svars);
        plainBeforeLink = flow.plain;
        flow.plain = flow.plain && (headCharm || headShuffle || plainBeforePause(api));
        // A Draw doesn't count: the resolve knows the library's top cards, so it asks a later hand pick
        // against the hand as the draw will leave it.
        if ((api == QLatin1String("ChangeZone") || api == QLatin1String("Discard") ||
             (registered && registered->changesHand)) &&
            flow.hand.isEmpty()) {
            flow.hand = name;
        }
        const bool changesBoardApi = api == QLatin1String("ChangeZone") || api == QLatin1String("Destroy") ||
                                     api == QLatin1String("DestroyAll") || api == QLatin1String("Token") ||
                                     api == QLatin1String("DealDamage") || api == QLatin1String("DamageAll") ||
                                     api == QLatin1String("Sacrifice") || (registered && registered->changesBoard);
        if (changesBoardApi && api != QLatin1String("Sacrifice")) {
            flow.boardOther = true;
        }
        if (changesBoardApi && flow.board.isEmpty()) {
            if (depth == 0 && !linkfacts::basicLandsMoved(ability).isEmpty() &&
                !ability.has(QStringLiteral("Condition")) && !ability.has(QStringLiteral("ConditionCheckSVar"))) {
                flow.landMoves.append(ability);
            } else {
                flow.board = name;
            }
        }
    }
    if (ability.api == QLatin1String("Clash") || ability.api == QLatin1String("TwoPiles")) {
        // MINIGAMES-2: each sub-ability is checked on its own, like a Vote choice. Clash and TwoPiles expand while the
        // chain is planned, before any arrow could be drawn, so a targeted sub-ability stays manual.
        // A TwoPiles without DefinedCards$ separates the cards an earlier link remembered (the handler's default), and
        // one without Separator$ is separated by the activator (the handler's default).
        const bool clash = ability.api == QLatin1String("Clash");
        // t8-762: DefinedPiles$ Remembered,Imprinted reads what earlier links remembered and imprinted.
        if (!clash && ability.has(QStringLiteral("DefinedPiles")) && (!flow.remembers || !flow.imprints)) {
            reasons.append(QStringLiteral("param:TwoPiles.DefinedPiles"));
        }
        if (!clash && ability.has(QStringLiteral("ValidTgts"))) {
            // ACTOR-FROM-TARGET: a player-only ValidTgts$ names the player the piles are made of (the default
            // Defined$, as in Forge) or the Separator$/Chooser$ `TargetedPlayer`; a card target stays manual.
            const TargetSpec tgt = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
            if (tgt.players == TargetSpec::None || !tgt.cardTerms.isEmpty() || !tgt.isSupported()) {
                reasons.append(QStringLiteral("param:%1.ValidTgts").arg(ability.api));
            }
        }
        const QStringList keys =
            clash ? QStringList{"WinSubAbility", "OtherwiseSubAbility"} : QStringList{"ChosenPile", "UnchosenPile"};
        // T8-592: only one branch runs, so each is built from the flow before the link, not from what an earlier
        // branch left behind (the Otherwise discard does not follow the Win discard).
        const ChainFlow beforeBranches = flow;
        for (const QString &key : keys) {
            if (!ability.has(key)) {
                continue;
            }
            const QString name = ability.param(key).trimmed();
            if (!face.svars.contains(name)) {
                reasons.append(QStringLiteral("svar-missing:") + name);
                continue;
            }
            const ScriptAbility subLink = ScriptAbility::parse(face.svars.value(name));
            if (subLink.has(QStringLiteral("ValidTgts"))) {
                reasons.append(QStringLiteral("param:%1.targetedSub").arg(ability.api));
            }
            // P4a: a Clash branch is spliced into the chain after the link, so `Defined$ Targeted` names the target
            // an earlier link of the chain drew (Fistful of Force).
            int subTargeted = clash ? targeted + (ability.has(QStringLiteral("ValidTgts")) ? 1 : 0) : 0;
            bool subChosen = playerChosen;
            ChainFlow subFlow = flowAfterLink(beforeBranches, ability);
            // #2443: a branch is spliced into the chain, and the server only pauses a chain it can follow link by link
            // from the first (pausableChain), so the branch keeps the choice's own non-plain flow.
            checkChain(face, subLink, reasons, subTargeted, subChosen, subFlow, depth + 1, triggerScope, manualReasons);
            if (flow.hand.isEmpty()) {
                flow.hand = subFlow.hand;
            }
            if (flow.board.isEmpty()) {
                flow.board = subFlow.board;
            }
            flow.writes.merge(subFlow.writes);
            flow.writesBesideChosenMove.merge(subFlow.writes);
            // T8-675: a Clash branch is spliced in ahead of the links after the Clash, so they read what it remembered
            // (nothing when the other branch ran), as Whirlpool Whelm's `Remembered$Amount` does.
            if (clash && chainRemembers(face, subLink)) {
                flow.remembers = true;
                flow.remembersCards = true;
                flow.rememberedPlanned = flow.rememberedPlanned || subFlow.rememberedPlanned;
                flow.rememberedPending = flow.rememberedPending || subFlow.rememberedPending;
                flow.remembersPlayers = flow.remembersPlayers || subFlow.remembersPlayers;
                flow.rememberedMayMissPlayers = flow.rememberedMayMissPlayers || subFlow.rememberedMayMissPlayers;
                flow.rememberedDamagedPlayers = flow.rememberedDamagedPlayers || subFlow.rememberedDamagedPlayers;
            }
        }
    }
    if (ability.api == QLatin1String("BidLife") && ability.has(QStringLiteral("BidSubAbility"))) {
        // BID-LIFE: the winning bid's chain is spliced after the bid, like a Clash's branch.
        const QString name = ability.param(QStringLiteral("BidSubAbility")).trimmed();
        if (face.svars.contains(name)) {
            int subTargeted = targeted + (ability.has(QStringLiteral("ValidTgts")) ? 1 : 0);
            bool subChosen = playerChosen;
            ChainFlow subFlow = flowAfterLink(flow, ability);
            checkChain(face, ScriptAbility::parse(face.svars.value(name)), reasons, subTargeted, subChosen, subFlow,
                       depth + 1, triggerScope, manualReasons);
            flow.writes.merge(subFlow.writes);
            flow.writesBesideChosenMove.merge(subFlow.writes);
        }
    }
    if (ability.api == QLatin1String("ChooseNumber") && ChooseNumberSpec::parse(ability).group) {
        // SECRET-NUMBERS: the results are spliced after the choice (secret_number_expand.h). A per-player result runs
        // as a RepeatEach pass over its chooser, who is the remembered player and whose number is
        // `Count$ChosenNumber`; Matched / Unmatched run once.
        CardFace numberedFace = face;
        numberedFace.svars = secretNumberSvars(face.svars);
        const ChainFlow before = flow;
        for (const QString &key : {QStringLiteral("MatchedAbility"), QStringLiteral("UnmatchedAbility"),
                                   QStringLiteral("ChooseNumberSubAbility"), QStringLiteral("Highest"),
                                   QStringLiteral("Lowest"), QStringLiteral("NotLowest")}) {
            if (!ability.has(key)) {
                continue;
            }
            const QString name = ability.param(key).trimmed();
            if (!face.svars.contains(name)) {
                reasons.append(QStringLiteral("svar-missing:") + name);
                continue;
            }
            const bool once = key.endsWith(QLatin1String("MatchedAbility")) || key == QLatin1String("UnmatchedAbility");
            const ScriptAbility subLink = ScriptAbility::parse(face.svars.value(name));
            if (subLink.has(QStringLiteral("ValidTgts"))) {
                reasons.append(QStringLiteral("param:ChooseNumber.targetedSub"));
            }
            const ScriptAbility checkedLink =
                once ? subLink
                     : ScriptAbility::parse(
                           QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ %1").arg(name));
            int subTargeted = targeted;
            bool subChosen = playerChosen;
            ChainFlow subFlow = flowAfterLink(before, ability);
            checkChain(once ? face : numberedFace, checkedLink, reasons, subTargeted, subChosen, subFlow, depth + 1,
                       triggerScope, manualReasons);
            if (flow.hand.isEmpty()) {
                flow.hand = subFlow.hand;
            }
            if (flow.board.isEmpty()) {
                flow.board = subFlow.board;
            }
            flow.writes.merge(subFlow.writes);
            flow.writesBesideChosenMove.merge(subFlow.writes);
        }
    }
    if (ability.api == QLatin1String("Vote")) {
        // MINIGAMES: like GenericChoice, each choice (and the tie choice) is checked on its own. The votes are asked
        // while the chain is planned, before any arrow could be drawn for a choice, so a targeted choice stays manual.
        QStringList choices = ability.param(QStringLiteral("Choices")).split(',', Qt::SkipEmptyParts);
        const bool voteCard = ability.has(QStringLiteral("VoteCard"));
        const bool votePlayer = ability.has(QStringLiteral("VotePlayer"));
        if (choices.isEmpty() && !voteCard && !votePlayer) {
            reasons.append(QStringLiteral("param:Vote.Choices"));
        }
        if (ability.has(QStringLiteral("VoteTiedAbility"))) {
            choices.append(ability.param(QStringLiteral("VoteTiedAbility")));
        }
        // A tie runs only VoteTiedAbility$ (voteexpand::splice), so with one the choices are alternatives. EachVote$
        // runs every choice that got a vote, so then several can follow one another.
        const bool eachVote = ability.param(QStringLiteral("EachVote")).trimmed() == QLatin1String("True");
        const bool oneChoice = ability.has(QStringLiteral("VoteTiedAbility")) && !eachVote;
        const ChainFlow before = flow;
        // StoreVoteNum$ True: a Choices$ branch reads its own vote count as `VoteNum`; the server inlines the number
        // into the branch's link, so here it is judged as a number. The tie ability has no count of its own.
        const bool storesVotes = ability.param(QStringLiteral("StoreVoteNum")).trimmed() == QLatin1String("True");
        const bool keepsVotes =
            ability.param(QStringLiteral("RememberVotedObjects")).trimmed() == QLatin1String("True");
        if (voteCard && (!choices.isEmpty() || eachVote || (storesVotes && !keepsVotes))) {
            // CARD-VOTE: a card vote runs one sub-ability on the winners it remembers. The Choices$/tie
            // branches, the per-vote passes and the inlined counts belong to a player vote, so they stay manual
            // beside VoteCard$ until a vote reads both.
            reasons.append(QStringLiteral("param:Vote.VoteCard"));
        }
        CardFace votedFace = face;
        if (storesVotes && !votedFace.svars.contains(QStringLiteral("VoteNum"))) {
            votedFace.svars.insert(QStringLiteral("VoteNum"), QStringLiteral("Number$0"));
        }
        const int tiedIndex = ability.has(QStringLiteral("VoteTiedAbility")) ? choices.size() - 1 : -1;
        int choiceIndex = -1;
        for (const QString &choice : choices) {
            ++choiceIndex;
            const QString name = choice.trimmed();
            if (!face.svars.contains(name)) {
                reasons.append(QStringLiteral("svar-missing:") + name);
                continue;
            }
            const ScriptAbility choiceLink = ScriptAbility::parse(face.svars.value(name));
            if (choiceLink.has(QStringLiteral("ValidTgts"))) {
                reasons.append(QStringLiteral("param:Vote.targetedChoice"));
            }
            // The vote's own arrow is available to its choices as `Defined$ Targeted` (the resolver keeps the
            // chain's targets), so a choice is checked with it counted.
            int choiceTargeted = targeted + (ability.has(QStringLiteral("ValidTgts")) ? 1 : 0);
            bool choiceChosen = playerChosen;
            ChainFlow choiceFlow = flowAfterLink(oneChoice ? before : flow, ability);
            // T6: the branch is spliced from the choice link, which changes nothing by itself: a draw at its head
            // is planned from the library as it stands. Any other earlier link keeps it manual.
            choiceFlow.branchRoot = choiceFlow.earlier == QLatin1String("vote");
            // EachVote$: the choice runs once for each vote cast for it, with the voter remembered; the server plans
            // each vote as a RepeatEach iteration over its voter (voteexpand::VotePass), so it is checked as one.
            const ScriptAbility checkedLink =
                eachVote && choiceIndex != tiedIndex
                    ? ScriptAbility::parse(
                          QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ %1").arg(name))
                    : choiceLink;
            checkChain(choiceIndex == tiedIndex ? face : votedFace, checkedLink, reasons, choiceTargeted, choiceChosen,
                       choiceFlow, depth + 1, triggerScope, manualReasons);
            if (flow.hand.isEmpty()) {
                flow.hand = choiceFlow.hand;
            }
            if (flow.board.isEmpty()) {
                flow.board = choiceFlow.board;
            }
            flow.writes.merge(choiceFlow.writes);
            flow.writesBesideChosenMove.merge(choiceFlow.writes);
        }
        // VoteSubAbility$ runs after the vote's branches (voteexpand::splice), so it is checked as the next chain.
        if (ability.has(QStringLiteral("VoteSubAbility"))) {
            const QString name = ability.param(QStringLiteral("VoteSubAbility")).trimmed();
            if (!face.svars.contains(name)) {
                reasons.append(QStringLiteral("svar-missing:") + name);
            } else {
                int subTargeted = targeted + (ability.has(QStringLiteral("ValidTgts")) ? 1 : 0);
                bool subChosen = playerChosen;
                ChainFlow subFlow = flowAfterLink(flow, ability);
                checkChain(face, ScriptAbility::parse(face.svars.value(name)), reasons, subTargeted, subChosen, subFlow,
                           depth + 1, triggerScope, manualReasons);
                if (flow.hand.isEmpty()) {
                    flow.hand = subFlow.hand;
                }
                if (flow.board.isEmpty()) {
                    flow.board = subFlow.board;
                }
                flow.writes.merge(subFlow.writes);
                flow.writesBesideChosenMove.merge(subFlow.writes);
            }
        }
    }
    if (ability.api == QLatin1String("ChoosePlayer")) {
        // The server splices ChooseSubAbility$ (a player was picked: it reads ChosenPlayer) or CantChooseSubAbility$
        // (nobody could be picked) right after the pick, before the link's own SubAbility$; each is checked as a chain.
        for (const QString &key : {QStringLiteral("ChooseSubAbility"), QStringLiteral("CantChooseSubAbility")}) {
            if (!ability.has(key)) {
                continue;
            }
            const QString name = ability.param(key).trimmed();
            if (!face.svars.contains(name)) {
                reasons.append(QStringLiteral("svar-missing:") + name);
                continue;
            }
            int subTargeted = targeted;
            bool subChosen = playerChosen || key == QLatin1String("ChooseSubAbility");
            ChainFlow subFlow = flowAfterLink(flow, ability);
            checkChain(face, ScriptAbility::parse(face.svars.value(name)), reasons, subTargeted, subChosen, subFlow,
                       depth + 1, triggerScope, manualReasons);
            flow.writes.merge(subFlow.writes);
            flow.writesBesideChosenMove.merge(subFlow.writes);
        }
    }
    if (ability.api == QLatin1String("AssignGroup")) {
        // ASSIGN-GROUP: the caster puts each player in one of the two Choices$ groups; the server then runs each
        // choice once per player assigned to it, that player remembered (a RepeatEach iteration over the player),
        // so each choice is checked as one. A choice that is itself a RepeatEach over Remembered stays manual:
        // it would nest.
        const QStringList choices = ability.param(QStringLiteral("Choices")).split(',', Qt::SkipEmptyParts);
        if (choices.size() != 2) {
            reasons.append(QStringLiteral("param:AssignGroup.Choices"));
        }
        for (const QString &choice : choices) {
            const QString name = choice.trimmed();
            if (!face.svars.contains(name)) {
                reasons.append(QStringLiteral("svar-missing:") + name);
                continue;
            }
            ChainFlow choiceFlow = flowAfterLink(flow, ability);
            // A choice that is itself a RepeatEach over the group runs its inner chain once per player: the server
            // plans that pass instead of nesting the two loops (assignGroupPassLink).
            const QString pass = assignGroupPassLink(ScriptAbility::parse(face.svars.value(name)));
            checkChain(
                face,
                ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ %1")
                                         .arg(pass.isEmpty() ? name : pass)),
                reasons, targeted, playerChosen, choiceFlow, depth + 1, triggerScope, manualReasons);
            if (flow.hand.isEmpty()) {
                flow.hand = choiceFlow.hand;
            }
            if (flow.board.isEmpty()) {
                flow.board = choiceFlow.board;
            }
            flow.writes.merge(choiceFlow.writes);
            flow.writesBesideChosenMove.merge(choiceFlow.writes);
        }
    }
    if (ability.api == QLatin1String("Charm") || ability.api == QLatin1String("GenericChoice")) {
        // Each mode is checked on its own; which one runs is only known after the caster picks,
        // and the one-arrow rule is enforced then.
        const QStringList modes = ability.param(QStringLiteral("Choices")).split(',', Qt::SkipEmptyParts);
        if (modes.isEmpty()) {
            reasons.append(QStringLiteral("param:%1.Choices").arg(ability.api));
        }
        // Only one mode runs when a single mode is chosen once: mode 2 does not follow mode 1. Several choosers
        // (GenericChoice Defined$) or modes can each run one, so those keep the growing flow.
        const QString charmNum = ability.param(QStringLiteral("CharmNum"), QStringLiteral("1")).trimmed();
        const QString minCharmNum = ability.param(QStringLiteral("MinCharmNum"), QStringLiteral("1")).trimmed();
        const QString chooser = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
        const bool oneMode = ability.api == QLatin1String("Charm")
                                 ? (charmNum == QLatin1String("1") && minCharmNum == QLatin1String("1") &&
                                    !ability.has(QStringLiteral("CanRepeatModes")))
                                 : chooser == QLatin1String("You");
        const ChainFlow before = flow;
        // A4 Charm Pawprint: "choose up to N {P} worth of modes"; each mode carries its own weight. The caster's picks
        // may not weigh more than the budget in all (server prompt). Only a spell's own modes carry it.
        const bool pawprint = ability.api == QLatin1String("Charm") && ability.has(QStringLiteral("Pawprint"));
        if (pawprint && (ability.kind != QLatin1String("SP") || pawprintWeight(ability) < 1)) {
            reasons.append(QStringLiteral("param:Charm.Pawprint"));
        }
        for (const QString &mode : modes) {
            const QString name = mode.trimmed();
            if (!face.svars.contains(name)) {
                reasons.append(QStringLiteral("svar-missing:") + name);
                continue;
            }
            // L6a: a GenericChoice with its own target hands it to the picked choice (Defined$ Targeted).
            // P4a: the picked choice is spliced in after the link, so it also reads the target an earlier link drew.
            int modeTargeted = 0;
            if (ability.api == QLatin1String("GenericChoice")) {
                modeTargeted = targeted + (ability.has(QStringLiteral("ValidTgts")) ? 1 : 0);
            }
            bool modeChosen = playerChosen;
            ChainFlow modeFlow = flowAfterLink(oneMode ? before : flow, ability);
            // #2443: the resolver splices the chosen modes into the chain, and the server only pauses a chain it can
            // follow link by link from the first (pausableChain), so a pick inside a mode after an earlier board or
            // hand change keeps its prompt:after reason: the mode keeps the choice's own non-plain flow. Only a Charm
            // that opens the chain can be followed (T8-678, headCharm).
            modeFlow.branchRoot = oneMode && modeFlow.earlier == ability.api.toLower();
            ScriptAbility modeLink = ScriptAbility::parse(face.svars.value(name));
            if (ability.api == QLatin1String("GenericChoice")) {
                // The picked mode runs for the chooser: `Player.IsRemembered` in it names that player (a bare
                // `Remembered` only when TempRemember$ Chooser says the chooser is the remembered one).
                modeLink = bindTempRememberedChooser(modeLink, -1, ability.has(QStringLiteral("TempRemember")));
                modeFlow.tempChooser = true;
                modeFlow.tempChooserBare = ability.has(QStringLiteral("TempRemember"));
            }
            if (ability.api == QLatin1String("GenericChoice") && oneMode) {
                // t8-1034: the caster's own choice is asked while the chain is planned, and the picked branch is
                // spliced in after it, so an optional Repeat heading the branch pauses between its passes like one
                // in a plain chain (Dance with Calamity). A sibling branch that reads the cards it remembers (the
                // Play) finds an empty set there when the branch with the loop was not picked.
                if (isOptionalRepeat(modeLink)) {
                    // The resolver splices the first branch whose pass matches, not the one picked, so a choice with
                    // two optional-Repeat branches stays manual: one optional-Repeat branch per choice.
                    if (optionalRepeatBranchCount(ability, face.svars) > 1) {
                        reasons.append(QStringLiteral("repeat:choice-two-loops"));
                    }
                    // Only the choice that opens the chain, or follows a Shuffle that does, is followed link by link.
                    // `flow.earlier == shuffle` is what keeps Dance plain: its choice is link 2, so flow.headLink is
                    // false. It is safe because plainBeforeLink is true only after an exempt head Shuffle
                    // (opensOptionalRepeatChoice above); paused_pick.h has no plain Shuffle entry otherwise.
                    modeFlow.plain = plainBeforeLink && (flow.headLink || flow.earlier == QLatin1String("shuffle"));
                } else if (!modeFlow.remembers && !chainProducesRemembered(name, face.svars)) {
                    for (const QString &other : modes) {
                        if (other.trimmed() != name && chainProducesRemembered(other, face.svars) &&
                            isOptionalRepeat(ScriptAbility::parse(face.svars.value(other.trimmed())))) {
                            modeFlow.remembers = true;
                            modeFlow.remembersCards = true;
                            modeFlow.rememberedPlanned = true;
                        }
                    }
                }
            }
            if (ability.api == QLatin1String("Charm") && ability.kind == QLatin1String("SP") &&
                modeLink.has(QStringLiteral("ModeCost"))) {
                const ModeCostSpec modeCost = ModeCostSpec::parse(modeLink);
                if (!modeCost.valid) {
                    reasons.append(modeCost.reasons);
                }
                modeLink = stripModeCost(modeLink);
            }
            if (pawprint) {
                if (pawprintWeight(modeLink) < 1) {
                    reasons.append(QStringLiteral("param:Charm.Pawprint"));
                }
                modeLink = stripModeCost(modeLink); // also drops the mode's Pawprint$
            }
            if (ability.api == QLatin1String("Charm") && modeLink.api == QLatin1String("RepeatEach")) {
                // t8-990: a RepeatEach heading a mode starts with an empty remembered set unless a sibling mode
                // (or its chain) remembers or imprints something.
                bool siblingRemembers = false;
                for (const QString &other : modes) {
                    if (other.trimmed() != name && chainProducesRemembered(other, face.svars)) {
                        siblingRemembers = true;
                    }
                }
                if (!siblingRemembers) {
                    modeLink.params.append({QString::fromLatin1(kCharmModeFirst), QStringLiteral("True")});
                }
            }
            checkChain(face, modeLink, reasons, modeTargeted, modeChosen, modeFlow, depth + 1, triggerScope,
                       manualReasons);
            flow.plain = flow.plain && modeFlow.plain;
            if (flow.hand.isEmpty()) {
                flow.hand = modeFlow.hand;
            }
            if (flow.board.isEmpty()) {
                flow.board = modeFlow.board;
            }
            flow.writes.merge(modeFlow.writes);
            flow.writesBesideChosenMove.merge(modeFlow.writes);
        }
    }
    if (ability.api == QLatin1String("GenericChoice") && ability.has(QStringLiteral("FallbackAbility"))) {
        // DR2h: the fallback is one more branch, run when no choice can be done. The chooser is the player the
        // branch runs for, so `Player.IsRemembered` in it names them (a bare `Remembered` only with TempRemember$).
        const QString fallback = ability.param(QStringLiteral("FallbackAbility")).trimmed();
        if (!face.svars.contains(fallback)) {
            reasons.append(QStringLiteral("svar-missing:") + fallback);
        } else {
            // The fallback is spliced in after the link, so it reads the chain's earlier targets too
            // (`ParentTarget` in it names the latest targeted link's target, as in the choices above).
            int fallbackTargeted = targeted + (ability.has(QStringLiteral("ValidTgts")) ? 1 : 0);
            bool fallbackChosen = playerChosen;
            ChainFlow fallbackFlow = flow;
            ScriptAbility fallbackLink = ScriptAbility::parse(face.svars.value(fallback));
            fallbackLink = bindTempRememberedChooser(fallbackLink, -1, ability.has(QStringLiteral("TempRemember")));
            fallbackFlow.tempChooser = true;
            fallbackFlow.tempChooserBare = ability.has(QStringLiteral("TempRemember"));
            checkChain(face, fallbackLink, reasons, fallbackTargeted, fallbackChosen, fallbackFlow, depth + 1,
                       triggerScope, manualReasons);
        }
    }
    if (ability.api == QLatin1String("RollDice") || ability.api == QLatin1String("FlipCoin")) {
        // DICE-AND-COINS: like Charm modes, each result branch is checked on its own; the server rolls while it plans
        // the chain and splices in the one the result picks.
        const DiceSpec dice = DiceSpec::parse(ability);
        const ChainFlow before = flow; // one result runs one branch
        for (const QString &name : dice.branchNames()) {
            if (!face.svars.contains(name)) {
                reasons.append(QStringLiteral("svar-missing:") + name);
                continue;
            }
            // L6a: a branch reads the flip's own target through Defined$ Targeted.
            // P4a: so does the chain's earlier target (RollDice result branches).
            int branchTargeted = targeted + (ability.has(QStringLiteral("ValidTgts")) ? 1 : 0);
            bool branchChosen = playerChosen;
            ChainFlow branchFlow = flowAfterLink(before, ability);
            checkChain(face, ScriptAbility::parse(face.svars.value(name)), reasons, branchTargeted, branchChosen,
                       branchFlow, depth + 1, triggerScope, manualReasons);
            if (flow.hand.isEmpty()) {
                flow.hand = branchFlow.hand;
            }
            if (flow.board.isEmpty()) {
                flow.board = branchFlow.board;
            }
            flow.writes.merge(branchFlow.writes);
            flow.writesBesideChosenMove.merge(branchFlow.writes);
        }
    }
    if (ability.api == QLatin1String("Vote") && ability.has(QStringLiteral("VotePlayer"))) {
        // VOTE-PLAYER: a RepeatEach over players with AmountFromVotes$ reads each player's votes.
        flow.votedPlayers = true;
    }
    if (ability.api == QLatin1String("Vote") && ability.has(QStringLiteral("VoteCard")) &&
        ability.param(QStringLiteral("RememberVotedObjects")).trimmed() == QLatin1String("True")) {
        // VOTE-COUNTS: the links after a card vote that kept every voted card read them as Remembered, and a
        // RepeatEach's AmountFromVotes$ reads their counts.
        flow.remembers = true;
        flow.remembersCards = true;
        flow.votedObjects = true;
    }
    if (ability.api == QLatin1String("RepeatEach") && ability.has(QStringLiteral("RepeatPlayers")) &&
        playerLoopClearsRemembered(ability, face.svars)) {
        flow.loopClearedPlayers = true;
    }
    if (ability.api == QLatin1String("Repeat") || ability.api == QLatin1String("RepeatEach")) {
        // REPEAT-MEMORY: the subchain runs in this resolve, so what it remembers feeds the links after the Repeat
        // (Dance with Calamity: exiling cards in a Repeat, then casting them from Remembered). The subchain's
        // remember forms plan the cards themselves, so a later gate may read them at step time.
        const QString sub = ability.param(QStringLiteral("RepeatSubAbility")).trimmed();
        const ScriptAbility subLink = ScriptAbility::parse(face.svars.value(sub));
        if (subLink.isValid() && chainRemembers(face, subLink)) {
            flow.remembers = true;
            flow.remembersCards = true;
            if (plansRememberedCards(subLink)) {
                flow.rememberedPlanned = true;
            }
        }
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec xSpec = TargetSpec::parseWithSVars(ability.param(QStringLiteral("ValidTgts")), &face.svars);
        // SELX: the variable the selector names (X today, any SVar with allowNamedVar) may be a trigger-remembered
        // mana value; the chain only fills it when the trigger event carries a card.
        const QString xVar = xSpec.cards.xVar;
        if (xSpec.cards.usesX() && !xVar.isEmpty() && face.svars.contains(xVar) &&
            CountExpr::parseAmount(xVar, face.svars).usesTriggerRememberedCmc() && !flow.hasRememberedCmc &&
            !(flow.hasRememberedCards &&
              face.svars.value(xVar).trimmed() == QLatin1String("TriggerRemembered$CardPower"))) {
            reasons.append(QStringLiteral("valid:cmcLEX"));
        }
    }
    if (ability.api == QLatin1String("ChangeZone") && ability.has(QStringLiteral("ReturnAbility")) &&
        !returnAbilityRuns(face, ability.param(QStringLiteral("ReturnAbility")).trimmed())) {
        reasons.append(QStringLiteral("param:ChangeZone.ReturnAbility"));
    }
    if (ability.api == QLatin1String("ImmediateTrigger")) {
        const QString condDefined = ability.param(QStringLiteral("ConditionDefined")).trimmed();
        if ((condDefined == QLatin1String("Remembered") || condDefined == QLatin1String("RememberedLKI")) &&
            !flow.remembers && !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.ConditionDefined"));
        }
        const bool carriesSpellCmc =
            ability.param(QStringLiteral("RememberObjects")).trimmed() == QLatin1String("TriggeredCardLKICopy");
        // The spell's mana value rides in only from a SpellCast event; an entering permanent is the event card the
        // reflexive trigger can carry instead (Remnant of the Rising Star).
        if (carriesSpellCmc && !flow.insideSpellCast && !triggerScope.hasTriggeredCard) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.RememberObjects"));
        }
        const QString execute = ability.param(QStringLiteral("Execute")).trimmed();
        if (!execute.isEmpty() && face.svars.contains(execute)) {
            int refTargeted = 0;
            bool refChosen = false;
            ChainFlow refFlow;
            refFlow.plain = false; // F1-6: the resolver never pauses an immediate trigger
            refFlow.hasRememberedCmc = carriesSpellCmc && flow.insideSpellCast;
            // The reflexive chain runs inside the same resolve and reads the same resolve memory (the handler is
            // handed the holder's remembered cards), so what the parent chain already remembered is in hand.
            // RememberSVarAmount$ carries a number into the reflex trigger as its remembered amount.
            refFlow.remembers = flow.remembers || ability.has(QStringLiteral("RememberSVarAmount"));
            // The parent chain's cards are stored on the holder when it runs and the reflex guard reads them from
            // there, so a planned set's properties are readable too; a pending one stays pending.
            refFlow.rememberedPlanned = flow.rememberedPlanned;
            refFlow.rememberedPending = flow.rememberedPending;
            refFlow.rememberedMayMissPlayers = flow.rememberedMayMissPlayers;
            // The reflexive trigger carries the remembered cards themselves (checkImmediateTrigger vets the chain).
            // DR2j: so does the parent link's target (Targeted), the attacker that set the trigger off, the card
            // chosen earlier (ChosenCard), the sacrificed / discarded cards and the named players; each needs the
            // object to exist where this link runs, else the chain's reads of it stay refused.
            const QString carried = ability.param(QStringLiteral("RememberObjects")).trimmed();
            bool anyRemembered = false;
            bool anyTargeted = false;
            bool anyAttacker = false;
            bool anyPlayer = false;
            bool anyChosenCard = false;
            bool anySacrificed = false;
            bool anyDiscarded = false;
            bool anyTriggeredCard = false;
            for (const QString &raw : carried.split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
                const QString form = raw.trimmed().section(QLatin1Char('.'), 0, 0);
                anyRemembered = anyRemembered || form == QLatin1String("Remembered") ||
                                form == QLatin1String("RememberedCard") || form == QLatin1String("RememberedLKI");
                anyTargeted = anyTargeted || form == QLatin1String("Targeted") || form == QLatin1String("ParentTarget");
                anyAttacker = anyAttacker || form == QLatin1String("TriggeredAttacker") ||
                              form == QLatin1String("TriggeredAttackerLKICopy");
                anyPlayer = anyPlayer || form == QLatin1String("TargetedPlayer") ||
                            form == QLatin1String("TriggeredPlayer") || form == QLatin1String("ChosenPlayer") ||
                            form == QLatin1String("Remembered") || form == QLatin1String("Targeted") ||
                            form == QLatin1String("ParentTarget");
                anyChosenCard = anyChosenCard || form == QLatin1String("ChosenCard");
                anySacrificed = anySacrificed || form == QLatin1String("Sacrificed");
                anyDiscarded = anyDiscarded || form == QLatin1String("Discarded");
                anyTriggeredCard = anyTriggeredCard || form == QLatin1String("TriggeredCardLKICopy");
            }
            if (anyRemembered) {
                refFlow.remembers = flow.remembers || readsStoredMemory(face);
            }
            // The carried set is only known to hold cards when the chain (or the stored memory) really remembers
            // them; nothing remembered, or players only, leaves it empty and TriggerRemembered$CardPower would read 0.
            refFlow.hasRememberedCards = anyRemembered && refFlow.remembers && !flow.remembersPlayers;
            if (anyTargeted) {
                refFlow.remembers = refFlow.remembers || (flow.parentTargets && flow.parentLoneTarget) ||
                                    // The reflex link's own target rides along too: RememberObjects$ Targeted
                                    // gathers it into the offer (Behemoth of Vault 0).
                                    ability.has(QStringLiteral("ValidTgts"));
            }
            if (anyAttacker) {
                refFlow.remembers = refFlow.remembers || triggerScope.hasTriggeredAttacker;
            }
            if (anyTriggeredCard) {
                // The entering permanent is the event card the reflexive chain reads as DelayTriggerRememberedLKI.
                refFlow.remembers = refFlow.remembers || triggerScope.hasTriggeredCard;
            }
            if (anyChosenCard) {
                refFlow.remembers = refFlow.remembers || flow.choseCard;
            }
            if (anySacrificed) {
                refFlow.remembers = refFlow.remembers || flow.sacRecorded;
            }
            if (anyDiscarded) {
                refFlow.remembers = refFlow.remembers || flow.remembers || flow.discardRecorded;
            }
            if (anyPlayer) {
                refFlow.remembersPlayers =
                    flow.remembersPlayers || triggerScope.hasTriggeredPlayer || flow.parentTargets || playerChosen;
            }
            // TriggerAmount$ gives the reflexive trigger's event the number its Execute$ chain reads as
            // `TriggerCount$Amount`. The reflex offer token carries the spawner's record, so `Spawner>`-prefixed
            // (and bare) Triggered* names still read what the spawning trigger supplied.
            TriggerScope refScope = triggerScope;
            refScope.hasSpawner = true;
            refScope.hasTriggerAmount = ability.has(QStringLiteral("TriggerAmount"));
            checkChain(face, ScriptAbility::parse(face.svars.value(execute)), reasons, refTargeted, refChosen, refFlow,
                       depth + 1, refScope, manualReasons);
        }
    }
    // EXILED-WITH-DIG: only ChangeZone and ChangeZoneAll record what they exile, so a host whose Dig exiles has an
    // incomplete exile record; the server refuses to resolve a read of it (exiledWithSourceCards).
    if (ability.param(QStringLiteral("RememberObjects")).contains(QLatin1String("ExiledWithSource"))) {
        const auto digExiles = [](const ScriptAbility &line) {
            return line.api == QLatin1String("Dig") &&
                   line.param(QStringLiteral("DestinationZone")).trimmed() == QLatin1String("Exile");
        };
        if (std::any_of(face.abilities.cbegin(), face.abilities.cend(), digExiles) ||
            std::any_of(face.svars.cbegin(), face.svars.cend(),
                        [&](const QString &line) { return digExiles(ScriptAbility::parse(line)); })) {
            reasons.append(QStringLiteral("param:Effect.RememberObjects.ExiledWithSource"));
        }
    }
    // REMEMBERED-PLAY: a `Valid$` without IsRemembered plus a `ValidZone$` picks from a zone (Baral's Expertise) and
    // reads no remembering. The exiled-with store is the exception: the handler reads it, so a selector naming it
    // may also filter on IsRemembered (Elite Arcanist).
    const bool playExiledWith =
        namesPositiveTerm(ability.param(QStringLiteral("Valid")), QStringLiteral("ExiledWithSource")) &&
        ability.param(QStringLiteral("ValidZone")).trimmed() == QLatin1String("Exile");
    const bool playZonePool =
        ability.has(QStringLiteral("Valid")) && ability.has(QStringLiteral("ValidZone")) &&
        (!namesPositiveTerm(ability.param(QStringLiteral("Valid")), QStringLiteral("IsRemembered")) || playExiledWith);
    // PLAY-SELF / PLAY-EXILE: these name the source card or cards kept on it, not a remembering of this chain.
    // PLAY-LINKS: TopOfLibrary, the trigger's own card, the source's attachments and an earlier target are read from
    // the context or the board too; Remembered.ExiledWithSource reads the source's exiled-with records when nothing was
    // remembered. A form the handler can't read is refused there.
    static const QStringList playKept = {"Self",
                                         "ChosenCard",
                                         "Imprinted",
                                         "ExiledWith",
                                         "TopOfLibrary",
                                         "TriggeredCard",
                                         "Enchanted",
                                         "Equipped",
                                         "Targeted",
                                         "ExiledWithSource",
                                         "Remembered.ExiledWithSource"};
    // COPY-FROM-NAME: the card to copy is the one with the name chosen earlier; nothing names it in Defined$.
    const bool playChosenName = ability.param(QStringLiteral("CopyFromChosenName")).trimmed() == QLatin1String("True");
    // PLAY-VALIDEXILE: a pool of the cards in exile a selector accepts (Spellweaver Helix); the shared Defined
    // resolver reads it, so it needs no remembering of this chain.
    const QString playDefined = ability.param(QStringLiteral("Defined")).trimmed();
    const bool playValidExile =
        playDefined.startsWith(QLatin1String("ValidExile ")) && DefinedSpec::parse(playDefined).isSupported();
    // PLAY-SELF: a bare Play casts its source (or what an earlier link remembered).
    const bool playBare = ability.param(QStringLiteral("Defined")).isEmpty() && !ability.has(QStringLiteral("Valid")) &&
                          !ability.has(QStringLiteral("ValidZone")) && !ability.has(QStringLiteral("ValidTgts"));
    // NOTED-PLAY: a copy of the card an Animate of this face noted on the permanent (RememberObjects$).
    const bool playNoted = ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("RememberedLKI") &&
                           ability.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True") &&
                           std::any_of(face.svars.cbegin(), face.svars.cend(), [](const QString &line) {
                               return line.startsWith(QLatin1String("DB$ Animate")) &&
                                      line.contains(QLatin1String("RememberObjects$ RememberedLKI"));
                           });
    // PLAY-TARGETED: a `ValidTgts$` + `TgtZone$ Graveyard|Exile` Play casts the card the caster arrowed, not a
    // remembered one (the same shape play.cpp accepts: no Defined$/Valid$/ValidZone$, no copy). Other forms keep the
    // veto.
    const QString playTgtZone = ability.param(QStringLiteral("TgtZone")).trimmed();
    const bool playTargeted = ability.has(QStringLiteral("ValidTgts")) &&
                              (playTgtZone == QLatin1String("Graveyard") || playTgtZone == QLatin1String("Exile")) &&
                              !ability.has(QStringLiteral("Defined")) && !ability.has(QStringLiteral("Valid")) &&
                              !ability.has(QStringLiteral("ValidZone")) &&
                              ability.param(QStringLiteral("CopyCard")).trimmed() != QLatin1String("True");
    // PLAY-STORED-MEMORY: `Defined$ Remembered` reads what the permanent kept from an earlier resolve (a card its
    // ETB replacement exiled); the server's Play reads that stored set.
    const bool playReadsStored =
        (playDefined == QLatin1String("Remembered") || playDefined.startsWith(QLatin1String("Remembered."))) &&
        readsStoredMemory(face);
    if (ability.api == QLatin1String("Play") && !flow.remembers && !playZonePool && !playNoted && !playTargeted &&
        !playChosenName && !playBare && !playValidExile && !playReadsStored &&
        !playKept.contains(ability.param(QStringLiteral("Defined")).trimmed())) {
        reasons.append(QStringLiteral("param:Play.nothing-remembered"));
    }
    // PLAY-CONTROLLER: the caster Controller$ names must be in the chain: a trigger-named or targeted player from
    // the offered trigger / an earlier arrow, or the remembered cards' owner/controller from a remembering link (the
    // chosen-player form is judged in play.cpp).
    if (ability.api == QLatin1String("Play") && ability.has(QStringLiteral("Controller"))) {
        const QString who = ability.param(QStringLiteral("Controller")).trimmed();
        const PlayerSpec spec = PlayerSpec::parse(who);
        if (spec.usesTriggered() && !definedPlayerSupported(who, triggerScope)) {
            reasons.append(QStringLiteral("param:Play.Controller"));
        }
        if ((spec.kind == PlayerSpec::Kind::TargetedPlayer || spec.kind == PlayerSpec::Kind::TargetedController ||
             spec.kind == PlayerSpec::Kind::TargetedOwner) &&
            targeted == 0 && !ability.has(QStringLiteral("ValidTgts"))) {
            reasons.append(QStringLiteral("param:Play.Controller"));
        }
        if (ability.has(QStringLiteral("ValidTgts"))) {
            // The targeted player chooses what to cast, so the pool has to be that player's.
            const TargetSpec tgt = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
            const QString valid = ability.param(QStringLiteral("Valid")).trimmed();
            if (tgt.players == TargetSpec::None || !tgt.isSupported() ||
                !(valid.contains(QLatin1String("TargetedPlayerCtrl")) ||
                  valid.contains(QLatin1String("TargetedPlayerOwn")) ||
                  valid.contains(QLatin1String("ControlledBy Targeted")))) {
                reasons.append(QStringLiteral("param:Play.Controller"));
            }
        }
        if ((spec.kind == PlayerSpec::Kind::RememberedOwner || spec.kind == PlayerSpec::Kind::RememberedController) &&
            !flow.remembers && !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("param:Play.Controller"));
        }
    }
    // A mass phase-out reading `IsRemembered` needs an earlier link of this resolve that remembered the cards (the
    // server judges it unknown, and refuses, otherwise).
    if (ability.api == QLatin1String("Phases") && !flow.remembers &&
        ability.param(QStringLiteral("AllValid")).contains(QLatin1String("IsRemembered"))) {
        reasons.append(QStringLiteral("param:Phases.AllValid"));
    }
    if (ability.api == QLatin1String("CopyPermanent") && !flow.remembers &&
        ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered")) {
        reasons.append(QStringLiteral("defined:CopyPermanent.Remembered-without-producer"));
    }
    // REMEMBERED-DAMAGE-SOURCE: an earlier link (or the permanent's stored memory) must have remembered the card;
    // CARD-REF-DAMAGE-SOURCE: likewise for the chosen and imprinted cards.
    if ((ability.api == QLatin1String("DealDamage") || ability.api == QLatin1String("DamageAll")) &&
        !readsStoredMemory(face)) {
        const QString source = ability.param(QStringLiteral("DamageSource")).trimmed();
        if ((source == QLatin1String("Remembered") && !flow.remembers) ||
            (source == QLatin1String("ChosenCard") && !flow.choseCard) ||
            (source == QLatin1String("Imprinted") && !flow.imprints)) {
            reasons.append(QStringLiteral("defined:%1.%2-without-producer").arg(ability.api, source));
        }
    }
    if (takesDefinedCards(ability.api) && ability.has(QStringLiteral("Defined"))) {
        // DEFINED-S1: `Targeted` needs an arrow (this link's own `ValidTgts$` or an earlier link's), `ParentTarget`
        // the targeted link just before this one, `Remembered` an earlier link that remembers.
        const DefinedSpec defined = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
        if (defined.needsTarget()) {
            // `Targeted` reads every target the chain chose; `ParentTarget` the targeted link just before this one.
            // A link's own arrow also supplies `Targeted`, but only the exact form: a filtered or parent form would
            // name more (or other) cards than the handler's own-target path.
            const bool ancestorTarget = defined.usesParentTarget() ? flow.parentTargets : targeted > 0;
            const bool ownTarget =
                ability.has(QStringLiteral("ValidTgts")) && targeted == 0 && namesOwnTargetsExactly(defined, ability) &&
                (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players == TargetSpec::None ||
                 removesAllFromPermanentOrOpponent(ability));
            if (!ancestorTarget && !ownTarget) {
                reasons.append(QStringLiteral("defined:%1.%2-without-target").arg(ability.api, defined.form));
            }
        }
        // ChangeZone keeps its own Remembered handling (checkChangeZoneRemembered, refusing at resolve time).
        // F3-5: a chain of another ability remembered it onto this permanent: the resolver reads the stored cards.
        // `Valid <selector>` reads the same set through `IsRemembered`.
        const bool readsRemembered = defined.needsRemembered();
        if (readsRemembered && !flow.remembers && ability.api != QLatin1String("ChangeZone") &&
            !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("defined:%1.Remembered-without-producer").arg(ability.api));
        }
        // COST-PAID-LKI: Sacrificed needs the card a cost paid or an earlier RememberSacrificed$ link.
        if (defined.usesSacrificed() && !flow.sacRecorded && !flow.rememberedSacrificed && !flow.unlessSacrificed) {
            reasons.append(QStringLiteral("defined:%1.%2-without-producer").arg(ability.api, defined.form));
        }
    }
    if (ability.api == QLatin1String("Draw") &&
        ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("OppNonRememberedOwner") &&
        !flow.remembers) {
        reasons.append(QStringLiteral("defined:Draw.Remembered-without-producer"));
    }
    if (ability.api == QLatin1String("Discard") &&
        ability.param(QStringLiteral("RememberDiscardingPlayers")).trimmed() == QLatin1String("True")) {
        flow.remembersPlayers = true;
    }
    // PLAYER-SUBJECTS: a player form that reads the remembered set needs a producer earlier in this chain (or the
    // source permanent's stored memory): a Discard RememberDiscardingPlayers / carried trigger for the remembered
    // players, any Remember* link for the cards a RememberedOwner/Controller names. Without one there is nobody to
    // name, and the resolve would refuse.
    if (ability.has(QStringLiteral("Defined"))) {
        const PlayerSpec remembered = PlayerSpec::parse(ability.param(QStringLiteral("Defined")));
        // A Discard in Mode$ Defined throws the remembered CARDS away (`DefinedCards$`, default Remembered), so its
        // `Defined$ Remembered` is not a player to name (Hint of Insanity: reveal, then discard the revealed set).
        const bool discardsRememberedCards =
            ability.api == QLatin1String("Discard") && discardModeIs(ability, "Defined");
        // `Remembered` names players only for the player APIs (and DealDamage's is the damaged cards: its own check
        // below).
        const bool rememberedPlayers =
            remembered.kind == PlayerSpec::Kind::IsRemembered ||
            (remembered.kind == PlayerSpec::Kind::RememberedPlayers && playerDefinedApis().contains(ability.api) &&
             ability.api != QLatin1String("DealDamage") && !discardsRememberedCards);
        if (rememberedPlayers && !flow.remembersPlayers &&
            !(flow.loopClearedPlayers && readsOnlyRememberedPlayers(ability, face.svars)) &&
            !triggerScope.hasRememberedPlayer && !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("defined:%1.%2-without-producer").arg(ability.api, remembered.form));
        }
        if ((remembered.kind == PlayerSpec::Kind::RememberedOwner ||
             remembered.kind == PlayerSpec::Kind::RememberedController) &&
            !flow.remembers && !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("defined:%1.%2-without-producer").arg(ability.api, remembered.form));
        }
        if ((remembered.kind == PlayerSpec::Kind::ImprintedController ||
             remembered.kind == PlayerSpec::Kind::ImprintedOwner) &&
            !flow.imprints && !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("defined:%1.%2-without-producer").arg(ability.api, remembered.form));
        }
        if (remembered.kind == PlayerSpec::Kind::ChosenCardController && !flow.choseCard && !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("defined:%1.%2-without-producer").arg(ability.api, remembered.form));
        }
    }
    // T5-TARGET-KEYS: TargetingPlayer$ / TargetsWithDefinedController$ read the same player table through
    // definedPlayerSupported, which has no chain context, so the forms that name an imprinted or chosen card need
    // the producer check here too (an earlier link, or the source permanent's stored memory).
    for (const QString &key : {QStringLiteral("TargetingPlayer"), QStringLiteral("TargetsWithDefinedController")}) {
        if (!ability.has(key) || !ability.has(QStringLiteral("ValidTgts"))) {
            continue;
        }
        if (key == QLatin1String("TargetsWithDefinedController") && ability.api == QLatin1String("ChangeZone")) {
            continue; // zone.cpp judges its own TargetsWithDefinedController
        }
        const PlayerSpec who = PlayerSpec::parse(ability.param(key));
        const bool needsImprint =
            who.kind == PlayerSpec::Kind::ImprintedController || who.kind == PlayerSpec::Kind::ImprintedOwner;
        const bool needsChosen = who.kind == PlayerSpec::Kind::ChosenCardController;
        if (((needsImprint && !flow.imprints) || (needsChosen && !flow.choseCard)) && !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("param:%1.%2-without-producer").arg(ability.api, key));
        }
    }
    // t8-671: `MakeCard | DefinedName$ ChosenCard` names the cards an earlier ChooseCard link chose.
    // Only a single plain pick of this chain is read: several picks (Amount$ > 1, a computed Amount$, ChooseEach$,
    // another chooser) name several cards, which the server's MakeCard does not conjure; stored memory is no producer.
    if (ability.api == QLatin1String("MakeCard") && !flow.choseOneCard &&
        ability.param(QStringLiteral("DefinedName")).trimmed() == QLatin1String("ChosenCard")) {
        reasons.append(QStringLiteral("param:MakeCard.DefinedName"));
    }
    // t8-672: `MakeCard | DefinedName$ Remembered` names the cards an earlier link of this chain remembered.
    if (ability.api == QLatin1String("MakeCard") && !flow.remembers &&
        ability.param(QStringLiteral("DefinedName")).trimmed() == QLatin1String("Remembered")) {
        reasons.append(QStringLiteral("param:MakeCard.DefinedName"));
    }
    // DAMAGE-DEFINED: DealDamage is not in takesDefinedCards (its Defined$ also names players), so its own
    // Remembered-without-producer check sits here instead.
    if (ability.api == QLatin1String("DealDamage") &&
        DefinedSpec::parse(ability.param(QStringLiteral("Defined"))).kind == DefinedSpec::Remembered &&
        !flow.remembers && !flow.remembersPlayers && !readsStoredMemory(face)) {
        // FOREACH-OPPONENT: the opponents a FlipCoin ForEachPlayer$ remembered are the damaged players.
        reasons.append(QStringLiteral("defined:DealDamage.Remembered-without-producer"));
    }
    // S4c2: `DiscardValid$ Card.IsRemembered` picks among the cards an earlier link remembered.
    if (ability.api == QLatin1String("Discard") && !flow.remembers &&
        ability.param(QStringLiteral("DiscardValid")).contains(QLatin1String("IsRemembered"))) {
        reasons.append(QStringLiteral("valid:IsRemembered-without-producer"));
    }
    for (const auto &[key, value] : ability.params) {
        if (key.startsWith(QLatin1String("Imprint")) && value.trimmed() != QLatin1String("False")) {
            flow.imprints = true; // an earlier link imprints cards a later ImprintedController names
        }
        if (key.startsWith(QLatin1String("Remember")) && value.trimmed() != QLatin1String("False") &&
            // ChoosePlayer's RememberChosen writes a player, not a card: `Defined$ Remembered` (cards) is not
            // produced by it, so a later card read stays without a producer.
            !(ability.api == QLatin1String("ChoosePlayer") && key == QLatin1String("RememberChosen"))) {
            flow.remembers = true;
            // A key that names players alone (RememberDiscardingPlayers, RememberClasher, `RememberObjects$ You`)
            // leaves a set of players, not cards.
            const auto parts =
                key == QLatin1String("RememberObjects") ? rememberObjectParts(value) : QList<RememberObjectPart>{};
            const bool playersOnly =
                key == QLatin1String("RememberDiscardingPlayers") || key == QLatin1String("RememberClasher") ||
                (!parts.isEmpty() &&
                 std::all_of(parts.cbegin(), parts.cend(), [](const auto &part) { return part.player; }));
            flow.remembersCards = flow.remembersCards || !playersOnly;
            flow.lkiRecorded =
                flow.lkiRecorded || (ability.api == QLatin1String("Destroy") && key == QLatin1String("RememberLKI"));
            if (key == QLatin1String("RememberObjects")) {
                if (DefinedSpec::parse(value).kind == DefinedSpec::TriggeredSpellTapped &&
                    !triggerScope.hasTriggeredTappedCards) {
                    reasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, value.trimmed()));
                }
                // PLAYER-SUBJECTS: RememberObjects$ may name a player (TargetOnly's TargetedController, a
                // trigger's player, a chosen player). The resolve keeps those in its remembered-player set, so a
                // later `Player.IsRemembered` link reads them. Only the forms that name a player and nothing else
                // count: `Targeted` is a card in most links.
                const PlayerSpec who = PlayerSpec::parse(value);
                flow.remembersPlayers =
                    flow.remembersPlayers || who.kind == PlayerSpec::Kind::TargetedController ||
                    who.kind == PlayerSpec::Kind::TargetedOwner || who.kind == PlayerSpec::Kind::TriggeredPlayer ||
                    who.kind == PlayerSpec::Kind::TriggeredActivator || who.kind == PlayerSpec::Kind::ChosenPlayer;
            }
            if (key == QLatin1String("RememberSacrificed")) {
                flow.rememberedSacrificed = true;
            }
            if (key == QLatin1String("RememberClasher")) {
                // EFFECT-REMEMBERS-WHAT-IT-MOVED: the clash remembers the opposing clasher in the resolve's
                // remembered-player set (minigame_expand.h), which a later link names as a player.
                flow.remembersPlayers = true;
            }
            if (key == QLatin1String("RememberDamaged") && damageMayHitPlayers(ability)) {
                flow.rememberedMayMissPlayers = true;
                flow.rememberedDamagedPlayers = true;
            }
            if (key == QLatin1String("RememberAmount") && removesAllFromPermanentOrOpponent(ability) &&
                !std::any_of(ability.params.cbegin(), ability.params.cend(),
                             [](const auto &pair) { return pair.first.startsWith(QLatin1String("Condition")); })) {
                // The total is worked out while the chain is planned (no target: 0), like the redirected excess.
                flow.rememberedNumberPlanned = true;
            }
            if (key == QLatin1String("RememberRedirectedExcess") && ability.api == QLatin1String("DealDamage") &&
                !std::any_of(ability.params.cbegin(), ability.params.cend(),
                             [](const auto &pair) { return pair.first.startsWith(QLatin1String("Condition")); })) {
                flow.rememberedNumberPlanned = true;
            }
            // P6a/T5b: the producer plans the cards it remembers, wherever they end up; a later gate reads that set
            // when its step is reached. Token's remembered groups are the exception (they do not exist yet).
            if (plansRememberedCards(ability)) {
                flow.rememberedPlanned = true;
            } else {
                flow.rememberedPending = true;
            }
            if (linkMovesRememberedTargets(ability)) {
                flow.rememberedTargetsMoved = true;
            }
        }
        // IMPRINT-GATE: an earlier link imprints cards the resolver can read at step time (the source's imprinted
        // cards, plus the ones the plan keeps in game/effect_handler.h).
        if (plansImprintedCards(ability)) {
            flow.imprintedPlanned = true;
        }
    }
    // T8-935: a switched `UnlessCost$ Sac<..>` is the only way its effect happens, and the card the payer sacrifices is
    // the resolve's `Sacrificed` card for the links after it (the server records it when the payment is planned, and
    // an empty record when the payer declines).
    if (ability.has(QStringLiteral("UnlessCost"))) {
        const UnlessSpec paying = UnlessSpec::parse(ability, &face.svars);
        if (paying.isSupported() && paying.switched && paying.payer == UnlessSpec::Payer::You && paying.hasPart &&
            paying.extraParts.isEmpty() && paying.part.kind == QLatin1String("Sac") && paying.xText.isEmpty() &&
            // The record shares the resolve's remembered set: an earlier Remember producer would alias into it.
            !flow.rememberedPlanned && !flow.rememberedPending && !flow.rememberedSacrificed) {
            flow.unlessSacrificed = true;
        }
    }
    if (ability.api == QLatin1String("ChangeZone") &&
        ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("TargetedController") &&
        targeted == 0 &&
        !ability.has(QStringLiteral("ValidTgts"))) { // T8-908: the link's own target names the controller
        reasons.append(QStringLiteral("param:ChangeZone.DefinedPlayer"));
    }
    // Q2a: `DefinedPlayer$ Targeted / TargetedOwner` names the player an earlier link targeted (or the owner of its
    // card). Without one, and with no target of this link's own, there is nobody to read.
    if (ability.api == QLatin1String("ChangeZone") && !ability.has(QStringLiteral("ValidTgts")) && targeted == 0 &&
        (ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("Targeted") ||
         ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("TargetedOwner"))) {
        reasons.append(QStringLiteral("param:ChangeZone.DefinedPlayer"));
    }
    // R3b2: `DefinedPlayer$ RememberedOwner / RememberedController` is the owner (or controller) of the cards an
    // earlier link of the chain remembered (definedresolver resolves them); with no such link there is nobody to
    // name, and the resolve would refuse.
    if (ability.has(QStringLiteral("DefinedPlayer"))) {
        const PlayerSpec remembered = PlayerSpec::parse(ability.param(QStringLiteral("DefinedPlayer")));
        if ((remembered.kind == PlayerSpec::Kind::RememberedOwner ||
             remembered.kind == PlayerSpec::Kind::RememberedController) &&
            !flow.remembers && !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("param:%1.DefinedPlayer").arg(ability.api));
        }
    }
    // T6-CHOOSER-PLAYER-PARAMS-B: the same for `EffectOwner$ RememberedOwner / RememberedController` (or the
    // opponents of that player): the effect belongs to the cards' owner / controller, resolved the same way.
    if (ability.has(QStringLiteral("EffectOwner"))) {
        const PlayerSpec owner = PlayerSpec::parse(ability.param(QStringLiteral("EffectOwner")));
        const PlayerSpec named =
            owner.kind == PlayerSpec::Kind::OpponentOf ? PlayerSpec::parse(owner.innerForm) : owner;
        // `RememberedOwner.Opponent` reads the players an earlier link remembered, and only when the set holds
        // players alone: a cards-only or mixed set stays refused.
        if (PlayerSpec::isRememberedOpponentWord(ability.param(QStringLiteral("EffectOwner"))) &&
            (!earlierRemembersPlayers || earlierRemembersCards)) {
            reasons.append(QStringLiteral("param:Effect.EffectOwner"));
        }
        if ((named.kind == PlayerSpec::Kind::RememberedOwner || named.kind == PlayerSpec::Kind::RememberedController ||
             named.kind == PlayerSpec::Kind::IsRemembered || named.kind == PlayerSpec::Kind::RememberedPlayers) &&
            !flow.remembers && !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("param:Effect.EffectOwner"));
        }
        if ((named.kind == PlayerSpec::Kind::ImprintedOwner || named.kind == PlayerSpec::Kind::ImprintedController) &&
            !flow.imprints && !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("param:Effect.EffectOwner"));
        }
        // The player forms name remembered players, not cards: a link that remembers only cards (a creature
        // DealDamage's RememberDamaged) leaves the resolve nobody to name.
        if ((named.kind == PlayerSpec::Kind::IsRemembered || named.kind == PlayerSpec::Kind::RememberedPlayers) &&
            flow.remembers && !flow.remembersPlayers && !flow.rememberedDamagedPlayers &&
            !triggerScope.hasRememberedPlayer && !readsStoredMemory(face)) {
            reasons.append(QStringLiteral("param:Effect.EffectOwner"));
        }
    }
    if (ability.api == QLatin1String("ChangeZone")) {
        // CHANGEZONE-V6: the players a move names by trigger record or by the parent link's target must exist in the
        // chain.
        for (const QString &key : {QStringLiteral("DefinedPlayer"), QStringLiteral("TargetsWithDefinedController")}) {
            const QString who = ability.param(key).trimmed();
            const PlayerSpec spec = PlayerSpec::parse(who);
            if ((who == QLatin1String("ParentTarget") && targeted == 0) ||
                (who == QLatin1String("ParentTargetedController") &&
                 (!flow.parentTargets || !flow.parentLoneTarget)) || // the resolve reads one parent target
                (spec.usesTriggered() && !definedPlayerSupported(who, triggerScope)) ||
                spec.kind == PlayerSpec::Kind::OppNonTriggeredTarget) { // several players: the move wants one
                reasons.append(QStringLiteral("param:ChangeZone.") + key);
            }
            // J4c: `DefinedPlayer$ ChosenPlayer` is the player an earlier ChoosePlayer link of the chain picked.
            if (spec.kind == PlayerSpec::Kind::ChosenPlayer && !playerChosen) {
                reasons.append(QStringLiteral("param:ChangeZone.") + key);
            }
        }
    }
    if (ability.api == QLatin1String("Token") &&
        ability.param(QStringLiteral("TokenOwner")).trimmed() == QLatin1String("ParentTarget") &&
        (!flow.parentTargets || !flow.parentLoneTarget || ability.has(QStringLiteral("ValidTgts")))) {
        reasons.append(QStringLiteral("token-owner:ParentTarget")); // only a lone parent target
    }
    if (playerDefinedApis().contains(ability.api) &&
        ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ParentTarget") &&
        (!flow.parentTargets || !flow.parentLoneTarget || ability.has(QStringLiteral("ValidTgts")))) {
        const QString reason = QStringLiteral("defined:%1.ParentTarget").arg(ability.api); // only a lone parent target
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    if (grantsRememberedReader(ability, face.svars) && !flow.tokensRememberImprinted) {
        reasons.append(QStringLiteral("trigger:remembered"));
    }
    if (ability.api == QLatin1String("Token") &&
        ability.param(QStringLiteral("TokenRemembered")).trimmed() == QLatin1String("ExiledCards") &&
        ability.param(QStringLiteral("ImprintTokens")).trimmed() == QLatin1String("True")) {
        flow.tokensRememberImprinted = true;
    }
    if (ability.api == QLatin1String("Animate") &&
        ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ParentTarget") &&
        (!flow.parentTargets || flow.parentMayTargetPlayer || ability.has(QStringLiteral("ValidTgts")))) {
        // ParentTarget is the latest targeted link's own targets: the handler resolves that exact form, so a parent
        // link that took several permanents animates every one of them. A parent that may target a player can leave
        // no permanent to animate, so it stays manual.
        reasons.append(QStringLiteral("defined:Animate.ParentTarget"));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        ++targeted; // TGT-LINKS: each targeted link gets its own arrows (split by order or by a pick)
    }

    // A RepeatEach whose trailing SubAbility$ is its own RepeatSubAbility$ ends with the loop (checked as its body).
    const QString sub = trailingSubAbilityIsLoopBody(ability) ? QString() : ability.param(QStringLiteral("SubAbility"));
    flow.branchRoot = false; // a following link has this one before it too
    noteNumberChooser(flow, ability, &face.svars);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        // The latest targeted link, which ParentTarget names even across links that don't target.
        flow.parentTargets = true;
        flow.parentLoneTarget = !mayTakeSeveralTargets(ability);
        flow.parentMayTargetPlayer = mayTargetPlayer(ability);
        flow.parentRadiant = ability.param(QStringLiteral("Radiance")).trimmed() == QLatin1String("True");
    }
    if (sub.isEmpty()) {
        return;
    }
    if (!face.svars.contains(sub)) {
        reasons.append(QStringLiteral("svar-missing:") + sub);
        return;
    }
    ScriptAbility next = ScriptAbility::parse(face.svars.value(sub));
    if (flow.tempChooser) {
        // A link that remembers cards makes a bare `Remembered` in the links after it those cards, not the chooser.
        for (const auto &param : ability.params) {
            if (param.first.startsWith(QLatin1String("Remember")) && param.first != QLatin1String("Remembered")) {
                flow.tempChooserBare = false;
            }
        }
        next = bindTempRememberedChooser(next, -1, flow.tempChooserBare);
    }
    checkChain(face, next, reasons, targeted, playerChosen, flow, depth + 1, triggerScope, manualReasons);
}

void checkStatic(const CardFace &face,
                 const ScriptAbility &ability,
                 QStringList &reasons,
                 QStringList *manualReasons = nullptr)
{
    if (!ability.isValid()) {
        reasons.append(QStringLiteral("unparsed"));
        return;
    }
    if (statics::checkCombatRestriction(face, ability, reasons) || statics::checkHandSize(face, ability, reasons) ||
        statics::checkLandPlays(face, ability, reasons) || statics::checkUntapOther(face, ability, reasons) ||
        statics::checkRollAdjust(face, ability, reasons) || statics::checkPanharmonicon(face, ability, reasons) ||
        statics::checkCostModifier(face, ability, reasons) || statics::checkAlternativeCost(face, ability, reasons) ||
        statics::checkSpendRules(face, ability, reasons) || statics::checkMayPlay(face, ability, reasons) ||
        statics::checkMayLookAt(face, ability, reasons) || statics::checkCastRestriction(face, ability, reasons) ||
        statics::checkCantTarget(face, ability, reasons) || statics::checkCantAttach(face, ability, reasons) ||
        statics::checkManaConvert(face, ability, reasons)) {
        return;
    }
    if (ability.api == QLatin1String("CantRegenerate")) {
        // Mode$ CantRegenerate: the server skips a regeneration shield on a permanent the static covers.
        for (const QString &reason : CantRegenerateStatic::parse(ability).reasons) {
            reasons.append(QStringLiteral("static:CantRegenerate:") + reason);
        }
        return;
    }
    if (ability.api == QLatin1String("CantDraw") || ability.api == QLatin1String("CantSacrifice") ||
        ability.api == QLatin1String("CantExile") || ability.api == QLatin1String("CantPutCounter") ||
        ability.api == QLatin1String("IgnoreLegendRule") || ability.api == QLatin1String("CantPhaseIn") ||
        ability.api == QLatin1String("CantPhaseOut") || ability.api == QLatin1String("CantBecomeMonarch") ||
        ability.api == QLatin1String("CantBeCopied") || ability.api == QLatin1String("CantDiscard")) {
        // CANT-ACTION: a non-combat "can't" static. The server reads the board each time the action would happen, so
        // nothing is stored and the restriction ends with its source. A form it can't read is a reason.
        QStringList unread;
        if (ability.api == QLatin1String("CantDraw")) {
            const CantDrawStatic spec = CantDrawStatic::parse(ability);
            if (spec.commandZone) {
                unread.append(QStringLiteral("zone:Command")); // only an Effect's own static lives there
            }
            unread.append(spec.reasons);
        } else if (ability.api == QLatin1String("CantSacrifice") || ability.api == QLatin1String("CantExile")) {
            unread = CantSacrificeStatic::parse(ability).reasons;
        } else if (ability.api == QLatin1String("CantPutCounter")) {
            const CantPutCounterStatic spec = CantPutCounterStatic::parse(ability);
            if (spec.rememberedPlayer) {
                unread.append(QStringLiteral("valid:Player.IsRemembered")); // only an Effect remembers players
            }
            unread.append(spec.reasons);
        } else if (ability.api == QLatin1String("CantBecomeMonarch")) {
            unread = CantBecomeMonarchStatic::parse(ability).reasons;
        } else if (ability.api == QLatin1String("CantBeCopied")) {
            unread = CantBeCopiedStatic::parse(ability).reasons;
        } else if (ability.api == QLatin1String("CantDiscard")) {
            unread = CantDiscardStatic::parse(ability).reasons;
        } else if (ability.api == QLatin1String("CantPhaseIn") || ability.api == QLatin1String("CantPhaseOut")) {
            unread = CantPhaseStatic::parse(ability).reasons;
        } else {
            unread = IgnoreLegendRuleStatic::parse(ability).reasons;
        }
        for (const QString &reason : unread) {
            reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + reason);
        }
        return;
    }
    if (ability.api == QLatin1String("DrawFromBottom")) {
        // DRAW-FROM-BOTTOM: the server checks the board each time a card is drawn (drawsFromBottom), so nothing is
        // stored and the rule ends with its source. A form it can't read is a reason.
        const DrawFromBottomStatic spec = DrawFromBottomStatic::parse(ability);
        for (const QString &reason : spec.reasons) {
            reasons.append(QStringLiteral("static:DrawFromBottom:") + reason);
        }
        return;
    }
    if (ability.api == QLatin1String("OptionalAttackCost")) {
        // OPT-ATTACK-COST: "you may exert CARDNAME as it attacks. When you do, <Trigger$ SVar>": the chain is judged
        // like a trigger's.
        const OptionalAttackCost cost = OptionalAttackCost::parse(ability);
        for (const QString &reason : cost.reasons) {
            reasons.append(QStringLiteral("static:OptionalAttackCost:") + reason);
        }
        if (cost.isSupported() && !cost.triggerSvar.isEmpty()) {
            if (!face.svars.contains(cost.triggerSvar)) {
                reasons.append(QStringLiteral("svar-missing:") + cost.triggerSvar);
                return;
            }
            int targeted = 0;
            bool playerChosen = false;
            ChainFlow flow;
            checkChain(face, ScriptAbility::parse(face.svars.value(cost.triggerSvar)), reasons, targeted, playerChosen,
                       flow, 0, triggerScopeFor(TriggerSpec::Event::Attacks), manualReasons);
        }
        return;
    }
    if (ability.api == QLatin1String("OptionalCost")) {
        // STATIC-OPTIONAL-COST: the Defiler cycle ("you may pay N life as you cast <colour> permanent spells; they cost
        // one less of that colour"). The server can't know whether the payer pays the life, so it keeps auto-pay off
        // for a spell the static covers (considerCostStatic) and the payer prices it by hand. Any other additional
        // cost shape stays manual under the plain `static:OptionalCost` reason.
        static const QStringList kColors = {QStringLiteral("W"), QStringLiteral("U"), QStringLiteral("B"),
                                            QStringLiteral("R"), QStringLiteral("G")};
        static const QStringList kAllowed = {
            QStringLiteral("Mode"),       QStringLiteral("ValidCard"), QStringLiteral("ValidSA"),
            QStringLiteral("Activator"),  QStringLiteral("Cost"),      QStringLiteral("ReduceColor"),
            QStringLiteral("EffectZone"), QStringLiteral("Secondary"), QStringLiteral("Description")};
        static const QRegularExpression payLife(QStringLiteral("^PayLife<[1-9][0-9]*>$"));
        bool shaped = ability.param(QStringLiteral("Cost")).trimmed().contains(payLife) &&
                      kColors.contains(ability.param(QStringLiteral("ReduceColor")).trimmed()) &&
                      ability.param(QStringLiteral("ValidSA")).trimmed() == QLatin1String("Spell") &&
                      ability.param(QStringLiteral("Activator")).trimmed() == QLatin1String("You") &&
                      ValidSelector::parse(ability.param(QStringLiteral("ValidCard")).trimmed()).isSupported();
        for (const auto &param : ability.params) {
            const QString &key = param.first;
            if (!kAllowed.contains(key) && !key.startsWith(QLatin1String("AI"))) {
                shaped = false;
            }
        }
        if (ability.has(QStringLiteral("EffectZone")) &&
            ability.param(QStringLiteral("EffectZone")).trimmed() != QLatin1String("Battlefield")) {
            shaped = false;
        }
        // STATIC-OPTIONAL-COST: "as an additional cost to cast this spell, you may pay <cost>" on the spell itself
        // (Card.Self, a spell, from any zone). The payer pays by hand, so the server only keeps auto-pay off
        // (considerCostStatic); the resolve asks whether it was paid when the spell reads the answer.
        static const QStringList kSelfAllowed = {QStringLiteral("Mode"),       QStringLiteral("ValidCard"),
                                                 QStringLiteral("ValidSA"),    QStringLiteral("Cost"),
                                                 QStringLiteral("EffectZone"), QStringLiteral("Secondary"),
                                                 QStringLiteral("Description")};
        bool ownSpell = ability.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self") &&
                        ability.param(QStringLiteral("ValidSA")).trimmed() == QLatin1String("Spell") &&
                        !ability.param(QStringLiteral("Cost")).trimmed().isEmpty() &&
                        !ability.has(QStringLiteral("Activator")) && !ability.has(QStringLiteral("ReduceColor"));
        for (const auto &param : ability.params) {
            if (!kSelfAllowed.contains(param.first) && !param.first.startsWith(QLatin1String("AI"))) {
                ownSpell = false;
            }
        }
        if (ability.has(QStringLiteral("EffectZone")) &&
            ability.param(QStringLiteral("EffectZone")).trimmed() != QLatin1String("All")) {
            ownSpell = false;
        }
        if (!shaped && !ownSpell) {
            reasons.append(QStringLiteral("static:OptionalCost"));
        }
        return;
    }
    if (ability.api == QLatin1String("UnspentMana")) {
        // "You don't lose unspent [colour] mana as steps and phases end": the server never empties mana pools on its
        // own (counters persist until spent or changed by hand), so retention already holds. Only the known shape is
        // vouched for: ValidPlayer$ You (or absent: every player) and an optional single-colour ManaType$.
        static const QStringList kColors = {QStringLiteral("White"), QStringLiteral("Blue"),
                                            QStringLiteral("Black"), QStringLiteral("Red"),
                                            QStringLiteral("Green"), QStringLiteral("Colorless")};
        for (const auto &[key, value] : ability.params) {
            if (key == QLatin1String("ValidPlayer")) {
                if (value != QLatin1String("You") && value != QLatin1String("Player")) {
                    reasons.append(QStringLiteral("static:UnspentMana:ValidPlayer$ ") + value);
                }
            } else if (key == QLatin1String("ManaType")) {
                if (!kColors.contains(value)) {
                    reasons.append(QStringLiteral("static:UnspentMana:ManaType$ ") + value);
                }
            } else if (key != QLatin1String("Mode") && key != QLatin1String("Secondary") &&
                       !key.startsWith(QLatin1String("AI")) && !key.endsWith(QLatin1String("Description"))) {
                reasons.append(QStringLiteral("static:UnspentMana:") + key);
            }
        }
        return;
    }
    if (ability.api == QLatin1String("ManaBurn")) {
        // "A player losing unspent mana loses that much life": applies to every player when pools empty at the end of
        // steps and phases. Only the bare shape is vouched for; any further param stays manual.
        for (const auto &[key, value] : ability.params) {
            if (key != QLatin1String("Mode") && key != QLatin1String("Secondary") &&
                !key.startsWith(QLatin1String("AI")) && !key.endsWith(QLatin1String("Description"))) {
                reasons.append(QStringLiteral("static:ManaBurn:") + key);
            }
        }
        return;
    }
    if (ability.api == QLatin1String("PlotZone")) {
        // PLOT-ZONE: the top card of the controller's library may be plotted (read by Server_Player::onCardBeingMoved).
        for (const QString &reason : PlotZoneStatic::parse(ability).reasons) {
            reasons.append(QStringLiteral("static:PlotZone:") + reason);
        }
        return;
    }
    if (ability.api == QLatin1String("ForetellAnyTurn")) {
        // KW-FORETELL: "you may foretell cards from your hand on any player's turn". The server reads it when it
        // prices a foretell (Server_Player::onCardBeingMoved): ValidPlayer$ You is the static's controller, and an
        // absent one covers every player. Any other player form or parameter stays manual.
        for (const auto &[key, value] : ability.params) {
            if (key == QLatin1String("ValidPlayer")) {
                if (value != QLatin1String("You") && value != QLatin1String("Player")) {
                    reasons.append(QStringLiteral("static:ForetellAnyTurn:ValidPlayer$ ") + value);
                }
            } else if (key != QLatin1String("Mode") && key != QLatin1String("Secondary") &&
                       !key.startsWith(QLatin1String("AI")) && !key.endsWith(QLatin1String("Description"))) {
                reasons.append(QStringLiteral("static:ForetellAnyTurn:") + key);
            }
        }
        return;
    }
    if (ability.api == QLatin1String("CantBeBeamedUp")) {
        // BEAM-UP: nothing in the engine beams a permanent up (Forge's BeamUp action has no counterpart here), so the
        // prohibition already holds. Only the known shape is vouched for: a card selector in ValidCard$ and a
        // selector in ValidSA$; anything else stays manual.
        for (const auto &[key, value] : ability.params) {
            if (key == QLatin1String("ValidSA") && value.trimmed() == QLatin1String("Spell.KeywordSource")) {
                // Nothing in the engine beams a permanent up, so this filter is never tested; the exact word is
                // vouched for instead of being read as a card selector (which has no KeywordSource property).
                continue;
            }
            if (key == QLatin1String("ValidCard") || key == QLatin1String("ValidSA")) {
                const QString family =
                    key == QLatin1String("ValidCard") ? QStringLiteral("valid:") : QStringLiteral("valid_sa:");
                for (const QString &why : ValidSelector::parse(value).unsupported) {
                    reasons.append(QStringLiteral("static:CantBeBeamedUp:") + family + why);
                }
            } else if (!isIgnoredParam(key) && key != QLatin1String("Mode") && key != QLatin1String("Secondary") &&
                       key != QLatin1String("ValidPlayer")) {
                reasons.append(QStringLiteral("static:CantBeBeamedUp:param:") + key);
            }
        }
        return;
    }
    if (ability.api == QLatin1String("AttackVigilance")) {
        // ATTACK-VIGILANCE: "attacking doesn't cause creatures you control to tap this combat if EFFECTSOURCE is
        // untapped". The server reads the line when attackers tap: ValidCard$ picks the creatures, the gate
        // (IsPresent$ Card.EffectSource+untapped) decides whether it holds.
        static const QSet<QString> allowed = {"Mode", "ValidCard", "Description", "Secondary"};
        for (const auto &[key, value] : ability.params) {
            Q_UNUSED(value);
            if (!allowed.contains(key) && !StaticCondition::isGateKey(key) && !key.startsWith(QLatin1String("AI")) &&
                !key.endsWith(QLatin1String("Description"))) {
                reasons.append(QStringLiteral("static:AttackVigilance:param:") + key);
            }
        }
        for (const QString &why : ValidSelector::parse(ability.param(QStringLiteral("ValidCard"))).unsupported) {
            reasons.append(QStringLiteral("static:AttackVigilance:valid:") + why);
        }
        for (const QString &why : StaticCondition::parseParams(ability).reasons) {
            reasons.append(QStringLiteral("static:AttackVigilance:") + why);
        }
        return;
    }
    if (ability.api == QLatin1String("CantTransform")) {
        // CANT-TRANSFORM: the server reads the board each time a permanent would transform (canTransform): ValidCard$
        // picks the permanents, the gate keys decide whether the line holds. A form it can't read is a reason.
        static const QSet<QString> allowed = {"Mode", "ValidCard", "Description", "Secondary"};
        for (const auto &[key, value] : ability.params) {
            Q_UNUSED(value);
            if (!allowed.contains(key) && !StaticCondition::isGateKey(key) && !isIgnoredParam(key)) {
                reasons.append(QStringLiteral("static:CantTransform:param:") + key);
            }
        }
        for (const QString &why : ValidSelector::parse(ability.param(QStringLiteral("ValidCard"))).unsupported) {
            reasons.append(QStringLiteral("static:CantTransform:valid:") + why);
        }
        for (const QString &why : StaticCondition::parseParams(ability).reasons) {
            reasons.append(QStringLiteral("static:CantTransform:") + why);
        }
        return;
    }
    if (ability.api == QLatin1String("CountersRemain")) {
        // COUNTERS-REMAIN: the server keeps the card's counters when it leaves for a zone other than a hand or library.
        QStringList why;
        countersRemainStatic(ability, &why);
        for (const QString &reason : why) {
            reasons.append(QStringLiteral("static:CountersRemain:") + reason);
        }
        return;
    }
    if (ability.api == QLatin1String("WitherDamage") && rules::isWitherDamageStatic(ability)) {
        return; // the server reads it with the source's keywords (serverrules::witherDamageActive)
    }
    if (ability.api != QLatin1String("Continuous")) {
        reasons.append(QStringLiteral("static:") + ability.api);
        return;
    }
    statics::checkContinuous(face, ability, reasons, manualReasons);
}

bool witherDamageLineOk(const ScriptAbility &ability)
{
    if (ability.api != QLatin1String("WitherDamage")) {
        return false;
    }
    static const QSet<QString> allowed = {"Mode", "Description", "Secondary"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!allowed.contains(key) && !isIgnoredParam(key)) {
            return false;
        }
    }
    return true;
}

/// A `Static$ True` ChangesZone line that does nothing in this game: a Bookkeeping chain that only forgets the card
/// that set the line off, on a line about cards the source holds in memory. A remembered or imprinted card that moved
/// is a new object, so the server's own views (Server_Card::getRememberedCards / getImprintedCards) already drop it;
/// there is nothing to run and no reason to keep the card manual.
bool staticTriggerIsNoop(const CardFace &face, const ScriptAbility &trigger)
{
    static const QSet<QString> lineKeys = {"Origin",  "Destination",        "ValidCard", "Static",
                                           "Execute", "TriggerDescription", "Secondary", "TriggerZones"};
    if (trigger.api != QLatin1String("ChangesZone") || trigger.param(QStringLiteral("Static")).trimmed() != "True") {
        return false;
    }
    for (const auto &param : trigger.params) {
        if (!lineKeys.contains(param.first)) {
            return false;
        }
    }
    // Card.IsRemembered or Card.IsImprinted, alone or beside any other property (ExiledWithSource, YouCtrl, ...).
    const QStringList valid = trigger.param(QStringLiteral("ValidCard")).trimmed().split(QLatin1Char('.'));
    if (valid.size() != 2 || valid[0] != QLatin1String("Card")) {
        return false;
    }
    const QStringList props = valid[1].split(QLatin1Char('+'));
    const auto isHeld = [](const QString &p) { return p == "IsRemembered" || p == "IsImprinted"; };
    if (std::none_of(props.cbegin(), props.cend(), isHeld)) {
        return false;
    }
    // The chain: Cleanup links, or Bookkeeping links that only forget the triggered card; at least one forget.
    ScriptAbility link = ScriptAbility::parse(face.svars.value(trigger.param(QStringLiteral("Execute")).trimmed()));
    bool forgets = false;
    for (int depth = 0; depth < 8 && link.isValid(); ++depth) {
        if (link.api == QLatin1String("Bookkeeping") && link.kind == QLatin1String("DB")) {
            for (const auto &param : link.params) {
                const bool forget =
                    param.first == QLatin1String("ForgetObjects") || param.first == QLatin1String("ForgetImprinted");
                const bool namesSame =
                    param.first == QLatin1String("Defined") && param.second.trimmed() == QLatin1String("TriggeredCard");
                if (forget && param.second.trimmed() == QLatin1String("TriggeredCard")) {
                    forgets = true;
                } else if (param.first != QLatin1String("SubAbility") && !namesSame) {
                    return false;
                }
            }
        } else if (link.api != QLatin1String("Cleanup")) {
            return false;
        }
        const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty()) {
            return forgets;
        }
        link = ScriptAbility::parse(face.svars.value(next));
    }
    return false;
}

/// A `Static$ True` ChangesZone line on the permanent itself as it enters the battlefield whose chain is one
/// `AB$ PutCounter` on that permanent paying a Cost$ ("As CARDNAME enters, you may pay ...: it enters with N
/// counters"). The server offers it as an ordinary enters trigger, so the cost prompt is the usual one. Any other chain
/// (a target, a SubAbility, another effect) is not this shape and keeps the static refusal.
bool staticEntersCostOffer(const CardFace &face, const ScriptAbility &trigger)
{
    static const QSet<QString> lineKeys = {"Origin",  "Destination",        "ValidCard", "Static",
                                           "Execute", "TriggerDescription", "Secondary", "TriggerZones"};
    if (trigger.api != QLatin1String("ChangesZone") || trigger.param(QStringLiteral("Static")).trimmed() != "True" ||
        trigger.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        trigger.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self") ||
        !trigger.param(QStringLiteral("TriggerZones")).trimmed().isEmpty()) {
        return false;
    }
    for (const auto &param : trigger.params) {
        if (!lineKeys.contains(param.first)) {
            return false;
        }
    }
    const QString origin = trigger.param(QStringLiteral("Origin")).trimmed();
    if (!origin.isEmpty() && origin != QLatin1String("Any")) {
        return false;
    }
    const ScriptAbility root =
        ScriptAbility::parse(face.svars.value(trigger.param(QStringLiteral("Execute")).trimmed()));
    static const QSet<QString> rootKeys = {"Cost", "Defined", "CounterType", "CounterNum", "SpellDescription"};
    if (!root.isValid() || root.kind != QLatin1String("AB") || root.api != QLatin1String("PutCounter") ||
        root.param(QStringLiteral("Cost")).trimmed().isEmpty() ||
        root.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self")) {
        return false;
    }
    for (const auto &param : root.params) {
        if (!rootKeys.contains(param.first) && !isIgnoredParam(param.first)) {
            return false;
        }
    }
    return true;
}

/// A player word the offered trigger's event record carries (`TriggeredCardController`, `TriggeredActivator`, ...).
/// definedresolver::resolvePlayers reads these, so a memory link may name one.
bool triggerPlayerWord(const QString &value)
{
    return PlayerSpec::parse(value).usesTriggered();
}

/// Whether @p face names `IsCorrupted` (a player selector or `HasPropertyIsCorrupted` count) anywhere outside the
/// chain @p trigger runs: the abilities, statics and replacements, and every SVar the chain does not walk.
bool readsCorruptedOutsideChain(const CardFace &face, const ScriptAbility &trigger)
{
    QSet<QString> chain;
    for (QString name = trigger.param(QStringLiteral("Execute")).trimmed(); !name.isEmpty() && !chain.contains(name);
         name = ScriptAbility::parse(face.svars.value(name)).param(QStringLiteral("SubAbility")).trimmed()) {
        chain.insert(name);
    }
    auto names = [](const ScriptAbility &line) {
        for (const auto &param : line.params) {
            // A target selector is judged again as the spell resolves (CR 608.2b), so it reads the live board.
            if (param.first != QLatin1String("ValidTgts") && param.second.contains(QLatin1String("IsCorrupted"))) {
                return true;
            }
        }
        return false;
    };
    for (const QList<ScriptAbility> *lines : {&face.abilities, &face.statics, &face.replacements}) {
        if (std::any_of(lines->cbegin(), lines->cend(), names)) {
            return true;
        }
    }
    for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
        // A target count that counts the corrupted opponents is fixed as the spell is cast (CR 601.2c): the server
        // answers it from the cast-time snapshot, so only the other SVars that name IsCorrupted read the live board.
        if (chain.contains(it.key()) || !it.value().contains(QLatin1String("IsCorrupted"))) {
            continue;
        }
        const ScriptAbility link = ScriptAbility::parse(it.value());
        if (link.isValid() ? names(link) : !CountExpr::parseAmount(it.value(), face.svars).corruptedPlayerSet()) {
            return true;
        }
    }
    return false;
}

/// A Cleanup link of a `Static$ True` TurnBegin line that forgets what the permanent keeps between resolves (the
/// stored Remembered set another of its abilities writes and reads). The server runs it, so it is not bookkeeping
/// with nothing to run.
bool clearsStoredMemory(const CardFace &face, const ScriptAbility &trigger, const ScriptAbility &link)
{
    return trigger.api == QLatin1String("TurnBegin") && link.api == QLatin1String("Cleanup") &&
           link.param(QStringLiteral("ClearRemembered")).trimmed() == QLatin1String("True") && readsStoredMemory(face);
}

/// M1-2: a `Static$ True` chain the server can run at the end of the command with nobody to ask: every link is one of a
/// small set of effects, and none targets, chooses, is optional, or charges a cost. Anything else stays an ordinary
/// (or manual) trigger. @p remembers lets a chain an Effect hosts read the cards the Effect keeps as `Remembered`;
/// @p effectHosted leaves "the Effect exiles itself" to the end-trigger reading (effectTriggerEndsEffect).
bool staticChainAsksNothing(const CardFace &face,
                            const ScriptAbility &trigger,
                            bool remembers = false,
                            bool effectHosted = false)
{
    static const QSet<QString> apis = {"Effect",     "Animate",     "Pump",       "Draw",      "Intensify",
                                       "PutCounter", "Token",       "ChangeZone", "Sacrifice", "Phases",
                                       "Cleanup",    "Bookkeeping", "StoreSVar",  "Reveal",    "ImmediateTrigger",
                                       "AddTurn"};
    static const QSet<QString> asks = {"OptionalDecider",
                                       "Optional",
                                       "UnlessCost",
                                       "UnlessPayer",
                                       "Cost",
                                       "ValidTgts",
                                       "TargetMin",
                                       "TargetMax",
                                       "Choices",
                                       "ChoiceZone",
                                       "Chooser",
                                       "Hidden",
                                       "Reveal",
                                       "SacValid",
                                       "Defined",
                                       "TgtPrompt",
                                       "TargetsWithDefinedController"};
    ScriptAbility link = ScriptAbility::parse(face.svars.value(trigger.param(QStringLiteral("Execute")).trimmed()));
    bool doesSomething = false; // a Cleanup-only chain is bookkeeping with nothing to run
    for (int depth = 0; depth < 8 && link.isValid(); ++depth) {
        if (!apis.contains(link.api)) {
            return false;
        }
        doesSomething = doesSomething ||
                        (link.api != QLatin1String("Cleanup") && !(effectHosted && effectExileLink(link))) ||
                        clearsStoredMemory(face, trigger, link);
        for (const auto &param : link.params) {
            // Defined$ names who or what is acted on; only the printed player words are decided without asking.
            if (param.first == QLatin1String("Defined")) {
                const QString v = param.second.trimmed();
                const DefinedSpec named = DefinedSpec::parse(v);
                const bool triggerForm =
                    named.kind == DefinedSpec::Triggered || named.kind == DefinedSpec::TriggeredNew ||
                    named.kind == DefinedSpec::TriggeredAttacker || named.kind == DefinedSpec::TriggeredBlocker ||
                    named.kind == DefinedSpec::TriggeredTarget || named.kind == DefinedSpec::TriggeredSource;
                const bool kept = remembers && v == QLatin1String("Remembered");
                if (!kept && !triggerForm && !triggerPlayerWord(v) && v != QLatin1String("You") &&
                    v != QLatin1String("Self") && v != QLatin1String("TriggeredPlayer") &&
                    v != QLatin1String("Player")) {
                    return false;
                }
                continue;
            }
            if (link.api == QLatin1String("Bookkeeping")) {
                // Only the memory forms the resolve reads; NoteNumber$ and the noted-card resets stay manual.
                static const QSet<QString> memory = {"Defined",      "RememberObjects", "RememberAll", "RememberZone",
                                                     "ImprintCards", "ForgetObjects",   "SubAbility"};
                // A note write reads game-level state, not this trigger's memory: it stays with the spell chains.
                if (!memory.contains(param.first)) {
                    return false;
                }
                continue;
            }
            if (asks.contains(param.first) ||
                (param.first.contains(QLatin1String("Ability")) && param.first != QLatin1String("SubAbility"))) {
                return false;
            }
        }
        if (link.api == QLatin1String("Bookkeeping")) {
            // A memory form the resolve reads: the trigger's own objects (RememberObjects$), the players a board
            // property names (`Opponent.IsCorrupted`, Geth's Summons), a selector over a
            // zone (RememberAll$ with RememberZone$, judged by checkChain) or the cards an earlier link made
            // (ImprintCards$, judged there too). A forget needs no run.
            const QString remember = link.param(QStringLiteral("RememberObjects")).trimmed();
            // The players are kept as the spell is cast, but a target selector or a target count that names
            // `IsCorrupted` is judged on the live board when the spell resolves, so it would drift from them (a
            // player who lost poison in between). No such read is faked: the script stays manual.
            if (PlayerSpec::parse(remember).kind == PlayerSpec::Kind::IsCorrupted &&
                readsCorruptedOutsideChain(face, trigger)) {
                return false;
            }
            const bool readsRemember =
                !remember.isEmpty() && (DefinedSpec::parse(remember).isSupported() || triggerPlayerWord(remember) ||
                                        PlayerSpec::parse(remember).kind == PlayerSpec::Kind::IsCorrupted);
            const bool readsRememberAll = !link.param(QStringLiteral("RememberAll")).trimmed().isEmpty();
            const bool imprints = !link.param(QStringLiteral("ImprintCards")).trimmed().isEmpty();
            if (link.has(QStringLiteral("ForgetObjects")) || (!readsRemember && !readsRememberAll && !imprints)) {
                return false;
            }
        }
        const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty()) {
            return doesSomething;
        }
        link = ScriptAbility::parse(face.svars.value(next));
    }
    return false;
}

/// The SVars of @p face with every "the Effect exiles itself" link replaced by a no-op that keeps its SubAbility: the
/// server retires the Effect for that link instead of moving a card, so the chain is judged without it.
QMap<QString, QString> withoutEffectExileLinks(const QMap<QString, QString> &svars, const QString &execute)
{
    QMap<QString, QString> out = svars;
    QStringList pending{execute};
    while (!pending.isEmpty()) {
        const QString name = pending.takeFirst();
        if (!out.contains(name)) {
            continue;
        }
        const ScriptAbility link = ScriptAbility::parse(out.value(name));
        const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (effectExileLink(link)) {
            out.insert(name, next.isEmpty() ? QStringLiteral("DB$ Cleanup")
                                            : QStringLiteral("DB$ Cleanup | SubAbility$ ") + next);
        }
        if (!next.isEmpty()) {
            pending.append(next);
        }
    }
    return out;
}

/// The chain of a spec.staticRuns line as the server would run it: no other blocker on the line, the chain supported
/// and asking nothing. @p remembers is set for a line an Effect hosts: its chain may read the cards the Effect keeps.
/// @p effectHosted also lets a link that exiles the Effect itself pass: the server retires the Effect for it.
bool staticLineRuns(const CardFace &face,
                    const ScriptAbility &trigger,
                    const TriggerSpec &spec,
                    bool remembers = false,
                    bool effectHosted = false)
{
    if (!spec.staticRuns || !spec.unsupported.isEmpty() || staticTriggerIsNoop(face, trigger)) {
        return false;
    }
    // A gate (CheckSVar$, IsPresent$, ...) is judged from the watcher's controller when the offer is made. A run that
    // belongs to the moved card's controller would judge it as the wrong "you", so it stays manual.
    if (spec.triggerControllerIsCard && spec.gate.conditional) {
        return false;
    }
    const QString execute = trigger.param(QStringLiteral("Execute")).trimmed();
    if (execute.isEmpty() || !face.svars.contains(execute) ||
        !staticChainAsksNothing(face, trigger, remembers, effectHosted)) {
        return false;
    }
    CardFace scratch = face;
    if (effectHosted) {
        scratch.svars = withoutEffectExileLinks(face.svars, execute);
    }
    QStringList chainReasons;
    int targeted = 0;
    const bool enteredChoosing = entersChoosingPlayer(face);
    bool playerChosen = enteredChoosing;
    ChainFlow flow;
    flow.remembers = remembers;
    flow.remembersCards = remembers;
    flow.insideSpellCast = spec.event == TriggerSpec::Event::SpellCast;
    flow.insideDies = spec.event == TriggerSpec::Event::Dies;
    flow.triggerLifeAmount = triggerScopeForSpec(spec).hasLifeAmount;
    checkChain(scratch, UnlessSpec::fromTriggerCost(ScriptAbility::parse(scratch.svars.value(execute))), chainReasons,
               targeted, playerChosen, flow, 0, triggerScopeForSpec(spec));
    return chainReasons.isEmpty() && targeted == 0 && playerChosen == enteredChoosing;
}

/// Whether @p trigger of @p face is one the server offers for a permanent that is on the battlefield (an enters trigger
/// of the face itself, or a Phase trigger that fires from the battlefield) and executes a lone `DB$ ChooseDirection`
/// (no SubAbility): Mystic Barrier's "when it enters or at the beginning of your upkeep, choose left or right". Dies,
/// leaves and every other Mode are not: the permanent is gone by then, so it has nowhere to keep the choice.
bool loneDirectionChoiceTrigger(const CardFace &face, const ScriptAbility &trigger)
{
    const QString mode = trigger.api; // a `T:Mode$ X` line parses with kind "Mode" and api X
    const QString zones = trigger.param(QStringLiteral("TriggerZones")).trimmed();
    const bool enters = mode == QLatin1String("ChangesZone") &&
                        trigger.param(QStringLiteral("Destination")) == QLatin1String("Battlefield") &&
                        trigger.param(QStringLiteral("Origin")) != QLatin1String("Battlefield") &&
                        trigger.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self");
    // Only "at the beginning of your upkeep": any other step, or a trigger for another player, stays refused.
    const bool phase = mode == QLatin1String("Phase") && (zones.isEmpty() || zones == QLatin1String("Battlefield")) &&
                       trigger.param(QStringLiteral("Phase")).trimmed() == QLatin1String("Upkeep") &&
                       trigger.param(QStringLiteral("ValidPlayer")).trimmed() == QLatin1String("You");
    if (!enters && !phase) {
        return false;
    }
    const ScriptAbility execute = ScriptAbility::parse(face.svars.value(trigger.param(QStringLiteral("Execute"))));
    return execute.isValid() && execute.kind == QLatin1String("DB") &&
           execute.api == QLatin1String("ChooseDirection") &&
           execute.param(QStringLiteral("SubAbility")).trimmed().isEmpty();
}

/// A trigger the server can offer: an ETB or dies trigger on its own card or a watcher (see TriggerSpec) whose Execute$
/// chain the resolver supports. Anything else about the trigger is a reason it stays manual.
void checkTriggerImpl(const CardFace &face,
                      const ScriptAbility &trigger,
                      QStringList &reasons,
                      bool remembers,
                      bool allowStaticRun,
                      bool effectHosted,
                      bool remembersPlayers,
                      bool delayed,
                      QStringList *manualReasons)
{
    if (staticTriggerIsNoop(face, trigger)) {
        return;
    }
    const TriggerSpec spec = TriggerSpec::parse(trigger);
    reasons.append(spec.unsupported);
    // Only an Effect remembers the players this gate counts.
    if (spec.designation == TriggerSpec::DesignationCondition::RememberedPlayerCounters && !effectHosted) {
        reasons.append(QStringLiteral("trigger-param:") + trigger.api + QStringLiteral(".CheckDefinedPlayer"));
    }
    // A printed SpellCast trigger fills them from the board when the cast is judged (bindSpellX).
    const bool spellCastFillsRefs =
        !effectHosted && !delayed && spec.event == TriggerSpec::Event::SpellCast && spec.spellFilter.isSupported();
    if (const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
        (valid.contains(QLatin1String("With ValidExile")) ||
         (valid.contains(QLatin1String("With Valid")) && !spellCastFillsRefs))) {
        // No other trigger filter gets the cards of a `With Valid <selector>` reference.
        const QString reason = QStringLiteral("trigger-valid:") + valid;
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    // X binding (t8-191): a SpellCast ValidCard$ stat test against an SVar (`Card.cmcEQX`) is bound from the
    // watcher's own card when the cast is judged. An Effect-hosted trigger has no watcher card to count from, and
    // an SVar the count parser cannot read is no value either: both keep the ValidCard reason.
    // t8-697 / t8-742: `ChosenNumber` is the number the watcher kept as it entered. It is only answerable for a
    // printed trigger of a face whose enter choice stores it; otherwise the trigger would silently never be offered.
    bool xUnreadable = false;
    if (spec.spellFilter.usesX()) {
        const QString var = spec.spellFilter.xVar();
        const QString value = face.svars.value(var).trimmed();
        const bool builtIn = var == QLatin1String("ChosenNumber") && !face.svars.contains(var);
        if (builtIn || value.contains(QLatin1String("ChosenNumber"))) {
            xUnreadable = effectHosted || delayed || (!builtIn && value != QLatin1String("Count$ChosenNumber")) ||
                          !entersChoosingNumber(face);
        } else {
            xUnreadable = !spec.spellFilter.unreadableX(face.svars).isEmpty();
        }
    }
    if (spec.spellFilter.usesX() && ((effectHosted && !delayed) || xUnreadable)) {
        const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
        const QString reason = QStringLiteral("trigger-valid:") + (valid.isEmpty() ? QStringLiteral("Card") : valid);
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    // The same binding for a `ValidSA$` X compare (`Spell.ManaSpent LTX/GTX`): the watcher's SVar is read at the
    // cast; a missing or unreadable one, or an Effect-hosted trigger with no watcher card, keeps its ValidSA reason.
    if (spec.hasSpellAbilityFilter && spec.spellAbilityFilter.usesX() &&
        (effectHosted || !spec.spellAbilityFilter.unreadableX(face.svars).isEmpty())) {
        const QString reason = QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".ValidSA");
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    // A printed trigger has no remembered set when a spell or damage event is judged (only an Effect's or a delayed
    // trigger's watcher does), so `Remembered.<prop>` can't be answered there.
    if (!effectHosted && !delayed &&
        (spec.event == TriggerSpec::Event::SpellCast || spec.event == TriggerSpec::Event::DamageDone)) {
        for (const char *key : {"ValidCard", "ValidSource", "ValidTarget"}) {
            const QString valid = trigger.param(QString::fromLatin1(key)).trimmed();
            const QString reason = QStringLiteral("valid:") + valid;
            if (valid.startsWith(QLatin1String("Remembered.")) && !reasons.contains(reason)) {
                reasons.append(reason);
            }
        }
    }
    // HOST-STAT-X: a moved-card selector's X (`powerGTX`) is the watcher's own power or toughness: the SVar must say
    // so, and an Effect-hosted trigger has no watcher card to read it from.
    if (spec.validCard.usesX()) {
        const QString value = face.svars.value(spec.validCard.xVar).trimmed();
        // `powerEQChosen` / `cmcEQChosen` (and `Count$ChosenNumber` as the SVar): the number the watcher kept as it
        // entered, like the spell filter above; only a printed trigger of a face that stores it can answer.
        const bool chosen = (spec.validCard.xVar == QLatin1String("ChosenNumber") && value.isEmpty()) ||
                            value == QLatin1String("Count$ChosenNumber");
        const bool chosenReadable = chosen && !effectHosted && !delayed && entersChoosingNumber(face);
        if (!chosenReadable &&
            (effectHosted || chosen ||
             (value != QLatin1String("Count$CardPower") && value != QLatin1String("Count$CardToughness")))) {
            QString validText = trigger.param(QStringLiteral("ValidCard")).trimmed();
            if (validText.isEmpty()) {
                validText = trigger.param(QStringLiteral("ValidAttackers")).trimmed();
            }
            if (validText.isEmpty()) {
                validText = spec.validCard.source;
            }
            const QString reason = QStringLiteral("valid:") + validText;
            if (!reasons.contains(reason)) {
                reasons.append(reason);
            }
        }
    }
    // `AttackedTarget$ Opponent.lifeGTX`: the SVar the life is compared with must be one the server can evaluate.
    for (const QString &prop : spec.attacks.attacked.lifeProps()) {
        const QString operand = LifeComparison::parse(prop)->operand; // lifeProps() holds only parsed comparisons
        bool isNumber = false;
        operand.toInt(&isNumber);
        if (!isNumber &&
            (!face.svars.contains(operand) || !CountExpr::parseAmount(operand, face.svars).unsupported.isEmpty())) {
            const QString reason = QStringLiteral("trigger-param:") + trigger.api + QStringLiteral(".AttackedTarget");
            if (!reasons.contains(reason)) {
                reasons.append(reason);
            }
        }
    }
    // F3-10: a Phase trigger on `Player.IsRemembered` is judged by an Effect's own watcher (it alone knows the player).
    // A delayed trigger with `DelayedTriggerDefinedPlayer$ Targeted` carries that player, so it counts as remembering
    // one even when it carries no cards.
    const bool rememberedPlayerFilter = spec.player == TriggerSpec::PlayerFilter::Remembered ||
                                        spec.player == TriggerSpec::PlayerFilter::ControlsRememberedCard ||
                                        spec.player == TriggerSpec::PlayerFilter::ControlsRememberedCreature;
    if (spec.event == TriggerSpec::Event::Phase && rememberedPlayerFilter && !remembers &&
        trigger.param(QStringLiteral("DelayedTriggerDefinedPlayer")).trimmed() != QLatin1String("Targeted")) {
        reasons.append(QStringLiteral("trigger:remembered"));
    }
    // ACTIVATION-LIMIT: isIgnoredParam lets these through for activated abilities. A whole-number ActivationLimit$ is
    // counted per turn by the server's offers (TriggerSpec::activationLimit), and GameActivationLimit$ for the whole
    // game (TriggerSpec::gameActivationLimit); SorcerySpeed$ and any other limit keep the trigger manual, and the
    // final-chapter offer judges its own ActivationLimit$.
    const bool chapter =
        spec.event == TriggerSpec::Event::ChapterResolved || spec.event == TriggerSpec::Event::ChapterTriggered;
    for (const QString &key :
         {QStringLiteral("ActivationLimit"), QStringLiteral("SorcerySpeed"), QStringLiteral("Exhaust"),
          QStringLiteral("Boast"), QStringLiteral("GameActivationLimit"), QStringLiteral("ActivationPhases"),
          QStringLiteral("ActivationFirstCombat")}) {
        const QString reason = QStringLiteral("trigger-param:") + trigger.api + QLatin1Char('.') + key;
        const bool counted = (key == QLatin1String("ActivationLimit") && spec.activationLimit > 0) ||
                             (key == QLatin1String("GameActivationLimit") && spec.gameActivationLimit > 0);
        if (trigger.has(key) && !counted && !(chapter && key == QLatin1String("ActivationLimit")) &&
            !reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    // The intervening-if gate (CheckSVar$, IsPresent$, ...) is judged from the board: its SVar and any compare operand
    // must be expressions the evaluator reads. What it can't (a this-turn history count) keeps the trigger manual
    // behind this reason. Only a Phase gate is measured with the turn player's hand and life filled in
    // (phaseGateHolds); elsewhere a TriggeredPlayer$ count would read as unknown, so it stays unmeasurable.
    if (spec.gate.conditional) {
        const bool phaseGate = spec.event == TriggerSpec::Event::Phase;
        QStringList causes =
            spec.gate.isSupported() ? spec.gate.unmeasurable(face.svars, phaseGate) : spec.gate.reasons;
        // A trigger gate may look inside its controller's own library: the server lists it for that offer
        // (serverrules::gateConditionHolds), and only the count leaves. So a library count is measurable here.
        causes.removeAll(QStringLiteral("count:ValidLibrary"));
        // BLOCKER-ATTRIBUTION: an unreadable CountExpr or selector is that value's gap, not the gate's, so name it
        // instead of the parameter hiding it. An event-level unknown (TriggeredPlayer$ outside a phase, the library
        // the board never lists) stays with the gate.
        bool valueCause = false;
        for (const QString &cause : causes) {
            valueCause =
                valueCause ||
                (!cause.startsWith(QLatin1String("param:")) && cause != QLatin1String("count:TriggeredPlayer") &&
                 cause != QLatin1String("count:ValidLibrary") && !cause.startsWith(QLatin1String("svar-missing:")));
        }
        if (valueCause) {
            static const QStringList gateKeys = {
                QStringLiteral("CheckSVar"),           QStringLiteral("SVarCompare"),
                QStringLiteral("IsPresent"),           QStringLiteral("PresentCompare"),
                QStringLiteral("PresentZone"),         QStringLiteral("PresentPlayer"),
                QStringLiteral("PresentDefined"),      QStringLiteral("IsPresent2"),
                QStringLiteral("PresentCompare2"),     QStringLiteral("PresentZone2"),
                QStringLiteral("PresentPlayer2"),      QStringLiteral("CheckSecondSVar"),
                QStringLiteral("SecondSVarCompare"),   QStringLiteral("CheckThirdSVar"),
                QStringLiteral("ThirdSVarCompare"),    QStringLiteral("IsPresent3"),
                QStringLiteral("PresentCompare3"),     QStringLiteral("PresentZone3"),
                QStringLiteral("Condition"),           QStringLiteral("ConditionCheckSVar"),
                QStringLiteral("ConditionSVarCompare")};
            for (const QString &key : gateKeys) {
                reasons.removeAll(QStringLiteral("trigger-param:") + trigger.api + QLatin1Char('.') + key);
            }
            for (const QString &cause : causes) {
                if (!cause.startsWith(QLatin1String("svar-missing:")) && !reasons.contains(cause)) {
                    reasons.append(cause);
                }
            }
        } else if (spec.gate.isSupported() && !causes.isEmpty()) {
            const QString reason =
                QStringLiteral("trigger-param:") + trigger.api + QLatin1Char('.') +
                (spec.gate.hasSVarCheck ? QStringLiteral("CheckSVar") : QStringLiteral("PresentCompare"));
            if (!reasons.contains(reason)) {
                reasons.append(reason);
            }
        }
    }
    // Modes the server can't run yet are left at their own `trigger:<Mode>` gate; the chain is judged only for the
    // rest.
    const TriggerMode *mode = trigger.isValid() ? TriggerModeRegistry::instance().find(trigger.api) : nullptr;
    if (!mode || !mode->checksChain) {
        return;
    }
    const QString execute = trigger.param(QStringLiteral("Execute")).trimmed();
    if (execute.isEmpty() || !face.svars.contains(execute)) {
        reasons.append(QStringLiteral("svar-missing:") + execute);
        return;
    }
    if (spec.event == TriggerSpec::Event::TapsForMana && spec.staticMana) {
        // A triggered mana ability: the mana path adds its mana at once (manaBonuses), so it is judged there, not as a
        // chain.
        ScriptAbility effect = ScriptAbility::parse(face.svars.value(execute));
        if (effect.isValid() && effect.api == QLatin1String("RepeatEach")) {
            // The reflected mana once per card (manaBonuses reads the repeat); any other repeated effect is not mana.
            effect = ScriptAbility::parse(face.svars.value(effect.param(QStringLiteral("RepeatSubAbility")).trimmed()));
        }
        if (!effect.isValid() ||
            (effect.api != QLatin1String("Mana") && effect.api != QLatin1String("ManaReflected")) ||
            effect.kind == QLatin1String("Mode")) {
            reasons.append(QStringLiteral("trigger-mana:effect"));
            return;
        }
        // A printed line, or one an Effect's `Triggers$` holds (@p face then carries only the SVars). Any other
        // hosted line, and a delayed one, has no mana path.
        std::optional<ManaBonus> bonus;
        if (effectHosted && !delayed) {
            bonus = effectManaBonusOf(face, trigger);
        } else if (const qsizetype index = &trigger - face.triggers.constData();
                   index >= 0 && index < face.triggers.size()) {
            bonus = manaBonusOf(face, trigger);
        }
        if (!bonus) {
            reasons.append(QStringLiteral("trigger-mana:unread"));
        } else {
            for (const QString &why : bonus->unsupported) {
                reasons.append(QStringLiteral("trigger-mana:") + why);
            }
        }
        return;
    }
    if (spec.staticCleanup) {
        // `Static$ True` resolves without the stack. Only Cleanup chains are covered: they clear state the server does
        // not keep, so there is nothing to run. Any other effect stays manual.
        ScriptAbility link = ScriptAbility::parse(face.svars.value(execute));
        for (int depth = 0; depth < 8; ++depth) {
            const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
            if (link.api != QLatin1String("Cleanup")) {
                break;
            }
            if (clearsStoredMemory(face, trigger, link)) {
                break; // the server runs it (the permanent's stored memory), judged below like any static run
            }
            if (next.isEmpty()) {
                return;
            }
            link = ScriptAbility::parse(face.svars.value(next));
        }
        // M1-2: a line the server runs at the end of the command (staticLineRuns) is supported; a chain that asks a
        // question, or an event the runner doesn't cover, keeps the reason. Lines carried by an effect or granted to
        // a card (allowStaticRun false) are never run.
        const QString staticReason = QStringLiteral("trigger-param:") + trigger.api + QStringLiteral(".Static");
        // An as-enters cost line (staticEntersCostOffer) is offered like any enters trigger: the chain check below
        // judges its cost and effect.
        const bool entersCost = allowStaticRun && !effectHosted && staticEntersCostOffer(face, trigger);
        if (!entersCost && !(allowStaticRun && staticLineRuns(face, trigger, spec, remembers, effectHosted)) &&
            !reasons.contains(staticReason)) {
            // The static reason stays, and the chain is still judged so the dump shows its real blockers.
            reasons.append(staticReason);
        }
    }
    int targeted = 0;
    bool playerChosen = entersChoosingPlayer(face);
    ChainFlow flow;
    flow.remembers = remembers; // a delayed trigger carries cards its chain reads as Remembered
    flow.remembersCards = remembers;
    // ... or a player, read by a player effect (Draw). The carried form isn't known here; the resolve reads it
    // exactly (TriggerScope::hasRememberedPlayer) and refuses when no player was carried.
    flow.remembersPlayers = remembers || remembersPlayers;
    flow.insideSpellCast = spec.event == TriggerSpec::Event::SpellCast;
    flow.insideDies = spec.event == TriggerSpec::Event::Dies;
    flow.triggerLifeAmount = triggerScopeForSpec(spec).hasLifeAmount;
    // P3b: the Effect exiling itself is a retirement the server plans, so the chain is judged without that link.
    CardFace chainFace = face;
    if (effectHosted) {
        chainFace.svars = withoutEffectExileLinks(face.svars, execute);
    }
    TriggerScope scope = triggerScopeForSpec(spec);
    scope.hasSpawner = delayed;
    // G9a: the root link's own Cost$ is charged through the Unless payment (see UnlessSpec::fromTriggerCost).
    const ScriptAbility triggerRoot = ScriptAbility::parse(chainFace.svars.value(execute));
    // COST-PAID-LKI: the root link may pay a cost the server records (a sacrifice, discard or return), which a
    // reflexive chain then reads as `Remembered` (Surtland Flinger). Judged on the link as written, before
    // fromTriggerCost() moves the cost into the unless payment.
    flow.sacRecorded = costRecordsSacrifice(triggerRoot);
    flow.returnRecorded = costRecordsReturn(triggerRoot);
    flow.discardRecorded = costRecordsDiscard(triggerRoot);
    flow.tapRecorded = costRecordsTap(triggerRoot);
    checkChain(chainFace, UnlessSpec::fromTriggerCost(triggerRoot), reasons, targeted, playerChosen, flow, 0, scope,
               manualReasons);
}

void checkTrigger(const CardFace &face,
                  const ScriptAbility &trigger,
                  QStringList &reasons,
                  bool remembers = false,
                  bool allowStaticRun = true,
                  bool effectHosted = false,
                  bool remembersPlayers = false,
                  bool delayed = false,
                  QStringList *manualReasons = nullptr)
{
    checkTriggerImpl(face, trigger, reasons, remembers, allowStaticRun, effectHosted, remembersPlayers, delayed,
                     manualReasons);
}

} // namespace

bool triggerKeepsDirection(const CardFace &face, const ScriptAbility &trigger)
{
    return loneDirectionChoiceTrigger(face, trigger);
}

bool hasChosenDirectionStatic(const CardFace &face)
{
    for (const ScriptAbility &s : face.statics) {
        if (CombatRestriction::parse(s, face.svars).defenderNotNearestChosen) {
            return true;
        }
    }
    return false;
}

bool offeredTriggerKeepsDirection(const CardFace &face, int triggerIndex)
{
    return triggerIndex >= 0 && triggerIndex < face.triggers.size() &&
           triggerKeepsDirection(face, face.triggers[triggerIndex]) && hasChosenDirectionStatic(face);
}

bool isNonStackingEffect(const CardFace &face)
{
    return face.svars.value(QStringLiteral("NonStackingEffect"))
               .trimmed()
               .compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
}

bool isWitherDamageStatic(const ScriptAbility &ability)
{
    return witherDamageLineOk(ability);
}

bool linkPlansRememberedCards(const ScriptAbility &ability)
{
    return plansRememberedCards(ability);
}

bool branchArmAsks(const ScriptAbility &link, const QMap<QString, QString> *svars)
{
    // An allow-list: a gated arm is planned before its gate, so only the families that plan without a prompt may be
    // in it. Every other registered family counts as asking (Scry, TwoPiles, Learn, Discover, Mana, ...).
    static const QSet<QString> quiet = {
        "DamageAll", "DealDamage",    "Destroy",    "DestroyAll",    "GainLife",
        "LoseLife",  "Tap",           "TapAll",     "UntapAll",      "Pump",
        "PumpAll",   "PutCounterAll", "ChangeZone", "ChangeZoneAll", "RemoveCounterAll"};
    return !quiet.contains(link.api) || pausedPick(link, svars);
}

bool svarReadsChainState(const QString &text, const QMap<QString, QString> &svars, bool memoryReadable, int depth)
{
    static const QRegularExpression chainState(
        QStringLiteral("[Rr]emembered|[Ii]mprinted|[Cc]hosen|[Tt]argeted|[Pp]arent"));
    static const QRegularExpression chainStateKeepingMemory(
        QStringLiteral("[Ii]mprinted|[Cc]hosen|[Tt]argeted|[Pp]arent"));
    if ((memoryReadable ? chainStateKeepingMemory : chainState).match(text).hasMatch()) {
        return true;
    }
    if (depth >= 6) {
        return true; // too deep to follow: keep it manual
    }
    static const QRegularExpression word(QStringLiteral("[A-Za-z_][A-Za-z0-9_]*"));
    auto it = word.globalMatch(text);
    while (it.hasNext()) {
        const QString name = it.next().captured();
        const auto found = svars.constFind(name);
        if (found != svars.constEnd() && *found != text &&
            svarReadsChainState(*found, svars, memoryReadable, depth + 1)) {
            return true;
        }
    }
    return false;
}

bool linkMovesRememberedTargets(const ScriptAbility &ability)
{
    const QString targets = ability.param(QStringLiteral("RememberTargets")).trimmed();
    return ability.api == QLatin1String("ChangeZone") && ability.has(QStringLiteral("ValidTgts")) &&
           !targets.isEmpty() && targets != QLatin1String("False");
}

QStringList targetValidTargetingReasons(const QString &targeting, const QString &reasonName)
{
    QStringList reasons;
    const QString text = targeting.trimmed();
    if (text.isEmpty()) {
        return {reasonName};
    }
    for (const QString &part : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (ValidSelector::parsePlayerWord(part.trimmed()) != ValidSelector::PlayerWord::None) {
            continue;
        }
        bool battlefield = false;
        const ValidSelector selector = ValidSelector::parse(normalizeTargeting(part, battlefield));
        for (const QString &bad : selector.unsupported) {
            reasons.append(QStringLiteral("valid:") + bad);
        }
    }
    return reasons;
}

TriggerScope triggerScopeFor(TriggerSpec::Event event)
{
    return triggerScopeForEvent(event);
}

TriggerScope triggerScopeFor(const ScriptAbility &trigger)
{
    return triggerScopeForSpec(TriggerSpec::parse(trigger));
}

bool triggerValuesReadable(const CountExpr &expr, const TriggerScope &scope)
{
    return triggerValuesAvailable(expr, scope);
}

/// Keys that only describe when, from where, by whom or how often an ability is activated: never what an
/// effect does. Forge reads them for an activated ability; ActivationPhases$ (with ActivationFirstCombat$) is
/// also read where a spell is cast.
bool isActivationRestrictionKey(const QString &key)
{
    static const QSet<QString> keys = {
        "PlayerTurn", "OpponentTurn", "ActivationZone", "Activator", "ActivationLimit", "SorcerySpeed",
        "GameActivationLimit", "Activation",
        // Not `Activate$`: on AlterAttribute it is the effect itself (set or clear the attribute), judged by
        // checkAlterAttribute against what alter_attribute_handler runs (#2464).
        "ActivationPhases", "ActivationFirstCombat", "ActivationAfterBlockers"};
    return keys.contains(key);
}

/// The parameter key a reason names for @p ability itself: `param:<api>.<key>` or a family's
/// `<family>-param:<api>.<key>` (`token-param:Token.X`). Empty for anything else: a compound tag such as
/// `static:CastWithFlash:param:...` names that static's parameter, not the link's.
QString ownParamKey(const QString &reason, const ScriptAbility &ability)
{
    const QStringList parts = reason.split(QLatin1Char(':'));
    if (parts.size() != 2 || !parts[0].endsWith(QLatin1String("param"))) {
        return {};
    }
    const QString prefix = ability.api + QLatin1Char('.');
    return parts[1].startsWith(prefix) ? parts[1].mid(prefix.size()) : QString();
}

/// Whether an activation-restriction key's value is one this engine can interpret: the activation command
/// reads it (or skips that part of the gate), but it never changes what the effect does. A value we can't
/// interpret stays a reason even on an activated ability. Keep the accepted values in step with
/// ActivationRestriction::parse and StaticCondition::parseParams.
bool activationKeyValueReadable(const ScriptAbility &ability, const QString &key)
{
    const QString value = ability.param(key).trimmed();
    if (key == QLatin1String("PlayerTurn") || key == QLatin1String("OpponentTurn")) {
        // Two turn words name conditions one gate can't hold together (the server skips it), so neither is
        // accepted beside the other.
        const QString other =
            key == QLatin1String("PlayerTurn") ? QStringLiteral("OpponentTurn") : QStringLiteral("PlayerTurn");
        return !ability.has(other) && value.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
    }
    if (key == QLatin1String("Activation")) {
        return value == QLatin1String("Blessing") || value == QLatin1String("Threshold") ||
               value == QLatin1String("Delirium") || value == QLatin1String("Hellbent") ||
               value == QLatin1String("Metalcraft") || value == QLatin1String("Solved");
    }
    if (key == QLatin1String("ActivationLimit")) {
        bool ok = false;
        return value.toInt(&ok) >= 1 && ok;
    }
    if (key == QLatin1String("SorcerySpeed")) {
        return value.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0 ||
               value.compare(QLatin1String("False"), Qt::CaseInsensitive) == 0;
    }
    if (key == QLatin1String("GameActivationLimit")) {
        return value == QLatin1String("1");
    }
    if (key == QLatin1String("ActivationZone")) {
        return !value.isEmpty();
    }
    if (key == QLatin1String("Activator")) {
        return value == QLatin1String("Player") || value == QLatin1String("Player.Opponent") ||
               value == QLatin1String("Opponent") || value == QLatin1String("You.!Active") ||
               value == QLatin1String("You") || value == QLatin1String("Player.EnchantedController") ||
               value == QLatin1String("Player.Owner");
    }
    return false;
}

/// ACTIVATION-RESTRICTION: drops reasons naming an activation key of a link that is never activated or cast.
/// A sub-ability is neither, so Forge ignores the key there; a spell is cast, so it keeps only the keys that
/// shape an activation a cast does not have, while readable ActivationPhases$ go (they are judged at the
/// cast step) and PlayerTurn$ / OpponentTurn$ go too (cast timing, never an effect). An activated ability is
/// judged by checkSupport against the activation gate.
void dropUnreadActivationReasons(const ScriptAbility &ability, QStringList &reasons)
{
    if (ability.kind == QLatin1String("AB")) {
        return;
    }
    const bool spell = ability.kind == QLatin1String("SP");
    const ActivationRestriction timing = ActivationRestriction::parse(ability);
    for (qsizetype i = reasons.size(); i-- > 0;) {
        const QString key = ownParamKey(reasons.at(i), ability);
        if (key.isEmpty() || !isActivationRestrictionKey(key)) {
            continue;
        }
        // PlayerTurn$ / OpponentTurn$ on a spell only say when it may be cast; the cast step does not read
        // them, and they never change what the effect does (t6-gate-activation-restrictions-b). The other
        // keys stay manual on a spell: they shape an activation a cast does not have.
        if (spell && (key == QLatin1String("Activation") || key == QLatin1String("GameActivationLimit") ||
                      key == QLatin1String("ActivationZone") || key == QLatin1String("Activator") ||
                      key == QLatin1String("ActivationLimit") || key == QLatin1String("SorcerySpeed"))) {
            continue;
        }
        if (spell && (key == QLatin1String("ActivationPhases") || key == QLatin1String("ActivationFirstCombat"))) {
            if (!timing.phases.isEmpty() && (key == QLatin1String("ActivationPhases") ||
                                             (key == QLatin1String("ActivationFirstCombat") && timing.firstCombat))) {
                reasons.removeAt(i); // castTimingRefusal judges it
            }
            continue;
        }
        if (spell && key == QLatin1String("ActivationAfterBlockers")) {
            // "Only during combat after blockers are declared": the cast-time phase check reads it (phaseRefusal).
            if (timing.afterBlockers) {
                reasons.removeAt(i);
            }
            continue; // another value is kept manual
        }
        if (key == QLatin1String("GameActivationLimit")) {
            continue; // existing behavior for non-activated links
        }
        reasons.removeAt(i);
    }
}

static QStringList checkAbilityLinkInChain(const ScriptAbility &withUnless,
                                           bool playerChosen,
                                           const QMap<QString, QString> *faceSvars,
                                           const TriggerScope &triggerScope,
                                           bool hasTarget,
                                           bool loneParentTarget,
                                           const QString &numberChooser,
                                           bool lateStore,
                                           bool earlierMemory)
{
    // A Branch arm link keeps its own gate under hidden keys (BranchPlan::armGateKeys): judge the Branch's gate with
    // the link, and the link's own gate as the plain one. Both must be readable (CR 608.2c).
    if (BranchPlan::hasArmGate(withUnless)) {
        QStringList both =
            checkAbilityLinkInChain(BranchPlan::withoutArmGate(withUnless), playerChosen, faceSvars, triggerScope,
                                    hasTarget, loneParentTarget, numberChooser, lateStore, earlierMemory);
        ScriptAbility own = BranchPlan::armGateAsPlain(withUnless);
        own.params.removeIf(
            [](const QPair<QString, QString> &p) { return p.first == QLatin1String("BranchSideDescription"); });
        both.append(checkAbilityLinkInChain(own, playerChosen, faceSvars, triggerScope, hasTarget, loneParentTarget,
                                            numberChooser, lateStore, earlierMemory));
        both.removeDuplicates();
        return both;
    }
    // ROLL-RESULT: amounts naming a `RollDice | ResultSVar$` are judged as the numbers the roll will store.
    const QMap<QString, QString> rolledSvars = faceSvars ? withRollResults(*faceSvars) : QMap<QString, QString>();
    const QMap<QString, QString> *svars = faceSvars ? &rolledSvars : nullptr;
    QStringList reasons;
    if (!withUnless.isValid()) {
        reasons.append(QStringLiteral("unparsed"));
        return reasons;
    }
    // SHARES-VALID-REF: only a search's or a look's own filter gets the cards of a `With Valid <selector>` reference.
    // In a target, a condition or a cost nothing fills them in.
    for (const char *key : {"ValidTgts", "ConditionPresent", "ConditionPresent2", "Cost"}) {
        if (withUnless.param(QLatin1String(key)).contains(QLatin1String("With Valid"))) {
            reasons.append(QStringLiteral("param:%1.%2").arg(withUnless.api, QLatin1String(key)));
        }
    }
    // C1-5: inside a replacement body the replaced player is a player the planner names; judge the line as if it said
    // You. t5b: the same for the draw's other Replaced* words (the target's player and the source's controller).
    if (triggerScope.replacementBody) {
        const QString defined = withUnless.param(QStringLiteral("Defined")).trimmed();
        if (defined == QLatin1String("ReplacedPlayer") || defined == QLatin1String("ReplacedTarget") ||
            defined == QLatin1String("ReplacedSourceController")) {
            ScriptAbility asYou = withUnless;
            for (auto &param : asYou.params) {
                if (param.first == QLatin1String("Defined")) {
                    param.second = QStringLiteral("You");
                }
            }
            return checkAbilityLinkInChain(asYou, playerChosen, faceSvars, triggerScope, hasTarget, loneParentTarget);
        }
    }
    if (withUnless.kind == QLatin1String("AB") && withUnless.has(QStringLiteral("ReduceCost"))) {
        // REDUCE-COST: the cost is priced where the ability is paid (checkSupport judges the count); not an effect
        // param. ReduceAmount$ is part of the same modifier (`ReduceCost$ <mana> | ReduceAmount$ <count>`).
        ScriptAbility stripped = withUnless;
        stripped.params.removeIf([](const QPair<QString, QString> &p) {
            return p.first == QLatin1String("ReduceCost") || p.first == QLatin1String("ReduceAmount");
        });
        return checkAbilityLinkInChain(stripped, playerChosen, svars, triggerScope, hasTarget, loneParentTarget);
    }
    if (withUnless.kind != QLatin1String("AB")) {
        // Enforced only where a printed activated ability is activated, and (ActivationPhases$ with its
        // ActivationFirstCombat$) where a spell is cast (castTimingRefusal); a chained link with one is manual.
        const bool spell = withUnless.kind == QLatin1String("SP");
        const ActivationRestriction timing = ActivationRestriction::parse(withUnless);
        for (const QString &key : {QStringLiteral("Boast"), QStringLiteral("GameActivationLimit"),
                                   QStringLiteral("ActivationPhases"), QStringLiteral("ActivationFirstCombat")}) {
            if (spell && !timing.phases.isEmpty() &&
                (key == QLatin1String("ActivationPhases") ||
                 (key == QLatin1String("ActivationFirstCombat") && timing.firstCombat))) {
                continue;
            }
            if (withUnless.has(key)) {
                reasons.append(QStringLiteral("param:%1.%2").arg(withUnless.api, key));
            }
        }
    }
    // GENERIC-CHOICE: the choice is spliced in by the planner, which has no payment step in front of it.
    if (withUnless.api == QLatin1String("GenericChoice") && withUnless.has(QStringLiteral("UnlessCost"))) {
        reasons.append(QStringLiteral("param:GenericChoice.UnlessCost"));
        return reasons;
    }
    // UnlessCost$ (PROMPT-S6) is a prompt in front of the effect: the effect is judged without it.
    const UnlessSpec unless = UnlessSpec::parse(withUnless, svars);
    // P3d1: `ExileAnyGrave<1/Card.TriggeredNewCard>` exiles the event card, so the trigger must leave it in a
    // graveyard.
    const QList<CostPart> costParts = unless.allParts();
    const bool exilesEventCard = std::any_of(costParts.cbegin(), costParts.cend(), [](const CostPart &each) {
        return each.kind == QLatin1String("ExileAnyGrave");
    });
    if (unless.stopsChain &&
        (!unless.isSupported() || !unless.switched || (exilesEventCard && !triggerScope.newCardInGraveyard) ||
         withUnless.param(QStringLiteral("UnlessCost")).trimmed() !=
             withUnless.param(QStringLiteral("UnlessTriggerCost")).trimmed())) {
        // G9a: a trigger's or chapter's own Cost$ that the Unless payment can't make (tapXType, an X the server can't
        // read, parts that could pick the same card) stays manual rather than running free.
        reasons.append(QStringLiteral("trigger-cost:") +
                       withUnless.param(QStringLiteral("UnlessTriggerCost")).trimmed());
        return reasons;
    }
    if (unless.present && !unless.isSupported()) {
        reasons.append(unless.unsupported);
        return reasons;
    }
    // t8-721: an `Announce$` count is read only when the trigger's own cost is the announced repeat of a mana part.
    if (withUnless.has(QStringLiteral("Announce")) && withUnless.has(QStringLiteral("UnlessTriggerCost")) &&
        !unless.manaTimes) {
        reasons.append(QStringLiteral("param:%1.Announce").arg(withUnless.api));
        return reasons;
    }
    if (unless.present && svars) {
        // The payment is asked before any link of the resolve runs, so the number a ChooseNumber link picks
        // (`Count$ChosenNumber`) is not known yet and the resolver could not say what is owed.
        // t8-796a: with the picker of that number earlier in this chain, the amount is read when the plan reaches the
        // link (a late unless), which the shapes below can run; every other form stays manual.
        if (unless.readsChosenNumber || unless.pricesEarlierCard || unless.readsEarlierMemory) {
            bool conditioned = false;
            for (const auto &pair : withUnless.params) {
                conditioned = conditioned || pair.first.startsWith(QLatin1String("Condition")) ||
                              pair.first == QLatin1String("Optional") ||
                              pair.first == QLatin1String("OptionalDecider") || pair.first == QLatin1String("Announce");
            }
            const bool readsMemoryLate = unless.readsEarlierMemory && earlierMemory;
            const bool late = (unless.pricesEarlierCard || readsMemoryLate ||
                               (!numberChooser.isEmpty() && numberChooser == unless.payerText)) &&
                              !conditioned &&
                              // StoreSVar is plan-local (DBReset clears it before a later step reads it), so the
                              // payment of Power Leak / Errant Minion feeds nothing: they stay manual.
                              // t8-796c: a RepeatEach pass body (join forces) reads the SVar it stores in the links
                              // after the loop, in the same plan, so its store may carry the late unless.
                              (lateStore || withUnless.api != QLatin1String("StoreSVar")) &&
                              (unless.payer == UnlessSpec::Payer::You || unless.payer == UnlessSpec::Payer::Defined ||
                               (unless.readsEarlierMemory && unless.payer == UnlessSpec::Payer::Targeted)) &&
                              unless.resolveSubs == UnlessSpec::SubsRun::Always && unless.perCounter.isEmpty() &&
                              !unless.stopsChain && !unless.activator && unless.xText.isEmpty() &&
                              !withUnless.has(QStringLiteral("UnlessTriggerCost"));
            if (!late) {
                reasons.append(unless.readsEarlierMemory && !unless.readsChosenNumber && !unless.pricesEarlierCard
                                   ? QStringLiteral("unless:cost:EarlierMemory")
                               : unless.pricesEarlierCard && !unless.readsChosenNumber
                                   ? QStringLiteral("unless:cost:DefinedCost")
                                   : QStringLiteral("unless:cost:ChosenNumber"));
                return reasons;
            }
        }
    }
    if (unless.present && unless.activator && !triggerScope.hasTriggeredActivator) {
        reasons.append(QStringLiteral("unless:payer:TriggeredActivator"));
        return reasons;
    }
    if (unless.present && unless.payer == UnlessSpec::Payer::Defined &&
        !(PlayerSpec::parse(unless.payerText).kind == PlayerSpec::Kind::ChosenPlayer
              ? playerChosen
              : PlayerSpec::parse(unless.payerText).kind == PlayerSpec::Kind::RememberedPlayers ||
                    definedPlayerSupported(unless.payerText, triggerScope))) {
        // L1a: the trigger doesn't record who this payer form names.
        reasons.append(QStringLiteral("unless:payer:") + unless.payerText);
        return reasons;
    }
    if (unless.present && unless.payer == UnlessSpec::Payer::Targeted &&
        !(withUnless.has(QStringLiteral("ValidTgts")) ||
          (hasTarget && loneParentTarget && chainTargetPlayerSupported(withUnless, unless.payerText, hasTarget)))) {
        // COUNTER-UNLESS: the payer is read from a target: this link's own, or the chain's latest one for a link that
        // takes none of its own (the resolve keeps it as parentTargets). One payer is asked, so the parent must have
        // taken a lone target.
        reasons.append(QStringLiteral("unless:payer:") + unless.payerText);
        return reasons;
    }
    // ALT-S3: `Condition$ Kicked` is a gate the server reads from the spell, not a parameter of the effect.
    const ScriptAbility gated = unless.present ? UnlessSpec::stripped(withUnless) : withUnless;
    // GIFT: `ConditionPresent$ Card.Self+PromisedGift` is a gate the server reads from the resolve's gift answer.
    const GiftGate giftGate = giftGateOf(gated);
    if (giftGate == GiftGate::Unreadable || (giftGate != GiftGate::None && !triggerScope.hasGift)) {
        reasons.append(QStringLiteral("gift:condition"));
        return reasons;
    }
    const ScriptAbility ungifted = giftGate != GiftGate::None ? withoutGiftGate(gated) : gated;
    // STATIC-OPTIONAL-COST: `Condition$ OptionalCost | ConditionOptionalPaid$ True|False` is read from the caster's
    // answer when the spell resolves.
    const OptionalPaidGate paidGate = optionalPaidGateOf(ungifted);
    if (paidGate == OptionalPaidGate::Unreadable) {
        reasons.append(QStringLiteral("optionalcost:condition"));
        return reasons;
    }
    const ScriptAbility unpaid = paidGate != OptionalPaidGate::None ? withoutOptionalPaidGate(ungifted) : ungifted;
    const ScriptAbility unkicked = hasKickedCondition(unpaid) || hasEvokedCondition(unpaid) ||
                                           hasSurgedCondition(unpaid) || hasBlitzedCondition(unpaid)
                                       ? withoutKickedCondition(unpaid)
                                       : unpaid;
    // CONDITION-GATE: `ConditionPresent$` / `ConditionDefined$` / `ConditionCompare$` is a gate the resolver measures
    // when it plans the link; the effect is judged without it.
    const LinkGate linkGate = LinkGate::parse(unkicked);
    const ScriptAbility ability = LinkGate::without(unkicked);
    reasons.append(linkGate.reasons);
    if (linkGate.present && !linkGate.compare.operandSVar.isEmpty()) {
        const CountExpr rhs = svars ? CountExpr::parseAmount(linkGate.compare.operandSVar, *svars) : CountExpr();
        if (!rhs.isSupported() || !triggerValuesAvailable(rhs, triggerScope) || (rhs.usesTarget() && !hasTarget)) {
            appendRootCauses(reasons, rhs.unsupported, QStringLiteral("param:%1.ConditionCompare").arg(ability.api));
        }
    }
    if (linkGate.present && linkGate.selector.usesX()) {
        const CountExpr x = svars ? CountExpr::parseAmount(linkGate.selector.xVar, *svars) : CountExpr();
        if (!x.isSupported() || !triggerValuesAvailable(x, triggerScope) || (x.usesTarget() && !hasTarget)) {
            appendRootCauses(reasons, x.unsupported, QStringLiteral("param:%1.ConditionPresent").arg(ability.api));
        }
    }
    // T5A: the second presence and the life comparison read their own operands the same way.
    if (linkGate.present && linkGate.hasSecondPresence) {
        if (!linkGate.compare2.operandSVar.isEmpty()) {
            const CountExpr rhs = svars ? CountExpr::parseAmount(linkGate.compare2.operandSVar, *svars) : CountExpr();
            if (!rhs.isSupported() || !triggerValuesAvailable(rhs, triggerScope) || (rhs.usesTarget() && !hasTarget)) {
                appendRootCauses(reasons, rhs.unsupported,
                                 QStringLiteral("param:%1.ConditionCompare2").arg(ability.api));
            }
        }
        if (linkGate.selector2.usesX()) {
            const CountExpr x = svars ? CountExpr::parseAmount(linkGate.selector2.xVar, *svars) : CountExpr();
            if (!x.isSupported() || !triggerValuesAvailable(x, triggerScope) || (x.usesTarget() && !hasTarget)) {
                appendRootCauses(reasons, x.unsupported, QStringLiteral("param:%1.ConditionPresent2").arg(ability.api));
            }
        }
    }
    if (linkGate.present && !linkGate.lifeAmount.operandSVar.isEmpty()) {
        const CountExpr rhs = svars ? CountExpr::parseAmount(linkGate.lifeAmount.operandSVar, *svars) : CountExpr();
        if (!rhs.isSupported() || !triggerValuesAvailable(rhs, triggerScope) || (rhs.usesTarget() && !hasTarget)) {
            appendRootCauses(reasons, rhs.unsupported, QStringLiteral("param:%1.ConditionLifeAmount").arg(ability.api));
        }
    }
    // A leave trigger's TriggeredCard is the card that left; off the battlefield the gate reads what it keeps
    // (types, colours, names), not state it lost, as for Defined$ in the ChangeZone case below.
    const bool leftCardGate = linkGate.defined.kind == DefinedSpec::Triggered && triggerScope.hasTriggeredNewCard &&
                              triggerScope.hasTriggeredCardFacts && !linkGate.stateDependent &&
                              !linkGate.controlDependent;
    // H8: an event that hands over the card's last-known facts and its controller (a counter put on it, a land
    // played) is judged on those: "if the creature you control", even when the counters killed it. A test of live
    // state (tapped, counters) is not in the record.
    const bool lastKnownGate = linkGate.defined.kind == DefinedSpec::Triggered && triggerScope.hasTriggeredCardFacts &&
                               !triggerScope.hasTriggeredNewCard &&
                               (triggerScope.hasTriggeredCardController || triggerScope.hasTriggeredActivator) &&
                               !linkGate.stateDependent;
    // A spell-cast trigger's TriggeredCard is the spell on the stack (the server's defined resolver reads it there):
    // "if that spell is still on the stack" (Goliath Daydreamer's `ConditionPresent$ Card.inZoneStack`).
    const bool castSpellGate = linkGate.defined.kind == DefinedSpec::Triggered && triggerScope.hasTriggeredSpell &&
                               triggerScope.hasTriggeredCardFacts;
    if (linkGate.present && !linkGate.onBattlefield) {
        const DefinedSpec &named = linkGate.defined;
        const bool missingCard = named.usesTriggered() && !triggerScope.hasTriggeredCard && !leftCardGate &&
                                 !lastKnownGate && !castSpellGate;
        // LKI-TRIGGERED: the other triggered objects come from the same offer record; the event must fill each one.
        // A plural spelling reads the event's whole list, which has its own flag.
        const bool missingOther =
            (named.usesTriggeredNew() && !triggerScope.hasTriggeredNewCard) ||
            (named.usesTriggeredAttacker() &&
             !(named.plural ? triggerScope.hasTriggeredAttackers : triggerScope.hasTriggeredAttacker)) ||
            (named.usesTriggeredBlocker() &&
             !(named.plural ? triggerScope.hasTriggeredBlockers : triggerScope.hasTriggeredBlocker)) ||
            (named.usesTriggeredSource() &&
             !(named.plural ? triggerScope.hasTriggeredSources : triggerScope.hasTriggeredSource)) ||
            (named.usesTriggeredTargetCard() &&
             !(named.plural ? triggerScope.hasTriggeredTargets : triggerScope.hasTriggeredTargetCard)) ||
            (named.usesTriggeredSpellAbilityTargets() && !triggerScope.hasTriggeredSpellAbilityTargets);
        if (missingCard || missingOther) {
            reasons.append(QStringLiteral("param:%1.ConditionDefined").arg(ability.api));
        }
    }
    // DEFINED-MORE: the triggering card exists only where the trigger's event hands one over.
    QStringList triggeredReasons;
    if ((ability.api == QLatin1String("CopySpellAbility") || ability.api == QLatin1String("CopyPermanent")) &&
        !triggerScope.hasSpawner && DefinedSpec::parse(ability.param(QStringLiteral("Defined"))).usesSpawner()) {
        triggeredReasons.append(
            QStringLiteral("defined:%1.%2").arg(ability.api, ability.param(QStringLiteral("Defined")).trimmed()));
    }
    if (takesDefinedCards(ability.api) && ability.has(QStringLiteral("Defined"))) {
        const DefinedSpec named = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
        // A player's counter (radiation, energy, ...) goes on the player the form names: the damaged player of a
        // damage trigger is that player even when the form's card reading has no card.
        const bool playerCounter =
            isCounterApi(ability.api) && !playerCounterName(ability.param(QStringLiteral("CounterType"))).isEmpty();
        // A leave trigger's TriggeredCard is the card it became in its new zone (defined_resolver reads the record's
        // new card). A graveyard link reads it there; elsewhere the card is not in the link's zone and stays manual.
        const bool newCardForm = ability.api == QLatin1String("ChangeZone") && named.usesTriggered() &&
                                 triggerScope.hasTriggeredNewCard &&
                                 ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Graveyard");
        // A spell-cast trigger's TriggeredCard is the spell on the stack; any reader can name it, but these handlers
        // look for the card on the battlefield and would refuse every time.
        // Animate reads the spell too: the buff is kept on the stack spell and follows it onto the battlefield.
        const bool battlefieldOnly =
            ability.api == QLatin1String("GainControl") || ability.api == QLatin1String("PutCounter");
        const bool spellForm = named.usesTriggered() && triggerScope.hasTriggeredSpell && !battlefieldOnly;
        // Dies / Sacrificed: the card is in the graveyard when the trigger resolves, so a link that takes it from the
        // battlefield is refused every time.
        if (ability.api == QLatin1String("ChangeZone") && named.usesTriggered() && triggerScope.triggeredCardDied &&
            ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Battlefield")) {
            triggeredReasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, named.form));
        }
        if (named.usesSpawner() && !triggerScope.hasSpawner) {
            triggeredReasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, named.form));
        } else if (named.usesOwnTriggered() &&
                   ((named.usesTriggered() && !triggerScope.readsTriggeredCard() && !newCardForm && !spellForm) ||
                    (named.usesTriggeredNew() && !triggerScope.hasTriggeredNewCard) ||
                    (named.usesTriggeredAttacker() &&
                     !(named.plural ? triggerScope.hasTriggeredAttackers : triggerScope.hasTriggeredAttacker)) ||
                    (named.usesTriggeredBlocker() &&
                     !(named.plural ? triggerScope.hasTriggeredBlockers : triggerScope.hasTriggeredBlocker)) ||
                    (named.usesTriggeredSource() &&
                     !(named.plural ? triggerScope.hasTriggeredSources : triggerScope.hasTriggeredSource)) ||
                    (named.usesTriggeredTargetCard() &&
                     !(named.plural ? triggerScope.hasTriggeredTargets
                                    : (triggerScope.hasTriggeredTargetCard ||
                                       (playerCounter && triggerScope.hasTriggeredTarget)))) ||
                    (named.usesTriggeredSpellAbilityTargets() && !triggerScope.hasTriggeredSpellAbilityTargets) ||
                    (named.usesTriggeredCards() && !triggerScope.hasTriggeredCards))) {
            triggeredReasons.append(QStringLiteral("defined:%1.%2").arg(ability.api, named.form));
        }
    }
    // Clone's `CloneZone$` form reads its becomer from the chain's targets or the damage trigger's record.
    if (ability.api == QLatin1String("Clone") && ability.has(QStringLiteral("CloneZone"))) {
        const QString becomer = ability.param(QStringLiteral("CloneTarget")).trimmed();
        if (becomer == QLatin1String("ParentTarget")
                ? !hasTarget
                : DefinedSpec::parse(becomer).usesTriggeredTargetCard() && !triggerScope.hasTriggeredTargetCard) {
            triggeredReasons.append(QStringLiteral("param:Clone.CloneTarget"));
        }
    }
    // The matched-attacker count exists only in an AttackersDeclared trigger's chain, whichever parameter reads it.
    if (svars && !triggerScope.hasAttackerCount) {
        for (const auto &[key, value] : ability.params) {
            if (!isInteger(value) && CountExpr::parseAmount(value, *svars).usesTriggerAttackerCount()) {
                triggeredReasons.append(QStringLiteral("expr:%1.%2").arg(ability.api, key));
            }
        }
    }
    // The opponents-who-voted-differently count exists only in a Vote trigger's chain.
    if (svars && !triggerScope.hasVoteLists) {
        for (const auto &[key, value] : ability.params) {
            if (!isInteger(value) && CountExpr::parseAmount(value, *svars).usesTriggerVotedDiffCount()) {
                triggeredReasons.append(QStringLiteral("expr:%1.%2").arg(ability.api, key));
            }
        }
    }
    // Likewise the distinct-opponents-attacked count.
    if (svars && !triggerScope.hasOpponentsAttackedCount) {
        for (const auto &[key, value] : ability.params) {
            // An activated ability's own `CheckSVar$` gate reads the opponents attacked so far this turn from the turn
            // history when the server judges the activation (Nemesis Phoenix, during the declare attackers step).
            if (ability.kind == QLatin1String("AB") && key == QLatin1String("CheckSVar")) {
                continue;
            }
            if (!isInteger(value) && CountExpr::parseAmount(value, *svars).usesTriggerOpponentsAttackedCount()) {
                triggeredReasons.append(QStringLiteral("expr:%1.%2").arg(ability.api, key));
            }
        }
    }
    const EffectCheck *registered = EffectRegistry::instance().find(ability.api);
    if (registered && registered->applies && !registered->applies(ability)) {
        registered = nullptr; // the family covers only part of this API; the built-in table has the rest
    }
    if (registered) {
        QStringList registeredReasons;
        if (ability.api == QLatin1String("Branch")) { // the sides read the trigger and target
            registeredReasons = BranchPlan::check(ability, playerChosen, svars, triggerScope, hasTarget);
        } else if (registered->checkWithTargets) {
            registeredReasons = registered->checkWithTargets(ability, playerChosen, svars, hasTarget, loneParentTarget);
            // The family knows the chain's target but still leaves the shared gates (CheckSVar$ of an activation) to
            // the pass below, like any other.
            settleRegisteredReasons(ability, *registered, registeredReasons, playerChosen, svars, triggerScope,
                                    hasTarget, loneParentTarget);
        } else if (registered->checkWithScope) {
            registeredReasons = registered->checkWithScope(ability, playerChosen, svars, triggerScope);
        } else {
            registeredReasons = registered->checkWithSvars ? registered->checkWithSvars(ability, playerChosen, svars)
                                                           : registered->check(ability, playerChosen);
            // REG-CONTEXT: the family checked the link without the face's SVars (for `check`), the offered trigger
            // or an earlier link's target. One pass re-judges every family's reasons for those, so a family needs
            // no per-API patch of its own.
            settleRegisteredReasons(ability, *registered, registeredReasons, playerChosen, svars, triggerScope,
                                    hasTarget, loneParentTarget);
        }
        // F1: an Effect that remembers `Targeted` with no ValidTgts of its own keeps the parent link's target (the
        // handler reads the parent's targets); with no earlier target there is nothing to keep.
        // F3-7: `ParentTarget` names the same parent target.
        // t8-023: ImprintCards$ Targeted is the same parent target (EffectStaticSpec::remembersParentTarget).
        const QString keptForm = ability.param(QStringLiteral("RememberObjects")).trimmed();
        const QString imprintedForm = ability.param(QStringLiteral("ImprintCards")).trimmed();
        // t8-601: a head Effect's `Targeted` names the target a LATER link of the chain chose (the trigger's targets
        // are all chosen when it goes on the stack), so a later ValidTgts link keeps it too.
        bool laterLinkTargets = false;
        if (ability.api == QLatin1String("Effect") && !hasTarget && svars) {
            QString later = ability.param(QStringLiteral("SubAbility")).trimmed();
            for (int depth = 0; !later.isEmpty() && depth < 8 && svars->contains(later); ++depth) {
                const ScriptAbility laterLink = ScriptAbility::parse(svars->value(later));
                if (laterLink.has(QStringLiteral("ValidTgts"))) {
                    laterLinkTargets = true;
                    break;
                }
                later = laterLink.param(QStringLiteral("SubAbility")).trimmed();
            }
        }
        if (ability.api == QLatin1String("Effect") && (hasTarget || laterLinkTargets) &&
            !ability.has(QStringLiteral("ValidTgts")) &&
            (keptForm == QLatin1String("Targeted") || keptForm == QLatin1String("ParentTarget") ||
             imprintedForm == QLatin1String("Targeted"))) {
            registeredReasons.removeAll(QStringLiteral("targets:none"));
        }
        // GAINCONTROL-TRIGGERED-SA-TARGETS: gain control of the triggering spell's targets (Dack Fayden's emblem).
        // ControlSpec keeps the form out of its card list (it is checked without a trigger), but the shared Defined
        // reader names those cards, so it stands when this trigger's event put the spell's arrows in the record and
        // the link takes no target of its own.
        if ((ability.api == QLatin1String("GainControl") || ability.api == QLatin1String("GainControlVariant")) &&
            ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("TriggeredSpellAbilityTargets") &&
            !ability.has(QStringLiteral("ValidTgts")) && triggerScope.hasTriggeredSpellAbilityTargets) {
            registeredReasons.removeAll(QStringLiteral("defined:TriggeredSpellAbilityTargets"));
        }
        // GAINCONTROL-TRIGGERED: `NewController$ TriggeredPlayer / TriggeredTarget / TriggeredSourceController` is read
        // from the offered trigger's record, so it is refused where this trigger's event doesn't fill that field.
        if (ability.api == QLatin1String("GainControl") || ability.api == QLatin1String("GainControlVariant")) {
            const QString who = ability.param(QStringLiteral("NewController")).trimmed();
            // The resolver reads the recorded source controller (damageSourceController), which the event fills
            // where hasTriggeredSourceController says: the source card itself is not needed.
            const bool filled =
                who == QLatin1String("TriggeredSourceController")
                    ? triggerScope.hasTriggeredSourceController
                    : ((who == QLatin1String("TriggeredPlayer") || who == QLatin1String("TriggeredTarget")) &&
                       definedPlayerSupported(who, triggerScope));
            if (!filled && (who == QLatin1String("TriggeredPlayer") || who == QLatin1String("TriggeredTarget") ||
                            who == QLatin1String("TriggeredSourceController"))) {
                registeredReasons.append(QStringLiteral("newController:") + who);
            }
        }
        // T8-632: `DefinedPlayer$ TriggeredPlayer` on an AddOrRemoveCounter is read from the offered trigger's record,
        // so it is refused where this trigger's event does not name a player (a spell or activated ability).
        if (ability.api == QLatin1String("AddOrRemoveCounter") &&
            ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("TriggeredPlayer") &&
            !definedPlayerSupported(QStringLiteral("TriggeredPlayer"), triggerScope)) {
            registeredReasons.append(QStringLiteral("param:AddOrRemoveCounter.DefinedPlayer"));
        }
        // W22-13 DIG-PLAYER: Dig and DigUntil resolve Defined$ player forms through definedresolver::resolvePlayers /
        // definedChoosers when the trigger's event, the link's own player target or an earlier targeted link supplies
        // the named player(s).
        if ((ability.api == QLatin1String("DigUntil") || ability.api == QLatin1String("Dig")) &&
            ability.has(QStringLiteral("Defined"))) {
            const QString who = ability.param(QStringLiteral("Defined")).trimmed();
            if (definedPlayerSupported(who, triggerScope) || chainTargetPlayerSupported(ability, who, hasTarget)) {
                registeredReasons.removeAll(QStringLiteral("dig:player"));
                registeredReasons.removeAll(QStringLiteral("defined:%1.%2").arg(ability.api, who));
            }
        }
        // COPY-PARENT-TARGET: `CopyPermanent | Defined$ Targeted` with no ValidTgts$ copies the permanent an earlier
        // targeted link chose (the handler refuses a player or a card that has left, per resolve).
        if (ability.api == QLatin1String("CopyPermanent") && hasTarget && !ability.has(QStringLiteral("ValidTgts")) &&
            ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Targeted")) {
            registeredReasons.removeAll(QStringLiteral("defined:CopyPermanent.Targeted"));
        }
        // PROTECTION-PARENT-TARGET: `Protection | Defined$ Targeted` with no ValidTgts$ protects the permanent an
        // earlier targeted link chose (the handler refuses a player or a card that has left, per resolve).
        if (ability.api == QLatin1String("Protection") && hasTarget && !ability.has(QStringLiteral("ValidTgts")) &&
            ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Targeted")) {
            registeredReasons.removeAll(QStringLiteral("defined:Protection"));
        }
        // SEEK-DEFINED: a Seek reads the earlier target's player's library (seek_handler), so its player reason goes
        // for the forms the handler resolves (Defined$ Targeted / ParentTarget / TargetedController).
        if (ability.api == QLatin1String("Seek") && hasTarget && !ability.has(QStringLiteral("ValidTgts"))) {
            const QString who = ability.param(QStringLiteral("Defined")).trimmed();
            if (who == QLatin1String("Targeted") || who == QLatin1String("ParentTarget") ||
                who == QLatin1String("TargetedController")) {
                registeredReasons.removeAll(QStringLiteral("seek:player"));
            }
        }
        if ((ability.api == QLatin1String("Manifest") || ability.api == QLatin1String("ManifestDread")) && hasTarget &&
            !ability.has(QStringLiteral("ValidTgts")) &&
            ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("TargetedController")) {
            registeredReasons.removeAll(QStringLiteral("param:%1.DefinedPlayer").arg(ability.api));
        }
        // DR2d: Connive / Endure read `Defined$ TriggeredCard[LKICopy]` from the offer's record. The family check ran
        // without the trigger, so it refused the form; it stands when this trigger's event fills the triggering card.
        if ((ability.api == QLatin1String("Connive") || ability.api == QLatin1String("Endure")) &&
            triggerScope.readsTriggeredCard() && !ability.has(QStringLiteral("ValidTgts")) &&
            DefinedSpec::parse(ability.param(QStringLiteral("Defined"))).kind == DefinedSpec::Triggered) {
            registeredReasons.removeAll(
                QStringLiteral("defined:%1.%2").arg(ability.api, ability.param(QStringLiteral("Defined")).trimmed()));
        }
        // A Play's `cmcLEX` bound read from the trigger's event stands only when this trigger fills the value.
        if (ability.api == QLatin1String("Play") && svars &&
            (ability.param(QStringLiteral("Valid")).contains(QLatin1String("cmcLEX")) ||
             ability.param(QStringLiteral("ValidSA")).contains(QLatin1String("cmcLEX"))) &&
            !triggerValuesAvailable(CountExpr::parseAmount(QStringLiteral("X"), *svars), triggerScope)) {
            registeredReasons.append(QStringLiteral("param:Play.Valid"));
        }
        // A Discover's Num read from the trigger's event: the family can't see the trigger, so it stands only when
        // this trigger's event fills every value the amount reads.
        if (ability.api == QLatin1String("Discover") && svars &&
            !registeredReasons.contains(QStringLiteral("expr:Discover.Num"))) {
            bool integer = false;
            const QString num = ability.param(QStringLiteral("Num"), QStringLiteral("1")).trimmed();
            num.toInt(&integer);
            if (!integer && !triggerValuesAvailable(CountExpr::parseAmount(num, *svars), triggerScope)) {
                registeredReasons.append(QStringLiteral("expr:Discover.Num"));
            }
        }
        // COPY-LKI: the copy family can't see the trigger. Only these events supply the card and its last-known facts.
        if (ability.api == QLatin1String("CopyPermanent")) {
            const QString what = ability.param(QStringLiteral("Defined")).trimmed();
            if (what == QLatin1String("TriggeredCards")) {
                // Defined$ TriggeredCards: only a ChangesZoneAll batch (one copy per matching card) supplies this.
                if (!triggerScope.hasTriggeredCards) {
                    registeredReasons.append(QStringLiteral("defined:CopyPermanent.%1").arg(what));
                }
            } else if (what.startsWith(QLatin1String("TriggeredCard")) &&
                       !(triggerScope.hasTriggeredNewCard && triggerScope.hasTriggeredCardFacts)) {
                registeredReasons.append(QStringLiteral("defined:CopyPermanent.%1").arg(what));
            }
        }
        // PUTCOUNTER-EACH: the triggering card, and its last-known counters, exist only where the event hands them
        // over.
        if (ability.api == QLatin1String("PutCounter") &&
            ability.param(QStringLiteral("EachFromSource")).trimmed().startsWith(QLatin1String("TriggeredCard")) &&
            !(triggerScope.hasTriggeredNewCard && triggerScope.hasTriggeredCardFacts)) {
            registeredReasons.append(QStringLiteral("param:PutCounter.EachFromSource"));
        }
        // TRIGGERED-COUNTER-MAP: the counters the event put on exist only in a counter trigger's chain.
        if (ability.api == QLatin1String("PutCounter") && ability.has(QStringLiteral("TriggeredCounterMap")) &&
            !triggerScope.hasCounterMap) {
            registeredReasons.append(QStringLiteral("param:PutCounter.TriggeredCounterMap"));
        }
        // ATTACKING-TRIGGERED-DEFENDER: `Attacking$ TriggeredDefender` (Kaalia of the Vast) reads the defending
        // player of the trigger's event, so it stands only in an attack trigger's chain.
        if (ability.api == QLatin1String("ChangeZone") &&
            ability.param(QStringLiteral("Attacking")).trimmed() == QLatin1String("TriggeredDefender") &&
            !triggerScope.hasTriggeredDefendingPlayer) {
            registeredReasons.append(QStringLiteral("param:ChangeZone.Attacking"));
        }
        // DIG-ATTACKING-DEFENDER: `Attacking$ DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer` on a
        // Dig reads the defending player of the trigger's event, so it stands only in an attack trigger's chain.
        if (ability.api == QLatin1String("Dig") &&
            ability.param(QStringLiteral("Attacking")).trimmed() == attackingDefenderOrPlaneswalkerForm() &&
            !triggerScope.hasTriggeredDefendingPlayer) {
            registeredReasons.append(QStringLiteral("param:Dig.Attacking"));
        }
        // CHANGEZONE-ATTACKING-DEFENDER: the same form on a ChangeZone (Zara, Renegade Recruiter).
        if (ability.api == QLatin1String("ChangeZone") &&
            ability.param(QStringLiteral("Attacking")).trimmed() == attackingDefenderOrPlaneswalkerForm() &&
            !triggerScope.hasTriggeredDefendingPlayer) {
            registeredReasons.append(QStringLiteral("param:ChangeZone.Attacking"));
        }
        // BLOCKING-TRIGGERED-ATTACKER: `Blocking$ TriggeredAttacker` (Aetherplasm) reads the attacking creature of
        // the trigger's event, so it stands only in a trigger chain whose event names one.
        if (ability.api == QLatin1String("ChangeZone") &&
            ability.param(QStringLiteral("Blocking")).trimmed() == QLatin1String("TriggeredAttacker") &&
            !triggerScope.hasTriggeredAttacker) {
            registeredReasons.append(QStringLiteral("param:ChangeZone.Blocking"));
        }
        // REG-COND-SVAR: the resolver's generic ConditionCheckSVar$ gate is read for every registered family
        // (hasRegisteredCondition); SetState's gate is the same one. Judge it as for any built-in effect.
        if (ability.api == QLatin1String("SetState") || hasRegisteredCondition(ability)) {
            if (ability.api != QLatin1String("SetState")) {
                registeredReasons.removeAll(QStringLiteral("param:%1.ConditionCheckSVar").arg(ability.api));
                registeredReasons.removeAll(QStringLiteral("param:%1.ConditionSVarCompare").arg(ability.api));
                registeredReasons.removeAll(QStringLiteral("param:%1.OrOtherConditionSVarCompare").arg(ability.api));
                registeredReasons.removeAll(QStringLiteral("param:ConditionCheckSVar"));
                registeredReasons.removeAll(QStringLiteral("param:ConditionSVarCompare"));
            }
            ScriptAbility gateOnly = ability;
            gateOnly.params.clear();
            for (const auto &pair : ability.params) {
                if (pair.first == QLatin1String("ConditionCheckSVar") ||
                    pair.first == QLatin1String("ConditionSVarCompare") ||
                    pair.first == QLatin1String("OrOtherConditionSVarCompare")) {
                    gateOnly.params.append(pair);
                }
            }
            checkParams(gateOnly, {}, registeredReasons, playerChosen, svars, triggerScope,
                        hasTarget || ability.has(QStringLiteral("ValidTgts")));
        }
        // T5a activation gates: IsPresent$ / PresentCompare$ / PresentZone$ / PresentDefined$ on an activated
        // ability are measured by the activation command (server_abilities reads StaticCondition::parseParams),
        // so a family's own parser leaves them to it when they are readable.
        if (ability.kind == QLatin1String("AB")) {
            ScriptAbility gateOnly;
            gateOnly.kind = ability.kind;
            gateOnly.api = ability.api;
            for (const auto &pair : ability.params) {
                if (pair.first == QLatin1String("IsPresent") || pair.first == QLatin1String("PresentCompare") ||
                    pair.first == QLatin1String("PresentZone") || pair.first == QLatin1String("PresentDefined")) {
                    gateOnly.params.append(pair);
                }
            }
            if (!gateOnly.params.isEmpty()) {
                const StaticCondition gate = StaticCondition::parseParams(gateOnly);
                if (gate.conditional && gate.isSupported() && (!svars || gate.unmeasurable(*svars).isEmpty())) {
                    for (const QString &key : {QStringLiteral("IsPresent"), QStringLiteral("PresentCompare"),
                                               QStringLiteral("PresentZone"), QStringLiteral("PresentDefined")}) {
                        registeredReasons.removeAll(QStringLiteral("param:%1.%2").arg(ability.api, key));
                        registeredReasons.removeAll(QStringLiteral("param:") + key);
                    }
                }
            }
        }
        // T5A-EXPR-REGISTERED: a family checks the link without the face's SVars, the trigger's scope or the
        // chain's target, so it refuses every non-integer amount, and the patches above lift them one API at a
        // time. Re-judge every `expr:<api>.<key>` it raised with that context, whichever family named it.
        if (svars) {
            const QString prefix = QStringLiteral("expr:%1.").arg(ability.api);
            for (qsizetype i = registeredReasons.size(); i-- > 0;) {
                const QString &reason = registeredReasons[i];
                if (!reason.startsWith(prefix)) {
                    continue;
                }
                const QString key = reason.mid(prefix.size());
                if (registeredAmountParams().contains(key) &&
                    amountIsComputable(ability, key, ability.param(key), svars, triggerScope, hasTarget, true)) {
                    registeredReasons.removeAt(i);
                }
            }
        }
        // STORE-SVAR-EXPR: the store's Expression shape depends on Type$, so its family names the type
        // (`expr:StoreSVar.Calculate`) instead of the parameter the generic pass above reads. Re-judge the shapes the
        // resolve handler (game/effects/dice_handler.cpp, StoreSvarHandler) works out.
        if (ability.api == QLatin1String("StoreSVar") && svars) {
            const QString type = ability.param(QStringLiteral("Type")).trimmed();
            const QString stored = ability.param(QStringLiteral("Expression")).trimmed();
            const auto amount = [&](const QString &text) {
                if (text.isEmpty()) {
                    return false;
                }
                const CountExpr e = CountExpr::parseAmount(text, *svars);
                return e.isSupported() && (!e.usesTarget() || hasTarget || ability.has(QStringLiteral("ValidTgts")));
            };
            static const QRegularExpression countSvarOp(
                QStringLiteral("^([A-Za-z_][A-Za-z0-9_]*)/(Plus|Minus|Times)\\.(.+)$"));
            static const QRegularExpression calculateOp(QStringLiteral("^([^/]+)/(Plus|Minus|Times)\\.([^/]+)$"));
            bool readable = false;
            if (type == QLatin1String("CountSVar")) {
                const QRegularExpressionMatch op = countSvarOp.match(stored);
                readable = op.hasMatch() ? amount(op.captured(1)) && amount(op.captured(3)) : amount(stored);
            } else if (type == QLatin1String("Calculate")) {
                const QRegularExpressionMatch op = calculateOp.match(stored);
                readable = op.hasMatch() ? amount(op.captured(1)) && amount(op.captured(3)) : amount(stored);
            } else if (type == QLatin1String("Count")) {
                // Forge's Type$ Count writes `Count$` in front of the expression (`Delirium.1.0`).
                readable = amount(stored) || amount(QStringLiteral("Count$") + stored);
            }
            if (readable) {
                registeredReasons.removeAll(
                    QStringLiteral("expr:StoreSVar.%1").arg(type.isEmpty() ? QStringLiteral("Type") : type));
            }
        }
        reasons.append(registeredReasons);
        reasons.append(triggeredReasons);
        dropCostAnnounceReasons(ability, reasons, svars, triggerScope, hasTarget);
        dropUnreadActivationReasons(ability, reasons);
        return attributedZoneReasons(reasons);
    }
    if (ability.api == QLatin1String("Craft")) {
        // KW-CRAFT: the materials are read from the Craft$ text by CraftSpec, not by a generic parameter reader.
        const CraftSpec craft = CraftSpec::parse(ability.param(QStringLiteral("Craft")));
        if (!craft.present) {
            reasons.append(QStringLiteral("craft:unparsed"));
        } else {
            for (const QString &reason : craft.reasons) {
                reasons.append(QStringLiteral("craft:") + reason);
            }
        }
    }
    if (ability.api == QLatin1String("ChangeX") && !changeXTriggerForm(ability, triggerScope)) {
        // ChangeX rewrites the X of the spell a trigger is about; any other subject is not read. Judged for the
        // whole link so a ChangeX with no Defined$ is refused too.
        reasons.append(QStringLiteral("defined:ChangeX.") + ability.param(QStringLiteral("Defined")).trimmed());
    }
    if (ability.api == QLatin1String("ActivateAbility")) {
        // The handler runs only `Type$ Land | ManaAbility$ True`; a link missing either is refused here too.
        for (const char *required : {"Type", "ManaAbility"}) {
            if (!ability.has(QString::fromLatin1(required))) {
                reasons.append(QStringLiteral("param:ActivateAbility.") + QString::fromLatin1(required));
            }
        }
    }
    const auto api = supportedApis().constFind(ability.api);
    if (api == supportedApis().constEnd()) {
        reasons.append(QStringLiteral("api:") + ability.api);
    } else {
        checkParams(ability, api.value(), reasons, playerChosen, svars, triggerScope, hasTarget, loneParentTarget);
        checkTargets(ability, reasons);
        // TGTS-NOT-TRIGGERED-ACTIVATOR: `ValidTgts$ Player.!TriggeredActivator` (The Lord of Pain) drops the player
        // who activated the trigger, which only a trigger event that names the activator supplies.
        if (ability.has(QStringLiteral("ValidTgts")) &&
            TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).notTriggeredActivator &&
            !triggerScope.hasTriggeredActivator) {
            reasons.append(QStringLiteral("valid:ValidTgts.Player.!TriggeredActivator"));
        }
        reasons.append(triggeredReasons);
    }
    dropCostAnnounceReasons(ability, reasons, svars, triggerScope, hasTarget);
    dropUnreadActivationReasons(ability, reasons);
    return attributedZoneReasons(reasons);
}

QStringList targetLimitReasons(const ScriptAbility &ability, const QMap<QString, QString> *svars, const QString &key)
{
    if (!ability.has(key)) {
        return {};
    }
    if (!ability.has(QStringLiteral("ValidTgts")) ||
        (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")), true).players != TargetSpec::None &&
         !TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")), true).hasCards) ||
        ability.has(QStringLiteral("Defined"))) {
        return {QStringLiteral("param:%1.%2").arg(ability.api, key)}; // only a targeted card move reads it
    }
    const QString text = ability.param(key).trimmed();
    bool ok = false;
    const int amount = text.toInt(&ok);
    if (ok && amount >= 0) {
        return {};
    }
    if (!ok && svars && !text.isEmpty()) {
        const CountExpr expr = CountExpr::parseAmount(text, *svars);
        if (expr.isSupported() && !expr.usesTarget() && !expr.usesParentTarget() && !expr.usesTriggeredCard() &&
            !expr.usesTriggeredAttacker() && !expr.usesTriggeredSpell() && !expr.usesTriggeredDefendingPlayer() &&
            !expr.usesTriggeredPlayer() && !expr.usesTriggerRememberedCmc() && !expr.usesTriggerLifeAmount() &&
            !expr.usesTriggerDamageAmount() && !expr.usesTriggerAmount() && !expr.usesTriggerStormCount() &&
            !expr.usesTriggerAttackerCount()) {
            return {};
        }
    }
    return {QStringLiteral("param:%1.%2").arg(ability.api, key)};
}

bool chooserNamesOnePlayer(const QString &who)
{
    const QString form = who.trimmed();
    if (form.isEmpty()) {
        return false;
    }
    // One opponent at the table: the server asks the caster which one when several are left (chooserOrAsk). The
    // PlayerSpec form is a set (all opponents), so it is read here instead (review-G1: any every-opponent word).
    if (PlayerSpec::parse(form).isOpponentsOnly()) {
        return true;
    }
    // The server reads Forge's spelling of the attacked player as the trigger's defending player.
    const QString specForm =
        form == QLatin1String("DefendingPlayer") ? QStringLiteral("TriggeredDefendingPlayer") : form;
    const PlayerSpec spec = PlayerSpec::parse(specForm);
    // review-G1 (#4426): a property on an opponent base (`Opponent.withMoreLandsThanYou`) names some opponents, not
    // one chooser; the zone gate and the server chooser refuse it alike.
    if (spec.isNarrowedOpponents()) {
        return false;
    }
    return spec.namesOnePlayer();
}

bool definedBesidePlayerTarget(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("ValidTgts")) || !ability.has(QStringLiteral("Defined")) ||
        !handlerActsOnDefinedBesidePlayerTarget(ability.api)) {
        return false;
    }
    const DefinedSpec defined = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
    if (defined.kind == DefinedSpec::Combined || defined.kind == DefinedSpec::Unsupported || defined.needsTarget() ||
        defined.hasPlayerPart()) {
        return false;
    }
    const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    return spec.isSupported() && spec.players != TargetSpec::None && !spec.hasCards;
}

QStringList checkAbilityLink(const ScriptAbility &ability,
                             bool playerChosen,
                             const QMap<QString, QString> *svars,
                             const TriggerScope &triggerScope,
                             bool hasTarget,
                             LateUnless lateUnless)
{
    if (lateUnless != LateUnless::No) {
        // t8-796a: the resolver plans late a link whose UnlessCost$ reads the number an earlier ChooseNumber link of
        // the same chain picks (the chain walk judged that the picker is the payer); it is judged with that picker
        // known.
        return checkAbilityLinkInChain(ability, playerChosen, svars, triggerScope, hasTarget, true,
                                       UnlessSpec::parse(ability, svars).payerText, lateUnless == LateUnless::LateStore,
                                       true);
    }
    // No chain walk: there is no parent link to judge, so a target of any count stands for ParentTarget, as before.
    return checkAbilityLinkInChain(ability, playerChosen, svars, triggerScope, hasTarget, true);
}

/// SPLICE: @p text with every SVar name in @p renamed replaced as a whole identifier. Names are matched between
/// non-identifier characters, so `X/Plus.1` renames its `X` and leaves `Plus.1` alone.
static QString renameSvarRefs(const QString &text, const QMap<QString, QString> &renamed)
{
    if (renamed.isEmpty() || text.isEmpty()) {
        return text;
    }
    const auto isNameChar = [](const QChar c) { return c.isLetterOrNumber() || c == QLatin1Char('_'); };
    QString out;
    out.reserve(text.size());
    int i = 0;
    while (i < text.size()) {
        if (!isNameChar(text.at(i))) {
            out += text.at(i);
            ++i;
            continue;
        }
        int end = i + 1;
        while (end < text.size() && isNameChar(text.at(end))) {
            ++end;
        }
        const QString token = text.mid(i, end - i);
        out += renamed.value(token, token);
        i = end;
    }
    return out;
}

SplicedChain
spliceChain(const CardFace &host, const CardFace &spliced, const QString &prefix, const QMap<QString, QString> &taken)
{
    SplicedChain out;
    out.face = host;
    // A name the host or an earlier spliced card already has would be overwritten by this card's value (and this
    // card's chain would read theirs), so it is renamed for this card alone.
    QMap<QString, QString> renamed;
    for (auto it = spliced.svars.cbegin(); it != spliced.svars.cend(); ++it) {
        if (host.svars.contains(it.key()) || taken.contains(it.key())) {
            renamed.insert(it.key(), prefix + it.key());
        }
    }
    for (auto it = spliced.svars.cbegin(); it != spliced.svars.cend(); ++it) {
        const QString name = renamed.value(it.key(), it.key());
        const QString value = renameSvarRefs(it.value(), renamed);
        out.face.svars.insert(name, value);
        out.added.insert(name, value);
    }
    for (const ScriptAbility &ability : spliced.abilities) {
        if (ability.kind != QLatin1String("SP")) {
            continue;
        }
        ScriptAbility link = ability;
        for (auto &param : link.params) {
            param.second = renameSvarRefs(param.second, renamed);
        }
        out.links.append(link);
    }
    return out;
}

QStringList checkTriggerLine(const CardFace &face, const ScriptAbility &trigger, bool remembers, bool remembersPlayers)
{
    QStringList reasons;
    checkTrigger(face, trigger, reasons, remembers, false, false, remembersPlayers);
    return attributedZoneReasons(reasons);
}

QStringList checkEffectTriggerLine(const CardFace &face, const ScriptAbility &trigger, bool remembers, bool delayed)
{
    // P3b: an Effect's own trigger is run at the end of the causing command when its chain asks nothing, like a
    // printed `Static$ True` line (a granted trigger is not: it has no Effect entry to read or end).
    QStringList reasons;
    checkTrigger(face, trigger, reasons, remembers, true, true, false, delayed);
    return attributedZoneReasons(reasons);
}

bool selfLeaveClearsImprintTrigger(const CardFace &face, const ScriptAbility &trigger)
{
    if (trigger.api != QLatin1String("ChangesZone") ||
        trigger.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Battlefield") ||
        trigger.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self")) {
        return false;
    }
    ScriptAbility link = ScriptAbility::parse(face.svars.value(trigger.param(QStringLiteral("Execute")).trimmed()));
    bool clears = false;
    for (int depth = 0; depth < 8 && link.isValid(); ++depth) {
        if (link.api != QLatin1String("Cleanup")) {
            return false;
        }
        for (const auto &param : link.params) {
            if (param.first == QLatin1String("ClearImprinted") && param.second.trimmed() == QLatin1String("True")) {
                clears = true;
            } else if (param.first != QLatin1String("SubAbility")) {
                return false;
            }
        }
        const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty()) {
            return clears;
        }
        link = ScriptAbility::parse(face.svars.value(next));
    }
    return false;
}

bool staticEntersCostTrigger(const CardFace &face, const ScriptAbility &trigger)
{
    return staticEntersCostOffer(face, trigger);
}

bool staticTriggerRuns(const CardFace &face, const ScriptAbility &trigger)
{
    return staticLineRuns(face, trigger, TriggerSpec::parse(trigger));
}

bool triggerReadsTappedCards(const CardFace &face, const ScriptAbility &trigger)
{
    QString name = trigger.param(QStringLiteral("Execute")).trimmed();
    for (int depth = 0; !name.isEmpty() && depth < 16 && face.svars.contains(name); ++depth) {
        const ScriptAbility link = ScriptAbility::parse(face.svars.value(name));
        if (DefinedSpec::parse(link.param(QStringLiteral("RememberObjects"))).kind ==
            DefinedSpec::TriggeredSpellTapped) {
            return true;
        }
        name = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    return false;
}

bool effectStaticTriggerRuns(const CardFace &face, const ScriptAbility &trigger, bool remembers)
{
    return staticLineRuns(face, trigger, TriggerSpec::parse(trigger), remembers, true);
}

QStringList checkAbilityChain(const CardFace &face, const ScriptAbility &ability)
{
    return checkAbilityChain(face, ability, false);
}

QStringList checkAbilityChain(const CardFace &face, const ScriptAbility &ability, bool remembers)
{
    QStringList reasons;
    int targeted = 0;
    bool playerChosen = entersChoosingPlayer(face);
    ChainFlow flow;
    flow.remembers = remembers; // a host that keeps cards: the chain reads them as an earlier link's
    flow.remembersCards = remembers;
    checkChain(face, ability, reasons, targeted, playerChosen, flow);
    return attributedZoneReasons(reasons);
}

QStringList checkAbilityChain(const CardFace &face, const ScriptAbility &ability, const TriggerScope &triggerScope)
{
    QStringList reasons;
    int targeted = 0;
    bool playerChosen = entersChoosingPlayer(face);
    ChainFlow flow;
    checkChain(face, ability, reasons, targeted, playerChosen, flow, 0, triggerScope);
    return attributedZoneReasons(reasons);
}

QStringList checkStaticLine(const CardFace &face, const ScriptAbility &ability)
{
    QStringList reasons;
    checkStatic(face, ability, reasons);
    return attributedZoneReasons(reasons);
}

QStringList checkLinkParams(const ScriptAbility &ability,
                            const QSet<QString> &allowed,
                            bool playerChosen,
                            const QMap<QString, QString> *svars)
{
    QStringList reasons;
    checkParams(ability, allowed, reasons, playerChosen, svars);
    return attributedZoneReasons(reasons);
}

bool isPlayerProtectionPump(const ScriptAbility &ability)
{
    return ability.api == QLatin1String("Pump") && !ability.has(QStringLiteral("ValidTgts")) &&
           ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("You") &&
           ability.param(QStringLiteral("KW")).trimmed() == QLatin1String(kPlayerProtectionKeyword) &&
           !ability.has(QStringLiteral("NumAtt")) && !ability.has(QStringLiteral("NumDef"));
}

/// PUMP-QUALITY-KW: a keyword with a quality the server reads, `Hexproof:<quality>[:<description>]`, when the quality
/// is a selector ValidSelector understands (the targeting check parses it the same way).
bool qualifiedKeyword(const QString &keyword)
{
    if (!keyword.startsWith(QLatin1String("Hexproof:"))) {
        return false;
    }
    const QString quality = keyword.mid(9).section(QLatin1Char(':'), 0, 0).trimmed();
    return !quality.isEmpty() && keywordQualitySelector(quality).isSupported();
}

bool isPlayerKeywordPump(const ScriptAbility &ability)
{
    const QString who = ability.param(QStringLiteral("Defined")).trimmed();
    if (ability.api != QLatin1String("Pump") || ability.has(QStringLiteral("ValidTgts")) ||
        ability.has(QStringLiteral("NumAtt")) || ability.has(QStringLiteral("NumDef")) ||
        (who != QLatin1String("You") && who != QLatin1String("Player"))) {
        return false;
    }
    bool any = false;
    for (const QString &part : ability.param(QStringLiteral("KW")).split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
        const QString keyword = part.trimmed();
        // PLAYER-PROTECTION-FROM-PLAYER: `Protection:Player.PlayerUID_ChosenPlayerUID` with a `DefinedKW$` that names
        // the player (Eon Frolicker, Guardian Archon); the server resolves it to that player's id when the pump runs.
        const bool fromPlayer = isChosenPlayerProtection(keyword) && ability.has(QStringLiteral("DefinedKW"));
        if (keyword != QLatin1String("Hexproof") && keyword != QLatin1String("Shroud") && !qualifiedKeyword(keyword) &&
            !fromPlayer) {
            return false;
        }
        any = true;
    }
    return any;
}

QString hiddenPumpKeyword(const QString &keyword)
{
    // PUMP-HIDDEN-KW: the three hidden keywords a Pump grants (`KW$ HIDDEN ...`), by their Forge text.
    if (!keyword.startsWith(QLatin1String("HIDDEN "))) {
        return {};
    }
    const QString text = keyword.mid(7).trimmed();
    if (text == QLatin1String("CARDNAME can't block.")) {
        return QString::fromLatin1(kPumpCantBlock);
    }
    if (text == QLatin1String("This card doesn't untap during your next untap step.")) {
        return QString::fromLatin1(kPumpNoUntap);
    }
    if (text == QLatin1String("CARDNAME's power and toughness are switched")) {
        return QString::fromLatin1(kPumpSwitchPT);
    }
    if (text == QLatin1String("CARDNAME must be blocked if able.")) {
        return QString::fromLatin1(kPumpMustBeBlocked);
    }
    if (text == QLatin1String("All creatures able to block CARDNAME do so.")) {
        return QString::fromLatin1(kPumpAllMustBlock);
    }
    return {};
}

/// PUMP-COMBAT-KW: Infect and Wither, `Landwalk:<basic type>` and `Toxic:N`. Combat reads a granted keyword like a
/// printed one (combatKeywordsOf): Infect/Wither damage to creatures is refused for the players, Infect poisons a
/// player, Toxic:N adds N poison counters when the creature's combat damage to a player is dealt, and a landwalk is an
/// advisory issue; the parameter stays in the string.
static bool combatParamKeyword(const QString &keyword)
{
    if (keyword == QLatin1String("Infect") || keyword == QLatin1String("Wither")) {
        return true;
    }
    if (keyword.startsWith(QLatin1String("Landwalk:"))) {
        static const QSet<QString> basics = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
        return basics.contains(keyword.mid(9));
    }
    if (keyword.startsWith(QLatin1String("Toxic:"))) {
        static const QRegularExpression amount(QStringLiteral("^[1-9][0-9]*$"));
        return amount.match(keyword.mid(6)).hasMatch();
    }
    return false;
}

/// PUMP-COST-KW: a keyword that carries a cost or a cast permission (`Suspend`, `Flashback:2 R G`, `Unearth:5`,
/// `Equip:1`, ...). A Pump only grants the keyword: the permission, the extra cost or the triggered/activated ability
/// it stands for is the player's to apply by hand, like Persist's trigger, so the keyword is shown on the card and,
/// where a reader exists, read from the granted list (Flash on a card in hand). The family is matched before its
/// first ':' and the rest is read by the parser the printed keyword uses (AltCastSpec for a graveyard cast, Cost for
/// the paid ones), so a malformed shape stays manual. `CardManaCost` is the pumped card's own mana cost; the
/// graveyard readers make the same substitution.
static bool costBearingPumpKeyword(const QString &keyword)
{
    QString text = keyword.trimmed();
    text.replace(QLatin1String("CardManaCost"), QLatin1String("1"));
    const QString family = text.section(QLatin1Char(':'), 0, 0).trimmed();
    const QString fields = text.mid(family.size()).trimmed(); // ":...", empty for the bare keyword
    if (!fields.isEmpty() && !fields.startsWith(QLatin1Char(':'))) {
        return false; // "Flash 2" is not a shape any keyword has
    }
    const bool noParam = fields.isEmpty();
    const QStringList parts = noParam ? QStringList() : fields.mid(1).split(QLatin1Char(':'));
    const QString rest = parts.join(QLatin1Char(':')).trimmed();
    const auto numbered = [&] {
        bool ok = false;
        const int n = parts.size() == 1 ? rest.toInt(&ok) : 0;
        return ok && n >= 1;
    };
    const auto costed = [&] { return parts.size() == 1 && !rest.isEmpty() && Cost::parse(rest).isSupported(); };

    if (family == QLatin1String("Suspend")) {
        // `Suspend` alone (an exiled card gains it), or `Suspend:<N>:<cost>` / `Suspend:X:<cost>`: the time counters
        // and the cast cost are the player's to work through.
        if (noParam) {
            return true;
        }
        bool isInt = false;
        const int time = parts.size() == 2 ? parts[0].trimmed().toInt(&isInt) : 0;
        const bool xTime = parts.size() == 2 && parts[0].trimmed() == QLatin1String("X");
        return parts.size() == 2 && (xTime || (isInt && time >= 1)) && !parts[1].trimmed().isEmpty() &&
               Cost::parse(parts[1]).isSupported();
    }
    if (family == QLatin1String("Rebound") || family == QLatin1String("Paradigm") ||
        family == QLatin1String("Cipher") || family == QLatin1String("Epic") || family == QLatin1String("Decayed") ||
        family == QLatin1String("Flash") || family == QLatin1String("Jump-start") || family == QLatin1String("Storm") ||
        family == QLatin1String("Gravestorm")) {
        return noParam; // these have no parameter of their own
    }
    if (family == QLatin1String("Vanishing")) {
        return noParam || numbered();
    }
    if (family == QLatin1String("Afterlife") || family == QLatin1String("Casualty")) {
        return numbered();
    }
    if (family == QLatin1String("Cumulative upkeep") || family == QLatin1String("Echo") ||
        family == QLatin1String("Embalm") || family == QLatin1String("Encore") || family == QLatin1String("Equip") ||
        family == QLatin1String("Eternalize") || family == QLatin1String("Fortify") ||
        family == QLatin1String("Offspring") || family == QLatin1String("Warp")) {
        return costed();
    }
    if (family == QLatin1String("Blitz")) {
        // Blitz:<cost>:<what it may be cast as>; the selector only describes the permission.
        return parts.size() == 2 && Cost::parse(parts[0]).isSupported() && !parts[1].trimmed().isEmpty();
    }
    if (family == QLatin1String("Flashback") || family == QLatin1String("Unearth") ||
        family == QLatin1String("Escape") || family == QLatin1String("Harmonize")) {
        const AltCastSpec spec = AltCastSpec::parse(text);
        return noParam || (spec.kind != AltCastSpec::None && spec.isSupported());
    }
    return false;
}

namespace
{
/// Whether a Pump's target is on the battlefield (its default zone, or one named beside it).
bool pumpReachesBattlefield(const ScriptAbility &ability)
{
    const QString zones = ability.param(QStringLiteral("PumpZone")).trimmed();
    if (zones.isEmpty()) {
        return true;
    }
    for (const QString &part : zones.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString zone = part.trimmed();
        if (zone == QLatin1String("Battlefield") || zone == QLatin1String("All")) {
            return true;
        }
    }
    return false;
}

/// PUMP-COST-KW: the rules a Pump's granted cost-bearing keyword gives are actually run only for the forms the server
/// reads from the buff or the graveyard cast book: a battlefield Equip (GRANTED-EQUIP) and the PumpZone$ Graveyard
/// permissions the FlashbackGrantHandler records (Flashback, Escape, Unearth, Harmonize, Jump-start, Embalm, Encore).
/// A granted Flash is not read by the cast-timing check (flashPermission reads statics, not a Pump's buff), so it stays
/// a manual reason with the other unrun cost keywords.
bool pumpKeywordAutomated(const ScriptAbility &ability, const QString &keyword)
{
    const QString trimmed = keyword.trimmed();
    if (graveyardKeywordPump(ability) && trimmed == ability.param(QStringLiteral("KW")).trimmed()) {
        return true;
    }
    const QString family = trimmed.section(QLatin1Char(':'), 0, 0).trimmed();
    if (family == QLatin1String("Equip") && pumpReachesBattlefield(ability)) {
        return true;
    }
    return false;
}
} // namespace

QString pumpKeywordManualReason(const ScriptAbility &ability, const QString &keyword)
{
    if (!costBearingPumpKeyword(keyword) || pumpKeywordAutomated(ability, keyword)) {
        return {};
    }
    const QString family = keyword.trimmed().section(QLatin1Char(':'), 0, 0).trimmed();
    return family.isEmpty() ? QString() : QStringLiteral("pump-kw-manual:") + family;
}

QString grantedKeywordManualFamily(const QString &keyword, const QMap<QString, QString> &svars, bool buffGrant)
{
    const QString family = keyword.trimmed().section(QLatin1Char(':'), 0, 0).trimmed();
    if (buffGrant && family == QLatin1String("Equip")) {
        return {}; // an Animate/Pump buff's Equip is an activated ability the server runs (GRANTED-EQUIP)
    }
    // Cost-bearing and triggered families that only show the granted keyword: the printed line expands into a
    // trigger, cost or permission at parse time, and the granted copy never re-creates it.
    static const QSet<QString> manual = {
        QStringLiteral("Suspend"),    QStringLiteral("Rebound"),     QStringLiteral("Paradigm"),
        QStringLiteral("Cipher"),     QStringLiteral("Epic"),        QStringLiteral("Decayed"),
        QStringLiteral("Jump-start"), QStringLiteral("Storm"),       QStringLiteral("Gravestorm"),
        QStringLiteral("Vanishing"),  QStringLiteral("Afterlife"),   QStringLiteral("Casualty"),
        QStringLiteral("Echo"),       QStringLiteral("Embalm"),      QStringLiteral("Encore"),
        QStringLiteral("Equip"),      QStringLiteral("Eternalize"),  QStringLiteral("Fortify"),
        QStringLiteral("Offspring"),  QStringLiteral("Warp"),        QStringLiteral("Blitz"),
        QStringLiteral("Flashback"),  QStringLiteral("Unearth"),     QStringLiteral("Escape"),
        QStringLiteral("Harmonize"),  QStringLiteral("Afflict"),     QStringLiteral("Annihilator"),
        QStringLiteral("Modular"),    QStringLiteral("Poisonous"),   QStringLiteral("Absorb"),
        QStringLiteral("Bushido"),    QStringLiteral("Bloodthirst"), QStringLiteral("Firebending"),
        QStringLiteral("Fabricate"),  QStringLiteral("Soulshift"),   QStringLiteral("Crew"),
        QStringLiteral("Saddle"),     QStringLiteral("Outlast"),     QStringLiteral("Mobilize"),
        QStringLiteral("Morph"),      QStringLiteral("Megamorph"),   QStringLiteral("Disguise")};
    if (!manual.contains(family)) {
        return {};
    }
    // A cost-bearing family keeps its shape check: a malformed form is already refused by `keyword:`.
    if (family == QLatin1String("Equip") || family == QLatin1String("Crew") || family == QLatin1String("Saddle") ||
        family == QLatin1String("Outlast") || family == QLatin1String("Mobilize") || family == QLatin1String("Morph") ||
        family == QLatin1String("Megamorph") || family == QLatin1String("Disguise")) {
        if (!grantedCostKeywordReadable(keyword, svars)) {
            return {};
        }
    }
    return family;
}

/// PUMP-SIMPLE-KW: the markers a plain `can't ...` Pump text stands for, or empty. Forge writes the HIDDEN restrictions
/// with or without the prefix; combat reads the markers like printed restrictions
/// (server_combat_restrictions.cpp). A damage-redirection shield has no reader, so it is shown as written.
static QStringList pumpRestrictionKeywords(const QString &text)
{
    if (text == QLatin1String("CARDNAME can't attack or block.")) {
        return {QString::fromLatin1(kPumpCantBlock), QString::fromLatin1(kPumpCantAttack)};
    }
    if (text == QLatin1String("CARDNAME can't block.")) {
        return {QString::fromLatin1(kPumpCantBlock)};
    }
    if (text == QLatin1String("CARDNAME can't attack.")) {
        return {QString::fromLatin1(kPumpCantAttack)};
    }
    if (text == QLatin1String("Damage that would be dealt to CARDNAME can't be redirected.")) {
        return {text};
    }
    return {};
}

/// PUMP-PARAM-KW: a parameterised keyword a Pump may grant, kept as written so every reader sees the line a printed
/// keyword gives it. Protection keeps any quality (ProtectionSpec answers Unknown for one it can't read, so a target is
/// never refused on a guess). Landwalk keeps its type text (the combat advisory matches it against the defender's lands
/// and resolves ChosenType from the attacker's choice). A fixed Ward is offered and paid like a printed one. The
/// numbered families have no reader: the card shows them and their triggers stay with the players.
static bool pumpParamKeyword(const QString &keyword)
{
    const QString family = keyword.section(QLatin1Char(':'), 0, 0).trimmed();
    const QString parameter = keyword.section(QLatin1Char(':'), 1, 1).trimmed();
    if (family == QLatin1String("Protection") || family == QLatin1String("Landwalk")) {
        return keyword == family || !parameter.isEmpty();
    }
    static const QRegularExpression numbered(
        QStringLiteral(R"(^(Annihilator|Firebending|Mobilize|Rampage):[1-9]\d*$)"));
    return numbered.match(keyword).hasMatch() || isFixedWard(keyword);
}

QStringList pumpKeywords(const QString &kw, QStringList *unsupported)
{
    static const QSet<QString> simple = {"Flying", "Trample", "Deathtouch", "Lifelink", "First Strike", "Double Strike",
                                         "Vigilance", "Menace", "Indestructible", "Hexproof", "Reach", "Haste",
                                         "Shroud", // PUMP-PARAMS: targeting reads a granted Shroud
                                         // S4a: Persist, Undying and Myriad are shown on the pumped card like the
                                         // static grant list (statics/continuous.cpp); their trigger stays manual.
                                         "Persist", "Undying", "Myriad",
                                         // COMBAT-STATICS: evasion a Pump grants; combat flags it on the attacker
                                         // like a printed one (server_combat.cpp refreshIssues).
                                         "Fear", "Intimidate", "Skulk", "Shadow", "Horsemanship",
                                         // PUMP-PROTECT-EACH-COLOR: ProtectionSpec reads it from the granted list.
                                         "Protection from each color",
                                         // PUMP-PROTECT-COLOR: protectedFrom reads the granted colour for targeting,
                                         // blocking and damage (ProtectionSpec colour word).
                                         "Protection from white", "Protection from blue", "Protection from black",
                                         "Protection from red", "Protection from green",
                                         // PUMP-BANDING: combat reads a granted Banding like a printed one
                                         // (hasBandingKeyword): the damage of a banded fight stays manual.
                                         "Banding",
                                         // PUMP-PREVENT: effectPreventsDamage reads the granted line for the
                                         // permanent that has it (to / by / both, any damage or combat only).
                                         "Prevent all damage that would be dealt to CARDNAME.",
                                         "Prevent all damage that would be dealt by CARDNAME.",
                                         "Prevent all damage that would be dealt to and dealt by CARDNAME.",
                                         "Prevent all combat damage that would be dealt to CARDNAME.",
                                         "Prevent all combat damage that would be dealt by CARDNAME.",
                                         "Prevent all combat damage that would be dealt to and dealt by CARDNAME.",
                                         // PUMP-SIMPLE-KW: plain keywords with no server reader of their own; the
                                         // pumped card shows them and the trigger each stands for stays with the
                                         // players, exactly as when printed. A granted Double team only shows:
                                         // the trigger is expanded from the printed K: line alone.
                                         "Double team", "Battle cry", "Melee", "Exalted", "Flanking", "Prowess",
                                         // The attack check reads Defender from the effective keyword list
                                         // (server_combat.cpp).
                                         "Defender",
                                         // A pile marker a script keeps in KW$ for the card's own follow-up;
                                         // nothing else reads it.
                                         "\"Left\" pile", "\"Right\" pile"};
    QStringList result;
    for (const QString &part : kw.split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
        const QString keyword = part.trimmed();
        // PUMP-SIMPLE-KW: a can't-attack/block text, HIDDEN or not, and the redirection shield.
        const QString text = keyword.startsWith(QLatin1String("HIDDEN ")) ? keyword.mid(7).trimmed() : keyword;
        if (const QStringList markers = pumpRestrictionKeywords(text); !markers.isEmpty()) {
            for (const QString &marker : markers) {
                if (!result.contains(marker)) {
                    result.append(marker);
                }
            }
            continue;
        }
        if (const QString hidden = hiddenPumpKeyword(keyword); !hidden.isEmpty()) {
            if (!result.contains(hidden)) {
                result.append(hidden);
            }
        } else if (simple.contains(keyword) || combatParamKeyword(keyword) || pumpParamKeyword(keyword) ||
                   qualifiedKeyword(keyword) || costBearingPumpKeyword(keyword)) {
            // PUMP-QUALITY-KW: `Hexproof:Black` keeps its quality so targeting reads it (hexproof from black).
            // PUMP-COST-KW: a cost or permission keyword is granted as written; its own rules stay with the player.
            if (!result.contains(keyword)) {
                result.append(keyword);
            }
        } else if (unsupported) {
            unsupported->append(keyword);
        }
    }
    return result;
}

bool changesTypes(const ScriptAbility &ability)
{
    if (!ability.isValid() || ability.api != QLatin1String("Continuous")) {
        return false;
    }
    static const QRegularExpression typeKey(QStringLiteral("^(Add|Remove|Set)[A-Za-z]*Types?$"));
    for (const auto &[key, value] : ability.params) {
        if (typeKey.match(key).hasMatch()) {
            return true;
        }
    }
    return false;
}

/// The server phase numbers an `ActivationPhases$` list names (`Upkeep->BeginCombat`, `Declare Attackers`, comma
/// separated); empty when any name is unknown or a range runs backwards. Forge's Cleanup follows the end step and the
/// server has no phase of its own for it, so it shares the end-of-turn phase (the end step covers both).
QSet<int> activationPhaseNumbers(const QString &text)
{
    static const QHash<QString, int> numbers = {{"Untap", 0},
                                                {"Upkeep", 1},
                                                {"Draw", 2},
                                                {"Main1", 3},
                                                {"BeginCombat", 4},
                                                {"Declare Attackers", 5},
                                                {"Declare Blockers", 6},
                                                {"Combat Damage", 7},
                                                {"EndCombat", 8},
                                                {"Main2", 9},
                                                {"End of Turn", 10},
                                                {"Cleanup", 10}};
    QSet<int> phases;
    for (const QString &part : text.split(QLatin1Char(','))) {
        const QStringList ends = part.split(QStringLiteral("->"));
        const int first = numbers.value(ends.first().trimmed(), -1);
        const int last = numbers.value(ends.last().trimmed(), -1);
        if (ends.size() > 2 || first < 0 || last < first) {
            return {};
        }
        for (int phase = first; phase <= last; ++phase) {
            phases.insert(phase);
        }
    }
    return phases;
}

ActivationRestriction ActivationRestriction::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    ActivationRestriction r;
    if (ability.has(QStringLiteral("SorcerySpeed"))) {
        const QString v = ability.param(QStringLiteral("SorcerySpeed")).trimmed();
        if (v.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
            r.sorcerySpeed = true;
        } else if (v.compare(QLatin1String("False"), Qt::CaseInsensitive) != 0) {
            r.reasons.append(QStringLiteral("param:%1.SorcerySpeed").arg(ability.api));
        }
    }
    if (ability.has(QStringLiteral("ActivationLimit"))) {
        const QString text = ability.param(QStringLiteral("ActivationLimit")).trimmed();
        bool ok = false;
        const int n = text.toInt(&ok);
        if (ok && n >= 1) {
            r.limit = n;
        } else if (!ok && svars) {
            // ACTIVATION-LIMIT: the limit is a count the server works out at activation (server_abilities.cpp).
            // A count of a target isn't known then, so it keeps the refusal.
            const CountExpr expr = CountExpr::parseAmount(text, *svars);
            if (expr.isSupported() && !expr.usesTarget() && !expr.usesParentTarget()) {
                r.limitText = text;
            }
        }
        if (r.limit == 0 && r.limitText.isEmpty()) {
            r.reasons.append(QStringLiteral("param:%1.ActivationLimit").arg(ability.api));
        }
    }
    if (ability.has(QStringLiteral("Exhaust"))) {
        if (ability.param(QStringLiteral("Exhaust")).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) ==
            0) {
            r.exhaust = true;
        } else {
            r.reasons.append(QStringLiteral("param:%1.Exhaust").arg(ability.api));
        }
    }
    if (ability.has(QStringLiteral("PowerUp"))) {
        if (ability.param(QStringLiteral("PowerUp")).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) ==
            0) {
            r.powerUp = true;
        } else {
            r.reasons.append(QStringLiteral("param:%1.PowerUp").arg(ability.api));
        }
    }
    if (ability.has(QStringLiteral("Activation"))) {
        if (ability.param(QStringLiteral("Activation")).trimmed() == QLatin1String("Blessing")) {
            r.blessing = true;
        } else {
            r.reasons.append(QStringLiteral("param:%1.Activation").arg(ability.api));
        }
    }
    // ACTIVATION-WORD: PlayerTurn$ / OpponentTurn$ are judged by the activation gate (StaticCondition::parseParams),
    // which only an activated ability's own activation reads. A granted or animated line (nothing reads its gate) and
    // checkSupport's own check (which drops these when the whole gate parses) both start from this reason.
    for (const QString &key : {QStringLiteral("PlayerTurn"), QStringLiteral("OpponentTurn")}) {
        if (ability.has(key)) {
            r.reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
        }
    }
    // BOAST / ONCE-PER-GAME / ACTIVATION-PHASES: each key is a reason whether or not its value is read; checkSupport
    // drops the read ones (printedOnly) for a printed activated ability, the only place they are enforced.
    const auto printedOnly = [&ability, &r](const QString &key, bool readable) {
        if (ability.has(key)) {
            const QString reason = QStringLiteral("param:%1.%2").arg(ability.api, key);
            r.reasons.append(reason);
            if (readable) {
                r.printedOnly.append(reason);
            }
        }
    };
    const auto isTrue = [&ability](const QString &key) {
        return ability.param(key).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
    };
    r.boast = isTrue(QStringLiteral("Boast"));
    printedOnly(QStringLiteral("Boast"), r.boast);
    r.oncePerGame = ability.param(QStringLiteral("GameActivationLimit")).trimmed() == QLatin1String("1");
    printedOnly(QStringLiteral("GameActivationLimit"), r.oncePerGame);
    r.phases = activationPhaseNumbers(ability.param(QStringLiteral("ActivationPhases")));
    printedOnly(QStringLiteral("ActivationPhases"), !r.phases.isEmpty());
    if (ability.has(QStringLiteral("Activator"))) {
        // I6: read only where the server checks who activates (a printed activated ability), so a granted line with
        // one stays manual (printedOnly). Player.Owner is the owner (server_abilities reads it);
        // Player.EnchantedController is the controller of the permanent the source is attached to (server_abilities
        // reads it).
        const QString who = ability.param(QStringLiteral("Activator")).trimmed();
        const bool readable = who == QLatin1String("Player") || who == QLatin1String("Player.Opponent") ||
                              who == QLatin1String("Opponent") || who == QLatin1String("You.!Active") ||
                              who == QLatin1String("You") || who == QLatin1String("Player.EnchantedController") ||
                              who == QLatin1String("Player.Owner");
        if (who == QLatin1String("Player.EnchantedController")) {
            r.activator = ActivationRestriction::Activator::EnchantedController;
        } else if (who == QLatin1String("Player.Owner")) {
            r.activator = ActivationRestriction::Activator::Owner;
        } else if (who == QLatin1String("Player")) {
            r.activator = ActivationRestriction::Activator::AnyPlayer;
        } else if (who == QLatin1String("Player.Opponent") || who == QLatin1String("Opponent")) {
            r.activator = ActivationRestriction::Activator::Opponents;
        } else if (who == QLatin1String("You.!Active")) {
            r.activator = ActivationRestriction::Activator::ControllerNotActive;
        }
        const QString reason = QStringLiteral("param:%1.Activator").arg(ability.api);
        r.reasons.append(reason);
        if (readable && ability.api != QLatin1String("Mana") && ability.api != QLatin1String("ManaReflected") &&
            ability.param(QStringLiteral("Planeswalker"))
                    .trimmed()
                    .compare(QLatin1String("True"), Qt::CaseInsensitive) != 0) {
            r.printedOnly.append(reason);
        } else {
            r.activator = ActivationRestriction::Activator::Controller;
        }
    }
    r.firstCombat = isTrue(QStringLiteral("ActivationFirstCombat"));
    r.afterBlockers = isTrue(QStringLiteral("ActivationAfterBlockers"));
    printedOnly(QStringLiteral("ActivationFirstCombat"), r.firstCombat && !r.phases.isEmpty());
    return r;
}

bool ActivationRestriction::activatorAllows(bool isController,
                                            bool isActivePlayer,
                                            bool isHostController,
                                            bool isOwner) const
{
    switch (activator) {
        case Activator::EnchantedController:
            return isHostController;
        case Activator::Owner:
            return isOwner;
        case Activator::AnyPlayer:
            return true;
        case Activator::Opponents:
            return !isController;
        case Activator::ControllerNotActive:
            return isController && !isActivePlayer;
        case Activator::Controller:
            break;
    }
    return isController;
}

ScriptAbility bindTempRememberedChooser(const ScriptAbility &branch, int playerId, bool bareRemembered)
{
    ScriptAbility bound = branch;
    const QString player = playerId >= 0 ? QStringLiteral("%1:%2").arg(QLatin1String(kRememberedPlayer)).arg(playerId)
                                         : QString::fromLatin1(kRememberedPlayer);
    for (auto &pair : bound.params) {
        if (pair.first != QLatin1String("Defined") && pair.first != QLatin1String("UnlessPayer")) {
            continue;
        }
        // `Player.IsRemembered` is Forge's other spelling of the remembered player; both name the chooser here.
        // A bare `Remembered` may also name cards an earlier link remembered, so it is only the chooser when the
        // script says so (`TempRemember$ Chooser`).
        const QString value = pair.second.trimmed();
        if (value == QLatin1String("Player.IsRemembered") || (bareRemembered && value == QLatin1String("Remembered"))) {
            pair.second = player;
        }
    }
    return bound;
}

bool countersRemainStatic(const ScriptAbility &ability, QStringList *reasons)
{
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("CountersRemain")) {
        return false;
    }
    QStringList why;
    for (const auto &[key, value] : ability.params) {
        if (key == QLatin1String("Mode") || key == QLatin1String("Description")) {
            continue;
        }
        if (key == QLatin1String("ValidCard") && value.trimmed() == QLatin1String("Card.Self")) {
            continue;
        }
        if (key == QLatin1String("EffectZone") && value.trimmed() == QLatin1String("All")) {
            continue;
        }
        why.append(QStringLiteral("param:") + key);
    }
    if (ability.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self")) {
        why.append(QStringLiteral("valid:") + ability.param(QStringLiteral("ValidCard")));
    }
    why.removeDuplicates();
    if (reasons) {
        *reasons = why;
    }
    return why.isEmpty();
}

bool isIgnoredParam(const QString &key)
{
    static const QSet<QString> ignored = {
        "TgtPrompt", "SacMessage", "PrecostDesc", "CostDesc", "IsCurse", "DeckHints",
        // TEXT-ONLY: prompt and title text (what a chooser or target prompt shows,
        // a reveal's heading, an announce line). The server speaks its own prompts,
        // so the value changes no rule and never blocks an effect.
        "ChoiceTitle", "ChoiceTitleAppend", "AnnounceTitle", "PrimaryPrompt", "ShowCurrentCard", "OptionQuestion",
        "OptionPrompt", "OrString", "RevealTitle", "SelectPrompt", "RepeatOptionalMessage", "OptionalAbilityPrompt",
        // ShowMessage$ turns Forge's own log line for the effect on or off; the server writes its own messages, so the
        // flag changes no rule.
        "ShowMessage",
        // UnlessAI$ is Forge's AI hint for an UnlessCost ("Never", "WillAttack"): the server asks and pays the cost the
        // same way, so the hint changes no rule.
        "UnlessAI",
        // An Optional$ Dig's "may" is its pick, which can take none: asking it
        // before the look only changes when the question appears, not the answer.
        "PromptToSkipOptionalAbility",
        // PW-LOYALTY: marks a loyalty ability; the loyalty cost and the once-per-turn
        // limit are enforced where the ability is activated and paid
        "Planeswalker", "Ultimate",
        // ACTIVATION-LIMIT: timing restrictions, enforced where the ability is
        // activated (server_abilities.cpp); values judged by ActivationRestriction
        "ActivationLimit", "SorcerySpeed", "Exhaust", "PowerUp", "Activation", "Boast", "GameActivationLimit",
        "ActivationPhases", "ActivationFirstCombat",
        // ABILITY-HEADER: how a spell is cast or an ability activated, not what its
        // effect does. NonBasicSpell marks the alternate (cleave) line of a spell,
        // AlternateCost a second way to pay an activated cost (the printed cost is
        // still paid), and Forecast the hand/upkeep ability (CardScript::parse writes
        // its timing as the activation keys the server enforces).
        "NonBasicSpell", "AlternateCost", "Forecast",
        // RING-VENTURE: a dungeon room's name and the rooms it leads to,
        // read by the Venture handler from the dungeon token script
        "RoomName", "NextRoom"};
    return key.startsWith(QLatin1String("AI")) || key.endsWith(QLatin1String("Description")) ||
           key.endsWith(QLatin1String("Desc")) || ignored.contains(key);
}

bool staticZoneOk(const ScriptAbility &ability,
                  const QSet<QString> &allowedZones,
                  QStringList &reasons,
                  const QString &key,
                  bool *everyZone,
                  bool *commandZone)
{
    bool ok = true;
    const QString text = ability.param(key, QStringLiteral("Battlefield"));
    for (const QString &raw : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString zone = raw.trimmed();
        if (everyZone && zone.compare(QLatin1String("All"), Qt::CaseInsensitive) == 0) {
            *everyZone = true; // active in every zone: no single zone to refuse
            continue;
        }
        const bool allowed = std::any_of(allowedZones.cbegin(), allowedZones.cend(), [&zone](const QString &word) {
            return word.compare(zone, Qt::CaseInsensitive) == 0;
        });
        if (!allowed) {
            reasons.append(QStringLiteral("zone:") + zone);
            ok = false;
        } else if (commandZone && zone.compare(QLatin1String("Command"), Qt::CaseInsensitive) == 0) {
            *commandZone = true;
        }
    }
    return ok;
}

QString attributedParamReason(const QString &api, const QString &reason)
{
    // A parameter reason is `<family>param:<detail>`: `param:` itself or a family prefix (`token-param:`).
    const qsizetype colon = reason.indexOf(QLatin1Char(':'));
    if (api.isEmpty() || colon < 0 || !reason.left(colon).endsWith(QLatin1String("param"))) {
        return reason;
    }
    const QString prefix = reason.left(colon + 1);
    const QString detail = reason.mid(colon + 1);
    // An empty detail names no key, and a dot means the reason already names an API (or a nested key).
    if (detail.isEmpty() || detail.contains(QLatin1Char('.'))) {
        return reason;
    }
    return prefix + api + QLatin1Char('.') + detail;
}

/// KW-COMBAT-TEXT: the `K:` families whose line is combat text rather than a parameter the server resolves: the
/// numbered families (`K:Bloodthirst:<N>`, `K:Firebending:<N>`, `K:Toxic:<N>`), the
/// `MustBeBlockedBy <ValidCard>` restriction and the sentence forms (`Living Weapon`, `Prevent all ... damage ...
/// CARDNAME.`). True when the line belongs to one of them; @p reason names a shape the parser cannot read.
/// `X` is an amount only when the script defines it. Bushido and Annihilator are expanded (`CardScript::parse`), so
/// their unexpanded shapes are reported by checkKeywords instead. Soulshift is expanded too (KW-SOULSHIFT below).
static bool combatTextKeyword(const CardFace &face, const QString &line, QString &reason)
{
    const QString text = line.trimmed();
    const QString family = text.section(QLatin1Char(':'), 0, 0).trimmed();
    static const QSet<QString> numbered = {"Firebending", "Toxic"};
    if (numbered.contains(family)) {
        const QStringList parts = text.split(QLatin1Char(':'));
        const QString amount = parts.size() == 2 ? parts[1].trimmed() : QString();
        bool isInt = false;
        const int n = amount.toInt(&isInt);
        const bool x = amount == QLatin1String("X") && face.svars.contains(QStringLiteral("X"));
        if (parts.size() != 2 || (!x && (!isInt || n < 1))) {
            reason = QStringLiteral("keyword:%1.amount").arg(family);
        }
        return true;
    }
    if (text.startsWith(QLatin1String("MustBeBlockedBy"))) {
        QString selector = text.mid(16).trimmed();
        if (selector.startsWith(QLatin1Char(':'))) {
            selector = selector.mid(1).trimmed();
        }
        if (selector.isEmpty() || !ValidSelector::parse(selector).isSupported()) {
            reason = QStringLiteral("keyword:MustBeBlockedBy.selector");
        }
        return true;
    }
    // SPLIT-SECOND: CardScript::parse expands the keyword into the two stack-zone statics the `S:` checks judge.
    // OPTIONAL-UNTAP: the player keeps the card tapped with the doesn't-untap toggle the untap step already honours.
    static const QSet<QString> markers = {"Living Weapon", "Split second"};
    if (markers.contains(family)) {
        if (text != family) {
            reason = QStringLiteral("keyword:%1.shape").arg(family);
        }
        return true;
    }
    static const QSet<QString> sentences = {"Prevent all damage that would be dealt to CARDNAME.",
                                            "Prevent all damage that would be dealt by CARDNAME.",
                                            "Prevent all damage that would be dealt to and dealt by CARDNAME.",
                                            "Prevent all combat damage that would be dealt to CARDNAME.",
                                            "Prevent all combat damage that would be dealt by CARDNAME.",
                                            "Prevent all combat damage that would be dealt to and dealt by CARDNAME."};
    if (sentences.contains(text)) {
        return true;
    }
    // KW-CHORUS: the server asks a creature spell's caster how much extra mana is paid and adds that many counters.
    if (isChorusKeyword(text)) {
        return true;
    }
    // OPTIONAL-UNTAP: the server asks the controller in the untap step (Server_Game::askOptionalUntaps).
    if (text == QLatin1String("You may choose not to untap CARDNAME during your untap step.")) {
        return true;
    }
    // Ogre Enforcer: the lethal-damage pass destroys it only when one source marked lethal damage (applyLethal).
    if (text == QLatin1String("CARDNAME can't be destroyed by lethal damage unless lethal damage dealt by a single "
                              "source is marked on it.")) {
        return true;
    }
    return false;
}

/// KW-COST-FORMS: whether a keyword's cost is one the cost reader understands. The `K:` line is reported only
/// (KCOV): the mechanic behind it (crewing for X, a non-mana ward, turning a morph up for a non-mana cost) is still
/// the players' to apply. X is read when the face defines it as a supported count, or when the keyword itself says
/// what it is (`XAlternative$ Number$ConvertedManaCost` reads the permanent's mana value).
static bool keywordCostReadable(const Cost &cost, const QMap<QString, QString> &svars, bool xIsManaValue = false)
{
    if (cost.empty || !cost.mana.valid || !cost.unknownTokens.isEmpty()) {
        return false;
    }
    const bool xKnown = xIsManaValue || (svars.contains(QStringLiteral("X")) &&
                                         CountExpr::parseAmount(QStringLiteral("X"), svars).isSupported());
    if (!xKnown) {
        for (const ManaShard &shard : cost.mana.shards) {
            if (shard.kind == ManaShard::X) {
                return false;
            }
        }
        for (const CostPart &part : cost.parts) {
            if (part.amountIsX) {
                return false;
            }
        }
    }
    return true;
}

/// The amount of a `Key$ Value` extra on a keyword line (`ReduceCost$ Y`), read as a number or a supported count.
static bool keywordExtraAmountReadable(const QString &extras, const QString &key, const QMap<QString, QString> &svars)
{
    for (const QString &pair : extras.split(QStringLiteral(" | "), Qt::SkipEmptyParts)) {
        const qsizetype dollar = pair.indexOf(QLatin1Char('$'));
        if (dollar < 0 || pair.left(dollar).trimmed() != key) {
            continue;
        }
        const QString value = pair.mid(dollar + 1).trimmed();
        bool isInt = false;
        value.toInt(&isInt);
        return isInt || (!value.isEmpty() && CountExpr::parseAmount(value, svars).isSupported());
    }
    return true;
}

/// KW-COST-FORMS: a keyword amount written `X`, read when the face defines X as a supported count (`Crew:X`,
/// `Saddle:X`). The keyword is then understood; the mechanic may still be applied by hand.
static bool keywordXAmountReadable(const QString &line, const QMap<QString, QString> &svars)
{
    return line.section(QLatin1Char(':'), 1, 1).trimmed() == QLatin1String("X") &&
           svars.contains(QStringLiteral("X")) && CountExpr::parseAmount(QStringLiteral("X"), svars).isSupported();
}

bool grantedCostKeywordReadable(const QString &keyword, const QMap<QString, QString> &svars)
{
    AttachSpec::Equip equip;
    if (AttachSpec::parseEquip(keyword, equip)) {
        const bool xAlternative = equip.extras.contains(QLatin1String("XAlternative$")) &&
                                  equip.extras.contains(QLatin1String("Number$ConvertedManaCost"));
        return keywordCostReadable(equip.cost, svars, xAlternative) && equip.selector.isSupported() &&
               (!equip.hasReduceCost ||
                (keywordExtraAmountReadable(equip.extras, QStringLiteral("ReduceCost"), svars) &&
                 keywordExtraAmountReadable(equip.extras, QStringLiteral("RaiseCost"), svars)));
    }
    const QString family = keyword.section(QLatin1Char(':'), 0, 0).trimmed();
    const QString rest = keyword.section(QLatin1Char(':'), 1, 1).trimmed();
    if (family == QLatin1String("Crew")) {
        int power = 0;
        int limit = 0;
        return AttachSpec::parseCrew(keyword, power, limit) || keywordXAmountReadable(keyword, svars);
    }
    if (family == QLatin1String("Saddle")) {
        int power = 0;
        return AttachSpec::parseSaddle(keyword, power) || keywordXAmountReadable(keyword, svars);
    }
    if (family == QLatin1String("Mobilize")) {
        bool ok = false;
        const int amount = rest.toInt(&ok);
        return (ok && amount >= 1) || keywordXAmountReadable(keyword, svars);
    }
    // #2459: a granted Cumulative upkeep keyword is not read here. CardScript::parse turns a readable grant into an
    // AddTrigger$ grant of the upkeep trigger and drops it from AddKeyword$; one it could not turn (a `$` in the
    // cost) stays manual by name (`keyword:Cumulative upkeep:<cost>`).
    if (family == QLatin1String("Outlast") || family == QLatin1String("Ward")) {
        // The first field is the cost; whatever follows is Forge's own description text.
        return keywordCostReadable(Cost::parse(rest), svars);
    }
    if (family == QLatin1String("Morph") || family == QLatin1String("Megamorph") ||
        family == QLatin1String("Disguise")) {
        // `CardManaCost` is the recipient's own mana cost, known when the keyword is applied: the shape is read
        // like the printed line (checkKeywords substitutes the face cost), and turning the card face up stays with
        // the players.
        QString costText = rest;
        costText.replace(QLatin1String("CardManaCost"), QStringLiteral("0"));
        return !rest.isEmpty() && keywordCostReadable(Cost::parse(costText), svars);
    }
    return false;
}

/// The keywords that are another way to cast the spell: CardScript::parse writes them as an AlternativeCost static, or
/// AlternativeCostStatic::forSpell reads the `K:` line itself. True when @p family is one; @p reasons says why the cost
/// on @p face can't be paid, taken from the same list the payer uses.
static bool castForCostKeyword(const CardFace &face, const QString &family, QStringList &reasons)
{
    static const QSet<QString> families = {"Bestow", "Blitz",     "Dash",      "Emerge", "Freerunning", "Impending",
                                           "Mutate", "Prototype", "Spectacle", "Warp",   "Web-slinging"};
    if (!families.contains(family)) {
        return false;
    }
    for (const AlternativeCostStatic &alt : AlternativeCostStatic::forSpell(face)) {
        const bool mine = family == QLatin1String("Emerge")      ? alt.emerge
                          : family == QLatin1String("Mutate")    ? alt.mutate
                          : family == QLatin1String("Impending") ? alt.impending
                                                                 : alt.isCastMode(family);
        if (mine) {
            reasons = alt.reasons;
            return true;
        }
    }
    reasons = {QStringLiteral("shape")}; // not expanded: the server has no such cost
    return true;
}

// Reports each `K:` line with the spec parser that covers it. Informational only (KCOV): nothing here
// vetoes a face or changes `supported`.
static void checkKeywords(const CardFace &face, QList<KeywordSupport> &out)
{
    for (int i = 0; i < face.keywords.size(); ++i) {
        const QString &line = face.keywords[i];
        KeywordSupport entry;
        entry.source = QStringLiteral("K:%1").arg(i);
        const qsizetype colon = line.indexOf(QLatin1Char(':'));
        entry.family = (colon > 0 ? line.left(colon) : line).trimmed();
        auto prefixed = [&](const QStringList &reasons) {
            for (const QString &r : reasons) {
                entry.reasons.append(
                    r.startsWith(QLatin1String("keyword:")) ? r : QStringLiteral("keyword:%1.%2").arg(entry.family, r));
            }
        };
        AttachSpec::Enchant enchant;
        AttachSpec::Equip equip;
        QString reason; // a shape the line's own family parser could not read
        const AltCastSpec alt = AltCastSpec::parse(line);
        const EtbCounter etb = EtbCounter::parse(line, face.svars);
        if (AttachSpec::parseEnchant(line, enchant)) {
            entry.recognised = true;
            if (!enchant.isSupported()) {
                entry.reasons.append(QStringLiteral("keyword:Enchant.selector"));
            }
        } else if (AttachSpec::parseEquip(line, equip)) {
            entry.recognised = true;
            // KW-COST-FORMS: any cost the cost reader knows (mana, PayLife, Sac, Discard, ...) is a shape; the
            // equip itself is paid by hand for the non-mana parts. `X` is read when the line says what it is.
            const bool xAlternative = equip.extras.contains(QLatin1String("XAlternative$")) &&
                                      equip.extras.contains(QLatin1String("Number$ConvertedManaCost"));
            if (!keywordCostReadable(equip.cost, face.svars, xAlternative)) {
                entry.reasons.append(QStringLiteral("keyword:Equip.cost"));
            }
            if (!equip.selector.isSupported()) {
                entry.reasons.append(QStringLiteral("keyword:Equip.selector"));
            }
            if (equip.hasReduceCost &&
                (!keywordExtraAmountReadable(equip.extras, QStringLiteral("ReduceCost"), face.svars) ||
                 !keywordExtraAmountReadable(equip.extras, QStringLiteral("RaiseCost"), face.svars))) {
                entry.reasons.append(QStringLiteral("keyword:Equip.reducecost"));
            }
        } else if (entry.family == QLatin1String("Equip")) {
            entry.recognised = true;
            entry.reasons.append(QStringLiteral("keyword:Equip.shape"));
        } else if (entry.family == QLatin1String("Morph") || entry.family == QLatin1String("Megamorph") ||
                   entry.family == QLatin1String("Disguise")) {
            // KW-MORPH: the turn-face-up cost. A non-mana cost (Reveal, Discard, Sac, ...) is paid by hand; only its
            // shape is read here. `CardManaCost` is the card's own mana cost, which the face knows.
            entry.recognised = true;
            QString costText = line.section(QLatin1Char(':'), 1, 1).trimmed();
            costText.replace(QLatin1String("CardManaCost"),
                             face.manaCost.trimmed().isEmpty() ? QStringLiteral("0") : face.manaCost.trimmed());
            if (!keywordCostReadable(Cost::parse(costText), face.svars)) {
                entry.reasons.append(QStringLiteral("keyword:%1.cost").arg(entry.family));
            }
        } else if (alt.kind != AltCastSpec::None) {
            entry.recognised = true;
            prefixed(alt.reasons);
        } else if (line.startsWith(QLatin1String("ETBReplacement:Copy:")) &&
                   !EtbChooseSpec::parseLine(line, face).exileChoice) {
            // "Enters as a copy": judged by the same whole-face parse the server runs (server_enter_copy.cpp), so a
            // face with two copy lines reports etbcopy:several on each, as the server would refuse it.
            entry.recognised = true;
            prefixed(EtbCopySpec::parse(face).unsupported);
        } else if (const EtbOtherCounter other = EtbOtherCounter::parse(line, face.svars); other.present) {
            entry.recognised = true; // applied by server_etb_counters.cpp as another creature enters
            prefixed(other.unsupported);
        } else if (const EtbPrepared prepared = EtbPrepared::parse(line, face.svars); prepared.present) {
            entry.recognised = true; // PREPARED-2: applied by server_etb_counters.cpp as the permanent enters
            prefixed(prepared.unsupported);
        } else if (const EtbChooseSpec choose = EtbChooseSpec::parseLine(line, face); choose.present) {
            entry.recognised = true;
            prefixed(choose.unsupported);
        } else if (entry.family == QLatin1String("Evoke")) {
            // KW-EVOKE: CardScript::parse expands the keyword into an AlternativeCost static and a sacrifice trigger,
            // which the `S:` and `T:` checks judge; a cost the static can't read is reported there.
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Overload")) {
            // KW-OVERLOAD: CardScript::parse expands the keyword into an AlternativeCost static (judged by the `S:`
            // checks) and stores the "each" form of the spell, judged here like any chain. No stored form: the spell
            // line has no "each" version the server knows, so overloading stays manual.
            entry.recognised = true;
            if (!face.svars.contains(kOverloadSpellSVar)) {
                QString reason;
                for (const ScriptAbility &a : face.abilities) {
                    if (a.kind == QLatin1String("SP")) {
                        overloadedSpell(a, face.svars, reason);
                        break;
                    }
                }
                entry.reasons.append(QStringLiteral("keyword:Overload.") +
                                     (reason.isEmpty() ? QStringLiteral("spell") : reason));
            } else {
                prefixed(checkAbilityChain(face, ScriptAbility::parse(face.svars.value(kOverloadSpellSVar))));
            }
        } else if (entry.family == QLatin1String("Awaken")) {
            // KW-AWAKEN: CardScript::parse expands `Awaken:<N>:<cost>` into an AlternativeCost static and two
            // `Condition$ Kicked` links (judged by the `S:` and `A:` checks); a line it could not expand has no such
            // links.
            entry.recognised = true;
            if (!face.svars.contains(QStringLiteral("AwakenCounters"))) {
                entry.reasons.append(QStringLiteral("keyword:Awaken.shape"));
            }
        } else if (entry.family == QLatin1String("Exploit")) {
            // KW-EXPLOIT: CardScript::parse expands the keyword into an enters trigger, judged by the `T:` checks.
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Fabricate")) {
            // KW-FABRICATE: CardScript::parse expands `Fabricate:<N>` (integer N >= 1) into an enters trigger with a
            // GenericChoice between N +1/+1 counters and N Servo tokens, judged by the `T:` checks. Another shape
            // (X, a missing amount) is not expanded and stays manual.
            entry.recognised = true;
            const QStringList parts = line.split(QLatin1Char(':'));
            bool isInt = false;
            const int amount = parts.size() == 2 ? parts[1].trimmed().toInt(&isInt) : 0;
            if (!isInt || amount < 1) {
                entry.reasons.append(QStringLiteral("keyword:Fabricate.shape"));
            }
        } else if (entry.family == QLatin1String("Champion")) {
            // KW-CHAMPION: CardScript::parse expands `Champion:<types>` into an enters trigger (exile another creature
            // of the type or sacrifice this) and a leaves trigger returning it, judged by the `T:` checks. A type that
            // is not a plain word is not expanded and stays manual.
            entry.recognised = true;
            if (!face.svars.contains(QStringLiteral("ChampionExile"))) {
                entry.reasons.append(QStringLiteral("keyword:Champion.shape"));
            }
        } else if (entry.family == QLatin1String("Cumulative upkeep")) {
            // KW-CUMULATIVE-UPKEEP: CardScript::parse expands the keyword into an Upkeep trigger, which the `T:` checks
            // judge like any other (a non-mana cost shows there as `unless:cost:<cost>`).
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Echo")) {
            // KW-ECHO: CardScript::parse expands `Echo:<cost>` into an upkeep trigger gated on
            // cameUnderControlSinceLastUpkeep, judged by the `T:` checks. A line it could not expand has no such
            // trigger, and a cost UnlessSpec can't read (Echo:X without a readable X) is not charged: both stay manual.
            entry.recognised = true;
            const ScriptAbility pay = ScriptAbility::parse(face.svars.value(QStringLiteral("EchoPay")));
            if (!pay.isValid() || !UnlessSpec::parse(pay, &face.svars).isSupported()) {
                entry.reasons.append(QStringLiteral("keyword:Echo.shape"));
            }
        } else if (entry.family == QLatin1String("Vanishing") || entry.family == QLatin1String("Fading")) {
            // KW-VANISHING / KW-FADING: CardScript::parse expands the keyword into an etbCounter (judged as its own
            // `K:` line), an Upkeep trigger and the sacrifice, which the `T:` checks judge. A line it could not expand
            // has no such trigger.
            entry.recognised = true;
            const bool expanded = entry.family == QLatin1String("Vanishing")
                                      ? face.svars.contains(QStringLiteral("VanishingRemove"))
                                      : face.svars.contains(QStringLiteral("FadingRemove"));
            if (!expanded) {
                entry.reasons.append(QStringLiteral("keyword:%1.shape").arg(entry.family));
            }
        } else if (entry.family == QLatin1String("Affinity")) {
            entry.recognised = true;
            prefixed(CostModifier::fromAffinityKeyword(line).reasons);
        } else if (entry.family == QLatin1String("Undaunted")) {
            // KW-UNDAUNTED: CostPayer reduces the spell's cost by {1} per opponent (CR 702.125); only the bare keyword.
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Undaunted")) {
                entry.reasons.append(QStringLiteral("keyword:Undaunted.shape"));
            }
        } else if (entry.family == QLatin1String("Convoke")) {
            // KW-CONVOKE: CostPayer lets the caster tap creatures to pay (CR 702.51); only the bare keyword is a shape.
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Convoke")) {
                entry.reasons.append(QStringLiteral("keyword:Convoke.shape"));
            }
        } else if (entry.family == QLatin1String("Suspend")) {
            // KW-SUSPEND: CardScript::parse expands `Suspend:<N>:<cost>` (integer N >= 1, plain cost) into a hand
            // ability, an upkeep trigger in exile and its SVars, judged by the `A:`/`T:` checks. `Suspend:X` needs
            // `SVar:X:Count$xPaid` and an X in the cost; odd costs stay manual.
            entry.recognised = true;
            const QStringList parts = line.split(QLatin1Char(':'));
            bool isInt = false;
            const int time = parts.size() == 3 ? parts[1].trimmed().toInt(&isInt) : 0;
            const QString cost = parts.size() == 3 ? parts[2].trimmed() : QString();
            // SUSPEND-X: `Suspend:X:<cost with X>` with `SVar:X:Count$xPaid` is expanded like the integer form.
            const bool xTime = parts.size() == 3 && parts[1].trimmed() == QLatin1String("X") &&
                               cost.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QLatin1String("X")) &&
                               face.svars.value(QStringLiteral("X")).trimmed() == QLatin1String("Count$xPaid");
            if (((!isInt || time < 1) && !xTime) || cost.isEmpty() || cost.contains(QLatin1Char('|')) ||
                cost.contains(QLatin1Char('$'))) {
                entry.reasons.append(QStringLiteral("keyword:Suspend.shape"));
            }
        } else if (entry.family == QLatin1String("Reconfigure")) {
            // KW-RECONFIGURE: AttachSpec::synthesizeReconfigure expands `Reconfigure:<cost>` into a gated Attach, a
            // gated Unattach and a "not a creature while attached" static, judged by the `A:`/`S:` checks. A cost
            // the expansion won't take (empty, `|`, `$`, more fields) or can't pay stays manual.
            entry.recognised = true;
            QString cost;
            if (!AttachSpec::parseReconfigure(line, cost) || !Cost::parse(cost).isSupported()) {
                entry.reasons.append(QStringLiteral("keyword:Reconfigure.cost"));
            }
        } else if (entry.family == QLatin1String("Ninjutsu")) {
            // KW-NINJUTSU: CardScript::parse expands `Ninjutsu:<cost>` into an activated ChangeZone from the hand,
            // which the `A:` checks judge; `Ninjutsu:<cost>:Commander` adds the same ability from the command zone.
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Replicate")) {
            // REPLICATE: CardScript::parse writes the copy trigger; the optional cost is paid with the cast
            // (CostPayer). A cost the payment can't plan (not a plain mana cost) stays manual.
            entry.recognised = true;
            const AltCastSpec replicate = AltCastSpec::parse(line.trimmed());
            if (!replicate.isSupported() || !replicate.cost.parts.isEmpty()) {
                entry.reasons.append(QStringLiteral("keyword:Replicate.cost"));
            }
        } else if (entry.family == QLatin1String("RepeatedCost")) {
            // PSEUDO-KICKER: written by CardScript::parse; the cost is paid with the cast (CostPayer).
            entry.recognised = true;
            if (!AltCastSpec::parse(line.trimmed()).isSupported()) {
                entry.reasons.append(QStringLiteral("keyword:RepeatedCost.cost"));
            }
        } else if (entry.family == QLatin1String("AnnouncedCost")) {
            // ANNOUNCED-COST: written by CardScript::parse; asked as the spell is cast and paid with it (CostPayer).
            entry.recognised = true;
            if (!AltCastSpec::parse(line.trimmed()).isSupported()) {
                entry.reasons.append(QStringLiteral("keyword:AnnouncedCost.cost"));
            }
        } else if (line.trimmed() == QLatin1String("Storm") || line.trimmed() == QLatin1String("Gravestorm")) {
            // KW-STORM / KW-GRAVESTORM: CardScript::parse writes it as a SpellCast self trigger that copies the spell;
            // the trigger and its SVars are checked as ordinary lines, so the keyword itself is recognised.
            entry.recognised = true;
        } else if (line.trimmed() == QLatin1String("Demonstrate")) {
            // KW-DEMONSTRATE (CR 702.144a): CardScript::parse writes it as a SpellCast self trigger whose chain makes
            // the optional copy and the chosen opponent's copy; the trigger and its SVars are checked as ordinary
            // lines.
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Devoid")) {
            entry.recognised = true; // KW-DEVOID: colourless in all zones, applied where colours are read (factsOf)
        } else if (entry.family == QLatin1String("Mobilize")) {
            // KW-MOBILIZE: CardScript::parse expands `Mobilize:<N>` into an Attacks trigger running `DB$ Token`, which
            // the `T:` and effect checks judge. `Mobilize:X` is read when the face defines X; the tokens are made by
            // hand (only a plain N is expanded).
            entry.recognised = true;
            const QStringList parts = line.trimmed().split(QLatin1Char(':'));
            bool ok = false;
            const int amount = parts.size() == 2 ? parts[1].trimmed().toInt(&ok) : 0;
            if ((!ok || amount < 1) && !keywordXAmountReadable(line, face.svars)) {
                entry.reasons.append(QStringLiteral("keyword:Mobilize.amount"));
            }
        } else if (entry.family == QLatin1String("StickerSheet")) {
            // STICKERSHEET: the sheet is read into stickers by parseStickerSheet; a sheet naming a sticker that is
            // missing or of an unknown kind stays manual. Putting a sticker on a permanent is the PutSticker API
            // (effects/put_sticker.cpp).
            entry.recognised = true;
            if (parseStickerSheet(line, face.svars).isEmpty()) {
                entry.reasons.append(QStringLiteral("keyword:StickerSheet.shape"));
            }
        } else if (isRollAdjustKeyword(line)) {
            // ROLL-ADJUST: CardScript::parse expands the keyword into a `Mode$ RollDiceIncrement` static, which the
            // `S:` check judges (a missing or malformed SVar shows up there).
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Firebending")) {
            // KW-FIREBENDING: CardScript::parse expands `Firebending:<N>` into an Attacks trigger running
            // `DB$ Mana` with `CombatMana$ True`, which the `T:` and effect checks judge. An amount the expansion can't
            // read stays manual by name, here and on that trigger.
            entry.recognised = true;
            if (firebendingAmount(line, face.svars).isEmpty()) {
                entry.reasons.append(QStringLiteral("keyword:Firebending.amount"));
            }
        } else if (line.trimmed().startsWith(QLatin1String("Partner with:"))) {
            // KW-PARTNER-WITH: CardScript::parse expands the keyword into an enters trigger running a targeted
            // `DB$ ChangeZone` library search, which the `T:` and effect checks judge. Commander pairing itself is
            // advisory (commander_pairing.cpp).
            // A name CardScript::parse skips (empty, or with `| $ + . \`) gets no trigger and stays manual.
            entry.recognised = true;
            const QString partnerName = line.trimmed().mid(13).split(QLatin1Char(':')).value(0).trimmed();
            if (partnerName.isEmpty() || partnerName.contains(QLatin1Char('|')) ||
                partnerName.contains(QLatin1Char('$')) || partnerName.contains(QLatin1Char('+')) ||
                partnerName.contains(QLatin1Char('.')) || partnerName.contains(QLatin1Char('\\'))) {
                entry.reasons.append(QStringLiteral("keyword:Partner with.name"));
            }
        } else if (line.trimmed() == QLatin1String("Decayed") ||
                   line.trimmed() == QLatin1String("CARDNAME can't attack or block.") ||
                   line.trimmed() == QLatin1String("CARDNAME must be blocked if able.") ||
                   line.trimmed() == QLatin1String("All creatures able to block CARDNAME do so.") ||
                   line.trimmed() == QLatin1String("CARDNAME must be blocked by two or more creatures if able.") ||
                   line.trimmed() == QLatin1String("CARDNAME must be blocked by exactly one creature if able.") ||
                   line.trimmed() == QLatin1String("CARDNAME can only attack alone.") ||
                   CombatRestriction::isCompanionOrFilteredKeyword(line)) {
            // KW-COMBAT-SENTENCE / KW-DECAYED: CardScript::parse expands the line into a `Mode$ Continuous |
            // AddHiddenKeyword$` static (and, for Decayed, an Attacks trigger with a delayed sacrifice), which the
            // `S:` and `T:` checks judge.
            entry.recognised = true;
        } else if (line.trimmed() ==
                       QLatin1String("You may assign CARDNAME's combat damage divided as you choose among defending "
                                     "player and/or any number of creatures they control.") ||
                   line.trimmed() == QLatin1String("If CARDNAME is unblocked, you may have it assign its combat damage "
                                                   "to a creature defending player controls.")) {
            // KW-COMBAT-DIVISION: the combat damage step asks the attacker's controller how it divides (the keyword
            // text is read from the card's keywords there).
            entry.recognised = true;
        } else if (line.trimmed() == QLatin1String("Prowess")) {
            // KW-PROWESS: CardScript::parse expands the keyword into a synthetic SpellCast trigger, which the
            // `T:` checks judge like any other trigger.
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Exalted")) {
            // KW-EXALTED: CardScript::parse expands the plain keyword into an Attacks trigger (Alone$ True) running
            // a Pump, which the `T:` and effect checks judge. Any parameter is another shape.
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Exalted")) {
                entry.reasons.append(QStringLiteral("keyword:Exalted.shape"));
            }
        } else if (entry.family == QLatin1String("Enlist")) {
            // KW-ENLIST: CardScript::parse expands the plain keyword into an `OptionalAttackCost | Cost$ Enlist`
            // static, which the `S:` check judges; the server's offer resolves it as `DB$ AttackEnlist`. A parameter is
            // another shape and stays manual.
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Enlist")) {
                entry.reasons.append(QStringLiteral("keyword:Enlist.shape"));
            }
        } else if (entry.family == QLatin1String("Bushido")) {
            // KW-BUSHIDO: CardScript::parse expands Bushido:<N> (a plain positive integer) into Blocks and
            // AttackerBlocked triggers sharing one Pump SVar, which the `T:` and effect checks judge. X or any
            // other shape is not expanded and stays manual by name.
            entry.recognised = true;
            const QStringList parts = line.trimmed().split(QLatin1Char(':'));
            bool ok = false;
            const int amount = parts.size() == 2 ? parts[1].trimmed().toInt(&ok) : 0;
            if (!ok || amount < 1) {
                entry.reasons.append(QStringLiteral("keyword:Bushido.amount"));
            }
        } else if (entry.family == QLatin1String("Rampage")) {
            // KW-RAMPAGE: CardScript::parse expands Rampage:<N> (a plain positive integer) into an AttackerBlocked
            // trigger whose Pump counts the blockers beyond the first. X or another shape stays manual by name.
            entry.recognised = true;
            const QStringList parts = line.trimmed().split(QLatin1Char(':'));
            bool ok = false;
            const int amount = parts.size() == 2 ? parts[1].trimmed().toInt(&ok) : 0;
            if (!ok || amount < 1) {
                entry.reasons.append(QStringLiteral("keyword:Rampage.amount"));
            }
        } else if (entry.family == QLatin1String("Flanking")) {
            // KW-FLANKING: CardScript::parse expands the plain keyword into an AttackerBlockedByCreature trigger
            // running a Pump on the blocker, which the `T:` and effect checks judge. Any parameter is another shape.
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Flanking")) {
                entry.reasons.append(QStringLiteral("keyword:Flanking.shape"));
            }
        } else if (entry.family == QLatin1String("Provoke")) {
            // KW-PROVOKE: CardScript::parse expands the plain keyword into an Attacks trigger (OptionalDecider$) whose
            // chain untaps the defender's creature and marks it must-block, which the `T:` and effect checks judge.
            // Any parameter is another shape and stays manual.
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Provoke")) {
                entry.reasons.append(QStringLiteral("keyword:Provoke.shape"));
            }
        } else if (line.trimmed() == QLatin1String("Start your engines")) {
            // SPEED: the server gives the controller speed 1 when the permanent enters and they have none
            // (Server_AbstractPlayer::moveCard); the speed rises in Server_Player::noteLifeLost.
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Crew")) {
            // KW-CREW: `K:Crew:N` is the activated ability `AB$ Crew`. `Crew:X` is read when the face defines X;
            // crewing for a variable power stays manual (the server needs an integer at activation).
            entry.recognised = true;
            int crewPower = 0;
            int crewLimit = 0;
            if (!AttachSpec::parseCrew(line, crewPower, crewLimit) && !keywordXAmountReadable(line, face.svars)) {
                entry.reasons.append(QStringLiteral("keyword:Crew.power"));
            }
        } else if (entry.family == QLatin1String("Saddle")) {
            // KW-SADDLE: `K:Saddle:N` is the activated ability `AB$ Saddle`. `Saddle:X` is read when the face
            // defines X; saddling for a variable power stays manual.
            entry.recognised = true;
            int saddlePower = 0;
            if (!AttachSpec::parseSaddle(line, saddlePower) && !keywordXAmountReadable(line, face.svars)) {
                entry.reasons.append(QStringLiteral("keyword:Saddle.power"));
            }
        } else if (entry.family == QLatin1String("Outlast")) {
            // KW-OUTLAST: `Outlast:<cost>` is the sorcery-speed activated ability; the cost shape is read here, the
            // activation itself is the printed ability's own.
            entry.recognised = true;
            const QString costText = line.section(QLatin1Char(':'), 1, 1).trimmed();
            if (!keywordCostReadable(Cost::parse(costText), face.svars)) {
                entry.reasons.append(QStringLiteral("keyword:Outlast.cost"));
            }
        } else if (entry.family == QLatin1String("Ward")) {
            // KW-WARD: `Ward:<cost>`. A non-mana cost (PayLife, Discard, Sac, Waterbend, ...) is paid by hand; only its
            // shape is read. `Ward:<SVar>` is the variable amount the face defines.
            entry.recognised = true;
            const QString costText = line.section(QLatin1Char(':'), 1, 1).trimmed();
            if (!isVariableWard(line, face.svars, nullptr) && !keywordCostReadable(Cost::parse(costText), face.svars)) {
                entry.reasons.append(QStringLiteral("keyword:Ward.cost"));
            }
        } else if (entry.family == QLatin1String("Station")) {
            // KW-STATION: the activated ability `AB$ Station`. Its `Station$ N` statics are judged as `S:` lines.
            entry.recognised = true;
            if (!AttachSpec::isStation(line)) {
                entry.reasons.append(QStringLiteral("keyword:Station.shape"));
            }
        } else if (entry.family == QLatin1String("Craft")) {
            // KW-CRAFT: `K:Craft` is the activated ability `AB$ Craft`; CraftSpec reads its cost and materials.
            entry.recognised = true;
            const CraftSpec craft = CraftSpec::parse(line);
            prefixed(craft.reasons);
            if (!craft.present) {
                entry.reasons.append(QStringLiteral("keyword:Craft.shape"));
            }
        } else if (line.trimmed() == QLatin1String("Soulbond")) {
            // E5 KW-SOULBOND: CardScript::parse expands the bare keyword into its two pairing triggers
            // (`DB$ Soulbond`), which the `T:` and effect checks judge. Any parameter is another shape.
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Ripple")) {
            // KW-RIPPLE: CardScript::parse expands `Ripple:<N>` (integer N >= 1) into a SpellCast trigger on the spell
            // itself running `DB$ Ripple`, which the `T:` and effect checks judge. Any other shape stays manual.
            entry.recognised = true;
            bool ok = false;
            const int amount = line.trimmed().mid(7).trimmed().toInt(&ok);
            if (!line.trimmed().startsWith(QLatin1String("Ripple:")) || !ok || amount < 1) {
                entry.reasons.append(QStringLiteral("keyword:Ripple.shape"));
            }
        } else if (line.trimmed() == QLatin1String("Cascade")) {
            // KW-CASCADE: CardScript::parse expands the keyword into a synthetic SpellCast trigger (Card.Self) running
            // `DB$ Cascade`, which the `T:` and effect checks judge like any other trigger.
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Rebound")) {
            // KW-REBOUND: CardScript::parse expands the bare keyword into an exile upkeep trigger; the server exiles
            // the resolving spell with a REBOUND counter. Any parameter is another shape and stays manual.
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Rebound")) {
                entry.reasons.append(QStringLiteral("keyword:Rebound.shape"));
            }
        } else if (entry.family == QLatin1String("Paradigm")) {
            // KW-PARADIGM: CardScript::parse expands the bare keyword into the ParadigmTrigger / ParadigmCast SVars;
            // the server exiles the resolving spell and arms a per-player, per-name effect that runs them each first
            // main phase. Any parameter is another shape.
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Paradigm")) {
                entry.reasons.append(QStringLiteral("keyword:Paradigm.shape"));
            }
        } else if (entry.family == QLatin1String("Epic")) {
            // KW-EPIC: CardScript::parse expands the bare keyword on an instant or sorcery with one spell line into the
            // permanent cast lock and the upkeep copy. Any other shape stays manual.
            entry.recognised = true;
            const bool spell =
                face.types.contains(QLatin1String("Instant")) || face.types.contains(QLatin1String("Sorcery"));
            if (line.trimmed() != QLatin1String("Epic") || !spell ||
                !face.svars.contains(QStringLiteral("EpicEffect"))) {
                entry.reasons.append(QStringLiteral("keyword:Epic.shape"));
            }
        } else if (entry.family == QLatin1String("Cipher")) {
            // KW-CIPHER: CardScript::parse expands the bare keyword on an instant or sorcery into the post-resolution
            // encode trigger and the combat-damage trigger the exiled card runs. Any other shape stays manual.
            entry.recognised = true;
            const bool spell =
                face.types.contains(QLatin1String("Instant")) || face.types.contains(QLatin1String("Sorcery"));
            if (line.trimmed() != QLatin1String("Cipher") || !spell) {
                entry.reasons.append(QStringLiteral("keyword:Cipher.shape"));
            }
        } else if (entry.family == QLatin1String("Devour")) {
            entry.recognised = true;
            const EtbDevour devour = EtbDevour::parse(line);
            prefixed(devour.unsupported);
        } else if (entry.family == QLatin1String("Amplify")) {
            // KW-AMPLIFY: CardScript::parse expands `Amplify:N` into the Reveal enter prompt line; a second Amplify or
            // a count it can't read is not expanded and stays manual.
            entry.recognised = true;
            bool countOk = false;
            const int n = line.section(QLatin1Char(':'), 1).trimmed().toInt(&countOk);
            if (!countOk || n <= 0 || n > 99) {
                entry.reasons.append(QStringLiteral("keyword:Amplify.count"));
            } else if (!face.svars.contains(QStringLiteral("AmplifyReveal"))) {
                entry.reasons.append(QStringLiteral("keyword:Amplify.several"));
            }
        } else if (entry.family == QLatin1String("Backup")) {
            // BACKUP: applied as the creature enters (server_enter_copy.cpp asks for the target,
            // server_etb_counters.cpp puts the counters, the Animate handler grants the SVar's abilities). The keyword
            // line has no target of its own: the SVar must be an Animate the server runs on the chosen creature.
            entry.recognised = true;
            const EtbBackup backup = EtbBackup::parse(line);
            prefixed(backup.unsupported);
            if (backup.unsupported.isEmpty() && !backup.isValid()) {
                entry.reasons.append(QStringLiteral("keyword:Backup.shape"));
            } else if (backup.isValid()) {
                prefixed(backupGrantProblems(backup.svar, face.svars));
            }
        } else if (const ProtectionSpec protection = ProtectionSpec::parse(line); protection.present) {
            // KW-PROTECTION: `Protection from <colour|everything|each color>` and `Protection:<ValidCard>[:<text>]`.
            entry.family = QStringLiteral("Protection");
            entry.recognised = true;
            if (!protection.everything && !protection.eachColor && !protection.selector.isSupported()) {
                entry.reasons.append(QStringLiteral("keyword:Protection.selector"));
            }
        } else if (entry.family == QLatin1String("etbCounter")) {
            entry.recognised = true;
            prefixed(etb.unsupported);
            if (etb.unsupported.isEmpty() && !etb.isValid()) {
                entry.reasons.append(QStringLiteral("keyword:etbCounter.shape"));
            }
        } else if (entry.family == QLatin1String("Level up") || entry.family == QLatin1String("Transmute") ||
                   entry.family == QLatin1String("Transfigure") || entry.family == QLatin1String("Reinforce")) {
            // KW-HAND-SELF-COST: CardScript::parse expands the keyword into an activated ability (judged by the `A:`
            // checks) whose cost discards or sacrifices this card. A line it could not expand (a cost with a
            // parameter, a bad amount, a second Transmute reading the first one's SVar) stays manual.
            entry.recognised = true;
            const QStringList parts = line.split(QLatin1Char(':'));
            const bool reinforce = entry.family == QLatin1String("Reinforce");
            bool shape = parts.size() == (reinforce ? 3 : 2) && !parts.last().trimmed().isEmpty() &&
                         !parts.last().contains(QLatin1Char('$')) && !parts.last().contains(QLatin1Char('|'));
            if (shape && reinforce) {
                bool isInt = false;
                const int number = parts[1].trimmed().toInt(&isInt);
                shape = parts[1].trimmed() == QLatin1String("X")
                            ? !face.svars.value(QStringLiteral("ReinforceX")).isEmpty()
                            : (isInt && number >= 1);
            }
            if (shape && (entry.family == QLatin1String("Transmute") || entry.family == QLatin1String("Transfigure") ||
                          (reinforce && parts[1].trimmed() == QLatin1String("X")))) {
                // CardScript::parse expands only the first such line (the others would read its SVar), so a second
                // line of the family has no ability of its own.
                int sameKind = 0;
                for (const QString &other : face.keywords) {
                    const QStringList otherParts = other.split(QLatin1Char(':'));
                    if (otherParts[0].trimmed() == entry.family &&
                        (!reinforce || (otherParts.size() > 1 && otherParts[1].trimmed() == QLatin1String("X")))) {
                        ++sameKind;
                    }
                }
                shape = sameKind == 1;
            }
            if (shape && entry.family == QLatin1String("Transmute")) {
                shape = face.svars.value(QStringLiteral("TransmuteX")) == QLatin1String("Discarded$CardManaCost");
            }
            if (shape && entry.family == QLatin1String("Transfigure")) {
                shape = face.svars.value(QStringLiteral("TransfigureX")) == QLatin1String("Sacrificed$CardManaCost");
            }
            if (!shape) {
                entry.reasons.append(QStringLiteral("keyword:%1.shape").arg(entry.family));
            }
        } else if (entry.family == QLatin1String("Scavenge")) {
            // KW-GRAVE-SELF-EXILE: CardScript::parse expands Scavenge into an activated ability (judged by the `A:`
            // checks) whose cost exiles this card from the graveyard. A second Scavenge line stays manual. Embalm and
            // Eternalize (CR 702.128a, 702.129a) are expanded by graveyardTokenCopyAbility.
            entry.recognised = true;
            const QStringList parts = line.split(QLatin1Char(':'));
            bool shape = parts.size() == 2 && !parts.last().trimmed().isEmpty() &&
                         !parts.last().contains(QLatin1Char('$')) && !parts.last().contains(QLatin1Char('|')) &&
                         !parts.last().contains(QLatin1Char('<'));
            if (shape && entry.family == QLatin1String("Scavenge")) {
                int sameKind = 0;
                for (const QString &other : face.keywords) {
                    sameKind += other.split(QLatin1Char(':'))[0].trimmed() == entry.family ? 1 : 0;
                }
                shape =
                    sameKind == 1 && face.svars.value(QStringLiteral("ScavengeX")) == QLatin1String("Exiled$CardPower");
            }
            if (!shape) {
                entry.reasons.append(QStringLiteral("keyword:%1.shape").arg(entry.family));
            }
        } else if (entry.family == QLatin1String("Embalm") || entry.family == QLatin1String("Eternalize")) {
            // CardScript::parse writes the first Embalm line as an activated ability (judged by the `A:` checks). A
            // cost it can't write, or a second line, stays manual.
            entry.recognised = true;
            int sameKind = 0;
            for (const QString &other : face.keywords) {
                sameKind += other.section(QLatin1Char(':'), 0, 0).trimmed() == entry.family ? 1 : 0;
            }
            if (sameKind != 1 ||
                graveyardTokenCopyAbility(entry.family, line.section(QLatin1Char(':'), 1).trimmed()).isEmpty()) {
                entry.reasons.append(QStringLiteral("keyword:%1.shape").arg(entry.family));
            }
        } else if (entry.family == QLatin1String("Specialize")) {
            // KW-SPECIALIZE: CardScript::parse writes `Specialize:<cost>` as a SetState ability (judged by the `A:`
            // checks) when the card has a specialized face for each colour. Anything else stays manual.
            entry.recognised = true;
            bool expanded = false;
            for (const ScriptAbility &ability : face.abilities) {
                expanded = expanded || (ability.api == QLatin1String("SetState") &&
                                        ability.param(QStringLiteral("Mode")) == QLatin1String("Specialize"));
            }
            if (!expanded) {
                entry.reasons.append(QStringLiteral("keyword:Specialize.shape"));
            }
        } else if (entry.family == QLatin1String("Class")) {
            // KW-CLASS: class_spec.h writes the levels as a gated level-up ability, triggers and statics.
            entry.recognised = true;
            prefixed(ClassSpec::problems(face));
        } else if (entry.family == QLatin1String("Landwalk") || !landwalkSelectorText(line).isEmpty()) {
            // LANDWALK-FORMS: `Landwalk:<ValidLand>` is judged against the defender's lands where blocks are declared
            // (server_combat_restrictions.cpp); a selector the matcher can't read stays manual.
            entry.recognised = true;
            const QString selector = landwalkSelectorText(line);
            if (selector.isEmpty() || !ValidSelector::parse(selector).isSupported()) {
                entry.reasons.append(QStringLiteral("keyword:Landwalk.selector"));
            }
        } else if (entry.family == QLatin1String("Annihilator") || entry.family == QLatin1String("Afflict") ||
                   entry.family == QLatin1String("Battle cry") || entry.family == QLatin1String("Dethrone") ||
                   entry.family == QLatin1String("Melee") || entry.family == QLatin1String("Mentor") ||
                   entry.family == QLatin1String("Training")) {
            // KW-ATTACK-TRIGGERS: CardScript::parse expands the keyword into an Attacks / AttackerBlocked trigger and
            // its SVars, judged by the `T:` and effect checks. Only the exact keyword or a plain positive integer
            // amount is expanded; anything else stays a bare keyword (manual).
            entry.recognised = true;
            const QStringList parts = line.split(QLatin1Char(':'));
            bool isInt = false;
            const int amount = parts.size() == 2 ? parts[1].trimmed().toInt(&isInt) : 0;
            const bool numbered =
                entry.family == QLatin1String("Annihilator") || entry.family == QLatin1String("Afflict");
            if (numbered ? (!isInt || amount < 1) : line.trimmed() != entry.family) {
                entry.reasons.append(
                    QStringLiteral("keyword:%1.%2")
                        .arg(entry.family, numbered ? QStringLiteral("amount") : QStringLiteral("shape")));
            }
        } else if (entry.family == QLatin1String("Double team")) {
            // KW-DOUBLE-TEAM: CardScript::parse expands the plain keyword into an Attacks trigger conjuring a
            // duplicate, which the `T:` and effect checks judge. Any parameter is another shape (manual).
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Double team")) {
                entry.reasons.append(QStringLiteral("keyword:Double team.shape"));
            }
        } else if (entry.family == QLatin1String("Myriad")) {
            // KW-MYRIAD: CardScript::parse expands the plain keyword into an Attacks trigger running RepeatEach
            // over the opponents other than the defending player and a CopyPermanent, which the `T:` and effect
            // checks judge. Any parameter is another shape and stays a bare keyword.
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Myriad")) {
                entry.reasons.append(QStringLiteral("keyword:Myriad.shape"));
            }
        } else if (entry.family == QLatin1String("Persist") || entry.family == QLatin1String("Undying")) {
            // KW-PERSIST / KW-UNDYING: CardScript::parse expands the plain keyword into a dies trigger returning the
            // card with the opposite counter, which the `T:` and effect checks judge. A parameter is another shape.
            entry.recognised = true;
            if (line.trimmed() != entry.family) {
                entry.reasons.append(QStringLiteral("keyword:%1.shape").arg(entry.family));
            }
        } else if (entry.family == QLatin1String("Afterlife") || entry.family == QLatin1String("Soulshift")) {
            // KW-AFTERLIFE / KW-SOULSHIFT: CardScript::parse expands `K:<family>:<N>` (a plain positive integer) into
            // a dies trigger that makes N Spirit tokens / returns a Spirit card, which the `T:` and effect checks
            // judge. X or any other shape is not expanded and stays manual by name.
            entry.recognised = true;
            const QStringList parts = line.trimmed().split(QLatin1Char(':'));
            bool ok = false;
            const int amount = parts.size() == 2 ? parts[1].trimmed().toInt(&ok) : 0;
            if (!ok || amount < 1) {
                entry.reasons.append(QStringLiteral("keyword:%1.amount").arg(entry.family));
            }
        } else if (entry.family == QLatin1String("Recover")) {
            // KW-RECOVER: CardScript::parse expands `K:Recover:<cost>` into a graveyard dies trigger whose unless
            // link returns the card or (WhenNotPaid) exiles it, only when UnlessSpec reads the cost. Any other cost
            // (Garza's Assassin: half your life) stays manual by name.
            entry.recognised = true;
            QString cost = line.trimmed().mid(8); // "Recover:"
            if (const int colon = cost.indexOf(QLatin1Char(':')); colon >= 0) {
                cost = cost.left(colon); // the trailing text is Forge's description
            }
            cost = cost.trimmed();
            const ScriptAbility link = ScriptAbility::parse(
                QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Hand | "
                               "UnlessCost$ %1 | UnlessPayer$ You | UnlessSwitched$ True | UnlessResolveSubs$ "
                               "WhenNotPaid")
                    .arg(cost));
            if (cost.isEmpty() || !UnlessSpec::parse(link, &face.svars).isSupported()) {
                entry.reasons.append(QStringLiteral("keyword:Recover.cost"));
            }
        } else if (line.trimmed() == QLatin1String("Umbra armor")) {
            // KW-UMBRA (CR 702.88a): the server replaces the destruction of the enchanted permanent by destroying
            // the Aura (server_card_effects.cpp), so the line is understood and runs. Any other shape is manual.
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Riot")) {
            // KW-RIOT: CardScript::parse expands a plain `Riot` into an enters replacement asking a counter-or-haste
            // choice, judged here as the face's enter prompt. A shape it did not expand has no such SVar and stays
            // manual.
            entry.recognised = true;
            bool expanded = false;
            for (const ScriptAbility &r : face.replacements) {
                const ReplacementSpec spec = ReplacementSpec::parse(face, r);
                expanded = expanded ||
                           (spec.enterPrompt.kind == ReplacementSpec::EnterPrompt::Kind::Choice &&
                            spec.enterPrompt.svar == QLatin1String("RiotChoice") && spec.enterPrompt.reasons.isEmpty());
            }
            int riotLines = 0;
            for (const QString &k : face.keywords) {
                riotLines += k.trimmed() == QLatin1String("Riot") ? 1 : 0;
            }
            if (line.trimmed() != QLatin1String("Riot") || riotLines != 1 || !expanded) {
                entry.reasons.append(QStringLiteral("keyword:Riot.shape"));
            }
        } else if (entry.family == QLatin1String("Tribute")) {
            // KW-TRIBUTE: CardScript::parse expands a single `Tribute:N` (with a TrigNotTribute SVar) into an enters
            // replacement asking an opponent a counters-or-nothing choice and the "tribute wasn't paid" enters
            // trigger. A shape it did not expand has no such SVar and stays manual.
            entry.recognised = true;
            bool expanded = false;
            for (const ScriptAbility &r : face.replacements) {
                const ReplacementSpec spec = ReplacementSpec::parse(face, r);
                expanded = expanded || (spec.enterPrompt.kind == ReplacementSpec::EnterPrompt::Kind::Choice &&
                                        spec.enterPrompt.svar == QLatin1String("TributeChoice") &&
                                        spec.enterPrompt.opponentChooses && spec.enterPrompt.reasons.isEmpty());
            }
            int tributeLines = 0;
            for (const QString &k : face.keywords) {
                tributeLines += k.trimmed().startsWith(QLatin1String("Tribute:")) ? 1 : 0;
            }
            if (tributeLines != 1 || !expanded) {
                entry.reasons.append(QStringLiteral("keyword:Tribute.shape"));
            }
        } else if (entry.family == QLatin1String("Unleash")) {
            // KW-UNLEASH: CardScript::parse expands a plain `Unleash` into an enters replacement asking a
            // counter-or-nothing choice and a CantBlock static gated on the +1/+1 counter. A shape it did not expand
            // has no such SVar and stays manual.
            entry.recognised = true;
            bool expanded = false;
            for (const ScriptAbility &r : face.replacements) {
                const ReplacementSpec spec = ReplacementSpec::parse(face, r);
                expanded = expanded || (spec.enterPrompt.kind == ReplacementSpec::EnterPrompt::Kind::Choice &&
                                        spec.enterPrompt.svar == QLatin1String("UnleashChoice") &&
                                        spec.enterPrompt.reasons.isEmpty());
            }
            int unleashLines = 0;
            for (const QString &k : face.keywords) {
                unleashLines += k.trimmed() == QLatin1String("Unleash") ? 1 : 0;
            }
            if (line.trimmed() != QLatin1String("Unleash") || unleashLines != 1 || !expanded) {
                entry.reasons.append(QStringLiteral("keyword:Unleash.shape"));
            }
        } else if (entry.family == QLatin1String("Hideaway")) {
            // KW-HIDEAWAY: CardScript::parse expands Hideaway:<N> (a plain positive integer) into a ChangesZone
            // trigger running a Dig, which the `T:` and effect checks judge. X or another shape is not expanded and
            // stays manual by name.
            entry.recognised = true;
            const QStringList parts = line.trimmed().split(QLatin1Char(':'));
            bool ok = false;
            const int amount = parts.size() == 2 ? parts[1].trimmed().toInt(&ok) : 0;
            if (!ok || amount < 1) {
                entry.reasons.append(QStringLiteral("keyword:Hideaway.amount"));
            }
        } else if (entry.family == QLatin1String("Haunt")) {
            // KW-HAUNT: CardScript::parse expands `K:Haunt:<SVar>` on a creature into the entry / haunt-host
            // triggers running <SVar> and the exile link, judged by the `T:` and effect checks. A spell's Haunt stays
            // manual (it needs a "put into a graveyard after resolving" trigger), and a missing SVar is not expanded.
            entry.recognised = true;
            const QString svar = line.trimmed().section(QLatin1Char(':'), 1, 1).trimmed();
            const bool creature =
                face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QLatin1String("Creature"));
            if (face.types.contains(QLatin1String("Instant")) || face.types.contains(QLatin1String("Sorcery"))) {
                entry.reasons.append(QStringLiteral("keyword:Haunt.spell"));
            } else if (!creature) {
                entry.reasons.append(QStringLiteral("keyword:Haunt.shape"));
            } else if (svar.isEmpty() || !face.svars.contains(svar)) {
                entry.reasons.append(QStringLiteral("keyword:Haunt.svar"));
            }
        } else if (entry.family == QLatin1String("Ingest") || entry.family == QLatin1String("Increment") ||
                   entry.family == QLatin1String("Extort")) {
            // KW-INGEST / KW-INCREMENT / KW-EXTORT: CardScript::parse expands Ingest and Increment into their
            // triggers and SVars, judged by the `T:` and effect checks. Extort is expanded the same way (its gain
            // reads AFLifeLost, which the LoseLife link records).
            entry.recognised = true;
            if (line.trimmed() != entry.family) {
                entry.reasons.append(QStringLiteral("keyword:%1.shape").arg(entry.family));
            }
        } else if (entry.family == QLatin1String("Evolve") || entry.family == QLatin1String("Job select") ||
                   entry.family == QLatin1String("For Mirrodin")) {
            // KW-EVOLVE / KW-JOB-SELECT / KW-FOR-MIRRODIN: CardScript::parse expands the keyword into its enters
            // trigger and SVars, which the `T:` and effect checks judge (Evolve's gate is `Condition$ Evolve`).
            // Only the bare keyword is a shape.
            entry.recognised = true;
            if (line.trimmed() != entry.family) {
                entry.reasons.append(QStringLiteral("keyword:%1.shape").arg(entry.family));
            }
        } else if (entry.family == QLatin1String("Bloodthirst") || entry.family == QLatin1String("Sunburst") ||
                   entry.family == QLatin1String("Ravenous")) {
            // KW-BLOODTHIRST / KW-SUNBURST / KW-RAVENOUS: CardScript::parse expands the keyword into an `etbCounter`
            // line (and for Ravenous a draw trigger) with its own SVar, judged by the checks of those lines. A shape it
            // did not expand has no such SVar and stays manual.
            entry.recognised = true;
            const char *marker = entry.family == QLatin1String("Bloodthirst") ? "BloodthirstDmg"
                                 : entry.family == QLatin1String("Sunburst")  ? "SunburstCount"
                                                                              : "RavenousDraw";
            // Expanded only when parse wrote the marker SVar itself (not a clashing one of the face's own), the
            // `etbCounter` line naming it is there, and this line is the first of its family with a valid shape (a
            // second line of the keyword is not expanded).
            const QString expectedSvar = entry.family == QLatin1String("Bloodthirst")
                                             ? QStringLiteral("PlayerCountPropertyYou$DamageToOppsThisTurn")
                                         : entry.family == QLatin1String("Sunburst")
                                             ? QStringLiteral("Count$Converge")
                                             : QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 1");
            const QString etbPrefix = QStringLiteral("etbCounter:");
            const bool etbWritten = std::any_of(face.keywords.cbegin(), face.keywords.cend(), [&](const QString &k) {
                const QStringList f = k.split(QLatin1Char(':'));
                if (!k.startsWith(etbPrefix)) {
                    return false;
                }
                // Ravenous's counter count is the face's X, so its line is told by its description.
                return entry.family == QLatin1String("Ravenous") ? f.value(3).startsWith(QLatin1String("Ravenous"))
                                                                 : k.contains(QLatin1String(marker));
            });
            auto validShape = [&entry](const QString &k) {
                const QStringList parts = k.trimmed().split(QLatin1Char(':'));
                if (parts.value(0).trimmed() != entry.family) {
                    return false;
                }
                if (entry.family != QLatin1String("Bloodthirst")) {
                    return parts.size() == 1;
                }
                const QString amount = parts.value(1).trimmed();
                bool isInt = false;
                const int n = amount.toInt(&isInt);
                return parts.size() == 2 && (amount == QLatin1String("X") || (isInt && n >= 1));
            };
            bool firstValid = false;
            for (const QString &k : std::as_const(face.keywords)) {
                if (validShape(k)) {
                    firstValid = k == line;
                    break;
                }
            }
            if (face.svars.value(QLatin1String(marker)) != expectedSvar || !etbWritten || !validShape(line) ||
                !firstValid) {
                entry.reasons.append(QStringLiteral("keyword:%1.shape").arg(entry.family));
            }
        } else if (entry.family == QLatin1String("Modular") || entry.family == QLatin1String("Graft")) {
            // KW-MODULAR / KW-GRAFT: CardScript::parse expands the keyword into an `etbCounter` line, a trigger and
            // its SVars (judged by the `T:` and effect checks). A shape it did not expand has no marker SVar and
            // stays manual.
            entry.recognised = true;
            const bool modularFamily = entry.family == QLatin1String("Modular");
            const QString marker = modularFamily ? QStringLiteral("ModularPut") : QStringLiteral("GraftMove");
            const QStringList mine = line.trimmed().split(QLatin1Char(':'));
            const QString amount = mine.value(1).trimmed();
            bool isInt = false;
            const int n = amount.toInt(&isInt);
            const bool shape =
                mine.size() == 2 && ((isInt && n >= 1) || (modularFamily && amount == QLatin1String("Sunburst")));
            const QString etbPrefix = QStringLiteral("etbCounter:P1P1:");
            const bool etbWritten = std::any_of(face.keywords.cbegin(), face.keywords.cend(), [&](const QString &k) {
                return k.startsWith(etbPrefix) && k.split(QLatin1Char(':')).value(3).startsWith(entry.family);
            });
            bool firstValid = false;
            for (const QString &k : std::as_const(face.keywords)) {
                const QStringList parts = k.trimmed().split(QLatin1Char(':'));
                const QString a = parts.value(1).trimmed();
                bool ok = false;
                const int v = a.toInt(&ok);
                if (parts.value(0).trimmed() == entry.family && parts.size() == 2 &&
                    ((ok && v >= 1) || (modularFamily && a == QLatin1String("Sunburst")))) {
                    firstValid = k == line;
                    break;
                }
            }
            if (!shape || !firstValid || !etbWritten || !face.svars.contains(marker)) {
                entry.reasons.append(QStringLiteral("keyword:%1.shape").arg(entry.family));
            }
        } else if (QStringList castReasons; castForCostKeyword(face, entry.family, castReasons)) {
            entry.recognised = true;
            prefixed(castReasons);
        } else if (entry.family == QLatin1String("Encore")) {
            // KW-ENCORE: CardScript::parse expands `Encore:<cost>` into a graveyard ability, judged by the `A:` checks.
            // Only the first line with a plain mana cost is expanded.
            entry.recognised = true;
            const QString cost = line.section(QLatin1Char(':'), 1).trimmed();
            if (cost.isEmpty() || cost.contains(QLatin1Char(':')) || cost.contains(QLatin1Char('<')) ||
                !face.svars.contains(QStringLiteral("DBEncoreCopy"))) {
                entry.reasons.append(QStringLiteral("keyword:Encore.shape"));
            }
        } else if (entry.family == QLatin1String("AlternateAdditionalCost")) {
            // 17b: asked as the spell is cast and charged with it (ExtraCostChoice); an option it can't read stays
            // manual.
            entry.recognised = true;
            prefixed(ExtraCostChoice::forFace(face).reasons);
        } else if (entry.family == QLatin1String("MayFlashSac")) {
            // KW-MAYFLASHSAC: the server allows the early cast and sacrifices the permanent at the end step.
            entry.recognised = true;
        } else if (entry.family == QLatin1String("MayFlashCost")) {
            // FLASH-FOR-A-PRICE: the server allows the early cast and charges the generic amount; any other cost
            // (tapping creatures, beholding) is not read and grants nothing.
            entry.recognised = true;
            prefixed(CostModifier::fromMayFlashKeyword(line, true).reasons);
        } else if (line.trimmed() == QLatin1String("Compleated") || line.trimmed() == QLatin1String("Storied")) {
            // Compleated: server_etb_counters.cpp lowers the loyalty for life paid. Storied: Server_Game keeps the
            // enduring story of each player.
            entry.recognised = true;
        } else if (combatTextKeyword(face, line, reason)) {
            // KW-COMBAT-TEXT: the numbered combat families, `MustBeBlockedBy` and the sentence keywords. The line is
            // understood; what the keyword stands for (a trigger, a restriction, a shield) stays with the players.
            entry.recognised = true;
            if (!reason.isEmpty()) {
                entry.reasons.append(reason);
            }
        } else if (line.trimmed() == QLatin1String("Ascend")) {
            // CR 702.131: handled by server recomputeStatics (permanents) and CardEffectResolver (spells).
            entry.recognised = true;
        } else if (entry.family == QLatin1String("Companion")) {
            // COMPANION (CR 702.139): the "pay {3}: put your companion from the sideboard into your hand, sorcery
            // speed, once per game" special action is Server_Player::onCardBeingMoved (a sideboard card with the
            // keyword moved to its owner's hand; Command_UndoMana reverses it). The deck-building condition is
            // not enforced. The condition field is required.
            entry.recognised = true;
            const QStringList parts = line.split(QLatin1Char(':'));
            if (parts.size() < 2 || parts[1].trimmed().isEmpty()) {
                entry.reasons.append(QStringLiteral("keyword:Companion.shape"));
            }
        } else if (entry.family == QLatin1String("Bargain")) {
            // KW-BARGAIN (CR 702.166): the optional "sacrifice an artifact, enchantment or token" cost is asked as the
            // spell is cast (ExtraCostChoice) and the answer is kept for Count$Bargained / Card.Self+bargained. Only
            // the bare keyword is a shape.
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Bargain")) {
                entry.reasons.append(QStringLiteral("keyword:Bargain.shape"));
            }
        } else if (entry.family == QLatin1String("Casualty")) {
            // CASUALTY (CR 702.153): the optional sacrifice is asked as the spell is cast (ExtraCostChoice); the
            // copy trigger is written by CardScript::parse.
            entry.recognised = true;
            if (!ExtraCostChoice::forFace(face).isSupported()) {
                entry.reasons.append(QStringLiteral("keyword:Casualty.shape"));
            }
        } else if (entry.family == QLatin1String("Teamwork")) {
            // CR 702.194 Teamwork N: the optional tap-creatures additional cost is asked as the spell is cast
            // (ExtraCostChoice); the spell reads whether it was paid through Card.Self+Teamwork / Count$Teamwork.
            entry.recognised = true;
            if (!ExtraCostChoice::forFace(face).isSupported()) {
                entry.reasons.append(QStringLiteral("keyword:Teamwork.shape"));
            }
        } else if (entry.family == QLatin1String("Dredge")) {
            // KW-DREDGE: `K:Dredge:N` (integer N >= 1). The server (planDrawReplacement) leaves any draw manual
            // while a usable Dredge card sits in the graveyard, so the player dredges by hand and no draw is made
            // for them behind their back; any other shape is unknown.
            entry.recognised = true;
            const QStringList parts = line.split(QLatin1Char(':'));
            bool isInt = false;
            const int n = parts.size() == 2 ? parts[1].trimmed().toInt(&isInt) : 0;
            if (!isInt || n < 1) {
                entry.reasons.append(QStringLiteral("keyword:Dredge.shape"));
            }
        } else if (entry.family == QLatin1String("Assist")) {
            // CR 702.132: another player pays up to the generic part of the cost. CostPayer asks the caster for the
            // player and that player for the amount (KW-ASSIST), then pays their share from their own pool.
            entry.recognised = true;
            if (line.trimmed() != QLatin1String("Assist")) {
                entry.reasons.append(QStringLiteral("keyword:Assist.shape"));
            }
        } else if (entry.family == QLatin1String("Spree") || entry.family == QLatin1String("Tiered")) {
            // W22-15: `K:Spree` / `K:Tiered` marks a modal spell whose Charm modes carry `ModeCost$` additional costs.
            entry.recognised = true;
            if (line.trimmed() != entry.family) {
                entry.reasons.append(QStringLiteral("keyword:%1.shape").arg(entry.family));
            }
        }
        entry.parsed = entry.recognised && entry.reasons.isEmpty();
        out.append(entry);
    }
}

/// Static lines that are provably disjoint from enters-the-battlefield replacements/counters/choices
/// (e.g. granting an activated/triggered ability like Station$ 12 | AddAbility$, or spell/combat/hand/land statics).
static bool staticContinuousAbilityGrantOnly(const ScriptAbility &ability)
{
    if (!ability.isValid() || ability.api != QLatin1String("Continuous")) {
        return false;
    }
    if (!ability.has(QStringLiteral("AddAbility")) && !ability.has(QStringLiteral("AddTrigger"))) {
        return false;
    }
    static const QSet<QString> allowedKeys = {"Affected",        "AffectedDefined",  "AffectedZone",     "EffectZone",
                                              "Condition",       "ConditionPresent", "ConditionCompare", "CheckSVar",
                                              "SVarCompare",     "IsPresent",        "PresentCompare",   "Station",
                                              "Level",           "ClassLevel",       "Exhaust",          "References",
                                              "StaticAbilities", "AddAbility",       "AddTrigger"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (isIgnoredParam(key)) {
            continue;
        }
        if (!allowedKeys.contains(key)) {
            return false;
        }
    }
    return true;
}

static bool staticDisjointFromEtb(const ScriptAbility &ability)
{
    if (!ability.isValid()) {
        return false;
    }
    if (staticContinuousAbilityGrantOnly(ability)) {
        return true;
    }
    static const QSet<QString> safeApis = {"AlternativeCost", "ReduceCost",   "RaiseCost",   "CantBeCast",
                                           "CantBeActivated", "MayPlay",      "CantAttack",  "CantBlock",
                                           "MustAttack",      "MustBlock",    "MaxHandSize", "AdjustLandPlays",
                                           "OptionalCost",    "NumLoyaltyAct"};
    return safeApis.contains(ability.api);
}

static bool staticDisjointFromPrintedAbilities(const ScriptAbility &ability)
{
    if (!ability.isValid()) {
        return false;
    }
    if (staticContinuousAbilityGrantOnly(ability)) {
        return true;
    }
    if (ability.api == QLatin1String("AlternativeCost")) {
        return !ability.param(QStringLiteral("ValidSA")).trimmed().startsWith(QLatin1String("Activated"));
    }
    static const QSet<QString> safeApis = {"CantAttack", "CantBlock",    "MustAttack",
                                           "MustBlock",  "MaxHandSize",  "AdjustLandPlays",
                                           "MayPlay",    "OptionalCost", "NumLoyaltyAct"};
    return safeApis.contains(ability.api);
}

/// A `K:ETBReplacement:Other:<SVar>` whose chain starts by rolling dice, in a shape the server does not run.
static bool rollsAsItEnters(const CardFace &face)
{
    const EtbRollPt roll = EtbRollPt::parse(face);
    return roll.present && !roll.isValid();
}

struct CachedFaceSupport
{
    FaceSupport result;
    QString name;
    QString manaCost;
    QString types;
    QString pt;
    QString colors;
    QString copyFaceFrom;
    QStringList keywords;
    QMap<QString, QString> svars;
    QStringList unknownKeys;
    qsizetype abilitiesCount = 0;
    qsizetype triggersCount = 0;
    qsizetype staticsCount = 0;
    qsizetype replacementsCount = 0;
    bool prepareSpell = false;
    /// EffectRegistry::generation() when the verdict was made: a check registered or removed since makes it stale.
    quint64 registryGeneration = 0;

    [[nodiscard]] bool matches(const CardFace &face) const
    {
        return registryGeneration == EffectRegistry::instance().generation() &&
               abilitiesCount == face.abilities.size() && triggersCount == face.triggers.size() &&
               staticsCount == face.statics.size() && replacementsCount == face.replacements.size() &&
               prepareSpell == face.prepareSpell && name == face.name && manaCost == face.manaCost &&
               types == face.types && pt == face.pt && colors == face.colors && copyFaceFrom == face.copyFaceFrom &&
               keywords == face.keywords && unknownKeys == face.unknownKeys && svars == face.svars;
    }
};

namespace
{
QReadWriteLock &supportCacheLock()
{
    static QReadWriteLock lock;
    return lock;
}
} // namespace

FaceSupport checkSupport(const CardFace &face)
{
    {
        QReadLocker locker(&supportCacheLock());
        if (const auto &cached = face.specCache.support; cached && !memoryProbeActive() && cached->matches(face)) {
            return cached->result;
        }
    }

    // Read before the checks run, so a registration made meanwhile leaves this verdict stale rather than current.
    const quint64 registryGeneration = EffectRegistry::instance().generation();
    FaceSupport result;

    bool cdaPower = false;
    bool cdaToughness = false;
    bool cdaPowerGated = false;
    bool cdaToughnessGated = false;
    for (const ScriptAbility &s : face.statics) {
        QStringList staticReasons;
        checkStatic(face, s, staticReasons, &result.manualReasons);
        bool duplicateCda = false;
        const PtStatic pt = PtStatic::parse(s, face.svars);
        if (pt.kind == PtStatic::Cda) {
            // CDA-CONDITION: a gated line sets nothing while its gate fails ("during your turn ... / otherwise ..."),
            // so it only duplicates an earlier setter when neither line is gated. The server evaluates each gate and
            // keeps a real double-set manual at runtime.
            const bool gated = pt.condition.conditional || pt.hasTopCard;
            if ((pt.setsPower && cdaPower && !gated && !cdaPowerGated) ||
                (pt.setsToughness && cdaToughness && !gated && !cdaToughnessGated)) {
                staticReasons.append(QStringLiteral("cda:duplicate"));
                duplicateCda = true;
            }
            if (pt.setsPower) {
                cdaPower = true;
                cdaPowerGated = cdaPowerGated || gated;
            }
            if (pt.setsToughness) {
                cdaToughness = true;
                cdaToughnessGated = cdaToughnessGated || gated;
            }
        }
        if (!staticReasons.isEmpty()) {
            result.vetoReasons.append(staticReasons);
            result.etbVetoed = result.etbVetoed || duplicateCda || !staticDisjointFromEtb(s);
            result.abilitiesVetoed = result.abilitiesVetoed || duplicateCda || !staticDisjointFromPrintedAbilities(s);
        }
    }
    result.vetoedByStatic = !result.vetoReasons.isEmpty();
    for (const ScriptAbility &r : face.replacements) {
        const ReplacementSpec spec = ReplacementSpec::parse(face, r);
        // applied kinds: Server_Game::applyEnterReplacements; BEGINPHASE-SKIP: Server_Game::takePhaseSkip
        // C1-5: a `ReplaceWith$ <DB$>` body whose every link is supported is applied by the draw gate, not vetoed.
        if (spec.kind == ReplacementSpec::Unsupported && !BeginPhaseSkip::parse(r).supported &&
            !BeginPhaseOptional::parse(r, face).supported && !spec.bodySupported(face)) {
            result.vetoReasons.append(spec.reason());
            result.vetoedByReplacement = true;
            result.abilitiesVetoed = true;
            const bool affectsBattlefieldEntry =
                ((spec.events & ReplacementSpec::MoveEvent) || spec.event.isEmpty() ||
                 spec.event == QLatin1String("?")) &&
                (spec.destinations.isEmpty() || spec.destinations.contains(QLatin1String("Battlefield")));
            result.etbVetoed = result.etbVetoed || affectsBattlefieldEntry;
        }
        // The exchange reads base P/T, which such a card takes from dice rolled as it enters. Keyword lines are
        // otherwise informational, but nothing runs that roll, so the face is not automated.
        if (spec.kind == ReplacementSpec::RollDicePtExchangeLine && rollsAsItEnters(face)) {
            result.vetoReasons.append(QStringLiteral("keyword:ETBReplacement.roll"));
            result.vetoedByReplacement = true;
            result.etbVetoed = true;
        }
    }
    result.vetoed = !result.vetoReasons.isEmpty();

    for (int i = 0; i < face.abilities.size(); ++i) {
        const ScriptAbility &a = face.abilities[i];
        AbilitySupport entry;
        entry.source = QStringLiteral("A:%1").arg(i);
        entry.api = a.api;
        int targeted = 0;
        bool playerChosen = entersChoosingPlayer(face);
        ChainFlow flow;
        flow.sacRecorded = costRecordsSacrifice(a) || costRecordsSacrificeWithSelf(a, face.svars);
        flow.returnRecorded = costRecordsReturn(a);
        flow.discardRecorded = costRecordsDiscard(a);
        flow.tapRecorded = costRecordsTap(a);
        // GIFT: a spell with `K:Gift` reads the promised player, the gift gate and Count$PromisedGift; its GiftAbility
        // chain runs first when the gift is promised, so it is judged with the spell.
        TriggerScope giftScope;
        const bool gifted = a.kind == QLatin1String("SP") && hasGiftKeyword(face);
        giftScope.hasGift = gifted;
        if (a.kind == QLatin1String("AB") &&
            (a.api == QLatin1String("Mana") || a.api == QLatin1String("ManaReflected"))) {
            entry.reasons = manaAbilityReasons(face, i); // the mana path (MANA-S8), not the effect resolver
        } else {
            // REDUCE-COST: an activated ability's own ReduceCost$ is priced where the ability is paid, so the effect
            // is judged without it; a count the server can't read keeps the ability manual.
            if (a.kind == QLatin1String("AB") && a.has(QStringLiteral("ReduceCost"))) {
                entry.reasons.append(CostModifier::fromAbilityParam(a, face.svars).reasons);
            }
            checkChain(face, a, entry.reasons, targeted, playerChosen, flow, 0, giftScope, &entry.manualReasons);
            if (gifted) {
                int giftTargeted = 0;
                bool giftChosen = false;
                ChainFlow giftFlow;
                QStringList giftReasons;
                checkChain(face, ScriptAbility::parse(face.svars.value(QStringLiteral("GiftAbility"))), giftReasons,
                           giftTargeted, giftChosen, giftFlow, 0, giftScope, &entry.manualReasons);
                if (giftTargeted > 0) {
                    giftReasons.append(QStringLiteral("gift:targets"));
                }
                entry.reasons.append(giftReasons);
            }
            const ActivationRestriction restriction =
                ActivationRestriction::parse(a, a.kind == QLatin1String("AB") ? &face.svars : nullptr);
            QStringList restrictionReasons = restriction.reasons;
            if (a.kind == QLatin1String("SP")) {
                // ACTIVATION-PHASES on a spell: judged when the spell is cast (castTimingRefusal).
                for (const QString &key :
                     {QStringLiteral("ActivationPhases"), QStringLiteral("ActivationFirstCombat")}) {
                    const QString reason = QStringLiteral("param:%1.%2").arg(a.api, key);
                    if (restriction.printedOnly.contains(reason)) {
                        restrictionReasons.removeAll(reason);
                    }
                }
            }
            if (a.kind == QLatin1String("AB")) {
                // ACTIVATION-RESTRICTION: the keys below shape the activation, and the activation command
                // (checkAbility) enforces the readable ones for this printed ability whatever its API is. A
                // family check that names one is not the last word, so its reason goes too.
                QSet<QString> readKeys;
                const auto read = [&readKeys, &a](const QString &reason) {
                    const QString prefix = QStringLiteral("param:%1.").arg(a.api);
                    if (reason.startsWith(prefix)) {
                        readKeys.insert(reason.mid(prefix.size()));
                    }
                };
                for (const QString &reason : restriction.printedOnly) {
                    restrictionReasons.removeAll(reason);
                    read(reason);
                }
                // ACTIVATION-WORD: the server enforces the gate when the ability is activated, and skips a gate it
                // can't parse. So these keys stop being reasons only when the whole gate parses and measures.
                const StaticCondition gate = StaticCondition::parseParams(a);
                if (gate.conditional && gate.measurable(face.svars)) {
                    for (const QString &key : {QStringLiteral("PlayerTurn"), QStringLiteral("OpponentTurn")}) {
                        restrictionReasons.removeAll(QStringLiteral("param:%1.%2").arg(a.api, key));
                        readKeys.insert(key);
                    }
                    const QString word = a.param(QStringLiteral("Activation")).trimmed();
                    if (word == QLatin1String("Threshold") || word == QLatin1String("Delirium") ||
                        word == QLatin1String("Hellbent") || word == QLatin1String("Metalcraft") ||
                        word == QLatin1String("Solved")) {
                        restrictionReasons.removeAll(QStringLiteral("param:%1.Activation").arg(a.api));
                        readKeys.insert(QStringLiteral("Activation"));
                    }
                }
                // ActivationZone$ is checked when it activates, and a whole-number ActivationLimit$ and a
                // True/False SorcerySpeed$ are read there too.
                if (a.has(QStringLiteral("ActivationZone"))) {
                    readKeys.insert(QStringLiteral("ActivationZone"));
                }
                if (restriction.limit > 0) {
                    readKeys.insert(QStringLiteral("ActivationLimit"));
                }
                const QString speed = a.param(QStringLiteral("SorcerySpeed")).trimmed();
                if (a.has(QStringLiteral("SorcerySpeed")) &&
                    (speed.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0 ||
                     speed.compare(QLatin1String("False"), Qt::CaseInsensitive) == 0)) {
                    readKeys.insert(QStringLiteral("SorcerySpeed"));
                }
                // ActivationAfterBlockers$ True is checked when it activates (phaseRefusal).
                if (restriction.afterBlockers) {
                    readKeys.insert(QStringLiteral("ActivationAfterBlockers"));
                }
                for (qsizetype i = entry.reasons.size(); i-- > 0;) {
                    if (readKeys.contains(ownParamKey(entry.reasons.at(i), a))) {
                        entry.reasons.removeAt(i);
                    }
                }
                // ACTIVATION-RESTRICTION (t6): a registered family has already judged what the effect does, and
                // an activation key never changes that. A value this engine interprets (the activation command
                // reads it, or skips that part of the gate) stops being a reason even when the whole gate is one
                // StaticCondition can't measure (a second named condition, a presence selector it can't read).
                if (EffectRegistry::instance().find(a.api) || supportedApis().contains(a.api)) {
                    QSet<QString> accepted;
                    for (const auto &param : a.params) {
                        if (isActivationRestrictionKey(param.first) && activationKeyValueReadable(a, param.first)) {
                            accepted.insert(param.first);
                        }
                    }
                    for (qsizetype i = entry.reasons.size(); i-- > 0;) {
                        if (accepted.contains(ownParamKey(entry.reasons.at(i), a))) {
                            entry.reasons.removeAt(i);
                        }
                    }
                    for (qsizetype i = restrictionReasons.size(); i-- > 0;) {
                        if (accepted.contains(ownParamKey(restrictionReasons.at(i), a))) {
                            restrictionReasons.removeAt(i);
                        }
                    }
                }
            } else {
                // A link that is never activated (a spell, or a chained sub-ability) is judged like a chain link:
                // the activation keys the cast step does not enforce are dropped.
                dropUnreadActivationReasons(a, restrictionReasons);
            }
            entry.reasons.append(restrictionReasons);
        }
        entry.supported = entry.reasons.isEmpty() && !result.abilitiesVetoed;
        result.abilities.append(entry);
    }
    // Triggers are offered to their controller as stack tokens and run only when resolved.
    for (int i = 0; i < face.triggers.size(); ++i) {
        AbilitySupport entry;
        entry.source = QStringLiteral("T:%1").arg(i);
        entry.api = face.triggers[i].api;
        checkTrigger(face, face.triggers[i], entry.reasons, false, true, false, false, false, &entry.manualReasons);
        // Only the face's own trigger keeps its closing direction choice for the face's own static: a granted or
        // Effect-hosted trigger runs on a permanent whose face need not carry that static. The server's runtime asks
        // the same helper about the trigger it resolves.
        if (offeredTriggerKeepsDirection(face, i)) {
            entry.reasons.removeAll(QStringLiteral("choosedirection:unused"));
        }
        entry.supported = entry.reasons.isEmpty() && !result.abilitiesVetoed;
        result.abilities.append(entry);
    }
    checkKeywords(face, result.keywordLines);
    // A reason may embed a comma list of zone words (`Origin$ Hand,Graveyard`): expand it so each zone keeps its
    // tag instead of reading as a bare reason of its own in the coverage dump.
    result.vetoReasons = attributedZoneReasons(result.vetoReasons);
    result.manualReasons.removeDuplicates();
    for (AbilitySupport &entry : result.abilities) {
        entry.reasons = attributedZoneReasons(entry.reasons);
        entry.manualReasons.removeDuplicates();
    }
    for (KeywordSupport &line : result.keywordLines) {
        line.reasons = attributedZoneReasons(line.reasons);
    }
    auto cached = std::make_shared<CachedFaceSupport>(CachedFaceSupport{
        result,
        face.name,
        face.manaCost,
        face.types,
        face.pt,
        face.colors,
        face.copyFaceFrom,
        face.keywords,
        face.svars,
        face.unknownKeys,
        face.abilities.size(),
        face.triggers.size(),
        face.statics.size(),
        face.replacements.size(),
        face.prepareSpell,
        registryGeneration,
    });
    if (!memoryProbeActive()) {
        QWriteLocker locker(&supportCacheLock());
        face.specCache.support = std::move(cached);
    }
    return result;
}

bool FaceSupport::anythingAutomated(const CardFace &face) const
{
    if (vetoed) {
        return false;
    }
    if (!face.statics.isEmpty()) {
        return true;
    }
    for (const AbilitySupport &a : abilities) {
        if (a.supported) {
            return true;
        }
    }
    // REPLACE-QW-2: a replacement line the server applies (Pir, Hardened Scales) is automation too.
    for (const ScriptAbility &r : face.replacements) {
        const ReplacementSpec spec = ReplacementSpec::parse(face, r);
        if (spec.isApplied() || spec.bodySupported(face) || BeginPhaseSkip::parse(r).supported ||
            BeginPhaseOptional::parse(r, face).supported) {
            return true;
        }
    }
    return false;
}

bool FaceSupport::hasAutomatedEtb(const CardFace &face) const
{
    if (etbVetoed) {
        return false;
    }
    for (const ScriptAbility &r : face.replacements) {
        const ReplacementSpec::Kind kind = ReplacementSpec::parse(face, r).kind;
        if (kind == ReplacementSpec::SelfEntersTapped || kind == ReplacementSpec::SelfDoesntUntap) {
            return true;
        }
    }
    for (const QString &k : face.keywords) {
        if (EtbCounter::parse(k, face.svars).isValid()) {
            return true;
        }
        const EtbBackup backup = EtbBackup::parse(k);
        if (backup.isValid() && backupGrantProblems(backup.svar, face.svars).isEmpty()) {
            return true;
        }
    }
    return EtbCopySpec::parse(face).isReadable() || EtbChooseSpec::parse(face).isReadable();
}

QStringList effectApis()
{
    QStringList apis = supportedApis().keys() + EffectRegistry::instance().apis();
    apis.removeDuplicates();
    apis.sort();
    return apis;
}

const QSet<QString> &playerDefinedApis()
{
    static const QSet<QString> apis = {"Draw",          "LoseLife",     "GainLife",  "DealDamage", "Discard",
                                       "Sacrifice",     "Mill",         "Poison",    "Shuffle",    "Seek",
                                       "Investigate",   "SkipTurn",     "LosesGame", "RevealHand", "Reveal",
                                       "PeekAndReveal", "ChangeZoneAll"};
    return apis;
}

bool chainReadsActivationCount(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    ScriptAbility current = ability;
    QSet<QString> seen;
    for (;;) {
        if (current.has(QStringLiteral("ConditionActivationLimit"))) {
            return true;
        }
        const QString next = current.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty() || seen.contains(next) || !svars.contains(next)) {
            return false;
        }
        seen.insert(next);
        current = ScriptAbility::parse(svars.value(next));
    }
}

bool isTrue(const ScriptAbility &ability, const char *key)
{
    return ability.flag(QString::fromLatin1(key), Qt::CaseInsensitive);
}

bool onlyKeys(const ScriptAbility &ability, const QSet<QString> &keys)
{
    for (const auto &pair : ability.params) {
        if (!keys.contains(pair.first) && !isIgnoredParam(pair.first)) {
            return false;
        }
    }
    return true;
}

bool isComputedAmount(const ScriptAbility &ability, const QString &key, const QMap<QString, QString> *svars)
{
    bool isInteger = false;
    ability.param(key).trimmed().toInt(&isInteger);
    if (isInteger || !svars) {
        return false;
    }
    const CountExpr num = CountExpr::parseAmount(ability.param(key), *svars);
    return num.isSupported() && !num.usesTarget() && !num.usesTriggerLifeAmount() && !num.usesTriggerDamageAmount() &&
           !num.usesTriggerAmount() && !num.usesTriggeredCard();
}

bool isSelfExileTail(const QString &svarValue)
{
    const ScriptAbility body = ScriptAbility::parse(svarValue);
    return body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("ChangeZone") &&
           body.params.size() == 3 && body.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Self") &&
           body.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Command") &&
           body.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile");
}

} // namespace rules
