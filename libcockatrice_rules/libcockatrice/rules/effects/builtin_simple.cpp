#include "../effect_registry.h"

namespace rules
{

void registerBuiltinSimpleChecks(EffectRegistry &registry)
{
    // APIs with no handler family of their own: the generic parameter and target readers judge them, against the
    // parameters each understands (docs/forge-rules.md). An API with a family declares linkParams beside its check.
    const auto builtin = [&registry](const char *api, const QSet<QString> &params) {
        EffectCheck entry;
        entry.linkParams = params;
        registry.add(QString::fromLatin1(api), entry);
    };
    builtin("Draw",
            {"NumCards", "Defined", "ValidTgts", "TargetMin", "TargetMax", "RememberDrawn", "Upto", "Reveal",
             // ManaRestriction$ ChosenColor: an activated draw paid only with mana of the source's chosen colour.
             "ManaRestriction"});
    builtin("GainLife", {"LifeAmount", "Defined", "ValidTgts", "TargetMin", "TargetMax"});
    // RememberTargets: the targeted players stay on the source (a leaves trigger reads them back);
    // ForgetOtherTargets drops what an earlier link remembered, beside RememberTargets$ (as Destroy reads it).
    builtin("LoseLife",
            {"LifeAmount", "Defined", "ValidTgts", "TargetMin", "TargetMax", "RememberTargets", "ForgetOtherTargets",
             // NumCards$ is a stray Draw-style key on a LoseLife link (Baba Lysaga): Forge reads only LifeAmount$ here.
             "NumCards"});
    // NoRegen ("can't be regenerated") is honoured by the resolver: such a creature is destroyed through a shield.
    // RememberAllObjects: every object the sweep destroys is kept for the later links (Angrath's total power).
    builtin("DestroyAll", {"ValidCards", "ValidTgts", "NoRegen", "NoRegenValid", "RememberDestroyed",
                           "RememberAllObjects", "Zone", "Hidden"});
    // RememberLKI: the destroyed cards stay remembered like RememberDestroyed (a later link reads their last
    // known values). ForgetOtherTargets: drops what earlier links remembered, beside RememberTargets$.
    builtin("Destroy", {"ValidTgts", "Defined", "NoRegen", "TargetMin", "TargetMax", "RememberDestroyed", "RememberLKI",
                        "ForgetOtherTargets", "MaxTotalTargetCMC"});
    // KW-CRAFT: the synthetic `AB$ Craft` of a `K:Craft` keyword. Craft$ carries the keyword's
    // cost/materials text, judged by CraftSpec (craft_spec.h).
    builtin("Craft", {"Craft"});
    // Damage prevention is not modelled, so "can't be prevented" changes nothing.
    // DividedAsYouChoose: the caster divides the damage among the targets through a DIVIDE prompt.
    // EXCESS-DAMAGE: ExcessSVar$ stores the damage beyond lethal in an SVar later links read,
    // ExcessSVarCondition$ gates that store, ExcessDamage$ sends the excess to a player instead, and
    // RememberRedirectedExcess$ remembers it as a number.
    // XAnnounceTitle$ is the prompt title for the X the cost announces (like ImmediateTrigger's): display text,
    // read by the UI that asks for X, so the server ignores it.
    // CounterNum$ is a vestigial Forge AI hint here (DealDamage puts no counters): ignored.
    builtin("DealDamage", {"ValidTgts",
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
                           "RememberAmount"});
    builtin("DamageAll", {"ValidCards", "ValidPlayers", "ValidTgts", "NumDmg", "NoPrevention", "DamageSource",
                          "DamageMap", "ReplaceDyingDefined", "RememberDamaged"});
    // DAMAGE-MAP: DamageMap$ True batches the chain's damage until a DamageResolve link. The server deals each
    // link's damage in order inside one resolve, and state-based actions and triggers wait for the resolve to end,
    // so the batch is unobservable and DamageResolve is a no-op (like Cleanup).
    builtin("DamageResolve", {});
    // Fixed-size mill of the library's top cards into the graveyard (Destination$ other than the
    // graveyard is refused as an unknown param).
    // RememberMilled: the cards stay remembered for the later links of the same resolve (FLOW-R1).
    // Imprint: the milled cards are kept on the source permanent (CHOSEN-STATE).
    // UnlessAI$ is an AI hint for the unless cost: the server asks the human payer, so any value is read.
    builtin("Mill", {"NumCards", "Defined", "ValidTgts", "TargetMin", "TargetMax", "RememberMilled", "Imprint",
                     "UnlessAI", "Mode"});
    // Designations the server already tracks for Commander games (monarch, the initiative).
    builtin("BecomeMonarch", {"Defined", "ValidTgts"});
    builtin("TakeInitiative", {"Defined", "ValidTgts", "TargetMin", "TargetMax"});
    // Counters a spell, activated ability or triggered ability on the stack (TargetType$ words Spell, Activated,
    // Triggered); remembered counters and so on are refused. RememberSplicedOntoCounteredSpell$ True: the
    // cards spliced onto the spell (Minamo's Meddling). UnlessCost$ (COUNTER-UNLESS) is read by UnlessSpec, not
    // here.
    builtin("Counter", {"ValidTgts", "TargetType", "Destination", "LibraryPosition", "TargetMin", "TargetMax",
                        "TargetValidTargeting", "RememberCountered", "RememberCounteredSA", "RememberForCounter",
                        "RememberCounteredCMC", "RememberTargets", "Defined", "RememberSplicedOntoCounteredSpell"});
    // The second set (CounterType2, ValidCards2, CounterNum2) puts another kind on another (or the same) set.
    builtin("PutCounterAll", {"CounterType", "CounterType2", "CounterNum", "CounterNum2", "ValidCards", "ValidCards2",
                              "ValidTgts", "RememberAmount", "RememberPut", "ValidZone"});
    // Clears Forge's remembered/imprinted bookkeeping, which the server does not keep.
    builtin("Cleanup", {});
    // The memory links a static chain runs: remember the trigger's own objects, a selector over a zone
    // (RememberAll$ with RememberZone$), the cards an earlier link made (ImprintCards$) or drop named objects
    // (ForgetObjects$). NoteCards$ Self | NoteCardsFor$ <name> notes the Defined$ players under a name, read back
    // as Player.NotedFor<name>, and ClearNotedCardsFor$ drops the names. NoteNumber$ stays manual.
    builtin("Bookkeeping",
            {"Defined", "RememberObjects", "RememberAll", "RememberZone", "ImprintCards", "ForgetObjects", "SubAbility",
             "NoteCards", "NoteCardsFor", "ClearNotedCardsFor",
             // Set by the resolver when a choice splices the branch: the chooser leaves the other branches' notes.
             "__DropNotedFor"});
    // Nothing: Forge's explicit no-op link (a choice branch that does nothing); the server skips it.
    builtin("Nothing", {});
    // Prompts (docs/forge-rules.md, step 4): the caster picks modes or a player.
    builtin("Charm", {"Choices", "CharmNum", "MinCharmNum", "ChoiceRestriction", "CanRepeatModes", "Pawprint", "Random",
                      "RandomCompareSVar", "RandomCompare"});
    // GENERIC-CHOICE: the chooser picks one Choices$ SVar; Defined$ names the chooser (You, Opponent, Player).
    // RANDOM-PICKS: AtRandom$ True makes that pick with the server's RNG.
    // T6u: TargetMin$ / TargetMax$ are the link's own arrow range (up to one target artifact), read by the shared
    // target prompt (server_card_effects targetRange) like on every other link with ValidTgts$.
    builtin("GenericChoice", {"Choices", "Defined", "ShowChoice", "ChoicePrompt", "SetChosenMode", "ValidTgts",
                              "TempRemember", "FallbackAbility", "Secretly", "AtRandom", "TargetMin", "TargetMax",
                              "Guess", "NumRandomChoices", "DamageMap"});
    // RememberChosen$: the chosen player joins the resolve's remembered players (a later Choices$
    // Player.!IsRemembered or Player.IsRemembered reads it); the server writes it, see server_card_effects.
    // ChooseSubAbility$ / CantChooseSubAbility$: the branch spliced in right after the pick, or when nobody can be
    // picked (the server expands it, see server_card_effects), before the link's own SubAbility$.
    builtin("ChoosePlayer", {"Defined", "Choices", "ChoiceTitle", "Secretly", "Random", "RememberChosen",
                             "ChooseSubAbility", "CantChooseSubAbility"});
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
    builtin("Vote",
            {"Defined", "Choices", "VoteTiedAbility", "StoreVoteNum", "Secretly", "VoteMessage", "EachVote",
             "VoteSubAbility", "ValidTgts", "TargetType", "VoteCard", "Zone", "RememberVotedObjects", "VotePlayer"});
    // ASSIGN-GROUP: the caster puts every player in one of the two Choices$ groups (friend / foe), then each
    // choice runs once per player of its group, that player remembered (DefinedPlayer$ Remembered).
    builtin("AssignGroup", {"Defined", "Choices"});
    // MINIGAMES-2: Clash with one opponent (the winner's WinSubAbility$ or OtherwiseSubAbility$ runs); Defined$
    // names that opponent directly (e.g. `Defined$ TriggeredDefendingPlayer`) instead of the default ask; TwoPiles
    // separates the cards an earlier link remembered (`DefinedCards$ Remembered`) and runs ChosenPile$ /
    // UnchosenPile$ on each pile.
    // T5A-VALIDTGTS-CARRIED: a Clash may also take an arrow the win/lose branches read ("that creature"), so
    // ValidTgts$ is judged by the shared target reader and handed to the branches as `Targeted` (checkChain).
    // EFFECT-REMEMBERS-WHAT-IT-MOVED: RememberClasher$ True keeps the opposing clasher for the later links
    // (`Defined$ Remembered` / `NewController$ Remembered`, Captivating Glance).
    builtin("Clash", {"Defined", "WinSubAbility", "OtherwiseSubAbility", "ClashMoves", "ClashLog", "ClashResults",
                      "ValidTgts", "TgtPrompt", "RememberClasher"});
    builtin("TwoPiles", {"Defined", "DefinedCards", "FaceDown", "Separator", "Chooser", "ChosenPile", "UnchosenPile",
                         "AILogic", "StackDescription", "PileStep", "Zone", "RememberChosen", "ValidCards",
                         "DefinedPiles", "KeepRemembered", "ValidTgts", "TgtPrompt"});
    // PayerIsYou$ True (on Discard and Sacrifice): an unless-cost payment link, where "you" in the card filter is
    // the affected player paying it (CR 118.3), not the link's controller. RememberSacrificed (LKI-PAID): the
    // sacrificed cards stay remembered for the later links of the resolve. T6u: ValidCard$ is Forge's other name
    // for the sacrificed card set (read as SacValid$ when that is absent), ChangeNum$ is its generic amount (read
    // as Amount$ when that is absent), and Mode$ TgtChoose is the default pick the arm already asks (the affected
    // player chooses).
    // ShowSacrificedCards$ True is a display hint: the sacrificed permanents leave a public zone and land in a
    // public one, so the server already shows them to everyone (the resolve arm ignores it).
    builtin("Sacrifice",
            {"SacValid", "ValidCard", "Amount", "ChangeNum", "Mode", "Defined", "ValidTgts", "TargetMin", "TargetMax",
             "RememberSacrificed", "Exploit", "Random", "PayerIsYou", "ShowSacrificedCards", "Destroy", "SacEachValid",
             // StrictAmount$ True: exactly Amount$ permanents or none (the arm reads it with SacValid$).
             "StrictAmount",
             // KW-CUMULATIVE-UPKEEP: marks the expanded upkeep link, so the server raises PayCumulativeUpkeep for it
             // and not for every UnlessCost$ that happens to scale with counters.
             "CumulativeUpkeep"});
    // BID-LIFE: the bidding is expanded while the chain is planned (effects/bid_life_expand.h); the winner is the
    // remembered player and the winning bid is `Count$ChosenNumber` for BidSubAbility$. Parameters are judged by
    // checkLifeManaSmallParam (StartBidding$, BidSubAbility$) and the OtherBidder$ reader; AILogic$ and
    // AIBidMax$ are AI hints. LIFE-MANA-SMALL (#2059): ChangeX and
    // DrainMana have handlers now: ChangeX is judged at the link and by checkLifeManaSmallParam (only the spell a
    // trigger is about), DrainMana by checkLifeManaSmallParam (the pool-emptying Defined$ forms; gaining or
    // remembering the drained mana stays manual). Balance is judged by its own family (effects/balance.cpp);
    // ExchangeLifeVariant, ExchangePower and ChooseEvenOdd are registered EffectCheck families now that their
    // handlers exist (effect_registry.cpp).
    builtin("BidLife", {"StartBidding", "BidSubAbility", "OtherBidder", "ValidTgts", "TargetType", "TargetMin",
                        "TargetMax", "AILogic", "AIBidMax", "BidResult"});
    builtin("ChangeX", {});
    builtin("DrainMana", {"ValidTgts", "TargetMin", "TargetMax"});
    // ACTIVATE-MANA-ABILITIES: the named player taps each land they control for mana (`Type$ Land | ManaAbility$
    // True`, Drain Power); judged by checkLifeManaSmallParam. Any other activation stays manual.
    builtin("ActivateAbility", {"ValidTgts", "TargetMin", "TargetMax"});
    // Parameters are judged by TokenEffect::parse; the generic reader judges the shared target keys.
    builtin("Token", {"ValidTgts", "TargetMin", "TargetMax"});
}

} // namespace rules
