#include "resolve_internal.h"

using namespace resolveinternal;

namespace resolveinternal
{

QString runResolveSegment(SegmentContext &seg,
                          GameEventStorage &ges,
                          ResolveRecord *recordOut,
                          QString *warningOut,
                          PromptCursor &prompts)
{
    Server_Game *game = seg.game;
    Server_Player *caster = seg.caster;
    // EXILED-BY-YOU: a card this resolve moves into exile is recorded as exiled by the effect's controller.
    struct ResolvingScope
    {
        Server_Game *game;
        int previous;
        ResolvingScope(Server_Game *_game, int playerId)
            : game(_game), previous(_game ? _game->getResolvingControllerId() : -1)
        {
            if (game) {
                game->setResolvingControllerId(playerId);
            }
        }
        ~ResolvingScope()
        {
            if (game) {
                game->setResolvingControllerId(previous);
            }
        }
    } resolvingScope(game, caster ? caster->getPlayerId() : -1);
    // CantSacrifice / CantExile `ValidCause$ Triggered.YouCtrl`: whether this effect is a triggered ability's.
    struct TriggeredScope
    {
        Server_Game *game;
        bool previous;
        TriggeredScope(Server_Game *_game, bool triggered)
            : game(_game), previous(_game && _game->isResolvingTriggered())
        {
            if (game) {
                game->setResolvingTriggered(triggered);
            }
        }
        ~TriggeredScope()
        {
            if (game) {
                game->setResolvingTriggered(previous);
            }
        }
    } triggeredScope(game, seg.card && seg.card->isOfferedTrigger() && !seg.card->isOfferedAbility());
    const rules::CardScriptLibrary &library = seg.library;
    std::optional<serverrules::BoardEvalScope> evalScope;
    evalScope.emplace(game, library);
    Server_Card *card = seg.card;
    Server_CardZone *stack = seg.stack;
    const QString &faceName = seg.faceName;
    const rules::CardFace &face = seg.face;
    const bool syntheticInitiativeOffer = seg.syntheticInitiativeOffer;
    Server_Card *sourcePermanent = seg.sourcePermanent;
    const rules::ScriptAbility &firstLink = seg.firstLink;
    const QList<Server_Player *> &players = seg.players;
    const rules::FaceSupport &support = seg.support;
    const QStringList &fullReasons = seg.fullReasons;
    const bool wardOffer = seg.wardOffer;
    Server_Card *wardedSpell = seg.wardedSpell;
    const bool auraSpell = seg.auraSpell;
    const bool charmModeChosen = seg.charmModeChosen;
    const bool spellAscends = seg.spellAscends;
    const int readAheadChapter = seg.readAheadChapter;
    const int resolvedLimitPlayerId = seg.resolvedLimitPlayerId;
    const QString &resolvedLimitZone = seg.resolvedLimitZone;
    const int resolvedLimitCardId = seg.resolvedLimitCardId;
    const int resolvedLimitKey = seg.resolvedLimitKey;
    const QList<rules::ScriptAbility> &supportedLinks = seg.supportedLinks;
    const QList<rules::ScriptAbility> &linkGates = seg.linkGates;
    const QHash<int, QList<Target>> &linkTargets = seg.linkTargets;
    QStringList droppedTargets = seg.droppedTargets;
    const QHash<int, BranchTag> &branchTags = seg.branchTags;
    const QHash<int, std::pair<int, int>> &repeatPass = seg.repeatPass;
    const QList<std::shared_ptr<guardedeffect::BranchGate>> &branchGates = seg.branchGates;
    const QList<std::pair<Server_Player *, rules::ManaPool>> &unlessPayments = seg.unlessPayments;
    const QList<bool> &skippedTargetedBefore = seg.skippedTargetedBefore;
    QStringList skippedWarnings = seg.skippedWarnings;

    Server_Player *chosenPlayer = seg.chosenPlayer;
    Server_Player *targetedController = seg.targetedController;
    Server_Player *targetedOwner = seg.targetedOwner;
    Target target = seg.latestTargets.isEmpty() ? Target() : seg.latestTargets.first();
    QList<Target> allTargets = seg.latestTargets;
    bool fizzled = seg.fizzled;
    const bool conditionLapsed = seg.conditionLapsed;
    bool choiceResolvedToNoOp = seg.choiceResolvedToNoOp;
    QString definedRefusal = seg.definedRefusal;
    RememberedCards *rememberedForPlayers = nullptr; // W23-6: set once the segment's remembered cards exist
    auto definedPlayers = [&](const QString &defined) {
        EffectPlanContext playersContext;
        playersContext.game = game;
        playersContext.caster = caster;
        playersContext.spell = card;
        playersContext.sourcePermanent = sourcePermanent;
        playersContext.players = players;
        playersContext.plannedAscend = spellAscends;
        playersContext.library = &library; // a leaves trigger reads its departed memory through the face
        playersContext.remembered = rememberedForPlayers;
        playersContext.chosenPlayer = chosenPlayer;
        playersContext.targetedController = targetedController;
        playersContext.targetedOwner = targetedOwner;
        playersContext.targetPlayer = target.player;
        playersContext.targetCard = target.card;
        playersContext.targetController = target.controller;
        for (const Target &each : allTargets) {
            playersContext.targets.append({each.player, each.card, each.controller});
        }
        QList<Server_Player *> result;
        const QString refusal =
            definedresolver::resolvePlayers(rules::PlayerSpec::parse(defined), playersContext, result);
        if (!refusal.isEmpty() && definedRefusal.isEmpty()) {
            definedRefusal = refusal;
        }
        return result;
    };
    // A4: every player the link's arrows name, in arrow order; false when one of the arrows names a card.
    auto targetedPlayers = [&allTargets](QList<Server_Player *> &out) {
        out.clear();
        for (const Target &each : allTargets) {
            if (!each.player) {
                return false;
            }
            out.append(each.player);
        }
        return true;
    };
    bool halted = false;
    auto ask = [&](const PromptSpec &spec, QStringList &keys) {
        if (prompts.ask(spec, keys)) {
            ++seg.answersUsed;
            if (!spec.options.isEmpty() && spec.kind != PromptSpec::Divide && spec.kind != PromptSpec::PickAmounts) {
                for (const QString &k : keys) {
                    const bool found = std::any_of(spec.options.cbegin(), spec.options.cend(),
                                                   [&](const PromptOption &o) { return o.key == k; });
                    if (!found) {
                        prompts.refusal = QStringLiteral("that choice is no longer on the table");
                        halted = true;
                        return false;
                    }
                }
            }
            return true;
        }
        halted = true;
        if (!seg.hasCursor && prompts.refusal.isEmpty()) {
            prompts.refusal = QStringLiteral("this spell needs a choice, which this command can't ask");
        }
        return false;
    };

    QList<Step> steps;
    QSet<const Server_Card *> exiledFromGrave; // cards a link exiles from a graveyard: no evidence any more
    leaveplanner::LeavePlanner leavePlanner(game, library, players, steps, ask);
    auto &leaving = leavePlanner.leaving;     // a card can only leave the battlefield once
    auto &leavingTo = leavePlanner.leavingTo; // and where the first planned move sends it
    const auto leaveRunner = std::make_shared<std::function<void(const Step &)>>(); // set before the steps run
    damageplanner::DamagePlanner damage(game, library, players, caster, card, sourcePermanent, face, spellAscends,
                                        steps, leaving, ask);
    for (const QPointer<Server_Card> &card : seg.priorDeathtouch) {
        if (card) {
            damage.deathtouchDamaged.insert(card.data());
        }
    }
    auto &plannedDamage = damage.plannedDamage;
    leavePlanner.bindPlannedDamage(&plannedDamage);
    auto &plannedMaxSingle = damage.plannedMaxSingle;
    auto &plannedPrevented = damage.plannedPrevented;
    auto &plannedPlayerPrevented = damage.plannedPlayerPrevented;
    auto &plannedCounterLoss = damage.plannedCounterLoss;
    auto &damageCounterCards = damage.damageCounterCards;
    auto &damageOrder = damage.damageOrder;
    auto &damageController = damage.damageController;
    auto &damageKeywords = damage.damageKeywords;
    auto &eventSourceNamed = damage.eventSourceNamed;
    auto &effectPrevented = damage.effectPrevented;
    auto &retiredEffects = damage.retiredEffects;
    auto &damageLinkRetired = damage.damageLinkRetired;
    auto &effectRefusal = damage.effectRefusal;
    auto &damageUnpreventable = damage.damageUnpreventable;
    auto &replacedRefusal = damage.replacedRefusal;
    auto &damagedByLink = damage.damagedByLink;
    auto &damagedPlayersByLink = damage.damagedPlayersByLink;
    auto &damageDealtByLink = damage.damageDealtByLink;
    auto &rememberAmountLink = damage.rememberAmountLink;
    auto &excessSVar = damage.excessSVar;
    auto &excessSVarCondition = damage.excessSVarCondition;
    auto &excessDamageTo = damage.excessDamageTo;
    auto &excessDamageCondition = damage.excessDamageCondition;
    auto &excessStored = damage.excessStored;
    auto &excessRedirected = damage.excessRedirected;
    auto &dealExcessToPlayer = damage.dealExcessToPlayer;
    const bool bodyFirst = damage.bodyFirst;
    auto &effectDamageSource = damage.effectDamageSource;
    auto &effectDamageSourceController = damage.effectDamageSourceController;
    auto linkRetired = [&damage]() { return damage.linkRetired(); };
    bool &lethalPhase = leavePlanner.lethalPhase;
    QList<Step> regenerateSteps;                          // run after the lethal pass
    auto &redirectedSteps = leavePlanner.redirectedSteps; // leaving cards a graveyard redirect sends elsewhere
    // F2-5: LeavePlanner::leave(); with @p mayAsk, a move that two replacement lines change in different ways asks the
    // permanent's controller which applies (before anything changes).
    auto leaveStep = [&](Server_Card *permanent, Server_Player *battlefield, Step &step, bool mayAsk) {
        return leavePlanner.leave(permanent, battlefield, step, mayAsk);
    };
    auto leave = [&](Server_Card *permanent, Server_Player *battlefield, Step &step) {
        return leaveStep(permanent, battlefield, step, false);
    };
    // The same, for the planners that stop for a question: they check `halted` after it and return prompts.refusal
    // (empty while the question waits for its answer).
    auto leaveAsking = [&](Server_Card *permanent, Server_Player *battlefield, Step &step) {
        return leaveStep(permanent, battlefield, step, true);
    };
    // Damage: creatures are marked (and, below, destroyed when it is lethal), planeswalkers and battles lose
    // their one loyalty or defense counter. Nothing in the chain moves the damaged cards before the end.
    // @p source: the permanent a link's DamageSource$ names, whose own keywords change the damage (null: the
    // spell/ability).
    // S2b: a redirect DamageBodyLine is planned by planDamageRedirectBody instead of the gate (which blocks every
    // DamageBodyLine). T8-402: an Effect-held one is planned too when it sends the damage to the remembered set or to
    // the damage source's controller (hasDamageRedirectBody reads those).
    auto damageRefusal = [&](const Server_Card *source = nullptr, bool sourceMine = true, const QString &damageApi = {},
                             const rules::CardFacts *lastKnown = nullptr) {
        return damage.damageRefusal(source, sourceMine, damageApi, lastKnown);
    };
    // FX-PREVENT: damage a resolved Effect prevents is not planned; its notices go out when the steps run.
    auto nameEventSource = [&](Step &step) { damage.nameEventSource(step); };
    // An unconditioned Effect link earlier in this resolve said "damage can't be prevented this turn" (Ready to
    // Rumble's mode): the damage links after it are dealt in full, although the Effect's own static is not applied
    // until the plan runs.
    bool planPreventionStopped = false;
    auto preventedByEffect = [&](Server_Player *victim, Server_Card *victimCard, int amount) {
        return damage.preventedByEffect(victim, victimCard, amount);
    };
    auto replacedByPermanents = [&](Server_Player *victim, Server_Card *victimCard, int amount, bool keepShield = false,
                                    const QList<int> *stepRetired = nullptr) {
        return damage.replacedByPermanents(victim, victimCard, amount, keepShield, stepRetired);
    };
    // Divided amounts (damage, counters): the caster splits @p total among the targets, at least 1 each, through a
    // DIVIDE prompt. One target takes it all without asking. False: the prompt is pending or refused (prompts.refusal).
    // @p responder answers instead of the caster (DividerOnResolution$); @p minEach 0 lets a target get none ("any
    // number of those Wolves").
    auto divideAmong = [&](const QList<Target> &hit, int total, const QString &what, QList<int> &split,
                           Server_Player *responder = nullptr,
                           int minEach = 1) { return damage.divideAmong(hit, total, what, split, responder, minEach); };
    bool rememberRedirectedExcess = false;
    auto damageCardDirect = [&](Server_Card *permanent, Server_Player *battlefield, int amount) {
        return damage.damageCardDirect(permanent, battlefield, amount);
    };
    // T8-543: a player's share of the damage, as poison counters for Infect (CR 120.3a) or as life loss. Every step
    // is its own undo entry.
    auto applyPlayerDamage = [&](const QList<Server_Player *> &to, int hurt) -> QString {
        return damage.applyPlayerDamage(to, hurt);
    };
    // C3a: "damage that would be dealt to you is dealt to CARDNAME instead" is applied before anything else on the
    // victim; the holder then takes it like any other damage to a permanent.
    // RX3: a once-only Effect line that sent the damage elsewhere is used up in these steps; the damage is dealt to
    // the card or player it names (what else changes it there was ruled out by damageRedirect).
    auto useUpEffect = [&](int effectId) { damage.useUpEffect(effectId); };
    auto dealRedirected = [&](const effectsupport::DamageRedirect &redirect, int amount) {
        return damage.dealRedirected(redirect, amount);
    };
    // A creature a handler damages joins the lethal-damage pass at the end, like one DealDamage hit.
    const auto markPlannedDamage = [&damage](Server_Card *c, int amount) { damage.markPlannedDamage(c, amount); };
    auto damageCard = [&](Server_Card *permanent, Server_Player *battlefield, int amount) {
        return damage.damageCard(permanent, battlefield, amount);
    };
    int tokensPlanned = 0;
    int nextTokenGroup =
        seg.nextTokenGroup; // TOKEN-ATEOT: ids of the token groups a RememberTokens link files its tokens under
    QList<rules::CardFacts> plannedTokenFacts; // one per token the Token links so far plan (see EffectPlanContext)
    int supportedEffects = seg.supportedEffects;
    bool spellPlaced = false; // a handler moves the spell itself (EffectPlan::placesSpell)
    QString firstUnmodelledReason;
    QString lastPlannedApi; // the last link the planning loop reached, for a fallback refusal with no reason codes
    // Picks are asked against the board/hands as they stand at the start of this segment (prior resumed segments
    // have already committed).
    QString handChangedBy;
    QString boardChangedBy;
    // T8-964: an earlier link of this segment other than a Sacrifice changed the board. A `Random$ True` Sacrifice
    // draws its permanents when the chain is planned, so only such a link makes it stale (rules::
    // randomSacrificeAsksNobody; the support check reads the same). A resumed segment starts clean: what ran before
    // the pause is on the live board.
    bool boardChangedByOther = false;
    // T8-816: earlier ChangeZoneAll links that return only basic lands. They leave boardChangedBy alone; a later
    // Sacrifice is judged against the lands actually on the board (basicLandMoveTouches).
    QList<rules::ScriptAbility> landMoves;
    EffectPlanContext handlerContext;
    handlerContext.game = game;
    handlerContext.caster = caster;
    handlerContext.library = &library;
    handlerContext.spell = card;
    handlerContext.svars = &face.svars;
    handlerContext.readLibraryCards = &prompts.readLibraryCards;
    handlerContext.sourcePermanent = sourcePermanent;
    handlerContext.plannedAscend = spellAscends;
    handlerContext.triggeredCard = card->isOfferedTrigger() && !wardOffer ? card->getOfferedEventCard() : nullptr;
    handlerContext.triggeredSpell = card->isOfferedTrigger() && !wardOffer ? card->getOfferedEventSpell() : nullptr;
    handlerContext.triggeredSourceSa =
        card->isOfferedTrigger() && !wardOffer ? card->getOfferedEventSourceSa() : nullptr;
    handlerContext.players = players;
    handlerContext.definedPlayers = definedPlayers;
    handlerContext.targetPlayer = target.player;
    handlerContext.targetCard = target.card;
    handlerContext.targetController = target.controller;
    handlerContext.targetZone = target.zone;
    handlerContext.targetsKnown = true;
    handlerContext.arrows = arrowsFrom(caster, card);
    for (const Target &each : allTargets) {
        handlerContext.targets.append({each.player, each.card, each.controller});
    }
    handlerContext.isLeaving = [&leaving](const Server_Card *c) { return leaving.contains(c); };
    handlerContext.leavingDestination = [&leavingTo](const Server_Card *c) { return leavingTo.value(c); };
    handlerContext.markLeaving = [&leaving, &leavingTo](const Server_Card *c, const QString &destination) {
        leaving.insert(c);
        leavingTo.insert(c, destination);
    };
    handlerContext.isExiledFromGrave = [&exiledFromGrave](const Server_Card *c) { return exiledFromGrave.contains(c); };
    handlerContext.markExiledFromGrave = [&exiledFromGrave](const Server_Card *c) { exiledFromGrave.insert(c); };
    handlerContext.isDamaged = [&plannedDamage](const Server_Card *c) {
        return plannedDamage.contains(const_cast<Server_Card *>(c));
    };
    handlerContext.markDamaged = markPlannedDamage;
    handlerContext.markDeathtouchDamage = [&damage](Server_Card *c) { damage.markDeathtouchDamage(c); };
    bool shownDraw = false; // a hand pick offered a planned draw: later questions of this plan keep it revealed
    handlerContext.ask = [&](const PromptSpec &spec, QStringList &keys) {
        if (ask(spec, keys)) {
            return true;
        }
        prompts.revealsDraw = shownDraw && prompts.needed.valid;
        return false;
    };
    handlerContext.askRevealingDraw = [&](const PromptSpec &spec, QStringList &keys) {
        if (prompts.truncateAtReveal && prompts.wouldAsk()) {
            prompts.truncated = true; // the caster never answered: keep the draw, leave the rest to the players
            halted = true;
            return false;
        }
        shownDraw = true;
        return handlerContext.ask(spec, keys);
    };
    // F1-5: the steps of a Branch's true arm are invisible to the planning of its false arm (only one of them runs).
    int hiddenFrom = -1;
    int hiddenTo = -1;
    // TARGET-DAMAGE-SOURCE: +1/+1 and -1/-1 counters the chain plans to put on a card change the power an amount reads.
    handlerContext.plannedPowerDelta = [&steps, &hiddenFrom, &hiddenTo](const Server_Card *c) {
        int delta = 0;
        for (int i = 0; i < int(steps.size()); ++i) {
            const Step &s = steps.at(i);
            if (i >= hiddenFrom && i < hiddenTo) {
                continue;
            }
            if (s.kind == Step::NamedCounter && s.card == c) {
                const QString type = s.counterType.toUpper();
                delta += type == QLatin1String("P1P1") ? s.amount : type == QLatin1String("M1M1") ? -s.amount : 0;
            }
        }
        return delta;
    };
    handlerContext.plannedPtDelta = [&steps, &hiddenFrom, &hiddenTo](const Server_Card *c, int &power, int &toughness,
                                                                     bool gainsOnly) {
        for (int i = 0; i < int(steps.size()); ++i) {
            const Step &s = steps.at(i);
            if (i >= hiddenFrom && i < hiddenTo) {
                continue;
            }
            if (s.kind == Step::NamedCounter && s.card == c && !(gainsOnly && s.amount < 0)) {
                const QString type = s.counterType.toUpper();
                const int change = type == QLatin1String("P1P1")   ? s.amount
                                   : type == QLatin1String("M1M1") ? -s.amount
                                                                   : 0;
                power += change;
                toughness += change;
            } else if (s.kind == Step::Pump && c && c->getZone()) {
                for (const EndOfTurnBuff &buff : s.buffs) {
                    if (buff.targetCardId == c->getId() &&
                        buff.targetPlayerId == c->getZone()->getPlayer()->getPlayerId()) {
                        power += buff.addPower;
                        toughness += buff.addToughness;
                    }
                }
            }
        }
    };
    handlerContext.plannedSourceCounters = [&steps, &hiddenFrom, &hiddenTo, sourcePermanent]() {
        QMap<QString, int> planned;
        for (int i = 0; i < int(steps.size()); ++i) {
            const Step &s = steps.at(i);
            if (i >= hiddenFrom && i < hiddenTo) {
                continue;
            }
            if (s.kind == Step::NamedCounter && s.card && s.card == sourcePermanent) {
                planned[s.counterType.toUpper()] += s.amount;
            }
        }
        return planned;
    };
    handlerContext.plannedPlayerCounters = [&steps, &hiddenFrom, &hiddenTo](const Server_Player *player,
                                                                            const QString &kind) {
        int total = 0;
        for (int i = 0; i < int(steps.size()); ++i) {
            const Step &s = steps.at(i);
            if (i >= hiddenFrom && i < hiddenTo) {
                continue;
            }
            if (s.kind == Step::Handler && s.effect) {
                total += s.effect->plannedPlayerCounter(player, kind);
            }
        }
        return total;
    };
    RememberedCards remembered = seg.remembered; // planning-time / segment-local; serialized by ID across pauses
    // EXCESS-DAMAGE: SVars an earlier link or segment stored (ExcessSVar$) stay readable for this segment's links.
    QMap<QString, QString> liveSvars = face.svars;
    for (auto it = remembered.svars.cbegin(); it != remembered.svars.cend(); ++it) {
        liveSvars.insert(it.key(), it.value());
    }
    // SPLICE: the SVars of the cards spliced onto this spell (prefixed where they clashed) are read by their links.
    // A value the resolve already stored under the name wins, as for a produced one.
    for (auto it = seg.splicedSvars.cbegin(); it != seg.splicedSvars.cend(); ++it) {
        if (!liveSvars.contains(it.key())) {
            liveSvars.insert(it.key(), it.value());
        }
    }
    // IMPRINT-TOKENS: an earlier Token link of this segment imprints its tokens on the source, so a later link that
    // reads `Imprinted` is planned after a pause, once they exist.
    bool tokenImprintPending = false;
    // T8-480: an earlier link of this segment shuffles a library, so a later link that reads one is planned after
    // the shuffle has run (the resumed segment reads the shuffled library).
    bool libraryShuffled = false;
    handlerContext.remembered = &remembered;
    handlerContext.svars = &liveSvars;
    handlerContext.setSVar = [&](const QString &name, const QString &value) {
        liveSvars.insert(name, value);
        remembered.svars.insert(name, value);
    };
    rememberedForPlayers = &remembered;
    // Q1b: the resolve's memory for `shares...With Remembered|Sacrificed|Discarded|TriggeredCards|TriggeredAttacker`.
    // The scope turns off the facts fast path, so it is opened only when the chain can name one of those references
    // (the lists are held by pointer and grow as links are planned, so factsOf reads them live).
    const auto usesResolveRefs = [&]() {
        static const char *const words[] = {"Remembered", "Sacrificed",     "Discarded",
                                            "Exiled",     "TriggeredCards", "TriggeredAttacker"};
        const auto namesOne = [](const QString &text) {
            for (const char *word : words) {
                if (text.contains(QLatin1String(word))) {
                    return true;
                }
            }
            return false;
        };
        for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
            if (namesOne(it.value())) {
                return true;
            }
        }
        for (const rules::ScriptAbility &link : supportedLinks) {
            for (const auto &param : link.params) {
                if (namesOne(param.second)) {
                    return true;
                }
            }
        }
        return false;
    };
    const auto &paidSacrificed = card->getPaidSacrificed();
    const auto &paidDiscarded = card->getPaidDiscarded();
    std::optional<serverrules::RefCardsScope> sharesRefs;
    // t8-763: a trigger cost that picks which source to sacrifice makes that card the `Sacrificed` one.
    const bool picksPayment =
        std::any_of(supportedLinks.cbegin(), supportedLinks.cend(), [](const rules::ScriptAbility &link) {
            const rules::DefinedSpec defined = rules::DefinedSpec::parse(link.param(QStringLiteral("Defined")));
            return link.api == QLatin1String("Sacrifice") && link.has(QStringLiteral("Amount")) &&
                   defined.kind == rules::DefinedSpec::Kind::TriggeredSource && defined.plural;
        });
    if (paidSacrificed || paidDiscarded || usesResolveRefs()) {
        sharesRefs.emplace(nullptr, false, nullptr, false, &remembered.cards,
                           paidSacrificed ? &*paidSacrificed
                           : picksPayment ? &remembered.paymentSacrificed
                                          : nullptr,
                           paidDiscarded ? &*paidDiscarded : nullptr, nullptr);
    }
    handlerContext.chosenPlayer = chosenPlayer;
    handlerContext.targetedController = targetedController;
    handlerContext.targetedOwner = targetedOwner;
    handlerContext.tokensPlanned = &tokensPlanned;
    handlerContext.nextTokenGroup = &nextTokenGroup;
    handlerContext.plannedTokenFacts = &plannedTokenFacts;
    // B4: what earlier Mill and Draw links take off each library and put into each hand (the library's top cards are
    // known to the server, so a later Discard can ask about them before anything has moved).
    LibraryLedger libraryLedger;
    auto &milledSoFar = libraryLedger.milledSoFar;
    auto &plannedDrawn = libraryLedger.plannedDrawn;
    auto &libraryBodyRan = libraryLedger.libraryBodyRan; // C1-6: players whose draw an earlier body replaced (see Dig)
    auto &libraryTouched = libraryLedger.libraryTouched; // libraries a replacement body may have changed
    effecthandlers::ChainLibraryUse chainUse;            // #2054: what replacement bodies' Draw and Mill links take
    handlerContext.libraryPlan = &libraryLedger;
    handlerContext.chainUse = &chainUse;
    handlerContext.plannedDrawn = &plannedDrawn;
    handlerContext.libraryTaken = &milledSoFar;
    handlerContext.libraryBodyRan = &libraryBodyRan;
    handlerContext.libraryTouched = &libraryTouched;
    QSet<const Server_Card *> plannedDiscarded; // #3109: what earlier Discard links of this plan take from a hand
    handlerContext.plannedDiscarded = &plannedDiscarded;
    QSet<int> plannedEffectCopyIds; // one-shot enter-as-a-copy Effects enter batches of this plan already used
    handlerContext.plannedEffectCopyIds = &plannedEffectCopyIds;
    // RESOLVER-SPLIT: what the Pump and Discard/Sacrifice plan arms (effects/*_arm.cpp) read and change.
    const std::function<QList<Server_Player *>(const QString &)> definedPlayersFn = definedPlayers;
    const std::function<bool(const PromptSpec &, QStringList &)> askFn = ask;
    const std::function<QString(Server_Card *, Server_Player *, Step &)> leaveFn = leave;
    resolvearms::PlanArmContext armContext{
        library,           card,    caster,           sourcePermanent,  players,
        handlerContext,    target,  allTargets,       definedPlayersFn, askFn,
        leaveFn,           prompts, remembered,       plannedDrawn,     tokensPlanned,
        plannedTokenFacts, steps,   supportedEffects, skippedWarnings};
    handlerContext.markDyingExile = [&armContext](Server_Card *c) { armContext.dyingExile.insert(c); };
    bool spellSelfExile = seg.spellSelfExile;              // an `Origin$ Stack | Destination$ Exile` link
    rules::ZoneMoveSpec exileCounters = seg.exileCounters; // CHANGEZONE-V3: its WithCounters* (Arc Blade)
    bool handChangedByOther = false;
    // T8-513: beside each changed flag, whose hand/board the earlier links changed. A RepeatEach pass acts on one
    // player, so a change to another player's cards must not block this pass's Discard or Sacrifice. An empty set
    // with everyone false is unknown, which covers everyone (the behavior before the sets existed).
    struct ChangedPlayers
    {
        QSet<int> players;
        bool everyone = false;
        void add(const QList<int> &ids)
        {
            if (everyone) {
                return;
            }
            if (ids.isEmpty()) {
                everyone = true;
                players.clear();
                return;
            }
            for (const int id : ids) {
                players.insert(id);
            }
        }
        void addEveryone()
        {
            everyone = true;
            players.clear();
        }
        bool covers(int id) const
        {
            return everyone || players.isEmpty() || players.contains(id);
        }
    };
    ChangedPlayers handChangedPlayers;
    ChangedPlayers boardChangedPlayers;
    bool nonDrawStepPlanned = false;
    bool nonLifeStepPlanned = false;
    for (const auto &payment : unlessPayments) {
        Step step{Step::Handler, {}, 0};
        step.effect = std::make_shared<UnlessPaymentEffect>(payment.first, payment.second);
        steps.append(step);
    }
    // #3153: when a permanent's own ability chooses a player, store it on the permanent too so combat statics
    // (attacking ChosenPlayer) can see it. Undo will restore the previous choice. A choice only read from the ability
    // on the stack isn't written back: the permanent may be a new object with a choice of its own (CR 400.7).
    if (seg.playerPickedHere && chosenPlayer && sourcePermanent && sourcePermanent->getZone() &&
        sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
        Step step{Step::Handler, {}, 0};
        step.effect = effecthandlers::makeChosenPlayerEffect(sourcePermanent, chosenPlayer->getPlayerId());
        steps.append(step);
        ++supportedEffects; // a chain that only chooses a player (Beckoning Will-o'-Wisp) is still a resolved effect
    }
    // TARGET-DAMAGE-SOURCE: the targets of the latest targeted link, and of the one before it.
    QList<Target> latestTargets = seg.latestTargets;
    QList<Target> parentTargets = seg.parentTargets;
    // DEFINED-TARGETED: every target the chain chose so far, in link order (Forge getAllTargetChoices). It never
    // shrinks: a targeted link that ends up with no legal target leaves the earlier ones readable.
    QList<Target> chainTargets = seg.chainTargets;
    // F1-5: a built-in link planned as if it will run, whose condition is read when its steps are reached: the steps it
    // appended from `from` on get the guard (and the amount read late) once the link is planned.
    struct PendingGuard
    {
        int from = -1;
        guardedeffect::Reader reader;
        QString label;
        guardedeffect::AmountReader late;
    } pendingGuard;
    // T8-667: each guarded link's verdict, shared with a `Defined$ Remembered` tail that moves what it remembered.
    QMap<int, guardedeffect::Reader> guardsByLink; // by link index
    // REFLEX-BOUND: the verdict of the latest guarded link that writes the remembered set; a reflexive trigger gated on
    // that memory (guardedeffect::reflexiveRememberedGate) runs only when that step ran. It is never reset, and needs
    // not be: it is set only for a link whose laterLinksAgree passed (rememberedReadersBound), which admits no later
    // writer of the memory and no bound trigger after a Cleanup$, so a trigger that reaches it is bound to that link.
    // Branch arms (armGuard) skip laterLinksAgree, so they never set it.
    guardedeffect::VerdictCell rememberBound;
    const auto flushGuard = [&]() {
        // #3061: the cards a replacement sends elsewhere leave with their own link, under its condition, so the links
        // after it see the board without them.
        for (const Step &redirected : std::as_const(redirectedSteps)) {
            steps.append(redirected);
            // What is planned so far read the library without these cards: a later link that reads one waits.
            libraryShuffled = libraryShuffled || redirected.destination == QLatin1String(ZoneNames::DECK);
        }
        redirectedSteps.clear();
        if (pendingGuard.from >= 0) {
            for (int i = pendingGuard.from; i < int(steps.size()); ++i) {
                steps[i].guard = pendingGuard.reader;
                steps[i].guardLabel = pendingGuard.label;
                const Step::Kind kind = steps.at(i).kind;
                if (pendingGuard.late &&
                    (kind == Step::Draw || kind == Step::Life || kind == Step::Mill || kind == Step::NamedCounter)) {
                    steps[i].lateAmount = pendingGuard.late;
                }
            }
        }
        pendingGuard = PendingGuard();
    };
    leavePlanner.bindUmbra(
        {[](Server_Card *c, Server_Player *ctl, Server_Card *aura, bool sac) { return umbraStep(c, ctl, aura, sac); },
         [&](const Server_Card *c) { return isIndestructible(library, c); },
         [&](Server_Player *ctl, Server_Card *aura) {
             return destructionSave(game, library, ctl, aura, true).kind != DestructionSave::None;
         },
         [&]() { return pendingGuard.from >= 0; }, [&]() { return halted; }});
    auto saveByUmbra = [&](Server_Card *card, Server_Player *controller, Server_Card *aura, Step &step,
                           QList<Step> &saves, const QSet<const Server_Card *> &leavingBefore, bool sacrifice) {
        return leavePlanner.saveByUmbra(card, controller, aura, step, saves, leavingBefore, sacrifice);
    };
    // F1-5: planning state a Branch's arms must not share (only one runs), and where each arm's steps are.
    struct ArmSnapshot
    {
        QSet<const Server_Card *> leaving;
        QSet<const Server_Card *> exiledFromGrave;
        QMap<Server_Card *, int> plannedDamage;
        QMap<Server_Card *, int> plannedMaxSingle;
        QHash<const Server_Player *, int> milledSoFar;
        QHash<const Server_Player *, QList<Server_Card *>> plannedDrawn;
        QSet<const Server_Card *> plannedDiscarded;
        int tokensPlanned = 0;
        QList<rules::CardFacts> plannedTokenFacts;
        QList<int> pendingTokenGroups;   ///< tokens the arm makes that a later link reads
        QSet<int> plannedEffectCopyIds;  ///< one-shot enter-as-a-copy Effects the arm's enter batches used
        QList<int> pendingImprintGroups; ///< tokens the arm imprints on the source, read by a later link
        bool tokenImprintPending = false;
        bool libraryShuffled = false; ///< a link of the arm shuffles a library
        effecthandlers::ChainLibraryUse chainUse;
        QSet<const Server_Card *> dyingExile; ///< creatures a ReplaceDyingDefined$ of the arm marked
    };
    std::optional<ArmSnapshot> armSnapshot;
    int armGroup = -1;
    bool armIsTrue = true;
    int armTrueStart = 0;
    const auto restoreArmState = [&]() {
        leaving = armSnapshot->leaving;
        exiledFromGrave = armSnapshot->exiledFromGrave;
        plannedDamage = armSnapshot->plannedDamage;
        plannedMaxSingle = armSnapshot->plannedMaxSingle;
        milledSoFar = armSnapshot->milledSoFar;
        plannedDrawn = armSnapshot->plannedDrawn;
        plannedDiscarded = armSnapshot->plannedDiscarded;
        tokensPlanned = armSnapshot->tokensPlanned;
        plannedTokenFacts = armSnapshot->plannedTokenFacts;
        remembered.pendingTokenGroups = armSnapshot->pendingTokenGroups;
        plannedEffectCopyIds = armSnapshot->plannedEffectCopyIds;
        remembered.pendingImprintGroups = armSnapshot->pendingImprintGroups;
        tokenImprintPending = armSnapshot->tokenImprintPending;
        libraryShuffled = armSnapshot->libraryShuffled;
        chainUse = armSnapshot->chainUse;
        armContext.dyingExile = armSnapshot->dyingExile;
    };
    int pausedAtLink = -1;
    bool optionalRepeatSeen = false;  // #2900: this segment holds a pass of an optional Repeat
    bool repeatLimitHit = false;      // #2900: an optional Repeat stopped at kMaxOptionalPasses
    bool gateMeasuredAtPause = false; // P1a: the paused link's gate was read when the pause was planned
    QString pauseApiName;
    // TOKEN-MEMORY: whether @p link reads tokens an earlier Token link of this chain made (`Remembered`) or imprinted
    // (`Imprinted`). The shapes already planned while the tokens are pending (a counter on them, the token-tail
    // attach, the sweeps and pumps that spare them) are left to those paths.
    const auto readsPendingTokenMemory = [&face](const rules::ScriptAbility &link, bool imprintedPending) {
        bool reads = false;
        for (const auto &[key, value] : link.params) {
            if (rules::isIgnoredParam(key)) {
                continue;
            }
            reads = reads || value.contains(QLatin1String("Remembered")) ||
                    (imprintedPending && value.contains(QLatin1String("Imprinted")));
        }
        if (!reads) {
            // A gate's SVar reads the same list under another name (`ConditionCheckSVar$ X`, `X:Remembered$Amount`).
            for (const auto &[key, value] : link.params) {
                if (rules::isIgnoredParam(key) || !key.startsWith(QLatin1String("Condition"))) {
                    continue;
                }
                const QString svar = value.trimmed();
                if (!svar.isEmpty() && face.svars.value(svar).contains(QLatin1String("Remembered"))) {
                    reads = true;
                    break;
                }
            }
        }
        if (!reads) {
            return false;
        }
        static const QSet<QString> alreadyPlanned = {"Attach", "DestroyAll", "Pump", "PumpAll", "PutCounterAll"};
        if (alreadyPlanned.contains(link.api)) {
            return false;
        }
        return !(link.api == QLatin1String("PutCounter") &&
                 link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
                 !link.has(QStringLiteral("ValidTgts")));
    };
    // IMPRINT-TOKENS: whether @p link reads the source's imprinted cards, which the tokens an earlier Token link's
    // `ImprintTokens$ True` adds only join once its CreateTokens step runs.
    const auto readsImprinted = [](const rules::ScriptAbility &link) {
        for (const auto &[key, value] : link.params) {
            if (!rules::isIgnoredParam(key) && value.contains(QLatin1String("Imprinted"))) {
                return true;
            }
        }
        return false;
    };
    QList<int> linkStarts; // where each link's steps begin
    // t8-1007b: the Branch count (BranchSideDescription's count name) -> whether its true side holds, read once at the
    // first arm link of a Branch planned after a pause.
    QHash<QString, bool> pausedBranchVerdicts;
    // review-G6-L4: a late unless (t8-796a) no longer stops the chain from pausing. It asks its payer when the plan
    // reaches it, before a pause or in the segment a pause resumes (the saved segment carries its LateLink and the
    // chosen number), so a later question still waits for the steps before it.
    const bool allowPause =
        prompts.canPause && skippedWarnings.isEmpty() && branchTags.isEmpty() &&
        !(card->isOfferedTrigger() && card->getOfferedTrigger() == rules::kImmediateTriggerOffer) &&
        (seg.isResume || pausableChain(face, firstLink, supportedLinks, seg.lateLinks, seg.repeatPass)); // judged once
    if (!allowPause) {
        // #4412: a late vote or clash after an earlier link needs the plan to stop before it. Where the chain can't
        // pause, refuse now, before the earlier link asks its question, rather than after its answer.
        for (int at = seg.startLinkIndex + 1; at < int(supportedLinks.size()); ++at) {
            const bool lateClash =
                resolvesegment::lateLinkIs(seg.lateLinks, at, resolvesegment::LateLink::Why::ClashAfterHandMove);
            if (!lateClash &&
                !resolvesegment::lateLinkIs(seg.lateLinks, at, resolvesegment::LateLink::Why::VoteAfterQuestion)) {
                continue;
            }
            const QString lateApi = lateClash ? QStringLiteral("Clash") : QStringLiteral("Vote");
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, lateApi,
                                   lateApi.toLower() + QStringLiteral(":late:no-pause"), QStringLiteral("resolve"));
            return lateClash ? QStringLiteral("this clash can't wait for the effects before it; resolve it by hand")
                             : QStringLiteral("this vote can't be asked after the question before it; resolve it by "
                                              "hand");
        }
    }
    // The passes of one RepeatEach that only make tokens enter as one batch (CR 616.1: they are one event), so their
    // enter plans wait here and commit together once the last pass has made its tokens.
    resolvearms::TokenBatcher tokenBatcher(game, &library, &plannedEffectCopyIds);
    const auto flushDeferredTokens = [&]() { tokenBatcher.flush(steps); };
    // Ezuri's Predation's loop is one Token link (RememberTokens$ True) then one Fight link (Defined$ Imprinted &
    // Remembered) per pass. Its tokens are all created before any of them fights, and a token that dies in its fight
    // destroys after every fight (state-based actions wait for the whole spell). Plan the same links in order, but hold
    // the token-enter commits and fight steps of such a group and append them together at the end of the group:
    // CreateTokens steps, one commit for their enters, then every fight, then the lethal-token aftermath.
    QSet<int> deferTokenFightGroups;
    {
        QHash<int, QMap<int, QList<int>>> groupPasses;
        for (auto it = repeatPass.cbegin(); it != repeatPass.cend(); ++it) {
            if (it.key() < 0 || it.key() >= int(supportedLinks.size())) {
                continue;
            }
            groupPasses[it.value().first][it.value().second].append(it.key());
        }
        const auto isImprintedRememberedFight = [](const rules::ScriptAbility &candidate) {
            if (candidate.api != QLatin1String("Fight")) {
                return false;
            }
            QStringList pieces = candidate.param(QStringLiteral("Defined")).split(QStringLiteral(" & "));
            for (QString &piece : pieces) {
                piece = piece.trimmed();
            }
            pieces.sort();
            return pieces == QStringList{QStringLiteral("Imprinted"), QStringLiteral("Remembered")};
        };
        for (auto git = groupPasses.cbegin(); git != groupPasses.cend(); ++git) {
            const int group = git.key();
            if (!seg.repeatPassImprinted.contains(group) || git.value().isEmpty()) {
                continue;
            }
            bool tokenFight = true;
            for (auto pit = git.value().cbegin(); pit != git.value().cend() && tokenFight; ++pit) {
                int tokens = 0;
                int fights = 0;
                for (int index : pit.value()) {
                    const rules::ScriptAbility &one = supportedLinks.at(index);
                    if (one.api == QLatin1String("Cleanup")) {
                        continue;
                    }
                    if (one.has(QStringLiteral("ConditionCheckSVar")) || one.has(QStringLiteral("ConditionDefined"))) {
                        tokenFight = false;
                        break;
                    }
                    if (one.api == QLatin1String("Token") &&
                        one.param(QStringLiteral("RememberTokens")).trimmed() == QLatin1String("True")) {
                        ++tokens;
                    } else if (isImprintedRememberedFight(one)) {
                        ++fights;
                    } else {
                        tokenFight = false;
                        break;
                    }
                }
                tokenFight = tokenFight && tokens == 1 && fights == 1;
            }
            if (tokenFight) {
                deferTokenFightGroups.insert(group);
            }
        }
    }
    QHash<int, QList<Step>> deferredTokenFightSteps;
    QHash<int, QList<int>> deferredTokenFightTokenGroups;
    const auto flushDeferredTokenFights = [&](int group) {
        if (!deferredTokenFightSteps.contains(group)) {
            return;
        }
        for (const Step &step : deferredTokenFightSteps.take(group)) {
            steps.append(step);
        }
        const QList<int> tokenGroups = deferredTokenFightTokenGroups.take(group);
        if (!tokenGroups.isEmpty()) {
            Step aftermath{Step::Handler, {}, 0};
            aftermath.effect = effecthandlers::makeTokenFightAftermathEffect(game, library, tokenGroups);
            steps.append(aftermath);
        }
    };
    const auto onlyMakesTokens = [&](int group) {
        if (deferTokenFightGroups.contains(group)) {
            return true; // defer the enters with the fights; see flushDeferredTokenFights
        }
        for (auto it = repeatPass.cbegin(); it != repeatPass.cend(); ++it) {
            if (it.value().first == group && supportedLinks.at(it.key()).api != QLatin1String("Token")) {
                return false;
            }
        }
        return true;
    };
    // Replaces the marker link at @p marker with @p spliced, moving every index-keyed table after it. @p passOf tags
    // the spliced links with their RepeatEach pass (null: untagged, as the Repeat passes are).
    // @p keepAt: which spliced link the marker's own targets follow (the late unless puts its payments in front of the
    // link they belong to). Nothing follows a marker that is dropped.
    const auto spliceAt = [&](int marker, const QList<rules::ScriptAbility> &spliced, const QList<int> *passOf,
                              int group, int keepAt = 0) {
        const int shift = int(spliced.size()) - 1;
        const auto moved = [&](int index) { return index > marker ? index + shift : index; };
        const auto movedKey = [&](int index) { return index == marker ? marker + keepAt : moved(index); };
        const bool dropped = spliced.isEmpty();
        QHash<int, QList<Target>> newTargets;
        for (auto it = seg.linkTargets.cbegin(); it != seg.linkTargets.cend(); ++it) {
            if (!(dropped && it.key() == marker)) {
                newTargets.insert(movedKey(it.key()), it.value());
            }
        }
        QHash<int, BranchTag> newBranch;
        for (auto it = seg.branchTags.cbegin(); it != seg.branchTags.cend(); ++it) {
            if (!(dropped && it.key() == marker)) {
                newBranch.insert(moved(it.key()), it.value());
            }
        }
        QHash<int, std::pair<int, int>> newPass;
        for (auto it = seg.repeatPass.cbegin(); it != seg.repeatPass.cend(); ++it) {
            if (!(dropped && it.key() == marker)) {
                newPass.insert(moved(it.key()), it.value());
            }
        }
        const auto markerBranch = seg.branchTags.constFind(marker);
        const bool skippedBefore = seg.skippedTargetedBefore.at(marker);
        for (int i = 0; i < spliced.size(); ++i) {
            if (passOf) {
                newPass.insert(marker + i, {group, passOf->at(i)});
            }
            if (markerBranch != seg.branchTags.constEnd()) {
                newBranch.insert(marker + i, markerBranch.value()); // a marker inside a Branch arm stays in it
            }
        }
        seg.linkTargets = newTargets;
        seg.branchTags = newBranch;
        seg.repeatPass = newPass;
        resolvesegment::spliceLateLinks(seg.lateLinks, marker, shift);
        seg.supportedLinks.removeAt(marker);
        seg.linkGates.removeAt(marker);
        seg.skippedTargetedBefore.removeAt(marker);
        for (int i = 0; i < spliced.size(); ++i) {
            // As the planned chain holds it: the gate is read from linkGates.
            seg.supportedLinks.insert(marker + i, rules::LinkGate::without(spliced.at(i)));
            seg.linkGates.insert(marker + i, spliced.at(i));
            seg.skippedTargetedBefore.insert(marker + i, skippedBefore);
        }
    };
    // REPEAT-REMEMBERED-SUBJECT: during a RepeatEach pass its subject is the remembered one (Forge's
    // RepeatEachEffect adds the iteration's card or player before the pass and removes it after), so an inner link
    // that reads `Remembered` (AttachedTo, Object, ...) or `RememberedPlayerCtrl` / `IsRemembered` finds it. The
    // pass holds its own subject alone: cards an earlier link remembered are put back after it, so a single-object
    // key never sees them beside the subject. With `UseImprinted$` the subject joins the imprinted set instead and
    // `Remembered` keeps meaning the real remembered set (Forge imprints the iteration card).
    struct PassSubjectFrame
    {
        RememberedCards &remembered;
        Server_Card *subject = nullptr;
        bool subjectImprinted = false;
        QList<Server_Card *> savedCards;
        /// `Card.ChosenCard` inside a pass names that pass's card alone (the earlier ChooseCard picked several).
        QList<Server_Card *> savedChosen;
        bool chosenNarrowed = false;
        bool savedProduced = false;
        /// The remembered amount a player pass cleared (`clearSaved`), put back when the pass ends.
        std::optional<int> savedAmount;
        bool amountCleared = false;
        /// The loop had `ClearRemembered$ True`: the subject list was taken, so the pass starts from an empty memory
        /// and puts an empty one back afterwards.
        bool clearSaved = false;
        bool imprintedAdded = false;
        Server_Player *playerSubject = nullptr;
        /// t8-978: the pass is a player pass whose loop cleared the remembered set around it, so what the body
        /// remembers (the caster joining the pass player) is the pass's own and is forgotten at its end.
        [[nodiscard]] bool forgetsPassPlayers() const
        {
            return playerSubject && clearSaved;
        }
        QList<Server_Player *> savedPlayers;
        bool savedPlayersProduced = false;
        bool playerAdded = false;
        /// A player loop whose body compares against the remembered cards ("shares a card type with it"): every pass
        /// compares with the cards remembered before the first one, and what the passes remember comes back after
        /// the loop.
        bool isolatePasses = false;
        QList<Server_Card *> loopBase;
        QList<Server_Card *> held;
        void endLoop()
        {
            for (Server_Card *card : std::as_const(held)) {
                if (!remembered.cards.contains(card)) {
                    remembered.cards.append(card);
                }
            }
            held.clear();
            isolatePasses = false;
        }
        ~PassSubjectFrame()
        {
            release();
        }
        void release()
        {
            if (chosenNarrowed) {
                remembered.chosen = savedChosen;
                savedChosen.clear();
                chosenNarrowed = false;
            }
            if (subject) {
                if (subjectImprinted) {
                    if (imprintedAdded) {
                        remembered.imprinted.removeAll(subject);
                    }
                } else {
                    // What the pass itself wrote stays for the links after it; what was remembered before the pass
                    // is put back around it.
                    QList<Server_Card *> written;
                    for (Server_Card *card : std::as_const(remembered.cards)) {
                        if (card != subject && !savedCards.contains(card)) {
                            written.append(card);
                        }
                    }
                    remembered.cards = savedCards;
                    for (Server_Card *card : std::as_const(written)) {
                        if (!remembered.cards.contains(card)) {
                            remembered.cards.append(card);
                        }
                    }
                    if (remembered.cards == savedCards) {
                        // The pass itself wrote no cards. A RememberAll that found none still produced a known
                        // (empty) set: keep that knowledge for the links after the pass.
                        remembered.produced = savedProduced || remembered.producedExplicitly;
                    }
                    savedCards.clear();
                }
            }
            subject = nullptr;
            subjectImprinted = false;
            imprintedAdded = false;
            if (playerSubject) {
                if (clearSaved) {
                    remembered.players = savedPlayers;
                } else if (playerAdded) {
                    remembered.players.removeAll(playerSubject);
                }
                if (remembered.players == savedPlayers) {
                    remembered.playersProduced = savedPlayersProduced;
                }
                if (isolatePasses) {
                    for (Server_Card *card : std::as_const(remembered.cards)) {
                        if (!loopBase.contains(card)) {
                            held.append(card);
                        }
                    }
                    remembered.cards = loopBase;
                }
                if (remembered.cards == savedCards) {
                    // A RememberAll that found nothing still produced a known (empty) set: keep that knowledge.
                    remembered.produced = savedProduced || remembered.producedExplicitly;
                }
                if (amountCleared) {
                    remembered.amount = savedAmount;
                }
                savedPlayers.clear();
            }
            amountCleared = false;
            savedAmount.reset();
            playerSubject = nullptr;
            playerAdded = false;
        }
        void bind(Server_Card *card, bool imprinted)
        {
            if (!card) {
                return;
            }
            subject = card;
            subjectImprinted = imprinted;
            if (!imprinted && remembered.chosenProduced && remembered.chosen.contains(card)) {
                savedChosen = remembered.chosen;
                remembered.chosen = {card};
                chosenNarrowed = true;
            }
            if (imprinted) {
                imprintedAdded = !remembered.imprinted.contains(card);
                if (imprintedAdded) {
                    remembered.imprinted.append(card);
                }
            } else {
                savedCards = clearSaved ? QList<Server_Card *>() : remembered.cards;
                savedProduced = clearSaved ? false : remembered.produced;
                if (clearSaved) {
                    remembered.amount.reset(); // the loop cleared the remembered set, amount included
                }
                remembered.cards = {card};
                remembered.produced = true;
            }
        }
        void bindPlayer(Server_Player *player)
        {
            if (!player) {
                return;
            }
            playerSubject = player;
            savedCards = clearSaved ? QList<Server_Card *>() : remembered.cards;
            savedProduced = clearSaved ? false : remembered.produced;
            if (clearSaved) {
                savedAmount = remembered.amount;
                amountCleared = true;
                remembered.amount.reset();
            }
            savedPlayers = remembered.players;
            savedPlayersProduced = remembered.playersProduced;
            if (clearSaved) {
                // t8-978: the pass starts with itself alone remembered and forgets what it remembered at its end.
                remembered.players.clear();
            }
            playerAdded = !remembered.players.contains(player);
            if (playerAdded) {
                remembered.players.append(player);
            }
            remembered.playersProduced = true;
            // The pass starts from what the chain kept so far: `IsRemembered` reads that known set.
            remembered.produced = true;
        }
    } passFrame{remembered};
    int framedGroup = -1;
    int framedPass = -1;
    int gatedOffGroup = -1;
    // T8-384: a Cleanup that ends a Branch arm is applied once the arms are planned (see armCleanups).
    QList<rules::ScriptAbility> armCleanups;
    const auto applyCleanup = [&](const rules::ScriptAbility &cleanup) {
        // T8-675: a spell has no stored memory, so what nothing remembered is known to be empty (Whirlpool Whelm).
        if (cleanup.param(QStringLiteral("EmptyRemembered")) == QLatin1String("True") && !sourcePermanent &&
            !remembered.produced) {
            remembered.cleared = true;
        }
        if (cleanup.param(QStringLiteral("ClearRemembered")).trimmed() == QLatin1String("True")) {
            remembered.cleared = true;
            remembered.cards.clear();
            remembered.lkiFacts.clear();
            remembered.amount.reset();
            remembered.produced = false;
            remembered.producedExplicitly = false;
            remembered.pendingTokenGroups.clear();
            remembered.predictedTokenSources.clear();
            remembered.highestDiscarded = -1;
            // EFFECT-REMEMBERS-WHAT-IT-MOVED: a clash's remembered clasher is forgotten too.
            remembered.players.clear();
            remembered.playersProduced = false;
            remembered.damageSkipped = false;
        }
        if (cleanup.param(QStringLiteral("ClearNamedCard")).trimmed() == QLatin1String("True") && sourcePermanent &&
            sourcePermanent->getZone() && sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            // The name a permanent chose ends with the resolve: forget it (and its annotation line) for the next one.
            Step step{Step::Handler, {}, 0};
            step.effect = effecthandlers::makeClearNameEffect(sourcePermanent);
            steps.append(step);
            ++supportedEffects;
        }
        if (cleanup.param(QStringLiteral("ClearImprinted")).trimmed() == QLatin1String("True")) {
            // The source permanent keeps what earlier activations imprinted (and this resolve's dig adds more
            // when the plan runs), so a clear drops those too: a later activation must not offer them again.
            QList<Server_Card *> forgetImprint = remembered.imprinted;
            const bool holdsImprints = sourcePermanent && sourcePermanent->getZone() &&
                                       sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
            if (holdsImprints) {
                for (Server_Card *each : sourcePermanent->getImprintedCards()) {
                    if (!forgetImprint.contains(each)) {
                        forgetImprint.append(each);
                    }
                }
            }
            if (holdsImprints && !forgetImprint.isEmpty()) {
                Step step{Step::Handler, {}, 0};
                step.effect = effecthandlers::makeImprintEffect(sourcePermanent, forgetImprint, false,
                                                                effecthandlers::RememberMode::Remove);
                steps.append(step);
                ++supportedEffects;
            }
            remembered.imprinted.clear(); // RP1: a Repeat pass that starts clean
            remembered.imprintedProduced = false;
        }
    };
    const auto flushArmCleanups = [&]() {
        const QList<rules::ScriptAbility> pending = armCleanups;
        armCleanups.clear();
        for (const rules::ScriptAbility &each : pending) {
            applyCleanup(each);
        }
    };
    // T8-816: library cards a Branch arm takes. Both arms are planned, but only one runs, so one arm's move must not
    // hide the card from the other; the cards count as moved for the links after the arms.
    QSet<const Server_Card *> armMovedFromLibrary;
    for (int linkIndex = seg.startLinkIndex; linkIndex < supportedLinks.size(); ++linkIndex) {
        if (!armMovedFromLibrary.isEmpty() && !branchTags.contains(linkIndex)) {
            remembered.movedFromLibrary.unite(armMovedFromLibrary);
            armMovedFromLibrary.clear();
        }
        {
            const auto passNow = repeatPass.constFind(linkIndex);
            const int groupNow = passNow == repeatPass.constEnd() ? -1 : passNow->first;
            const int passNowIndex = passNow == repeatPass.constEnd() ? -1 : passNow->second;
            if (groupNow != framedGroup || passNowIndex != framedPass) {
                passFrame.release();
                if (groupNow != framedGroup) {
                    passFrame.endLoop();
                    const bool loopStarts =
                        groupNow >= 0 &&
                        (linkIndex == 0 || repeatPass.value(linkIndex - 1, {-1, -1}).first != groupNow);
                    if (loopStarts && seg.repeatLoopGates.contains(groupNow)) {
                        const QString gate =
                            linkgate::measureNow({seg.repeatLoopGates.value(groupNow)}, 0, handlerContext);
                        if (gate == linkgate::skip()) {
                            gatedOffGroup = groupNow;
                        } else if (!gate.isEmpty()) {
                            return gate;
                        }
                    }
                    if (groupNow >= 0 && !seg.repeatPassPlayers.value(groupNow).isEmpty()) {
                        static const QRegularExpression compares(QStringLiteral("shares\\w*With Remembered"));
                        for (auto it = repeatPass.cbegin(); it != repeatPass.cend(); ++it) {
                            if (it->first != groupNow) {
                                continue;
                            }
                            for (const auto &pair : supportedLinks.at(it.key()).params) {
                                passFrame.isolatePasses = passFrame.isolatePasses || pair.second.contains(compares);
                            }
                        }
                        passFrame.loopBase = remembered.cards;
                    }
                }
                framedGroup = groupNow;
                framedPass = passNowIndex;
                // t8-980: a count left to the pass (the greatest commander mana value of the remembered player's own
                // cards) reads who owns each permanent, which the plan only fills in when asked.
                handlerContext.resolveCardOwners = groupNow >= 0 && !seg.repeatPassPlayers.value(groupNow).isEmpty();
                if (groupNow >= 0) {
                    passFrame.clearSaved = seg.repeatPassClear.contains(groupNow);
                    passFrame.bind(seg.repeatPassCards.value(groupNow).value(passNowIndex, nullptr),
                                   seg.repeatPassImprinted.contains(groupNow));
                    passFrame.bindPlayer(seg.repeatPassPlayers.value(groupNow).value(passNowIndex, nullptr));
                }
            }
        }
        if (gatedOffGroup >= 0 && repeatPass.value(linkIndex, {-1, -1}).first == gatedOffGroup) {
            ++supportedEffects; // CONDITION-GATE: the loop's condition failed, so no pass does anything
            continue;
        }
        // A move of a whole hand picks its cards while it is planned: a card an earlier step of this plan makes or
        // seeks into the hand isn't there yet and would stay behind.
        if (const rules::ScriptAbility &sweep = supportedLinks.at(linkIndex);
            sweep.api == QLatin1String("ChangeZoneAll") &&
            sweep.param(QStringLiteral("Origin")).contains(QLatin1String("Hand"))) {
            for (int earlier = seg.startLinkIndex; earlier < linkIndex; ++earlier) {
                const QString &added = supportedLinks.at(earlier).api;
                if (added == QLatin1String("Seek") || added == QLatin1String("MakeCard")) {
                    const QString why = QStringLiteral("a card added to the hand by this effect must move with the "
                                                       "rest of the hand; resolve it by hand");
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, sweep.api, why,
                                           QStringLiteral("resolve"));
                    return why;
                }
            }
        }
        const bool lateClash =
            resolvesegment::lateLinkIs(seg.lateLinks, linkIndex, resolvesegment::LateLink::Why::ClashAfterHandMove);
        if (lateClash ||
            resolvesegment::lateLinkIs(seg.lateLinks, linkIndex, resolvesegment::LateLink::Why::VoteAfterQuestion)) {
            // t8-995b: a vote that follows a link asking at resolve time. The links before it run first (their
            // questions come first, CR 608.2c) and the vote is expanded, and asked, when the resolve carries on here.
            // Where the plan can't stop, asking it now would put it ahead of the earlier question: refused.
            // #4403: a clash after a link that moves cards out of a hand waits the same way, for the library it
            // reveals. Whether it can wait depends on the script alone, never on the cards in the hand.
            const QString lateApi = lateClash ? QStringLiteral("Clash") : QStringLiteral("Vote");
            if (!steps.isEmpty()) {
                if (!allowPause) {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, lateApi,
                                           lateApi.toLower() + QStringLiteral(":late:no-pause"),
                                           QStringLiteral("resolve"));
                    if (lateClash) {
                        return QStringLiteral("this clash can't wait for the effects before it; resolve it by hand");
                    }
                    return QStringLiteral("this vote can't be asked after the question before it; resolve it by hand");
                }
                pausedAtLink = linkIndex;
                pauseApiName = lateApi;
                break;
            }
            rules::ScriptAbility lateLink = supportedLinks.at(linkIndex);
            if (!lateClash) {
                // #4412: the vote's SubAbility$ links already sit in the chain after it; only its branches and
                // VoteSubAbility$ are expanded here.
                lateLink.params.removeIf([](const auto &pair) { return pair.first == QLatin1String("SubAbility"); });
            }
            // review-G6-L2: a die the vote's choice rolls is a new die, numbered after the ones already planned.
            linkexpand::ExpansionState lateState = linkexpand::resumeLate(
                seg, prompts, ges, remembered, handlerContext.plannedPlayerCounters(caster, QStringLiteral("energy")));
            linkexpand::expandLink(lateState, lateLink, 0);
            linkexpand::commitLate(seg, lateState); // the votes are answers this segment used
            if (lateState.halted) {
                return prompts.refusal; // a question is open (needed is set), or the vote can't be worked out
            }
            if (!lateState.branchTags.isEmpty() || !lateState.unlessSubRanges.isEmpty() ||
                !lateState.repeatPass.isEmpty()) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, lateApi,
                                       lateApi.toLower() + QStringLiteral(":late:tables"), QStringLiteral("resolve"));
                if (lateClash) {
                    return QStringLiteral("this clash can't be planned after the effects before it; resolve it by "
                                          "hand");
                }
                return QStringLiteral("this vote can't be planned after the question before it; resolve it by hand");
            }
            choiceResolvedToNoOp = choiceResolvedToNoOp || lateState.choiceResolvedToNoOp;
            spliceAt(linkIndex, lateState.chain, nullptr, 0, qMax(0, int(lateState.chain.size()) - 1));
            resolvesegment::addLateLinks(seg.lateLinks, lateState.lateLinks, linkIndex);
            --linkIndex;
            continue;
        }
        if (resolvesegment::isLateUnless(resolvesegment::lateLinkAt(seg.lateLinks, linkIndex))) {
            // t8-796a: an UnlessCost$ that reads the number an earlier ChooseNumber link picked. That link is planned
            // by now, so the number is known: the one link is expanded again with it, and what that makes (the
            // payments, then the link without its unless, or nothing when the payer's answer drops the effect)
            // replaces the marker. The questions are asked here, in plan order, and a replan with the answers
            // reaches the same ones.
            const rules::ScriptAbility lateLink = supportedLinks.at(linkIndex);
            linkexpand::ExpansionState lateState = linkexpand::resumeLate(
                seg, prompts, ges, remembered, handlerContext.plannedPlayerCounters(caster, QStringLiteral("energy")));
            lateState.lateUnlessAllowed = false;
            lateState.noFollowSubs = true;
            if (rules::UnlessSpec::parse(lateLink, &lateState.expandedSvars).payer ==
                rules::UnlessSpec::Payer::Targeted) {
                QList<Target> found = linkTargets.value(linkIndex);
                if (found.isEmpty() && !lateLink.has(QStringLiteral("ValidTgts"))) {
                    found = latestTargets;
                }
                if (found.size() == 1) {
                    const Target &paidFor = found.first();
                    lateState.lateTargetedPayer =
                        paidFor.card ? paidFor.controller : (paidFor.player ? paidFor.player : paidFor.controller);
                    if (!lateState.lateTargetedPayer) {
                        return QStringLiteral("can't tell who may pay for this effect; resolve it by hand");
                    }
                    lateState.lateTargetedTargetCard = paidFor.card;
                    lateState.lateTargetedTargetController = paidFor.controller;
                    lateState.lateTargetedTargetPlayer = paidFor.player;
                } else if (found.size() > 1) {
                    return QStringLiteral("each target's controller may pay for this effect; resolve it by hand");
                }
            }
            linkexpand::expandLink(lateState, lateLink, 0);
            linkexpand::commitLate(seg, lateState);
            if (lateState.halted) {
                return prompts.refusal; // a question is open (needed is set), or the amount can't be worked out
            }
            for (const auto &payment : std::as_const(lateState.unlessPayments)) {
                Step payStep{Step::Handler, {}, 0};
                payStep.effect = std::make_shared<UnlessPaymentEffect>(payment.first, payment.second);
                steps.append(payStep);
            }
            choiceResolvedToNoOp = choiceResolvedToNoOp || lateState.choiceResolvedToNoOp;
            remembered.damageSkipped = remembered.damageSkipped || lateState.unlessRememberDamaged;
            spliceAt(linkIndex, lateState.chain, nullptr, 0, qMax(0, int(lateState.chain.size()) - 1));
            resolvesegment::addLateLinks(seg.lateLinks, lateState.lateLinks, linkIndex);
            --linkIndex; // the loop's ++ lands on the first spliced link (or on what followed a dropped marker)
            continue;
        }
        if (supportedLinks.at(linkIndex).api == QLatin1String("Repeat")) {
            laterepeat::Context repeatContext{seg,
                                              game,
                                              card,
                                              caster,
                                              handlerContext,
                                              steps,
                                              remembered,
                                              prompts,
                                              ges,
                                              allowPause,
                                              choiceResolvedToNoOp,
                                              optionalRepeatSeen,
                                              repeatLimitHit,
                                              pausedAtLink,
                                              pauseApiName,
                                              ask,
                                              [&](int marker, const QList<rules::ScriptAbility> &spliced,
                                                  const QList<int> *passOf,
                                                  int group) { spliceAt(marker, spliced, passOf, group); },
                                              [&](Server_Player *payer, rules::ManaPool spend) {
                                                  Step payStep{Step::Handler, {}, 0};
                                                  payStep.effect = std::make_shared<UnlessPaymentEffect>(payer, spend);
                                                  steps.append(payStep);
                                              }};
            bool paused = false;
            if (const std::optional<QString> refusal = laterepeat::planMarker(repeatContext, linkIndex, &paused)) {
                return *refusal;
            }
            if (paused) {
                break;
            }
            --linkIndex; // the loop's ++ lands on the first spliced link (or on what followed a dropped marker)
            continue;
        }
        if (supportedLinks.at(linkIndex).api == QLatin1String("RepeatEach") &&
            (rules::RepeatEachPlan::parse(supportedLinks.at(linkIndex), face.svars).fromNoted ||
             rules::RepeatEachPlan::parse(supportedLinks.at(linkIndex), face.svars).fromImprintedOwners)) {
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
                    break;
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
                named =
                    effectsupport::inTurnOrderFrom(game, named, caster, plan.startingWith == QLatin1String("Opponent"));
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
            --linkIndex; // the loop's ++ lands on the first spliced link (or on what followed an empty marker)
            continue;
        }
        if (supportedLinks.at(linkIndex).api == QLatin1String("RepeatEach")) {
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
                break;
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
                blocker =
                    remembered.chosenProduced ? QString() : QStringLiteral("repeat:RepeatEach.chosen-no-producer");
            } else {
                // VOTE-COUNTS: a card vote that kept every voted card was expanded away before this marker, so the
                // links before it hold no producer; its counts say the cards were remembered, and they stay where
                // they were voted for (the vote reads the battlefield or a graveyard, and nothing has run yet).
                const bool votedCards = plan.amountFromVotes && remembered.votedAll;
                blocker =
                    !remembered.pendingTokenGroups.isEmpty() ? QStringLiteral("repeat:RepeatEach.remembered-tokens")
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
                    const bool tappedOnTable =
                        plan.cardStats && each->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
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
                spec.text =
                    QStringLiteral("Choose the order to repeat the effect for these cards (first happens first)");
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
                        break; // the draw was shown and nobody answered: run the steps planned up to here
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
                    const rules::CardFacts facts =
                        factsOf(library, each, each->getZone()->getPlayer() == caster, false);
                    if (!facts.typesKnown) {
                        return refuseRepeat(
                            QStringLiteral("repeat:RepeatEach.types-unknown"),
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
                    break;
                }
                spliceAt(linkIndex, typeSpliced, &typePassOf, group);
                --linkIndex;
                continue;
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
                    const rules::CardFacts facts =
                        factsOf(library, each, each->getZone()->getPlayer() == caster, false);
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
                const rules::CardFacts eachFacts =
                    factsOf(library, each, each->getZone()->getPlayer() == caster, false);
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
                        spec.text = pickLink.param(QStringLiteral("ChoiceTitle"), QStringLiteral("Choose a player"));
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
                    break;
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
                if (!unless.isSupported() || !unless.hasPart || unless.hasMana || unless.variable ||
                    !unless.xText.isEmpty() || !unless.perCounter.isEmpty() || unless.mandatory || unless.stopsChain ||
                    unless.resolveSubs != rules::UnlessSpec::SubsRun::Always ||
                    (unless.payer != rules::UnlessSpec::Payer::You &&
                     unless.payer != rules::UnlessSpec::Payer::Triggering)) {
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
                    const TriggerEventRecord *offerEvent =
                        card->isOfferedTrigger() ? &card->getOfferedEvent() : nullptr;
                    const QString costText = unless.partText();
                    if (unlessPartPayable(unless, library, payer, caster, sourcePermanent, offerEvent)) {
                        PromptSpec spec;
                        spec.kind = PromptSpec::UnlessPay;
                        spec.responderId = payer->getPlayerId();
                        spec.text =
                            unless.switched
                                ? QStringLiteral("Pay %1 to get the effect of %2?").arg(costText, nameOf(card))
                                : QStringLiteral("Pay %1, or the effect of %2 happens?").arg(costText, nameOf(card));
                        // Name the pass's card, but only to the player who holds it: it may be in a hidden zone.
                        const Server_Card *about = passCards.value(passOf.at(at), nullptr);
                        if (about && about->getZone()->getPlayer() == payer) {
                            spec.text += QStringLiteral(" (for %1)").arg(nameOf(about));
                            spec.hidesAmounts = spec.hidesAmounts || !effectsupport::isPublicCard(about);
                        }
                        spec.options = {{QStringLiteral("pay"), QStringLiteral("Pay %1").arg(costText)},
                                        {QStringLiteral("decline"), QStringLiteral("Don't pay")}};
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
                replacement.append(runs ? rules::UnlessSpec::stripped(withUnless)
                                        : rules::ScriptAbility::parse(QStringLiteral("DB$ Nothing")));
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
                break;
            }
            spliceAt(linkIndex, spliced, &passOf, group);
            --linkIndex; // the loop's ++ lands on the first spliced link (or on what followed an empty marker)
            continue;
        }
        const int currentPassGroup = repeatPass.contains(linkIndex) ? repeatPass.value(linkIndex).first : -1;
        if (tokenBatcher.group() >= 0 && tokenBatcher.group() != currentPassGroup) {
            flushDeferredTokens();
        }
        flushGuard();
        if (!deferTokenFightGroups.isEmpty()) {
            QList<int> finishedGroups;
            for (auto it = deferredTokenFightSteps.cbegin(); it != deferredTokenFightSteps.cend(); ++it) {
                if (it.key() != currentPassGroup) {
                    finishedGroups.append(it.key());
                }
            }
            for (int group : finishedGroups) {
                flushDeferredTokenFights(group);
            }
        }
        linkStarts.append(int(steps.size()));
        {
            const auto tagIt = branchTags.constFind(linkIndex);
            const int group = tagIt == branchTags.constEnd() ? -1 : tagIt->group;
            if (armGroup != -1 && group != armGroup) {
                restoreArmState(); // after the Branch: planned as before it (what follows is neutral)
                hiddenFrom = hiddenTo = -1;
                armGroup = -1;
                flushArmCleanups();
            }
            if (group != -1) {
                if (armGroup != group) {
                    armGroup = group;
                    armSnapshot = ArmSnapshot{leaving,
                                              exiledFromGrave,
                                              plannedDamage,
                                              plannedMaxSingle,
                                              milledSoFar,
                                              plannedDrawn,
                                              plannedDiscarded,
                                              tokensPlanned,
                                              plannedTokenFacts,
                                              remembered.pendingTokenGroups,
                                              plannedEffectCopyIds,
                                              remembered.pendingImprintGroups,
                                              tokenImprintPending,
                                              libraryShuffled,
                                              chainUse,
                                              armContext.dyingExile};
                    armIsTrue = tagIt->trueArm;
                    armTrueStart = int(steps.size());
                } else if (armIsTrue && !tagIt->trueArm) {
                    restoreArmState(); // the false arm starts from the board as the Branch found it
                    hiddenFrom = armTrueStart;
                    hiddenTo = int(steps.size());
                    armIsTrue = false;
                }
            }
        }
        if (fizzled) {
            break; // every target was illegal: the spell does nothing
        }
        if (!definedRefusal.isEmpty()) {
            return definedRefusal;
        }
        const rules::ScriptAbility &link = supportedLinks.at(linkIndex);
        const QString api = link.api;
        lastPlannedApi = api;
        // #1933: AttachedTo, CloneTarget and Object name one card. A pass frames its subject beside the real
        // remembered set (`UseImprinted$`) or the source's imprinted cards, so one of them may see several: refuse
        // instead of acting on all of them.
        if (repeatPass.contains(linkIndex)) {
            const auto uniqueCount = [](const QList<Server_Card *> &cards) {
                QSet<const Server_Card *> unique;
                for (const Server_Card *each : cards) {
                    unique.insert(each);
                }
                return int(unique.size());
            };
            for (const auto &[key, value] : link.params) {
                if (key != QLatin1String("AttachedTo") && key != QLatin1String("CloneTarget") &&
                    key != QLatin1String("Object")) {
                    continue;
                }
                const rules::DefinedSpec spec = rules::DefinedSpec::parse(value);
                int named = -1;
                if (spec.kind == rules::DefinedSpec::Remembered) {
                    named = uniqueCount(remembered.cards);
                } else if (spec.kind == rules::DefinedSpec::Imprinted) {
                    QList<Server_Card *> cards = remembered.imprinted;
                    if (sourcePermanent) {
                        for (Server_Card *each : sourcePermanent->getImprintedCards()) {
                            if (!cards.contains(each)) {
                                cards.append(each);
                            }
                        }
                    }
                    named = uniqueCount(cards);
                }
                if (named > 1) {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, link.api,
                                           QStringLiteral("%1:%2").arg(key, value), QStringLiteral("resolve"));
                    return QStringLiteral("this names more than one card for %1; resolve it by hand").arg(key);
                }
            }
        }
        const int stepsBeforeLink = int(steps.size());
        if (!steps.isEmpty()) {
            for (const Step &s : steps) {
                if (s.kind != Step::Draw) {
                    nonDrawStepPlanned = true;
                }
                if (s.kind != Step::Life) {
                    nonLifeStepPlanned = true;
                }
                if (nonDrawStepPlanned && nonLifeStepPlanned) {
                    break;
                }
            }
        }
        const bool isNoOpLink = api == QLatin1String("Nothing") || api == QLatin1String("DamageResolve") ||
                                api == QLatin1String("Cleanup") || link.isSpellSelfExile();
        // A count of remembered cards in a zone is wrong while an earlier link's move of them is only planned. The
        // planning board follows permanents that leave, nothing else.
        handlerContext.rememberedMoved = false;
        if (!steps.isEmpty()) {
            bool moves = false;
            for (int earlier = seg.startLinkIndex; earlier < linkIndex; ++earlier) {
                moves = moves || rules::linkfacts::movesCardsOffBoard(supportedLinks.at(earlier));
            }
            for (const Server_Card *each : std::as_const(remembered.cards)) {
                handlerContext.rememberedMoved =
                    handlerContext.rememberedMoved ||
                    (moves && each &&
                     (!each->getZone() || each->getZone()->getName() != QLatin1String(ZoneNames::TABLE) ||
                      leaving.contains(each)));
            }
        }
        // t8-1007: the first arm link of a pausable Branch (branchPausable) behind an earlier link of this segment that
        // changes what the Branch counts. Planned now it would read the count from before that link (a silent wrong
        // arm, #3941), so the plan pauses here; where it can't (no pausing allowed, a repeat pass, a no-op link), the
        // Branch stays manual with the old reason.
        QString branchArmWrittenBy;
        if (!steps.isEmpty() && link.has(rules::BranchPlan::sideKey()) && !branchTags.contains(linkIndex)) {
            bool armsBefore = false;
            rules::linkfacts::Writes written;
            QString firstWriter;
            for (int earlier = seg.startLinkIndex; earlier < linkIndex; ++earlier) {
                const rules::ScriptAbility &before = supportedLinks.at(earlier);
                armsBefore = armsBefore || (before.has(rules::BranchPlan::sideKey()) && !branchTags.contains(earlier));
                if (firstWriter.isEmpty() && !rules::linkfacts::Writes::isNeutral(before.api)) {
                    firstWriter = before.api;
                }
                written.add(before);
            }
            if (!armsBefore && written.any) {
                rules::ScriptAbility probe = rules::ScriptAbility::parse(QStringLiteral("DB$ Branch"));
                probe.params.append({QStringLiteral("BranchConditionSVar"),
                                     link.param(QStringLiteral("ConditionCheckSVar")).trimmed()});
                // liveSvars, not face.svars: a value an earlier link stored (ExcessSVar$, StoreSVar$) is worked out
                // when that link is planned, so it already holds the result (the excess of the planned damage) and no
                // step changes it. The card's own SVars don't name it, so it would read as unknown.
                if (rules::linkfacts::conflicts(rules::linkfacts::branchReads(probe, liveSvars), written)) {
                    branchArmWrittenBy = firstWriter.isEmpty() ? QStringLiteral("effect") : firstWriter;
                }
            }
            if (!branchArmWrittenBy.isEmpty() && (!allowPause || isNoOpLink || seg.repeatPass.contains(linkIndex))) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, api,
                                       QStringLiteral("branch:after-") + branchArmWrittenBy.toLower(),
                                       QStringLiteral("resolve"));
                return QStringLiteral("this condition depends on what %1 did first (branch:after-%2); resolve it by "
                                      "hand")
                    .arg(branchArmWrittenBy, branchArmWrittenBy.toLower());
            }
        }
        // Asked at plan time, the question would name a card no step has shown yet.
        if (!steps.isEmpty() && !allowPause && !isNoOpLink && rules::asksExiledCardMove(link)) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, api,
                                   QStringLiteral("repeat:ask-no-pause"), QStringLiteral("resolve"));
            return QStringLiteral("you may only choose this once the card is shown, and the server can't stop here to "
                                  "ask; resolve it by hand");
        }
        if (!steps.isEmpty() && allowPause && !isNoOpLink) {
            const QString definedParam = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
            const bool targetedLink = link.has(QStringLiteral("ValidTgts"));
            const bool hasGate = link.has(QStringLiteral("ConditionCheckSVar")) ||
                                 link.has(QStringLiteral("OrOtherConditionSVarCompare")) ||
                                 rules::LinkGate::parse(linkGates.at(linkIndex)).present;
            bool shouldPause = false;
            if (api == QLatin1String("Scry") || api == QLatin1String("Surveil")) {
                shouldPause = hasGate || !handChangedBy.isEmpty() || !boardChangedBy.isEmpty() ||
                              !milledSoFar.isEmpty() || nonLifeStepPlanned;
            } else if (api == QLatin1String("GenericChoice")) {
                // REVEAL-THEN-CHOICE: the choosers are asked once the reveal before this link has run.
                shouldPause = true;
            } else if (api == QLatin1String("Connive") && link.has(QStringLiteral("ConniveStage"))) {
                shouldPause =
                    true; // CY3: the discard half of a connive whose draw was replaced, asked on the live hand
            } else if (api == QLatin1String("SetState") && link.has(QStringLiteral("TurnUpStage"))) {
                shouldPause = true; // the revealed card is shown before the caster is asked to turn it up
            } else if ((api == QLatin1String("Discard") || api == QLatin1String("Sacrifice")) &&
                       rules::pausedPick(link, &face.svars)) {
                if (api == QLatin1String("Discard")) {
                    shouldPause = handChangedByOther || !boardChangedBy.isEmpty() || hasGate || nonDrawStepPlanned;
                } else {
                    shouldPause = true;
                }
                if (shouldPause && !targetedLink && !hasGate) {
                    // Temporarily inspect players using the latest target context if this link has no targets of its
                    // own.
                    const QList<Target> savedParent = parentTargets;
                    Server_Player *savedCtrl = targetedController;
                    Server_Player *savedOwn = targetedOwner;
                    if (!link.has(QStringLiteral("ValidTgts"))) {
                        parentTargets = latestTargets;
                    }
                    const QString prevRefusal = definedRefusal;
                    const QList<Server_Player *> preview = definedPlayers(definedParam);
                    if (definedRefusal == prevRefusal && preview.isEmpty()) {
                        shouldPause = false;
                        parentTargets = savedParent;
                        targetedController = savedCtrl;
                        targetedOwner = savedOwn;
                        ++supportedEffects;
                        continue;
                    } else {
                        definedRefusal = prevRefusal;
                    }
                    parentTargets = savedParent;
                    targetedController = savedCtrl;
                    targetedOwner = savedOwn;
                }
            }
            // t8-1007: the first link of a Branch's arms, behind an earlier link of this segment that changes what the
            // Branch counts (branchPausable): planned in the resumed segment, so each arm's gate reads the live board.
            // The refusal above this block covers the case where the pause isn't taken.
            shouldPause = shouldPause || !branchArmWrittenBy.isEmpty();
            shouldPause = shouldPause || rules::asksExiledCardMove(link); // ask once the card is shown
            if (api == QLatin1String("WinsGame") && hasGate) {
                // C1-5: "draw seven, then if your library has no cards in it, you win": the gate is read after the
                // earlier steps ran, so the concede question is only planned (and asked) when the game really ends.
                shouldPause = true;
            }
            // P1a: a gate on the chain's own target behind an earlier move can't be read when the paused link is
            // reached (the target has left: CR 608.2h). The earlier links are only planned here, so the target is still
            // as it was: measure the gate now, skip the link if it fails, and save the link without its gate otherwise.
            // Only the first segment does this; a resumed one reads the board after earlier links ran and keeps
            // refusing.
            if (!shouldPause && !seg.repeatPass.contains(linkIndex) &&
                (!remembered.pendingTokenGroups.isEmpty() || tokenImprintPending ||
                 !remembered.pendingImprintGroups.isEmpty()) &&
                readsPendingTokenMemory(linkGates.at(linkIndex),
                                        tokenImprintPending || !remembered.pendingImprintGroups.isEmpty())) {
                // The tokens an earlier Token link of this chain makes exist only once its steps run, so this link
                // is planned in the resumed segment, on the real board (the remembered list then holds them).
                shouldPause = true;
            }
            if (!shouldPause && handlerContext.rememberedMoved && !seg.repeatPass.contains(linkIndex) &&
                rules::linkfacts::countsRememberedInZone(link, *handlerContext.svars)) {
                // Planned in the resumed segment, once the remembered cards are where the earlier link puts them.
                shouldPause = true;
            }
            if (!shouldPause && !seg.repeatPass.contains(linkIndex) && libraryShuffled && linkTouchesLibrary(link) &&
                !linkMovesOwnSpell(link)) {
                // T8-480: an earlier link of this chain shuffles a library and this link reads one, so it is planned
                // in the resumed segment, on the library the shuffle leaves.
                shouldPause = true;
            }
            if (!shouldPause && !seg.repeatPass.contains(linkIndex) && linkSweepsGraveyard(link)) {
                // #2790: the cards an earlier link mills are in the graveyard only once it has run.
                for (int earlier = seg.startLinkIndex; earlier < linkIndex; ++earlier) {
                    shouldPause = shouldPause || supportedLinks.at(earlier).api == QLatin1String("Mill");
                }
            }
            if (!shouldPause && !seg.repeatPass.contains(linkIndex) && linkSweepsHand(link)) {
                // The cards an earlier link bounces are in a hand only once it has run.
                for (int earlier = seg.startLinkIndex; earlier < linkIndex; ++earlier) {
                    shouldPause = shouldPause || linkFillsHand(supportedLinks.at(earlier));
                }
            }
            if (!shouldPause && !seg.repeatPass.contains(linkIndex) && readsCardDamageSource(link)) {
                // CARD-REF-DAMAGE-SOURCE: the card dealing the damage, and its power, are read once the earlier links
                // have run (a dig puts it onto the battlefield). Choosing a card moves and changes nothing.
                for (int earlier = seg.startLinkIndex; earlier < linkIndex; ++earlier) {
                    const QString &before = supportedLinks.at(earlier).api;
                    shouldPause =
                        shouldPause || (before != QLatin1String("ChooseCard") && before != QLatin1String("Cleanup"));
                }
            }
            if (shouldPause && !seg.isResume && !targetedLink) {
                const rules::LinkGate pauseGate = rules::LinkGate::parse(linkGates.at(linkIndex));
                if (pauseGate.present && !pauseGate.onBattlefield && !pauseGate.parentTarget &&
                    pauseGate.defined.kind == rules::DefinedSpec::Kind::Targeted) {
                    const QString now = linkgate::check(linkGates, linkIndex, handlerContext);
                    if (now == linkgate::skip()) {
                        // The gate fails as measured now: skip the link here. Never leave it to the reach-time check,
                        // which would read the target after the earlier move (CR 608.2h).
                        ++supportedEffects;
                        continue;
                    } else if (!now.isEmpty()) {
                        return now;
                    } else {
                        gateMeasuredAtPause = true;
                    }
                }
            }
            if (shouldPause) {
                pausedAtLink = linkIndex;
                pauseApiName = api;
                break;
            }
        }
        if (linkShufflesLibrary(link)) {
            libraryShuffled = true; // a later link reading a library is planned after this shuffle runs
        }
        if (!link.has(QStringLiteral("ValidTgts"))) {
            parentTargets = latestTargets; // an untargeted link's parent is the latest targeted link
            // "Choose up to one target ... create a token that's a copy of it" with no target chosen: nothing to copy.
            // A chain that never targets anything still reaches the handler, which refuses it.
            const bool copiesEarlierTarget =
                (api == QLatin1String("CopyPermanent") || api == QLatin1String("Clone")) &&
                link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Targeted");
            if (copiesEarlierTarget && parentTargets.isEmpty() && chainTargets.isEmpty() &&
                std::any_of(supportedLinks.cbegin(), supportedLinks.cbegin() + linkIndex,
                            [](const rules::ScriptAbility &each) { return each.has(QStringLiteral("ValidTgts")); })) {
                choiceResolvedToNoOp = true;
                continue;
            }
            // "Exile up to one target ... return that card": with no target chosen, the delayed trigger has no card
            // or owner to carry and is not set up.
            const QString delayedRemember = link.param(QStringLiteral("RememberObjects"));
            const bool delayedNeedsTarget =
                api == QLatin1String("DelayedTrigger") &&
                (delayedRemember.contains(QLatin1String("Targeted")) ||
                 delayedRemember.contains(QLatin1String("Remembered")) ||
                 delayedRemember.contains(QLatin1String("ParentTarget")) ||
                 link.param(QStringLiteral("ValidPlayer")).contains(QLatin1String("IsTriggerRemembered")));
            if (delayedNeedsTarget && parentTargets.isEmpty() && chainTargets.isEmpty() &&
                std::any_of(supportedLinks.cbegin(), supportedLinks.cbegin() + linkIndex,
                            [](const rules::ScriptAbility &each) { return each.has(QStringLiteral("ValidTgts")); })) {
                choiceResolvedToNoOp = true;
                continue;
            }
        }
        if (link.has(QStringLiteral("ValidTgts"))) {
            // TGT-LINKS: this link acts on its own targets; one with none left does nothing.
            allTargets = linkTargets.value(linkIndex);
            parentTargets = latestTargets;
            latestTargets = allTargets;
            target = allTargets.isEmpty() ? Target() : allTargets.first();
            // #2449: only a targeted card has a controller (Forge TargetedController); a targeted player is not
            // its own. `ControlledBy TargetedController` reads the player in boardFor (#1694).
            targetedController = allTargets.size() == 1 ? target.controller : nullptr;
            handlerContext.targetedController = targetedController;
            // The owner is read now, before an earlier link moves the card (a permanent shuffled into its owner's
            // library).
            targetedOwner = nullptr;
            if (allTargets.size() == 1 && target.card && target.controller) {
                Server_Player *owner = nullptr;
                if (findOwner(game, target.card, target.controller, owner).isEmpty()) {
                    targetedOwner = owner;
                }
            }
            handlerContext.targetedOwner = targetedOwner;
            handlerContext.targetPlayer = target.player;
            handlerContext.targetCard = target.card;
            handlerContext.targetController = target.controller;
            handlerContext.targetZone = target.zone;
            handlerContext.targets.clear();
            for (const Target &each : allTargets) {
                handlerContext.targets.append({each.player, each.card, each.controller});
                // DEFINED-TARGETED: a spell's target choices add up across its links (Forge getAllTargetChoices);
                // one object counts once.
                bool seen = false;
                for (const Target &have : std::as_const(chainTargets)) {
                    seen = seen || (each.card ? have.card == each.card : (each.player && have.player == each.player));
                }
                if (!seen) {
                    chainTargets.append(each);
                }
            }
            // "This and up to one target": with no target chosen, the link still acts on its own permanent. Not when
            // every target the resolve had became illegal or left (CR 608.2b), nor when a paid unless cost emptied the
            // link. Any vanished target counts here, unlike vanishedCoversShortfall (a shortfall against a minimum):
            // this link names no targets of its own, so a vanished one means it must not act alone.
            const bool resolveHasTargets = std::any_of(linkTargets.cbegin(), linkTargets.cend(),
                                                       [](const QList<Target> &each) { return !each.isEmpty(); });
            const bool actsWithoutTargets =
                namesItselfBesideTargets(link) && !link.has(QStringLiteral("UnlessCost")) &&
                (resolveHasTargets || (droppedTargets.isEmpty() && card->getVanishedTargets() == 0));
            if (allTargets.isEmpty() && !actsWithoutTargets) {
                choiceResolvedToNoOp = true; // an amount that worked out to no targets: a resolution that does nothing
                // A Manifest that remembers its cards with no target player remembers nothing: the set is known
                // (empty), so a later `Remembered$Amount` link reads 0 instead of an unknown amount.
                if (api == QLatin1String("Manifest") &&
                    link.param(QStringLiteral("RememberManifested")).trimmed() == QLatin1String("True")) {
                    remembered.produced = true;
                }
                // Up to one target with none chosen: nothing is removed and the remembered total is 0.
                if (rules::removesAllFromPermanentOrOpponent(link)) {
                    remembered.produced = true;
                    remembered.amount = 0;
                }
                // An up-to target link that remembers what it targets/affects remembers nothing: the set is known
                // (empty), so a later `ConditionDefined$ Remembered` reads 0 instead of an unknown memory.
                bool remembersNothing = false;
                bool imprintsNothing = link.has(QStringLiteral("ImprintCards"));
                for (const auto &param : link.params) {
                    if (param.second.trimmed() == QLatin1String("True")) {
                        if (param.first.startsWith(QLatin1String("Remember"))) {
                            remembersNothing = true;
                        }
                        if (param.first.startsWith(QLatin1String("Imprint"))) {
                            imprintsNothing = true;
                        }
                    }
                }
                if (link.has(QStringLiteral("RememberObjects"))) {
                    remembersNothing = true;
                }
                if (remembersNothing || imprintsNothing) {
                    remembered.produced = true;
                    remembered.producedExplicitly = true;
                    remembered.amount = 0;
                }
                if (imprintsNothing) {
                    remembered.imprintedProduced = true;
                }
                continue;
            }
        }
        handlerContext.chainTargets.clear();
        for (const Target &each : std::as_const(chainTargets)) {
            handlerContext.chainTargets.append({each.player, each.card, each.controller});
        }
        // t8-601: a head Effect with no target of its own that remembers `Targeted` names the target the next
        // targeting link of the chain chose (all targets are chosen before the first link runs).
        QList<Target> effectParentTargets = parentTargets;
        if (effectParentTargets.isEmpty() && api == QLatin1String("Effect") && !link.has(QStringLiteral("ValidTgts"))) {
            const QString remembered = link.param(QStringLiteral("RememberObjects")).trimmed();
            if (remembered == QLatin1String("Targeted") || remembered == QLatin1String("ParentTarget") ||
                link.param(QStringLiteral("ImprintCards")).trimmed() == QLatin1String("Targeted")) {
                for (int later = linkIndex + 1; later < int(supportedLinks.size()); ++later) {
                    if (supportedLinks.at(later).has(QStringLiteral("ValidTgts"))) {
                        effectParentTargets = linkTargets.value(later);
                        break;
                    }
                }
            }
        }
        // TARGET-DAMAGE-SOURCE: the parent's one card target, for ParentTargeted$CardPower; none when the parent took
        // another number of targets or a player.
        handlerContext.parentTargetCard = parentTargets.size() == 1 ? parentTargets.first().card : nullptr;
        handlerContext.parentTargetController = parentTargets.size() == 1 ? parentTargets.first().controller : nullptr;
        handlerContext.parentTargets.clear(); // API-SMALL-2: all of the parent link's targets (EachDamage)
        for (const Target &each : effectParentTargets) {
            handlerContext.parentTargets.append({each.player, each.card, each.controller});
        }
        effectsupport::applyRememberTargets(link, handlerContext);
        const rules::EffectCheck *registeredCheck = rules::EffectRegistry::instance().find(api);
        // A1: Destroy and DealDamage with neither ValidTgts$ nor Defined$ act on the effect's own permanent (Defined$
        // Self); every other effect still reads a missing Defined$ as You.
        QString defined =
            link.param(QStringLiteral("Defined"),
                       (api == QLatin1String("Destroy") || api == QLatin1String("DealDamage")) ? QStringLiteral("Self")
                                                                                               : QStringLiteral("You"))
                .trimmed();
        if (defined == QLatin1String("ParentTarget") && rules::playerDefinedApis().contains(api)) {
            defined = QStringLiteral("Targeted"); // H10a/DR2c: the lone targeting parent is the chain's target
        }
        const bool targeted = link.has(QStringLiteral("ValidTgts"));
        if (api == QLatin1String("Nothing")) {
            choiceResolvedToNoOp = true;
            continue; // an explicit no-op link
        }
        if (api == QLatin1String("DamageResolve")) {
            continue; // DAMAGE-MAP: damage was already dealt link by link inside this resolve
        }
        if (api == QLatin1String("Cleanup")) {
            if (branchTags.contains(linkIndex)) {
                // T8-384: the other arm of a gated Branch still reads the cards this one would forget, so the clear
                // waits until the arms are planned.
                armCleanups.append(link);
                continue;
            }
            applyCleanup(link);
            continue;
        }
        if (api == QLatin1String("Bookkeeping")) {
            // MEMORY-BOOKKEEPING: the memory links of a static chain. RememberObjects$ feeds this resolve's
            // remembered set (later links read it) and is kept on the source permanent so a later line of the card
            // sees it. RememberAll$ remembers every card of RememberZone$ matching a selector (the battlefield when
            // no zone is given), ImprintCards$ keeps cards as imprinted. A forget needs no run: a remembered card
            // that moved is a new object and is already dropped.
            const QString remember = link.param(QStringLiteral("RememberObjects")).trimmed();
            const QString rememberAll = link.param(QStringLiteral("RememberAll")).trimmed();
            const QString imprint = link.param(QStringLiteral("ImprintCards")).trimmed();
            const QString forget = link.param(QStringLiteral("ForgetObjects")).trimmed();
            // Noted players: `NoteCards$ Self | NoteCardsFor$ <name>` records the Defined$ players under the name;
            // `ClearNotedCardsFor$ a,b` drops those names (the game keeps them across the chain's links).
            if (link.has(QStringLiteral("NoteCardsFor")) && handlerContext.game) {
                QList<Server_Player *> noting;
                const rules::PlayerSpec noteWho =
                    rules::PlayerSpec::parse(link.param(QStringLiteral("Defined")).trimmed());
                if (const QString reason = definedresolver::resolvePlayers(noteWho, handlerContext, noting);
                    !reason.isEmpty()) {
                    return reason;
                }
                // __DropNotedFor (set by the choice splice): these players leave the other names first.
                for (const QString &dropName :
                     link.param(QStringLiteral("__DropNotedFor")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                    QSet<int> kept = remembered.notedPlanned.contains(dropName.trimmed())
                                         ? remembered.notedPlanned.value(dropName.trimmed())
                                         : handlerContext.game->notedPlayers(dropName.trimmed());
                    QList<int> dropped;
                    for (const Server_Player *each : noting) {
                        if (kept.remove(each->getPlayerId())) {
                            dropped.append(each->getPlayerId());
                        }
                    }
                    if (dropped.isEmpty()) {
                        continue;
                    }
                    remembered.notedPlanned.insert(dropName.trimmed(), kept);
                    QList<int> keptList = kept.values();
                    std::sort(keptList.begin(), keptList.end());
                    Step dropStep{Step::Handler, {}, 0};
                    dropStep.effect =
                        effecthandlers::makeNotedPlayersEffect(handlerContext.game, dropName.trimmed(), keptList, true);
                    steps.append(dropStep);
                    ++supportedEffects;
                }
                const QString noteName = link.param(QStringLiteral("NoteCardsFor")).trimmed();
                QSet<int> now = remembered.notedPlanned.contains(noteName)
                                    ? remembered.notedPlanned.value(noteName)
                                    : handlerContext.game->notedPlayers(noteName);
                QList<int> ids;
                for (const Server_Player *each : noting) {
                    ids.append(each->getPlayerId());
                    now.insert(each->getPlayerId());
                }
                remembered.notedPlanned.insert(noteName, now);
                Step step{Step::Handler, {}, 0};
                step.effect = effecthandlers::makeNotedPlayersEffect(handlerContext.game, noteName, ids, false);
                steps.append(step);
                ++supportedEffects;
            }
            if (link.has(QStringLiteral("ClearNotedCardsFor")) && handlerContext.game) {
                for (const QString &name :
                     link.param(QStringLiteral("ClearNotedCardsFor")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                    remembered.notedPlanned.insert(name.trimmed(), {});
                    Step step{Step::Handler, {}, 0};
                    step.effect = effecthandlers::makeNotedPlayersEffect(handlerContext.game, name.trimmed(), {}, true);
                    steps.append(step);
                    ++supportedEffects;
                }
            }
            QList<Server_Card *> cards;
            QList<Server_Player *> players;
            bool boardPlayers = false; // players a board property names, judged now (`Opponent.IsCorrupted`)
            if (!remember.isEmpty()) {
                const rules::PlayerSpec who = rules::PlayerSpec::parse(remember);
                boardPlayers = who.kind == rules::PlayerSpec::Kind::IsCorrupted;
                // t8-978: inside a player pass `You` is the caster, joining the pass player; the pass forgets it.
                const bool passCaster = who.kind == rules::PlayerSpec::Kind::You && passFrame.forgetsPassPlayers();
                if (who.usesTriggered() || boardPlayers || passCaster) {
                    if (const QString reason = definedresolver::resolvePlayers(who, handlerContext, players);
                        !reason.isEmpty()) {
                        return reason;
                    }
                } else {
                    QList<EffectTarget> found;
                    if (const QString reason = definedresolver::resolveCardsAnywhere(
                            rules::DefinedSpec::parse(remember), handlerContext, found);
                        !reason.isEmpty()) {
                        return reason;
                    }
                    for (const EffectTarget &each : found) {
                        if (each.card) {
                            cards.append(each.card);
                        }
                    }
                }
            }
            if (!rememberAll.isEmpty()) {
                const QString zoneWord = link.param(QStringLiteral("RememberZone")).trimmed();
                const bool battlefield = zoneWord.isEmpty() || zoneWord == QLatin1String("Battlefield");
                const QString zoneName = battlefield ? QString::fromLatin1(ZoneNames::TABLE)
                                         : zoneWord == QLatin1String("Graveyard")
                                             ? QString::fromLatin1(ZoneNames::GRAVE)
                                         : zoneWord == QLatin1String("Exile")   ? QString::fromLatin1(ZoneNames::EXILE)
                                         : zoneWord == QLatin1String("Hand")    ? QString::fromLatin1(ZoneNames::HAND)
                                         : zoneWord == QLatin1String("Library") ? QString::fromLatin1(ZoneNames::DECK)
                                                                                : QString();
                rules::DefinedSpec spec;
                spec.form = QStringLiteral("RememberAll$ ") + rememberAll;
                spec.kind = battlefield ? rules::DefinedSpec::ValidCards : rules::DefinedSpec::ValidZone;
                spec.zone = zoneWord;
                spec.selector = rules::ValidSelector::parse(rememberAll, true, true, false, true);
                spec.selectorErrors = spec.selector.unsupported;
                if (zoneName.isEmpty() || !spec.selector.isSupported()) {
                    return QStringLiteral("this remember-all selector can't be read; resolve it by hand");
                }
                if (const QString bad = effectsupport::bindSelectorX(spec.selector, rememberAll, handlerContext);
                    !bad.isEmpty()) {
                    return bad;
                }
                QList<EffectTarget> found;
                const QString reason = battlefield
                                           ? definedresolver::resolveCardsAnywhere(spec, handlerContext, found)
                                           : definedresolver::resolveCards(spec, handlerContext, zoneName, found);
                if (!reason.isEmpty()) {
                    return reason;
                }
                for (const EffectTarget &each : found) {
                    if (each.card) {
                        cards.append(each.card);
                    }
                }
            }
            QList<Server_Card *> imprinted;
            if (!imprint.isEmpty()) {
                QList<EffectTarget> found;
                if (const QString reason = definedresolver::resolveCardsAnywhere(rules::DefinedSpec::parse(imprint),
                                                                                 handlerContext, found);
                    !reason.isEmpty()) {
                    return reason;
                }
                for (const EffectTarget &each : found) {
                    if (each.card) {
                        imprinted.append(each.card);
                    }
                }
            }
            for (Server_Card *each : cards) {
                if (!remembered.cards.contains(each)) {
                    remembered.cards.append(each);
                }
            }
            if (!remember.isEmpty() || !rememberAll.isEmpty()) {
                remembered.produced = true;
                remembered.producedExplicitly = true;
            }
            for (Server_Player *each : players) {
                if (!remembered.players.contains(each)) {
                    remembered.players.append(each);
                }
            }
            remembered.playersProduced = remembered.playersProduced || !players.isEmpty();
            // The later links of this plan read the imprinted cards now; the source keeps them once the plan runs.
            if (!imprint.isEmpty()) {
                remembered.imprintedProduced = true; // known even when nothing was chosen
            }
            for (Server_Card *each : imprinted) {
                if (!remembered.imprinted.contains(each)) {
                    remembered.imprinted.append(each);
                }
            }
            // ForgetObjects$: the named objects leave this resolve's memory (and the source permanent's). The
            // ChosenCard / Imprinted forms read the sets the earlier links of this plan produced.
            QList<Server_Card *> forgotten;
            QList<Server_Player *> forgottenPlayers;
            bool forgetChosen = false;
            if (!forget.isEmpty()) {
                const rules::DefinedSpec spec = rules::DefinedSpec::parse(forget);
                const rules::PlayerSpec who = rules::PlayerSpec::parse(forget);
                if (spec.kind == rules::DefinedSpec::Imprinted) {
                    // T8-675: the imprinted cards are forgotten; they stay imprinted (Forge's removeRemembered), so a
                    // later `sharesCardTypeWith Imprinted` still reads them.
                    forgotten = remembered.imprinted;
                    if (sourcePermanent) {
                        for (Server_Card *each : sourcePermanent->getImprintedCards()) {
                            if (!forgotten.contains(each)) {
                                forgotten.append(each);
                            }
                        }
                    }
                } else if (spec.kind == rules::DefinedSpec::ChosenCard) {
                    forgetChosen = true;
                } else if (who.usesTriggered()) {
                    if (const QString reason = definedresolver::resolvePlayers(who, handlerContext, forgottenPlayers);
                        !reason.isEmpty()) {
                        return reason;
                    }
                } else {
                    QList<EffectTarget> found;
                    if (const QString reason = definedresolver::resolveCardsAnywhere(spec, handlerContext, found);
                        !reason.isEmpty()) {
                        return reason;
                    }
                    for (const EffectTarget &each : found) {
                        if (each.card) {
                            forgotten.append(each.card);
                        }
                    }
                }
            }
            for (Server_Card *each : forgotten) {
                remembered.cards.removeAll(each);
            }
            for (Server_Player *each : forgottenPlayers) {
                remembered.players.removeAll(each);
            }
            const bool holdsSource =
                sourcePermanent && sourcePermanent->getZone() &&
                (sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE) ||
                 // A conspiracy or commander in the command zone keeps memory too (Hold the
                 // Perimeter remembers each player's first upkeep). Only players: a card
                 // remembered there has no battlefield lifetime to be dropped by.
                 (sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::COMMAND) && !players.isEmpty()) ||
                 // A spell keeps the players its own cast trigger named until it resolves. An empty set is
                 // kept too: it says no player qualified when the spell was cast.
                 (sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::STACK) && boardPlayers));
            const bool writesMemory = !remember.isEmpty() || !rememberAll.isEmpty() || !players.isEmpty();
            if (holdsSource && !sourcePermanent->isRememberedMissed() && writesMemory &&
                !passFrame.forgetsPassPlayers()) {
                // A known set is added to; an unknown one (nothing automated wrote it) is the visible set, so it
                // is written out with the new objects and becomes known.
                const bool known = sourcePermanent->isRememberedKnown();
                QList<Server_Card *> kept = known ? QList<Server_Card *>() : sourcePermanent->getRememberedCards();
                QList<int> ids = known ? QList<int>() : sourcePermanent->getRememberedPlayers();
                for (Server_Card *each : cards) {
                    if (!kept.contains(each)) {
                        kept.append(each);
                    }
                }
                for (const Server_Player *each : players) {
                    if (!ids.contains(each->getPlayerId())) {
                        ids.append(each->getPlayerId());
                    }
                }
                Step step{Step::Handler, {}, 0};
                step.effect = effecthandlers::makeRememberEffect(sourcePermanent, kept, ids,
                                                                 known ? effecthandlers::RememberMode::Append
                                                                       : effecthandlers::RememberMode::Replace);
                steps.append(step);
                ++supportedEffects;
            }
            if (holdsSource && !imprinted.isEmpty()) {
                Step step{Step::Handler, {}, 0};
                step.effect = effecthandlers::makeImprintEffect(sourcePermanent, imprinted);
                steps.append(step);
                ++supportedEffects;
            }
            if (holdsSource && forgetChosen && !remembered.chosen.isEmpty()) {
                Step step{Step::Handler, {}, 0};
                step.effect = effecthandlers::makeForgetChosenEffect(sourcePermanent, remembered.chosen);
                steps.append(step);
                ++supportedEffects;
            }
            if (holdsSource && (!forgotten.isEmpty() || !forgottenPlayers.isEmpty())) {
                QList<int> ids;
                for (const Server_Player *each : forgottenPlayers) {
                    ids.append(each->getPlayerId());
                }
                Step step{Step::Handler, {}, 0};
                step.effect = effecthandlers::makeRememberEffect(sourcePermanent, forgotten, ids,
                                                                 effecthandlers::RememberMode::Remove);
                steps.append(step);
                ++supportedEffects;
            }
            continue;
        }
        // F1-3: a registered family's condition behind an earlier effect is read when its step runs (GuardedEffect).
        bool guardCheckSvar = false;
        bool guardGate = false;
        bool expectedToFail = false; // the guarded condition reads false now: its step must ask nothing
        // F1-5: a link of a Branch arm whose condition is measured once for both arms (guardedeffect::BranchGate).
        guardedeffect::Reader armGuard;
        if (const auto tagIt = branchTags.constFind(linkIndex); tagIt != branchTags.constEnd()) {
            const std::shared_ptr<guardedeffect::BranchGate> &gate = branchGates.at(tagIt->group);
            if (!guardedeffect::canGuardArm(link, &face.svars, gate->memoryReadable)) {
                return QStringLiteral(
                           "this condition depends on what the spell did first (branch:after-%1); resolve it "
                           "by hand")
                    .arg(api.toLower());
            }
            for (int later = linkIndex + 1; later < supportedLinks.size(); ++later) {
                if (!branchTags.contains(later) && !rules::linkfacts::Writes::isNeutral(supportedLinks.at(later).api) &&
                    !rules::linkfacts::Writes::isImprintedRest(supportedLinks.at(later))) {
                    return QStringLiteral("this condition depends on what the spell did first (branch:after-%1); "
                                          "resolve it by hand")
                        .arg(api.toLower());
                }
            }
            rules::ScriptAbility probe = link;
            probe.params.clear();
            probe.params.append({QStringLiteral("ConditionCheckSVar"), gate->check});
            probe.params.append({QStringLiteral("ConditionSVarCompare"), gate->compare});
            if (!gate->reader) {
                gate->reader = guardedeffect::checkSvarReader(probe, handlerContext);
            }
            if (gate->precomputed) {
                if (!gate->cached) {
                    int left = 0;
                    if (!guardedeffect::conditionAmount(probe, handlerContext, &left)) {
                        return QStringLiteral("this effect's condition can't be counted; resolve it by hand");
                    }
                    const std::optional<bool> holds = guardedeffect::svarGateResult(probe, left, handlerContext);
                    if (!holds) {
                        return QStringLiteral("this effect has a condition the server can't read; resolve it by hand");
                    }
                    gate->cached = *holds ? guardedeffect::Verdict::Run : guardedeffect::Verdict::Skip;
                }
                // Only the arm the Branch chose is planned: the other one asks nothing and builds no steps.
                if (((*gate->cached == guardedeffect::Verdict::Run) != tagIt->trueArm)) {
                    ++supportedEffects;
                    continue;
                }
            }
            armGuard = guardedeffect::armReader(gate, tagIt->trueArm);
        }
        // t8-1007b: an arm link of a Branch planned after a pause (rules::branchPausable). The Branch is one condition
        // (CR 608.2c): it is read once, at the first arm link the plan reaches (on the live board, the pause has run
        // the earlier links), and that verdict holds for both arms' later links, whatever the arm's planned steps do.
        bool pausedBranchRead = false;
        if (link.has(rules::pausedBranchKey()) && link.has(QStringLiteral("ConditionCheckSVar"))) {
            const QString side = link.param(rules::BranchPlan::sideKey()).trimmed();
            const bool trueSide = side.startsWith(QLatin1String("true "));
            // One verdict per Branch (its id in the chain), not per count: two Branches on one count with different
            // thresholds must not share it.
            const QString branchId = link.param(rules::pausedBranchKey()).trimmed();
            bool branchHolds = false;
            if (const auto found = pausedBranchVerdicts.constFind(branchId); found != pausedBranchVerdicts.constEnd()) {
                branchHolds = *found;
            } else {
                const rules::ScriptAbility branchGate = rules::BranchPlan::withoutArmGate(link);
                int left = 0;
                if (!guardedeffect::conditionAmount(branchGate, handlerContext, &left)) {
                    return QStringLiteral("this effect's condition can't be counted; resolve it by hand");
                }
                const std::optional<bool> holds = guardedeffect::svarGateResult(branchGate, left, handlerContext);
                if (!holds) {
                    return QStringLiteral("this effect has a condition the server can't read; resolve it by hand");
                }
                branchHolds = trueSide ? *holds : !*holds;
                pausedBranchVerdicts.insert(branchId, branchHolds);
            }
            if (branchHolds != trueSide) {
                ++supportedEffects;
                continue;
            }
            pausedBranchRead = true;
        }
        // t8-1006: a Branch arm link's own gate (kept under hidden keys beside the Branch's) must hold too (CR 608.2c).
        if (rules::BranchPlan::hasArmGate(link)) {
            const rules::ScriptAbility own = rules::BranchPlan::armGateAsPlain(link);
            int ownLeft = 0;
            if (!guardedeffect::conditionAmount(own, handlerContext, &ownLeft)) {
                return QStringLiteral("this effect's condition can't be counted; resolve it by hand");
            }
            const std::optional<bool> ownHolds = guardedeffect::svarGateResult(own, ownLeft, handlerContext);
            if (!ownHolds) {
                return QStringLiteral("this effect has a condition the server can't read; resolve it by hand");
            }
            if (!*ownHolds) {
                ++supportedEffects;
                continue;
            }
        }
        // A link gated on the size of what a guarded remembering step remembers follows that step's verdict: when the
        // step was skipped the set is empty, and the guard measures its size as 0.
        const bool followsRememberedStep = rememberBound && guardedeffect::rememberedSizeGate(link, &face.svars);
        if (link.has(QStringLiteral("ConditionCheckSVar")) && !pausedBranchRead) {
            int left = 0;
            if (!guardedeffect::conditionAmount(link, handlerContext, &left)) {
                return QStringLiteral("this effect's condition can't be counted; resolve it by hand");
            }
            const std::optional<bool> holds = guardedeffect::svarGateResult(link, left, handlerContext);
            if (!holds) {
                return QStringLiteral("this effect has a condition the server can't read; resolve it by hand");
            }
            if (steps.isEmpty() && !armGuard) {
                if (!*holds) {
                    ++supportedEffects;
                    continue;
                }
            } else if (armGuard || (guardedeffect::canGuard(link, &face.svars) &&
                                    guardedeffect::earlierLinkWrites(supportedLinks, linkIndex) &&
                                    guardedeffect::laterLinksAgree(supportedLinks, linkIndex, &face.svars))) {
                guardCheckSvar = true; // readable now; measured again when the step runs
                expectedToFail = !*holds;
            } else if (!*holds) {
                ++supportedEffects;
                continue;
            }
        }
        // REFLEX-BOUND: a step gated on what the guarded step remembered runs under that step's verdict; its gate is
        // not measured here, where the memory is only the planned one.
        const bool boundStep = rememberBound && guardedeffect::boundRememberedStep(linkGates.at(linkIndex));
        if (boundStep) {
            if (linkgate::check(linkGates, linkIndex, handlerContext) == linkgate::skip()) {
                ++supportedEffects; // the step planned before it remembers nothing at all
                continue;
            }
        } else if (seg.isResume && steps.isEmpty()) {
            const QString now = linkgate::measureNow(linkGates, linkIndex, handlerContext);
            if (now == linkgate::skip()) {
                ++supportedEffects;
                continue;
            }
            if (!now.isEmpty()) {
                return now;
            }
        } else if (const QString gate = linkgate::check(linkGates, linkIndex, handlerContext);
                   gate == linkgate::skip()) {
            ++supportedEffects; // CONDITION-GATE: the condition fails, so the link does nothing
            // A link that would have remembered cards remembers none: a later link that reads them reads an empty list
            // (rather than finding no producer and refusing).
            if (guardedeffect::remembersCards(link) && !remembered.produced) {
                remembered.produced = true;
            }
            continue;
        } else if (gate == linkgate::dependsOnEarlier() && guardedeffect::canGuard(link, &face.svars, true, true) &&
                   guardedeffect::laterLinksAgree(linkGates, linkIndex, &face.svars,
                                                  true)) { // H8: the gates as written; H6: Remembered ones too
            // F1-3: the gate reads what an earlier link changes. It must be readable at all; it is measured when the
            // step runs.
            if (const QString now = linkgate::measureNow(linkGates, linkIndex, handlerContext);
                !now.isEmpty() && now != linkgate::skip()) {
                return now;
            }
            guardGate = true;
        } else if (!gate.isEmpty()) {
            return gate;
        }
        if (link.has(QStringLiteral("OptionalLateDescription"))) {
            // t8-1008: the "you may" of an arm link of a Branch planned after a pause (rules::lateOptionalArmForm). Its
            // gates have held above, on the board the earlier links left (CR 608.2c), so the caster is asked now (CR
            // 608.2d). No: the link does nothing (a RememberAmount$ link leaves the known 0 the expansion recorded).
            QString desc = link.param(QStringLiteral("SpellDescription")).trimmed();
            if (desc.isEmpty() && (api == QLatin1String("RemoveCounter") || api == QLatin1String("PutCounter"))) {
                const QString kind = link.param(QStringLiteral("CounterType")).trimmed().toLower();
                const QString on = link.param(QStringLiteral("Defined")).trimmed();
                const QString where = on.isEmpty() || on == QLatin1String("Self") ? nameOf(card) : QStringLiteral("it");
                desc = api == QLatin1String("RemoveCounter")
                           ? QStringLiteral("remove the %1 counters from %2").arg(kind, where)
                           : QStringLiteral("put %1 counters on %2").arg(kind, where);
            }
            if (!caster) {
                return QStringLiteral("no player can answer this \"you may\"; resolve it by hand");
            }
            PromptSpec may;
            may.kind = PromptSpec::Confirm;
            may.responderId = caster->getPlayerId();
            may.text = QStringLiteral("Do you want to %1?").arg(desc.isEmpty() ? api : desc);
            may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                           {QStringLiteral("no"), QStringLiteral("No")}};
            QStringList mayKeys;
            if (!ask(may, mayKeys)) {
                return prompts.refusal; // the question is open: the resolve is planned again with the answer
            }
            if (mayKeys.value(0) != QLatin1String("yes")) {
                choiceResolvedToNoOp = true;
                ++supportedEffects;
                continue;
            }
        }
        if (api == QLatin1String("GenericChoice")) {
            // REVEAL-THEN-CHOICE: a GenericChoice that follows a PeekAndReveal was left in the chain. The reveal has
            // run (the segment paused before this link), so each chooser is asked now, one after another, and the
            // branches they pick replace the link. The choice's own gate was read above on the live board.
            if (!steps.isEmpty()) {
                return QStringLiteral("this choice follows a reveal the server can't stop at; resolve it by hand");
            }
            const rules::ScriptAbility choice = link;
            const QString whoChooses = choice.param(QStringLiteral("Defined")).trimmed();
            const QList<Server_Player *> choosers =
                whoChooses.isEmpty() ? QList<Server_Player *>{caster} : definedPlayers(whoChooses);
            if (!definedRefusal.isEmpty()) {
                return definedRefusal;
            }
            const bool tempRemember = choice.has(QStringLiteral("TempRemember"));
            const QStringList choiceNames = choice.param(QStringLiteral("Choices")).split(',', Qt::SkipEmptyParts);
            // A card the choice is gated on (ConditionDefined$ Imprinted) is spent once a picked branch clears or moves
            // it; the choosers after that one have nothing left to decide.
            const bool gatedOnImprinted = linkGates.at(linkIndex).param(QStringLiteral("ConditionDefined")).trimmed() ==
                                          QLatin1String("Imprinted");
            QList<rules::ScriptAbility> spliced;
            for (Server_Player *chooser : choosers) {
                PromptSpec spec;
                spec.kind = PromptSpec::PickMode;
                spec.responderId = chooser->getPlayerId();
                spec.text =
                    choice.param(QStringLiteral("ChoicePrompt"), QStringLiteral("Choose one for %1").arg(nameOf(card)));
                for (const QString &name : choiceNames) {
                    const QString key = name.trimmed();
                    const rules::ScriptAbility option = rules::ScriptAbility::parse(face.svars.value(key));
                    spec.options.append({key, option.param(QStringLiteral("SpellDescription"), key)});
                }
                spec.min = 1;
                spec.max = 1;
                QStringList keys;
                if (spec.options.isEmpty() || !ask(spec, keys)) {
                    return spec.options.isEmpty()
                               ? QStringLiteral("this effect's choices can't be read; resolve it by hand")
                               : prompts.refusal;
                }
                game->notePlayerEvent(rules::TriggerSpec::Event::FacesDilemma, chooser->getPlayerId());
                bool spent = false;
                int links = 0;
                for (QString key = keys.value(0); !key.isEmpty(); ++links) {
                    const rules::ScriptAbility parsed = rules::ScriptAbility::parse(face.svars.value(key));
                    if (!parsed.isValid() || links >= 8) {
                        return QStringLiteral("this effect's choices can't be read; resolve it by hand");
                    }
                    spent = spent ||
                            parsed.param(QStringLiteral("ClearImprinted")).trimmed() == QLatin1String("True") ||
                            (parsed.api == QLatin1String("ChangeZone") &&
                             parsed.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Imprinted"));
                    rules::ScriptAbility bound =
                        rules::bindTempRememberedChooser(parsed, chooser->getPlayerId(), tempRemember);
                    if (tempRemember && links == 0 && bound.has(QStringLiteral("NoteCardsFor"))) {
                        // Stale notes: the chooser's pick replaces what they chose before, so a note an earlier cast
                        // left under another branch's name does not count again (Seize the Spotlight never clears).
                        QStringList others;
                        for (const QString &other : choiceNames) {
                            const rules::ScriptAbility sibling =
                                rules::ScriptAbility::parse(face.svars.value(other.trimmed()));
                            const QString siblingName = sibling.param(QStringLiteral("NoteCardsFor")).trimmed();
                            if (!siblingName.isEmpty() &&
                                siblingName != bound.param(QStringLiteral("NoteCardsFor")).trimmed()) {
                                others << siblingName;
                            }
                        }
                        if (!others.isEmpty()) {
                            bound.params.append({QStringLiteral("__DropNotedFor"), others.join(QLatin1Char(','))});
                        }
                    }
                    spliced.append(bound);
                    key = parsed.param(QStringLiteral("SubAbility")).trimmed();
                }
                if (gatedOnImprinted && spent) {
                    break;
                }
            }
            if (spliced.isEmpty()) {
                spliced.append(rules::ScriptAbility::parse(QStringLiteral("DB$ Nothing")));
            }
            spliceAt(linkIndex, spliced, nullptr, 0);
            --linkIndex; // the loop's ++ lands on the first spliced link
            continue;
        }
        // One reading of the guard serves the guarded link and a tail that only moves the cards it remembered: a
        // skipped guard moves nothing, so the tail (planned from the same remembered cards) must not run either
        // (T8-667).
        guardedeffect::Reader sharedGuard;
        guardedeffect::VerdictCell sharedMeasured; // the guarded link's own reading; empty for a tail
        if (guardCheckSvar || guardGate) {
            const guardedeffect::Reader checkReader =
                armGuard         ? armGuard
                : guardCheckSvar ? guardedeffect::checkSvarReader(link, handlerContext,
                                                                  followsRememberedStep ? rememberBound : nullptr)
                                 : guardedeffect::Reader();
            const guardedeffect::Reader gateReaderNow =
                guardGate ? guardedeffect::gateReader(linkGates, linkIndex, handlerContext) : guardedeffect::Reader();
            // Read once, at the link's first step: that step can change what the condition counts. An unreadable
            // condition is reported by that step only.
            const auto measured = std::make_shared<std::optional<guardedeffect::Verdict>>();
            sharedMeasured = measured;
            sharedGuard = [checkReader, gateReaderNow, measured](GameEventStorage &ges) {
                if (*measured) {
                    return **measured == guardedeffect::Verdict::Run ? guardedeffect::Verdict::Run
                                                                     : guardedeffect::Verdict::Skip;
                }
                // the condition of the link itself first, then its gate (the gate reads the board as it is then)
                guardedeffect::Verdict verdict = checkReader ? checkReader(ges) : guardedeffect::Verdict::Run;
                if (verdict == guardedeffect::Verdict::Run && gateReaderNow) {
                    verdict = gateReaderNow(ges);
                }
                *measured = verdict;
                return verdict;
            };
            guardsByLink.insert(linkIndex, sharedGuard);
        } else {
            // An intervening guarded link must not hide the guard whose remembered cards this link moves.
            for (auto it = guardsByLink.constEnd(); it != guardsByLink.constBegin();) {
                --it;
                if (it.key() < linkIndex && guardedeffect::rememberedTailOf(supportedLinks, it.key(), linkIndex)) {
                    sharedGuard = it.value();
                    guardCheckSvar = true;
                    break;
                }
            }
        }
        if ((tokenImprintPending || !remembered.pendingImprintGroups.isEmpty()) && readsImprinted(link)) {
            // IMPRINT-TOKENS: the tokens an earlier Token link imprints exist only once its CreateTokens step runs,
            // and this link is planned before that. The pause above is where they become readable; without one (an
            // ImmediateTrigger offer, a RepeatEach pass, a chain with a Branch) the reader would silently find none
            // of them, so the resolve stays manual instead.
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api,
                                   QStringLiteral("a later link reads the tokens an earlier link imprints"),
                                   QStringLiteral("resolve"));
            return QStringLiteral("this effect reads the tokens an earlier effect imprints, before they are made; "
                                  "resolve it by hand");
        }
        if (link.isSpellSelfExile()) {
            if (card->isOfferedTrigger()) {
                return QStringLiteral(
                    "exiling an ability's source is not resolved by the server yet; resolve it by hand");
            }
            exileCounters = rules::ZoneMoveSpec::parse(link);
            spellSelfExile = true; // applied where the spell leaves the stack
            continue;
        }
        auto blocked = [&](int events) -> QString {
            const effectsupport::EventGateResult gate =
                effectsupport::eventGate(game, library, players, events, nullptr, {}, {}, false, false, nameOf(card),
                                         api, QStringLiteral("resolve"));
            return gate.allowed() ? QString() : gate.reason;
        };
        // T8-513: inside a RepeatEach pass only a change to the pass player's own cards blocks the pick: the earlier
        // passes act on other players, so their changes don't make this pass's pick stale.
        const auto passHere = repeatPass.constFind(linkIndex);
        Server_Player *passPlayer = passHere == repeatPass.constEnd()
                                        ? nullptr
                                        : seg.repeatPassPlayers.value(passHere->first).value(passHere->second, nullptr);
        const bool handBlocked = api == QLatin1String("Discard") && handChangedByOther &&
                                 (!passPlayer || handChangedPlayers.covers(passPlayer->getPlayerId()));
        QString landMoveBlockedBy;
        if (api == QLatin1String("Sacrifice") && boardChangedBy.isEmpty()) {
            const QString sacValid = link.param(QStringLiteral("SacValid"));
            for (const rules::ScriptAbility &moved : std::as_const(landMoves)) {
                if (!rules::linkfacts::selectorSkipsBasicLands(sacValid, rules::linkfacts::basicLandsMoved(moved)) ||
                    basicLandMoveTouches(game, library, caster, moved, sacValid)) {
                    landMoveBlockedBy = moved.api.toLower();
                    break;
                }
            }
        }
        // T8-964: the arm draws a random Sacrifice from the board as planned (leaving out what earlier links send
        // away), so earlier Sacrifices don't make it stale; any other board change, or a returned land, still does.
        const bool randomInStep = api == QLatin1String("Sacrifice") && rules::randomSacrificeAsksNobody(link) &&
                                  !boardChangedByOther && landMoves.isEmpty();
        const bool boardBlocked =
            api == QLatin1String("Sacrifice") && !randomInStep &&
            ((!boardChangedBy.isEmpty() && (!passPlayer || boardChangedPlayers.covers(passPlayer->getPlayerId()))) ||
             !landMoveBlockedBy.isEmpty());
        if (handBlocked || boardBlocked) {
            const QString dependsOn =
                QStringLiteral("%1 depends on what %2 did first (prompt:after-%2); resolve it by hand")
                    .arg(api, api == QLatin1String("Discard")
                                  ? handChangedBy
                                  : (boardChangedBy.isEmpty() ? landMoveBlockedBy : boardChangedBy));
            // F1-4: a pick that asks nobody is made when its step runs, against the board as it is then.
            const bool discardLink = api == QLatin1String("Discard");
            const rules::DiscardModeRule *discardRule = discardLink ? rules::discardModeRule(link) : nullptr;
            const bool randomLink = discardRule && discardRule->random;
            const rules::PlayerSpec pickSpec = rules::PlayerSpec::parse(defined);
            if (targeted || !rules::unpromptedPick(rules::LinkGate::without(link)) ||
                (discardLink && (pickSpec.kind == rules::PlayerSpec::Kind::TargetedPlayer ||
                                 pickSpec.kind == rules::PlayerSpec::Kind::TargetedOrController)) ||
                (!discardLink && (!sourcePermanent || !sourcePermanent->getZone() ||
                                  sourcePermanent->getZone()->getName() != QLatin1String(ZoneNames::TABLE) ||
                                  sourcePermanent->getZone()->getPlayer() != caster))) {
                return dependsOn;
            }
            QList<int> pickPlayers;
            if (discardLink) {
                for (const Server_Player *p : definedPlayers(defined)) {
                    pickPlayers.append(p->getPlayerId());
                }
                if (pickPlayers.isEmpty()) {
                    return dependsOn;
                }
            } else {
                pickPlayers.append(caster->getPlayerId());
                // A triggered ability can't make its controller sacrifice what a `ValidCause$ Triggered` static covers.
                if (!serverrules::canSacrifice(sourcePermanent, false, caster,
                                               /*causeTriggered=*/game->isResolvingTriggered())) {
                    return QStringLiteral("%1 can't be sacrificed by a triggered ability; resolve it by hand")
                        .arg(nameOf(sourcePermanent));
                }
                // The same refusals a planned sacrifice gives, judged on the board as planning sees it.
                if (leaving.contains(sourcePermanent) || plannedDamage.contains(sourcePermanent)) {
                    return QStringLiteral("%1 would leave the battlefield twice; resolve it by hand")
                        .arg(nameOf(sourcePermanent));
                }
                Server_Player *sourceOwner = nullptr;
                if (const QString reason = findOwner(game, sourcePermanent, caster, sourceOwner); !reason.isEmpty()) {
                    return reason;
                }
                const effectsupport::MoveVerdict verdict =
                    moveVerdict(library, players, sourcePermanent, caster, sourceOwner, QStringLiteral("Battlefield"),
                                QStringLiteral("Graveyard"));
                if (verdict.blocker || verdict.redirector) {
                    return QStringLiteral("%1 changes where cards go; resolve it by hand")
                        .arg(nameOf(verdict.blocker ? verdict.blocker : verdict.redirector));
                }
                if (guardCheckSvar || guardGate) {
                    // The sacrifice runs only if its condition reads true when the step is reached, so a later link
                    // can't be planned as if the permanent had left.
                    if (linkIndex + 1 < int(supportedLinks.size())) {
                        return dependsOn;
                    }
                } else {
                    leaving.insert(sourcePermanent);
                    leavingTo.insert(sourcePermanent, ZoneNames::GRAVE);
                }
            }
            int pickAmount = 0;
            if (randomLink) {
                pickAmount = link.param(QStringLiteral("NumCards"), QStringLiteral("1")).trimmed().toInt();
            }
            // Q8a: `RememberDiscarded$ True` remembers the cards this late pick takes. For a discard of the
            // whole hand they are the hand it will have, known here when no earlier step changed that player's
            // hand (steps name their player).
            if (discardLink && !randomLink &&
                link.param(QStringLiteral("RememberDiscarded")).trimmed() == QLatin1String("True")) {
                for (const int id : pickPlayers) {
                    Server_Player *pick = nullptr;
                    for (Server_Player *candidate : players) {
                        pick = candidate->getPlayerId() == id ? candidate : pick;
                    }
                    bool touched = false;
                    for (const Step &earlier : steps) {
                        for (const Server_Player *who : earlier.players) {
                            if (who && who->getPlayerId() == id &&
                                (earlier.kind == Step::Draw || earlier.kind == Step::Discard ||
                                 earlier.kind == Step::Handler)) {
                                touched = true;
                            }
                        }
                    }
                    if (!pick || touched) {
                        continue;
                    }
                    remembered.produced = true;
                    for (Server_Card *each : pick->getZones().value(ZoneNames::HAND)->getCards()) {
                        if (!remembered.cards.contains(each)) {
                            remembered.cards.append(each);
                        }
                    }
                }
            }
            Step late{Step::Handler, {}, 0};
            late.effect = std::make_shared<UnpromptedPickEffect>(
                game, &library,
                !discardLink ? UnpromptedPickEffect::SacrificeSelf
                : randomLink ? UnpromptedPickEffect::DiscardRandom
                             : UnpromptedPickEffect::DiscardHand,
                pickPlayers, pickAmount, sourcePermanent ? sourcePermanent->getId() : -1,
                sourcePermanent ? sourcePermanent->getZoneChanges() : 0, nameOf(card), caster->getPlayerId(),
                leaveRunner);
            if (guardCheckSvar || guardGate) {
                // The late pick carries the link's condition, read when its step is reached (flushGuard).
                pendingGuard.from = int(steps.size());
                pendingGuard.label = QStringLiteral("the %1 step").arg(api);
                pendingGuard.reader = sharedGuard;
            }
            steps.append(late);
            if (discardLink && !randomLink) {
                // #3109: a later count finds these hands empty of what they hold now and of what the plan draws.
                for (const Server_Player *p : players) {
                    if (pickPlayers.contains(p->getPlayerId())) {
                        for (const Server_Card *each : p->getZones().value(ZoneNames::HAND)->getCards()) {
                            plannedDiscarded.insert(each);
                        }
                        for (const Server_Card *each : plannedDrawn.value(p)) {
                            plannedDiscarded.insert(each);
                        }
                    }
                }
            }
            if (discardLink) {
                handChangedByOther = true;
                handChangedPlayers.add(pickPlayers);
                if (handChangedBy.isEmpty() || handChangedBy == QLatin1String("draw")) {
                    handChangedBy = QStringLiteral("discard");
                }
            }
            ++supportedEffects;
            continue;
        }
        const bool prevHandChangedByOther = handChangedByOther;
        const QString prevHandChangedBy = handChangedBy;
        const QString prevBoardChangedBy = boardChangedBy;
        const bool prevBoardChangedByOther = boardChangedByOther;
        const ChangedPlayers prevHandChangedPlayers = handChangedPlayers;
        const ChangedPlayers prevBoardChangedPlayers = boardChangedPlayers;
        // Only notes whose cards change, so it never refuses the link: `Defined$` may name a card ("sacrifice this")
        // or a player an earlier answer still has to give. Empty when it can't tell, which covers everyone. Only a
        // RepeatEach pass reads the set, and a card target is not looked up as a player (that records a gap).
        const auto changedPlayerIds = [&]() -> QList<int> {
            if (repeatPass.isEmpty() ||
                (rules::PlayerSpec::parse(defined).kind == rules::PlayerSpec::Kind::TargetedPlayer && !target.player)) {
                return {};
            }
            const QString earlierRefusal = definedRefusal;
            definedRefusal.clear();
            QList<int> ids;
            for (const Server_Player *p : definedPlayers(defined)) {
                ids.append(p->getPlayerId());
            }
            if (!definedRefusal.isEmpty()) {
                ids.clear();
            }
            definedRefusal = earlierRefusal;
            return ids;
        };
        if ((api == QLatin1String("ChangeZone") || api == QLatin1String("Discard") ||
             (registeredCheck && registeredCheck->changesHand))) {
            handChangedByOther = true;
            if (api == QLatin1String("Discard")) {
                // Whose hand: the players this Discard reads, exactly as its arm resolves them.
                handChangedPlayers.add(changedPlayerIds());
            } else {
                handChangedPlayers.addEveryone(); // a zone move can change several players' hands
            }
            if (handChangedBy.isEmpty() || handChangedBy == QLatin1String("draw")) {
                handChangedBy = api.toLower();
            }
        }
        if ((api == QLatin1String("Draw") || api == QLatin1String("ChangeZone") || api == QLatin1String("Discard") ||
             (registeredCheck && registeredCheck->changesHand)) &&
            handChangedBy.isEmpty()) {
            handChangedBy = api.toLower();
        }
        if (api == QLatin1String("ChangeZone") || api == QLatin1String("Destroy") ||
            api == QLatin1String("DestroyAll") || api == QLatin1String("Token") || api == QLatin1String("DealDamage") ||
            api == QLatin1String("DamageAll") || api == QLatin1String("Sacrifice") ||
            (registeredCheck && registeredCheck->changesBoard)) {
            if (!rules::linkfacts::basicLandsMoved(link).isEmpty() && !guardCheckSvar && !guardGate) {
                landMoves.append(link); // T8-816: judged against the Sacrifice that follows, not a board change
            } else {
                if (api == QLatin1String("Sacrifice")) {
                    // Whose board: the players this Sacrifice reads. A permanent controlled by one player and owned
                    // by another changes its controller's board.
                    boardChangedPlayers.add(changedPlayerIds());
                } else {
                    boardChangedPlayers.addEveryone();
                    boardChangedByOther = true;
                }
                if (boardChangedBy.isEmpty()) {
                    boardChangedBy = api.toLower();
                }
            }
        }
        const auto restoreChangedIfNoStep = [&]() {
            if (int(steps.size()) == stepsBeforeLink && redirectedSteps.isEmpty()) {
                handChangedByOther = prevHandChangedByOther;
                handChangedBy = prevHandChangedBy;
                boardChangedBy = prevBoardChangedBy;
                boardChangedByOther = prevBoardChangedByOther;
                handChangedPlayers = prevHandChangedPlayers;
                boardChangedPlayers = prevBoardChangedPlayers;
            }
        };
        // A token-fight loop plans its passes in order but executes all its Token steps first, then one enter commit,
        // then all its Fight steps, then the lethal-token aftermath (see deferTokenFightGroups above). Collect the
        // token groups of a Token link and hold a Fight link's steps until the group ends.
        const auto deferTokenFightLinkSteps = [&]() {
            const auto deferredPass = repeatPass.constFind(linkIndex);
            if (deferTokenFightGroups.isEmpty() || deferredPass == repeatPass.constEnd() ||
                !deferTokenFightGroups.contains(deferredPass->first) || int(steps.size()) <= stepsBeforeLink) {
                return;
            }
            const int group = deferredPass->first;
            if (api == QLatin1String("Fight")) {
                for (int i = stepsBeforeLink; i < int(steps.size()); ++i) {
                    deferredTokenFightSteps[group].append(steps.at(i));
                }
                steps.resize(stepsBeforeLink);
            } else if (api == QLatin1String("Token")) {
                for (int i = stepsBeforeLink; i < int(steps.size()); ++i) {
                    if (steps.at(i).kind == Step::CreateTokens && steps.at(i).tokenGroup >= 0) {
                        deferredTokenFightTokenGroups[group].append(steps.at(i).tokenGroup);
                    }
                }
            }
        };
        // Registered families (effect_handler.h) first; the built-in effects below are the fallback.
        const EffectHandler *handler = EffectHandlerRegistry::instance().find(api);
        if (handler && !handler->handles(link)) {
            handler = nullptr; // the family covers only part of this API; the built-in effect resolves the rest
        }
        if (!handler && (guardCheckSvar || guardGate)) {
            // F1-5: a built-in step is planned as if it will run and carries the guard (checked when it is reached).
            pendingGuard.from = int(steps.size());
            pendingGuard.label = QStringLiteral("the %1 step").arg(api);
            pendingGuard.reader = sharedGuard;
            if (!armGuard && guardedeffect::remembersCards(link)) {
                rememberBound = sharedMeasured; // REFLEX-BOUND: the link's steps run exactly when this reads Run
            }
            int sign = 1;
            const QString amountKey = guardedeffect::lateAmountKey(api, sign);
            const QString amountText = amountKey.isEmpty() ? QString() : link.param(amountKey).trimmed();
            bool literal = false;
            amountText.toInt(&literal);
            if (!amountText.isEmpty() && !literal && guardedeffect::earlierLinkWrites(supportedLinks, linkIndex)) {
                // The amount counts something an earlier link changes: work it out when the step is reached.
                const bool lateOk = api == QLatin1String("Draw") || api == QLatin1String("GainLife") ||
                                    api == QLatin1String("LoseLife") || api == QLatin1String("Mill") ||
                                    api == QLatin1String("PutCounter");
                if (!lateOk) {
                    return QStringLiteral("%1 counts something an earlier effect changes (amount:after-%2); resolve "
                                          "it by hand")
                        .arg(api, api.toLower());
                }
                pendingGuard.late = guardedeffect::amountReader(
                    link, amountKey, amountKey == QLatin1String("NumCards") ? QStringLiteral("1") : QString(), sign,
                    handlerContext);
            }
        }
        const bool countsTargetedPlayers =
            handlerContext.svars && rules::tokenCountsTargetedPlayers(link, *handlerContext.svars);
        if (targeted && allTargets.size() > 1 && !countsTargetedPlayers &&
            !(handler ? handler->multipleTargets() : isMultiTargetBuiltin(api))) {
            return QStringLiteral("%1 takes one target here, but this spell has %2 arrows; resolve it by hand")
                .arg(api)
                .arg(allTargets.size());
        }
        handlerContext.targeted = targeted;
        if (handler) {
            handlerContext.plannedLinkIndex = linkIndex;
            const auto linkPass = repeatPass.constFind(linkIndex);
            handlerContext.tokenFightDeathModeled =
                linkPass != repeatPass.constEnd() && deferTokenFightGroups.contains(linkPass->first);
            // C1-10: a handler that plans a replaced draw (learn, life/end Draw) can't see the other links itself.
            bool libraryMovedAlready = !plannedDrawn.isEmpty() || !libraryBodyRan.isEmpty();
            for (auto it = milledSoFar.constBegin(); it != milledSoFar.constEnd(); ++it) {
                libraryMovedAlready = libraryMovedAlready || it.value() > 0;
            }
            handlerContext.libraryChangedBefore = libraryMovedAlready;
            handlerContext.libraryTouchedLater = false;
            handlerContext.canPauseAfter = allowPause && !guardCheckSvar && !guardGate && seg.repeatPass.isEmpty();
            for (int earlier = 0; earlier < linkIndex && earlier < supportedLinks.size(); ++earlier) {
                handlerContext.libraryChangedBefore =
                    handlerContext.libraryChangedBefore || linkTouchesLibrary(supportedLinks.at(earlier));
            }
            for (int later = linkIndex + 1; later < supportedLinks.size(); ++later) {
                handlerContext.libraryTouchedLater =
                    handlerContext.libraryTouchedLater || linkTouchesLibrary(supportedLinks.at(later));
            }
            EffectPlan plan;
            bool askedAnyway = false;
            QString planReason;
            const QSet<const Server_Card *> movedBeforeArm = remembered.movedFromLibrary;
            if (expectedToFail && guardCheckSvar) {
                // The step is expected to be skipped: plan with a copy whose questions are only noted, so nothing is
                // asked, queued or halted. The shared context keeps its normal callbacks for later links.
                EffectPlanContext quiet = handlerContext;
                quiet.ask = [&askedAnyway](const PromptSpec &, QStringList &) {
                    askedAnyway = true;
                    return false;
                };
                quiet.askRevealingDraw = quiet.ask;
                // An arm expected to be skipped must not mark its library cards as moved: the mutually exclusive
                // arm planned next would skip them all.
                const auto movedFromLibraryBefore = handlerContext.remembered
                                                        ? handlerContext.remembered->movedFromLibrary
                                                        : decltype(handlerContext.remembered->movedFromLibrary)();
                planReason = handler->plan(link, quiet, plan);
                // An arm's own additions are collected and restored below, once armMovedFromLibrary has them.
                if (handlerContext.remembered && !armGuard) {
                    handlerContext.remembered->movedFromLibrary = movedFromLibraryBefore;
                }
            } else {
                planReason = handler->plan(link, handlerContext, plan);
            }
            if (armGuard) {
                QSet<const Server_Card *> added = remembered.movedFromLibrary;
                added.subtract(movedBeforeArm);
                remembered.movedFromLibrary = movedBeforeArm;
                armMovedFromLibrary.unite(added);
            }
            if (expectedToFail && guardCheckSvar && (askedAnyway || !planReason.isEmpty())) {
                // Guard it with nothing inside: if the condition unexpectedly holds, the step is reported as
                // "do it by hand" and never skipped silently.
                plan = EffectPlan();
                plan.counts = true;
                guardedeffect::Reader emptyGuard =
                    [reader = armGuard ? armGuard
                                       : guardedeffect::checkSvarReader(
                                             link, handlerContext, followsRememberedStep ? rememberBound : nullptr)](
                        GameEventStorage &ges) {
                        return reader(ges) == guardedeffect::Verdict::Skip ? guardedeffect::Verdict::Skip
                                                                           : guardedeffect::Verdict::Unreadable;
                    };
                if (!armGuard && guardedeffect::remembersCards(link)) {
                    rememberBound = std::make_shared<std::optional<guardedeffect::Verdict>>();
                    emptyGuard = guardedeffect::noting(std::move(emptyGuard), rememberBound);
                }
                plan.effects = {std::make_shared<GuardedEffect>(
                    std::move(emptyGuard), QList<std::shared_ptr<PlannedEffect>>(), caster->getPlayerId(), nameOf(card),
                    QStringLiteral("the %1 step").arg(api), game)};
                for (const std::shared_ptr<PlannedEffect> &effect : plan.effects) {
                    Step step{Step::Handler, {}, 0};
                    step.effect = effect;
                    steps.append(step);
                }
                ++supportedEffects;
                continue;
            }
            if (!planReason.isEmpty()) {
                return planReason;
            }
            if (!plan.continuation.isEmpty() &&
                (!allowPause || guardCheckSvar || guardGate || !seg.repeatPass.isEmpty())) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, api,
                                       plan.continuationRefusal, QStringLiteral("resolve"));
                return plan.continuationRefusal;
            }
            if (prompts.truncated) {
                break;
            }
            if (halted) {
                return prompts.refusal; // the handler asked a question; empty when cursor->needed holds it
            }
            // T8-816: the chosen card this link really moves onto the battlefield (not a declined or guarded one):
            // note it, so a later gate on it and a later sweep of the library read it as gone. The move itself is
            // undone with the resolve by its own effect.
            if (rules::isRecordedChosenMove(link) && !plan.effects.isEmpty() && !guardCheckSvar && !guardGate &&
                remembered.chosenProduced) {
                for (const Server_Card *moved : std::as_const(remembered.chosen)) {
                    remembered.movedFromLibrary.insert(moved);
                }
            }
            if (api == QLatin1String("Effect") && !guardCheckSvar && !guardGate && handlerContext.svars &&
                rules::effectStopsAllPrevention(link, *handlerContext.svars)) {
                planPreventionStopped = true;
            }
            if (!plan.effects.isEmpty() && (guardCheckSvar || guardGate)) {
                const QString what = QStringLiteral("the %1 step").arg(api);
                // REFLEX-BOUND: a remembering step notes whether it ran, for the reflexive trigger bound to it.
                guardedeffect::VerdictCell cell;
                if (!armGuard && guardedeffect::remembersCards(link)) {
                    cell = std::make_shared<std::optional<guardedeffect::Verdict>>();
                    plan.effects.append(std::make_shared<guardedeffect::RanMarker>(cell));
                    rememberBound = cell;
                }
                const auto noted = [&cell](guardedeffect::Reader reader) {
                    return cell ? guardedeffect::noting(std::move(reader), cell) : reader;
                };
                plan.effects = {std::make_shared<GuardedEffect>(noted(sharedGuard), plan.effects, caster->getPlayerId(),
                                                                nameOf(card), what, game)};
            } else if (boundStep || (rememberBound && guardedeffect::reflexiveRememberedGate(link, &face.svars))) {
                // REFLEX-BOUND: planned as if the guarded step ran (its memory is the planned one), put on the stack
                // only if it did; when it was skipped the memory is empty and the condition fails, so this is skipped.
                if (!remembered.produced) {
                    return linkgate::dependsOnEarlier();
                }
                if (!plan.effects.isEmpty()) {
                    plan.effects = {std::make_shared<GuardedEffect>(guardedeffect::boundReader(rememberBound),
                                                                    plan.effects, caster->getPlayerId(), nameOf(card),
                                                                    QStringLiteral("the %1 step").arg(api), game)};
                }
            }
            for (const std::shared_ptr<PlannedEffect> &effect : plan.effects) {
                Step step{Step::Handler, {}, 0};
                step.effect = effect;
                steps.append(step);
            }
            if (!plan.steps.isEmpty()) {
                // B2: the steps a handler plans carry the link's guard and late amount, like a built-in step.
                guardedeffect::Reader stepGuard;
                if (guardCheckSvar || guardGate) {
                    stepGuard = sharedGuard;
                } else if (boundStep || (rememberBound && guardedeffect::reflexiveRememberedGate(link, &face.svars))) {
                    stepGuard = guardedeffect::boundReader(rememberBound);
                }
                guardedeffect::AmountReader stepLate;
                if (stepGuard) {
                    int sign = 1;
                    const QString amountKey = guardedeffect::lateAmountKey(api, sign);
                    const QString amountText = amountKey.isEmpty() ? QString() : link.param(amountKey).trimmed();
                    bool literal = false;
                    amountText.toInt(&literal);
                    if (!amountText.isEmpty() && !literal &&
                        guardedeffect::earlierLinkWrites(supportedLinks, linkIndex)) {
                        stepLate = guardedeffect::amountReader(
                            link, amountKey, amountKey == QLatin1String("NumCards") ? QStringLiteral("1") : QString(),
                            sign, handlerContext);
                    }
                }
                for (Step step : std::as_const(plan.steps)) {
                    if (stepGuard) {
                        step.guard = stepGuard;
                        step.guardLabel = QStringLiteral("the %1 step").arg(api);
                        if (stepLate && (step.kind == Step::Draw || step.kind == Step::Life ||
                                         step.kind == Step::Mill || step.kind == Step::NamedCounter)) {
                            step.lateAmount = stepLate;
                        }
                    }
                    steps.append(step);
                }
            }
            if (plan.counts) {
                ++supportedEffects;
            }
            if (plan.placesSpell) {
                spellPlaced = true;
            }
            if (plan.endsChain) {
                break;
            }
            if (!plan.continuation.isEmpty()) {
                // CY3: the handler's second half becomes the next link; the loop pauses before it. `link` is not read
                // again, so the list may move.
                const int at = linkIndex + 1;
                const rules::ScriptAbility next = rules::ScriptAbility::parse(plan.continuation);
                QHash<int, QList<Target>> shifted;
                for (auto it = seg.linkTargets.cbegin(); it != seg.linkTargets.cend(); ++it) {
                    shifted.insert(it.key() >= at ? it.key() + 1 : it.key(), it.value());
                }
                const bool skippedBefore = seg.skippedTargetedBefore.at(linkIndex);
                seg.linkTargets = shifted;
                resolvesegment::insertLateLinkGap(seg.lateLinks, at);
                seg.supportedLinks.insert(at, next);
                seg.linkGates.insert(at, next);
                seg.skippedTargetedBefore.insert(at, skippedBefore);
            }
            deferTokenFightLinkSteps();
            continue;
        }
        if (api == QLatin1String("Mill")) {
            QList<Server_Player *> milling;
            if (const QString why = definedresolver::affectedPlayers(link, handlerContext, milling); !why.isEmpty()) {
                return why;
            }
            int amount = 0;
            if (!effectsupport::amountOf(link, QStringLiteral("NumCards"), handlerContext, &amount) || amount < 0) {
                return QStringLiteral("this spell has no mill amount the server can read");
            }
            const bool rememberMilled = link.param(QStringLiteral("RememberMilled")).trimmed() == QLatin1String("True");
            // CHOSEN-STATE: Imprint$ True keeps the milled cards on the source permanent, where a later link reads
            // them as Defined$ Imprinted. Only a permanent on the battlefield can hold them.
            const bool imprint = link.param(QStringLiteral("Imprint")).trimmed() == QLatin1String("True");
            if (imprint && (!sourcePermanent || !sourcePermanent->getZone() ||
                            sourcePermanent->getZone()->getName() != QLatin1String(ZoneNames::TABLE))) {
                return QStringLiteral("the source of the imprint is not on the battlefield; resolve it by hand");
            }
            if (rememberMilled && !handChangedBy.isEmpty()) {
                return QStringLiteral("remembering the milled cards depends on what %1 did first "
                                      "(prompt:after-%1); resolve it by hand")
                    .arg(handChangedBy);
            }
            bool fetchesFromGraveyardLater =
                false; // a later link takes cards out of a graveyard to somewhere not exile
            for (auto later = linkIndex + 1; later < supportedLinks.size(); ++later) {
                const rules::ScriptAbility &next = supportedLinks.at(later);
                fetchesFromGraveyardLater =
                    fetchesFromGraveyardLater ||
                    (next.param(QStringLiteral("Origin")).contains(QLatin1String("Graveyard")) &&
                     next.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile"));
            }
            QList<Server_Card *> imprintCards; // CHOSEN-STATE: the milled cards Imprint$ True keeps on the source
            for (Server_Player *p : milling) {
                // The cards a Mill takes are the library's top ones as the plan sees it; one Mill link after another
                // continues below the cards the earlier ones take.
                Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
                const int already = milledSoFar.value(p);
                const int size = deck ? int(deck->getCards().size()) : 0;
                // MILL-REPLACE: Bruvac the Grandiloquent and The Water Crystal change how many cards an opponent
                // mills. A line the server can't apply leaves the mill to the player.
                const Server_Card *millReplacer = nullptr;
                const int millAmount = effectsupport::replacedMillCount(library, players, p, amount, &millReplacer);
                if (millReplacer) {
                    return QStringLiteral("%1 changes how many cards %2 mills; resolve it by hand")
                        .arg(nameOf(millReplacer), p->getPlayerName());
                }
                const int taken = qMax(0, qMin(millAmount, size - already));
                // A redirect to exile, hand or the library's bottom is applied when the step runs; a replacer the
                // server can't apply, or a redirect to the library's top (the card would still be there to be taken by
                // the next link), leaves the mill to the player.
                for (int i = 0; i < taken; ++i) {
                    Server_Card *top = deck->getCards().at(already + i);
                    const effectsupport::MoveVerdict verdict = moveVerdict(
                        library, players, top, p, p, QStringLiteral("Library"), QStringLiteral("Graveyard"));
                    const bool toTop = verdict.zone == QLatin1String(ZoneNames::DECK) && verdict.libraryPosition != -1;
                    if (const Server_Card *replacer = verdict.blocker ? verdict.blocker
                                                      : toTop         ? verdict.redirector
                                                                      : nullptr) {
                        return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
                    }
                    const bool toExile = verdict.zone == QLatin1String(ZoneNames::EXILE);
                    if (verdict.zone == QLatin1String(ZoneNames::HAND)) {
                        // The planned hand doesn't hold this card yet, so later hand picks can't be asked.
                        handChangedByOther = true;
                        handChangedPlayers.add({p->getPlayerId()});
                        handChangedBy = QStringLiteral("mill");
                    }
                    // CR 701.17c: a milled card is still found in a public zone, not in a hand or library.
                    const bool countsAsMilled = !verdict.redirector || toExile;
                    if (imprint && countsAsMilled) {
                        imprintCards.append(top);
                    }
                    if (!rememberMilled) {
                        continue;
                    }
                    if (toExile && fetchesFromGraveyardLater) {
                        // CR 701.17c: the later link could find the card in exile, but only looks in the graveyard.
                        return QStringLiteral("%1 changes where cards go; resolve it by hand")
                            .arg(nameOf(verdict.redirector));
                    }
                    if (countsAsMilled) {
                        remembered.cards.append(top);
                    }
                }
                milledSoFar[p] = already + taken;
                // One step per player: a replacement may mill a different number from the same event.
                steps.append({Step::Mill, {p}, millAmount});
            }
            if (rememberMilled) {
                remembered.produced = true;
            }
            if (imprint && !imprintCards.isEmpty()) {
                // The later links of this plan read the cards now; the source keeps them once the plan runs.
                remembered.imprinted.append(imprintCards);
            }
            if (imprint && !imprintCards.isEmpty()) {
                Step imprintStep{Step::Handler, {}, 0};
                imprintStep.effect = effecthandlers::makeImprintEffect(sourcePermanent, imprintCards, true);
                steps.append(imprintStep);
            }
            ++supportedEffects;
        } else if (api == QLatin1String("GainLife") || api == QLatin1String("LoseLife")) {
            resolvearms::ArmOutcome outcome;
            const QString armReason =
                resolvearms::planLifeArm(armContext, link, api, defined, targeted, supportedLinks, linkIndex, outcome);
            if (outcome == resolvearms::ArmOutcome::Return) {
                return armReason;
            }
        } else if (api == QLatin1String("DestroyAll") || api == QLatin1String("Destroy")) {
            const resolvearms::DestroyDeps destroyDeps{
                leavePlanner,
                leaving,
                [&]() { return halted; },
                [&](Server_Player *ctl, Server_Card *c, bool allowRegenerate) {
                    const DestructionSave s = destructionSave(game, library, ctl, c, allowRegenerate);
                    return resolvearms::DestroySave{static_cast<resolvearms::DestroySave::Kind>(s.kind), s.umbra,
                                                    s.sacrifice, s.reason};
                },
                [&](const Server_Card *c) { return isIndestructible(library, c); },
                [&](Server_Card *c, Server_Player *ctl) { return shieldStep(c, ctl); },
                [&](Server_Card *c, Server_Player *ctl, Step &step) { return leaveAsking(c, ctl, step); }};
            const QString armReason =
                api == QLatin1String("DestroyAll")
                    ? resolvearms::planDestroyAllArm(armContext, link, targeted, destroyDeps)
                    : resolvearms::planDestroyArm(armContext, link, api, defined, targeted, destroyDeps);
            if (!armReason.isEmpty() || halted) {
                return armReason;
            }
        } else if (api == QLatin1String("Counter") && (targeted || link.has(QStringLiteral("Defined")))) {
            // S1b: every arrow of a `TargetMax$` above 1 is countered; one that became illegal was dropped when the
            // targets were read (CR 608.2b).
            // RememberSplicedOntoCounteredSpell$ True (Minamo's Meddling): the cards spliced onto the spell, filled in
            // below. Set before any target is judged: with nothing spliced the set is a known empty one, so a later
            // `sharesNameWith Remembered` matches nothing.
            const bool rememberSpliced =
                link.param(QStringLiteral("RememberSplicedOntoCounteredSpell")).trimmed() == QLatin1String("True");
            if (rememberSpliced) {
                remembered.produced = true;
            }
            QList<Target> counterSet = allTargets;
            if (!targeted) {
                // STACK-OBJECTS: the subject is a spell or ability on a stack, named by Defined$.
                const rules::DefinedSpec definedSpec = rules::DefinedSpec::parse(defined);
                if (defined == QLatin1String("Targeted")) {
                    // The targets an earlier link chose are countered, like this link's own arrows. Only stack
                    // objects: a targeted permanent is not a spell (Forge maps target spells to stack instances).
                    counterSet.clear();
                    for (const Target &each : allTargets) {
                        Server_CardZone *eachZone = each.card ? each.card->getZone() : nullptr;
                        if (eachZone && eachZone->getName() == QLatin1String(ZoneNames::STACK)) {
                            counterSet.append(each);
                        }
                    }
                    if (counterSet.isEmpty()) {
                        ++supportedEffects;
                        continue; // no earlier target is still a spell on the stack: the counter does nothing (608.2b)
                    }
                } else if (definedSpec.kind == rules::DefinedSpec::StackObject &&
                           definedSpec.stackRef == rules::DefinedSpec::StackRef::ValidStack) {
                    // Every stack object the selector names, on every player's stack.
                    counterSet.clear();
                    std::optional<QList<Server_Card *>> rememberedForSelector;
                    if (definedSpec.form.contains(QLatin1String("IsRemembered"))) {
                        if (remembered.produced) {
                            rememberedForSelector = remembered.cards;
                        } else if (sourcePermanent && sourcePermanent->isRememberedKnown()) {
                            // An unknown memory (a chain resolved by hand, a missed write) is not an empty one:
                            // leave the set unset so the selector is refused instead of judged against a guess.
                            rememberedForSelector = sourcePermanent->getRememberedCards();
                        }
                    }
                    // MEMORY-REFS `shares...With ExiledWithSource`: the reference set is the cards the source
                    // exiled that are still in exile, read once for the whole scan. When the record can't be
                    // trusted the whole effect is refused rather than judged against a guessed set.
                    rules::CardFacts::CardSetRef exiledWithRef;
                    bool readsExiledWithSource = false;
                    if (definedSpec.form.contains(QLatin1String("ExiledWithSource"))) {
                        QSet<const Server_Card *> exiledWithSource;
                        const QString reason = effecthandlers::exiledWithSourceCards(handlerContext, exiledWithSource);
                        if (!reason.isEmpty()) {
                            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api,
                                                   reason, QStringLiteral("resolve"));
                            return reason;
                        }
                        bool namesKnown = true;
                        bool typesKnown = true;
                        exiledWithRef.names.manaValues.known = true;
                        for (const Server_Card *exiledCard : exiledWithSource) {
                            const rules::CardFacts cf = serverrules::factsOf(
                                library, const_cast<Server_Card *>(exiledCard), false, false, false);
                            rules::CardFacts::NameRef one;
                            serverrules::fillNameRefFromFacts(cf, one);
                            namesKnown = namesKnown && one.known;
                            for (const QString &name : one.names) {
                                if (!exiledWithRef.names.names.contains(name)) {
                                    exiledWithRef.names.names.append(name);
                                }
                            }
                            exiledWithRef.names.manaValues.known =
                                exiledWithRef.names.manaValues.known && one.manaValues.known;
                            for (const int value : one.manaValues.values) {
                                if (!exiledWithRef.names.manaValues.values.contains(value)) {
                                    exiledWithRef.names.manaValues.values.append(value);
                                }
                            }
                            typesKnown = typesKnown && cf.typesKnown;
                            exiledWithRef.types.typesMutable = exiledWithRef.types.typesMutable || cf.typesMutable;
                            exiledWithRef.types.changeling = exiledWithRef.types.changeling || cf.changeling;
                            for (const QString &t : cf.types) {
                                if (!exiledWithRef.types.types.contains(t)) {
                                    exiledWithRef.types.types.append(t);
                                }
                            }
                        }
                        exiledWithRef.names.known = namesKnown;
                        exiledWithRef.types.known = typesKnown;
                        readsExiledWithSource = true;
                    }
                    for (Server_Player *stackOwner : players) {
                        Server_CardZone *stackZone = stackOwner->getZones().value(ZoneNames::STACK);
                        for (Server_Card *object : stackZone ? stackZone->getCards() : QList<Server_Card *>()) {
                            if (!serverrules::exists(object)) {
                                continue;
                            }
                            rules::CardFacts facts =
                                serverrules::factsOf(library, object, stackOwner == caster, object == card, false);
                            if (definedSpec.form.contains(QLatin1String("IsRemembered"))) {
                                facts.rememberedKnown = rememberedForSelector.has_value();
                                facts.isRemembered = rememberedForSelector && rememberedForSelector->contains(object);
                            }
                            if (readsExiledWithSource) {
                                facts.exiledRef = exiledWithRef;
                            }
                            const rules::Match m = definedSpec.selector.matches(facts);
                            if (m == rules::Match::Unknown) {
                                const QString why =
                                    QStringLiteral("can't tell whether %1 matches %2; resolve it by hand")
                                        .arg(nameOf(object), defined);
                                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api,
                                                       why, QStringLiteral("resolve"));
                                return why;
                            }
                            if (m != rules::Match::Yes) {
                                continue;
                            }
                            QString why;
                            Server_Player *objectController = nullptr;
                            // The selector already told spells and ability tokens apart, so the counter may take
                            // any of them (an ability on the stack is counterable, CR 701.6a).
                            const rules::CounterKinds counterKinds =
                                rules::CounterKinds::parse(QStringLiteral("Spell,Activated,Triggered"));
                            const Legality legality =
                                stackTargetLegality(library, caster, rules::TargetSpec::parse(QStringLiteral("Card")),
                                                    QStringLiteral("Card"), object, card, objectController, why,
                                                    std::nullopt, &counterKinds);
                            if (legality == Legality::Unknown) {
                                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api,
                                                       why, QStringLiteral("resolve"));
                                return why;
                            }
                            if (legality == Legality::Legal) {
                                Target matched;
                                matched.card = object;
                                matched.controller = objectController;
                                matched.zone = QString::fromLatin1(ZoneNames::STACK);
                                counterSet.append(matched);
                            }
                        }
                    }
                    if (counterSet.isEmpty()) {
                        ++supportedEffects;
                        continue; // nothing on the stack is counterable: the counter resolves and does nothing
                    }
                } else {
                    // A2: `Defined$ TriggeredSpellAbility` counters the spell the SpellCast trigger is about;
                    // `TriggeredSourceSA` the source spell ability of the trigger's event. No arrow.
                    Server_Card *named = defined == QLatin1String("TriggeredSourceSA")
                                             ? handlerContext.triggeredSourceSa
                                             : handlerContext.triggeredSpell;
                    const bool stackForm = defined == QLatin1String("TriggeredSpellAbility") ||
                                           defined == QLatin1String("TriggeredSourceSA");
                    if (!stackForm || !named || !named->getZone() ||
                        named->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
                        if (stackForm) {
                            ++supportedEffects;
                            continue; // CR 608.2b: the spell has left the stack: the counter does nothing
                        }
                        const QString why = QStringLiteral("the spell this counters is no longer on the stack; resolve "
                                                           "it by hand");
                        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, why,
                                               QStringLiteral("resolve"));
                        return why;
                    }
                    QString why;
                    Server_Player *namedController = nullptr;
                    // TriggeredSpellAbility is always the SpellCast trigger's spell, so keep it spell-only. A
                    // TriggeredSourceSA is the event's source spell ability, which may be an ability (BecomesTarget,
                    // AbilityActivated): the trigger's own ValidSource$ limits it, so a counter on it may counter
                    // either.
                    const rules::CounterKinds counterKinds =
                        rules::CounterKinds::parse(defined == QLatin1String("TriggeredSpellAbility")
                                                       ? QStringLiteral("Spell")
                                                       : QStringLiteral("Spell,Activated,Triggered"));
                    const Legality namedLegality = stackTargetLegality(
                        library, caster, rules::TargetSpec::parse(QStringLiteral("Card")), QStringLiteral("Card"),
                        named, card, namedController, why, std::nullopt, &counterKinds);
                    if (namedLegality == Legality::Unknown) {
                        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, why,
                                               QStringLiteral("resolve"));
                        return why;
                    }
                    if (namedLegality == Legality::Illegal) {
                        ++supportedEffects;
                        continue; // a spell that can't be countered is left alone; the rest of the ability still
                                  // happens
                    }
                    Target namedTarget;
                    namedTarget.card = named;
                    namedTarget.controller = namedController;
                    namedTarget.zone = QString::fromLatin1(ZoneNames::STACK);
                    counterSet = {namedTarget};
                }
            }
            for (const Target &ctr : counterSet) {
                if (!ctr.card) {
                    return QStringLiteral("this spell targets a spell, not a player");
                }
                if (rememberSpliced && !ctr.card->getSplicedCardIds().isEmpty()) {
                    // The spliced cards stay in their owner's hand (CR 702.47a). Read before the shield below: the rest
                    // of the effect happens even when the spell can't be countered (CR 101.2). The spell keeps only
                    // ids, so the name of a card that has left the hand since is unknown: refuse rather than miss it.
                    Server_CardZone *spliceHand =
                        ctr.controller ? ctr.controller->getZones().value(ZoneNames::HAND, nullptr) : nullptr;
                    for (const int splicedId : ctr.card->getSplicedCardIds()) {
                        Server_Card *spliced = spliceHand ? spliceHand->getCard(splicedId) : nullptr;
                        if (!spliced) {
                            const QString why =
                                QStringLiteral("a card spliced onto %1 has left the hand; resolve it by hand")
                                    .arg(nameOf(ctr.card));
                            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, why,
                                                   QStringLiteral("resolve"));
                            return why;
                        }
                        if (!remembered.cards.contains(spliced)) {
                            remembered.cards.append(spliced);
                        }
                    }
                }
                // A spell that can't be countered now is not countered: the counterspell still resolves and does
                // nothing to it. Every shield condition is judged here, as the counter resolves (CR 101.2).
                const rules::Match shield = effectsupport::counterShieldMatch(game, library, players, ctr.card, card);
                if (shield == rules::Match::Yes) {
                    ++supportedEffects;
                    continue;
                }
                if (shield == rules::Match::Unknown) {
                    const QString why = QStringLiteral("can't tell whether %1 can be countered; resolve it by hand")
                                            .arg(nameOf(ctr.card));
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, why,
                                           QStringLiteral("resolve"));
                    return why;
                }
                if (const effectsupport::EventGateResult gate = effectsupport::eventGate(
                        game, library, players, rules::ReplacementSpec::CounterEvent, ctr.card, {}, {}, false, false,
                        nameOf(card), api, QStringLiteral("resolve"), card);
                    !gate.allowed()) {
                    return gate.reason;
                }
                QString destination = link.has(QStringLiteral("Destination"))
                                          ? link.param(QStringLiteral("Destination")).trimmed()
                                          : QStringLiteral("Graveyard");
                int destinationX =
                    link.param(QStringLiteral("LibraryPosition")).trimmed() == QLatin1String("-1") ? -1 : 0;
                // TopOfLibrary / BottomOfLibrary name the library's top and bottom without a LibraryPosition$.
                if (destination == QLatin1String("TopOfLibrary")) {
                    destination = QStringLiteral("Library");
                    destinationX = 0;
                } else if (destination == QLatin1String("BottomOfLibrary")) {
                    destination = QStringLiteral("Library");
                    destinationX = -1;
                }
                Step step{Step::Counter, {}, 0};
                if (link.param(QStringLiteral("RememberCounteredCMC")).trimmed() == QLatin1String("True")) {
                    // The countered spell's mana value, read while it is still on the stack, for
                    // `Count$RememberedNumber`. An ability on the stack has none, so the number stays unrecorded and a
                    // later read refuses.
                    remembered.amount.reset();
                    if (!ctr.card->isOfferedTrigger()) {
                        const rules::CardFacts countered =
                            serverrules::factsOf(library, ctr.card, ctr.controller == caster);
                        if (countered.cmcKnown) {
                            remembered.amount = countered.cmc;
                        }
                    }
                }
                if (ctr.card->isOfferedTrigger()) {
                    // CR 701.6a: a countered ability just ceases to exist. Its token leaves the stack and is destroyed;
                    // it never reaches a graveyard, so Destination$ and the graveyard replacers don't apply, and undo
                    // brings the token back from its snapshot.
                    step.destination = QString::fromLatin1(ZoneNames::GRAVE);
                    step.card = ctr.card;
                    step.controller = ctr.controller;
                    steps.append(step);
                    ++supportedEffects;
                } else {
                    step.destination = zoneFor(destination);
                    if (step.destination.isEmpty()) {
                        return QStringLiteral("Counter to %1 is not resolved by the server yet").arg(destination);
                    }
                    step.x = destinationX;
                    // CAST-OTHERS: a spell cast from another player's zone goes to its owner's zone.
                    Server_Player *owner = nullptr;
                    const QString reason = findOwner(game, ctr.card, ctr.controller, owner);
                    if (!reason.isEmpty()) {
                        return reason;
                    }
                    // A graveyard redirect (Rest in Peace) sends a countered spell to its owner's exile instead; a
                    // replacer the server can't apply, or a redirect into the library (undo can't find the new id), is
                    // manual.
                    const effectsupport::MoveVerdict counterVerdict =
                        moveVerdict(library, players, ctr.card, ctr.controller, owner, QStringLiteral("Stack"),
                                    forgeZone(step.destination), effectsupport::DiscardCause::Countered);
                    if (const Server_Card *replacer = counterVerdict.blocker ? counterVerdict.blocker
                                                      : counterVerdict.zone == QLatin1String(ZoneNames::DECK)
                                                          ? counterVerdict.redirector
                                                          : nullptr) {
                        return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
                    }
                    if (counterVerdict.redirector) {
                        step.destination = counterVerdict.zone;
                        step.x = counterVerdict.libraryPosition;
                        step.redirector = counterVerdict.redirector;
                    }
                    step.card = ctr.card;
                    step.controller = ctr.controller;
                    steps.append(step);
                    ++supportedEffects;
                }
                // RememberTargets$ True: the countered spell is the chain's remembered card (a later DelayedTrigger
                // reads its controller or the card itself as `Remembered`).
                // RememberCountered$ / RememberForCounter$ / RememberCounteredSA$ True keep the same stack object
                // for the later links (`Defined$ Remembered`, `Count$RememberedSize`).
                bool remembersThis = link.param(QStringLiteral("RememberTargets")).trimmed() == QLatin1String("True");
                for (const char *key : {"RememberCountered", "RememberForCounter", "RememberCounteredSA"}) {
                    remembersThis = remembersThis || link.param(QLatin1String(key)).trimmed() == QLatin1String("True");
                }
                if (remembersThis && !remembered.cards.contains(ctr.card)) {
                    remembered.cards.append(ctr.card);
                    remembered.produced = true;
                }
            }
        } else if (api == QLatin1String("DealDamage") || api == QLatin1String("DamageAll")) {
            // NO-PREVENTION: `NoPrevention$ True` (the damage can't be prevented): shields and prevention lines do
            // not reduce this link's damage (CR 615.12).
            damageUnpreventable =
                planPreventionStopped || link.param(QStringLiteral("NoPrevention")).trimmed() == QLatin1String("True");
            damage.clearLifelink();
            // DAMAGE-SOURCE: the permanent that set an Entered trigger off deals the damage instead of the ability's
            // source. It is read live, so it must still be on a battlefield (a source that left would need last-known
            // information the server doesn't keep, so that stays manual).
            eventSourceNamed = false;
            effectDamageSource = card->isOfferedTrigger() ? sourcePermanent : card;
            if (card->isOfferedTrigger() && !effectDamageSource) {
                // CR 113.7a / 608.2h: the trigger's source left the battlefield while it was on the stack; the card
                // in its new zone still names the damage source for events and prevention.
                effectDamageSource = effectsupport::departedOfferedSource(card);
            }
            effectDamageSourceController = caster->getPlayerId();
            if (effectDamageSource && effectDamageSource != card) {
                Server_CardZone *zone = effectDamageSource->getZone();
                auto *ownerZonePlayer = zone && zone->getName() == ZoneNames::TABLE ? zone->getPlayer() : nullptr;
                if (ownerZonePlayer) {
                    effectDamageSourceController = ownerZonePlayer->getPlayerId();
                }
            }
            resolvearms::DamageSourcePlan sourcePlan;
            {
                const resolvearms::DamageSourceInput sourceInput{
                    effectDamageSource, effectDamageSourceController,        targeted,
                    parentTargets,      skippedTargetedBefore.at(linkIndex), leaving};
                if (const QString unread = resolvearms::planDamageSource(armContext, sourceInput, link, sourcePlan);
                    !unread.isEmpty()) {
                    return unread;
                }
            }
            if (sourcePlan.skipLink) {
                continue;
            }
            effectDamageSource = sourcePlan.source;
            effectDamageSourceController = sourcePlan.controllerId;
            eventSourceNamed = sourcePlan.eventSourceNamed;
            const Server_Card *namedSource = sourcePlan.namedSource;
            const rules::CardFacts *namedLastKnown = sourcePlan.namedLastKnown;
            const bool namedSourceMine = sourcePlan.namedSourceMine;
            // RELATIVE-SOURCES: many sources, each named below as it deals its damage.
            const bool relativeSources =
                link.param(QStringLiteral("RelativeTarget")).trimmed() == QLatin1String("True");
            const QString refusal = damageRefusal(namedSource, namedSourceMine, api, namedLastKnown);
            if (!refusal.isEmpty()) {
                return refusal;
            }
            damagedByLink.clear();
            damagedPlayersByLink.clear();
            damageDealtByLink = 0;
            rememberAmountLink = link.param(QStringLiteral("RememberAmount")).trimmed() == QLatin1String("True");
            // EXCESS-DAMAGE: this link's own excess settings (each link starts clean).
            excessSVar = link.param(QStringLiteral("ExcessSVar")).trimmed();
            excessSVarCondition = link.param(QStringLiteral("ExcessSVarCondition")).trimmed();
            excessDamageTo = link.param(QStringLiteral("ExcessDamage")).trimmed();
            excessDamageCondition = link.param(QStringLiteral("ExcessDamageCondition")).trimmed();
            rememberRedirectedExcess =
                link.param(QStringLiteral("RememberRedirectedExcess")).trimmed() == QLatin1String("True");
            excessStored = 0;
            excessRedirected = 0;
            dealExcessToPlayer = nullptr;
            damageLinkRetired = retiredEffects;
            int amount = 0;
            // T8-991: a pass's `CardsDrawn` count is read for the pass player with the draws planned so far (this
            // pass's own included) added to the turn history.
            EffectPlanContext damageAmountContext = handlerContext;
            int drawnThisPass = 0;
            if (link.param(QStringLiteral("NumDmg")).trimmed() == QLatin1String("TargetedPlayer$CardsDrawn")) {
                const auto here = repeatPass.constFind(linkIndex);
                if (here != repeatPass.constEnd()) {
                    Server_Player *drawer = seg.repeatPassPlayers.value(here->first).value(here->second, nullptr);
                    if (!drawer) {
                        return QStringLiteral("this spell has no damage amount the server can read");
                    }
                    damageAmountContext.targetPlayer = drawer;
                    drawnThisPass = int(plannedDrawn.value(drawer).size()) + chainUse.drawn.value(drawer);
                    // An earlier link of the pass that moved cards into the library (a hand shuffled in) leaves more
                    // to draw than the library held when the pass was planned: the draws step asks for them all.
                    bool refilled = false;
                    for (int earlier = 0; earlier < linkIndex && earlier < supportedLinks.size(); ++earlier) {
                        refilled = refilled || linkTouchesLibrary(supportedLinks.at(earlier));
                    }
                    if (refilled) {
                        int requested = chainUse.drawn.value(drawer) + libraryLedger.drawnByEffect.value(drawer);
                        for (const Step &each : steps) {
                            if (each.kind == Step::Draw && each.players.contains(drawer)) {
                                requested += each.amount;
                            }
                        }
                        // A library still short after the refill yields only the cards it holds: the library and the
                        // hand that was shuffled into it.
                        const auto sizeOf = [&](const QString &zone) {
                            const Server_CardZone *z = drawer->getZones().value(zone);
                            return z ? int(z->getCards().size()) : 0;
                        };
                        const int available = sizeOf(ZoneNames::DECK) + sizeOf(ZoneNames::HAND);
                        drawnThisPass = qMax(drawnThisPass, qMin(requested, available));
                    }
                }
            }
            if (!effectsupport::amountOf(link, QStringLiteral("NumDmg"), damageAmountContext, &amount)) {
                return QStringLiteral("this spell has no damage amount the server can read");
            }
            amount += drawnThisPass;
            auto damagePlayers = [&](const QList<Server_Player *> &affected, int hurtAmount) {
                for (const Server_Player *p : affected) {
                    if (!p->hasLifeCounter()) {
                        return QStringLiteral("%1 has no life counter")
                            .arg(QString::fromStdString(p->getUserInfo()->name()));
                    }
                }
                // T8-543: Infect deals damage to a player as poison counters instead of life loss (CR 120.3a);
                // Wither leaves a player's damage alone.
                QList<Server_Player *> hurtNow;
                for (Server_Player *p : affected) {
                    if (const QString refused = damage.hitRefusal(p, nullptr, hurtAmount); !refused.isEmpty()) {
                        return refused;
                    }
                    if (bodyFirst) {
                        // S2b: the permanent-held redirect body replaces this damage (the gate was skipped for it).
                        effecthandlers::DamageRedirectBodyPlan body = effecthandlers::planDamageRedirectBody(
                            game, library, players, handlerContext, effectDamageSource, effectDamageSourceController, p,
                            nullptr, hurtAmount, false, effectDamageSource, linkRetired(), damageUnpreventable);
                        if (!body.refusal.isEmpty()) {
                            return body.refusal;
                        }
                        if (body.applied && rememberAmountLink) {
                            return QStringLiteral("a redirect body replaces this damage, so the damage dealt cannot be "
                                                  "remembered; resolve it by hand");
                        }
                        if (body.applied) {
                            for (const std::shared_ptr<PlannedEffect> &effect : body.effects) {
                                Step step{Step::Handler, {}, 0};
                                step.effect = effect;
                                steps.append(step);
                            }
                            useUpEffect(body.retireEffectId);
                            if (const int rest = hurtAmount - body.redirected; rest > 0) {
                                const QString reason = applyPlayerDamage({p}, rest);
                                if (!reason.isEmpty()) {
                                    return reason;
                                }
                            }
                            continue;
                        }
                        // No body matches this damage: it is dealt like any other. The gate stays skipped only
                        // because the board-wide body line it would block is not this event's replacer.
                    }
                    const effectsupport::DamageRedirect redirect =
                        effectsupport::damageRedirect(game, library, effectDamageSource, effectDamageSourceController,
                                                      p, nullptr, hurtAmount, false, linkRetired());
                    if (!redirect.refusal.isEmpty()) {
                        return redirect.refusal;
                    }
                    if (redirect.applies()) {
                        const QString reason = dealRedirected(redirect, hurtAmount);
                        if (!reason.isEmpty()) {
                            return reason;
                        }
                        continue;
                    }
                    // FX-PREVENT: a resolved Effect that prevents all of this damage.
                    if (preventedByEffect(p, nullptr, hurtAmount)) {
                        if (!effectRefusal.isEmpty()) {
                            return effectRefusal;
                        }
                        continue;
                    }
                    const int replaced = replacedByPermanents(p, nullptr, hurtAmount, false);
                    if (replaced <= 0) {
                        continue;
                    }
                    const int rest = replaced; // the player's shield was used with the other lines
                    if (rest == hurtAmount) {
                        hurtNow.append(p);
                    } else if (rest > 0) {
                        const QString reason = applyPlayerDamage({p}, rest);
                        if (!reason.isEmpty()) {
                            return reason;
                        }
                    }
                }
                if (hurtNow.isEmpty()) {
                    return QString();
                }
                return applyPlayerDamage(hurtNow, hurtAmount);
            };
            dealExcessToPlayer = [&](Server_Player *victim, int hurtAmount) {
                return damagePlayers({victim}, hurtAmount);
            };
            QString reason;
            if (relativeSources) {
                const QString valid = link.param(QStringLiteral("DamageSource")).trimmed().mid(6); // "Valid <sel>"
                const rules::ValidSelector selector = rules::ValidSelector::parse(valid);
                // Every source is picked before any damage is planned.
                QList<std::pair<Server_Card *, Server_Player *>> sources;
                for (Server_Player *p : players) {
                    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
                    for (Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
                        if (!serverrules::exists(permanent) || leaving.contains(permanent)) {
                            continue;
                        }
                        const rules::Match m = selector.matches(
                            factsOf(library, permanent, p == caster, sourcePermanent && permanent == sourcePermanent));
                        if (m == rules::Match::Unknown) {
                            const QString why = QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                                                    .arg(nameOf(permanent), valid);
                            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, {}, why,
                                                   QStringLiteral("resolve"));
                            return why;
                        }
                        if (m == rules::Match::Yes) {
                            sources.append({permanent, p});
                        }
                    }
                }
                const bool toHost = defined == QLatin1String("Enchanted");
                for (const auto &[from, controller] : sources) {
                    effectDamageSource = from;
                    effectDamageSourceController = controller->getPlayerId();
                    eventSourceNamed = true;
                    if (const QString why = damageRefusal(from, controller == caster, api); !why.isEmpty()) {
                        return why;
                    }
                    if (!toHost) {
                        reason = damagePlayers({controller}, amount);
                    } else {
                        Server_Card *host = from->getParentCard();
                        Server_CardZone *hostZone = host ? host->getZone() : nullptr;
                        auto *hostController =
                            hostZone ? qobject_cast<Server_Player *>(hostZone->getPlayer()) : nullptr;
                        if (!hostController || !serverrules::exists(host)) {
                            continue; // nothing left for this source to damage
                        }
                        reason = damageCard(host, hostController, amount);
                    }
                    if (!reason.isEmpty()) {
                        return halted ? prompts.refusal : reason;
                    }
                    damage.flushLifelink(); // each source's hits are one damage event
                }
            } else if (api == QLatin1String("DamageAll")) {
                // L6a: "each <card> target player controls": the one targeted player's permanents only.
                Server_Player *onlyPlayer = nullptr;
                if (targeted) {
                    if (allTargets.size() != 1 || !allTargets.first().player || allTargets.first().card) {
                        return QStringLiteral("DamageAll needs one targeted player; resolve it by hand");
                    }
                    onlyPlayer = allTargets.first().player;
                }
                if (link.has(QStringLiteral("ValidCards"))) {
                    const QString valid = link.param(QStringLiteral("ValidCards"));
                    // SELX: the selector's X, Y or named-value stat test is bound from this resolve's SVars.
                    rules::ValidSelector selector =
                        rules::ValidSelector::parseWithSVars(valid, handlerContext.svars, true);
                    if (!selector.isSupported()) {
                        return QStringLiteral("this selector can't be read; resolve it by hand");
                    }
                    if (const QString why = effectsupport::bindSelectorX(selector, valid, handlerContext);
                        !why.isEmpty()) {
                        return why;
                    }
                    for (Server_Player *p : players) {
                        if (onlyPlayer && p != onlyPlayer) {
                            continue;
                        }
                        Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
                        for (Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
                            if (!serverrules::exists(permanent)) {
                                continue; // PHASING
                            }
                            rules::CardFacts permanentFacts = factsOf(library, permanent, p == caster,
                                                                      sourcePermanent && permanent == sourcePermanent);
                            effectsupport::applyEffectTargetFacts(permanentFacts, handlerContext, permanent);
                            if (onlyPlayer) {
                                permanentFacts.targetPlayerKnown = true;
                                permanentFacts.controlledByTarget = true;
                            }
                            // ARCBOND: `!IsRemembered` needs the resolve's memory, or the source's stored one.
                            if (remembered.produced || !remembered.cards.isEmpty()) {
                                permanentFacts.rememberedKnown = true;
                                permanentFacts.isRemembered = remembered.cards.contains(permanent);
                            } else if (sourcePermanent && sourcePermanent->isRememberedKnown()) {
                                permanentFacts.rememberedKnown = true;
                                permanentFacts.isRemembered = sourcePermanent->getRememberedCards().contains(permanent);
                            }
                            effectsupport::applyRememberedPlayers(permanentFacts, &remembered, p);
                            effectsupport::applySpellChosenType(permanentFacts,
                                                                &remembered); // the colour this spell chose
                            if (caster && caster->getGame()) {
                                // Q1c: `blockingSource` / `blockedBySource` read the source's combat entry.
                                serverrules::fillCombatRelations(permanentFacts, permanent, sourcePermanent, nullptr,
                                                                 caster->getGame()->getCombat(), caster,
                                                                 &remembered.cards);
                            }
                            const rules::Match m = selector.matches(permanentFacts);
                            if (m == rules::Match::Unknown) {
                                return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                                    .arg(nameOf(permanent), valid);
                            }
                            if (m == rules::Match::Yes) {
                                reason = damageCard(permanent, p, amount);
                                if (!reason.isEmpty()) {
                                    return halted ? prompts.refusal : reason;
                                }
                            }
                        }
                    }
                }
                if (link.has(QStringLiteral("ValidPlayers"))) {
                    reason =
                        damagePlayers(definedPlayers(link.param(QStringLiteral("ValidPlayers")).trimmed()), amount);
                }
            } else if (targeted && link.has(QStringLiteral("DividedAsYouChoose"))) {
                // Divided damage: the caster splits the total among the targets (at least 1 each) through a DIVIDE
                // prompt. One target takes it all without asking. Answers are replayed like any other prompt.
                int total = 0;
                if (!effectsupport::amountOf(link, QStringLiteral("DividedAsYouChoose"), handlerContext, &total) ||
                    total < 0) {
                    return QStringLiteral("this spell has no divided amount the server can read");
                }
                QList<Target> hit;
                for (const Target &each : allTargets) {
                    if (each.card || each.player) {
                        hit.append(each);
                    }
                }
                if (hit.size() > total) {
                    return QStringLiteral(
                               "%1 targets share only %2 damage, but each needs at least 1; resolve it by hand")
                        .arg(hit.size())
                        .arg(total);
                }
                QList<int> split;
                if (!divideAmong(hit, total, QStringLiteral("damage"), split)) {
                    return prompts.refusal; // empty when cursor->needed holds the question to ask
                }
                for (int i = 0; i < hit.size() && i < split.size(); ++i) {
                    if (hit[i].card) {
                        reason = damageCard(hit[i].card, hit[i].controller, split[i]);
                        if (!reason.isEmpty()) {
                            return halted ? prompts.refusal : reason;
                        }
                    } else if (split[i] > 0) {
                        if (!hit[i].player->hasLifeCounter()) {
                            return QStringLiteral("%1 has no life counter").arg(hit[i].player->getPlayerName());
                        }
                        if (const QString refused = damage.hitRefusal(hit[i].player, nullptr, split[i]);
                            !refused.isEmpty()) {
                            return refused;
                        }
                        const effectsupport::DamageRedirect redirect = effectsupport::damageRedirect(
                            game, library, effectDamageSource, effectDamageSourceController, hit[i].player, nullptr,
                            split[i], false, linkRetired());
                        if (!redirect.refusal.isEmpty()) {
                            return redirect.refusal;
                        }
                        if (redirect.applies()) {
                            reason = dealRedirected(redirect, split[i]);
                            if (!reason.isEmpty()) {
                                return halted ? prompts.refusal : reason;
                            }
                            continue;
                        }
                        if (preventedByEffect(hit[i].player, nullptr, split[i])) {
                            if (!effectRefusal.isEmpty()) {
                                return effectRefusal;
                            }
                            continue;
                        }
                        const int replaced = replacedByPermanents(hit[i].player, nullptr, split[i], false);
                        if (replaced <= 0) {
                            continue;
                        }
                        const int rest = replaced; // the player's shield was used with the other lines
                        if (rest <= 0) {
                            continue;
                        }
                        const QString reason = applyPlayerDamage({hit[i].player}, rest);
                        if (!reason.isEmpty()) {
                            return reason;
                        }
                    }
                }
            } else if (targeted || earliertargets::names(defined)) {
                // Every arrow's target takes the damage (Defined$ Targeted: the earlier link's, still in allTargets):
                // cards one by one, then the players together.
                QList<Server_Player *> hurtPlayers;
                // DIVIDE-EVENLY: the total is shared by the targets still legal now, rounded down.
                if (link.has(QStringLiteral("DivideEvenly"))) {
                    const auto hit = std::count_if(allTargets.cbegin(), allTargets.cend(),
                                                   [](const Target &each) { return each.card || each.player; });
                    amount = hit > 0 ? amount / static_cast<int>(hit) : 0;
                }
                for (const Target &each : allTargets) {
                    if (each.card) {
                        reason = damageCard(each.card, each.controller, amount);
                        if (!reason.isEmpty()) {
                            return halted ? prompts.refusal : reason;
                        }
                    } else if (each.player) {
                        hurtPlayers.append(each.player);
                    }
                }
                if (!hurtPlayers.isEmpty() && (amount > 0 || !link.has(QStringLiteral("DivideEvenly")))) {
                    reason = damagePlayers(hurtPlayers, amount);
                }
            } else if (rules::DefinedSpec::isAttackedDefenderForm(defined)) {
                // The attacked player, or the planeswalker it attacks instead (a planeswalker's controller is not
                // hurt). A battle, or a record without the attack, is dealt by hand.
                if (!card->isOfferedTrigger() || card->getOfferedEvent().defendingPlayer < 0) {
                    return QStringLiteral("there is no attack to read the defender from; deal the damage by hand");
                }
                const TriggerEventRecord &attack = card->getOfferedEvent();
                auto *defender = qobject_cast<Server_Player *>(game->getPlayers().value(attack.defendingPlayer));
                if (attack.defendingCardId >= 0 && !attack.defendingIsPlaneswalker) {
                    return QStringLiteral("the attacked permanent is a battle; deal the damage by hand");
                }
                if (attack.defendingCardId >= 0) {
                    Server_CardZone *table = defender ? defender->getZones().value(ZoneNames::TABLE) : nullptr;
                    Server_Card *walker = table ? table->getCard(attack.defendingCardId) : nullptr;
                    if (walker && serverrules::exists(walker)) {
                        reason = damageCard(walker, defender, amount);
                    }
                } else if (defender && !defender->getConceded()) {
                    reason = damagePlayers({defender}, amount);
                }
            } else if (Target hit; resolvearms::triggeredTargetPermanent(armContext, defined, hit)) {
                if (hit.card) {
                    reason = damageCard(hit.card, hit.controller, amount);
                }
            } else {
                // DAMAGE-DEFINED: Self, Enchanted, Equipped, Remembered, TriggeredCard, TriggeredAttacker; false
                // falls back to the player-named forms (You, Opponent, ...).
                QList<EffectTarget> definedCards;
                QString definedReason;
                // FOREACH-OPPONENT: remembered players with no remembered card are the ones damaged (the opponents
                // whose coin flip lost).
                const bool rememberedPlayersOnly =
                    defined == QLatin1String("Remembered") && remembered.playersProduced && !remembered.produced;
                if (!rememberedPlayersOnly &&
                    resolvearms::resolveDamageDefinedCards(armContext, defined, definedCards, definedReason)) {
                    if (!definedReason.isEmpty()) {
                        return definedReason;
                    }
                    if (link.has(QStringLiteral("DividerOnResolution"))) {
                        // DIVIDER-ON-RESOLUTION: the decider (the parent target's controller) may decline, then
                        // divides the amount among the cards as this resolves (any number of them, none included).
                        // Support admits only ParentTargetedController for both, so the controller is read here.
                        Server_Player *decider = handlerContext.parentTargetController;
                        if (!decider) {
                            const QString why =
                                QStringLiteral("who divides this damage can't be told; deal it by hand");
                            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api,
                                                   why, QStringLiteral("resolve"));
                            return why;
                        }
                        QList<Target> hit;
                        for (const EffectTarget &each : definedCards) {
                            if (each.card && serverrules::exists(each.card)) {
                                Target t;
                                t.card = each.card;
                                t.controller = each.controller;
                                hit.append(t);
                            }
                        }
                        if (hit.isEmpty() || amount <= 0) {
                            definedCards.clear(); // nothing to divide among: nobody is asked
                        } else {
                            PromptSpec may;
                            may.kind = PromptSpec::Confirm;
                            may.responderId = decider->getPlayerId();
                            may.text = QStringLiteral("Do you want to deal %1 damage divided among the remembered "
                                                      "creatures for %2?")
                                           .arg(amount)
                                           .arg(nameOf(card));
                            may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                                           {QStringLiteral("no"), QStringLiteral("No")}};
                            QStringList mayKeys;
                            if (!handlerContext.ask(may, mayKeys)) {
                                return prompts.refusal; // empty when the cursor holds the question
                            }
                            definedCards.clear();
                            if (mayKeys.value(0) == QLatin1String("yes")) {
                                QList<int> split;
                                if (!divideAmong(hit, amount, QStringLiteral("damage"), split, decider, 0)) {
                                    return prompts.refusal;
                                }
                                for (int i = 0; i < hit.size() && i < split.size(); ++i) {
                                    if (split[i] > 0) {
                                        reason = damageCard(hit[i].card, hit[i].controller, split[i]);
                                        if (!reason.isEmpty()) {
                                            return halted ? prompts.refusal : reason;
                                        }
                                    }
                                }
                            }
                        }
                    }
                    for (const EffectTarget &each : definedCards) {
                        reason = damageCard(each.card, each.controller, amount);
                        if (!reason.isEmpty()) {
                            return halted ? prompts.refusal : reason;
                        }
                    }
                } else {
                    reason = damagePlayers(definedPlayers(defined), amount);
                }
            }
            damageLinkRetired.reset();
            if (!reason.isEmpty()) {
                return halted ? prompts.refusal : reason;
            }
            // EXCESS-DAMAGE: the link's totals are readable by the links after it (even 0: a Branch on the SVar
            // takes its false arm), and RememberRedirectedExcess$ remembers the redirected part as a number.
            if (!excessSVar.isEmpty()) {
                handlerContext.setSVar(excessSVar, QStringLiteral("Number$%1").arg(excessStored));
            }
            if (rememberRedirectedExcess) {
                remembered.amount = excessRedirected;
                remembered.produced = true;
            }
            if (const QString dying = resolvearms::planDyingExile(armContext, link); !dying.isEmpty()) {
                return dying;
            }
            resolvearms::rememberDamaged(armContext, link, damagedByLink, damagedPlayersByLink);
            if (link.param(QStringLiteral("RememberAmount")).trimmed() == QLatin1String("True")) {
                // RememberAmount$ True: the damage this link really dealt is the remembered number
                // (`Count$RememberedNumber`), a known 0 when prevention left nothing.
                remembered.produced = true;
                remembered.amount = remembered.amount.value_or(0) + damageDealtByLink;
            }
            damage.flushLifelink(); // one life gain for all the damage this source dealt in the link
            ++supportedEffects;
        } else if (api == QLatin1String("PutCounter") || api == QLatin1String("RemoveCounter") ||
                   api == QLatin1String("PutCounterAll")) {
            const std::function<QString(int)> blockedCheck = blocked;
            const std::function<bool(const QList<Target> &, int, const QString &, QList<int> &)> divide =
                [&](const QList<Target> &hit, int total, const QString &what, QList<int> &split) {
                    return divideAmong(hit, total, what, split);
                };
            resolvearms::CounterPlanService counterService{steps, leaving, blockedCheck, divide,
                                                           ask,   prompts, target,       allTargets};
            if (const std::optional<QString> refused =
                    resolvearms::planCounterArm(link, api, handlerContext, counterService)) {
                return *refused;
            }
            ++supportedEffects;
        } else if (api == QLatin1String("Token") &&
                   (!targeted || countsTargetedPlayers || tokenOwnerReadsTarget(link, handlerContext.svars))) {
            const std::function<bool(int)> onlyMakesTokensFn = onlyMakesTokens;
            resolvearms::TokenArmState tokenState{tokenBatcher, leaving, repeatPass, onlyMakesTokensFn,
                                                  tokenImprintPending};
            resolvearms::ArmOutcome tokenOutcome;
            const QString tokenReason =
                resolvearms::planTokenArm(armContext, link, countsTargetedPlayers, tokenState, linkIndex, tokenOutcome);
            if (tokenOutcome == resolvearms::ArmOutcome::Return) {
                return tokenReason;
            }
            ++supportedEffects;
        } else if ((api == QLatin1String("Discard") || api == QLatin1String("Sacrifice")) &&
                   (!targeted || target.player)) {
            resolvearms::ArmOutcome outcome;
            const QString armReason =
                resolvearms::planDiscardSacrificeArm(armContext, link, api, defined, targeted, outcome);
            if (outcome == resolvearms::ArmOutcome::Return) {
                return armReason;
            }
            for (int i = stepsBeforeLink; i < int(steps.size()); ++i) {
                for (const Server_Card *each : steps.at(i).discarded) {
                    plannedDiscarded.insert(each);
                }
            }
            if (outcome == resolvearms::ArmOutcome::Break) {
                restoreChangedIfNoStep();
                break;
            }
        } else if ((api == QLatin1String("Pump") &&
                    (targeted || link.has(QStringLiteral("Defined")) || !link.has(QStringLiteral("ValidCard")))) ||
                   (api == QLatin1String("PumpAll"))) {
            // An amount that counts the caster's counters of a kind an earlier step gives (Razorfield Ripper's energy)
            // is read before that step has run: the players do it.
            for (int before = seg.startLinkIndex; before < linkIndex; ++before) {
                const rules::ScriptAbility &gives = supportedLinks.at(before);
                const QString kind = gives.param(QStringLiteral("CounterType")).trimmed();
                if (gives.api != QLatin1String("PutCounter") || kind.isEmpty()) {
                    continue;
                }
                static const QRegularExpression ownCounters(QStringLiteral("YourCounters([A-Za-z]+)"));
                for (const char *key : {"NumAtt", "NumDef"}) {
                    QString amount = link.param(QString::fromLatin1(key)).trimmed();
                    amount.remove(QLatin1Char('+'));
                    const QRegularExpressionMatch counted = ownCounters.match(face.svars.value(amount));
                    if (counted.hasMatch() &&
                        rules::playerCounterKey(counted.captured(1)) == rules::playerCounterKey(kind)) {
                        const QString why = QStringLiteral("this pump counts %1 counters that an earlier part of it "
                                                           "gives; resolve it by hand")
                                                .arg(kind.toLower());
                        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, api, why,
                                               QStringLiteral("resolve"));
                        return why;
                    }
                }
            }
            resolvearms::ArmOutcome outcome;
            const QString armReason = resolvearms::planPumpArm(armContext, link, api, targeted, outcome);
            if (outcome == resolvearms::ArmOutcome::Return) {
                return halted ? prompts.refusal : armReason; // PUMP-PARAMS: KWChoice asked a question
            }
            if (outcome == resolvearms::ArmOutcome::Break) {
                restoreChangedIfNoStep();
                break;
            }
        } else if (targeted) {
            return QStringLiteral("%1 with a target is not resolved by the server yet").arg(api);
        } else if (api != QLatin1String("Cleanup")) {
            return QStringLiteral("%1 is not resolved by the server yet").arg(api);
        }
        restoreChangedIfNoStep();
        deferTokenFightLinkSteps();
    }
    flushDeferredTokens();
    flushGuard(); // F1-5: the last link's steps get their guard
    const QList<int> pendingFightGroups = deferredTokenFightSteps.keys();
    for (int group : pendingFightGroups) {
        flushDeferredTokenFights(group);
    }
    flushArmCleanups();
    // P3b: the Effect exiles itself after its static body ran; undo puts the Effect back.
    if (seg.retireOfferedEffect && pausedAtLink < 0) {
        Step retire{Step::Handler, {}, 0};
        retire.effect = std::make_shared<RetireEffectEffect>(game, rules::effectIdOfOffer(card->getOfferedTrigger()));
        steps.append(retire);
        ++supportedEffects;
    }
    // F3-4: a permanent whose other ability reads what this chain remembered keeps it. The write is the last planned
    // step, so the cards are recorded where this resolve left them. Refused chains never get here (see
    // noteRefusedRemember).
    if (!seg.planOnly && pausedAtLink < 0 && !syntheticInitiativeOffer && sourcePermanent &&
        sourcePermanent->getZone() && sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE) &&
        !conditionLapsed && !fizzled && !choiceResolvedToNoOp) {
        const rules::MemoryUse use = rules::memoryUseOf(face);
        // A `Static$ True` TurnBegin chain of Cleanup links forgets what the permanent kept (the parser lets it
        // through only when the face reads stored memory, see clearsStoredMemory).
        bool forgetsStoredMemory = false;
        const int offeredLine = card->isOfferedTrigger() && !card->isOfferedAbility() ? card->getOfferedTrigger() : -1;
        const bool printedTurnBeginLine = offeredLine >= 0 && offeredLine < face.triggers.size() &&
                                          face.triggers[offeredLine].api == QLatin1String("TurnBegin");
        if (use.persistsRemembered && remembered.cleared && !remembered.produced && printedTurnBeginLine &&
            firstLink.api == QLatin1String("Cleanup")) {
            forgetsStoredMemory = true;
        }
        if (use.persistsRemembered && (forgetsStoredMemory || rules::chainRemembers(face, firstLink))) {
            if (sourcePermanent->isRememberedMissed() || use.writerUnsupported) {
                // already unknown for good: nothing to write, and forgetting it again changes nothing
                if (forgetsStoredMemory) {
                    ++supportedEffects;
                }
            } else {
                const auto addStep = [&steps](const std::shared_ptr<PlannedEffect> &effect) {
                    Step step{Step::Handler, {}, 0};
                    step.effect = effect;
                    steps.append(step);
                };
                if (remembered.cleared) {
                    addStep(effecthandlers::makeRememberEffect(sourcePermanent, {}, {},
                                                               effecthandlers::RememberMode::Clear));
                    if (forgetsStoredMemory) {
                        ++supportedEffects;
                    }
                }
                if (remembered.produced || !remembered.pendingTokenGroups.isEmpty()) {
                    QList<int> playerIds;
                    for (const Server_Player *each : remembered.players) {
                        playerIds.append(each->getPlayerId());
                    }
                    const bool known = sourcePermanent->isRememberedKnown() || remembered.cleared;
                    const effecthandlers::RememberMode mode =
                        known ? effecthandlers::RememberMode::Append : effecthandlers::RememberMode::Replace;
                    if (remembered.pendingTokenGroups.isEmpty()) {
                        addStep(effecthandlers::makeRememberEffect(sourcePermanent, remembered.cards, playerIds, mode));
                    } else { // the tokens exist only once the plan runs
                        addStep(std::make_shared<RememberWithTokensEffect>(sourcePermanent, remembered.cards, playerIds,
                                                                           remembered.pendingTokenGroups, mode));
                    }
                }
            }
        }
    }
    const int plannedLinkSteps = int(steps.size()); // the lethal pass and what follows it come after these
    const bool pausing = pausedAtLink >= 0;
    seg.pausedOut = pausing;

    if (seg.isResume || seg.planOnly || optionalRepeatSeen) {
        for (Step &step : steps) {
            if (step.kind != Step::Discard || step.players.isEmpty()) {
                continue;
            }
            Server_Player *picker = step.players.first();
            for (const Server_Card *c : step.discarded) {
                if (step.discardRedirects.contains(c->getId())) {
                    continue;
                }
                const effectsupport::MoveVerdict verdict = moveVerdict(
                    library, players, c, picker, picker, QStringLiteral("Hand"), QStringLiteral("Graveyard"),
                    step.causeControllerId >= 0 ? effectsupport::DiscardCause::Effect
                                                : effectsupport::DiscardCause::Unknown,
                    false, {}, step.causeControllerId);
                const bool madness = verdict.redirector == c && verdict.zone == QLatin1String(ZoneNames::EXILE);
                if (!verdict.blocker && verdict.redirector && !madness &&
                    verdict.zone == QLatin1String(ZoneNames::EXILE)) {
                    // A plain "exile it instead" (Rest in Peace) is followed, so the resolve isn't left half done.
                    resolvearms::DiscardRedirect redirect;
                    redirect.zone = verdict.zone;
                    redirect.madness = false;
                    step.discardRedirects.insert(c->getId(), redirect);
                    continue;
                }
                if (verdict.blocker || (verdict.redirector && !madness)) {
                    if (seg.paused) {
                        seg.paused->redirected = true;
                    }
                    return QStringLiteral("a replacement effect changes where discarded cards go");
                }
            }
        }
    }

    if (!definedRefusal.isEmpty()) {
        return definedRefusal;
    }
    if (supportedEffects == 0 && !choiceResolvedToNoOp && !fizzled) {
        if (!firstUnmodelledReason.isEmpty()) {
            return firstUnmodelledReason;
        }
        if (support.vetoed) {
            gaplog::noteResolveGaps(game, support.vetoReasons, card->getName(), QStringLiteral("veto"), {},
                                    QStringLiteral("resolve"));
            return QStringLiteral("this card has effects the server does not automate (%1)")
                .arg(support.vetoReasons.join(QStringLiteral(", ")));
        }
        // A chain made only of TargetOnly links chooses its targets and has nothing left to do: it resolves as a
        // no-op (Indicate). A later link that needs the choice but is unsupported leaves reasons or skipped warnings,
        // so it is refused below with that link named instead of being treated as a no-op.
        const rules::ScriptAbility &stalled = supportedLinks.isEmpty() ? seg.firstLink : supportedLinks.first();
        const QString stalledKind = stalled.kind.isEmpty() ? QStringLiteral("link") : stalled.kind;
        const QString fullReasonText = fullReasons.join(QStringLiteral(", "));
        const bool onlyTargetOnlyLinks =
            fullReasonText.isEmpty() && skippedWarnings.isEmpty() && !supportedLinks.isEmpty() &&
            std::all_of(supportedLinks.cbegin(), supportedLinks.cend(),
                        [](const rules::ScriptAbility &each) { return each.api == QLatin1String("TargetOnly"); });
        if (onlyTargetOnlyLinks) {
            ++supportedEffects;
        } else if (!fullReasonText.isEmpty()) {
            gaplog::noteResolveGaps(game, fullReasons, card->getName(), stalledKind, {}, QStringLiteral("resolve"));
            return QStringLiteral("not automated yet (%1)").arg(fullReasonText);
        } else {
            const QString why = !skippedWarnings.isEmpty() ? skippedWarnings.join(QStringLiteral("; "))
                                : lastPlannedApi.isEmpty() ? QStringLiteral("no supported effect was planned")
                                                           : QStringLiteral("%1 planned no step").arg(lastPlannedApi);
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), stalledKind,
                                   lastPlannedApi, why, QStringLiteral("resolve"));
            return QStringLiteral("not automated yet (%1)").arg(why);
        }
    }
    if (pausing && spellPlaced) {
        return QStringLiteral("%1 puts itself onto the battlefield; resolve it by hand").arg(nameOf(card));
    }

    // A stored answer whose question was skipped (the offered target is gone, so no prompt was built) is stale:
    // refuse it at pick time instead of leaving it unused or resolving past it.
    if (prompts.hasUnusedAnswers()) {
        return QStringLiteral("an earlier answer no longer fits the board; resolve it by hand");
    }
    if (seg.planOnly) {
        if (!pausing && !card->isOfferedTrigger() && !spellPlaced) {
            Server_Player *spellOwner = caster;
            if (!card->getDestroyOnZoneChange()) {
                if (const QString reason = findOwner(game, card, caster, spellOwner); !reason.isEmpty()) {
                    return reason;
                }
            }
            const effectsupport::MoveVerdict checkVerdict = moveVerdict(
                library, players, card, caster, spellOwner, QStringLiteral("Stack"), QStringLiteral("Graveyard"));
            if (const Server_Card *replacer = checkVerdict.blocker ? checkVerdict.blocker
                                              : checkVerdict.zone == QLatin1String(ZoneNames::DECK)
                                                  ? checkVerdict.redirector
                                                  : nullptr) {
                return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
            }
        }
        return {};
    }

    // Lethal damage: state-based actions are only checked once the whole chain is done, so creatures with
    // marked + new damage at or above their toughness leave in one last step, which undo brings back.
    struct Flag
    {
        Server_Card *card;
        QString reason;
    };
    QList<Flag> flags;
    QSet<const Server_Card *> killed;
    QHash<const Server_Card *, int> lethalAt; // #3057: the damage each creature planned to die needs
    if (!pausing) {
        if (seg.isResume) {
            for (const auto &prior : seg.priorDealt) {
                Server_Card *creature = prior.first.data();
                if (!creature || !creature->getZone() ||
                    creature->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
                    continue;
                }
                auto *ctrl = qobject_cast<Server_Player *>(creature->getZone()->getPlayer());
                if (ctrl && !damageOrder.contains(creature)) {
                    damageOrder.append(creature);
                    damageController.insert(creature, ctrl);
                }
            }
        }
        lethalPhase = true;
        Step lethal{Step::LeaveBattlefield, {}, 0};
        lethal.destroyed = true; // #2269: lethal damage or deathtouch destroys (CR 704.5g-h)
        for (Server_Card *creature : damageOrder) {
            int toughness = 0;
            const int total = creature->getDamage() + plannedDamage.value(creature);
            const bool toughnessKnown = toughnessOf(library, creature, toughness);
            if (toughnessKnown && handlerContext.plannedPtDelta) {
                // A +1/+1 counter or a pump an earlier link of this resolve planned counts (their steps have run by
                // the time the damage is checked). The counters a link takes off are already in plannedCounterLoss.
                int power = 0;
                int planned = 0;
                handlerContext.plannedPtDelta(creature, power, planned, true);
                toughness += planned;
            }
            const int effectiveToughness = toughness - plannedCounterLoss.value(creature);
            const bool deathtouch = damage.deathtouchDamaged.contains(creature);
            // A damage replacement that put -1/-1 counters on the creature leaves it with no marked damage but can
            // still bring its toughness to 0; plannedPtDelta has already counted those counters.
            const creaturedamage::LethalVerdict verdict =
                toughnessKnown && (total > 0 || deathtouch || damageCounterCards.contains(creature))
                    ? creaturedamage::lethalVerdict(library, creature, total, effectiveToughness,
                                                    plannedMaxSingle.value(creature), deathtouch)
                    : creaturedamage::LethalVerdict::Survives;
            if (!toughnessKnown) {
                flags.append({creature, QStringLiteral("its toughness is not known")});
            } else if (verdict == creaturedamage::LethalVerdict::SingleSourceShort) {
                // Ogre Enforcer: only one source's damage counts. Damage marked before this plan has no recorded
                // source, so that case is left to the players with a notice.
                if (creature->getDamage() > 0) {
                    flags.append({creature, QStringLiteral("the source of the damage already on it is not known")});
                }
            } else if (verdict == creaturedamage::LethalVerdict::Lethal) {
                // F2-7: the toughness shown still counts the +1/+1 counters this plan takes off.
                // For Deathtouch lethal damage any damage dealt is enough; keep the threshold at the damage this
                // plan added so an unexecuted guarded step still leaves the creature alive.
                lethalAt.insert(creature, deathtouch ? qMax(1, total) : toughness - plannedCounterLoss.value(creature));
                if (isIndestructible(library, creature)) {
                    flags.append({creature, QStringLiteral("it is indestructible")});
                } else if (const DestructionSave save =
                               destructionSave(game, library, damageController.value(creature), creature, true, false);
                           save.kind == DestructionSave::Ambiguous) {
                    return save.reason;
                } else if (save.kind == DestructionSave::Umbra) {
                    if (const QString twice = leavePlanner.claimSave(creature, false); !twice.isEmpty()) {
                        return twice;
                    }
                    regenerateSteps.append(
                        umbraStep(creature, damageController.value(creature), save.umbra, save.sacrifice));
                } else if (save.kind == DestructionSave::Regenerate) {
                    if (const QString twice = leavePlanner.claimSave(creature, false, true); !twice.isEmpty()) {
                        return twice;
                    }
                    Step regen{Step::Regenerate, {}, 0};
                    regen.card = creature;
                    regen.controller = damageController.value(creature);
                    regenerateSteps.append(regen);
                } else if (hasRegenerate(library, creature)) {
                    flags.append({creature, QStringLiteral("it can regenerate")});
                } else {
                    const QString reason =
                        resolvearms::leaveOrExile(armContext, creature, damageController.value(creature), lethal);
                    if (reason.isEmpty()) {
                        killed.insert(creature);
                    } else {
                        flags.append({creature, reason});
                    }
                }
            }
        }
        if (!lethal.cards.isEmpty()) {
            steps.append(lethal);
        }
        for (const Step &regen : regenerateSteps) {
            steps.append(regen);
        }
    }

    for (const Step &redirected : redirectedSteps) { // the lethal pass's; each link's went with the link
        steps.append(redirected);
    }
    // BOON: the trigger of a boon Effect has resolved; the Effect is used up with its last use (BoonAmount$ N
    // offers N times, and the offer marks the entry fired when it spends the last one). The step is last, so undo
    // restores the Effect after the trigger's own steps are taken back.
    if (!pausing && card->isOfferedTrigger() && rules::isEffectTriggerOffer(card->getOfferedTrigger())) {
        const int boonId = rules::effectIdOfOffer(card->getOfferedTrigger());
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (entry.id == boonId && entry.boon && entry.fired) {
                Step retire{Step::Handler, {}, 0};
                retire.effect = std::make_shared<RetireEffectEffect>(game, boonId);
                steps.append(retire);
                break;
            }
        }
    }

    // The spell itself goes from the stack to the graveyard (offered triggers are ability tokens, not spells).
    effectsupport::MoveVerdict spellVerdict;
    bool flashbackExile = false;
    bool omenToLibrary = false;  // CR 702.177: a resolved Omen goes to its owner's library, nothing else moves it
    bool adventureExile = false; // FACES-S: an adventure half that resolved is exiled "on an adventure"
    Server_Player *spellOwner = caster; // CAST-OTHERS: a card cast from another player's exile goes back to them
    if (!card->isOfferedTrigger() && !spellPlaced && !card->getDestroyOnZoneChange()) {
        if (const QString reason = findOwner(game, card, caster, spellOwner); !reason.isEmpty()) {
            return reason;
        }
    }
    QList<std::shared_ptr<PlannedEffect>> spellFollowUp;
    if (!pausing && !card->isOfferedTrigger()) {
        const effectsupport::MoveFollowUpPlanner planSpellFollowUp = [&](const effectsupport::MoveFollowUp &body) {
            return effecthandlers::planMoveBodyFollowUp(game, library, players, ask, body, caster, spellOwner,
                                                        spellFollowUp);
        };
        spellVerdict =
            moveVerdict(library, players, card, caster, spellOwner, QStringLiteral("Stack"),
                        spellPlaced ? QStringLiteral("Battlefield") : QStringLiteral("Graveyard"),
                        fizzled ? effectsupport::DiscardCause::Countered : effectsupport::DiscardCause::Unknown, false,
                        planSpellFollowUp);
        // A spell put on the top or bottom of its library is found again by its new id; one shuffled in stays manual.
        if (const Server_Card *replacer = spellVerdict.blocker ? spellVerdict.blocker
                                          : spellVerdict.zone == QLatin1String(ZoneNames::DECK) && spellVerdict.shuffle
                                              ? spellVerdict.redirector
                                              : nullptr) {
            return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
        }
        // CAST-OPTION: a spell whose chosen option exiles it as it leaves the stack (Flashback, Harmonize, Jump-start,
        // Aftermath, Beam me up), or one a Play marked ReplaceGraveyard$ Exile, is exiled instead of going to the
        // graveyard. The record on the spell decides; the card's keywords are not read here.
        if (!spellPlaced && (card->getCastOptionExilesOnLeave() || card->getExileInsteadOfGrave()) &&
            !(spellVerdict.redirector && spellVerdict.zone == QLatin1String(ZoneNames::EXILE))) {
            spellVerdict.redirector = nullptr;
            spellVerdict.zone = ZoneNames::EXILE;
            spellFollowUp.clear();
            flashbackExile = true;
        }
        if (!spellPlaced && !fizzled && !flashbackExile && !card->getDestroyOnZoneChange() && !card->getFaceDown() &&
            seg.choiceAlternateMode == QLatin1String("Adventure") && seg.choiceFaceIndex == 1 &&
            !spellVerdict.redirector) {
            spellVerdict.zone = ZoneNames::EXILE;
            spellFollowUp.clear();
            adventureExile = true;
        }
        if (!spellPlaced && !fizzled && !flashbackExile && !card->getDestroyOnZoneChange() && !card->getFaceDown() &&
            seg.choiceAlternateMode == QLatin1String("Omen") && seg.choiceFaceIndex == 1 && !spellVerdict.redirector) {
            omenIntoLibrary(spellVerdict); // CR 702.177: the resolved Omen is shuffled into its owner's library
            spellFollowUp = {effecthandlers::makeShuffleEffect(spellOwner)};
            omenToLibrary = true;
        }
    }

    // ALT-S3: a spell whose Buyback cost was paid returns to its owner's hand instead of the graveyard. Flashback's
    // exile wins; a spell that is a copy has nothing to return; a replacement that already moves it is left to the
    // player.
    bool buybackToHand = false;
    if (!pausing && !card->isOfferedTrigger() && !spellPlaced && !flashbackExile && !adventureExile && !omenToLibrary &&
        !fizzled && card->isBuybackPaid() && !card->getDestroyOnZoneChange()) {
        if (spellVerdict.redirector) {
            return QStringLiteral("%1 changes where the spell goes and it has Buyback; resolve it by hand")
                .arg(nameOf(spellVerdict.redirector));
        }
        buybackToHand = true;
        spellVerdict.zone = ZoneNames::HAND;
    }

    // TGT-NONE: "Exile CARDNAME" as the last link: the resolved spell goes to exile instead of the graveyard. Flashback
    // already exiles it; Buyback's hand return wins over nothing (the script exiles it, so the two are manual
    // together).
    bool spellToExile = false;
    if (!pausing && spellSelfExile && !card->isOfferedTrigger() && !spellPlaced && !flashbackExile && !adventureExile &&
        !omenToLibrary && !fizzled && !card->getDestroyOnZoneChange()) {
        if (buybackToHand) {
            return QStringLiteral("%1 exiles itself and it has Buyback; resolve it by hand").arg(nameOf(card));
        }
        spellVerdict =
            moveVerdict(library, players, card, caster, spellOwner, QStringLiteral("Stack"), QStringLiteral("Exile"));
        if (spellVerdict.blocker || spellVerdict.redirector) {
            const Server_Card *replacer = spellVerdict.blocker ? spellVerdict.blocker : spellVerdict.redirector;
            return QStringLiteral("%1 changes where the spell goes and it exiles itself; resolve it by hand")
                .arg(nameOf(replacer));
        }
        spellToExile = true;
        spellVerdict.zone = ZoneNames::EXILE;
    }

    // KW-REBOUND (CR 702.88): a spell cast from its caster's hand that resolves is exiled with a REBOUND counter; the
    // card's own upkeep trigger (CardScript::parse) offers the free cast. A countered or fizzled spell, a copy, and a
    // spell cast from another zone take the usual route. Another exile or a Buyback return stays manual.
    // KW-PARADIGM (CR 702.192a): any resolving Paradigm spell (a cast copy too, whoever owns the card) arms the
    // caster's rest-of-game trigger for its name, unless the caster already has it; a real card is also exiled.
    // A Flashback/Harmonize/Jump-start or ReplaceGraveyard$ Exile cast still arms it (that exile is already done).
    const bool paradigmArm = !pausing && !card->isOfferedTrigger() && !spellPlaced && !adventureExile &&
                             !omenToLibrary && !fizzled && !card->getFaceDown() &&
                             face.keywords.contains(QStringLiteral("Paradigm"));
    if (!pausing && !card->isOfferedTrigger() && !spellPlaced && !flashbackExile && !adventureExile && !omenToLibrary &&
        !fizzled && !card->getDestroyOnZoneChange() && !card->getFaceDown() &&
        ((card->getCastFromZone() == QLatin1String(ZoneNames::HAND) &&
          face.keywords.contains(QStringLiteral("Rebound"))) ||
         paradigmArm)) {
        // KW-PARADIGM: the same exile, from any zone, into its owner's exile.
        const bool paradigmExile = paradigmArm;
        const char *keywordName = paradigmExile ? "Paradigm" : "Rebound";
        if (buybackToHand || spellToExile) {
            return QStringLiteral("%1 has %2 and also moves itself; resolve it by hand")
                .arg(nameOf(card), QString::fromLatin1(keywordName));
        }
        const effectsupport::MoveVerdict reboundVerdict =
            moveVerdict(library, players, card, caster, spellOwner, QStringLiteral("Stack"), QStringLiteral("Exile"));
        if (reboundVerdict.blocker || reboundVerdict.redirector) {
            const Server_Card *replacer = reboundVerdict.blocker ? reboundVerdict.blocker : reboundVerdict.redirector;
            return QStringLiteral("%1 changes where the spell goes and it has %2; resolve it by hand")
                .arg(nameOf(replacer), QString::fromLatin1(keywordName));
        }
        spellVerdict = reboundVerdict;
        spellVerdict.zone = ZoneNames::EXILE;
        spellToExile = true;
        exileCounters = rules::ZoneMoveSpec();
        if (!paradigmExile) {
            exileCounters.withCountersType = QStringLiteral("REBOUND");
            exileCounters.withCountersAmount = 1;
        }
    }

    evalScope.reset();
    ResolveRecord localRecord;
    ResolveRecord &record = seg.existingRecord ? *seg.existingRecord : localRecord;
    struct ActiveResolveRecordScope
    {
        Server_Game *game;
        ResolveRecord *previous;
        ActiveResolveRecordScope(Server_Game *_game, ResolveRecord *_record)
            : game(_game), previous(_game ? _game->getActiveResolveRecord() : nullptr)
        {
            if (game) {
                game->setActiveResolveRecord(_record);
            }
        }
        ~ActiveResolveRecordScope()
        {
            if (game) {
                game->setActiveResolveRecord(previous);
            }
        }
    } activeResolveRecordScope(game, &record);
    const Server_Game::UndoStepsScope undoScope(game, &record.steps);
    if (!seg.isResume) {
        Server_Player *stackOwner = stack ? qobject_cast<Server_Player *>(stack->getPlayer()) : nullptr;
        if (!stackOwner) {
            stackOwner = caster;
        }
        record.casterPlayerId = caster->getPlayerId();
        record.stackOwnerPlayerId = stackOwner->getPlayerId();
        record.spellCardId = card->getId();
        record.spellName = card->getName(); // #2088: the real name, hidden per viewer by spellNameHidden
        record.spellNameHidden = card->getFaceDown();
        record.entryCardName = card->getName();
        record.entryCardProviderId = card->getProviderId();
        record.spellWasToken = card->getDestroyOnZoneChange();
        record.spellPlaced = spellPlaced;
        record.originalStackIndex = qMax(0, stack->getCards().indexOf(card));
        record.globalStackIndex = game->globalStackIndexOf(stackOwner->getPlayerId(), card->getId());
        record.spellOwnerPlayerId = spellOwner != caster ? spellOwner->getPlayerId() : -1;
        record.spellSnapshot =
            snapshotCard(card, stackOwner->getPlayerId(), stackOwner->getPlayerId(), ZoneNames::GRAVE, 0);
        // Restore the pre-resolve state on undo (keeps what the payment recorded, clears a resolve-time answer).
        record.spellSnapshot.rules.bargained = seg.bargainedBefore;
        record.spellSnapshot.rules.teamwork = seg.teamworkBefore;
        seg.bargainedCommitted = true;
        record.tableSlots = undoslots::capture(game);
        record.spellVanishedTargets = card->getVanishedTargets();
        record.spellVanishedFacts = card->getVanishedFacts();
        record.spellBestowed = card->isBestowed();
        snapshotArrowsOf(game, card, record.spellArrows);
        if (spellVerdict.redirector || flashbackExile || adventureExile || buybackToHand || spellToExile) {
            record.spellZone = spellVerdict.zone;
        }
    }

    if (seg.isResume && spellPlaced) {
        record.spellPlaced = true; // #2790: a link behind the pause moved the spell; undo must not look for it
    }

    QMap<const Server_Card *, int> dealt; // damage actually marked by this resolve, per card
    QSet<const Server_Card *> undealt;    // #3057: a damage step planned for it was skipped
    for (const auto &prior : seg.priorDealt) {
        if (prior.first) {
            dealt[prior.first.data()] = prior.second;
        }
    }
    QList<Event_GameLogNotice> notices;
    // DamageDone triggers: what dealt the damage (the permanent an offered trigger came from, else the spell) and
    // its controller. A trigger whose source left the battlefield names the departed card (CR 113.7a / 608.2h); one
    // whose source ceased to exist or is a new object has no known source: nothing is offered.
    QList<TriggerEvent> damageEvents;
    Server_Card *damageSource = card->isOfferedTrigger() ? sourcePermanent : card;
    if (card->isOfferedTrigger() && !damageSource) {
        damageSource = effectsupport::departedOfferedSource(card);
    }
    int damageSourceController = caster->getPlayerId();
    if (damageSource && damageSource != card) {
        auto *sourceOwner = damageSource->getZone() ? damageSource->getZone()->getPlayer() : nullptr;
        damageSourceController = sourceOwner ? sourceOwner->getPlayerId() : -1;
    }
    int damageDealtSoFar = 0; // what this spell has dealt, for a later link that counts it (amountIsDamageDealt)
    for (const auto &prior : seg.priorDealt) {
        damageDealtSoFar += prior.second;
    }
    const guardedeffect::OwnDamageScope ownDamageScope(&damageDealtSoFar);
    auto noteDamage = [&](const Step &step, Server_Player *victim, Server_Card *victimCard, int amount) {
        damageDealtSoFar += amount;
        Server_Card *by = step.dealtBy ? step.dealtBy : damageSource;
        const int byController = step.dealtBy ? step.dealtByController : damageSourceController;
        if (by && byController != -1 && victim) {
            damageEvents.append(
                effectsupport::damageEvent(library, by, byController, victim, victimCard, false, false, amount));
        } else if (victim && !victimCard && game->getAutomateCardEffects()) {
            game->notePlayerDamage(victim->getPlayerId(), amount, false); // no known source, still damage
        }
    };
    for (const auto &[preventedCard, preventedAmount, preventedBy, preventedPlayer] : effectPrevented) {
        effectsupport::noticeEffectPrevented(ges, caster->getPlayerId(), preventedCard, preventedAmount, preventedBy);
        if (preventedPlayer >= 0) {
            game->notePlayerDamagePrevented(preventedPlayer, preventedAmount); // Mode$ DamagePreventedOnce
        }
    }
    const int stepsBefore = record.steps.size(); // TOKEN-ETB: the tokens this resolve creates are noted below
    QHash<int, QList<Server_Card *>> tokenGroupCards = seg.tokenGroupCards;
    QList<PreCardSnap> preRememberedCards;
    QList<PreCardSnap> preChosenCards;
    QList<PreCardSnap> preImprintedCards;
    QList<PreCardSnap> preMovedFromLib;
    QHash<const Server_Card *, resolvepause::SavedCardRef> stepRemaps;
    if (pausing) {
        for (const Server_Card *c : remembered.cards) {
            preRememberedCards.append(snapPreCard(game, c));
        }
        for (const Server_Card *c : remembered.chosen) {
            preChosenCards.append(snapPreCard(game, c));
        }
        for (const Server_Card *c : remembered.imprinted) {
            preImprintedCards.append(snapPreCard(game, c));
        }
        for (const Server_Card *c : remembered.movedFromLibrary) {
            preMovedFromLib.append(snapPreCard(game, c));
        }
    }
    const QSet<int> blessingBefore = game->getCitysBlessingHolders();
    if (spellAscends && !fizzled) {
        game->setCitysBlessing(caster->getPlayerId(), true, ges);
    }
    // The LeaveBattlefield step, also run by an unprompted sacrifice when its turn comes (F1-4).
    *leaveRunner = [&](const Step &plannedLeave) {
        const int before = int(record.steps.size());
        // CantExile `ValidCause$ Triggered.YouCtrl`: a triggered ability's effect leaves such a permanent where it is.
        // Filtered here, before the move and its undo record are made, so undo restores exactly what moved.
        Step step = plannedLeave;
        if (game->isResolvingTriggered() && step.destination == QLatin1String(ZoneNames::EXILE)) {
            for (auto it = step.cards.begin(); it != step.cards.end(); ++it) {
                it.value().erase(
                    std::remove_if(it.value().begin(), it.value().end(),
                                   [&](Server_Card *moved) { return !serverrules::canExile(moved, caster, true); }),
                    it.value().end());
            }
        }
        resolvearms::runLeaveStep(
            game, library, step, nameOf(card), [&](Server_Card *permanent) { return dealt.value(permanent, 0); }, ges,
            record.steps, notices,
            [&](int controllerId, int cardId) {
                return resolvepause::forgetOwnToken(record.steps, controllerId, cardId);
            });
        QList<QPair<int, int>> leftIds;
        for (int i = before; i < int(record.steps.size()); ++i) {
            if (record.steps.at(i).kind == ResolveUndoStep::LeaveBattlefield) {
                for (const ResolveSnapshotCard &snap : record.steps.at(i).leftBattlefield) {
                    leftIds.append({snap.playerId, snap.cardId});
                }
            }
        }
        for (const auto &pair : leftIds) {
            resolvepause::erasePriorDamageSteps(record.steps, pair.first, pair.second);
        }
    };
    int tokensNotedTo = stepsBefore;
    const auto noteCreatedTokens = [&]() {
        bool hasTokens = false;
        for (int i = tokensNotedTo; i < record.steps.size(); ++i) {
            if (record.steps[i].kind == ResolveUndoStep::CreateTokens && !record.steps[i].createdTokenIds.isEmpty()) {
                hasTokens = true;
                break;
            }
        }
        if (!hasTokens) {
            tokensNotedTo = record.steps.size();
            return;
        }
        QSet<const QObject *> alreadyEntered;
        for (const QPointer<QObject> &ptr : game->enteredCards()) {
            if (const QObject *obj = ptr.data()) {
                alreadyEntered.insert(obj);
            }
        }
        serverrules::BoardEvalScope evalScope(game, library);
        for (; tokensNotedTo < record.steps.size(); ++tokensNotedTo) {
            const ResolveUndoStep &created = record.steps[tokensNotedTo];
            if (created.kind != ResolveUndoStep::CreateTokens) {
                continue;
            }
            auto *owner = qobject_cast<Server_Player *>(game->getPlayers().value(created.playerId, nullptr));
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            for (int tokenId : created.createdTokenIds) {
                if (Server_Card *token = table ? table->getCard(tokenId) : nullptr) {
                    if (!alreadyEntered.contains(token)) {
                        alreadyEntered.insert(token);
                        game->noteEntered(token);
                    }
                }
            }
        }
    };
    // What one part of the resolve put onto the battlefield gets its enters replacements before the next part runs.
    // The passes of one RepeatEach are one part. Cards still waiting from before this resolve: all of it waits.
    const bool settlesParts = game->enteredCards().isEmpty();
    int settledEntries = 0;
    int partLink = -1;
    int stepIndex = -1;
    for (const Step &plannedStep : steps) {
        ++stepIndex;
        const auto nextStart = std::upper_bound(linkStarts.cbegin(), linkStarts.cend(), stepIndex);
        const int link = seg.startLinkIndex + int(nextStart - linkStarts.cbegin()) - 1;
        if (settlesParts && link != partLink && stepIndex < plannedLinkSteps) {
            const auto before = repeatPass.constFind(partLink);
            const auto now = repeatPass.constFind(link);
            const bool nextPass = before != repeatPass.constEnd() && now != repeatPass.constEnd() &&
                                  before->first == now->first && before->second != now->second;
            partLink = link;
            if (!nextPass) {
                noteCreatedTokens();
                settleEarlierEntries(game, library, settledEntries, ges);
            }
        }
        Step step = plannedStep; // F1-5: a late amount replaces the planned one for this run only
        {
            // F1-5: the step's own condition and amount are read now, against the board as the earlier steps left it
            // (CR 608.2c, 608.2h); nothing is guessed. A condition that fails does nothing and adds no undo entry.
            bool unreadable = false;
            if (step.guard) {
                const guardedeffect::Verdict verdict = step.guard(ges);
                if (verdict == guardedeffect::Verdict::Skip) {
                    if (step.kind == Step::Damage) {
                        undealt.insert(step.card);
                    }
                    continue;
                }
                unreadable = verdict == guardedeffect::Verdict::Unreadable;
            }
            if (step.amountIsDamageDealt != 0) {
                step.amount = step.amountIsDamageDealt * damageDealtSoFar;
            } else if (!unreadable && step.lateAmount) {
                int now = 0;
                unreadable = !step.lateAmount(ges, now);
                step.amount = now;
            }
            if (unreadable) {
                if (step.kind == Step::Damage) {
                    undealt.insert(step.card);
                }
                gaplog::noteResolveGap(game, QStringLiteral("partial:step-skipped"), nameOf(card), {}, {},
                                       step.guardLabel, QStringLiteral("resolve"));
                Event_GameLogNotice notice;
                notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                notice.set_card_name(nameOf(card).toStdString());
                notice.set_value(0);
                notice.set_reason(QStringLiteral("%1 could not be checked when it was reached; do it by hand")
                                      .arg(step.guardLabel.isEmpty() ? QStringLiteral("a step") : step.guardLabel)
                                      .toStdString());
                ges.enqueueGameEvent(notice, caster->getPlayerId());
                continue;
            }
        }
        // #3057: a creature planned to die of damage that was not dealt after all stays (CR 704.5g reads what is
        // marked).
        const auto survives = [&](const Server_Card *creature) {
            return undealt.contains(creature) && lethalAt.contains(creature) &&
                   creature->getDamage() < lethalAt.value(creature);
        };
        if (step.kind == Step::LeaveBattlefield && !undealt.isEmpty()) {
            bool dropped = false;
            for (auto it = step.cards.begin(); it != step.cards.end();) {
                for (int i = int(it.value().size()) - 1; i >= 0; --i) {
                    Server_Card *creature = it.value().at(i);
                    if (!survives(creature)) {
                        continue;
                    }
                    dropped = true;
                    it.value().removeAt(i);
                    if (killed.remove(creature) && dealt.value(creature) > 0) {
                        ResolveUndoStep marked; // the creature's own move would have taken this damage back
                        marked.kind = ResolveUndoStep::Damage;
                        marked.playerId = it.key().first->getPlayerId();
                        marked.cardId = creature->getId();
                        marked.delta = dealt.value(creature);
                        // The total covers what a part before a pause, or a handler, has already noted.
                        resolvepause::erasePriorDamageSteps(record.steps, marked.playerId, marked.cardId);
                        record.steps.append(marked);
                    }
                }
                it = it.value().isEmpty() ? step.cards.erase(it) : std::next(it);
            }
            if (dropped && step.cards.isEmpty()) {
                continue;
            }
        } else if ((step.kind == Step::Regenerate || step.kind == Step::Umbra) && survives(step.card)) {
            continue;
        }
        switch (step.kind) {
            case Step::Damage: {
                const int before = step.card->getDamage();
                mutators::setCardDamage(step.controller, ges, step.card->getId(), before + step.amount);
                const int delta = step.card->getDamage() - before;
                dealt[step.card] += delta;
                if (delta > 0 && step.dealsDamage) {
                    noteDamage(step, step.controller, step.card, delta);
                }
                if (delta > 0 && !killed.contains(step.card)) {
                    ResolveUndoStep undoStep;
                    undoStep.kind = ResolveUndoStep::Damage;
                    undoStep.playerId = step.controller->getPlayerId();
                    undoStep.cardId = step.card->getId();
                    undoStep.delta = delta;
                    record.steps.append(undoStep);
                }
                break;
            }
            case Step::CardCounter: {
                const int before = step.card->getCounter(step.counterId);
                const QString typeBefore = step.card->getCounterType(step.counterId);
                Command_SetCardCounter cmd;
                cmd.set_zone(ZoneNames::TABLE);
                cmd.set_card_id(step.card->getId());
                cmd.set_counter_id(step.counterId);
                cmd.set_counter_value(qMax(0, before - step.amount));
                ResponseContainer rc(0);
                step.controller->cmdSetCardCounter(cmd, rc, ges);
                const int delta = step.card->getCounter(step.counterId) - before;
                if (delta < 0 && step.dealsDamage) {
                    noteDamage(step, step.controller, step.card, -delta);
                }
                if (delta != 0) {
                    ResolveUndoStep undoStep;
                    undoStep.kind = ResolveUndoStep::CardCounter;
                    undoStep.playerId = step.controller->getPlayerId();
                    undoStep.cardId = step.card->getId();
                    undoStep.counterId = step.counterId;
                    undoStep.counterType = typeBefore;
                    undoStep.delta = delta;
                    record.steps.append(undoStep);
                }
                if (before > 0 && step.card->getCounter(step.counterId) == 0) {
                    Event_GameLogNotice notice;
                    notice.set_notice_type(Event_GameLogNotice::LOYALTY_ZERO);
                    notice.set_card_id(step.card->getId());
                    notice.set_card_name(nameOf(step.card).toStdString());
                    notices.append(notice);
                }
                break;
            }
            case Step::NamedCounter: {
                if (step.tokenGroup >= 0) {
                    // TOKEN-ATEOT: counters on the tokens a RememberTokens link of this resolve made.
                    const QList<Server_Card *> groupTokens = tokenGroupCards.value(step.tokenGroup);
                    for (int tokenIndex = 0; tokenIndex < groupTokens.size(); ++tokenIndex) {
                        if (step.x < 0 && tokenIndex != -1 - step.x) {
                            continue; // PER-DEFINED-KIND: this step is for one token of the group
                        }
                        Server_Card *token = groupTokens.at(tokenIndex);
                        Server_CardZone *tokenZone = token->getZone();
                        auto *holder = tokenZone ? qobject_cast<Server_Player *>(tokenZone->getPlayer()) : nullptr;
                        if (!holder || tokenZone->getName() != QLatin1String(ZoneNames::TABLE)) {
                            continue; // the token already left
                        }
                        const int tokenCounterId = token->counterIdForType(step.counterType);
                        const int tokenBefore = token->getCounter(tokenCounterId);
                        Command_SetCardCounter tokenCmd;
                        tokenCmd.set_zone(ZoneNames::TABLE);
                        tokenCmd.set_card_id(token->getId());
                        tokenCmd.set_counter_type(step.counterType.toStdString());
                        tokenCmd.set_counter_value(qMax(0, tokenBefore + step.amount));
                        ResponseContainer tokenRc(0);
                        const int tokenPlacerBefore = step.placerId >= 0 ? game->setCounterActor(step.placerId) : -1;
                        holder->cmdSetCardCounter(tokenCmd, tokenRc, ges);
                        if (step.placerId >= 0) {
                            game->setCounterActor(tokenPlacerBefore);
                        }
                        const int tokenDelta = token->getCounter(tokenCounterId) - tokenBefore;
                        if (tokenDelta != 0) {
                            ResolveUndoStep tokenUndo;
                            tokenUndo.kind = ResolveUndoStep::CardCounter;
                            tokenUndo.playerId = holder->getPlayerId();
                            tokenUndo.cardId = token->getId();
                            tokenUndo.counterId = tokenCounterId;
                            tokenUndo.counterType = Server_Card::normalizeCounterType(step.counterType);
                            tokenUndo.delta = tokenDelta;
                            record.steps.append(tokenUndo);
                        }
                    }
                    break;
                }
                const int counterId = step.card->counterIdForType(step.counterType);
                const int before = step.card->getCounter(counterId);
                if (Server_CardZone *cardZone = step.card->getZone();
                    cardZone && cardZone->getName() != QLatin1String(ZoneNames::TABLE)) {
                    // KW-SUSPEND / L6c: a card in exile or a graveyard (no coordinates, so no client command): set it
                    // directly.
                    if (cardZone->getPlayer() != step.controller) {
                        break; // the card moved since the plan; nothing to change
                    }
                    (void)mutators::setCardCounterByType(ges, step.controller->getPlayerId(), cardZone, step.card,
                                                         step.counterType, qMax(0, before + step.amount));
                    const int exileDelta = step.card->getCounter(counterId) - before;
                    if (exileDelta != 0) {
                        ResolveUndoStep undoStep;
                        undoStep.kind = ResolveUndoStep::CardCounter;
                        undoStep.playerId = step.controller->getPlayerId();
                        undoStep.cardId = step.card->getId();
                        undoStep.counterId = counterId;
                        undoStep.counterType = Server_Card::normalizeCounterType(step.counterType);
                        undoStep.counterZone = cardZone->getName();
                        undoStep.delta = exileDelta;
                        record.steps.append(undoStep);
                    }
                    break;
                }
                Command_SetCardCounter cmd;
                cmd.set_zone(ZoneNames::TABLE);
                cmd.set_card_id(step.card->getId());
                cmd.set_counter_type(step.counterType.toStdString());
                cmd.set_counter_value(qMax(0, before + step.amount));
                ResponseContainer rc(0);
                const int placerBefore = step.placerId >= 0 ? game->setCounterActor(step.placerId) : -1;
                step.controller->cmdSetCardCounter(cmd, rc, ges);
                if (step.placerId >= 0) {
                    game->setCounterActor(placerBefore);
                }
                const int delta = step.card->getCounter(counterId) - before;
                if (delta != 0) {
                    ResolveUndoStep undoStep;
                    undoStep.kind = ResolveUndoStep::CardCounter;
                    undoStep.playerId = step.controller->getPlayerId();
                    undoStep.cardId = step.card->getId();
                    undoStep.counterId = counterId;
                    undoStep.counterType = Server_Card::normalizeCounterType(step.counterType);
                    undoStep.delta = delta;
                    if (step.removeAction != 0 && delta > 0) {
                        // RemovePhase$ End of Turn: as many counters as were put come off at the next end step.
                        EndStepDuty duty;
                        duty.playerId = step.controller->getPlayerId();
                        duty.cardId = step.card->getId();
                        duty.card = step.card;
                        duty.creatorId =
                            record.casterPlayerId; // the spell's controller, not the permanent's (CR 603.7)
                        duty.action = step.removeAction;
                        duty.source = record.spellName;
                        duty.conditionSourceZoneChanges = delta;
                        game->addEndStepDuty(duty);
                        undoStep.data.insert(QStringLiteral("removeDuty"), duty.source);
                    }
                    record.steps.append(undoStep);
                }
                if (step.dealsDamage && delta > 0) {
                    // T8-543: counters from Infect or Wither are still damage dealt (CR 120.3d), so DamageDone
                    // triggers see the damage amount, not the (possibly replaced) counter count.
                    noteDamage(step, step.controller, step.card, step.damageAmount > 0 ? step.damageAmount : delta);
                }
                break;
            }
            case Step::PlayerCounter: {
                for (Server_Player *p : step.players) {
                    const int counterId = p->getPoisonCounterId(); // the only player counter damage puts
                    const Server_Counter *counter = p->getCounters().value(counterId, nullptr);
                    if (!counter) {
                        continue;
                    }
                    const int before = counter->getCount();
                    p->changeCounter(counterId, step.amount, ges);
                    const int delta = counter->getCount() - before;
                    if (delta != 0) {
                        ResolveUndoStep undoStep;
                        undoStep.kind = ResolveUndoStep::Counter;
                        undoStep.playerId = p->getPlayerId();
                        undoStep.counterId = counterId;
                        undoStep.delta = delta;
                        record.steps.append(undoStep);
                        game->notePlayerCounterEvent(p->getPlayerId(), QStringLiteral("poison"), delta);
                    }
                    if (step.dealsDamage && delta > 0) {
                        noteDamage(step, p, nullptr, step.damageAmount > 0 ? step.damageAmount : delta);
                    }
                }
                break;
            }
            case Step::Draw:
                for (Server_Player *p : step.players) {
                    Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
                    const QList<Server_Card *> deckTop =
                        deck ? deck->getCards().mid(0, step.amount) : QList<Server_Card *>();
                    // The same Drawn events a hand-made draw raises (offered after the resolve, withdrawn by its
                    // undo).
                    const ResolveUndoStep undoStep = p->drawCardsWithUndo(ges, step.amount, &record.steps);
                    for (int i = 0; i < qMin(deckTop.size(), undoStep.drawnCardIds.size()); ++i) {
                        stepRemaps.insert(deckTop.at(i), {p->getPlayerId(), QString::fromLatin1(ZoneNames::HAND),
                                                          undoStep.drawnCardIds.at(i)});
                    }
                    if (step.reveal && !undoStep.drawnCardIds.isEmpty()) {
                        effectsupport::noteRevealedDraw(ges, p, undoStep.drawnCardIds);
                    }
                }
                break;
            case Step::Life:
                resolvearms::executeLifeStep(game, step, caster, ges, record.steps,
                                             [&](const Step &dealt, Server_Player *victim, int amount) {
                                                 noteDamage(dealt, victim, nullptr, amount);
                                             });
                break;
            case Step::Mill:
                resolvearms::executeMillStep(
                    game, library, players, step, ges, record.steps, notices, stepRemaps,
                    [](const Server_Card *redirector, const QString &zone, const QList<ResolveSnapshotCard> &cards) {
                        return redirectNotice(redirector, zone, cards);
                    });
                break;
            case Step::Discard: {
                QVariantList fromIds; // ids the cards had in hand, for undoing an earlier Bounce/Draw in this resolve
                for (const Server_Card *c : step.discarded) {
                    fromIds.append(c->getId());
                }
                const int before = int(record.steps.size());
                step.holdMadness = pausing; // the resolve asks first; finishPausedResolve opens the madness question
                resolvearms::executeDiscardStep(game, step, ges, record.steps);
                if (record.steps.size() == before + 1 && record.steps.last().kind == ResolveUndoStep::Discard &&
                    record.steps.last().discardedCardIds.size() == fromIds.size()) {
                    record.steps.last().data.insert(QStringLiteral("fromIds"), fromIds);
                }
                break;
            }
            case Step::Handler: {
                if (auto *late = dynamic_cast<RememberWithTokensEffect *>(step.effect.get())) {
                    late->bind(&tokenGroupCards);
                }
                step.effect->bindTokens(tokenGroupCards);
                const int markedBefore = int(record.steps.size());
                step.effect->execute(ges, record.steps);
                // A handler's damage is marked like a DealDamage hit, so it joins the ledger the lethal move's
                // undo reads: bringing the creature back takes that damage with it.
                for (int i = markedBefore; i < int(record.steps.size()); ++i) {
                    const ResolveUndoStep &marked = record.steps.at(i);
                    if (marked.kind != ResolveUndoStep::Damage) {
                        continue;
                    }
                    for (Server_Card *damaged : damageOrder) {
                        if (damaged->getId() == marked.cardId) {
                            dealt[damaged] += marked.delta;
                            break;
                        }
                    }
                }
                if (step.effect->tokenGroup >= 0) {
                    // Q5b: a handler's tokens (a CopyPermanent's) are filed like a Token link's.
                    tokenGroupCards[step.effect->tokenGroup].append(step.effect->madeTokens());
                }
                break;
            }
            case Step::Prevent:
                effectsupport::usePreventShields(game, step.controller, step.card, step.amount, record, ges,
                                                 caster->getPlayerId(), step.source, &library, false,
                                                 step.unpreventable);
                break;
            case Step::Regenerate:
                regenerateCard(game, library, step.controller, step.card, record, ges, caster->getPlayerId());
                break;
            case Step::Umbra: {
                const int before = step.card ? step.card->getDamage() : 0;
                const QString reason = umbraSave(game, library, players, step.card, step.umbraAura, step.umbraSacrifice,
                                                 record, ges, caster->getPlayerId());
                if (!reason.isEmpty()) {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, {}, reason,
                                           QStringLiteral("resolve"));
                    Event_GameLogNotice notice;
                    notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                    notice.set_card_name(nameOf(card).toStdString());
                    notice.set_reason(reason.toStdString());
                    notices.append(notice);
                } else if (step.card) {
                    // The damage this resolve marked was just healed, so the ledger the leave steps read follows.
                    dealt[step.card] -= qMax(0, before - step.card->getDamage());
                }
                break;
            }
            case Step::CreateTokens: {
                Server_Player *owner = step.controller ? step.controller : caster;
                Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE);
                ResolveUndoStep undoStep;
                undoStep.kind = ResolveUndoStep::CreateTokens;
                undoStep.playerId = owner->getPlayerId();
                if (step.blockIn) {
                    undoStep.combatBefore = std::make_shared<CombatState>(game->getCombat()); // undo puts it back
                }
                // Working out a token's facts reads the whole board, so tokens made together have it done once. Not for
                // tokens that enter tapped, attacking or with counters: that may read the turn history in between.
                std::optional<Server_Game::TokenFactsBatch> factsTogether;
                if (!step.tapped && !step.attackIn && step.tokenCounterType.isEmpty()) {
                    factsTogether.emplace(game);
                }
                for (const auto &[name, amount] : step.tokens) {
                    const rules::TokenAppearance look = rules::tokenAppearance(library.findToken(name)->faces[0]);
                    for (int i = 0; i < amount; ++i) {
                        int x = table->getFreeGridColumn(-1, look.row, look.name, false);
                        x = qMax(0, x);
                        QString tokenName = look.name;
                        QString tokenTypes = look.types;
                        if (!step.tokenChosenType.isEmpty()) {
                            // The chosen creature type joins the script's type line ("Creature" -> "Creature Elf").
                            tokenTypes = (tokenTypes.isEmpty() ? QStringLiteral("Creature") : tokenTypes) +
                                         QLatin1Char(' ') + step.tokenChosenType;
                            tokenName = step.tokenChosenType + QStringLiteral(" Token");
                        }
                        Server_Card *token = owner->createTokenCard(
                            table, {tokenName, QString(), name, tokenTypes}, x, look.row, look.annotation, true, ges,
                            false, step.tokenChosenColor.isEmpty() ? look.color : step.tokenChosenColor,
                            step.tokenPt.isEmpty() ? look.pt : step.tokenPt);
                        if (!token) {
                            break; // refused: the token would enter under a chosen opponent's control
                        }
                        if (step.tapped) {
                            mutators::setCardTapped(owner, ges, token->getId(), true, false);
                        }
                        // TOKEN-COUNTERS: `WithCountersType$`: the counters go on in this same step, before the
                        // token is checked for lethal damage, so a 0/0 token with +1/+1 counters survives, and undo
                        // removes them with the token.
                        if (!step.tokenCounterType.isEmpty() && step.tokenCounterAmount > 0) {
                            const int counters = effectsupport::replacedCounterCount(
                                library, players, token, owner, step.tokenCounterType, step.tokenCounterAmount, owner,
                                enteringWith(game, token));
                            if (counters > 0) {
                                (void)mutators::setCardCounterByType(ges, owner->getPlayerId(), table, token,
                                                                     step.tokenCounterType, counters);
                            }
                        }
                        undoStep.createdTokenIds.append(token->getId());
                        if (!step.tokenGainedTriggers.isEmpty()) {
                            // Before any trigger scan: a gained "enters" trigger fires for this very entry.
                            token->setGainedTriggers(step.tokenGainedTriggers);
                        }
                        if (step.tokenGroup >= 0) {
                            tokenGroupCards[step.tokenGroup].append(token);
                        }
                        if (step.endStepAction != 0) {
                            EndStepDuty duty;
                            duty.playerId = owner->getPlayerId();
                            duty.cardId = token->getId();
                            duty.card = token;
                            duty.action = step.endStepAction;
                            duty.condition = step.endStepCondition;
                            duty.source = nameOf(card);
                            game->addEndStepDuty(duty);
                        }
                        if (step.attackIn && tokenTypes.split(QLatin1Char(' ')).contains(QStringLiteral("Creature"))) {
                            const QString defenderName =
                                combat::enterAttacking(game, ges, owner, token, step.attackPlayerId, step.attackCardId);
                            if (!defenderName.isEmpty()) {
                                Event_GameLogNotice notice;
                                notice.set_notice_type(Event_GameLogNotice::ENTERED_ATTACKING);
                                notice.set_card_id(token->getId());
                                notice.set_card_name(nameOf(token).toStdString());
                                notice.set_reason(defenderName.toStdString());
                                notices.append(notice);
                            }
                        }
                    }
                }
                factsTogether.reset();
                if (step.blockIn && !undoStep.createdTokenIds.isEmpty()) {
                    // TOKEN-BLOCKING: each new token blocks the named attacker; the block reaches its whole band and
                    // the block triggers are offered after.
                    CombatState &combatState = game->getCombat();
                    QList<combat::BlockChange> changes;
                    for (int tokenId : undoStep.createdTokenIds) {
                        combatState.setBlocker(step.blockAttackerPlayerId, step.blockAttackerCardId,
                                               owner->getPlayerId(), tokenId, true, &changes);
                    }
                    if (!changes.isEmpty()) {
                        combat::sendChanged(game, ges);
                        combat::offerBlockTriggers(game, library, ges, changes);
                    }
                }
                if (step.imprintOnSource) {
                    // IMPRINT-TOKENS: the made tokens join the source permanent's imprinted set (Defined$ Imprinted),
                    // the policy CopyPermanent shares (effectsupport::imprintMadeTokens). Undo puts the earlier set
                    // back.
                    QList<Server_Card *> tokens;
                    for (int tokenId : undoStep.createdTokenIds) {
                        if (Server_Card *token = table->getCard(tokenId)) {
                            tokens.append(token);
                        }
                    }
                    effectsupport::imprintMadeTokens(sourcePermanent, tokens, undoStep);
                }
                if (!step.rememberExiledOnTokens.isEmpty()) {
                    // TokenRemembered$ ExiledCards: each token remembers the cards the cost exiled. Undo removes the
                    // tokens, so the memory goes with them.
                    for (int tokenId : undoStep.createdTokenIds) {
                        if (Server_Card *token = table->getCard(tokenId)) {
                            token->setRemembered(step.rememberExiledOnTokens, token->getRememberedPlayers(), true);
                        }
                    }
                    serverrules::invalidateActiveEvalCache(game);
                }
                if (step.rememberSourceOnTokens && sourcePermanent) {
                    // TOKEN-REMEMBER-SOURCE: each token remembers the permanent that made it, so the token's own
                    // static reads that card as `Remembered` (`Remembered$CardCounters.<KIND>`). Undo removes the
                    // tokens, so the memory goes with them.
                    for (int tokenId : undoStep.createdTokenIds) {
                        Server_Card *token = table->getCard(tokenId);
                        if (!token) {
                            continue;
                        }
                        QList<Server_Card *> kept =
                            token->isRememberedKnown() ? token->getRememberedCards() : QList<Server_Card *>();
                        if (!kept.contains(sourcePermanent)) {
                            kept.append(sourcePermanent);
                        }
                        token->setRemembered(kept, token->getRememberedPlayers(), true);
                    }
                    serverrules::invalidateActiveEvalCache(game);
                }
                if (!undoStep.createdTokenIds.isEmpty()) {
                    record.steps.append(undoStep);
                    if (!step.buffs.isEmpty()) {
                        Step grant{Step::Pump, {}, 0};
                        for (int tokenId : undoStep.createdTokenIds) {
                            EndOfTurnBuff buff = step.buffs.first();
                            buff.targetPlayerId = owner->getPlayerId();
                            buff.targetCardId = tokenId;
                            grant.buffs.append(buff);
                        }
                        resolvearms::executePumpStep(game, grant, record.steps, ges);
                    }
                }
                break;
            }
            case Step::Pump:
                if (step.tokenGroup >= 0) {
                    // W16-REMEMBER-TOKENS & PumpAll after CreateTokens: each matching token still on the battlefield
                    // gets a copy of the template buff.
                    Step grant{Step::Pump, {}, 0};
                    for (Server_Card *token : tokenGroupCards.value(step.tokenGroup)) {
                        Server_CardZone *tokenZone = token->getZone();
                        auto *holder = tokenZone ? qobject_cast<Server_Player *>(tokenZone->getPlayer()) : nullptr;
                        if (!holder || tokenZone->getName() != QLatin1String(ZoneNames::TABLE)) {
                            continue;
                        }
                        if (!step.tokenScripts.isEmpty() && !step.tokenScripts.contains(token->getTokenScript())) {
                            continue;
                        }
                        EndOfTurnBuff buff = step.buffs.first();
                        buff.targetPlayerId = holder->getPlayerId();
                        buff.targetCardId = token->getId();
                        grant.buffs.append(buff);
                    }
                    resolvearms::executePumpStep(game, grant, record.steps, ges);
                    break;
                }
                resolvearms::executePumpStep(game, step, record.steps, ges);
                break;
            case Step::Counter:
                resolvearms::executeCounterStep(
                    game, library, step, caster, ges, record.steps, notices,
                    [](const Server_Card *redirector, const QString &zone, const QList<ResolveSnapshotCard> &cards) {
                        return redirectNotice(redirector, zone, cards);
                    });
                break;
            case Step::LeaveBattlefield:
                (*leaveRunner)(step);
                break;
        }
    }
    // A once-only chosen-source shield covered every victim of the damage this resolve dealt; it is used up now.
    effectsupport::retireSpentPreventShields(game, record);
    // t8-488: the `RegenerationAbility$` follow-ups of the shields used above run now, after the destroy finished.
    runRegenFollowUps(game, library, record, ges);
    // F3-1: a card a later link moved is still the one this resolve imprinted (CR 400.7 is for later resolves).
    for (const Step &plannedStep : steps) {
        if (plannedStep.kind == Step::Handler && plannedStep.effect) {
            plannedStep.effect->finish();
        }
    }

    for (const Flag &flag : flags) {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::LETHAL_DAMAGE);
        notice.set_card_id(flag.card->getId());
        notice.set_card_name(nameOf(flag.card).toStdString());
        notice.set_value(flag.card->getDamage());
        notice.set_reason(flag.reason.toStdString());
        notices.append(notice);
    }
    if (repeatLimitHit) {
        gaplog::noteResolveGap(game, QStringLiteral("partial:step-skipped"), card->getName(), {},
                               QStringLiteral("Repeat"), QStringLiteral("repeat:optional-limit"),
                               QStringLiteral("resolve"));
        Event_GameLogNotice limitNotice;
        limitNotice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        limitNotice.set_card_name(nameOf(card).toStdString());
        limitNotice.set_value(0);
        limitNotice.set_reason(QStringLiteral("it was repeated %1 times, the most the server runs; do any more by hand")
                                   .arg(effectsupport::kMaxOptionalPasses)
                                   .toStdString());
        notices.append(limitNotice);
    }
    if (seg.wardCountered) {
        // The Ward cost was not paid: the spell is countered, which is not a fizzle (the targets were legal).
        Event_GameLogNotice counteredNotice;
        counteredNotice.set_notice_type(Event_GameLogNotice::SPELL_COUNTERED);
        counteredNotice.set_card_id(card->getId());
        counteredNotice.set_card_name(nameOf(card).toStdString());
        counteredNotice.set_reason("Ward");
        notices.append(counteredNotice);
    } else if (fizzled || !droppedTargets.isEmpty()) {
        Event_GameLogNotice dropNotice;
        dropNotice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        dropNotice.set_card_name(nameOf(card).toStdString());
        dropNotice.set_value(droppedTargets.size());
        dropNotice.set_reason(QStringLiteral("%1: %2")
                                  .arg(conditionLapsed ? QStringLiteral("condition no longer true")
                                       : fizzled       ? QStringLiteral("fizzled, every target is illegal")
                                                       : QStringLiteral("some targets are illegal and were dropped"),
                                       droppedTargets.join(QStringLiteral("; ")))
                                  .toStdString());
        notices.append(dropNotice);
    }
    for (const Event_GameLogNotice &notice : notices) {
        ges.enqueueGameEvent(notice, caster->getPlayerId());
    }

    const QString resolvedDungeonScript =
        (card->isOfferedTrigger() && card->getOfferedTrigger() == rules::kImmediateTriggerOffer &&
         !syntheticInitiativeOffer)
            ? card->getTokenScript()
            : QString();

    if (prompts.truncated) {
        record.noSpell = true; // the spell stays on the stack for the players to finish by hand
    } else if (!spellPlaced && !pausing && !seg.isResume) { // paused spells wait on the stack (finishPausedResolve)
        moveSpellOffStack(game, library, card, stack, caster, spellOwner, resolvedDungeonScript, flashbackExile,
                          adventureExile, buybackToHand, spellToExile, exileCounters, spellVerdict, record, ges,
                          spellFollowUp, paradigmArm, !fizzled);
    }

    // TOKEN-ETB: every token this resolve created (Token, fixed-token and copy APIs all record a CreateTokens step)
    // entered the battlefield, so the command handler offers its enters triggers like a card's (noteEntered does
    // nothing when automation is off).
    noteCreatedTokens();
    if (settledEntries > 0) {
        game->recomputeStatics(ges); // the enters triggers see the battlefield as the whole resolve left it
    }

    // The chosen chapter of a Read ahead Saga: the lore counters just put on it skip the chapters before it.
    if (!seg.isResume && readAheadChapter > 0 && sourcePermanent) {
        game->noteSagaReadAhead(sourcePermanent, readAheadChapter - 1);
    }
    // "Whenever the final chapter ability of a Saga you control resolves": the Saga it came from, if still around.
    if (!seg.chapterResolvedNoted && !seg.isResume && card->isOfferedTrigger() && sourcePermanent &&
        rules::isFinalChapterOffer(face, card->getOfferedTrigger())) {
        TriggerEvent chapterEvent;
        chapterEvent.kind = rules::TriggerSpec::Event::ChapterResolved;
        chapterEvent.subject = sourcePermanent;
        serverrules::applyPublicIdentity(chapterEvent, sourcePermanent);
        chapterEvent.controllerId = caster->getPlayerId();
        chapterEvent.facts = factsOf(library, sourcePermanent, true); // TriggeredSpellAbility$CardManaCost
        damageEvents.append(chapterEvent);
        seg.chapterResolvedNoted = true;
    }
    // Offered last, so the board the triggers see is the one after the spell and what died of the damage.
    if (pausing) {
        if (!seg.paused) {
            seg.paused = std::make_shared<resolvepause::PausedResolve>();
        }
        seg.paused->discard = (pauseApiName == QLatin1String("Discard"));
        seg.paused->pauseApi = pauseApiName;
        seg.paused->pauseNoun =
            pauseApiName == QLatin1String("Repeat") ? QStringLiteral("repeat choice") : pauseApiName.toLower();
        seg.paused->source = sourcePermanent;
        seg.paused->damageEvents.append(damageEvents);
        seg.paused->dealt.clear();
        for (auto it = dealt.cbegin(); it != dealt.cend(); ++it) {
            seg.paused->dealt.append({const_cast<Server_Card *>(it.key()), it.value()});
        }
        seg.paused->deathtouchDealt.clear();
        for (Server_Card *hit : damage.deathtouchDamaged) {
            seg.paused->deathtouchDealt.append(hit);
        }
        auto resume = seg.paused->resume ? seg.paused->resume : std::make_shared<resolvepause::PauseResumeState>();
        resume->faceName = faceName;
        resume->face = face;
        resume->choiceFaceIndex = seg.choiceFaceIndex;
        resume->choiceAlternateMode = seg.choiceAlternateMode;
        const resolvepause::SavedCardRef srcRef = cardRefOf(sourcePermanent);
        resume->sourcePlayerId = srcRef.playerId;
        resume->sourceZone = srcRef.zone;
        resume->sourceCardId = srcRef.cardId;
        resume->links = supportedLinks;
        resume->gates = linkGates;
        if (gateMeasuredAtPause && pausedAtLink >= 0 && pausedAtLink < resume->gates.size()) {
            resume->gates[pausedAtLink] = rules::LinkGate::without(resume->gates.at(pausedAtLink));
        }
        resume->nextLinkIndex = pausedAtLink;
        resume->segmentAnswers.clear();
        resume->linkTargets.clear();
        for (auto it = linkTargets.cbegin(); it != linkTargets.cend(); ++it) {
            QList<resolvepause::SavedTarget> saved;
            for (const Target &each : it.value()) {
                saved.append(saveTargetValue(game, each));
            }
            resume->linkTargets.insert(it.key(), saved);
        }
        resume->latestTargets.clear();
        for (const Target &each : latestTargets) {
            resume->latestTargets.append(saveTargetValue(game, each));
        }
        resume->parentTargets.clear();
        for (const Target &each : parentTargets) {
            resume->parentTargets.append(saveTargetValue(game, each));
        }
        resume->chainTargets.clear();
        for (const Target &each : std::as_const(chainTargets)) {
            resume->chainTargets.append(saveTargetValue(game, each));
        }
        resume->targetedControllerId = targetedController ? targetedController->getPlayerId() : -1;
        resume->targetedOwnerId = targetedOwner ? targetedOwner->getPlayerId() : -1;
        resume->chosenPlayerId = chosenPlayer ? chosenPlayer->getPlayerId() : -1;
        resume->playerWasChosen = seg.playerWasChosen;
        resume->choiceResolvedToNoOp = choiceResolvedToNoOp;
        resume->fizzled = fizzled;
        resume->conditionLapsed = conditionLapsed;
        resume->supportedEffects = supportedEffects;
        resume->handChangedByOther = handChangedByOther;
        resume->handChangedBy = handChangedBy;
        // T8-816: the lands a return took are not carried over a pause, so a resumed pick treats it as a board change.
        resume->boardChangedBy =
            boardChangedBy.isEmpty() && !landMoves.isEmpty() ? QStringLiteral("changezoneall") : boardChangedBy;
        resume->nonDrawStepPlanned = nonDrawStepPlanned;
        resume->nextTokenGroup = nextTokenGroup;
        resume->spellSelfExile = spellSelfExile;
        resume->exileCounters = exileCounters;
        resume->wardOffer = wardOffer;
        resume->wardedSpell = cardRefOf(wardedSpell);
        resume->auraSpell = auraSpell;
        resume->charmModeChosen = charmModeChosen;
        resume->spellAscends = spellAscends;
        resume->readAheadChapter = readAheadChapter;
        resume->chapterResolvedNoted = seg.chapterResolvedNoted;
        resume->resolvedLimitPlayerId = resolvedLimitPlayerId;
        resume->resolvedLimitZone = resolvedLimitZone;
        resume->resolvedLimitCardId = resolvedLimitCardId;
        resume->resolvedLimitKey = resolvedLimitKey;

        const QList<ResolveUndoStep> newSteps = record.steps.mid(stepsBefore);
        resume->remembered = resolvepause::SavedRemembered{};
        resume->remembered.amount = remembered.amount;
        resume->remembered.produced = remembered.produced;
        resume->remembered.highestDiscarded = remembered.highestDiscarded;
        resume->remembered.cleared = remembered.cleared;
        resume->remembered.revealed = remembered.revealed;
        resume->remembered.chosenProduced = remembered.chosenProduced;
        resume->remembered.imprintedProduced = remembered.imprintedProduced;
        resume->remembered.pendingTokenGroups = remembered.pendingTokenGroups;
        resume->remembered.pendingImprintGroups = remembered.pendingImprintGroups;
        resume->remembered.chosenRight = remembered.chosenRight;
        resume->remembered.chosenEvenOdd = remembered.chosenEvenOdd;
        resume->remembered.chosenNumber = remembered.chosenNumber;
        resume->remembered.svars = remembered.svars;
        resume->remembered.playersProduced = remembered.playersProduced;
        for (const Server_Player *each : std::as_const(remembered.players)) {
            resume->remembered.playerIds.append(each->getPlayerId());
        }
        resume->splicedSvars = seg.splicedSvars;
        resume->rollsPlanned = seg.rollsPlanned;
        resume->offersPlanned = seg.offersPlanned;
        resume->randomCharmsPlanned = seg.randomCharmsPlanned;
        resume->lateLinks = seg.lateLinks;
        for (const PreCardSnap &pre : preRememberedCards) {
            const auto ref = resolveMovedSnap(game, pre, newSteps, stepRemaps);
            if (ref.cardId >= 0) {
                resume->remembered.cards.append(ref);
            }
        }
        for (const PreCardSnap &pre : preChosenCards) {
            const auto ref = resolveMovedSnap(game, pre, newSteps, stepRemaps);
            if (ref.cardId >= 0) {
                resume->remembered.chosen.append(ref);
            }
        }
        for (const PreCardSnap &pre : preImprintedCards) {
            const auto ref = resolveMovedSnap(game, pre, newSteps, stepRemaps);
            if (ref.cardId >= 0) {
                resume->remembered.imprinted.append(ref);
            }
        }
        for (const PreCardSnap &pre : preMovedFromLib) {
            const auto ref = resolveMovedSnap(game, pre, newSteps, stepRemaps);
            // A card back in a library after these steps can be found there again.
            if (ref.cardId >= 0 && ref.zone != ZoneNames::DECK) {
                resume->remembered.movedFromLibrary.append(ref);
            }
        }
        for (auto it = tokenGroupCards.cbegin(); it != tokenGroupCards.cend(); ++it) {
            QList<resolvepause::SavedCardRef> refs;
            for (const Server_Card *tok : it.value()) {
                const auto ref = cardRefOf(tok);
                if (ref.cardId >= 0) {
                    refs.append(ref);
                }
            }
            resume->remembered.tokenGroups.insert(it.key(), refs);
        }
        seg.paused->resume = resume;
        prompts.paused = seg.paused;
    } else if (seg.isResume && seg.paused) {
        if (seg.paused->resume) {
            // #2790: a self-exile link behind the pause was read here; finishSpellOffStack reads it from the state.
            seg.paused->resume->spellSelfExile = spellSelfExile;
            seg.paused->resume->exileCounters = exileCounters;
        }
        seg.paused->damageEvents.append(damageEvents);
        seg.paused->dealt.clear();
        for (auto it = dealt.cbegin(); it != dealt.cend(); ++it) {
            seg.paused->dealt.append({const_cast<Server_Card *>(it.key()), it.value()});
        }
        seg.paused->deathtouchDealt.clear();
        for (Server_Card *hit : damage.deathtouchDamaged) {
            seg.paused->deathtouchDealt.append(hit);
        }
    } else {
        record.offeredTokens = effectsupport::offerDamage(game, damageEvents, ges);
    }
    serverrules::checkPermanentAscend(game, library, ges);
    for (int pid : game->getCitysBlessingHolders()) {
        if (!blessingBefore.contains(pid) && !record.citysBlessingGrantedTo.contains(pid)) {
            record.citysBlessingGrantedTo.append(pid);
        }
    }

    if (!seg.isResume && resolvedLimitCardId >= 0 && !fizzled) {
        Server_Player *holder = findLivePlayer(game, resolvedLimitPlayerId);
        Server_CardZone *zone = holder ? holder->getZones().value(resolvedLimitZone) : nullptr;
        Server_Card *watcher = zone ? zone->getCard(resolvedLimitCardId) : nullptr;
        if (watcher && watcher->getZone()) {
            const int epoch = game->getTurnEpoch();
            watcher->addActivation(resolvedLimitKey, epoch);
            ResolvedLimitUse use;
            use.playerId = watcher->getZone()->getPlayer()->getPlayerId();
            use.zone = watcher->getZone()->getName();
            use.cardId = watcher->getId();
            use.key = resolvedLimitKey;
            use.epoch = epoch;
            record.resolvedLimitUses.append(use);
        }
    }
    serverrules::DurationMoment sourceCheck;
    sourceCheck.kind = serverrules::DurationMoment::SourceCheck;
    game->sweepDurations(sourceCheck, ges);
    if (!seg.isResume && recordOut) {
        *recordOut = std::move(record);
    }
    if (warningOut && !skippedWarnings.isEmpty()) {
        *warningOut = QStringLiteral("finish by hand: %1").arg(skippedWarnings.join(QStringLiteral("; ")));
    }
    return {};
}

} // namespace resolveinternal
